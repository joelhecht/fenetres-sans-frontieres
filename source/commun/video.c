#include "video.h"

#include "protocole.h"
#include "tuiles.h"

int ecrire_entete_video(const EnteteVideo *entete, uint8_t *tampon)
{
    if (entete->largeur == 0 || entete->hauteur == 0 || entete->largeur > DIMENSION_MAX_IMAGE ||
        entete->hauteur > DIMENSION_MAX_IMAGE)
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, (uint32_t)entete->identifiant);
    p = ecrire_u32_protocole(p, (uint32_t)(entete->identifiant >> 32));
    p = ecrire_u16_protocole(p, (uint16_t)entete->largeur);
    p = ecrire_u16_protocole(p, (uint16_t)entete->hauteur);
    *p = entete->drapeaux;
    return 1;
}

int lire_entete_video(const uint8_t *message, size_t taille, EnteteVideo *entete, const uint8_t **paquet,
                      size_t *taille_paquet)
{
    if (taille <= TAILLE_ENTETE_VIDEO)
        return 0;
    uint32_t bas, haut;
    uint16_t largeur, hauteur;
    const uint8_t *p = lire_u32_protocole(message, &bas);
    p = lire_u32_protocole(p, &haut);
    p = lire_u16_protocole(p, &largeur);
    p = lire_u16_protocole(p, &hauteur);
    if (largeur == 0 || hauteur == 0 || largeur > DIMENSION_MAX_IMAGE || hauteur > DIMENSION_MAX_IMAGE)
        return 0;
    entete->identifiant = ((uint64_t)haut << 32) | bas;
    entete->largeur = largeur;
    entete->hauteur = hauteur;
    entete->drapeaux = *p;
    *paquet = message + TAILLE_ENTETE_VIDEO;
    *taille_paquet = taille - TAILLE_ENTETE_VIDEO;
    return 1;
}
