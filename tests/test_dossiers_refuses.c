// Racines de lecteur et dossiers sensibles : jamais donnés en entier à l'autre poste, et jamais parcourus. Leurs fichiers
// et leurs dossiers ordinaires le restent. Un seul poste, sans rien écrire hors d'un dossier temporaire.
#include <windows.h>
#include <shlobj.h>

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "fichiers_source.h"

#define NB_PASSAGES 5
// Le parcours d'un petit lecteur prend quelques millisecondes : c'est le nombre de fichiers qui le montre
#define NB_DOSSIERS 40
#define NB_PAR_DOSSIER 50
// Au-delà, le dossier a été parcouru
#define DELAI_MAX_MS 50.0

static int echecs, controles;

static void verifier(int juste, const char *quoi, const WCHAR *chemin, const FichiersSource *s, double ms)
{
    controles++;
    if (!juste)
        echecs++;
    printf("%s  %s « %ls » : %u élément(s), %.1f ms\n", juste ? "réussi" : "ÉCHEC ", quoi, chemin, s->nombre, ms);
}

// Comme une copie faite dans l'Explorateur. Renvoie le résultat de la liste, et sa durée
static int lister(const WCHAR *const *chemins, int nombre, FichiersSource *source, double *ms)
{
    size_t place = sizeof(DROPFILES) + ((size_t)nombre * MAX_PATH + 1) * sizeof(WCHAR);
    uint8_t *bloc = calloc(1, place);
    if (!bloc)
        return 0;
    *(DROPFILES *)bloc = (DROPFILES){ .pFiles = sizeof(DROPFILES), .fWide = TRUE };
    WCHAR *p = (WCHAR *)(bloc + sizeof(DROPFILES));
    for (int i = 0; i < nombre; i++) {
        wcscpy_s(p, MAX_PATH, chemins[i]);
        p += wcslen(p) + 1;
    }
    LARGE_INTEGER frequence, debut, fin;
    QueryPerformanceFrequency(&frequence);
    QueryPerformanceCounter(&debut);
    int reussi = lister_fichiers_source(bloc, place, source);
    QueryPerformanceCounter(&fin);
    *ms = 1000.0 * (double)(fin.QuadPart - debut.QuadPart) / (double)frequence.QuadPart;
    free(bloc);
    return reussi;
}

static void doit_etre_refuse(const WCHAR *chemin)
{
    FichiersSource s;
    double ms;
    int reussi = lister(&chemin, 1, &s, &ms);
    // Rien à donner : la liste échoue, plutôt que de réussir vide
    verifier(!reussi && !s.nombre && ms < DELAI_MAX_MS, "refus de", chemin, &s, ms);
    liberer_fichiers_source(&s);
}

static void doit_etre_donne(const WCHAR *chemin, uint32_t au_moins)
{
    FichiersSource s;
    double ms;
    int reussi = lister(&chemin, 1, &s, &ms);
    verifier(reussi && s.nombre >= au_moins, "don de", chemin, &s, ms);
    liberer_fichiers_source(&s);
}

static void dossier_connu(const KNOWNFOLDERID *id, WCHAR chemin[MAX_PATH])
{
    PWSTR trouve = NULL;
    chemin[0] = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, NULL, &trouve)))
        wcscpy_s(chemin, MAX_PATH, trouve);
    CoTaskMemFree(trouve);
}

static void remplir_lecteur(const WCHAR *base)
{
    WCHAR chemin[MAX_PATH];
    CreateDirectoryW(base, NULL);
    for (int d = 0; d < NB_DOSSIERS; d++) {
        swprintf(chemin, MAX_PATH, L"%ls\\d%d", base, d);
        CreateDirectoryW(chemin, NULL);
        for (int f = 0; f < NB_PAR_DOSSIER; f++) {
            swprintf(chemin, MAX_PATH, L"%ls\\d%d\\f%d.txt", base, d, f);
            CloseHandle(CreateFileW(chemin, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
        }
    }
}

static void vider_lecteur(const WCHAR *base)
{
    WCHAR chemin[MAX_PATH];
    for (int d = 0; d < NB_DOSSIERS; d++) {
        for (int f = 0; f < NB_PAR_DOSSIER; f++) {
            swprintf(chemin, MAX_PATH, L"%ls\\d%d\\f%d.txt", base, d, f);
            DeleteFileW(chemin);
        }
        swprintf(chemin, MAX_PATH, L"%ls\\d%d", base, d);
        RemoveDirectoryW(chemin);
    }
    RemoveDirectoryW(base);
}

// Lettre libre, la plus proche de la fin ; 0 si aucune
static WCHAR lettre_libre(void)
{
    DWORD prises = GetLogicalDrives();
    for (int i = 25; i > 3; i--)
        if (!(prises & (1u << i)))
            return (WCHAR)(L'A' + i);
    return 0;
}

static void tester_racine_d_essai(const WCHAR *base, WCHAR lettre)
{
    WCHAR lecteur[] = { lettre, L':', 0 }, racine[] = { lettre, L':', L'\\', 0 };
    WCHAR dossier[] = L"X:\\d3", fichier[] = L"X:\\d3\\f7.txt";
    dossier[0] = fichier[0] = lettre;
    if (!DefineDosDeviceW(0, lecteur, base)) {
        printf("ÉCHEC  lecteur d'essai impossible (erreur %lu)\n", GetLastError());
        echecs++;
        return;
    }
    doit_etre_refuse(racine);
    doit_etre_donne(dossier, 1 + NB_PAR_DOSSIER);
    doit_etre_donne(fichier, 1);
    // Une racine parmi d'autres éléments : eux seuls sont donnés
    const WCHAR *melange[] = { racine, fichier };
    FichiersSource s;
    double ms;
    int reussi = lister(melange, 2, &s, &ms);
    verifier(reussi && s.nombre == 1 && s.nombre_donnes == 1 && ms < DELAI_MAX_MS, "tri de", L"racine et fichier", &s, ms);
    liberer_fichiers_source(&s);
    DefineDosDeviceW(DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE, lecteur, base);
}

// Parcours d'essai compris : une version sans refus y passerait des minutes
static void tester_dossiers_sensibles(void)
{
    WCHAR windows[MAX_PATH], profil[MAX_PATH], chemin[MAX_PATH], dossier[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    dossier_connu(&FOLDERID_Profile, profil);
    static const KNOWNFOLDERID *const refuses[] = {
        &FOLDERID_UserProfiles, &FOLDERID_Profile, &FOLDERID_ProgramFilesX64, &FOLDERID_ProgramFilesX86,
        &FOLDERID_ProgramData, &FOLDERID_LocalAppData, &FOLDERID_RoamingAppData,
    };
    doit_etre_refuse(windows);
    for (int i = 0; i < (int)(sizeof refuses / sizeof *refuses); i++) {
        dossier_connu(refuses[i], dossier);
        if (dossier[0])
            doit_etre_refuse(dossier);
    }
    // Tout dossier de Windows, mais pas ses fichiers
    swprintf(chemin, MAX_PATH, L"%ls\\System32", windows);
    doit_etre_refuse(chemin);
    // Autre écriture du même dossier
    swprintf(chemin, MAX_PATH, L"%ls\\System32\\..\\", windows);
    doit_etre_refuse(chemin);
    swprintf(chemin, MAX_PATH, L"%ls\\win.ini", windows);
    doit_etre_donne(chemin, 1);
    swprintf(chemin, MAX_PATH, L"%ls\\System32\\notepad.exe", windows);
    doit_etre_donne(chemin, 1);
    swprintf(chemin, MAX_PATH, L"%ls\\AppData", profil);
    doit_etre_refuse(chemin);
    // Un lecteur d'emprunt posé sur le dossier des comptes ne le cache pas
    dossier_connu(&FOLDERID_UserProfiles, dossier);
    WCHAR lettre = lettre_libre(), lecteur[] = { lettre, L':', 0 }, *nom = wcsrchr(profil, L'\\');
    if (lettre && nom && DefineDosDeviceW(0, lecteur, dossier)) {
        swprintf(chemin, MAX_PATH, L"%ls%ls", lecteur, nom);
        doit_etre_refuse(chemin);
        DefineDosDeviceW(DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE, lecteur, dossier);
    }
    // Un dossier ordinaire du compte se donne
    GetTempPathW(MAX_PATH, chemin);
    swprintf(dossier, MAX_PATH, L"%lsessai_ordinaire_%lu", chemin, GetCurrentProcessId());
    CreateDirectoryW(dossier, NULL);
    doit_etre_donne(dossier, 1);
    RemoveDirectoryW(dossier);
}

static int avis;
static RefusDeDon dernier_refus;

static void noter_avis(const char *chemin, RefusDeDon refus)
{
    (void)chemin;
    avis++;
    dernier_refus = refus;
}

// Deux dossiers refusés dans la même liste : un seul avis
static void tester_avis(void)
{
    WCHAR windows[MAX_PATH], comptes[MAX_PATH], lecteur[] = L"C:\\";
    GetWindowsDirectoryW(windows, MAX_PATH);
    dossier_connu(&FOLDERID_UserProfiles, comptes);
    const WCHAR *deux[] = { windows, comptes }, *un = lecteur;
    FichiersSource s;
    double ms;
    avis = 0;
    int reussi = lister(deux, 2, &s, &ms);
    verifier(!reussi && avis == 1 && dernier_refus == DON_REFUSE_SENSIBLE, "un seul avis pour", L"Windows et Users", &s,
             ms);
    liberer_fichiers_source(&s);
    reussi = lister(&un, 1, &s, &ms);
    verifier(!reussi && avis == 2 && dernier_refus == DON_REFUSE_RACINE, "avis de racine pour", lecteur, &s, ms);
    liberer_fichiers_source(&s);
}

int main(int argc, char **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    setlocale(LC_ALL, ".UTF8");
    setvbuf(stdout, NULL, _IONBF, 0);
    WCHAR base[MAX_PATH], temporaire[MAX_PATH], lettre = lettre_libre();
    GetTempPathW(MAX_PATH, temporaire);
    GetLongPathNameW(temporaire, temporaire, MAX_PATH);
    swprintf(base, MAX_PATH, L"%lsessai_racine_%lu", temporaire, GetCurrentProcessId());
    if (!lettre) {
        printf("Aucune lettre de lecteur libre\n");
        return 1;
    }
    remplir_lecteur(base);
    annoncer_non_donnes(noter_avis);
    int passages_en_echec = 0;
    for (int i = 0; i < NB_PASSAGES; i++) {
        int avant = echecs;
        printf("--- passage %d\n", i + 1);
        tester_racine_d_essai(base, lettre);
        // « racine » : le lecteur d'essai seul
        if (argc < 2 || strcmp(argv[1], "racine")) {
            tester_dossiers_sensibles();
            tester_avis();
        }
        passages_en_echec += echecs > avant;
    }
    vider_lecteur(base);
    printf("%d passage(s) en échec sur %d ; %d contrôle(s) en échec sur %d\n", passages_en_echec, NB_PASSAGES, echecs,
           controles);
    return echecs != 0;
}
