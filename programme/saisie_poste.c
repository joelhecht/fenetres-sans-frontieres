// « Ajouter un ordinateur » et « Ajouter une langue » (saisie_poste.h).
// Comme dans le panneau, de vrais contrôles dont seul l'aspect est dessiné ici.
#include <stdint.h>

#include "saisie_poste.h"

#include "essai_traduction.h"
#include "postes_montres.h"
#include "textes.h"

#include <commctrl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// Aucun bouton n'a l'identifiant IDOK : c'est celui de la touche Entrée
enum { ID_CHAMP = 200, ID_AJOUTER_LISTE = 201, ID_INVITE = 202, ID_AIDE = 203, ID_SUITE = 204,
       ID_SECOND_CHAMP = 205, ID_SECONDE_INVITE = 206, ID_PRINCIPAL = 207 };
// Mesures à 96 points par pouce
enum { LARGEUR = 460, MARGE = 20, HAUTEUR_CHAMP = 34, LARGEUR_SECOND = 124, ECART_CHAMPS = 12 };

// Sous les champs : l'aide, ou ce qui ne va pas. À partir de SECOND_REFUSE, c'est le second champ.
enum { AIDE, PREMIER_REFUSE, SECOND_REFUSE, SECOND_DEJA_PRIS, NB_AIDES };
typedef struct {
    const char *titre, *premier, *second, *principal;  // noms des textes
    const char *aides[NB_AIDES];
    int liste;  // avec le bouton « Ajouter à la liste »
    int longueur_premier, longueur_second;
    DWORD style_second;
    // Lit les deux champs, et renvoie l'aide à montrer : AIDE si tout va bien
    int (*verifier)(const WCHAR *premier, const WCHAR *second);
} Modele;

static struct {
    HWND fenetre, survole;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond, carte;
    int haut_champs;
    const Modele *modele;
    int verdict;  // aide montrée
    int finie;
    IssueSaisie issue;
    char *texte;  // ordinateur
    WCHAR *nom, *code;  // langue
    WCHAR suite[TAILLE_TEXTE_MONTRE];
} s;

static int e(int mesure)
{
    return a_l_echelle(&s.polices, mesure);
}

static RECT cadre_du_champ(int id)
{
    const int milieu = LARGEUR - MARGE - LARGEUR_SECOND;
    const int haut = s.haut_champs, bas = haut + e(HAUTEUR_CHAMP);
    return id == ID_CHAMP ? (RECT){ e(MARGE), haut, e(milieu - ECART_CHAMPS), bas }
                          : (RECT){ e(milieu), haut, e(LARGEUR - MARGE), bas };
}

static int est_un_champ(int id)
{
    return id == ID_CHAMP || id == ID_SECOND_CHAMP;
}

static LRESULT CALLBACK suivre_controle(HWND controle, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR donnees)
{
    (void)donnees;
    if (message == WM_MOUSEMOVE && s.survole != controle) {
        TRACKMOUSEEVENT suivi = { .cbSize = sizeof suivi, .dwFlags = TME_LEAVE, .hwndTrack = controle };
        TrackMouseEvent(&suivi);
        s.survole = controle;
        InvalidateRect(controle, NULL, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        s.survole = NULL;
        InvalidateRect(controle, NULL, FALSE);
    } else if (message == WM_SETFOCUS || message == WM_KILLFOCUS) {
        // Le bord du champ suit le clavier
        const RECT champ = cadre_du_champ(GetDlgCtrlID(controle));
        InvalidateRect(s.fenetre, &champ, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(controle, suivre_controle, id);
    }
    return DefSubclassProc(controle, message, wparam, lparam);
}

static HWND creer(const WCHAR *classe, const WCHAR *texte, DWORD style, int id)
{
    HWND controle = CreateWindowExW(0, classe, texte, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, s.fenetre,
                                    (HMENU)(INT_PTR)id, NULL, NULL);
    if (style & WS_TABSTOP)
        SetWindowSubclass(controle, suivre_controle, 1, 0);
    return controle;
}

static void placer(int id, int x, int y, int largeur, int hauteur)
{
    SetWindowPos(GetDlgItem(s.fenetre, id), NULL, x, y, largeur, hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Place les contrôles et renvoie la hauteur de l'intérieur
static int disposer(void)
{
    static const int AVEC_LISTE[] = { IDCANCEL, ID_AJOUTER_LISTE, ID_PRINCIPAL };
    static const int SANS_LISTE[] = { IDCANCEL, ID_PRINCIPAL };
    const int largeur = e(LARGEUR - 2 * MARGE);
    const HFONT petite = s.polices.polices[POLICE_PETITE], texte = s.polices.polices[POLICE_TEXTE];
    const int ligne = mesurer_texte(s.fenetre, texte, L"Ag", 0x7FFF).cy;
    int invites[2];
    for (int i = 0; i < 2; i++) {
        const RECT champ = cadre_du_champ(i ? ID_SECOND_CHAMP : ID_CHAMP);
        const WCHAR *invite = lire_texte(i ? s.modele->second : s.modele->premier);
        const HFONT forte = s.polices.polices[POLICE_FORTE];
        invites[i] = max(e(22), mesurer_texte(s.fenetre, forte, invite, champ.right - champ.left).cy);
    }
    const int bas_invites = e(18) + max(invites[0], invites[1]);
    s.haut_champs = bas_invites + e(8);
    for (int i = 0; i < 2; i++) {
        const int id = i ? ID_SECOND_CHAMP : ID_CHAMP;
        const RECT champ = cadre_du_champ(id);
        placer(i ? ID_SECONDE_INVITE : ID_INVITE, champ.left, bas_invites - invites[i], champ.right - champ.left,
               invites[i]);
        SendDlgItemMessageW(s.fenetre, id, WM_SETFONT, (WPARAM)texte, TRUE);
        placer(id, champ.left + e(10), (champ.top + champ.bottom - ligne) / 2, champ.right - champ.left - e(20), ligne);
    }
    // La place de la plus longue : un refus ne déplace rien
    int y = cadre_du_champ(ID_CHAMP).bottom + e(6), aide = 0;
    for (int i = 0; i < NB_AIDES; i++)
        if (s.modele->aides[i])
            aide = max(aide, mesurer_texte(s.fenetre, petite, lire_texte(s.modele->aides[i]), largeur).cy);
    placer(ID_AIDE, e(MARGE), y, largeur, aide);
    y += aide + e(12);
    const int suite = mesurer_texte(s.fenetre, petite, s.suite, largeur).cy;
    placer(ID_SUITE, e(MARGE), y, largeur, suite);
    y += suite + e(20);
    const RECT place = { e(MARGE), y, e(LARGEUR - MARGE), 0 };
    return placer_boutons_du_bas(s.fenetre, &s.polices, s.modele->liste ? AVEC_LISTE : SANS_LISTE,
                                 s.modele->liste ? _countof(AVEC_LISTE) : _countof(SANS_LISTE), place) + e(MARGE);
}

static void dessiner_element(const DRAWITEMSTRUCT *element)
{
    const Couleurs *c = &s.couleurs;
    const int id = (int)element->CtlID;
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, c->fond))
        return;
    const RECT r = { 0, 0, d.largeur, d.hauteur };
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    GetWindowTextW(element->hwndItem, texte, _countof(texte));
    if (id == ID_PRINCIPAL || id == IDCANCEL || id == ID_AJOUTER_LISTE) {
        dessiner_bouton_texte(&d, c, &s.polices, r, texte,
                              id == ID_PRINCIPAL                   ? BOUTON_PRINCIPAL
                              : element->itemState & ODS_SELECTED     ? BOUTON_EFFACE
                              : s.survole == element->hwndItem        ? BOUTON_SURVOLE
                                                                      : BOUTON_ORDINAIRE);
    } else {
        const int invite = id == ID_INVITE || id == ID_SECONDE_INVITE;
        const PolicePanneau police = invite ? POLICE_FORTE : POLICE_PETITE;
        dessiner_texte(&d, s.polices.polices[police],
                       invite ? c->texte : id == ID_AIDE && s.verdict != AIDE ? c->defaut : c->discret, texte, r,
                       DT_LEFT | DT_WORDBREAK);
    }
    if ((element->itemState & ODS_FOCUS) && !(element->itemState & ODS_NOFOCUSRECT))
        dessiner_cadre_clavier(&d, c, &s.polices, r);
    finir_dessin(&d);
}

static void peindre(void)
{
    PAINTSTRUCT peinture;
    HDC dc = BeginPaint(s.fenetre, &peinture);
    for (int i = 0; i < 2; i++) {
        const int id = i ? ID_SECOND_CHAMP : ID_CHAMP;
        const RECT champ = cadre_du_champ(id);
        Dessin d;
        if (!commencer_dessin(&d, dc, &champ, s.couleurs.fond))
            continue;
        dessiner_cadre_champ(&d, &s.couleurs, &s.polices, (RECT){ 0, 0, d.largeur, d.hauteur },
                             GetFocus() == GetDlgItem(s.fenetre, id),
                             i ? s.verdict >= SECOND_REFUSE : s.verdict == PREMIER_REFUSE);
        finir_dessin(&d);
    }
    EndPaint(s.fenetre, &peinture);
}

static void dire(int verdict)
{
    if (s.verdict == verdict)
        return;
    s.verdict = verdict;
    SetDlgItemTextW(s.fenetre, ID_AIDE, lire_texte(s.modele->aides[verdict]));
    InvalidateRect(s.fenetre, NULL, FALSE);
}

// Le panneau est rallumé d'abord : en masquant la saisie, Windows active la première fenêtre qui n'est pas éteinte
static void fermer_saisie(void)
{
    EnableWindow(GetWindow(s.fenetre, GW_OWNER), TRUE);
    DestroyWindow(s.fenetre);
}

static void valider(IssueSaisie issue)
{
    WCHAR premier[TAILLE_MAX_ADRESSE], second[16];
    GetDlgItemTextW(s.fenetre, ID_CHAMP, premier, _countof(premier));
    GetDlgItemTextW(s.fenetre, ID_SECOND_CHAMP, second, _countof(second));
    const int verdict = s.modele->verifier(premier, second);
    if (verdict != AIDE) {
        dire(verdict);
        MessageBeep(MB_ICONWARNING);
        SetFocus(GetDlgItem(s.fenetre, verdict >= SECOND_REFUSE ? ID_SECOND_CHAMP : ID_CHAMP));
        return;
    }
    s.issue = issue;
    fermer_saisie();
}

static LRESULT CALLBACK procedure_saisie(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE:
        s.fenetre = fenetre;
        creer_polices(&s.polices, GetDpiForWindow(fenetre));
        // Le Narrateur donne à chaque champ le nom du texte créé juste avant lui
        creer(L"STATIC", lire_texte(s.modele->premier), SS_OWNERDRAW, ID_INVITE);
        creer(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, ID_CHAMP);
        SendDlgItemMessageW(fenetre, ID_CHAMP, EM_LIMITTEXT, s.modele->longueur_premier, 0);
        // Sans ES_AUTOHSCROLL, Windows refuse un chiffre qui dépasse la largeur du champ
        creer(L"STATIC", lire_texte(s.modele->second), SS_OWNERDRAW, ID_SECONDE_INVITE);
        creer(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | s.modele->style_second, ID_SECOND_CHAMP);
        SendDlgItemMessageW(fenetre, ID_SECOND_CHAMP, EM_LIMITTEXT, s.modele->longueur_second, 0);
        creer(L"STATIC", lire_texte(s.modele->aides[AIDE]), SS_OWNERDRAW, ID_AIDE);
        creer(L"STATIC", s.suite, SS_OWNERDRAW, ID_SUITE);
        creer(L"BUTTON", lire_texte(s.modele->principal), WS_TABSTOP | BS_OWNERDRAW, ID_PRINCIPAL);
        if (s.modele->liste)
            creer(L"BUTTON", lire_texte("button.add_to_list"), WS_TABSTOP | BS_OWNERDRAW, ID_AJOUTER_LISTE);
        creer(L"BUTTON", lire_texte("button.cancel"), WS_TABSTOP | BS_OWNERDRAW, IDCANCEL);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(fenetre, &r);
        FillRect((HDC)wparam, &r, s.fond);
        return 1;
    }
    case WM_PAINT: peindre(); return 0;
    case WM_DRAWITEM: dessiner_element((const DRAWITEMSTRUCT *)lparam); return TRUE;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wparam, s.couleurs.texte);
        SetBkColor((HDC)wparam, s.couleurs.carte);
        return (LRESULT)s.carte;
    case WM_DPICHANGED: {
        const RECT *propose = (const RECT *)lparam;
        creer_polices(&s.polices, HIWORD(wparam));
        SetWindowPos(fenetre, NULL, propose->left, propose->top, propose->right - propose->left,
                     propose->bottom - propose->top, SWP_NOZORDER | SWP_NOACTIVATE);
        disposer();
        InvalidateRect(fenetre, NULL, TRUE);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wparam);
        // Entrée : le bouton qui a le clavier, le principal depuis un champ
        if (id == IDOK)
            id = est_un_champ(GetDlgCtrlID(GetFocus())) ? ID_PRINCIPAL : GetDlgCtrlID(GetFocus());
        if (est_un_champ(id) && HIWORD(wparam) == EN_CHANGE)
            dire(AIDE);
        else if (id == ID_PRINCIPAL)
            valider(SAISIE_PRINCIPALE);
        else if (id == ID_AJOUTER_LISTE)
            valider(SAISIE_AJOUTER);
        else if (id == IDCANCEL)
            fermer_saisie();
        return 0;
    }
    case WM_CLOSE: fermer_saisie(); return 0;
    case WM_DESTROY: s.finie = 1; return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

// Avant l'appel, s ne contient que le modèle, la suite et les zones de sortie
static IssueSaisie demander(HWND parent, ThemePanneau theme)
{
    lire_couleurs(theme, &s.couleurs);
    s.fond = CreateSolidBrush(s.couleurs.fond);
    s.carte = CreateSolidBrush(s.couleurs.carte);
    WNDCLASSW classe = { .lpfnWndProc = procedure_saisie, .hInstance = GetModuleHandleW(NULL),
                         .lpszClassName = CLASSE_SAISIE_POSTE, .hCursor = LoadCursorW(NULL, IDC_ARROW) };
    RegisterClassW(&classe);
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT ou;
    GetWindowRect(parent, &ou);
    HWND fenetre = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, CLASSE_SAISIE_POSTE,
                                   lire_texte(s.modele->titre), style,
                                   ou.left, ou.top, 100, 100, parent, NULL, classe.hInstance, NULL);
    if (fenetre) {
        habiller_barre_de_titre(fenetre, &s.couleurs);
        RECT cadre = { 0, 0, e(LARGEUR), disposer() };
        AdjustWindowRectExForDpi(&cadre, style, FALSE, WS_EX_DLGMODALFRAME, GetDpiForWindow(fenetre));
        const int largeur = cadre.right - cadre.left, hauteur = cadre.bottom - cadre.top;
        SetWindowPos(fenetre, NULL, (ou.left + ou.right - largeur) / 2, (ou.top + ou.bottom - hauteur) / 2, largeur, hauteur,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(fenetre, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        EnableWindow(parent, FALSE);
        ShowWindow(fenetre, SW_SHOWNORMAL);
        SetFocus(GetDlgItem(fenetre, ID_CHAMP));
        MSG msg;
        while (!s.finie && GetMessageW(&msg, NULL, 0, 0) > 0)
            if (!IsDialogMessageW(fenetre, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
    }
    detruire_polices(&s.polices);
    DeleteObject(s.fond);
    DeleteObject(s.carte);
    return s.issue;
}

// --- Un ordinateur

static int verifier_poste(const WCHAR *nom, const WCHAR *port)
{
    const VerdictSaisie verdict = composer_saisie(nom, port, s.texte);
    return verdict == SAISIE_BONNE ? AIDE : verdict == SAISIE_PORT_REFUSE ? SECOND_REFUSE : PREMIER_REFUSE;
}

IssueSaisie demander_poste(HWND parent, ThemePanneau theme, const WCHAR *relie, char texte[TAILLE_MAX_ADRESSE])
{
    static const Modele POSTE = {
        .titre = "add.title", .premier = "add.name", .second = "add.port", .principal = "button.connect",
        .aides = { "add.help", "add.invalid_name", "add.invalid_port" },
        .liste = 1, .longueur_premier = TAILLE_MAX_ADRESSE - 1, .longueur_second = 5, .style_second = ES_NUMBER,
        .verifier = verifier_poste,
    };
    memset(&s, 0, sizeof s);
    s.modele = &POSTE;
    s.texte = texte;
    if (relie && relie[0])
        composer_texte(s.suite, _countof(s.suite), "add.will_disconnect", { "computer", relie });
    return demander(parent, theme);
}

// --- Une langue

// Sans les espaces du début et de la fin
static void rogner(const WCHAR *lu, WCHAR *sortie, size_t taille)
{
    lu += wcsspn(lu, L" \t");
    wcsncpy_s(sortie, taille, lu, _TRUNCATE);
    for (size_t n = wcslen(sortie); n && (sortie[n - 1] == L' ' || sortie[n - 1] == L'\t'); n--)
        sortie[n - 1] = 0;
}

static int verifier_langue(const WCHAR *nom, const WCHAR *code)
{
    rogner(nom, s.nom, TAILLE_NOM_LANGUE);
    rogner(code, s.code, TAILLE_CODE_LANGUE);
    _wcslwr_s(s.code, TAILLE_CODE_LANGUE);
    if (!s.nom[0])
        return PREMIER_REFUSE;
    if (!est_un_code(s.code))
        return SECOND_REFUSE;
    return est_nouvelle(s.code) ? AIDE : SECOND_DEJA_PRIS;
}

int demander_langue(HWND parent, ThemePanneau theme, WCHAR nom[TAILLE_NOM_LANGUE], WCHAR code[TAILLE_CODE_LANGUE])
{
    static const Modele LANGUE = {
        .titre = "new_language.title", .premier = "new_language.name", .second = "new_language.code",
        .principal = "button.create_file",
        .aides = { "new_language.help", "new_language.invalid_name", "new_language.invalid_code",
                   "new_language.exists" },
        .longueur_premier = TAILLE_NOM_LANGUE - 1, .longueur_second = TAILLE_CODE_LANGUE - 2,
        .verifier = verifier_langue,
    };
    memset(&s, 0, sizeof s);
    s.modele = &LANGUE;
    s.nom = nom;
    s.code = code;
    return demander(parent, theme) == SAISIE_PRINCIPALE;
}
