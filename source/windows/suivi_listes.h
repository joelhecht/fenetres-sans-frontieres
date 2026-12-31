// Listes des boutons (liste_bouton.h) des fenêtres montrées à l'autre poste, relevées par un fil à part : une icône ou
// un nom de fichier peuvent faire attendre Windows longtemps.
#ifndef SUIVI_LISTES_H
#define SUIVI_LISTES_H

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

int demarrer_listes_boutons(void);
void arreter_listes_boutons(void);
// Message à envoyer si la liste de la fenêtre n'est plus celle qui porte *numero (0 : aucune envoyée). Renvoie sa
// taille et change *numero ; *message est à libérer. Renvoie 0 s'il n'y a rien de nouveau.
// La demande vaut suivi : la liste est surveillée tant qu'on la redemande. Appelable depuis n'importe quel fil, sans
// attente.
size_t prendre_liste_bouton(HWND fenetre, uint32_t *numero, uint8_t **message);
// Empreinte (liste_bouton_windows.h) de l'élément de ce rang dans la liste numero de la fenêtre ; 0 si cette liste
// n'est plus la dernière, ou si rien ne s'ouvre à ce rang. Appelable depuis n'importe quel fil, sans attente.
uint64_t element_de_la_liste(HWND fenetre, uint32_t numero, uint32_t rang);

#endif
