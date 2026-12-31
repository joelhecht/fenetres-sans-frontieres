// Encodage et décodage H.264 du contenu des fenêtres (video.h), par Media Foundation.
// Un encodeur ou un décodeur ne sert qu'à un fil à la fois.
#ifndef VIDEO_WINDOWS_H
#define VIDEO_WINDOWS_H

#include <stddef.h>
#include <stdint.h>

typedef struct EncodeurVideo EncodeurVideo;
typedef struct DecodeurVideo DecodeurVideo;

// Encodeur pour des images de largeur × hauteur : le flux a ces dimensions arrondies au pair au-dessus.
// L'encodeur matériel de la carte graphique est pris d'abord, celui de Windows (logiciel) à défaut.
// Renvoie NULL si aucun n'est utilisable.
EncodeurVideo *ouvrir_encodeur_video(uint32_t largeur, uint32_t hauteur);
void fermer_encodeur_video(EncodeurVideo *encodeur);
// « matériel » ou « logiciel », suivi du nom de l'encodeur
const char *decrire_encodeur_video(const EncodeurVideo *encodeur);

// Encode une image BGRA de la taille donnée à l'ouverture. Le paquet produit est recopié dans *paquet, agrandi au
// besoin ; *cle dit s'il se décode seul. Renvoie sa taille, 0 si l'encodeur n'a encore rien rendu, ou -1 si
// l'encodeur est hors d'usage : il faut alors le fermer.
long encoder_video(EncodeurVideo *encodeur, const uint8_t *image, size_t pas, uint8_t **paquet, size_t *capacite,
                   int *cle);

// Décodeur d'un flux de largeur × hauteur (dimensions de la fenêtre). Renvoie NULL s'il ne peut pas être créé.
DecodeurVideo *ouvrir_decodeur_video(uint32_t largeur, uint32_t hauteur);
void fermer_decodeur_video(DecodeurVideo *decodeur);

// Décode un paquet. Renvoie 1 si une image est prête (copier_image_decodee), 0 sinon.
int decoder_video(DecodeurVideo *decodeur, const uint8_t *paquet, size_t taille);

// Écrit la dernière image décodée en BGRA opaque dans destination : largeur × hauteur points, ceux de l'ouverture
void copier_image_decodee(DecodeurVideo *decodeur, uint8_t *destination, size_t pas);

#endif
