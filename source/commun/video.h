// Contenu d'une fenêtre qui change beaucoup (vidéo, animation) envoyé en flux vidéo H.264 plutôt qu'en tuiles. Code
// portable : seul l'en-tête du message est lu et écrit ici, l'encodage et le décodage sont propres au système.
//
// Contenu d'un message MESSAGE_VIDEO :
//   u64 identifiant de la fenêtre, u16 largeur de l'image, u16 hauteur de l'image, u8 drapeaux (VIDEO_…),
//   puis un paquet H.264 (flux « Annex B » : codes de départ 00 00 00 01) qui code une image entière.
// La largeur et la hauteur sont celles de la fenêtre ; le flux peut être un peu plus grand (dimensions paires) :
// le destinataire n'en garde que le coin haut gauche.
#ifndef VIDEO_H
#define VIDEO_H

#include <stddef.h>
#include <stdint.h>

#define TAILLE_ENTETE_VIDEO 13
// Le paquet se décode seul : le flux de cette fenêtre (re)commence ici
#define VIDEO_CLE 1

typedef struct {
    uint64_t identifiant;
    uint32_t largeur, hauteur;
    uint8_t drapeaux;
} EnteteVideo;

// Écrit l'en-tête dans tampon, qui doit avoir TAILLE_ENTETE_VIDEO octets ; le paquet suit. Renvoie 0 si les
// dimensions sont invalides.
int ecrire_entete_video(const EnteteVideo *entete, uint8_t *tampon);

// Lit l'en-tête d'un message, et désigne le paquet qui le suit. Renvoie 0 si le message est invalide : trop court,
// dimensions nulles ou trop grandes, paquet vide.
int lire_entete_video(const uint8_t *message, size_t taille, EnteteVideo *entete, const uint8_t **paquet,
                      size_t *taille_paquet);

#endif
