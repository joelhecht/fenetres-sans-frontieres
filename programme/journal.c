#include "journal.h"

#include "protocole.h"
#include "version_produit.h"

#include <io.h>
#include <share.h>
#include <stdio.h>
#include <wchar.h>

#define JOURS_JOURNAUX 30

// Supprime les journaux du dossier commençant par ce préfixe et plus vieux que JOURS_JOURNAUX
static void purger_journaux(const WCHAR *dossier, const WCHAR *prefixe)
{
    WCHAR motif[MAX_PATH];
    swprintf(motif, MAX_PATH, L"%ls\\%ls_*.log", dossier, prefixe);
    FILETIME maintenant;
    GetSystemTimeAsFileTime(&maintenant);
    ULONGLONG limite = ((ULONGLONG)maintenant.dwHighDateTime << 32 | maintenant.dwLowDateTime) -
                       (ULONGLONG)JOURS_JOURNAUX * 24 * 3600 * 10000000;
    WIN32_FIND_DATAW trouve;
    HANDLE recherche = FindFirstFileW(motif, &trouve);
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    do {
        ULONGLONG date = (ULONGLONG)trouve.ftLastWriteTime.dwHighDateTime << 32 | trouve.ftLastWriteTime.dwLowDateTime;
        if (date < limite && !(trouve.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            WCHAR chemin[MAX_PATH];
            swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, trouve.cFileName);
            DeleteFileW(chemin);
        }
    } while (FindNextFileW(recherche, &trouve));
    FindClose(recherche);
}

int ecrire_dans_journal(const Rangement *rangement, const WCHAR *prefixe)
{
    WCHAR dossier[MAX_PATH], chemin[MAX_PATH];
    char date[TAILLE_DATE];
    date_du_jour(date);
    swprintf(dossier, MAX_PATH, L"%ls\\journaux", rangement->dossier);
    if (!CreateDirectoryW(dossier, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
        return 0;
    purger_journaux(dossier, prefixe);
    swprintf(chemin, MAX_PATH, L"%ls\\%ls_%hs.log", dossier, prefixe, date);
    // Ouvert en partage, pour pouvoir le lire pendant que le programme tourne. Les sorties sont d'abord dirigées vers
    // NUL : sans console, elles n'ont pas de descripteur à remplacer.
    FILE *journal = _wfsopen(chemin, L"a", _SH_DENYNO), *rien = NULL;
    if (!journal)
        return 0;
    int branche = !_wfreopen_s(&rien, L"NUL", L"w", stdout) && !_wfreopen_s(&rien, L"NUL", L"w", stderr) &&
                  _dup2(_fileno(journal), _fileno(stdout)) == 0 && _dup2(_fileno(journal), _fileno(stderr)) == 0;
    fclose(journal);
    if (!branche)
        return 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    SYSTEMTIME heure;
    GetLocalTime(&heure);
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    printf("\n=== Lancement le %s à %02u:%02u:%02u, processus %lu, session %lu ===\n", date, heure.wHour,
           heure.wMinute, heure.wSecond, GetCurrentProcessId(), session);
    printf("Version %s (protocole %d)\n", VERSION_PRODUIT, VERSION_PROTOCOLE);
    return 1;
}
