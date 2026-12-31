// Capture continue d'un écran par Desktop Duplication.
#define COBJMACROS
#include "fenetres_windows.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

struct CaptureEcran {
    ID3D11Device *peripherique;
    ID3D11DeviceContext *contexte;
    IDXGIOutputDuplication *duplication;
    ID3D11Texture2D *copie;  // texture de transit, lisible par le processeur
    D3D11_MAPPED_SUBRESOURCE carte;
    int projetee;  // la copie est ouverte en lecture
    Zone zone;
    Zone zone_modifiee;  // réunion des zones changées dans la dernière image, sur le bureau
    RECT *zones_changees;
    UINT taille_zones_changees;
    // Curseur tel que Desktop Duplication le décrit, à part de l'image ; mis à jour quand il bouge
    int pointeur_signale;  // au moins une mise à jour du curseur reçue depuis l'ouverture
    int pointeur_visible;
    POINT pointeur_position;  // sur le bureau
};

void fermer_capture_ecran(CaptureEcran *capture)
{
    if (!capture)
        return;
    if (capture->projetee)
        ID3D11DeviceContext_Unmap(capture->contexte, (ID3D11Resource *)capture->copie, 0);
    if (capture->copie)
        ID3D11Texture2D_Release(capture->copie);
    if (capture->duplication)
        IDXGIOutputDuplication_Release(capture->duplication);
    free(capture->zones_changees);
    if (capture->contexte)
        ID3D11DeviceContext_Release(capture->contexte);
    if (capture->peripherique)
        ID3D11Device_Release(capture->peripherique);
    free(capture);
}

CaptureEcran *ouvrir_capture_ecran(const WCHAR *nom_ecran, HRESULT *resultat)
{
    CaptureEcran *capture = calloc(1, sizeof *capture);
    IDXGIFactory1 *fabrique = NULL;
    HRESULT hr = capture ? CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fabrique) : E_OUTOFMEMORY;
    if (FAILED(hr)) {
        free(capture);
        *resultat = hr;
        return NULL;
    }

    // La duplication doit se faire sur la carte graphique à laquelle l'écran est rattaché
    hr = DXGI_ERROR_NOT_FOUND;
    IDXGIAdapter1 *adaptateur;
    for (UINT a = 0; hr == DXGI_ERROR_NOT_FOUND && IDXGIFactory1_EnumAdapters1(fabrique, a, &adaptateur) != DXGI_ERROR_NOT_FOUND; a++) {
        IDXGIOutput *sortie;
        for (UINT s = 0; hr == DXGI_ERROR_NOT_FOUND && IDXGIAdapter1_EnumOutputs(adaptateur, s, &sortie) != DXGI_ERROR_NOT_FOUND; s++) {
            DXGI_OUTPUT_DESC desc;
            IDXGIOutput_GetDesc(sortie, &desc);
            if (wcscmp(desc.DeviceName, nom_ecran) == 0) {
                RECT r = desc.DesktopCoordinates;
                Zone zone = { r.left, r.top, r.right, r.bottom };
                capture->zone = zone;
                hr = D3D11CreateDevice((IDXGIAdapter *)adaptateur, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0,
                                       D3D11_SDK_VERSION, &capture->peripherique, NULL, &capture->contexte);
                IDXGIOutput1 *sortie1 = NULL;
                if (SUCCEEDED(hr))
                    hr = IDXGIOutput_QueryInterface(sortie, &IID_IDXGIOutput1, (void **)&sortie1);
                if (SUCCEEDED(hr)) {
                    hr = IDXGIOutput1_DuplicateOutput(sortie1, (IUnknown *)capture->peripherique, &capture->duplication);
                    IDXGIOutput1_Release(sortie1);
                }
            }
            IDXGIOutput_Release(sortie);
        }
        IDXGIAdapter1_Release(adaptateur);
    }
    IDXGIFactory1_Release(fabrique);

    *resultat = hr;
    if (FAILED(hr)) {
        fermer_capture_ecran(capture);
        return NULL;
    }
    return capture;
}

// Réunion des zones que Windows signale comme changées depuis l'image précédente
static void lire_zones_changees(CaptureEcran *capture, const DXGI_OUTDUPL_FRAME_INFO *info)
{
    Zone nulle = { 0, 0, 0, 0 };
    capture->zone_modifiee = nulle;
    if (info->TotalMetadataBufferSize == 0)
        return;
    if (capture->taille_zones_changees < info->TotalMetadataBufferSize) {
        RECT *zones = realloc(capture->zones_changees, info->TotalMetadataBufferSize);
        if (!zones)
            return;
        capture->zones_changees = zones;
        capture->taille_zones_changees = info->TotalMetadataBufferSize;
    }
    UINT taille = 0;
    if (FAILED(IDXGIOutputDuplication_GetFrameDirtyRects(capture->duplication, capture->taille_zones_changees,
                                                         capture->zones_changees, &taille)))
        return;
    for (UINT i = 0; i < taille / sizeof(RECT); i++) {
        const RECT *r = &capture->zones_changees[i];
        // Les zones sont données dans le repère de l'écran
        Zone z = { r->left + capture->zone.gauche, r->top + capture->zone.haut, r->right + capture->zone.gauche,
                   r->bottom + capture->zone.haut };
        if (zone_vide(capture->zone_modifiee)) {
            capture->zone_modifiee = z;
        } else {
            capture->zone_modifiee.gauche = min(capture->zone_modifiee.gauche, z.gauche);
            capture->zone_modifiee.haut = min(capture->zone_modifiee.haut, z.haut);
            capture->zone_modifiee.droite = max(capture->zone_modifiee.droite, z.droite);
            capture->zone_modifiee.bas = max(capture->zone_modifiee.bas, z.bas);
        }
    }
}

Zone zone_modifiee(const CaptureEcran *capture)
{
    return capture->zone_modifiee;
}

int etat_pointeur(const CaptureEcran *capture, int *visible, POINT *position)
{
    *visible = capture->pointeur_visible;
    *position = capture->pointeur_position;
    return capture->pointeur_signale;
}

HRESULT attendre_image(CaptureEcran *capture, UINT delai_ms)
{
    if (capture->projetee) {
        ID3D11DeviceContext_Unmap(capture->contexte, (ID3D11Resource *)capture->copie, 0);
        capture->projetee = 0;
    }
    DXGI_OUTDUPL_FRAME_INFO info;
    IDXGIResource *ressource = NULL;
    HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(capture->duplication, delai_ms, &info, &ressource);
    if (FAILED(hr))
        return hr;
    if (info.LastMouseUpdateTime.QuadPart != 0) {
        capture->pointeur_signale = 1;
        capture->pointeur_visible = info.PointerPosition.Visible;
        capture->pointeur_position.x = info.PointerPosition.Position.x + capture->zone.gauche;
        capture->pointeur_position.y = info.PointerPosition.Position.y + capture->zone.haut;
    }

    if (info.LastPresentTime.QuadPart == 0) {
        IDXGIResource_Release(ressource);
        IDXGIOutputDuplication_ReleaseFrame(capture->duplication);
        return S_FALSE;
    }
    lire_zones_changees(capture, &info);

    ID3D11Texture2D *texture = NULL;
    hr = IDXGIResource_QueryInterface(ressource, &IID_ID3D11Texture2D, (void **)&texture);
    IDXGIResource_Release(ressource);
    if (SUCCEEDED(hr)) {
        if (!capture->copie) {
            D3D11_TEXTURE2D_DESC desc;
            ID3D11Texture2D_GetDesc(texture, &desc);
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            desc.MiscFlags = 0;
            hr = ID3D11Device_CreateTexture2D(capture->peripherique, &desc, NULL, &capture->copie);
        }
        if (SUCCEEDED(hr))
            ID3D11DeviceContext_CopyResource(capture->contexte, (ID3D11Resource *)capture->copie, (ID3D11Resource *)texture);
        ID3D11Texture2D_Release(texture);
    }
    // L'image est rendue à Windows au plus tôt : tant qu'on la garde, il ne peut pas préparer la suivante
    IDXGIOutputDuplication_ReleaseFrame(capture->duplication);
    if (FAILED(hr))
        return hr;

    hr = ID3D11DeviceContext_Map(capture->contexte, (ID3D11Resource *)capture->copie, 0, D3D11_MAP_READ, 0, &capture->carte);
    if (SUCCEEDED(hr))
        capture->projetee = 1;
    return hr;
}

void copier_image(CaptureEcran *capture, uint8_t *destination, UINT pas_destination)
{
    if (!capture->projetee)
        return;
    UINT hauteur = (UINT)(capture->zone.bas - capture->zone.haut);
    UINT octets_par_ligne = min(pas_destination, capture->carte.RowPitch);
    octets_par_ligne = min(octets_par_ligne, (UINT)(capture->zone.droite - capture->zone.gauche) * 4);
    const uint8_t *source = capture->carte.pData;
    for (UINT y = 0; y < hauteur; y++)
        memcpy(destination + (size_t)y * pas_destination, source + (size_t)y * capture->carte.RowPitch, octets_par_ligne);
}

Zone zone_capture(const CaptureEcran *capture)
{
    return capture->zone;
}
