// Mise à jour d'un poste par l'autre pendant le partage : même protocole, mais pas la même version.
// L'échange est celui de mise_a_jour.h. Un seul fil lit la liaison, et il ne doit rien attendre : il dépose ici les
// messages de l'échange, qu'un fil à part traite avec les fichiers et les vérifications.
//
// Une coupure interrompt l'échange, qui reprend avec la liaison.
// Si elle dure, l'appelant retire la proposition (accord_mise_a_jour.h) : la question est à reposer.
#ifndef MISE_A_JOUR_EN_SESSION_H
#define MISE_A_JOUR_EN_SESSION_H

#include "mise_a_jour.h"

// Remet le paquet reçu à qui l'installe. Renvoie 0 si c'est impossible.
typedef int (*InstallerPaquet)(const WCHAR *paquet);

// Reçoit la version que l'utilisateur a acceptée et la remet à installer (NULL : personne).
// Un refus met fin à l'accord, avec sa raison.
IssueMiseAJour recevoir_version_acceptee(Liaison *liaison, const EchangeLocal *local, const FichePoste *autre,
                                         InstallerPaquet installer);

// Mise à jour acceptée d'avance : elle coupe un partage en cours,
// et attend donc que plus personne ne se serve des deux postes.
// Celui qui fournit dit à l'autre depuis quand il est inactif (MESSAGE_INACTIVITE) ;
// sans nouvelles de lui, rien n'est installé.
#define INACTIVITE_AVANT_INSTALLATION_MS (5 * 60 * 1000)
#define PERIODE_INACTIVITE_MS (10 * 1000)
typedef struct {
    int (*voulue)(void);           // le réglage, relu à chaque fois ; NULL : jamais d'accord automatique
    DWORD (*inactivite_ms)(void);  // temps écoulé sans clavier ni souris sur ce poste ; NULL : celui de Windows
    DWORD duree_ms, periode_ms;    // 0 : les valeurs ci-dessus
} AccordAutomatique;

// À appeler avant le fil de réception, quand l'autre poste est connu. Propose sa version si elle est plus récente,
// ou se tient prêt à fournir celle d'ici. Sans rien à faire, ou si l'autre poste ne sait pas échanger,
// ne démarre rien.
void demarrer_mise_a_jour_en_session(Liaison *liaison, const EchangeLocal *local, const FichePoste *autre,
                                     InstallerPaquet installer, const AccordAutomatique *automatique);

// --- Par le fil de réception

// Messages de TypeMessageMiseAJour. Au-delà de quelques messages en attente, les suivants sont ignorés.
void deposer_message_mise_a_jour(uint16_t type, const uint8_t *contenu, uint32_t longueur);
void suspendre_mise_a_jour_en_session(void);
void reprendre_mise_a_jour_en_session(void);

// Une fois la liaison coupée pour de bon : un envoi en cours échoue alors aussitôt
void arreter_mise_a_jour_en_session(void);

#endif
