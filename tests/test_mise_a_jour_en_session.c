// Mise à jour pendant le partage : ce que fait le module pendant une coupure, un refus, un silence ou un arrêt.
// L'essai joue l'autre poste, à l'autre bout d'une liaison locale. Clés et paquets propres à l'essai.
#include "mise_a_jour_en_session.h"

#include "accord_mise_a_jour.h"
#include "cle_privee.h"

#include <stdio.h>
#include <string.h>

static int nb_verifications, nb_echecs;
#define VERIFIER(condition)                                                  \
    do {                                                                     \
        nb_verifications++;                                                  \
        if (!(condition)) {                                                  \
            printf("Échec ligne %d : %s\n", __LINE__, #condition);           \
            nb_echecs++;                                                     \
        }                                                                    \
    } while (0)

#ifndef PORT_ESSAI
#define PORT_ESSAI 47975
#endif
// Largement au-delà de ce que demande une réponse, et loin des 15 s de silence admises par le module
#define DELAI_REPONSE_MS 3000
// Temps laissé à un message qui ne doit pas venir
#define DELAI_RIEN_MS 250

// Deux morceaux entiers et un bout
#define TAILLE_PAQUET (2 * TAILLE_MORCEAU_PAQUET + 1234)
static uint8_t paquet[TAILLE_PAQUET];
static uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
static size_t taille_signe;
static ClesSignature cles;
static WCHAR dossier[MAX_PATH];
static EchangeLocal local;
static FichePoste recente = { 99, 0, 0 }, ancienne = { 0, 0, 1 };

// --- Liaison entre le module et l'essai

static Liaison *ici, *la_bas;

typedef struct {
    uint16_t type;
    uint32_t longueur;
    uint8_t contenu[TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET];
} Message;

#define NB_MESSAGES 64
static Message arrives[NB_MESSAGES];
static LONG nb_arrives, nb_lus;
static HANDLE arrivee;

static DWORD WINAPI attendre_ici(LPVOID parametre)
{
    char adresse[64];
    (void)parametre;
    ici = guetter_liaison(PORT_ESSAI, 10000, NULL, adresse, sizeof adresse);
    return 0;
}

// Le fil de réception du partage
static DWORD WINAPI recevoir_ici(LPVOID parametre)
{
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur;
    (void)parametre;
    while (recevoir_message(ici, &type, &contenu, &longueur))
        deposer_message_mise_a_jour(type, contenu, longueur);
    return 0;
}

static DWORD WINAPI recevoir_la_bas(LPVOID parametre)
{
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur;
    (void)parametre;
    while (recevoir_message(la_bas, &type, &contenu, &longueur)) {
        Message *m = &arrives[nb_arrives++ % NB_MESSAGES];
        m->type = type;
        m->longueur = longueur;
        if (longueur <= sizeof m->contenu)
            memcpy(m->contenu, contenu, longueur);
        ReleaseSemaphore(arrivee, 1, NULL);
    }
    return 0;
}

static const Message *message_recu(DWORD delai_ms)
{
    return WaitForSingleObject(arrivee, delai_ms) == WAIT_OBJECT_0 ? &arrives[nb_lus++ % NB_MESSAGES] : NULL;
}

static int recu_la_bas(uint16_t type)
{
    const Message *m = message_recu(DELAI_REPONSE_MS);
    return m && m->type == type;
}

static int rien_la_bas(void)
{
    return message_recu(DELAI_RIEN_MS) == NULL;
}

// Le module demande un morceau, à cette position
static int morceau_demande(uint32_t position)
{
    const Message *m = message_recu(DELAI_REPONSE_MS);
    uint32_t demandee, taille;
    return m && m->type == MESSAGE_DEMANDE_MORCEAU &&
           lire_demande_morceau(m->contenu, m->longueur, TAILLE_PAQUET, &demandee, &taille) && demandee == position;
}

static void envoyer_descriptif(void)
{
    VERIFIER(envoyer_message(la_bas, MESSAGE_DESCRIPTIF_PAQUET, signe, (uint32_t)taille_signe));
}

static void envoyer_morceau(uint32_t position)
{
    static uint8_t message[TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET];
    uint32_t taille = min(TAILLE_MORCEAU_PAQUET, TAILLE_PAQUET - position);
    ecrire_entete_morceau_paquet(position, message);
    memcpy(message + TAILLE_ENTETE_MORCEAU_PAQUET, paquet + position, taille);
    VERIFIER(envoyer_message(la_bas, MESSAGE_MORCEAU_PAQUET, message, TAILLE_ENTETE_MORCEAU_PAQUET + taille));
}

// --- Accord, installation et fichiers

static volatile LONG nb_installations;
static int installation_possible = 1;

static int installer(const WCHAR *chemin)
{
    static uint8_t lus[TAILLE_PAQUET + 1];
    FILE *f = NULL;
    VERIFIER(_wfopen_s(&f, chemin, L"rb") == 0 && f);
    if (f) {
        VERIFIER(fread(lus, 1, sizeof lus, f) == TAILLE_PAQUET && memcmp(lus, paquet, TAILLE_PAQUET) == 0);
        fclose(f);
    }
    InterlockedIncrement(&nb_installations);
    return installation_possible;
}

static SuiviMiseAJour suivi(void)
{
    SuiviMiseAJour s;
    lire_le_suivi(&s);
    return s;
}

static int etape(EtapeMiseAJour attendue)
{
    for (int k = 0; k < DELAI_REPONSE_MS / 10 && suivi().etape != (uint32_t)attendue; k++)
        Sleep(10);
    return suivi().etape == (uint32_t)attendue;
}

static void ecrire_fichier(const WCHAR *chemin, const uint8_t *octets, size_t taille)
{
    FILE *f = NULL;
    VERIFIER(_wfopen_s(&f, chemin, L"wb") == 0 && f && fwrite(octets, 1, taille, f) == taille);
    if (f)
        fclose(f);
}

static void signer_version(const FichePoste *version)
{
    DescriptifPaquet d = { .fiche = *version, .protocole = 60, .systeme_minimal = { 10, 0, 19041 } };
    uint8_t descriptif[TAILLE_MAX_DESCRIPTIF];
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\a_signer", dossier);
    ecrire_fichier(chemin, paquet, sizeof paquet);
    HANDLE fichier = CreateFileW(chemin, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    VERIFIER(calculer_empreinte(lire_paquet_ouvert, fichier, &d.taille, d.empreinte));
    CloseHandle(fichier);
    taille_signe = signer_descriptif(&cles, descriptif, ecrire_descriptif(&d, descriptif), signe);
    VERIFIER(taille_signe > 0);
}

// Arrête la session et oublie tout, paquet reçu compris s'il n'est pas à garder
static void finir_session(int garder_le_paquet)
{
    ULONGLONG debut = GetTickCount64();
    arreter_mise_a_jour_en_session();
    VERIFIER(GetTickCount64() - debut < 1000);
    if (!garder_le_paquet)
        effacer_paquet_recu(dossier);
    abandonner_la_mise_a_jour("fin d'un cas");
    oublier_refus_et_resultats(dossier);
    retirer_la_proposition();
    while (message_recu(0))
        ;
}

// --- Ce poste est le plus ancien

static void recevoir_avec_une_coupure(void)
{
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, NULL);
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE) && rien_la_bas());
    // Un refus que personne n'a demandé ne compte pas
    uint8_t refus = REFUS_PAS_DE_PAQUET;
    VERIFIER(envoyer_message(la_bas, MESSAGE_REFUS_PAQUET, &refus, 1) && rien_la_bas());

    repondre_a_la_proposition(&recente, 1);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    envoyer_descriptif();
    VERIFIER(morceau_demande(0));
    envoyer_morceau(0);
    VERIFIER(morceau_demande(TAILLE_MORCEAU_PAQUET));

    // Rien pendant la coupure ; ensuite tout reprend après le premier morceau, sans nouvelle question
    suspendre_mise_a_jour_en_session();
    VERIFIER(rien_la_bas());
    reprendre_mise_a_jour_en_session();
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    envoyer_descriptif();
    VERIFIER(morceau_demande(TAILLE_MORCEAU_PAQUET));
    envoyer_morceau(TAILLE_MORCEAU_PAQUET);
    VERIFIER(morceau_demande(2 * TAILLE_MORCEAU_PAQUET) && nb_installations == 0);
    envoyer_morceau(2 * TAILLE_MORCEAU_PAQUET);
    VERIFIER(etape(MISE_A_JOUR_INSTALLEE) && rien_la_bas() && nb_installations == 1);
    finir_session(1);
}

// Le paquet, déjà reçu, est seulement vérifié de nouveau ; mais personne ne l'installe
static void recevoir_sans_installateur(void)
{
    installation_possible = 0;
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, NULL);
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE));
    repondre_a_la_proposition(&recente, 1);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    envoyer_descriptif();
    VERIFIER(etape(MISE_A_JOUR_ECARTEE) && nb_installations == 2 && suivi().a_montrer &&
             strstr(suivi().resultat.raison, "ne répond pas"));
    installation_possible = 1;
    finir_session(0);
}

static void refuser(void)
{
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, NULL);
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE));
    repondre_a_la_proposition(&recente, 1);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    uint8_t refus = REFUS_PAS_DE_PAQUET;
    VERIFIER(envoyer_message(la_bas, MESSAGE_REFUS_PAQUET, &refus, 1));
    VERIFIER(etape(MISE_A_JOUR_ECARTEE) && rien_la_bas() &&
             strcmp(suivi().resultat.raison, texte_refus(REFUS_PAS_DE_PAQUET)) == 0);
    // Accepter de nouveau est permis
    repondre_a_la_proposition(&recente, 1);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    finir_session(0);
}

// L'accord donné pendant une coupure attend son retour ; retiré entre-temps, il est à redemander
static void s_absenter(void)
{
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, NULL);
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE));
    suspendre_mise_a_jour_en_session();
    repondre_a_la_proposition(&recente, 1);
    VERIFIER(etape(MISE_A_JOUR_ACCEPTEE) && rien_la_bas());
    retirer_la_proposition();
    reprendre_mise_a_jour_en_session();
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE) && rien_la_bas());

    suspendre_mise_a_jour_en_session();
    repondre_a_la_proposition(&recente, 1);
    reprendre_mise_a_jour_en_session();
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    finir_session(0);
}

// Un échange qui échoue sans rien recevoir n'est pas retenté sans cesse, sauf si la liaison est neuve
static void echouer_sans_progres(void)
{
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, NULL);
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE));
    repondre_a_la_proposition(&recente, 1);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    envoyer_morceau(0);
    VERIFIER(rien_la_bas() && etape(MISE_A_JOUR_ACCEPTEE));
    suspendre_mise_a_jour_en_session();
    reprendre_mise_a_jour_en_session();
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    // Une coupure si brève que l'échange ne la voit pas : la réponse attendue est perdue quand même
    suspendre_mise_a_jour_en_session();
    reprendre_mise_a_jour_en_session();
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    // L'échange attend une réponse : l'arrêt ne l'attend pas, et rien ne reste proposé
    arreter_mise_a_jour_en_session();
    VERIFIER(suivi().etape == MISE_A_JOUR_AUCUNE);
    finir_session(0);
}

// --- Accord automatique

static volatile LONG reglage_voulu, inactivite_ici_ms;

static int lire_reglage(void)
{
    return reglage_voulu;
}

static DWORD inactivite_ici(void)
{
    return (DWORD)inactivite_ici_ms;
}

// Cinq minutes ramenées à une seconde ; une annonce de l'autre poste vaut 250 ms
static const AccordAutomatique AUTOMATIQUE = { lire_reglage, inactivite_ici, 1000, 100 };

static void annoncer(uint32_t inactivite_ms)
{
    uint8_t message[TAILLE_INACTIVITE];
    ecrire_inactivite(inactivite_ms, message);
    VERIFIER(envoyer_message(la_bas, MESSAGE_INACTIVITE, message, sizeof message));
}

// Rien n'est demandé pendant que l'autre poste répète son annonce
static int rien_malgre(uint32_t inactivite_ms)
{
    for (int k = 0; k < 6; k++) {
        annoncer(inactivite_ms);
        if (message_recu(80))
            return 0;
    }
    return suivi().etape == MISE_A_JOUR_PROPOSEE;
}

static void accepter_automatiquement(void)
{
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, &AUTOMATIQUE);
    // Il faut les deux postes inactifs, le réglage, et une annonce récente
    reglage_voulu = 1;
    inactivite_ici_ms = 5000;
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE) && rien_la_bas());
    VERIFIER(rien_malgre(999));
    inactivite_ici_ms = 999;
    VERIFIER(rien_malgre(5000));
    reglage_voulu = 0;
    inactivite_ici_ms = 5000;
    VERIFIER(rien_malgre(5000));
    Sleep(400);
    reglage_voulu = 1;
    VERIFIER(rien_la_bas());
    // L'annonce faite avant une coupure ne compte plus après elle
    inactivite_ici_ms = 0;
    annoncer(5000);
    Sleep(30);
    suspendre_mise_a_jour_en_session();
    inactivite_ici_ms = 5000;
    reprendre_mise_a_jour_en_session();
    VERIFIER(rien_la_bas());

    annoncer(1000);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET) && suivi().etape == MISE_A_JOUR_ACCEPTEE);
    // Reçue jusqu'au bout, même si quelqu'un revient entre-temps
    inactivite_ici_ms = 0;
    LONG avant = nb_installations;
    envoyer_descriptif();
    for (uint32_t position = 0; position < TAILLE_PAQUET; position += TAILLE_MORCEAU_PAQUET) {
        VERIFIER(morceau_demande(position));
        envoyer_morceau(position);
    }
    VERIFIER(etape(MISE_A_JOUR_INSTALLEE) && nb_installations == avant + 1);
    finir_session(0);

    // Refusé par l'autre poste : la raison est montrée, et rien n'est retenté sans l'utilisateur
    inactivite_ici_ms = 5000;
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, &AUTOMATIQUE);
    annoncer(5000);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    uint8_t refus = REFUS_PAS_DE_PAQUET;
    VERIFIER(envoyer_message(la_bas, MESSAGE_REFUS_PAQUET, &refus, 1));
    VERIFIER(etape(MISE_A_JOUR_ECARTEE) && suivi().a_montrer);
    annoncer(5000);
    VERIFIER(rien_la_bas() && suivi().etape == MISE_A_JOUR_ECARTEE);
    finir_session(0);

    // Coupée en route : elle attend de nouveau que les deux postes soient inactifs
    demarrer_mise_a_jour_en_session(ici, &local, &recente, installer, &AUTOMATIQUE);
    annoncer(5000);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    inactivite_ici_ms = 0;
    suspendre_mise_a_jour_en_session();
    reprendre_mise_a_jour_en_session();
    VERIFIER(etape(MISE_A_JOUR_PROPOSEE) && rien_malgre(5000));
    inactivite_ici_ms = 5000;
    annoncer(5000);
    VERIFIER(recu_la_bas(MESSAGE_DEMANDE_PAQUET));
    finir_session(0);
}

// --- Ce poste est le plus récent

static void annoncer_son_inactivite(void)
{
    inactivite_ici_ms = 4321;
    demarrer_mise_a_jour_en_session(ici, &local, &ancienne, installer, &AUTOMATIQUE);
    for (int k = 0; k < 3; k++) {
        const Message *m = message_recu(DELAI_REPONSE_MS);
        uint32_t lue = 0;
        VERIFIER(m && m->type == MESSAGE_INACTIVITE && lire_inactivite(m->contenu, m->longueur, &lue) && lue == 4321);
    }
    suspendre_mise_a_jour_en_session();
    while (message_recu(50))
        ;
    VERIFIER(rien_la_bas());
    finir_session(0);
}

static void fournir(void)
{
    WCHAR chemin[MAX_PATH], descriptif[MAX_PATH], ecarte[MAX_PATH];
    uint8_t demande[TAILLE_DEMANDE_PAQUET], suite[TAILLE_DEMANDE_MORCEAU];
    swprintf(chemin, MAX_PATH, L"%ls\\paquets", dossier);
    VERIFIER(CreateDirectoryW(chemin, NULL));
    swprintf(chemin, MAX_PATH, L"%ls\\paquets\\windows-%ls.paquet", dossier,
             ancienne.processeur == PROCESSEUR_X64 ? L"x64" : L"arm64");
    swprintf(descriptif, MAX_PATH, L"%ls.descriptif", chemin);
    swprintf(ecarte, MAX_PATH, L"%ls.ecarte", chemin);
    ecrire_fichier(chemin, paquet, sizeof paquet);
    ecrire_fichier(descriptif, signe, taille_signe);

    demarrer_mise_a_jour_en_session(ici, &local, &ancienne, installer, NULL);
    VERIFIER(etape(MISE_A_JOUR_FOURNIE) && rien_la_bas());
    ecrire_demande_paquet(ancienne.systeme, ancienne.processeur, demande);
    VERIFIER(envoyer_message(la_bas, MESSAGE_DEMANDE_PAQUET, demande, sizeof demande));
    const Message *m = message_recu(DELAI_REPONSE_MS);
    VERIFIER(m && m->type == MESSAGE_DESCRIPTIF_PAQUET && m->longueur == taille_signe &&
             memcmp(m->contenu, signe, taille_signe) == 0);
    ecrire_demande_morceau(2 * TAILLE_MORCEAU_PAQUET, TAILLE_MORCEAU_PAQUET, suite);
    VERIFIER(envoyer_message(la_bas, MESSAGE_DEMANDE_MORCEAU, suite, sizeof suite));
    m = message_recu(DELAI_REPONSE_MS);
    VERIFIER(m && m->type == MESSAGE_MORCEAU_PAQUET && m->longueur == TAILLE_ENTETE_MORCEAU_PAQUET + 1234 &&
             memcmp(m->contenu + TAILLE_ENTETE_MORCEAU_PAQUET, paquet + 2 * TAILLE_MORCEAU_PAQUET, 1234) == 0);

    // Le paquet est tenu ouvert pendant l'échange, et rendu dès la coupure
    VERIFIER(!MoveFileExW(chemin, ecarte, 0));
    suspendre_mise_a_jour_en_session();
    int rendu = 0;
    for (int k = 0; k < 100 && !(rendu = MoveFileExW(chemin, ecarte, 0)); k++)
        Sleep(10);
    VERIFIER(rendu);
    reprendre_mise_a_jour_en_session();
    VERIFIER(etape(MISE_A_JOUR_AUCUNE) && MoveFileExW(ecarte, chemin, 0));

    // Trop de demandes à la fois, ou un message trop grand : les premières sont servies, le reste ignoré
    static const uint8_t enorme[8 * TAILLE_MORCEAU_PAQUET] = { 0 };
    deposer_message_mise_a_jour(MESSAGE_DEMANDE_PAQUET, enorme, sizeof enorme);
    VERIFIER(rien_la_bas());
    // Pendant une coupure, personne ne les prend : le compte est sûr
    suspendre_mise_a_jour_en_session();
    for (int k = 0; k < 50; k++)
        deposer_message_mise_a_jour(MESSAGE_DEMANDE_PAQUET, demande, sizeof demande);
    reprendre_mise_a_jour_en_session();
    int servies = 0;
    while (servies < 50 && (m = message_recu(DELAI_RIEN_MS)) != NULL && m->type == MESSAGE_DESCRIPTIF_PAQUET)
        servies++;
    VERIFIER(servies >= 1 && servies < 10);
    finir_session(0);
    DeleteFileW(chemin);
    DeleteFileW(descriptif);
    swprintf(chemin, MAX_PATH, L"%ls\\paquets", dossier);
    VERIFIER(RemoveDirectoryW(chemin));
}

// --- Rien à faire

static void ne_rien_demarrer(void)
{
    const FichePoste meme = fiche_de_ce_programme();
    FichePoste sans_echange = recente;
    EchangeLocal sans_cle = local, sans_dossier = local;
    static const ClePublique place_libre = { { 0 } };
    sans_echange.echange_mise_a_jour = 0;
    sans_cle.cles = &place_libre;
    sans_dossier.dossier = NULL;
    const struct {
        const EchangeLocal *local;
        const FichePoste *autre;
    } cas[] = { { &local, &meme }, { &local, &sans_echange }, { &sans_cle, &recente }, { &sans_dossier, &recente } };
    for (int k = 0; k < 4; k++) {
        uint8_t refus = REFUS_PAS_DE_PAQUET;
        demarrer_mise_a_jour_en_session(ici, cas[k].local, cas[k].autre, installer, NULL);
        deposer_message_mise_a_jour(MESSAGE_REFUS_PAQUET, &refus, 1);
        suspendre_mise_a_jour_en_session();
        reprendre_mise_a_jour_en_session();
        VERIFIER(rien_la_bas() && suivi().etape == MISE_A_JOUR_AUCUNE);
        finir_session(0);
    }
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, NULL, _IONBF, 0);
    WCHAR temporaire[MAX_PATH], recu[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    swprintf(dossier, MAX_PATH, L"%lsessai_en_session_%lu", temporaire, GetCurrentProcessId());
    VERIFIER(CreateDirectoryW(dossier, NULL));
    suivre_les_mises_a_jour(dossier);

    uint8_t alea[TAILLE_ALEA_CLE] = { 9 }, fichier[TAILLE_FICHIER_CLE];
    ClePublique publique;
    VERIFIER(creer_cle_privee(alea, "clé d'essai", (CoutMotDePasse){ 8, 1 }, fichier, &publique));
    VERIFIER(ouvrir_cle_privee(fichier, sizeof fichier, "clé d'essai", &cles) == CLE_OUVERTE);
    local = (EchangeLocal){ .dossier = dossier, .cles = &cles.publique, .nb_cles = 1 };
    const FichePoste programme = fiche_de_ce_programme();
    recente.systeme = ancienne.systeme = programme.systeme;
    recente.processeur = ancienne.processeur = programme.processeur;
    recente.echange_mise_a_jour = ancienne.echange_mise_a_jour = 1;
    for (size_t k = 0; k < sizeof paquet; k++)
        paquet[k] = (uint8_t)(k * 7 + k / 251);
    signer_version(&recente);

    arrivee = CreateSemaphoreW(NULL, 0, NB_MESSAGES, NULL);
    VERIFIER(demarrer_reseau());
    ecouter_ce_poste_seulement();
    HANDLE attente = CreateThread(NULL, 0, attendre_ici, NULL, 0, NULL);
    // Écoute pas encore prête : Windows retente au bout de 500 ms.
    // Une patience égale abandonnerait au moment où l'écoute accepte, et elle ne sert qu'une fois.
    for (int k = 0; k < 5 && !la_bas; k++)
        la_bas = tenter_liaison("127.0.0.1", PORT_ESSAI, 2000);
    WaitForSingleObject(attente, INFINITE);
    CloseHandle(attente);
    VERIFIER(ici && la_bas);
    if (ici && la_bas) {
        HANDLE fils[2] = { CreateThread(NULL, 0, recevoir_ici, NULL, 0, NULL),
                           CreateThread(NULL, 0, recevoir_la_bas, NULL, 0, NULL) };
        recevoir_avec_une_coupure();
        recevoir_sans_installateur();
        refuser();
        s_absenter();
        echouer_sans_progres();
        accepter_automatiquement();
        annoncer_son_inactivite();
        ne_rien_demarrer();
        fournir();
        couper_liaison(ici);
        couper_liaison(la_bas);
        VERIFIER(WaitForMultipleObjects(2, fils, TRUE, 5000) == WAIT_OBJECT_0);
        fermer_liaison(ici);
        fermer_liaison(la_bas);
    }
    swprintf(recu, MAX_PATH, L"%ls\\recu", dossier);
    RemoveDirectoryW(recu);
    VERIFIER(RemoveDirectoryW(dossier));
    effacer_cles(&cles);
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
