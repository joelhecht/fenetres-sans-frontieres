// Menu dans le style du panneau (menu_dessine.h)
#include "menu_dessine.h"

#include <shellscalingapi.h>

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// Mesures à 96 points par pouce
enum { HAUTEUR_ENTREE = 34, RETRAIT = 4, GAUCHE_SYMBOLE = 12, GAUCHE_TEXTE = 42, DROITE = 24 };
#define MAX_ENTREES 64

typedef struct {
    WCHAR symbole, texte[200];
} Entree;

static struct {
    HMENU menu;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond;
    Entree entrees[MAX_ENTREES];
    int nombre;
} m;

static int e(int mesure)
{
    return a_l_echelle(&m.polices, mesure);
}

HMENU commencer_menu(ThemePanneau theme, POINT ou)
{
    if (m.menu)
        return NULL;
    UINT ppp = 96, vertical;
    GetDpiForMonitor(MonitorFromPoint(ou, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &ppp, &vertical);
    m.menu = CreatePopupMenu();
    if (!m.menu)
        return NULL;
    m.nombre = 0;
    lire_couleurs(theme, &m.couleurs);
    creer_polices(&m.polices, ppp);
    m.fond = CreateSolidBrush(m.couleurs.carte);
    if (!m.couleurs.contraste) {
        const MENUINFO aspect = { .cbSize = sizeof aspect, .fMask = MIM_BACKGROUND | MIM_STYLE, .dwStyle = MNS_NOCHECK,
                                  .hbrBack = m.fond };
        SetMenuInfo(m.menu, &aspect);
    }
    return m.menu;
}

// Le texte reste dans le menu même dessiné ici : les lecteurs d'écran l'y lisent, et Windows y cherche la lettre frappée
void ajouter_entree(HMENU menu, UINT commande, WCHAR symbole, const WCHAR *texte, UINT drapeaux)
{
    if (m.nombre == MAX_ENTREES)
        return;
    Entree *entree = &m.entrees[m.nombre];
    entree->symbole = symbole;
    wcsncpy_s(entree->texte, _countof(entree->texte), texte, _TRUNCATE);
    const MENUITEMINFOW info = { .cbSize = sizeof info, .fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_DATA | MIIM_STRING,
                                 .fType = m.couleurs.contraste ? MFT_STRING : MFT_OWNERDRAW,
                                 .fState = (drapeaux & MF_GRAYED ? MFS_GRAYED : 0) |
                                           (drapeaux & MF_CHECKED ? MFS_CHECKED : 0),
                                 .wID = commande, .dwItemData = (ULONG_PTR)entree, .dwTypeData = entree->texte };
    if (InsertMenuItemW(menu, (UINT)m.nombre, TRUE, &info))
        m.nombre++;
}

int montrer_menu_dessine(HMENU menu, UINT drapeaux, POINT ou, HWND fenetre)
{
    const int resultat = TrackPopupMenuEx(menu, drapeaux, ou.x, ou.y, fenetre, NULL);
    DestroyMenu(menu);
    DeleteObject(m.fond);
    detruire_polices(&m.polices);
    m.menu = NULL;
    return resultat;
}

static void mesurer(MEASUREITEMSTRUCT *place)
{
    const Entree *entree = (const Entree *)place->itemData;
    place->itemWidth = (UINT)(e(GAUCHE_TEXTE + DROITE) +
                              mesurer_texte(NULL, m.polices.polices[POLICE_TEXTE], entree->texte, 0x7FFF).cx);
    place->itemHeight = (UINT)e(HAUTEUR_ENTREE);
}

static void dessiner(const DRAWITEMSTRUCT *element)
{
    const Couleurs *c = &m.couleurs;
    const Entree *entree = (const Entree *)element->itemData;
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, c->carte))
        return;
    const int eteinte = (element->itemState & (ODS_GRAYED | ODS_DISABLED)) != 0;
    const COLORREF couleur = !eteinte ? c->texte : c->sombre ? RGB(125, 125, 125) : RGB(155, 155, 155);
    if ((element->itemState & ODS_SELECTED) && !eteinte)
        dessiner_arrondi(&d, (RECT){ e(RETRAIT), e(1), d.largeur - e(RETRAIT), d.hauteur - e(1) }, e(4), c->survol, c->survol);
    dessiner_texte(&d, m.polices.polices[POLICE_SYMBOLES], couleur, (WCHAR[]){ entree->symbole, 0 },
                   (RECT){ e(GAUCHE_SYMBOLE), 0, e(GAUCHE_TEXTE), d.hauteur }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    dessiner_texte(&d, m.polices.polices[POLICE_TEXTE], couleur, entree->texte,
                   (RECT){ e(GAUCHE_TEXTE), 0, d.largeur, d.hauteur }, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    finir_dessin(&d);
}

int message_du_menu(UINT message, LPARAM lparam, LRESULT *resultat)
{
    if (!m.menu || m.couleurs.contraste)
        return 0;
    *resultat = TRUE;
    if (message == WM_MEASUREITEM && ((MEASUREITEMSTRUCT *)lparam)->CtlType == ODT_MENU) {
        mesurer((MEASUREITEMSTRUCT *)lparam);
        return 1;
    }
    if (message == WM_DRAWITEM && ((const DRAWITEMSTRUCT *)lparam)->CtlType == ODT_MENU) {
        dessiner((const DRAWITEMSTRUCT *)lparam);
        return 1;
    }
    return 0;
}
