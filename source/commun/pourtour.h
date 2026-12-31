// Pourtour des images de fenêtre. Code portable.
#ifndef POURTOUR_H
#define POURTOUR_H

#include <stddef.h>
#include <stdint.h>

// Bande, le long des bords de l'image, où Windows place le liseré, les coins arrondis et l'amorce de l'ombre
#define LARGEUR_BANDE_POURTOUR 24
// Part de cette bande que le liseré occupe le long des bords, hors des coins
#define LARGEUR_LISERE_POURTOUR 4

// Renvoie 1 si la fenêtre gère elle-même sa transparence : un pixel non opaque hors du liseré et des coins (bulle
// d'aide qui apparaît en fondu, ombre dessinée dans une marge transparente, fond translucide). Pixels BGRA, lignes de
// haut en bas.
int transparence_propre(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas);

// Renvoie 1 si tout ce qui est hors du liseré et des coins est opaque ou simplement voilé : un fond translucide, comme
// la barre d'onglets de Windows Terminal, et non une marge transparente ou un trou
int seulement_voilee(const uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas);

// Windows livre les images de fenêtre avec un pourtour semi-transparent : liseré, coins arrondis, amorce de l'ombre.
// Le poste qui affiche la fenêtre dessine lui-même ce pourtour : l'image est rendue entièrement opaque, chaque pixel
// non opaque de la bande des bords prenant la couleur du pixel opaque le plus proche vers l'intérieur.
// Pixels BGRA à opacité prémultipliée, lignes de haut en bas.
void remplacer_pourtour(uint8_t *pixels, uint32_t largeur, uint32_t hauteur, size_t pas);

#endif
