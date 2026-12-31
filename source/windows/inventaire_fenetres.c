#include "fenetres_windows.h"

#include <dwmapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// Fenêtres qui ne doivent jamais être copiées : barres des tâches, bureau, voile noir posé par l'explorateur sur
// chaque écran au verrouillage de la session, et fenêtres du processus des cibles de dépôt (cibles devant les miroirs,
// fenêtre de départ d'un glisser mené pour le partage) : reflétées chez l'autre, elles y recevraient une cible à leur
// tour, sous le curseur du glisser
static const WCHAR *const CLASSES_IGNOREES[] = {
    L"Shell_TrayWnd",
    L"Shell_SecondaryTrayWnd",
    L"Progman",
    L"WorkerW",
    L"LockScreenInputOcclusionFrame",
    CLASSE_CIBLE_DEPOT,
    CLASSE_DEPART_CIBLES,
};

typedef struct {
    const Zone *zones;
    int nb_zones;
    EtatFenetres *etat;
    DWORD processus_courant;
    HWND active;  // au premier plan, au début du relevé
} Recherche;

static int classe_ignoree(HWND fenetre)
{
    WCHAR classe[64];
    if (!GetClassNameW(fenetre, classe, (int)_countof(classe)))
        return 0;
    for (size_t i = 0; i < _countof(CLASSES_IGNOREES); i++)
        if (wcscmp(classe, CLASSES_IGNOREES[i]) == 0)
            return 1;
    return 0;
}

// Windows range les fenêtres réduites en (-32000, -32000), mais cette position est mise à l'échelle :
// (-16000, -16000) pour une fenêtre à 100 % quand l'écran principal est à 200 %, (-6400, -6400) à 500 %, le maximum.
// Le contour visible commence quelques pixels plus loin.
#define POSITION_FENETRES_REDUITES (-6000)

// Une fenêtre d'un très grand bureau peut être aussi loin, mais sur un écran
static int a_la_place_des_reduites(const RECT *r)
{
    return r->left <= POSITION_FENETRES_REDUITES && r->top <= POSITION_FENETRES_REDUITES &&
           !MonitorFromRect(r, MONITOR_DEFAULTTONULL);
}

// Position qu'aura la fenêtre réduite une fois rétablie, en coordonnées de l'écran. Windows la donne dans le repère de
// la zone de travail de l'écran : elles ne diffèrent que si une barre des tâches est en haut ou à gauche.
static int position_retablie(HWND fenetre, RECT *r)
{
    WINDOWPLACEMENT place = { .length = sizeof place };
    if (!GetWindowPlacement(fenetre, &place))
        return 0;
    *r = place.rcNormalPosition;
    if (!(GetWindowLongPtrW(fenetre, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        MONITORINFO ecran = { .cbSize = sizeof ecran };
        if (GetMonitorInfoW(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST), &ecran))
            OffsetRect(r, ecran.rcWork.left - ecran.rcMonitor.left, ecran.rcWork.top - ecran.rcMonitor.top);
    }
    return 1;
}

// Voile posé sur les écrans par un outil de capture (outil de capture de Windows, ShareX, PowerToys…) : fenêtre
// d'outil au premier plan qui couvre un écran entier, une par écran ou une sur tout le bureau. Montré sur l'autre
// poste, il noircirait ses écrans pendant toute la capture.
static int voile_d_ecran(LONG_PTR style_etendu, const RECT *r)
{
    if (!(style_etendu & WS_EX_TOPMOST) || !(style_etendu & WS_EX_TOOLWINDOW))
        return 0;
    MONITORINFO ecran = { .cbSize = sizeof ecran };
    if (!GetMonitorInfoW(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST), &ecran))
        return 0;
    return r->left <= ecran.rcMonitor.left && r->top <= ecran.rcMonitor.top && r->right >= ecran.rcMonitor.right &&
           r->bottom >= ecran.rcMonitor.bottom;
}

// Place de chaque fenêtre retenue au relevé précédent. Un seul relevé à la fois : le fil d'envoi et le retour des
// fenêtres sur l'écran principal peuvent en demander un ensemble.
typedef struct {
    HWND fenetre;
    Zone zone;
} PlaceRetenue;
static PlaceRetenue places_avant[MAX_FENETRES], places_maintenant[MAX_FENETRES];
static int nb_places_avant = 0, nb_places_maintenant = 0;
static SRWLOCK verrou_releve = SRWLOCK_INIT;

static const Zone *place_avant(HWND fenetre)
{
    for (int i = 0; i < nb_places_avant; i++)
        if (places_avant[i].fenetre == fenetre)
            return &places_avant[i].zone;
    return NULL;
}

static int touche_une_zone(Zone zone, const Recherche *recherche)
{
    for (int i = 0; i < recherche->nb_zones; i++)
        if (!zone_vide(intersection_zones(zone, recherche->zones[i])))
            return 1;
    return 0;
}

static BOOL CALLBACK examiner_fenetre(HWND fenetre, LPARAM parametre)
{
    Recherche *recherche = (Recherche *)parametre;
    if (!IsWindowVisible(fenetre))
        return TRUE;
    int reduite = IsIconic(fenetre);
    DWORD processus = 0;
    GetWindowThreadProcessId(fenetre, &processus);
    if (processus == recherche->processus_courant)
        return TRUE;
    // Fenêtre masquée par Windows : autre bureau virtuel, application suspendue…
    DWORD masquee = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fenetre, DWMWA_CLOAKED, &masquee, sizeof masquee)) && masquee)
        return TRUE;
    if (classe_ignoree(fenetre))
        return TRUE;
    // Surcouche qui laisse passer les clics (FancyZones…) : sur l'autre poste, son miroir bloquerait les fenêtres.
    // Ses pixels restent visibles dans les miroirs des fenêtres qu'elle recouvre.
    LONG_PTR style_etendu = GetWindowLongPtrW(fenetre, GWL_EXSTYLE);
    if ((style_etendu & WS_EX_LAYERED) && (style_etendu & WS_EX_TRANSPARENT))
        return TRUE;

    // Contour visible, sans l'ombre et les bords invisibles de redimensionnement ajoutés par Windows 11. Une fenêtre
    // réduite est retenue si elle doit revenir dans une des zones une fois rétablie.
    RECT r;
    if (reduite ? !position_retablie(fenetre, &r)
                : FAILED(DwmGetWindowAttribute(fenetre, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) &&
                      !GetWindowRect(fenetre, &r))
        return TRUE;
    Zone zone = { r.left, r.top, r.right, r.bottom };
    // En cours de rétablissement, Windows a levé l'état réduit alors que la fenêtre est encore à la place des fenêtres
    // réduites, et sa position rétablie peut l'être aussi (lue juste après un état encore réduit) : écartée, elle
    // perdrait un instant son miroir et le bouton de celui-ci. Elle garde sa place du relevé précédent et compte comme
    // réduite, jusqu'à ce qu'elle ait rejoint sa place.
    if (a_la_place_des_reduites(&r)) {
        const Zone *avant = place_avant(fenetre);
        if (!avant)
            return TRUE;
        zone = *avant;
        reduite = 1;
    }
    if (!touche_une_zone(zone, recherche))
        return TRUE;
    if (!reduite && voile_d_ecran(style_etendu, &r))
        return TRUE;
    if (nb_places_maintenant < MAX_FENETRES)
        places_maintenant[nb_places_maintenant++] = (PlaceRetenue){ fenetre, zone };

    EtatFenetres *etat = recherche->etat;
    if (etat->nb_fenetres == MAX_FENETRES)
        return FALSE;
    etat->fenetres[etat->nb_fenetres].identifiant = (uint64_t)(uintptr_t)fenetre;
    etat->fenetres[etat->nb_fenetres].zone = zone;
    etat->fenetres[etat->nb_fenetres].cadre = zone;
    etat->fenetres[etat->nb_fenetres].forme = forme_fenetre(fenetre);
    LONG_PTR style = GetWindowLongPtrW(fenetre, GWL_STYLE);
    etat->fenetres[etat->nb_fenetres].drapeaux = (uint8_t)((reduite ? FENETRE_REDUITE : 0) |
                                                           (fenetre == recherche->active ? FENETRE_ACTIVE : 0) |
                                                           (IsZoomed(fenetre) ? FENETRE_AGRANDIE : 0) |
                                                           (style & WS_MAXIMIZEBOX ? 0 : FENETRE_NON_AGRANDISSABLE) |
                                                           (style & WS_MINIMIZEBOX ? 0 : FENETRE_NON_REDUCTIBLE));
    // Bords invisibles : écart entre le contour de Windows et le cadre visible
    uint8_t *bords = etat->fenetres[etat->nb_fenetres].bords;
    memset(bords, 0, sizeof etat->fenetres[0].bords);
    RECT contour;
    if (!reduite && GetWindowRect(fenetre, &contour)) {
        long ecarts[4] = { r.left - contour.left, r.top - contour.top, contour.right - r.right,
                           contour.bottom - r.bottom };
        for (int i = 0; i < 4; i++)
            bords[i] = (uint8_t)(ecarts[i] < 0 ? 0 : ecarts[i] > 255 ? 255 : ecarts[i]);
    }
    etat->nb_fenetres++;
    return TRUE;
}

int inventorier_fenetres(const Zone *zones, int nb_zones, EtatFenetres *etat)
{
    etat->nb_fenetres = 0;
    HWND devant = GetForegroundWindow();
    Recherche recherche = { zones, nb_zones, etat, GetCurrentProcessId(),
                            devant ? GetAncestor(devant, GA_ROOT) : NULL };
    AcquireSRWLockExclusive(&verrou_releve);
    nb_places_maintenant = 0;
    // EnumWindows parcourt les fenêtres de premier niveau de la plus haute à la plus basse. La documentation
    // ne le garantit pas, mais c'est le comportement constant de Windows.
    EnumWindows(examiner_fenetre, (LPARAM)&recherche);
    memcpy(places_avant, places_maintenant, sizeof places_maintenant[0] * (size_t)nb_places_maintenant);
    nb_places_avant = nb_places_maintenant;
    ReleaseSRWLockExclusive(&verrou_releve);
    return (int)etat->nb_fenetres;
}

void nommer_fenetre(uint64_t identifiant, char *texte, size_t taille)
{
    HWND fenetre = (HWND)(uintptr_t)identifiant;
    WCHAR classe[64] = L"", titre[128] = L"", nom[256];
    GetClassNameW(fenetre, classe, (int)_countof(classe));
    GetWindowTextW(fenetre, titre, (int)_countof(titre));
    swprintf_s(nom, _countof(nom), L"%ls « %ls »", classe, titre);
    if (taille > 0 && !WideCharToMultiByte(CP_UTF8, 0, nom, -1, texte, (int)taille, NULL, NULL))
        texte[0] = '\0';
}
