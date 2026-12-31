// Pour les essais : retrouve dans la corbeille ce qui vient d'un dossier d'essai, et l'en retire.
// Le reste n'est pas touché.
#ifndef CORBEILLE_ESSAI_H
#define CORBEILLE_ESSAI_H

#include <windows.h>

#include <sddl.h>

#include <stdio.h>
#include <wchar.h>

static void effacer_de_la_corbeille(const WCHAR *chemin)
{
    WCHAR motif[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (!(GetFileAttributesW(chemin) & FILE_ATTRIBUTE_DIRECTORY)) {
        DeleteFileW(chemin);
        return;
    }
    swprintf(motif, MAX_PATH, L"%ls\\*", chemin);
    HANDLE r = FindFirstFileW(motif, &d);
    if (r != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
                continue;
            swprintf(motif, MAX_PATH, L"%ls\\%ls", chemin, d.cFileName);
            effacer_de_la_corbeille(motif);
        } while (FindNextFileW(r, &d));
        FindClose(r);
    }
    RemoveDirectoryW(chemin);
}

// Nombre d'éléments de la corbeille du disque C dont le chemin d'origine est complet,
// ou se trouve dessous si dessous vaut 1.
// Un fichier « $I… » y décrit chaque élément (chemin d'origine à l'octet 28), « $R… » en est le contenu.
static inline int compter_corbeille(const WCHAR *complet, int dessous, int retirer)
{
    HANDLE jeton;
    BYTE place[256];
    DWORD n;
    WCHAR *sid = NULL, dossier[MAX_PATH], chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    int trouves = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &jeton))
        return -1;
    int bon = GetTokenInformation(jeton, TokenUser, place, sizeof place, &n) &&
              ConvertSidToStringSidW(((TOKEN_USER *)place)->User.Sid, &sid);
    CloseHandle(jeton);
    if (!bon)
        return -1;
    swprintf(dossier, MAX_PATH, L"C:\\$Recycle.Bin\\%ls", sid);
    LocalFree(sid);
    swprintf(chemin, MAX_PATH, L"%ls\\$I*", dossier);
    HANDLE r = FindFirstFileW(chemin, &d);
    if (r == INVALID_HANDLE_VALUE)
        return 0;
    do {
        struct {
            BYTE entete[28];
            WCHAR origine[MAX_PATH];
        } infos = { 0 };
        swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, d.cFileName);
        FILE *f = _wfopen(chemin, L"rb");
        size_t lus = f ? fread(&infos, 1, sizeof infos - sizeof(WCHAR), f) : 0;
        if (f)
            fclose(f);
        size_t longueur = wcslen(complet);
        if (lus <= sizeof infos.entete || _wcsnicmp(infos.origine, complet, longueur) ||
            !(infos.origine[longueur] == 0 || (dessous && infos.origine[longueur] == L'\\')))
            continue;
        trouves++;
        if (retirer) {
            DeleteFileW(chemin);
            swprintf(chemin, MAX_PATH, L"%ls\\$R%ls", dossier, d.cFileName + 2);
            effacer_de_la_corbeille(chemin);
        }
    } while (FindNextFileW(r, &d));
    FindClose(r);
    return trouves;
}

#endif
