// Mode photo ou vidéo de l'outil de capture de Windows, lu et choisi par le bouton de son voile, comme le ferait un
// lecteur d'écran. Un seul voile porte ce bouton, celui de l'écran où l'outil met sa barre ; il disparaît une fois la
// zone d'une vidéo choisie.
// À appeler d'un seul fil, où COM est ouvert.
#ifndef MODE_CAPTURE_H
#define MODE_CAPTURE_H

#include <windows.h>

typedef enum {
    MODE_INCONNU = 0,  // pas de bouton
    MODE_PHOTO,
    MODE_VIDEO,
} ModeCapture;

ModeCapture lire_mode_capture(const HWND *voiles, int nb_voiles);

// Appuie sur le bouton si le voile est dans l'autre mode. Le changement se lit quelques dizaines de millisecondes après.
void choisir_mode_capture(const HWND *voiles, int nb_voiles, ModeCapture mode);

// Le voile qui propose de démarrer l'enregistrement, une fois la zone d'une vidéo choisie ; NULL avant
HWND voile_de_demarrer(const HWND *voiles, int nb_voiles);

// 1 si le point, en pixels, est sur la barre photo/vidéo de ce voile
int point_sur_la_barre(HWND voile, POINT point);

typedef enum {
    CONTENU_INCONNU = 0,  // fenêtre pas encore prête, ou illisible
    CONTENU_VIDE,         // ni photo ni vidéo : rien à perdre en la fermant
    CONTENU_CAPTURE,
} ContenuOutil;

ContenuOutil lire_contenu_outil(HWND fenetre);

// À la fermeture des voiles
void oublier_mode_capture(void);

#endif
