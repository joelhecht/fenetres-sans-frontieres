// Fichier de résultat d'une mise à jour : forme écrite, relecture, lignes inconnues, manquantes ou fausses
#include "resultat_mise_a_jour.h"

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

static int numero(const FichePoste *f, int majeure, int mineure, int correctif)
{
    return f->majeure == majeure && f->mineure == mineure && f->correctif == correctif;
}

int main(void)
{
    char texte[TAILLE_TEXTE_RESULTAT];
    ResultatMiseAJour lu;
    const ResultatMiseAJour annulee = { { 0, 10, 2 }, { 0, 9, 65535 }, INSTALLATION_ANNULEE,
                                        "la nouvelle version ne démarre pas" };
    // Cette forme est lue par d'autres versions du programme : elle ne change plus
    const char *forme = "version=0.10.2\ndepuis=0.9.65535\nissue=annulee\nraison=la nouvelle version ne démarre pas\n";
    VERIFIER(ecrire_resultat(&annulee, texte) == strlen(forme) && !strcmp(texte, forme));
    VERIFIER(lire_resultat(texte, &lu) && numero(&lu.version, 0, 10, 2) && numero(&lu.depuis, 0, 9, 65535));
    VERIFIER(lu.issue == INSTALLATION_ANNULEE && !strcmp(lu.raison, annulee.raison));

    static const char *const MOTS[] = { "reussie", "annulee", "perdue" };
    for (int k = 0; k < NB_ISSUES_INSTALLATION; k++) {
        ResultatMiseAJour r = { { 1, 2, 3 }, { 0 }, (IssueInstallation)k, "" };
        char attendu[32];
        snprintf(attendu, sizeof attendu, "issue=%s\n", MOTS[k]);
        VERIFIER(ecrire_resultat(&r, texte) && strstr(texte, attendu));
        VERIFIER(lire_resultat(texte, &lu) && (int)lu.issue == k && !lu.raison[0]);
    }

    // Écrit par une version ultérieure, ou retouché à la main : fins de ligne de Windows, ordre différent, clés en plus
    VERIFIER(lire_resultat("duree=12\r\nissue=reussie\r\n\r\nversion=1.0.0\r\nversion_minimale=3\r\n", &lu));
    VERIFIER(numero(&lu.version, 1, 0, 0) && lu.issue == INSTALLATION_REUSSIE);
    VERIFIER(lire_resultat("version=1.0.0\nissue=perdue", &lu) && lu.issue == INSTALLATION_PERDUE);

    static const char *const FAUX[] = {
        "", "\n\n", "version=1.0.0\n", "issue=reussie\n", "version=1.0\nissue=reussie\n",
        "version=1.0.0.0\nissue=reussie\n", "version=1..0\nissue=reussie\n", "version=1.0.\nissue=reussie\n",
        "version=1.0.65536\nissue=reussie\n", "version=99999999999999999999.0.0\nissue=reussie\n", "version=-1.0.0\nissue=reussie\n",
        "version=1.0.0 \nissue=reussie\n", "version=1.0.0\nissue=reussi\n", "version=1.0.0\nissue=reussies\n",
        "version=1.0.0\nissue=reussie\nissue=autre\n",
    };
    for (size_t k = 0; k < sizeof FAUX / sizeof FAUX[0]; k++)
        VERIFIER(!lire_resultat(FAUX[k], &lu));

    // Raison trop longue : coupée entre deux caractères, jamais au milieu de l'un d'eux
    for (int avance = 0; avance < 2; avance++) {
        char longue[400] = "version=1.0.0\nissue=annulee\nraison=";
        strcat(longue, avance ? "x" : "");
        for (int k = 0; k < 120; k++)
            strcat(longue, "é");
        VERIFIER(lire_resultat(longue, &lu));
        size_t taille = strlen(lu.raison);
        VERIFIER(taille == (avance ? 159u : 158u) && (unsigned char)lu.raison[taille - 1] == 0xA9);
    }

    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
