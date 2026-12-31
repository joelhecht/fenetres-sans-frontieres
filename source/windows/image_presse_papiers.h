// Images du presse-papiers : décodage et fabrication par WIC (Windows Imaging Component). Les pixels sont en BGRA,
// 4 octets par point, ligne par ligne de haut en bas, opacité ordinaire (non prémultipliée).
// Le fil appelant doit avoir initialisé COM.
#ifndef IMAGE_PRESSE_PAPIERS_H
#define IMAGE_PRESSE_PAPIERS_H

#include <stddef.h>
#include <stdint.h>

// Décode un PNG, ou une image Windows (CF_DIB, CF_DIBV5 : en-tête, couleurs éventuelles, puis points). Une image
// sans opacité devient opaque. *pixels est à libérer par free. Renvoie 0 si l'image est illisible.
int decoder_image(const uint8_t *donnees, size_t taille, int est_dib, uint8_t **pixels, uint32_t *largeur,
                  uint32_t *hauteur);

// *png est à libérer par free
int encoder_png(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, uint8_t **png, size_t *taille);

// Image Windows de 32 bits par point, de bas en haut. v5 : CF_DIBV5, avec les masques des couleurs et de l'opacité ;
// sinon CF_DIB, sans masque (la plupart des programmes ignorent alors l'opacité). *dib est à libérer par free.
int fabriquer_dib(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, int v5, uint8_t **dib, size_t *taille);

#endif
