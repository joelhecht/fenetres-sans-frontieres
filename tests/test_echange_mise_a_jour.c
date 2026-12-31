// Tests de l'échange d'un paquet de mise à jour : formes des messages, bornes des demandes, et réception morceau par
// morceau, depuis le début ou à la reprise. Les clés sont propres à l'essai.
#include "cle_privee.h"
#include "echange_mise_a_jour.h"

#include <stdio.h>
#include <string.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

// Trois morceaux entiers et un bout
#define TAILLE_PAQUET (3 * TAILLE_MORCEAU_PAQUET + 1234)
static uint8_t paquet[TAILLE_PAQUET];
static ClesSignature cles;

static int lire_tout(void *contexte, uint8_t *tampon, int taille)
{
    uint32_t *lus = contexte, reste = TAILLE_PAQUET - *lus;
    uint32_t bout = (uint32_t)taille < reste ? (uint32_t)taille : reste;
    memcpy(tampon, paquet + *lus, bout);
    *lus += bout;
    return (int)bout;
}

static size_t signer_version(uint16_t mineure, uint8_t systeme, uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE])
{
    DescriptifPaquet d = { { 0, mineure, 0, systeme, PROCESSEUR_X64, 1 }, 60, { 10, 0, 19041 } };
    uint32_t lus = 0;
    uint8_t descriptif[TAILLE_MAX_DESCRIPTIF];
    VERIFIER(calculer_empreinte(lire_tout, &lus, &d.taille, d.empreinte));
    return signer_descriptif(&cles, descriptif, ecrire_descriptif(&d, descriptif), signe);
}

static ReceptionPaquet nouvelle_reception(uint16_t mineure_acceptee)
{
    return (ReceptionPaquet){ .ici = { 0, 9, 0, SYSTEME_WINDOWS, PROCESSEUR_X64, 1 },
                              .systeme_ici = { 10, 0, 26300 },
                              .acceptee = { 0, mineure_acceptee, 0, SYSTEME_WINDOWS },
                              .cles = &cles.publique,
                              .nb_cles = 1 };
}

static void tester_demandes(void)
{
    uint8_t message[TAILLE_DEMANDE_MORCEAU + 3] = { 0 }, systeme, processeur;
    ecrire_demande_paquet(SYSTEME_LINUX, PROCESSEUR_ARM64, message);
    VERIFIER(lire_demande_paquet(message, TAILLE_DEMANDE_PAQUET, &systeme, &processeur) && systeme == SYSTEME_LINUX &&
             processeur == PROCESSEUR_ARM64);
    // Champs ajoutés par une version ultérieure
    VERIFIER(lire_demande_paquet(message, TAILLE_DEMANDE_PAQUET + 3, &systeme, &processeur));
    VERIFIER(!lire_demande_paquet(message, 1, &systeme, &processeur) &&
             !lire_demande_paquet(message, 0, &systeme, &processeur));

    static const struct {
        uint32_t position, voulue, taille_paquet, attendue;  // attendue nulle : demande refusée
    } cas[] = {
        { 0, 1, 100000, 1 },
        { 0, TAILLE_MORCEAU_PAQUET, 100000, TAILLE_MORCEAU_PAQUET },
        { 0, UINT32_MAX, 100000, TAILLE_MORCEAU_PAQUET },
        { 99990, UINT32_MAX, 100000, 10 },
        { 99999, TAILLE_MORCEAU_PAQUET, 100000, 1 },
        { 0, 0, 100000, 0 },
        { 100000, 1, 100000, 0 },
        { UINT32_MAX, 1, 100000, 0 },
        { UINT32_MAX, UINT32_MAX, 100000, 0 },
        { 0, 1, 0, 0 },
    };
    for (int k = 0; k < (int)(sizeof cas / sizeof cas[0]); k++) {
        uint32_t position = 7, taille = 0;
        ecrire_demande_morceau(cas[k].position, cas[k].voulue, message);
        int admise = lire_demande_morceau(message, TAILLE_DEMANDE_MORCEAU, cas[k].taille_paquet, &position, &taille);
        VERIFIER(admise == (cas[k].attendue != 0) && taille == cas[k].attendue);
        VERIFIER(!admise || position == cas[k].position);
        VERIFIER(!lire_demande_morceau(message, TAILLE_DEMANDE_MORCEAU - 1, cas[k].taille_paquet, &position, &taille));
    }
}

static void tester_descriptif_recu(void)
{
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    ReceptionPaquet r = nouvelle_reception(10);
    VERIFIER(morceau_suivant(&r) == 0);
    size_t taille = signer_version(11, SYSTEME_WINDOWS, signe);
    VERIFIER(recevoir_descriptif(&r, signe, taille) == PAQUET_VERSION_NON_ACCEPTEE);
    // Rien n'est gardé d'un descriptif refusé, ni demandé après lui
    VERIFIER(morceau_suivant(&r) == 0 && r.descriptif.taille == 0);
    taille = signer_version(10, SYSTEME_LINUX, signe);
    VERIFIER(recevoir_descriptif(&r, signe, taille) == PAQUET_AUTRE_SYSTEME);
    VERIFIER(morceau_suivant(&r) == 0 && r.descriptif.taille == 0);
    taille = signer_version(8, SYSTEME_WINDOWS, signe);
    VERIFIER(recevoir_descriptif(&r, signe, taille) == PAQUET_PAS_PLUS_RECENT);
    VERIFIER(morceau_suivant(&r) == 0 && r.descriptif.taille == 0);
    taille = signer_version(10, SYSTEME_WINDOWS, signe);
    signe[80] ^= 1;
    VERIFIER(recevoir_descriptif(&r, signe, taille) == PAQUET_SIGNATURE_REFUSEE);
    VERIFIER(morceau_suivant(&r) == 0 && r.descriptif.taille == 0);
    signe[80] ^= 1;
    VERIFIER(recevoir_descriptif(&r, signe, taille) == PAQUET_ACCEPTE);
    VERIFIER(morceau_suivant(&r) == TAILLE_MORCEAU_PAQUET && r.descriptif.taille == TAILLE_PAQUET);
}

// Joue l'échange entier à partir d'une position ; renvoie le nombre de morceaux
static int recevoir_depuis(uint32_t position)
{
    static uint8_t message[TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET], copie[TAILLE_PAQUET];
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE], demande[TAILLE_DEMANDE_MORCEAU];
    ReceptionPaquet r = nouvelle_reception(10);
    size_t taille_signe = signer_version(10, SYSTEME_WINDOWS, signe);
    VERIFIER(recevoir_descriptif(&r, signe, taille_signe) == PAQUET_ACCEPTE);
    memset(copie, 0, sizeof copie);
    memcpy(copie, paquet, position);
    r.recus = position;
    int morceaux = 0;
    for (uint32_t voulue; (voulue = morceau_suivant(&r)) != 0; morceaux++) {
        uint32_t debut, n, recus;
        ecrire_demande_morceau(r.recus, voulue, demande);
        if (!lire_demande_morceau(demande, sizeof demande, TAILLE_PAQUET, &debut, &n) || morceaux > 10)
            break;
        ecrire_entete_morceau_paquet(debut, message);
        memcpy(message + TAILLE_ENTETE_MORCEAU_PAQUET, paquet + debut, n);
        const uint8_t *octets = recevoir_morceau(&r, message, TAILLE_ENTETE_MORCEAU_PAQUET + n, &recus);
        VERIFIER(octets && recus == n && r.recus == debut + n);
        if (!octets)
            break;
        memcpy(copie + debut, octets, recus);
    }
    VERIFIER(memcmp(copie, paquet, sizeof copie) == 0);
    // Rien de plus n'est accepté une fois le paquet entier
    uint32_t recus;
    VERIFIER(!recevoir_morceau(&r, message, sizeof message, &recus) && r.recus == TAILLE_PAQUET);
    return morceaux;
}

static void tester_morceaux_refuses(void)
{
    static uint8_t message[TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET + 1];
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    const size_t entier = TAILLE_ENTETE_MORCEAU_PAQUET + TAILLE_MORCEAU_PAQUET;
    uint32_t taille;
    ReceptionPaquet r = nouvelle_reception(10);
    // Avant tout descriptif
    VERIFIER(!recevoir_morceau(&r, message, entier, &taille) && !recevoir_morceau(&r, message, 4, &taille));
    size_t taille_signe = signer_version(10, SYSTEME_WINDOWS, signe);
    VERIFIER(recevoir_descriptif(&r, signe, taille_signe) == PAQUET_ACCEPTE);
    VERIFIER(!recevoir_morceau(&r, message, entier - 1, &taille) &&
             !recevoir_morceau(&r, message, entier + 1, &taille));
    VERIFIER(!recevoir_morceau(&r, message, 4, &taille) && !recevoir_morceau(&r, message, 3, &taille) &&
             !recevoir_morceau(&r, message, 0, &taille));
    ecrire_entete_morceau_paquet(1, message);
    VERIFIER(!recevoir_morceau(&r, message, entier, &taille));
    ecrire_entete_morceau_paquet(TAILLE_MORCEAU_PAQUET, message);
    VERIFIER(!recevoir_morceau(&r, message, entier, &taille) && r.recus == 0);
    ecrire_entete_morceau_paquet(0, message);
    VERIFIER(recevoir_morceau(&r, message, entier, &taille) == message + TAILLE_ENTETE_MORCEAU_PAQUET);
    // Le même une seconde fois
    VERIFIER(!recevoir_morceau(&r, message, entier, &taille) && r.recus == TAILLE_MORCEAU_PAQUET);
}

int main(void)
{
    uint8_t alea[TAILLE_ALEA_CLE] = { 5 }, fichier[TAILLE_FICHIER_CLE];
    ClePublique publique;
    VERIFIER(creer_cle_privee(alea, "clé d'essai", (CoutMotDePasse){ 8, 1 }, fichier, &publique));
    VERIFIER(ouvrir_cle_privee(fichier, sizeof fichier, "clé d'essai", &cles) == CLE_OUVERTE);
    for (size_t k = 0; k < sizeof paquet; k++)
        paquet[k] = (uint8_t)(k * 7 + k / 251);
    tester_demandes();
    tester_descriptif_recu();
    VERIFIER(recevoir_depuis(0) == 4);
    VERIFIER(recevoir_depuis(TAILLE_MORCEAU_PAQUET) == 3);
    VERIFIER(recevoir_depuis(5) == 4);
    VERIFIER(recevoir_depuis(TAILLE_PAQUET - 1) == 1);
    VERIFIER(recevoir_depuis(TAILLE_PAQUET) == 0);
    tester_morceaux_refuses();
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
