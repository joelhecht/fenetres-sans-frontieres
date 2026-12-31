// État de la liaison publié pour l'icône, et réponse de l'icône à une demande d'appairage (etat_liaison.h)
#include "etat_liaison.h"

#include <windows.h>
#include <sddl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static SRWLOCK verrou = SRWLOCK_INIT;
static EtatLiaison etat_courant = { .version = VERSION_ETAT_LIAISON, .etat = LIAISON_RECHERCHE };
static int tube_ouvert = 0;
// Dernière fiche reçue, et le poste qui l'a donnée
static char nom_fiche[TAILLE_AUTRE_POSTE];
static FichePoste derniere_fiche;
// Demande d'appairage en cours : sa réponse, ou -1, et l'événement qui réveille celui qui l'attend
static uint32_t derniere_demande = 0;
static LONG reponse_recue = -1;
static HANDLE evenement_reponse = NULL;
static void (*choix_liste_fait)(const ChoixListe *) = NULL;
static int reactivation_demandee;  // du pilote d'écran virtuel, pas encore prise par le partage

static void joindre_fiche(void)
{
    static const FichePoste vide = { 0 };
    etat_courant.fiche_autre = nom_fiche[0] && strcmp(etat_courant.autre, nom_fiche) == 0 ? derniere_fiche : vide;
}

static void changer_etat(CodeLiaison etat, const char *autre)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    etat_courant.etat = (uint32_t)etat;
    if (autre)
        strncpy_s(etat_courant.autre, sizeof etat_courant.autre, autre, _TRUNCATE);
    etat_courant.heure = (uint8_t)t.wHour;
    etat_courant.minute = (uint8_t)t.wMinute;
    etat_courant.detail[0] = 0;
    etat_courant.protocole_autre = 0;
    joindre_fiche();
}

void publier_fiche(const char *nom, const FichePoste *fiche)
{
    AcquireSRWLockExclusive(&verrou);
    strncpy_s(nom_fiche, sizeof nom_fiche, nom, _TRUNCATE);
    derniere_fiche = *fiche;
    joindre_fiche();
    ReleaseSRWLockExclusive(&verrou);
}

void publier_etat_detaille(CodeLiaison etat, const char *autre, const char *detail)
{
    AcquireSRWLockExclusive(&verrou);
    changer_etat(etat, autre);
    strncpy_s(etat_courant.detail, sizeof etat_courant.detail, detail ? detail : "", _TRUNCATE);
    ReleaseSRWLockExclusive(&verrou);
}

void publier_etat_liaison(CodeLiaison etat, const char *autre)
{
    publier_etat_detaille(etat, autre, NULL);
}

void publier_fin_du_demarrage(void)
{
    AcquireSRWLockExclusive(&verrou);
    if (etat_courant.etat == LIAISON_CONNEXION)
        changer_etat(LIAISON_CONNECTEE, NULL);
    ReleaseSRWLockExclusive(&verrou);
}

void publier_versions_differentes(const char *autre, uint32_t protocole)
{
    AcquireSRWLockExclusive(&verrou);
    changer_etat(LIAISON_VERSIONS_DIFFERENTES, autre);
    etat_courant.protocole_autre = protocole;
    ReleaseSRWLockExclusive(&verrou);
}

void publier_fichier_non_renvoye(const char *chemin, uint32_t cause, uint32_t geste)
{
    AcquireSRWLockExclusive(&verrou);
    etat_courant.non_renvoyes++;
    etat_courant.cause = cause;
    etat_courant.geste = geste;
    strncpy_s(etat_courant.fichier, sizeof etat_courant.fichier, chemin, _TRUNCATE);
    ReleaseSRWLockExclusive(&verrou);
}

void publier_etat_pilote(EtatPilote pilote)
{
    AcquireSRWLockExclusive(&verrou);
    // Une création commencée avant la demande peut finir après elle
    etat_courant.pilote = (uint32_t)(pilote == PILOTE_DESACTIVE && reactivation_demandee ? PILOTE_EN_REACTIVATION : pilote);
    if (pilote == PILOTE_NORMAL)
        reactivation_demandee = 0;
    ReleaseSRWLockExclusive(&verrou);
}

int prendre_demande_reactivation(void)
{
    AcquireSRWLockExclusive(&verrou);
    const int demandee = reactivation_demandee;
    reactivation_demandee = 0;
    ReleaseSRWLockExclusive(&verrou);
    return demandee;
}

static void noter_demande_reactivation(void)
{
    AcquireSRWLockExclusive(&verrou);
    if (etat_courant.pilote == PILOTE_DESACTIVE) {
        reactivation_demandee = 1;
        etat_courant.pilote = PILOTE_EN_REACTIVATION;
    }
    ReleaseSRWLockExclusive(&verrou);
}

#define PERIODE_SANS_OBJET_MS 200
// La fenêtre de l'icône relit l'état deux fois par seconde
#define DELAI_LECTURE_ISSUE_MS 1500
// L'autre poste refuse de lui-même au bout de son délai, commencé à peu près avec celui d'ici
#define MARGE_AUTRE_REPONSE_MS 10000

int demander_appairage_a_l_icone(const char *nom, uint32_t code, int (*sans_objet)(void *), void *contexte)
{
    if (!tube_ouvert)
        return -1;
    AcquireSRWLockExclusive(&verrou);
    changer_etat(LIAISON_APPAIRAGE, nom);
    // 0 veut dire « pas de demande »
    uint32_t numero = ++derniere_demande ? derniere_demande : ++derniere_demande;
    etat_courant.demande = numero;
    etat_courant.code = code;
    reponse_recue = -1;
    ResetEvent(evenement_reponse);
    ReleaseSRWLockExclusive(&verrou);
    printf("Demande d'appairage n° %u transmise à l'icône ; refus sans réponse au bout de %d s\n", numero,
           DELAI_REPONSE_APPAIRAGE_MS / 1000);
    const ULONGLONG fin = GetTickCount64() + DELAI_REPONSE_APPAIRAGE_MS;
    int repondu = 0, retiree = 0;
    while (!repondu && !retiree && GetTickCount64() < fin) {
        repondu = WaitForSingleObject(evenement_reponse, PERIODE_SANS_OBJET_MS) == WAIT_OBJECT_0;
        retiree = !repondu && sans_objet(contexte);
    }
    AcquireSRWLockExclusive(&verrou);
    int reponse = repondu ? (int)reponse_recue : REPONSE_NON;
    // Après un accord, l'icône peut encore renoncer
    if (repondu && reponse == REPONSE_OUI) {
        reponse_recue = -1;
        ResetEvent(evenement_reponse);
    }
    ReleaseSRWLockExclusive(&verrou);
    printf("Réponse de l'icône : %s\n", retiree                          ? "aucune, l'autre poste a renoncé"
                                        : !repondu                       ? "aucune dans le délai, refus"
                                        : reponse == REPONSE_OUI           ? "le code est le même"
                                        : reponse == REPONSE_NON_DEFINITIF ? "refus, ne plus redemander"
                                                                           : "refus");
    return reponse;
}

int attendre_l_autre_reponse(int (*repondu)(void *), void *contexte)
{
    const ULONGLONG fin = GetTickCount64() + DELAI_REPONSE_APPAIRAGE_MS + MARGE_AUTRE_REPONSE_MS;
    while (!repondu(contexte)) {
        if (WaitForSingleObject(evenement_reponse, PERIODE_SANS_OBJET_MS) == WAIT_OBJECT_0) {
            printf("Appairage annulé ici, en attendant l'autre poste\n");
            return 0;
        }
        if (GetTickCount64() >= fin) {
            printf("Appairage abandonné : l'autre poste n'a pas répondu\n");
            return 0;
        }
    }
    return 1;
}

void finir_appairage(IssueAppairage issue)
{
    AcquireSRWLockExclusive(&verrou);
    const int en_cours = etat_courant.demande != 0;
    if (en_cours) {
        etat_courant.demande_finie = etat_courant.demande;
        etat_courant.issue = (uint32_t)issue;
        // Une réponse arrivée en retard ne vise plus rien
        etat_courant.demande = 0;
        etat_courant.code = 0;
        changer_etat(LIAISON_CONNEXION, NULL);
    }
    ReleaseSRWLockExclusive(&verrou);
    if (en_cours && (issue == APPAIRAGE_REFUSE_LA_BAS || issue == APPAIRAGE_COUPE))
        Sleep(DELAI_LECTURE_ISSUE_MS);
}

// La réponse ne compte que pour la demande en cours
static void noter_reponse_appairage(const ReponseIcone *reponse)
{
    AcquireSRWLockExclusive(&verrou);
    if (reponse->reponse < NB_REPONSES && etat_courant.demande && reponse->demande == etat_courant.demande &&
        reponse_recue < 0) {
        reponse_recue = (LONG)reponse->reponse;
        SetEvent(evenement_reponse);
    }
    ReleaseSRWLockExclusive(&verrou);
}

static void noter_reponse(const ReponseIcone *reponse)
{
    if (reponse->version != VERSION_ETAT_LIAISON)
        return;
    if (reponse->sujet == SUJET_APPAIRAGE)
        noter_reponse_appairage(reponse);
    else if (reponse->sujet == SUJET_MISE_A_JOUR && reponse->reponse <= REPONSE_OUI)
        repondre_a_la_proposition(&reponse->programme, reponse->reponse == REPONSE_OUI);
    else if (reponse->sujet == SUJET_RESULTAT_MONTRE)
        noter_resultat_montre(&reponse->programme, reponse->reponse);
    else if (reponse->sujet == SUJET_REACTIVATION)
        noter_demande_reactivation();
    else if (reponse->sujet == SUJET_CHOIX_LISTE && choix_liste_fait)
        choix_liste_fait(&reponse->choix);
    else if (reponse->sujet == SUJET_SITE && reponse->reponse < NB_DEMANDES_SITE)
        demander_au_site((DemandeSite)reponse->reponse, &reponse->programme);
}

void suivre_choix_liste(void (*choix_fait)(const ChoixListe *choix))
{
    choix_liste_fait = choix_fait;
}

// Une seule instance, gardée d'un client à l'autre : le nom du tube n'est jamais libre pour un autre programme.
// Le client lit l'état, puis écrit une réponse ou se déconnecte.
static DWORD WINAPI servir_etat(LPVOID parametre)
{
    HANDLE tube = parametre;
    for (;;) {
        if (ConnectNamedPipe(tube, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) {
            AcquireSRWLockShared(&verrou);
            EtatLiaison copie = etat_courant;
            ReleaseSRWLockShared(&verrou);
            lire_le_suivi(&copie.mise_a_jour);
            lire_le_suivi_du_site(&copie.site);
            DWORD ecrits, lus = 0;
            ReponseIcone reponse;
            // Attend que l'icône ait lu : la déconnexion jetterait ce qui reste dans le tube
            if (WriteFile(tube, &copie, sizeof copie, &ecrits, NULL) && FlushFileBuffers(tube) &&
                ReadFile(tube, &reponse, sizeof reponse, &lus, NULL) && lus == sizeof reponse)
                noter_reponse(&reponse);
        }
        DisconnectNamedPipe(tube);
    }
}

// D'intégrité moyenne : l'icône, au niveau ordinaire, peut lire et répondre dans un tube ouvert par le partage élevé
void *descripteur_tube_icone(void)
{
    HANDLE jeton;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &jeton))
        return NULL;
    BYTE tampon[256];
    DWORD taille;
    PSECURITY_DESCRIPTOR descripteur = NULL;
    if (GetTokenInformation(jeton, TokenUser, tampon, sizeof tampon, &taille)) {
        PSID compte = ((TOKEN_USER *)tampon)->User.Sid;
        WCHAR *texte = NULL;
        if (!IsWellKnownSid(compte, WinLocalSystemSid) && ConvertSidToStringSidW(compte, &texte)) {
            WCHAR sddl[256];
            swprintf(sddl, _countof(sddl), L"D:P(A;;GA;;;SY)(A;;GRGW;;;%ls)S:(ML;;NW;;;ME)", texte);
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &descripteur, NULL))
                descripteur = NULL;
            LocalFree(texte);
        }
    }
    CloseHandle(jeton);
    return descripteur;
}

int demarrer_publication_etat(int pour_un_essai)
{
    PSECURITY_DESCRIPTOR descripteur = descripteur_tube_icone();
    if (!descripteur) {
        printf("État de la liaison non publié : pas de compte d'utilisateur à qui le réserver\n");
        return 0;
    }
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    WCHAR nom[64];
    swprintf(nom, _countof(nom), pour_un_essai ? FORMAT_NOM_TUBE_ETAT_ESSAI : FORMAT_NOM_TUBE_ETAT, session);
    SECURITY_ATTRIBUTES attributs = { .nLength = sizeof attributs, .lpSecurityDescriptor = descripteur };
    // Si un autre programme a déjà pris ce nom, la création échoue au lieu de s'ajouter à ses instances
    HANDLE tube = CreateNamedPipeW(nom, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                   1, sizeof(EtatLiaison), sizeof(ReponseIcone), 0, &attributs);
    DWORD erreur = GetLastError();
    LocalFree(descripteur);
    if (tube == INVALID_HANDLE_VALUE) {
        printf("État de la liaison non publié : tube %ls impossible à créer (erreur %lu)\n", nom, erreur);
        return 0;
    }
    // Le partage est relancé après chaque refus : ses numéros ne doivent pas reprendre ceux du lancement précédent,
    // que l'icône a déjà montrés
    derniere_demande = GetTickCount();
    evenement_reponse = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE fil = evenement_reponse ? CreateThread(NULL, 0, servir_etat, tube, 0, NULL) : NULL;
    if (!fil) {
        CloseHandle(tube);
        return 0;
    }
    CloseHandle(fil);
    tube_ouvert = 1;
    printf("État de la liaison publié pour l'icône : %ls\n", nom);
    return 1;
}
