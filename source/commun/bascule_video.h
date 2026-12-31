// Choix, fenêtre par fenêtre, entre tuiles et flux vidéo selon la part de l'image qui change. Code portable : les
// instants sont donnés en millisecondes par l'appelant.
//
// Passage en vidéo : sur la dernière seconde, en moyenne au moins BASCULE_PART_ENTREE pour mille de tuiles changées
// à chaque image, pour une fenêtre assez grande, qui livre ses images vite : au moins BASCULE_IMAGES_MIN, ou au moins
// BASCULE_IMAGES_SATUREES sans aucun tour sans image nouvelle. Dans ce second cas, c'est l'envoi qui ne suit pas
// (en tuiles, une grande image prend plus de 100 ms) : les images de la fenêtre arrivent plus vite qu'il ne les prend.
// Retour aux tuiles, après au moins BASCULE_DUREE_MIN_MS en vidéo : plus aucune image depuis BASCULE_IMMOBILE_MS
// (l'appelant renvoie alors une image entière nette), ou chaque image sous BASCULE_PART_SORTIE pour mille depuis
// BASCULE_FAIBLE_MS.
// Une image d'une nouvelle taille part toujours en tuiles, et la règle repart sans passé : un flux vidéo demande un
// encodeur par taille, dont l'ouverture prend 200 à 500 ms (constaté, sonde_encodeur_etirement). Une fenêtre qu'on
// étire reste donc en tuiles.
#ifndef BASCULE_VIDEO_H
#define BASCULE_VIDEO_H

#include <stdint.h>

#define BASCULE_FENETRE_MS 1000
#define BASCULE_IMAGES_MIN 8
#define BASCULE_IMAGES_SATUREES 4
#define BASCULE_PART_ENTREE 250
#define BASCULE_PART_SORTIE 50
#define BASCULE_LARGEUR_MIN 320
#define BASCULE_HAUTEUR_MIN 240
#define BASCULE_IMMOBILE_MS 300
#define BASCULE_FAIBLE_MS 2000
#define BASCULE_DUREE_MIN_MS 2000
// Images retenues pour la moyenne : bien plus qu'une seconde d'images à 60 par seconde
#define BASCULE_MAX_IMAGES 128

typedef struct {
    uint64_t instants[BASCULE_MAX_IMAGES];
    uint16_t parts[BASCULE_MAX_IMAGES];  // pour mille de tuiles changées
    int nb, prochaine;
    uint32_t largeur, hauteur;  // de la dernière image, 0 si aucune
    int en_video;
    uint64_t debut_video, derniere_image;
    uint64_t derniere_absence;  // dernier tour sans image nouvelle, 0 si aucun
    // Instant de la première image d'une suite d'images sous BASCULE_PART_SORTIE, 0 hors d'une telle suite
    uint64_t debut_faible;
} BasculeVideo;

// Remet la règle à zéro : fenêtre en tuiles, sans passé.
void initialiser_bascule(BasculeVideo *b);

// Note une image nouvelle et renvoie 1 si elle doit partir en vidéo, 0 en tuiles. changees et total : tuiles
// changées depuis l'image précédente, et nombre de tuiles de l'image.
int bascule_image(BasculeVideo *b, uint64_t maintenant, uint32_t largeur, uint32_t hauteur, uint32_t changees,
                  uint32_t total);

// Note un tour sans image nouvelle. Renvoie 1 si la fenêtre, en vidéo, est immobile depuis assez longtemps pour
// revenir aux tuiles ; la règle la compte alors en tuiles.
int bascule_immobile(BasculeVideo *b, uint64_t maintenant);

#endif
