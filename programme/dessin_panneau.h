// Dessin du panneau (panneau.h) : couleurs claires, sombres ou à contraste élevé, polices, rectangles arrondis et textes.
#ifndef DESSIN_PANNEAU_H
#define DESSIN_PANNEAU_H

#include <stdint.h>
#include <windows.h>

typedef enum { THEME_DE_WINDOWS, THEME_CLAIR, THEME_SOMBRE } ThemePanneau;

typedef struct {
    int sombre, contraste;
    COLORREF fond, carte, survol, trait, texte, discret, bouton, bouton_survol, bord_bouton, bon, attention, defaut;
    COLORREF accent, sur_accent, scene, ecran;  // scene et ecran : image des écrans
} Couleurs;

// Le contraste élevé de Windows l'emporte sur le thème demandé
void lire_couleurs(ThemePanneau theme, Couleurs *couleurs);

typedef enum {
    POLICE_TEXTE,
    POLICE_PETITE,
    POLICE_FORTE,
    POLICE_RESUME,
    POLICE_TITRE,
    POLICE_SYMBOLES,
    NB_POLICES
} PolicePanneau;

typedef struct {
    HFONT polices[NB_POLICES];
    UINT ppp;  // points par pouce de l'écran
} Polices;

void creer_polices(Polices *polices, UINT ppp);
void detruire_polices(Polices *polices);
// Mesure de la maquette (96 points par pouce) ramenée à l'écran
int a_l_echelle(const Polices *polices, int mesure);

// Dessin hors écran d'un élément, montré d'un coup par finir_dessin
typedef struct {
    HDC dc, cible;
    HBITMAP image, ancienne;
    uint32_t *points;
    int largeur, hauteur;
    RECT ou;
} Dessin;

// Renvoie 0 si la mémoire manque
int commencer_dessin(Dessin *d, HDC cible, const RECT *ou, COLORREF fond);
void finir_dessin(Dessin *d);
// Bords lissés ; bord vaut fond quand il n'y a pas de trait
void dessiner_arrondi(Dessin *d, RECT r, int rayon, COLORREF fond, COLORREF bord);
// drapeaux : ceux de DrawTextW
void dessiner_texte(Dessin *d, HFONT police, COLORREF couleur, const WCHAR *texte, RECT r, UINT drapeaux);
typedef enum { BOUTON_ORDINAIRE, BOUTON_SURVOLE, BOUTON_EFFACE, BOUTON_PRINCIPAL } AspectBouton;  // effacé : enfoncé ou éteint
void dessiner_bouton_texte(Dessin *d, const Couleurs *couleurs, const Polices *polices, RECT r, const WCHAR *texte,
                           AspectBouton aspect);
void dessiner_cadre_clavier(Dessin *d, const Couleurs *couleurs, const Polices *polices, RECT r);
// Cadre d'un champ de saisie, posé par-dessus sans bord à lui. clavier : il l'a ; refuse : la saisie ne convient pas
void dessiner_cadre_champ(Dessin *d, const Couleurs *couleurs, const Polices *polices, RECT r, int clavier, int refuse);
// Barre de titre de la couleur du fond
void habiller_barre_de_titre(HWND fenetre, const Couleurs *couleurs);
// Fenêtre au milieu de laquelle en ouvrir une autre ; sans elle, ou réduite, l'écran où se trouve la souris
void lire_zone_d_ouverture(HWND parent, RECT *zone);
SIZE mesurer_texte(HWND fenetre, HFONT police, const WCHAR *texte, int largeur);
// Boutons du bas d'une fenêtre, de droite à gauche.
// S'ils ne tiennent pas dans cette largeur, ils sont empilés, celui de gauche en haut. Renvoie leur bas.
int placer_boutons_du_bas(HWND fenetre, const Polices *polices, const int *boutons, int nombre, RECT place);
// Pour les essais (outils/voir_fenetres.c) : appelée avec chaque texte dessiné qui ne tient pas dans sa place
extern void (*signaler_texte_coupe)(const WCHAR *texte);

#endif
