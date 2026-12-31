// Fenêtre sous un point et partie visible des miroirs : voir zones_miroirs.h
#include "zones_miroirs.h"

#include "fenetres_windows.h"

#include <dwmapi.h>
#include <stdlib.h>
#include <string.h>

// Renvoie 1 si un clic peut atteindre cette fenêtre de premier niveau. Une fenêtre désactivée (propriétaire d'une
// boîte modale) compte : le clic y tombe, et Windows le refuse en faisant clignoter la boîte.
static int fenetre_atteignable(HWND fenetre)
{
    if (!IsWindowVisible(fenetre) || IsIconic(fenetre))
        return 0;
    // Masquée par le système : autre bureau virtuel, application suspendue
    DWORD masquee = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fenetre, DWMWA_CLOAKED, &masquee, sizeof masquee)) && masquee)
        return 0;
    // Traversée par les clics
    LONG_PTR etendu = GetWindowLongPtrW(fenetre, GWL_EXSTYLE);
    if ((etendu & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT))
        return 0;
    WCHAR classe[64];
    if (GetClassNameW(fenetre, classe, ARRAYSIZE(classe)) && wcscmp(classe, CLASSE_CIBLE_DEPOT) == 0)
        return 0;
    return 1;
}

// Contour de la fenêtre sur le bureau, bordures de redimensionnement invisibles comprises (elles reçoivent les
// clics), découpé par sa région si elle en a une. NULL si elle n'a pas de surface.
static HRGN region_de_fenetre(HWND fenetre)
{
    RECT r;
    if (!GetWindowRect(fenetre, &r) || IsRectEmpty(&r))
        return NULL;
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region)
        return NULL;
    int type = GetWindowRgn(fenetre, region);
    if (type == ERROR)
        SetRectRgn(region, r.left, r.top, r.right, r.bottom);
    else
        OffsetRgn(region, r.left, r.top);
    return region;
}

typedef struct {
    POINT point;
    HWND trouvee;
} RechercheSousPoint;

// Bords lus dans la propriété PROPRIETE_BORDS_MIROIR
void prolonger_bords_miroir(HWND fenetre, RECT *contour)
{
    uintptr_t bords = (uintptr_t)GetPropW(fenetre, PROPRIETE_BORDS_MIROIR);
    if (!bords)
        return;
    WCHAR classe[64];
    if (!GetClassNameW(fenetre, classe, ARRAYSIZE(classe)) || wcscmp(classe, CLASSE_MIROIR) != 0)
        return;
    contour->left -= (LONG)(bords & 0xFF);
    contour->top -= (LONG)((bords >> 8) & 0xFF);
    contour->right += (LONG)((bords >> 16) & 0xFF);
    contour->bottom += (LONG)((bords >> 24) & 0xFF);
}

static BOOL CALLBACK chercher_sous_le_point(HWND fenetre, LPARAM parametre)
{
    RechercheSousPoint *r = (RechercheSousPoint *)parametre;
    RECT contour, prolonge;
    if (!GetWindowRect(fenetre, &contour))
        return TRUE;
    prolonge = contour;
    prolonger_bords_miroir(fenetre, &prolonge);
    if (!PtInRect(&prolonge, r->point) || !fenetre_atteignable(fenetre))
        return TRUE;
    // Dans les bords prolongés d'un miroir
    if (!PtInRect(&contour, r->point)) {
        r->trouvee = fenetre;
        return FALSE;
    }
    HRGN region = region_de_fenetre(fenetre);
    int dedans = region && PtInRegion(region, r->point.x, r->point.y);
    if (region)
        DeleteObject(region);
    if (!dedans)
        return TRUE;
    r->trouvee = fenetre;
    return FALSE;
}

HWND fenetre_sous_le_point(POINT point)
{
    // Les fenêtres de premier niveau viennent de la plus haute à la plus basse dans l'ordre d'empilement
    RechercheSousPoint r = { point, NULL };
    EnumWindows(chercher_sous_le_point, (LPARAM)&r);
    return r.trouvee;
}

typedef struct {
    HRGN couverte;  // fenêtres déjà vues, donc devant les suivantes
    HRGN visible;   // partie visible des miroirs
    HRGN travail;
    int echec;
} CalculZones;

static BOOL CALLBACK ajouter_fenetre(HWND fenetre, LPARAM parametre)
{
    CalculZones *c = (CalculZones *)parametre;
    if (!fenetre_atteignable(fenetre))
        return TRUE;
    HRGN region = region_de_fenetre(fenetre);
    if (!region)
        return TRUE;
    if (est_un_miroir(fenetre)) {
        // Bords prolongés compris : l'autre poste y laisse passer les clics jusqu'à la vraie fenêtre
        RECT contour, prolonge;
        if (GetWindowRect(fenetre, &contour)) {
            prolonge = contour;
            prolonger_bords_miroir(fenetre, &prolonge);
            HRGN bande = EqualRect(&contour, &prolonge) ? NULL : CreateRectRgnIndirect(&prolonge);
            if (bande && CombineRgn(region, region, bande, RGN_OR) == ERROR)
                c->echec = 1;
            if (bande)
                DeleteObject(bande);
        }
        if (CombineRgn(c->travail, region, c->couverte, RGN_DIFF) == ERROR ||
            CombineRgn(c->visible, c->visible, c->travail, RGN_OR) == ERROR)
            c->echec = 1;
    }
    if (CombineRgn(c->couverte, c->couverte, region, RGN_OR) == ERROR)
        c->echec = 1;
    DeleteObject(region);
    return !c->echec;
}

int calculer_zones_miroirs(Zone *zones, int max)
{
    CalculZones c = { CreateRectRgn(0, 0, 0, 0), CreateRectRgn(0, 0, 0, 0), CreateRectRgn(0, 0, 0, 0), 0 };
    int nb = -1;
    if (c.couverte && c.visible && c.travail) {
        EnumWindows(ajouter_fenetre, (LPARAM)&c);
        DWORD taille = c.echec ? 0 : GetRegionData(c.visible, 0, NULL);
        RGNDATA *donnees = taille ? malloc(taille) : NULL;
        if (donnees && GetRegionData(c.visible, taille, donnees) == taille) {
            if (donnees->rdh.nCount <= (DWORD)max) {
                const RECT *r = (const RECT *)donnees->Buffer;
                nb = (int)donnees->rdh.nCount;
                for (int i = 0; i < nb; i++)
                    zones[i] = (Zone){ r[i].left, r[i].top, r[i].right, r[i].bottom };
            }
        }
        free(donnees);
    }
    if (c.couverte)
        DeleteObject(c.couverte);
    if (c.visible)
        DeleteObject(c.visible);
    if (c.travail)
        DeleteObject(c.travail);
    return nb;
}

// --- Zones reçues de l'autre poste

static SRWLOCK verrou_recues = SRWLOCK_INIT;
static Zone zones_recues[MAX_ZONES_MIROIRS];
static uint32_t nb_recues = 0, generation_recues = 0;

void ranger_zones_recues(const Zone *zones, uint32_t nb, int32_t decalage_x, int32_t decalage_y)
{
    if (nb > MAX_ZONES_MIROIRS)
        nb = 0;
    AcquireSRWLockExclusive(&verrou_recues);
    for (uint32_t i = 0; i < nb; i++)
        zones_recues[i] = (Zone){ zones[i].gauche + decalage_x, zones[i].haut + decalage_y,
                                  zones[i].droite + decalage_x, zones[i].bas + decalage_y };
    nb_recues = nb;
    generation_recues++;
    ReleaseSRWLockExclusive(&verrou_recues);
}

uint32_t copier_zones_recues(Zone *zones, uint32_t max, uint32_t *generation)
{
    AcquireSRWLockShared(&verrou_recues);
    uint32_t nb = nb_recues < max ? nb_recues : max;
    memcpy(zones, zones_recues, sizeof zones[0] * nb);
    *generation = generation_recues;
    ReleaseSRWLockShared(&verrou_recues);
    return nb;
}

int point_dans_zones_recues(POINT point)
{
    int dedans = 0;
    AcquireSRWLockShared(&verrou_recues);
    for (uint32_t i = 0; i < nb_recues && !dedans; i++)
        dedans = point.x >= zones_recues[i].gauche && point.x < zones_recues[i].droite &&
                 point.y >= zones_recues[i].haut && point.y < zones_recues[i].bas;
    ReleaseSRWLockShared(&verrou_recues);
    return dedans;
}

uint32_t nombre_zones_recues(void)
{
    AcquireSRWLockShared(&verrou_recues);
    uint32_t nb = nb_recues;
    ReleaseSRWLockShared(&verrou_recues);
    return nb;
}
