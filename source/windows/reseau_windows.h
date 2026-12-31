// Liaison TCP entre deux postes, qui transporte les messages du protocole (protocole.h).
#ifndef RESEAU_WINDOWS_H
#define RESEAU_WINDOWS_H

#include <winsock2.h>
#include <windows.h>

#include <stdint.h>

#include "chiffrement.h"

typedef struct Liaison Liaison;

int demarrer_reseau(void);

// Pour les essais : s'il existe, cet événement de la session est signalé dès que attendre_liaison écoute
#define NOM_EVENEMENT_ECOUTE L"PartageFenetresEcoute"

// Pour les essais : les écoutes suivantes n'acceptent que les programmes de ce poste (127.0.0.1).
// Le pare-feu de Windows n'a alors rien à demander, même pour un programme neuf.
void ecouter_ce_poste_seulement(void);

// Aucun autre programme n'écoute sur ce port, et Windows ne l'a pas réservé
int port_libre(uint16_t port);
// Port où ce poste peut écouter : habituel s'il se libère avant patience_ms, sinon le premier libre à partir de
// PORT_PARTAGE, sinon un port donné par Windows. Renvoie 0 s'il n'y en a aucun.
uint16_t choisir_port(uint16_t habituel, DWORD patience_ms);

// Attend qu'un poste se connecte sur ce port, et renvoie la liaison avec lui.
// adresse_distante reçoit son adresse, sous forme de texte.
Liaison *attendre_liaison(uint16_t port, char *adresse_distante, size_t taille);

Liaison *etablir_liaison(const char *adresse, uint16_t port);

// Comme attendre_liaison et etablir_liaison, mais en renonçant au bout du délai : renvoient alors NULL. guetter_liaison
// renonce aussi, en un dixième de seconde, quand *arret n'est plus nul (arret peut être NULL).
Liaison *guetter_liaison(uint16_t port, DWORD delai_ms, const volatile LONG *arret, char *adresse_distante,
                         size_t taille);
Liaison *tenter_liaison(const char *adresse, uint16_t port, DWORD delai_ms);
// Tente tous ces noms et adresses à la fois, au plus delai_ms ; une adresse désignée par plusieurs noms n'est tentée
// qu'une fois, et au plus FD_SETSIZE sont tentées. Les noms sont cherchés en arrière-plan (noms_reseau.h) : un nom
// long à trouver ne retarde pas la tentative, il sert à la suivante. Renvoie la première
// liaison établie (au même instant, celle du plus petit rang), les autres connexions étant aussitôt abandonnées ;
// *rang reçoit le rang du nom ou de l'adresse qui a répondu. Renvoie NULL si aucun n'a répondu.
// ports (peut être NULL) : le port de chacune, 0 pour port
Liaison *tenter_liaisons(const char *const *adresses, const uint16_t *ports, int nombre, uint16_t port, DWORD delai_ms,
                         int *rang);
// tenter_liaisons laisse de côté cette adresse IP, quel que soit le nom qui y mène, jusqu'à tenter_toutes_les_adresses.
// Un poste à cette adresse peut toujours se connecter à celui-ci.
void ne_plus_tenter(const char *ip);
void tenter_toutes_les_adresses(void);
// Adresse IP de l'autre bout de la liaison, en texte. Renvoie 0 si elle est inconnue.
int adresse_de_l_autre(Liaison *liaison, char *texte, size_t taille);
// Adresse IP de ce poste par laquelle passe la liaison, en texte. Renvoie 0 si elle est inconnue.
int adresse_locale(Liaison *liaison, char *texte, size_t taille);
// Adresse IP de ce poste que Windows choisirait maintenant pour joindre cette adresse distante, par l'interface qu'il
// préfère (métrique la plus basse : le câble avant le Wi-Fi). Renvoie 0 si elle est inconnue, ou si l'adresse
// distante n'est joignable que par une passerelle : réseau privé virtuel ou autre réseau, dont le chemin n'est pas
// forcément le bon.
int adresse_preferee_vers(const char *adresse_distante, char *texte, size_t taille);

// Envoie un message complet. Plusieurs fils peuvent envoyer sur la même liaison : les messages ne se mêlent pas.
// Un message de plus de TAILLE_MORCEAU octets part en morceaux (morceaux.h), entre lesquels passent les petits.
int envoyer_message(Liaison *liaison, uint16_t type, const uint8_t *contenu, uint32_t longueur);

// Attend le message suivant. *contenu désigne un tampon propre à la liaison, valable jusqu'au prochain appel.
// Renvoie 0 si la liaison est coupée, si le message annoncé dépasse la taille maximale, ou si un message chiffré
// est refusé : la liaison est alors coupée et liaison_falsifiee le dit.
int recevoir_message(Liaison *liaison, uint16_t *type, const uint8_t **contenu, uint32_t *longueur);

// Sans attendre ni rien lire : 1 si un message dont le contenu a cette longueur est arrivé en entier, recevoir_message ne
// bloquera donc pas ; 0 si rien n'est arrivé ou s'il en manque ; -1 si l'autre poste a coupé la liaison.
int message_arrive(Liaison *liaison, uint32_t longueur);

// À partir de là, tous les messages sont chiffrés avec les clés de la session, dans les deux sens.
// À appeler une fois la poignée de main terminée, avant tout autre envoi.
void chiffrer_liaison(Liaison *liaison, const SessionChiffree *session);
int liaison_falsifiee(Liaison *liaison);

// À partir de là, la liaison est coupée quand l'autre poste se tait plus de silence_max_ms (il doit donc envoyer au
// moins un message plus souvent), et un envoi bloqué abandonne au bout du même délai.
void surveiller_silence(Liaison *liaison, DWORD silence_max_ms);
// Démarre un fil qui envoie MESSAGE_PRESENCE quand rien n'est parti depuis periode_ms. Il vit avec la liaison, à
// travers les reprises, jusqu'à fermer_liaison.
void entretenir_presence(Liaison *liaison, DWORD periode_ms);
// Durée du silence qui a fait couper la liaison, ou 0
LONG64 silence_constate(Liaison *liaison);

// Premier signe de la coupure, noté depuis la dernière reprise
typedef enum {
    COUPURE_INCONNUE = 0,
    COUPURE_FERMEE_PAR_L_AUTRE,  // fin de connexion reçue de l'autre poste
    COUPURE_RECEPTION,           // réception refusée par Windows, avec son code d'erreur
    COUPURE_ATTENTE,             // attente des données refusée par Windows, avec son code d'erreur
    COUPURE_ENVOI,               // envoi refusé par Windows, avec son code d'erreur
    COUPURE_ICI,                 // couper_liaison ou fermer_prise appelés sur ce poste
    COUPURE_SILENCE,
    COUPURE_MESSAGE_REFUSE,      // en-tête illisible, taille trop grande ou authentification refusée
} CauseCoupure;
// Renvoie la cause et met dans *erreur le code de Windows (WSAGetLastError), 0 s'il n'y en a pas. *depuis_ms reçoit
// le temps écoulé depuis ce premier signe.
CauseCoupure cause_coupure(Liaison *liaison, int *erreur, LONG64 *depuis_ms);
const char *nom_cause_coupure(CauseCoupure cause);
LONG64 depuis_dernier_envoi(Liaison *liaison);  // en ms
// Pour les essais : pendant duree_ms, ce poste n'envoie plus rien et ignore ce qu'il reçoit, comme si le réseau
// était coupé
void simuler_trou_noir(Liaison *liaison, DWORD duree_ms);
DWORD reste_du_trou_noir(Liaison *liaison);  // en ms, 0 hors du trou noir

// La liaison est coupée : sa prise est fermée (le port d'écoute redevient libre), et les envois des autres fils
// échouent sans attendre jusqu'à reprendre_liaison
void fermer_prise(Liaison *liaison);
// La nouvelle connexion, chiffrée, prend la place de l'ancienne dans liaison : les fils qui s'en servent n'ont rien
// à changer. nouvelle est libérée. À appeler par le fil de réception, seul à lire la liaison.
void reprendre_liaison(Liaison *liaison, Liaison *nouvelle);

// Interrompt les envois et réceptions en cours, depuis n'importe quel fil
void couper_liaison(Liaison *liaison);
void fermer_liaison(Liaison *liaison);

#endif
