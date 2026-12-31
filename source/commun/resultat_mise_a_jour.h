// Résultat d'une mise à jour, à montrer à l'utilisateur :
// ce poste a changé de version, ou garde l'ancienne, et pourquoi.
// Code portable.
//
// Texte en UTF-8, une ligne « clé=valeur » par renseignement :
//   version=0.10.0    celle du paquet
//   depuis=0.9.0      celle qui était en place, ou 0.0.0
//   issue=reussie     ou annulee (l'ancienne version est en place), ou perdue (aucune ne marche)
//   raison=…          vide après une réussite
// Écrit par le paquet, donc par la version la plus récente, et lu par l'ancienne quand la nouvelle n'a pas tenu : cette
// forme ne change plus (tests/test_formes_figees.c). Une clé inconnue est ignorée.
#ifndef RESULTAT_MISE_A_JOUR_H
#define RESULTAT_MISE_A_JOUR_H

#include <stddef.h>

#include "fiche_poste.h"

#define TAILLE_RAISON_MISE_A_JOUR 160
#define TAILLE_TEXTE_RESULTAT 512

typedef enum {
    INSTALLATION_REUSSIE,
    INSTALLATION_ANNULEE,
    INSTALLATION_PERDUE,
    NB_ISSUES_INSTALLATION
} IssueInstallation;

typedef struct {
    FichePoste version, depuis;  // seuls les trois numéros comptent
    IssueInstallation issue;
    char raison[TAILLE_RAISON_MISE_A_JOUR];
} ResultatMiseAJour;

// Renvoie la longueur du texte
size_t ecrire_resultat(const ResultatMiseAJour *resultat, char texte[TAILLE_TEXTE_RESULTAT]);
// Renvoie 0 s'il manque la version ou l'issue, ou si l'une des deux est illisible
int lire_resultat(const char *texte, ResultatMiseAJour *resultat);

#endif
