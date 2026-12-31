#include "resultat_mise_a_jour.h"

#include <stdio.h>
#include <string.h>

static const char *const MOTS_ISSUES[NB_ISSUES_INSTALLATION] = { "reussie", "annulee", "perdue" };

size_t ecrire_resultat(const ResultatMiseAJour *resultat, char texte[TAILLE_TEXTE_RESULTAT])
{
    char version[TAILLE_NUMERO_VERSION], depuis[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&resultat->version, version);
    ecrire_numero_version(&resultat->depuis, depuis);
    int taille = snprintf(texte, TAILLE_TEXTE_RESULTAT, "version=%s\ndepuis=%s\nissue=%s\nraison=%s\n", version, depuis,
                          MOTS_ISSUES[resultat->issue], resultat->raison);
    return taille > 0 && taille < TAILLE_TEXTE_RESULTAT ? (size_t)taille : 0;
}

// Trois nombres de 0 à 65535, séparés par des points, et rien d'autre
static int lire_numero(const char *texte, size_t taille, FichePoste *fiche)
{
    unsigned nombres[3] = { 0 };
    int rang = 0, chiffres = 0;
    for (size_t k = 0; k < taille; k++) {
        if (texte[k] == '.' && chiffres && rang < 2) {
            rang++;
            chiffres = 0;
        } else if (texte[k] >= '0' && texte[k] <= '9') {
            nombres[rang] = nombres[rang] * 10 + (unsigned)(texte[k] - '0');
            chiffres++;
            if (nombres[rang] > UINT16_MAX)
                return 0;
        } else {
            return 0;
        }
    }
    if (rang != 2 || !chiffres)
        return 0;
    fiche->majeure = (uint16_t)nombres[0];
    fiche->mineure = (uint16_t)nombres[1];
    fiche->correctif = (uint16_t)nombres[2];
    return 1;
}

// La ligne commence-t-elle par cette clé ? *valeur et *taille_valeur reçoivent la suite.
static int valeur_de(const char *ligne, size_t taille, const char *cle, const char **valeur, size_t *taille_valeur)
{
    size_t taille_cle = strlen(cle);
    if (taille < taille_cle || memcmp(ligne, cle, taille_cle) != 0)
        return 0;
    *valeur = ligne + taille_cle;
    *taille_valeur = taille - taille_cle;
    return 1;
}

int lire_resultat(const char *texte, ResultatMiseAJour *resultat)
{
    memset(resultat, 0, sizeof *resultat);
    int version_lue = 0, issue_lue = 0;
    while (*texte) {
        size_t taille = strcspn(texte, "\r\n"), n;
        const char *valeur;
        if (valeur_de(texte, taille, "version=", &valeur, &n)) {
            version_lue = lire_numero(valeur, n, &resultat->version);
        } else if (valeur_de(texte, taille, "depuis=", &valeur, &n)) {
            lire_numero(valeur, n, &resultat->depuis);
        } else if (valeur_de(texte, taille, "issue=", &valeur, &n)) {
            issue_lue = 0;
            for (int k = 0; k < NB_ISSUES_INSTALLATION; k++) {
                if (n == strlen(MOTS_ISSUES[k]) && memcmp(valeur, MOTS_ISSUES[k], n) == 0) {
                    resultat->issue = (IssueInstallation)k;
                    issue_lue = 1;
                }
            }
        } else if (valeur_de(texte, taille, "raison=", &valeur, &n)) {
            if (n >= sizeof resultat->raison) {
                n = sizeof resultat->raison - 1;
                // Pas de caractère coupé en deux : les octets de suite, 10xxxxxx, partent avec leur début
                while (n && ((unsigned char)valeur[n] & 0xC0) == 0x80)
                    n--;
            }
            memcpy(resultat->raison, valeur, n);
            resultat->raison[n] = 0;
        }
        texte += taille;
        texte += strspn(texte, "\r\n");
    }
    return version_lue && issue_lue;
}
