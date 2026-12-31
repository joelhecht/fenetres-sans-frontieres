// Textes qui décrivent la liaison (texte_liaison.h)
#include "texte_liaison.h"

#include "protocole.h"
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

void lire_nom_de_l_autre(const EtatLiaison *etat, WCHAR nom[TAILLE_AUTRE_POSTE])
{
    if (!MultiByteToWideChar(CP_UTF8, 0, etat->autre, -1, nom, TAILLE_AUTRE_POSTE) || !nom[0])
        wcsncpy_s(nom, TAILLE_AUTRE_POSTE, lire_texte("computer.other"), _TRUNCATE);
}

// Numéros de version des deux postes. Renvoie 0 s'ils n'aident pas à comprendre : inconnus, égaux, ou contraires à l'ordre
// des protocoles (deux constructions d'un même numéro pendant le développement).
static int numeros_utiles(const EtatLiaison *etat, char la_bas[TAILLE_NUMERO_VERSION], char ici[TAILLE_NUMERO_VERSION])
{
    const FichePoste d_ici = fiche_de_ce_programme();
    if (!fiche_connue(&etat->fiche_autre))
        return 0;
    int ordre = comparer_versions(&etat->fiche_autre, &d_ici);
    if (ordre == 0 || (ordre < 0) != (etat->protocole_autre < VERSION_PROTOCOLE))
        return 0;
    ecrire_numero_version(&etat->fiche_autre, la_bas);
    ecrire_numero_version(&d_ici, ici);
    return 1;
}

static int mise_a_jour_en_cours(const EtatLiaison *etat)
{
    return etat->mise_a_jour.etape == MISE_A_JOUR_ACCEPTEE || etat->mise_a_jour.etape == MISE_A_JOUR_INSTALLEE;
}

void decrire_liaison(const EtatLiaison *etat, WCHAR *texte, size_t taille)
{
    WCHAR autre[TAILLE_AUTRE_POSTE], heure[TAILLE_DATE_MONTREE];
    lire_nom_de_l_autre(etat, autre);
    ecrire_heure(etat->heure, etat->minute, heure);
    switch ((CodeLiaison)etat->etat) {
    case LIAISON_RECHERCHE:
        if (etat->autre[0])
            composer_texte(texte, taille, "status.searching", { "computer", autre });
        else
            wcsncpy_s(texte, taille, lire_texte("status.none"), _TRUNCATE);
        break;
    case LIAISON_CONNEXION: composer_texte(texte, taille, "status.connecting", { "computer", autre }); break;
    case LIAISON_APPAIRAGE: composer_texte(texte, taille, "status.code", { "computer", autre }); break;
    case LIAISON_CONNECTEE: {
        char numero[TAILLE_NUMERO_VERSION];
        if (etat->pilote != PILOTE_NORMAL) {
            composer_texte(texte, taille, "status.connected_without_screens", { "computer", autre });
            break;
        }
        if (!mise_a_jour_en_cours(etat)) {
            composer_texte(texte, taille, "status.connected", { "computer", autre }, { "time", heure });
            break;
        }
        ecrire_numero_version(&etat->mise_a_jour.proposee, numero);
        composer_texte(texte, taille, "status.updating", { "version", .utf8 = numero });
        break;
    }
    case LIAISON_COUPEE: composer_texte(texte, taille, "status.lost", { "computer", autre }); break;
    case LIAISON_MODE_ESSAI: composer_texte(texte, taille, "status.test_mode", { "time", heure }); break;
    case LIAISON_TERMINEE: composer_texte(texte, taille, "status.disconnected", { "computer", autre }); break;
    case LIAISON_REFUSE_PAR_ATTENDU:
        composer_texte(texte, taille, "status.waiting_for_other", { "computer", autre });
        break;
    case LIAISON_ATTENDU_ABSENT:
    case LIAISON_ATTENDU_OCCUPE: {
        WCHAR detail[TAILLE_DETAIL_ETAT];
        if (!MultiByteToWideChar(CP_UTF8, 0, etat->detail, -1, detail, _countof(detail)))
            detail[0] = 0;
        if (etat->etat == LIAISON_ATTENDU_ABSENT)
            composer_texte(texte, taille, "status.not_found", { "computer", autre }, { "available", detail });
        else
            composer_texte(texte, taille, "status.busy", { "computer", autre }, { "other_computer", detail });
        break;
    }
    case LIAISON_VERSIONS_DIFFERENTES: {
        const uint32_t etape = etat->mise_a_jour.etape;
        if (mise_a_jour_en_cours(etat)) {
            char numero[TAILLE_NUMERO_VERSION];
            ecrire_numero_version(&etat->mise_a_jour.proposee, numero);
            composer_texte(texte, taille, "status.updating", { "version", .utf8 = numero });
        } else if (etat->protocole_autre < VERSION_PROTOCOLE) {
            composer_texte(texte, taille, etape == MISE_A_JOUR_FOURNIE ? "status.accept_update_there"
                                                                             : "status.too_old_there",
                           { "computer", autre });
        } else {
            composer_texte(texte, taille,
                           etape == MISE_A_JOUR_PROPOSEE || etape == MISE_A_JOUR_ECARTEE ? "status.update_needed"
                                                                                        : "status.too_old_here",
                           { "computer", autre });
        }
        break;
    }
    default: texte[0] = 0; break;
    }
}

void expliquer_versions_differentes(const EtatLiaison *etat, WCHAR *texte, size_t taille)
{
    WCHAR autre[TAILLE_AUTRE_POSTE], constat[TAILLE_TEXTE_VERSIONS], que_faire[TAILLE_TEXTE_VERSIONS];
    lire_nom_de_l_autre(etat, autre);
    const int autre_ancien = etat->protocole_autre < VERSION_PROTOCOLE;
    composer_texte(constat, _countof(constat), autre_ancien ? "versions.too_old_there" : "versions.too_old_here",
                   { "computer", autre });
    switch (etat->mise_a_jour.etape) {
    case MISE_A_JOUR_FOURNIE:
        composer_texte(que_faire, _countof(que_faire), "versions.accept_there", { "computer", autre });
        break;
    case MISE_A_JOUR_PROPOSEE:
    case MISE_A_JOUR_ECARTEE:
        wcsncpy_s(que_faire, _countof(que_faire), lire_texte("versions.update_from_dashboard"), _TRUNCATE);
        break;
    case MISE_A_JOUR_ACCEPTEE:
    case MISE_A_JOUR_INSTALLEE:
        wcsncpy_s(que_faire, _countof(que_faire), lire_texte("versions.updating"), _TRUNCATE);
        break;
    default:
        composer_texte(que_faire, _countof(que_faire),
                       autre_ancien ? "versions.install_there" : "versions.install_here", { "computer", autre });
        break;
    }
    _snwprintf_s(texte, taille, _TRUNCATE, L"%ls %ls", constat, que_faire);
}

void expliquer_attendu(const EtatLiaison *etat, WCHAR *texte, size_t taille)
{
    WCHAR autre[TAILLE_AUTRE_POSTE], detail[TAILLE_DETAIL_ETAT];
    lire_nom_de_l_autre(etat, autre);
    if (etat->etat == LIAISON_ATTENDU_OCCUPE && MultiByteToWideChar(CP_UTF8, 0, etat->detail, -1, detail, _countof(detail)))
        composer_texte(texte, taille, "notice.busy", { "computer", autre }, { "other_computer", detail });
    else
        composer_texte(texte, taille, "notice.not_found", { "computer", autre });
}

void decrire_proposition(const EtatLiaison *etat, WCHAR *texte, size_t taille)
{
    WCHAR autre[TAILLE_AUTRE_POSTE];
    char numero[TAILLE_NUMERO_VERSION];
    lire_nom_de_l_autre(etat, autre);
    ecrire_numero_version(&etat->mise_a_jour.proposee, numero);
    composer_texte(texte, taille, "notice.version_needed", { "version", .utf8 = numero }, { "computer", autre });
}

// Un résultat peut taire une version : paquet refusé avant que ses numéros soient sûrs
static int numero_connu(const FichePoste *fiche)
{
    return fiche->majeure || fiche->mineure || fiche->correctif;
}

void decrire_resultat(const ResultatMiseAJour *resultat, WCHAR *texte, size_t taille)
{
    char nouvelle[TAILLE_NUMERO_VERSION], ancienne[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&resultat->version, nouvelle);
    ecrire_numero_version(&resultat->depuis, ancienne);
    switch (resultat->issue) {
    case INSTALLATION_REUSSIE:
        composer_texte(texte, taille, "result.installed", { "version", .utf8 = nouvelle });
        break;
    case INSTALLATION_ANNULEE:
        if (numero_connu(&resultat->depuis))
            composer_texte(texte, taille, "result.kept", { "version", .utf8 = ancienne });
        else
            wcsncpy_s(texte, taille, lire_texte("result.old_kept"), _TRUNCATE);
        break;
    default:
        wcsncpy_s(texte, taille, lire_texte("result.failed"), _TRUNCATE);
        break;
    }
}

int lire_version_de(const EtatLiaison *etat, const char *nom, char numero[TAILLE_NUMERO_VERSION])
{
    if (_stricmp(etat->autre, nom) != 0 || !fiche_connue(&etat->fiche_autre) || etat->protocole_autre)
        return 0;
    ecrire_numero_version(&etat->fiche_autre, numero);
    return 1;
}

void ajouter_version(const EtatLiaison *etat, const char *nom, char *texte, size_t taille)
{
    if (_stricmp(etat->autre, nom) != 0 || !fiche_connue(&etat->fiche_autre))
        return;
    char numero[TAILLE_NUMERO_VERSION], ici[TAILLE_NUMERO_VERSION];
    size_t longueur = strlen(texte);
    if (lire_version_de(etat, nom, numero)) {
        snprintf(texte + longueur, taille - longueur, ", version %s", numero);
    } else if (numeros_utiles(etat, numero, ici)) {
        snprintf(texte + longueur, taille - longueur, " (%s)", numero);
    }
}
