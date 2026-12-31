#define COBJMACROS
#include "liste_bouton_windows.h"

#include "fenetres_windows.h"

#include <appmodel.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wincodec.h>
// Les clés de propriétés sont définies ici, une fois leurs types connus
#include <initguid.h>
#include <propkey.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Interface non documentée, celle dont se sert la barre des tâches (sonde_liste_bouton). Les moyens documentés ne disent
// rien des programmes qui n'ont pas posé d'identité sur leurs fenêtres, comme Directory Opus.
typedef struct Resolveur Resolveur;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(Resolveur *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(Resolveur *);
    ULONG(STDMETHODCALLTYPE *Release)(Resolveur *);
    HRESULT(STDMETHODCALLTYPE *PourRaccourci)(Resolveur *, IShellItem *, LPWSTR *);
    HRESULT(STDMETHODCALLTYPE *PourObjetRaccourci)(Resolveur *, IUnknown *, LPWSTR *);
    HRESULT(STDMETHODCALLTYPE *PourFenetre)(Resolveur *, HWND, LPWSTR *, BOOL *, BOOL *, BOOL *);
} ResolveurVtbl;
struct Resolveur {
    const ResolveurVtbl *lpVtbl;
};
static const GUID CLSID_RESOLVEUR = { 0x660b90c8, 0x73a9, 0x4b58, { 0x8c, 0xae, 0x35, 0x5b, 0x7f, 0x55, 0x34, 0x1b } };
static const GUID IID_RESOLVEUR = { 0xde25675a, 0x72de, 0x44b4, { 0x93, 0x73, 0x05, 0x17, 0x04, 0x50, 0xc1, 0x40 } };

int identite_du_bouton(HWND fenetre, WCHAR *identite, int taille)
{
    Resolveur *resolveur = NULL;
    LPWSTR texte = NULL;
    BOOL epinglage = 0, explicite = 0, raccourci = 0;
    identite[0] = 0;
    if (SUCCEEDED(CoCreateInstance(&CLSID_RESOLVEUR, NULL, CLSCTX_INPROC_SERVER, &IID_RESOLVEUR, (void **)&resolveur))) {
        if (SUCCEEDED(resolveur->lpVtbl->PourFenetre(resolveur, fenetre, &texte, &epinglage, &explicite, &raccourci)) &&
            texte) {
            if (wcslen(texte) < (size_t)taille)
                wcscpy_s(identite, taille, texte);
            CoTaskMemFree(texte);
        }
        resolveur->lpVtbl->Release(resolveur);
    }
    return identite[0] || (lire_application_fenetre(fenetre, identite, (size_t)taille) && identite[0]);
}

// --- Fichiers où Windows garde les listes, nommés d'après l'identité d'application

static uint64_t empreinte_identite(const WCHAR *identite)
{
    WCHAR majuscules[TAILLE_IDENTITE_APPLICATION];
    if (wcscpy_s(majuscules, _countof(majuscules), identite))
        return 0;
    CharUpperW(majuscules);
    const uint8_t *octets = (const uint8_t *)majuscules;
    size_t n = wcslen(majuscules) * sizeof(WCHAR);
    uint64_t somme = ~0ull;
    for (size_t i = 0; i < n; i++) {
        somme ^= octets[i];
        for (int b = 0; b < 8; b++)
            somme = (somme >> 1) ^ ((somme & 1) ? 0x92C64265D32139A4ull : 0);
    }
    return somme;
}

static int chemin_liste(const WCHAR *identite, const WCHAR *genre, WCHAR *chemin, size_t taille)
{
    WCHAR *recents = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_Recent, 0, NULL, &recents)))
        return 0;
    int n = _snwprintf_s(chemin, taille, _TRUNCATE, L"%ls\\%lsDestinations\\%llx.%lsDestinations-ms", recents, genre,
                         (unsigned long long)empreinte_identite(identite), genre);
    CoTaskMemFree(recents);
    return n > 0;
}

uint64_t marque_liste_bouton(const WCHAR *identite)
{
    static const WCHAR *const GENRES[] = { L"Custom", L"Automatic" };
    uint64_t marque = 0;
    for (int i = 0; i < 2; i++) {
        WCHAR chemin[MAX_PATH];
        WIN32_FILE_ATTRIBUTE_DATA infos;
        if (chemin_liste(identite, GENRES[i], chemin, _countof(chemin)) &&
            GetFileAttributesExW(chemin, GetFileExInfoStandard, &infos))
            marque = marque * 1099511628211u +
                     ((uint64_t)infos.ftLastWriteTime.dwHighDateTime << 32 | infos.ftLastWriteTime.dwLowDateTime);
    }
    return marque;
}

static IStream *ouvrir_liste_du_programme(const WCHAR *identite)
{
    WCHAR chemin[MAX_PATH];
    if (!chemin_liste(identite, L"Custom", chemin, _countof(chemin)))
        return NULL;
    HANDLE f = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    // Lue d'un coup : l'Explorateur peut la remplacer pendant ce temps
    DWORD taille = GetFileSize(f, NULL), lus = 0;
    uint8_t *octets = taille && taille < 16u << 20 ? malloc(taille) : NULL;
    IStream *flux = NULL;
    if (octets && ReadFile(f, octets, taille, &lus, NULL) && lus == taille)
        flux = SHCreateMemStream(octets, taille);
    free(octets);
    CloseHandle(f);
    return flux;
}

// --- Éléments

static void en_utf8(const WCHAR *texte, char *sortie, size_t taille)
{
    titre_en_utf8(texte, sortie, taille);
}

// Propriété de l'élément en texte, quel que soit son type ; 0 si elle est absente ou vide
static int propriete_texte(IUnknown *element, const PROPERTYKEY *cle, WCHAR *texte, UINT taille)
{
    IPropertyStore *proprietes = NULL;
    texte[0] = 0;
    if (FAILED(IUnknown_QueryInterface(element, &IID_IPropertyStore, (void **)&proprietes)))
        return 0;
    PROPVARIANT valeur;
    PropVariantInit(&valeur);
    if (SUCCEEDED(IPropertyStore_GetValue(proprietes, cle, &valeur)) && valeur.vt != VT_EMPTY)
        PropVariantToString(&valeur, texte, taille);  // coupé s'il est trop long
    PropVariantClear(&valeur);
    IPropertyStore_Release(proprietes);
    return texte[0] != 0;
}

int contexte_d_activation(IUnknown *element, WCHAR *contexte, UINT taille)
{
    PROPERTYKEY cle;
    contexte[0] = 0;
    return SUCCEEDED(PSGetPropertyKeyFromName(L"System.AppUserModel.ActivationContext", &cle)) &&
           propriete_texte(element, &cle, contexte, taille);
}

// --- Applications en paquet (Microsoft Store) : identité « famille!application »

static int famille_du_paquet(const WCHAR *identite, WCHAR *famille, size_t taille)
{
    const WCHAR *fin = wcschr(identite, L'!');
    return fin && wcsncpy_s(famille, taille, identite, (size_t)(fin - identite)) == 0;
}

// Nom complet de la version installée
static int nom_du_paquet(const WCHAR *identite, WCHAR *complet, size_t taille)
{
    WCHAR famille[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1], *noms[4], tampon[4 * (PACKAGE_FULL_NAME_MAX_LENGTH + 1)];
    UINT32 nombre = _countof(noms), longueur = _countof(tampon);
    return famille_du_paquet(identite, famille, _countof(famille)) &&
           GetPackagesByPackageFamily(famille, &nombre, noms, &longueur, tampon) == ERROR_SUCCESS && nombre &&
           wcscpy_s(complet, taille, noms[0]) == 0;
}

static int barre_claire(void)
{
    DWORD clair = 0, taille = sizeof clair;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &clair, &taille);
    return clair != 0;
}

// Remplace longueur caractères du chemin, à cette place, si le fichier obtenu existe
static void prendre_variante(WCHAR *chemin, UINT taille, const WCHAR *place, size_t longueur, const WCHAR *voulue)
{
    WCHAR variante[1024];
    if (_snwprintf_s(variante, _countof(variante), _TRUNCATE, L"%.*ls%ls%ls", (int)(place - chemin), chemin, voulue,
                     place + longueur) > 0 &&
        GetFileAttributesW(variante) != INVALID_FILE_ATTRIBUTES && wcslen(variante) < taille)
        wcscpy_s(chemin, taille, variante);
}

// Image d'un paquet. Windows donne la variante du thème des applications, alors que la barre des tâches et ses listes
// suivent celui du système ; et souvent la plus grande, dont les traits fins se perdent une fois réduite.
static int image_du_paquet(const WCHAR *ressource, WCHAR *chemin, UINT taille)
{
    static const WCHAR *const THEMES[] = { L"theme-dark", L"theme-light" };
    static const WCHAR MARQUE_TAILLE[] = L"targetsize-";
    if (FAILED(SHLoadIndirectString(ressource, chemin, taille, NULL)))
        return 0;
    int claire = barre_claire();
    const WCHAR *place = wcsstr(chemin, THEMES[!claire]);
    if (place)
        prendre_variante(chemin, taille, place, wcslen(THEMES[!claire]), THEMES[claire]);
    place = wcsstr(chemin, MARQUE_TAILLE);
    if (place) {
        WCHAR voulue[32];
        size_t longueur = _countof(MARQUE_TAILLE) - 1;
        swprintf_s(voulue, _countof(voulue), L"%ls%d", MARQUE_TAILLE, COTE_ICONE_LISTE);
        prendre_variante(chemin, taille, place, longueur + wcsspn(place + longueur, L"0123456789"), voulue);
    }
    return 1;
}

// Fichier désigné par une adresse d'icône : chemin ordinaire, ms-appx (dans le paquet) ou ms-appdata (données du paquet)
static int fichier_du_logo(const WCHAR *identite, const WCHAR *adresse, WCHAR *chemin, UINT taille)
{
    static const WCHAR PAQUET[] = L"ms-appx:///", DONNEES[] = L"ms-appdata:///local/";
    WCHAR nom[PACKAGE_FULL_NAME_MAX_LENGTH + 1];
    if (_wcsnicmp(adresse, PAQUET, _countof(PAQUET) - 1) == 0) {
        // Windows choisit la variante du fichier selon l'échelle et le thème
        WCHAR ressource[1024];
        return nom_du_paquet(identite, nom, _countof(nom)) &&
               _snwprintf_s(ressource, _countof(ressource), _TRUNCATE, L"@{%ls?ms-resource://%.*ls/Files/%ls}", nom,
                            (int)wcscspn(nom, L"_"), nom, adresse + _countof(PAQUET) - 1) > 0 &&
               image_du_paquet(ressource, chemin, taille);
    }
    if (_wcsnicmp(adresse, DONNEES, _countof(DONNEES) - 1) == 0) {
        WCHAR *locales = NULL;
        int n = -1;
        if (famille_du_paquet(identite, nom, _countof(nom)) &&
            SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &locales)))
            n = _snwprintf_s(chemin, taille, _TRUNCATE, L"%ls\\Packages\\%ls\\LocalState\\%ls", locales, nom,
                             adresse + _countof(DONNEES) - 1);
        CoTaskMemFree(locales);
        for (WCHAR *c = chemin; n > 0 && *c; c++)
            if (*c == L'/')
                *c = L'\\';
        return n > 0;
    }
    return ExpandEnvironmentStringsW(adresse, chemin, taille) - 1 < taille;
}

static int lire_image(const WCHAR *chemin, uint8_t *pixels)
{
    IWICImagingFactory *fabrique = NULL;
    IWICBitmapDecoder *decodeur = NULL;
    IWICBitmapFrameDecode *image = NULL;
    IWICBitmapScaler *reduction = NULL;
    IWICFormatConverter *conversion = NULL;
    int lue = SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory,
                                         (void **)&fabrique)) &&
              SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(fabrique, chemin, NULL, GENERIC_READ,
                                                                     WICDecodeMetadataCacheOnDemand, &decodeur)) &&
              SUCCEEDED(IWICBitmapDecoder_GetFrame(decodeur, 0, &image)) &&
              SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(fabrique, &reduction)) &&
              SUCCEEDED(IWICBitmapScaler_Initialize(reduction, (IWICBitmapSource *)image, COTE_ICONE_LISTE,
                                                    COTE_ICONE_LISTE, WICBitmapInterpolationModeFant)) &&
              SUCCEEDED(IWICImagingFactory_CreateFormatConverter(fabrique, &conversion)) &&
              SUCCEEDED(IWICFormatConverter_Initialize(conversion, (IWICBitmapSource *)reduction,
                                                       &GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, NULL, 0,
                                                       WICBitmapPaletteTypeCustom)) &&
              SUCCEEDED(IWICFormatConverter_CopyPixels(conversion, NULL, COTE_ICONE_LISTE * 4, TAILLE_ICONE_LISTE, pixels));
    if (conversion)
        IWICFormatConverter_Release(conversion);
    if (reduction)
        IWICBitmapScaler_Release(reduction);
    if (image)
        IWICBitmapFrameDecode_Release(image);
    if (decodeur)
        IWICBitmapDecoder_Release(decodeur);
    if (fabrique)
        IWICImagingFactory_Release(fabrique);
    return lue;
}

int classe_de_l_application(const WCHAR *extension, const WCHAR *identite, WCHAR *classe, DWORD taille)
{
    static const struct {
        HKEY racine;
        const WCHAR *format;
    } LISTES[] = {
        { HKEY_CLASSES_ROOT, L"%ls\\OpenWithProgids" },
        { HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\%ls\\OpenWithProgids" },
    };
    int trouvee = 0;
    for (size_t l = 0; l < _countof(LISTES) && extension[0] && !trouvee; l++) {
        WCHAR chemin[MAX_PATH * 2];
        HKEY cle;
        if (_snwprintf_s(chemin, _countof(chemin), _TRUNCATE, LISTES[l].format, extension) < 0 ||
            RegOpenKeyExW(LISTES[l].racine, chemin, 0, KEY_QUERY_VALUE, &cle) != ERROR_SUCCESS)
            continue;
        LSTATUS lu = ERROR_SUCCESS;
        for (DWORD i = 0; lu != ERROR_NO_MORE_ITEMS && !trouvee; i++) {
            WCHAR application[TAILLE_IDENTITE_APPLICATION];
            DWORD longueur = taille, octets = sizeof application;
            lu = RegEnumValueW(cle, i, classe, &longueur, NULL, NULL, NULL, NULL);
            trouvee = lu == ERROR_SUCCESS && classe[0] &&
                      _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\Application", classe) > 0 &&
                      RegGetValueW(HKEY_CLASSES_ROOT, chemin, L"AppUserModelID", RRF_RT_REG_SZ, NULL, application,
                                   &octets) == ERROR_SUCCESS &&
                      _wcsicmp(application, identite) == 0;
        }
        RegCloseKey(cle);
    }
    return trouvee;
}

int autre_programme_connu(const WCHAR *extension, const WCHAR *programme)
{
    WCHAR habituel[MAX_PATH];
    DWORD taille = _countof(habituel);
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, extension, NULL, habituel, &taille)) &&
        _wcsicmp(habituel, programme) == 0)
        return 0;
    IEnumAssocHandlers *liste = NULL;
    IAssocHandler *un = NULL;
    int connu = 0;
    if (FAILED(SHAssocEnumHandlers(extension, ASSOC_FILTER_NONE, &liste)))
        return 0;
    while (!connu && IEnumAssocHandlers_Next(liste, 1, &un, NULL) == S_OK) {
        WCHAR *nom = NULL;
        connu = SUCCEEDED(IAssocHandler_GetName(un, &nom)) && nom && _wcsicmp(nom, programme) == 0;
        CoTaskMemFree(nom);
        IAssocHandler_Release(un);
    }
    IEnumAssocHandlers_Release(liste);
    return connu;
}

static int lire_fichier_icone(const WCHAR *chemin, uint8_t *pixels)
{
    // Icône, seule ou dans un programme : à la taille voulue ; sinon une image
    HICON icone = NULL;
    UINT n = PrivateExtractIconsW(chemin, 0, COTE_ICONE_LISTE, COTE_ICONE_LISTE, &icone, NULL, 1, 0);
    if (n == 0 || n == UINT_MAX || !icone)
        return lire_image(chemin, pixels);
    int lue = pixels_de_l_icone(icone, COTE_ICONE_LISTE, pixels);
    DestroyIcon(icone);
    return lue;
}

// Fichier récent d'une application du Store : l'icône qu'elle donne à ses fichiers, et non celle du programme habituel
static int icone_de_la_classe(const WCHAR *identite, IUnknown *element, uint8_t *pixels)
{
    IShellItem *fichier = NULL;
    WCHAR *chemin = NULL, classe[256], cle[300], adresse[1024], image[1024];
    DWORD octets = sizeof adresse;
    if (!wcschr(identite, L'!') || FAILED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&fichier)))
        return 0;
    int lue = SUCCEEDED(IShellItem_GetDisplayName(fichier, SIGDN_FILESYSPATH, &chemin)) &&
              classe_de_l_application(PathFindExtensionW(chemin), identite, classe, _countof(classe)) &&
              _snwprintf_s(cle, _countof(cle), _TRUNCATE, L"%ls\\DefaultIcon", classe) > 0 &&
              RegGetValueW(HKEY_CLASSES_ROOT, cle, NULL, RRF_RT_REG_SZ, NULL, adresse, &octets) == ERROR_SUCCESS &&
              image_du_paquet(adresse, image, _countof(image)) && lire_fichier_icone(image, pixels);
    CoTaskMemFree(chemin);
    IShellItem_Release(fichier);
    return lue;
}

// Image que le programme désigne par une propriété, au lieu de l'icône du raccourci (Terminal, applications du Store)
static int logo_de(const WCHAR *identite, IUnknown *element, uint8_t *pixels)
{
    PROPERTYKEY cle;
    WCHAR adresse[1024], chemin[1024];
    if (FAILED(PSGetPropertyKeyFromName(L"System.AppUserModel.DestListLogoUri", &cle)) ||
        !propriete_texte(element, &cle, adresse, _countof(adresse)) ||
        !fichier_du_logo(identite, adresse, chemin, _countof(chemin)))
        return 0;
    return lire_fichier_icone(chemin, pixels);
}

// IExtractIconW, dont la déclaration de Windows oublie en C les trois fonctions d'IUnknown
typedef struct Extraction Extraction;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(Extraction *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(Extraction *);
    ULONG(STDMETHODCALLTYPE *Release)(Extraction *);
    HRESULT(STDMETHODCALLTYPE *GetIconLocation)(Extraction *, UINT, PWSTR, UINT, int *, UINT *);
    HRESULT(STDMETHODCALLTYPE *Extract)(Extraction *, PCWSTR, UINT, HICON *, HICON *, UINT);
} ExtractionVtbl;
struct Extraction {
    const ExtractionVtbl *lpVtbl;
};

static int icone_de(const WCHAR *identite, IUnknown *element, uint8_t *pixels)
{
    if (logo_de(identite, element, pixels) || icone_de_la_classe(identite, element, pixels))
        return 1;
    HICON icone = NULL;
    Extraction *extraction = NULL;
    WCHAR chemin[MAX_PATH] = L"";
    int rang = 0;
    UINT options = 0;
    // Icône choisie par le programme pour sa tâche
    IShellLinkW *lien = NULL;
    if (SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellLinkW, (void **)&lien))) {
        WCHAR developpe[MAX_PATH];
        if (SUCCEEDED(IShellLinkW_GetIconLocation(lien, chemin, MAX_PATH, &rang)) && chemin[0] &&
            ExpandEnvironmentStringsW(chemin, developpe, MAX_PATH))
            PrivateExtractIconsW(developpe, rang, COTE_ICONE_LISTE, COTE_ICONE_LISTE, &icone, NULL, 1, 0);
        if (!icone && SUCCEEDED(IShellLinkW_QueryInterface(lien, &IID_IExtractIconW, (void **)&extraction))) {
            if (extraction->lpVtbl->GetIconLocation(extraction, 0, chemin, MAX_PATH, &rang, &options) == S_OK &&
                extraction->lpVtbl->Extract(extraction, chemin, (UINT)rang, &icone, NULL,
                                            MAKELONG(COTE_ICONE_LISTE, 16)) != S_OK)
                PrivateExtractIconsW(chemin, rang, COTE_ICONE_LISTE, COTE_ICONE_LISTE, &icone, NULL, 1, 0);
            extraction->lpVtbl->Release(extraction);
        }
        IShellLinkW_Release(lien);
    } else {
        // Fichier ou dossier : son icône ordinaire, d'après son seul nom si le fichier n'est pas joignable
        IShellItem *fichier = NULL;
        WCHAR *nom = NULL;
        SHFILEINFOW info = { 0 };
        if (SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&fichier))) {
            SFGAOF attributs = 0;
            IShellItem_GetAttributes(fichier, SFGAO_FOLDER | SFGAO_STREAM, &attributs);
            int dossier = (attributs & SFGAO_FOLDER) && !(attributs & SFGAO_STREAM);
            if (SUCCEEDED(IShellItem_GetDisplayName(fichier, SIGDN_DESKTOPABSOLUTEPARSING, &nom)) &&
                SHGetFileInfoW(nom, dossier ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof info,
                               SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES))
                icone = info.hIcon;
            CoTaskMemFree(nom);
            IShellItem_Release(fichier);
        }
    }
    int lue = icone && pixels_de_l_icone(icone, COTE_ICONE_LISTE, pixels);
    if (icone)
        DestroyIcon(icone);
    return lue;
}

// Nom montré par Windows ; *separateur pour un séparateur de tâches
static void titre_de(IUnknown *element, WCHAR *titre, int taille, int *separateur)
{
    WCHAR oui[8];
    // Un booléen vrai s'écrit -1 ou 1 selon le type rangé
    *separateur = propriete_texte(element, &PKEY_AppUserModel_IsDestListSeparator, oui, _countof(oui)) && wcscmp(oui, L"0");
    propriete_texte(element, &PKEY_Title, titre, (UINT)taille);
    if (titre[0] == L'@') {
        WCHAR texte[TAILLE_MAX_TITRE_ELEMENT];
        if (SUCCEEDED(SHLoadIndirectString(titre, texte, _countof(texte), NULL)))
            wcsncpy_s(titre, taille, texte, _TRUNCATE);
    }
    if (titre[0] || *separateur)
        return;
    // Sans titre : le nom du fichier ou du dossier désigné
    IShellLinkW *lien = NULL;
    IShellItem *fichier = NULL;
    WCHAR *nom = NULL;
    if (SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellLinkW, (void **)&lien))) {
        PIDLIST_ABSOLUTE cible = NULL;
        if (IShellLinkW_GetIDList(lien, &cible) == S_OK && cible)
            SHGetNameFromIDList(cible, SIGDN_NORMALDISPLAY, &nom);
        CoTaskMemFree(cible);
        IShellLinkW_Release(lien);
    } else if (SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&fichier))) {
        IShellItem_GetDisplayName(fichier, SIGDN_NORMALDISPLAY, &nom);
        IShellItem_Release(fichier);
    }
    if (nom)
        wcsncpy_s(titre, taille, nom, _TRUNCATE);
    CoTaskMemFree(nom);
}

static uint64_t ajouter_a_l_empreinte(uint64_t empreinte, const WCHAR *texte)
{
    // Zéro final compris : deux textes ne se confondent pas avec leur réunion
    const uint8_t *octets = (const uint8_t *)texte;
    for (size_t i = 0; i < (wcslen(texte) + 1) * sizeof(WCHAR); i++)
        empreinte = (empreinte ^ octets[i]) * 1099511628211u;
    return empreinte;
}

// Titre et cible de l'élément ; jamais 0
static uint64_t empreinte_de(IUnknown *element, const WCHAR *titre)
{
    uint64_t e = ajouter_a_l_empreinte(14695981039346656037u, titre);
    IShellLinkW *lien = NULL;
    IShellItem *fichier = NULL;
    WCHAR *nom = NULL;
    if (SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellLinkW, (void **)&lien))) {
        WCHAR texte[INFOTIPSIZE] = L"";
        PIDLIST_ABSOLUTE cible = NULL;
        IShellLinkW_GetPath(lien, texte, (int)_countof(texte), NULL, SLGP_RAWPATH);
        e = ajouter_a_l_empreinte(e, texte);
        texte[0] = 0;
        IShellLinkW_GetArguments(lien, texte, (int)_countof(texte));
        e = ajouter_a_l_empreinte(e, texte);
        if (IShellLinkW_GetIDList(lien, &cible) == S_OK && cible)
            SHGetNameFromIDList(cible, SIGDN_DESKTOPABSOLUTEPARSING, &nom);
        CoTaskMemFree(cible);
        IShellLinkW_Release(lien);
        if (contexte_d_activation(element, texte, _countof(texte)))
            e = ajouter_a_l_empreinte(e, texte);
    } else if (SUCCEEDED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&fichier))) {
        IShellItem_GetDisplayName(fichier, SIGDN_DESKTOPABSOLUTEPARSING, &nom);
        IShellItem_Release(fichier);
    }
    if (nom)
        e = ajouter_a_l_empreinte(e, nom);
    CoTaskMemFree(nom);
    return e ? e : 1;
}

typedef struct {
    const WCHAR *identite;
    WCHAR programme[MAX_PATH];  // vide s'il n'est pas connu
    ListeBouton *liste;
    uint64_t empreintes[MAX_ELEMENTS_LISTE], empreintes_taches[MAX_TACHES_LISTE];
    uint64_t cherchee;  // 0 : liste à relever ; sinon, élément à trouver, sans relever les icônes
    IUnknown *trouve;
    ElementListe taches[MAX_TACHES_LISTE];  // montrées après les fichiers, quel que soit leur rang dans le fichier
    int nb_taches;
    int taches_seules;  // le programme n'a composé aucune rubrique de fichiers
} Releve;

// Windows donne l'icône du programme à un fichier récent qu'il sait ouvrir sans en être le programme habituel
static int a_l_icone_du_programme(const Releve *r, IUnknown *element)
{
    IShellItem *fichier = NULL;
    WCHAR *chemin = NULL;
    if (!r->programme[0] || FAILED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&fichier)))
        return 0;
    int oui = SUCCEEDED(IShellItem_GetDisplayName(fichier, SIGDN_FILESYSPATH, &chemin)) &&
              PathFindExtensionW(chemin)[0] && autre_programme_connu(PathFindExtensionW(chemin), r->programme);
    CoTaskMemFree(chemin);
    IShellItem_Release(fichier);
    return oui;
}

static void ajouter_element(Releve *r, uint8_t genre, const WCHAR *categorie, IUnknown *element)
{
    WCHAR titre[TAILLE_MAX_TITRE_ELEMENT];
    int separateur;
    int place = genre == ELEMENT_TACHE ? r->nb_taches < MAX_TACHES_LISTE - 2 : r->liste->nb_elements < MAX_FICHIERS_LISTE;
    if (!place)
        return;
    titre_de(element, titre, _countof(titre), &separateur);
    ElementListe e = { .genre = genre, .icone = SANS_ICONE };
    if (separateur && genre == ELEMENT_TACHE)
        e.genre = ELEMENT_SEPARATEUR;
    else
        en_utf8(titre, e.titre, sizeof e.titre);
    if (genre == ELEMENT_DE_CATEGORIE)
        en_utf8(categorie, e.categorie, sizeof e.categorie);
    if ((e.genre != ELEMENT_SEPARATEUR && !e.titre[0]) || (genre == ELEMENT_DE_CATEGORIE && !e.categorie[0]))
        return;
    static __declspec(thread) uint8_t pixels[TAILLE_ICONE_LISTE];
    uint64_t empreinte = e.genre == ELEMENT_SEPARATEUR ? 0 : empreinte_de(element, titre);
    if (r->cherchee && r->cherchee == empreinte && !r->trouve) {
        r->trouve = element;
        IUnknown_AddRef(element);
    }
    // Sans icône : celle du programme, sur l'autre poste
    if (!r->cherchee && e.genre != ELEMENT_SEPARATEUR && !a_l_icone_du_programme(r, element) &&
        icone_de(r->identite, element, pixels))
        e.icone = ajouter_icone_liste(r->liste, pixels);
    if (genre == ELEMENT_TACHE) {
        r->empreintes_taches[r->nb_taches] = empreinte;
        r->taches[r->nb_taches++] = e;
    } else {
        r->empreintes[r->liste->nb_elements] = empreinte;
        r->liste->elements[r->liste->nb_elements++] = e;
    }
}

// Adresse interne d'une application (ms-settings:, ms-windows-store:…) : Windows l'enregistre parmi les récents, mais
// ne la montre pas
static int est_adresse_interne(IUnknown *element)
{
    IShellItem *objet = NULL;
    WCHAR *nom = NULL, protocole[64];
    DWORD taille = _countof(protocole);
    if (FAILED(IUnknown_QueryInterface(element, &IID_IShellItem, (void **)&objet)))
        return 0;
    SFGAOF attributs = 0;
    IShellItem_GetAttributes(objet, SFGAO_FILESYSTEM, &attributs);
    int interne = !(attributs & SFGAO_FILESYSTEM) &&
                  SUCCEEDED(IShellItem_GetDisplayName(objet, SIGDN_DESKTOPABSOLUTEPARSING, &nom)) &&
                  SUCCEEDED(UrlGetPartW(nom, protocole, &taille, URL_PART_SCHEME, 0)) && protocole[0] &&
                  _wcsicmp(protocole, L"http") && _wcsicmp(protocole, L"https") && _wcsicmp(protocole, L"file");
    CoTaskMemFree(nom);
    IShellItem_Release(objet);
    return interne;
}

static void ajouter_documents(Releve *r, const WCHAR *identite, uint8_t genre)
{
    IApplicationDocumentLists *listes = NULL;
    IObjectArray *tableau = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ApplicationDocumentLists, NULL, CLSCTX_INPROC_SERVER, &IID_IApplicationDocumentLists,
                                (void **)&listes)))
        return;
    if (SUCCEEDED(IApplicationDocumentLists_SetAppID(listes, identite)) &&
        SUCCEEDED(IApplicationDocumentLists_GetList(listes, genre == ELEMENT_FREQUENT ? ADLT_FREQUENT : ADLT_RECENT,
                                                    4 * MAX_FICHIERS_LISTE, &IID_IObjectArray, (void **)&tableau))) {
        UINT n = 0;
        IObjectArray_GetCount(tableau, &n);
        for (UINT i = 0; i < n; i++) {
            IUnknown *element = NULL;
            if (SUCCEEDED(IObjectArray_GetAt(tableau, i, &IID_IUnknown, (void **)&element))) {
                if (!est_adresse_interne(element))
                    ajouter_element(r, genre, NULL, element);
                IUnknown_Release(element);
            }
        }
        IObjectArray_Release(tableau);
    }
    IApplicationDocumentLists_Release(listes);
}

static int lire_du_flux(IStream *flux, void *octets, ULONG taille)
{
    ULONG lus = 0;
    return SUCCEEDED(flux->lpVtbl->Read(flux, octets, taille, &lus)) && lus == taille;
}

// Fichier écrit par Windows pour un programme qui compose sa liste. Format non documenté : u32 version, u32 nombre de
// catégories, u32 ; puis par catégorie, u32 genre (0 nommée : u16 longueur, nom ; 1 connue : u32, 1 fréquents ou
// 2 récents ; 2 tâches), sauf pour les connues u32 nombre et ses éléments (classe, puis objet enregistré), et une marque
// de fin. Une catégorie qui ne se lit pas arrête la lecture : ce qui précède est gardé.
static void lire_liste_du_programme(Releve *r, const WCHAR *identite, IStream *flux)
{
    enum { NOMMEE = 0, CONNUE = 1, TACHES = 2, MARQUE_FIN = 0xBABFFBAB };
    uint32_t entete[3];
    if (!lire_du_flux(flux, entete, sizeof entete) || entete[1] > 100)
        return;
    for (uint32_t c = 0; c < entete[1]; c++) {
        uint32_t genre, nombre = 0, marque;
        WCHAR nom[TAILLE_MAX_CATEGORIE * 4] = L"";
        if (!lire_du_flux(flux, &genre, sizeof genre))
            return;
        if (genre != TACHES)
            r->taches_seules = 0;
        if (genre == NOMMEE) {
            uint16_t longueur;
            if (!lire_du_flux(flux, &longueur, sizeof longueur) || longueur >= _countof(nom) ||
                !lire_du_flux(flux, nom, longueur * sizeof(WCHAR)))
                return;
            if (nom[0] == L'@') {
                WCHAR texte[_countof(nom)];
                WCHAR complet[PACKAGE_FULL_NAME_MAX_LENGTH + 1], actuel[_countof(nom) + _countof(complet)];
                const WCHAR *ressource = wcschr(nom, L'?');
                if (SUCCEEDED(SHLoadIndirectString(nom, texte, _countof(texte), NULL))) {
                    wcscpy_s(nom, _countof(nom), texte);
                } else if (ressource && nom_du_paquet(identite, complet, _countof(complet))) {
                    // Écrit pour une version du paquet qui n'est plus là : demandé à la version installée
                    _snwprintf_s(actuel, _countof(actuel), _TRUNCATE, L"@{%ls%ls", complet, ressource);
                    if (SUCCEEDED(SHLoadIndirectString(actuel, texte, _countof(texte), NULL)))
                        wcscpy_s(nom, _countof(nom), texte);
                }
            }
        } else if (genre == CONNUE) {
            uint32_t connue;
            if (!lire_du_flux(flux, &connue, sizeof connue))
                return;
            ajouter_documents(r, identite, connue == 1 ? ELEMENT_FREQUENT : ELEMENT_RECENT);
        } else if (genre != TACHES) {
            return;
        }
        if (genre != CONNUE && !lire_du_flux(flux, &nombre, sizeof nombre))
            return;
        for (uint32_t i = 0; i < nombre; i++) {
            CLSID classe;
            IPersistStream *objet = NULL;
            // Seulement les raccourcis et les fichiers : jamais une autre classe nommée par ce fichier
            if (!lire_du_flux(flux, &classe, sizeof classe) ||
                (!IsEqualCLSID(&classe, &CLSID_ShellLink) && !IsEqualCLSID(&classe, &CLSID_ShellItem)) ||
                FAILED(CoCreateInstance(&classe, NULL, CLSCTX_INPROC_SERVER, &IID_IPersistStream, (void **)&objet)))
                return;
            HRESULT hr = IPersistStream_Load(objet, flux);
            if (SUCCEEDED(hr))
                ajouter_element(r, genre == TACHES ? ELEMENT_TACHE : ELEMENT_DE_CATEGORIE, nom, (IUnknown *)objet);
            IPersistStream_Release(objet);
            if (FAILED(hr))
                return;
        }
        if (!lire_du_flux(flux, &marque, sizeof marque) || marque != MARQUE_FIN)
            return;
    }
}

// Application elle-même, ou NULL : par son entrée du menu Démarrer, sinon par le programme que son identité désigne
// (chemin, ou « {dossier connu}\reste »)
static IShellItem *application_de(const WCHAR *identite)
{
    WCHAR nom[TAILLE_IDENTITE_APPLICATION + 32], *dossier = NULL;
    IShellItem *objet = NULL;
    _snwprintf_s(nom, _countof(nom), _TRUNCATE, L"shell:AppsFolder\\%ls", identite);
    if (SUCCEEDED(SHCreateItemFromParsingName(nom, NULL, &IID_IShellItem, (void **)&objet)))
        return objet;
    const WCHAR *reste = identite[0] == L'{' ? wcschr(identite, L'}') : NULL;
    WCHAR texte[40];
    GUID guid;
    if (reste && wcsncpy_s(texte, _countof(texte), identite, (size_t)(reste - identite) + 1) == 0 &&
        SUCCEEDED(CLSIDFromString(texte, &guid)) && SUCCEEDED(SHGetKnownFolderPath(&guid, 0, NULL, &dossier)))
        _snwprintf_s(nom, _countof(nom), _TRUNCATE, L"%ls%ls", dossier, reste + 1);
    else
        wcscpy_s(nom, _countof(nom), identite);
    CoTaskMemFree(dossier);
    if (PathIsRelativeW(nom) || GetFileAttributesW(nom) == INVALID_FILE_ATTRIBUTES ||
        FAILED(SHCreateItemFromParsingName(nom, NULL, &IID_IShellItem, (void **)&objet)))
        return NULL;
    return objet;
}

// Programme de l'application, ou une chaîne vide (application du Store)
static void trouver_programme(const WCHAR *identite, WCHAR programme[MAX_PATH])
{
    IShellItem *application = wcschr(identite, L'!') ? NULL : application_de(identite);
    IShellItem2 *proprietes = NULL;
    PROPERTYKEY cle;
    WCHAR *chemin = NULL;
    programme[0] = 0;
    if (!application)
        return;
    // Entrée du menu Démarrer : la cible de son raccourci ; sinon le programme lui-même
    if (SUCCEEDED(IShellItem_QueryInterface(application, &IID_IShellItem2, (void **)&proprietes))) {
        if (SUCCEEDED(PSGetPropertyKeyFromName(L"System.Link.TargetParsingPath", &cle)))
            IShellItem2_GetString(proprietes, &cle, &chemin);
        IShellItem2_Release(proprietes);
    }
    if (chemin || SUCCEEDED(IShellItem_GetDisplayName(application, SIGDN_FILESYSPATH, &chemin)))
        wcsncpy_s(programme, MAX_PATH, chemin, _TRUNCATE);
    CoTaskMemFree(chemin);
    IShellItem_Release(application);
}

// Dernière ligne, comme dans la liste de Windows : une nouvelle fenêtre de l'application. L'autre poste ne la montrerait
// pas sans cela : l'épinglage interdit d'un miroir la retire. Sans icône : elle prend là-bas celle du programme.
static void ajouter_l_application(Releve *r)
{
    IShellItem *application = application_de(r->identite);
    WCHAR titre[TAILLE_MAX_TITRE_ELEMENT];
    int separateur;
    if (!application)
        return;
    titre_de((IUnknown *)application, titre, _countof(titre), &separateur);
    WCHAR *extension = PathFindExtensionW(titre);
    if (_wcsicmp(extension, L".exe") == 0)
        *extension = 0;
    ElementListe e = { .genre = ELEMENT_TACHE, .icone = SANS_ICONE };
    en_utf8(titre, e.titre, sizeof e.titre);
    if (e.titre[0]) {
        if (r->nb_taches)
            r->taches[r->nb_taches++] = (ElementListe){ .genre = ELEMENT_SEPARATEUR, .icone = SANS_ICONE };
        r->empreintes_taches[r->nb_taches] = empreinte_de((IUnknown *)application, titre);
        if (r->cherchee && r->cherchee == r->empreintes_taches[r->nb_taches] && !r->trouve) {
            r->trouve = (IUnknown *)application;
            IShellItem_AddRef(application);
        }
        r->taches[r->nb_taches++] = e;
    }
    IShellItem_Release(application);
}

// Renvoie 0 si le fichier de Windows ne peut pas être lu pour l'instant
static int parcourir_liste(Releve *r, const WCHAR *identite, ListeBouton *liste)
{
    liste->nb_elements = liste->nb_icones = 0;
    r->identite = identite;
    r->liste = liste;
    if (!r->cherchee)
        trouver_programme(identite, r->programme);
    IStream *flux = ouvrir_liste_du_programme(identite);
    WCHAR chemin[MAX_PATH];
    if (flux) {
        r->taches_seules = 1;
        lire_liste_du_programme(r, identite, flux);
        IStream_Release(flux);
        // Windows ajoute alors les fichiers récents (Directory Opus)
        if (r->taches_seules)
            ajouter_documents(r, identite, ELEMENT_RECENT);
    } else if (chemin_liste(identite, L"Custom", chemin, _countof(chemin)) &&
               GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES) {
        return 0;
    } else {
        // Un programme qui ne compose pas sa liste reçoit de Windows celle de ses fichiers récents
        ajouter_documents(r, identite, ELEMENT_RECENT);
    }
    // Les tâches du programme prennent leurs lignes d'abord, et les derniers fichiers ne sont pas montrés
    int lignes = LIGNES_MONTREES_LISTE;
    for (int i = 0; i < r->nb_taches; i++)
        lignes -= r->taches[i].genre == ELEMENT_TACHE;
    if (liste->nb_elements > max(lignes, 0))
        liste->nb_elements = (uint8_t)max(lignes, 0);
    ajouter_l_application(r);
    memset(r->empreintes + liste->nb_elements, 0, sizeof r->empreintes - liste->nb_elements * sizeof r->empreintes[0]);
    for (int i = 0; i < r->nb_taches; i++) {
        r->empreintes[liste->nb_elements] = r->empreintes_taches[i];
        liste->elements[liste->nb_elements++] = r->taches[i];
    }
    return 1;
}

int relever_liste_bouton(const WCHAR *identite, ListeBouton *liste, uint64_t empreintes[MAX_ELEMENTS_LISTE])
{
    Releve *r = calloc(1, sizeof *r);
    int lue = r && parcourir_liste(r, identite, liste);
    if (lue && empreintes)
        memcpy(empreintes, r->empreintes, sizeof r->empreintes);
    free(r);
    return lue ? liste->nb_elements : -1;
}

IUnknown *trouver_element_liste(const WCHAR *identite, uint64_t empreinte)
{
    Releve *r = calloc(1, sizeof *r);
    ListeBouton *liste = malloc(sizeof *liste);
    IUnknown *trouve = NULL;
    if (r && liste && empreinte) {
        r->cherchee = empreinte;
        parcourir_liste(r, identite, liste);
        trouve = r->trouve;
    }
    free(liste);
    free(r);
    return trouve;
}
