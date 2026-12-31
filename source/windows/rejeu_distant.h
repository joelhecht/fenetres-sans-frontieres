// Gestes de l'autre poste reçus par celui-ci. Appelées par le seul fil de réception, contenu tel que reçu, dans le
// repère de l'autre poste.
//   - Geste fait sur le miroir d'une fenêtre de ce poste : rejoué sur elle, sur un écran virtuel.
//   - Souris de l'autre passée sur les écrans réels de ce poste (MESSAGE_PASSAGE_SOURIS) : l'autre a décidé, d'après
//     les zones des miroirs que ce poste lui envoie (MESSAGE_ZONES_MIROIRS). Ce qu'il envoie tombe sur les fenêtres
//     d'ici et y est rejoué ; ses appuis sur les miroirs restent chez lui, et ne sont qu'annoncés
//     (MESSAGE_APPUI_SUR_MIROIR). Le clavier suit le dernier clic (aiguillage_clavier.h).
//   - Touche renvoyée : frappe de l'utilisateur de ce poste, que l'autre lui renvoie parce que son clavier vise une
//     fenêtre de ce poste.
#ifndef REJEU_DISTANT_H
#define REJEU_DISTANT_H

#include <windows.h>

#include <stdint.h>

// Fenêtre (de premier niveau) du dernier appui fait ici, rejoué pour l'autre poste ou de l'utilisateur d'ici (noté
// par noter_appui_local), NULL avant le premier. Appelables depuis n'importe quel fil.
HWND fenetre_du_dernier_appui(void);
void noter_appui_local(POINT point);

void recevoir_souris(const uint8_t *contenu, uint32_t longueur);
// renvoye : frappe de l'utilisateur de ce poste, que l'autre lui renvoie
void recevoir_touche(const uint8_t *contenu, uint32_t longueur, int renvoye);
// Texte saisi sans touche (MESSAGE_TEXTE) : il va où iraient les touches
void recevoir_texte(const uint8_t *contenu, uint32_t longueur, int renvoye);
void recevoir_passage_souris(const uint8_t *contenu, uint32_t longueur);
void recevoir_appui_sur_miroir(const uint8_t *contenu, uint32_t longueur);
// Appui gauche de l'autre poste, qui emprunte la souris d'ici, puis son relâchement, qui la rend
// (MESSAGE_EMPRUNT_SOURIS, preter_la_souris)
void recevoir_emprunt_souris(const uint8_t *contenu, uint32_t longueur);
// Zones des miroirs de l'autre poste, qui montrent les fenêtres de ce poste : voir zones_miroirs.h
void recevoir_zones_miroirs(const uint8_t *contenu, uint32_t longueur);
// La liaison est coupée : la souris d'ici n'est plus empruntée, ce que l'autre poste tenait enfoncé ici est relâché,
// sa souris quitte les écrans réels de ce poste, le curseur est rendu et ses zones sont oubliées
void oublier_gestes_de_l_autre(void);
// 1 si la souris de l'autre poste est sur les écrans réels de ce poste
int souris_de_l_autre_ici(void);
// Commande faite sur le miroir d'une fenêtre de ce poste (CommandeFenetre), appliquée à la fenêtre d'origine
void recevoir_commande_fenetre(const uint8_t *contenu, uint32_t longueur);
// Élément choisi par l'autre poste dans la liste du bouton d'une fenêtre d'ici : ouvert ici, sur l'écran qui reproduit le
// sien
void recevoir_choix_liste(const uint8_t *contenu, uint32_t longueur);

#endif
