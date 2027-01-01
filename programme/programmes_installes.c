#include "programmes_installes.h"

#include "icone_partage.h"
#include "mise_en_place.h"
#include "nom_produit.h"
#include "place_du_panneau.h"

#include <shlobj.h>
#include <tlhelp32.h>

#include <wchar.h>

#define DELAI_ETAT_SERVICE_MS 90000

int programme_installe(WCHAR dossier[MAX_PATH], WCHAR programme[MAX_PATH])
{
    PWSTR parent = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_ProgramFiles, 0, NULL, &parent)))
        return 0;
    int ecrits = swprintf(dossier, MAX_PATH, L"%ls\\" NOM_PRODUIT, parent);
    CoTaskMemFree(parent);
    return ecrits > 0 && swprintf(programme, MAX_PATH, L"%ls\\" NOM_PROGRAMME_PARTAGE, dossier) > 0;
}

int chemin_icone(const WCHAR *dossier, WCHAR icone[MAX_PATH])
{
    return swprintf(icone, MAX_PATH, L"%ls\\%ls", dossier, NOM_PROGRAMME_ICONE) > 0;
}

int copier_avec_patience(const WCHAR *source, const WCHAR *cible)
{
    for (int essai = 0; essai < 50; essai++) {
        if (CopyFileW(source, cible, FALSE))
            return 1;
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED)
            return 0;
        Sleep(100);
    }
    return 0;
}

int supprimer_avec_patience(const WCHAR *chemin)
{
    for (int essai = 0; essai < 50; essai++) {
        if (DeleteFileW(chemin) || GetLastError() == ERROR_FILE_NOT_FOUND)
            return 1;
        Sleep(100);
    }
    return 0;
}

void retirer_programmes_ecartes(const WCHAR *dossier, int arreter)
{
    WCHAR motif[MAX_PATH], fichier[MAX_PATH];
    WIN32_FIND_DATAW trouve;
    HANDLE recherche = swprintf(motif, MAX_PATH, L"%ls\\*" SUFFIXE_ECARTE L"*", dossier) > 0
                           ? FindFirstFileW(motif, &trouve)
                           : INVALID_HANDLE_VALUE;
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    do {
        if (swprintf(fichier, MAX_PATH, L"%ls\\%ls", dossier, trouve.cFileName) <= 0 || DeleteFileW(fichier))
            continue;
        if (!arreter || !arreter_exemplaires(fichier) || !supprimer_avec_patience(fichier))
            MoveFileExW(fichier, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    } while (FindNextFileW(recherche, &trouve));
    FindClose(recherche);
}

// Ferme la fenêtre de cette classe dans cette session, et attend la fin de son processus. Renvoie 0 s'il n'y en a pas.
static int fermer_fenetre_de_classe(const WCHAR *classe)
{
    HWND fenetre = FindWindowW(classe, NULL);
    if (!fenetre)
        return 0;
    DWORD identifiant = 0;
    GetWindowThreadProcessId(fenetre, &identifiant);
    HANDLE processus = OpenProcess(SYNCHRONIZE, FALSE, identifiant);
    PostMessageW(fenetre, WM_CLOSE, 0, 0);
    if (processus) {
        WaitForSingleObject(processus, 5000);
        CloseHandle(processus);
    }
    return 1;
}

int fermer_icone(void)
{
    int fermee = fermer_fenetre_de_classe(CLASSE_ICONE);
    fermer_fenetre_de_classe(CLASSE_PANNEAU);
    fermer_fenetre_de_classe(CLASSE_ATTENTE);
    // « Postes et réglages », fenêtre de versions déjà installées, qui tient aussi leur programme
    fermer_fenetre_de_classe(NOM_PRODUIT L"Postes");
    return fermee;
}

int arreter_exemplaires(const WCHAR *programme)
{
    int arretes = 0;
    HANDLE liste = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (liste == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W p = { .dwSize = sizeof p };
    for (BOOL suite = Process32FirstW(liste, &p); suite; suite = Process32NextW(liste, &p)) {
        HANDLE processus = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE,
                                       p.th32ProcessID);
        if (!processus)
            continue;
        WCHAR chemin[MAX_PATH];
        DWORD taille = MAX_PATH;
        if (p.th32ProcessID != GetCurrentProcessId() && QueryFullProcessImageNameW(processus, 0, chemin, &taille) &&
            _wcsicmp(chemin, programme) == 0 && TerminateProcess(processus, 0)) {
            WaitForSingleObject(processus, 5000);
            arretes++;
        }
        CloseHandle(processus);
    }
    CloseHandle(liste);
    return arretes;
}

HANDLE jeton_systeme(DWORD session)
{
    HANDLE jeton = NULL, copie = NULL;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &jeton))
        DuplicateTokenEx(jeton, TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenPrimary, &copie);
    if (jeton)
        CloseHandle(jeton);
    if (copie && !SetTokenInformation(copie, TokenSessionId, &session, sizeof session)) {
        CloseHandle(copie);
        copie = NULL;
    }
    return copie;
}

int arreter_service_installe(SC_HANDLE service)
{
    SERVICE_STATUS etat;
    ControlService(service, SERVICE_CONTROL_STOP, &etat);
    for (int k = 0; k < DELAI_ETAT_SERVICE_MS / 100; k++) {
        if (!QueryServiceStatus(service, &etat))
            return 0;
        if (etat.dwCurrentState == SERVICE_STOPPED)
            return 1;
        Sleep(100);
    }
    return 0;
}

int attendre_service_demarre(SC_HANDLE service)
{
    SERVICE_STATUS etat;
    for (int k = 0; k < 300; k++) {
        if (!QueryServiceStatus(service, &etat) || etat.dwCurrentState == SERVICE_STOPPED)
            return 0;
        if (etat.dwCurrentState == SERVICE_RUNNING)
            return 1;
        Sleep(100);
    }
    return 0;
}
