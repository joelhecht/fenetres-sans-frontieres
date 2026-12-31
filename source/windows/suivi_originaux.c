#include "suivi_originaux.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "fichiers_source.h"

#define PERIODE_SUIVI_MS 1000

typedef struct {
    uint32_t numero_annonce, rang;
    WCHAR *chemin;  // NULL : place libre
    uint64_t taille, taille_vue;  // connue de l'autre poste, et vue au dernier passage
    int64_t date, date_vue;
    int a_redire;
} Original;

static Original originaux[MAX_ORIGINAUX_SUIVIS];
static int prochain;  // place à prendre, celle du plus ancien quand toutes sont occupées
static SRWLOCK verrou = SRWLOCK_INIT;
static HANDLE fil, arret;
static OriginalModifie prevenir_modification;

// Regarde un fichier. Le verrou est rendu pendant la lecture, qui peut durer sur un disque du réseau.
static void regarder(int i)
{
    WCHAR *chemin = NULL;
    AcquireSRWLockShared(&verrou);
    Original vu = originaux[i];
    if (vu.chemin)
        chemin = _wcsdup(vu.chemin);
    ReleaseSRWLockShared(&verrou);
    uint64_t taille = 0;
    int64_t date = 0;
    int present = chemin && lire_taille_et_date(chemin, &taille, &date);
    free(chemin);
    // Absent : peut-être un programme qui le remplace. S'il a vraiment disparu, l'autre poste garde sa version.
    if (!present)
        return;
    int prevenir = 0;
    AcquireSRWLockExclusive(&verrou);
    Original *o = &originaux[i];
    // Repris entre-temps pour un autre fichier, ou remplacé par la version de l'autre poste : au prochain passage
    if (o->chemin && o->numero_annonce == vu.numero_annonce && o->rang == vu.rang && o->taille == vu.taille &&
        o->date == vu.date) {
        int stable = taille == o->taille_vue && date == o->date_vue;
        prevenir = stable && (o->a_redire || taille != o->taille || date != o->date);
        o->taille_vue = taille;
        o->date_vue = date;
        if (prevenir) {
            o->taille = taille;
            o->date = date;
            o->a_redire = 0;
        }
    }
    ReleaseSRWLockExclusive(&verrou);
    if (prevenir)
        prevenir_modification(vu.numero_annonce, vu.rang);
}

static DWORD WINAPI suivre(LPVOID parametre)
{
    (void)parametre;
    while (WaitForSingleObject(arret, PERIODE_SUIVI_MS) == WAIT_TIMEOUT)
        for (int i = 0; i < MAX_ORIGINAUX_SUIVIS && WaitForSingleObject(arret, 0) == WAIT_TIMEOUT; i++)
            regarder(i);
    return 0;
}

void preparer_suivi_originaux(OriginalModifie prevenir)
{
    prevenir_modification = prevenir;
}

void suivre_original(uint32_t numero_annonce, uint32_t rang, const WCHAR *chemin, uint64_t taille, int64_t date_ecriture)
{
    if (!prevenir_modification)
        return;
    AcquireSRWLockExclusive(&verrou);
    Original *o = NULL;
    for (int i = 0; i < MAX_ORIGINAUX_SUIVIS && !o; i++)
        if (originaux[i].chemin && originaux[i].numero_annonce == numero_annonce && originaux[i].rang == rang)
            o = &originaux[i];
    if (!o) {
        o = &originaux[prochain];
        prochain = (prochain + 1) % MAX_ORIGINAUX_SUIVIS;
        free(o->chemin);
        memset(o, 0, sizeof *o);
        o->numero_annonce = numero_annonce;
        o->rang = rang;
        o->chemin = _wcsdup(chemin);
    }
    o->taille = o->taille_vue = taille;
    o->date = o->date_vue = date_ecriture;
    // Le fil ne démarre qu'au premier fichier suivi
    if (!fil && (arret || (arret = CreateEventW(NULL, TRUE, FALSE, NULL)) != NULL))
        fil = CreateThread(NULL, 0, suivre, NULL, 0, NULL);
    ReleaseSRWLockExclusive(&verrou);
}

void deplacer_suivis(const WCHAR *ancien, const WCHAR *nouveau)
{
    AcquireSRWLockExclusive(&verrou);
    for (int i = 0; i < MAX_ORIGINAUX_SUIVIS; i++)
        if (originaux[i].chemin)
            deplacer_chemin(&originaux[i].chemin, ancien, nouveau);
    ReleaseSRWLockExclusive(&verrou);
}

void redire_originaux(void)
{
    AcquireSRWLockExclusive(&verrou);
    for (int i = 0; i < MAX_ORIGINAUX_SUIVIS; i++)
        originaux[i].a_redire = originaux[i].chemin != NULL;
    ReleaseSRWLockExclusive(&verrou);
}

void arreter_suivi_originaux(void)
{
    if (fil) {
        SetEvent(arret);
        WaitForSingleObject(fil, INFINITE);
        CloseHandle(fil);
    }
    if (arret)
        CloseHandle(arret);
    fil = arret = NULL;
    prevenir_modification = NULL;
    for (int i = 0; i < MAX_ORIGINAUX_SUIVIS; i++)
        free(originaux[i].chemin);
    memset(originaux, 0, sizeof originaux);
    prochain = 0;
}
