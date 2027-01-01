#include "mise_a_jour.h"

#include <stdio.h>
#include <string.h>

// Au-delà, l'échange est abandonné : un poste qui demanderait ou enverrait trop lentement empêcherait tout partage
#define DUREE_MAX_ECHANGE_MS (10 * 60 * 1000)

VersionSysteme systeme_de_ce_poste(void)
{
    typedef LONG(WINAPI * LireVersion)(OSVERSIONINFOW *);
    OSVERSIONINFOW info = { sizeof info };
    LireVersion lire = (LireVersion)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (!lire || lire(&info) != 0)
        return (VersionSysteme){ 0 };
    return (VersionSysteme){ (uint16_t)info.dwMajorVersion, (uint16_t)info.dwMinorVersion,
                             (uint16_t)info.dwBuildNumber };
}

int lire_paquet_ouvert(void *contexte, uint8_t *tampon, int taille)
{
    DWORD lus = 0;
    return ReadFile((HANDLE)contexte, tampon, (DWORD)taille, &lus, NULL) ? (int)lus : -1;
}

static int ecrire_tout(HANDLE fichier, const uint8_t *octets, DWORD taille)
{
    DWORD ecrits = 0;
    return WriteFile(fichier, octets, taille, &ecrits, NULL) && ecrits == taille;
}

static int aller_a(HANDLE fichier, LONGLONG position)
{
    LARGE_INTEGER place = { .QuadPart = position };
    return SetFilePointerEx(fichier, place, NULL, FILE_BEGIN);
}

// Renvoie 0 pour un fichier absent, vide ou trop grand pour être un descriptif
static DWORD lire_descriptif(const WCHAR *chemin, uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE])
{
    HANDLE fichier = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (fichier == INVALID_HANDLE_VALUE)
        return 0;
    LARGE_INTEGER taille = { 0 };
    DWORD lus = 0;
    if (!GetFileSizeEx(fichier, &taille) || taille.QuadPart > TAILLE_MAX_DESCRIPTIF_SIGNE ||
        !ReadFile(fichier, signe, (DWORD)taille.QuadPart, &lus, NULL))
        lus = 0;
    CloseHandle(fichier);
    return lus;
}

// Message suivant de l'échange. Renvoie 0 quand il prend fin : coupure, silence, arrêt ou durée dépassée.
static int attendre_message(Liaison *liaison, const EchangeLocal *local, ULONGLONG debut, uint16_t *type,
                            const uint8_t **contenu, uint32_t *longueur)
{
    if ((local->arret && *local->arret) || GetTickCount64() - debut >= DUREE_MAX_ECHANGE_MS)
        return 0;
    return local->attendre_message ? local->attendre_message(liaison, type, contenu, longueur)
                                   : recevoir_message(liaison, type, contenu, longueur);
}

RoleMiseAJour role_de_ce_poste(const EchangeLocal *local, const FichePoste *autre)
{
    const FichePoste ici = fiche_de_ce_programme();
    int ordre = comparer_versions(&ici, autre);
    if (!local->dossier || !fiche_connue(autre) || !autre->echange_mise_a_jour || ordre == 0)
        return ROLE_MISE_A_JOUR_AUCUN;
    if (ordre > 0)
        return ROLE_MISE_A_JOUR_FOURNIR;
    return cles_inscrites(local->cles, local->nb_cles) ? ROLE_MISE_A_JOUR_RECEVOIR : ROLE_MISE_A_JOUR_AUCUN;
}

// --- Réception

typedef struct {
    WCHAR paquet[MAX_PATH], partiel[MAX_PATH], descriptif[MAX_PATH];
} CheminsRecus;

// L'autre poste et le site officiel écrivent les mêmes fichiers : une réception à la fois
static SRWLOCK reception_en_cours = SRWLOCK_INIT;

static int preparer_chemins(const WCHAR *dossier, CheminsRecus *c)
{
    WCHAR recu[MAX_PATH];
    return swprintf(recu, MAX_PATH, L"%ls\\recu", dossier) > 0 &&
           swprintf(c->paquet, MAX_PATH, L"%ls\\mise_a_jour.paquet", recu) > 0 &&
           swprintf(c->partiel, MAX_PATH, L"%ls.partiel", c->paquet) > 0 &&
           swprintf(c->descriptif, MAX_PATH, L"%ls.descriptif", c->paquet) > 0 &&
           (CreateDirectoryW(recu, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
}

static void effacer_recus(const CheminsRecus *c)
{
    // Le descriptif en dernier : sans lui, un reste de paquet ne serait plus reconnu
    DeleteFileW(c->partiel);
    DeleteFileW(c->paquet);
    DeleteFileW(c->descriptif);
}

// Ouvre le fichier de la réception, sa position après les octets déjà reçus, dont *deja reçoit le nombre. Ceux d'une
// réception précédente ne comptent que si le descriptif est le même, à l'octet près.
static HANDLE ouvrir_partiel(const CheminsRecus *c, const uint8_t *signe, DWORD taille_signe, uint32_t taille_paquet,
                             uint32_t *deja)
{
    uint8_t ancien[TAILLE_MAX_DESCRIPTIF_SIGNE];
    *deja = 0;
    int meme = lire_descriptif(c->descriptif, ancien) == taille_signe && memcmp(ancien, signe, taille_signe) == 0;
    if (meme) {
        // Un paquet déjà entier est seulement vérifié de nouveau
        MoveFileExW(c->paquet, c->partiel, MOVEFILE_REPLACE_EXISTING);
    } else {
        effacer_recus(c);
        HANDLE descriptif = CreateFileW(c->descriptif, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (descriptif == INVALID_HANDLE_VALUE)
            return INVALID_HANDLE_VALUE;
        int ecrit = ecrire_tout(descriptif, signe, taille_signe);
        CloseHandle(descriptif);
        if (!ecrit)
            return INVALID_HANDLE_VALUE;
    }
    HANDLE fichier = CreateFileW(c->partiel, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    if (fichier == INVALID_HANDLE_VALUE)
        return fichier;
    LARGE_INTEGER taille = { 0 };
    if (GetFileSizeEx(fichier, &taille) && taille.QuadPart <= (LONGLONG)taille_paquet)
        *deja = (uint32_t)taille.QuadPart;
    if (!aller_a(fichier, *deja) || !SetEndOfFile(fichier)) {
        CloseHandle(fichier);
        return INVALID_HANDLE_VALUE;
    }
    return fichier;
}

// Tous les octets sont là : relus sur le disque, puis mis à leur place définitive s'ils sont ceux qui ont été signés
static IssueMiseAJour conclure_reception(const CheminsRecus *c, HANDLE fichier, const DescriptifPaquet *descriptif,
                                         int reprise, const char **raison)
{
    VerdictPaquet verdict = PAQUET_ABIME;
    if (FlushFileBuffers(fichier) && aller_a(fichier, 0))
        verdict = verifier_contenu(descriptif, lire_paquet_ouvert, fichier);
    CloseHandle(fichier);
    if (verdict == PAQUET_ACCEPTE) {
        if (MoveFileExW(c->partiel, c->paquet, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return MISE_A_JOUR_RECUE;
        printf("Mise à jour : paquet reçu, mais impossible à ranger (erreur %lu)\n", GetLastError());
        return MISE_A_JOUR_SANS_PROGRES;
    }
    effacer_recus(c);
    *raison = texte_verdict(verdict);
    printf("Mise à jour : paquet refusé, %s\n", *raison);
    // Le début, resté sur le disque depuis une coupure, est peut-être seul en cause : tout est redemandé
    return reprise ? MISE_A_JOUR_SANS_PROGRES : MISE_A_JOUR_REFUSEE;
}

static int demander_la_suite(Liaison *liaison, const ReceptionPaquet *reception)
{
    uint8_t demande[TAILLE_DEMANDE_MORCEAU];
    ecrire_demande_morceau(reception->recus, morceau_suivant(reception), demande);
    return envoyer_message(liaison, MESSAGE_DEMANDE_MORCEAU, demande, sizeof demande);
}

static IssueMiseAJour recevoir_de_l_autre(Liaison *liaison, const EchangeLocal *local, const FichePoste *acceptee,
                                          WCHAR paquet[MAX_PATH], const char **raison)
{
    CheminsRecus chemins;
    if (!preparer_chemins(local->dossier, &chemins)) {
        printf("Mise à jour : dossier de réception impossible à créer dans %ls\n", local->dossier);
        return MISE_A_JOUR_SANS_PROGRES;
    }
    ReceptionPaquet reception = { .ici = fiche_de_ce_programme(), .systeme_ici = systeme_de_ce_poste(),
                                  .acceptee = *acceptee, .cles = local->cles, .nb_cles = local->nb_cles };
    uint8_t demande[TAILLE_DEMANDE_PAQUET];
    ecrire_demande_paquet(reception.ici.systeme, reception.ici.processeur, demande);
    if (!envoyer_message(liaison, MESSAGE_DEMANDE_PAQUET, demande, sizeof demande))
        return MISE_A_JOUR_SANS_PROGRES;

    HANDLE fichier = INVALID_HANDLE_VALUE;
    uint32_t au_depart = 0;
    const ULONGLONG debut = GetTickCount64();
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur;
    while (attendre_message(liaison, local, debut, &type, &contenu, &longueur)) {
        if (type == MESSAGE_REFUS_PAQUET && fichier == INVALID_HANDLE_VALUE) {
            *raison = texte_refus(longueur ? contenu[0] : 0);
            printf("Mise à jour : refusée par l'autre poste, %s\n", *raison);
            return MISE_A_JOUR_REFUSEE;
        }
        if (type == MESSAGE_DESCRIPTIF_PAQUET && fichier == INVALID_HANDLE_VALUE) {
            VerdictPaquet verdict = recevoir_descriptif(&reception, contenu, longueur);
            if (verdict != PAQUET_ACCEPTE) {
                *raison = texte_verdict(verdict);
                printf("Mise à jour : descriptif refusé, %s\n", *raison);
                return MISE_A_JOUR_REFUSEE;
            }
            fichier = ouvrir_partiel(&chemins, contenu, longueur, reception.descriptif.taille, &reception.recus);
            if (fichier == INVALID_HANDLE_VALUE) {
                printf("Mise à jour : écriture impossible dans %ls (erreur %lu)\n", chemins.partiel, GetLastError());
                return MISE_A_JOUR_SANS_PROGRES;
            }
            au_depart = reception.recus;
            printf("Mise à jour : réception de %u octets, à partir de l'octet %u\n", reception.descriptif.taille,
                   au_depart);
        } else if (type == MESSAGE_MORCEAU_PAQUET) {
            uint32_t taille;
            const uint8_t *octets = recevoir_morceau(&reception, contenu, longueur, &taille);
            if (!octets) {
                printf("Mise à jour : morceau inattendu, échange abandonné\n");
                break;
            }
            if (!ecrire_tout(fichier, octets, taille)) {
                printf("Mise à jour : écriture impossible dans %ls (erreur %lu)\n", chemins.partiel, GetLastError());
                CloseHandle(fichier);
                return MISE_A_JOUR_SANS_PROGRES;
            }
        } else {
            continue;
        }
        if (!morceau_suivant(&reception)) {
            IssueMiseAJour issue = conclure_reception(&chemins, fichier, &reception.descriptif, au_depart > 0,
                                                      raison);
            if (issue == MISE_A_JOUR_RECUE) {
                wcscpy_s(paquet, MAX_PATH, chemins.paquet);
                printf("Mise à jour : paquet reçu et vérifié en %llu ms\n", GetTickCount64() - debut);
            }
            return issue;
        }
        if (!demander_la_suite(liaison, &reception))
            break;
    }
    if (fichier == INVALID_HANDLE_VALUE) {
        printf("Mise à jour : pas de réponse de l'autre poste à la demande de paquet\n");
        return MISE_A_JOUR_SANS_PROGRES;
    }
    CloseHandle(fichier);
    printf("Mise à jour : interrompue à %u octets sur %u\n", reception.recus, reception.descriptif.taille);
    return reception.recus > au_depart ? MISE_A_JOUR_INTERROMPUE : MISE_A_JOUR_SANS_PROGRES;
}

IssueMiseAJour recevoir_mise_a_jour(Liaison *liaison, const EchangeLocal *local, const FichePoste *acceptee,
                                    WCHAR paquet[MAX_PATH], const char **raison)
{
    if (!TryAcquireSRWLockExclusive(&reception_en_cours)) {
        printf("Mise à jour : téléchargement en cours depuis le site officiel, réception remise\n");
        return MISE_A_JOUR_SANS_PROGRES;
    }
    IssueMiseAJour issue = recevoir_de_l_autre(liaison, local, acceptee, paquet, raison);
    ReleaseSRWLockExclusive(&reception_en_cours);
    return issue;
}

static IssueMiseAJour telecharger_et_verifier(const EchangeLocal *local, const uint8_t *signe, uint32_t taille_signe,
                                              const DescriptifPaquet *descriptif, TelechargerVers telecharger,
                                              void *contexte, WCHAR paquet[MAX_PATH])
{
    CheminsRecus chemins;
    uint32_t recus = 0;
    const char *raison = "";
    IssueMiseAJour issue = MISE_A_JOUR_SANS_PROGRES;
    // Un début resté d'une coupure est peut-être abîmé : le paquet est alors repris en entier, une fois
    for (int essai = 0; essai < 2 && issue == MISE_A_JOUR_SANS_PROGRES; essai++) {
        HANDLE fichier = preparer_chemins(local->dossier, &chemins)
                             ? ouvrir_partiel(&chemins, signe, taille_signe, descriptif->taille, &recus)
                             : INVALID_HANDLE_VALUE;
        if (fichier == INVALID_HANDLE_VALUE) {
            printf("Mise à jour : écriture impossible dans %ls (erreur %lu)\n", local->dossier, GetLastError());
            return MISE_A_JOUR_SANS_PROGRES;
        }
        const uint32_t au_depart = recus;
        printf("Mise à jour : téléchargement de %u octets, à partir de l'octet %u\n", descriptif->taille, au_depart);
        if (recus < descriptif->taille && !telecharger(contexte, fichier, &recus, descriptif->taille)) {
            CloseHandle(fichier);
            printf("Mise à jour : interrompue à %u octets sur %u\n", recus, descriptif->taille);
            return recus > au_depart ? MISE_A_JOUR_INTERROMPUE : MISE_A_JOUR_SANS_PROGRES;
        }
        issue = conclure_reception(&chemins, fichier, descriptif, au_depart > 0, &raison);
    }
    if (issue == MISE_A_JOUR_RECUE)
        wcscpy_s(paquet, MAX_PATH, chemins.paquet);
    return issue;
}

IssueMiseAJour recevoir_du_site(const EchangeLocal *local, const uint8_t *signe, uint32_t taille_signe,
                                const DescriptifPaquet *descriptif, TelechargerVers telecharger, void *contexte,
                                WCHAR paquet[MAX_PATH])
{
    if (!TryAcquireSRWLockExclusive(&reception_en_cours)) {
        printf("Mise à jour : réception en cours depuis l'autre poste, téléchargement remis\n");
        return MISE_A_JOUR_SANS_PROGRES;
    }
    IssueMiseAJour issue = telecharger_et_verifier(local, signe, taille_signe, descriptif, telecharger, contexte, paquet);
    ReleaseSRWLockExclusive(&reception_en_cours);
    return issue;
}

// --- Fourniture

typedef struct {
    HANDLE fichier;  // INVALID_HANDLE_VALUE : aucun paquet demandé
    uint32_t taille;
    FichePoste fiche;
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    DWORD taille_signe;
} PaquetFourni;

static void fermer_paquet(PaquetFourni *p)
{
    if (p->fichier != INVALID_HANDLE_VALUE)
        CloseHandle(p->fichier);
    p->fichier = INVALID_HANDLE_VALUE;
    p->taille = 0;
}

int nommer_paquet(uint8_t systeme, uint8_t processeur, WCHAR nom[TAILLE_NOM_PAQUET])
{
    const WCHAR *nom_systeme = systeme == SYSTEME_WINDOWS ? L"windows" : systeme == SYSTEME_LINUX ? L"linux" : NULL;
    const WCHAR *nom_processeur = processeur == PROCESSEUR_X64     ? L"x64"
                                  : processeur == PROCESSEUR_ARM64 ? L"arm64"
                                                                   : NULL;
    return nom_systeme && nom_processeur &&
           swprintf(nom, TAILLE_NOM_PAQUET, L"%ls-%ls.paquet", nom_systeme, nom_processeur) > 0;
}

// Où se trouve le paquet à fournir pour ce système et ce processeur. Renvoie 0 s'ils sont inconnus.
static int chemins_fournis(const WCHAR *dossier, uint8_t systeme, uint8_t processeur, WCHAR paquet[MAX_PATH],
                           WCHAR descriptif[MAX_PATH])
{
    WCHAR nom[TAILLE_NOM_PAQUET];
    return nommer_paquet(systeme, processeur, nom) &&
           swprintf(paquet, MAX_PATH, L"%ls\\paquets\\%ls", dossier, nom) > 0 &&
           swprintf(descriptif, MAX_PATH, L"%ls.descriptif", paquet) > 0;
}

// Renvoie 0, ou la raison du refus
static uint8_t ouvrir_paquet(const EchangeLocal *local, uint8_t systeme, uint8_t processeur, PaquetFourni *p)
{
    WCHAR chemin[MAX_PATH], chemin_descriptif[MAX_PATH];
    if (!chemins_fournis(local->dossier, systeme, processeur, chemin, chemin_descriptif))
        return REFUS_PAS_DE_PAQUET;
    // Personne ne peut y écrire pendant l'envoi
    p->fichier = CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (p->fichier == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ? REFUS_PAS_DE_PAQUET
                                                                                              : REFUS_PAQUET_ILLISIBLE;
    // Ce que l'autre poste refuserait à coup sûr n'est pas proposé. Il vérifiera lui-même le contenu.
    DescriptifPaquet descriptif;
    LARGE_INTEGER taille = { 0 };
    p->taille_signe = lire_descriptif(chemin_descriptif, p->signe);
    VerdictPaquet verdict = lire_descriptif_signe(p->signe, p->taille_signe, local->cles, local->nb_cles, &descriptif);
    if (verdict != PAQUET_ACCEPTE || descriptif.fiche.systeme != systeme || descriptif.fiche.processeur != processeur ||
        !GetFileSizeEx(p->fichier, &taille) || taille.QuadPart != (LONGLONG)descriptif.taille) {
        printf("Mise à jour : %ls ne correspond pas à son descriptif (%s)\n", chemin, texte_verdict(verdict));
        fermer_paquet(p);
        return REFUS_PAQUET_ILLISIBLE;
    }
    p->taille = descriptif.taille;
    p->fiche = descriptif.fiche;
    return 0;
}

int paquet_disponible(const EchangeLocal *local, const FichePoste *autre)
{
    PaquetFourni p = { .fichier = INVALID_HANDLE_VALUE };
    int pret = ouvrir_paquet(local, autre->systeme, autre->processeur, &p) == 0;
    fermer_paquet(&p);
    return pret;
}

static int envoyer_morceau(Liaison *liaison, const PaquetFourni *p, uint32_t position, uint32_t taille)
{
    uint8_t message[TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET];
    ecrire_entete_morceau_paquet(position, message);
    DWORD lus = 0;
    return aller_a(p->fichier, position) &&
           ReadFile(p->fichier, message + TAILLE_ENTETE_MORCEAU_PAQUET, taille, &lus, NULL) && lus == taille &&
           envoyer_message(liaison, MESSAGE_MORCEAU_PAQUET, message, TAILLE_ENTETE_MORCEAU_PAQUET + taille);
}

void fournir_paquets(Liaison *liaison, const EchangeLocal *local)
{
    PaquetFourni p = { .fichier = INVALID_HANDLE_VALUE };
    const ULONGLONG debut = GetTickCount64();
    ULONGLONG dernier_envoi = debut;
    uint64_t envoyes = 0;
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur;
    while (attendre_message(liaison, local, debut, &type, &contenu, &longueur)) {
        if (type == MESSAGE_DEMANDE_PAQUET) {
            uint8_t systeme, processeur, refus = REFUS_PAS_DE_PAQUET;
            fermer_paquet(&p);
            if (lire_demande_paquet(contenu, longueur, &systeme, &processeur))
                refus = ouvrir_paquet(local, systeme, processeur, &p);
            char numero[TAILLE_NUMERO_VERSION];
            ecrire_numero_version(&p.fiche, numero);
            if (refus)
                printf("Mise à jour demandée par l'autre poste : refusée, %s\n", texte_refus(refus));
            else
                printf("Mise à jour : version %s demandée par l'autre poste, %u octets\n", numero, p.taille);
            if (!(refus ? envoyer_message(liaison, MESSAGE_REFUS_PAQUET, &refus, 1)
                        : envoyer_message(liaison, MESSAGE_DESCRIPTIF_PAQUET, p.signe, p.taille_signe)))
                break;
        } else if (type == MESSAGE_DEMANDE_MORCEAU) {
            uint32_t position, taille;
            // Sans paquet ouvert, la taille est nulle et toute position est refusée
            if (!lire_demande_morceau(contenu, longueur, p.taille, &position, &taille)) {
                printf("Mise à jour : demande de morceau incohérente, échange abandonné\n");
                break;
            }
            if (!envoyer_morceau(liaison, &p, position, taille))
                break;
            envoyes += taille;
            dernier_envoi = GetTickCount64();
        }
    }
    if (envoyes)
        printf("Mise à jour : %llu octets envoyés à l'autre poste en %llu ms\n", envoyes, dernier_envoi - debut);
    fermer_paquet(&p);
}

// --- Installation

HANDLE lancer_paquet_recu(const EchangeLocal *local, DescriptifPaquet *descriptif, const char **raison)
{
    CheminsRecus chemins;
    memset(descriptif, 0, sizeof *descriptif);
    // Tenu ouvert jusqu'au lancement : personne ne peut modifier ni remplacer ce qui vient d'être vérifié
    HANDLE fichier = preparer_chemins(local->dossier, &chemins)
                         ? CreateFileW(chemins.paquet, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL)
                         : INVALID_HANDLE_VALUE;
    if (fichier == INVALID_HANDLE_VALUE) {
        *raison = "paquet reçu absent ou illisible";
        return NULL;
    }
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    DWORD taille = lire_descriptif(chemins.descriptif, signe);
    const FichePoste ici = fiche_de_ce_programme();
    const VersionSysteme systeme = systeme_de_ce_poste();
    VerdictPaquet verdict = lire_descriptif_signe(signe, taille, local->cles, local->nb_cles, descriptif);
    if (verdict == PAQUET_ACCEPTE)
        verdict = juger_descriptif(descriptif, &ici, &systeme);
    if (verdict == PAQUET_ACCEPTE)
        verdict = verifier_contenu(descriptif, lire_paquet_ouvert, fichier);
    HANDLE processus = NULL;
    if (verdict != PAQUET_ACCEPTE) {
        *raison = texte_verdict(verdict);
    } else {
        WCHAR arguments[TAILLE_MAX_ARGUMENTS + 1] = L"", ligne[MAX_PATH + TAILLE_MAX_ARGUMENTS + 8];
        STARTUPINFOW demarrage = { .cb = sizeof demarrage };
        PROCESS_INFORMATION p;
        MultiByteToWideChar(CP_UTF8, 0, descriptif->arguments, -1, arguments, TAILLE_MAX_ARGUMENTS + 1);
        swprintf(ligne, sizeof ligne / sizeof ligne[0], L"\"%ls\" %ls", chemins.paquet, arguments);
        if (CreateProcessW(chemins.paquet, ligne, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &demarrage, &p)) {
            CloseHandle(p.hThread);
            processus = p.hProcess;
            *raison = "";
        } else {
            *raison = "lancement du paquet impossible";
        }
    }
    CloseHandle(fichier);
    return processus;
}

int ranger_paquet_recu(const WCHAR *dossier)
{
    CheminsRecus recus;
    WCHAR paquets[MAX_PATH], paquet[MAX_PATH], descriptif[MAX_PATH];
    const FichePoste ici = fiche_de_ce_programme();
    if (!preparer_chemins(dossier, &recus) || swprintf(paquets, MAX_PATH, L"%ls\\paquets", dossier) < 0 ||
        !chemins_fournis(dossier, ici.systeme, ici.processeur, paquet, descriptif) ||
        (!CreateDirectoryW(paquets, NULL) && GetLastError() != ERROR_ALREADY_EXISTS))
        return 0;
    // Un programme en cours d'exécution se renomme, mais ne s'efface pas
    return MoveFileExW(recus.paquet, paquet, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) &&
           MoveFileExW(recus.descriptif, descriptif, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void effacer_paquet_recu(const WCHAR *dossier)
{
    CheminsRecus recus;
    if (preparer_chemins(dossier, &recus))
        effacer_recus(&recus);
}

// --- Résultat de la dernière installation, et version refusée par l'utilisateur

#define FICHIER_RESULTAT L"resultat_mise_a_jour.txt"
#define FICHIER_RESULTAT_MONTRE L"resultat_mise_a_jour.vu.txt"
#define FICHIER_VERSION_ECARTEE L"version_ecartee.txt"
#define FICHIER_RECHERCHE_SITE L"recherche_site.txt"
#define FICHIER_DESCRIPTIF_SITE L"site.descriptif"

static int chemin_du_suivi(const WCHAR *dossier, const WCHAR *nom, WCHAR chemin[MAX_PATH])
{
    return swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, nom) > 0;
}

// Écrit à côté puis renommé : personne ne lit un fichier incomplet
static int ecrire_suivi(const WCHAR *dossier, const WCHAR *nom, const char *texte, size_t taille)
{
    WCHAR chemin[MAX_PATH], provisoire[MAX_PATH];
    if (!taille || !chemin_du_suivi(dossier, nom, chemin) || swprintf(provisoire, MAX_PATH, L"%ls.tmp", chemin) < 0)
        return 0;
    HANDLE fichier = CreateFileW(provisoire, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (fichier == INVALID_HANDLE_VALUE)
        return 0;
    int ecrit = ecrire_tout(fichier, (const uint8_t *)texte, (DWORD)taille) && FlushFileBuffers(fichier);
    CloseHandle(fichier);
    return ecrit && MoveFileExW(provisoire, chemin, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// Renvoie 0 pour un fichier absent ou vide
static int lire_suivi(const WCHAR *dossier, const WCHAR *nom, char texte[TAILLE_TEXTE_RESULTAT + 1])
{
    WCHAR chemin[MAX_PATH];
    // Le partage FILE_SHARE_DELETE laisse le paquet le remplacer pendant la lecture
    HANDLE fichier = chemin_du_suivi(dossier, nom, chemin)
                         ? CreateFileW(chemin, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                                       OPEN_EXISTING, 0, NULL)
                         : INVALID_HANDLE_VALUE;
    if (fichier == INVALID_HANDLE_VALUE)
        return 0;
    DWORD lus = 0;
    if (!ReadFile(fichier, texte, TAILLE_TEXTE_RESULTAT, &lus, NULL))
        lus = 0;
    CloseHandle(fichier);
    texte[lus] = 0;
    return lus > 0;
}

int enregistrer_resultat(const WCHAR *dossier, const ResultatMiseAJour *resultat)
{
    char texte[TAILLE_TEXTE_RESULTAT];
    return ecrire_suivi(dossier, FICHIER_RESULTAT, texte, ecrire_resultat(resultat, texte));
}

int charger_resultat(const WCHAR *dossier, ResultatMiseAJour *resultat)
{
    char texte[TAILLE_TEXTE_RESULTAT + 1];
    return lire_suivi(dossier, FICHIER_RESULTAT, texte) && lire_resultat(texte, resultat);
}

int charger_dernier_resultat(const WCHAR *dossier, ResultatMiseAJour *resultat)
{
    char texte[TAILLE_TEXTE_RESULTAT + 1];
    return charger_resultat(dossier, resultat) ||
           (lire_suivi(dossier, FICHIER_RESULTAT_MONTRE, texte) && lire_resultat(texte, resultat));
}

int ranger_resultat_montre(const WCHAR *dossier)
{
    WCHAR chemin[MAX_PATH], montre[MAX_PATH];
    return chemin_du_suivi(dossier, FICHIER_RESULTAT, chemin) &&
           chemin_du_suivi(dossier, FICHIER_RESULTAT_MONTRE, montre) &&
           MoveFileExW(chemin, montre, MOVEFILE_REPLACE_EXISTING);
}

int enregistrer_version_ecartee(const WCHAR *dossier, const FichePoste *version)
{
    char texte[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(version, texte);
    return ecrire_suivi(dossier, FICHIER_VERSION_ECARTEE, texte, strlen(texte));
}

int charger_version_ecartee(const WCHAR *dossier, FichePoste *version)
{
    char texte[TAILLE_TEXTE_RESULTAT + 1];
    memset(version, 0, sizeof *version);
    return lire_suivi(dossier, FICHIER_VERSION_ECARTEE, texte) &&
           sscanf_s(texte, "%hu.%hu.%hu", &version->majeure, &version->mineure, &version->correctif) == 3;
}

void oublier_refus_et_resultats(const WCHAR *dossier)
{
    static const WCHAR *const FICHIERS[] = { FICHIER_RESULTAT, FICHIER_RESULTAT_MONTRE, FICHIER_VERSION_ECARTEE };
    WCHAR chemin[MAX_PATH];
    for (int k = 0; k < 3; k++)
        if (chemin_du_suivi(dossier, FICHIERS[k], chemin))
            DeleteFileW(chemin);
}

// --- Dernière recherche sur le site officiel

int enregistrer_recherche_du_site(const WCHAR *dossier, const RechercheSite *recherche)
{
    char texte[TAILLE_NUMERO_VERSION + 24], numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&recherche->signalee, numero);
    sprintf_s(texte, sizeof texte, "%llu %s", (unsigned long long)recherche->date, numero);
    return ecrire_suivi(dossier, FICHIER_RECHERCHE_SITE, texte, strlen(texte));
}

int charger_recherche_du_site(const WCHAR *dossier, RechercheSite *recherche)
{
    char texte[TAILLE_TEXTE_RESULTAT + 1];
    unsigned long long date = 0;
    FichePoste signalee = { 0 };
    const int lue = lire_suivi(dossier, FICHIER_RECHERCHE_SITE, texte) &&
                    sscanf_s(texte, "%llu %hu.%hu.%hu", &date, &signalee.majeure, &signalee.mineure,
                             &signalee.correctif) == 4;
    *recherche = lue ? (RechercheSite){ .date = date, .signalee = signalee } : (RechercheSite){ 0 };
    return lue;
}

int enregistrer_descriptif_du_site(const WCHAR *dossier, const uint8_t *signe, uint32_t taille)
{
    return ecrire_suivi(dossier, FICHIER_DESCRIPTIF_SITE, (const char *)signe, taille);
}

uint32_t charger_descriptif_du_site(const WCHAR *dossier, uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE])
{
    WCHAR chemin[MAX_PATH];
    return chemin_du_suivi(dossier, FICHIER_DESCRIPTIF_SITE, chemin) ? lire_descriptif(chemin, signe) : 0;
}
