#include "poste.h"

#include "afficher_fenetres.h"
#include "capture_outil.h"
#include "cles_windows.h"
#include "decouverte.h"
#include "diagnostic.h"
#include "disposition_retenue.h"
#include "mise_a_jour.h"
#include "mise_a_jour_en_session.h"
#include "entrees_windows.h"
#include "etat_liaison.h"
#include "fichiers_demande.h"
#include "fichiers_source.h"
#include "fenetres_windows.h"
#include "montrer_fenetres.h"
#include "glisser.h"
#include "glisser_windows.h"
#include "pilote_ecran.h"
#include "presse_papiers_windows.h"
#include "rejeu_distant.h"
#include "rejoueur.h"
#include "saisie_invisible.h"
#include "tenue_originaux.h"
#include "zones_miroirs.h"
#include "zone_de_travail.h"
#include "place_du_panneau.h"

#include <dbghelp.h>
#include <dwmapi.h>
// ws2tcpip.h d'abord : iphlpapi.h n'y déclare les routes et les adresses qu'à cette condition
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <wtsapi32.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <wchar.h>
#include <windowsx.h>

#define MESSAGE_SOURIS_A_ENVOYER (WM_APP + 3)
#define MESSAGE_TOUCHE_A_ENVOYER (WM_APP + 4)
#define MESSAGE_PASSAGE_A_ENVOYER (WM_APP + 6)
#define MESSAGE_VERROUILLAGES_A_ENVOYER (WM_APP + 9)
#define MESSAGE_VERROUILLAGE_SESSION_A_ENVOYER (WM_APP + 10)
// wParam : numéro du glisser mené ici et passé à l'autre poste, lParam : son issue (IssueGlisser)
#define MESSAGE_FIN_GLISSER_A_ENVOYER (WM_APP + 11)
// Emballé comme MESSAGE_SOURIS_A_ENVOYER (MESSAGE_APPUI_SUR_MIROIR)
#define MESSAGE_APPUI_MIROIR_A_ENVOYER (WM_APP + 12)
// wParam : 1 appui gauche, 0 relâchement (MESSAGE_EMPRUNT_SOURIS)
#define MESSAGE_EMPRUNT_A_ENVOYER (WM_APP + 13)
// lParam : texte à libérer (WCHAR *), wParam : son nombre d'unités ; ou lParam nul, wParam : une seule unité
#define MESSAGE_TEXTE_A_ENVOYER (WM_APP + 14)
#define MINUTEUR_CURSEUR 1
#define MINUTEUR_SURVEILLANCE 4
#define PERIODE_PRESENCE_MS 1000
#define DELAI_SILENCE_MS 5000  // silence de l'autre poste au-delà duquel la liaison est tenue pour coupée
// Pour les essais : signalé, cet événement plonge la liaison dans un trou noir (Poste.trou_noir_ms)
#define NOM_EVENEMENT_TROU_NOIR L"PartageFenetresTrouNoir"
#define CLASSE_PILOTAGE L"PartageFenetresPilotage"
// Un programme lancé en arrière-plan ne reçoit pas Ctrl+C : il s'arrête aussi quand cet événement est signalé,
// par exemple depuis PowerShell : [Threading.EventWaitHandle]::OpenExisting('PartageFenetresArret').Set()
#define NOM_EVENEMENT_ARRET L"PartageFenetresArret"
#define DELAI_BLOCAGE_MS 5000
// Au-delà, un tour de la surveillance (500 ms de pause) révèle une suspension du processus
#define DELAI_SUSPENSION_MS 2000
#define LIGNES_MAX_JOURNAL 50000

Poste poste;

static DWORD fil_principal;
static int arret_demande = 0;
// Ctrl+C ou événement d'arrêt, lisible même quand le fil principal ne traite pas ses messages
static volatile LONG arret_externe = 0;
// Le service a demandé le mode essai : l'arrêt de patienter n'est alors pas un arrêt du programme
static volatile LONG mode_essai = 0;
static HANDLE evenement_arret = NULL, evenement_mode_essai = NULL, evenement_suspension = NULL;
static LARGE_INTEGER frequence_compteur;
static HANDLE fil_reception = NULL, fil_ecrans_virtuels = NULL;
static int miroirs_demarres = 0;
static int glisser_demarre = 0;
// Identité de ce poste et postes qu'il connaît, chargées avant la liaison
static IdentitePoste identite;
static PostesAppaires appaires;
// Postes refusés par « Bloquer… si je refuse » : refusés sans question
static PostesAppaires refuses;
static Rangement rangement;

// --- Outils

LONG64 microsecondes_depuis(LARGE_INTEGER debut)
{
    LARGE_INTEGER maintenant;
    QueryPerformanceCounter(&maintenant);
    return (maintenant.QuadPart - debut.QuadPart) * 1000000 / frequence_compteur.QuadPart;
}

// Une ligne par image prise et par capture ouverte, écrite par le seul fil d'envoi
static int lignes_journal = 0;
static ULONGLONG debut_journal;

void journaliser(const char *format, ...)
{
    if (!poste.journal || lignes_journal >= LIGNES_MAX_JOURNAL)
        return;
    va_list arguments;
    va_start(arguments, format);
    fprintf(poste.journal, "%7llu ", GetTickCount64() - debut_journal);
    vfprintf(poste.journal, format, arguments);
    va_end(arguments);
    lignes_journal++;
}

void afficher_description(const char *titre, const DescriptionPoste *d)
{
    printf("%s :\n", titre);
    for (uint32_t i = 0; i < d->nb_ecrans; i++) {
        const DescriptionEcran *e = &d->ecrans[i];
        printf("  %u. %ux%u en (%d,%d), %u %%, %u Hz, réserves [%u,%u,%u,%u]%s\n", i + 1, e->largeur, e->hauteur, e->x,
               e->y, e->echelle, e->frequence, e->reserve_gauche, e->reserve_haut, e->reserve_droite, e->reserve_bas,
               e->principal ? ", principal" : "");
    }
}

Zone zone_d_ecran(const DescriptionEcran *e)
{
    Zone z = { e->x, e->y, e->x + (int32_t)e->largeur, e->y + (int32_t)e->hauteur };
    return z;
}

int32_t largeur_zone(Zone z)
{
    return z.droite - z.gauche;
}

int32_t hauteur_zone(Zone z)
{
    return z.bas - z.haut;
}

void noter_maximum(volatile LONG *maximum, LONG valeur)
{
    LONG actuel;
    while ((actuel = *maximum) < valeur && InterlockedCompareExchange(maximum, valeur, actuel) != actuel)
        ;
}

// --- Arrêt demandé

static BOOL WINAPI gestion_console(DWORD evenement)
{
    (void)evenement;
    InterlockedExchange(&arret_externe, 1);
    PostThreadMessageW(fil_principal, WM_QUIT, 0, 0);
    return TRUE;
}

static DWORD WINAPI attendre_demande_arret(LPVOID evenement)
{
    if (WaitForSingleObject((HANDLE)evenement, INFINITE) == WAIT_OBJECT_0) {
        InterlockedExchange(&arret_externe, 1);
        PostThreadMessageW(fil_principal, WM_QUIT, 0, 0);
    }
    return 0;
}

static DWORD WINAPI attendre_mode_essai(LPVOID evenement)
{
    if (WaitForSingleObject((HANDLE)evenement, INFINITE) == WAIT_OBJECT_0) {
        InterlockedExchange(&mode_essai, 1);
        InterlockedExchange(&arret_externe, 1);
        PostThreadMessageW(fil_principal, WM_QUIT, 0, 0);
    }
    return 0;
}

// L'autre poste est passé en mode essai (son au revoir le dit) : ce poste attend la pause de son propre service en
// gardant ses écrans
static volatile LONG autre_en_mode_essai = 0;

int mode_essai_demande(void)
{
    return InterlockedCompareExchange(&mode_essai, 0, 0) != 0 ||
           (poste.mode_essai_possible && evenement_mode_essai && InterlockedCompareExchange(&autre_en_mode_essai, 0, 0));
}

int patienter(DWORD duree_ms)
{
    ULONGLONG fin = duree_ms == INFINITE ? ULLONG_MAX : GetTickCount64() + duree_ms;
    while (!arret_demande) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                arret_demande = 1;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        ULONGLONG maintenant = GetTickCount64();
        if (arret_demande || maintenant >= fin)
            break;
        MsgWaitForMultipleObjects(0, NULL, FALSE, fin == ULLONG_MAX ? INFINITE : (DWORD)(fin - maintenant),
                                  QS_ALLINPUT);
    }
    return !arret_demande;
}

// --- Surveillance des fils : une image mémoire est écrite à côté du programme, pour lire ensuite la pile de chaque
// fil (cdb -z)

typedef struct {
    const char *nom;
    volatile LONG64 battement;  // instant du début de l'étape en cours, 0 si le fil attend normalement
    const char *volatile etape;
    int signale;
} FilSurveille;

static FilSurveille fils_surveilles[NB_FILS_SURVEILLES] = {
    { "d'envoi", 0, "", 0 }, { "principal", 0, "", 0 }, { "de réception", 0, "", 0 },
};
static HANDLE fil_surveillance;
static volatile LONG arret_surveillance = 0;

void noter_etape(int fil, const char *etape)
{
    fils_surveilles[fil].etape = etape;
    InterlockedExchange64(&fils_surveilles[fil].battement, (LONG64)GetTickCount64());
}

void noter_attente(int fil)
{
    InterlockedExchange64(&fils_surveilles[fil].battement, 0);
}

// Le partage du service écrit dans le dossier de ses journaux ; un partage lancé à la main, à côté du programme
static int dossier_images_memoire(WCHAR dossier[MAX_PATH])
{
    if (poste.rangement_machine && rangement.dossier[0]) {
        swprintf_s(dossier, MAX_PATH, L"%ls\\journaux", rangement.dossier);
        return CreateDirectoryW(dossier, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
    }
    DWORD longueur = GetModuleFileNameW(NULL, dossier, MAX_PATH);
    WCHAR *separateur = wcsrchr(dossier, L'\\');
    if (!longueur || longueur == MAX_PATH || !separateur)
        return 0;
    *separateur = 0;
    return 1;
}

static void ecrire_image_memoire(void)
{
    WCHAR dossier[MAX_PATH], chemin[MAX_PATH];
    if (!dossier_images_memoire(dossier) ||
        swprintf_s(chemin, MAX_PATH, L"%ls\\blocage_%lu_%llu.dmp", dossier, GetCurrentProcessId(),
                   GetTickCount64()) < 0)
        return;
    HANDLE fichier = CreateFileW(chemin, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (fichier == INVALID_HANDLE_VALUE)
        return;
    BOOL ecrite = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), fichier,
                                    MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules, NULL, NULL, NULL);
    CloseHandle(fichier);
    printf("SURVEILLANCE : image mémoire %s : %ls\n", ecrite ? "écrite" : "NON écrite", chemin);
}

static DWORD WINAPI surveiller_fils(LPVOID parametre)
{
    (void)parametre;
    ULONGLONG tour_precedent = GetTickCount64();
    while (!InterlockedCompareExchange(&arret_surveillance, 0, 0)) {
        Sleep(500);
        ULONGLONG maintenant = GetTickCount64();
        // Un tour très en retard : tout le processus était suspendu (veille de Windows), et l'horloge a continué.
        // Les étapes en cours repartent de maintenant, sinon la durée de la veille passerait pour un blocage.
        if (maintenant - tour_precedent > DELAI_SUSPENSION_MS) {
            for (int i = 0; i < NB_FILS_SURVEILLES; i++) {
                LONG64 debut = InterlockedCompareExchange64(&fils_surveilles[i].battement, 0, 0);
                if (debut)
                    InterlockedCompareExchange64(&fils_surveilles[i].battement, (LONG64)maintenant, debut);
            }
            printf("SURVEILLANCE : processus suspendu pendant %llu ms (veille de Windows ?)\n",
                   maintenant - tour_precedent);
        }
        tour_precedent = maintenant;
        for (int i = 0; i < NB_FILS_SURVEILLES; i++) {
            FilSurveille *f = &fils_surveilles[i];
            LONG64 debut = InterlockedCompareExchange64(&f->battement, 0, 0);
            // Une étape notée depuis la lecture de l'horloge commence après « maintenant »
            ULONGLONG duree = debut && (ULONGLONG)debut < maintenant ? maintenant - (ULONGLONG)debut : 0;
            if (duree > DELAI_BLOCAGE_MS && !f->signale) {
                f->signale = 1;
                printf("SURVEILLANCE : le fil %s est bloqué depuis %llu ms, étape « %s »\n", f->nom, duree, f->etape);
                fflush(stdout);
                ecrire_image_memoire();
            } else if (duree <= DELAI_BLOCAGE_MS && f->signale) {
                f->signale = 0;
                printf("SURVEILLANCE : le fil %s repart\n", f->nom);
            }
        }
        fflush(stdout);
    }
    return 0;
}

static void demarrer_surveillance(void)
{
    InterlockedExchange(&arret_surveillance, 0);
    fil_surveillance = CreateThread(NULL, 0, surveiller_fils, NULL, 0, NULL);
}

static void arreter_surveillance(void)
{
    InterlockedExchange(&arret_surveillance, 1);
    if (fil_surveillance) {
        WaitForSingleObject(fil_surveillance, 2000);
        CloseHandle(fil_surveillance);
        fil_surveillance = NULL;
    }
}

// Pour l'icône, par le fil de son tube (diagnostic.h)
static void remplir_diagnostic(DiagnosticPartage *d)
{
    ULONGLONG maintenant = GetTickCount64();
    for (int i = 0; i < NB_FILS_SURVEILLES && fil_surveillance; i++) {
        LONG64 debut = InterlockedCompareExchange64(&fils_surveilles[i].battement, 0, 0);
        if (!fils_surveilles[i].signale || !debut || (ULONGLONG)debut >= maintenant)
            continue;
        d->blocage_ms = (uint32_t)(maintenant - (ULONGLONG)debut);
        break;
    }
    d->rejoueur = sonder_rejoueur(&d->reponse_rejoueur_ms);
    for (int i = 0; i < NB_PROCESSUS_CIBLES; i++)
        d->cibles[i].etat = sonder_cibles(i, &d->cibles[i].relance_ms);
    d->ecrans_voulus = (uint32_t)poste.nb_virtuels;
    d->ecrans_presents = (uint32_t)compter_surfaces_virtuelles();
    d->ecrans_prets = InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) != 0;
    int compensees;
    d->barres = (uint32_t)accord_des_barres(&compensees);
    d->barres_compensees = (uint32_t)compensees;
}

// --- Ouverture

static int attendre_type(Liaison *liaison, uint16_t attendu, const uint8_t **contenu, uint32_t *longueur)
{
    uint16_t type;
    if (!recevoir_message(liaison, &type, contenu, longueur))
        return 0;
    if (type != attendu) {
        printf("Message inattendu : type %u au lieu de %u\n", type, attendu);
        return 0;
    }
    return 1;
}

static const char *nom_cote(CoteAutre cote)
{
    static const char *const NOMS[] = { "non précisé", "à droite", "à gauche", "au-dessus", "en dessous",
                                        "placé librement" };
    return cote <= COTE_LIBRE ? NOMS[cote] : "inconnu";
}

static const char *nom_bord(CoteAutre cote)
{
    static const char *const NOMS[] = { "inconnu", "droit", "gauche", "haut", "bas" };
    return cote <= COTE_DESSOUS ? NOMS[cote] : NOMS[0];
}

static const char *nom_alignement(const ReglagePlacement *place)
{
    static const char *const NOMS[2][3] = { { "hauts alignés", "centré", "bas alignés" },
                                            { "bords gauches alignés", "centré", "bords droits alignés" } };
    return NOMS[place->cote == COTE_DESSUS || place->cote == COTE_DESSOUS][place->alignement];
}

static void changer_reglage(const ReglagePlacement *placement)
{
    poste.placement = *placement;
    if (poste.placement_change)
        poste.placement_change(poste.nom_de_l_autre, placement);
}

// Port TCP où l'autre poste écoute, dit par son bonjour ; 0 : pas connu
static uint16_t port_de_l_autre;

// Session de ce lancement, et celle de l'autre poste, reçue à l'établissement de la liaison (SessionsBonjour)
static uint64_t session_ici, session_de_l_autre;

static void tirer_session(void)
{
    if (!tirer_hasard((uint8_t *)&session_ici, sizeof session_ici))
        session_ici = ((uint64_t)GetCurrentProcessId() << 32) ^ GetTickCount64();
    if (!session_ici)
        session_ici = 1;
}

// Nom donné par l'autre poste à la reconnaissance : son bonjour ne le donne pas dans une autre version
static char nom_reconnu[TAILLE_MAX_NOM_POSTE];
// Dernier poste rencontré avec un autre protocole, et ce protocole ; 0 sans tel poste
static char nom_autre_version[TAILLE_MAX_NOM_POSTE];
static uint32_t protocole_autre_version;

// Programme de l'autre poste, au journal et pour l'icône
static void noter_fiche(const char *nom, const FichePoste *fiche)
{
    char la_bas[TAILLE_TEXTE_FICHE], ici[TAILLE_TEXTE_FICHE];
    const FichePoste d_ici = fiche_de_ce_programme();
    decrire_fiche(fiche, la_bas);
    decrire_fiche(&d_ici, ici);
    printf("Programme de %s : %s ; ici : %s\n", nom, la_bas, ici);
    publier_fiche(nom, fiche);
}

static void constater_autre_version(uint32_t version, const FichePoste *fiche)
{
    strcpy_s(nom_autre_version, sizeof nom_autre_version, nom_reconnu);
    protocole_autre_version = version;
    if (version < VERSION_PROTOCOLE)
        printf("%s a une version plus ancienne que celle de ce poste (protocole %u, %u ici) : à mettre à jour\n",
               nom_autre_version, version, VERSION_PROTOCOLE);
    else
        printf("Ce poste a une version plus ancienne que celle de %s (protocole %u, %u là-bas) : à mettre à jour\n",
               nom_autre_version, VERSION_PROTOCOLE, version);
    noter_fiche(nom_autre_version, fiche);
}

// Une mise à jour acceptée a été coupée en route : elle reprend à la liaison suivante, sans pause entre les deux
static int mise_a_jour_a_reprendre;

// Programme de l'autre poste, donné par son bonjour ; il ne change pas pendant une session
static FichePoste fiche_de_l_autre;

static EchangeLocal mises_a_jour_d_ici(void)
{
    return (EchangeLocal){ .dossier = poste.dossier_mises_a_jour, .cles = poste.cles_mises_a_jour,
                           .nb_cles = poste.nb_cles_mises_a_jour, .arret = &arret_externe };
}

// L'autre poste a un autre protocole : celui dont le programme est le plus ancien propose à son utilisateur la version
// de l'autre, et la reçoit une fois acceptée. Renvoie 0 si aucun des deux n'a rien à attendre de l'autre.
static int echanger_mise_a_jour(const FichePoste *autre, uint32_t protocole)
{
    const EchangeLocal local = mises_a_jour_d_ici();
    RoleMiseAJour role = role_de_ce_poste(&local, autre);
    mise_a_jour_a_reprendre = 0;
    if (role == ROLE_MISE_A_JOUR_FOURNIR) {
        annoncer_fourniture(paquet_disponible(&local, autre));
        fournir_paquets(poste.liaison, &local);
        return 1;
    }
    if (role == ROLE_MISE_A_JOUR_AUCUN || protocole < VERSION_PROTOCOLE) {
        retirer_la_proposition();
        return 0;
    }
    // Aucun partage à couper entre deux protocoles différents : un accord automatique vaut aussitôt
    if (!proposer_version(autre, poste.mises_a_jour_automatiques && poste.mises_a_jour_automatiques()))
        return 0;
    mise_a_jour_a_reprendre = recevoir_version_acceptee(poste.liaison, &local, autre, poste.mise_a_jour_recue) ==
                              MISE_A_JOUR_INTERROMPUE;
    return 1;
}

typedef enum {
    PRESENTATIONS_AUTRE_VERSION = -2,      // l'autre poste a un autre protocole
    PRESENTATIONS_SESSION_ANTERIEURE = -1,  // il reprend une session antérieure à ce lancement
    PRESENTATIONS_ECHEC = 0,
    PRESENTATIONS_FAITES = 1,
} IssuePresentations;

// Chacun envoie son bonjour et la description de ses écrans, dans son repère, puis lit ceux de l'autre
static IssuePresentations echanger_presentations(void)
{
    uint8_t bonjour[TAILLE_MAX_BONJOUR], description[512];
    const SessionsBonjour sessions = { session_ici, 0, poste.port };
    const FichePoste d_ici = fiche_de_ce_programme();
    if (poste.placement_regle)
        poste.placement_regle(nom_reconnu, &poste.placement);
    size_t taille_bonjour = ecrire_bonjour(&d_ici, &poste.placement, &sessions, poste.nom, bonjour, sizeof bonjour);
    size_t taille = serialiser_description_poste(&poste.local, description, sizeof description);
    if (!taille || !taille_bonjour ||
        !envoyer_message(poste.liaison, MESSAGE_BONJOUR, bonjour, (uint32_t)taille_bonjour) ||
        !envoyer_message(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, description, (uint32_t)taille))
        return PRESENTATIONS_ECHEC;
    const uint8_t *contenu;
    uint32_t longueur, version;
    FichePoste fiche;
    ReglagePlacement place_annoncee;
    SessionsBonjour recues;
    if (!attendre_type(poste.liaison, MESSAGE_BONJOUR, &contenu, &longueur) ||
        !lire_bonjour(contenu, longueur, &version, &fiche, &place_annoncee, &recues, poste.nom_de_l_autre,
                      sizeof poste.nom_de_l_autre))
        return PRESENTATIONS_ECHEC;
    if (version != VERSION_PROTOCOLE) {
        constater_autre_version(version, &fiche);
        surveiller_silence(poste.liaison, DELAI_SILENCE_MS);
        // Sans mise à jour, sa description est lue avant de fermer : une fermeture sur des octets non lus peut lui
        // faire perdre le bonjour d'ici, et avec lui la raison de la coupure
        if (!echanger_mise_a_jour(&fiche, version))
            attendre_type(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, &contenu, &longueur);
        return PRESENTATIONS_AUTRE_VERSION;
    }
    protocole_autre_version = 0;
    retirer_la_proposition();
    // Il voit dans ce lancement un poste relancé : il prend fin de son côté, et le service le relance
    if (recues.poursuivie) {
        printf("%s reprend une session antérieure à ce lancement : attente de sa relance\n", poste.nom_de_l_autre);
        return PRESENTATIONS_SESSION_ANTERIEURE;
    }
    session_de_l_autre = recues.emetteur;
    port_de_l_autre = recues.port;
    fiche_de_l_autre = fiche;
    printf("Autre poste : %s\n", poste.nom_de_l_autre);
    noter_fiche(poste.nom_de_l_autre, &fiche);
    int premier = vient_en_premier(poste.nom, poste.nom_de_l_autre, poste.ecoute);
    PlacementChoisi choisi = choisir_placement(premier, &poste.placement, &place_annoncee, &poste.place_de_l_autre);
    if (choisi == PLACEMENT_INCONNU) {
        printf("Place inconnue annoncée par l'autre poste : côté %d, alignement %d\n", (int)place_annoncee.cote,
               (int)place_annoncee.alignement);
        return PRESENTATIONS_ECHEC;
    }
    poste.autre_a_droite = poste.place_de_l_autre.cote == COTE_DROITE;
    if (choisi == PLACEMENT_DE_L_AUTRE) {
        // « Non précisé » se reprend tel quel, et non le côté qui en découle
        ReglagePlacement repris = poste.place_de_l_autre;
        if (place_annoncee.cote == COTE_NON_PRECISE)
            repris.cote = COTE_NON_PRECISE;
        if (!memes_placements(&repris, &poste.placement)) {
            printf("Place réglée ici : %s ; le réglage de l'autre poste l'emporte\n", nom_cote(poste.placement.cote));
            changer_reglage(&repris);
        }
    }
    return attendre_type(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, &contenu, &longueur) &&
                   deserialiser_description_poste(contenu, longueur, &poste.distant)
               ? PRESENTATIONS_FAITES
               : PRESENTATIONS_ECHEC;
}

#define FICHIER_DISPOSITION L"disposition_ecrans.bin"
static DispositionRetenue disposition;  // dernière lue ou enregistrée
// poste.local est la disposition attendue, pas celle du moment, tant que les écrans virtuels ne sont pas là
static int disposition_prevue;

// Disposition retenue qui n'est plus la bonne. Une nouvelle n'est retenue qu'une fois stable : si la session finit
// avant, la suivante se passe de prévision. Une prévision fausse lui ferait créer ses écrans virtuels deux fois.
static void oublier_disposition(void)
{
    if (poste.meme_machine || !disposition.version)
        return;
    memset(&disposition, 0, sizeof disposition);
    if (!enregistrer_donnee(&rangement, FICHIER_DISPOSITION, &disposition, sizeof disposition))
        printf("Disposition des écrans de ce poste impossible à oublier\n");
}

static IssuePresentations presenter_ce_poste(void)
{
    decrire_ecrans(&poste.local, 0, poste.noms_reels);
    afficher_description("Écrans de ce poste", &poste.local);
    disposition_prevue = 0;
    if (!poste.meme_machine) {
        if (!lire_donnee(&rangement, FICHIER_DISPOSITION, &disposition, sizeof disposition))
            disposition.version = 0;
        disposition_prevue = prevoir_disposition(&disposition, &poste.local, poste.noms_reels);
        if (disposition_prevue)
            afficher_description("Écrans de ce poste une fois les écrans virtuels posés, d'après la dernière session",
                                 &poste.local);
    }
    return echanger_presentations();
}

static int deposer_changements(const ReglagePlacement *place, const uint8_t *contenu, uint32_t longueur);

// À la reprise : mêmes présentations, sur la nouvelle liaison. Renvoie 1 si l'autre poste et sa session sont ceux du
// début de la session, -1 s'ils ont changé (la session ne peut pas continuer), 0 si l'échange a échoué.
// Une place ou des écrans changés pendant la coupure sont déposés pour le fil principal, qui les suit.
static int verifier_presentations(Liaison *liaison)
{
    uint8_t bonjour[TAILLE_MAX_BONJOUR], description[512], attendue[512];
    const SessionsBonjour sessions = { session_ici, session_de_l_autre, poste.port };
    const FichePoste d_ici = fiche_de_ce_programme();
    size_t taille_bonjour = ecrire_bonjour(&d_ici, &poste.placement, &sessions, poste.nom, bonjour, sizeof bonjour);
    size_t taille = serialiser_description_poste(&poste.local, description, sizeof description);
    size_t taille_attendue = serialiser_description_poste(&poste.distant, attendue, sizeof attendue);
    if (!taille || !taille_bonjour || !taille_attendue ||
        !envoyer_message(liaison, MESSAGE_BONJOUR, bonjour, (uint32_t)taille_bonjour) ||
        !envoyer_message(liaison, MESSAGE_DESCRIPTION_ECRANS, description, (uint32_t)taille))
        return 0;
    const uint8_t *contenu;
    uint32_t longueur, version;
    FichePoste fiche;
    ReglagePlacement place_annoncee;
    char nom[TAILLE_MAX_NOM_POSTE];
    SessionsBonjour recues;
    if (!attendre_type(liaison, MESSAGE_BONJOUR, &contenu, &longueur) ||
        !lire_bonjour(contenu, longueur, &version, &fiche, &place_annoncee, &recues, nom, sizeof nom))
        return 0;
    if (version != VERSION_PROTOCOLE || strcmp(nom, poste.nom_de_l_autre) != 0) {
        printf("Reprise : l'autre poste a changé (%s, version %u)\n", nom, version);
        return -1;
    }
    // Le partage neuf de l'autre poste attend celui de ce poste : la session prend fin, le service le relance
    if (recues.emetteur != session_de_l_autre) {
        printf("Reprise : l'autre poste a été relancé ; ce poste se relance aussi\n");
        return -1;
    }
    port_de_l_autre = recues.port;
    ReglagePlacement place;
    PlacementChoisi choisi =
        choisir_placement(vient_en_premier(poste.nom, nom, poste.ecoute), &poste.placement, &place_annoncee, &place);
    int place_changee = !memes_placements(&place, &poste.place_de_l_autre);
    // Quand la place d'ici l'emporte, c'est déjà celle que suit ce poste : un écart n'aurait pas d'explication
    if (choisi == PLACEMENT_INCONNU || (place_changee && choisi != PLACEMENT_DE_L_AUTRE)) {
        printf("Reprise : la place de l'autre poste est inconnue ou incohérente ; relancer les deux postes\n");
        return -1;
    }
    if (!attendre_type(liaison, MESSAGE_DESCRIPTION_ECRANS, &contenu, &longueur))
        return 0;
    // Place adoptée par l'autre poste pendant la coupure, plus récente que celle d'ici, et écrans changés pendant la
    // coupure : suivis comme en cours de session, une fois la liaison reprise
    int ecrans_changes = longueur != taille_attendue || memcmp(contenu, attendue, longueur) != 0;
    if ((place_changee || ecrans_changes) &&
        !deposer_changements(place_changee ? &place_annoncee : NULL, ecrans_changes ? contenu : NULL, longueur)) {
        printf("Reprise : description des écrans de l'autre poste illisible\n");
        return -1;
    }
    if (place_changee)
        printf("Reprise : la place de l'autre poste a changé pendant la coupure ; ce poste la suit\n");
    if (ecrans_changes)
        printf("Reprise : les écrans de l'autre poste ont changé pendant la coupure ; ce poste les suit\n");
    return 1;
}

// --- Chiffrement de la liaison et appairage

static int preparer_identite(void)
{
    if (!(poste.rangement_machine ? rangement_machine(&rangement) : rangement_utilisateur(&rangement))) {
        printf("Dossier des clés introuvable\n");
        return 0;
    }
    const WCHAR *dossier_cles = rangement.dossier;
    switch (preparer_rangement(&rangement)) {
    case RANGEMENT_PRET:
        break;
    case RANGEMENT_DOUTEUX:
        printf("Le dossier %ls est modifiable par d'autres comptes que SYSTEM et les administrateurs : il a pu\n"
               "être créé par un autre compte et recevoir une fausse liste de postes appairés. Le supprimer, puis\n"
               "relancer.\n", dossier_cles);
        return 0;
    default:
        printf("Dossier des clés impossible à créer ou à examiner : %ls%s\n", dossier_cles,
               poste.rangement_machine ? " (lancer en administrateur)" : "");
        return 0;
    }
    EtatIdentite etat = poste.nouvelle_identite ? recreer_identite(&rangement, &identite)
                                                : charger_ou_creer_identite(&rangement, &identite);
    switch (etat) {
    case IDENTITE_CHARGEE:
        break;
    case IDENTITE_CREEE:
        printf("Identité de ce poste créée dans %ls\n", dossier_cles);
        break;
    case IDENTITE_ILLISIBLE:
        printf("L'identité de ce poste (%ls\\identite.cle) ne se relit pas : autre compte Windows, profil copié d'un\n"
               "autre poste, ou fichier abîmé. Relancer avec --nouvelle-identite pour en créer une autre ; les postes\n"
               "appairés demanderont alors un nouvel appairage.\n", dossier_cles);
        return 0;
    default:
        printf("Création de l'identité de ce poste impossible dans %ls\n", dossier_cles);
        return 0;
    }
    int ligne = 0;
    if (!charger_postes_appaires(&rangement, &appaires, &ligne)) {
        printf("Fichier des postes appairés illisible ou mal formé (ligne %d) : %ls\\postes_appaires.txt\n"
               "Le corriger, ou le supprimer pour refaire les appairages.\n", ligne, dossier_cles);
        return 0;
    }
    // Abîmé, il ne doit pas empêcher le partage : les postes refusés redemanderont
    if (!charger_postes_refuses(&rangement, &refuses, &ligne))
        printf("Fichier des postes refusés illisible ou mal formé (ligne %d), ignoré : %ls\\postes_refuses.txt\n",
               ligne, dossier_cles);
    publier_copies(&rangement);
    return 1;
}

// Reçoit une étape de la poignée de main, de la taille attendue
static int recevoir_etape(Liaison *liaison, uint8_t *etape, uint32_t taille)
{
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur, version;
    FichePoste fiche;
    ReglagePlacement place;
    SessionsBonjour sessions;
    char nom[TAILLE_MAX_NOM_POSTE];
    if (!recevoir_message(liaison, &type, &contenu, &longueur))
        return 0;
    // Une version sans chiffrement commence par son bonjour
    if (type == MESSAGE_BONJOUR &&
        lire_bonjour(contenu, longueur, &version, &fiche, &place, &sessions, nom, sizeof nom)) {
        printf("Version du protocole incompatible : %u ici, %u sur l'autre poste\n", VERSION_PROTOCOLE, version);
        return 0;
    }
    if (type != MESSAGE_POIGNEE || longueur != taille) {
        printf("Poignée de main : message inattendu (type %u, %u octets)\n", type, longueur);
        return 0;
    }
    memcpy(etape, contenu, taille);
    return 1;
}

static int envoyer_etape(Liaison *liaison, const uint8_t *etape, uint32_t taille)
{
    return envoyer_message(liaison, MESSAGE_POIGNEE, etape, taille);
}

// Poignée de main (chiffrement.h), puis chiffrement de la liaison. ecoute : ce poste a accepté la liaison, il est
// donc le répondeur. identite_autre reçoit la clé publique d'identité de l'autre poste, *code le code de confirmation.
static int serrer_la_main(Liaison *liaison, int ecoute, uint8_t identite_autre[TAILLE_CLE], uint32_t *code)
{
    static PoigneeDeMain poignee;
    uint8_t alea[TAILLE_ALEA];
    if (!tirer_hasard(alea, sizeof alea)) {
        printf("Hasard indisponible\n");
        return 0;
    }
    commencer_poignee(&poignee, ecoute ? ROLE_REPONDEUR : ROLE_INITIATEUR, &identite, alea);
    SecureZeroMemory(alea, sizeof alea);

    uint8_t engagement[TAILLE_ENGAGEMENT], cles[TAILLE_CLES_POIGNEE], cles_recues[TAILLE_CLES_POIGNEE];
    uint8_t confirmation[TAILLE_CONFIRMATION], confirmation_recue[TAILLE_CONFIRMATION];
    SessionChiffree session;
    int ok, refus = 0;  // refus : ce qui a été reçu ne convient pas à la poignée de main
    if (ecoute) {
        ok = ecrire_engagement(&poignee, engagement) && envoyer_etape(liaison, engagement, sizeof engagement) &&
             recevoir_etape(liaison, cles_recues, sizeof cles_recues);
        if (ok && !repondre_cles(&poignee, cles_recues, cles))
            ok = 0, refus = 1;
        ok = ok && envoyer_etape(liaison, cles, sizeof cles);
    } else {
        ok = recevoir_etape(liaison, engagement, sizeof engagement) &&
             repondre_engagement(&poignee, engagement, cles) && envoyer_etape(liaison, cles, sizeof cles) &&
             recevoir_etape(liaison, cles_recues, sizeof cles_recues);
        if (ok && !lire_cles(&poignee, cles_recues))
            ok = 0, refus = 1;
    }
    ok = ok && ecrire_confirmation(&poignee, confirmation) &&
         envoyer_etape(liaison, confirmation, sizeof confirmation) &&
         recevoir_etape(liaison, confirmation_recue, sizeof confirmation_recue);
    if (ok && !verifier_confirmation(&poignee, confirmation_recue, &session))
        ok = 0, refus = 1;
    if (!ok) {
        printf(refus ? "Poignée de main refusée : l'autre poste n'a pas prouvé l'identité qu'il annonce, ou les "
                       "échanges ont été altérés\n"
                     : "Poignée de main inachevée : liaison coupée ou message inattendu\n");
        SecureZeroMemory(&poignee, sizeof poignee);
        return 0;
    }
    memcpy(identite_autre, poignee.identite_autre, TAILLE_CLE);
    *code = poignee.code;
    SecureZeroMemory(&poignee, sizeof poignee);
    chiffrer_liaison(liaison, &session);
    effacer_session(&session);
    return 1;
}

// Ce que l'autre poste répond à l'appairage
typedef enum { DECISION_ATTENDUE, DECISION_OUI, DECISION_NON, DECISION_PERDUE } DecisionAutre;  // perdue : liaison coupée
typedef struct {
    Liaison *liaison;
    DecisionAutre decision;
} AttenteDecision;

static void lire_decision(AttenteDecision *attente)
{
    const uint8_t *contenu;
    uint32_t longueur;
    if (!attendre_type(attente->liaison, MESSAGE_APPAIRAGE, &contenu, &longueur) || longueur != 1 || contenu[0] > 1)
        attente->decision = DECISION_PERDUE;
    else
        attente->decision = contenu[0] ? DECISION_OUI : DECISION_NON;
}

// Suit l'autre poste pendant la question posée ici. Renvoie 1 quand la réponse d'ici ne sert plus.
static int autre_a_renonce(void *contexte)
{
    AttenteDecision *attente = contexte;
    const int arrive = message_arrive(attente->liaison, 1);
    if (arrive < 0)
        attente->decision = DECISION_PERDUE;
    else if (arrive && attente->decision == DECISION_ATTENDUE)
        lire_decision(attente);
    return attente->decision == DECISION_NON || attente->decision == DECISION_PERDUE;
}

static int autre_a_repondu(void *contexte)
{
    return autre_a_renonce(contexte) || ((AttenteDecision *)contexte)->decision == DECISION_OUI;
}

// Pose la question par l'icône de la session si le partage la sert, sinon dans la console. Sans personne pour
// répondre, la réponse est non. *par_l_icone dit laquelle des deux a servi. Renvoie une CodeReponse.
static int demander_confirmation(const char *nom, uint32_t code, AttenteDecision *attente, int *par_l_icone)
{
    printf("\nPoste à appairer : %s\nCode de confirmation : %03u %03u\n", nom, code / 1000, code % 1000);
    int par_icone = demander_appairage_a_l_icone(nom, code, autre_a_renonce, attente);
    *par_l_icone = par_icone >= 0;
    if (*par_l_icone)
        return par_icone;
    if (GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_CHAR) {
        printf("Pas de console pour répondre : appairage refusé (--appairer-sans-question pour les essais)\n");
        return 0;
    }
    printf("Le code est-il le même sur l'autre poste ? (O/N) ");
    char reponse[16];
    if (!fgets(reponse, sizeof reponse, stdin))
        return REPONSE_NON;
    return reponse[0] == 'O' || reponse[0] == 'o' ? REPONSE_OUI : REPONSE_NON;
}

static void ne_plus_redemander(const uint8_t identite_autre[TAILLE_CLE], const char *nom)
{
    char date[TAILLE_DATE];
    date_du_jour(date);
    if (ajouter_poste_appaire(&refuses, identite_autre, nom, date) && enregistrer_postes_refuses(&rangement, &refuses))
        printf("Poste refusé, à refuser désormais sans question : %s\n", nom);
    else
        printf("Poste refusé, mais son enregistrement parmi les refusés a échoué : %ls\\postes_refuses.txt\n",
               rangement.dossier);
}

static int est_le_poste_attendu(Liaison *liaison, const char *nom);
// Un poste qui n'est pas l'attendu vient d'être refusé : la recherche continue, sans relance du partage
static int refuse_car_non_attendu;
// L'autre poste vient de refuser celui-ci, qu'il n'attendait pas : la recherche continue, sans tentative vers lui un
// moment, pour ne pas le solliciter sans cesse
static int refuse_par_l_autre, refuse_par_l_attendu;
#define PAUSE_APRES_REFUS_MS 30000
// L'appairage n'a pas été accepté, d'un côté ou de l'autre : ce poste ne tente plus l'autre de lui-même, la question
// reviendrait sans cesse. Il lui reste joignable, et un choix dans la page Ordinateurs relance le partage, donc tout.
static int appairage_non_conclu;
// Autre échec d'un poste que celui-ci a joint : nouvelle tentative au bout d'une pause qui double à chaque fois
#define PAUSE_MIN_ECHEC_MS 2000
#define PAUSE_MAX_ECHEC_MS 60000
// Même pause devant un autre protocole : mis à jour, l'autre poste se relance et vient de lui-même
#define PAUSE_AUTRE_VERSION_MS 60000

// Chacun dit s'il connaît l'autre. Si l'un des deux ne le connaît pas, les deux utilisateurs comparent le code ; la
// liaison continue s'ils confirment tous les deux, et l'autre poste est alors enregistré.
// À la reprise, personne n'est là pour répondre : un poste qui n'est plus connu de part et d'autre met fin à la
// session. Les deux postes en jugent de même, chacun sachant ce que l'autre connaît. Renvoie 1 si la liaison peut
// continuer, 0 si l'échange a échoué, -1 si la session doit prendre fin.
static int reconnaitre_l_autre(Liaison *liaison, const uint8_t identite_autre[TAILLE_CLE], uint32_t code, int reprise)
{
    const PosteAppaire *connu = chercher_poste_appaire(&appaires, identite_autre);
    // Un poste appairé qui n'est pas l'attendu le saura par la reconnaissance : il poursuivra sa recherche, sans
    // s'arrêter. Un poste inconnu n'est reconnu qu'à son nom, plus bas.
    int non_attendu = !reprise && connu && !connu->suspendu && !est_le_poste_attendu(liaison, connu->nom);
    uint8_t message[TAILLE_MAX_RECONNAISSANCE];
    size_t taille = ecrire_reconnaissance(non_attendu ? RECONNU_NON_ATTENDU : connu ? RECONNU_CONNU : RECONNU_INCONNU,
                                          poste.nom, message, sizeof message);
    const uint8_t *contenu;
    uint32_t longueur;
    int connu_de_l_autre;
    char nom[TAILLE_MAX_NOM_POSTE];
    if (!taille || !envoyer_message(liaison, MESSAGE_RECONNAISSANCE, message, (uint32_t)taille) ||
        !attendre_type(liaison, MESSAGE_RECONNAISSANCE, &contenu, &longueur) ||
        !lire_reconnaissance(contenu, longueur, &connu_de_l_autre, nom, sizeof nom))
        return 0;
    // La suite peut attendre la réponse d'un utilisateur
    if (!reprise)
        surveiller_silence(liaison, 0);
    strcpy_s(nom_reconnu, sizeof nom_reconnu, nom);
    if (connu && connu->suspendu) {
        printf("Poste suspendu : %s ; liaison refusée jusqu'à sa reprise (liste des postes de l'icône)\n", nom);
        return reprise ? -1 : 0;
    }
    if (connu_de_l_autre == RECONNU_NON_ATTENDU) {
        printf("Refusé par %s, qui attend un autre poste : la recherche continue\n", nom);
        refuse_par_l_autre = 1;
        // Le poste attendu lui-même refuse : la fenêtre d'attente d'un choix l'apprend aussitôt
        refuse_par_l_attendu = poste.poste_attendu && est_le_poste_attendu(liaison, nom);
        if (refuse_par_l_attendu)
            publier_etat_liaison(LIAISON_REFUSE_PAR_ATTENDU, nom);
        return 0;
    }
    // Ce poste en attend un autre : un poste qui se connecte de lui-même ne prend pas sa place
    if (non_attendu || (!reprise && !est_le_poste_attendu(liaison, nom))) {
        printf("Poste %s refusé : ce poste attend %s\n", nom, poste.poste_attendu);
        refuse_car_non_attendu = 1;
        return 0;
    }
    if (connu && connu_de_l_autre) {
        if (!reprise)
            printf("Poste reconnu : %s, appairé le %s\n", nom, connu->date);
        return 1;
    }
    if (reprise && !poste.appairer_sans_question) {
        printf("Reprise : %s ; fin de la session\n",
               connu ? "l'autre poste ne connaît plus celui-ci" : "l'autre poste n'est plus parmi les postes appairés");
        return -1;
    }
    if (!reprise)
        printf(connu ? "L'autre poste (%s) ne connaît pas encore celui-ci\n" : "Poste inconnu : %s\n", nom);

    // Jusqu'à l'accord des deux
    appairage_non_conclu = 1;
    int accepte, par_l_icone = 0;
    AttenteDecision attente = { liaison, DECISION_ATTENDUE };
    if (poste.appairer_sans_question) {
        if (!reprise)
            printf("Appairage sans question (essais) : accepté pour cette liaison seulement, non enregistré\n");
        accepte = 1;
    } else if (!connu && chercher_poste_appaire(&refuses, identite_autre)) {
        printf("Poste refusé auparavant avec « Bloquer… si je refuse » : refusé sans question\n");
        accepte = 0;
    } else {
        int reponse = demander_confirmation(nom, code, &attente, &par_l_icone);
        if (reponse == REPONSE_NON_DEFINITIF)
            ne_plus_redemander(identite_autre, nom);
        accepte = reponse == REPONSE_OUI;
        if (accepte && attente.decision == DECISION_ATTENDUE)
            printf("En attente de la réponse de l'autre poste...\n");
    }
    // Envoyée même après un refus de l'autre poste : il l'attend pour finir
    uint8_t decision = (uint8_t)accepte;
    if (!envoyer_message(liaison, MESSAGE_APPAIRAGE, &decision, 1))
        attente.decision = DECISION_PERDUE;
    if (attente.decision == DECISION_ATTENDUE && accepte && par_l_icone &&
        !attendre_l_autre_reponse(autre_a_repondu, &attente)) {
        finir_appairage(APPAIRAGE_FINI_ICI);
        return 0;
    }
    // Refusé ici : la fenêtre est déjà fermée, l'icône n'attend plus rien. L'autre poste répond non à son tour.
    const int refuse_ici = !accepte && attente.decision == DECISION_ATTENDUE;
    if (attente.decision == DECISION_ATTENDUE) {
        if (refuse_ici) {
            finir_appairage(APPAIRAGE_FINI_ICI);
            // L'autre poste répond dès qu'il apprend ce refus ; s'il se tait, celui-ci ne l'attend pas
            surveiller_silence(liaison, DELAI_SILENCE_MS);
        }
        lire_decision(&attente);
    }
    finir_appairage(attente.decision == DECISION_PERDUE ? APPAIRAGE_COUPE
                    : attente.decision == DECISION_NON  ? APPAIRAGE_REFUSE_LA_BAS
                    : accepte                           ? APPAIRAGE_CONCLU
                                                        : APPAIRAGE_FINI_ICI);
    if (attente.decision == DECISION_PERDUE && !refuse_ici) {
        printf("Appairage abandonné : l'autre poste a coupé la liaison\n");
        return 0;
    }
    if (!accepte || attente.decision == DECISION_NON) {
        printf("Appairage refusé %s : liaison abandonnée\n", refuse_ici ? "ici" : "sur l'autre poste");
        return 0;
    }
    appairage_non_conclu = 0;
    if (poste.appairer_sans_question)
        return 1;
    char date[TAILLE_DATE];
    date_du_jour(date);
    if (ajouter_poste_appaire(&appaires, identite_autre, nom, date) &&
        enregistrer_postes_appaires(&rangement, &appaires))
        printf("Poste appairé et enregistré : %s\n", nom);
    else
        printf("Poste accepté pour cette liaison, mais son enregistrement a échoué : %ls\\postes_appaires.txt\n",
               rangement.dossier);
    return 1;
}

// Clé d'identité de l'autre poste au début de la session : une reprise doit se faire avec le même
static uint8_t identite_de_l_autre[TAILLE_CLE];

static int securiser_liaison(void)
{
    uint32_t code;
    // Un appareil qui se connecte et se tait ne doit pas retenir ce poste
    surveiller_silence(poste.liaison, DELAI_SILENCE_MS);
    return serrer_la_main(poste.liaison, poste.ecoute, identite_de_l_autre, &code) &&
           reconnaitre_l_autre(poste.liaison, identite_de_l_autre, code, 0) == 1;
}

// --- Reprise après une coupure, par le fil de réception

#define DELAI_FENETRES_COUPURE_MS 30000  // coupure au-delà de laquelle les fenêtres des écrans virtuels reviennent

static int ramener_fenetres(void);

static volatile LONG fin_de_session = 0;  // arrêt demandé ici : la coupure qui suit n'est pas à réparer
static volatile LONG au_revoir_recu = 0;  // l'autre poste s'arrête : sa fermeture n'est pas une coupure
// Lus par la surveillance des écrans virtuels : début de la coupure en cours (GetTickCount64), 0 si la liaison tient ;
// coupure qui dure, fenêtres déjà ramenées
static volatile LONG64 coupure_depuis = 0;
static volatile LONG coupure_longue = 0;

// Ce que l'autre poste faisait ici prend fin : touches relâchées, curseur rendu
static void oublier_l_autre_poste(void)
{
    oublier_glisser();
    oublier_gestes_de_l_autre();
}

// Si la souris de ce poste est sur un écran virtuel (elle sert alors l'autre poste, et l'utilisateur ne la voit
// pas), elle revient au point le plus proche d'un écran réel. Le déplacement passe par l'interception, comme un
// geste de l'utilisateur : le clavier revient avec la souris.
static void rendre_la_main_ici(void)
{
    POINT curseur;
    const Positions *pos = positions();
    if (!GetCursorPos(&curseur) || !point_sur_un_ecran_virtuel(curseur) || pos->nb_reels == 0)
        return;
    Position cible = ramener_dans_zones((Position){ curseur.x, curseur.y }, pos->zones_reelles, pos->nb_reels);
    EvenementSouris deplacement = { .x = cible.x, .y = cible.y, .action = SOURIS_DEPLACEMENT };
    simuler_souris(&deplacement);
    printf("Souris ramenée sur les écrans de ce poste, en (%d,%d)\n", cible.x, cible.y);
}

// Nom ou adresse par lesquels ce poste a joint l'autre (vide s'il s'est connecté à ce poste), et adresse IP de
// l'autre à la dernière liaison : la reprise les tente d'abord
static char adresse_jointe[TAILLE_MAX_ADRESSE], derniere_ip[TAILLE_MAX_ADRESSE_IP];

static int peut_joindre(void)
{
    return poste.adresse || poste.nb_candidats > 0;
}

// --- Chemin de la liaison. Sur un poste relié au réseau local par plusieurs interfaces (câble et Wi-Fi), la liaison
// passe par celle que Windows préfère pour joindre l'autre poste. Quand ce n'est pas le cas (liaison établie par le
// Wi-Fi, câble branché ensuite), ce poste coupe la liaison et la rétablit lui-même, sans écouter : sa connexion
// passe alors par le chemin préféré.

#define MESSAGE_VERIFIER_CHEMIN (WM_APP + 14)
#define MESSAGE_SUIVRE_PLACE (WM_APP + 21)  // place ou écrans reçus de l'autre poste
#define MINUTEUR_CHEMIN 5
// Les changements du réseau arrivent en rafale, et une adresse neuve ne sert qu'une fois vérifiée par Windows
#define DELAI_VERIFICATION_CHEMIN_MS 2000
// Après une bascule, ce poste n'écoute pas pendant ce délai : c'est lui qui rejoint l'autre
#define DELAI_BASCULE_MS 10000

static HANDLE avis_routes, avis_adresses;
// Fil principal seul : adresse préférée pour laquelle une bascule a été faite. Une bascule qui n'a pas abouti au
// chemin préféré n'est pas recommencée avant que l'adresse préférée change.
static char bascule_faite_vers[TAILLE_MAX_ADRESSE_IP];
// Écrites par le fil principal avant la coupure, lues ensuite par le fil de réception
static volatile LONG bascule_demandee;
static volatile LONG64 ecoute_suspendue_jusqu_a;
static char adresse_bascule[TAILLE_MAX_ADRESSE_IP];

// Appelées par des fils de Windows : la vérification se fait dans le fil principal
static void CALLBACK signaler_route_changee(PVOID contexte, PMIB_IPFORWARD_ROW2 ligne, MIB_NOTIFICATION_TYPE type)
{
    (void)contexte, (void)ligne, (void)type;
    PostMessageW(poste.pilotage, MESSAGE_VERIFIER_CHEMIN, 0, 0);
}

static void CALLBACK signaler_adresse_changee(PVOID contexte, PMIB_UNICASTIPADDRESS_ROW ligne,
                                              MIB_NOTIFICATION_TYPE type)
{
    (void)contexte, (void)ligne, (void)type;
    PostMessageW(poste.pilotage, MESSAGE_VERIFIER_CHEMIN, 0, 0);
}

static void suivre_le_reseau(void)
{
    NotifyRouteChange2(AF_INET, signaler_route_changee, NULL, FALSE, &avis_routes);
    NotifyUnicastIpAddressChange(AF_INET, signaler_adresse_changee, NULL, FALSE, &avis_adresses);
    // Une liaison établie par un chemin que Windows ne préfère pas bascule aussi, dès son établissement
    PostMessageW(poste.pilotage, MESSAGE_VERIFIER_CHEMIN, 0, 0);
}

static void cesser_de_suivre_le_reseau(void)
{
    if (avis_routes)
        CancelMibChangeNotify2(avis_routes);
    if (avis_adresses)
        CancelMibChangeNotify2(avis_adresses);
    avis_routes = avis_adresses = NULL;
}

static void verifier_chemin(void)
{
    if (!poste.liaison || poste.meme_machine || InterlockedCompareExchange64(&coupure_depuis, 0, 0) ||
        InterlockedCompareExchange(&bascule_demandee, 0, 0))
        return;
    char locale[TAILLE_MAX_ADRESSE_IP], distante[TAILLE_MAX_ADRESSE_IP], preferee[TAILLE_MAX_ADRESSE_IP];
    if (!adresse_locale(poste.liaison, locale, sizeof locale) ||
        !adresse_de_l_autre(poste.liaison, distante, sizeof distante) ||
        !adresse_preferee_vers(distante, preferee, sizeof preferee))
        return;
    if (strcmp(locale, preferee) == 0) {
        bascule_faite_vers[0] = 0;
        return;
    }
    if (strcmp(preferee, bascule_faite_vers) == 0)
        return;
    // Seul un poste qui sait joindre l'autre peut rétablir la liaison lui-même
    if (!peut_joindre() && !poste.alterner)
        return;
    printf("Chemin vers l'autre poste : la liaison passe par %s, Windows préfère maintenant %s ; liaison coupée pour "
           "passer par là\n", locale, preferee);
    strcpy_s(bascule_faite_vers, sizeof bascule_faite_vers, preferee);
    strcpy_s(adresse_bascule, sizeof adresse_bascule, preferee);
    InterlockedExchange64(&ecoute_suspendue_jusqu_a, (LONG64)(GetTickCount64() + DELAI_BASCULE_MS));
    InterlockedExchange(&bascule_demandee, 1);
    couper_liaison(poste.liaison);
}

// --- Postes annoncés sur le réseau local (decouverte.h)

static PosteAnnonce annonces[MAX_POSTES_ANNONCES];
static int nb_annonces;

// Ce qui est tenté à la fois, avec le port de chacun (0 : celui de ce poste)
#define MAX_TENTES (MAX_POSTES_ANNONCES + 2 * MAX_TENTATIVES)
typedef struct {
    const char *adresses[MAX_TENTES];
    uint16_t ports[MAX_TENTES];
    int nombre;
} Tentes;

static void ajouter_tente(Tentes *tentes, const char *adresse, uint16_t port)
{
    if (tentes->nombre == MAX_TENTES)
        return;
    tentes->adresses[tentes->nombre] = adresse;
    tentes->ports[tentes->nombre++] = port;
}

// Port d'un nom ou d'une adresse du poste nom (NULL s'il n'est pas su) : celui de son annonce, sinon connu, retenu plus tôt
static uint16_t port_du_poste(const char *adresse, const char *nom, uint16_t connu)
{
    for (int k = 0; k < nb_annonces; k++)
        if ((nom && _stricmp(annonces[k].nom, nom) == 0) || _stricmp(annonces[k].nom, adresse) == 0 ||
            strcmp(annonces[k].adresse, adresse) == 0)
            return annonces[k].port;
    return connu;
}

// Appelée aussi par le fil de la découverte, pour le journal : un appairage fait au même moment peut lui échapper
static int poste_appaire_actif(const char *nom)
{
    for (int k = 0; k < appaires.nombre; k++)
        if (_stricmp(appaires.postes[k].nom, nom) == 0)
            return !appaires.postes[k].suspendu;
    return 0;
}

// Ajoute les adresses des postes annoncés : celles du poste nom seulement s'il est donné, quel que soit son
// état, sinon celles des postes appairés, non suspendus et libres, le poste prefere d'abord (peut être NULL).
static void ajouter_annonces(Tentes *tentes, const char *nom, const char *prefere)
{
    nb_annonces = poste.decouverte ? postes_annonces(annonces, MAX_POSTES_ANNONCES) : 0;
    for (int passe = 0; passe < 2; passe++)
        for (int k = 0; k < nb_annonces; k++) {
            const char *annonce = annonces[k].nom;
            if (nom) {
                if (passe == 0 && _stricmp(annonce, nom) == 0)
                    ajouter_tente(tentes, annonces[k].adresse, annonces[k].port);
            } else if (annonces[k].etat == PRESENCE_LIBRE && poste_appaire_actif(annonce) &&
                       (passe == 0) == (prefere && _stricmp(annonce, prefere) == 0)) {
                ajouter_tente(tentes, annonces[k].adresse, annonces[k].port);
            }
        }
}

// Le poste attendu, désigné par son nom ou une adresse, est-il celui-ci ? Sans poste attendu, tout poste convient.
static int est_le_poste_attendu(Liaison *liaison, const char *nom)
{
    if (!poste.poste_attendu || !poste.poste_attendu[0] || _stricmp(nom, poste.poste_attendu) == 0)
        return 1;
    char ip[TAILLE_MAX_ADRESSE_IP];
    return adresse_de_l_autre(liaison, ip, sizeof ip) && _stricmp(ip, poste.poste_attendu) == 0;
}

// Avis du poste attendu absent ou occupé, une fois par recherche, après DELAI_AVIS_ATTENDU_MS
#define DELAI_AVIS_ATTENDU_MS 15000

// Publie, s'il y a lieu, l'état « attendu absent » (d'autres postes appairés présents) ou « attendu occupé ».
// Renvoie 1 si un avis est publié.
static int aviser_si_attendu_absent(void)
{
    if (!poste.decouverte || !poste.poste_attendu || !poste.poste_attendu[0])
        return 0;
    const int n = nb_annonces = postes_annonces(annonces, MAX_POSTES_ANNONCES);
    char autres[TAILLE_DETAIL_ETAT] = "";
    for (int k = 0; k < n; k++) {
        const PosteAnnonce *a = &annonces[k];
        if (_stricmp(a->nom, poste.poste_attendu) == 0) {
            if (a->etat == PRESENCE_LIE && _stricmp(a->lie_a, poste.nom) != 0) {
                printf("Poste attendu %s lié à %s : avis à l'icône\n", a->nom, a->lie_a);
                publier_etat_detaille(LIAISON_ATTENDU_OCCUPE, poste.poste_attendu, a->lie_a);
                return 1;
            }
            // Présent : il répondra
            return 0;
        }
        if (poste_appaire_actif(a->nom) && !strstr(autres, a->nom)) {
            size_t longueur = strlen(autres);
            snprintf(autres + longueur, sizeof autres - longueur, "%s%s", longueur ? ", " : "", a->nom);
        }
    }
    if (!autres[0])
        return 0;
    printf("Poste attendu %s absent, présents : %s ; avis à l'icône\n", poste.poste_attendu, autres);
    publier_etat_detaille(LIAISON_ATTENDU_ABSENT, poste.poste_attendu, autres);
    return 1;
}

// Le poste cherché n'a pas conclu l'appairage : il n'est plus tenté, son nom n'est plus montré comme cherché
static int cherche_ecarte;

// La recherche reprend. Un poste d'une autre version reste signalé jusqu'à une liaison : elle ne se fera pas sans mise
// à jour.
static void publier_recherche(void)
{
    if (protocole_autre_version)
        publier_versions_differentes(nom_autre_version, protocole_autre_version);
    else
        publier_etat_liaison(LIAISON_RECHERCHE, poste.adresse && !cherche_ecarte ? poste.adresse : "");
}

static Liaison *tenter(const Tentes *tentes, DWORD delai_ms, const char **jointe)
{
    if (poste.decouverte)
        interroger_aussi(tentes->adresses, tentes->nombre);
    int rang = 0;
    Liaison *liaison = tenter_liaisons(tentes->adresses, tentes->ports, tentes->nombre, poste.port, delai_ms, &rang);
    *jointe = liaison ? tentes->adresses[rang] : NULL;
    return liaison;
}

// Tente l'autre poste par tous ses noms et adresses à la fois, au lancement : d'abord les postes appairés qui
// s'annoncent (le dernier joint en tête), ou le seul poste choisi, puis les candidats. *jointe reçoit celui qui a
// répondu.
static Liaison *tenter_les_candidats(DWORD delai_ms, const char **jointe)
{
    static Tentes tentes;
    tentes.nombre = 0;
    const char *const *candidats = poste.nb_candidats ? poste.candidats : &poste.adresse;
    int nb_candidats = poste.nb_candidats ? poste.nb_candidats : 1;
    // Le premier candidat est le nom du dernier poste joint, s'il y en a un
    ajouter_annonces(&tentes, poste.poste_attendu, candidats[0]);
    for (int k = 0; k < nb_candidats; k++) {
        const uint16_t port =
            port_du_poste(candidats[k], poste.poste_attendu, poste.ports_candidats ? poste.ports_candidats[k] : 0);
        ajouter_tente(&tentes, candidats[k], port);
        // Port inconnu : celui de ce poste, réglé peut-être aussi là-bas, ou le port habituel
        if (!port && poste.ports_candidats && poste.port != PORT_PARTAGE)
            ajouter_tente(&tentes, candidats[k], PORT_PARTAGE);
    }
    return tenter(&tentes, delai_ms, jointe);
}

// La première tentative d'une reprise montre dans le journal ce qui est tenté
static int reprise_montree;

// À la reprise, seul le même poste convient : sa dernière adresse, son nom (son adresse a pu changer, du filaire au
// Wi-Fi), ce par quoi il avait été joint, et toutes ses adresses connues. Les autres candidats répondraient pour rien.
static Liaison *tenter_le_meme_poste(DWORD delai_ms, const char **jointe)
{
    static char connues[MAX_ADRESSES_REPRISE][TAILLE_MAX_ADRESSE];
    static Tentes tentes;
    const char *nom = poste.nom_de_l_autre[0] ? poste.nom_de_l_autre : NULL;
    tentes.nombre = nb_annonces = 0;
    // Une annonce du poste perdu donne son adresse et son port du moment : elle passe en premier
    if (nom)
        ajouter_annonces(&tentes, nom, NULL);
    const uint16_t port = nom ? port_du_poste(nom, nom, port_de_l_autre) : port_de_l_autre;
    if (derniere_ip[0])
        ajouter_tente(&tentes, derniere_ip, port);
    if (nom)
        ajouter_tente(&tentes, nom, port);
    if (adresse_jointe[0])
        ajouter_tente(&tentes, adresse_jointe, port);
    int nb_connues = poste.adresses_connues && poste.nom_de_l_autre[0]
                         ? poste.adresses_connues(poste.nom_de_l_autre, connues, MAX_ADRESSES_REPRISE)
                         : 0;
    // Les doublons ne coûtent rien : tenter_liaisons ne tente qu'une fois chaque adresse
    for (int k = 0; k < nb_connues; k++)
        ajouter_tente(&tentes, connues[k], port);
    if (tentes.nombre == 0)
        return tenter_les_candidats(delai_ms, jointe);
    if (!reprise_montree) {
        reprise_montree = 1;
        printf("Reprise : tentatives vers");
        for (int k = 0; k < tentes.nombre; k++)
            printf(" %s", tentes.adresses[k]);
        printf(", port %u\n", (unsigned)(port ? port : poste.port));
    }
    return tenter(&tentes, delai_ms, jointe);
}

// La liaison est établie ou rétablie, et l'autre poste reconnu. jointe : NULL si l'autre s'est connecté à ce poste.
static void noter_liaison_etablie(const char *jointe)
{
    char ip[TAILLE_MAX_ADRESSE_IP] = "";
    adresse_de_l_autre(poste.liaison, ip, sizeof ip);
    char tentee[TAILLE_MAX_ADRESSE] = "";
    if (jointe)
        strcpy_s(tentee, sizeof tentee, jointe);
    if (poste.liaison_etablie)
        poste.liaison_etablie(poste.nom_de_l_autre, ip[0] ? ip : NULL, port_de_l_autre, jointe ? tentee : NULL);
    strcpy_s(derniere_ip, sizeof derniere_ip, ip);
    strcpy_s(adresse_jointe, sizeof adresse_jointe, tentee);
    // Pendant une coupure aussi, ce poste reste dit lié : seul ce poste-là peut le rejoindre
    if (poste.decouverte)
        decrire_presence(PRESENCE_LIE, poste.nom_de_l_autre);
    // L'autre poste est reconnu : l'icône et la fenêtre des postes le voient sous son nom, et non plus sous l'adresse
    // cherchée, avant même la création des écrans virtuels
    publier_etat_liaison(LIAISON_CONNEXION, poste.nom_de_l_autre);
}

// Ce par quoi la dernière tentative de reprise réussie a joint l'autre poste, NULL s'il s'est connecté à ce poste
static const char *jointe_a_la_reprise;
static char texte_jointe_a_la_reprise[TAILLE_MAX_ADRESSE];

// Une tentative : connexion, de la même façon qu'au lancement mais sans attente sans fin, puis poignée de main,
// reconnaissance et présentations sous surveillance du silence. Renvoie la nouvelle liaison prête, NULL si la
// tentative a échoué. *fatal reçoit 1 si la session ne peut pas continuer.
static Liaison *tenter_reprise(int *fatal)
{
    *fatal = 0;
    // Le poste perdu est tenté s'il y a de quoi le joindre, même si c'est lui qui s'était connecté à celui-ci, quand
    // ce poste alterne tentatives et écoute : un poste qui ne fait qu'écouter doit continuer d'écouter
    // Après une bascule, ce poste ne fait que joindre l'autre : la liaison passe par le chemin préféré
    int suspendue = GetTickCount64() < (ULONGLONG)InterlockedCompareExchange64(&ecoute_suspendue_jusqu_a, 0, 0);
    int joindre = suspendue || peut_joindre() || (poste.alterner && (derniere_ip[0] || poste.nom_de_l_autre[0]));
    int ecoute = !joindre;
    Liaison *liaison = NULL;
    char adresse[64] = "";
    const char *jointe = NULL;
    if (joindre)
        liaison = tenter_le_meme_poste(1000, &jointe);
    // jointe désigne un tampon que la tentative suivante peut changer : il est copié
    texte_jointe_a_la_reprise[0] = 0;
    if (jointe)
        strcpy_s(texte_jointe_a_la_reprise, sizeof texte_jointe_a_la_reprise, jointe);
    jointe_a_la_reprise = liaison ? texte_jointe_a_la_reprise : NULL;
    if (!liaison && !suspendue && (ecoute || poste.alterner)) {
        liaison = guetter_liaison(poste.port, 1000 + (DWORD)(rand() % 1000), NULL, adresse, sizeof adresse);
        ecoute = liaison != NULL;
    } else if (!liaison) {
        // L'autre poste n'écoute que par moments : tentatives rapprochées pendant la bascule
        Sleep(suspendue ? 200 : 1000);
    }
    if (!liaison)
        return NULL;
    surveiller_silence(liaison, DELAI_SILENCE_MS);
    uint8_t identite_autre[TAILLE_CLE];
    uint32_t code;
    int etat = 0;
    if (serrer_la_main(liaison, ecoute, identite_autre, &code)) {
        if (memcmp(identite_autre, identite_de_l_autre, TAILLE_CLE) != 0)
            printf("Reprise : un autre poste a répondu ; liaison refusée\n");
        else if ((etat = reconnaitre_l_autre(liaison, identite_autre, code, 1)) == 1)
            etat = verifier_presentations(liaison);
    }
    if (etat == 1)
        return liaison;
    *fatal = etat < 0;
    fermer_liaison(liaison);
    return NULL;
}

// Appelée par le fil de réception quand la liaison tombe. Renvoie 1 quand elle est rétablie, 0 si la session prend
// fin : arrêt demandé ici, départ de l'autre poste, message falsifié, ou reprise impossible.
// --- Ce poste peut-il afficher les miroirs ? Ni sur le bureau sécurisé (code, Ctrl+Alt+Suppr, ouverture de
// session), où ils n'existent pas, ni derrière l'écran de verrouillage, qui les couvre.

static int affichage_annonce = -1;

static int affichage_possible_ici(void)
{
    HDESK bureau = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!bureau)
        return 0;
    WCHAR nom[64] = L"";
    GetUserObjectInformationW(bureau, UOI_NAME, nom, sizeof nom, NULL);
    CloseDesktop(bureau);
    if (_wcsicmp(nom, L"Default"))
        return 0;
    WTSINFOEXW *info = NULL;
    DWORD taille = 0;
    int verrouillee = 0;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx,
                                    (LPWSTR *)&info, &taille)) {
        verrouillee = info->Level == 1 && info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
        WTSFreeMemory(info);
    }
    return !verrouillee;
}

// Envoyé quand l'état change, ou toujours avec forcer (liaison établie ou rétablie)
static void annoncer_affichage(int forcer)
{
    // Sur une seule machine, les miroirs sont sur le bureau des deux rôles
    if (poste.meme_machine)
        return;
    int possible = affichage_possible_ici();
    if (!forcer && possible == affichage_annonce)
        return;
    // Au premier relevé, seul un affichage impossible mérite d'être écrit
    if (possible != affichage_annonce && (affichage_annonce >= 0 || !possible))
        printf(possible ? "Ce poste peut de nouveau afficher les fenêtres de l'autre\n"
                        : "Ce poste ne peut plus afficher les fenêtres de l'autre (session verrouillée ou bureau "
                          "sécurisé)\n");
    affichage_annonce = possible;
    uint8_t octet = (uint8_t)possible;
    envoyer_message(poste.liaison, MESSAGE_AFFICHAGE_POSSIBLE, &octet, 1);
}

static int reprendre_apres_coupure(void)
{
    if (InterlockedCompareExchange(&fin_de_session, 0, 0) || InterlockedCompareExchange(&au_revoir_recu, 0, 0) ||
        liaison_falsifiee(poste.liaison))
        return 0;
    LONG64 silence = silence_constate(poste.liaison);
    int bascule = InterlockedCompareExchange(&bascule_demandee, 0, 0);
    if (silence)
        printf("Liaison coupée : aucun message de l'autre poste depuis %lld ms\n", silence);
    else if (bascule)
        printf("Liaison coupée par ce poste, pour passer par %s\n", adresse_bascule);
    else {
        int erreur;
        LONG64 depuis;
        CauseCoupure cause = cause_coupure(poste.liaison, &erreur, &depuis);
        SYSTEMTIME h;
        GetLocalTime(&h);
        printf("Liaison coupée par le réseau à %02u:%02u:%02u.%03u : %s", h.wHour, h.wMinute, h.wSecond,
               h.wMilliseconds, nom_cause_coupure(cause));
        if (erreur)
            printf(", erreur %d", erreur);
        if (cause != COUPURE_INCONNUE)
            printf(", il y a %lld ms", depuis);
        printf("\n");
    }
    ULONGLONG debut = GetTickCount64();
    InterlockedExchange64(&coupure_depuis, (LONG64)debut);
    oublier_l_autre_poste();
    rendre_la_main_ici();
    signaler_coupure_liaison(1);
    suspendre_presse_papiers((uint64_t)silence);
    // Libère le port d'écoute ; les envois des autres fils échouent sans attendre jusqu'à la reprise
    fermer_prise(poste.liaison);
    suspendre_mise_a_jour_en_session();
    printf("Nouvelles tentatives de liaison avec l'autre poste...\n");
    reprise_montree = 0;
    if (poste.decouverte)
        annoncer_ce_poste(1);
    publier_etat_liaison(LIAISON_COUPEE, NULL);
    int ramenees = 0;
    while (!InterlockedCompareExchange(&fin_de_session, 0, 0)) {
        // Les fenêtres de ce poste posées sur ses écrans virtuels ne restent pas invisibles : au-delà du délai, elles
        // reviennent sur l'écran principal, et les miroirs de celles de l'autre sont retirés. Les écrans virtuels sont
        // ensuite retirés par la surveillance, et recréés à la reprise.
        if (!ramenees && GetTickCount64() - debut >= DELAI_FENETRES_COUPURE_MS) {
            ramenees = 1;
            if (InterlockedCompareExchange(&poste.virtuels_prets, 0, 0)) {
                int n = ramener_fenetres();
                printf("Liaison toujours coupée après %d s : %d fenêtre(s) ramenée(s) sur l'écran principal\n",
                       DELAI_FENETRES_COUPURE_MS / 1000, n);
            }
            retirer_miroirs_coupure();
            // Un accord donné avant une longue absence couperait à son retour un partage à peine repris
            retirer_la_proposition();
            // Les programmes d'ici retrouvent aussi les fichiers tenus pour l'autre poste
            rendre_originaux();
            InterlockedExchange(&coupure_longue, 1);
        }
        // Dans le trou noir des essais, le réseau reste coupé jusqu'au bout
        if (reste_du_trou_noir(poste.liaison)) {
            Sleep(100);
            continue;
        }
        int fatal;
        Liaison *nouvelle = tenter_reprise(&fatal);
        if (fatal)
            return 0;
        if (nouvelle) {
            annoncer_ce_poste(0);
            reprendre_liaison(poste.liaison, nouvelle);
            reprendre_mise_a_jour_en_session();
            printf("Liaison rétablie après %llu ms\n", GetTickCount64() - debut);
            noter_liaison_etablie(jointe_a_la_reprise);
            publier_etat_liaison(LIAISON_CONNECTEE, NULL);
            signaler_coupure_liaison(0);
            InterlockedExchange(&coupure_longue, 0);
            InterlockedExchange64(&coupure_depuis, 0);
            remettre_a_niveau();
            reprendre_presse_papiers();
            annoncer_affichage(1);
            renvoyer_zones_miroirs();
            redire_passage_a_l_autre();
            if (bascule) {
                char locale[TAILLE_MAX_ADRESSE_IP] = "?";
                adresse_locale(poste.liaison, locale, sizeof locale);
                if (strcmp(locale, adresse_bascule) == 0)
                    printf("Bascule : la liaison passe par %s\n", locale);
                else
                    printf("Bascule : la liaison passe encore par %s, et non par %s ; pas d'autre bascule avant un "
                           "changement du réseau\n", locale, adresse_bascule);
                InterlockedExchange64(&ecoute_suspendue_jusqu_a, 0);
                InterlockedExchange(&bascule_demandee, 0);
            }
            PostMessageW(poste.pilotage, MESSAGE_VERIFIER_CHEMIN, 0, 0);
            return 1;
        }
    }
    return 0;
}

// --- Place ou écrans changés sur l'autre poste

// Déposés ensemble par le fil de réception, pris ensemble par le fil principal, sous verrou :
// un placement libre ne vaut qu'avec les écrans qui l'accompagnent. Les plus récents remplacent les précédents.
static ReglagePlacement *place_recue;
static DescriptionPoste *ecrans_recus;
static SRWLOCK verrou_recus = SRWLOCK_INIT;

// place, contenu : NULL pour ce qui ne change pas. Renvoie 0 si la description des écrans est illisible : rien n'est
// alors déposé.
static int deposer_changements(const ReglagePlacement *place, const uint8_t *contenu, uint32_t longueur)
{
    DescriptionPoste *ecrans = NULL;
    if (contenu) {
        ecrans = malloc(sizeof *ecrans);
        if (!ecrans || !deserialiser_description_poste(contenu, longueur, ecrans)) {
            free(ecrans);
            return 0;
        }
    }
    ReglagePlacement *copie = place ? malloc(sizeof *copie) : NULL;
    if (copie)
        *copie = *place;
    AcquireSRWLockExclusive(&verrou_recus);
    if (copie) {
        free(place_recue);
        place_recue = copie;
    }
    if (ecrans) {
        free(ecrans_recus);
        ecrans_recus = ecrans;
    }
    ReleaseSRWLockExclusive(&verrou_recus);
    PostMessageW(poste.pilotage, MESSAGE_SUIVRE_PLACE, 0, 0);
    return 1;
}

static void prendre_changements(ReglagePlacement **place, DescriptionPoste **ecrans)
{
    AcquireSRWLockExclusive(&verrou_recus);
    *place = place_recue;
    *ecrans = ecrans_recus;
    place_recue = NULL;
    ecrans_recus = NULL;
    ReleaseSRWLockExclusive(&verrou_recus);
}

// --- Positions

static const Positions aucune_position = { 0 };
static const Positions *volatile positions_en_vigueur = &aucune_position;

const Positions *positions(void)
{
    return (const Positions *)ReadPointerAcquire((PVOID volatile *)&positions_en_vigueur);
}

// Le bloc précédent n'est pas libéré : un autre fil le lit peut-être encore. Il tient en un ou deux kilooctets, et la
// disposition change rarement.
static void publier_positions(const Positions *nouvelles)
{
    Positions *bloc = malloc(sizeof *bloc);
    if (!bloc) {
        printf("Mémoire insuffisante : positions des écrans inchangées\n");
        return;
    }
    *bloc = *nouvelles;
    InterlockedExchangePointer((PVOID volatile *)&positions_en_vigueur, bloc);
}

// D'après poste.local et poste.distant, sans écran virtuel
static void calculer_positions(Positions *p)
{
    memset(p, 0, sizeof *p);
    placer_poste_regle(&poste.local, &poste.distant, &poste.place_de_l_autre, &p->distant_place);
    p->decalage_x = p->distant_place.ecrans[0].x - poste.distant.ecrans[0].x;
    p->decalage_y = p->distant_place.ecrans[0].y - poste.distant.ecrans[0].y;
    p->nb_reels = (int)poste.local.nb_ecrans;
    p->zone_principale = zone_d_ecran(&poste.local.ecrans[0]);
    for (int i = 0; i < p->nb_reels; i++) {
        p->zones_reelles[i] = zone_d_ecran(&poste.local.ecrans[i]);
        if (poste.local.ecrans[i].principal)
            p->zone_principale = p->zones_reelles[i];
    }
}

static void annoncer_place(void)
{
    const ReglagePlacement *place = &poste.place_de_l_autre;
    if (place->cote == COTE_LIBRE) {
        printf("L'autre poste est placé librement : ses écrans décalés de (%d,%d)\n", (int)place->decalage_x,
               (int)place->decalage_y);
        return;
    }
    printf("L'autre poste est %s de celui-ci, %s", nom_cote(place->cote), nom_alignement(place));
    if (place->ecart)
        printf(", écart de %d pixels", (int)place->ecart);
    printf("\n");
}

int ouvrir_poste(void)
{
    fil_principal = GetCurrentThreadId();
    if (!poste.port)
        poste.port = PORT_PARTAGE;
    SetConsoleCtrlHandler(gestion_console, TRUE);
    HANDLE evenement = poste.nom_evenement_arret
                           ? OpenEventW(SYNCHRONIZE, FALSE, poste.nom_evenement_arret)
                           : CreateEventW(NULL, TRUE, FALSE, NOM_EVENEMENT_ARRET);
    if (poste.nom_evenement_arret && !evenement)
        printf("Événement d'arrêt introuvable (erreur %lu) : %ls\n", GetLastError(), poste.nom_evenement_arret);
    if (evenement) {
        // L'événement peut exister déjà, resté signalé : un arrêt demandé avant ce lancement visait une autre instance.
        // Celui d'un lanceur est remis à zéro par lui seul : signalé, il demande l'arrêt de ce lancement-ci.
        if (!poste.nom_evenement_arret)
            ResetEvent(evenement);
        evenement_arret = evenement;
        CloseHandle(CreateThread(NULL, 0, attendre_demande_arret, evenement, 0, NULL));
    }
    if (poste.mode_essai_possible) {
        evenement_mode_essai = OpenEventW(SYNCHRONIZE, FALSE, NOM_EVENEMENT_MODE_ESSAI);
        if (evenement_mode_essai)
            CloseHandle(CreateThread(NULL, 0, attendre_mode_essai, evenement_mode_essai, 0, NULL));
        else
            printf("Événement du mode essai introuvable (erreur %lu)\n", GetLastError());
        evenement_suspension = OpenEventW(SYNCHRONIZE, FALSE, NOM_EVENEMENT_SUSPENSION);
    }
    QueryPerformanceFrequency(&frequence_compteur);
    debut_journal = GetTickCount64();
    if (!demarrer_reseau()) {
        printf("Démarrage du réseau impossible\n");
        return 0;
    }

    DWORD taille_nom = sizeof poste.nom;
    if (!GetComputerNameA(poste.nom, &taille_nom))
        strcpy_s(poste.nom, sizeof poste.nom, "?");
    printf("Ce poste : %s\n", poste.nom);
    suivre_les_mises_a_jour(poste.dossier_mises_a_jour);
    suivre_choix_liste(envoyer_choix_liste);
    if (poste.publier_etat && demarrer_publication_etat(poste.tube_d_essai)) {
        publier_etat_liaison(LIAISON_RECHERCHE, poste.adresse ? poste.adresse : "");
        demarrer_diagnostic(remplir_diagnostic);
    }
    if (!preparer_identite())
        return 0;

    tirer_session();
    poste.ecoute = !peut_joindre();
    const char *jointe = NULL;
    int securisee = 0;  // poignée de main, reconnaissance et présentations faites dans la recherche
    IssuePresentations presentes = PRESENTATIONS_ECHEC;
    // En écoute seule, même sans aucun poste à tenter, la recherche tourne : annonces, réponses, refus et avis
    if ((peut_joindre() || poste.ecoute_seule) && poste.alterner) {
        // Tentatives vers tous les candidats à la fois, puis écoute d'une durée tirée au hasard : deux postes lancés
        // ensemble finissent par se trouver
        if (poste.nb_candidats > 1) {
            printf("Recherche de l'autre poste sur le port %d, par %d noms et adresses :", poste.port,
                   poste.nb_candidats);
            for (int k = 0; k < poste.nb_candidats; k++)
                printf(" %s", poste.candidats[k]);
            printf("\n");
        } else if (poste.nb_candidats || poste.adresse) {
            printf("Recherche de l'autre poste (%s) sur le port %d...\n",
                   poste.nb_candidats ? poste.candidats[0] : poste.adresse, poste.port);
        } else {
            printf("Écoute de l'autre poste sur le port %d, sans tentative\n", poste.port);
        }
        srand(GetTickCount() ^ GetCurrentProcessId());
        if (poste.decouverte) {
            if (demarrer_decouverte(poste.nom, poste.port, poste_appaire_actif))
                printf("Découverte : annonces sur le port UDP %d, ce poste au port TCP %d\n", PORT_ANNONCES, poste.port);
            else
                printf("Découverte impossible (port UDP %d pris, erreur %d) : tentatives directes seulement\n",
                       PORT_ANNONCES, WSAGetLastError());
            annoncer_ce_poste(1);
        }
        char adresse[64] = "";
        ULONGLONG debut_recherche = GetTickCount64(), reprise_des_tentatives = 0;
        ULONGLONG pause_echec = PAUSE_MIN_ECHEC_MS;
        int avis_donne = 0;
        while (!InterlockedCompareExchange(&arret_externe, 0, 0)) {
            // Vu à chaque tour passé le délai, jusqu'à un avis : un autre poste peut n'apparaître que plus tard
            if (!avis_donne && GetTickCount64() - debut_recherche >= DELAI_AVIS_ATTENDU_MS)
                avis_donne = aviser_si_attendu_absent();
            adresse[0] = 0;
            // Après un refus de l'autre poste, ce poste ne fait qu'écouter un moment : il reste visible et joignable.
            // En écoute seule (choix fait dans la fenêtre), il ne tente plus rien.
            if (accord_tout_neuf())
                reprise_des_tentatives = 0;
            int tenter = !poste.ecoute_seule && GetTickCount64() >= reprise_des_tentatives;
            poste.liaison = tenter ? tenter_les_candidats(1000, &jointe) : NULL;
            poste.ecoute = 0;
            if (!poste.liaison) {
                poste.liaison = guetter_liaison(poste.port, 1000 + (DWORD)(rand() % 2000), &arret_externe, adresse,
                                                sizeof adresse);
                poste.ecoute = poste.liaison != NULL;
            }
            if (!poste.liaison)
                continue;
            // Arrêt demandé pendant la tentative : une liaison faite maintenant serait coupée aussitôt
            if (InterlockedCompareExchange(&arret_externe, 0, 0)) {
                fermer_liaison(poste.liaison);
                poste.liaison = NULL;
                break;
            }
            printf("Liaison établie avec %s, %s\n", poste.ecoute ? adresse : jointe,
                   poste.ecoute ? "qui s'est connecté" : "connexion de ce poste");
            poste.meme_machine = (jointe && !poste.ecoute &&
                                  (strcmp(jointe, "127.0.0.1") == 0 || strcmp(jointe, "localhost") == 0)) ||
                                 strcmp(adresse, "127.0.0.1") == 0;
            // La poignée de main dit qui est l'autre : un poste qui n'est pas l'attendu est refusé, et la recherche
            // continue
            if (!protocole_autre_version)
                publier_etat_liaison(LIAISON_CONNEXION, NULL);
            refuse_car_non_attendu = refuse_par_l_autre = refuse_par_l_attendu = appairage_non_conclu = 0;
            char ip[TAILLE_MAX_ADRESSE_IP];
            if (!adresse_de_l_autre(poste.liaison, ip, sizeof ip))
                ip[0] = 0;
            if (securiser_liaison()) {
                // Un poste qui poursuit une session antérieure va se relancer, un poste d'une autre version sera mis à
                // jour : la recherche continue jusqu'au partage neuf
                presentes = presenter_ce_poste();
                if (presentes == PRESENTATIONS_FAITES)
                    break;
                fermer_liaison(poste.liaison);
                poste.liaison = NULL;
                if (presentes == PRESENTATIONS_AUTRE_VERSION && !mise_a_jour_a_reprendre) {
                    reprise_des_tentatives = GetTickCount64() + PAUSE_AUTRE_VERSION_MS;
                    printf("Écoute seule pendant %d s\n", PAUSE_AUTRE_VERSION_MS / 1000);
                } else if (presentes == PRESENTATIONS_ECHEC) {
                    reprise_des_tentatives = GetTickCount64() + pause_echec;
                    printf("Présentations inachevées : écoute seule pendant %llu s\n", pause_echec / 1000);
                    pause_echec = min(2 * pause_echec, PAUSE_MAX_ECHEC_MS);
                }
                publier_recherche();
                continue;
            }
            fermer_liaison(poste.liaison);
            poste.liaison = NULL;
            if (appairage_non_conclu) {
                ne_plus_tenter(ip);
                if (!poste.ecoute || (poste.adresse && _stricmp(nom_reconnu, poste.adresse) == 0))
                    cherche_ecarte = 1;
                printf("%s ne sera plus tenté d'ici ; ce poste reste en écoute\n", ip);
            } else if (refuse_par_l_autre) {
                reprise_des_tentatives = GetTickCount64() + PAUSE_APRES_REFUS_MS;
                printf("Écoute seule pendant %d s\n", PAUSE_APRES_REFUS_MS / 1000);
            } else if (!refuse_car_non_attendu && !poste.ecoute) {
                reprise_des_tentatives = GetTickCount64() + pause_echec;
                printf("Échange inachevé : écoute seule pendant %llu s\n", pause_echec / 1000);
                pause_echec = min(2 * pause_echec, PAUSE_MAX_ECHEC_MS);
            } else if (!refuse_car_non_attendu) {
                printf("Échange inachevé : ce poste reste en écoute\n");
            }
            // Retour à l'état d'avant la poignée de main : l'avis, s'il a été donné (notifié une seule fois).
            // Un refus du poste attendu reste publié pendant la pause : la fenêtre d'attente du choix le lit.
            if (!refuse_par_l_attendu) {
                publier_recherche();
                if (avis_donne)
                    aviser_si_attendu_absent();
            }
        }
        annoncer_ce_poste(0);
        if (!poste.liaison)
            return 0;
        tenter_toutes_les_adresses();
        securisee = 1;
    } else if (poste.ecoute) {
        printf("Attente de l'autre poste sur le port %d...\n", poste.port);
        char adresse[64] = "";
        poste.liaison = attendre_liaison(poste.port, adresse, sizeof adresse);
        if (!poste.liaison) {
            printf("Écoute impossible (erreur %d)\n", WSAGetLastError());
            return 0;
        }
        printf("Poste connecté : %s\n", adresse);
        poste.meme_machine = strcmp(adresse, "127.0.0.1") == 0;
    } else {
        poste.liaison = etablir_liaison(poste.adresse, poste.port);
        if (!poste.liaison) {
            printf("Connexion à %s impossible (erreur %d)\n", poste.adresse, WSAGetLastError());
            return 0;
        }
        printf("Connecté à %s\n", poste.adresse);
        poste.meme_machine = strcmp(poste.adresse, "127.0.0.1") == 0 || strcmp(poste.adresse, "localhost") == 0;
        jointe = poste.adresse;
    }

    if (!securisee)
        publier_etat_liaison(LIAISON_CONNEXION, NULL);
    if (!securisee && !securiser_liaison()) {
        fermer_liaison(poste.liaison);
        poste.liaison = NULL;
        return 0;
    }
    if (!securisee)
        presentes = presenter_ce_poste();
    if (presentes != PRESENTATIONS_FAITES) {
        printf("Échange initial avec l'autre poste impossible\n");
        fermer_liaison(poste.liaison);
        poste.liaison = NULL;
        return 0;
    }
    afficher_description("Écrans de l'autre poste, dans son repère", &poste.distant);

    Positions nouvelles;
    calculer_positions(&nouvelles);
    annoncer_place();
    afficher_description("Écrans de l'autre poste, dans le repère de ce poste", &nouvelles.distant_place);
    publier_positions(&nouvelles);
    noter_liaison_etablie(poste.ecoute ? NULL : jointe);
    return 1;
}

void fermer_poste_ouvert(void)
{
    if (poste.liaison) {
        envoyer_message(poste.liaison, MESSAGE_AU_REVOIR, NULL, 0);
        fermer_liaison(poste.liaison);
        poste.liaison = NULL;
    }
    WSACleanup();
}

// --- Écrans virtuels, à l'image de ceux de l'autre poste, placés comme dans distant_place

// Relit la disposition des écrans virtuels, rangée dans relues, et renvoie le nombre d'écrans conformes à vise
static int relire_ecrans_virtuels(const DescriptionPoste *vise, Positions *relues)
{
    DescriptionPoste obtenu;
    WCHAR noms_obtenus[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];
    decrire_ecrans(&obtenu, 1, noms_obtenus);
    int conformes = 0;
    for (int i = 0; i < poste.nb_virtuels; i++) {
        for (uint32_t j = 0; j < obtenu.nb_ecrans; j++) {
            if (wcscmp(noms_obtenus[j], poste.noms_virtuels[i]) != 0)
                continue;
            const DescriptionEcran *e = &obtenu.ecrans[j], *v = &vise->ecrans[i];
            relues->zones_virtuelles[i] = zone_d_ecran(e);
            relues->echelles_virtuelles[i] = e->echelle;
            int conforme = e->x == v->x && e->y == v->y && e->largeur == v->largeur && e->hauteur == v->hauteur &&
                           e->echelle == v->echelle;
            ComparaisonReserves r = comparer_reserves(v, e);
            printf("  %ls : %ux%u en (%d,%d) à %u %% : %s ; barres : %s\n", poste.noms_virtuels[i], e->largeur,
                   e->hauteur, e->x, e->y, e->echelle, conforme ? "conforme" : "ÉCART",
                   r.manque || r.exces ? "zones de travail différentes" : "zones de travail identiques");
            conformes += conforme;
        }
    }
    return conformes;
}

// Le partage lancé par le service est en mode essai : les écrans du pilote sont les siens
static int partage_en_mode_essai(void)
{
    HANDLE pret = OpenEventW(SYNCHRONIZE, FALSE, NOM_EVENEMENT_ESSAI_PRET);
    if (!pret)
        return 0;
    int signale = WaitForSingleObject(pret, 0) == WAIT_OBJECT_0;
    CloseHandle(pret);
    return signale;
}

// Les écrans gardés par le partage en mode essai sont repris, ou retirés pour en créer de neufs. Renvoie 1 s'ils sont
// repris.
static int traiter_ecrans_gardes(const DescriptionPoste *vise)
{
    if (!partage_en_mode_essai())
        return 0;
    if (poste.ecrans_gardes == ECRANS_GARDES_REPRIS &&
        retrouver_ecrans_virtuels((int)vise->nb_ecrans, vise->ecrans, poste.noms_virtuels)) {
        printf("Écrans virtuels du partage en mode essai repris : %u\n", vise->nb_ecrans);
        return 1;
    }
    ULONGLONG debut = GetTickCount64();
    int retires = retirer_ecrans_du_partage(DELAI_ECRANS_MS);
    printf("Écrans virtuels du partage en mode essai retirés pour en créer de neufs : %s, en %llu ms\n",
           retires ? "terminé" : "INCOMPLET", GetTickCount64() - debut);
    return 0;
}

// zone_virtuelle, d'après zones_virtuelles
static void englober_ecrans_virtuels(Positions *p)
{
    p->zone_virtuelle = p->zones_virtuelles[0];
    for (int i = 1; i < p->nb_virtuels; i++) {
        Zone z = p->zones_virtuelles[i];
        p->zone_virtuelle.gauche = min(p->zone_virtuelle.gauche, z.gauche);
        p->zone_virtuelle.haut = min(p->zone_virtuelle.haut, z.haut);
        p->zone_virtuelle.droite = max(p->zone_virtuelle.droite, z.droite);
        p->zone_virtuelle.bas = max(p->zone_virtuelle.bas, z.bas);
    }
}

// Relances du pilote en erreur, de suite : au-delà, l'utilisateur est prévenu. Remises à zéro par des écrans qui ont
// tenu TENUE_SAINE_ECRANS_MS.
#define RELANCES_PILOTE_MAX 3
#define DELAI_RELANCE_PILOTE_MS 10000
static int relances_pilote;
// Écrit par le fil des écrans, lu par la surveillance une fois ce fil fini
static int pilote_desactive;
// Demandée dans le panneau : écrit par la surveillance avant de lancer le fil des écrans, qui la fait
static int reactiver_pilote;

// Après un plantage, Windows relance lui-même le pilote, puis y renonce et le laisse en erreur : il est alors relancé ici
static ResultatEcransVirtuels demarrer_ou_relancer_pilote(void)
{
    static int reactivation_ratee;
    const int reactivation = reactiver_pilote;
    reactiver_pilote = 0;
    if (reactivation) {
        printf("Pilote d'écran virtuel : réactivation demandée dans le panneau\n");
        activer_pilote_ecran(DELAI_RELANCE_PILOTE_MS);
    }
    ResultatEcransVirtuels demarrage = demarrer_ecrans_virtuels();
    const int en_panne = demarrage != ECRANS_OK && pilote_ecran_en_panne();
    if (en_panne) {
        if (relances_pilote < RELANCES_PILOTE_MAX) {
            relances_pilote++;
            printf("Pilote d'écran virtuel en erreur : relance %d sur %d\n", relances_pilote, RELANCES_PILOTE_MAX);
            if (relancer_pilote_ecran(DELAI_RELANCE_PILOTE_MS))
                demarrage = demarrer_ecrans_virtuels();
        }
        if (demarrage != ECRANS_OK && relances_pilote >= RELANCES_PILOTE_MAX)
            publier_etat_pilote(PILOTE_EN_PANNE);
    }
    pilote_desactive = demarrage != ECRANS_OK && pilote_ecran_desactive();
    if (demarrage == ECRANS_OK)
        reactivation_ratee = 0;
    else if (reactivation && !en_panne)
        reactivation_ratee = 1;
    if (pilote_desactive)
        printf("Pilote d'écran virtuel désactivé dans Windows : pas relancé\n");
    if (demarrage == ECRANS_OK)
        publier_etat_pilote(PILOTE_NORMAL);
    else if (reactivation_ratee && !en_panne)
        publier_etat_pilote(PILOTE_REACTIVATION_RATEE);
    else if (pilote_desactive)
        publier_etat_pilote(PILOTE_DESACTIVE);
    return demarrage;
}

static int preparer_ecrans_virtuels(void)
{
    Positions nouvelles = *positions();
    const DescriptionPoste *vise = &nouvelles.distant_place;
    int nombre = (int)vise->nb_ecrans;
    if (nombre > MAX_ECRANS_VIRTUELS) {
        printf("Trop d'écrans sur l'autre poste : %d\n", nombre);
        return 0;
    }
    poste.nb_virtuels = nombre;
    poste.virtuels_repris = traiter_ecrans_gardes(vise);
    if (!poste.virtuels_repris) {
        ResultatEcransVirtuels demarrage = demarrer_ou_relancer_pilote();
        if (demarrage != ECRANS_OK) {
            printf("Démarrage des écrans virtuels impossible (code %d)\n", (int)demarrage);
            return 0;
        }
        if (ajouter_ecrans_virtuels(nombre, vise->ecrans, poste.noms_virtuels, DELAI_ECRANS_MS) < nombre) {
            printf("Les %d écrans virtuels ne sont pas tous apparus\n", nombre);
            return 0;
        }
    }
    // Une résolution refusée décalerait les autres écrans : tout est vérifié avant d'appliquer
    int manquantes = 0;
    for (int i = 0; i < nombre; i++) {
        if (!mode_disponible(poste.noms_virtuels[i], vise->ecrans[i].largeur, vise->ecrans[i].hauteur)) {
            printf("  %ls ne propose pas la résolution %ux%u\n", poste.noms_virtuels[i], vise->ecrans[i].largeur,
                   vise->ecrans[i].hauteur);
            manquantes++;
        }
    }
    if (manquantes)
        return 0;

    // Windows peut rétablir après coup la disposition qu'il a mémorisée pour cette combinaison d'écrans :
    // seule la disposition relue fait foi, et elle est réappliquée tant qu'elle n'est pas conforme. Des écrans repris
    // sont souvent déjà à leur place : rien n'est alors appliqué.
    int conformes = poste.virtuels_repris ? relire_ecrans_virtuels(vise, &nouvelles) : 0;
    for (int essai = 1; essai <= 3 && conformes != nombre; essai++) {
        LONG resultats[MAX_ECRANS_VIRTUELS];
        LONG global = appliquer_disposition(nombre, poste.noms_virtuels, vise->ecrans, resultats);
        printf("Application de la disposition, essai %d : code %ld (écrans :", essai, global);
        for (int i = 0; i < nombre; i++)
            printf(" %ld", resultats[i]);
        printf(")\n");
        for (int i = 0; i < nombre; i++)
            definir_echelle(poste.noms_virtuels[i], vise->ecrans[i].echelle);
        Sleep(2000);
        conformes = relire_ecrans_virtuels(vise, &nouvelles);
    }
    if (conformes != nombre) {
        printf("Disposition des écrans virtuels non conforme\n");
        return 0;
    }
    nouvelles.nb_virtuels = nombre;
    englober_ecrans_virtuels(&nouvelles);
    publier_positions(&nouvelles);
    return 1;
}

// Fenêtres posées sur des écrans virtuels qui vont être recréés : Windows les réduit ou les ramène, et ne les rend
// que si les écrans sont les mêmes ensuite. Notées par le fil principal, rendues par le fil des écrans.
typedef struct {
    HWND fenetre;
    WINDOWPLACEMENT place;
    Zone zone, ecran;  // ecran : celui où elle était
    int rang;          // de l'écran où la rendre
} FenetreARendre;
static FenetreARendre fenetres_a_rendre[MAX_FENETRES];
static int nb_fenetres_a_rendre;

// Écran de l'autre poste qui était au rang donné : le même s'il y est encore, sinon son écran principal
static int nouveau_rang(const Positions *avant, const Positions *apres, int rang)
{
    if (avant->distant_place.nb_ecrans == apres->distant_place.nb_ecrans)
        return rang;
    const DescriptionEcran *e = &avant->distant_place.ecrans[rang];
    int principal = 0;
    for (uint32_t i = 0; i < apres->distant_place.nb_ecrans; i++) {
        const DescriptionEcran *f = &apres->distant_place.ecrans[i];
        // Comparés dans le repère de l'autre poste, que le changement ne déplace pas
        if (f->x - apres->decalage_x == e->x - avant->decalage_x &&
            f->y - apres->decalage_y == e->y - avant->decalage_y &&
            f->largeur == e->largeur && f->hauteur == e->hauteur)
            return (int)i;
        if (f->principal)
            principal = (int)i;
    }
    return principal;
}

static void noter_fenetres_a_rendre(const Positions *apres)
{
    static EtatFenetres etat;
    const Positions *avant = positions();
    int n = inventorier_fenetres(avant->zones_virtuelles, avant->nb_virtuels, &etat);
    if (n > 0)
        nb_fenetres_a_rendre = 0;
    for (int i = 0; i < n; i++) {
        FenetreARendre *a = &fenetres_a_rendre[nb_fenetres_a_rendre];
        RECT r;
        a->fenetre = (HWND)(uintptr_t)etat.fenetres[i].identifiant;
        a->place.length = sizeof a->place;
        if (!GetWindowRect(a->fenetre, &r) || !GetWindowPlacement(a->fenetre, &a->place))
            continue;
        // Réduite, Windows la range hors de tous les écrans
        if (IsIconic(a->fenetre))
            r = a->place.rcNormalPosition;
        a->zone = (Zone){ r.left, r.top, r.right, r.bottom };
        Position milieu = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
        for (int k = 0; k < avant->nb_virtuels; k++) {
            if (zone_contient(avant->zones_virtuelles[k], milieu)) {
                a->ecran = avant->zones_virtuelles[k];
                a->rang = nouveau_rang(avant, apres, k);
                nb_fenetres_a_rendre++;
                break;
            }
        }
    }
}

static void rendre_fenetres(const Positions *pos)
{
    int rendues = 0;
    for (int i = 0; i < nb_fenetres_a_rendre; i++) {
        FenetreARendre *a = &fenetres_a_rendre[i];
        RECT r;
        if (a->rang >= pos->nb_virtuels || !GetWindowRect(a->fenetre, &r))
            continue;
        Zone vers = pos->zones_virtuelles[a->rang];
        // Déjà rendue par Windows
        if (!IsIconic(a->fenetre) && zone_contient(vers, (Position){ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }))
            continue;
        // Sur un écran d'une autre taille, en proportion, comme le fait Windows
        int32_t x = vers.gauche + MulDiv(a->zone.gauche - a->ecran.gauche, largeur_zone(vers), largeur_zone(a->ecran));
        int32_t y = vers.haut + MulDiv(a->zone.haut - a->ecran.haut, hauteur_zone(vers), hauteur_zone(a->ecran));
        rendues++;
        int agrandie = a->place.showCmd == SW_SHOWMAXIMIZED, reduite = a->place.showCmd == SW_SHOWMINIMIZED;
        // Windows 11 réduit les fenêtres d'un écran qui disparaît : elles sont d'abord rétablies. SW_SHOWNOACTIVATE
        // rendrait une fenêtre agrandie à l'écran où elle l'est déjà.
        a->place.flags = WPF_ASYNCWINDOWPLACEMENT;
        OffsetRect(&a->place.rcNormalPosition, x - a->zone.gauche, y - a->zone.haut);
        a->place.showCmd = reduite ? SW_SHOWMINNOACTIVE : agrandie ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE;
        SetWindowPlacement(a->fenetre, &a->place);
        if (reduite)
            continue;
        // Après un changement d'écrans, la position donnée à SetWindowPlacement n'est pas respectée (constaté), celle
        // donnée à SetWindowPos l'est. Deux fois : en changeant d'échelle, la fenêtre change aussi de taille.
        RECT n = a->place.rcNormalPosition;
        if (!agrandie)
            SetRect(&n, x, y, x + largeur_zone(a->zone), y + hauteur_zone(a->zone));
        for (int fois = 0; fois < 2; fois++)
            SetWindowPos(a->fenetre, NULL, n.left, n.top, n.right - n.left, n.bottom - n.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        if (agrandie)
            ShowWindowAsync(a->fenetre, SW_SHOWMAXIMIZED);
    }
    if (nb_fenetres_a_rendre)
        printf("Fenêtres des écrans virtuels recréés : %d notée(s), %d rendue(s), les autres déjà en place\n",
               nb_fenetres_a_rendre, rendues);
    nb_fenetres_a_rendre = 0;
}

// Quelques secondes : un fil à part, pour ne bloquer ni la réception ni la surveillance. parametre non nul : les écrans
// précédents ont disparu, le pilote est d'abord refermé pour repartir de zéro.
static DWORD WINAPI creer_ecrans_virtuels(LPVOID parametre)
{
    if (parametre)
        arreter_ecrans_virtuels(DELAI_ECRANS_MS);
    if (preparer_ecrans_virtuels()) {
        rendre_fenetres(positions());
        InterlockedExchange(&poste.virtuels_prets, 1);
        if (poste.place_de_l_autre.cote == COTE_LIBRE)
            printf("Écrans virtuels prêts, à l'image de ceux de l'autre poste : la souris et les fenêtres passent sur "
                   "l'autre poste par les bords que ses écrans touchent\n");
        else
            printf("Écrans virtuels prêts, à l'image de ceux de l'autre poste : la souris et les fenêtres passent sur "
                   "l'autre poste par le bord %s de l'écran\n", nom_bord(poste.place_de_l_autre.cote));
    } else {
        if (disposition_prevue)
            oublier_disposition();
        InterlockedExchange(&poste.virtuels_impossibles, 1);
        printf("Écrans virtuels impossibles : la souris et les fenêtres restent sur ce poste\n");
    }
    return 0;
}

// Coupure qui dure : l'autre poste est peut-être éteint, ses écrans n'ont plus à rester ici. Sur le fil des écrans,
// comme leur création.
static DWORD WINAPI retirer_ecrans_coupure(LPVOID parametre)
{
    (void)parametre;
    ULONGLONG debut = GetTickCount64();
    int retires = arreter_ecrans_virtuels(DELAI_ECRANS_MS);
    printf("Coupure qui dure : écrans virtuels retirés jusqu'à la reprise : %s, en %llu ms\n",
           retires ? "terminé" : "INCOMPLET", GetTickCount64() - debut);
    return 0;
}

int attendre_ecrans_virtuels(void)
{
    ULONGLONG limite = GetTickCount64() + DELAI_ECRANS_MS + 10000;
    while (fil_ecrans_virtuels && !InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) &&
           !InterlockedCompareExchange(&poste.virtuels_impossibles, 0, 0) && GetTickCount64() < limite &&
           patienter(100))
        ;
    return InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) != 0;
}

int point_sur_un_ecran_virtuel(POINT point)
{
    if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0))
        return 0;
    Position p = { point.x, point.y };
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels; i++)
        if (zone_contient(pos->zones_virtuelles[i], p))
            return 1;
    return 0;
}

int fenetre_sur_un_ecran_virtuel(HWND fenetre)
{
    RECT r;
    if (!fenetre || !InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) ||
        (FAILED(DwmGetWindowAttribute(fenetre, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) &&
         !GetWindowRect(fenetre, &r)))
        return 0;
    Zone zone = { r.left, r.top, r.right, r.bottom };
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels; i++)
        if (!zone_vide(intersection_zones(zone, pos->zones_virtuelles[i])))
            return 1;
    return 0;
}

// Les fenêtres posées sur les écrans virtuels reviennent sur l'écran principal : avant leur retrait, ou quand une
// coupure dure. Renvoie leur nombre.
static int ramener_fenetres(void)
{
    static EtatFenetres etat;
    const Positions *pos = positions();
    int n = inventorier_fenetres(pos->zones_virtuelles, pos->nb_virtuels, &etat);
    for (int i = 0; i < n; i++) {
        HWND fenetre = (HWND)(uintptr_t)etat.fenetres[i].identifiant;
        int32_t x = pos->zone_principale.gauche + 50 + 40 * i, y = pos->zone_principale.haut + 50 + 40 * i;
        if (etat.fenetres[i].drapeaux & FENETRE_REDUITE) {
            // Elle reste réduite ; c'est sa position rétablie qui change. Celle-ci est dans le repère de la zone de
            // travail, qui commence au coin de l'écran principal tant que sa barre des tâches n'est ni en haut ni à
            // gauche.
            WINDOWPLACEMENT place = { .length = sizeof place };
            if (GetWindowPlacement(fenetre, &place)) {
                OffsetRect(&place.rcNormalPosition, x - place.rcNormalPosition.left, y - place.rcNormalPosition.top);
                place.showCmd = SW_SHOWMINNOACTIVE;
                SetWindowPlacement(fenetre, &place);
            }
        } else {
            SetWindowPos(fenetre, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    return n;
}

// --- Envoi des entrées de ce poste vers l'autre, qui les rejoue

static HANDLE fil_envoi_entrees = NULL;
static DWORD identifiant_envoi_entrees;

// L'interception ne doit pas attendre le réseau : l'événement passe au fil d'envoi, emballé dans le message
static void transmettre_souris(const EvenementSouris *e)
{
    WPARAM w = (WPARAM)e->action | ((WPARAM)e->bouton << 8) | ((WPARAM)(uint16_t)e->molette << 16);
    LPARAM l = (LPARAM)((uint64_t)(uint32_t)e->x | ((uint64_t)(uint32_t)e->y << 32));
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_SOURIS_A_ENVOYER, w, l);
    if (e->action == SOURIS_APPUI)
        noter_appui_pour_saisie(1);
}

static void transmettre_appui_sur_mes_miroirs(const EvenementSouris *e)
{
    InterlockedIncrement(&poste.compteurs.appuis_sur_mes_miroirs);
    noter_appui_pour_saisie(0);
    WPARAM w = (WPARAM)e->action | ((WPARAM)e->bouton << 8);
    LPARAM l = (LPARAM)((uint64_t)(uint32_t)e->x | ((uint64_t)(uint32_t)e->y << 32));
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_APPUI_MIROIR_A_ENVOYER, w, l);
}

// Par le même fil que la souris : l'emprunt commence avant les gestes de l'appui, et finit après eux
static int transmettre_emprunt(int debut)
{
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_EMPRUNT_A_ENVOYER, (WPARAM)debut, 0);
    if (debut)
        return 0;
    // Relâchement d'un glisser d'ici passé à l'autre poste : son issue se décide maintenant, avant que la boucle du
    // glisser traite le relâchement et quitte la cible
    uint8_t issue = 0;
    uint32_t numero = prendre_fin_glisser_mene_ici(&issue);
    if (numero)
        PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_FIN_GLISSER_A_ENVOYER, (WPARAM)numero, issue);
    return prendre_fin_glisser_miroir_mene_ici();
}

// Bit de MESSAGE_FIN_GLISSER_A_ENVOYER : l'abandon vient d'Échap, pas du relâchement
#define FIN_GLISSER_SUR_ECHAP 0x100

// Échap remis au glisser d'ici, la souris revenue ici : sa reproduction chez l'autre est abandonnée tout de suite,
// sans attendre le relâchement
static void abandonner_reproduction_sur_echap(void)
{
    uint8_t issue = 0;
    uint32_t numero = prendre_fin_glisser_mene_ici(&issue);
    if (numero)
        PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_FIN_GLISSER_A_ENVOYER, (WPARAM)numero,
                           GLISSER_ABANDONNE | FIN_GLISSER_SUR_ECHAP);
}

static void transmettre_touche(const EvenementTouche *e)
{
    WPARAM w = (WPARAM)e->usage | ((WPARAM)e->enfoncee << 16);
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_TOUCHE_A_ENVOYER, w, 0);
}

static void transmettre_unite_de_texte(uint16_t unite)
{
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_TEXTE_A_ENVOYER, unite, 0);
}

// Par le même fil que les touches : l'ordre de la frappe est gardé
static void transmettre_texte(const WCHAR *texte, int nb_unites)
{
    WCHAR *copie = malloc((size_t)nb_unites * sizeof *copie);
    if (!copie)
        return;
    memcpy(copie, texte, (size_t)nb_unites * sizeof *copie);
    if (!PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_TEXTE_A_ENVOYER, (WPARAM)nb_unites, (LPARAM)copie))
        free(copie);
}

static void envoyer_texte_maintenant(const uint16_t *unites, int nombre)
{
    uint8_t message[TAILLE_MAX_TEXTE];
    while (nombre > 0) {
        int n = nombre < MAX_UNITES_TEXTE ? nombre : MAX_UNITES_TEXTE;
        // Un caractère de deux unités n'est pas coupé entre deux messages
        if (n < nombre && IS_HIGH_SURROGATE(unites[n - 1]))
            n--;
        size_t taille = ecrire_texte_saisi(unites, n, message, sizeof message);
        if (taille && envoyer_message(poste.liaison, MESSAGE_TEXTE, message, (uint32_t)taille))
            InterlockedIncrement(&poste.compteurs.textes_envoyes);
        unites += n;
        nombre -= n;
    }
}

// Par le même fil que les entrées : l'annonce arrive à l'autre poste avant les entrées qui la suivent. À l'arrivée,
// si la fenêtre active de ce poste est montrée chez l'autre, par exemple parce qu'elle vient d'y être glissée, le
// clavier continue de la viser.
static void transmettre_passage(int sur_l_autre)
{
    HWND active = GetForegroundWindow();
    int clavier = sur_l_autre && !poste.sans_clavier_suivi && active && !est_fenetre_de_saisie(active) &&
                  fenetre_sur_un_ecran_virtuel(GetAncestor(active, GA_ROOT));
    noter_passage_pour_saisie(sur_l_autre, clavier);
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_PASSAGE_A_ENVOYER, (WPARAM)sur_l_autre | (clavier ? 2 : 0), 0);
}

// Par le même fil que les touches : l'autre poste aligne ses verrouillages avant de rejouer les frappes qui suivent
static void transmettre_verrouillages(uint8_t verrouillages)
{
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_VERROUILLAGES_A_ENVOYER, verrouillages, 0);
}

static void transmettre_verrouillage_session(void)
{
    PostThreadMessageW(identifiant_envoi_entrees, MESSAGE_VERROUILLAGE_SESSION_A_ENVOYER, 0, 0);
}

static EvenementSouris deballer_souris(const MSG *msg)
{
    EvenementSouris e;
    e.action = (uint8_t)(msg->wParam & 0xFF);
    e.bouton = (uint8_t)((msg->wParam >> 8) & 0xFF);
    e.molette = (int16_t)(uint16_t)((msg->wParam >> 16) & 0xFFFF);
    e.x = (int32_t)(uint32_t)((uint64_t)msg->lParam & 0xFFFFFFFFu);
    e.y = (int32_t)(uint32_t)((uint64_t)msg->lParam >> 32);
    return e;
}

static void envoyer_souris_maintenant(const EvenementSouris *e)
{
    Compteurs *c = &poste.compteurs;
    uint8_t tampon[TAILLE_SOURIS];
    ecrire_souris(e, tampon, sizeof tampon);
    if (envoyer_message(poste.liaison, MESSAGE_SOURIS, tampon, TAILLE_SOURIS)) {
        InterlockedIncrement(&c->souris_envoyees);
        if (e->action == SOURIS_APPUI)
            InterlockedIncrement(&c->appuis_envoyes);
        // Une souris avance par crans de 120, un pavé tactile par pas plus fins
        if ((e->action == SOURIS_MOLETTE || e->action == SOURIS_MOLETTE_HORIZONTALE) && e->molette % 120)
            InterlockedIncrement(&c->defilements_fins_envoyes);
    }
}

static LONGLONG millisecondes(void)
{
    LARGE_INTEGER frequence, instant;
    QueryPerformanceFrequency(&frequence);
    QueryPerformanceCounter(&instant);
    return instant.QuadPart * 1000 / frequence.QuadPart;
}

// Une souris rapide envoie jusqu'à 1 000 déplacements par seconde. Rejoués un par un par l'autre poste, ils passent
// chacun par tous les crochets du système, et une fenêtre glissée n'arrive plus à suivre son curseur : elle prend du
// retard puis rattrape par bonds (scénario secouer-gvim à 1 000 par seconde). Un déplacement part donc au plus toutes
// les PERIODE_DEPLACEMENTS_MS, le plus récent ; tout autre événement fait d'abord partir celui qui attend.
#define PERIODE_DEPLACEMENTS_MS 8

static DWORD WINAPI envoyer_entrees(LPVOID parametre)
{
    Compteurs *c = &poste.compteurs;
    MSG msg;
    // Crée la file de messages du fil avant d'annoncer qu'il est prêt
    PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);
    SetEvent((HANDLE)parametre);
    EvenementSouris deplacement_en_attente = { 0 };
    int en_attente = 0;
    LONGLONG dernier_deplacement = 0;
    for (;;) {
        if (!PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            DWORD delai = INFINITE;
            if (en_attente) {
                LONGLONG reste = dernier_deplacement + PERIODE_DEPLACEMENTS_MS - millisecondes();
                delai = reste > 0 ? (DWORD)reste : 0;
            }
            if (MsgWaitForMultipleObjects(0, NULL, FALSE, delai, QS_ALLINPUT) == WAIT_TIMEOUT && en_attente) {
                envoyer_souris_maintenant(&deplacement_en_attente);
                dernier_deplacement = millisecondes();
                en_attente = 0;
            }
            continue;
        }
        if (msg.message == WM_QUIT) {
            if (en_attente)
                envoyer_souris_maintenant(&deplacement_en_attente);
            break;
        }
        uint8_t tampon[TAILLE_SOURIS];
        if (msg.message == MESSAGE_SOURIS_A_ENVOYER && (msg.wParam & 0xFF) == SOURIS_DEPLACEMENT) {
            deplacement_en_attente = deballer_souris(&msg);
            en_attente = 1;
            if (millisecondes() - dernier_deplacement >= PERIODE_DEPLACEMENTS_MS) {
                envoyer_souris_maintenant(&deplacement_en_attente);
                dernier_deplacement = millisecondes();
                en_attente = 0;
            }
            continue;
        }
        // L'ordre des événements est gardé : le déplacement qui attend part d'abord
        if (en_attente && (msg.message == MESSAGE_SOURIS_A_ENVOYER || msg.message == MESSAGE_TOUCHE_A_ENVOYER ||
                           msg.message == MESSAGE_PASSAGE_A_ENVOYER || msg.message == MESSAGE_VERROUILLAGES_A_ENVOYER ||
                           msg.message == MESSAGE_VERROUILLAGE_SESSION_A_ENVOYER ||
                           msg.message == MESSAGE_FIN_GLISSER_A_ENVOYER ||
                           msg.message == MESSAGE_TEXTE_A_ENVOYER ||
                           msg.message == MESSAGE_APPUI_MIROIR_A_ENVOYER ||
                           msg.message == MESSAGE_EMPRUNT_A_ENVOYER)) {
            envoyer_souris_maintenant(&deplacement_en_attente);
            dernier_deplacement = millisecondes();
            en_attente = 0;
        }
        if (msg.message == MESSAGE_EMPRUNT_A_ENVOYER) {
            uint8_t debut = msg.wParam ? 1 : 0;
            if (envoyer_message(poste.liaison, MESSAGE_EMPRUNT_SOURIS, &debut, TAILLE_EMPRUNT_SOURIS))
                InterlockedIncrement(&c->emprunts_annonces);
        } else if (msg.message == MESSAGE_APPUI_MIROIR_A_ENVOYER) {
            EvenementSouris e = deballer_souris(&msg);
            ecrire_souris(&e, tampon, sizeof tampon);
            envoyer_message(poste.liaison, MESSAGE_APPUI_SUR_MIROIR, tampon, TAILLE_SOURIS);
        } else if (msg.message == MESSAGE_SOURIS_A_ENVOYER) {
            EvenementSouris e = deballer_souris(&msg);
            envoyer_souris_maintenant(&e);
        } else if (msg.message == MESSAGE_TOUCHE_A_ENVOYER) {
            EvenementTouche e = { (uint16_t)(msg.wParam & 0xFFFF), (uint8_t)((msg.wParam >> 16) & 1) };
            ecrire_touche(&e, tampon, sizeof tampon);
            if (envoyer_message(poste.liaison, MESSAGE_TOUCHE, tampon, TAILLE_TOUCHE))
                InterlockedIncrement(&c->touches_envoyees);
        } else if (msg.message == MESSAGE_TEXTE_A_ENVOYER) {
            uint16_t unite = (uint16_t)msg.wParam;
            if (msg.lParam)
                envoyer_texte_maintenant((const uint16_t *)msg.lParam, (int)msg.wParam);
            else
                envoyer_texte_maintenant(&unite, 1);
            free((void *)msg.lParam);
        } else if (msg.message == MESSAGE_PASSAGE_A_ENVOYER) {
            ecrire_passage_souris((msg.wParam & 1) != 0, (msg.wParam & 2) != 0, tampon, sizeof tampon);
            if (envoyer_message(poste.liaison, MESSAGE_PASSAGE_SOURIS, tampon, TAILLE_PASSAGE_SOURIS))
                InterlockedIncrement(&c->passages_envoyes);
        } else if (msg.message == MESSAGE_FIN_GLISSER_A_ENVOYER) {
            envoyer_fin_glisser_mene_ici((uint32_t)msg.wParam, (uint8_t)msg.lParam,
                                         (msg.lParam & FIN_GLISSER_SUR_ECHAP) != 0);
        } else if (msg.message == MESSAGE_VERROUILLAGES_A_ENVOYER) {
            ecrire_verrouillages((uint8_t)msg.wParam, tampon, sizeof tampon);
            envoyer_message(poste.liaison, MESSAGE_VERROUILLAGES, tampon, TAILLE_VERROUILLAGES);
        } else if (msg.message == MESSAGE_VERROUILLAGE_SESSION_A_ENVOYER) {
            printf("Windows + L frappé ici, clavier sur l'autre poste : verrouillage demandé à l'autre poste\n");
            envoyer_message(poste.liaison, MESSAGE_VERROUILLER_SESSION, NULL, 0);
        }
    }
    return 0;
}

static int demarrer_renvoi_entrees(void)
{
    // Un geste sur un miroir part vers l'autre poste, qui le rejoue sur sa fenêtre. Les écrans virtuels reproduisent
    // ceux de l'autre : l'utilisateur de ce poste qui y a sa souris regarde l'autre poste, et son clavier la suit,
    // raccourcis compris (rejeu_distant.h). Ses gestes y partent tous, sauf ceux qui tombent dans la partie visible
    // d'un miroir d'une fenêtre d'ici (zones envoyées par l'autre) : ils restent ici.
    // Le clavier suit aussi un miroir activé sans clic, et l'autre poste active alors la fenêtre d'origine
    RenvoiEntrees renvoi = { point_sur_fenetre_de_l_autre, transmettre_souris, transmettre_touche, NULL,
                             point_sur_un_miroir, poste.meme_machine, point_sur_un_ecran_virtuel, transmettre_passage,
                             poste.meme_machine ? NULL : point_sur_un_ecran_virtuel, est_un_miroir,
                             demander_activation_origine,
                             // Sur une seule machine, les verrouillages sont déjà communs
                             poste.meme_machine ? NULL : transmettre_verrouillages,
                             // Sur une seule machine, le poste qui se verrouille est déjà l'autre
                             poste.meme_machine ? NULL : transmettre_verrouillage_session,
                             poste.meme_machine ? NULL : demander_activation_miroir,
                             poste.meme_machine ? NULL : point_dans_zones_recues,
                             glisser_demarre ? noter_appui_local : NULL,
                             poste.meme_machine ? NULL : transmettre_appui_sur_mes_miroirs,
                             poste.meme_machine ? NULL : transmettre_emprunt,
                             poste.meme_machine ? NULL : glisser_d_ici_chez_l_autre,
                             poste.meme_machine ? NULL : poster_echap_au_glisser_miroir,
                             poste.meme_machine ? NULL : abandonner_reproduction_sur_echap,
                             poste.meme_machine ? NULL : transmettre_unite_de_texte };
    HANDLE pret = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil_envoi_entrees = pret ? CreateThread(NULL, 0, envoyer_entrees, pret, 0, &identifiant_envoi_entrees) : NULL;
    if (fil_envoi_entrees)
        WaitForSingleObject(pret, INFINITE);
    if (pret)
        CloseHandle(pret);
    return fil_envoi_entrees && demarrer_interception(&renvoi);
}

// Les touches encore enfoncées sur l'autre poste y sont relâchées,
// puis tout ce qui attend part avant l'arrêt du fil d'envoi
void arreter_entrees_du_poste(void)
{
    if (!fil_envoi_entrees)
        return;
    arreter_interception();
    PostThreadMessageW(identifiant_envoi_entrees, WM_QUIT, 0, 0);
    WaitForSingleObject(fil_envoi_entrees, 3000);
    CloseHandle(fil_envoi_entrees);
    fil_envoi_entrees = NULL;
}

// --- Réception : un seul fil lit tout ce qui vient de l'autre poste

static DWORD WINAPI recevoir(LPVOID parametre)
{
    (void)parametre;
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur;
    for (;;) {
        if (!recevoir_message(poste.liaison, &type, &contenu, &longueur)) {
            if (reprendre_apres_coupure())
                continue;
            break;
        }
        noter_etape(FIL_RECEPTION, "traitement d'un message reçu");
        InterlockedAdd64(&poste.compteurs.octets_recus, (LONG64)longueur + TAILLE_ENTETE_MESSAGE);
        switch (type) {
        case MESSAGE_IMAGE:
            recevoir_image(contenu, longueur);
            break;
        case MESSAGE_VIDEO:
            recevoir_video(contenu, longueur);
            break;
        case MESSAGE_VIDEO_TRAITEE:
            noter_video_traitee(contenu, longueur);
            break;
        case MESSAGE_ETAT_FENETRES:
            recevoir_etat_fenetres(contenu, longueur);
            break;
        case MESSAGE_CURSEUR:
            recevoir_curseur(contenu, longueur);
            break;
        case MESSAGE_FORME_CURSEUR:
            recevoir_forme_curseur(contenu, longueur);
            break;
        case MESSAGE_SOURIS:
            recevoir_souris(contenu, longueur);
            break;
        case MESSAGE_APPUI_SUR_MIROIR:
            recevoir_appui_sur_miroir(contenu, longueur);
            break;
        case MESSAGE_EMPRUNT_SOURIS:
            recevoir_emprunt_souris(contenu, longueur);
            break;
        case MESSAGE_ZONES_MIROIRS:
            recevoir_zones_miroirs(contenu, longueur);
            break;
        case MESSAGE_TOUCHE:
        case MESSAGE_TOUCHE_RENVOYEE:
            recevoir_touche(contenu, longueur, type == MESSAGE_TOUCHE_RENVOYEE);
            break;
        case MESSAGE_TEXTE:
        case MESSAGE_TEXTE_RENVOYE:
            recevoir_texte(contenu, longueur, type == MESSAGE_TEXTE_RENVOYE);
            break;
        case MESSAGE_PASSAGE_SOURIS:
            recevoir_passage_souris(contenu, longueur);
            break;
        case MESSAGE_VERROUILLAGES: {
            uint8_t verrouillages;
            if (lire_verrouillages(contenu, longueur, &verrouillages))
                aligner_verrouillages(verrouillages);
            break;
        }
        case MESSAGE_IDENTITE_FENETRE:
            recevoir_identite_fenetre(contenu, longueur);
            break;
        case MESSAGE_ICONE_FENETRE:
            recevoir_icone_fenetre(contenu, longueur);
            break;
        case MESSAGE_LISTE_BOUTON:
            recevoir_liste_bouton(contenu, longueur);
            break;
        case MESSAGE_CHOIX_LISTE:
            recevoir_choix_liste(contenu, longueur);
            break;
        case MESSAGE_COMMANDE_FENETRE:
            recevoir_commande_fenetre(contenu, longueur);
            break;
        case MESSAGE_MESURE: {
            Mesure mesure;
            if (!lire_mesure(contenu, longueur, &mesure))
                break;
            if (mesure.retour) {
                noter_mesure_revenue(&mesure);
            } else {
                // Renvoyée aussitôt : l'image qui la précède est déjà appliquée
                uint8_t message[TAILLE_MESURE];
                mesure.retour = 1;
                ecrire_mesure(&mesure, message, sizeof message);
                envoyer_message(poste.liaison, MESSAGE_MESURE, message, sizeof message);
            }
            break;
        }
        case MESSAGE_ANNONCE_PRESSE_PAPIERS:
        case MESSAGE_DEMANDE_PRESSE_PAPIERS:
        case MESSAGE_CONTENU_PRESSE_PAPIERS:
        case MESSAGE_DEMANDE_FICHIER_PRESSE_PAPIERS:
        case MESSAGE_GLISSER_LIBERE:
        case MESSAGE_FICHIER_MODIFIE:
        case MESSAGE_REPONSE_RENVOI:
        case MESSAGE_ORIGINAL_CHANGE:
        case MESSAGE_ORIGINAL_TENU:
        case MESSAGE_ELEMENT_CREE:
        case MESSAGE_ELEMENT_DEPLACE:
        case MESSAGE_ELEMENT_EFFACE:
            recevoir_message_presse_papiers(type, contenu, longueur);
            break;
        case MESSAGE_GLISSER_DEBUT:
        case MESSAGE_GLISSER_POSITION:
        case MESSAGE_GLISSER_EFFET:
        case MESSAGE_GLISSER_FIN:
        case MESSAGE_GLISSER_ECHAP:
        case MESSAGE_GLISSER_IMAGE:
        case MESSAGE_GLISSER_IMAGE_MONTREE:
        case MESSAGE_GLISSER_IMAGE_RANGEE:
        case MESSAGE_GLISSER_DESCRIPTION:
            recevoir_message_glisser(type, contenu, longueur);
            break;
        case MESSAGE_PRESENCE:
            break;
        case MESSAGE_DEMANDE_PAQUET:
        case MESSAGE_DESCRIPTIF_PAQUET:
        case MESSAGE_REFUS_PAQUET:
        case MESSAGE_DEMANDE_MORCEAU:
        case MESSAGE_MORCEAU_PAQUET:
        case MESSAGE_INACTIVITE:
            deposer_message_mise_a_jour(type, contenu, longueur);
            break;
        case MESSAGE_PLACEMENT: {
            if (longueur < TAILLE_PLACEMENT) {
                InterlockedIncrement(&poste.compteurs.entrees_refusees);
                break;
            }
            ReglagePlacement place;
            lire_placement(contenu, &place);
            int avec_ecrans = longueur > TAILLE_PLACEMENT;
            if (!deposer_changements(&place, avec_ecrans ? contenu + TAILLE_PLACEMENT : NULL,
                                     longueur - TAILLE_PLACEMENT))
                InterlockedIncrement(&poste.compteurs.entrees_refusees);
            break;
        }
        case MESSAGE_DESCRIPTION_ECRANS:
            if (!deposer_changements(NULL, contenu, longueur))
                InterlockedIncrement(&poste.compteurs.entrees_refusees);
            break;
        case MESSAGE_PLACEMENT_SUIVI:
            if (longueur != 0) {
                InterlockedIncrement(&poste.compteurs.entrees_refusees);
                break;
            }
            remettre_a_niveau();
            renvoyer_zones_miroirs();
            break;
        case MESSAGE_AFFICHAGE_POSSIBLE:
            if (longueur != 1 || contenu[0] > 1) {
                InterlockedIncrement(&poste.compteurs.entrees_refusees);
                break;
            }
            noter_affichage_de_l_autre(contenu[0]);
            break;
        case MESSAGE_VERROUILLER_SESSION:
            if (longueur != 0) {
                InterlockedIncrement(&poste.compteurs.entrees_refusees);
                break;
            }
            if (LockWorkStation())
                printf("Windows + L frappé sur l'autre poste, son clavier ici : session verrouillée\n");
            else
                printf("Verrouillage de la session demandé par l'autre poste impossible (erreur %lu)\n",
                       GetLastError());
            break;
        case MESSAGE_CAPTURE:
            recevoir_ordre_de_capture(contenu, longueur);
            break;
        case MESSAGE_AU_REVOIR:
            InterlockedExchange(&au_revoir_recu, 1);
            if (longueur >= 1 && contenu[0] == AU_REVOIR_POUR_ESSAI) {
                InterlockedExchange(&autre_en_mode_essai, 1);
                printf("L'autre poste s'arrête : il passe en mode essai\n");
            } else {
                printf("L'autre poste s'arrête\n");
            }
            break;
        default:
            if (poste.message_inconnu)
                poste.message_inconnu(type, contenu, longueur);
            break;
        }
        noter_attente(FIL_RECEPTION);
    }
    // Rien ne doit rester enfoncé sur ce poste après le départ de l'autre
    relacher_entrees_rejouees();
    if (liaison_falsifiee(poste.liaison))
        printf("ALERTE : message altéré, rejoué ou étranger à la session reçu de l'autre poste : liaison coupée\n");
    printf("Liaison avec l'autre poste terminée\n");
    publier_etat_liaison(LIAISON_TERMINEE, NULL);
    PostThreadMessageW(fil_principal, WM_QUIT, 0, 0);
    return 0;
}

// --- Capteurs : au-dessus d'un écran virtuel vide, sous la souris qui y est passée, il n'y a que le bureau ;
// Windows n'y fabrique alors aucun défilement à partir du pavé tactile (constaté à l'étape 2 au-dessus d'une fenêtre
// transparente à la souris), et l'interception n'a rien à envoyer à l'autre poste. Une fenêtre capteur, tout au fond,
// donne une cible au défilement. Elle n'est jamais activée, et l'inventaire ne montre pas les fenêtres de ce
// programme à l'autre poste. Les écrans virtuels n'étant pas physiques, personne ne la voit.

#define CLASSE_CAPTEUR L"PartageFenetresCapteur"
#define MAX_CAPTEURS 16
static HWND capteurs[MAX_CAPTEURS];
static int nb_capteurs = 0, capteurs_poses = 0;

static LRESULT CALLBACK procedure_capteur(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

static void poser_capteurs(void)
{
    WNDCLASSW classe = { .lpfnWndProc = procedure_capteur, .hInstance = GetModuleHandleW(NULL),
                         .hCursor = LoadCursorW(NULL, IDC_ARROW), .hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH),
                         .lpszClassName = CLASSE_CAPTEUR };
    RegisterClassW(&classe);
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels && nb_capteurs < MAX_CAPTEURS; i++) {
        Zone z = pos->zones_virtuelles[i];
        HWND capteur = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, CLASSE_CAPTEUR, L"", WS_POPUP, z.gauche,
                                       z.haut, largeur_zone(z), hauteur_zone(z), NULL, NULL, classe.hInstance, NULL);
        if (!capteur)
            continue;
        SetPropW(capteur, PROPRIETE_PAS_PLEIN_ECRAN, (HANDLE)1);
        SetWindowPos(capteur, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        capteurs[nb_capteurs++] = capteur;
    }
    capteurs_poses = 1;
}

// Fenêtre d'un programme, visible, qui a un capteur devant elle ; NULL s'il n'y en a pas. Sous les capteurs, il ne doit
// rester que le bureau et les barres des tâches. Le parcours est borné : si l'ordre des fenêtres change en route, il
// peut tourner en rond.
#define MAX_FENETRES_DU_FOND 2000
static HWND fenetre_sous_un_capteur(void)
{
    static const WCHAR *const CLASSES_DU_FOND[] = { CLASSE_CAPTEUR, L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd",
                                                    L"Progman", L"WorkerW" };
    int reste = MAX_FENETRES_DU_FOND;
    for (int i = 0; i < nb_capteurs; i++)
        for (HWND f = GetWindow(capteurs[i], GW_HWNDNEXT); f && reste-- > 0; f = GetWindow(f, GW_HWNDNEXT)) {
            WCHAR classe[64] = L"";
            if (!IsWindowVisible(f) || IsIconic(f) || !GetClassNameW(f, classe, (int)_countof(classe)))
                continue;
            int du_fond = 0;
            for (size_t k = 0; k < _countof(CLASSES_DU_FOND); k++)
                du_fond |= !wcscmp(classe, CLASSES_DU_FOND[k]);
            if (!du_fond)
                return f;
        }
    return NULL;
}

// Une fenêtre ouverte sans devenir active est rangée par Windows sous celle qui l'est : si c'est une barre des tâches
// (constaté sur A), elle naît sous les capteurs, qui prendraient les clics et la molette à sa place.
// Une fenêtre qui se remet toujours tout au fond n'est pas disputée à chaque tour : une fois par seconde au plus.
#define INTERVALLE_RABAISSEMENT_MS 1000
static void rabaisser_capteurs(void)
{
    static HWND derniere = NULL;
    static ULONGLONG dernier_rabaissement = 0;
    HWND dessous = fenetre_sous_un_capteur();
    ULONGLONG maintenant = GetTickCount64();
    if (!dessous || (dessous == derniere && maintenant - dernier_rabaissement < INTERVALLE_RABAISSEMENT_MS))
        return;
    derniere = dessous;
    dernier_rabaissement = maintenant;
    for (int i = 0; i < nb_capteurs; i++)
        SetWindowPos(capteurs[i], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void retirer_capteurs(void)
{
    for (int i = 0; i < nb_capteurs; i++)
        DestroyWindow(capteurs[i]);
    nb_capteurs = 0;
    capteurs_poses = 0;
}

// --- Surveillance des écrans virtuels, par le fil principal
//
// Windows peut les perdre à l'insu du partage : après une veille, quand le pilote ne reçoit plus son signal de vie, ou
// quand il s'arrête. Ils sont alors recréés à la même place, mais pas pendant une coupure de la liaison : l'autre poste
// n'est peut-être plus là. Une coupure qui dure les fait retirer. Dans les deux cas, ils reviennent à la reprise.

// Absences de suite avant d'agir, à raison d'une vérification toutes les 500 ms : un changement de disposition peut
// détacher un écran un court instant
#define ABSENCES_AVANT_RECREATION 4
// Des écrans qui ont tenu moins longtemps, ou qui n'ont pas pu être recréés, attendent de plus en plus longtemps :
// chaque création fait clignoter les écrans
#define TENUE_SAINE_ECRANS_MS 60000
#define ATTENTE_RECREATION_MIN_MS 5000
#define ATTENTE_RECREATION_MAX_MS 300000
// Tours de surveillance, toutes les 500 ms, entre deux lectures de l'état d'un pilote désactivé
#define TOURS_LECTURE_PILOTE_DESACTIVE 4

// travail_en_cours : fil des écrans lancé par la surveillance, pour les recréer ou, avec retrait_en_cours, les retirer
static int absences_ecrans, travail_en_cours, retrait_en_cours, recreer_a_la_reprise;
static DWORD attente_recreation_ms;
static ULONGLONG recreation_a, ecrans_prets_a;  // prochain essai (0 : aucun) ; instant de la dernière recréation

static void prevoir_recreation(void)
{
    recreation_a = GetTickCount64() + attente_recreation_ms;
    printf("SURVEILLANCE : écrans virtuels recréés dans %lu ms\n", attente_recreation_ms);
    attente_recreation_ms = attente_recreation_ms ? min(2 * attente_recreation_ms, ATTENTE_RECREATION_MAX_MS)
                                                  : ATTENTE_RECREATION_MIN_MS;
}

// --- Surveillance de la disposition, par le fil principal
//
// Un écran virtuel déplacé, ou changé de taille ou d'échelle, dans les paramètres de Windows ne montre plus l'écran de
// l'autre poste qu'il reproduit. Déplacé, sa nouvelle place est adoptée, et l'autre poste la suit ; sinon il est remis
// comme il était. Un écran réel changé est décrit de nouveau à l'autre poste. Relire les écrans prend quelques
// centièmes de milliseconde, et Windows n'annonce pas la fin d'un changement d'échelle : ils sont comparés à chaque
// tour.

// Tours de suite, toutes les 500 ms, où l'écart doit être le même avant d'agir : l'utilisateur a fini ses réglages
#define TOURS_AVANT_REMISE_EN_PLACE 6
// Écran réel ajouté ou retiré : plus long, car des écrans qui se rallument reviennent l'un après l'autre, et l'autre
// poste recrée ses écrans virtuels à chaque fois
#define TOURS_AVANT_AJOUT_OU_RETRAIT 20
// Déplacement validé par « Appliquer » dans les paramètres de Windows : pas d'autre geste à attendre
#define TOURS_AVANT_ADOPTION 2
// Après un démarrage, une veille, une recréation des écrans ou un changement fait par le partage, Windows peut rétablir
// une ancienne disposition que personne n'a demandée : pendant ce temps, aucune place n'est adoptée
#define DELAI_DE_MEFIANCE_MS 15000
// Entre deux tours de la surveillance : au-delà, le poste dormait, ou ses écrans n'étaient pas tous là
#define TROU_DE_SURVEILLANCE_MS 3000
// « Appliquer » recale parfois d'un pixel des écrans réels que l'utilisateur n'a pas touchés
#define RECALAGE_MAX_ECRANS_REELS 8
// Remises en place qui se suivent sans attendre ; au-delà, elles s'espacent, pour ne pas faire clignoter les écrans
// sans fin si Windows ou un autre programme défait chacune d'elles
#define REMISES_SANS_ATTENTE 3

static HANDLE fil_remise_en_place = NULL;
static DescriptionPoste ecart_vu;
static int tours_ecart, remises_de_suite, attente_jeu_notee;
static int regle_dans_windows;  // écart en cours fait dans la page des paramètres, ou par le panneau
static int suivi_a_annoncer;    // la place suivie vient de l'autre poste, qui attend MESSAGE_PLACEMENT_SUIVI
static DWORD attente_remise_ms;
static ULONGLONG prochaine_remise, derniere_remise, dernier_tour, confiance_a;

static int meme_geometrie(const DescriptionEcran *a, const DescriptionEcran *b)
{
    return a->x == b->x && a->y == b->y && a->largeur == b->largeur && a->hauteur == b->hauteur &&
           a->echelle == b->echelle;
}

static int memes_geometries(const DescriptionPoste *a, const DescriptionPoste *b)
{
    if (a->nb_ecrans != b->nb_ecrans)
        return 0;
    for (uint32_t i = 0; i < a->nb_ecrans; i++)
        if (!meme_geometrie(&a->ecrans[i], &b->ecrans[i]))
            return 0;
    return 1;
}

// Mêmes écrans réels, aux mêmes tailles et échelles, déplacés au plus de deplacement_max pixels sur chaque axe
static int memes_reels(const DescriptionPoste *a, const DescriptionPoste *b, int deplacement_max)
{
    if (a->nb_ecrans != b->nb_ecrans)
        return 0;
    for (uint32_t i = 0; i < a->nb_ecrans; i++) {
        const DescriptionEcran *e = &a->ecrans[i], *f = &b->ecrans[i];
        if (e->largeur != f->largeur || e->hauteur != f->hauteur || e->echelle != f->echelle ||
            abs(e->x - f->x) > deplacement_max || abs(e->y - f->y) > deplacement_max)
            return 0;
    }
    return 1;
}

// Mêmes écrans réels, à un recalage de Windows près
static int reels_inchanges(const DescriptionPoste *a, const DescriptionPoste *b)
{
    return memes_reels(a, b, RECALAGE_MAX_ECRANS_REELS);
}

// Écrans réels parmi ceux de lue, au rang qu'ils ont dans poste.local : l'autre poste reproduit chacun d'eux par rang.
// Renvoie 0 s'il en manque un, ou s'il y en a un de plus.
static int ranger_reels(const DescriptionPoste *lue, WCHAR noms[][TAILLE_NOM_ECRAN], int nb_virtuels,
                        DescriptionPoste *reels)
{
    memset(reels, 0, sizeof *reels);
    if (lue->nb_ecrans != poste.local.nb_ecrans + (uint32_t)nb_virtuels)
        return 0;
    for (uint32_t i = 0; i < poste.local.nb_ecrans; i++) {
        uint32_t j = 0;
        while (j < lue->nb_ecrans && wcscmp(noms[j], poste.noms_reels[i]) != 0)
            j++;
        if (j == lue->nb_ecrans)
            return 0;
        reels->ecrans[reels->nb_ecrans++] = lue->ecrans[j];
    }
    return 1;
}

// La fenêtre active est celle des paramètres de Windows
static int parametres_de_windows_devant(void)
{
    HWND devant = GetForegroundWindow();
    HWND contenu = devant ? FindWindowExW(devant, NULL, L"Windows.UI.Core.CoreWindow", NULL) : NULL;
    DWORD processus = 0;
    GetWindowThreadProcessId(contenu ? contenu : devant, &processus);
    HANDLE ouvert = processus ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus) : NULL;
    if (!ouvert)
        return 0;
    WCHAR chemin[MAX_PATH] = L"";
    DWORD taille = MAX_PATH;
    QueryFullProcessImageNameW(ouvert, 0, chemin, &taille);
    CloseHandle(ouvert);
    const WCHAR *nom = wcsrchr(chemin, L'\\');
    return nom && _wcsicmp(nom + 1, L"SystemSettings.exe") == 0;
}

// Nombre d'écrans virtuels qui ne sont pas à leur place ; 0 aussi s'il en manque un, ce que la surveillance de leur
// présence traite
static int compter_virtuels_deplaces(const DescriptionPoste *lue, WCHAR noms[][TAILLE_NOM_ECRAN],
                                    const DescriptionPoste *vise)
{
    int trouves = 0, deplaces = 0;
    for (int i = 0; i < poste.nb_virtuels; i++) {
        for (uint32_t j = 0; j < lue->nb_ecrans; j++) {
            if (wcscmp(noms[j], poste.noms_virtuels[i]) != 0)
                continue;
            trouves++;
            deplaces += !meme_geometrie(&lue->ecrans[j], &vise->ecrans[i]);
        }
    }
    return trouves == poste.nb_virtuels ? deplaces : 0;
}

static int virtuels_presents(const DescriptionPoste *lue, WCHAR noms[][TAILLE_NOM_ECRAN])
{
    int trouves = 0;
    for (int i = 0; i < poste.nb_virtuels; i++)
        for (uint32_t j = 0; j < lue->nb_ecrans; j++)
            trouves += wcscmp(noms[j], poste.noms_virtuels[i]) == 0;
    return trouves == poste.nb_virtuels;
}

// --- Barres des tâches : celles des écrans virtuels, posées par le Windows de ce poste, et celles des écrans reproduits
//
// La zone de travail de chaque écran virtuel est accordée à celle de l'écran reproduit (zone_de_travail.h). Le diagnostic
// dit si les barres diffèrent, et si l'écart est compensé. Une barre changée sur un écran réel est décrite de nouveau à
// l'autre poste.

// Tours de suite, toutes les 500 ms, avant de décrire une barre changée : l'Explorateur relancé retire puis repose les siennes
#define TOURS_AVANT_DE_DECRIRE_BARRES 6
// Et avant de signaler un désaccord : l'Explorateur met parfois plus de dix secondes à poser celles des écrans virtuels
#define TOURS_AVANT_DESACCORD 40
// Un autre programme peut défaire l'accord sans arrêt : au-delà de ce nombre de fois de suite, il est laissé un moment
#define ACCORDS_DE_SUITE_MAX 20
#define TENUE_SAINE_ACCORD_MS 60000
#define ATTENTE_APRES_RENONCEMENT_MS 300000

static volatile LONG accord_barres = BARRES_INCONNUES, barres_compensees;
// Tours de suite où une zone de travail diffère avant de dire l'écart non compensé : une correction en prend un ou deux
#define TOURS_AVANT_NON_COMPENSE 6
// Tours où la barre de Windows doit rester affichée avant de se passer des barres invisibles : l'Explorateur recalcule
// plusieurs fois les zones quand elle revient
#define TOURS_AVANT_BARRE_AFFICHEE 6
// Barres invisibles sans effet : l'Explorateur met jusqu'à deux secondes à en tenir compte
#define TOURS_AVANT_REDECLARATION 10
static int accords_de_suite, tours_non_accordes, tours_barre_affichee[MAX_ECRANS_VIRTUELS];
static volatile LONG nb_accords;
static ULONGLONG dernier_accord, reprise_des_accords;
static DescriptionPoste reserves_visees;
static AccordBarres desaccord_vu;
static int tours_desaccord, tours_barres;

AccordBarres accord_des_barres(int *compensees)
{
    if (compensees)
        *compensees = InterlockedCompareExchange(&barres_compensees, 0, 0) != 0;
    return (AccordBarres)InterlockedCompareExchange(&accord_barres, 0, 0);
}

int nb_accords_de_zones(void)
{
    return InterlockedCompareExchange(&nb_accords, 0, 0);
}

static void oublier_barres(void)
{
    InterlockedExchange(&accord_barres, BARRES_INCONNUES);
    InterlockedExchange(&barres_compensees, 0);
    retirer_barres_invisibles();
    tours_desaccord = tours_barres = tours_non_accordes = 0;
    memset(tours_barre_affichee, 0, sizeof tours_barre_affichee);
}

static void decrire_barres_changees(const DescriptionPoste *reels)
{
    static DescriptionPoste vues;
    if (memes_reserves(reels, &poste.local)) {
        tours_barres = 0;
        return;
    }
    if (!tours_barres || !memes_reserves(reels, &vues)) {
        vues = *reels;
        tours_barres = 1;
        return;
    }
    if (++tours_barres < TOURS_AVANT_DE_DECRIRE_BARRES)
        return;
    tours_barres = 0;
    poste.local = *reels;
    afficher_description("Barres des tâches de ce poste changées, décrites de nouveau à l'autre poste", &poste.local);
    uint8_t description[512];
    size_t taille = serialiser_description_poste(&poste.local, description, sizeof description);
    // Pendant une coupure, la reprise de la liaison l'enverra
    if (taille)
        envoyer_message(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, description, (uint32_t)taille);
}

static int memes_bords(const DescriptionEcran *a, const DescriptionEcran *b)
{
    ComparaisonReserves c = comparer_reserves(a, b);
    return !c.manque && !c.exces;
}

static void publier_accord(AccordBarres pire)
{
    static const char *const NOMS[NB_ACCORDS_BARRES] = { "inconnues", "accordées", "de tailles différentes",
                                                          "sur d'autres bords", "d'un seul côté" };
    if (pire == accord_des_barres(NULL)) {
        tours_desaccord = 0;
        return;
    }
    if (pire != desaccord_vu)
        tours_desaccord = 0;
    desaccord_vu = pire;
    if (++tours_desaccord < TOURS_AVANT_DESACCORD && pire != BARRES_ACCORDEES)
        return;
    tours_desaccord = 0;
    InterlockedExchange(&accord_barres, pire);
    printf("Barres des tâches des écrans virtuels et des écrans reproduits : %s\n", NOMS[pire]);
}

// Renvoie 0 si l'accord est laissé pour un moment
static int accord_permis(ULONGLONG maintenant)
{
    if (maintenant < reprise_des_accords)
        return 0;
    if (maintenant - dernier_accord >= TENUE_SAINE_ACCORD_MS)
        accords_de_suite = 0;
    dernier_accord = maintenant;
    if (++accords_de_suite <= ACCORDS_DE_SUITE_MAX)
        return 1;
    accords_de_suite = 0;
    reprise_des_accords = maintenant + ATTENTE_APRES_RENONCEMENT_MS;
    printf("Zones de travail des écrans virtuels défaites sans arrêt : laissées pendant %d s\n",
           ATTENTE_APRES_RENONCEMENT_MS / 1000);
    return 0;
}

// Une barre masquée automatiquement l'est sur tous les écrans du poste, et ne réserve rien sur l'écran principal
static int barre_du_poste_masquee(const DescriptionPoste *reels)
{
    for (uint32_t i = 0; i < reels->nb_ecrans; i++) {
        const DescriptionEcran *e = &reels->ecrans[i];
        if (e->principal)
            return !e->reserve_gauche && !e->reserve_haut && !e->reserve_droite && !e->reserve_bas;
    }
    return 0;
}

static void accorder_barres_des_virtuels(const DescriptionPoste *lue, WCHAR noms[][TAILLE_NOM_ECRAN],
                                         const DescriptionPoste *reels)
{
    const DescriptionPoste *vise = &positions()->distant_place;
    // Autre place voulue : le renoncement ne valait que pour la précédente
    if (!memes_reserves(vise, &reserves_visees)) {
        reserves_visees = *vise;
        accords_de_suite = 0;
        reprise_des_accords = 0;
    }
    AccordBarres pire = BARRES_ACCORDEES;
    int en_place = 1, permis = -1, masquee = barre_du_poste_masquee(reels);
    DescriptionEcran vus[MAX_ECRANS_VIRTUELS];
    int nb_vus = 0;
    for (int i = 0; i < poste.nb_virtuels; i++) {
        uint32_t j = 0;
        while (j < lue->nb_ecrans && wcscmp(noms[j], poste.noms_virtuels[i]) != 0)
            j++;
        if (j == lue->nb_ecrans)
            continue;
        const DescriptionEcran *vu = &lue->ecrans[j], *voulu = &vise->ecrans[i];
        DescriptionEcran de_windows;
        if (nb_vus < MAX_ECRANS_VIRTUELS)
            vus[nb_vus++] = *vu;
        lire_barre_de_windows(vu, &de_windows);
        if (masquee)
            de_windows.reserve_gauche = de_windows.reserve_haut = de_windows.reserve_droite = de_windows.reserve_bas = 0;
        pire = max(pire, comparer_barres(voulu, &de_windows));
        int affichee = de_windows.reserve_gauche || de_windows.reserve_haut || de_windows.reserve_droite ||
                       de_windows.reserve_bas;
        tours_barre_affichee[i] = affichee ? min(tours_barre_affichee[i] + 1, TOURS_AVANT_BARRE_AFFICHEE) : 0;
        affichee = tours_barre_affichee[i] == TOURS_AVANT_BARRE_AFFICHEE;
        // Sur une même machine, ces écrans sont ceux de l'autre partage aussi
        if (!poste.meme_machine && (affichee || !tours_barre_affichee[i]))
            demander_barres_invisibles(i, vu, affichee ? NULL : voulu);
        if (memes_bords(vu, voulu))
            continue;
        en_place = 0;
        // Les barres invisibles font effet en quelques tours ; sinon elles sont déclarées de nouveau. Écrire la zone ne servirait
        // à rien : barre masquée, l'Explorateur la défait aussitôt.
        if (!affichee) {
            if (!poste.meme_machine && !tours_barre_affichee[i] &&
                tours_non_accordes % TOURS_AVANT_REDECLARATION == TOURS_AVANT_REDECLARATION - 1) {
                printf("Barres invisibles de l'écran virtuel %d sans effet : déclarées de nouveau\n", i + 1);
                redeclarer_barres_invisibles(i);
            }
            continue;
        }
        if (permis < 0)
            permis = !poste.meme_machine && accord_permis(GetTickCount64());
        if (permis) {
            InterlockedIncrement(&nb_accords);
            demander_zone_de_travail(i, vu, voulu);
            printf("Zone de travail de %ls accordée à celle de l'autre poste : réserves [%u,%u,%u,%u] au lieu de "
                   "[%u,%u,%u,%u]\n", poste.noms_virtuels[i], voulu->reserve_gauche, voulu->reserve_haut,
                   voulu->reserve_droite, voulu->reserve_bas, vu->reserve_gauche, vu->reserve_haut, vu->reserve_droite,
                   vu->reserve_bas);
        }
    }
    if (!poste.meme_machine)
        demander_barres_traversables(vus, nb_vus);
    tours_non_accordes = en_place ? 0 : tours_non_accordes + 1;
    if (en_place || tours_non_accordes >= TOURS_AVANT_NON_COMPENSE)
        InterlockedExchange(&barres_compensees, en_place);
    publier_accord(pire);
}

// L'autre poste n'a changé que ses barres : ses écrans et leur place restent, rien n'est à déplacer
static void prendre_barres_de_l_autre(void)
{
    Positions nouvelles = *positions();
    for (uint32_t i = 0; i < nouvelles.distant_place.nb_ecrans; i++) {
        DescriptionEcran *e = &nouvelles.distant_place.ecrans[i];
        const DescriptionEcran *d = &poste.distant.ecrans[i];
        e->reserve_gauche = d->reserve_gauche;
        e->reserve_haut = d->reserve_haut;
        e->reserve_droite = d->reserve_droite;
        e->reserve_bas = d->reserve_bas;
    }
    publier_positions(&nouvelles);
}

// À appeler aussitôt les nouvelles positions publiées : d'ici là, chaque poste a pu lire les fenêtres de l'autre avec
// une place qui n'était plus la sienne
static void renvoyer_apres_changement(void)
{
    remettre_a_niveau();
    renvoyer_zones_miroirs();
    if (suivi_a_annoncer)
        envoyer_message(poste.liaison, MESSAGE_PLACEMENT_SUIVI, NULL, 0);
}

// Disposition laissée par Windows après une remise en place qu'il a refusée en partie : il a déplacé lui-même des
// écrans virtuels. Écrite par le fil de la remise, lue par le fil principal une fois ce fil fini.
static DescriptionPoste reponse_de_windows;
static int reponse_notee;

// parametre : NULL pour la place en vigueur, ou les positions allouées d'une nouvelle place, publiées dès que Windows a
// déplacé les écrans
static DWORD WINAPI remettre_en_place(LPVOID parametre)
{
    Positions *nouvelles = parametre;
    const DescriptionPoste *vise = nouvelles ? &nouvelles->distant_place : &positions()->distant_place;
    DescriptionPoste lue;
    WCHAR noms[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];
    decrire_ecrans(&lue, 1, noms);
    LONG code = 0;
    if (compter_virtuels_deplaces(&lue, noms, vise)) {
        LONG resultats[MAX_ECRANS_VIRTUELS];
        code = appliquer_disposition(poste.nb_virtuels, poste.noms_virtuels, vise->ecrans, resultats);
        for (int i = 0; i < poste.nb_virtuels; i++)
            definir_echelle(poste.noms_virtuels[i], vise->ecrans[i].echelle);
    }
    if (nouvelles) {
        publier_positions(nouvelles);
        renvoyer_apres_changement();
    }
    // Windows peut rétablir après coup une disposition mémorisée : seule la disposition relue plus tard fait foi
    Sleep(2000);
    decrire_ecrans(&lue, 1, noms);
    int deplaces = compter_virtuels_deplaces(&lue, noms, vise);
    reponse_notee = deplaces != 0;
    if (deplaces)
        reponse_de_windows = lue;
    printf("Écrans virtuels %s : %s (code %ld, %d encore déplacé(s))\n",
           nouvelles ? "à leur nouvelle place" : "remis à leur place", deplaces ? "INCOMPLET" : "terminé", code, deplaces);
    free(nouvelles);
    return 0;
}

// --- Nouvelle place de l'autre poste, ou écrans changés, sans couper la liaison
//
// Chaque message part dans le repère de son émetteur, et le destinataire le convertit avec sa propre place : les deux
// postes n'ont pas à changer au même instant. Une fois d'accord, ils renvoient l'état de leurs fenêtres.

// Un écran virtuel ne propose que la résolution de sa création et quelques autres
static int resolutions_proposees(const DescriptionPoste *vise)
{
    const DescriptionPoste *actuels = &positions()->distant_place;
    if ((int)vise->nb_ecrans != poste.nb_virtuels) {
        printf("  %u écran(s) sur l'autre poste, %d auparavant : écrans virtuels recréés\n", vise->nb_ecrans,
               poste.nb_virtuels);
        return 0;
    }
    for (int i = 0; i < poste.nb_virtuels; i++) {
        const DescriptionEcran *e = &vise->ecrans[i], *a = &actuels->ecrans[i];
        if ((e->largeur != a->largeur || e->hauteur != a->hauteur) &&
            !mode_disponible(poste.noms_virtuels[i], e->largeur, e->hauteur)) {
            printf("  %ls ne propose pas la résolution %ux%u : écrans virtuels recréés\n", poste.noms_virtuels[i],
                   e->largeur, e->hauteur);
            return 0;
        }
    }
    return 1;
}

// D'après poste.local, poste.distant et poste.place_de_l_autre. recu : le changement vient de l'autre poste, qui attend
// une réponse. Renvoie 1 si une remise en place est en cours.
static int suivre_positions(int recu)
{
    Positions *nouvelles = malloc(sizeof *nouvelles);
    if (!nouvelles)
        return 0;
    annoncer_place();
    calculer_positions(nouvelles);
    suivi_a_annoncer = recu;
    if (!resolutions_proposees(&nouvelles->distant_place)) {
        noter_fenetres_a_rendre(nouvelles);
        InterlockedExchange(&poste.virtuels_prets, 0);
        retirer_capteurs();
        retirer_barres_invisibles();
        publier_positions(nouvelles);
        free(nouvelles);
        renvoyer_apres_changement();
        poste.virtuels_repris = 0;
        attente_recreation_ms = 0;
        prevoir_recreation();
        return 0;
    }
    nouvelles->nb_virtuels = poste.nb_virtuels;
    for (int i = 0; i < poste.nb_virtuels; i++) {
        nouvelles->zones_virtuelles[i] = zone_d_ecran(&nouvelles->distant_place.ecrans[i]);
        nouvelles->echelles_virtuelles[i] = nouvelles->distant_place.ecrans[i].echelle;
    }
    englober_ecrans_virtuels(nouvelles);
    retirer_barres_invisibles();
    fil_remise_en_place = CreateThread(NULL, 0, remettre_en_place, nouvelles, 0, NULL);
    return fil_remise_en_place != NULL;
}

static void prendre_place(const ReglagePlacement *place)
{
    changer_reglage(place);
    poste.place_de_l_autre = *place;
    poste.autre_a_droite = place->cote == COTE_DROITE;
}

#define TAILLE_MAX_DESCRIPTION 512

// Les écrans réels de ce poste deviennent reels. Renvoie la taille de leur description, écrite pour l'autre poste dans
// description, ou 0.
static size_t prendre_ecrans_reels(const DescriptionPoste *reels, uint8_t description[TAILLE_MAX_DESCRIPTION])
{
    poste.local = *reels;
    oublier_disposition();
    afficher_description("Écrans de ce poste changés, décrits de nouveau à l'autre poste", &poste.local);
    return serialiser_description_poste(&poste.local, description, TAILLE_MAX_DESCRIPTION);
}

// Place choisie ici : retenue, et envoyée à l'autre poste. reels, s'il est donné : les écrans réels changés avec elle,
// dans le même message, pour que l'autre poste suive les deux d'un coup.
static void envoyer_place(ReglagePlacement *place, const DescriptionPoste *reels)
{
    uint8_t message[TAILLE_PLACEMENT + TAILLE_MAX_DESCRIPTION];
    size_t taille_ecrans = reels ? prendre_ecrans_reels(reels, message + TAILLE_PLACEMENT) : 0;
    // Plus récente que le réglage en vigueur, même si l'horloge de l'autre poste avance
    place->date = max((uint64_t)time(NULL), poste.placement.date + 1);
    InterlockedIncrement(&poste.compteurs.places_adoptees);
    ecrire_placement(place, message);
    envoyer_message(poste.liaison, MESSAGE_PLACEMENT, message, (uint32_t)(TAILLE_PLACEMENT + taille_ecrans));
    prendre_place(place);
}

// Placement libre : quand les écrans réels changent, Windows garde l'ensemble d'un seul tenant et déplace au besoin les
// écrans virtuels (tout le repère, si l'écran principal n'est plus le même). La place où il a mis celui qui reproduit
// l'écran principal de l'autre poste donne le nouveau décalage. Renvoie 0 si rien n'est à changer.
static int place_donnee_par_windows(const DescriptionPoste *lue, WCHAR noms[][TAILLE_NOM_ECRAN], ReglagePlacement *place)
{
    *place = poste.place_de_l_autre;
    if (place->cote != COTE_LIBRE)
        return 0;
    for (int i = 0; i < poste.nb_virtuels; i++) {
        if (!poste.distant.ecrans[i].principal)
            continue;
        for (uint32_t j = 0; j < lue->nb_ecrans; j++) {
            if (wcscmp(noms[j], poste.noms_virtuels[i]) != 0)
                continue;
            place->decalage_x = lue->ecrans[j].x - poste.distant.ecrans[i].x;
            place->decalage_y = lue->ecrans[j].y - poste.distant.ecrans[i].y;
            return !memes_placements(place, &poste.place_de_l_autre);
        }
    }
    return 0;
}

// Les écrans réels de ce poste ont changé : l'autre poste les reproduit, et garde sa place par rapport à eux. lue, noms :
// tous les écrans relevés en même temps.
static int suivre_ecrans_reels(const DescriptionPoste *reels, const DescriptionPoste *lue,
                               WCHAR noms[][TAILLE_NOM_ECRAN])
{
    ReglagePlacement place;
    if (place_donnee_par_windows(lue, noms, &place)) {
        printf("Écrans de ce poste changés : l'autre poste reste où Windows l'a mis\n");
        envoyer_place(&place, reels);
        return suivre_positions(0);
    }
    uint8_t description[TAILLE_MAX_DESCRIPTION];
    size_t taille = prendre_ecrans_reels(reels, description);
    if (taille)
        envoyer_message(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, description, (uint32_t)taille);
    return suivre_positions(0);
}

// Écrans et place reçus de l'autre poste, notés d'un coup, sans les suivre : un placement libre ne vaut qu'avec les
// écrans qui l'accompagnent. Renvoie 1 si quelque chose a changé ; *place_suivie : la place vient de l'autre poste.
static int noter_changements_recus(int *place_suivie)
{
    DescriptionPoste *recus;
    ReglagePlacement *recue, retenue;
    prendre_changements(&recue, &recus);
    int change = 0;
    *place_suivie = 0;
    if (recus) {
        int barres_seules = memes_geometries(recus, &poste.distant) &&
                            positions()->distant_place.nb_ecrans == recus->nb_ecrans;
        poste.distant = *recus;
        free(recus);
        afficher_description(barres_seules ? "Barres des tâches de l'autre poste changées"
                                           : "Écrans de l'autre poste changés, dans son repère", &poste.distant);
        if (barres_seules)
            prendre_barres_de_l_autre();
        change = !barres_seules;
    }
    if (recue) {
        int premier = vient_en_premier(poste.nom, poste.nom_de_l_autre, poste.ecoute);
        PlacementChoisi choisi = choisir_placement(premier, &poste.placement, recue, &retenue);
        free(recue);
        if (choisi == PLACEMENT_DE_L_AUTRE && !memes_placements(&retenue, &poste.place_de_l_autre)) {
            printf("Écrans déplacés sur l'autre poste : ce poste les suit\n");
            prendre_place(&retenue);
            change = *place_suivie = 1;
        }
    }
    return change;
}

// Les mêmes, suivis d'un coup
static int suivre_changements_recus(void)
{
    int place_suivie;
    return noter_changements_recus(&place_suivie) && suivre_positions(1);
}

// Un écran virtuel a été déplacé : tous ceux de l'autre poste le suivent, en bloc ou librement. reels : les écrans
// réels relevés ; s'ils ont bougé eux aussi, l'utilisateur les a réarrangés avec les écrans virtuels, et ils deviennent
// ceux de ce poste. Renvoie 0 si rien n'est nouveau : c'est le cas si les écrans ont été posés sans se toucher, ou ont
// seulement changé d'échelle.
static int adopter_place(const DescriptionPoste *lue, WCHAR noms[][TAILLE_NOM_ECRAN], const DescriptionPoste *reels)
{
    const DescriptionPoste *vise = &positions()->distant_place;
    int reels_deplaces = !memes_geometries(reels, &poste.local);
    for (int i = 0; i < poste.nb_virtuels; i++) {
        for (uint32_t j = 0; j < lue->nb_ecrans; j++) {
            const DescriptionEcran *e = &lue->ecrans[j];
            if (wcscmp(noms[j], poste.noms_virtuels[i]) != 0 || (e->x == vise->ecrans[i].x && e->y == vise->ecrans[i].y))
                continue;
            ReglagePlacement place;
            deduire_placement(reels, &poste.distant, e->x - poste.distant.ecrans[i].x,
                              e->y - poste.distant.ecrans[i].y, poste.place_de_l_autre.cote, &place);
            int place_nouvelle = !memes_placements(&place, &poste.place_de_l_autre);
            if (!place_nouvelle && !reels_deplaces)
                return 0;
            if (place_nouvelle) {
                printf("Écran virtuel déplacé en (%d,%d) : place adoptée\n", e->x, e->y);
                envoyer_place(&place, reels_deplaces ? reels : NULL);
            } else {
                uint8_t description[TAILLE_MAX_DESCRIPTION];
                size_t taille_ecrans = prendre_ecrans_reels(reels, description);
                if (taille_ecrans)
                    envoyer_message(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, description, (uint32_t)taille_ecrans);
            }
            return suivre_positions(0);
        }
    }
    return 0;
}

// Écrans tous en place : la disposition est retenue pour la prochaine connexion, une fois stable. Windows peut encore
// déplacer les écrans réels peu après l'arrivée des écrans virtuels.
#define TOURS_AVANT_DE_RETENIR 20
static void retenir_ecrans_reels(int *tours)
{
    disposition_prevue = 0;
    if (poste.meme_machine || ++*tours != TOURS_AVANT_DE_RETENIR || !disposition_memorisee())
        return;
    static DispositionRetenue nouvelle;
    retenir_disposition(&poste.local, poste.noms_reels, &nouvelle);
    if (memcmp(&nouvelle, &disposition, sizeof nouvelle) == 0)
        return;
    disposition = nouvelle;
    if (!enregistrer_donnee(&rangement, FICHIER_DISPOSITION, &disposition, sizeof disposition))
        printf("Disposition des écrans de ce poste impossible à enregistrer\n");
}

// Renvoie 1 si une remise en place est en cours : les écrans ne doivent pas être recréés en même temps
static int surveiller_disposition(void)
{
    static int tours_stables;
    if (fil_remise_en_place) {
        if (WaitForSingleObject(fil_remise_en_place, 0) != WAIT_OBJECT_0)
            return 1;
        CloseHandle(fil_remise_en_place);
        fil_remise_en_place = NULL;
        derniere_remise = dernier_tour = GetTickCount64();
        confiance_a = derniere_remise + DELAI_DE_MEFIANCE_MS;
        tours_ecart = 0;
        retirer_capteurs();
    }
    DWORD session = 0;
    if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &session) || session != WTSGetActiveConsoleSessionId()) {
        tours_stables = 0;
        oublier_barres();
        return 0;
    }
    if (suivre_changements_recus())
        return 1;
    if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0))
        return 0;
    DescriptionPoste lue, reels;
    WCHAR noms[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];
    ULONGLONG maintenant = GetTickCount64();
    decrire_ecrans(&lue, 1, noms);
    int reels_connus = ranger_reels(&lue, noms, poste.nb_virtuels, &reels);
    if (maintenant - dernier_tour >= TROU_DE_SURVEILLANCE_MS)
        confiance_a = maintenant + DELAI_DE_MEFIANCE_MS;
    if (reels_connus)
        dernier_tour = maintenant;
    int reels_changes = reels_connus && !memes_geometries(&reels, &poste.local);
    int ajout_ou_retrait =
        !reels_connus && lue.nb_ecrans > (uint32_t)poste.nb_virtuels && virtuels_presents(&lue, noms);
    if (!reels_changes && !ajout_ou_retrait &&
        !compter_virtuels_deplaces(&lue, noms, &positions()->distant_place)) {
        tours_ecart = attente_jeu_notee = 0;
        if (reels_connus) {
            retenir_ecrans_reels(&tours_stables);
            decrire_barres_changees(&reels);
            accorder_barres_des_virtuels(&lue, noms, &reels);
        }
        if (remises_de_suite && maintenant - derniere_remise >= TENUE_SAINE_ECRANS_MS) {
            remises_de_suite = 0;
            attente_remise_ms = 0;
        }
        return 0;
    }
    tours_stables = 0;
    retirer_barres_invisibles();
    // Pendant un geste, l'utilisateur déplace peut-être encore les écrans
    if (!tours_ecart)
        regle_dans_windows = 0;
    regle_dans_windows |= parametres_de_windows_devant() || place_vient_du_panneau();
    if (!tours_ecart || !memes_geometries(&lue, &ecart_vu) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
        (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
        ecart_vu = lue;
        tours_ecart = 1;
        return 0;
    }
    tours_ecart++;
    // Écrans restés là où Windows les a mis en refusant une remise en place : ce n'est pas un choix de l'utilisateur,
    // même la page des paramètres devant. L'adopter l'enverrait à l'autre poste, qui le suivrait, et ainsi de suite.
    int reponse = reponse_notee && memes_geometries(&lue, &reponse_de_windows);
    // Dans la page des paramètres ou par le panneau, l'utilisateur peut aussi déplacer les écrans réels parmi les écrans virtuels.
    // Ailleurs, un écran réel qui bouge est un changement de ce poste, que l'autre suit en gardant sa place.
    int reels_admis = regle_dans_windows ? memes_reels(&reels, &poste.local, INT_MAX)
                                         : reels_inchanges(&reels, &poste.local);
    int adoptable = !reponse && reels_connus && reels_admis &&
                    (regle_dans_windows ? tours_ecart >= TOURS_AVANT_ADOPTION
                                        : tours_ecart >= TOURS_AVANT_REMISE_EN_PLACE && maintenant >= confiance_a);
    if (adoptable && disposition_memorisee() && adopter_place(&lue, noms, &reels))
        return 1;
    if (tours_ecart < TOURS_AVANT_REMISE_EN_PLACE || maintenant < prochaine_remise)
        return 0;
    if (!reels_connus && (!ajout_ou_retrait || tours_ecart < TOURS_AVANT_AJOUT_OU_RETRAIT))
        return 0;
    // Windows déplace lui-même les écrans virtuels voisins d'un écran réel qui change
    if (reels_changes || ajout_ou_retrait) {
        if (disposition_memorisee()) {
            if (ajout_ou_retrait)
                decrire_ecrans(&reels, 0, poste.noms_reels);
            return suivre_ecrans_reels(&reels, &lue, noms);
        }
        if (!attente_jeu_notee)
            printf("SURVEILLANCE : résolution temporaire d'un écran de ce poste, pas suivie\n");
        attente_jeu_notee = 1;
        return 0;
    }
    if (++remises_de_suite >= REMISES_SANS_ATTENTE)
        attente_remise_ms = attente_remise_ms ? min(2 * attente_remise_ms, ATTENTE_RECREATION_MAX_MS)
                                              : ATTENTE_RECREATION_MIN_MS;
    prochaine_remise = maintenant + attente_remise_ms;
    printf("SURVEILLANCE : écran(s) virtuel(s) déplacé(s) ou modifié(s), remis à leur place\n");
    fil_remise_en_place = CreateThread(NULL, 0, remettre_en_place, NULL, 0, NULL);
    return fil_remise_en_place != NULL;
}

// À l'arrivée des écrans virtuels, Windows rend la disposition mémorisée pour cet ensemble d'écrans, où l'écran principal
// peut être un autre que juste avant : la place calculée avec les écrans réels d'avant est alors refusée. Après un échec,
// ils sont relus et décrits de nouveau à l'autre poste, et la place recalculée. Renvoie 1 s'ils ont changé.
static int relire_ecrans_reels(void)
{
    DescriptionPoste lue, reels;
    WCHAR noms[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];
    decrire_ecrans(&lue, 1, noms);
    // Prévision faite pour des écrans virtuels qui ne sont pas venus : l'autre poste doit connaître la place du moment
    int sans_virtuels = disposition_prevue && !compter_surfaces_virtuelles();
    int connus = ranger_reels(&lue, noms, sans_virtuels ? 0 : poste.nb_virtuels, &reels);
    disposition_prevue = 0;
    if (!connus || memes_geometries(&reels, &poste.local))
        return 0;
    uint8_t description[TAILLE_MAX_DESCRIPTION];
    size_t taille = prendre_ecrans_reels(&reels, description);
    if (taille)
        envoyer_message(poste.liaison, MESSAGE_DESCRIPTION_ECRANS, description, (uint32_t)taille);
    annoncer_place();
    Positions nouvelles;
    calculer_positions(&nouvelles);
    publier_positions(&nouvelles);
    return 1;
}

static void surveiller_ecrans_virtuels(void)
{
    if (surveiller_disposition() || !fil_ecrans_virtuels)
        return;
    ULONGLONG maintenant = GetTickCount64();
    if (travail_en_cours) {
        if (WaitForSingleObject(fil_ecrans_virtuels, 0) != WAIT_OBJECT_0)
            return;
        travail_en_cours = 0;
        if (retrait_en_cours) {
            retrait_en_cours = 0;
            return;
        }
        ecrans_prets_a = maintenant;
        if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) && !poste.virtuels_repris) {
            if (relire_ecrans_reels())
                attente_recreation_ms = 0;
            prevoir_recreation();
        }
        return;
    }
    // Les écrans repris au partage en mode essai sont à lui
    if (poste.virtuels_repris)
        return;
    int coupee = InterlockedCompareExchange64(&coupure_depuis, 0, 0) != 0;
    if (coupee) {
        // Une recréation prévue avant la coupure attend la reprise
        if (recreation_a) {
            recreation_a = 0;
            recreer_a_la_reprise = 1;
            printf("SURVEILLANCE : liaison coupée, écrans virtuels recréés à la reprise\n");
        }
        if (InterlockedCompareExchange(&coupure_longue, 0, 0) && InterlockedExchange(&poste.virtuels_prets, 0)) {
            retirer_capteurs();
            retirer_barres_invisibles();
            recreer_a_la_reprise = 1;
            CloseHandle(fil_ecrans_virtuels);
            fil_ecrans_virtuels = CreateThread(NULL, 0, retirer_ecrans_coupure, NULL, 0, NULL);
            travail_en_cours = retrait_en_cours = fil_ecrans_virtuels != NULL;
            return;
        }
        if (recreer_a_la_reprise)
            return;
    } else if (recreer_a_la_reprise) {
        recreer_a_la_reprise = 0;
        attente_recreation_ms = 0;
        prevoir_recreation();
        return;
    }
    // Sans écrans virtuels, la surveillance de la disposition ne suit pas les changements reçus de l'autre poste : ils
    // servent à les recréer, aussitôt, car une création qui a échoué faute de les connaître peut alors réussir
    int place_suivie;
    if (recreation_a && noter_changements_recus(&place_suivie)) {
        annoncer_place();
        Positions nouvelles;
        calculer_positions(&nouvelles);
        publier_positions(&nouvelles);
        if (place_suivie)
            envoyer_message(poste.liaison, MESSAGE_PLACEMENT_SUIVI, NULL, 0);
        attente_recreation_ms = 0;
        prevoir_recreation();
    }
    if (recreation_a && pilote_desactive && prendre_demande_reactivation()) {
        pilote_desactive = 0;
        reactiver_pilote = 1;
        attente_recreation_ms = 0;
        prevoir_recreation();
    }
    // Pilote réactivé par l'utilisateur dans Windows : les écrans reviennent sans attendre le prochain essai
    static int tours_desactive;
    if (recreation_a && pilote_desactive && ++tours_desactive >= TOURS_LECTURE_PILOTE_DESACTIVE) {
        tours_desactive = 0;
        if (!pilote_ecran_desactive()) {
            pilote_desactive = 0;
            attente_recreation_ms = 0;
            prevoir_recreation();
        }
    }
    if (recreation_a) {
        if (maintenant < recreation_a)
            return;
        recreation_a = 0;
        InterlockedExchange(&poste.virtuels_impossibles, 0);
        CloseHandle(fil_ecrans_virtuels);
        fil_ecrans_virtuels = CreateThread(NULL, 0, creer_ecrans_virtuels, (LPVOID)1, 0, NULL);
        travail_en_cours = fil_ecrans_virtuels != NULL;
        return;
    }
    // Une session qui n'est pas à l'écran ne voit pas les écrans du poste
    DWORD session = 0;
    if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &session) || session != WTSGetActiveConsoleSessionId())
        return;
    int presents = compter_surfaces_virtuelles();
    if (presents >= poste.nb_virtuels) {
        absences_ecrans = 0;
        return;
    }
    if (++absences_ecrans < ABSENCES_AVANT_RECREATION)
        return;
    absences_ecrans = 0;
    printf("SURVEILLANCE : %d écran(s) virtuel(s) sur %d présents dans Windows\n", presents, poste.nb_virtuels);
    InterlockedExchange(&poste.virtuels_prets, 0);
    retirer_capteurs();
    retirer_barres_invisibles();
    if (maintenant - ecrans_prets_a >= TENUE_SAINE_ECRANS_MS) {
        attente_recreation_ms = 0;
        relances_pilote = 0;
    }
    if (coupee) {
        recreer_a_la_reprise = 1;
        printf("SURVEILLANCE : liaison coupée, écrans virtuels recréés à la reprise\n");
        return;
    }
    prevoir_recreation();
}

// --- Fil principal

static LRESULT CALLBACK procedure_pilotage(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == MESSAGE_RECU) {
        appliquer_messages_recus();
        noter_etape(FIL_PRINCIPAL, "attente des messages");
        return 0;
    }
    if (message == MESSAGE_ACTIVER_ORIGINE) {
        activer_origine_du_miroir((HWND)wparam);
        return 0;
    }
    if (message == MESSAGE_ACTIVER_MIROIR) {
        POINT point = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        activer_miroir_sous_le_point(point);
        return 0;
    }
    if (message == MESSAGE_SUIVRE_PLACE) {
        surveiller_disposition();
        return 0;
    }
    if (message == MESSAGE_VERIFIER_CHEMIN) {
        SetTimer(fenetre, MINUTEUR_CHEMIN, DELAI_VERIFICATION_CHEMIN_MS, NULL);
        return 0;
    }
    if (message == WM_TIMER) {
        if (wparam == MINUTEUR_CHEMIN) {
            KillTimer(fenetre, MINUTEUR_CHEMIN);
            verifier_chemin();
        }
        else if (wparam == MINUTEUR_CURSEUR) {
            vider_traces_clavier();
            envoyer_curseur();
            aligner_cibles();
            // Sur une seule machine, les écrans virtuels sont ceux où l'autre rôle a ses fenêtres : pas de capteur
            if (!capteurs_poses && !poste.meme_machine && InterlockedCompareExchange(&poste.virtuels_prets, 0, 0))
                poser_capteurs();
            rabaisser_capteurs();
        }
        else if (wparam == MINUTEUR_SURVEILLANCE) {
            noter_etape(FIL_PRINCIPAL, "attente des messages");
            annoncer_affichage(0);
            surveiller_cibles();
            surveiller_ecrans_virtuels();
        }
        else if (poste.minuteur)
            poste.minuteur(wparam);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

static DWORD WINAPI attendre_trou_noir(LPVOID parametre)
{
    HANDLE evenement = parametre;
    while (WaitForSingleObject(evenement, INFINITE) == WAIT_OBJECT_0) {
        printf("Essai : trou noir de %lu ms\n", poste.trou_noir_ms);
        simuler_trou_noir(poste.liaison, poste.trou_noir_ms);
    }
    return 0;
}

static void demarrer_reception(void)
{
    const EchangeLocal mises_a_jour = mises_a_jour_d_ici();
    demarrer_mise_a_jour_en_session(poste.liaison, &mises_a_jour, &fiche_de_l_autre, poste.mise_a_jour_recue,
                                    &(AccordAutomatique){ .voulue = poste.mises_a_jour_automatiques });
    fil_reception = CreateThread(NULL, 0, recevoir, NULL, 0, NULL);
    if (poste.trou_noir_ms) {
        HANDLE evenement = CreateEventW(NULL, FALSE, FALSE, NOM_EVENEMENT_TROU_NOIR);
        if (evenement)
            CloseHandle(CreateThread(NULL, 0, attendre_trou_noir, evenement, 0, NULL));
    }
}

// La liste est refaite à chaque entrée d'un même glisser sur l'autre poste : un seul avis. Un seul fil fait les listes.
#define REPOS_NON_DONNE_MS 10000
static void publier_non_donne(const char *chemin, RefusDeDon refus)
{
    static char dernier[MAX_PATH * 3];
    static ULONGLONG derniere_fois;
    const ULONGLONG maintenant = GetTickCount64();
    const int redite = !strcmp(chemin, dernier) && maintenant - derniere_fois < REPOS_NON_DONNE_MS;
    derniere_fois = maintenant;
    if (redite)
        return;
    strncpy_s(dernier, sizeof dernier, chemin, _TRUNCATE);
    publier_fichier_non_renvoye(chemin, (uint32_t)refus, GESTE_DONNER);
}

int demarrer_poste(HINSTANCE instance)
{
    if (poste.liaison_seule) {
        surveiller_silence(poste.liaison, DELAI_SILENCE_MS);
        entretenir_presence(poste.liaison, PERIODE_PRESENCE_MS);
        demarrer_reception();
        publier_fin_du_demarrage();
        return fil_reception != NULL;
    }
    WNDCLASSW classe = { .lpfnWndProc = procedure_pilotage, .hInstance = instance, .lpszClassName = CLASSE_PILOTAGE };
    RegisterClassW(&classe);
    poste.pilotage = CreateWindowExW(0, CLASSE_PILOTAGE, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, instance, NULL);
    if (!poste.pilotage)
        return 0;
    demarrer_surveillance();
    miroirs_demarres = demarrer_afficher_fenetres(instance);
    if (!miroirs_demarres) {
        printf("Création des miroirs impossible\n");
        return 0;
    }
    // Avant le fil de réception, qui lit le réglage de la surveillance
    surveiller_silence(poste.liaison, DELAI_SILENCE_MS);
    entretenir_presence(poste.liaison, PERIODE_PRESENCE_MS);
    // Avant le fil de réception : l'autre poste peut annoncer une copie dès qu'il est prêt, avant ce poste.
    // Sur une seule machine, les deux postes ont le même presse-papiers : chacun reprendrait sans fin la copie de
    // l'autre.
    annoncer_non_renvoyes(publier_fichier_non_renvoye);
    annoncer_non_donnes(publier_non_donne);
    if (!poste.meme_machine && !demarrer_presse_papiers(poste.liaison, poste.nom_de_l_autre))
        printf("Presse-papiers partagé impossible\n");
    // Ses fichiers passent par le presse-papiers ; sur une seule machine, il n'y a rien à glisser d'un poste à l'autre
    glisser_demarre = !poste.meme_machine && demarrer_glisser();
    // Restés d'une session précédente
    ReglagePlacement *place_restee;
    DescriptionPoste *ecrans_restes;
    prendre_changements(&place_restee, &ecrans_restes);
    free(place_restee);
    free(ecrans_restes);
    demarrer_reception();
    // Sur une seule machine, les écrans réels de l'autre poste sont ceux de ce poste : seul le poste qui écoute
    // crée des écrans virtuels
    absences_ecrans = travail_en_cours = retrait_en_cours = recreer_a_la_reprise = 0;
    attente_recreation_ms = 0;
    recreation_a = ecrans_prets_a = 0;
    tours_ecart = remises_de_suite = attente_jeu_notee = 0;
    attente_remise_ms = 0;
    prochaine_remise = derniere_remise = dernier_tour = confiance_a = 0;
    nb_fenetres_a_rendre = 0;
    // Suivie par la surveillance comme une recréation : si elle échoue, elle est retentée
    if (!(poste.meme_machine && !poste.ecoute)) {
        fil_ecrans_virtuels = CreateThread(NULL, 0, creer_ecrans_virtuels, NULL, 0, NULL);
        travail_en_cours = fil_ecrans_virtuels != NULL;
    }
    if (!demarrer_montrer_fenetres())
        return 0;
    SetTimer(poste.pilotage, MINUTEUR_CURSEUR, 15, NULL);
    // Le fil principal signe sa présence à chaque tour de minuteur : s'il cesse, c'est qu'il est bloqué
    SetTimer(poste.pilotage, MINUTEUR_SURVEILLANCE, 500, NULL);
    bascule_faite_vers[0] = 0;
    InterlockedExchange(&bascule_demandee, 0);
    InterlockedExchange64(&ecoute_suspendue_jusqu_a, 0);
    suivre_le_reseau();
    annoncer_affichage(1);
    renvoyer_zones_miroirs();
    if (!demarrer_renvoi_entrees())
        printf("Renvoi de la souris et du clavier vers l'autre poste impossible\n");
    if (!poste.meme_machine && !demarrer_capture_outil())
        printf("Outil de capture de Windows : pas suivi, il ne s'ouvrira que sur le poste où il est lancé\n");
    if (!poste.meme_machine && !demarrer_saisie_invisible(transmettre_texte))
        printf("Champ de saisie invisible impossible : les émojis du clavier tactile resteront sur ce poste\n");
    printf("Arrêt par Ctrl+C, ou quand l'autre poste se déconnecte.\n");
    publier_fin_du_demarrage();
    return 1;
}

static void afficher_bilan(void)
{
    Compteurs *c = &poste.compteurs;
    printf("Envoyé : %ld image(s), %.1f Mo\n", c->images_envoyees, (double)c->octets_envoyes / 1e6);
    printf("Fenêtres annoncées avant leur premier contenu : %ld sur %ld\n", c->annonces_sans_contenu,
           c->fenetres_annoncees);
    printf("Reçu : %ld image(s), %.1f Mo\n", c->images_recues, (double)c->octets_recus / 1e6);
    printf("Envoyé à l'autre poste : %ld événement(s) de souris, dont %ld défilement(s) fin(s) (pavé tactile), "
           "%ld de clavier\n", c->souris_envoyees, c->defilements_fins_envoyes, c->touches_envoyees);
    printf("Entrées de l'autre poste rejouées : %ld de souris, %ld de clavier, %ld refusée(s), %ld frappe(s) "
           "écartée(s) car la fenêtre au premier plan n'était pas sur un écran virtuel\n", c->souris_rejouees,
           c->touches_rejouees, c->entrees_refusees, c->touches_hors_ecrans_virtuels);
    printf("Zones des miroirs : %ld envoi(s), %ld réception(s) ; appuis sur les miroirs de mes fenêtres chez "
           "l'autre : %ld ; appuis de l'autre sur les miroirs d'ici : %ld annoncé(s), %ld reçu(s) sur un miroir "
           "(zones en retard chez lui)\n", c->zones_envoyees, c->zones_recues, c->appuis_sur_mes_miroirs,
           c->appuis_sur_miroir_recus, c->appuis_recus_sur_un_miroir);
    printf("Emprunts de la souris : %ld annonce(s) envoyée(s) (appuis gauches et relâchements) ; souris d'ici "
           "empruntée %ld fois, %ld geste(s) de son utilisateur ignoré(s) pendant ce temps\n", c->emprunts_annonces,
           c->emprunts_recus, gestes_ignores_pendant_emprunt());
    printf("Glissers miroirs menés par la souris de l'autre poste et déposés ici sur son ordre : %ld\n",
           c->glissers_miroirs_deposes_sur_ordre);
    printf("Glissers miroirs menés par la souris d'ici et déposés ici à son relâchement : %ld ; glissers d'ici menés "
           "par la souris de l'autre poste, vivants jusqu'à son relâchement : %ld\n",
           c->glissers_miroirs_deposes_au_relachement, c->glissers_vivants_au_relachement);
    long interrompus, ignores;
    compter_reprises(&interrompus, &ignores);
    printf("Reprises de la main : %ld geste(s) de l'autre poste interrompu(s), %ld de ses gestes ignoré(s) ensuite\n",
           interrompus, ignores);
    long aussitot, retenus, absorbes, au_delai;
    compter_deplacements_retenus(&aussitot, &retenus, &absorbes, &au_delai);
    double injection_recente, injection_max;
    lire_durees_injection(&injection_recente, &injection_max);
    printf("Déplacements rejoués : %ld simulé(s) aussitôt, %ld retenu(s) (fenêtre en déplacement ou redimensionnée, ou "
           "simulation lente), dont %ld simulé(s) dès que possible et %ld au bout du délai ; simulation : %.1f ms "
           "récemment, %.1f au plus\n", aussitot, retenus, absorbes, au_delai, injection_recente, injection_max);
    CompteursPressePapiers *p = &compteurs_presse_papiers;
    printf("Presse-papiers : %ld annonce(s) envoyée(s), %ld reçue(s) ; contenus fournis à l'autre poste : %ld "
           "(%.1f Mo), refusés : %ld ; reçus de lui : %ld (%.1f Mo), manqués : %ld\n", p->annonces_envoyees,
           p->annonces_recues, p->contenus_fournis, (double)p->octets_fournis / 1e6, p->contenus_refuses,
           p->contenus_recus, (double)p->octets_recus / 1e6, p->contenus_manques);
}

static int arreter_tout(int garder_les_ecrans)
{
    // Le fil principal ne traite plus ses messages pendant l'arrêt : ses attentes ne sont pas des blocages
    noter_attente(FIL_PRINCIPAL);
    if (poste.pilotage) {
        KillTimer(poste.pilotage, MINUTEUR_CURSEUR);
        KillTimer(poste.pilotage, MINUTEUR_SURVEILLANCE);
        KillTimer(poste.pilotage, MINUTEUR_CHEMIN);
    }
    cesser_de_suivre_le_reseau();
    retirer_capteurs();
    fermer_barres_invisibles();
    arreter_entrees_du_poste();
    vider_traces_clavier();
    // Avant le presse-papiers, qui fournit les fichiers d'un glisser
    if (glisser_demarre)
        arreter_glisser();
    glisser_demarre = 0;
    // Avant l'au revoir : le contenu de l'autre poste encore proposé ici lui est demandé, pour rester disponible.
    // S'il est déjà parti, il n'y a plus rien à lui demander.
    arreter_presse_papiers(!InterlockedCompareExchange(&au_revoir_recu, 0, 0));
    InterlockedExchange(&fin_de_session, 1);
    if (poste.liaison) {
        // L'autre poste ne doit pas prendre cet arrêt pour une coupure à réparer. Un poste qui garde ses écrans pour
        // les essais l'en prévient : l'autre peut garder les siens en attendant la pause de son propre service.
        uint8_t pour_essai = AU_REVOIR_POUR_ESSAI;
        envoyer_message(poste.liaison, MESSAGE_AU_REVOIR, garder_les_ecrans ? &pour_essai : NULL,
                        garder_les_ecrans ? 1 : 0);
        couper_liaison(poste.liaison);
    }
    arreter_mise_a_jour_en_session();
    arreter_saisie_invisible();
    arreter_capture_outil();
    arreter_montrer_fenetres();
    if (fil_reception) {
        // Pendant une reprise, une tentative en cours peut durer jusqu'au délai de silence
        WaitForSingleObject(fil_reception, DELAI_SILENCE_MS + 5000);
        CloseHandle(fil_reception);
        fil_reception = NULL;
    }
    int retires = 1;
    if (fil_remise_en_place) {
        WaitForSingleObject(fil_remise_en_place, DELAI_ECRANS_MS);
        CloseHandle(fil_remise_en_place);
        fil_remise_en_place = NULL;
    }
    if (fil_ecrans_virtuels) {
        WaitForSingleObject(fil_ecrans_virtuels, DELAI_ECRANS_MS + 10000);
        CloseHandle(fil_ecrans_virtuels);
        fil_ecrans_virtuels = NULL;
        if (InterlockedExchange(&poste.virtuels_prets, 0))
            printf("%d fenêtre(s) ramenée(s) sur l'écran principal\n", ramener_fenetres());
        if (poste.virtuels_repris) {
            printf("Écrans virtuels laissés au partage en mode essai\n");
        } else if (!garder_les_ecrans) {
            ULONGLONG debut = GetTickCount64();
            retires = arreter_ecrans_virtuels(DELAI_ECRANS_MS);
            printf("Retrait des écrans virtuels : %s, en %llu ms\n", retires ? "terminé" : "INCOMPLET",
                   GetTickCount64() - debut);
        }
    }
    afficher_bilan();
    arreter_surveillance();
    if (miroirs_demarres)
        arreter_afficher_fenetres();
    miroirs_demarres = 0;
    if (poste.pilotage)
        DestroyWindow(poste.pilotage);
    poste.pilotage = NULL;
    if (poste.liaison)
        fermer_liaison(poste.liaison);
    poste.liaison = NULL;
    WSACleanup();
    return retires;
}

int arreter_poste(void)
{
    return arreter_tout(0);
}

// Le service d'ici est mis en pause juste après celui de l'autre poste, par le même script d'essai
#define ATTENTE_PAUSE_DU_SERVICE_MS 30000

int partage_suspendu(void)
{
    return evenement_suspension && WaitForSingleObject(evenement_suspension, 0) == WAIT_OBJECT_0;
}

static void confirmer_mode_essai(void)
{
    HANDLE pret = OpenEventW(EVENT_MODIFY_STATE, FALSE, NOM_EVENEMENT_ESSAI_PRET);
    if (!pret || !SetEvent(pret))
        printf("Confirmation du mode essai impossible (erreur %lu)\n", GetLastError());
    if (pret)
        CloseHandle(pret);
    publier_etat_liaison(LIAISON_MODE_ESSAI, NULL);
}

static void attendre_la_reprise(void)
{
    printf("Partage suspendu, jusqu'à sa reprise\n");
    if (evenement_arret)
        WaitForSingleObject(evenement_arret, INFINITE);
}

void rester_suspendu(void)
{
    if (poste.decouverte)
        decrire_presence(PRESENCE_PAUSE, NULL);
    confirmer_mode_essai();
    attendre_la_reprise();
}

int garder_les_ecrans_pour_les_essais(void)
{
    int demande_ici = InterlockedCompareExchange(&mode_essai, 0, 0) != 0;
    int suspendu = demande_ici && partage_suspendu();
    printf("%s\n", suspendu      ? "Partage suspendu par l'utilisateur : tout s'arrête"
                   : demande_ici ? "Mode essai demandé par le service : tout s'arrête, sauf les écrans virtuels"
                                 : "L'autre poste est en mode essai : tout s'arrête, sauf les écrans virtuels");
    if (poste.decouverte)
        decrire_presence(PRESENCE_PAUSE, NULL);
    // arreter_tout libère le réseau : ouvert une fois de plus, il laisse la découverte répondre. Pas pour les essais, qui
    // prennent son port.
    if (suspendu && poste.decouverte)
        demarrer_reseau();
    int gardes = InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) ? poste.nb_virtuels : 0;
    int retires = arreter_tout(!suspendu);
    if (!demande_ici) {
        // Sans pause du service d'ici, ce n'est pas un essai : les écrans sont retirés et le service relance le partage
        HANDLE attentes[2] = { evenement_mode_essai, evenement_arret };
        DWORD reponse = WaitForMultipleObjects(evenement_arret ? 2 : 1, attentes, FALSE, ATTENTE_PAUSE_DU_SERVICE_MS);
        if (reponse != WAIT_OBJECT_0) {
            ULONGLONG debut = GetTickCount64();
            retires = arreter_ecrans_virtuels(DELAI_ECRANS_MS);
            printf("%s : retrait des écrans virtuels %s, en %llu ms\n",
                   reponse == WAIT_TIMEOUT ? "Pas de pause du service d'ici" : "Arrêt demandé",
                   retires ? "terminé" : "INCOMPLET", GetTickCount64() - debut);
            return retires;
        }
        printf("Mode essai demandé par le service\n");
    }
    confirmer_mode_essai();
    if (!suspendu) {
        printf("Mode essai : %d écran(s) virtuel(s) gardé(s) pour les essais, jusqu'à l'arrêt\n", gardes);
        HANDLE attentes[2];
        DWORD nombre = 0;
        if (evenement_arret)
            attentes[nombre++] = evenement_arret;
        if (evenement_suspension)
            attentes[nombre++] = evenement_suspension;
        if (nombre)
            WaitForMultipleObjects(nombre, attentes, FALSE, INFINITE);
        ULONGLONG debut = GetTickCount64();
        retires = arreter_ecrans_virtuels(DELAI_ECRANS_MS);
        printf("Fin du mode essai, retrait des écrans virtuels : %s, en %llu ms\n", retires ? "terminé" : "INCOMPLET",
               GetTickCount64() - debut);
        suspendu = partage_suspendu();
    }
    if (suspendu)
        attendre_la_reprise();
    return retires;
}
