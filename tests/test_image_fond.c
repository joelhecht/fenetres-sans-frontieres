// Tests de l'image entière posée derrière une image de glisser coupée par le haut de l'écran (image_fond.h)
#include "image_fond.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

// Image de 10 × 12 points, élément de 8 × 6 à un point de la gauche et deux du haut ; sa première ligne en 100
#define L 10
#define H 12
static uint8_t bits[24 + L * H * 4];

static ImageFond faire_fond(void)
{
    memset(bits, 0, sizeof bits);
    int32_t entete[4] = { L, H, L / 2, H - 2 };
    memcpy(bits, entete, sizeof entete);
    for (int y = 2; y < 8; y++)
        for (int x = 1; x < 9; x++) {
            uint8_t *p = bits + 24 + ((H - 1 - y) * L + x) * 4;
            memset(p, y == 2 ? 75 : 150, 3);
            p[3] = 191;
        }
    ImageFond fond;
    VERIFIER(preparer_image_fond(bits, sizeof bits, &fond) == 1);
    return fond;
}

static void remplir(uint8_t *points, int largeur, int x0, int x1, int y0, int y1, uint8_t valeur)
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            memset(points + (y * largeur + x) * 4, valeur, 3);
            points[(y * largeur + x) * 4 + 3] = 255;
        }
}

static void tester_preparation(void)
{
    ImageFond fond = faire_fond();
    VERIFIER(fond.largeur == 8 && fond.hauteur == 6);
    // Première ligne en haut, atténuation défaite
    VERIFIER(fond.points[0] == 100 && fond.points[3] == 255 && fond.points[8 * 4] == 200);
    liberer_image_fond(&fond);
    VERIFIER(!fond.points);
    VERIFIER(preparer_image_fond(bits, sizeof bits - 1, &fond) == 0);
    memset(bits + 24, 0, sizeof bits - 24);
    VERIFIER(preparer_image_fond(bits, sizeof bits, &fond) == 0);
}

// Signe seul visible (2 lignes) : l'élément finit au dépassement donné
static void tester_signe_seul(void)
{
    ImageFond fond = faire_fond();
    uint8_t capture[2 * 2 * 4];
    remplir(capture, 2, 0, 2, 0, 2, 50);
    int l = 0, h = 0;
    uint8_t *image = completer_avec_fond(capture, 2, 2, &fond, 3, &l, &h);
    VERIFIER(image && l == 8 && h == 9);
    if (image) {
        VERIFIER(image[0] == 100 && image[(5 * 8) * 4] == 200 && image[(6 * 8) * 4 + 3] == 0);
        VERIFIER(image[(7 * 8 + 3) * 4] == 50 && image[(8 * 8 + 4) * 4] == 50 && image[(8 * 8 + 5) * 4 + 3] == 0);
    }
    free(image);
    liberer_image_fond(&fond);
}

// Bas de l'élément visible au-dessus d'un point de signe : calé sur lui, quel que soit le dépassement donné
static void tester_bas_visible(void)
{
    ImageFond fond = faire_fond();
    uint8_t capture[8 * 3 * 4] = { 0 };
    remplir(capture, 8, 0, 8, 0, 2, 60);
    remplir(capture, 8, 3, 5, 2, 3, 50);
    int l = 0, h = 0;
    uint8_t *image = completer_avec_fond(capture, 8, 3, &fond, 3, &l, &h);
    VERIFIER(image && l == 8 && h == 7);
    if (image)
        VERIFIER(image[(3 * 8) * 4] == 200 && image[(4 * 8) * 4] == 60 && image[(6 * 8 + 3) * 4] == 50);
    free(image);
    liberer_image_fond(&fond);
}

// Texte plus large que l'élément : l'élément finit au bas du texte, et reste derrière
static void tester_texte(void)
{
    ImageFond fond = faire_fond();
    uint8_t capture[12 * 3 * 4];
    remplir(capture, 12, 0, 12, 0, 3, 70);
    int l = 0, h = 0;
    uint8_t *image = completer_avec_fond(capture, 12, 3, &fond, 3, &l, &h);
    VERIFIER(image && l == 12 && h == 6);
    if (image) {
        VERIFIER(image[1 * 4 + 3] == 0 && image[2 * 4] == 100 && image[9 * 4] == 100 && image[10 * 4 + 3] == 0);
        VERIFIER(image[(3 * 12 + 5) * 4] == 70);
    }
    free(image);
    liberer_image_fond(&fond);
}

static void tester_rien_ne_manque(void)
{
    ImageFond fond = faire_fond(), aucun = { 0 };
    uint8_t capture[8 * 6 * 4];
    remplir(capture, 8, 0, 8, 0, 6, 60);
    int l = 0, h = 0;
    VERIFIER(!completer_avec_fond(capture, 8, 6, &fond, 3, &l, &h));
    VERIFIER(!completer_avec_fond(capture, 8, 2, &aucun, 3, &l, &h));
    liberer_image_fond(&fond);
}

int main(void)
{
    tester_preparation();
    tester_signe_seul();
    tester_bas_visible();
    tester_texte();
    tester_rien_ne_manque();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs ? 1 : 0;
}
