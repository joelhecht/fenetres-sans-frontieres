// Contrôle d'un fichier de langue : le même pour les langues incluses (tests/test_textes.c) et pour celle qu'un traducteur
// essaie (essai_traduction.h).
#ifndef CONTROLE_LANGUE_H
#define CONTROLE_LANGUE_H

#include "textes.h"

typedef enum {
    FAUTE_FICHIER,  // illisible ou trop gros
    FAUTE_CODAGE,   // pas en UTF-8
    FAUTE_FORME,    // pas « nom = texte »
    FAUTE_VIDE,
    FAUTE_DOUBLE,
    FAUTE_INCONNU,
    FAUTE_REPERES,
    FAUTE_LONGUEUR,
    FAUTE_VIRGULE,
    NB_GENRES_FAUTES
} GenreFaute;

typedef struct {
    GenreFaute genre;
    int ligne;         // 0 : le fichier entier
    const char *nom;   // du texte, NULL si la ligne n'en a pas ; valable autant que la langue contrôlée
    unsigned maximum;  // FAUTE_LONGUEUR : caractères admis
} Faute;

#define MAX_FAUTES 50
typedef struct {
    Faute fautes[MAX_FAUTES];  // les premières, dans l'ordre des lignes
    int nombre;                // de toutes les fautes
    int traduits, attendus;    // textes utilisables et sans la marque « à faire », et textes du logiciel
} ControleLangue;

// Un texte dont les repères, la longueur ou la virgule sont fautifs est vidé : c'est l'anglais qui sera montré
void controler_langue(Langue *langue, const Langue *reference, ControleLangue *controle);
void noter_faute(ControleLangue *controle, GenreFaute genre, int ligne, const char *nom, unsigned maximum);
// « Ligne 48, button.cancel : texte vide », dans la langue en cours
void decrire_faute(const Faute *faute, WCHAR *texte, size_t taille);

// Rang du texte de ce nom, le premier s'il est donné deux fois ; -1 s'il n'existe pas
int chercher_nom(const Langue *langue, const char *nom);

// --- Repères d'un texte

#define MAX_REPERES 8
typedef struct {
    char noms[MAX_REPERES][32];
    int nombre;
} Reperes;

void noter_repere(Reperes *reperes, const char *debut, size_t longueur);
void relever_reperes(const WCHAR *texte, Reperes *reperes);
int memes_reperes(const Reperes *a, const Reperes *b);

#endif
