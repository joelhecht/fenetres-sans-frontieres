// Description des écrans d'un poste, telle qu'échangée entre les postes au début de leur connexion.
// Code portable : aucune dépendance au système.
#ifndef DESCRIPTION_ECRANS_H
#define DESCRIPTION_ECRANS_H

#include <stddef.h>
#include <stdint.h>

#define MAX_ECRANS_POSTE 16
#define VERSION_DESCRIPTION 2

// Coordonnées en pixels physiques, dans le repère du poste qui possède l'écran
typedef struct {
    int32_t x, y;  // coin haut gauche
    uint32_t largeur, hauteur;
    uint16_t echelle;    // en pour cent : 100, 125, 150…
    uint16_t frequence;  // en hertz, 0 si inconnue
    uint8_t principal;
    // Pixels réservés sur chaque bord par la barre des tâches et les barres ancrées :
    // ce qui reste forme la zone de travail, celle qu'occupe une fenêtre agrandie
    uint16_t reserve_gauche, reserve_haut, reserve_droite, reserve_bas;
} DescriptionEcran;

typedef struct {
    uint32_t nb_ecrans;
    DescriptionEcran ecrans[MAX_ECRANS_POSTE];
} DescriptionPoste;

size_t taille_description_serialisee(const DescriptionPoste *description);

// Renvoie le nombre d'octets écrits, ou 0 si le tampon est trop petit ou la description invalide
size_t serialiser_description_poste(const DescriptionPoste *description, uint8_t *tampon, size_t taille);

// Renvoie 1 si le tampon contient exactement une description valide, 0 sinon
int deserialiser_description_poste(const uint8_t *tampon, size_t taille, DescriptionPoste *description);

// Lit une description écrite sous la forme "1920x1080@100,1024x768@125".
// L'échelle est facultative (100 % par défaut). Les positions sont soit toutes données ("1920x1080+0+0"),
// soit toutes absentes : les écrans sont alors alignés de gauche à droite. Les réserves de bord s'écrivent
// à la fin, dans l'ordre gauche, haut, droite, bas : "1920x1080+0+0[0,0,0,48]" (aucune par défaut).
int lire_description_texte(const char *texte, DescriptionPoste *description);

int descriptions_egales(const DescriptionPoste *a, const DescriptionPoste *b);

// Réserves de bord d'un écran virtuel comparées à celles de l'écran distant qu'il copie
typedef struct {
    // Réserve distante moins réserve locale, pour les bords gauche, haut, droit et bas
    int32_t difference[4];
    // Au moins un bord où le poste local doit réserver davantage : c'est possible, avec une barre invisible
    int manque;
    // Au moins un bord où le poste local réserve trop : une fenêtre agrandie laisserait une bande vide
    int exces;
} ComparaisonReserves;

ComparaisonReserves comparer_reserves(const DescriptionEcran *distant, const DescriptionEcran *local);

// Ce que l'utilisateur voit de cette différence, du moins gênant au plus gênant
typedef enum {
    BARRES_INCONNUES,  // pas encore comparées
    BARRES_ACCORDEES,
    BARRES_DE_TAILLES_DIFFERENTES,
    BARRES_SUR_D_AUTRES_BORDS,
    BARRES_D_UN_SEUL_COTE,  // absente ou masquée sur l'un des deux postes
    NB_ACCORDS_BARRES
} AccordBarres;

AccordBarres comparer_barres(const DescriptionEcran *distant, const DescriptionEcran *local);

// Mêmes réserves de bord, écran par écran
int memes_reserves(const DescriptionPoste *a, const DescriptionPoste *b);

// Range les écrans de gauche à droite, puis de haut en bas, pour que leur ordre ne dépende
// que de leur disposition et que chaque écran virtuel corresponde toujours au même écran distant
void trier_par_position(DescriptionPoste *description);

// Côté où un poste voit l'autre, tel que réglé par son utilisateur
typedef enum {
    COTE_NON_PRECISE = 0,
    COTE_DROITE = 1,
    COTE_GAUCHE = 2,
    COTE_DESSUS = 3,
    COTE_DESSOUS = 4,
    // Ni d'un côté ni en bloc : les écrans de l'autre poste sont décalés tels quels, par exemple glissés entre deux
    // écrans de ce poste dans les paramètres de Windows
    COTE_LIBRE = 5,
} CoteAutre;

CoteAutre cote_oppose(CoteAutre cote);

// Bords des deux groupes d'écrans mis en face : les hauts, les milieux ou les bas pour un poste à droite ou à gauche ;
// les gauches, les milieux ou les droites pour un poste au-dessus ou en dessous
typedef enum {
    ALIGNE_DEBUT = 0,
    ALIGNE_CENTRE = 1,
    ALIGNE_FIN = 2,
} Alignement;

// Plus grand que tout bureau : seize écrans de 8 000 pixels
#define ECART_MAX_PLACEMENT 131072

// Place de l'autre poste, telle que réglée par l'utilisateur
typedef struct {
    CoteAutre cote;
    Alignement alignement;  // ne compte, comme l'écart, qu'avec un côté précisé
    uint64_t date;          // du réglage, en secondes depuis 1970 (temps universel) ; 0 si elle est inconnue
    int32_t ecart;          // pixels ajoutés à l'alignement, le long du bord commun, vers le bas ou vers la droite
    // Placement libre seulement : décalage des écrans de l'autre poste, de son repère à celui de ce poste
    int32_t decalage_x, decalage_y;
} ReglagePlacement;

// Place les écrans du poste distant en bloc, de ce côté des écrans locaux, en gardant leur disposition relative. Les
// deux groupes se touchent sans se chevaucher. Le résultat est exprimé dans le repère du poste local ; calculé chez
// l'autre poste avec le côté opposé, il donne le décalage opposé.
void placer_poste(const DescriptionPoste *local, const DescriptionPoste *distant, CoteAutre cote, Alignement alignement,
                  DescriptionPoste *resultat);
// Pareil, avec l'écart du réglage ; il est réduit si les deux groupes ne se toucheraient plus
void placer_poste_regle(const DescriptionPoste *local, const DescriptionPoste *distant, const ReglagePlacement *place,
                        DescriptionPoste *resultat);

// Place dont placer_poste_regle donne le décalage (dx, dy) des écrans distants ; date à 0. En bloc si l'une la donne
// exactement (à égalité, dans un coin, le côté prefere est gardé) ; sinon libre, si les écrans ainsi décalés forment
// avec ceux d'ici une disposition que Windows admet ; sinon la place en bloc la plus proche.
void deduire_placement(const DescriptionPoste *local, const DescriptionPoste *distant, int32_t dx, int32_t dy,
                       CoteAutre prefere, ReglagePlacement *place);

// Les écrans des deux groupes ne se chevauchent pas, et tous se tiennent par des bords communs : Windows refuse un
// vide entre deux écrans
int disposition_admise(const DescriptionPoste *local, const DescriptionPoste *distant_place);

// Même côté, même alignement et même écart ; pour un placement libre, même décalage
int memes_placements(const ReglagePlacement *a, const ReglagePlacement *b);

// Renvoie 1 si ce poste vient avant l'autre dans l'ordre de leurs noms, sans tenir compte de la casse. À noms égaux
// (les deux postes sur une même machine), le poste qui a attendu la liaison vient en premier.
int vient_en_premier(const char *mon_nom, const char *son_nom, int ecoute);

// Choisit la place de l'autre poste d'après le réglage d'ici et celui que l'autre a annoncé, chacun vu de son poste. Le
// plus récent l'emporte, même « non précisé » ; à dates égales, celui qui est précisé, puis celui du poste qui vient en
// premier. « Non précisé » : le poste qui vient en premier a l'autre à sa droite. *retenu est vu de ce poste : l'autre,
// avec les mêmes réglages, trouve la place opposée.
typedef enum {
    PLACEMENT_INCONNU = 0,  // réglage de l'autre illisible, rien n'est retenu
    PLACEMENT_D_ICI,
    PLACEMENT_DE_L_AUTRE,
} PlacementChoisi;
PlacementChoisi choisir_placement(int premier, const ReglagePlacement *mien, const ReglagePlacement *sien,
                                  ReglagePlacement *retenu);

// Mots des réglages et des commandes : auto, gauche, droite, dessus, dessous, libre ; debut, centre, fin
const char *mot_cote(CoteAutre cote);
const char *mot_alignement(Alignement alignement);
// Renvoient 0 si le mot est inconnu
int lire_mot_cote(const char *mot, size_t longueur, CoteAutre *cote);
int lire_mot_alignement(const char *mot, size_t longueur, Alignement *alignement);

#endif
