// État de la liaison du partage, publié par le partage lancé par le service pour l'icône de la session
// (icone_partage.c). Tube nommé propre à la session : l'icône s'y connecte, lit un EtatLiaison, et, pour répondre à
// une question, écrit une ReponseIcone avant de se déconnecter.
// Seuls le compte de l'utilisateur et SYSTEM y ont accès.
#ifndef ETAT_LIAISON_H
#define ETAT_LIAISON_H

#include <stdint.h>

#include "accord_mise_a_jour.h"
#include "fiche_poste.h"
#include "liste_bouton.h"
#include "nom_produit.h"
#include "suivi_site.h"

// Suivi du numéro de la session
#define FORMAT_NOM_TUBE_ETAT L"\\\\.\\pipe\\" NOM_PRODUIT L"Etat-%lu"
// Celui d'un essai : le partage installé, en pause, garde le sien
#define FORMAT_NOM_TUBE_ETAT_ESSAI L"\\\\.\\pipe\\" NOM_PRODUIT L"EtatEssai-%lu"
#define VERSION_ETAT_LIAISON 14
#define TAILLE_AUTRE_POSTE 64
#define TAILLE_DETAIL_ETAT 128
#define TAILLE_FICHIER_ETAT 780
// Sans réponse dans ce délai, l'appairage est refusé : le temps de lire le code, puis d'aller le comparer et répondre
// sur l'autre poste
#define DELAI_REPONSE_APPAIRAGE_MS 120000

typedef enum {
    LIAISON_RECHERCHE,  // recherche de l'autre poste, à son adresse
    LIAISON_CONNEXION,  // liaison établie : reconnaissance et échange des écrans en cours
    LIAISON_APPAIRAGE,  // poste inconnu : le code de confirmation attend une réponse (demande, code)
    LIAISON_CONNECTEE,  // partage en cours
    LIAISON_COUPEE,     // liaison coupée, reprise en cours
    LIAISON_MODE_ESSAI, // tout est arrêté sauf les écrans virtuels, pour les essais
    LIAISON_TERMINEE,   // l'autre poste s'est arrêté : le service va relancer le partage
    // Recherche du poste attendu (autre) depuis plus de 15 s, toujours en cours :
    LIAISON_ATTENDU_ABSENT,  // il ne répond pas, et d'autres postes appairés sont là (detail : leurs noms)
    LIAISON_ATTENDU_OCCUPE,  // il est lié à un autre poste (detail : ce poste)
    LIAISON_REFUSE_PAR_ATTENDU,  // le poste attendu a refusé celui-ci : il en attend un autre ; la recherche continue
    // L'autre poste a un autre protocole (protocole_autre) : pas de liaison avant une mise à jour ; l'écoute continue
    LIAISON_VERSIONS_DIFFERENTES,
    NB_ETATS_LIAISON
} CodeLiaison;

// Pilote d'écran virtuel, sans lequel la souris et les fenêtres restent sur ce poste
typedef enum {
    PILOTE_NORMAL,
    PILOTE_EN_PANNE,   // en erreur, et n'a pas pu être relancé
    PILOTE_DESACTIVE,  // par l'utilisateur
    PILOTE_EN_REACTIVATION,      // demandée par l'utilisateur, dans le panneau
    PILOTE_REACTIVATION_RATEE,
} EtatPilote;

// Fin d'une demande d'appairage
typedef enum {
    APPAIRAGE_FINI_ICI,        // refus ou renoncement de ce poste, ou délai écoulé
    APPAIRAGE_CONCLU,          // accepté des deux côtés
    APPAIRAGE_REFUSE_LA_BAS,
    APPAIRAGE_COUPE,           // liaison coupée avant la réponse de l'autre poste
} IssueAppairage;

typedef struct {
    uint32_t version;
    uint32_t etat;                   // CodeLiaison
    char autre[TAILLE_AUTRE_POSTE];  // nom de l'autre poste, ou son adresse tant que le nom n'est pas connu (UTF-8)
    uint8_t heure, minute;           // début de cet état, en heure locale
    uint8_t reserve[2];
    uint32_t demande;  // numéro de la demande d'appairage en cours, à rappeler dans la réponse
    uint32_t code;     // code de confirmation, de 0 à 999 999
    uint32_t demande_finie, issue;  // dernière demande finie, 0 s'il n'y en a pas, et son IssueAppairage
    char detail[TAILLE_DETAIL_ETAT];  // précision de l'état (LIAISON_ATTENDU_…), ou vide (UTF-8)
    uint32_t protocole_autre;         // LIAISON_VERSIONS_DIFFERENTES : protocole de l'autre poste ; 0 sinon
    FichePoste fiche_autre;           // reçue du poste autre, une fois reconnu ; vide si elle n'est pas connue
    // Changements faits ici sur des fichiers de l'autre poste et pas chez lui, depuis le lancement du partage ;
    // cause (EtatRenvoi), geste (GesteNonRenvoye) et chemin complet ici (UTF-8) du dernier
    uint32_t non_renvoyes;
    uint32_t cause;
    uint32_t geste;
    char fichier[TAILLE_FICHIER_ETAT];
    uint32_t pilote;                  // EtatPilote
    SuiviMiseAJour mise_a_jour;
    SuiviSite site;
} EtatLiaison;

typedef enum {
    REPONSE_NON = 0,
    REPONSE_OUI = 1,
    REPONSE_NON_DEFINITIF = 2,  // refusé, et à refuser ensuite sans question
    NB_REPONSES
} CodeReponse;

typedef enum {
    SUJET_APPAIRAGE,         // demande, reponse
    SUJET_MISE_A_JOUR,       // programme : la version montrée à l'utilisateur ; reponse : REPONSE_OUI ou REPONSE_NON
    SUJET_RESULTAT_MONTRE,   // programme : la version du résultat ; reponse : son issue (IssueInstallation)
    SUJET_REACTIVATION,      // réactiver le pilote d'écran virtuel : sans autre donnée
    SUJET_CHOIX_LISTE,       // élément choisi dans la liste du bouton d'un miroir : choix
    SUJET_SITE,              // site officiel ; reponse : DemandeSite ; programme : la version montrée à l'utilisateur
    NB_SUJETS
} SujetReponse;

typedef struct {
    uint32_t version;
    uint32_t sujet;  // SujetReponse
    uint32_t demande;
    uint32_t reponse;  // CodeReponse
    FichePoste programme;
    ChoixListe choix;
} ReponseIcone;

// --- Côté partage

// Ouvre le tube et le fil qui le sert. Renvoie 0 sans utilisateur à qui le réserver (compte SYSTEM) ou si le nom
// est déjà pris ; le partage continue alors sans publier.
int demarrer_publication_etat(int pour_un_essai);
// Appelée par le fil du tube pour un SUJET_CHOIX_LISTE ; à donner avant demarrer_publication_etat
void suivre_choix_liste(void (*choix_fait)(const ChoixListe *choix));
// Accès d'un tube destiné à l'icône : l'utilisateur de ce processus, au niveau ordinaire, et SYSTEM. NULL sous le compte
// SYSTEM. À libérer par LocalFree.
void *descripteur_tube_icone(void);
// autre : nom ou adresse de l'autre poste ; NULL garde le précédent. Sans effet sur le tube s'il n'est pas ouvert.
void publier_etat_liaison(CodeLiaison etat, const char *autre);
// Avec une précision (detail) ; publier_etat_liaison la vide
void publier_etat_detaille(CodeLiaison etat, const char *autre, const char *detail);
// LIAISON_CONNEXION devient LIAISON_CONNECTEE. Tout autre état est gardé : pendant le démarrage, le fil de réception a pu
// publier une coupure, que rien ne redirait ensuite.
void publier_fin_du_demarrage(void);
// Fiche reçue du poste nom : elle accompagne l'état tant qu'il porte sur ce poste
void publier_fiche(const char *nom, const FichePoste *fiche);
// LIAISON_VERSIONS_DIFFERENTES
void publier_versions_differentes(const char *autre, uint32_t protocole);
// Un changement fait ici ne l'est pas sur l'autre poste (geste : GesteNonRenvoye ; cause : EtatRenvoi, ou RefusDeDon
// pour GESTE_DONNER)
void publier_fichier_non_renvoye(const char *chemin, uint32_t cause, uint32_t geste);
void publier_etat_pilote(EtatPilote pilote);
// Vrai une seule fois par demande de réactivation du pilote
int prendre_demande_reactivation(void);
// Publie la demande d'appairage et attend la réponse de l'icône, DELAI_REPONSE_APPAIRAGE_MS au plus ; sans réponse,
// REPONSE_NON. sans_objet, appelée plusieurs fois par seconde avec contexte, renvoie 1 quand l'autre poste a renoncé : la
// question s'arrête, avec REPONSE_NON. Renvoie -1 si le tube n'est pas ouvert : personne ne peut répondre par l'icône.
// La demande reste publiée jusqu'à finir_appairage.
int demander_appairage_a_l_icone(const char *nom, uint32_t code, int (*sans_objet)(void *), void *contexte);
// Après REPONSE_OUI : attend que repondu renvoie 1, l'autre poste ayant répondu ou coupé. Renvoie 0 si l'utilisateur renonce
// entre-temps par l'icône, ou si l'autre poste ne répond pas dans son propre délai.
int attendre_l_autre_reponse(int (*repondu)(void *), void *contexte);
// Publie la fin de la demande. Pour un refus ou une coupure, laisse à l'icône le temps de la lire avant la suite. Sans effet s'il n'y a pas de demande.
void finir_appairage(IssueAppairage issue);

#endif
