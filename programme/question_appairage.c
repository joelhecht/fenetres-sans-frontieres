// Confirmation d'un appairage (question_appairage.h). De vrais contrôles, dont seul l'aspect est dessiné ici.
#include <stdint.h>

#include "question_appairage.h"

#include "dessin_panneau.h"
#include "icone_dessinee.h"
#include "icone_partage.h"
#include "liste_postes.h"
#include "textes.h"

#include <commctrl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { ID_DEMANDE = 210, ID_CODE = 211, ID_CONSIGNE = 212, ID_DELAI = 213, ID_NE_PLUS_REDEMANDER = 214 };
// Mesures à 96 points par pouce
enum { LARGEUR = 460, MARGE = 20, HAUTEUR_CODE = 72, HAUTEUR_CASE = 24, COTE_CASE = 18 };
#define MINUTEUR 1
#define PERIODE_MS 250
#define PERIODE_LECTURE_MS 500

typedef enum { ETAPE_QUESTION, ETAPE_ATTENTE, ETAPE_FIN } Etape;

static struct {
    HWND fenetre, survole;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond;
    HICON icones[2];
    WCHAR autre[TAILLE_AUTRE_POSTE];
    uint32_t demande, code;
    ULONGLONG fin;  // refus automatique, d'après le délai du partage
    ULONGLONG derniere_lecture;
    int echecs_lecture;
    Etape etape;  // attente : accepté ici, pas encore là-bas ; fin : l'appairage a échoué, la fenêtre l'explique
    int fermee;
} q;

static int e(int mesure)
{
    return a_l_echelle(&q.polices, mesure);
}

static LRESULT CALLBACK suivre_controle(HWND controle, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR donnees)
{
    (void)donnees;
    if (message == WM_MOUSEMOVE && q.survole != controle) {
        TRACKMOUSEEVENT suivi = { .cbSize = sizeof suivi, .dwFlags = TME_LEAVE, .hwndTrack = controle };
        TrackMouseEvent(&suivi);
        q.survole = controle;
        InvalidateRect(controle, NULL, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        q.survole = NULL;
        InvalidateRect(controle, NULL, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(controle, suivre_controle, id);
    }
    return DefSubclassProc(controle, message, wparam, lparam);
}

static void creer(const WCHAR *classe, const WCHAR *texte, DWORD style, int id)
{
    HWND controle = CreateWindowExW(0, classe, texte, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, q.fenetre,
                                    (HMENU)(INT_PTR)id, NULL, NULL);
    if (style & WS_TABSTOP)
        SetWindowSubclass(controle, suivre_controle, 1, 0);
}

static HFONT police_de(int id)
{
    return q.polices.polices[id == ID_DEMANDE ? POLICE_RESUME : id == ID_CODE ? POLICE_TITRE
                             : id == ID_DELAI ? POLICE_PETITE : POLICE_TEXTE];
}

// Place un contrôle visible sur toute la largeur, à la hauteur de son texte sauf si elle est donnée. Renvoie son bas.
static int empiler(int id, int y, int hauteur)
{
    HWND controle = GetDlgItem(q.fenetre, id);
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    GetWindowTextW(controle, texte, _countof(texte));
    const int largeur = e(LARGEUR - 2 * MARGE);
    if (!hauteur)
        hauteur = mesurer_texte(q.fenetre, police_de(id), texte, largeur).cy;
    SetWindowPos(controle, NULL, e(MARGE), y, largeur, hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    return y + hauteur;
}

// Place les contrôles et renvoie la hauteur de l'intérieur
static int disposer(void)
{
    static const int BOUTONS[] = { BOUTON_APPAIRAGE_NON, BOUTON_APPAIRAGE_OUI };
    int y = empiler(ID_DEMANDE, e(18), 0) + e(16);
    if (q.etape != ETAPE_FIN)
        y = empiler(ID_CODE, y, e(HAUTEUR_CODE)) + e(16);
    y = empiler(ID_CONSIGNE, y, 0) + e(16);
    if (q.etape == ETAPE_QUESTION) {
        WCHAR texte[TAILLE_TEXTE_MONTRE];
        GetDlgItemTextW(q.fenetre, ID_NE_PLUS_REDEMANDER, texte, _countof(texte));
        const int largeur = e(LARGEUR - 2 * MARGE - COTE_CASE - 10);
        const int hauteur = max(mesurer_texte(q.fenetre, police_de(0), texte, largeur).cy, e(HAUTEUR_CASE));
        y = empiler(ID_NE_PLUS_REDEMANDER, y, hauteur) + e(12);
        y = empiler(ID_DELAI, y, 0) + e(16);
    }
    const RECT place = { e(MARGE), y, e(LARGEUR - MARGE), 0 };
    const int nombre = q.etape == ETAPE_QUESTION ? _countof(BOUTONS) : 1;
    return placer_boutons_du_bas(q.fenetre, &q.polices, BOUTONS, nombre, place) + e(MARGE);
}

// Au milieu de zone, à la taille de son contenu
static void ajuster(const RECT *zone)
{
    RECT cadre = { 0, 0, e(LARGEUR), disposer() };
    AdjustWindowRectExForDpi(&cadre, (DWORD)GetWindowLongPtrW(q.fenetre, GWL_STYLE), FALSE,
                             (DWORD)GetWindowLongPtrW(q.fenetre, GWL_EXSTYLE), q.polices.ppp);
    const int largeur = cadre.right - cadre.left, hauteur = cadre.bottom - cadre.top;
    SetWindowPos(q.fenetre, NULL, (zone->left + zone->right - largeur) / 2, (zone->top + zone->bottom - hauteur) / 2, largeur,
                 hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
}

static int clavier_montre(HWND controle)
{
    return GetFocus() == controle && !(SendMessageW(controle, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
}

static void dessiner_element(const DRAWITEMSTRUCT *element)
{
    const Couleurs *c = &q.couleurs;
    const int id = (int)element->CtlID;
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, c->fond))
        return;
    const RECT r = { 0, 0, d.largeur, d.hauteur };
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    GetWindowTextW(element->hwndItem, texte, _countof(texte));
    if (id == BOUTON_APPAIRAGE_OUI || id == BOUTON_APPAIRAGE_NON) {
        dessiner_bouton_texte(&d, c, &q.polices, r, texte,
                              id == BOUTON_APPAIRAGE_OUI          ? BOUTON_PRINCIPAL
                              : element->itemState & ODS_SELECTED ? BOUTON_EFFACE
                              : q.survole == element->hwndItem    ? BOUTON_SURVOLE
                                                                  : BOUTON_ORDINAIRE);
        if (clavier_montre(element->hwndItem))
            dessiner_cadre_clavier(&d, c, &q.polices, r);
    } else if (id == ID_CODE) {
        dessiner_arrondi(&d, r, e(6), c->carte, c->trait);
        dessiner_texte(&d, police_de(id), c->texte, texte, r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        dessiner_texte(&d, police_de(id), id == ID_DELAI ? c->discret : c->texte, texte, r, DT_LEFT | DT_WORDBREAK);
    }
    finir_dessin(&d);
}

static LRESULT dessiner_case(const NMCUSTOMDRAW *element)
{
    if (element->dwDrawStage != CDDS_PREPAINT)
        return CDRF_DODEFAULT;
    const Couleurs *c = &q.couleurs;
    HWND controle = element->hdr.hwndFrom;
    Dessin d;
    if (!commencer_dessin(&d, element->hdc, &element->rc, c->fond))
        return CDRF_SKIPDEFAULT;
    const int cochee = SendMessageW(controle, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const int haut = (e(HAUTEUR_CASE) - e(COTE_CASE)) / 2;
    const RECT carre = { 0, haut, e(COTE_CASE), haut + e(COTE_CASE) };
    dessiner_arrondi(&d, carre, e(4), cochee ? c->accent : q.survole == controle ? c->bouton_survol : c->bouton,
                     cochee ? c->accent : c->discret);
    if (cochee)
        dessiner_texte(&d, q.polices.polices[POLICE_SYMBOLES], c->sur_accent, L"\uE73E", carre,
                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    GetWindowTextW(controle, texte, _countof(texte));
    const int debut = e(COTE_CASE + 10), lignes = mesurer_texte(controle, police_de(0), texte, d.largeur - debut).cy;
    const RECT place = { debut, max(d.hauteur - lignes, 0) / 2, d.largeur, d.hauteur };
    dessiner_texte(&d, police_de(0), c->texte, texte, place, DT_LEFT | DT_WORDBREAK);
    if (clavier_montre(controle))
        dessiner_cadre_clavier(&d, c, &q.polices, (RECT){ 0, 0, d.largeur, d.hauteur });
    finir_dessin(&d);
    return CDRF_SKIPDEFAULT;
}

static void envoyer_reponse(CodeReponse choix)
{
    const ReponseIcone reponse = { .version = VERSION_ETAT_LIAISON, .sujet = SUJET_APPAIRAGE, .demande = q.demande,
                                   .reponse = (uint32_t)choix };
    // Pas envoyée : la prochaine lecture de l'état dira que la demande est finie
    repondre_au_partage(&reponse);
}

// Remplace la question par ce titre et ce texte, avec un seul bouton
static void passer_a(Etape etape, const WCHAR *titre, const WCHAR *texte, const WCHAR *bouton)
{
    q.etape = etape;
    SetDlgItemTextW(q.fenetre, ID_DEMANDE, titre);
    SetDlgItemTextW(q.fenetre, ID_CONSIGNE, texte);
    SetDlgItemTextW(q.fenetre, BOUTON_APPAIRAGE_NON, bouton);
    SetFocus(GetDlgItem(q.fenetre, BOUTON_APPAIRAGE_NON));
    static const int INUTILES[] = { ID_DELAI, ID_NE_PLUS_REDEMANDER, BOUTON_APPAIRAGE_OUI, ID_CODE };
    for (int i = 0; i < (int)_countof(INUTILES); i++)
        if (etape == ETAPE_FIN || INUTILES[i] != ID_CODE)
            ShowWindow(GetDlgItem(q.fenetre, INUTILES[i]), SW_HIDE);
    RECT ou;
    GetWindowRect(q.fenetre, &ou);
    ajuster(&ou);
    RedrawWindow(q.fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void attendre_l_autre(void)
{
    WCHAR titre[TAILLE_TEXTE_MONTRE], texte[TAILLE_TEXTE_MONTRE];
    composer_texte(titre, _countof(titre), "approval.waiting", { "computer", q.autre });
    composer_texte(texte, _countof(texte), "approval.accept_there", { "computer", q.autre });
    passer_a(ETAPE_ATTENTE, titre, texte, lire_texte("button.cancel"));
}

static void annoncer_echec(int refuse)
{
    WCHAR titre[TAILLE_TEXTE_MONTRE], texte[TAILLE_TEXTE_MONTRE];
    composer_texte(texte, _countof(texte), "approval.title_done", { "computer", q.autre });
    SetWindowTextW(q.fenetre, texte);
    composer_texte(titre, _countof(titre), refuse ? "approval.refused" : "approval.connection_lost",
                   { "computer", q.autre });
    passer_a(ETAPE_FIN, titre, lire_texte("approval.try_again"), lire_texte("button.close"));
}

static void dire_le_delai(ULONGLONG maintenant)
{
    WCHAR texte[TAILLE_TEXTE_MONTRE], avant[TAILLE_TEXTE_MONTRE];
    composer_texte(texte, _countof(texte), "approval.countdown",
                   { "seconds", .nombre = (unsigned)((q.fin - maintenant + 999) / 1000) });
    GetDlgItemTextW(q.fenetre, ID_DELAI, avant, _countof(avant));
    if (wcscmp(texte, avant) != 0)
        SetDlgItemTextW(q.fenetre, ID_DELAI, texte);
}

static void suivre_la_demande(void)
{
    const ULONGLONG maintenant = GetTickCount64();
    if (q.etape == ETAPE_QUESTION && maintenant >= q.fin) {
        DestroyWindow(q.fenetre);
        return;
    }
    if (maintenant - q.derniere_lecture >= PERIODE_LECTURE_MS) {
        q.derniere_lecture = maintenant;
        EtatLiaison lue;
        const int lu = lire_etat_liaison(&lue);
        q.echecs_lecture = lu ? 0 : q.echecs_lecture + 1;
        if (q.etape == ETAPE_FIN) {
            // Une nouvelle demande prend la place de l'explication
            if (lu && lue.demande)
                DestroyWindow(q.fenetre);
            return;
        }
        if (lu && lue.demande != q.demande) {
            const int connue = lue.demande_finie == q.demande;
            if (connue && (lue.issue == APPAIRAGE_CONCLU || lue.issue == APPAIRAGE_FINI_ICI))
                DestroyWindow(q.fenetre);
            else
                annoncer_echec(connue && lue.issue == APPAIRAGE_REFUSE_LA_BAS);
            return;
        }
        // Deux lectures manquées de suite : le partage n'est plus là
        if (q.echecs_lecture >= 2) {
            annoncer_echec(0);
            return;
        }
    }
    if (q.etape == ETAPE_QUESTION)
        dire_le_delai(maintenant);
}

static void remplir(void)
{
    WCHAR texte[TAILLE_TEXTE_MONTRE], code[16];
    swprintf(code, _countof(code), L"%03u %03u", q.code / 1000, q.code % 1000);
    composer_texte(texte, _countof(texte), "approval.question", { "computer", q.autre });
    creer(L"STATIC", texte, SS_OWNERDRAW, ID_DEMANDE);
    creer(L"STATIC", code, SS_OWNERDRAW, ID_CODE);
    composer_texte(texte, _countof(texte), "approval.instruction", { "computer", q.autre });
    creer(L"STATIC", texte, SS_OWNERDRAW, ID_CONSIGNE);
    composer_texte(texte, _countof(texte), "approval.block", { "computer", q.autre });
    creer(L"BUTTON", texte, WS_TABSTOP | BS_AUTOCHECKBOX, ID_NE_PLUS_REDEMANDER);
    creer(L"STATIC", L"", SS_OWNERDRAW, ID_DELAI);
    creer(L"BUTTON", lire_texte("button.code_matches"), WS_TABSTOP | BS_OWNERDRAW, BOUTON_APPAIRAGE_OUI);
    creer(L"BUTTON", lire_texte("button.refuse"), WS_TABSTOP | BS_OWNERDRAW, BOUTON_APPAIRAGE_NON);
}

static void repondre(int id)
{
    // Entrée : le bouton qui a le clavier ; depuis la case, rien
    if (id == IDOK)
        id = GetDlgCtrlID(GetFocus());
    if (id == BOUTON_APPAIRAGE_OUI && q.etape == ETAPE_QUESTION) {
        envoyer_reponse(REPONSE_OUI);
        attendre_l_autre();
    } else if (id == BOUTON_APPAIRAGE_NON || id == IDCANCEL) {
        const int definitif = q.etape == ETAPE_QUESTION &&
                              IsDlgButtonChecked(q.fenetre, ID_NE_PLUS_REDEMANDER) == BST_CHECKED;
        if (q.etape != ETAPE_FIN)
            envoyer_reponse(definitif ? REPONSE_NON_DEFINITIF : REPONSE_NON);
        DestroyWindow(q.fenetre);
    }
}

static LRESULT CALLBACK procedure_appairage(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE:
        q.fenetre = fenetre;
        creer_polices(&q.polices, GetDpiForWindow(fenetre));
        remplir();
        dire_le_delai(GetTickCount64());
        SetTimer(fenetre, MINUTEUR, PERIODE_MS, NULL);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(fenetre, &r);
        FillRect((HDC)wparam, &r, q.fond);
        return 1;
    }
    case WM_DRAWITEM: dessiner_element((const DRAWITEMSTRUCT *)lparam); return TRUE;
    case WM_NOTIFY: {
        const NMHDR *avis = (const NMHDR *)lparam;
        if (avis->idFrom == ID_NE_PLUS_REDEMANDER && avis->code == NM_CUSTOMDRAW)
            return dessiner_case((const NMCUSTOMDRAW *)lparam);
        break;
    }
    case WM_DPICHANGED: {
        const RECT *propose = (const RECT *)lparam;
        creer_polices(&q.polices, HIWORD(wparam));
        ajuster(propose);
        RedrawWindow(fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return 0;
    }
    case WM_TIMER: suivre_la_demande(); return 0;
    case WM_COMMAND: repondre(LOWORD(wparam)); return 0;
    // Réponses des essais, comme à une fenêtre de question de Windows
    case TDM_CLICK_BUTTON: repondre((int)wparam); return 0;
    case TDM_CLICK_VERIFICATION: CheckDlgButton(fenetre, ID_NE_PLUS_REDEMANDER, wparam ? BST_CHECKED : BST_UNCHECKED); return 0;
    case WM_CLOSE: repondre(IDCANCEL); return 0;
    case WM_DESTROY: q.fermee = 1; return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

void demander_appairage(const EtatLiaison *demande)
{
    memset(&q, 0, sizeof q);
    q.demande = demande->demande;
    q.code = demande->code;
    q.derniere_lecture = GetTickCount64();
    // L'icône voit la demande jusqu'à une seconde après le partage
    q.fin = GetTickCount64() + DELAI_REPONSE_APPAIRAGE_MS - 1000;
    if (!MultiByteToWideChar(CP_UTF8, 0, demande->autre, -1, q.autre, _countof(q.autre)) || !q.autre[0])
        wcsncpy_s(q.autre, _countof(q.autre), lire_texte("computer.unknown"), _TRUNCATE);
    lire_couleurs(THEME_DE_WINDOWS, &q.couleurs);
    q.fond = CreateSolidBrush(q.couleurs.fond);
    WCHAR titre[TAILLE_TEXTE_MONTRE], code[16];
    swprintf(code, _countof(code), L"%03u %03u", q.code / 1000, q.code % 1000);
    composer_texte(titre, _countof(titre), "approval.title", { "computer", q.autre }, { "code", code });
    WNDCLASSW classe = { .lpfnWndProc = procedure_appairage, .hInstance = GetModuleHandleW(NULL),
                         .lpszClassName = CLASSE_APPAIRAGE, .hCursor = LoadCursorW(NULL, IDC_ARROW) };
    RegisterClassW(&classe);
    // Sur l'écran où se trouve la souris
    POINT souris = { 0, 0 };
    GetCursorPos(&souris);
    MONITORINFO ecran = { .cbSize = sizeof ecran };
    GetMonitorInfoW(MonitorFromPoint(souris, MONITOR_DEFAULTTOPRIMARY), &ecran);
    // Au-dessus des autres : l'icône, sans fenêtre au premier plan, pourrait l'ouvrir derrière elles
    HWND fenetre = CreateWindowExW(WS_EX_TOPMOST | WS_EX_CONTROLPARENT | WS_EX_APPWINDOW, CLASSE_APPAIRAGE, titre,
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, ecran.rcWork.left, ecran.rcWork.top,
                                   100, 100, NULL, NULL, classe.hInstance, NULL);
    if (fenetre) {
        static const struct { WPARAM genre; int mesure; } ICONES[] = { { ICON_SMALL, SM_CXSMICON }, { ICON_BIG, SM_CXICON } };
        for (int i = 0; i < 2; i++) {
            q.icones[i] = creer_icone_etat(COULEUR_EN_MARCHE, GetSystemMetricsForDpi(ICONES[i].mesure, q.polices.ppp), 0);
            SendMessageW(fenetre, WM_SETICON, ICONES[i].genre, (LPARAM)q.icones[i]);
        }
        habiller_barre_de_titre(fenetre, &q.couleurs);
        ajuster(&ecran.rcWork);
        SendMessageW(fenetre, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
        ShowWindow(fenetre, SW_SHOWNORMAL);
        SetForegroundWindow(fenetre);
        // Une touche Entrée frappée au moment où la fenêtre s'ouvre ne doit pas accepter
        SetFocus(GetDlgItem(fenetre, BOUTON_APPAIRAGE_NON));
        MSG msg;
        while (!q.fermee) {
            if (GetMessageW(&msg, NULL, 0, 0) <= 0) {
                // L'icône s'arrête : sa propre boucle doit le voir aussi
                DestroyWindow(fenetre);
                PostQuitMessage(0);
                break;
            }
            if (!IsDialogMessageW(fenetre, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    for (int i = 0; i < 2; i++)
        if (q.icones[i])
            DestroyIcon(q.icones[i]);
    detruire_polices(&q.polices);
    DeleteObject(q.fond);
}
