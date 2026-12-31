// Accord de l'utilisateur pour mettre ce poste à jour avec la version de l'autre, et résultat à lui montrer.
// Le poste (poste.c) annonce la version proposée ; l'icône pose la question et répond par le tube (etat_liaison.h).
// L'accord vaut pour une seule version, tant qu'elle est proposée. Il n'est pas rangé : un partage relancé avant la
// réception repose la question.
//
// Rangés dans le dossier des mises à jour (mise_a_jour.h), pour ne pas reposer la question ni remontrer un résultat :
// la dernière version refusée par l'utilisateur, et le dernier résultat déjà montré.
#ifndef ACCORD_MISE_A_JOUR_H
#define ACCORD_MISE_A_JOUR_H

#include <stdint.h>
#include <wchar.h>

#include "fiche_poste.h"
#include "resultat_mise_a_jour.h"

typedef enum {
    MISE_A_JOUR_AUCUNE,
    MISE_A_JOUR_PROPOSEE,   // question à poser à l'utilisateur
    MISE_A_JOUR_ECARTEE,    // refusée par lui, ou essayée sans succès : plus de question, mais toujours possible
    MISE_A_JOUR_ACCEPTEE,   // attendue de l'autre poste
    MISE_A_JOUR_INSTALLEE,  // reçue et remise au service, qui l'installe
    MISE_A_JOUR_FOURNIE,    // c'est l'autre poste qui est le plus ancien, et ce poste a le paquet qu'il lui faut
    NB_ETAPES_MISE_A_JOUR
} EtapeMiseAJour;

// Ce que l'icône en sait
typedef struct {
    uint32_t etape;       // EtapeMiseAJour
    uint32_t a_montrer;   // 1 : resultat n'a pas encore été montré à l'utilisateur
    FichePoste proposee;  // version de l'autre poste, de MISE_A_JOUR_PROPOSEE à MISE_A_JOUR_INSTALLEE
    ResultatMiseAJour resultat;
} SuiviMiseAJour;

// Dossier des mises à jour ; NULL : ni refus ni résultat rangés
void suivre_les_mises_a_jour(const wchar_t *dossier);

// --- Côté poste

// L'autre poste a cette version, plus récente, et sait la fournir. Renvoie 1 si l'utilisateur l'a acceptée.
// automatique : il a accepté d'avance toutes les versions (réglage), et le moment convient.
// Une version refusée par lui, ou essayée sans succès, demande quand même sa réponse.
int proposer_version(const FichePoste *autre, int automatique);
// Réception manquée : un accord automatique n'attend pas la suivante, le moment ne conviendra peut-être plus.
// Celui de l'utilisateur reste.
void retirer_l_accord_automatique(void);
// L'autre poste est le plus ancien ; pret : ce poste a un paquet pour lui
void annoncer_fourniture(int pret);
void retirer_la_proposition(void);
// Vrai une seule fois après chaque accord : l'autre poste est alors tenté sans attendre
int accord_tout_neuf(void);
// Pour celui qui attend l'accord sur un fil à part : cet événement (HANDLE) est signalé à chaque accord. NULL : aucun.
void reveiller_a_l_accord(void *evenement);
// Le paquet accepté est reçu et part au service
void noter_l_installation(void);
// Même chose pour une version venue du site officiel. Renvoie 0 si une autre est déjà acceptée ou en cours
// d'installation.
int noter_l_installation_du_site(const FichePoste *version);
// Paquet refusé, ici ou par l'autre poste : l'accord prend fin et la raison est à montrer
void abandonner_la_mise_a_jour(const char *raison);

// --- Côté icône

void lire_le_suivi(SuiviMiseAJour *suivi);
// Sans effet si version n'est plus celle proposée. Accepter une version écartée est permis.
void repondre_a_la_proposition(const FichePoste *version, int acceptee);
// Ce résultat a été montré. Sans effet si un autre l'a remplacé entre-temps.
void noter_resultat_montre(const FichePoste *version, uint32_t issue);

// Pour les essais sans icône : accord donné avant même que la version soit proposée
void accepter_d_avance(const FichePoste *version);

#endif
