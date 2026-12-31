// Fichiers et dossiers créés dans un dossier de l'autre poste, sur un seul poste : les fichiers à la demande et l'écriture
// chez le poste d'origine sont les vrais, seule la liaison est remplacée par des appels directs, avec les vrais messages.
// Originaux dans %TEMP%\essai_creation, dossier à la demande %USERPROFILE%\partage\TEST-CREATION, effacés à la fin,
// et au départ si un essai interrompu les a laissés.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <shlobj.h>

#include <locale.h>

#include "essai_fichiers.h"
#include "menage_essai.h"

#define NOM_POSTE "TEST-CREATION"
#define GRANDE_TAILLE (2u * 1024 * 1024 + 77)

static void tester_creations(const char *grand)
{
    // Fichier créé, vide, gros, dans un sous-dossier donné
    viser(L"créé.txt");
    VERIFIER(ecrire(ici, "neuf", 4) && arrive(la, "neuf", 4) && devient_intact(ici));
    // Il est suivi comme les autres : modifié ici, il est renvoyé
    VERIFIER(ecrire(ici, "neuf, puis changé", 18) && arrive(la, "neuf, puis changé", 18));
    viser(L"vide.txt");
    VERIFIER(ecrire(ici, "", 0) && arrive(la, "", 0) && devient_intact(ici));
    viser(L"sous\\gros.bin");
    VERIFIER(ecrire(ici, grand, GRANDE_TAILLE) && arrive(la, grand, GRANDE_TAILLE));

    // Dossiers créés l'un dans l'autre, avec un fichier au fond
    viser(L"nouveau");
    VERIFIER(CreateDirectoryW(ici, NULL));
    viser(L"nouveau\\Été 2026");
    VERIFIER(CreateDirectoryW(ici, NULL));
    viser(L"nouveau\\Été 2026\\fond.txt");
    VERIFIER(ecrire(ici, "au fond", 7) && arrive(la, "au fond", 7) && devient_intact(ici));

    // Dossier déjà rempli, déplacé d'un coup : Windows n'annonce que lui
    WCHAR ailleurs[MAX_PATH], dedans[MAX_PATH];
    swprintf(ailleurs, MAX_PATH, L"%ls_rempli", base_la);
    swprintf(dedans, MAX_PATH, L"%ls\\a", ailleurs);
    VERIFIER(CreateDirectoryW(ailleurs, NULL) && CreateDirectoryW(dedans, NULL));
    swprintf(dedans, MAX_PATH, L"%ls\\a\\b.txt", ailleurs);
    VERIFIER(ecrire(dedans, "déplacé", 8));
    viser(L"déplacé");
    VERIFIER(MoveFileW(ailleurs, ici));
    viser(L"déplacé\\a\\b.txt");
    VERIFIER(arrive(la, "déplacé", 8) && devient_intact(ici));

    // Tenu ouvert en écriture : rien ne se montre là-bas avant la fin
    viser(L"lent.txt");
    FILE *f = _wfopen(ici, L"wb");
    VERIFIER(f != NULL);
    if (f) {
        fputs("début", f);
        fflush(f);
        Sleep(SILENCE_MS);
        VERIFIER(!existe(la));
        fputs(", fin", f);
        fclose(f);
    }
    VERIFIER(arrive(la, "début, fin", 11));
}

// Un programme enregistre à côté, puis renomme : le provisoire a eu le temps de partir et d'être marqué intact
static void tester_provisoires(void)
{
    WCHAR provisoire[MAX_PATH];
    viser(L"donné.txt");
    wcscpy(provisoire, ici);
    wcscat(provisoire, L".enregistrement");
    VERIFIER(ecrire(provisoire, "enregistré à côté", 20) && devient_intact(provisoire));
    VERIFIER(MoveFileExW(provisoire, ici, MOVEFILE_REPLACE_EXISTING) && arrive(la, "enregistré à côté", 20));
    // L'étiquette du provisoire n'est plus la sienne : l'enregistrement suivant part au bon endroit
    VERIFIER(devient_intact(ici) && ecrire(ici, "et encore", 9) && arrive(la, "et encore", 9));
    // Le nom final est lui-même nouveau
    viser(L"final.txt");
    VERIFIER(ecrire(provisoire, "tout neuf", 9) && devient_intact(provisoire));
    VERIFIER(MoveFileW(provisoire, ici) && arrive(la, "tout neuf", 9) && devient_intact(ici));
    // Dossier renommé après son départ : le nouveau arrive avec son contenu
    viser(L"avant");
    wcscpy(provisoire, ici);
    VERIFIER(CreateDirectoryW(ici, NULL));
    viser(L"avant\\contenu.txt");
    VERIFIER(ecrire(ici, "contenu", 7) && arrive(la, "contenu", 7) && devient_intact(ici));
    viser(L"après");
    VERIFIER(MoveFileW(provisoire, ici));
    viser(L"après\\contenu.txt");
    VERIFIER(arrive(la, "contenu", 7) && devient_intact(ici));
}

// Bien plus de fichiers que les avis de Windows n'en gardent pendant un envoi : aucun n'est oublié
#define NB_MASSE 3000
static int compter_fichiers(const WCHAR *dossier)
{
    WCHAR motif[MAX_PATH];
    WIN32_FIND_DATAW d;
    int n = 0;
    swprintf(motif, MAX_PATH, L"%ls\\*.txt", dossier);
    HANDLE r = FindFirstFileW(motif, &d);
    if (r != INVALID_HANDLE_VALUE) {
        do
            n++;
        while (FindNextFileW(r, &d));
        FindClose(r);
    }
    return n;
}

static void tester_masse(void)
{
    WCHAR nom[60], dossier[MAX_PATH];
    int ecrits = 0;
    ULONGLONG debut = GetTickCount64();
    viser(L"masse");
    VERIFIER(CreateDirectoryW(ici, NULL) && dossier_arrive(la));
    wcscpy(dossier, la);
    for (int i = 0; i < NB_MASSE; i++) {
        swprintf(nom, 60, L"masse\\fichier numéro %d d'une longue série.txt", i);
        viser(nom);
        ecrits += ecrire(ici, "masse", 5);
        // La moitié pendant que l'envoi de l'autre est en cours
        if (i == NB_MASSE / 2)
            Sleep(600);
    }
    VERIFIER(ecrits == NB_MASSE);
    printf("%d fichiers écrits en %llu ms\n", ecrits, GetTickCount64() - debut);
    while (compter_fichiers(dossier) < NB_MASSE && GetTickCount64() - debut < 60000)
        Sleep(100);
    printf("%d fichiers arrivés en %llu ms\n", compter_fichiers(dossier), GetTickCount64() - debut);
    VERIFIER(compter_fichiers(dossier) == NB_MASSE && devient_intact(ici));
}

static void tester_refus(void)
{
    // Fichiers de travail des éditeurs, et voisin d'un fichier donné seul
    static const WCHAR *const TRAVAIL[] = { L"créé.txt~", L".créé.txt.swp", L".créé.txt.swo", L"~$rapport.docx", L"essai.TMP",
                                            L".~lock.x.odt#" };
    const LONG demandes_avant = demandes, avis_avant = non_renvoyes;
    for (int i = 0; i < _countof(TRAVAIL); i++) {
        viser(TRAVAIL[i]);
        VERIFIER(ecrire(ici, "travail", 7));
    }
    viser(L"..\\voisin.txt");
    VERIFIER(ecrire(ici, "voisin", 6));
    // Créé puis effacé aussitôt
    viser(L"4913");
    VERIFIER(ecrire(ici, "", 0) && DeleteFileW(ici));
    Sleep(SILENCE_MS);
    VERIFIER(demandes == demandes_avant && non_renvoyes == avis_avant);

    // Déjà pris là-bas : aucun des deux n'est écrasé
    viser(L"pris.txt");
    LONG avis = non_renvoyes;
    VERIFIER(ecrire(la, "de là-bas", 10) && ecrire(ici, "d'ici", 5));
    VERIFIER(attendre_avis(avis) && derniere_cause == RENVOI_EXISTE_DEJA);
    VERIFIER(contient(la, "de là-bas", 10) && contient(ici, "d'ici", 5));
    // Place libérée, puis enregistré de nouveau : accepté
    VERIFIER(DeleteFileW(la) && ecrire(ici, "d'ici, encore", 13) && arrive(la, "d'ici, encore", 13));
    // Le même nom désigne là-bas un dossier
    viser(L"dossier pris");
    avis = non_renvoyes;
    VERIFIER(CreateDirectoryW(la, NULL) && ecrire(ici, "d'ici", 5));
    VERIFIER(attendre_avis(avis) && derniere_cause == RENVOI_EXISTE_DEJA);
    // Dossier déjà là-bas : les deux se complètent
    viser(L"commun");
    VERIFIER(CreateDirectoryW(la, NULL) && CreateDirectoryW(ici, NULL));
    viser(L"commun\\x.txt");
    VERIFIER(ecrire(ici, "x", 1) && arrive(la, "x", 1));
}

static void tester_coupures(const char *grand)
{
    // Créés pendant une coupure : ils partent à la reprise, sans avis
    const LONG avis = non_renvoyes;
    InterlockedExchange(&coupee, 1);
    bloquer_fichiers_demande(1);
    Sleep(300);
    viser(L"coupure.txt");
    VERIFIER(ecrire(ici, "pendant", 7));
    viser(L"coupure");
    VERIFIER(CreateDirectoryW(ici, NULL));
    viser(L"coupure\\dedans.txt");
    VERIFIER(ecrire(ici, "dedans", 6));
    Sleep(SILENCE_MS);
    InterlockedExchange(&coupee, 0);
    bloquer_fichiers_demande(0);
    VERIFIER(arrive(la, "dedans", 6));
    viser(L"coupure.txt");
    VERIFIER(arrive(la, "pendant", 7));

    // Réponse perdue : le fichier est déjà là-bas quand il repart
    InterlockedExchange(&perdre_reponse, 1);
    viser(L"réponse perdue.bin");
    VERIFIER(ecrire(ici, grand, GRANDE_TAILLE) && arrive(la, grand, GRANDE_TAILLE));
    Sleep(2500);
    VERIFIER(devient_intact(ici) && non_renvoyes == avis);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    setlocale(LC_ALL, ".UTF8");
    setvbuf(stdout, NULL, _IONBF, 0);
    WCHAR temporaire[MAX_PATH], originaux[MAX_PATH], racine[MAX_PATH], seul[MAX_PATH], chemin[MAX_PATH], profil[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    GetLongPathNameW(temporaire, temporaire, MAX_PATH);
    swprintf(originaux, MAX_PATH, L"%lsessai_creation", temporaire);
    swprintf(base_la, MAX_PATH, L"%ls\\donné", originaux);
    swprintf(seul, MAX_PATH, L"%ls\\seul.txt", originaux);
    GetEnvironmentVariableW(L"USERPROFILE", profil, MAX_PATH);
    swprintf(racine, MAX_PATH, L"%ls\\partage\\TEST-CREATION", profil);
    if (!nettoyer_avant_essai(L"creation", (const WCHAR *[]){ racine, originaux }, 2) || !CreateDirectoryW(originaux, NULL))
        return 1;
    char *grand = malloc(GRANDE_TAILLE);
    if (!grand)
        return 1;
    memset(grand, 'a', GRANDE_TAILLE);
    swprintf(chemin, MAX_PATH, L"%ls\\sous", base_la);
    VERIFIER(CreateDirectoryW(base_la, NULL) && CreateDirectoryW(chemin, NULL) && ecrire(seul, "seul", 4));
    swprintf(chemin, MAX_PATH, L"%ls\\donné.txt", base_la);
    VERIFIER(ecrire(chemin, "donné", 6));

    // Comme une copie faite dans l'explorateur : un dossier et un fichier
    struct {
        DROPFILES entete;
        WCHAR chemins[2 * MAX_PATH + 1];
    } bloc = { { sizeof(DROPFILES), { 0, 0 }, 0, TRUE } };
    wcscpy(bloc.chemins, base_la);
    wcscpy(bloc.chemins + wcslen(base_la) + 1, seul);
    VERIFIER(lister_fichiers_source((const uint8_t *)&bloc, sizeof bloc, &source) && source.nombre == 4);

    annoncer_non_renvoyes(noter_non_renvoye);
    // Les renommages et les effacements ont leur propre essai
    annoncer_changements(&(ChangementsLaBas){ .creer = creer });
    preparer_fichiers_demande(NOM_POSTE, servir, renvoyer);
    uint32_t rangs[] = { 0, 1, 2, 3 };
    size_t occupe;
    WCHAR *poses = poser_fichiers_demande(NUMERO, source.fichiers, rangs, source.nombre, &occupe);
    VERIFIER(poses != NULL);
    if (poses) {
        wcscpy(base_ici, poses);
        // Poser ne crée rien là-bas
        Sleep(SILENCE_MS);
        VERIFIER(demandes == 0);
        ULONGLONG debut = GetTickCount64();
        tester_creations(grand);
        printf("--- créations : %llu ms\n", GetTickCount64() - debut);
        tester_provisoires();
        tester_masse();
        tester_refus();
        tester_coupures(grand);
        // Créé juste avant la fin, dans un dossier nouveau : envoyé quand même
        viser(L"dernier");
        VERIFIER(CreateDirectoryW(ici, NULL));
        viser(L"dernier\\mot.txt");
        VERIFIER(ecrire(ici, "dernier", 7));
        arreter_fichiers_demande();
        VERIFIER(contient(la, "dernier", 7) && !existe(ici));
        // Envoyés, ils disparaissent d'ici ; ce qui n'est pas parti reste
        viser(L"créé.txt");
        VERIFIER(!existe(ici) && existe(la));
        viser(L"déplacé");
        VERIFIER(!existe(ici) && existe(la));
        viser(L"dossier pris");
        VERIFIER(contient(ici, "d'ici", 5));
        viser(L"créé.txt~");
        VERIFIER(existe(ici) && !existe(la));
        // Le dossier déclaré s'efface au passage suivant, une fois vide
        vider_arbre(racine);
        preparer_fichiers_demande(NOM_POSTE, servir, renvoyer);
        arreter_fichiers_demande();
        VERIFIER(!existe(racine));
    }
    liberer_fichiers_source(&source);
    vider_arbre(originaux);
    VERIFIER(RemoveDirectoryW(originaux));
    free(poses);
    free(grand);
    printf("%s, %ld demande(s) de création\n", echecs ? "DES ÉCHECS" : "Tout est bon", demandes);
    return echecs != 0;
}
