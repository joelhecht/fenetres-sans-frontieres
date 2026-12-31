// Presse-papiers partagé entre les deux postes (presse_papiers.h), du côté de Windows.
//
// Quand l'utilisateur copie sur ce poste, seule la liste des formats part. L'autre poste les met dans son
// presse-papiers en rendu différé : leur contenu n'est demandé ici qu'au moment où l'on colle chez lui.
// Une copie marquée confidentielle par le programme qui la fait (gestionnaire de mots de passe…) l'est aussi sur l'autre
// poste : elle s'y colle, mais l'historique de Windows ne la garde pas.
// Un fil propre au presse-papiers, avec sa fenêtre cachée, fait tout le travail : il peut attendre la réponse de
// l'autre poste pendant un collage sans figer le reste du programme.
#ifndef PRESSE_PAPIERS_WINDOWS_H
#define PRESSE_PAPIERS_WINDOWS_H

#include "glisser.h"
#include "presse_papiers.h"
#include "reseau_windows.h"

#include <ole2.h>
#include <stddef.h>
#include <stdint.h>

// Démarre le fil du presse-papiers. Ce qui est déjà dans le presse-papiers au démarrage n'est pas annoncé : les
// deux postes s'annonceraient leur contenu en même temps, et chacun perdrait le sien. Renvoie 0 en cas d'échec.
// nom_autre_poste : nom du dossier des fichiers à la demande (fichiers_demande.h)
int demarrer_presse_papiers(Liaison *liaison, const char *nom_autre_poste);

// Arrête le fil. Avec garder_contenu, et si ce poste propose encore le contenu de l'autre, ce contenu est demandé
// avant l'arrêt, pour rester disponible ensuite : la liaison doit encore fonctionner.
void arreter_presse_papiers(int garder_contenu);

// Message du presse-papiers reçu de l'autre poste. Appelée par le fil de réception.
void recevoir_message_presse_papiers(uint16_t type, const uint8_t *contenu, uint32_t longueur);

// La liaison vient d'être rétablie après une coupure : une copie faite ici pendant la coupure est annoncée
void reprendre_presse_papiers(void);

// À la coupure de la liaison, muette depuis silence_ms : les lectures de fichiers de l'autre poste attendent son retour,
// puis redemandent ce qui s'est perdu. reprendre_presse_papiers y met fin.
void suspendre_presse_papiers(uint64_t silence_ms);

// Contenus d'un glisser qui part de ce poste, lus par une cible (contenus de TUBE_ENTREE, tube_cibles.h) : fichiers,
// texte, HTML, texte enrichi, image. Ils sont convertis (l'image en PNG), les dossiers parcourus, et servis à l'autre
// poste sous le numéro renvoyé (glisser.h), sans toucher au presse-papiers, jusqu'à ce que l'autre poste dise que plus
// rien ne les lit (MESSAGE_GLISSER_LIBERE). Le numéro et les formats sont écrits dans debut. Si rien ne peut
// être donné : 0 au sens GLISSER_VERS_MIROIR ; un numéro sans aucun format au sens GLISSER_DEPUIS_MIROIR,
// pour que l'autre poste montre le sens interdit. 0 aussi si le presse-papiers partagé ne tourne pas.
// Appelable depuis n'importe quel fil.
uint32_t preparer_glisser(const uint8_t *contenus, size_t taille, DebutGlisser *debut);

// Début d'un glisser reçu de l'autre poste : ses formats, pour l'objet de données (creer_objet_glisser). Appelable
// depuis n'importe quel fil.
void noter_formats_glisser(const DebutGlisser *debut);

// Pour les essais : au plus ce nombre de glissers servis à la fois (8 sans appel), avant demarrer_presse_papiers
void limiter_glissers_servis(int nombre);

// Objet de données d'un glisser de l'autre poste, dont le début a été noté (noter_formats_glisser) : il propose ses
// formats, les fichiers en fichiers virtuels ; chaque contenu est demandé à l'autre poste à la lecture. Compteur de
// références à 1 ; NULL si le numéro n'est pas celui d'un glisser noté. Quand l'objet n'est plus tenu par personne,
// l'autre poste en est prévenu.
IDataObject *creer_objet_glisser(uint32_t numero);

// Fichiers que l'autre poste a copiés, lus ici sans collage. Appelables depuis n'importe quel fil.
// Numéro de sa dernière annonce si elle porte des fichiers, 0 sinon
uint32_t annonce_de_fichiers_de_l_autre(void);
// Leur liste, à libérer par liberer_liste_fichiers ; renvoie 0 si elle ne vient pas
int lister_fichiers_de_l_autre(uint32_t numero_annonce, FichierCopie **fichiers, uint32_t *nombre);
// Une tranche d'un fichier, TAILLE_MAX_TRANCHE_FICHIER octets au plus. Après une coupure, attend la reprise.
// Renvoie le nombre d'octets lus, -1 en cas d'échec.
int64_t lire_fichier_de_l_autre(uint32_t numero_annonce, uint32_t rang, uint64_t position, uint8_t *tampon,
                                uint32_t taille);

// Nom du programme qui tient le presse-papiers ouvert, « personne » s'il est libre
void nommer_detenteur_presse_papiers(char *programme, size_t taille);

typedef struct {
    volatile LONG annonces_envoyees, annonces_recues;
    volatile LONG contenus_fournis, contenus_refuses;  // à la demande de l'autre poste
    volatile LONG contenus_recus, contenus_manques;   // demandés à l'autre poste, au collage
    volatile LONG64 octets_fournis, octets_recus;
    // Glissers partis d'ici dont les contenus ont été servis, puis libérés par l'autre poste
    volatile LONG glissers_prepares, glissers_liberes;
} CompteursPressePapiers;

extern CompteursPressePapiers compteurs_presse_papiers;

#endif
