// Fichiers de ce poste qu'un programme de l'autre poste garde ouverts : ils sont tenus ouverts ici aussi, avec les mêmes
// interdictions, comme sur un partage réseau. La lecture reste toujours permise : le partage en a besoin.
#ifndef TENUE_ORIGINAUX_H
#define TENUE_ORIGINAUX_H

#include <windows.h>

#include "presse_papiers.h"

// Change ce qui est interdit (InterditTenue) sur l'original ; 0 le rend. chemin peut être NULL pour le rendre.
void tenir_original(const TenueOriginal *tenue, const WCHAR *chemin);
// Un programme d'ici empêchait de tenir certains originaux : nouvel essai. Renvoie le nombre de ceux qui attendent encore.
int retenter_tenues(void);
// Le temps de remplacer l'original par la version de l'autre poste
void lacher_original(uint32_t numero_annonce, uint32_t rang);
void reprendre_original(uint32_t numero_annonce, uint32_t rang);
// Le temps de renommer ou d'effacer cet élément, et ce qu'il contient ; il se trouve ensuite à nouveau, NULL sinon
void lacher_tenues_dans(const WCHAR *ancien);
void reprendre_tenues_dans(const WCHAR *ancien, const WCHAR *nouveau);
// Effacé : un fichier de ce nom qui reviendrait n'a pas à être tenu
void oublier_tenues_dans(const WCHAR *chemin);
// Fin de session, ou coupure assez longue pour que le partage abandonne aussi les écrans virtuels : tout est rendu, et oublié.
// D'ici là, rien ne dit que l'autre poste a refermé. À la reprise, il redit ce qu'il tient, et ce qu'il ne tient plus.
void rendre_originaux(void);

#endif
