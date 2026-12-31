#define COBJMACROS
#include "fenetres_windows.h"

#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

int a_un_bouton(uint32_t style_etendu, int possedee)
{
    if (style_etendu & WS_EX_APPWINDOW)
        return 1;
    return !possedee && !(style_etendu & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE));
}

// Le plus long début du texte qui tient dans la taille, zéro final compris, sans couper un caractère : une paire
// d'unités UTF-16 (caractère hors du plan de base) ne se sépare pas
static void vers_utf8_tronque(const WCHAR *texte, int longueur, char *sortie, size_t taille)
{
    sortie[0] = 0;
    if (taille == 0)
        return;
    while (longueur > 0) {
        int n = WideCharToMultiByte(CP_UTF8, 0, texte, longueur, NULL, 0, NULL, NULL);
        if (n > 0 && (size_t)n < taille) {
            WideCharToMultiByte(CP_UTF8, 0, texte, longueur, sortie, n, NULL, NULL);
            sortie[n] = 0;
            return;
        }
        longueur--;
        if (longueur > 0 && IS_HIGH_SURROGATE(texte[longueur - 1]))
            longueur--;
    }
}

void titre_en_utf8(const WCHAR *titre, char *texte, size_t taille)
{
    // Au plus 4 octets par unité : au-delà de ce nombre d'unités, le titre ne peut pas tenir
    int longueur = (int)wcsnlen(titre, taille);
    vers_utf8_tronque(titre, longueur, texte, taille);
}

void nom_du_programme(const WCHAR *chemin, char *nom, size_t taille)
{
    const WCHAR *debut = chemin;
    for (const WCHAR *p = chemin; *p; p++)
        if (*p == L'\\' || *p == L'/')
            debut = p + 1;
    const WCHAR *point = wcsrchr(debut, L'.');
    int longueur = point ? (int)(point - debut) : (int)wcslen(debut);
    vers_utf8_tronque(debut, longueur, nom, taille);
}

void deduire_opacite(const uint8_t *sur_noir, const uint8_t *sur_blanc, size_t nb_pixels, uint8_t *bgra)
{
    for (size_t i = 0; i < nb_pixels; i++) {
        const uint8_t *n = sur_noir + i * 4, *b = sur_blanc + i * 4;
        // Sur blanc, chaque composante gagne (255 - opacité) : l'écart moyen donne la transparence
        int ecart = ((b[0] - n[0]) + (b[1] - n[1]) + (b[2] - n[2]) + 1) / 3;
        int opacite = 255 - (ecart < 0 ? 0 : ecart > 255 ? 255 : ecart);
        uint8_t *sortie = bgra + i * 4;
        for (int c = 0; c < 3; c++) {
            int v = opacite ? (n[c] * 255 + opacite / 2) / opacite : 0;
            sortie[c] = (uint8_t)(v > 255 ? 255 : v);
        }
        sortie[3] = (uint8_t)opacite;
    }
}

// Niveau d'intégrité haut ou plus (programme lancé en administrateur, service). Faux si le jeton est illisible.
static int processus_eleve(HANDLE processus)
{
    HANDLE jeton = NULL;
    if (!OpenProcessToken(processus, TOKEN_QUERY, &jeton))
        return 0;
    BYTE tampon[64];
    DWORD taille = 0;
    int eleve = 0;
    if (GetTokenInformation(jeton, TokenIntegrityLevel, tampon, sizeof tampon, &taille)) {
        PSID sid = ((TOKEN_MANDATORY_LABEL *)tampon)->Label.Sid;
        eleve = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1) >= SECURITY_MANDATORY_HIGH_RID;
    }
    CloseHandle(jeton);
    return eleve;
}

// Chemin du fichier exécutable du processus de la fenêtre, et s'il est élevé
static int examiner_processus(HWND fenetre, WCHAR *chemin, DWORD taille, int *eleve)
{
    *eleve = 0;
    DWORD processus = 0;
    GetWindowThreadProcessId(fenetre, &processus);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus);
    if (!p)
        return 0;
    BOOL lu = QueryFullProcessImageNameW(p, 0, chemin, &taille);
    *eleve = processus_eleve(p);
    CloseHandle(p);
    return lu;
}

int fenetre_d_un_programme_eleve(HWND fenetre)
{
    WCHAR chemin[MAX_PATH];
    int eleve;
    examiner_processus(fenetre, chemin, MAX_PATH, &eleve);
    return eleve;
}

// --- Applications du Store

// Leurs fenêtres appartiennent à ce programme de Windows, qui n'a ni leur nom ni leur icône
#define PROGRAMME_HOTE L"ApplicationFrameHost.exe"
#define NB_APPLICATIONS_GARDEES 16

typedef struct {
    WCHAR identite[129];
    char nom[TAILLE_MAX_PROGRAMME];
    int a_une_icone;
    uint8_t icone[COTE_ICONE_ENVOYEE * COTE_ICONE_ENVOYEE * 4];
} ApplicationStore;

// Gardées : l'identité d'une fenêtre est relevée plusieurs fois par seconde, par plusieurs fils
static SRWLOCK verrou_applications = SRWLOCK_INIT;
static ApplicationStore applications[NB_APPLICATIONS_GARDEES];
static int nb_applications = 0, prochaine_application = 0;

// Nom et icône que Windows montre pour l'application dans le menu Démarrer
static void demander_application(ApplicationStore *a)
{
    WCHAR chemin[160];
    swprintf_s(chemin, _countof(chemin), L"shell:AppsFolder\\%ls", a->identite);
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IShellItem *element = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(chemin, NULL, &IID_IShellItem, (void **)&element)) && element) {
        WCHAR *nom = NULL;
        if (SUCCEEDED(IShellItem_GetDisplayName(element, SIGDN_NORMALDISPLAY, &nom)) && nom) {
            vers_utf8_tronque(nom, (int)wcslen(nom), a->nom, sizeof a->nom);
            CoTaskMemFree(nom);
        }
        IShellItemImageFactory *images = NULL;
        HBITMAP image = NULL;
        SIZE taille = { COTE_ICONE_ENVOYEE, COTE_ICONE_ENVOYEE };
        if (SUCCEEDED(IShellItem_QueryInterface(element, &IID_IShellItemImageFactory, (void **)&images)) && images) {
            if (SUCCEEDED(IShellItemImageFactory_GetImage(images, taille, SIIGBF_ICONONLY, &image)) && image) {
                BITMAPINFO info = { .bmiHeader = { .biSize = sizeof info.bmiHeader, .biWidth = COTE_ICONE_ENVOYEE,
                                                   .biHeight = -COTE_ICONE_ENVOYEE, .biPlanes = 1, .biBitCount = 32 } };
                HDC dc = GetDC(NULL);
                a->a_une_icone =
                    GetDIBits(dc, image, 0, COTE_ICONE_ENVOYEE, a->icone, &info, DIB_RGB_COLORS) == COTE_ICONE_ENVOYEE;
                ReleaseDC(NULL, dc);
                // Couleurs prémultipliées par l'opacité : ramenées à l'opacité ordinaire
                for (size_t i = 0; i < sizeof a->icone; i += 4)
                    for (int c = 0; c < 3 && a->icone[i + 3]; c++)
                        a->icone[i + c] = (uint8_t)min(255, (a->icone[i + c] * 255 + a->icone[i + 3] / 2) / a->icone[i + 3]);
                DeleteObject(image);
            }
            IShellItemImageFactory_Release(images);
        }
        IShellItem_Release(element);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}

// Application du Store dont la fenêtre est celle du programme hôte. Renvoie 0 si la fenêtre n'en est pas une.
static int application_store(HWND fenetre, const WCHAR *chemin, ApplicationStore *application)
{
    const WCHAR *programme = wcsrchr(chemin, L'\\');
    WCHAR identite[129];
    if (!programme || _wcsicmp(programme + 1, PROGRAMME_HOTE) != 0 ||
        !lire_application_fenetre(fenetre, identite, _countof(identite)) || !identite[0])
        return 0;
    AcquireSRWLockExclusive(&verrou_applications);
    const ApplicationStore *trouvee = NULL;
    for (int i = 0; i < nb_applications && !trouvee; i++)
        if (wcscmp(applications[i].identite, identite) == 0)
            trouvee = &applications[i];
    if (!trouvee) {
        ApplicationStore *a = &applications[prochaine_application];
        prochaine_application = (prochaine_application + 1) % NB_APPLICATIONS_GARDEES;
        nb_applications = min(nb_applications + 1, NB_APPLICATIONS_GARDEES);
        memset(a, 0, sizeof *a);
        wcscpy_s(a->identite, _countof(a->identite), identite);
        demander_application(a);
        trouvee = a;
    }
    *application = *trouvee;
    ReleaseSRWLockExclusive(&verrou_applications);
    return 1;
}

void relever_identite_fenetre(HWND fenetre, IdentiteFenetre *identite)
{
    identite->identifiant = (uint64_t)(uintptr_t)fenetre;
    WCHAR titre[TAILLE_MAX_TITRE];
    // InternalGetWindowText lit le titre gardé par Windows, sans attendre la fenêtre
    if (!InternalGetWindowText(fenetre, titre, (int)_countof(titre)))
        titre[0] = 0;
    titre_en_utf8(titre, identite->titre, sizeof identite->titre);
    WCHAR chemin[MAX_PATH];
    int eleve;
    if (examiner_processus(fenetre, chemin, MAX_PATH, &eleve)) {
        ApplicationStore application;
        if (application_store(fenetre, chemin, &application) && application.nom[0])
            strcpy_s(identite->programme, sizeof identite->programme, application.nom);
        else
            nom_du_programme(chemin, identite->programme, sizeof identite->programme);
    } else {
        identite->programme[0] = 0;
    }
    uint32_t style_etendu = (uint32_t)GetWindowLongPtrW(fenetre, GWL_EXSTYLE);
    int bouton = a_un_bouton(style_etendu, GetWindow(fenetre, GW_OWNER) != NULL);
    identite->drapeaux = (bouton ? IDENTITE_BARRE_DES_TACHES : 0) | (eleve ? IDENTITE_ELEVEE : 0);
}

// Icône de la fenêtre elle-même, demandée avec un délai pour ne pas rester bloqué sur une application qui ne
// répond plus, puis celle de sa classe
static HICON icone_de_la_fenetre(HWND fenetre)
{
    static const WPARAM TAILLES[] = { ICON_BIG, ICON_SMALL2, ICON_SMALL };
    for (size_t i = 0; i < _countof(TAILLES); i++) {
        DWORD_PTR icone = 0;
        if (SendMessageTimeoutW(fenetre, WM_GETICON, TAILLES[i], 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 100, &icone) &&
            icone)
            return (HICON)icone;
    }
    HICON icone = (HICON)GetClassLongPtrW(fenetre, GCLP_HICON);
    return icone ? icone : (HICON)GetClassLongPtrW(fenetre, GCLP_HICONSM);
}

// Dessine l'icône sur un fond uni, dans une image de ce côté
static int rendre_icone(HICON icone, COLORREF fond, int cote, uint8_t *pixels)
{
    BITMAPINFO info = { 0 };
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = cote;
    info.bmiHeader.biHeight = -cote;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dc || !image) {
        if (image)
            DeleteObject(image);
        if (dc)
            DeleteDC(dc);
        return 0;
    }
    HGDIOBJ ancienne = SelectObject(dc, image);
    RECT tout = { 0, 0, cote, cote };
    HBRUSH pinceau = CreateSolidBrush(fond);
    FillRect(dc, &tout, pinceau);
    DeleteObject(pinceau);
    int dessinee = DrawIconEx(dc, 0, 0, icone, cote, cote, 0, NULL, DI_NORMAL);
    GdiFlush();
    memcpy(pixels, bits, (size_t)cote * cote * 4);
    SelectObject(dc, ancienne);
    DeleteObject(image);
    DeleteDC(dc);
    return dessinee;
}

int pixels_de_l_icone(HICON icone, int cote, uint8_t *pixels)
{
    // L'opacité de l'icône ne se lit pas directement pour toutes les icônes (anciennes icônes à masque) : elle se
    // déduit de deux rendus
    uint8_t sur_noir[COTE_ICONE_ENVOYEE * COTE_ICONE_ENVOYEE * 4];
    uint8_t sur_blanc[COTE_ICONE_ENVOYEE * COTE_ICONE_ENVOYEE * 4];
    if (cote > COTE_ICONE_ENVOYEE || !rendre_icone(icone, RGB(0, 0, 0), cote, sur_noir) ||
        !rendre_icone(icone, RGB(255, 255, 255), cote, sur_blanc))
        return 0;
    deduire_opacite(sur_noir, sur_blanc, (size_t)cote * cote, pixels);
    return 1;
}

int relever_icone_fenetre(HWND fenetre, uint8_t *pixels)
{
    HICON icone = icone_de_la_fenetre(fenetre);
    HICON a_detruire = NULL;
    if (!icone) {
        // Comme la barre des tâches : l'icône de l'application du Store, sinon celle du programme
        WCHAR chemin[MAX_PATH];
        SHFILEINFOW info = { 0 };
        int eleve;
        if (examiner_processus(fenetre, chemin, MAX_PATH, &eleve)) {
            ApplicationStore application;
            if (application_store(fenetre, chemin, &application) && application.a_une_icone) {
                memcpy(pixels, application.icone, sizeof application.icone);
                return 1;
            }
            if (SHGetFileInfoW(chemin, 0, &info, sizeof info, SHGFI_ICON | SHGFI_LARGEICON))
                icone = a_detruire = info.hIcon;
        }
    }
    if (!icone)
        return 0;
    int rendue = pixels_de_l_icone(icone, COTE_ICONE_ENVOYEE, pixels);
    if (a_detruire)
        DestroyIcon(a_detruire);
    return rendue;
}
