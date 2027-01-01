// Tests de la fenêtre d'attente d'une mise à jour : quand elle se ferme (programme/attente_mise_a_jour.h)
#include "attente_mise_a_jour.h"

#include <stdio.h>

static int nb_verifications, nb_echecs;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

static const EtatLiaison ACCEPTEE = { .mise_a_jour = { .etape = MISE_A_JOUR_ACCEPTEE } };
static const EtatLiaison INSTALLEE = { .mise_a_jour = { .etape = MISE_A_JOUR_INSTALLEE } };
static const EtatLiaison SANS_SUITE = { .mise_a_jour = { .etape = MISE_A_JOUR_AUCUNE } };
static const EtatLiaison TELECHARGEMENT = { .site = { .etape = SITE_TELECHARGEMENT, .pourcent = 10 } };

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    // Installation entière : la nouvelle version répond, mais elle est encore surveillée pendant 20 s
    SuiviAttente s = { 0 };
    VERIFIER(!attente_finie(&s, &ACCEPTEE, 1000));
    VERIFIER(!attente_finie(&s, &INSTALLEE, 2000));
    VERIFIER(!attente_finie(&s, NULL, 3000));
    VERIFIER(!attente_finie(&s, &SANS_SUITE, 5000));
    VERIFIER(!attente_finie(&s, &SANS_SUITE, 27000));
    VERIFIER(attente_finie(&s, &SANS_SUITE, 36000));

    // Offre retirée, ou paquet refusé, avant toute installation ; un simple passage à vide ne suffit pas
    s = (SuiviAttente){ 0 };
    VERIFIER(!attente_finie(&s, &ACCEPTEE, 1000));
    VERIFIER(!attente_finie(&s, &SANS_SUITE, 2000));
    VERIFIER(!attente_finie(&s, &ACCEPTEE, 4000));
    VERIFIER(!attente_finie(&s, &SANS_SUITE, 5500));
    VERIFIER(attente_finie(&s, &SANS_SUITE, 9000));

    // Poste éteint depuis son offre : pas d'attente sans fin
    s = (SuiviAttente){ 0 };
    VERIFIER(!attente_finie(&s, &ACCEPTEE, 1000));
    VERIFIER(attente_finie(&s, &ACCEPTEE, 1000 + 180000));

    // Téléchargement lent : suivi jusqu'au bout
    s = (SuiviAttente){ 0 };
    VERIFIER(!attente_finie(&s, &TELECHARGEMENT, 1000));
    VERIFIER(!attente_finie(&s, &TELECHARGEMENT, 400000));
    VERIFIER(!attente_finie(&s, &INSTALLEE, 401000));
    VERIFIER(!attente_finie(&s, NULL, 402000));

    // Tableau de bord fermé au début de l'installation, pas pendant le téléchargement ni pour une réponse manquée
    s = (SuiviAttente){ 0 };
    VERIFIER(!installation_commencee(&s, &TELECHARGEMENT, 1000));
    VERIFIER(!installation_commencee(&s, NULL, 1500));
    VERIFIER(!installation_commencee(&s, &TELECHARGEMENT, 2000));
    VERIFIER(!installation_commencee(&s, NULL, 2600));
    VERIFIER(!installation_commencee(&s, NULL, 3500));
    VERIFIER(installation_commencee(&s, NULL, 3600));
    s = (SuiviAttente){ 0 };
    VERIFIER(!installation_commencee(&s, &ACCEPTEE, 1000));
    VERIFIER(installation_commencee(&s, &INSTALLEE, 1250));

    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
