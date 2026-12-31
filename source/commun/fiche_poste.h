// Fiche d'un poste : version de son programme, système et processeur. Elle est dans le bonjour, juste après la version du
// protocole, et se lit même quand l'autre poste a un autre protocole : elle dira quel paquet peut le mettre à jour.
// Code portable.
//
// Forme, qui ne change plus (tests/test_formes_figees.c), entiers en petit-boutiste :
//   u16 longueur de la suite, u16 majeure, u16 mineure, u16 correctif, u8 système, u8 processeur,
//   u8 échange de mise à jour
// Une version ultérieure ne peut qu'ajouter des champs à la fin ; la longueur permet de les sauter sans les connaître.
#ifndef FICHE_POSTE_H
#define FICHE_POSTE_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SYSTEME_INCONNU = 0,
    SYSTEME_WINDOWS = 1,
    SYSTEME_LINUX = 2,
} SystemePoste;

typedef enum {
    PROCESSEUR_INCONNU = 0,
    PROCESSEUR_X64 = 1,
    PROCESSEUR_ARM64 = 2,
} ProcesseurPoste;

// Version de l'échange par lequel un poste se met à jour auprès de l'autre : messages, descriptif du paquet et signature.
// Elle est distincte de VERSION_PROTOCOLE, qui diffère justement quand une mise à jour est nécessaire. Entre deux postes,
// la plus petite des deux compte : le plus récent parle celle du plus ancien.
// 0 : ce programme ne sait ni demander ni fournir de mise à jour. 1 : echange_mise_a_jour.h.
#define VERSION_ECHANGE_MISE_A_JOUR 1

// Un système ou un processeur reçu peut être hors de ces listes : l'autre poste est peut-être plus récent
typedef struct {
    uint16_t majeure, mineure, correctif;
    uint8_t systeme;              // SystemePoste ; SYSTEME_INCONNU : fiche non reçue
    uint8_t processeur;           // ProcesseurPoste
    uint8_t echange_mise_a_jour;  // VERSION_ECHANGE_MISE_A_JOUR de son programme
} FichePoste;

// Le processeur est celui pour lequel ce programme est compilé
FichePoste fiche_de_ce_programme(void);

#define TAILLE_FICHE 11  // longueur comprise
void ecrire_fiche(const FichePoste *fiche, uint8_t tampon[TAILLE_FICHE]);
// Renvoie le nombre d'octets de la fiche, champs inconnus compris, ou 0 si elle est mal formée : *fiche est alors vide
size_t lire_fiche(const uint8_t *tampon, size_t taille, FichePoste *fiche);

int fiche_connue(const FichePoste *fiche);
// Négatif si a est plus ancienne que b, nul si elles portent le même numéro, positif sinon
int comparer_versions(const FichePoste *a, const FichePoste *b);

#define TAILLE_NUMERO_VERSION 18  // « 65535.65535.65535 »
void ecrire_numero_version(const FichePoste *fiche, char texte[TAILLE_NUMERO_VERSION]);
// « version 0.9.0, Windows x64, échange de mise à jour 1 », pour le journal
#define TAILLE_TEXTE_FICHE 112
void decrire_fiche(const FichePoste *fiche, char texte[TAILLE_TEXTE_FICHE]);

#endif
