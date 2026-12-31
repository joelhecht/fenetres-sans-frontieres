#include "mise_en_place.h"

#include <stdio.h>
#include <wchar.h>

#define ESSAIS_REMPLACEMENT 50  // un tous les 100 ms : un programme arrêté peut rester pris un court moment

static int chemin(WCHAR sortie[MAX_PATH], const WCHAR *dossier, const WCHAR *nom, const WCHAR *suite)
{
    return swprintf(sortie, MAX_PATH, L"%ls\\%ls%ls", dossier, nom, suite) > 0;
}

static int existe(const WCHAR *fichier)
{
    return GetFileAttributesW(fichier) != INVALID_FILE_ATTRIBUTES;
}

// Écrit sur le disque avant de rendre la main : après une coupure de courant, le fichier est entier ou absent
static int ecrire_nouveau(const WCHAR *fichier, const void *octets, DWORD taille)
{
    HANDLE f = CreateFileW(fichier, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    DWORD ecrits = 0;
    int ecrit = WriteFile(f, octets, taille, &ecrits, NULL) && ecrits == taille && FlushFileBuffers(f);
    CloseHandle(f);
    return ecrit;
}

static int garder(const WCHAR *fichier, const WCHAR *copie)
{
    if (!existe(fichier))
        return 1;
    if (!CopyFileW(fichier, copie, FALSE))
        return 0;
    HANDLE f = CreateFileW(copie, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    int ecrit = FlushFileBuffers(f);
    CloseHandle(f);
    return ecrit;
}

// source prend la place de cible, d'un coup. Un programme qui reste ouvert est d'abord renommé.
static int remplacer(const WCHAR *source, const WCHAR *cible, int reste_ouvert)
{
    int essais = reste_ouvert ? 1 : ESSAIS_REMPLACEMENT;
    for (int essai = 0; essai < essais; essai++) {
        if (essai)
            Sleep(100);
        if (MoveFileExW(source, cible, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return 1;
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED)
            return 0;
    }
    WCHAR ecarte[MAX_PATH];
    if (swprintf(ecarte, MAX_PATH, L"%ls" SUFFIXE_ECARTE L"%llx", cible, GetTickCount64()) <= 0 ||
        !MoveFileExW(cible, ecarte, MOVEFILE_WRITE_THROUGH))
        return 0;
    if (MoveFileExW(source, cible, MOVEFILE_WRITE_THROUGH))
        return 1;
    MoveFileExW(ecarte, cible, MOVEFILE_WRITE_THROUGH);
    return 0;
}

// Retire ce qui reste de l'opération, ou d'une autre, interrompue
static void nettoyer(const MiseEnPlace *m)
{
    WCHAR fichier[MAX_PATH];
    for (int k = 0; k < m->nb_programmes; k++) {
        const WCHAR *nom = m->programmes[k].nom;
        if (chemin(fichier, m->dossier, nom, L".nouveau"))
            DeleteFileW(fichier);
        if (chemin(fichier, m->dossier, nom, L".ancien"))
            DeleteFileW(fichier);
    }
    for (int k = 0; k < m->nb_reglages; k++)
        if (chemin(fichier, m->dossier_reglages, m->reglages[k], L".ancien"))
            DeleteFileW(fichier);
}

// Tout ce qui peut échouer sans rien changer à la version en place, avant d'arrêter le service
static const char *preparer(const MiseEnPlace *m)
{
    WCHAR en_place[MAX_PATH], nouveau[MAX_PATH], ancien[MAX_PATH];
    for (int k = 0; k < m->nb_programmes; k++) {
        const ProgrammeNouveau *p = &m->programmes[k];
        if (!chemin(en_place, m->dossier, p->nom, L"") || !chemin(nouveau, m->dossier, p->nom, L".nouveau") ||
            !chemin(ancien, m->dossier, p->nom, L".ancien"))
            return "chemin des programmes trop long";
        if (!ecrire_nouveau(nouveau, p->octets, p->taille))
            return "écriture des nouveaux programmes impossible";
        if (!garder(en_place, ancien))
            return "copie de l'ancienne version impossible";
    }
    for (int k = 0; k < m->nb_reglages; k++)
        if (!chemin(en_place, m->dossier_reglages, m->reglages[k], L"") ||
            !chemin(ancien, m->dossier_reglages, m->reglages[k], L".ancien") || !garder(en_place, ancien))
            return "copie des réglages impossible";
    return NULL;
}

static int placer_nouveaux(const MiseEnPlace *m)
{
    WCHAR en_place[MAX_PATH], nouveau[MAX_PATH];
    for (int k = 0; k < m->nb_programmes; k++) {
        chemin(en_place, m->dossier, m->programmes[k].nom, L"");
        chemin(nouveau, m->dossier, m->programmes[k].nom, L".nouveau");
        if (!remplacer(nouveau, en_place, m->programmes[k].reste_ouvert)) {
            printf("Remplacement de %ls impossible (erreur %lu)\n", en_place, GetLastError());
            return 0;
        }
    }
    return 1;
}

// Un fichier que l'ancienne version n'avait pas est retiré
static int remettre(const WCHAR *dossier, const WCHAR *nom, int reste_ouvert)
{
    WCHAR en_place[MAX_PATH], ancien[MAX_PATH];
    chemin(en_place, dossier, nom, L"");
    chemin(ancien, dossier, nom, L".ancien");
    int remis = existe(ancien) ? remplacer(ancien, en_place, reste_ouvert) : !existe(en_place) || DeleteFileW(en_place);
    if (!remis)
        printf("Remise de %ls impossible (erreur %lu)\n", en_place, GetLastError());
    return remis;
}

// Le nouveau programme attend toujours à côté de l'ancien : celui-ci n'a pas bougé, et quelqu'un le tient peut-être
static int jamais_remplace(const MiseEnPlace *m, const WCHAR *nom)
{
    WCHAR en_place[MAX_PATH], nouveau[MAX_PATH];
    chemin(en_place, m->dossier, nom, L"");
    chemin(nouveau, m->dossier, nom, L".nouveau");
    return existe(nouveau) && existe(en_place);
}

static IssueMiseEnPlace revenir(const MiseEnPlace *m)
{
    int remis = 1;
    // Le reste est remis même si l'un des fichiers ne peut pas l'être
    for (int k = 0; k < m->nb_programmes; k++)
        if (!jamais_remplace(m, m->programmes[k].nom))
            remis &= remettre(m->dossier, m->programmes[k].nom, m->programmes[k].reste_ouvert);
    for (int k = 0; k < m->nb_reglages; k++)
        remis &= remettre(m->dossier_reglages, m->reglages[k], 0);
    int demarre = m->demarrer(m->contexte);
    printf("Ancienne version %s, service %s\n", remis ? "remise" : "remise en partie", demarre ? "démarré" : "arrêté");
    // Remise en partie : les copies restent, pour une réparation à la main
    if (remis)
        nettoyer(m);
    return remis && demarre ? MISE_EN_PLACE_ANNULEE : MISE_EN_PLACE_PERDUE;
}

IssueMiseEnPlace mettre_en_place(const MiseEnPlace *m, const char **raison)
{
    nettoyer(m);
    *raison = preparer(m);
    if (*raison) {
        nettoyer(m);
        return MISE_EN_PLACE_ANNULEE;
    }
    if (!m->arreter(m->contexte)) {
        *raison = "le service en place ne s'arrête pas";
        nettoyer(m);
        return m->demarrer(m->contexte) ? MISE_EN_PLACE_ANNULEE : MISE_EN_PLACE_PERDUE;
    }
    if (!placer_nouveaux(m)) {
        *raison = "remplacement des programmes impossible";
        return revenir(m);
    }
    if (!m->demarrer(m->contexte))
        *raison = "la nouvelle version ne démarre pas";
    else if (!m->tient(m->contexte))
        *raison = "la nouvelle version s'arrête aussitôt lancée";
    if (*raison) {
        // Même s'il ne s'arrête pas : ses programmes sont alors écartés
        m->arreter(m->contexte);
        return revenir(m);
    }
    *raison = "";
    nettoyer(m);
    return MISE_EN_PLACE_REUSSIE;
}
