#define COBJMACROS
#include "glisser_windows.h"

#include "afficher_fenetres.h"
#include "entrees_windows.h"
#include "enveloppe_objet.h"
#include "fenetres_windows.h"
#include "glisser.h"
#include "objet_donnees_presse_papiers.h"
#include "poste.h"
#include "presse_papiers_windows.h"
#include "protocole.h"
#include "rejeu_distant.h"
#include "tube_cibles.h"
#include "zones_miroirs.h"

#include <ole2.h>
#include <shellscalingapi.h>
#include <shlobj.h>

#include <stdio.h>
#include <stdlib.h>

// Délais d'un glisser de l'autre poste : sa première position, puis l'arrivée de l'appui simulé sur la fenêtre de
// départ
#define ATTENTE_POSITION_MS 1000
#define ATTENTE_APPUI_MS 300
#define COTE_FENETRE_DEPART 8
// Période du réveil de la boucle d'un glisser miroir (reveiller_glisser)
#define PERIODE_REVEIL_MS 250

#define CLASSE_GLISSER L"PartageFenetresGlisser"
#define CLASSE_DEPART L"PartageFenetresDepartGlisser"
// wParam : numéro du glisser de l'autre poste vers un miroir d'ici, à reproduire ici ; lParam : source élevée
#define MESSAGE_LANCER_MIROIR_VERS (WM_APP + 1)
// wParam : numéro du glisser commencé chez l'autre dans une fenêtre montrée ici en miroir, à reproduire ici sous la
// souris ; lParam : souris qui mène le geste, plus SOURCE_ELEVEE_LANCEMENT pour une source élevée
#define MESSAGE_LANCER_MIROIR_DEPUIS (WM_APP + 2)
#define SOURCE_ELEVEE_LANCEMENT 0x100
// wParam : numéro du glisser miroir en cours dont la source a rempli l'image après le départ (image_recue)
#define MESSAGE_IMAGE_REMPLIE (WM_APP + 3)

// --- Processus des cibles : glissers d'ici vers un miroir

// Deux processus des cibles. Celui au niveau ordinaire porte les cibles des miroirs de fenêtres ordinaires, celles des
// écrans virtuels, les fenêtres de capture et les glissers miroirs qu'il mène. Celui au niveau du partage porte les
// cibles des miroirs de fenêtres élevées : un glisser d'un programme ordinaire y est refusé par Windows, comme il le
// serait par la vraie fenêtre.
typedef struct {
    int eleve;
    HANDLE processus, vers, depuis, fil;
    HWND fenetres[MAX_CIBLES];
    volatile LONG nb;
    // Cibles des miroirs posées par le fil principal
    int posees;
    // Surveillance (surveiller_cibles)
    int voulu;                        // à relancer s'il s'arrête
    ULONGLONG lance_a, relance_a;     // dernier lancement ; prochain essai, 0 si aucun n'est prévu
    DWORD attente_ms;                 // avant le prochain essai
} ProcessusCibles;
static ProcessusCibles ordinaires = { 0 }, elevees = { 1 };
static SRWLOCK verrou_tube = SRWLOCK_INIT;

// Ce qui concerne le glisser survolant une cible de miroir va aux deux processus : n'importe lequel peut la porter.
// Appelée avec verrou_tube tenu.
static void ecrire_aux_cibles(uint8_t type, const void *debut, uint32_t taille_debut, const void *suite,
                              uint32_t taille_suite)
{
    if (ordinaires.vers)
        ecrire_tube_cibles(ordinaires.vers, type, debut, taille_debut, suite, taille_suite);
    if (elevees.vers)
        ecrire_tube_cibles(elevees.vers, type, debut, taille_debut, suite, taille_suite);
}
static void finir_image_glisser_miroir(void);
// Glisser de l'autre poste mené ici : son objet, où la vraie cible survolée écrit sa description du dépôt, et la
// dernière description envoyée à l'autre poste. Propres au fil du glisser.
static IDataObject *objet_miroir_vers;
// Objet du glisser miroir depuis un miroir, pendant DoDragDrop
static IDataObject *objet_miroir_depuis;
static DescriptionGlisser description_vers_envoyee;
static void envoyer_description_miroir_vers(void);
static void en_utf8_borne(const WCHAR *texte, char *cible, int taille);
static volatile LONG en_arret = 0;
// Dernière forme du curseur de l'autre poste (format du protocole), redonnée aux cibles à leur démarrage ; sous
// verrou_tube
static uint8_t forme_curseur_cibles[TAILLE_ENTETE_FORME_CURSEUR + COTE_MAX_CURSEUR * COTE_MAX_CURSEUR * 4];
static uint32_t taille_forme_curseur_cibles = 0;
// Glisser parti d'ici, en cours : son numéro, 0 s'il n'y en a pas
static volatile LONG numero_sortant = 0;
// Glisser d'une fenêtre d'ici entré dans une cible d'écran virtuel, que l'autre poste reproduit : son numéro, ou 0
static volatile LONG numero_sortant_ecran = 0;
// Ce glisser est mené par l'utilisateur d'ici, sa souris passée sur l'autre poste : il finit à son vrai relâchement,
// qui décide du dépôt chez l'autre. Sinon (souris de l'autre, glisser rejoué ici), il finit à son dépôt sur la cible.
static volatile LONG ecran_mene_ici = 0;
// Ce glisser est mené par la souris de l'autre poste, celle d'ici prêtée : il vit jusqu'au relâchement de la souris de
// l'autre, rejoué ici sur la cible de refus, et finit avec l'emprunt (finir_glisser_mene_par_l_autre)
static volatile LONG ecran_mene_par_l_autre = 0;
// Ce glisser était sur la cible de refus quand le relâchement de l'autre poste a été rejoué
static volatile LONG sur_cible_au_relachement = 0;
// Signalé quand le glisser quitte la cible d'un écran virtuel, ou y est déposé
static HANDLE sortie_cible_ecran;
#define ATTENTE_SORTIE_CIBLE_MS 500
// Le glisser est en ce moment dans une cible d'écran virtuel
static volatile LONG dans_cible_ecran = 0;
// Ce glisser, déjà reproduit chez l'autre, est entré dans le miroir d'une de ses fenêtres : le glisser miroir de
// l'autre poste est au-dessus de la vraie fenêtre, et c'est lui qui la sert ; rien n'est annoncé
static volatile LONG dans_miroir_reproduit = 0;
// Dernier effet rapporté par cette reproduction (GLISSER_EFFET_…), donné au miroir dès son entrée
static volatile LONG effet_reproduit = GLISSER_EFFET_AUCUN;
// Cibles des écrans virtuels posées par le fil principal, avec la découpe envoyée : écrans et version des zones
static int nb_cibles_ecrans_posees = 0;
static Zone ecrans_decoupes[MAX_CIBLES - PREMIERE_CIBLE_ECRAN];
static uint32_t generation_decoupee = 0;
// Image de ce glisser (TUBE_IMAGE), reçue juste avant son entrée ; lue et écrite par le seul fil du tube
static uint8_t *image_en_attente;
static uint32_t taille_image_en_attente;
static uint8_t options_image_en_attente;
// Image faite par le Shell (IMAGE_FABRIQUEE) : déjà à l'échelle de l'écran virtuel. Reste vrai pour tout le glisser.
static volatile LONG image_fabriquee;
// Rang de la cible qui l'a lue, juste avant d'annoncer l'entrée du glisser
static uint32_t rang_image_en_attente;
// Glisser dont la dernière image envoyée à l'autre poste n'avait aucun point visible (0 sinon), même fil
static uint32_t numero_image_envoyee_vide;
static size_t points_visibles(const uint8_t *points, size_t octets);

void redimensionner_points(const uint8_t *source, int largeur, int hauteur, uint8_t *cible, int largeur_cible,
                                  int hauteur_cible)
{
    for (int y = 0; y < hauteur_cible; y++) {
        double sy = (y + 0.5) * hauteur / hauteur_cible - 0.5;
        int y0 = sy < 0 ? 0 : (int)sy, y1 = y0 + 1 < hauteur ? y0 + 1 : hauteur - 1;
        double fy = sy < 0 ? 0 : sy - y0;
        for (int x = 0; x < largeur_cible; x++) {
            double sx = (x + 0.5) * largeur / largeur_cible - 0.5;
            int x0 = sx < 0 ? 0 : (int)sx, x1 = x0 + 1 < largeur ? x0 + 1 : largeur - 1;
            double fx = sx < 0 ? 0 : sx - x0;
            for (int c = 0; c < 4; c++) {
                double v = (1 - fy) * ((1 - fx) * source[(y0 * largeur + x0) * 4 + c] +
                                       fx * source[(y0 * largeur + x1) * 4 + c]) +
                           fy * ((1 - fx) * source[(y1 * largeur + x0) * 4 + c] +
                                 fx * source[(y1 * largeur + x1) * 4 + c]);
                cible[(y * largeur_cible + x) * 4 + c] = (uint8_t)(v + 0.5);
            }
        }
    }
}

// Image d'un glisser de l'autre poste reproduit ici (MESSAGE_GLISSER_IMAGE) : points de haut en bas, tels que montrés
static SRWLOCK verrou_image = SRWLOCK_INIT;
static ImageGlisser image_recue;
static uint8_t *points_recus;
// Glisser dont l'image a déjà été donnée à son glisser miroir : une image reçue ensuite la remplace en cours de route
static uint32_t numero_image_donnee;
static void transmettre_origine_miroir(const ImageGlisser *image, const uint8_t *points);
static int confier_vignette_recue(uint32_t numero, IDataObject *objet);
// Les cibles masquent l'image de l'aide : celle de l'autre poste est montrée à sa place ; seul un changement leur est
// envoyé (masquer_image_aide_des_cibles)
static LONG image_aide_masquee_aux_cibles;
// L'image montrée à la place porte le signe de l'effet : flèche pour curseur (garder_la_fleche)
static volatile LONG fleche_gardee;
// L'image d'origine du glisser miroir est-elle remplacée chez les cibles (remplacer_image_glisser_miroir) ? Évite
// d'envoyer une remise inutile.
static LONG image_miroir_remplacee;
static volatile LONG largeur_derniere_image = 0, hauteur_derniere_image = 0;

void taille_derniere_image_glisser(int *largeur, int *hauteur)
{
    *largeur = (int)InterlockedCompareExchange(&largeur_derniere_image, 0, 0);
    *hauteur = (int)InterlockedCompareExchange(&hauteur_derniere_image, 0, 0);
}

// --- Glisser miroir vers un miroir : un glisser de l'autre poste entré dans un miroir d'une fenêtre d'ici est
// reproduit ici, sous le curseur

static HANDLE fil_glisser;
static HWND fenetre_glisser, fenetre_depart;
static HANDLE fenetre_prete;
static HANDLE minuterie_reveil;

// La boucle d'un glisser ne consulte sa source qu'à l'arrivée d'une entrée. Si l'appui simulé lui a échappé, elle ne
// reçoit plus rien, et une fin décidée ailleurs ne serait jamais prise en compte : un déplacement posté à une fenêtre
// de son fil l'oblige à la consulter (sonde_fin_glisser). Elle passe à la source les boutons qu'il annonce : ce sont
// les derniers que la source a vus, ce que la boucle elle-même tient pour enfoncé ; sans bouton, un bouton tenu
// passerait pour relâché, et le glisser serait déposé trop tôt. Il porte aussi
// la place du curseur, en coordonnées d'écran (lue ainsi par la boucle, constaté) : sans elle, le glisser serait vu
// ailleurs, hors de toute cible.
// Appelable de n'importe quel fil.
static volatile LONG touches_vues;
static void reveiller_glisser(void)
{
    HWND f = fenetre_depart;
    POINT p;
    if (!f || !GetCursorPos(&p))
        return;
    PostMessageW(f, WM_MOUSEMOVE, (WPARAM)InterlockedCompareExchange(&touches_vues, 0, 0), MAKELPARAM(p.x, p.y));
}

static VOID CALLBACK reveil_periodique(PVOID parametre, BOOLEAN echeance)
{
    (void)parametre, (void)echeance;
    reveiller_glisser();
}

// Tant que le glisser miroir vit, sa source est consultée au moins toutes les PERIODE_REVEIL_MS
// Le glisser part sur un appui, tenu jusqu'à ce que la source voie autre chose
static void armer_reveil(void)
{
    InterlockedExchange(&touches_vues, MK_LBUTTON);
    if (!CreateTimerQueueTimer(&minuterie_reveil, NULL, reveil_periodique, NULL, PERIODE_REVEIL_MS, PERIODE_REVEIL_MS,
                               WT_EXECUTEDEFAULT))
        minuterie_reveil = NULL;
}

static void desarmer_reveil(void)
{
    if (minuterie_reveil)
        DeleteTimerQueueTimer(NULL, minuterie_reveil, INVALID_HANDLE_VALUE);
    minuterie_reveil = NULL;
}

// Dernier glisser annoncé par l'autre poste, et ce qu'il en a dit depuis, protégés par verrou_entrant
static SRWLOCK verrou_entrant = SRWLOCK_INIT;
static uint32_t numero_entrant = 0;
static int32_t x_entrant, y_entrant;  // dans le repère de ce poste
static int position_recue = 0;
static int issue_entrante = -1;  // IssueGlisser reçue, -1 avant la fin
static int bouton_enfonce = 0;  // l'appui simulé est fait, et pas encore relâché
// Déposé, et la cible lit encore les fichiers : elle le fait pendant son dépôt, et le glisser ne finit qu'après
static int depot_en_lecture = 0;
static ULONGLONG instant_du_depot;  // relâchement reçu avec l'ordre de déposer
// Le dépôt suit le relâchement d'environ 30 ms ; au-delà, la cible lit, ou montre une question à l'utilisateur
#define CURSEUR_TENU_MS 300
// Propres au fil du glisser
static uint32_t numero_actif = 0;
static int premiere_consultation, appui_arrive, relachement_arrive;
static uint8_t dernier_effet_envoye;

static void envoyer_effet(uint32_t numero, uint8_t effet)
{
    ReponseGlisser reponse = { numero, effet };
    uint8_t message[TAILLE_EFFET_GLISSER];
    if (ecrire_effet_glisser(&reponse, message, sizeof message))
        envoyer_message(poste.liaison, MESSAGE_GLISSER_EFFET, message, sizeof message);
}

// Le glisser prolonge ici le geste de l'utilisateur, où que soit sa souris : la souris de ce poste qui bouge en même
// temps (passée sur l'autre poste) ne doit pas l'interrompre comme une reprise de la main (rejouer_souris)
static void rejouer(uint8_t action, int32_t x, int32_t y)
{
    EvenementSouris e = { x, y, action, action == SOURIS_DEPLACEMENT ? BOUTON_AUCUN : BOUTON_GAUCHE, 0 };
    rejouer_souris_renvoyee(&e, x, y);
}

// Relâche le bouton simulé, s'il est encore enfoncé. Appelée avec verrou_entrant tenu.
static void relacher_sous_verrou(void)
{
    if (!bouton_enfonce)
        return;
    bouton_enfonce = 0;
    rejouer(SOURIS_RELACHEMENT, x_entrant, y_entrant);
}

// --- Source du glisser miroir vers un miroir : sa fin vient de l'autre poste, par le relâchement du bouton simulé

static HRESULT STDMETHODCALLTYPE source_interface(IDropSource *s, REFIID iid, void **objet)
{
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IDropSource)) {
        *objet = s;
        return S_OK;
    }
    *objet = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE source_ajouter(IDropSource *s)
{
    (void)s;
    return 2;
}

static ULONG STDMETHODCALLTYPE source_liberer(IDropSource *s)
{
    (void)s;
    return 1;
}

static HRESULT STDMETHODCALLTYPE continuer_miroir_vers(IDropSource *s, BOOL echap, DWORD touches)
{
    (void)s;
    InterlockedExchange(&touches_vues, (LONG)touches);
    envoyer_description_miroir_vers();
    // La fenêtre de départ a servi à l'appui ; elle ne doit pas cacher la cible sous le curseur
    if (premiere_consultation) {
        premiere_consultation = 0;
        ShowWindow(fenetre_depart, SW_HIDE);
    }
    AcquireSRWLockShared(&verrou_entrant);
    int remplace = numero_entrant != numero_actif, abandon = issue_entrante == GLISSER_ABANDONNE;
    ReleaseSRWLockShared(&verrou_entrant);
    if (echap || remplace || abandon)
        return DRAGDROP_S_CANCEL;
    if (touches & MK_LBUTTON)
        return S_OK;
    retirer_vignette(objet_miroir_vers);
    return DRAGDROP_S_DROP;
}

static HRESULT STDMETHODCALLTYPE retour_miroir_vers(IDropSource *s, DWORD effet)
{
    (void)s;
    uint8_t e = (effet & DROPEFFECT_COPY) ? GLISSER_EFFET_COPIE : GLISSER_EFFET_AUCUN;
    if (e != dernier_effet_envoye) {
        dernier_effet_envoye = e;
        envoyer_effet(numero_actif, e);
        POINT p = { 0, 0 };
        GetCursorPos(&p);
        WCHAR classe[64] = L"?";
        HWND dessous = fenetre_sous_le_point(p);
        if (dessous)
            GetClassNameW(dessous, classe, (int)_countof(classe));
        printf("Glisser n° %u de l'autre poste : %s (curseur en (%ld,%ld), sur %ls)\n", numero_actif & ~NUMERO_GLISSER,
               e == GLISSER_EFFET_COPIE ? "la cible sous le curseur accepte la copie" : "pas de cible qui accepte", p.x,
               p.y, classe);
    }
    // L'image reçue porte le signe de l'effet, comme celle d'un glisser XAML resté chez l'autre : la flèche suffit
    if (InterlockedCompareExchange(&fleche_gardee, 0, 0)) {
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        return S_OK;
    }
    return DRAGDROP_S_USEDEFAULTCURSORS;
}

static IDropSourceVtbl TABLE_MIROIR_VERS = { source_interface, source_ajouter, source_liberer, continuer_miroir_vers,
                                        retour_miroir_vers };
static IDropSource source_miroir_vers = { &TABLE_MIROIR_VERS };

// Attend en traitant les messages du fil, jusqu'à la condition ou au délai ; renvoie la condition
static int attendre_que(int (*condition)(void), DWORD delai_ms)
{
    ULONGLONG limite = GetTickCount64() + delai_ms;
    while (!condition() && GetTickCount64() < limite) {
        MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return condition();
}

// Position reçue, ou glisser fini ou remplacé
static int position_ou_fin(void)
{
    AcquireSRWLockShared(&verrou_entrant);
    int fini = numero_entrant != numero_actif || position_recue || issue_entrante >= 0;
    ReleaseSRWLockShared(&verrou_entrant);
    return fini;
}

static int appui_vu(void)
{
    return appui_arrive;
}

static int relachement_vu(void)
{
    return relachement_arrive;
}

// --- Glisser miroir mené par le processus des cibles ordinaires (TUBE_GLISSER_LANCER) quand le programme du vrai
// glisser est ordinaire : les fenêtres d'ici l'acceptent ou le refusent comme elles le feraient du vrai. Celui d'un
// programme élevé est mené par le partage, élevé lui aussi.

static int glisser_mene_par_les_cibles(int source_elevee)
{
    return !source_elevee && ordinaires.vers && InterlockedCompareExchange(&ordinaires.nb, 0, 0);
}

// Ce que les cibles ont dit des derniers glissers qu'elles mènent, par numéro : un glisser commencé pendant qu'un
// autre attend encore sa fin (glisser qui repasse d'un poste à l'autre) ne doit pas lui prendre ses messages
typedef struct {
    uint32_t numero;
    int pret, fini;
    int32_t resultat;
    uint32_t effet, effet_survol;
    // Effet de survol rapporté au moins une fois : jusque-là, aucun n'est connu
    int survol_rapporte;
} SuiviCibles;
#define SUIVIS_CIBLES 8
static SuiviCibles suivis_cibles[SUIVIS_CIBLES];
static SRWLOCK verrou_suivis_cibles = SRWLOCK_INIT;
// Glisser dont le fil du glisser attend des nouvelles (propre à ce fil)
static uint32_t numero_attendu;

static SuiviCibles lire_suivi_cibles(uint32_t numero)
{
    SuiviCibles s = { 0 };
    AcquireSRWLockShared(&verrou_suivis_cibles);
    if (suivis_cibles[numero % SUIVIS_CIBLES].numero == numero)
        s = suivis_cibles[numero % SUIVIS_CIBLES];
    ReleaseSRWLockShared(&verrou_suivis_cibles);
    return s;
}

// Appelable du fil d'écoute des cibles ; ignore un numéro qui n'est plus suivi
static void noter_suivi_cibles(uint32_t numero, int pret, int fini, int32_t resultat, uint32_t effet,
                               int a_effet_survol, uint32_t effet_survol)
{
    AcquireSRWLockExclusive(&verrou_suivis_cibles);
    SuiviCibles *s = &suivis_cibles[numero % SUIVIS_CIBLES];
    if (s->numero == numero) {
        s->pret |= pret;
        if (fini) {
            s->fini = 1;
            s->resultat = resultat;
            s->effet = effet;
        }
        if (a_effet_survol) {
            s->effet_survol = effet_survol;
            s->survol_rapporte = 1;
        }
    }
    ReleaseSRWLockExclusive(&verrou_suivis_cibles);
}

// Le processus des cibles s'est arrêté : les glissers qu'il menait sont abandonnés, sinon leur fin serait attendue
// sans limite
static void abandonner_suivis_cibles(void)
{
    AcquireSRWLockExclusive(&verrou_suivis_cibles);
    for (int i = 0; i < SUIVIS_CIBLES; i++) {
        SuiviCibles *s = &suivis_cibles[i];
        if (s->numero && !s->fini) {
            s->fini = 1;
            s->resultat = DRAGDROP_S_CANCEL;
            s->effet = DROPEFFECT_NONE;
        }
    }
    ReleaseSRWLockExclusive(&verrou_suivis_cibles);
}

static int cibles_pretes_vu(void)
{
    return lire_suivi_cibles(numero_attendu).pret;
}

static int fini_par_cibles_vu(void)
{
    return lire_suivi_cibles(numero_attendu).fini;
}

// Fait mener DoDragDrop par le processus des cibles, l'appui tombant en p ; les décisions de fin restent ici
// (continuer, consultée toutes les 20 ms), comme le suivi de l'effet de la cible survolée (retour, s'il est donné).
// curseur_de_l_autre : glisser miroir, qui reproduit celui de l'autre poste ; au-dessus des miroirs, le curseur est
// celui que l'autre montre, ses vraies cibles décidant de sa forme. Renvoie le résultat de DoDragDrop.
static HRESULT mener_par_les_cibles(IDataObject *objet, POINT p, DWORD *effet, uint32_t numero, int curseur_de_l_autre,
                                    HRESULT(STDMETHODCALLTYPE *continuer)(IDropSource *, BOOL, DWORD),
                                    HRESULT(STDMETHODCALLTYPE *retour)(IDropSource *, DWORD))
{
    uint32_t vu = numero & ~NUMERO_GLISSER;
    IStream *flux = NULL;
    HRESULT r = CreateStreamOnHGlobal(NULL, TRUE, &flux);
    if (SUCCEEDED(r))
        r = CoMarshalInterface(flux, &IID_IDataObject, (IUnknown *)objet, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    ULARGE_INTEGER taille = { 0 };
    LARGE_INTEGER zero = { 0 };
    if (SUCCEEDED(r))
        r = IStream_Seek(flux, zero, STREAM_SEEK_CUR, &taille);
    HGLOBAL memoire = NULL;
    if (SUCCEEDED(r))
        r = GetHGlobalFromStream(flux, &memoire);
    const uint8_t *octets = SUCCEEDED(r) ? GlobalLock(memoire) : NULL;
    if (!octets) {
        printf("Glisser n° %u : objet impossible à confier aux cibles (0x%08lx)\n", vu, (unsigned long)r);
        if (flux)
            IStream_Release(flux);
        return E_FAIL;
    }
    // Un glisser commencé pendant l'attente (messages traités par attendre_que) remet celui-ci à sa fin
    uint32_t attendu_avant = numero_attendu;
    numero_attendu = numero;
    AcquireSRWLockExclusive(&verrou_suivis_cibles);
    suivis_cibles[numero % SUIVIS_CIBLES] = (SuiviCibles){ .numero = numero };
    ReleaseSRWLockExclusive(&verrou_suivis_cibles);
    int32_t entete[4] = { (int32_t)numero, p.x, p.y,
                          (curseur_de_l_autre ? LANCER_CURSEUR_DE_L_AUTRE : 0) |
                              (objet_sans_contenu(objet) ? LANCER_SANS_EFFET : 0) };
    AcquireSRWLockExclusive(&verrou_tube);
    int envoye = ecrire_tube_cibles(ordinaires.vers, TUBE_GLISSER_LANCER, entete, sizeof entete, octets,
                                    (uint32_t)taille.QuadPart);
    ReleaseSRWLockExclusive(&verrou_tube);
    GlobalUnlock(memoire);
    IStream_Release(flux);
    printf("Glisser n° %u : mené par les cibles (objet de %llu octets)\n", vu, (unsigned long long)taille.QuadPart);
    if (!envoye || !attendre_que(cibles_pretes_vu, 2000)) {
        printf("Glisser n° %u : cibles pas prêtes\n", vu);
        numero_attendu = attendu_avant;
        return E_FAIL;
    }
    // Comme pour le glisser mené ici : le bouton déjà vu enfoncé est relâché, puis l'appui tombe sur la fenêtre de
    // départ des cibles
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000)
        rejouer(SOURIS_RELACHEMENT, p.x, p.y);
    rejouer(SOURIS_DEPLACEMENT, p.x, p.y);
    rejouer(SOURIS_APPUI, p.x, p.y);
    int ordre_envoye = 0;
    int64_t effet_suivi = -1;
    while (!attendre_que(fini_par_cibles_vu, 20)) {
        // Rien n'est dit à la source avant le premier effet rapporté par les cibles : un refus inventé y montrerait le
        // sens interdit jusqu'au mouvement suivant
        SuiviCibles suivi = lire_suivi_cibles(numero);
        uint32_t effet_vu = suivi.effet_survol;
        if (retour && suivi.survol_rapporte && effet_vu != effet_suivi) {
            effet_suivi = effet_vu;
            retour(NULL, effet_vu);
        }
        if (ordre_envoye)
            continue;
        DWORD touches = ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? MK_LBUTTON : 0) |
                        ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? MK_SHIFT : 0) |
                        ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? MK_CONTROL : 0);
        HRESULT decision = continuer(NULL, (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0, touches);
        if (decision != S_OK) {
            int32_t ordre[2] = { (int32_t)numero, decision };
            AcquireSRWLockExclusive(&verrou_tube);
            ecrire_tube_cibles(ordinaires.vers, TUBE_GLISSER_ORDRE, ordre, sizeof ordre, NULL, 0);
            ReleaseSRWLockExclusive(&verrou_tube);
            ordre_envoye = 1;
        }
    }
    numero_attendu = attendu_avant;
    SuiviCibles fin = lire_suivi_cibles(numero);
    *effet = fin.effet;
    return fin.resultat;
}

static void lancer_glisser_miroir_vers(uint32_t numero, int source_elevee)
{
    numero_actif = numero;
    uint32_t vu = numero & ~NUMERO_GLISSER;
    attendre_que(position_ou_fin, ATTENTE_POSITION_MS);
    AcquireSRWLockExclusive(&verrou_entrant);
    int pret = numero_entrant == numero && position_recue && issue_entrante < 0;
    int32_t x = x_entrant, y = y_entrant;
    if (pret)
        bouton_enfonce = 1;
    ReleaseSRWLockExclusive(&verrou_entrant);
    if (!pret) {
        printf("Glisser n° %u de l'autre poste : fini avant d'avoir commencé ici\n", vu);
        envoyer_effet(numero, GLISSER_EFFET_AUCUN);
        return;
    }
    // Mené par les cibles, l'appui ne vient qu'une fois leur fenêtre de départ posée
    int par_les_cibles = glisser_mene_par_les_cibles(source_elevee);
    // Comme un glisser ordinaire : un appui sur une fenêtre de ce fil, puis le glisser. Sans bouton enfoncé, la
    // boucle du glisser ne verrait plus la souris dès qu'elle quitte les fenêtres du fil (sonde_glisser_programme).
    if (!par_les_cibles) {
        appui_arrive = 0;
        SetWindowPos(fenetre_depart, HWND_TOPMOST, x - COTE_FENETRE_DEPART / 2, y - COTE_FENETRE_DEPART / 2,
                     COTE_FENETRE_DEPART, COTE_FENETRE_DEPART, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        rejouer(SOURIS_DEPLACEMENT, x, y);
        rejouer(SOURIS_APPUI, x, y);
        if (!attendre_que(appui_vu, ATTENTE_APPUI_MS))
            printf("Glisser n° %u de l'autre poste : appui simulé pas vu par la fenêtre de départ\n", vu);
    }
    AcquireSRWLockExclusive(&verrou_entrant);
    int fini_entre_temps = numero_entrant != numero || issue_entrante >= 0;
    if (fini_entre_temps) {
        relacher_sous_verrou();
        depot_en_lecture = 0;
    }
    ReleaseSRWLockExclusive(&verrou_entrant);
    if (fini_entre_temps) {
        // Une fin arrivée pendant la mise en place laisserait le glisser sans plus aucune entrée : il ne finirait
        // jamais. Abandonné, au risque d'un dépôt manqué.
        ShowWindow(fenetre_depart, SW_HIDE);
        printf("Glisser n° %u de l'autre poste : fin reçue pendant sa mise en place, abandonné\n", vu);
        return;
    }
    IDataObject *objet = creer_objet_glisser(numero);
    if (!objet) {
        AcquireSRWLockExclusive(&verrou_entrant);
        relacher_sous_verrou();
        depot_en_lecture = 0;
        ReleaseSRWLockExclusive(&verrou_entrant);
        ShowWindow(fenetre_depart, SW_HIDE);
        envoyer_effet(numero, GLISSER_EFFET_AUCUN);
        return;
    }
    // L'image du glisser est montrée ici, à part, par l'aide de Windows (image rangée reçue de l'autre poste) : seule
    // la vignette passe par l'objet. Entré directement dans un miroir, le glisser n'a pas d'image rangée : sa vignette
    // est faite de l'image envoyée juste avant son début.
    if (!confier_vignette_rangee(objet) && !confier_vignette_recue(numero, objet))
        printf("Glisser n° %u de l'autre poste : pas d'image pour la vignette\n", vu);
    premiere_consultation = 1;
    dernier_effet_envoye = 0xFF;
    objet_miroir_vers = objet;
    description_vers_envoyee = (DescriptionGlisser){ DESCRIPTION_GLISSER_AUCUNE, "", "" };
    DWORD effet = DROPEFFECT_NONE;
    printf("Glisser n° %u de l'autre poste : commencé ici en (%ld,%ld)\n", vu, (long)x, (long)y);
    HRESULT resultat;
    if (par_les_cibles) {
        POINT p = { x, y };
        resultat = mener_par_les_cibles(objet, p, &effet, numero, 0, continuer_miroir_vers, retour_miroir_vers);
    } else {
        armer_reveil();
        resultat = DoDragDrop(objet, &source_miroir_vers, DROPEFFECT_COPY, &effet);
        desarmer_reveil();
    }
    objet_miroir_vers = NULL;
    finir_image_glisser_miroir();
    ShowWindow(fenetre_depart, SW_HIDE);
    AcquireSRWLockExclusive(&verrou_entrant);
    // Fini sans que l'autre poste l'ait dit (Échap tapé ici) : le bouton simulé est relâché
    int sans_fin = numero_entrant == numero && issue_entrante < 0;
    if (sans_fin)
        relacher_sous_verrou();
    bouton_enfonce = 0;
    depot_en_lecture = 0;
    ReleaseSRWLockExclusive(&verrou_entrant);
    if (sans_fin)
        envoyer_effet(numero, GLISSER_EFFET_AUCUN);
    printf("Glisser n° %u de l'autre poste : %s\n", vu,
           resultat == DRAGDROP_S_DROP && (effet & DROPEFFECT_COPY) ? "déposé, copie"
           : resultat == DRAGDROP_S_DROP                          ? "déposé, refusé par la cible"
           : resultat == DRAGDROP_S_CANCEL                        ? "abandonné"
                                                                   : "en échec");
    // La cible lit les fichiers après le dépôt, par l'objet qu'elle garde : ce fil continue de traiter ses messages
    ULONG reste = IDataObject_Release(objet);
    printf("Glisser n° %u de l'autre poste : %lu référence(s) à son objet après le glisser\n", vu, reste);
}

// --- Glisser miroir depuis un miroir : un glisser commencé chez l'autre poste, dans une fenêtre que l'autre montre ici
// en miroir, est reproduit ici quand le geste quitte les miroirs. Le glisser d'origine vit jusqu'au relâchement ; le
// glisser miroir finit sur un ordre, et non au bouton simulé ici : celui de l'autre poste (MESSAGE_GLISSER_FIN), quand
// sa souris passée sur les écrans d'ici mène le geste ; ou celui du relâchement de la souris d'ici, quand son appui
// sur un miroir est parti vers l'autre poste.

static volatile LONG numero_miroir_depuis = 0, miroir_depuis_abandonne = 0, miroir_depuis_depose = 0;
// L'ordre viendra du relâchement de la souris d'ici (prendre_fin_glisser_miroir_mene_ici)
static volatile LONG miroir_depuis_fin_ici = 0;
// Le glisser d'origine est parti d'un contrôle XAML (DEBUT_SOURCE_XAML)
static volatile LONG miroir_depuis_xaml = 0;
// Souris qui mène le geste (MESSAGE_LANCER_MIROIR_DEPUIS)
enum { MENE_PAR_LA_SOURIS_DE_L_AUTRE, MENE_PAR_LA_SOURIS_D_ICI };
// Bouton relâché ici sans ordre encore reçu : l'ordre suit de peu, sinon le glisser miroir est abandonné
#define ATTENTE_ORDRE_MS 2000
static ULONGLONG relachement_sans_ordre;
// Le glisser miroir a vu Échap, ou se l'est vu remettre (poster_echap_au_glisser_miroir)
static volatile LONG miroir_depuis_echap;
// Glisser miroir mené par les cibles : la frappe retenue par le crochet ne leur parvient pas
static volatile LONG miroir_depuis_par_les_cibles;
// Glisser vide (objet_sans_contenu) : aucun effet permis, et jamais déposé, même sur une fenêtre qui l'accepterait
static int miroir_depuis_vide;
// Dernier effet rapporté à l'autre poste, 0xFF avant le premier
static uint8_t effet_depuis_envoye;
// 1 si la fenêtre survolée accepte la copie ; lu par d'autres fils
static volatile LONG depot_depuis_permis;
// Dernier point envoyé par l'autre poste pour ce glisser, quand il survole le miroir d'une fenêtre d'ici (repère
// d'ici), sous verrou_point_reproduit
static SRWLOCK verrou_point_reproduit = SRWLOCK_INIT;
static POINT point_reproduit;
static int point_reproduit_connu;
// Tours de la boucle passés à attendre, avant le dépôt, qu'elle ait vu le curseur bouger jusqu'à ce point
static int tours_avant_depot;
#define TOURS_MAX_AVANT_DEPOT 20
// Mouvement joué avant le dépôt : un point à côté, puis le point voulu, chacun vu à son tour par la boucle ; elle
// fait encore un tour au point voulu, où elle survole la fenêtre, avant de déposer
enum { MOUVEMENT_A_JOUER, MOUVEMENT_A_COTE, MOUVEMENT_AU_POINT, MOUVEMENT_VU };
static int mouvement_avant_depot;

// Point que la boucle du glisser traite : celui de son message, ou le curseur quand les cibles la mènent
static POINT point_de_la_boucle(void)
{
    POINT p = { 0, 0 };
    if (InterlockedCompareExchange(&miroir_depuis_par_les_cibles, 0, 0)) {
        GetCursorPos(&p);
    } else {
        DWORD pos = GetMessagePos();
        p.x = (short)LOWORD(pos);
        p.y = (short)HIWORD(pos);
    }
    return p;
}

// Point envoyé par l'autre poste où le dépôt doit se faire ; 0 si le curseur d'ici suit déjà sa souris
static int point_du_depot(POINT *voulu)
{
    AcquireSRWLockShared(&verrou_point_reproduit);
    *voulu = point_reproduit;
    int connu = point_reproduit_connu && !souris_de_l_autre_ici();
    ReleaseSRWLockShared(&verrou_point_reproduit);
    return connu;
}

// L'effet de la fenêtre survolée part à l'autre poste : le vrai glisser, au-dessus du miroir de cette fenêtre, le
// montre (le miroir n'annonce rien, ce glisser miroir sert la vraie fenêtre)
static void rapporter_effet_miroir_depuis(DWORD effet)
{
    uint8_t e = (effet & DROPEFFECT_COPY) ? GLISSER_EFFET_COPIE : GLISSER_EFFET_AUCUN;
    InterlockedExchange(&depot_depuis_permis, e == GLISSER_EFFET_COPIE);
    if (e == effet_depuis_envoye)
        return;
    effet_depuis_envoye = e;
    envoyer_effet((uint32_t)InterlockedCompareExchange(&numero_miroir_depuis, 0, 0), e);
}

static HRESULT STDMETHODCALLTYPE retour_effet_miroir_depuis(IDropSource *s, DWORD effet)
{
    (void)s;
    rapporter_effet_miroir_depuis(effet);
    return DRAGDROP_S_USEDEFAULTCURSORS;
}

static HRESULT STDMETHODCALLTYPE continuer_miroir_depuis(IDropSource *s, BOOL echap, DWORD touches)
{
    (void)s;
    InterlockedExchange(&touches_vues, (LONG)touches);
    if (premiere_consultation) {
        premiere_consultation = 0;
        ShowWindow(fenetre_depart, SW_HIDE);
    }
    if (echap)
        InterlockedExchange(&miroir_depuis_echap, 1);
    if (echap || InterlockedCompareExchange(&miroir_depuis_echap, 0, 0) ||
        InterlockedCompareExchange(&miroir_depuis_abandonne, 0, 0))
        return DRAGDROP_S_CANCEL;
    if (InterlockedCompareExchange(&miroir_depuis_depose, 0, 0)) {
        if (miroir_depuis_vide)
            return DRAGDROP_S_CANCEL;
        // Souris de l'autre sur un miroir chez lui : le curseur d'ici a pu être remis à sa place, puis ramené
        // au dernier point envoyé sans que la boucle du glisser le voie bouger ; elle déposerait là où elle l'a vu
        // en dernier. Un mouvement jusqu'au point voulu lui est joué, et le dépôt attend qu'elle l'ait vu.
        POINT voulu, p = point_de_la_boucle();
        if (point_du_depot(&voulu) && mouvement_avant_depot != MOUVEMENT_VU &&
            tours_avant_depot++ < TOURS_MAX_AVANT_DEPOT) {
            // Deux déplacements joués d'affilée n'en font qu'un pour la boucle :
            // chacun attend qu'elle ait vu le précédent
            switch (mouvement_avant_depot) {
            case MOUVEMENT_A_JOUER:
                rejouer(SOURIS_DEPLACEMENT, voulu.x + 1, voulu.y);
                mouvement_avant_depot = MOUVEMENT_A_COTE;
                break;
            case MOUVEMENT_A_COTE:
                if (p.x == voulu.x + 1 && p.y == voulu.y) {
                    rejouer(SOURIS_DEPLACEMENT, voulu.x, voulu.y);
                    mouvement_avant_depot = MOUVEMENT_AU_POINT;
                }
                break;
            case MOUVEMENT_AU_POINT:
                if (p.x == voulu.x && p.y == voulu.y)
                    mouvement_avant_depot = MOUVEMENT_VU;
                break;
            }
            return S_OK;
        }
        retirer_vignette(objet_miroir_depuis);
        return DRAGDROP_S_DROP;
    }
    if (touches & MK_LBUTTON)
        relachement_sans_ordre = 0;
    else if (!relachement_sans_ordre)
        relachement_sans_ordre = GetTickCount64();
    else if (GetTickCount64() - relachement_sans_ordre > ATTENTE_ORDRE_MS)
        return DRAGDROP_S_CANCEL;
    return S_OK;
}

// Donnée de type HGLOBAL rangée sous ce format dans l'objet, copiée dans valeur si elle fait au moins taille octets
static int lire_donnee(IDataObject *objet, const WCHAR *nom, void *valeur, SIZE_T taille)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(nom), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM support;
    if (!objet || FAILED(IDataObject_GetData(objet, &format, &support)))
        return 0;
    int lue = 0;
    const void *p = support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= taille
                        ? GlobalLock(support.hGlobal) : NULL;
    if (p) {
        memcpy(valeur, p, taille);
        GlobalUnlock(support.hGlobal);
        lue = 1;
    }
    ReleaseStgMedium(&support);
    return lue;
}

// Envoie à l'autre poste chaque nouvelle description du dépôt (« Copier vers… ») lue dans l'objet du glisser de
// l'autre mené ici : la cible du miroir de la fenêtre survolée l'écrit chez lui dans le glisser d'origine
static void envoyer_description_miroir_vers(void)
{
    DROPDESCRIPTION lue;
    DescriptionGlisser d = { DESCRIPTION_GLISSER_AUCUNE, "", "" };
    if (objet_miroir_vers && lire_donnee(objet_miroir_vers, CFSTR_DROPDESCRIPTION, &lue, sizeof lue) &&
        lue.type >= 0 && lue.type <= DESCRIPTION_GLISSER_GENRE_MAX) {
        d.genre = lue.type;
        en_utf8_borne(lue.szMessage, d.message, sizeof d.message);
        en_utf8_borne(lue.szInsert, d.insere, sizeof d.insere);
    }
    if (d.genre == description_vers_envoyee.genre && strcmp(d.message, description_vers_envoyee.message) == 0 &&
        strcmp(d.insere, description_vers_envoyee.insere) == 0)
        return;
    uint8_t message[TAILLE_MAX_DESCRIPTION_GLISSER];
    size_t taille = ecrire_description_glisser(&d, message, sizeof message);
    if (taille && envoyer_message(poste.liaison, MESSAGE_GLISSER_DESCRIPTION, message, (uint32_t)taille)) {
        description_vers_envoyee = d;
        printf("Glisser n° %u de l'autre poste : description du dépôt envoyée, genre %d, « %s », inséré « %s »\n",
               numero_actif & ~NUMERO_GLISSER, (int)d.genre, d.message, d.insere);
    }
}

// Quand la cible survolée a écrit une description valable (« Copier vers… »), la fenêtre de l'image ne l'affiche
// que sur demande de la source (WM_USER + 2, wParam 0) ; la source pose alors elle-même la flèche
// (sonde_taille_image_glisser). Sans description, les curseurs habituels du glisser.
static HRESULT STDMETHODCALLTYPE retour_miroir_depuis(IDropSource *s, DWORD effet)
{
    (void)s;
    rapporter_effet_miroir_depuis(effet);
    if (InterlockedCompareExchange(&fleche_gardee, 0, 0)) {
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        return S_OK;
    }
    DROPDESCRIPTION description;
    DWORD fenetre_image;
    if (!lire_donnee(objet_miroir_depuis, CFSTR_DROPDESCRIPTION, &description, sizeof description) ||
        description.type == DROPIMAGE_INVALID ||
        !lire_donnee(objet_miroir_depuis, L"DragWindow", &fenetre_image, sizeof fenetre_image))
        return DRAGDROP_S_USEDEFAULTCURSORS;
    SendMessageW((HWND)(ULONG_PTR)fenetre_image, WM_USER + 2, 0, 0);
    SetCursor(LoadCursorW(NULL, IDC_ARROW));
    return S_OK;
}

static IDropSourceVtbl TABLE_MIROIR_DEPUIS = { source_interface, source_ajouter, source_liberer,
                                               continuer_miroir_depuis, retour_miroir_depuis };
static IDropSource source_miroir_depuis = { &TABLE_MIROIR_DEPUIS };

static void envoyer_liberation(uint32_t numero)
{
    uint8_t message[TAILLE_LIBERATION_GLISSER];
    if (ecrire_liberation_glisser(numero, message, sizeof message))
        envoyer_message(poste.liaison, MESSAGE_GLISSER_LIBERE, message, sizeof message);
}

void marquer_image_cadre(IDataObject *objet, uint8_t options)
{
    if (!(options & IMAGE_GLISSER_CADRE))
        return;
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"UsingDefaultDragImage"), NULL, DVASPECT_CONTENT,
                         -1, TYMED_HGLOBAL };
    STGMEDIUM support = { TYMED_HGLOBAL };
    support.hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
    DWORD *valeur = support.hGlobal ? GlobalLock(support.hGlobal) : NULL;
    if (!valeur)
        return;
    *valeur = 1;
    GlobalUnlock(support.hGlobal);
    if (FAILED(IDataObject_SetData(objet, &format, &support, TRUE)))
        GlobalFree(support.hGlobal);
}

// Vignette de l'objet faite de l'image reçue pour ce glisser (MESSAGE_GLISSER_IMAGE) ; 0 sans elle
static int confier_vignette_recue(uint32_t numero, IDataObject *objet)
{
    AcquireSRWLockShared(&verrou_image);
    int confiee = points_recus && image_recue.numero == numero &&
                  confier_vignette(objet, points_recus, image_recue.largeur, image_recue.hauteur,
                                   identifiant_processus_cibles());
    ReleaseSRWLockShared(&verrou_image);
    return confiee;
}

// L'image qui accompagnait le curseur au début du glisser, sur l'autre poste, rendue à l'aide de Windows. Ses points
// sont déjà translucides ; l'aide les multiplie encore par 191/255 (constaté, sonde_image_glisser) : l'opération est
// d'abord défaite. Sans image reçue, le glisser n'en a pas.
static void donner_image(uint32_t numero, IDataObject *objet)
{
    AcquireSRWLockExclusive(&verrou_image);
    ImageGlisser image = image_recue;
    uint8_t *points = image_recue.numero == numero ? points_recus : NULL;
    if (points)
        points_recus = NULL;
    image_recue.numero = 0;
    numero_image_donnee = numero;
    ReleaseSRWLockExclusive(&verrou_image);
    if (!points) {
        printf("Glisser n° %u depuis un miroir : pas d'image reçue pour le curseur\n", numero & ~NUMERO_GLISSER);
        return;
    }
    BITMAPINFO info = { .bmiHeader = { sizeof(BITMAPINFOHEADER), image.largeur, -(LONG)image.hauteur, 1, 32,
                                       BI_RGB } };
    uint8_t *cible = NULL;
    HBITMAP bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&cible, NULL, 0);
    size_t octets = (size_t)image.largeur * image.hauteur * 4;
    size_t visibles = points_visibles(points, octets);
    for (size_t i = 0; bitmap && i < octets; i++) {
        uint32_t v = ((uint32_t)points[i] * 255 + 95) / 191;
        cible[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    confier_vignette(objet, points, image.largeur, image.hauteur, identifiant_processus_cibles());
    free(points);
    IDragSourceHelper *aide = NULL;
    HRESULT resultat = bitmap ? CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER,
                                                 &IID_IDragSourceHelper, (void **)&aide)
                              : E_OUTOFMEMORY;
    if (SUCCEEDED(resultat)) {
        // Sans cette autorisation, l'aide ne réserve pas sur l'image la place du texte de la cible (« Copier vers… »)
        IDragSourceHelper2 *aide2 = NULL;
        if (SUCCEEDED(IDragSourceHelper_QueryInterface(aide, &IID_IDragSourceHelper2, (void **)&aide2))) {
            IDragSourceHelper2_SetFlags(aide2, DSH_ALLOWDROPDESCRIPTIONTEXT);
            IDragSourceHelper2_Release(aide2);
        }
        SHDRAGIMAGE donnee = { { image.largeur, image.hauteur }, { image.x, image.y }, bitmap, CLR_NONE };
        resultat = IDragSourceHelper_InitializeFromBitmap(aide, &donnee, objet);
        IDragSourceHelper_Release(aide);
        if (SUCCEEDED(resultat))
            marquer_image_cadre(objet, image.options);
    }
    // L'aide garde l'image si elle l'accepte
    if (FAILED(resultat) && bitmap)
        DeleteObject(bitmap);
    SYSTEMTIME t;
    GetLocalTime(&t);
    printf("[%02u:%02u:%02u.%03u] Glisser n° %u depuis un miroir : image de %ux%u (points visibles %zu) %s%s\n",
           t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, numero & ~NUMERO_GLISSER, image.largeur, image.hauteur,
           visibles, SUCCEEDED(resultat) ? "reprise pour le curseur" : "refusée",
           SUCCEEDED(resultat) && (image.options & IMAGE_GLISSER_CADRE) ? ", avec le cadre du système" : "");
}

// L'appui de la souris qui mène le geste est resté chez l'autre poste, où le glisser d'origine vit jusqu'au relâchement
static void lancer_glisser_miroir_depuis(uint32_t numero, int mene_par, int source_elevee)
{
    uint32_t vu = numero & ~NUMERO_GLISSER;
    POINT p;
    GetCursorPos(&p);
    // Le texte d'une vraie cible d'un glisser précédent ne doit pas apparaître au-dessus des miroirs
    DescriptionGlisser aucune = { DESCRIPTION_GLISSER_AUCUNE, "", "" };
    transmettre_description_aux_cibles(&aucune);
    int par_les_cibles = glisser_mene_par_les_cibles(source_elevee);
    // Comme pour un glisser ordinaire, l'appui tombe sur une fenêtre de ce fil (sonde_glisser_bouton_tenu)
    if (!par_les_cibles) {
        appui_arrive = 0;
        SetWindowPos(fenetre_depart, HWND_TOPMOST, p.x - COTE_FENETRE_DEPART / 2, p.y - COTE_FENETRE_DEPART / 2,
                     COTE_FENETRE_DEPART, COTE_FENETRE_DEPART, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        // L'appui de l'utilisateur sur le miroir l'a aussi atteint, pour qu'il s'active : Windows voit le bouton
        // enfoncé, et un nouvel appui n'y changerait rien. Il est d'abord relâché.
        if (GetAsyncKeyState(VK_LBUTTON) & 0x8000)
            rejouer(SOURIS_RELACHEMENT, p.x, p.y);
        rejouer(SOURIS_APPUI, p.x, p.y);
        if (!attendre_que(appui_vu, ATTENTE_APPUI_MS))
            printf("Glisser n° %u depuis un miroir : appui simulé pas vu par la fenêtre de départ\n", vu);
    }
    IDataObject *objet = creer_objet_glisser(numero);
    if (!objet) {
        ShowWindow(fenetre_depart, SW_HIDE);
        InterlockedExchange(&numero_miroir_depuis, 0);
        envoyer_liberation(numero);
        return;
    }
    donner_image(numero, objet);
    miroir_depuis_vide = objet_sans_contenu(objet);
    premiere_consultation = 1;
    relachement_sans_ordre = 0;
    effet_depuis_envoye = 0xFF;
    InterlockedExchange(&depot_depuis_permis, 0);
    tours_avant_depot = 0;
    mouvement_avant_depot = MOUVEMENT_A_JOUER;
    AcquireSRWLockExclusive(&verrou_point_reproduit);
    point_reproduit_connu = 0;
    ReleaseSRWLockExclusive(&verrou_point_reproduit);
    InterlockedExchange(&miroir_depuis_echap, 0);
    DWORD effet = DROPEFFECT_NONE;
    printf("Glisser n° %u depuis un miroir : glisser miroir lancé ici en (%ld,%ld), fin %s\n", vu, p.x, p.y,
           mene_par == MENE_PAR_LA_SOURIS_D_ICI ? "au relâchement de la souris d'ici" : "sur ordre de l'autre poste");
    armer_reveil();
    objet_miroir_depuis = objet;
    // Enveloppe seulement pour sa trace, quand elle est demandée : elle ne voit que les appels de Windows, la source
    // lisant l'objet lui-même
    IDataObject *objet_donne = trace_enveloppe_demandee() ? envelopper_objet(objet, "glisser depuis un miroir") : objet;
    InterlockedExchange(&miroir_depuis_par_les_cibles, par_les_cibles);
    HRESULT resultat = par_les_cibles ? mener_par_les_cibles(objet, p, &effet, numero, 1, continuer_miroir_depuis,
                                                             retour_effet_miroir_depuis)
                                      : DoDragDrop(objet_donne, &source_miroir_depuis,
                                                   miroir_depuis_vide ? DROPEFFECT_NONE : DROPEFFECT_COPY, &effet);
    InterlockedExchange(&miroir_depuis_par_les_cibles, 0);
    if (objet_donne != objet)
        IDataObject_Release(objet_donne);
    objet_miroir_depuis = NULL;
    desarmer_reveil();
    finir_image_glisser_miroir();
    ShowWindow(fenetre_depart, SW_HIDE);
    int abandonne =InterlockedExchange(&miroir_depuis_abandonne, 0) != 0;
    int depose_sur_ordre = InterlockedExchange(&miroir_depuis_depose, 0) && resultat == DRAGDROP_S_DROP;
    InterlockedExchange(&numero_miroir_depuis, 0);
    InterlockedExchange(&miroir_depuis_fin_ici, 0);
    if (depose_sur_ordre)
        InterlockedIncrement(mene_par == MENE_PAR_LA_SOURIS_D_ICI
                                 ? &poste.compteurs.glissers_miroirs_deposes_au_relachement
                                 : &poste.compteurs.glissers_miroirs_deposes_sur_ordre);
    printf("Glisser n° %u depuis un miroir : %s%s\n", vu,
           abandonne && mene_par == MENE_PAR_LA_SOURIS_D_ICI
               ? "abandonné, relâché au-dessus d'un miroir ou d'un écran de l'autre"
           : abandonne                                                ? "abandonné, le glisser d'origine continue"
           : resultat == DRAGDROP_S_DROP && (effet & DROPEFFECT_COPY) ? "déposé ici, copie"
           : resultat == DRAGDROP_S_DROP                              ? "déposé, refusé par la cible"
           : resultat == DRAGDROP_S_CANCEL                            ? "abandonné"
                                                                       : "en échec",
           !depose_sur_ordre                         ? ""
           : mene_par == MENE_PAR_LA_SOURIS_D_ICI ? " (au relâchement)"
                                                     : " (sur ordre)");
    // Échap vu ici : le glisser d'origine, qui vit chez l'autre jusqu'au relâchement, n'en sait rien
    if (InterlockedExchange(&miroir_depuis_echap, 0) && !abandonne && !depose_sur_ordre) {
        uint8_t message[TAILLE_LIBERATION_GLISSER];
        if (ecrire_liberation_glisser(numero, message, sizeof message) &&
            envoyer_message(poste.liaison, MESSAGE_GLISSER_ECHAP, message, sizeof message))
            printf("Glisser n° %u depuis un miroir : Échap transmis à l'autre poste\n", vu);
    }
    // Le bouton simulé est encore enfoncé : il est relâché sur la fenêtre de départ, pour qu'aucune autre fenêtre ne
    // voie un clic
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
        GetCursorPos(&p);
        relachement_arrive = 0;
        SetWindowPos(fenetre_depart, HWND_TOPMOST, p.x - COTE_FENETRE_DEPART / 2, p.y - COTE_FENETRE_DEPART / 2,
                     COTE_FENETRE_DEPART, COTE_FENETRE_DEPART, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        rejouer(SOURIS_RELACHEMENT, p.x, p.y);
        if (!attendre_que(relachement_vu, ATTENTE_APPUI_MS))
            printf("Glisser n° %u depuis un miroir : relâchement simulé pas vu par la fenêtre de départ\n", vu);
        ShowWindow(fenetre_depart, SW_HIDE);
    }
    IDataObject_Release(objet);
}

// Fil du glisser, pendant DoDragDrop : l'image remplie par la source est rangée dans l'objet du glisser miroir, puis
// passée aux cibles, qui font relire l'image à la cible survolée et la rangent encore si elles tiennent l'objet
static void ranger_image_remplie(uint32_t numero)
{
    if (!objet_miroir_depuis || (uint32_t)InterlockedCompareExchange(&numero_miroir_depuis, 0, 0) != numero)
        return;
    AcquireSRWLockExclusive(&verrou_image);
    ImageGlisser image = image_recue;
    size_t octets = (size_t)image.largeur * image.hauteur * 4;
    uint8_t *copie = image.numero == numero && points_recus ? malloc(octets) : NULL;
    if (copie)
        memcpy(copie, points_recus, octets);
    ReleaseSRWLockExclusive(&verrou_image);
    if (!copie)
        return;
    donner_image(numero, objet_miroir_depuis);
    transmettre_origine_miroir(&image, copie);
    free(copie);
}

static LRESULT CALLBACK procedure_depart(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (message == WM_LBUTTONDOWN)
        appui_arrive = 1;
    if (message == WM_LBUTTONUP)
        relachement_arrive = 1;
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

static LRESULT CALLBACK procedure_glisser(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == MESSAGE_LANCER_MIROIR_VERS) {
        lancer_glisser_miroir_vers((uint32_t)wparam, lparam != 0);
        return 0;
    }
    if (message == MESSAGE_LANCER_MIROIR_DEPUIS) {
        lancer_glisser_miroir_depuis((uint32_t)wparam, (int)(lparam & ~SOURCE_ELEVEE_LANCEMENT),
                                     (lparam & SOURCE_ELEVEE_LANCEMENT) != 0);
        return 0;
    }
    if (message == MESSAGE_IMAGE_REMPLIE) {
        ranger_image_remplie((uint32_t)wparam);
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

static DWORD WINAPI faire_vivre_glisser(LPVOID parametre)
{
    (void)parametre;
    HRESULT ole = OleInitialize(NULL);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW classe = { .lpfnWndProc = procedure_glisser, .hInstance = instance, .lpszClassName = CLASSE_GLISSER };
    RegisterClassW(&classe);
    WNDCLASSW depart = { .lpfnWndProc = procedure_depart, .hInstance = instance,
                         .hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH), .lpszClassName = CLASSE_DEPART };
    RegisterClassW(&depart);
    if (SUCCEEDED(ole)) {
        fenetre_glisser = CreateWindowExW(0, CLASSE_GLISSER, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, instance, NULL);
        // Presque transparente : elle reçoit l'appui sans se voir
        fenetre_depart = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                         CLASSE_DEPART, L"", WS_POPUP, 0, 0, COTE_FENETRE_DEPART,
                                         COTE_FENETRE_DEPART, NULL, NULL, instance, NULL);
        if (fenetre_depart)
            SetLayeredWindowAttributes(fenetre_depart, 0, 1, LWA_ALPHA);
    }
    int pret = fenetre_glisser && fenetre_depart;
    SetEvent(fenetre_prete);
    if (pret) {
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (fenetre_depart)
        DestroyWindow(fenetre_depart);
    if (fenetre_glisser && IsWindow(fenetre_glisser))
        DestroyWindow(fenetre_glisser);
    fenetre_depart = fenetre_glisser = NULL;
    if (SUCCEEDED(ole))
        OleUninitialize();
    return 0;
}

// --- Messages reçus de l'autre poste

static void envoyer_fin(uint32_t numero, uint8_t issue);

static void recevoir_debut(const uint8_t *contenu, uint32_t longueur)
{
    DebutGlisser debut;
    if (!lire_debut_glisser(contenu, longueur, &debut) || !fenetre_glisser)
        return;
    noter_formats_glisser(&debut);
    if (debut.sens == GLISSER_DEPUIS_MIROIR) {
        // La souris de l'autre poste peut être sur les écrans d'ici : son appui est resté chez lui, et elle enverra son
        // relâchement. Ou celle d'ici mène le geste, son appui sur un miroir parti vers l'autre poste.
        int par_l_autre = souris_de_l_autre_ici();
        int mene_ici = !par_l_autre && gauche_d_ici_chez_l_autre();
        InterlockedExchange(&miroir_depuis_abandonne, 0);
        InterlockedExchange(&miroir_depuis_depose, 0);
        InterlockedExchange(&miroir_depuis_fin_ici, mene_ici);
        InterlockedExchange(&miroir_depuis_xaml, debut.source_xaml);
        InterlockedExchange(&numero_miroir_depuis, (LONG)debut.numero);
        // Relâché entre-temps, ou geste mené par personne : un glisser miroir lancé quand même attendrait un ordre qui
        // ne viendra plus. Vérifié après l'avoir noté, que le relâchement voit sinon
        // (prendre_fin_glisser_miroir_mene_ici).
        if (!par_l_autre && !gauche_d_ici_chez_l_autre()) {
            InterlockedExchange(&numero_miroir_depuis, 0);
            InterlockedExchange(&miroir_depuis_fin_ici, 0);
            printf("Glisser n° %u depuis un miroir : bouton déjà relâché, pas de glisser miroir\n",
                   debut.numero & ~NUMERO_GLISSER);
            envoyer_liberation(debut.numero);
            return;
        }
        int mene_par = par_l_autre ? MENE_PAR_LA_SOURIS_DE_L_AUTRE : MENE_PAR_LA_SOURIS_D_ICI;
        // Source XAML : flèche gardée avant le lancement, par le même tube, pour que les cibles le sachent dès le
        // premier survol (au-dessus d'une fenêtre élevée, la source n'est plus rappelée ensuite). Sinon rendue : celle
        // d'un glisser XAML précédent ne doit pas rester.
        garder_la_fleche(debut.source_xaml);
        PostMessageW(fenetre_glisser, MESSAGE_LANCER_MIROIR_DEPUIS, (WPARAM)debut.numero,
                     mene_par | (debut.source_elevee ? SOURCE_ELEVEE_LANCEMENT : 0));
        return;
    }
    AcquireSRWLockExclusive(&verrou_entrant);
    int occupe = depot_en_lecture;
    if (!occupe) {
        // Un glisser précédent encore en cours ici est abandonné : sa source le voit remplacé
        relacher_sous_verrou();
        numero_entrant = debut.numero;
        position_recue = 0;
        issue_entrante = -1;
    }
    ReleaseSRWLockExclusive(&verrou_entrant);
    if (occupe) {
        // Un seul glisser à la fois : celui-ci serait lancé une fois la lecture finie, bien après son dépôt
        envoyer_effet(debut.numero, GLISSER_EFFET_AUCUN);
        printf("Glisser n° %u de l'autre poste : refusé, le dépôt précédent est encore en lecture ici\n",
               debut.numero & ~NUMERO_GLISSER);
        return;
    }
    // Le glisser remplacé, s'il vit encore ici, doit voir le nouveau numéro
    reveiller_glisser();
    PostMessageW(fenetre_glisser, MESSAGE_LANCER_MIROIR_VERS, (WPARAM)debut.numero, debut.source_elevee);
}

static void recevoir_position(const uint8_t *contenu, uint32_t longueur)
{
    PositionGlisser p;
    if (!lire_position_glisser(contenu, longueur, &p))
        return;
    const Positions *pos = positions();
    AcquireSRWLockExclusive(&verrou_entrant);
    if (p.numero == numero_entrant && issue_entrante < 0) {
        x_entrant = p.x + pos->decalage_x;
        y_entrant = p.y + pos->decalage_y;
        position_recue = 1;
        if (bouton_enfonce)
            rejouer(SOURIS_DEPLACEMENT, x_entrant, y_entrant);
    }
    ReleaseSRWLockExclusive(&verrou_entrant);
    // Glisser miroir fini sur ordre, au-dessus de la vraie fenêtre dont l'autre poste survole le miroir : son curseur
    // la suit. Mené par la souris d'ici, il la suit déjà.
    if (p.numero && p.numero == (uint32_t)InterlockedCompareExchange(&numero_miroir_depuis, 0, 0) &&
        !InterlockedCompareExchange(&miroir_depuis_fin_ici, 0, 0)) {
        AcquireSRWLockExclusive(&verrou_point_reproduit);
        point_reproduit.x = p.x + pos->decalage_x;
        point_reproduit.y = p.y + pos->decalage_y;
        point_reproduit_connu = 1;
        ReleaseSRWLockExclusive(&verrou_point_reproduit);
        rejouer(SOURIS_DEPLACEMENT, p.x + pos->decalage_x, p.y + pos->decalage_y);
    }
}

static void recevoir_fin(const uint8_t *contenu, uint32_t longueur)
{
    FinGlisser fin;
    if (!lire_fin_glisser(contenu, longueur, &fin))
        return;
    if (fin.numero && (uint32_t)InterlockedCompareExchange(&numero_miroir_depuis, 0, 0) == fin.numero) {
        InterlockedExchange(fin.issue == GLISSER_DEPOSE ? &miroir_depuis_depose : &miroir_depuis_abandonne, 1);
        reveiller_glisser();
        SYSTEMTIME t;
        GetLocalTime(&t);
        printf("[%02u:%02u:%02u.%03u] Glisser n° %u depuis un miroir : %s ordonné par l'autre poste\n", t.wHour,
               t.wMinute, t.wSecond, t.wMilliseconds, fin.numero & ~NUMERO_GLISSER,
               fin.issue == GLISSER_DEPOSE ? "dépôt" : "abandon");
        return;
    }
    AcquireSRWLockExclusive(&verrou_entrant);
    if (fin.numero == numero_entrant && issue_entrante < 0) {
        // L'issue d'abord : la source, consultée au relâchement, sait alors s'il faut déposer
        issue_entrante = fin.issue;
        depot_en_lecture = fin.issue == GLISSER_DEPOSE && bouton_enfonce;
        instant_du_depot = GetTickCount64();
        relacher_sous_verrou();
    }
    ReleaseSRWLockExclusive(&verrou_entrant);
    reveiller_glisser();
}

static void recevoir_effet(const uint8_t *contenu, uint32_t longueur)
{
    ReponseGlisser reponse;
    if (!lire_effet_glisser(contenu, longueur, &reponse))
        return;
    // Effet de la fenêtre que survole la reproduction d'un glisser d'ici : gardé pour le miroir de cette fenêtre, et
    // donné aux cibles, celle de l'écran virtuel comprise, qui l'annonce à la source (signe et texte de son image)
    if (reponse.numero == (uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0)) {
        InterlockedExchange(&effet_reproduit, reponse.effet);
        AcquireSRWLockExclusive(&verrou_tube);
        ecrire_aux_cibles(TUBE_EFFET, &reponse.effet, 1, NULL, 0);
        ReleaseSRWLockExclusive(&verrou_tube);
        return;
    }
    uint32_t sortant = (uint32_t)InterlockedCompareExchange(&numero_sortant, 0, 0);
    printf("Glisser n° %u : chez l'autre poste, %s%s\n", reponse.numero & ~NUMERO_GLISSER,
           reponse.effet == GLISSER_EFFET_COPIE ? "copie acceptée" : "pas de copie",
           reponse.numero == sortant ? "" : " (glisser fini, ignoré)");
    if (reponse.numero != sortant)
        return;
    AcquireSRWLockExclusive(&verrou_tube);
    ecrire_aux_cibles(TUBE_EFFET, &reponse.effet, 1, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

// Échap a abandonné chez l'autre la reproduction d'un glisser d'ici : s'il vit encore jusqu'à un relâchement, de la
// souris d'ici ou de celle de l'autre, il reçoit Échap à son tour, sinon il pourrait encore déposer ici
static void recevoir_echap(const uint8_t *contenu, uint32_t longueur)
{
    uint32_t numero;
    if (!lire_liberation_glisser(contenu, longueur, &numero))
        return;
    int mene_ici = InterlockedCompareExchange(&ecran_mene_ici, 0, 0) != 0;
    int mene_par_l_autre = InterlockedCompareExchange(&ecran_mene_par_l_autre, 0, 0) != 0;
    int le_mien = numero == (uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0) &&
                  (mene_ici || mene_par_l_autre);
    printf("Glisser n° %u : Échap reçu de l'autre poste%s\n", numero & ~NUMERO_GLISSER,
           le_mien ? ", posté à la fenêtre source" : ", glisser déjà fini ici");
    if (le_mien)
        poster_echap_a_la_source(!mene_ici);
}

// Nouvelle image d'origine du glisser miroir, passée aux cibles qui tiennent son objet (TUBE_IMAGE_MIROIR_ORIGINE)
static void transmettre_origine_miroir(const ImageGlisser *image, const uint8_t *points)
{
    int32_t entete[5] = { image->largeur, image->hauteur, image->x, image->y, image->options & IMAGE_GLISSER_CADRE };
    AcquireSRWLockExclusive(&verrou_tube);
    ecrire_aux_cibles(TUBE_IMAGE_MIROIR_ORIGINE, entete, sizeof entete, points,
                      (uint32_t)image->largeur * image->hauteur * 4);
    ReleaseSRWLockExclusive(&verrou_tube);
    printf("Glisser n° %u depuis un miroir : image remplie par la source reçue (%ux%u), donnée au glisser miroir\n",
           image->numero & ~NUMERO_GLISSER, image->largeur, image->hauteur);
}

void recevoir_message_glisser(uint16_t type, const uint8_t *contenu, uint32_t longueur)
{
    switch (type) {
    case MESSAGE_GLISSER_DEBUT:
        recevoir_debut(contenu, longueur);
        break;
    case MESSAGE_GLISSER_POSITION:
        recevoir_position(contenu, longueur);
        break;
    case MESSAGE_GLISSER_FIN:
        recevoir_fin(contenu, longueur);
        break;
    case MESSAGE_GLISSER_ECHAP:
        recevoir_echap(contenu, longueur);
        break;
    case MESSAGE_GLISSER_EFFET:
        recevoir_effet(contenu, longueur);
        break;
    case MESSAGE_GLISSER_IMAGE: {
        ImageGlisser image;
        size_t octets;
        uint8_t *copie;
        if (!lire_image_glisser(contenu, longueur, &image) ||
            !(copie = malloc(octets = (size_t)image.largeur * image.hauteur * 4)))
            break;
        memcpy(copie, image.points, octets);
        size_t visibles_recus = points_visibles(copie, octets);
        image.points = NULL;
        InterlockedExchange(&largeur_derniere_image, image.largeur);
        InterlockedExchange(&hauteur_derniere_image, image.hauteur);
        // Image remplie par la source après le départ : elle devient l'image d'origine du glisser miroir en cours.
        // Une autre image la remplace pour l'instant : les cibles, qui tiennent l'objet, la gardent pour la rendre.
        // Sinon le fil du glisser la range lui-même dans l'objet : les cibles ne le tiennent qu'une fois le glisser
        // entré dans l'une d'elles.
        AcquireSRWLockExclusive(&verrou_image);
        int deja_donnee = image.numero && image.numero == numero_image_donnee;
        int en_cours = deja_donnee && (uint32_t)InterlockedCompareExchange(&numero_miroir_depuis, 0, 0) == image.numero;
        int aux_cibles = en_cours && InterlockedCompareExchange(&image_miroir_remplacee, 0, 0);
        if (!deja_donnee || (en_cours && !aux_cibles)) {
            free(points_recus);
            points_recus = copie;
            image_recue = image;
            copie = NULL;
        }
        ReleaseSRWLockExclusive(&verrou_image);
        {
            SYSTEMTIME t;
            GetLocalTime(&t);
            printf("[%02u:%02u:%02u.%03u] Glisser n° %u : image de %dx%d reçue (points visibles %zu) : %s\n", t.wHour,
                   t.wMinute, t.wSecond, t.wMilliseconds, image.numero & ~NUMERO_GLISSER, image.largeur,
                   image.hauteur, visibles_recus,
                   !deja_donnee ? "gardée pour le glisser miroir" : aux_cibles ? "aux cibles, qui tiennent l'objet"
                   : en_cours ? "à ranger par le fil du glisser" : "ignorée, glisser miroir fini");
        }
        if (aux_cibles)
            transmettre_origine_miroir(&image, copie);
        else if (en_cours)
            PostMessageW(fenetre_glisser, MESSAGE_IMAGE_REMPLIE, image.numero, 0);
        free(copie);
        break;
    }
    case MESSAGE_GLISSER_IMAGE_MONTREE:
        recevoir_image_glisser_montree(contenu, longueur);
        break;
    case MESSAGE_GLISSER_IMAGE_RANGEE:
        recevoir_image_rangee(contenu, longueur);
        break;
    case MESSAGE_GLISSER_DESCRIPTION:
        recevoir_description_glisser(contenu, longueur);
        break;
    }
}

void oublier_glisser(void)
{
    AcquireSRWLockExclusive(&verrou_entrant);
    if (issue_entrante < 0)
        issue_entrante = GLISSER_ABANDONNE;
    relacher_sous_verrou();
    ReleaseSRWLockExclusive(&verrou_entrant);
    InterlockedExchange(&numero_sortant, 0);
    InterlockedExchange(&numero_sortant_ecran, 0);
    InterlockedExchange(&ecran_mene_ici, 0);
    InterlockedExchange(&ecran_mene_par_l_autre, 0);
    // L'ordre de fin du glisser miroir n'arrivera plus
    if (InterlockedCompareExchange(&numero_miroir_depuis, 0, 0))
        InterlockedExchange(&miroir_depuis_abandonne, 1);
    reveiller_glisser();
    retirer_image_glisser_montree();
}

// --- Glissers d'ici, rapportés par le processus des cibles

static void envoyer_position(uint32_t numero, const PositionCible *p)
{
    PositionGlisser position = { numero, p->x, p->y, p->touches & GLISSER_TOUCHES_CONNUES };
    uint8_t message[TAILLE_POSITION_GLISSER];
    if (ecrire_position_glisser(&position, message, sizeof message))
        envoyer_message(poste.liaison, MESSAGE_GLISSER_POSITION, message, sizeof message);
}

static void envoyer_fin(uint32_t numero, uint8_t issue)
{
    FinGlisser fin = { numero, issue };
    uint8_t message[TAILLE_FIN_GLISSER];
    if (ecrire_fin_glisser(&fin, message, sizeof message))
        envoyer_message(poste.liaison, MESSAGE_GLISSER_FIN, message, sizeof message);
}

static void refuser_aux_cibles(void)
{
    uint8_t aucun = GLISSER_EFFET_AUCUN;
    AcquireSRWLockExclusive(&verrou_tube);
    ecrire_aux_cibles(TUBE_EFFET, &aucun, 1, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

// Image rangée par la source (DragImageBits : en-tête de 24 octets, lignes de bas en haut), remise de haut en bas et
// mise à l'échelle de l'écran de l'autre poste sous le curseur. Renvoie ses points, à libérer par free, ou NULL ;
// *image en reçoit la taille, la place du curseur et les options. dessin : taille rangée et échelles, pour le journal.
typedef struct {
    int largeur, hauteur;
    uint32_t ppp_ecran, ppp_dessin;
} DessinImage;

// Point de l'écran virtuel d'ici le plus proche du curseur : chacun reproduit un écran de l'autre poste, où l'image
// sera montrée. Le curseur peut être sur un écran réel d'ici (souris de l'autre poste qui y passe) : l'image ira
// alors sur l'écran de l'autre le plus proche, pas sur un écran à l'échelle de celui d'ici.
static POINT ecran_virtuel_le_plus_proche(POINT curseur)
{
    const Positions *pos = positions();
    Position p = ramener_dans_zones((Position){ curseur.x, curseur.y }, pos->zones_virtuelles, pos->nb_virtuels);
    return (POINT){ p.x, p.y };
}

static uint8_t *preparer_image_glisser(const uint8_t *bits, uint32_t taille, uint32_t numero, uint8_t options,
                                       ImageGlisser *image, DessinImage *dessin)
{
    int32_t entete[4];
    if (!bits || taille < 24)
        return NULL;
    memcpy(entete, bits, sizeof entete);
    int largeur = entete[0], hauteur = entete[1];
    size_t ligne = (size_t)largeur * 4;
    if (largeur <= 0 || hauteur <= 0 || largeur > COTE_MAX_IMAGE_GLISSER || hauteur > COTE_MAX_IMAGE_GLISSER ||
        taille != 24 + ligne * hauteur) {
        printf("Glisser n° %u : image du curseur écartée (%u octets, %dx%d)\n", numero & ~NUMERO_GLISSER, taille,
               largeur, hauteur);
        return NULL;
    }
    // Lignes remises de haut en bas
    uint8_t *points = malloc(ligne * hauteur);
    for (int y = 0; points && y < hauteur; y++)
        memcpy(points + ligne * y, bits + 24 + ligne * (hauteur - 1 - y), ligne);
    if (!points)
        return NULL;
    // Les points de l'image sont ceux du programme source, à l'échelle où il dessine (celle de sa fenêtre). Ramenée à
    // celle de l'écran de l'autre poste où elle sera montrée : c'est l'échelle de l'écran virtuel d'ici sous le
    // curseur, qui le reproduit. Ainsi 1/2 pour une fenêtre sur un écran réel d'ici à 200 %, l'autre poste à 100 % ;
    // 1/2 aussi pour un programme réglé sur l'échelle générale d'un poste à 200 %, sa fenêtre sur un écran virtuel à
    // 100 % (sonde_echelle_image) ; 1 pour un programme qui suit chaque écran, sa fenêtre sur un écran virtuel. La
    // fenêtre source est celle où le glisser a commencé, sous le dernier appui : rejoué pour l'autre poste, ou de
    // l'utilisateur d'ici. La fenêtre de l'image, elle, est créée par l'aide de la cible : son échelle ne dit rien de
    // la source.
    uint32_t ppp_ecran_image = 0, ppp_dessin_image = 0;
    HWND source = fenetre_du_dernier_appui();
    POINT curseur;
    UINT px = 0, py = 0;
    if (!InterlockedCompareExchange(&image_fabriquee, 0, 0) && source && IsWindow(source) && GetCursorPos(&curseur) &&
        SUCCEEDED(GetDpiForMonitor(MonitorFromPoint(ecran_virtuel_le_plus_proche(curseur), MONITOR_DEFAULTTONEAREST),
                                   MDT_EFFECTIVE_DPI, &px, &py))) {
        ppp_ecran_image = px;
        ppp_dessin_image = GetDpiForWindow(source);
    }
    *image = (ImageGlisser){ numero, (uint16_t)largeur, (uint16_t)hauteur, entete[2], entete[3], NULL, options };
    if (ppp_ecran_image && ppp_dessin_image && ppp_ecran_image != ppp_dessin_image) {
        int l = (int)(((int64_t)largeur * ppp_ecran_image + ppp_dessin_image / 2) / ppp_dessin_image);
        int h = (int)(((int64_t)hauteur * ppp_ecran_image + ppp_dessin_image / 2) / ppp_dessin_image);
        uint8_t *redimensionnes = l > 0 && h > 0 && l <= COTE_MAX_IMAGE_GLISSER && h <= COTE_MAX_IMAGE_GLISSER
                                      ? malloc((size_t)l * h * 4)
                                      : NULL;
        if (redimensionnes) {
            redimensionner_points(points, largeur, hauteur, redimensionnes, l, h);
            free(points);
            points = redimensionnes;
            image->largeur = (uint16_t)l;
            image->hauteur = (uint16_t)h;
            image->x = (int32_t)(((int64_t)entete[2] * ppp_ecran_image) / ppp_dessin_image);
            image->y = (int32_t)(((int64_t)entete[3] * ppp_ecran_image) / ppp_dessin_image);
        }
    }
    *dessin = (DessinImage){ largeur, hauteur, ppp_ecran_image, ppp_dessin_image };
    return points;
}

// Points visibles (opacité non nulle), pour le journal : une image toute transparente ne montre rien chez l'autre
static size_t points_visibles(const uint8_t *points, size_t octets)
{
    size_t visibles = 0;
    for (size_t i = 3; i < octets; i += 4)
        visibles += points[i] != 0;
    return visibles;
}

// Envoie l'image reçue des cibles pour ce glisser
static void envoyer_image_en_attente(uint32_t numero)
{
    uint8_t *bits = image_en_attente;
    uint32_t taille = taille_image_en_attente;
    image_en_attente = NULL;
    taille_image_en_attente = 0;
    ImageGlisser image;
    DessinImage dessin;
    uint8_t *points = preparer_image_glisser(bits, taille, numero, options_image_en_attente, &image, &dessin);
    free(bits);
    if (!points)
        return;
    int largeur = dessin.largeur, hauteur = dessin.hauteur;
    uint32_t ppp_dessin_image = dessin.ppp_dessin, ppp_ecran_image = dessin.ppp_ecran;
    size_t octets = (size_t)image.largeur * image.hauteur * 4;
    size_t visibles = points_visibles(points, octets);
    uint8_t *message = malloc(TAILLE_ENTETE_IMAGE_GLISSER + octets);
    if (message && ecrire_entete_image_glisser(&image, message)) {
        memcpy(message + TAILLE_ENTETE_IMAGE_GLISSER, points, octets);
        envoyer_message(poste.liaison, MESSAGE_GLISSER_IMAGE, message, (uint32_t)(TAILLE_ENTETE_IMAGE_GLISSER + octets));
        numero_image_envoyee_vide = visibles ? 0 : numero;
        SYSTEMTIME t;
        GetLocalTime(&t);
        printf("[%02u:%02u:%02u.%03u] Glisser n° %u : image de %dx%d (dessinée en %dx%d à %u ppp, écran à %u ppp, "
               "points visibles %zu%s) envoyée pour le curseur\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
               numero & ~NUMERO_GLISSER, image.largeur, image.hauteur, largeur, hauteur, ppp_dessin_image,
               ppp_ecran_image, visibles, image.options & IMAGE_GLISSER_CADRE ? ", avec le cadre du système" : "");
    }
    free(message);
    free(points);
}

// Image d'un glisser parti vide, remplie depuis par la source : elle part au glisser miroir de l'autre poste, qui n'a
// reçu que l'image vide. Elle vient d'une cible d'écran virtuel ou de la fenêtre de capture (bits « DragImageBits »).
static void envoyer_image_remplie(uint32_t options, const uint8_t *bits, uint32_t taille, const char *vue_par)
{
    uint32_t numero = (uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0);
    if (!numero || !(InterlockedCompareExchange(&ecran_mene_ici, 0, 0) ||
                     InterlockedCompareExchange(&ecran_mene_par_l_autre, 0, 0)) ||
        !taille)
        return;
    free(image_en_attente);
    image_en_attente = malloc(taille);
    taille_image_en_attente = 0;
    if (!image_en_attente)
        return;
    options_image_en_attente = (uint8_t)(options & IMAGE_GLISSER_CADRE);
    memcpy(image_en_attente, bits, taille);
    taille_image_en_attente = taille;
    printf("Glisser n° %u : image remplie par la source après le départ, vue par %s, renvoyée\n",
           numero & ~NUMERO_GLISSER, vue_par);
    envoyer_image_en_attente(numero);
}

// Image rangée vue par la fenêtre de capture : renvoyée au glisser miroir seulement s'il n'a reçu qu'une image vide
static void renvoyer_image_capturee(uint32_t options, const uint8_t *bits, uint32_t taille)
{
    uint32_t numero = (uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0);
    if (!numero || numero != numero_image_envoyee_vide)
        return;
    long visibles = 0;
    for (uint32_t i = 24 + 3; i < taille; i += 4)
        visibles += bits[i] != 0;
    if (visibles)
        envoyer_image_remplie(options, bits, taille, "la fenêtre de capture");
}

// Niveau du programme qui mène le glisser d'ici. Pendant un glisser, la fenêtre OLE de son fil tient la souris
// (sonde_source_glisser) : celle du fil de la fenêtre du dernier appui, sinon cette fenêtre elle-même. Une cible ne
// reçoit que l'objet du glisser, pas sa source.
static int source_du_glisser_elevee(void)
{
    HWND appuyee = fenetre_du_dernier_appui();
    if (!appuyee)
        return 0;
    GUITHREADINFO infos = { sizeof infos };
    DWORD fil = GetWindowThreadProcessId(appuyee, NULL);
    HWND tenue = fil && GetGUIThreadInfo(fil, &infos) && infos.hwndCapture ? infos.hwndCapture : appuyee;
    return fenetre_d_un_programme_eleve(tenue);
}

// Le glisser d'ici est reproduit chez l'autre jusqu'au vrai relâchement, que la souris soit celle d'ici ou de l'autre
static int glisser_reproduit_chez_l_autre(void)
{
    return InterlockedCompareExchange(&numero_sortant_ecran, 0, 0) &&
           (InterlockedCompareExchange(&ecran_mene_ici, 0, 0) ||
            InterlockedCompareExchange(&ecran_mene_par_l_autre, 0, 0));
}

// Un glisser d'une fenêtre d'ici entre dans la cible d'un écran virtuel : l'autre poste, où est la souris, le reproduit
static void traiter_entree_ecran(const uint8_t *contenu, uint32_t longueur)
{
    InterlockedExchange(&dans_cible_ecran, 1);
    if (sortie_cible_ecran)
        ResetEvent(sortie_cible_ecran);
    // Glisser déjà reproduit par l'autre, qui revient dans la cible après être passé au-dessus d'une fenêtre d'ici : le
    // glisser miroir de l'autre poste continue. La cible, rentrée, propose la copie en attendant l'effet de l'autre ;
    // celui-ci ne le renvoie qu'à son prochain changement : son dernier effet est redonné aux cibles, sinon le glisser
    // d'ici montrerait « Copier » au-dessus d'une fenêtre qui refuse.
    if (glisser_reproduit_chez_l_autre()) {
        uint8_t effet = (uint8_t)InterlockedCompareExchange(&effet_reproduit, 0, 0);
        AcquireSRWLockExclusive(&verrou_tube);
        ecrire_aux_cibles(TUBE_EFFET, &effet, 1, NULL, 0);
        ReleaseSRWLockExclusive(&verrou_tube);
        return;
    }
    DebutGlisser debut = { 0, GLISSER_DEPUIS_MIROIR };
    debut.source_elevee = (uint8_t)source_du_glisser_elevee();
    debut.source_xaml = (uint8_t)glisser_d_ici_xaml();
    uint32_t numero = preparer_glisser(contenu + TAILLE_POSITION_CIBLE, longueur - TAILLE_POSITION_CIBLE, &debut);
    uint8_t message[TAILLE_MAX_DEBUT_GLISSER];
    size_t taille_message = numero ? ecrire_debut_glisser(&debut, message, sizeof message) : 0;
    // Glisser commencé ici par la souris d'ici, passée sur l'autre poste : son relâchement lui parviendra aussi
    if (numero)
        envoyer_relachement_local_a_l_autre();
    // L'image d'abord : l'autre poste en a besoin dès qu'il reproduit le glisser
    if (numero)
        envoyer_image_en_attente(numero);
    if (!taille_message || !envoyer_message(poste.liaison, MESSAGE_GLISSER_DEBUT, message, (uint32_t)taille_message))
        return;
    // Souris prêtée : le glisser est rejoué ici pour la souris de l'autre poste
    int mene_ici = !souris_pretee_a_l_autre();
    InterlockedExchange(&ecran_mene_ici, mene_ici);
    InterlockedExchange(&sur_cible_au_relachement, 0);
    InterlockedExchange(&ecran_mene_par_l_autre, !mene_ici);
    InterlockedExchange(&effet_reproduit, GLISSER_EFFET_AUCUN);
    InterlockedExchange(&dans_miroir_reproduit, 0);
    InterlockedExchange(&numero_sortant_ecran, (LONG)numero);
    printf("Glisser n° %u : sorti d'un miroir chez l'autre poste, qui le reproduit ; fin au vrai relâchement, %s%s%s\n",
           numero & ~NUMERO_GLISSER, mene_ici ? "ici" : "chez l'autre", debut.source_elevee ? " ; source élevée" : "",
           debut.source_xaml ? " ; source XAML" : "");
}

// Refus de l'autre poste tenu pour établi : au départ, son premier effet n'est pas encore arrivé
#define ATTENTE_REFUS_MS 200

int image_donnee_au_glisser_de_l_autre(void)
{
    static ULONGLONG refus_depuis;
    int donnee = InterlockedCompareExchange(&image_fabriquee, 0, 0) &&
                 InterlockedCompareExchange(&dans_cible_ecran, 0, 0) && glisser_reproduit_chez_l_autre();
    if (!donnee || InterlockedCompareExchange(&effet_reproduit, 0, 0) != GLISSER_EFFET_AUCUN) {
        refus_depuis = 0;
        return donnee;
    }
    ULONGLONG maintenant = GetTickCount64();
    if (!refus_depuis)
        refus_depuis = maintenant;
    return maintenant - refus_depuis < ATTENTE_REFUS_MS;
}

// Glisser qui n'est mené ni par la souris d'ici ni par celle de l'autre : il finit en quittant la cible, ou par son
// dépôt. Les autres vivent jusqu'au vrai relâchement.
static void finir_glisser_ecran(const char *comment)
{
    InterlockedExchange(&dans_cible_ecran, 0);
    if (sortie_cible_ecran)
        SetEvent(sortie_cible_ecran);
    if (InterlockedCompareExchange(&ecran_mene_ici, 0, 0) || InterlockedCompareExchange(&ecran_mene_par_l_autre, 0, 0))
        return;
    uint32_t numero = (uint32_t)InterlockedExchange(&numero_sortant_ecran, 0);
    if (!numero)
        return;
    printf("Glisser n° %u : %s sur la cible d'un écran virtuel, refusé ici\n", numero & ~NUMERO_GLISSER, comment);
}

uint32_t prendre_fin_glisser_mene_ici(uint8_t *issue)
{
    if (!InterlockedCompareExchange(&ecran_mene_ici, 0, 0))
        return 0;
    uint32_t numero = (uint32_t)InterlockedExchange(&numero_sortant_ecran, 0);
    InterlockedExchange(&ecran_mene_ici, 0);
    // Sur le miroir d'une fenêtre de l'autre, son glisser miroir est au-dessus de la vraie fenêtre : il y dépose
    int dans_miroir = InterlockedExchange(&dans_miroir_reproduit, 0) != 0;
    *issue = InterlockedCompareExchange(&dans_cible_ecran, 0, 0) || dans_miroir ? GLISSER_DEPOSE : GLISSER_ABANDONNE;
    return numero;
}

void envoyer_fin_glisser_mene_ici(uint32_t numero, uint8_t issue, int echap)
{
    envoyer_fin(numero, issue);
    printf("Glisser n° %u : %s, %s ordonné à l'autre poste\n", numero & ~NUMERO_GLISSER,
           echap                     ? "Échap frappé ici"
           : issue == GLISSER_DEPOSE ? "relâché sur la cible d'un écran virtuel"
                                     : "relâché au-dessus d'une fenêtre d'ici",
           issue == GLISSER_DEPOSE ? "dépôt" : "abandon");
}

int prendre_fin_glisser_miroir_mene_ici(void)
{
    if (!InterlockedExchange(&miroir_depuis_fin_ici, 0) || !InterlockedCompareExchange(&numero_miroir_depuis, 0, 0))
        return 0;
    // Au-dessus d'un miroir ou d'un écran de l'autre, c'est le glisser d'origine, chez l'autre, qui est dessous ;
    // sauf sur une fenêtre d'ici posée sur l'écran de l'autre : son miroir chez l'autre laisse ce glisser la servir
    POINT p = { 0, 0 };
    GetCursorPos(&p);
    int depot = !point_sur_un_miroir(p) && (!point_sur_un_ecran_virtuel(p) || point_dans_zones_recues(p));
    InterlockedExchange(depot ? &miroir_depuis_depose : &miroir_depuis_abandonne, 1);
    reveiller_glisser();
    return depot;
}

void noter_relachement_de_l_autre(void)
{
    if (InterlockedCompareExchange(&ecran_mene_par_l_autre, 0, 0) &&
        InterlockedCompareExchange(&numero_sortant_ecran, 0, 0))
        InterlockedExchange(&sur_cible_au_relachement, InterlockedCompareExchange(&dans_cible_ecran, 0, 0));
}

void finir_glisser_mene_par_l_autre(void)
{
    if (!InterlockedExchange(&ecran_mene_par_l_autre, 0))
        return;
    InterlockedExchange(&dans_miroir_reproduit, 0);
    uint32_t numero = (uint32_t)InterlockedExchange(&numero_sortant_ecran, 0);
    int sur_la_cible = InterlockedExchange(&sur_cible_au_relachement, 0) != 0;
    if (!numero)
        return;
    // Le curseur d'ici sera rendu à sa place ensuite : la boucle du glisser doit d'abord avoir traité le relâchement,
    // sinon elle déposerait là-bas, sur une fenêtre d'ici
    int sorti = 1;
    if (sur_la_cible && sortie_cible_ecran)
        sorti = WaitForSingleObject(sortie_cible_ecran, ATTENTE_SORTIE_CIBLE_MS) == WAIT_OBJECT_0;
    if (!sorti)
        printf("Glisser n° %u : toujours sur la cible de refus %d ms après le relâchement\n", numero & ~NUMERO_GLISSER,
               ATTENTE_SORTIE_CIBLE_MS);
    if (sur_la_cible)
        InterlockedIncrement(&poste.compteurs.glissers_vivants_au_relachement);
    printf("Glisser n° %u : relâché par la souris de l'autre poste %s\n", numero & ~NUMERO_GLISSER,
           sur_la_cible ? "sur la cible de refus, qui ne prend rien" : "au-dessus d'une fenêtre d'ici");
}

static void traiter_entree(const uint8_t *contenu, uint32_t longueur)
{
    PositionCible p;
    if (!lire_position_cible(contenu, longueur, &p))
        return;
    if (p.rang >= PREMIERE_CIBLE_ECRAN) {
        traiter_entree_ecran(contenu, longueur);
        return;
    }
    uint32_t ancien = (uint32_t)InterlockedExchange(&numero_sortant, 0);
    if (ancien)
        envoyer_fin(ancien, GLISSER_ABANDONNE);
    if (glisser_reproduit_chez_l_autre()) {
        if (!InterlockedExchange(&dans_miroir_reproduit, 1))
            printf("Glisser n° %u : entré dans un miroir, déjà reproduit chez l'autre poste\n",
                   (uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0) & ~NUMERO_GLISSER);
        uint8_t effet = (uint8_t)InterlockedCompareExchange(&effet_reproduit, 0, 0);
        AcquireSRWLockExclusive(&verrou_tube);
        ecrire_aux_cibles(TUBE_EFFET, &effet, 1, NULL, 0);
        ReleaseSRWLockExclusive(&verrou_tube);
        envoyer_position((uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0), &p);
        return;
    }
    DebutGlisser debut = { 0, GLISSER_VERS_MIROIR };
    debut.source_elevee = (uint8_t)source_du_glisser_elevee();
    uint32_t numero = preparer_glisser(contenu + TAILLE_POSITION_CIBLE, longueur - TAILLE_POSITION_CIBLE, &debut);
    uint8_t message[TAILLE_MAX_DEBUT_GLISSER];
    size_t taille_message = numero ? ecrire_debut_glisser(&debut, message, sizeof message) : 0;
    // L'image d'abord, lue par la cible qui annonce l'entrée : l'autre poste en fait la vignette du glisser qu'il
    // reproduit, dès son début
    if (taille_message && image_en_attente && rang_image_en_attente == p.rang)
        envoyer_image_en_attente(numero);
    if (!taille_message || !envoyer_message(poste.liaison, MESSAGE_GLISSER_DEBUT, message, (uint32_t)taille_message)) {
        refuser_aux_cibles();
        return;
    }
    InterlockedExchange(&numero_sortant, (LONG)numero);
    envoyer_position(numero, &p);
    printf("Glisser n° %u : entré dans un miroir en (%ld,%ld)%s\n", numero & ~NUMERO_GLISSER, (long)p.x, (long)p.y,
           debut.source_elevee ? ", source élevée" : "");
}

static void traiter_position(uint8_t type, const uint8_t *contenu, uint32_t longueur)
{
    PositionCible p;
    if (!lire_position_cible(contenu, longueur, &p))
        return;
    if (p.rang >= PREMIERE_CIBLE_ECRAN) {
        if (type == TUBE_DEPOT)
            finir_glisser_ecran("déposé");
        return;
    }
    uint32_t numero = (uint32_t)InterlockedCompareExchange(&numero_sortant, 0, 0);
    if (!numero) {
        // Miroir d'une fenêtre que le glisser miroir de l'autre poste sert : il la survole au même point
        if (InterlockedCompareExchange(&dans_miroir_reproduit, 0, 0))
            envoyer_position((uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0), &p);
        return;
    }
    envoyer_position(numero, &p);
    if (type == TUBE_DEPOT) {
        InterlockedExchange(&numero_sortant, 0);
        envoyer_fin(numero, GLISSER_DEPOSE);
        printf("Glisser n° %u : déposé sur un miroir en (%ld,%ld)\n", numero & ~NUMERO_GLISSER, (long)p.x,
               (long)p.y);
    }
}

static void traiter_sortie(void)
{
    InterlockedExchange(&dans_miroir_reproduit, 0);
    uint32_t numero = (uint32_t)InterlockedExchange(&numero_sortant, 0);
    if (!numero)
        return;
    envoyer_fin(numero, GLISSER_ABANDONNE);
    printf("Glisser n° %u : sorti du miroir, abandonné chez l'autre poste\n", numero & ~NUMERO_GLISSER);
}

// --- Fenêtre de capture du glisser

static int (*reechelle_voulue)(void);

void regler_reechelle_image_glisser(int (*voulue)(void))
{
    reechelle_voulue = voulue;
}

// Échelle où la source a rangé son image, celle de sa fenêtre (preparer_image_glisser) ; 0 : pas de remise à l'échelle
static uint32_t ppp_rangee_par_la_source(void)
{
    HWND source = fenetre_du_dernier_appui();
    return source && IsWindow(source) && (!reechelle_voulue || reechelle_voulue()) ? GetDpiForWindow(source) : 0;
}

int demander_capture_glisser(void)
{
    uint8_t rectangles[MAX_CAPTURES * 16];
    const Positions *pos = positions();
    int n = pos->nb_virtuels < MAX_CAPTURES ? pos->nb_virtuels : MAX_CAPTURES;
    // Redemandée à chaque tic sans cible : les réglages ne sont alors pas relus
    if (n == 0 || !InterlockedCompareExchange(&ordinaires.nb, 0, 0))
        return 0;
    for (int i = 0; i < n; i++) {
        Zone z = pos->zones_virtuelles[i];
        int32_t r[4] = { z.gauche, z.haut, z.droite, z.bas };
        memcpy(rectangles + i * 16, r, sizeof r);
    }
    uint32_t ppp_rangee = ppp_rangee_par_la_source();
    AcquireSRWLockExclusive(&verrou_tube);
    int demande = ordinaires.vers && ecrire_tube_cibles(ordinaires.vers, TUBE_CAPTURE_POSER, &ppp_rangee,
                                                        sizeof ppp_rangee, rectangles, (uint32_t)n * 16);
    ReleaseSRWLockExclusive(&verrou_tube);
    return demande;
}

void finir_capture_glisser(void)
{
    AcquireSRWLockExclusive(&verrou_tube);
    if (ordinaires.vers)
        ecrire_tube_cibles(ordinaires.vers, TUBE_CAPTURE_FIN, NULL, 0, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

void annoncer_bouton_relache_aux_cibles(void)
{
    AcquireSRWLockExclusive(&verrou_tube);
    if (ordinaires.vers)
        ecrire_tube_cibles(ordinaires.vers, TUBE_BOUTON_RELACHE, NULL, 0, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

// Image rangée lue par la fenêtre de capture : mise à l'échelle comme celle d'une cible d'écran virtuel, et confiée,
// prête à partir, à image_glisser_montree.c
static void preparer_image_rangee(const uint8_t *bits, uint32_t taille, uint8_t options)
{
    ImageGlisser image;
    DessinImage dessin;
    uint8_t *points = preparer_image_glisser(bits, taille, NUMERO_GLISSER, options, &image, &dessin);
    if (!points)
        return;
    size_t octets = (size_t)image.largeur * image.hauteur * 4;
    uint8_t *message = malloc(TAILLE_ENTETE_IMAGE_GLISSER + octets);
    if (message && ecrire_entete_image_glisser(&image, message)) {
        memcpy(message + TAILLE_ENTETE_IMAGE_GLISSER, points, octets);
        SYSTEMTIME t;
        GetLocalTime(&t);
        printf("[%02u:%02u:%02u.%03u] Capture du glisser : image rangée de %dx%d (dessinée en %dx%d à %u ppp, écran à "
               "%u ppp, points visibles %zu%s)\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, image.largeur,
               image.hauteur, dessin.largeur, dessin.hauteur, dessin.ppp_dessin, dessin.ppp_ecran,
               points_visibles(points, octets), options & IMAGE_GLISSER_CADRE ? ", avec le cadre du système" : "");
        noter_image_rangee(message, (uint32_t)(TAILLE_ENTETE_IMAGE_GLISSER + octets));
        message = NULL;
    }
    free(message);
    free(points);
}

// Texte UTF-16 d'au plus MAX_PATH caractères, terminé ou non, en UTF-8 terminé
static void en_utf8_borne(const WCHAR *texte, char *cible, int taille)
{
    WCHAR copie[MAX_PATH + 1];
    memcpy(copie, texte, MAX_PATH * sizeof(WCHAR));
    copie[MAX_PATH] = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, copie, -1, cible, taille, NULL, NULL))
        cible[0] = 0;
}

static void transmettre_description_capturee(const uint8_t *contenu, uint32_t longueur)
{
    if (longueur != TAILLE_DESCRIPTION_CAPTURE)
        return;
    static DescriptionGlisser d;
    WCHAR texte[MAX_PATH];
    memcpy(&d.genre, contenu, 4);
    if (d.genre < DESCRIPTION_GLISSER_AUCUNE || d.genre > DESCRIPTION_GLISSER_GENRE_MAX)
        d.genre = DESCRIPTION_GLISSER_AUCUNE;
    memcpy(texte, contenu + 4, sizeof texte);
    en_utf8_borne(texte, d.message, TAILLE_MAX_TEXTE_DESCRIPTION);
    memcpy(texte, contenu + 4 + sizeof texte, sizeof texte);
    en_utf8_borne(texte, d.insere, TAILLE_MAX_TEXTE_DESCRIPTION);
    if (d.genre == DESCRIPTION_GLISSER_AUCUNE)
        d.message[0] = d.insere[0] = 0;
    static uint8_t message[TAILLE_MAX_DESCRIPTION_GLISSER];
    size_t taille = ecrire_description_glisser(&d, message, sizeof message);
    if (!taille)
        return;
    printf("Capture du glisser : description du dépôt, genre %d, « %s », inséré « %s »\n", (int)d.genre, d.message,
           d.insere);
    noter_description_capturee(message, (uint32_t)taille);
}

void remplacer_image_glisser_miroir(const ImageGlisser *image)
{
    AcquireSRWLockExclusive(&verrou_tube);
    if (image) {
        int32_t entete[4] = { image->largeur, image->hauteur, image->x, image->y };
        ecrire_aux_cibles(TUBE_IMAGE_MIROIR, entete, sizeof entete, image->points,
                          (uint32_t)image->largeur * image->hauteur * 4);
        InterlockedExchange(&image_miroir_remplacee, 1);
    } else if (InterlockedExchange(&image_miroir_remplacee, 0)) {
        ecrire_aux_cibles(TUBE_IMAGE_MIROIR, NULL, 0, NULL, 0);
    }
    ReleaseSRWLockExclusive(&verrou_tube);
}

void masquer_image_aide_des_cibles(int masquer)
{
    // Rien n'est envoyé tant que l'état ne change pas : l'image capturée arrive à chaque changement
    if (InterlockedExchange(&image_aide_masquee_aux_cibles, masquer != 0) == (masquer != 0))
        return;
    uint8_t valeur = masquer != 0;
    AcquireSRWLockExclusive(&verrou_tube);
    ecrire_aux_cibles(TUBE_MASQUER_IMAGE, &valeur, 1, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

void garder_la_fleche(int fleche)
{
    if (InterlockedExchange(&fleche_gardee, fleche != 0) == (fleche != 0))
        return;
    uint8_t valeur = fleche != 0;
    AcquireSRWLockExclusive(&verrou_tube);
    ecrire_aux_cibles(TUBE_FLECHE, &valeur, 1, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

// Les cibles rendent l'objet du glisser miroir, qu'elles gardent même hors d'elles pour y changer l'image
static void finir_image_glisser_miroir(void)
{
    static const uint8_t fin = 1;
    AcquireSRWLockExclusive(&verrou_tube);
    InterlockedExchange(&image_miroir_remplacee, 0);
    ecrire_aux_cibles(TUBE_IMAGE_MIROIR, &fin, 1, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

void transmettre_description_aux_cibles(const DescriptionGlisser *d)
{
    static uint8_t contenu[TAILLE_DESCRIPTION_CAPTURE];
    int32_t genre = d->genre;
    memset(contenu, 0, sizeof contenu);
    memcpy(contenu, &genre, 4);
    MultiByteToWideChar(CP_UTF8, 0, d->message, -1, (WCHAR *)(contenu + 4), MAX_PATH - 1);
    MultiByteToWideChar(CP_UTF8, 0, d->insere, -1, (WCHAR *)(contenu + 4 + MAX_PATH * 2), MAX_PATH - 1);
    AcquireSRWLockExclusive(&verrou_tube);
    ecrire_aux_cibles(TUBE_DESCRIPTION, contenu, sizeof contenu, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

// parametre : le ProcessusCibles écouté
static DWORD WINAPI ecouter_cibles(LPVOID parametre)
{
    ProcessusCibles *pc = parametre;
    uint8_t type;
    uint8_t *contenu;
    uint32_t longueur;
    while (lire_tube_cibles(pc->depuis, &type, &contenu, &longueur)) {
        switch (type) {
        case TUBE_CIBLES_PRETES: {
            uint32_t n = 0;
            if (longueur >= 4)
                memcpy(&n, contenu, 4);
            if (n > MAX_CIBLES || longueur != 4 + n * 8)
                break;
            for (uint32_t i = 0; i < n; i++) {
                uint64_t f;
                memcpy(&f, contenu + 4 + i * 8, 8);
                pc->fenetres[i] = (HWND)(uintptr_t)f;
            }
            // La forme du curseur reçue avant que les cibles soient prêtes leur est donnée maintenant
            AcquireSRWLockExclusive(&verrou_tube);
            InterlockedExchange(&pc->nb, (LONG)n);
            if (taille_forme_curseur_cibles && pc->vers)
                ecrire_tube_cibles(pc->vers, TUBE_CURSEUR, forme_curseur_cibles, taille_forme_curseur_cibles,
                                   NULL, 0);
            ReleaseSRWLockExclusive(&verrou_tube);
            printf("Cibles de dépôt%s prêtes : %u\n", pc->eleve ? " élevées" : "", n);
            break;
        }
        case TUBE_ENTREE:
            traiter_entree(contenu, longueur);
            break;
        case TUBE_SURVOL:
        case TUBE_DEPOT:
            traiter_position(type, contenu, longueur);
            break;
        case TUBE_SORTIE: {
            uint32_t rang = 0;
            if (longueur >= 4)
                memcpy(&rang, contenu, 4);
            if (rang >= PREMIERE_CIBLE_ECRAN)
                finir_glisser_ecran("sorti");
            else
                traiter_sortie();
            break;
        }
        case TUBE_TRACE:
            printf("Cibles de dépôt : %.*s\n", (int)longueur, (const char *)contenu);
            break;
        case TUBE_GLISSER_PRET:
            if (longueur == 4) {
                uint32_t n;
                memcpy(&n, contenu, 4);
                noter_suivi_cibles(n, 1, 0, 0, 0, 0, 0);
            }
            break;
        case TUBE_GLISSER_EFFET:
            if (longueur == 8) {
                uint32_t n, e;
                memcpy(&n, contenu, 4);
                memcpy(&e, contenu + 4, 4);
                noter_suivi_cibles(n, 0, 0, 0, 0, 1, e);
            }
            break;
        case TUBE_GLISSER_FINI:
            if (longueur == 12) {
                uint32_t n, e;
                int32_t resultat;
                memcpy(&n, contenu, 4);
                memcpy(&resultat, contenu + 4, 4);
                memcpy(&e, contenu + 8, 4);
                noter_suivi_cibles(n, 0, 1, resultat, e, 0, 0);
            }
            break;
        case TUBE_CAPTURE_ENTREE:
            noter_capture_entree();
            break;
        case TUBE_CAPTURE_IMAGE:
            if (longueur > 4) {
                uint32_t options;
                memcpy(&options, contenu, 4);
                preparer_image_rangee(contenu + 4, longueur - 4, (uint8_t)(options & IMAGE_GLISSER_CADRE));
                renvoyer_image_capturee(options, contenu + 4, longueur - 4);
            }
            break;
        case TUBE_CAPTURE_DESCRIPTION:
            transmettre_description_capturee(contenu, longueur);
            break;
        case TUBE_CAPTURE_ECHEC:
            noter_echec_capture();
            break;
        case TUBE_IMAGE_REMPLIE:
            // Renvoyée seulement si l'autre poste n'a eu qu'une image vide : la fenêtre de capture a pu la voir avant
            if (longueur > 8 && numero_image_envoyee_vide &&
                numero_image_envoyee_vide == (uint32_t)InterlockedCompareExchange(&numero_sortant_ecran, 0, 0)) {
                uint32_t options;
                memcpy(&options, contenu + 4, 4);
                envoyer_image_remplie(options, contenu + 8, longueur - 8, "une cible d'écran virtuel");
            }
            break;
        case TUBE_IMAGE: {
            free(image_en_attente);
            image_en_attente = NULL;
            taille_image_en_attente = 0;
            InterlockedExchange(&image_fabriquee, 0);
            if (longueur > 8 && (image_en_attente = malloc(longueur - 8)) != NULL) {
                uint32_t options;
                memcpy(&options, contenu + 4, 4);
                options_image_en_attente = (uint8_t)(options & IMAGE_GLISSER_CADRE);
                InterlockedExchange(&image_fabriquee, (options & IMAGE_FABRIQUEE) != 0);
                memcpy(image_en_attente, contenu + 8, longueur - 8);
                taille_image_en_attente = longueur - 8;
            }
            if (InterlockedCompareExchange(&image_fabriquee, 0, 0))
                noter_image_fond(image_en_attente, taille_image_en_attente);
            else
                noter_image_fond(NULL, 0);
            // Comme après un détour, l'image est suivie et remise à l'échelle de l'écran sous le curseur, dès cette
            // entrée : le glisser peut quitter l'écran virtuel sans jamais y donner lieu à un détour. Devant un miroir,
            // elle part seulement à l'autre poste, pour la vignette.
            uint32_t rang_image = 0;
            if (longueur >= 4)
                memcpy(&rang_image, contenu, 4);
            rang_image_en_attente = rang_image;
            // Message sans image, ou image que l'objet glissé n'a pas : rien à suivre
            if (image_en_attente && !InterlockedCompareExchange(&image_fabriquee, 0, 0) &&
                rang_image >= PREMIERE_CIBLE_ECRAN) {
                uint32_t ppp_rangee = ppp_rangee_par_la_source();
                if (ppp_rangee) {
                    AcquireSRWLockExclusive(&verrou_tube);
                    if (ordinaires.vers)
                        ecrire_tube_cibles(ordinaires.vers, TUBE_SUIVRE_IMAGE, &ppp_rangee, sizeof ppp_rangee, NULL,
                                           0);
                    ReleaseSRWLockExclusive(&verrou_tube);
                    surveiller_bouton_pour_les_cibles();
                }
            }
            break;
        }
        }
        free(contenu);
    }
    traiter_sortie();
    // Les cibles des écrans virtuels sont au processus ordinaire
    if (!pc->eleve) {
        finir_glisser_ecran("arrêté");
        abandonner_suivis_cibles();
    }
    // Arrêté en plein survol d'une fenêtre élevée, il a pu laisser l'interdit du système dessiné en flèche
    if (!pc->eleve && remettre_interdit_si_remplace())
        printf("Cibles de dépôt arrêtées : curseur interdit du système remis\n");
    InterlockedExchange(&pc->nb, 0);
    if (!InterlockedCompareExchange(&en_arret, 0, 0))
        printf("Processus des cibles de dépôt%s arrêté : pas de glisser vers les miroirs %s jusqu'à sa relance\n",
               pc->eleve ? " élevées" : "", pc->eleve ? "de fenêtres élevées" : "de fenêtres ordinaires");
    return 0;
}

// Niveau d'intégrité du jeton : SECURITY_MANDATORY_MEDIUM_RID (0x2000), …_HIGH_RID (0x3000)…
static DWORD niveau_integrite(HANDLE jeton)
{
    union {
        TOKEN_MANDATORY_LABEL etiquette;
        BYTE octets[64];
    } tampon;
    DWORD taille = 0;
    if (!GetTokenInformation(jeton, TokenIntegrityLevel, &tampon, sizeof tampon, &taille))
        return 0;
    PSID sid = tampon.etiquette.Label.Sid;
    return *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
}

// Copie du jeton de ce processus au niveau moyen, NULL si ce processus n'est pas au-dessus. *erreur : 0 si rien n'a
// échoué.
static HANDLE jeton_moyen(DWORD *erreur)
{
    *erreur = 0;
    HANDLE jeton = NULL, copie = NULL;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ASSIGN_PRIMARY, &jeton)) {
        *erreur = GetLastError();
        return NULL;
    }
    if (niveau_integrite(jeton) <= SECURITY_MANDATORY_MEDIUM_RID) {
        CloseHandle(jeton);
        return NULL;
    }
    SID_IDENTIFIER_AUTHORITY autorite = SECURITY_MANDATORY_LABEL_AUTHORITY;
    PSID moyen = NULL;
    if (!DuplicateTokenEx(jeton, 0, NULL, SecurityImpersonation, TokenPrimary, &copie) ||
        !AllocateAndInitializeSid(&autorite, 1, SECURITY_MANDATORY_MEDIUM_RID, 0, 0, 0, 0, 0, 0, 0, &moyen)) {
        *erreur = GetLastError();
    } else {
        TOKEN_MANDATORY_LABEL etiquette = { { moyen, SE_GROUP_INTEGRITY } };
        if (!SetTokenInformation(copie, TokenIntegrityLevel, &etiquette, sizeof etiquette + GetLengthSid(moyen)))
            *erreur = GetLastError();
    }
    if (moyen)
        FreeSid(moyen);
    CloseHandle(jeton);
    if (*erreur && copie) {
        CloseHandle(copie);
        copie = NULL;
    }
    return copie;
}

// Copie du jeton de l'Explorateur de la session : jeton limité de l'utilisateur, sans les droits d'administrateur
// que garde jeton_moyen. NULL en cas d'échec.
static HANDLE jeton_de_l_explorateur(void)
{
    DWORD pid = 0;
    HWND shell = GetShellWindow();
    if (!shell || !GetWindowThreadProcessId(shell, &pid))
        return NULL;
    HANDLE processus = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    HANDLE jeton = NULL, copie = NULL;
    if (processus && OpenProcessToken(processus, TOKEN_DUPLICATE | TOKEN_QUERY, &jeton))
        DuplicateTokenEx(jeton,
                         TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT |
                             TOKEN_ADJUST_SESSIONID,
                         NULL, SecurityImpersonation, TokenPrimary, &copie);
    if (!copie)
        printf("Cibles de dépôt : jeton de l'Explorateur impossible (erreur %lu)\n", GetLastError());
    if (jeton)
        CloseHandle(jeton);
    if (processus)
        CloseHandle(processus);
    return copie;
}

// Lance ce programme avec --cibles, ses entrée et sortie standard reliées à deux tubes ; lui seul hérite de leurs
// extrémités. Processus ordinaire : au niveau moyen. Processus élevé : au niveau de ce processus, avec
// --cibles-elevees (cibles des miroirs seulement).
static int lancer_cibles(ProcessusCibles *pc)
{
    HANDLE entree_lue = NULL, entree_ecrite = NULL, sortie_lue = NULL, sortie_ecrite = NULL;
    SECURITY_ATTRIBUTES heritable = { sizeof heritable, NULL, TRUE };
    if (!CreatePipe(&entree_lue, &entree_ecrite, &heritable, 0) ||
        !CreatePipe(&sortie_lue, &sortie_ecrite, &heritable, 0)) {
        printf("Cibles de dépôt : tubes impossibles (erreur %lu)\n", GetLastError());
        return 0;
    }
    // Les extrémités de ce processus ne passent pas à l'enfant
    SetHandleInformation(entree_ecrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(sortie_lue, HANDLE_FLAG_INHERIT, 0);
    HANDLE heritees[2] = { entree_lue, sortie_ecrite };
    SIZE_T taille_attributs = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &taille_attributs);
    LPPROC_THREAD_ATTRIBUTE_LIST attributs = malloc(taille_attributs);
    int lance = 0;
    DWORD erreur = 0;
    HANDLE jeton = pc->eleve ? NULL : jeton_moyen(&erreur);
    if (erreur) {
        printf("Cibles de dépôt : jeton de niveau moyen impossible (erreur %lu)\n", erreur);
    } else if (attributs && InitializeProcThreadAttributeList(attributs, 1, 0, &taille_attributs) &&
               UpdateProcThreadAttribute(attributs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, heritees, sizeof heritees,
                                         NULL, NULL)) {
        WCHAR programme[MAX_PATH], ligne[MAX_PATH + 32];
        GetModuleFileNameW(NULL, programme, MAX_PATH);
        swprintf_s(ligne, MAX_PATH + 32, L"\"%ls\" %ls", programme, pc->eleve ? L"--cibles-elevees" : L"--cibles");
        STARTUPINFOEXW demarrage = { { sizeof demarrage } };
        demarrage.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        demarrage.StartupInfo.hStdInput = entree_lue;
        demarrage.StartupInfo.hStdOutput = sortie_ecrite;
        demarrage.StartupInfo.hStdError = NULL;
        demarrage.lpAttributeList = attributs;
        PROCESS_INFORMATION processus = { 0 };
        DWORD options = EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
        // Processus ordinaire d'un partage élevé : jeton de l'Explorateur, celui de l'utilisateur sans les droits
        // d'administrateur ; à défaut (pas d'Explorateur, lancement refusé), le jeton du partage abaissé
        HANDLE jeton_shell = !pc->eleve && jeton ? jeton_de_l_explorateur() : NULL;
        if (jeton_shell) {
            // Le service d'ouverture de session secondaire reprend les tubes de l'entrée et de la sortie standard
            lance = CreateProcessWithTokenW(jeton_shell, 0, NULL, ligne, CREATE_NO_WINDOW, NULL, NULL,
                                            &demarrage.StartupInfo, &processus);
            printf("Cibles de dépôt : lancement avec le jeton de l'Explorateur %s (erreur %lu)\n",
                   lance ? "réussi" : "impossible", lance ? 0 : GetLastError());
            CloseHandle(jeton_shell);
        }
        if (!lance)
            lance = jeton ? CreateProcessAsUserW(jeton, NULL, ligne, NULL, NULL, TRUE, options, NULL, NULL,
                                                 &demarrage.StartupInfo, &processus)
                          : CreateProcessW(NULL, ligne, NULL, NULL, TRUE, options, NULL, NULL,
                                           &demarrage.StartupInfo, &processus);
        if (lance) {
            CloseHandle(processus.hThread);
            pc->processus = processus.hProcess;
            printf("Cibles de dépôt%s : processus %lu lancé%s\n", pc->eleve ? " élevées" : "", processus.dwProcessId,
                   jeton ? " au niveau d'intégrité moyen" : "");
        } else {
            printf("Cibles de dépôt : lancement impossible (erreur %lu)\n", GetLastError());
        }
        DeleteProcThreadAttributeList(attributs);
    }
    free(attributs);
    if (jeton)
        CloseHandle(jeton);
    CloseHandle(entree_lue);
    CloseHandle(sortie_ecrite);
    if (!lance) {
        CloseHandle(entree_ecrite);
        CloseHandle(sortie_lue);
        return 0;
    }
    pc->vers = entree_ecrite;
    pc->depuis = sortie_lue;
    pc->fil = CreateThread(NULL, 0, ecouter_cibles, pc, 0, NULL);
    return pc->fil != NULL;
}

// Vrai si ce processus est au-dessus du niveau moyen : sinon, les cibles ordinaires sont déjà à son niveau
static int partage_eleve(void)
{
    HANDLE jeton = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &jeton))
        return 0;
    int eleve = niveau_integrite(jeton) > SECURITY_MANDATORY_MEDIUM_RID;
    CloseHandle(jeton);
    return eleve;
}

// --- Cibles devant les miroirs

static void aligner_cibles_ecrans(void);

void aligner_cibles(void)
{
    aligner_cibles_ecrans();
    Miroirs *miroirs = miroirs_du_poste();
    // Cibles des miroirs prises dans chaque processus, et celles qu'il a
    ProcessusCibles *processus[2] = { &ordinaires, &elevees };
    int prises[2] = { 0, 0 };
    LONG disponibles[2];
    for (int p = 0; p < 2; p++) {
        LONG nb = InterlockedCompareExchange(&processus[p]->nb, 0, 0);
        disponibles[p] = min(nb, PREMIERE_CIBLE_ECRAN);
    }
    HWND montres[2 * PREMIERE_CIBLE_ECRAN];
    int n = miroirs && (disponibles[0] || disponibles[1])
                ? lister_miroirs_montres(miroirs, montres, (int)_countof(montres))
                : 0;
    for (int i = 0; i < n; i++) {
        // Le miroir d'une fenêtre élevée a une cible élevée ; sans elle, il reste nu, et refuse donc lui aussi un
        // glisser d'un programme ordinaire
        int p = miroir_d_un_programme_eleve(montres[i]) ? 1 : 0;
        if (prises[p] >= disponibles[p])
            continue;
        int k = prises[p]++;
        RECT r, place;
        if (!GetWindowRect(montres[i], &r))
            continue;
        // Bords invisibles compris : la cible y montre le curseur de l'autre poste (bord à redimensionner)
        prolonger_bords_miroir(montres[i], &r);
        HWND cible = processus[p]->fenetres[k];
        // Déjà juste devant son miroir, à sa taille : rien à faire
        if (k < processus[p]->posees && GetWindow(montres[i], GW_HWNDPREV) == cible && IsWindowVisible(cible) &&
            GetWindowRect(cible, &place) && EqualRect(&place, &r))
            continue;
        // La cible passe juste sous le miroir, puis le miroir sous elle : elle est juste devant lui, sans rien
        // changer à sa place parmi les autres fenêtres
        UINT options = SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        SetWindowPos(cible, montres[i], r.left, r.top, r.right - r.left, r.bottom - r.top, options | SWP_SHOWWINDOW);
        SetWindowPos(montres[i], cible, 0, 0, 0, 0, options | SWP_NOMOVE | SWP_NOSIZE);
    }
    for (int p = 0; p < 2; p++) {
        for (int k = prises[p]; k < processus[p]->posees; k++)
            SetWindowPos(processus[p]->fenetres[k], NULL, 0, 0, 0, 0,
                         SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        processus[p]->posees = prises[p];
    }
}

// Cible de refus de chaque écran virtuel : devant tout ce qui y est, découpée là où l'autre poste montre les fenêtres
// d'ici (zones reçues). Un glisser d'ici n'y entre que s'il passe au-dessus d'une fenêtre de l'autre ou de son bureau.
// Refaite quand les zones ou les écrans changent, ou si la cible a été cachée.
static void aligner_cibles_ecrans(void)
{
    if (poste.meme_machine)
        return;
    static Zone zones[MAX_ZONES_MIROIRS];
    static uint8_t message[12 + MAX_ZONES_MIROIRS * 16];
    uint32_t generation;
    uint32_t nb_zones = copier_zones_recues(zones, MAX_ZONES_MIROIRS, &generation);
    LONG disponibles = InterlockedCompareExchange(&ordinaires.nb, 0, 0) - PREMIERE_CIBLE_ECRAN;
    const Positions *pos = positions();
    int n = pos->nb_virtuels < disponibles ? pos->nb_virtuels : disponibles > 0 ? disponibles : 0;
    // Sans écrans virtuels, les cibles qui les couvrent sont cachées : Windows les déplacerait sur un écran réel, où
    // elles prendraient les clics
    if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0))
        n = 0;
    int a_jour = n == nb_cibles_ecrans_posees && generation == generation_decoupee;
    for (int i = 0; a_jour && i < n; i++)
        a_jour = memcmp(&ecrans_decoupes[i], &pos->zones_virtuelles[i], sizeof(Zone)) == 0 &&
                 IsWindowVisible(ordinaires.fenetres[PREMIERE_CIBLE_ECRAN + i]);
    if (a_jour)
        return;
    for (int i = 0; i < n; i++) {
        Zone z = pos->zones_virtuelles[i];
        uint32_t rang = PREMIERE_CIBLE_ECRAN + (uint32_t)i, nb_trous = 0;
        memcpy(message, &rang, 4);
        memcpy(message + 4, &z.gauche, 4);
        memcpy(message + 8, &z.haut, 4);
        for (uint32_t k = 0; k < nb_zones; k++) {
            Zone trou = intersection_zones(zones[k], z);
            if (zone_vide(trou))
                continue;
            int32_t r[4] = { trou.gauche, trou.haut, trou.droite, trou.bas };
            memcpy(message + 12 + nb_trous++ * 16, r, sizeof r);
        }
        AcquireSRWLockExclusive(&verrou_tube);
        if (ordinaires.vers)
            ecrire_tube_cibles(ordinaires.vers, TUBE_DECOUPE, message, 12 + nb_trous * 16, NULL, 0);
        ReleaseSRWLockExclusive(&verrou_tube);
        SetWindowPos(ordinaires.fenetres[rang], HWND_TOPMOST, z.gauche, z.haut, largeur_zone(z), hauteur_zone(z),
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ecrans_decoupes[i] = z;
    }
    for (int i = n; i < nb_cibles_ecrans_posees; i++)
        SetWindowPos(ordinaires.fenetres[PREMIERE_CIBLE_ECRAN + i], NULL, 0, 0, 0, 0,
                     SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    nb_cibles_ecrans_posees = n;
    generation_decoupee = generation;
}

int glisser_de_l_autre_en_cours(void)
{
    AcquireSRWLockShared(&verrou_entrant);
    int en_cours = bouton_enfonce;
    ReleaseSRWLockShared(&verrou_entrant);
    return en_cours;
}

int glisser_de_l_autre_pas_fini(void)
{
    AcquireSRWLockShared(&verrou_entrant);
    int pas_fini = bouton_enfonce || depot_en_lecture;
    ReleaseSRWLockShared(&verrou_entrant);
    return pas_fini;
}

int depot_de_l_autre_imminent(void)
{
    AcquireSRWLockShared(&verrou_entrant);
    int imminent = depot_en_lecture && GetTickCount64() - instant_du_depot < CURSEUR_TENU_MS;
    ReleaseSRWLockShared(&verrou_entrant);
    return imminent;
}

int glisser_depuis_miroir_en_cours(void)
{
    return InterlockedCompareExchange(&numero_sortant_ecran, 0, 0) != 0;
}

int glisser_miroir_depuis_en_cours(void)
{
    return InterlockedCompareExchange(&numero_miroir_depuis, 0, 0) != 0;
}

int glisser_miroir_depuis_permis(void)
{
    return glisser_miroir_depuis_en_cours() && InterlockedCompareExchange(&depot_depuis_permis, 0, 0);
}

int glisser_miroir_depuis_xaml(void)
{
    return glisser_miroir_depuis_en_cours() && InterlockedCompareExchange(&miroir_depuis_xaml, 0, 0);
}

int poster_echap_au_glisser_miroir(int enfoncee)
{
    HWND f = fenetre_depart;
    if (!f || !InterlockedCompareExchange(&numero_miroir_depuis, 0, 0) ||
        !InterlockedCompareExchange(&miroir_depuis_fin_ici, 0, 0))
        return 0;
    // Mené par les cibles : la boucle de mener_par_les_cibles voit l'Échap remis et leur ordonne l'abandon
    if (InterlockedCompareExchange(&miroir_depuis_par_les_cibles, 0, 0)) {
        if (enfoncee)
            InterlockedExchange(&miroir_depuis_echap, 1);
        return 1;
    }
    PostMessageW(f, enfoncee ? WM_KEYDOWN : WM_KEYUP, VK_ESCAPE, enfoncee ? 0x00010001 : 0xC0010001);
    return 1;
}

int glisser_d_ici_chez_l_autre(void)
{
    return InterlockedCompareExchange(&numero_sortant_ecran, 0, 0) && InterlockedCompareExchange(&ecran_mene_ici, 0, 0);
}

void transmettre_forme_curseur_aux_cibles(const uint8_t *forme, uint32_t taille)
{
    if (taille > sizeof forme_curseur_cibles)
        return;
    AcquireSRWLockExclusive(&verrou_tube);
    memcpy(forme_curseur_cibles, forme, taille);
    taille_forme_curseur_cibles = taille;
    // Des cibles pas encore prêtes la recevront à leur annonce
    ProcessusCibles *processus[2] = { &ordinaires, &elevees };
    for (int p = 0; p < 2; p++)
        if (processus[p]->vers && InterlockedCompareExchange(&processus[p]->nb, 0, 0))
            ecrire_tube_cibles(processus[p]->vers, TUBE_CURSEUR, forme, taille, NULL, 0);
    ReleaseSRWLockExclusive(&verrou_tube);
}

// --- Démarrage et arrêt

int demarrer_glisser(void)
{
    InterlockedExchange(&en_arret, 0);
    if (!sortie_cible_ecran)
        sortie_cible_ecran = CreateEventW(NULL, TRUE, TRUE, NULL);
    fenetre_prete = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil_glisser = fenetre_prete ? CreateThread(NULL, 0, faire_vivre_glisser, NULL, 0, NULL) : NULL;
    if (fil_glisser)
        WaitForSingleObject(fenetre_prete, INFINITE);
    int recevoir = fil_glisser && fenetre_glisser;
    if (!recevoir)
        printf("Glisser de fichiers depuis l'autre poste impossible\n");
    // Partage arrêté brutalement en plein survol d'une fenêtre élevée : l'interdit du système a pu rester en flèche
    if (remettre_interdit_si_remplace())
        printf("Curseur interdit du système remis au démarrage\n");
    ordinaires.voulu = 1;
    ordinaires.lance_a = GetTickCount64();
    int envoyer = lancer_cibles(&ordinaires);
    // Sans elles, les miroirs de fenêtres élevées n'ont pas de cible : seul un programme élevé peut y déposer
    elevees.voulu = partage_eleve();
    elevees.lance_a = GetTickCount64();
    if (elevees.voulu && !lancer_cibles(&elevees))
        printf("Cibles de dépôt élevées impossibles : glisser vers les miroirs de fenêtres élevées réservé aux "
               "programmes élevés\n");
    demarrer_image_glisser_montree();
    return recevoir && envoyer;
}

DWORD identifiant_processus_cibles(void)
{
    return ordinaires.processus ? GetProcessId(ordinaires.processus) : 0;
}

// Le processus des cibles s'arrête quand son tube se ferme
static void arreter_cibles(ProcessusCibles *pc)
{
    AcquireSRWLockExclusive(&verrou_tube);
    if (pc->vers) {
        CloseHandle(pc->vers);
        pc->vers = NULL;
    }
    ReleaseSRWLockExclusive(&verrou_tube);
    if (pc->processus) {
        if (WaitForSingleObject(pc->processus, 3000) != WAIT_OBJECT_0)
            TerminateProcess(pc->processus, 1);
        CloseHandle(pc->processus);
        pc->processus = NULL;
    }
    if (pc->fil) {
        WaitForSingleObject(pc->fil, 3000);
        CloseHandle(pc->fil);
        pc->fil = NULL;
    }
    if (pc->depuis) {
        CloseHandle(pc->depuis);
        pc->depuis = NULL;
    }
    pc->posees = 0;
}

// Un processus qui a vécu VIE_SAINE_CIBLES_MS est relancé tout de suite. Un processus qui s'arrête plus tôt attend, de
// plus en plus longtemps : une panne qui se répète ne doit pas lancer des processus sans fin.
#define VIE_SAINE_CIBLES_MS 60000
#define ATTENTE_RELANCE_MIN_MS 1000
#define ATTENTE_RELANCE_MAX_MS 60000

void surveiller_cibles(void)
{
    ProcessusCibles *processus[2] = { &ordinaires, &elevees };
    for (int p = 0; p < 2; p++) {
        ProcessusCibles *pc = processus[p];
        if (!pc->voulu || (pc->processus && WaitForSingleObject(pc->processus, 0) != WAIT_OBJECT_0))
            continue;
        ULONGLONG maintenant = GetTickCount64();
        if (!pc->relance_a) {
            ULONGLONG vie = maintenant - pc->lance_a;
            DWORD code = 0;
            if (pc->processus)
                GetExitCodeProcess(pc->processus, &code);
            pc->attente_ms = vie >= VIE_SAINE_CIBLES_MS ? 0
                             : pc->attente_ms           ? min(2 * pc->attente_ms, ATTENTE_RELANCE_MAX_MS)
                                                        : ATTENTE_RELANCE_MIN_MS;
            printf("SURVEILLANCE : cibles de dépôt%s arrêtées après %llu s (code 0x%08lx), relance dans %lu ms\n",
                   pc->eleve ? " élevées" : "", vie / 1000, code, pc->attente_ms);
            arreter_cibles(pc);
            if (!pc->eleve)
                nb_cibles_ecrans_posees = 0;
            pc->relance_a = maintenant + pc->attente_ms;
        }
        if (maintenant < pc->relance_a)
            continue;
        pc->relance_a = 0;
        pc->lance_a = maintenant;
        lancer_cibles(pc);
    }
}

#define DELAI_REPONSE_CIBLES_MS 1000

EtatCibles sonder_cibles(int processus, uint32_t *relance_ms)
{
    ProcessusCibles *pc = processus == CIBLES_ELEVEES ? &elevees : &ordinaires;
    ULONGLONG relance_a = pc->relance_a, maintenant = GetTickCount64();
    *relance_ms = 0;
    if (!pc->voulu)
        return CIBLES_PAS_VOULUES;
    if (relance_a) {
        *relance_ms = relance_a > maintenant ? (uint32_t)(relance_a - maintenant) : 0;
        return CIBLES_ARRETEES;
    }
    if (!InterlockedCompareExchange(&pc->nb, 0, 0))
        return CIBLES_AU_DEMARRAGE;
    DWORD_PTR reponse;
    if (SendMessageTimeoutW(pc->fenetres[0], WM_NULL, 0, 0, SMTO_ABORTIFHUNG, DELAI_REPONSE_CIBLES_MS, &reponse))
        return CIBLES_REPONDENT;
    // Fenêtre détruite : le processus vient de s'arrêter, la surveillance va le voir
    return IsWindow(pc->fenetres[0]) ? CIBLES_FIGEES : CIBLES_ARRETEES;
}

void arreter_glisser(void)
{
    InterlockedExchange(&en_arret, 1);
    ordinaires.voulu = elevees.voulu = 0;
    ordinaires.relance_a = elevees.relance_a = 0;
    ordinaires.attente_ms = elevees.attente_ms = 0;
    oublier_glisser();
    arreter_image_glisser_montree();
    if (fil_glisser) {
        if (fenetre_glisser)
            PostMessageW(fenetre_glisser, WM_CLOSE, 0, 0);
        WaitForSingleObject(fil_glisser, 5000);
        CloseHandle(fil_glisser);
        fil_glisser = NULL;
    }
    if (fenetre_prete) {
        CloseHandle(fenetre_prete);
        fenetre_prete = NULL;
    }
    arreter_cibles(&elevees);
    arreter_cibles(&ordinaires);
    nb_cibles_ecrans_posees = 0;
}
