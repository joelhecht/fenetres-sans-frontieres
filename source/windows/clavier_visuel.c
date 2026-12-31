#include "clavier_visuel.h"

#include <windows.h>
#include <objbase.h>

// ITipInvocation, sans déclaration publique
static const CLSID CLSID_CLAVIER_VISUEL = { 0x4ce576fa, 0x83dc, 0x4f88,
                                            { 0x95, 0x1c, 0x9d, 0x07, 0x82, 0xb4, 0xe3, 0x76 } };
static const IID IID_BASCULE_CLAVIER = { 0x37c994e7, 0x432b, 0x4834,
                                         { 0xa2, 0xf7, 0xdc, 0xe1, 0xf1, 0x3b, 0x83, 0x4b } };
typedef struct BasculeClavier BasculeClavier;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(BasculeClavier *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(BasculeClavier *);
    ULONG(STDMETHODCALLTYPE *Release)(BasculeClavier *);
    HRESULT(STDMETHODCALLTYPE *Toggle)(BasculeClavier *, HWND);
} FonctionsBascule;
struct BasculeClavier {
    const FonctionsBascule *lpVtbl;
};

int basculer_clavier_visuel(void)
{
    BasculeClavier *bascule = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_CLAVIER_VISUEL, NULL, CLSCTX_INPROC_HANDLER | CLSCTX_LOCAL_SERVER,
                                  &IID_BASCULE_CLAVIER, (void **)&bascule);
    if (SUCCEEDED(hr)) {
        hr = bascule->lpVtbl->Toggle(bascule, GetDesktopWindow());
        bascule->lpVtbl->Release(bascule);
    }
    return SUCCEEDED(hr);
}
