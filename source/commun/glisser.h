// Messages du glisser-déposer entre un miroir et le poste de la souris. Code portable.
//
// Le poste qui a le contenu glissé (l'émetteur) envoie MESSAGE_GLISSER_DEBUT avec ses formats ; l'autre lance chez
// lui un glisser dont l'objet de données les propose. Fichiers, texte, HTML ou texte enrichi se demandent comme pour
// un collage (presse_papiers.h), avec le numéro du glisser à la place du numéro d'annonce : il porte NUMERO_GLISSER,
// ce qui le distingue des annonces du presse-papiers. Seule la copie est permise.
#ifndef GLISSER_H
#define GLISSER_H

#include <stddef.h>
#include <stdint.h>

#include "presse_papiers.h"

// Bit des numéros de glisser ; les annonces du presse-papiers ne le portent jamais
#define NUMERO_GLISSER 0x80000000u

// Sens du glisser, vu de l'émetteur
typedef enum {
    // Glisser commencé sur l'émetteur, poste de la souris, qui entre dans un miroir d'une fenêtre du destinataire
    GLISSER_VERS_MIROIR = 0,
    // Glisser commencé dans une fenêtre de l'émetteur montrée en miroir chez le destinataire, et qui quitte les
    // miroirs : le destinataire le reproduit par son propre glisser, qui finit sur ordre (MESSAGE_GLISSER_FIN)
    GLISSER_DEPUIS_MIROIR = 1,
} SensGlisser;

// MESSAGE_GLISSER_DEBUT : u32 numéro du glisser, u8 sens, u8 options (DEBUT_*), puis la liste des formats que le
// glisser porte, comme dans une annonce du presse-papiers (ecrire_liste_formats).
// Source élevée : le programme qui mène le vrai glisser tourne au niveau élevé. Le destinataire reproduit le glisser au
// même niveau, pour que les fenêtres d'un programme élevé l'acceptent ou le refusent comme le vrai.
// Source XAML : le vrai glisser est parti d'un contrôle XAML (fil d'Ariane de l'Explorateur), dessiné par Windows avec
// la flèche pour curseur et le signe de l'effet dans l'image. Connu dès le début : le destinataire garde la flèche
// avant même que l'image capturée lui arrive (IMAGE_GLISSER_SIGNE).
#define DEBUT_SOURCE_ELEVEE 0x01
#define DEBUT_SOURCE_XAML 0x02
#define DEBUT_OPTIONS (DEBUT_SOURCE_ELEVEE | DEBUT_SOURCE_XAML)
typedef struct {
    uint32_t numero;
    uint8_t sens;
    int nb_formats;
    char formats[MAX_FORMATS_PRESSE_PAPIERS][TAILLE_MAX_NOM_FORMAT];
    uint8_t source_elevee;
    uint8_t source_xaml;
} DebutGlisser;

#define TAILLE_MAX_DEBUT_GLISSER (6 + TAILLE_MAX_LISTE_FORMATS)
// Renvoie le nombre d'octets écrits, 0 en cas de refus
size_t ecrire_debut_glisser(const DebutGlisser *debut, uint8_t *tampon, size_t taille);
// Refuse un numéro sans NUMERO_GLISSER, un sens inconnu, un niveau autre que 0 ou 1 et une liste de formats mal formée
int lire_debut_glisser(const uint8_t *tampon, size_t taille, DebutGlisser *debut);

// Touches tenues pendant le glisser
#define GLISSER_TOUCHE_MAJ 0x01
#define GLISSER_TOUCHE_CTRL 0x02
#define GLISSER_TOUCHE_ALT 0x04
#define GLISSER_TOUCHES_CONNUES 0x07

// MESSAGE_GLISSER_POSITION, au sens GLISSER_VERS_MIROIR : u32 numéro du glisser, i32 x, i32 y (repère de l'émetteur,
// comme tout message), u8 touches (GLISSER_TOUCHE_…)
typedef struct {
    uint32_t numero;
    int32_t x, y;
    uint8_t touches;
} PositionGlisser;

#define TAILLE_POSITION_GLISSER 13
size_t ecrire_position_glisser(const PositionGlisser *position, uint8_t *tampon, size_t taille);
int lire_position_glisser(const uint8_t *tampon, size_t taille, PositionGlisser *position);

typedef enum {
    GLISSER_EFFET_AUCUN = 0,  // la cible sous le curseur refuse le dépôt
    GLISSER_EFFET_COPIE = 1,
} EffetGlisser;

// MESSAGE_GLISSER_EFFET, réponse à une position : u32 numéro du glisser, u8 effet que propose la cible sous le
// curseur
typedef struct {
    uint32_t numero;
    uint8_t effet;
} ReponseGlisser;

#define TAILLE_EFFET_GLISSER 5
size_t ecrire_effet_glisser(const ReponseGlisser *reponse, uint8_t *tampon, size_t taille);
int lire_effet_glisser(const uint8_t *tampon, size_t taille, ReponseGlisser *reponse);

typedef enum {
    GLISSER_ABANDONNE = 0,  // relâché hors d'une cible, Échap, ou liaison coupée
    GLISSER_DEPOSE = 1,
} IssueGlisser;

// MESSAGE_GLISSER_FIN : u32 numéro du glisser, u8 issue. Les fichiers restent servis après un dépôt : la cible
// copie après la fin du glisser. Au sens GLISSER_DEPUIS_MIROIR, quand le geste est mené par la souris de l'émetteur,
// passée sur les écrans du destinataire : envoyé au vrai relâchement, il ordonne au glisser miroir du destinataire
// de déposer (relâché au-dessus d'une de ses fenêtres) ou d'abandonner (relâché sur un miroir de l'émetteur).
typedef struct {
    uint32_t numero;
    uint8_t issue;
} FinGlisser;

#define TAILLE_FIN_GLISSER 5
size_t ecrire_fin_glisser(const FinGlisser *fin, uint8_t *tampon, size_t taille);
int lire_fin_glisser(const uint8_t *tampon, size_t taille, FinGlisser *fin);

// MESSAGE_GLISSER_LIBERE, du destinataire à l'émetteur : u32 numéro du glisser. Plus rien ne lira ses fichiers
// (l'objet de données du glisser n'est plus tenu par personne) : l'émetteur cesse de les servir. Plusieurs glissers
// peuvent être servis en même temps, une copie longue se poursuivant pendant le glisser suivant.

// MESSAGE_GLISSER_ECHAP, du destinataire à l'émetteur, au sens GLISSER_DEPUIS_MIROIR : u32 numéro du glisser, écrit
// comme MESSAGE_GLISSER_LIBERE. Échap a abandonné le glisser miroir du destinataire ; le glisser d'origine, qui vit
// chez l'émetteur jusqu'au relâchement de la souris qui le mène, l'est aussi.

// MESSAGE_GLISSER_IMAGE, au sens GLISSER_DEPUIS_MIROIR, avant MESSAGE_GLISSER_DEBUT : l'image qui accompagnait le
// curseur au début du glisser. u32 numéro du glisser, u16 largeur, u16 hauteur, i32 x et i32 y du curseur dans
// l'image, u8 options (IMAGE_GLISSER_*), puis les points : lignes de haut en bas, 4 octets par point (bleu, vert,
// rouge, opacité), couleurs déjà multipliées par l'opacité, tels qu'ils sont montrés
#define TAILLE_ENTETE_IMAGE_GLISSER 17
#define COTE_MAX_IMAGE_GLISSER 1024
// Image à montrer sur le fond blanc et dans le cadre que le système donne aux images qu'il compose lui-même
// (vignettes de l'Explorateur : « UsingDefaultDragImage » de Windows)
#define IMAGE_GLISSER_CADRE 0x01
// Image de DragVisualWindow d'un glisser parti d'un contrôle XAML (fil d'Ariane de l'Explorateur) : Windows y dessine
// lui-même le signe de l'effet (sens interdit gris) et garde la flèche pour curseur
#define IMAGE_GLISSER_SIGNE 0x02
#define IMAGE_GLISSER_OPTIONS (IMAGE_GLISSER_CADRE | IMAGE_GLISSER_SIGNE)
typedef struct {
    uint32_t numero;
    uint16_t largeur, hauteur;
    int32_t x, y;
    const uint8_t *points;  // dans le tampon lu
    uint8_t options;
} ImageGlisser;

// MESSAGE_GLISSER_IMAGE_MONTREE : l'image d'un glisser mené sur un écran virtuel de l'émetteur, que personne n'y voit,
// à montrer sous le curseur du destinataire. Même contenu que MESSAGE_GLISSER_IMAGE, le numéro réduit à NUMERO_GLISSER
// (le glisser n'est pas connu de l'émetteur) ; envoyé à chaque changement de l'image. Vide : elle n'est plus montrée.
// Écrit l'en-tête : les points le suivent dans le même message. Renvoie 0 si l'image est trop grande ou vide.
size_t ecrire_entete_image_glisser(const ImageGlisser *image, uint8_t entete[TAILLE_ENTETE_IMAGE_GLISSER]);
// Vérifie que les points occupent exactement le reste du message
int lire_image_glisser(const uint8_t *tampon, size_t taille, ImageGlisser *image);

// MESSAGE_GLISSER_IMAGE_RANGEE : comme MESSAGE_GLISSER_IMAGE_MONTREE, mais l'image est celle que la source a rangée
// dans son glisser, mise à l'échelle de l'écran du destinataire sous le curseur, sans le texte du dépôt. Le
// destinataire la fait montrer sous son curseur par son système, avec la dernière description reçue
// (MESSAGE_GLISSER_DESCRIPTION). Retirée par un MESSAGE_GLISSER_IMAGE_MONTREE vide.

// MESSAGE_GLISSER_DESCRIPTION : texte du dépôt que la cible survolée chez l'émetteur a écrit dans le glisser
// (« Copier vers %1 »), à montrer sous l'image rangée, ou dans le glisser d'origine, chez le destinataire, quand
// l'émetteur le reproduit. i32 genre, puis le message et le mot inséré à la place de %1,
// chacun : u16 longueur, puis le texte en UTF-8, sans zéro final ni zéro intérieur.
// Le genre reprend les valeurs de l'aide de Windows (DROPIMAGETYPE) : -1 pas de description valable, 0 refus,
// 1 copie, 2 déplacement, 4 lien, 6 étiquette, 7 avertissement, 8 aucune icône.
#define DESCRIPTION_GLISSER_AUCUNE (-1)
#define DESCRIPTION_GLISSER_GENRE_MAX 8
// Zéro final compris : 259 caractères Windows au plus, 3 octets chacun en UTF-8
#define TAILLE_MAX_TEXTE_DESCRIPTION 800
typedef struct {
    int32_t genre;
    char message[TAILLE_MAX_TEXTE_DESCRIPTION];
    char insere[TAILLE_MAX_TEXTE_DESCRIPTION];
} DescriptionGlisser;

#define TAILLE_MAX_DESCRIPTION_GLISSER (4 + 2 * (2 + TAILLE_MAX_TEXTE_DESCRIPTION - 1))
// Renvoie le nombre d'octets écrits, 0 si un texte est trop long ou le genre inconnu
size_t ecrire_description_glisser(const DescriptionGlisser *description, uint8_t *tampon, size_t taille);
int lire_description_glisser(const uint8_t *tampon, size_t taille, DescriptionGlisser *description);
#define TAILLE_LIBERATION_GLISSER 4
size_t ecrire_liberation_glisser(uint32_t numero, uint8_t *tampon, size_t taille);
int lire_liberation_glisser(const uint8_t *tampon, size_t taille, uint32_t *numero);

#endif
