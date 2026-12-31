// Fichier de ce poste modifié ou créé sur l'autre : son nouveau contenu arrive par tranches dans un fichier provisoire,
// à côté de l'original, qui n'est remplacé qu'une fois tout reçu,
// et seulement s'il est toujours celui que l'autre poste connaît.
#ifndef ECRITURE_SOURCE_H
#define ECRITURE_SOURCE_H

#include "fichiers_source.h"

// Écrit une tranche ; celle de la position 0 abandonne ce qui était en cours. À la dernière, l'original est remplacé, et
// la liste suit : elle porte la taille et la date du nouveau fichier. Un seul fil à la fois.
// Un fichier créé sur l'autre poste ne prend jamais la place d'un autre.
EtatRenvoi ecrire_tranche_source(FichiersSource *source, const TrancheModifiee *tranche);
// L'autre poste a créé cet élément dans un dossier de la liste :
// un dossier est créé ici, un fichier attend son contenu. rang reçoit sa place dans la liste.
EtatRenvoi creer_element_source(FichiersSource *source, const ElementCree *element, uint32_t *rang);
// Efface le fichier provisoire en cours, s'il y en a un
void abandonner_ecriture_source(void);

#endif
