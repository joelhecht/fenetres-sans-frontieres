// Tests du chiffrement des échanges : poignée de main, code de confirmation, messages chiffrés, et les attaques
// classiques (message altéré, rejoué, réordonné, d'une autre session ; clés substituées ; fausse identité).
#include "chiffrement.h"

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

// Hasard reproductible : chaque graine donne 32 octets différents
static void alea(uint8_t sortie[TAILLE_ALEA], uint8_t graine)
{
    for (int i = 0; i < TAILLE_ALEA; i++)
        sortie[i] = (uint8_t)(graine * 31 + i * 7 + 1);
}

static IdentitePoste identite(uint8_t graine)
{
    uint8_t a[TAILLE_ALEA];
    IdentitePoste id;
    alea(a, graine);
    creer_identite(&id, a);
    return id;
}

typedef struct {
    PoigneeDeMain i, r;
    SessionChiffree session_i, session_r;
} Liaison;

// Joue la poignée de main entre deux postes honnêtes ; renvoie 1 si les deux côtés la terminent
static int poignee_complete(Liaison *l, const IdentitePoste *id_i, const IdentitePoste *id_r, uint8_t graine)
{
    uint8_t a[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], cles_i[TAILLE_CLES_POIGNEE],
        cles_r[TAILLE_CLES_POIGNEE], conf_i[TAILLE_CONFIRMATION], conf_r[TAILLE_CONFIRMATION];
    alea(a, graine);
    commencer_poignee(&l->i, ROLE_INITIATEUR, id_i, a);
    alea(a, (uint8_t)(graine + 100));
    commencer_poignee(&l->r, ROLE_REPONDEUR, id_r, a);
    return ecrire_engagement(&l->r, engagement) && repondre_engagement(&l->i, engagement, cles_i) &&
           repondre_cles(&l->r, cles_i, cles_r) && lire_cles(&l->i, cles_r) && ecrire_confirmation(&l->i, conf_i) &&
           ecrire_confirmation(&l->r, conf_r) && verifier_confirmation(&l->i, conf_r, &l->session_i) &&
           verifier_confirmation(&l->r, conf_i, &l->session_r);
}

static int octets_nuls(const uint8_t *p, size_t taille)
{
    for (size_t k = 0; k < taille; k++)
        if (p[k])
            return 0;
    return 1;
}

static void tester_identite(void)
{
    IdentitePoste a = identite(1), a_bis = identite(1), b = identite(2);
    VERIFIER(memcmp(a.publique, a_bis.publique, TAILLE_CLE) == 0);
    VERIFIER(memcmp(a.publique, b.publique, TAILLE_CLE) != 0);
    VERIFIER(memcmp(a.publique, a.privee, TAILLE_CLE) != 0);
}

static void tester_poignee(void)
{
    static Liaison l, l_bis, l_autre;
    IdentitePoste id_i = identite(1), id_r = identite(2);
    VERIFIER(poignee_complete(&l, &id_i, &id_r, 10));
    // Chacun connaît la clé d'identité de l'autre, et les deux affichent le même code
    VERIFIER(memcmp(l.i.identite_autre, id_r.publique, TAILLE_CLE) == 0);
    VERIFIER(memcmp(l.r.identite_autre, id_i.publique, TAILLE_CLE) == 0);
    VERIFIER(l.i.code == l.r.code && l.i.code < CODE_CONFIRMATION_MAX);
    // Ce que l'un envoie, l'autre le reçoit ; une clé par sens ; compteurs à zéro
    VERIFIER(memcmp(l.session_i.envoi.cle, l.session_r.reception.cle, TAILLE_CLE) == 0);
    VERIFIER(memcmp(l.session_r.envoi.cle, l.session_i.reception.cle, TAILLE_CLE) == 0);
    VERIFIER(memcmp(l.session_i.envoi.cle, l.session_i.reception.cle, TAILLE_CLE) != 0);
    VERIFIER(l.session_i.envoi.compteur == 0 && l.session_i.reception.compteur == 0);
    // Secrets de la poignée de main effacés
    VERIFIER(octets_nuls(l.i.jetable_privee, TAILLE_CLE) && octets_nuls(l.r.jetable_privee, TAILLE_CLE));
    VERIFIER(octets_nuls(l.i.identite.privee, TAILLE_CLE) && octets_nuls(l.r.identite.privee, TAILLE_CLE));
    // Mêmes tirages : même résultat. Autres clés jetables : autre session et autre code.
    VERIFIER(poignee_complete(&l_bis, &id_i, &id_r, 10));
    VERIFIER(memcmp(l.session_i.envoi.cle, l_bis.session_i.envoi.cle, TAILLE_CLE) == 0);
    VERIFIER(poignee_complete(&l_autre, &id_i, &id_r, 11));
    VERIFIER(memcmp(l.session_i.envoi.cle, l_autre.session_i.envoi.cle, TAILLE_CLE) != 0);
    VERIFIER(l.i.code != l_autre.i.code);
    // Une fois terminée, plus aucune étape n'est acceptée
    uint8_t conf[TAILLE_CONFIRMATION];
    VERIFIER(!ecrire_confirmation(&l.i, conf));
}

static void tester_ordre_des_etapes(void)
{
    static PoigneeDeMain i, r;
    IdentitePoste id_i = identite(1), id_r = identite(2);
    uint8_t a[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], cles[TAILLE_CLES_POIGNEE], conf[TAILLE_CONFIRMATION];
    SessionChiffree session;
    memset(cles, 0, sizeof cles);
    alea(a, 20);
    commencer_poignee(&i, ROLE_INITIATEUR, &id_i, a);
    commencer_poignee(&r, ROLE_REPONDEUR, &id_r, a);
    // Étapes de l'autre rôle refusées
    VERIFIER(!ecrire_engagement(&i, engagement));
    commencer_poignee(&i, ROLE_INITIATEUR, &id_i, a);
    VERIFIER(!lire_cles(&i, cles));
    // Confirmation avant les clés : refusée
    VERIFIER(!ecrire_confirmation(&r, conf));
    // Après un refus, la poignée de main est abandonnée
    VERIFIER(!ecrire_engagement(&r, engagement));
    // Vérifier la confirmation de l'autre avant d'avoir écrit la sienne : refusé
    static Liaison l;
    uint8_t cles_i[TAILLE_CLES_POIGNEE], cles_r[TAILLE_CLES_POIGNEE], conf_r[TAILLE_CONFIRMATION];
    alea(a, 21);
    commencer_poignee(&l.i, ROLE_INITIATEUR, &id_i, a);
    commencer_poignee(&l.r, ROLE_REPONDEUR, &id_r, a);
    VERIFIER(ecrire_engagement(&l.r, engagement) && repondre_engagement(&l.i, engagement, cles_i) &&
             repondre_cles(&l.r, cles_i, cles_r) && lire_cles(&l.i, cles_r) && ecrire_confirmation(&l.r, conf_r));
    VERIFIER(!verifier_confirmation(&l.i, conf_r, &session));
}

// Le répondeur révèle d'autres clés que celles de son engagement : un intrus qui aurait attendu de voir les clés
// de l'initiateur pour choisir les siennes
static void tester_engagement_trahi(void)
{
    static PoigneeDeMain i, r, r2;
    IdentitePoste id_i = identite(1), id_r = identite(2);
    uint8_t a[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], engagement2[TAILLE_ENGAGEMENT],
        cles_i[TAILLE_CLES_POIGNEE], cles_r2[TAILLE_CLES_POIGNEE];
    alea(a, 30);
    commencer_poignee(&i, ROLE_INITIATEUR, &id_i, a);
    commencer_poignee(&r, ROLE_REPONDEUR, &id_r, a);
    alea(a, 31);
    commencer_poignee(&r2, ROLE_REPONDEUR, &id_r, a);
    VERIFIER(ecrire_engagement(&r, engagement));
    VERIFIER(ecrire_engagement(&r2, engagement2));
    VERIFIER(repondre_engagement(&i, engagement, cles_i));
    VERIFIER(repondre_cles(&r2, cles_i, cles_r2));
    VERIFIER(!lire_cles(&i, cles_r2));
    VERIFIER(octets_nuls(i.jetable_privee, TAILLE_CLE));
}

// Clés modifiées en route : chacun calcule une autre session, les confirmations ne concordent pas
static void tester_cles_alterees(void)
{
    static PoigneeDeMain i, r;
    IdentitePoste id_i = identite(1), id_r = identite(2);
    uint8_t a[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], cles_i[TAILLE_CLES_POIGNEE],
        cles_r[TAILLE_CLES_POIGNEE], conf_i[TAILLE_CONFIRMATION], conf_r[TAILLE_CONFIRMATION];
    SessionChiffree session;
    alea(a, 40);
    commencer_poignee(&i, ROLE_INITIATEUR, &id_i, a);
    alea(a, 41);
    commencer_poignee(&r, ROLE_REPONDEUR, &id_r, a);
    VERIFIER(ecrire_engagement(&r, engagement) && repondre_engagement(&i, engagement, cles_i));
    cles_i[5] ^= 0x10;  // clé jetable de l'initiateur
    VERIFIER(repondre_cles(&r, cles_i, cles_r) && lire_cles(&i, cles_r));
    VERIFIER(ecrire_confirmation(&i, conf_i) && ecrire_confirmation(&r, conf_r));
    VERIFIER(!verifier_confirmation(&i, conf_r, &session));
    VERIFIER(!verifier_confirmation(&r, conf_i, &session));
    VERIFIER(octets_nuls(r.session.envoi.cle, TAILLE_CLE));
}

// Un intrus annonce la clé publique d'identité du vrai répondeur sans en détenir la clé privée
static void tester_fausse_identite(void)
{
    static PoigneeDeMain i, intrus;
    IdentitePoste id_i = identite(1), id_r = identite(2), id_intrus = identite(3);
    memcpy(id_intrus.publique, id_r.publique, TAILLE_CLE);
    uint8_t a[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], cles_i[TAILLE_CLES_POIGNEE],
        cles_intrus[TAILLE_CLES_POIGNEE], conf_i[TAILLE_CONFIRMATION], conf_intrus[TAILLE_CONFIRMATION];
    SessionChiffree session;
    alea(a, 50);
    commencer_poignee(&i, ROLE_INITIATEUR, &id_i, a);
    alea(a, 51);
    commencer_poignee(&intrus, ROLE_REPONDEUR, &id_intrus, a);
    VERIFIER(ecrire_engagement(&intrus, engagement) && repondre_engagement(&i, engagement, cles_i) &&
             repondre_cles(&intrus, cles_i, cles_intrus) && lire_cles(&i, cles_intrus));
    VERIFIER(memcmp(i.identite_autre, id_r.publique, TAILLE_CLE) == 0);
    VERIFIER(ecrire_confirmation(&i, conf_i) && ecrire_confirmation(&intrus, conf_intrus));
    VERIFIER(!verifier_confirmation(&i, conf_intrus, &session));
}

// Clé jetable nulle (point d'ordre faible) : le Diffie-Hellman donnerait zéro, une valeur connue de tous
static void tester_cle_faible(void)
{
    static PoigneeDeMain r;
    IdentitePoste id_i = identite(1), id_r = identite(2);
    uint8_t a[TAILLE_ALEA], engagement[TAILLE_ENGAGEMENT], cles_i[TAILLE_CLES_POIGNEE],
        cles_r[TAILLE_CLES_POIGNEE];
    alea(a, 60);
    commencer_poignee(&r, ROLE_REPONDEUR, &id_r, a);
    VERIFIER(ecrire_engagement(&r, engagement));
    memset(cles_i, 0, TAILLE_CLE);
    memcpy(cles_i + TAILLE_CLE, id_i.publique, TAILLE_CLE);
    VERIFIER(!repondre_cles(&r, cles_i, cles_r));
    // Clé d'identité nulle : refusée aussi
    commencer_poignee(&r, ROLE_REPONDEUR, &id_r, a);
    VERIFIER(ecrire_engagement(&r, engagement));
    alea(cles_i, 61);
    memset(cles_i + TAILLE_CLE, 0, TAILLE_CLE);
    VERIFIER(!repondre_cles(&r, cles_i, cles_r));
}

static void tester_messages(void)
{
    static Liaison l, l_autre;
    IdentitePoste id_i = identite(1), id_r = identite(2);
    VERIFIER(poignee_complete(&l, &id_i, &id_r, 70));
    VERIFIER(poignee_complete(&l_autre, &id_i, &id_r, 71));

    const uint8_t entete[6] = {4, 0, 11, 0, 0, 0};
    const char *texte = "mot de passe : secret";
    size_t taille = strlen(texte);
    uint8_t chiffre[64], clair[64], mac[TAILLE_MAC];
    // Aller-retour
    VERIFIER(chiffrer_message(&l.session_i.envoi, entete, sizeof entete, (const uint8_t *)texte, taille, chiffre,
                              mac));
    VERIFIER(memcmp(chiffre, texte, taille) != 0);
    VERIFIER(l.session_i.envoi.compteur == 1);
    VERIFIER(dechiffrer_message(&l.session_r.reception, entete, sizeof entete, chiffre, taille, mac, clair));
    VERIFIER(memcmp(clair, texte, taille) == 0 && l.session_r.reception.compteur == 1);

    // Rejoué : refusé, et le compteur ne bouge pas
    VERIFIER(!dechiffrer_message(&l.session_r.reception, entete, sizeof entete, chiffre, taille, mac, clair));
    VERIFIER(l.session_r.reception.compteur == 1);

    // Contenu, en-tête ou code d'authentification altéré : refusé
    uint8_t chiffre2[64], mac2[TAILLE_MAC], entete2[6];
    VERIFIER(chiffrer_message(&l.session_i.envoi, entete, sizeof entete, (const uint8_t *)texte, taille, chiffre2,
                              mac2));
    SensChiffre reception = l.session_r.reception;
    chiffre2[3] ^= 1;
    VERIFIER(!dechiffrer_message(&reception, entete, sizeof entete, chiffre2, taille, mac2, clair));
    chiffre2[3] ^= 1;
    memcpy(entete2, entete, sizeof entete);
    entete2[0] = 8;
    VERIFIER(!dechiffrer_message(&reception, entete2, sizeof entete2, chiffre2, taille, mac2, clair));
    mac2[0] ^= 1;
    VERIFIER(!dechiffrer_message(&reception, entete, sizeof entete, chiffre2, taille, mac2, clair));
    mac2[0] ^= 1;
    // Tronqué : refusé
    VERIFIER(!dechiffrer_message(&reception, entete, sizeof entete, chiffre2, taille - 1, mac2, clair));
    VERIFIER(dechiffrer_message(&reception, entete, sizeof entete, chiffre2, taille, mac2, clair));

    // Réordonné : le troisième lu avant le deuxième est refusé
    reception = l.session_r.reception;  // attend le deuxième
    uint8_t chiffre3[64], mac3[TAILLE_MAC];
    VERIFIER(chiffrer_message(&l.session_i.envoi, entete, sizeof entete, (const uint8_t *)texte, taille, chiffre3,
                              mac3));
    VERIFIER(!dechiffrer_message(&reception, entete, sizeof entete, chiffre3, taille, mac3, clair));

    // D'une autre session, ou renvoyé à son émetteur : refusé
    VERIFIER(!dechiffrer_message(&l_autre.session_r.reception, entete, sizeof entete, chiffre, taille, mac, clair));
    VERIFIER(!dechiffrer_message(&l.session_i.reception, entete, sizeof entete, chiffre, taille, mac, clair));

    // Même texte envoyé deux fois : deux chiffrés différents
    VERIFIER(memcmp(chiffre, chiffre3, taille) != 0);

    // Chiffrement sur place, sans en-tête, et message vide
    uint8_t tampon[64];
    memcpy(tampon, texte, taille);
    VERIFIER(chiffrer_message(&l.session_r.envoi, NULL, 0, tampon, taille, tampon, mac));
    VERIFIER(dechiffrer_message(&l.session_i.reception, NULL, 0, tampon, taille, mac, tampon));
    VERIFIER(memcmp(tampon, texte, taille) == 0);
    VERIFIER(chiffrer_message(&l.session_r.envoi, entete, sizeof entete, NULL, 0, NULL, mac));
    VERIFIER(dechiffrer_message(&l.session_i.reception, entete, sizeof entete, NULL, 0, mac, NULL));

    // Compteur épuisé : plus d'envoi
    SensChiffre envoi = l.session_i.envoi;
    envoi.compteur = UINT64_MAX;
    VERIFIER(!chiffrer_message(&envoi, entete, sizeof entete, (const uint8_t *)texte, taille, chiffre, mac));

    effacer_session(&l.session_i);
    VERIFIER(octets_nuls(l.session_i.envoi.cle, TAILLE_CLE) && octets_nuls(l.session_i.reception.cle, TAILLE_CLE));
}

int main(void)
{
    tester_identite();
    tester_poignee();
    tester_ordre_des_etapes();
    tester_engagement_trahi();
    tester_cles_alterees();
    tester_fausse_identite();
    tester_cle_faible();
    tester_messages();
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
