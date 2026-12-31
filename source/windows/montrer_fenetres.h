// Fenêtres de ce poste montrées sur l'autre : celles posées sur les écrans virtuels de ce poste sont capturées une
// par une (Windows.Graphics.Capture) et leur contenu part par tuiles, avec l'état des fenêtres et le curseur.
#ifndef MONTRER_FENETRES_H
#define MONTRER_FENETRES_H

#include <windows.h>

#include <stdint.h>

#include "protocole.h"

// Prépare la capture et démarre le fil d'envoi, qui attend que les écrans virtuels soient prêts.
// Renvoie 0 si la capture est impossible.
int demarrer_montrer_fenetres(void);
void arreter_montrer_fenetres(void);

// La liaison vient d'être rétablie après une coupure : l'état des fenêtres, l'identité, l'icône et la dernière
// image entière de chacune, la position et la forme du curseur repartent. Sur un envoi qui échoue pendant la
// coupure, le fil d'envoi attend cet appel. Appelable depuis n'importe quel fil.
void remettre_a_niveau(void);

// Envoie la position du curseur, et sa forme quand elle change. Appelée par le fil principal, toutes les 15 ms.
void envoyer_curseur(void);

// Dernière position où un rejeu a mis le curseur de ce poste : tant qu'il y est, c'est l'autre poste qui s'en sert,
// et il montre alors son propre curseur. Appelable depuis n'importe quel fil.
void noter_curseur_rejoue(int32_t x, int32_t y);

// Instant précis, en microsecondes, pour l'aller-retour des mesures (Mesure.instant_us)
uint32_t instant_mesure_us(void);

// Une mesure envoyée derrière une image (ou par un essai) est revenue ; aller-retour compté à la milliseconde près
void noter_mesure_revenue(const Mesure *mesure);

// Renvoie 1 si la fenêtre était dans le dernier état envoyé à l'autre poste. Appelable depuis n'importe quel fil.
int fenetre_montree(uint64_t identifiant);

// L'autre poste peut-il afficher les miroirs (MESSAGE_AFFICHAGE_POSSIBLE) ? Tant qu'il ne le peut pas, une fenêtre de
// ce poste qui arrive sur ses écrans virtuels est ramenée sur l'écran réel le plus proche, une fois les boutons de
// la souris relâchés ; celles qui y étaient déjà restent. Appelable depuis n'importe quel fil.
void noter_affichage_de_l_autre(int possible);

// MESSAGE_VIDEO_TRAITEE reçu : l'autre poste a traité un paquet vidéo de cette fenêtre
void noter_video_traitee(const uint8_t *contenu, uint32_t longueur);

#endif
