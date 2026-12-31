// Formes qui ne changent plus d'une version à l'autre : tout ce que deux postes s'échangent avant de savoir
// s'ils ont le même protocole, et l'échange d'un paquet de mise à jour.
// Une version qui en changerait une ne pourrait plus se faire connaître des autres, ni les mettre à jour.
// Les octets attendus sont écrits en dur. Si une vérification échoue, c'est le code qui est à corriger, pas ces octets.
#include "chiffrement.h"
#include "echange_mise_a_jour.h"
#include "paquet_signe.h"
#include "protocole.h"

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

// Compare des octets à leur écriture hexadécimale
static void verifier_octets(const char *quoi, const uint8_t *octets, size_t taille, const char *attendus)
{
    char obtenus[1024] = "";
    for (size_t k = 0; k < taille && 2 * k + 2 < sizeof obtenus; k++)
        snprintf(obtenus + 2 * k, 3, "%02x", octets[k]);
    nb_verifications++;
    if (strcmp(obtenus, attendus) != 0) {
        printf("Échec, %s :\n  attendu %s\n  obtenu  %s\n", quoi, attendus, obtenus);
        nb_echecs++;
    }
}

static void remplir(uint8_t sortie[TAILLE_ALEA], uint8_t premier)
{
    for (int k = 0; k < TAILLE_ALEA; k++)
        sortie[k] = (uint8_t)(premier + k);
}

static void tester_messages(void)
{
    VERIFIER(MESSAGE_BONJOUR == 1 && MESSAGE_POIGNEE == 16 && MESSAGE_RECONNAISSANCE == 17 && MESSAGE_APPAIRAGE == 18);
    VERIFIER(PORT_PARTAGE == 47811);

    uint8_t entete[TAILLE_ENTETE_MESSAGE];
    ecrire_entete_message(entete, MESSAGE_RECONNAISSANCE, 0x01020304);
    verifier_octets("en-tête d'un message", entete, sizeof entete, "110004030201");

    uint8_t message[TAILLE_MAX_RECONNAISSANCE];
    size_t taille = ecrire_reconnaissance(RECONNU_CONNU, "PC-FIXE", message, sizeof message);
    verifier_octets("reconnaissance", message, taille, "010750432d46495845");
    VERIFIER(RECONNU_INCONNU == 0 && RECONNU_NON_ATTENDU == 2);
}

// La version du protocole, puis la fiche : la suite du bonjour peut changer avec le protocole
static void tester_debut_du_bonjour(void)
{
    const FichePoste fiche = { 0x0102, 0x0304, 0x0506, SYSTEME_LINUX, PROCESSEUR_ARM64, 7 };
    const ReglagePlacement placement = { 0 };
    const SessionsBonjour sessions = { 1, 0 };
    uint8_t bonjour[TAILLE_MAX_BONJOUR];
    VERIFIER(ecrire_bonjour(&fiche, &placement, &sessions, "PC-FIXE", bonjour, sizeof bonjour) > 4 + TAILLE_FICHE);
    VERIFIER(bonjour[0] == VERSION_PROTOCOLE && !bonjour[1] && !bonjour[2] && !bonjour[3]);
    verifier_octets("fiche du poste", bonjour + 4, TAILLE_FICHE, "0900020104030605020207");
    VERIFIER(PREMIER_PROTOCOLE_AVEC_FICHE == 59 && SYSTEME_WINDOWS == 1 && PROCESSEUR_X64 == 1);
}

// Poignée de main et premiers messages chiffrés, avec un hasard connu
static void tester_poignee(void)
{
    uint8_t alea[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], cles_i[TAILLE_CLES_POIGNEE], cles_r[TAILLE_CLES_POIGNEE],
        confirmation_i[TAILLE_CONFIRMATION], confirmation_r[TAILLE_CONFIRMATION];
    IdentitePoste identite_i, identite_r;
    static PoigneeDeMain i, r;
    SessionChiffree session_i, session_r;
    remplir(alea, 0x00);
    creer_identite(&identite_i, alea);
    remplir(alea, 0x20);
    creer_identite(&identite_r, alea);
    remplir(alea, 0x40);
    commencer_poignee(&i, ROLE_INITIATEUR, &identite_i, alea);
    remplir(alea, 0x60);
    commencer_poignee(&r, ROLE_REPONDEUR, &identite_r, alea);
    VERIFIER(ecrire_engagement(&r, engagement) && repondre_engagement(&i, engagement, cles_i) &&
             repondre_cles(&r, cles_i, cles_r) && lire_cles(&i, cles_r) && ecrire_confirmation(&i, confirmation_i) &&
             ecrire_confirmation(&r, confirmation_r) && verifier_confirmation(&i, confirmation_r, &session_i) &&
             verifier_confirmation(&r, confirmation_i, &session_r));
    verifier_octets("engagement", engagement, sizeof engagement,
                    "ca48ff0ff6ab37c532a882e00a5de87555207b7c7dd4c28341e5354c8ba16251");
    verifier_octets("clés de celui qui se connecte", cles_i, sizeof cles_i,
                    "79a631eede1bf9c98f12032cdeadd0e7a079398fc786b88cc846ec89af85a51a"
                    "8f40c5adb68f25624ae5b214ea767a6ec94d829d3d7b5e1ad1ba6f3e2138285f");
    verifier_octets("clés de celui qui attend", cles_r, sizeof cles_r,
                    "675dd574ed7789310b3d2e7681f3790b466c773b1521fecf36577958371ea52f"
                    "358072d6365880d1aeea329adf9121383851ed21a28e3b75e965d0d2cd166254");
    verifier_octets("confirmation de celui qui se connecte", confirmation_i, sizeof confirmation_i,
                    "98114e70210697581906f72757d3a2393372efc0c87ae12c803fc2c2d8f81b91");
    verifier_octets("confirmation de celui qui attend", confirmation_r, sizeof confirmation_r,
                    "0fb43f85aa91ca3e56616cb6fd0b7c31e9f0d0bb2cbce143109e12e1f12fabf1");
    char code[8];
    snprintf(code, sizeof code, "%06u", i.code);
    nb_verifications++;
    if (strcmp(code, "069216") != 0) {
        printf("Échec, code de confirmation : %s\n", code);
        nb_echecs++;
    }

    // Deux messages de suite dans le même sens : le compteur entre dans le chiffrement
    uint8_t entete[TAILLE_ENTETE_MESSAGE], chiffre[5 + TAILLE_MAC];
    const uint8_t clair[5] = { 1, 2, 3, 4, 5 };
    ecrire_entete_message(entete, MESSAGE_BONJOUR, sizeof clair);
    VERIFIER(chiffrer_message(&session_i.envoi, entete, sizeof entete, clair, sizeof clair, chiffre, chiffre + 5));
    verifier_octets("premier message chiffré", chiffre, sizeof chiffre,
                    "2409573d0825d143689db7d840c69e45b618437cb1");
    VERIFIER(chiffrer_message(&session_i.envoi, entete, sizeof entete, clair, sizeof clair, chiffre, chiffre + 5));
    verifier_octets("deuxième message chiffré", chiffre, sizeof chiffre,
                    "fa1d55e7ca36c50fb6d8de1b1a06c40e559e7d6606");
    VERIFIER(chiffrer_message(&session_r.envoi, entete, sizeof entete, clair, sizeof clair, chiffre, chiffre + 5));
    verifier_octets("premier message de l'autre sens", chiffre, sizeof chiffre,
                    "8b8f87d52db58d0b1545b1f7a107438bbd6b8017da");
}

static int lire_petit_paquet(void *contexte, uint8_t *tampon, int taille)
{
    int *lus = contexte, bout = taille < 200 - *lus ? taille : 200 - *lus;
    for (int k = 0; k < bout; k++)
        tampon[k] = (uint8_t)(*lus + k);
    *lus += bout;
    return bout;
}

// Descriptif d'un paquet de 200 octets et sa signature, calculés par un autre programme, sans Monocypher
static void tester_descriptif_signe(void)
{
    static const ClePublique cle = { { 0xf6, 0x53, 0x33, 0xfa, 0x63, 0x03, 0xb6, 0xa2, 0x3d, 0xef, 0xd7,
                                       0xde, 0x2a, 0xf8, 0xaa, 0x46, 0x1c, 0xb0, 0x47, 0xcc, 0xbf, 0x12,
                                       0xd4, 0xed, 0xd2, 0x9e, 0xf3, 0xb1, 0xeb, 0xa6, 0x70, 0x6b } };
    static const uint8_t signature[TAILLE_SIGNATURE] = {
        0x11, 0xfd, 0x3e, 0xa3, 0xf2, 0x2e, 0x9b, 0x19, 0x1e, 0xba, 0x5f, 0x1d, 0xa0, 0x7c, 0x43, 0xad,
        0xc2, 0xd1, 0x34, 0x44, 0x19, 0x69, 0x7e, 0x9d, 0x91, 0x2e, 0x8d, 0xe2, 0x47, 0x6b, 0xb3, 0xf9,
        0xfa, 0xc8, 0xbd, 0x55, 0xe6, 0x58, 0x3d, 0xd8, 0xbb, 0x92, 0x2e, 0x8e, 0x26, 0xb8, 0x63, 0x20,
        0xa6, 0x7f, 0x8e, 0x5c, 0x10, 0x5d, 0xb8, 0x72, 0xdf, 0x3c, 0xd2, 0x86, 0xaa, 0xf1, 0xdf, 0x0f,
    };
    DescriptifPaquet descriptif = { { 0x0102, 0x0304, 0x0506, SYSTEME_LINUX, PROCESSEUR_ARM64, 7 },
                                    0x0708090A,
                                    { 0x0B0C, 0x0D0E, 0x0F10 },
                                    .arguments = "/silencieux é" };
    int lus = 0;
    VERIFIER(calculer_empreinte(lire_petit_paquet, &lus, &descriptif.taille, descriptif.empreinte));
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    memcpy(signe, signature, sizeof signature);
    size_t taille = ecrire_descriptif(&descriptif, signe + TAILLE_SIGNATURE);
    verifier_octets("descriptif d'un paquet", signe + TAILLE_SIGNATURE, taille,
                    "09000201040306050202070a0908070c0b0e0d100fc8000000"
                    "63c3d97a9f8894d5e043a707b0fee7f7ec4c049a23bbf1079df20b4165f9e22d"
                    "0e2f73696c656e636965757820c3a9");
    DescriptifPaquet lu;
    VERIFIER(lire_descriptif_signe(signe, TAILLE_SIGNATURE + taille, &cle, 1, &lu) == PAQUET_ACCEPTE);
}

// Messages de l'échange 1. Un autre échange aura ses propres octets, à côté de ceux-ci.
static void tester_echange_mise_a_jour(void)
{
    VERIFIER(VERSION_ECHANGE_MISE_A_JOUR == 1);
    VERIFIER(MESSAGE_DEMANDE_PAQUET == 1001 && MESSAGE_DESCRIPTIF_PAQUET == 1002 && MESSAGE_REFUS_PAQUET == 1003 &&
             MESSAGE_DEMANDE_MORCEAU == 1004 && MESSAGE_MORCEAU_PAQUET == 1005 && MESSAGE_INACTIVITE == 1006);
    VERIFIER(REFUS_PAS_DE_PAQUET == 1 && REFUS_PAQUET_ILLISIBLE == 2 && TAILLE_MORCEAU_PAQUET == 32768);
    uint8_t message[TAILLE_DEMANDE_MORCEAU];
    ecrire_demande_paquet(SYSTEME_LINUX, PROCESSEUR_X64, message);
    verifier_octets("demande d'un paquet", message, TAILLE_DEMANDE_PAQUET, "0201");
    ecrire_demande_morceau(0x01020304, 0x8000, message);
    verifier_octets("demande d'un morceau", message, TAILLE_DEMANDE_MORCEAU, "0403020100800000");
    ecrire_entete_morceau_paquet(0x01020304, message);
    verifier_octets("en-tête d'un morceau", message, TAILLE_ENTETE_MORCEAU_PAQUET, "04030201");
    ecrire_inactivite(0x01020304, message);
    verifier_octets("inactivité", message, TAILLE_INACTIVITE, "04030201");
    uint32_t lue = 0;
    VERIFIER(lire_inactivite((const uint8_t *)"\4\3\2\1\5", 5, &lue) && lue == 0x01020304);
    VERIFIER(!lire_inactivite((const uint8_t *)"\4\3\2", 3, &lue));
}

int main(void)
{
    tester_messages();
    tester_debut_du_bonjour();
    tester_poignee();
    tester_descriptif_signe();
    tester_echange_mise_a_jour();
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
