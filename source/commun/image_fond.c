#include "image_fond.h"

#include <stdlib.h>
#include <string.h>

#define TAILLE_ENTETE 24
#define COTE_MAX 1024

int preparer_image_fond(const uint8_t *bits, uint32_t taille, ImageFond *fond)
{
    *fond = (ImageFond){ 0 };
    int32_t cotes[2];
    if (!bits || taille < TAILLE_ENTETE)
        return 0;
    memcpy(cotes, bits, sizeof cotes);
    int l = cotes[0], h = cotes[1];
    if (l <= 0 || h <= 0 || l > COTE_MAX || h > COTE_MAX || taille - TAILLE_ENTETE < (uint32_t)l * h * 4)
        return 0;
    const uint8_t *source = bits + TAILLE_ENTETE;
    int gauche = l, droite = -1, haut = h, bas = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < l; x++)
            if (source[((size_t)(h - 1 - y) * l + x) * 4 + 3]) {
                gauche = x < gauche ? x : gauche;
                droite = x > droite ? x : droite;
                haut = y < haut ? y : haut;
                bas = y;
            }
    if (droite < 0)
        return 0;
    int largeur = droite - gauche + 1, hauteur = bas - haut + 1;
    uint8_t *points = malloc((size_t)largeur * hauteur * 4);
    if (!points)
        return 0;
    for (int y = 0; y < hauteur; y++)
        for (int i = 0; i < largeur * 4; i++) {
            uint32_t v = source[((size_t)(h - 1 - haut - y) * l + gauche) * 4 + i];
            v = (v * 255 + 95) / 191;
            points[(size_t)y * largeur * 4 + i] = (uint8_t)(v > 255 ? 255 : v);
        }
    *fond = (ImageFond){ points, largeur, hauteur };
    return 1;
}

void liberer_image_fond(ImageFond *fond)
{
    free(fond->points);
    *fond = (ImageFond){ 0 };
}

// Lignes de la capture sous le bas de l'élément glissé : le signe de l'effet le dépasse, bien plus étroit que lui
static int lignes_sous_element(const uint8_t *capture, int largeur, int hauteur, int largeur_fond, int sans_element)
{
    for (int y = hauteur - 1; y >= 0; y--) {
        int premier = -1, dernier = -1;
        for (int x = 0; x < largeur; x++)
            if (capture[((size_t)y * largeur + x) * 4 + 3]) {
                premier = premier < 0 ? x : premier;
                dernier = x;
            }
        if (premier >= 0 && (dernier - premier + 1) * 4 >= largeur_fond * 3)
            return hauteur - 1 - y;
    }
    return sans_element;
}

uint8_t *completer_avec_fond(const uint8_t *capture, int largeur, int hauteur, const ImageFond *fond,
                             int depassement_signe, int *nouvelle_largeur, int *nouvelle_hauteur)
{
    if (!fond->points || largeur <= 0 || hauteur <= 0)
        return NULL;
    int sous = lignes_sous_element(capture, largeur, hauteur, fond->largeur, depassement_signe);
    if (hauteur >= fond->hauteur + sous)
        return NULL;
    int l = largeur > fond->largeur ? largeur : fond->largeur, h = fond->hauteur + sous;
    uint8_t *image = calloc((size_t)l * h, 4);
    if (!image)
        return NULL;
    int x_fond = (l - fond->largeur) / 2, x_capture = (l - largeur) / 2, y_capture = h - hauteur;
    for (int y = 0; y < fond->hauteur; y++)
        memcpy(image + ((size_t)y * l + x_fond) * 4, fond->points + (size_t)y * fond->largeur * 4,
               (size_t)fond->largeur * 4);
    for (int y = 0; y < hauteur; y++)
        for (int x = 0; x < largeur; x++) {
            const uint8_t *p = capture + ((size_t)y * largeur + x) * 4;
            if (p[3])
                memcpy(image + ((size_t)(y_capture + y) * l + x_capture + x) * 4, p, 4);
        }
    *nouvelle_largeur = l;
    *nouvelle_hauteur = h;
    return image;
}
