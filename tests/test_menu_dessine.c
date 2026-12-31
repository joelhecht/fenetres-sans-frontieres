// Tests du menu dessiné (menu_dessine.h), ouvert sur un bureau à part : rien ne s'affiche, ni souris ni clavier pris.
// Choix par une lettre, entrée éteinte, et noms donnés aux lecteurs d'écran.
// test_menu_dessine <dossier> : garde aussi une image du menu, en clair et en sombre, une entrée en surbrillance.
#include "menu_dessine.h"

#include <oleacc.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

#define MESSAGE_OUVRIR (WM_APP + 1)
#define MESSAGE_POIGNEE_MENU 0x01E1  // MN_GETHMENU
enum { OUVRIR = 1, SUSPENDRE, JOURNAL, A_PROPOS, QUITTER };

static HDESK bureau;
static HWND fenetre;
static HANDLE prete, fini;
static ThemePanneau theme = THEME_CLAIR;
static int suspendre_eteint, choix;

static void ouvrir(void)
{
    const POINT ou = { 200, 200 };
    HMENU menu = commencer_menu(theme, ou);
    ajouter_entree(menu, OUVRIR, 0xE8A7, L"Ouvrir Logiciel", 0);
    ajouter_entree(menu, SUSPENDRE, 0xE769, L"Suspendre le partage", suspendre_eteint ? MF_GRAYED : 0);
    ajouter_entree(menu, JOURNAL, 0xE8A5, L"Ouvrir le journal du jour", 0);
    ajouter_entree(menu, A_PROPOS, 0xE946, L"À propos", 0);
    ajouter_entree(menu, QUITTER, 0xE711, L"Quitter l'icône", 0);
    VERIFIER(!commencer_menu(theme, ou));
    choix = montrer_menu_dessine(menu, TPM_RETURNCMD, ou, fenetre);
    SetEvent(fini);
}

static LRESULT CALLBACK procedure(HWND f, UINT message, WPARAM wparam, LPARAM lparam)
{
    LRESULT resultat;
    if (message_du_menu(message, lparam, &resultat))
        return resultat;
    if (message == MESSAGE_OUVRIR) {
        ouvrir();
        return 0;
    }
    return DefWindowProcW(f, message, wparam, lparam);
}

static DWORD WINAPI tenir_la_fenetre(LPVOID parametre)
{
    (void)parametre;
    SetThreadDesktop(bureau);
    WNDCLASSW classe = { .lpfnWndProc = procedure, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"TestMenuDessine" };
    RegisterClassW(&classe);
    fenetre = CreateWindowExW(0, classe.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, NULL, NULL, classe.hInstance, NULL);
    SetEvent(prete);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
        DispatchMessageW(&msg);
    return 0;
}

static HWND ouvrir_et_attendre(void)
{
    ResetEvent(fini);
    choix = -1;
    PostMessageW(fenetre, MESSAGE_OUVRIR, 0, 0);
    for (int n = 0; n < 250; n++) {
        HWND menu = FindWindowW(L"#32768", NULL);
        if (menu && IsWindowVisible(menu))
            return menu;
        Sleep(20);
    }
    return NULL;
}

static int entree_en_surbrillance(HWND fenetre_menu)
{
    HMENU menu = (HMENU)SendMessageW(fenetre_menu, MESSAGE_POIGNEE_MENU, 0, 0);
    for (int i = 0; i < GetMenuItemCount(menu); i++)
        if (GetMenuState(menu, (UINT)i, MF_BYPOSITION) & MF_HILITE)
            return (int)GetMenuItemID(menu, i);
    return 0;
}

static int devient(HWND menu, int commande)
{
    for (int n = 0; n < 100 && entree_en_surbrillance(menu) != commande; n++)
        Sleep(20);
    return entree_en_surbrillance(menu) == commande;
}

// Renvoie la commande choisie, 0 si le menu s'est refermé sans choix, -1 s'il est resté ouvert
static int resultat_du_menu(HWND menu)
{
    if (WaitForSingleObject(fini, 2000) == WAIT_OBJECT_0)
        return choix;
    PostMessageW(menu, WM_KEYDOWN, VK_ESCAPE, 0);
    WaitForSingleObject(fini, 2000);
    return -1;
}

static int choisi_par(WCHAR lettre)
{
    HWND menu = ouvrir_et_attendre();
    PostMessageW(menu, WM_CHAR, lettre, 0);
    return resultat_du_menu(menu);
}

static void tester_lettres(void)
{
    VERIFIER(choisi_par(L's') == SUSPENDRE);
    VERIFIER(choisi_par(L'Q') == QUITTER);
    VERIFIER(choisi_par(L'à') == A_PROPOS);
    VERIFIER(choisi_par(L'z') == -1);
    // Comme dans tout menu de Windows, la lettre d'une ligne éteinte le referme sans rien choisir
    suspendre_eteint = 1;
    VERIFIER(choisi_par(L's') == 0);
    suspendre_eteint = 0;

    // Deux entrées commencent par « o » : l'une puis l'autre, sans choisir
    HWND menu = ouvrir_et_attendre();
    PostMessageW(menu, WM_CHAR, L'o', 0);
    VERIFIER(devient(menu, OUVRIR));
    PostMessageW(menu, WM_CHAR, L'o', 0);
    VERIFIER(devient(menu, JOURNAL));
    PostMessageW(menu, WM_CHAR, L'o', 0);
    VERIFIER(devient(menu, OUVRIR));
    PostMessageW(menu, WM_KEYDOWN, VK_RETURN, 0);
    VERIFIER(resultat_du_menu(menu) == OUVRIR);
}

static void tester_noms(void)
{
    static const WCHAR *const NOMS[] = { L"Ouvrir Logiciel", L"Suspendre le partage", L"Ouvrir le journal du jour",
                                         L"À propos", L"Quitter l'icône" };
    HWND menu = ouvrir_et_attendre();
    IAccessible *lu = NULL;
    VERIFIER(SUCCEEDED(AccessibleObjectFromWindow(menu, (DWORD)OBJID_CLIENT, &IID_IAccessible, (void **)&lu)) && lu);
    for (int i = 0; lu && i < (int)_countof(NOMS); i++) {
        VARIANT enfant = { .vt = VT_I4, .lVal = i + 1 };
        BSTR nom = NULL;
        lu->lpVtbl->get_accName(lu, enfant, &nom);
        const int juste = nom && wcscmp(nom, NOMS[i]) == 0;
        if (!juste)
            printf("Entrée %d : « %ls »\n", i, nom ? nom : L"");
        VERIFIER(juste);
        SysFreeString(nom);
    }
    if (lu)
        lu->lpVtbl->Release(lu);
    PostMessageW(menu, WM_KEYDOWN, VK_ESCAPE, 0);
    VERIFIER(resultat_du_menu(menu) == 0);
}

static void enregistrer_image(HWND menu, const WCHAR *chemin)
{
    RECT r;
    GetWindowRect(menu, &r);
    const int largeur = r.right - r.left, hauteur = r.bottom - r.top;
    BITMAPINFOHEADER forme = { .biSize = sizeof forme, .biWidth = largeur, .biHeight = hauteur, .biPlanes = 1, .biBitCount = 32,
                               .biSizeImage = (DWORD)(largeur * hauteur * 4) };
    HDC dc = CreateCompatibleDC(NULL);
    void *points;
    HBITMAP image = CreateDIBSection(dc, (BITMAPINFO *)&forme, DIB_RGB_COLORS, &points, NULL, 0);
    HGDIOBJ avant = SelectObject(dc, image);
    PrintWindow(menu, dc, PW_RENDERFULLCONTENT);
    GdiFlush();
    BITMAPFILEHEADER entete = { .bfType = 0x4D42, .bfOffBits = sizeof entete + sizeof forme };
    entete.bfSize = entete.bfOffBits + forme.biSizeImage;
    FILE *f = NULL;
    if (_wfopen_s(&f, chemin, L"wb") == 0 && f) {
        fwrite(&entete, sizeof entete, 1, f);
        fwrite(&forme, sizeof forme, 1, f);
        fwrite(points, forme.biSizeImage, 1, f);
        fclose(f);
    }
    SelectObject(dc, avant);
    DeleteObject(image);
    DeleteDC(dc);
}

static void garder_les_images(const WCHAR *dossier)
{
    suspendre_eteint = 1;
    for (int sombre = 0; sombre < 2; sombre++) {
        WCHAR chemin[MAX_PATH];
        theme = sombre ? THEME_SOMBRE : THEME_CLAIR;
        HWND menu = ouvrir_et_attendre();
        PostMessageW(menu, WM_CHAR, L'o', 0);
        devient(menu, OUVRIR);
        Sleep(300);
        swprintf(chemin, _countof(chemin), L"%ls\\menu_%ls.bmp", dossier, sombre ? L"sombre" : L"clair");
        enregistrer_image(menu, chemin);
        PostMessageW(menu, WM_KEYDOWN, VK_ESCAPE, 0);
        resultat_du_menu(menu);
    }
}

int wmain(int argc, WCHAR **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HIGHCONTRASTW contraste = { .cbSize = sizeof contraste };
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contraste, &contraste, 0);
    if (contraste.dwFlags & HCF_HIGHCONTRASTON) {
        printf("Contraste élevé : le menu est dessiné par Windows, rien à essayer\n");
        return 0;
    }
    WCHAR nom[64];
    swprintf(nom, _countof(nom), L"TestMenuDessine%lu", GetCurrentProcessId());
    bureau = CreateDesktopW(nom, NULL, NULL, 0, GENERIC_ALL, NULL);
    prete = CreateEventW(NULL, TRUE, FALSE, NULL);
    fini = CreateEventW(NULL, TRUE, FALSE, NULL);
    CloseHandle(CreateThread(NULL, 0, tenir_la_fenetre, NULL, 0, NULL));
    WaitForSingleObject(prete, 5000);
    if (!bureau || !SetThreadDesktop(bureau) || !fenetre || !ouvrir_et_attendre()) {
        printf("Menu impossible à ouvrir sur un bureau à part (erreur %lu)\n", GetLastError());
        return 1;
    }
    PostMessageW(FindWindowW(L"#32768", NULL), WM_KEYDOWN, VK_ESCAPE, 0);
    VERIFIER(WaitForSingleObject(fini, 2000) == WAIT_OBJECT_0 && choix == 0);
    // Après le changement de bureau : COM crée une fenêtre cachée, qui l'empêcherait
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (argc == 2)
        garder_les_images(argv[1]);
    else {
        tester_lettres();
        tester_noms();
    }
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
