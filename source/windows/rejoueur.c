#include "rejoueur.h"

#include "nom_produit.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include <sddl.h>

// Réservé à SYSTEM et aux administrateurs (jeton élevé) ; les clients d'un autre poste sont refusés
#define DROITS_TUBE L"D:P(A;;GA;;;SY)(A;;GA;;;BA)"
#define INSTANCES_TUBE 4
// Le bureau des entrées est relu au plus tous les VERIFICATION_BUREAU_MS : une bascule y passe un instant, et le
// rejoueur suit lui-même le bureau, il ne se trompe donc pas s'il reçoit des entrées pour le bureau ordinaire
#define VERIFICATION_BUREAU_MS 100
// Rejoueur injoignable : nouvelle tentative au plus tard après ce délai
#define RECONNEXION_MS 1000
// Un SendInput du rejoueur attend les crochets de souris et de clavier, une seconde au plus chacun
#define DELAI_REPONSE_MS 2000
// Rejoueur figé : le temps que le service le remplace. Un nouvel essai trop tôt bloquerait encore les gestes.
#define RECONNEXION_FIGE_MS 5000

typedef struct {
    uint32_t nombre;
    INPUT entrees[MAX_ENTREES_REJOUEUR];
} LotEntrees;

void nommer_tube_rejoueur(DWORD session, WCHAR nom[64])
{
    swprintf(nom, 64, L"\\\\.\\pipe\\" NOM_PRODUIT L"Rejeu_%lu", session);
}

static int processus_systeme(HANDLE processus)
{
    HANDLE jeton = NULL;
    BYTE tampon[128];
    DWORD taille = 0;
    int systeme = OpenProcessToken(processus, TOKEN_QUERY, &jeton) &&
                  GetTokenInformation(jeton, TokenUser, tampon, sizeof tampon, &taille) &&
                  IsWellKnownSid(((TOKEN_USER *)tampon)->User.Sid, WinLocalSystemSid);
    if (jeton)
        CloseHandle(jeton);
    return systeme;
}

// --- Côté partage

static SRWLOCK verrou = SRWLOCK_INIT;
static HANDLE tube = INVALID_HANDLE_VALUE, reponse_prete = NULL;
static int toujours = 0;
static int par_le_rejoueur = 0;
static ULONGLONG prochaine_verification = 0, prochaine_connexion = 0;
static DWORD derniere_erreur_signalee = 0;

void toujours_par_le_rejoueur(void)
{
    AcquireSRWLockExclusive(&verrou);
    toujours = 1;
    ReleaseSRWLockExclusive(&verrou);
    printf("Essai : toutes les entrées passent par le rejoueur\n");
}

// Renvoie 1 si le bureau qui reçoit les entrées n'est pas celui de ce fil, ou s'il est illisible (bureau sécurisé)
static int bureau_des_entrees_etranger(void)
{
    HDESK entrees = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!entrees)
        return 1;
    WCHAR nom_entrees[64] = L"", nom_ici[64] = L"";
    GetUserObjectInformationW(entrees, UOI_NAME, nom_entrees, sizeof nom_entrees, NULL);
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, nom_ici, sizeof nom_ici, NULL);
    CloseDesktop(entrees);
    return _wcsicmp(nom_entrees, nom_ici) != 0;
}

static void signaler_erreur(const char *quoi, DWORD erreur)
{
    if (erreur == derniere_erreur_signalee)
        return;
    derniere_erreur_signalee = erreur;
    printf("Rejoueur : %s (erreur %lu) ; entrées rejouées sur ce bureau\n", quoi, erreur);
}

// Le tube doit être tenu par un processus SYSTEM de cette session : un autre compte aurait pu le créer avant le
// rejoueur, pour lire les frappes
static int ouvrir_tube(void)
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    WCHAR nom[64];
    nommer_tube_rejoueur(session, nom);
    if (!reponse_prete && !(reponse_prete = CreateEventW(NULL, TRUE, FALSE, NULL)))
        return 0;
    HANDLE ouvert = CreateFileW(nom, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
    if (ouvert == INVALID_HANDLE_VALUE) {
        signaler_erreur("injoignable", GetLastError());
        return 0;
    }
    ULONG serveur = 0;
    DWORD session_serveur = 0xFFFFFFFF;
    HANDLE processus = NULL;
    int sur = GetNamedPipeServerProcessId(ouvert, &serveur) &&
              ProcessIdToSessionId(serveur, &session_serveur) && session_serveur == session &&
              (processus = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, serveur)) != NULL &&
              processus_systeme(processus);
    if (processus)
        CloseHandle(processus);
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!sur || !SetNamedPipeHandleState(ouvert, &mode, NULL, NULL)) {
        signaler_erreur(sur ? "tube inutilisable" : "tube tenu par un autre compte que SYSTEM, ignoré",
                        sur ? GetLastError() : ERROR_ACCESS_DENIED);
        CloseHandle(ouvert);
        return 0;
    }
    tube = ouvert;
    derniere_erreur_signalee = 0;
    printf("Rejoueur joint (processus %lu)\n", serveur);
    return 1;
}

// Écrit le lot et attend la réponse, DELAI_REPONSE_MS au plus. Renvoie ERROR_SUCCESS, WAIT_TIMEOUT ou l'erreur.
static DWORD echanger(const LotEntrees *lot, DWORD taille, uint32_t *acceptees)
{
    OVERLAPPED suivi = { .hEvent = reponse_prete };
    DWORD lu = 0, erreur = ERROR_SUCCESS;
    if (!TransactNamedPipe(tube, (void *)lot, taille, acceptees, sizeof *acceptees, NULL, &suivi) &&
        (erreur = GetLastError()) != ERROR_IO_PENDING)
        return erreur;
    int en_retard = WaitForSingleObject(reponse_prete, DELAI_REPONSE_MS) != WAIT_OBJECT_0;
    // L'échange se sert de variables d'ici : il doit être fini, ou annulé, avant de revenir
    if (en_retard)
        CancelIoEx(tube, &suivi);
    if (GetOverlappedResult(tube, &suivi, &lu, TRUE))
        return lu == sizeof *acceptees ? ERROR_SUCCESS : ERROR_INVALID_DATA;
    return en_retard ? WAIT_TIMEOUT : GetLastError();
}

static void signaler_rejoueur_fige(void)
{
    HANDLE fige = OpenEventW(EVENT_MODIFY_STATE, FALSE, NOM_EVENEMENT_REJOUEUR_FIGE);
    printf("Rejoueur figé : pas de réponse en %d ms%s\n", DELAI_REPONSE_MS,
           fige ? ", signalé au service" : ", service pas prévenu");
    if (fige) {
        SetEvent(fige);
        CloseHandle(fige);
    }
}

static int joindre_rejoueur(void)
{
    if (tube != INVALID_HANDLE_VALUE)
        return 1;
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant < prochaine_connexion)
        return 0;
    if (ouvrir_tube())
        return 1;
    prochaine_connexion = maintenant + RECONNEXION_MS;
    return 0;
}

static void quitter_rejoueur(DWORD erreur)
{
    if (erreur == WAIT_TIMEOUT)
        signaler_rejoueur_fige();
    else
        signaler_erreur("liaison rompue", erreur);
    CloseHandle(tube);
    tube = INVALID_HANDLE_VALUE;
    prochaine_connexion = GetTickCount64() + (erreur == WAIT_TIMEOUT ? RECONNEXION_FIGE_MS : RECONNEXION_MS);
}

EtatRejoueur sonder_rejoueur(uint32_t *duree_ms)
{
    // Un lot vide : le rejoueur répond sans rien injecter
    const LotEntrees vide = { .nombre = 0 };
    EtatRejoueur etat = REJOUEUR_INJOIGNABLE;
    *duree_ms = 0;
    AcquireSRWLockExclusive(&verrou);
    // Le tube peut être celui d'un rejoueur remplacé depuis : un second essai joint le nouveau
    for (int essai = 0; essai < 2 && etat == REJOUEUR_INJOIGNABLE && joindre_rejoueur(); essai++) {
        uint32_t acceptees = 0;
        ULONGLONG debut = GetTickCount64();
        DWORD erreur = echanger(&vide, sizeof vide.nombre, &acceptees);
        *duree_ms = (uint32_t)(GetTickCount64() - debut);
        if (erreur == ERROR_SUCCESS) {
            etat = REJOUEUR_REPOND;
            break;
        }
        quitter_rejoueur(erreur);
        if (erreur == WAIT_TIMEOUT)
            etat = REJOUEUR_FIGE;
        else
            prochaine_connexion = 0;
    }
    ReleaseSRWLockExclusive(&verrou);
    return etat;
}

// Renvoie le nombre d'entrées acceptées par le rejoueur, ou -1 s'il est injoignable
static int passer_au_rejoueur(const INPUT *entrees, UINT nombre)
{
    if (!joindre_rejoueur())
        return -1;
    LotEntrees lot;
    lot.nombre = nombre;
    memcpy(lot.entrees, entrees, nombre * sizeof(INPUT));
    DWORD taille = (DWORD)(sizeof lot.nombre + nombre * sizeof(INPUT));
    uint32_t acceptees = 0;
    // La réponse attendue garde l'ordre d'un SendInput : le curseur a bougé quand l'appel revient
    DWORD erreur = echanger(&lot, taille, &acceptees);
    if (erreur != ERROR_SUCCESS) {
        quitter_rejoueur(erreur);
        return -1;
    }
    return (int)acceptees;
}

UINT injecter_entrees(const INPUT *entrees, UINT nombre)
{
    if (nombre == 0 || nombre > MAX_ENTREES_REJOUEUR)
        return 0;
    AcquireSRWLockExclusive(&verrou);
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant >= prochaine_verification) {
        prochaine_verification = maintenant + VERIFICATION_BUREAU_MS;
        int etranger = toujours || bureau_des_entrees_etranger();
        if (etranger != par_le_rejoueur)
            printf("Bureau des entrées %s : entrées %s\n", etranger ? "hors de portée" : "de retour",
                   etranger ? "passées au rejoueur" : "rejouées directement");
        par_le_rejoueur = etranger;
    }
    int acceptees = par_le_rejoueur ? passer_au_rejoueur(entrees, nombre) : -1;
    ReleaseSRWLockExclusive(&verrou);
    if (acceptees < 0)
        acceptees = (int)SendInput(nombre, (INPUT *)entrees, sizeof(INPUT));
    return (UINT)acceptees;
}

// --- Côté rejoueur

// Le fil se rattache au bureau qui reçoit les entrées s'il a changé. Ce fil n'a ni fenêtre ni crochet : sinon
// SetThreadDesktop échouerait.
static void suivre_bureau(HDESK *ouvert, WCHAR courant[64])
{
    HDESK entrees = OpenInputDesktop(0, FALSE, GENERIC_ALL);
    if (!entrees)
        return;
    WCHAR nom[64] = L"";
    GetUserObjectInformationW(entrees, UOI_NAME, nom, sizeof nom, NULL);
    if (!_wcsicmp(nom, courant)) {
        CloseDesktop(entrees);
        return;
    }
    if (!SetThreadDesktop(entrees)) {
        printf("Rattachement au bureau %ls impossible (erreur %lu)\n", nom, GetLastError());
        CloseDesktop(entrees);
        return;
    }
    if (*ouvert)
        CloseDesktop(*ouvert);
    *ouvert = entrees;
    wcscpy_s(courant, 64, nom);
    printf("Entrées rejouées sur le bureau %ls\n", nom);
}

static int lot_valide(const LotEntrees *lot, DWORD lu)
{
    if (lu < sizeof lot->nombre || lot->nombre == 0 || lot->nombre > MAX_ENTREES_REJOUEUR ||
        lu != sizeof lot->nombre + lot->nombre * sizeof(INPUT))
        return 0;
    for (uint32_t i = 0; i < lot->nombre; i++)
        if (lot->entrees[i].type != INPUT_MOUSE && lot->entrees[i].type != INPUT_KEYBOARD)
            return 0;
    return 1;
}

static DWORD WINAPI servir_client(LPVOID parametre)
{
    HANDLE client = parametre;
    HDESK depart = GetThreadDesktop(GetCurrentThreadId()), ouvert = NULL;
    WCHAR courant[64] = L"";
    GetUserObjectInformationW(depart, UOI_NAME, courant, sizeof courant, NULL);
    ULONG processus = 0;
    GetNamedPipeClientProcessId(client, &processus);
    printf("Partage joint (processus %lu)\n", processus);
    LotEntrees *recu = HeapAlloc(GetProcessHeap(), 0, sizeof *recu);
    long refuses = 0;
    for (DWORD lu = 0; recu && ReadFile(client, recu, sizeof *recu, &lu, NULL);) {
        uint32_t acceptees = 0;
        if (lu == sizeof recu->nombre && recu->nombre == 0) {
            // sonder_rejoueur : la réponse suffit
        } else if (lot_valide(recu, lu)) {
            suivre_bureau(&ouvert, courant);
            acceptees = SendInput(recu->nombre, recu->entrees, sizeof(INPUT));
        } else if (refuses++ == 0) {
            printf("Lot d'entrées mal formé refusé (%lu octets)\n", lu);
        }
        DWORD ecrit = 0;
        if (!WriteFile(client, &acceptees, sizeof acceptees, &ecrit, NULL))
            break;
    }
    printf("Partage parti (processus %lu, %ld lot(s) refusé(s))\n", processus, refuses);
    if (recu)
        HeapFree(GetProcessHeap(), 0, recu);
    DisconnectNamedPipe(client);
    CloseHandle(client);
    if (ouvert && SetThreadDesktop(depart))
        CloseDesktop(ouvert);
    return 0;
}

int executer_rejoueur(void)
{
    if (!processus_systeme(GetCurrentProcess())) {
        printf("--rejoueur est réservé au compte SYSTEM, lancé par le service\n");
        return 1;
    }
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    WCHAR nom[64];
    nommer_tube_rejoueur(session, nom);
    SECURITY_ATTRIBUTES attributs = {sizeof attributs, NULL, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(DROITS_TUBE, SDDL_REVISION_1,
                                                              &attributs.lpSecurityDescriptor, NULL))
        return 1;
    printf("Rejoueur démarré (processus %lu, session %lu)\n", GetCurrentProcessId(), session);
    DWORD premiere = FILE_FLAG_FIRST_PIPE_INSTANCE;
    for (;;) {
        HANDLE instance = CreateNamedPipeW(nom, PIPE_ACCESS_DUPLEX | premiere,
                                           PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT |
                                               PIPE_REJECT_REMOTE_CLIENTS,
                                           INSTANCES_TUBE, sizeof(uint32_t), sizeof(LotEntrees), 0, &attributs);
        if (instance == INVALID_HANDLE_VALUE) {
            DWORD erreur = GetLastError();
            // Le nom déjà pris à la première instance : un autre rejoueur, ou un processus qui l'usurpe
            if (premiere) {
                printf("Tube du rejoueur déjà pris (erreur %lu) : arrêt\n", erreur);
                LocalFree(attributs.lpSecurityDescriptor);
                return 1;
            }
            // Toutes les instances servent : on attend qu'un client parte
            Sleep(RECONNEXION_MS);
            continue;
        }
        premiere = 0;
        if (!ConnectNamedPipe(instance, NULL) && GetLastError() != ERROR_PIPE_CONNECTED) {
            CloseHandle(instance);
            continue;
        }
        HANDLE fil = CreateThread(NULL, 0, servir_client, instance, 0, NULL);
        if (fil)
            CloseHandle(fil);
        else
            CloseHandle(instance);
    }
}
