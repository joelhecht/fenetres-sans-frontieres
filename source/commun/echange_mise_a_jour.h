// Échange d'un paquet de mise à jour entre deux postes, une fois la liaison chiffrée et l'autre poste reconnu.
// Code portable : messages et contrôles. Les fichiers et la liaison sont l'affaire de l'appelant.
//
// Le poste à mettre à jour demande, l'autre répond :
//   1. demande d'un paquet, pour un système et un processeur ;
//   2. descriptif signé (paquet_signe.h), ou refus ;
//   3. demande d'un morceau, à la position voulue : c'est ainsi qu'un transfert coupé reprend où il en était ;
//   4. le morceau, puis la demande du suivant, jusqu'au dernier.
// Celui qui reçoit règle donc le débit, et rien de ce qu'il n'a pas demandé n'est écrit.
//
// Forme de l'échange 1 (VERSION_ECHANGE_MISE_A_JOUR), figée :
// deux postes de protocoles différents doivent se comprendre.
// Les messages d'un autre type sont à ignorer : ceux du partage peuvent arriver entre-temps.
#ifndef ECHANGE_MISE_A_JOUR_H
#define ECHANGE_MISE_A_JOUR_H

#include <stddef.h>
#include <stdint.h>

#include "paquet_signe.h"

// Numéros loin de ceux du partage (TypeMessage), qui changent avec le protocole. Entiers en petit-boutiste.
typedef enum {
    MESSAGE_DEMANDE_PAQUET = 1001,     // u8 système, u8 processeur (fiche_poste.h) ; la suite est ignorée
    MESSAGE_DESCRIPTIF_PAQUET = 1002,  // descriptif signé
    MESSAGE_REFUS_PAQUET = 1003,       // u8 RefusPaquet ; la suite est ignorée
    MESSAGE_DEMANDE_MORCEAU = 1004,    // u32 position dans le paquet, u32 longueur voulue ; la suite est ignorée
    MESSAGE_MORCEAU_PAQUET = 1005,     // u32 position, puis les octets
    // Hors de l'échange lui-même : pendant un partage, le poste le plus récent dit de temps en temps
    // depuis combien de millisecondes (u32 ; la suite est ignorée) il est sans clavier ni souris.
    // Une version qui ne connaît pas ce message l'ignore.
    MESSAGE_INACTIVITE = 1006,
} TypeMessageMiseAJour;

typedef enum {
    REFUS_PAS_DE_PAQUET = 1,  // aucun pour ce système et ce processeur
    REFUS_PAQUET_ILLISIBLE = 2,
} RefusPaquet;

const char *texte_refus(uint8_t refus);

// Un message plus grand que TAILLE_MORCEAU (morceaux.h) partirait découpé, sous une forme qui n'est pas figée
#define TAILLE_MORCEAU_PAQUET (32u * 1024)
#define TAILLE_DEMANDE_PAQUET 2
#define TAILLE_DEMANDE_MORCEAU 8
#define TAILLE_ENTETE_MORCEAU_PAQUET 4

void ecrire_demande_paquet(uint8_t systeme, uint8_t processeur, uint8_t message[TAILLE_DEMANDE_PAQUET]);
int lire_demande_paquet(const uint8_t *contenu, size_t longueur, uint8_t *systeme, uint8_t *processeur);

void ecrire_demande_morceau(uint32_t position, uint32_t longueur_voulue, uint8_t message[TAILLE_DEMANDE_MORCEAU]);
// Côté fournisseur. *taille reçoit le nombre d'octets à envoyer : ceux qui sont voulus, au plus TAILLE_MORCEAU_PAQUET,
// et au plus ce qui reste. Renvoie 0 si la demande est mal formée ou sort du paquet.
int lire_demande_morceau(const uint8_t *contenu, size_t longueur, uint32_t taille_paquet, uint32_t *position,
                         uint32_t *taille);

#define TAILLE_INACTIVITE 4
void ecrire_inactivite(uint32_t inactivite_ms, uint8_t message[TAILLE_INACTIVITE]);
int lire_inactivite(const uint8_t *contenu, size_t longueur, uint32_t *inactivite_ms);

// En-tête à placer devant les octets d'un morceau
void ecrire_entete_morceau_paquet(uint32_t position, uint8_t entete[TAILLE_ENTETE_MORCEAU_PAQUET]);

// Réception, sur le poste à mettre à jour
typedef struct {
    // À donner avant de commencer
    FichePoste ici;
    VersionSysteme systeme_ici;
    FichePoste acceptee;  // version que l'utilisateur a accepté d'installer
    const ClePublique *cles;
    int nb_cles;
    // État
    DescriptifPaquet descriptif;  // de taille nulle avant le descriptif
    uint32_t recus;               // octets déjà reçus, ceux d'une réception interrompue compris
} ReceptionPaquet;

// Vérifie la signature, puis que le paquet convient à ce poste et porte la version acceptée. Rien ne doit être écrit ni
// demandé avant PAQUET_ACCEPTE.
VerdictPaquet recevoir_descriptif(ReceptionPaquet *reception, const uint8_t *contenu, size_t longueur);

// Longueur du prochain morceau à demander, à la position reception->recus ; 0 s'il n'y en a plus, ou pas encore
uint32_t morceau_suivant(const ReceptionPaquet *reception);

// Renvoie les octets à écrire à la suite, *taille recevant leur nombre, et les compte comme reçus. Renvoie NULL si ce
// n'est pas exactement le morceau attendu : l'échange est alors à abandonner.
const uint8_t *recevoir_morceau(ReceptionPaquet *reception, const uint8_t *contenu, size_t longueur, uint32_t *taille);

#endif
