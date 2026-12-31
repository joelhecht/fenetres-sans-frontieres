// Diagnostic du partage, fait à la demande de l'icône : ce que l'icône, sans droits d'administrateur, ne peut pas
// vérifier elle-même. Tube nommé propre à la session : à chaque connexion, le partage vérifie ses parties et répond par un
// DiagnosticPartage. Même accès que le tube de l'état (etat_liaison.h).
#ifndef DIAGNOSTIC_H
#define DIAGNOSTIC_H

#include <stdint.h>

#include "nom_produit.h"

// Suivi du numéro de la session
#define FORMAT_NOM_TUBE_DIAGNOSTIC L"\\\\.\\pipe\\" NOM_PRODUIT L"Diagnostic-%lu"
#define VERSION_DIAGNOSTIC 4
// La réponse la plus longue, avec un rejoueur et des cibles figés, prend 6 s
#define DELAI_DIAGNOSTIC_MS 8000

typedef enum {
    REJOUEUR_REPOND,
    REJOUEUR_FIGE,         // pas de réponse : signalé au service, qui le remplace
    REJOUEUR_INJOIGNABLE,  // absent, ou en cours de remplacement
    NB_ETATS_REJOUEUR
} EtatRejoueur;

typedef enum {
    CIBLES_REPONDENT,
    CIBLES_PAS_VOULUES,   // pas de glisser en ce moment, ou partage sans droits d'administrateur (cibles élevées)
    CIBLES_AU_DEMARRAGE,
    CIBLES_ARRETEES,      // relancées après relance_ms
    CIBLES_FIGEES,
    NB_ETATS_CIBLES
} EtatCibles;

enum { CIBLES_ORDINAIRES, CIBLES_ELEVEES, NB_PROCESSUS_CIBLES };

typedef struct {
    uint32_t version;
    uint32_t processus;
    // Depuis quand un fil du partage est bloqué, au-delà de 5 s ; 0 si aucun. Le journal dit lequel, et son étape.
    uint32_t blocage_ms;
    uint32_t rejoueur;  // EtatRejoueur
    uint32_t reponse_rejoueur_ms;
    struct {
        uint32_t etat;  // EtatCibles
        uint32_t relance_ms;
    } cibles[NB_PROCESSUS_CIBLES];
    uint32_t ecrans_voulus, ecrans_presents;
    uint32_t ecrans_prets;  // 0 pendant leur création ou leur recréation
    uint32_t barres;        // AccordBarres (description_ecrans.h)
    uint32_t barres_compensees;  // 1 : les fenêtres agrandies prennent pourtant la même place
} DiagnosticPartage;

// Ouvre le tube et le fil qui le sert ; remplir, appelée par ce fil, fait les vérifications. Renvoie 0 si le tube est
// impossible à ouvrir : le partage continue sans.
int demarrer_diagnostic(void (*remplir)(DiagnosticPartage *diagnostic));

#endif
