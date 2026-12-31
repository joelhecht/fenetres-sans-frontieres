// Questions et messages du panneau (question_panneau.h). De vrais contrôles, dont seul l'aspect est dessiné ici.
#include "question_panneau.h"

#include "textes.h"

#include <commctrl.h>

#include <stdlib.h>
#include <wchar.h>

// Les boutons ont les identifiants ID_BOUTON et suivants : celui d'IDOK servirait aussi à la touche Entrée
enum { ID_INSTRUCTION = 230, ID_CONTENU = 231, ID_BOUTON = 240 };
// Mesures à 96 points par pouce
enum { LARGEUR = 460, MARGE = 20 };

typedef struct {
    const Question *question;
    HWND fenetre, survole;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond;
    int choix, fermee;
} Ouverte;

static int e(const Ouverte *o, int mesure)
{
    return a_l_echelle(&o->polices, mesure);
}

static LRESULT CALLBACK suivre_bouton(HWND bouton, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR donnees)
{
    Ouverte *o = (Ouverte *)donnees;
    if (message == WM_MOUSEMOVE && o->survole != bouton) {
        TRACKMOUSEEVENT sortie = { .cbSize = sizeof sortie, .dwFlags = TME_LEAVE, .hwndTrack = bouton };
        TrackMouseEvent(&sortie);
        o->survole = bouton;
        InvalidateRect(bouton, NULL, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        o->survole = NULL;
        InvalidateRect(bouton, NULL, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(bouton, suivre_bouton, id);
    }
    return DefSubclassProc(bouton, message, wparam, lparam);
}

static HWND creer(const Ouverte *o, const WCHAR *classe, const WCHAR *texte, DWORD style, int id)
{
    return CreateWindowExW(0, classe, texte, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, o->fenetre, (HMENU)(INT_PTR)id, NULL,
                           NULL);
}

static void remplir(Ouverte *o)
{
    const Question *q = o->question;
    creer(o, L"STATIC", q->instruction, SS_OWNERDRAW, ID_INSTRUCTION);
    if (q->contenu)
        creer(o, L"STATIC", q->contenu, SS_OWNERDRAW, ID_CONTENU);
    for (int i = 0; i < q->nb_boutons; i++)
        SetWindowSubclass(creer(o, L"BUTTON", q->boutons[i].texte, WS_TABSTOP | BS_OWNERDRAW, ID_BOUTON + i), suivre_bouton, 1,
                          (DWORD_PTR)o);
}

static HFONT police_de(const Ouverte *o, int id)
{
    return o->polices.polices[id == ID_INSTRUCTION ? POLICE_RESUME : POLICE_TEXTE];
}

// Place un texte sur toute la largeur. Renvoie son bas.
static int empiler(const Ouverte *o, int id, const WCHAR *texte, int y)
{
    const int largeur = e(o, LARGEUR - 2 * MARGE), hauteur = mesurer_texte(o->fenetre, police_de(o, id), texte, largeur).cy;
    SetWindowPos(GetDlgItem(o->fenetre, id), NULL, e(o, MARGE), y, largeur, hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    return y + hauteur;
}

// Place les contrôles et renvoie la hauteur de l'intérieur
static int disposer(const Ouverte *o)
{
    const Question *q = o->question;
    int y = empiler(o, ID_INSTRUCTION, q->instruction, e(o, 18));
    if (q->contenu)
        y = empiler(o, ID_CONTENU, q->contenu, y + e(o, 8));
    y += e(o, 20);
    int boutons[MAX_BOUTONS_QUESTION];
    for (int i = 0; i < q->nb_boutons; i++)
        boutons[i] = ID_BOUTON + q->nb_boutons - 1 - i;
    const RECT place = { e(o, MARGE), y, e(o, LARGEUR - MARGE), 0 };
    return placer_boutons_du_bas(o->fenetre, &o->polices, boutons, q->nb_boutons, place) + e(o, MARGE);
}

// Au milieu de zone, à la taille de son contenu
static void ajuster(const Ouverte *o, const RECT *zone)
{
    RECT cadre = { 0, 0, e(o, LARGEUR), disposer(o) };
    AdjustWindowRectExForDpi(&cadre, (DWORD)GetWindowLongPtrW(o->fenetre, GWL_STYLE), FALSE,
                             (DWORD)GetWindowLongPtrW(o->fenetre, GWL_EXSTYLE), o->polices.ppp);
    const int largeur = cadre.right - cadre.left, hauteur = cadre.bottom - cadre.top;
    SetWindowPos(o->fenetre, NULL, (zone->left + zone->right - largeur) / 2, (zone->top + zone->bottom - hauteur) / 2, largeur,
                 hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    RedrawWindow(o->fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void dessiner_element(const Ouverte *o, const DRAWITEMSTRUCT *element)
{
    const Couleurs *c = &o->couleurs;
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, c->fond))
        return;
    const RECT r = { 0, 0, d.largeur, d.hauteur };
    WCHAR texte[TAILLE_TEXTE_QUESTION];
    GetWindowTextW(element->hwndItem, texte, _countof(texte));
    if (element->CtlType == ODT_BUTTON) {
        dessiner_bouton_texte(&d, c, &o->polices, r, texte,
                              element->CtlID == ID_BOUTON && o->question->nb_boutons > 1 ? BOUTON_PRINCIPAL
                              : element->itemState & ODS_SELECTED                         ? BOUTON_EFFACE
                              : o->survole == element->hwndItem                           ? BOUTON_SURVOLE
                                                                                          : BOUTON_ORDINAIRE);
        if (GetFocus() == element->hwndItem && !(SendMessageW(element->hwndItem, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            dessiner_cadre_clavier(&d, c, &o->polices, r);
    } else {
        dessiner_texte(&d, police_de(o, (int)element->CtlID), c->texte, texte, r, DT_LEFT | DT_WORDBREAK);
    }
    finir_dessin(&d);
}

static void fermer(Ouverte *o, int choix)
{
    o->choix = choix;
    // Rallumé avant la fermeture, le parent reprend le premier plan
    HWND parent = GetWindow(o->fenetre, GW_OWNER);
    if (parent)
        EnableWindow(parent, TRUE);
    DestroyWindow(o->fenetre);
}

static void choisir_bouton(Ouverte *o, int controle)
{
    // Entrée : le bouton qui a le clavier
    if (controle == IDOK)
        controle = GetDlgCtrlID(GetFocus());
    if (controle == IDCANCEL)
        fermer(o, IDCANCEL);
    else if (controle >= ID_BOUTON && controle < ID_BOUTON + o->question->nb_boutons)
        fermer(o, o->question->boutons[controle - ID_BOUTON].id);
}

static LRESULT CALLBACK procedure_question(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_NCCREATE) {
        Ouverte *neuve = ((const CREATESTRUCTW *)lparam)->lpCreateParams;
        neuve->fenetre = fenetre;
        SetWindowLongPtrW(fenetre, GWLP_USERDATA, (LONG_PTR)neuve);
    }
    Ouverte *o = (Ouverte *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
    if (!o)
        return DefWindowProcW(fenetre, message, wparam, lparam);
    switch (message) {
    case WM_CREATE:
        creer_polices(&o->polices, GetDpiForWindow(fenetre));
        remplir(o);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(fenetre, &r);
        FillRect((HDC)wparam, &r, o->fond);
        return 1;
    }
    case WM_DRAWITEM: dessiner_element(o, (const DRAWITEMSTRUCT *)lparam); return TRUE;
    case WM_DPICHANGED:
        creer_polices(&o->polices, HIWORD(wparam));
        ajuster(o, (const RECT *)lparam);
        return 0;
    // À l'ouverture, et au retour d'une autre fenêtre
    case WM_SETFOCUS: SetFocus(GetDlgItem(fenetre, ID_BOUTON + o->question->nb_boutons - 1)); return 0;
    case WM_COMMAND: choisir_bouton(o, LOWORD(wparam)); return 0;
    case TDM_CLICK_BUTTON:
        for (int i = 0; i < o->question->nb_boutons; i++)
            if (o->question->boutons[i].id == (int)wparam) {
                fermer(o, (int)wparam);
                break;
            }
        return 0;
    case WM_CLOSE: fermer(o, IDCANCEL); return 0;
    case WM_DESTROY:
        o->fermee = 1;
        // Sans ce message, la boucle attendrait encore
        PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

int ouvrir_question(HWND parent, ThemePanneau theme, const Question *question)
{
    Ouverte o = { .question = question, .choix = IDCANCEL };
    lire_couleurs(theme, &o.couleurs);
    o.fond = CreateSolidBrush(o.couleurs.fond);
    HINSTANCE instance = GetModuleHandleW(NULL);
    // L'icône se voit dans la barre des tâches quand la question n'a pas de parent
    WNDCLASSW classe = { .lpfnWndProc = procedure_question, .hInstance = instance, .lpszClassName = CLASSE_QUESTION,
                         .hCursor = LoadCursorW(NULL, IDC_ARROW), .hIcon = LoadIconW(instance, L"ICONE_PROGRAMME") };
    RegisterClassW(&classe);
    RECT zone;
    lire_zone_d_ouverture(parent, &zone);
    // Éteint d'abord : un second clic n'y passe pas pendant l'ouverture
    if (parent)
        EnableWindow(parent, FALSE);
    HWND fenetre = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, CLASSE_QUESTION, question->titre,
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, zone.left, zone.top, 100, 100, parent,
                                   NULL, instance, &o);
    if (fenetre) {
        habiller_barre_de_titre(fenetre, &o.couleurs);
        ajuster(&o, &zone);
        SendMessageW(fenetre, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        MessageBeep(question->son);
        ShowWindow(fenetre, SW_SHOWNORMAL);
        // L'icône n'a pas de fenêtre au premier plan : la question pourrait s'ouvrir derrière les autres
        SetForegroundWindow(fenetre);
        MSG msg;
        while (!o.fermee) {
            if (GetMessageW(&msg, NULL, 0, 0) <= 0) {
                // Le programme s'arrête : sa propre boucle doit le voir aussi
                fermer(&o, IDCANCEL);
                PostQuitMessage((int)msg.wParam);
                break;
            }
            if (!IsDialogMessageW(fenetre, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    } else if (parent) {
        EnableWindow(parent, TRUE);
    }
    detruire_polices(&o.polices);
    DeleteObject(o.fond);
    return o.choix;
}

int poser_question(HWND parent, ThemePanneau theme, const WCHAR *titre, const WCHAR *instruction, const WCHAR *contenu,
                   const WCHAR *verbe)
{
    const Question question = { .titre = titre, .instruction = instruction, .contenu = contenu,
                                .boutons = { { IDOK, verbe }, { IDCANCEL, lire_texte("button.cancel") } },
                                .nb_boutons = 2, .son = MB_ICONWARNING };
    return ouvrir_question(parent, theme, &question) == IDOK;
}

void montrer_message(HWND parent, ThemePanneau theme, const WCHAR *titre, const WCHAR *texte, UINT son)
{
    const Question question = { .titre = titre, .instruction = texte,
                                .boutons = { { IDCANCEL, lire_texte("button.close") } }, .nb_boutons = 1, .son = son };
    ouvrir_question(parent, theme, &question);
}
