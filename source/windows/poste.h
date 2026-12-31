// Un poste du partage : la liaison avec l'autre poste, la disposition commune des écrans, les écrans virtuels qui
// reproduisent ceux de l'autre, et les fils qui font vivre le partage. Les deux postes jouent le même code.
// Chaque message part dans le repère de son émetteur ; le destinataire le convertit dès sa lecture.
// Un seul poste par processus : son état est la variable globale poste.
#ifndef POSTE_H
#define POSTE_H

#include "reseau_windows.h"

#include "description_ecrans.h"
#include "ecrans_windows.h"
#include "geometrie.h"
#include "nom_produit.h"
#include "paquet_signe.h"
#include "protocole.h"
#include "reglages.h"

#include <stdio.h>

// Messages du fil principal, sur la fenêtre de pilotage
#define MESSAGE_RECU (WM_APP + 2)
// Le miroir (wParam) est devenu actif sans clic : l'autre poste doit activer la fenêtre d'origine
#define MESSAGE_ACTIVER_ORIGINE (WM_APP + 7)
// Le miroir sous ce point est activé : appuyé par l'utilisateur d'ici, sur la cible posée devant, ou par la souris de
// l'autre poste. lParam : x et y.
#define MESSAGE_ACTIVER_MIROIR (WM_APP + 8)
// Identifiants de minuteur laissés à l'appelant (Poste.minuteur)
#define MINUTEUR_APPELANT 100
#define DELAI_ECRANS_MS 40000

// Mode essai du partage lancé par le service, demandé par la pause de celui-ci : le partage arrête tout sauf ses
// écrans virtuels, qu'il garde en vie pour les essais, puis signale qu'il est prêt. Il les retire à son arrêt.
// Tant que l'événement « prêt » est signalé, les écrans du pilote sont ceux du partage.
#define NOM_EVENEMENT_MODE_ESSAI L"Global\\" NOM_PRODUIT L"ModeEssai"
#define NOM_EVENEMENT_ESSAI_PRET L"Global\\" NOM_PRODUIT L"EssaiPret"
// Signalé avec le mode essai, ou pendant lui : l'utilisateur a suspendu le partage, qui ne garde pas ses écrans. Le
// programme reste là, pour répondre « en pause » aux autres postes.
#define NOM_EVENEMENT_SUSPENSION L"Global\\" NOM_PRODUIT L"Suspension"

// Que faire des écrans gardés par le partage en mode essai, quand ce poste en a besoin
typedef enum {
    ECRANS_GARDES_RETIRES,  // retirés, pour en créer de neufs
    ECRANS_GARDES_REPRIS,   // pour les essais : repris s'ils ont les résolutions voulues, sinon retirés ; laissés au
                            // partage à la fin
} EcransGardes;

// Compteurs lus par les essais et par le bilan de fin
typedef struct {
    // Entrées de ce poste envoyées à l'autre
    volatile LONG textes_envoyes, textes_rejoues;
    volatile LONG souris_envoyees, touches_envoyees, defilements_fins_envoyes, appuis_envoyes, passages_envoyes;
    // Entrées de l'autre poste rejouées ici
    volatile LONG souris_rejouees, touches_rejouees, molettes_rejouees, entrees_refusees;
    volatile LONG touches_hors_ecrans_virtuels;  // frappes écartées : la fenêtre active n'est pas montrée à l'autre
    // Zones des miroirs (MESSAGE_ZONES_MIROIRS) : envoyées par ce poste, reçues de l'autre
    volatile LONG zones_envoyees, zones_recues;
    // Appuis de la souris de ce poste, sur un écran de l'autre, tombés dans une zone de ses miroirs : laissés aux
    // fenêtres de ce poste
    volatile LONG appuis_sur_mes_miroirs;
    // Appuis de l'autre poste tombés dans une zone des miroirs d'ici, décidés chez lui (MESSAGE_APPUI_SUR_MIROIR) ;
    // et ceux qu'il a envoyés ici mais qui y tombent sur un miroir (zones pas encore à jour chez lui)
    volatile LONG appuis_sur_miroir_recus, appuis_recus_sur_un_miroir;
    // Emprunts (MESSAGE_EMPRUNT_SOURIS) : annonces envoyées par ce poste (appuis et relâchements), emprunts de la
    // souris d'ici par l'autre poste
    volatile LONG emprunts_annonces, emprunts_recus;
    // Places adoptées par ce poste après un déplacement de ses écrans virtuels dans Windows
    volatile LONG places_adoptees;
    // Glissers miroirs menés par la souris de l'autre poste, déposés ici sur son ordre
    volatile LONG glissers_miroirs_deposes_sur_ordre;
    // Glissers miroirs menés par la souris d'ici, son appui parti vers l'autre poste, déposés ici à son relâchement ;
    // et glissers d'ici menés par la souris de l'autre poste encore vivants sur la cible de refus à son relâchement
    volatile LONG glissers_miroirs_deposes_au_relachement, glissers_vivants_au_relachement;
    // Fenêtres de ce poste montrées à l'autre
    volatile LONG64 releves, images_prises, tuiles_envoyees, octets_envoyes, duree_encodage_us, duree_envoi_us;
    volatile LONG images_envoyees, captures_ouvertes, captures_refusees, fenetres_annoncees, annonces_sans_contenu;
    // Images parties en flux vidéo (comptées aussi dans images_envoyees), encodeurs refusés ou hors d'usage
    volatile LONG images_video, encodeurs_video_en_echec;
    // Tours où une fenêtre en flux vidéo a attendu l'autre poste, trop lent
    volatile LONG attentes_video;
    // En mode automatique : passages d'une fenêtre en flux vidéo, retours aux tuiles fenêtre immobile ou peu changée
    volatile LONG passages_video, retours_immobile, retours_part_faible;
    // Écart entre les bords droit et bas d'un miroir chez l'autre (position annoncée + taille de l'image) et ceux
    // de la fenêtre
    volatile LONG ecart_bord_max;
    volatile LONG64 cumul_ecarts_bord, mesures_bord;
    volatile LONG mesures_envoyees, mesures_revenues, aller_retour_max_ms;
    volatile LONG64 cumul_aller_retour_ms;
    // Fenêtres de l'autre poste montrées ici
    volatile LONG images_recues;
    volatile LONG images_video_recues, paquets_video_ecartes;  // écartés : sans image clé avant eux, ou indécodables
    volatile LONG curseurs_montres;  // positions du curseur de l'autre poste reçues pour être montrées ici
    volatile LONG64 octets_recus, instant_derniere_image, duree_application_us;
    // Images vidéo reçues : part du décodage et part de la conversion en BGRA dans duree_application_us ; plus grand nombre
    // de travaux en attente dans la file des contenus (remis à zéro par qui le lit) ; flux rompus, file pleine
    volatile LONG64 duree_decodage_us, duree_conversion_us;
    volatile LONG attente_max_contenus, ruptures_video;
} Compteurs;

typedef enum {
    VIDEO_JAMAIS = 0,  // tuiles seules
    VIDEO_TOUJOURS,    // flux vidéo pour toute fenêtre opaque, pour les essais ; tuiles pour les transparentes
    VIDEO_AUTO,        // flux vidéo pour une fenêtre opaque dont l'image change beaucoup (bascule_video.h)
} ModeVideo;

typedef struct {
    // --- Réglages, à donner avant ouvrir_poste
    const char *adresse;  // NULL : ce poste attend que l'autre se connecte
    // Avec une adresse : ce poste tente de se connecter, puis écoute un court moment, et recommence jusqu'à la liaison.
    // L'ordre de lancement des deux postes est alors indifférent. Sinon, il se connecte seulement.
    int alterner;
    // Noms et adresses de l'autre poste, tentés tous à la fois (tenter_liaisons) ; sans eux, adresse seule.
    // Le tableau doit vivre autant que le poste.
    const char *const *candidats;
    int nb_candidats;
    // Port connu de chacun, 0 s'il ne l'est pas : port, puis PORT_PARTAGE, sont alors tentés. NULL : port seul.
    const uint16_t *ports_candidats;
    // Appelée quand la liaison est établie ou rétablie, l'autre poste reconnu : son nom, son adresse IP, et le nom ou
    // l'adresse par lesquels ce poste l'a joint (NULL s'il s'est connecté à ce poste). port : celui où l'autre écoute.
    // Peut être NULL.
    void (*liaison_etablie)(const char *nom, const char *ip, uint16_t port, const char *adresse_tentee);
    // Appelée quand l'autre poste est reconnu, avant que les places soient échangées : remplit *placement avec la place
    // réglée pour lui. NULL : placement vaut pour tous.
    void (*placement_regle)(const char *nom, ReglagePlacement *placement);
    // Appelée quand le réglage d'ici change : celui de l'autre poste, plus récent, l'emporte, ou l'utilisateur a déplacé
    // les écrans virtuels dans les paramètres de Windows. La place est celle du poste nom, vue de celui-ci. Peut être NULL.
    void (*placement_change)(const char *nom, const ReglagePlacement *placement);
    // Appelée à chaque tentative de reprise : le nom et les adresses connus du poste perdu, dans liste, au plus max.
    // Renvoie leur nombre. Peut être NULL.
    int (*adresses_connues)(const char *nom, char liste[][TAILLE_MAX_ADRESSE], int max);
    // Annonces sur le réseau local (decouverte.h) : un poste appairé qui s'annonce est tenté à cette adresse
    int decouverte;
    // Poste attendu (choisi par l'utilisateur, ou dernier poste joint), par son nom ou une adresse, ou NULL pour
    // n'importe lequel : seul ce poste est tenté et accepté, et seules ses annonces comptent, même s'il n'est pas
    // encore appairé
    const char *poste_attendu;
    // Le poste attendu n'est plus tenté : ce poste écoute seulement, et ne l'accepte que s'il se connecte
    int ecoute_seule;
    uint16_t port;        // port TCP où ce poste écoute ; 0 : PORT_PARTAGE. L'autre poste peut avoir le sien.
    ReglagePlacement placement;  // où l'utilisateur de ce poste voit l'autre
    int mesurer;          // chaque image envoyée est suivie d'une mesure de l'aller-retour
    ModeVideo video;      // contenu des fenêtres montrées à l'autre : en tuiles, ou aussi en flux vidéo
    FILE *journal;        // journal détaillé des captures, ou NULL
    // Appelée par le fil de réception à chaque appui de l'autre poste rejoué ici, à sa position. Peut être NULL.
    void (*appui_rejoue)(int32_t x, int32_t y);
    // Appelée par le fil principal pour les minuteurs de l'appelant. Peut être NULL.
    void (*minuteur)(UINT_PTR identifiant);
    // Appelée par le fil de réception pour un type de message que le poste ne connaît pas : ceux des essais. Peut être
    // NULL.
    void (*message_inconnu)(uint16_t type, const uint8_t *contenu, uint32_t longueur);
    // Pour les essais : le clavier ne suit pas la fenêtre active au passage de la souris
    int sans_clavier_suivi;
    // Pour les essais : un poste inconnu est accepté sans question, pour cette liaison seulement, sans être
    // enregistré parmi les postes appairés
    int appairer_sans_question;
    int nouvelle_identite;  // remplace l'identité de ce poste avant la liaison : les autres devront refaire l'appairage
    // Identité et postes appairés dans le rangement de la machine (service système), et non dans celui du compte
    // Windows (cles_windows.h)
    int rangement_machine;
    // Événement d'arrêt ouvert par celui qui a lancé ce poste, qui en garde la maîtrise. NULL : PartageFenetresArret,
    // propre à la session, remis à zéro au lancement.
    const WCHAR *nom_evenement_arret;
    // Lancé par le service : il peut demander le mode essai (NOM_EVENEMENT_MODE_ESSAI)
    int mode_essai_possible;
    // Lancé par le service : l'état de la liaison est publié pour l'icône de la session (etat_liaison.h)
    int publier_etat;
    int tube_d_essai;  // pour les essais : publié dans FORMAT_NOM_TUBE_ETAT_ESSAI
    // Mise à jour d'un poste par l'autre (mise_a_jour.h), que leurs protocoles diffèrent ou non.
    // Dossier des paquets fournis et reçus ; NULL : ce poste n'en fournit ni n'en demande.
    const WCHAR *dossier_mises_a_jour;
    const ClePublique *cles_mises_a_jour;  // CLES_DU_PROJET, sauf pour les essais
    int nb_cles_mises_a_jour;
    // Appelée quand le paquet accepté (accord_mise_a_jour.h) est reçu et vérifié. Renvoie 0 s'il ne peut pas être
    // installé. Peut être NULL.
    int (*mise_a_jour_recue)(const WCHAR *paquet);
    // L'utilisateur accepte-t-il d'avance les versions des postes appairés ? Appelée par plusieurs fils. NULL : non.
    int (*mises_a_jour_automatiques)(void);
    EcransGardes ecrans_gardes;
    // Pour les essais : la liaison, ses reprises et les mises à jour, sans rien partager ni créer d'écran
    int liaison_seule;
    // Pour les essais : durée du trou noir (simuler_trou_noir) déclenché par l'événement PartageFenetresTrouNoir.
    // 0 : pas de trou noir.
    DWORD trou_noir_ms;

    // --- État établi par ouvrir_poste
    Liaison *liaison;
    int ecoute;        // ce poste a accepté la liaison
    char nom[TAILLE_MAX_NOM_POSTE], nom_de_l_autre[TAILLE_MAX_NOM_POSTE];
    int meme_machine;  // l'autre poste tourne sur cette machine
    ReglagePlacement place_de_l_autre;  // retenue par les deux postes, vue de celui-ci
    int autre_a_droite;  // pour les essais, qui se passent d'un côté à l'autre
    DescriptionPoste local, distant;  // chacune dans le repère de son poste ; leur place commune : positions()
    WCHAR noms_reels[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];

    // --- Écrans virtuels de ce poste, à l'image de ceux de l'autre, créés par un fil à part
    int nb_virtuels;
    WCHAR noms_virtuels[MAX_ECRANS_VIRTUELS][TAILLE_NOM_ECRAN];
    volatile LONG virtuels_prets, virtuels_impossibles;
    int virtuels_repris;  // ceux du partage en mode essai : ce poste ne les retire pas

    HWND pilotage;  // fenêtre de messages du fil principal
    Compteurs compteurs;
} Poste;

extern Poste poste;

// Place des écrans des deux postes, dans le repère de ce poste. Un bloc publié ne change plus : une nouvelle disposition
// en publie un autre, d'un coup. Une fonction qui en lit plusieurs valeurs prend le bloc une seule fois, pour ne pas
// mélanger deux dispositions.
typedef struct {
    int32_t decalage_x, decalage_y;  // repère de ce poste = repère de l'autre + décalage
    DescriptionPoste distant_place;  // écrans de l'autre, dans le repère de ce poste
    int nb_reels;
    Zone zones_reelles[MAX_ECRANS_POSTE];
    Zone zone_principale;  // écran réel principal de ce poste
    // Écrans virtuels de ce poste ; aucun tant qu'ils n'ont pas été prêts une première fois
    int nb_virtuels;
    Zone zones_virtuelles[MAX_ECRANS_VIRTUELS];
    uint32_t echelles_virtuelles[MAX_ECRANS_VIRTUELS];  // en pour cent
    Zone zone_virtuelle;  // englobe tous les écrans virtuels, et parfois des écrans réels ; pour les essais
} Positions;

// Bloc en vigueur, jamais NULL. Appelable depuis n'importe quel fil ; le bloc rendu reste lisible sans limite de temps.
const Positions *positions(void);

// Barres des tâches des écrans virtuels de ce poste, comparées à celles des écrans qu'ils reproduisent (AccordBarres).
// *compensees, s'il est donné : 1 si leurs zones de travail sont pourtant les mêmes. Appelable depuis n'importe quel fil.
AccordBarres accord_des_barres(int *compensees);
// Zones de travail écrites directement depuis le début : quelques-unes, sinon l'Explorateur les défait sans cesse
int nb_accords_de_zones(void);

// Charge l'identité de ce poste, établit la liaison, la chiffre après la poignée de main, fait confirmer le code à
// l'utilisateur si l'un des deux postes ne connaît pas l'autre, échange les bonjours et les descriptions d'écrans, et
// calcule la disposition commune. Renvoie 0 en cas d'échec ; le message est déjà affiché.
int ouvrir_poste(void);

// Ferme un poste ouvert mais pas démarré (appairage seul) : l'autre poste est prévenu que ce n'est pas une coupure
void fermer_poste_ouvert(void);

// Démarre tout : réception, écrans virtuels, capture ou miroirs, interception. Appelée par le fil principal, qui
// doit ensuite traiter ses messages (patienter). Renvoie 0 si le poste ne peut pas fonctionner.
int demarrer_poste(HINSTANCE instance);

// Retire les crochets et arrête l'envoi des entrées. Appelée aussi par arreter_poste.
void arreter_entrees_du_poste(void);

// Arrête tout, retire les écrans virtuels, affiche le bilan et ferme la liaison. Renvoie 0 si le retrait des écrans
// virtuels est incomplet.
int arreter_poste(void);

// Le service a demandé le mode essai, ou l'autre poste y est passé (son au revoir le dit) et ce poste, lancé par le
// service, peut y passer aussi
int mode_essai_demande(void);

// Mode essai : arrête tout comme arreter_poste, sauf les écrans virtuels, signale que le poste est prêt, attend
// l'événement d'arrêt, puis retire les écrans. Quand c'est l'autre poste qui y est passé, la pause du service d'ici
// est d'abord attendue 30 s au plus ; sans elle, les écrans sont retirés. Renvoie 0 si leur retrait est incomplet.
int garder_les_ecrans_pour_les_essais(void);

// L'utilisateur a suspendu le partage lancé par le service
int partage_suspendu(void);
// Suspendu alors qu'il cherchait encore l'autre poste : le programme répond « en pause » jusqu'à la reprise
void rester_suspendu(void);

// Attend en traitant les messages du fil principal. Renvoie 0 si l'arrêt a été demandé (Ctrl+C, événement d'arrêt,
// liaison coupée).
int patienter(DWORD duree_ms);

// Renvoie 1 quand les écrans virtuels sont prêts, 0 s'ils sont impossibles ou en retard
int attendre_ecrans_virtuels(void);

// Appelables depuis n'importe quel fil
int point_sur_un_ecran_virtuel(POINT point);  // 0 tant que les écrans virtuels ne sont pas prêts
int fenetre_sur_un_ecran_virtuel(HWND fenetre);  // au moins en partie

// --- Surveillance des fils : un fil qui reste trop longtemps sur la même étape est signalé, et une image mémoire
// du processus est écrite à côté du programme
enum { FIL_ENVOI, FIL_PRINCIPAL, FIL_RECEPTION, NB_FILS_SURVEILLES };
void noter_etape(int fil, const char *etape);
// Le fil attend un événement extérieur : une longue attente est alors normale
void noter_attente(int fil);

// --- Outils
LONG64 microsecondes_depuis(LARGE_INTEGER debut);
// Ajoute une ligne au journal détaillé, s'il y en a un
void journaliser(const char *format, ...);
void afficher_description(const char *titre, const DescriptionPoste *d);
Zone zone_d_ecran(const DescriptionEcran *e);
int32_t largeur_zone(Zone z);
int32_t hauteur_zone(Zone z);
void noter_maximum(volatile LONG *maximum, LONG valeur);

#endif
