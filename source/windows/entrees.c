#include "entrees_windows.h"

#include "codes_touches.h"
#include "fenetres_windows.h"
#include "frappe_windows.h"
#include "rejoueur.h"

#include <dwmapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define NB_USAGES 256
// Marque des événements rejoués, reconnue par l'interception : ce qu'un poste rejoue pour l'autre ne lui est
// jamais renvoyé, même si les deux rôles tournent sur le même poste
#define MARQUE_REJEU ((ULONG_PTR)0x50415254u)
// Marque de Windows sur la souris qu'il simule d'après un toucher ou un stylet, l'octet de poids faible à part
#define MARQUE_TOUCHER ((ULONG_PTR)0xFF515700u)
#define MASQUE_MARQUE_TOUCHER ((ULONG_PTR)0xFFFFFF00u)

// Codes USB des touches de modification et de celles qui forment les raccourcis du système
#define USAGE_TAB 0x2B
#define USAGE_ECHAP 0x29
#define USAGE_CTRL_GAUCHE 0xE0
#define USAGE_MAJ_GAUCHE 0xE1
#define USAGE_ALT 0xE2
#define USAGE_WINDOWS_GAUCHE 0xE3
#define USAGE_CTRL_DROIT 0xE4
#define USAGE_MAJ_DROITE 0xE5
#define USAGE_ALT_GR 0xE6
#define USAGE_WINDOWS_DROITE 0xE7

#define USAGE_FLECHE_DROITE 0x4F
#define USAGE_FLECHE_HAUT 0x52
#define USAGE_FIN 0x4D
#define USAGE_L 0x0F
// Avec Alt Gr, Windows ajoute une fausse touche Ctrl, de code de balayage 0x21D, sans la marque du rejeu
#define BALAYAGE_FAUX_CTRL 0x21D
#define DELAI_FAUX_CTRL_MS 500

// Instant du dernier Alt Gr rejoué : le faux Ctrl que Windows y ajoute fait partie du rejeu
static volatile LONG64 instant_alt_gr_rejoue = 0;

// Fil de l'interception, celui qui reçoit les crochets
static DWORD identifiant_fil = 0;

// Le fil de l'interception injecte directement : il rejoue les touches de l'utilisateur de ce poste, qui tape sur
// le bureau où il est. Et le rejoueur, dans SendInput, attendrait ce fil, qui attendrait sa réponse.
static void injecter(const INPUT *entrees, UINT nombre)
{
    if (GetCurrentThreadId() == identifiant_fil)
        SendInput(nombre, (INPUT *)entrees, sizeof(INPUT));
    else
        injecter_entrees(entrees, nombre);
}

// --- Rejeu

// Les rejeux viennent du fil réseau, la reprise de la main par l'utilisateur vient du fil de l'interception :
// tout l'état du rejeu est sous ce verrou
static SRWLOCK verrou_rejeu = SRWLOCK_INIT;
static uint32_t boutons_rejoues = 0;           // un bit par BoutonSouris
static uint8_t touches_rejouees[NB_USAGES];

static int (*invisible_ici)(POINT point) = NULL;
// Fenêtres sous le dernier appui gauche resté ici (écrite par le fil de l'interception) et sous le dernier appui
// gauche de l'autre poste rejoué ici (rejouer_souris) : la source du glisser qu'ils ont peut-être commencé, à qui
// Échap est posté (poster_echap_a_la_source)
static HWND volatile fenetre_appui_local = NULL, fenetre_appui_rejoue = NULL;
// L'autre poste a agi ici depuis la dernière reprise de la main. Lu aussi sans verrou par le fil de l'interception :
// il ne prend le verrou que s'il y a une reprise à faire.
static volatile LONG autre_a_agi = 0;
// Contexte de l'utilisateur de ce poste, noté au premier geste de l'autre poste :
//   - CONTEXTE_PLACE : la place de son curseur, ou le milieu de l'écran principal si elle était illisible ; rendue
//     quand l'autre poste cesse de se servir du curseur, et à la reprise de la main ;
//   - CONTEXTE_MILIEU_AU_DEPART : son curseur était sur un écran virtuel, au service de l'autre poste ; il revient au
//     milieu de l'écran principal quand l'autre poste cesse de s'en servir, mais pas à la reprise de la main, qui
//     peut venir d'une souris d'ici toujours sur l'autre poste.
enum { CONTEXTE_AUCUN, CONTEXTE_PLACE, CONTEXTE_MILIEU_AU_DEPART };
static int contexte_note = CONTEXTE_AUCUN;
static void tracer_clavier(const char *format, ...);
static POINT curseur_de_l_utilisateur;
// Ce que l'autre poste tient enfoncé ici, d'après ses seuls gestes : ni les gestes de l'utilisateur de ce poste que
// l'autre lui renvoie, ni les raccourcis de cet utilisateur rejoués par l'interception
static uint32_t boutons_de_l_autre = 0;
static uint8_t touches_de_l_autre[NB_USAGES];
// Gestes de l'autre poste interrompus par la reprise de la main : les siens sont ignorés jusqu'à leur relâchement
static uint32_t boutons_interrompus = 0;
static uint8_t touches_interrompues[NB_USAGES];
static int nb_touches_interrompues = 0;
static volatile LONG gestes_interrompus = 0, gestes_ignores = 0;

void compter_reprises(long *interrompus, long *ignores)
{
    *interrompus = InterlockedCompareExchange(&gestes_interrompus, 0, 0);
    *ignores = InterlockedCompareExchange(&gestes_ignores, 0, 0);
}

static DWORD drapeau_bouton(uint8_t bouton, int appui, DWORD *donnee)
{
    *donnee = 0;
    switch (bouton) {
    case BOUTON_GAUCHE: return appui ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    case BOUTON_DROIT: return appui ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
    case BOUTON_MILIEU: return appui ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
    case BOUTON_PRECEDENT: *donnee = XBUTTON1; return appui ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
    case BOUTON_SUIVANT: *donnee = XBUTTON2; return appui ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
    }
    return 0;
}

// Cible du dernier geste rejoué. Si le curseur n'y est plus au rejeu suivant, quelque chose d'autre l'a déplacé
// entre-temps : noté au journal, pour comprendre une souris de l'autre poste « collée » au bord (au plus une ligne
// toutes les 200 ms). Une reprise de la main par l'utilisateur d'ici remet ce suivi à zéro.
#define ECART_CURSEUR_SIGNALE 4
#define INTERVALLE_SIGNALEMENTS_MS 200
static POINT derniere_cible;
static int derniere_cible_connue = 0, signalements_tus = 0;
static ULONGLONG dernier_signalement = 0;

// Écart relevé juste avant un rejeu. Il n'est écrit qu'après : une écriture dans un journal redirigé peut prendre
// des centaines de millisecondes, et un appui retardé d'autant arriverait après le relâchement chez l'autre poste.
typedef struct {
    int a_signaler, tus;
    SYSTEMTIME instant;
    POINT laisse, trouve;
} EcartCurseur;

static EcartCurseur relever_ecart_curseur(void)
{
    EcartCurseur ecart = { 0 };
    if (!derniere_cible_connue || !GetCursorPos(&ecart.trouve) ||
        (labs(ecart.trouve.x - derniere_cible.x) <= ECART_CURSEUR_SIGNALE &&
         labs(ecart.trouve.y - derniere_cible.y) <= ECART_CURSEUR_SIGNALE))
        return ecart;
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant - dernier_signalement < INTERVALLE_SIGNALEMENTS_MS) {
        signalements_tus++;
        return ecart;
    }
    ecart.a_signaler = 1;
    ecart.tus = signalements_tus;
    ecart.laisse = derniere_cible;
    GetLocalTime(&ecart.instant);
    signalements_tus = 0;
    dernier_signalement = maintenant;
    return ecart;
}

static void signaler_ecart_curseur(const EcartCurseur *ecart, int32_t x, int32_t y)
{
    if (!ecart->a_signaler)
        return;
    const SYSTEMTIME *t = &ecart->instant;
    printf("[%02u:%02u:%02u.%03u] Curseur déplacé entre deux gestes de l'autre poste : laissé en (%ld,%ld), trouvé en "
           "(%ld,%ld) ; prochain geste vers (%d,%d)%s\n",
           t->wHour, t->wMinute, t->wSecond, t->wMilliseconds, ecart->laisse.x, ecart->laisse.y, ecart->trouve.x,
           ecart->trouve.y, x, y, ecart->tus ? " (autres écarts tus depuis la ligne précédente)" : "");
}

static void injecter_souris(const EvenementSouris *evenement, int32_t x, int32_t y, ULONG_PTR marque)
{
    EcartCurseur ecart = { 0 };
    if (marque == MARQUE_REJEU) {
        ecart = relever_ecart_curseur();
        derniere_cible = (POINT){ x, y };
        derniere_cible_connue = 1;
    }
    int gauche = GetSystemMetrics(SM_XVIRTUALSCREEN), haut = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int largeur = GetSystemMetrics(SM_CXVIRTUALSCREEN), hauteur = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT entree = { .type = INPUT_MOUSE };
    // Position absolue, normalisée de 0 à 65535 sur l'ensemble du bureau : l'accélération de la souris ne s'applique
    // pas, et l'action a lieu exactement à cet endroit
    entree.mi.dx = (LONG)(((double)(x - gauche) + 0.5) * 65536.0 / largeur);
    entree.mi.dy = (LONG)(((double)(y - haut) + 0.5) * 65536.0 / hauteur);
    entree.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    DWORD donnee = 0;
    switch (evenement->action) {
    case SOURIS_APPUI:
    case SOURIS_RELACHEMENT: {
        int appui = evenement->action == SOURIS_APPUI;
        entree.mi.dwFlags |= drapeau_bouton(evenement->bouton, appui, &donnee);
        if (marque && appui)
            boutons_rejoues |= 1u << evenement->bouton;
        else if (marque)
            boutons_rejoues &= ~(1u << evenement->bouton);
        break;
    }
    case SOURIS_MOLETTE:
        entree.mi.dwFlags |= MOUSEEVENTF_WHEEL;
        donnee = (DWORD)(int32_t)evenement->molette;
        break;
    case SOURIS_MOLETTE_HORIZONTALE:
        entree.mi.dwFlags |= MOUSEEVENTF_HWHEEL;
        donnee = (DWORD)(int32_t)evenement->molette;
        break;
    }
    entree.mi.mouseData = donnee;
    entree.mi.dwExtraInfo = marque;
    injecter(&entree, 1);
    signaler_ecart_curseur(&ecart, x, y);
}

// --- Déplacements retenus pendant le déplacement ou le redimensionnement d'une fenêtre. Windows fusionne les
// déplacements de la souris physique : à chaque redessin, la fenêtre reçoit la position la plus récente. Les
// déplacements simulés sont traités un par un : une fenêtre lente à se redessiner, comme le bloc-notes, accumule
// alors un retard de plusieurs centaines de millisecondes (constaté, sonde_suivi_redimensionnement). Pendant ces
// gestes, un déplacement n'est donc simulé qu'une fois le précédent absorbé, la fenêtre ayant bougé ; entre-temps,
// seul le plus récent est gardé. Une fenêtre ne bouge pas toujours : déplacement trop petit, ou arrivé pendant
// qu'elle traitait le précédent (constaté avec la fenêtre de test). D'où un délai au bout duquel le déplacement part
// quand même : deux fois la durée d'absorption récente de la fenêtre, de DELAI_MIN_RETENUE_MS à DELAI_MAX_RETENUE_MS.
#define DELAI_MIN_RETENUE_MS 16.0
#define DELAI_MAX_RETENUE_MS 100.0
// Une fenêtre plus rapide n'accumule pas de retard : ses déplacements sont simulés aussitôt, comme ceux de la souris
// physique (la fenêtre de test absorbe en 1 à 2 ms, le bloc-notes en 25 à 45)
#define ABSORPTION_LENTE_MS 15.0
// Windows ne rend la main à celui qui simule un déplacement qu'après la réponse de tous les programmes qui interceptent
// la souris : 7 à 17 ms sur un portable ralenti par sa batterie (constaté sur A). L'autre poste en envoie un toutes les
// 8 ms : simulés un par un par le fil de réception, ils s'accumuleraient tant que dure le geste, jusqu'à plus d'une
// seconde de retard. Au-delà de cette durée, un autre fil les simule donc, et ne garde que le plus récent.
#define INJECTION_LENTE_MS 4.0

// Sous verrou_rejeu
static struct {
    int en_attente;
    EvenementSouris evenement;
    int32_t x, y;
    HWND fenetre;           // fenêtre déplacée ou redimensionnée au dernier déplacement simulé
    RECT place;             // sa place juste avant
    double instant_ms;      // instant de ce déplacement
    double absorption_ms;   // durée d'absorption récente de cette fenêtre, en moyenne glissante
    double injection_ms;    // durée récente de la simulation d'un déplacement, en moyenne glissante
} retenue;
static INIT_ONCE fil_retenue_cree = INIT_ONCE_STATIC_INIT;
static HANDLE reveil_retenue = NULL;
// Sous verrou_rejeu : déplacements simulés aussitôt, retenus, puis simulés une fois la fenêtre bougée ou au bout du
// délai ; les autres retenus ont été remplacés par un plus récent ou abandonnés
static long deplacements_aussitot = 0, deplacements_retenus = 0, retenus_absorbes = 0, retenus_au_delai = 0;
static double injection_max_ms = 0;

static double instant_precis_ms(void)
{
    static LARGE_INTEGER frequence;
    if (!frequence.QuadPart)
        QueryPerformanceFrequency(&frequence);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)frequence.QuadPart;
}

void compter_deplacements_retenus(long *aussitot, long *retenus, long *absorbes, long *au_delai)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    *aussitot = deplacements_aussitot, *retenus = deplacements_retenus;
    *absorbes = retenus_absorbes, *au_delai = retenus_au_delai;
    ReleaseSRWLockExclusive(&verrou_rejeu);
}

void lire_durees_injection(double *recente_ms, double *max_ms)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    *recente_ms = retenue.injection_ms, *max_ms = injection_max_ms;
    ReleaseSRWLockExclusive(&verrou_rejeu);
}

static HWND fenetre_en_deplacement(void)
{
    GUITHREADINFO infos = { .cbSize = sizeof infos };
    return GetGUIThreadInfo(0, &infos) && (infos.flags & GUI_INMOVESIZE) ? infos.hwndMoveSize : NULL;
}

typedef enum {
    RETENUE_SANS_GESTE,      // pas de déplacement ou de redimensionnement en cours, ou un nouveau
    RETENUE_ABSORBE,         // la fenêtre a bougé depuis le déplacement précédent
    RETENUE_FENETRE_RAPIDE,  // elle n'a pas encore bougé, mais elle absorbe vite
    RETENUE_DELAI,           // elle n'a pas bougé, mais le délai est passé
    RETENUE_A_ATTENDRE,
} EtatRetenue;

// Sous verrou_rejeu
static EtatRetenue etat_retenue(void)
{
    HWND fenetre = fenetre_en_deplacement();
    RECT r;
    if (!fenetre || fenetre != retenue.fenetre || !GetWindowRect(fenetre, &r))
        return RETENUE_SANS_GESTE;
    double ecoule = instant_precis_ms() - retenue.instant_ms;
    if (!EqualRect(&r, &retenue.place)) {
        retenue.absorption_ms = retenue.absorption_ms * 0.75 + ecoule * 0.25;
        return RETENUE_ABSORBE;
    }
    if (retenue.absorption_ms < ABSORPTION_LENTE_MS)
        return RETENUE_FENETRE_RAPIDE;
    double delai = 2 * retenue.absorption_ms;
    delai = delai < DELAI_MIN_RETENUE_MS ? DELAI_MIN_RETENUE_MS : delai > DELAI_MAX_RETENUE_MS ? DELAI_MAX_RETENUE_MS
                                                                                               : delai;
    return ecoule >= delai ? RETENUE_DELAI : RETENUE_A_ATTENDRE;
}

// Sous verrou_rejeu. La place de la fenêtre est relevée juste avant : une fenêtre rapide aura traité le déplacement
// avant un relevé fait après, et sa place n'aurait plus l'air de changer.
static void simuler_deplacement_rejoue(const EvenementSouris *evenement, int32_t x, int32_t y)
{
    HWND fenetre = fenetre_en_deplacement();
    // Une autre fenêtre : sa durée d'absorption est encore inconnue
    if (fenetre != retenue.fenetre)
        retenue.absorption_ms = DELAI_MAX_RETENUE_MS / 2;
    retenue.fenetre = fenetre;
    if (!fenetre || !GetWindowRect(fenetre, &retenue.place))
        SetRectEmpty(&retenue.place);
    double debut = instant_precis_ms();
    injecter_souris(evenement, x, y, MARQUE_REJEU);
    retenue.en_attente = 0;
    retenue.instant_ms = instant_precis_ms();
    double duree = retenue.instant_ms - debut;
    retenue.injection_ms = retenue.injection_ms * 0.75 + duree * 0.25;
    if (duree > injection_max_ms)
        injection_max_ms = duree;
}

// Sous verrou_rejeu. Un déplacement vers la place où est déjà le curseur ne donnerait rien à absorber à la fenêtre.
static int curseur_deja_la(int32_t x, int32_t y)
{
    POINT curseur;
    return GetCursorPos(&curseur) && curseur.x == x && curseur.y == y;
}

// Simule le déplacement retenu dès que la fenêtre a absorbé le précédent. L'attente d'une milliseconde laisse aussi le
// fil de réception prendre le verrou, et remplacer ce déplacement par ceux arrivés pendant la simulation précédente.
// Vit jusqu'à la fin du processus.
static DWORD WINAPI relancer_deplacements_retenus(LPVOID parametre)
{
    (void)parametre;
    // Une milliseconde sans changer la résolution des minuteries de tout le système
    HANDLE minuterie = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    for (;;) {
        WaitForSingleObject(reveil_retenue, INFINITE);
        for (int reste = 1; reste;) {
            LARGE_INTEGER une_ms = { .QuadPart = -10000 };
            if (minuterie && SetWaitableTimer(minuterie, &une_ms, 0, NULL, NULL, FALSE))
                WaitForSingleObject(minuterie, INFINITE);
            else
                Sleep(1);
            AcquireSRWLockExclusive(&verrou_rejeu);
            reste = retenue.en_attente;
            EtatRetenue etat = reste ? etat_retenue() : RETENUE_A_ATTENDRE;
            if (etat != RETENUE_A_ATTENDRE) {
                if (curseur_deja_la(retenue.x, retenue.y)) {
                    retenue.en_attente = 0;
                } else {
                    if (etat == RETENUE_DELAI)
                        retenus_au_delai++;
                    else
                        retenus_absorbes++;
                    simuler_deplacement_rejoue(&retenue.evenement, retenue.x, retenue.y);
                }
                reste = 0;
            }
            ReleaseSRWLockExclusive(&verrou_rejeu);
        }
    }
}

static BOOL CALLBACK creer_fil_retenue(PINIT_ONCE une_fois, PVOID parametre, PVOID *contexte)
{
    (void)une_fois, (void)parametre, (void)contexte;
    reveil_retenue = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE fil = reveil_retenue ? CreateThread(NULL, 0, relancer_deplacements_retenus, NULL, 0, NULL) : NULL;
    if (fil)
        CloseHandle(fil);
    return TRUE;
}

// Sous verrou_rejeu : simule le geste de l'autre poste, ou retient son déplacement
static void rejouer_geste(const EvenementSouris *evenement, int32_t x, int32_t y)
{
    if (evenement->action != SOURIS_DEPLACEMENT) {
        // Il porte sa propre position : le déplacement retenu n'a plus lieu d'être
        retenue.en_attente = 0;
        injecter_souris(evenement, x, y, MARQUE_REJEU);
        return;
    }
    // Le plus récent l'emporte : s'il ramène là où est le curseur, il n'y a plus rien à simuler
    if (curseur_deja_la(x, y)) {
        retenue.en_attente = 0;
        return;
    }
    if (retenue.injection_ms < INJECTION_LENTE_MS && etat_retenue() != RETENUE_A_ATTENDRE) {
        deplacements_aussitot++;
        simuler_deplacement_rejoue(evenement, x, y);
        return;
    }
    InitOnceExecuteOnce(&fil_retenue_cree, creer_fil_retenue, NULL, NULL);
    if (!reveil_retenue) {
        deplacements_aussitot++;
        simuler_deplacement_rejoue(evenement, x, y);
        return;
    }
    deplacements_retenus++;
    retenue.evenement = *evenement;
    retenue.x = x, retenue.y = y;
    retenue.en_attente = 1;
    SetEvent(reveil_retenue);
}

// Renvoie 0 si le geste de l'autre poste continue un geste interrompu par la reprise de la main
static int accepter_souris(const EvenementSouris *evenement)
{
    if (!boutons_interrompus && !nb_touches_interrompues)
        return 1;
    InterlockedIncrement(&gestes_ignores);
    if (evenement->action == SOURIS_RELACHEMENT)
        boutons_interrompus &= ~(1u << (evenement->bouton & 31));
    return 0;
}

static int accepter_touche(const EvenementTouche *evenement)
{
    if (!boutons_interrompus && !nb_touches_interrompues)
        return 1;
    InterlockedIncrement(&gestes_ignores);
    if (!evenement->enfoncee && evenement->usage < NB_USAGES && touches_interrompues[evenement->usage]) {
        touches_interrompues[evenement->usage] = 0;
        nb_touches_interrompues--;
    }
    return 0;
}

// Milieu de l'écran principal, qui est toujours un écran réel
static POINT milieu_ecran_principal(void)
{
    MONITORINFO info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &info))
        return (POINT){ 0, 0 };
    return (POINT){ (info.rcMonitor.left + info.rcMonitor.right) / 2, (info.rcMonitor.top + info.rcMonitor.bottom) / 2 };
}

static void noter_contexte(void)
{
    if (!invisible_ici || autre_a_agi)
        return;
    if (!GetCursorPos(&curseur_de_l_utilisateur)) {
        // Illisible pendant une bascule de bureau (verrouillage, ouverture de session : erreur 5,
        // sonde_curseur_verrouillage) : sans place connue, le curseur reviendra au milieu de l'écran principal
        DWORD erreur = GetLastError();
        curseur_de_l_utilisateur = milieu_ecran_principal();
        contexte_note = CONTEXTE_PLACE;
        printf("Premier geste de l'autre poste : place du curseur illisible (erreur %lu), il reviendra au milieu de "
               "l'écran principal (%ld,%ld)\n",
               erreur, curseur_de_l_utilisateur.x, curseur_de_l_utilisateur.y);
    } else if (invisible_ici(curseur_de_l_utilisateur)) {
        // La souris d'ici sert l'autre poste : sa place n'a pas de sens ici. Laissé où l'autre poste l'a mené, le
        // curseur resterait collé au bord par où celui-ci repart.
        POINT virtuel = curseur_de_l_utilisateur;
        curseur_de_l_utilisateur = milieu_ecran_principal();
        contexte_note = CONTEXTE_MILIEU_AU_DEPART;
        printf("Premier geste de l'autre poste : curseur en (%ld,%ld), sur un écran virtuel : il reviendra au milieu "
               "de l'écran principal (%ld,%ld) au départ de l'autre poste\n",
               virtuel.x, virtuel.y, curseur_de_l_utilisateur.x, curseur_de_l_utilisateur.y);
    } else {
        contexte_note = CONTEXTE_PLACE;
        printf("Premier geste de l'autre poste : place du curseur notée en (%ld,%ld)\n", curseur_de_l_utilisateur.x,
               curseur_de_l_utilisateur.y);
    }
    InterlockedExchange(&autre_a_agi, 1);
}

// Appui sur une fenêtre d'ici. Windows ne fait passer devant, sur un clic dans le corps, que la fenêtre qu'il active ;
// or un miroir passé devant sans s'activer (activation refusée par Windows) laisse dessous la fenêtre au premier
// plan, qu'un clic n'en sortirait plus. Elle passe donc devant ici. Sans attente : appelable par le fil de
// l'interception.
static void passer_devant_si_active(POINT point)
{
    HWND sous = WindowFromPoint(point);
    HWND fenetre = sous ? GetAncestor(sous, GA_ROOT) : NULL;
    if (!fenetre || fenetre != GetForegroundWindow() || GetTopWindow(NULL) == fenetre)
        return;
    SetWindowPos(fenetre, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

// Le dernier clic de l'autre poste est sur le clavier visuel d'ici : les touches qu'il simule sont celles de l'autre
static volatile LONG clavier_visuel_mene_par_l_autre = 0;

// Le clavier visuel de Windows est montré par l'Explorateur, dans une fenêtre de la classe des applications. Il en garde
// d'autres en réserve, masquées, grandes comme un écran.
#define CLASSE_CLAVIER_VISUEL L"ApplicationFrameWindow"

static int est_le_clavier_visuel(HWND fenetre)
{
    WCHAR classe[64];
    DWORD processus = 0, explorateur = 0, masquee = 0;
    if (!GetClassNameW(fenetre, classe, (int)_countof(classe)) || wcscmp(classe, CLASSE_CLAVIER_VISUEL) ||
        (SUCCEEDED(DwmGetWindowAttribute(fenetre, DWMWA_CLOAKED, &masquee, sizeof masquee)) && masquee))
        return 0;
    GetWindowThreadProcessId(fenetre, &processus);
    GetWindowThreadProcessId(GetShellWindow(), &explorateur);
    return processus && processus == explorateur;
}

static int point_sur_le_clavier_visuel(POINT point)
{
    HWND sous = WindowFromPoint(point), fenetre = sous ? GetAncestor(sous, GA_ROOT) : NULL;
    if (fenetre && est_le_clavier_visuel(fenetre))
        return 1;
    // Une fenêtre du partage peut être posée un instant sous le curseur, devant lui : départ d'un glisser, par exemple
    WCHAR classe[64];
    if (!fenetre || !GetClassNameW(fenetre, classe, (int)_countof(classe)) || wcsncmp(classe, L"PartageFenetres", 15))
        return 0;
    for (HWND f = NULL; (f = FindWindowExW(NULL, f, CLASSE_CLAVIER_VISUEL, NULL)) != NULL;) {
        RECT r;
        if (IsWindowVisible(f) && est_le_clavier_visuel(f) && GetWindowRect(f, &r) && PtInRect(&r, point))
            return 1;
    }
    return 0;
}

// Décrites plus bas, avec la file des saisies
static int rejouer_saisies_en_attente(void);
static void demander_si_besoin(int demande);
static void oublier_saisies(void);

void rejouer_souris(const EvenementSouris *evenement, int32_t x, int32_t y)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    int demande = evenement->action == SOURIS_APPUI ? rejouer_saisies_en_attente() : 0;
    if (accepter_souris(evenement)) {
        noter_contexte();
        if (evenement->action == SOURIS_APPUI) {
            boutons_de_l_autre |= 1u << evenement->bouton;
            InterlockedExchange(&clavier_visuel_mene_par_l_autre, point_sur_le_clavier_visuel((POINT){ x, y }));
            passer_devant_si_active((POINT){ x, y });
        }
        if (evenement->action == SOURIS_APPUI && evenement->bouton == BOUTON_GAUCHE)
            fenetre_appui_rejoue = WindowFromPoint((POINT){ x, y });
        else if (evenement->action == SOURIS_RELACHEMENT)
            boutons_de_l_autre &= ~(1u << evenement->bouton);
        rejouer_geste(evenement, x, y);
    }
    ReleaseSRWLockExclusive(&verrou_rejeu);
    demander_si_besoin(demande);
}

// Code que Windows n'attribue à aucune touche : personne ne la tient enfoncée, aucune fenêtre n'y réagit
#define TOUCHE_NEUTRE 0xE8

void activer_fenetre(HWND fenetre)
{
    // Rétablie depuis un autre processus, une fenêtre réduite est activée par là même (constaté, sonde_activation)
    if (IsIconic(fenetre))
        ShowWindow(fenetre, SW_RESTORE);
    HWND devant = GetForegroundWindow();
    if (devant == fenetre)
        return;
    // Rattaché au fil de la fenêtre au premier plan, ce fil a le droit d'activer : 20 sur 20 dans la sonde. Pas si
    // elle ne répond plus : le rattachement pourrait bloquer.
    DWORD fil_devant = devant ? GetWindowThreadProcessId(devant, NULL) : 0, ce_fil = GetCurrentThreadId();
    if (devant && !IsHungAppWindow(devant) && fil_devant != ce_fil && AttachThreadInput(ce_fil, fil_devant, TRUE)) {
        SetForegroundWindow(fenetre);
        BringWindowToTop(fenetre);
        AttachThreadInput(ce_fil, fil_devant, FALSE);
    }
    if (GetForegroundWindow() == fenetre)
        return;
    // Sinon, le programme qui a produit la dernière frappe a ce droit (sonde_activation frappes). Alt ouvrirait le menu
    // de la fenêtre au premier plan ; Maj, relâchée, manquerait à l'utilisateur qui la tient.
    // Marquée comme un rejeu : l'interception de ce poste la laisse passer.
    INPUT neutre[2] = { { .type = INPUT_KEYBOARD }, { .type = INPUT_KEYBOARD } };
    neutre[0].ki.wVk = neutre[1].ki.wVk = TOUCHE_NEUTRE;
    neutre[1].ki.dwFlags = KEYEVENTF_KEYUP;
    neutre[0].ki.dwExtraInfo = neutre[1].ki.dwExtraInfo = MARQUE_REJEU;
    injecter(neutre, 2);
    SetForegroundWindow(fenetre);
}

void signaler_action_de_l_autre(void)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    noter_contexte();
    ReleaseSRWLockExclusive(&verrou_rejeu);
}

void rendre_le_curseur(void)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    if (autre_a_agi && contexte_note && !boutons_de_l_autre) {
        // Un déplacement encore retenu ramènerait le curseur là où l'autre poste l'a laissé
        retenue.en_attente = 0;
        EvenementSouris retour = { curseur_de_l_utilisateur.x, curseur_de_l_utilisateur.y, SOURIS_DEPLACEMENT,
                                   BOUTON_AUCUN, 0 };
        injecter_souris(&retour, retour.x, retour.y, MARQUE_REJEU);
    }
    ReleaseSRWLockExclusive(&verrou_rejeu);
}

// Souris d'ici prêtée à l'autre poste (preter_la_souris) ; lue sans verrou par le fil de l'interception
static volatile LONG souris_pretee = 0;
static volatile LONG gestes_ignores_pret = 0;
// Place du curseur au début du prêt, sous verrou_rejeu
static POINT place_avant_pret;

void preter_la_souris(int pretee, int rendre_sa_place)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    if (pretee && !souris_pretee) {
        GetCursorPos(&place_avant_pret);
        InterlockedExchange(&souris_pretee, 1);
    } else if (!pretee && souris_pretee) {
        InterlockedExchange(&souris_pretee, 0);
        retenue.en_attente = 0;
        POINT ici;
        if (rendre_sa_place && GetCursorPos(&ici) && (ici.x != place_avant_pret.x || ici.y != place_avant_pret.y)) {
            EvenementSouris retour = { place_avant_pret.x, place_avant_pret.y, SOURIS_DEPLACEMENT, BOUTON_AUCUN, 0 };
            injecter_souris(&retour, retour.x, retour.y, MARQUE_REJEU);
        }
    }
    ReleaseSRWLockExclusive(&verrou_rejeu);
}

long gestes_ignores_pendant_emprunt(void)
{
    return InterlockedCompareExchange(&gestes_ignores_pret, 0, 0);
}

int souris_pretee_a_l_autre(void)
{
    return InterlockedCompareExchange(&souris_pretee, 0, 0) != 0;
}

int curseur_mene_par_l_autre(void)
{
    return InterlockedCompareExchange(&autre_a_agi, 0, 0) != 0;
}

void rejouer_souris_renvoyee(const EvenementSouris *evenement, int32_t x, int32_t y)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    int demande = evenement->action == SOURIS_APPUI ? rejouer_saisies_en_attente() : 0;
    rejouer_geste(evenement, x, y);
    ReleaseSRWLockExclusive(&verrou_rejeu);
    demander_si_besoin(demande);
}

void simuler_souris(const EvenementSouris *evenement)
{
    injecter_souris(evenement, evenement->x, evenement->y, 0);
}

void simuler_deplacement_relatif(int32_t dx, int32_t dy)
{
    INPUT entree = { .type = INPUT_MOUSE };
    entree.mi.dx = dx;
    entree.mi.dy = dy;
    entree.mi.dwFlags = MOUSEEVENTF_MOVE;
    injecter(&entree, 1);
}

// suivre : la touche compte parmi celles que relacher_entrees_rejouees relâche
static void injecter_touche(const EvenementTouche *evenement, ULONG_PTR marque, int suivre)
{
    uint16_t balayage = balayage_d_usage_usb(evenement->usage);
    if (!balayage || evenement->usage >= NB_USAGES)
        return;
    INPUT entree = { .type = INPUT_KEYBOARD };
    entree.ki.wScan = (WORD)(balayage & 0xFF);
    entree.ki.dwFlags = KEYEVENTF_SCANCODE;
    // Le crochet voit le verrouillage numérique comme une touche étendue, mais simulé ainsi, il ne donne aucune touche
    // (sonde_verrouillage_numerique) : il se simule par sa forme ordinaire.
    // La table des codes n'a pas reçu cette forme ordinaire, comme pour Maj droite : la touche Pause arrive au crochet
    // sous ce même code (0x45 non étendu, constaté), et partirait alors comme verrouillage numérique.
    if ((balayage & BALAYAGE_ETENDU) && (balayage & 0xFF) != 0x45)
        entree.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (!evenement->enfoncee)
        entree.ki.dwFlags |= KEYEVENTF_KEYUP;
    entree.ki.dwExtraInfo = marque;
    if (suivre)
        touches_rejouees[evenement->usage] = evenement->enfoncee;
    if (marque == MARQUE_REJEU && evenement->usage == USAGE_ALT_GR)
        InterlockedExchange64(&instant_alt_gr_rejoue, (LONG64)GetTickCount64());
    injecter(&entree, 1);
}

static void (*demander_ctrl_alt_suppr)(void) = NULL;
static int fin_retenue = 0;  // Fin de Ctrl+Alt+Fin, ni rejouée ni à relâcher

void remplacer_ctrl_alt_fin(void (*demander)(void))
{
    demander_ctrl_alt_suppr = demander;
}

// Renvoie 1 si la touche est le Fin de Ctrl+Alt+Fin, appui ou relâchement : elle n'est pas rejouée
static int fin_de_ctrl_alt_fin(const EvenementTouche *evenement)
{
    if (!demander_ctrl_alt_suppr || evenement->usage != USAGE_FIN)
        return 0;
    if (!evenement->enfoncee) {
        int retenue_avant = fin_retenue;
        fin_retenue = 0;
        return retenue_avant;
    }
    int ctrl = touches_de_l_autre[USAGE_CTRL_GAUCHE] || touches_de_l_autre[USAGE_CTRL_DROIT];
    int alt = touches_de_l_autre[USAGE_ALT] || touches_de_l_autre[USAGE_ALT_GR];
    // Répétition automatique de Fin tenue : une seule demande
    int repetition = fin_retenue;
    fin_retenue = ctrl && alt;
    return fin_retenue ? 1 + repetition : 0;
}

// --- File des saisies : un texte sans touche part unité par unité, au rythme que suit la fenêtre qui le reçoit.
// Le Bloc-notes de Windows 11 lit chaque caractère simulé en retard : envoyés d'un bloc, certains sont perdus et
// d'autres répétés (sonde_texte_simule). Les touches reçues pendant ce temps attendent leur tour, la souris non.

#define PAUSE_APRES_UNITE_MS 20
#define MAX_SAISIES 1024

typedef struct {
    uint16_t code;  // unité UTF-16 d'un texte, ou code USB d'une touche
    uint8_t est_texte;
    uint8_t enfoncee;
    uint8_t renvoyee;  // geste de l'utilisateur de ce poste, renvoyé par l'autre
} Saisie;

// Sous verrou_rejeu, sauf l'événement
static Saisie saisies[MAX_SAISIES];
static int premiere_saisie = 0, nb_saisies = 0;
static int pause_en_cours = 0;  // la dernière unité vient de partir
static HANDLE reveil_saisies = NULL;
static INIT_ONCE fil_saisies_cree = INIT_ONCE_STATIC_INIT;

static void injecter_unite(uint16_t unite)
{
    INPUT entrees[2] = { { .type = INPUT_KEYBOARD,
                           .ki = { .wScan = unite, .dwFlags = KEYEVENTF_UNICODE, .dwExtraInfo = MARQUE_REJEU } } };
    entrees[1] = entrees[0];
    entrees[1].ki.dwFlags |= KEYEVENTF_KEYUP;
    injecter(entrees, 2);
}

// Sous verrou_rejeu. Renvoie 1 si Ctrl+Alt+Suppr est à demander, une fois le verrou rendu.
static int rejouer_saisie(const Saisie *saisie)
{
    EvenementTouche touche = { saisie->code, saisie->enfoncee };
    if (saisie->renvoyee) {
        if (saisie->est_texte)
            injecter_unite(saisie->code);
        else
            injecter_touche(&touche, MARQUE_REJEU, 1);
        return 0;
    }
    if (saisie->est_texte) {
        if (boutons_interrompus || nb_touches_interrompues) {
            InterlockedIncrement(&gestes_ignores);
        } else {
            noter_contexte();
            injecter_unite(saisie->code);
        }
        return 0;
    }
    if (!accepter_touche(&touche))
        return 0;
    noter_contexte();
    int fin = fin_de_ctrl_alt_fin(&touche);
    if (!fin) {
        if (touche.usage < NB_USAGES)
            touches_de_l_autre[touche.usage] = touche.enfoncee;
        injecter_touche(&touche, MARQUE_REJEU, 1);
    }
    return fin == 1 && touche.enfoncee;
}

// Sous verrou_rejeu
static int rejouer_premiere_saisie(void)
{
    Saisie saisie = saisies[premiere_saisie];
    premiere_saisie = (premiere_saisie + 1) % MAX_SAISIES;
    nb_saisies--;
    return rejouer_saisie(&saisie);
}

// Sous verrou_rejeu : la fin de la saisie n'a plus lieu d'être, l'utilisateur d'ici a repris la main ou la liaison
// est finie
static void oublier_saisies(void)
{
    nb_saisies = 0;
}

// Sous verrou_rejeu : tout ce qui attend part sans pause, avant un clic qui changerait de fenêtre active
static int rejouer_saisies_en_attente(void)
{
    int demande = 0;
    while (nb_saisies)
        demande |= rejouer_premiere_saisie();
    return demande;
}

// Hors du verrou : la demande passe par le service
static void demander_si_besoin(int demande)
{
    if (demande) {
        printf("Ctrl+Alt+Fin de l'autre poste : Ctrl+Alt+Suppr demandé\n");
        demander_ctrl_alt_suppr();
    }
}

// Vit jusqu'à la fin du processus
static DWORD WINAPI espacer_saisies(LPVOID parametre)
{
    (void)parametre;
    for (;;) {
        WaitForSingleObject(reveil_saisies, INFINITE);
        for (int reste = 1; reste;) {
            AcquireSRWLockExclusive(&verrou_rejeu);
            pause_en_cours = 0;
            int demande = 0;
            while (nb_saisies && !pause_en_cours) {
                pause_en_cours = saisies[premiere_saisie].est_texte;
                demande |= rejouer_premiere_saisie();
            }
            reste = pause_en_cours;
            ReleaseSRWLockExclusive(&verrou_rejeu);
            demander_si_besoin(demande);
            if (reste)
                Sleep(PAUSE_APRES_UNITE_MS);
        }
    }
}

static BOOL CALLBACK creer_fil_saisies(PINIT_ONCE une_fois, PVOID parametre, PVOID *contexte)
{
    (void)une_fois, (void)parametre, (void)contexte;
    HANDLE reveil = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE fil = reveil ? CreateThread(NULL, 0, espacer_saisies, NULL, 0, NULL) : NULL;
    if (fil) {
        reveil_saisies = reveil;
        CloseHandle(fil);
    }
    return TRUE;
}

// Sous verrou_rejeu. Sans texte en attente, une touche part aussitôt.
static int prendre_saisie(const Saisie *saisie)
{
    if (!reveil_saisies || (!saisie->est_texte && !nb_saisies && !pause_en_cours))
        return rejouer_saisie(saisie);
    int demande = nb_saisies == MAX_SAISIES ? rejouer_saisies_en_attente() : 0;
    saisies[(premiere_saisie + nb_saisies++) % MAX_SAISIES] = *saisie;
    SetEvent(reveil_saisies);
    return demande;
}

static void prendre_touche(const EvenementTouche *evenement, int renvoyee)
{
    Saisie saisie = { evenement->usage, 0, evenement->enfoncee, (uint8_t)renvoyee };
    AcquireSRWLockExclusive(&verrou_rejeu);
    int demande = prendre_saisie(&saisie);
    ReleaseSRWLockExclusive(&verrou_rejeu);
    demander_si_besoin(demande);
}

static void prendre_texte(const uint16_t *unites, int nombre, int renvoye)
{
    InitOnceExecuteOnce(&fil_saisies_cree, creer_fil_saisies, NULL, NULL);
    int demande = 0;
    AcquireSRWLockExclusive(&verrou_rejeu);
    for (int i = 0; i < nombre; i++) {
        Saisie saisie = { unites[i], 1, 1, (uint8_t)renvoye };
        demande |= prendre_saisie(&saisie);
    }
    ReleaseSRWLockExclusive(&verrou_rejeu);
    demander_si_besoin(demande);
}

void rejouer_touche(const EvenementTouche *evenement)
{
    prendre_touche(evenement, 0);
}

void rejouer_touche_renvoyee(const EvenementTouche *evenement)
{
    prendre_touche(evenement, 1);
}

void rejouer_texte(const uint16_t *unites, int nombre)
{
    prendre_texte(unites, nombre, 0);
}

void rejouer_texte_renvoye(const uint16_t *unites, int nombre)
{
    prendre_texte(unites, nombre, 1);
}

void simuler_touche(const EvenementTouche *evenement)
{
    injecter_touche(evenement, 0, 0);
}

// Touche de l'utilisateur de ce poste, rejouée ici par l'interception pour un raccourci de ce poste. Elle porte la
// marque des rejeux, pour que le crochet la laisse passer, mais n'est pas suivie : l'utilisateur la relâchera lui-même.
// Sans verrou : rien de partagé n'est touché, et le fil de l'interception ne doit pas attendre.
static void rejouer_touche_locale(const EvenementTouche *evenement)
{
    injecter_touche(evenement, MARQUE_REJEU, 0);
}

static void relacher_sans_verrou(void)
{
    oublier_saisies();
    retenue.en_attente = 0;
    for (uint16_t usage = 1; usage < NB_USAGES; usage++) {
        if (touches_rejouees[usage]) {
            EvenementTouche relachement = { usage, 0 };
            injecter_touche(&relachement, MARQUE_REJEU, 1);
        }
    }
    for (uint8_t bouton = BOUTON_GAUCHE; bouton <= BOUTON_SUIVANT; bouton++) {
        if (boutons_rejoues & (1u << bouton)) {
            // Relâché là où est le curseur, sans le déplacer
            INPUT entree = { .type = INPUT_MOUSE };
            entree.mi.dwFlags = drapeau_bouton(bouton, 0, &entree.mi.mouseData);
            entree.mi.dwExtraInfo = MARQUE_REJEU;
            injecter(&entree, 1);
        }
    }
    boutons_rejoues = 0;
}

void relacher_entrees_rejouees(void)
{
    AcquireSRWLockExclusive(&verrou_rejeu);
    relacher_sans_verrou();
    ReleaseSRWLockExclusive(&verrou_rejeu);
}

static int fenetre_invisible(HWND fenetre)
{
    RECT r;
    if (!fenetre || !GetWindowRect(fenetre, &r))
        return 0;
    POINT milieu = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    return invisible_ici(milieu);
}

static void clavier_suit_la_fenetre_active(HWND fenetre);

static void CALLBACK fenetre_activee(HWINEVENTHOOK crochet, DWORD evenement, HWND fenetre, LONG objet, LONG enfant,
                                     DWORD fil, DWORD instant)
{
    (void)crochet, (void)evenement, (void)enfant, (void)fil, (void)instant;
    if (objet != OBJID_WINDOW)
        return;
    clavier_suit_la_fenetre_active(fenetre);
}

// Décrits plus bas, avec l'état de l'interception
static RenvoiEntrees renvoi;
static LONG64 volatile instant_dernier_appui;

// Fenêtre qui peut devenir active sur un écran que l'utilisateur voit : ni le bureau ni une barre des tâches, ni
// une fenêtre qui ne prend jamais le clavier (infobulle, fenêtre d'outil, surcouche). Un miroir en est une : actif,
// le clavier d'ici va à la fenêtre de l'autre poste qu'il montre.
static int activable_et_visible(HWND fenetre)
{
    static const WCHAR *const CLASSES_DU_SYSTEME[] = { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman",
                                                       L"WorkerW" };
    if (!IsWindow(fenetre) || !IsWindowVisible(fenetre) || IsIconic(fenetre) || !IsWindowEnabled(fenetre) ||
        fenetre_invisible(fenetre))
        return 0;
    DWORD masquee = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fenetre, DWMWA_CLOAKED, &masquee, sizeof masquee)) && masquee)
        return 0;
    if (renvoi.est_un_miroir && renvoi.est_un_miroir(fenetre))
        return 1;
    LONG_PTR style_etendu = GetWindowLongPtrW(fenetre, GWL_EXSTYLE);
    if (style_etendu & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))
        return 0;
    if ((style_etendu & WS_EX_LAYERED) && (style_etendu & WS_EX_TRANSPARENT))
        return 0;
    WCHAR classe[64];
    if (GetClassNameW(fenetre, classe, (int)(sizeof classe / sizeof classe[0])))
        for (size_t i = 0; i < sizeof CLASSES_DU_SYSTEME / sizeof CLASSES_DU_SYSTEME[0]; i++)
            if (wcscmp(classe, CLASSES_DU_SYSTEME[i]) == 0)
                return 0;
    RECT r;
    return GetWindowRect(fenetre, &r) && r.right > r.left && r.bottom > r.top;
}

typedef struct {
    int (*miroir_admis)(HWND miroir, void *contexte);  // NULL : tous les miroirs le sont
    void *contexte;
    HWND trouvee;
} RechercheEnAvant;

static BOOL CALLBACK chercher_la_plus_en_avant(HWND fenetre, LPARAM parametre)
{
    RechercheEnAvant *recherche = (RechercheEnAvant *)parametre;
    if (!activable_et_visible(fenetre) ||
        (recherche->miroir_admis && renvoi.est_un_miroir && renvoi.est_un_miroir(fenetre) &&
         !recherche->miroir_admis(fenetre, recherche->contexte)))
        return TRUE;
    recherche->trouvee = fenetre;
    return FALSE;
}

// La fenêtre la plus en avant sur un écran que l'utilisateur voit devient active : déjà devant les autres, elle
// laisse leur ordre tel quel. Renvoie NULL s'il n'y en a pas.
static HWND activer_la_plus_en_avant(int (*miroir_admis)(HWND miroir, void *contexte), void *contexte)
{
    // EnumWindows parcourt les fenêtres de premier niveau de la plus haute à la plus basse
    RechercheEnAvant recherche = { miroir_admis, contexte, NULL };
    EnumWindows(chercher_la_plus_en_avant, (LPARAM)&recherche);
    if (recherche.trouvee)
        SetForegroundWindow(recherche.trouvee);
    return recherche.trouvee;
}

void remplacer_miroir_actif(int (*miroir_admis)(HWND miroir, void *contexte), void *contexte)
{
    // Le miroir suivant n'est pas activé par le clic qui a fermé celui-ci : l'autre poste doit en être prévenu
    if (miroir_quitte_par_un_geste_d_ici())
        InterlockedExchange64(&instant_dernier_appui, 0);
    // Sans fenêtre visible, le bureau : Windows choisirait peut-être une fenêtre d'un écran virtuel
    if (!activer_la_plus_en_avant(miroir_admis, contexte))
        SetForegroundWindow(GetShellWindow());
}

// L'utilisateur de ce poste reprend la main, depuis le fil de l'interception. Renvoie 1 si son curseur est revenu à
// sa place : le geste de souris qui a déclenché la reprise est alors consommé.
// Ce fil n'attend jamais le verrou : il retient toutes les entrées du poste, et un rejeu en cours, qui tient le
// verrou, attend peut-être lui-même ce fil dans SendInput. Si le verrou est pris, la reprise attend le geste suivant.
// L'entrée qui la déclenche est notée au journal : une entrée simulée par un programme d'ici passe aussi par là.
// message : message de souris (0 pour une frappe) ; simulee : drapeau « injecté ».
typedef struct {
    WPARAM message;
    POINT point;
    int simulee;
    ULONG_PTR marque;
} OrigineReprise;

static OrigineReprise origine_clavier(const KBDLLHOOKSTRUCT *info)
{
    return (OrigineReprise){ 0, { 0, 0 }, (info->flags & LLKHF_INJECTED) != 0, info->dwExtraInfo };
}

static int reprendre_la_main(const OrigineReprise *origine)
{
    if (!InterlockedCompareExchange(&autre_a_agi, 0, 0) || !TryAcquireSRWLockExclusive(&verrou_rejeu))
        return 0;
    int curseur_rendu = 0;
    if (autre_a_agi) {
        InterlockedExchange(&autre_a_agi, 0);
        InterlockedExchange(&clavier_visuel_mene_par_l_autre, 0);
        oublier_saisies();
        // Le déplacement retenu de l'autre poste ne doit plus déplacer le curseur que l'utilisateur reprend
        retenue.en_attente = 0;
        // L'utilisateur déplace lui-même le curseur : ce n'est pas un écart à signaler
        derniere_cible_connue = 0;
        // Seul ce que l'autre poste tient enfoncé est relâché et interrompu
        boutons_interrompus = boutons_de_l_autre;
        nb_touches_interrompues = 0;
        for (uint16_t usage = 1; usage < NB_USAGES; usage++) {
            touches_interrompues[usage] = touches_de_l_autre[usage];
            if (touches_de_l_autre[usage]) {
                nb_touches_interrompues++;
                EvenementTouche relachement = { usage, 0 };
                injecter_touche(&relachement, MARQUE_REJEU, 1);
                touches_de_l_autre[usage] = 0;
            }
        }
        for (uint8_t bouton = BOUTON_GAUCHE; bouton <= BOUTON_SUIVANT; bouton++) {
            if (boutons_de_l_autre & (1u << bouton)) {
                // Relâché là où est le curseur, sans le déplacer
                INPUT entree = { .type = INPUT_MOUSE };
                entree.mi.dwFlags = drapeau_bouton(bouton, 0, &entree.mi.mouseData);
                entree.mi.dwExtraInfo = MARQUE_REJEU;
                injecter(&entree, 1);
                boutons_rejoues &= ~(1u << bouton);
            }
        }
        boutons_de_l_autre = 0;
        if (boutons_interrompus || nb_touches_interrompues)
            InterlockedIncrement(&gestes_interrompus);
        POINT ici;
        GetCursorPos(&ici);
        if (origine->message)
            tracer_clavier("reprise de la main par l'utilisateur d'ici, curseur en (%ld,%ld) ; déclenchée par la souris "
                           "(message 0x%04x en (%ld,%ld), %s, marque 0x%llx)",
                           ici.x, ici.y, (unsigned)origine->message, origine->point.x, origine->point.y,
                           origine->simulee ? "simulée par un programme" : "matérielle",
                           (unsigned long long)origine->marque);
        else  // sans dire quelle touche : le journal ne garde pas ce que l'utilisateur tape
            tracer_clavier("reprise de la main par l'utilisateur d'ici, curseur en (%ld,%ld) ; déclenchée par le clavier "
                           "(frappe %s)",
                           ici.x, ici.y, origine->simulee ? "simulée par un programme" : "matérielle");
        if (contexte_note == CONTEXTE_PLACE && invisible_ici(ici)) {
            // Injecté à la suite des relâchements, qui ont ainsi lieu là où l'autre poste a laissé le curseur
            EvenementSouris retour = { curseur_de_l_utilisateur.x, curseur_de_l_utilisateur.y, SOURIS_DEPLACEMENT,
                                       BOUTON_AUCUN, 0 };
            injecter_souris(&retour, retour.x, retour.y, MARQUE_REJEU);
            curseur_rendu = 1;
        }
        // Une frappe n'atteint jamais une fenêtre que l'utilisateur ne voit pas ; une fenêtre active qu'il voit, miroir
        // compris, le reste. Le clavier visuel la suit sur son écran, comme toujours sous Windows.
        if (contexte_note == CONTEXTE_PLACE && fenetre_invisible(GetForegroundWindow()))
            activer_la_plus_en_avant(NULL, NULL);
        contexte_note = CONTEXTE_AUCUN;
    }
    ReleaseSRWLockExclusive(&verrou_rejeu);
    return curseur_rendu;
}

// --- Interception

// Tout l'état qui suit n'est lu et écrit que par le fil de l'interception, celui qui reçoit les crochets
static RenvoiEntrees renvoi;
static HANDLE fil_interception = NULL;
static HANDLE interception_prete = NULL;
static volatile LONG crochets_poses = 0;
static uint32_t boutons_vers_l_autre = 0;  // un bit par BoutonSouris
// Boutons appuyés sur un écran de l'autre, dans la partie visible d'un miroir d'une fenêtre d'ici : le geste reste
// ici, jusqu'à leur relâchement
static uint32_t boutons_sur_mes_fenetres = 0;
// Le dernier clic d'ici est sur le clavier visuel de ce poste, posé sur un écran de l'autre
static int clavier_visuel_clique_chez_l_autre = 0;
// Appui gauche d'ici annoncé à l'autre poste (renvoi.emprunt), pas encore relâché
static int gauche_annonce = 0;
// Appui gauche d'ici parti vers l'autre poste, encore tenu ; lu par d'autres fils (gauche_d_ici_chez_l_autre)
static volatile LONG gauche_chez_l_autre = 0;
// Appui gauche de l'utilisateur d'ici (pas un rejeu) resté sur ce poste et encore tenu
static int gauche_local_ici = 0;
// Échap enfoncé remis à un glisser miroir d'ici (renvoi.echap_au_glisser_miroir) : son relâchement l'est aussi
static int echap_remis_au_glisser = 0;
// Cet appui a été frappé aussi ici, pour la source du glisser d'ici : son relâchement l'est aussi
static int echap_frappe_a_la_source = 0;
static uint32_t boutons_retenus = 0;       // parmi eux, ceux dont l'appui n'a pas atteint ce poste
static int clavier_vers_l_autre = 0;
static int souris_sur_l_autre = 0;
// La souris est sur un écran qui copie un écran réel de l'autre poste : le clavier la suit
static int sur_ecran_de_l_autre = 0;
// La souris a quitté les écrans de l'autre au milieu d'un geste parti vers lui : le clavier y reste jusqu'au
// relâchement, qui décide
static int clavier_en_suspens = 0;
static uint8_t touches_vers_l_autre[NB_USAGES];
static HANDLE volatile raccourci_de_capture = NULL;
// Touche Windows enfoncée alors que le clavier est parti vers l'autre poste, et Maj enfoncée après elle : leur poste
// dépend de la touche qui suit (flèche ou non)
static uint16_t windows_en_attente = 0, maj_en_attente = 0;
// Boutons dont l'appui a servi à reprendre la main : leur relâchement est consommé aussi
static uint32_t boutons_consommes = 0;
// Instant du dernier appui sur un miroir, parti vers l'autre poste ou fait chez lui par sa souris : un miroir activé
// juste après l'a été par ce clic, qui active déjà la fenêtre d'origine chez l'autre. Écrit aussi par le fil de
// réception (noter_appui_de_l_autre_sur_miroir).
static LONG64 volatile instant_dernier_appui = 0;
#define DELAI_ACTIVATION_PAR_CLIC_MS 500
// Instant du dernier geste d'ici sur un miroir : clic fini sur lui, frappe, fermeture demandée. 0 après un geste qui a
// pu emmener sa fenêtre ailleurs : lâché hors des miroirs, Windows + flèche. Écrit aussi par le fil des miroirs.
static LONG64 volatile instant_geste_sur_miroir = 0;
#define DELAI_DISPARITION_APRES_GESTE_MS 3000

static void envoyer_souris(POINT point, uint8_t action, uint8_t bouton, int16_t molette)
{
    EvenementSouris evenement = { point.x, point.y, action, bouton, molette };
    renvoi.souris(&evenement);
}

// --- Traces de la destination du clavier. Le fil de l'interception ne doit jamais attendre : il range ses traces
// en mémoire, et le fil principal les écrit (vider_traces_clavier).

#define NB_TRACES_CLAVIER 64
typedef struct {
    SYSTEMTIME instant;
    char texte[240];
} TraceClavier;
static SRWLOCK verrou_traces = SRWLOCK_INIT;
static TraceClavier traces_clavier[NB_TRACES_CLAVIER];
static int nb_traces_clavier = 0, traces_perdues = 0;

static void tracer_clavier(const char *format, ...)
{
    TraceClavier trace;
    GetLocalTime(&trace.instant);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(trace.texte, sizeof trace.texte, format, arguments);
    va_end(arguments);
    AcquireSRWLockExclusive(&verrou_traces);
    if (nb_traces_clavier < NB_TRACES_CLAVIER)
        traces_clavier[nb_traces_clavier++] = trace;
    else
        traces_perdues++;
    ReleaseSRWLockExclusive(&verrou_traces);
}

void vider_traces_clavier(void)
{
    static TraceClavier a_ecrire[NB_TRACES_CLAVIER];
    AcquireSRWLockExclusive(&verrou_traces);
    int n = nb_traces_clavier, perdues = traces_perdues;
    memcpy(a_ecrire, traces_clavier, (size_t)n * sizeof a_ecrire[0]);
    nb_traces_clavier = traces_perdues = 0;
    ReleaseSRWLockExclusive(&verrou_traces);
    for (int i = 0; i < n; i++) {
        const SYSTEMTIME *t = &a_ecrire[i].instant;
        printf("[clavier %02u:%02u:%02u.%03u] %s\n", t->wHour, t->wMinute, t->wSecond, t->wMilliseconds,
               a_ecrire[i].texte);
    }
    if (perdues)
        printf("[clavier] %d trace(s) perdue(s)\n", perdues);
}

// Fenêtre active, décrite sans lui envoyer de message (InternalGetWindowText) : le fil de l'interception ne doit pas
// attendre le fil qui la possède
static void decrire_fenetre_active(char *texte, size_t taille)
{
    HWND active = GetForegroundWindow();
    WCHAR classe[64] = L"", titre[96] = L"";
    if (active) {
        GetClassNameW(active, classe, (int)_countof(classe));
        InternalGetWindowText(active, titre, (int)_countof(titre));
    }
    int miroir = active && renvoi.est_un_miroir && renvoi.est_un_miroir(active);
    // Conversion en UTF-8 ici : %ls convertirait selon les réglages régionaux de la bibliothèque C, et abîmerait les
    // accents
    char classe_utf8[3 * 64], titre_utf8[3 * 96];
    if (!WideCharToMultiByte(CP_UTF8, 0, active ? classe : L"aucune", -1, classe_utf8, sizeof classe_utf8, NULL, NULL))
        classe_utf8[0] = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, titre, -1, titre_utf8, sizeof titre_utf8, NULL, NULL))
        titre_utf8[0] = 0;
    snprintf(texte, taille, "%s « %s »%s", classe_utf8, titre_utf8, miroir ? " (miroir)" : "");
}

// --- Verrouillages de ce poste (VERROUILLAGE_…), lus par GetKeyState : il donne l'état réel dans n'importe quel fil,
// crochet de bas niveau compris (vérifié par sonde_lecture_verrouillage sur A et B, Windows 26300).
// Touches de verrouillage enfoncées, vues par le crochet : un nouvel appui se distingue de la répétition automatique
static uint8_t verrouillages_enfonces = 0;

static const struct {
    uint8_t bit;
    DWORD touche_virtuelle;
    uint16_t usage;
} VERROUILLAGES[] = {
    { VERROUILLAGE_MAJUSCULES, VK_CAPITAL, 0x39 },
    { VERROUILLAGE_NUMERIQUE, VK_NUMLOCK, 0x53 },
    { VERROUILLAGE_DEFILEMENT, VK_SCROLL, 0x47 },
};

static uint8_t bit_de_verrouillage(DWORD touche_virtuelle)
{
    for (size_t i = 0; i < sizeof VERROUILLAGES / sizeof VERROUILLAGES[0]; i++)
        if (VERROUILLAGES[i].touche_virtuelle == touche_virtuelle)
            return VERROUILLAGES[i].bit;
    return 0;
}

uint8_t verrouillages_de_ce_poste(void)
{
    uint8_t etat = 0;
    for (size_t i = 0; i < sizeof VERROUILLAGES / sizeof VERROUILLAGES[0]; i++)
        if (GetKeyState((int)VERROUILLAGES[i].touche_virtuelle) & 1)
            etat |= VERROUILLAGES[i].bit;
    return etat;
}

// Renvoie le bit du verrouillage si la touche en est un nouvel appui : il va basculer, 0 sinon. Le crochet voit l'appui
// avant que Windows l'applique.
static uint8_t nouvel_appui_de_verrouillage(const KBDLLHOOKSTRUCT *info)
{
    uint8_t bit = bit_de_verrouillage(info->vkCode);
    if (!bit)
        return 0;
    int enfoncee = !(info->flags & LLKHF_UP), nouvel_appui = enfoncee && !(verrouillages_enfonces & bit);
    verrouillages_enfonces = enfoncee ? (uint8_t)(verrouillages_enfonces | bit) : (uint8_t)(verrouillages_enfonces & ~bit);
    return nouvel_appui ? bit : 0;
}

void aligner_verrouillages(uint8_t voulus)
{
    uint8_t actuels = verrouillages_de_ce_poste();
    if (actuels == voulus)
        return;
    for (size_t i = 0; i < sizeof VERROUILLAGES / sizeof VERROUILLAGES[0]; i++) {
        if (!((actuels ^ voulus) & VERROUILLAGES[i].bit))
            continue;
        // Marqué comme un rejeu : le crochet de ce poste le laisse passer
        EvenementTouche appui = { VERROUILLAGES[i].usage, 1 }, relachement = { VERROUILLAGES[i].usage, 0 };
        injecter_touche(&appui, MARQUE_REJEU, 0);
        injecter_touche(&relachement, MARQUE_REJEU, 0);
    }
    printf("Verrouillages alignés sur le clavier de l'autre poste : majuscules %s, pavé numérique %s, défilement %s\n",
           voulus & VERROUILLAGE_MAJUSCULES ? "allumé" : "éteint", voulus & VERROUILLAGE_NUMERIQUE ? "allumé" : "éteint",
           voulus & VERROUILLAGE_DEFILEMENT ? "allumé" : "éteint");
}

static void clavier_vers_l_autre_poste(const char *raison)
{
    if (!clavier_vers_l_autre) {
        tracer_clavier("vers l'autre poste : %s", raison);
        // Le clavier qui arrive chez l'autre y impose ses verrouillages
        if (renvoi.verrouillages)
            renvoi.verrouillages(verrouillages_de_ce_poste());
    }
    clavier_vers_l_autre = 1;
}

static void rendre_le_clavier(const char *raison)
{
    if (clavier_vers_l_autre)
        tracer_clavier("vers ce poste : %s", raison);
    for (uint16_t usage = 1; usage < NB_USAGES; usage++) {
        if (touches_vers_l_autre[usage]) {
            EvenementTouche relachement = { usage, 0 };
            renvoi.touche(&relachement);
            touches_vers_l_autre[usage] = 0;
        }
    }
    clavier_vers_l_autre = 0;
    windows_en_attente = maj_en_attente = 0;
}

// Un miroir devenu actif prend le clavier, comme toute fenêtre active ; sans clic (Alt+Tab, barre des tâches,
// réduction d'une autre fenêtre), l'autre poste doit en plus activer la fenêtre d'origine. Une fenêtre de ce poste
// devenue active le reprend, sauf si la souris est sur les écrans de l'autre ou au milieu d'un geste parti vers lui.
static void clavier_suit_la_fenetre_active(HWND fenetre)
{
    HWND racine = fenetre ? GetAncestor(fenetre, GA_ROOT) : NULL;
    if (!racine || !renvoi.est_un_miroir)
        return;
    if (renvoi.est_un_miroir(racine)) {
        // Annonce dépassée : une autre fenêtre est déjà active (Windows + M active un instant les miroirs qu'il réduit,
        // et l'annonce peut arriver après celle du bureau, constaté)
        HWND devant = GetForegroundWindow();
        if (devant && devant != racine)
            return;
        if (!clavier_vers_l_autre) {
            clavier_vers_l_autre_poste("un miroir est devenu actif");
            windows_en_attente = maj_en_attente = 0;
        }
        int par_clic = (LONG64)GetTickCount64() - instant_dernier_appui < DELAI_ACTIVATION_PAR_CLIC_MS;
        if (!par_clic && renvoi.miroir_active)
            renvoi.miroir_active(racine);
    } else if (clavier_vers_l_autre && !sur_ecran_de_l_autre && !boutons_vers_l_autre && !clavier_en_suspens) {
        rendre_le_clavier("une fenêtre de ce poste est devenue active");
    }
}

// Alt+Tab, Alt+Échap et Ctrl+Échap concernent le bureau que l'utilisateur a sous les yeux : celui de ce poste, même
// quand le clavier est parti vers l'autre. La touche Windows est traitée à part (traiter_touche_windows).
static int raccourci_du_systeme(uint16_t usage)
{
    int alt = touches_vers_l_autre[USAGE_ALT];
    int ctrl = touches_vers_l_autre[USAGE_CTRL_GAUCHE] || touches_vers_l_autre[USAGE_CTRL_DROIT];
    return (alt && usage == USAGE_TAB) || (alt && usage == USAGE_ECHAP) || (ctrl && usage == USAGE_ECHAP);
}

// Le clavier revient à ce poste, et le raccourci y est rejoué en entier : les touches de modification déjà enfoncées
// étaient parties vers l'autre poste, ce poste ne les a jamais vues. La suite du geste (Tab répété, relâchements)
// arrive ensuite normalement. Les touches rejouées portent la marque des rejeux : ce crochet les laisse passer.
static void rendre_le_clavier_pour_un_raccourci(uint16_t usage)
{
    static const uint16_t MODIFICATEURS[] = { USAGE_CTRL_GAUCHE, USAGE_MAJ_GAUCHE, USAGE_ALT, USAGE_CTRL_DROIT,
                                              USAGE_MAJ_DROITE, USAGE_ALT_GR };
    uint8_t enfonces[sizeof MODIFICATEURS / sizeof MODIFICATEURS[0]];
    for (size_t i = 0; i < sizeof enfonces; i++)
        enfonces[i] = touches_vers_l_autre[MODIFICATEURS[i]];
    rendre_le_clavier("raccourci du système, rejoué sur ce poste");
    for (size_t i = 0; i < sizeof enfonces; i++) {
        if (enfonces[i]) {
            EvenementTouche appui = { MODIFICATEURS[i], 1 };
            rejouer_touche_locale(&appui);
        }
    }
    EvenementTouche raccourci = { usage, 1 };
    rejouer_touche_locale(&raccourci);
}

static void envoyer_touche(uint16_t usage, int enfoncee)
{
    EvenementTouche evenement = { usage, (uint8_t)enfoncee };
    touches_vers_l_autre[usage] = (uint8_t)enfoncee;
    if (touches_vers_l_autre[USAGE_WINDOWS_GAUCHE] || touches_vers_l_autre[USAGE_WINDOWS_DROITE])
        InterlockedExchange64(&instant_geste_sur_miroir, 0);
    else if (enfoncee)
        noter_geste_sur_miroir();
    renvoi.touche(&evenement);
}

// Windows + flèches (avec ou sans Maj) agrandit, ancre ou change d'écran la fenêtre active : quand le clavier est
// parti vers l'autre poste, c'est sa fenêtre à lui, montrée par le miroir, qui est visée. Toute autre combinaison
// avec Windows, et Windows seule (menu Démarrer), concerne ce poste. La touche Windows, puis Maj, attendent donc la
// suivante pour savoir où aller. Renvoie 1 si la touche est traitée ici.
static int traiter_touche_windows(uint16_t usage, int enfoncee)
{
    int windows = usage == USAGE_WINDOWS_GAUCHE || usage == USAGE_WINDOWS_DROITE;
    int maj = usage == USAGE_MAJ_GAUCHE || usage == USAGE_MAJ_DROITE;
    if (!windows_en_attente) {
        if (windows && enfoncee && !touches_vers_l_autre[usage]) {
            windows_en_attente = usage;
            return 1;
        }
        return 0;
    }
    if (usage == windows_en_attente && enfoncee)
        return 1;  // répétition automatique
    if (maj) {
        maj_en_attente = enfoncee ? usage : 0;
        return 1;
    }
    if (enfoncee && usage >= USAGE_FLECHE_DROITE && usage <= USAGE_FLECHE_HAUT) {
        envoyer_touche(windows_en_attente, 1);
        if (maj_en_attente)
            envoyer_touche(maj_en_attente, 1);
        windows_en_attente = maj_en_attente = 0;
        return 0;  // la flèche suit, par le chemin ordinaire
    }
    if (enfoncee || usage == windows_en_attente) {
        // Raccourci de ce poste : le clavier y revient, et les touches en attente y sont rejouées avant celle-ci
        uint16_t touche_maj = maj_en_attente;
        rendre_le_clavier_pour_un_raccourci(windows_en_attente);
        if (touche_maj) {
            EvenementTouche appui_maj = { touche_maj, 1 };
            rejouer_touche_locale(&appui_maj);
        }
        EvenementTouche courante = { usage, (uint8_t)enfoncee };
        rejouer_touche_locale(&courante);
        return 1;
    }
    return 0;  // relâchement d'une touche enfoncée avant Windows : il part avec elle
}

// Windows + L frappé pendant que la souris est sur les écrans de l'autre poste. Windows verrouille ce poste quoi
// qu'on fasse, et le crochet ne verra pas les relâchements, faits sur le bureau sécurisé : ce que le clavier tient
// chez l'autre y est relâché, puis l'autre se verrouille aussi.
static void verrouiller_les_deux_postes(void)
{
    for (uint16_t usage = 1; usage < NB_USAGES; usage++)
        if (touches_vers_l_autre[usage])
            envoyer_touche(usage, 0);
    tracer_clavier("Windows + L : ce poste se verrouille, l'autre aussi");
    renvoi.verrouiller_l_autre();
}

// Appui ou relâchement d'Échap posté à une fenêtre, sans frappe : la boucle d'un glisser qui tourne sur son fil le
// lit (sonde_fin_glisser echap). Renvoie 0 sans fenêtre.
static int poster_touche_echap(HWND fenetre, int enfoncee)
{
    return fenetre && PostMessageW(fenetre, enfoncee ? WM_KEYDOWN : WM_KEYUP, VK_ESCAPE,
                                   enfoncee ? 0x00010001 : 0xC0010001);
}

// Instant de la dernière frappe d'Échap simulée pour un glisser d'ici : l'Échap que l'autre poste renvoie aussitôt,
// écho de celle-ci, n'en simule pas une seconde
static volatile LONG64 instant_echap_frappe = 0;
#define DELAI_ECHO_ECHAP_MS 1000

// Échap remis à la source d'un glisser d'ici. Posté à la fenêtre de l'appui pour la boucle d'un glisser OLE ordinaire,
// qui lit ses messages ; frappé aussi ici, marqué comme un rejeu, pour un glisser qui lit l'état du clavier, comme
// celui du fil d'Ariane de l'Explorateur (XAML), sourd aux messages postés (sonde_echap_ariane.ps1).
// La frappe va à la fenêtre active, comme sans le partage.
static int remettre_echap_a_la_source(HWND fenetre, int enfoncee, int frapper)
{
    int poste = poster_touche_echap(fenetre, enfoncee);
    if (frapper) {
        EvenementTouche echap = { USAGE_ECHAP, (uint8_t)enfoncee };
        injecter_touche(&echap, MARQUE_REJEU, 0);
        InterlockedExchange64(&instant_echap_frappe, (LONG64)GetTickCount64());
    }
    return poste || frapper;
}

void noter_appui_de_l_autre_sur_miroir(void)
{
    InterlockedExchange64(&instant_dernier_appui, (LONG64)GetTickCount64());
}

void noter_geste_sur_miroir(void)
{
    InterlockedExchange64(&instant_geste_sur_miroir, (LONG64)GetTickCount64());
}

// Lue sans verrou, comme souris_d_ici_chez_l_autre
int miroir_quitte_par_un_geste_d_ici(void)
{
    return !sur_ecran_de_l_autre && !boutons_vers_l_autre && !InterlockedCompareExchange(&autre_a_agi, 0, 0) &&
           (LONG64)GetTickCount64() - InterlockedCompareExchange64(&instant_geste_sur_miroir, 0, 0) <
               DELAI_DISPARITION_APRES_GESTE_MS;
}

void poster_echap_a_la_source(int appui_de_l_autre)
{
    HWND fenetre = appui_de_l_autre ? fenetre_appui_rejoue : fenetre_appui_local;
    int frapper = GetTickCount64() - (ULONGLONG)InterlockedCompareExchange64(&instant_echap_frappe, 0, 0) >
                  DELAI_ECHO_ECHAP_MS;
    if (remettre_echap_a_la_source(fenetre, 1, frapper) && remettre_echap_a_la_source(fenetre, 0, frapper))
        tracer_clavier("Échap de l'autre poste posté à la fenêtre source du glisser d'ici (appui %s)",
                       appui_de_l_autre ? "de l'autre poste" : "d'ici");
}

// Lue sans verrou : au pire, un passage en cours est vu un instant trop tard
int souris_d_ici_chez_l_autre(void)
{
    return sur_ecran_de_l_autre && !boutons_vers_l_autre;
}

static int point_sur_ecran_de_l_autre(POINT point)
{
    return renvoi.sur_un_ecran_de_l_autre && renvoi.sur_un_ecran_de_l_autre(point);
}

// La souris arrive sur un écran de l'autre poste, ou en repart : le clavier la suit
// point : position portée par le geste, que Windows n'a pas encore appliquée
static void noter_ecran(int sur_ecran, POINT point)
{
    if (sur_ecran == sur_ecran_de_l_autre)
        return;
    tracer_clavier("souris de ce poste %s, en (%ld,%ld)", sur_ecran ? "sur un écran de l'autre poste" : "revenue ici",
                   point.x, point.y);
    clavier_en_suspens = !sur_ecran && boutons_vers_l_autre != 0;
    // Relâche d'abord sur l'autre poste ce qui y est enfoncé
    if (!sur_ecran && !clavier_en_suspens)
        rendre_le_clavier("la souris quitte les écrans de l'autre poste");
    sur_ecran_de_l_autre = sur_ecran;
    if (sur_ecran) {
        clavier_vers_l_autre_poste("la souris arrive sur un écran de l'autre poste");
        windows_en_attente = maj_en_attente = 0;
    } else if (!clavier_en_suspens) {
        // Le miroir d'une fenêtre activée là-bas est actif ici : il garde le clavier
        HWND active = GetForegroundWindow();
        if (active && renvoi.est_un_miroir && renvoi.est_un_miroir(active) && !IsIconic(active))
            clavier_vers_l_autre_poste("le miroir actif garde le clavier");
    }
    if (renvoi.passage)
        renvoi.passage(sur_ecran);
}

static void noter_position(int sur_l_autre)
{
    if (sur_l_autre != souris_sur_l_autre) {
        souris_sur_l_autre = sur_l_autre;
        if (renvoi.souris_sur_l_autre_poste)
            renvoi.souris_sur_l_autre_poste(sur_l_autre);
    }
}

// Au relâchement : la fenêtre du dernier appui resté ici est active et sous le point. Un glisser de fichiers ou de texte
// laisse la sienne où elle est.
static int fenetre_active_deposee(POINT point)
{
    HWND active = GetForegroundWindow(), appuyee = fenetre_appui_local;
    RECT r;
    return active && appuyee && GetAncestor(appuyee, GA_ROOT) == active && GetWindowRect(active, &r) &&
           PtInRect(&r, point);
}

static int visible_de_l_autre(POINT point)
{
    return renvoi.visible_de_l_autre_poste ? renvoi.visible_de_l_autre_poste(point) : renvoi.sur_l_autre_poste(point);
}

static uint8_t bouton_du_message(WPARAM message, DWORD donnee, int *appui)
{
    *appui = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN ||
             message == WM_XBUTTONDOWN;
    switch (message) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP: return BOUTON_GAUCHE;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: return BOUTON_DROIT;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: return BOUTON_MILIEU;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP: return HIWORD(donnee) == XBUTTON1 ? BOUTON_PRECEDENT : BOUTON_SUIVANT;
    }
    return BOUTON_AUCUN;
}

// Au bord du bureau, le crochet reçoit la position demandée par la souris, au-delà du dernier pixel (constaté,
// sonde_crochet_bord) : le point est ramené sur l'écran le plus proche, là où Windows pose le curseur
static POINT sur_le_bureau(POINT point)
{
    if (MonitorFromPoint(point, MONITOR_DEFAULTTONULL))
        return point;
    MONITORINFO infos = { .cbSize = sizeof infos };
    if (!GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &infos))
        return point;
    RECT r = infos.rcMonitor;
    point.x = point.x < r.left ? r.left : point.x >= r.right ? r.right - 1 : point.x;
    point.y = point.y < r.top ? r.top : point.y >= r.bottom ? r.bottom - 1 : point.y;
    return point;
}


void cliquer_sur_place(DWORD duree_ms)
{
    INPUT entree = { .type = INPUT_MOUSE, .mi = { .dwExtraInfo = MARQUE_REJEU } };
    int echange = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    entree.mi.dwFlags = echange ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    SendInput(1, &entree, sizeof entree);
    Sleep(duree_ms);
    entree.mi.dwFlags = echange ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
    SendInput(1, &entree, sizeof entree);
}

static LRESULT traiter_souris_d_ici(int code, WPARAM message, LPARAM parametre, uint8_t bouton_repris,
                                    int appui_repris);

static LRESULT CALLBACK crochet_souris(int code, WPARAM message, LPARAM parametre)
{
    if (code != HC_ACTION)
        return CallNextHookEx(NULL, code, message, parametre);
    const MSLLHOOKSTRUCT *info = (const MSLLHOOKSTRUCT *)parametre;
    if (info->dwExtraInfo == MARQUE_REJEU) {
        // L'autre poste déplace le curseur de ce poste (sa souris est passée sur les écrans réels d'ici) : le curseur a
        // pu quitter les écrans de l'autre poste où l'utilisateur d'ici l'avait laissé, et le clavier revient. Le
        // contraire n'arrive pas : quand ce déplacement mène le curseur sur un écran de l'autre (une fenêtre d'ici
        // ramenée chez lui), ce n'est pas l'utilisateur d'ici qui y va.
        if (message == WM_MOUSEMOVE && sur_ecran_de_l_autre && !point_sur_ecran_de_l_autre(sur_le_bureau(info->pt)))
            noter_ecran(0, sur_le_bureau(info->pt));
        return CallNextHookEx(NULL, code, message, parametre);
    }
    // Aucun doigt n'atteint un écran virtuel : c'est le partage qui l'a touché, pour écarter la barre de l'outil de
    // capture. Renvoyé à l'autre poste, ce clic y relâcherait le bouton que l'utilisateur tient.
    if ((info->dwExtraInfo & MASQUE_MARQUE_TOUCHER) == MARQUE_TOUCHER &&
        point_sur_ecran_de_l_autre(sur_le_bureau(info->pt))) {
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP)
            tracer_clavier("%s gauche ignoré en (%ld,%ld) : né d'un toucher simulé",
                           message == WM_LBUTTONDOWN ? "appui" : "relâchement", info->pt.x, info->pt.y);
        return 1;
    }
    int appui_repris;
    uint8_t bouton_repris = bouton_du_message(message, info->mouseData, &appui_repris);
    // Souris prêtée à l'autre poste, qui mène un geste : celle d'ici ne mène rien, sauf ses relâchements
    if (InterlockedCompareExchange(&souris_pretee, 0, 0) && (bouton_repris == BOUTON_AUCUN || appui_repris)) {
        InterlockedIncrement(&gestes_ignores_pret);
        if (bouton_repris != BOUTON_AUCUN)
            tracer_clavier("appui ignoré : souris prêtée à l'autre poste");
        return 1;
    }
    if (bouton_repris == BOUTON_GAUCHE && !appui_repris)
        InterlockedExchange(&gauche_chez_l_autre, 0);
    // Appui gauche d'ici : la souris de l'autre poste lui est empruntée jusqu'au relâchement. Le relâchement est
    // annoncé après avoir été envoyé, pour que l'autre poste le rejoue avant de rendre son curseur à sa place.
    int fin_emprunt = 0;
    if (bouton_repris == BOUTON_GAUCHE && renvoi.emprunt && appui_repris != gauche_annonce) {
        gauche_annonce = appui_repris;
        if (appui_repris)
            renvoi.emprunt(1);
        else
            fin_emprunt = 1;
    }
    LRESULT resultat = traiter_souris_d_ici(code, message, parametre, bouton_repris, appui_repris);
    // Toujours dans le crochet : Windows n'a pas encore traité le relâchement
    if (fin_emprunt && renvoi.emprunt(0) && clavier_vers_l_autre && !sur_ecran_de_l_autre)
        rendre_le_clavier("glisser miroir déposé ici");
    return resultat;
}

static LRESULT traiter_souris_d_ici(int code, WPARAM message, LPARAM parametre, uint8_t bouton_repris,
                                    int appui_repris)
{
    const MSLLHOOKSTRUCT *info = (const MSLLHOOKSTRUCT *)parametre;
    // Geste qui reprend la main sur l'autre poste : il ne sert qu'à cela, relâchement compris
    uint32_t bit_repris = 1u << bouton_repris;
    if (bouton_repris != BOUTON_AUCUN && !appui_repris && (boutons_consommes & bit_repris)) {
        boutons_consommes &= ~bit_repris;
        if (bouton_repris == BOUTON_GAUCHE)
            tracer_clavier("relâchement gauche consommé par la reprise de la main");
        return 1;
    }
    OrigineReprise origine = { message, info->pt, (info->flags & LLMHF_INJECTED) != 0, info->dwExtraInfo };
    if (reprendre_la_main(&origine)) {
        if (bouton_repris != BOUTON_AUCUN && appui_repris)
            boutons_consommes |= bit_repris;
        return 1;
    }
    POINT point = sur_le_bureau(info->pt);
    // Sur un écran de l'autre poste, tout part vers lui ; seuls les déplacements atteignent aussi ce poste, pour que
    // le curseur y bouge. Sauf dans la partie visible d'un miroir d'une fenêtre d'ici : la fenêtre est là, sur l'écran
    // virtuel, sous le curseur, et le geste l'atteint directement.
    int sur_ecran = point_sur_ecran_de_l_autre(point);
    int sur_l_autre = sur_ecran || renvoi.sur_l_autre_poste(point);
    int sur_mes_fenetres = sur_ecran && renvoi.sur_mes_fenetres_chez_l_autre &&
                           renvoi.sur_mes_fenetres_chez_l_autre(point);
    int geste_en_cours = boutons_vers_l_autre != 0;
    // Tout un geste suit son appui : commencé sur une fenêtre d'ici, il y reste
    int reste_ici = !geste_en_cours && (boutons_sur_mes_fenetres || sur_mes_fenetres ||
                                        (!sur_ecran && !visible_de_l_autre(point)));
    int retenu = 0;  // l'événement part vers l'autre poste et n'atteint pas celui-ci

    if (message == WM_MOUSEMOVE) {
        noter_ecran(sur_ecran, point);
        if (sur_l_autre || geste_en_cours)
            envoyer_souris(point, SOURIS_DEPLACEMENT, BOUTON_AUCUN, 0);
        // Windows retient le curseur dans le coin d'un écran quand la souris passe sur un écran voisin qui le dépasse
        // (constaté dans les deux sens : coin bas droit d'un écran réel de B, contre l'écran virtuel de A, plus haut ;
        // coin bas droit d'un écran virtuel de A, contre son écran réel). Le passage entre un écran de l'autre poste
        // et un écran d'ici se fait donc ici, à la place demandée.
        // Seulement si cette place est sur un écran : hors du bureau, l'écran le plus proche serait souvent le voisin.
        POINT curseur;
        if (MonitorFromPoint(info->pt, MONITOR_DEFAULTTONULL) && GetCursorPos(&curseur) &&
            point_sur_ecran_de_l_autre(curseur) != sur_ecran) {
            SetCursorPos(point.x, point.y);
            retenu = 1;
        }
    } else if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) {
        if (!reste_ici && (sur_ecran || visible_de_l_autre(point) || geste_en_cours)) {
            uint8_t action = message == WM_MOUSEWHEEL ? SOURIS_MOLETTE : SOURIS_MOLETTE_HORIZONTALE;
            int16_t molette = (int16_t)HIWORD(info->mouseData);
            if (molette)
                envoyer_souris(point, action, BOUTON_AUCUN, molette);
            retenu = 1;
        }
    } else {
        int appui;
        uint8_t bouton = bouton_du_message(message, info->mouseData, &appui);
        uint32_t bit = 1u << bouton;
        if (bouton == BOUTON_GAUCHE) {
            gauche_local_ici = appui && reste_ici;
            if (gauche_local_ici && renvoi.appui_local)
                renvoi.appui_local(point);
            if (gauche_local_ici)
                fenetre_appui_local = WindowFromPoint(point);
        }
        if (bouton != BOUTON_AUCUN && appui)
            clavier_visuel_clique_chez_l_autre = sur_mes_fenetres && point_sur_le_clavier_visuel(point);
        if (bouton == BOUTON_AUCUN) {
            // Message de souris sans bouton connu : rien à renvoyer
        } else if (appui && reste_ici && (boutons_sur_mes_fenetres || sur_mes_fenetres)) {
            boutons_sur_mes_fenetres |= bit;
            if (sur_mes_fenetres) {
                passer_devant_si_active(point);
                // Le clavier, parti vers l'autre poste, lui revient : il renvoie ici les frappes qui suivent
                clavier_vers_l_autre_poste("appui sur le miroir d'une fenêtre de ce poste");
                EvenementSouris annonce = { point.x, point.y, SOURIS_APPUI, bouton, 0 };
                if (renvoi.appui_sur_mes_miroirs)
                    renvoi.appui_sur_mes_miroirs(&annonce);
            }
        } else if (appui) {
            // Un appui sur un miroir atteint aussi la cible de dépôt posée devant lui, qui ne s'active pas : le miroir
            // est activé à part (appui_sur_miroir) et passe devant les fenêtres de ce poste
            int montre_l_autre = sur_ecran || visible_de_l_autre(point);
            if (montre_l_autre || geste_en_cours) {
                boutons_vers_l_autre |= bit;
                if (bouton == BOUTON_GAUCHE)
                    InterlockedExchange(&gauche_chez_l_autre, 1);
                clavier_vers_l_autre_poste("appui sur un miroir ou sur un écran de l'autre poste");
                InterlockedExchange64(&instant_dernier_appui, (LONG64)GetTickCount64());
                envoyer_souris(point, SOURIS_APPUI, bouton, 0);
                if (!sur_ecran && montre_l_autre && !geste_en_cours && renvoi.appui_sur_miroir)
                    renvoi.appui_sur_miroir(point);
                retenu = sur_ecran || !montre_l_autre || renvoi.retenir_appuis;
                if (retenu)
                    boutons_retenus |= bit;
            } else {
                passer_devant_si_active(point);
                if (clavier_vers_l_autre)
                    rendre_le_clavier("appui sur une fenêtre de ce poste");
            }
        } else if (boutons_vers_l_autre & bit) {
            // Le bouton d'un glisser d'ici repris par l'autre peut être noté des deux côtés : l'autre l'emporte
            boutons_sur_mes_fenetres &= ~bit;
            if (!sur_ecran && visible_de_l_autre(point))
                noter_geste_sur_miroir();
            else
                InterlockedExchange64(&instant_geste_sur_miroir, 0);
            boutons_vers_l_autre &= ~bit;
            envoyer_souris(point, SOURIS_RELACHEMENT, bouton, 0);
            retenu = (boutons_retenus & bit) != 0;
            boutons_retenus &= ~bit;
            // Geste ramené de l'autre poste, par exemple une de ses fenêtres glissée jusqu'ici : le clavier la suit
            // si elle est sous le point du lâcher
            if (clavier_en_suspens && !boutons_vers_l_autre) {
                clavier_en_suspens = 0;
                if (!visible_de_l_autre(point))
                    rendre_le_clavier("geste lâché hors d'un miroir");
            }
        } else {
            // Fenêtre d'ici glissée jusque chez l'autre : active ici, son miroir doit l'être là-bas, comme après un clic.
            // Un geste commencé sur ce miroir l'a déjà annoncé à l'appui.
            if (bouton == BOUTON_GAUCHE && !(boutons_sur_mes_fenetres & bit) && sur_ecran &&
                fenetre_active_deposee(point) && renvoi.appui_sur_mes_miroirs) {
                EvenementSouris annonce = { point.x, point.y, SOURIS_APPUI, bouton, 0 };
                renvoi.appui_sur_mes_miroirs(&annonce);
            }
            boutons_sur_mes_fenetres &= ~bit;
        }
    }
    noter_position(sur_l_autre || boutons_vers_l_autre != 0);
    // Chaque appui et relâchement gauche, avec ce qui l'a aiguillé : de quoi expliquer un glisser qui ne part plus
    if (bouton_repris == BOUTON_GAUCHE)
        tracer_clavier("%s gauche en (%ld,%ld) : écran de l'autre %d, mes fenêtres %d, geste vers l'autre %d, "
                       "boutons sur mes fenêtres %u, marque 0x%llx, %s", appui_repris ? "appui" : "relâchement", point.x, point.y,
                       sur_ecran, sur_mes_fenetres, geste_en_cours, boutons_sur_mes_fenetres,
                       (unsigned long long)info->dwExtraInfo,
                       retenu ? "retenu (parti vers l'autre seul)" : "laissé à ce poste");
    return retenu ? 1 : CallNextHookEx(NULL, code, message, parametre);
}

// Pour les traces : nom du raccourci du système que forme l'appui, ou NULL. Une touche de modification partie vers
// l'autre poste n'a pas atteint ce poste : Windows ne la voit pas enfoncée, d'où touches_vers_l_autre.
static const char *nom_raccourci_du_systeme(const KBDLLHOOKSTRUCT *info)
{
    if (info->flags & LLKHF_UP)
        return NULL;
    int alt = (info->flags & LLKHF_ALTDOWN) || touches_vers_l_autre[USAGE_ALT];
    int ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || touches_vers_l_autre[USAGE_CTRL_GAUCHE] ||
               touches_vers_l_autre[USAGE_CTRL_DROIT];
    if (alt && info->vkCode == VK_TAB)
        return "Alt+Tab";
    if (alt && info->vkCode == VK_ESCAPE)
        return "Alt+Échap";
    if (ctrl && info->vkCode == VK_ESCAPE)
        return "Ctrl+Échap";
    return NULL;
}

// Menu système d'un miroir, ouvert sur ce poste (Maj + clic droit sur son bouton de la barre des tâches)
static int menu_d_un_miroir_ouvert(void)
{
    GUITHREADINFO infos = { .cbSize = sizeof infos };
    return renvoi.est_un_miroir && GetGUIThreadInfo(0, &infos) && (infos.flags & GUI_INMENUMODE) &&
           infos.hwndMenuOwner && renvoi.est_un_miroir(infos.hwndMenuOwner);
}

static void signaler_raccourci_de_capture(const KBDLLHOOKSTRUCT *info);

static LRESULT CALLBACK crochet_clavier(int code, WPARAM message, LPARAM parametre)
{
    if (code != HC_ACTION)
        return CallNextHookEx(NULL, code, message, parametre);
    const KBDLLHOOKSTRUCT *info = (const KBDLLHOOKSTRUCT *)parametre;
    // Avant tout le reste : les appuis simulés par les rejeux comptent aussi parmi les touches enfoncées
    uint8_t verrouillage_bascule = nouvel_appui_de_verrouillage(info);
    signaler_raccourci_de_capture(info);
    if (info->dwExtraInfo == MARQUE_REJEU)
        return CallNextHookEx(NULL, code, message, parametre);
    // Frappe sans touche (code 0) simulée par un programme, sans doute pour obtenir le premier plan : vue au départ
    // d'un glisser depuis le fil d'Ariane de l'Explorateur. Ce n'est pas l'utilisateur d'ici qui reprend la main.
    if (info->vkCode == 0 && (info->flags & LLKHF_INJECTED))
        return CallNextHookEx(NULL, code, message, parametre);
    // Faux Ctrl d'un Alt Gr rejoué : sans lui, les programmes qui lisent eux-mêmes Ctrl et Alt, comme gvim, verraient
    // Alt seul
    if (info->scanCode == BALAYAGE_FAUX_CTRL &&
        GetTickCount64() - (ULONGLONG)InterlockedCompareExchange64(&instant_alt_gr_rejoue, 0, 0) < DELAI_FAUX_CTRL_MS)
        return CallNextHookEx(NULL, code, message, parametre);
    // Une frappe qui reprend la main s'applique ensuite, à la fenêtre redevenue active. Celle du clavier visuel cliqué
    // par l'autre poste n'est pas de l'utilisateur d'ici : elle va à la fenêtre active, sans rien reprendre.
    OrigineReprise origine = origine_clavier(info);
    if (!origine.simulee || !InterlockedCompareExchange(&clavier_visuel_mene_par_l_autre, 0, 0))
        reprendre_la_main(&origine);
    const char *raccourci = nom_raccourci_du_systeme(info);
    if (raccourci) {
        char active[256];
        decrire_fenetre_active(active, sizeof active);
        tracer_clavier("%s : %s ; fenêtre active : %s", raccourci,
                       !clavier_vers_l_autre  ? "clavier sur ce poste, laissé à Windows"
                       : sur_ecran_de_l_autre ? "envoyé à l'autre poste (souris sur ses écrans)"
                                              : "rendu à ce poste et rejoué",
                       active);
    }
    // Échap remis à un glisser que la frappe, partie à la fenêtre active, n'atteindrait pas : glisser miroir mené par
    // la souris d'ici, où qu'aille le clavier ; ou glisser d'ici reproduit chez l'autre, la souris revenue ici (sur
    // les écrans de l'autre, Échap part aussi vers lui, plus bas)
    if (info->vkCode == VK_ESCAPE && renvoi.echap_au_glisser_miroir) {
        int enfoncee = !(info->flags & LLKHF_UP);
        int au_miroir = 0, a_la_source = 0;
        if (enfoncee) {
            au_miroir = renvoi.echap_au_glisser_miroir(1);
            a_la_source = !au_miroir && !sur_ecran_de_l_autre && renvoi.glisser_d_ici_chez_l_autre &&
                          renvoi.glisser_d_ici_chez_l_autre() && remettre_echap_a_la_source(fenetre_appui_local, 1, 1);
            if (a_la_source && renvoi.abandon_sur_echap)
                renvoi.abandon_sur_echap();
        }
        if (enfoncee ? au_miroir || a_la_source : echap_remis_au_glisser) {
            if (enfoncee && !echap_remis_au_glisser)
                tracer_clavier(au_miroir ? "Échap remis au glisser miroir d'ici"
                                         : "Échap remis à la fenêtre source du glisser d'ici");
            if (!enfoncee) {
                renvoi.echap_au_glisser_miroir(0);
                remettre_echap_a_la_source(fenetre_appui_local, 0, echap_frappe_a_la_source);
            }
            echap_remis_au_glisser = enfoncee;
            echap_frappe_a_la_source = enfoncee && a_la_source;
            return 1;
        }
    }
    if (!clavier_vers_l_autre)
        return CallNextHookEx(NULL, code, message, parametre);
    // Lettre du clavier visuel, pour une fenêtre d'ici : l'autre poste ne ferait que la renvoyer, et Windows ferme
    // parfois ce clavier quand elle revient, comme frappée sur un vrai clavier. Le miroir actif d'une fenêtre de
    // l'autre la lui laisse. La souris partie du clavier visuel, un texte simulé vise de nouveau l'autre poste.
    POINT curseur;
    if (origine.simulee && clavier_visuel_clique_chez_l_autre && GetCursorPos(&curseur) &&
        point_sur_le_clavier_visuel(curseur) &&
        !(renvoi.est_un_miroir && renvoi.est_un_miroir(GetForegroundWindow())))
        return CallNextHookEx(NULL, code, message, parametre);
    // Touche de verrouillage : elle s'applique ici, pour que le voyant du clavier qui tape reste juste, et l'autre
    // poste aligne ses verrouillages sur ceux de ce poste
    if (renvoi.verrouillages && bit_de_verrouillage(info->vkCode)) {
        // L'état lu ne tient pas encore compte de cet appui
        if (verrouillage_bascule)
            renvoi.verrouillages(verrouillages_de_ce_poste() ^ verrouillage_bascule);
        return CallNextHookEx(NULL, code, message, parametre);
    }
    // Texte simulé sans touche : le code de balayage est le caractère. Le menu d'un miroir, lui, est ici.
    if (info->vkCode == VK_PACKET && renvoi.texte && (sur_ecran_de_l_autre || !menu_d_un_miroir_ouvert())) {
        if (!(info->flags & LLKHF_UP) && info->scanCode)
            renvoi.texte((uint16_t)info->scanCode);
        return 1;
    }
    // Faux Ctrl d'un Alt Gr de l'utilisateur : le poste qui rejoue Alt Gr fabrique lui-même le sien
    if (info->scanCode > 0xFF && info->vkCode != VK_PACKET)
        return 1;
    uint16_t usage = usage_usb_de_frappe(info);
    if (!usage || usage >= NB_USAGES)
        return CallNextHookEx(NULL, code, message, parametre);
    // Répétition automatique d'une touche enfoncée ici avant le départ du clavier (Maj tenue pendant que la souris
    // passe chez l'autre) : elle reste ici, sinon son relâchement partirait aussi et elle resterait enfoncée ici.
    // Le crochet voit l'appui avant que Windows l'applique : l'état lu est celui d'avant cet appui.
    if (!(info->flags & LLKHF_UP) && !touches_vers_l_autre[usage] && (GetAsyncKeyState((int)info->vkCode) & 0x8000))
        return CallNextHookEx(NULL, code, message, parametre);
    // Souris sur un miroir, l'utilisateur regarde ce poste : Windows + L ne verrouille que lui
    if (!(info->flags & LLKHF_UP) && usage == USAGE_L && renvoi.verrouiller_l_autre && sur_ecran_de_l_autre &&
        (touches_vers_l_autre[USAGE_WINDOWS_GAUCHE] || touches_vers_l_autre[USAGE_WINDOWS_DROITE])) {
        verrouiller_les_deux_postes();
        return CallNextHookEx(NULL, code, message, parametre);
    }
    if (sur_ecran_de_l_autre) {
        // Tout part vers l'autre poste, raccourcis du système compris. Seul le relâchement d'une touche enfoncée
        // avant l'arrivée de la souris reste ici, où est allé son appui.
        int enfoncee = !(info->flags & LLKHF_UP);
        if (!enfoncee && !touches_vers_l_autre[usage])
            return CallNextHookEx(NULL, code, message, parametre);
        envoyer_touche(usage, enfoncee);
        // Échap pendant un glisser d'ici reproduit chez l'autre : l'autre abandonne sa reproduction, et le glisser
        // d'origine, qui vit ici jusqu'au relâchement, doit le voir aussi (remettre_echap_a_la_source). Le
        // relâchement suit l'appui frappé ici, même si le glisser a fini entre les deux.
        if (usage == USAGE_ECHAP) {
            int remis = enfoncee ? renvoi.glisser_d_ici_chez_l_autre && renvoi.glisser_d_ici_chez_l_autre() &&
                                       remettre_echap_a_la_source(fenetre_appui_local, 1, 1)
                                 : echap_frappe_a_la_source &&
                                       remettre_echap_a_la_source(fenetre_appui_local, 0, 1);
            if (remis)
                tracer_clavier("Échap %s aussi remis à la source du glisser d'ici", enfoncee ? "enfoncé" : "relâché");
            echap_frappe_a_la_source = enfoncee && remis;
        }
        return 1;
    }
    // Le miroir actif attire le clavier, mais son menu est ici : Échap, les flèches et les lettres sont pour lui.
    // Une touche partie vers l'autre poste avant qu'il s'ouvre y finit.
    if (!touches_vers_l_autre[usage] && menu_d_un_miroir_ouvert())
        return CallNextHookEx(NULL, code, message, parametre);
    if (traiter_touche_windows(usage, !(info->flags & LLKHF_UP)))
        return 1;
    if (!(info->flags & LLKHF_UP) && raccourci_du_systeme(usage)) {
        rendre_le_clavier_pour_un_raccourci(usage);
        return 1;
    }
    EvenementTouche evenement = { usage, (info->flags & LLKHF_UP) ? 0 : 1 };
    // Touche enfoncée ici avant que le clavier parte (Alt d'un Alt+Tab vers un miroir, Ctrl d'un Ctrl+clic) : son
    // relâchement reste ici, sans quoi elle resterait enfoncée sur ce poste
    if (!evenement.enfoncee && !touches_vers_l_autre[usage])
        return CallNextHookEx(NULL, code, message, parametre);
    touches_vers_l_autre[usage] = evenement.enfoncee;
    renvoi.touche(&evenement);
    return 1;
}

#define MESSAGE_RELACHEMENT_LOCAL (WM_APP + 3)
#define MESSAGE_REDIRE_PASSAGE (WM_APP + 4)

// Dans le fil de l'interception. L'appui gauche reste non retenu : son relâchement atteindra aussi ce poste.
static void envoyer_relachement_local(void)
{
    uint32_t gauche = 1u << BOUTON_GAUCHE;
    if (!gauche_local_ici || (boutons_vers_l_autre & gauche))
        return;
    boutons_vers_l_autre |= gauche;
    gauche_local_ici = 0;
}

void envoyer_relachement_local_a_l_autre(void)
{
    if (fil_interception)
        PostThreadMessageW(identifiant_fil, MESSAGE_RELACHEMENT_LOCAL, 0, 0);
}

// Par le fil de l'interception, seul à lire et écrire sur_ecran_de_l_autre : l'annonce part dans l'ordre des passages
void redire_passage_a_l_autre(void)
{
    if (fil_interception)
        PostThreadMessageW(identifiant_fil, MESSAGE_REDIRE_PASSAGE, 0, 0);
}

void prevenir_du_raccourci_de_capture(HANDLE evenement)
{
    InterlockedExchangePointer(&raccourci_de_capture, evenement);
}

static void signaler_raccourci_de_capture(const KBDLLHOOKSTRUCT *info)
{
    HANDLE evenement = raccourci_de_capture;
    if (!evenement || (info->flags & LLKHF_UP))
        return;
    int windows = (GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000;
    if (info->vkCode == VK_SNAPSHOT || (info->vkCode == 'S' && windows && (GetAsyncKeyState(VK_SHIFT) & 0x8000)))
        SetEvent(evenement);
}

int gauche_d_ici_chez_l_autre(void)
{
    return InterlockedCompareExchange(&gauche_chez_l_autre, 0, 0) != 0;
}

static DWORD WINAPI boucle_interception(LPVOID parametre)
{
    (void)parametre;
    MSG msg;
    // Crée la file de messages du fil avant d'annoncer qu'il est prêt
    PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);
    verrouillages_enfonces = 0;
    HHOOK souris = SetWindowsHookExW(WH_MOUSE_LL, crochet_souris, GetModuleHandleW(NULL), 0);
    HHOOK clavier = SetWindowsHookExW(WH_KEYBOARD_LL, crochet_clavier, GetModuleHandleW(NULL), 0);
    // Suivi des fenêtres actives, pour le clavier qui suit un miroir activé ; reçu par la boucle de messages de ce fil
    HWINEVENTHOOK activations = NULL;
    if (renvoi.invisible_ici || renvoi.est_un_miroir) {
        activations = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, fenetre_activee, 0, 0,
                                      WINEVENT_OUTOFCONTEXT);
    }
    InterlockedExchange(&crochets_poses, souris && clavier);
    SetEvent(interception_prete);
    if (souris && clavier) {
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            if (msg.message == MESSAGE_RELACHEMENT_LOCAL && !msg.hwnd) {
                envoyer_relachement_local();
                continue;
            }
            if (msg.message == MESSAGE_REDIRE_PASSAGE && !msg.hwnd) {
                if (sur_ecran_de_l_autre && renvoi.passage) {
                    tracer_clavier("liaison rétablie : souris de ce poste toujours sur un écran de l'autre, passage "
                                   "annoncé de nouveau");
                    renvoi.passage(1);
                }
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        rendre_le_clavier("arrêt de l'interception");
    }
    if (souris)
        UnhookWindowsHookEx(souris);
    if (clavier)
        UnhookWindowsHookEx(clavier);
    if (activations)
        UnhookWinEvent(activations);
    return 0;
}

int demarrer_interception(const RenvoiEntrees *fonctions)
{
    if (fil_interception)
        return 1;
    renvoi = *fonctions;
    AcquireSRWLockExclusive(&verrou_rejeu);
    invisible_ici = renvoi.invisible_ici;
    InterlockedExchange(&autre_a_agi, 0);
    contexte_note = CONTEXTE_AUCUN;
    boutons_de_l_autre = boutons_interrompus = 0;
    nb_touches_interrompues = 0;
    ZeroMemory(touches_de_l_autre, sizeof touches_de_l_autre);
    ZeroMemory(touches_interrompues, sizeof touches_interrompues);
    ReleaseSRWLockExclusive(&verrou_rejeu);
    boutons_consommes = 0;
    boutons_vers_l_autre = boutons_sur_mes_fenetres = 0;
    clavier_visuel_clique_chez_l_autre = 0;
    gauche_annonce = 0;
    InterlockedExchange(&gauche_chez_l_autre, 0);
    InterlockedExchange(&souris_pretee, 0);
    gauche_local_ici = 0;
    boutons_retenus = 0;
    InterlockedExchange64(&instant_dernier_appui, 0);
    InterlockedExchange64(&instant_geste_sur_miroir, 0);
    clavier_vers_l_autre = souris_sur_l_autre = sur_ecran_de_l_autre = 0;
    ZeroMemory(touches_vers_l_autre, sizeof touches_vers_l_autre);
    interception_prete = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil_interception = CreateThread(NULL, 0, boucle_interception, NULL, 0, &identifiant_fil);
    if (!fil_interception || !interception_prete) {
        if (interception_prete)
            CloseHandle(interception_prete);
        interception_prete = NULL;
        return 0;
    }
    // Les crochets reçoivent les événements à la place des fenêtres : un fil qui les traite vite leur est réservé
    SetThreadPriority(fil_interception, THREAD_PRIORITY_HIGHEST);
    WaitForSingleObject(interception_prete, INFINITE);
    CloseHandle(interception_prete);
    interception_prete = NULL;
    if (!crochets_poses) {
        WaitForSingleObject(fil_interception, 2000);
        CloseHandle(fil_interception);
        fil_interception = NULL;
        return 0;
    }
    return 1;
}

void arreter_interception(void)
{
    if (!fil_interception)
        return;
    AcquireSRWLockExclusive(&verrou_rejeu);
    invisible_ici = NULL;
    InterlockedExchange(&souris_pretee, 0);
    InterlockedExchange(&autre_a_agi, 0);
    contexte_note = CONTEXTE_AUCUN;
    ReleaseSRWLockExclusive(&verrou_rejeu);
    PostThreadMessageW(identifiant_fil, WM_QUIT, 0, 0);
    WaitForSingleObject(fil_interception, 3000);
    CloseHandle(fil_interception);
    fil_interception = NULL;
}
