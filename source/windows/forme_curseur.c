// Forme du curseur : lue sur le poste qui possède le curseur, recréée sur celui qui l'affiche.
#include "fenetres_windows.h"

#include <stdlib.h>
#include <string.h>

// Pixels d'un bitmap, en BGRA, lignes de haut en bas
static int lire_pixels(HDC dc, HBITMAP bitmap, int largeur, int hauteur, uint8_t *pixels)
{
    BITMAPINFO info = { 0 };
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = largeur;
    info.bmiHeader.biHeight = -hauteur;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    return GetDIBits(dc, bitmap, 0, (UINT)hauteur, pixels, &info, DIB_RGB_COLORS) == hauteur;
}

int lire_forme_curseur_windows(HCURSOR curseur, UINT dpi, FormeCurseur *forme, uint8_t *pixels)
{
    // La forme est prise à la taille prévue pour l'écran qui l'affichera : un curseur système est relu dans sa
    // ressource à cette taille, les autres sont agrandis ou réduits
    int cote = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
    if (cote < 1 || cote > COTE_MAX_CURSEUR)
        cote = 32;
    HCURSOR copie = CopyImage(curseur, IMAGE_CURSOR, cote, cote, LR_COPYFROMRESOURCE);
    if (!copie)
        copie = CopyImage(curseur, IMAGE_CURSOR, cote, cote, 0);
    ICONINFO icone;
    if (!copie || !GetIconInfo(copie, &icone)) {
        if (copie)
            DestroyCursor(copie);
        return 0;
    }
    BITMAP masque;
    int lue = GetObjectW(icone.hbmMask, sizeof masque, &masque) == sizeof masque;
    int largeur = masque.bmWidth;
    // Un curseur monochrome empile deux masques : celui du « et », puis celui du « ou exclusif »
    int hauteur = icone.hbmColor ? masque.bmHeight : masque.bmHeight / 2;
    lue = lue && largeur >= 1 && largeur <= COTE_MAX_CURSEUR && hauteur >= 1 && hauteur <= COTE_MAX_CURSEUR;
    uint8_t *et = lue ? malloc((size_t)largeur * masque.bmHeight * 4) : NULL;
    HDC dc = GetDC(NULL);
    lue = lue && et && lire_pixels(dc, icone.hbmMask, largeur, masque.bmHeight, et);
    if (lue && icone.hbmColor) {
        lue = lire_pixels(dc, icone.hbmColor, largeur, hauteur, pixels);
        int avec_opacite = 0, inversion = 0;
        for (int i = 0; lue && i < largeur * hauteur; i++) {
            avec_opacite |= pixels[i * 4 + 3] != 0;
            // Masque à 1 et couleur non noire : le pixel inverse, plus ou moins, ce qui est dessous
            inversion |= et[i * 4] && (pixels[i * 4] | pixels[i * 4 + 1] | pixels[i * 4 + 2]);
        }
        forme->genre = CURSEUR_COULEURS;
        if (lue && !avec_opacite && inversion) {
            // Seul un curseur monochrome sait inverser, et seulement entièrement : un pixel qui inverse à moins
            // de moitié devient transparent, les autres inversent. La barre du curseur de texte reste ainsi fine.
            for (int i = 0; i < largeur * hauteur; i++) {
                const uint8_t *p = pixels + i * 4;
                int clair = p[0] + p[1] + p[2] >= 3 * 128;
                pixels[i] = (uint8_t)(et[i * 4] ? (clair ? PIXEL_CURSEUR_INVERSE : PIXEL_CURSEUR_TRANSPARENT)
                                                : (clair ? PIXEL_CURSEUR_BLANC : PIXEL_CURSEUR_NOIR));
            }
            forme->genre = CURSEUR_MONOCHROME;
        } else if (lue && !avec_opacite) {
            // Sans opacité dans l'image, c'est le masque qui dit ce qui est transparent
            for (int i = 0; i < largeur * hauteur; i++)
                pixels[i * 4 + 3] = et[i * 4] ? 0 : 255;
        }
    } else if (lue) {
        const uint8_t *ou_exclusif = et + (size_t)largeur * hauteur * 4;
        for (int i = 0; i < largeur * hauteur; i++) {
            int bit_et = et[i * 4] != 0, bit_ou = ou_exclusif[i * 4] != 0;
            pixels[i] = (uint8_t)(bit_et ? (bit_ou ? PIXEL_CURSEUR_INVERSE : PIXEL_CURSEUR_TRANSPARENT)
                                         : (bit_ou ? PIXEL_CURSEUR_BLANC : PIXEL_CURSEUR_NOIR));
        }
        forme->genre = CURSEUR_MONOCHROME;
    }
    ReleaseDC(NULL, dc);
    free(et);
    if (lue) {
        forme->largeur = (uint16_t)largeur;
        forme->hauteur = (uint16_t)hauteur;
        forme->point_chaud_x = (uint16_t)min(icone.xHotspot, (DWORD)largeur - 1);
        forme->point_chaud_y = (uint16_t)min(icone.yHotspot, (DWORD)hauteur - 1);
    }
    DeleteObject(icone.hbmMask);
    if (icone.hbmColor)
        DeleteObject(icone.hbmColor);
    DestroyCursor(copie);
    return lue;
}

HCURSOR creer_curseur_windows(const FormeCurseur *forme, const uint8_t *pixels)
{
    int largeur = forme->largeur, hauteur = forme->hauteur;
    ICONINFO icone = { .fIcon = FALSE, .xHotspot = forme->point_chaud_x, .yHotspot = forme->point_chaud_y };
    if (forme->genre == CURSEUR_COULEURS) {
        BITMAPINFO info = { 0 };
        info.bmiHeader.biSize = sizeof info.bmiHeader;
        info.bmiHeader.biWidth = largeur;
        info.bmiHeader.biHeight = -hauteur;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = NULL;
        icone.hbmColor = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &bits, NULL, 0);
        if (icone.hbmColor)
            memcpy(bits, pixels, (size_t)largeur * hauteur * 4);
        // L'opacité de chaque pixel suffit : le masque reste vide
        icone.hbmMask = CreateBitmap(largeur, hauteur, 1, 1, NULL);
    } else {
        // Deux masques empilés, de un bit par point, chaque ligne alignée sur 16 bits
        int pas = ((largeur + 15) / 16) * 2;
        uint8_t *masques = calloc((size_t)pas * hauteur * 2, 1);
        for (int y = 0; masques && y < hauteur; y++) {
            for (int x = 0; x < largeur; x++) {
                uint8_t p = pixels[y * largeur + x];
                uint8_t bit = (uint8_t)(0x80 >> (x % 8));
                if (p == PIXEL_CURSEUR_TRANSPARENT || p == PIXEL_CURSEUR_INVERSE)
                    masques[y * pas + x / 8] |= bit;
                if (p == PIXEL_CURSEUR_BLANC || p == PIXEL_CURSEUR_INVERSE)
                    masques[(hauteur + y) * pas + x / 8] |= bit;
            }
        }
        icone.hbmMask = masques ? CreateBitmap(largeur, hauteur * 2, 1, 1, masques) : NULL;
        free(masques);
    }
    HCURSOR curseur = NULL;
    if (icone.hbmMask && (forme->genre == CURSEUR_MONOCHROME || icone.hbmColor))
        curseur = CreateIconIndirect(&icone);
    if (icone.hbmMask)
        DeleteObject(icone.hbmMask);
    if (icone.hbmColor)
        DeleteObject(icone.hbmColor);
    return curseur;
}
