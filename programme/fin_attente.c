// Fin de l'attente d'une mise à jour (attente_mise_a_jour.h)
#include "attente_mise_a_jour.h"

// Le temps que le partage passe de l'accord à la réception, puis au service
#define SANS_SUITE_MS 3000
// Après la coupure, la nouvelle version est surveillée 20 s (paquet_echange.c) avant d'écrire son résultat
#define SANS_SUITE_APRES_COUPURE_MS 30000
// L'autre poste peut être éteint depuis son offre
#define DUREE_MAX_MS 180000

// Plus long qu'une réponse manquée : le partage est arrêté
#define SILENCE_MS 1000

int installation_commencee(SuiviAttente *suivi, const EtatLiaison *etat, ULONGLONG maintenant)
{
    if (etat) {
        suivi->muet_depuis = 0;
        return etat->mise_a_jour.etape == MISE_A_JOUR_INSTALLEE;
    }
    if (!suivi->muet_depuis)
        suivi->muet_depuis = maintenant;
    return maintenant - suivi->muet_depuis >= SILENCE_MS;
}

int attente_finie(SuiviAttente *suivi, const EtatLiaison *etat, ULONGLONG maintenant)
{
    if (!suivi->debut)
        suivi->debut = maintenant;
    const int telechargement = etat && etat->site.etape == SITE_TELECHARGEMENT;
    // Un téléchargement a sa propre limite de durée
    if (telechargement)
        suivi->debut = maintenant;
    if (maintenant - suivi->debut >= DUREE_MAX_MS)
        return 1;
    if (!etat)
        suivi->coupee = 1;
    if (!etat || telechargement || etat->mise_a_jour.etape == MISE_A_JOUR_ACCEPTEE ||
        etat->mise_a_jour.etape == MISE_A_JOUR_INSTALLEE) {
        suivi->sans_suite_depuis = 0;
        return 0;
    }
    if (!suivi->sans_suite_depuis)
        suivi->sans_suite_depuis = maintenant;
    return maintenant - suivi->sans_suite_depuis >= (suivi->coupee ? SANS_SUITE_APRES_COUPURE_MS : SANS_SUITE_MS);
}
