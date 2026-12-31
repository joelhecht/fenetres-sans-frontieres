// Questions et messages dans le style du panneau (dessin_panneau.h)
#ifndef QUESTION_PANNEAU_H
#define QUESTION_PANNEAU_H

#include <windows.h>

#include "dessin_panneau.h"

#define CLASSE_QUESTION L"PartageFenetresQuestion"
#define MAX_BOUTONS_QUESTION 3
// Texte le plus long d'une question, zéro final compris
#define TAILLE_TEXTE_QUESTION 800

typedef struct {
    int id;
    const WCHAR *texte;
} BoutonQuestion;

typedef struct {
    const WCHAR *titre;        // de la fenêtre
    const WCHAR *instruction;
    const WCHAR *contenu;      // facultatif
    // De gauche à droite. Le premier est mis en avant s'il y en a plusieurs.
    // Le dernier a le clavier : il ne doit rien changer.
    BoutonQuestion boutons[MAX_BOUTONS_QUESTION];
    int nb_boutons;
    UINT son;                  // celui de MessageBeep
} Question;

// Pose la question, parent éteint pendant ce temps s'il y en a un.
// Renvoie l'id du bouton choisi, IDCANCEL pour Échap ou la croix.
// La fenêtre répond aussi à TDM_CLICK_BUTTON, avec ces id, pour les essais.
int ouvrir_question(HWND parent, ThemePanneau theme, const Question *question);
// Deux boutons, verbe et « Annuler ». Renvoie 1 pour verbe.
int poser_question(HWND parent, ThemePanneau theme, const WCHAR *titre, const WCHAR *instruction, const WCHAR *contenu,
                   const WCHAR *verbe);
// Un seul bouton, « Fermer »
void montrer_message(HWND parent, ThemePanneau theme, const WCHAR *titre, const WCHAR *texte, UINT son);

#endif
