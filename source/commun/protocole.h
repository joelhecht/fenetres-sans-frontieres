// Protocole entre les postes : chaque message est un en-tête fixe suivi de son contenu, entiers en petit-boutiste.
// Code portable. Les messages reçus viennent du réseau : leur relecture vérifie tout avant de s'en servir.
#ifndef PROTOCOLE_H
#define PROTOCOLE_H

#include <stddef.h>
#include <stdint.h>

#include "description_ecrans.h"
#include "etat_fenetres.h"
#include "fiche_poste.h"

// 14 : fenêtres réduites, identité, icône et commandes des fenêtres ; 15 : échanges chiffrés ; 16 : présence ;
// 17 : au revoir ; 18 : presse-papiers ; 19 : contenu du presse-papiers en morceaux ; 20 : fichiers copiés ;
// 21 : verrouillages du clavier ; 22 : poste reconnu mais non attendu ; 30 : clics décidés par le poste de la souris ;
// 31 : souris de l'autre poste empruntée pendant un appui gauche ; 32 : glisser miroir fini sur ordre, plus d'annonce
// « hors miroir » ; 33 : plus de glisser rendu (GLISSER_RENDU) ; 34 : formats du glisser dans son début ;
// 35 : Échap d'un glisser miroir renvoyé au poste du glisser d'origine ; 36 : image rangée et texte du dépôt d'un
// glisser mené sur un écran virtuel ; 37 : options de l'image d'un glisser (fond et cadre du système) ; 38 : bords
// invisibles des fenêtres (prise de redimensionnement) ; 39 : fenêtre d'un programme élevé (IDENTITE_ELEVEE) ;
// 40 : source élevée dans le début d'un glisser ; 41 : signe de l'effet dessiné dans l'image d'un glisser
// (IMAGE_GLISSER_SIGNE) ; 42 : source XAML dans le début d'un glisser (DEBUT_SOURCE_XAML) ; 43 : chemin réseau des
// fichiers copiés ou glissés, retiré en 54 ; 44 : contenu des fenêtres en flux vidéo (MESSAGE_VIDEO) ;
// 45 : grands messages en morceaux (MESSAGE_MORCEAU) ; 46 : pastille posée sur le bouton d'une fenêtre
// (IDENTITE_PASTILLE) ; 47 : place de l'autre poste sur quatre côtés, alignée et datée ; 48 : écart de cette place, et
// place changée en cours de session (MESSAGE_PLACEMENT) ; 49 : écrans décrits de nouveau en cours de session ;
// 50 : sessions dans le bonjour (SessionsBonjour) ; 51 : placement libre (COTE_LIBRE), écrans joints à la place
// (MESSAGE_PLACEMENT) ; 52 : chemin d'origine des fichiers copiés ou glissés (FichierCopie.chemin_source) ;
// 53 : fichiers modifiés renvoyés à leur poste d'origine (MESSAGE_FICHIER_MODIFIE), et
// prévenus quand l'original change (MESSAGE_ORIGINAL_CHANGE) ; 54 : fichiers copiés ou glissés sans chemin réseau ;
// 55 : fichiers et dossiers créés dans un dossier de l'autre poste (MESSAGE_ELEMENT_CREE) ;
// 56 : les mêmes, renommés, déplacés ou effacés (MESSAGE_ELEMENT_DEPLACE, MESSAGE_ELEMENT_EFFACE) ;
// 57 : fenêtre agrandie remise à sa taille par son miroir (COMMANDE_REMETTRE_A_SA_TAILLE) ;
// 58 : état des fenêtres : agrandie, non agrandissable, non réductible (FENETRE_AGRANDIE…) ;
// 59 : fiche du poste dans le bonjour (fiche_poste.h) ;
// 60 : image des écrans pour l'outil de capture de l'autre poste, retirée en 61 ;
// 61 : outils de capture ouverts ensemble (MESSAGE_CAPTURE) ;
// 62 : texte saisi sans touche (MESSAGE_TEXTE) ;
// 63 : outils de capture dans le même mode, vidéo rapportée (CAPTURE_EN_PHOTO, CAPTURE_EN_VIDEO, CAPTURE_VIDEO) ;
// 64 : outil de capture masqué pendant que l'autre poste enregistre (CAPTURE_ZONE à CAPTURE_RENONCE) ;
// 65 : port propre à chaque poste, dans les annonces (annonce.h) et le bonjour (SessionsBonjour.port) ;
// 66 : liste du clic droit sur le bouton d'une fenêtre (MESSAGE_LISTE_BOUTON),
// et élément qui y est choisi (MESSAGE_CHOIX_LISTE) ;
// 67 : paquets vidéo traités (MESSAGE_VIDEO_TRAITEE) ;
// 68 : copie confidentielle dans l'annonce du presse-papiers (FORMAT_CONFIDENTIEL)
#define VERSION_PROTOCOLE 68
#define PREMIER_PROTOCOLE_AVEC_FICHE 59
// Ne changent plus de forme, pour que deux protocoles différents puissent encore se parler : l'en-tête des messages, la
// poignée de main, la reconnaissance, l'appairage, et le début du bonjour (version du protocole, puis fiche du poste).
// tests/test_formes_figees.c les compare à des octets écrits en dur.
// Les messages de la poignée de main (MESSAGE_POIGNEE) passent en clair. Tous les suivants sont chiffrés
// (chiffrement.h) : l'en-tête reste en clair et annonce la longueur du contenu, qui est suivi de TAILLE_MAC octets
// d'authentification.
#define TAILLE_ENTETE_MESSAGE 6  // u16 type, u32 longueur du contenu
#define TAILLE_MAX_MESSAGE (64u * 1024u * 1024u)
#define PORT_PARTAGE 47811  // port TCP d'un poste qui n'en a pas réglé d'autre
#define AU_REVOIR_POUR_ESSAI 1  // contenu de MESSAGE_AU_REVOIR

typedef enum {
    // u32 version du protocole, fiche du poste émetteur (fiche_poste.h), place où il voit le destinataire
    // (ecrire_placement), u64 session de l'émetteur, u64 session du destinataire qu'il poursuit (SessionsBonjour),
    // u16 port TCP de l'émetteur, u8 longueur du nom du poste émetteur, puis ce nom en UTF-8, sans zéro final
    MESSAGE_BONJOUR = 1,
    // Voir description_ecrans.h. Après le bonjour, puis quand les écrans de l'émetteur ont changé. S'il y en a
    // toujours autant, ils gardent leur rang, même si leurs positions ne sont plus dans l'ordre.
    MESSAGE_DESCRIPTION_ECRANS = 2,
    // u32 nombre, puis par fenêtre : u64 identifiant, zone puis cadre (i32 gauche, haut, droite, bas), u8 forme,
    // u8 drapeaux, u8 largeur des bords invisibles à gauche, en haut, à droite, en bas
    MESSAGE_ETAT_FENETRES = 3,
    MESSAGE_IMAGE = 4,               // voir tuiles.h
    MESSAGE_CURSEUR = 5,             // i32 x, i32 y, u8 visible
    // u32 numéro, u32 instant en ms sur le poste émetteur, u8 retour. Le poste qui le reçoit le renvoie, marqué
    // comme retour : l'émetteur mesure ainsi un aller-retour avec sa seule horloge.
    MESSAGE_MESURE = 6,
    // Envoyés d'un poste à l'autre, qui les rejoue : du poste d'affichage au propriétaire de la fenêtre visée, et du
    // propriétaire au poste d'affichage quand son utilisateur agit sur les écrans de l'autre hors des miroirs de ses
    // propres fenêtres (MESSAGE_ZONES_MIROIRS).
    MESSAGE_SOURIS = 7,  // i32 x, i32 y, u8 action, u8 bouton, i16 molette
    MESSAGE_TOUCHE = 8,  // u16 code USB de la touche (codes_touches.h), u8 enfoncée
    // Envoyé par le propriétaire quand la forme de son curseur change : voir FormeCurseur
    MESSAGE_FORME_CURSEUR = 9,
    // u8 : 1 quand la souris de l'émetteur passe sur les écrans réels du destinataire, 0 quand elle en revient. Entre
    // les deux, le destinataire décide où vont ses gestes. u8 : 1 si, à l'arrivée, le clavier de l'émetteur vise une
    // de ses propres fenêtres, montrée chez le destinataire : ses frappes lui sont alors renvoyées.
    MESSAGE_PASSAGE_SOURIS = 10,
    // Contenu de MESSAGE_TOUCHE : frappe du destinataire, qu'il a envoyée et qui lui revient parce que son clavier
    // vise une de ses propres fenêtres. Ce n'est pas une frappe de l'émetteur.
    MESSAGE_TOUCHE_RENVOYEE = 12,
    // Envoyés par le propriétaire quand ils changent : voir IdentiteFenetre et IconeFenetre
    MESSAGE_IDENTITE_FENETRE = 13,
    MESSAGE_ICONE_FENETRE = 14,
    // Du poste d'affichage au propriétaire : u64 identifiant de la fenêtre, u8 commande (CommandeFenetre)
    MESSAGE_COMMANDE_FENETRE = 15,
    // Une étape de la poignée de main, en clair, dans l'ordre de chiffrement.h : engagement, clés, confirmation
    MESSAGE_POIGNEE = 16,
    // Juste après la poignée de main : voir ecrire_reconnaissance
    MESSAGE_RECONNAISSANCE = 17,
    // Quand l'un des deux postes ne connaît pas l'autre : u8, 1 si l'utilisateur a confirmé que les codes sont égaux
    MESSAGE_APPAIRAGE = 18,
    // Sans contenu : envoyé quand rien d'autre n'est parti depuis une seconde, pour que l'autre poste sache la liaison
    // vivante
    MESSAGE_PRESENCE = 19,
    // L'émetteur s'arrête. La fermeture qui suit n'est pas une coupure, il n'y a pas de reprise à tenter.
    // Contenu facultatif : un octet AU_REVOIR_POUR_ESSAI quand il passe en mode essai (poste.h).
    MESSAGE_AU_REVOIR = 20,
    // Presse-papiers partagé : voir presse_papiers.h
    MESSAGE_ANNONCE_PRESSE_PAPIERS = 21,
    MESSAGE_DEMANDE_PRESSE_PAPIERS = 22,
    MESSAGE_CONTENU_PRESSE_PAPIERS = 23,
    MESSAGE_DEMANDE_FICHIER_PRESSE_PAPIERS = 24,
    // u8 : verrouillages allumés (VERROUILLAGE_…) sur le poste dont le clavier vise maintenant le destinataire, envoyé
    // au départ du clavier et à chaque appui sur une touche de verrouillage ; le destinataire aligne les siens
    MESSAGE_VERROUILLAGES = 25,
    // Sans contenu : Windows + L, frappé sur l'émetteur pendant que sa souris était sur les écrans du destinataire,
    // verrouille la session de l'émetteur ; le destinataire verrouille la sienne. Les relâchements des touches que
    // ce clavier tenait chez le destinataire sont envoyés avant.
    MESSAGE_VERROUILLER_SESSION = 26,
    // u8 : 0 quand l'émetteur ne peut plus afficher de miroirs (session verrouillée, bureau sécurisé), 1 quand il le
    // peut de nouveau. Envoyé à chaque changement, et à chaque liaison établie ou rétablie. Une fenêtre du
    // destinataire qui arrive sur ses écrans virtuels entre les deux revient sur ses écrans réels.
    MESSAGE_AFFICHAGE_POSSIBLE = 27,
    // Glisser-déposer de fichiers avec un miroir : voir glisser.h
    MESSAGE_GLISSER_DEBUT = 28,
    MESSAGE_GLISSER_POSITION = 29,
    MESSAGE_GLISSER_EFFET = 30,
    MESSAGE_GLISSER_FIN = 31,
    MESSAGE_GLISSER_LIBERE = 32,
    MESSAGE_GLISSER_IMAGE = 34,
    MESSAGE_GLISSER_IMAGE_MONTREE = 35,
    // Partie visible des miroirs posés sur les écrans réels de l'émetteur, qui montrent les fenêtres du destinataire :
    // voir ecrire_zones_miroirs. Envoyé à chaque changement et à chaque liaison établie. Quand sa souris est sur ces
    // écrans, le destinataire décide seul où vont ses gestes : dans une zone, ils sont pour ses propres fenêtres.
    MESSAGE_ZONES_MIROIRS = 36,
    // Contenu de MESSAGE_SOURIS : appui de l'émetteur, dont la souris est sur les écrans réels du destinataire, tombé
    // dans une zone de ses miroirs. Il atteint chez l'émetteur sa propre fenêtre ; le destinataire passe le miroir
    // devant les siennes, et lui renvoie les frappes qui suivent.
    MESSAGE_APPUI_SUR_MIROIR = 37,
    // u8 : 1 à l'appui gauche de l'utilisateur de l'émetteur, 0 à son relâchement. Entre les deux, sa souris mène le
    // geste et celle du destinataire lui est empruntée : les gestes de son utilisateur sont ignorés.
    MESSAGE_EMPRUNT_SOURIS = 38,
    // Glisser-déposer : voir glisser.h
    MESSAGE_GLISSER_ECHAP = 39,
    MESSAGE_GLISSER_IMAGE_RANGEE = 40,
    MESSAGE_GLISSER_DESCRIPTION = 41,
    MESSAGE_VIDEO = 42,  // voir video.h
    // Morceau d'un message de plus de TAILLE_MORCEAU octets (morceaux.h). La liaison le réassemble : ses
    // destinataires ne voient que le message entier.
    MESSAGE_MORCEAU = 43,
    // Voir ecrire_placement : l'utilisateur de l'émetteur a déplacé les écrans du destinataire dans les paramètres de
    // Windows ; le destinataire place ceux de l'émetteur à l'opposé. Si l'utilisateur a aussi déplacé des écrans de
    // l'émetteur, leur nouvelle description suit (comme MESSAGE_DESCRIPTION_ECRANS) : le destinataire suit les deux
    // d'un coup.
    MESSAGE_PLACEMENT = 44,
    // Sans contenu : l'émetteur a suivi MESSAGE_PLACEMENT, ou une nouvelle MESSAGE_DESCRIPTION_ECRANS. Le destinataire
    // renvoie l'état de ses fenêtres, lu jusque-là avec l'ancienne place.
    MESSAGE_PLACEMENT_SUIVI = 45,
    // Fichier du destinataire modifié chez l'émetteur, une tranche à la fois, et réponse à chacune : voir presse_papiers.h
    MESSAGE_FICHIER_MODIFIE = 46,
    MESSAGE_REPONSE_RENVOI = 47,
    // Un fichier de l'émetteur, que le destinataire a lu, a changé : voir presse_papiers.h
    MESSAGE_ORIGINAL_CHANGE = 48,
    // Un programme de l'émetteur garde ouvert un fichier du destinataire, ou l'a refermé : voir presse_papiers.h
    MESSAGE_ORIGINAL_TENU = 49,
    // Un fichier ou un dossier a été créé chez l'émetteur, dans un dossier du destinataire : voir presse_papiers.h
    MESSAGE_ELEMENT_CREE = 50,
    // Un élément du destinataire a été renommé, déplacé ou effacé chez l'émetteur : voir presse_papiers.h
    MESSAGE_ELEMENT_DEPLACE = 51,
    MESSAGE_ELEMENT_EFFACE = 52,
    // Outils de capture de Windows ouverts ensemble sur les deux postes (capture_outil.h) : u8 ActionCapture, u32 numéro
    // de la capture, donné par le poste où l'outil a été lancé
    MESSAGE_CAPTURE = 53,
    // Texte saisi sans frapper de touche (émojis du clavier tactile, texte simulé par un programme) : unités UTF-16,
    // une à MAX_UNITES_TEXTE. Il va où iraient les touches du même clavier.
    MESSAGE_TEXTE = 54,
    // Même contenu : texte du destinataire, qui lui revient comme MESSAGE_TOUCHE_RENVOYEE
    MESSAGE_TEXTE_RENVOYE = 55,
    // Liste montrée par un clic droit sur le bouton d'une fenêtre de l'émetteur : voir liste_bouton.h
    MESSAGE_LISTE_BOUTON = 56,
    // Élément choisi dans cette liste, à ouvrir par le destinataire : ChoixListe, voir liste_bouton.h
    MESSAGE_CHOIX_LISTE = 57,
    // u64 identifiant : un paquet MESSAGE_VIDEO de cette fenêtre du destinataire est traité, montré ou écarté. L'émetteur des
    // paquets n'en laisse que quelques-uns en attente : il saute des images si l'autre poste est trop lent.
    MESSAGE_VIDEO_TRAITEE = 58,
} TypeMessage;

#define TAILLE_EMPRUNT_SOURIS 1

void ecrire_entete_message(uint8_t entete[TAILLE_ENTETE_MESSAGE], uint16_t type, uint32_t longueur);
// Renvoie 0 si la longueur annoncée dépasse TAILLE_MAX_MESSAGE
int lire_entete_message(const uint8_t entete[TAILLE_ENTETE_MESSAGE], uint16_t *type, uint32_t *longueur);

#define TAILLE_MAX_NOM_POSTE 64  // zéro final compris

// u8 côté, u8 alignement, i32 écart, u64 date, i32 et i32 décalage du placement libre : ReglagePlacement
// (description_ecrans.h), vu de l'émetteur
#define TAILLE_PLACEMENT 22
void ecrire_placement(const ReglagePlacement *placement, uint8_t tampon[TAILLE_PLACEMENT]);
// Les valeurs ne sont pas vérifiées ici : choisir_placement refuse celles qui sont inconnues
void lire_placement(const uint8_t tampon[TAILLE_PLACEMENT], ReglagePlacement *placement);

// Une session va du lancement du partage à son arrêt, reprises comprises. Son identifiant est tiré au hasard, jamais
// nul. Un poste en reprise qui reçoit une autre session que celle qu'il poursuit sait que l'autre a été relancé.
typedef struct {
    uint64_t emetteur;
    uint64_t poursuivie;  // session du destinataire que l'émetteur reprend, 0 au lancement
    uint16_t port;        // port TCP où l'émetteur écoute, 0 : non dit
} SessionsBonjour;

#define TAILLE_MAX_BONJOUR (4 + TAILLE_FICHE + TAILLE_PLACEMENT + 16 + 2 + 1 + TAILLE_MAX_NOM_POSTE - 1)
// Renvoie le nombre d'octets écrits, ou 0 si le tampon est trop petit ou le nom trop long
size_t ecrire_bonjour(const FichePoste *fiche, const ReglagePlacement *placement, const SessionsBonjour *sessions,
                      const char *nom, uint8_t *tampon, size_t taille);
// nom reçoit le nom du poste émetteur, terminé par un zéro. D'un autre protocole, seules se lisent la version et la
// fiche, vide avant PREMIER_PROTOCOLE_AVEC_FICHE ou si elle est mal formée ; *placement, *sessions et nom sont vides.
// Le placement n'est pas vérifié ici.
int lire_bonjour(const uint8_t *tampon, size_t taille, uint32_t *version, FichePoste *fiche,
                 ReglagePlacement *placement, SessionsBonjour *sessions, char *nom, size_t taille_nom);

// u8 connu (Reconnu), u8 longueur du nom de l'émetteur, puis ce nom en UTF-8, sans zéro final ni zéro intérieur
typedef enum {
    RECONNU_INCONNU = 0,       // l'émetteur ne connaît pas la clé d'identité du destinataire
    RECONNU_CONNU = 1,         // il la connaît
    RECONNU_NON_ATTENDU = 2,   // il la connaît, mais en attend un autre : la liaison prend fin, sans arrêt du partage
} Reconnu;
#define TAILLE_MAX_RECONNAISSANCE (2 + TAILLE_MAX_NOM_POSTE - 1)
// Renvoie le nombre d'octets écrits, ou 0 si le tampon est trop petit, le nom trop long ou connu hors de Reconnu
size_t ecrire_reconnaissance(int connu, const char *nom, uint8_t *tampon, size_t taille);
int lire_reconnaissance(const uint8_t *tampon, size_t taille, int *connu, char *nom, size_t taille_nom);

#define TAILLE_FENETRE_ETAT 46
#define TAILLE_MAX_ETAT_FENETRES (4 + MAX_FENETRES * TAILLE_FENETRE_ETAT)
size_t taille_etat_fenetres(const EtatFenetres *etat);
// Renvoie le nombre d'octets écrits, ou 0 si le tampon est trop petit
size_t ecrire_etat_fenetres(const EtatFenetres *etat, uint8_t *tampon, size_t taille);
int lire_etat_fenetres(const uint8_t *tampon, size_t taille, EtatFenetres *etat);

// Position du curseur, dans le repère du poste qui le dessine
typedef struct {
    int32_t x, y;
    uint8_t visible;
} PositionCurseur;

#define TAILLE_CURSEUR 9
size_t ecrire_curseur(const PositionCurseur *curseur, uint8_t *tampon, size_t taille);
int lire_curseur(const uint8_t *tampon, size_t taille, PositionCurseur *curseur);

typedef struct {
    uint32_t numero;
    uint32_t instant_us;  // instant du départ, en microsecondes, sur l'horloge du poste qui l'envoie
    uint8_t retour;  // 1 : renvoyée par le poste qui l'a reçue
} Mesure;

typedef enum {
    CAPTURE_OUVRIR = 1,  // l'outil est ouvert chez l'émetteur : ouvrir celui du destinataire
    CAPTURE_FERMER = 2,  // son voile s'est fermé chez l'émetteur : fermer celui du destinataire
    CAPTURE_IMAGE = 3,   // l'image, prise chez l'émetteur, est dans son presse-papiers
    // L'utilisateur a changé le mode du voile de l'émetteur : donner le même à celui du destinataire
    CAPTURE_EN_PHOTO = 4,
    CAPTURE_EN_VIDEO = 5,
    CAPTURE_VIDEO = 6,   // la vidéo, enregistrée chez l'émetteur, est dans son presse-papiers
    // Outil du destinataire, pendant un enregistrement vidéo de l'émetteur
    CAPTURE_ZONE = 7,        // zone choisie : écarter la barre de son voile
    CAPTURE_COMMENCE = 8,    // enregistrement lancé : le masquer
    CAPTURE_REUSSIE = 9,     // vidéo faite : le fermer
    CAPTURE_RENONCE = 10,    // enregistrement abandonné : le remettre
} ActionCapture;

#define TAILLE_CAPTURE 5
void ecrire_ordre_capture(ActionCapture action, uint32_t numero, uint8_t tampon[TAILLE_CAPTURE]);
int lire_ordre_capture(const uint8_t *tampon, size_t taille, ActionCapture *action, uint32_t *numero);

#define TAILLE_MESURE 9
size_t ecrire_mesure(const Mesure *mesure, uint8_t *tampon, size_t taille);
int lire_mesure(const uint8_t *tampon, size_t taille, Mesure *mesure);

typedef enum {
    SOURIS_DEPLACEMENT = 0,
    SOURIS_APPUI = 1,
    SOURIS_RELACHEMENT = 2,
    SOURIS_MOLETTE = 3,             // molette verticale, vers le haut si positive
    SOURIS_MOLETTE_HORIZONTALE = 4, // vers la droite si positive
} ActionSouris;

typedef enum {
    BOUTON_AUCUN = 0,
    BOUTON_GAUCHE = 1,
    BOUTON_DROIT = 2,
    BOUTON_MILIEU = 3,
    BOUTON_PRECEDENT = 4,  // boutons latéraux
    BOUTON_SUIVANT = 5,
} BoutonSouris;

// Toute action a sa position : un appui ou un tour de molette se fait toujours à un endroit précis
typedef struct {
    int32_t x, y;
    uint8_t action;
    uint8_t bouton;   // pour un appui ou un relâchement, BOUTON_AUCUN sinon
    int16_t molette;  // pour la molette, en 120e de cran, 0 sinon
} EvenementSouris;

#define TAILLE_SOURIS 12
size_t ecrire_souris(const EvenementSouris *souris, uint8_t *tampon, size_t taille);
int lire_souris(const uint8_t *tampon, size_t taille, EvenementSouris *souris);

typedef struct {
    uint16_t usage;  // code USB, jamais nul
    uint8_t enfoncee;
} EvenementTouche;

#define TAILLE_TOUCHE 3
size_t ecrire_touche(const EvenementTouche *touche, uint8_t *tampon, size_t taille);
int lire_touche(const uint8_t *tampon, size_t taille, EvenementTouche *touche);

#define MAX_UNITES_TEXTE 256
#define TAILLE_MAX_TEXTE (MAX_UNITES_TEXTE * 2)
// Renvoient 0 si le texte est vide, trop long, ou contient une unité nulle
size_t ecrire_texte_saisi(const uint16_t *unites, int nombre, uint8_t *tampon, size_t taille);
int lire_texte_saisi(const uint8_t *tampon, size_t taille, uint16_t unites[MAX_UNITES_TEXTE], int *nombre);

#define VERROUILLAGE_MAJUSCULES 1
#define VERROUILLAGE_NUMERIQUE 2
#define VERROUILLAGE_DEFILEMENT 4
#define TAILLE_VERROUILLAGES 1
size_t ecrire_verrouillages(uint8_t verrouillages, uint8_t *tampon, size_t taille);
int lire_verrouillages(const uint8_t *tampon, size_t taille, uint8_t *verrouillages);

#define TAILLE_PASSAGE_SOURIS 2
size_t ecrire_passage_souris(int sur_l_autre, int clavier_sur_ses_fenetres, uint8_t *tampon, size_t taille);
int lire_passage_souris(const uint8_t *tampon, size_t taille, int *sur_l_autre, int *clavier_sur_ses_fenetres);

// Forme du curseur. Un curseur en couleurs a un pixel BGRA par point, avec une opacité ordinaire (non
// prémultipliée). Un curseur monochrome a un octet par point, qui vaut l'une des valeurs PIXEL_CURSEUR_… :
// il peut inverser ce qui est dessous, ce qu'un curseur en couleurs ne sait pas faire.
typedef enum {
    CURSEUR_COULEURS = 0,
    CURSEUR_MONOCHROME = 1,
} GenreCurseur;

typedef enum {
    PIXEL_CURSEUR_NOIR = 0,
    PIXEL_CURSEUR_BLANC = 1,
    PIXEL_CURSEUR_TRANSPARENT = 2,
    PIXEL_CURSEUR_INVERSE = 3,
} PixelCurseurMonochrome;

#define COTE_MAX_CURSEUR 256

// Message : u16 largeur, u16 hauteur, u16 point chaud x, u16 point chaud y, u8 genre, puis les pixels, ligne
// par ligne, de haut en bas
typedef struct {
    uint16_t largeur, hauteur;          // de 1 à COTE_MAX_CURSEUR
    uint16_t point_chaud_x, point_chaud_y;  // point du dessin qui désigne la position du curseur
    uint8_t genre;
} FormeCurseur;

#define TAILLE_ENTETE_FORME_CURSEUR 9
size_t taille_pixels_curseur(const FormeCurseur *forme);
// Renvoie le nombre d'octets écrits, ou 0 si la forme est invalide ou le tampon trop petit
size_t ecrire_forme_curseur(const FormeCurseur *forme, const uint8_t *pixels, uint8_t *tampon, size_t taille);
// *pixels désigne les pixels dans le tampon. Renvoie 0 si le message est invalide.
int lire_forme_curseur(const uint8_t *tampon, size_t taille, FormeCurseur *forme, const uint8_t **pixels);

// Ce qui ne change qu'à l'occasion d'une fenêtre : son titre, son programme, si elle a un bouton dans la barre
// des tâches de son poste (les menus, infobulles et fenêtres d'outil n'en ont pas), et si son programme est élevé
// (niveau d'intégrité haut ou plus : un glisser d'un programme ordinaire ne peut pas y être déposé). Et si son
// application a posé une pastille sur ce bouton (message non lu).
// Message : u64 identifiant, u8 drapeaux, u16 longueur du titre puis le titre, u8 longueur du programme puis le
// programme ; textes en UTF-8, sans zéro final ni zéro intérieur.
#define IDENTITE_BARRE_DES_TACHES 1
#define IDENTITE_ELEVEE 2
#define IDENTITE_PASTILLE 4
#define TAILLE_MAX_TITRE 1024     // zéro final compris
#define TAILLE_MAX_PROGRAMME 64  // zéro final compris
typedef struct {
    uint64_t identifiant;
    uint8_t drapeaux;  // IDENTITE_…
    char titre[TAILLE_MAX_TITRE];
    char programme[TAILLE_MAX_PROGRAMME];  // nom du fichier exécutable sans extension, par exemple « gvim »
} IdentiteFenetre;

#define TAILLE_MAX_IDENTITE_FENETRE (8 + 1 + 2 + TAILLE_MAX_TITRE - 1 + 1 + TAILLE_MAX_PROGRAMME - 1)
// Renvoie le nombre d'octets écrits, ou 0 si un texte est trop long ou le tampon trop petit
size_t ecrire_identite_fenetre(const IdentiteFenetre *identite, uint8_t *tampon, size_t taille);
int lire_identite_fenetre(const uint8_t *tampon, size_t taille, IdentiteFenetre *identite);

// Icône d'une fenêtre, carrée. Message : u64 identifiant, u16 côté, puis côté × côté pixels BGRA, ligne par
// ligne de haut en bas, opacité ordinaire (non prémultipliée). Côté nul : la fenêtre n'a pas d'icône.
#define COTE_MAX_ICONE 256
typedef struct {
    uint64_t identifiant;
    uint16_t cote;
} IconeFenetre;

#define TAILLE_ENTETE_ICONE 10
// Renvoie le nombre d'octets écrits, ou 0 si le côté est excessif ou le tampon trop petit
size_t ecrire_icone_fenetre(const IconeFenetre *icone, const uint8_t *pixels, uint8_t *tampon, size_t taille);
// *pixels désigne les pixels dans le tampon
int lire_icone_fenetre(const uint8_t *tampon, size_t taille, IconeFenetre *icone, const uint8_t **pixels);

// Commande faite sur le miroir d'une fenêtre, que son propriétaire applique à la fenêtre d'origine
typedef enum {
    COMMANDE_ACTIVER = 0,  // le miroir est devenu actif sans clic (Alt+Tab, barre des tâches…)
    COMMANDE_REDUIRE = 1,
    COMMANDE_RETABLIR = 2,  // la fenêtre réduite se rouvre, agrandie si elle l'était
    COMMANDE_FERMER = 3,
    COMMANDE_AGRANDIR = 4,
    COMMANDE_REMETTRE_A_SA_TAILLE = 5,  // elle n'est plus agrandie
    NB_COMMANDES_FENETRE
} CommandeFenetre;

#define TAILLE_COMMANDE_FENETRE 9
size_t ecrire_commande_fenetre(uint64_t identifiant, uint8_t commande, uint8_t *tampon, size_t taille);
int lire_commande_fenetre(const uint8_t *tampon, size_t taille, uint64_t *identifiant, uint8_t *commande);

// MESSAGE_ZONES_MIROIRS : u32 nombre, puis par rectangle i32 gauche, haut, droite, bas (droite et bas exclus), dans
// le repère de l'émetteur. Les rectangles ne se chevauchent pas.
#define MAX_ZONES_MIROIRS 1024
#define TAILLE_MAX_ZONES_MIROIRS (4 + MAX_ZONES_MIROIRS * 16)
// Renvoie le nombre d'octets écrits, ou 0 s'il y a trop de zones ou si le tampon est trop petit
size_t ecrire_zones_miroirs(const Zone *zones, uint32_t nb, uint8_t *tampon, size_t taille);
// zones reçoit au plus MAX_ZONES_MIROIRS rectangles. Renvoie 0 si le message est invalide.
int lire_zones_miroirs(const uint8_t *tampon, size_t taille, Zone *zones, uint32_t *nb);

// Lecture et écriture élémentaires, partagées avec les autres modules du protocole
uint8_t *ecrire_u16_protocole(uint8_t *p, uint16_t valeur);
uint8_t *ecrire_u32_protocole(uint8_t *p, uint32_t valeur);
const uint8_t *lire_u16_protocole(const uint8_t *p, uint16_t *valeur);
const uint8_t *lire_u32_protocole(const uint8_t *p, uint32_t *valeur);

#endif
