#ifndef LANCEMENT_EXPLORATEUR_H
#define LANCEMENT_EXPLORATEUR_H

#include <windows.h>

// Fait ouvrir un programme ou une adresse par l'Explorateur de la session : lancé par lui, il tourne au niveau
// ordinaire même quand ce processus est élevé. Erreur s'il n'y a pas de bureau de l'Explorateur dans cette session.
// arguments peut être NULL.
HRESULT lancer_par_l_explorateur(const WCHAR *quoi, const WCHAR *arguments);
// Chemin d'icone_partage.exe, à côté du programme courant. Renvoie 0 s'il n'y est pas.
int chemin_icone_partage(WCHAR chemin[MAX_PATH]);

#endif
