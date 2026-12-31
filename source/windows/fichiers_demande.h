// Fichiers de l'autre poste à la demande (fichiers « cloud » de Windows, cldapi) : un dossier local où ils apparaissent
// avec leur nom, leur taille et leur date, leur contenu ne venant qu'à la lecture.
// Un fichier posé qu'un programme modifie est renvoyé à l'autre poste dès qu'il est refermé.
// Ce qui est créé dans un dossier posé y est ajouté là-bas aussi, sauf les fichiers de travail des éditeurs.
// Ce qui est renommé, déplacé ou effacé ici l'est aussi là-bas, où l'original effacé va à la corbeille.
//
// Le dossier est %USERPROFILE%\partage\NOM_DU_POSTE, et chaque fichier y garde son chemin d'origine : C:\rep\x.txt de
// PORTABLE-BIS devient ~\partage\PORTABLE-BIS\C\rep\x.txt. Il vit le temps de la session, puis disparaît. Seuls les fichiers
// posés par le partage et restés intacts sont effacés : un fichier modifié, ou ajouté par l'utilisateur, est laissé.
#ifndef FICHIERS_DEMANDE_H
#define FICHIERS_DEMANDE_H

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

#include "presse_papiers.h"

#define FOURNISSEUR_DEMANDE L"PartageFenetres"
// Dossier de %USERPROFILE% qui contient ceux des autres postes ; l'utilisateur peut déjà en avoir un de ce nom
#define DOSSIER_COMMUN L"partage"

// Posé par le partage, et pas modifié depuis : un fichier modifié n'est plus marqué « à jour »
int est_fichier_intact(const WIN32_FIND_DATAW *d);

// Lit une tranche d'un fichier de l'autre poste ; renvoie le nombre d'octets lus, -1 en cas d'échec. Appelée depuis des
// fils de Windows.
typedef int64_t (*LectureTranche)(uint32_t numero_annonce, uint32_t rang, uint64_t position, uint8_t *tampon,
                                  uint32_t taille);

// Envoie à l'autre poste une tranche d'un fichier modifié ici, et attend sa réponse. Appelée par un seul fil.
typedef EtatRenvoi (*RenvoiTranche)(const TrancheModifiee *tranche);

// Début de session : retient l'autre poste, et efface ce qu'un arrêt brutal aurait laissé. Le dossier n'est créé qu'au
// premier fichier posé.
void preparer_fichiers_demande(const char *nom_autre_poste, LectureTranche lecture, RenvoiTranche renvoi);

// Pose les fichiers de la liste dont le rang est donné. Renvoie les chemins complets des éléments du premier niveau, à la
// suite, chacun suivi de son zéro, un zéro de plus à la fin (à libérer par free), et leur taille en caractères. NULL si
// l'un d'eux ne peut pas être posé : l'appelant les donne alors autrement.
WCHAR *poser_fichiers_demande(uint32_t numero_annonce, const FichierCopie *fichiers, const uint32_t *rangs,
                              uint32_t nombre, size_t *occupe);

// L'original d'un fichier posé a changé chez l'autre poste : le fichier prend sa taille et sa date, ce qu'un programme qui le
// montre remarque, et son contenu revient à la lecture suivante. Un fichier modifié ici n'est pas touché. Revient sans
// attendre.
void suivre_version_originale(const VersionOriginal *version);

// Ce qui a été fait ici, et que l'autre poste n'a pas
typedef enum {
    GESTE_ENREGISTRER = 0,
    GESTE_RENOMMER = 1,
    GESTE_EFFACER = 2,
    GESTE_DONNER = 3,  // copié ou glissé ici ; sa cause est un RefusDeDon (dossiers_refuses.h)
} GesteNonRenvoye;
// Fonction appelée quand un changement fait ici n'a pas pu l'être là-bas :
// chemin complet ici (UTF-8), cause (EtatRenvoi) et geste (GesteNonRenvoye). À donner avant le premier fichier posé.
typedef void (*AvisNonRenvoye)(const char *chemin, uint32_t cause, uint32_t geste);
void annoncer_non_renvoyes(AvisNonRenvoye avertir);

// Demandent à l'autre poste de faire chez lui ce qui a été fait ici, et attendent sa réponse.
// Appelées par le même fil que RenvoiTranche.
typedef struct {
    // rang reçoit la place de l'élément créé dans la liste
    EtatRenvoi (*creer)(const ElementCree *element, uint32_t *rang);
    EtatRenvoi (*deplacer)(const ElementDeplace *element);
    EtatRenvoi (*effacer)(const ElementEfface *element);
} ChangementsLaBas;
// À donner avant le premier fichier posé : sans elles, ces changements restent ici
void annoncer_changements(const ChangementsLaBas *changements);

// Fonction appelée quand change ce qu'un programme d'ici interdit aux autres sur un fichier posé : plus rien une fois qu'il
// l'a refermé, ou s'il s'est arrêté. Une ouverture brève n'est pas annoncée. À donner avant le premier fichier posé.
typedef void (*AnnonceTenue)(const TenueOriginal *tenue);
void annoncer_tenues(AnnonceTenue annoncer);

// Liaison coupée (1) : les fichiers posés sont tenus ouverts, sans permettre d'y écrire, de les effacer ni de les remplacer.
// Leur enregistrement échoue donc tout de suite, et ils se lisent encore. Liaison rétablie (0) : ils sont rendus, et les
// tenues déjà annoncées sont redites, même finies. Revient sans attendre.
void bloquer_fichiers_demande(int bloquer);

// Fin de session : les dernières modifications sont renvoyées, puis tout est effacé, sauf les fichiers modifiés, ajoutés ou encore ouverts
void arreter_fichiers_demande(void);

#endif
