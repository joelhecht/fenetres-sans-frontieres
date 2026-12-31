// Disposition des écrans réels retenue d'une session à l'autre (disposition_retenue.h)
#include "disposition_retenue.h"

#include <string.h>
#include <wchar.h>

void retenir_disposition(const DescriptionPoste *reels, const WCHAR noms[][TAILLE_NOM_ECRAN],
                         DispositionRetenue *retenue)
{
    memset(retenue, 0, sizeof *retenue);
    retenue->version = VERSION_DISPOSITION_RETENUE;
    retenue->nb_ecrans = reels->nb_ecrans;
    for (uint32_t i = 0; i < reels->nb_ecrans; i++) {
        // Octets nuls après le nom : deux dispositions se comparent octet par octet
        memcpy(retenue->noms[i], noms[i], wcsnlen(noms[i], TAILLE_NOM_ECRAN - 1) * sizeof(WCHAR));
        retenue->ecrans[i] = reels->ecrans[i];
    }
}

int prevoir_disposition(const DispositionRetenue *retenue, DescriptionPoste *reels, WCHAR noms[][TAILLE_NOM_ECRAN])
{
    if (retenue->version != VERSION_DISPOSITION_RETENUE || retenue->nb_ecrans != reels->nb_ecrans ||
        !reels->nb_ecrans || reels->nb_ecrans > MAX_ECRANS_POSTE)
        return 0;
    DescriptionPoste prevus = { .nb_ecrans = reels->nb_ecrans };
    int deplaces = 0;
    for (uint32_t i = 0; i < reels->nb_ecrans; i++) {
        const DescriptionEcran *r = &retenue->ecrans[i];
        uint32_t j = 0;
        while (j < reels->nb_ecrans && wcsncmp(noms[j], retenue->noms[i], TAILLE_NOM_ECRAN) != 0)
            j++;
        if (j == reels->nb_ecrans || reels->ecrans[j].largeur != r->largeur || reels->ecrans[j].hauteur != r->hauteur ||
            reels->ecrans[j].echelle != r->echelle)
            return 0;
        // Tout le reste, fréquence et barres comprises, est celui du moment
        prevus.ecrans[i] = reels->ecrans[j];
        prevus.ecrans[i].x = r->x;
        prevus.ecrans[i].y = r->y;
        prevus.ecrans[i].principal = r->principal;
        deplaces |= reels->ecrans[j].x != r->x || reels->ecrans[j].y != r->y;
    }
    if (!deplaces)
        return 0;
    *reels = prevus;
    memcpy(noms, retenue->noms, reels->nb_ecrans * sizeof retenue->noms[0]);
    return 1;
}
