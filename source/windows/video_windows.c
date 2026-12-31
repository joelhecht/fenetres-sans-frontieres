#define COBJMACROS
#include "video_windows.h"

#include <windows.h>
#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wmcodecdsp.h>
#include <initguid.h>
#include <codecapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conversion_nv12.h"

// Débit visé pour une image 1920 × 1080, proportionnel à la surface pour les autres
#define DEBIT_1080P 10000000u
#define DEBIT_MIN 1500000u
#define DEBIT_MAX 20000000u
#define IMAGES_PAR_SECONDE 30
// Une image clé toutes les 10 s : la liaison ne perd rien, elles ne servent qu'à limiter une dérive
#define GOP (IMAGES_PAR_SECONDE * 10)
// Encodeur matériel (asynchrone) : attente de sa demande d'image, puis de son paquet
#define ATTENTE_ENCODEUR_MS 100

typedef struct {
    IMFTransform *transformation;
    IMFMediaEventGenerator *evenements;  // encodeur matériel : asynchrone, piloté par ses événements
    int asynchrone, besoin_entree, fournit_echantillons;
    DWORD taille_sortie;
} Codec;

struct EncodeurVideo {
    Codec codec;
    uint32_t largeur, hauteur;  // celles des images reçues
    uint32_t largeur_flux, hauteur_flux;
    LARGE_INTEGER debut;
    // Chemin par la carte graphique : image déposée dans une texture BGRA, convertie en NV12 par le processeur vidéo
    int par_la_carte;
    ID3D11Device *d3d;
    ID3D11DeviceContext *contexte;
    ID3D11VideoDevice *video;
    ID3D11VideoContext *contexte_video;
    ID3D11VideoProcessorEnumerator *enumerateur;
    ID3D11VideoProcessor *processeur;
    ID3D11Texture2D *texture_bgra;
    ID3D11VideoProcessorInputView *vue_entree;
    IMFDXGIDeviceManager *gestionnaire;
    UINT liaison_nv12;
    char description[160];
};

struct DecodeurVideo {
    Codec codec;
    uint32_t largeur, hauteur;
    uint32_t largeur_sortie, hauteur_sortie;  // celles du tampon NV12 rendu, alignées par le décodeur
    IMFSample *image;                         // dernière image décodée
};

// Media Foundation et COM, pour le fil appelant
static int preparer_fil(void)
{
    static __declspec(thread) int pret = 0;
    static volatile LONG demarre = 0;
    if (pret)
        return 1;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return 0;
    if (!InterlockedExchange(&demarre, 1) && FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        InterlockedExchange(&demarre, 0);
        return 0;
    }
    pret = 1;
    return 1;
}

static IMFSample *nouvel_echantillon(DWORD taille)
{
    IMFSample *echantillon = NULL;
    IMFMediaBuffer *tampon = NULL;
    if (FAILED(MFCreateSample(&echantillon)) || FAILED(MFCreateMemoryBuffer(taille, &tampon))) {
        if (echantillon)
            IMFSample_Release(echantillon);
        return NULL;
    }
    IMFSample_AddBuffer(echantillon, tampon);
    IMFMediaBuffer_Release(tampon);
    return echantillon;
}

static void lire_infos_sortie(Codec *codec, DWORD taille_par_defaut)
{
    MFT_OUTPUT_STREAM_INFO infos = { 0 };
    IMFTransform_GetOutputStreamInfo(codec->transformation, 0, &infos);
    codec->fournit_echantillons =
        (infos.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
    codec->taille_sortie = infos.cbSize ? infos.cbSize : taille_par_defaut;
}

// Une sortie du codec : S_OK avec *sortie, MF_E_TRANSFORM_NEED_MORE_INPUT ou MF_E_TRANSFORM_STREAM_CHANGE
static HRESULT sortir(Codec *codec, IMFSample **sortie)
{
    MFT_OUTPUT_DATA_BUFFER donnees = { 0 };
    if (!codec->fournit_echantillons && !(donnees.pSample = nouvel_echantillon(codec->taille_sortie)))
        return E_OUTOFMEMORY;
    DWORD etat = 0;
    HRESULT hr = IMFTransform_ProcessOutput(codec->transformation, 0, 1, &donnees, &etat);
    if (donnees.pEvents)
        IMFCollection_Release(donnees.pEvents);
    if (FAILED(hr)) {
        if (donnees.pSample)
            IMFSample_Release(donnees.pSample);
        return hr;
    }
    *sortie = donnees.pSample;
    return S_OK;
}

static void liberer_codec(Codec *codec)
{
    if (codec->evenements)
        IMFMediaEventGenerator_Release(codec->evenements);
    if (codec->transformation)
        IMFTransform_Release(codec->transformation);
    memset(codec, 0, sizeof *codec);
}

// Réglage d'un codec ; booleen : valeur passée en VT_BOOL, comme le demande CODECAPI_AVLowLatencyMode à l'encodeur
static HRESULT regler(IMFTransform *transformation, const GUID *reglage, UINT32 valeur, int booleen)
{
    ICodecAPI *api = NULL;
    HRESULT hr = IMFTransform_QueryInterface(transformation, &IID_ICodecAPI, (void **)&api);
    if (FAILED(hr))
        return hr;
    VARIANT v;
    VariantInit(&v);
    if (booleen) {
        v.vt = VT_BOOL;
        v.boolVal = valeur ? VARIANT_TRUE : VARIANT_FALSE;
    } else {
        v.vt = VT_UI4;
        v.ulVal = valeur;
    }
    hr = ICodecAPI_SetValue(api, reglage, &v);
    ICodecAPI_Release(api);
    return hr;
}

static IMFMediaType *type_video(const GUID *sous_type, uint32_t largeur, uint32_t hauteur)
{
    IMFMediaType *type = NULL;
    if (FAILED(MFCreateMediaType(&type)))
        return NULL;
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, sous_type);
    IMFMediaType_SetUINT64(type, &MF_MT_FRAME_SIZE, ((UINT64)largeur << 32) | hauteur);
    IMFMediaType_SetUINT64(type, &MF_MT_FRAME_RATE, ((UINT64)IMAGES_PAR_SECONDE << 32) | 1);
    IMFMediaType_SetUINT64(type, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1);
    IMFMediaType_SetUINT32(type, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    return type;
}

// --- Encodage

static void liberer_carte(EncodeurVideo *e)
{
    if (e->vue_entree)
        ID3D11VideoProcessorInputView_Release(e->vue_entree);
    if (e->texture_bgra)
        ID3D11Texture2D_Release(e->texture_bgra);
    if (e->processeur)
        ID3D11VideoProcessor_Release(e->processeur);
    if (e->enumerateur)
        ID3D11VideoProcessorEnumerator_Release(e->enumerateur);
    if (e->contexte_video)
        ID3D11VideoContext_Release(e->contexte_video);
    if (e->video)
        ID3D11VideoDevice_Release(e->video);
    if (e->gestionnaire)
        IMFDXGIDeviceManager_Release(e->gestionnaire);
    if (e->contexte)
        ID3D11DeviceContext_Release(e->contexte);
    if (e->d3d)
        ID3D11Device_Release(e->d3d);
    e->vue_entree = NULL, e->texture_bgra = NULL, e->processeur = NULL, e->enumerateur = NULL;
    e->contexte_video = NULL, e->video = NULL, e->gestionnaire = NULL, e->contexte = NULL, e->d3d = NULL;
}

// Appareil Direct3D de l'encodeur matériel, et conversion BGRA vers NV12 par le processeur vidéo de la carte
static int preparer_carte(EncodeurVideo *e)
{
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
                                 D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0,
                                 D3D11_SDK_VERSION, &e->d3d, NULL, &e->contexte)))
        return 0;
    // L'encodeur se sert du même appareil depuis ses propres fils
    ID3D11Multithread *protection = NULL;
    if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(e->contexte, &IID_ID3D11Multithread, (void **)&protection))) {
        ID3D11Multithread_SetMultithreadProtected(protection, TRUE);
        ID3D11Multithread_Release(protection);
    }
    if (FAILED(ID3D11Device_QueryInterface(e->d3d, &IID_ID3D11VideoDevice, (void **)&e->video)) ||
        FAILED(ID3D11DeviceContext_QueryInterface(e->contexte, &IID_ID3D11VideoContext, (void **)&e->contexte_video)))
        return 0;
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC contenu = {
        .InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, .InputFrameRate = { IMAGES_PAR_SECONDE, 1 },
        .InputWidth = e->largeur_flux, .InputHeight = e->hauteur_flux, .OutputFrameRate = { IMAGES_PAR_SECONDE, 1 },
        .OutputWidth = e->largeur_flux, .OutputHeight = e->hauteur_flux, .Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED
    };
    if (FAILED(ID3D11VideoDevice_CreateVideoProcessorEnumerator(e->video, &contenu, &e->enumerateur)) ||
        FAILED(ID3D11VideoDevice_CreateVideoProcessor(e->video, e->enumerateur, 0, &e->processeur)))
        return 0;
    // BGRA en pleine plage vers NV12 en BT.709, plage limitée : comme la conversion par le processeur
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE espace_entree = { 0 }, espace_sortie = { 0 };
    espace_sortie.YCbCr_Matrix = 1;
    espace_sortie.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    ID3D11VideoContext_VideoProcessorSetStreamColorSpace(e->contexte_video, e->processeur, 0, &espace_entree);
    ID3D11VideoContext_VideoProcessorSetOutputColorSpace(e->contexte_video, e->processeur, &espace_sortie);
    D3D11_TEXTURE2D_DESC description = { .Width = e->largeur_flux, .Height = e->hauteur_flux, .MipLevels = 1,
                                         .ArraySize = 1, .Format = DXGI_FORMAT_B8G8R8A8_UNORM,
                                         .SampleDesc = { 1, 0 }, .Usage = D3D11_USAGE_DEFAULT,
                                         .BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE };
    if (FAILED(ID3D11Device_CreateTexture2D(e->d3d, &description, NULL, &e->texture_bgra)))
        return 0;
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC vue = { .ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D };
    if (FAILED(ID3D11VideoDevice_CreateVideoProcessorInputView(e->video, (ID3D11Resource *)e->texture_bgra,
                                                               e->enumerateur, &vue, &e->vue_entree)))
        return 0;
    UINT jeton;
    e->liaison_nv12 = D3D11_BIND_RENDER_TARGET | D3D11_BIND_VIDEO_ENCODER;
    return SUCCEEDED(MFCreateDXGIDeviceManager(&jeton, &e->gestionnaire)) &&
           SUCCEEDED(IMFDXGIDeviceManager_ResetDevice(e->gestionnaire, (IUnknown *)e->d3d, jeton));
}

// Premier encodeur H.264 qui accepte les types voulus. Intel Quick Sync exige l'appareil Direct3D : il est donné
// avant les types, l'encodeur choisit selon lui ses formats.
static int ouvrir_transformation(EncodeurVideo *e, int materiel)
{
    MFT_REGISTER_TYPE_INFO entree = { MFMediaType_Video, MFVideoFormat_NV12 };
    MFT_REGISTER_TYPE_INFO sortie = { MFMediaType_Video, MFVideoFormat_H264 };
    UINT32 drapeaux = (materiel ? MFT_ENUM_FLAG_HARDWARE : MFT_ENUM_FLAG_SYNCMFT) | MFT_ENUM_FLAG_SORTANDFILTER;
    IMFActivate **activations = NULL;
    UINT32 nombre = 0;
    if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, drapeaux, &entree, &sortie, &activations, &nombre)))
        return 0;
    uint64_t surface = (uint64_t)e->largeur_flux * e->hauteur_flux;
    uint64_t debit = (uint64_t)DEBIT_1080P * surface / (1920 * 1080);
    debit = debit < DEBIT_MIN ? DEBIT_MIN : debit > DEBIT_MAX ? DEBIT_MAX : debit;
    int ouvert = 0;
    for (UINT32 i = 0; i < nombre; i++) {
        IMFTransform *t = NULL;
        if (!ouvert && SUCCEEDED(IMFActivate_ActivateObject(activations[i], &IID_IMFTransform, (void **)&t))) {
            IMFAttributes *attributs = NULL;
            UINT32 asynchrone = 0;
            if (SUCCEEDED(IMFTransform_GetAttributes(t, &attributs))) {
                IMFAttributes_GetUINT32(attributs, &MF_TRANSFORM_ASYNC, &asynchrone);
                if (asynchrone)
                    IMFAttributes_SetUINT32(attributs, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
                IMFAttributes_Release(attributs);
            }
            e->par_la_carte = materiel && e->gestionnaire &&
                              SUCCEEDED(IMFTransform_ProcessMessage(t, MFT_MESSAGE_SET_D3D_MANAGER,
                                                                    (ULONG_PTR)e->gestionnaire));
            // Sans faible retard, l'encodeur retient des images avant de rendre la première
            HRESULT hr = regler(t, &CODECAPI_AVLowLatencyMode, TRUE, 1);
            regler(t, &CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR, 0);
            regler(t, &CODECAPI_AVEncCommonMeanBitRate, (UINT32)debit, 0);
            regler(t, &CODECAPI_AVEncMPVGOPSize, GOP, 0);
            regler(t, &CODECAPI_AVEncMPVDefaultBPictureCount, 0, 0);
            IMFMediaType *type_sortie = type_video(&MFVideoFormat_H264, e->largeur_flux, e->hauteur_flux);
            IMFMediaType *type_entree = type_video(&MFVideoFormat_NV12, e->largeur_flux, e->hauteur_flux);
            if (SUCCEEDED(hr) && (!type_sortie || !type_entree))
                hr = E_OUTOFMEMORY;
            if (SUCCEEDED(hr)) {
                IMFMediaType_SetUINT32(type_sortie, &MF_MT_AVG_BITRATE, (UINT32)debit);
                IMFMediaType_SetUINT32(type_sortie, &MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
                hr = IMFTransform_SetOutputType(t, 0, type_sortie, 0);
            }
            if (SUCCEEDED(hr))
                hr = IMFTransform_SetInputType(t, 0, type_entree, 0);
            if (type_sortie)
                IMFMediaType_Release(type_sortie);
            if (type_entree)
                IMFMediaType_Release(type_entree);
            if (SUCCEEDED(hr) && asynchrone)
                hr = IMFTransform_QueryInterface(t, &IID_IMFMediaEventGenerator, (void **)&e->codec.evenements);
            if (SUCCEEDED(hr)) {
                e->codec.transformation = t;
                e->codec.asynchrone = (int)asynchrone;
                lire_infos_sortie(&e->codec, e->largeur_flux * e->hauteur_flux * 2);
                WCHAR *nom = NULL;
                UINT32 longueur = 0;
                IMFActivate_GetAllocatedString(activations[i], &MFT_FRIENDLY_NAME_Attribute, &nom, &longueur);
                snprintf(e->description, sizeof e->description, "%s, %ls, images %s",
                         materiel ? "matériel" : "logiciel", nom ? nom : L"sans nom",
                         e->par_la_carte ? "par la carte graphique" : "en mémoire");
                if (nom)
                    CoTaskMemFree(nom);
                ouvert = 1;
            } else {
                IMFTransform_Release(t);
            }
        }
        IMFActivate_Release(activations[i]);
    }
    CoTaskMemFree(activations);
    return ouvert;
}

EncodeurVideo *ouvrir_encodeur_video(uint32_t largeur, uint32_t hauteur)
{
    if (!largeur || !hauteur || !preparer_fil())
        return NULL;
    EncodeurVideo *e = calloc(1, sizeof *e);
    if (!e)
        return NULL;
    e->largeur = largeur, e->hauteur = hauteur;
    e->largeur_flux = (largeur + 1) & ~1u, e->hauteur_flux = (hauteur + 1) & ~1u;
    if (!preparer_carte(e))
        liberer_carte(e);
    if (!ouvrir_transformation(e, 1)) {
        liberer_carte(e);
        if (!ouvrir_transformation(e, 0)) {
            free(e);
            return NULL;
        }
    }
    if (!e->par_la_carte)
        liberer_carte(e);
    IMFTransform_ProcessMessage(e->codec.transformation, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    IMFTransform_ProcessMessage(e->codec.transformation, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    QueryPerformanceCounter(&e->debut);
    return e;
}

void fermer_encodeur_video(EncodeurVideo *e)
{
    if (!e)
        return;
    liberer_codec(&e->codec);
    liberer_carte(e);
    free(e);
}

const char *decrire_encodeur_video(const EncodeurVideo *e)
{
    return e->description;
}

static uint8_t valeur_y(uint32_t p)
{
    int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
    return (uint8_t)(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16);
}

// BGRA vers NV12 (BT.709, plage limitée) par le processeur : chrominance moyennée par carré de quatre points. Le
// dernier point d'une ligne ou d'une colonne de dimension impaire est répété jusqu'à la taille du flux.
static void convertir_nv12(const EncodeurVideo *e, const uint8_t *image, size_t pas, uint8_t *nv12)
{
    uint32_t l = e->largeur_flux, h = e->hauteur_flux;
    uint8_t *plan_uv = nv12 + (size_t)l * h;
    for (uint32_t y = 0; y < h; y += 2) {
        const uint32_t *ligne[2];
        for (int k = 0; k < 2; k++) {
            uint32_t ys = y + k < e->hauteur ? y + k : e->hauteur - 1;
            ligne[k] = (const uint32_t *)(image + (size_t)ys * pas);
        }
        uint8_t *uv = plan_uv + (size_t)(y / 2) * l;
        for (uint32_t x = 0; x < l; x += 2) {
            uint32_t x1 = x + 1 < e->largeur ? x + 1 : e->largeur - 1;
            uint32_t p[4] = { ligne[0][x], ligne[0][x1], ligne[1][x], ligne[1][x1] };
            nv12[(size_t)y * l + x] = valeur_y(p[0]);
            nv12[(size_t)y * l + x + 1] = valeur_y(p[1]);
            nv12[(size_t)(y + 1) * l + x] = valeur_y(p[2]);
            nv12[(size_t)(y + 1) * l + x + 1] = valeur_y(p[3]);
            int r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++)
                r += (p[k] >> 16) & 0xFF, g += (p[k] >> 8) & 0xFF, b += p[k] & 0xFF;
            r /= 4, g /= 4, b /= 4;
            uv[x] = (uint8_t)(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128);
            uv[x + 1] = (uint8_t)(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
        }
    }
}

static IMFSample *echantillon_en_memoire(EncodeurVideo *e, const uint8_t *image, size_t pas)
{
    DWORD taille = e->largeur_flux * e->hauteur_flux * 3 / 2;
    IMFSample *echantillon = nouvel_echantillon(taille);
    IMFMediaBuffer *tampon = NULL;
    BYTE *octets = NULL;
    if (!echantillon)
        return NULL;
    if (FAILED(IMFSample_GetBufferByIndex(echantillon, 0, &tampon)) ||
        FAILED(IMFMediaBuffer_Lock(tampon, &octets, NULL, NULL))) {
        if (tampon)
            IMFMediaBuffer_Release(tampon);
        IMFSample_Release(echantillon);
        return NULL;
    }
    convertir_nv12(e, image, pas, octets);
    IMFMediaBuffer_Unlock(tampon);
    IMFMediaBuffer_SetCurrentLength(tampon, taille);
    IMFMediaBuffer_Release(tampon);
    return echantillon;
}

// Image déposée dans la texture (le reste du flux, au-delà d'une dimension impaire, garde l'image précédente),
// convertie en NV12 par la carte, enveloppée dans un échantillon
static IMFSample *echantillon_par_la_carte(EncodeurVideo *e, const uint8_t *image, size_t pas)
{
    D3D11_BOX boite = { 0, 0, 0, e->largeur, e->hauteur, 1 };
    ID3D11DeviceContext_UpdateSubresource(e->contexte, (ID3D11Resource *)e->texture_bgra, 0, &boite, image, (UINT)pas,
                                          0);
    D3D11_TEXTURE2D_DESC description = { .Width = e->largeur_flux, .Height = e->hauteur_flux, .MipLevels = 1,
                                         .ArraySize = 1, .Format = DXGI_FORMAT_NV12, .SampleDesc = { 1, 0 },
                                         .Usage = D3D11_USAGE_DEFAULT, .BindFlags = e->liaison_nv12 };
    ID3D11Texture2D *nv12 = NULL;
    if (FAILED(ID3D11Device_CreateTexture2D(e->d3d, &description, NULL, &nv12))) {
        // Certaines cartes refusent la liaison à l'encodeur sur une texture qu'on dessine
        description.BindFlags = e->liaison_nv12 = D3D11_BIND_RENDER_TARGET;
        if (FAILED(ID3D11Device_CreateTexture2D(e->d3d, &description, NULL, &nv12)))
            return NULL;
    }
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC vue = { .ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D };
    ID3D11VideoProcessorOutputView *vue_sortie = NULL;
    IMFSample *echantillon = NULL;
    IMFMediaBuffer *tampon = NULL;
    if (SUCCEEDED(ID3D11VideoDevice_CreateVideoProcessorOutputView(e->video, (ID3D11Resource *)nv12, e->enumerateur,
                                                                   &vue, &vue_sortie))) {
        D3D11_VIDEO_PROCESSOR_STREAM flux = { .Enable = TRUE, .pInputSurface = e->vue_entree };
        HRESULT conversion = ID3D11VideoContext_VideoProcessorBlt(e->contexte_video, e->processeur, vue_sortie, 0, 1,
                                                                  &flux);
        if (SUCCEEDED(conversion) &&
            SUCCEEDED(MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)nv12, 0, FALSE, &tampon)) &&
            SUCCEEDED(MFCreateSample(&echantillon))) {
            IMF2DBuffer *tampon_2d = NULL;
            DWORD longueur = 0;
            if (SUCCEEDED(IMFMediaBuffer_QueryInterface(tampon, &IID_IMF2DBuffer, (void **)&tampon_2d))) {
                IMF2DBuffer_GetContiguousLength(tampon_2d, &longueur);
                IMF2DBuffer_Release(tampon_2d);
            }
            IMFMediaBuffer_SetCurrentLength(tampon, longueur);
            IMFSample_AddBuffer(echantillon, tampon);
        }
        ID3D11VideoProcessorOutputView_Release(vue_sortie);
    }
    if (tampon)
        IMFMediaBuffer_Release(tampon);
    ID3D11Texture2D_Release(nv12);
    return echantillon;
}

// Un paquet de l'encodeur. Certains (Intel) changent de type de sortie au premier paquet : le type qu'ils proposent
// est repris, puis la sortie redemandée ; asynchrone, le paquet viendra avec l'événement suivant.
static HRESULT sortir_paquet(Codec *codec, IMFSample **paquet, DWORD taille_par_defaut)
{
    HRESULT hr = sortir(codec, paquet);
    if (hr != MF_E_TRANSFORM_STREAM_CHANGE)
        return hr;
    IMFMediaType *type = NULL;
    if (FAILED(hr = IMFTransform_GetOutputAvailableType(codec->transformation, 0, 0, &type)))
        return hr;
    hr = IMFTransform_SetOutputType(codec->transformation, 0, type, 0);
    IMFMediaType_Release(type);
    if (FAILED(hr))
        return hr;
    lire_infos_sortie(codec, taille_par_defaut);
    return codec->asynchrone ? MF_E_TRANSFORM_NEED_MORE_INPUT : sortir(codec, paquet);
}

// Ajoute le paquet au bout de *sortie ; le premier dit si l'ensemble se décode seul
static int ajouter_paquet(IMFSample *paquet, uint8_t **sortie, size_t *capacite, size_t *taille, int *cle)
{
    IMFMediaBuffer *tampon = NULL;
    if (FAILED(IMFSample_ConvertToContiguousBuffer(paquet, &tampon)))
        return 0;
    BYTE *debut = NULL;
    DWORD longueur = 0;
    int ajoute = 0;
    if (SUCCEEDED(IMFMediaBuffer_Lock(tampon, &debut, NULL, &longueur))) {
        if (*taille + longueur > *capacite) {
            uint8_t *agrandi = realloc(*sortie, *taille + longueur);
            if (agrandi) {
                *sortie = agrandi;
                *capacite = *taille + longueur;
            }
        }
        if (*taille + longueur <= *capacite) {
            if (*taille == 0) {
                UINT32 propre = 0;
                *cle = SUCCEEDED(IMFSample_GetUINT32(paquet, &MFSampleExtension_CleanPoint, &propre)) && propre;
            }
            memcpy(*sortie + *taille, debut, longueur);
            *taille += longueur;
            ajoute = 1;
        }
        IMFMediaBuffer_Unlock(tampon);
    }
    IMFMediaBuffer_Release(tampon);
    return ajoute;
}

// Relève les événements de l'encodeur asynchrone, et ajoute ses paquets prêts. Renvoie 0 sur une erreur.
static int pomper(EncodeurVideo *e, uint8_t **sortie, size_t *capacite, size_t *taille, int *cle)
{
    DWORD taille_par_defaut = e->largeur_flux * e->hauteur_flux * 2;
    for (;;) {
        IMFMediaEvent *evenement = NULL;
        if (FAILED(IMFMediaEventGenerator_GetEvent(e->codec.evenements, MF_EVENT_FLAG_NO_WAIT, &evenement)))
            return 1;
        MediaEventType genre = MEUnknown;
        HRESULT etat = S_OK;
        IMFMediaEvent_GetType(evenement, &genre);
        IMFMediaEvent_GetStatus(evenement, &etat);
        IMFMediaEvent_Release(evenement);
        if (FAILED(etat) || genre == MEError)
            return 0;
        if (genre == METransformNeedInput) {
            e->codec.besoin_entree++;
        } else if (genre == METransformHaveOutput) {
            IMFSample *paquet = NULL;
            HRESULT hr = sortir_paquet(&e->codec, &paquet, taille_par_defaut);
            if (SUCCEEDED(hr)) {
                ajouter_paquet(paquet, sortie, capacite, taille, cle);
                IMFSample_Release(paquet);
            } else if (hr != MF_E_TRANSFORM_NEED_MORE_INPUT) {
                return 0;
            }
        }
    }
}

long encoder_video(EncodeurVideo *e, const uint8_t *image, size_t pas, uint8_t **paquet, size_t *capacite, int *cle)
{
    size_t taille = 0;
    *cle = 0;
    IMFSample *echantillon = e->par_la_carte ? echantillon_par_la_carte(e, image, pas)
                                             : echantillon_en_memoire(e, image, pas);
    if (!echantillon)
        return -1;
    LARGE_INTEGER maintenant, frequence;
    QueryPerformanceCounter(&maintenant);
    QueryPerformanceFrequency(&frequence);
    LONGLONG temps = (maintenant.QuadPart - e->debut.QuadPart) * 10000000 / frequence.QuadPart;
    IMFSample_SetSampleTime(echantillon, temps);
    IMFSample_SetSampleDuration(echantillon, 10000000 / IMAGES_PAR_SECONDE);

    ULONGLONG limite = GetTickCount64() + ATTENTE_ENCODEUR_MS;
    // Asynchrone : l'encodeur dit quand il peut prendre une image
    while (e->codec.asynchrone && !e->codec.besoin_entree) {
        if (!pomper(e, paquet, capacite, &taille, cle) || GetTickCount64() > limite) {
            IMFSample_Release(echantillon);
            return -1;
        }
        if (!e->codec.besoin_entree)
            Sleep(1);
    }
    HRESULT hr = IMFTransform_ProcessInput(e->codec.transformation, 0, echantillon, 0);
    IMFSample_Release(echantillon);
    if (FAILED(hr))
        return -1;
    DWORD taille_par_defaut = e->largeur_flux * e->hauteur_flux * 2;
    if (!e->codec.asynchrone) {
        IMFSample *sortie = NULL;
        while (SUCCEEDED(hr = sortir_paquet(&e->codec, &sortie, taille_par_defaut))) {
            ajouter_paquet(sortie, paquet, capacite, &taille, cle);
            IMFSample_Release(sortie);
        }
        return hr == MF_E_TRANSFORM_NEED_MORE_INPUT ? (long)taille : -1;
    }
    // Le paquet de cette image vient quelques millisecondes plus tard : attendu ici, pour partir avec l'état du tour
    e->codec.besoin_entree--;
    size_t avant = taille;
    while (taille == avant && GetTickCount64() <= limite) {
        if (!pomper(e, paquet, capacite, &taille, cle))
            return -1;
        if (taille == avant)
            Sleep(1);
    }
    return (long)taille;
}

// --- Décodage

static int choisir_sortie_nv12(DecodeurVideo *d)
{
    for (DWORD i = 0;; i++) {
        IMFMediaType *type = NULL;
        if (FAILED(IMFTransform_GetOutputAvailableType(d->codec.transformation, 0, i, &type)))
            return 0;
        GUID sous_type;
        int bon = SUCCEEDED(IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &sous_type)) &&
                  IsEqualGUID(&sous_type, &MFVideoFormat_NV12) &&
                  SUCCEEDED(IMFTransform_SetOutputType(d->codec.transformation, 0, type, 0));
        if (bon) {
            UINT64 taille = 0;
            IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &taille);
            d->largeur_sortie = (uint32_t)(taille >> 32);
            d->hauteur_sortie = (uint32_t)taille;
            lire_infos_sortie(&d->codec, d->largeur_sortie * d->hauteur_sortie * 3 / 2);
        }
        IMFMediaType_Release(type);
        if (bon)
            return 1;
    }
}

DecodeurVideo *ouvrir_decodeur_video(uint32_t largeur, uint32_t hauteur)
{
    if (!largeur || !hauteur || !preparer_fil())
        return NULL;
    DecodeurVideo *d = calloc(1, sizeof *d);
    if (!d)
        return NULL;
    d->largeur = largeur, d->hauteur = hauteur;
    if (FAILED(CoCreateInstance(&CLSID_CMSH264DecoderMFT, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform,
                                (void **)&d->codec.transformation))) {
        free(d);
        return NULL;
    }
    // Le décodeur de Windows prend le faible retard en entier, ou par l'attribut MF_LOW_LATENCY
    IMFAttributes *attributs = NULL;
    if (SUCCEEDED(IMFTransform_GetAttributes(d->codec.transformation, &attributs))) {
        IMFAttributes_SetUINT32(attributs, &MF_LOW_LATENCY, TRUE);
        IMFAttributes_Release(attributs);
    }
    regler(d->codec.transformation, &CODECAPI_AVLowLatencyMode, TRUE, 0);
    IMFMediaType *type = type_video(&MFVideoFormat_H264, (largeur + 1) & ~1u, (hauteur + 1) & ~1u);
    HRESULT hr = type ? IMFTransform_SetInputType(d->codec.transformation, 0, type, 0) : E_OUTOFMEMORY;
    if (type)
        IMFMediaType_Release(type);
    if (FAILED(hr) || !choisir_sortie_nv12(d)) {
        fermer_decodeur_video(d);
        return NULL;
    }
    IMFTransform_ProcessMessage(d->codec.transformation, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    IMFTransform_ProcessMessage(d->codec.transformation, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    return d;
}

void fermer_decodeur_video(DecodeurVideo *d)
{
    if (!d)
        return;
    if (d->image)
        IMFSample_Release(d->image);
    liberer_codec(&d->codec);
    free(d);
}

int decoder_video(DecodeurVideo *d, const uint8_t *paquet, size_t taille)
{
    IMFSample *echantillon = nouvel_echantillon((DWORD)taille);
    if (!echantillon)
        return 0;
    IMFMediaBuffer *tampon = NULL;
    BYTE *octets = NULL;
    if (SUCCEEDED(IMFSample_GetBufferByIndex(echantillon, 0, &tampon)) &&
        SUCCEEDED(IMFMediaBuffer_Lock(tampon, &octets, NULL, NULL))) {
        memcpy(octets, paquet, taille);
        IMFMediaBuffer_Unlock(tampon);
        IMFMediaBuffer_SetCurrentLength(tampon, (DWORD)taille);
    }
    if (tampon)
        IMFMediaBuffer_Release(tampon);
    HRESULT hr = IMFTransform_ProcessInput(d->codec.transformation, 0, echantillon, 0);
    IMFSample_Release(echantillon);
    if (FAILED(hr))
        return 0;
    int prete = 0;
    for (;;) {
        IMFSample *image = NULL;
        hr = sortir(&d->codec, &image);
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            if (!choisir_sortie_nv12(d))
                return prete;
            continue;
        }
        if (FAILED(hr))
            return prete;
        if (d->image)
            IMFSample_Release(d->image);
        d->image = image;
        prete = 1;
    }
}

// Conversion partagée entre plusieurs fils, par bandes de lignes
#define NB_BANDES_MAX 4
typedef struct {
    ImageNv12 image;
    uint32_t hauteur;
    LONG nb_bandes;
    volatile LONG prochaine;
} Conversion;

static void convertir_les_bandes(Conversion *c)
{
    LONG i;
    while ((i = InterlockedIncrement(&c->prochaine) - 1) < c->nb_bandes)
        convertir_nv12_en_bgra(&c->image, (uint32_t)((uint64_t)c->hauteur * i / c->nb_bandes),
                               (uint32_t)((uint64_t)c->hauteur * (i + 1) / c->nb_bandes));
}

static void CALLBACK aider_la_conversion(PTP_CALLBACK_INSTANCE instance, PVOID contexte, PTP_WORK travail)
{
    (void)instance, (void)travail;
    convertir_les_bandes((Conversion *)contexte);
}

static void convertir_image(const ImageNv12 *image, uint32_t hauteur)
{
    static LONG nb_processeurs;
    if (!nb_processeurs) {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        nb_processeurs = (LONG)info.dwNumberOfProcessors;
    }
    Conversion c = { .image = *image, .hauteur = hauteur, .nb_bandes = max(min(nb_processeurs / 2, NB_BANDES_MAX), 1) };
    PTP_WORK travail = c.nb_bandes > 1 ? CreateThreadpoolWork(aider_la_conversion, &c, NULL) : NULL;
    for (LONG i = 1; travail && i < c.nb_bandes; i++)
        SubmitThreadpoolWork(travail);
    // Ce fil prend sa part, et tout le reste si aucun autre n'est libre
    convertir_les_bandes(&c);
    if (travail) {
        WaitForThreadpoolWorkCallbacks(travail, TRUE);
        CloseThreadpoolWork(travail);
    }
}

void copier_image_decodee(DecodeurVideo *d, uint8_t *destination, size_t pas)
{
    IMFMediaBuffer *tampon = NULL;
    if (!d->image || FAILED(IMFSample_ConvertToContiguousBuffer(d->image, &tampon)))
        return;
    IMF2DBuffer *tampon_2d = NULL;
    BYTE *debut = NULL;
    LONG pas_source = (LONG)d->largeur_sortie;
    DWORD longueur = 0;
    if (SUCCEEDED(IMFMediaBuffer_QueryInterface(tampon, &IID_IMF2DBuffer, (void **)&tampon_2d)))
        IMF2DBuffer_Lock2D(tampon_2d, &debut, &pas_source);
    else
        IMFMediaBuffer_Lock(tampon, &debut, NULL, &longueur);
    uint32_t largeur = d->largeur < d->largeur_sortie ? d->largeur : d->largeur_sortie;
    uint32_t hauteur = d->hauteur < d->hauteur_sortie ? d->hauteur : d->hauteur_sortie;
    if (debut && pas_source >= (LONG)largeur) {
        const uint8_t *plan_uv = debut + (size_t)pas_source * d->hauteur_sortie;
        ImageNv12 image = { debut, plan_uv, (size_t)pas_source, destination, pas, largeur };
        convertir_image(&image, hauteur);
    }
    if (tampon_2d) {
        IMF2DBuffer_Unlock2D(tampon_2d);
        IMF2DBuffer_Release(tampon_2d);
    } else {
        IMFMediaBuffer_Unlock(tampon);
    }
    IMFMediaBuffer_Release(tampon);
}
