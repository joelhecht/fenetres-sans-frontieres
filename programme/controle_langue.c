// Contrôle d'un fichier de langue (controle_langue.h)
#include "controle_langue.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// --- Repères

static int contient(const Reperes *r, const char *nom)
{
    for (int i = 0; i < r->nombre; i++)
        if (strcmp(r->noms[i], nom) == 0)
            return 1;
    return 0;
}

void noter_repere(Reperes *r, const char *debut, size_t longueur)
{
    char nom[32];
    strncpy_s(nom, sizeof nom, debut, longueur < sizeof nom ? longueur : sizeof nom - 1);
    if (!contient(r, nom) && r->nombre < MAX_REPERES)
        strcpy_s(r->noms[r->nombre++], sizeof nom, nom);
}

void relever_reperes(const WCHAR *texte, Reperes *r)
{
    r->nombre = 0;
    for (const WCHAR *c = wcschr(texte, L'{'); c; c = wcschr(c + 1, L'{')) {
        const WCHAR *fin = wcschr(c, L'}');
        char nom[32] = "";
        for (const WCHAR *x = c + 1; fin && x < fin && x - c < 32; x++)
            nom[x - c - 1] = *x < 128 ? (char)*x : '?';
        noter_repere(r, nom, strlen(nom));
    }
}

int memes_reperes(const Reperes *a, const Reperes *b)
{
    int memes = a->nombre == b->nombre;
    for (int i = 0; i < a->nombre; i++)
        memes = memes && contient(b, a->noms[i]);
    return memes;
}

// --- Contrôle

// Le premier début qui convient ; le dernier vaut pour tous les autres textes
static const struct {
    const char *debut;
    unsigned maximum;
} LONGUEURS[] = { { "language", 40 }, { "button.", 60 }, { "status.", 90 }, { "notice.", 200 }, { "files.", 200 },
                  { "copy.", 200 },   { "", 300 } };

int chercher_nom(const Langue *l, const char *nom)
{
    for (int i = 0; i < l->nombre; i++)
        if (strcmp(l->textes[i].nom, nom) == 0)
            return i;
    return -1;
}

void noter_faute(ControleLangue *c, GenreFaute genre, int ligne, const char *nom, unsigned maximum)
{
    if (c->nombre < MAX_FAUTES)
        c->fautes[c->nombre] = (Faute){ genre, ligne, nom, maximum };
    c->nombre++;
}

static unsigned longueur_admise(const char *nom)
{
    int i = 0;
    while (strncmp(nom, LONGUEURS[i].debut, strlen(LONGUEURS[i].debut)) != 0)
        i++;
    return LONGUEURS[i].maximum;
}

// Renvoie 0 si le texte ne doit pas être montré
static int controler_texte(const TexteNomme *t, const WCHAR *reference, ControleLangue *c)
{
    const int avant = c->nombre;
    const unsigned maximum = longueur_admise(t->nom);
    Reperes ici, attendus;
    relever_reperes(t->texte, &ici);
    relever_reperes(reference, &attendus);
    if (!memes_reperes(&ici, &attendus))
        noter_faute(c, FAUTE_REPERES, t->ligne, t->nom, 0);
    if (wcslen(t->texte) > maximum)
        noter_faute(c, FAUTE_LONGUEUR, t->ligne, t->nom, maximum);
    // Le dessin d'un bouton s'arrête à la première virgule : la suite est pour le Narrateur
    if (strncmp(t->nom, "button.", 7) == 0 && wcschr(t->texte, L','))
        noter_faute(c, FAUTE_VIRGULE, t->ligne, t->nom, 0);
    return c->nombre == avant;
}

void controler_langue(Langue *l, const Langue *reference, ControleLangue *c)
{
    int codage = 0, formes = 0;
    memset(c, 0, sizeof *c);
    c->attendus = reference->nombre;
    for (int i = 0; i < l->nombre; i++) {
        TexteNomme *t = &l->textes[i];
        const int r = chercher_nom(reference, t->nom);
        for (; formes < min(l->nb_fautives, MAX_LIGNES_FAUTIVES) && l->fautives[formes] < t->ligne; formes++)
            noter_faute(c, FAUTE_FORME, l->fautives[formes], NULL, 0);
        if (chercher_nom(l, t->nom) != i)
            noter_faute(c, FAUTE_DOUBLE, t->ligne, t->nom, 0);
        if (r < 0)
            noter_faute(c, FAUTE_INCONNU, t->ligne, t->nom, 0);
        if (!t->texte[0])
            noter_faute(c, FAUTE_VIDE, t->ligne, t->nom, 0);
        if (r < 0 || !t->texte[0])
            continue;
        // Caractère mis par Windows à la place de ce qui n'est pas de l'UTF-8. Dit une seule fois : tout le fichier est en cause.
        if (wcschr(t->texte, 0xFFFD)) {
            if (!codage++)
                noter_faute(c, FAUTE_CODAGE, t->ligne, t->nom, 0);
            t->texte[0] = 0;
        } else if (!controler_texte(t, reference->textes[r].texte, c)) {
            t->texte[0] = 0;
        }
        c->traduits += t->texte[0] && !t->a_faire && chercher_nom(l, t->nom) == i;
    }
    for (; formes < min(l->nb_fautives, MAX_LIGNES_FAUTIVES); formes++)
        noter_faute(c, FAUTE_FORME, l->fautives[formes], NULL, 0);
    c->nombre += l->nb_fautives - formes;
}

void decrire_faute(const Faute *f, WCHAR *texte, size_t taille)
{
    static const char *const CAUSES[NB_GENRES_FAUTES] = {
        [FAUTE_FICHIER] = "translation.unreadable", [FAUTE_CODAGE] = "translation.encoding",
        [FAUTE_FORME] = "translation.format",       [FAUTE_VIDE] = "translation.empty",
        [FAUTE_DOUBLE] = "translation.duplicate",   [FAUTE_INCONNU] = "translation.unknown",
        [FAUTE_REPERES] = "translation.braces",     [FAUTE_LONGUEUR] = "translation.too_long",
        [FAUTE_VIRGULE] = "translation.comma",
    };
    WCHAR cause[320];
    composer_texte(cause, _countof(cause), CAUSES[f->genre], { "maximum", .nombre = f->maximum });
    if (!f->ligne)
        wcsncpy_s(texte, taille, cause, _TRUNCATE);
    else if (!f->nom)
        composer_texte(texte, taille, "translation.line", { "line", .nombre = (unsigned)f->ligne }, { "error", cause });
    else
        composer_texte(texte, taille, "translation.line_name", { "line", .nombre = (unsigned)f->ligne },
                       { "name", .utf8 = f->nom }, { "error", cause });
}
