// Fenêtre de « Se connecter », dans le style du panneau (dessin_panneau.h) : l'attente, puis l'échec s'il y a lieu.
// Elle ne fait que montrer : la recherche du poste est à l'appelant (liste_postes.c).
#ifndef FENETRE_CONNEXION_H
#define FENETRE_CONNEXION_H

#include <windows.h>

#define CLASSE_CONNEXION L"PartageFenetresConnexion"

// Un bouton de l'autre page, cliqué par un essai (TDM_CLICK_BUTTON), est ignoré
enum {
    BOUTON_ANNULER = 300,  // page d'attente
    BOUTON_RETENTER = 301,  // page d'échec
    BOUTON_ABANDONNER = 302,
};

typedef struct {
    // Appelée plusieurs fois par seconde pendant l'attente, et une première fois avant que la fenêtre se montre
    void (*suivre)(void *contexte);
    // Bouton « Réessayer » : l'attente recommence
    void (*retenter)(void *contexte);
    void *contexte;
} SuiviConnexion;

// Montre la fenêtre jusqu'à sa fermeture, parent éteint pendant ce temps s'il y en a un. Renvoie 0 si elle n'a pas pu
// s'ouvrir.
int ouvrir_connexion(HWND parent, const SuiviConnexion *suivi);

// À appeler depuis suivre et retenter.
// avancement : de 0 à 1000
void montrer_attente(const WCHAR *titre, const WCHAR *texte, const WCHAR *reste, int avancement);
// suite : ce qui se passe après « Abandonner »
void montrer_echec(const WCHAR *titre, const WCHAR *raison, const WCHAR *suite);
void fermer_connexion(void);

#endif
