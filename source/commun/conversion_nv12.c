#include "conversion_nv12.h"

#if defined(_M_X64) || defined(__x86_64__)
#define AVEC_SSE2 1
#include <emmintrin.h>
#endif

static uint8_t borner(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static void convertir_points(const uint8_t *ligne_y, const uint8_t *ligne_uv, uint8_t *destination, uint32_t premier,
                             uint32_t fin)
{
    uint8_t *p = destination + (size_t)premier * 4;
    for (uint32_t x = premier; x < fin; x++, p += 4) {
        int c = 298 * ((int)ligne_y[x] - 16) + 128;
        int u = (int)ligne_uv[x & ~1u] - 128, v = (int)ligne_uv[(x & ~1u) + 1] - 128;
        p[0] = borner((c + 541 * u) >> 8);
        p[1] = borner((c - 55 * u - 136 * v) >> 8);
        p[2] = borner((c + 459 * v) >> 8);
        p[3] = 255;
    }
}

void convertir_nv12_simple(const ImageNv12 *image, uint32_t premiere, uint32_t fin)
{
    for (uint32_t y = premiere; y < fin; y++)
        convertir_points(image->plan_y + (size_t)y * image->pas_source,
                         image->plan_uv + (size_t)(y / 2) * image->pas_source,
                         image->destination + (size_t)y * image->pas_destination, 0, image->largeur);
}

#ifdef AVEC_SSE2

// a × ka + b × kb + 128, divisé par 256, pour 8 points : calcul exact sur 32 bits, rendu sur 16 bits
static __m128i combiner(__m128i a, __m128i b, __m128i coefficients, __m128i arrondi)
{
    __m128i bas = _mm_madd_epi16(_mm_unpacklo_epi16(a, b), coefficients);
    __m128i haut = _mm_madd_epi16(_mm_unpackhi_epi16(a, b), coefficients);
    return _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(bas, arrondi), 8),
                           _mm_srai_epi32(_mm_add_epi32(haut, arrondi), 8));
}

// Renvoie le nombre de points convertis : le plus grand multiple de 8
static uint32_t convertir_par_huit(const uint8_t *ligne_y, const uint8_t *ligne_uv, uint8_t *destination,
                                   uint32_t largeur)
{
    const __m128i zero = _mm_setzero_si128(), seize = _mm_set1_epi16(16), milieu = _mm_set1_epi16(128);
    const __m128i arrondi = _mm_set1_epi32(128), opaque = _mm_set1_epi8(-1);
    const __m128i coefficients_bleu = _mm_set1_epi32((541 << 16) | 298);
    const __m128i coefficients_rouge = _mm_set1_epi32((459 << 16) | 298);
    const __m128i coefficients_vert_y_u = _mm_set1_epi32((int)(((uint32_t)(uint16_t)-55 << 16) | 298));
    const __m128i coefficients_vert_v = _mm_set1_epi32((uint16_t)-136);
    uint32_t x = 0;
    for (; x + 8 <= largeur; x += 8) {
        __m128i y = _mm_sub_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)(ligne_y + x)), zero), seize);
        __m128i uv = _mm_sub_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)(ligne_uv + x)), zero), milieu);
        // Chaque u et chaque v sert à deux points voisins
        __m128i u = _mm_shufflehi_epi16(_mm_shufflelo_epi16(uv, _MM_SHUFFLE(2, 2, 0, 0)), _MM_SHUFFLE(2, 2, 0, 0));
        __m128i v = _mm_shufflehi_epi16(_mm_shufflelo_epi16(uv, _MM_SHUFFLE(3, 3, 1, 1)), _MM_SHUFFLE(3, 3, 1, 1));
        __m128i bleu = combiner(y, u, coefficients_bleu, arrondi);
        __m128i rouge = combiner(y, v, coefficients_rouge, arrondi);
        // Trois termes : la somme se fait avant la division
        __m128i vert_bas = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(y, u), coefficients_vert_y_u),
                                         _mm_madd_epi16(_mm_unpacklo_epi16(v, zero), coefficients_vert_v));
        __m128i vert_haut = _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(y, u), coefficients_vert_y_u),
                                          _mm_madd_epi16(_mm_unpackhi_epi16(v, zero), coefficients_vert_v));
        __m128i vert = _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(vert_bas, arrondi), 8),
                                       _mm_srai_epi32(_mm_add_epi32(vert_haut, arrondi), 8));
        // Bornés entre 0 et 255, puis rangés bleu, vert, rouge, opacité
        __m128i bleu_vert = _mm_unpacklo_epi8(_mm_packus_epi16(bleu, bleu), _mm_packus_epi16(vert, vert));
        __m128i rouge_opaque = _mm_unpacklo_epi8(_mm_packus_epi16(rouge, rouge), opaque);
        _mm_storeu_si128((__m128i *)(destination + (size_t)x * 4), _mm_unpacklo_epi16(bleu_vert, rouge_opaque));
        _mm_storeu_si128((__m128i *)(destination + (size_t)x * 4 + 16), _mm_unpackhi_epi16(bleu_vert, rouge_opaque));
    }
    return x;
}

void convertir_nv12_en_bgra(const ImageNv12 *image, uint32_t premiere, uint32_t fin)
{
    for (uint32_t y = premiere; y < fin; y++) {
        const uint8_t *ligne_y = image->plan_y + (size_t)y * image->pas_source;
        const uint8_t *ligne_uv = image->plan_uv + (size_t)(y / 2) * image->pas_source;
        uint8_t *destination = image->destination + (size_t)y * image->pas_destination;
        uint32_t faits = convertir_par_huit(ligne_y, ligne_uv, destination, image->largeur);
        convertir_points(ligne_y, ligne_uv, destination, faits, image->largeur);
    }
}

#else

void convertir_nv12_en_bgra(const ImageNv12 *image, uint32_t premiere, uint32_t fin)
{
    convertir_nv12_simple(image, premiere, fin);
}

#endif
