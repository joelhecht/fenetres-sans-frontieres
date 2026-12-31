// Menu ouvert par un bouton du panneau, dans son style (dessin_panneau.h) : un vrai menu de Windows, dont seul l'aspect est
// dessiné ici. Le clavier et les lecteurs d'écran s'en servent comme des autres. En contraste élevé, Windows le dessine
// lui-même.
#ifndef MENU_DESSINE_H
#define MENU_DESSINE_H

#include <windows.h>

#include "dessin_panneau.h"

// Un seul menu à la fois. ou : le point de l'écran où il s'ouvrira, qui donne son échelle. Renvoie NULL s'il y en a déjà un.
HMENU commencer_menu(ThemePanneau theme, POINT ou);
// symbole : caractère de Segoe Fluent Icons et de Segoe MDL2 Assets, ou 0. drapeaux : 0, MF_GRAYED, ou MF_CHECKED, dit
// par les lecteurs d'écran
void ajouter_entree(HMENU menu, UINT commande, WCHAR symbole, const WCHAR *texte, UINT drapeaux);
// Montre le menu, puis le détruit. drapeaux et résultat : ceux de TrackPopupMenuEx.
int montrer_menu_dessine(HMENU menu, UINT drapeaux, POINT ou, HWND fenetre);
// À appeler par la procédure de cette fenêtre pour tout message. Renvoie 1 s'il était pour le menu, avec *resultat à rendre.
int message_du_menu(UINT message, LPARAM lparam, LRESULT *resultat);

#endif
