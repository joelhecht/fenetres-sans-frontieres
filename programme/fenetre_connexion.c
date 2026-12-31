// Fenêtre de « Se connecter » (fenetre_connexion.h). De vrais contrôles, dont seul l'aspect est dessiné ici.
#include "fenetre_connexion.h"

#include "dessin_panneau.h"
#include "textes.h"

#include <commctrl.h>

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// ID_PRECISION : temps restant pendant l'attente, suite d'un abandon après un échec
enum { ID_TITRE = 220, ID_TEXTE = 221, ID_BARRE = 222, ID_PRECISION = 223 };
// Mesures à 96 points par pouce
enum { LARGEUR = 460, MARGE = 20, HAUTEUR_BARRE = 4 };
#define MINUTEUR 1
#define PERIODE_MS 200

static struct {
    HWND fenetre, survole;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond;
    const SuiviConnexion *suivi;
    int avancement, en_echec, fermee;
} f;

static int e(int mesure)
{
    return a_l_echelle(&f.polices, mesure);
}

static LRESULT CALLBACK suivre_controle(HWND controle, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR donnees)
{
    (void)donnees;
    if (message == WM_MOUSEMOVE && f.survole != controle) {
        TRACKMOUSEEVENT sortie = { .cbSize = sizeof sortie, .dwFlags = TME_LEAVE, .hwndTrack = controle };
        TrackMouseEvent(&sortie);
        f.survole = controle;
        InvalidateRect(controle, NULL, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        f.survole = NULL;
        InvalidateRect(controle, NULL, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(controle, suivre_controle, id);
    }
    return DefSubclassProc(controle, message, wparam, lparam);
}

static void creer(const WCHAR *classe, const WCHAR *texte, DWORD style, int id)
{
    HWND controle = CreateWindowExW(0, classe, texte, WS_CHILD | style, 0, 0, 0, 0, f.fenetre, (HMENU)(INT_PTR)id, NULL, NULL);
    if (style & WS_TABSTOP)
        SetWindowSubclass(controle, suivre_controle, 1, 0);
}

static HFONT police_de(int id)
{
    return f.polices.polices[id == ID_TITRE ? POLICE_RESUME : id == ID_PRECISION ? POLICE_PETITE : POLICE_TEXTE];
}

// Place un contrôle sur toute la largeur, à la hauteur de son texte sauf si elle est donnée. Renvoie son bas.
static int empiler(int id, int y, int hauteur)
{
    HWND controle = GetDlgItem(f.fenetre, id);
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    GetWindowTextW(controle, texte, _countof(texte));
    const int largeur = e(LARGEUR - 2 * MARGE);
    if (!hauteur)
        hauteur = mesurer_texte(f.fenetre, police_de(id), texte, largeur).cy;
    SetWindowPos(controle, NULL, e(MARGE), y, largeur, hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    return y + hauteur;
}

// Place les contrôles et renvoie la hauteur de l'intérieur
static int disposer(void)
{
    static const int ATTENTE[] = { BOUTON_ANNULER }, ECHEC[] = { BOUTON_ABANDONNER, BOUTON_RETENTER };
    int y = empiler(ID_TITRE, e(18), 0) + e(8);
    y = empiler(ID_TEXTE, y, 0) + e(f.en_echec ? 8 : 16);
    if (!f.en_echec)
        y = empiler(ID_BARRE, y, e(HAUTEUR_BARRE)) + e(8);
    y = empiler(ID_PRECISION, y, 0) + e(20);
    const RECT place = { e(MARGE), y, e(LARGEUR - MARGE), 0 };
    return placer_boutons_du_bas(f.fenetre, &f.polices, f.en_echec ? ECHEC : ATTENTE,
                                 f.en_echec ? _countof(ECHEC) : _countof(ATTENTE), place) + e(MARGE);
}

// Au milieu de zone, à la taille de son contenu
static void ajuster(const RECT *zone)
{
    RECT cadre = { 0, 0, e(LARGEUR), disposer() };
    AdjustWindowRectExForDpi(&cadre, (DWORD)GetWindowLongPtrW(f.fenetre, GWL_STYLE), FALSE,
                             (DWORD)GetWindowLongPtrW(f.fenetre, GWL_EXSTYLE), f.polices.ppp);
    const int largeur = cadre.right - cadre.left, hauteur = cadre.bottom - cadre.top;
    SetWindowPos(f.fenetre, NULL, (zone->left + zone->right - largeur) / 2, (zone->top + zone->bottom - hauteur) / 2, largeur,
                 hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    RedrawWindow(f.fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void dessiner_element(const DRAWITEMSTRUCT *element)
{
    const Couleurs *c = &f.couleurs;
    const int id = (int)element->CtlID;
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, c->fond))
        return;
    const RECT r = { 0, 0, d.largeur, d.hauteur };
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    GetWindowTextW(element->hwndItem, texte, _countof(texte));
    if (element->CtlType == ODT_BUTTON) {
        dessiner_bouton_texte(&d, c, &f.polices, r, texte,
                              id == BOUTON_RETENTER               ? BOUTON_PRINCIPAL
                              : element->itemState & ODS_SELECTED ? BOUTON_EFFACE
                              : f.survole == element->hwndItem    ? BOUTON_SURVOLE
                                                                  : BOUTON_ORDINAIRE);
        if (GetFocus() == element->hwndItem && !(SendMessageW(element->hwndItem, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            dessiner_cadre_clavier(&d, c, &f.polices, r);
    } else if (id == ID_BARRE) {
        dessiner_arrondi(&d, r, d.hauteur / 2, c->trait, c->trait);
        const int faite = MulDiv(d.largeur, f.avancement, 1000);
        // Moins longue que haute, elle n'aurait plus de bouts ronds
        if (faite >= d.hauteur)
            dessiner_arrondi(&d, (RECT){ 0, 0, faite, d.hauteur }, d.hauteur / 2, c->accent, c->accent);
    } else {
        dessiner_texte(&d, police_de(id), id == ID_PRECISION ? c->discret : c->texte, texte, r, DT_LEFT | DT_WORDBREAK);
    }
    finir_dessin(&d);
}

// Renvoie 1 si le texte a changé
static int ecrire(int id, const WCHAR *texte)
{
    WCHAR avant[TAILLE_TEXTE_MONTRE];
    GetDlgItemTextW(f.fenetre, id, avant, _countof(avant));
    if (wcscmp(avant, texte) == 0)
        return 0;
    SetDlgItemTextW(f.fenetre, id, texte);
    return 1;
}

static void montrer_page(int en_echec)
{
    static const struct { int id, attente, echec; } CONTROLES[] = {
        { ID_TITRE, 1, 1 },       { ID_TEXTE, 1, 1 },        { ID_PRECISION, 1, 1 },     { ID_BARRE, 1, 0 },
        { BOUTON_ANNULER, 1, 0 }, { BOUTON_RETENTER, 0, 1 }, { BOUTON_ABANDONNER, 0, 1 },
    };
    f.en_echec = en_echec;
    for (int i = 0; i < (int)_countof(CONTROLES); i++)
        ShowWindow(GetDlgItem(f.fenetre, CONTROLES[i].id),
                   (en_echec ? CONTROLES[i].echec : CONTROLES[i].attente) ? SW_SHOWNA : SW_HIDE);
    SetFocus(GetDlgItem(f.fenetre, en_echec ? BOUTON_RETENTER : BOUTON_ANNULER));
}

static void ajuster_sur_place(void)
{
    RECT ou;
    GetWindowRect(f.fenetre, &ou);
    ajuster(&ou);
}

void montrer_attente(const WCHAR *titre, const WCHAR *texte, const WCHAR *reste, int avancement)
{
    const int change = f.en_echec;
    if (change)
        montrer_page(0);
    // Le temps restant tient toujours sur une ligne : il ne déplace rien
    ecrire(ID_PRECISION, reste);
    if (ecrire(ID_TITRE, titre) + ecrire(ID_TEXTE, texte) + change)
        ajuster_sur_place();
    if (avancement != f.avancement) {
        f.avancement = avancement;
        InvalidateRect(GetDlgItem(f.fenetre, ID_BARRE), NULL, FALSE);
    }
}

void montrer_echec(const WCHAR *titre, const WCHAR *raison, const WCHAR *suite)
{
    montrer_page(1);
    ecrire(ID_TITRE, titre);
    ecrire(ID_TEXTE, raison);
    ecrire(ID_PRECISION, suite);
    ajuster_sur_place();
    SetForegroundWindow(f.fenetre);
}

void fermer_connexion(void)
{
    // Rallumé avant la fermeture, le parent reprend le premier plan
    HWND parent = GetWindow(f.fenetre, GW_OWNER);
    if (parent)
        EnableWindow(parent, TRUE);
    DestroyWindow(f.fenetre);
}

static void repondre(int id)
{
    // Entrée : le bouton qui a le clavier
    if (id == IDOK)
        id = GetDlgCtrlID(GetFocus());
    if (id == IDCANCEL || id == (f.en_echec ? BOUTON_ABANDONNER : BOUTON_ANNULER))
        fermer_connexion();
    else if (id == BOUTON_RETENTER && f.en_echec)
        f.suivi->retenter(f.suivi->contexte);
}

static LRESULT CALLBACK procedure_connexion(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE:
        f.fenetre = fenetre;
        creer_polices(&f.polices, GetDpiForWindow(fenetre));
        creer(L"STATIC", L"", SS_OWNERDRAW, ID_TITRE);
        creer(L"STATIC", L"", SS_OWNERDRAW, ID_TEXTE);
        creer(L"STATIC", L"", SS_OWNERDRAW, ID_BARRE);
        creer(L"STATIC", L"", SS_OWNERDRAW, ID_PRECISION);
        creer(L"BUTTON", lire_texte("button.cancel"), WS_TABSTOP | BS_OWNERDRAW, BOUTON_ANNULER);
        creer(L"BUTTON", lire_texte("button.retry"), WS_TABSTOP | BS_OWNERDRAW, BOUTON_RETENTER);
        creer(L"BUTTON", lire_texte("button.give_up"), WS_TABSTOP | BS_OWNERDRAW, BOUTON_ABANDONNER);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(fenetre, &r);
        FillRect((HDC)wparam, &r, f.fond);
        return 1;
    }
    case WM_DRAWITEM: dessiner_element((const DRAWITEMSTRUCT *)lparam); return TRUE;
    case WM_DPICHANGED:
        creer_polices(&f.polices, HIWORD(wparam));
        ajuster((const RECT *)lparam);
        return 0;
    case WM_TIMER:
        if (!f.en_echec)
            f.suivi->suivre(f.suivi->contexte);
        return 0;
    case WM_COMMAND: repondre(LOWORD(wparam)); return 0;
    // Réponses des essais, comme à une fenêtre de question de Windows
    case TDM_CLICK_BUTTON: repondre((int)wparam); return 0;
    case WM_CLOSE: repondre(IDCANCEL); return 0;
    case WM_DESTROY:
        f.fermee = 1;
        // Sans ce message, la boucle attendrait encore
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

int ouvrir_connexion(HWND parent, const SuiviConnexion *suivi)
{
    memset(&f, 0, sizeof f);
    f.suivi = suivi;
    lire_couleurs(THEME_DE_WINDOWS, &f.couleurs);
    f.fond = CreateSolidBrush(f.couleurs.fond);
    WNDCLASSW classe = { .lpfnWndProc = procedure_connexion, .hInstance = GetModuleHandleW(NULL),
                         .lpszClassName = CLASSE_CONNEXION, .hCursor = LoadCursorW(NULL, IDC_ARROW) };
    RegisterClassW(&classe);
    RECT zone;
    lire_zone_d_ouverture(parent, &zone);
    // Éteint d'abord : un second clic n'y passe pas pendant l'ouverture
    if (parent)
        EnableWindow(parent, FALSE);
    HWND fenetre = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, CLASSE_CONNEXION,
                                   lire_texte("connecting.title"),
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, zone.left, zone.top, 100, 100, parent,
                                   NULL, classe.hInstance, NULL);
    if (fenetre) {
        habiller_barre_de_titre(fenetre, &f.couleurs);
        montrer_page(0);
        suivi->suivre(suivi->contexte);
        if (!f.fermee) {
            ajuster(&zone);
            SendMessageW(fenetre, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
            ShowWindow(fenetre, SW_SHOWNORMAL);
            SetForegroundWindow(fenetre);
            SetFocus(GetDlgItem(fenetre, f.en_echec ? BOUTON_RETENTER : BOUTON_ANNULER));
            SetTimer(fenetre, MINUTEUR, PERIODE_MS, NULL);
        }
        MSG msg;
        while (!f.fermee && GetMessageW(&msg, NULL, 0, 0) > 0)
            if (!IsDialogMessageW(fenetre, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
    } else if (parent) {
        EnableWindow(parent, TRUE);
    }
    detruire_polices(&f.polices);
    DeleteObject(f.fond);
    return fenetre != NULL;
}
