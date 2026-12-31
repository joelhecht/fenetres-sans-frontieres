#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>

#include "decouverte.h"

#include "annonce.h"
#include "diffusion.h"

#include <stdio.h>
#include <string.h>

#define PERIODE_ANNONCE_MS 1000
#define PERIODE_QUESTION_MS 5000
#define PERIODE_RESEAUX_MS 10000  // les cartes et leurs adresses sont relues de temps en temps : le Wi-Fi a pu changer

typedef struct {
    PosteAnnonce poste;
    ULONGLONG instant;
    int journalise;
} Entree;

static SOCKET prise = INVALID_SOCKET;
static uint16_t port_tcp;
static char nom_ici[TAILLE_MAX_NOM_POSTE];
static volatile LONG annoncer = 0;
static int (*poste_connu)(const char *nom);
static SRWLOCK verrou = SRWLOCK_INIT;
static Entree entrees[MAX_POSTES_ANNONCES];
static int nb_entrees;

static struct in_addr diffusions[MAX_DIFFUSIONS];
static int nb_diffusions;
static ULONGLONG reseaux_lus;

static SRWLOCK verrou_interroges = SRWLOCK_INIT;
static struct in_addr interroges[MAX_INTERROGES];
static int nb_interroges;

// État de ce poste, donné dans les réponses aux questions
static SRWLOCK verrou_etat = SRWLOCK_INIT;
static EtatPresence etat_ici = PRESENCE_LIBRE;
static char lie_a_ici[TAILLE_MAX_NOM_POSTE];

static void diffuser(void)
{
    if (GetTickCount64() - reseaux_lus >= PERIODE_RESEAUX_MS || nb_diffusions == 0) {
        nb_diffusions = adresses_de_diffusion(diffusions, MAX_DIFFUSIONS);
        reseaux_lus = GetTickCount64();
    }
    uint8_t message[TAILLE_MAX_ANNONCE];
    size_t taille = ecrire_annonce(nom_ici, port_tcp, message, sizeof message);
    if (taille)
        diffuser_message(prise, diffusions, nb_diffusions, PORT_ANNONCES, message, (int)taille);
}

// La réponse part directement à l'auteur de la question, à son adresse et à son port
static void repondre(const struct sockaddr_in *auteur)
{
    uint8_t reponse[TAILLE_MAX_REPONSE];
    AcquireSRWLockShared(&verrou_etat);
    size_t taille = ecrire_reponse(nom_ici, etat_ici, lie_a_ici, port_tcp, reponse, sizeof reponse);
    ReleaseSRWLockShared(&verrou_etat);
    if (taille)
        sendto(prise, (const char *)reponse, (int)taille, 0, (const struct sockaddr *)auteur, sizeof *auteur);
}

static void recevoir(void)
{
    uint8_t message[TAILLE_MAX_REPONSE + 1];
    struct sockaddr_in source = {0};
    int longueur_source = sizeof source;
    int taille = recvfrom(prise, (char *)message, sizeof message, 0, (struct sockaddr *)&source, &longueur_source);
    if (taille <= 0)
        return;
    uint32_t version;
    if (lire_question(message, (size_t)taille, &version)) {
        repondre(&source);
        return;
    }
    PosteAnnonce poste = {0};
    // Une annonce vient d'un poste qui cherche ; une réponse dit l'état de son auteur
    int annonce = lire_annonce(message, (size_t)taille, poste.nom, sizeof poste.nom, &poste.port, &version);
    if (!annonce &&
        !lire_reponse(message, (size_t)taille, poste.nom, &poste.etat, poste.lie_a, &poste.port, &version))
        return;
    if (_stricmp(poste.nom, nom_ici) == 0 || !inet_ntop(AF_INET, &source.sin_addr, poste.adresse, sizeof poste.adresse))
        return;
    AcquireSRWLockExclusive(&verrou);
    int k = 0;
    while (k < nb_entrees &&
           !(_stricmp(entrees[k].poste.nom, poste.nom) == 0 && strcmp(entrees[k].poste.adresse, poste.adresse) == 0))
        k++;
    if (k == nb_entrees) {
        // Table pleine : l'entrée la plus ancienne laisse sa place
        if (nb_entrees < MAX_POSTES_ANNONCES) {
            nb_entrees++;
        } else {
            k = 0;
            for (int j = 1; j < nb_entrees; j++)
                if (entrees[j].instant < entrees[k].instant)
                    k = j;
        }
        entrees[k].journalise = 0;
    } else if (entrees[k].poste.port != poste.port) {
        entrees[k].journalise = 0;
    }
    entrees[k].poste = poste;
    entrees[k].instant = GetTickCount64();
    int a_journaliser = !entrees[k].journalise;
    entrees[k].journalise = 1;
    ReleaseSRWLockExclusive(&verrou);
    if (a_journaliser)
        printf("%s de %s depuis %s, port %u%s%s\n", annonce ? "Annonce" : "Réponse", poste.nom, poste.adresse,
               (unsigned)poste.port,
               version != VERSION_PROTOCOLE ? " (autre version du programme)" : "",
               poste_connu && !poste_connu(poste.nom) ? " : poste non appairé ou suspendu, pas de tentative" : "");
}

static DWORD WINAPI faire_vivre(LPVOID parametre)
{
    (void)parametre;
    ULONGLONG prochaine = 0, prochaine_question = 0;
    for (;;) {
        ULONGLONG maintenant = GetTickCount64();
        if (InterlockedCompareExchange(&annoncer, 0, 0) && maintenant >= prochaine) {
            diffuser();
            prochaine = maintenant + PERIODE_ANNONCE_MS;
            // Un poste lié ailleurs ne s'annonce pas : la question le fait répondre, avec son état
            if (maintenant >= prochaine_question) {
                uint8_t question[TAILLE_QUESTION];
                size_t n = ecrire_question(question, sizeof question);
                if (n) {
                    diffuser_message(prise, diffusions, nb_diffusions, PORT_ANNONCES, question, (int)n);
                    AcquireSRWLockShared(&verrou_interroges);
                    diffuser_message(prise, interroges, nb_interroges, PORT_ANNONCES, question, (int)n);
                    ReleaseSRWLockShared(&verrou_interroges);
                }
                prochaine_question = maintenant + PERIODE_QUESTION_MS;
            }
        }
        fd_set lisibles;
        FD_ZERO(&lisibles);
        FD_SET(prise, &lisibles);
        struct timeval attente = {0, 200 * 1000};
        int pretes = select(0, &lisibles, NULL, NULL, &attente);
        if (pretes == SOCKET_ERROR)
            Sleep(200);
        else if (pretes > 0)
            recevoir();
    }
}

int demarrer_decouverte(const char *nom, uint16_t port, int (*connu)(const char *nom))
{
    strcpy_s(nom_ici, sizeof nom_ici, nom);
    poste_connu = connu;
    port_tcp = port;
    prise = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (prise == INVALID_SOCKET)
        return 0;
    // Le port n'est pas partagé : un autre programme ne peut pas s'y attacher en même temps
    BOOL oui = TRUE;
    setsockopt(prise, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&oui, sizeof oui);
    setsockopt(prise, SOL_SOCKET, SO_BROADCAST, (const char *)&oui, sizeof oui);
    struct sockaddr_in adresse = {0};
    adresse.sin_family = AF_INET;
    adresse.sin_addr.s_addr = htonl(INADDR_ANY);
    adresse.sin_port = htons(PORT_ANNONCES);
    if (bind(prise, (struct sockaddr *)&adresse, sizeof adresse) == SOCKET_ERROR) {
        closesocket(prise);
        prise = INVALID_SOCKET;
        return 0;
    }
    HANDLE fil = CreateThread(NULL, 0, faire_vivre, NULL, 0, NULL);
    if (!fil) {
        closesocket(prise);
        prise = INVALID_SOCKET;
        return 0;
    }
    CloseHandle(fil);
    return 1;
}

void annoncer_ce_poste(int oui)
{
    InterlockedExchange(&annoncer, oui ? 1 : 0);
}

void interroger_aussi(const char *const *adresses, int nombre)
{
    AcquireSRWLockExclusive(&verrou_interroges);
    nb_interroges = 0;
    for (int k = 0; k < nombre && nb_interroges < MAX_INTERROGES; k++) {
        struct in_addr lue;
        int deja = inet_pton(AF_INET, adresses[k], &lue) != 1;
        for (int j = 0; j < nb_interroges && !deja; j++)
            deja = interroges[j].s_addr == lue.s_addr;
        if (!deja)
            interroges[nb_interroges++] = lue;
    }
    ReleaseSRWLockExclusive(&verrou_interroges);
}

void decrire_presence(EtatPresence etat, const char *lie_a)
{
    AcquireSRWLockExclusive(&verrou_etat);
    etat_ici = etat;
    strcpy_s(lie_a_ici, sizeof lie_a_ici, etat == PRESENCE_LIE && lie_a ? lie_a : "");
    // Un poste lié sans nom ne se dirait pas : il passe pour libre
    if (etat == PRESENCE_LIE && !lie_a_ici[0])
        etat_ici = PRESENCE_LIBRE;
    ReleaseSRWLockExclusive(&verrou_etat);
}

int postes_annonces(PosteAnnonce *postes, int max)
{
    ULONGLONG maintenant = GetTickCount64();
    int n = 0;
    AcquireSRWLockShared(&verrou);
    // Tri par ancienneté, au plus MAX_POSTES_ANNONCES entrées : un tri par insertion suffit
    int ordre[MAX_POSTES_ANNONCES];
    for (int k = 0; k < nb_entrees; k++) {
        if (maintenant - entrees[k].instant >= DUREE_ANNONCE_MS)
            continue;
        int j = n++;
        while (j > 0 && entrees[ordre[j - 1]].instant < entrees[k].instant) {
            ordre[j] = ordre[j - 1];
            j--;
        }
        ordre[j] = k;
    }
    if (n > max)
        n = max;
    for (int k = 0; k < n; k++)
        postes[k] = entrees[ordre[k]].poste;
    ReleaseSRWLockShared(&verrou);
    return n;
}
