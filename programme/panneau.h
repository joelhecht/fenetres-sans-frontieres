// Panneau de « Fenêtres sans frontières » : un menu de pages à gauche, la page à droite. S'ouvre sans droits
// d'administrateur. Ce qui n'est pas encore possible y est montré en gris : recherche sur le site officiel, langue.
#ifndef PANNEAU_H
#define PANNEAU_H

#include "dessin_panneau.h"

typedef enum {
    PAGE_POSTES,
    PAGE_DISPOSITION,
    PAGE_MISES_A_JOUR,
    PAGE_DIAGNOSTIC,
    PAGE_OPTIONS,
    PAGE_A_PROPOS,
    NB_PAGES,
    PAGE_COURANTE = NB_PAGES,  // celle du panneau déjà ouvert, sinon Postes
} PagePanneau;

typedef struct {
    void (*ouvrir_journal)(HWND);
    // Lance l'icône élevée avec cette commande ; renvoie 0 si l'utilisateur refuse. processus : à fermer par CloseHandle
    int (*executer_elevee)(HWND, const WCHAR *commande, HANDLE *processus);
    // Lignes d'« À propos » : date de construction du programme, pilote d'écran virtuel et son état
    void (*dater_programme)(WCHAR *texte, size_t taille);
    void (*decrire_pilote)(WCHAR *texte, size_t taille);
} ActionsPanneau;

// Rend la main quand la fenêtre est fermée. Un panneau déjà ouvert dans la session est ramené devant, sur cette page.
int montrer_panneau(HINSTANCE instance, PagePanneau page, ThemePanneau theme, const ActionsPanneau *actions);

#endif
