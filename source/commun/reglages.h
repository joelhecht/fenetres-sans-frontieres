// Réglages du partage rangés sur le poste, lus par le service système. Code portable. Le fichier est un texte UTF-8,
// une ligne « clé=valeur » par réglage :
//   adresse=<nom ou adresse de l'autre poste>   (donnée à l'installation)
//   cote=gauche | droite | dessus | dessous | libre | auto   (où l'utilisateur de ce poste voit l'autre ; auto : non
//                                    précisé ; libre : placé dans les paramètres de Windows, ni d'un côté ni en bloc)
//   decalage_x=, decalage_y=<pixels>  (cote=libre : décalage des écrans de l'autre poste, de son repère à celui-ci)
//   alignement=centre | fin         (bords mis en face, ReglagePlacement ; absent : debut)
//   ecart_cote=<pixels>            (ajoutés à l'alignement, place donnée dans les paramètres de Windows ; absent : 0)
//   date_cote=<secondes depuis 1970>   (du réglage du côté : entre deux postes, le plus récent l'emporte)
//   port=<de 1024 à 65535>          (port TCP imposé à ce poste ; absent : le partage choisit le sien)
//   port_choisi=<port>              (choisi par le partage, PORT_PARTAGE étant pris ; absent : PORT_PARTAGE)
//   poste=<nom> <adresse> [<adresse>...]   (poste déjà joint, et ses dernières adresses, la plus récente d'abord)
//   port_poste=<nom> <port>         (port TCP d'un poste déjà joint, après sa ligne poste= ; absent : PORT_PARTAGE)
//   place_poste=<nom> <cote> <alignement> <ecart> <decalage_x> <decalage_y> <date>   (place d'un poste déjà joint,
//                                    après sa ligne poste= ; celle du dernier poste joint est dans cote= et ses voisins)
//   candidat=<nom ou adresse>[:<port>]   (poste ajouté, pas encore joint)
//   dernier=<nom>                   (dernier poste joint)
//   choix=<nom> [<adresse>]         (poste choisi dans la fenêtre des postes : seul tenté jusqu'à la liaison avec lui)
//   port_choix=<port>               (avec choix= : port donné par l'utilisateur pour ce poste)
//   ecoute_seule=oui                (avec choix= : le poste choisi n'est plus tenté, seulement accepté s'il se connecte)
//   reechelle_image_glisser=non     (image d'un glisser laissée telle que Windows la place sur un écran d'une autre
//                                    échelle que celle de son départ : glisser_windows.h)
//   mises_a_jour_automatiques=oui   (la version d'un poste appairé est installée sans poser la question)
//   recherche_hebdomadaire=oui      (nouvelle version cherchée chaque semaine sur le site officiel)
// poste= et candidat= peuvent se répéter. Le partage met à jour poste=, candidat=, dernier= et choix= à chaque
// liaison.
// Les lignes vides et celles qui commencent par # sont ignorées ; les fins de ligne Windows sont acceptées.
#ifndef REGLAGES_H
#define REGLAGES_H

#include <stddef.h>
#include <stdint.h>

#include "description_ecrans.h"
#include "postes_appaires.h"
#include "protocole.h"

#define TAILLE_MAX_ADRESSE 256
#define PORT_MIN 1024  // en dessous, les ports sont ceux des services connus
#define MAX_POSTES_CONNUS 16
#define MAX_ADRESSES_POSTE 4  // un poste en filaire puis en Wi-Fi change d'adresse : les plus récentes sont gardées
#define TAILLE_MAX_ADRESSE_IP 46  // adresse IPv6 écrite en entier, zéro final compris
#define MAX_CANDIDATS 16

typedef struct {
    char nom[TAILLE_MAX_NOM_POSTE];
    int nb_adresses;
    char adresses[MAX_ADRESSES_POSTE][TAILLE_MAX_ADRESSE_IP];  // la plus récente d'abord
    uint16_t port;  // 0 : PORT_PARTAGE, ou pas encore connu
    ReglagePlacement place;  // sans effet pour le dernier poste joint, dont la place est celle des réglages
} PosteConnu;

typedef struct {
    char adresse[TAILLE_MAX_ADRESSE];  // vide : pas d'adresse réglée
    CoteAutre cote;
    uint16_t port;         // imposé ; 0 : aucun
    uint16_t port_choisi;  // par le partage ; 0 : PORT_PARTAGE
    int nb_postes;
    PosteConnu postes[MAX_POSTES_CONNUS];
    int nb_candidats;
    char candidats[MAX_CANDIDATS][TAILLE_MAX_ADRESSE];
    char dernier[TAILLE_MAX_NOM_POSTE];  // vide : aucun
    char choix[TAILLE_MAX_NOM_POSTE];    // vide : aucun
    char adresse_choix[TAILLE_MAX_ADRESSE];  // adresse où le poste choisi a été vu, ou vide
    uint16_t port_choix;                     // donné avec le choix, 0 sinon
    int ecoute_seule;                        // ne compte qu'avec un choix
    int sans_reechelle_image_glisser;        // reechelle_image_glisser=non
    int mises_a_jour_automatiques;
    int recherche_hebdomadaire;
    Alignement alignement;
    uint64_t date_cote;  // 0 : inconnue
    int32_t ecart_cote;
    int32_t decalage_x, decalage_y;  // cote=libre seulement
} Reglages;

// Place réglée du dernier poste joint : cote=, alignement=, ecart_cote=, decalage_x=, decalage_y= et date_cote=. Tant
// qu'aucun poste n'a été joint, c'est celle du premier qui le sera.
ReglagePlacement placement_reglages(const Reglages *reglages);
void regler_placement(Reglages *reglages, const ReglagePlacement *placement);
// Les mêmes, pour le poste nom. Un poste jamais placé donne « non précisé », sans date : le réglage de l'autre l'emporte.
// Régler un poste inconnu l'ajoute aux postes ; un nom qui ne se relirait pas est ignoré.
ReglagePlacement placement_du_poste(const Reglages *reglages, const char *nom);
void regler_placement_du_poste(Reglages *reglages, const char *nom, const ReglagePlacement *placement);

// Le port de ce poste : imposé, sinon choisi par le partage, sinon PORT_PARTAGE
uint16_t port_reglages(const Reglages *reglages);
// Lit un port écrit en décimal, de PORT_MIN à 65535, sans zéro en tête. Renvoie 0 s'il ne convient pas.
uint16_t lire_port(const char *texte, size_t longueur);
// Sépare « nom:port » ou « adresse:port » : seul reçoit le nom ou l'adresse, et le port est renvoyé. Sans port valable, ou
// avec plusieurs « : » (adresse IPv6), seul reçoit le texte entier et 0 est renvoyé.
uint16_t separer_port(const char *texte, char seul[TAILLE_MAX_ADRESSE]);

// Une clé inconnue, une valeur mal formée, une clé unique répétée, un poste= répété ou trop de lignes font refuser le
// fichier en entier, pour que l'erreur se voie : la fonction renvoie alors 0, et *ligne_fautive reçoit le numéro de
// la ligne, à partir de 1.
int lire_reglages(const char *texte, size_t taille, Reglages *reglages, int *ligne_fautive);
// Renvoie le nombre d'octets écrits, ou 0 si le tampon est trop petit ou si une valeur ne se relirait pas
size_t ecrire_reglages(const Reglages *reglages, char *tampon, size_t taille);
#define TAILLE_MAX_REGLAGES (32 * 1024)

// Non vide, sans espace ni caractère de commande
int adresse_valide(const char *adresse, size_t longueur);

// Liaison établie avec le poste nom, joint à l'adresse ip. adresse_tentee : le nom ou l'adresse par lesquels ce poste
// l'a joint, NULL si c'est lui qui s'est connecté. Sa place devient celle des réglages. L'adresse passe en tête de celles du poste, il devient le dernier,
// un candidat= qui le désignait est retiré, et choix= (avec ecoute_seule=) aussi s'il le désignait. Un nom ou une
// adresse qui ne se relirait pas est ignoré. port : le port TCP dit par ce poste, 0 s'il n'est pas connu. Le poste le
// moins récent laisse sa place si la liste est pleine. Renvoie 1 si les réglages ont changé.
int noter_liaison(Reglages *reglages, const char *nom, const char *ip, uint16_t port, const char *adresse_tentee);

// Poste attendu : le choix=, sinon le dernier poste joint (une ligne poste= à son nom) s'il n'est pas suspendu dans
// appaires (peut être NULL), sinon "" : n'importe lequel, comme au premier lancement
const char *poste_attendu(const Reglages *reglages, const PostesAppaires *appaires);

// Noms et adresses à tenter pour joindre l'autre poste, sans doublon (casse ignorée), selon le poste attendu : le
// poste choisi seul (son nom, l'adresse où il a été vu, ses adresses connues), ou le dernier poste seul (son nom puis
// ses adresses), ou, sans poste attendu, adresse=, les postes, puis les candidats. Les postes suspendus dans appaires
// (reconnus à leur nom) sont écartés. ports reçoit le port connu de chacun, 0 s'il ne l'est pas. Renvoie le nombre de
// noms et adresses écrits.
int candidats_reglages(const Reglages *reglages, const PostesAppaires *appaires, char liste[][TAILLE_MAX_ADRESSE],
                       uint16_t *ports, int max);
#define MAX_TENTATIVES (1 + MAX_POSTES_CONNUS * (1 + MAX_ADRESSES_POSTE) + MAX_CANDIDATS)

// Le nom du poste puis ses adresses connues (casse du nom ignorée), pour reprendre une liaison perdue avec lui.
// Renvoie leur nombre, 0 si le poste est inconnu.
int adresses_du_poste(const Reglages *reglages, const char *nom, char liste[][TAILLE_MAX_ADRESSE], int max);
#define MAX_ADRESSES_REPRISE (1 + MAX_ADRESSES_POSTE)

#endif
