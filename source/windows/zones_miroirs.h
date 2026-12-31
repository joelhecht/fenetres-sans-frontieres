// Fenêtre sous un point et partie visible des miroirs, d'après les règles de Windows pour trouver la fenêtre qui
// reçoit un clic. Le poste qui montre des miroirs en calcule les zones et les envoie à l'autre
// (MESSAGE_ZONES_MIROIRS) : quand la souris de l'autre est sur ses écrans réels, c'est l'autre qui décide seul si
// un geste vise une de ses propres fenêtres.
#ifndef ZONES_MIROIRS_H
#define ZONES_MIROIRS_H

#include <windows.h>

#include <stdint.h>

#include "protocole.h"

// Fenêtre de premier niveau qui reçoit un clic en ce point, NULL s'il n'y en a pas. Une cible de dépôt compte comme
// le miroir qu'elle couvre : elle est ignorée. Appelable depuis n'importe quel fil.
HWND fenetre_sous_le_point(POINT point);

// Contour d'un miroir prolongé des bords invisibles de sa fenêtre d'origine : comme sur une vraie fenêtre, un clic
// dans ces bords lui revient. Contour inchangé pour toute autre fenêtre.
void prolonger_bords_miroir(HWND fenetre, RECT *contour);

// Partie visible des miroirs de ce processus : leur contour moins les fenêtres posées devant, avec les règles de
// fenetre_sous_le_point. Rectangles disjoints, dans le repère de ce poste, au plus max. Renvoie leur nombre, ou -1
// s'il en faudrait plus (zones vides alors). Appelable depuis n'importe quel fil.
int calculer_zones_miroirs(Zone *zones, int max);

// Zones reçues de l'autre poste, déjà vérifiées par la relecture du protocole, ramenées dans le repère de ce poste
// par le décalage (repère de ce poste = repère de l'autre + décalage). nb = 0 les oublie (liaison coupée).
// Appelables depuis n'importe quel fil.
void ranger_zones_recues(const Zone *zones, uint32_t nb, int32_t decalage_x, int32_t decalage_y);
int point_dans_zones_recues(POINT point);
uint32_t nombre_zones_recues(void);
// Copie au plus max zones reçues dans zones, renvoie leur nombre ; *generation change à chaque nouvel envoi rangé
uint32_t copier_zones_recues(Zone *zones, uint32_t max, uint32_t *generation);

#endif
