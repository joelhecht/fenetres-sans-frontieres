// Tests de la détection des logiciels de partage de souris et de clavier : noms reconnus, moment de l'avis, textes, et
// recherche parmi les vrais processus, avec une copie de ce programme nommée comme l'un d'eux.
#include "logiciels_semblables.h"
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

static void tester_noms(void)
{
    VERIFIER(reconnaitre_logiciel(L"PowerToys.MouseWithoutBorders.exe"));
    VERIFIER(reconnaitre_logiciel(L"powertoys.mousewithoutborders.EXE"));
    // Le même, installé seul : le conseil n'est pas le même
    VERIFIER(reconnaitre_logiciel(L"MouseWithoutBorders.exe"));
    VERIFIER(reconnaitre_logiciel(L"MouseWithoutBorders.exe") !=
             reconnaitre_logiciel(L"PowerToys.MouseWithoutBorders.exe"));
    VERIFIER(reconnaitre_logiciel(L"barrierc.exe") == reconnaitre_logiciel(L"barriers.exe"));
    VERIFIER(reconnaitre_logiciel(L"barrierc.exe") != reconnaitre_logiciel(L"synergyc.exe"));
    // En marche sans rien partager
    VERIFIER(!reconnaitre_logiciel(L"PowerToys.exe"));
    VERIFIER(!reconnaitre_logiciel(L"PowerToys.MouseWithoutBordersService.exe"));
    VERIFIER(!reconnaitre_logiciel(L"barrierd.exe"));
    VERIFIER(!reconnaitre_logiciel(L"barrier.exe"));
    VERIFIER(!reconnaitre_logiciel(L"synergy-service.exe"));
    VERIFIER(!reconnaitre_logiciel(L"partage.exe"));
    VERIFIER(!reconnaitre_logiciel(L""));
}

static void tester_moment(void)
{
    ULONGLONG vus[32] = { 0 };
    VERIFIER(logiciels_a_signaler(0, 1000, vus) == 0);
    VERIFIER(logiciels_a_signaler(1, 2000, vus) == 1);
    VERIFIER(logiciels_a_signaler(1, 7000, vus) == 0);
    VERIFIER(logiciels_a_signaler(1 | 16, 12000, vus) == 16);
    // Resté longtemps en marche, ou relancé aussitôt : pas de nouvel avis
    for (ULONGLONG t = 17000; t < 200000; t += 5000)
        VERIFIER(logiciels_a_signaler(1, t, vus) == 0);
    VERIFIER(logiciels_a_signaler(0, 205000, vus) == 0);
    VERIFIER(logiciels_a_signaler(1, 210000, vus) == 0);
    // Revenu après une vraie absence
    VERIFIER(logiciels_a_signaler(1, 210000 + ABSENCE_LOGICIEL_MS, vus) == 1);
}

static void tester_textes(void)
{
    WCHAR texte[TAILLE_CONSEIL_LOGICIELS];
    const LogicielsSemblables module = reconnaitre_logiciel(L"PowerToys.MouseWithoutBorders.exe");
    const LogicielsSemblables autonome = reconnaitre_logiciel(L"MouseWithoutBorders.exe");
    const LogicielsSemblables barrier = reconnaitre_logiciel(L"barrierc.exe");
    const LogicielsSemblables synergy = reconnaitre_logiciel(L"synergyc.exe");
    nommer_logiciels(module | barrier | synergy, texte, _countof(texte));
    VERIFIER(wcscmp(texte, L"Souris sans frontières, Synergy et Barrier") == 0);
    texte_avis_logiciels(barrier, texte, TAILLE_AVIS_LOGICIELS);
    VERIFIER(wcscmp(texte, L"Conflits possibles avec Barrier. Cliquez pour savoir quoi faire.") == 0);
    texte_conseil_logiciels(barrier, texte, _countof(texte));
    VERIFIER(!wcsstr(texte, L"PowerToys") && wcsstr(texte, L"• Barrier : quittez-le"));
    texte_conseil_logiciels(module, texte, _countof(texte));
    VERIFIER(wcsstr(texte, L"• Souris sans frontières : désactivez ce module dans PowerToys.") &&
             !wcsstr(texte, L"quittez"));
    texte_conseil_logiciels(autonome, texte, _countof(texte));
    VERIFIER(wcsstr(texte, L"• Mouse Without Borders : quittez-le") && !wcsstr(texte, L"PowerToys"));
    // Tous à la fois : rien n'est coupé
    texte_avis_logiciels(0x3FF, texte, TAILLE_AVIS_LOGICIELS);
    VERIFIER(wcsstr(texte, L"Mouse Without Borders. Cliquez") && wcsstr(texte, L"quoi faire."));
    texte_conseil_logiciels(0x3FF, texte, _countof(texte));
    VERIFIER(wcsstr(texte, L"• Mouse Without Borders : quittez-le, et retirez-le du démarrage de Windows."));
}

static void tester_processus(void)
{
    WCHAR ici[MAX_PATH], dossier[MAX_PATH], copie[MAX_PATH], commande[MAX_PATH + 32];
    const LogicielsSemblables leap = reconnaitre_logiciel(L"input-leapc.exe");
    LogicielsSemblables trouves = 0;
    VERIFIER(chercher_logiciels_semblables(&trouves));
    if (trouves & leap) {
        printf("Input Leap est déjà en marche : recherche parmi les processus non essayée\n");
        return;
    }
    GetModuleFileNameW(NULL, ici, MAX_PATH);
    GetTempPathW(MAX_PATH, dossier);
    swprintf(copie, MAX_PATH, L"%lsinput-leapc.exe", dossier);
    swprintf(commande, _countof(commande), L"\"%ls\" --attendre", copie);
    STARTUPINFOW demarrage = { .cb = sizeof demarrage };
    PROCESS_INFORMATION processus = { 0 };
    int lance = CopyFileW(ici, copie, FALSE) &&
                CreateProcessW(copie, commande, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &demarrage, &processus);
    VERIFIER(lance);
    if (lance) {
        VERIFIER(chercher_logiciels_semblables(&trouves) && (trouves & leap));
        TerminateProcess(processus.hProcess, 0);
        WaitForSingleObject(processus.hProcess, 5000);
        CloseHandle(processus.hThread);
        CloseHandle(processus.hProcess);
        VERIFIER(chercher_logiciels_semblables(&trouves) && !(trouves & leap));
    }
    DeleteFileW(copie);
}

int main(int argc, char **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    if (argc == 2 && strcmp(argv[1], "--attendre") == 0) {
        Sleep(30000);
        return 0;
    }
    tester_noms();
    tester_moment();
    tester_textes();
    tester_processus();
    printf("%d vérifications, %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
