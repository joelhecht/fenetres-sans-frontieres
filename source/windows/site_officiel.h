// Nouvelle version cherchée sur le site officiel, puis téléchargée et remise au service (mise_a_jour.h).
//
// Deux fichiers par version publiée, sous une adresse qui ne doit plus changer une fois le logiciel distribué :
//   <versions>/latest/download/paquet_echange.exe.descriptif : descriptif signé de la dernière version ;
//   <versions>/download/vX.Y.Z/paquet_echange.exe            : paquet de cette version précise.
// Le descriptif, minuscule, est seul lu par une recherche. Le paquet n'est téléchargé qu'à la demande de l'utilisateur.
// Le site n'a pas à être cru : signature, version et empreinte sont vérifiées ici, puis de nouveau par le service.
#ifndef SITE_OFFICIEL_H
#define SITE_OFFICIEL_H

#include <stdint.h>

#include "fiche_poste.h"
#include "mise_a_jour.h"
#include "paquet_signe.h"
#include "suivi_site.h"

// --- Une requête à la fois

typedef struct {
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    uint32_t taille_signe;
    DescriptifPaquet descriptif;
} VersionDuSite;

// versions : début des adresses. Renvoie SITE_A_JOUR, SITE_DISPONIBLE, SITE_WINDOWS_TROP_ANCIEN, SITE_INJOIGNABLE ou
// SITE_REFUSE.
EtapeSite interroger_le_site(const wchar_t *versions, const EchangeLocal *local, VersionDuSite *trouvee);
// Reprend un téléchargement interrompu du même paquet. *pourcent suit l'avancement.
IssueMiseAJour telecharger_du_site(const wchar_t *versions, const EchangeLocal *local, const VersionDuSite *voulue,
                                   wchar_t paquet[MAX_PATH], volatile LONG *pourcent);

// --- Pendant le partage, sur un fil à part

typedef struct {
    const wchar_t *versions;
    EchangeLocal local;
    int (*installer)(const wchar_t *paquet);  // remet le paquet au service
    int (*chaque_semaine)(void);              // relu à chaque fois
    uint32_t attente_au_depart_ms;            // avant la première recherche automatique
} ReglagesSite;

int demarrer_le_site_officiel(const ReglagesSite *reglages);

#endif
