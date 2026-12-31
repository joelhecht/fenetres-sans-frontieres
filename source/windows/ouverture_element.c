#define COBJMACROS
#include "ouverture_element.h"

#include "lancement_explorateur.h"
#include "liste_bouton_windows.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <stdio.h>
#include <wchar.h>

HRESULT demander_ouverture_element(HWND fenetre, uint64_t empreinte, POINT point)
{
    WCHAR programme[MAX_PATH], arguments[128];
    if (!chemin_icone_partage(programme))
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    swprintf_s(arguments, _countof(arguments), OPTION_OUVRIR_ELEMENT L" %llu %llu %ld %ld",
               (unsigned long long)(uintptr_t)fenetre, (unsigned long long)empreinte, point.x, point.y);
    // Le programme ouvert peut passer au premier plan, comme après un clic fait ici
    AllowSetForegroundWindow(ASFW_ANY);
    return lancer_par_l_explorateur(programme, arguments);
}

// classe : type de fichier inscrit par l'application qui doit l'ouvrir, ou NULL
static int executer(const WCHAR *fichier, const WCHAR *arguments, LPITEMIDLIST objet, const WCHAR *classe, HMONITOR ecran)
{
    // Sans SEE_MASK_NOASYNC, ce processus pourrait finir avant l'ouverture
    SHELLEXECUTEINFOW e = { .cbSize = sizeof e,
                            .fMask = SEE_MASK_NOASYNC | (ecran ? SEE_MASK_HMONITOR : 0) | (objet ? SEE_MASK_IDLIST : 0) |
                                     (classe ? SEE_MASK_CLASSNAME : 0),
                            .lpFile = fichier, .lpParameters = arguments, .lpIDList = objet, .lpClass = classe,
                            .nShow = SW_SHOWNORMAL,
                            .hMonitor = ecran };
    return ShellExecuteExW(&e);
}

// Enregistré dans un fichier : Windows ouvre alors le raccourci en entier (dossier de départ, droits, application du Store)
static int ouvrir_raccourci(IShellLinkW *lien, HMONITOR ecran)
{
    WCHAR dossier[MAX_PATH], chemin[MAX_PATH];
    IPersistFile *fichier = NULL;
    if (!GetTempPathW(MAX_PATH, dossier) ||
        _snwprintf_s(chemin, MAX_PATH, _TRUNCATE, L"%lsPartage.element.%lu.lnk", dossier, GetCurrentProcessId()) < 0 ||
        FAILED(IShellLinkW_QueryInterface(lien, &IID_IPersistFile, (void **)&fichier)))
        return 0;
    int ouvert = SUCCEEDED(IPersistFile_Save(fichier, chemin, FALSE)) && executer(chemin, NULL, NULL, NULL, ecran);
    IPersistFile_Release(fichier);
    DeleteFileW(chemin);
    return ouvert;
}

static int programme_de_la_fenetre(HWND fenetre, WCHAR programme[MAX_PATH])
{
    DWORD processus = 0, taille = MAX_PATH;
    GetWindowThreadProcessId(fenetre, &processus);
    HANDLE p = processus ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus) : NULL;
    int lu = p && QueryFullProcessImageNameW(p, 0, programme, &taille);
    if (p)
        CloseHandle(p);
    return lu;
}

// Windows choisit l'écran
static int activer_application(const WCHAR *identite, const WCHAR *contexte)
{
    IApplicationActivationManager *activation = NULL;
    DWORD processus;
    if (FAILED(CoCreateInstance(&CLSID_ApplicationActivationManager, NULL, CLSCTX_LOCAL_SERVER,
                                &IID_IApplicationActivationManager, (void **)&activation)))
        return 0;
    CoAllowSetForegroundWindow((IUnknown *)activation, NULL);
    int ouvert = SUCCEEDED(IApplicationActivationManager_ActivateApplication(activation, identite, contexte, AO_NONE,
                                                                             &processus));
    IApplicationActivationManager_Release(activation);
    return ouvert;
}

// Le dossier ou le disque répond, et le fichier n'y est plus. Un réseau injoignable donne une autre erreur.
static int a_disparu(const WCHAR *chemin)
{
    if (GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES)
        return 0;
    DWORD erreur = GetLastError();
    return erreur == ERROR_FILE_NOT_FOUND || erreur == ERROR_PATH_NOT_FOUND;
}

static void retirer_des_recents(IShellItem *fichier, const WCHAR *identite)
{
    IApplicationDestinations *recents = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ApplicationDestinations, NULL, CLSCTX_INPROC_SERVER, &IID_IApplicationDestinations,
                                (void **)&recents)))
        return;
    if (SUCCEEDED(IApplicationDestinations_SetAppID(recents, identite)))
        IApplicationDestinations_RemoveDestination(recents, (IUnknown *)fichier);
    IApplicationDestinations_Release(recents);
}

// Fichier récent : ouvert par le programme du bouton, même si Windows en prend un autre d'office pour ce genre de fichier
static int ouvrir_fichier(IShellItem *fichier, HWND fenetre, const WCHAR *identite, HMONITOR ecran,
                          QuestionRetrait demander_retrait)
{
    SFGAOF attributs = 0;
    WCHAR *chemin = NULL, programme[MAX_PATH], arguments[MAX_PATH + 2], classe[256];
    LPITEMIDLIST objet = NULL;
    int ouvert = 0;
    IShellItem_GetAttributes(fichier, SFGAO_FILESYSTEM | SFGAO_FOLDER | SFGAO_STREAM, &attributs);
    int ordinaire = (attributs & SFGAO_FILESYSTEM) && (!(attributs & SFGAO_FOLDER) || (attributs & SFGAO_STREAM));
    if (ordinaire)
        IShellItem_GetDisplayName(fichier, SIGDN_FILESYSPATH, &chemin);
    if (chemin && demander_retrait && a_disparu(chemin)) {
        WCHAR *nom = NULL;
        if (SUCCEEDED(IShellItem_GetDisplayName(fichier, SIGDN_NORMALDISPLAY, &nom)) && demander_retrait(nom, ecran))
            retirer_des_recents(fichier, identite);
        CoTaskMemFree(nom);
        CoTaskMemFree(chemin);
        return 0;
    }
    if (chemin && wcschr(identite, L'!')) {
        if (classe_de_l_application(PathFindExtensionW(chemin), identite, classe, _countof(classe)))
            ouvert = executer(chemin, NULL, NULL, classe, ecran);
    } else if (chemin && programme_de_la_fenetre(fenetre, programme) &&
               autre_programme_connu(PathFindExtensionW(chemin), programme) &&
               _snwprintf_s(arguments, _countof(arguments), _TRUNCATE, L"\"%ls\"", chemin) > 0) {
        ouvert = executer(programme, arguments, NULL, NULL, ecran);
    }
    CoTaskMemFree(chemin);
    if (!ouvert && SUCCEEDED(SHGetIDListFromObject((IUnknown *)fichier, &objet))) {
        ouvert = executer(NULL, NULL, objet, NULL, ecran);
        CoTaskMemFree(objet);
    }
    return ouvert;
}

int ouvrir_element_liste(HWND fenetre, uint64_t empreinte, POINT point, QuestionRetrait demander_retrait)
{
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return 0;
    WCHAR identite[TAILLE_IDENTITE_APPLICATION];
    IUnknown *element = NULL;
    IShellLinkW *lien = NULL;
    IShellItem *fichier = NULL;
    int ouvert = 0;
    HMONITOR ecran = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    if (IsWindow(fenetre) && identite_du_bouton(fenetre, identite, (int)_countof(identite)))
        element = trouver_element_liste(identite, empreinte);
    if (element && SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellLinkW, (void **)&lien))) {
        WCHAR contexte[2048];
        ouvert = contexte_d_activation(element, contexte, _countof(contexte)) ? activer_application(identite, contexte)
                                                                              : ouvrir_raccourci(lien, ecran);
        IShellLinkW_Release(lien);
    } else if (element && SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&fichier))) {
        ouvert = ouvrir_fichier(fichier, fenetre, identite, ecran, demander_retrait);
        IShellItem_Release(fichier);
    }
    if (element)
        IUnknown_Release(element);
    CoUninitialize();
    return ouvert;
}
