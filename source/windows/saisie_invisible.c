#define COBJMACROS
#include "poste.h"

#include "saisie_invisible.h"

#include "entrees_windows.h"
#include "fenetres_windows.h"
#include "rejeu_distant.h"

#include <shobjidl.h>
#include <string.h>

#define CLASSE_SAISIE L"PartageFenetresSaisie"
#define MESSAGE_PASSAGE (WM_APP + 1)  // wParam : souris chez l'autre, lParam : clavier sur mes fenêtres
#define MESSAGE_APPUI (WM_APP + 2)    // wParam : sur une fenêtre de l'autre
#define MINUTEUR_TEXTE 1
// Le clavier tactile insère un texte en deux fois, le dernier caractère à part (sonde_saisie_invisible) : il est envoyé
// une fois complet
#define DELAI_TEXTE_MS 40
#define PERIODE_SUIVI_MS 150
// Une autre fenêtre peut passer devant le champ. Il redevient actif, mais sans se battre avec un programme insistant.
#define DELAI_ENTRE_PRISES_MS 500
#define MAX_PRISES 5
#define LARGEUR_CHAMP 300
#define HAUTEUR_CHAMP 40

static HANDLE fil = NULL, arret = NULL;
static DWORD identifiant_fil = 0;
static void (*envoyer_texte)(const WCHAR *texte, int nb_unites) = NULL;
static HWND volatile fenetre = NULL;
static volatile LONG clavier_suppose = -1;

// Le reste n'est lu et écrit que par le fil de la saisie
static HWND champ = NULL;
static WNDPROC procedure_edit = NULL;
static IFrameworkInputPane *volet = NULL;
static HWND remplacee = NULL;  // fenêtre active avant le champ
static int souris_chez_l_autre = 0, clavier_chez_l_autre = 0;
static int appui_chez_l_autre = 0;  // clavier chez l'autre par un clic, et pas seulement par le passage de la souris
static int clavier_affiche = 0;
static int composition = 0;  // un éditeur de méthode d'entrée compose un texte, pas encore choisi
static int prises = 0;
static ULONGLONG derniere_prise = 0;

int est_fenetre_de_saisie(HWND f)
{
    return f && f == fenetre;
}

static void envoyer_le_texte(void)
{
    static WCHAR texte[1024];
    KillTimer(fenetre, MINUTEUR_TEXTE);
    if (composition)
        return;
    int n = GetWindowTextW(champ, texte, (int)_countof(texte));
    if (n <= 0)
        return;
    SetWindowTextW(champ, L"");
    envoyer_texte(texte, n);
}

static LRESULT CALLBACK procedure_champ(HWND f, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_IME_STARTCOMPOSITION)
        composition = 1;
    LRESULT r = CallWindowProcW(procedure_edit, f, message, w, l);
    if (message == WM_IME_ENDCOMPOSITION) {
        composition = 0;
        SetTimer(fenetre, MINUTEUR_TEXTE, DELAI_TEXTE_MS, NULL);
    }
    return r;
}

static LRESULT CALLBACK procedure_saisie(HWND f, UINT message, WPARAM w, LPARAM l)
{
    switch (message) {
    case WM_SETFOCUS:
        SetFocus(champ);
        return 0;
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE && GetWindowTextLengthW(champ) > 0)
            SetTimer(f, MINUTEUR_TEXTE, DELAI_TEXTE_MS, NULL);
        return 0;
    case WM_TIMER:
        if (w == MINUTEUR_TEXTE)
            envoyer_le_texte();
        return 0;
    case WM_CLOSE:  // Alt+F4 arrivé jusqu'ici
        return 0;
    }
    return DefWindowProcW(f, message, w, l);
}

static int creer_champ(void)
{
    WNDCLASSW classe = { .lpfnWndProc = procedure_saisie, .hInstance = GetModuleHandleW(NULL),
                         .lpszClassName = CLASSE_SAISIE };
    RegisterClassW(&classe);
    HWND f = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, CLASSE_SAISIE, L"", WS_POPUP, 0, 0, LARGEUR_CHAMP,
                             HAUTEUR_CHAMP, NULL, NULL, classe.hInstance, NULL);
    if (!f)
        return 0;
    SetLayeredWindowAttributes(f, 0, 0, LWA_ALPHA);
    champ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, LARGEUR_CHAMP,
                            HAUTEUR_CHAMP, f, NULL, classe.hInstance, NULL);
    if (!champ) {
        DestroyWindow(f);
        return 0;
    }
    procedure_edit = (WNDPROC)SetWindowLongPtrW(champ, GWLP_WNDPROC, (LONG_PTR)procedure_champ);
    InterlockedExchangePointer((PVOID volatile *)&fenetre, f);
    return 1;
}

static int lire_clavier_affiche(void)
{
    LONG suppose = InterlockedCompareExchange(&clavier_suppose, 0, 0);
    if (suppose >= 0)
        return suppose != 0;
    RECT r = { 0 };
    return volet && SUCCEEDED(IFrameworkInputPane_Location(volet, &r)) && !IsRectEmpty(&r);
}

// Le clavier visuel suit l'écran de la fenêtre active, et peut rester sur un écran virtuel une fois cette fenêtre partie
static int clavier_sur_un_ecran_virtuel(POINT *centre)
{
    RECT r = { 0 };
    if (!volet || FAILED(IFrameworkInputPane_Location(volet, &r)) || IsRectEmpty(&r))
        return 0;
    *centre = (POINT){ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    return point_sur_un_ecran_virtuel(*centre);
}

// Changer de fenêtre active pendant un geste l'interromprait (glisser, redimensionnement)
static int bouton_tenu(void)
{
    return gauche_d_ici_chez_l_autre() || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
           (GetAsyncKeyState(VK_RBUTTON) & 0x8000) || (GetAsyncKeyState(VK_MBUTTON) & 0x8000);
}

static void prendre(HWND devant)
{
    MONITORINFO ecran = { .cbSize = sizeof ecran };
    // Sur l'écran du clavier visuel, pour qu'il n'en change pas
    POINT centre;
    GetMonitorInfoW(clavier_sur_un_ecran_virtuel(&centre) ? MonitorFromPoint(centre, MONITOR_DEFAULTTOPRIMARY)
                                                          : MonitorFromWindow(devant, MONITOR_DEFAULTTOPRIMARY), &ecran);
    remplacee = devant;
    prises++;
    derniere_prise = GetTickCount64();
    SetWindowPos(fenetre, NULL, (ecran.rcWork.left + ecran.rcWork.right - LARGEUR_CHAMP) / 2, ecran.rcWork.top,
                 LARGEUR_CHAMP, HAUTEUR_CHAMP, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    activer_fenetre(fenetre);
    char nom[256];
    nommer_fenetre((uint64_t)(uintptr_t)devant, nom, sizeof nom);
    printf("Clavier tactile : champ invisible %s, à la place de %s\n",
           GetForegroundWindow() == fenetre ? "actif" : "PAS ACTIVÉ", nom);
}

static void rendre(void)
{
    envoyer_le_texte();
    if (GetForegroundWindow() == fenetre) {
        if (IsWindow(remplacee) && IsWindowVisible(remplacee) && !IsIconic(remplacee))
            SetForegroundWindow(remplacee);
        else
            remplacer_miroir_actif(NULL, NULL);
        printf("Clavier tactile : la fenêtre remplacée par le champ invisible %s\n",
               GetForegroundWindow() == remplacee ? "est de nouveau active" : "n'est plus là, une autre est active");
    }
    ShowWindow(fenetre, SW_HIDE);
    remplacee = NULL;
}

static void avancer(void)
{
    int affiche = souris_chez_l_autre && lire_clavier_affiche();
    if (affiche != clavier_affiche) {
        clavier_affiche = affiche;
        if (souris_chez_l_autre)
            printf("Clavier tactile %s, souris de ce poste sur les écrans de l'autre\n", affiche ? "affiché" : "fermé");
    }
    if (!affiche || !clavier_chez_l_autre || souris_de_l_autre_ici()) {
        prises = 0;
        if (IsWindowVisible(fenetre))
            rendre();
        return;
    }
    HWND devant = GetForegroundWindow();
    if (!devant || devant == fenetre || bouton_tenu() || prises >= MAX_PRISES ||
        GetTickCount64() - derniere_prise < DELAI_ENTRE_PRISES_MS)
        return;
    // L'autre poste vient d'activer une fenêtre d'ici, pour lui : elle garde le clavier jusqu'au prochain geste d'ici
    if (curseur_mene_par_l_autre())
        return;
    // La souris va peut-être cliquer le clavier visuel, pour une fenêtre d'ici : le champ le ferait changer d'écran
    POINT centre;
    if (!appui_chez_l_autre && clavier_sur_un_ecran_virtuel(&centre))
        return;
    prendre(devant);
}

static DWORD WINAPI faire_vivre_saisie(LPVOID pret)
{
    MSG msg;
    PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);
    int com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    HRESULT hr = CoCreateInstance(&CLSID_FrameworkInputPane, NULL, CLSCTX_INPROC_SERVER, &IID_IFrameworkInputPane,
                                  (void **)&volet);
    if (FAILED(hr)) {
        volet = NULL;
        printf("Clavier tactile : affichage illisible (0x%08lx), ses émojis n'iront pas à l'autre poste\n",
               (unsigned long)hr);
    }
    int cree = creer_champ();
    SetEvent((HANDLE)pret);
    while (cree) {
        // La souris chez l'autre, rien ne prévient que le clavier tactile s'ouvre ou qu'une fenêtre passe devant
        if (MsgWaitForMultipleObjects(1, &arret, FALSE, souris_chez_l_autre ? PERIODE_SUIVI_MS : INFINITE,
                                      QS_ALLINPUT) == WAIT_OBJECT_0)
            break;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (!msg.hwnd && msg.message == MESSAGE_PASSAGE) {
                souris_chez_l_autre = msg.wParam != 0;
                clavier_chez_l_autre = msg.wParam && !msg.lParam;
                appui_chez_l_autre = 0;
            } else if (!msg.hwnd && msg.message == MESSAGE_APPUI) {
                clavier_chez_l_autre = appui_chez_l_autre = msg.wParam != 0;
            } else {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        avancer();
    }
    if (cree) {
        if (IsWindowVisible(fenetre))
            rendre();
        DestroyWindow((HWND)InterlockedExchangePointer((PVOID volatile *)&fenetre, NULL));
    }
    champ = NULL;
    souris_chez_l_autre = clavier_chez_l_autre = appui_chez_l_autre = clavier_affiche = composition = prises = 0;
    if (volet)
        IFrameworkInputPane_Release(volet);
    volet = NULL;
    if (com)
        CoUninitialize();
    return 0;
}

void noter_passage_pour_saisie(int sur_l_autre, int clavier_sur_mes_fenetres)
{
    if (fil)
        PostThreadMessageW(identifiant_fil, MESSAGE_PASSAGE, (WPARAM)(sur_l_autre != 0),
                           (LPARAM)(clavier_sur_mes_fenetres != 0));
}

void noter_appui_pour_saisie(int sur_fenetre_de_l_autre)
{
    if (fil)
        PostThreadMessageW(identifiant_fil, MESSAGE_APPUI, (WPARAM)(sur_fenetre_de_l_autre != 0), 0);
}

void supposer_clavier_tactile(int affiche)
{
    InterlockedExchange(&clavier_suppose, affiche);
}

int simuler_insertion_de_texte(const WCHAR *texte)
{
    HWND f = fenetre;
    size_t n = wcslen(texte);
    WCHAR debut[256];
    if (!f || GetForegroundWindow() != f || n == 0 || n >= _countof(debut))
        return 0;
    // Tout d'un bloc, sauf le dernier caractère (constaté, sonde_saisie_invisible)
    memcpy(debut, texte, n * sizeof *debut);
    debut[n - 1] = 0;
    HWND edit = GetWindow(f, GW_CHILD);
    if (n > 1)
        SendMessageW(edit, EM_REPLACESEL, TRUE, (LPARAM)debut);
    SendMessageW(edit, WM_CHAR, texte[n - 1], 0);
    return 1;
}

int demarrer_saisie_invisible(void (*envoyer)(const WCHAR *texte, int nb_unites))
{
    envoyer_texte = envoyer;
    arret = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE pret = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil = arret && pret ? CreateThread(NULL, 0, faire_vivre_saisie, pret, 0, &identifiant_fil) : NULL;
    if (fil)
        WaitForSingleObject(pret, INFINITE);
    if (pret)
        CloseHandle(pret);
    return fil && fenetre;
}

void arreter_saisie_invisible(void)
{
    if (!fil)
        return;
    SetEvent(arret);
    if (WaitForSingleObject(fil, 5000) == WAIT_OBJECT_0)
        CloseHandle(arret);
    CloseHandle(fil);
    fil = arret = NULL;
}
