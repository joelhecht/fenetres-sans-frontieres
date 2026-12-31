#define COBJMACROS
#include "pastilles_boutons.h"

#include "fenetres_windows.h"

#include <ole2.h>
// En C, cet en-tête définit ses constantes au lieu de les déclarer : deux fichiers d'un programme ne peuvent pas les
// prendre. Les quatre utiles sont redonnées ici.
#define __UIA_PatternIds_MODULE_DEFINED__
#define __UIA_EventIds_MODULE_DEFINED__
#define __UIA_PropertyIds_MODULE_DEFINED__
#define __UIA_TextAttributeIds_MODULE_DEFINED__
#define __UIA_ControlTypeIds_MODULE_DEFINED__
#define __UIA_AnnotationTypes_MODULE_DEFINED__
#define __UIA_StyleIds_MODULE_DEFINED__
#define __UIA_LandmarkTypeIds_MODULE_DEFINED__
#define __UIA_HeadingLevelIds_MODULE_DEFINED__
#define __UIA_ChangeIds_MODULE_DEFINED__
#define __UIA_MetadataIds_MODULE_DEFINED__
#define __UIA_OtherConstants_MODULE_DEFINED__
#include <UIAutomationClient.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define UIA_BoundingRectanglePropertyId 30001
#define UIA_NamePropertyId 30005
#define UIA_AutomationIdPropertyId 30011
#define UIA_ClassNamePropertyId 30012

#define COTE COTE_ICONE_ENVOYEE
#define ECART_VISIBLE 40  // écart de couleur, sur une composante, au-delà duquel un point ne vient pas de l'icône
#define ERREUR_MAX 10.0   // au-delà, l'icône n'est pas reconnue dans le bouton
#define COTE_MAX_RECALE 256
#define MAX_BOUTONS 128
#define PERIODE_PASTILLES_MS 1000
#define ETAPE_LONGUE_MS 1000
// La barre des tâches se fige plusieurs secondes quand des écrans apparaissent : le relevé abandonne après ce délai
// (22 s par défaut), et le suivant réessaie
#define ATTENTE_BARRE_MS 2000
#define DELAI_OUBLI_MS 5000  // fenêtre qu'on ne demande plus

// --- Boutons de la barre principale

typedef struct {
    WCHAR application[160];  // identité d'application du bouton
    WCHAR nom[160];
    RECT zone;
} BoutonBarre;

// Service de Windows qui donne l'identité d'application d'une fenêtre, comme la barre des tâches la calcule. Il n'est
// pas documenté : si une version de Windows le retire, il n'est plus trouvé sous cet identifiant d'interface, et seules
// les fenêtres qui annoncent elles-mêmes leur identité sont suivies.
typedef struct ResolveurApplications ResolveurApplications;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(ResolveurApplications *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(ResolveurApplications *);
    ULONG(STDMETHODCALLTYPE *Release)(ResolveurApplications *);
    HRESULT(STDMETHODCALLTYPE *GetAppIDForShortcut)(ResolveurApplications *, IUnknown *, WCHAR **);
    HRESULT(STDMETHODCALLTYPE *GetAppIDForShortcutObject)(ResolveurApplications *, IUnknown *, IUnknown *, WCHAR **);
    HRESULT(STDMETHODCALLTYPE *GetAppIDForWindow)(ResolveurApplications *, HWND, WCHAR **, BOOL *, BOOL *, BOOL *);
} FonctionsResolveur;
struct ResolveurApplications {
    const FonctionsResolveur *lpVtbl;
};
static const CLSID CLASSE_RESOLVEUR = { 0x660b90c8, 0x73a9, 0x4b58,
                                        { 0x8c, 0xae, 0x35, 0x5b, 0x7f, 0x55, 0x34, 0x1b } };
static const IID INTERFACE_RESOLVEUR = { 0xde25675a, 0x72de, 0x44b4,
                                         { 0x93, 0x73, 0x05, 0x17, 0x04, 0x50, 0xc1, 0x40 } };

// Propres à chaque fil qui relève : le suivi, et un essai qui relève directement
static __declspec(thread) IUIAutomation *automatisation = NULL;
static __declspec(thread) IUIAutomationCondition *condition_boutons = NULL;
static __declspec(thread) IUIAutomationCacheRequest *lecture_groupee = NULL;
static __declspec(thread) ResolveurApplications *resolveur = NULL;
// La recherche travaille dans des tampons communs
static SRWLOCK verrou_recherche = SRWLOCK_INIT;

int ouvrir_releve_pastilles(void)
{
    VARIANT classe = { .vt = VT_BSTR };
    classe.bstrVal = SysAllocString(L"Taskbar.TaskListButtonAutomationPeer");
    IUIAutomation2 *reglages = NULL;
    int pret = SUCCEEDED(CoCreateInstance(&CLSID_CUIAutomation8, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation2,
                                          (void **)&reglages)) &&
               SUCCEEDED(IUIAutomation2_put_ConnectionTimeout(reglages, ATTENTE_BARRE_MS)) &&
               SUCCEEDED(IUIAutomation2_put_TransactionTimeout(reglages, ATTENTE_BARRE_MS)) &&
               SUCCEEDED(IUIAutomation2_QueryInterface(reglages, &IID_IUIAutomation, (void **)&automatisation)) &&
               SUCCEEDED(IUIAutomation_CreatePropertyCondition(automatisation, UIA_ClassNamePropertyId, classe,
                                                               &condition_boutons)) &&
               SUCCEEDED(IUIAutomation_CreateCacheRequest(automatisation, &lecture_groupee)) &&
               SUCCEEDED(IUIAutomationCacheRequest_AddProperty(lecture_groupee, UIA_AutomationIdPropertyId)) &&
               SUCCEEDED(IUIAutomationCacheRequest_AddProperty(lecture_groupee, UIA_NamePropertyId)) &&
               SUCCEEDED(IUIAutomationCacheRequest_AddProperty(lecture_groupee, UIA_BoundingRectanglePropertyId));
    VariantClear(&classe);
    if (reglages)
        IUIAutomation2_Release(reglages);
    if (FAILED(CoCreateInstance(&CLASSE_RESOLVEUR, NULL, CLSCTX_INPROC_SERVER, &INTERFACE_RESOLVEUR,
                                (void **)&resolveur)))
        resolveur = NULL;
    if (!pret)
        fermer_releve_pastilles();
    return pret;
}

void fermer_releve_pastilles(void)
{
    if (resolveur)
        resolveur->lpVtbl->Release(resolveur);
    if (lecture_groupee)
        IUIAutomationCacheRequest_Release(lecture_groupee);
    if (condition_boutons)
        IUIAutomationCondition_Release(condition_boutons);
    if (automatisation)
        IUIAutomation_Release(automatisation);
    resolveur = NULL;
    lecture_groupee = NULL;
    condition_boutons = NULL;
    automatisation = NULL;
}

// Écrit dans le journal l'étape qui vient de finir, si elle a été anormalement longue
static void noter_lenteur(const char *etape, ULONGLONG *debut)
{
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant - *debut >= ETAPE_LONGUE_MS)
        printf("Pastilles des boutons : %s en %llu ms\n", etape, maintenant - *debut);
    *debut = maintenant;
}

static int lister_boutons(BoutonBarre *boutons, int max_boutons)
{
    static const WCHAR PREFIXE[] = L"Appid: ";
    const size_t longueur_prefixe = _countof(PREFIXE) - 1;
    HWND barre = FindWindowW(L"Shell_TrayWnd", NULL);
    IUIAutomationElement *base = NULL;
    IUIAutomationElementArray *elements = NULL;
    int nb = 0, n = 0;
    ULONGLONG debut = GetTickCount64();
    if (barre && SUCCEEDED(IUIAutomation_ElementFromHandle(automatisation, barre, &base)) && base &&
        SUCCEEDED(IUIAutomationElement_FindAllBuildCache(base, TreeScope_Descendants, condition_boutons,
                                                         lecture_groupee, &elements)) && elements)
        IUIAutomationElementArray_get_Length(elements, &n);
    noter_lenteur("liste des boutons", &debut);
    for (int i = 0; i < n && nb < max_boutons; i++) {
        IUIAutomationElement *element = NULL;
        if (FAILED(IUIAutomationElementArray_GetElement(elements, i, &element)) || !element)
            continue;
        BSTR identifiant = NULL, nom = NULL;
        BoutonBarre *b = &boutons[nb];
        IUIAutomationElement_get_CachedAutomationId(element, &identifiant);
        IUIAutomationElement_get_CachedName(element, &nom);
        if (identifiant && wcsncmp(identifiant, PREFIXE, longueur_prefixe) == 0 &&
            SUCCEEDED(IUIAutomationElement_get_CachedBoundingRectangle(element, &b->zone)) &&
            b->zone.right > b->zone.left && b->zone.bottom > b->zone.top) {
            wcsncpy_s(b->application, _countof(b->application), identifiant + longueur_prefixe, _TRUNCATE);
            wcsncpy_s(b->nom, _countof(b->nom), nom ? nom : L"", _TRUNCATE);
            nb++;
        }
        SysFreeString(identifiant);
        SysFreeString(nom);
        IUIAutomationElement_Release(element);
    }
    if (elements)
        IUIAutomationElementArray_Release(elements);
    if (base)
        IUIAutomationElement_Release(base);
    return nb;
}

// Bouton de la fenêtre. Une application aux boutons non regroupés en a plusieurs : celui qui porte le titre de la
// fenêtre est préféré.
static const BoutonBarre *bouton_de_la_fenetre(HWND fenetre, const BoutonBarre *boutons, int nb)
{
    WCHAR application[160] = L"", titre[160] = L"";
    if (!lire_application_fenetre(fenetre, application, _countof(application)) && resolveur) {
        WCHAR *calculee = NULL;
        BOOL epinglage = FALSE, explicite = FALSE, raccourci = FALSE;
        if (SUCCEEDED(resolveur->lpVtbl->GetAppIDForWindow(resolveur, fenetre, &calculee, &epinglage, &explicite,
                                                           &raccourci)) && calculee) {
            wcsncpy_s(application, _countof(application), calculee, _TRUNCATE);
            CoTaskMemFree(calculee);
        }
    }
    if (!application[0])
        return NULL;
    GetWindowTextW(fenetre, titre, (int)_countof(titre));
    const BoutonBarre *premier = NULL;
    for (int i = 0; i < nb; i++) {
        if (_wcsicmp(boutons[i].application, application) != 0)
            continue;
        if (titre[0] && wcsncmp(boutons[i].nom, titre, wcslen(titre)) == 0)
            return &boutons[i];
        if (!premier)
            premier = &boutons[i];
    }
    return premier;
}

// --- Recherche de la pastille dans l'image du bouton

// Image BGRA de la zone de l'écran, à libérer
static uint8_t *capturer(RECT zone)
{
    int l = zone.right - zone.left, h = zone.bottom - zone.top;
    BITMAPINFO info = { .bmiHeader = { .biSize = sizeof info.bmiHeader, .biWidth = l, .biHeight = -h, .biPlanes = 1,
                                       .biBitCount = 32 } };
    void *bits = NULL;
    uint8_t *copie = NULL;
    HDC ecran = GetDC(NULL), dc = CreateCompatibleDC(ecran);
    HBITMAP image = CreateDIBSection(ecran, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (image) {
        HGDIOBJ ancienne = SelectObject(dc, image);
        if (BitBlt(dc, 0, 0, l, h, ecran, zone.left, zone.top, SRCCOPY) &&
            (copie = malloc((size_t)l * h * 4)) != NULL) {
            GdiFlush();
            memcpy(copie, bits, (size_t)l * h * 4);
        }
        SelectObject(dc, ancienne);
        DeleteObject(image);
    }
    DeleteDC(dc);
    ReleaseDC(NULL, ecran);
    return copie;
}

static int comparer_octets(const void *a, const void *b)
{
    return *(const uint8_t *)a - *(const uint8_t *)b;
}

// Couleur du bouton autour de l'icône : médiane d'une bande à gauche de l'icône, où rien d'autre n'est dessiné
static void couleur_fond(const uint8_t *image, int l, int h, uint8_t fond[3])
{
    static uint8_t valeurs[4096];
    for (int c = 0; c < 3; c++) {
        int n = 0;
        for (int y = h / 4; y < h * 3 / 4; y++)
            for (int x = l * 12 / 100; x < l * 18 / 100 + 1 && n < (int)_countof(valeurs); x++)
                valeurs[n++] = image[((size_t)y * l + x) * 4 + c];
        qsort(valeurs, n, 1, comparer_octets);
        fond[c] = n ? valeurs[n / 2] : 0;
    }
}

// Icône mise au côté voulu sur la couleur du bouton : moyenne des points couverts
static void mettre_a_taille(const uint8_t *icone, int cote, const uint8_t fond[3], uint8_t *sortie)
{
    for (int y = 0; y < cote; y++)
        for (int x = 0; x < cote; x++) {
            double somme[3] = { 0 }, poids = 0;
            double x0 = (double)x * COTE / cote, x1 = (double)(x + 1) * COTE / cote;
            double y0 = (double)y * COTE / cote, y1 = (double)(y + 1) * COTE / cote;
            for (int v = (int)y0; v < COTE && v < y1; v++)
                for (int u = (int)x0; u < COTE && u < x1; u++) {
                    double p = (min(x1, u + 1.0) - max(x0, (double)u)) * (min(y1, v + 1.0) - max(y0, (double)v));
                    const uint8_t *s = icone + ((size_t)v * COTE + u) * 4;
                    double a = s[3] / 255.0;
                    for (int c = 0; c < 3; c++)
                        somme[c] += p * (s[c] * a + fond[c] * (1 - a));
                    poids += p;
                }
            for (int c = 0; c < 3; c++)
                sortie[((size_t)y * cote + x) * 4 + c] = (uint8_t)(poids > 0 ? somme[c] / poids + 0.5 : fond[c]);
        }
}

// Plus grand écart, sur les trois composantes, entre le bouton et l'icône recalée
static int ecart_point(const uint8_t *image, int l, int x, int y, const uint8_t *icone, int cote, int ix, int iy,
                       const uint8_t fond[3])
{
    int dedans = x >= ix && y >= iy && x < ix + cote && y < iy + cote;
    const uint8_t *attendu = dedans ? icone + ((size_t)(y - iy) * cote + (x - ix)) * 4 : fond;
    const uint8_t *p = image + ((size_t)y * l + x) * 4;
    int plus_grand = 0;
    for (int c = 0; c < 3; c++)
        plus_grand = max(plus_grand, abs(p[c] - attendu[c]));
    return plus_grand;
}

static RelevePastille chercher_pastille(const uint8_t *image, int l, int h, const uint8_t *icone)
{
    static uint8_t recalee[COTE_MAX_RECALE * COTE_MAX_RECALE * 4], meilleure[COTE_MAX_RECALE * COTE_MAX_RECALE * 4];
    RelevePastille r = { .constat = PASTILLE_INCONNUE, .raison = "icône non reconnue", .erreur = 1e9 };
    uint8_t fond[3];
    couleur_fond(image, l, h, fond);
    // Zone utile : sans les bords du bouton, ni le trait sous l'icône des programmes ouverts
    int gauche = l * 12 / 100, droite = l * 88 / 100, haut = h * 10 / 100, bas = h * 80 / 100;
    for (int cote = 14; cote <= min(droite - gauche, bas - haut) && cote <= COTE_MAX_RECALE; cote++) {
        mettre_a_taille(icone, cote, fond, recalee);
        for (int dy = -h / 10; dy <= h / 10; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                int ix = (l - cote) / 2 + dx, iy = (h - cote) / 2 + dy;
                if (ix < 0 || iy < 0 || ix + cote > l || iy + cote > bas)
                    continue;
                int64_t somme = 0;
                int n = 0;
                for (int y = haut; y < bas; y++)
                    for (int x = gauche; x < droite; x++) {
                        // Le quart en haut à droite, où peut être la pastille, ne sert pas à recaler
                        if (x >= ix + cote / 2 && y < iy + cote / 2)
                            continue;
                        somme += ecart_point(image, l, x, y, recalee, cote, ix, iy, fond);
                        n++;
                    }
                double erreur = n ? (double)somme / n : 1e9;
                if (erreur < r.erreur) {
                    r.erreur = erreur;
                    r.cote = cote;
                    r.x = ix;
                    r.y = iy;
                    memcpy(meilleure, recalee, (size_t)cote * cote * 4);
                }
            }
    }
    if (r.erreur > ERREUR_MAX)
        return r;
    // Points qui ne viennent pas de l'icône, entourés de semblables : un bord d'icône mal recalé ne compte pas
    int64_t somme[3] = { 0 };
    for (int y = haut + 1; y < r.y + r.cote / 2; y++)
        for (int x = r.x + r.cote / 2; x < droite - 1; x++) {
            int tous = 1;
            static const int VOISINS[5][2] = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int k = 0; k < 5 && tous; k++)
                tous = ecart_point(image, l, x + VOISINS[k][0], y + VOISINS[k][1], meilleure, r.cote, r.x, r.y, fond) >
                       ECART_VISIBLE;
            if (!tous)
                continue;
            r.surface++;
            for (int c = 0; c < 3; c++)
                somme[c] += image[((size_t)y * l + x) * 4 + c];
        }
    r.raison = NULL;
    r.constat = r.surface * 100 >= r.cote * r.cote ? PASTILLE_PRESENTE : PASTILLE_ABSENTE;
    if (r.surface) {
        r.bleu = (int)(somme[0] / r.surface);
        r.vert = (int)(somme[1] / r.surface);
        r.rouge = (int)(somme[2] / r.surface);
    }
    return r;
}

static uint32_t empreinte(uint32_t h, const uint8_t *octets, size_t taille)
{
    for (size_t i = 0; i < taille; i++)
        h = (h ^ octets[i]) * 16777619u;
    return h;
}

// Relève le bouton. precedente et *marque : dernier relevé de cette fenêtre et marque de ce qui a été vu ; inchangé, la
// recherche n'est pas refaite. precedente et marque peuvent être NULL.
static RelevePastille relever_bouton(HWND fenetre, const BoutonBarre *boutons, int nb, const RelevePastille *precedente,
                                     uint32_t *marque, uint8_t **image, int *l, int *h)
{
    static uint8_t icone[COTE * COTE * 4];
    RelevePastille r = { .constat = PASTILLE_INCONNUE, .raison = "bouton introuvable" };
    *image = NULL;
    uint32_t vue_avant = 0;
    if (marque) {
        vue_avant = *marque;
        *marque = 0;
    }
    ULONGLONG debut = GetTickCount64();
    const BoutonBarre *bouton = bouton_de_la_fenetre(fenetre, boutons, nb);
    noter_lenteur("identité d'application de la fenêtre", &debut);
    if (!bouton)
        return r;
    RECT zone = bouton->zone;
    // Barre cachée par une autre fenêtre ou rangée hors de l'écran : son image n'est pas celle du bouton
    POINT milieu = { (zone.left + zone.right) / 2, (zone.top + zone.bottom) / 2 };
    WCHAR classe[64] = L"";
    HWND dessus = WindowFromPoint(milieu);
    if (dessus)
        GetClassNameW(GetAncestor(dessus, GA_ROOT), classe, (int)_countof(classe));
    r.raison = "barre des tâches cachée";
    if (wcscmp(classe, L"Shell_TrayWnd") != 0)
        return r;
    r.raison = "icône de la fenêtre illisible";
    if (!relever_icone_fenetre(fenetre, icone))
        return r;
    noter_lenteur("icône de la fenêtre", &debut);
    *l = zone.right - zone.left;
    *h = zone.bottom - zone.top;
    r.raison = "capture impossible";
    if (*l > 600 || *h > 400 || (*image = capturer(zone)) == NULL)
        return r;
    if (marque) {
        uint32_t vue = empreinte(empreinte(2166136261u, icone, sizeof icone), *image, (size_t)*l * *h * 4);
        *marque = vue;
        if (vue == vue_avant)
            return *precedente;
    }
    return chercher_pastille(*image, *l, *h, icone);
}

RelevePastille relever_pastille(HWND fenetre, uint8_t **image, int *largeur, int *hauteur)
{
    static BoutonBarre boutons[MAX_BOUTONS];
    uint8_t *prise;
    int l = 0, h = 0;
    AcquireSRWLockExclusive(&verrou_recherche);
    int nb = lister_boutons(boutons, MAX_BOUTONS);
    RelevePastille r = relever_bouton(fenetre, boutons, nb, NULL, NULL, &prise, &l, &h);
    ReleaseSRWLockExclusive(&verrou_recherche);
    if (image) {
        *image = prise;
        *largeur = l;
        *hauteur = h;
    } else {
        free(prise);
    }
    return r;
}

// --- Suivi des fenêtres

typedef struct {
    HWND fenetre;
    ULONGLONG demandee_a;
    int presente;                // constat retenu
    ConstatPastille en_attente;  // constat à confirmer par le relevé suivant
    RelevePastille dernier;
    uint32_t marque;
} BoutonSuivi;

static SRWLOCK verrou_suivis = SRWLOCK_INIT;
static BoutonSuivi suivis[MAX_FENETRES];
static int nb_suivis = 0;
static HANDLE fil_pastilles = NULL, arret_pastilles = NULL;

int pastille_sur_le_bouton(HWND fenetre)
{
    int presente = 0, trouvee = 0;
    AcquireSRWLockExclusive(&verrou_suivis);
    for (int i = 0; i < nb_suivis && !trouvee; i++) {
        if (suivis[i].fenetre == fenetre) {
            suivis[i].demandee_a = GetTickCount64();
            presente = suivis[i].presente;
            trouvee = 1;
        }
    }
    if (!trouvee && nb_suivis < MAX_FENETRES)
        suivis[nb_suivis++] = (BoutonSuivi){ .fenetre = fenetre, .demandee_a = GetTickCount64() };
    ReleaseSRWLockExclusive(&verrou_suivis);
    return presente;
}

// Range le relevé de la fenêtre, si elle est toujours suivie. Renvoie 1 si le constat retenu change.
static int noter_releve(const BoutonSuivi *releve)
{
    int change = 0;
    AcquireSRWLockExclusive(&verrou_suivis);
    for (int i = 0; i < nb_suivis; i++) {
        BoutonSuivi *s = &suivis[i];
        if (s->fenetre != releve->fenetre)
            continue;
        ConstatPastille constat = releve->dernier.constat;
        // Le bouton peut être en pleine animation : un changement doit être confirmé par le relevé suivant
        if (constat != PASTILLE_INCONNUE && constat == s->en_attente && s->presente != (constat == PASTILLE_PRESENTE)) {
            s->presente = !s->presente;
            change = 1;
        }
        s->en_attente = constat;
        s->dernier = releve->dernier;
        s->marque = releve->marque;
    }
    ReleaseSRWLockExclusive(&verrou_suivis);
    return change;
}

static DWORD WINAPI suivre_pastilles(LPVOID parametre)
{
    (void)parametre;
    static BoutonBarre boutons[MAX_BOUTONS];
    static BoutonSuivi a_relever[MAX_FENETRES];
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)))
        return 1;
    if (!ouvrir_releve_pastilles()) {
        printf("Pastilles des boutons de la barre des tâches : accessibilité indisponible\n");
        CoUninitialize();
        return 1;
    }
    LARGE_INTEGER frequence, debut, fin;
    QueryPerformanceFrequency(&frequence);
    int passages = 0;
    double cumul_ms = 0, plus_long_ms = 0;
    while (WaitForSingleObject(arret_pastilles, PERIODE_PASTILLES_MS) == WAIT_TIMEOUT) {
        ULONGLONG maintenant = GetTickCount64();
        int nb = 0;
        AcquireSRWLockExclusive(&verrou_suivis);
        for (int i = 0; i < nb_suivis; i++)
            if (maintenant - suivis[i].demandee_a < DELAI_OUBLI_MS)
                suivis[nb++] = suivis[i];
        nb_suivis = nb;
        memcpy(a_relever, suivis, (size_t)nb * sizeof suivis[0]);
        ReleaseSRWLockExclusive(&verrou_suivis);
        if (!nb)
            continue;
        QueryPerformanceCounter(&debut);
        int nb_boutons = lister_boutons(boutons, MAX_BOUTONS);
        for (int i = 0; i < nb; i++) {
            BoutonSuivi *s = &a_relever[i];
            uint8_t *image;
            int l, h;
            AcquireSRWLockExclusive(&verrou_recherche);
            s->dernier = relever_bouton(s->fenetre, boutons, nb_boutons, &s->dernier, &s->marque, &image, &l, &h);
            ReleaseSRWLockExclusive(&verrou_recherche);
            free(image);
            if (noter_releve(s)) {
                char nom[256];
                nommer_fenetre((uint64_t)(uintptr_t)s->fenetre, nom, sizeof nom);
                printf("Pastille %s sur le bouton de : %s\n",
                       s->dernier.constat == PASTILLE_PRESENTE ? "posée" : "retirée", nom);
            }
        }
        QueryPerformanceCounter(&fin);
        double duree = (double)(fin.QuadPart - debut.QuadPart) * 1000 / (double)frequence.QuadPart;
        passages++;
        cumul_ms += duree;
        plus_long_ms = max(plus_long_ms, duree);
    }
    if (passages)
        printf("Pastilles des boutons : %d relevé(s), %.1f ms en moyenne, %.1f ms au plus\n", passages,
               cumul_ms / passages, plus_long_ms);
    fermer_releve_pastilles();
    CoUninitialize();
    return 0;
}

int demarrer_pastilles_boutons(void)
{
    arret_pastilles = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil_pastilles = arret_pastilles ? CreateThread(NULL, 0, suivre_pastilles, NULL, 0, NULL) : NULL;
    return fil_pastilles != NULL;
}

void arreter_pastilles_boutons(void)
{
    if (!fil_pastilles)
        return;
    SetEvent(arret_pastilles);
    // Un Explorateur figé peut retenir le fil : l'événement n'est fermé que s'il a fini
    if (WaitForSingleObject(fil_pastilles, 5000) == WAIT_OBJECT_0)
        CloseHandle(arret_pastilles);
    CloseHandle(fil_pastilles);
    fil_pastilles = NULL;
    arret_pastilles = NULL;
}
