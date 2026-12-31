// Grands messages découpés en morceaux, pour que les petits (souris, clavier) passent entre deux morceaux au lieu
// d'attendre la fin d'une image de plusieurs mégaoctets. Code portable.
//
// Contenu d'un message MESSAGE_MORCEAU :
//   u16 type du message entier, u32 longueur du message entier, u32 position du morceau dans le message,
//   puis les octets du morceau.
// Les morceaux d'un message arrivent dans l'ordre, sans morceau d'un autre grand message entre eux ; d'autres
// messages, entiers, peuvent s'intercaler.
#ifndef MORCEAUX_H
#define MORCEAUX_H

#include <stddef.h>
#include <stdint.h>

#define TAILLE_ENTETE_MORCEAU 10
// Au-delà, un message part en morceaux de cette taille
#define TAILLE_MORCEAU (64u * 1024u)

typedef struct {
    uint16_t type;
    uint32_t longueur_totale, position;
} EnteteMorceau;

void ecrire_entete_morceau(const EnteteMorceau *entete, uint8_t tampon[TAILLE_ENTETE_MORCEAU]);

// Message en cours de réassemblage
typedef struct {
    uint8_t *tampon;
    uint32_t capacite;
    uint16_t type;
    uint32_t longueur_totale, recus;
    int en_cours;
} Assemblage;

// Ajoute un morceau reçu. Renvoie 1 quand le message est complet : *type, *message et *longueur le désignent,
// jusqu'au prochain appel. Renvoie 0 s'il manque encore des morceaux, et -1 pour un morceau incohérent (en-tête
// invalide, message trop grand, vide ou lui-même un morceau, morceau hors de sa place) : ce qui était assemblé est
// abandonné. Un morceau en position 0 recommence un message.
int assembler_morceau(Assemblage *a, const uint8_t *contenu, uint32_t longueur, uint16_t *type,
                      const uint8_t **message, uint32_t *longueur_message);

// Abandonne le message en cours (après une coupure), en gardant le tampon
void abandonner_assemblage(Assemblage *a);
void liberer_assemblage(Assemblage *a);

#endif
