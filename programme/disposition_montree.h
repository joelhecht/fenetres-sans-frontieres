// Disposition des écrans telle que la montre la page Système > Écran de Windows, pour l'image du panneau. Lue dans Windows,
// sans droits d'administrateur : les écrans de l'autre poste sont les écrans virtuels, présents pendant la liaison.
#ifndef DISPOSITION_MONTREE_H
#define DISPOSITION_MONTREE_H

#include <windows.h>

#include "ecrans_windows.h"

typedef enum {
    PLACE_INCONNUE,  // aucun écran de l'autre poste
    PLACE_A_GAUCHE,  // en bloc, milieux des deux postes en face
    PLACE_A_DROITE,
    PLACE_DE_WINDOWS,  // toute autre place
} PlaceMontree;

typedef struct {
    RECT ou;
    int numero;  // celui que Windows affiche
    int autre;   // écran de l'autre poste
    WCHAR nom[TAILLE_NOM_ECRAN];
} EcranMontre;

typedef struct {
    int nombre;
    EcranMontre ecrans[MAX_ECRANS_POSTE];  // de gauche à droite
    PlaceMontree place;
} DispositionMontree;

int lire_disposition_montree(DispositionMontree *d);

// Numéro montré par Windows : le rang de l'écran parmi les \\.\DISPLAYn actifs, du plus petit n au plus grand
void numeroter_ecrans(int nombre, const WCHAR noms[][TAILLE_NOM_ECRAN], int numeros[]);
// ecrans : ceux des deux postes, dans le repère de Windows ; autres : 1 pour ceux de l'autre poste
void composer_disposition(const DescriptionPoste *ecrans, const WCHAR noms[][TAILLE_NOM_ECRAN], const int autres[],
                          DispositionMontree *d);
// Ce que deviendrait l'image avec l'autre poste à gauche ou à droite, centré
void deplacer_autre_poste(DispositionMontree *d, PlaceMontree place);
// Déplace vraiment les écrans de l'autre poste à la place montrée, comme le ferait Système > Écran, sans droits
// d'administrateur. Le partage en cours s'en aperçoit, adopte la place et la transmet. Renvoie 0 en cas de refus.
int appliquer_place_montree(const DispositionMontree *d);
// Place de l'écran dans le cadre de l'image : même échelle pour tous, l'ensemble au milieu
RECT place_dans_image(const DispositionMontree *d, int rang, RECT cadre);

#endif
