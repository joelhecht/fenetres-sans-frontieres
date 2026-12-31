// Traductions à l'essai (essai_traduction.h)
#include "essai_traduction.h"

#include <shellapi.h>
#include <shlobj.h>

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef struct {
    WCHAR code[TAILLE_CODE_LANGUE];  // vide : place libre
    FILETIME date;
    LARGE_INTEGER taille;
    LangueLue *lue;
    ControleLangue controle;
} Essai;

static Essai essais_lus[MAX_ESSAIS];
static WCHAR dossier[MAX_PATH];  // vide : pas d'essai dans ce programme
#define TAILLE_CHEMIN (MAX_PATH + 16)

int est_un_code(const WCHAR *code)
{
    const size_t lettres = wcsspn(code, L"abcdefghijklmnopqrstuvwxyz");
    const size_t suite = code[lettres] == L'-' ? wcsspn(code + lettres + 1, L"abcdefghijklmnopqrstuvwxyz") : 0;
    // Une place pour la marque
    return lettres >= 2 && lettres <= 3 && suite != 1 && !code[lettres + (suite ? suite + 1 : 0)] &&
           wcslen(code) < TAILLE_CODE_LANGUE - 1;
}

static Essai *place_de_l_essai(const WCHAR *code)
{
    for (int i = 0; i < MAX_ESSAIS; i++) {
        if (!essais_lus[i].code[0])
            wcscpy_s(essais_lus[i].code, TAILLE_CODE_LANGUE, code);
        if (wcscmp(essais_lus[i].code, code) == 0)
            return &essais_lus[i];
    }
    return NULL;
}

// Renvoie 0 si le fichier ne peut pas être lu ; *contenu reste NULL s'il est trop gros
static int lire_fichier(const WCHAR *chemin, char **contenu, Essai *e)
{
    HANDLE f = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           0, NULL);
    FILETIME date = { 0 };
    LARGE_INTEGER taille = { 0 };
    DWORD lus = 0;
    int lu = f != INVALID_HANDLE_VALUE && GetFileTime(f, NULL, NULL, &date) && GetFileSizeEx(f, &taille);
    if (lu && taille.QuadPart <= TAILLE_MAX_ESSAI) {
        *contenu = malloc((size_t)taille.QuadPart + 1);
        lu = *contenu && ReadFile(f, *contenu, (DWORD)taille.QuadPart, &lus, NULL) && lus == taille.QuadPart;
    }
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    if (lu) {
        e->date = date;
        e->taille = taille;
    } else {
        free(*contenu);
        *contenu = NULL;
    }
    return lu;
}

// Les textes de la lecture précédente ne sont pas libérés : une fenêtre peut encore s'en servir
static void relire_essai(Essai *e, const WCHAR *chemin, const Langue *reference)
{
    char *contenu = NULL;
    // Un éditeur peut tenir le fichier pendant qu'il l'enregistre : la lecture précédente sert encore
    if (!lire_fichier(chemin, &contenu, e) && e->lue)
        return;
    LangueLue *lue = calloc(1, sizeof *lue);
    if (!lue) {
        free(contenu);
        return;
    }
    const size_t taille = contenu ? (size_t)e->taille.QuadPart : 0;
    const int utf16 = taille >= 2 && (memcmp(contenu, "\xFF\xFE", 2) == 0 || memcmp(contenu, "\xFE\xFF", 2) == 0);
    wcscpy_s(lue->code, TAILLE_CODE_LANGUE, e->code);
    lue->lue = 1;
    const int complete = contenu && !utf16 && lire_langue(contenu, taille, &lue->textes);
    controler_langue(&lue->textes, reference, &e->controle);
    if (!complete)
        noter_faute(&e->controle, utf16 ? FAUTE_CODAGE : FAUTE_FICHIER, 0, NULL, 0);
    e->lue = lue;
    free(contenu);
}

static void composer_chemin(const WCHAR *code, WCHAR chemin[TAILLE_CHEMIN])
{
    _snwprintf_s(chemin, TAILLE_CHEMIN, _TRUNCATE, L"%ls\\%ls.txt", dossier, code);
}

static LangueLue *lire_essai(const WCHAR *code, const Langue *reference)
{
    WCHAR chemin[TAILLE_CHEMIN];
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!dossier[0] || !est_un_code(code))
        return NULL;
    composer_chemin(code, chemin);
    if (!GetFileAttributesExW(chemin, GetFileExInfoStandard, &d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return NULL;
    Essai *e = place_de_l_essai(code);
    if (e && (!e->lue || CompareFileTime(&e->date, &d.ftLastWriteTime) != 0 || e->taille.LowPart != d.nFileSizeLow ||
              (DWORD)e->taille.HighPart != d.nFileSizeHigh))
        relire_essai(e, chemin, reference);
    return e ? e->lue : NULL;
}

// Droits obtenus par une demande à l'administrateur. Sans contrôle de compte d'utilisateur, il n'y a qu'un niveau de droits.
static int est_eleve(void)
{
    HANDLE jeton = NULL;
    TOKEN_ELEVATION_TYPE genre = TokenElevationTypeFull;
    DWORD taille;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &jeton)) {
        if (!GetTokenInformation(jeton, TokenElevationType, &genre, sizeof genre, &taille))
            genre = TokenElevationTypeFull;
        CloseHandle(jeton);
    }
    return genre == TokenElevationTypeFull;
}

void fixer_dossier_des_essais(const WCHAR *choisi)
{
    wcsncpy_s(dossier, _countof(dossier), choisi, _TRUNCATE);
    lire_les_essais_avec(lire_essai);
}

void admettre_les_essais(void)
{
    WCHAR *documents = NULL, choisi[MAX_PATH];
    if (!est_eleve() && SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Documents, 0, NULL, &documents)) &&
        _snwprintf_s(choisi, _countof(choisi), _TRUNCATE, L"%ls\\" NOM_LOGICIEL L"\\i18n", documents) > 0)
        fixer_dossier_des_essais(choisi);
    CoTaskMemFree(documents);
}

int lister_essais(LangueOfferte essais[MAX_ESSAIS])
{
    WCHAR motif[MAX_PATH + 16];
    WIN32_FIND_DATAW d;
    int nombre = 0;
    _snwprintf_s(motif, _countof(motif), _TRUNCATE, L"%ls\\*.txt", dossier);
    HANDLE recherche = dossier[0] ? FindFirstFileW(motif, &d) : INVALID_HANDLE_VALUE;
    if (recherche == INVALID_HANDLE_VALUE)
        return 0;
    do {
        WCHAR *point = wcsrchr(d.cFileName, L'.');
        if (point)
            *point = 0;
        _wcslwr_s(d.cFileName, _countof(d.cFileName));
        const LangueLue *lue = lire_essai(d.cFileName, langue_de_reference());
        if (!lue)
            continue;
        const int rang = chercher_nom(&lue->textes, "language");
        const WCHAR *nom = rang >= 0 ? lue->textes.textes[rang].texte : L"";
        _snwprintf_s(essais[nombre].code, TAILLE_CODE_LANGUE, _TRUNCATE, L"%lc%ls", MARQUE_ESSAI, lue->code);
        essais[nombre++].nom = nom[0] ? nom : lue->code;
    } while (nombre < MAX_ESSAIS && FindNextFileW(recherche, &d));
    FindClose(recherche);
    return nombre;
}

const ControleLangue *controle_de_l_essai(const WCHAR *code)
{
    code += code[0] == MARQUE_ESSAI;
    return lire_essai(code, langue_de_reference()) ? &place_de_l_essai(code)->controle : NULL;
}

void ouvrir_dossier_des_essais(HWND proprietaire)
{
    if (dossier[0])
        ShellExecuteW(proprietaire, L"open", dossier, NULL, NULL, SW_SHOWNORMAL);
}

// --- Commencer une traduction

int est_nouvelle(const WCHAR *code)
{
    size_t taille;
    return !contenu_inclus(code, &taille) && !lire_essai(code, langue_de_reference());
}

int essais_admis(void)
{
    return dossier[0] != 0;
}

int lister_langues_a_ajouter(LangueOfferte langues[MAX_A_AJOUTER])
{
    // Écrites de gauche à droite : les fenêtres ne savent pas se retourner pour l'arabe ou l'hébreu
    static const WCHAR *const CODES[] = { L"be", L"bs",    L"ca", L"cy", L"eo", L"eu", L"gl", L"id",    L"is",
                                          L"ja", L"ko",    L"lb", L"mk", L"ms", L"nb", L"nn",    L"pt-br",
                                          L"ru", L"sq",    L"sr", L"tr", L"uk", L"vi", L"zh-cn", L"zh-tw" };
    static WCHAR noms[_countof(CODES)][80];
    int nombre = 0;
    for (int i = 0; i < _countof(CODES); i++) {
        // Pour une langue d'un seul pays, son nom sans ce pays
        const LCTYPE genre = wcschr(CODES[i], L'-') ? LOCALE_SNATIVEDISPLAYNAME : LOCALE_SNATIVELANGUAGENAME;
        if (!est_nouvelle(CODES[i]) || !GetLocaleInfoEx(CODES[i], genre, noms[i], _countof(noms[i])))
            continue;
        // « norsk bokmål » : la majuscule des autres noms de la liste
        CharUpperBuffW(noms[i], 1);
        wcscpy_s(langues[nombre].code, TAILLE_CODE_LANGUE, CODES[i]);
        langues[nombre++].nom = noms[i];
    }
    qsort(langues, (size_t)nombre, sizeof *langues, comparer_noms);
    return nombre;
}

static int ecrire(HANDLE f, const char *contenu, size_t taille)
{
    DWORD ecrits;
    return WriteFile(f, contenu, (DWORD)taille, &ecrits, NULL) && ecrits == taille;
}

static size_t ajouter(char *sortie, size_t ecrits, const char *debut, size_t taille)
{
    memcpy(sortie + ecrits, debut, taille);
    return ecrits + taille;
}

// Copie de la langue générale d'une variante, sinon de l'anglais : le nom de la langue est rempli,
// et chaque autre texte porte la marque « à faire »
static int ecrire_nouvelle_langue(HANDLE f, const WCHAR *code, const WCHAR *nom_langue)
{
    static const char EGAL[] = " = ", LANGUE[] = "language = ", MARQUE[] = MARQUE_A_FAIRE " ";
    size_t taille = 0, ecrits = 0;
    char nom[160];
    WCHAR general[TAILLE_CODE_LANGUE];
    const char *c = code_general(code, general) ? contenu_inclus(general, &taille) : NULL;
    if (!c)
        c = contenu_inclus(L"en", &taille);
    const int longueur = WideCharToMultiByte(CP_UTF8, 0, nom_langue, -1, nom, sizeof nom, NULL, NULL) - 1;
    // Une marque est plus courte que la plus courte des lignes « nom = texte »
    char *sortie = c && longueur > 0 ? malloc(2 * taille + sizeof nom) : NULL;
    if (!sortie)
        return 0;
    for (const char *fin = c + taille, *suite; c < fin; c = suite) {
        const char *bout = memchr(c, '\n', (size_t)(fin - c));
        suite = bout ? bout + 1 : fin;
        const char *egal = c;
        while (*c != '#' && egal + sizeof EGAL - 1 <= suite && memcmp(egal, EGAL, sizeof EGAL - 1) != 0)
            egal++;
        const char *texte = egal + sizeof EGAL - 1;
        if (*c == '#' || texte > suite) {
            ecrits = ajouter(sortie, ecrits, c, (size_t)(suite - c));
        } else if (memcmp(c, LANGUE, sizeof LANGUE - 1) == 0) {
            ecrits = ajouter(sortie, ecrits, LANGUE, sizeof LANGUE - 1);
            ecrits = ajouter(sortie, ecrits, nom, (size_t)longueur);
            ecrits = ajouter(sortie, ecrits, "\n", 1);
        } else {
            const int marque = (size_t)(suite - texte) >= sizeof MARQUE - 1 &&
                               memcmp(texte, MARQUE, sizeof MARQUE - 1) == 0;
            ecrits = ajouter(sortie, ecrits, c, (size_t)(texte - c));
            if (!marque)
                ecrits = ajouter(sortie, ecrits, MARQUE, sizeof MARQUE - 1);
            ecrits = ajouter(sortie, ecrits, texte, (size_t)(suite - texte));
        }
    }
    const int ecrit = ecrire(f, sortie, ecrits);
    free(sortie);
    return ecrit;
}

int preparer_essai(const WCHAR *code, const WCHAR *nom_langue)
{
    WCHAR chemin[TAILLE_CHEMIN];
    size_t taille;
    if (!dossier[0] || !est_un_code(code))
        return 0;
    composer_chemin(code, chemin);
    SHCreateDirectoryExW(NULL, dossier, NULL);
    HANDLE f = CreateFileW(chemin, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_EXISTS;
    const char *contenu = contenu_inclus(code, &taille);
    const int ecrit = contenu ? ecrire(f, contenu, taille) : ecrire_nouvelle_langue(f, code, nom_langue);
    CloseHandle(f);
    // Disque plein : pas de fichier à moitié écrit, qui passerait pour une traduction
    if (!ecrit)
        DeleteFileW(chemin);
    return ecrit;
}

int ouvrir_essai(HWND proprietaire, const WCHAR *code)
{
    WCHAR chemin[TAILLE_CHEMIN], argument[TAILLE_CHEMIN + 2];
    composer_chemin(code, chemin);
    _snwprintf_s(argument, _countof(argument), _TRUNCATE, L"\"%ls\"", chemin);
    return (INT_PTR)ShellExecuteW(proprietaire, NULL, L"notepad.exe", argument, NULL, SW_SHOWNORMAL) > 32;
}
