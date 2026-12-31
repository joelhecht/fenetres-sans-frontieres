// Versions des deux postes pour la page Mises à jour du panneau : textes et action possible, sans fenêtre.
#ifndef VERSIONS_MONTREES_H
#define VERSIONS_MONTREES_H

#include <windows.h>

#include "diagnostic_poste.h"
#include "etat_liaison.h"
#include "textes.h"

typedef struct {
    Verdict verdict;
    int proposee;  // une version plus récente peut être acceptée ici
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_TEXTE_MONTRE];
} VersionsMontrees;

// Carte du site officiel, et ce que fait son bouton
typedef enum { ACTION_SITE_CHERCHER, ACTION_SITE_INSTALLER } ActionSite;
typedef struct {
    ActionSite action;
    int possible;  // le bouton est éteint sinon
    int en_cours;  // recherche ou téléchargement : l'état change sans cesse
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_TEXTE_MONTRE];
} SiteMontre;
void composer_site(const EtatLiaison *etat, const FichePoste *ici, SiteMontre *montre);

// etat : NULL si le partage ne répond pas ; ici : programme de ce poste ; ce_poste : son nom
void composer_versions(const EtatLiaison *etat, const FichePoste *ici, const WCHAR *ce_poste, VersionsMontrees *montrees);

#endif
