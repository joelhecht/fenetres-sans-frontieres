#include "cles_windows.h"

#include "nom_produit.h"

#include <aclapi.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <wincrypt.h>

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOM_IDENTITE L"identite.cle"
#define NOM_POSTES L"postes_appaires.txt"
#define NOM_REFUSES L"postes_refuses.txt"
#define NOM_REGLAGES L"reglages.txt"
const WCHAR *const FICHIERS_DU_RANGEMENT[NB_FICHIERS_DU_RANGEMENT] = { NOM_IDENTITE, NOM_POSTES, NOM_REFUSES,
                                                                       NOM_REGLAGES };
#define TAILLE_MAX_FICHIER (64 * 1024)

// Droits du dossier de la machine : contrôle total pour SYSTEM et les administrateurs, transmis aux fichiers et
// sous-dossiers, rien d'hérité du dossier parent. Propriétaire : les administrateurs, que Windows ne donne pas
// d'office à un processus élevé d'une session (il en fait l'utilisateur, réglage par défaut)
#define DROITS_MACHINE L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)"
// Copies : lecture en plus pour les sessions ouvertes sur le poste. Windows laisse ouvrir un fichier par son chemin complet
// sans droits sur le dossier parent.
#define DOSSIER_COPIES L"visible"
#define DROITS_COPIES DROITS_MACHINE L"(A;OICI;FR;;;IU)"

// Sépare cette donnée protégée de celles des autres programmes du même compte
static const char ENTROPIE_IDENTITE[] = "PartageFenetres identite 1";

int tirer_hasard(uint8_t *sortie, size_t taille)
{
    return taille <= ULONG_MAX &&
           BCRYPT_SUCCESS(BCryptGenRandom(NULL, sortie, (ULONG)taille, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

static int rangement_dans(const KNOWNFOLDERID *connu, int machine, Rangement *rangement)
{
    PWSTR parent = NULL;
    if (FAILED(SHGetKnownFolderPath(connu, 0, NULL, &parent)))
        return 0;
    int ecrits = swprintf(rangement->dossier, MAX_PATH, L"%ls\\" NOM_PRODUIT, parent);
    CoTaskMemFree(parent);
    rangement->machine = machine;
    return ecrits > 0;
}

int rangement_utilisateur(Rangement *rangement)
{
    return rangement_dans(&FOLDERID_LocalAppData, 0, rangement);
}

int rangement_machine(Rangement *rangement)
{
    return rangement_dans(&FOLDERID_ProgramData, 1, rangement);
}

static int chemin_dans(const Rangement *rangement, const WCHAR *nom, WCHAR *chemin, size_t taille)
{
    return swprintf(chemin, taille, L"%ls\\%ls", rangement->dossier, nom) > 0;
}

// Renvoie 1 et *taille_lue si le fichier existe et tient dans le tampon, 0 sinon ; *absent indique qu'il n'existe pas
static int lire_fichier(const WCHAR *chemin, uint8_t *tampon, size_t taille, size_t *taille_lue, int *absent)
{
    *absent = 0;
    // Partagé en suppression : une lecture n'empêche pas le remplacement du fichier
    HANDLE fichier = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, NULL);
    if (fichier == INVALID_HANDLE_VALUE) {
        DWORD erreur = GetLastError();
        *absent = erreur == ERROR_FILE_NOT_FOUND || erreur == ERROR_PATH_NOT_FOUND;
        return 0;
    }
    LARGE_INTEGER longueur;
    DWORD lus = 0;
    int lu = GetFileSizeEx(fichier, &longueur) && (uint64_t)longueur.QuadPart <= taille &&
             ReadFile(fichier, tampon, (DWORD)longueur.QuadPart, &lus, NULL) && lus == (DWORD)longueur.QuadPart;
    CloseHandle(fichier);
    *taille_lue = lus;
    return lu;
}

// Écrit d'abord un fichier voisin, puis le met à la place de l'ancien : une coupure en cours d'écriture laisse
// l'ancien fichier intact
static int ecrire_fichier(const WCHAR *chemin, const void *contenu, size_t taille)
{
    WCHAR provisoire[MAX_PATH];
    if (swprintf(provisoire, MAX_PATH, L"%ls.tmp", chemin) <= 0 || taille > MAXDWORD)
        return 0;
    HANDLE fichier = CreateFileW(provisoire, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (fichier == INVALID_HANDLE_VALUE)
        return 0;
    DWORD ecrits = 0;
    int ecrit = WriteFile(fichier, contenu, (DWORD)taille, &ecrits, NULL) && ecrits == taille &&
                FlushFileBuffers(fichier);
    CloseHandle(fichier);
    if (!ecrit || !MoveFileExW(provisoire, chemin, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(provisoire);
        return 0;
    }
    return 1;
}

static int creer_avec_droits(const WCHAR *dossier, const WCHAR *droits)
{
    SECURITY_ATTRIBUTES attributs = {sizeof attributs, NULL, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(droits, SDDL_REVISION_1, &attributs.lpSecurityDescriptor,
                                                              NULL))
        return 0;
    int cree = CreateDirectoryW(dossier, &attributs) || GetLastError() == ERROR_ALREADY_EXISTS;
    LocalFree(attributs.lpSecurityDescriptor);
    return cree;
}

static int creer_dossier(const Rangement *rangement)
{
    if (!rangement->machine)
        return CreateDirectoryW(rangement->dossier, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
    return creer_avec_droits(rangement->dossier, DROITS_MACHINE);
}

void dossier_des_copies(const Rangement *rangement, Rangement *copies)
{
    copies->machine = 0;
    if (!chemin_dans(rangement, DOSSIER_COPIES, copies->dossier, MAX_PATH))
        copies->dossier[0] = 0;
}

// Une copie qui échoue n'empêche rien : le panneau montre l'ancienne
static void publier(const Rangement *rangement, const WCHAR *nom, const void *contenu, size_t taille)
{
    Rangement copies;
    WCHAR chemin[MAX_PATH];
    if (!rangement->machine)
        return;
    dossier_des_copies(rangement, &copies);
    if (copies.dossier[0] && creer_avec_droits(copies.dossier, DROITS_COPIES) &&
        chemin_dans(&copies, nom, chemin, MAX_PATH))
        ecrire_fichier(chemin, contenu, taille);
}

int rangement_des_copies(Rangement *copies)
{
    Rangement machine;
    WCHAR reglages[MAX_PATH];
    if (!rangement_machine(&machine))
        return 0;
    dossier_des_copies(&machine, copies);
    // Le partage a toujours des réglages : leur copie dit si les copies existent
    if (chemin_dans(copies, NOM_REGLAGES, reglages, MAX_PATH) && GetFileAttributesW(reglages) != INVALID_FILE_ATTRIBUTES)
        return 1;
    *copies = machine;
    return chemin_dans(copies, NOM_REGLAGES, reglages, MAX_PATH) &&
           GetFileAttributesW(reglages) != INVALID_FILE_ATTRIBUTES;
}

static int compte_de_confiance(PSID sid)
{
    return IsWellKnownSid(sid, WinLocalSystemSid) || IsWellKnownSid(sid, WinBuiltinAdministratorsSid);
}

// Ouvert par l'Explorateur, le dossier reçoit un droit de lecture pour le compte de l'utilisateur
#define DROITS_DE_LECTURE (FILE_GENERIC_READ | FILE_GENERIC_EXECUTE | GENERIC_READ | GENERIC_EXECUTE)

// Propriétaire SYSTEM ou administrateurs, droits non hérités, et seuls ces deux-là autorisés : personne d'autre ne
// peut y écrire ni changer ses droits.
// lecture_en_trop : vrai si les autres comptes ne peuvent que lire
static EtatRangement examiner_dossier_machine(const WCHAR *dossier, int *lecture_en_trop)
{
    PSID proprietaire = NULL;
    PACL droits = NULL;
    PSECURITY_DESCRIPTOR descripteur = NULL;
    *lecture_en_trop = 0;
    if (GetNamedSecurityInfoW(dossier, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                              &proprietaire, NULL, &droits, NULL, &descripteur) != ERROR_SUCCESS)
        return RANGEMENT_ECHEC;
    SECURITY_DESCRIPTOR_CONTROL controle = 0;
    DWORD revision;
    int lecture = 0;
    int reserve = proprietaire && compte_de_confiance(proprietaire) && droits &&
                  GetSecurityDescriptorControl(descripteur, &controle, &revision) && (controle & SE_DACL_PROTECTED);
    for (DWORD k = 0; reserve && k < droits->AceCount; k++) {
        ACE_HEADER *entree;
        if (!GetAce(droits, k, (void **)&entree)) {
            reserve = 0;
        } else if (entree->AceType != ACCESS_DENIED_ACE_TYPE) {
            const ACCESS_ALLOWED_ACE *accord = (const ACCESS_ALLOWED_ACE *)entree;
            reserve = entree->AceType == ACCESS_ALLOWED_ACE_TYPE;
            if (reserve && !compte_de_confiance((PSID)&accord->SidStart)) {
                reserve = !(accord->Mask & ~(DWORD)DROITS_DE_LECTURE);
                lecture |= reserve;
            }
        }
    }
    LocalFree(descripteur);
    *lecture_en_trop = reserve && lecture;
    return reserve && !lecture ? RANGEMENT_PRET : RANGEMENT_DOUTEUX;
}

static int remettre_les_droits(const WCHAR *dossier)
{
    PSECURITY_DESCRIPTOR descripteur = NULL;
    PACL droits = NULL;
    BOOL presents = FALSE, par_defaut;
    int remis = ConvertStringSecurityDescriptorToSecurityDescriptorW(DROITS_MACHINE, SDDL_REVISION_1, &descripteur, NULL) &&
                GetSecurityDescriptorDacl(descripteur, &presents, &droits, &par_defaut) && presents &&
                SetNamedSecurityInfoW((WCHAR *)dossier, SE_FILE_OBJECT,
                                      DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, NULL, NULL, droits,
                                      NULL) == ERROR_SUCCESS;
    LocalFree(descripteur);
    return remis;
}

static int lecture_retiree;

int droit_de_lecture_retire(void)
{
    return lecture_retiree;
}

EtatRangement preparer_rangement(const Rangement *rangement)
{
    if (!creer_dossier(rangement))
        return RANGEMENT_ECHEC;
    if (!rangement->machine)
        return RANGEMENT_PRET;
    int lecture_en_trop;
    EtatRangement etat = examiner_dossier_machine(rangement->dossier, &lecture_en_trop);
    if (lecture_en_trop && remettre_les_droits(rangement->dossier)) {
        etat = examiner_dossier_machine(rangement->dossier, &lecture_en_trop);
        lecture_retiree = etat == RANGEMENT_PRET;
    }
    return etat;
}

static EtatIdentite creer_et_garder(const Rangement *rangement, const WCHAR *chemin, IdentitePoste *identite)
{
    uint8_t alea[TAILLE_ALEA];
    if (!tirer_hasard(alea, sizeof alea))
        return IDENTITE_ECHEC;
    creer_identite(identite, alea);
    SecureZeroMemory(alea, sizeof alea);

    DATA_BLOB clair = {TAILLE_CLE, identite->privee};
    DATA_BLOB entropie = {sizeof ENTROPIE_IDENTITE - 1, (BYTE *)ENTROPIE_IDENTITE};
    DATA_BLOB protege = {0, NULL};
    DWORD options = CRYPTPROTECT_UI_FORBIDDEN | (rangement->machine ? CRYPTPROTECT_LOCAL_MACHINE : 0);
    if (!CryptProtectData(&clair, L"PartageFenetres", &entropie, NULL, NULL, options, &protege))
        return IDENTITE_ECHEC;
    int ecrit = ecrire_fichier(chemin, protege.pbData, protege.cbData);
    LocalFree(protege.pbData);
    if (!ecrit) {
        SecureZeroMemory(identite, sizeof *identite);
        return IDENTITE_ECHEC;
    }
    return IDENTITE_CREEE;
}

EtatIdentite charger_ou_creer_identite(const Rangement *rangement, IdentitePoste *identite)
{
    WCHAR chemin[MAX_PATH];
    if (!chemin_dans(rangement, NOM_IDENTITE, chemin, MAX_PATH) || !creer_dossier(rangement))
        return IDENTITE_ECHEC;
    static uint8_t protege[TAILLE_MAX_FICHIER];
    size_t taille = 0;
    int absent;
    if (!lire_fichier(chemin, protege, sizeof protege, &taille, &absent))
        return absent ? creer_et_garder(rangement, chemin, identite) : IDENTITE_ILLISIBLE;

    DATA_BLOB entree = {(DWORD)taille, protege};
    DATA_BLOB entropie = {sizeof ENTROPIE_IDENTITE - 1, (BYTE *)ENTROPIE_IDENTITE};
    DATA_BLOB clair = {0, NULL};
    if (taille == 0 || !CryptUnprotectData(&entree, NULL, &entropie, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &clair))
        return IDENTITE_ILLISIBLE;
    EtatIdentite etat = IDENTITE_ILLISIBLE;
    if (clair.cbData == TAILLE_CLE) {
        creer_identite(identite, clair.pbData);
        etat = IDENTITE_CHARGEE;
    }
    SecureZeroMemory(clair.pbData, clair.cbData);
    LocalFree(clair.pbData);
    return etat;
}

EtatIdentite recreer_identite(const Rangement *rangement, IdentitePoste *identite)
{
    WCHAR chemin[MAX_PATH];
    if (!chemin_dans(rangement, NOM_IDENTITE, chemin, MAX_PATH) || !creer_dossier(rangement))
        return IDENTITE_ECHEC;
    return creer_et_garder(rangement, chemin, identite);
}

// Lit un fichier texte du dossier. Renvoie 1 et *taille, 1 et une taille nulle s'il est absent, 0 s'il est illisible.
static int lire_texte(const Rangement *rangement, const WCHAR *nom, uint8_t *texte, size_t taille_max, size_t *taille)
{
    *taille = 0;
    WCHAR chemin[MAX_PATH];
    int absent;
    if (!chemin_dans(rangement, nom, chemin, MAX_PATH))
        return 0;
    return lire_fichier(chemin, texte, taille_max, taille, &absent) || absent;
}

static int charger_liste(const Rangement *rangement, const WCHAR *nom, PostesAppaires *liste, int *ligne_fautive)
{
    *ligne_fautive = 0;
    memset(liste, 0, sizeof *liste);
    static uint8_t texte[TAILLE_MAX_FICHIER];
    size_t taille;
    return lire_texte(rangement, nom, texte, sizeof texte, &taille) &&
           lire_postes_appaires((const char *)texte, taille, liste, ligne_fautive);
}

void publier_copies(const Rangement *rangement)
{
    static const WCHAR *const NOMS[] = { NOM_POSTES, NOM_REFUSES, NOM_REGLAGES };
    uint8_t *texte = rangement->machine ? malloc(TAILLE_MAX_FICHIER) : NULL;
    for (int i = 0; texte && i < (int)_countof(NOMS); i++) {
        size_t taille;
        // Un fichier absent donne une copie vide, qui vaut une liste vide
        if (lire_texte(rangement, NOMS[i], texte, TAILLE_MAX_FICHIER, &taille))
            publier(rangement, NOMS[i], texte, taille);
    }
    free(texte);
}

static int enregistrer_liste(const Rangement *rangement, const WCHAR *nom, const PostesAppaires *liste)
{
    WCHAR chemin[MAX_PATH];
    if (!chemin_dans(rangement, nom, chemin, MAX_PATH) || !creer_dossier(rangement))
        return 0;
    size_t taille_max = taille_max_postes_appaires();
    char *texte = malloc(taille_max);
    if (!texte)
        return 0;
    size_t taille = ecrire_postes_appaires(liste, texte, taille_max);
    int ecrit = taille > 0 && ecrire_fichier(chemin, texte, taille);
    if (ecrit)
        publier_copies(rangement);
    free(texte);
    return ecrit;
}

int charger_postes_appaires(const Rangement *rangement, PostesAppaires *liste, int *ligne_fautive)
{
    return charger_liste(rangement, NOM_POSTES, liste, ligne_fautive);
}

int enregistrer_postes_appaires(const Rangement *rangement, const PostesAppaires *liste)
{
    return enregistrer_liste(rangement, NOM_POSTES, liste);
}

int charger_postes_refuses(const Rangement *rangement, PostesAppaires *liste, int *ligne_fautive)
{
    return charger_liste(rangement, NOM_REFUSES, liste, ligne_fautive);
}

int enregistrer_postes_refuses(const Rangement *rangement, const PostesAppaires *liste)
{
    return enregistrer_liste(rangement, NOM_REFUSES, liste);
}

int charger_reglages(const Rangement *rangement, Reglages *reglages, int *ligne_fautive)
{
    *ligne_fautive = 0;
    memset(reglages, 0, sizeof *reglages);
    static uint8_t texte[TAILLE_MAX_FICHIER];
    size_t taille;
    return lire_texte(rangement, NOM_REGLAGES, texte, sizeof texte, &taille) &&
           lire_reglages((const char *)texte, taille, reglages, ligne_fautive);
}

int enregistrer_reglages(const Rangement *rangement, const Reglages *reglages)
{
    WCHAR chemin[MAX_PATH];
    char texte[TAILLE_MAX_REGLAGES];
    size_t taille = ecrire_reglages(reglages, texte, sizeof texte);
    if (!taille || !chemin_dans(rangement, NOM_REGLAGES, chemin, MAX_PATH) || !creer_dossier(rangement) ||
        !ecrire_fichier(chemin, texte, taille))
        return 0;
    publier_copies(rangement);
    return 1;
}

int lire_donnee(const Rangement *rangement, const WCHAR *nom, void *donnee, size_t taille)
{
    WCHAR chemin[MAX_PATH];
    size_t lue = 0;
    int absent;
    return chemin_dans(rangement, nom, chemin, MAX_PATH) && lire_fichier(chemin, donnee, taille, &lue, &absent) &&
           lue == taille;
}

int enregistrer_donnee(const Rangement *rangement, const WCHAR *nom, const void *donnee, size_t taille)
{
    WCHAR chemin[MAX_PATH];
    return chemin_dans(rangement, nom, chemin, MAX_PATH) && creer_dossier(rangement) &&
           ecrire_fichier(chemin, donnee, taille);
}

void date_du_jour(char date[TAILLE_DATE])
{
    SYSTEMTIME maintenant;
    GetLocalTime(&maintenant);
    snprintf(date, TAILLE_DATE, "%04u-%02u-%02u", maintenant.wYear, maintenant.wMonth, maintenant.wDay);
}
