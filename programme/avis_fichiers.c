#include "avis_fichiers.h"

#include <winternl.h>

#include <cfapi.h>
#include <shlobj.h>

#include <stdio.h>
#include <wchar.h>

#include "dossiers_refuses.h"
#include "fichiers_demande.h"
#include "textes.h"

static int est_un_dossier_du_partage(const WCHAR *dossier)
{
    CF_SYNC_ROOT_PROVIDER_INFO infos;
    DWORD lus = 0;
    return SUCCEEDED(CfGetSyncRootInfoByPath(dossier, CF_SYNC_ROOT_INFO_PROVIDER, &infos, sizeof infos, &lus)) &&
           !wcscmp(infos.ProviderName, FOURNISSEUR_DEMANDE);
}

static int compter(const WCHAR *dossier)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    int nombre = 0;
    if (swprintf(chemin, MAX_PATH, L"%ls\\*", dossier) < 0)
        return 0;
    HANDLE recherche = FindFirstFileW(chemin, &d);
    if (recherche == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
            continue;
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            // Un lien vers un autre dossier n'est pas suivi
            int lien = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                       (d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
            if (!lien && swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, d.cFileName) > 0)
                nombre += compter(chemin);
        } else {
            nombre += !est_fichier_intact(&d);
        }
    } while (FindNextFileW(recherche, &d));
    FindClose(recherche);
    return nombre;
}

int compter_fichiers_laisses(WCHAR dossier[MAX_PATH])
{
    WCHAR *profil = NULL, chemin[MAX_PATH];
    int nombre = 0;
    dossier[0] = 0;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_Profile, 0, NULL, &profil)))
        return 0;
    WIN32_FIND_DATAW d = { 0 };
    HANDLE recherche = INVALID_HANDLE_VALUE;
    if (swprintf(chemin, MAX_PATH, L"%ls\\%ls\\*", profil, DOSSIER_COMMUN) > 0)
        recherche = FindFirstFileW(chemin, &d);
    if (recherche != INVALID_HANDLE_VALUE) {
        do {
            if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(d.cFileName, L".") ||
                !wcscmp(d.cFileName, L"..") ||
                swprintf(chemin, MAX_PATH, L"%ls\\%ls\\%ls", profil, DOSSIER_COMMUN, d.cFileName) < 0 ||
                !est_un_dossier_du_partage(chemin))
                continue;
            int ici = compter(chemin);
            if (ici && !nombre)
                wcscpy_s(dossier, MAX_PATH, chemin);
            nombre += ici;
        } while (FindNextFileW(recherche, &d));
        FindClose(recherche);
    }
    CoTaskMemFree(profil);
    return nombre;
}

// Le chemin entier est montré : « C:\ » n'a pas de nom
static void texte_non_donne(uint32_t refus, const WCHAR *chemin, const WCHAR *autre, WCHAR *texte, size_t taille)
{
    WCHAR montre[80];
    // Trop long : sa fin est la plus parlante
    const size_t n = wcslen(chemin), place = _countof(montre) - 2;
    swprintf(montre, _countof(montre), L"%ls%ls", n > place ? L"…" : L"", n > place ? chemin + n - place : chemin);
    switch (refus) {
    case DON_REFUSE_RACINE:
        wcsncpy_s(texte, taille, lire_texte("copy.whole_drive"), _TRUNCATE);
        break;
    case DON_REFUSE_SENSIBLE:
        composer_texte(texte, taille, "copy.protected_folder", { "path", montre });
        break;
    case DON_REFUSE_TROP:
        composer_texte(texte, taille, "copy.too_many_files", { "path", montre });
        break;
    default: composer_texte(texte, taille, "copy.unknown_reason", { "path", montre }, { "computer", autre }); break;
    }
}

void texte_non_renvoye(const EtatLiaison *etat, uint32_t nouveaux, WCHAR *texte, size_t taille)
{
    static const char *const CAUSES[] = {
        [RENVOI_ORIGINAL_CHANGE] = "reason.modified",      [RENVOI_IMPOSSIBLE] = "reason.not_writable",
        [RENVOI_LIAISON_COUPEE] = "reason.connection_lost",        [RENVOI_EXISTE_DEJA] = "reason.name_taken",
        [RENVOI_CONTENU_INCONNU] = "reason.folder_not_empty",
    };
    WCHAR chemin[TAILLE_FICHIER_ETAT], autre[TAILLE_AUTRE_POSTE], nom[60];
    if (!MultiByteToWideChar(CP_UTF8, 0, etat->fichier, -1, chemin, TAILLE_FICHIER_ETAT))
        chemin[0] = 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, etat->autre, -1, autre, TAILLE_AUTRE_POSTE))
        autre[0] = 0;
    if (etat->geste == GESTE_DONNER) {
        texte_non_donne(etat->cause, chemin, autre, texte, taille);
        return;
    }
    const WCHAR *barre = wcsrchr(chemin, L'\\');
    wcsncpy_s(nom, _countof(nom), barre ? barre + 1 : chemin, _TRUNCATE);
    const WCHAR *cause =
        lire_texte(etat->cause < _countof(CAUSES) && CAUSES[etat->cause] ? CAUSES[etat->cause] : "reason.unknown");
    if (nouveaux > 1)
        composer_texte(texte, taille, "files.several_not_done", { "computer", autre }, { "count", .nombre = nouveaux },
                       { "file", nom }, { "reason", cause });
    else
        composer_texte(texte, taille,
                       etat->geste == GESTE_RENOMMER  ? "files.not_renamed"
                       : etat->geste == GESTE_EFFACER ? "files.not_deleted"
                                                      : "files.not_saved",
                       { "file", nom }, { "computer", autre }, { "reason", cause });
}

void texte_laisses(int nombre, const WCHAR *dossier, WCHAR *texte, size_t taille)
{
    const WCHAR *poste = wcsrchr(dossier, L'\\');
    poste = poste ? poste + 1 : dossier;
    if (nombre > 1)
        composer_texte(texte, taille, "files.several_left", { "computer", poste },
                       { "count", .nombre = (unsigned)nombre });
    else
        composer_texte(texte, taille, "files.one_left", { "computer", poste });
}
