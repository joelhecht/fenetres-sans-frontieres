// Pour les essais : une fenêtre glissée suit-elle le curseur ?
// Elle peut être en retard sur lui, jamais ailleurs que là où il vient de passer.
// Elle change de taille avec l'échelle de l'écran : l'écart au curseur change alors dans le même rapport.
#ifndef SUIVI_CURSEUR_H
#define SUIVI_CURSEUR_H

#include <math.h>
#include <stdint.h>

#include "geometrie.h"

// Au-delà, la fenêtre ne suit plus. Le trajet du curseur n'est pas comparé plus loin : assez long, il passe partout.
#define RETARD_MAX_SUIVI_MS 150.0
#define TOLERANCE_SUIVI 8.0  // en pixels
#define TAILLE_TRAJET 1024

typedef struct {
    double x, y, ms;
} PointTrajet;

typedef struct {
    PointTrajet trajet[TAILLE_TRAJET];  // les plus récents, en boucle
    int nb_points;
    // Fenêtre au repos sous le curseur, au début du geste
    double ecart_x, ecart_y, hauteur;
    int32_t derniere_largeur;
    int releves, sauts, changements_de_taille;
    double retard_max;
} SuiviCurseur;

static int32_t largeur_suivie(Zone z)
{
    return z.droite - z.gauche;
}

static int32_t hauteur_suivie(Zone z)
{
    return z.bas - z.haut;
}

static void noter_curseur(SuiviCurseur *s, Position curseur, double ms)
{
    s->trajet[s->nb_points++ % TAILLE_TRAJET] = (PointTrajet){ curseur.x, curseur.y, ms };
}

static void commencer_suivi(SuiviCurseur *s, Position curseur, Zone fenetre, double ms)
{
    *s = (SuiviCurseur){ .ecart_x = curseur.x - fenetre.gauche, .ecart_y = curseur.y - fenetre.haut,
                         .hauteur = hauteur_suivie(fenetre), .derniere_largeur = largeur_suivie(fenetre) };
    noter_curseur(s, curseur, ms);
}

// Rapport entre deux échelles d'écran le plus proche de celui des hauteurs :
// gvim, qui garde des lignes entières, n'a pas tout à fait la taille que donnerait l'échelle
static double rapport_des_echelles(double hauteurs)
{
    static const double ECHELLES[] = { 1, 1.25, 1.5, 1.75, 2 };
    double proche = 1;
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < 5; k++)
            if (fabs(ECHELLES[i] / ECHELLES[k] - hauteurs) < fabs(proche - hauteurs))
                proche = ECHELLES[i] / ECHELLES[k];
    return proche;
}

static double distance_au_segment(double x, double y, PointTrajet a, PointTrajet b)
{
    double dx = b.x - a.x, dy = b.y - a.y, carre = dx * dx + dy * dy;
    double t = carre > 0 ? ((x - a.x) * dx + (y - a.y) * dy) / carre : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypot(x - a.x - t * dx, y - a.y - t * dy);
}

// Relève le curseur et la fenêtre au même instant. Renvoie le retard de la fenêtre en millisecondes, -1 pour un saut :
// elle n'est à aucune place où le curseur l'aurait mise depuis RETARD_MAX_SUIVI_MS.
static double suivre_curseur(SuiviCurseur *s, Position curseur, Zone fenetre, double ms)
{
    noter_curseur(s, curseur, ms);
    s->releves++;
    if (largeur_suivie(fenetre) != s->derniere_largeur)
        s->changements_de_taille++;
    s->derniere_largeur = largeur_suivie(fenetre);
    // Place du curseur qui donnerait celle de la fenêtre
    double echelle = rapport_des_echelles(hauteur_suivie(fenetre) / s->hauteur);
    double x = fenetre.gauche + s->ecart_x * echelle, y = fenetre.haut + s->ecart_y * echelle;
    for (int i = s->nb_points - 1; i > 0 && s->nb_points - i < TAILLE_TRAJET; i--) {
        PointTrajet b = s->trajet[i % TAILLE_TRAJET], a = s->trajet[(i - 1) % TAILLE_TRAJET];
        double retard = ms - b.ms;
        if (retard > RETARD_MAX_SUIVI_MS)
            break;
        if (distance_au_segment(x, y, a, b) <= TOLERANCE_SUIVI) {
            if (retard > s->retard_max)
                s->retard_max = retard;
            return retard;
        }
    }
    s->sauts++;
    return -1;
}

#endif
