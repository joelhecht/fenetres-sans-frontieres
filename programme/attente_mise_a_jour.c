// Fenêtre d'attente d'une mise à jour (attente_mise_a_jour.h)
#include "attente_mise_a_jour.h"

#include "liste_postes.h"
#include "place_du_panneau.h"
#include "textes.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { ID_TITRE = 250, ID_BARRE = 251, ID_TEXTE = 252 };
// Mesures à 96 points par pouce
enum { LARGEUR = 460, MARGE = 20, HAUTEUR_BARRE = 4 };
#define MINUTEUR 1
#define PERIODE_IMAGE_MS 30
#define PERIODE_LECTURE_MS 250
#define DUREE_ALLER_MS 1600  // traversée de la barre, quand l'avancement n'est pas connu
// wparam : pourcentage reçu du site officiel, ou AVANCEMENT_INCONNU
#define MESSAGE_AVANCEMENT (WM_APP + 1)
#define AVANCEMENT_INCONNU 101

static struct {
    HWND fenetre;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond;
    WPARAM avancement;
} f;

static int e(int mesure)
{
    return a_l_echelle(&f.polices, mesure);
}

static HFONT police_de(int id)
{
    return f.polices.polices[id == ID_TITRE ? POLICE_RESUME : POLICE_TEXTE];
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

// Au milieu de zone, à la taille de son contenu
static void ajuster(const RECT *zone)
{
    int y = empiler(ID_TITRE, e(18), 0) + e(16);
    y = empiler(ID_BARRE, y, e(HAUTEUR_BARRE)) + e(16);
    RECT cadre = { 0, 0, e(LARGEUR), empiler(ID_TEXTE, y, 0) + e(MARGE) };
    AdjustWindowRectExForDpi(&cadre, (DWORD)GetWindowLongPtrW(f.fenetre, GWL_STYLE), FALSE,
                             (DWORD)GetWindowLongPtrW(f.fenetre, GWL_EXSTYLE), f.polices.ppp);
    const int largeur = cadre.right - cadre.left, hauteur = cadre.bottom - cadre.top;
    SetWindowPos(f.fenetre, NULL, (zone->left + zone->right - largeur) / 2, (zone->top + zone->bottom - hauteur) / 2, largeur,
                 hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    RedrawWindow(f.fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void dessiner_barre(Dessin *d)
{
    const Couleurs *c = &f.couleurs;
    dessiner_arrondi(d, (RECT){ 0, 0, d->largeur, d->hauteur }, d->hauteur / 2, c->trait, c->trait);
    int gauche = 0, droite;
    if (f.avancement != AVANCEMENT_INCONNU) {
        droite = MulDiv(d->largeur, (int)f.avancement, 100);
    } else {
        // Un morceau qui entre par la gauche et sort par la droite
        const int morceau = d->largeur / 3;
        droite = MulDiv(d->largeur + morceau, (int)(GetTickCount64() % DUREE_ALLER_MS), DUREE_ALLER_MS);
        gauche = max(droite - morceau, 0);
        droite = min(droite, d->largeur);
    }
    // Moins longue que haute, elle n'aurait plus de bouts ronds
    if (droite - gauche >= d->hauteur)
        dessiner_arrondi(d, (RECT){ gauche, 0, droite, d->hauteur }, d->hauteur / 2, c->accent, c->accent);
}

static void dessiner_element(const DRAWITEMSTRUCT *element)
{
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, f.couleurs.fond))
        return;
    if (element->CtlID == ID_BARRE) {
        dessiner_barre(&d);
    } else {
        WCHAR texte[TAILLE_TEXTE_MONTRE];
        GetWindowTextW(element->hwndItem, texte, _countof(texte));
        dessiner_texte(&d, police_de((int)element->CtlID), f.couleurs.texte, texte, (RECT){ 0, 0, d.largeur, d.hauteur },
                       DT_LEFT | DT_WORDBREAK);
    }
    finir_dessin(&d);
}

// Hors du fil de la fenêtre : un partage en train de s'arrêter répond tard, et la barre se figerait
static DWORD WINAPI suivre_le_partage(LPVOID fenetre)
{
    SuiviAttente suivi = { 0 };
    int panneau_ferme = 0;
    for (;;) {
        EtatLiaison etat;
        const int lu = lire_etat_liaison(&etat);
        if (!panneau_ferme && installation_commencee(&suivi, lu ? &etat : NULL, GetTickCount64())) {
            // Une seule fois : l'utilisateur peut le rouvrir
            panneau_ferme = 1;
            HWND panneau = FindWindowW(CLASSE_PANNEAU, NULL);
            if (panneau)
                PostMessageW(panneau, WM_CLOSE, 0, 0);
        }
        if (attente_finie(&suivi, lu ? &etat : NULL, GetTickCount64())) {
            PostMessageW(fenetre, WM_CLOSE, 0, 0);
            return 0;
        }
        PostMessageW(fenetre, MESSAGE_AVANCEMENT,
                     lu && etat.site.etape == SITE_TELECHARGEMENT ? min(etat.site.pourcent, 100) : AVANCEMENT_INCONNU, 0);
        Sleep(PERIODE_LECTURE_MS);
    }
}

static void creer(const WCHAR *texte, int id)
{
    CreateWindowExW(0, L"STATIC", texte, WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, 0, 0, 0, 0, f.fenetre, (HMENU)(INT_PTR)id, NULL,
                    NULL);
}

static LRESULT CALLBACK procedure_attente(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE:
        f.fenetre = fenetre;
        creer_polices(&f.polices, GetDpiForWindow(fenetre));
        creer(((const CREATESTRUCTW *)lparam)->lpCreateParams, ID_TITRE);
        creer(L"", ID_BARRE);
        creer(lire_texte("update.installing_detail"), ID_TEXTE);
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
    case WM_TIMER: InvalidateRect(GetDlgItem(fenetre, ID_BARRE), NULL, FALSE); return 0;
    case MESSAGE_AVANCEMENT: f.avancement = wparam; return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE)
            DestroyWindow(fenetre);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

int montrer_attente_mise_a_jour(const WCHAR *version, ThemePanneau theme)
{
    if (FindWindowW(CLASSE_ATTENTE, NULL))
        return 0;
    memset(&f, 0, sizeof f);
    f.avancement = AVANCEMENT_INCONNU;
    lire_couleurs(theme, &f.couleurs);
    f.fond = CreateSolidBrush(f.couleurs.fond);
    WCHAR titre[TAILLE_TEXTE_MONTRE];
    composer_texte(titre, _countof(titre), "update.installing", { "version", version });
    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW classe = { .lpfnWndProc = procedure_attente, .hInstance = instance, .lpszClassName = CLASSE_ATTENTE,
                         .hCursor = LoadCursorW(NULL, IDC_ARROW), .hIcon = LoadIconW(instance, L"ICONE_PROGRAMME") };
    RegisterClassW(&classe);
    RECT zone;
    lire_zone_d_ouverture(NULL, &zone);
    HWND fenetre = CreateWindowExW(WS_EX_DLGMODALFRAME, CLASSE_ATTENTE, lire_texte("update.title"),
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, zone.left, zone.top, 100, 100, NULL,
                                   NULL, instance, titre);
    if (!fenetre)
        return 1;
    habiller_barre_de_titre(fenetre, &f.couleurs);
    ajuster(&zone);
    ShowWindow(fenetre, SW_SHOWNORMAL);
    SetForegroundWindow(fenetre);
    SetTimer(fenetre, MINUTEUR, PERIODE_IMAGE_MS, NULL);
    HANDLE fil = CreateThread(NULL, 0, suivre_le_partage, fenetre, 0, NULL);
    if (fil)
        CloseHandle(fil);
    else
        DestroyWindow(fenetre);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    detruire_polices(&f.polices);
    DeleteObject(f.fond);
    return 0;
}

void lancer_attente(const FichePoste *version)
{
    WCHAR programme[MAX_PATH], ligne[MAX_PATH + 64];
    char numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(version, numero);
    if (!GetModuleFileNameW(NULL, programme, MAX_PATH) ||
        swprintf(ligne, _countof(ligne), L"\"%ls\" " OPTION_ATTENTE L" %hs", programme, numero) < 0)
        return;
    STARTUPINFOW demarrage = { .cb = sizeof demarrage };
    PROCESS_INFORMATION p;
    if (CreateProcessW(programme, ligne, NULL, NULL, FALSE, 0, NULL, NULL, &demarrage, &p)) {
        // L'icône ou le panneau a le premier plan : la question vient d'y être cliquée
        AllowSetForegroundWindow(p.dwProcessId);
        CloseHandle(p.hThread);
        CloseHandle(p.hProcess);
    }
}

void fermer_attente(void)
{
    HWND fenetre = FindWindowW(CLASSE_ATTENTE, NULL);
    if (fenetre)
        PostMessageW(fenetre, WM_CLOSE, 0, 0);
}
