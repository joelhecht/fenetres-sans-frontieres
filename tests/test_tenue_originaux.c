// Original tenu tant qu'un programme de l'autre poste tient le fichier posé, sur un seul poste : seule la liaison est
// remplacée par des appels directs. Le programme qui tient le fichier est celui-ci, relancé :
//   test_tenue_originaux tenir CHEMIN PARTAGE MS [ecrire]
// Originaux dans %TEMP%\essai_tenue, dossier à la demande %USERPROFILE%\partage\TEST-TENUE, effacés à la fin,
// et au départ si un essai interrompu les a laissés.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <shlobj.h>

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "ecriture_source.h"
#include "fichiers_demande.h"
#include "fichiers_source.h"
#include "menage_essai.h"
#include "tenue_originaux.h"

static int echecs;
#define VERIFIER(condition) \
    do { \
        if (!(condition)) { \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            echecs++; \
        } \
    } while (0)

#define NUMERO 9
#define TOUT_PERMIS (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

static FichiersSource source;
static SRWLOCK verrou_source = SRWLOCK_INIT;
static WCHAR original[MAX_PATH];
static const WCHAR *ici;
static volatile LONG lectures, avis, renvois;
static volatile LONG perdre_avis, depart_ecriture, ecriture_faite;
static volatile LONG64 fichier_ecrit;

static int64_t servir(uint32_t numero, uint32_t rang, uint64_t position, uint8_t *tampon, uint32_t taille)
{
    (void)numero;
    InterlockedIncrement(&lectures);
    AcquireSRWLockExclusive(&verrou_source);
    int64_t lus = lire_tranche_source(&source, rang, position, tampon, taille);
    fermer_source(&source);
    ReleaseSRWLockExclusive(&verrou_source);
    return lus;
}

static EtatRenvoi renvoyer(const TrancheModifiee *tranche)
{
    AcquireSRWLockExclusive(&verrou_source);
    EtatRenvoi etat = ecrire_tranche_source(&source, tranche);
    ReleaseSRWLockExclusive(&verrou_source);
    InterlockedIncrement(&renvois);
    return etat;
}

static void tenue_changee(const TenueOriginal *t)
{
    uint8_t message[TAILLE_TENUE_ORIGINAL];
    TenueOriginal lue;
    InterlockedIncrement(&avis);
    if (perdre_avis)
        return;
    ecrire_tenue_original(t, message);
    if (lire_tenue_original(message, sizeof message, &lue))
        tenir_original(&lue, original);
}

// Ce qu'un programme d'ici ne peut pas faire de l'original (InterditTenue)
static uint32_t interdits(void)
{
    uint32_t trouves = 0;
    HANDLE f = CreateFileW(original, FILE_WRITE_DATA, TOUT_PERMIS, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    else if (GetLastError() == ERROR_SHARING_VIOLATION)
        trouves |= INTERDIT_ECRIRE;
    f = CreateFileW(original, DELETE, TOUT_PERMIS, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    else if (GetLastError() == ERROR_SHARING_VIOLATION)
        trouves |= INTERDIT_EFFACER;
    return trouves;
}

static int deviennent(uint32_t attendus, DWORD delai_ms)
{
    // interdits ouvre l'original, et empêche de le tenir si les deux ouvertures se croisent : la tenue est retentée,
    // comme le fait la minuterie du partage
    ULONGLONG debut = GetTickCount64();
    while (interdits() != attendus && GetTickCount64() - debut < delai_ms) {
        Sleep(20);
        retenter_tenues();
    }
    printf("  interdits %u après %llu ms\n", interdits(), GetTickCount64() - debut);
    return interdits() == attendus;
}

static int contient(const WCHAR *chemin, const char *texte)
{
    char lu[64] = "";
    FILE *f = _wfopen(chemin, L"rb");
    if (f) {
        lu[fread(lu, 1, sizeof lu - 1, f)] = 0;
        fclose(f);
    }
    return f && !strcmp(lu, texte);
}

// Change selon le fichier qui porte ce nom
static LONG64 identite(HANDLE f)
{
    BY_HANDLE_FILE_INFORMATION infos = { 0 };
    GetFileInformationByHandle(f, &infos);
    return (LONG64)infos.nFileIndexHigh << 32 | infos.nFileIndexLow;
}

// Un programme de ce côté qui enregistre dans l'original, à un instant pris au hasard pendant son remplacement
static DWORD WINAPI enregistrer_pendant(LPVOID parametre)
{
    LONG attente_us = (LONG)(INT_PTR)parametre;
    LARGE_INTEGER frequence, debut, maintenant;
    QueryPerformanceFrequency(&frequence);
    while (!depart_ecriture)
        YieldProcessor();
    QueryPerformanceCounter(&debut);
    do
        QueryPerformanceCounter(&maintenant);
    while ((maintenant.QuadPart - debut.QuadPart) * 1000000 / frequence.QuadPart < attente_us);
    HANDLE f = CreateFileW(original, GENERIC_WRITE, TOUT_PERMIS, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = 0;
    if (f != INVALID_HANDLE_VALUE) {
        InterlockedExchange64(&fichier_ecrit, identite(f));
        InterlockedExchange(&ecriture_faite, WriteFile(f, "A", 1, &n, NULL) && n == 1);
        CloseHandle(f);
    }
    return 0;
}

// Enregistrements d'ici effacés par le remplacement, qui pourtant se dit réussi
static int enregistrements_perdus(int nombre)
{
    int perdus = 0, remplaces = 0, refuses = 0, ecrits = 0;
    for (int i = 0; i < nombre; i++) {
        HANDLE f = CreateFileW(original, GENERIC_READ, TOUT_PERMIS, NULL, OPEN_EXISTING, 0, NULL);
        LONG64 ancien = identite(f);
        CloseHandle(f);
        TrancheModifiee t = { .numero_annonce = NUMERO, .rang = 0, .octets = (const uint8_t *)"version de B",
                              .taille = 12, .taille_totale = 12, .date_ecriture = 1700000000000000LL + i };
        lire_taille_et_date(original, &t.taille_connue, &t.date_connue);
        depart_ecriture = ecriture_faite = 0;
        HANDLE fil = CreateThread(NULL, 0, enregistrer_pendant, (LPVOID)(INT_PTR)(i * 7919 % 4000), 0, NULL);
        Sleep(1);
        InterlockedExchange(&depart_ecriture, 1);
        EtatRenvoi etat = ecrire_tranche_source(&source, &t);
        WaitForSingleObject(fil, INFINITE);
        CloseHandle(fil);
        remplaces += etat == RENVOI_FAIT;
        refuses += etat != RENVOI_FAIT;
        ecrits += ecriture_faite != 0;
        perdus += etat == RENVOI_FAIT && ecriture_faite && fichier_ecrit == ancien;
    }
    printf("  %d remplacement(s), %d refus, %d enregistrement(s) d'ici dont %d perdu(s)\n", remplaces, refuses, ecrits,
           perdus);
    return perdus;
}

static int tenir(int nb, WCHAR **arguments)
{
    int ecrire = nb > 5;
    HANDLE f = CreateFileW(arguments[2], GENERIC_READ | (ecrire ? GENERIC_WRITE : 0), (DWORD)_wtoi(arguments[3]), NULL,
                           OPEN_EXISTING, 0, NULL);
    char octets[64];
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE || !ReadFile(f, octets, sizeof octets, &n, NULL))
        return 1;
    if (ecrire && (SetFilePointer(f, 0, NULL, FILE_BEGIN) || !WriteFile(f, "tenu et écrit", 14, &n, NULL)))
        return 1;
    Sleep((DWORD)_wtoi(arguments[4]));
    CloseHandle(f);
    return 0;
}

static HANDLE lancer(DWORD partage, int duree_ms, const WCHAR *suite)
{
    WCHAR moi[MAX_PATH], commande[3 * MAX_PATH];
    STARTUPINFOW demarrage = { .cb = sizeof demarrage };
    PROCESS_INFORMATION p;
    GetModuleFileNameW(NULL, moi, MAX_PATH);
    swprintf(commande, 3 * MAX_PATH, L"\"%ls\" tenir \"%ls\" %lu %d %ls", moi, ici, partage, duree_ms, suite);
    if (!CreateProcessW(NULL, commande, NULL, NULL, FALSE, 0, NULL, NULL, &demarrage, &p))
        return NULL;
    CloseHandle(p.hThread);
    return p.hProcess;
}

static int fini(HANDLE programme)
{
    DWORD code = 1;
    if (programme) {
        WaitForSingleObject(programme, 20000);
        GetExitCodeProcess(programme, &code);
        CloseHandle(programme);
    }
    return code == 0;
}

int wmain(int nb, WCHAR **arguments)
{
    if (nb >= 5 && !wcscmp(arguments[1], L"tenir"))
        return tenir(nb, arguments);
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, NULL, _IONBF, 0);
    WCHAR dossier[MAX_PATH], profil[MAX_PATH], racine[MAX_PATH];
    GetTempPathW(MAX_PATH, dossier);
    GetLongPathNameW(dossier, dossier, MAX_PATH);
    wcscat(dossier, L"essai_tenue");
    swprintf(original, MAX_PATH, L"%ls\\texte.txt", dossier);
    GetEnvironmentVariableW(L"USERPROFILE", profil, MAX_PATH);
    swprintf(racine, MAX_PATH, L"%ls\\partage\\TEST-TENUE", profil);
    if (!nettoyer_avant_essai(L"tenue", (const WCHAR *[]){ racine, dossier }, 2) || !CreateDirectoryW(dossier, NULL))
        return 1;
    FILE *f = _wfopen(original, L"wb");
    VERIFIER(f && fputs("original", f) >= 0);
    if (f)
        fclose(f);
    struct {
        DROPFILES entete;
        WCHAR chemins[MAX_PATH + 1];
    } bloc = { { sizeof(DROPFILES), { 0, 0 }, 0, TRUE } };
    wcscpy(bloc.chemins, original);
    VERIFIER(lister_fichiers_source((const uint8_t *)&bloc, sizeof bloc, &source) && source.nombre == 1);
    annoncer_tenues(tenue_changee);
    preparer_fichiers_demande("TEST-TENUE", servir, renvoyer);
    uint32_t rang = 0;
    size_t occupe;
    WCHAR *poses = poser_fichiers_demande(NUMERO, source.fichiers, &rang, 1, &occupe);
    VERIFIER(poses != NULL);
    if (!poses)
        return 1;
    ici = poses;

    // Les mêmes interdictions que celles du programme, puis plus aucune
    static const struct {
        const char *nom;
        DWORD partage;
        uint32_t attendus;
    } CAS[] = { { "lecture permise", FILE_SHARE_READ, INTERDIT_ECRIRE | INTERDIT_EFFACER },
                { "lecture et écriture permises", FILE_SHARE_READ | FILE_SHARE_WRITE, INTERDIT_EFFACER },
                { "rien permis", 0, INTERDIT_ECRIRE | INTERDIT_EFFACER } };
    for (int i = 0; i < (int)_countof(CAS); i++) {
        printf("%s\n", CAS[i].nom);
        HANDLE p = lancer(CAS[i].partage, 2500, L"");
        VERIFIER(deviennent(CAS[i].attendus, 1500));
        VERIFIER(contient(original, "original"));
        VERIFIER(fini(p) && deviennent(0, 1500));
    }
    printf("tout permis, puis ouverture brève : rien à dire\n");
    LONG avant = avis;
    VERIFIER(fini(lancer(TOUT_PERMIS, 1200, L"")) && fini(lancer(FILE_SHARE_READ, 30, L"")));
    Sleep(800);
    VERIFIER(avis == avant && interdits() == 0);

    printf("programme tué\n");
    HANDLE p = lancer(FILE_SHARE_READ, 20000, L"");
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1500) && p && TerminateProcess(p, 1));
    VERIFIER(!fini(p) && deviennent(0, 2500));

    printf("coupure longue, où tout est rendu, puis reprise\n");
    p = lancer(FILE_SHARE_READ, 5000, L"");
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1500));
    bloquer_fichiers_demande(1);
    rendre_originaux();
    VERIFIER(interdits() == 0);
    Sleep(1500);
    VERIFIER(interdits() == 0);
    bloquer_fichiers_demande(0);
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1500));
    VERIFIER(fini(p) && deviennent(0, 1500));

    printf("coupure pendant laquelle le programme referme : tenu jusqu'à la reprise, puis libre\n");
    p = lancer(FILE_SHARE_READ, 1500, L"");
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1500));
    bloquer_fichiers_demande(1);
    VERIFIER(fini(p) && interdits() == (INTERDIT_ECRIRE | INTERDIT_EFFACER));
    Sleep(500);
    bloquer_fichiers_demande(0);
    VERIFIER(deviennent(0, 1500));
    rendre_originaux();

    printf("refermé, mais l'avis se perd dans la coupure : libre à la reprise\n");
    p = lancer(FILE_SHARE_READ, 1500, L"");
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1500));
    perdre_avis = 1;
    VERIFIER(fini(p));
    Sleep(1300);
    bloquer_fichiers_demande(1);
    Sleep(300);
    perdre_avis = 0;
    bloquer_fichiers_demande(0);
    VERIFIER(deviennent(0, 1500));
    rendre_originaux();

    printf("coupures trop brèves pour que la surveillance les voie\n");
    p = lancer(FILE_SHARE_READ, 6000, L"");
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1500));
    int repris = 0;
    for (int i = 0; i < 10; i++) {
        bloquer_fichiers_demande(1);
        rendre_originaux();
        bloquer_fichiers_demande(0);
        repris += deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 300);
    }
    printf("  tenu de nouveau %d fois sur 10\n", repris);
    VERIFIER(repris == 10);
    VERIFIER(fini(p) && deviennent(0, 1500));

    printf("un programme de ce côté écrit déjà dans l'original\n");
    HANDLE ecrivain = CreateFileW(original, GENERIC_WRITE, TOUT_PERMIS, NULL, OPEN_EXISTING, 0, NULL);
    p = lancer(FILE_SHARE_READ, 4000, L"");
    Sleep(1000);
    VERIFIER(ecrivain != INVALID_HANDLE_VALUE && retenter_tenues() == 1);
    CloseHandle(ecrivain);
    VERIFIER(retenter_tenues() == 0 && interdits() == (INTERDIT_ECRIRE | INTERDIT_EFFACER));
    VERIFIER(fini(p) && deviennent(0, 1500));

    printf("modifié par le programme qui le tient : l'original est remplacé quand même\n");
    p = lancer(FILE_SHARE_READ, 1500, L"ecrire");
    VERIFIER(deviennent(INTERDIT_ECRIRE | INTERDIT_EFFACER, 1200) && contient(original, "original"));
    VERIFIER(fini(p));
    for (int i = 0; i < 60 && !contient(original, "tenu et écrit"); i++)
        Sleep(50);
    VERIFIER(contient(original, "tenu et écrit") && renvois == 1);
    // Tenu de nouveau après le remplacement, si le programme l'a rouvert entre-temps
    TenueOriginal tenue = { NUMERO, 0, INTERDIT_EFFACER };
    tenir_original(&tenue, original);
    lacher_original(NUMERO, 0);
    VERIFIER(interdits() == 0 && retenter_tenues() == 1 && interdits() == 0);
    reprendre_original(NUMERO, 0);
    VERIFIER(interdits() == INTERDIT_EFFACER);
    rendre_originaux();
    VERIFIER(deviennent(0, 0));
    printf("%ld lecture(s) demandée(s)\n", lectures);

    arreter_fichiers_demande();
    VERIFIER(GetFileAttributesW(racine) == INVALID_FILE_ATTRIBUTES);
    printf("un programme de ce côté enregistre pendant le remplacement\n");
    VERIFIER(enregistrements_perdus(1500) == 0);
    fermer_source(&source);
    liberer_fichiers_source(&source);
    DeleteFileW(original);
    VERIFIER(RemoveDirectoryW(dossier));
    free(poses);
    printf("%s\n", echecs ? "DES ÉCHECS" : "Tout est bon");
    return echecs != 0;
}
