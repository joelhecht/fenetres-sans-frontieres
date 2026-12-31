#define COBJMACROS
#include "image_presse_papiers.h"

#include <windows.h>
#include <wincodec.h>

#include <stdlib.h>
#include <string.h>

// Au-delà, l'image est refusée : 32 768 points de côté, 512 Mo de pixels
#define COTE_MAX_IMAGE 32768u
#define TAILLE_MAX_PIXELS (512u * 1024u * 1024u)

static IWICImagingFactory *creer_fabrique(void)
{
    IWICImagingFactory *fabrique = NULL;
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory,
                                (void **)&fabrique)))
        return NULL;
    return fabrique;
}

// Une image Windows du presse-papiers est un fichier BMP sans son en-tête de fichier : il lui est ajouté, pour que le
// décodeur BMP de WIC la lise, quels que soient ses bits par point, sa palette ou ses masques
static uint8_t *dib_en_fichier_bmp(const uint8_t *dib, size_t taille, size_t *taille_fichier)
{
    BITMAPINFOHEADER entete;
    if (taille < sizeof entete || taille > 0x7FFFFFFF - sizeof(BITMAPFILEHEADER))
        return NULL;
    memcpy(&entete, dib, sizeof entete);
    if (entete.biSize < sizeof entete || entete.biSize > taille || entete.biClrUsed > 65536)
        return NULL;
    size_t couleurs = entete.biClrUsed;
    if (!couleurs && entete.biBitCount <= 8)
        couleurs = (size_t)1 << entete.biBitCount;
    // Avec l'en-tête de base, les trois masques des couleurs le suivent
    size_t masques = entete.biSize == sizeof entete && entete.biCompression == BI_BITFIELDS ? 12 : 0;
    size_t debut_points = entete.biSize + masques + couleurs * 4;
    if (debut_points > taille)
        return NULL;
    BITMAPFILEHEADER fichier = { .bfType = 0x4D42, .bfSize = (DWORD)(sizeof fichier + taille),
                                 .bfOffBits = (DWORD)(sizeof fichier + debut_points) };
    uint8_t *resultat = malloc(sizeof fichier + taille);
    if (!resultat)
        return NULL;
    memcpy(resultat, &fichier, sizeof fichier);
    memcpy(resultat + sizeof fichier, dib, taille);
    *taille_fichier = sizeof fichier + taille;
    return resultat;
}

int decoder_image(const uint8_t *donnees, size_t taille, int est_dib, uint8_t **pixels, uint32_t *largeur,
                  uint32_t *hauteur)
{
    *pixels = NULL;
    uint8_t *fichier_bmp = NULL;
    if (est_dib) {
        fichier_bmp = dib_en_fichier_bmp(donnees, taille, &taille);
        if (!fichier_bmp)
            return 0;
        donnees = fichier_bmp;
    }
    if (taille > 0xFFFFFFFF) {
        free(fichier_bmp);
        return 0;
    }
    int reussi = 0;
    IWICImagingFactory *fabrique = creer_fabrique();
    IWICStream *flux = NULL;
    IWICBitmapDecoder *decodeur = NULL;
    IWICBitmapFrameDecode *image = NULL;
    IWICBitmapSource *convertie = NULL;
    if (fabrique && SUCCEEDED(IWICImagingFactory_CreateStream(fabrique, &flux)) &&
        SUCCEEDED(IWICStream_InitializeFromMemory(flux, (BYTE *)donnees, (DWORD)taille)) &&
        SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(fabrique, (IStream *)flux, NULL,
                                                             WICDecodeMetadataCacheOnDemand, &decodeur)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decodeur, 0, &image)) &&
        SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat32bppBGRA, (IWICBitmapSource *)image, &convertie))) {
        UINT l = 0, h = 0;
        IWICBitmapSource_GetSize(convertie, &l, &h);
        size_t octets = (size_t)l * h * 4;
        if (l && h && l <= COTE_MAX_IMAGE && h <= COTE_MAX_IMAGE && octets <= TAILLE_MAX_PIXELS &&
            (*pixels = malloc(octets)) != NULL) {
            if (SUCCEEDED(IWICBitmapSource_CopyPixels(convertie, NULL, l * 4, (UINT)octets, *pixels))) {
                *largeur = l;
                *hauteur = h;
                reussi = 1;
            } else {
                free(*pixels);
                *pixels = NULL;
            }
        }
    }
    if (convertie)
        IWICBitmapSource_Release(convertie);
    if (image)
        IWICBitmapFrameDecode_Release(image);
    if (decodeur)
        IWICBitmapDecoder_Release(decodeur);
    if (flux)
        IWICStream_Release(flux);
    if (fabrique)
        IWICImagingFactory_Release(fabrique);
    free(fichier_bmp);
    return reussi;
}

int encoder_png(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, uint8_t **png, size_t *taille)
{
    *png = NULL;
    size_t octets = (size_t)largeur * hauteur * 4;
    if (!largeur || !hauteur || largeur > COTE_MAX_IMAGE || hauteur > COTE_MAX_IMAGE || octets > TAILLE_MAX_PIXELS)
        return 0;
    int reussi = 0;
    IWICImagingFactory *fabrique = creer_fabrique();
    IStream *flux = NULL;
    IWICBitmapEncoder *encodeur = NULL;
    IWICBitmapFrameEncode *image = NULL;
    IPropertyBag2 *proprietes = NULL;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (fabrique && SUCCEEDED(CreateStreamOnHGlobal(NULL, TRUE, &flux)) &&
        SUCCEEDED(IWICImagingFactory_CreateEncoder(fabrique, &GUID_ContainerFormatPng, NULL, &encodeur)) &&
        SUCCEEDED(IWICBitmapEncoder_Initialize(encodeur, flux, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(encodeur, &image, &proprietes)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Initialize(image, proprietes)) &&
        SUCCEEDED(IWICBitmapFrameEncode_SetSize(image, largeur, hauteur)) &&
        SUCCEEDED(IWICBitmapFrameEncode_SetPixelFormat(image, &format)) &&
        IsEqualGUID(&format, &GUID_WICPixelFormat32bppBGRA) &&
        SUCCEEDED(IWICBitmapFrameEncode_WritePixels(image, hauteur, largeur * 4, (UINT)octets, (BYTE *)pixels)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Commit(image)) && SUCCEEDED(IWICBitmapEncoder_Commit(encodeur))) {
        STATSTG etat;
        HGLOBAL global = NULL;
        if (SUCCEEDED(IStream_Stat(flux, &etat, STATFLAG_NONAME)) &&
            SUCCEEDED(GetHGlobalFromStream(flux, &global)) && etat.cbSize.QuadPart <= SIZE_MAX &&
            (*png = malloc((size_t)etat.cbSize.QuadPart)) != NULL) {
            const void *source = GlobalLock(global);
            if (source) {
                memcpy(*png, source, (size_t)etat.cbSize.QuadPart);
                GlobalUnlock(global);
                *taille = (size_t)etat.cbSize.QuadPart;
                reussi = 1;
            } else {
                free(*png);
                *png = NULL;
            }
        }
    }
    if (proprietes)
        IPropertyBag2_Release(proprietes);
    if (image)
        IWICBitmapFrameEncode_Release(image);
    if (encodeur)
        IWICBitmapEncoder_Release(encodeur);
    if (flux)
        IStream_Release(flux);
    if (fabrique)
        IWICImagingFactory_Release(fabrique);
    return reussi;
}

int fabriquer_dib(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, int v5, uint8_t **dib, size_t *taille)
{
    *dib = NULL;
    size_t ligne = (size_t)largeur * 4, octets = ligne * hauteur;
    if (!largeur || !hauteur || largeur > COTE_MAX_IMAGE || hauteur > COTE_MAX_IMAGE || octets > TAILLE_MAX_PIXELS)
        return 0;
    size_t entete = v5 ? sizeof(BITMAPV5HEADER) : sizeof(BITMAPINFOHEADER);
    uint8_t *resultat = calloc(1, entete + octets);
    if (!resultat)
        return 0;
    if (v5) {
        BITMAPV5HEADER *e = (BITMAPV5HEADER *)resultat;
        e->bV5Size = sizeof *e;
        e->bV5Width = (LONG)largeur;
        e->bV5Height = (LONG)hauteur;
        e->bV5Planes = 1;
        e->bV5BitCount = 32;
        e->bV5Compression = BI_BITFIELDS;
        e->bV5SizeImage = (DWORD)octets;
        e->bV5RedMask = 0x00FF0000;
        e->bV5GreenMask = 0x0000FF00;
        e->bV5BlueMask = 0x000000FF;
        e->bV5AlphaMask = 0xFF000000;
        e->bV5CSType = LCS_sRGB;
        e->bV5Intent = LCS_GM_IMAGES;
    } else {
        BITMAPINFOHEADER *e = (BITMAPINFOHEADER *)resultat;
        e->biSize = sizeof *e;
        e->biWidth = (LONG)largeur;
        e->biHeight = (LONG)hauteur;
        e->biPlanes = 1;
        e->biBitCount = 32;
        e->biCompression = BI_RGB;
        e->biSizeImage = (DWORD)octets;
    }
    // De bas en haut : la première ligne rangée est la dernière de l'image
    for (uint32_t y = 0; y < hauteur; y++)
        memcpy(resultat + entete + (size_t)(hauteur - 1 - y) * ligne, pixels + (size_t)y * ligne, ligne);
    *dib = resultat;
    *taille = entete + octets;
    return 1;
}
