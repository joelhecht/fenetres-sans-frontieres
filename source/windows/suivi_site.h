// Ce que le partage dit à l'icône du site officiel, et ce qu'elle lui demande (site_officiel.h)
#ifndef SUIVI_SITE_H
#define SUIVI_SITE_H

#include <stdint.h>

#include "fiche_poste.h"

typedef enum {
    SITE_AU_REPOS,
    SITE_RECHERCHE,
    SITE_A_JOUR,             // ce poste a la dernière version
    SITE_DISPONIBLE,         // version : à installer si l'utilisateur le demande
    SITE_WINDOWS_TROP_ANCIEN,  // version demande un Windows plus récent : windows
    SITE_INJOIGNABLE,
    SITE_REFUSE,             // ce que donne le site n'est pas signé par le projet, ou a été modifié
    SITE_TELECHARGEMENT,     // version, pourcent
    SITE_COUPURE,            // téléchargement interrompu : version est toujours disponible
    NB_ETAPES_SITE
} EtapeSite;

typedef struct {
    uint32_t etape;  // EtapeSite
    uint32_t pourcent;
    uint32_t a_signaler;  // version trouvée par la recherche de chaque semaine, pas encore montrée
    FichePoste version;
    char windows[48];  // le plus ancien qui convienne : « Windows 11 24H2 », ou « Windows 11 (26100) » (UTF-8)
} SuiviSite;

typedef enum {
    DEMANDE_CHERCHER,
    DEMANDE_INSTALLER,  // la version donnée, si c'est encore celle qui est disponible
    DEMANDE_SIGNALEE,   // l'utilisateur a été prévenu de la version donnée
    NB_DEMANDES_SITE
} DemandeSite;

void lire_le_suivi_du_site(SuiviSite *suivi);
void demander_au_site(DemandeSite demande, const FichePoste *version);

#endif
