// Liste montrée par un clic droit sur le bouton d'une fenêtre, dans la barre des tâches de son poste : fichiers récents
// ou fréquents, catégories du programme, tâches. L'autre poste la donne au bouton du miroir. Code portable.
#ifndef LISTE_BOUTON_H
#define LISTE_BOUTON_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    ELEMENT_TACHE = 0,
    ELEMENT_RECENT = 1,
    ELEMENT_FREQUENT = 2,
    ELEMENT_DE_CATEGORIE = 3,  // catégorie nommée par le programme
    ELEMENT_SEPARATEUR = 4,    // entre deux tâches
    NB_GENRES_ELEMENT
} GenreElement;

// Lignes que l'Explorateur montre au plus, sans compter les séparateurs ni ses propres lignes (épingler, fermer)
#define LIGNES_MONTREES_LISTE 13
#define MAX_FICHIERS_LISTE LIGNES_MONTREES_LISTE  // récents, fréquents et catégories ensemble
#define MAX_TACHES_LISTE 18      // les deux dernières places : un séparateur, et l'application elle-même
#define MAX_ELEMENTS_LISTE (MAX_FICHIERS_LISTE + MAX_TACHES_LISTE)
#define TAILLE_MAX_CATEGORIE 64       // zéro final compris
#define TAILLE_MAX_TITRE_ELEMENT 260  // zéro final compris
#define COTE_ICONE_LISTE 32
#define TAILLE_ICONE_LISTE (COTE_ICONE_LISTE * COTE_ICONE_LISTE * 4)
#define SANS_ICONE 255

typedef struct {
    uint8_t genre;  // GenreElement
    uint8_t icone;  // rang dans les icônes de la liste, ou SANS_ICONE
    char categorie[TAILLE_MAX_CATEGORIE];     // vide, sauf pour ELEMENT_DE_CATEGORIE
    char titre[TAILLE_MAX_TITRE_ELEMENT];     // vide pour un séparateur, et pour lui seul
} ElementListe;

// Un élément est désigné par le numéro de la liste et son rang : un choix fait dans une liste périmée se reconnaît
typedef struct {
    uint64_t identifiant;  // fenêtre d'origine
    uint32_t numero;       // change à chaque liste envoyée
    uint8_t nb_elements, nb_icones;
    ElementListe elements[MAX_ELEMENTS_LISTE];
    uint8_t icones[MAX_ELEMENTS_LISTE][TAILLE_ICONE_LISTE];  // BGRA, opacité ordinaire, lignes de haut en bas
} ListeBouton;

// Éléments de debut à fin exclue, tous de la même rubrique ; les montres premiers sont à inscrire
typedef struct {
    int debut, fin, montres;
} RubriqueListe;

// Une tâche ou un séparateur : ils forment ensemble la dernière rubrique
int est_tache_liste(const ElementListe *element);
// L'Explorateur sert d'abord les tâches, puis les rubriques de fichiers dans l'ordre, et laisse tomber celle à qui il ne
// reste qu'une ligne. Les rubriques les plus longues sont raccourcies, pour que chacune se voie. Renvoie leur nombre.
int decouper_en_rubriques(const ListeBouton *liste, RubriqueListe rubriques[MAX_ELEMENTS_LISTE]);

// Rang de cette icône dans la liste, ajoutée si elle n'y est pas encore ; SANS_ICONE si la place manque
uint8_t ajouter_icone_liste(ListeBouton *liste, const uint8_t *pixels);

// Message : u64 identifiant, u32 numéro, u8 nombre d'éléments, u8 nombre d'icônes, puis par élément : u8 genre, u8 icône,
// u8 longueur de la catégorie puis la catégorie, u16 longueur du titre puis le titre ; enfin les pixels des icônes.
// Textes en UTF-8, sans zéro final ni zéro intérieur.
#define TAILLE_MAX_LISTE_BOUTON                                                                                        \
    (14 + MAX_ELEMENTS_LISTE * (5 + TAILLE_MAX_CATEGORIE - 1 + TAILLE_MAX_TITRE_ELEMENT - 1 + TAILLE_ICONE_LISTE))
// Renvoie le nombre d'octets écrits, ou 0 si la liste est invalide ou le tampon trop petit
size_t ecrire_liste_bouton(const ListeBouton *liste, uint8_t *tampon, size_t taille);
// Renvoie 0 si le message est invalide ; la liste n'est alors plus à lire
int lire_liste_bouton(const uint8_t *tampon, size_t taille, ListeBouton *liste);

// Élément choisi dans la liste d'un miroir
typedef struct {
    uint64_t identifiant;  // fenêtre d'origine
    uint32_t numero;       // de la liste
    uint32_t rang;         // de l'élément
    int32_t x, y;          // point de l'écran où ouvrir l'élément, dans le repère du poste qui a choisi
} ChoixListe;

// Message : u64 identifiant, u32 numéro, u32 rang, i32 x, i32 y
#define TAILLE_CHOIX_LISTE 24
void ecrire_choix_liste(const ChoixListe *choix, uint8_t tampon[TAILLE_CHOIX_LISTE]);
// Renvoie 0 si le message est invalide
int lire_choix_liste(const uint8_t *tampon, size_t taille, ChoixListe *choix);

#endif
