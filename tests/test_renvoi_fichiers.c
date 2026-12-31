// Renvoi d'un fichier modifié, sur un seul poste : les fichiers à la demande et le remplacement de l'original sont les
// vrais, seule la liaison est remplacée par des appels directs. Originaux dans %TEMP%\essai_renvoi, dossier à la demande
// %USERPROFILE%\partage\TEST-RENVOI, effacés à la fin,
// et au départ si un essai interrompu les a laissés.
// Avec une commande en argument, celle-ci est seule jouée, avec le chemin du fichier posé à la suite : pour juger un vrai
// programme, comme vim.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <shlobj.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "avis_fichiers.h"
#include "textes.h"
#include "ecriture_source.h"
#include "fichiers_demande.h"
#include "fichiers_source.h"
#include "menage_essai.h"
#include "suivi_originaux.h"

static int echecs;
#define VERIFIER(condition) \
    do { \
        if (!(condition)) { \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            echecs++; \
        } \
    } while (0)

#define NOM_POSTE "TEST-RENVOI"
#define NUMERO 7
#define GRANDE_TAILLE (3u * 1024 * 1024 + 77)

static FichiersSource source;
static SRWLOCK verrou_source = SRWLOCK_INIT;
static volatile LONG lectures, non_renvoyes, derniere_cause;
static volatile LONG avis, lenteur_ms;
static volatile LONG renvois, derniere_issue = -1, couper_apres = -1;

static void noter_non_renvoye(const char *chemin, uint32_t cause, uint32_t geste)
{
    (void)geste;
    printf("avis : %s\n", chemin);
    InterlockedExchange(&derniere_cause, (LONG)cause);
    InterlockedIncrement(&non_renvoyes);
}

static int64_t servir(uint32_t numero, uint32_t rang, uint64_t position, uint8_t *tampon, uint32_t taille)
{
    InterlockedIncrement(&lectures);
    Sleep((DWORD)lenteur_ms);
    AcquireSRWLockExclusive(&verrou_source);
    int64_t lus = numero == NUMERO && source_inchangee(&source, rang)
                      ? lire_tranche_source(&source, rang, position, tampon, taille) : -1;
    if (lus >= 0)
        suivre_original(numero, rang, source.chemins[rang], source.fichiers[rang].taille,
                        source.fichiers[rang].date_ecriture);
    ReleaseSRWLockExclusive(&verrou_source);
    return lus;
}

static void original_modifie(uint32_t numero, uint32_t rang)
{
    AcquireSRWLockExclusive(&verrou_source);
    relire_source(&source, rang);
    VersionOriginal version = { numero, rang, source.fichiers[rang].taille, source.fichiers[rang].date_ecriture };
    ReleaseSRWLockExclusive(&verrou_source);
    InterlockedIncrement(&avis);
    suivre_version_originale(&version);
}

// Passe par le message, comme sur la liaison
static EtatRenvoi renvoyer(const TrancheModifiee *tranche)
{
    static uint8_t message[TAILLE_ENTETE_TRANCHE_MODIFIEE + TAILLE_MAX_TRANCHE_MODIFIEE];
    TrancheModifiee lue;
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    if (couper_apres == 0) {
        etat = RENVOI_LIAISON_COUPEE;
    } else {
        if (couper_apres > 0)
            InterlockedDecrement(&couper_apres);
        ecrire_entete_tranche_modifiee(tranche, message);
        memcpy(message + TAILLE_ENTETE_TRANCHE_MODIFIEE, tranche->octets, tranche->taille);
        AcquireSRWLockExclusive(&verrou_source);
        if (lire_tranche_modifiee(message, TAILLE_ENTETE_TRANCHE_MODIFIEE + tranche->taille, &lue) &&
            lue.numero_annonce == NUMERO)
            etat = ecrire_tranche_source(&source, &lue);
        ReleaseSRWLockExclusive(&verrou_source);
    }
    if (etat != RENVOI_SUITE) {
        InterlockedExchange(&derniere_issue, etat);
        InterlockedIncrement(&renvois);
    }
    return etat;
}

static int ecrire(const WCHAR *chemin, const WCHAR *mode, const void *octets, size_t taille)
{
    FILE *f = _wfopen(chemin, mode);
    int bon = f && fwrite(octets, 1, taille, f) == taille;
    if (f)
        fclose(f);
    return bon;
}

static int contient(const WCHAR *chemin, const void *octets, size_t taille)
{
    FILE *f = _wfopen(chemin, L"rb");
    char *lu = malloc(taille + 1);
    int juste = f && lu && fread(lu, 1, taille + 1, f) == taille && !memcmp(lu, octets, taille);
    free(lu);
    if (f)
        fclose(f);
    return juste;
}

// Attend le renvoi suivant, puis un peu plus : la remise en place du fichier suit la réponse
static int issue_apres(LONG avant)
{
    for (int i = 0; i < 100 && renvois == avant; i++)
        Sleep(50);
    Sleep(200);
    return renvois == avant + 1 ? derniere_issue : -1;
}

static int meme_date(const WCHAR *a, const WCHAR *b)
{
    WIN32_FILE_ATTRIBUTE_DATA da, db;
    if (!GetFileAttributesExW(a, GetFileExInfoStandard, &da) || !GetFileAttributesExW(b, GetFileExInfoStandard, &db))
        return 0;
    ULARGE_INTEGER x = { .LowPart = da.ftLastWriteTime.dwLowDateTime, .HighPart = da.ftLastWriteTime.dwHighDateTime };
    ULARGE_INTEGER y = { .LowPart = db.ftLastWriteTime.dwLowDateTime, .HighPart = db.ftLastWriteTime.dwHighDateTime };
    return x.QuadPart / 10 == y.QuadPart / 10;
}

// Attend que le fichier ait la date de son original, sans l'ouvrir
static int suit_original(const WCHAR *original, const WCHAR *ici)
{
    for (int i = 0; i < 80 && !meme_date(original, ici); i++)
        Sleep(50);
    return meme_date(original, ici);
}

typedef struct {
    const WCHAR *chemin;
    const char *octets;
    size_t taille;
    int juste;
} LectureEnCours;

static DWORD WINAPI lire_ailleurs(LPVOID parametre)
{
    LectureEnCours *l = parametre;
    l->juste = contient(l->chemin, l->octets, l->taille);
    return 0;
}

static int nombre_provisoires(const WCHAR *dossier)
{
    WCHAR motif[MAX_PATH];
    WIN32_FIND_DATAW d;
    swprintf(motif, MAX_PATH, L"%ls\\~partage_*", dossier);
    HANDLE r = FindFirstFileW(motif, &d);
    int n = 0;
    if (r != INVALID_HANDLE_VALUE) {
        do
            n++;
        while (FindNextFileW(r, &d));
        FindClose(r);
    }
    return n;
}

// Textes de l'icône : 255 caractères au plus dans une notification
static void tester_avis(void)
{
    WCHAR texte[256];
    EtatLiaison e = { .autre = "PORTABLE-BIS", .cause = RENVOI_ORIGINAL_CHANGE,
                      .fichier = "C:\\Users\\moi\\partage\\PORTABLE-BIS\\C\\rep\\été.txt" };
    texte_non_renvoye(&e, 1, texte, 256);
    VERIFIER(!wcscmp(texte, L"« été.txt » n'a pas pu être enregistré sur PORTABLE-BIS. "
                            L"Une copie est conservée sur cet ordinateur. Cliquez pour la voir. "
                            L"Cause : il a été modifié entre-temps."));
    e.cause = RENVOI_LIAISON_COUPEE;
    texte_non_renvoye(&e, 3, texte, 256);
    VERIFIER(!wcscmp(texte, L"Changements non faits sur PORTABLE-BIS : 3. Le dernier, sur « été.txt » : "
                            L"la connexion a été coupée pendant l'envoi."));
    e.geste = GESTE_EFFACER;
    e.cause = RENVOI_CONTENU_INCONNU;
    texte_non_renvoye(&e, 1, texte, 256);
    VERIFIER(!wcscmp(texte, L"« été.txt » n'a pas pu être supprimé de PORTABLE-BIS : "
                            L"ce dossier contient d'autres fichiers."));
    e.geste = GESTE_RENOMMER;
    e.cause = RENVOI_EXISTE_DEJA;
    texte_non_renvoye(&e, 1, texte, 256);
    VERIFIER(!wcscmp(texte, L"« été.txt » n'a pas pu être renommé sur PORTABLE-BIS : "
                            L"un autre fichier porte déjà ce nom."));
    // Nom très long, nom de poste le plus long, cause la plus longue ou inconnue : tronqué, jamais débordé ni vide
    memset(e.fichier, 'n', 250);
    e.fichier[250] = 0;
    memset(e.autre, 'P', TAILLE_AUTRE_POSTE - 1);
    e.cause = RENVOI_IMPOSSIBLE;
    texte[0] = 0;
    texte_non_renvoye(&e, 1000, texte, 256);
    printf("avis le plus long : %zu caractères\n", wcslen(texte));
    VERIFIER(wcslen(texte) > 100);
    e.cause = 99;
    texte_non_renvoye(&e, 1, texte, 256);
    VERIFIER(wcsstr(texte, L"raison inconnue") != NULL);
    // Le plus long des refus de donner, puis une racine
    e.geste = GESTE_DONNER;
    e.cause = DON_REFUSE_SENSIBLE;
    texte[0] = 0;
    texte_non_renvoye(&e, 1, texte, 256);
    printf("refus le plus long : %zu caractères\n", wcslen(texte));
    VERIFIER(wcslen(texte) > 100 && wcsstr(texte, L"à l'intérieur."));
    strcpy_s(e.autre, sizeof e.autre, "PORTABLE-BIS");
    strcpy_s(e.fichier, sizeof e.fichier, "C:\\");
    e.cause = DON_REFUSE_RACINE;
    texte_non_renvoye(&e, 2, texte, 256);
    VERIFIER(!wcscmp(texte, L"Un lecteur entier ne peut pas être copié. "
                            L"Sélectionnez les fichiers à l'intérieur."));
    strcpy_s(e.fichier, sizeof e.fichier, "C:\\Windows");
    e.cause = DON_REFUSE_SENSIBLE;
    texte_non_renvoye(&e, 1, texte, 256);
    VERIFIER(!wcscmp(texte, L"Le dossier « C:\\Windows » est protégé. "
                            L"Sélectionnez les fichiers à l'intérieur."));
    texte_laisses(1, L"C:\\x\\partage\\A", texte, 256);
    VERIFIER(!wcscmp(texte, L"Un fichier n'a pas été copié sur A. Cliquez pour le voir."));
    texte_laisses(3, L"C:\\x\\partage\\A", texte, 256);
    VERIFIER(!wcscmp(texte, L"Fichiers non copiés sur A : 3. Cliquez pour les voir."));
}

int wmain(int nb, WCHAR **arguments)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    setvbuf(stdout, NULL, _IONBF, 0);
    tester_avis();
    WCHAR dossier_laisse[MAX_PATH];
    WCHAR temporaire[MAX_PATH], originaux[MAX_PATH], texte[MAX_PATH], gros[MAX_PATH], annexe[MAX_PATH];
    WCHAR profil[MAX_PATH], racine[MAX_PATH], remplacant[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    GetLongPathNameW(temporaire, temporaire, MAX_PATH);
    swprintf(originaux, MAX_PATH, L"%lsessai_renvoi", temporaire);
    swprintf(texte, MAX_PATH, L"%ls\\été.txt", originaux);
    swprintf(gros, MAX_PATH, L"%ls\\gros.bin", originaux);
    GetEnvironmentVariableW(L"USERPROFILE", profil, MAX_PATH);
    swprintf(racine, MAX_PATH, L"%ls\\partage\\TEST-RENVOI", profil);
    if (!nettoyer_avant_essai(L"renvoi", (const WCHAR *[]){ racine, originaux }, 2) || !CreateDirectoryW(originaux, NULL))
        return 1;
    const int laisses_avant = compter_fichiers_laisses(dossier_laisse);  // d'autres postes
    char *grand = malloc(GRANDE_TAILLE);
    if (!grand)
        return 1;
    memset(grand, 'a', GRANDE_TAILLE);
    VERIFIER(ecrire(texte, L"wb", "original", 8) && ecrire(gros, L"wb", grand, GRANDE_TAILLE));

    // Comme une copie faite dans l'explorateur
    struct {
        DROPFILES entete;
        WCHAR chemins[2 * MAX_PATH + 1];
    } bloc = { { sizeof(DROPFILES), { 0, 0 }, 0, TRUE } };
    wcscpy(bloc.chemins, texte);
    wcscpy(bloc.chemins + wcslen(texte) + 1, gros);
    VERIFIER(lister_fichiers_source((const uint8_t *)&bloc, sizeof bloc, &source) && source.nombre == 2);

    preparer_suivi_originaux(original_modifie);
    annoncer_non_renvoyes(noter_non_renvoye);
    preparer_fichiers_demande(NOM_POSTE, servir, renvoyer);
    uint32_t rangs[] = { 0, 1 };
    size_t occupe;
    WCHAR *poses = poser_fichiers_demande(NUMERO, source.fichiers, rangs, 2, &occupe);
    VERIFIER(poses != NULL);
    if (!poses)
        return 1;
    const WCHAR *texte_ici = poses, *gros_ici = poses + wcslen(poses) + 1;

    if (nb > 1) {
        static WCHAR commande[4 * MAX_PATH];
        swprintf(commande, 4 * MAX_PATH, L"%ls \"%ls\"", arguments[1], texte_ici);
        STARTUPINFOW demarrage = { .cb = sizeof demarrage };
        PROCESS_INFORMATION programme;
        if (CreateProcessW(NULL, commande, NULL, NULL, FALSE, 0, NULL, NULL, &demarrage, &programme)) {
            if (WaitForSingleObject(programme.hProcess, 30000) == WAIT_TIMEOUT)
                TerminateProcess(programme.hProcess, 1);
            CloseHandle(programme.hThread);
            CloseHandle(programme.hProcess);
        }
        Sleep(1000);
        arreter_fichiers_demande();
        char *lu = calloc(1, 4096);
        FILE *final = _wfopen(texte, L"rb");
        if (final && lu && fread(lu, 1, 4095, final))
            printf("%ld renvoi(s), original à la fin :\n%s\n", renvois, lu);
        if (final)
            fclose(final);
        VERIFIER(GetFileAttributesW(racine) == INVALID_FILE_ATTRIBUTES);
        arreter_suivi_originaux();
        liberer_fichiers_source(&source);
        DeleteFileW(texte);
        DeleteFileW(gros);
        RemoveDirectoryW(originaux);
        return echecs != 0;
    }

    VERIFIER(compter_fichiers_laisses(dossier_laisse) == laisses_avant);  // intacts
    // Lire ne renvoie rien
    VERIFIER(contient(texte_ici, "original", 8));
    Sleep(700);
    VERIFIER(renvois == 0);

    // Liaison coupée : ni écrit, ni effacé, ni remplacé, mais lisible. Le gros fichier, jamais lu, ne vient pas pour autant.
    LONG lues = lectures;
    swprintf(remplacant, MAX_PATH, L"%ls.nouveau", texte_ici);
    bloquer_fichiers_demande(1);
    Sleep(300);
    VERIFIER(!ecrire(texte_ici, L"wb", "perdu", 5) && !DeleteFileW(texte_ici));
    VERIFIER(ecrire(remplacant, L"wb", "perdu", 5) && !MoveFileExW(remplacant, texte_ici, MOVEFILE_REPLACE_EXISTING));
    DeleteFileW(remplacant);
    printf("tenus : %ld lecture(s) demandée(s)\n", lectures - lues);
    VERIFIER(lectures == lues);
    VERIFIER(!ecrire(gros_ici, L"r+b", "perdu", 5));
    printf("après l'essai d'écriture : %ld lecture(s) demandée(s)\n", lectures - lues);
    VERIFIER(contient(texte_ici, "original", 8));
    // Un fichier jamais lu se remplit encore, tenu
    VERIFIER(contient(gros_ici, grand, GRANDE_TAILLE));
    bloquer_fichiers_demande(0);
    Sleep(300);
    VERIFIER(renvois == 0 && contient(texte, "original", 8));

    // Ouvert en écriture avant la coupure : tenu dès que le programme le referme
    FILE *avant_coupure = _wfopen(texte_ici, L"r+b");
    bloquer_fichiers_demande(1);
    Sleep(300);
    if (avant_coupure)
        fclose(avant_coupure);
    Sleep(800);
    VERIFIER(avant_coupure && !ecrire(texte_ici, L"wb", "perdu", 5) && renvois == 0);
    bloquer_fichiers_demande(0);
    Sleep(300);

    // Écrit sur place, comme Notepad++
    LONG avant = renvois;
    VERIFIER(ecrire(texte_ici, L"wb", "sur place", 9));
    VERIFIER(issue_apres(avant) == RENVOI_FAIT && contient(texte, "sur place", 9) && meme_date(texte, texte_ici));

    // Remplacé, comme gvim
    avant = renvois;
    VERIFIER(ecrire(remplacant, L"wb", "remplacé", 9) && DeleteFileW(texte_ici) && MoveFileW(remplacant, texte_ici));
    VERIFIER(issue_apres(avant) == RENVOI_FAIT && contient(texte, "remplacé", 9) && meme_date(texte, texte_ici));

    // Encore une fois : le fichier remplacé est toujours suivi
    avant = renvois;
    VERIFIER(ecrire(texte_ici, L"ab", " encore", 7));
    VERIFIER(issue_apres(avant) == RENVOI_FAIT && contient(texte, "remplacé encore", 16));

    // Gros fichier dont un seul octet change
    avant = renvois;
    grand[2000000] = 'b';
    FILE *f = _wfopen(gros_ici, L"r+b");
    VERIFIER(f && !fseek(f, 2000000, SEEK_SET) && fputc('b', f) == 'b');
    if (f)
        fclose(f);
    VERIFIER(issue_apres(avant) == RENVOI_FAIT && contient(gros, grand, GRANDE_TAILLE));

    // Tant que le programme le tient ouvert, rien ne part
    avant = renvois;
    f = _wfopen(texte_ici, L"wb");
    VERIFIER(f != NULL);
    if (f) {
        fputs("début", f);
        fflush(f);
        Sleep(1200);
        VERIFIER(renvois == avant);
        fputs(", fin", f);
        fclose(f);
    }
    VERIFIER(issue_apres(avant) == RENVOI_FAIT && contient(texte, "début, fin", 11));

    // Vidé
    avant = renvois;
    VERIFIER(ecrire(texte_ici, L"wb", "", 0));
    VERIFIER(issue_apres(avant) == RENVOI_FAIT && contient(texte, "", 0));

    // Fichier annexe : pas renvoyé
    avant = renvois;
    swprintf(annexe, MAX_PATH, L"%ls~", texte_ici);
    VERIFIER(ecrire(annexe, L"wb", "annexe", 6));
    Sleep(700);
    VERIFIER(renvois == avant && DeleteFileW(annexe));

    // Liaison coupée au milieu : original intact, et rien ne repart tout seul
    avant = renvois;
    couper_apres = 2;
    char *autre = malloc(GRANDE_TAILLE);
    if (autre) {
        memset(autre, 'c', GRANDE_TAILLE);
        VERIFIER(ecrire(gros_ici, L"wb", autre, GRANDE_TAILLE));
        VERIFIER(issue_apres(avant) == RENVOI_LIAISON_COUPEE && contient(gros, grand, GRANDE_TAILLE));
        couper_apres = -1;
        abandonner_ecriture_source();
        Sleep(700);
        VERIFIER(renvois == avant + 1 && nombre_provisoires(originaux) == 0);
        // Enregistré de nouveau : il part en entier
        VERIFIER(ecrire(gros_ici, L"wb", autre, GRANDE_TAILLE));
        VERIFIER(issue_apres(avant + 1) == RENVOI_FAIT && contient(gros, autre, GRANDE_TAILLE));
    }
    free(autre);

    // Original changé là-bas, sur place puis par remplacement : date et contenu suivent ici, et rien n'est renvoyé
    avant = renvois;
    VERIFIER(contient(texte_ici, "", 0) && ecrire(texte, L"wb", "nouveau", 7) && suit_original(texte, texte_ici));
    VERIFIER(contient(texte_ici, "nouveau", 7));
    WCHAR neuf[MAX_PATH];
    swprintf(neuf, MAX_PATH, L"%ls.neuf", texte);
    VERIFIER(ecrire(neuf, L"wb", "encore nouveau", 14) && MoveFileExW(neuf, texte, MOVEFILE_REPLACE_EXISTING));
    VERIFIER(suit_original(texte, texte_ici) && contient(texte_ici, "encore nouveau", 14));
    Sleep(700);
    VERIFIER(renvois == avant);
    // Un programme d'ici le lit : la date suit une fois qu'il l'a refermé, s'il ne la laisse pas changer avant
    FILE *lecteur = _wfopen(texte_ici, L"rb");
    VERIFIER(lecteur && ecrire(texte, L"wb", "pendant la lecture", 18));
    Sleep(2500);
    printf("tenu en lecture : date %s\n", meme_date(texte, texte_ici) ? "suivie" : "pas encore suivie");
    if (lecteur)
        fclose(lecteur);
    VERIFIER(suit_original(texte, texte_ici) && contient(texte_ici, "pendant la lecture", 18));
    // Pendant une coupure, il est tenu ; la date suit à la reprise
    bloquer_fichiers_demande(1);
    Sleep(300);
    VERIFIER(ecrire(texte, L"wb", "pendant la coupure", 18));
    Sleep(2500);
    VERIFIER(!meme_date(texte, texte_ici));
    bloquer_fichiers_demande(0);
    VERIFIER(suit_original(texte, texte_ici) && contient(texte_ici, "pendant la coupure", 18));
    // Rien n'a changé : redire ne dérange rien
    LONG avis_avant = avis, lues_avant = lectures;
    redire_originaux();
    Sleep(1500);
    VERIFIER(avis > avis_avant && contient(texte_ici, "pendant la coupure", 18) && lectures == lues_avant);
    // Coupure pendant une lecture : l'arrivée d'un avis n'attend pas, sinon plus rien n'arriverait de l'autre poste
    VERIFIER(ecrire(gros, L"wb", grand, GRANDE_TAILLE) && suit_original(gros, gros_ici));
    LectureEnCours en_cours = { gros_ici, grand, GRANDE_TAILLE, 0 };
    lenteur_ms = 3000;
    HANDLE lecture = CreateThread(NULL, 0, lire_ailleurs, &en_cours, 0, NULL);
    Sleep(400);
    bloquer_fichiers_demande(1);
    Sleep(300);
    ULONGLONG debut = GetTickCount64();
    VersionOriginal inconnue = { NUMERO, 99, 1, 1 };
    suivre_version_originale(&inconnue);
    ULONGLONG attente = GetTickCount64() - debut;
    printf("avis reçu pendant une lecture et une coupure : %llu ms\n", attente);
    VERIFIER(attente < 200);
    VERIFIER(!ecrire(texte_ici, L"wb", "perdu", 5));
    if (lecture) {
        WaitForSingleObject(lecture, INFINITE);
        CloseHandle(lecture);
    }
    lenteur_ms = 0;
    VERIFIER(en_cours.juste);
    bloquer_fichiers_demande(0);
    Sleep(300);

    // Et l'enregistrement d'ici est accepté, sur la version suivie
    avant = renvois;
    VERIFIER(ecrire(texte_ici, L"wb", "accepté", 8) && issue_apres(avant) == RENVOI_FAIT && contient(texte, "accepté", 8));

    // Original changé entre-temps : ni l'un ni l'autre n'est écrasé
    avant = renvois;
    VERIFIER(ecrire(texte, L"wb", "changé là-bas", 15) && ecrire(texte_ici, L"wb", "changé ici", 11));
    VERIFIER(issue_apres(avant) == RENVOI_ORIGINAL_CHANGE && contient(texte, "changé là-bas", 15) &&
             contient(texte_ici, "changé ici", 11));
    VERIFIER(non_renvoyes == 2 && derniere_cause == RENVOI_ORIGINAL_CHANGE);  // avec celui de la liaison coupée
    // Même une fois le changement annoncé : la version d'ici ne vient pas de celle-là
    Sleep(2500);
    avant = renvois;
    VERIFIER(contient(texte_ici, "changé ici", 11) && ecrire(texte_ici, L"wb", "changé ici", 11));
    VERIFIER(issue_apres(avant) == RENVOI_ORIGINAL_CHANGE && contient(texte, "changé là-bas", 15));

    // Original en lecture seule, puis tenu par un programme de son poste : refusé et signalé, rien n'est perdu ni ici ni
    // là-bas. Enregistré de nouveau une fois l'obstacle levé : accepté.
    for (int cas = 0; cas < 2; cas++) {
        HANDLE teneur = NULL;
        const LONG signales = non_renvoyes;
        VERIFIER(ecrire(gros, L"wb", "avant", 5) && suit_original(gros, gros_ici));
        if (cas == 0)
            SetFileAttributesW(gros, FILE_ATTRIBUTE_READONLY);
        else
            teneur = CreateFileW(gros, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        avant = renvois;
        VERIFIER(ecrire(gros_ici, L"wb", "empêché", 9) && issue_apres(avant) == RENVOI_IMPOSSIBLE);
        VERIFIER(contient(gros, "avant", 5) && contient(gros_ici, "empêché", 9) && nombre_provisoires(originaux) == 0);
        VERIFIER(non_renvoyes == signales + 1 && derniere_cause == RENVOI_IMPOSSIBLE);
        if (cas == 0) {
            VERIFIER(GetFileAttributesW(gros) & FILE_ATTRIBUTE_READONLY);
            SetFileAttributesW(gros, FILE_ATTRIBUTE_NORMAL);
        } else if (teneur != INVALID_HANDLE_VALUE) {
            CloseHandle(teneur);
        }
        avant = renvois;
        VERIFIER(ecrire(gros_ici, L"wb", "permis", 6) && issue_apres(avant) == RENVOI_FAIT && contient(gros, "permis", 6));
    }

    // Enregistré juste avant la fin : renvoyé quand même. L'intact disparaît, le refusé reste.
    avant = renvois;
    VERIFIER(ecrire(gros_ici, L"wb", "dernier", 7));
    arreter_fichiers_demande();
    VERIFIER(renvois == avant + 1 && contient(gros, "dernier", 7));
    VERIFIER(GetFileAttributesW(gros_ici) == INVALID_FILE_ATTRIBUTES && contient(texte_ici, "changé ici", 11));

    VERIFIER(compter_fichiers_laisses(dossier_laisse) == laisses_avant + 1);
    // Le dossier déclaré s'efface au passage suivant, une fois vide
    DeleteFileW(texte_ici);
    VERIFIER(compter_fichiers_laisses(dossier_laisse) == laisses_avant);
    preparer_fichiers_demande(NOM_POSTE, servir, renvoyer);
    arreter_fichiers_demande();
    VERIFIER(GetFileAttributesW(racine) == INVALID_FILE_ATTRIBUTES);
    VERIFIER(nombre_provisoires(originaux) == 0);
    arreter_suivi_originaux();
    liberer_fichiers_source(&source);
    DeleteFileW(texte);
    DeleteFileW(gros);
    VERIFIER(RemoveDirectoryW(originaux));
    free(poses);
    free(grand);
    printf("%s, %ld renvoi(s)\n", echecs ? "DES ÉCHECS" : "Tout est bon", renvois);
    return echecs != 0;
}
