// Question posée à l'utilisateur : mettre ce poste à jour, avec la version de l'autre (accord_mise_a_jour.h) ou avec
// celle du site officiel (suivi_site.h) ?
#ifndef QUESTION_MISE_A_JOUR_H
#define QUESTION_MISE_A_JOUR_H

#include <windows.h>

#include "dessin_panneau.h"
#include "etat_liaison.h"

// Boutons de la fenêtre, qui répondent aussi au message TDM_CLICK_BUTTON ; IDCANCEL : plus tard
enum {
    BOUTON_METTRE_A_JOUR = 211,
    BOUTON_REFUSER_VERSION = 212,
};

typedef enum {
    QUESTION_ACCEPTEE = 0,
    QUESTION_SANS_OBJET = 1,  // rien à proposer, ou la version n'est plus proposée au moment de la réponse
    QUESTION_REFUSEE = 3,     // la question ne sera plus posée pour cette version
    QUESTION_REMISE = 4,      // plus tard : rien n'est retenu
} IssueQuestion;

// Vrai si l'autre poste propose une version que l'utilisateur peut accepter, refusée ou non auparavant
int mise_a_jour_possible(const EtatLiaison *etat);

// Pose la question et transmet la réponse au partage
IssueQuestion demander_la_mise_a_jour(HWND parent, ThemePanneau theme);

// Même chose pour une version trouvée sur le site officiel ; « Plus tard » ne retient rien
int version_du_site_disponible(const EtatLiaison *etat);
IssueQuestion demander_la_version_du_site(HWND parent, ThemePanneau theme);
int transmettre_au_site(DemandeSite demande, const FichePoste *version);

#endif
