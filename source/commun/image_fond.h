// Image entière d'un élément glissé (faite par le Shell), posée derrière l'image capturée d'un glisser quand le haut de
// l'écran coupe celle-ci. Points sur 32 bits, de haut en bas, couleurs multipliées par l'opacité.
#ifndef IMAGE_FOND_H
#define IMAGE_FOND_H

#include <stdint.h>

typedef struct {
    uint8_t *points;
    int largeur, hauteur;
} ImageFond;

// Depuis une image au format de « DragImageBits » (en-tête de 24 octets, lignes de bas en haut, opacité atténuée à
// 191/255 par l'aide de Windows) : atténuation défaite, recadrée sur ses points visibles. Renvoie 0 sans image.
int preparer_image_fond(const uint8_t *bits, uint32_t taille, ImageFond *fond);
void liberer_image_fond(ImageFond *fond);

// Complète une capture coupée par le haut, déjà à l'échelle du fond ; celui-ci ne remplit que ce qui y est transparent.
// Calé sur la capture : milieu en largeur ; en hauteur, sur le bas de l'élément s'il s'y voit. Sinon, il finit au bas
// du texte du dépôt (capture plus large que le fond), ou depassement_signe points au-dessus du bas du signe.
// Points à libérer par free ; NULL si rien ne manque. La capture est en bas, au milieu de la nouvelle image.
uint8_t *completer_avec_fond(const uint8_t *capture, int largeur, int hauteur, const ImageFond *fond,
                             int depassement_signe, int *nouvelle_largeur, int *nouvelle_hauteur);

#endif
