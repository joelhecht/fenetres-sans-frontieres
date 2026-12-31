// Échanges entre le partage et son processus des cibles de dépôt (glisser_windows.h), sur la même machine, par deux
// tubes anonymes hérités : l'entrée standard du processus des cibles lui apporte les messages du partage, sa sortie
// standard porte les siens. Aucun autre processus ne peut les ouvrir.
// Chaque message : u8 type, u32 longueur (ordre des octets de la machine), puis le contenu.
#ifndef TUBE_CIBLES_H
#define TUBE_CIBLES_H

#include <windows.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Option de TUBE_IMAGE, propre au tube : image faite par le Shell, déjà à l'échelle de l'écran virtuel survolé
#define IMAGE_FABRIQUEE 0x80000000u

typedef enum {
    // --- Du processus des cibles au partage
    TUBE_CIBLES_PRETES = 1,  // u32 nombre, puis la fenêtre (u64) de chaque cible, dans l'ordre des rangs
    // Un glisser au contenu transportable entre dans une cible : u32 rang de la cible, i32 x, i32 y, u8 touches
    // (GLISSER_TOUCHE_…), puis ses contenus, chacun : u8 ContenuCible, u32 taille, puis le contenu
    TUBE_ENTREE = 2,
    TUBE_SURVOL = 3,  // u32 rang, i32 x, i32 y, u8 touches : position changée
    TUBE_SORTIE = 4,  // u32 rang
    TUBE_DEPOT = 5,   // u32 rang, i32 x, i32 y, u8 touches
    TUBE_TRACE = 6,   // texte UTF-8, sans zéro final, pour le journal du partage
    // Juste avant TUBE_ENTREE d'une cible d'écran virtuel : u32 rang, u32 options (IMAGE_GLISSER_CADRE si l'objet
    // porte « UsingDefaultDragImage » non nul), puis le contenu du format « DragImageBits » de l'objet glissé, s'il
    // en a un (en-tête de 24 octets : taille, décalage, poignée sur 32 bits, couleur transparente ; puis les points,
    // lignes de bas en haut, déjà rendus translucides par l'aide de Windows). Un glisser parti d'un contrôle XAML n'a
    // pas cette image : elle est faite par le Shell, au même format, avec l'option IMAGE_FABRIQUEE.
    TUBE_IMAGE = 7,
    // Fenêtre de capture du glisser (TUBE_CAPTURE_POSER) : le glisser y est entré, son objet est gardé ; sans contenu
    TUBE_CAPTURE_ENTREE = 8,
    // L'image rangée dans l'objet gardé, une fois dessinée : comme TUBE_IMAGE sans le rang (u32 options, puis le
    // contenu de « DragImageBits »)
    TUBE_CAPTURE_IMAGE = 9,
    // Description du dépôt lue dans l'objet gardé, à chaque changement : i32 genre (DROPIMAGETYPE, -1 sans
    // description valable), puis szMessage et szInsert de la DROPDESCRIPTION (2 × MAX_PATH caractères UTF-16)
    TUBE_CAPTURE_DESCRIPTION = 10,
    // Le glisser n'est pas entré dans la fenêtre de capture à temps : elle est rangée ; sans contenu
    TUBE_CAPTURE_ECHEC = 11,
    // Image d'un glisser entré vide dans une cible d'écran virtuel, que la source a remplie depuis : au format de
    // TUBE_IMAGE
    TUBE_IMAGE_REMPLIE = 12,
    // Glisser miroir mené ici (TUBE_GLISSER_LANCER) : la fenêtre de départ est posée, l'appui peut venir ; u32 numéro
    TUBE_GLISSER_PRET = 13,
    // Glisser miroir mené ici fini : u32 numéro, i32 résultat de DoDragDrop, u32 effet
    TUBE_GLISSER_FINI = 14,
    // Glisser miroir mené ici : nouvel effet de la cible survolée, u32 numéro, u32 effet (DROPEFFECT_…)
    TUBE_GLISSER_EFFET = 15,
    // --- Du partage au processus des cibles
    TUBE_EFFET = 16,  // u8 GLISSER_EFFET_… que propose la cible chez l'autre poste
    // Forme du curseur à poser au-dessus des cibles de miroir, au format du protocole (ecrire_forme_curseur)
    TUBE_CURSEUR = 17,
    // Découpe d'une cible d'écran virtuel : u32 rang, i32 gauche, i32 haut (coin de la cible), puis des rectangles
    // (4 × i32 : gauche, haut, droite, bas, dans le repère de l'écran) retirés de sa surface
    TUBE_DECOUPE = 18,
    // Détour d'un glisser par la fenêtre de capture : u32 échelle (ppp) où la source a rangé son image, 0 pour ne
    // pas la remettre à l'échelle (regler_reechelle_image_glisser), puis une fenêtre devant tout sur chacun des
    // rectangles (4 × i32 : gauche, haut, droite, bas), les écrans virtuels. Le glisser qui y entre laisse son objet,
    // gardé et relu jusqu'à TUBE_CAPTURE_FIN.
    TUBE_CAPTURE_POSER = 19,
    // Le glisser du détour est fini : l'objet gardé est rendu ; sans contenu
    TUBE_CAPTURE_FIN = 20,
    // Description du dépôt écrite par la vraie cible de l'autre poste, sous le glisser d'origine, au format de
    // TUBE_CAPTURE_DESCRIPTION : la cible d'un miroir l'écrit dans l'objet du glisser qui la survole, glisser miroir
    // ou vrai glisser d'ici
    TUBE_DESCRIPTION = 21,
    // Bouton gauche relâché après un détour ou un suivi lancé par TUBE_SUIVRE_IMAGE, vu par le partage : fin du suivi
    // de l'image du glisser ; sans contenu.
    // Le processus des cibles ne lit pas le bouton lui-même : son GetAsyncKeyState le dit parfois relâché pendant
    // des secondes alors qu'il est tenu (constaté au départ d'un glisser mené par la souris de ce poste depuis un
    // écran virtuel).
    TUBE_BOUTON_RELACHE = 22,
    // Réponse à TUBE_IMAGE : u32 échelle (ppp) où la source a rangé son image, 0 sans remise à l'échelle. L'image de
    // ce glisser est alors suivie comme celle d'un détour (TUBE_CAPTURE_POSER), dès son entrée.
    TUBE_SUIVRE_IMAGE = 23,
    // Image à ranger dans l'objet du glisser miroir à la place de l'image d'origine, que Windows dessine alors (une
    // image transparente quand le partage montre lui-même celle de l'autre poste). u32 largeur, u32 hauteur, i32 x,
    // i32 y (place du curseur dans l'image), puis les points (lignes de haut en bas, couleurs multipliées par
    // l'opacité). Sans contenu : l'image d'origine est remise. Un octet : fin du glisser miroir, son objet est rendu.
    TUBE_IMAGE_MIROIR = 24,
    // Nouvelle image d'origine du glisser miroir, remplie par la source de l'autre poste après le départ : comme
    // TUBE_IMAGE_MIROIR avec du contenu, plus u32 options (IMAGE_GLISSER_CADRE) entre l'en-tête et les points.
    // Rangée dans l'objet, ou gardée pour être rendue si une autre image la remplace pour l'instant. Objet pas encore
    // tenu : le partage l'y a rangée lui-même, la cible survolée est relancée pour qu'elle la relise.
    TUBE_IMAGE_MIROIR_ORIGINE = 25,
    // Glisser miroir à mener par le processus des cibles, qui est au niveau d'intégrité ordinaire : au-dessus d'une
    // application du Windows Store, Windows ne consulte pas l'objet d'une source élevée. u32 numéro du glisser,
    // i32 x, i32 y (place de l'appui), i32 options (LANCER_…),
    // puis l'objet de données du partage marshalé (CoMarshalInterface, MSHCTX_LOCAL).
    // Un glisser encore mené par les cibles est alors abandonné.
    TUBE_GLISSER_LANCER = 26,
    // Fin décidée par le partage pour le glisser mené par les cibles : u32 numéro, i32 DRAGDROP_S_DROP ou
    // DRAGDROP_S_CANCEL ; sans effet si ce n'est plus le glisser en cours
    TUBE_GLISSER_ORDRE = 27,
    // u8 1 : l'image que l'aide de Windows dessine au-dessus des cibles est masquée, le partage montrant à la place
    // celle que l'autre poste capture dans DragVisualWindow ; u8 0 : elle est de nouveau montrée
    TUBE_MASQUER_IMAGE = 28,
    // u8 1 : l'image montrée à la place porte elle-même le signe de l'effet (IMAGE_GLISSER_SIGNE), le curseur d'un
    // glisser mené par les cibles reste la flèche ; u8 0 : curseurs habituels
    TUBE_FLECHE = 29,
} TypeTubeCibles;

// Options de TUBE_GLISSER_LANCER
#define LANCER_CURSEUR_DE_L_AUTRE 1  // glisser miroir : au-dessus des miroirs, le curseur de l'autre poste
#define LANCER_SANS_EFFET 2          // rien à donner : aucun effet permis, Windows montre le sens interdit

// Fenêtres de capture du glisser, une par écran virtuel
#define MAX_CAPTURES 8
#define TAILLE_DESCRIPTION_CAPTURE (4 + 2 * MAX_PATH * 2)

#define MAX_CIBLES 32
// Les cibles à partir de ce rang couvrent les écrans virtuels, sauf la partie visible des miroirs des fenêtres d'ici
// chez l'autre poste (cibles de refus) : elles refusent toujours le dépôt ; les autres se posent devant les miroirs
#define PREMIERE_CIBLE_ECRAN 24
// Une image Windows non compressée de 4K (33 Mo) tient, avec ses autres contenus
#define MAX_MESSAGE_TUBE_CIBLES (64u * 1024u * 1024u)

// Position d'un glisser dans une cible
typedef struct {
    uint32_t rang;
    int32_t x, y;
    uint8_t touches;
} PositionCible;

#define TAILLE_POSITION_CIBLE 13

// Contenus d'un glisser dans TUBE_ENTREE, tels que l'objet glissé les donne
typedef enum {
    CONTENU_CIBLE_FICHIERS = 1,  // bloc CF_HDROP
    CONTENU_CIBLE_TEXTE = 2,     // CF_UNICODETEXT
    CONTENU_CIBLE_HTML = 3,      // « HTML Format »
    CONTENU_CIBLE_RTF = 4,       // « Rich Text Format »
    CONTENU_CIBLE_PNG = 5,       // « PNG », lu en mémoire ou dans un flux
    CONTENU_CIBLE_DIB = 6,       // CF_DIB, seulement sans PNG
    CONTENU_CIBLE_SVG = 7,       // « image/svg+xml », lu en mémoire ou dans un flux
} ContenuCible;

#define TAILLE_ENTETE_CONTENU_CIBLE 5

// Lit le contenu qui commence en *p et avance *p après lui ; renvoie 0 à la fin ou s'il dépasse fin
static inline int lire_contenu_cible(const uint8_t **p, const uint8_t *fin, uint8_t *genre, const uint8_t **donnees,
                                     uint32_t *taille)
{
    if (fin - *p < TAILLE_ENTETE_CONTENU_CIBLE)
        return 0;
    *genre = (*p)[0];
    memcpy(taille, *p + 1, 4);
    if ((size_t)(fin - *p - TAILLE_ENTETE_CONTENU_CIBLE) < *taille)
        return 0;
    *donnees = *p + TAILLE_ENTETE_CONTENU_CIBLE;
    *p = *donnees + *taille;
    return 1;
}

static inline void ecrire_position_cible(const PositionCible *p, uint8_t tampon[TAILLE_POSITION_CIBLE])
{
    memcpy(tampon, &p->rang, 4);
    memcpy(tampon + 4, &p->x, 4);
    memcpy(tampon + 8, &p->y, 4);
    tampon[12] = p->touches;
}

static inline int lire_position_cible(const uint8_t *tampon, uint32_t taille, PositionCible *p)
{
    if (taille < TAILLE_POSITION_CIBLE)
        return 0;
    memcpy(&p->rang, tampon, 4);
    memcpy(&p->x, tampon + 4, 4);
    memcpy(&p->y, tampon + 8, 4);
    p->touches = tampon[12];
    return p->rang < MAX_CIBLES;
}

static inline int ecrire_complet(HANDLE tube, const void *donnees, DWORD taille)
{
    const uint8_t *p = donnees;
    while (taille) {
        DWORD ecrits = 0;
        if (!WriteFile(tube, p, taille, &ecrits, NULL) || !ecrits)
            return 0;
        p += ecrits;
        taille -= ecrits;
    }
    return 1;
}

static inline int lire_complet(HANDLE tube, void *donnees, DWORD taille)
{
    uint8_t *p = donnees;
    while (taille) {
        DWORD lus = 0;
        if (!ReadFile(tube, p, taille, &lus, NULL) || !lus)
            return 0;
        p += lus;
        taille -= lus;
    }
    return 1;
}

// Écrit un message en deux morceaux : l'écrivain doit être seul sur ce tube pendant l'appel. Renvoie 0 si le tube
// est fermé.
static inline int ecrire_tube_cibles(HANDLE tube, uint8_t type, const void *debut, uint32_t taille_debut,
                                     const void *suite, uint32_t taille_suite)
{
    uint8_t entete[5] = { type };
    uint32_t longueur = taille_debut + taille_suite;
    memcpy(entete + 1, &longueur, 4);
    return ecrire_complet(tube, entete, 5) && (!taille_debut || ecrire_complet(tube, debut, taille_debut)) &&
           (!taille_suite || ecrire_complet(tube, suite, taille_suite));
}

// *contenu est à libérer par free. Renvoie 0 si le tube est fermé ou le message trop long.
static inline int lire_tube_cibles(HANDLE tube, uint8_t *type, uint8_t **contenu, uint32_t *longueur)
{
    uint8_t entete[5];
    if (!lire_complet(tube, entete, 5))
        return 0;
    *type = entete[0];
    memcpy(longueur, entete + 1, 4);
    if (*longueur > MAX_MESSAGE_TUBE_CIBLES || !(*contenu = malloc(*longueur ? *longueur : 1)))
        return 0;
    if (*longueur && !lire_complet(tube, *contenu, *longueur)) {
        free(*contenu);
        return 0;
    }
    return 1;
}

#endif
