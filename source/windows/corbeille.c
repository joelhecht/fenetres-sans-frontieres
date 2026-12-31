#define COBJMACROS
#include "corbeille.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <stdio.h>
#include <wchar.h>

// --- Suivi de l'opération : Windows y dit, juste avant d'effacer, si l'élément ira à la corbeille

static HRESULT STDMETHODCALLTYPE suivi_interroger(IFileOperationProgressSink *s, REFIID iid, void **objet)
{
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IFileOperationProgressSink)) {
        *objet = NULL;
        return E_NOINTERFACE;
    }
    *objet = s;
    return S_OK;
}

// Sans état, et vivant autant que le programme : rien à compter
static ULONG STDMETHODCALLTYPE suivi_compter(IFileOperationProgressSink *s)
{
    (void)s;
    return 1;
}

static HRESULT STDMETHODCALLTYPE suivi_rien(IFileOperationProgressSink *s)
{
    (void)s;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_fin(IFileOperationProgressSink *s, HRESULT r)
{
    (void)s, (void)r;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_avant_renommage(IFileOperationProgressSink *s, DWORD f, IShellItem *i, LPCWSTR n)
{
    (void)s, (void)f, (void)i, (void)n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_apres_renommage(IFileOperationProgressSink *s, DWORD f, IShellItem *i, LPCWSTR n,
                                                       HRESULT r, IShellItem *nouveau)
{
    (void)s, (void)f, (void)i, (void)n, (void)r, (void)nouveau;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_avant_copie(IFileOperationProgressSink *s, DWORD f, IShellItem *i, IShellItem *d,
                                                   LPCWSTR n)
{
    (void)s, (void)f, (void)i, (void)d, (void)n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_apres_copie(IFileOperationProgressSink *s, DWORD f, IShellItem *i, IShellItem *d,
                                                   LPCWSTR n, HRESULT r, IShellItem *nouveau)
{
    (void)s, (void)f, (void)i, (void)d, (void)n, (void)r, (void)nouveau;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_avant_effacement(IFileOperationProgressSink *s, DWORD f, IShellItem *i)
{
    (void)s, (void)i;
    // Sans ce drapeau, l'élément serait effacé pour de bon : tout est abandonné
    return f & TSF_DELETE_RECYCLE_IF_POSSIBLE ? S_OK : E_ABORT;
}

static HRESULT STDMETHODCALLTYPE suivi_apres_effacement(IFileOperationProgressSink *s, DWORD f, IShellItem *i,
                                                        HRESULT r, IShellItem *nouveau)
{
    (void)s, (void)f, (void)i;
    if (SUCCEEDED(r) && !nouveau)
        printf("Corbeille : ATTENTION, Windows dit avoir effacé un élément sans le mettre à la corbeille\n");
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_avant_creation(IFileOperationProgressSink *s, DWORD f, IShellItem *d, LPCWSTR n)
{
    (void)s, (void)f, (void)d, (void)n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_apres_creation(IFileOperationProgressSink *s, DWORD f, IShellItem *d, LPCWSTR n,
                                                      LPCWSTR modele, DWORD attributs, HRESULT r, IShellItem *nouveau)
{
    (void)s, (void)f, (void)d, (void)n, (void)modele, (void)attributs, (void)r, (void)nouveau;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE suivi_avancement(IFileOperationProgressSink *s, UINT total, UINT fait)
{
    (void)s, (void)total, (void)fait;
    return S_OK;
}

static const IFileOperationProgressSinkVtbl TABLE_SUIVI = {
    .QueryInterface = suivi_interroger, .AddRef = suivi_compter, .Release = suivi_compter,
    .StartOperations = suivi_rien, .FinishOperations = suivi_fin,
    .PreRenameItem = suivi_avant_renommage, .PostRenameItem = suivi_apres_renommage,
    .PreMoveItem = suivi_avant_copie, .PostMoveItem = suivi_apres_copie,
    .PreCopyItem = suivi_avant_copie, .PostCopyItem = suivi_apres_copie,
    .PreDeleteItem = suivi_avant_effacement, .PostDeleteItem = suivi_apres_effacement,
    .PreNewItem = suivi_avant_creation, .PostNewItem = suivi_apres_creation,
    .UpdateProgress = suivi_avancement, .ResetTimer = suivi_rien, .PauseTimer = suivi_rien, .ResumeTimer = suivi_rien,
};
static IFileOperationProgressSink suivi = { (IFileOperationProgressSinkVtbl *)&TABLE_SUIVI };

// --- Corbeille

// Réglages de l'utilisateur pour la corbeille de ce disque. Un élément trop gros pour elle serait effacé pour de bon.
static int corbeille_permise(const WCHAR *chemin, uint64_t taille)
{
    WCHAR point[MAX_PATH], volume[64], cle[200];
    if (!GetVolumePathNameW(chemin, point, MAX_PATH) || !GetVolumeNameForVolumeMountPointW(point, volume, 64))
        return 0;  // disque du réseau : il n'a pas de corbeille
    WCHAR *debut = wcschr(volume, L'{'), *fin = wcschr(volume, L'}');
    if (!debut || !fin)
        return 0;
    fin[1] = 0;
    swprintf(cle, 200, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\%ls", debut);
    DWORD sans_corbeille = 0, maximum_mo = 0, occupe = sizeof(DWORD);
    if (!RegGetValueW(HKEY_CURRENT_USER, cle, L"NukeOnDelete", RRF_RT_REG_DWORD, NULL, &sans_corbeille, &occupe) &&
        sans_corbeille)
        return 0;
    occupe = sizeof(DWORD);
    if (!RegGetValueW(HKEY_CURRENT_USER, cle, L"MaxCapacity", RRF_RT_REG_DWORD, NULL, &maximum_mo, &occupe))
        return taille < (uint64_t)maximum_mo * 1024 * 1024;
    // Jamais servie sur ce disque : Windows lui donnera au moins 5 % de sa taille
    ULARGE_INTEGER disque;
    return GetDiskFreeSpaceExW(point, NULL, &disque, NULL) && taille < disque.QuadPart / 20;
}

static DWORD WINAPI jeter(LPVOID parametre)
{
    const WCHAR *chemin = parametre;
    HRESULT r = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(r))
        return 0;
    IFileOperation *operation = NULL;
    IShellItem *element = NULL;
    BOOL abandon = FALSE;
    r = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL, &IID_IFileOperation, (void **)&operation);
    if (SUCCEEDED(r))
        r = IFileOperation_SetOperationFlags(operation,
                                             FOF_NO_UI | FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE);
    if (SUCCEEDED(r))
        r = SHCreateItemFromParsingName(chemin, NULL, &IID_IShellItem, (void **)&element);
    if (SUCCEEDED(r))
        r = IFileOperation_DeleteItem(operation, element, &suivi);
    if (SUCCEEDED(r))
        r = IFileOperation_PerformOperations(operation);
    if (SUCCEEDED(r))
        r = IFileOperation_GetAnyOperationsAborted(operation, &abandon);
    if (element)
        IShellItem_Release(element);
    if (operation)
        IFileOperation_Release(operation);
    CoUninitialize();
    if (FAILED(r) || abandon)
        printf("Corbeille : « %ls » pas pris (0x%08lx%s)\n", chemin, (unsigned long)r, abandon ? ", abandonné" : "");
    return SUCCEEDED(r) && !abandon;
}

int mettre_a_la_corbeille(const WCHAR *chemin, uint64_t taille)
{
    if (!corbeille_permise(chemin, taille)) {
        printf("Corbeille : « %ls » pas pris, elle est absente de ce disque, désactivée ou trop petite\n", chemin);
        return 0;
    }
    // Dans son propre fil : l'opération traite des messages en attendant,
    // et l'appelant ne doit pas en recevoir au milieu de son travail
    DWORD bon = 0;
    HANDLE fil = CreateThread(NULL, 0, jeter, (LPVOID)chemin, 0, NULL);
    if (!fil)
        return 0;
    WaitForSingleObject(fil, INFINITE);
    GetExitCodeThread(fil, &bon);
    CloseHandle(fil);
    return bon && GetFileAttributesW(chemin) == INVALID_FILE_ATTRIBUTES;
}
