#include "dossiers_refuses.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <stdlib.h>
#include <wchar.h>

#include "fichiers_source.h"

#define TAILLE_CHEMIN 32768

// Refusés, comme tout dossier qui les contient
static const KNOWNFOLDERID *const SENSIBLES[] = {
    &FOLDERID_UserProfiles, &FOLDERID_Profile,         &FOLDERID_ProgramFilesX64, &FOLDERID_ProgramFilesX86,
    &FOLDERID_ProgramData,  &FOLDERID_RoamingAppData, &FOLDERID_LocalAppData,    &FOLDERID_LocalAppDataLow,
};

// À la racine de chaque lecteur
static const WCHAR *const SENSIBLES_DU_LECTEUR[] = { L"$Recycle.Bin", L"System Volume Information" };

static int meme_chemin(const WCHAR *a, const WCHAR *b)
{
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

// « \\?\C:\x » devient « C:\x », et « \\?\UNC\poste\x » « \\poste\x »
static void oter_prefixe(WCHAR *chemin)
{
    if (!wcsncmp(chemin, L"\\\\?\\UNC\\", 8))
        wmemmove(chemin + 2, chemin + 8, wcslen(chemin + 8) + 1);
    else if (!wcsncmp(chemin, L"\\\\?\\", 4))
        wmemmove(chemin, chemin + 4, wcslen(chemin + 4) + 1);
}

// Sans barre finale, sauf pour une racine
static void oter_barre_finale(WCHAR *chemin)
{
    size_t n = wcslen(chemin);
    if (n > 3 && chemin[n - 1] == L'\\')
        chemin[n - 1] = 0;
}

// Vrai chemin du dossier : lecteur d'emprunt (subst), noms courts et liens traversés sont résolus
static void resoudre(WCHAR *chemin)
{
    HANDLE dossier = CreateFileW(chemin, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                 FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (dossier == INVALID_HANDLE_VALUE)
        return;
    WCHAR *vrai = malloc(TAILLE_CHEMIN * sizeof *vrai);
    if (vrai) {
        DWORD n = GetFinalPathNameByHandleW(dossier, vrai, TAILLE_CHEMIN, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n && n < TAILLE_CHEMIN) {
            oter_prefixe(vrai);
            wcscpy_s(chemin, TAILLE_CHEMIN, vrai);
        }
        free(vrai);
    }
    CloseHandle(dossier);
}

// Compte d'un utilisateur, le sien ou un autre ; « Public » est fait pour échanger des fichiers
static int est_un_compte(const WCHAR *chemin, const WCHAR *comptes)
{
    if (!est_dans_le_dossier(chemin, comptes) || meme_chemin(chemin, comptes))
        return 0;
    const WCHAR *nom = chemin + wcslen(comptes) + 1;
    return !wcschr(nom, L'\\') && !meme_chemin(nom, L"Public");
}

static int est_sensible(const WCHAR *chemin)
{
    WCHAR windows[MAX_PATH];
    UINT n = GetSystemWindowsDirectoryW(windows, MAX_PATH);
    if (n && n < MAX_PATH && (est_dans_le_dossier(chemin, windows) || est_dans_le_dossier(windows, chemin)))
        return 1;
    for (int i = 0; i < (int)(sizeof SENSIBLES / sizeof *SENSIBLES); i++) {
        PWSTR sensible = NULL;
        int trouve = SUCCEEDED(SHGetKnownFolderPath(SENSIBLES[i], KF_FLAG_DONT_VERIFY, NULL, &sensible)) &&
                     (est_dans_le_dossier(sensible, chemin) ||
                      (SENSIBLES[i] == &FOLDERID_UserProfiles && est_un_compte(chemin, sensible)));
        CoTaskMemFree(sensible);
        if (trouve)
            return 1;
    }
    if (chemin[0] && chemin[1] == L':' && chemin[2] == L'\\')
        for (int i = 0; i < (int)(sizeof SENSIBLES_DU_LECTEUR / sizeof *SENSIBLES_DU_LECTEUR); i++)
            if (meme_chemin(chemin + 3, SENSIBLES_DU_LECTEUR[i]))
                return 1;
    return 0;
}

RefusDeDon refus_du_dossier(const WCHAR *chemin)
{
    WCHAR *complet = malloc(TAILLE_CHEMIN * sizeof *complet);
    // Dans le doute, rien n'est donné
    RefusDeDon refus = DON_REFUSE_SENSIBLE;
    if (!complet)
        return refus;
    DWORD n = GetFullPathNameW(chemin, TAILLE_CHEMIN, complet, NULL);
    if (n && n < TAILLE_CHEMIN) {
        oter_prefixe(complet);
        oter_barre_finale(complet);
        int racine = PathIsRootW(complet);
        if (!racine) {
            resoudre(complet);
            oter_barre_finale(complet);
            racine = PathIsRootW(complet);
        }
        refus = racine ? DON_REFUSE_RACINE : est_sensible(complet) ? DON_REFUSE_SENSIBLE : DON_PERMIS;
    }
    free(complet);
    return refus;
}
