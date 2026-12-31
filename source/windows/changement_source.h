// Fichiers et dossiers de ce poste renommés, déplacés ou effacés sur l'autre : le même changement est fait ici.
// Rien n'est jamais écrasé, et ce qui est effacé va à la corbeille.
#ifndef CHANGEMENT_SOURCE_H
#define CHANGEMENT_SOURCE_H

#include "fichiers_source.h"

// Toutes les listes données à l'autre poste : un même original peut figurer dans plusieurs, et les chemins y suivent
typedef struct {
    FichiersSource *const *listes;
    int nombre;
} ListesDonnees;

// source : liste de l'élément. dossier : celle du dossier où il va, NULL si elle est inconnue.
EtatRenvoi deplacer_element_source(const ElementDeplace *element, const FichiersSource *source,
                                   const FichiersSource *dossier, ListesDonnees toutes);
// Refusé si le fichier, ou quelque chose dans le dossier, n'est plus celui que l'autre poste connaît
EtatRenvoi effacer_element_source(const ElementEfface *element, const FichiersSource *source, ListesDonnees toutes);

#endif
