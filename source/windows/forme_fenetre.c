// Forme d'une fenêtre (coins et liseré) déduite de ses attributs, selon la règle relevée sur Windows 11 par la sonde
// sonde_forme_fenetres, qui compare cette règle à l'image capturée des fenêtres.
#include "fenetres_windows.h"

#include <dwmapi.h>

uint8_t deduire_forme(uint32_t preference_coins, uint32_t style, uint32_t style_etendu, int agrandie_ou_ancree,
                      int menu, int decoupee)
{
    // Une fenêtre découpée par une région a la forme de cette région : Windows ne l'arrondit pas et ne lui dessine
    // aucun liseré. Pour une région autre qu'un rectangle, les coins carrés ne sont qu'une approximation.
    if (agrandie_ou_ancree || decoupee)
        return FORME_COINS_CARRES | FORME_SANS_LISERE;
    // Un cadre : bord redimensionnable ou barre de titre complète. Une bordure fine ou un cadre de dialogue seul
    // n'en font pas un.
    int cadre = (style & WS_THICKFRAME) || (style & WS_CAPTION) == WS_CAPTION;
    uint8_t coins;
    switch (preference_coins) {
    case DWMWCP_DONOTROUND: coins = FORME_COINS_CARRES; break;
    case DWMWCP_ROUND: coins = FORME_COINS_ARRONDIS; break;
    case DWMWCP_ROUNDSMALL: coins = FORME_COINS_PETITS; break;
    default:
        coins = !cadre                             ? FORME_COINS_CARRES
                : (style_etendu & WS_EX_TOOLWINDOW) ? FORME_COINS_PETITS
                                                    : FORME_COINS_ARRONDIS;
        break;
    }
    // Le liseré accompagne le cadre ou l'arrondi. Windows ne le dessine pas autour des menus, qui ont pourtant les
    // mêmes attributs qu'une fenêtre qui en reçoit un.
    int liseret = (cadre || coins != FORME_COINS_CARRES) && !menu;
    return coins | (liseret ? 0 : FORME_SANS_LISERE);
}

// Fenêtre ancrée sur un bord ou dans un coin de l'écran (Windows + flèches, ou glissée contre un bord)
static int ancree(HWND fenetre)
{
    typedef BOOL(WINAPI * FonctionArrangee)(HWND);
    static FonctionArrangee arrangee = NULL;
    static int cherchee = 0;
    if (!cherchee) {
        arrangee = (FonctionArrangee)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged");
        cherchee = 1;
    }
    return arrangee && arrangee(fenetre);
}

uint8_t forme_fenetre(HWND fenetre)
{
    DWORD preference = DWMWCP_DEFAULT;
    if (FAILED(DwmGetWindowAttribute(fenetre, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof preference)))
        preference = DWMWCP_DEFAULT;
    WCHAR classe[16];
    int menu = GetClassNameW(fenetre, classe, ARRAYSIZE(classe)) && wcscmp(classe, L"#32768") == 0;
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    int type_region = region ? GetWindowRgn(fenetre, region) : ERROR;
    if (region)
        DeleteObject(region);
    int decoupee = type_region == SIMPLEREGION || type_region == COMPLEXREGION;
    return deduire_forme(preference, (uint32_t)GetWindowLongPtrW(fenetre, GWL_STYLE),
                         (uint32_t)GetWindowLongPtrW(fenetre, GWL_EXSTYLE), IsZoomed(fenetre) || ancree(fenetre), menu,
                         decoupee);
}
