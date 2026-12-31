#include "fichiers_source.h"

#include <shlobj.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define ECART_1601_1970 116444736000000000LL
// Chemin complet sur ce poste, préfixe des chemins longs compris
#define TAILLE_MAX_CHEMIN_LOCAL 32768

static int64_t microsecondes_1970(FILETIME date)
{
    ULARGE_INTEGER valeur = { .LowPart = date.dwLowDateTime, .HighPart = date.dwHighDateTime };
    return ((int64_t)valeur.QuadPart - ECART_1601_1970) / 10;
}

// Ajoute une entrée ; renvoie 0 si la liste est pleine ou la mémoire manque
static int ajouter(FichiersSource *s, uint32_t *capacite, const WCHAR *complet, const WCHAR *relatif,
                   const WIN32_FIND_DATAW *donnees)
{
    if (s->nombre >= MAX_FICHIERS_PRESSE_PAPIERS)
        return 0;
    if (s->nombre == *capacite) {
        uint32_t nouvelle = *capacite ? *capacite * 2 : 64;
        FichierCopie *f = realloc(s->fichiers, nouvelle * sizeof *f);
        if (!f)
            return 0;
        s->fichiers = f;
        WCHAR **c = realloc(s->chemins, nouvelle * sizeof *c);
        if (!c)
            return 0;
        s->chemins = c;
        *capacite = nouvelle;
    }
    char utf8[TAILLE_MAX_CHEMIN_FICHIER];
    int n = WideCharToMultiByte(CP_UTF8, 0, relatif, -1, utf8, sizeof utf8, NULL, NULL);
    if (n <= 0) {
        printf("Presse-papiers : « %ls » écarté, chemin trop long\n", relatif);
        return 1;
    }
    for (char *p = utf8; *p; p++)
        if (*p == '\\')
            *p = '/';
    if (!chemin_relatif_valide(utf8, strlen(utf8))) {
        printf("Presse-papiers : « %s » écarté, nom refusé\n", utf8);
        return 1;
    }
    FichierCopie *f = &s->fichiers[s->nombre];
    f->dossier = (donnees->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    f->taille = f->dossier ? 0 : ((uint64_t)donnees->nFileSizeHigh << 32) | donnees->nFileSizeLow;
    f->date_ecriture = microsecondes_1970(donnees->ftLastWriteTime);
    f->chemin = _strdup(utf8);
    f->chemin_source = NULL;
    s->chemins[s->nombre] = _wcsdup(complet);
    if (!f->chemin || !s->chemins[s->nombre]) {
        free(f->chemin);
        free(s->chemins[s->nombre]);
        return 0;
    }
    s->nombre++;
    return 1;
}

// Ajoute l'élément, puis, pour un dossier, son contenu
static int parcourir(FichiersSource *s, uint32_t *capacite, const WCHAR *complet, const WCHAR *relatif,
                     const WIN32_FIND_DATAW *donnees)
{
    if (!ajouter(s, capacite, complet, relatif, donnees))
        return 0;
    if (!(donnees->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return 1;
    if (donnees->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        printf("Presse-papiers : contenu de « %ls » non suivi (lien ou point de montage)\n", relatif);
        return 1;
    }
    WCHAR *motif = malloc(TAILLE_MAX_CHEMIN_LOCAL * sizeof(WCHAR));
    WCHAR *enfant = malloc(TAILLE_MAX_CHEMIN_LOCAL * sizeof(WCHAR));
    WCHAR *enfant_relatif = malloc(TAILLE_MAX_CHEMIN_LOCAL * sizeof(WCHAR));
    int reussi = motif && enfant && enfant_relatif;
    if (reussi && swprintf(motif, TAILLE_MAX_CHEMIN_LOCAL, L"%ls\\*", complet) > 0) {
        WIN32_FIND_DATAW trouve;
        HANDLE recherche = FindFirstFileExW(motif, FindExInfoBasic, &trouve, FindExSearchNameMatch, NULL,
                                            FIND_FIRST_EX_LARGE_FETCH);
        if (recherche != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(trouve.cFileName, L".") == 0 || wcscmp(trouve.cFileName, L"..") == 0)
                    continue;
                if (swprintf(enfant, TAILLE_MAX_CHEMIN_LOCAL, L"%ls\\%ls", complet, trouve.cFileName) < 0 ||
                    swprintf(enfant_relatif, TAILLE_MAX_CHEMIN_LOCAL, L"%ls\\%ls", relatif, trouve.cFileName) < 0)
                    continue;
                reussi = parcourir(s, capacite, enfant, enfant_relatif, &trouve);
            } while (reussi && FindNextFileW(recherche, &trouve));
            FindClose(recherche);
        }
    }
    free(motif);
    free(enfant);
    free(enfant_relatif);
    return reussi;
}

// Chemin d'origine de complet (FichierCopie.chemin_source), à libérer, ou NULL : « C:\rep\x » devient « C/rep/x »
static char *chemin_source_de(const WCHAR *complet)
{
    char utf8[TAILLE_MAX_CHEMIN_FICHIER];
    if (!wcsncmp(complet, L"\\\\?\\", 4))
        complet += 4;
    while (*complet == L'\\')
        complet++;
    if (WideCharToMultiByte(CP_UTF8, 0, complet, -1, utf8, sizeof utf8, NULL, NULL) <= 0)
        return NULL;
    if (utf8[0] && utf8[1] == ':')
        memmove(utf8 + 1, utf8 + 2, strlen(utf8 + 2) + 1);
    for (char *p = utf8; *p; p++)
        if (*p == '\\')
            *p = '/';
    return chemin_relatif_valide(utf8, strlen(utf8)) ? _strdup(utf8) : NULL;
}

static AvisNonDonne avertir_non_donne;

void annoncer_non_donnes(AvisNonDonne avertir)
{
    avertir_non_donne = avertir;
}

static void avertir(const WCHAR *chemin, RefusDeDon refus)
{
    char utf8[MAX_PATH * 3];
    if (avertir_non_donne && WideCharToMultiByte(CP_UTF8, 0, chemin, -1, utf8, sizeof utf8, NULL, NULL) > 0)
        avertir_non_donne(utf8, refus);
}

int lister_fichiers_source(const uint8_t *bloc, size_t taille, FichiersSource *source)
{
    memset(source, 0, sizeof *source);
    source->ouvert = INVALID_HANDLE_VALUE;
    DROPFILES entete;
    if (taille < sizeof entete)
        return 0;
    memcpy(&entete, bloc, sizeof entete);
    // Liste de chemins terminés par un zéro, finie par un zéro de plus ; en Unicode depuis longtemps
    if (!entete.fWide || entete.pFiles < sizeof entete || entete.pFiles >= taille)
        return 0;
    const WCHAR *p = (const WCHAR *)(bloc + entete.pFiles);
    size_t reste = (taille - entete.pFiles) / sizeof(WCHAR);
    uint32_t capacite = 0;
    int reussi = 1;
    const WCHAR *refuse = NULL;
    RefusDeDon raison = DON_PERMIS;
    while (reste > 0 && *p && reussi) {
        size_t longueur = wcsnlen(p, reste);
        if (longueur == reste)
            break;
        WIN32_FILE_ATTRIBUTE_DATA attributs;
        RefusDeDon refus = DON_PERMIS;
        const int trouve = GetFileAttributesExW(p, GetFileExInfoStandard, &attributs);
        if (trouve && (attributs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            refus = refus_du_dossier(p);
        if (refus != DON_PERMIS) {
            printf("Presse-papiers : « %ls » refusé, %s\n", p,
                   refus == DON_REFUSE_RACINE ? "lecteur entier" : "dossier sensible");
            if (!refuse) {
                refuse = p;
                raison = refus;
            }
        } else if (trouve) {
            WIN32_FIND_DATAW donnees = { .dwFileAttributes = attributs.dwFileAttributes,
                                         .ftLastWriteTime = attributs.ftLastWriteTime,
                                         .nFileSizeHigh = attributs.nFileSizeHigh,
                                         .nFileSizeLow = attributs.nFileSizeLow };
            // Nom collé chez l'autre poste : le dernier élément du chemin
            const WCHAR *nom = wcsrchr(p, L'\\');
            nom = nom && nom[1] ? nom + 1 : p;
            uint32_t rang = source->nombre;
            reussi = parcourir(source, &capacite, p, nom, &donnees);
            if (!reussi) {
                refuse = p;
                raison = DON_REFUSE_TROP;
            }
            if (reussi && source->nombre > rang)
                source->fichiers[rang].chemin_source = chemin_source_de(p);
        } else {
            printf("Presse-papiers : « %ls » introuvable (erreur %lu)\n", p, GetLastError());
        }
        p += longueur + 1;
        reste -= longueur + 1;
    }
    if (!reussi) {
        printf("Presse-papiers : liste des fichiers abandonnée (plus de %u éléments, ou mémoire insuffisante)\n",
               MAX_FICHIERS_PRESSE_PAPIERS);
        liberer_fichiers_source(source);
    }
    if (refuse)
        avertir(refuse, raison);
    if (refuse && !source->nombre)
        reussi = 0;
    source->nombre_donnes = source->nombre;
    return reussi;
}

int rang_du_chemin(const FichiersSource *s, const WCHAR *complet, uint32_t *rang)
{
    for (uint32_t i = 0; i < s->nombre; i++)
        if (CompareStringOrdinal(s->chemins[i], -1, complet, -1, TRUE) == CSTR_EQUAL) {
            *rang = i;
            return 1;
        }
    return 0;
}

int ajouter_a_la_source(FichiersSource *s, uint32_t rang_dossier, const WCHAR *complet, const char *nom, int dossier,
                        uint32_t *rang)
{
    if (rang_du_chemin(s, complet, rang))
        return !s->fichiers[*rang].dossier == !dossier;
    char chemin[TAILLE_MAX_CHEMIN_FICHIER];
    int n = snprintf(chemin, sizeof chemin, "%s/%s", s->fichiers[rang_dossier].chemin, nom);
    if (s->nombre >= MAX_FICHIERS_PRESSE_PAPIERS || n < 0 || n >= (int)sizeof chemin)
        return 0;
    FichierCopie *f = realloc(s->fichiers, (s->nombre + 1) * sizeof *f);
    if (!f)
        return 0;
    s->fichiers = f;
    WCHAR **c = realloc(s->chemins, (s->nombre + 1) * sizeof *c);
    if (!c)
        return 0;
    s->chemins = c;
    f[s->nombre] = (FichierCopie){ .chemin = _strdup(chemin), .dossier = dossier != 0 };
    c[s->nombre] = _wcsdup(complet);
    if (!f[s->nombre].chemin || !c[s->nombre]) {
        free(f[s->nombre].chemin);
        free(c[s->nombre]);
        return 0;
    }
    *rang = s->nombre++;
    return 1;
}

int chemin_enfant(const WCHAR *dossier, const char *nom, WCHAR complet[MAX_PATH])
{
    WCHAR large[TAILLE_MAX_NOM_ELEMENT], entendu[MAX_PATH];
    size_t longueur = wcslen(dossier);
    const WCHAR *barre = longueur && dossier[longueur - 1] == L'\\' ? L"" : L"\\";
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, nom, -1, large, TAILLE_MAX_NOM_ELEMENT) <= 0 ||
        swprintf(complet, MAX_PATH, L"%ls%ls%ls", dossier, barre, large) < 0)
        return 0;
    DWORD n = GetFullPathNameW(complet, MAX_PATH, entendu, NULL);
    return n && n < MAX_PATH && !wcscmp(complet, entendu);
}

int est_dans_le_dossier(const WCHAR *chemin, const WCHAR *dossier)
{
    size_t n = wcslen(dossier);
    return wcslen(chemin) >= n && CompareStringOrdinal(chemin, (int)n, dossier, (int)n, TRUE) == CSTR_EQUAL &&
           (!chemin[n] || chemin[n] == L'\\');
}

void deplacer_chemin(WCHAR **chemin, const WCHAR *ancien, const WCHAR *nouveau)
{
    if (!est_dans_le_dossier(*chemin, ancien))
        return;
    const WCHAR *reste = *chemin + wcslen(ancien);
    size_t taille = wcslen(nouveau) + wcslen(reste) + 1;
    WCHAR *deplace = malloc(taille * sizeof *deplace);
    if (!deplace)
        return;
    swprintf(deplace, taille, L"%ls%ls", nouveau, reste);
    free(*chemin);
    *chemin = deplace;
}

void deplacer_dans_la_liste(FichiersSource *source, const WCHAR *ancien, const WCHAR *nouveau)
{
    for (uint32_t i = 0; i < source->nombre; i++)
        deplacer_chemin(&source->chemins[i], ancien, nouveau);
}

void liberer_fichiers_source(FichiersSource *source)
{
    if (source->ouvert != INVALID_HANDLE_VALUE && source->ouvert != NULL)
        CloseHandle(source->ouvert);
    for (uint32_t i = 0; i < source->nombre; i++) {
        free(source->fichiers[i].chemin);
        free(source->fichiers[i].chemin_source);
        free(source->chemins[i]);
    }
    free(source->fichiers);
    free(source->chemins);
    memset(source, 0, sizeof *source);
    source->ouvert = INVALID_HANDLE_VALUE;
}

int lire_taille_et_date(const WCHAR *chemin, uint64_t *taille, int64_t *date_ecriture)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(chemin, GetFileExInfoStandard, &a))
        return 0;
    *taille = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    *date_ecriture = microsecondes_1970(a.ftLastWriteTime);
    return 1;
}

int source_inchangee(const FichiersSource *source, uint32_t rang)
{
    uint64_t taille;
    int64_t date;
    return rang < source->nombre && lire_taille_et_date(source->chemins[rang], &taille, &date) &&
           taille == source->fichiers[rang].taille && date == source->fichiers[rang].date_ecriture;
}

int relire_source(FichiersSource *source, uint32_t rang)
{
    if (rang >= source->nombre || !lire_taille_et_date(source->chemins[rang], &source->fichiers[rang].taille,
                                                       &source->fichiers[rang].date_ecriture))
        return 0;
    // Un programme a pu le remplacer : celui qui est ouvert serait l'ancien
    if (source->rang_ouvert == rang)
        fermer_source(source);
    return 1;
}

void fermer_source(FichiersSource *source)
{
    if (source->ouvert != INVALID_HANDLE_VALUE && source->ouvert != NULL)
        CloseHandle(source->ouvert);
    source->ouvert = INVALID_HANDLE_VALUE;
}

int64_t lire_tranche_source(FichiersSource *source, uint32_t rang, uint64_t position, uint8_t *tampon,
                            uint32_t taille)
{
    if (rang >= source->nombre || source->fichiers[rang].dossier)
        return -1;
    if (source->ouvert == INVALID_HANDLE_VALUE || source->rang_ouvert != rang) {
        if (source->ouvert != INVALID_HANDLE_VALUE)
            CloseHandle(source->ouvert);
        // Le fichier peut être ouvert ailleurs, même en écriture : on le lit tel qu'il est
        source->ouvert = CreateFileW(source->chemins[rang], GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                     FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        source->rang_ouvert = rang;
        if (source->ouvert == INVALID_HANDLE_VALUE) {
            printf("Presse-papiers : « %ls » illisible (erreur %lu)\n", source->chemins[rang], GetLastError());
            return -1;
        }
    }
    LARGE_INTEGER deplacement = { .QuadPart = (LONGLONG)position };
    DWORD lus = 0;
    if (!SetFilePointerEx(source->ouvert, deplacement, NULL, FILE_BEGIN) ||
        !ReadFile(source->ouvert, tampon, taille, &lus, NULL))
        return -1;
    if (lus < taille || position + lus >= source->fichiers[rang].taille)
        fermer_source(source);
    return lus;
}
