// Contrôle des textes montrés à l'utilisateur, lancé depuis la racine du dépôt :
// - lecture d'un fichier de langue, remplissage des repères, traduction à l'essai et ses fautes ;
// - chaque nom de texte cité dans programme/ et source/windows/ existe dans i18n/fr.txt, et chaque texte sert ;
// - composer_texte donne à chaque texte exactement les repères qu'il contient ;
// - chaque fichier d'i18n/ a les mêmes repères que fr.txt, et des textes assez courts.
// Les fautes d'un fichier de langue sont dites en anglais, pour les traducteurs de tous les pays.
#include "essai_traduction.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int nb_echecs = 0;
#define VERIFIER(condition)                                        \
    do {                                                           \
        if (!(condition)) {                                        \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            nb_echecs++;                                           \
        }                                                          \
    } while (0)

static char *lire_fichier(const char *chemin, size_t *taille)
{
    FILE *f = NULL;
    if (fopen_s(&f, chemin, "rb") != 0 || !f) {
        printf("ÉCHEC : %s illisible\n", chemin);
        nb_echecs++;
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    *taille = (size_t)ftell(f);
    rewind(f);
    char *contenu = calloc(*taille + 1, 1);
    if (contenu && fread(contenu, 1, *taille, f) != *taille)
        nb_echecs++;
    fclose(f);
    return contenu;
}

static void essayer_la_lecture(void)
{
    static const char CONTENU[] = "\xEF\xBB\xBF# commentaire = ignoré\r\n\r\n  a.b =  un = deux\\ntrois  \r\n"
                                  "pas de signe\nc.d = avec {app}.\nvide =\n = sans nom\ne.f = fin";
    Langue l;
    VERIFIER(lire_langue(CONTENU, sizeof CONTENU - 1, &l) && l.nombre == 4);
    VERIFIER(l.nb_fautives == 2 && l.fautives[0] == 4 && l.fautives[1] == 7);
    if (l.nombre == 4) {
        VERIFIER(strcmp(l.textes[0].nom, "a.b") == 0 && wcscmp(l.textes[0].texte, L"un = deux\ntrois") == 0);
        VERIFIER(l.textes[0].ligne == 3 && wcscmp(l.textes[1].texte, L"avec Fenêtres sans frontières.") == 0);
        VERIFIER(strcmp(l.textes[2].nom, "vide") == 0 && !l.textes[2].texte[0]);
        VERIFIER(wcscmp(l.textes[3].texte, L"fin") == 0);
    }
    liberer_langue(&l);
    // Place prévue pour le nom du logiciel, bien plus long que son repère
    VERIFIER(lire_langue("a.b = {app}{app}{app}{app}", 26, &l) && l.nombre == 1 && wcslen(l.textes[0].texte) == 96);
    liberer_langue(&l);
    VERIFIER(lire_langue("", 0, &l) && !l.nombre && !l.nb_fautives);
}

static void essayer_les_reperes(void)
{
    WCHAR s[32];
    remplir_reperes(s, 32, L"{b} et {a}, {c}",
                    (const ValeurRepere[]){ { "a", L"{b}" }, { "b", .utf8 = "é" }, { NULL } });
    VERIFIER(wcscmp(s, L"é et {b}, {c}") == 0);
    remplir_reperes(s, 32, L"%s {n} %n {", (const ValeurRepere[]){ { "n", .nombre = 0 }, { NULL } });
    VERIFIER(wcscmp(s, L"%s 0 %n {") == 0);
    remplir_reperes(s, 6, L"ab{a}cd", (const ValeurRepere[]){ { "a", L"12345" }, { NULL } });
    VERIFIER(wcscmp(s, L"ab123") == 0);
    remplir_reperes(s, 6, L"ab{a}cd", (const ValeurRepere[]){ { "a", .utf8 = "ééééé" }, { NULL } });
    VERIFIER(wcscmp(s, L"abééé") == 0);
    VERIFIER(wcscmp(lire_texte("nom.inconnu"), L"?") == 0 && wcscmp(lire_texte("language"), L"Français") == 0);
}

static void essayer_les_langues(void)
{
    LangueOfferte langues[MAX_LANGUES];
    const int nombre = lister_langues(langues);
    VERIFIER(nombre >= 2);
    for (int i = 0; i + 1 < nombre; i++)
        VERIFIER(CompareStringEx(LOCALE_NAME_INVARIANT, LINGUISTIC_IGNORECASE, langues[i].nom, -1,
                                 langues[i + 1].nom, -1, NULL, NULL, 0) == CSTR_LESS_THAN);
    fixer_langue(L"fr-CA");
    const WCHAR *francais = lire_texte("button.cancel");
    VERIFIER(wcscmp(francais, L"Annuler") == 0);
    fixer_langue(L"en");
    VERIFIER(wcscmp(lire_texte("button.cancel"), L"Cancel") == 0 && !relire_langue());
    // Un texte déjà donné reste valable
    VERIFIER(wcscmp(francais, L"Annuler") == 0);
    // Langue inconnue : l'anglais
    fixer_langue(L"xx");
    VERIFIER(wcscmp(lire_texte("button.cancel"), L"Cancel") == 0);
    // La forme propre à la langue, sans les réglages de ce poste
    WCHAR date[TAILLE_DATE_MONTREE], heure[TAILLE_DATE_MONTREE];
    const SYSTEMTIME jour = { .wYear = 2026, .wMonth = 12, .wDay = 5 };
    for (int i = 0; i < 2; i++) {
        fixer_langue(i ? L"fr" : L"en");
        ecrire_date(&jour, date);
        ecrire_heure(9, 5, heure);
        VERIFIER(wcscmp(date, L"05/12/2026") == 0 && wcscmp(heure, L"09:05") == 0);
    }
}

// --- Traduction à l'essai

static WCHAR dossier_essai[MAX_PATH];

static void deposer(const WCHAR *nom, const char *contenu, size_t taille)
{
    WCHAR chemin[MAX_PATH + 32];
    FILE *f = NULL;
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\%ls", dossier_essai, nom);
    VERIFIER(_wfopen_s(&f, chemin, L"wb") == 0 && f);
    if (f) {
        VERIFIER(fwrite(contenu, 1, taille, f) == taille);
        fclose(f);
    }
}

static int faute(const ControleLangue *c, int rang, GenreFaute genre, int ligne)
{
    return c && rang < c->nombre && c->fautes[rang].genre == genre && c->fautes[rang].ligne == ligne;
}

// Ce texte est-il quelque part dans ce fichier ?
static int fichier_contient(const WCHAR *nom, const char *texte)
{
    WCHAR chemin[MAX_PATH + 32];
    FILE *f = NULL;
    char *contenu = calloc(TAILLE_MAX_ESSAI + 1, 1);
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\%ls", dossier_essai, nom);
    int trouve = 0;
    if (contenu && _wfopen_s(&f, chemin, L"rb") == 0 && f) {
        fread(contenu, 1, TAILLE_MAX_ESSAI, f);
        trouve = strstr(contenu, texte) != NULL;
    }
    if (f)
        fclose(f);
    free(contenu);
    return trouve;
}

static void essayer_de_commencer(void)
{
    LangueOfferte langues[MAX_A_AJOUTER];
    WCHAR code[TAILLE_CODE_LANGUE], chemin[MAX_PATH + 32];
    const int nombre = lister_langues_a_ajouter(langues);
    int norvegien = -1;
    for (int i = 0; i < nombre; i++) {
        size_t taille;
        VERIFIER(!contenu_inclus(langues[i].code, &taille) && wcslen(langues[i].nom) <= 40);
        if (wcscmp(langues[i].code, L"nb") == 0)
            norvegien = i;
    }
    VERIFIER(norvegien >= 0 && wcscmp(langues[norvegien].nom, L"Norsk bokmål") == 0);
    VERIFIER(!preparer_essai(L"..\\nb", L"Norsk") && !preparer_essai(L"*nb", L"Norsk"));

    // Une langue nouvelle : l'anglais, sous le nom de cette langue
    VERIFIER(preparer_essai(L"nb", L"Norsk bokmål"));
    VERIFIER(fichier_contient(L"nb.txt", "\nlanguage = Norsk bokmål\n"));
    VERIFIER(fichier_contient(L"nb.txt", "\nbutton.cancel = ?? Cancel\n"));
    const ControleLangue *c = controle_de_l_essai(L"nb");
    VERIFIER(c && !c->nombre && c->traduits == 1 && wcscmp(lire_texte("button.cancel"), L"Annuler") == 0);
    VERIFIER(lister_langues_a_ajouter(langues) == nombre - 1);
    fixer_langue(L"*nb");
    code_en_cours(code);
    VERIFIER(wcscmp(code, L"*nb") == 0 && wcscmp(lire_texte("language"), L"Norsk bokmål") == 0);
    // La marque n'est jamais montrée
    for (int i = 0; i < langue_de_reference()->nombre; i++)
        VERIFIER(i == chercher_nom(langue_de_reference(), "language") ||
                 wcscmp(lire_texte(langue_de_reference()->textes[i].nom), langue_de_reference()->textes[i].texte) == 0);
    // Traduit, relu et gardé, traduit avec la marque oubliée, marque seule
    static const char ENTAMEE[] = "button.cancel = Avbryt\nlicense.mit = MIT\n"
                                  "button.close =??Lukk\nbutton.retry = ??\n";
    deposer(L"nb.txt", ENTAMEE, sizeof ENTAMEE - 1);
    c = controle_de_l_essai(L"nb");
    VERIFIER(c && c->traduits == 2 && c->nombre == 1 && faute(c, 0, FAUTE_VIDE, 4));
    fixer_langue(L"*nb");
    VERIFIER(wcscmp(lire_texte("button.close"), L"Lukk") == 0 && wcscmp(lire_texte("button.retry"), L"Try again") == 0);

    // Un travail commencé n'est jamais écrasé
    deposer(L"nb.txt", "language = Norsk\n", 17);
    VERIFIER(preparer_essai(L"nb", L"Norsk bokmål") && fichier_contient(L"nb.txt", "language = Norsk\n"));

    // Une langue que Windows ne connaît pas : les dates de l'utilisateur
    VERIFIER(est_un_code(L"tlh") && est_nouvelle(L"tlh") && !est_nouvelle(L"nb") && !est_nouvelle(L"fr"));
    deposer(L"tlh.txt", "language = tlhIngan Hol\n", 24);
    fixer_langue(L"*tlh");
    const SYSTEMTIME jour = { .wYear = 2026, .wMonth = 12, .wDay = 5 };
    WCHAR date[TAILLE_DATE_MONTREE], voulue[TAILLE_DATE_MONTREE];
    ecrire_date(&jour, date);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &jour, NULL, voulue, _countof(voulue), NULL);
    VERIFIER(date[0] && wcscmp(date, voulue) == 0);
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\tlh.txt", dossier_essai);
    VERIFIER(DeleteFileW(chemin));

    // Une variante : ses textes, puis ceux de sa langue générale, puis l'anglais
    deposer(L"fr-ca.txt", "language = Québécois\nbutton.close = Farmer\n", 45);
    fixer_langue(L"*fr-ca");
    VERIFIER(wcscmp(lire_texte("button.close"), L"Farmer") == 0);
    VERIFIER(wcscmp(lire_texte("button.cancel"), L"Annuler") == 0);
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\fr-ca.txt", dossier_essai);
    VERIFIER(DeleteFileW(chemin));
    VERIFIER(preparer_essai(L"pt-br", L"Português (Brasil)"));
    VERIFIER(fichier_contient(L"pt-br.txt", "\nlanguage = Português (Brasil)\n"));
    VERIFIER(fichier_contient(L"pt-br.txt", "\nbutton.cancel = ?? Cancelar\n"));
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\pt-br.txt", dossier_essai);
    VERIFIER(DeleteFileW(chemin));

    // Une langue incluse : son fichier, à l'octet près
    size_t taille;
    const char *inclus = contenu_inclus(L"fr", &taille);
    WIN32_FILE_ATTRIBUTE_DATA d = { 0 };
    VERIFIER(inclus && preparer_essai(L"fr", L"Français"));
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\fr.txt", dossier_essai);
    VERIFIER(GetFileAttributesExW(chemin, GetFileExInfoStandard, &d) && d.nFileSizeLow == taille);
    VERIFIER(fichier_contient(L"fr.txt", "\nbutton.cancel = Annuler\n"));
    VERIFIER(DeleteFileW(chemin));
    _snwprintf_s(chemin, _countof(chemin), _TRUNCATE, L"%ls\\nb.txt", dossier_essai);
    VERIFIER(DeleteFileW(chemin));
    fixer_langue(L"fr");
    code_en_cours(code);
    VERIFIER(wcscmp(code, L"fr") == 0);
}

static void essayer_les_traductions(void)
{
    static const char FAUTIVE[] = "language = Polski\nbutton.cancel = Anuluj\nbutton.close =\nbutton.cancel = Bis\n"
                                  "rien\nbutton.xyz = a\nstatus.searching = szukam {komputer}\nbutton.retry = a, b\n"
                                  "button.pause = 1234567890123456789012345678901234567890123456789012345678901\n";
    LangueOfferte essais[MAX_ESSAIS];
    WCHAR temporaire[MAX_PATH], texte[400];
    GetTempPathW(_countof(temporaire), temporaire);
    _snwprintf_s(dossier_essai, _countof(dossier_essai), _TRUNCATE, L"%lstest_textes_%lu", temporaire,
                 GetCurrentProcessId());
    VERIFIER(CreateDirectoryW(dossier_essai, NULL));
    VERIFIER(lister_essais(essais) == 0);
    fixer_dossier_des_essais(dossier_essai);
    VERIFIER(lister_essais(essais) == 0 && !controle_de_l_essai(L"*pl"));

    deposer(L"pl.txt", FAUTIVE, sizeof FAUTIVE - 1);
    deposer(L"pl - Copie.txt", FAUTIVE, sizeof FAUTIVE - 1);
    VERIFIER(lister_essais(essais) == 1);
    VERIFIER(wcscmp(essais[0].code, L"*pl") == 0 && wcscmp(essais[0].nom, L"Polski") == 0);
    const ControleLangue *c = controle_de_l_essai(L"*pl");
    VERIFIER(c && c->nombre == 7 && c->traduits == 2 && c->attendus == langue_de_reference()->nombre);
    VERIFIER(faute(c, 0, FAUTE_VIDE, 3) && faute(c, 1, FAUTE_DOUBLE, 4) && faute(c, 2, FAUTE_FORME, 5));
    VERIFIER(faute(c, 3, FAUTE_INCONNU, 6) && faute(c, 4, FAUTE_REPERES, 7) && faute(c, 5, FAUTE_VIRGULE, 8));
    VERIFIER(faute(c, 6, FAUTE_LONGUEUR, 9));
    if (c && c->nombre == 7) {
        decrire_faute(&c->fautes[6], texte, _countof(texte));
        VERIFIER(wcscmp(texte, L"Ligne 9, button.pause : texte trop long, 60 caractères au plus") == 0);
        decrire_faute(&c->fautes[2], texte, _countof(texte));
        VERIFIER(wcscmp(texte, L"Ligne 5 : la ligne doit être de la forme « nom = texte »") == 0);
    }
    // Corrigé : relu, et le nom déjà donné reste valable
    const WCHAR *nom = essais[0].nom;
    deposer(L"pl.txt", "language = PL\n", 14);
    c = controle_de_l_essai(L"pl");
    VERIFIER(c && !c->nombre && c->traduits == 1 && wcscmp(nom, L"Polski") == 0);

    // Mauvais format d'enregistrement : Latin 1, puis UTF-16
    deposer(L"pl.txt", "button.cancel = \xE9\nbutton.close = \xE9\n", 35);
    c = controle_de_l_essai(L"pl");
    VERIFIER(c && c->nombre == 1 && !c->traduits && faute(c, 0, FAUTE_CODAGE, 1));
    deposer(L"pl.txt", "\xFF\xFE" "a\0=\0b\0", 8);
    c = controle_de_l_essai(L"pl");
    VERIFIER(c && c->nombre == 1 && faute(c, 0, FAUTE_CODAGE, 0));

    char *gros = calloc(TAILLE_MAX_ESSAI + 1, 1);
    if (gros)
        deposer(L"pl.txt", gros, TAILLE_MAX_ESSAI + 1);
    free(gros);
    c = controle_de_l_essai(L"pl");
    VERIFIER(c && c->nombre == 1 && faute(c, 0, FAUTE_FICHIER, 0));

    essayer_de_commencer();
    static const WCHAR *const DEPOSES[] = { L"pl.txt", L"pl - Copie.txt" };
    for (int i = 0; i < 2; i++) {
        _snwprintf_s(texte, _countof(texte), _TRUNCATE, L"%ls\\%ls", dossier_essai, DEPOSES[i]);
        VERIFIER(DeleteFileW(texte));
    }
    VERIFIER(!controle_de_l_essai(L"pl") && lister_essais(essais) == 0 && RemoveDirectoryW(dossier_essai));
}

// --- Fichiers de langue

static void signaler(const char *fichier, const TexteNomme *t, const char *defaut)
{
    printf("ERROR: %s, line %d, %s: %s\n", fichier, t->ligne, t->nom, defaut);
    nb_echecs++;
}

static void montrer_les_fautes(const char *fichier, const ControleLangue *c)
{
    fixer_langue(L"en");
    for (int i = 0; i < min(c->nombre, MAX_FAUTES); i++) {
        WCHAR faute[400];
        char utf8[1200];
        decrire_faute(&c->fautes[i], faute, _countof(faute));
        WideCharToMultiByte(CP_UTF8, 0, faute, -1, utf8, sizeof utf8, NULL, NULL);
        printf("ERROR: %s: %s\n", fichier, utf8);
    }
    fixer_langue(L"fr");
    nb_echecs += c->nombre;
}

static void controler_les_langues(const Langue *reference)
{
    WIN32_FIND_DATAA d;
    int nombre = 0;
    HANDLE recherche = FindFirstFileA("i18n/*.txt", &d);
    VERIFIER(recherche != INVALID_HANDLE_VALUE);
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    do {
        char chemin[MAX_PATH + 16];
        size_t taille = 0;
        Langue l;
        sprintf_s(chemin, sizeof chemin, "i18n/%s", d.cFileName);
        char *contenu = lire_fichier(chemin, &taille);
        if (contenu && lire_langue(contenu, taille, &l)) {
            ControleLangue controle;
            controler_langue(&l, reference, &controle);
            montrer_les_fautes(chemin, &controle);
            printf("%s: %d texts out of %d\n", chemin, l.nombre, reference->nombre);
            liberer_langue(&l);
            nombre++;
        }
        free(contenu);
    } while (FindNextFileA(recherche, &d));
    FindClose(recherche);
    VERIFIER(nombre > 0);
}

// --- Noms cités par le code

#define TAILLE_NOM 64

// Coupé s'il est trop long
static void copier_nom(char nom[TAILLE_NOM], const char *debut, const char *fin)
{
    const size_t longueur = (size_t)(fin - debut);
    strncpy_s(nom, TAILLE_NOM, debut, longueur < TAILLE_NOM ? longueur : TAILLE_NOM - 1);
}

static int est_un_nom(const char *debut, const char *fin)
{
    int points = 0;
    for (const char *c = debut; c < fin; c++) {
        points += *c == '.';
        if (!(*c >= 'a' && *c <= 'z') && !(*c >= '0' && *c <= '9') && *c != '_' && *c != '.')
            return 0;
    }
    return points == 1 && *debut != '.' && fin > debut && fin[-1] != '.' && *debut >= 'a';
}

static int numero_de_ligne(const char *source, const char *ou)
{
    int ligne = 1;
    for (const char *c = source; c < ou; c++)
        ligne += *c == '\n';
    return ligne;
}

// Avance d'une chaîne étroite entre guillemets ; NULL à la fin. *c pointe ensuite après elle. Caractères seuls,
// commentaires, chaînes larges et lignes d'inclusion sont sautés.
static const char *chaine_suivante(const char **c, const char *fin, const char **bout)
{
    for (const char *x = *c; x < fin; x++) {
        if (x[0] == '/' && x[1] == '/') {
            while (x < fin && *x != '\n')
                x++;
        } else if (*x == '#' && strncmp(x, "#include", 8) == 0) {
            while (x < fin && *x != '\n')
                x++;
        } else if (*x == '\'') {
            x += x[1] == '\\' ? 3 : 2;
        } else if (*x == '"') {
            const char *debut = x + 1;
            for (x++; x < fin && *x != '"'; x++)
                x += *x == '\\';
            if (debut - 2 >= *c && debut[-2] == 'L')
                continue;
            *bout = x;
            *c = x + 1;
            return debut;
        }
    }
    return NULL;
}

static void controler_un_appel(const char *chemin, const char *source, const char *appel, const Langue *l)
{
    const char *fin = strchr(appel, ';'), *c = appel, *bout = NULL, *debut;
    Reperes donnes = { 0 };
    int textes[8], nombre = 0;
    while (fin && (debut = chaine_suivante(&c, fin, &bout)) != NULL) {
        const char *avant = debut - 2;
        while (*avant == ' ')
            avant--;
        char nom[TAILLE_NOM];
        copier_nom(nom, debut, bout);
        if (*avant == '{')
            noter_repere(&donnes, debut, (size_t)(bout - debut));
        else if (est_un_nom(debut, bout) && chercher_nom(l, nom) >= 0 && nombre < (int)_countof(textes)) {
            // Un nom passé à lire_texte est une valeur, pas le texte à remplir
            const char *p = debut - 1;
            while (p > appel && *p != '(' && *p != ';')
                p--;
            if (p - 10 < appel || strncmp(p - 10, "lire_texte", 10) != 0)
                textes[nombre++] = chercher_nom(l, nom);
        }
    }
    for (int i = 0; i < nombre; i++) {
        Reperes attendus;
        relever_reperes(l->textes[textes[i]].texte, &attendus);
        if (!memes_reperes(&donnes, &attendus)) {
            printf("ÉCHEC : %s, ligne %d : repères de %s différents de ceux du texte\n", chemin,
                   numero_de_ligne(source, appel), l->textes[textes[i]].nom);
            nb_echecs++;
        }
    }
}

static int suit(const char *source, const char *ou, const char *mot)
{
    const size_t longueur = strlen(mot);
    return (size_t)(ou - source) >= longueur && strncmp(ou - longueur, mot, longueur) == 0;
}

// Hors de programme/, bien des chaînes ressemblent à un nom de texte : seules celles de lire_texte("…") et de
// composer_texte sont regardées
static void controler_un_source(const char *chemin, int programme, const Langue *l, char *servis)
{
    size_t taille = 0;
    char *source = lire_fichier(chemin, &taille);
    if (!source)
        return;
    const char *c = source, *bout = NULL, *debut;
    while ((debut = chaine_suivante(&c, source + taille, &bout)) != NULL) {
        char nom[TAILLE_NOM];
        if (!est_un_nom(debut, bout) && !(bout - debut == 8 && strncmp(debut, "language", 8) == 0))
            continue;
        copier_nom(nom, debut, bout);
        const int i = chercher_nom(l, nom);
        if (!programme && i < 0 && !suit(source, debut, "lire_texte(\""))
            continue;
        if (i >= 0) {
            servis[i] = 1;
        } else {
            printf("ÉCHEC : %s, ligne %d : texte %s absent de fr.txt\n", chemin, numero_de_ligne(source, debut), nom);
            nb_echecs++;
        }
    }
    for (const char *a = strstr(source, "composer_texte("); a; a = strstr(a + 1, "composer_texte("))
        controler_un_appel(chemin, source, a, l);
    free(source);
}

static void controler_un_dossier(const char *dossier, int programme, const Langue *l, char *servis)
{
    WIN32_FIND_DATAA d;
    char chemin[MAX_PATH + 32];
    sprintf_s(chemin, sizeof chemin, "%s/*.c", dossier);
    HANDLE recherche = FindFirstFileA(chemin, &d);
    VERIFIER(recherche != INVALID_HANDLE_VALUE);
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    do {
        sprintf_s(chemin, sizeof chemin, "%s/%s", dossier, d.cFileName);
        controler_un_source(chemin, programme, l, servis);
    } while (FindNextFileA(recherche, &d));
    FindClose(recherche);
}

// Les textes setup.… servent au paquet d'installation, qui les nomme sans « setup. »
static void controler_le_paquet(const Langue *l, char *servis)
{
    size_t taille = 0;
    char *source = lire_fichier("outils/paquet/construire.ps1", &taille), cite[TAILLE_NOM + 2];
    VERIFIER(source);
    for (int i = 0; source && i < l->nombre; i++)
        if (strncmp(l->textes[i].nom, "setup.", 6) == 0) {
            sprintf_s(cite, sizeof cite, "'%s'", l->textes[i].nom + 6);
            servis[i] = strstr(source, cite) != NULL;
        }
    free(source);
}

static void controler_le_code(const Langue *l)
{
    char *servis = calloc((size_t)l->nombre + 1, 1);
    VERIFIER(servis);
    if (!servis)
        return;
    controler_un_dossier("programme", 1, l, servis);
    controler_un_dossier("source/windows", 0, l, servis);
    controler_le_paquet(l, servis);
    for (int i = 0; i < l->nombre; i++)
        if (!servis[i])
            signaler("i18n/fr.txt", &l->textes[i], "never used by the program or its installer");
    free(servis);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    essayer_les_langues();
    essayer_la_lecture();
    essayer_les_reperes();
    essayer_les_traductions();
    size_t taille = 0;
    char *contenu = lire_fichier("i18n/fr.txt", &taille);
    Langue francais = { 0 };
    VERIFIER(contenu && lire_langue(contenu, taille, &francais) && francais.nombre > 200);
    controler_les_langues(&francais);
    controler_le_code(&francais);
    liberer_langue(&francais);
    free(contenu);
    printf(nb_echecs ? "%d échec(s)\n" : "textes : tout est bon\n", nb_echecs);
    return nb_echecs != 0;
}
