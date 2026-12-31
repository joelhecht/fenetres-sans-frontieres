#include "ecriture_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "tenue_originaux.h"

#define ECART_1601_1970 116444736000000000LL

static struct {
    HANDLE fichier;  // NULL : rien en cours
    WCHAR *provisoire;
    uint32_t numero_annonce, rang;
    uint64_t recu, total;
} en_cours;

void abandonner_ecriture_source(void)
{
    if (en_cours.fichier)
        CloseHandle(en_cours.fichier);
    if (en_cours.provisoire)
        DeleteFileW(en_cours.provisoire);
    free(en_cours.provisoire);
    memset(&en_cours, 0, sizeof en_cours);
}

// Crée le fichier provisoire, dans le dossier de l'original : le remplacement se fait alors d'un coup
static int commencer(const WCHAR *original, const TrancheModifiee *t)
{
    const WCHAR *nom = wcsrchr(original, L'\\');
    size_t debut = nom ? (size_t)(nom + 1 - original) : 0, taille = debut + 40;
    en_cours.provisoire = malloc(taille * sizeof(WCHAR));
    if (!en_cours.provisoire)
        return 0;
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int essai = 0; essai < 10 && f == INVALID_HANDLE_VALUE; essai++) {
        swprintf(en_cours.provisoire, taille, L"%.*ls~partage_%08lx.tmp", (int)debut, original,
                 (unsigned long)(GetTickCount() + (DWORD)essai));
        f = CreateFileW(en_cours.provisoire, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (f == INVALID_HANDLE_VALUE) {
        printf("Renvoi : fichier provisoire refusé à côté de « %ls » (erreur %lu)\n", original, GetLastError());
        // Rien n'a été créé ici : ne rien effacer
        free(en_cours.provisoire);
        en_cours.provisoire = NULL;
        return 0;
    }
    en_cours.fichier = f;
    en_cours.numero_annonce = t->numero_annonce;
    en_cours.rang = t->rang;
    en_cours.total = t->taille_totale;
    return 1;
}

static int original_connu(const WCHAR *original, const TrancheModifiee *t)
{
    uint64_t taille;
    int64_t date;
    return lire_taille_et_date(original, &taille, &date) && taille == t->taille_connue && date == t->date_connue;
}

// Le fichier créé là-bas est déjà ici : une coupure a fait perdre la réponse, et il est renvoyé
static int deja_ajoute(const WCHAR *original, const TrancheModifiee *t)
{
    uint64_t taille;
    int64_t date;
    return lire_taille_et_date(original, &taille, &date) && taille == t->taille_totale && date == t->date_ecriture;
}

// Tient l'original contre l'écriture, pour qu'aucun programme d'ici n'y enregistre entre sa vérification et son
// remplacement : cet enregistrement serait perdu. L'effacement reste permis, ReplaceFile le demande.
static HANDLE garder_de_l_ecriture(const WCHAR *original)
{
    return CreateFileW(original, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
}

// Fichier créé sur l'autre poste : si un fichier de ce nom est apparu ici entre-temps, il n'est pas touché
static EtatRenvoi placer_nouveau(FichiersSource *source, const TrancheModifiee *t)
{
    const WCHAR *original = source->chemins[t->rang];
    if (!MoveFileExW(en_cours.provisoire, original, 0)) {
        DWORD erreur = GetLastError();
        printf("Renvoi : « %ls » pas ajouté (erreur %lu)\n", original, erreur);
        return erreur == ERROR_ALREADY_EXISTS || erreur == ERROR_FILE_EXISTS ? RENVOI_EXISTE_DEJA : RENVOI_IMPOSSIBLE;
    }
    relire_source(source, t->rang);
    printf("Renvoi : « %ls » ajouté par l'autre poste, %llu octet(s)\n", original, en_cours.total);
    return RENVOI_FAIT;
}

static EtatRenvoi remplacer(FichiersSource *source, const TrancheModifiee *t)
{
    const WCHAR *original = source->chemins[t->rang];
    // Même date sur les deux postes : le programme qui montre le fichier là-bas ne le croit pas changé
    ULARGE_INTEGER date = { .QuadPart = (ULONGLONG)(t->date_ecriture * 10 + ECART_1601_1970) };
    FILETIME ecriture = { date.LowPart, date.HighPart };
    int bon = SetFileTime(en_cours.fichier, NULL, NULL, &ecriture) && FlushFileBuffers(en_cours.fichier);
    DWORD erreur = GetLastError();
    CloseHandle(en_cours.fichier);
    en_cours.fichier = NULL;
    if (!bon) {
        printf("Renvoi : « %ls » mal écrit (erreur %lu)\n", original, erreur);
        return RENVOI_IMPOSSIBLE;
    }
    if (t->taille_connue == ORIGINAL_ABSENT)
        return placer_nouveau(source, t);
    fermer_source(source);
    HANDLE garde = garder_de_l_ecriture(original);
    erreur = GetLastError();
    // Tenu ici pour un programme de l'autre poste, il ne pourrait pas être remplacé ; lâché une fois gardé de l'écriture
    lacher_original(t->numero_annonce, t->rang);
    if (!original_connu(original, t)) {
        if (garde != INVALID_HANDLE_VALUE)
            CloseHandle(garde);
        return RENVOI_ORIGINAL_CHANGE;
    }
    if (garde == INVALID_HANDLE_VALUE) {
        printf("Renvoi : « %ls » utilisé par un programme d'ici, ou protégé (erreur %lu)\n", original, erreur);
        return RENVOI_IMPOSSIBLE;
    }
    // Garde les droits, les attributs et la date de création de l'original
    int remplace = ReplaceFileW(original, en_cours.provisoire, NULL, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL);
    erreur = GetLastError();
    CloseHandle(garde);
    // Certains disques (clé USB, par exemple) refusent peut-être de remplacer un fichier ouvert : nouvel essai sans la garde
    if (!remplace && erreur != ERROR_UNABLE_TO_MOVE_REPLACEMENT && original_connu(original, t)) {
        remplace = ReplaceFileW(original, en_cours.provisoire, NULL, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL);
        erreur = GetLastError();
    }
    if (!remplace) {
        // Seul échec où l'original a déjà disparu : le fichier provisoire est alors la seule copie complète
        int repris = erreur == ERROR_UNABLE_TO_MOVE_REPLACEMENT && MoveFileExW(en_cours.provisoire, original, 0);
        if (!repris) {
            printf("Renvoi : « %ls » pas remplacé (erreur %lu)\n", original, erreur);
            if (erreur == ERROR_UNABLE_TO_MOVE_REPLACEMENT) {
                printf("Renvoi : son nouveau contenu est gardé dans « %ls »\n", en_cours.provisoire);
                free(en_cours.provisoire);
                en_cours.provisoire = NULL;
            }
            return RENVOI_IMPOSSIBLE;
        }
    }
    relire_source(source, t->rang);
    printf("Renvoi : « %ls » remplacé par la version de l'autre poste, %llu octet(s)\n", original, en_cours.total);
    return RENVOI_FAIT;
}

EtatRenvoi ecrire_tranche_source(FichiersSource *source, const TrancheModifiee *t)
{
    if (t->position == 0) {
        abandonner_ecriture_source();
        if (t->rang >= source->nombre || source->fichiers[t->rang].dossier)
            return RENVOI_IMPOSSIBLE;
        const WCHAR *original = source->chemins[t->rang];
        if (t->taille_connue == ORIGINAL_ABSENT) {
            if (deja_ajoute(original, t))
                return relire_source(source, t->rang) ? RENVOI_FAIT : RENVOI_IMPOSSIBLE;
            if (GetFileAttributesW(original) != INVALID_FILE_ATTRIBUTES)
                return RENVOI_EXISTE_DEJA;
        } else if (!original_connu(original, t)) {
            return RENVOI_ORIGINAL_CHANGE;
        }
        if (!commencer(source->chemins[t->rang], t))
            return RENVOI_IMPOSSIBLE;
    }
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    DWORD ecrits = 0;
    if (en_cours.fichier && en_cours.numero_annonce == t->numero_annonce && en_cours.rang == t->rang &&
        en_cours.recu == t->position && en_cours.total == t->taille_totale &&
        (!t->taille || (WriteFile(en_cours.fichier, t->octets, t->taille, &ecrits, NULL) && ecrits == t->taille))) {
        en_cours.recu += t->taille;
        etat = RENVOI_SUITE;
        if (en_cours.recu >= en_cours.total) {
            etat = remplacer(source, t);
            reprendre_original(t->numero_annonce, t->rang);
        }
    }
    if (etat != RENVOI_SUITE)
        abandonner_ecriture_source();
    return etat;
}

EtatRenvoi creer_element_source(FichiersSource *source, const ElementCree *e, uint32_t *rang)
{
    *rang = 0;
    if (e->rang_dossier >= source->nombre || !source->fichiers[e->rang_dossier].dossier)
        return RENVOI_IMPOSSIBLE;
    WCHAR complet[MAX_PATH];
    if (!chemin_enfant(source->chemins[e->rang_dossier], e->nom, complet))
        return RENVOI_IMPOSSIBLE;
    DWORD attributs = GetFileAttributesW(complet);
    int present = attributs != INVALID_FILE_ATTRIBUTES;
    int dossier_present = present && (attributs & FILE_ATTRIBUTE_DIRECTORY);
    // Un fichier déjà dans la liste vient peut-être de l'autre poste, qui n'a pas eu la réponse : son contenu le dira
    if (present && (!e->dossier != !dossier_present || (!e->dossier && !rang_du_chemin(source, complet, rang))))
        return RENVOI_EXISTE_DEJA;
    if (e->dossier && !present && !CreateDirectoryW(complet, NULL)) {
        printf("Renvoi : dossier « %ls » pas créé (erreur %lu)\n", complet, GetLastError());
        return RENVOI_IMPOSSIBLE;
    }
    if (!ajouter_a_la_source(source, e->rang_dossier, complet, e->nom, e->dossier, rang))
        return RENVOI_IMPOSSIBLE;
    if (e->dossier)
        printf("Renvoi : dossier « %ls » %s\n", complet, present ? "déjà là" : "créé par l'autre poste");
    return e->dossier ? RENVOI_FAIT : RENVOI_SUITE;
}
