#include "cle_privee.h"

#include "monocypher.h"

#include <stdlib.h>
#include <string.h>

#define TAILLE_MARQUE 16
#define TAILLE_SEL 16
#define TAILLE_NONCE 24
#define TAILLE_CONTROLE 16
#define TAILLE_GRAINE 32

// Place de chaque champ du fichier
#define PLACE_BLOCS TAILLE_MARQUE
#define PLACE_PASSES (PLACE_BLOCS + 4)
#define PLACE_SEL (PLACE_PASSES + 4)
#define PLACE_NONCE (PLACE_SEL + TAILLE_SEL)
#define PLACE_PUBLIQUE (PLACE_NONCE + TAILLE_NONCE)
#define PLACE_CONTROLE (PLACE_PUBLIQUE + TAILLE_CLE_PUBLIQUE)
#define PLACE_GRAINE (PLACE_CONTROLE + TAILLE_CONTROLE)

// Au-delà, un fichier abîmé ou piégé ferait réserver trop de mémoire ou calculer sans fin
#define BLOCS_MAX (1024u * 1024)
#define PASSES_MAX 16u

static const uint8_t MARQUE[TAILLE_MARQUE + 1] = "PartageFen cle 1";

static void ecrire_u32(uint8_t *p, uint32_t valeur)
{
    for (int k = 0; k < 4; k++)
        p[k] = (uint8_t)(valeur >> (8 * k));
}

static uint32_t lire_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int deriver_protection(const char *mot_de_passe, const uint8_t *fichier, uint8_t protection[32])
{
    crypto_argon2_config config = { CRYPTO_ARGON2_ID, lire_u32(fichier + PLACE_BLOCS), lire_u32(fichier + PLACE_PASSES),
                                    1 };
    crypto_argon2_inputs entrees = { (const uint8_t *)mot_de_passe, fichier + PLACE_SEL, (uint32_t)strlen(mot_de_passe),
                                     TAILLE_SEL };
    void *memoire = malloc((size_t)config.nb_blocks * 1024);
    if (!memoire)
        return 0;
    crypto_argon2(protection, 32, memoire, config, entrees, crypto_argon2_no_extras);
    free(memoire);
    return 1;
}

int creer_cle_privee(const uint8_t alea[TAILLE_ALEA_CLE], const char *mot_de_passe, CoutMotDePasse cout,
                     uint8_t fichier[TAILLE_FICHIER_CLE], ClePublique *publique)
{
    uint8_t graine[TAILLE_GRAINE], copie[TAILLE_GRAINE], secrete[64], protection[32];
    memcpy(graine, alea, TAILLE_GRAINE);
    // crypto_eddsa_key_pair efface la graine reçue
    memcpy(copie, graine, TAILLE_GRAINE);
    crypto_eddsa_key_pair(secrete, publique->octets, copie);
    crypto_wipe(secrete, sizeof secrete);

    memcpy(fichier, MARQUE, TAILLE_MARQUE);
    ecrire_u32(fichier + PLACE_BLOCS, cout.blocs);
    ecrire_u32(fichier + PLACE_PASSES, cout.passes);
    memcpy(fichier + PLACE_SEL, alea + TAILLE_GRAINE, TAILLE_SEL);
    memcpy(fichier + PLACE_NONCE, alea + TAILLE_GRAINE + TAILLE_SEL, TAILLE_NONCE);
    memcpy(fichier + PLACE_PUBLIQUE, publique->octets, TAILLE_CLE_PUBLIQUE);
    int reussi = deriver_protection(mot_de_passe, fichier, protection);
    if (reussi)
        crypto_aead_lock(fichier + PLACE_GRAINE, fichier + PLACE_CONTROLE, protection, fichier + PLACE_NONCE, fichier,
                         PLACE_CONTROLE, graine, TAILLE_GRAINE);
    crypto_wipe(graine, sizeof graine);
    crypto_wipe(protection, sizeof protection);
    return reussi;
}

OuvertureCle ouvrir_cle_privee(const uint8_t *fichier, size_t taille, const char *mot_de_passe, ClesSignature *cles)
{
    memset(cles, 0, sizeof *cles);
    if (taille != TAILLE_FICHIER_CLE || memcmp(fichier, MARQUE, TAILLE_MARQUE) != 0)
        return CLE_FICHIER_INCONNU;
    uint32_t blocs = lire_u32(fichier + PLACE_BLOCS), passes = lire_u32(fichier + PLACE_PASSES);
    if (blocs < 8 || blocs > BLOCS_MAX || !passes || passes > PASSES_MAX)
        return CLE_FICHIER_INCONNU;
    uint8_t protection[32], graine[TAILLE_GRAINE];
    if (!deriver_protection(mot_de_passe, fichier, protection))
        return CLE_SANS_MEMOIRE;
    int refusee = crypto_aead_unlock(graine, fichier + PLACE_CONTROLE, protection, fichier + PLACE_NONCE, fichier,
                                     PLACE_CONTROLE, fichier + PLACE_GRAINE, TAILLE_GRAINE);
    crypto_wipe(protection, sizeof protection);
    if (refusee)
        return CLE_REFUSEE;
    crypto_eddsa_key_pair(cles->secrete, cles->publique.octets, graine);
    return CLE_OUVERTE;
}

void effacer_cles(ClesSignature *cles)
{
    crypto_wipe(cles, sizeof *cles);
}

size_t signer_descriptif(const ClesSignature *cles, const uint8_t *descriptif, size_t taille,
                         uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE])
{
    uint8_t message[TAILLE_MAX_MESSAGE_A_SIGNER];
    size_t taille_message = ecrire_message_a_signer(descriptif, taille, message);
    if (!taille_message)
        return 0;
    crypto_eddsa_sign(signe, cles->secrete, message, taille_message);
    memcpy(signe + TAILLE_SIGNATURE, descriptif, taille);
    return TAILLE_SIGNATURE + taille;
}
