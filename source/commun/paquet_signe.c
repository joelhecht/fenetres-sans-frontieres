#include "paquet_signe.h"

#include "monocypher.h"

#include <string.h>

// Étiquette en tête de ce qui est signé : une signature faite pour un autre échange ou un autre usage ne vaut rien ici
static const char ETIQUETTE_SIGNATURE[] = "PartageFenetres mise a jour 1";
#define TAILLE_ETIQUETTE (sizeof ETIQUETTE_SIGNATURE - 1)

// Champs de taille fixe après la fiche : protocole, système minimal, taille, empreinte, longueur des arguments
#define TAILLE_CHAMPS_FIXES (4 + 6 + 4 + TAILLE_EMPREINTE + 1)

static uint8_t *ecrire_u16(uint8_t *p, uint16_t valeur)
{
    p[0] = (uint8_t)valeur;
    p[1] = (uint8_t)(valeur >> 8);
    return p + 2;
}

static uint8_t *ecrire_u32(uint8_t *p, uint32_t valeur)
{
    return ecrire_u16(ecrire_u16(p, (uint16_t)valeur), (uint16_t)(valeur >> 16));
}

static const uint8_t *lire_u16(const uint8_t *p, uint16_t *valeur)
{
    *valeur = (uint16_t)(p[0] | (p[1] << 8));
    return p + 2;
}

static const uint8_t *lire_u32(const uint8_t *p, uint32_t *valeur)
{
    *valeur = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return p + 4;
}

const char *texte_verdict(VerdictPaquet verdict)
{
    switch (verdict) {
    case PAQUET_ACCEPTE:
        return "accepté";
    case PAQUET_SIGNATURE_REFUSEE:
        return "signature refusée : signé par une autre clé, ou modifié";
    case PAQUET_MAL_FORME:
        return "descriptif signé, mais illisible par cette version";
    case PAQUET_AUTRE_SYSTEME:
        return "prévu pour un autre système ou un autre processeur";
    case PAQUET_PAS_PLUS_RECENT:
        return "pas plus récent que la version en place";
    case PAQUET_SYSTEME_TROP_ANCIEN:
        return "système de ce poste trop ancien";
    case PAQUET_VERSION_NON_ACCEPTEE:
        return "autre version que celle qui a été acceptée";
    case PAQUET_ABIME:
        return "contenu différent de celui qui a été signé";
    }
    return "verdict inconnu";
}

static int sans_controle(const char *texte, size_t longueur)
{
    for (size_t k = 0; k < longueur; k++)
        if ((uint8_t)texte[k] < 0x20 || texte[k] == 0x7f)
            return 0;
    return 1;
}

static int descriptif_valide(const DescriptifPaquet *d)
{
    size_t longueur = strnlen(d->arguments, sizeof d->arguments);
    if (longueur > TAILLE_MAX_ARGUMENTS || !d->taille || d->taille > TAILLE_MAX_PAQUET || !fiche_connue(&d->fiche))
        return 0;
    return sans_controle(d->arguments, longueur);
}

size_t ecrire_descriptif(const DescriptifPaquet *d, uint8_t tampon[TAILLE_MAX_DESCRIPTIF])
{
    const size_t nom = strnlen(d->nom_systeme, sizeof d->nom_systeme);
    if (!descriptif_valide(d) || nom > TAILLE_MAX_NOM_SYSTEME || !sans_controle(d->nom_systeme, nom))
        return 0;
    ecrire_fiche(&d->fiche, tampon);
    uint8_t *p = ecrire_u32(tampon + TAILLE_FICHE, d->protocole);
    p = ecrire_u16(p, d->systeme_minimal.majeure);
    p = ecrire_u16(p, d->systeme_minimal.mineure);
    p = ecrire_u16(p, d->systeme_minimal.construction);
    p = ecrire_u32(p, d->taille);
    memcpy(p, d->empreinte, TAILLE_EMPREINTE);
    p += TAILLE_EMPREINTE;
    size_t longueur = strlen(d->arguments);
    *p++ = (uint8_t)longueur;
    memcpy(p, d->arguments, longueur);
    p += longueur;
    if (nom) {
        *p++ = (uint8_t)nom;
        memcpy(p, d->nom_systeme, nom);
        p += nom;
    }
    return (size_t)(p - tampon);
}

// Un nom mal formé est laissé vide : il ne sert qu'à l'affichage
static void lire_nom_systeme(const uint8_t *p, const uint8_t *fin, char nom[TAILLE_MAX_NOM_SYSTEME + 1])
{
    if (p == fin || *p > TAILLE_MAX_NOM_SYSTEME || *p > (size_t)(fin - p - 1) || !sans_controle((const char *)p + 1, *p))
        return;
    memcpy(nom, p + 1, *p);
}

static int decoder_descriptif(const uint8_t *octets, size_t taille, DescriptifPaquet *d)
{
    size_t taille_fiche = lire_fiche(octets, taille, &d->fiche);
    if (!taille_fiche || taille - taille_fiche < TAILLE_CHAMPS_FIXES)
        return 0;
    const uint8_t *fin = octets + taille;
    const uint8_t *p = lire_u32(octets + taille_fiche, &d->protocole);
    p = lire_u16(p, &d->systeme_minimal.majeure);
    p = lire_u16(p, &d->systeme_minimal.mineure);
    p = lire_u16(p, &d->systeme_minimal.construction);
    p = lire_u32(p, &d->taille);
    memcpy(d->empreinte, p, TAILLE_EMPREINTE);
    p += TAILLE_EMPREINTE;
    size_t longueur = *p++;
    if (longueur > TAILLE_MAX_ARGUMENTS || longueur > (size_t)(fin - p))
        return 0;
    memcpy(d->arguments, p, longueur);
    lire_nom_systeme(p + longueur, fin, d->nom_systeme);
    // Un zéro au milieu des arguments en cacherait la fin
    return strlen(d->arguments) == longueur && descriptif_valide(d);
}

size_t ecrire_message_a_signer(const uint8_t *descriptif, size_t taille, uint8_t message[TAILLE_MAX_MESSAGE_A_SIGNER])
{
    if (taille > TAILLE_MAX_DESCRIPTIF)
        return 0;
    memcpy(message, ETIQUETTE_SIGNATURE, TAILLE_ETIQUETTE);
    memcpy(message + TAILLE_ETIQUETTE, descriptif, taille);
    return TAILLE_ETIQUETTE + taille;
}

static int place_libre(const ClePublique *cle)
{
    static const uint8_t zero[TAILLE_CLE_PUBLIQUE] = { 0 };
    return memcmp(cle->octets, zero, sizeof zero) == 0;
}

int cles_inscrites(const ClePublique *cles, int nb_cles)
{
    for (int k = 0; k < nb_cles; k++)
        if (!place_libre(&cles[k]))
            return 1;
    return 0;
}

VerdictPaquet lire_descriptif_signe(const uint8_t *octets, size_t taille, const ClePublique *cles, int nb_cles,
                                    DescriptifPaquet *descriptif)
{
    memset(descriptif, 0, sizeof *descriptif);
    if (taille <= TAILLE_SIGNATURE || taille > TAILLE_MAX_DESCRIPTIF_SIGNE)
        return PAQUET_SIGNATURE_REFUSEE;
    uint8_t message[TAILLE_MAX_MESSAGE_A_SIGNER];
    size_t taille_message = ecrire_message_a_signer(octets + TAILLE_SIGNATURE, taille - TAILLE_SIGNATURE, message);
    int signe = 0;
    // Des octets nuls sont une clé publique valable, pour laquelle n'importe qui sait fabriquer une signature
    for (int k = 0; k < nb_cles && !signe; k++)
        signe = !place_libre(&cles[k]) && crypto_eddsa_check(octets, cles[k].octets, message, taille_message) == 0;
    if (!signe)
        return PAQUET_SIGNATURE_REFUSEE;
    DescriptifPaquet lu = { 0 };
    if (!decoder_descriptif(octets + TAILLE_SIGNATURE, taille - TAILLE_SIGNATURE, &lu))
        return PAQUET_MAL_FORME;
    *descriptif = lu;
    return PAQUET_ACCEPTE;
}

static int systeme_suffisant(const VersionSysteme *ici, const VersionSysteme *minimal)
{
    if (ici->majeure != minimal->majeure)
        return ici->majeure > minimal->majeure;
    if (ici->mineure != minimal->mineure)
        return ici->mineure > minimal->mineure;
    return ici->construction >= minimal->construction;
}

VerdictPaquet juger_descriptif(const DescriptifPaquet *descriptif, const FichePoste *ici,
                               const VersionSysteme *systeme_ici)
{
    if (descriptif->fiche.systeme != ici->systeme || descriptif->fiche.processeur != ici->processeur)
        return PAQUET_AUTRE_SYSTEME;
    if (comparer_versions(&descriptif->fiche, ici) <= 0)
        return PAQUET_PAS_PLUS_RECENT;
    if (!systeme_suffisant(systeme_ici, &descriptif->systeme_minimal))
        return PAQUET_SYSTEME_TROP_ANCIEN;
    return PAQUET_ACCEPTE;
}

int calculer_empreinte(LirePaquet lire, void *contexte, uint32_t *taille, uint8_t empreinte[TAILLE_EMPREINTE])
{
    uint8_t tampon[16 * 1024];
    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, TAILLE_EMPREINTE);
    uint32_t total = 0;
    int lus;
    while ((lus = lire(contexte, tampon, (int)sizeof tampon)) > 0) {
        if ((uint32_t)lus > TAILLE_MAX_PAQUET - total)
            return 0;
        total += (uint32_t)lus;
        crypto_blake2b_update(&ctx, tampon, (size_t)lus);
    }
    crypto_blake2b_final(&ctx, empreinte);
    *taille = total;
    return lus == 0 && total > 0;
}

VerdictPaquet verifier_contenu(const DescriptifPaquet *descriptif, LirePaquet lire, void *contexte)
{
    uint32_t taille = 0;
    uint8_t empreinte[TAILLE_EMPREINTE];
    if (!calculer_empreinte(lire, contexte, &taille, empreinte) || taille != descriptif->taille ||
        crypto_verify32(empreinte, descriptif->empreinte) != 0)
        return PAQUET_ABIME;
    return PAQUET_ACCEPTE;
}
