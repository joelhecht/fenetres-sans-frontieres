// Test de l'état montré par l'icône quand la liaison est coupée pendant le démarrage du partage.
// Deux vrais postes (poste.c) sur cette machine, réduits à la liaison : aucun écran virtuel, partage en service intact.
// Le fil principal est retenu au moment de publier la fin du démarrage, l'autre poste est tué, et la publication ne se
// fait qu'une fois la coupure publiée par le fil de réception.
// Sans argument, le programme joue les deux cas (normal, coupure), chacun dans un processus neuf.
#include "poste.h"
#include "textes.h"
#include "reseau_windows.h"
#include "texte_liaison.h"

#include <windows.h>

static void prendre_verrou(PSRWLOCK v);

// L'état est lu à sa source : le tube de l'icône est celui du partage en service. Toute publication passe par
// prendre_verrou.
#define AcquireSRWLockExclusive prendre_verrou
#include "../source/windows/etat_liaison.c"
#undef AcquireSRWLockExclusive

#include <locale.h>

#define PORT_ESSAI 47931
#define DUREE_AUTRE_POSTE_MS 30000
#define DUREE_CAS_MS 60000
#define DELAI_COUPURE_MS 8000

static HANDLE autre_poste;
// Fil dont la prochaine publication attend la coupure ; 0 : aucun
static DWORD fil_retenu = 0;
static int coupure_vue = 0;

static EtatLiaison etat_publie(void)
{
    AcquireSRWLockShared(&verrou);
    EtatLiaison copie = etat_courant;
    ReleaseSRWLockShared(&verrou);
    return copie;
}

static void prendre_verrou(PSRWLOCK v)
{
    if (fil_retenu && fil_retenu == GetCurrentThreadId()) {
        fil_retenu = 0;
        TerminateProcess(autre_poste, 0);
        ULONGLONG limite = GetTickCount64() + DELAI_COUPURE_MS;
        while (!coupure_vue && GetTickCount64() < limite) {
            Sleep(5);
            coupure_vue = etat_publie().etat == LIAISON_COUPEE;
        }
    }
    AcquireSRWLockExclusive(v);
}

static void preparer_poste(int ecoute_seule)
{
    poste.port = PORT_ESSAI;
    poste.liaison_seule = 1;
    poste.appairer_sans_question = 1;
    poste.alterner = 1;
    poste.ecoute_seule = ecoute_seule;
    poste.adresse = ecoute_seule ? NULL : "127.0.0.1";
    ecouter_ce_poste_seulement();
}

static HANDLE lancer(const WCHAR *role, HANDLE travail)
{
    WCHAR programme[MAX_PATH], commande[MAX_PATH + 32];
    GetModuleFileNameW(NULL, programme, MAX_PATH);
    swprintf(commande, _countof(commande), L"\"%ls\" %ls", programme, role);
    STARTUPINFOW depart = { .cb = sizeof depart };
    PROCESS_INFORMATION lance;
    if (!CreateProcessW(programme, commande, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &depart, &lance))
        return NULL;
    AssignProcessToJobObject(travail, lance.hProcess);
    ResumeThread(lance.hThread);
    CloseHandle(lance.hThread);
    return lance.hProcess;
}

// Les processus lancés finissent avec celui qui les a lancés
static HANDLE creer_travail(void)
{
    HANDLE travail = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limites = {
        .BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE };
    SetInformationJobObject(travail, JobObjectExtendedLimitInformation, &limites, sizeof limites);
    return travail;
}

static int jouer(int couper)
{
    autre_poste = lancer(L"autre", creer_travail());
    if (!autre_poste)
        return 2;
    preparer_poste(0);
    if (!ouvrir_poste()) {
        printf("Essai : liaison impossible\n");
        return 2;
    }
    if (couper)
        fil_retenu = GetCurrentThreadId();
    int demarre = demarrer_poste(GetModuleHandleW(NULL));
    if (!demarre || coupure_vue != couper) {
        printf("Essai : mise en place manquée (démarré : %d, coupure publiée : %d)\n", demarre, coupure_vue);
        return 2;
    }
    EtatLiaison etat = etat_publie();
    WCHAR texte[128];
    decrire_liaison(&etat, texte, _countof(texte));
    int juste = etat.etat == (uint32_t)(couper ? LIAISON_COUPEE : LIAISON_CONNECTEE) && etat.autre[0];
    printf("%s : %s ; l'icône dirait « %ls »\n", juste ? "ok" : "ÉCHEC",
           couper ? "liaison coupée pendant le démarrage" : "démarrage sans coupure", texte);
    return juste ? 0 : 1;
}

int wmain(int argc, WCHAR **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    setlocale(LC_CTYPE, ".UTF8");
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 2 && wcscmp(argv[1], L"autre") == 0) {
        // Son journal se mêlerait à celui du poste essayé
        FILE *nul;
        freopen_s(&nul, "NUL", "w", stdout);
        preparer_poste(1);
        if (ouvrir_poste() && demarrer_poste(GetModuleHandleW(NULL)))
            patienter(DUREE_AUTRE_POSTE_MS);
        ExitProcess(0);
    }
    // Sans arrêt en règle : après la coupure, une reprise est en cours
    if (argc == 2)
        ExitProcess((UINT)jouer(wcscmp(argv[1], L"coupure") == 0));
    HANDLE travail = creer_travail();
    int echecs = 0;
    const WCHAR *cas[] = { L"normal", L"coupure" };
    for (int k = 0; k < 2; k++) {
        HANDLE processus = lancer(cas[k], travail);
        DWORD code = 3;
        if (processus && WaitForSingleObject(processus, DUREE_CAS_MS) == WAIT_OBJECT_0)
            GetExitCodeProcess(processus, &code);
        printf("Cas « %ls » : code %lu\n", cas[k], code);
        echecs += code != 0;
    }
    return echecs ? 1 : 0;
}
