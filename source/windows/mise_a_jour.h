// Mise à jour d'un poste par l'autre : fournir un paquet, ou le recevoir et le vérifier (echange_mise_a_jour.h),
// puis le lancer. C'est lui qui s'installe (paquet_echange.c).
//
// Dans le dossier de chaque poste :
//   paquets\windows-x64.paquet (ou linux, arm64) et windows-x64.paquet.descriptif : ce qu'il peut fournir ;
//   recu\mise_a_jour.paquet et mise_a_jour.paquet.descriptif : le paquet reçu et vérifié ;
//   recu\mise_a_jour.paquet.partiel : réception en cours, ou interrompue. Elle reprend si l'autre poste redonne le même
//   descriptif ;
//   resultat_mise_a_jour.txt : ce qu'a donné la dernière installation, renommé resultat_mise_a_jour.vu.txt une fois
//   montré à l'utilisateur ;
//   version_ecartee.txt : numéro de la dernière version refusée par l'utilisateur.
#ifndef MISE_A_JOUR_H
#define MISE_A_JOUR_H

#include "reseau_windows.h"

#include "echange_mise_a_jour.h"
#include "resultat_mise_a_jour.h"

// Version de Windows, sans l'adaptation que le système fait selon le manifeste du programme
VersionSysteme systeme_de_ce_poste(void);

// Pour calculer_empreinte et verifier_contenu : contexte est un HANDLE, lu à partir de sa position
int lire_paquet_ouvert(void *contexte, uint8_t *tampon, int taille);

typedef struct {
    const WCHAR *dossier;
    const ClePublique *cles;
    int nb_cles;
    const volatile LONG *arret;  // abandon demandé quand il n'est plus nul
    // Tient lieu de recevoir_message quand un autre fil lit la liaison (mise_a_jour_en_session.h). NULL : elle-même.
    int (*attendre_message)(Liaison *liaison, uint16_t *type, const uint8_t **contenu, uint32_t *longueur);
} EchangeLocal;

// Qui demande et qui répond : c'est le numéro de version qui le dit, quel que soit le protocole
typedef enum {
    ROLE_MISE_A_JOUR_AUCUN,     // même version, ou un des deux postes ne sait pas échanger
    ROLE_MISE_A_JOUR_FOURNIR,   // ce poste est le plus récent
    ROLE_MISE_A_JOUR_RECEVOIR,  // il est le plus ancien, et une clé est inscrite : sans elle, tout serait refusé
} RoleMiseAJour;
RoleMiseAJour role_de_ce_poste(const EchangeLocal *local, const FichePoste *autre);

typedef enum {
    MISE_A_JOUR_RECUE,         // paquet entier et vérifié
    MISE_A_JOUR_REFUSEE,       // par ce poste ou par l'autre : recommencer donnerait le même résultat
    MISE_A_JOUR_INTERROMPUE,   // coupée en route, avec des octets de plus qu'au départ : à reprendre tout de suite
    MISE_A_JOUR_SANS_PROGRES,  // coupée ou en erreur sans rien de plus : à reprendre plus tard
} IssueMiseAJour;

// Demande à l'autre poste le paquet de cette version, et le reçoit. paquet reçoit son chemin après MISE_A_JOUR_RECUE.
// *raison dit pourquoi après MISE_A_JOUR_REFUSEE.
// La liaison doit être sous surveillance du silence.
IssueMiseAJour recevoir_mise_a_jour(Liaison *liaison, const EchangeLocal *local, const FichePoste *acceptee,
                                    WCHAR paquet[MAX_PATH], const char **raison);

// Écrit dans fichier la suite du paquet, à partir de *recus, qui suit l'avancement ; peut le reprendre du début.
// Renvoie 1 une fois le paquet entier.
typedef int (*TelechargerVers)(void *contexte, HANDLE fichier, uint32_t *recus, uint32_t taille);

// Même réception, depuis le site officiel (site_officiel.h). descriptif : celui de signe, déjà vérifié.
IssueMiseAJour recevoir_du_site(const EchangeLocal *local, const uint8_t *signe, uint32_t taille_signe,
                                const DescriptifPaquet *descriptif, TelechargerVers telecharger, void *contexte,
                                WCHAR paquet[MAX_PATH]);

#define TAILLE_NOM_PAQUET 32
// windows-x64.paquet : le même nom dans paquets\ et sur le site officiel. Renvoie 0 si le système ou le processeur est inconnu.
int nommer_paquet(uint8_t systeme, uint8_t processeur, WCHAR nom[TAILLE_NOM_PAQUET]);

// Ce poste a-t-il un paquet pour le système et le processeur de l'autre ?
int paquet_disponible(const EchangeLocal *local, const FichePoste *autre);
// Répond aux demandes de l'autre poste, jusqu'à ce qu'il ferme la liaison ou se taise
void fournir_paquets(Liaison *liaison, const EchangeLocal *local);

// Vérifie de nouveau le paquet reçu (signature, version, contenu), puis le lance avec les arguments de son descriptif.
// Renvoie son processus, ou NULL : *raison dit alors pourquoi. *descriptif reste vide si la signature est refusée.
HANDLE lancer_paquet_recu(const EchangeLocal *local, DescriptifPaquet *descriptif, const char **raison);

// Le paquet reçu, installé, devient celui que ce poste fournit pour son propre système.
// Il peut être en cours d'exécution.
int ranger_paquet_recu(const WCHAR *dossier);
// En cours d'exécution, le paquet reste jusqu'à la prochaine réception ; sans descriptif, il ne peut plus être lancé
void effacer_paquet_recu(const WCHAR *dossier);

int enregistrer_resultat(const WCHAR *dossier, const ResultatMiseAJour *resultat);
// Résultat pas encore montré. Renvoie 0 s'il n'y en a pas, ou s'il est illisible.
int charger_resultat(const WCHAR *dossier, ResultatMiseAJour *resultat);
// De même, déjà montré ou non
int charger_dernier_resultat(const WCHAR *dossier, ResultatMiseAJour *resultat);
int ranger_resultat_montre(const WCHAR *dossier);

int enregistrer_version_ecartee(const WCHAR *dossier, const FichePoste *version);
int charger_version_ecartee(const WCHAR *dossier, FichePoste *version);
void oublier_refus_et_resultats(const WCHAR *dossier);

// Dernière recherche sur le site officiel, et le descriptif signé de la version qu'elle a trouvée
typedef struct {
    uint64_t date;        // secondes depuis 1601 ; 0 : jamais
    FichePoste signalee;  // dernière version dont l'utilisateur a été prévenu
} RechercheSite;
int enregistrer_recherche_du_site(const WCHAR *dossier, const RechercheSite *recherche);
int charger_recherche_du_site(const WCHAR *dossier, RechercheSite *recherche);
int enregistrer_descriptif_du_site(const WCHAR *dossier, const uint8_t *signe, uint32_t taille);
// Renvoie sa taille, 0 s'il n'y en a pas
uint32_t charger_descriptif_du_site(const WCHAR *dossier, uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE]);

#endif
