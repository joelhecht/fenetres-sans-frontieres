// Fichiers à la demande, sur un seul poste : la lecture est servie par le test au lieu de l'autre poste. Le dossier
// utilisé est %USERPROFILE%\partage\TEST-PARTAGE-FICHIERS, effacé à la fin,
// et au départ si un essai interrompu l'a laissé.
// Avec l'argument arret-brutal, que l'essai se donne à lui-même : pose des fichiers, puis se tue.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "fichiers_demande.h"
#include "menage_essai.h"

static int echecs;
#define VERIFIER(condition) \
    do { \
        if (!(condition)) { \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            echecs++; \
        } \
    } while (0)

#define NOM_POSTE "TEST-PARTAGE-FICHIERS"
#define GRANDE_TAILLE (9u * 1024 * 1024 + 123)

static volatile LONG lectures;
static volatile LONG refuser;

static uint8_t octet_attendu(uint32_t rang, uint64_t position)
{
    return (uint8_t)(position * 31 + (position >> 12) + rang * 7);
}

static int64_t servir(uint32_t numero, uint32_t rang, uint64_t position, uint8_t *tampon, uint32_t taille)
{
    InterlockedIncrement(&lectures);
    if (refuser || (numero != 1 && numero != 2))
        return -1;
    for (uint32_t i = 0; i < taille; i++)
        tampon[i] = octet_attendu(rang, position + i);
    return taille;
}

// Rien ne part : ce qui est modifié ici reste modifié (le renvoi a son propre test)
static EtatRenvoi ne_rien_renvoyer(const TrancheModifiee *tranche)
{
    (void)tranche;
    return RENVOI_LIAISON_COUPEE;
}

static int contenu_juste(const WCHAR *chemin, uint32_t rang, uint32_t taille)
{
    FILE *f = _wfopen(chemin, L"rb");
    uint8_t *lu = malloc(taille + 1);
    size_t n = f && lu ? fread(lu, 1, taille + 1, f) : 0;
    int juste = n == taille;
    for (uint32_t i = 0; juste && i < taille; i++)
        juste = lu[i] == octet_attendu(rang, i);
    free(lu);
    if (f)
        fclose(f);
    return juste;
}

static int existe(const WCHAR *chemin)
{
    return GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES;
}

// --- Arrêt brutal : le début de session suivant efface ce qui ne contient rien de l'utilisateur, et garde le reste

#define ARRET_BRUTAL "arret-brutal"
#define CODE_ARRET_BRUTAL 9

static const struct {
    const WCHAR *nom;
    int garde;
} APRES_ARRET[] = {
    { L"jamais lu.txt", 0 }, { L"lu.txt", 0 },         { L"renommé jamais lu.txt", 0 },
    { L"modifié.txt", 1 },   { L"renommé lu.txt", 1 }, { L"ajouté.txt", 1 },
};

static WCHAR *dans_rep(const WCHAR *racine, const WCHAR *nom, WCHAR chemin[MAX_PATH])
{
    swprintf(chemin, MAX_PATH, L"%ls\\C\\rep\\%ls", racine, nom);
    return chemin;
}

static int ecrire_dans(const WCHAR *chemin, const WCHAR *mode)
{
    FILE *f = _wfopen(chemin, mode);
    int ecrit = f && fputs("écrit ici", f) >= 0;
    if (f)
        fclose(f);
    return ecrit;
}

// Dans le programme relancé, qui n'en revient pas
static void poser_puis_se_tuer(const WCHAR *racine)
{
    FichierCopie liste[] = {
        { "jamais lu.txt", 0, 100, 1700000000000000, "C/rep/jamais lu.txt" },
        { "lu.txt", 0, 100, 1700000000000000, "C/rep/lu.txt" },
        { "modifié.txt", 0, 100, 1700000000000000, "C/rep/modifié.txt" },
        { "a.txt", 0, 100, 1700000000000000, "C/rep/a.txt" },
        { "b.txt", 0, 100, 1700000000000000, "C/rep/b.txt" },
    };
    uint32_t rangs[] = { 0, 1, 2, 3, 4 };
    size_t occupe;
    WCHAR ancien[MAX_PATH], nouveau[MAX_PATH];
    preparer_fichiers_demande(NOM_POSTE, servir, ne_rien_renvoyer);
    WCHAR *poses = poser_fichiers_demande(1, liste, rangs, 5, &occupe);
    int bon = poses && contenu_juste(dans_rep(racine, L"lu.txt", ancien), 1, 100) &&
              contenu_juste(dans_rep(racine, L"b.txt", ancien), 4, 100) &&
              ecrire_dans(dans_rep(racine, L"modifié.txt", ancien), L"r+b") &&
              ecrire_dans(dans_rep(racine, L"ajouté.txt", ancien), L"wb") &&
              MoveFileW(dans_rep(racine, L"a.txt", ancien), dans_rep(racine, L"renommé jamais lu.txt", nouveau)) &&
              MoveFileW(dans_rep(racine, L"b.txt", ancien), dans_rep(racine, L"renommé lu.txt", nouveau));
    TerminateProcess(GetCurrentProcess(), bon ? CODE_ARRET_BRUTAL : 1);
}

static void tester_arret_brutal(const WCHAR *racine)
{
    WCHAR programme[MAX_PATH], commande[MAX_PATH + 32], chemin[MAX_PATH];
    STARTUPINFOW demarrage = { .cb = sizeof demarrage };
    PROCESS_INFORMATION p;
    DWORD code = 0;
    GetModuleFileNameW(NULL, programme, MAX_PATH);
    swprintf(commande, _countof(commande), L"\"%ls\" %hs", programme, ARRET_BRUTAL);
    BOOL lance = CreateProcessW(programme, commande, NULL, NULL, TRUE, 0, NULL, NULL, &demarrage, &p);
    VERIFIER(lance);
    if (!lance)
        return;
    VERIFIER(WaitForSingleObject(p.hProcess, 20000) == WAIT_OBJECT_0);
    GetExitCodeProcess(p.hProcess, &code);
    CloseHandle(p.hThread);
    CloseHandle(p.hProcess);
    VERIFIER(code == CODE_ARRET_BRUTAL);
    for (int i = 0; i < _countof(APRES_ARRET); i++)
        VERIFIER(existe(dans_rep(racine, APRES_ARRET[i].nom, chemin)));

    preparer_fichiers_demande(NOM_POSTE, servir, ne_rien_renvoyer);
    for (int i = 0; i < _countof(APRES_ARRET); i++) {
        dans_rep(racine, APRES_ARRET[i].nom, chemin);
        if (existe(chemin) != APRES_ARRET[i].garde) {
            printf("ÉCHEC après l'arrêt brutal : « %ls » %s\n", APRES_ARRET[i].nom,
                   APRES_ARRET[i].garde ? "effacé" : "encore là");
            echecs++;
        }
    }
    VERIFIER(contenu_juste(dans_rep(racine, L"renommé lu.txt", chemin), 4, 100));
    arreter_fichiers_demande();

    // Les fichiers gardés une fois retirés, le début de session suivant efface tout
    for (int i = 0; i < _countof(APRES_ARRET); i++)
        DeleteFileW(dans_rep(racine, APRES_ARRET[i].nom, chemin));
    preparer_fichiers_demande(NOM_POSTE, servir, ne_rien_renvoyer);
    VERIFIER(!existe(racine));
    arreter_fichiers_demande();
}

int main(int argc, char **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    setlocale(LC_ALL, ".UTF8");
    setvbuf(stdout, NULL, _IONBF, 0);
    WCHAR profil[MAX_PATH], racine[MAX_PATH], chemin[MAX_PATH], ajoute[MAX_PATH], commun[MAX_PATH];
    GetEnvironmentVariableW(L"USERPROFILE", profil, MAX_PATH);
    swprintf(commun, MAX_PATH, L"%ls\\partage", profil);
    swprintf(racine, MAX_PATH, L"%ls\\TEST-PARTAGE-FICHIERS", commun);
    if (argc > 1 && !strcmp(argv[1], ARRET_BRUTAL))
        poser_puis_se_tuer(racine);
    // Pris à la place de l'autre quand un dossier ordinaire porte déjà son nom
    swprintf(chemin, MAX_PATH, L"%ls (partage)", racine);
    if (!nettoyer_avant_essai(L"demande", (const WCHAR *[]){ racine, chemin }, 2))
        return 1;
    int commun_deja_la = existe(commun);
    FichierCopie liste[] = {
        { "été.txt", 0, 100, 1700000000000000, "C/rep/été.txt" },
        { "Photos", 1, 0, 1700000000000000, "D/Mes images/Photos" },
        { "Photos/gros.bin", 0, GRANDE_TAILLE, 1700000000000000 },
        { "Photos/vide.txt", 0, 0, 1700000000000000 },
    };
    uint32_t rangs[] = { 0, 1, 2, 3 };
    size_t occupe;

    preparer_fichiers_demande(NOM_POSTE, servir, ne_rien_renvoyer);
    VERIFIER(!existe(racine));  // créé au premier besoin seulement
    WCHAR *premiers = poser_fichiers_demande(1, liste, rangs, 4, &occupe);
    VERIFIER(premiers != NULL);
    if (premiers) {
        swprintf(chemin, MAX_PATH, L"%ls\\C\\rep\\été.txt", racine);
        VERIFIER(!wcscmp(premiers, chemin));
        WCHAR *second = premiers + wcslen(premiers) + 1;
        swprintf(chemin, MAX_PATH, L"%ls\\D\\Mes images\\Photos", racine);
        VERIFIER(!wcscmp(second, chemin) && !second[wcslen(second) + 1]);
        VERIFIER(lectures == 0);
        VERIFIER(contenu_juste(premiers, 0, 100));
        swprintf(chemin, MAX_PATH, L"%ls\\D\\Mes images\\Photos\\gros.bin", racine);
        VERIFIER(contenu_juste(chemin, 2, GRANDE_TAILLE));
        LONG avant = lectures;
        VERIFIER(contenu_juste(chemin, 2, GRANDE_TAILLE) && lectures == avant);  // gardé après la première lecture
        swprintf(chemin, MAX_PATH, L"%ls\\D\\Mes images\\Photos\\vide.txt", racine);
        VERIFIER(contenu_juste(chemin, 3, 0));

        // Même fichier glissé de nouveau : même chemin, nouveau numéro
        WCHAR *encore = poser_fichiers_demande(2, liste, rangs, 1, &occupe);
        VERIFIER(encore && !wcscmp(encore, premiers) && contenu_juste(premiers, 0, 100));
        free(encore);

        // Autre poste qui ne répond pas : la lecture échoue, sans bloquer
        encore = poser_fichiers_demande(2, liste, rangs, 1, &occupe);
        refuser = 1;
        VERIFIER(encore && !contenu_juste(premiers, 0, 100));
        refuser = 0;
        VERIFIER(contenu_juste(premiers, 0, 100));
        free(encore);
    }

    // Noms que Windows entendrait autrement, ou origine inconnue
    FichierCopie refuses[] = { { "x", 0, 1, 0, "C/x " }, { "x", 0, 1, 0, "C/x." }, { "x", 0, 1, 0 } };
    for (uint32_t i = 0; i < 3; i++) {
        WCHAR *pose = poser_fichiers_demande(1, refuses, &i, 1, &occupe);
        VERIFIER(!pose);
        free(pose);
    }

    // Un fichier modifié et un fichier ajouté survivent à la fin de session, le reste disparaît
    if (premiers) {
        SetFileAttributesW(premiers, FILE_ATTRIBUTE_NORMAL);
        FILE *f = _wfopen(premiers, L"r+b");
        VERIFIER(f != NULL);
        if (f) {
            fputs("modifié", f);
            fclose(f);
        }
        VERIFIER(!poser_fichiers_demande(1, liste, rangs, 1, &occupe));  // pas écrasé
    }
    swprintf(ajoute, MAX_PATH, L"%ls\\D\\note.txt", racine);
    FILE *note = _wfopen(ajoute, L"w");
    VERIFIER(note != NULL);
    if (note)
        fclose(note);
    arreter_fichiers_demande();
    swprintf(chemin, MAX_PATH, L"%ls\\D\\Mes images", racine);
    VERIFIER(premiers && existe(premiers) && existe(ajoute) && !existe(chemin));

    // Session suivante : le dossier est reconnu et resservi ; les deux fichiers retirés, tout s'efface
    preparer_fichiers_demande(NOM_POSTE, servir, ne_rien_renvoyer);
    VERIFIER(existe(ajoute));
    uint32_t dossier[] = { 1, 2 };
    WCHAR *suite = poser_fichiers_demande(1, liste, dossier, 2, &occupe);
    VERIFIER(suite != NULL);
    free(suite);
    if (premiers) {
        SetFileAttributesW(premiers, FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(premiers);
    }
    DeleteFileW(ajoute);
    arreter_fichiers_demande();
    VERIFIER(!existe(racine) && existe(commun) == commun_deja_la);

    tester_arret_brutal(racine);
    // Vide, il reste après un arrêt brutal : rien ne dit plus qui l'a créé
    if (!commun_deja_la)
        VERIFIER(RemoveDirectoryW(commun));

    // Des dossiers de l'utilisateur qui portent ces noms ne sont ni utilisés ni effacés
    CreateDirectoryW(commun, NULL);
    CreateDirectoryW(racine, NULL);
    preparer_fichiers_demande(NOM_POSTE, servir, ne_rien_renvoyer);
    WCHAR *ailleurs = poser_fichiers_demande(1, liste, rangs, 1, &occupe);
    VERIFIER(ailleurs && wcsstr(ailleurs, L"TEST-PARTAGE-FICHIERS (partage)\\C\\rep"));
    free(ailleurs);
    arreter_fichiers_demande();
    VERIFIER(existe(racine) && RemoveDirectoryW(racine));
    arreter_fichiers_demande();
    VERIFIER(existe(commun));
    if (!commun_deja_la)
        RemoveDirectoryW(commun);

    // Nom de poste qui sortirait du dossier de l'utilisateur
    preparer_fichiers_demande("..", servir, ne_rien_renvoyer);
    VERIFIER(!poser_fichiers_demande(1, liste, rangs, 1, &occupe));
    arreter_fichiers_demande();
    free(premiers);
    printf("%s, %ld lecture(s) servie(s)\n", echecs ? "DES ÉCHECS" : "Tout est bon", lectures);
    return echecs != 0;
}
