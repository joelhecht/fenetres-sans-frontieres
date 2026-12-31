#include "changement_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "corbeille.h"
#include "ecriture_source.h"
#include "suivi_originaux.h"
#include "tenue_originaux.h"

// Un antivirus tient souvent un fichier un instant : le geste est retenté
#define NB_ESSAIS 10
#define ENTRE_ESSAIS_MS 50

// Ni un fichier que le partage est en train de lire, ni un dossier où il écrit, ne pourraient être renommés ou effacés.
// Un envoi interrompu par une coupure reprend à son début.
static void refermer_listes(ListesDonnees toutes)
{
    abandonner_ecriture_source();
    for (int i = 0; i < toutes.nombre; i++)
        fermer_source(toutes.listes[i]);
}

static int copier_chemin(WCHAR copie[MAX_PATH], const WCHAR *chemin)
{
    return !wcsncpy_s(copie, MAX_PATH, chemin, _TRUNCATE);
}

// Absent pour de bon, et non hors d'atteinte
static int est_absent(const WCHAR *chemin)
{
    if (GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES)
        return 0;
    DWORD erreur = GetLastError();
    return erreur == ERROR_FILE_NOT_FOUND || erreur == ERROR_PATH_NOT_FOUND;
}

// --- Renommer, déplacer

// Renvoie 0 ou l'erreur de Windows
static DWORD renommer(const WCHAR *ancien, const WCHAR *nouveau)
{
    DWORD erreur = 0;
    for (int i = 0; i < NB_ESSAIS; i++) {
        if (MoveFileExW(ancien, nouveau, 0))
            return 0;
        erreur = GetLastError();
        if (erreur != ERROR_ACCESS_DENIED && erreur != ERROR_SHARING_VIOLATION)
            break;
        Sleep(ENTRE_ESSAIS_MS);
    }
    return erreur;
}

EtatRenvoi deplacer_element_source(const ElementDeplace *e, const FichiersSource *source, const FichiersSource *dossier,
                                   ListesDonnees toutes)
{
    WCHAR ancien[MAX_PATH], parent[MAX_PATH], complet[MAX_PATH];
    if (e->rang >= source->nombre || !copier_chemin(ancien, source->chemins[e->rang]))
        return RENVOI_IMPOSSIBLE;
    if (e->rang_dossier == MEME_DOSSIER) {
        wcscpy_s(parent, MAX_PATH, ancien);
        WCHAR *barre = wcsrchr(parent, L'\\');
        if (!barre)
            return RENVOI_IMPOSSIBLE;
        // « C:\ » garde sa barre
        barre[barre > parent && barre[-1] == L':' ? 1 : 0] = 0;
    } else if (!dossier || e->rang_dossier >= dossier->nombre || !dossier->fichiers[e->rang_dossier].dossier ||
               !copier_chemin(parent, dossier->chemins[e->rang_dossier])) {
        return RENVOI_IMPOSSIBLE;
    }
    if (!chemin_enfant(parent, e->nom, complet))
        return RENVOI_IMPOSSIBLE;
    // Déjà fait : l'autre poste n'a pas eu la réponse
    if (!wcscmp(ancien, complet))
        return RENVOI_FAIT;
    if (est_absent(ancien))
        return RENVOI_ORIGINAL_CHANGE;
    // Le même nom, à ses majuscules près, est celui de l'élément lui-même
    if (CompareStringOrdinal(ancien, -1, complet, -1, TRUE) != CSTR_EQUAL && !est_absent(complet))
        return RENVOI_EXISTE_DEJA;
    refermer_listes(toutes);
    lacher_tenues_dans(ancien);
    const DWORD erreur = renommer(ancien, complet);
    if (!erreur) {
        for (int i = 0; i < toutes.nombre; i++)
            deplacer_dans_la_liste(toutes.listes[i], ancien, complet);
        deplacer_suivis(ancien, complet);
    }
    reprendre_tenues_dans(ancien, erreur ? NULL : complet);
    if (erreur) {
        printf("Renvoi : « %ls » pas renommé en « %ls » (erreur %lu)\n", ancien, complet, erreur);
        return erreur == ERROR_ALREADY_EXISTS || erreur == ERROR_FILE_EXISTS ? RENVOI_EXISTE_DEJA : RENVOI_IMPOSSIBLE;
    }
    printf("Renvoi : « %ls » renommé par l'autre poste en « %ls »\n", ancien, complet);
    return RENVOI_FAIT;
}

// --- Effacer

typedef struct {
    const WCHAR *chemin;
    const FichierCopie *fichier;
} Connu;

// Ce que l'autre poste connaît dans un dossier, rangé par chemin
typedef struct {
    Connu *elements;
    size_t nombre;
} Connus;

static int comparer_connus(const void *a, const void *b)
{
    return CompareStringOrdinal(((const Connu *)a)->chemin, -1, ((const Connu *)b)->chemin, -1, TRUE) - CSTR_EQUAL;
}

static int reunir_connus(const WCHAR *dossier, ListesDonnees toutes, Connus *connus)
{
    size_t place = 0;
    *connus = (Connus){ 0 };
    for (int i = 0; i < toutes.nombre; i++)
        place += toutes.listes[i]->nombre;
    connus->elements = malloc((place + 1) * sizeof *connus->elements);
    if (!connus->elements)
        return 0;
    for (int i = 0; i < toutes.nombre; i++)
        for (uint32_t k = 0; k < toutes.listes[i]->nombre; k++)
            if (est_dans_le_dossier(toutes.listes[i]->chemins[k], dossier))
                connus->elements[connus->nombre++] =
                    (Connu){ toutes.listes[i]->chemins[k], &toutes.listes[i]->fichiers[k] };
    qsort(connus->elements, connus->nombre, sizeof *connus->elements, comparer_connus);
    return 1;
}

// L'autre poste connaît-il cet élément, dans son état actuel ?
static EtatRenvoi verifier_connu(const Connus *connus, const WCHAR *chemin, const WIN32_FIND_DATAW *d)
{
    const int est_dossier = (d->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    uint64_t taille;
    int64_t date;
    size_t bas = 0, haut = connus->nombre;
    while (bas < haut) {
        size_t milieu = (bas + haut) / 2;
        if (CompareStringOrdinal(connus->elements[milieu].chemin, -1, chemin, -1, TRUE) == CSTR_LESS_THAN)
            bas = milieu + 1;
        else
            haut = milieu;
    }
    EtatRenvoi etat = RENVOI_CONTENU_INCONNU;
    // Dans plusieurs listes, il y a la version de chacune
    for (;
         bas < connus->nombre && CompareStringOrdinal(connus->elements[bas].chemin, -1, chemin, -1, TRUE) == CSTR_EQUAL;
         bas++) {
        const FichierCopie *f = connus->elements[bas].fichier;
        if (!f->dossier != !est_dossier)
            continue;
        if (est_dossier ||
            (lire_taille_et_date(chemin, &taille, &date) && taille == f->taille && date == f->date_ecriture))
            return RENVOI_FAIT;
        etat = RENVOI_ORIGINAL_CHANGE;
    }
    return etat;
}

// RENVOI_FAIT si tout ce que contient le dossier est connu ; total reçoit sa taille
static EtatRenvoi verifier_contenu(const Connus *connus, const WCHAR *dossier, uint64_t *total)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (swprintf(chemin, MAX_PATH, L"%ls\\*", dossier) < 0)
        return RENVOI_CONTENU_INCONNU;
    HANDLE recherche = FindFirstFileW(chemin, &d);
    if (recherche == INVALID_HANDLE_VALUE)
        return RENVOI_IMPOSSIBLE;
    EtatRenvoi etat = RENVOI_FAIT;
    do {
        if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
            continue;
        // Un lien mène ailleurs : l'autre poste n'en a pas vu le contenu
        if (swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, d.cFileName) < 0 ||
            ((d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
             (d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d.dwReserved0 == IO_REPARSE_TAG_SYMLINK)))
            etat = RENVOI_CONTENU_INCONNU;
        else
            etat = verifier_connu(connus, chemin, &d);
        if (etat != RENVOI_FAIT)
            printf("Renvoi : « %ls » %s : le dossier effacé par l'autre poste reste\n", chemin,
                   etat == RENVOI_ORIGINAL_CHANGE ? "a changé ici" : "n'est pas connu de lui");
        else if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            etat = verifier_contenu(connus, chemin, total);
        else
            *total += (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
    } while (etat == RENVOI_FAIT && FindNextFileW(recherche, &d));
    if (etat == RENVOI_FAIT && GetLastError() != ERROR_NO_MORE_FILES)
        etat = RENVOI_IMPOSSIBLE;
    FindClose(recherche);
    return etat;
}

static EtatRenvoi verifier_effacement(const ElementEfface *e, const WCHAR *chemin, DWORD attributs, int est_dossier,
                                      ListesDonnees toutes, uint64_t *taille)
{
    if (!(attributs & FILE_ATTRIBUTE_DIRECTORY) != !est_dossier)
        return RENVOI_ORIGINAL_CHANGE;
    if (!est_dossier) {
        int64_t date;
        if (!lire_taille_et_date(chemin, taille, &date))
            return RENVOI_IMPOSSIBLE;
        if (*taille != e->taille_connue || date != e->date_connue)
            return RENVOI_ORIGINAL_CHANGE;
        // L'autre poste ne voit pas cette protection
        return attributs & FILE_ATTRIBUTE_READONLY ? RENVOI_IMPOSSIBLE : RENVOI_FAIT;
    }
    if (attributs & FILE_ATTRIBUTE_REPARSE_POINT)
        return RENVOI_CONTENU_INCONNU;
    Connus connus;
    if (!reunir_connus(chemin, toutes, &connus))
        return RENVOI_IMPOSSIBLE;
    EtatRenvoi etat = verifier_contenu(&connus, chemin, taille);
    free(connus.elements);
    return etat;
}

EtatRenvoi effacer_element_source(const ElementEfface *e, const FichiersSource *source, ListesDonnees toutes)
{
    WCHAR chemin[MAX_PATH];
    uint64_t taille = 0;
    if (e->rang >= source->nombre || !copier_chemin(chemin, source->chemins[e->rang]))
        return RENVOI_IMPOSSIBLE;
    // Déjà fait, ici ou par l'autre poste qui n'a pas eu la réponse
    if (est_absent(chemin))
        return RENVOI_FAIT;
    DWORD attributs = GetFileAttributesW(chemin);
    // Racine d'un disque : elle ne va pas à la corbeille
    if (attributs == INVALID_FILE_ATTRIBUTES || wcslen(chemin) < 4)
        return RENVOI_IMPOSSIBLE;
    EtatRenvoi etat = verifier_effacement(e, chemin, attributs, source->fichiers[e->rang].dossier, toutes, &taille);
    if (etat != RENVOI_FAIT)
        return etat;
    refermer_listes(toutes);
    lacher_tenues_dans(chemin);
    int jete = 0;
    for (int i = 0; i < NB_ESSAIS / 3 && !jete; i++) {
        if (i)
            Sleep(ENTRE_ESSAIS_MS);
        jete = mettre_a_la_corbeille(chemin, taille);
    }
    if (jete)
        oublier_tenues_dans(chemin);
    else
        reprendre_tenues_dans(chemin, NULL);
    if (jete)
        printf("Renvoi : « %ls » effacé par l'autre poste, mis à la corbeille\n", chemin);
    return jete ? RENVOI_FAIT : RENVOI_IMPOSSIBLE;
}
