#include "geometrie.h"

static int32_t plus_grand(int32_t a, int32_t b)
{
    return a > b ? a : b;
}

static int32_t plus_petit(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

int zone_vide(Zone zone)
{
    return zone.droite <= zone.gauche || zone.bas <= zone.haut;
}

int zone_contient(Zone zone, Position position)
{
    return position.x >= zone.gauche && position.x < zone.droite && position.y >= zone.haut && position.y < zone.bas;
}

int zones_egales(Zone a, Zone b)
{
    return a.gauche == b.gauche && a.haut == b.haut && a.droite == b.droite && a.bas == b.bas;
}

Zone intersection_zones(Zone a, Zone b)
{
    Zone resultat = {
        plus_grand(a.gauche, b.gauche),
        plus_grand(a.haut, b.haut),
        plus_petit(a.droite, b.droite),
        plus_petit(a.bas, b.bas),
    };
    if (zone_vide(resultat)) {
        Zone nulle = { 0, 0, 0, 0 };
        return nulle;
    }
    return resultat;
}

Position vers_affichage(const Correspondance *correspondance, Position position)
{
    Position resultat = {
        position.x - correspondance->source.gauche + correspondance->affichage.gauche,
        position.y - correspondance->source.haut + correspondance->affichage.haut,
    };
    return resultat;
}

Position vers_source(const Correspondance *correspondance, Position position)
{
    Position resultat = {
        position.x - correspondance->affichage.gauche + correspondance->source.gauche,
        position.y - correspondance->affichage.haut + correspondance->source.haut,
    };
    return resultat;
}

Zone zone_vers_affichage(const Correspondance *correspondance, Zone zone)
{
    int32_t dx = correspondance->affichage.gauche - correspondance->source.gauche;
    int32_t dy = correspondance->affichage.haut - correspondance->source.haut;
    Zone resultat = { zone.gauche + dx, zone.haut + dy, zone.droite + dx, zone.bas + dy };
    return resultat;
}

Passage decider_passage(const Correspondance *correspondance, Position actuelle, Position demandee)
{
    Passage passage = { PASSAGE_AUCUN, demandee };
    int dans_source = zone_contient(correspondance->source, actuelle);
    if (dans_source && !zone_contient(correspondance->source, demandee)) {
        // La correspondance est une translation : un point hors de la source tombe hors de la zone d'affichage
        passage.type = PASSAGE_SORTIE;
        passage.destination = vers_affichage(correspondance, demandee);
    } else if (!dans_source && zone_contient(correspondance->affichage, demandee)) {
        passage.type = PASSAGE_ENTREE;
        passage.destination = vers_source(correspondance, demandee);
    }
    return passage;
}

Position ramener_dans_zones(Position point, const Zone *zones, int nb_zones)
{
    int64_t meilleure_distance = -1;
    Position meilleur = point;
    for (int i = 0; i < nb_zones; i++) {
        Zone z = zones[i];
        if (zone_vide(z))
            continue;
        Position p = { point.x < z.gauche ? z.gauche : point.x >= z.droite ? z.droite - 1 : point.x,
                       point.y < z.haut ? z.haut : point.y >= z.bas ? z.bas - 1 : point.y };
        int64_t dx = (int64_t)p.x - point.x, dy = (int64_t)p.y - point.y;
        int64_t distance = dx * dx + dy * dy;
        if (meilleure_distance < 0 || distance < meilleure_distance) {
            meilleure_distance = distance;
            meilleur = p;
        }
    }
    return meilleur;
}

