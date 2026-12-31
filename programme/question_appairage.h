// Confirmation d'un appairage : montre le code à comparer avec celui de l'autre poste, dans le style du panneau
// (dessin_panneau.h), et envoie la réponse au partage. Après un accord, la fenêtre attend la réponse de l'autre poste ; elle
// se ferme s'il accepte aussi, et dit s'il a refusé ou si la liaison a été coupée.
#ifndef QUESTION_APPAIRAGE_H
#define QUESTION_APPAIRAGE_H

#include <windows.h>

#include "etat_liaison.h"

#define CLASSE_APPAIRAGE L"PartageFenetresAppairage"

// Une seule à la fois. demande : l'état lu, avec la demande en cours. Fermée sans choisir (Échap, croix) : refus. Revient une
// fois la fenêtre fermée.
void demander_appairage(const EtatLiaison *demande);

#endif
