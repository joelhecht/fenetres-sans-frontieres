#include "chiffrement.h"

#include "monocypher.h"

#include <string.h>

enum { ETAPE_DEBUT, ETAPE_ENGAGEMENT, ETAPE_CLES, ETAPE_CONFIRMATION, ETAPE_TERMINEE, ETAPE_ABANDON };

// Étiquettes qui séparent les usages de BLAKE2b : une empreinte calculée pour un usage ne vaut pas pour un autre
static const char ETIQUETTE_ENGAGEMENT[] = "PartageFenetres engagement 1";
static const char ETIQUETTE_TRANSCRIPTION[] = "PartageFenetres poignee 1";
static const char ETIQUETTE_CODE[] = "PartageFenetres code 1";
static const char CLE_VERS_REPONDEUR[] = "cle initiateur vers repondeur";
static const char CLE_VERS_INITIATEUR[] = "cle repondeur vers initiateur";
static const char CONFIRMATION_INITIATEUR[] = "confirmation initiateur";
static const char CONFIRMATION_REPONDEUR[] = "confirmation repondeur";

static void ajouter_texte(crypto_blake2b_ctx *ctx, const char *texte)
{
    crypto_blake2b_update(ctx, (const uint8_t *)texte, strlen(texte));
}

void creer_identite(IdentitePoste *identite, const uint8_t alea[TAILLE_ALEA])
{
    memcpy(identite->privee, alea, TAILLE_CLE);
    crypto_x25519_public_key(identite->publique, identite->privee);
}

void commencer_poignee(PoigneeDeMain *poignee, RolePoignee role, const IdentitePoste *identite,
                       const uint8_t alea[TAILLE_ALEA])
{
    memset(poignee, 0, sizeof *poignee);
    poignee->role = role;
    poignee->etape = ETAPE_DEBUT;
    poignee->identite = *identite;
    memcpy(poignee->jetable_privee, alea, TAILLE_CLE);
    crypto_x25519_public_key(poignee->jetable_publique, poignee->jetable_privee);
}

static void effacer_secrets(PoigneeDeMain *poignee)
{
    crypto_wipe(poignee->identite.privee, TAILLE_CLE);
    crypto_wipe(poignee->jetable_privee, TAILLE_CLE);
    crypto_wipe(poignee->confirmation_envoyee, TAILLE_CONFIRMATION);
    crypto_wipe(poignee->confirmation_attendue, TAILLE_CONFIRMATION);
    effacer_session(&poignee->session);
}

static int abandonner(PoigneeDeMain *poignee)
{
    effacer_secrets(poignee);
    poignee->etape = ETAPE_ABANDON;
    return 0;
}

static void calculer_engagement(const uint8_t jetable[TAILLE_CLE], const uint8_t identite[TAILLE_CLE],
                                uint8_t engagement[TAILLE_ENGAGEMENT])
{
    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, TAILLE_ENGAGEMENT);
    ajouter_texte(&ctx, ETIQUETTE_ENGAGEMENT);
    crypto_blake2b_update(&ctx, jetable, TAILLE_CLE);
    crypto_blake2b_update(&ctx, identite, TAILLE_CLE);
    crypto_blake2b_final(&ctx, engagement);
}

static void ecrire_cles(const PoigneeDeMain *poignee, uint8_t cles[TAILLE_CLES_POIGNEE])
{
    memcpy(cles, poignee->jetable_publique, TAILLE_CLE);
    memcpy(cles + TAILLE_CLE, poignee->identite.publique, TAILLE_CLE);
}

static void garder_cles_autre(PoigneeDeMain *poignee, const uint8_t cles[TAILLE_CLES_POIGNEE])
{
    memcpy(poignee->jetable_autre, cles, TAILLE_CLE);
    memcpy(poignee->identite_autre, cles + TAILLE_CLE, TAILLE_CLE);
}

// Diffie-Hellman qui refuse un résultat nul : il viendrait d'une clé publique d'ordre faible choisie par l'autre,
// et serait connu de tous
static int diffie_hellman(uint8_t secret[TAILLE_CLE], const uint8_t privee[TAILLE_CLE],
                          const uint8_t publique[TAILLE_CLE])
{
    static const uint8_t zero[TAILLE_CLE] = {0};
    crypto_x25519(secret, privee, publique);
    return crypto_verify32(secret, zero) != 0;
}

static void deriver(const uint8_t maitre[64], const char *etiquette, uint8_t sortie[TAILLE_CLE])
{
    crypto_blake2b_keyed(sortie, TAILLE_CLE, maitre, 64, (const uint8_t *)etiquette, strlen(etiquette));
}

// Calcule les clés de session, les confirmations et le code, une fois connues les quatre clés publiques
static int calculer_session(PoigneeDeMain *poignee)
{
    int initiateur = poignee->role == ROLE_INITIATEUR;
    const uint8_t *jetable_i = initiateur ? poignee->jetable_publique : poignee->jetable_autre;
    const uint8_t *identite_i = initiateur ? poignee->identite.publique : poignee->identite_autre;
    const uint8_t *jetable_r = initiateur ? poignee->jetable_autre : poignee->jetable_publique;
    const uint8_t *identite_r = initiateur ? poignee->identite_autre : poignee->identite.publique;

    // Chaque Diffie-Hellman se calcule des deux côtés, avec la clé privée de l'un et la clé publique de l'autre
    uint8_t secrets[3 * TAILLE_CLE];
    int valides;
    if (initiateur)
        valides = diffie_hellman(secrets, poignee->identite.privee, poignee->jetable_autre) &&
                  diffie_hellman(secrets + TAILLE_CLE, poignee->jetable_privee, poignee->identite_autre);
    else
        valides = diffie_hellman(secrets, poignee->jetable_privee, poignee->identite_autre) &&
                  diffie_hellman(secrets + TAILLE_CLE, poignee->identite.privee, poignee->jetable_autre);
    valides = valides && diffie_hellman(secrets + 2 * TAILLE_CLE, poignee->jetable_privee, poignee->jetable_autre);
    if (!valides) {
        crypto_wipe(secrets, sizeof secrets);
        return 0;
    }

    // Transcription : tout ce qui a été échangé, dans l'ordre des rôles
    uint8_t transcription[64];
    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, sizeof transcription);
    ajouter_texte(&ctx, ETIQUETTE_TRANSCRIPTION);
    crypto_blake2b_update(&ctx, poignee->engagement, TAILLE_ENGAGEMENT);
    crypto_blake2b_update(&ctx, jetable_i, TAILLE_CLE);
    crypto_blake2b_update(&ctx, identite_i, TAILLE_CLE);
    crypto_blake2b_update(&ctx, jetable_r, TAILLE_CLE);
    crypto_blake2b_update(&ctx, identite_r, TAILLE_CLE);
    crypto_blake2b_final(&ctx, transcription);

    uint8_t maitre[64];
    crypto_blake2b_init(&ctx, sizeof maitre);
    crypto_blake2b_update(&ctx, secrets, sizeof secrets);
    crypto_blake2b_update(&ctx, transcription, sizeof transcription);
    crypto_blake2b_final(&ctx, maitre);
    crypto_wipe(secrets, sizeof secrets);

    deriver(maitre, initiateur ? CLE_VERS_REPONDEUR : CLE_VERS_INITIATEUR, poignee->session.envoi.cle);
    deriver(maitre, initiateur ? CLE_VERS_INITIATEUR : CLE_VERS_REPONDEUR, poignee->session.reception.cle);
    deriver(maitre, initiateur ? CONFIRMATION_INITIATEUR : CONFIRMATION_REPONDEUR, poignee->confirmation_envoyee);
    deriver(maitre, initiateur ? CONFIRMATION_REPONDEUR : CONFIRMATION_INITIATEUR, poignee->confirmation_attendue);
    crypto_wipe(maitre, sizeof maitre);
    poignee->session.envoi.compteur = 0;
    poignee->session.reception.compteur = 0;

    // Le code ne dépend que de la transcription : les deux postes le calculent pareil
    uint8_t empreinte[8];
    crypto_blake2b_init(&ctx, sizeof empreinte);
    ajouter_texte(&ctx, ETIQUETTE_CODE);
    crypto_blake2b_update(&ctx, transcription, sizeof transcription);
    crypto_blake2b_final(&ctx, empreinte);
    uint64_t valeur = 0;
    for (int k = 7; k >= 0; k--)
        valeur = (valeur << 8) | empreinte[k];
    poignee->code = (uint32_t)(valeur % CODE_CONFIRMATION_MAX);
    return 1;
}

int ecrire_engagement(PoigneeDeMain *poignee, uint8_t engagement[TAILLE_ENGAGEMENT])
{
    if (poignee->role != ROLE_REPONDEUR || poignee->etape != ETAPE_DEBUT)
        return abandonner(poignee);
    calculer_engagement(poignee->jetable_publique, poignee->identite.publique, poignee->engagement);
    memcpy(engagement, poignee->engagement, TAILLE_ENGAGEMENT);
    poignee->etape = ETAPE_ENGAGEMENT;
    return 1;
}

int repondre_engagement(PoigneeDeMain *poignee, const uint8_t engagement[TAILLE_ENGAGEMENT],
                        uint8_t cles[TAILLE_CLES_POIGNEE])
{
    if (poignee->role != ROLE_INITIATEUR || poignee->etape != ETAPE_DEBUT)
        return abandonner(poignee);
    memcpy(poignee->engagement, engagement, TAILLE_ENGAGEMENT);
    ecrire_cles(poignee, cles);
    poignee->etape = ETAPE_ENGAGEMENT;
    return 1;
}

int repondre_cles(PoigneeDeMain *poignee, const uint8_t cles_recues[TAILLE_CLES_POIGNEE],
                  uint8_t cles[TAILLE_CLES_POIGNEE])
{
    if (poignee->role != ROLE_REPONDEUR || poignee->etape != ETAPE_ENGAGEMENT)
        return abandonner(poignee);
    garder_cles_autre(poignee, cles_recues);
    if (!calculer_session(poignee))
        return abandonner(poignee);
    ecrire_cles(poignee, cles);
    poignee->etape = ETAPE_CLES;
    return 1;
}

int lire_cles(PoigneeDeMain *poignee, const uint8_t cles_recues[TAILLE_CLES_POIGNEE])
{
    if (poignee->role != ROLE_INITIATEUR || poignee->etape != ETAPE_ENGAGEMENT)
        return abandonner(poignee);
    garder_cles_autre(poignee, cles_recues);
    uint8_t engagement[TAILLE_ENGAGEMENT];
    calculer_engagement(poignee->jetable_autre, poignee->identite_autre, engagement);
    if (crypto_verify32(engagement, poignee->engagement) != 0 || !calculer_session(poignee))
        return abandonner(poignee);
    poignee->etape = ETAPE_CLES;
    return 1;
}

int ecrire_confirmation(PoigneeDeMain *poignee, uint8_t confirmation[TAILLE_CONFIRMATION])
{
    if (poignee->etape != ETAPE_CLES)
        return abandonner(poignee);
    memcpy(confirmation, poignee->confirmation_envoyee, TAILLE_CONFIRMATION);
    poignee->etape = ETAPE_CONFIRMATION;
    return 1;
}

int verifier_confirmation(PoigneeDeMain *poignee, const uint8_t confirmation[TAILLE_CONFIRMATION],
                          SessionChiffree *session)
{
    if (poignee->etape != ETAPE_CONFIRMATION ||
        crypto_verify32(confirmation, poignee->confirmation_attendue) != 0)
        return abandonner(poignee);
    *session = poignee->session;
    effacer_secrets(poignee);
    poignee->etape = ETAPE_TERMINEE;
    return 1;
}

// Nonce de XChaCha20 : le compteur du sens, en petit-boutiste, puis des zéros
static void ecrire_nonce(uint64_t compteur, uint8_t nonce[24])
{
    memset(nonce, 0, 24);
    for (int k = 0; k < 8; k++)
        nonce[k] = (uint8_t)(compteur >> (8 * k));
}

int chiffrer_message(SensChiffre *sens, const uint8_t *entete, size_t taille_entete, const uint8_t *clair,
                     size_t taille, uint8_t *chiffre, uint8_t mac[TAILLE_MAC])
{
    if (sens->compteur == UINT64_MAX)
        return 0;
    uint8_t nonce[24];
    ecrire_nonce(sens->compteur, nonce);
    crypto_aead_lock(chiffre, mac, sens->cle, nonce, entete, taille_entete, clair, taille);
    sens->compteur++;
    return 1;
}

int dechiffrer_message(SensChiffre *sens, const uint8_t *entete, size_t taille_entete, const uint8_t *chiffre,
                       size_t taille, const uint8_t mac[TAILLE_MAC], uint8_t *clair)
{
    if (sens->compteur == UINT64_MAX)
        return 0;
    uint8_t nonce[24];
    ecrire_nonce(sens->compteur, nonce);
    if (crypto_aead_unlock(clair, mac, sens->cle, nonce, entete, taille_entete, chiffre, taille) != 0)
        return 0;
    sens->compteur++;
    return 1;
}

void effacer_session(SessionChiffree *session)
{
    crypto_wipe(session, sizeof *session);
}
