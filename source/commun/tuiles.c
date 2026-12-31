#include "tuiles.h"

#include <string.h>

#include "lz4.h"
#include "protocole.h"

#define TAILLE_ENTETE_IMAGE 14
#define TAILLE_ENTETE_TUILE 12
#define OCTETS_TUILE_MAX (COTE_TUILE * COTE_TUILE * 4)

static uint32_t nombre_de_tuiles(uint32_t dimension)
{
    return (dimension + COTE_TUILE - 1) / COTE_TUILE;
}

size_t taille_max_message_image(uint32_t largeur, uint32_t hauteur)
{
    size_t tuiles = (size_t)nombre_de_tuiles(largeur) * nombre_de_tuiles(hauteur);
    return TAILLE_ENTETE_IMAGE + tuiles * (TAILLE_ENTETE_TUILE + (size_t)LZ4_compressBound(OCTETS_TUILE_MAX));
}

static int tuile_changee(const uint8_t *image, const uint8_t *precedente, size_t pas, uint32_t x, uint32_t y,
                         uint32_t largeur, uint32_t hauteur)
{
    if (!precedente)
        return 1;
    for (uint32_t ligne = 0; ligne < hauteur; ligne++) {
        size_t decalage = (size_t)(y + ligne) * pas + (size_t)x * 4;
        if (memcmp(image + decalage, precedente + decalage, (size_t)largeur * 4) != 0)
            return 1;
    }
    return 0;
}

uint32_t compter_tuiles_changees(const uint8_t *image, const uint8_t *precedente, uint32_t largeur, uint32_t hauteur,
                                 size_t pas, uint32_t *total)
{
    uint32_t changees = 0;
    *total = nombre_de_tuiles(largeur) * nombre_de_tuiles(hauteur);
    for (uint32_t y = 0; y < hauteur; y += COTE_TUILE)
        for (uint32_t x = 0; x < largeur; x += COTE_TUILE) {
            uint32_t l = largeur - x < COTE_TUILE ? largeur - x : COTE_TUILE;
            uint32_t h = hauteur - y < COTE_TUILE ? hauteur - y : COTE_TUILE;
            changees += (uint32_t)tuile_changee(image, precedente, pas, x, y, l, h);
        }
    return changees;
}

size_t encoder_image(uint64_t identifiant, const uint8_t *image, const uint8_t *precedente, uint32_t largeur,
                     uint32_t hauteur, size_t pas, uint8_t *tampon, size_t taille, uint32_t *nb_tuiles)
{
    *nb_tuiles = 0;
    if (largeur == 0 || hauteur == 0 || largeur > DIMENSION_MAX_IMAGE || hauteur > DIMENSION_MAX_IMAGE ||
        taille < TAILLE_ENTETE_IMAGE)
        return 0;
    uint8_t *p = tampon + TAILLE_ENTETE_IMAGE;
    uint8_t *fin = tampon + taille;
    uint8_t pixels[OCTETS_TUILE_MAX];

    for (uint32_t y = 0; y < hauteur; y += COTE_TUILE) {
        for (uint32_t x = 0; x < largeur; x += COTE_TUILE) {
            uint32_t l = largeur - x < COTE_TUILE ? largeur - x : COTE_TUILE;
            uint32_t h = hauteur - y < COTE_TUILE ? hauteur - y : COTE_TUILE;
            if (!tuile_changee(image, precedente, pas, x, y, l, h))
                continue;
            // Les lignes de la tuile sont mises bout à bout avant compression
            for (uint32_t ligne = 0; ligne < h; ligne++)
                memcpy(pixels + (size_t)ligne * l * 4, image + (size_t)(y + ligne) * pas + (size_t)x * 4, (size_t)l * 4);
            int octets = (int)(l * h * 4);
            if ((size_t)(fin - p) < TAILLE_ENTETE_TUILE + (size_t)LZ4_compressBound(octets))
                return 0;
            int compresse = LZ4_compress_default((const char *)pixels, (char *)p + TAILLE_ENTETE_TUILE, octets,
                                                 LZ4_compressBound(octets));
            if (compresse <= 0)
                return 0;
            uint8_t *q = ecrire_u16_protocole(p, (uint16_t)x);
            q = ecrire_u16_protocole(q, (uint16_t)y);
            q = ecrire_u16_protocole(q, (uint16_t)l);
            q = ecrire_u16_protocole(q, (uint16_t)h);
            ecrire_u32_protocole(q, (uint32_t)compresse);
            p += TAILLE_ENTETE_TUILE + (size_t)compresse;
            (*nb_tuiles)++;
        }
    }
    if (*nb_tuiles == 0)
        return 0;
    uint8_t *q = ecrire_u32_protocole(tampon, (uint32_t)identifiant);
    q = ecrire_u32_protocole(q, (uint32_t)(identifiant >> 32));
    q = ecrire_u16_protocole(q, (uint16_t)largeur);
    q = ecrire_u16_protocole(q, (uint16_t)hauteur);
    ecrire_u16_protocole(q, (uint16_t)*nb_tuiles);
    return (size_t)(p - tampon);
}

int lire_entete_image(const uint8_t *message, size_t taille, uint64_t *identifiant, uint32_t *largeur,
                      uint32_t *hauteur)
{
    if (taille < TAILLE_ENTETE_IMAGE)
        return 0;
    uint16_t l, h;
    uint32_t bas, haut;
    const uint8_t *p = lire_u32_protocole(message, &bas);
    p = lire_u32_protocole(p, &haut);
    *identifiant = ((uint64_t)haut << 32) | bas;
    p = lire_u16_protocole(p, &l);
    lire_u16_protocole(p, &h);
    *largeur = l;
    *hauteur = h;
    return l > 0 && h > 0;
}

int appliquer_image(const uint8_t *message, size_t taille, uint8_t *destination, size_t pas)
{
    uint16_t nb;
    uint64_t identifiant;
    uint32_t largeur, hauteur;
    if (!lire_entete_image(message, taille, &identifiant, &largeur, &hauteur))
        return 0;
    lire_u16_protocole(message + TAILLE_ENTETE_IMAGE - 2, &nb);
    const uint8_t *p = message + TAILLE_ENTETE_IMAGE;
    const uint8_t *fin = message + taille;
    uint8_t pixels[OCTETS_TUILE_MAX];

    for (uint16_t i = 0; i < nb; i++) {
        if ((size_t)(fin - p) < TAILLE_ENTETE_TUILE)
            return 0;
        uint16_t x, y, l, h;
        uint32_t compresse;
        const uint8_t *q = lire_u16_protocole(p, &x);
        q = lire_u16_protocole(q, &y);
        q = lire_u16_protocole(q, &l);
        q = lire_u16_protocole(q, &h);
        q = lire_u32_protocole(q, &compresse);
        // La tuile doit tenir dans l'image et dans le message
        if (l == 0 || h == 0 || l > COTE_TUILE || h > COTE_TUILE || (uint32_t)x + l > largeur ||
            (uint32_t)y + h > hauteur || compresse > (size_t)(fin - q))
            return 0;
        int attendu = (int)l * (int)h * 4;
        if (LZ4_decompress_safe((const char *)q, (char *)pixels, (int)compresse, attendu) != attendu)
            return 0;
        for (uint32_t ligne = 0; ligne < h; ligne++)
            memcpy(destination + (size_t)(y + ligne) * pas + (size_t)x * 4, pixels + (size_t)ligne * l * 4, (size_t)l * 4);
        p = q + compresse;
    }
    // Rien ne doit suivre la dernière tuile
    return p == fin;
}
