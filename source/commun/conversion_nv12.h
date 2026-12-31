// Conversion des images d'un flux vidéo : NV12 (BT.709, plage limitée) vers BGRA opaque.
#ifndef CONVERSION_NV12_H
#define CONVERSION_NV12_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *plan_y, *plan_uv;
    size_t pas_source;  // octets d'une ligne, le même pour les deux plans
    uint8_t *destination;
    size_t pas_destination;
    uint32_t largeur;  // en points ; peut être impaire
} ImageNv12;

// Convertit les lignes de premiere (comprise) à fin (exclue). Plusieurs fils peuvent convertir chacun leurs lignes d'une même
// image. Sur x64, 8 points à la fois ; le résultat est le même, à la valeur près, que celui de convertir_nv12_simple.
void convertir_nv12_en_bgra(const ImageNv12 *image, uint32_t premiere, uint32_t fin);

// Même conversion, point par point : référence des tests, et seule voie hors x64
void convertir_nv12_simple(const ImageNv12 *image, uint32_t premiere, uint32_t fin);

#endif
