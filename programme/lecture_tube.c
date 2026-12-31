// Échanges de l'icône avec les tubes du partage (lecture_tube.h)
#include "lecture_tube.h"

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

HANDLE ouvrir_tube_du_partage(const WCHAR *format, DWORD acces, DWORD attente_ms)
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    WCHAR nom[64];
    swprintf(nom, _countof(nom), format, session);
    HANDLE tube = INVALID_HANDLE_VALUE;
    for (int essai = 0; essai < 2 && tube == INVALID_HANDLE_VALUE; essai++) {
        tube = CreateFileW(nom, acces, 0, NULL, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        if (tube == INVALID_HANDLE_VALUE && (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(nom, attente_ms)))
            break;
    }
    return tube;
}

static DWORD echanger(HANDLE tube, void *tampon, DWORD taille, DWORD delai_ms, int ecriture)
{
    OVERLAPPED suivi = { .hEvent = CreateEventW(NULL, TRUE, FALSE, NULL) };
    if (!suivi.hEvent)
        return 0;
    DWORD faits = 0, erreur = ERROR_SUCCESS;
    BOOL lance = ecriture ? WriteFile(tube, tampon, taille, NULL, &suivi) : ReadFile(tube, tampon, taille, NULL, &suivi);
    if (!lance)
        erreur = GetLastError();
    if (lance || erreur == ERROR_IO_PENDING) {
        int en_retard = WaitForSingleObject(suivi.hEvent, delai_ms) != WAIT_OBJECT_0;
        // Le tampon et suivi doivent être libres avant de revenir
        if (en_retard)
            CancelIoEx(tube, &suivi);
        if (GetOverlappedResult(tube, &suivi, &faits, TRUE))
            erreur = ERROR_SUCCESS;
        else {
            erreur = en_retard ? WAIT_TIMEOUT : GetLastError();
            faits = 0;
        }
    }
    CloseHandle(suivi.hEvent);
    SetLastError(erreur);
    return faits;
}

DWORD lire_tube(HANDLE tube, void *tampon, DWORD taille, DWORD delai_ms)
{
    return echanger(tube, tampon, taille, delai_ms, 0);
}

DWORD ecrire_tube(HANDLE tube, const void *tampon, DWORD taille, DWORD delai_ms)
{
    return echanger(tube, (void *)tampon, taille, delai_ms, 1);
}
