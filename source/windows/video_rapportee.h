// Vidéo enregistrée par l'outil de capture de l'autre poste, copiée dans le dossier des enregistrements d'ici.
// Elle est lue dans le presse-papiers partagé, où l'outil la met de lui-même.
#ifndef VIDEO_RAPPORTEE_H
#define VIDEO_RAPPORTEE_H

#include <windows.h>

#include <stdint.h>

// Copie la vidéo de l'annonce donnée (presse_papiers_windows.h) sous le nom que l'outil donnerait. Peut durer : à
// appeler d'un fil à part. Abandonne dès que arret est signalé. Renvoie 1 si la vidéo est complète.
int rapporter_video(uint32_t numero_annonce, HANDLE arret, WCHAR chemin[MAX_PATH]);

#endif
