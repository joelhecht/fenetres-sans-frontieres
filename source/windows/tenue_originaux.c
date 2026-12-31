#include "tenue_originaux.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "fichiers_source.h"

typedef struct TenueIci {
    struct TenueIci *suivante;
    TenueOriginal tenue;
    HANDLE fichier;  // NULL : pas tenu, un programme d'ici l'empêche ou il est lâché
    int lache;
    WCHAR *chemin;
} TenueIci;

static TenueIci *tenues;
// Pris aussi par le fil de la liaison pendant une coupure : aucun fichier n'est ouvert en le tenant
static SRWLOCK verrou = SRWLOCK_INIT;

static TenueIci **chercher(uint32_t numero_annonce, uint32_t rang)
{
    TenueIci **t = &tenues;
    while (*t && ((*t)->tenue.numero_annonce != numero_annonce || (*t)->tenue.rang != rang))
        t = &(*t)->suivante;
    return t;
}

static void fermer(TenueIci *t)
{
    if (t->fichier)
        CloseHandle(t->fichier);
    t->fichier = NULL;
}

static void essayer_de_tenir(uint32_t numero_annonce, uint32_t rang)
{
    WCHAR *chemin = NULL;
    uint32_t interdits = 0;
    AcquireSRWLockExclusive(&verrou);
    TenueIci *t = *chercher(numero_annonce, rang);
    if (t && !t->fichier && !t->lache) {
        chemin = _wcsdup(t->chemin);
        interdits = t->tenue.interdits;
    }
    ReleaseSRWLockExclusive(&verrou);
    if (!chemin)
        return;
    DWORD partage = FILE_SHARE_READ | (interdits & INTERDIT_ECRIRE ? 0 : FILE_SHARE_WRITE) |
                    (interdits & INTERDIT_EFFACER ? 0 : FILE_SHARE_DELETE);
    HANDLE f = CreateFileW(chemin, GENERIC_READ, partage, NULL, OPEN_EXISTING, 0, NULL);
    free(chemin);
    if (f == INVALID_HANDLE_VALUE)
        return;
    // Rendu ou changé pendant l'ouverture : elle ne vaut plus rien
    AcquireSRWLockExclusive(&verrou);
    t = *chercher(numero_annonce, rang);
    if (t && !t->fichier && !t->lache && t->tenue.interdits == interdits) {
        t->fichier = f;
        f = NULL;
    }
    ReleaseSRWLockExclusive(&verrou);
    if (f)
        CloseHandle(f);
}

void tenir_original(const TenueOriginal *tenue, const WCHAR *chemin)
{
    AcquireSRWLockExclusive(&verrou);
    TenueIci **place = chercher(tenue->numero_annonce, tenue->rang), *t = *place;
    // Redit à la reprise : déjà tenu ainsi, il ne doit pas être lâché, même un instant
    if (t && t->tenue.interdits != tenue->interdits)
        fermer(t);
    if (t && !tenue->interdits) {
        *place = t->suivante;
        free(t->chemin);
        free(t);
    } else if (!t && tenue->interdits && chemin) {
        t = calloc(1, sizeof *t);
        if (t && (t->chemin = _wcsdup(chemin)) != NULL) {
            t->suivante = tenues;
            tenues = t;
        } else {
            free(t);
            t = NULL;
        }
    }
    if (t && tenue->interdits)
        t->tenue = *tenue;
    ReleaseSRWLockExclusive(&verrou);
    if (tenue->interdits)
        essayer_de_tenir(tenue->numero_annonce, tenue->rang);
}

int retenter_tenues(void)
{
    // Une copie de la liste : les fichiers s'ouvrent sans le verrou
    int nombre = 0, attendent = 0;
    AcquireSRWLockShared(&verrou);
    for (TenueIci *t = tenues; t; t = t->suivante)
        nombre += !t->fichier && !t->lache;
    TenueOriginal *a_tenir = nombre ? malloc((size_t)nombre * sizeof *a_tenir) : NULL;
    nombre = 0;
    for (TenueIci *t = tenues; t && a_tenir; t = t->suivante)
        if (!t->fichier && !t->lache)
            a_tenir[nombre++] = t->tenue;
    ReleaseSRWLockShared(&verrou);
    for (int i = 0; i < nombre; i++)
        essayer_de_tenir(a_tenir[i].numero_annonce, a_tenir[i].rang);
    free(a_tenir);
    AcquireSRWLockShared(&verrou);
    for (TenueIci *t = tenues; t; t = t->suivante)
        attendent += !t->fichier;
    ReleaseSRWLockShared(&verrou);
    return attendent;
}

static void changer_lache(uint32_t numero_annonce, uint32_t rang, int lache)
{
    AcquireSRWLockExclusive(&verrou);
    TenueIci *t = *chercher(numero_annonce, rang);
    if (t) {
        t->lache = lache;
        if (lache)
            fermer(t);
    }
    ReleaseSRWLockExclusive(&verrou);
}

void lacher_original(uint32_t numero_annonce, uint32_t rang)
{
    changer_lache(numero_annonce, rang, 1);
}

void reprendre_original(uint32_t numero_annonce, uint32_t rang)
{
    changer_lache(numero_annonce, rang, 0);
    essayer_de_tenir(numero_annonce, rang);
}

void lacher_tenues_dans(const WCHAR *ancien)
{
    AcquireSRWLockExclusive(&verrou);
    for (TenueIci *t = tenues; t; t = t->suivante)
        if (est_dans_le_dossier(t->chemin, ancien)) {
            t->lache = 1;
            fermer(t);
        }
    ReleaseSRWLockExclusive(&verrou);
}

void reprendre_tenues_dans(const WCHAR *ancien, const WCHAR *nouveau)
{
    AcquireSRWLockExclusive(&verrou);
    for (TenueIci *t = tenues; t; t = t->suivante)
        if (est_dans_le_dossier(t->chemin, ancien)) {
            t->lache = 0;
            if (nouveau)
                deplacer_chemin(&t->chemin, ancien, nouveau);
        }
    ReleaseSRWLockExclusive(&verrou);
    retenter_tenues();
}

void oublier_tenues_dans(const WCHAR *chemin)
{
    AcquireSRWLockExclusive(&verrou);
    for (TenueIci **place = &tenues; *place;) {
        TenueIci *t = *place;
        if (!est_dans_le_dossier(t->chemin, chemin)) {
            place = &t->suivante;
            continue;
        }
        *place = t->suivante;
        fermer(t);
        free(t->chemin);
        free(t);
    }
    ReleaseSRWLockExclusive(&verrou);
}

void rendre_originaux(void)
{
    int nombre = 0;
    AcquireSRWLockExclusive(&verrou);
    while (tenues) {
        TenueIci *t = tenues;
        tenues = t->suivante;
        fermer(t);
        free(t->chemin);
        free(t);
        nombre++;
    }
    ReleaseSRWLockExclusive(&verrou);
    if (nombre)
        printf("Fichiers tenus pour l'autre poste : %d rendu(s)\n", nombre);
}
