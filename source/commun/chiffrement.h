// Chiffrement des échanges entre deux postes : identité de chaque poste, poignée de main à chaque liaison, puis
// messages chiffrés et authentifiés. Code portable : le hasard est fourni par l'appelant.
//
// Poignée de main, I étant le poste qui se connecte (initiateur) et R celui qui attend (répondeur) :
//   1. R → I : engagement, empreinte des clés publiques jetable et d'identité de R
//   2. I → R : clés publiques jetable et d'identité de I
//   3. R → I : clés publiques jetable et d'identité de R ; I vérifie qu'elles redonnent l'engagement
//   4. chacun envoie sa confirmation, et vérifie celle de l'autre
// La clé de session vient de trois Diffie-Hellman croisés (identité de I et jetable de R, jetable de I et identité
// de R, les deux jetables) : seul le détenteur de la clé privée d'identité annoncée peut la calculer.
// L'engagement empêche un intrus de choisir ses clés pour obtenir le même code de confirmation sur les deux postes.
//
// Chaque sens a sa clé et son compteur de messages, qui sert de nonce et n'est pas transmis : un message altéré,
// rejoué, réordonné ou venu d'une autre session est refusé.
#ifndef CHIFFREMENT_H
#define CHIFFREMENT_H

#include <stddef.h>
#include <stdint.h>

#define TAILLE_CLE 32
#define TAILLE_ALEA 32
#define TAILLE_ENGAGEMENT 32
#define TAILLE_CLES_POIGNEE 64  // clé publique jetable, puis clé publique d'identité
#define TAILLE_CONFIRMATION 32
#define TAILLE_MAC 16
#define CODE_CONFIRMATION_MAX 1000000u  // le code a 6 chiffres : l'afficher avec "%06u"

typedef struct {
    uint8_t privee[TAILLE_CLE];
    uint8_t publique[TAILLE_CLE];
} IdentitePoste;

// alea : 32 octets tirés au hasard, une fois pour toutes
void creer_identite(IdentitePoste *identite, const uint8_t alea[TAILLE_ALEA]);

typedef struct {
    uint8_t cle[TAILLE_CLE];
    uint64_t compteur;
} SensChiffre;

typedef struct {
    SensChiffre envoi;
    SensChiffre reception;
} SessionChiffree;

typedef enum { ROLE_INITIATEUR, ROLE_REPONDEUR } RolePoignee;

// Les champs sont propres au module, sauf identite_autre et code, à lire une fois la poignée de main terminée
typedef struct {
    RolePoignee role;
    int etape;
    IdentitePoste identite;
    uint8_t jetable_privee[TAILLE_CLE];
    uint8_t jetable_publique[TAILLE_CLE];
    uint8_t engagement[TAILLE_ENGAGEMENT];
    uint8_t jetable_autre[TAILLE_CLE];
    uint8_t identite_autre[TAILLE_CLE];  // clé publique d'identité de l'autre poste
    uint8_t confirmation_envoyee[TAILLE_CONFIRMATION];
    uint8_t confirmation_attendue[TAILLE_CONFIRMATION];
    SessionChiffree session;
    uint32_t code;  // code de confirmation, le même sur les deux postes, à faire comparer à l'appairage
} PoigneeDeMain;

// alea : 32 octets tirés au hasard à chaque liaison, pour la clé jetable
void commencer_poignee(PoigneeDeMain *poignee, RolePoignee role, const IdentitePoste *identite,
                       const uint8_t alea[TAILLE_ALEA]);

// Chaque étape renvoie 0 si elle est appelée hors de son tour ou si ce qui est reçu ne convient pas : la poignée de
// main est alors abandonnée, et ses secrets effacés.
// Étape 1, répondeur
int ecrire_engagement(PoigneeDeMain *poignee, uint8_t engagement[TAILLE_ENGAGEMENT]);
// Étape 2, initiateur : reçoit l'engagement et écrit ses clés
int repondre_engagement(PoigneeDeMain *poignee, const uint8_t engagement[TAILLE_ENGAGEMENT],
                        uint8_t cles[TAILLE_CLES_POIGNEE]);
// Étape 3, répondeur : reçoit les clés de l'initiateur et écrit les siennes
int repondre_cles(PoigneeDeMain *poignee, const uint8_t cles_recues[TAILLE_CLES_POIGNEE],
                  uint8_t cles[TAILLE_CLES_POIGNEE]);
// Étape 3, initiateur : reçoit les clés du répondeur
int lire_cles(PoigneeDeMain *poignee, const uint8_t cles_recues[TAILLE_CLES_POIGNEE]);
// Étape 4, les deux postes : écrire sa confirmation, puis vérifier celle de l'autre. En cas de succès, *session
// reçoit les clés et compteurs de la liaison, et les secrets de la poignée de main sont effacés.
int ecrire_confirmation(PoigneeDeMain *poignee, uint8_t confirmation[TAILLE_CONFIRMATION]);
int verifier_confirmation(PoigneeDeMain *poignee, const uint8_t confirmation[TAILLE_CONFIRMATION],
                          SessionChiffree *session);

// Chiffre taille octets de clair vers chiffre (le même tampon est permis), et authentifie aussi entete, transmis en
// clair. Renvoie 0 si le compteur est épuisé.
int chiffrer_message(SensChiffre *sens, const uint8_t *entete, size_t taille_entete, const uint8_t *clair,
                     size_t taille, uint8_t *chiffre, uint8_t mac[TAILLE_MAC]);
// Renvoie 0 si le message ne vient pas de l'autre poste tel quel, à son rang : la liaison doit alors être coupée
int dechiffrer_message(SensChiffre *sens, const uint8_t *entete, size_t taille_entete, const uint8_t *chiffre,
                       size_t taille, const uint8_t mac[TAILLE_MAC], uint8_t *clair);

// Efface les clés d'une session terminée
void effacer_session(SessionChiffree *session);

#endif
