// Outil de capture d'écran de Windows (SnippingTool.exe) : lancé sur un poste, il est ouvert aussi sur l'autre, pour que
// la sélection se fasse sur n'importe quel écran. Chacun couvre de son voile les écrans de son poste.
//   1. Le voile ouvert ici est vu, quelle que soit la façon dont l'outil a été lancé ; l'autre poste ouvre le sien.
//   2. L'utilisateur sélectionne d'un côté, ou annule : ce voile se ferme, et l'autre aussitôt après.
//   3. Capture faite chez l'autre : l'image arrive par le presse-papiers partagé. Le poste où l'outil a été lancé
//      l'enregistre dans son dossier des captures et, si l'outil y a une fenêtre, l'y ouvre.
// Rien n'est chargé dans l'outil : ses fenêtres sont observées de l'extérieur.
// En vidéo, de même : les deux voiles sont tenus dans le même mode, et l'outil du poste où la zone est choisie
// enregistre son propre écran. Le voile de l'autre poste reste ouvert jusqu'au départ, sa barre écartée sur un écran
// virtuel, que personne ne voit. Son outil est masqué pendant l'enregistrement, puis fermé une fois la vidéo faite, ou
// remis si l'utilisateur l'abandonne. La vidéo finie reste ouverte dans l'outil du poste qui l'a enregistrée,
// et elle est copiée dans le dossier des enregistrements du poste où l'outil a été lancé.
// La barre d'arrêt, que l'autre poste ne peut pas montrer, est ramenée sur un écran d'ici.
#ifndef CAPTURE_OUTIL_H
#define CAPTURE_OUTIL_H

#include <stdint.h>

int demarrer_capture_outil(void);
void arreter_capture_outil(void);

// Appelée par le fil de réception : MESSAGE_CAPTURE
void recevoir_ordre_de_capture(const uint8_t *contenu, uint32_t longueur);

#endif
