// Postes appairés : ceux dont l'utilisateur a confirmé le code, reconnus ensuite à leur clé publique d'identité.
// Code portable. Le fichier est un texte UTF-8, une ligne par poste :
//   <clé publique en 64 chiffres hexadécimaux> <date AAAA-MM-JJ> <nom du poste, jusqu'à la fin de la ligne>
// Un « - » devant la clé marque un poste suspendu : connu, mais ses liaisons sont refusées jusqu'à sa reprise.
// Les lignes vides et celles qui commencent par # sont ignorées ; les fins de ligne Windows sont acceptées.
#ifndef POSTES_APPAIRES_H
#define POSTES_APPAIRES_H

#include <stddef.h>
#include <stdint.h>

#include "chiffrement.h"
#include "protocole.h"

#define MAX_POSTES_APPAIRES 32
#define TAILLE_DATE 11  // AAAA-MM-JJ et zéro final
#define TAILLE_LIGNE_POSTE (1 + 2 * TAILLE_CLE + 1 + (TAILLE_DATE - 1) + 1 + (TAILLE_MAX_NOM_POSTE - 1) + 1)

typedef struct {
    uint8_t cle[TAILLE_CLE];
    char date[TAILLE_DATE];
    char nom[TAILLE_MAX_NOM_POSTE];
    uint8_t suspendu;
} PosteAppaire;

typedef struct {
    int nombre;
    PosteAppaire postes[MAX_POSTES_APPAIRES];
} PostesAppaires;

// Renvoie 0 si une ligne est mal formée ou s'il y a trop de postes : le fichier est alors refusé en entier, pour
// que l'erreur se voie. *ligne_fautive reçoit son numéro, à partir de 1.
int lire_postes_appaires(const char *texte, size_t taille, PostesAppaires *liste, int *ligne_fautive);
// Renvoie le nombre d'octets écrits, ou 0 si le tampon est trop petit
size_t ecrire_postes_appaires(const PostesAppaires *liste, char *tampon, size_t taille);
size_t taille_max_postes_appaires(void);

// Renvoie NULL si la clé est inconnue
const PosteAppaire *chercher_poste_appaire(const PostesAppaires *liste, const uint8_t cle[TAILLE_CLE]);
// Ajoute le poste, ou remplace l'entrée qui a la même clé ou le même nom : un poste qui revient avec une autre clé
// fait oublier l'ancienne. Renvoie 0 si la liste est pleine, ou si le nom ou la date ne conviennent pas.
// Le poste ajouté n'est pas suspendu.
int ajouter_poste_appaire(PostesAppaires *liste, const uint8_t cle[TAILLE_CLE], const char *nom, const char *date);
// Renvoie 0 si la clé est inconnue
int suspendre_poste_appaire(PostesAppaires *liste, const uint8_t cle[TAILLE_CLE], int suspendu);
// Retire le poste, en gardant l'ordre des autres. Renvoie 0 si la clé est inconnue.
int retirer_poste_appaire(PostesAppaires *liste, const uint8_t cle[TAILLE_CLE]);

#endif
