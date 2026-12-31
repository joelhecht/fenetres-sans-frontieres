// Listes des boutons des fenêtres de l'autre poste (liste_bouton.h), données à l'Explorateur pour les boutons de leurs
// miroirs. Un fil à part les inscrit : l'Explorateur peut faire attendre.
#ifndef INSCRIPTION_LISTES_H
#define INSCRIPTION_LISTES_H

#include "liste_bouton.h"

#include <windows.h>

// Un élément choisi lance icone_partage.exe avec cette option, puis l'identifiant de la fenêtre, le numéro de la liste et le
// rang de l'élément
#define OPTION_ELEMENT_LISTE L"--element-liste"

int demarrer_inscription_listes(void);
// Retire toutes les listes inscrites
void arreter_inscription_listes(void);
// Liste à montrer pour les miroirs de cette identité d'application ; elle remplace la précédente, et une liste vide la
// retire. icone (BGRA, côté donné, 0 : aucune) sert aux éléments qui n'en ont pas. Tout est copié ; appelable depuis
// n'importe quel fil, sans attente.
void inscrire_liste_miroir(const WCHAR *application, const ListeBouton *liste, const uint8_t *icone, uint16_t cote);

#endif
