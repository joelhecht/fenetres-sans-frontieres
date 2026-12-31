// Rejoueur : processus du compte SYSTEM, lancé par le service dans la session de la console à côté du partage. Il
// rejoue sur le bureau qui reçoit les entrées les gestes que le partage ne peut pas y rejouer lui-même : le bureau
// sécurisé (Winlogon : saisie du code, Ctrl+Alt+Suppr, ouverture de session) n'est ouvert qu'au compte SYSTEM, et
// une injection faite depuis un autre bureau y est perdue sans erreur (sonde_bureau_securise).
// Le partage lui passe les entrées par un tube nommé propre à la session, réservé à SYSTEM et aux administrateurs ;
// avant d'y écrire, il vérifie que le tube est bien tenu par un processus SYSTEM de sa session.
#ifndef REJOUEUR_H
#define REJOUEUR_H

#include "diagnostic.h"
#include "nom_produit.h"

#include <windows.h>

// Signalé par le partage quand le rejoueur ne répond plus : le service, qui a créé l'événement, le remplace
#define NOM_EVENEMENT_REJOUEUR_FIGE L"Global\\" NOM_PRODUIT L"RejoueurFige"

// Nombre d'entrées au plus par appel d'injecter_entrees
#define MAX_ENTREES_REJOUEUR 64

// Injecte les entrées comme SendInput, depuis n'importe quel fil. Quand le bureau qui reçoit les entrées n'est pas
// celui de ce processus, elles passent par le rejoueur ; s'il est injoignable ou ne répond pas en 2 s, par SendInput,
// qui les perdra.
// Renvoie le nombre d'entrées acceptées.
UINT injecter_entrees(const INPUT *entrees, UINT nombre);

// Demande une réponse au rejoueur, sans rien injecter. Un rejoueur figé est signalé au service, comme par un geste.
EtatRejoueur sonder_rejoueur(uint32_t *duree_ms);

// Pour les essais : toutes les entrées passent par le rejoueur, même sur le bureau de ce processus
void toujours_par_le_rejoueur(void);

// Son tube, propre à la session
void nommer_tube_rejoueur(DWORD session, WCHAR nom[64]);

// Boucle du rejoueur (partage --rejoueur), jusqu'à ce que le processus soit tué. Réservée au compte SYSTEM.
// Renvoie le code de sortie du programme.
int executer_rejoueur(void);

#endif
