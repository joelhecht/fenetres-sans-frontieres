#define COBJMACROS
#include "inscription_listes.h"

#include "fenetres_windows.h"
#include "lancement_explorateur.h"
#include "textes.h"

#include <propsys.h>
#include <shlobj.h>
#include <shobjidl.h>
// Les clés de propriétés sont définies ici, une fois leurs types connus
#include <initguid.h>
#include <propkey.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAILLE_ARGUMENTS 96

typedef struct {
    WCHAR application[129];
    ListeBouton *liste;  // à inscrire, NULL si c'est fait
    uint8_t *icone;
    uint16_t cote;
} Inscription;

static SRWLOCK verrou = SRWLOCK_INIT;
static Inscription inscriptions[MAX_FENETRES];
static int nb_inscriptions = 0;
static HANDLE fil = NULL, a_faire = NULL;
static volatile LONG arret = 0;

void inscrire_liste_miroir(const WCHAR *application, const ListeBouton *liste, const uint8_t *icone, uint16_t cote)
{
    ListeBouton *copie = malloc(sizeof *copie);
    uint8_t *copie_icone = cote ? malloc((size_t)cote * cote * 4) : NULL;
    if (!copie || (cote && !copie_icone)) {
        free(copie);
        free(copie_icone);
        return;
    }
    *copie = *liste;
    if (cote)
        memcpy(copie_icone, icone, (size_t)cote * cote * 4);
    AcquireSRWLockExclusive(&verrou);
    Inscription *place = NULL;
    for (int i = 0; i < nb_inscriptions && !place; i++)
        if (wcscmp(inscriptions[i].application, application) == 0)
            place = &inscriptions[i];
    if (!place && fil && nb_inscriptions < MAX_FENETRES) {
        place = &inscriptions[nb_inscriptions++];
        *place = (Inscription){ .liste = NULL };
        wcscpy_s(place->application, _countof(place->application), application);
    }
    if (place) {
        // Une liste pas encore inscrite est dépassée
        free(place->liste);
        free(place->icone);
        place->liste = copie;
        place->icone = copie_icone;
        place->cote = cote;
        copie = NULL;
        copie_icone = NULL;
    }
    ReleaseSRWLockExclusive(&verrou);
    free(copie);
    free(copie_icone);
    if (place)
        SetEvent(a_faire);
}

static void vers_utf16(const char *texte, WCHAR *sortie, int taille)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, texte, -1, sortie, taille))
        sortie[0] = 0;
}

static void definir(IPropertyStore *proprietes, const PROPERTYKEY *cle, PROPVARIANT valeur)
{
    IPropertyStore_SetValue(proprietes, cle, &valeur);  // copie la valeur
}

static IShellLinkW *creer_raccourci(const ListeBouton *liste, int rang, const WCHAR *arguments, const WCHAR *icone)
{
    IShellLinkW *lien = NULL;
    IPropertyStore *proprietes = NULL;
    WCHAR programme[MAX_PATH], titre[TAILLE_MAX_TITRE_ELEMENT];
    if (!chemin_icone_partage(programme) ||
        FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&lien)))
        return NULL;
    if (FAILED(IShellLinkW_QueryInterface(lien, &IID_IPropertyStore, (void **)&proprietes))) {
        IShellLinkW_Release(lien);
        return NULL;
    }
    if (liste->elements[rang].genre == ELEMENT_SEPARATEUR) {
        definir(proprietes, &PKEY_AppUserModel_IsDestListSeparator, (PROPVARIANT){ .vt = VT_BOOL, .boolVal = VARIANT_TRUE });
    } else {
        vers_utf16(liste->elements[rang].titre, titre, (int)_countof(titre));
        IShellLinkW_SetPath(lien, programme);
        IShellLinkW_SetArguments(lien, arguments);
        if (icone[0])
            IShellLinkW_SetIconLocation(lien, icone, 0);
        definir(proprietes, &PKEY_Title, (PROPVARIANT){ .vt = VT_LPWSTR, .pwszVal = titre });
    }
    IPropertyStore_Commit(proprietes);
    IPropertyStore_Release(proprietes);
    return lien;
}

// L'utilisateur a retiré cet élément de la liste affichée : Windows refuserait toute la rubrique qui le contient
static int est_retire(IObjectArray *retires, const WCHAR *arguments)
{
    UINT n = 0;
    int retire = 0;
    IObjectArray_GetCount(retires, &n);
    for (UINT i = 0; i < n && !retire; i++) {
        IShellLinkW *lien = NULL;
        WCHAR lus[TAILLE_ARGUMENTS] = L"";
        if (FAILED(IObjectArray_GetAt(retires, i, &IID_IShellLinkW, (void **)&lien)))
            continue;
        retire = SUCCEEDED(IShellLinkW_GetArguments(lien, lus, (int)_countof(lus))) && wcscmp(lus, arguments) == 0;
        IShellLinkW_Release(lien);
    }
    return retire;
}

// Éléments de debut à fin exclue, tous de la même rubrique
static HRESULT ajouter_rubrique(ICustomDestinationList *inscription, const ListeBouton *liste, int debut, int fin,
                                IObjectArray *retires, WCHAR icones[][MAX_PATH], const WCHAR *icone_programme)
{
    IObjectCollection *elements = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_EnumerableObjectCollection, NULL, CLSCTX_INPROC_SERVER, &IID_IObjectCollection,
                                  (void **)&elements);
    if (FAILED(hr))
        return hr;
    for (int i = debut; i < fin; i++) {
        WCHAR arguments[TAILLE_ARGUMENTS];
        uint8_t icone = liste->elements[i].icone;
        swprintf_s(arguments, _countof(arguments), OPTION_ELEMENT_LISTE L" %llu %u %d",
                   (unsigned long long)liste->identifiant, liste->numero, i);
        IShellLinkW *lien = est_retire(retires, arguments)
                                ? NULL
                                : creer_raccourci(liste, i, arguments, icone == SANS_ICONE ? icone_programme : icones[icone]);
        if (!lien)
            continue;
        IObjectCollection_AddObject(elements, (IUnknown *)lien);
        IShellLinkW_Release(lien);
    }
    UINT n = 0;
    IObjectCollection_GetCount(elements, &n);
    const ElementListe *premier = &liste->elements[debut];
    WCHAR nom[TAILLE_MAX_CATEGORIE];
    if (n == 0) {
        hr = S_OK;
    } else if (est_tache_liste(premier)) {
        hr = ICustomDestinationList_AddUserTasks(inscription, (IObjectArray *)elements);
    } else {
        vers_utf16(premier->categorie, nom, (int)_countof(nom));
        const WCHAR *montre = premier->genre == ELEMENT_RECENT     ? lire_texte("list.recent")
                              : premier->genre == ELEMENT_FREQUENT ? lire_texte("list.frequent")
                                                                   : nom;
        hr = ICustomDestinationList_AppendCategory(inscription, montre, (IObjectArray *)elements);
    }
    IObjectCollection_Release(elements);
    return hr;
}

static void retirer_liste(const WCHAR *application)
{
    ICustomDestinationList *inscription = NULL;
    if (FAILED(CoCreateInstance(&CLSID_DestinationList, NULL, CLSCTX_INPROC_SERVER, &IID_ICustomDestinationList,
                                (void **)&inscription)))
        return;
    ICustomDestinationList_DeleteList(inscription, application);
    ICustomDestinationList_Release(inscription);
}

static HRESULT inscrire(const Inscription *a)
{
    static WCHAR icones[MAX_ELEMENTS_LISTE][MAX_PATH];
    const ListeBouton *liste = a->liste;
    if (!liste->nb_elements) {
        retirer_liste(a->application);
        return S_OK;
    }
    WCHAR icone_programme[MAX_PATH] = L"";
    for (int i = 0; i < liste->nb_icones; i++)
        preparer_fichier_icone(L"Partage.liste", liste->icones[i], COTE_ICONE_LISTE, icones[i]);
    if (a->cote)
        preparer_fichier_icone(L"Partage.liste", a->icone, a->cote, icone_programme);

    ICustomDestinationList *inscription = NULL;
    IObjectArray *retires = NULL;
    UINT places;  // 10 d'habitude, bien que l'Explorateur en montre davantage : elle ne sert pas
    HRESULT hr = CoCreateInstance(&CLSID_DestinationList, NULL, CLSCTX_INPROC_SERVER, &IID_ICustomDestinationList,
                                  (void **)&inscription);
    if (FAILED(hr))
        return hr;
    if (SUCCEEDED(hr = ICustomDestinationList_SetAppID(inscription, a->application)) &&
        SUCCEEDED(hr = ICustomDestinationList_BeginList(inscription, &places, &IID_IObjectArray, (void **)&retires))) {
        RubriqueListe rubriques[MAX_ELEMENTS_LISTE];
        int nb = decouper_en_rubriques(liste, rubriques);
        for (int i = 0; i < nb; i++) {
            // Windows refuse les rubriques de fichiers si l'utilisateur ne veut pas d'éléments récents : le reste est gardé
            HRESULT rubrique = ajouter_rubrique(inscription, liste, rubriques[i].debut,
                                                rubriques[i].debut + rubriques[i].montres, retires, icones, icone_programme);
            if (FAILED(rubrique))
                printf("Liste du bouton d'un miroir : rubrique refusée par Windows (0x%08lx)\n", (unsigned long)rubrique);
        }
        hr = ICustomDestinationList_CommitList(inscription);
        IObjectArray_Release(retires);
    }
    ICustomDestinationList_Release(inscription);
    return hr;
}

static DWORD WINAPI inscrire_les_listes(LPVOID parametre)
{
    (void)parametre;
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return 1;
    while (!InterlockedCompareExchange(&arret, 0, 0)) {
        Inscription prise = { .liste = NULL };
        AcquireSRWLockExclusive(&verrou);
        for (int i = 0; i < nb_inscriptions && !prise.liste; i++) {
            if (inscriptions[i].liste) {
                prise = inscriptions[i];
                inscriptions[i].liste = NULL;
                inscriptions[i].icone = NULL;
            }
        }
        ReleaseSRWLockExclusive(&verrou);
        if (!prise.liste) {
            WaitForSingleObject(a_faire, INFINITE);
            continue;
        }
        HRESULT hr = inscrire(&prise);
        printf("Liste du bouton de %ls : n° %u, %u élément(s) %s", prise.application, prise.liste->numero,
               prise.liste->nb_elements, SUCCEEDED(hr) ? "inscrits\n" : "refusés par Windows ");
        if (FAILED(hr))
            printf("(0x%08lx)\n", (unsigned long)hr);
        free(prise.liste);
        free(prise.icone);
    }
    // Les miroirs disparaissent : rien ne reste dans les fichiers de l'Explorateur
    for (int i = 0; i < nb_inscriptions; i++)
        retirer_liste(inscriptions[i].application);
    CoUninitialize();
    return 0;
}

int demarrer_inscription_listes(void)
{
    InterlockedExchange(&arret, 0);
    a_faire = CreateEventW(NULL, FALSE, FALSE, NULL);
    fil = a_faire ? CreateThread(NULL, 0, inscrire_les_listes, NULL, 0, NULL) : NULL;
    return fil != NULL;
}

void arreter_inscription_listes(void)
{
    if (!fil)
        return;
    InterlockedExchange(&arret, 1);
    SetEvent(a_faire);
    // Un Explorateur figé peut retenir le fil : ce dont il se sert n'est libéré que s'il a fini
    int fini = WaitForSingleObject(fil, 5000) == WAIT_OBJECT_0;
    CloseHandle(fil);
    fil = NULL;
    if (!fini)
        return;
    CloseHandle(a_faire);
    a_faire = NULL;
    for (int i = 0; i < nb_inscriptions; i++) {
        free(inscriptions[i].liste);
        free(inscriptions[i].icone);
    }
    nb_inscriptions = 0;
}
