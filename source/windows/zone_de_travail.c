// Zone de travail d'un écran virtuel (zone_de_travail.h)
#include "zone_de_travail.h"
#include "ecrans_windows.h"

#include <windows.h>
#include <shellapi.h>

#include <stdio.h>
#include <stdlib.h>

// Débord du cadre d'une fenêtre agrandie, à 100 % : 8 pixels d'habitude, un peu plus avec certains cadres
#define DEBORD_MAX_AGRANDIE 12

static RECT zone_de_travail(const DescriptionEcran *ecran, const DescriptionEcran *reserves)
{
    return (RECT){ ecran->x + reserves->reserve_gauche, ecran->y + reserves->reserve_haut,
                   ecran->x + (LONG)ecran->largeur - reserves->reserve_droite,
                   ecran->y + (LONG)ecran->hauteur - reserves->reserve_bas };
}

typedef struct {
    RECT ecran, avant, apres;
    LONG debord;
} Ajustement;

// Un bord de la fenêtre ne suit que s'il était posé sur celui de la zone : une fenêtre en plein écran garde sa place
static LONG suivre_bord(LONG bord, LONG avant, LONG apres, LONG debord)
{
    return labs(bord - avant) <= debord ? bord + apres - avant : bord;
}

static BOOL CALLBACK ajuster_agrandie(HWND fenetre, LPARAM parametre)
{
    const Ajustement *a = (const Ajustement *)parametre;
    RECT r;
    if (!IsZoomed(fenetre) || !IsWindowVisible(fenetre) || !(GetWindowLongW(fenetre, GWL_STYLE) & WS_THICKFRAME) ||
        !GetWindowRect(fenetre, &r))
        return TRUE;
    POINT milieu = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    if (!PtInRect(&a->ecran, milieu))
        return TRUE;
    RECT n = { suivre_bord(r.left, a->avant.left, a->apres.left, a->debord),
               suivre_bord(r.top, a->avant.top, a->apres.top, a->debord),
               suivre_bord(r.right, a->avant.right, a->apres.right, a->debord),
               suivre_bord(r.bottom, a->avant.bottom, a->apres.bottom, a->debord) };
    if (!EqualRect(&n, &r))
        SetWindowPos(fenetre, NULL, n.left, n.top, n.right - n.left, n.bottom - n.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    return TRUE;
}

static void ecrire_zone_de_travail(const DescriptionEcran *actuel, const DescriptionEcran *voulu)
{
    RECT zone = zone_de_travail(actuel, voulu);
    // Sans l'annoncer aux programmes : l'Explorateur la recalculerait aussitôt. Windows n'ajuste alors pas les fenêtres
    // déjà agrandies.
    if (!SystemParametersInfoW(SPI_SETWORKAREA, 0, &zone, 0)) {
        printf("Zone de travail d'un écran virtuel refusée par Windows (erreur %lu)\n", GetLastError());
        return;
    }
    Ajustement a = { .ecran = { actuel->x, actuel->y, actuel->x + (LONG)actuel->largeur, actuel->y + (LONG)actuel->hauteur },
                     .avant = zone_de_travail(actuel, actuel),
                     .apres = zone,
                     .debord = DEBORD_MAX_AGRANDIE * actuel->echelle / 100 };
    EnumWindows(ajuster_agrandie, (LPARAM)&a);
}

// --- Barre de Windows sur un écran secondaire

// Barre posée en entier sur cet écran, ou NULL
static HWND trouver_barre_de_windows(const RECT *e, RECT *r)
{
    HWND barre = NULL;
    while ((barre = FindWindowExW(NULL, barre, L"Shell_SecondaryTrayWnd", NULL)) != NULL)
        if (IsWindowVisible(barre) && GetWindowRect(barre, r) && r->left >= e->left - 2 && r->top >= e->top - 2 &&
            r->right <= e->right + 2 && r->bottom <= e->bottom + 2)
            return barre;
    return NULL;
}

static RECT rectangle_de(const DescriptionEcran *e)
{
    return (RECT){ e->x, e->y, e->x + (LONG)e->largeur, e->y + (LONG)e->hauteur };
}

// Une fenêtre qui a ces deux styles est traversée par les clics
#define STYLES_TRAVERSABLE (WS_EX_LAYERED | WS_EX_TRANSPARENT)
// Propriété d'une barre rendue traversable par le partage : les styles qu'il lui a ajoutés
#define PROPRIETE_TRAVERSABLE L"PartageFenetresTraversable"

// Compare chaque barre secondaire à ce qu'elle doit être, selon l'écran où elle est. Avec regler, la change ; renvoie le
// nombre de barres qui diffèrent.
static int comparer_barres_traversables(const RECT *ecrans, int nb, int regler)
{
    static LONG reglages;
    int ecarts = 0;
    HWND barre = NULL;
    while ((barre = FindWindowExW(NULL, barre, L"Shell_SecondaryTrayWnd", NULL)) != NULL) {
        MONITORINFO info = { .cbSize = sizeof info };
        // Masquée, elle peut déborder de son écran
        if (!GetMonitorInfoW(MonitorFromWindow(barre, MONITOR_DEFAULTTONEAREST), &info))
            continue;
        int voulue = 0;
        for (int i = 0; i < nb; i++)
            voulue |= EqualRect(&info.rcMonitor, &ecrans[i]);
        LONG_PTR style = GetWindowLongPtrW(barre, GWL_EXSTYLE);
        LONG_PTR ajoutes = (LONG_PTR)GetPropW(barre, PROPRIETE_TRAVERSABLE);
        LONG_PTR manquants = STYLES_TRAVERSABLE & ~style;
        if (voulue ? !manquants : !ajoutes)
            continue;
        ecarts++;
        if (!regler)
            continue;
        if (voulue) {
            // Notés avant, pour être rendus même si le partage est arrêté entre les deux
            SetPropW(barre, PROPRIETE_TRAVERSABLE, (HANDLE)(ajoutes | manquants));
            SetWindowLongPtrW(barre, GWL_EXSTYLE, style | STYLES_TRAVERSABLE);
            if (manquants & WS_EX_LAYERED)
                SetLayeredWindowAttributes(barre, 0, 255, LWA_ALPHA);
        } else {
            SetWindowLongPtrW(barre, GWL_EXSTYLE, style & ~ajoutes);
            RemovePropW(barre, PROPRIETE_TRAVERSABLE);
        }
        // Journal limité si l'Explorateur défait sans cesse ce réglage
        if (++reglages <= 20 || reglages % 100 == 0)
            printf("Barre des tâches de l'écran en (%ld,%ld) : %s (réglage n° %ld)\n", info.rcMonitor.left,
                   info.rcMonitor.top, voulue ? "les clics la traversent" : "clics rendus", reglages);
    }
    return ecarts;
}

void lire_barre_de_windows(const DescriptionEcran *ecran, DescriptionEcran *reserves)
{
    *reserves = *ecran;
    reserves->reserve_gauche = reserves->reserve_haut = reserves->reserve_droite = reserves->reserve_bas = 0;
    const RECT e = rectangle_de(ecran);
    RECT r;
    if (!trouver_barre_de_windows(&e, &r))
        return;
    if (r.right - r.left >= r.bottom - r.top) {
        if (r.top - e.top < e.bottom - r.bottom)
            reserves->reserve_haut = (uint16_t)max(r.bottom - e.top, 0);
        else
            reserves->reserve_bas = (uint16_t)max(e.bottom - r.top, 0);
    } else if (r.left - e.left < e.right - r.right) {
        reserves->reserve_gauche = (uint16_t)max(r.right - e.left, 0);
    } else {
        reserves->reserve_droite = (uint16_t)max(e.right - r.left, 0);
    }
}

// --- Fil des barres : barres invisibles, et zones de travail à écrire

#define CLASSE_BARRE L"PartageFenetresBarreInvisible"
#define MESSAGE_DE_L_EXPLORATEUR (WM_APP + 1)
#define NB_BORDS 4  // rangés comme ABE_LEFT, ABE_TOP, ABE_RIGHT et ABE_BOTTOM
#define DELAI_RETRAIT_BARRES_MS 2000

typedef struct {
    RECT ecran;
    LONG epaisseur;  // 0 : pas de barre
} BarreInvisible;

static SRWLOCK verrou_barres = SRWLOCK_INIT;
static BarreInvisible voulues[MAX_ECRANS_VIRTUELS][NB_BORDS];
static struct {
    int demandee;
    DescriptionEcran actuel, voulu;
} zones[MAX_ECRANS_VIRTUELS];
static RECT ecrans_traversables[MAX_ECRANS_VIRTUELS];
static int nb_ecrans_traversables;
static int fin_des_barres, a_redeclarer[MAX_ECRANS_VIRTUELS];
static HANDLE fil_barres, reveil_barres;

// Au fil des barres seulement
static struct {
    HWND fenetre;
    BarreInvisible posee;
} barres[MAX_ECRANS_VIRTUELS][NB_BORDS];
static UINT message_barre_creee;

static LRESULT CALLBACK procedure_barre(HWND fenetre, UINT message, WPARAM w, LPARAM l)
{
    // Explorateur relancé : il ne connaît plus aucune barre
    if (message_barre_creee && message == message_barre_creee) {
        for (int i = 0; i < MAX_ECRANS_VIRTUELS * NB_BORDS; i++)
            if (barres[i / NB_BORDS][i % NB_BORDS].fenetre == fenetre)
                barres[i / NB_BORDS][i % NB_BORDS].posee = (BarreInvisible){ 0 };
        SetEvent(reveil_barres);
    }
    return DefWindowProcW(fenetre, message, w, l);
}

static void retirer_barre(HWND *fenetre)
{
    APPBARDATA b = { .cbSize = sizeof b, .hWnd = *fenetre };
    SHAppBarMessage(ABM_REMOVE, &b);
    DestroyWindow(*fenetre);
    *fenetre = NULL;
}

static void limiter_a_l_epaisseur(RECT *r, const BarreInvisible *v, int bord)
{
    switch (bord) {
    case ABE_LEFT: r->right = v->ecran.left + v->epaisseur; break;
    case ABE_TOP: r->bottom = v->ecran.top + v->epaisseur; break;
    case ABE_RIGHT: r->left = v->ecran.right - v->epaisseur; break;
    default: r->top = v->ecran.bottom - v->epaisseur; break;
    }
}

// Renvoie 0 si l'Explorateur refuse : redemandé au prochain réveil
static int poser_barre(HWND *fenetre, const BarreInvisible *v, int bord)
{
    if (!*fenetre)
        *fenetre = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, CLASSE_BARRE, L"", WS_POPUP, v->ecran.left,
                                   v->ecran.top, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!*fenetre)
        return 0;
    APPBARDATA b = { .cbSize = sizeof b, .hWnd = *fenetre, .uCallbackMessage = MESSAGE_DE_L_EXPLORATEUR };
    // Refusé aussi si elle est déjà déclarée
    SHAppBarMessage(ABM_NEW, &b);
    b.uEdge = (UINT)bord;
    b.rc = v->ecran;
    limiter_a_l_epaisseur(&b.rc, v, bord);
    // L'Explorateur la pousse à côté de sa propre barre ; seul son bord intérieur compte pour la zone de travail
    SHAppBarMessage(ABM_QUERYPOS, &b);
    limiter_a_l_epaisseur(&b.rc, v, bord);
    return SHAppBarMessage(ABM_SETPOS, &b) != 0;
}

static void appliquer_barres(int fin)
{
    BarreInvisible v[MAX_ECRANS_VIRTUELS][NB_BORDS] = { 0 };
    int refaire[MAX_ECRANS_VIRTUELS] = { 0 };
    if (!fin) {
        AcquireSRWLockExclusive(&verrou_barres);
        memcpy(v, voulues, sizeof v);
        memcpy(refaire, a_redeclarer, sizeof refaire);
        memset(a_redeclarer, 0, sizeof a_redeclarer);
        ReleaseSRWLockExclusive(&verrou_barres);
    }
    for (int i = 0; i < MAX_ECRANS_VIRTUELS; i++) {
        for (int bord = 0; bord < NB_BORDS; bord++) {
            if (refaire[i] && barres[i][bord].fenetre) {
                retirer_barre(&barres[i][bord].fenetre);
                barres[i][bord].posee = (BarreInvisible){ 0 };
            }
            if (!v[i][bord].epaisseur) {
                if (barres[i][bord].fenetre)
                    retirer_barre(&barres[i][bord].fenetre);
                barres[i][bord].posee = v[i][bord];
            } else if (memcmp(&v[i][bord], &barres[i][bord].posee, sizeof v[i][bord]) != 0 &&
                       poser_barre(&barres[i][bord].fenetre, &v[i][bord], bord)) {
                barres[i][bord].posee = v[i][bord];
            }
        }
    }
}

static void ecrire_zones_demandees(void)
{
    for (int i = 0; i < MAX_ECRANS_VIRTUELS; i++) {
        AcquireSRWLockExclusive(&verrou_barres);
        int demandee = zones[i].demandee;
        DescriptionEcran actuel = zones[i].actuel, voulu = zones[i].voulu;
        zones[i].demandee = 0;
        ReleaseSRWLockExclusive(&verrou_barres);
        if (!demandee)
            continue;
        const RECT e = rectangle_de(&actuel);
        RECT r;
        APPBARDATA b = { .cbSize = sizeof b, .hWnd = trouver_barre_de_windows(&e, &r) };
        if (b.hWnd)
            SHAppBarMessage(ABM_REMOVE, &b);
        ecrire_zone_de_travail(&actuel, &voulu);
    }
}

static void regler_barres_traversables(void)
{
    RECT ecrans[MAX_ECRANS_VIRTUELS];
    AcquireSRWLockShared(&verrou_barres);
    int nb = nb_ecrans_traversables;
    memcpy(ecrans, ecrans_traversables, sizeof ecrans);
    ReleaseSRWLockShared(&verrou_barres);
    comparer_barres_traversables(ecrans, nb, 1);
}

static DWORD WINAPI tenir_barres(LPVOID inutile)
{
    (void)inutile;
    WNDCLASSW classe = { .lpfnWndProc = procedure_barre, .hInstance = GetModuleHandleW(NULL), .lpszClassName = CLASSE_BARRE };
    RegisterClassW(&classe);
    message_barre_creee = RegisterWindowMessageW(L"TaskbarCreated");
    for (int fin = 0; !fin;) {
        MsgWaitForMultipleObjects(1, &reveil_barres, FALSE, INFINITE, QS_ALLINPUT);
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        AcquireSRWLockShared(&verrou_barres);
        fin = fin_des_barres;
        ReleaseSRWLockShared(&verrou_barres);
        regler_barres_traversables();
        appliquer_barres(fin);
        ecrire_zones_demandees();
    }
    return 0;
}

static int demarrer_barres(void)
{
    if (fil_barres)
        return 1;
    if (!reveil_barres)
        reveil_barres = CreateEventW(NULL, FALSE, FALSE, NULL);
    fin_des_barres = 0;
    fil_barres = reveil_barres ? CreateThread(NULL, 0, tenir_barres, NULL, 0, NULL) : NULL;
    return fil_barres != NULL;
}

void demander_barres_invisibles(int rang, const DescriptionEcran *ecran, const DescriptionEcran *voulu)
{
    BarreInvisible v[NB_BORDS] = { 0 };
    if (rang < 0 || rang >= MAX_ECRANS_VIRTUELS)
        return;
    if (voulu) {
        const LONG epaisseurs[NB_BORDS] = { voulu->reserve_gauche, voulu->reserve_haut, voulu->reserve_droite,
                                            voulu->reserve_bas };
        for (int bord = 0; bord < NB_BORDS; bord++)
            if (epaisseurs[bord])
                v[bord] = (BarreInvisible){ rectangle_de(ecran), epaisseurs[bord] };
    }
    if (memcmp(v, voulues[rang], sizeof v) == 0 || !demarrer_barres())
        return;
    AcquireSRWLockExclusive(&verrou_barres);
    memcpy(voulues[rang], v, sizeof v);
    ReleaseSRWLockExclusive(&verrou_barres);
    SetEvent(reveil_barres);
    printf("Barres invisibles de l'écran virtuel %d : réserves [%ld,%ld,%ld,%ld]\n", rang + 1, v[0].epaisseur,
           v[1].epaisseur, v[2].epaisseur, v[3].epaisseur);
}

void demander_barres_traversables(const DescriptionEcran *ecrans, int nb)
{
    RECT r[MAX_ECRANS_VIRTUELS] = { 0 };
    nb = min(nb, MAX_ECRANS_VIRTUELS);
    for (int i = 0; i < nb; i++)
        r[i] = rectangle_de(&ecrans[i]);
    int ecarts = comparer_barres_traversables(r, nb, 0);
    if (ecarts ? !demarrer_barres() : !fil_barres)
        return;
    AcquireSRWLockExclusive(&verrou_barres);
    memcpy(ecrans_traversables, r, sizeof r);
    nb_ecrans_traversables = nb;
    ReleaseSRWLockExclusive(&verrou_barres);
    if (ecarts)
        SetEvent(reveil_barres);
}

void redeclarer_barres_invisibles(int rang)
{
    if (rang < 0 || rang >= MAX_ECRANS_VIRTUELS || !fil_barres)
        return;
    AcquireSRWLockExclusive(&verrou_barres);
    a_redeclarer[rang] = 1;
    ReleaseSRWLockExclusive(&verrou_barres);
    SetEvent(reveil_barres);
}

void demander_zone_de_travail(int rang, const DescriptionEcran *actuel, const DescriptionEcran *voulu)
{
    if (rang < 0 || rang >= MAX_ECRANS_VIRTUELS || !demarrer_barres())
        return;
    AcquireSRWLockExclusive(&verrou_barres);
    zones[rang].demandee = 1;
    zones[rang].actuel = *actuel;
    zones[rang].voulu = *voulu;
    ReleaseSRWLockExclusive(&verrou_barres);
    SetEvent(reveil_barres);
}

void retirer_barres_invisibles(void)
{
    if (!fil_barres)
        return;
    AcquireSRWLockExclusive(&verrou_barres);
    memset(voulues, 0, sizeof voulues);
    memset(zones, 0, sizeof zones);
    nb_ecrans_traversables = 0;
    ReleaseSRWLockExclusive(&verrou_barres);
    SetEvent(reveil_barres);
}

void fermer_barres_invisibles(void)
{
    if (!fil_barres)
        return;
    AcquireSRWLockExclusive(&verrou_barres);
    memset(voulues, 0, sizeof voulues);
    memset(zones, 0, sizeof zones);
    nb_ecrans_traversables = 0;
    fin_des_barres = 1;
    ReleaseSRWLockExclusive(&verrou_barres);
    SetEvent(reveil_barres);
    if (WaitForSingleObject(fil_barres, DELAI_RETRAIT_BARRES_MS) != WAIT_OBJECT_0) {
        // Toujours là : gardé, pour ne pas en lancer un second sur les mêmes fenêtres
        printf("Barres invisibles : l'Explorateur ne répond pas, retrait pas attendu\n");
        return;
    }
    CloseHandle(fil_barres);
    fil_barres = NULL;
}
