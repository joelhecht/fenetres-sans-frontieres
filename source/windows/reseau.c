#include "reseau_windows.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "morceaux.h"
#include "noms_reseau.h"
#include "protocole.h"

#define TAILLE_FILE_ENVOI (256 * 1024)
#define PATIENCE_NOMS_MS 300

struct Liaison {
    SOCKET prise;
    SRWLOCK verrou_envoi;  // protège aussi le tampon d'envoi et le sens d'envoi de la session
    uint8_t *tampon_reception;
    uint32_t taille_tampon;
    // Une fois la poignée de main faite
    int chiffree;
    SessionChiffree session;
    uint8_t *tampon_envoi;  // en-tête, contenu chiffré et authentification, envoyés d'un bloc
    size_t taille_tampon_envoi;
    // Un seul grand message à la fois part en morceaux, sous verrou_grands. Entre deux morceaux, les petits messages
    // qui attendent verrou_envoi passent d'abord.
    SRWLOCK verrou_grands;
    uint8_t *tampon_morceau;  // sous verrou_grands
    volatile LONG petits_en_attente;
    volatile LONG generation;  // change à chaque reprise : un grand message commencé avant n'est pas poursuivi
    Assemblage assemblage;     // grand message en cours de réception ; seul le fil de réception s'en sert
    int morceaux_ecartes;      // morceaux qui ne suivent pas le message en cours, depuis le dernier message complet
    volatile LONG falsifiee;
    // Surveillance du silence (surveiller_silence) ; instants en ms de GetTickCount64
    DWORD silence_max_ms;  // 0 : pas de surveillance
    volatile LONG64 derniere_reception, dernier_envoi, fin_trou_noir;
    volatile LONG64 silence_constate_ms;  // durée du silence qui a fait couper la liaison, 0 sinon
    // Premier signe de la coupure (noter_coupure), remis à zéro à chaque reprise
    volatile LONG cause_coupure, erreur_coupure;
    volatile LONG64 instant_coupure;
    // Fil qui envoie la présence (entretenir_presence)
    HANDLE fil_presence;
    DWORD periode_presence_ms;
    volatile LONG arret_presence;
};

static LONG64 maintenant(void)
{
    return (LONG64)GetTickCount64();
}

// Seul le premier signe compte : les suivants en découlent souvent (une prise fermée ici fait échouer les envois)
static void noter_coupure(Liaison *liaison, CauseCoupure cause, int erreur)
{
    if (InterlockedCompareExchange(&liaison->cause_coupure, (LONG)cause, COUPURE_INCONNUE) != COUPURE_INCONNUE)
        return;
    InterlockedExchange(&liaison->erreur_coupure, erreur);
    InterlockedExchange64(&liaison->instant_coupure, (LONG64)GetTickCount64());
}

CauseCoupure cause_coupure(Liaison *liaison, int *erreur, LONG64 *depuis_ms)
{
    *erreur = InterlockedCompareExchange(&liaison->erreur_coupure, 0, 0);
    *depuis_ms = (LONG64)GetTickCount64() - InterlockedCompareExchange64(&liaison->instant_coupure, 0, 0);
    return (CauseCoupure)InterlockedCompareExchange(&liaison->cause_coupure, 0, 0);
}

const char *nom_cause_coupure(CauseCoupure cause)
{
    switch (cause) {
    case COUPURE_FERMEE_PAR_L_AUTRE: return "fin de connexion reçue de l'autre poste";
    case COUPURE_RECEPTION: return "réception refusée par Windows";
    case COUPURE_ATTENTE: return "attente des données refusée par Windows";
    case COUPURE_ENVOI: return "envoi refusé par Windows";
    case COUPURE_ICI: return "coupée par ce poste";
    case COUPURE_SILENCE: return "silence de l'autre poste";
    case COUPURE_MESSAGE_REFUSE: return "message refusé";
    default: return "cause inconnue";
    }
}

static int dans_le_trou_noir(Liaison *liaison)
{
    return maintenant() < InterlockedCompareExchange64(&liaison->fin_trou_noir, 0, 0);
}

int demarrer_reseau(void)
{
    WSADATA donnees;
    return WSAStartup(MAKEWORD(2, 2), &donnees) == 0;
}

static Liaison *creer_liaison(SOCKET prise)
{
    Liaison *liaison = calloc(1, sizeof *liaison);
    if (!liaison) {
        closesocket(prise);
        return NULL;
    }
    // Les messages de souris et de clavier sont petits : ils doivent partir sans attendre d'être regroupés
    BOOL sans_attente = TRUE;
    setsockopt(prise, IPPROTO_TCP, TCP_NODELAY, (const char *)&sans_attente, sizeof sans_attente);
    // Windows laisse grossir sa file d'envoi jusqu'à plusieurs mégaoctets : un petit message y attendrait les images
    // déjà confiées. Bornée, elle ne retarde un petit message que de quelques millisecondes.
    int file_envoi = TAILLE_FILE_ENVOI;
    setsockopt(prise, SOL_SOCKET, SO_SNDBUF, (const char *)&file_envoi, sizeof file_envoi);
    liaison->prise = prise;
    InitializeSRWLock(&liaison->verrou_envoi);
    InitializeSRWLock(&liaison->verrou_grands);
    return liaison;
}

#define PERIODE_VUE_ARRET_MS 100

// Attend une connexion sur une prise d'écoute, au plus delai_ms (INFINITE : sans limite), puis ferme la prise d'écoute.
// L'attente limitée renonce aussi dès que *arret n'est plus nul (arret peut être NULL).
static Liaison *accepter(SOCKET ecoute, DWORD delai_ms, const volatile LONG *arret, char *adresse_distante,
                         size_t taille)
{
    if (delai_ms != INFINITE) {
        const LONG64 fin = maintenant() + delai_ms;
        int pretes = 0;
        while (pretes == 0 && !(arret && *arret)) {
            LONG64 reste = fin - maintenant();
            if (reste <= 0)
                break;
            fd_set lisibles;
            FD_ZERO(&lisibles);
            FD_SET(ecoute, &lisibles);
            struct timeval attente = { 0, (long)min(reste, PERIODE_VUE_ARRET_MS) * 1000 };
            pretes = select(0, &lisibles, NULL, NULL, &attente);
        }
        if (pretes != 1) {
            closesocket(ecoute);
            return NULL;
        }
    }
    struct sockaddr_in distante = { 0 };
    int longueur = sizeof distante;
    SOCKET prise = accept(ecoute, (struct sockaddr *)&distante, &longueur);
    closesocket(ecoute);
    if (prise == INVALID_SOCKET)
        return NULL;
    if (adresse_distante && taille)
        inet_ntop(AF_INET, &distante.sin_addr, adresse_distante, taille);
    return creer_liaison(prise);
}

static int ecoute_locale;

void ecouter_ce_poste_seulement(void)
{
    ecoute_locale = 1;
}

static SOCKET ouvrir_ecoute(uint16_t port)
{
    SOCKET ecoute = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ecoute == INVALID_SOCKET)
        return INVALID_SOCKET;
    struct sockaddr_in adresse = { 0 };
    adresse.sin_family = AF_INET;
    adresse.sin_addr.s_addr = htonl(ecoute_locale ? INADDR_LOOPBACK : INADDR_ANY);
    adresse.sin_port = htons(port);
    if (bind(ecoute, (struct sockaddr *)&adresse, sizeof adresse) == SOCKET_ERROR || listen(ecoute, 1) == SOCKET_ERROR) {
        closesocket(ecoute);
        return INVALID_SOCKET;
    }
    return ecoute;
}

int port_libre(uint16_t port)
{
    SOCKET ecoute = ouvrir_ecoute(port);
    if (ecoute == INVALID_SOCKET)
        return 0;
    closesocket(ecoute);
    return 1;
}

// Voisins de PORT_PARTAGE essayés d'abord : Windows ne les prête pas aux connexions sortantes, contrairement aux siens
#define NB_PORTS_VOISINS 20

uint16_t choisir_port(uint16_t habituel, DWORD patience_ms)
{
    // Le partage précédent, ou un programme qui se ferme, peut le tenir encore un moment
    const LONG64 fin = maintenant() + patience_ms;
    while (!port_libre(habituel)) {
        if (maintenant() >= fin) {
            for (uint16_t port = PORT_PARTAGE; port <= PORT_PARTAGE + NB_PORTS_VOISINS; port++)
                if (port_libre(port))
                    return port;
            SOCKET ecoute = ouvrir_ecoute(0);
            struct sockaddr_in adresse = { 0 };
            int taille = sizeof adresse;
            const int lue = ecoute != INVALID_SOCKET && getsockname(ecoute, (struct sockaddr *)&adresse, &taille) == 0;
            if (ecoute != INVALID_SOCKET)
                closesocket(ecoute);
            return lue ? ntohs(adresse.sin_port) : 0;
        }
        Sleep(200);
    }
    return habituel;
}

Liaison *guetter_liaison(uint16_t port, DWORD delai_ms, const volatile LONG *arret, char *adresse_distante,
                         size_t taille)
{
    SOCKET ecoute = ouvrir_ecoute(port);
    if (ecoute == INVALID_SOCKET) {
        // Port tenu par un autre programme : l'appelant recommence, mais pas sans répit
        Sleep(min(delai_ms, PERIODE_VUE_ARRET_MS));
        return NULL;
    }
    return accepter(ecoute, delai_ms, arret, adresse_distante, taille);
}

Liaison *tenter_liaison(const char *adresse, uint16_t port, DWORD delai_ms)
{
    struct addrinfo indications = { 0 }, *resultats = NULL;
    indications.ai_family = AF_INET;
    indications.ai_socktype = SOCK_STREAM;
    indications.ai_protocol = IPPROTO_TCP;
    char texte_port[8];
    snprintf(texte_port, sizeof texte_port, "%u", port);
    if (getaddrinfo(adresse, texte_port, &indications, &resultats) != 0)
        return NULL;
    SOCKET prise = socket(resultats->ai_family, resultats->ai_socktype, resultats->ai_protocol);
    int reussi = 0;
    if (prise != INVALID_SOCKET) {
        // Sans réponse de l'autre poste, connect attendrait une vingtaine de secondes : la prise est rendue
        // non bloquante le temps de la connexion
        u_long non_bloquant = 1;
        ioctlsocket(prise, FIONBIO, &non_bloquant);
        if (connect(prise, resultats->ai_addr, (int)resultats->ai_addrlen) == 0) {
            reussi = 1;
        } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set inscriptibles, erreurs;
            FD_ZERO(&inscriptibles);
            FD_ZERO(&erreurs);
            FD_SET(prise, &inscriptibles);
            FD_SET(prise, &erreurs);
            struct timeval attente = { (long)(delai_ms / 1000), (long)(delai_ms % 1000) * 1000 };
            reussi = select(0, NULL, &inscriptibles, &erreurs, &attente) == 1 && FD_ISSET(prise, &inscriptibles);
        }
        non_bloquant = 0;
        ioctlsocket(prise, FIONBIO, &non_bloquant);
    }
    freeaddrinfo(resultats);
    if (!reussi) {
        if (prise != INVALID_SOCKET)
            closesocket(prise);
        return NULL;
    }
    return creer_liaison(prise);
}

// Fermeture brutale : l'autre poste voit la connexion refusée tout de suite, au lieu d'une fin ordinaire
static void abandonner_prise(SOCKET prise)
{
    struct linger sans_attente = {1, 0};
    setsockopt(prise, SOL_SOCKET, SO_LINGER, (const char *)&sans_attente, sizeof sans_attente);
    closesocket(prise);
}

#define MAX_ADRESSES_ECARTEES 16
static struct in_addr ecartees[MAX_ADRESSES_ECARTEES];
static int nb_ecartees;

static int est_ecartee(struct in_addr adresse)
{
    for (int k = 0; k < min(nb_ecartees, MAX_ADRESSES_ECARTEES); k++)
        if (ecartees[k].s_addr == adresse.s_addr)
            return 1;
    return 0;
}

void ne_plus_tenter(const char *ip)
{
    struct in_addr adresse;
    // Liste pleine : la plus ancienne laisse sa place
    if (inet_pton(AF_INET, ip, &adresse) == 1 && !est_ecartee(adresse))
        ecartees[nb_ecartees++ % MAX_ADRESSES_ECARTEES] = adresse;
}

void tenter_toutes_les_adresses(void)
{
    nb_ecartees = 0;
}

Liaison *tenter_liaisons(const char *const *adresses, const uint16_t *ports, int nombre, uint16_t port, DWORD delai_ms,
                         int *rang)
{
    SOCKET prises[FD_SETSIZE];
    int rangs[FD_SETSIZE];
    struct sockaddr_in cibles[FD_SETSIZE];
    int n = 0;
    chercher_noms(adresses, nombre, PATIENCE_NOMS_MS);
    for (int i = 0; i < nombre && n < FD_SETSIZE; i++) {
        struct in_addr trouvees[MAX_ADRESSES_NOM];
        const int nb_trouvees = adresses_du_nom(adresses[i], trouvees, MAX_ADRESSES_NOM);
        for (int j = 0; j < nb_trouvees && n < FD_SETSIZE; j++) {
            const struct sockaddr_in cible = { .sin_family = AF_INET,
                                               .sin_port = htons(ports && ports[i] ? ports[i] : port),
                                               .sin_addr = trouvees[j] };
            int deja = 0;
            for (int k = 0; k < n && !deja; k++)
                deja = cibles[k].sin_addr.s_addr == cible.sin_addr.s_addr && cibles[k].sin_port == cible.sin_port;
            if (deja || est_ecartee(cible.sin_addr))
                continue;
            SOCKET prise = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (prise == INVALID_SOCKET)
                continue;
            u_long non_bloquant = 1;
            ioctlsocket(prise, FIONBIO, &non_bloquant);
            if (connect(prise, (const struct sockaddr *)&cible, sizeof cible) == 0 ||
                WSAGetLastError() == WSAEWOULDBLOCK) {
                prises[n] = prise;
                rangs[n] = i;
                cibles[n++] = cible;
            } else {
                closesocket(prise);
            }
        }
    }

    // Une connexion réussie rend la prise inscriptible, un échec la signale en erreur
    int gagnante = -1, actives = n;
    ULONGLONG fin = GetTickCount64() + delai_ms;
    while (actives > 0 && gagnante < 0) {
        ULONGLONG maintenant_ms = GetTickCount64();
        if (maintenant_ms >= fin)
            break;
        DWORD restant = (DWORD)(fin - maintenant_ms);
        fd_set inscriptibles, erreurs;
        FD_ZERO(&inscriptibles);
        FD_ZERO(&erreurs);
        for (int k = 0; k < n; k++)
            if (prises[k] != INVALID_SOCKET) {
                FD_SET(prises[k], &inscriptibles);
                FD_SET(prises[k], &erreurs);
            }
        struct timeval attente = { (long)(restant / 1000), (long)(restant % 1000) * 1000 };
        if (select(0, NULL, &inscriptibles, &erreurs, &attente) <= 0)
            break;
        for (int k = 0; k < n; k++) {
            if (prises[k] == INVALID_SOCKET)
                continue;
            if (FD_ISSET(prises[k], &erreurs)) {
                closesocket(prises[k]);
                prises[k] = INVALID_SOCKET;
                actives--;
            } else if (FD_ISSET(prises[k], &inscriptibles) && gagnante < 0) {
                gagnante = k;
            }
        }
    }
    for (int k = 0; k < n; k++)
        if (k != gagnante && prises[k] != INVALID_SOCKET)
            abandonner_prise(prises[k]);
    if (gagnante < 0)
        return NULL;
    u_long bloquant = 0;
    ioctlsocket(prises[gagnante], FIONBIO, &bloquant);
    *rang = rangs[gagnante];
    return creer_liaison(prises[gagnante]);
}

int adresse_de_l_autre(Liaison *liaison, char *texte, size_t taille)
{
    struct sockaddr_in distante = { 0 };
    int longueur = sizeof distante;
    return getpeername(liaison->prise, (struct sockaddr *)&distante, &longueur) == 0 &&
           inet_ntop(AF_INET, &distante.sin_addr, texte, taille) != NULL;
}

int adresse_locale(Liaison *liaison, char *texte, size_t taille)
{
    struct sockaddr_in locale = { 0 };
    int longueur = sizeof locale;
    return getsockname(liaison->prise, (struct sockaddr *)&locale, &longueur) == 0 &&
           inet_ntop(AF_INET, &locale.sin_addr, texte, taille) != NULL;
}

int adresse_preferee_vers(const char *adresse_distante, char *texte, size_t taille)
{
    SOCKADDR_INET destination = { 0 };
    destination.si_family = AF_INET;
    if (inet_pton(AF_INET, adresse_distante, &destination.Ipv4.sin_addr) != 1)
        return 0;
    MIB_IPFORWARD_ROW2 route;
    SOCKADDR_INET source;
    if (GetBestRoute2(NULL, 0, NULL, &destination, 0, &route, &source) != NO_ERROR)
        return 0;
    // Sur le réseau local, la route mène directement à l'autre poste, sans passerelle
    if (route.NextHop.Ipv4.sin_addr.s_addr != 0)
        return 0;
    return inet_ntop(AF_INET, &source.Ipv4.sin_addr, texte, taille) != NULL;
}

Liaison *attendre_liaison(uint16_t port, char *adresse_distante, size_t taille)
{
    SOCKET ecoute = ouvrir_ecoute(port);
    if (ecoute == INVALID_SOCKET)
        return NULL;
    // Un script d'essai qui a créé l'événement attend que ce poste écoute pour lancer l'autre
    HANDLE ecoute_prete = OpenEventW(EVENT_MODIFY_STATE, FALSE, NOM_EVENEMENT_ECOUTE);
    if (ecoute_prete) {
        SetEvent(ecoute_prete);
        CloseHandle(ecoute_prete);
    }
    return accepter(ecoute, INFINITE, NULL, adresse_distante, taille);
}

Liaison *etablir_liaison(const char *adresse, uint16_t port)
{
    struct addrinfo indications = { 0 }, *resultats = NULL;
    indications.ai_family = AF_INET;
    indications.ai_socktype = SOCK_STREAM;
    indications.ai_protocol = IPPROTO_TCP;
    char texte_port[8];
    snprintf(texte_port, sizeof texte_port, "%u", port);
    if (getaddrinfo(adresse, texte_port, &indications, &resultats) != 0)
        return NULL;
    SOCKET prise = INVALID_SOCKET;
    for (struct addrinfo *r = resultats; r && prise == INVALID_SOCKET; r = r->ai_next) {
        prise = socket(r->ai_family, r->ai_socktype, r->ai_protocol);
        if (prise != INVALID_SOCKET && connect(prise, r->ai_addr, (int)r->ai_addrlen) == SOCKET_ERROR) {
            closesocket(prise);
            prise = INVALID_SOCKET;
        }
    }
    freeaddrinfo(resultats);
    return prise == INVALID_SOCKET ? NULL : creer_liaison(prise);
}

static int envoyer_tout(Liaison *liaison, const uint8_t *donnees, size_t longueur)
{
    while (longueur > 0) {
        int morceau = longueur > 0x40000000 ? 0x40000000 : (int)longueur;
        int envoyes = send(liaison->prise, (const char *)donnees, morceau, 0);
        if (envoyes <= 0) {
            noter_coupure(liaison, COUPURE_ENVOI, WSAGetLastError());
            return 0;
        }
        donnees += envoyes;
        longueur -= (size_t)envoyes;
    }
    return 1;
}

// Attend que des données arrivent. Sous surveillance, renvoie 0 et coupe la liaison quand l'autre poste se tait
// trop longtemps. Un délai de réception posé sur la prise ne convient pas : à son expiration, Windows laisse la
// prise dans un état indéterminé.
static int attendre_donnees(Liaison *liaison)
{
    if (!liaison->silence_max_ms)
        return 1;
    for (;;) {
        // Vérifié avant chaque attente : des octets qui arrivent sans former de message reçu (ceux qu'ignore le trou
        // noir des essais) ne doivent pas masquer le silence
        LONG64 silence = maintenant() - InterlockedCompareExchange64(&liaison->derniere_reception, 0, 0);
        if (silence > (LONG64)liaison->silence_max_ms) {
            noter_coupure(liaison, COUPURE_SILENCE, 0);
            InterlockedExchange64(&liaison->silence_constate_ms, silence);
            shutdown(liaison->prise, SD_BOTH);
            return 0;
        }
        fd_set lisibles;
        FD_ZERO(&lisibles);
        FD_SET(liaison->prise, &lisibles);
        struct timeval attente = { 0, 250 * 1000 };
        int pretes = select(0, &lisibles, NULL, NULL, &attente);
        if (pretes < 0)
            noter_coupure(liaison, COUPURE_ATTENTE, WSAGetLastError());
        if (pretes != 0)
            return pretes > 0;
    }
}

static int recevoir_tout(Liaison *liaison, uint8_t *donnees, size_t longueur)
{
    while (longueur > 0) {
        if (!attendre_donnees(liaison))
            return 0;
        int morceau = longueur > 0x40000000 ? 0x40000000 : (int)longueur;
        int recus = recv(liaison->prise, (char *)donnees, morceau, 0);
        if (recus == 0)
            noter_coupure(liaison, COUPURE_FERMEE_PAR_L_AUTRE, 0);
        else if (recus < 0)
            noter_coupure(liaison, COUPURE_RECEPTION, WSAGetLastError());
        if (recus <= 0 && dans_le_trou_noir(liaison) && liaison->silence_max_ms) {
            // Sur un réseau coupé, la fermeture venue de l'autre poste n'arriverait pas : ce poste ne la voit qu'au
            // bout de son propre délai de silence
            LONG64 silence;
            while ((silence = maintenant() - InterlockedCompareExchange64(&liaison->derniere_reception, 0, 0)) <=
                   (LONG64)liaison->silence_max_ms)
                Sleep(100);
            InterlockedExchange64(&liaison->silence_constate_ms, silence);
            return 0;
        }
        if (recus <= 0)
            return 0;
        donnees += recus;
        longueur -= (size_t)recus;
    }
    return 1;
}

void surveiller_silence(Liaison *liaison, DWORD silence_max_ms)
{
    // Un envoi bloqué (l'autre poste ne lit plus) abandonne au bout du même délai
    DWORD delai = silence_max_ms;
    setsockopt(liaison->prise, SOL_SOCKET, SO_SNDTIMEO, (const char *)&delai, sizeof delai);
    InterlockedExchange64(&liaison->derniere_reception, maintenant());
    liaison->silence_max_ms = silence_max_ms;
}

LONG64 silence_constate(Liaison *liaison)
{
    return InterlockedCompareExchange64(&liaison->silence_constate_ms, 0, 0);
}

LONG64 depuis_dernier_envoi(Liaison *liaison)
{
    return maintenant() - InterlockedCompareExchange64(&liaison->dernier_envoi, 0, 0);
}

void simuler_trou_noir(Liaison *liaison, DWORD duree_ms)
{
    InterlockedExchange64(&liaison->fin_trou_noir, maintenant() + duree_ms);
}

// Un fil à part, et non le fil principal : la présence dit que la liaison est vivante, même quand le fil principal est
// occupé plusieurs secondes (un contrôle des essais, une fenêtre qui ne répond pas)
static DWORD WINAPI envoyer_presence(LPVOID parametre)
{
    Liaison *liaison = parametre;
    while (!InterlockedCompareExchange(&liaison->arret_presence, 0, 0)) {
        Sleep(liaison->periode_presence_ms / 4);
        if (depuis_dernier_envoi(liaison) >= (LONG64)liaison->periode_presence_ms)
            envoyer_message(liaison, MESSAGE_PRESENCE, NULL, 0);
    }
    return 0;
}

void entretenir_presence(Liaison *liaison, DWORD periode_ms)
{
    if (liaison->fil_presence)
        return;
    liaison->periode_presence_ms = periode_ms;
    liaison->fil_presence = CreateThread(NULL, 0, envoyer_presence, liaison, 0, NULL);
}

DWORD reste_du_trou_noir(Liaison *liaison)
{
    LONG64 reste = InterlockedCompareExchange64(&liaison->fin_trou_noir, 0, 0) - maintenant();
    return reste > 0 ? (DWORD)reste : 0;
}

void fermer_prise(Liaison *liaison)
{
    noter_coupure(liaison, COUPURE_ICI, 0);
    // Sans attendre le verrou : un envoi bloqué le tient, et la fermeture le débloque
    shutdown(liaison->prise, SD_BOTH);
    AcquireSRWLockExclusive(&liaison->verrou_envoi);
    closesocket(liaison->prise);
    liaison->prise = INVALID_SOCKET;
    ReleaseSRWLockExclusive(&liaison->verrou_envoi);
}

void reprendre_liaison(Liaison *liaison, Liaison *nouvelle)
{
    AcquireSRWLockExclusive(&liaison->verrou_envoi);
    if (liaison->prise != INVALID_SOCKET)
        closesocket(liaison->prise);
    liaison->prise = nouvelle->prise;
    liaison->chiffree = nouvelle->chiffree;
    liaison->session = nouvelle->session;
    InterlockedExchange(&liaison->falsifiee, 0);
    InterlockedExchange64(&liaison->silence_constate_ms, 0);
    InterlockedExchange(&liaison->erreur_coupure, 0);
    InterlockedExchange(&liaison->cause_coupure, COUPURE_INCONNUE);
    InterlockedExchange64(&liaison->fin_trou_noir, 0);
    InterlockedExchange64(&liaison->derniere_reception, maintenant());
    InterlockedExchange64(&liaison->dernier_envoi, 0);
    InterlockedIncrement(&liaison->generation);
    // Appelée par le fil de réception, seul à se servir de l'assemblage
    abandonner_assemblage(&liaison->assemblage);
    liaison->morceaux_ecartes = 0;
    if (liaison->silence_max_ms) {
        DWORD delai = liaison->silence_max_ms;
        setsockopt(liaison->prise, SOL_SOCKET, SO_SNDTIMEO, (const char *)&delai, sizeof delai);
    }
    ReleaseSRWLockExclusive(&liaison->verrou_envoi);
    // La prise appartient désormais à liaison
    effacer_session(&nouvelle->session);
    free(nouvelle->tampon_reception);
    free(nouvelle->tampon_envoi);
    free(nouvelle);
}

void chiffrer_liaison(Liaison *liaison, const SessionChiffree *session)
{
    AcquireSRWLockExclusive(&liaison->verrou_envoi);
    liaison->session = *session;
    liaison->chiffree = 1;
    ReleaseSRWLockExclusive(&liaison->verrou_envoi);
}

int liaison_falsifiee(Liaison *liaison)
{
    return InterlockedCompareExchange(&liaison->falsifiee, 0, 0) != 0;
}

static int envoyer_chiffre(Liaison *liaison, const uint8_t entete[TAILLE_ENTETE_MESSAGE], const uint8_t *contenu,
                           uint32_t longueur)
{
    size_t total = TAILLE_ENTETE_MESSAGE + (size_t)longueur + TAILLE_MAC;
    if (total > liaison->taille_tampon_envoi) {
        uint8_t *tampon = realloc(liaison->tampon_envoi, total);
        if (!tampon)
            return 0;
        liaison->tampon_envoi = tampon;
        liaison->taille_tampon_envoi = total;
    }
    uint8_t *bloc = liaison->tampon_envoi;
    memcpy(bloc, entete, TAILLE_ENTETE_MESSAGE);
    uint8_t *chiffre = bloc + TAILLE_ENTETE_MESSAGE;
    return chiffrer_message(&liaison->session.envoi, entete, TAILLE_ENTETE_MESSAGE, contenu, longueur, chiffre,
                            chiffre + longueur) &&
           envoyer_tout(liaison, bloc, total);
}

static int envoyer_sous_verrou(Liaison *liaison, uint16_t type, const uint8_t *contenu, uint32_t longueur)
{
    uint8_t entete[TAILLE_ENTETE_MESSAGE];
    ecrire_entete_message(entete, type, longueur);
    int envoye = liaison->chiffree ? envoyer_chiffre(liaison, entete, contenu, longueur)
                                   : envoyer_tout(liaison, entete, sizeof entete) &&
                                         (longueur == 0 || envoyer_tout(liaison, contenu, longueur));
    if (envoye)
        InterlockedExchange64(&liaison->dernier_envoi, maintenant());
    return envoye;
}

// Un grand message ne tient verrou_envoi que le temps d'un morceau
static int envoyer_en_morceaux(Liaison *liaison, uint16_t type, const uint8_t *contenu, uint32_t longueur)
{
    AcquireSRWLockExclusive(&liaison->verrou_grands);
    if (!liaison->tampon_morceau)
        liaison->tampon_morceau = malloc(TAILLE_ENTETE_MORCEAU + TAILLE_MORCEAU);
    int envoye = liaison->tampon_morceau != NULL;
    LONG generation = InterlockedCompareExchange(&liaison->generation, 0, 0);
    for (uint32_t position = 0; envoye && position < longueur; position += TAILLE_MORCEAU) {
        uint32_t taille = longueur - position < TAILLE_MORCEAU ? longueur - position : TAILLE_MORCEAU;
        EnteteMorceau e = { type, longueur, position };
        ecrire_entete_morceau(&e, liaison->tampon_morceau);
        memcpy(liaison->tampon_morceau + TAILLE_ENTETE_MORCEAU, contenu + position, taille);
        while (InterlockedCompareExchange(&liaison->petits_en_attente, 0, 0) > 0)
            SwitchToThread();
        AcquireSRWLockExclusive(&liaison->verrou_envoi);
        // Après une reprise, l'autre poste ne connaît pas le début du message : la suite serait écartée
        envoye = generation == liaison->generation &&
                 envoyer_sous_verrou(liaison, MESSAGE_MORCEAU, liaison->tampon_morceau, TAILLE_ENTETE_MORCEAU + taille);
        ReleaseSRWLockExclusive(&liaison->verrou_envoi);
    }
    ReleaseSRWLockExclusive(&liaison->verrou_grands);
    return envoye;
}

int envoyer_message(Liaison *liaison, uint16_t type, const uint8_t *contenu, uint32_t longueur)
{
    // Dans le trou noir des essais, le message se perd comme sur un réseau coupé. Une fois la coupure constatée et
    // la prise fermée, l'envoi échoue, comme sur un vrai réseau.
    if (dans_le_trou_noir(liaison) && liaison->prise != INVALID_SOCKET)
        return 1;
    if (longueur > TAILLE_MORCEAU)
        return envoyer_en_morceaux(liaison, type, contenu, longueur);
    InterlockedIncrement(&liaison->petits_en_attente);
    AcquireSRWLockExclusive(&liaison->verrou_envoi);
    InterlockedDecrement(&liaison->petits_en_attente);
    int envoye = envoyer_sous_verrou(liaison, type, contenu, longueur);
    ReleaseSRWLockExclusive(&liaison->verrou_envoi);
    return envoye;
}

static int recevoir_un_message(Liaison *liaison, uint16_t *type, const uint8_t **contenu, uint32_t *longueur);

int recevoir_message(Liaison *liaison, uint16_t *type, const uint8_t **contenu, uint32_t *longueur)
{
    for (;;) {
        if (!recevoir_un_message(liaison, type, contenu, longueur))
            return 0;
        // Dans le trou noir des essais, ce qui arrive est ignoré : pour ce poste, l'autre se tait
        if (dans_le_trou_noir(liaison))
            continue;
        InterlockedExchange64(&liaison->derniere_reception, maintenant());
        if (*type != MESSAGE_MORCEAU)
            return 1;
        int complet = assembler_morceau(&liaison->assemblage, *contenu, *longueur, type, contenu, longueur);
        if (complet > 0) {
            liaison->morceaux_ecartes = 0;
            return 1;
        }
        // Morceaux d'un message dont le début s'est perdu (trou noir des essais) : écartés jusqu'au suivant
        if (complet < 0 && liaison->morceaux_ecartes++ == 0)
            printf("Morceau de message écarté : il ne suit pas le message en cours\n");
    }
}

static int recevoir_un_message(Liaison *liaison, uint16_t *type, const uint8_t **contenu, uint32_t *longueur)
{
    uint8_t entete[TAILLE_ENTETE_MESSAGE];
    if (!recevoir_tout(liaison, entete, sizeof entete))
        return 0;
    if (!lire_entete_message(entete, type, longueur)) {
        noter_coupure(liaison, COUPURE_MESSAGE_REFUSE, 0);
        return 0;
    }
    if (*longueur > liaison->taille_tampon) {
        uint8_t *tampon = realloc(liaison->tampon_reception, *longueur);
        if (!tampon)
            return 0;
        liaison->tampon_reception = tampon;
        liaison->taille_tampon = *longueur;
    }
    if (*longueur > 0 && !recevoir_tout(liaison, liaison->tampon_reception, *longueur))
        return 0;
    if (liaison->chiffree) {
        // Déchiffré sur place. Un message refusé coupe la liaison : rien de ce qui suit n'est plus sûr.
        uint8_t mac[TAILLE_MAC];
        if (!recevoir_tout(liaison, mac, sizeof mac))
            return 0;
        if (!dechiffrer_message(&liaison->session.reception, entete, sizeof entete, liaison->tampon_reception,
                                *longueur, mac, liaison->tampon_reception)) {
            noter_coupure(liaison, COUPURE_MESSAGE_REFUSE, 0);
            InterlockedExchange(&liaison->falsifiee, 1);
            shutdown(liaison->prise, SD_BOTH);
            return 0;
        }
    }
    *contenu = liaison->tampon_reception;
    return 1;
}

int message_arrive(Liaison *liaison, uint32_t longueur)
{
    fd_set lisibles;
    FD_ZERO(&lisibles);
    FD_SET(liaison->prise, &lisibles);
    struct timeval aucune_attente = { 0, 0 };
    const int pretes = select(0, &lisibles, NULL, NULL, &aucune_attente);
    if (pretes <= 0)
        return pretes < 0 ? -1 : 0;
    // Lisible sans octet à lire : l'autre poste a fermé
    char octet;
    u_long presents = 0;
    if (recv(liaison->prise, &octet, 1, MSG_PEEK) <= 0 || ioctlsocket(liaison->prise, FIONREAD, &presents) != 0)
        return -1;
    return presents >= TAILLE_ENTETE_MESSAGE + longueur + (liaison->chiffree ? TAILLE_MAC : 0);
}

void couper_liaison(Liaison *liaison)
{
    if (!liaison)
        return;
    noter_coupure(liaison, COUPURE_ICI, 0);
    shutdown(liaison->prise, SD_BOTH);
}

void fermer_liaison(Liaison *liaison)
{
    if (!liaison)
        return;
    if (liaison->fil_presence) {
        // La coupure débloque un envoi de présence en cours ; le fil s'arrête avant que la liaison disparaisse
        InterlockedExchange(&liaison->arret_presence, 1);
        shutdown(liaison->prise, SD_BOTH);
        WaitForSingleObject(liaison->fil_presence, liaison->periode_presence_ms + 6000);
        CloseHandle(liaison->fil_presence);
    }
    closesocket(liaison->prise);
    effacer_session(&liaison->session);
    free(liaison->tampon_reception);
    free(liaison->tampon_envoi);
    free(liaison->tampon_morceau);
    liberer_assemblage(&liaison->assemblage);
    free(liaison);
}
