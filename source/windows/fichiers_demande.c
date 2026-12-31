#include "fichiers_demande.h"

#include <winternl.h>

#include <cfapi.h>
#include <shlobj.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "fichiers_source.h"

#define ECART_1601_1970 116444736000000000LL
#define ECHEC_LECTURE ((NTSTATUS)0xC000CF05L)  // STATUS_CLOUD_FILE_UNSUCCESSFUL
#define MAX_RESTES 64
#define NB_CASES_POSES 4096
#define DELAI_CALME_MS 300     // sans nouvelle écriture dans un fichier, avant de le renvoyer
#define DELAI_OUVERT_MS 500    // entre deux essais, tant qu'un programme le tient ouvert en écriture
#define DELAI_NOUVEL_ENVOI_MS 2000  // élément créé ici et pas parti, faute de liaison
#define DELAI_EFFACEMENT_MS 2000  // un éditeur peut effacer un fichier, ou l'écarter, juste avant de le recréer
#define DUREE_MAX_RENVOI_ARRET_MS 5000
#define PARTAGE_TOTAL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)
// Identité d'un élément qui n'existe plus ici
#define IDENTITE_PERDUE UINT64_MAX
#define DELAI_TENUE_MS 300     // un programme qui referme avant n'est pas annoncé à l'autre poste
#define PERIODE_TENUE_MS 1000  // un programme tué ne donne aucun avis de fermeture : les fichiers tenus sont réessayés

#define TAILLE_PARAMETRES(membre) \
    (offsetof(CF_OPERATION_PARAMETERS, membre) + sizeof(((CF_OPERATION_PARAMETERS *)0)->membre))

// Étiquette d'un fichier posé : ce qu'il faut demander à l'autre poste pour le remplir
typedef struct {
    uint32_t numero_annonce, rang;
} EtiquetteFichier;

static SRWLOCK verrou = SRWLOCK_INIT;
static LectureTranche lire_tranche;
static RenvoiTranche renvoyer_tranche;
static AvisNonRenvoye avertir_non_renvoye;
static AnnonceTenue annoncer_tenue;
static ChangementsLaBas la_bas;
static WCHAR nom_dossier[MAX_PATH];
static WCHAR racine[MAX_PATH];  // vide : pas de dossier en service
static int commun_cree;  // DOSSIER_COMMUN créé ici, donc à effacer s'il est vide
static CF_CONNECTION_KEY connexion;
static HANDLE exclusivite;  // un seul programme à la fois s'occupe du dossier d'un poste
static volatile LONG en_arret;

// Morceaux dont Windows a refusé la remise, leur demande ayant été annulée (fichier refermé pendant une lecture anticipée).
// Il les croit pourtant encore en route : une lecture suivante les attendrait 3 minutes. Ils sont remis avec elle.
typedef struct {
    EtiquetteFichier fichier;
    int64_t debut, fin;  // fin 0 : place libre
} Reste;
static Reste restes[MAX_RESTES];
static int prochain_reste;
static SRWLOCK verrou_restes = SRWLOCK_INIT;

// Fichiers et dossiers posés pendant la session, retrouvés par leur chemin sous racine : un programme qui enregistre en
// remplaçant le fichier lui fait perdre son étiquette. Ils ne sont libérés qu'une fois la surveillance arrêtée.
// Un élément créé ici dans un dossier posé les rejoint : il est « nouveau » jusqu'à ce que l'autre poste l'ait aussi.
typedef struct FichierPose {
    struct FichierPose *suivant;  // dans la même case
    EtiquetteFichier etiquette;  // nulle pour un nouveau
    int dossier, nouveau;
    // Numéro que Windows donne à l'élément sur son disque : il ne change pas quand l'élément est renommé ou déplacé.
    // 0 : inconnue, ou plus suivie ; ce que devient l'élément reste alors ici.
    uint64_t identite;
    enum { PAS_REVENU, REVENU, REVENU_RENOMME } revenu;  // un élément vient de prendre ce nom
    int garde_ici;  // nouveau, mais il ne part pas : l'autre poste a refusé de renommer l'original
    int retiree;  // n'est plus dans poses
    // Instant, en ms, où regarder si le fichier a été modifié, ou ce que contient le dossier ; 0 : rien à regarder
    ULONGLONG echeance;
    // Version déjà envoyée, acceptée ou non : elle ne repart pas
    int64_t date_envoyee;
    int64_t taille_envoyee;
    // Dernière version connue de l'original, et celle annoncée par l'autre poste, à appliquer ici
    uint64_t taille_connue, taille_annoncee;
    int64_t date_connue, date_annoncee;
    int a_dater;
    volatile LONG lectures;  // en cours, servies par l'autre poste
    HANDLE tenu;  // pendant une coupure ; NULL sinon. Fil de la surveillance seulement
    ULONGLONG echeance_tenue;  // instant où regarder ce qu'un programme y interdit ; 0 : personne ne l'a ouvert
    // Dernière tenue annoncée à l'autre poste, si annoncee. Fil de la surveillance seulement
    TenueOriginal tenue;
    int annoncee, a_redire;
    WCHAR *chemin;  // ne change que dans le fil de la surveillance, sous verrou_poses
} FichierPose;
static FichierPose *poses[NB_CASES_POSES];
static FichierPose *retirees;  // un autre fil peut encore s'en servir : libérées avec les autres
static ULONGLONG derniere_disparition;  // d'un élément posé. Fil de la surveillance seulement, comme limite_arret
static ULONGLONG limite_arret;
// Le fil qui reçoit les messages de l'autre poste le prend : ne jamais ouvrir de fichier en le tenant. Ouvrir un fichier en
// cours de lecture attend ses octets, que ce même fil doit recevoir.
static SRWLOCK verrou_poses = SRWLOCK_INIT;
static FichierPose *volatile prise_en_cours;  // le partage ouvre ce fichier, sans vouloir le lire
static HANDLE surveillance, surveillance_prete, arret_surveillance, dossier_surveille;
static HANDLE reveil;  // de la surveillance ; créé une fois pour toutes : d'autres fils le signalent à tout moment
static volatile LONG blocage_voulu;
static volatile LONG tenues_a_redire;  // après une coupure, même brève : un avis a pu se perdre

// --- Dossier

static int est_a_nous(const WCHAR *dossier)
{
    CF_SYNC_ROOT_PROVIDER_INFO infos;
    DWORD lus = 0;
    return SUCCEEDED(CfGetSyncRootInfoByPath(dossier, CF_SYNC_ROOT_INFO_PROVIDER, &infos, sizeof infos, &lus)) &&
           !wcscmp(infos.ProviderName, FOURNISSEUR_DEMANDE);
}

// Efface même en lecture seule ; échoue si un programme tient le fichier sans permettre son effacement
static int effacer_fichier(const WCHAR *chemin)
{
    HANDLE f = CreateFileW(chemin, DELETE | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    FILE_DISPOSITION_INFO_EX fin = { FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                                     FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE };
    int efface = SetFileInformationByHandle(f, FileDispositionInfoEx, &fin, sizeof fin);
    CloseHandle(f);
    return efface;
}

// Efface les fichiers intacts, puis les dossiers vides, celui-ci compris ; renvoie le nombre de fichiers laissés
static int vider_dossier(const WCHAR *dossier, int premier)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    int laisses = 0;
    if (swprintf(chemin, MAX_PATH, L"%ls\\*", dossier) < 0)
        return 1;
    HANDLE recherche = FindFirstFileW(chemin, &d);
    if (recherche != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
                continue;
            if (swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, d.cFileName) < 0) {
                laisses++;
            } else if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                // Un lien vers un autre dossier n'est pas de nous, et ne doit surtout pas être suivi
                int lien = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                           (d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
                laisses += lien ? 1 : vider_dossier(chemin, 0);
            } else if ((!est_fichier_intact(&d) &&
                        // Renommé ici, jamais lu : il ne se lirait plus, et son contenu est resté là-bas
                        !(CfGetPlaceholderStateFromFindData(&d) & CF_PLACEHOLDER_STATE_PARTIAL)) ||
                       !effacer_fichier(chemin)) {
                printf("Fichiers à la demande : « %ls » laissé (modifié, ajouté ou encore ouvert)\n", chemin);
                laisses++;
            }
        } while (FindNextFileW(recherche, &d));
        FindClose(recherche);
    }
    if (!premier)
        RemoveDirectoryW(dossier);
    return laisses;
}

// Tant qu'il reste un fichier, le dossier reste déclaré : il sera reconnu comme nôtre, et repris à la prochaine session
static void retirer_dossier(const WCHAR *dossier)
{
    int laisses = vider_dossier(dossier, 1);
    if (laisses) {
        printf("Fichiers à la demande : %d fichier(s) laissé(s) dans %ls\n", laisses, dossier);
        return;
    }
    HRESULT r = CfUnregisterSyncRoot(dossier);
    int retire = RemoveDirectoryW(dossier);
    printf("Fichiers à la demande : dossier %ls %s (0x%08lx)\n", dossier, retire ? "effacé" : "pas effacé",
           (unsigned long)r);
}

// Chemin du dossier, libre ou déjà à nous ; un dossier du même nom créé par l'utilisateur n'est pas touché
static int choisir_dossier(WCHAR choisi[MAX_PATH])
{
    WCHAR *profil = NULL;
    int trouve = 0;
    if (!nom_dossier[0] || FAILED(SHGetKnownFolderPath(&FOLDERID_Profile, 0, NULL, &profil)))
        return 0;
    for (int essai = 0; essai < 2 && !trouve; essai++)
        trouve = swprintf(choisi, MAX_PATH, essai ? L"%ls\\%ls\\%ls (partage)" : L"%ls\\%ls\\%ls", profil,
                         DOSSIER_COMMUN, nom_dossier) > 0 &&
                 (GetFileAttributesW(choisi) == INVALID_FILE_ATTRIBUTES || est_a_nous(choisi));
    CoTaskMemFree(profil);
    return trouve;
}

// Crée ou efface, s'il est vide, le dossier commun qui contient dossier
static int changer_dossier_commun(const WCHAR *dossier, int creer)
{
    WCHAR commun[MAX_PATH];
    wcscpy_s(commun, MAX_PATH, dossier);
    *wcsrchr(commun, L'\\') = 0;
    return creer ? CreateDirectoryW(commun, NULL) : RemoveDirectoryW(commun);
}

static FichierPose *pose_etiquetee(EtiquetteFichier etiquette);

// --- Remplissage : un programme lit un fichier posé, Windows le fait attendre et demande les octets ici

static HRESULT remettre(const CF_CALLBACK_INFO *info, const void *octets, int64_t debut, int64_t longueur,
                        NTSTATUS etat)
{
    CF_OPERATION_INFO operation = { .StructSize = sizeof operation, .Type = CF_OPERATION_TYPE_TRANSFER_DATA,
                                    .ConnectionKey = info->ConnectionKey, .TransferKey = info->TransferKey,
                                    .RequestKey = info->RequestKey };
    CF_OPERATION_PARAMETERS p = { .ParamSize = (ULONG)TAILLE_PARAMETRES(TransferData) };
    p.TransferData.CompletionStatus = etat;
    p.TransferData.Buffer = octets;
    p.TransferData.Offset.QuadPart = debut;
    p.TransferData.Length.QuadPart = longueur;
    return CfExecute(&operation, &p);
}

static void noter_reste(EtiquetteFichier fichier, int64_t debut, int64_t fin)
{
    AcquireSRWLockExclusive(&verrou_restes);
    restes[prochain_reste] = (Reste){ fichier, debut, fin };
    prochain_reste = (prochain_reste + 1) % MAX_RESTES;
    ReleaseSRWLockExclusive(&verrou_restes);
}

// Retire et donne un morceau en souffrance de ce fichier ; renvoie 0 s'il n'y en a plus
static int prendre_reste(EtiquetteFichier fichier, Reste *reste)
{
    int trouve = 0;
    AcquireSRWLockExclusive(&verrou_restes);
    for (int i = 0; i < MAX_RESTES && !trouve; i++)
        if (restes[i].fin && !memcmp(&restes[i].fichier, &fichier, sizeof fichier)) {
            *reste = restes[i];
            restes[i].fin = 0;
            trouve = 1;
        }
    ReleaseSRWLockExclusive(&verrou_restes);
    return trouve;
}

// Remet les octets de debut à fin ; renvoie la position atteinte, fin si tout est passé
static int64_t servir_morceau(const CF_CALLBACK_INFO *info, EtiquetteFichier fichier, int64_t debut, int64_t fin,
                              uint8_t *tampon)
{
    int64_t position = debut;
    while (position < fin && !InterlockedCompareExchange(&en_arret, 0, 0)) {
        uint32_t n = (uint32_t)min((int64_t)TAILLE_MAX_TRANCHE_FICHIER, fin - position);
        // Une tranche plus courte que prévu : le fichier a changé chez l'autre poste
        if (lire_tranche(fichier.numero_annonce, fichier.rang, (uint64_t)position, tampon, n) != (int64_t)n ||
            FAILED(remettre(info, tampon, position, n, 0)))
            break;
        position += n;
    }
    return position;
}

static void CALLBACK remplir(const CF_CALLBACK_INFO *info, const CF_CALLBACK_PARAMETERS *p)
{
    const WCHAR *image = info->ProcessInfo ? info->ProcessInfo->ImagePath : NULL;
    const WCHAR *programme = image ? wcsrchr(image, L'\\') : NULL;
    const int64_t debut = p->FetchData.RequiredFileOffset.QuadPart, longueur = p->FetchData.RequiredLength.QuadPart;
    const int64_t fin = min(debut + longueur, info->FileSize.QuadPart);
    ULONGLONG depart = GetTickCount64();
    // L'antivirus analyse le fichier que le partage ouvre sans vouloir le lire : il n'aura rien, et tout de suite
    EtiquetteFichier etiquette = { 0 };
    int etiquete = info->FileIdentityLength == sizeof etiquette;
    if (etiquete)
        memcpy(&etiquette, info->FileIdentity, sizeof etiquette);
    FichierPose *pose = etiquete ? pose_etiquetee(etiquette) : NULL;
    if (pose && pose == prise_en_cours && info->ProcessInfo && info->ProcessInfo->ProcessId == GetCurrentProcessId()) {
        remettre(info, NULL, debut, longueur, ECHEC_LECTURE);
        return;
    }
    if (pose)
        InterlockedIncrement(&pose->lectures);
    uint8_t *tampon = malloc(TAILLE_MAX_TRANCHE_FICHIER);
    int connu = tampon && etiquete;
    int64_t position = connu ? servir_morceau(info, etiquette, debut, fin, tampon) : debut;
    int bon = position == fin;
    if (!bon && FAILED(remettre(info, NULL, position, debut + longueur - position, ECHEC_LECTURE)) && connu)
        noter_reste(etiquette, position, fin);
    Reste reste;
    while (bon && prendre_reste(etiquette, &reste)) {
        int64_t atteint = servir_morceau(info, etiquette, reste.debut, reste.fin, tampon);
        printf("Fichiers à la demande : %lld octet(s) en souffrance à la position %lld, remis jusqu'à %lld\n",
               reste.fin - reste.debut, reste.debut, atteint);
    }
    free(tampon);
    if (pose)
        InterlockedDecrement(&pose->lectures);
    printf("Fichiers à la demande : %ls lu par %ls, %lld octet(s) sur %lld en %llu ms%s\n",
           info->NormalizedPath ? info->NormalizedPath : L"?", programme ? programme + 1 : L"?", position - debut,
           info->FileSize.QuadPart, GetTickCount64() - depart, bon ? "" : " : ÉCHEC");
}

// Un programme vient d'ouvrir ou de refermer un fichier posé
static void noter_usage(const CF_CALLBACK_INFO *info, DWORD delai_ms)
{
    EtiquetteFichier etiquette;
    if (info->FileIdentityLength != sizeof etiquette ||
        (info->ProcessInfo && info->ProcessInfo->ProcessId == GetCurrentProcessId()))
        return;
    memcpy(&etiquette, info->FileIdentity, sizeof etiquette);
    FichierPose *pose = pose_etiquetee(etiquette);
    if (!pose)
        return;
    AcquireSRWLockExclusive(&verrou_poses);
    pose->echeance_tenue = GetTickCount64() + delai_ms;
    ReleaseSRWLockExclusive(&verrou_poses);
    SetEvent(reveil);
}

static void CALLBACK programme_ouvre(const CF_CALLBACK_INFO *info, const CF_CALLBACK_PARAMETERS *p)
{
    (void)p;
    noter_usage(info, DELAI_TENUE_MS);
}

static void CALLBACK programme_referme(const CF_CALLBACK_INFO *info, const CF_CALLBACK_PARAMETERS *p)
{
    (void)p;
    noter_usage(info, 0);
}

// --- Fichiers posés, et renvoi de ceux qui sont modifiés

static uint32_t case_du_chemin(const WCHAR *chemin, size_t longueur)
{
    WCHAR majuscules[MAX_PATH];
    longueur = min(longueur, MAX_PATH);
    wmemcpy(majuscules, chemin, longueur);
    CharUpperBuffW(majuscules, (DWORD)longueur);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < longueur; i++)
        h = (h ^ majuscules[i]) * 16777619u;
    return h % NB_CASES_POSES;
}

// Sous verrou_poses. longueur : celle de chemin, qui n'a pas forcément de zéro final
static FichierPose *trouver_pose(const WCHAR *chemin, size_t longueur, uint32_t *numero_case)
{
    if (longueur >= MAX_PATH)
        return NULL;
    *numero_case = case_du_chemin(chemin, longueur);
    for (FichierPose *f = poses[*numero_case]; f; f = f->suivant)
        if (CompareStringOrdinal(f->chemin, -1, chemin, (int)longueur, TRUE) == CSTR_EQUAL)
            return f;
    return NULL;
}

// Sous verrou_poses. numero_case : donné par trouver_pose, qui ne l'a pas trouvé
static FichierPose *ajouter_pose(const WCHAR *chemin, size_t longueur, uint32_t numero_case)
{
    FichierPose *f = calloc(1, sizeof *f);
    if (f && !(f->chemin = calloc(longueur + 1, sizeof(WCHAR)))) {
        free(f);
        f = NULL;
    }
    if (f) {
        wmemcpy(f->chemin, chemin, longueur);
        f->date_envoyee = f->taille_envoyee = -1;
        f->suivant = poses[numero_case];
        poses[numero_case] = f;
    }
    return f;
}

// Sous verrou_poses
static void detacher_pose(FichierPose *f)
{
    FichierPose **place = &poses[case_du_chemin(f->chemin, wcslen(f->chemin))];
    while (*place && *place != f)
        place = &(*place)->suivant;
    if (*place)
        *place = f->suivant;
}

// Sous verrou_poses. L'élément ne sera plus regardé, ni trouvé ; recréé, il sera nouveau
static void retirer_pose(FichierPose *f)
{
    detacher_pose(f);
    f->retiree = 1;
    f->identite = 0;
    f->suivant = retirees;
    retirees = f;
}

// 0 si l'élément est introuvable. Ne fait pas venir le contenu du fichier.
static uint64_t lire_identite(const WCHAR *complet)
{
    BY_HANDLE_FILE_INFORMATION i;
    HANDLE f = CreateFileW(complet, FILE_READ_ATTRIBUTES, PARTAGE_TOTAL, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    int lue = GetFileInformationByHandle(f, &i);
    CloseHandle(f);
    return lue ? (uint64_t)i.nFileIndexHigh << 32 | i.nFileIndexLow : 0;
}

// Élément que le partage va remplacer (identité 0), ou vient de créer
static void noter_identite(const WCHAR *complet, uint64_t identite)
{
    const WCHAR *chemin = complet + wcslen(racine) + 1;
    uint32_t numero_case;
    AcquireSRWLockExclusive(&verrou_poses);
    FichierPose *f = trouver_pose(chemin, wcslen(chemin), &numero_case);
    if (f)
        f->identite = identite;
    ReleaseSRWLockExclusive(&verrou_poses);
}

static int noter_pose(const WCHAR *complet, EtiquetteFichier etiquette, const FichierCopie *original, uint64_t identite)
{
    const WCHAR *chemin = complet + wcslen(racine) + 1;
    size_t n = wcslen(chemin);
    uint32_t numero_case = 0;
    AcquireSRWLockExclusive(&verrou_poses);
    FichierPose *f = trouver_pose(chemin, n, &numero_case);
    if (!f)
        f = ajouter_pose(chemin, n, numero_case);
    if (f) {
        f->etiquette = etiquette;
        f->dossier = original->dossier;
        f->identite = identite;
        f->nouveau = f->garde_ici = 0;
        f->revenu = PAS_REVENU;
        f->date_envoyee = f->taille_envoyee = -1;
        f->taille_connue = original->taille;
        f->date_connue = original->date_ecriture;
        f->a_dater = 0;
        // Déjà posé : ce qui est annoncé sous son étiquette précédente est à reprendre
        f->echeance_tenue = GetTickCount64();
    }
    ReleaseSRWLockExclusive(&verrou_poses);
    if (f)
        SetEvent(reveil);
    return f != NULL;
}

// Fichier posé suivant, ou le premier après NULL. Pour le fil de la surveillance, qui les parcourt sans garder le verrou :
// une fois chaîné, un fichier ne bouge plus.
static FichierPose *pose_suivante(FichierPose *f, int *numero_case)
{
    if (f && f->suivant)
        return f->suivant;
    FichierPose *trouve = NULL;
    AcquireSRWLockShared(&verrou_poses);
    for (int i = f ? *numero_case + 1 : 0; i < NB_CASES_POSES && !trouve; i++)
        if ((trouve = poses[i]) != NULL)
            *numero_case = i;
    ReleaseSRWLockShared(&verrou_poses);
    return trouve;
}

static FichierPose *pose_etiquetee(EtiquetteFichier etiquette)
{
    FichierPose *trouve = NULL;
    AcquireSRWLockShared(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES && !trouve; i++)
        for (FichierPose *f = poses[i]; f && !trouve; f = f->suivant)
            if (!memcmp(&f->etiquette, &etiquette, sizeof etiquette))
                trouve = f;
    ReleaseSRWLockShared(&verrou_poses);
    return trouve;
}

static void liberer_poses(FichierPose **liste)
{
    while (*liste) {
        FichierPose *f = *liste;
        *liste = f->suivant;
        free(f->chemin);
        free(f);
    }
}

static void oublier_poses(void)
{
    for (int i = 0; i < NB_CASES_POSES; i++)
        liberer_poses(&poses[i]);
    liberer_poses(&retirees);
}

static int64_t date_en_microsecondes(int64_t date_windows)
{
    return (date_windows - ECART_1601_1970) / 10;
}

static EtatRenvoi envoyer_fichier(HANDLE f, const FichierPose *pose, EtiquetteFichier etiquette, int64_t taille, int64_t date)
{
    static uint8_t tampon[TAILLE_MAX_TRANCHE_MODIFIEE];
    TrancheModifiee t = { .numero_annonce = etiquette.numero_annonce, .rang = etiquette.rang, .octets = tampon,
                          .taille_connue = pose->taille_connue, .date_connue = pose->date_connue,
                          .taille_totale = (uint64_t)taille, .date_ecriture = date_en_microsecondes(date) };
    EtatRenvoi etat = RENVOI_SUITE;
    ULONGLONG fin_arret = 0;
    while (etat == RENVOI_SUITE) {
        if (InterlockedCompareExchange(&en_arret, 0, 0)) {
            if (!fin_arret)
                fin_arret = GetTickCount64() + DUREE_MAX_RENVOI_ARRET_MS;
            if (GetTickCount64() > fin_arret)
                return RENVOI_LIAISON_COUPEE;
        }
        DWORD lus = 0;
        t.taille = (uint32_t)min((uint64_t)TAILLE_MAX_TRANCHE_MODIFIEE, t.taille_totale - t.position);
        if (t.taille && (!ReadFile(f, tampon, t.taille, &lus, NULL) || lus != t.taille))
            return RENVOI_IMPOSSIBLE;
        etat = renvoyer_tranche(&t);
        t.position += t.taille;
        // Tout est parti : la réponse attendue n'est plus « la suite »
        if (etat == RENVOI_SUITE && t.position >= t.taille_totale)
            return RENVOI_IMPOSSIBLE;
    }
    return etat;
}

// --- Nouveaux : ce qui est créé ici dans un dossier posé

// Ce que les éditeurs laissent à côté du fichier ouvert : « x~ », « .x.swp » et ses suivants (.swo, .swn…), « ~$x »,
// « .~lock.x# », « x.tmp »
static int est_fichier_de_travail(const WCHAR *nom, size_t longueur)
{
    static const WCHAR VERROU[] = L".~lock.";
    const WCHAR *fin = nom + longueur;
    return fin[-1] == L'~' || (longueur > 2 && nom[0] == L'~' && nom[1] == L'$') ||
           (longueur > 7 && !wcsncmp(nom, VERROU, 7)) || (longueur > 4 && !_wcsnicmp(fin - 4, L".tmp", 4)) ||
           (longueur > 5 && nom[0] == L'.' && !_wcsnicmp(fin - 4, L".sw", 3));
}

// Place du dernier nom de ce chemin
static size_t place_du_nom(const WCHAR *chemin, size_t longueur)
{
    while (longueur && chemin[longueur - 1] != L'\\')
        longueur--;
    return longueur;
}

// Sous verrou_poses. Dossier qui contient ce chemin, si l'autre poste l'a aussi ; NULL sinon
static FichierPose *dossier_pose(const WCHAR *chemin, size_t longueur, size_t *debut_nom)
{
    uint32_t numero_case;
    size_t n = *debut_nom = place_du_nom(chemin, longueur);
    FichierPose *f = n > 1 ? trouver_pose(chemin, n - 1, &numero_case) : NULL;
    return f && f->dossier && !f->nouveau ? f : NULL;
}

// Sous verrou_poses. Cet élément est apparu ou a changé ici : il sera regardé à l'échéance s'il est posé,
// ou s'il est nouveau dans un dossier posé. Dans un dossier lui-même nouveau, il attend :
// le contenu est regardé une fois le dossier créé là-bas.
static void noter_element(const WCHAR *chemin, size_t longueur, DWORD action, ULONGLONG echeance)
{
    uint32_t numero_case = 0;
    size_t debut_nom;
    if (!longueur || longueur >= MAX_PATH)
        return;
    FichierPose *f = trouver_pose(chemin, longueur, &numero_case);
    const int parti = action == FILE_ACTION_REMOVED || action == FILE_ACTION_RENAMED_OLD_NAME;
    if (!f && la_bas.creer && !parti && dossier_pose(chemin, longueur, &debut_nom) &&
        !est_fichier_de_travail(chemin + debut_nom, longueur - debut_nom) &&
        (f = ajouter_pose(chemin, longueur, numero_case)) != NULL) {
        f->nouveau = 1;
        f->taille_connue = ORIGINAL_ABSENT;
    }
    if (f && !f->nouveau && parti)
        derniere_disparition = GetTickCount64();
    if (f && action == FILE_ACTION_RENAMED_NEW_NAME)
        f->revenu = REVENU_RENOMME;
    else if (f && action == FILE_ACTION_ADDED && !f->revenu)
        f->revenu = REVENU;
    // Un dossier change à chaque élément ajouté, qui a son propre avis
    if (f && !(f->dossier && action == FILE_ACTION_MODIFIED))
        f->echeance = echeance;
}

// Regarde ce que contient un dossier posé : déplacé ici tout rempli, il est seul nommé dans les avis
static void regarder_contenu(const WCHAR *relatif, const WCHAR *complet)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (swprintf(chemin, MAX_PATH, L"%ls\\*", complet) < 0)
        return;
    HANDLE recherche = FindFirstFileW(chemin, &d);
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    do {
        int n = swprintf(chemin, MAX_PATH, L"%ls\\%ls", relatif, d.cFileName);
        if (n < 0 || !wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
            continue;
        AcquireSRWLockExclusive(&verrou_poses);
        noter_element(chemin, (size_t)n, FILE_ACTION_ADDED, GetTickCount64() + DELAI_CALME_MS);
        ReleaseSRWLockExclusive(&verrou_poses);
    } while (FindNextFileW(recherche, &d));
    FindClose(recherche);
}

static int64_t date_windows(const WIN32_FIND_DATAW *d)
{
    return (int64_t)d->ftLastWriteTime.dwHighDateTime << 32 | d->ftLastWriteTime.dwLowDateTime;
}

static int64_t taille_lue(const WIN32_FIND_DATAW *d)
{
    return (int64_t)d->nFileSizeHigh << 32 | d->nFileSizeLow;
}

static int est_a_envoyer(const FichierPose *pose, const WIN32_FIND_DATAW *d)
{
    // Un lien mène ailleurs, parfois hors du dossier donné
    if ((d->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        (d->dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d->dwReserved0 == IO_REPARSE_TAG_SYMLINK))
        return 0;
    // Renommé ici seulement : il ne partira que modifié
    if (pose->garde_ici &&
        (pose->dossier || (pose->date_envoyee == date_windows(d) && pose->taille_envoyee == taille_lue(d))))
        return 0;
    // Windows peut le nommer par son nom court (FICHIE~1.TXT) : c'est le vrai qui compte
    size_t debut_nom = place_du_nom(pose->chemin, wcslen(pose->chemin));
    if (CompareStringOrdinal(pose->chemin + debut_nom, -1, d->cFileName, -1, TRUE) == CSTR_EQUAL)
        return 1;
    WCHAR chemin[MAX_PATH];
    int n = swprintf(chemin, MAX_PATH, L"%.*ls%ls", (int)debut_nom, pose->chemin, d->cFileName);
    AcquireSRWLockExclusive(&verrou_poses);
    if (n > 0)
        noter_element(chemin, (size_t)n, FILE_ACTION_ADDED, GetTickCount64());
    ReleaseSRWLockExclusive(&verrou_poses);
    return 0;
}

static const char *issue_du_renvoi(EtatRenvoi etat, const char *fait)
{
    switch (etat) {
    case RENVOI_FAIT:
        return fait;
    case RENVOI_ORIGINAL_CHANGE:
        return "refusé, l'original a changé là-bas";
    case RENVOI_LIAISON_COUPEE:
        return "pas envoyé, liaison coupée";
    case RENVOI_EXISTE_DEJA:
        return "refusé, un autre porte déjà ce nom là-bas";
    case RENVOI_CONTENU_INCONNU:
        return "refusé, il contient là-bas des éléments inconnus ici";
    default:
        return "refusé";
    }
}

static void avertir(const WCHAR *chemin, EtatRenvoi etat, GesteNonRenvoye geste)
{
    char utf8[MAX_PATH * 3];
    if (avertir_non_renvoye && WideCharToMultiByte(CP_UTF8, 0, chemin, -1, utf8, sizeof utf8, NULL, NULL) > 0)
        avertir_non_renvoye(utf8, (uint32_t)etat, (uint32_t)geste);
}

// Demande à l'autre poste d'ajouter cet élément au dossier qui le contient. nom : celui que Windows lui connaît
static EtatRenvoi demander_creation(const FichierPose *pose, const WCHAR *nom, int dossier, EtiquetteFichier *etiquette)
{
    ElementCree e = { .dossier = (uint8_t)dossier };
    size_t debut_nom;
    AcquireSRWLockShared(&verrou_poses);
    const FichierPose *parent = dossier_pose(pose->chemin, wcslen(pose->chemin), &debut_nom);
    if (parent) {
        e.numero_annonce = parent->etiquette.numero_annonce;
        e.rang_dossier = parent->etiquette.rang;
    }
    ReleaseSRWLockShared(&verrou_poses);
    // Un nom que l'autre poste ne saurait pas lire resterait sans réponse
    if (!parent || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, nom, -1, e.nom, sizeof e.nom, NULL, NULL) <= 0 ||
        !chemin_relatif_valide(e.nom, strlen(e.nom)))
        return RENVOI_IMPOSSIBLE;
    etiquette->numero_annonce = e.numero_annonce;
    return la_bas.creer(&e, &etiquette->rang);
}

// L'autre poste a maintenant cet élément : il devient un élément posé comme les autres
static void etablir(FichierPose *pose, EtiquetteFichier etiquette, int dossier)
{
    AcquireSRWLockExclusive(&verrou_poses);
    pose->etiquette = etiquette;
    pose->dossier = dossier;
    pose->nouveau = pose->garde_ici = 0;
    pose->echeance_tenue = GetTickCount64();
    ReleaseSRWLockExclusive(&verrou_poses);
}

// Renvoie le délai avant un nouvel essai, 0 si c'est réglé
static DWORD creer_dossier_la_bas(FichierPose *pose, const WCHAR *complet, const WCHAR *nom)
{
    EtiquetteFichier etiquette = { 0 };
    EtatRenvoi etat = demander_creation(pose, nom, 1, &etiquette);
    printf("Fichiers à la demande : dossier « %ls » créé ici : %s\n", pose->chemin,
           issue_du_renvoi(etat, "ajouté là-bas"));
    if (etat == RENVOI_LIAISON_COUPEE)
        return DELAI_NOUVEL_ENVOI_MS;
    if (etat == RENVOI_FAIT) {
        etablir(pose, etiquette, 1);
        regarder_contenu(pose->chemin, complet);
    } else {
        avertir(complet, etat, GESTE_ENREGISTRER);
    }
    return 0;
}

// Élément posé, à sa place actuelle
static int regarder_ici(const FichierPose *pose, WCHAR complet[MAX_PATH], WIN32_FIND_DATAW *d)
{
    if (swprintf(complet, MAX_PATH, L"%ls\\%ls", racine, pose->chemin) < 0)
        return 0;
    HANDLE recherche = FindFirstFileW(complet, d);
    if (recherche == INVALID_HANDLE_VALUE)
        return 0;
    FindClose(recherche);
    return 1;
}

typedef enum {
    LIEU_INCONNU,
    LIEU_PERDU,   // effacé, ou dans la corbeille d'ici
    LIEU_DEHORS,  // ailleurs sur le même disque
    LIEU_ICI,     // toujours dans le dossier de l'autre poste
} Lieu;

static HANDLE rouvrir(uint64_t identite, DWORD acces)
{
    FILE_ID_DESCRIPTOR id = { .dwSize = sizeof id, .Type = FileIdType, .FileId.QuadPart = (LONGLONG)identite };
    return OpenFileById(dossier_surveille, &id, acces, PARTAGE_TOTAL, NULL,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
}

// Où se trouve maintenant cet élément. arrivee reçoit son chemin sous racine s'il y est encore
static Lieu chercher(uint64_t identite, WCHAR arrivee[MAX_PATH])
{
    WCHAR complet[1024], base[MAX_PATH + 8];
    if (identite == IDENTITE_PERDUE)
        return LIEU_PERDU;
    HANDLE f = rouvrir(identite, FILE_READ_ATTRIBUTES);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_INVALID_PARAMETER || GetLastError() == ERROR_FILE_NOT_FOUND ? LIEU_PERDU
                                                                                                   : LIEU_INCONNU;
    DWORD n = GetFinalPathNameByHandleW(f, complet, _countof(complet), VOLUME_NAME_DOS);
    DWORD b = GetFinalPathNameByHandleW(dossier_surveille, base, _countof(base), VOLUME_NAME_DOS);
    CloseHandle(f);
    if (!n || !b || b >= _countof(base))
        return LIEU_INCONNU;
    if (n >= _countof(complet))
        return LIEU_DEHORS;
    if (n > b && est_dans_le_dossier(complet, base))
        return n - b <= MAX_PATH && !wcscpy_s(arrivee, MAX_PATH, complet + b + 1) ? LIEU_ICI : LIEU_INCONNU;
    // Après « \\?\C: ». Un fichier effacé qu'un programme tient encore se trouve dans le second.
    static const WCHAR CORBEILLE[] = L"\\$Recycle.Bin\\", EFFACES[] = L"\\$Extend\\$Deleted\\";
    if (n > 6 && (!_wcsnicmp(complet + 6, CORBEILLE, _countof(CORBEILLE) - 1) ||
                  !_wcsnicmp(complet + 6, EFFACES, _countof(EFFACES) - 1)))
        return LIEU_PERDU;
    return LIEU_DEHORS;
}

// Écrit dans f tout le contenu de l'original, avec sa date
static int copier_original(HANDLE f, const FichierPose *pose)
{
    uint8_t *tampon = malloc(TAILLE_MAX_TRANCHE_FICHIER);
    uint64_t position = 0;
    int reussi = tampon != NULL;
    while (reussi && position < pose->taille_connue) {
        DWORD ecrits = 0;
        uint32_t n = (uint32_t)min((uint64_t)TAILLE_MAX_TRANCHE_FICHIER, pose->taille_connue - position);
        reussi =
            !InterlockedCompareExchange(&en_arret, 0, 0) &&
            lire_tranche(pose->etiquette.numero_annonce, pose->etiquette.rang, position, tampon, n) == (int64_t)n &&
            WriteFile(f, tampon, n, &ecrits, NULL) && ecrits == n;
        position += n;
    }
    free(tampon);
    const int64_t date = pose->date_connue * 10 + ECART_1601_1970;
    FILETIME ecriture = { (DWORD)date, (DWORD)(date >> 32) };
    return reussi && SetFileTime(f, &ecriture, NULL, &ecriture);
}

// Fichier jamais lu et sorti du dossier de l'autre poste : selon les postes, Windows n'en fait plus venir le contenu.
// Un fichier ordinaire est écrit à côté, puis prend sa place.
static int remplacer_dehors(const FichierPose *pose)
{
    WCHAR complet[MAX_PATH], dossier[MAX_PATH], provisoire[MAX_PATH];
    HANDLE f = rouvrir(pose->identite, FILE_READ_ATTRIBUTES);
    DWORD n = f == INVALID_HANDLE_VALUE ? 0 : GetFinalPathNameByHandleW(f, complet, MAX_PATH, VOLUME_NAME_DOS);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    if (!n || n >= MAX_PATH)
        return 0;
    wcscpy_s(dossier, MAX_PATH, complet);
    dossier[place_du_nom(dossier, n)] = 0;
    if (!GetTempFileNameW(dossier, L"prt", 0, provisoire))
        return 0;
    f = CreateFileW(provisoire, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    int reussi = f != INVALID_HANDLE_VALUE && copier_original(f, pose);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    // Déplacé encore, ou remplacé, pendant ce temps : ce qui a pris sa place n'est pas touché
    reussi = reussi && lire_identite(complet) == pose->identite &&
             MoveFileExW(provisoire, complet, MOVEFILE_REPLACE_EXISTING);
    if (!reussi)
        DeleteFileW(provisoire);
    return reussi;
}

// Fait venir le contenu d'un fichier que l'autre poste va remplacer ou effacer.
// dehors : sorti du dossier de l'autre poste, il devient un fichier ordinaire, qui se lira encore sans le partage.
// Renvoie 0 en cas d'échec ; delai reçoit alors le délai avant un nouvel essai, s'il a un sens.
static int completer(FichierPose *pose, int dehors, DWORD *delai)
{
    FILE_ATTRIBUTE_TAG_INFO infos;
    HANDLE f = rouvrir(pose->identite, GENERIC_READ | WRITE_DAC);
    if (f == INVALID_HANDLE_VALUE) {
        *delai = GetLastError() == ERROR_SHARING_VIOLATION ? DELAI_OUVERT_MS : 0;
        return 0;
    }
    HRESULT r = S_OK;
    CF_PLACEHOLDER_STATE etat = CF_PLACEHOLDER_STATE_NO_STATES;
    if (GetFileInformationByHandleEx(f, FileAttributeTagInfo, &infos, sizeof infos))
        etat = CfGetPlaceholderStateFromAttributeTag(infos.FileAttributes, infos.ReparseTag);
    const int absent = (etat & CF_PLACEHOLDER_STATE_PARTIAL) != 0;
    if (absent && !dehors)
        r = CfHydratePlaceholder(f, (LARGE_INTEGER){ 0 }, (LARGE_INTEGER){ .QuadPart = -1 }, CF_HYDRATE_FLAG_NONE,
                                 NULL);
    else if (!absent && dehors && (etat & CF_PLACEHOLDER_STATE_PLACEHOLDER))
        r = CfRevertPlaceholder(f, CF_REVERT_FLAG_NONE, NULL);
    CloseHandle(f);
    int reussi = SUCCEEDED(r);
    if (absent && dehors) {
        reussi = remplacer_dehors(pose);
        // Ce fichier-là n'existe plus
        if (reussi)
            pose->identite = IDENTITE_PERDUE;
    }
    if (!reussi)
        printf("Fichiers à la demande : contenu de « %ls », déplacé ici, pas obtenu (0x%08lx)\n", pose->chemin,
               (unsigned long)r);
    *delai = InterlockedCompareExchange(&blocage_voulu, 0, 0) ? DELAI_NOUVEL_ENVOI_MS : 0;
    return reussi;
}

// Renommé ou déplacé, un fichier n'est plus « à jour » pour Windows : il le redevient si son contenu n'a pas changé
static void remettre_intact(const FichierPose *pose)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (!regarder_ici(pose, chemin, &d) || est_fichier_intact(&d) ||
        !(CfGetPlaceholderStateFromFindData(&d) & CF_PLACEHOLDER_STATE_PLACEHOLDER) ||
        (uint64_t)taille_lue(&d) != pose->taille_connue || date_en_microsecondes(date_windows(&d)) != pose->date_connue)
        return;
    HANDLE f =
        CreateFileW(chemin, FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES, PARTAGE_TOTAL, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    FILE_BASIC_INFO infos;
    HRESULT r = CfUpdatePlaceholder(f, NULL, &pose->etiquette, sizeof pose->etiquette, NULL, 0,
                                    CF_UPDATE_FLAG_MARK_IN_SYNC, NULL, NULL);
    // Un programme y a écrit pendant ce temps : il est à renvoyer
    if (SUCCEEDED(r) && GetFileInformationByHandleEx(f, FileBasicInfo, &infos, sizeof infos) &&
        infos.LastWriteTime.QuadPart != date_windows(&d))
        CfSetInSyncState(f, CF_IN_SYNC_STATE_NOT_IN_SYNC, CF_SET_IN_SYNC_FLAG_NONE, NULL);
    CloseHandle(f);
}

// Renvoie le contenu du fichier s'il a été modifié, ou l'élément s'il est nouveau.
// Rend le délai avant un nouvel essai, 0 si c'est réglé.
static DWORD envoyer_si_modifie(FichierPose *pose)
{
    WCHAR chemin[MAX_PATH], arrivee[MAX_PATH];
    WIN32_FIND_DATAW d;
    AcquireSRWLockShared(&verrou_poses);
    EtiquetteFichier etiquette = pose->etiquette;
    ReleaseSRWLockShared(&verrou_poses);
    if (!regarder_ici(pose, chemin, &d))
        return 0;
    const uint64_t identite = lire_identite(chemin);
    // Parti puis revenu, sous le même nom
    if (pose->revenu && !pose->nouveau && identite == pose->identite) {
        remettre_intact(pose);
        if (!regarder_ici(pose, chemin, &d))
            return 0;
    }
    pose->revenu = PAS_REVENU;
    if (pose->nouveau ? !est_a_envoyer(pose, &d) : est_fichier_intact(&d) && pose->taille_connue != ORIGINAL_ABSENT) {
        pose->identite = identite;
        return 0;
    }
    // Un autre fichier a pris sa place, et l'ancien existe encore sous un autre nom : il attend peut-être toujours son
    // contenu, qui n'existera plus là-bas une fois l'original remplacé
    if (!pose->dossier && !pose->nouveau && pose->identite && pose->identite != identite) {
        DWORD delai = 0;
        Lieu lieu = chercher(pose->identite, arrivee);
        if ((lieu == LIEU_ICI || lieu == LIEU_DEHORS) && !completer(pose, lieu == LIEU_DEHORS, &delai)) {
            if (!delai)
                avertir(chemin, RENVOI_IMPOSSIBLE, GESTE_ENREGISTRER);
            return delai;
        }
    }
    pose->identite = identite;
    if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (pose->nouveau)
            return creer_dossier_la_bas(pose, chemin, d.cFileName);
        if (pose->dossier)
            regarder_contenu(pose->chemin, chemin);
        return 0;
    }
    // Personne d'autre n'y écrit pendant l'envoi : l'autre poste reçoit une version cohérente, celle qui est marquée ensuite
    HANDLE f = CreateFileW(chemin, GENERIC_READ | WRITE_DAC, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_SHARING_VIOLATION ? DELAI_OUVERT_MS : 0;
    DWORD delai = 0;
    FILE_BASIC_INFO infos;
    LARGE_INTEGER taille;
    if (GetFileInformationByHandleEx(f, FileBasicInfo, &infos, sizeof infos) && GetFileSizeEx(f, &taille) &&
        (infos.LastWriteTime.QuadPart != pose->date_envoyee || taille.QuadPart != pose->taille_envoyee)) {
        ULONGLONG debut = GetTickCount64();
        EtatRenvoi etat = pose->nouveau ? demander_creation(pose, d.cFileName, 0, &etiquette) : RENVOI_SUITE;
        if (etat == RENVOI_SUITE)
            etat = envoyer_fichier(f, pose, etiquette, taille.QuadPart, infos.LastWriteTime.QuadPart);
        printf("Fichiers à la demande : « %ls » %s ici, %lld octet(s) : %s (%llu ms)\n", pose->chemin,
               pose->nouveau ? "créé" : "modifié", taille.QuadPart,
               issue_du_renvoi(etat, pose->nouveau ? "ajouté là-bas" : "l'original est remplacé"),
               GetTickCount64() - debut);
        if (pose->nouveau && etat == RENVOI_LIAISON_COUPEE) {
            // Rien ne le tenait pendant la coupure, il n'a pas d'original : il part à la reprise
            delai = DELAI_NOUVEL_ENVOI_MS;
        } else {
            pose->date_envoyee = infos.LastWriteTime.QuadPart;
            pose->taille_envoyee = taille.QuadPart;
            if (etat != RENVOI_FAIT)
                avertir(chemin, etat, GESTE_ENREGISTRER);
        }
        if (etat == RENVOI_FAIT) {
            pose->taille_connue = (uint64_t)taille.QuadPart;
            pose->date_connue = date_en_microsecondes(infos.LastWriteTime.QuadPart);
            if (pose->nouveau)
                etablir(pose, etiquette, 0);
            // Remplacé par un programme, ou créé, c'est un fichier ordinaire : il prend son étiquette.
            // Un fichier posé que l'utilisateur a renommé, puis modifié, porte encore l'ancienne.
            HRESULT r = CfGetPlaceholderStateFromFindData(&d) & CF_PLACEHOLDER_STATE_PLACEHOLDER
                            ? CfUpdatePlaceholder(f, NULL, &etiquette, sizeof etiquette, NULL, 0,
                                                  CF_UPDATE_FLAG_MARK_IN_SYNC, NULL, NULL)
                            : CfConvertToPlaceholder(f, &etiquette, sizeof etiquette, CF_CONVERT_FLAG_MARK_IN_SYNC, NULL,
                                                     NULL);
            if (FAILED(r))
                printf("Fichiers à la demande : « %ls » pas remis à jour ici (0x%08lx)\n", chemin, (unsigned long)r);
        }
    }
    CloseHandle(f);
    return delai;
}

// --- Renommés, déplacés ou effacés ici

static DWORD renvoyer_si_modifie(FichierPose *pose);
static DWORD suivre_deplacement(FichierPose *pose, const WCHAR *arrivee);

static int est_ici(const FichierPose *pose)
{
    WCHAR chemin[MAX_PATH];
    return swprintf(chemin, MAX_PATH, L"%ls\\%ls", racine, pose->chemin) > 0 &&
           GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES;
}

// Éléments posés de ce dossier, celui-ci compris, ou ce seul fichier. À libérer ; NULL si la mémoire manque.
static FichierPose **poses_du_dossier(const WCHAR *dossier, size_t *nombre)
{
    FichierPose **trouvees = NULL;
    size_t n = 0, place = 0;
    AcquireSRWLockShared(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES; i++)
        for (FichierPose *f = poses[i]; f; f = f->suivant) {
            if (!est_dans_le_dossier(f->chemin, dossier))
                continue;
            if (n == place) {
                FichierPose **agrandi = realloc(trouvees, (place = place ? 2 * place : 16) * sizeof *trouvees);
                if (!agrandi) {
                    free(trouvees);
                    ReleaseSRWLockShared(&verrou_poses);
                    return NULL;
                }
                trouvees = agrandi;
            }
            trouvees[n++] = f;
        }
    ReleaseSRWLockShared(&verrou_poses);
    *nombre = n;
    return trouvees;
}

// Ce que devient ici le contenu de ce dossier, ou ce fichier, ne concerne plus l'autre poste
static void ne_plus_suivre(const WCHAR *dossier)
{
    AcquireSRWLockExclusive(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES; i++)
        for (FichierPose *f = poses[i]; f; f = f->suivant)
            if (est_dans_le_dossier(f->chemin, dossier))
                f->identite = 0;
    ReleaseSRWLockExclusive(&verrou_poses);
}

// L'autre poste a effacé ce dossier : ce qui y reviendrait serait nouveau
static void retirer_poses(const WCHAR *dossier)
{
    AcquireSRWLockExclusive(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES; i++)
        for (FichierPose *f = poses[i], *suivant; f; f = suivant) {
            suivant = f->suivant;
            if (est_dans_le_dossier(f->chemin, dossier))
                retirer_pose(f);
        }
    ReleaseSRWLockExclusive(&verrou_poses);
}

// L'autre poste a renommé cet élément lui aussi : lui et ce qu'il contient sont maintenant à arrivee
static void deplacer_poses(const FichierPose *pose, const WCHAR *arrivee)
{
    WCHAR ancien[MAX_PATH];
    FichierPose *deplacees = NULL;
    const ULONGLONG maintenant = GetTickCount64();
    wcscpy_s(ancien, MAX_PATH, pose->chemin);
    AcquireSRWLockExclusive(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES; i++)
        for (FichierPose *f = poses[i], *suivant; f; f = suivant) {
            suivant = f->suivant;
            if (est_dans_le_dossier(f->chemin, ancien)) {
                detacher_pose(f);
                f->suivant = deplacees;
                deplacees = f;
            } else if (est_dans_le_dossier(f->chemin, arrivee)) {
                retirer_pose(f);
            }
        }
    while (deplacees) {
        FichierPose *f = deplacees;
        deplacees = f->suivant;
        deplacer_chemin(&f->chemin, ancien, arrivee);
        FichierPose **place = &poses[case_du_chemin(f->chemin, wcslen(f->chemin))];
        f->suivant = *place;
        *place = f;
        f->echeance_tenue = maintenant;
        // Modifié avant d'être renommé, ou rempli entre-temps
        f->echeance = maintenant;
    }
    ReleaseSRWLockExclusive(&verrou_poses);
}

// Avant d'effacer un original : ce qui en est encore attendu ici doit arriver,
// et ce qui est sorti du dossier effacé doit suivre.
// Renvoie 0 si ce n'est pas possible, avec le délai avant un nouvel essai s'il a un sens.
static int mettre_a_l_abri(const FichierPose *pose, DWORD *delai)
{
    WCHAR dossier[MAX_PATH], arrivee[MAX_PATH];
    size_t nombre;
    wcscpy_s(dossier, MAX_PATH, pose->chemin);
    FichierPose **contenu = poses_du_dossier(dossier, &nombre);
    int reussi = contenu != NULL;
    *delai = 0;
    for (size_t i = 0; i < nombre && reussi; i++) {
        FichierPose *f = contenu[i];
        // Un dossier déplacé auparavant a emporté les siens
        if (f->nouveau || !f->identite || f->retiree || !est_dans_le_dossier(f->chemin, dossier))
            continue;
        Lieu lieu = chercher(f->identite, arrivee);
        if (lieu == LIEU_INCONNU) {
            *delai = DELAI_NOUVEL_ENVOI_MS;
            reussi = 0;
        } else if (lieu == LIEU_ICI && f != pose && !est_dans_le_dossier(arrivee, dossier)) {
            *delai = suivre_deplacement(f, arrivee);
            reussi = !*delai && (f->retiree || !est_dans_le_dossier(f->chemin, dossier));
        } else if (lieu != LIEU_PERDU && !f->dossier) {
            reussi = completer(f, lieu == LIEU_DEHORS, delai);
        }
    }
    free(contenu);
    return reussi;
}

// L'élément n'est plus ici : l'original va à la corbeille de l'autre poste
static DWORD suivre_effacement(FichierPose *pose)
{
    WCHAR chemin[MAX_PATH];
    DWORD delai = 0;
    if (!pose->dossier && pose->taille_connue == ORIGINAL_ABSENT) {
        pose->identite = 0;
        return 0;
    }
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    if (mettre_a_l_abri(pose, &delai)) {
        ElementEfface e = { pose->etiquette.numero_annonce, 0, pose->etiquette.rang, pose->taille_connue,
                            pose->date_connue };
        etat = la_bas.effacer(&e);
        delai = etat == RENVOI_LIAISON_COUPEE ? DELAI_NOUVEL_ENVOI_MS : 0;
    }
    if (delai)
        return delai;
    printf("Fichiers à la demande : « %ls » effacé ici : %s\n", pose->chemin,
           issue_du_renvoi(etat, "l'original est à la corbeille là-bas"));
    if (etat != RENVOI_FAIT) {
        if (swprintf(chemin, MAX_PATH, L"%ls\\%ls", racine, pose->chemin) > 0)
            avertir(chemin, etat, GESTE_EFFACER);
        ne_plus_suivre(pose->chemin);
    } else if (pose->dossier) {
        wcscpy_s(chemin, MAX_PATH, pose->chemin);
        retirer_poses(chemin);
    } else {
        // Recréé ici, ou restauré, il repartira
        AcquireSRWLockExclusive(&verrou_poses);
        pose->taille_connue = ORIGINAL_ABSENT;
        pose->identite = 0;
        pose->date_envoyee = pose->taille_envoyee = -1;
        ReleaseSRWLockExclusive(&verrou_poses);
    }
    return 0;
}

// L'autre poste a-t-il ce dossier ? Créé ou renommé ici, il l'est d'abord là-bas.
// Renvoie sa pose, ou NULL ; delai reçoit alors le délai avant un nouvel essai, s'il a un sens.
static FichierPose *assurer_dossier(const WCHAR *chemin, size_t longueur, DWORD *delai)
{
    uint32_t numero_case;
    *delai = 0;
    AcquireSRWLockShared(&verrou_poses);
    FichierPose *f = trouver_pose(chemin, longueur, &numero_case);
    ReleaseSRWLockShared(&verrou_poses);
    if (f && !f->nouveau)
        return f->dossier ? f : NULL;
    size_t n = place_du_nom(chemin, longueur);
    if (n < 2 || !assurer_dossier(chemin, n - 1, delai))
        return NULL;
    AcquireSRWLockExclusive(&verrou_poses);
    noter_element(chemin, longueur, FILE_ACTION_ADDED, GetTickCount64());
    f = trouver_pose(chemin, longueur, &numero_case);
    ReleaseSRWLockExclusive(&verrou_poses);
    if (!f)
        return NULL;
    *delai = renvoyer_si_modifie(f);
    AcquireSRWLockShared(&verrou_poses);
    f = trouver_pose(chemin, longueur, &numero_case);
    ReleaseSRWLockShared(&verrou_poses);
    return f && f->dossier && !f->nouveau ? f : NULL;
}

// L'autre poste refuse : l'élément garde ici son nouveau nom, et là-bas l'ancien
static void garder_ici(FichierPose *pose, const WCHAR *arrivee, EtatRenvoi etat)
{
    WCHAR complet[MAX_PATH];
    WIN32_FIND_DATAW d;
    uint32_t numero_case;
    AcquireSRWLockShared(&verrou_poses);
    FichierPose *nouveau = trouver_pose(arrivee, wcslen(arrivee), &numero_case);
    ReleaseSRWLockShared(&verrou_poses);
    if (nouveau && nouveau->nouveau && regarder_ici(nouveau, complet, &d)) {
        nouveau->garde_ici = 1;
        nouveau->dossier = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        nouveau->date_envoyee = date_windows(&d);
        nouveau->taille_envoyee = taille_lue(&d);
    }
    if (swprintf(complet, MAX_PATH, L"%ls\\%ls", racine, arrivee) > 0)
        avertir(complet, etat, GESTE_RENOMMER);
    ne_plus_suivre(pose->chemin);
}

// L'élément a pris ici la place d'un autre, que l'autre poste a encore. Renvoie 1 si la place est libérée là-bas ;
// 0 si tout est réglé, ou à refaire après ce délai.
static int liberer_place(FichierPose *pose, FichierPose *occupant, DWORD *delai)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    *delai = 0;
    const int present = regarder_ici(occupant, chemin, &d);
    if (occupant->dossier || pose->dossier || !present ||
        (CfGetPlaceholderStateFromFindData(&d) & CF_PLACEHOLDER_STATE_PARTIAL)) {
        const int dossier = occupant->dossier;
        *delai = suivre_effacement(occupant);
        if (!*delai && (dossier ? occupant->retiree : occupant->taille_connue == ORIGINAL_ABSENT))
            return 1;
        if (!*delai)
            ne_plus_suivre(pose->chemin);
        return 0;
    }
    // Un programme a enregistré à côté, puis renommé : l'original reçoit ce contenu, et le provisoire disparaît
    *delai = envoyer_si_modifie(occupant);
    if (*delai)
        return 0;
    if (regarder_ici(occupant, chemin, &d) && est_fichier_intact(&d)) {
        pose->identite = IDENTITE_PERDUE;
        *delai = suivre_effacement(pose);
    } else {
        ne_plus_suivre(pose->chemin);
    }
    return 0;
}

// L'élément se trouve maintenant à arrivee, sous racine
static DWORD suivre_deplacement(FichierPose *pose, const WCHAR *arrivee)
{
    ElementDeplace e = { .numero_annonce = pose->etiquette.numero_annonce, .rang = pose->etiquette.rang,
                         .rang_dossier = MEME_DOSSIER };
    const size_t longueur = wcslen(arrivee), nom = place_du_nom(arrivee, longueur);
    const size_t ancien_nom = place_du_nom(pose->chemin, wcslen(pose->chemin));
    EtatRenvoi etat = RENVOI_IMPOSSIBLE;
    DWORD delai = 0;
    uint32_t numero_case;
    int possible =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arrivee + nom, -1, e.nom, sizeof e.nom, NULL, NULL) > 0 &&
        chemin_relatif_valide(e.nom, strlen(e.nom));
    if (possible &&
        (nom != ancien_nom || CompareStringOrdinal(arrivee, (int)nom, pose->chemin, (int)nom, TRUE) != CSTR_EQUAL)) {
        const FichierPose *dossier = nom > 1 ? assurer_dossier(arrivee, nom - 1, &delai) : NULL;
        if (delai)
            return delai;
        // Le dossier vient d'être renommé là-bas, et l'a emporté
        if (pose->retiree || !wcscmp(pose->chemin, arrivee))
            return 0;
        possible = dossier != NULL;
        if (dossier) {
            e.numero_dossier = dossier->etiquette.numero_annonce;
            e.rang_dossier = dossier->etiquette.rang;
        }
    }
    if (possible) {
        AcquireSRWLockShared(&verrou_poses);
        FichierPose *occupant = trouver_pose(arrivee, longueur, &numero_case);
        ReleaseSRWLockShared(&verrou_poses);
        if (occupant && occupant != pose && !occupant->nouveau &&
            (occupant->dossier || occupant->taille_connue != ORIGINAL_ABSENT) && !liberer_place(pose, occupant, &delai))
            return delai;
        etat = la_bas.deplacer(&e);
    }
    if (etat == RENVOI_LIAISON_COUPEE)
        return DELAI_NOUVEL_ENVOI_MS;
    printf("Fichiers à la demande : « %ls » devenu « %ls » ici : %s\n", pose->chemin, arrivee,
           issue_du_renvoi(etat, "renommé aussi là-bas"));
    if (etat != RENVOI_FAIT) {
        garder_ici(pose, arrivee, etat);
        return 0;
    }
    deplacer_poses(pose, arrivee);
    if (!pose->dossier)
        remettre_intact(pose);
    return 0;
}

// Élément le plus haut à avoir disparu avec celui-ci : un dossier emporte ce qu'il contient.
// NULL si le dossier disparu n'est pas à l'autre poste : un ménage dans celui du partage reste ici.
static FichierPose *premier_disparu(FichierPose *pose)
{
    for (;;) {
        WCHAR parent[MAX_PATH];
        uint32_t numero_case;
        size_t n = place_du_nom(pose->chemin, wcslen(pose->chemin));
        if (swprintf(parent, MAX_PATH, L"%ls\\%.*ls", racine, (int)n, pose->chemin) < 0)
            return NULL;
        if (GetFileAttributesW(parent) != INVALID_FILE_ATTRIBUTES)
            return pose;
        AcquireSRWLockShared(&verrou_poses);
        pose = n > 1 ? trouver_pose(pose->chemin, n - 1, &numero_case) : NULL;
        ReleaseSRWLockShared(&verrou_poses);
        if (!pose)
            return NULL;
    }
}

// L'élément n'est plus à sa place : renommé, déplacé ou effacé
static DWORD suivre_disparu(FichierPose *pose)
{
    WCHAR arrivee[MAX_PATH];
    const int arret = InterlockedCompareExchange(&en_arret, 0, 0);
    FichierPose *haut = la_bas.effacer && la_bas.deplacer ? premier_disparu(pose) : NULL;
    if (!haut || haut->nouveau || !haut->identite || (arret && limite_arret && GetTickCount64() > limite_arret))
        return 0;
    if (InterlockedCompareExchange(&blocage_voulu, 0, 0))
        return DELAI_NOUVEL_ENVOI_MS;
    const Lieu lieu = chercher(haut->identite, arrivee);
    const size_t longueur = lieu == LIEU_ICI ? wcslen(arrivee) : 0,
                 nom = lieu == LIEU_ICI ? place_du_nom(arrivee, longueur) : 0;
    // Un éditeur écarte le fichier (« x~ »), ou l'efface, avant de l'écrire de nouveau
    if (lieu == LIEU_INCONNU || lieu == LIEU_PERDU ||
        (lieu == LIEU_ICI && est_fichier_de_travail(arrivee + nom, longueur - nom))) {
        const ULONGLONG maintenant = GetTickCount64(), sur = derniere_disparition + DELAI_EFFACEMENT_MS;
        if (maintenant < sur)
            return arret ? 0 : (DWORD)(sur - maintenant);
        if (lieu == LIEU_INCONNU)
            return arret ? 0 : DELAI_NOUVEL_ENVOI_MS;
    }
    const DWORD delai = lieu == LIEU_ICI ? suivre_deplacement(haut, arrivee) : suivre_effacement(haut);
    if (!delai && haut != pose && !pose->retiree) {
        // Lui-même a pu changer avant que son dossier soit renommé
        AcquireSRWLockExclusive(&verrou_poses);
        pose->echeance = GetTickCount64();
        ReleaseSRWLockExclusive(&verrou_poses);
    }
    return delai;
}

// Élément posé disparu de sa place, et qui se trouve maintenant à celle de pose
static FichierPose *disparu_arrive_ici(const FichierPose *pose, uint64_t identite)
{
    FichierPose *trouves[8];
    int n = 0;
    if (!identite || !la_bas.deplacer)
        return NULL;
    AcquireSRWLockShared(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES && n < _countof(trouves); i++)
        for (FichierPose *f = poses[i]; f && n < _countof(trouves); f = f->suivant)
            if (f != pose && !f->nouveau && f->identite == identite)
                trouves[n++] = f;
    ReleaseSRWLockShared(&verrou_poses);
    for (int i = 0; i < n; i++)
        if (!est_ici(trouves[i]))
            return trouves[i];
    return NULL;
}

// Fait savoir à l'autre poste ce qu'est devenu cet élément. Rend le délai avant un nouvel essai, 0 si c'est réglé.
static DWORD renvoyer_si_modifie(FichierPose *pose)
{
    WCHAR chemin[MAX_PATH], arrivee[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (!regarder_ici(pose, chemin, &d))
        return suivre_disparu(pose);
    const uint64_t identite = lire_identite(chemin);
    if (pose->nouveau || identite != pose->identite) {
        FichierPose *ancien = disparu_arrive_ici(pose, identite);
        DWORD delai = ancien ? suivre_disparu(ancien) : 0;
        if (delai || pose->retiree)
            return delai;
    } else if (pose->revenu == REVENU_RENOMME && la_bas.deplacer && chercher(identite, arrivee) == LIEU_ICI) {
        // Seules ses majuscules ont changé
        const WCHAR *nom = arrivee + place_du_nom(arrivee, wcslen(arrivee));
        const WCHAR *ancien_nom = pose->chemin + place_du_nom(pose->chemin, wcslen(pose->chemin));
        if (wcscmp(nom, ancien_nom) && CompareStringOrdinal(nom, -1, ancien_nom, -1, TRUE) == CSTR_EQUAL) {
            DWORD delai = InterlockedCompareExchange(&blocage_voulu, 0, 0) ? DELAI_NOUVEL_ENVOI_MS
                                                                           : suivre_deplacement(pose, arrivee);
            if (delai)
                return delai;
        }
    }
    return envoyer_si_modifie(pose);
}

// --- Fil de la surveillance

// Regarde les éléments dont l'échéance est passée, ou tous ceux qui en ont une. Renvoie le délai jusqu'à la prochaine.
static DWORD renvoyer_modifies(int tous)
{
    // À l'arrêt, beaucoup de nouveaux peuvent attendre : ceux qui ne partent pas à temps restent ici
    limite_arret = tous ? GetTickCount64() + DUREE_MAX_RENVOI_ARRET_MS : 0;
    for (;;) {
        ULONGLONG maintenant = GetTickCount64(), prochaine = 0;
        FichierPose *choisi = NULL;
        // Les nouveaux attendent la fin d'une coupure, qui réveille la surveillance
        const int sans_nouveaux =
            tous ? maintenant > limite_arret : InterlockedCompareExchange(&blocage_voulu, 0, 0);
        AcquireSRWLockExclusive(&verrou_poses);
        for (int i = 0; i < NB_CASES_POSES && !choisi; i++)
            for (FichierPose *f = poses[i]; f && !choisi; f = f->suivant) {
                if (f->nouveau && sans_nouveaux)
                    continue;
                if (f->echeance && (tous || f->echeance <= maintenant)) {
                    choisi = f;
                    f->echeance = 0;
                } else if (f->echeance && (!prochaine || f->echeance < prochaine)) {
                    prochaine = f->echeance;
                }
            }
        ReleaseSRWLockExclusive(&verrou_poses);
        if (!choisi)
            return prochaine ? (DWORD)(prochaine - maintenant) : INFINITE;
        DWORD delai = renvoyer_si_modifie(choisi);
        if (delai && !tous) {
            AcquireSRWLockExclusive(&verrou_poses);
            choisi->echeance = GetTickCount64() + delai;
            ReleaseSRWLockExclusive(&verrou_poses);
        }
    }
}

// Donne au fichier la version annoncée de l'original. Renvoie 0 si un programme l'en empêche : à refaire.
static int dater_fichier(FichierPose *pose, const VersionOriginal *version)
{
    WCHAR chemin[MAX_PATH];
    WIN32_FIND_DATAW d;
    if (version->taille == pose->taille_connue && version->date_ecriture == pose->date_connue)
        return 1;
    if (swprintf(chemin, MAX_PATH, L"%ls\\%ls", racine, pose->chemin) < 0)
        return 1;
    HANDLE recherche = FindFirstFileW(chemin, &d);
    if (recherche == INVALID_HANDLE_VALUE)
        return 1;
    FindClose(recherche);
    if (!est_fichier_intact(&d)) {
        // La version connue ne change pas : l'autre poste refusera celle-ci, et les deux restent
        printf("Fichiers à la demande : l'original de « %ls » a changé, mais il est modifié ici : laissé\n", pose->chemin);
        return 1;
    }
    EtiquetteFichier etiquette = { version->numero_annonce, version->rang };
    CF_FS_METADATA m = { .FileSize.QuadPart = (LONGLONG)version->taille };
    m.BasicInfo.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    m.BasicInfo.LastWriteTime.QuadPart = version->date_ecriture * 10 + ECART_1601_1970;
    m.BasicInfo.CreationTime = m.BasicInfo.LastAccessTime = m.BasicInfo.ChangeTime = m.BasicInfo.LastWriteTime;
    // Sans droit de lecture, pour que l'antivirus ne le fasse pas venir
    HANDLE f = CreateFileW(chemin, FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    // VERIFY_IN_SYNC : refusé si un programme vient de le modifier
    HRESULT r = CfUpdatePlaceholder(f, &m, &etiquette, sizeof etiquette, NULL, 0,
                                    CF_UPDATE_FLAG_VERIFY_IN_SYNC | CF_UPDATE_FLAG_MARK_IN_SYNC | CF_UPDATE_FLAG_DEHYDRATE,
                                    NULL, NULL);
    CloseHandle(f);
    if (FAILED(r))
        return 0;
    pose->taille_connue = version->taille;
    pose->date_connue = version->date_ecriture;
    printf("Fichiers à la demande : « %ls » suit son original, %llu octet(s)\n", pose->chemin, pose->taille_connue);
    return 1;
}

// Applique les versions annoncées. Renvoie le délai avant un nouvel essai.
static DWORD dater_fichiers(void)
{
    DWORD delai = INFINITE;
    int numero_case = 0;
    for (FichierPose *f = pose_suivante(NULL, &numero_case); f; f = pose_suivante(f, &numero_case)) {
        if (f->tenu)
            continue;
        AcquireSRWLockExclusive(&verrou_poses);
        int a_dater = f->a_dater;
        VersionOriginal version = { f->etiquette.numero_annonce, f->etiquette.rang, f->taille_annoncee, f->date_annoncee };
        f->a_dater = 0;
        ReleaseSRWLockExclusive(&verrou_poses);
        if (a_dater && !dater_fichier(f, &version)) {
            delai = DELAI_OUVERT_MS;
            AcquireSRWLockExclusive(&verrou_poses);
            f->a_dater = 1;
            ReleaseSRWLockExclusive(&verrou_poses);
        }
    }
    return delai;
}

// Tient ou rend les fichiers posés, selon l'état de la liaison. Renvoie le délai avant un nouvel essai, pour ceux qu'un
// programme a ouverts en écriture avant la coupure.
static DWORD appliquer_blocage(void)
{
    static int bloque;
    const int voulu = InterlockedCompareExchange(&blocage_voulu, 0, 0) != 0;
    int tenus = 0, occupes = 0;
    if (!voulu && !bloque)
        return INFINITE;
    ULONGLONG debut = GetTickCount64();
    int numero_case = 0;
    for (FichierPose *f = pose_suivante(NULL, &numero_case); f; f = pose_suivante(f, &numero_case)) {
        if (f->dossier || (voulu && f->nouveau))
            continue;
        if (!voulu && f->tenu) {
            CloseHandle(f->tenu);
            f->tenu = NULL;
            tenus++;
        } else if (voulu && !f->tenu && InterlockedCompareExchange(&f->lectures, 0, 0)) {
            // L'ouvrir attendrait la fin de cette lecture, donc le retour de la liaison
            occupes++;
        } else if (voulu && !f->tenu) {
            WCHAR chemin[MAX_PATH];
            HANDLE h = INVALID_HANDLE_VALUE;
            InterlockedExchangePointer((PVOID volatile *)&prise_en_cours, f);
            if (swprintf(chemin, MAX_PATH, L"%ls\\%ls", racine, f->chemin) > 0)
                h = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT,
                                NULL);
            DWORD erreur = GetLastError();
            InterlockedExchangePointer((PVOID volatile *)&prise_en_cours, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                f->tenu = h;
                tenus++;
            } else if (erreur == ERROR_SHARING_VIOLATION) {
                occupes++;
            }
        }
    }
    if (tenus || (voulu && !bloque))
        printf("Fichiers à la demande : %d fichier(s) %s, %d en cours d'usage par un programme (%llu ms)\n", tenus,
               voulu ? "tenu(s), liaison coupée : pas d'enregistrement possible" : "rendu(s)", occupes,
               GetTickCount64() - debut);
    bloque = voulu;
    return voulu && occupes ? DELAI_OUVERT_MS : INFINITE;
}

// Un essai qui permet tout aux autres : refusé, c'est qu'un programme interdit cet accès
static int est_interdit(const WCHAR *chemin, DWORD acces)
{
    HANDLE f = CreateFileW(chemin, acces, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(f);
    return 0;
}

static void annoncer_si_change(FichierPose *f, const TenueOriginal *tenue)
{
    const int meme_fichier = f->tenue.numero_annonce == tenue->numero_annonce && f->tenue.rang == tenue->rang;
    if (f->annoncee && !meme_fichier && annoncer_tenue) {
        // Posé de nouveau depuis, sous une autre étiquette : l'original de la précédente est à rendre
        TenueOriginal rendue = f->tenue;
        rendue.interdits = 0;
        annoncer_tenue(&rendue);
        f->annoncee = 0;
    }
    if (annoncer_tenue && (f->annoncee ? f->a_redire || f->tenue.interdits != tenue->interdits : tenue->interdits)) {
        annoncer_tenue(tenue);
        f->annoncee = 1;
    }
    f->a_redire = 0;
    f->tenue = *tenue;
}

// Annonce à l'autre poste ce que les programmes d'ici interdisent sur les fichiers posés. Renvoie le délai avant le
// prochain essai.
static DWORD suivre_tenues(void)
{
    ULONGLONG maintenant = GetTickCount64(), prochaine = 0;
    int numero_case = 0;
    const int redire = InterlockedExchange(&tenues_a_redire, 0) != 0;
    for (FichierPose *f = pose_suivante(NULL, &numero_case); f; f = pose_suivante(f, &numero_case)) {
        if (f->dossier || f->nouveau)
            continue;
        AcquireSRWLockExclusive(&verrou_poses);
        if (redire && f->annoncee) {
            f->a_redire = 1;
            f->echeance_tenue = maintenant;
        }
        // Liaison coupée : l'échéance attend la reprise, qui réveille la surveillance
        if (f->tenu || InterlockedCompareExchange(&blocage_voulu, 0, 0)) {
            ReleaseSRWLockExclusive(&verrou_poses);
            continue;
        }
        // Ouvrir un fichier en cours de lecture attendrait ses octets
        if (f->echeance_tenue && f->echeance_tenue <= maintenant && InterlockedCompareExchange(&f->lectures, 0, 0))
            f->echeance_tenue = maintenant + DELAI_OUVERT_MS;
        int regarder = f->echeance_tenue && f->echeance_tenue <= maintenant;
        if (regarder)
            f->echeance_tenue = 0;
        TenueOriginal tenue = { f->etiquette.numero_annonce, f->etiquette.rang, 0 };
        ReleaseSRWLockExclusive(&verrou_poses);
        WCHAR chemin[MAX_PATH];
        if (regarder && swprintf(chemin, MAX_PATH, L"%ls\\%ls", racine, f->chemin) > 0) {
            InterlockedExchangePointer((PVOID volatile *)&prise_en_cours, f);
            tenue.interdits = (est_interdit(chemin, FILE_WRITE_DATA) ? INTERDIT_ECRIRE : 0) |
                              (est_interdit(chemin, DELETE) ? INTERDIT_EFFACER : 0);
            InterlockedExchangePointer((PVOID volatile *)&prise_en_cours, NULL);
            annoncer_si_change(f, &tenue);
        }
        AcquireSRWLockExclusive(&verrou_poses);
        if (f->tenue.interdits && !f->echeance_tenue)
            f->echeance_tenue = maintenant + PERIODE_TENUE_MS;
        if (f->echeance_tenue && (!prochaine || f->echeance_tenue < prochaine))
            prochaine = f->echeance_tenue;
        ReleaseSRWLockExclusive(&verrou_poses);
    }
    if (!prochaine)
        return INFINITE;
    maintenant = GetTickCount64();
    return prochaine > maintenant ? (DWORD)(prochaine - maintenant) : 0;
}

// Éléments nommés dans les avis de Windows ; taille 0 : il y en avait trop, tous sont à regarder
static void noter_avis(const BYTE *avis, DWORD taille)
{
    ULONGLONG echeance = GetTickCount64() + DELAI_CALME_MS;
    if (!taille)
        printf("Fichiers à la demande : trop de changements à la fois, tous les éléments posés sont regardés\n");
    AcquireSRWLockExclusive(&verrou_poses);
    for (int i = 0; !taille && i < NB_CASES_POSES; i++)
        for (FichierPose *f = poses[i]; f; f = f->suivant) {
            f->echeance = echeance;
            f->revenu = REVENU;
            derniere_disparition = GetTickCount64();
        }
    while (taille) {
        const FILE_NOTIFY_INFORMATION *a = (const FILE_NOTIFY_INFORMATION *)avis;
        noter_element(a->FileName, a->FileNameLength / sizeof(WCHAR), a->Action, echeance);
        if (!a->NextEntryOffset)
            break;
        avis += a->NextEntryOffset;
    }
    ReleaseSRWLockExclusive(&verrou_poses);
}

static DWORD WINAPI surveiller_dossier(LPVOID parametre)
{
    (void)parametre;
    static DWORD avis[16384];
    OVERLAPPED demande = { .hEvent = CreateEventW(NULL, TRUE, FALSE, NULL) };
    HANDLE evenements[] = { arret_surveillance, demande.hEvent, reveil };
    int fini = 0;
    while (!fini) {
        ResetEvent(demande.hEvent);
        if (!ReadDirectoryChangesW(dossier_surveille, avis, sizeof avis, TRUE,
                                   FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                       FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE, NULL, &demande, NULL)) {
            printf("Fichiers à la demande : dossier pas surveillé, modifications pas renvoyées (erreur %lu)\n",
                   GetLastError());
            SetEvent(surveillance_prete);
            break;
        }
        SetEvent(surveillance_prete);
        DWORD attente;
        do {
            // Le blocage d'abord : un renvoi peut durer
            DWORD essai = appliquer_blocage(), renvoi = renvoyer_modifies(0), date = dater_fichiers();
            DWORD tenue = suivre_tenues();
            attente = WaitForMultipleObjects(3, evenements, FALSE, min(min(essai, renvoi), min(date, tenue)));
        } while (attente == WAIT_TIMEOUT || attente == WAIT_OBJECT_0 + 2);
        fini = attente != WAIT_OBJECT_0 + 1;
        if (fini)
            CancelIoEx(dossier_surveille, &demande);
        DWORD recus = 0;
        if (GetOverlappedResult(dossier_surveille, &demande, &recus, TRUE))
            noter_avis((const BYTE *)avis, recus);
        if (fini)
            renvoyer_modifies(1);
    }
    InterlockedExchange(&blocage_voulu, 0);
    appliquer_blocage();
    CloseHandle(demande.hEvent);
    return 0;
}

static void commencer_surveillance(void)
{
    dossier_surveille = CreateFileW(racine, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    surveillance_prete = CreateEventW(NULL, TRUE, FALSE, NULL);
    arret_surveillance = CreateEventW(NULL, TRUE, FALSE, NULL);
    surveillance = CreateThread(NULL, 0, surveiller_dossier, NULL, 0, NULL);
    if (surveillance)
        WaitForSingleObject(surveillance_prete, INFINITE);
}

void suivre_version_originale(const VersionOriginal *version)
{
    int trouve = 0;
    AcquireSRWLockExclusive(&verrou_poses);
    for (int i = 0; i < NB_CASES_POSES; i++)
        for (FichierPose *f = poses[i]; f; f = f->suivant)
            if (f->etiquette.numero_annonce == version->numero_annonce && f->etiquette.rang == version->rang) {
                f->taille_annoncee = version->taille;
                f->date_annoncee = version->date_ecriture;
                f->a_dater = trouve = 1;
            }
    ReleaseSRWLockExclusive(&verrou_poses);
    if (trouve)
        SetEvent(reveil);
}

void annoncer_non_renvoyes(AvisNonRenvoye avertir)
{
    avertir_non_renvoye = avertir;
}

void annoncer_changements(const ChangementsLaBas *changements)
{
    la_bas = *changements;
}

void annoncer_tenues(AnnonceTenue annoncer)
{
    annoncer_tenue = annoncer;
}

void bloquer_fichiers_demande(int bloquer)
{
    InterlockedExchange(&blocage_voulu, bloquer != 0);
    InterlockedExchange(&tenues_a_redire, 1);
    if (reveil)
        SetEvent(reveil);
}

// Renvoie d'abord ce qui vient d'être modifié
static void finir_surveillance(void)
{
    if (surveillance) {
        SetEvent(arret_surveillance);
        WaitForSingleObject(surveillance, INFINITE);
        CloseHandle(surveillance);
    }
    if (arret_surveillance) {
        CloseHandle(dossier_surveille);
        CloseHandle(surveillance_prete);
        CloseHandle(arret_surveillance);
    }
    surveillance = surveillance_prete = arret_surveillance = dossier_surveille = NULL;
}

// Sous verrou. Crée et déclare le dossier au premier besoin ; renvoie 0 si Windows le refuse
static int ouvrir_dossier(void)
{
    if (racine[0])
        return 1;
    WCHAR dossier[MAX_PATH];
    if (!exclusivite || !choisir_dossier(dossier))
        return 0;
    if (changer_dossier_commun(dossier, 1))
        commun_cree = 1;
    int cree = CreateDirectoryW(dossier, NULL);
    CF_SYNC_REGISTRATION inscription = { .StructSize = sizeof inscription, .ProviderName = FOURNISSEUR_DEMANDE,
                                         .ProviderVersion = L"1", .SyncRootIdentity = nom_dossier,
                                         .SyncRootIdentityLength = (DWORD)(wcslen(nom_dossier) * sizeof(WCHAR)) };
    CF_SYNC_POLICIES regles = { .StructSize = sizeof regles };
    regles.Hydration.Primary = CF_HYDRATION_POLICY_PROGRESSIVE;
    regles.Population.Primary = CF_POPULATION_POLICY_ALWAYS_FULL;
    regles.InSync = CF_INSYNC_POLICY_TRACK_FILE_LAST_WRITE_TIME;
    static const CF_CALLBACK_REGISTRATION RAPPELS[] = { { CF_CALLBACK_TYPE_FETCH_DATA, remplir },
                                                        { CF_CALLBACK_TYPE_NOTIFY_FILE_OPEN_COMPLETION, programme_ouvre },
                                                        { CF_CALLBACK_TYPE_NOTIFY_FILE_CLOSE_COMPLETION, programme_referme },
                                                        CF_CALLBACK_REGISTRATION_END };
    HRESULT r = CfRegisterSyncRoot(dossier, &inscription, &regles,
                                   cree ? CF_REGISTER_FLAG_NONE : CF_REGISTER_FLAG_UPDATE);
    int declare = SUCCEEDED(r);
    if (declare)
        r = CfConnectSyncRoot(dossier, RAPPELS, NULL,
                              CF_CONNECT_FLAG_REQUIRE_PROCESS_INFO | CF_CONNECT_FLAG_REQUIRE_FULL_FILE_PATH, &connexion);
    printf("Fichiers à la demande : dossier %ls %s (0x%08lx)\n", dossier, SUCCEEDED(r) ? "en service" : "refusé",
           (unsigned long)r);
    if (FAILED(r)) {
        if (cree) {
            if (declare)
                CfUnregisterSyncRoot(dossier);
            RemoveDirectoryW(dossier);
        }
        if (commun_cree && changer_dossier_commun(dossier, 0))
            commun_cree = 0;
        return 0;
    }
    wcscpy_s(racine, MAX_PATH, dossier);
    commencer_surveillance();
    return 1;
}

// --- Fichiers posés

// Crée les dossiers qui mènent à chemin, sans son dernier élément
static void creer_dossiers(WCHAR *chemin)
{
    for (WCHAR *p = chemin + wcslen(racine) + 1; *p; p++)
        if (*p == L'\\') {
            *p = 0;
            CreateDirectoryW(chemin, NULL);
            *p = L'\\';
        }
}

// Chemin complet ici de l'élément source (« C/rep/x.txt »). Renvoie 0 si Windows l'entendrait autrement : trop long,
// nom de périphérique, point ou espace final.
static int chemin_ici(const char *source, WCHAR chemin[MAX_PATH])
{
    WCHAR relatif[MAX_PATH], entendu[MAX_PATH];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, source, -1, relatif, MAX_PATH) <= 0)
        return 0;
    for (WCHAR *p = relatif; *p; p++)
        if (*p == L'/')
            *p = L'\\';
    if (swprintf(chemin, MAX_PATH, L"%ls\\%ls", racine, relatif) < 0)
        return 0;
    DWORD n = GetFullPathNameW(chemin, MAX_PATH, entendu, NULL);
    return n > 0 && n < MAX_PATH && !wcscmp(chemin, entendu);
}

static int poser_fichier(uint32_t numero, uint32_t rang, const FichierCopie *f, WCHAR *chemin)
{
    WIN32_FIND_DATAW d;
    HANDLE recherche = FindFirstFileW(chemin, &d);
    if (recherche != INVALID_HANDLE_VALUE) {
        FindClose(recherche);
        // Déjà posé par un glisser précédent : remplacé, pour porter le numéro et la date de celui-ci. Modifié, ou tenu
        // par un programme : il n'est pas touché. L'effacer ici n'est pas l'effacer là-bas.
        noter_identite(chemin, 0);
        if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !est_fichier_intact(&d) || !effacer_fichier(chemin)) {
            printf("Fichiers à la demande : « %ls » déjà là, modifié ou ouvert\n", chemin);
            return 0;
        }
    }
    WCHAR *nom = wcsrchr(chemin, L'\\');
    EtiquetteFichier etiquette = { numero, rang };
    CF_PLACEHOLDER_CREATE_INFO fichier = { .RelativeFileName = nom + 1, .FileIdentity = &etiquette,
                                           .FileIdentityLength = sizeof etiquette,
                                           .Flags = CF_PLACEHOLDER_CREATE_FLAG_MARK_IN_SYNC };
    FILE_BASIC_INFO *b = &fichier.FsMetadata.BasicInfo;
    b->FileAttributes = FILE_ATTRIBUTE_NORMAL;
    b->LastWriteTime.QuadPart = f->date_ecriture * 10 + ECART_1601_1970;
    b->CreationTime = b->LastAccessTime = b->ChangeTime = b->LastWriteTime;
    fichier.FsMetadata.FileSize.QuadPart = (LONGLONG)f->taille;
    DWORD faits = 0;
    *nom = 0;
    HRESULT r = CfCreatePlaceholders(chemin, &fichier, 1, CF_CREATE_FLAG_NONE, &faits);
    *nom = L'\\';
    if (SUCCEEDED(r))
        r = fichier.Result;
    if (FAILED(r))
        printf("Fichiers à la demande : « %ls » refusé par Windows (0x%08lx)\n", chemin, (unsigned long)r);
    return SUCCEEDED(r) && noter_pose(chemin, etiquette, f, lire_identite(chemin));
}

WCHAR *poser_fichiers_demande(uint32_t numero_annonce, const FichierCopie *fichiers, const uint32_t *rangs,
                              uint32_t nombre, size_t *occupe)
{
    AcquireSRWLockExclusive(&verrou);
    int reussi = lire_tranche && nombre && !InterlockedCompareExchange(&en_arret, 0, 0) && ouvrir_dossier();
    WCHAR *premiers = NULL;
    const char *source = NULL;  // chemin d'origine de l'élément du premier niveau en cours
    *occupe = 0;
    for (uint32_t i = 0; i < nombre && reussi; i++) {
        const FichierCopie *f = &fichiers[rangs[i]];
        const char *suite = strchr(f->chemin, '/');
        char origine[TAILLE_MAX_CHEMIN_FICHIER * 2];
        WCHAR chemin[MAX_PATH];
        if (!suite)
            source = f->chemin_source;
        // Un dossier précède ce qu'il contient : son chemin d'origine est celui du début
        reussi = source && snprintf(origine, sizeof origine, "%s%s", source, suite ? suite : "") > 0 &&
                 chemin_ici(origine, chemin);
        if (!reussi)
            break;
        creer_dossiers(chemin);
        // Noté avant d'être créé : la surveillance ne le prendra pas pour un nouveau
        if (f->dossier) {
            reussi = noter_pose(chemin, (EtiquetteFichier){ numero_annonce, rangs[i] }, f, 0) &&
                     (CreateDirectoryW(chemin, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
            noter_identite(chemin, lire_identite(chemin));
        } else {
            reussi = poser_fichier(numero_annonce, rangs[i], f, chemin);
        }
        if (reussi && !suite) {
            size_t n = wcslen(chemin) + 1;
            WCHAR *agrandi = realloc(premiers, (*occupe + n + 1) * sizeof *premiers);
            reussi = agrandi != NULL;
            if (reussi) {
                premiers = agrandi;
                wmemcpy(premiers + *occupe, chemin, n);
                *occupe += n;
            }
        }
    }
    ReleaseSRWLockExclusive(&verrou);
    if (!reussi || !premiers) {
        free(premiers);
        return NULL;
    }
    premiers[(*occupe)++] = 0;
    return premiers;
}

// --- Session

void preparer_fichiers_demande(const char *nom_autre_poste, LectureTranche lecture, RenvoiTranche renvoi)
{
    AcquireSRWLockExclusive(&verrou);
    InterlockedExchange(&en_arret, 0);
    InterlockedExchange(&blocage_voulu, 0);
    if (!reveil)
        reveil = CreateEventW(NULL, FALSE, FALSE, NULL);
    lire_tranche = lecture;
    renvoyer_tranche = renvoi;
    nom_dossier[0] = 0;
    // Le nom vient de l'autre poste : un seul élément de chemin, rien qui remonte
    if (!strchr(nom_autre_poste, '/') && chemin_relatif_valide(nom_autre_poste, strlen(nom_autre_poste)) &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, nom_autre_poste, -1, nom_dossier, MAX_PATH) <= 0)
        nom_dossier[0] = 0;
    WCHAR nom[MAX_PATH + 40], dossier[MAX_PATH];
    if (nom_dossier[0] && !exclusivite &&
        swprintf(nom, MAX_PATH + 40, L"Local\\PartageFenetresFichiers_%ls", nom_dossier) > 0) {
        exclusivite = CreateMutexW(NULL, FALSE, nom);
        if (exclusivite && GetLastError() == ERROR_ALREADY_EXISTS) {
            printf("Fichiers à la demande : dossier de %ls tenu par un autre programme du partage\n", nom_dossier);
            CloseHandle(exclusivite);
            exclusivite = NULL;
        }
    }
    if (exclusivite && choisir_dossier(dossier) && GetFileAttributesW(dossier) != INVALID_FILE_ATTRIBUTES)
        retirer_dossier(dossier);
    ReleaseSRWLockExclusive(&verrou);
}

void arreter_fichiers_demande(void)
{
    // Un remplissage en cours s'arrête à la tranche suivante
    InterlockedExchange(&en_arret, 1);
    AcquireSRWLockExclusive(&verrou);
    finir_surveillance();
    if (racine[0]) {
        CfDisconnectSyncRoot(connexion);
        // Pas avant : une lecture en cours s'en sert
        oublier_poses();
        retirer_dossier(racine);
        if (commun_cree && changer_dossier_commun(racine, 0))
            commun_cree = 0;
        racine[0] = 0;
    }
    if (exclusivite)
        CloseHandle(exclusivite);
    exclusivite = NULL;
    lire_tranche = NULL;
    ReleaseSRWLockExclusive(&verrou);
}
