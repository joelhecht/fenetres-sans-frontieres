// Dessin de l'icône du partage (icone_dessinee.h)
#include "icone_dessinee.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static HFONT police_des_icones(int hauteur)
{
    static const WCHAR *const POLICES[] = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" };
    for (size_t i = 0; i < _countof(POLICES); i++) {
        HFONT police = CreateFontW(-hauteur, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                                   POLICES[i]);
        // Une police absente est remplacée sans erreur par une autre, sans ce symbole : le nom obtenu le dit
        HDC dc = CreateCompatibleDC(NULL);
        WCHAR obtenue[LF_FACESIZE] = L"";
        HGDIOBJ ancienne = SelectObject(dc, police);
        GetTextFaceW(dc, LF_FACESIZE, obtenue);
        SelectObject(dc, ancienne);
        DeleteDC(dc);
        if (wcscmp(obtenue, POLICES[i]) == 0)
            return police;
        DeleteObject(police);
    }
    return NULL;
}

// Rouge cerclé de blanc, pour se détacher du vert comme de l'orange
#define COULEUR_AVERTISSEMENT RGB(215, 25, 25)

static void dessiner_avertissement(HDC dc, int cote)
{
    // Dans le coin que le symbole laisse libre
    const int diametre = cote / 2, bord = max(1, cote / 16), gauche = cote - diametre;
    HBRUSH rouge = CreateSolidBrush(COULEUR_AVERTISSEMENT);
    SelectObject(dc, GetStockObject(WHITE_BRUSH));
    Ellipse(dc, gauche, 0, cote + 1, diametre + 1);
    HGDIOBJ ancien = SelectObject(dc, rouge);
    Ellipse(dc, gauche + bord, bord, cote + 1 - bord, diametre + 1 - bord);
    SelectObject(dc, ancien);
    DeleteObject(rouge);
}

// Image de 32 bits, transparente, prête à être dessinée dans *dc ; NULL en cas d'échec
static HBITMAP commencer_image(int cote, HDC *dc, uint32_t **points)
{
    const BITMAPINFO forme = { .bmiHeader = { .biSize = sizeof forme.bmiHeader, .biWidth = cote, .biHeight = -cote, .biPlanes = 1,
                                              .biBitCount = 32 } };
    *dc = CreateCompatibleDC(NULL);
    HBITMAP image = *dc ? CreateDIBSection(*dc, &forme, DIB_RGB_COLORS, (void **)points, NULL, 0) : NULL;
    if (!image) {
        DeleteDC(*dc);
        return NULL;
    }
    memset(*points, 0, (size_t)cote * cote * 4);
    SelectObject(*dc, image);
    return image;
}

// Dessinées plus grandes, puis réduites : à leur taille, Windows cale les traits sur les points de l'écran et les lisse à peine
#define FINESSE 8

// Moyenne de chaque carré de FINESSE points de côté ; couleurs déjà multipliées par l'opacité
static HBITMAP reduire_image(const uint32_t *grands, int cote)
{
    HDC dc;
    uint32_t *points;
    HBITMAP image = commencer_image(cote, &dc, &points);
    if (!image)
        return NULL;
    for (int y = 0; y < cote * FINESSE; y += FINESSE)
        for (int x = 0; x < cote * FINESSE; x += FINESSE) {
            uint32_t sommes[4] = { 0 }, point = 0;
            for (int i = 0; i < FINESSE * FINESSE; i++)
                for (int c = 0; c < 4; c++)
                    sommes[c] += grands[(y + i / FINESSE) * cote * FINESSE + x + i % FINESSE] >> 8 * c & 0xFF;
            for (int c = 0; c < 4; c++)
                point |= (sommes[c] + FINESSE * FINESSE / 2) / (FINESSE * FINESSE) << 8 * c;
            points[y / FINESSE * cote + x / FINESSE] = point;
        }
    DeleteDC(dc);
    return image;
}

HBITMAP creer_image_symbole(WCHAR symbole, COLORREF couleur, int cote_voulu)
{
    const int cote = cote_voulu * FINESSE;
    HDC dc;
    uint32_t *points;
    HFONT police = police_des_icones(cote);
    if (!police)
        return NULL;
    HBITMAP reduite = NULL, image = commencer_image(cote, &dc, &points);
    if (image) {
        SelectObject(dc, police);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT tout = { 0, 0, cote, cote };
        DrawTextW(dc, &symbole, 1, &tout, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        GdiFlush();
        // Blanc sur noir : le gris de chaque point est son opacité, dont Windows attend les couleurs déjà multipliées
        for (int i = 0; i < cote * cote; i++) {
            const uint32_t a = points[i] & 0xFF;
            points[i] = a << 24 | GetRValue(couleur) * a / 255 << 16 | GetGValue(couleur) * a / 255 << 8 |
                        GetBValue(couleur) * a / 255;
        }
        reduite = reduire_image(points, cote_voulu);
        DeleteDC(dc);
        DeleteObject(image);
    }
    DeleteObject(police);
    return reduite;
}

static void remplir(HDC dc, int gauche, int haut, int droite, int bas, HBRUSH pinceau)
{
    const RECT zone = { gauche, haut, droite, bas };
    FillRect(dc, &zone, pinceau);
}

// Deux écrans en diagonale, ouverts l'un vers l'autre, et une fenêtre à cheval sur les deux, en blanc sur le fond donné.
// Les distances, en seizièmes du côté, sont arrondies au point de l'image réduite : les traits y restent nets.
static void dessiner_symbole(HDC dc, int cote_voulu, HBRUSH fond)
{
#define POINTS(seiziemes) ((cote_voulu * (seiziemes) + 8) / 16 * FINESSE)
    const int cote = cote_voulu * FINESSE, trait = max(POINTS(1), FINESSE);
    const int debut = POINTS(2), fin = POINTS(7), fenetre = POINTS(5), titre = POINTS(2);
#undef POINTS
    // Les bords de l'écran s'arrêtent avant la fenêtre
    const int arret = fenetre - trait;
    HBRUSH blanc = GetStockObject(WHITE_BRUSH);
    const int bords[][4] = { { debut, debut, fin, debut + trait },
                             { debut, debut, debut + trait, fin },
                             { fin - trait, debut, fin, arret },
                             { debut, fin - trait, arret, fin } };
    // Le second écran est le premier, retourné
    for (int i = 0; i < _countof(bords); i++) {
        remplir(dc, bords[i][0], bords[i][1], bords[i][2], bords[i][3], blanc);
        remplir(dc, cote - bords[i][2], cote - bords[i][3], cote - bords[i][0], cote - bords[i][1], blanc);
    }
    remplir(dc, fenetre, fenetre, cote - fenetre, cote - fenetre, blanc);
    remplir(dc, fenetre + trait, fenetre + titre, cote - fenetre - trait, cote - fenetre - trait, fond);
}

HBITMAP creer_image_etat(COLORREF couleur, int cote_voulu, int avertie)
{
    const int cote = cote_voulu * FINESSE;
    HDC dc;
    uint32_t *points;
    HBITMAP image = commencer_image(cote, &dc, &points);
    if (!image)
        return NULL;
    HBRUSH fond = CreateSolidBrush(couleur);
    SelectObject(dc, fond);
    SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, 0, 0, cote + 1, cote + 1, cote * 7 / 25, cote * 7 / 25);
    dessiner_symbole(dc, cote_voulu, fond);
    if (avertie)
        dessiner_avertissement(dc, cote);
    GdiFlush();
    // GDI ne pose pas l'opacité : tout point touché devient opaque
    for (int i = 0; i < cote * cote; i++)
        if (points[i])
            points[i] |= 0xFF000000u;
    HBITMAP reduite = reduire_image(points, cote_voulu);
    DeleteDC(dc);
    DeleteObject(image);
    DeleteObject(fond);
    return reduite;
}

HICON creer_icone_etat(COLORREF couleur, int cote, int avertie)
{
    HBITMAP couleurs = creer_image_etat(couleur, cote, avertie);
    DIBSECTION forme;
    if (!couleurs)
        return NULL;
    // Dans une icône, les couleurs ne sont pas multipliées par l'opacité
    if (GetObjectW(couleurs, sizeof forme, &forme) == sizeof forme) {
        uint32_t *points = forme.dsBm.bmBits;
        for (int i = 0; i < cote * cote; i++) {
            const uint32_t p = points[i], a = p >> 24;
            if (a)
                points[i] = a << 24 | min((p >> 16 & 0xFF) * 255 / a, 255) << 16 | min((p >> 8 & 0xFF) * 255 / a, 255) << 8 |
                            min((p & 0xFF) * 255 / a, 255);
        }
    }
    HBITMAP masque = CreateBitmap(cote, cote, 1, 1, NULL);
    ICONINFO info = { .fIcon = TRUE, .hbmMask = masque, .hbmColor = couleurs };
    HICON icone = CreateIconIndirect(&info);
    DeleteObject(couleurs);
    DeleteObject(masque);
    return icone;
}
