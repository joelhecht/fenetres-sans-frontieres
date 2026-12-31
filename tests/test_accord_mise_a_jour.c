// Accord de l'utilisateur pour une mise à jour : ce qui est proposé, ce qui est retenu, et le résultat à montrer.
// Un partage relancé ne garde que ses fichiers : l'essai le vérifie en cessant de les suivre, puis en les reprenant.
#include "accord_mise_a_jour.h"
#include "mise_a_jour.h"

#include <stdio.h>
#include <string.h>

static int nb_verifications, nb_echecs;
#define VERIFIER(condition)                                                  \
    do {                                                                     \
        nb_verifications++;                                                  \
        if (!(condition)) {                                                  \
            printf("Échec ligne %d : %s\n", __LINE__, #condition);           \
            nb_echecs++;                                                     \
        }                                                                    \
    } while (0)

static WCHAR dossier[MAX_PATH];
static const FichePoste V10 = { 0, 10, 0, SYSTEME_WINDOWS, PROCESSEUR_X64, 1 };
static const FichePoste V11 = { 0, 11, 0, SYSTEME_WINDOWS, PROCESSEUR_X64, 1 };

static const SuiviMiseAJour *suivi(void)
{
    static SuiviMiseAJour s;
    lire_le_suivi(&s);
    return &s;
}

static int etape(EtapeMiseAJour attendue)
{
    return suivi()->etape == (uint32_t)attendue;
}

static int present(const WCHAR *nom)
{
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, nom);
    return GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES;
}

static void rien_de_range(void)
{
    oublier_refus_et_resultats(dossier);
    retirer_la_proposition();
}

static void ranger(const FichePoste *version, IssueInstallation issue, const char *raison)
{
    ResultatMiseAJour r = { .version = *version, .depuis = { 0, 9, 0 }, .issue = issue };
    strcpy_s(r.raison, sizeof r.raison, raison);
    VERIFIER(enregistrer_resultat(dossier, &r));
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    WCHAR temporaire[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    swprintf(dossier, MAX_PATH, L"%lsessai_accord_%lu", temporaire, GetCurrentProcessId());
    VERIFIER(CreateDirectoryW(dossier, NULL));
    suivre_les_mises_a_jour(dossier);

    // Rien n'est demandé à l'autre poste sans accord, et une réponse pour une autre version ne compte pas
    VERIFIER(etape(MISE_A_JOUR_AUCUNE));
    repondre_a_la_proposition(&V10, 1);
    VERIFIER(etape(MISE_A_JOUR_AUCUNE) && !accord_tout_neuf());
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_PROPOSEE));
    VERIFIER(comparer_versions(&suivi()->proposee, &V10) == 0 && !suivi()->a_montrer);
    repondre_a_la_proposition(&V11, 1);
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE) && !accord_tout_neuf() && !proposer_version(&V10, 0));

    // Accord : la version est demandée, et l'autre poste tenté sans attendre, une seule fois
    repondre_a_la_proposition(&V10, 1);
    VERIFIER(etape(MISE_A_JOUR_ACCEPTEE) && accord_tout_neuf() && !accord_tout_neuf());
    VERIFIER(proposer_version(&V10, 0) && proposer_version(&V10, 0));
    // L'accord ne vaut pas pour une version publiée entre-temps
    VERIFIER(!proposer_version(&V11, 0) && etape(MISE_A_JOUR_PROPOSEE));
    VERIFIER(proposer_version(&V10, 0));

    // Paquet refusé : la raison est à montrer, la question n'est plus posée, mais l'utilisateur peut réessayer
    abandonner_la_mise_a_jour("signature refusée");
    VERIFIER(etape(MISE_A_JOUR_ECARTEE) && suivi()->a_montrer && suivi()->resultat.issue == INSTALLATION_ANNULEE);
    VERIFIER(strcmp(suivi()->resultat.raison, "signature refusée") == 0);
    VERIFIER(comparer_versions(&suivi()->resultat.version, &V10) == 0 && !proposer_version(&V10, 0));
    noter_resultat_montre(&V11, INSTALLATION_ANNULEE);
    noter_resultat_montre(&V10, INSTALLATION_REUSSIE);
    VERIFIER(suivi()->a_montrer);
    noter_resultat_montre(&V10, INSTALLATION_ANNULEE);
    VERIFIER(!suivi()->a_montrer && !present(L"resultat_mise_a_jour.txt") && present(L"resultat_mise_a_jour.vu.txt"));
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_ECARTEE));
    VERIFIER(!proposer_version(&V11, 0) && etape(MISE_A_JOUR_PROPOSEE));
    VERIFIER(!proposer_version(&V10, 0));
    repondre_a_la_proposition(&V10, 1);
    VERIFIER(etape(MISE_A_JOUR_ACCEPTEE) && accord_tout_neuf() && !present(L"resultat_mise_a_jour.vu.txt"));

    // Reçue et remise au service : elle n'est pas redemandée, même si l'autre poste revient
    VERIFIER(proposer_version(&V10, 0));
    noter_l_installation();
    VERIFIER(etape(MISE_A_JOUR_INSTALLEE) && !proposer_version(&V10, 0) && etape(MISE_A_JOUR_INSTALLEE));
    retirer_la_proposition();
    repondre_a_la_proposition(&V10, 0);
    VERIFIER(etape(MISE_A_JOUR_INSTALLEE) && !present(L"version_ecartee.txt"));
    // Refusée par le service, qui peut taire la version : la proposition revient, sans question
    ranger(&(FichePoste){ 0 }, INSTALLATION_ANNULEE, "abîmé");
    VERIFIER(etape(MISE_A_JOUR_ECARTEE) && suivi()->a_montrer);

    // Refus de l'utilisateur, retenu d'un lancement à l'autre pour cette version seulement
    rien_de_range();
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_PROPOSEE));
    repondre_a_la_proposition(&V10, 0);
    VERIFIER(etape(MISE_A_JOUR_ECARTEE) && !accord_tout_neuf() && present(L"version_ecartee.txt"));
    suivre_les_mises_a_jour(NULL);
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_PROPOSEE));
    suivre_les_mises_a_jour(dossier);
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_ECARTEE));
    VERIFIER(!proposer_version(&V11, 0) && etape(MISE_A_JOUR_PROPOSEE));
    VERIFIER(!proposer_version(&V10, 0));
    repondre_a_la_proposition(&V10, 1);
    VERIFIER(etape(MISE_A_JOUR_ACCEPTEE) && !present(L"version_ecartee.txt"));

    // L'accord prend fin avec la proposition : l'autre poste a changé, ou un autre est venu
    retirer_la_proposition();
    VERIFIER(etape(MISE_A_JOUR_AUCUNE) && !accord_tout_neuf());
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_PROPOSEE));

    // Installation annulée par le paquet, écrite après le lancement du partage remis en place
    rien_de_range();
    ranger(&V11, INSTALLATION_ANNULEE, "la nouvelle version ne démarre pas");
    VERIFIER(suivi()->a_montrer && !proposer_version(&V11, 0) && etape(MISE_A_JOUR_ECARTEE));
    // Une réussite est montrée, et n'écarte rien
    rien_de_range();
    ranger(&V10, INSTALLATION_REUSSIE, "");
    VERIFIER(suivi()->a_montrer && suivi()->resultat.issue == INSTALLATION_REUSSIE);
    VERIFIER(!proposer_version(&V10, 0) && etape(MISE_A_JOUR_PROPOSEE));
    VERIFIER(!proposer_version(&V11, 0) && etape(MISE_A_JOUR_PROPOSEE));

    // Acceptée d'avance : aucune question, et l'accord tient quand le moment ne convient plus
    rien_de_range();
    VERIFIER(proposer_version(&V10, 1) && etape(MISE_A_JOUR_ACCEPTEE) && !accord_tout_neuf());
    VERIFIER(proposer_version(&V10, 0) && !proposer_version(&V11, 0) && proposer_version(&V11, 1));
    // Réception manquée : l'accord automatique est retiré, celui de l'utilisateur reste
    retirer_l_accord_automatique();
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE) && !proposer_version(&V11, 0));
    repondre_a_la_proposition(&V11, 1);
    retirer_l_accord_automatique();
    VERIFIER(etape(MISE_A_JOUR_ACCEPTEE) && proposer_version(&V11, 0));
    // Échec : pas de nouvel essai automatique pour ce numéro, la raison est à montrer, et l'utilisateur peut réessayer
    rien_de_range();
    VERIFIER(proposer_version(&V10, 1));
    abandonner_la_mise_a_jour("signature refusée");
    VERIFIER(!proposer_version(&V10, 1) && etape(MISE_A_JOUR_ECARTEE) && suivi()->a_montrer);
    VERIFIER(proposer_version(&V11, 1));
    // Donné par l'utilisateur après un accord automatique, le sien survit à une réception manquée
    VERIFIER(!proposer_version(&V10, 0));
    repondre_a_la_proposition(&V10, 1);
    retirer_l_accord_automatique();
    VERIFIER(proposer_version(&V10, 0));
    rien_de_range();
    ranger(&V10, INSTALLATION_ANNULEE, "la nouvelle version ne démarre pas");
    VERIFIER(!proposer_version(&V10, 1) && etape(MISE_A_JOUR_ECARTEE));
    repondre_a_la_proposition(&V10, 1);
    VERIFIER(proposer_version(&V10, 0));
    // Un refus de l'utilisateur l'emporte sur le réglage
    rien_de_range();
    VERIFIER(!proposer_version(&V10, 0));
    repondre_a_la_proposition(&V10, 0);
    VERIFIER(!proposer_version(&V10, 1) && etape(MISE_A_JOUR_ECARTEE));
    rien_de_range();

    // L'autre poste est le plus ancien : rien à accepter ici
    annoncer_fourniture(1);
    VERIFIER(etape(MISE_A_JOUR_FOURNIE) && !fiche_connue(&suivi()->proposee));
    repondre_a_la_proposition(&V11, 1);
    VERIFIER(etape(MISE_A_JOUR_FOURNIE) && !accord_tout_neuf());
    annoncer_fourniture(0);
    VERIFIER(etape(MISE_A_JOUR_AUCUNE));

    // Fichiers abîmés : comme absents
    rien_de_range();
    WCHAR chemin[MAX_PATH];
    static const WCHAR *const NOMS[] = { L"resultat_mise_a_jour.txt", L"version_ecartee.txt" };
    for (int k = 0; k < 2; k++) {
        swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, NOMS[k]);
        FILE *f = NULL;
        VERIFIER(_wfopen_s(&f, chemin, L"wb") == 0 && f);
        if (f) {
            fputs("n'importe quoi", f);
            fclose(f);
        }
    }
    VERIFIER(!suivi()->a_montrer && !proposer_version(&V10, 0) && etape(MISE_A_JOUR_PROPOSEE));

    // Sans clé inscrite, aucune version n'est à proposer
    static const ClePublique cles[2] = { { { 0 } }, { { 0, 0, 7 } } };
    VERIFIER(!cles_inscrites(cles, 1) && cles_inscrites(cles, 2) && !cles_inscrites(cles, 0));

    oublier_refus_et_resultats(dossier);
    VERIFIER(RemoveDirectoryW(dossier));
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
