#include "pourtour.h"

// Moins opaque, un pixel appartient à une marge ou à une ombre, pas à un fond translucide
#define OPACITE_MIN_VOILE 96

static uint32_t *pixel(uint8_t *pixels, size_t pas, uint32_t x, uint32_t y)
{
    return (uint32_t *)(pixels + (size_t)y * pas + (size_t)x * 4);
}

static int opaque(uint32_t p)
{
    return (p >> 24) == 255;
}

// Sur une ligne (ou une colonne) de n pixels séparés de « ecart », les pixels non opaques des deux extrémités, dans la
// bande, prennent la couleur du premier pixel opaque vers l'intérieur. Renvoie 0 si la ligne n'en a aucun.
static int combler(uint32_t *debut, uint32_t n, ptrdiff_t ecart)
{
    uint32_t limite = n < LARGEUR_BANDE_POURTOUR ? n : LARGEUR_BANDE_POURTOUR;
    uint32_t premier = 0;
    while (premier < limite && !opaque(debut[(ptrdiff_t)premier * ecart]))
        premier++;
    if (premier == limite)
        return 0;
    for (uint32_t i = 0; i < premier; i++)
        debut[(ptrdiff_t)i * ecart] = debut[(ptrdiff_t)premier * ecart];
    uint32_t dernier = 0;
    while (dernier < limite && !opaque(debut[(ptrdiff_t)(n - 1 - dernier) * ecart]))
        dernier++;
    if (dernier == limite)
        return 0;
    for (uint32_t i = 0; i < dernier; i++)
        debut[(ptrdiff_t)(n - 1 - i) * ecart] = debut[(ptrdiff_t)(n - 1 - dernier) * ecart];
    return 1;
}

// Renvoie 1 si un pixel hors du liseré et des coins est moins opaque que le minimum
static int pixel_sous_opacite(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas, uint32_t minimum)
{
    for (uint32_t y = 0; y < hauteur; y++) {
        uint32_t dy = y < hauteur - 1 - y ? y : hauteur - 1 - y;
        if (dy < LARGEUR_LISERE_POURTOUR)
            continue;
        // Sur les lignes des coins, seul l'espace entre les deux coins compte
        uint32_t debut = dy < LARGEUR_BANDE_POURTOUR ? LARGEUR_BANDE_POURTOUR : LARGEUR_LISERE_POURTOUR;
        if (largeur <= 2 * debut)
            continue;
        const uint32_t *ligne = (const uint32_t *)(pixels + (size_t)y * pas);
        for (uint32_t x = debut; x < largeur - debut; x++)
            if ((ligne[x] >> 24) < minimum)
                return 1;
    }
    return 0;
}

int transparence_propre(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas)
{
    return pixel_sous_opacite(pixels, largeur, hauteur, pas, 255);
}

int seulement_voilee(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas)
{
    return !pixel_sous_opacite(pixels, largeur, hauteur, pas, OPACITE_MIN_VOILE);
}

void remplacer_pourtour(uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas)
{
    if (largeur == 0 || hauteur == 0)
        return;
    // Lignes d'abord : les bords gauche et droit. Les lignes du liseré haut et bas, sans aucun pixel opaque dans la
    // bande, sont comblées ensuite par les colonnes, qui les prennent à la première ligne opaque.
    for (uint32_t y = 0; y < hauteur; y++)
        combler(pixel(pixels, pas, 0, y), largeur, 1);
    ptrdiff_t ecart_ligne = (ptrdiff_t)(pas / 4);
    for (uint32_t x = 0; x < largeur; x++)
        combler(pixel(pixels, pas, x, 0), hauteur, ecart_ligne);
    // Ce qui reste non opaque (image entièrement transparente, ou pixels isolés au milieu) le devient tel quel
    for (uint32_t y = 0; y < hauteur; y++)
        for (uint32_t x = 0; x < largeur; x++)
            *pixel(pixels, pas, x, y) |= 0xFF000000u;
}
