// Recherche et téléchargement d'une version sur le site officiel, joué ici par un petit serveur local :
// version plus récente, identique, plus ancienne, fichiers modifiés, coupure en route, site injoignable.
#include "site_officiel.h"

#include "accord_mise_a_jour.h"
#include "cle_privee.h"
#include "menage_essai.h"

#include <ws2tcpip.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int nb_verifications, nb_echecs;
#define VERIFIER(condition)                                                  \
    do {                                                                     \
        nb_verifications++;                                                  \
        if (!(condition)) {                                                  \
            printf("Échec ligne %d : %s\n", __LINE__, #condition);           \
            nb_echecs++;                                                     \
        }                                                                    \
    } while (0)

#define TAILLE_PAQUET (3 * 1024 * 1024 + 1234)
static uint8_t paquet[TAILLE_PAQUET];
static uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE + 100];
static uint32_t taille_signe;
static ClesSignature cles;
static WCHAR dossier[MAX_PATH], versions[128];
static EchangeLocal local;

// --- Le site

static SOCKET ecoute;
static volatile LONG couper_apres;       // octets du paquet envoyés avant la coupure ; 0 : aucune
static volatile LONG sans_reprise;       // répond toujours par le paquet entier
static volatile LONG descriptif_absent;  // réponse 404
static volatile LONG nb_recherches, nb_paquets;
static volatile LONG dernier_depart;     // premier octet demandé
static char demande_vue[2048];           // dernière demande du descriptif

static void repondre(SOCKET s, const char *entete, const uint8_t *corps, int taille)
{
    send(s, entete, (int)strlen(entete), 0);
    for (int envoyes = 0, n; envoyes < taille; envoyes += n)
        if ((n = send(s, (const char *)corps + envoyes, taille - envoyes, 0)) <= 0)
            return;
}

// Comme GitHub : chaque adresse publique renvoie vers une autre
static void servir(SOCKET s)
{
    char lu[2048], entete[512];
    int total = 0, n;
    while (total < (int)sizeof lu - 1 && (n = recv(s, lu + total, (int)sizeof lu - 1 - total, 0)) > 0) {
        total += n;
        lu[total] = 0;
        if (strstr(lu, "\r\n\r\n"))
            break;
    }
    lu[total] = 0;
    if (strstr(lu, "GET /versions/latest/download/windows-x64.paquet.descriptif ")) {
        InterlockedIncrement(&nb_recherches);
        strcpy_s(demande_vue, sizeof demande_vue, lu);
        repondre(s, descriptif_absent ? "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                                      : "HTTP/1.1 302 Found\r\nLocation: /depot/descriptif\r\nContent-Length: 0\r\n"
                                        "Connection: close\r\n\r\n", NULL, 0);
    } else if (strstr(lu, "GET /depot/descriptif ")) {
        sprintf_s(entete, sizeof entete, "HTTP/1.1 200 OK\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
                  taille_signe);
        repondre(s, entete, signe, (int)taille_signe);
    } else if (strstr(lu, "GET /versions/download/v99.0.0/windows-x64.paquet ")) {
        repondre(s, "HTTP/1.1 302 Found\r\nLocation: /depot/paquet\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                 NULL, 0);
    } else if (strstr(lu, "GET /depot/paquet ")) {
        const char *plage = strstr(lu, "Range: bytes=");
        const int depart = plage ? atoi(plage + 13) : 0;
        InterlockedIncrement(&nb_paquets);
        InterlockedExchange(&dernier_depart, depart);
        const int debut = sans_reprise ? 0 : depart, reste = TAILLE_PAQUET - debut;
        sprintf_s(entete, sizeof entete, "HTTP/1.1 %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                  debut ? "206 Partial Content" : "200 OK", reste);
        repondre(s, entete, paquet + debut, couper_apres && couper_apres < reste ? couper_apres : reste);
    } else {
        repondre(s, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", NULL, 0);
    }
    shutdown(s, SD_SEND);
    while (recv(s, lu, sizeof lu, 0) > 0)
        ;
    closesocket(s);
}

static DWORD WINAPI servir_le_site(LPVOID parametre)
{
    (void)parametre;
    for (SOCKET s; (s = accept(ecoute, NULL, NULL)) != INVALID_SOCKET;)
        servir(s);
    return 0;
}

static void ouvrir_le_site(void)
{
    struct sockaddr_in ou = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int taille = sizeof ou;
    WSADATA donnees;
    VERIFIER(WSAStartup(MAKEWORD(2, 2), &donnees) == 0);
    ecoute = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    VERIFIER(bind(ecoute, (struct sockaddr *)&ou, sizeof ou) == 0 && listen(ecoute, 5) == 0 &&
             getsockname(ecoute, (struct sockaddr *)&ou, &taille) == 0);
    swprintf(versions, _countof(versions), L"http://127.0.0.1:%u/versions", ntohs(ou.sin_port));
    CloseHandle(CreateThread(NULL, 0, servir_le_site, NULL, 0, NULL));
}

// --- Ce qui est publié

static int lire_memoire(void *contexte, uint8_t *tampon, int taille)
{
    uint32_t *position = contexte;
    const uint32_t reste = TAILLE_PAQUET - *position, n = reste < (uint32_t)taille ? reste : (uint32_t)taille;
    memcpy(tampon, paquet + *position, n);
    *position += n;
    return (int)n;
}

static void publier(uint16_t majeure, uint16_t mineure, uint16_t correctif, uint16_t construction_minimale)
{
    DescriptifPaquet d = { .fiche = fiche_de_ce_programme(), .protocole = 60,
                           .systeme_minimal = { 10, 0, construction_minimale } };
    uint8_t descriptif[TAILLE_MAX_DESCRIPTIF];
    uint32_t position = 0;
    if (construction_minimale == 65001)
        strcpy_s(d.nom_systeme, sizeof d.nom_systeme, "Windows 12 30H1");
    d.fiche.majeure = majeure;
    d.fiche.mineure = mineure;
    d.fiche.correctif = correctif;
    VERIFIER(calculer_empreinte(lire_memoire, &position, &d.taille, d.empreinte));
    taille_signe = (uint32_t)signer_descriptif(&cles, descriptif, ecrire_descriptif(&d, descriptif), signe);
    VERIFIER(taille_signe > 0);
}

static EtapeSite interroger(VersionDuSite *trouvee)
{
    return interroger_le_site(versions, &local, trouvee);
}

static void chercher(void)
{
    const FichePoste ici = fiche_de_ce_programme();
    VersionDuSite trouvee;
    publier(99, 0, 0, 19041);
    VERIFIER(interroger(&trouvee) == SITE_DISPONIBLE && trouvee.descriptif.fiche.majeure == 99);
    // Ce poste ne dit rien de lui
    char nom[64];
    DWORD taille = sizeof nom;
    GetComputerNameA(nom, &taille);
    VERIFIER(!strstr(demande_vue, nom) && !strstr(demande_vue, "Cookie") && !strstr(demande_vue, "Referer"));

    publier(ici.majeure, ici.mineure, ici.correctif, 19041);
    VERIFIER(interroger(&trouvee) == SITE_A_JOUR);
    publier(0, 0, 1, 19041);
    VERIFIER(interroger(&trouvee) == SITE_A_JOUR);
    publier(99, 0, 0, 65000);
    VERIFIER(interroger(&trouvee) == SITE_WINDOWS_TROP_ANCIEN);

    publier(99, 0, 0, 19041);
    signe[TAILLE_SIGNATURE + 2] ^= 1;
    VERIFIER(interroger(&trouvee) == SITE_REFUSE);
    taille_signe = TAILLE_MAX_DESCRIPTIF_SIGNE + 50;
    VERIFIER(interroger(&trouvee) == SITE_REFUSE);
    taille_signe = 0;
    VERIFIER(interroger(&trouvee) == SITE_REFUSE);

    descriptif_absent = 1;
    VERIFIER(interroger(&trouvee) == SITE_INJOIGNABLE);
    descriptif_absent = 0;
    // Personne n'écoute sur ce port
    VERIFIER(interroger_le_site(L"http://127.0.0.1:1/versions", &local, &trouvee) == SITE_INJOIGNABLE);
}

static int bien_recu(const WCHAR *chemin)
{
    static uint8_t lu[TAILLE_PAQUET + 1];
    DWORD lus = 0;
    HANDLE f = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    ReadFile(f, lu, sizeof lu, &lus, NULL);
    CloseHandle(f);
    return lus == TAILLE_PAQUET && memcmp(lu, paquet, TAILLE_PAQUET) == 0;
}

static void telecharger(void)
{
    VersionDuSite trouvee;
    WCHAR recu[MAX_PATH] = L"";
    volatile LONG pourcent = 0;
    publier(99, 0, 0, 19041);
    VERIFIER(interroger(&trouvee) == SITE_DISPONIBLE);
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_RECUE);
    VERIFIER(bien_recu(recu) && pourcent == 100);

    // Coupure, puis reprise là où elle a eu lieu
    effacer_paquet_recu(dossier);
    couper_apres = 1000000;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_INTERROMPUE);
    VERIFIER(pourcent > 0 && pourcent < 100);
    couper_apres = 0;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_RECUE);
    VERIFIER(dernier_depart > 0 && dernier_depart <= 1000000 && bien_recu(recu));

    // Même coupure, avec un site qui ne donne que le paquet entier
    effacer_paquet_recu(dossier);
    couper_apres = 1000000;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_INTERROMPUE);
    couper_apres = 0;
    sans_reprise = 1;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_RECUE && bien_recu(recu));
    sans_reprise = 0;

    // Début abîmé pendant la coupure : le paquet est repris en entier
    effacer_paquet_recu(dossier);
    couper_apres = 1000000;
    paquet[10] ^= 1;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_INTERROMPUE);
    couper_apres = 0;
    paquet[10] ^= 1;
    LONG avant = nb_paquets;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_RECUE && bien_recu(recu));
    VERIFIER(nb_paquets - avant == 2 && dernier_depart == 0);

    // Paquet modifié : refusé, et rien n'en reste
    effacer_paquet_recu(dossier);
    paquet[TAILLE_PAQUET / 2] ^= 1;
    VERIFIER(telecharger_du_site(versions, &local, &trouvee, recu, &pourcent) == MISE_A_JOUR_REFUSEE);
    paquet[TAILLE_PAQUET / 2] ^= 1;
    swprintf(recu, MAX_PATH, L"%ls\\recu\\mise_a_jour.paquet", dossier);
    VERIFIER(GetFileAttributesW(recu) == INVALID_FILE_ATTRIBUTES);
    wcscat_s(recu, MAX_PATH, L".partiel");
    VERIFIER(GetFileAttributesW(recu) == INVALID_FILE_ATTRIBUTES);

    VERIFIER(telecharger_du_site(L"http://127.0.0.1:1/versions", &local, &trouvee, recu, &pourcent) ==
             MISE_A_JOUR_SANS_PROGRES);
    effacer_paquet_recu(dossier);
}

// --- Le fil du site, tel que l'icône le voit

static volatile LONG semaine_voulue = 1, nb_installations;

static int chaque_semaine(void)
{
    return semaine_voulue;
}

static int service_absent(const WCHAR *recu)
{
    VERIFIER(bien_recu(recu));
    InterlockedIncrement(&nb_installations);
    return 0;
}

static SuiviSite attendre(EtapeSite voulue)
{
    SuiviSite s;
    for (int k = 0; k < 500; k++, Sleep(20)) {
        lire_le_suivi_du_site(&s);
        if (s.etape == (uint32_t)voulue)
            break;
    }
    return s;
}

static void suivre(void)
{
    const FichePoste aucune = { 0 };
    publier(99, 0, 0, 19041);
    const ReglagesSite reglages = { .versions = versions, .local = local, .installer = service_absent,
                                    .chaque_semaine = chaque_semaine, .attente_au_depart_ms = 200 };
    VERIFIER(demarrer_le_site_officiel(&reglages));

    // Première recherche automatique : la version est à signaler, une seule fois
    SuiviSite s = attendre(SITE_DISPONIBLE);
    VERIFIER(s.etape == SITE_DISPONIBLE && s.a_signaler && s.version.majeure == 99);
    demander_au_site(DEMANDE_SIGNALEE, &s.version);
    lire_le_suivi_du_site(&s);
    VERIFIER(!s.a_signaler);
    RechercheSite derniere;
    VERIFIER(charger_recherche_du_site(dossier, &derniere) && derniere.date && derniere.signalee.majeure == 99);
    uint8_t garde[TAILLE_MAX_DESCRIPTIF_SIGNE];
    VERIFIER(charger_descriptif_du_site(dossier, garde) == taille_signe);

    // Coupure : la version reste disponible, et l'installation se redemande
    couper_apres = 1000000;
    demander_au_site(DEMANDE_INSTALLER, &aucune);  // autre version : sans effet
    lire_le_suivi_du_site(&s);
    VERIFIER(s.etape == SITE_DISPONIBLE);
    demander_au_site(DEMANDE_INSTALLER, &s.version);
    VERIFIER(attendre(SITE_COUPURE).etape == SITE_COUPURE);
    couper_apres = 0;
    demander_au_site(DEMANDE_INSTALLER, &s.version);
    VERIFIER(attendre(SITE_DISPONIBLE).etape == SITE_DISPONIBLE && nb_installations == 1);
    // Le service n'a pas répondu : l'échec est à montrer, et la version n'est pas proposée au nom de l'autre poste
    SuiviMiseAJour suivi;
    lire_le_suivi(&suivi);
    VERIFIER(suivi.etape == MISE_A_JOUR_AUCUNE && suivi.a_montrer && suivi.resultat.issue == INSTALLATION_ANNULEE &&
             suivi.resultat.version.majeure == 99);

    descriptif_absent = 1;
    demander_au_site(DEMANDE_CHERCHER, &aucune);
    VERIFIER(attendre(SITE_INJOIGNABLE).etape == SITE_INJOIGNABLE);
    descriptif_absent = 0;
    publier(0, 0, 1, 19041);
    demander_au_site(DEMANDE_CHERCHER, &aucune);
    VERIFIER(attendre(SITE_A_JOUR).etape == SITE_A_JOUR);
    VERIFIER(nb_recherches > 0);
    // Windows trop ancien : nommé par le descriptif, sinon par son numéro
    publier(99, 0, 0, 65001);
    demander_au_site(DEMANDE_CHERCHER, &aucune);
    VERIFIER(strcmp(attendre(SITE_WINDOWS_TROP_ANCIEN).windows, "Windows 12 30H1") == 0);
    publier(99, 0, 0, 65000);
    demander_au_site(DEMANDE_CHERCHER, &aucune);
    VERIFIER(strcmp(attendre(SITE_WINDOWS_TROP_ANCIEN).windows, "Windows 11 (65000)") == 0);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, NULL, _IONBF, 0);
    WCHAR temporaire[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    swprintf(dossier, MAX_PATH, L"%lsessai_site_officiel", temporaire);
    const WCHAR *const DOSSIERS[] = { dossier };
    if (!nettoyer_avant_essai(L"site_officiel", DOSSIERS, 1))
        return 1;
    VERIFIER(CreateDirectoryW(dossier, NULL));
    suivre_les_mises_a_jour(dossier);

    uint8_t alea[TAILLE_ALEA_CLE] = { 9 }, fichier[TAILLE_FICHIER_CLE];
    ClePublique publique;
    VERIFIER(creer_cle_privee(alea, "clé d'essai", (CoutMotDePasse){ 8, 1 }, fichier, &publique));
    VERIFIER(ouvrir_cle_privee(fichier, sizeof fichier, "clé d'essai", &cles) == CLE_OUVERTE);
    local = (EchangeLocal){ .dossier = dossier, .cles = &cles.publique, .nb_cles = 1 };
    for (size_t k = 0; k < sizeof paquet; k++)
        paquet[k] = (uint8_t)(k * 7 + k / 251);

    ouvrir_le_site();
    chercher();
    telecharger();
    suivre();
    effacer_reste(dossier);
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
