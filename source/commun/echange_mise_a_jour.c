#include "echange_mise_a_jour.h"

#include "morceaux.h"

_Static_assert(TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET <= TAILLE_MORCEAU,
               "morceau découpé par la liaison");
_Static_assert(TAILLE_MAX_DESCRIPTIF_SIGNE <= TAILLE_MORCEAU, "descriptif découpé par la liaison");

static void ecrire_u32(uint8_t *p, uint32_t valeur)
{
    for (int k = 0; k < 4; k++)
        p[k] = (uint8_t)(valeur >> (8 * k));
}

static uint32_t lire_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

const char *texte_refus(uint8_t refus)
{
    switch (refus) {
    case REFUS_PAS_DE_PAQUET:
        return "aucun paquet pour ce système et ce processeur";
    case REFUS_PAQUET_ILLISIBLE:
        return "paquet illisible sur l'autre poste";
    default:
        return "raison inconnue de cette version";
    }
}

void ecrire_demande_paquet(uint8_t systeme, uint8_t processeur, uint8_t message[TAILLE_DEMANDE_PAQUET])
{
    message[0] = systeme;
    message[1] = processeur;
}

int lire_demande_paquet(const uint8_t *contenu, size_t longueur, uint8_t *systeme, uint8_t *processeur)
{
    if (longueur < TAILLE_DEMANDE_PAQUET)
        return 0;
    *systeme = contenu[0];
    *processeur = contenu[1];
    return 1;
}

void ecrire_demande_morceau(uint32_t position, uint32_t longueur_voulue, uint8_t message[TAILLE_DEMANDE_MORCEAU])
{
    ecrire_u32(message, position);
    ecrire_u32(message + 4, longueur_voulue);
}

int lire_demande_morceau(const uint8_t *contenu, size_t longueur, uint32_t taille_paquet, uint32_t *position,
                         uint32_t *taille)
{
    if (longueur < TAILLE_DEMANDE_MORCEAU)
        return 0;
    uint32_t debut = lire_u32(contenu), voulue = lire_u32(contenu + 4);
    if (!voulue || debut >= taille_paquet)
        return 0;
    uint32_t reste = taille_paquet - debut;
    if (voulue > TAILLE_MORCEAU_PAQUET)
        voulue = TAILLE_MORCEAU_PAQUET;
    *position = debut;
    *taille = voulue < reste ? voulue : reste;
    return 1;
}

void ecrire_inactivite(uint32_t inactivite_ms, uint8_t message[TAILLE_INACTIVITE])
{
    ecrire_u32(message, inactivite_ms);
}

int lire_inactivite(const uint8_t *contenu, size_t longueur, uint32_t *inactivite_ms)
{
    if (longueur < TAILLE_INACTIVITE)
        return 0;
    *inactivite_ms = lire_u32(contenu);
    return 1;
}

void ecrire_entete_morceau_paquet(uint32_t position, uint8_t entete[TAILLE_ENTETE_MORCEAU_PAQUET])
{
    ecrire_u32(entete, position);
}

VerdictPaquet recevoir_descriptif(ReceptionPaquet *r, const uint8_t *contenu, size_t longueur)
{
    DescriptifPaquet lu;
    VerdictPaquet verdict = lire_descriptif_signe(contenu, longueur, r->cles, r->nb_cles, &lu);
    if (verdict == PAQUET_ACCEPTE)
        verdict = juger_descriptif(&lu, &r->ici, &r->systeme_ici);
    if (verdict == PAQUET_ACCEPTE && comparer_versions(&lu.fiche, &r->acceptee) != 0)
        verdict = PAQUET_VERSION_NON_ACCEPTEE;
    if (verdict == PAQUET_ACCEPTE)
        r->descriptif = lu;
    return verdict;
}

uint32_t morceau_suivant(const ReceptionPaquet *r)
{
    if (r->recus >= r->descriptif.taille)
        return 0;
    uint32_t reste = r->descriptif.taille - r->recus;
    return reste < TAILLE_MORCEAU_PAQUET ? reste : TAILLE_MORCEAU_PAQUET;
}

const uint8_t *recevoir_morceau(ReceptionPaquet *r, const uint8_t *contenu, size_t longueur, uint32_t *taille)
{
    uint32_t attendue = morceau_suivant(r);
    if (!attendue || longueur != TAILLE_ENTETE_MORCEAU_PAQUET + (size_t)attendue || lire_u32(contenu) != r->recus)
        return NULL;
    r->recus += attendue;
    *taille = attendue;
    return contenu + TAILLE_ENTETE_MORCEAU_PAQUET;
}
