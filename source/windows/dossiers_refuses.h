// Dossiers jamais donnés en entier à l'autre poste : il pourrait en renommer ou en effacer le contenu.
// Leurs fichiers, et leurs dossiers ordinaires, se donnent toujours.
#ifndef DOSSIERS_REFUSES_H
#define DOSSIERS_REFUSES_H

#include <windows.h>

// Pourquoi un élément copié ou glissé ici n'est pas donné à l'autre poste
typedef enum {
    DON_PERMIS = 0,
    DON_REFUSE_RACINE = 1,    // lecteur entier, ou partage réseau entier
    DON_REFUSE_SENSIBLE = 2,  // Windows, comptes des utilisateurs, programmes et leurs données
    DON_REFUSE_TROP = 3,      // plus de MAX_FICHIERS_PRESSE_PAPIERS éléments en tout
} RefusDeDon;

// chemin : celui d'un dossier. Un lien vers un dossier est permis, son contenu n'étant jamais suivi.
RefusDeDon refus_du_dossier(const WCHAR *chemin);

#endif
