// Géométrie des zones d'écran : positions, zones, et correspondance entre une zone source et la zone
// où elle est montrée. Code portable. Une zone contient ses bords gauche et haut, pas ses bords droit et bas.
#ifndef GEOMETRIE_H
#define GEOMETRIE_H

#include <stdint.h>

typedef struct {
    int32_t x, y;
} Position;

typedef struct {
    int32_t gauche, haut, droite, bas;
} Zone;

int zone_vide(Zone zone);
int zone_contient(Zone zone, Position position);
int zones_egales(Zone a, Zone b);
// Zone nulle si les deux zones sont disjointes
Zone intersection_zones(Zone a, Zone b);

// Zone source (un écran virtuel) montrée pixel pour pixel dans une zone d'affichage de même taille
typedef struct {
    Zone source;
    Zone affichage;
} Correspondance;

Position vers_affichage(const Correspondance *correspondance, Position position);
Position vers_source(const Correspondance *correspondance, Position position);
Zone zone_vers_affichage(const Correspondance *correspondance, Zone zone);

typedef enum {
    PASSAGE_AUCUN,
    PASSAGE_ENTREE,  // le curseur entre dans la zone d'affichage : il passe dans la source
    PASSAGE_SORTIE,  // le curseur quitte la source : il revient hors de la zone d'affichage
} TypePassage;

typedef struct {
    TypePassage type;
    Position destination;
} Passage;

// Mode bouclé : la zone d'affichage sert de portail vers la source. Le curseur qui entre dans la zone
// d'affichage est envoyé au point correspondant de la source ; celui qui sort de la source revient
// au point correspondant, juste hors de la zone d'affichage.
Passage decider_passage(const Correspondance *correspondance, Position actuelle, Position demandee);

// Point des zones le plus proche du point donné ;
// le point lui-même s'il est dans l'une d'elles, ou s'il n'y a pas de zone
Position ramener_dans_zones(Position point, const Zone *zones, int nb_zones);

#endif
