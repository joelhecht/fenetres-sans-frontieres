// Disposition des écrans réels de ce poste quand les écrans virtuels y sont : Windows en garde une par ensemble d'écrans
// branchés, et celle-ci peut différer de celle qui est en vigueur sans eux. Retenue d'une session à l'autre, elle est
// annoncée dès la connexion : l'autre poste place aussitôt ses écrans virtuels au bon endroit, sans les déplacer ensuite.
#ifndef DISPOSITION_RETENUE_H
#define DISPOSITION_RETENUE_H

#include "ecrans_windows.h"

#define VERSION_DISPOSITION_RETENUE 1

typedef struct {
    uint32_t version;
    uint32_t nb_ecrans;
    WCHAR noms[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];
    DescriptionEcran ecrans[MAX_ECRANS_POSTE];
} DispositionRetenue;

void retenir_disposition(const DescriptionPoste *reels, const WCHAR noms[][TAILLE_NOM_ECRAN],
                         DispositionRetenue *retenue);

// Met les écrans réels du moment, et leurs noms, là où ils seront une fois les écrans virtuels posés. Renvoie 0 sans rien
// changer si c'est déjà leur place, ou si les écrans retenus ne sont plus les mêmes (nombre, noms, tailles, échelles).
int prevoir_disposition(const DispositionRetenue *retenue, DescriptionPoste *reels, WCHAR noms[][TAILLE_NOM_ECRAN]);

#endif
