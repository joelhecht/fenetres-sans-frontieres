// Paquet de mise à jour : un seul fichier, qui porte les programmes de sa version,
// et les met à la place de ceux d'une version plus ancienne.
// Le service de l'ancienne version l'a vérifié, puis lancé sous le compte SYSTEM (service.c),
// avec les arguments inscrits dans le descriptif signé.
//
// Utilisation : paquet_echange --installer            remplace les programmes en place, sans rien demander
//               paquet_echange --extraire <dossier>   écrit les programmes dans ce dossier, et rien d'autre
//
// Déroulement (mise_en_place.h) : service arrêté, programmes remplacés, service redémarré.
// Si le partage ne reste pas en vie, l'ancienne version et ses réglages reviennent.
// Le résultat est laissé dans le dossier de la machine (resultat_mise_a_jour.h),
// et le détail dans journaux\mise_a_jour_AAAA-MM-JJ.log.
// Le pilote d'écran virtuel n'est pas touché : un poste à mettre à jour a déjà le sien.
// Code de retour : 0 si la nouvelle version est en place, 1 sinon, 2 en cas d'erreur d'utilisation.
#include "icone_partage.h"
#include "journal.h"
#include "mise_a_jour.h"
#include "mise_en_place.h"
#include "nom_produit.h"
#include "programmes_installes.h"

#include <tlhelp32.h>
#include <userenv.h>
#include <wtsapi32.h>

#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define DUREE_TENUE_MS 20000  // sans changement pendant ce temps, la version démarrée tient
#define DELAI_TENUE_MS 60000
#define DELAI_FERMETURE_ICONE_MS 15000

static int charger_programme(const WCHAR *ressource, ProgrammeNouveau *p)
{
    HRSRC trouvee = FindResourceW(NULL, ressource, RT_RCDATA);
    HGLOBAL chargee = trouvee ? LoadResource(NULL, trouvee) : NULL;
    p->octets = chargee ? LockResource(chargee) : NULL;
    p->taille = trouvee ? SizeofResource(NULL, trouvee) : 0;
    return p->octets && p->taille;
}

static int charger_programmes(ProgrammeNouveau programmes[2])
{
    programmes[0] = (ProgrammeNouveau){ .nom = NOM_PROGRAMME_PARTAGE };
    programmes[1] = (ProgrammeNouveau){ .nom = NOM_PROGRAMME_ICONE, .reste_ouvert = 1 };
    return charger_programme(L"PARTAGE", &programmes[0]) && charger_programme(L"ICONE", &programmes[1]);
}

static int extraire(const WCHAR *dossier)
{
    ProgrammeNouveau programmes[2];
    if (!charger_programmes(programmes)) {
        printf("Programmes absents de ce paquet\n");
        return 1;
    }
    for (int k = 0; k < 2; k++) {
        WCHAR chemin[MAX_PATH];
        DWORD ecrits = 0;
        HANDLE f = swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, programmes[k].nom) > 0
                       ? CreateFileW(chemin, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL)
                       : INVALID_HANDLE_VALUE;
        int ecrit = f != INVALID_HANDLE_VALUE &&
                    WriteFile(f, programmes[k].octets, programmes[k].taille, &ecrits, NULL) &&
                    ecrits == programmes[k].taille;
        DWORD erreur = GetLastError();
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
        if (!ecrit) {
            printf("Écriture de %ls impossible (erreur %lu)\n", programmes[k].nom, erreur);
            return 1;
        }
        printf("%ls : %lu octets\n", chemin, programmes[k].taille);
    }
    return 0;
}

// --- Le service, pour mettre_en_place

typedef struct {
    SC_HANDLE service;
    const WCHAR *programme;
} ServiceEnPlace;

static int arreter(void *contexte)
{
    int arrete = arreter_service_installe(((ServiceEnPlace *)contexte)->service);
    printf("Service %s\n", arrete ? "arrêté" : "impossible à arrêter");
    return arrete;
}

static int demarrer(void *contexte)
{
    SC_HANDLE service = ((ServiceEnPlace *)contexte)->service;
    int demarre = (StartServiceW(service, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING) &&
                  attendre_service_demarre(service);
    printf("Service %s\n", demarre ? "démarré" : "impossible à démarrer");
    return demarre;
}

#define MAX_LANCES 8

// Numéros des processus que le service a lancés : le partage et son rejoueur
static int relever_lances(DWORD service, const WCHAR *programme, DWORD numeros[MAX_LANCES])
{
    int nombre = 0;
    HANDLE liste = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W p = { .dwSize = sizeof p };
    for (BOOL suite = liste != INVALID_HANDLE_VALUE && Process32FirstW(liste, &p); suite && nombre < MAX_LANCES;
         suite = Process32NextW(liste, &p)) {
        if (p.th32ParentProcessID != service)
            continue;
        WCHAR chemin[MAX_PATH];
        DWORD taille = MAX_PATH;
        HANDLE processus = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID);
        if (processus && QueryFullProcessImageNameW(processus, 0, chemin, &taille) && !_wcsicmp(chemin, programme))
            numeros[nombre++] = p.th32ProcessID;
        if (processus)
            CloseHandle(processus);
    }
    if (liste != INVALID_HANDLE_VALUE)
        CloseHandle(liste);
    return nombre;
}

// Le service peut tourner sans que le partage tienne : il le relance sans fin.
// Ce sont donc les mêmes processus qui doivent rester en vie, service compris.
// Sans session ouverte sur la console, le service ne lance rien : il suffit alors qu'il tienne.
static int tient(void *contexte)
{
    const ServiceEnPlace *s = contexte;
    DWORD avant[1 + MAX_LANCES] = { 0 };
    const ULONGLONG debut = GetTickCount64();
    ULONGLONG inchange_depuis = debut;
    for (;;) {
        SERVICE_STATUS_PROCESS etat;
        DWORD taille, lus[1 + MAX_LANCES] = { 0 };
        int nombre = 0;
        if (QueryServiceStatusEx(s->service, SC_STATUS_PROCESS_INFO, (BYTE *)&etat, sizeof etat, &taille) &&
            etat.dwCurrentState == SERVICE_RUNNING) {
            lus[0] = etat.dwProcessId;
            nombre = relever_lances(lus[0], s->programme, lus + 1);
        }
        int en_vie = lus[0] && (nombre || WTSGetActiveConsoleSessionId() == 0xFFFFFFFF);
        ULONGLONG maintenant = GetTickCount64();
        if (!en_vie || memcmp(lus, avant, sizeof lus) != 0)
            inchange_depuis = maintenant;
        memcpy(avant, lus, sizeof avant);
        int tenu = en_vie && maintenant - inchange_depuis >= DUREE_TENUE_MS;
        // Même stable à partir de maintenant, il ne le serait pas assez longtemps avant la fin du délai
        if (tenu || inchange_depuis + DUREE_TENUE_MS > debut + DELAI_TENUE_MS) {
            printf("Partage %s au bout de %llu s\n", tenu ? "toujours en vie" : "toujours pas stable",
                   (maintenant - debut) / 1000);
            return tenu;
        }
        Sleep(250);
    }
}

// --- L'icône de chaque session

// Renvoie le code de retour du programme, ou MAXDWORD s'il n'a pas été lancé ou ne finit pas.
// attente_ms nulle : renvoie 0 dès qu'il est lancé.
static DWORD lancer_dans_la_session(HANDLE jeton, const WCHAR *programme, const WCHAR *arguments, DWORD attente_ms)
{
    static WCHAR bureau[] = L"winsta0\\default";
    WCHAR ligne[MAX_PATH + 32];
    swprintf(ligne, _countof(ligne), L"\"%ls\"%ls", programme, arguments);
    STARTUPINFOW demarrage = { .cb = sizeof demarrage, .lpDesktop = bureau };
    PROCESS_INFORMATION p;
    void *environnement = NULL;
    if (!CreateEnvironmentBlock(&environnement, jeton, FALSE))
        environnement = NULL;
    BOOL lance = CreateProcessAsUserW(jeton, programme, ligne, NULL, NULL, FALSE, CREATE_UNICODE_ENVIRONMENT,
                                      environnement, NULL, &demarrage, &p);
    if (environnement)
        DestroyEnvironmentBlock(environnement);
    if (!lance)
        return MAXDWORD;
    DWORD code = MAXDWORD;
    if (attente_ms && WaitForSingleObject(p.hProcess, attente_ms) == WAIT_OBJECT_0)
        GetExitCodeProcess(p.hProcess, &code);
    CloseHandle(p.hThread);
    CloseHandle(p.hProcess);
    return attente_ms ? code : 0;
}

// L'icône en cours est encore celle de l'ancienne version.
// Celui qui avait quitté la sienne n'en retrouve pas une nouvelle.
static void relancer_icones(const WCHAR *icone)
{
    WTS_SESSION_INFOW *sessions = NULL;
    DWORD nombre = 0;
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &nombre))
        return;
    for (DWORD k = 0; k < nombre; k++) {
        DWORD session = sessions[k].SessionId;
        HANDLE utilisateur = NULL;
        // Personne dans cette session, ou programme lancé sans le compte SYSTEM
        if (!WTSQueryUserToken(session, &utilisateur))
            continue;
        // Un panneau ouvert par un programme élevé l'est aussi : seul un programme qui l'est peut le fermer
        HANDLE systeme = jeton_systeme(session);
        if (systeme && lancer_dans_la_session(systeme, icone, L" --fermer", DELAI_FERMETURE_ICONE_MS) == 0) {
            int relancee = lancer_dans_la_session(utilisateur, icone, L"", 0) == 0;
            printf("Icône de la session %lu %s\n", session, relancee ? "relancée" : "fermée, impossible à relancer");
        }
        if (systeme)
            CloseHandle(systeme);
        CloseHandle(utilisateur);
    }
    WTSFreeMemory(sessions);
}

// --- Installation

static FichePoste version_du_programme(const WCHAR *programme)
{
    FichePoste version = { 0 };
    BYTE bloc[8192];
    VS_FIXEDFILEINFO *info;
    UINT taille;
    if (GetFileVersionInfoW(programme, 0, sizeof bloc, bloc) && VerQueryValueW(bloc, L"\\", (void **)&info, &taille)) {
        version.majeure = HIWORD(info->dwFileVersionMS);
        version.mineure = LOWORD(info->dwFileVersionMS);
        version.correctif = HIWORD(info->dwFileVersionLS);
    }
    return version;
}

static IssueInstallation remplacer_les_programmes(const Rangement *rangement, const WCHAR *dossier,
                                                  const WCHAR *programme, const char **raison)
{
    ProgrammeNouveau programmes[2];
    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    ServiceEnPlace en_place = { .programme = programme };
    if (gestionnaire)
        en_place.service = OpenServiceW(gestionnaire, NOM_PRODUIT, SERVICE_QUERY_STATUS | SERVICE_START | SERVICE_STOP);
    IssueMiseEnPlace issue = MISE_EN_PLACE_ANNULEE;
    if (!en_place.service) {
        *raison = "service absent ou inaccessible";
    } else if (!charger_programmes(programmes)) {
        *raison = "programmes absents du paquet";
    } else {
        MiseEnPlace m = { dossier, programmes, 2, rangement->dossier, FICHIERS_DU_RANGEMENT, NB_FICHIERS_DU_RANGEMENT,
                          arreter, demarrer, tient, &en_place };
        issue = mettre_en_place(&m, raison);
    }
    if (en_place.service)
        CloseServiceHandle(en_place.service);
    if (gestionnaire)
        CloseServiceHandle(gestionnaire);
    return issue == MISE_EN_PLACE_REUSSIE   ? INSTALLATION_REUSSIE
           : issue == MISE_EN_PLACE_ANNULEE ? INSTALLATION_ANNULEE
                                            : INSTALLATION_PERDUE;
}

static int installer(void)
{
    Rangement rangement;
    WCHAR dossier[MAX_PATH], programme[MAX_PATH], icone[MAX_PATH];
    if (!programme_installe(dossier, programme) || !chemin_icone(dossier, icone) ||
        GetFileAttributesW(programme) == INVALID_FILE_ATTRIBUTES) {
        printf("Le partage n'est pas installé sur ce poste : rien à mettre à jour\n");
        return 1;
    }
    if (!rangement_machine(&rangement) || preparer_rangement(&rangement) != RANGEMENT_PRET) {
        printf("Dossier %ls inaccessible, ou modifiable par d'autres que les administrateurs\n", rangement.dossier);
        return 1;
    }
    ecrire_dans_journal(&rangement, L"mise_a_jour");

    ResultatMiseAJour resultat = { .version = fiche_de_ce_programme(), .depuis = version_du_programme(programme) };
    char depuis[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&resultat.depuis, depuis);
    printf("Version en place : %s\n", depuis);
    const char *raison = "";
    resultat.issue = remplacer_les_programmes(&rangement, dossier, programme, &raison);
    strcpy_s(resultat.raison, sizeof resultat.raison, raison);
    if (resultat.issue == INSTALLATION_REUSSIE) {
        printf("Nouvelle version en place\n");
        // Ce poste pourra fournir à son tour cette version
        if (!ranger_paquet_recu(rangement.dossier))
            printf("Paquet impossible à garder (erreur %lu) : ce poste ne pourra pas fournir cette version\n",
                   GetLastError());
    } else {
        printf("Nouvelle version refusée : %s\n", raison);
        effacer_paquet_recu(rangement.dossier);
    }
    // Le résultat est montré par la première icône qui le lit : inscrit plus tôt, ce serait celle qui va être fermée
    if (resultat.issue == INSTALLATION_REUSSIE)
        relancer_icones(icone);
    if (!enregistrer_resultat(rangement.dossier, &resultat))
        printf("Résultat impossible à écrire (erreur %lu)\n", GetLastError());
    retirer_programmes_ecartes(dossier, 0);
    return resultat.issue == INSTALLATION_REUSSIE ? 0 : 1;
}

int wmain(int argc, WCHAR **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    setlocale(LC_CTYPE, ".UTF8");
    if (argc == 2 && wcscmp(argv[1], L"--installer") == 0)
        return installer();
    if (argc == 3 && wcscmp(argv[1], L"--extraire") == 0)
        return extraire(argv[2]);
    printf("Utilisation : paquet_echange --installer | --extraire <dossier>\n");
    return 2;
}
