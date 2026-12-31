// Tests de la géométrie des zones, de la correspondance et du passage du curseur par le portail.
#include "etat_fenetres.h"
#include "geometrie.h"

#include <stdio.h>
#include <string.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

static Position position(int32_t x, int32_t y)
{
    Position p = { x, y };
    return p;
}

static Zone zone(int32_t gauche, int32_t haut, int32_t droite, int32_t bas)
{
    Zone z = { gauche, haut, droite, bas };
    return z;
}

static int passage_est(Passage passage, TypePassage type, int32_t x, int32_t y)
{
    return passage.type == type && passage.destination.x == x && passage.destination.y == y;
}

static void tester_zones(void)
{
    Zone z = zone(10, 20, 30, 40);
    VERIFIER(zone_contient(z, position(10, 20)));
    VERIFIER(zone_contient(z, position(29, 39)));
    VERIFIER(!zone_contient(z, position(30, 25)));  // bord droit exclu
    VERIFIER(!zone_contient(z, position(15, 40)));  // bord bas exclu
    VERIFIER(!zone_contient(z, position(9, 25)));
    VERIFIER(!zone_vide(z));
    VERIFIER(zone_vide(zone(10, 10, 10, 20)));
    VERIFIER(zone_vide(zone(10, 10, 5, 20)));

    VERIFIER(zones_egales(intersection_zones(z, zone(25, 0, 100, 25)), zone(25, 20, 30, 25)));
    VERIFIER(zones_egales(intersection_zones(z, zone(30, 20, 50, 40)), zone(0, 0, 0, 0)));  // simplement contiguës
    VERIFIER(zone_vide(intersection_zones(z, zone(-50, -50, -10, -10))));
}

// Poste de développement : écran réel 2736×1824, écran virtuel 1920×1080 à sa droite,
// montré dans le coin haut droit de l'écran réel
static const Correspondance CORRESPONDANCE = { { 2736, 0, 4656, 1080 }, { 816, 0, 2736, 1080 } };

static void tester_correspondance(void)
{
    Position p = vers_affichage(&CORRESPONDANCE, position(2736, 0));
    VERIFIER(p.x == 816 && p.y == 0);
    p = vers_source(&CORRESPONDANCE, position(2735, 1079));
    VERIFIER(p.x == 4655 && p.y == 1079);
    p = vers_source(&CORRESPONDANCE, vers_affichage(&CORRESPONDANCE, position(3000, 500)));
    VERIFIER(p.x == 3000 && p.y == 500);
    VERIFIER(zones_egales(zone_vers_affichage(&CORRESPONDANCE, zone(2836, 100, 3436, 500)), zone(916, 100, 1516, 500)));
}

static void tester_passages(void)
{
    const Correspondance *c = &CORRESPONDANCE;
    // Sur l'écran réel, hors de la zone d'affichage : rien
    VERIFIER(passage_est(decider_passage(c, position(100, 100), position(101, 100)), PASSAGE_AUCUN, 101, 100));
    VERIFIER(passage_est(decider_passage(c, position(500, 1500), position(501, 1500)), PASSAGE_AUCUN, 501, 1500));
    // Entrée dans la zone d'affichage par la gauche : saut sur l'écran virtuel
    VERIFIER(passage_est(decider_passage(c, position(815, 500), position(816, 500)), PASSAGE_ENTREE, 2736, 500));
    VERIFIER(passage_est(decider_passage(c, position(700, 300), position(900, 300)), PASSAGE_ENTREE, 2820, 300));
    // Entrée par le bas de la zone d'affichage
    VERIFIER(passage_est(decider_passage(c, position(1500, 1080), position(1500, 1079)), PASSAGE_ENTREE, 3420, 1079));
    // Déplacement sur l'écran virtuel : rien
    VERIFIER(passage_est(decider_passage(c, position(3000, 500), position(3001, 501)), PASSAGE_AUCUN, 3001, 501));
    // Sortie de l'écran virtuel par la gauche : retour juste à gauche de la zone d'affichage
    VERIFIER(passage_est(decider_passage(c, position(2736, 500), position(2735, 500)), PASSAGE_SORTIE, 815, 500));
    VERIFIER(passage_est(decider_passage(c, position(2740, 500), position(2700, 510)), PASSAGE_SORTIE, 780, 510));
    // Juste après la sortie, à gauche de la zone : rien, sauf si l'on y revient
    VERIFIER(passage_est(decider_passage(c, position(815, 500), position(814, 500)), PASSAGE_AUCUN, 814, 500));
    VERIFIER(passage_est(decider_passage(c, position(815, 500), position(817, 500)), PASSAGE_ENTREE, 2737, 500));
}

static void tester_etats(void)
{
    static EtatFenetres a, b;
    memset(&a, 0, sizeof a);
    a.nb_fenetres = 2;
    a.fenetres[0].identifiant = 11;
    a.fenetres[0].zone = zone(0, 0, 10, 10);
    a.fenetres[1].identifiant = 22;
    a.fenetres[1].zone = zone(5, 5, 20, 20);
    b = a;
    VERIFIER(etats_fenetres_egaux(&a, &b) && memes_fenetres(&a, &b));
    b.fenetres[1].zone.droite = 21;  // déplacement ou redimensionnement
    VERIFIER(!etats_fenetres_egaux(&a, &b) && memes_fenetres(&a, &b));
    b = a;
    b.fenetres[0] = a.fenetres[1];  // ordre d'empilement changé
    b.fenetres[1] = a.fenetres[0];
    VERIFIER(!memes_fenetres(&a, &b));
    b = a;
    b.nb_fenetres = 1;
    VERIFIER(!memes_fenetres(&a, &b));
}

static void tester_ramener_dans_zones(void)
{
    Zone ecrans[] = { zone(0, 0, 1920, 1080), zone(1920, 0, 3200, 1024) };
    Position p = ramener_dans_zones(position(500, 500), ecrans, 2);
    VERIFIER(p.x == 500 && p.y == 500);
    p = ramener_dans_zones(position(3500, 1100), ecrans, 2);
    VERIFIER(p.x == 3199 && p.y == 1023);
    p = ramener_dans_zones(position(-10, 2000), ecrans, 2);
    VERIFIER(p.x == 0 && p.y == 1079);
    VERIFIER(ramener_dans_zones(position(10, 10), NULL, 0).x == 10);
}

int main(void)
{
    tester_zones();
    tester_ramener_dans_zones();
    tester_correspondance();
    tester_passages();
    tester_etats();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
