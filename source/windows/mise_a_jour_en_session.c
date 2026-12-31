// Mise à jour pendant le partage (mise_a_jour_en_session.h)
#include "mise_a_jour_en_session.h"

#include "accord_mise_a_jour.h"

#include <stdio.h>
#include <string.h>

// Sans message de l'autre poste pendant ce temps, l'échange est interrompu, et le paquet à fournir refermé
#define DELAI_MESSAGE_MS 15000
// Avant de redemander un paquet dont rien n'est arrivé
#define PAUSE_SANS_PROGRES_MS 60000
#define DELAI_ARRET_MS 5000

// Celui qui demande attend la réponse avant de demander la suite : un message à la fois, et un ou deux en retard après
// un échange abandonné
#define NB_MESSAGES_DEPOSES 4
#define TAILLE_MAX_DEPOT (TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET)

typedef struct {
    uint16_t type;
    uint32_t longueur;
    uint8_t contenu[TAILLE_MAX_DEPOT];
} MessageDepose;

static HANDLE fil, reveil;
static volatile LONG arret;
// Donnés au démarrage, puis seulement lus
static Liaison *liaison_en_cours;
static EchangeLocal local_en_cours;
static FichePoste autre_en_cours;
static InstallerPaquet installer_en_cours;
static RoleMiseAJour role;
static AccordAutomatique regle;
// Au fil de l'échange seul
static ULONGLONG pause_jusqu_a;
static LONG coupures_a_la_pause;
static ULONGLONG prochaine_annonce;

// Sous verrou : le fil de réception dépose, le fil de l'échange prend
static SRWLOCK verrou = SRWLOCK_INIT;
static MessageDepose deposes[NB_MESSAGES_DEPOSES];
static int premier, nb_deposes;
static int coupee;
static LONG nb_coupures;
// Coupures comptées au début de l'échange : une de plus, et la réponse attendue ne viendra pas
static LONG coupures_au_debut;
// Dernière inactivité annoncée par l'autre poste, et quand ; 0 : aucune
static uint32_t inactivite_annoncee;
static ULONGLONG annoncee_a;

IssueMiseAJour recevoir_version_acceptee(Liaison *liaison, const EchangeLocal *local, const FichePoste *autre,
                                         InstallerPaquet installer)
{
    WCHAR paquet[MAX_PATH];
    const char *raison = "";
    IssueMiseAJour issue = recevoir_mise_a_jour(liaison, local, autre, paquet, &raison);
    if (issue == MISE_A_JOUR_REFUSEE)
        abandonner_la_mise_a_jour(raison);
    if (issue == MISE_A_JOUR_RECUE) {
        noter_l_installation();
        if (installer && !installer(paquet))
            abandonner_la_mise_a_jour("le service du partage ne répond pas");
    }
    return issue;
}

// --- Messages déposés

void deposer_message_mise_a_jour(uint16_t type, const uint8_t *contenu, uint32_t longueur)
{
    if (longueur > TAILLE_MAX_DEPOT)
        return;
    AcquireSRWLockExclusive(&verrou);
    if (type == MESSAGE_INACTIVITE) {
        if (lire_inactivite(contenu, longueur, &inactivite_annoncee))
            annoncee_a = GetTickCount64();
    } else if (reveil && nb_deposes < NB_MESSAGES_DEPOSES) {
        MessageDepose *m = &deposes[(premier + nb_deposes++) % NB_MESSAGES_DEPOSES];
        m->type = type;
        m->longueur = longueur;
        if (longueur)
            memcpy(m->contenu, contenu, longueur);
        SetEvent(reveil);
    }
    ReleaseSRWLockExclusive(&verrou);
}

// Tient lieu de recevoir_message pour l'échange. Le contenu reste valable jusqu'au prochain appel.
static int attendre_message_depose(Liaison *liaison, uint16_t *type, const uint8_t **contenu, uint32_t *longueur)
{
    static MessageDepose pris;
    (void)liaison;
    const ULONGLONG limite = GetTickCount64() + DELAI_MESSAGE_MS;
    while (!InterlockedCompareExchange(&arret, 0, 0)) {
        AcquireSRWLockExclusive(&verrou);
        int perdu = coupee || nb_coupures != coupures_au_debut;
        int present = !perdu && nb_deposes > 0;
        if (present) {
            const MessageDepose *m = &deposes[premier];
            pris.type = m->type;
            pris.longueur = m->longueur;
            memcpy(pris.contenu, m->contenu, m->longueur);
            premier = (premier + 1) % NB_MESSAGES_DEPOSES;
            nb_deposes--;
        }
        ReleaseSRWLockExclusive(&verrou);
        if (present) {
            *type = pris.type;
            *contenu = pris.contenu;
            *longueur = pris.longueur;
            return 1;
        }
        ULONGLONG maintenant = GetTickCount64();
        if (perdu || maintenant >= limite)
            return 0;
        WaitForSingleObject(reveil, (DWORD)(limite - maintenant));
    }
    return 0;
}

// --- Inactivité des deux postes

static DWORD inactivite_vue_par_windows(void)
{
    LASTINPUTINFO derniere = { .cbSize = sizeof derniere };
    return GetLastInputInfo(&derniere) ? GetTickCount() - derniere.dwTime : 0;
}

static int deux_postes_inactifs(void)
{
    AcquireSRWLockExclusive(&verrou);
    // Une annonce manquée est admise, pas deux : l'autre poste a pu redevenir actif entre-temps
    int la_bas = annoncee_a && GetTickCount64() - annoncee_a < 5 * (ULONGLONG)regle.periode_ms / 2 &&
                 inactivite_annoncee >= regle.duree_ms;
    ReleaseSRWLockExclusive(&verrou);
    return la_bas && regle.inactivite_ms() >= regle.duree_ms;
}

// Renvoie le temps à attendre avant l'annonce suivante
static DWORD annoncer_l_inactivite(void)
{
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant < prochaine_annonce)
        return (DWORD)(prochaine_annonce - maintenant);
    uint8_t message[TAILLE_INACTIVITE];
    ecrire_inactivite(regle.inactivite_ms(), message);
    envoyer_message(liaison_en_cours, MESSAGE_INACTIVITE, message, sizeof message);
    prochaine_annonce = maintenant + regle.periode_ms;
    return regle.periode_ms;
}

// --- Fil de l'échange

// Le poste le plus récent répond aux demandes. Renvoie le temps à attendre avant le tour suivant.
static DWORD fournir_si_demande(void)
{
    AcquireSRWLockExclusive(&verrou);
    int demande = !coupee && nb_deposes > 0;
    coupures_au_debut = nb_coupures;
    int liee = !coupee;
    ReleaseSRWLockExclusive(&verrou);
    DWORD attente = INFINITE;
    if (liee) {
        annoncer_fourniture(paquet_disponible(&local_en_cours, &autre_en_cours));
        attente = annoncer_l_inactivite();
    }
    if (!demande)
        return attente;
    fournir_paquets(liaison_en_cours, &local_en_cours);
    return 0;
}

// Le plus ancien propose la version de l'autre à l'utilisateur, et la demande une fois acceptée
static DWORD recevoir_si_acceptee(void)
{
    AcquireSRWLockExclusive(&verrou);
    int liee = !coupee;
    LONG coupures = nb_coupures;
    ReleaseSRWLockExclusive(&verrou);
    if (!liee)
        return INFINITE;
    // Une nouvelle liaison n'attend pas la fin de la pause
    if (coupures != coupures_a_la_pause)
        pause_jusqu_a = 0;
    ULONGLONG maintenant = GetTickCount64();
    int automatique = regle.voulue && maintenant >= pause_jusqu_a && deux_postes_inactifs() && regle.voulue();
    if (!proposer_version(&autre_en_cours, automatique))
        return regle.voulue ? regle.periode_ms : INFINITE;
    if (maintenant < pause_jusqu_a)
        return (DWORD)(pause_jusqu_a - maintenant);

    // Ce qui est arrivé sans être demandé, ou en retard après un échange abandonné, ne compte pas
    AcquireSRWLockExclusive(&verrou);
    nb_deposes = 0;
    coupures_au_debut = coupures;
    ReleaseSRWLockExclusive(&verrou);
    IssueMiseAJour issue =
        recevoir_version_acceptee(liaison_en_cours, &local_en_cours, &autre_en_cours, installer_en_cours);
    if (issue == MISE_A_JOUR_SANS_PROGRES) {
        pause_jusqu_a = GetTickCount64() + PAUSE_SANS_PROGRES_MS;
        coupures_a_la_pause = coupures;
    }
    if (issue == MISE_A_JOUR_SANS_PROGRES || issue == MISE_A_JOUR_INTERROMPUE)
        retirer_l_accord_automatique();
    return 0;
}

static DWORD WINAPI echanger_en_session(LPVOID parametre)
{
    (void)parametre;
    while (!InterlockedCompareExchange(&arret, 0, 0)) {
        DWORD attente = role == ROLE_MISE_A_JOUR_FOURNIR ? fournir_si_demande() : recevoir_si_acceptee();
        if (attente)
            WaitForSingleObject(reveil, attente);
    }
    return 0;
}

// --- Vie de la session

void demarrer_mise_a_jour_en_session(Liaison *liaison, const EchangeLocal *local, const FichePoste *autre,
                                     InstallerPaquet installer, const AccordAutomatique *automatique)
{
    role = role_de_ce_poste(local, autre);
    if (role == ROLE_MISE_A_JOUR_AUCUN)
        return;
    liaison_en_cours = liaison;
    local_en_cours = *local;
    local_en_cours.attendre_message = attendre_message_depose;
    local_en_cours.arret = &arret;
    autre_en_cours = *autre;
    installer_en_cours = installer;
    regle = automatique ? *automatique : (AccordAutomatique){ 0 };
    if (!regle.inactivite_ms)
        regle.inactivite_ms = inactivite_vue_par_windows;
    if (!regle.duree_ms)
        regle.duree_ms = INACTIVITE_AVANT_INSTALLATION_MS;
    if (!regle.periode_ms)
        regle.periode_ms = PERIODE_INACTIVITE_MS;
    premier = nb_deposes = coupee = 0;
    pause_jusqu_a = 0;
    annoncee_a = 0;
    prochaine_annonce = GetTickCount64() + regle.periode_ms;
    InterlockedExchange(&arret, 0);
    reveil = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!reveil)
        return;
    reveiller_a_l_accord(reveil);
    fil = CreateThread(NULL, 0, echanger_en_session, NULL, 0, NULL);
    if (!fil)
        printf("Mise à jour pendant le partage impossible (erreur %lu)\n", GetLastError());
}

void suspendre_mise_a_jour_en_session(void)
{
    AcquireSRWLockExclusive(&verrou);
    coupee = 1;
    nb_coupures++;
    nb_deposes = 0;
    annoncee_a = 0;
    if (reveil)
        SetEvent(reveil);
    ReleaseSRWLockExclusive(&verrou);
}

void reprendre_mise_a_jour_en_session(void)
{
    AcquireSRWLockExclusive(&verrou);
    coupee = 0;
    if (reveil)
        SetEvent(reveil);
    ReleaseSRWLockExclusive(&verrou);
}

void arreter_mise_a_jour_en_session(void)
{
    if (!reveil)
        return;
    reveiller_a_l_accord(NULL);
    InterlockedExchange(&arret, 1);
    SetEvent(reveil);
    if (fil) {
        // Un fil encore au travail au bout du délai garde son événement
        if (WaitForSingleObject(fil, DELAI_ARRET_MS) != WAIT_OBJECT_0)
            return;
        CloseHandle(fil);
        fil = NULL;
    }
    retirer_la_proposition();
    AcquireSRWLockExclusive(&verrou);
    CloseHandle(reveil);
    reveil = NULL;
    ReleaseSRWLockExclusive(&verrou);
}
