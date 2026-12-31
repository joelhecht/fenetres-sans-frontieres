// Remplacement des programmes en place par ceux d'une nouvelle version,
// avec retour à l'ancienne si la nouvelle ne tient pas.
// Ne connaît du service que trois fonctions, données par l'appelant :
// l'essai (test_mise_en_place.c) en donne de fausses.
//
// Dans le dossier des programmes, pendant l'opération : <programme>.nouveau, <programme>.ancien,
// et <programme>.ecarte_… pour un programme encore ouvert, que Windows laisse renommer mais pas remplacer.
// Un programme fermé est remplacé d'un coup : après une coupure de courant, l'une des deux versions est là, entière.
#ifndef MISE_EN_PLACE_H
#define MISE_EN_PLACE_H

#include <windows.h>

// Entre le nom du programme écarté et un numéro. Il reste tant que quelqu'un l'exécute : retirer_programmes_ecartes
// (programmes_installes.h) le retire ensuite.
#define SUFFIXE_ECARTE L".ecarte_"

typedef struct {
    const WCHAR *nom;
    const void *octets;
    DWORD taille;
    int reste_ouvert;  // il tourne pendant l'opération (l'icône) : écarté sans attendre qu'il se ferme
} ProgrammeNouveau;

typedef struct {
    const WCHAR *dossier;  // des programmes
    const ProgrammeNouveau *programmes;
    int nb_programmes;
    // Fichiers que la nouvelle version peut réécrire sous une forme que l'ancienne ne lirait plus :
    // gardés, et remis avec elle
    const WCHAR *dossier_reglages;
    const WCHAR *const *reglages;
    int nb_reglages;
    // Le service : chacune renvoie 0 en cas d'échec
    int (*arreter)(void *contexte);
    int (*demarrer)(void *contexte);
    int (*tient)(void *contexte);  // attend de savoir si la version démarrée tient
    void *contexte;
} MiseEnPlace;

typedef enum {
    MISE_EN_PLACE_REUSSIE,
    MISE_EN_PLACE_ANNULEE,  // l'ancienne version est en place, et redémarrée
    MISE_EN_PLACE_PERDUE,   // l'ancienne version n'a pas pu être remise entière, ou ne redémarre pas
} IssueMiseEnPlace;

// *raison reçoit pourquoi la nouvelle version n'est pas en place ; vide si elle l'est
IssueMiseEnPlace mettre_en_place(const MiseEnPlace *m, const char **raison);

#endif
