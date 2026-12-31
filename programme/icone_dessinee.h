// Icône du partage : carré arrondi de la couleur donnée, portant en blanc deux écrans et une fenêtre à cheval, et au
// besoin un point d'avertissement en haut à droite. Montrée par la zone de notification et les notifications.
#ifndef ICONE_DESSINEE_H
#define ICONE_DESSINEE_H

#include <windows.h>

#define COULEUR_EN_MARCHE RGB(30, 140, 60)

// À détruire par l'appelant ; NULL en cas d'échec
HICON creer_icone_etat(COLORREF couleur, int cote, int avertie);

// Images à fond transparent pour les entrées d'un menu ordinaire (MIIM_BITMAP). À détruire par l'appelant ; NULL en cas d'échec
// symbole : caractère de Segoe Fluent Icons et de Segoe MDL2 Assets
HBITMAP creer_image_symbole(WCHAR symbole, COLORREF couleur, int cote);
// La même image que creer_icone_etat
HBITMAP creer_image_etat(COLORREF couleur, int cote, int avertie);

#endif
