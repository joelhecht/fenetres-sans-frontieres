// Tests de la conversion NV12 vers BGRA : la voie rapide donne exactement les valeurs de la voie simple.
#include "conversion_nv12.h"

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

// Toutes les valeurs de y, u et v : 16 millions de points, par images de 512 × 256 où u et v varient
static void tester_toutes_les_valeurs(void)
{
    enum { LARGEUR = 512, HAUTEUR = 2 };
    static uint8_t y[LARGEUR * HAUTEUR], uv[LARGEUR], rapide[LARGEUR * HAUTEUR * 4], simple[LARGEUR * HAUTEUR * 4];
    ImageNv12 image = { y, uv, LARGEUR, rapide, LARGEUR * 4, LARGEUR };
    ImageNv12 reference = { y, uv, LARGEUR, simple, LARGEUR * 4, LARGEUR };
    int differentes = 0;
    for (int u = 0; u < 256; u++) {
        for (int x = 0; x < LARGEUR; x += 2)
            uv[x] = (uint8_t)u, uv[x + 1] = (uint8_t)(x / 2);
        // Quatre valeurs de y par passage : deux points voisins et deux lignes partagent u et v
        for (int base = 0; base < 256; base += 4) {
            for (int x = 0; x < LARGEUR; x++) {
                y[x] = (uint8_t)(base + (x & 1));
                y[LARGEUR + x] = (uint8_t)(base + 2 + (x & 1));
            }
            convertir_nv12_en_bgra(&image, 0, HAUTEUR);
            convertir_nv12_simple(&reference, 0, HAUTEUR);
            differentes += memcmp(rapide, simple, sizeof rapide) != 0;
        }
    }
    VERIFIER(differentes == 0);
}

// Largeurs et hauteurs quelconques, lignes plus longues que l'image, conversion en deux parties : rien ne déborde
static void tester_dimensions(void)
{
    enum { PAS = 80, HAUTEUR_MAX = 9 };
    uint8_t y[PAS * HAUTEUR_MAX], uv[PAS * HAUTEUR_MAX], rapide[PAS * 4 * HAUTEUR_MAX], simple[PAS * 4 * HAUTEUR_MAX];
    srand(1);
    for (size_t i = 0; i < sizeof y; i++)
        y[i] = (uint8_t)rand(), uv[i] = (uint8_t)rand();
    for (uint32_t largeur = 1; largeur <= 40; largeur++)
        for (uint32_t hauteur = 1; hauteur <= HAUTEUR_MAX; hauteur += 4) {
            memset(rapide, 0x5A, sizeof rapide);
            memset(simple, 0x5A, sizeof simple);
            ImageNv12 image = { y, uv, PAS, rapide, PAS * 4, largeur };
            ImageNv12 reference = { y, uv, PAS, simple, PAS * 4, largeur };
            convertir_nv12_en_bgra(&image, 0, hauteur / 2);
            convertir_nv12_en_bgra(&image, hauteur / 2, hauteur);
            convertir_nv12_simple(&reference, 0, hauteur);
            VERIFIER(memcmp(rapide, simple, sizeof rapide) == 0);
            VERIFIER(rapide[largeur * 4] == 0x5A);
        }
}

static void tester_couleurs(void)
{
    // Noir, blanc, puis rouge, en BT.709
    uint8_t y[8] = { 16, 16, 235, 235, 63, 63, 16, 16 }, uv[8] = { 128, 128, 128, 128, 102, 240, 128, 128 }, bgra[32];
    ImageNv12 image = { y, uv, 8, bgra, 32, 8 };
    convertir_nv12_en_bgra(&image, 0, 1);
    VERIFIER(bgra[0] == 0 && bgra[1] == 0 && bgra[2] == 0 && bgra[3] == 255);
    VERIFIER(bgra[8] == 255 && bgra[9] == 255 && bgra[10] == 255 && bgra[11] == 255);
    VERIFIER(bgra[16] <= 2 && bgra[17] <= 2 && bgra[18] >= 253 && bgra[19] == 255);
}

int main(void)
{
    tester_toutes_les_valeurs();
    tester_dimensions();
    tester_couleurs();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
