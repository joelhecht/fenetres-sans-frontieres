// Versions des deux postes pour la page Mises à jour du panneau (versions_montrees.h)
#include "versions_montrees.h"

#include "protocole.h"
#include "texte_liaison.h"
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// L'autre poste face à celui-ci : 1 plus récent, -1 plus ancien, 0 même version.
// Les protocoles l'emportent sur les numéros :
// pendant le développement, deux constructions d'un même numéro peuvent ne pas se comprendre.
static int comparer_a_l_autre(const EtatLiaison *etat, const FichePoste *ici)
{
    if (etat->protocole_autre)
        return etat->protocole_autre < VERSION_PROTOCOLE ? -1 : 1;
    const int ordre = comparer_versions(&etat->fiche_autre, ici);
    return (ordre > 0) - (ordre < 0);
}

// Faux si les numéros contredisent les protocoles : les citer embrouillerait
static int numeros_parlants(const FichePoste *autre, const FichePoste *ici, int ordre)
{
    const int compares = comparer_versions(autre, ici);
    return fiche_connue(autre) && (compares > 0) - (compares < 0) == ordre;
}

void composer_versions(const EtatLiaison *etat, const FichePoste *ici, const WCHAR *ce_poste, VersionsMontrees *m)
{
    char numero[TAILLE_NUMERO_VERSION], proposee[TAILLE_NUMERO_VERSION];
    WCHAR autre[TAILLE_AUTRE_POSTE], necessaire[TAILLE_TEXTE_MONTRE] = L"", actuelle[TAILLE_TEXTE_MONTRE];
    memset(m, 0, sizeof *m);
    ecrire_numero_version(ici, numero);
    const uint32_t etape = etat ? etat->mise_a_jour.etape : MISE_A_JOUR_AUCUNE;
    if (!etat || (etape == MISE_A_JOUR_AUCUNE && !etat->protocole_autre && !fiche_connue(&etat->fiche_autre))) {
        m->verdict = VERIFICATION_SANS_OBJET;
        composer_texte(m->titre, _countof(m->titre), "updates.version", { "version", .utf8 = numero });
        return;
    }
    lire_nom_de_l_autre(etat, autre);
    const WCHAR *en_tete = etat->autre[0] ? autre : lire_texte("computer.other_capitalized");

    if (etape == MISE_A_JOUR_ACCEPTEE || etape == MISE_A_JOUR_INSTALLEE) {
        ecrire_numero_version(&etat->mise_a_jour.proposee, proposee);
        m->verdict = VERIFICATION_SANS_OBJET;
        composer_texte(m->titre, _countof(m->titre), "updates.installing", { "version", .utf8 = proposee });
        wcsncpy_s(m->detail, _countof(m->detail), lire_texte("updates.interruption"), _TRUNCATE);
        return;
    }
    if (etape == MISE_A_JOUR_PROPOSEE || etape == MISE_A_JOUR_ECARTEE) {
        m->verdict = VERIFICATION_A_REGARDER;
        m->proposee = 1;
        if (etat->protocole_autre)
            composer_texte(necessaire, _countof(necessaire), "updates.needed", { "computer", autre });
        if (numeros_parlants(&etat->mise_a_jour.proposee, ici, 1)) {
            ecrire_numero_version(&etat->mise_a_jour.proposee, proposee);
            composer_texte(m->titre, _countof(m->titre), "updates.available", { "version", .utf8 = proposee });
            composer_texte(actuelle, _countof(actuelle), "updates.current_version", { "version", .utf8 = numero });
            _snwprintf_s(m->detail, _countof(m->detail), _TRUNCATE, L"%ls%ls%ls", necessaire, necessaire[0] ? L" " : L"",
                         actuelle);
        } else {
            composer_texte(m->titre, _countof(m->titre), "updates.newer_there", { "computer", en_tete });
            wcscpy_s(m->detail, _countof(m->detail), necessaire);
        }
        return;
    }
    const int ordre = comparer_a_l_autre(etat, ici);
    if (!ordre) {
        m->verdict = VERIFICATION_BONNE;
        wcsncpy_s(m->titre, _countof(m->titre), lire_texte("updates.same_version"), _TRUNCATE);
        composer_texte(m->detail, _countof(m->detail), "updates.same_version_detail", { "version", .utf8 = numero },
                       { "this_computer", ce_poste }, { "computer", autre });
        return;
    }
    m->verdict = VERIFICATION_A_REGARDER;
    composer_texte(m->titre, _countof(m->titre), ordre > 0 ? "updates.newer_there" : "updates.outdated_there",
                   { "computer", en_tete });
    if (ordre > 0)
        wcsncpy_s(m->detail, _countof(m->detail), lire_texte("updates.install_here"), _TRUNCATE);
    else
        composer_texte(m->detail, _countof(m->detail),
                       etape == MISE_A_JOUR_FOURNIE ? "versions.accept_there" : "versions.install_there",
                       { "computer", autre });
}

void composer_site(const EtatLiaison *etat, const FichePoste *ici, SiteMontre *m)
{
    char actuelle[TAILLE_NUMERO_VERSION], trouvee[TAILLE_NUMERO_VERSION], pourcent[8];
    memset(m, 0, sizeof *m);
    wcsncpy_s(m->titre, _countof(m->titre), lire_texte("updates.search"), _TRUNCATE);
    if (!etat) {
        wcsncpy_s(m->detail, _countof(m->detail), lire_texte("dashboard.setting_unavailable"), _TRUNCATE);
        return;
    }
    const SuiviSite *site = &etat->site;
    const int installation = etat->mise_a_jour.etape == MISE_A_JOUR_ACCEPTEE ||
                             etat->mise_a_jour.etape == MISE_A_JOUR_INSTALLEE;
    const char *detail = "updates.current_version";
    ecrire_numero_version(ici, actuelle);
    ecrire_numero_version(&site->version, trouvee);
    m->possible = !installation;
    switch (site->etape) {
    case SITE_RECHERCHE:
        m->en_cours = 1;
        m->possible = 0;
        break;
    case SITE_TELECHARGEMENT:
        m->en_cours = 1;
        m->possible = 0;
        m->action = ACTION_SITE_INSTALLER;
        composer_texte(m->titre, _countof(m->titre), "updates.available", { "version", .utf8 = trouvee });
        break;
    case SITE_DISPONIBLE:
    case SITE_COUPURE:
        m->action = ACTION_SITE_INSTALLER;
        composer_texte(m->titre, _countof(m->titre), "updates.available", { "version", .utf8 = trouvee });
        break;
    default: break;
    }
    switch (site->etape) {
    case SITE_RECHERCHE: detail = "updates.checking"; break;
    case SITE_A_JOUR: detail = "updates.up_to_date"; break;
    case SITE_INJOIGNABLE: detail = "updates.unreachable"; break;
    case SITE_REFUSE: detail = "updates.unverified"; break;
    case SITE_COUPURE: detail = "updates.download_interrupted"; break;
    case SITE_WINDOWS_TROP_ANCIEN:
        composer_texte(m->detail, _countof(m->detail), "updates.windows_too_old", { "version", .utf8 = trouvee },
                       { "windows", .utf8 = site->windows });
        return;
    case SITE_TELECHARGEMENT:
        sprintf_s(pourcent, sizeof pourcent, "%u", site->pourcent);
        composer_texte(m->detail, _countof(m->detail), "updates.downloading", { "percent", .utf8 = pourcent });
        return;
    default: break;
    }
    composer_texte(m->detail, _countof(m->detail), detail, { "version", .utf8 = actuelle });
}
