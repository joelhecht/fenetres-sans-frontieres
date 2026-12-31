// Contenu d'une fenêtre découpé en tuiles : seules les tuiles changées depuis le contenu précédent sont envoyées,
// chacune compressée par LZ4. Les tuiles sont repérées dans la fenêtre : une fenêtre déplacée sans que son contenu
// change ne produit donc aucune tuile. Code portable. Images en BGRA, 4 octets par pixel, lignes de haut en bas.
//
// Contenu d'un message MESSAGE_IMAGE :
//   u64 identifiant de la fenêtre, u16 largeur de l'image, u16 hauteur de l'image, u16 nombre de tuiles,
//   puis par tuile : u16 x, u16 y, u16 largeur, u16 hauteur, u32 taille compressée, octets compressés
//   (les lignes de la tuile mises bout à bout)
#ifndef TUILES_H
#define TUILES_H

#include <stddef.h>
#include <stdint.h>

#define COTE_TUILE 64
#define DIMENSION_MAX_IMAGE 16384

// Taille du tampon qui suffit dans le pire cas pour encoder une image de ces dimensions
size_t taille_max_message_image(uint32_t largeur, uint32_t hauteur);

// Encode les tuiles de image qui diffèrent de precedente (toutes si precedente est NULL).
// Renvoie la taille du message, ou 0 si aucune tuile n'a changé ou si le tampon est trop petit.
size_t encoder_image(uint64_t identifiant, const uint8_t *image, const uint8_t *precedente, uint32_t largeur,
                     uint32_t hauteur, size_t pas, uint8_t *tampon, size_t taille, uint32_t *nb_tuiles);

// Compte les tuiles de image qui diffèrent de precedente (toutes si precedente est NULL), et le nombre de tuiles de
// l'image dans total.
uint32_t compter_tuiles_changees(const uint8_t *image, const uint8_t *precedente, uint32_t largeur, uint32_t hauteur,
                                 size_t pas, uint32_t *total);

// Lit l'en-tête d'un message image. Renvoie 0 s'il est invalide.
int lire_entete_image(const uint8_t *message, size_t taille, uint64_t *identifiant, uint32_t *largeur,
                      uint32_t *hauteur);

// Applique les tuiles du message à une image de destination aux dimensions annoncées par le message.
// Tout est vérifié avant écriture ; renvoie 0 si le message est invalide (la destination peut alors
// avoir reçu une partie des tuiles).
int appliquer_image(const uint8_t *message, size_t taille, uint8_t *destination, size_t pas);

#endif
