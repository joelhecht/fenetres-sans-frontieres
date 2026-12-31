// Texte que le clavier tactile de Windows insère sans frapper de touche (émojis, émoticônes) : les crochets clavier ne
// le voient pas, il va droit à la fenêtre active. Quand la souris d'ici est sur les écrans de l'autre poste et que son
// clavier y vise une fenêtre de l'autre, un champ de saisie invisible devient donc la fenêtre active d'ici : le texte
// qu'il reçoit part vers l'autre poste, et il est vidé.
//   - Il n'est actif que si le clavier tactile est affiché : la fenêtre active de l'utilisateur la perd (menus fermés).
//   - Il se place sur l'écran de la fenêtre active qu'il remplace : le clavier tactile suit celle-ci d'un écran à
//     l'autre.
//   - Cette fenêtre redevient active dès que l'une des conditions cesse.
//   - Si le clavier vise une fenêtre d'ici montrée chez l'autre, elle est déjà active et reçoit le texte elle-même.
// Les touches ne passent pas par lui : l'interception (entrees_windows.h) les retient.
#ifndef SAISIE_INVISIBLE_H
#define SAISIE_INVISIBLE_H

#include <windows.h>

// envoyer : appelée par le fil de la saisie, avec le texte à envoyer à l'autre poste, en unités UTF-16
int demarrer_saisie_invisible(void (*envoyer)(const WCHAR *texte, int nb_unites));
void arreter_saisie_invisible(void);

// Appelées par le fil de l'interception ; n'attendent pas.
// La souris d'ici arrive sur les écrans de l'autre poste (1) ou en repart (0). clavier_sur_mes_fenetres : le clavier y
// vise une fenêtre d'ici.
void noter_passage_pour_saisie(int sur_l_autre, int clavier_sur_mes_fenetres);
// Un appui de la souris d'ici vise une fenêtre de l'autre poste (1), ou une fenêtre d'ici qu'il montre (0)
void noter_appui_pour_saisie(int sur_fenetre_de_l_autre);

// 1 si la fenêtre est celle du champ invisible. Appelable depuis n'importe quel fil.
int est_fenetre_de_saisie(HWND fenetre);

// Pour les essais automatiques : le clavier tactile est supposé affiché (1) ou fermé (0) ; -1 : état réel
void supposer_clavier_tactile(int affiche);
// Pour les essais automatiques : insère le texte dans le champ comme le fait le clavier tactile. Renvoie 0 si le champ
// n'est pas la fenêtre active.
int simuler_insertion_de_texte(const WCHAR *texte);

#endif
