#include "lancement_explorateur.h"

// Avant exdisp.h, qui en dépend : WIN32_LEAN_AND_MEAN retire OLE de windows.h
#include <ole2.h>

#include <exdisp.h>
#include <oleauto.h>
#include <servprov.h>
#include <shldisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <wchar.h>

int chemin_icone_partage(WCHAR chemin[MAX_PATH])
{
    DWORD taille = GetModuleFileNameW(NULL, chemin, MAX_PATH);
    WCHAR *nom = taille && taille < MAX_PATH ? wcsrchr(chemin, L'\\') : NULL;
    return nom && wcscpy_s(nom + 1, (size_t)(chemin + MAX_PATH - nom - 1), L"icone_partage.exe") == 0 &&
           GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES;
}

HRESULT lancer_par_l_explorateur(const WCHAR *quoi, const WCHAR *arguments)
{
    // Par l'objet d'automatisation de son bureau (IShellDispatch2::ShellExecute)
    HRESULT initialise = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IShellWindows *fenetres = NULL;
    IDispatch *bureau = NULL, *fond = NULL, *application = NULL;
    IServiceProvider *services = NULL;
    IShellBrowser *navigateur = NULL;
    IShellView *vue = NULL;
    IShellFolderViewDual *vue_dossier = NULL;
    IShellDispatch2 *shell = NULL;
    VARIANT vide = { .vt = VT_EMPTY };
    long poignee = 0;
    HRESULT r = CoCreateInstance(&CLSID_ShellWindows, NULL, CLSCTX_LOCAL_SERVER, &IID_IShellWindows,
                                 (void **)&fenetres);
    if (SUCCEEDED(r))
        r = fenetres->lpVtbl->FindWindowSW(fenetres, &vide, &vide, SWC_DESKTOP, &poignee, SWFO_NEEDDISPATCH, &bureau);
    // Pas de bureau de l'explorateur dans cette session
    if (r == S_FALSE || (SUCCEEDED(r) && !bureau))
        r = E_FAIL;
    if (SUCCEEDED(r))
        r = bureau->lpVtbl->QueryInterface(bureau, &IID_IServiceProvider, (void **)&services);
    if (SUCCEEDED(r))
        r = services->lpVtbl->QueryService(services, &SID_STopLevelBrowser, &IID_IShellBrowser, (void **)&navigateur);
    if (SUCCEEDED(r))
        r = navigateur->lpVtbl->QueryActiveShellView(navigateur, &vue);
    if (SUCCEEDED(r))
        r = vue->lpVtbl->GetItemObject(vue, SVGIO_BACKGROUND, &IID_IDispatch, (void **)&fond);
    if (SUCCEEDED(r))
        r = fond->lpVtbl->QueryInterface(fond, &IID_IShellFolderViewDual, (void **)&vue_dossier);
    if (SUCCEEDED(r))
        r = vue_dossier->lpVtbl->get_Application(vue_dossier, &application);
    if (SUCCEEDED(r))
        r = application->lpVtbl->QueryInterface(application, &IID_IShellDispatch2, (void **)&shell);
    if (SUCCEEDED(r)) {
        BSTR fichier = SysAllocString(quoi);
        VARIANT options = vide;
        if (arguments) {
            options.vt = VT_BSTR;
            options.bstrVal = SysAllocString(arguments);
        }
        r = shell->lpVtbl->ShellExecute(shell, fichier, options, vide, vide, vide);
        VariantClear(&options);
        SysFreeString(fichier);
    }
    IUnknown *objets[] = { (IUnknown *)shell, (IUnknown *)application, (IUnknown *)vue_dossier, (IUnknown *)fond,
                           (IUnknown *)vue, (IUnknown *)navigateur, (IUnknown *)services, (IUnknown *)bureau,
                           (IUnknown *)fenetres };
    for (size_t i = 0; i < _countof(objets); i++)
        if (objets[i])
            objets[i]->lpVtbl->Release(objets[i]);
    if (SUCCEEDED(initialise))
        CoUninitialize();
    return r;
}
