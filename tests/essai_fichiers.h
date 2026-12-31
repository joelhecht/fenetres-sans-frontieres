// Pour les essais des fichiers à la demande sur un seul poste : l'autre poste est joué par des appels directs,
// avec les vrais messages, et le vrai code qui écrit chez le poste d'origine.
#ifndef ESSAI_FICHIERS_H
#define ESSAI_FICHIERS_H

#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "ecriture_source.h"
#include "fichiers_demande.h"
#include "fichiers_source.h"

static int echecs;
#define VERIFIER(condition) \
    do { \
        if (!(condition)) { \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            echecs++; \
        } \
    } while (0)

#define NUMERO 7
#define ATTENTE_MS 6000
#define SILENCE_MS 1200  // assez pour voir qu'un élément n'est pas envoyé

static FichiersSource source;
static SRWLOCK verrou_source = SRWLOCK_INIT;
static volatile LONG coupee, perdre_reponse, interrompre;
static volatile LONG demandes, lectures, non_renvoyes, derniere_cause, dernier_geste;

static void noter_non_renvoye(const char *chemin, uint32_t cause, uint32_t geste)
{
    printf("avis : %s (cause %u, geste %u)\n", chemin, cause, geste);
    InterlockedExchange(&dernier_geste, (LONG)geste);
    InterlockedExchange(&derniere_cause, (LONG)cause);
    InterlockedIncrement(&non_renvoyes);
}

static int64_t servir(uint32_t numero, uint32_t rang, uint64_t position, uint8_t *tampon, uint32_t taille)
{
    InterlockedIncrement(&lectures);
    AcquireSRWLockExclusive(&verrou_source);
    int64_t lus = numero == NUMERO && source_inchangee(&source, rang)
                      ? lire_tranche_source(&source, rang, position, tampon, taille) : -1;
    ReleaseSRWLockExclusive(&verrou_source);
    return lus;
}

static EtatRenvoi renvoyer(const TrancheModifiee *tranche)
{
    static uint8_t message[TAILLE_ENTETE_TRANCHE_MODIFIEE + TAILLE_MAX_TRANCHE_MODIFIEE];
    TrancheModifiee lue;
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    if (coupee)
        return RENVOI_LIAISON_COUPEE;
    ecrire_entete_tranche_modifiee(tranche, message);
    memcpy(message + TAILLE_ENTETE_TRANCHE_MODIFIEE, tranche->octets, tranche->taille);
    AcquireSRWLockExclusive(&verrou_source);
    if (lire_tranche_modifiee(message, TAILLE_ENTETE_TRANCHE_MODIFIEE + tranche->taille, &lue) &&
        lue.numero_annonce == NUMERO)
        etat = ecrire_tranche_source(&source, &lue);
    ReleaseSRWLockExclusive(&verrou_source);
    // La liaison tombe au milieu de l'envoi
    if (etat == RENVOI_SUITE && InterlockedExchange(&interrompre, 0))
        return RENVOI_LIAISON_COUPEE;
    // Écrit là-bas, mais la réponse n'arrive pas
    return etat == RENVOI_FAIT && InterlockedExchange(&perdre_reponse, 0) ? RENVOI_LIAISON_COUPEE : etat;
}

static EtatRenvoi creer(const ElementCree *element, uint32_t *rang)
{
    uint8_t message[TAILLE_MAX_ELEMENT_CREE];
    ElementCree lu;
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    if (coupee)
        return RENVOI_LIAISON_COUPEE;
    InterlockedIncrement(&demandes);
    size_t taille = ecrire_element_cree(element, message);
    AcquireSRWLockExclusive(&verrou_source);
    if (lire_element_cree(message, taille, &lu) && lu.numero_annonce == NUMERO)
        etat = creer_element_source(&source, &lu, rang);
    ReleaseSRWLockExclusive(&verrou_source);
    printf("création de « %s » : %d\n", element->nom, etat);
    return etat;
}

static inline int ecrire(const WCHAR *chemin, const void *octets, size_t taille)
{
    FILE *f = _wfopen(chemin, L"wb");
    int bon = f && fwrite(octets, 1, taille, f) == taille;
    if (f)
        fclose(f);
    return bon;
}

static inline int contient(const WCHAR *chemin, const void *octets, size_t taille)
{
    FILE *f = _wfopen(chemin, L"rb");
    char *lu = malloc(taille + 1);
    int juste = f && lu && fread(lu, 1, taille + 1, f) == taille && !memcmp(lu, octets, taille);
    free(lu);
    if (f)
        fclose(f);
    return juste;
}

static inline int existe(const WCHAR *chemin)
{
    return GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES;
}

static inline int arrive(const WCHAR *chemin, const void *octets, size_t taille)
{
    for (int i = 0; i < ATTENTE_MS / 50 && !contient(chemin, octets, taille); i++)
        Sleep(50);
    return contient(chemin, octets, taille);
}

static inline int dossier_arrive(const WCHAR *chemin)
{
    for (int i = 0; i < ATTENTE_MS / 50 && !existe(chemin); i++)
        Sleep(50);
    DWORD a = GetFileAttributesW(chemin);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Le fichier d'ici est remis au rang de fichier à la demande, juste après la réponse
static inline int devient_intact(const WCHAR *chemin)
{
    for (int i = 0; i < 40; i++) {
        WIN32_FIND_DATAW d;
        HANDLE r = FindFirstFileW(chemin, &d);
        if (r != INVALID_HANDLE_VALUE) {
            FindClose(r);
            if (est_fichier_intact(&d))
                return 1;
        }
        Sleep(50);
    }
    return 0;
}

static inline int attendre_avis(LONG avant)
{
    for (int i = 0; i < ATTENTE_MS / 50 && non_renvoyes == avant; i++)
        Sleep(50);
    return non_renvoyes == avant + 1;
}

// Chemin d'un élément dans le dossier d'origine (la) et dans celui posé ici (ici)
static WCHAR la[MAX_PATH], ici[MAX_PATH], base_la[MAX_PATH], base_ici[MAX_PATH];
static inline void viser(const WCHAR *relatif)
{
    swprintf(la, MAX_PATH, L"%ls\\%ls", base_la, relatif);
    swprintf(ici, MAX_PATH, L"%ls\\%ls", base_ici, relatif);
}

static inline void vider_arbre(const WCHAR *dossier)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    swprintf(chemin, MAX_PATH, L"%ls\\*", dossier);
    HANDLE r = FindFirstFileW(chemin, &d);
    if (r != INVALID_HANDLE_VALUE) {
        do {
            swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, d.cFileName);
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
                continue;
            if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                vider_arbre(chemin);
                RemoveDirectoryW(chemin);
            } else {
                DeleteFileW(chemin);
            }
        } while (FindNextFileW(r, &d));
        FindClose(r);
    }
}

#endif
