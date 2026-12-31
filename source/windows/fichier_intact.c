// À part de fichiers_demande.c : l'icône s'en sert aussi, sans le reste du partage
#include "fichiers_demande.h"

#include <winternl.h>

#include <cfapi.h>

int est_fichier_intact(const WIN32_FIND_DATAW *d)
{
    CF_PLACEHOLDER_STATE etat = CfGetPlaceholderStateFromFindData(d);
    return etat != CF_PLACEHOLDER_STATE_INVALID && (etat & CF_PLACEHOLDER_STATE_PLACEHOLDER) &&
           (etat & CF_PLACEHOLDER_STATE_IN_SYNC);
}
