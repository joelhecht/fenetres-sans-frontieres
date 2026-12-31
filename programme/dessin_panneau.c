// Dessin du panneau (dessin_panneau.h)
#include <stdint.h>

#include "dessin_panneau.h"

#include <dwmapi.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// --- Couleurs

static const Couleurs CLAIRES = {
    .fond = RGB(243, 243, 243), .carte = RGB(251, 251, 251), .survol = RGB(231, 231, 231), .trait = RGB(227, 227, 227),
    .texte = RGB(27, 27, 27), .discret = RGB(93, 93, 93), .accent = RGB(0, 95, 184), .bouton = RGB(255, 255, 255),
    .bouton_survol = RGB(246, 246, 246), .bord_bouton = RGB(205, 205, 205), .bon = RGB(15, 123, 15),
    .attention = RGB(138, 83, 0), .defaut = RGB(196, 43, 28), .sur_accent = RGB(255, 255, 255),
    .scene = RGB(233, 237, 241), .ecran = RGB(207, 214, 221),
};
static const Couleurs SOMBRES = {
    .sombre = 1, .fond = RGB(32, 32, 32), .carte = RGB(43, 43, 43), .survol = RGB(48, 48, 48), .trait = RGB(58, 58, 58),
    .texte = RGB(255, 255, 255), .discret = RGB(197, 197, 197), .accent = RGB(96, 205, 255), .bouton = RGB(55, 55, 55),
    .bouton_survol = RGB(64, 64, 64), .bord_bouton = RGB(78, 78, 78), .bon = RGB(108, 203, 95),
    .attention = RGB(252, 225, 0), .defaut = RGB(255, 153, 164), .sur_accent = RGB(0, 43, 64),
    .scene = RGB(25, 28, 31), .ecran = RGB(70, 76, 82),
};

static int windows_est_sombre(void)
{
    DWORD clair = 1, taille = sizeof clair;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                 RRF_RT_REG_DWORD, NULL, &clair, &taille);
    return !clair;
}

void lire_couleurs(ThemePanneau theme, Couleurs *c)
{
    HIGHCONTRASTW contraste = { .cbSize = sizeof contraste };
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contraste, &contraste, 0) &&
        (contraste.dwFlags & HCF_HIGHCONTRASTON)) {
        const COLORREF fond = GetSysColor(COLOR_WINDOW), texte = GetSysColor(COLOR_WINDOWTEXT);
        *c = (Couleurs){ .contraste = 1, .fond = fond, .carte = fond, .survol = fond, .trait = texte, .texte = texte,
                         .discret = texte, .accent = GetSysColor(COLOR_HIGHLIGHT), .bouton = fond, .bouton_survol = fond,
                         .bord_bouton = texte, .bon = texte, .attention = texte, .defaut = texte,
                         .sur_accent = GetSysColor(COLOR_HIGHLIGHTTEXT), .scene = fond, .ecran = fond };
        return;
    }
    *c = theme == THEME_SOMBRE || (theme == THEME_DE_WINDOWS && windows_est_sombre()) ? SOMBRES : CLAIRES;
}

// --- Polices

static int CALLBACK noter_police(const LOGFONTW *police, const TEXTMETRICW *mesures, DWORD genre, LPARAM trouvee)
{
    (void)police, (void)mesures, (void)genre;
    *(int *)trouvee = 1;
    return 0;
}

static int police_presente(const WCHAR *nom)
{
    LOGFONTW cherchee = { .lfCharSet = DEFAULT_CHARSET };
    int trouvee = 0;
    HDC ecran = GetDC(NULL);
    wcscpy_s(cherchee.lfFaceName, LF_FACESIZE, nom);
    EnumFontFamiliesExW(ecran, &cherchee, noter_police, (LPARAM)&trouvee, 0);
    ReleaseDC(NULL, ecran);
    return trouvee;
}

void creer_polices(Polices *p, UINT ppp)
{
    // Windows 10 n'a ni Segoe UI Variable, ni Segoe Fluent Icons
    const WCHAR *texte = police_presente(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    const WCHAR *titre = police_presente(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : L"Segoe UI";
    const WCHAR *symboles = police_presente(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    const struct {
        const WCHAR *nom;
        int taille, graisse;
    } VOULUES[NB_POLICES] = {
        [POLICE_TEXTE] = { texte, 14, FW_NORMAL },     [POLICE_PETITE] = { texte, 12, FW_NORMAL },
        [POLICE_FORTE] = { texte, 14, FW_SEMIBOLD },   [POLICE_RESUME] = { texte, 18, FW_SEMIBOLD },
        [POLICE_TITRE] = { titre, 28, FW_SEMIBOLD },   [POLICE_SYMBOLES] = { symboles, 16, FW_NORMAL },
    };
    detruire_polices(p);
    p->ppp = ppp;
    for (int i = 0; i < NB_POLICES; i++)
        p->polices[i] = CreateFontW(-a_l_echelle(p, VOULUES[i].taille), 0, 0, 0, VOULUES[i].graisse, 0, 0, 0,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH, VOULUES[i].nom);
}

void detruire_polices(Polices *p)
{
    for (int i = 0; i < NB_POLICES; i++)
        if (p->polices[i])
            DeleteObject(p->polices[i]);
    memset(p, 0, sizeof *p);
}

int a_l_echelle(const Polices *p, int mesure)
{
    return MulDiv(mesure, (int)p->ppp, 96);
}

// --- Dessin

// COLORREF range le rouge en premier, une image de Windows le bleu
static uint32_t point_de(COLORREF c)
{
    return (uint32_t)GetRValue(c) << 16 | (uint32_t)GetGValue(c) << 8 | GetBValue(c);
}

static uint32_t melanger(uint32_t dessous, uint32_t dessus, float part)
{
    uint32_t resultat = 0;
    for (int decalage = 0; decalage < 24; decalage += 8) {
        float a = (float)(dessous >> decalage & 0xFF), b = (float)(dessus >> decalage & 0xFF);
        resultat |= (uint32_t)(a + (b - a) * part + 0.5f) << decalage;
    }
    return resultat;
}

int commencer_dessin(Dessin *d, HDC cible, const RECT *ou, COLORREF fond)
{
    memset(d, 0, sizeof *d);
    d->cible = cible;
    d->ou = *ou;
    d->largeur = ou->right - ou->left;
    d->hauteur = ou->bottom - ou->top;
    if (d->largeur <= 0 || d->hauteur <= 0)
        return 0;
    // Hauteur négative : première ligne en haut
    BITMAPINFO forme = { .bmiHeader = { .biSize = sizeof forme.bmiHeader, .biWidth = d->largeur, .biHeight = -d->hauteur,
                                        .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB } };
    d->dc = CreateCompatibleDC(cible);
    d->image = d->dc ? CreateDIBSection(d->dc, &forme, DIB_RGB_COLORS, (void **)&d->points, NULL, 0) : NULL;
    if (!d->image) {
        if (d->dc)
            DeleteDC(d->dc);
        return 0;
    }
    d->ancienne = SelectObject(d->dc, d->image);
    SetBkMode(d->dc, TRANSPARENT);
    const uint32_t point = point_de(fond);
    for (size_t i = 0; i < (size_t)d->largeur * (size_t)d->hauteur; i++)
        d->points[i] = point;
    return 1;
}

void finir_dessin(Dessin *d)
{
    BitBlt(d->cible, d->ou.left, d->ou.top, d->largeur, d->hauteur, d->dc, 0, 0, SRCCOPY);
    SelectObject(d->dc, d->ancienne);
    DeleteObject(d->image);
    DeleteDC(d->dc);
}

// Part du point (x, y) couverte par le rectangle arrondi, rentré de retrait sur chaque côté
static float couverture(const RECT *r, float rayon, float retrait, int x, int y)
{
    const float demi_l = (float)(r->right - r->left) / 2 - retrait, demi_h = (float)(r->bottom - r->top) / 2 - retrait;
    const float dx = fabsf((float)x + 0.5f - (float)(r->left + r->right) / 2) - demi_l + rayon;
    const float dy = fabsf((float)y + 0.5f - (float)(r->top + r->bottom) / 2) - demi_h + rayon;
    const float dehors = sqrtf(fmaxf(dx, 0) * fmaxf(dx, 0) + fmaxf(dy, 0) * fmaxf(dy, 0));
    const float distance = dehors + fminf(fmaxf(dx, dy), 0) - rayon;
    return fminf(fmaxf(0.5f - distance, 0), 1);
}

void dessiner_arrondi(Dessin *d, RECT r, int rayon, COLORREF fond, COLORREF bord)
{
    const uint32_t dedans = point_de(fond), trait = point_de(bord);
    // Le texte déjà posé par GDI doit être dans l'image avant que ses points soient lus
    GdiFlush();
    for (int y = max(r.top, 0); y < min(r.bottom, d->hauteur); y++)
        for (int x = max(r.left, 0); x < min(r.right, d->largeur); x++) {
            uint32_t *point = &d->points[y * d->largeur + x];
            *point = melanger(*point, trait, couverture(&r, (float)rayon, 0, x, y));
            if (dedans != trait)
                *point = melanger(*point, dedans, couverture(&r, (float)max(rayon - 1, 0), 1, x, y));
        }
}

void (*signaler_texte_coupe)(const WCHAR *texte);

static void controler_place(HDC dc, const WCHAR *texte, const RECT *r, UINT drapeaux)
{
    RECT place = { 0, 0, r->right - r->left, 0 };
    DrawTextW(dc, texte, -1, &place, (drapeaux & (DT_SINGLELINE | DT_WORDBREAK)) | DT_CALCRECT | DT_NOPREFIX);
    // Une ligne seule peut dépasser un peu en hauteur : ce n'est que le vide au-dessus et au-dessous des lettres
    if (place.right > r->right - r->left || (!(drapeaux & DT_SINGLELINE) && place.bottom > r->bottom - r->top))
        signaler_texte_coupe(texte);
}

void dessiner_texte(Dessin *d, HFONT police, COLORREF couleur, const WCHAR *texte, RECT r, UINT drapeaux)
{
    HGDIOBJ avant = SelectObject(d->dc, police);
    SetTextColor(d->dc, couleur);
    if (signaler_texte_coupe)
        controler_place(d->dc, texte, &r, drapeaux);
    DrawTextW(d->dc, texte, -1, &r, drapeaux | DT_NOPREFIX);
    SelectObject(d->dc, avant);
}

SIZE mesurer_texte(HWND fenetre, HFONT police, const WCHAR *texte, int largeur)
{
    HDC dc = GetDC(fenetre);
    HGDIOBJ avant = SelectObject(dc, police);
    RECT r = { 0, 0, largeur, 0 };
    DrawTextW(dc, texte, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, avant);
    ReleaseDC(fenetre, dc);
    return (SIZE){ r.right, r.bottom };
}

int placer_boutons_du_bas(HWND fenetre, const Polices *polices, const int *boutons, int nombre, RECT place)
{
    enum { HAUTEUR = 32, ECART = 8, MAX_BOUTONS = 4 };
    const int hauteur = a_l_echelle(polices, HAUTEUR), ecart = a_l_echelle(polices, ECART);
    const int largeur = place.right - place.left;
    int largeurs[MAX_BOUTONS], total = -ecart, droite = place.right, y = place.top;
    for (int i = 0; i < nombre; i++) {
        WCHAR texte[128];
        GetDlgItemTextW(fenetre, boutons[i], texte, _countof(texte));
        const int lu = mesurer_texte(fenetre, polices->polices[POLICE_TEXTE], texte, 0x7FFF).cx;
        largeurs[i] = max(lu + a_l_echelle(polices, 26), a_l_echelle(polices, 88));
        total += largeurs[i] + ecart;
    }
    if (total <= largeur) {
        for (int i = 0; i < nombre; i++) {
            droite -= largeurs[i];
            SetWindowPos(GetDlgItem(fenetre, boutons[i]), NULL, droite, y, largeurs[i], hauteur,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            droite -= ecart;
        }
        return y + hauteur;
    }
    for (int i = nombre - 1; i >= 0; i--) {
        SetWindowPos(GetDlgItem(fenetre, boutons[i]), NULL, place.left, y, largeur, hauteur,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        y += hauteur + ecart;
    }
    return y - ecart;
}

void dessiner_bouton_texte(Dessin *d, const Couleurs *c, const Polices *polices, RECT r, const WCHAR *texte,
                           AspectBouton aspect)
{
    const int principal = aspect == BOUTON_PRINCIPAL;
    const COLORREF fond = principal                    ? c->accent
                          : aspect == BOUTON_EFFACE    ? c->carte
                          : aspect == BOUTON_SURVOLE   ? c->bouton_survol
                                                       : c->bouton;
    dessiner_arrondi(d, r, a_l_echelle(polices, 4), fond, principal ? c->accent : c->bord_bouton);
    dessiner_texte(d, polices->polices[POLICE_TEXTE],
                   principal ? c->sur_accent : aspect == BOUTON_EFFACE ? c->discret : c->texte, texte, r,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void dessiner_cadre_clavier(Dessin *d, const Couleurs *c, const Polices *polices, RECT r)
{
    HBRUSH trait = CreateSolidBrush(c->texte);
    for (int i = 0; i < max(a_l_echelle(polices, 2), 1); i++) {
        FrameRect(d->dc, &r, trait);
        InflateRect(&r, -1, -1);
    }
    DeleteObject(trait);
}

void dessiner_cadre_champ(Dessin *d, const Couleurs *c, const Polices *polices, RECT r, int clavier, int refuse)
{
    dessiner_arrondi(d, r, a_l_echelle(polices, 4), c->carte, refuse ? c->defaut : clavier ? c->accent : c->bord_bouton);
}

void habiller_barre_de_titre(HWND fenetre, const Couleurs *c)
{
    const BOOL sombre = c->sombre;
    const COLORREF barre = c->contraste ? 0xFFFFFFFF : c->fond;  // 0xFFFFFFFF : couleur de Windows
    DwmSetWindowAttribute(fenetre, DWMWA_USE_IMMERSIVE_DARK_MODE, &sombre, sizeof sombre);
    // Refusé par Windows 10, qui garde sa barre de titre
    DwmSetWindowAttribute(fenetre, DWMWA_CAPTION_COLOR, &barre, sizeof barre);
}

void lire_zone_d_ouverture(HWND parent, RECT *zone)
{
    if (parent && !IsIconic(parent) && GetWindowRect(parent, zone))
        return;
    POINT souris = { 0, 0 };
    GetCursorPos(&souris);
    MONITORINFO ecran = { .cbSize = sizeof ecran };
    GetMonitorInfoW(MonitorFromPoint(souris, MONITOR_DEFAULTTOPRIMARY), &ecran);
    *zone = ecran.rcWork;
}
