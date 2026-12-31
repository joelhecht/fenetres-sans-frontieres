#include "fiche_poste.h"

#include <stdio.h>
#include <string.h>

#include "version_produit.h"

#define TAILLE_LONGUEUR 2
#define TAILLE_CHAMPS (TAILLE_FICHE - TAILLE_LONGUEUR)

#if defined(_WIN32)
#define SYSTEME_ICI SYSTEME_WINDOWS
#elif defined(__linux__)
#define SYSTEME_ICI SYSTEME_LINUX
#else
#error "Système à ajouter à SystemePoste"
#endif

#if defined(_M_X64) || defined(__x86_64__)
#define PROCESSEUR_ICI PROCESSEUR_X64
#elif defined(_M_ARM64) || defined(__aarch64__)
#define PROCESSEUR_ICI PROCESSEUR_ARM64
#else
#error "Processeur à ajouter à ProcesseurPoste"
#endif

FichePoste fiche_de_ce_programme(void)
{
    return (FichePoste){ VERSION_MAJEURE, VERSION_MINEURE, VERSION_CORRECTIF, SYSTEME_ICI, PROCESSEUR_ICI,
                         VERSION_ECHANGE_MISE_A_JOUR };
}

static uint8_t *ecrire_u16(uint8_t *p, uint16_t valeur)
{
    p[0] = (uint8_t)valeur;
    p[1] = (uint8_t)(valeur >> 8);
    return p + 2;
}

static uint16_t lire_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

void ecrire_fiche(const FichePoste *fiche, uint8_t tampon[TAILLE_FICHE])
{
    uint8_t *p = ecrire_u16(tampon, TAILLE_CHAMPS);
    p = ecrire_u16(ecrire_u16(ecrire_u16(p, fiche->majeure), fiche->mineure), fiche->correctif);
    p[0] = fiche->systeme;
    p[1] = fiche->processeur;
    p[2] = fiche->echange_mise_a_jour;
}

size_t lire_fiche(const uint8_t *tampon, size_t taille, FichePoste *fiche)
{
    memset(fiche, 0, sizeof *fiche);
    if (taille < TAILLE_FICHE)
        return 0;
    size_t longueur = lire_u16(tampon);
    if (longueur < TAILLE_CHAMPS || longueur > taille - TAILLE_LONGUEUR || tampon[8] == SYSTEME_INCONNU)
        return 0;
    fiche->majeure = lire_u16(tampon + 2);
    fiche->mineure = lire_u16(tampon + 4);
    fiche->correctif = lire_u16(tampon + 6);
    fiche->systeme = tampon[8];
    fiche->processeur = tampon[9];
    fiche->echange_mise_a_jour = tampon[10];
    return TAILLE_LONGUEUR + longueur;
}

int fiche_connue(const FichePoste *fiche)
{
    return fiche->systeme != SYSTEME_INCONNU;
}

int comparer_versions(const FichePoste *a, const FichePoste *b)
{
    if (a->majeure != b->majeure)
        return a->majeure < b->majeure ? -1 : 1;
    if (a->mineure != b->mineure)
        return a->mineure < b->mineure ? -1 : 1;
    if (a->correctif != b->correctif)
        return a->correctif < b->correctif ? -1 : 1;
    return 0;
}

void ecrire_numero_version(const FichePoste *fiche, char texte[TAILLE_NUMERO_VERSION])
{
    snprintf(texte, TAILLE_NUMERO_VERSION, "%u.%u.%u", fiche->majeure, fiche->mineure, fiche->correctif);
}

void decrire_fiche(const FichePoste *fiche, char texte[TAILLE_TEXTE_FICHE])
{
    if (!fiche_connue(fiche)) {
        snprintf(texte, TAILLE_TEXTE_FICHE, "version inconnue");
        return;
    }
    char numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(fiche, numero);
    const char *systeme = fiche->systeme == SYSTEME_WINDOWS ? "Windows"
                          : fiche->systeme == SYSTEME_LINUX ? "Linux"
                                                            : "système inconnu";
    const char *processeur = fiche->processeur == PROCESSEUR_X64     ? "x64"
                             : fiche->processeur == PROCESSEUR_ARM64 ? "ARM64"
                                                                     : "processeur inconnu";
    snprintf(texte, TAILLE_TEXTE_FICHE, "version %s, %s %s, échange de mise à jour %u", numero, systeme, processeur,
             fiche->echange_mise_a_jour);
}
