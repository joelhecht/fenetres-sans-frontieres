// Remplacement des programmes par ceux d'une nouvelle version, et retour à l'ancienne à chaque panne possible.
// Le service est faux ; l'icône est ce programme, relancé (test_mise_en_place dormir). Tout se passe dans %TEMP%.
#define _CRT_SECURE_NO_WARNINGS
#include "mise_en_place.h"
#include "programmes_installes.h"

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int nb_verifications, nb_echecs;
#define VERIFIER(condition)                                                              \
    do {                                                                                 \
        nb_verifications++;                                                              \
        if (!(condition)) {                                                              \
            printf("Échec ligne %d (%s) : %s\n", __LINE__, cas_en_cours, #condition);    \
            nb_echecs++;                                                                 \
        }                                                                                \
    } while (0)

static const char *cas_en_cours = "";
static WCHAR racine[MAX_PATH], programmes[MAX_PATH], donnees[MAX_PATH];

static const WCHAR *dans(const WCHAR *dossier, const WCHAR *nom)
{
    static WCHAR chemins[4][MAX_PATH];
    static int rang;
    WCHAR *c = chemins[rang++ % 4];
    swprintf(c, MAX_PATH, L"%ls\\%ls", dossier, nom);
    return c;
}

static void ecrire(const WCHAR *fichier, const char *texte)
{
    FILE *f = _wfopen(fichier, L"wb");
    if (f) {
        fwrite(texte, 1, strlen(texte), f);
        fclose(f);
    }
}

static int contient(const WCHAR *fichier, const char *texte)
{
    char lu[64] = "";
    FILE *f = _wfopen(fichier, L"rb");
    if (!f)
        return 0;
    size_t n = fread(lu, 1, sizeof lu - 1, f);
    fclose(f);
    return n == strlen(texte) && memcmp(lu, texte, n) == 0;
}

static int absent(const WCHAR *fichier)
{
    return GetFileAttributesW(fichier) == INVALID_FILE_ATTRIBUTES;
}

static int nombre_de_fichiers(const WCHAR *dossier)
{
    WIN32_FIND_DATAW trouve;
    int nombre = 0;
    HANDLE recherche = FindFirstFileW(dans(dossier, L"*"), &trouve);
    if (recherche == INVALID_HANDLE_VALUE)
        return -1;
    do
        nombre += !(trouve.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    while (FindNextFileW(recherche, &trouve));
    FindClose(recherche);
    return nombre;
}

static void vider(const WCHAR *dossier)
{
    WIN32_FIND_DATAW trouve;
    HANDLE recherche = FindFirstFileW(dans(dossier, L"*"), &trouve);
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    do
        if (!(trouve.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            DeleteFileW(dans(dossier, trouve.cFileName));
    while (FindNextFileW(recherche, &trouve));
    FindClose(recherche);
}

// --- Le faux service : il note l'ordre des appels, et tombe en panne à la demande

static char appels[32];
static int refuse_l_arret, nouvelle_ne_demarre_pas, nouvelle_ne_tient_pas, ancienne_ne_demarre_pas;
static HANDLE prise;  // fichier que quelqu'un prend pendant l'arrêt, sans permettre de le remplacer
static const WCHAR *a_prendre;

static int nouvelle_en_place(void)
{
    return contient(dans(programmes, L"partage.exe"), "partage 2");
}

static int arreter(void *contexte)
{
    (void)contexte;
    strcat(appels, "A");
    if (a_prendre && !prise)
        prise = CreateFileW(a_prendre, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    return !refuse_l_arret;
}

static int demarrer(void *contexte)
{
    (void)contexte;
    int nouvelle = nouvelle_en_place();
    strcat(appels, nouvelle ? "N" : "V");
    // La nouvelle version réécrit les réglages à sa façon, et en ajoute
    if (nouvelle) {
        ecrire(dans(donnees, L"reglages.txt"), "forme 2");
        ecrire(dans(donnees, L"postes_refuses.txt"), "forme 2");
    }
    return !(nouvelle ? nouvelle_ne_demarre_pas : ancienne_ne_demarre_pas);
}

static int tient(void *contexte)
{
    (void)contexte;
    strcat(appels, "t");
    return !nouvelle_ne_tient_pas;
}

static const WCHAR *const REGLAGES[] = { L"reglages.txt", L"postes_refuses.txt" };

static IssueMiseEnPlace jouer(const char *nom, const char **raison)
{
    static const ProgrammeNouveau NOUVEAUX[] = { { L"partage.exe", "partage 2", 9, 0 },
                                                 { L"icone_partage.exe", "icone 2", 7, 1 } };
    MiseEnPlace m = { programmes, NOUVEAUX, 2, donnees, REGLAGES, 2, arreter, demarrer, tient, NULL };
    cas_en_cours = nom;
    appels[0] = 0;
    IssueMiseEnPlace issue = mettre_en_place(&m, raison);
    if (prise)
        CloseHandle(prise);
    prise = NULL;
    return issue;
}

static void preparer_l_ancienne(void)
{
    refuse_l_arret = nouvelle_ne_demarre_pas = nouvelle_ne_tient_pas = ancienne_ne_demarre_pas = 0;
    a_prendre = NULL;
    vider(programmes);
    vider(donnees);
    ecrire(dans(programmes, L"partage.exe"), "partage 1");
    ecrire(dans(programmes, L"icone_partage.exe"), "icone 1");
    ecrire(dans(donnees, L"reglages.txt"), "forme 1");
}

// Rien ne doit rester de l'opération
static int ancienne_intacte(void)
{
    return contient(dans(programmes, L"partage.exe"), "partage 1") &&
           contient(dans(programmes, L"icone_partage.exe"), "icone 1") && nombre_de_fichiers(programmes) == 2 &&
           contient(dans(donnees, L"reglages.txt"), "forme 1") && nombre_de_fichiers(donnees) == 1;
}

static int nouvelle_seule(void)
{
    return nouvelle_en_place() && contient(dans(programmes, L"icone_partage.exe"), "icone 2") &&
           nombre_de_fichiers(programmes) == 2 && contient(dans(donnees, L"reglages.txt"), "forme 2") &&
           nombre_de_fichiers(donnees) == 2;
}

static HANDLE lancer_l_icone(void)
{
    WCHAR moi[MAX_PATH], commande[MAX_PATH + 16];
    STARTUPINFOW demarrage = { .cb = sizeof demarrage };
    PROCESS_INFORMATION p;
    GetModuleFileNameW(NULL, moi, MAX_PATH);
    const WCHAR *icone = dans(programmes, L"icone_partage.exe");
    swprintf(commande, _countof(commande), L"\"%ls\" dormir", icone);
    if (!CopyFileW(moi, icone, FALSE) ||
        !CreateProcessW(icone, commande, NULL, NULL, FALSE, 0, NULL, NULL, &demarrage, &p))
        return NULL;
    CloseHandle(p.hThread);
    return p.hProcess;
}

// partage.exe ne doit manquer à aucun moment
static volatile LONG surveiller, manques, regards;
static DWORD WINAPI guetter(LPVOID fichier)
{
    while (surveiller) {
        if (absent(fichier) && GetLastError() == ERROR_FILE_NOT_FOUND)
            InterlockedIncrement(&manques);
        InterlockedIncrement(&regards);
    }
    return 0;
}

int wmain(int nb, WCHAR **arguments)
{
    if (nb == 2 && !wcscmp(arguments[1], L"dormir")) {
        Sleep(30000);
        return 0;
    }
    SetConsoleOutputCP(CP_UTF8);
    setlocale(LC_CTYPE, ".UTF8");
    GetTempPathW(MAX_PATH, racine);
    swprintf(racine + wcslen(racine), MAX_PATH - wcslen(racine), L"essai_mise_en_place_é_%lu", GetCurrentProcessId());
    wcscpy(programmes, dans(racine, L"programmes"));
    wcscpy(donnees, dans(racine, L"donnees"));
    if (!CreateDirectoryW(racine, NULL) || !CreateDirectoryW(programmes, NULL) || !CreateDirectoryW(donnees, NULL)) {
        printf("%ls impossible à créer\n", racine);
        return 1;
    }
    const char *raison = NULL;

    preparer_l_ancienne();
    VERIFIER(jouer("réussie", &raison) == MISE_EN_PLACE_REUSSIE && raison && !raison[0]);
    VERIFIER(nouvelle_seule() && !strcmp(appels, "ANt"));

    preparer_l_ancienne();
    refuse_l_arret = 1;
    VERIFIER(jouer("service qui ne s'arrête pas", &raison) == MISE_EN_PLACE_ANNULEE && raison[0]);
    VERIFIER(ancienne_intacte() && !strcmp(appels, "AV"));

    preparer_l_ancienne();
    nouvelle_ne_demarre_pas = 1;
    VERIFIER(jouer("nouvelle version qui ne démarre pas", &raison) == MISE_EN_PLACE_ANNULEE && raison[0]);
    VERIFIER(ancienne_intacte() && !strcmp(appels, "ANAV"));

    preparer_l_ancienne();
    nouvelle_ne_tient_pas = 1;
    VERIFIER(jouer("nouvelle version qui ne tient pas", &raison) == MISE_EN_PLACE_ANNULEE && raison[0]);
    VERIFIER(ancienne_intacte() && !strcmp(appels, "ANtAV"));

    preparer_l_ancienne();
    nouvelle_ne_tient_pas = ancienne_ne_demarre_pas = 1;
    VERIFIER(jouer("aucune des deux ne démarre", &raison) == MISE_EN_PLACE_PERDUE && raison[0]);
    VERIFIER(ancienne_intacte());

    preparer_l_ancienne();
    a_prendre = dans(programmes, L"icone_partage.exe");
    WCHAR icone[MAX_PATH];
    wcscpy(icone, a_prendre);
    a_prendre = icone;
    VERIFIER(jouer("second programme impossible à remplacer", &raison) == MISE_EN_PLACE_ANNULEE && raison[0]);
    VERIFIER(ancienne_intacte() && !strcmp(appels, "AV"));

    // Le dossier des programmes manque : le service n'est même pas arrêté
    preparer_l_ancienne();
    WCHAR vrai_dossier[MAX_PATH];
    wcscpy(vrai_dossier, programmes);
    wcscat(programmes, L"_absent");
    VERIFIER(jouer("écriture impossible", &raison) == MISE_EN_PLACE_ANNULEE && raison[0] && !appels[0]);
    wcscpy(programmes, vrai_dossier);
    VERIFIER(ancienne_intacte());

    // Restes d'une opération interrompue : jamais pris pour ceux de celle-ci
    preparer_l_ancienne();
    ecrire(dans(programmes, L"partage.exe.ancien"), "partage 0");
    ecrire(dans(programmes, L"icone_partage.exe.nouveau"), "icone 0");
    ecrire(dans(donnees, L"postes_refuses.txt.ancien"), "forme 0");
    nouvelle_ne_tient_pas = 1;
    VERIFIER(jouer("restes d'une autre opération", &raison) == MISE_EN_PLACE_ANNULEE);
    VERIFIER(ancienne_intacte());

    // Programme que l'ancienne version n'avait pas
    preparer_l_ancienne();
    DeleteFileW(dans(programmes, L"icone_partage.exe"));
    nouvelle_ne_tient_pas = 1;
    VERIFIER(jouer("programme ajouté, puis retour", &raison) == MISE_EN_PLACE_ANNULEE);
    VERIFIER(absent(dans(programmes, L"icone_partage.exe")) && nombre_de_fichiers(programmes) == 1);

    // L'icône tourne pendant l'opération
    for (int echoue = 0; echoue < 2; echoue++) {
        preparer_l_ancienne();
        HANDLE ouverte = lancer_l_icone();
        VERIFIER(ouverte != NULL);
        Sleep(200);
        nouvelle_ne_tient_pas = echoue;
        ULONGLONG debut = GetTickCount64();
        VERIFIER(jouer(echoue ? "icône ouverte, retour" : "icône ouverte", &raison) ==
                 (echoue ? MISE_EN_PLACE_ANNULEE : MISE_EN_PLACE_REUSSIE));
        VERIFIER(GetTickCount64() - debut < 3000 && WaitForSingleObject(ouverte, 0) == WAIT_TIMEOUT);
        VERIFIER(contient(dans(programmes, L"icone_partage.exe"), "icone 2") == !echoue);
        VERIFIER(nouvelle_en_place() == !echoue);
        TerminateProcess(ouverte, 0);
        WaitForSingleObject(ouverte, 5000);
        CloseHandle(ouverte);
        Sleep(200);
        // L'ancienne icône, enfin fermée, est la seule trace de l'opération
        VERIFIER(nombre_de_fichiers(programmes) == 3);
        retirer_programmes_ecartes(programmes, 0);
        VERIFIER(nombre_de_fichiers(programmes) == 2 && !absent(dans(programmes, L"icone_partage.exe")));
    }

    preparer_l_ancienne();
    WCHAR partage[MAX_PATH];
    wcscpy(partage, dans(programmes, L"partage.exe"));
    surveiller = 1;
    HANDLE fil = CreateThread(NULL, 0, guetter, partage, 0, NULL);
    for (int k = 0; k < 20; k++) {
        ecrire(dans(donnees, L"reglages.txt"), "forme 1");
        nouvelle_ne_tient_pas = k % 2;
        VERIFIER(jouer("partage.exe toujours là", &raison) != MISE_EN_PLACE_PERDUE);
    }
    surveiller = 0;
    WaitForSingleObject(fil, INFINITE);
    CloseHandle(fil);
    VERIFIER(manques == 0 && regards > 1000);
    printf("partage.exe regardé %ld fois pendant 20 remplacements, absent %ld fois\n", regards, manques);

    vider(programmes);
    vider(donnees);
    RemoveDirectoryW(programmes);
    RemoveDirectoryW(donnees);
    cas_en_cours = "fin";
    VERIFIER(RemoveDirectoryW(racine));
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
