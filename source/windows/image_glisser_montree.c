// Image d'un glisser mené sur un écran virtuel de ce poste, montrée chez l'autre, où l'utilisateur la regarde.
//
// Un glisser qui reste sur ce poste alors que son curseur est sur un écran virtuel (appui sur un miroir chez l'autre,
// ou souris de ce poste passée chez l'autre, bouton tenu) a son image dans une fenêtre de l'aide de Windows
// (SysDragImage), posée sur l'écran virtuel : personne ne la voit. Translucide et transparente aux clics, elle n'a
// pas de miroir (inventaire_fenetres.c). Ce poste la capture, opacité comprise, et l'envoie à chaque changement
// (MESSAGE_GLISSER_IMAGE_MONTREE). L'autre la montre dans une fenêtre translucide attachée à son curseur : c'est le
// sien, ou celui qui suit la souris de ce poste quand elle est chez lui (afficher_fenetres.c).
//
// Mieux : dès que le curseur arrive sur un écran virtuel, le glisser fait un détour par une fenêtre de capture du
// processus des cibles, qui garde son objet (glisser_windows.h). L'image rangée par la source, mise à l'échelle de
// l'écran de l'autre poste, part alors à la place de la capture (MESSAGE_GLISSER_IMAGE_RANGEE), suivie du texte du
// dépôt que la vraie cible écrit dans l'objet (MESSAGE_GLISSER_DESCRIPTION). L'autre la fait montrer par l'aide de
// Windows, comme dans un glisser ordinaire. La capture ne sert plus que si le détour échoue : l'aide dessine l'image
// à l'échelle générale du poste, fausse sur un écran d'une autre échelle (refonte_glisser.md, 5f-6).
//
// Au-dessus d'une application du Windows Store, Windows cache SysDragImage et dessine l'image, sens interdit compris,
// dans une fenêtre DragVisualWindow (DataExchangeHost.exe) qui couvre tout le bureau. C'est elle qui est alors
// capturée, autour du curseur, et montrée chez l'autre à la place de l'image rangée, même quand l'autre reproduit le
// glisser (elle remplace alors l'image de son glisser miroir), ou quand ce poste mène le glisser pour l'autre (celui-ci
// masque alors l'image que l'aide de Windows dessine au-dessus du miroir).
#define COBJMACROS
#include "glisser_windows.h"

#include "fenetres_windows.h"
#include "glisser.h"
#include "image_fond.h"
#include "objet_donnees_presse_papiers.h"
#include "poste.h"
#include "protocole.h"

#include <dwmapi.h>
#include <ole2.h>
#include <shellscalingapi.h>
#include <shlobj.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLASSE_IMAGE L"PartageFenetresImageGlisser"
// Suivi de l'image d'ici, et place de l'image reçue sous le curseur
#define MINUTEUR_SUIVI 1
#define PERIODE_SUIVI_MS 15
#define MINUTEUR_PLACE 2
#define PERIODE_PLACE_MS 8
// wParam : 1 image reçue, 0 l'image n'est plus montrée
#define MESSAGE_IMAGE_RECUE (WM_APP + 1)
// Le bouton est à surveiller jusqu'à son relâchement (surveiller_bouton_pour_les_cibles)
#define MESSAGE_SURVEILLER_BOUTON (WM_APP + 2)
// Recherche de DragVisualWindow, toujours en marche : le glisser n'a pas forcément montré de SysDragImage sur un
// écran virtuel avant d'arriver au-dessus d'une application du Windows Store
#define MINUTEUR_VISUEL 5
#define PERIODE_VISUEL_MS 30

static HANDLE fil, fil_pret;
static DWORD identifiant_fil;
static HWND fenetre;
static HWINEVENTHOOK crochet;
// Fenêtre du fil de l'image rangée reçue (plus bas) ; MESSAGE_RANGEE, wParam : 1 image reçue, 2 description reçue,
// 0 plus montrée
static HWND fenetre_rangee;
#define MESSAGE_RANGEE (WM_APP + 1)

// --- Image d'un glisser mené ici, envoyée à l'autre. Propre au fil.

static HWND image_suivie;
static CaptureFenetre *capture;
static uint8_t *points;
static size_t capacite_points;
static uint32_t largeur_prise, hauteur_prise;
// Dernier envoi : 0 si l'autre ne montre rien
static int envoyee;
static uint8_t *points_envoyes;
static uint32_t largeur_envoyee, hauteur_envoyee;
static int32_t x_envoye, y_envoye;
// Ouvertures de la capture tentées pour l'image suivie
static int essais_capture;
#define ESSAIS_CAPTURE 20

// Détour par la fenêtre de capture, un par glisser : état écrit par le fil et par le fil du tube
enum { DETOUR_AUCUN, DETOUR_DEMANDE, DETOUR_FAIT, DETOUR_ECHOUE };
static volatile LONG etat_detour = DETOUR_AUCUN;
#define MINUTEUR_DETOUR 3
#define PERIODE_DETOUR_MS 15
// Détour fini faute d'image, bouton encore tenu : surveillé jusqu'au relâchement, que le processus des cibles attend
#define MINUTEUR_BOUTON 4
#define PERIODE_BOUTON_MS 30
// L'image rangée arrive d'ordinaire entre 100 et 160 ms après la demande ; la capture attend jusque-là
#define ATTENTE_IMAGE_RANGEE_MS 500
// Plus d'image du glisser depuis ce délai, bouton tenu : glisser abandonné (Échap)
#define ATTENTE_FIN_SANS_IMAGE_MS 1000
// L'Explorateur recrée sa fenêtre d'image en une vingtaine de ms : une absence plus longue retire l'image rangée
#define ABSENCE_IMAGE_MS 250
// Propres au fil
static ULONGLONG instant_detour, derniere_image_vue;
static int rangee_envoyee;
static uint32_t version_rangee_envoyee;
// L'autre montre l'image capturée dans DragVisualWindow (plus bas)
static int visuel_envoye;
// Une SysDragImage d'ici s'est montrée depuis l'appui : glisser de l'aide du Shell, même quand Windows la retire
// au-dessus d'un contrôle XAML
static volatile LONG aide_du_shell_vue;
static uint32_t version_description_envoyee;
// Lus dans l'objet gardé, rapportés par le fil du tube, sous verrou_detour
static SRWLOCK verrou_detour = SRWLOCK_INIT;
static uint8_t *message_rangee;
// Une image rangée encore vide part avec le cadre du système ; remplie ensuite, elle repart
static uint32_t taille_message_rangee, version_rangee;
static uint8_t message_description[TAILLE_MAX_DESCRIPTION_GLISSER];
static uint32_t taille_message_description, version_description;

void noter_capture_entree(void)
{
    if (InterlockedCompareExchange(&etat_detour, DETOUR_FAIT, DETOUR_DEMANDE) == DETOUR_DEMANDE)
        printf("Capture du glisser : objet gardé par la fenêtre de capture\n");
}

void surveiller_bouton_pour_les_cibles(void)
{
    if (fenetre)
        PostMessageW(fenetre, MESSAGE_SURVEILLER_BOUTON, 0, 0);
}

void noter_echec_capture(void)
{
    if (InterlockedCompareExchange(&etat_detour, DETOUR_ECHOUE, DETOUR_DEMANDE) == DETOUR_DEMANDE)
        printf("Capture du glisser : détour manqué, l'image montrée par Windows est capturée\n");
}

void noter_image_rangee(uint8_t *message, uint32_t taille)
{
    AcquireSRWLockExclusive(&verrou_detour);
    free(message_rangee);
    message_rangee = message;
    taille_message_rangee = taille;
    version_rangee++;
    ReleaseSRWLockExclusive(&verrou_detour);
}

void noter_description_capturee(const uint8_t *message, uint32_t taille)
{
    if (taille > sizeof message_description)
        return;
    AcquireSRWLockExclusive(&verrou_detour);
    memcpy(message_description, message, taille);
    taille_message_description = taille;
    version_description++;
    ReleaseSRWLockExclusive(&verrou_detour);
}

// Image entière de l'élément glissé, faite par le Shell, sous verrou_detour
static ImageFond fond;

void noter_image_fond(const uint8_t *bits, uint32_t taille)
{
    ImageFond nouveau;
    preparer_image_fond(bits, taille, &nouveau);
    AcquireSRWLockExclusive(&verrou_detour);
    ImageFond ancien = fond;
    fond = nouveau;
    ReleaseSRWLockExclusive(&verrou_detour);
    liberer_image_fond(&ancien);
}

static void oublier_lectures_detour(void)
{
    AcquireSRWLockExclusive(&verrou_detour);
    free(message_rangee);
    message_rangee = NULL;
    taille_message_rangee = taille_message_description = 0;
    ReleaseSRWLockExclusive(&verrou_detour);
}

static int est_image_glisser(HWND f)
{
    WCHAR classe[32];
    return GetClassNameW(f, classe, (int)_countof(classe)) && wcscmp(classe, L"SysDragImage") == 0;
}

static int sur_un_ecran_virtuel(POINT p)
{
    Position q = { p.x, p.y };
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels; i++)
        if (zone_contient(pos->zones_virtuelles[i], q))
            return 1;
    return 0;
}

static void envoyer_retrait(void)
{
    if (!envoyee)
        return;
    envoyee = 0;
    largeur_envoyee = hauteur_envoyee = 0;
    rangee_envoyee = visuel_envoye = 0;
    version_description_envoyee = 0;
    envoyer_message(poste.liaison, MESSAGE_GLISSER_IMAGE_MONTREE, NULL, 0);
    printf("Image d'un glisser sur un écran virtuel : plus montrée chez l'autre poste\n");
}

static void arreter_suivi(void)
{
    if (capture)
        fermer_capture_fenetre(capture);
    capture = NULL;
    image_suivie = NULL;
    essais_capture = 0;
    largeur_prise = hauteur_prise = 0;
    KillTimer(fenetre, MINUTEUR_SUIVI);
    // L'Explorateur cache et recrée sa fenêtre d'image au cours d'un même glisser : l'image rangée reste montrée,
    // jusqu'à ce que verifier_fin_detour constate une absence qui dure
    if (!rangee_envoyee || InterlockedCompareExchange(&etat_detour, 0, 0) == DETOUR_AUCUN)
        envoyer_retrait();
}

// Pour le journal : points visibles (opacité non nulle)
static size_t compter_visibles(const uint8_t *p, size_t nb)
{
    size_t visibles = 0;
    for (size_t i = 0; i < nb; i++, p += 4)
        visibles += p[3] != 0;
    return visibles;
}

// Opacités extrêmes des points visibles, et nombre de points tout à fait opaques
static void mesurer_opacite(const uint8_t *p, size_t nb, int *mini, int *maxi, size_t *opaques)
{
    *mini = 256, *maxi = -1, *opaques = 0;
    for (size_t i = 0; i < nb; i++, p += 4) {
        if (!p[3])
            continue;
        *mini = min(*mini, (int)p[3]);
        *maxi = max(*maxi, (int)p[3]);
        *opaques += p[3] == 255;
    }
}

// place : celle de la fenêtre de l'image à l'écran, pour le journal
static void envoyer_image(uint32_t largeur, uint32_t hauteur, int32_t x, int32_t y, const RECT *place, uint8_t options)
{
    size_t octets = (size_t)largeur * hauteur * 4;
    // L'aide ne la change pas d'elle-même : seul un nouveau contenu (« Copier dans… ») ou une nouvelle taille part
    if (envoyee && largeur == largeur_envoyee && hauteur == hauteur_envoyee && x == x_envoye && y == y_envoye &&
        memcmp(points, points_envoyes, octets) == 0)
        return;
    ImageGlisser image = { NUMERO_GLISSER, (uint16_t)largeur, (uint16_t)hauteur, x, y, NULL, options };
    uint8_t *message = malloc(TAILLE_ENTETE_IMAGE_GLISSER + octets);
    uint8_t *copie = malloc(octets);
    if (!message || !copie || !ecrire_entete_image_glisser(&image, message)) {
        free(message);
        free(copie);
        return;
    }
    memcpy(message + TAILLE_ENTETE_IMAGE_GLISSER, points, octets);
    if (envoyer_message(poste.liaison, MESSAGE_GLISSER_IMAGE_MONTREE, message,
                        (uint32_t)(TAILLE_ENTETE_IMAGE_GLISSER + octets))) {
        if (!envoyee || largeur != largeur_envoyee || hauteur != hauteur_envoyee) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            int mini, maxi;
            size_t opaques;
            mesurer_opacite(points, (size_t)largeur * hauteur, &mini, &maxi, &opaques);
            printf("[%02u:%02u:%02u.%03u] Image d'un glisser sur un écran virtuel : montrée chez l'autre poste (%ux%u, "
                   "curseur en (%d,%d) ; fenêtre de %ldx%ld à l'écran ; points visibles %zu, opacité %d à %d, "
                   "opaques %zu)\n",
                   t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, largeur, hauteur, x, y,
                   place->right - place->left, place->bottom - place->top,
                   compter_visibles(points, (size_t)largeur * hauteur), mini, maxi, opaques);
        }
        envoyee = 1;
        memcpy(copie, points, octets);
        free(points_envoyes);
        points_envoyes = copie;
        copie = NULL;
        largeur_envoyee = largeur;
        hauteur_envoyee = hauteur;
        x_envoye = x;
        y_envoye = y;
    }
    free(copie);
    free(message);
}

// Envoie l'image rangée lue par le détour, et chaque nouvelle version. Renvoie 1 si l'image est
// montrée ainsi, ou va l'être bientôt : la capture attend ; 0 sans détour réussi.
static int montrer_image_rangee(void)
{
    LONG etat = InterlockedCompareExchange(&etat_detour, 0, 0);
    if (etat == DETOUR_AUCUN || etat == DETOUR_ECHOUE)
        return 0;
    // Bouton relâché : le glisser se termine, l'image ne ferait qu'apparaître un instant chez l'autre
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
        return 1;
    AcquireSRWLockShared(&verrou_detour);
    int prete = message_rangee != NULL;
    if (prete && (!rangee_envoyee || version_rangee != version_rangee_envoyee) &&
        envoyer_message(poste.liaison, MESSAGE_GLISSER_IMAGE_RANGEE, message_rangee, taille_message_rangee)) {
        rangee_envoyee = envoyee = 1;
        version_rangee_envoyee = version_rangee;
        version_description_envoyee = 0;
        SYSTEMTIME t;
        GetLocalTime(&t);
        printf("[%02u:%02u:%02u.%03u] Image d'un glisser sur un écran virtuel : image rangée montrée chez l'autre "
               "poste, %llu ms après le détour\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
               GetTickCount64() - instant_detour);
    }
    ReleaseSRWLockShared(&verrou_detour);
    return prete || GetTickCount64() - instant_detour < ATTENTE_IMAGE_RANGEE_MS;
}

// Envoie chaque nouvelle description du dépôt lue par le détour. L'autre poste l'écrit sur l'image rangée qu'il
// montre, et aussi, quand il reproduit ce glisser, dans son glisser miroir au-dessus du miroir de la vraie cible.
static void envoyer_description_detour(void)
{
    LONG etat = InterlockedCompareExchange(&etat_detour, 0, 0);
    if (etat == DETOUR_AUCUN || etat == DETOUR_ECHOUE)
        return;
    AcquireSRWLockShared(&verrou_detour);
    if (taille_message_description && version_description != version_description_envoyee &&
        envoyer_message(poste.liaison, MESSAGE_GLISSER_DESCRIPTION, message_description, taille_message_description))
        version_description_envoyee = version_description;
    ReleaseSRWLockShared(&verrou_detour);
}

static void demander_detour(POINT curseur)
{
    if (InterlockedCompareExchange(&etat_detour, 0, 0) != DETOUR_AUCUN || !demander_capture_glisser())
        return;
    oublier_lectures_detour();
    InterlockedExchange(&etat_detour, DETOUR_DEMANDE);
    instant_detour = derniere_image_vue = GetTickCount64();
    SetTimer(fenetre, MINUTEUR_DETOUR, PERIODE_DETOUR_MS, NULL);
    SYSTEMTIME t;
    GetLocalTime(&t);
    DWORD processus = 0;
    GetWindowThreadProcessId(image_suivie, &processus);
    WCHAR classe[64] = L"";
    GetClassNameW(image_suivie, classe, (int)_countof(classe));
    printf("[%02u:%02u:%02u.%03u] Capture du glisser : détour demandé, curseur en (%ld,%ld) ; image suivie %p (%ls, "
           "processus %lu%s), glisser de l'autre %d, depuis un miroir %d\n",
           t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, curseur.x, curseur.y, (void *)image_suivie, classe,
           (unsigned long)processus, processus == GetCurrentProcessId() ? ", le partage" : "",
           glisser_de_l_autre_en_cours(), glisser_depuis_miroir_en_cours());
}

// --- Image dessinée dans DragVisualWindow. EnumWindows ne donne pas cette fenêtre : une boucle FindWindowEx depuis
// le bureau la trouve. Seul le carré autour du curseur est copié, puis réduit à ses points visibles. Propre au fil.

#define COTE_ZONE_VISUEL 512
// Tics de MINUTEUR_VISUEL sans mouvement du curseur avant de relever de nouveau sa place dans l'image : la capture a
// rattrapé le dessin de Windows
#define TICS_IMMOBILE_RECALAGE 4
// Curseur presque arrêté : au plus DEPLACEMENT_POSE points par tic, pendant TICS_POSE tics
#define DEPLACEMENT_POSE 2
#define TICS_POSE 2
// Dernière place juste du curseur dans l'image, et taille de l'image où elle a été relevée
static int place_juste;
static int32_t x_juste, y_juste;
static int largeur_juste, hauteur_juste;
static HWND visuel;
static CaptureFenetre *capture_visuel;
static int essais_visuel;
static uint8_t *points_zone;
static size_t capacite_zone;
// Image découpée à ses points visibles, telle que dessinée, avant sa mise à l'échelle de l'écran
static uint8_t *points_dessin;
static size_t capacite_dessin;
// Dessin le plus haut vu depuis l'ouverture de la capture, de quoi compléter une image coupée par le haut de l'écran
// (completer_par_le_haut)
static uint8_t *dessin_garde, *dessin_coupe;
static size_t capacite_garde, capacite_coupe;
static int largeur_garde, hauteur_garde;
// Dernière zone prise : taille, coin à l'écran, curseur à ce moment
static uint32_t largeur_prise_visuel, hauteur_prise_visuel;
static POINT coin_zone, curseur_zone;
// Dernier tour où l'image de DragVisualWindow était montrée chez l'autre
static ULONGLONG derniere_vue_visuel;
// Ouverture de la capture et durée la plus longue d'un tour, pour le journal
static ULONGLONG instant_visuel, tour_visuel_max;

static HWND chercher_visuel(POINT curseur)
{
    for (HWND f = FindWindowExW(NULL, NULL, L"DragVisualWindow", NULL); f;
         f = FindWindowExW(NULL, f, L"DragVisualWindow", NULL)) {
        RECT r;
        DWORD masquee = 0;
        DwmGetWindowAttribute(f, DWMWA_CLOAKED, &masquee, sizeof masquee);
        if (IsWindowVisible(f) && !masquee && GetWindowRect(f, &r) && PtInRect(&r, curseur))
            return f;
    }
    return NULL;
}

int glisser_d_ici_xaml(void)
{
    POINT curseur;
    return !InterlockedCompareExchange(&aide_du_shell_vue, 0, 0) && GetCursorPos(&curseur) &&
           chercher_visuel(curseur) != NULL;
}

static void fermer_visuel(void)
{
    if (capture_visuel) {
        printf("Image d'un glisser sur un écran virtuel : capture de DragVisualWindow fermée après %llu ms, tour le "
               "plus long %llu ms\n", GetTickCount64() - instant_visuel, tour_visuel_max);
        fermer_capture_fenetre(capture_visuel);
    }
    capture_visuel = NULL;
    visuel = NULL;
    essais_visuel = 0;
    largeur_prise_visuel = hauteur_prise_visuel = 0;
    place_juste = 0;
    hauteur_garde = 0;
}

// Place du curseur relevée pour chaque taille d'image de DragVisualWindow, gardée d'un glisser à l'autre : les tailles
// sont peu nombreuses (vignette de fichier, icône) et la place de chacune ne varie pas
#define PLACES_VISUEL 16
static struct {
    int largeur, hauteur;
    int32_t x, y;
} places_visuel[PLACES_VISUEL];
static int nb_places_visuel, prochaine_place_visuel;

static void retenir_place_visuel(int largeur, int hauteur, int32_t x, int32_t y)
{
    int i = 0;
    while (i < nb_places_visuel && (places_visuel[i].largeur != largeur || places_visuel[i].hauteur != hauteur))
        i++;
    if (i == nb_places_visuel) {
        // Pleine : la plus ancienne laisse la place
        if (nb_places_visuel < PLACES_VISUEL)
            nb_places_visuel++;
        else
            i = prochaine_place_visuel, prochaine_place_visuel = (prochaine_place_visuel + 1) % PLACES_VISUEL;
    }
    places_visuel[i].largeur = largeur;
    places_visuel[i].hauteur = hauteur;
    places_visuel[i].x = x;
    places_visuel[i].y = y;
}

// Place du curseur dans une image de cette taille, pas encore relevée dans ce glisser : celle d'un glisser précédent,
// sinon la règle de Windows mesurée sur un écran à 96 ppp : milieu en largeur ; 10 points au-dessus du bas d'une
// vignette (80 × 60, 80 × 80), 11 points sous le bas d'une icône (32 × 32, seule taille d'icône relevée).
// La place est recalée au premier arrêt du curseur.
static void estimer_place_visuel(int largeur, int hauteur, POINT curseur, int32_t *x, int32_t *y)
{
    for (int i = 0; i < nb_places_visuel; i++)
        if (places_visuel[i].largeur == largeur && places_visuel[i].hauteur == hauteur) {
            *x = places_visuel[i].x;
            *y = places_visuel[i].y;
            return;
        }
    UINT ppp = 96, inutile;
    if (FAILED(GetDpiForMonitor(MonitorFromPoint(curseur, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &ppp,
                                &inutile)) || !ppp)
        ppp = 96;
    *x = largeur / 2;
    int icone = hauteur <= (int)((48 * ppp + 48) / 96);
    *y = icone ? hauteur + (int32_t)((11 * ppp + 48) / 96) : hauteur - (int32_t)((10 * ppp + 48) / 96);
}

static int agrandir(uint8_t **tampon, size_t *capacite, size_t octets)
{
    if (octets <= *capacite)
        return 1;
    uint8_t *agrandi = realloc(*tampon, octets);
    if (!agrandi)
        return 0;
    *tampon = agrandi;
    *capacite = octets;
    return 1;
}

// Garde le dessin de points_dessin pour compléter les captures suivantes
static void garder_dessin(int largeur, int hauteur)
{
    size_t octets = (size_t)largeur * hauteur * 4;
    if (!agrandir(&dessin_garde, &capacite_garde, octets)) {
        hauteur_garde = 0;
        return;
    }
    memcpy(dessin_garde, points_dessin, octets);
    largeur_garde = largeur;
    hauteur_garde = hauteur;
}

// Glisser XAML : Windows dessine l'image à l'échelle du poste, plus grande que sur un écran virtuel d'échelle moindre,
// et n'en dessine pas la partie qui sort par le haut de l'écran. Chez l'autre, à la bonne échelle, l'image entière
// tiendrait encore : il la verrait coupée en pleine fenêtre. Chaque capture enrichit le dessin gardé : entière, elle
// le remplace ; coupée, elle est posée en bas du dessin gardé, qui fournit le haut, et le résultat est gardé à son tour
// (le bas, avec le texte du dépôt, vient toujours de la dernière capture). Une capture coupée qui ne peut pas être un
// morceau du dessin gardé (aussi haute ou plus large) le remplace telle quelle : l'image a changé, ou le glisser est
// arrivé déjà coupé et s'en approche peu à peu.
// Points de points_dessin, taille et coin dans la zone mis à jour ; renvoie 1 si la capture a été complétée.
// haut_image : haut des points visibles à l'écran.
static int completer_par_le_haut(POINT curseur, LONG haut_image, int *largeur, int *hauteur, int *gauche, int *haut)
{
    MONITORINFO ecran = { sizeof ecran };
    if (!GetMonitorInfoW(MonitorFromPoint(curseur, MONITOR_DEFAULTTONEAREST), &ecran))
        return 0;
    // Une bande coupée peut être plus étroite que l'image, prise dans l'arrondi de ses coins du haut, jamais plus large
    if (haut_image > ecran.rcMonitor.top || !hauteur_garde || *hauteur >= hauteur_garde || *largeur > largeur_garde) {
        garder_dessin(*largeur, *hauteur);
        return 0;
    }
    size_t octets = (size_t)*largeur * *hauteur * 4, octets_garde = (size_t)largeur_garde * hauteur_garde * 4;
    if (!agrandir(&dessin_coupe, &capacite_coupe, octets) || !agrandir(&points_dessin, &capacite_dessin, octets_garde))
        return 0;
    memcpy(dessin_coupe, points_dessin, octets);
    memcpy(points_dessin, dessin_garde, octets_garde);
    int manque = hauteur_garde - *hauteur, decalage = (largeur_garde - *largeur) / 2;
    for (int i = 0; i < *hauteur; i++)
        memcpy(points_dessin + ((size_t)(manque + i) * largeur_garde + decalage) * 4,
               dessin_coupe + (size_t)i * *largeur * 4, (size_t)*largeur * 4);
    memcpy(dessin_garde, points_dessin, octets_garde);
    *gauche -= decalage;
    *haut -= manque;
    *largeur = largeur_garde;
    *hauteur = hauteur_garde;
    return 1;
}

// Hauteur du signe de l'effet sous le bas de l'élément glissé, à 96 ppp
#define DEPASSEMENT_SIGNE 3

// Image coupée par le haut de l'écran, déjà à l'échelle de celui-ci : l'élément glissé est complété par l'image du
// Shell. Le texte du dépôt et le signe n'existent que dans la capture : completer_par_le_haut les garde.
// points, taille et place du curseur mis à jour
static void completer_par_le_fond(UINT ppp, int *largeur, int *hauteur, int *decalage_x, int *decalage_y)
{
    int l = 0, h = 0;
    AcquireSRWLockShared(&verrou_detour);
    uint8_t *complet =
        completer_avec_fond(points, *largeur, *hauteur, &fond, MulDiv(DEPASSEMENT_SIGNE, ppp, 96), &l, &h);
    ReleaseSRWLockShared(&verrou_detour);
    if (!complet)
        return;
    free(points);
    points = complet;
    capacite_points = (size_t)l * h * 4;
    *decalage_x = (l - *largeur) / 2;
    *decalage_y = h - *hauteur;
    *largeur = l;
    *hauteur = h;
}

// Montre chez l'autre l'image de DragVisualWindow sous le curseur ; renvoie 1 si elle y est montrée
static int montrer_visuel(POINT curseur)
{
    HWND f = chercher_visuel(curseur);
    if (f != visuel) {
        fermer_visuel();
        visuel = f;
    }
    RECT place;
    if (!f || !GetWindowRect(f, &place) || !(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
        return 0;
    if (!capture_visuel) {
        if (essais_visuel >= ESSAIS_CAPTURE)
            return 0;
        OptionsCaptureFenetre options = { .taille_fixe = 1 };
        capture_visuel = ouvrir_capture_fenetre(f, &options);
        if (!capture_visuel && ++essais_visuel == ESSAIS_CAPTURE)
            printf("Image d'un glisser sur un écran virtuel : capture de DragVisualWindow impossible (0x%08lx)\n",
                   (unsigned long)options.resultat);
        if (!capture_visuel)
            return 0;
        instant_visuel = GetTickCount64();
        tour_visuel_max = 0;
    }
    RECT zone = { curseur.x - place.left - COTE_ZONE_VISUEL / 2, curseur.y - place.top - COTE_ZONE_VISUEL / 2 };
    zone.right = zone.left + COTE_ZONE_VISUEL;
    zone.bottom = zone.top + COTE_ZONE_VISUEL;
    uint32_t l, h;
    if (prendre_partie_fenetre(capture_visuel, &zone, &points_zone, &capacite_zone, &l, &h) == S_OK) {
        largeur_prise_visuel = l;
        hauteur_prise_visuel = h;
        coin_zone.x = place.left + max(zone.left, 0);
        coin_zone.y = place.top + max(zone.top, 0);
        curseur_zone = curseur;
    }
    if (!largeur_prise_visuel)
        return 0;
    // Rectangle des points visibles
    int gauche = (int)largeur_prise_visuel, droite = -1, haut = (int)hauteur_prise_visuel, bas = -1;
    for (uint32_t y = 0; y < hauteur_prise_visuel; y++)
        for (uint32_t x = 0; x < largeur_prise_visuel; x++)
            if (points_zone[((size_t)y * largeur_prise_visuel + x) * 4 + 3]) {
                gauche = min(gauche, (int)x);
                droite = max(droite, (int)x);
                haut = min(haut, (int)y);
                bas = max(bas, (int)y);
            }
    if (droite < 0)
        return 0;
    // Glisser de l'aide du Shell (glisser mené ici pour l'autre poste, ou source d'ici dont la SysDragImage est cachée
    // ou retirée au-dessus d'une application du Windows Store ou d'un contrôle XAML) : l'image est dessinée à l'échelle
    // de l'écran sous le curseur, celle de l'écran reproduit, et part telle quelle. Glisser d'ici parti d'un contrôle
    // XAML, jamais de SysDragImage (fil d'Ariane de l'Explorateur) : elle est dessinée à l'échelle générale du poste,
    // quel que soit l'écran (mesuré : deux fois trop grande sur un écran virtuel à 100 % d'un poste à 200 %, deux fois
    // trop petite dans l'autre sens), et part à l'échelle de l'écran virtuel. Dans ce cas, près du haut de l'écran, le
    // haut de l'image sort de l'écran : Windows ne le dessine pas, l'image part tronquée. La SysDragImage d'un glisser
    // précédent peut rester, cachée : seule compte celle montrée depuis l'appui.
    int dessin_au_poste = !glisser_de_l_autre_en_cours() && !InterlockedCompareExchange(&aide_du_shell_vue, 0, 0);
    UINT ppp_poste = GetDpiForSystem(), ppp_ecran = 0, inutile;
    if (!dessin_au_poste ||
        FAILED(GetDpiForMonitor(MonitorFromPoint(curseur, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &ppp_ecran,
                                &inutile)) || !ppp_ecran || !ppp_poste)
        ppp_ecran = ppp_poste = 1;
    int largeur_dessin = droite - gauche + 1, hauteur_dessin = bas - haut + 1;
    int largeur = max(1, (int)((largeur_dessin * ppp_ecran + ppp_poste / 2) / ppp_poste));
    int hauteur = max(1, (int)((hauteur_dessin * ppp_ecran + ppp_poste / 2) / ppp_poste));
    size_t octets_dessin = (size_t)largeur_dessin * hauteur_dessin * 4, octets = (size_t)largeur * hauteur * 4;
    if (octets_dessin > capacite_dessin) {
        uint8_t *agrandi = realloc(points_dessin, octets_dessin);
        if (!agrandi)
            return 0;
        points_dessin = agrandi;
        capacite_dessin = octets_dessin;
    }
    if (octets > capacite_points) {
        uint8_t *agrandi = realloc(points, octets);
        if (!agrandi)
            return 0;
        points = agrandi;
        capacite_points = octets;
    }
    for (int i = 0; i < hauteur_dessin; i++)
        memcpy(points_dessin + (size_t)i * largeur_dessin * 4,
               points_zone + (((size_t)(haut + i)) * largeur_prise_visuel + gauche) * 4, (size_t)largeur_dessin * 4);
    MONITORINFO ecran = { sizeof ecran };
    int coupee = dessin_au_poste &&
                 GetMonitorInfoW(MonitorFromPoint(curseur_zone, MONITOR_DEFAULTTONEAREST), &ecran) &&
                 coin_zone.y + haut <= ecran.rcMonitor.top;
    // Image coupée par le haut de l'écran : son haut vient du dessin gardé
    if (completer_par_le_haut(curseur, coin_zone.y + haut, &largeur_dessin, &hauteur_dessin, &gauche, &haut)) {
        largeur = max(1, (int)((largeur_dessin * ppp_ecran + ppp_poste / 2) / ppp_poste));
        hauteur = max(1, (int)((hauteur_dessin * ppp_ecran + ppp_poste / 2) / ppp_poste));
        octets = (size_t)largeur * hauteur * 4;
        if (octets > capacite_points) {
            uint8_t *agrandi = realloc(points, octets);
            if (!agrandi)
                return 0;
            points = agrandi;
            capacite_points = octets;
        }
    }
    if (largeur == largeur_dessin && hauteur == hauteur_dessin)
        memcpy(points, points_dessin, octets);
    else
        redimensionner_points(points_dessin, largeur_dessin, hauteur_dessin, points, largeur, hauteur);
    int decalage_x = 0, decalage_y = 0;
    if (coupee)
        completer_par_le_fond(ppp_ecran, &largeur, &hauteur, &decalage_x, &decalage_y);
    // Place du curseur dans l'image. La fenêtre suit le curseur avec du retard : relevée pendant un mouvement rapide,
    // la place garderait ce retard, et l'image resterait décalée du curseur chez l'autre. Elle n'est donc relevée que
    // le curseur presque arrêté : à la première image, à une nouvelle taille, et au repos complet s'il faut la
    // recaler. Le reste du temps, la dernière place juste sert. Pour une taille pas encore relevée dans ce glisser,
    // l'image part tout de suite à une place estimée (estimer_place_visuel) : chez l'autre, elle reste ainsi collée
    // au curseur, quitte à montrer son contenu avec un peu de retard, au lieu d'attendre l'arrêt du curseur.
    // Un renvoi à chaque mouvement ferait aussi clignoter l'image chez l'autre, qui relit chaque nouvelle image.
    static POINT curseur_precedent;
    static int tics_immobile, tics_pose;
    tics_immobile = curseur.x == curseur_precedent.x && curseur.y == curseur_precedent.y ? tics_immobile + 1 : 0;
    tics_pose = abs(curseur.x - curseur_precedent.x) <= DEPLACEMENT_POSE &&
                        abs(curseur.y - curseur_precedent.y) <= DEPLACEMENT_POSE
                    ? tics_pose + 1
                    : 0;
    curseur_precedent = curseur;
    int32_t x = (int32_t)((curseur_zone.x - (coin_zone.x + gauche)) * (int)ppp_ecran / (int)ppp_poste) + decalage_x;
    int32_t y = (int32_t)((curseur_zone.y - (coin_zone.y + haut)) * (int)ppp_ecran / (int)ppp_poste) + decalage_y;
    int nouvelle_taille = largeur != largeur_juste || hauteur != hauteur_juste;
    if ((tics_pose >= TICS_POSE && (!place_juste || nouvelle_taille)) ||
        (tics_immobile >= TICS_IMMOBILE_RECALAGE && (x != x_juste || y != y_juste))) {
        place_juste = 1;
        x_juste = x;
        y_juste = y;
        largeur_juste = largeur;
        hauteur_juste = hauteur;
        retenir_place_visuel(largeur, hauteur, x, y);
        printf("Image d'un glisser sur un écran virtuel : curseur relevé en (%d,%d) dans l'image de DragVisualWindow "
               "de %dx%d (dessin de %dx%d)\n", x, y, largeur, hauteur, largeur_dessin, hauteur_dessin);
    }
    if (place_juste && !nouvelle_taille) {
        x = x_juste;
        y = y_juste;
    } else {
        estimer_place_visuel(largeur, hauteur, curseur, &x, &y);
    }
    // L'image rangée laisse la place
    if (rangee_envoyee)
        envoyer_retrait();
    int deja = visuel_envoye;
    envoyer_image((uint32_t)largeur, (uint32_t)hauteur, x, y, &place, dessin_au_poste ? IMAGE_GLISSER_SIGNE : 0);
    visuel_envoye = envoyee;
    if (visuel_envoye && !deja) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        printf("[%02u:%02u:%02u.%03u] Image d'un glisser sur un écran virtuel : image de DragVisualWindow montrée chez "
               "l'autre poste, %llu ms après l'ouverture de sa capture (%dx%d, %s)\n", t.wHour, t.wMinute, t.wSecond,
               t.wMilliseconds, GetTickCount64() - instant_visuel, largeur, hauteur,
               dessin_au_poste ? "sans SysDragImage, dessinée à l'échelle du poste et remise à celle de l'écran"
                               : "glisser de l'aide du Shell, à l'échelle de l'écran");
    }
    return visuel_envoye;
}

// Fin du glisser du détour : bouton gauche relâché, ou plus d'image du glisser depuis un moment (Échap)
static void verifier_fin_detour(void)
{
    if (InterlockedCompareExchange(&etat_detour, 0, 0) == DETOUR_AUCUN) {
        KillTimer(fenetre, MINUTEUR_DETOUR);
        return;
    }
    envoyer_description_detour();
    ULONGLONG maintenant = GetTickCount64();
    int image_visible = image_suivie && IsWindowVisible(image_suivie);
    POINT curseur;
    int sur_virtuel = GetCursorPos(&curseur) && sur_un_ecran_virtuel(curseur);
    // L'image de DragVisualWindow, montrée par suivre_visuel, tient aussi le glisser pour vivant
    if (image_visible || visuel_envoye)
        derniere_image_vue = maintenant;
    // Image rangée montrée alors que la fenêtre de l'image a disparu : retirée si l'absence dure, ou si le curseur a
    // quitté les écrans virtuels entre-temps
    if (rangee_envoyee && !image_visible &&
        (maintenant - derniere_image_vue > ABSENCE_IMAGE_MS || !sur_virtuel || glisser_depuis_miroir_en_cours()))
        envoyer_retrait();
    int relache = !(GetAsyncKeyState(VK_LBUTTON) & 0x8000);
    if (!relache && maintenant - derniere_image_vue <= ATTENTE_FIN_SANS_IMAGE_MS)
        return;
    KillTimer(fenetre, MINUTEUR_DETOUR);
    finir_capture_glisser();
    if (relache)
        annoncer_bouton_relache_aux_cibles();
    else
        SetTimer(fenetre, MINUTEUR_BOUTON, PERIODE_BOUTON_MS, NULL);
    InterlockedExchange(&etat_detour, DETOUR_AUCUN);
    oublier_lectures_detour();
    if (rangee_envoyee)
        envoyer_retrait();
    printf("Capture du glisser : fin du glisser (%s), objet rendu\n", relache ? "bouton relâché" : "plus d'image");
}

// Tic de MINUTEUR_VISUEL : bouton tenu, curseur sur un écran virtuel, sans SysDragImage, l'image du glisser est
// peut-être dans DragVisualWindow. Un glisser d'ici reproduit par l'autre est montré : l'image remplace alors celle
// de son glisser miroir (remplacer_image_glisser_miroir). Un glisser de l'autre mené ici pour lui aussi : l'autre
// masque l'image que l'aide dessine au-dessus du miroir et montre celle-ci, avec le refus de l'application.
// Pas pour un glisser parti d'un miroir chez l'autre : celui-ci montre déjà la sienne.
static void suivre_visuel(void)
{
    POINT curseur = { 0, 0 };
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
        InterlockedExchange(&aide_du_shell_vue, 0), noter_image_fond(NULL, 0);
    int possible = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !(image_suivie && IsWindowVisible(image_suivie)) &&
                   GetCursorPos(&curseur) && sur_un_ecran_virtuel(curseur) && !glisser_miroir_depuis_en_cours() &&
                   !image_donnee_au_glisser_de_l_autre();
    if (!possible) {
        if (visuel_envoye)
            envoyer_retrait();
        fermer_visuel();
        return;
    }
    ULONGLONG maintenant = GetTickCount64();
    if (montrer_visuel(curseur)) {
        derniere_vue_visuel = maintenant;
        tour_visuel_max = max(tour_visuel_max, GetTickCount64() - maintenant);
    } else if (visuel_envoye && maintenant - derniere_vue_visuel > ABSENCE_IMAGE_MS) {
        envoyer_retrait();
    }
}

static void suivre(void)
{
    if (!image_suivie || !IsWindow(image_suivie) || !IsWindowVisible(image_suivie)) {
        arreter_suivi();
        return;
    }
    // Personne ne la voit ici quand le curseur est sur un écran virtuel. L'autre a déjà une image quand il mène
    // lui-même le glisser : repris chez lui, ou mené ici pour lui, ou parti d'un miroir chez lui. Dans ce dernier cas,
    // l'image est celle du glisser miroir d'ici, montrée par la cible survolée : un détour la lui volerait.
    POINT curseur;
    RECT place;
    if (!GetCursorPos(&curseur) || !sur_un_ecran_virtuel(curseur) || !GetWindowRect(image_suivie, &place) ||
        glisser_de_l_autre_en_cours() || glisser_miroir_depuis_en_cours()) {
        envoyer_retrait();
        return;
    }
    // SysDragImage revenue : l'image de DragVisualWindow laisse la place à l'image rangée, renvoyée plus bas
    if (visuel_envoye)
        envoyer_retrait();
    fermer_visuel();
    demander_detour(curseur);
    // Reproduit par l'autre poste, qui montre l'image de son glisser miroir : le détour ne sert qu'au texte du dépôt
    if (glisser_depuis_miroir_en_cours()) {
        envoyer_retrait();
        envoyer_description_detour();
        return;
    }
    int rangee = montrer_image_rangee();
    envoyer_description_detour();
    if (rangee)
        return;
    if (!capture) {
        // Tout juste montrée, la fenêtre peut refuser la capture (0x8007139f) : nouvel essai au tic suivant
        OptionsCaptureFenetre options = { 0 };
        capture = ouvrir_capture_fenetre(image_suivie, &options);
        essais_capture++;
        if (!capture && essais_capture < ESSAIS_CAPTURE)
            return;
        if (!capture) {
            printf("Image d'un glisser sur un écran virtuel : capture impossible (0x%08lx)\n",
                   (unsigned long)options.resultat);
            arreter_suivi();
            return;
        }
        if (essais_capture > 1)
            printf("Image d'un glisser sur un écran virtuel : capture ouverte au %de essai\n", essais_capture);
    }
    uint32_t largeur, hauteur;
    if (prendre_image_fenetre(capture, &points, &capacite_points, &largeur, &hauteur) == S_OK) {
        largeur_prise = largeur;
        hauteur_prise = hauteur;
    }
    if (!largeur_prise || !hauteur_prise || largeur_prise > COTE_MAX_IMAGE_GLISSER ||
        hauteur_prise > COTE_MAX_IMAGE_GLISSER)
        return;
    // L'aide place sa fenêtre sous le curseur, la place du curseur dans l'image à l'endroit du curseur. Relevée une
    // fois par taille d'image : la fenêtre suit le curseur avec un peu de retard.
    int32_t x = x_envoye, y = y_envoye;
    if (!envoyee || largeur_prise != largeur_envoyee || hauteur_prise != hauteur_envoyee) {
        x = curseur.x - place.left;
        y = curseur.y - place.top;
        // Échelles en jeu, pour savoir à laquelle Windows a dessiné l'image (cadre blanc deux fois trop grand chez
        // l'autre, vu une fois et pas reproduit)
        UINT ppp_ecran = 0, inutile;
        GetDpiForMonitor(MonitorFromPoint(curseur, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &ppp_ecran, &inutile);
        printf("Image d'un glisser sur un écran virtuel : capture de SysDragImage de %ux%u, fenêtre à %u ppp, écran "
               "sous le curseur à %u ppp, poste à %u ppp\n",
               largeur_prise, hauteur_prise, GetDpiForWindow(image_suivie), ppp_ecran, GetDpiForSystem());
    }
    envoyer_image(largeur_prise, hauteur_prise, x, y, &place, 0);
}

static void CALLBACK evenement_fenetre(HWINEVENTHOOK h, DWORD evenement, HWND f, LONG objet, LONG enfant, DWORD fil_f,
                                       DWORD instant)
{
    (void)h, (void)fil_f, (void)instant;
    if (objet != OBJID_WINDOW || enfant != CHILDID_SELF || !f)
        return;
    if (evenement == EVENT_OBJECT_SHOW) {
        // Celle d'une cible d'écran virtuel : le glisser part chez l'autre, qui le reprend avec son image
        DWORD processus = 0;
        GetWindowThreadProcessId(f, &processus);
        if (processus != identifiant_processus_cibles() && est_image_glisser(f))
            InterlockedExchange(&aide_du_shell_vue, 1);
        if (image_suivie || processus == identifiant_processus_cibles() || !est_image_glisser(f))
            return;
        image_suivie = f;
        SetTimer(fenetre, MINUTEUR_SUIVI, PERIODE_SUIVI_MS, NULL);
        suivre();
    } else if (f == image_suivie) {
        arreter_suivi();
    }
}

// --- Image reçue de l'autre, montrée ici

static SRWLOCK verrou_recue = SRWLOCK_INIT;
static ImageGlisser image_recue;
static uint8_t *points_recus;
// Propres au fil
static int32_t x_montre, y_montre;
static int montree;
// Montrée, mais cachée par cacher_sous_visuel
static int masquee_par_visuel;
static POINT derniere_place = { INT32_MIN, INT32_MIN };

void recevoir_image_glisser_montree(const uint8_t *contenu, uint32_t longueur)
{
    if (!fenetre)
        return;
    if (longueur == 0) {
        remplacer_image_glisser_miroir(NULL);
        masquer_image_aide_des_cibles(0);
        // Glisser XAML : son retour sur l'autre poste retire l'image, mais un nouveau passage ici garde la flèche dès
        // le premier survol, sans attendre l'image capturée
        garder_la_fleche(glisser_miroir_depuis_xaml());
        PostMessageW(fenetre, MESSAGE_IMAGE_RECUE, 0, 0);
        if (fenetre_rangee)
            PostMessageW(fenetre_rangee, MESSAGE_RANGEE, 0, 0);
        return;
    }
    ImageGlisser image;
    if (!lire_image_glisser(contenu, longueur, &image))
        return;
    size_t octets;
    uint8_t *copie;
    if (!(copie = malloc(octets = (size_t)image.largeur * image.hauteur * 4)))
        return;
    // Le glisser miroir d'ici reproduit celui de l'autre, qui n'envoie alors que l'image de DragVisualWindow.
    // Windows dessine l'image du glisser miroir toujours translucide : il reçoit à la place une image transparente,
    // de même taille, et l'image reçue est montrée ici, opaque, comme hors du glisser miroir.
    if (glisser_miroir_depuis_en_cours()) {
        uint8_t *transparents = calloc(octets, 1);
        if (transparents) {
            ImageGlisser invisible = image;
            invisible.points = transparents;
            remplacer_image_glisser_miroir(&invisible);
            free(transparents);
        }
    }
    // Un glisser au-dessus du miroir d'une application du Windows Store, reproduit chez l'autre : l'image que l'aide
    // dessine au-dessus de la cible du miroir laisse la place à celle de DragVisualWindow, qui montre le refus de
    // l'application comme dans un glisser resté chez l'autre. Elle dessine l'effet : la source pose la flèche.
    masquer_image_aide_des_cibles(1);
    // Signe de l'effet dessiné dans l'image, comme le fait Windows pour un glisser XAML : la flèche reste le curseur
    garder_la_fleche((image.options & IMAGE_GLISSER_SIGNE) != 0);
    memcpy(copie, image.points, octets);
    image.points = NULL;
    AcquireSRWLockExclusive(&verrou_recue);
    free(points_recus);
    points_recus = copie;
    image_recue = image;
    ReleaseSRWLockExclusive(&verrou_recue);
    PostMessageW(fenetre, MESSAGE_IMAGE_RECUE, 1, 0);
}

void retirer_image_glisser_montree(void)
{
    masquer_image_aide_des_cibles(0);
    if (fenetre)
        PostMessageW(fenetre, MESSAGE_IMAGE_RECUE, 0, 0);
    if (fenetre_rangee)
        PostMessageW(fenetre_rangee, MESSAGE_RANGEE, 0, 0);
}

// Au-dessus d'une cible XAML d'ici qui accepte le dépôt, Windows dessine pour le glisser miroir le badge de la cible
// dans DragVisualWindow, sans image. L'image reçue porte le badge de l'autre poste et reste au-dessus (bande de l'accès
// d'interface), d'où deux textes : elle est cachée tant que DragVisualWindow est sous le curseur. Quand le dépôt est
// refusé (Calculatrice), Windows n'y dessine qu'un petit sens interdit, que l'image recouvre : elle reste montrée.
// Renvoie 1 si elle est cachée.
static int cacher_sous_visuel(POINT c)
{
    int cacher = glisser_miroir_depuis_permis() && chercher_visuel(c) != NULL;
    if (cacher == masquee_par_visuel)
        return cacher;
    masquee_par_visuel = cacher;
    if (cacher)
        ShowWindow(fenetre, SW_HIDE);
    else
        derniere_place.x = INT32_MIN;
    SYSTEMTIME t;
    GetLocalTime(&t);
    printf("[%02u:%02u:%02u.%03u] Image d'un glisser de l'autre poste %s\n", t.wHour, t.wMinute, t.wSecond,
           t.wMilliseconds, cacher ? "cachée : DragVisualWindow d'ici sous le curseur" : "remontrée");
    return cacher;
}

static void placer_sous_curseur(void)
{
    POINT c;
    if (!montree || !GetCursorPos(&c) || cacher_sous_visuel(c))
        return;
    POINT place = { c.x - x_montre, c.y - y_montre };
    if (place.x == derniere_place.x && place.y == derniere_place.y)
        return;
    derniere_place = place;
    SetWindowPos(fenetre, HWND_TOPMOST, place.x, place.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void cacher(void)
{
    KillTimer(fenetre, MINUTEUR_PLACE);
    if (montree)
        ShowWindow(fenetre, SW_HIDE);
    montree = 0;
    masquee_par_visuel = 0;
}

// Points tels que l'aide de Windows les montre chez l'autre : couleurs déjà multipliées par l'opacité, comme les
// veut UpdateLayeredWindow
static void montrer_image_recue(void)
{
    AcquireSRWLockExclusive(&verrou_recue);
    ImageGlisser image = image_recue;
    uint8_t *recus = points_recus;
    points_recus = NULL;
    ReleaseSRWLockExclusive(&verrou_recue);
    if (!recus)
        return;
    BITMAPINFO info = { .bmiHeader = { sizeof(BITMAPINFOHEADER), image.largeur, -(LONG)image.hauteur, 1, 32,
                                       BI_RGB } };
    uint8_t *cible = NULL;
    HDC ecran = GetDC(NULL), dc = CreateCompatibleDC(ecran);
    HBITMAP bitmap = CreateDIBSection(ecran, &info, DIB_RGB_COLORS, (void **)&cible, NULL, 0);
    if (bitmap) {
        memcpy(cible, recus, (size_t)image.largeur * image.hauteur * 4);
        HGDIOBJ ancienne = SelectObject(dc, bitmap);
        POINT c = { 0, 0 }, origine = { 0, 0 };
        GetCursorPos(&c);
        POINT place = { c.x - image.x, c.y - image.y };
        SIZE taille = { image.largeur, image.hauteur };
        BLENDFUNCTION melange = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        if (UpdateLayeredWindow(fenetre, ecran, &place, &taille, dc, &origine, 0, &melange, ULW_ALPHA)) {
            if (!montree) {
                SYSTEMTIME t;
                GetLocalTime(&t);
                printf("[%02u:%02u:%02u.%03u] Image d'un glisser de l'autre poste montrée ici (%ux%u)\n", t.wHour,
                       t.wMinute, t.wSecond, t.wMilliseconds, image.largeur, image.hauteur);
            }
            x_montre = image.x;
            y_montre = image.y;
            derniere_place = place;
            if (!cacher_sous_visuel(c))
                SetWindowPos(fenetre, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                                                                    SWP_SHOWWINDOW);
            if (!montree)
                SetTimer(fenetre, MINUTEUR_PLACE, PERIODE_PLACE_MS, NULL);
            montree = 1;
        }
        SelectObject(dc, ancienne);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    ReleaseDC(NULL, ecran);
    free(recus);
}

// --- Image rangée reçue de l'autre, montrée ici par l'aide de Windows
// L'aide montre une image et un texte de dépôt sous le curseur sans glisser en cours : l'objet reçoit l'image
// (InitializeFromBitmap) et la description, puis l'aide côté cible est appelée comme pendant un survol (DragEnter,
// DragOver à chaque position). Elle dessine l'image à l'échelle de la fenêtre passée à DragEnter : une fenêtre
// invisible, créée sur l'écran du curseur et recréée quand il change d'écran (sonde_taille_image_glisser, montrer).
// Fil à part, en mode OLE, que l'aide demande.

#define CLASSE_SUPPORT_RANGEE L"PartageFenetresSupportImageRangee"
#define MINUTEUR_RANGEE 1
#define PERIODE_RANGEE_MS 8

static HANDLE fil_rangee, fil_rangee_pret;
static SRWLOCK verrou_rangee = SRWLOCK_INIT;
static ImageGlisser rangee_recue;
static uint8_t *points_rangee;
static DescriptionGlisser description_recue = { DESCRIPTION_GLISSER_AUCUNE, "", "" };
// Propres au fil de l'image rangée
static IDataObject *objet_rangee;
static IDropTargetHelper *aide_rangee;
static HWND support_rangee;
static HMONITOR ecran_support;
static DWORD effet_rangee = DROPEFFECT_COPY;
static int description_valable;
// Points de l'image rangée montrée, tels que reçus, pour la vignette du glisser reproduit ; sous verrou_rangee
static ImageGlisser vignette_rangee;
static uint8_t *points_vignette;

static void oublier_vignette_rangee(void)
{
    AcquireSRWLockExclusive(&verrou_rangee);
    free(points_vignette);
    points_vignette = NULL;
    ReleaseSRWLockExclusive(&verrou_rangee);
}

int confier_vignette_rangee(IDataObject *objet)
{
    AcquireSRWLockShared(&verrou_rangee);
    int confiee = points_vignette && confier_vignette(objet, points_vignette, vignette_rangee.largeur,
                                                      vignette_rangee.hauteur, identifiant_processus_cibles());
    ReleaseSRWLockShared(&verrou_rangee);
    return confiee;
}

void recevoir_image_rangee(const uint8_t *contenu, uint32_t longueur)
{
    ImageGlisser image;
    size_t octets;
    uint8_t *copie;
    if (!fenetre_rangee || !lire_image_glisser(contenu, longueur, &image) ||
        !(copie = malloc(octets = (size_t)image.largeur * image.hauteur * 4)))
        return;
    memcpy(copie, image.points, octets);
    image.points = NULL;
    AcquireSRWLockExclusive(&verrou_rangee);
    free(points_rangee);
    points_rangee = copie;
    rangee_recue = image;
    ReleaseSRWLockExclusive(&verrou_rangee);
    PostMessageW(fenetre_rangee, MESSAGE_RANGEE, 1, 0);
}

void recevoir_description_glisser(const uint8_t *contenu, uint32_t longueur)
{
    DescriptionGlisser d;
    if (!lire_description_glisser(contenu, longueur, &d))
        return;
    transmettre_description_aux_cibles(&d);
    if (!fenetre_rangee)
        return;
    AcquireSRWLockExclusive(&verrou_rangee);
    description_recue = d;
    ReleaseSRWLockExclusive(&verrou_rangee);
    PostMessageW(fenetre_rangee, MESSAGE_RANGEE, 2, 0);
}

// Fenêtre de l'image de l'aide (format « DragWindow » de l'objet), NULL si inconnue
static HWND fenetre_image_aide(void)
{
    HWND h = NULL;
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"DragWindow"), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    if (objet_rangee && IDataObject_GetData(objet_rangee, &format, &support) == S_OK) {
        const DWORD *poignee = support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= sizeof(DWORD)
                                   ? GlobalLock(support.hGlobal)
                                   : NULL;
        if (poignee) {
            h = (HWND)(ULONG_PTR)*poignee;
            GlobalUnlock(support.hGlobal);
        }
        ReleaseStgMedium(&support);
    }
    return h;
}

// Écrit la dernière description reçue dans l'objet ; l'effet montré suit son genre
static void appliquer_description(void)
{
    AcquireSRWLockShared(&verrou_rangee);
    DescriptionGlisser d = description_recue;
    ReleaseSRWLockShared(&verrou_rangee);
    if (!objet_rangee)
        return;
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_DROPDESCRIPTION), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support = { TYMED_HGLOBAL };
    support.hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPDESCRIPTION));
    DROPDESCRIPTION *p = support.hGlobal ? GlobalLock(support.hGlobal) : NULL;
    if (!p)
        return;
    p->type = (DROPIMAGETYPE)d.genre;
    MultiByteToWideChar(CP_UTF8, 0, d.message, -1, p->szMessage, MAX_PATH);
    MultiByteToWideChar(CP_UTF8, 0, d.insere, -1, p->szInsert, MAX_PATH);
    p->szMessage[MAX_PATH - 1] = p->szInsert[MAX_PATH - 1] = 0;
    GlobalUnlock(support.hGlobal);
    if (FAILED(IDataObject_SetData(objet_rangee, &format, &support, TRUE)))
        GlobalFree(support.hGlobal);
    description_valable = d.genre != DESCRIPTION_GLISSER_AUCUNE;
    effet_rangee = d.genre == DROPIMAGE_MOVE   ? DROPEFFECT_MOVE
                   : d.genre == DROPIMAGE_LINK ? DROPEFFECT_LINK
                   : d.genre == DROPIMAGE_NONE ? DROPEFFECT_NONE
                                               : DROPEFFECT_COPY;
}

// Fenêtre invisible sur l'écran du point, à laquelle l'aide rattache l'image
static void poser_support(POINT p)
{
    if (support_rangee) {
        IDropTargetHelper_DragLeave(aide_rangee);
        DestroyWindow(support_rangee);
    }
    support_rangee = CreateWindowExW(WS_EX_TOOLWINDOW, CLASSE_SUPPORT_RANGEE, L"", WS_POPUP, p.x, p.y, 1, 1, NULL,
                                     NULL, GetModuleHandleW(NULL), NULL);
    ecran_support = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    if (support_rangee)
        IDropTargetHelper_DragEnter(aide_rangee, support_rangee, objet_rangee, &p, effet_rangee);
}

static void arreter_rangee(void)
{
    KillTimer(fenetre_rangee, MINUTEUR_RANGEE);
    if (support_rangee) {
        IDropTargetHelper_DragLeave(aide_rangee);
        DestroyWindow(support_rangee);
        support_rangee = NULL;
    }
    oublier_vignette_rangee();
    if (objet_rangee) {
        IDataObject_Release(objet_rangee);
        objet_rangee = NULL;
        SYSTEMTIME t;
        GetLocalTime(&t);
        printf("[%02u:%02u:%02u.%03u] Image rangée d'un glisser de l'autre poste retirée\n", t.wHour, t.wMinute,
               t.wSecond, t.wMilliseconds);
    }
}

// Points reçus tels que l'aide de Windows les montre chez l'autre : elle les multiplie encore par 191/255 (constaté,
// sonde_image_glisser), l'opération est d'abord défaite
static void montrer_rangee(void)
{
    AcquireSRWLockExclusive(&verrou_rangee);
    ImageGlisser image = rangee_recue;
    uint8_t *recus = points_rangee;
    points_rangee = NULL;
    ReleaseSRWLockExclusive(&verrou_rangee);
    if (!recus || !aide_rangee) {
        free(recus);
        return;
    }
    arreter_rangee();
    // L'image capturée, s'il y en avait une, laisse la place
    if (fenetre)
        PostMessageW(fenetre, MESSAGE_IMAGE_RECUE, 0, 0);
    BITMAPINFO info = { .bmiHeader = { sizeof(BITMAPINFOHEADER), image.largeur, -(LONG)image.hauteur, 1, 32,
                                       BI_RGB } };
    uint8_t *cible = NULL;
    HBITMAP bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&cible, NULL, 0);
    size_t octets = (size_t)image.largeur * image.hauteur * 4;
    for (size_t i = 0; bitmap && i < octets; i++) {
        uint32_t v = ((uint32_t)recus[i] * 255 + 95) / 191;
        cible[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    // Gardés pour la vignette, retirés avec l'image (arreter_rangee)
    AcquireSRWLockExclusive(&verrou_rangee);
    vignette_rangee = image;
    points_vignette = recus;
    ReleaseSRWLockExclusive(&verrou_rangee);
    IDragSourceHelper *aide_source = NULL;
    HRESULT r = bitmap && SUCCEEDED(SHCreateDataObject(NULL, 0, NULL, NULL, &IID_IDataObject, (void **)&objet_rangee))
                    ? CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER, &IID_IDragSourceHelper,
                                       (void **)&aide_source)
                    : E_FAIL;
    if (SUCCEEDED(r)) {
        // Sans cette autorisation, l'aide ne réserve pas sur l'image la place du texte du dépôt
        IDragSourceHelper2 *aide2 = NULL;
        if (SUCCEEDED(IDragSourceHelper_QueryInterface(aide_source, &IID_IDragSourceHelper2, (void **)&aide2))) {
            IDragSourceHelper2_SetFlags(aide2, DSH_ALLOWDROPDESCRIPTIONTEXT);
            IDragSourceHelper2_Release(aide2);
        }
        SHDRAGIMAGE donnee = { { image.largeur, image.hauteur }, { image.x, image.y }, bitmap, CLR_NONE };
        r = IDragSourceHelper_InitializeFromBitmap(aide_source, &donnee, objet_rangee);
        IDragSourceHelper_Release(aide_source);
        if (SUCCEEDED(r))
            marquer_image_cadre(objet_rangee, image.options);
    }
    // L'aide garde l'image si elle l'accepte
    if (FAILED(r) && bitmap)
        DeleteObject(bitmap);
    if (FAILED(r)) {
        if (objet_rangee)
            IDataObject_Release(objet_rangee);
        objet_rangee = NULL;
        printf("Image rangée d'un glisser de l'autre poste refusée par l'aide de Windows (0x%08lx)\n",
               (unsigned long)r);
        return;
    }
    appliquer_description();
    POINT p;
    GetCursorPos(&p);
    poser_support(p);
    SetTimer(fenetre_rangee, MINUTEUR_RANGEE, PERIODE_RANGEE_MS, NULL);
    SYSTEMTIME t;
    GetLocalTime(&t);
    printf("[%02u:%02u:%02u.%03u] Image rangée d'un glisser de l'autre poste montrée ici (%ux%u%s)\n", t.wHour,
           t.wMinute, t.wSecond, t.wMilliseconds, image.largeur, image.hauteur,
           image.options & IMAGE_GLISSER_CADRE ? ", avec le cadre du système" : "");
}

static void suivre_rangee(void)
{
    POINT p;
    if (!objet_rangee || !GetCursorPos(&p))
        return;
    if (MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST) != ecran_support)
        poser_support(p);
    IDropTargetHelper_DragOver(aide_rangee, &p, effet_rangee);
    // Le texte n'est écrit que sur demande de la source (texte du dépôt sur l'image du glisser miroir)
    HWND h = description_valable ? fenetre_image_aide() : NULL;
    if (h)
        SendMessageW(h, WM_USER + 2, 0, 0);
}

static LRESULT CALLBACK procedure_rangee(HWND f, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == MESSAGE_RANGEE) {
        if (wparam == 1)
            montrer_rangee();
        else if (wparam == 2) {
            appliquer_description();
        } else {
            arreter_rangee();
        }
        return 0;
    }
    if (message == WM_TIMER && wparam == MINUTEUR_RANGEE) {
        suivre_rangee();
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(f, message, wparam, lparam);
}

static DWORD WINAPI faire_vivre_rangee(LPVOID parametre)
{
    (void)parametre;
    HRESULT ole = OleInitialize(NULL);
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW classe = { .lpfnWndProc = procedure_rangee, .hInstance = instance,
                         .lpszClassName = L"PartageFenetresImageRangee" };
    RegisterClassW(&classe);
    WNDCLASSW support = { .lpfnWndProc = DefWindowProcW, .hInstance = instance,
                          .lpszClassName = CLASSE_SUPPORT_RANGEE };
    RegisterClassW(&support);
    if (SUCCEEDED(ole) && SUCCEEDED(CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER,
                                                     &IID_IDropTargetHelper, (void **)&aide_rangee)))
        fenetre_rangee = CreateWindowExW(0, classe.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, instance,
                                         NULL);
    SetEvent(fil_rangee_pret);
    if (fenetre_rangee) {
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    arreter_rangee();
    if (fenetre_rangee && IsWindow(fenetre_rangee))
        DestroyWindow(fenetre_rangee);
    fenetre_rangee = NULL;
    if (aide_rangee)
        IDropTargetHelper_Release(aide_rangee);
    aide_rangee = NULL;
    if (SUCCEEDED(ole))
        OleUninitialize();
    return 0;
}

// --- Fil

static LRESULT CALLBACK procedure(HWND f, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case MESSAGE_SURVEILLER_BOUTON:
        SetTimer(fenetre, MINUTEUR_BOUTON, PERIODE_BOUTON_MS, NULL);
        return 0;
    case MESSAGE_IMAGE_RECUE:
        if (wparam)
            montrer_image_recue();
        else if (montree) {
            cacher();
            SYSTEMTIME t;
            GetLocalTime(&t);
            printf("[%02u:%02u:%02u.%03u] Image d'un glisser de l'autre poste retirée\n", t.wHour, t.wMinute,
                   t.wSecond, t.wMilliseconds);
        }
        return 0;
    case WM_TIMER:
        if (wparam == MINUTEUR_SUIVI)
            suivre();
        else if (wparam == MINUTEUR_PLACE)
            placer_sous_curseur();
        else if (wparam == MINUTEUR_DETOUR)
            verifier_fin_detour();
        else if (wparam == MINUTEUR_VISUEL)
            suivre_visuel();
        else if (wparam == MINUTEUR_BOUTON && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            KillTimer(fenetre, MINUTEUR_BOUTON);
            annoncer_bouton_relache_aux_cibles();
        }
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(f, message, wparam, lparam);
}

static DWORD WINAPI faire_vivre(LPVOID parametre)
{
    (void)parametre;
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW classe = { .lpfnWndProc = procedure, .hInstance = instance, .lpszClassName = CLASSE_IMAGE };
    RegisterClassW(&classe);
    fenetre = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              CLASSE_IMAGE, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, instance, NULL);
    // Hors contexte : les événements arrivent dans la boucle de ce fil
    if (fenetre)
        crochet = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE, NULL, evenement_fenetre, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (fenetre)
        SetTimer(fenetre, MINUTEUR_VISUEL, PERIODE_VISUEL_MS, NULL);
    SetEvent(fil_pret);
    if (fenetre) {
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (crochet)
        UnhookWinEvent(crochet);
    crochet = NULL;
    if (capture)
        fermer_capture_fenetre(capture);
    capture = NULL;
    image_suivie = NULL;
    fermer_visuel();
    free(points_zone);
    points_zone = NULL;
    capacite_zone = 0;
    if (fenetre && IsWindow(fenetre))
        DestroyWindow(fenetre);
    fenetre = NULL;
    free(points);
    free(points_envoyes);
    points = points_envoyes = NULL;
    capacite_points = 0;
    envoyee = montree = 0;
    return 0;
}

int demarrer_image_glisser_montree(void)
{
    fil_pret = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil = fil_pret ? CreateThread(NULL, 0, faire_vivre, NULL, 0, &identifiant_fil) : NULL;
    if (fil)
        WaitForSingleObject(fil_pret, INFINITE);
    int pret = fil && fenetre && crochet;
    if (!pret)
        printf("Image des glissers des écrans virtuels : pas montrée chez l'autre poste\n");
    fil_rangee_pret = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil_rangee = fil_rangee_pret ? CreateThread(NULL, 0, faire_vivre_rangee, NULL, 0, NULL) : NULL;
    if (fil_rangee)
        WaitForSingleObject(fil_rangee_pret, INFINITE);
    if (!fenetre_rangee)
        printf("Image rangée des glissers de l'autre poste : pas montrée ici, faute de l'aide de Windows\n");
    return pret;
}

void arreter_image_glisser_montree(void)
{
    if (fil) {
        if (fenetre)
            PostMessageW(fenetre, WM_CLOSE, 0, 0);
        WaitForSingleObject(fil, 5000);
        CloseHandle(fil);
        fil = NULL;
    }
    if (fil_pret)
        CloseHandle(fil_pret);
    fil_pret = NULL;
    if (fil_rangee) {
        if (fenetre_rangee)
            PostMessageW(fenetre_rangee, WM_CLOSE, 0, 0);
        WaitForSingleObject(fil_rangee, 5000);
        CloseHandle(fil_rangee);
        fil_rangee = NULL;
    }
    if (fil_rangee_pret)
        CloseHandle(fil_rangee_pret);
    fil_rangee_pret = NULL;
    AcquireSRWLockExclusive(&verrou_recue);
    free(points_recus);
    points_recus = NULL;
    ReleaseSRWLockExclusive(&verrou_recue);
    AcquireSRWLockExclusive(&verrou_rangee);
    free(points_rangee);
    points_rangee = NULL;
    ReleaseSRWLockExclusive(&verrou_rangee);
    oublier_lectures_detour();
    InterlockedExchange(&etat_detour, DETOUR_AUCUN);
}
