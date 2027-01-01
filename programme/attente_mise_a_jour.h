// Petite fenêtre montrée pendant une mise à jour que l'utilisateur vient d'accepter, jusqu'à son résultat.
// Programme à part : le partage s'arrête et l'icône est remplacée pendant ce temps.
#ifndef ATTENTE_MISE_A_JOUR_H
#define ATTENTE_MISE_A_JOUR_H

#include <windows.h>

#include "dessin_panneau.h"
#include "etat_liaison.h"
#include "icone_partage.h"

// icone_partage --attente <version>
#define OPTION_ATTENTE L"--attente"

// --- Quand la fermer

typedef struct {
    int coupee;                // le partage a cessé de répondre : l'installation a commencé
    ULONGLONG debut, sans_suite_depuis, muet_depuis;
} SuiviAttente;

// etat : NULL si le partage ne répond pas. Renvoie 1 quand il n'y a plus rien à attendre.
int attente_finie(SuiviAttente *suivi, const EtatLiaison *etat, ULONGLONG maintenant);

// Vrai une fois l'installation commencée : le tableau de bord n'a plus rien de juste à montrer.
// Pas pendant un téléchargement : c'est lui qui propose de réessayer après une coupure.
int installation_commencee(SuiviAttente *suivi, const EtatLiaison *etat, ULONGLONG maintenant);

// --- La fenêtre

// Lance la fenêtre, sans l'attendre
void lancer_attente(const FichePoste *version);
// La montre jusqu'à la fin de la mise à jour. Renvoie le code de sortie du programme.
int montrer_attente_mise_a_jour(const WCHAR *version, ThemePanneau theme);
// Ferme celle de cette session : le résultat de la mise à jour est connu
void fermer_attente(void);

#endif
