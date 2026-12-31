// Tube du diagnostic, côté partage (diagnostic.h)
#include "diagnostic.h"

#include "etat_liaison.h"

#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

static void (*remplir_diagnostic)(DiagnosticPartage *diagnostic);

// Une seule instance, gardée d'un client à l'autre, comme le tube de l'état
static DWORD WINAPI servir_diagnostic(LPVOID parametre)
{
    HANDLE tube = parametre;
    for (;;) {
        if (ConnectNamedPipe(tube, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) {
            DiagnosticPartage diagnostic = { .version = VERSION_DIAGNOSTIC, .processus = GetCurrentProcessId() };
            remplir_diagnostic(&diagnostic);
            DWORD ecrits;
            // Attend que l'icône ait lu : la déconnexion jetterait ce qui reste dans le tube
            if (WriteFile(tube, &diagnostic, sizeof diagnostic, &ecrits, NULL))
                FlushFileBuffers(tube);
        }
        DisconnectNamedPipe(tube);
    }
}

int demarrer_diagnostic(void (*remplir)(DiagnosticPartage *diagnostic))
{
    PSECURITY_DESCRIPTOR descripteur = descripteur_tube_icone();
    if (!descripteur)
        return 0;
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    WCHAR nom[64];
    swprintf(nom, _countof(nom), FORMAT_NOM_TUBE_DIAGNOSTIC, session);
    SECURITY_ATTRIBUTES attributs = { .nLength = sizeof attributs, .lpSecurityDescriptor = descripteur };
    HANDLE tube = CreateNamedPipeW(nom, PIPE_ACCESS_OUTBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   PIPE_TYPE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                   sizeof(DiagnosticPartage), 0, 0, &attributs);
    DWORD erreur = GetLastError();
    LocalFree(descripteur);
    if (tube == INVALID_HANDLE_VALUE) {
        printf("Diagnostic impossible : tube %ls impossible à créer (erreur %lu)\n", nom, erreur);
        return 0;
    }
    remplir_diagnostic = remplir;
    HANDLE fil = CreateThread(NULL, 0, servir_diagnostic, tube, 0, NULL);
    if (!fil) {
        CloseHandle(tube);
        return 0;
    }
    CloseHandle(fil);
    return 1;
}
