// État du pilote d'écran virtuel (SudoVDA) vu par Windows, relance et réactivation de son périphérique
#ifndef PILOTE_ECRAN_H
#define PILOTE_ECRAN_H

#include <windows.h>

typedef struct {
    WCHAR description[256];
    WCHAR version[64];
    int statut_lu;    // 0 : Windows n'a pas donné statut et probleme
    ULONG statut;     // DN_…
    ULONG probleme;   // CM_PROB_…, si statut contient DN_HAS_PROBLEM
} PiloteEcran;

// Renvoie 0 si aucun pilote d'écran virtuel n'est installé
int lire_pilote_ecran(PiloteEcran *lu);

// Le pilote s'est arrêté sur une erreur et Windows ne le relance plus. Un pilote désactivé n'est pas en panne.
int pilote_ecran_en_panne(void);
// Désactivé par l'utilisateur, dans le Gestionnaire de périphériques
int pilote_ecran_desactive(void);

// Relance le périphérique du pilote et attend qu'il soit de nouveau en service. Il faut être administrateur, et avoir
// fermé le pilote. Renvoie 0 en cas d'échec, dit au journal.
int relancer_pilote_ecran(DWORD delai_max_ms);
// Réactive un pilote désactivé et attend qu'il soit en service. Mêmes conditions, même retour.
int activer_pilote_ecran(DWORD delai_max_ms);

#endif
