// État des fenêtres d'un poste qui sont montrées sur l'autre poste. Code portable.
#ifndef ETAT_FENETRES_H
#define ETAT_FENETRES_H

#include <stdint.h>

#include "geometrie.h"

#define MAX_FENETRES 256

// Forme d'une fenêtre telle que Windows la dessine : coins, et liseré ou non. 0 : coins arrondis avec liseré,
// la forme d'une fenêtre ordinaire.
#define FORME_COINS_ARRONDIS 0
#define FORME_COINS_PETITS 1
#define FORME_COINS_CARRES 2
#define FORME_MASQUE_COINS 3
#define FORME_SANS_LISERE 4

// Fenêtre réduite : elle garde son bouton dans la barre des tâches de l'autre poste, sans être affichée
#define FENETRE_REDUITE 1
// Fenêtre au premier plan sur son poste : quand elle le devient, son miroir passe devant les fenêtres de l'autre
#define FENETRE_ACTIVE 2
// Ce que son menu système permet : le miroir, qui n'est jamais agrandi, grise les mêmes commandes dans le sien
#define FENETRE_AGRANDIE 4
#define FENETRE_NON_AGRANDISSABLE 8
#define FENETRE_NON_REDUCTIBLE 16
#define DRAPEAUX_FENETRE 31  // tous

typedef struct {
    uint64_t identifiant;  // propre au poste propriétaire de la fenêtre
    // Contour visible, sur le bureau du poste propriétaire, en pixels physiques, à l'instant de l'image de la
    // fenêtre envoyée en dernier : c'est là que se place cette image
    Zone zone;
    // Contour visible à l'instant du relevé. Il diffère de zone quand la fenêtre change de taille plus vite que
    // ses images n'arrivent.
    Zone cadre;
    uint8_t forme;     // FORME_COINS_… et FORME_SANS_LISERE
    uint8_t drapeaux;  // FENETRE_…
    // Largeur des bords invisibles autour du cadre (gauche, haut, droite, bas) : Windows 11 y met la prise de
    // redimensionnement, et ils reçoivent les clics
    uint8_t bords[4];
} DescriptionFenetre;

typedef struct {
    uint32_t nb_fenetres;
    // De la plus haute à la plus basse dans l'ordre d'empilement
    DescriptionFenetre fenetres[MAX_FENETRES];
} EtatFenetres;

int etats_fenetres_egaux(const EtatFenetres *a, const EtatFenetres *b);

// Vrai si les deux états contiennent les mêmes fenêtres dans le même ordre, quelles que soient leurs positions
int memes_fenetres(const EtatFenetres *a, const EtatFenetres *b);

#endif
