// Tests du remplacement du pourtour des images de fenêtre.
#include "pourtour.h"

#include <stdio.h>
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

#define L 60
#define H 50

static uint32_t image[H][L];

#define PIXEL(a, r, v, b) (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(v) << 8) | (uint32_t)(b))

// Comme une capture de Windows : ombre presque transparente hors de l'arrondi, liseré de 2 pixels semi-transparent,
// barre de titre grise en haut, fond blanc, et une barre d'état bleue en bas
static void preparer(void)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < L; x++) {
            uint32_t couleur = y < 10 ? PIXEL(255, 221, 221, 221) : y >= H - 6 ? PIXEL(255, 0, 120, 212)
                                                                               : PIXEL(255, 255, 255, 255);
            int liseret = x < 2 || y < 2 || x >= L - 2 || y >= H - 2;
            image[y][x] = liseret ? PIXEL(110, 47, 47, 47) : couleur;
        }
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            if (x + y < 6) {
                image[y][x] = image[y][L - 1 - x] = PIXEL(12, 0, 0, 0);
                image[H - 1 - y][x] = image[H - 1 - y][L - 1 - x] = PIXEL(12, 0, 0, 0);
            }
}

int main(void)
{
    preparer();
    remplacer_pourtour((uint8_t *)image, L, H, L * 4);
    int opaques = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < L; x++)
            opaques += (image[y][x] >> 24) == 255;
    VERIFIER(opaques == L * H);
    // Liseré : la couleur de l'intérieur qui le jouxte
    VERIFIER(image[0][L / 2] == PIXEL(255, 221, 221, 221));      // haut : barre de titre
    VERIFIER(image[H - 1][L / 2] == PIXEL(255, 0, 120, 212));    // bas : barre d'état
    VERIFIER(image[H / 2][0] == PIXEL(255, 255, 255, 255));      // gauche : fond
    VERIFIER(image[H / 2][L - 1] == PIXEL(255, 255, 255, 255));  // droite : fond
    // Coins : l'ombre et l'arrondi prennent eux aussi la couleur voisine
    VERIFIER(image[0][0] == PIXEL(255, 221, 221, 221));
    VERIFIER(image[H - 1][L - 1] == PIXEL(255, 0, 120, 212));
    // L'intérieur n'a pas bougé
    VERIFIER(image[5][30] == PIXEL(255, 221, 221, 221) && image[25][30] == PIXEL(255, 255, 255, 255));

    // Fenêtre agrandie, déjà entièrement opaque : rien ne change
    for (int y = 0; y < H; y++)
        for (int x = 0; x < L; x++)
            image[y][x] = PIXEL(255, x, y, 7);
    remplacer_pourtour((uint8_t *)image, L, H, L * 4);
    VERIFIER(image[0][0] == PIXEL(255, 0, 0, 7) && image[H - 1][L - 1] == PIXEL(255, L - 1, H - 1, 7));

    // Image entièrement transparente, ou minuscule : pas de débordement, et l'image devient opaque
    memset(image, 0, sizeof image);
    remplacer_pourtour((uint8_t *)image, L, H, L * 4);
    VERIFIER((image[H / 2][L / 2] >> 24) == 255);
    static uint32_t petite[3][3] = { { 0 } };
    petite[1][1] = PIXEL(255, 1, 2, 3);
    remplacer_pourtour((uint8_t *)petite, 3, 3, 3 * 4);
    VERIFIER(petite[0][0] == PIXEL(255, 1, 2, 3) && petite[2][2] == PIXEL(255, 1, 2, 3));

    // Pas de ligne différent de la largeur (image dans un tampon plus large)
    static uint32_t large[10][16];
    for (int y = 0; y < 10; y++)
        for (int x = 0; x < 16; x++)
            large[y][x] = x >= 12                ? PIXEL(255, 9, 9, 9)
                          : (x == 0 || x == 11) ? PIXEL(50, 1, 1, 1)
                                                : PIXEL(255, 5, 5, 5);
    remplacer_pourtour((uint8_t *)large, 12, 10, 16 * 4);
    VERIFIER(large[5][0] == PIXEL(255, 5, 5, 5) && large[5][11] == PIXEL(255, 5, 5, 5));
    VERIFIER(large[5][12] == PIXEL(255, 9, 9, 9));  // hors de l'image : intact

    // Fond translucide, ou marge transparente : seul le premier est un voile. Le pourtour ne compte pas.
    static uint32_t voilee[80][100];
    for (int y = 0; y < 80; y++)
        for (int x = 0; x < 100; x++)
            voilee[y][x] = y == 0 ? PIXEL(0, 0, 0, 0) : y < 40 ? PIXEL(197, 40, 40, 40) : PIXEL(255, 5, 5, 5);
    VERIFIER(transparence_propre((uint8_t *)voilee, 100, 80, 100 * 4));
    VERIFIER(seulement_voilee((uint8_t *)voilee, 100, 80, 100 * 4));
    voilee[60][50] = PIXEL(20, 0, 0, 0);
    VERIFIER(!seulement_voilee((uint8_t *)voilee, 100, 80, 100 * 4));

    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
