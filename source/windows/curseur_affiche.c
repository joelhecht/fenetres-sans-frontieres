// Curseur dessiné : quand le vrai curseur est sur un écran que personne ne voit, cette fenêtre montre
// sa forme actuelle à l'endroit correspondant de la zone d'affichage.
#include "fenetres_windows.h"

#include <stdlib.h>

#define CLASSE_CURSEUR L"PartageFenetresCurseur"
#define COTE_CURSEUR_DESSINE 64
#define MINUTEUR_FORME 1
// Couleur que Windows rend transparente autour du dessin du curseur
#define COULEUR_TRANSPARENTE RGB(255, 0, 255)

typedef struct {
    HCURSOR forme;
    POINT point_chaud;  // point du dessin qui désigne la position du curseur
    POINT position;
    int visible;
} EtatCurseur;

static void appliquer_position(HWND fenetre, const EtatCurseur *etat)
{
    SetWindowPos(fenetre, HWND_TOPMOST, etat->position.x - etat->point_chaud.x, etat->position.y - etat->point_chaud.y,
                 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | (etat->visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
}

static void relire_forme(HWND fenetre, EtatCurseur *etat)
{
    CURSORINFO info = { .cbSize = sizeof info };
    if (!GetCursorInfo(&info) || info.hCursor == etat->forme)
        return;
    etat->forme = info.hCursor;
    etat->point_chaud.x = etat->point_chaud.y = 0;
    ICONINFO icone;
    if (info.hCursor && GetIconInfo(info.hCursor, &icone)) {
        etat->point_chaud.x = (LONG)icone.xHotspot;
        etat->point_chaud.y = (LONG)icone.yHotspot;
        if (icone.hbmMask)
            DeleteObject(icone.hbmMask);
        if (icone.hbmColor)
            DeleteObject(icone.hbmColor);
    }
    if (etat->visible)
        appliquer_position(fenetre, etat);
    InvalidateRect(fenetre, NULL, FALSE);
}

static LRESULT CALLBACK procedure_curseur(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    EtatCurseur *etat = (EtatCurseur *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
    switch (message) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED:
        return 0;
    case WM_TIMER:
        if (etat && wparam == MINUTEUR_FORME)
            relire_forme(fenetre, etat);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(fenetre, &ps);
        RECT client;
        GetClientRect(fenetre, &client);
        HBRUSH fond = CreateSolidBrush(COULEUR_TRANSPARENTE);
        FillRect(dc, &client, fond);
        DeleteObject(fond);
        if (etat && etat->forme)
            DrawIconEx(dc, 0, 0, etat->forme, 0, 0, 0, NULL, DI_NORMAL);
        EndPaint(fenetre, &ps);
        return 0;
    }
    case WM_DESTROY:
        SetWindowLongPtrW(fenetre, GWLP_USERDATA, 0);
        free(etat);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

HWND creer_curseur_affiche(HINSTANCE instance)
{
    WNDCLASSW classe = {
        .lpfnWndProc = procedure_curseur,
        .hInstance = instance,
        .lpszClassName = CLASSE_CURSEUR,
    };
    RegisterClassW(&classe);
    EtatCurseur *etat = calloc(1, sizeof *etat);
    if (!etat)
        return NULL;
    HWND fenetre = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                                   CLASSE_CURSEUR, L"", WS_POPUP, 0, 0, COTE_CURSEUR_DESSINE, COTE_CURSEUR_DESSINE,
                                   NULL, NULL, instance, NULL);
    if (!fenetre) {
        free(etat);
        return NULL;
    }
    SetLayeredWindowAttributes(fenetre, COULEUR_TRANSPARENTE, 0, LWA_COLORKEY);
    SetWindowLongPtrW(fenetre, GWLP_USERDATA, (LONG_PTR)etat);
    SetTimer(fenetre, MINUTEUR_FORME, 30, NULL);
    return fenetre;
}

void placer_curseur_affiche(HWND curseur, POINT position, int visible)
{
    EtatCurseur *etat = (EtatCurseur *)GetWindowLongPtrW(curseur, GWLP_USERDATA);
    if (!etat)
        return;
    if (visible == etat->visible && position.x == etat->position.x && position.y == etat->position.y)
        return;
    etat->position = position;
    etat->visible = visible;
    appliquer_position(curseur, etat);
}
