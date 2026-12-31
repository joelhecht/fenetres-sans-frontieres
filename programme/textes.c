// Textes montrés à l'utilisateur (textes.h)
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int est_blanc(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static char *dupliquer(const char *debut, size_t longueur)
{
    char *copie = malloc(longueur + 1);
    if (copie) {
        memcpy(copie, debut, longueur);
        copie[longueur] = 0;
    }
    return copie;
}

// « \n » devient un saut de ligne, et {app} le nom du logiciel
static WCHAR *preparer_texte(const char *debut, size_t longueur)
{
    static const WCHAR LOGICIEL[] = L"{app}";
    const int n = longueur ? MultiByteToWideChar(CP_UTF8, 0, debut, (int)longueur, NULL, 0) : 0;
    WCHAR *lu = calloc((size_t)n + 1, sizeof *lu);
    // Au pire, le texte n'est fait que de {app}
    const size_t taille = ((size_t)n / (_countof(LOGICIEL) - 1) + 1) * _countof(NOM_LOGICIEL) + (size_t)n + 1;
    WCHAR *texte = calloc(taille, sizeof *texte);
    if (lu && texte) {
        if (n)
            MultiByteToWideChar(CP_UTF8, 0, debut, (int)longueur, lu, n);
        size_t ecrits = 0;
        for (const WCHAR *c = lu; *c;) {
            if (c[0] == L'\\' && c[1] == L'n') {
                texte[ecrits++] = L'\n';
                c += 2;
            } else if (wcsncmp(c, LOGICIEL, _countof(LOGICIEL) - 1) == 0) {
                wcscpy_s(texte + ecrits, taille - ecrits, NOM_LOGICIEL);
                ecrits += _countof(NOM_LOGICIEL) - 1;
                c += _countof(LOGICIEL) - 1;
            } else {
                texte[ecrits++] = *c++;
            }
        }
        texte[ecrits] = 0;
    } else {
        free(texte);
        texte = NULL;
    }
    free(lu);
    return texte;
}

// Renvoie 0 si la mémoire manque
static int ajouter_ligne(Langue *langue, const char *debut, const char *fin, int numero)
{
    while (debut < fin && est_blanc(*debut))
        debut++;
    while (fin > debut && est_blanc(fin[-1]))
        fin--;
    if (debut == fin || *debut == '#')
        return 1;
    const char *egal = memchr(debut, '=', (size_t)(fin - debut));
    const char *fin_nom = egal;
    while (fin_nom && fin_nom > debut && est_blanc(fin_nom[-1]))
        fin_nom--;
    if (!egal || fin_nom == debut) {
        if (langue->nb_fautives < MAX_LIGNES_FAUTIVES)
            langue->fautives[langue->nb_fautives] = numero;
        langue->nb_fautives++;
        return 1;
    }
    const char *valeur = egal + 1;
    while (valeur < fin && est_blanc(*valeur))
        valeur++;
    const size_t marque = sizeof MARQUE_A_FAIRE - 1;
    const int a_faire = (size_t)(fin - valeur) >= marque && memcmp(valeur, MARQUE_A_FAIRE, marque) == 0;
    if (a_faire)
        valeur += marque;
    while (valeur < fin && est_blanc(*valeur))
        valeur++;
    TexteNomme *textes = realloc(langue->textes, ((size_t)langue->nombre + 1) * sizeof *textes);
    if (!textes)
        return 0;
    langue->textes = textes;
    TexteNomme *t = &textes[langue->nombre];
    t->nom = dupliquer(debut, (size_t)(fin_nom - debut));
    t->texte = preparer_texte(valeur, (size_t)(fin - valeur));
    t->ligne = numero;
    t->a_faire = a_faire;
    if (!t->nom || !t->texte) {
        free(t->nom);
        free(t->texte);
        return 0;
    }
    langue->nombre++;
    return 1;
}

int lire_langue(const char *contenu, size_t taille, Langue *langue)
{
    const char *fin = contenu + taille;
    memset(langue, 0, sizeof *langue);
    // Marque d'ordre des octets, que certains éditeurs ajoutent
    if (taille >= 3 && memcmp(contenu, "\xEF\xBB\xBF", 3) == 0)
        contenu += 3;
    for (int numero = 1; contenu < fin; numero++) {
        const char *bout = memchr(contenu, '\n', (size_t)(fin - contenu));
        if (!bout)
            bout = fin;
        if (!ajouter_ligne(langue, contenu, bout, numero)) {
            liberer_langue(langue);
            return 0;
        }
        contenu = bout + 1;
    }
    return 1;
}

void liberer_langue(Langue *langue)
{
    for (int i = 0; i < langue->nombre; i++) {
        free(langue->textes[i].nom);
        free(langue->textes[i].texte);
    }
    free(langue->textes);
    memset(langue, 0, sizeof *langue);
}

// --- Langues incluses dans le programme : une ressource LANGUE_FR pour fr.txt

#define DEBUT_RESSOURCE L"LANGUE_"
#define GENRE_RESSOURCE MAKEINTRESOURCEW(10)  // RT_RCDATA

static LangueLue incluses[MAX_LANGUES];
static int nb_incluses, langue_fixee;
// Une langue lue n'est jamais libérée : changer de langue ne fait que changer ce pointeur
static LangueLue *volatile en_cours;
static LangueLue *anglais;
static LangueLue *(*lire_essai)(const WCHAR *code, const Langue *reference);
static SRWLOCK verrou_lecture = SRWLOCK_INIT;

static BOOL CALLBACK noter_langue(HMODULE module, LPCWSTR genre, LPWSTR nom, LONG_PTR contexte)
{
    (void)module, (void)genre, (void)contexte;
    const size_t debut = _countof(DEBUT_RESSOURCE) - 1;
    if (IS_INTRESOURCE(nom) || wcsncmp(nom, DEBUT_RESSOURCE, debut) != 0 || nb_incluses == MAX_LANGUES)
        return TRUE;
    LangueLue *l = &incluses[nb_incluses++];
    wcsncpy_s(l->code, _countof(l->code), nom + debut, _TRUNCATE);
    _wcslwr_s(l->code, _countof(l->code));
    return TRUE;
}

const char *contenu_inclus(const WCHAR *code, size_t *taille)
{
    WCHAR nom[32];
    _snwprintf_s(nom, _countof(nom), _TRUNCATE, DEBUT_RESSOURCE L"%ls", code);
    // Les noms de ressources ne tiennent pas compte de la casse
    HRSRC trouvee = FindResourceW(NULL, nom, GENRE_RESSOURCE);
    HGLOBAL chargee = trouvee ? LoadResource(NULL, trouvee) : NULL;
    *taille = trouvee ? SizeofResource(NULL, trouvee) : 0;
    return chargee ? LockResource(chargee) : NULL;
}

static LangueLue *lire_incluse(LangueLue *l)
{
    if (!l || InterlockedCompareExchange(&l->lue, 0, 0))
        return l;
    AcquireSRWLockExclusive(&verrou_lecture);
    if (!l->lue) {
        size_t taille;
        const char *contenu = contenu_inclus(l->code, &taille);
        if (contenu)
            lire_langue(contenu, taille, &l->textes);
        InterlockedExchange(&l->lue, 1);
    }
    ReleaseSRWLockExclusive(&verrou_lecture);
    return l;
}

// « fr » et « fr-FR » sont du « fr »
static int est_de_la_langue(const WCHAR *nom, const WCHAR *code)
{
    const size_t longueur = wcslen(code);
    return _wcsnicmp(nom, code, longueur) == 0 && (!nom[longueur] || nom[longueur] == L'-');
}

// Pour « pt-BR », pt-br.txt passe avant pt.txt
static LangueLue *chercher_incluse(const WCHAR *code)
{
    LangueLue *l = NULL;
    for (int i = 0; i < nb_incluses; i++)
        if (est_de_la_langue(code, incluses[i].code) && (!l || wcslen(incluses[i].code) > wcslen(l->code)))
            l = &incluses[i];
    return l;
}

// code : avec ou sans la marque d'une traduction à l'essai
static LangueLue *chercher_langue(const WCHAR *code)
{
    const int essai = code[0] == MARQUE_ESSAI;
    LangueLue *l = essai && lire_essai && anglais ? lire_essai(code + 1, &anglais->textes) : NULL;
    return l ? l : chercher_incluse(code + essai);
}

int langue_choisie(WCHAR code[TAILLE_CODE_LANGUE])
{
    DWORD taille = TAILLE_CODE_LANGUE * sizeof *code;
    if (RegGetValueW(HKEY_CURRENT_USER, CLE_LANGUE, VALEUR_LANGUE, RRF_RT_REG_SZ, NULL, code, &taille) != ERROR_SUCCESS)
        code[0] = 0;
    return code[0] != 0;
}

static LangueLue *langue_voulue(void)
{
    WCHAR code[TAILLE_CODE_LANGUE], de_windows[512];
    ULONG nombre = 0, taille = _countof(de_windows);
    LangueLue *l = langue_choisie(code) ? chercher_langue(code) : NULL;
    if (!l && GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &nombre, de_windows, &taille))
        for (const WCHAR *c = de_windows; *c && !l; c += wcslen(c) + 1)
            l = chercher_incluse(c);
    return l ? l : anglais;
}

static int parler(LangueLue *l);

static BOOL CALLBACK preparer(PINIT_ONCE une_fois, PVOID parametre, PVOID *contexte)
{
    (void)une_fois, (void)parametre, (void)contexte;
    EnumResourceNamesW(NULL, GENRE_RESSOURCE, noter_langue, 0);
    anglais = lire_incluse(chercher_incluse(L"en"));
    parler(langue_voulue());
    return TRUE;
}

static void preparer_les_langues(void)
{
    static INIT_ONCE une_fois = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&une_fois, preparer, NULL, NULL);
}

int code_general(const WCHAR *code, WCHAR general[TAILLE_CODE_LANGUE])
{
    wcsncpy_s(general, TAILLE_CODE_LANGUE, code, _TRUNCATE);
    WCHAR *tiret = wcschr(general, L'-');
    if (tiret)
        *tiret = 0;
    return tiret != NULL;
}

static int parler(LangueLue *l)
{
    WCHAR general[TAILLE_CODE_LANGUE];
    lire_incluse(l);
    // Avant de la rendre visible aux autres fils
    if (l && code_general(l->code, general))
        l->generale = lire_incluse(chercher_incluse(general));
    return l != InterlockedExchangePointer((void *volatile *)&en_cours, l);
}

int relire_langue(void)
{
    preparer_les_langues();
    return !langue_fixee && parler(langue_voulue());
}

void lire_les_essais_avec(LangueLue *(*lire)(const WCHAR *code, const Langue *reference))
{
    lire_essai = lire;
    relire_langue();
}

void code_en_cours(WCHAR code[TAILLE_CODE_LANGUE])
{
    preparer_les_langues();
    const LangueLue *l = en_cours;
    const int incluse = l >= incluses && l < incluses + MAX_LANGUES;
    _snwprintf_s(code, TAILLE_CODE_LANGUE, _TRUNCATE, L"%ls%ls", incluse ? L"" : (const WCHAR[]){ MARQUE_ESSAI, 0 },
                 l->code);
}

const Langue *langue_de_reference(void)
{
    preparer_les_langues();
    return &anglais->textes;
}

void fixer_langue(const WCHAR *code)
{
    preparer_les_langues();
    langue_fixee = 1;
    parler(chercher_langue(code));
}

int choisir_langue(const WCHAR *code)
{
    const LSTATUS r = code ? RegSetKeyValueW(HKEY_CURRENT_USER, CLE_LANGUE, VALEUR_LANGUE, REG_SZ, code,
                                             (DWORD)((wcslen(code) + 1) * sizeof *code))
                           : RegDeleteKeyValueW(HKEY_CURRENT_USER, CLE_LANGUE, VALEUR_LANGUE);
    relire_langue();
    return r == ERROR_SUCCESS || (!code && r == ERROR_FILE_NOT_FOUND);
}

static const WCHAR *chercher_texte(const LangueLue *l, const char *nom)
{
    for (int i = 0; l && i < l->textes.nombre; i++)
        if (strcmp(l->textes.textes[i].nom, nom) == 0 && l->textes.textes[i].texte[0])
            return l->textes.textes[i].texte;
    return NULL;
}

int comparer_noms(const void *a, const void *b)
{
    return CompareStringEx(LOCALE_NAME_INVARIANT, LINGUISTIC_IGNORECASE, ((const LangueOfferte *)a)->nom, -1,
                           ((const LangueOfferte *)b)->nom, -1, NULL, NULL, 0) - CSTR_EQUAL;
}

int lister_langues(LangueOfferte langues[MAX_LANGUES])
{
    preparer_les_langues();
    for (int i = 0; i < nb_incluses; i++) {
        const WCHAR *nom = chercher_texte(lire_incluse(&incluses[i]), "language");
        wcscpy_s(langues[i].code, _countof(langues[i].code), incluses[i].code);
        langues[i].nom = nom ? nom : incluses[i].code;
    }
    qsort(langues, (size_t)nb_incluses, sizeof *langues, comparer_noms);
    return nb_incluses;
}

const WCHAR *lire_texte(const char *nom)
{
    preparer_les_langues();
    const LangueLue *l = en_cours;
    const WCHAR *texte = chercher_texte(l, nom);
    if (!texte && l)
        texte = chercher_texte(l->generale, nom);
    if (!texte)
        texte = chercher_texte(anglais, nom);
    return texte ? texte : L"?";
}

// --- Dates et heures

// Renvoie les options à donner avec ce pays
static DWORD choisir_pays(WCHAR pays[LOCALE_NAME_MAX_LENGTH])
{
    preparer_les_langues();
    const LangueLue *l = en_cours;
    const WCHAR *code = l ? l->code : L"en";
    if (!langue_fixee && GetUserDefaultLocaleName(pays, LOCALE_NAME_MAX_LENGTH) && est_de_la_langue(pays, code))
        return 0;
    // Hors d'un pays anglophone, l'anglais est lu avec le jour avant le mois ; Windows prendrait les États-Unis
    if (wcscmp(code, L"en") == 0)
        wcscpy_s(pays, LOCALE_NAME_MAX_LENGTH, L"en-GB");
    // Langue que Windows ne connaît pas : la forme qu'il montre partout ailleurs
    else if (ResolveLocaleName(code, pays, LOCALE_NAME_MAX_LENGTH) <= 1)
        return GetUserDefaultLocaleName(pays, LOCALE_NAME_MAX_LENGTH), 0;
    return LOCALE_NOUSEROVERRIDE;
}

void ecrire_date(const SYSTEMTIME *date, WCHAR texte[TAILLE_DATE_MONTREE])
{
    WCHAR pays[LOCALE_NAME_MAX_LENGTH];
    const DWORD options = choisir_pays(pays);
    if (!GetDateFormatEx(pays, options | DATE_SHORTDATE, date, NULL, texte, TAILLE_DATE_MONTREE, NULL))
        texte[0] = 0;
}

void ecrire_heure(unsigned heure, unsigned minute, WCHAR texte[TAILLE_DATE_MONTREE])
{
    WCHAR pays[LOCALE_NAME_MAX_LENGTH];
    const DWORD options = choisir_pays(pays);
    const SYSTEMTIME t = { .wYear = 2000, .wMonth = 1, .wDay = 1, .wHour = (WORD)heure, .wMinute = (WORD)minute };
    if (!GetTimeFormatEx(pays, options | TIME_NOSECONDS, &t, NULL, texte, TAILLE_DATE_MONTREE))
        texte[0] = 0;
}

// --- Repères

static const ValeurRepere *valeur_du_repere(const ValeurRepere *valeurs, const WCHAR *debut, size_t longueur)
{
    for (; valeurs->repere; valeurs++) {
        size_t i = 0;
        while (i < longueur && valeurs->repere[i] && (WCHAR)valeurs->repere[i] == debut[i])
            i++;
        if (i == longueur && !valeurs->repere[i])
            return valeurs;
    }
    return NULL;
}

static void copier_utf8(WCHAR *sortie, size_t taille, const char *utf8)
{
    WCHAR large[400];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, large, _countof(large)))
        large[0] = 0;
    wcsncpy_s(sortie, taille, large, _TRUNCATE);
}

void remplir_reperes(WCHAR *sortie, size_t taille, const WCHAR *modele, const ValeurRepere *valeurs)
{
    size_t ecrits = 0;
    sortie[0] = 0;
    while (*modele && ecrits + 1 < taille) {
        const WCHAR *fin = *modele == L'{' ? wcschr(modele, L'}') : NULL;
        const ValeurRepere *v = fin ? valeur_du_repere(valeurs, modele + 1, (size_t)(fin - modele - 1)) : NULL;
        if (!v) {
            sortie[ecrits++] = *modele++;
            sortie[ecrits] = 0;
            continue;
        }
        if (v->texte)
            _snwprintf_s(sortie + ecrits, taille - ecrits, _TRUNCATE, L"%ls", v->texte);
        else if (v->utf8)
            copier_utf8(sortie + ecrits, taille - ecrits, v->utf8);
        else
            _snwprintf_s(sortie + ecrits, taille - ecrits, _TRUNCATE, L"%u", v->nombre);
        ecrits += wcslen(sortie + ecrits);
        modele = fin + 1;
    }
}
