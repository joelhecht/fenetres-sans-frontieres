#include "poste.h"

#include "rejeu_distant.h"

#include "afficher_fenetres.h"
#include "aiguillage_clavier.h"
#include "entrees_windows.h"
#include "fenetres_windows.h"
#include "glisser.h"
#include "glisser_windows.h"
#include "liste_bouton.h"
#include "montrer_fenetres.h"
#include "ouverture_element.h"
#include "saisie_invisible.h"
#include "suivi_listes.h"
#include "zones_miroirs.h"

#include <stdlib.h>

// La souris de l'autre poste est sur les écrans réels de ce poste : ses écrans virtuels les reproduisent,
// à la même place
static volatile LONG souris_de_l_autre_sur_ecrans_reels = 0;
// Fenêtre du dernier appui gauche fait ici : rejoué pour l'autre poste, ou de l'utilisateur d'ici
static HWND volatile fenetre_dernier_appui = NULL;

HWND fenetre_du_dernier_appui(void)
{
    return (HWND)InterlockedCompareExchangePointer((PVOID volatile *)&fenetre_dernier_appui, NULL, NULL);
}

void noter_appui_local(POINT point)
{
    InterlockedExchangePointer((PVOID volatile *)&fenetre_dernier_appui, fenetre_sous_le_point(point));
}

// Rejoue l'action à cette place
static void rejouer_souris_ici(const EvenementSouris *souris, Position place)
{
    Compteurs *c = &poste.compteurs;
    if (souris->action == SOURIS_RELACHEMENT && souris->bouton == BOUTON_GAUCHE)
        noter_relachement_de_l_autre();
    rejouer_souris(souris, place.x, place.y);
    noter_curseur_rejoue(place.x, place.y);
    InterlockedIncrement(&c->souris_rejouees);
    if (souris->action == SOURIS_APPUI) {
        if (poste.appui_rejoue)
            poste.appui_rejoue(place.x, place.y);
        POINT point = { place.x, place.y };
        char nom[256];
        HWND fenetre = fenetre_sous_le_point(point);
        InterlockedExchangePointer((PVOID volatile *)&fenetre_dernier_appui, fenetre);
        nommer_fenetre((uint64_t)(uintptr_t)fenetre, nom, sizeof nom);
        printf("Appui rejoué en (%ld,%ld), sur : %s\n", (long)place.x, (long)place.y, nom);
    }
    if (souris->action == SOURIS_MOLETTE)
        InterlockedIncrement(&c->molettes_rejouees);
}

// Geste fait sur le miroir d'une fenêtre de ce poste : rejoué sur elle, sur un écran virtuel
static void rejouer_sur_mes_fenetres(const EvenementSouris *souris)
{
    // Le suivant remettra le curseur à sa place : chaque geste porte sa position
    if (souris->action == SOURIS_DEPLACEMENT && depot_de_l_autre_imminent())
        return;
    const Positions *pos = positions();
    Position voulue = { souris->x, souris->y };
    rejouer_souris_ici(souris, ramener_dans_zones(voulue, pos->zones_virtuelles, pos->nb_virtuels));
}

// Le champ de saisie invisible n'en est pas une, même sur un écran virtuel : un texte renvoyé ici y repartirait
static int fenetre_active_montree_a_l_autre(void)
{
    HWND active = GetForegroundWindow();
    return active && !est_fenetre_de_saisie(active) && fenetre_sur_un_ecran_virtuel(GetAncestor(active, GA_ROOT));
}

static void rejouer_touche_recue(const EvenementTouche *touche, int renvoye)
{
    Compteurs *c = &poste.compteurs;
    // Une frappe sur un miroir ne doit atteindre qu'une fenêtre que l'autre poste montre : celle au premier plan de
    // ce poste peut être ailleurs, par exemple si son utilisateur vient d'en activer une. Les relâchements passent
    // toujours, pour qu'aucune touche ne reste enfoncée.
    if (touche->enfoncee && !fenetre_active_montree_a_l_autre()) {
        InterlockedIncrement(&c->touches_hors_ecrans_virtuels);
        return;
    }
    if (renvoye)
        rejouer_touche_renvoyee(touche);
    else
        rejouer_touche(touche);
    InterlockedIncrement(&c->touches_rejouees);
    if (touche->enfoncee) {
        char nom[256];
        nommer_fenetre((uint64_t)(uintptr_t)GetForegroundWindow(), nom, sizeof nom);
        // Sans dire laquelle : le journal ne garde pas ce que l'utilisateur tape
        printf("Touche rejouée%s, fenêtre active : %s\n", renvoye ? " (renvoyée)" : "", nom);
    }
}

// --- Souris de l'autre poste passée sur les écrans réels de ce poste : ses écrans virtuels les reproduisent.
// Comme pour l'interception (entrees_windows.h), tout un geste suit son appui, le clavier suit le dernier clic, et
// le relâchement d'une touche va où est allé son appui. État lu et écrit par le seul fil de réception.

static int clavier_renvoye = 0;
// Les touches de l'autre vont vers lui tant que son clavier vise une de ses fenêtres, sauf ses raccourcis du
// système : son utilisateur regarde les écrans de ce poste (aiguillage_clavier.h)
static AiguillageClavier aiguillage;

// L'autre poste a décidé, d'après les zones des miroirs : le geste est pour les fenêtres d'ici
static void decider_souris(const EvenementSouris *souris)
{
    if (souris->action == SOURIS_APPUI) {
        clavier_renvoye = 0;
        // Les zones de l'autre étaient en retard sur un miroir qui vient d'apparaître ou de passer devant : le clic
        // tombe sur le miroir, que Windows active
        POINT point = { souris->x, souris->y };
        if (point_sur_un_miroir(point)) {
            InterlockedIncrement(&poste.compteurs.appuis_recus_sur_un_miroir);
            printf("Appui de l'autre poste reçu sur un miroir en (%ld,%ld) : ses zones n'étaient pas à jour\n",
                   point.x, point.y);
        }
    }
    Position voulue = { souris->x, souris->y };
    const Positions *pos = positions();
    rejouer_souris_ici(souris, ramener_dans_zones(voulue, pos->zones_reelles, pos->nb_reels));
}

static void decider_touche(const EvenementTouche *touche)
{
    ActionTouche actions[MAX_ACTIONS_TOUCHE];
    int n = aiguiller_touche(&aiguillage, &clavier_renvoye, touche->usage, touche->enfoncee, actions);
    for (int i = 0; i < n; i++) {
        EvenementTouche action = { actions[i].usage, actions[i].enfoncee };
        if (actions[i].destination == TOUCHE_RENVOYEE) {
            uint8_t message[TAILLE_TOUCHE];
            ecrire_touche(&action, message, sizeof message);
            envoyer_message(poste.liaison, MESSAGE_TOUCHE_RENVOYEE, message, TAILLE_TOUCHE);
        } else {
            rejouer_touche(&action);
            InterlockedIncrement(&poste.compteurs.touches_rejouees);
        }
    }
}

// --- Réception

void recevoir_souris(const uint8_t *contenu, uint32_t longueur)
{
    EvenementSouris souris;
    if (!lire_souris(contenu, longueur, &souris)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    const Positions *pos = positions();
    souris.x += pos->decalage_x;
    souris.y += pos->decalage_y;
    if (InterlockedCompareExchange(&souris_de_l_autre_sur_ecrans_reels, 0, 0))
        decider_souris(&souris);
    else
        rejouer_sur_mes_fenetres(&souris);
}

void recevoir_appui_sur_miroir(const uint8_t *contenu, uint32_t longueur)
{
    EvenementSouris souris;
    if (!lire_souris(contenu, longueur, &souris) || souris.action != SOURIS_APPUI) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    if (!InterlockedCompareExchange(&souris_de_l_autre_sur_ecrans_reels, 0, 0))
        return;
    const Positions *pos = positions();
    POINT point = { souris.x + pos->decalage_x, souris.y + pos->decalage_y };
    // Les frappes qui suivent visent la fenêtre de l'autre, qu'il vient de cliquer chez lui
    clavier_renvoye = 1;
    InterlockedIncrement(&poste.compteurs.appuis_sur_miroir_recus);
    // Comme sous un clic de l'utilisateur de ce poste, le miroir est activé ici : il passe devant les fenêtres d'ici,
    // et le clavier de ce poste le suit, vers la fenêtre de l'autre
    noter_appui_de_l_autre_sur_miroir();
    demander_activation_miroir(point);
    printf("Appui de l'autre poste sur le miroir d'une de ses fenêtres en (%ld,%ld), resté chez lui\n", point.x,
           point.y);
}

void recevoir_zones_miroirs(const uint8_t *contenu, uint32_t longueur)
{
    static Zone zones[MAX_ZONES_MIROIRS];
    uint32_t nb;
    if (!lire_zones_miroirs(contenu, longueur, zones, &nb)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    const Positions *pos = positions();
    ranger_zones_recues(zones, nb, pos->decalage_x, pos->decalage_y);
    InterlockedIncrement(&poste.compteurs.zones_recues);
}

void recevoir_touche(const uint8_t *contenu, uint32_t longueur, int renvoye)
{
    EvenementTouche touche;
    if (!lire_touche(contenu, longueur, &touche)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    if (!renvoye && InterlockedCompareExchange(&souris_de_l_autre_sur_ecrans_reels, 0, 0))
        decider_touche(&touche);
    else
        rejouer_touche_recue(&touche, renvoye);
}

void recevoir_texte(const uint8_t *contenu, uint32_t longueur, int renvoye)
{
    uint16_t unites[MAX_UNITES_TEXTE];
    int nombre;
    if (!lire_texte_saisi(contenu, longueur, unites, &nombre)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    if (!renvoye && InterlockedCompareExchange(&souris_de_l_autre_sur_ecrans_reels, 0, 0)) {
        if (clavier_renvoye) {
            envoyer_message(poste.liaison, MESSAGE_TEXTE_RENVOYE, contenu, longueur);
            return;
        }
    } else if (!fenetre_active_montree_a_l_autre()) {
        InterlockedIncrement(&poste.compteurs.touches_hors_ecrans_virtuels);
        return;
    }
    if (renvoye)
        rejouer_texte_renvoye(unites, nombre);
    else
        rejouer_texte(unites, nombre);
    InterlockedIncrement(&poste.compteurs.textes_rejoues);
    // Sans le texte lui-même : le journal ne garde pas ce que l'utilisateur écrit
    char nom[256];
    nommer_fenetre((uint64_t)(uintptr_t)GetForegroundWindow(), nom, sizeof nom);
    printf("Texte sans touche rejoué%s, %d unité(s), fenêtre active : %s\n", renvoye ? " (renvoyé)" : "", nombre, nom);
}

static DWORD WINAPI activer_en_fond(LPVOID fenetre)
{
    activer_fenetre((HWND)fenetre);
    return 0;
}

void recevoir_commande_fenetre(const uint8_t *contenu, uint32_t longueur)
{
    uint64_t identifiant;
    uint8_t commande;
    // Seule une fenêtre que ce poste montre à l'autre peut être visée
    if (!lire_commande_fenetre(contenu, longueur, &identifiant, &commande) || !fenetre_montree(identifiant) ||
        !IsWindow((HWND)(uintptr_t)identifiant)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    HWND fenetre = (HWND)(uintptr_t)identifiant;
    char nom[256];
    nommer_fenetre(identifiant, nom, sizeof nom);
    static const char *const NOMS[NB_COMMANDES_FENETRE] = { "activer", "réduire", "rétablir", "fermer", "agrandir",
                                                            "remettre à sa taille" };
    printf("Commande de l'autre poste : %s %s\n", NOMS[commande], nom);
    // Comme un geste de l'autre : le contexte de l'utilisateur d'ici sera restauré quand il reprendra la main
    signaler_action_de_l_autre();
    if (commande == COMMANDE_ACTIVER) {
        // Le rattachement au fil de la fenêtre au premier plan peut attendre : pas dans le fil de réception
        HANDLE fil = CreateThread(NULL, 0, activer_en_fond, fenetre, 0, NULL);
        if (fil)
            CloseHandle(fil);
        return;
    }
    // Déjà rétablie par l'activation qui accompagne la commande : agrandie, elle perdrait sa taille
    if (commande == COMMANDE_RETABLIR && IsZoomed(fenetre) && !IsIconic(fenetre))
        return;
    // Comme si l'utilisateur le demandait à la fenêtre : elle peut refuser, ou demander d'enregistrer avant de fermer
    WPARAM systeme = commande == COMMANDE_REDUIRE    ? SC_MINIMIZE
                     : commande == COMMANDE_FERMER   ? SC_CLOSE
                     : commande == COMMANDE_AGRANDIR ? SC_MAXIMIZE
                                                     : SC_RESTORE;
    PostMessageW(fenetre, WM_SYSCOMMAND, systeme, 0);
}

typedef struct {
    HWND fenetre;
    uint64_t empreinte;
    POINT point;
} Ouverture;

static DWORD WINAPI ouvrir_en_fond(LPVOID parametre)
{
    Ouverture *o = parametre;
    HRESULT hr = demander_ouverture_element(o->fenetre, o->empreinte, o->point);
    if (FAILED(hr))
        printf("Élément choisi par l'autre poste : pas ouvert (0x%08lx)\n", (unsigned long)hr);
    free(o);
    return 0;
}

void recevoir_choix_liste(const uint8_t *contenu, uint32_t longueur)
{
    ChoixListe choix;
    if (!lire_choix_liste(contenu, longueur, &choix) || !fenetre_montree(choix.identifiant)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    HWND fenetre = (HWND)(uintptr_t)choix.identifiant;
    uint64_t empreinte = element_de_la_liste(fenetre, choix.numero, choix.rang);
    printf("Élément choisi par l'autre poste : liste n° %u, rang %u%s\n", choix.numero, choix.rang,
           empreinte ? "" : " ; refusé, cette liste a changé depuis");
    Ouverture *o = empreinte ? malloc(sizeof *o) : NULL;
    if (!o)
        return;
    const Positions *pos = positions();
    *o = (Ouverture){ fenetre, empreinte,
                      { (LONG)((int64_t)choix.x + pos->decalage_x), (LONG)((int64_t)choix.y + pos->decalage_y) } };
    signaler_action_de_l_autre();
    // L'Explorateur peut faire attendre : pas dans le fil de réception
    HANDLE fil = CreateThread(NULL, 0, ouvrir_en_fond, o, 0, NULL);
    if (fil)
        CloseHandle(fil);
    else
        free(o);
}

// Souris de l'autre sur les écrans réels d'ici au début de l'emprunt en cours : il menait alors déjà ce curseur
static volatile LONG emprunt_sur_ecrans_reels = 0;

void recevoir_emprunt_souris(const uint8_t *contenu, uint32_t longueur)
{
    if (longueur != TAILLE_EMPRUNT_SOURIS || contenu[0] > 1) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    int sur_ecrans = InterlockedCompareExchange(&souris_de_l_autre_sur_ecrans_reels, 0, 0) != 0;
    if (contenu[0]) {
        InterlockedIncrement(&poste.compteurs.emprunts_recus);
        InterlockedExchange(&emprunt_sur_ecrans_reels, sur_ecrans);
        preter_la_souris(1, 0);
    } else {
        finir_glisser_mene_par_l_autre();
        // Le curseur revient à sa place seulement si l'emprunt l'a déplacé sans que la souris de l'autre l'y mène
        int rendre_sa_place = !InterlockedExchange(&emprunt_sur_ecrans_reels, 0) && !sur_ecrans;
        // Relâchement d'un glisser déposé sur une fenêtre d'ici : le curseur ramené à sa place en ferait sortir le
        // glisser juste avant le dépôt, qui serait perdu. Il reste là où la souris de l'autre le mène.
        if (rendre_sa_place && glisser_de_l_autre_pas_fini()) {
            rendre_sa_place = 0;
            printf("Souris rendue par l'autre poste pendant la fin de son glisser : curseur laissé sur la cible\n");
        }
        preter_la_souris(0, rendre_sa_place);
    }
}

void oublier_gestes_de_l_autre(void)
{
    preter_la_souris(0, 0);
    relacher_entrees_rejouees();
    ranger_zones_recues(NULL, 0, 0, 0);
    if (InterlockedExchange(&souris_de_l_autre_sur_ecrans_reels, 0))
        printf("La souris de l'autre poste quitte les écrans réels de ce poste (liaison coupée)\n");
    rendre_le_curseur();
}

int souris_de_l_autre_ici(void)
{
    return InterlockedCompareExchange(&souris_de_l_autre_sur_ecrans_reels, 0, 0) != 0;
}

void recevoir_passage_souris(const uint8_t *contenu, uint32_t longueur)
{
    int sur_ecrans_reels, clavier_sur_ses_fenetres;
    if (!lire_passage_souris(contenu, longueur, &sur_ecrans_reels, &clavier_sur_ses_fenetres)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    // Son utilisateur regarde maintenant ce poste : sa frappe vise la fenêtre active d'ici, sauf si c'est une de ses
    // propres fenêtres, montrée ici, qui est active chez lui ; un clic ensuite décide à nouveau
    if (sur_ecrans_reels)
        clavier_renvoye = clavier_sur_ses_fenetres;
    InterlockedExchange(&souris_de_l_autre_sur_ecrans_reels, sur_ecrans_reels);
    SYSTEMTIME t;
    GetLocalTime(&t);
    POINT curseur = { 0, 0 };
    GetCursorPos(&curseur);
    printf("[%02u:%02u:%02u.%03u] La souris de l'autre poste %s les écrans réels de ce poste ; curseur d'ici en (%ld,%ld)\n",
           t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, sur_ecrans_reels ? "arrive sur" : "quitte", curseur.x,
           curseur.y);
    // Le curseur n'y reste pas, au bord de l'écran, là où l'autre l'a laissé
    if (!sur_ecrans_reels)
        rendre_le_curseur();
}
