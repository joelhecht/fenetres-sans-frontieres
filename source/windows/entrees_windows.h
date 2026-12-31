// Souris et clavier entre les postes. Le poste d'affichage intercepte ce que l'utilisateur fait sur les miroirs ;
// le propriétaire des fenêtres le rejoue chez lui. Coordonnées en pixels physiques : le processus doit être
// en mode DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2.
#ifndef ENTREES_WINDOWS_H
#define ENTREES_WINDOWS_H

#include <windows.h>

#include "protocole.h"

// --- Rejeu des gestes de l'autre poste

// Rejoue l'action à la position donnée, sur le bureau de ce poste. Utilisable depuis n'importe quel fil.
// Contexte propre à ce poste (RenvoiEntrees.invisible_ici) : quand son utilisateur reprend la main après des gestes
// de l'autre poste, par un geste de souris ou de clavier, il retrouve son environnement comme si l'autre n'avait
// rien fait :
//   - ce que l'autre poste tient enfoncé est relâché, et ses gestes sont ignorés jusqu'à ce qu'il l'ait relâché lui
//     aussi ;
//   - si, au premier geste de l'autre poste, le curseur était sur un écran que l'utilisateur voit, sa place est
//     notée. À la reprise, le curseur y revient s'il est sur un écran que l'utilisateur ne voit pas, et alors
//     seulement le geste de souris est consommé ; si la fenêtre active est sur un tel écran, la dernière fenêtre
//     active encore présente sur un écran qu'il voit le redevient. Une frappe s'applique après ce retour.
// Une place illisible (bascule de bureau) vaut le milieu de l'écran principal. Un curseur sur un écran que
// l'utilisateur ne voit pas (sa souris sert l'autre poste) revient au milieu de l'écran principal quand l'autre poste
// cesse de s'en servir, mais n'est pas déplacé à la reprise de la main. Ce qui est noté va au journal.
void rejouer_souris(const EvenementSouris *evenement, int32_t x, int32_t y);

// Rejoue la touche par son code de balayage : c'est la disposition du clavier de ce poste qui s'applique.
// Une touche sans code de balayage connu est ignorée. Même contexte que rejouer_souris.
void rejouer_touche(const EvenementTouche *evenement);
// Simule un texte saisi chez l'autre poste sans frapper de touche, en unités UTF-16. Même contexte que rejouer_souris.
// Rend la main aussitôt : les unités partent une à une, espacées ; les touches rejouées ensuite partent après elles.
void rejouer_texte(const uint16_t *unites, int nombre);

// Windows prend Ctrl+Alt+Suppr pour lui sur le poste où on le frappe : l'autre poste frappe Ctrl+Alt+Fin à la place.
// Rejoué par rejouer_touche, son Fin ne part pas, et cette fonction est appelée à l'appui. Sans fonction donnée,
// Ctrl+Alt+Fin est rejoué tel quel.
void remplacer_ctrl_alt_fin(void (*demander_ctrl_alt_suppr)(void));

// L'autre poste cesse de se servir du curseur de ce poste, par exemple parce que sa souris quitte les écrans réels de
// ce poste : le curseur revient à la place notée pour le contexte, s'il y en a une, sauf si l'autre poste tient un
// bouton enfoncé. Le contexte reste, jusqu'à la reprise de la main par l'utilisateur de ce poste.
void rendre_le_curseur(void);

// Rejouent un geste de l'utilisateur de ce poste que l'autre poste lui renvoie, parce qu'il tombe sur un miroir :
// ce n'est pas un geste de l'autre poste, il ne change pas le contexte
void rejouer_souris_renvoyee(const EvenementSouris *evenement, int32_t x, int32_t y);
void rejouer_touche_renvoyee(const EvenementTouche *evenement);
void rejouer_texte_renvoye(const uint16_t *unites, int nombre);

// Simule sur ce poste un clic gauche à la place du curseur, sans le déplacer. L'autre poste n'en reçoit rien, même si
// l'utilisateur tient le bouton pour lui.
void cliquer_sur_place(DWORD duree_ms);

// Relâche les boutons et les touches que les rejeux ont laissés enfoncés
void relacher_entrees_rejouees(void);

// Aligne les verrouillages de ce poste (VERROUILLAGE_…) sur ceux de l'autre, dont le clavier vise maintenant ce poste :
// chaque verrouillage différent est basculé par un appui simulé. Utilisable depuis n'importe quel fil.
void aligner_verrouillages(uint8_t voulus);
// Verrouillages de ce poste (VERROUILLAGE_…), lus auprès de Windows. Utilisable depuis n'importe quel fil.
uint8_t verrouillages_de_ce_poste(void);

// Depuis le démarrage : reprises de la main qui ont interrompu un geste de l'autre poste, et gestes de l'autre poste
// ignorés ensuite, jusqu'à ce qu'il ait tout relâché
void compter_reprises(long *interrompus, long *ignores);
// Depuis le démarrage, pendant les déplacements et redimensionnements de fenêtres : déplacements de l'autre poste
// simulés aussitôt, retenus, puis simulés une fois la fenêtre bougée ou au bout du délai (entrees.c)
void compter_deplacements_retenus(long *aussitot, long *retenus, long *absorbes, long *au_delai);
// Durée de la simulation d'un déplacement de l'autre poste : moyenne récente, et la plus longue
void lire_durees_injection(double *recente_ms, double *max_ms);

// Produisent les mêmes événements, mais comme s'ils venaient de l'utilisateur de ce poste : l'interception les
// traite. Pour les essais automatiques. La position de la souris est celle de l'événement.
void simuler_souris(const EvenementSouris *evenement);
void simuler_touche(const EvenementTouche *evenement);
// Déplacement relatif, comme celui d'une vraie souris : il bute contre les bords du bureau, et l'accélération s'applique
void simuler_deplacement_relatif(int32_t dx, int32_t dy);

// Le miroir actif va disparaître ou se réduire : la fenêtre la plus en avant sur un écran que l'utilisateur voit devient
// active, ou le bureau s'il n'y en a pas. Laissé à lui-même, Windows peut choisir une fenêtre d'un écran virtuel, que
// l'autre poste ferait passer devant les siennes ; et un miroir réduit resterait actif, où les frappes d'ici se
// perdraient. Un miroir n'est retenu que si miroir_admis renvoie 1.
// À appeler avant, par le fil des miroirs : Windows ne laisse activer que le programme actif.
void remplacer_miroir_actif(int (*miroir_admis)(HWND miroir, void *contexte), void *contexte);
// Le miroir actif disparaît-il à cause d'un geste tout récent d'ici sur lui (sa croix, Alt + F4), et non parce que sa
// fenêtre est emmenée ailleurs, ou que l'autre poste s'en sert ?
int miroir_quitte_par_un_geste_d_ici(void);
void noter_geste_sur_miroir(void);  // geste que l'interception ne voit pas partir : fermeture par la barre des tâches
// Renvoie 1 si la souris de ce poste est sur un écran de l'autre, aucun bouton tenu
int souris_d_ici_chez_l_autre(void);

// --- Interception, sur le poste d'affichage

typedef struct {
    // Renvoie 1 si le point, sur le bureau de ce poste, montre une fenêtre de l'autre poste
    int (*sur_l_autre_poste)(POINT point);
    void (*souris)(const EvenementSouris *evenement);
    void (*touche)(const EvenementTouche *evenement);
    // La souris passe sur l'autre poste (1) ou en revient (0)
    void (*souris_sur_l_autre_poste)(int oui);
    // Renvoie 1 si la fenêtre réellement visible au point montre l'autre poste, et non une fenêtre de ce poste posée
    // devant. Sert aux appuis et à la molette ; si NULL, sur_l_autre_poste en tient lieu.
    int (*visible_de_l_autre_poste)(POINT point);
    // 1 : un appui sur un miroir ne l'atteint pas. Pour A et B sur un même poste, qui partagent l'état des boutons :
    // un appui laissé au miroir ferait ignorer par Windows celui que A rejoue.
    int retenir_appuis;
    // Renvoie 1 si le point est sur un écran de ce poste qui copie un écran réel de l'autre : l'utilisateur y
    // travaille sur l'autre poste. Peut être NULL.
    int (*sur_un_ecran_de_l_autre)(POINT point);
    // La souris arrive sur un tel écran (1) ou en repart (0). Appelée avant d'envoyer les événements qui suivent.
    // Peut être NULL.
    void (*passage)(int sur_l_autre);
    // Renvoie 1 si le point est sur un écran de ce poste que son utilisateur ne voit pas : un écran virtuel.
    // Si elle est donnée, ce poste garde son propre contexte : voir rejouer_souris. NULL quand les deux postes sont
    // sur la même machine : ils n'ont alors qu'un curseur.
    int (*invisible_ici)(POINT point);
    // Renvoie 1 si la fenêtre est le miroir d'une fenêtre de l'autre poste. Peut être NULL.
    int (*est_un_miroir)(HWND fenetre);
    // Un miroir est devenu actif sans clic (Alt+Tab, barre des tâches, réduction d'une autre fenêtre) : le clavier
    // part déjà vers l'autre poste, qui doit activer la fenêtre d'origine. Peut être NULL.
    void (*miroir_active)(HWND miroir);
    // Verrouillages de ce poste (VERROUILLAGE_…), que l'autre poste doit prendre : le clavier part vers lui, ou une
    // touche de verrouillage vient d'y être frappée. Elle s'applique aussi ici, pour que le voyant du clavier qui
    // tape reste juste, et ne part pas comme une touche. Peut être NULL : les touches de verrouillage partent alors
    // comme les autres.
    void (*verrouillages)(uint8_t verrouillages);
    // Windows + L frappé pendant que la souris est sur les écrans de l'autre poste : ce poste se verrouille (rien ne
    // peut l'en empêcher), l'autre doit se verrouiller aussi. Les relâchements de ce que le clavier tient chez l'autre sont
    // partis avant. Peut être NULL : seul ce poste se verrouille.
    void (*verrouiller_l_autre)(void);
    // Appui sur un miroir posé sur un écran de ce poste, parti vers l'autre poste : la cible de dépôt posée devant le
    // miroir l'a reçu sans s'activer, ce poste doit donc activer le miroir. Peut être NULL.
    void (*appui_sur_miroir)(POINT point);
    // Renvoie 1 si le point, sur un écran de ce poste qui copie un écran réel de l'autre, tombe dans la partie visible
    // d'un miroir d'une fenêtre de ce poste (zones envoyées par l'autre, zones_miroirs.h). Le geste y est alors pour
    // cette fenêtre, posée là sur l'écran virtuel, sous le curseur : il l'atteint directement. Peut être NULL.
    int (*sur_mes_fenetres_chez_l_autre)(POINT point);
    // Appui gauche de l'utilisateur de ce poste resté ici : la fenêtre sous le point est peut-être la source d'un
    // glisser de fichiers, dont l'image est à son échelle. Peut être NULL.
    void (*appui_local)(POINT point);
    // Un appui laissé à une fenêtre de ce poste, sur un écran de l'autre (sur_mes_fenetres_chez_l_autre), lui est
    // annoncé : il passe le miroir devant ses fenêtres et renvoie ici les frappes qui suivent. Le lâcher d'une fenêtre
    // active d'ici, glissée jusque sur un écran de l'autre, est annoncé de même. Peut être NULL.
    void (*appui_sur_mes_miroirs)(const EvenementSouris *evenement);
    // Appui gauche de l'utilisateur de ce poste (1), puis son relâchement (0) : entre les deux, la souris de l'autre
    // poste lui est empruntée (preter_la_souris chez l'autre). Le relâchement est annoncé après lui-même, mais avant
    // que Windows le traite ici. Renvoie 1 au relâchement si un glisser miroir d'ici va être déposé : le clavier
    // revient alors ici. Peut être NULL.
    int (*emprunt)(int debut);
    // 1 si un glisser commencé ici, mené par la souris d'ici, est reproduit par l'autre poste où elle est passée :
    // Échap, envoyé à l'autre, est aussi posté ici à la fenêtre de l'appui qui l'a commencé, pour abandonner les deux.
    // Peut être NULL.
    int (*glisser_d_ici_chez_l_autre)(void);
    // Appui (1) ou relâchement (0) d'Échap par l'utilisateur d'ici : renvoie 1 s'il a été remis à un glisser miroir
    // mené par la souris d'ici ; la frappe est alors retenue, relâchement compris. Peut être NULL.
    int (*echap_au_glisser_miroir)(int enfoncee);
    // Échap posté à la source d'un glisser d'ici reproduit chez l'autre, la souris revenue ici : l'autre abandonne sa
    // reproduction sans attendre le relâchement. Peut être NULL.
    void (*abandon_sur_echap)(void);
    // Texte simulé sans touche par un programme d'ici (VK_PACKET), une unité UTF-16 à la fois, quand le clavier vise
    // l'autre poste. Peut être NULL : ce texte reste sur ce poste.
    void (*texte)(uint16_t unite);
} RenvoiEntrees;

// La souris de ce poste est prêtée à l'autre (1), qui tient un appui gauche, ou lui est rendue (0). Prêtée, les
// gestes de son utilisateur sont ignorés, sauf les relâchements : un bouton déjà enfoncé ne reste pas coincé. Rendue,
// le curseur revient où il était au début du prêt s'il a bougé et si rendre_sa_place vaut 1. Appelable depuis
// n'importe quel fil.
void preter_la_souris(int pretee, int rendre_sa_place);
// Gestes de l'utilisateur de ce poste ignorés pendant un prêt, depuis le démarrage
long gestes_ignores_pendant_emprunt(void);
// 1 pendant un prêt. Appelable depuis n'importe quel fil.
int souris_pretee_a_l_autre(void);
// 1 si le dernier à avoir mené le curseur d'ici est l'autre poste (geste rejoué, action à sa demande), jusqu'à ce que
// l'utilisateur d'ici reprenne la main. Appelable depuis n'importe quel fil.
int curseur_mene_par_l_autre(void);
// Échap a abandonné chez l'autre poste la reproduction d'un glisser d'ici : il est posté (appui et relâchement) à la
// source de ce glisser, la fenêtre du dernier appui gauche resté ici, ou de celui de l'autre poste rejoué ici si
// appui_de_l_autre vaut 1. Appelable depuis n'importe quel fil.
void poster_echap_a_la_source(int appui_de_l_autre);
// La souris de l'autre poste a appuyé sur un miroir, chez lui : le miroir sera activé ici par ce clic, qui active déjà
// la fenêtre d'origine là-bas ; inutile de lui demander de l'activer. Appelable depuis n'importe quel fil.
void noter_appui_de_l_autre_sur_miroir(void);

// L'appui gauche de l'utilisateur d'ici est parti vers l'autre poste (sur un miroir ou sur ses écrans) et il est encore
// tenu. Passe à 0 avant l'annonce du relâchement (RenvoiEntrees.emprunt). Appelable depuis n'importe quel fil.
int gauche_d_ici_chez_l_autre(void);

// Un glisser commencé ici, appui gauche resté sur ce poste, est reproduit par l'autre poste, sous sa souris passée sur
// lui : le relâchement de l'appui lui sera aussi envoyé, pour finir son glisser, et atteindra encore ce poste, pour
// finir celui d'ici. Sans effet si l'appui n'est plus tenu ici. Appelable depuis n'importe quel fil ; n'attend pas.
void envoyer_relachement_local_a_l_autre(void);

// Liaison rétablie : si la souris d'ici est sur un écran de l'autre poste, son passage lui est annoncé de nouveau.
// L'annonce faite pendant la coupure a pu se perdre, et l'autre poste, lui, a oublié ce passage à la coupure.
// Appelable depuis n'importe quel fil ; n'attend pas.
void redire_passage_a_l_autre(void);

// Évènement signalé à chaque appui sur Impr. écran ou Windows+Maj+S, frappé ici ou rejoué. NULL : plus de signal.
void prevenir_du_raccourci_de_capture(HANDLE evenement);

// Les fonctions de renvoi sont appelées par un fil propre à l'interception : elles doivent rendre la main vite,
// sans quoi Windows retire les crochets.
// Un appui sur une fenêtre de l'autre poste lui est envoyé, et tout le geste le suit jusqu'au relâchement,
// même hors de la fenêtre. Le clavier part vers l'autre poste après un clic sur l'une de ses fenêtres, et revient
// à ce poste après un clic ailleurs. Ce qui part vers l'autre poste n'atteint pas ce poste ; les déplacements de la
// souris, eux, l'atteignent toujours.
// Sur un écran qui copie un écran réel de l'autre poste, tout ce que fait la souris part vers l'autre poste, et
// le clavier la suit sans attendre de clic, raccourcis du système compris : c'est le bureau de l'autre poste que
// l'utilisateur regarde. Le clavier revient quand la souris quitte ces écrans.
// Le clavier suit aussi la fenêtre active : il part vers l'autre poste quand un miroir devient actif, de quelque
// façon que ce soit, et revient quand une fenêtre de ce poste le devient. Le relâchement d'une touche va toujours
// où est allé son appui.
// Renvoie 0 si les crochets n'ont pas pu être posés.
int demarrer_interception(const RenvoiEntrees *renvoi);

// Relâche sur l'autre poste les touches qui y sont enfoncées, puis retire les crochets
void arreter_interception(void);

// Écrit les traces de l'interception rangées depuis le dernier appel : chaque changement de destination du clavier,
// avec sa cause, et chaque raccourci du système (Alt+Tab, Alt+Échap, Ctrl+Échap) avec la décision prise et la fenêtre
// active. L'interception ne les écrit pas elle-même : elle ne doit jamais attendre. À appeler souvent, par le fil
// principal.
void vider_traces_clavier(void);

// Active la fenêtre d'un autre programme, alors que ce processus n'est pas au premier plan (verrou du premier plan
// de Windows) ; la rétablit si elle est réduite. Peut attendre la fenêtre au premier plan : à appeler depuis un fil
// qui peut se le permettre.
void activer_fenetre(HWND fenetre);

// L'autre poste vient d'agir ici autrement que par un geste rejoué (activation d'une fenêtre à sa demande) : le
// contexte de l'utilisateur de ce poste est noté, pour être restauré quand il reprendra la main
void signaler_action_de_l_autre(void);

#endif
