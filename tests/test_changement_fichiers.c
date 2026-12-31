// Fichiers et dossiers de l'autre poste renommés, déplacés ou effacés ici, sur un seul poste : seule la liaison est
// remplacée par des appels directs. Les originaux effacés vont dans la vraie corbeille, d'où l'essai les retire.
// Originaux dans %TEMP%\essai_changement, dossier à la demande %USERPROFILE%\partage\TEST-CHANGEMENT, effacés à la fin,
// et au départ si un essai interrompu les a laissés, corbeille comprise.
// Utilisation : test_changement_fichiers [sans] [groupe]
//     sans : sans les demandes de renommage et d'effacement ; l'essai doit échouer
//     groupe : un seul de renommages, obstacles, effacements, sorties, remplacements, refus, coupures
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <shlobj.h>

#include <locale.h>

#include "changement_source.h"
#include "corbeille_essai.h"
#include "essai_fichiers.h"
#include "menage_essai.h"

#define NOM_POSTE "TEST-CHANGEMENT"
#define AVANT_EFFACEMENT_MS 1000  // l'original doit y être encore
#define ATTENTE_EFFACEMENT_MS 6000

static WCHAR originaux[MAX_PATH], dehors[MAX_PATH];
static volatile LONG deplacements, effacements, perdre_changement;

static ListesDonnees donnees(void)
{
    static FichiersSource *listes[] = { &source };
    return (ListesDonnees){ listes, 1 };
}

static EtatRenvoi deplacer(const ElementDeplace *element)
{
    uint8_t message[TAILLE_MAX_ELEMENT_DEPLACE];
    ElementDeplace lu;
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    if (coupee)
        return RENVOI_LIAISON_COUPEE;
    InterlockedIncrement(&deplacements);
    size_t taille = ecrire_element_deplace(element, message);
    AcquireSRWLockExclusive(&verrou_source);
    if (lire_element_deplace(message, taille, &lu) && lu.numero_annonce == NUMERO)
        etat = deplacer_element_source(&lu, &source, lu.numero_dossier == NUMERO ? &source : NULL, donnees());
    ReleaseSRWLockExclusive(&verrou_source);
    return InterlockedExchange(&perdre_changement, 0) ? RENVOI_LIAISON_COUPEE : etat;
}

static EtatRenvoi effacer(const ElementEfface *element)
{
    uint8_t message[TAILLE_ELEMENT_EFFACE];
    ElementEfface lu;
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    if (coupee)
        return RENVOI_LIAISON_COUPEE;
    InterlockedIncrement(&effacements);
    ecrire_element_efface(element, message);
    AcquireSRWLockExclusive(&verrou_source);
    if (lire_element_efface(message, sizeof message, &lu) && lu.numero_annonce == NUMERO)
        etat = effacer_element_source(&lu, &source, donnees());
    ReleaseSRWLockExclusive(&verrou_source);
    return InterlockedExchange(&perdre_changement, 0) ? RENVOI_LIAISON_COUPEE : etat;
}

static int disparait(const WCHAR *chemin)
{
    for (int i = 0; i < ATTENTE_EFFACEMENT_MS / 50 && existe(chemin); i++)
        Sleep(50);
    return !existe(chemin);
}

// Renomme ou déplace ici ; ecraser : à la place d'un autre
static int renommer(const WCHAR *ancien, const WCHAR *nouveau, int ecraser)
{
    WCHAR de[MAX_PATH];
    viser(ancien);
    wcscpy(de, ici);
    viser(nouveau);
    // Le partage tient le fichier jusqu'à la fin de son envoi, un peu après l'arrivée du contenu là-bas
    for (int i = 0; i < ATTENTE_MS / 50; i++) {
        if (MoveFileExW(de, ici, ecraser ? MOVEFILE_REPLACE_EXISTING : 0))
            return 1;
        // ERROR_ACCESS_DENIED : un fichier du dossier est tenu
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED)
            return 0;
        Sleep(50);
    }
    return 0;
}

static int est_la(const WCHAR *relatif)
{
    viser(relatif);
    return existe(la);
}

static int arrive_la(const WCHAR *relatif, const char *texte)
{
    viser(relatif);
    return arrive(la, texte, strlen(texte));
}

static int ecrire_ici(const WCHAR *relatif, const char *texte)
{
    viser(relatif);
    return ecrire(ici, texte, strlen(texte));
}

static int effacer_ici(const WCHAR *relatif)
{
    viser(relatif);
    return DeleteFileW(ici);
}

static int part_la(const WCHAR *relatif)
{
    viser(relatif);
    return disparait(la);
}

static int intact(const WCHAR *relatif)
{
    viser(relatif);
    return devient_intact(ici);
}

static int jetes(const WCHAR *relatif)
{
    viser(relatif);
    return compter_corbeille(la, 0, 0);
}

// Ce qui peut gêner un renommage là-bas, un court moment
static void tester_obstacles(void)
{
    const LONG avis = non_renvoyes, avant = deplacements;
    // Un antivirus tient l'original
    viser(L"tenu.txt");
    HANDLE h = CreateFileW(la, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    VERIFIER(h != INVALID_HANDLE_VALUE && renommer(L"tenu.txt", L"tenu un instant.txt", 0));
    for (int i = 0; i < ATTENTE_MS / 10 && deplacements == avant; i++)
        Sleep(10);
    Sleep(150);
    CloseHandle(h);
    VERIFIER(arrive_la(L"tenu un instant.txt", "contenu tenu") && !est_la(L"tenu.txt"));
    VERIFIER(renommer(L"tenu un instant.txt", L"tenu.txt", 0) && arrive_la(L"tenu.txt", "contenu tenu"));
    // Un envoi vient d'être interrompu dans le dossier renommé
    char *gros = malloc(3 * TAILLE_MAX_TRANCHE_MODIFIEE);
    if (!gros)
        return;
    memset(gros, 'g', 3 * TAILLE_MAX_TRANCHE_MODIFIEE);
    InterlockedExchange(&interrompre, 1);
    viser(L"D9\\long.bin");
    VERIFIER(ecrire(ici, gros, 3 * TAILLE_MAX_TRANCHE_MODIFIEE));
    for (int i = 0; i < ATTENTE_MS / 10 && interrompre; i++)
        Sleep(10);
    VERIFIER(!interrompre && renommer(L"D9", L"E9", 0));
    viser(L"E9\\long.bin");
    VERIFIER(arrive(la, gros, 3 * TAILLE_MAX_TRANCHE_MODIFIEE) && !est_la(L"D9") && non_renvoyes == avis);
    free(gros);
}

static void tester_renommages(void)
{
    const LONG lectures_avant = lectures;
    // Jamais lu : le contenu ne fait pas l'aller et retour
    VERIFIER(renommer(L"a.txt", L"a2.txt", 0) && arrive_la(L"a2.txt", "contenu a") && !est_la(L"a.txt") &&
             intact(L"a2.txt"));
    VERIFIER(lectures == lectures_avant);
    // Toujours suivi sous son nouveau nom
    VERIFIER(ecrire_ici(L"a2.txt", "changé") && arrive_la(L"a2.txt", "changé") && !est_la(L"a.txt"));
    // Seules les majuscules changent
    VERIFIER(renommer(L"a2.txt", L"A2.TXT", 0));
    WIN32_FIND_DATAW d = { 0 };
    viser(L"a2.txt");
    for (int i = 0; i < ATTENTE_MS / 50 && wcscmp(d.cFileName, L"A2.TXT"); i++) {
        HANDLE r = FindFirstFileW(la, &d);
        if (r != INVALID_HANDLE_VALUE)
            FindClose(r);
        Sleep(50);
    }
    VERIFIER(!wcscmp(d.cFileName, L"A2.TXT"));
    // Modifié juste avant d'être renommé
    VERIFIER(ecrire_ici(L"b.txt", "b modifié") && renommer(L"b.txt", L"b2.txt", 0));
    VERIFIER(arrive_la(L"b2.txt", "b modifié") && !est_la(L"b.txt") && intact(L"b2.txt"));
    // Donné seul, hors de tout dossier donné
    VERIFIER(renommer(L"..\\seul.txt", L"..\\seul renommé.txt", 0) && arrive_la(L"..\\seul renommé.txt", "seul"));
    VERIFIER(!est_la(L"..\\seul.txt"));

    // Vers un autre dossier, puis vers un dossier créé à l'instant
    VERIFIER(renommer(L"D1\\x.txt", L"D2\\x déplacé.txt", 0) && arrive_la(L"D2\\x déplacé.txt", "contenu x"));
    VERIFIER(!est_la(L"D1\\x.txt"));
    viser(L"neuf");
    VERIFIER(CreateDirectoryW(ici, NULL));
    viser(L"neuf\\dessous");
    VERIFIER(CreateDirectoryW(ici, NULL) && renommer(L"D2\\x déplacé.txt", L"neuf\\dessous\\x.txt", 0));
    VERIFIER(arrive_la(L"neuf\\dessous\\x.txt", "contenu x") && !est_la(L"D2\\x déplacé.txt"));

    // Dossier : ce qu'il contient suit, et reste suivi
    VERIFIER(renommer(L"D1", L"E1", 0) && arrive_la(L"E1\\sous\\z.txt", "contenu z") && !est_la(L"D1"));
    VERIFIER(ecrire_ici(L"E1\\sous\\z.txt", "z changé") && arrive_la(L"E1\\sous\\z.txt", "z changé"));
    // Renommé juste après une modification et un ajout dans ce dossier
    VERIFIER(ecrire_ici(L"E1\\y.txt", "y changé") && ecrire_ici(L"E1\\ajouté.txt", "ajouté") &&
             renommer(L"E1", L"F1", 0));
    VERIFIER(arrive_la(L"F1\\y.txt", "y changé") && arrive_la(L"F1\\ajouté.txt", "ajouté") && !est_la(L"E1"));
    // Comme dans l'Explorateur : le dossier est créé, puis reçoit son nom
    viser(L"Nouveau dossier");
    VERIFIER(CreateDirectoryW(ici, NULL) && dossier_arrive(la) && renommer(L"Nouveau dossier", L"Photos", 0));
    viser(L"Photos");
    VERIFIER(dossier_arrive(la) && !est_la(L"Nouveau dossier"));
    VERIFIER(compter_corbeille(originaux, 1, 0) == 0);
}

static void tester_effacements(void)
{
    // Fichier et dossier, sans avoir été lus ; un seul élément à la corbeille par geste
    VERIFIER(effacer_ici(L"efface.txt"));
    viser(L"D3");
    vider_arbre(ici);
    VERIFIER(RemoveDirectoryW(ici));
    // Un éditeur recrée le fichier un peu plus tard, ou l'écarte avant de l'écrire : rien à la corbeille
    VERIFIER(effacer_ici(L"recréé.txt"));
    VERIFIER(renommer(L"écarté.txt", L"écarté.txt~", 0));
    Sleep(AVANT_EFFACEMENT_MS);
    VERIFIER(est_la(L"efface.txt") && est_la(L"D3\\sous\\k.txt"));
    VERIFIER(ecrire_ici(L"recréé.txt", "recréé") && ecrire_ici(L"écarté.txt", "réécrit") &&
             effacer_ici(L"écarté.txt~"));
    VERIFIER(part_la(L"efface.txt") && part_la(L"D3") && jetes(L"efface.txt") == 1 && jetes(L"D3") == 1);
    viser(L"D3");
    VERIFIER(compter_corbeille(la, 1, 0) == 1);
    VERIFIER(arrive_la(L"recréé.txt", "recréé") && arrive_la(L"écarté.txt", "réécrit") && !est_la(L"écarté.txt~"));
    VERIFIER(jetes(L"recréé.txt") == 0 && jetes(L"écarté.txt") == 0);
    // Recréés après leur effacement là-bas
    VERIFIER(ecrire_ici(L"efface.txt", "de retour") && arrive_la(L"efface.txt", "de retour") && intact(L"efface.txt"));
    viser(L"D3");
    VERIFIER(CreateDirectoryW(ici, NULL) && ecrire_ici(L"D3\\j.txt", "j de retour") &&
             arrive_la(L"D3\\j.txt", "j de retour"));
}

// Déplacés ailleurs sur ce poste : ils y ont leur contenu avant que l'original parte à la corbeille
static void tester_sorties(void)
{
    WCHAR fichier[MAX_PATH], dossier[MAX_PATH], dedans[MAX_PATH];
    swprintf(fichier, MAX_PATH, L"%ls\\sorti.txt", dehors);
    swprintf(dossier, MAX_PATH, L"%ls\\D4", dehors);
    swprintf(dedans, MAX_PATH, L"%ls\\D4\\dedans.txt", dehors);
    viser(L"sorti.txt");
    VERIFIER(MoveFileExW(ici, fichier, 0) && disparait(la) && jetes(L"sorti.txt") == 1);
    viser(L"D4");
    VERIFIER(MoveFileExW(ici, dossier, 0) && disparait(la) && jetes(L"D4") == 1);
    const LONG lectures_avant = lectures;
    VERIFIER(contient(fichier, "contenu sorti", 13) && contient(dedans, "contenu dedans", 14) &&
             lectures == lectures_avant);
    VERIFIER(!(GetFileAttributesW(fichier) & FILE_ATTRIBUTE_REPARSE_POINT));

    // Un élément quitte un dossier, qui est effacé aussitôt : lui reste
    VERIFIER(renommer(L"D5\\gardé.txt", L"gardé.txt", 0));
    viser(L"D5");
    vider_arbre(ici);
    VERIFIER(RemoveDirectoryW(ici) && arrive_la(L"gardé.txt", "contenu gardé") && part_la(L"D5") &&
             est_la(L"gardé.txt"));
}

static void tester_remplacements(void)
{
    // Jamais lu, posé sur un autre
    VERIFIER(renommer(L"p.txt", L"q.txt", 1) && arrive_la(L"q.txt", "contenu p") && part_la(L"p.txt") &&
             intact(L"q.txt"));
    // Provisoire déjà parti là-bas, puis renommé sur le vrai
    VERIFIER(ecrire_ici(L"q.txt.enregistrement", "enregistré") && arrive_la(L"q.txt.enregistrement", "enregistré"));
    VERIFIER(renommer(L"q.txt.enregistrement", L"q.txt", 1) && arrive_la(L"q.txt", "enregistré"));
    VERIFIER(part_la(L"q.txt.enregistrement") && intact(L"q.txt"));
    // Une copie de sauvegarde, jamais lue, garde le contenu d'avant
    VERIFIER(renommer(L"r.txt", L"r.bak", 0) && ecrire_ici(L"r.txt", "nouveau r"));
    VERIFIER(arrive_la(L"r.txt", "nouveau r") && arrive_la(L"r.bak", "contenu r"));
    // Deux fichiers de même taille échangent leurs noms sans avoir été lus
    VERIFIER(renommer(L"s.txt", L"échange", 0) && renommer(L"t.txt", L"s.txt", 0) && renommer(L"échange", L"t.txt", 0));
    VERIFIER(arrive_la(L"s.txt", "contenu t") && arrive_la(L"t.txt", "contenu s") && !est_la(L"échange"));
    // Dossier à la place d'un autre, effacé à l'instant
    viser(L"D7");
    vider_arbre(ici);
    VERIFIER(RemoveDirectoryW(ici) && renommer(L"D6", L"D7", 0));
    VERIFIER(arrive_la(L"D7\\six.txt", "contenu six") && part_la(L"D6") && !est_la(L"D7\\sept.txt"));
}

static void tester_refus(void)
{
    // Nom déjà pris là-bas : chacun garde le sien
    viser(L"pris.txt");
    LONG avis = non_renvoyes;
    VERIFIER(ecrire(la, "de là-bas", 10) && renommer(L"u.txt", L"pris.txt", 0) && attendre_avis(avis));
    VERIFIER(derniere_cause == RENVOI_EXISTE_DEJA && dernier_geste == GESTE_RENOMMER);
    VERIFIER(est_la(L"u.txt") && contient(la, "contenu u", 9));
    viser(L"pris.txt");
    VERIFIER(contient(la, "de là-bas", 10) && contient(ici, "contenu u", 9));
    // Changé là-bas depuis : pas effacé
    avis = non_renvoyes;
    viser(L"v.txt");
    VERIFIER(DeleteFileW(ici) && ecrire(la, "v a changé", 11) && attendre_avis(avis));
    VERIFIER(derniere_cause == RENVOI_ORIGINAL_CHANGE && dernier_geste == GESTE_EFFACER &&
             contient(la, "v a changé", 11));
    // Dossier où un fichier inconnu d'ici est apparu : il reste en entier
    avis = non_renvoyes;
    viser(L"D8\\inconnu.txt");
    VERIFIER(ecrire(la, "inconnu", 7));
    viser(L"D8");
    vider_arbre(ici);
    VERIFIER(RemoveDirectoryW(ici) && attendre_avis(avis) && derniere_cause == RENVOI_CONTENU_INCONNU);
    VERIFIER(est_la(L"D8\\inconnu.txt") && est_la(L"D8\\huit.txt"));
    // Ces refus sont dits une seule fois
    Sleep(SILENCE_MS);
    VERIFIER(non_renvoyes == avis + 1);
    // Le fichier renommé ici seulement ne part que modifié
    avis = non_renvoyes;
    VERIFIER(ecrire_ici(L"pris.txt", "modifié ici") && attendre_avis(avis) && dernier_geste == GESTE_ENREGISTRER);
    viser(L"pris.txt");
    VERIFIER(derniere_cause == RENVOI_EXISTE_DEJA && contient(la, "de là-bas", 10));
}

static void tester_coupures(void)
{
    const LONG avis = non_renvoyes;
    // Fait là-bas, mais la réponse se perd
    InterlockedExchange(&perdre_changement, 1);
    VERIFIER(renommer(L"w.txt", L"w2.txt", 0) && arrive_la(L"w2.txt", "contenu w") && intact(L"w2.txt"));
    Sleep(2500);
    VERIFIER(intact(L"w2.txt") && ecrire_ici(L"w2.txt", "w suivi") && arrive_la(L"w2.txt", "w suivi"));
    InterlockedExchange(&perdre_changement, 1);
    VERIFIER(effacer_ici(L"w2.txt") && part_la(L"w2.txt") && jetes(L"w2.txt") == 1);
    // Pendant la coupure : les fichiers sont tenus, un dossier vide se renomme et le reste attend la reprise
    InterlockedExchange(&coupee, 1);
    bloquer_fichiers_demande(1);
    Sleep(500);
    VERIFIER(!effacer_ici(L"tenu.txt") && !renommer(L"tenu.txt", L"tenu2.txt", 0));
    VERIFIER(renommer(L"D2", L"D2 renommé", 0));
    viser(L"vide");
    VERIFIER(RemoveDirectoryW(ici));
    Sleep(3000);
    VERIFIER(est_la(L"D2") && est_la(L"vide"));
    InterlockedExchange(&coupee, 0);
    bloquer_fichiers_demande(0);
    viser(L"D2 renommé");
    VERIFIER(dossier_arrive(la) && !est_la(L"D2") && part_la(L"vide") && non_renvoyes == avis);
}

// Les mêmes fichiers donnés une nouvelle fois : les remplacer ici n'efface rien là-bas
static void tester_nouvelle_pose(const uint32_t *rangs)
{
    size_t occupe;
    const LONG avant = effacements;
    AcquireSRWLockExclusive(&verrou_source);
    // La liste a suivi : son premier élément n'a pas bougé, et le dossier s'y trouve toujours
    WCHAR *poses = poser_fichiers_demande(NUMERO, source.fichiers, rangs, 2, &occupe);
    ReleaseSRWLockExclusive(&verrou_source);
    VERIFIER(poses != NULL);
    free(poses);
    Sleep(3000);
    VERIFIER(effacements == avant && est_la(L"tenu.txt"));
}

static int preparer(void)
{
    static const struct {
        const WCHAR *nom;
        const char *contenu;  // NULL : dossier
    } ELEMENTS[] = {
        { L"a.txt", "contenu a" },
        { L"b.txt", "contenu b" },
        { L"D1", NULL },
        { L"D1\\x.txt", "contenu x" },
        { L"D1\\y.txt", "contenu y" },
        { L"D1\\sous", NULL },
        { L"D1\\sous\\z.txt", "contenu z" },
        { L"D2", NULL },
        { L"efface.txt", "à effacer" },
        { L"recréé.txt", "ancien" },
        { L"écarté.txt", "ancien" },
        { L"D3", NULL },
        { L"D3\\j.txt", "contenu j" },
        { L"D3\\sous", NULL },
        { L"D3\\sous\\k.txt", "contenu k" },
        { L"sorti.txt", "contenu sorti" },
        { L"D4", NULL },
        { L"D4\\dedans.txt", "contenu dedans" },
        { L"D5", NULL },
        { L"D5\\gardé.txt", "contenu gardé" },
        { L"D5\\autre.txt", "contenu autre" },
        { L"p.txt", "contenu p" },
        { L"q.txt", "contenu q" },
        { L"r.txt", "contenu r" },
        { L"s.txt", "contenu s" },
        { L"t.txt", "contenu t" },
        { L"D6", NULL },
        { L"D6\\six.txt", "contenu six" },
        { L"D7", NULL },
        { L"D7\\sept.txt", "contenu sept" },
        { L"u.txt", "contenu u" },
        { L"v.txt", "contenu v" },
        { L"D8", NULL },
        { L"D8\\huit.txt", "contenu huit" },
        { L"w.txt", "contenu w" },
        { L"tenu.txt", "contenu tenu" },
        { L"vide", NULL },
        { L"D9", NULL }, { L"ménage.txt", "contenu ménage" },
        { L"dernier.txt", "contenu dernier" },
        { L"..\\seul.txt", "seul" },
    };
    int bon = CreateDirectoryW(base_la, NULL);
    for (int i = 0; i < _countof(ELEMENTS) && bon; i++) {
        viser(ELEMENTS[i].nom);
        bon = ELEMENTS[i].contenu ? ecrire(la, ELEMENTS[i].contenu, strlen(ELEMENTS[i].contenu))
                                  : CreateDirectoryW(la, NULL);
    }
    return bon;
}

int main(int argc, char **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    setlocale(LC_ALL, ".UTF8");
    setvbuf(stdout, NULL, _IONBF, 0);
    const int sans = argc > 1 && !strcmp(argv[1], "sans");
    const char *seul_groupe = argc > 1 + sans ? argv[1 + sans] : NULL;
    WCHAR temporaire[MAX_PATH], racine[MAX_PATH], seul[MAX_PATH], chemin[MAX_PATH], profil[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    GetLongPathNameW(temporaire, temporaire, MAX_PATH);
    swprintf(originaux, MAX_PATH, L"%lsessai_changement", temporaire);
    swprintf(dehors, MAX_PATH, L"%lsessai_changement_dehors", temporaire);
    swprintf(base_la, MAX_PATH, L"%ls\\donné", originaux);
    swprintf(seul, MAX_PATH, L"%ls\\seul.txt", originaux);
    GetEnvironmentVariableW(L"USERPROFILE", profil, MAX_PATH);
    swprintf(racine, MAX_PATH, L"%ls\\partage\\TEST-CHANGEMENT", profil);
    if (!nettoyer_avant_essai(L"changement", (const WCHAR *[]){ racine, originaux, dehors }, 3))
        return 1;
    compter_corbeille(originaux, 1, 1);
    if (compter_corbeille(originaux, 1, 0) || !CreateDirectoryW(originaux, NULL) || !CreateDirectoryW(dehors, NULL)) {
        printf("Corbeille de %ls impossible à vider, ou dossiers impossibles à créer : rien fait\n", originaux);
        return 1;
    }
    VERIFIER(preparer());
    struct {
        DROPFILES entete;
        WCHAR chemins[2 * MAX_PATH + 1];
    } bloc = { { sizeof(DROPFILES), { 0, 0 }, 0, TRUE } };
    wcscpy(bloc.chemins, base_la);
    wcscpy(bloc.chemins + wcslen(base_la) + 1, seul);
    VERIFIER(lister_fichiers_source((const uint8_t *)&bloc, sizeof bloc, &source) && source.nombre == 42);

    annoncer_non_renvoyes(noter_non_renvoye);
    annoncer_changements(&(ChangementsLaBas){ creer, sans ? NULL : deplacer, sans ? NULL : effacer });
    preparer_fichiers_demande(NOM_POSTE, servir, renvoyer);
    uint32_t rangs[42];
    for (uint32_t i = 0; i < _countof(rangs); i++)
        rangs[i] = i;
    size_t occupe;
    WCHAR *poses = poser_fichiers_demande(NUMERO, source.fichiers, rangs, source.nombre, &occupe);
    VERIFIER(poses != NULL);
    if (poses) {
        static const struct {
            const char *nom;
            void (*jouer)(void);
        } ESSAIS[] = {
            { "renommages", tester_renommages }, { "obstacles", tester_obstacles },
            { "effacements", tester_effacements }, { "sorties", tester_sorties },
            { "remplacements", tester_remplacements }, { "refus", tester_refus }, { "coupures", tester_coupures },
        };
        wcscpy(base_ici, poses);
        // Poser ne change rien là-bas
        Sleep(SILENCE_MS);
        VERIFIER(!demandes && !deplacements && !effacements && !non_renvoyes);
        for (int i = 0; i < _countof(ESSAIS); i++) {
            if (seul_groupe && strcmp(seul_groupe, ESSAIS[i].nom))
                continue;
            const int avant = echecs;
            ULONGLONG debut = GetTickCount64();
            ESSAIS[i].jouer();
            printf("--- %s : %s, %llu ms\n", ESSAIS[i].nom, echecs == avant ? "bon" : "ÉCHEC",
                   GetTickCount64() - debut);
        }
        tester_nouvelle_pose(rangs);
        // Renommé juste avant la fin : fait.
        // Effacé juste avant : rien ne dit qu'il ne va pas revenir, l'original reste.
        VERIFIER(renommer(L"dernier.txt", L"tout dernier.txt", 0) && effacer_ici(L"tenu.txt"));
        arreter_fichiers_demande();
        VERIFIER(arrive_la(L"tout dernier.txt", "contenu dernier") && est_la(L"tenu.txt"));
        viser(L"tout dernier.txt");
        VERIFIER(!existe(ici));
        swprintf(chemin, MAX_PATH, L"%ls\\sorti.txt", dehors);
        VERIFIER(seul_groupe || contient(chemin, "contenu sorti", 13));

        // Ménage dans le dossier du partage, au-dessus de ce qui est donné : l'autre poste n'en sait rien
        vider_arbre(racine);
        preparer_fichiers_demande(NOM_POSTE, servir, renvoyer);
        const LONG avant = effacements;
        free(poses);
        liberer_fichiers_source(&source);
        // Le dossier seulement
        wmemset(bloc.chemins + wcslen(base_la) + 1, 0, MAX_PATH);
        VERIFIER(lister_fichiers_source((const uint8_t *)&bloc, sizeof bloc, &source) && source.nombre > 10);
        poses = poser_fichiers_demande(NUMERO, source.fichiers, rangs, min(source.nombre, _countof(rangs)), &occupe);
        VERIFIER(poses != NULL);
        if (poses) {
            Sleep(500);
            vider_arbre(racine);
            Sleep(3000);
            VERIFIER(!existe(poses) && effacements == avant && existe(base_la));
        }
        arreter_fichiers_demande();
        VERIFIER(!existe(racine));
    }
    abandonner_ecriture_source();
    liberer_fichiers_source(&source);
    compter_corbeille(originaux, 1, 1);
    VERIFIER(compter_corbeille(originaux, 1, 0) == 0);
    vider_arbre(originaux);
    vider_arbre(dehors);
    VERIFIER(RemoveDirectoryW(originaux) && RemoveDirectoryW(dehors));
    free(poses);
    printf("%s, %ld renommage(s) et %ld effacement(s) demandés\n", echecs ? "DES ÉCHECS" : "Tout est bon", deplacements,
           effacements);
    return echecs != 0;
}
