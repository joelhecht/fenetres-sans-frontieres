// Place de l'autre poste appliquée dans le panneau : il l'annonce par une propriété de sa fenêtre, avant de déplacer les
// écrans virtuels. Le partage y reconnaît un choix de l'utilisateur, comme dans les paramètres de Windows, et l'adopte
// sans se méfier d'une disposition que Windows aurait rétablie seul.
#ifndef PLACE_DU_PANNEAU_H
#define PLACE_DU_PANNEAU_H

#include <windows.h>

#include "nom_produit.h"

#define CLASSE_PANNEAU NOM_PRODUIT L"Panneau"
#define PROPRIETE_PLACE_APPLIQUEE L"PartageFenetresPlaceAppliquee"  // instant de l'application (GetTickCount), jamais 0
// Le partage relit les écrans toutes les 500 ms ; au-delà, un écran qui bouge n'est plus l'effet du panneau
#define DUREE_PLACE_APPLIQUEE_MS 5000

static inline void annoncer_place_appliquee(HWND panneau)
{
    SetPropW(panneau, PROPRIETE_PLACE_APPLIQUEE, (HANDLE)(ULONG_PTR)(GetTickCount() | 1));
}

static inline int place_vient_du_panneau(void)
{
    HWND panneau = FindWindowW(CLASSE_PANNEAU, NULL);
    const DWORD instant = panneau ? (DWORD)(ULONG_PTR)GetPropW(panneau, PROPRIETE_PLACE_APPLIQUEE) : 0;
    return instant && GetTickCount() - instant <= DUREE_PLACE_APPLIQUEE_MS;
}

#endif
