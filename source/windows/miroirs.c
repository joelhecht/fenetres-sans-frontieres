// Fenêtres miroirs : chacune montre, à sa place dans la zone d'affichage, le contenu d'une fenêtre d'origine.
// Les contenus sont gardés par fenêtre, dans le repère de la fenêtre : un miroir se déplace sans que son contenu
// ait à être renvoyé. Les miroirs sont des fenêtres sans barre de titre, à qui Windows donne les coins arrondis,
// le liseré et l'ombre de ses propres fenêtres : le contenu reçu est opaque, sans pourtour. Seul le contenu d'une
// fenêtre qui gère elle-même sa transparence (bulle d'aide, ombre dessinée, fond translucide) arrive avec son opacité :
// son miroir devient alors une fenêtre superposée, posée par UpdateLayeredWindow. Windows lui donne encore coins,
// liseré et ombre si sa forme a des coins arrondis, et rien avec des coins carrés (sonde_transparence_miroir decor).
// Le flou derrière un fond translucide n'est pas dans l'image reçue : c'est Windows, ici, qui le fait.
#include "fenetres_windows.h"

#include "entrees_windows.h"
#include "pourtour.h"
#include "zones_miroirs.h"

#include <dwmapi.h>
#include <stdlib.h>
#include <string.h>

// Délai avant de supprimer le contenu d'une fenêtre qui n'a plus de miroir : si elle revient aussitôt,
// l'autre poste peut continuer de n'envoyer que les tuiles changées
#define DELAI_CONTENU_ORPHELIN_MS 5000
// Une demande de rétablissement vaut activation tant que la fenêtre d'origine est rétablie dans ce délai
#define DELAI_RETABLISSEMENT_DEMANDE_MS 5000
// Posté au miroir rétabli à la demande de l'utilisateur d'ici : il s'active une fois le rétablissement terminé
#define MESSAGE_ACTIVER_MIROIR (WM_APP + 20)
// Puis il vérifie qu'il l'est encore après ce délai
#define MINUTEUR_ACTIVATION 1
#define DELAI_VERIFICATION_ACTIVATION_MS 300
// Miroir réduit ou rétabli ici : sans réponse de la fenêtre d'origine dans ce délai, il reprend l'état de celle-ci
#define MINUTEUR_DEMANDE 2
#define DELAI_DEMANDE_MS 3000

typedef struct {
    uint64_t identifiant;
    HBITMAP image;  // section DIB : ses pixels s'écrivent directement depuis n'importe quel fil
    uint8_t *pixels;
    uint32_t largeur, hauteur;
    ULONGLONG orphelin_depuis;  // 0 tant que la fenêtre a un miroir
    int transparent;            // au moins un pixel n'est pas opaque
    int voile;                  // transparent, mais seulement par un fond translucide (seulement_voilee)
} Contenu;

typedef struct {
    uint64_t identifiant;
    HWND fenetre;
    Zone contenu;          // place du contenu de la fenêtre d'origine, dans la zone source
    Zone cadre;            // cadre réel de la fenêtre d'origine, dans la zone source
    Zone montree;          // partie du cadre de la fenêtre d'origine que montre le miroir
    Zone affichee;         // place de cette partie dans la zone d'affichage
    int a_poser;           // image à reposer : taille ou partie montrée changée, ou jamais posée
    HBITMAP preparee;      // image composée à la taille du cadre, le temps d'un changement de taille ; NULL sinon
    int forme;             // forme appliquée (FORME_COINS_… et FORME_SANS_LISERE), -1 avant la première
    int superpose;         // fenêtre superposée (WS_EX_LAYERED), pour un contenu transparent
    int floute;            // Windows floute ce qui est derrière
    int utilise;
    int a_reduire;         // à réduire à la fin de la synchronisation en cours
    // L'utilisateur d'ici a demandé à rétablir le miroir réduit (bouton de la barre des tâches) : quand la fenêtre
    // d'origine l'est, le miroir est activé, comme Windows active une fenêtre qu'il rétablit
    ULONGLONG retablissement_demande;
    int active;  // la fenêtre d'origine était au premier plan sur l'autre poste au dernier état reçu
    int reduit;  // état voulu : celui de la fenêtre d'origine, ou celui demandé ici
    ULONGLONG demande_depuis;  // état demandé ici, que la fenêtre d'origine n'a pas encore pris ; 0 sinon
} Miroir;

struct Miroirs {
    HINSTANCE instance;
    SRWLOCK verrou;  // protège les contenus et leurs pixels
    Contenu contenus[MAX_FENETRES];
    int nb_contenus;
    Contenu *en_ecriture;  // contenu ouvert par commencer_ecriture_contenu, NULL sinon
    Miroir miroirs[MAX_FENETRES];
    int nb_miroirs;
    EtatFenetres dernier_etat;
    Correspondance derniere_correspondance;
    int a_resynchroniser;  // appliquer l'état même s'il n'a pas changé
    HCURSOR curseur;  // curseur au-dessus des miroirs, NULL pour celui de la classe
    PreparationMiroirs preparation;
};

static Miroir *miroir_d_identifiant(Miroirs *miroirs, uint64_t identifiant)
{
    for (int i = 0; i < miroirs->nb_miroirs; i++)
        if (miroirs->miroirs[i].identifiant == identifiant)
            return &miroirs->miroirs[i];
    return NULL;
}

static Contenu *contenu_d_identifiant(Miroirs *miroirs, uint64_t identifiant)
{
    for (int i = 0; i < miroirs->nb_contenus; i++)
        if (miroirs->contenus[i].identifiant == identifiant)
            return &miroirs->contenus[i];
    return NULL;
}

static void supprimer_contenu(Miroirs *miroirs, uint64_t identifiant)
{
    for (int i = 0; i < miroirs->nb_contenus; i++) {
        if (miroirs->contenus[i].identifiant == identifiant) {
            DeleteObject(miroirs->contenus[i].image);
            miroirs->contenus[i] = miroirs->contenus[--miroirs->nb_contenus];
            return;
        }
    }
}

static int32_t largeur_zone(Zone z)
{
    return z.droite - z.gauche;
}

static int32_t hauteur_zone(Zone z)
{
    return z.bas - z.haut;
}

#define COTE_COIN 16  // les coins arrondis de Windows 11 et le liseré tiennent dans cette marge, à l'échelle 100 %

// Pour chaque pixel d'un axe de l'image composée, celui du contenu à prendre : les marges de chaque côté sont reprises
// telles quelles, l'intérieur est étiré au plus proche voisin
static int32_t *table_axe(int32_t cote_compose, int32_t cote_contenu)
{
    int32_t *table = malloc((size_t)cote_compose * sizeof *table);
    if (!table)
        return NULL;
    int32_t marge = min(COTE_COIN, min(cote_contenu, cote_compose) / 2);
    int32_t interieur_compose = cote_compose - 2 * marge, interieur_contenu = cote_contenu - 2 * marge;
    for (int32_t i = 0; i < cote_compose; i++) {
        if (i < marge)
            table[i] = i;
        else if (i >= cote_compose - marge)
            table[i] = cote_contenu - (cote_compose - i);
        else
            table[i] = marge + (int32_t)((int64_t)(i - marge) * interieur_contenu / interieur_compose);
    }
    return table;
}

// Image du miroir quand le cadre de la fenêtre a changé de taille avant que son nouveau contenu n'arrive : le contenu
// est étiré à la taille du cadre, sauf ses bords, repris tels quels pour garder nets la barre de titre et les bords.
static HBITMAP composer_image(const Contenu *contenu, int32_t largeur, int32_t hauteur)
{
    BITMAPINFO info = { 0 };
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = largeur;
    info.bmiHeader.biHeight = -hauteur;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    uint32_t *pixels = NULL;
    HBITMAP image = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
    int32_t *colonnes = table_axe(largeur, (int32_t)contenu->largeur);
    int32_t *lignes = table_axe(hauteur, (int32_t)contenu->hauteur);
    if (image && colonnes && lignes) {
        const uint32_t *source = (const uint32_t *)contenu->pixels;
        for (int32_t l = 0; l < hauteur; l++) {
            const uint32_t *ligne_source = source + (size_t)lignes[l] * contenu->largeur;
            uint32_t *destination = pixels + (size_t)l * largeur;
            for (int32_t c = 0; c < largeur; c++)
                destination[c] = ligne_source[colonnes[c]];
        }
    } else if (image) {
        DeleteObject(image);
        image = NULL;
    }
    free(colonnes);
    free(lignes);
    return image;
}

static Miroir *miroir_de_fenetre(Miroirs *miroirs, HWND fenetre)
{
    for (int i = 0; miroirs && i < miroirs->nb_miroirs; i++)
        if (miroirs->miroirs[i].fenetre == fenetre)
            return &miroirs->miroirs[i];
    return NULL;
}

// Position, dans le contenu, de la partie montrée ; elle peut déborder du contenu. Renvoie 1 si le contenu a la taille
// du cadre et couvre cette partie : il suffit de la montrer. Sinon, la fenêtre change de taille et l'image est
// composée, que le cadre soit plus grand ou plus petit que le contenu. Appelée sous verrou.
static int contenu_couvre(const Miroir *miroir, const Contenu *contenu, int32_t *x, int32_t *y)
{
    *x = miroir->montree.gauche - miroir->contenu.gauche;
    *y = miroir->montree.haut - miroir->contenu.haut;
    return (int32_t)contenu->largeur == largeur_zone(miroir->cadre) &&
           (int32_t)contenu->hauteur == hauteur_zone(miroir->cadre) && *x >= 0 && *y >= 0 &&
           *x + largeur_zone(miroir->affichee) <= (int32_t)contenu->largeur &&
           *y + hauteur_zone(miroir->affichee) <= (int32_t)contenu->hauteur;
}

// À appeler juste avant de changer la taille du miroir. Windows peut afficher l'écran avant la fin du dessin, et ce qui
// n'est pas encore peint est alors noir (constaté, sonde_agrandissement_miroir) : composée d'avance, l'image est
// dessinée aussitôt, ce qui rend ce cas rare.
static void preparer_image(Miroirs *miroirs, Miroir *miroir)
{
    AcquireSRWLockShared(&miroirs->verrou);
    const Contenu *contenu = contenu_d_identifiant(miroirs, miroir->identifiant);
    int32_t x, y;
    if (contenu && !zone_vide(miroir->affichee) && !contenu_couvre(miroir, contenu, &x, &y))
        miroir->preparee = composer_image(contenu, largeur_zone(miroir->cadre), hauteur_zone(miroir->cadre));
    ReleaseSRWLockShared(&miroirs->verrou);
}

static void oublier_image_preparee(Miroir *miroir)
{
    if (miroir->preparee)
        DeleteObject(miroir->preparee);
    miroir->preparee = NULL;
}

// Dessine le contenu du miroir dans sa zone cliente, qui couvre toute la fenêtre
static void dessiner_miroir(Miroirs *miroirs, const Miroir *miroir, HDC dc)
{
    int32_t largeur = miroir->affichee.droite - miroir->affichee.gauche;
    int32_t hauteur = miroir->affichee.bas - miroir->affichee.haut;
    AcquireSRWLockShared(&miroirs->verrou);
    Contenu *contenu = contenu_d_identifiant(miroirs, miroir->identifiant);
    if (contenu && largeur > 0 && hauteur > 0) {
        int32_t x, y;
        int couvre = contenu_couvre(miroir, contenu, &x, &y);
        // L'image composée a la taille du cadre entier ; le miroir en montre la partie voulue
        HBITMAP composee = couvre             ? NULL
                           : miroir->preparee ? miroir->preparee
                                              : composer_image(contenu, largeur_zone(miroir->cadre),
                                                               hauteur_zone(miroir->cadre));
        HDC dc_image = CreateCompatibleDC(dc);
        if (dc_image && (couvre || composee)) {
            HGDIOBJ precedente = SelectObject(dc_image, couvre ? contenu->image : composee);
            int origine_x = couvre ? x : miroir->montree.gauche - miroir->cadre.gauche;
            int origine_y = couvre ? y : miroir->montree.haut - miroir->cadre.haut;
            BitBlt(dc, 0, 0, largeur, hauteur, dc_image, origine_x, origine_y, SRCCOPY);
            SelectObject(dc_image, precedente);
        }
        if (dc_image)
            DeleteDC(dc_image);
        if (composee && composee != miroir->preparee)
            DeleteObject(composee);
    } else if (largeur > 0 && hauteur > 0) {
        // Contenu pas encore arrivé
        RECT tout = { 0, 0, largeur, hauteur };
        FillRect(dc, &tout, (HBRUSH)GetStockObject(GRAY_BRUSH));
    }
    ReleaseSRWLockShared(&miroirs->verrou);
}

// Image d'un miroir superposé, opacité comprise : la partie montrée, dessinée comme dans WM_PAINT, dans une image
// à 32 bits que BitBlt remplit octet pour octet
static void poser_superpose(Miroirs *miroirs, const Miroir *miroir)
{
    int32_t largeur = miroir->affichee.droite - miroir->affichee.gauche;
    int32_t hauteur = miroir->affichee.bas - miroir->affichee.haut;
    if (largeur <= 0 || hauteur <= 0)
        return;
    BITMAPINFO info = { .bmiHeader = { .biSize = sizeof info.bmiHeader, .biWidth = largeur, .biHeight = -hauteur,
                                       .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB } };
    void *pixels = NULL;
    HDC ecran = GetDC(NULL);
    HDC dc = CreateCompatibleDC(ecran);
    HBITMAP image = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0) : NULL;
    if (image) {
        HGDIOBJ precedente = SelectObject(dc, image);
        dessiner_miroir(miroirs, miroir, dc);
        GdiFlush();
        POINT origine = { 0, 0 };
        SIZE taille = { largeur, hauteur };
        BLENDFUNCTION melange = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        // Sans position : le miroir garde celle que synchroniser_miroirs lui a donnée
        UpdateLayeredWindow(miroir->fenetre, ecran, NULL, &taille, dc, &origine, 0, &melange, ULW_ALPHA);
        SelectObject(dc, precedente);
        DeleteObject(image);
    }
    if (dc)
        DeleteDC(dc);
    ReleaseDC(NULL, ecran);
}

// Flou de ce qui est derrière la fenêtre. SetWindowCompositionAttribute n'est pas documentée ; le réglage documenté
// (DWMWA_SYSTEMBACKDROP_TYPE) ne donne qu'un gris uni à un miroir (sonde_flou_miroir). Sans elle, pas de flou.
static void flouter_derriere(HWND fenetre, int flou)
{
    typedef struct {
        int etat, drapeaux;
        DWORD couleur;
        int animation;
    } ReglageAccent;
    typedef struct {
        int attribut;
        void *donnees;
        SIZE_T taille;
    } AttributComposition;
    typedef BOOL(WINAPI * PoserAttribut)(HWND, AttributComposition *);
    enum { ATTRIBUT_ACCENT = 19, ACCENT_AUCUN = 0, ACCENT_FLOU = 3 };
    static PoserAttribut poser = NULL;
    static int cherche = 0;
    if (!cherche) {
        poser = (PoserAttribut)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
        cherche = 1;
    }
    ReglageAccent reglage = { .etat = flou ? ACCENT_FLOU : ACCENT_AUCUN };
    AttributComposition attribut = { ATTRIBUT_ACCENT, &reglage, sizeof reglage };
    if (poser)
        poser(fenetre, &attribut);
}

// Redessine le miroir tout de suite, sans attendre que Windows le demande. Un contenu transparent est posé dans une
// fenêtre superposée, les autres dans une fenêtre ordinaire ; le miroir change de genre quand son contenu en change.
static void poser_miroir(Miroirs *miroirs, Miroir *miroir)
{
    AcquireSRWLockShared(&miroirs->verrou);
    const Contenu *contenu = contenu_d_identifiant(miroirs, miroir->identifiant);
    int transparent = contenu && contenu->transparent, voile = contenu && contenu->voile;
    ReleaseSRWLockShared(&miroirs->verrou);
    if (transparent != miroir->superpose) {
        LONG_PTR etendu = GetWindowLongPtrW(miroir->fenetre, GWL_EXSTYLE);
        SetWindowLongPtrW(miroir->fenetre, GWL_EXSTYLE, transparent ? etendu | WS_EX_LAYERED : etendu & ~WS_EX_LAYERED);
        miroir->superpose = transparent;
    }
    // Seulement pour les fenêtres qui ont un bouton : une bulle d'aide apparaît en fondu, le flou la précéderait
    int floute = voile && (GetWindowLongPtrW(miroir->fenetre, GWL_STYLE) & WS_SYSMENU);
    if (floute != miroir->floute) {
        flouter_derriere(miroir->fenetre, floute);
        miroir->floute = floute;
    }
    if (transparent)
        poser_superpose(miroirs, miroir);
    else
        RedrawWindow(miroir->fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
    miroir->a_poser = 0;
}

// Renvoie 1 si un pixel du contenu n'est pas opaque
static int contenu_transparent(const Contenu *contenu)
{
    const uint32_t *p = (const uint32_t *)contenu->pixels;
    size_t n = (size_t)contenu->largeur * contenu->hauteur;
    for (size_t i = 0; i < n; i++)
        if ((p[i] >> 24) != 255)
            return 1;
    return 0;
}

static void transmettre_commande(HWND fenetre, uint8_t commande)
{
    Miroirs *miroirs = (Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
    const Miroir *miroir = miroir_de_fenetre(miroirs, fenetre);
    if (miroir && miroirs->preparation.commande)
        miroirs->preparation.commande(miroir->identifiant, commande, miroirs->preparation.contexte);
}

static void noter_demande(Miroir *miroir, int reduit)
{
    miroir->reduit = reduit;
    miroir->demande_depuis = GetTickCount64();
    SetTimer(miroir->fenetre, MINUTEUR_DEMANDE, DELAI_DEMANDE_MS, NULL);
}

// Miroir qui reste, et dont la fenêtre d'origine est déjà active sur l'autre poste : l'activer ici ne lui prend pas
// la fenêtre dont son utilisateur se sert
static int peut_devenir_actif(HWND fenetre, void *contexte)
{
    const Miroir *miroir = miroir_de_fenetre(contexte, fenetre);
    return miroir && miroir->utilise && !miroir->a_reduire && miroir->active;
}

// Fermé d'ici, le miroir actif laisse la place au suivant, comme entre fenêtres d'un même poste. L'état reçu à cet
// instant n'en montre pas toujours un d'actif : Firefox cache sa fenêtre avant que Windows en active une autre.
static int reste_apres_un_geste_d_ici(HWND fenetre, void *contexte)
{
    const Miroir *miroir = miroir_de_fenetre(contexte, fenetre);
    return miroir && miroir->utilise && !miroir->a_reduire;
}

// Réduit tout de suite, sans attendre la fenêtre d'origine : pendant Windows + M, Windows réduit les fenêtres une à une
// et active la suivante ; un miroir encore ouvert serait activé, et sa fenêtre d'origine rétablie.
static void reduire_miroir(Miroirs *miroirs, Miroir *miroir)
{
    noter_demande(miroir, 1);
    if (GetForegroundWindow() == miroir->fenetre) {
        miroir->a_reduire = 1;  // écarté du choix
        remplacer_miroir_actif(peut_devenir_actif, miroirs);
        miroir->a_reduire = 0;
    }
    ShowWindow(miroir->fenetre, SW_SHOWMINNOACTIVE);
}

// Renvoie 1 si le miroir doit prendre l'état reçu, 0 s'il garde celui demandé ici, encore attendu de l'autre poste
static int suit_l_etat_recu(Miroir *miroir, int reduit)
{
    if (miroir->demande_depuis && miroir->reduit != reduit)
        return 0;
    miroir->demande_depuis = 0;
    miroir->reduit = reduit;
    return 1;
}

// Windows a grisé les commandes d'après le miroir : c'est l'état de la fenêtre d'origine qui compte.
// « Déplacer » le reste toujours : le miroir bougerait seul, et se séparerait de sa fenêtre.
static void griser_menu_systeme(const Miroirs *miroirs, const Miroir *miroir, HMENU menu)
{
    uint8_t drapeaux = 0;
    for (uint32_t i = 0; i < miroirs->dernier_etat.nb_fenetres; i++)
        if (miroirs->dernier_etat.fenetres[i].identifiant == miroir->identifiant)
            drapeaux = miroirs->dernier_etat.fenetres[i].drapeaux;
    int reduit = IsIconic(miroir->fenetre) != 0, agrandie = !reduit && (drapeaux & FENETRE_AGRANDIE);
    const struct {
        UINT commande;
        int possible;
    } COMMANDES[] = { { SC_RESTORE, reduit || agrandie },
                      { SC_MOVE, 0 },
                      { SC_MINIMIZE, !reduit && !(drapeaux & FENETRE_NON_REDUCTIBLE) },
                      { SC_MAXIMIZE, !agrandie && !(drapeaux & FENETRE_NON_AGRANDISSABLE) } };
    for (int i = 0; i < (int)ARRAYSIZE(COMMANDES); i++)
        EnableMenuItem(menu, COMMANDES[i].commande, MF_BYCOMMAND | (COMMANDES[i].possible ? MF_ENABLED : MF_GRAYED));
}

static LRESULT CALLBACK procedure_miroir(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    // La barre des tâches annonce le bouton du miroir : sa pastille peut être posée
    static UINT bouton_cree = 0;
    if (!bouton_cree)
        bouton_cree = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (message == bouton_cree) {
        poser_pastille_miroir(fenetre);
        return 0;
    }
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(fenetre, &ps);
        Miroirs *miroirs = (Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
        const Miroir *miroir = miroir_de_fenetre(miroirs, fenetre);
        if (miroir)
            dessiner_miroir(miroirs, miroir, dc);
        EndPaint(fenetre, &ps);
        return 0;
    }
    // Un miroir reçoit la souris comme une fenêtre ordinaire : sur une fenêtre transparente à la souris,
    // Windows ne produit aucun défilement à partir du pavé tactile (constaté). Un clic l'active et le fait passer
    // devant ; le clic lui-même part vers l'autre poste, il n'a rien d'autre à produire ici (ni menu contextuel,
    // ni commande d'application).
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
    case WM_XBUTTONDBLCLK:
        return message >= WM_XBUTTONDOWN ? TRUE : 0;
    case WM_ERASEBKGND:
        return 1;
    // Barre de titre déclarée pour son ombre (regler_cadre), jamais montrée : la zone cliente couvre toute la fenêtre,
    // Windows n'en redessine rien à l'activation, et n'impose pas sa taille minimale
    case WM_NCCALCSIZE:
        return 0;
    case WM_NCACTIVATE:
        return DefWindowProcW(fenetre, message, wparam, -1);
    case WM_GETMINMAXINFO: {
        MINMAXINFO *limites = (MINMAXINFO *)lparam;
        limites->ptMinTrackSize = (POINT){ 1, 1 };
        limites->ptMaxTrackSize = (POINT){ SHRT_MAX, SHRT_MAX };
        return 0;
    }
    case WM_INITMENUPOPUP: {
        Miroirs *miroirs = (Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
        Miroir *miroir = miroir_de_fenetre(miroirs, fenetre);
        if (!miroir || !HIWORD(lparam))
            break;
        griser_menu_systeme(miroirs, miroir, (HMENU)wparam);
        return 0;
    }
    // Rétablir, agrandir, fermer : c'est à la fenêtre d'origine de le faire, et l'état reçu décide ensuite de celui du
    // miroir. Réduire : les deux à la fois. La barre des tâches et Alt+Tab les envoient au miroir.
    case WM_SYSCOMMAND: {
        WPARAM commande = wparam & 0xFFF0;
        // Alt frappé seul : le menu système s'ouvrirait, et la boucle de Windows qui le tient garderait la souris et ce
        // fil jusqu'à un clic. Alt+Espace, qui porte un caractère, l'ouvre toujours.
        if (commande == SC_KEYMENU && !lparam)
            return 0;
        // « Restaurer » rouvre un miroir réduit, et remet à sa taille un miroir agrandi
        uint8_t transmise = commande == SC_MINIMIZE   ? COMMANDE_REDUIRE
                            : commande == SC_RESTORE  ? (IsIconic(fenetre) ? COMMANDE_RETABLIR
                                                                           : COMMANDE_REMETTRE_A_SA_TAILLE)
                            : commande == SC_MAXIMIZE ? COMMANDE_AGRANDIR
                            : commande == SC_CLOSE    ? COMMANDE_FERMER
                                                      : COMMANDE_ACTIVER;
        if (transmise == COMMANDE_ACTIVER)
            break;
        Miroir *miroir = miroir_de_fenetre((Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA), fenetre);
        if (miroir && transmise == COMMANDE_RETABLIR)
            miroir->retablissement_demande = GetTickCount64();
        transmettre_commande(fenetre, transmise);
        if (transmise == COMMANDE_FERMER)
            noter_geste_sur_miroir();
        if (miroir && transmise == COMMANDE_REDUIRE && !IsIconic(fenetre))
            reduire_miroir((Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA), miroir);
        return 0;
    }
    case WM_CLOSE:
        transmettre_commande(fenetre, COMMANDE_FERMER);
        noter_geste_sur_miroir();
        return 0;
    case WM_SIZE: {
        // Rétabli, par l'état reçu ou autrement (constaté : parfois sans passer par l'état reçu), alors que
        // l'utilisateur d'ici l'a demandé : il devient actif, une fois le rétablissement terminé
        Miroir *miroir = miroir_de_fenetre((Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA), fenetre);
        if (wparam == SIZE_RESTORED && miroir && miroir->retablissement_demande)
            PostMessageW(fenetre, MESSAGE_ACTIVER_MIROIR, 0, 0);
        // Réduit ou rétabli par Windows lui-même, sans commande (Windows + D) : la fenêtre d'origine doit suivre
        if (miroir && (wparam == SIZE_MINIMIZED) != miroir->reduit) {
            noter_demande(miroir, wparam == SIZE_MINIMIZED);
            miroir->a_poser = 1;
            if (miroir->reduit || !miroir->retablissement_demande)
                transmettre_commande(fenetre, miroir->reduit ? COMMANDE_REDUIRE : COMMANDE_RETABLIR);
        }
        break;
    }
    case MESSAGE_ACTIVER_MIROIR: {
        Miroir *miroir = miroir_de_fenetre((Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA), fenetre);
        if (miroir && miroir->retablissement_demande && !IsIconic(fenetre)) {
            if (GetTickCount64() - miroir->retablissement_demande < DELAI_RETABLISSEMENT_DEMANDE_MS &&
                GetForegroundWindow() != fenetre)
                activer_fenetre(fenetre);
            // La barre des tâches peut reprendre l'activation un peu plus tard, en finissant de traiter le clic sur
            // le bouton (constaté : un rétablissement sur deux à quatre) : vérification différée
            SetTimer(fenetre, MINUTEUR_ACTIVATION, DELAI_VERIFICATION_ACTIVATION_MS, NULL);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == MINUTEUR_ACTIVATION) {
            KillTimer(fenetre, MINUTEUR_ACTIVATION);
            Miroir *miroir = miroir_de_fenetre((Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA), fenetre);
            // Reprise seulement à une barre des tâches : une fenêtre choisie entre-temps par l'utilisateur la garde
            WCHAR classe[64] = L"";
            HWND devant = GetForegroundWindow();
            int barre = !devant || (GetClassNameW(devant, classe, (int)ARRAYSIZE(classe)) &&
                                    (wcscmp(classe, L"Shell_TrayWnd") == 0 ||
                                     wcscmp(classe, L"Shell_SecondaryTrayWnd") == 0));
            if (miroir && !IsIconic(fenetre) && devant != fenetre && barre)
                activer_fenetre(fenetre);
            if (miroir)
                miroir->retablissement_demande = 0;
            return 0;
        }
        if (wparam == MINUTEUR_DEMANDE) {
            KillTimer(fenetre, MINUTEUR_DEMANDE);
            Miroirs *miroirs = (Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
            Miroir *miroir = miroir_de_fenetre(miroirs, fenetre);
            if (miroir && miroir->demande_depuis) {
                static EtatFenetres etat;
                miroir->demande_depuis = 0;
                miroirs->a_resynchroniser = 1;
                etat = miroirs->dernier_etat;
                Correspondance correspondance = miroirs->derniere_correspondance;
                synchroniser_miroirs(miroirs, &etat, &correspondance);
            }
            return 0;
        }
        break;
    case WM_DESTROY:
        liberer_identite_miroir(fenetre);
        RemovePropW(fenetre, PROPRIETE_BORDS_MIROIR);
        break;
    case WM_DPICHANGED:
        // La taille d'un miroir est celle de la fenêtre d'origine, quelle que soit l'échelle de l'écran
        return 0;
    case WM_SETCURSOR: {
        // Son menu système ouvert, Windows lui demande aussi le curseur à montrer sur le menu : la flèche
        Miroirs *miroirs = (Miroirs *)GetWindowLongPtrW(fenetre, GWLP_USERDATA);
        if (miroirs && miroirs->curseur && LOWORD(lparam) == HTCLIENT) {
            SetCursor(miroirs->curseur);
            return TRUE;
        }
        break;
    }
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

void definir_preparation_miroirs(Miroirs *miroirs, const PreparationMiroirs *preparation)
{
    miroirs->preparation = *preparation;
}

void definir_curseur_miroirs(Miroirs *miroirs, HCURSOR curseur)
{
    miroirs->curseur = curseur;
    // Le menu système d'un miroir, qui peut le recouvrir, garde la flèche
    GUITHREADINFO fil = { .cbSize = sizeof fil };
    if (GetGUIThreadInfo(GetCurrentThreadId(), &fil) && (fil.flags & GUI_INMENUMODE))
        return;
    // Windows ne redemande le curseur qu'au prochain mouvement : si la souris est déjà sur un miroir, on l'applique
    POINT position;
    GetCursorPos(&position);
    for (int i = 0; i < miroirs->nb_miroirs; i++) {
        RECT r;
        if (GetWindowRect(miroirs->miroirs[i].fenetre, &r) && PtInRect(&r, position)) {
            SetCursor(curseur ? curseur : LoadCursorW(NULL, IDC_ARROW));
            return;
        }
    }
}

Miroirs *creer_miroirs(HINSTANCE instance)
{
    WNDCLASSW classe = {
        .lpfnWndProc = procedure_miroir,
        .hInstance = instance,
        .hCursor = LoadCursorW(NULL, IDC_ARROW),
        .lpszClassName = CLASSE_MIROIR,
    };
    RegisterClassW(&classe);
    Miroirs *miroirs = calloc(1, sizeof *miroirs);
    if (!miroirs)
        return NULL;
    miroirs->instance = instance;
    InitializeSRWLock(&miroirs->verrou);
    return miroirs;
}

uint8_t *commencer_ecriture_contenu(Miroirs *miroirs, uint64_t identifiant, uint32_t largeur, uint32_t hauteur, size_t *pas)
{
    AcquireSRWLockExclusive(&miroirs->verrou);
    ULONGLONG maintenant = GetTickCount64();
    for (int i = miroirs->nb_contenus - 1; i >= 0; i--) {
        Contenu *c = &miroirs->contenus[i];
        if (c->orphelin_depuis && maintenant - c->orphelin_depuis > DELAI_CONTENU_ORPHELIN_MS)
            supprimer_contenu(miroirs, c->identifiant);
    }
    Contenu *contenu = contenu_d_identifiant(miroirs, identifiant);
    if (contenu && (contenu->largeur != largeur || contenu->hauteur != hauteur)) {
        supprimer_contenu(miroirs, identifiant);
        contenu = NULL;
    }
    if (!contenu && miroirs->nb_contenus < MAX_FENETRES && largeur > 0 && hauteur > 0) {
        BITMAPINFO info = { 0 };
        info.bmiHeader.biSize = sizeof info.bmiHeader;
        info.bmiHeader.biWidth = (LONG)largeur;
        info.bmiHeader.biHeight = -(LONG)hauteur;  // négatif : lignes rangées de haut en bas
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *pixels = NULL;
        HBITMAP image = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
        if (image) {
            contenu = &miroirs->contenus[miroirs->nb_contenus++];
            contenu->identifiant = identifiant;
            contenu->image = image;
            contenu->pixels = pixels;
            contenu->largeur = largeur;
            contenu->hauteur = hauteur;
            // Le contenu arrive parfois avant l'état qui annonce la fenêtre : il patiente comme un orphelin,
            // jusqu'à ce que synchroniser_miroirs lui trouve un miroir
            contenu->orphelin_depuis = maintenant;
        }
    }
    *pas = (size_t)largeur * 4;
    miroirs->en_ecriture = contenu;
    return contenu ? contenu->pixels : NULL;
}

void terminer_ecriture_contenu(Miroirs *miroirs)
{
    Contenu *c = miroirs->en_ecriture;
    if (c) {
        c->transparent = contenu_transparent(c);
        c->voile = c->transparent && seulement_voilee(c->pixels, c->largeur, c->hauteur, (size_t)c->largeur * 4);
    }
    miroirs->en_ecriture = NULL;
    ReleaseSRWLockExclusive(&miroirs->verrou);
}

const uint8_t *commencer_lecture_contenu(Miroirs *miroirs, uint64_t identifiant, uint32_t *largeur, uint32_t *hauteur,
                                         size_t *pas)
{
    AcquireSRWLockShared(&miroirs->verrou);
    Contenu *contenu = contenu_d_identifiant(miroirs, identifiant);
    if (!contenu)
        return NULL;
    *largeur = contenu->largeur;
    *hauteur = contenu->hauteur;
    *pas = (size_t)contenu->largeur * 4;
    return contenu->pixels;
}

void terminer_lecture_contenu(Miroirs *miroirs)
{
    ReleaseSRWLockShared(&miroirs->verrou);
}

static Miroir *creer_miroir(Miroirs *miroirs, uint64_t identifiant)
{
    if (miroirs->nb_miroirs == MAX_FENETRES)
        return NULL;
    // Fenêtre d'outil, jusqu'à ce que le préparateur lui donne l'identité de sa fenêtre d'origine. Chaque miroir est
    // indépendant des autres : avec un propriétaire commun, Windows les ferait tous passer devant dès que l'un passe
    // devant.
    HWND fenetre = CreateWindowExW(WS_EX_TOOLWINDOW, CLASSE_MIROIR, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                                   miroirs->instance, NULL);
    if (!fenetre)
        return NULL;
    // La barre des tâches annonce le bouton par un message qu'un programme lancé en administrateur ne reçoit pas de
    // l'explorateur, moins privilégié, sans cette autorisation (constaté : aucune pastille posée)
    ChangeWindowMessageFilterEx(fenetre, RegisterWindowMessageW(L"TaskbarButtonCreated"), MSGFLT_ALLOW, NULL);
    // Avant sa première apparition : la barre des tâches choisit alors le bouton et son groupe
    if (miroirs->preparation.preparer)
        miroirs->preparation.preparer(fenetre, identifiant, miroirs->preparation.contexte);
    // Ombre des fenêtres de ce poste, grâce à une marge de cadre d'un pixel ; coins et liseré suivent la fenêtre
    // d'origine (appliquer_forme)
    MARGINS marges = { 1, 1, 1, 1 };
    DwmExtendFrameIntoClientArea(fenetre, &marges);
    // Windows anime l'apparition et la réduction des fenêtres à barre de titre : le miroir suit sa fenêtre sans délai
    BOOL sans_animation = TRUE;
    DwmSetWindowAttribute(fenetre, DWMWA_TRANSITIONS_FORCEDISABLED, &sans_animation, sizeof sans_animation);
    SetWindowLongPtrW(fenetre, GWLP_USERDATA, (LONG_PTR)miroirs);
    Miroir *miroir = &miroirs->miroirs[miroirs->nb_miroirs++];
    memset(miroir, 0, sizeof *miroir);
    miroir->identifiant = identifiant;
    miroir->fenetre = fenetre;
    miroir->a_poser = 1;
    miroir->forme = -1;
    return miroir;
}

// Coins et liseré de la fenêtre d'origine, dessinés par Windows comme pour les fenêtres de ce poste
static void appliquer_forme(Miroir *miroir, uint8_t forme)
{
    if (miroir->forme == forme)
        return;
    uint8_t coins = forme & FORME_MASQUE_COINS;
    DWM_WINDOW_CORNER_PREFERENCE preference = coins == FORME_COINS_CARRES  ? DWMWCP_DONOTROUND
                                              : coins == FORME_COINS_PETITS ? DWMWCP_ROUNDSMALL
                                                                            : DWMWCP_ROUND;
    DwmSetWindowAttribute(miroir->fenetre, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof preference);
    COLORREF bordure = (forme & FORME_SANS_LISERE) ? DWMWA_COLOR_NONE : DWMWA_COLOR_DEFAULT;
    DwmSetWindowAttribute(miroir->fenetre, DWMWA_BORDER_COLOR, &bordure, sizeof bordure);
    miroir->forme = forme;
}

// Une barre de titre, déclarée sans être montrée, fait donner par Windows l'ombre des vraies fenêtres : plus marquée
// pour la fenêtre active, et présente aussi autour des coins carrés. Pas pour un menu, ni pour une fenêtre agrandie :
// son ombre déborderait sur l'écran voisin.
static void regler_cadre(Miroir *miroir, uint8_t forme, uint8_t drapeaux)
{
    LONG_PTR style = GetWindowLongPtrW(miroir->fenetre, GWL_STYLE);
    int cadre = !(drapeaux & FENETRE_AGRANDIE) && (!(forme & FORME_SANS_LISERE) || (style & WS_SYSMENU));
    LONG_PTR voulu = cadre ? style | WS_CAPTION : style & ~(LONG_PTR)WS_CAPTION;
    if (voulu == style)
        return;
    SetWindowLongPtrW(miroir->fenetre, GWL_STYLE, voulu);
    SetWindowPos(miroir->fenetre, NULL, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Sans barre de titre et couvrant tout l'écran, le miroir d'une fenêtre agrandie passerait pour un plein écran : une barre des
// tâches masquée automatiquement ne se montrerait plus. À régler avant de le mettre à sa taille.
static void regler_plein_ecran(Miroir *miroir, uint8_t drapeaux)
{
    int agrandie = (drapeaux & FENETRE_AGRANDIE) != 0;
    if (agrandie == (GetPropW(miroir->fenetre, PROPRIETE_PAS_PLEIN_ECRAN) != NULL))
        return;
    if (agrandie)
        SetPropW(miroir->fenetre, PROPRIETE_PAS_PLEIN_ECRAN, (HANDLE)1);
    else
        RemovePropW(miroir->fenetre, PROPRIETE_PAS_PLEIN_ECRAN);
}

// Renvoie 1 si haute est au-dessus de basse dans l'empilement des fenêtres
static int est_devant(HWND haute, HWND basse)
{
    for (HWND f = GetWindow(basse, GW_HWNDPREV); f; f = GetWindow(f, GW_HWNDPREV))
        if (f == haute)
            return 1;
    return 0;
}

// Chaque fenêtre prend la taille de son contenu, s'il est arrivé : le miroir montre alors toute son image et rien
// d'autre, même quand la fenêtre d'origine vient de changer de taille et que son image a un temps de retard
static void ajuster_au_contenu(Miroirs *miroirs, const EtatFenetres *etat, EtatFenetres *ajuste)
{
    *ajuste = *etat;
    AcquireSRWLockShared(&miroirs->verrou);
    for (uint32_t i = 0; i < ajuste->nb_fenetres; i++) {
        DescriptionFenetre *f = &ajuste->fenetres[i];
        const Contenu *contenu = contenu_d_identifiant(miroirs, f->identifiant);
        if (contenu) {
            f->zone.droite = f->zone.gauche + (int32_t)contenu->largeur;
            f->zone.bas = f->zone.haut + (int32_t)contenu->hauteur;
        }
    }
    ReleaseSRWLockShared(&miroirs->verrou);
}

// HWND_TOP seul ne passe pas devant la fenêtre au premier plan d'un autre programme ; ce détour, si
static void passer_devant_tout(HWND fenetre)
{
    UINT options = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    SetWindowPos(fenetre, HWND_TOPMOST, 0, 0, 0, 0, options);
    SetWindowPos(fenetre, HWND_NOTOPMOST, 0, 0, 0, 0, options);
}

// La fenêtre de ce rang et celles qui sont devant elle sur l'autre poste passent devant celles d'ici, dans leur ordre :
// rangé sous elles seulement, son miroir pourrait se retrouver derrière une fenêtre d'ici
static void passer_devant_avec_ses_voisines(Miroirs *miroirs, const EtatFenetres *etat, uint32_t rang)
{
    for (uint32_t i = rang + 1; i-- > 0;) {
        const Miroir *m = miroir_d_identifiant(miroirs, etat->fenetres[i].identifiant);
        if (m && !(etat->fenetres[i].drapeaux & FENETRE_REDUITE) && IsWindowVisible(m->fenetre) && !IsIconic(m->fenetre))
            passer_devant_tout(m->fenetre);
    }
}

static uint64_t fenetre_active_de_l_etat(const EtatFenetres *etat)
{
    for (uint32_t i = 0; i < etat->nb_fenetres; i++)
        if (etat->fenetres[i].drapeaux & FENETRE_ACTIVE)
            return etat->fenetres[i].identifiant;
    return 0;
}

void remettre_devant_un_miroir_actif(Miroirs *miroirs, HWND miroir)
{
    const Miroir *m = miroir_de_fenetre(miroirs, miroir);
    const EtatFenetres *etat = &miroirs->dernier_etat;
    if (!m || fenetre_active_de_l_etat(etat) != m->identifiant)
        return;
    for (uint32_t i = 1; i < etat->nb_fenetres; i++)
        if (etat->fenetres[i].identifiant == m->identifiant)
            passer_devant_avec_ses_voisines(miroirs, etat, i);
}

int synchroniser_miroirs(Miroirs *miroirs, const EtatFenetres *etat_recu, const Correspondance *correspondance)
{
    static EtatFenetres ajuste;  // seul le fil des fenêtres appelle cette fonction
    ajuster_au_contenu(miroirs, etat_recu, &ajuste);
    const EtatFenetres *etat = &ajuste;
    if (!miroirs->a_resynchroniser && etats_fenetres_egaux(etat, &miroirs->dernier_etat) &&
        zones_egales(correspondance->source, miroirs->derniere_correspondance.source) &&
        zones_egales(correspondance->affichage, miroirs->derniere_correspondance.affichage))
        return 0;
    miroirs->a_resynchroniser = 0;
    uint64_t active_avant = fenetre_active_de_l_etat(&miroirs->dernier_etat);
    miroirs->dernier_etat = *etat;
    miroirs->derniere_correspondance = *correspondance;
    for (int i = 0; i < miroirs->nb_miroirs; i++)
        miroirs->miroirs[i].utilise = 0;

    // Tous les déplacements sont appliqués d'un coup. Chaque miroir garde sa place parmi les fenêtres de ce poste,
    // qui peuvent s'intercaler, tant qu'il est sous le miroir précédent dans l'ordre des fenêtres d'origine ;
    // sinon il est rangé juste sous lui. Si le précédent est rangé dans ce même lot, sa place actuelle ne compte plus
    // et le suivant est rangé lui aussi.
    HDWP lot = BeginDeferWindowPos((int)etat->nb_fenetres);
    HWND au_dessus = NULL, activee = NULL;
    int precedent_range = 0;
    for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
        const DescriptionFenetre *f = &etat->fenetres[i];
        // Une fenêtre réduite qui a un bouton dans la barre des tâches a un miroir réduit, qui garde ce bouton ;
        // les autres n'ont pas de miroir
        if (f->drapeaux & FENETRE_REDUITE) {
            Miroir *reduit = miroir_d_identifiant(miroirs, f->identifiant);
            if (!reduit && miroirs->preparation.avec_bouton &&
                miroirs->preparation.avec_bouton(f->identifiant, miroirs->preparation.contexte))
                reduit = creer_miroir(miroirs, f->identifiant);
            if (reduit) {
                reduit->utilise = 1;
                reduit->active = 0;
                reduit->a_reduire = suit_l_etat_recu(reduit, 1) && !IsIconic(reduit->fenetre);
            }
            continue;
        }
        // Le miroir suit le cadre réel de la fenêtre, et le dernier contenu reçu s'y pose dans son coin haut gauche,
        // sans attendre le suivant : la plupart des applications disposent leur contenu à partir de ce coin, si bien
        // que le contenu suit le bord gauche ou haut qu'on tire, comme il le fera une fois redessiné
        Zone contenu = { f->cadre.gauche, f->cadre.haut, f->cadre.gauche + largeur_zone(f->zone),
                         f->cadre.haut + hauteur_zone(f->zone) };
        Zone montree = intersection_zones(f->cadre, correspondance->source);
        if (zone_vide(montree))
            continue;
        Miroir *miroir = miroir_d_identifiant(miroirs, f->identifiant);
        int nouveau = !miroir;
        if (nouveau)
            miroir = creer_miroir(miroirs, f->identifiant);
        if (miroir && !suit_l_etat_recu(miroir, 0)) {
            miroir->utilise = 1;
            continue;
        }
        // Une fenêtre qui apparaît en tête de l'autre poste, ou qui y devient active (par sa barre des tâches, par
        // exemple), passe aussi devant celles de ce poste.
        int devenue_active = miroir && (f->drapeaux & FENETRE_ACTIVE) && !miroir->active;
        if (miroir)
            miroir->active = (f->drapeaux & FENETRE_ACTIVE) != 0;
        if (devenue_active)
            activee = miroir->fenetre;
        if (nouveau || devenue_active) {
            if (miroir && !au_dessus)
                passer_devant_tout(miroir->fenetre);
        }
        // Devenue active sans être la plus haute : celles qui restent devant elle la suivent. Activée depuis son miroir,
        // elle est déjà notée active ici.
        if (miroir && au_dessus && (f->drapeaux & FENETRE_ACTIVE) && f->identifiant != active_avant &&
            (devenue_active || GetForegroundWindow() == miroir->fenetre))
            passer_devant_avec_ses_voisines(miroirs, etat, i);
        if (!miroir)
            continue;
        // Fenêtre rétablie : son miroir aussi, sans être activé, puis il est placé comme les autres
        if (IsIconic(miroir->fenetre)) {
            ShowWindow(miroir->fenetre, SW_SHOWNOACTIVATE);
            miroir->a_poser = 1;
        }
        // Taille changée ou partie montrée décalée dans la fenêtre (fenêtre qui sort de la zone, par exemple) :
        // l'image est à reposer. Sinon le miroir se déplace simplement avec l'image qu'il a déjà.
        Zone affichee = zone_vers_affichage(correspondance, montree);
        miroir->a_poser |= montree.gauche - contenu.gauche != miroir->montree.gauche - miroir->contenu.gauche ||
                           montree.haut - contenu.haut != miroir->montree.haut - miroir->contenu.haut ||
                           affichee.droite - affichee.gauche != miroir->affichee.droite - miroir->affichee.gauche ||
                           affichee.bas - affichee.haut != miroir->affichee.bas - miroir->affichee.haut;
        miroir->utilise = 1;
        appliquer_forme(miroir, f->forme);
        regler_cadre(miroir, f->forme, f->drapeaux);
        regler_plein_ecran(miroir, f->drapeaux);
        miroir->contenu = contenu;
        miroir->cadre = f->cadre;
        // Les bords invisibles prolongent le miroir, pour que sa prise de redimensionnement ait la largeur de celle
        // de la vraie fenêtre (zones_miroirs.c)
        uintptr_t bords = 0;
        if (montree.gauche == f->cadre.gauche)
            bords |= f->bords[0];
        if (montree.haut == f->cadre.haut)
            bords |= (uintptr_t)f->bords[1] << 8;
        if (montree.droite == f->cadre.droite)
            bords |= (uintptr_t)f->bords[2] << 16;
        if (montree.bas == f->cadre.bas)
            bords |= (uintptr_t)f->bords[3] << 24;
        SetPropW(miroir->fenetre, PROPRIETE_BORDS_MIROIR, (HANDLE)bords);
        miroir->montree = montree;
        miroir->affichee = affichee;
        int ranger = au_dessus && (precedent_range || !est_devant(au_dessus, miroir->fenetre));
        // Une image à reposer est redessinée juste après ; sinon, le miroir se déplace avec l'image qu'il montre déjà
        if (lot)
            lot = DeferWindowPos(lot, miroir->fenetre, au_dessus, affichee.gauche, affichee.haut,
                                 affichee.droite - affichee.gauche, affichee.bas - affichee.haut,
                                 SWP_NOACTIVATE | SWP_SHOWWINDOW | (ranger ? 0 : SWP_NOZORDER) |
                                     (miroir->a_poser ? SWP_NOCOPYBITS : 0));
        au_dessus = miroir->fenetre;
        precedent_range = ranger;
    }
    for (int i = 0; i < miroirs->nb_miroirs; i++)
        if (miroirs->miroirs[i].utilise && miroirs->miroirs[i].a_poser)
            preparer_image(miroirs, &miroirs->miroirs[i]);
    if (lot)
        EndDeferWindowPos(lot);
    for (int i = 0; i < miroirs->nb_miroirs; i++)
        if (miroirs->miroirs[i].utilise && miroirs->miroirs[i].a_poser) {
            poser_miroir(miroirs, &miroirs->miroirs[i]);
            oublier_image_preparee(&miroirs->miroirs[i]);
        }

    const Miroir *actif = miroir_de_fenetre(miroirs, GetForegroundWindow());
    if (actif && (!actif->utilise || actif->a_reduire))
        remplacer_miroir_actif(miroir_quitte_par_un_geste_d_ici() ? reste_apres_un_geste_d_ici : peut_devenir_actif,
                               miroirs);
    for (int i = 0; i < miroirs->nb_miroirs; i++) {
        if (miroirs->miroirs[i].a_reduire)
            ShowWindow(miroirs->miroirs[i].fenetre, SW_SHOWMINNOACTIVE);
        miroirs->miroirs[i].a_reduire = 0;
    }

    int gardes = 0;
    for (int i = 0; i < miroirs->nb_miroirs; i++) {
        if (miroirs->miroirs[i].utilise)
            miroirs->miroirs[gardes++] = miroirs->miroirs[i];
        else
            DestroyWindow(miroirs->miroirs[i].fenetre);
    }
    miroirs->nb_miroirs = gardes;
    if (activee && miroirs->preparation.origine_activee)
        miroirs->preparation.origine_activee(activee);

    // Un contenu sans miroir devient orphelin ; il sera supprimé s'il le reste trop longtemps
    ULONGLONG maintenant = GetTickCount64();
    AcquireSRWLockExclusive(&miroirs->verrou);
    for (int i = 0; i < miroirs->nb_contenus; i++) {
        Contenu *c = &miroirs->contenus[i];
        if (miroir_d_identifiant(miroirs, c->identifiant))
            c->orphelin_depuis = 0;
        else if (!c->orphelin_depuis)
            c->orphelin_depuis = maintenant;
    }
    ReleaseSRWLockExclusive(&miroirs->verrou);
    return 1;
}

void rafraichir_miroirs(Miroirs *miroirs)
{
    for (int i = 0; i < miroirs->nb_miroirs; i++)
        poser_miroir(miroirs, &miroirs->miroirs[i]);
}

void rafraichir_miroir(Miroirs *miroirs, uint64_t identifiant)
{
    Miroir *miroir = miroir_d_identifiant(miroirs, identifiant);
    if (miroir)
        poser_miroir(miroirs, miroir);
}

int est_un_miroir(HWND fenetre)
{
    DWORD processus = 0;
    if (!fenetre || !GetWindowThreadProcessId(fenetre, &processus) || processus != GetCurrentProcessId())
        return 0;
    WCHAR classe[64];
    return GetClassNameW(fenetre, classe, ARRAYSIZE(classe)) && wcscmp(classe, CLASSE_MIROIR) == 0;
}

int point_sur_un_miroir(POINT point)
{
    return est_un_miroir(fenetre_sous_le_point(point));
}

uint64_t identifiant_du_miroir(Miroirs *miroirs, HWND miroir)
{
    const Miroir *m = miroir_de_fenetre(miroirs, miroir);
    return m ? m->identifiant : 0;
}

void noter_activation_demandee(Miroirs *miroirs, HWND miroir)
{
    Miroir *m = miroir_de_fenetre(miroirs, miroir);
    if (m)
        m->active = 1;
}

int lister_miroirs_montres(Miroirs *miroirs, HWND *fenetres, int max)
{
    int n = 0;
    for (int i = 0; i < miroirs->nb_miroirs && n < max; i++) {
        HWND f = miroirs->miroirs[i].fenetre;
        if (IsWindowVisible(f) && !IsIconic(f))
            fenetres[n++] = f;
    }
    return n;
}

HWND trouver_miroir(Miroirs *miroirs, uint64_t identifiant)
{
    Miroir *miroir = miroir_d_identifiant(miroirs, identifiant);
    return miroir ? miroir->fenetre : NULL;
}

void detruire_miroirs(Miroirs *miroirs)
{
    if (!miroirs)
        return;
    for (int i = 0; i < miroirs->nb_miroirs; i++)
        DestroyWindow(miroirs->miroirs[i].fenetre);
    for (int i = 0; i < miroirs->nb_contenus; i++)
        DeleteObject(miroirs->contenus[i].image);
    free(miroirs);
}
