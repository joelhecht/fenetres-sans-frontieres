// Commandes des postes et des réglages, et connexion à un poste choisi (liste_postes.h)
#include "liste_postes.h"

#include "cles_windows.h"
#include "fenetre_connexion.h"
#include "presents.h"
#include "question_panneau.h"
#include "service.h"
#include "texte_liaison.h"
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

typedef enum {
    ACTION_SUSPENDRE,
    ACTION_REPRENDRE,
    ACTION_OUBLIER,
    ACTION_NE_PLUS_REFUSER,
} Action;

#define DUREE_RECHERCHE_MS 2000  // attente des réponses, pour la ligne de commande

static Rangement rangement;
static PostesAppaires appaires, refuses;
static Reglages reglages;
static Presents presents;
static char nom_ici[TAILLE_MAX_NOM_POSTE];

// Renvoie 0 si le dossier de la machine ou la liste des postes appairés est illisible. Une liste des refusés abîmée
// compte pour vide, comme pour le partage ; des réglages illisibles aussi, mais rien n'y est alors écrit.
static int reglages_lisibles;
static int charger_listes(void)
{
    int ligne;
    DWORD taille = sizeof nom_ici;
    if (!GetComputerNameA(nom_ici, &taille))
        nom_ici[0] = 0;
    if (!rangement_machine(&rangement) || preparer_rangement(&rangement) != RANGEMENT_PRET ||
        !charger_postes_appaires(&rangement, &appaires, &ligne))
        return 0;
    if (!charger_postes_refuses(&rangement, &refuses, &ligne))
        memset(&refuses, 0, sizeof refuses);
    reglages_lisibles = charger_reglages(&rangement, &reglages, &ligne);
    if (!reglages_lisibles)
        memset(&reglages, 0, sizeof reglages);
    return 1;
}

// Liaison établie, ou en train de s'établir (reconnaissance, écrans virtuels en cours de création, appairage)
static int lie_a_quelqu_un(const EtatLiaison *etat)
{
    return etat->etat == LIAISON_CONNEXION || etat->etat == LIAISON_CONNECTEE || etat->etat == LIAISON_COUPEE ||
           etat->etat == LIAISON_APPAIRAGE;
}

static int lie_a(const EtatLiaison *etat, const char *nom)
{
    return lie_a_quelqu_un(etat) && _stricmp(etat->autre, nom) == 0;
}

static void relancer_partage(void)
{
    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE service = gestionnaire ? OpenServiceW(gestionnaire, NOM_SERVICE, SERVICE_USER_DEFINED_CONTROL) : NULL;
    SERVICE_STATUS etat_service;
    if (service)
        ControlService(service, COMMANDE_RELANCER_PARTAGE, &etat_service);
    if (service)
        CloseServiceHandle(service);
    if (gestionnaire)
        CloseServiceHandle(gestionnaire);
}

// Le partage a lu les listes à son lancement : il est relancé pour que le changement compte tout de suite, sauf s'il
// est lié à un autre poste, qu'il garderait sinon pour rien ; le changement comptera à la prochaine liaison
static void faire_relire(const char *nom)
{
    EtatLiaison etat;
    if (lire_etat_liaison(&etat) && lie_a_quelqu_un(&etat) && !lie_a(&etat, nom))
        return;
    relancer_partage();
}

// k : rang dans la liste des postes appairés, ou dans celle des refusés pour ACTION_NE_PLUS_REFUSER
static int appliquer(Action action, int k)
{
    PostesAppaires *liste = action == ACTION_NE_PLUS_REFUSER ? &refuses : &appaires;
    if (k < 0 || k >= liste->nombre)
        return 0;
    char nom[TAILLE_MAX_NOM_POSTE];
    uint8_t cle[TAILLE_CLE];
    strcpy_s(nom, sizeof nom, liste->postes[k].nom);
    memcpy(cle, liste->postes[k].cle, TAILLE_CLE);
    int fait;
    switch (action) {
    case ACTION_SUSPENDRE:
    case ACTION_REPRENDRE:
        fait = suspendre_poste_appaire(&appaires, cle, action == ACTION_SUSPENDRE) &&
               enregistrer_postes_appaires(&rangement, &appaires);
        break;
    case ACTION_OUBLIER:
        fait = retirer_poste_appaire(&appaires, cle) && enregistrer_postes_appaires(&rangement, &appaires);
        break;
    default:
        fait = retirer_poste_appaire(&refuses, cle) && enregistrer_postes_refuses(&rangement, &refuses);
        break;
    }
    if (fait)
        faire_relire(nom);
    return fait;
}

static int chercher_par_nom(const PostesAppaires *liste, const char *nom)
{
    for (int k = 0; k < liste->nombre; k++)
        if (_stricmp(liste->postes[k].nom, nom) == 0)
            return k;
    return -1;
}

// Le port donné avec un candidat ne compte pas
static int chercher_candidat(const char *texte)
{
    char seul[TAILLE_MAX_ADRESSE], candidat[TAILLE_MAX_ADRESSE];
    separer_port(texte, seul);
    for (int k = 0; k < reglages.nb_candidats; k++) {
        separer_port(reglages.candidats[k], candidat);
        if (_stricmp(candidat, seul) == 0)
            return k;
    }
    return -1;
}

// Le poste occupé (lié à un autre que ce poste-ci, ou en pause) ne peut pas être choisi
static int presence_occupee(const PostePresent *present)
{
    return present && (present->etat == PRESENCE_PAUSE ||
                       (present->etat == PRESENCE_LIE && _stricmp(present->lie_a, nom_ici) != 0));
}

// Les réglages sont relus juste avant d'être réécrits : le partage a pu y noter une liaison entre-temps
static int relire_reglages(void)
{
    int ligne;
    reglages_lisibles = charger_reglages(&rangement, &reglages, &ligne);
    return reglages_lisibles;
}

// Note le choix, puis le partage est relancé : il ne tente que ce poste jusqu'à la liaison avec lui. port : 0 s'il n'a
// pas été donné.
static int choisir(const char *nom, const char *adresse, uint16_t port)
{
    if (strlen(nom) >= TAILLE_MAX_NOM_POSTE || !relire_reglages())
        return 0;
    strcpy_s(reglages.choix, sizeof reglages.choix, nom);
    strcpy_s(reglages.adresse_choix, sizeof reglages.adresse_choix, adresse && strcmp(adresse, nom) ? adresse : "");
    reglages.port_choix = port;
    reglages.ecoute_seule = 0;
    if (!enregistrer_reglages(&rangement, &reglages))
        return 0;
    relancer_partage();
    return 1;
}

static int ajouter_candidat(const char *texte)
{
    if (!adresse_valide(texte, strlen(texte)) || !relire_reglages())
        return 0;
    // Déjà dans la liste, il prend le port donné cette fois
    int k = chercher_candidat(texte);
    if (k >= 0 && _stricmp(reglages.candidats[k], texte) == 0)
        return 1;
    if (k < 0 && reglages.nb_candidats == MAX_CANDIDATS)
        return 0;
    strcpy_s(reglages.candidats[k >= 0 ? k : reglages.nb_candidats++], TAILLE_MAX_ADRESSE, texte);
    if (!enregistrer_reglages(&rangement, &reglages))
        return 0;
    char seul[TAILLE_MAX_ADRESSE];
    separer_port(texte, seul);
    faire_relire(seul);
    return 1;
}

static int retirer_candidat(const char *texte)
{
    if (!relire_reglages())
        return 0;
    int k = chercher_candidat(texte);
    if (k < 0)
        return 0;
    memmove(reglages.candidats[k], reglages.candidats[k + 1], (size_t)(reglages.nb_candidats - k - 1) *
                                                                  TAILLE_MAX_ADRESSE);
    reglages.nb_candidats--;
    return enregistrer_reglages(&rangement, &reglages);
}

// Le poste dont la place se règle : celui qui est choisi, sinon le dernier joint
static const char *poste_a_placer(void)
{
    return reglages.choix[0] ? reglages.choix : reglages.dernier;
}

// Place et port : écrits dans les réglages, puis le partage est relancé pour les lire. place : NULL si elle n'est pas
// changée, sa date est ignorée ; port : 0 pour PORT_PARTAGE.
static int regler(const ReglagePlacement *place, uint16_t port)
{
    if (!relire_reglages())
        return 0;
    // Plus récente que la précédente, même si l'horloge de l'autre poste, d'où elle peut venir, avance
    if (place) {
        const char *nom = poste_a_placer();
        char adresses[MAX_ADRESSES_REPRISE][TAILLE_MAX_ADRESSE];
        // Choisi par une adresse, ou jamais joint : son nom n'est pas sûr, et la place serait celle d'un autre
        if (reglages.dernier[0] && !adresses_du_poste(&reglages, nom, adresses, MAX_ADRESSES_REPRISE))
            return 0;
        ReglagePlacement nouvelle = *place;
        nouvelle.date = max((uint64_t)time(NULL), placement_du_poste(&reglages, nom).date + 1);
        regler_placement_du_poste(&reglages, nom, &nouvelle);
    }
    reglages.port = port == PORT_PARTAGE ? 0 : port;
    if (!place)
        reglages.port_choisi = 0;
    if (!enregistrer_reglages(&rangement, &reglages))
        return 0;
    relancer_partage();
    return 1;
}

// Le partage relit ce réglage à chaque fois : il n'est pas relancé
static int regler_automatique(int oui)
{
    if (!relire_reglages())
        return 0;
    reglages.mises_a_jour_automatiques = oui;
    return enregistrer_reglages(&rangement, &reglages);
}

static int regler_hebdomadaire(int oui)
{
    if (!relire_reglages())
        return 0;
    reglages.recherche_hebdomadaire = oui;
    return enregistrer_reglages(&rangement, &reglages);
}

// Relu lui aussi à chaque fois
static int regler_reechelle(int oui)
{
    if (!relire_reglages())
        return 0;
    reglages.sans_reechelle_image_glisser = !oui;
    return enregistrer_reglages(&rangement, &reglages);
}

static int mot_utf8(const WCHAR *valeur, char *mot, int taille)
{
    return WideCharToMultiByte(CP_UTF8, 0, valeur, -1, mot, taille, NULL, NULL) != 0;
}

int commander_reglage(const WCHAR *reglage, const WCHAR *valeur)
{
    char mot[16];
    if (!charger_listes() || !reglages_lisibles)
        return 1;
    const ReglagePlacement actuel = placement_du_poste(&reglages, poste_a_placer());
    // Un placement libre ne se règle que dans les paramètres de Windows, et n'a pas d'alignement
    if (wcscmp(reglage, L"cote") == 0) {
        CoteAutre cote;
        if (!mot_utf8(valeur, mot, sizeof mot) || !lire_mot_cote(mot, strlen(mot), &cote) || cote == COTE_LIBRE)
            return 2;
        return regler(&(ReglagePlacement){ cote, actuel.alignement }, reglages.port) ? 0 : 1;
    }
    // Côté et alignement ensemble : à gauche ou à droite, centré
    if (wcscmp(reglage, L"place") == 0) {
        const int gauche = wcscmp(valeur, L"gauche") == 0;
        if (!gauche && wcscmp(valeur, L"droite") != 0)
            return 2;
        return regler(&(ReglagePlacement){ gauche ? COTE_GAUCHE : COTE_DROITE, ALIGNE_CENTRE }, reglages.port) ? 0 : 1;
    }
    if (wcscmp(reglage, L"alignement") == 0) {
        Alignement alignement;
        if (!mot_utf8(valeur, mot, sizeof mot) || !lire_mot_alignement(mot, strlen(mot), &alignement) ||
            actuel.cote == COTE_LIBRE)
            return 2;
        return regler(&(ReglagePlacement){ actuel.cote, alignement }, reglages.port) ? 0 : 1;
    }
    const int automatique = wcscmp(reglage, L"mises_a_jour_automatiques") == 0;
    const int hebdomadaire = wcscmp(reglage, L"recherche_hebdomadaire") == 0;
    if (automatique || hebdomadaire || wcscmp(reglage, L"reechelle_image_glisser") == 0) {
        const int oui = wcscmp(valeur, L"oui") == 0;
        if (!oui && wcscmp(valeur, L"non") != 0)
            return 2;
        return (automatique    ? regler_automatique(oui)
                : hebdomadaire ? regler_hebdomadaire(oui)
                               : regler_reechelle(oui))
                   ? 0
                   : 1;
    }
    if (wcscmp(reglage, L"port") == 0) {
        char texte[8];
        uint16_t port = WideCharToMultiByte(CP_UTF8, 0, valeur, -1, texte, sizeof texte, NULL, NULL)
                            ? lire_port(texte, strlen(texte))
                            : 0;
        if (!port)
            return 2;
        return regler(NULL, port) ? 0 : 1;
    }
    return 2;
}

int commander_poste(const WCHAR *action, const WCHAR *nom)
{
    char nom_utf8[TAILLE_MAX_ADRESSE];
    if (!WideCharToMultiByte(CP_UTF8, 0, nom, -1, nom_utf8, sizeof nom_utf8, NULL, NULL) || !charger_listes())
        return 1;
    if (wcscmp(action, L"choisir") == 0) {
        char seul[TAILLE_MAX_ADRESSE];
        const uint16_t port = separer_port(nom_utf8, seul);
        // L'adresse où il répond, et son état : un poste occupé n'est pas choisi
        chercher_presents(DUREE_RECHERCHE_MS, &presents);
        const PostePresent *present = poste_present(&presents, seul);
        int k = chercher_par_nom(&appaires, seul);
        EtatLiaison etat;
        if (presence_occupee(present) || (k >= 0 && appaires.postes[k].suspendu) ||
            (lire_etat_liaison(&etat) && lie_a(&etat, seul)))
            return 1;
        return choisir(seul, present ? present->adresse : NULL, port) ? 0 : 1;
    }
    if (wcscmp(action, L"ajouter") == 0)
        return ajouter_candidat(nom_utf8) ? 0 : 1;
    if (wcscmp(action, L"retirer") == 0)
        return retirer_candidat(nom_utf8) ? 0 : 1;
    Action a;
    if (wcscmp(action, L"suspendre") == 0)
        a = ACTION_SUSPENDRE;
    else if (wcscmp(action, L"reprendre") == 0)
        a = ACTION_REPRENDRE;
    else if (wcscmp(action, L"oublier") == 0)
        a = ACTION_OUBLIER;
    else if (wcscmp(action, L"ne-plus-refuser") == 0)
        a = ACTION_NE_PLUS_REFUSER;
    else
        return 2;
    int k = chercher_par_nom(a == ACTION_NE_PLUS_REFUSER ? &refuses : &appaires, nom_utf8);
    return appliquer(a, k) ? 0 : 1;
}

int ecrire_presents(const WCHAR *fichier)
{
    if (!charger_listes())
        return 1;
    if (!chercher_presents(DUREE_RECHERCHE_MS, &presents))
        return 1;
    FILE *sortie = NULL;
    if (_wfopen_s(&sortie, fichier, L"w") != 0 || !sortie)
        return 1;
    EtatLiaison liaison;
    if (!lire_etat_liaison(&liaison))
        memset(&liaison, 0, sizeof liaison);
    // Une ligne par poste : nom, adresse, état, et version de son programme quand la liaison l'a donnée
    for (int k = 0; k < presents.nombre; k++) {
        const PostePresent *present = &presents.postes[k];
        char etat[TAILLE_TEXTE_PRESENCE];
        texte_presence(present, nom_ici, etat, sizeof etat);
        ajouter_version(&liaison, present->nom, etat, sizeof etat);
        fprintf(sortie, "%s %s %s\n", present->nom, present->adresse, etat);
    }
    fclose(sortie);
    return 0;
}

static void vers_large(const char *texte, WCHAR *large, int taille)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, texte, -1, large, taille))
        large[0] = 0;
}

static void signaler_echec(HWND fenetre)
{
    montrer_message(fenetre, THEME_DE_WINDOWS, lire_texte("connecting.title"),
                    lire_texte("connecting.settings_not_saved"), MB_ICONERROR);
}

// --- Connexion à un poste choisi : fenêtre d'attente, puis d'échec. Le poste est d'abord cherché sans toucher à la liaison
// en cours ; elle n'est coupée, par la relance du partage, que s'il répond et qu'il est libre.

#define DELAI_CHOIX_MS 30000
#define PERIODE_LECTURE_ETAT_MS 500
// Sans liaison à garder, un poste muet est tenté quand même après ce délai : son pare-feu peut arrêter la question
#define DELAI_SANS_LIAISON_MS 2000

typedef enum {
    ISSUE_LIE = 0,
    ISSUE_IMPOSSIBLE = 1,
    ISSUE_ABANDON = 3,
} IssueChoix;

typedef struct {
    char nom[TAILLE_MAX_ADRESSE];  // celui que le poste a donné, dès qu'il a répondu
    uint16_t port;                 // donné par l'utilisateur, 0 sinon
    char avant[TAILLE_AUTRE_POSTE];  // poste relié à l'ouverture ; vide sans liaison
    WCHAR nom_large[TAILLE_MAX_ADRESSE], avant_large[TAILLE_MAX_ADRESSE];
    ULONGLONG derniere_lecture;
    ULONGLONG attente_ms;  // temps déjà compté : l'appairage en cours ne compte pas
    int choisi;            // poste noté dans les réglages, partage relancé
    int lie;
    uint32_t demande;      // demande d'appairage avec ce poste, 0 s'il n'y en a pas eu
} SuiviChoix;

static void nommer_poste_suivi(SuiviChoix *suivi, const char *nom)
{
    strcpy_s(suivi->nom, sizeof suivi->nom, nom);
    vers_large(nom, suivi->nom_large, _countof(suivi->nom_large));
}

static void passer_en_echec(SuiviChoix *suivi, const WCHAR *raison)
{
    WCHAR titre[TAILLE_TEXTE_MONTRE], suite[TAILLE_TEXTE_MONTRE] = L"";
    composer_texte(titre, _countof(titre), "connecting.failed", { "computer", suivi->nom_large });
    if (suivi->avant[0])
        composer_texte(suite, _countof(suite), suivi->choisi ? "connecting.give_up_reconnects"
                                                                : "connecting.stays_connected",
                       { "computer", suivi->avant_large });
    montrer_echec(titre, raison, suite);
}

static void finir_lie(SuiviChoix *suivi)
{
    suivi->lie = 1;
    fermer_connexion();
}

// La liaison en cours est coupée ici
static void tenter_poste(SuiviChoix *suivi, const char *adresse)
{
    if (!choisir(suivi->nom, adresse, suivi->port)) {
        passer_en_echec(suivi, lire_texte("connecting.settings_not_saved"));
        return;
    }
    suivi->choisi = 1;
    suivi->attente_ms = 0;
}

// Première étape : le poste est cherché. Renvoie 1 quand elle est finie.
static int chercher_le_poste(SuiviChoix *suivi)
{
    WCHAR raison[TAILLE_TEXTE_MONTRE];
    demander_presents();
    lire_reponses(&presents);
    oublier_absents(&presents);
    const PostePresent *present = poste_vise(&presents);
    if (!present) {
        if (suivi->avant[0] || suivi->attente_ms < DELAI_SANS_LIAISON_MS)
            return 0;
        tenter_poste(suivi, NULL);
        return 1;
    }
    if (_stricmp(present->nom, suivi->nom) != 0)
        nommer_poste_suivi(suivi, present->nom);
    EtatLiaison etat;
    const int k = chercher_par_nom(&appaires, present->nom);
    if (lire_etat_liaison(&etat) && lie_a(&etat, present->nom)) {
        finir_lie(suivi);
    } else if (k >= 0 && appaires.postes[k].suspendu) {
        composer_texte(raison, _countof(raison), "connecting.paused_here", { "computer", suivi->nom_large });
        passer_en_echec(suivi, raison);
    } else if (presence_occupee(present)) {
        WCHAR autre[TAILLE_MAX_ADRESSE];
        vers_large(present->lie_a, autre, _countof(autre));
        if (present->etat == PRESENCE_PAUSE)
            composer_texte(raison, _countof(raison), "connecting.sharing_paused_there",
                           { "computer", suivi->nom_large });
        else
            composer_texte(raison, _countof(raison), "connecting.busy", { "computer", suivi->nom_large },
                           { "other_computer", autre });
        passer_en_echec(suivi, raison);
    } else {
        tenter_poste(suivi, present->adresse);
    }
    return 1;
}

// Seconde étape : le partage relancé tente ce poste. Renvoie 1 quand elle est finie. *en_echange : l'échange initial et
// l'appairage (confirmation du code) ne comptent pas dans l'attente.
static int suivre_la_tentative(SuiviChoix *suivi, int *en_echange)
{
    WCHAR raison[TAILLE_TEXTE_VERSIONS];
    EtatLiaison etat;
    const int lu = lire_etat_liaison(&etat);
    // Choisi par une adresse, le poste se présente sous son nom : l'état d'avant la relance ne compte pas
    const int avec_lui = lu && etat.autre[0] && (_stricmp(etat.autre, suivi->nom) == 0 || _stricmp(etat.autre, suivi->avant));
    *en_echange = avec_lui && (etat.etat == LIAISON_CONNEXION || etat.etat == LIAISON_APPAIRAGE);
    if (avec_lui && etat.etat == LIAISON_CONNECTEE) {
        finir_lie(suivi);
        return 1;
    }
    if (avec_lui && etat.etat == LIAISON_APPAIRAGE)
        suivi->demande = etat.demande;
    // Une demande refusée aussitôt là-bas n'est visible qu'une fois finie
    else if (avec_lui && etat.etat == LIAISON_CONNEXION && etat.demande_finie)
        suivi->demande = etat.demande_finie;
    if (lu && suivi->demande && etat.demande_finie == suivi->demande && etat.issue != APPAIRAGE_CONCLU) {
        if (etat.issue == APPAIRAGE_REFUSE_LA_BAS)
            composer_texte(raison, _countof(raison), "connecting.refused", { "computer", suivi->nom_large });
        else if (etat.issue == APPAIRAGE_COUPE)
            wcsncpy_s(raison, _countof(raison), lire_texte("connecting.connection_lost"), _TRUNCATE);
        else
            wcsncpy_s(raison, _countof(raison), lire_texte("connecting.not_accepted_here"), _TRUNCATE);
        passer_en_echec(suivi, raison);
        return 1;
    }
    if (avec_lui && etat.etat == LIAISON_REFUSE_PAR_ATTENDU) {
        composer_texte(raison, _countof(raison), "connecting.waiting_for_other", { "computer", suivi->nom_large });
        passer_en_echec(suivi, raison);
        return 1;
    }
    if (avec_lui && etat.etat == LIAISON_VERSIONS_DIFFERENTES) {
        expliquer_versions_differentes(&etat, raison, _countof(raison));
        passer_en_echec(suivi, raison);
        return 1;
    }
    return 0;
}

static void dire_l_attente(const SuiviChoix *suivi)
{
    WCHAR titre[TAILLE_TEXTE_MONTRE], texte[TAILLE_TEXTE_MONTRE], reste[TAILLE_TEXTE_MONTRE];
    composer_texte(titre, _countof(titre), "connecting.to_computer", { "computer", suivi->nom_large });
    if (!suivi->choisi && suivi->avant[0])
        composer_texte(texte, _countof(texte), "connecting.still_connected", { "computer", suivi->avant_large });
    else
        wcsncpy_s(texte, _countof(texte), lire_texte(suivi->choisi ? "connecting.in_progress" : "connecting.searching"),
                  _TRUNCATE);
    composer_texte(reste, _countof(reste), "connecting.time_left",
                   { "seconds", .nombre = (unsigned)((DELAI_CHOIX_MS - suivi->attente_ms + 999) / 1000) });
    montrer_attente(titre, texte, reste, (int)(suivi->attente_ms * 1000 / DELAI_CHOIX_MS));
}

static void suivre_l_attente(void *contexte)
{
    SuiviChoix *suivi = contexte;
    const ULONGLONG maintenant = GetTickCount64();
    ULONGLONG ecoule = maintenant - suivi->derniere_lecture;
    if (ecoule < PERIODE_LECTURE_ETAT_MS)
        return;
    if (!suivi->derniere_lecture || ecoule > 2 * PERIODE_LECTURE_ETAT_MS)
        ecoule = PERIODE_LECTURE_ETAT_MS;
    suivi->derniere_lecture = maintenant;
    dire_l_attente(suivi);
    int en_echange = 0;
    if (suivi->choisi ? suivre_la_tentative(suivi, &en_echange) : chercher_le_poste(suivi))
        return;
    if (!en_echange)
        suivi->attente_ms += ecoule;
    if (suivi->attente_ms >= DELAI_CHOIX_MS) {
        WCHAR raison[TAILLE_TEXTE_MONTRE];
        composer_texte(raison, _countof(raison), "connecting.no_answer", { "computer", suivi->nom_large });
        passer_en_echec(suivi, raison);
    }
}

static void retenter(void *contexte)
{
    SuiviChoix *suivi = contexte;
    suivi->attente_ms = suivi->derniere_lecture = 0;
    // Après un appairage non conclu, le partage ne tente plus ce poste : relancé, il recommence
    if (suivi->demande) {
        suivi->demande = 0;
        relancer_partage();
    }
    suivre_l_attente(suivi);
}

// Le choix est effacé, et le partage relancé revient au dernier poste joint
static int abandonner_choix(const char *nom)
{
    if (!relire_reglages())
        return 0;
    // Une liaison faite au même moment l'a déjà effacé
    if (_stricmp(reglages.choix, nom) != 0)
        return 1;
    reglages.choix[0] = reglages.adresse_choix[0] = 0;
    reglages.port_choix = 0;
    reglages.ecoute_seule = 0;
    if (!enregistrer_reglages(&rangement, &reglages))
        return 0;
    relancer_partage();
    return 1;
}

static IssueChoix suivre_choix(HWND parent, const char *texte)
{
    static SuiviChoix suivi;
    char nom[TAILLE_MAX_ADRESSE];
    memset(&suivi, 0, sizeof suivi);
    suivi.port = separer_port(texte, nom);
    EtatLiaison etat;
    if (lire_etat_liaison(&etat) && lie_a_quelqu_un(&etat))
        strcpy_s(suivi.avant, sizeof suivi.avant, etat.autre);
    vers_large(suivi.avant, suivi.avant_large, _countof(suivi.avant_large));
    nommer_poste_suivi(&suivi, nom);
    ouvrir_presence();
    viser_poste(nom);
    const int montree = ouvrir_connexion(parent, &(SuiviConnexion){ suivre_l_attente, retenter, &suivi });
    viser_poste(NULL);
    fermer_presence();
    if (!montree)
        return ISSUE_IMPOSSIBLE;
    if (suivi.lie)
        return ISSUE_LIE;
    // Annuler, Abandonner, Échap ou la croix : rien ne reste du choix
    if (suivi.choisi && !abandonner_choix(suivi.nom))
        signaler_echec(parent);
    return ISSUE_ABANDON;
}

int commander_choix(const WCHAR *nom, HWND parent)
{
    char nom_utf8[TAILLE_MAX_ADRESSE];
    if (!WideCharToMultiByte(CP_UTF8, 0, nom, -1, nom_utf8, sizeof nom_utf8, NULL, NULL) || !nom_utf8[0] || !charger_listes())
        return 1;
    return (int)suivre_choix(parent, nom_utf8);
}
