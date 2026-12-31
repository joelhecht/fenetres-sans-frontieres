// Tests de la règle qui déduit la forme d'une fenêtre de ses attributs. Chaque cas reprend une fenêtre relevée par
// la sonde sonde_forme_fenetres sur Windows 11, avec la forme mesurée sur son image.
#include "fenetres_windows.h"

#include <dwmapi.h>
#include <stdio.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define ARRONDIS FORME_COINS_ARRONDIS
#define PETITS FORME_COINS_PETITS
#define CARRES FORME_COINS_CARRES
#define NU FORME_SANS_LISERE

static void verifier(const char *nom, uint32_t preference, uint32_t style, uint32_t style_etendu,
                     int agrandie_ou_ancree, int menu, int decoupee, uint8_t attendue)
{
    nb_verifications++;
    uint8_t obtenue = deduire_forme(preference, style, style_etendu, agrandie_ou_ancree, menu, decoupee);
    if (obtenue != attendue) {
        printf("Échec : %s : forme %u au lieu de %u\n", nom, obtenue, attendue);
        nb_echecs++;
    }
}

int main(void)
{
    verifier("ordinaire", 0, 0x14cf0000, 0x100, 0, 0, 0, ARRONDIS);
    verifier("ordinaire agrandie", 0, 0x15cf0000, 0x100, 1, 0, 0, CARRES | NU);
    verifier("barre de titre sans bord redimensionnable", 0, 0x14c80000, 0x100, 0, 0, 0, ARRONDIS);
    verifier("sans titre, bord redimensionnable", 0, 0x94040000, 0x100, 0, 0, 0, ARRONDIS);
    verifier("sans titre, cadre de dialogue seul", 0, 0x94400000, 0x100, 0, 0, 0, CARRES | NU);
    verifier("sans titre, bordure fine seule", 0, 0x94800000, 0, 0, 0, 0, CARRES | NU);
    verifier("sans cadre", 0, 0x94000000, 0, 0, 0, 0, CARRES | NU);
    verifier("ordinaire en couches", 0, 0x14cf0000, 0x80100, 0, 0, 0, ARRONDIS);
    verifier("ordinaire, fenêtre d'outil", 0, 0x14cf0000, 0x180, 0, 0, 0, PETITS);
    verifier("ordinaire, bord du client", 0, 0x14cf0000, 0x300, 0, 0, 0, ARRONDIS);
    verifier("sans cadre, arrondi demandé", DWMWCP_ROUND, 0x94000000, 0, 0, 0, 0, ARRONDIS);
    verifier("sans cadre, petit arrondi demandé", DWMWCP_ROUNDSMALL, 0x94000000, 0, 0, 0, 0, PETITS);
    verifier("ordinaire, arrondi refusé", DWMWCP_DONOTROUND, 0x14cf0000, 0x100, 0, 0, 0, CARRES);
    verifier("ordinaire, petit arrondi demandé", DWMWCP_ROUNDSMALL, 0x14cf0000, 0x100, 0, 0, 0, PETITS);
    verifier("petit arrondi, bordure fine", DWMWCP_ROUNDSMALL, 0x94800000, 0, 0, 0, 0, PETITS);
    verifier("petit arrondi, fenêtre d'outil", DWMWCP_ROUNDSMALL, 0x94000000, 0x80, 0, 0, 0, PETITS);
    verifier("petit arrondi, cadre modal", DWMWCP_ROUNDSMALL, 0x94000000, 0x101, 0, 0, 0, PETITS);
    verifier("petit arrondi, styles d'un menu", DWMWCP_ROUNDSMALL, 0x94800000, 0x189, 0, 0, 0, PETITS);
    verifier("menu contextuel", DWMWCP_ROUNDSMALL, 0x94800000, 0x189, 0, 1, 0, PETITS | NU);
    verifier("Windows Terminal agrandi", 0, 0x15cf0000, 0x200100, 1, 0, 0, CARRES | NU);
    verifier("Directory Opus", 0, 0x14cf0000, 0x100, 0, 0, 0, ARRONDIS);
    verifier("Visual Studio Code", DWMWCP_ROUND, 0x14c70000, 0x200100, 0, 0, 0, ARRONDIS);
    verifier("ancrée sur une moitié de l'écran", 0, 0x14cf0000, 0x100, 1, 0, 0, CARRES | NU);
    verifier("infobulle (région à coins presque carrés)", 0, 0x94000003, 0x80088, 0, 0, 1, CARRES | NU);
    verifier("ordinaire, région rectangulaire", 0, 0x14cf0000, 0x100, 0, 0, 1, CARRES | NU);
    verifier("sans cadre, région rectangulaire", 0, 0x94000000, 0, 0, 0, 1, CARRES | NU);
    verifier("ordinaire, région à coins arrondis (forme approchée)", 0, 0x14cf0000, 0x100, 0, 0, 1, CARRES | NU);
    // Hors de portée de la règle : liseré retiré par l'application (couleur de bordure illisible)
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
