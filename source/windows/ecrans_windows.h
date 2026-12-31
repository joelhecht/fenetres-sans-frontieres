// Écrans côté Windows : description des écrans du poste, écrans virtuels (pilote SudoVDA)
// et facteur d'échelle. Toutes les coordonnées sont en pixels physiques : le processus doit être
// en mode DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2.
#ifndef ECRANS_WINDOWS_H
#define ECRANS_WINDOWS_H

#include <windows.h>

#include "description_ecrans.h"

#define TAILLE_NOM_ECRAN 32  // noms de la forme \\.\DISPLAYn
// Le pilote en accepte 10 par défaut (valeur maxMonitors de sa clé de registre)
#define MAX_ECRANS_VIRTUELS 8

// --- ecrans_locaux.c

// Décrit les écrans actifs du poste, triés par position. Si noms n'est pas NULL, il reçoit le nom
// de chaque écran, dans le même ordre.
int decrire_ecrans(DescriptionPoste *description, int inclure_virtuels, WCHAR noms[][TAILLE_NOM_ECRAN]);

// Renvoie 0 si la position ou la taille d'un écran réel n'est pas celle que Windows a mémorisée : un jeu en plein
// écran, par exemple, lui a donné une résolution temporaire. Renvoie 1 aussi si la comparaison est impossible.
int disposition_memorisee(void);

// --- ecrans_virtuels.c

typedef enum {
    ECRANS_OK,
    ECRANS_PILOTE_ABSENT,
    ECRANS_DEJA_UTILISES,  // un autre programme se sert déjà du pilote
    ECRANS_OUVERTURE_IMPOSSIBLE,
    ECRANS_PILOTE_INCOMPATIBLE,  // son protocole de commande n'est pas celui attendu
} ResultatEcransVirtuels;

// Ouvre le pilote et démarre l'envoi du signal de vie
ResultatEcransVirtuels demarrer_ecrans_virtuels(void);

// Ajoute un écran virtuel par description, créé avec sa résolution et sa fréquence (60 Hz si elle est inconnue),
// et attend qu'ils étendent tous le bureau. Renvoie le nombre d'écrans prêts.
// noms reçoit la surface de bureau de chaque écran ajouté depuis le démarrage, dans l'ordre des ajouts,
// ou une chaîne vide s'il n'est pas prêt ; il doit pouvoir en recevoir MAX_ECRANS_VIRTUELS.
int ajouter_ecrans_virtuels(int nombre, const DescriptionEcran *ecrans, WCHAR noms[][TAILLE_NOM_ECRAN],
                            DWORD delai_max_ms);

// Donne à chaque écran la résolution, la position et la fréquence demandées. resultats reçoit,
// pour chaque écran, le code renvoyé par ChangeDisplaySettingsEx ; la valeur renvoyée est celui
// de l'application de l'ensemble.
LONG appliquer_disposition(int nombre, const WCHAR noms[][TAILLE_NOM_ECRAN], const DescriptionEcran *ecrans,
                           LONG *resultats);

int mode_disponible(const WCHAR *nom, uint32_t largeur, uint32_t hauteur);

// Remplit resolutions avec les couples largeur × hauteur proposés par l'écran, sans doublon
int lister_resolutions(const WCHAR *nom, uint32_t resolutions[][2], int max);

int est_ecran_virtuel(const WCHAR *nom);

// Écrans du pilote créés et tenus en vie par un autre programme. retrouver_ecrans_virtuels donne à chaque
// description un de ces écrans, de même résolution : noms reçoit leur surface de bureau. Renvoie 1 si les écrans
// branchés sur le bureau sont exactement ceux décrits, sans rien changer ni ouvrir le pilote.
int retrouver_ecrans_virtuels(int nombre, const DescriptionEcran *ecrans, WCHAR noms[][TAILLE_NOM_ECRAN]);
// Retire les écrans créés par ce programme ou un autre exemplaire du partage (identifiants fixes). Renvoie 1 si plus
// aucun écran du pilote n'étend le bureau dans le délai.
int retirer_ecrans_du_partage(DWORD delai_max_ms);

// Retire les écrans ajoutés, arrête le signal de vie et ferme le pilote.
// Renvoie 1 si tous les écrans virtuels ont disparu du bureau dans le délai.
int arreter_ecrans_virtuels(DWORD delai_max_ms);

// Nombre de surfaces de bureau tenues par des écrans du pilote, quel que soit le programme qui les a ajoutés
int compter_surfaces_virtuelles(void);

// --- mise_a_echelle.c

// Échelles en pour cent. Renvoie 0 si l'écran est introuvable ou si Windows refuse la lecture.
int lire_echelle(const WCHAR *nom, int *actuelle, int *recommandee, int *maximale);
int definir_echelle(const WCHAR *nom, int pourcent);

// Échelle effective vue par les applications, lue par une fonction documentée
int echelle_de_moniteur(HMONITOR moniteur);
int echelle_effective(const WCHAR *nom);

#endif
