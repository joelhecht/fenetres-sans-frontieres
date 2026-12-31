// Pour les essais qui se servent de dossiers à noms fixes : efface au départ ce qu'un essai interrompu a laissé.
#ifndef MENAGE_ESSAI_H
#define MENAGE_ESSAI_H

#include <windows.h>

// Avant cfapi.h, qui se sert de NTSTATUS sans le définir
#include <winternl.h>

#include <cfapi.h>

#include <stdio.h>
#include <wchar.h>

// Un lien vers un autre dossier est retiré sans être suivi
static void effacer_reste(const WCHAR *dossier)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (swprintf(chemin, MAX_PATH, L"%ls\\*", dossier) < 0)
        return;
    HANDLE r = FindFirstFileW(chemin, &d);
    if (r != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..") ||
                swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, d.cFileName) < 0)
                continue;
            const int lien = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                             (d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
            if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                SetFileAttributesW(chemin, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(chemin);
            } else if (lien) {
                RemoveDirectoryW(chemin);
            } else {
                effacer_reste(chemin);
            }
        } while (FindNextFileW(r, &d));
        FindClose(r);
    }
    // Dossier de fichiers à la demande : Windows le tient pour tel jusqu'à cet appel, sans effet sur un dossier ordinaire
    CfUnregisterSyncRoot(dossier);
    RemoveDirectoryW(dossier);
}

// Efface ces dossiers, propres à l'essai nom. Renvoie 0 si l'un d'eux résiste, ou si le même essai tourne déjà : ils sont
// alors à lui.
static inline int nettoyer_avant_essai(const WCHAR *nom, const WCHAR *const *dossiers, int nombre)
{
    WCHAR verrou[MAX_PATH];
    swprintf(verrou, MAX_PATH, L"Local\\EssaiPartageFenetres_%ls", nom);
    // Gardé jusqu'à la fin du processus
    if (!CreateMutexW(NULL, FALSE, verrou) || GetLastError() == ERROR_ALREADY_EXISTS) {
        printf("L'essai %ls tourne déjà : rien fait\n", nom);
        return 0;
    }
    for (int i = 0; i < nombre; i++) {
        // Un programme lancé par l'essai interrompu peut tenir un fichier encore quelques secondes
        for (int k = 0; k < 50 && GetFileAttributesW(dossiers[i]) != INVALID_FILE_ATTRIBUTES; k++) {
            if (k)
                Sleep(200);
            else
                printf("Reste d'un essai interrompu, effacé : %ls\n", dossiers[i]);
            effacer_reste(dossiers[i]);
        }
        if (GetFileAttributesW(dossiers[i]) != INVALID_FILE_ATTRIBUTES) {
            printf("%ls ne s'efface pas : rien fait\n", dossiers[i]);
            return 0;
        }
    }
    return 1;
}

#endif
