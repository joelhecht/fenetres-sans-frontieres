#include "etat_fenetres.h"

#include <string.h>

int memes_fenetres(const EtatFenetres *a, const EtatFenetres *b)
{
    if (a->nb_fenetres != b->nb_fenetres)
        return 0;
    for (uint32_t i = 0; i < a->nb_fenetres; i++)
        if (a->fenetres[i].identifiant != b->fenetres[i].identifiant)
            return 0;
    return 1;
}

int etats_fenetres_egaux(const EtatFenetres *a, const EtatFenetres *b)
{
    if (!memes_fenetres(a, b))
        return 0;
    for (uint32_t i = 0; i < a->nb_fenetres; i++)
        if (!zones_egales(a->fenetres[i].zone, b->fenetres[i].zone) ||
            !zones_egales(a->fenetres[i].cadre, b->fenetres[i].cadre) || a->fenetres[i].forme != b->fenetres[i].forme ||
            a->fenetres[i].drapeaux != b->fenetres[i].drapeaux ||
            memcmp(a->fenetres[i].bords, b->fenetres[i].bords, sizeof a->fenetres[i].bords) != 0)
            return 0;
    return 1;
}
