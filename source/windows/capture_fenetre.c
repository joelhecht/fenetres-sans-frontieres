// Capture du contenu d'une fenêtre par Windows.Graphics.Capture, appelée en C par ses interfaces COM.
// Le contenu est celui de la fenêtre elle-même, où qu'elle soit et même recouverte, DirectX compris.
#define COBJMACROS
#include "fenetres_windows.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <roapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <winstring.h>

#include <windows.graphics.capture.h>
#include <windows.graphics.directx.direct3d11.h>
#include <windows.graphics.directx.direct3d11.interop.h>

// Identifiants relevés dans les en-têtes du kit Windows 10.0.28000.0
static const IID ID_INTEROP_ELEMENT = { 0x3628e81b, 0x3cac, 0x4c60, { 0xb7, 0xf4, 0x23, 0xce, 0x0e, 0x0c, 0x33, 0x56 } };
static const IID ID_ELEMENT_CAPTURE = { 0x79c3f95b, 0x31f7, 0x4ec2, { 0xa4, 0x64, 0x63, 0x2e, 0xf5, 0xd3, 0x07, 0x60 } };
static const IID ID_FABRIQUE_RESERVE = { 0x589b103f, 0x6bbc, 0x5df5, { 0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5 } };
static const IID ID_PERIPHERIQUE_WINRT = { 0xa37624ab, 0x8d5f, 0x4650, { 0x9d, 0x3e, 0x9e, 0xae, 0x3d, 0x9b, 0xc6, 0x70 } };
static const IID ID_ACCES_DXGI = { 0xa9b3d012, 0x3df2, 0x4ee3, { 0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1 } };
static const IID ID_SESSION_2 = { 0x2c39ae40, 0x7d2e, 0x5044, { 0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e } };
static const IID ID_SESSION_3 = { 0xf2cdd966, 0x22ae, 0x5ea1, { 0x95, 0x96, 0x3a, 0x28, 0x93, 0x44, 0xc3, 0xbe } };
static const IID ID_ACCES_CAPTURE = { 0x743ed370, 0x06ec, 0x5040, { 0xa5, 0x8a, 0x90, 0x1f, 0x0f, 0x75, 0x70, 0x95 } };
static const IID ID_INFO_ASYNCHRONE = { 0x00000036, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

// Deux interfaces que le kit ne déclare pas correctement pour le C : IDirect3DDxgiInterfaceAccess n'y existe qu'en
// C++, et la déclaration C d'IGraphicsCaptureItemInterop omet le pointeur vers l'objet et les méthodes
// d'IUnknown (constaté à la compilation)
typedef struct AccesDxgi AccesDxgi;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(AccesDxgi *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(AccesDxgi *);
    ULONG(STDMETHODCALLTYPE *Release)(AccesDxgi *);
    HRESULT(STDMETHODCALLTYPE *GetInterface)(AccesDxgi *, REFIID, void **);
} AccesDxgiVtbl;
struct AccesDxgi {
    const AccesDxgiVtbl *lpVtbl;
};

typedef struct InteropElement InteropElement;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(InteropElement *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(InteropElement *);
    ULONG(STDMETHODCALLTYPE *Release)(InteropElement *);
    HRESULT(STDMETHODCALLTYPE *CreateForWindow)(InteropElement *, HWND, REFIID, void **);
    HRESULT(STDMETHODCALLTYPE *CreateForMonitor)(InteropElement *, HMONITOR, REFIID, void **);
} InteropElementVtbl;
struct InteropElement {
    const InteropElementVtbl *lpVtbl;
};

typedef __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureItem ElementCapture;
typedef __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePoolStatics2 FabriqueReserve;
typedef __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePool ReserveImages;
typedef __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureSession SessionCapture;
typedef __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFrame ImageCapturee;
typedef __x_ABI_CWindows_CGraphics_CDirectX_CDirect3D11_CIDirect3DDevice PeripheriqueWinrt;
typedef __x_ABI_CWindows_CGraphics_CDirectX_CDirect3D11_CIDirect3DSurface SurfaceWinrt;
typedef __x_ABI_CWindows_CGraphics_CSizeInt32 TailleWinrt;

// Communs à toutes les captures de fenêtre du processus
static ID3D11Device *peripherique;
static ID3D11DeviceContext *contexte;
static SRWLOCK verrou_contexte = SRWLOCK_INIT;  // le contexte Direct3D ne se partage pas entre fils
static PeripheriqueWinrt *peripherique_winrt;
static InteropElement *interop;
static FabriqueReserve *fabrique;

struct CaptureFenetre {
    HWND fenetre;
    ElementCapture *element;
    ReserveImages *reserve;
    SessionCapture *session;
    TailleWinrt taille_reserve;  // taille des surfaces de la réserve, plus grande que la fenêtre
    ID3D11Texture2D *copie;      // texture de transit, réutilisée tant que la taille ne change pas
    UINT largeur_copie, hauteur_copie;
    ID3D11Texture2D *copie_partie;  // texture de transit d'une partie de l'image (prendre_partie_fenetre)
    UINT largeur_partie, hauteur_partie;
    uint32_t images_recues, images_rognees;
    uint32_t largeur_livree, hauteur_livree;  // taille de la dernière image livrée
    // Image d'une nouvelle taille gardée dans la texture de transit, en attente d'être confirmée
    int en_attente;
    uint32_t largeur_attente, hauteur_attente;
    ULONGLONG attente_depuis;  // depuis l'arrivée de l'image en attente
    ULONGLONG retenue_depuis;  // depuis la première image retenue, quand plusieurs se succèdent
};

// Délai au bout duquel une image d'une nouvelle taille est livrée même sans avoir été confirmée par une suivante
#define DELAI_CONFIRMATION_MS 50

// Durée maximale pendant laquelle des images de tailles successives sont retenues ; 0 : sans limite.
// Essayé à la main : à 50 ms, le redimensionnement est plus confortable, sans saut visible du contenu.
static volatile LONG retenue_max_ms = 50;

void definir_retenue_max(DWORD duree_ms)
{
    InterlockedExchange(&retenue_max_ms, (LONG)duree_ms);
}

// Une réserve plus grande que la fenêtre lui laisse de la place pour grandir sans que ses images soient rognées
#define COTE_MAX_RESERVE 16384

static TailleWinrt taille_avec_marge(TailleWinrt taille)
{
    TailleWinrt avec_marge = { min(taille.Width + taille.Width / 2 + 64, COTE_MAX_RESERVE),
                               min(taille.Height + taille.Height / 2 + 64, COTE_MAX_RESERVE) };
    return avec_marge;
}

uint32_t images_recues_fenetre(const CaptureFenetre *capture)
{
    return capture->images_recues;
}

uint32_t images_rognees_fenetre(const CaptureFenetre *capture)
{
    return capture->images_rognees;
}

static HRESULT activer(const WCHAR *classe, const IID *identifiant_interface, void **objet)
{
    HSTRING nom = NULL;
    HRESULT hr = WindowsCreateString(classe, (UINT32)wcslen(classe), &nom);
    if (SUCCEEDED(hr))
        hr = RoGetActivationFactory(nom, identifiant_interface, objet);
    WindowsDeleteString(nom);
    return hr;
}

HRESULT demarrer_captures_fenetres(void)
{
    if (fabrique)
        return S_OK;
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (hr == RPC_E_CHANGED_MODE)
        hr = S_OK;  // le fil est déjà initialisé autrement : la capture fonctionne quand même
    if (SUCCEEDED(hr))
        hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0,
                               D3D11_SDK_VERSION, &peripherique, NULL, &contexte);
    IDXGIDevice *dxgi = NULL;
    IInspectable *inspectable = NULL;
    if (SUCCEEDED(hr))
        hr = ID3D11Device_QueryInterface(peripherique, &IID_IDXGIDevice, (void **)&dxgi);
    if (SUCCEEDED(hr))
        hr = CreateDirect3D11DeviceFromDXGIDevice(dxgi, &inspectable);
    if (SUCCEEDED(hr))
        hr = IInspectable_QueryInterface(inspectable, &ID_PERIPHERIQUE_WINRT, (void **)&peripherique_winrt);
    if (SUCCEEDED(hr))
        hr = activer(L"Windows.Graphics.Capture.GraphicsCaptureItem", &ID_INTEROP_ELEMENT, (void **)&interop);
    if (SUCCEEDED(hr))
        hr = activer(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", &ID_FABRIQUE_RESERVE, (void **)&fabrique);
    if (inspectable)
        IInspectable_Release(inspectable);
    if (dxgi)
        IDXGIDevice_Release(dxgi);
    return hr;
}

HRESULT autoriser_capture_sans_liseret(int *statut)
{
    *statut = -1;
    __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureAccessStatics *acces = NULL;
    HRESULT hr = activer(L"Windows.Graphics.Capture.GraphicsCaptureAccess", &ID_ACCES_CAPTURE, (void **)&acces);
    __FIAsyncOperation_1_Windows__CSecurity__CAuthorization__CAppCapabilityAccess__CAppCapabilityAccessStatus *operation = NULL;
    if (SUCCEEDED(hr))
        // 0 : GraphicsCaptureAccessKind_Borderless
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureAccessStatics_RequestAccessAsync(
            acces, (enum __x_ABI_CWindows_CGraphics_CCapture_CGraphicsCaptureAccessKind)0, &operation);
    IAsyncInfo *info = NULL;
    if (SUCCEEDED(hr))
        hr = IUnknown_QueryInterface((IUnknown *)operation, &ID_INFO_ASYNCHRONE, (void **)&info);
    // Opération asynchrone : on attend qu'elle se termine, au plus 5 s
    AsyncStatus etat = Started;
    for (int attente = 0; SUCCEEDED(hr) && etat == Started && attente < 500; attente++) {
        hr = IAsyncInfo_get_Status(info, &etat);
        if (etat == Started)
            Sleep(10);
    }
    if (SUCCEEDED(hr) && etat == Completed) {
        enum __x_ABI_CWindows_CSecurity_CAuthorization_CAppCapabilityAccess_CAppCapabilityAccessStatus resultat;
        hr = __FIAsyncOperation_1_Windows__CSecurity__CAuthorization__CAppCapabilityAccess__CAppCapabilityAccessStatus_GetResults(
            operation, &resultat);
        if (SUCCEEDED(hr))
            *statut = (int)resultat;
    } else if (SUCCEEDED(hr)) {
        hr = E_FAIL;
    }
    if (info)
        IAsyncInfo_Release(info);
    if (operation)
        IUnknown_Release((IUnknown *)operation);
    if (acces)
        IUnknown_Release((IUnknown *)acces);
    return hr;
}

static void liberer_capture(CaptureFenetre *capture)
{
    if (capture->copie)
        ID3D11Texture2D_Release(capture->copie);
    if (capture->copie_partie)
        ID3D11Texture2D_Release(capture->copie_partie);
    if (capture->session)
        IUnknown_Release((IUnknown *)capture->session);
    if (capture->reserve)
        IUnknown_Release((IUnknown *)capture->reserve);
    if (capture->element)
        IUnknown_Release((IUnknown *)capture->element);
    free(capture);
}

static void CALLBACK liberer_capture_en_arriere_plan(PTP_CALLBACK_INSTANCE instance, void *capture)
{
    (void)instance;
    liberer_capture(capture);
}

// Constaté : quand la fenêtre vient d'être détruite, la fin de la session attend une réponse du service de capture
// qui peut ne jamais venir. La libération se fait donc dans le pool de fils de Windows : au pire, l'un de ses fils
// reste bloqué, mais jamais l'appelant. Les objets de la capture sont utilisables depuis n'importe quel fil.
void fermer_capture_fenetre(CaptureFenetre *capture)
{
    if (!capture)
        return;
    if (!TrySubmitThreadpoolCallback(liberer_capture_en_arriere_plan, capture, NULL))
        liberer_capture(capture);
}

CaptureFenetre *ouvrir_capture_fenetre(HWND fenetre, OptionsCaptureFenetre *options)
{
    CaptureFenetre *capture = calloc(1, sizeof *capture);
    HRESULT hr = capture && fabrique ? S_OK : E_UNEXPECTED;
    if (SUCCEEDED(hr))
        hr = interop->lpVtbl->CreateForWindow(interop, fenetre, &ID_ELEMENT_CAPTURE, (void **)&capture->element);
    TailleWinrt taille = { 0, 0 };
    if (SUCCEEDED(hr))
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureItem_get_Size(capture->element, &taille);
    if (SUCCEEDED(hr)) {
        capture->fenetre = fenetre;
        capture->taille_reserve = options->taille_fixe ? taille : taille_avec_marge(taille);
    }
    if (SUCCEEDED(hr))
        // 87 : DirectXPixelFormat_B8G8R8A8UIntNormalized ; deux images en réserve
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePoolStatics2_CreateFreeThreaded(
            fabrique, peripherique_winrt, (__x_ABI_CWindows_CGraphics_CDirectX_CDirectXPixelFormat)87, 2,
            capture->taille_reserve, &capture->reserve);
    if (SUCCEEDED(hr))
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePool_CreateCaptureSession(
            capture->reserve, capture->element, &capture->session);
    if (SUCCEEDED(hr)) {
        // Le curseur est envoyé à part : il ne doit pas être dessiné dans le contenu de la fenêtre
        __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureSession2 *session2 = NULL;
        options->resultat_curseur = IUnknown_QueryInterface((IUnknown *)capture->session, &ID_SESSION_2, (void **)&session2);
        if (SUCCEEDED(options->resultat_curseur)) {
            options->resultat_curseur =
                __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureSession2_put_IsCursorCaptureEnabled(session2, FALSE);
            IUnknown_Release((IUnknown *)session2);
        }
        __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureSession3 *session3 = NULL;
        options->resultat_liseret = IUnknown_QueryInterface((IUnknown *)capture->session, &ID_SESSION_3, (void **)&session3);
        if (SUCCEEDED(options->resultat_liseret)) {
            options->resultat_liseret =
                __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureSession3_put_IsBorderRequired(session3, FALSE);
            IUnknown_Release((IUnknown *)session3);
        }
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIGraphicsCaptureSession_StartCapture(capture->session);
    }
    options->resultat = hr;
    if (FAILED(hr)) {
        fermer_capture_fenetre(capture);
        return NULL;
    }
    return capture;
}

// Copie la surface d'une image dans la texture de transit
static HRESULT copier_surface(CaptureFenetre *capture, ImageCapturee *image, UINT *largeur, UINT *hauteur)
{
    SurfaceWinrt *surface = NULL;
    AccesDxgi *acces = NULL;
    ID3D11Texture2D *texture = NULL;
    HRESULT hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFrame_get_Surface(image, &surface);
    if (SUCCEEDED(hr))
        hr = IUnknown_QueryInterface((IUnknown *)surface, &ID_ACCES_DXGI, (void **)&acces);
    if (SUCCEEDED(hr))
        hr = acces->lpVtbl->GetInterface(acces, &IID_ID3D11Texture2D, (void **)&texture);
    if (SUCCEEDED(hr)) {
        D3D11_TEXTURE2D_DESC desc;
        ID3D11Texture2D_GetDesc(texture, &desc);
        if (!capture->copie || capture->largeur_copie != desc.Width || capture->hauteur_copie != desc.Height) {
            if (capture->copie)
                ID3D11Texture2D_Release(capture->copie);
            capture->copie = NULL;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            desc.MiscFlags = 0;
            hr = ID3D11Device_CreateTexture2D(peripherique, &desc, NULL, &capture->copie);
            capture->largeur_copie = desc.Width;
            capture->hauteur_copie = desc.Height;
        }
        if (SUCCEEDED(hr))
            ID3D11DeviceContext_CopyResource(contexte, (ID3D11Resource *)capture->copie, (ID3D11Resource *)texture);
        *largeur = desc.Width;
        *hauteur = desc.Height;
    }
    if (texture)
        ID3D11Texture2D_Release(texture);
    if (acces)
        acces->lpVtbl->Release(acces);
    if (surface)
        IUnknown_Release((IUnknown *)surface);
    return hr;
}

// Recopie l'image gardée dans la texture de transit vers destination. Appelée sous verrou_contexte.
static HRESULT livrer_copie(CaptureFenetre *capture, uint32_t l, uint32_t h, uint8_t **destination, size_t *capacite,
                            uint32_t *largeur, uint32_t *hauteur)
{
    size_t octets = (size_t)l * h * 4;
    if (octets > *capacite) {
        uint8_t *agrandi = realloc(*destination, octets);
        if (!agrandi)
            return E_OUTOFMEMORY;
        *destination = agrandi;
        *capacite = octets;
    }
    D3D11_MAPPED_SUBRESOURCE carte;
    HRESULT hr = ID3D11DeviceContext_Map(contexte, (ID3D11Resource *)capture->copie, 0, D3D11_MAP_READ, 0, &carte);
    if (FAILED(hr))
        return hr;
    for (uint32_t y = 0; y < h; y++)
        memcpy(*destination + (size_t)y * l * 4, (const uint8_t *)carte.pData + (size_t)y * carte.RowPitch, (size_t)l * 4);
    ID3D11DeviceContext_Unmap(contexte, (ID3D11Resource *)capture->copie, 0);
    *largeur = l;
    *hauteur = h;
    capture->largeur_livree = l;
    capture->hauteur_livree = h;
    capture->en_attente = 0;
    return S_OK;
}

HRESULT prendre_image_fenetre(CaptureFenetre *capture, uint8_t **destination, size_t *capacite, uint32_t *largeur,
                              uint32_t *hauteur)
{
    // On vide la réserve pour ne garder que l'image la plus récente
    ImageCapturee *image = NULL;
    HRESULT hr;
    for (;;) {
        ImageCapturee *suivante = NULL;
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePool_TryGetNextFrame(capture->reserve, &suivante);
        if (FAILED(hr) || !suivante)
            break;
        capture->images_recues++;
        if (image)
            IUnknown_Release((IUnknown *)image);
        image = suivante;
    }
    if (!image) {
        if (FAILED(hr))
            return hr;
        // Aucune image n'est venue confirmer celle en attente : elle est livrée telle quelle
        if (!capture->en_attente || GetTickCount64() - capture->attente_depuis < DELAI_CONFIRMATION_MS)
            return S_FALSE;
        AcquireSRWLockExclusive(&verrou_contexte);
        hr = livrer_copie(capture, capture->largeur_attente, capture->hauteur_attente, destination, capacite, largeur,
                          hauteur);
        ReleaseSRWLockExclusive(&verrou_contexte);
        return hr;
    }

    // La fenêtre a grandi au-delà de la réserve : cette image est rognée à la taille de la réserve.
    // La réserve est recréée plus grande pour les images suivantes.
    TailleWinrt taille;
    int rognee = 0;
    hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFrame_get_ContentSize(image, &taille);
    if (SUCCEEDED(hr) && (taille.Width > capture->taille_reserve.Width || taille.Height > capture->taille_reserve.Height)) {
        rognee = 1;
        capture->images_rognees++;
        TailleWinrt besoin = { max(taille.Width, capture->taille_reserve.Width),
                               max(taille.Height, capture->taille_reserve.Height) };
        capture->taille_reserve = taille_avec_marge(besoin);
        __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePool_Recreate(
            capture->reserve, peripherique_winrt, (__x_ABI_CWindows_CGraphics_CDirectX_CDirectXPixelFormat)87, 2,
            capture->taille_reserve);
    }

    UINT l = 0, h = 0;
    AcquireSRWLockExclusive(&verrou_contexte);
    if (SUCCEEDED(hr))
        hr = copier_surface(capture, image, &l, &h);
    if (SUCCEEDED(hr)) {
        // Le contenu occupe le coin haut gauche de la surface, qui peut être plus grande ou, si l'image est rognée,
        // plus petite
        l = min(l, (UINT)taille.Width);
        h = min(h, (UINT)taille.Height);
        // Constaté : la première image d'une nouvelle taille arrive le plus souvent avant que l'application ait
        // redessiné, avec l'ancien dessin calé en haut à gauche. Elle n'est livrée que confirmée par une image
        // suivante de même taille, qui porte le nouveau dessin, ou faute de suivante au bout du délai.
        int meme_taille = l == capture->largeur_livree && h == capture->hauteur_livree;
        int confirmee = capture->en_attente && l == capture->largeur_attente && h == capture->hauteur_attente;
        if (!rognee && (meme_taille || confirmee)) {
            hr = livrer_copie(capture, l, h, destination, capacite, largeur, hauteur);
        } else {
            ULONGLONG maintenant = GetTickCount64();
            if (!confirmee)
                capture->attente_depuis = maintenant;
            if (!capture->en_attente)
                capture->retenue_depuis = maintenant;
            capture->en_attente = 1;
            capture->largeur_attente = l;
            capture->hauteur_attente = h;
            hr = S_FALSE;
            // Pendant un changement de taille continu, chaque image remplace la précédente sans jamais être
            // confirmée : la plus récente part au bout de la durée maximale, au risque de montrer l'ancien dessin
            LONG maximum = InterlockedCompareExchange(&retenue_max_ms, 0, 0);
            if (maximum && !rognee && maintenant - capture->retenue_depuis >= (ULONGLONG)maximum)
                hr = livrer_copie(capture, l, h, destination, capacite, largeur, hauteur);
        }
    }
    ReleaseSRWLockExclusive(&verrou_contexte);
    IUnknown_Release((IUnknown *)image);
    // Windows ne livre une image que si le contenu change : sans ce dessin demandé, une fenêtre immobilisée juste
    // après avoir grandi resterait connue par son image rognée
    if (rognee)
        RedrawWindow(capture->fenetre, NULL, NULL, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
    return hr;
}

HRESULT prendre_partie_fenetre(CaptureFenetre *capture, const RECT *zone, uint8_t **destination, size_t *capacite,
                               uint32_t *largeur, uint32_t *hauteur)
{
    ImageCapturee *image = NULL;
    HRESULT hr;
    for (;;) {
        ImageCapturee *suivante = NULL;
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFramePool_TryGetNextFrame(capture->reserve, &suivante);
        if (FAILED(hr) || !suivante)
            break;
        capture->images_recues++;
        if (image)
            IUnknown_Release((IUnknown *)image);
        image = suivante;
    }
    if (!image)
        return FAILED(hr) ? hr : S_FALSE;
    TailleWinrt taille = { 0, 0 };
    SurfaceWinrt *surface = NULL;
    AccesDxgi *acces = NULL;
    ID3D11Texture2D *texture = NULL;
    hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFrame_get_ContentSize(image, &taille);
    if (SUCCEEDED(hr))
        hr = __x_ABI_CWindows_CGraphics_CCapture_CIDirect3D11CaptureFrame_get_Surface(image, &surface);
    if (SUCCEEDED(hr))
        hr = IUnknown_QueryInterface((IUnknown *)surface, &ID_ACCES_DXGI, (void **)&acces);
    if (SUCCEEDED(hr))
        hr = acces->lpVtbl->GetInterface(acces, &IID_ID3D11Texture2D, (void **)&texture);
    AcquireSRWLockExclusive(&verrou_contexte);
    if (SUCCEEDED(hr)) {
        D3D11_TEXTURE2D_DESC desc;
        ID3D11Texture2D_GetDesc(texture, &desc);
        // Le contenu occupe le coin haut gauche de la surface
        LONG gauche = max(zone->left, 0), haut = max(zone->top, 0);
        LONG droite = min(zone->right, min((LONG)desc.Width, (LONG)taille.Width));
        LONG bas = min(zone->bottom, min((LONG)desc.Height, (LONG)taille.Height));
        if (droite <= gauche || bas <= haut) {
            hr = S_FALSE;
        } else {
            UINT l = (UINT)(droite - gauche), h = (UINT)(bas - haut);
            if (!capture->copie_partie || capture->largeur_partie != l || capture->hauteur_partie != h) {
                if (capture->copie_partie)
                    ID3D11Texture2D_Release(capture->copie_partie);
                capture->copie_partie = NULL;
                desc.Width = l;
                desc.Height = h;
                desc.MipLevels = 1;
                desc.ArraySize = 1;
                desc.Usage = D3D11_USAGE_STAGING;
                desc.BindFlags = 0;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                desc.MiscFlags = 0;
                hr = ID3D11Device_CreateTexture2D(peripherique, &desc, NULL, &capture->copie_partie);
                capture->largeur_partie = SUCCEEDED(hr) ? l : 0;
                capture->hauteur_partie = SUCCEEDED(hr) ? h : 0;
            }
            size_t octets = (size_t)l * h * 4;
            if (SUCCEEDED(hr) && octets > *capacite) {
                uint8_t *agrandi = realloc(*destination, octets);
                if (agrandi) {
                    *destination = agrandi;
                    *capacite = octets;
                } else {
                    hr = E_OUTOFMEMORY;
                }
            }
            D3D11_MAPPED_SUBRESOURCE carte = { 0 };
            if (SUCCEEDED(hr)) {
                D3D11_BOX boite = { (UINT)gauche, (UINT)haut, 0, (UINT)droite, (UINT)bas, 1 };
                ID3D11DeviceContext_CopySubresourceRegion(contexte, (ID3D11Resource *)capture->copie_partie, 0, 0, 0,
                                                          0, (ID3D11Resource *)texture, 0, &boite);
                hr = ID3D11DeviceContext_Map(contexte, (ID3D11Resource *)capture->copie_partie, 0, D3D11_MAP_READ, 0,
                                             &carte);
            }
            if (SUCCEEDED(hr)) {
                for (UINT y = 0; y < h; y++)
                    memcpy(*destination + (size_t)y * l * 4, (const uint8_t *)carte.pData + (size_t)y * carte.RowPitch,
                           (size_t)l * 4);
                ID3D11DeviceContext_Unmap(contexte, (ID3D11Resource *)capture->copie_partie, 0);
                *largeur = l;
                *hauteur = h;
                hr = S_OK;
            }
        }
    }
    ReleaseSRWLockExclusive(&verrou_contexte);
    if (texture)
        ID3D11Texture2D_Release(texture);
    if (acces)
        acces->lpVtbl->Release(acces);
    if (surface)
        IUnknown_Release((IUnknown *)surface);
    IUnknown_Release((IUnknown *)image);
    return hr;
}
