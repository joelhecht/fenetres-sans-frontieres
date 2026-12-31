// Clé privée de signature : fichier protégé par un mot de passe, et signature d'un descriptif de paquet.
// Code portable, propre à l'outil de signature : le programme du partage ne contient que des clés publiques.
//
// La clé qui protège le fichier est tirée du mot de passe par Argon2id : chaque mot de passe essayé demande
// de la mémoire et du temps, même à qui aurait volé le fichier. Forme du fichier, entiers en petit-boutiste :
//   16 octets de marque, u32 blocs et u32 passes d'Argon2id, 16 octets de sel, 24 octets de nonce, clé publique,
//   16 octets de contrôle, puis les 32 octets de la graine, chiffrés. Tout ce qui précède la graine est authentifié.
#ifndef CLE_PRIVEE_H
#define CLE_PRIVEE_H

#include <stddef.h>
#include <stdint.h>

#include "paquet_signe.h"

#define TAILLE_FICHIER_CLE 144
#define TAILLE_ALEA_CLE 72  // graine, sel et nonce

typedef struct {
    uint32_t blocs;  // de 1 Kio
    uint32_t passes;
} CoutMotDePasse;

// Pour les vraies clés : 256 Mio, trois passes
#define COUT_HABITUEL ((CoutMotDePasse){ 256 * 1024, 3 })

typedef struct {
    uint8_t secrete[64];
    ClePublique publique;
} ClesSignature;

typedef enum {
    CLE_OUVERTE,
    CLE_FICHIER_INCONNU,  // pas un fichier de clé
    CLE_REFUSEE,          // mauvais mot de passe, ou fichier abîmé
    CLE_SANS_MEMOIRE,
} OuvertureCle;

// alea : tiré au hasard, effacé ensuite par l'appelant. Renvoie 0 si la mémoire manque.
int creer_cle_privee(const uint8_t alea[TAILLE_ALEA_CLE], const char *mot_de_passe, CoutMotDePasse cout,
                     uint8_t fichier[TAILLE_FICHIER_CLE], ClePublique *publique);

// En cas de succès, *cles est à effacer après usage par effacer_cles
OuvertureCle ouvrir_cle_privee(const uint8_t *fichier, size_t taille, const char *mot_de_passe, ClesSignature *cles);
void effacer_cles(ClesSignature *cles);

// Renvoie la taille du descriptif signé, ou 0 si le descriptif est trop grand
size_t signer_descriptif(const ClesSignature *cles, const uint8_t *descriptif, size_t taille,
                         uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE]);

#endif
