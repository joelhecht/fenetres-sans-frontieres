// Paquet de mise à jour signé : son descriptif, la signature du descriptif et les contrôles à passer avant d'installer.
// Code portable.
//
// Seul le descriptif est signé. Il donne la taille et l'empreinte du paquet, vérifiées une fois celui-ci reçu.
// Un descriptif signé tient dans TAILLE_MAX_DESCRIPTIF_SIGNE octets, entiers en petit-boutiste :
//   64 octets de signature (Ed25519 avec BLAKE2b), qui porte sur une étiquette puis sur toute la suite ;
//   fiche du programme contenu dans le paquet (fiche_poste.h) ;
//   u32 protocole de ce programme, u16 × 3 version minimale du système, u32 taille du paquet,
//   32 octets d'empreinte BLAKE2b du paquet, u8 longueur des arguments, arguments de lancement en UTF-8 ;
//   facultatif : u8 longueur du nom de la version minimale du système, nom en UTF-8, à montrer à l'utilisateur.
// Une version ultérieure ne peut qu'ajouter des champs à la fin, signés eux aussi : ils sont ignorés ici.
//
// Ordre des contrôles : lire_descriptif_signe, juger_descriptif, puis verifier_contenu sur le paquet reçu.
#ifndef PAQUET_SIGNE_H
#define PAQUET_SIGNE_H

#include <stddef.h>
#include <stdint.h>

#include "fiche_poste.h"

#define TAILLE_SIGNATURE 64
#define TAILLE_CLE_PUBLIQUE 32
#define TAILLE_EMPREINTE 32
#define TAILLE_MAX_ARGUMENTS 200
#define TAILLE_MAX_NOM_SYSTEME 40
#define TAILLE_MAX_DESCRIPTIF 448
#define TAILLE_MAX_DESCRIPTIF_SIGNE (TAILLE_SIGNATURE + TAILLE_MAX_DESCRIPTIF)
#define TAILLE_MAX_PAQUET (64u * 1024 * 1024)

typedef struct {
    uint8_t octets[TAILLE_CLE_PUBLIQUE];
} ClePublique;

// Clés publiques du projet, inscrites dans le programme : celle en service, puis celle de secours (cles_du_projet.c)
#define NB_CLES_DU_PROJET 2
extern const ClePublique CLES_DU_PROJET[NB_CLES_DU_PROJET];

// Une clé dont tous les octets sont nuls est une place libre. Renvoie 0 s'il n'y a qu'elles : tout paquet est refusé.
int cles_inscrites(const ClePublique *cles, int nb_cles);

// Sous Windows : 10, 0, puis le numéro de construction
typedef struct {
    uint16_t majeure, mineure, construction;
} VersionSysteme;

typedef struct {
    FichePoste fiche;  // programme contenu dans le paquet
    uint32_t protocole;
    VersionSysteme systeme_minimal;
    uint32_t taille;
    uint8_t empreinte[TAILLE_EMPREINTE];
    char arguments[TAILLE_MAX_ARGUMENTS + 1];  // sans caractère de contrôle
    // « Windows 11 24H2 » : inconnu de ce programme si ce système est sorti après lui ; vide s'il n'est pas donné
    char nom_systeme[TAILLE_MAX_NOM_SYSTEME + 1];
} DescriptifPaquet;

typedef enum {
    PAQUET_ACCEPTE,
    PAQUET_SIGNATURE_REFUSEE,  // descriptif signé par aucune des clés, ou modifié depuis
    PAQUET_MAL_FORME,          // signé, mais illisible par ce programme
    PAQUET_AUTRE_SYSTEME,      // autre système ou autre processeur
    PAQUET_PAS_PLUS_RECENT,
    PAQUET_SYSTEME_TROP_ANCIEN,
    PAQUET_VERSION_NON_ACCEPTEE,  // autre version que celle acceptée par l'utilisateur (echange_mise_a_jour.h)
    PAQUET_ABIME,  // taille ou empreinte différente de celle du descriptif, ou paquet illisible
} VerdictPaquet;

// Pour le journal
const char *texte_verdict(VerdictPaquet verdict);

// Renvoie la taille écrite, ou 0 si un champ est hors de ses bornes
size_t ecrire_descriptif(const DescriptifPaquet *descriptif, uint8_t tampon[TAILLE_MAX_DESCRIPTIF]);

// Ce que la signature couvre : l'étiquette de l'échange, puis le descriptif
#define TAILLE_MAX_MESSAGE_A_SIGNER (64 + TAILLE_MAX_DESCRIPTIF)
size_t ecrire_message_a_signer(const uint8_t *descriptif, size_t taille, uint8_t message[TAILLE_MAX_MESSAGE_A_SIGNER]);

// Vérifie la signature avec chacune des clés, avant de lire quoi que ce soit du descriptif.
// Une clé dont tous les octets sont nuls est une place libre : elle est écartée.
// *descriptif n'est rempli que si le résultat est PAQUET_ACCEPTE.
VerdictPaquet lire_descriptif_signe(const uint8_t *octets, size_t taille, const ClePublique *cles, int nb_cles,
                                    DescriptifPaquet *descriptif);

// Le paquet convient-il à ce poste ? Un numéro inférieur ou égal à celui en place est refusé : une ancienne version,
// signée mais fautive, ne peut pas être imposée.
VerdictPaquet juger_descriptif(const DescriptifPaquet *descriptif, const FichePoste *ici,
                               const VersionSysteme *systeme_ici);

// Lit la suite du paquet : renvoie le nombre d'octets lus, 0 à la fin, un nombre négatif en cas d'erreur
typedef int (*LirePaquet)(void *contexte, uint8_t *tampon, int taille);

// Lit tout le paquet. Renvoie 0 s'il est vide, illisible ou plus grand que TAILLE_MAX_PAQUET.
int calculer_empreinte(LirePaquet lire, void *contexte, uint32_t *taille, uint8_t empreinte[TAILLE_EMPREINTE]);

// PAQUET_ACCEPTE ou PAQUET_ABIME
VerdictPaquet verifier_contenu(const DescriptifPaquet *descriptif, LirePaquet lire, void *contexte);

#endif
