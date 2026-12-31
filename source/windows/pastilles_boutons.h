// Pastilles que les applications posent sur leur bouton de la barre des tâches (point « message non lu » de Webex).
// Windows ne permet pas de les relire : elles sont cherchées dans l'image du bouton. L'icône de la fenêtre, dont on
// connaît les points, est recalée sur le bouton ; ce qui reste en haut à droite de l'icône, là où Windows 11 met les
// pastilles, est la pastille. On sait qu'elle est là, pas ce qu'elle dit.
#ifndef PASTILLES_BOUTONS_H
#define PASTILLES_BOUTONS_H

#include <windows.h>

#include <stdint.h>

// --- Suivi des fenêtres, par un fil à part

int demarrer_pastilles_boutons(void);
void arreter_pastilles_boutons(void);
// Vrai si le bouton de la fenêtre porte une pastille, d'après le dernier relevé. La demande vaut suivi : la fenêtre
// est relevée chaque seconde tant qu'on la redemande. Bouton caché ou méconnaissable, barre figée : le dernier constat
// est gardé. Appelable depuis n'importe quel fil, sans attente.
int pastille_sur_le_bouton(HWND fenetre);

// --- Relevé direct, pour les sondes et les essais. Chaque fil ouvre et ferme le sien ; COM y est initialisé.

typedef enum { PASTILLE_ABSENTE, PASTILLE_PRESENTE, PASTILLE_INCONNUE } ConstatPastille;

typedef struct {
    ConstatPastille constat;
    const char *raison;     // pour PASTILLE_INCONNUE
    double erreur;          // écart moyen de l'icône recalée
    int cote, x, y;         // icône recalée dans le bouton
    int surface;            // points de la pastille
    int rouge, vert, bleu;  // couleur moyenne de la pastille
} RelevePastille;

int ouvrir_releve_pastilles(void);
void fermer_releve_pastilles(void);
// Cherche le bouton de la fenêtre dans la barre principale, puis sa pastille. *image reçoit l'image du bouton (BGRA,
// à libérer), ou NULL ; image peut être NULL.
RelevePastille relever_pastille(HWND fenetre, uint8_t **image, int *largeur, int *hauteur);

#endif
