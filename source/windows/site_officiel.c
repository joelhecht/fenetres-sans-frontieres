// Nouvelle version cherchée et téléchargée sur le site officiel (site_officiel.h)
#include "site_officiel.h"

#include <windows.h>
#include <winhttp.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "accord_mise_a_jour.h"

#define DELAI_CONNEXION_MS 10000
#define DELAI_REPONSE_MS 20000
#define DUREE_MAX_TELECHARGEMENT_MS (60 * 60 * 1000)

#define PERIODE_REVEIL_MS (10 * 60 * 1000)
#define PERIODE_RECHERCHE_S (7 * 24 * 3600)
#define ATTENTE_APRES_ECHEC_MS (6 * 3600 * 1000)

// --- Requêtes

typedef struct {
    HINTERNET session, connexion, requete;
    DWORD code;
} Requete;

static void fermer_requete(Requete *r)
{
    HINTERNET poignees[] = { r->requete, r->connexion, r->session };
    for (int k = 0; k < 3; k++)
        if (poignees[k])
            WinHttpCloseHandle(poignees[k]);
    memset(r, 0, sizeof *r);
}

// Rien n'est envoyé sur ce poste ni sur sa version. Les redirections sont suivies, sauf vers une adresse non chiffrée.
static int envoyer_requete(const WCHAR *adresse, uint32_t depuis, Requete *r)
{
    WCHAR hote[256], chemin[1024], reprise[48];
    URL_COMPONENTS parties = { .dwStructSize = sizeof parties, .lpszHostName = hote, .dwHostNameLength = _countof(hote),
                               .lpszUrlPath = chemin, .dwUrlPathLength = _countof(chemin) };
    DWORD sans = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION, taille = sizeof r->code;
    memset(r, 0, sizeof *r);
    if (!WinHttpCrackUrl(adresse, 0, 0, &parties))
        return 0;
    r->session = WinHttpOpen(L"FenetresSansFrontieres", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    if (r->session && WinHttpSetTimeouts(r->session, DELAI_CONNEXION_MS, DELAI_CONNEXION_MS, DELAI_REPONSE_MS,
                                         DELAI_REPONSE_MS))
        r->connexion = WinHttpConnect(r->session, hote, parties.nPort, 0);
    if (r->connexion)
        r->requete = WinHttpOpenRequest(r->connexion, L"GET", chemin, NULL, NULL, NULL,
                                        parties.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    swprintf(reprise, _countof(reprise), L"Range: bytes=%u-", depuis);
    if (r->requete && WinHttpSetOption(r->requete, WINHTTP_OPTION_DISABLE_FEATURE, &sans, sizeof sans) &&
        WinHttpSendRequest(r->requete, depuis ? reprise : NULL, depuis ? (DWORD)-1 : 0, NULL, 0, 0, 0) &&
        WinHttpReceiveResponse(r->requete, NULL) &&
        WinHttpQueryHeaders(r->requete, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &r->code, &taille,
                            NULL))
        return 1;
    printf("Site officiel : pas de réponse (erreur %lu)\n", GetLastError());
    fermer_requete(r);
    return 0;
}

EtapeSite interroger_le_site(const WCHAR *versions, const EchangeLocal *local, VersionDuSite *trouvee)
{
    WCHAR adresse[1024], nom[TAILLE_NOM_PAQUET];
    Requete r;
    const FichePoste ici = fiche_de_ce_programme();
    memset(trouvee, 0, sizeof *trouvee);
    if (!nommer_paquet(ici.systeme, ici.processeur, nom) ||
        swprintf(adresse, _countof(adresse), L"%ls/latest/download/%ls.descriptif", versions, nom) < 0 ||
        !envoyer_requete(adresse, 0, &r))
        return SITE_INJOIGNABLE;
    // Un octet de plus que le maximum : un fichier trop grand se voit
    uint8_t lus[TAILLE_MAX_DESCRIPTIF_SIGNE + 1];
    DWORD total = 0, nombre = 0;
    int complet = r.code == HTTP_STATUS_OK;
    while (complet && total < sizeof lus) {
        complet = WinHttpReadData(r.requete, lus + total, (DWORD)sizeof lus - total, &nombre);
        if (!nombre)
            break;
        total += nombre;
    }
    const DWORD code = r.code;
    fermer_requete(&r);
    if (!complet) {
        printf("Site officiel : descriptif non reçu (réponse %lu)\n", code);
        return SITE_INJOIGNABLE;
    }
    const VersionSysteme systeme = systeme_de_ce_poste();
    VerdictPaquet verdict = total > TAILLE_MAX_DESCRIPTIF_SIGNE
                                ? PAQUET_MAL_FORME
                                : lire_descriptif_signe(lus, total, local->cles, local->nb_cles, &trouvee->descriptif);
    if (verdict == PAQUET_ACCEPTE) {
        memcpy(trouvee->signe, lus, total);
        trouvee->taille_signe = total;
        verdict = juger_descriptif(&trouvee->descriptif, &ici, &systeme);
    }
    char numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&trouvee->descriptif.fiche, numero);
    printf("Site officiel : version %s, %s\n", numero,
           verdict == PAQUET_ACCEPTE ? "à installer" : texte_verdict(verdict));
    return verdict == PAQUET_ACCEPTE               ? SITE_DISPONIBLE
           : verdict == PAQUET_PAS_PLUS_RECENT     ? SITE_A_JOUR
           : verdict == PAQUET_SYSTEME_TROP_ANCIEN ? SITE_WINDOWS_TROP_ANCIEN
                                                   : SITE_REFUSE;
}

typedef struct {
    WCHAR adresse[1024];
    volatile const LONG *arret;
    volatile LONG *pourcent;
} Telechargement;

// Continue le fichier à partir de *recus, et le reprend du début si le site ne sait pas donner la suite seule
static int telecharger_vers(void *contexte, HANDLE fichier, uint32_t *recus, uint32_t taille)
{
    const Telechargement *t = contexte;
    const ULONGLONG debut = GetTickCount64();
    static uint8_t tampon[64 * 1024];  // une réception à la fois (mise_a_jour.c)
    Requete r;
    if (!envoyer_requete(t->adresse, *recus, &r))
        return 0;
    int suite = r.code == HTTP_STATUS_OK || (r.code == HTTP_STATUS_PARTIAL_CONTENT && *recus);
    if (!suite)
        printf("Site officiel : paquet non reçu (réponse %lu)\n", r.code);
    if (r.code == HTTP_STATUS_OK && *recus) {
        *recus = 0;
        suite = SetFilePointerEx(fichier, (LARGE_INTEGER){ 0 }, NULL, FILE_BEGIN) && SetEndOfFile(fichier);
    }
    while (suite && *recus < taille) {
        DWORD lus = 0, ecrits = 0;
        const uint32_t reste = taille - *recus;
        suite = !(t->arret && *t->arret) && GetTickCount64() - debut < DUREE_MAX_TELECHARGEMENT_MS &&
                WinHttpReadData(r.requete, tampon, reste < sizeof tampon ? reste : (DWORD)sizeof tampon, &lus) && lus &&
                WriteFile(fichier, tampon, lus, &ecrits, NULL) && ecrits == lus;
        if (suite)
            *recus += lus;
        InterlockedExchange(t->pourcent, (LONG)((uint64_t)*recus * 100 / taille));
    }
    fermer_requete(&r);
    return *recus == taille;
}

IssueMiseAJour telecharger_du_site(const WCHAR *versions, const EchangeLocal *local, const VersionDuSite *voulue,
                                   WCHAR paquet[MAX_PATH], volatile LONG *pourcent)
{
    const FichePoste *v = &voulue->descriptif.fiche;
    Telechargement t = { .arret = local->arret, .pourcent = pourcent };
    WCHAR nom[TAILLE_NOM_PAQUET];
    if (!nommer_paquet(v->systeme, v->processeur, nom) ||
        swprintf(t.adresse, _countof(t.adresse), L"%ls/download/v%u.%u.%u/%ls", versions, v->majeure, v->mineure,
                 v->correctif, nom) < 0)
        return MISE_A_JOUR_SANS_PROGRES;
    return recevoir_du_site(local, voulue->signe, voulue->taille_signe, &voulue->descriptif, telecharger_vers, &t, paquet);
}

// --- Fil du site

static SRWLOCK verrou = SRWLOCK_INIT;
static ReglagesSite ici;
static HANDLE reveil;
static EtapeSite etape = SITE_AU_REPOS;
static VersionDuSite version;
static int a_signaler, recherche_demandee, installation_demandee;
static volatile LONG avancement;

static uint64_t maintenant_en_secondes(void)
{
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return (((uint64_t)t.dwHighDateTime << 32) | t.dwLowDateTime) / 10000000;
}

static int est_signalee(const FichePoste *v)
{
    RechercheSite derniere;
    return charger_recherche_du_site(ici.local.dossier, &derniere) && comparer_versions(&derniere.signalee, v) == 0;
}

// Une version ne se signale qu'une fois, même après un redémarrage
static void noter_signalee(const FichePoste *v)
{
    RechercheSite derniere;
    charger_recherche_du_site(ici.local.dossier, &derniere);
    derniere.signalee = *v;
    enregistrer_recherche_du_site(ici.local.dossier, &derniere);
}

static void changer_etape(EtapeSite nouvelle)
{
    AcquireSRWLockExclusive(&verrou);
    etape = nouvelle;
    ReleaseSRWLockExclusive(&verrou);
}

// Celle de chaque semaine ne montre que ce qu'elle trouve de neuf. Renvoie 0 si le site n'a pas répondu.
static int chercher(int demandee)
{
    VersionDuSite trouvee;
    if (demandee)
        changer_etape(SITE_RECHERCHE);
    const EtapeSite issue = interroger_le_site(ici.versions, &ici.local, &trouvee);
    if (issue != SITE_INJOIGNABLE) {
        RechercheSite derniere;
        charger_recherche_du_site(ici.local.dossier, &derniere);
        derniere.date = maintenant_en_secondes();
        if (demandee && issue == SITE_DISPONIBLE)
            derniere.signalee = trouvee.descriptif.fiche;
        enregistrer_recherche_du_site(ici.local.dossier, &derniere);
    }
    if (issue == SITE_DISPONIBLE)
        enregistrer_descriptif_du_site(ici.local.dossier, trouvee.signe, trouvee.taille_signe);
    const int signaler = !demandee && issue == SITE_DISPONIBLE && !est_signalee(&trouvee.descriptif.fiche);
    AcquireSRWLockExclusive(&verrou);
    if (demandee || issue == SITE_DISPONIBLE) {
        etape = issue;
        version = trouvee;
        a_signaler = signaler;
    }
    ReleaseSRWLockExclusive(&verrou);
    return issue != SITE_INJOIGNABLE;
}

static void installer(void)
{
    WCHAR paquet[MAX_PATH];
    AcquireSRWLockExclusive(&verrou);
    const VersionDuSite voulue = version;
    ReleaseSRWLockExclusive(&verrou);
    IssueMiseAJour issue = telecharger_du_site(ici.versions, &ici.local, &voulue, paquet, &avancement);
    if (issue == MISE_A_JOUR_RECUE && noter_l_installation_du_site(&voulue.descriptif.fiche) && ici.installer &&
        !ici.installer(paquet))
        abandonner_la_mise_a_jour("le service du partage ne répond pas");
    changer_etape(issue == MISE_A_JOUR_RECUE     ? SITE_DISPONIBLE
                  : issue == MISE_A_JOUR_REFUSEE ? SITE_REFUSE
                                                 : SITE_COUPURE);
}

static int recherche_a_faire(void)
{
    RechercheSite derniere;
    if (!ici.chaque_semaine || !ici.chaque_semaine())
        return 0;
    const uint64_t maintenant = maintenant_en_secondes();
    // Une date à venir vient d'une horloge remise à l'heure depuis
    return !charger_recherche_du_site(ici.local.dossier, &derniere) || derniere.date > maintenant ||
           maintenant - derniere.date >= PERIODE_RECHERCHE_S;
}

static DWORD WINAPI suivre_le_site(LPVOID parametre)
{
    (void)parametre;
    ULONGLONG pas_avant = 0;
    DWORD attente = ici.attente_au_depart_ms;
    for (;;) {
        WaitForSingleObject(reveil, attente);
        attente = PERIODE_REVEIL_MS;
        AcquireSRWLockExclusive(&verrou);
        const int recherche = recherche_demandee, installation = installation_demandee;
        recherche_demandee = installation_demandee = 0;
        ReleaseSRWLockExclusive(&verrou);
        if (installation)
            installer();
        else if (recherche)
            chercher(1);
        else if (GetTickCount64() >= pas_avant && recherche_a_faire() && !chercher(0))
            pas_avant = GetTickCount64() + ATTENTE_APRES_ECHEC_MS;
    }
}

// Version trouvée avant ce lancement du partage, si elle est toujours à installer
static void retrouver_la_version(void)
{
    const FichePoste poste = fiche_de_ce_programme();
    const VersionSysteme systeme = systeme_de_ce_poste();
    version.taille_signe = charger_descriptif_du_site(ici.local.dossier, version.signe);
    if (lire_descriptif_signe(version.signe, version.taille_signe, ici.local.cles, ici.local.nb_cles,
                              &version.descriptif) != PAQUET_ACCEPTE ||
        juger_descriptif(&version.descriptif, &poste, &systeme) != PAQUET_ACCEPTE)
        return;
    etape = SITE_DISPONIBLE;
    a_signaler = ici.chaque_semaine && ici.chaque_semaine() && !est_signalee(&version.descriptif.fiche);
}

int demarrer_le_site_officiel(const ReglagesSite *reglages)
{
    ici = *reglages;
    if (!ici.local.dossier || !cles_inscrites(ici.local.cles, ici.local.nb_cles))
        return 0;
    retrouver_la_version();
    HANDLE evenement = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE fil = evenement ? CreateThread(NULL, 0, suivre_le_site, NULL, CREATE_SUSPENDED, NULL) : NULL;
    if (!fil) {
        if (evenement)
            CloseHandle(evenement);
        return 0;
    }
    reveil = evenement;
    ResumeThread(fil);
    CloseHandle(fil);
    return 1;
}

// --- Côté icône

void lire_le_suivi_du_site(SuiviSite *suivi)
{
    memset(suivi, 0, sizeof *suivi);
    AcquireSRWLockShared(&verrou);
    suivi->etape = (uint32_t)etape;
    suivi->a_signaler = (uint32_t)a_signaler;
    suivi->version = version.descriptif.fiche;
    if (etape == SITE_WINDOWS_TROP_ANCIEN) {
        const unsigned construction = version.descriptif.systeme_minimal.construction;
        if (version.descriptif.nom_systeme[0])
            strcpy_s(suivi->windows, sizeof suivi->windows, version.descriptif.nom_systeme);
        else
            sprintf_s(suivi->windows, sizeof suivi->windows, "Windows %d (%u)", construction >= 22000 ? 11 : 10,
                      construction);
    }
    ReleaseSRWLockShared(&verrou);
    if (suivi->etape == SITE_TELECHARGEMENT)
        suivi->pourcent = (uint32_t)avancement;
}

void demander_au_site(DemandeSite demande, const FichePoste *voulue)
{
    int signalee = 0;
    AcquireSRWLockExclusive(&verrou);
    const int occupe = etape == SITE_RECHERCHE || etape == SITE_TELECHARGEMENT;
    const int meme = comparer_versions(voulue, &version.descriptif.fiche) == 0;
    if (demande == DEMANDE_SIGNALEE) {
        signalee = a_signaler && meme;
        if (signalee)
            a_signaler = 0;
    } else if (reveil && !occupe && demande == DEMANDE_CHERCHER) {
        etape = SITE_RECHERCHE;
        recherche_demandee = 1;
        SetEvent(reveil);
    } else if (reveil && meme && demande == DEMANDE_INSTALLER && (etape == SITE_DISPONIBLE || etape == SITE_COUPURE)) {
        etape = SITE_TELECHARGEMENT;
        InterlockedExchange(&avancement, 0);
        a_signaler = 0;
        installation_demandee = 1;
        SetEvent(reveil);
    }
    ReleaseSRWLockExclusive(&verrou);
    if (signalee)
        noter_signalee(voulue);
}
