// Tests de la disposition des écrans réels retenue d'une session à l'autre (disposition_retenue.h)
#include "disposition_retenue.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int nb_verifications = 0, nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

#define ECRAN(gauche, dessus, l, h, p) \
    { .x = gauche, .y = dessus, .largeur = l, .hauteur = h, .echelle = 100, .frequence = 60, .principal = p, \
      .reserve_bas = 48 }

static const DescriptionPoste SANS = { 3, { ECRAN(-1280, 0, 1280, 1024, 0), ECRAN(0, 0, 1920, 1080, 1),
                                            ECRAN(1920, 56, 1280, 1024, 0) } };
static const DescriptionPoste AVEC = { 3, { ECRAN(-1280, 56, 1280, 1024, 0), ECRAN(0, 0, 1920, 1080, 1),
                                            ECRAN(1920, 56, 1280, 1024, 0) } };
static const WCHAR NOMS[3][TAILLE_NOM_ECRAN] = { L"\\\\.\\DISPLAY2", L"\\\\.\\DISPLAY1", L"\\\\.\\DISPLAY3" };

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    static DispositionRetenue retenue, vide;
    WCHAR noms[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN] = { 0 };
    memcpy(noms, NOMS, sizeof NOMS);

    // Rien de retenu : premier lancement
    DescriptionPoste d = SANS;
    VERIFIER(!prevoir_disposition(&vide, &d, noms) && descriptions_egales(&d, &SANS));

    // Écran de gauche plus haut sans les écrans virtuels
    retenir_disposition(&AVEC, NOMS, &retenue);
    VERIFIER(prevoir_disposition(&retenue, &d, noms) && descriptions_egales(&d, &AVEC));
    VERIFIER(memcmp(noms, NOMS, sizeof NOMS) == 0);
    // Déjà à sa place
    VERIFIER(!prevoir_disposition(&retenue, &d, noms));

    // Écrans rangés autrement : chacun est reconnu à son nom, les noms suivent
    DescriptionPoste melange = { 3, { SANS.ecrans[1], SANS.ecrans[2], SANS.ecrans[0] } };
    WCHAR noms_melanges[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN] = { L"\\\\.\\DISPLAY1", L"\\\\.\\DISPLAY3",
                                                                L"\\\\.\\DISPLAY2" };
    VERIFIER(prevoir_disposition(&retenue, &melange, noms_melanges) && descriptions_egales(&melange, &AVEC));
    VERIFIER(memcmp(noms_melanges, NOMS, sizeof NOMS) == 0);

    // La barre des tâches et la fréquence sont celles du moment, pas celles retenues
    d = SANS;
    d.ecrans[0].reserve_bas = 0;
    d.ecrans[0].frequence = 75;
    VERIFIER(prevoir_disposition(&retenue, &d, noms) && d.ecrans[0].y == 56 && d.ecrans[0].reserve_bas == 0 &&
             d.ecrans[0].frequence == 75);

    // Écrans qui ne sont plus les mêmes : la disposition retenue ne vaut plus
    DescriptionPoste autre = SANS;
    autre.ecrans[2].largeur = 1920;
    DescriptionPoste avant = autre;
    VERIFIER(!prevoir_disposition(&retenue, &autre, noms) && descriptions_egales(&autre, &avant));
    autre = SANS;
    autre.ecrans[1].echelle = 125;
    VERIFIER(!prevoir_disposition(&retenue, &autre, noms));
    autre = SANS;
    autre.nb_ecrans = 2;
    VERIFIER(!prevoir_disposition(&retenue, &autre, noms));
    autre = SANS;
    wcscpy_s(noms[2], TAILLE_NOM_ECRAN, L"\\\\.\\DISPLAY9");
    VERIFIER(!prevoir_disposition(&retenue, &autre, noms) && descriptions_egales(&autre, &SANS));

    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
