// Tests des paquets de mise à jour signés : un paquet authentique et plus récent est accepté ;
// modifié, tronqué, signé par une autre clé ou pas plus récent, il est refusé.
// Les clés sont propres à l'essai : tout le monde peut les connaître.
#include "cle_privee.h"
#include "monocypher.h"
#include "paquet_signe.h"

#include <stdio.h>
#include <stdlib.h>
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

// Coût réduit : le calcul doit rester court
static const CoutMotDePasse COUT_ESSAI = { 8, 1 };
static const char MOT_DE_PASSE[] = "une phrase d'été, pour l'essai";

static const FichePoste ICI = { 0, 9, 0, SYSTEME_WINDOWS, PROCESSEUR_X64, 1 };
static const VersionSysteme SYSTEME_ICI = { 10, 0, 26300 };

// Paquet gardé en mémoire, lu par petits bouts
typedef struct {
    const uint8_t *octets;
    size_t taille, lus;
    size_t panne;  // place où la lecture échoue, 0 : jamais
} PaquetMemoire;

static int lire_memoire(void *contexte, uint8_t *tampon, int taille)
{
    PaquetMemoire *p = contexte;
    if (p->panne && p->lus >= p->panne)
        return -1;
    size_t reste = p->taille - p->lus, bout = taille < 1000 ? (size_t)taille : 1000;
    if (bout > reste)
        bout = reste;
    memcpy(tampon, p->octets + p->lus, bout);
    p->lus += bout;
    return (int)bout;
}

// Paquet bien plus grand que la borne de taille
static int lire_paquet_enorme(void *contexte, uint8_t *tampon, int taille)
{
    uint64_t *lus = contexte;
    if (*lus >= 2ull * TAILLE_MAX_PAQUET)
        return 0;
    *lus += (uint64_t)taille;
    memset(tampon, 0, (size_t)taille);
    return taille;
}

static uint8_t paquet[5000];

static ClesSignature cles_essai(uint8_t numero)
{
    uint8_t alea[TAILLE_ALEA_CLE], fichier[TAILLE_FICHIER_CLE];
    memset(alea, numero, sizeof alea);
    ClePublique publique;
    ClesSignature cles;
    VERIFIER(creer_cle_privee(alea, MOT_DE_PASSE, COUT_ESSAI, fichier, &publique));
    VERIFIER(ouvrir_cle_privee(fichier, sizeof fichier, MOT_DE_PASSE, &cles) == CLE_OUVERTE);
    VERIFIER(memcmp(&publique, &cles.publique, sizeof publique) == 0);
    return cles;
}

static DescriptifPaquet descriptif_essai(uint16_t majeure, uint16_t mineure, uint16_t correctif)
{
    DescriptifPaquet d = { { majeure, mineure, correctif, SYSTEME_WINDOWS, PROCESSEUR_X64, 1 }, 60, { 10, 0, 19041 } };
    strcpy_s(d.arguments, sizeof d.arguments, "/silencieux /dossier=\"Fenêtres sans frontières\"");
    PaquetMemoire memoire = { paquet, sizeof paquet };
    VERIFIER(calculer_empreinte(lire_memoire, &memoire, &d.taille, d.empreinte) && d.taille == sizeof paquet);
    return d;
}

static size_t signer(const DescriptifPaquet *d, const ClesSignature *cles, uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE])
{
    uint8_t descriptif[TAILLE_MAX_DESCRIPTIF];
    size_t taille = ecrire_descriptif(d, descriptif);
    VERIFIER(taille > 0);
    return signer_descriptif(cles, descriptif, taille, signe);
}

static VerdictPaquet contenu(const DescriptifPaquet *d, const uint8_t *octets, size_t taille, size_t panne)
{
    PaquetMemoire memoire = { octets, taille, 0, panne };
    return verifier_contenu(d, lire_memoire, &memoire);
}

static void tester_paquet_authentique(void)
{
    ClesSignature service = cles_essai(1), secours = cles_essai(2);
    const ClePublique cles[2] = { service.publique, secours.publique };
    DescriptifPaquet d = descriptif_essai(0, 10, 0), lu;
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    size_t taille = signer(&d, &service, signe);
    VERIFIER(lire_descriptif_signe(signe, taille, cles, 2, &lu) == PAQUET_ACCEPTE);
    VERIFIER(comparer_versions(&lu.fiche, &d.fiche) == 0 && lu.fiche.systeme == SYSTEME_WINDOWS &&
             lu.fiche.processeur == PROCESSEUR_X64 && lu.fiche.echange_mise_a_jour == 1 && lu.protocole == 60);
    VERIFIER(lu.systeme_minimal.majeure == 10 && lu.systeme_minimal.mineure == 0 &&
             lu.systeme_minimal.construction == 19041);
    VERIFIER(lu.taille == d.taille && memcmp(lu.empreinte, d.empreinte, TAILLE_EMPREINTE) == 0 &&
             strcmp(lu.arguments, d.arguments) == 0);
    VERIFIER(juger_descriptif(&lu, &ICI, &SYSTEME_ICI) == PAQUET_ACCEPTE);
    VERIFIER(contenu(&lu, paquet, sizeof paquet, 0) == PAQUET_ACCEPTE);

    // La clé de secours vaut celle en service
    taille = signer(&d, &secours, signe);
    VERIFIER(lire_descriptif_signe(signe, taille, cles, 2, &lu) == PAQUET_ACCEPTE);
    VERIFIER(lire_descriptif_signe(signe, taille, cles, 1, &lu) == PAQUET_SIGNATURE_REFUSEE);
}

static void tester_descriptif_modifie(void)
{
    ClesSignature cles = cles_essai(1);
    DescriptifPaquet d = descriptif_essai(0, 10, 0), lu;
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE + 1] = { 0 };
    size_t taille = signer(&d, &cles, signe);
    // Chaque bit compte, signature comprise
    int refuses = 0;
    for (size_t bit = 0; bit < 8 * taille; bit++) {
        signe[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        refuses += lire_descriptif_signe(signe, taille, &cles.publique, 1, &lu) == PAQUET_SIGNATURE_REFUSEE;
        VERIFIER(!fiche_connue(&lu.fiche) && !lu.taille);
        signe[bit / 8] ^= (uint8_t)(1 << (bit % 8));
    }
    VERIFIER(refuses == (int)(8 * taille));
    // Tronqué à chaque longueur, ou allongé
    refuses = 0;
    for (size_t coupe = 0; coupe < taille; coupe++)
        refuses += lire_descriptif_signe(signe, coupe, &cles.publique, 1, &lu) == PAQUET_SIGNATURE_REFUSEE;
    VERIFIER(refuses == (int)taille);
    VERIFIER(lire_descriptif_signe(signe, taille + 1, &cles.publique, 1, &lu) == PAQUET_SIGNATURE_REFUSEE);
    VERIFIER(lire_descriptif_signe(signe, sizeof signe, &cles.publique, 1, &lu) == PAQUET_SIGNATURE_REFUSEE);
    VERIFIER(lire_descriptif_signe(signe, taille, &cles.publique, 1, &lu) == PAQUET_ACCEPTE);
}

static void tester_autre_cle(void)
{
    ClesSignature projet = cles_essai(1), autre = cles_essai(3);
    DescriptifPaquet d = descriptif_essai(0, 10, 0), lu;
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    size_t taille = signer(&d, &autre, signe);
    VERIFIER(lire_descriptif_signe(signe, taille, &projet.publique, 1, &lu) == PAQUET_SIGNATURE_REFUSEE);
    VERIFIER(lire_descriptif_signe(signe, taille, &projet.publique, 0, &lu) == PAQUET_SIGNATURE_REFUSEE);
    // Signature de la bonne clé, mais faite pour un autre usage : sans l'étiquette de l'échange
    const uint8_t *seul = signe + TAILLE_SIGNATURE;
    crypto_eddsa_sign(signe, projet.secrete, seul, taille - TAILLE_SIGNATURE);
    VERIFIER(crypto_eddsa_check(signe, projet.publique.octets, seul, taille - TAILLE_SIGNATURE) == 0);
    VERIFIER(lire_descriptif_signe(signe, taille, &projet.publique, 1, &lu) == PAQUET_SIGNATURE_REFUSEE);
}

// Une clé publique à zéro est un point de la courbe pour lequel n'importe qui fabrique une signature, sans clé privée
static void tester_place_libre(void)
{
    const ClePublique libres[2] = { 0 };
    DescriptifPaquet d = descriptif_essai(0, 10, 0), lu;
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE] = { 1 }, message[TAILLE_MAX_MESSAGE_A_SIGNER];
    size_t taille = ecrire_descriptif(&d, signe + TAILLE_SIGNATURE);
    size_t taille_message = ecrire_message_a_signer(signe + TAILLE_SIGNATURE, taille, message);
    VERIFIER(crypto_eddsa_check(signe, libres[0].octets, message, taille_message) == 0);
    VERIFIER(lire_descriptif_signe(signe, TAILLE_SIGNATURE + taille, libres, 2, &lu) == PAQUET_SIGNATURE_REFUSEE);
}

static void tester_cles_du_projet(void)
{
    // Les clés d'essai, connues de tous, ne doivent jamais être celles du projet
    ClesSignature essais[3] = { cles_essai(1), cles_essai(2), cles_essai(3) };
    DescriptifPaquet d = descriptif_essai(0, 10, 0), lu;
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    for (int k = 0; k < 3; k++) {
        size_t taille = signer(&d, &essais[k], signe);
        VERIFIER(lire_descriptif_signe(signe, taille, CLES_DU_PROJET, NB_CLES_DU_PROJET, &lu) ==
                 PAQUET_SIGNATURE_REFUSEE);
    }
}

static void tester_jugement(void)
{
    static const struct {
        uint16_t majeure, mineure, correctif;
        VerdictPaquet attendu;
    } cas[] = {
        { 0, 9, 1, PAQUET_ACCEPTE },         { 0, 10, 0, PAQUET_ACCEPTE },        { 1, 0, 0, PAQUET_ACCEPTE },
        { 0, 9, 0, PAQUET_PAS_PLUS_RECENT }, { 0, 8, 9, PAQUET_PAS_PLUS_RECENT }, { 0, 0, 1, PAQUET_PAS_PLUS_RECENT },
    };
    for (int k = 0; k < (int)(sizeof cas / sizeof cas[0]); k++) {
        DescriptifPaquet d = descriptif_essai(cas[k].majeure, cas[k].mineure, cas[k].correctif);
        VERIFIER(juger_descriptif(&d, &ICI, &SYSTEME_ICI) == cas[k].attendu);
    }

    DescriptifPaquet d = descriptif_essai(0, 10, 0);
    d.fiche.systeme = SYSTEME_LINUX;
    VERIFIER(juger_descriptif(&d, &ICI, &SYSTEME_ICI) == PAQUET_AUTRE_SYSTEME);
    d = descriptif_essai(0, 10, 0);
    d.fiche.processeur = PROCESSEUR_ARM64;
    VERIFIER(juger_descriptif(&d, &ICI, &SYSTEME_ICI) == PAQUET_AUTRE_SYSTEME);

    static const struct {
        VersionSysteme minimal;
        VerdictPaquet attendu;
    } systemes[] = {
        { { 10, 0, 26300 }, PAQUET_ACCEPTE },          { { 6, 3, 65000 }, PAQUET_ACCEPTE },
        { { 10, 0, 26301 }, PAQUET_SYSTEME_TROP_ANCIEN }, { { 10, 1, 0 }, PAQUET_SYSTEME_TROP_ANCIEN },
        { { 11, 0, 0 }, PAQUET_SYSTEME_TROP_ANCIEN },
    };
    for (int k = 0; k < (int)(sizeof systemes / sizeof systemes[0]); k++) {
        d = descriptif_essai(0, 10, 0);
        d.systeme_minimal = systemes[k].minimal;
        VERIFIER(juger_descriptif(&d, &ICI, &SYSTEME_ICI) == systemes[k].attendu);
    }
}

static void tester_contenu(void)
{
    DescriptifPaquet d = descriptif_essai(0, 10, 0);
    static uint8_t copie[sizeof paquet + 1];
    memcpy(copie, paquet, sizeof paquet);
    const size_t places[] = { 0, 1, 2500, sizeof paquet - 1 };
    for (int k = 0; k < 4; k++) {
        copie[places[k]] ^= 1;
        VERIFIER(contenu(&d, copie, sizeof paquet, 0) == PAQUET_ABIME);
        copie[places[k]] ^= 1;
    }
    VERIFIER(contenu(&d, copie, sizeof paquet, 0) == PAQUET_ACCEPTE);
    VERIFIER(contenu(&d, copie, sizeof paquet - 1, 0) == PAQUET_ABIME);
    VERIFIER(contenu(&d, copie, sizeof paquet + 1, 0) == PAQUET_ABIME);
    VERIFIER(contenu(&d, copie, 0, 0) == PAQUET_ABIME);
    VERIFIER(contenu(&d, copie, sizeof paquet, 3000) == PAQUET_ABIME);
    // Même empreinte, autre taille annoncée
    d.taille--;
    VERIFIER(contenu(&d, copie, sizeof paquet, 0) == PAQUET_ABIME);

    uint64_t lus = 0;
    uint32_t taille;
    uint8_t empreinte[TAILLE_EMPREINTE];
    VERIFIER(!calculer_empreinte(lire_paquet_enorme, &lus, &taille, empreinte) && lus <= TAILLE_MAX_PAQUET + 65536u);
    // Une panne ne doit pas passer pour la fin : l'outil signerait un paquet lu à moitié
    PaquetMemoire en_panne = { paquet, sizeof paquet, 0, 3000 };
    VERIFIER(!calculer_empreinte(lire_memoire, &en_panne, &taille, empreinte));
}

static void tester_forme_du_descriptif(void)
{
    ClesSignature cles = cles_essai(1);
    uint8_t descriptif[TAILLE_MAX_DESCRIPTIF] = { 0 }, signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    DescriptifPaquet lu, d = descriptif_essai(0, 10, 0);

    // Champs ajoutés à la fin par une version ultérieure : ignorés
    size_t taille = ecrire_descriptif(&d, descriptif);
    size_t taille_signe = signer_descriptif(&cles, descriptif, taille + 20, signe);
    VERIFIER(lire_descriptif_signe(signe, taille_signe, &cles.publique, 1, &lu) == PAQUET_ACCEPTE);
    VERIFIER(strcmp(lu.arguments, d.arguments) == 0);
    VERIFIER(signer_descriptif(&cles, descriptif, sizeof descriptif, signe) == sizeof signe);
    VERIFIER(lire_descriptif_signe(signe, sizeof signe, &cles.publique, 1, &lu) == PAQUET_ACCEPTE);

    // Signés, mais mal formés : coupé à chaque longueur, puis chaque champ hors de ses bornes
    int refuses = 0;
    for (size_t coupe = 1; coupe < taille; coupe++) {
        taille_signe = signer_descriptif(&cles, descriptif, coupe, signe);
        refuses += lire_descriptif_signe(signe, taille_signe, &cles.publique, 1, &lu) == PAQUET_MAL_FORME;
    }
    VERIFIER(refuses == (int)taille - 1);
    const size_t place_taille = TAILLE_FICHE + 4 + 6, place_arguments = place_taille + 4 + TAILLE_EMPREINTE + 1;
    const struct {
        size_t place;
        uint8_t valeur;
    } fautes[] = {
        { place_taille + 3, 0x7f },          // paquet de plus de 2 Go
        { place_arguments - 1, 0xff },       // arguments plus longs que permis
        { place_arguments + 3, '\0' },       // arguments cachés derrière un zéro
        { place_arguments + 3, '\n' },
        { 8, SYSTEME_INCONNU },
    };
    for (int k = 0; k < (int)(sizeof fautes / sizeof fautes[0]); k++) {
        uint8_t fautif[TAILLE_MAX_DESCRIPTIF];
        memcpy(fautif, descriptif, sizeof fautif);
        fautif[fautes[k].place] = fautes[k].valeur;
        taille_signe = signer_descriptif(&cles, fautif, sizeof fautif, signe);
        VERIFIER(lire_descriptif_signe(signe, taille_signe, &cles.publique, 1, &lu) == PAQUET_MAL_FORME);
        VERIFIER(!lu.taille && !lu.arguments[0]);
    }

    // Nom du système minimal : rendu tel quel, vide s'il est mal formé, sans faire refuser le paquet
    uint8_t avec_nom[TAILLE_MAX_DESCRIPTIF], nomme[TAILLE_MAX_DESCRIPTIF_SIGNE];
    strcpy_s(d.nom_systeme, sizeof d.nom_systeme, "Windows 11 24H2");
    const size_t taille_nommee = ecrire_descriptif(&d, avec_nom);
    VERIFIER(taille_nommee > 0 && avec_nom[taille_nommee - 16] == 15);
    taille_signe = signer_descriptif(&cles, avec_nom, taille_nommee, nomme);
    VERIFIER(lire_descriptif_signe(nomme, taille_signe, &cles.publique, 1, &lu) == PAQUET_ACCEPTE);
    VERIFIER(strcmp(lu.nom_systeme, "Windows 11 24H2") == 0);
    taille_signe = signer_descriptif(&cles, avec_nom, taille_nommee - 1, nomme);
    VERIFIER(lire_descriptif_signe(nomme, taille_signe, &cles.publique, 1, &lu) == PAQUET_ACCEPTE);
    VERIFIER(!lu.nom_systeme[0]);
    avec_nom[taille_nommee - 3] = '\n';
    taille_signe = signer_descriptif(&cles, avec_nom, taille_nommee, nomme);
    VERIFIER(lire_descriptif_signe(nomme, taille_signe, &cles.publique, 1, &lu) == PAQUET_ACCEPTE);
    VERIFIER(!lu.nom_systeme[0]);
    d.nom_systeme[2] = '\n';
    VERIFIER(!ecrire_descriptif(&d, avec_nom));
    d.nom_systeme[0] = 0;
    d.arguments[0] = '\t';
    VERIFIER(!ecrire_descriptif(&d, descriptif));
    d = descriptif_essai(0, 10, 0);
    d.taille = TAILLE_MAX_PAQUET + 1;
    VERIFIER(!ecrire_descriptif(&d, descriptif));
    d.taille = 0;
    VERIFIER(!ecrire_descriptif(&d, descriptif));
}

static void tester_cle_privee(void)
{
    uint8_t alea[TAILLE_ALEA_CLE], fichier[TAILLE_FICHIER_CLE + 1] = { 0 };
    memset(alea, 7, sizeof alea);
    ClePublique publique;
    ClesSignature cles;
    VERIFIER(creer_cle_privee(alea, MOT_DE_PASSE, COUT_ESSAI, fichier, &publique));
    // La graine n'est nulle part en clair
    int en_clair = 0;
    for (size_t k = 0; k + 8 <= TAILLE_FICHIER_CLE; k++)
        en_clair += k + 8 > 64 && memcmp(fichier + k, alea, 8) == 0;
    VERIFIER(!en_clair);
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE, "une phrase d'été, pour l'essaI", &cles) == CLE_REFUSEE);
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE, "", &cles) == CLE_REFUSEE);
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE - 1, MOT_DE_PASSE, &cles) == CLE_FICHIER_INCONNU);
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE + 1, MOT_DE_PASSE, &cles) == CLE_FICHIER_INCONNU);
    // Chaque octet compte. Les coûts d'Argon2id (16 à 23) sont à part : modifiés, ils changent la durée du calcul.
    int refuses = 0, essais = 0;
    for (int k = 0; k < TAILLE_FICHIER_CLE; k++) {
        if (k >= 16 && k < 24)
            continue;
        fichier[k] ^= 1;
        essais++;
        refuses += ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE, MOT_DE_PASSE, &cles) != CLE_OUVERTE;
        fichier[k] ^= 1;
    }
    VERIFIER(refuses == essais);
    // Coûts démesurés : refusés avant tout calcul
    fichier[19] = 0xff;
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE, MOT_DE_PASSE, &cles) == CLE_FICHIER_INCONNU);
    fichier[19] = 0;
    fichier[23] = 0xff;
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE, MOT_DE_PASSE, &cles) == CLE_FICHIER_INCONNU);
    fichier[23] = 0;
    VERIFIER(ouvrir_cle_privee(fichier, TAILLE_FICHIER_CLE, MOT_DE_PASSE, &cles) == CLE_OUVERTE);
    effacer_cles(&cles);
    int restes = 0;
    for (size_t k = 0; k < sizeof cles.secrete; k++)
        restes += cles.secrete[k] != 0;
    VERIFIER(!restes);
}

int main(void)
{
    for (size_t k = 0; k < sizeof paquet; k++)
        paquet[k] = (uint8_t)(k * 31 + k / 256);
    tester_paquet_authentique();
    tester_descriptif_modifie();
    tester_autre_cle();
    tester_place_libre();
    tester_cles_du_projet();
    tester_jugement();
    tester_contenu();
    tester_forme_du_descriptif();
    tester_cle_privee();
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
