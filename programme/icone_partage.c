// Icône du partage dans la zone de notification. Programme sans console, lancé à l'ouverture de chaque session au
// niveau ordinaire : il montre l'état du service et celui de la liaison, que publie le partage (etat_liaison.h), et
// propose de suspendre ou de reprendre le service. Les actions qui modifient demandent les droits d'administrateur :
// l'icône se relance alors élevée, avec une commande.
//
// Utilisation : icone_partage                            l'icône, une seule par session ; déjà là : le panneau
//               icone_partage --suspendre | --reprendre  suspend le partage ou le reprend (lancé élevé)
//               icone_partage --fermer                   ferme l'icône de cette session (lancé par une mise à jour) ;
//                                                        code de retour 1 s'il n'y en avait pas
//               icone_partage --pilote <fichier>         pour les essais : le pilote montré par « À propos »
//               icone_partage --diagnostic <fichier>     pour les essais : le texte du diagnostic, écrit dans ce fichier ;
//                                                        code de retour : Verdict (diagnostic_poste.h)
//               icone_partage --panneau [<page> [clair|sombre]]   le panneau (panneau.h), ouvert sur cette page, de 0 à 5
//               icone_partage --avis <fichier>          pour les essais : l'avis qui serait donné sur les fichiers laissés
//               icone_partage --poste … | --presents <fichier> | --choisir <poste>
//                                                        postes et réglages (liste_postes.h, lancé élevé)
//               icone_partage --notifier ordinaire|urgente   pour les essais : montre une notification et attend son clic
//                                                        pendant 15 s ; codes : 0 cliquée, 1 pas cliquée, 2 manquée
//               icone_partage --mettre-a-jour            pose la question de la mise à jour (question_mise_a_jour.h) ;
//                                                        code de retour : IssueQuestion
//               icone_partage --attente <version>        fenêtre montrée pendant cette mise à jour (attente_mise_a_jour.h)
//               icone_partage --element-liste <fenêtre> <numéro> <rang>   élément choisi dans la liste du bouton d'un
//                                                        miroir : le partage le fait ouvrir par l'autre poste ;
//                                                        « essai » à la fin : au partage d'un essai en cours
//               icone_partage --ouvrir-element …         ouvre un élément choisi par l'autre poste (ouverture_element.h)
#include "attente_mise_a_jour.h"
#include "avis_fichiers.h"
#include "diagnostic_poste.h"
#include "etat_liaison.h"
#include "icone_partage.h"
#include "icone_dessinee.h"
#include "inscription_listes.h"
#include "lecture_tube.h"
#include "fenetre_connexion.h"
#include "liste_postes.h"
#include "logiciels_semblables.h"
#include "nom_produit.h"
#include "notification_moderne.h"
#include "ouverture_element.h"
#include "panneau.h"
#include "pilote_ecran.h"
#include "place_du_panneau.h"
#include "programmes_installes.h"
#include "protocole.h"
#include "question_appairage.h"
#include "question_mise_a_jour.h"
#include "service.h"
#include "texte_liaison.h"
#include "textes.h"
#include "essai_traduction.h"
#include "version_produit.h"

#include <windows.h>
#include <cfgmgr32.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <windowsx.h>

// Les cases à cocher dessinées par le programme (NM_CUSTOMDRAW) demandent les contrôles communs en version 6
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' "         \
                        "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define MESSAGE_ICONE (WM_APP + 1)
#define MESSAGE_APPAIRAGE (WM_APP + 2)
// Une notification cliquée ou manquée (notification_moderne.h)
#define MESSAGE_NOTIFICATION (WM_APP + 3)
#define MINUTEUR_ETAT 1
#define PERIODE_ETAT_MS 1000
#define PERIODE_LOGICIELS_MS 5000
// Session finie depuis ce délai : le partage a eu le temps d'effacer les fichiers intacts
#define DELAI_FICHIERS_LAISSES_MS 10000

typedef enum {
    ETAT_ABSENT,
    ETAT_ARRETE,
    ETAT_EN_MARCHE,
    ETAT_EN_PAUSE,
    ETAT_CHANGEMENT,
    NB_ETATS
} EtatService;

// Repris dans l'infobulle et le titre de la fenêtre cachée.
// Service en marche : l'état de la liaison (texte_liaison.h), ou ce texte tant qu'il n'est pas connu
static const char *const TEXTES_ETATS[NB_ETATS] = { "status.incomplete", "status.stopped", "status.starting",
                                                    "status.paused", "status.changing" };
static const COLORREF COULEURS_ETATS[NB_ETATS] = { RGB(200, 30, 30), RGB(200, 30, 30), COULEUR_EN_MARCHE,
                                                   RGB(120, 120, 120), RGB(220, 140, 20) };

#define TAILLE_TEXTE_AFFICHE 128

// Pour chaque état : sans, puis avec le point d'avertissement
static HICON icones[NB_ETATS][2];
static EtatService etat_affiche = ETAT_ABSENT;
// État du service, suivi de celui de la liaison quand le partage répond
static WCHAR texte_affiche[TAILLE_TEXTE_AFFICHE] = L"";
static int icone_affichee = ETAT_ABSENT;
static int icone_posee = 0;
// Ce qui demande l'attention de l'utilisateur, tant que cela dure : point sur l'icône, et suite de l'infobulle
static WCHAR avertissement[TAILLE_TEXTE_AFFICHE] = L"";
static int point_affiche = 0;  // point d'avertissement sur l'icône
// Demande d'appairage montrée en dernier, et fenêtre de confirmation ouverte
static EtatLiaison demande_montree;
static int fenetre_appairage_ouverte = 0;
static UINT message_barre_creee = 0;

// --- État du service, lisible par tout utilisateur

DWORD lire_etat_du_service(void)
{
    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!gestionnaire)
        return 0;
    SC_HANDLE service = OpenServiceW(gestionnaire, NOM_SERVICE, SERVICE_QUERY_STATUS);
    SERVICE_STATUS lu;
    DWORD etat = service && QueryServiceStatus(service, &lu) ? lu.dwCurrentState : 0;
    DWORD douteux = 0, taille = sizeof douteux;
    if ((etat == SERVICE_RUNNING || etat == SERVICE_STOPPED) &&
        RegGetValueW(HKEY_LOCAL_MACHINE, CLE_DU_SERVICE, VALEUR_DOSSIER_DOUTEUX, RRF_RT_REG_DWORD, NULL, &douteux,
                     &taille) == ERROR_SUCCESS && douteux)
        etat = SERVICE_DOSSIER_DOUTEUX;
    if (service)
        CloseServiceHandle(service);
    CloseServiceHandle(gestionnaire);
    return etat;
}

static EtatService traduire_etat_service(DWORD service)
{
    switch (service) {
    case 0: return ETAT_ABSENT;
    case SERVICE_RUNNING: return ETAT_EN_MARCHE;
    case SERVICE_PAUSED: return ETAT_EN_PAUSE;
    case SERVICE_DOSSIER_DOUTEUX:
    case SERVICE_STOPPED: return ETAT_ARRETE;
    default: return ETAT_CHANGEMENT;
    }
}

// --- État de la liaison, lu dans le tube du partage de cette session

// Le partage répond aussitôt ; figé, il ne doit figer ni le menu ni l'infobulle
#define DELAI_ETAT_MS 500

// Lit l'état publié par le partage, puis lui envoie reponse si elle n'est pas NULL ; une réponse d'appairage doit viser
// la demande en cours. Renvoie 1 si l'état est lu ; *envoyee dit si la réponse est partie.
static const WCHAR *format_du_tube = FORMAT_NOM_TUBE_ETAT;

static int echanger_avec_le_partage(EtatLiaison *etat, const ReponseIcone *reponse, int *envoyee)
{
    if (envoyee)
        *envoyee = 0;
    HANDLE tube = ouvrir_tube_du_partage(format_du_tube, GENERIC_READ | (reponse ? GENERIC_WRITE : 0), 200);
    if (tube == INVALID_HANDLE_VALUE)
        return 0;
    int lu = lire_tube(tube, etat, sizeof *etat, DELAI_ETAT_MS) == sizeof *etat &&
             etat->version == VERSION_ETAT_LIAISON && etat->etat < NB_ETATS_LIAISON;
    if (lu && reponse && (reponse->sujet != SUJET_APPAIRAGE || etat->demande == reponse->demande) &&
        ecrire_tube(tube, reponse, sizeof *reponse, DELAI_ETAT_MS) == sizeof *reponse && envoyee)
        *envoyee = 1;
    CloseHandle(tube);
    etat->autre[sizeof etat->autre - 1] = 0;
    etat->site.windows[sizeof etat->site.windows - 1] = 0;
    etat->mise_a_jour.resultat.raison[TAILLE_RAISON_MISE_A_JOUR - 1] = 0;
    return lu;
}

int lire_etat_liaison(EtatLiaison *etat)
{
    return echanger_avec_le_partage(etat, NULL, NULL);
}

int repondre_au_partage(const ReponseIcone *reponse)
{
    EtatLiaison lue;
    int envoyee;
    return echanger_avec_le_partage(&lue, reponse, &envoyee) && envoyee;
}

// --- Confirmation d'un appairage

static void montrer_appairage(void)
{
    if (fenetre_appairage_ouverte)
        return;
    fenetre_appairage_ouverte = 1;
    const EtatLiaison demande = demande_montree;
    demander_appairage(&demande);
    fenetre_appairage_ouverte = 0;
}

// Commande du service, dans le processus relancé élevé. Le service répond aussitôt ; la pause elle-même dure le temps
// d'arrêter le partage, et l'icône la suit par l'état.
static int commander_service(DWORD commande, DWORD droit)
{
    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE service = gestionnaire ? OpenServiceW(gestionnaire, NOM_SERVICE, droit) : NULL;
    SERVICE_STATUS etat;
    int reussi = service && ControlService(service, commande, &etat);
    if (service)
        CloseServiceHandle(service);
    if (gestionnaire)
        CloseServiceHandle(gestionnaire);
    return reussi ? 0 : 1;
}

// --- L'icône

// Windows y montre 127 caractères : quand les deux ne tiennent pas, l'état seul.
// L'avertissement reste signalé par le point de l'icône, et dit par son menu.
static void composer_bulle(WCHAR *texte, size_t taille)
{
    WCHAR etat[TAILLE_TEXTE_AFFICHE];
    composer_texte(etat, _countof(etat), "icon.status", { "status", texte_affiche });
    if (!avertissement[0] || _snwprintf_s(texte, taille, _TRUNCATE, L"%ls\n%ls", etat, avertissement) < 0)
        wcsncpy_s(texte, taille, etat, _TRUNCATE);
}

static void poser_icone(HWND fenetre)
{
    NOTIFYICONDATAW donnees = { .cbSize = sizeof donnees, .hWnd = fenetre, .uID = IDENTIFIANT_ICONE,
                                .uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP,
                                .uCallbackMessage = MESSAGE_ICONE,
                                .hIcon = icones[icone_affichee][point_affiche] };
    composer_bulle(donnees.szTip, _countof(donnees.szTip));
    // Sans effet visible : les essais y lisent l'icône montrée
    SendMessageW(fenetre, WM_SETICON, ICON_SMALL, (LPARAM)donnees.hIcon);
    // Modifiée d'abord, même si elle n'est pas censée être posée : un ajout qui a dépassé son délai renvoie un échec
    // alors que l'explorateur a bien posé l'icône, et tout nouvel ajout échouerait ensuite
    icone_posee = Shell_NotifyIconW(NIM_MODIFY, &donnees);
    if (icone_posee)
        return;
    // Première pose, ou explorateur relancé : l'icône est à reposer. Il peut ne pas être prêt à l'ouverture de
    // session : nouvel essai au tour suivant du minuteur.
    icone_posee = Shell_NotifyIconW(NIM_ADD, &donnees);
    if (icone_posee) {
        donnees.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &donnees);
    }
}

static void retirer_icone(HWND fenetre)
{
    NOTIFYICONDATAW donnees = { .cbSize = sizeof donnees, .hWnd = fenetre, .uID = IDENTIFIANT_ICONE };
    Shell_NotifyIconW(NIM_DELETE, &donnees);
    icone_posee = 0;
}

// Avis du poste attendu absent ou occupé : une notification par attente, jusqu'à la prochaine liaison. Le nombre de
// notifications montrées est tenu dans une propriété de la fenêtre, pour les essais.
#define PROPRIETE_AVIS L"PartageFenetresAvis"
static int avis_montre = 0;
// De même pour un autre poste de version différente
static int avis_versions_montre = 0;
// Dernière version proposée par une notification : une nouvelle version repose la question
static FichePoste proposition_montree;

// Une notification, et ce que fait son clic : montrer un fichier ou un dossier, sinon une commande du menu. Plusieurs
// peuvent attendre dans le centre de notifications, chacune avec sa suite.
typedef struct {
    UINT numero;
    WCHAR texte[256];
    WCHAR chemin[MAX_PATH];
    WORD commande;
} Avis;
#define NB_AVIS 16
static Avis avis_donnes[NB_AVIS];
static UINT dernier_avis = 0;

static Avis *retrouver_avis(UINT numero)
{
    Avis *avis = &avis_donnes[numero % NB_AVIS];
    return numero && avis->numero == numero ? avis : NULL;
}

// Bulle de l'icône, quand la notification moderne n'est pas possible. Renvoie 0 si elle n'a pas pu être montrée.
static int montrer_bulle(HWND fenetre, const WCHAR *texte)
{
    NOTIFYICONDATAW donnees = { .cbSize = sizeof donnees, .hWnd = fenetre, .uID = IDENTIFIANT_ICONE,
                                .uFlags = NIF_INFO, .dwInfoFlags = NIIF_INFO };
    wcscpy_s(donnees.szInfoTitle, _countof(donnees.szInfoTitle), NOM_LOGICIEL);
    wcsncpy_s(donnees.szInfo, _countof(donnees.szInfo), texte, _TRUNCATE);
    return Shell_NotifyIconW(NIM_MODIFY, &donnees) != 0;
}

// Renvoie 0 si la notification n'a pas pu être montrée. Urgente seulement si l'utilisateur risque d'y perdre quelque chose :
// elle passe malgré « Ne pas déranger ».
static int notifier(HWND fenetre, const WCHAR *texte, const WCHAR *chemin, WORD commande, Urgence urgence)
{
    UINT numero = ++dernier_avis;
    Avis *avis = &avis_donnes[numero % NB_AVIS];
    avis->numero = numero;
    avis->commande = commande;
    wcsncpy_s(avis->texte, _countof(avis->texte), texte, _TRUNCATE);
    wcscpy_s(avis->chemin, _countof(avis->chemin), chemin);
    if (!envoyer_notification(fenetre, MESSAGE_NOTIFICATION, numero, NOM_AFFICHE, texte, urgence) &&
        !montrer_bulle(fenetre, texte))
        return 0;
    SetPropW(fenetre, PROPRIETE_AVIS, (HANDLE)((INT_PTR)GetPropW(fenetre, PROPRIETE_AVIS) + 1));
    return 1;
}

// Mise à jour de ce poste : son résultat d'abord, puis la version que l'autre poste propose.
// Si les deux postes peuvent se lier, le partage marche : le menu et le panneau suffisent à la proposer.
static void avertir_mise_a_jour(HWND fenetre, const EtatLiaison *lue)
{
    const SuiviMiseAJour *suivi = &lue->mise_a_jour;
    WCHAR texte[256];
    if (!icone_posee)
        return;
    // Le partage ne peut pas toujours ranger tout de suite un résultat montré : un autre programme lit peut-être son
    // fichier. Il est alors rendu à chaque lecture, sans être à montrer de nouveau.
    static int deja_montre;
    static FichePoste version_montree;
    static uint32_t issue_montree;
    if (!suivi->a_montrer || (uint32_t)suivi->resultat.issue != issue_montree ||
        comparer_versions(&suivi->resultat.version, &version_montree) != 0)
        deja_montre = 0;
    if (suivi->a_montrer) {
        fermer_attente();
        decrire_resultat(&suivi->resultat, texte, _countof(texte));
        const ReponseIcone montre = { .version = VERSION_ETAT_LIAISON, .sujet = SUJET_RESULTAT_MONTRE,
                                      .reponse = (uint32_t)suivi->resultat.issue,
                                      .programme = suivi->resultat.version };
        if (!deja_montre) {
            deja_montre = notifier(fenetre, texte, L"", COMMANDE_PAGE + PAGE_MISES_A_JOUR, NOTIFICATION_ORDINAIRE);
            version_montree = suivi->resultat.version;
            issue_montree = (uint32_t)suivi->resultat.issue;
        }
        if (deja_montre)
            repondre_au_partage(&montre);
    } else if (suivi->etape == MISE_A_JOUR_PROPOSEE && lue->protocole_autre &&
               comparer_versions(&suivi->proposee, &proposition_montree) != 0) {
        WCHAR constat[TAILLE_TEXTE_VERSIONS];
        decrire_proposition(lue, constat, _countof(constat));
        _snwprintf_s(texte, _countof(texte), _TRUNCATE, L"%ls %ls", constat, lire_texte("notice.install"));
        if (notifier(fenetre, texte, L"", COMMANDE_QUESTION_MISE_A_JOUR, NOTIFICATION_ORDINAIRE))
            proposition_montree = suivi->proposee;
    }
}

// Version trouvée par la recherche de chaque semaine : une seule notification, retenue par le partage
static void avertir_version_du_site(HWND fenetre, const EtatLiaison *lue)
{
    static FichePoste montree;
    char numero[TAILLE_NUMERO_VERSION];
    WCHAR constat[TAILLE_TEXTE_MONTRE], texte[256];
    if (!lue->site.a_signaler || !version_du_site_disponible(lue) || !icone_posee)
        return;
    if (comparer_versions(&montree, &lue->site.version) != 0) {
        ecrire_numero_version(&lue->site.version, numero);
        composer_texte(constat, _countof(constat), "updates.available", { "version", .utf8 = numero });
        _snwprintf_s(texte, _countof(texte), _TRUNCATE, L"%ls. %ls", constat, lire_texte("notice.install"));
        if (!notifier(fenetre, texte, L"", COMMANDE_QUESTION_SITE, NOTIFICATION_ORDINAIRE))
            return;
        montree = lue->site.version;
    }
    transmettre_au_site(DEMANDE_SIGNALEE, &lue->site.version);
}

// Pilote d'écran virtuel que le partage n'a pas pu relancer : une notification par panne. Pas pour un pilote désactivé,
// c'est l'utilisateur qui l'a voulu.
static void avertir_panne_pilote(HWND fenetre, const EtatLiaison *lue)
{
    static int montree;
    if (lue->pilote != PILOTE_EN_PANNE)
        montree = 0;
    else if (!montree && icone_posee)
        montree = notifier(fenetre, lire_texte("notice.screens_failed"), L"", COMMANDE_PAGE + PAGE_DIAGNOSTIC,
                           NOTIFICATION_URGENTE);
}

// Partage qui refuse de démarrer, et ne peut pas le dire lui-même : une notification jusqu'à ce qu'il redémarre
static void avertir_dossier_douteux(HWND fenetre, DWORD service)
{
    static int montree;
    if (service != SERVICE_DOSSIER_DOUTEUX)
        montree = 0;
    else if (!montree && icone_posee)
        montree = notifier(fenetre, lire_texte("notice.unsafe_settings"), L"", COMMANDE_PAGE + PAGE_DIAGNOSTIC,
                           NOTIFICATION_URGENTE);
}

// Autres logiciels de partage de souris et de clavier vus en dernier
static LogicielsSemblables logiciels_presents = 0;

// Une notification par logiciel, tant qu'il ne disparaît pas ; rien si le partage est suspendu, il ne gêne alors personne
static void surveiller_logiciels(HWND fenetre, EtatService etat)
{
    static ULONGLONG derniere_recherche;
    static ULONGLONG vus[32];
    ULONGLONG maintenant = GetTickCount64();
    if (derniere_recherche && maintenant - derniere_recherche < PERIODE_LOGICIELS_MS)
        return;
    derniere_recherche = maintenant;
    if (!chercher_logiciels_semblables(&logiciels_presents) || etat != ETAT_EN_MARCHE || !icone_posee)
        return;
    LogicielsSemblables nouveaux = logiciels_a_signaler(logiciels_presents, maintenant, vus);
    if (!nouveaux)
        return;
    WCHAR texte[TAILLE_AVIS_LOGICIELS];
    texte_avis_logiciels(nouveaux, texte, _countof(texte));
    notifier(fenetre, texte, L"", COMMANDE_LOGICIELS_SEMBLABLES, NOTIFICATION_ORDINAIRE);
}

static void montrer_conseil_logiciels(HWND fenetre)
{
    WCHAR texte[TAILLE_CONSEIL_LOGICIELS];
    // Relu ici : le logiciel a pu être quitté depuis la notification
    chercher_logiciels_semblables(&logiciels_presents);
    if (logiciels_presents)
        texte_conseil_logiciels(logiciels_presents, texte, _countof(texte));
    else
        wcsncpy_s(texte, _countof(texte), lire_texte("conflicts.solved"), _TRUNCATE);
    MessageBoxW(fenetre, texte, NOM_LOGICIEL, MB_OK | MB_SETFOREGROUND |
                (logiciels_presents ? MB_ICONWARNING : MB_ICONINFORMATION));
}

// Clic sur la notification
static void ouvrir_avis(HWND fenetre, const Avis *avis)
{
    if (!avis)
        return;
    if (!avis->chemin[0]) {
        PostMessageW(fenetre, WM_COMMAND, avis->commande, 0);
        return;
    }
    WCHAR chemin_avis[MAX_PATH];
    wcscpy_s(chemin_avis, _countof(chemin_avis), avis->chemin);
    WCHAR parametres[MAX_PATH + 16];
    DWORD attributs = GetFileAttributesW(chemin_avis);
    // Effacé ici : son dossier est montré
    WCHAR *barre = attributs == INVALID_FILE_ATTRIBUTES ? wcsrchr(chemin_avis, L'\\') : NULL;
    if (barre)
        *barre = 0;
    int fichier = attributs != INVALID_FILE_ATTRIBUTES && !(attributs & FILE_ATTRIBUTE_DIRECTORY);
    swprintf(parametres, _countof(parametres), fichier ? L"/select,\"%ls\"" : L"\"%ls\"", chemin_avis);
    ShellExecuteW(fenetre, L"open", L"explorer.exe", parametres, NULL, SW_SHOWNORMAL);
}

// Fichiers modifiés ici que l'autre poste n'a pas : aussitôt pendant la session, puis une fois qu'elle est finie
static void avertir_fichiers(HWND fenetre, const EtatLiaison *lue)
{
    static uint32_t montres;
    static ULONGLONG hors_session_depuis;
    static int laisses_regardes;
    WCHAR texte[256], chemin[MAX_PATH];
    ULONGLONG maintenant = GetTickCount64();
    if (!icone_posee)
        return;
    // Le partage a été relancé : il recompte
    if (lue && lue->non_renvoyes < montres)
        montres = 0;
    if (lue && lue->non_renvoyes > montres) {
        texte_non_renvoye(lue, lue->non_renvoyes - montres, texte, _countof(texte));
        montres = lue->non_renvoyes;
        if (!MultiByteToWideChar(CP_UTF8, 0, lue->fichier, -1, chemin, MAX_PATH))
            chemin[0] = 0;
        notifier(fenetre, texte, chemin, COMMANDE_PANNEAU, NOTIFICATION_URGENTE);
    }
    if (lue && (lue->etat == LIAISON_CONNECTEE || lue->etat == LIAISON_COUPEE || lue->etat == LIAISON_CONNEXION ||
                lue->etat == LIAISON_APPAIRAGE)) {
        hors_session_depuis = 0;
        laisses_regardes = 0;
    } else if (!hors_session_depuis) {
        hors_session_depuis = maintenant;
    } else if (!laisses_regardes && maintenant - hors_session_depuis >= DELAI_FICHIERS_LAISSES_MS) {
        laisses_regardes = 1;
        int nombre = compter_fichiers_laisses(chemin);
        if (nombre) {
            texte_laisses(nombre, chemin, texte, _countof(texte));
            notifier(fenetre, texte, chemin, COMMANDE_PANNEAU, NOTIFICATION_ORDINAIRE);
        }
    }
}

// Vide s'il n'y a rien à dire. Partage suspendu : un logiciel semblable ne gêne personne.
static void composer_avertissement(EtatService etat, int pilote_en_panne, WCHAR *texte, size_t taille)
{
    texte[0] = 0;
    // Une panne du pilote est déjà dite par l'état de la liaison
    if (etat == ETAT_EN_MARCHE && !pilote_en_panne && logiciels_presents) {
        WCHAR noms[96];
        nommer_logiciels(logiciels_presents, noms, _countof(noms));
        composer_texte(texte, taille, "icon.conflicts", { "programs", noms });
    }
}

static void actualiser(HWND fenetre, int forcer)
{
    const DWORD service = lire_etat_du_service();
    const EtatService etat = traduire_etat_service(service);
    WCHAR texte[TAILLE_TEXTE_AFFICHE], liaison[TAILLE_TEXTE_AFFICHE] = L"";
    EtatLiaison lue;
    int connecte = 0, liaison_lue = 0, pilote_normal = 1, pilote_en_panne = 0;
    // En pause, le partage reste là en mode essai
    if (etat == ETAT_EN_MARCHE || etat == ETAT_EN_PAUSE) {
        if (lire_etat_liaison(&lue)) {
            liaison_lue = 1;
            decrire_liaison(&lue, liaison, _countof(liaison));
            connecte = lue.etat == LIAISON_CONNECTEE;
            pilote_normal = lue.pilote == PILOTE_NORMAL;
            pilote_en_panne = lue.pilote == PILOTE_EN_PANNE;
            avertir_mise_a_jour(fenetre, &lue);
            avertir_version_du_site(fenetre, &lue);
            avertir_panne_pilote(fenetre, &lue);
            // Une mise à jour proposée à ce poste a sa propre notification
            int a_expliquer = lue.mise_a_jour.etape == MISE_A_JOUR_AUCUNE ||
                              lue.mise_a_jour.etape == MISE_A_JOUR_FOURNIE;
            if (connecte) {
                avis_montre = avis_versions_montre = 0;
                proposition_montree = (FichePoste){ 0 };
            } else if (lue.etat == LIAISON_VERSIONS_DIFFERENTES && a_expliquer && !avis_versions_montre &&
                       icone_posee) {
                avis_versions_montre = 1;
                WCHAR avis[TAILLE_TEXTE_VERSIONS];
                expliquer_versions_differentes(&lue, avis, _countof(avis));
                notifier(fenetre, avis, L"", COMMANDE_PAGE + PAGE_MISES_A_JOUR, NOTIFICATION_ORDINAIRE);
            } else if ((lue.etat == LIAISON_ATTENDU_ABSENT || lue.etat == LIAISON_ATTENDU_OCCUPE) && !avis_montre &&
                       icone_posee && !FindWindowW(CLASSE_CONNEXION, NULL)) {
                // La fenêtre d'attente d'une connexion le dira elle-même
                avis_montre = 1;
                WCHAR avis[TAILLE_TEXTE_VERSIONS];
                expliquer_attendu(&lue, avis, _countof(avis));
                notifier(fenetre, avis, L"", COMMANDE_PAGE + PAGE_POSTES, NOTIFICATION_ORDINAIRE);
            }
            // Nouvelle demande d'appairage : la fenêtre s'ouvre hors du minuteur, qui doit continuer pendant qu'elle
            // attend
            if (lue.etat == LIAISON_APPAIRAGE && lue.demande && lue.demande != demande_montree.demande &&
                !fenetre_appairage_ouverte) {
                demande_montree = lue;
                PostMessageW(fenetre, MESSAGE_APPAIRAGE, 0, 0);
            }
        }
    }
    avertir_dossier_douteux(fenetre, service);
    avertir_fichiers(fenetre, liaison_lue ? &lue : NULL);
    surveiller_logiciels(fenetre, etat);
    wcsncpy_s(texte, _countof(texte), etat == ETAT_EN_MARCHE && liaison[0] ? liaison : lire_texte(TEXTES_ETATS[etat]),
              _TRUNCATE);
    // Vert seulement quand le partage est connecté à l'autre poste, avec ses écrans virtuels
    int icone = etat == ETAT_EN_MARCHE && (!connecte || !pilote_normal) ? ETAT_CHANGEMENT : (int)etat;
    WCHAR a_dire[TAILLE_TEXTE_AFFICHE];
    composer_avertissement(etat, pilote_en_panne, a_dire, _countof(a_dire));
    const int point = a_dire[0] || (etat == ETAT_EN_MARCHE && pilote_en_panne);
    if (etat == etat_affiche && icone == icone_affichee && wcscmp(texte, texte_affiche) == 0 &&
        wcscmp(a_dire, avertissement) == 0 && point == point_affiche && icone_posee && !forcer)
        return;
    etat_affiche = etat;
    icone_affichee = icone;
    wcscpy_s(texte_affiche, _countof(texte_affiche), texte);
    wcscpy_s(avertissement, _countof(avertissement), a_dire);
    point_affiche = point;
    SetWindowTextW(fenetre, texte_affiche);
    poser_icone(fenetre);
}

// --- Actions

// Relance élevée : Windows demande l'accord de l'administrateur, ou le donne sans question selon le réglage de l'UAC
// Renvoie 0 si l'utilisateur refuse les droits d'administrateur
// processus : reçoit le programme lancé, à fermer par CloseHandle ; ou NULL
static int lancer_eleve(HWND fenetre, const WCHAR *programme, const WCHAR *parametres, int affichage, HANDLE *processus)
{
    SHELLEXECUTEINFOW lancement = { .cbSize = sizeof lancement, .hwnd = fenetre,
                                    .fMask = SEE_MASK_NOASYNC | (processus ? SEE_MASK_NOCLOSEPROCESS : 0),
                                    .lpVerb = L"runas", .lpFile = programme, .lpParameters = parametres,
                                    .nShow = affichage };
    if (!ShellExecuteExW(&lancement))
        return 0;
    if (processus)
        *processus = lancement.hProcess;
    return 1;
}

static int relancer_avec(HWND fenetre, const WCHAR *commande)
{
    WCHAR programme[MAX_PATH];
    return GetModuleFileNameW(NULL, programme, MAX_PATH) && lancer_eleve(fenetre, programme, commande, SW_HIDE, NULL);
}

// Pour le panneau, qui attend la fin de la commande et peut montrer ses fenêtres
static int executer_elevee(HWND fenetre, const WCHAR *commande, HANDLE *processus)
{
    WCHAR programme[MAX_PATH];
    return GetModuleFileNameW(NULL, programme, MAX_PATH) &&
           lancer_eleve(fenetre, programme, commande, SW_SHOWNORMAL, processus);
}

// Le dossier des journaux est réservé au compte SYSTEM et aux administrateurs : le bloc-notes est lancé élevé
static void ouvrir_journal(HWND fenetre)
{
    PWSTR donnees = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_ProgramData, 0, NULL, &donnees)))
        return;
    SYSTEMTIME jour;
    GetLocalTime(&jour);
    WCHAR chemin[MAX_PATH + 2];
    swprintf(chemin, _countof(chemin), L"\"%ls\\" NOM_PRODUIT L"\\journaux\\partage_%04u-%02u-%02u.log\"", donnees,
             jour.wYear, jour.wMonth, jour.wDay);
    CoTaskMemFree(donnees);
    lancer_eleve(fenetre, L"notepad.exe", chemin, SW_SHOWNORMAL, NULL);
}

// Programme à part, au niveau de l'icône : le panneau reste ouvert si elle est quittée
static void ouvrir_panneau(HWND fenetre, PagePanneau page)
{
    WCHAR programme[MAX_PATH], commande[32] = L"--panneau";
    if (page != PAGE_COURANTE)
        swprintf(commande, _countof(commande), L"--panneau %d", (int)page);
    if (GetModuleFileNameW(NULL, programme, MAX_PATH))
        ShellExecuteW(fenetre, NULL, programme, commande, NULL, SW_SHOWNORMAL);
}

// Pilote d'écran virtuel : description, version et état, pour « À propos »
static void decrire_pilote(WCHAR *texte, size_t taille)
{
    PiloteEcran lu;
    if (!lire_pilote_ecran(&lu)) {
        wcsncpy_s(texte, taille, lire_texte("driver.missing"), _TRUNCATE);
        return;
    }
    WCHAR etat[TAILLE_TEXTE_MONTRE];
    if (!lu.statut_lu)
        wcsncpy_s(etat, _countof(etat), lire_texte("driver.status_unknown"), _TRUNCATE);
    else if (lu.statut & DN_HAS_PROBLEM)
        composer_texte(etat, _countof(etat), "driver.error", { "code", .nombre = lu.probleme });
    else
        wcsncpy_s(etat, _countof(etat), lire_texte(lu.statut & DN_STARTED ? "driver.running" : "driver.stopped"),
                  _TRUNCATE);
    composer_texte(texte, taille, "driver.status", { "driver", lu.description }, { "version", lu.version },
                   { "status", etat });
}

// Date du programme : celle de sa construction
static void dater_programme(WCHAR *texte, size_t taille)
{
    WCHAR programme[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA attributs;
    FILETIME locale;
    SYSTEMTIME t;
    wcsncpy_s(texte, taille, lire_texte("about.date_unknown"), _TRUNCATE);
    if (GetModuleFileNameW(NULL, programme, MAX_PATH) &&
        GetFileAttributesExW(programme, GetFileExInfoStandard, &attributs) &&
        FileTimeToLocalFileTime(&attributs.ftLastWriteTime, &locale) && FileTimeToSystemTime(&locale, &t)) {
        WCHAR date[TAILLE_DATE_MONTREE], heure[TAILLE_DATE_MONTREE];
        ecrire_date(&t, date);
        ecrire_heure(t.wHour, t.wMinute, heure);
        composer_texte(texte, taille, "about.date", { "date", date }, { "time", heure });
    }
}

static int cote_images;  // des entrées du menu, en pixels

static void ajouter_ligne(HMENU menu, UINT commande, HBITMAP image, const WCHAR *texte, UINT drapeaux)
{
    const MENUITEMINFOW ligne = { .cbSize = sizeof ligne, .fMask = MIIM_ID | MIIM_STATE | MIIM_STRING | MIIM_BITMAP,
                                  .fState = (drapeaux & MF_GRAYED ? MFS_GRAYED : 0) | (drapeaux & MF_DEFAULT ? MFS_DEFAULT : 0),
                                  .wID = commande, .dwTypeData = (WCHAR *)texte, .hbmpItem = image };
    InsertMenuItemW(menu, (UINT)GetMenuItemCount(menu), TRUE, &ligne);
}

static void ajouter_entree(HMENU menu, UINT commande, WCHAR symbole, const WCHAR *texte, UINT drapeaux)
{
    // Pas de symbole en contraste élevé : sa couleur ne suivrait pas celle de l'entrée en surbrillance
    HIGHCONTRASTW contraste = { .cbSize = sizeof contraste };
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contraste, &contraste, 0);
    // Windows éteint lui-même l'image d'une entrée grisée
    HBITMAP image = contraste.dwFlags & HCF_HIGHCONTRASTON
                        ? NULL
                        : creer_image_symbole(symbole, GetSysColor(COLOR_MENUTEXT), cote_images);
    ajouter_ligne(menu, commande, image, texte, drapeaux);
}

// Windows ne détruit pas les images avec le menu
static void detruire_menu(HMENU menu)
{
    for (int i = 0; i < GetMenuItemCount(menu); i++) {
        MENUITEMINFOW ligne = { .cbSize = sizeof ligne, .fMask = MIIM_BITMAP };
        if (GetMenuItemInfoW(menu, (UINT)i, TRUE, &ligne) && ligne.hbmpItem) {
            HBITMAP image = ligne.hbmpItem;
            ligne.hbmpItem = NULL;
            SetMenuItemInfoW(menu, (UINT)i, TRUE, &ligne);
            DeleteObject(image);
        }
    }
    DestroyMenu(menu);
}

static void montrer_menu(HWND fenetre, int x, int y)
{
    const POINT ou = { x, y };
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    // Une seule colonne pour les images et les coches
    SetMenuInfo(menu, &(MENUINFO){ .cbSize = sizeof(MENUINFO), .fMask = MIM_STYLE, .dwStyle = MNS_CHECKORBMP });
    UINT ppp = 96, vertical;
    GetDpiForMonitor(MonitorFromPoint(ou, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &ppp, &vertical);
    cote_images = GetSystemMetricsForDpi(SM_CXSMICON, ppp);
    WCHAR titre[TAILLE_TEXTE_AFFICHE + 32];
    composer_texte(titre, _countof(titre), "icon.status", { "status", texte_affiche });
    ajouter_ligne(menu, 0, creer_image_etat(COULEURS_ETATS[icone_affichee], cote_images, point_affiche), titre,
                  MF_GRAYED);
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    ajouter_entree(menu, COMMANDE_PANNEAU, 0xE8A7, lire_texte("menu.dashboard"), MF_DEFAULT);
    if (etat_affiche == ETAT_EN_PAUSE)
        ajouter_entree(menu, COMMANDE_REPRENDRE, 0xE768, lire_texte("button.resume"), 0);
    else
        ajouter_entree(menu, COMMANDE_SUSPENDRE, 0xE769, lire_texte("button.pause"),
                       etat_affiche == ETAT_EN_MARCHE ? 0 : MF_GRAYED);
    EtatLiaison etat;
    const int lu = lire_etat_liaison(&etat), de_l_autre = lu && mise_a_jour_possible(&etat);
    if (de_l_autre || (lu && version_du_site_disponible(&etat))) {
        char numero[TAILLE_NUMERO_VERSION];
        WCHAR texte[TAILLE_TEXTE_MONTRE];
        ecrire_numero_version(de_l_autre ? &etat.mise_a_jour.proposee : &etat.site.version, numero);
        composer_texte(texte, _countof(texte), "menu.install", { "version", .utf8 = numero });
        ajouter_entree(menu, de_l_autre ? COMMANDE_QUESTION_MISE_A_JOUR : COMMANDE_QUESTION_SITE, 0xE896, texte, 0);
    }
    if (logiciels_presents) {
        WCHAR noms[128], texte[TAILLE_TEXTE_MONTRE];
        nommer_logiciels(logiciels_presents, noms, _countof(noms));
        composer_texte(texte, _countof(texte), "icon.conflicts", { "programs", noms });
        ajouter_entree(menu, COMMANDE_LOGICIELS_SEMBLABLES, 0xE7BA, texte, 0);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    ajouter_entree(menu, COMMANDE_PAGE + PAGE_DIAGNOSTIC, 0xE9D9, lire_texte("menu.diagnostics"), 0);
    ajouter_entree(menu, COMMANDE_JOURNAL, 0xE8A5, lire_texte("button.open_log"), 0);
    ajouter_entree(menu, COMMANDE_PAGE + PAGE_A_PROPOS, 0xE946, lire_texte("menu.about"), 0);
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    ajouter_entree(menu, COMMANDE_QUITTER, 0xE711, lire_texte("menu.hide"), 0);
    // Sans premier plan, le menu ne se referme pas quand on clique ailleurs
    SetForegroundWindow(fenetre);
    UINT alignement = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    TrackPopupMenuEx(menu, alignement | TPM_RIGHTBUTTON, x, y, fenetre, NULL);
    PostMessageW(fenetre, WM_NULL, 0, 0);
    detruire_menu(menu);
}

static LRESULT CALLBACK procedure_icone(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == message_barre_creee && message_barre_creee) {
        icone_posee = 0;
        actualiser(fenetre, 1);
        return 0;
    }
    switch (message) {
    case MESSAGE_ICONE:
        switch (LOWORD(lparam)) {
        case WM_CONTEXTMENU:
        case NIN_SELECT:
        case NIN_KEYSELECT: montrer_menu(fenetre, GET_X_LPARAM(wparam), GET_Y_LPARAM(wparam)); break;
        case NIN_BALLOONUSERCLICK: ouvrir_avis(fenetre, retrouver_avis(dernier_avis)); break;
        }
        return 0;
    case MESSAGE_NOTIFICATION: {
        const Avis *avis = retrouver_avis((UINT)wparam);
        if (lparam == NOTIFICATION_CLIQUEE)
            ouvrir_avis(fenetre, avis);
        else if (avis)
            montrer_bulle(fenetre, avis->texte);
        return 0;
    }
    case WM_TIMER:
        actualiser(fenetre, relire_langue());
        return 0;
    case MESSAGE_APPAIRAGE:
        montrer_appairage();
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case COMMANDE_SUSPENDRE: relancer_avec(fenetre, L"--suspendre"); break;
        case COMMANDE_REPRENDRE: relancer_avec(fenetre, L"--reprendre"); break;
        case COMMANDE_JOURNAL: ouvrir_journal(fenetre); break;
        case COMMANDE_PANNEAU: ouvrir_panneau(fenetre, PAGE_COURANTE); break;
        case COMMANDE_QUESTION_MISE_A_JOUR: demander_la_mise_a_jour(NULL, THEME_DE_WINDOWS); break;
        case COMMANDE_QUESTION_SITE: demander_la_version_du_site(NULL, THEME_DE_WINDOWS); break;
        case COMMANDE_LOGICIELS_SEMBLABLES: montrer_conseil_logiciels(fenetre); break;
        case COMMANDE_QUITTER: DestroyWindow(fenetre); break;
        default:
            if (LOWORD(wparam) >= COMMANDE_PAGE && LOWORD(wparam) < COMMANDE_PAGE + NB_PAGES)
                ouvrir_panneau(fenetre, (PagePanneau)(LOWORD(wparam) - COMMANDE_PAGE));
        }
        // L'état change aussitôt que le service répond : il est relu sans attendre le minuteur
        actualiser(fenetre, 0);
        return 0;
    case WM_CLOSE:
        DestroyWindow(fenetre);
        return 0;
    case WM_DESTROY:
        KillTimer(fenetre, MINUTEUR_ETAT);
        retirer_icone(fenetre);
        retirer_notifications();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

// Pour les essais : la même notification que celles de l'icône, sans icône
static int essayer_notification(Urgence urgence)
{
    HWND fenetre = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    int issue = 1;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    preparer_notifications(NULL);
    SetTimer(fenetre, 1, 15000, NULL);
    if (!envoyer_notification(fenetre, MESSAGE_NOTIFICATION, 1, NOM_AFFICHE, L"Essai <d'avis> & de clic, à ignorer.", urgence))
        return 2;
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0 && msg.message != WM_TIMER) {
        if (msg.message == MESSAGE_NOTIFICATION) {
            issue = msg.lParam == NOTIFICATION_CLIQUEE ? 0 : 2;
            break;
        }
        DispatchMessageW(&msg);
    }
    return issue;
}

static int montrer_le_panneau(HINSTANCE instance, PagePanneau page, ThemePanneau theme)
{
    return montrer_panneau(instance, page, theme,
                           &(ActionsPanneau){ ouvrir_journal, executer_elevee, dater_programme, decrire_pilote });
}

// Pour les essais : textes du tableau de bord qui ne tiennent pas dans leur place, chacun une fois
static FILE *textes_coupes;

static void noter_texte_coupe(const WCHAR *texte)
{
    static WCHAR notes[40][TAILLE_TEXTE_MONTRE];
    static int nombre;
    for (int i = 0; i < nombre; i++)
        if (wcsncmp(notes[i], texte, TAILLE_TEXTE_MONTRE - 1) == 0)
            return;
    if (nombre == _countof(notes))
        return;
    wcsncpy_s(notes[nombre++], TAILLE_TEXTE_MONTRE, texte, _TRUNCATE);
    fwprintf(textes_coupes, L"%ls\n", texte);
    fflush(textes_coupes);
}

// Écran de la liste où l'élément vient d'être choisi : celui de la souris. Celui que l'Explorateur transmet à un programme
// lancé est parfois l'écran principal, pour une liste ouverte sur un autre.
static HMONITOR ecran_de_la_liste(void)
{
    POINT souris = { 0, 0 };
    GetCursorPos(&souris);
    return MonitorFromPoint(souris, MONITOR_DEFAULTTONEAREST);
}

static int transmettre_choix_liste(WCHAR **arguments)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    MONITORINFO infos = { .cbSize = sizeof infos };
    GetMonitorInfoW(ecran_de_la_liste(), &infos);
    const RECT *r = &infos.rcMonitor;
    const ReponseIcone reponse = { .version = VERSION_ETAT_LIAISON, .sujet = SUJET_CHOIX_LISTE,
                                   .choix = { _wcstoui64(arguments[0], NULL, 10), wcstoul(arguments[1], NULL, 10),
                                              wcstoul(arguments[2], NULL, 10), (r->left + r->right) / 2,
                                              (r->top + r->bottom) / 2 } };
    return repondre_au_partage(&reponse) ? 0 : 1;
}

// Même question que la liste de Windows, sur l'écran où le fichier se serait ouvert
static int demander_retrait_recent(const WCHAR *nom, HMONITOR ecran)
{
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    MONITORINFO infos = { .cbSize = sizeof infos };
    GetMonitorInfoW(ecran, &infos);
    composer_texte(texte, _countof(texte), "list.missing", { "file", nom });
    // Fenêtre invisible au milieu de cet écran : la boîte se place sur celui de sa propriétaire
    HWND place = CreateWindowExW(WS_EX_TOOLWINDOW, L"Static", NULL, WS_POPUP, (infos.rcWork.left + infos.rcWork.right) / 2,
                                 (infos.rcWork.top + infos.rcWork.bottom) / 2, 1, 1, NULL, NULL, NULL, NULL);
    int reponse = MessageBoxW(place, texte, NOM_LOGICIEL, MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
    if (place)
        DestroyWindow(place);
    return reponse == IDYES;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE precedente, PWSTR ligne, int affichage)
{
    (void)precedente, (void)ligne, (void)affichage;
    int argc = 0;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    admettre_les_essais();
    if (argv && argc == 2 && wcscmp(argv[1], L"--suspendre") == 0)
        return commander_service(COMMANDE_SUSPENDRE_PARTAGE, SERVICE_USER_DEFINED_CONTROL);
    if (argv && argc == 2 && wcscmp(argv[1], L"--reprendre") == 0)
        return commander_service(SERVICE_CONTROL_CONTINUE, SERVICE_PAUSE_CONTINUE);
    if (argv && argc == 2 && wcscmp(argv[1], L"--fermer") == 0)
        return fermer_icone() ? 0 : 1;
    if (argv && argc == 2 && wcscmp(argv[1], L"--mettre-a-jour") == 0) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return (int)demander_la_mise_a_jour(NULL, THEME_DE_WINDOWS);
    }
    if (argv && argc == 3 && wcscmp(argv[1], OPTION_ATTENTE) == 0) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return montrer_attente_mise_a_jour(argv[2], THEME_DE_WINDOWS);
    }
    if (argv && (argc == 5 || argc == 6) && wcscmp(argv[1], OPTION_ELEMENT_LISTE) == 0) {
        if (argc == 6 && wcscmp(argv[5], L"essai") == 0)
            format_du_tube = FORMAT_NOM_TUBE_ETAT_ESSAI;
        return transmettre_choix_liste(argv + 2);
    }
    if (argv && argc == 6 && wcscmp(argv[1], OPTION_OUVRIR_ELEMENT) == 0) {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return ouvrir_element_liste((HWND)(uintptr_t)_wcstoui64(argv[2], NULL, 10), _wcstoui64(argv[3], NULL, 10),
                                    (POINT){ _wtoi(argv[4]), _wtoi(argv[5]) }, demander_retrait_recent)
                   ? 0
                   : 1;
    }
    if (argv && argc == 3 && wcscmp(argv[1], L"--notifier") == 0)
        return essayer_notification(wcscmp(argv[2], L"urgente") == 0 ? NOTIFICATION_URGENTE : NOTIFICATION_ORDINAIRE);
    if (argv && argc == 4 && wcscmp(argv[1], L"--poste") == 0)
        return commander_poste(argv[2], argv[3]);
    if (argv && argc == 3 && wcscmp(argv[1], L"--presents") == 0)
        return ecrire_presents(argv[2]);
    if (argv && argc == 4 && wcscmp(argv[1], L"--reglage") == 0)
        return commander_reglage(argv[2], argv[3]);
    if (argv && argc == 3 && wcscmp(argv[1], L"--diagnostic") == 0)
        return ecrire_diagnostic_dans(argv[2]);
    if (argv && argc >= 2 && argc <= 5 && wcscmp(argv[1], L"--panneau") == 0) {
        const int page = argc == 2 ? PAGE_COURANTE : _wtoi(argv[2]);
        const ThemePanneau theme = argc < 4 ? THEME_DE_WINDOWS : wcscmp(argv[3], L"sombre") == 0 ? THEME_SOMBRE : THEME_CLAIR;
        if (argc > 2 && (page < 0 || page >= NB_PAGES))
            return 2;
        if (argc == 5 && _wfopen_s(&textes_coupes, argv[4], L"w, ccs=UTF-8") == 0 && textes_coupes)
            signaler_texte_coupe = noter_texte_coupe;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return montrer_le_panneau(instance, (PagePanneau)page, theme);
    }
    if (argv && argc == 3 && wcscmp(argv[1], L"--avis") == 0) {
        WCHAR dossier[MAX_PATH], texte[256] = L"rien";
        FILE *sortie = NULL;
        int nombre = compter_fichiers_laisses(dossier);
        if (nombre)
            texte_laisses(nombre, dossier, texte, _countof(texte));
        if (_wfopen_s(&sortie, argv[2], L"w, ccs=UTF-8") != 0 || !sortie)
            return 1;
        fwprintf(sortie, L"%ls\n", texte);
        fclose(sortie);
        return 0;
    }
    // Pour les essais : la description du pilote montrée par « À propos », écrite dans ce fichier
    if (argv && argc == 3 && wcscmp(argv[1], L"--pilote") == 0) {
        WCHAR pilote[384];
        decrire_pilote(pilote, _countof(pilote));
        FILE *sortie = NULL;
        if (_wfopen_s(&sortie, argv[2], L"w, ccs=UTF-8") != 0 || !sortie)
            return 1;
        fwprintf(sortie, L"%ls\n", pilote);
        fclose(sortie);
        return 0;
    }
    if (argv && (argc == 3 || argc == 5) && wcscmp(argv[1], L"--choisir") == 0) {
        if (argc == 5 && wcscmp(argv[3], L"--fenetre") != 0)
            return 2;
        // Seul le panneau peut être cette fenêtre
        HWND parent = argc == 5 ? (HWND)(UINT_PTR)_wcstoui64(argv[4], NULL, 10) : NULL;
        WCHAR classe[64] = L"";
        if (parent && (!GetClassNameW(parent, classe, _countof(classe)) || wcscmp(classe, CLASSE_PANNEAU) != 0))
            parent = NULL;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        return commander_choix(argv[2], parent);
    }
    if (!argv || argc != 1)
        return 2;
    LocalFree(argv);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Une seule icône par session
    HANDLE unique = CreateMutexW(NULL, TRUE, L"Local\\" NOM_PRODUIT L"Icone");
    if (!unique)
        return 0;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Le panneau épinglé à la barre des tâches lance le programme sans argument.
        // Fermé tout de suite : gardé par le panneau, il empêcherait de relancer une icône quittée.
        CloseHandle(unique);
        return montrer_le_panneau(instance, PAGE_COURANTE, THEME_DE_WINDOWS);
    }
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    int cote = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
    for (int i = 0; i < NB_ETATS; i++)
        for (int avertie = 0; avertie < 2; avertie++)
            icones[i][avertie] = creer_icone_etat(COULEURS_ETATS[i], cote, avertie);
    HICON grande = creer_icone_etat(COULEURS_ETATS[ETAT_EN_MARCHE], 96, 0);
    preparer_notifications(grande);
    if (grande)
        DestroyIcon(grande);
    // Annoncé à toutes les fenêtres de premier niveau quand l'explorateur redémarre : une fenêtre de messages seuls
    // ne le recevrait pas
    message_barre_creee = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW classe = { .lpfnWndProc = procedure_icone, .hInstance = instance, .lpszClassName = CLASSE_ICONE };
    RegisterClassW(&classe);
    HWND fenetre = CreateWindowExW(WS_EX_TOOLWINDOW, CLASSE_ICONE, L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, instance,
                                   NULL);
    if (!fenetre)
        return 1;
    // Lancée élevée, l'icône doit encore recevoir les messages de l'explorateur, qui tourne au niveau ordinaire
    ChangeWindowMessageFilterEx(fenetre, message_barre_creee, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(fenetre, MESSAGE_ICONE, MSGFLT_ALLOW, NULL);
    actualiser(fenetre, 1);
    SetTimer(fenetre, MINUTEUR_ETAT, PERIODE_ETAT_MS, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    for (int i = 0; i < NB_ETATS; i++)
        for (int avertie = 0; avertie < 2; avertie++)
            if (icones[i][avertie])
                DestroyIcon(icones[i][avertie]);
    CoUninitialize();
    ReleaseMutex(unique);
    CloseHandle(unique);
    return 0;
}
