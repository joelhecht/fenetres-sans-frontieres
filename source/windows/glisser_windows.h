// Glisser-déposer de fichiers avec un miroir (glisser.h), du côté de Windows. Copie seulement.
//
// Un glisser qui passe d'un poste à l'autre est reproduit sur le poste qui le reçoit par un glisser miroir : un glisser
// de fichiers virtuels servis par le poste de la source, lancé depuis un appui simulé sur une petite fenêtre placée
// sous le curseur. Il y a au plus un glisser par poste et par geste, chacun vivant jusqu'au relâchement.
//
// Sens « vers un miroir » (GLISSER_VERS_MIROIR) : l'utilisateur de ce poste glisse des fichiers d'une de ses
// fenêtres vers le miroir d'une fenêtre de l'autre poste.
//   - Ici : une cible de dépôt presque transparente est collée en permanence devant chaque miroir. Les cibles vivent
//     dans un processus à part, de niveau d'intégrité moyen (partage --cibles) : Windows ne laisse pas l'Explorateur
//     déposer dans un programme élevé. Ce processus rapporte l'entrée du glisser (avec ses fichiers), ses positions,
//     sa sortie et son dépôt ; ce poste les transmet.
//   - Chez l'autre : le glisser miroir, que les positions reçues déplacent et que le dépôt reçu relâche. L'effet de la
//     cible sous son curseur revient ici, et les cibles le proposent à la source.
#ifndef GLISSER_WINDOWS_H
#define GLISSER_WINDOWS_H

#include <windows.h>

#include <stdint.h>

#include "diagnostic.h"
#include "glisser.h"

// Démarre le fil du glisser et le processus des cibles. Après demarrer_presse_papiers. Renvoie 0 en cas d'échec.
int demarrer_glisser(void);
// Abandonne un glisser en cours, arrête le fil et le processus des cibles
void arreter_glisser(void);

// Message du glisser reçu de l'autre poste (sauf MESSAGE_GLISSER_LIBERE, pour le presse-papiers). Appelée par le fil
// de réception.
void recevoir_message_glisser(uint16_t type, const uint8_t *contenu, uint32_t longueur);

// La liaison est coupée : un glisser en cours de l'autre poste est abandonné, le bouton qu'il tenait ici relâché
void oublier_glisser(void);

// Les cibles restent affichées, chacune juste devant un miroir montré, à sa taille. Recolle celles qui ne le sont plus
// (miroir déplacé, passé devant, apparu ou disparu) et cache celles qui n'ont plus de miroir. Par le fil principal,
// souvent : ne fait rien quand tout est en place.
void aligner_cibles(void);
// Relance les processus des cibles qui se sont arrêtés. Appelée régulièrement par le fil principal.
void surveiller_cibles(void);
// État de chaque processus des cibles (CIBLES_ORDINAIRES, CIBLES_ELEVEES), une seconde au plus chacun. Depuis n'importe quel
// fil.
EtatCibles sonder_cibles(int processus, uint32_t *relance_ms);
// Forme du curseur de l'autre poste, au format du protocole (ecrire_forme_curseur) : les cibles la posent au-dessus
// des miroirs, comme les miroirs eux-mêmes. Appelable depuis n'importe quel fil.
void transmettre_forme_curseur_aux_cibles(const uint8_t *forme, uint32_t taille);

// Sens « depuis un miroir » (GLISSER_DEPUIS_MIROIR) : un glisser commencé dans une fenêtre de ce poste par la souris
// de l'autre, sur le miroir de cette fenêtre chez lui ou passée sur les écrans d'ici, et qui revient chez lui.
//   - Ici : une cible de refus couvre en permanence chaque écran virtuel, sauf la partie visible des miroirs des
//     fenêtres d'ici chez l'autre (zones reçues). Le glisser qui y entre, donc au-dessus d'une fenêtre de l'autre ou
//     de son bureau, part vers l'autre poste (ses fichiers sont servis d'ici) ; la cible refuse le dépôt, l'original
//     n'est pas touché.
//   - Chez l'autre : le glisser miroir, sous sa souris. Au-dessus du miroir d'une fenêtre d'ici, la cible de ce miroir
//     lui propose la copie sans rien transmettre : c'est le glisser d'origine qui est dessous, ici.
//   - Souris de l'autre poste (miroir d'une fenêtre d'ici), son appui parti ici : les deux glisser vivent jusqu'à son
//     vrai relâchement. Chez lui, il décide du dépôt du glisser miroir (prendre_fin_glisser_miroir_mene_ici) ; ici, le
//     relâchement est rejoué sur la cible de refus, qui ne prend rien.
//   - Souris d'ici, passée sur l'autre poste : les deux glisser vivent jusqu'au vrai relâchement, qui finit celui
//     d'ici ; ce poste ordonne alors au glisser miroir de déposer, si le glisser d'ici est sur la cible de refus, ou
//     d'abandonner (prendre_fin_glisser_mene_ici).
// Un glisser de l'autre poste est mené ici, bouton simulé enfoncé. Appelable depuis n'importe quel fil.
int glisser_de_l_autre_en_cours(void);
// Le même, jusqu'à la fin de son dépôt : la cible n'a pas encore pris les données, le curseur doit rester sur elle
int glisser_de_l_autre_pas_fini(void);
// Bouton relâché sur une fenêtre d'ici, dépôt pas encore fait : Windows dépose là où est le curseur à cet instant, et
// non là où le bouton a été relâché. Les déplacements de l'autre poste ne doivent donc pas encore être rejoués.
int depot_de_l_autre_imminent(void);

// Pour les essais : taille de la dernière image de glisser reçue de l'autre poste (0 × 0 avant la première)
void taille_derniere_image_glisser(int *largeur, int *hauteur);

int glisser_depuis_miroir_en_cours(void);
// 1 si ce poste mène un glisser miroir pour un glisser parti d'un miroir chez l'autre (source chez l'autre, qui montre
// déjà son image). Appelable depuis n'importe quel fil.
int glisser_miroir_depuis_en_cours(void);
// 1 si ce glisser miroir est en cours et que la fenêtre survolée accepte le dépôt. Appelable depuis n'importe quel fil.
int glisser_miroir_depuis_permis(void);
// 1 si ce glisser miroir reproduit un glisser parti d'un contrôle XAML chez l'autre (DEBUT_SOURCE_XAML) : la flèche
// reste gardée pendant tout le glisser, même quand l'image capturée n'est plus montrée. Par n'importe quel fil.
int glisser_miroir_depuis_xaml(void);
// L'image de ce glisser miroir est remplacée par celle-ci (TUBE_IMAGE_MIROIR), là où Windows la montre ; NULL remet
// l'image d'origine. Appelable depuis n'importe quel fil.
void remplacer_image_glisser_miroir(const ImageGlisser *image);
// L'image que l'aide de Windows dessine au-dessus des cibles est masquée (1) ou de nouveau montrée (0)
// (TUBE_MASQUER_IMAGE) : celle que l'autre poste capture dans DragVisualWindow la remplace. Appelable depuis
// n'importe quel fil.
void masquer_image_aide_des_cibles(int masquer);
// L'image montrée ici à la place porte elle-même le signe de l'effet (1) ou non (0) : le glisser miroir garde alors
// la flèche pour curseur (TUBE_FLECHE). Appelable depuis n'importe quel fil.
void garder_la_fleche(int fleche);
// 1 si un glisser d'ici, mené par la souris d'ici passée sur l'autre poste, y est reproduit. Appelable depuis
// n'importe quel fil.
int glisser_d_ici_chez_l_autre(void);
// Pendant un glisser miroir mené par la souris d'ici (glisser d'origine chez l'autre), Échap est posté à sa fenêtre
// de départ, dont le fil fait tourner sa boucle : la frappe, qui va à la fenêtre active, ne l'atteindrait pas. Mené
// par les cibles, il leur ordonne l'abandon. Renvoie 1 si c'est fait, 0 sans tel glisser. Rapide, appelable depuis
// n'importe quel fil.
int poster_echap_au_glisser_miroir(int enfoncee);
// Vrai relâchement gauche de l'utilisateur d'ici : si son glisser est passé à l'autre poste, renvoie son numéro et
// l'issue à ordonner (GLISSER_DEPOSE s'il est dans la cible de refus), et le glisser est fini ici ; 0 sinon. Rapide,
// appelable par le fil de l'interception. L'ordre part ensuite par envoyer_fin_glisser_mene_ici, d'un autre fil.
// Pris aussi sur Échap, la souris revenue ici, pour un abandon sans attendre le relâchement (echap vaut 1).
uint32_t prendre_fin_glisser_mene_ici(uint8_t *issue);
void envoyer_fin_glisser_mene_ici(uint32_t numero, uint8_t issue, int echap);
// Vrai relâchement gauche de l'utilisateur d'ici, dont l'appui sur un miroir est parti vers l'autre poste : si un
// glisser miroir mené par cette souris est en cours ici, il est déposé (hors des miroirs et des écrans de l'autre,
// renvoie 1) ou abandonné (renvoie 0). Rapide, appelable par le fil de l'interception.
int prendre_fin_glisser_miroir_mene_ici(void);
// Souris d'ici prêtée à l'autre poste, dont la souris mène un glisser commencé ici : son relâchement va être rejoué
// (noter_relachement_de_l_autre), puis l'emprunt finit (finir_glisser_mene_par_l_autre). Par le fil de réception.
void noter_relachement_de_l_autre(void);
void finir_glisser_mene_par_l_autre(void);

// Identifiant du processus des cibles, 0 s'il ne tourne pas
DWORD identifiant_processus_cibles(void);

// Image d'un glisser mené sur un écran virtuel de ce poste, montrée chez l'autre (image_glisser_montree.c). Démarré et
// arrêté avec le glisser.
int demarrer_image_glisser_montree(void);
void arreter_image_glisser_montree(void);
// MESSAGE_GLISSER_IMAGE_MONTREE reçu de l'autre poste. Appelée par le fil de réception.
void recevoir_image_glisser_montree(const uint8_t *contenu, uint32_t longueur);
// Liaison coupée : l'image reçue n'est plus montrée
void retirer_image_glisser_montree(void);
// 1 si le glisser d'ici, reproduit par l'autre poste au-dessus d'une de ses fenêtres, lui a donné une image faite par le
// Shell : l'autre la montre avec le texte de sa cible, l'image dessinée ici ne doit pas s'y ajouter. 0 quand sa cible
// refuse le dépôt : Windows peut alors n'y montrer aucune image (fenêtre élevée), celle d'ici porte le sens interdit.
// Appelée par le seul fil de l'image.
int image_donnee_au_glisser_de_l_autre(void);
// 1 si le glisser d'ici est parti d'un contrôle XAML : DragVisualWindow visible, et aucune SysDragImage d'ici depuis
// l'appui (un glisser de l'aide du Shell en montre une dès son départ, sonde_visuel_precoce). Par n'importe quel fil.
int glisser_d_ici_xaml(void);
// MESSAGE_GLISSER_IMAGE_RANGEE et MESSAGE_GLISSER_DESCRIPTION reçus de l'autre poste. Par le fil de réception.
void recevoir_image_rangee(const uint8_t *contenu, uint32_t longueur);
// L'image rangée montrée ici, s'il y en a une, devient la vignette de l'objet du glisser reproduit (confier_vignette).
// Renvoie 1 si elle est confiée.
struct IDataObject;
int confier_vignette_rangee(struct IDataObject *objet);
// Avec IMAGE_GLISSER_CADRE dans les options, l'objet porte « UsingDefaultDragImage » : l'aide de Windows montre son
// image sur un fond blanc, dans un cadre, comme celle de l'Explorateur. À appeler après InitializeFromBitmap.
struct IDataObject;
void marquer_image_cadre(struct IDataObject *objet, uint8_t options);
// Description du dépôt de la vraie cible de l'autre poste, à écrire par les cibles des miroirs dans l'objet du
// glisser miroir qui les survole
void transmettre_description_aux_cibles(const DescriptionGlisser *d);
void recevoir_description_glisser(const uint8_t *contenu, uint32_t longueur);

// Fenêtre de capture du glisser. Pendant un glisser d'un programme d'ici, à l'arrivée du curseur sur un écran virtuel,
// image_glisser_montree.c demande le détour (demander_capture_glisser : 0 sans processus des cibles), puis en dit la
// fin (finir_capture_glisser). Le fil du tube lui rapporte ce que le processus des cibles a lu : l'objet gardé, le
// message MESSAGE_GLISSER_IMAGE_RANGEE prêt à partir (confié, à libérer par free), la description du dépôt au format
// du protocole, ou l'échec du détour.
int demander_capture_glisser(void);
// Image rangée remise à l'échelle de l'écran d'ici sous le curseur (1, par défaut) pendant que la fenêtre de capture
// garde l'objet. Windows place l'image selon le décalage rangé à l'échelle de l'écran de départ, mais la dessine à
// celle de l'écran sous le curseur : ailleurs, elle est décalée (refonte_glisser.md). Le processus des cibles ne la
// remet à l'échelle que s'il voit la fenêtre de l'image à la place fausse, et laisse faire Windows sinon ; 0
// (reechelle_image_glisser=non dans les réglages) le débraye tout à fait. voulue : demandée à chaque glisser qui
// arrive sur un écran virtuel, par un seul fil.
void regler_reechelle_image_glisser(int (*voulue)(void));
// Points de 4 octets, couleurs déjà multipliées par l'opacité, redimensionnés par interpolation entre quatre voisins
void redimensionner_points(const uint8_t *source, int largeur, int hauteur, uint8_t *cible, int largeur_cible,
                           int hauteur_cible);
void finir_capture_glisser(void);
// Bouton gauche relâché après un détour : le processus des cibles cesse de suivre l'image du glisser
void annoncer_bouton_relache_aux_cibles(void);
// L'image est suivie depuis l'entrée dans une cible d'écran virtuel, sans détour : le relâchement du bouton est
// surveillé pour l'annoncer de même. Appelable depuis n'importe quel fil.
void surveiller_bouton_pour_les_cibles(void);
void noter_capture_entree(void);
void noter_image_rangee(uint8_t *message, uint32_t taille);
// Image faite par le Shell pour le glisser en cours, au format de « DragImageBits », NULL sans elle : complète l'image
// capturée que le haut d'un écran virtuel coupe. Copiée. Appelable depuis n'importe quel fil.
void noter_image_fond(const uint8_t *bits, uint32_t taille);
void noter_description_capturee(const uint8_t *message, uint32_t taille);
void noter_echec_capture(void);

// Boucle du processus des cibles (partage --cibles, ou --cibles-elevees pour les seules cibles des miroirs de fenêtres
// élevées), jusqu'à ce que le partage ferme son tube. Renvoie le code de sortie du programme.
int executer_cibles(int miroirs_seulement);

#endif
