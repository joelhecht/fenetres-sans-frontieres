// Objet de données OLE (IDataObject) qui propose dans ce poste ce que l'autre a copié, fichiers compris. L'explorateur
// ne colle des fichiers qui n'existent pas sur le disque (« fichiers virtuels ») que par le presse-papiers OLE : leur
// liste (CFSTR_FILEDESCRIPTORW), puis le contenu de chacun, lu par un flux (CFSTR_FILECONTENTS, IStream).
// Les contenus viennent d'un fournisseur : l'objet ne connaît pas le réseau.
#ifndef OBJET_DONNEES_PRESSE_PAPIERS_H
#define OBJET_DONNEES_PRESSE_PAPIERS_H

#include <windows.h>
#include <ole2.h>

#include <stdint.h>

#include "presse_papiers.h"

typedef struct {
    // Contenu d'un format ordinaire de Windows (texte, image…), NULL s'il ne vient pas
    HGLOBAL (*contenu)(uint32_t numero_annonce, UINT format);
    // Liste des fichiers ; *fichiers revient à l'objet, qui la libère. Renvoie 0 si elle ne vient pas.
    int (*liste)(uint32_t numero_annonce, FichierCopie **fichiers, uint32_t *nombre);
    // Lit une tranche d'un fichier dans tampon ; renvoie le nombre d'octets lus (moins à la fin), -1 en cas d'échec
    int64_t (*tranche)(uint32_t numero_annonce, uint32_t rang, uint64_t position, uint8_t *tampon, uint32_t taille);
    // L'objet et tous ses flux viennent d'être libérés : plus rien ne lira ses fichiers. Peut être NULL.
    void (*liberation)(uint32_t numero_annonce);
    // 1 : l'objet permet la lecture différée (IDataObjectAsyncCapability). Une cible d'un autre processus peut alors
    // lire les fichiers après la fin du glisser, en tâche de fond ; sans elle, elle doit les lire pendant son dépôt,
    // l'objet ne survivant pas au glisser.
    int lecture_differee;
} FournisseurPressePapiers;

// Format privé d'un objet de glisser (lecture_differee) : u32, numéro du glisser chez le poste qui sert ses fichiers.
// Une cible qui le trouve sait que le glisser vient de l'autre poste.
#define FORMAT_NUMERO_GLISSER L"PartageFenetresNumeroGlisser"

// Objet qui propose les formats ordinaires donnés, et les fichiers si avec_fichiers. Compteur de références à 1.
IDataObject *creer_objet_donnees(uint32_t numero_annonce, const UINT *formats, int nb_formats, int avec_fichiers,
                                 const FournisseurPressePapiers *fournisseur);

// Vignette d'un objet de glisser (lecture_differee) : l'image du glisser en CF_DIB. Au-dessus d'une
// application moderne (Windows Store, et certaines parties de l'Explorateur, son fil d'Ariane par exemple), l'image
// est dessinée par DataExchangeHost.exe, qui ignore « DragImageBits » : il prend une image ordinaire de l'objet, sinon
// l'icône du type du fichier virtuel (sonde_taille_image_glisser, -bitmap, -blanc, -ravive).
// points : de haut en bas, opacité prémultipliée, tels que l'aide de Windows les a rangés (multipliés par 191/255) ;
// la vignette garde sa transparence, cette atténuation défaite, et elle est recadrée sur ce qui est assez opaque. CF_DIB
// à en-tête BITMAPV5HEADER suivi des trois masques de couleur. Elle n'est montrée qu'à DataExchangeHost, à ce
// processus et à processus_permis (les cibles, qui peuvent mener DoDragDrop), et à personne une fois retirée.
// Sans effet si l'objet porte déjà une vraie image. Renvoie 1 si la vignette est confiée.
int confier_vignette(IDataObject *objet, const uint8_t *points, uint32_t largeur, uint32_t hauteur,
                     DWORD processus_permis);
// Dépôt décidé : la cible ne doit pas prendre la vignette au lieu des fichiers
void retirer_vignette(IDataObject *objet);

// L'objet propose aussi CF_HDROP (fichiers rapatriés dans un dossier temporaire) aux applications qui ne lisent pas
// les fichiers virtuels (Qt, GTK, .NET…). appelant_veut_hdrop : l'appel en cours vient-il d'une de ces
// applications, dans un autre processus ? Ou, d'un glisser, du processus qui le mène : Windows y fait office de cible
// pour les fenêtres qui acceptent les fichiers à l'ancienne (WM_DROPFILES : gvim). Il reçoit alors toujours oui à sa
// question de départ ; une lecture (lecture : GetData) n'est servie qu'au-dessus d'une telle fenêtre.
int appelant_veut_hdrop(int glisser, int lecture);
// Ce qui est décidé pour chaque processus appelant va au journal par cette fonction plutôt que par la sortie standard
// (processus des cibles, dont la sortie standard ne va pas au journal)
void rediriger_journal_presse_papiers(void (*ecrire)(const char *texte));
// Format privé, même contenu que CF_HDROP : une enveloppe (processus des cibles) le demande pour une telle application.
// Les cibles, qui lisent CF_HDROP pour elles-mêmes, ne déclenchent ainsi aucun rapatriement.
#define FORMAT_FICHIERS_RAPATRIES L"PartageFenetresFichiersRapatries"
// Efface les dossiers de fichiers rapatriés de plus de 24 h ; fait aussi à chaque rapatriement
void nettoyer_fichiers_rapatries(void);

// Formats ordinaires proposés par l'objet, pour les rendre avant l'arrêt
int formats_ordinaires_objet(IDataObject *objet, UINT *formats, int taille);
// L'objet ne porte ni fichiers ni format : glisser dont l'autre poste ne peut rien donner (preparer_glisser)
int objet_sans_contenu(IDataObject *objet);

#endif
