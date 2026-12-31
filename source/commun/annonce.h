// Annonce d'un poste qui cherche l'autre : un message UDP diffusé sur le réseau local, sur PORT_ANNONCES, le même pour
// tous les postes. Elle dit le port TCP où joindre son auteur, propre à chaque poste. Code portable.
// Elle ne donne qu'une adresse à tenter : la poignée de main chiffrée reste seule juge de l'identité du poste.
//   4 octets « PFEN », u32 version du protocole en petit-boutiste, u8 longueur du nom, puis le nom en UTF-8, sans
//   zéro final, puis u16 port TCP en petit-boutiste, absent quand c'est PORT_PARTAGE : les versions qui ne le
//   connaissent pas lisent alors le message
#ifndef ANNONCE_H
#define ANNONCE_H

#include <stddef.h>
#include <stdint.h>

#include "protocole.h"

#define PORT_ANNONCES PORT_PARTAGE
#define TAILLE_MAX_ANNONCE (4 + 4 + 1 + TAILLE_MAX_NOM_POSTE - 1 + 2)

// Renvoie la taille écrite, 0 si le nom est vide ou trop long, ou si le tampon est trop petit
size_t ecrire_annonce(const char *nom, uint16_t port, uint8_t *tampon, size_t taille);
// Renvoie 0 si le message n'est pas une annonce bien formée. nom reçoit le nom terminé par un zéro.
int lire_annonce(const uint8_t *message, size_t taille, char *nom, size_t taille_nom, uint16_t *port,
                 uint32_t *version);

// Question « qui est là ? », diffusée par la fenêtre des postes, et réponse de chaque partage, envoyée à son auteur
// qu'il cherche l'autre poste ou non :
//   question : 4 octets « PFEQ », u32 version
//   réponse : 4 octets « PFER », u32 version, u8 longueur du nom, nom, u8 état (EtatPresence), u8 longueur du nom
//   du poste lié (0 sauf PRESENCE_LIE), ce nom, puis le port TCP comme dans l'annonce
typedef enum {
    PRESENCE_LIBRE = 0,  // il cherche l'autre poste
    PRESENCE_LIE = 1,
    PRESENCE_PAUSE = 2,  // service en pause
} EtatPresence;

#define TAILLE_QUESTION 8
#define TAILLE_MAX_REPONSE (4 + 4 + 2 * TAILLE_MAX_NOM_POSTE + 1 + 2)

size_t ecrire_question(uint8_t *tampon, size_t taille);
int lire_question(const uint8_t *message, size_t taille, uint32_t *version);
// Renvoie la taille écrite, 0 si un nom est vide ou trop long (lie_a vide sauf pour PRESENCE_LIE) ou si le tampon est
// trop petit
size_t ecrire_reponse(const char *nom, EtatPresence etat, const char *lie_a, uint16_t port, uint8_t *tampon,
                      size_t taille);
int lire_reponse(const uint8_t *message, size_t taille, char nom[TAILLE_MAX_NOM_POSTE], EtatPresence *etat,
                 char lie_a[TAILLE_MAX_NOM_POSTE], uint16_t *port, uint32_t *version);

#endif
