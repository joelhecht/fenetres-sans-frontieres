// Accord de l'utilisateur pour mettre ce poste à jour (accord_mise_a_jour.h)
#include "accord_mise_a_jour.h"

#include "mise_a_jour.h"

#include <stdio.h>
#include <string.h>

// Le poste et le tube de l'icône ont chacun leur fil
static SRWLOCK verrou = SRWLOCK_INIT;
static WCHAR dossier_suivi[MAX_PATH];
static EtapeMiseAJour etape = MISE_A_JOUR_AUCUNE;
static FichePoste proposee, acceptee;
static int accord_donne;  // pour acceptee
static int accord_neuf;
static int accord_automatique;  // donné par le réglage, et non en réponse à la question
static HANDLE evenement_accord;
static int du_site;  // proposee vient du site officiel : après un échec, l'autre poste n'a rien à proposer

void suivre_les_mises_a_jour(const wchar_t *dossier)
{
    AcquireSRWLockExclusive(&verrou);
    wcscpy_s(dossier_suivi, MAX_PATH, dossier ? dossier : L"");
    ReleaseSRWLockExclusive(&verrou);
}

// Refusée par l'utilisateur, ou déjà essayée sans succès
static int deja_ecartee(const FichePoste *version)
{
    FichePoste refusee;
    ResultatMiseAJour resultat;
    if (!dossier_suivi[0])
        return 0;
    return (charger_version_ecartee(dossier_suivi, &refusee) && comparer_versions(&refusee, version) == 0) ||
           (charger_dernier_resultat(dossier_suivi, &resultat) && resultat.issue != INSTALLATION_REUSSIE &&
            comparer_versions(&resultat.version, version) == 0);
}

// --- Côté poste

int proposer_version(const FichePoste *autre, int automatique)
{
    AcquireSRWLockExclusive(&verrou);
    // Tant que le service installe un paquet, rien n'est redemandé : le fichier reçu est en cours d'exécution
    if (etape != MISE_A_JOUR_INSTALLEE) {
        proposee = *autre;
        etape = accord_donne && comparer_versions(&acceptee, autre) == 0 ? MISE_A_JOUR_ACCEPTEE
                : deja_ecartee(autre)                                    ? MISE_A_JOUR_ECARTEE
                                                                         : MISE_A_JOUR_PROPOSEE;
        if (etape == MISE_A_JOUR_PROPOSEE && automatique) {
            char numero[TAILLE_NUMERO_VERSION];
            ecrire_numero_version(autre, numero);
            printf("Mise à jour : version %s acceptée sans question, selon les réglages\n", numero);
            acceptee = *autre;
            accord_donne = accord_automatique = 1;
            etape = MISE_A_JOUR_ACCEPTEE;
            if (dossier_suivi[0])
                oublier_refus_et_resultats(dossier_suivi);
        }
    }
    int demandee = etape == MISE_A_JOUR_ACCEPTEE;
    ReleaseSRWLockExclusive(&verrou);
    return demandee;
}

void retirer_l_accord_automatique(void)
{
    AcquireSRWLockExclusive(&verrou);
    if (accord_automatique && etape == MISE_A_JOUR_ACCEPTEE) {
        accord_donne = accord_automatique = 0;
        etape = MISE_A_JOUR_PROPOSEE;
    }
    ReleaseSRWLockExclusive(&verrou);
}

// La proposition disparaît, et l'accord avec elle : appliqué plus tard, il couperait un partage en plein travail
static void passer_a(EtapeMiseAJour nouvelle)
{
    AcquireSRWLockExclusive(&verrou);
    if (etape != MISE_A_JOUR_INSTALLEE) {
        etape = nouvelle;
        accord_donne = accord_neuf = accord_automatique = 0;
    }
    ReleaseSRWLockExclusive(&verrou);
}

void annoncer_fourniture(int pret)
{
    passer_a(pret ? MISE_A_JOUR_FOURNIE : MISE_A_JOUR_AUCUNE);
}

void retirer_la_proposition(void)
{
    passer_a(MISE_A_JOUR_AUCUNE);
}

int accord_tout_neuf(void)
{
    AcquireSRWLockExclusive(&verrou);
    int neuf = accord_neuf;
    accord_neuf = 0;
    ReleaseSRWLockExclusive(&verrou);
    return neuf;
}

void reveiller_a_l_accord(void *evenement)
{
    AcquireSRWLockExclusive(&verrou);
    evenement_accord = evenement;
    ReleaseSRWLockExclusive(&verrou);
}

void noter_l_installation(void)
{
    AcquireSRWLockExclusive(&verrou);
    accord_donne = 0;
    etape = MISE_A_JOUR_INSTALLEE;
    ReleaseSRWLockExclusive(&verrou);
}

int noter_l_installation_du_site(const FichePoste *version)
{
    AcquireSRWLockExclusive(&verrou);
    const int libre = etape != MISE_A_JOUR_ACCEPTEE && etape != MISE_A_JOUR_INSTALLEE;
    if (libre) {
        proposee = *version;
        accord_donne = accord_neuf = accord_automatique = 0;
        etape = MISE_A_JOUR_INSTALLEE;
        du_site = 1;
        // Le résultat d'un essai précédent passerait pour celui-ci
        if (dossier_suivi[0])
            oublier_refus_et_resultats(dossier_suivi);
    }
    ReleaseSRWLockExclusive(&verrou);
    return libre;
}

// Sous verrou
static void finir_sans_installer(void)
{
    etape = du_site ? MISE_A_JOUR_AUCUNE : MISE_A_JOUR_ECARTEE;
    du_site = 0;
}

void abandonner_la_mise_a_jour(const char *raison)
{
    AcquireSRWLockExclusive(&verrou);
    ResultatMiseAJour resultat = { .version = proposee, .depuis = fiche_de_ce_programme(),
                                   .issue = INSTALLATION_ANNULEE };
    strncpy_s(resultat.raison, sizeof resultat.raison, raison, _TRUNCATE);
    accord_donne = 0;
    finir_sans_installer();
    if (dossier_suivi[0] && !enregistrer_resultat(dossier_suivi, &resultat))
        printf("Mise à jour : résultat impossible à ranger dans %ls\n", dossier_suivi);
    ReleaseSRWLockExclusive(&verrou);
}

// --- Côté icône

void lire_le_suivi(SuiviMiseAJour *suivi)
{
    memset(suivi, 0, sizeof *suivi);
    AcquireSRWLockExclusive(&verrou);
    // Le résultat est écrit par le service ou par le paquet, parfois après le lancement de ce partage : il est relu
    // à chaque fois
    suivi->a_montrer = dossier_suivi[0] && charger_resultat(dossier_suivi, &suivi->resultat);
    // Refusée par le service, ou annulée : le partage n'a pas été remplacé
    if (etape == MISE_A_JOUR_INSTALLEE && suivi->a_montrer && suivi->resultat.issue != INSTALLATION_REUSSIE)
        finir_sans_installer();
    suivi->etape = etape;
    if (etape >= MISE_A_JOUR_PROPOSEE && etape <= MISE_A_JOUR_INSTALLEE)
        suivi->proposee = proposee;
    ReleaseSRWLockExclusive(&verrou);
}

void repondre_a_la_proposition(const FichePoste *version, int oui)
{
    char numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(version, numero);
    AcquireSRWLockExclusive(&verrou);
    if ((etape != MISE_A_JOUR_PROPOSEE && etape != MISE_A_JOUR_ECARTEE) || comparer_versions(version, &proposee) != 0) {
        printf("Mise à jour : réponse pour la version %s, qui n'est pas proposée, ignorée\n", numero);
    } else if (oui) {
        printf("Mise à jour : version %s acceptée par l'utilisateur\n", numero);
        acceptee = *version;
        accord_donne = accord_neuf = 1;
        accord_automatique = 0;
        etape = MISE_A_JOUR_ACCEPTEE;
        // Un nouvel essai efface l'issue du précédent, et le refus
        if (dossier_suivi[0])
            oublier_refus_et_resultats(dossier_suivi);
        if (evenement_accord)
            SetEvent(evenement_accord);
    } else {
        printf("Mise à jour : version %s refusée par l'utilisateur\n", numero);
        etape = MISE_A_JOUR_ECARTEE;
        if (dossier_suivi[0] && !enregistrer_version_ecartee(dossier_suivi, version))
            printf("Mise à jour : refus impossible à ranger dans %ls\n", dossier_suivi);
    }
    ReleaseSRWLockExclusive(&verrou);
}

void noter_resultat_montre(const FichePoste *version, uint32_t issue)
{
    ResultatMiseAJour resultat;
    AcquireSRWLockExclusive(&verrou);
    if (dossier_suivi[0] && charger_resultat(dossier_suivi, &resultat) && (uint32_t)resultat.issue == issue &&
        comparer_versions(&resultat.version, version) == 0)
        ranger_resultat_montre(dossier_suivi);
    ReleaseSRWLockExclusive(&verrou);
}

void accepter_d_avance(const FichePoste *version)
{
    AcquireSRWLockExclusive(&verrou);
    acceptee = *version;
    accord_donne = 1;
    ReleaseSRWLockExclusive(&verrou);
}
