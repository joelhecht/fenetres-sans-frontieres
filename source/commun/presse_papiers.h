// Messages du presse-papiers partagé. Code portable.
//
// Le poste où l'on copie annonce seulement les formats disponibles ; l'autre poste les propose à ses programmes, et
// ne demande le contenu d'un format qu'au moment où l'on colle. Un format est désigné par un type de média
// (« text/plain;charset=utf-8 »…), le même sur tous les systèmes ; chaque poste le traduit dans ses formats à lui.
#ifndef PRESSE_PAPIERS_H
#define PRESSE_PAPIERS_H

#include <stddef.h>
#include <stdint.h>

// Texte en UTF-8, sans zéro final
#define FORMAT_TEXTE "text/plain;charset=utf-8"
// Document HTML en UTF-8 ; la partie copiée est entre <!--StartFragment--> et <!--EndFragment--> si ces marques y sont
#define FORMAT_HTML "text/html;charset=utf-8"
// Texte enrichi, tel que le programme l'a produit
#define FORMAT_RTF "text/rtf"
#define FORMAT_PNG "image/png"
// Image vectorielle, texte XML en UTF-8 ; proposée avec son PNG par les programmes qui la produisent
#define FORMAT_SVG "image/svg+xml"
// Fichiers et dossiers : le contenu de ce format est leur liste (ListeFichiers) ; le contenu de chaque fichier est
// demandé à part, tranche par tranche (MESSAGE_DEMANDE_FICHIER_PRESSE_PAPIERS)
#define FORMAT_FICHIERS "application/x-partage-fichiers"
// Sans contenu : la copie est confidentielle (mot de passe…), l'autre poste marque la sienne de même
#define FORMAT_CONFIDENTIEL "application/x-partage-confidentiel"

// Taille maximale d'un contenu ; il voyage en morceaux de TAILLE_MORCEAU_PRESSE_PAPIERS octets au plus, entre lesquels
// les autres messages passent
#define TAILLE_MAX_CONTENU_PRESSE_PAPIERS (256u * 1024u * 1024u)
#define TAILLE_MORCEAU_PRESSE_PAPIERS (256u * 1024u)

#define TAILLE_MAX_NOM_FORMAT 64  // zéro final compris
#define MAX_FORMATS_PRESSE_PAPIERS 16

// MESSAGE_ANNONCE_PRESSE_PAPIERS : u32 numéro de l'annonce, u8 nombre de formats, puis pour chacun u8 longueur et
// le nom, en caractères ASCII visibles. Aucun format : le presse-papiers de l'émetteur ne contient plus rien de
// transportable. Le numéro ne porte jamais NUMERO_GLISSER (glisser.h), réservé aux glissers : les demandes de
// contenu et de tranches peuvent viser l'un ou l'autre.
typedef struct {
    uint32_t numero;
    int nb_formats;
    char formats[MAX_FORMATS_PRESSE_PAPIERS][TAILLE_MAX_NOM_FORMAT];
} AnnoncePressePapiers;

// Liste de formats, dans une annonce comme dans le début d'un glisser (glisser.h) : u8 nombre, puis pour chacun u8
// longueur et le nom. Renvoient la position qui suit la liste, NULL si un nom est invalide, s'il y a trop de formats
// ou si la liste dépasse fin.
uint8_t *ecrire_liste_formats(uint8_t *p, const uint8_t *fin, int nb_formats,
                              const char formats[][TAILLE_MAX_NOM_FORMAT]);
const uint8_t *lire_liste_formats(const uint8_t *p, const uint8_t *fin, int *nb_formats,
                                  char formats[][TAILLE_MAX_NOM_FORMAT]);
int formats_contiennent(int nb_formats, const char formats[][TAILLE_MAX_NOM_FORMAT], const char *format);

#define TAILLE_MAX_LISTE_FORMATS (1 + MAX_FORMATS_PRESSE_PAPIERS * TAILLE_MAX_NOM_FORMAT)
#define TAILLE_MAX_ANNONCE_PRESSE_PAPIERS (4 + TAILLE_MAX_LISTE_FORMATS)
// Renvoie le nombre d'octets écrits, ou 0 si un nom est invalide ou le tampon trop petit
size_t ecrire_annonce_presse_papiers(const AnnoncePressePapiers *annonce, uint8_t *tampon, size_t taille);
int lire_annonce_presse_papiers(const uint8_t *tampon, size_t taille, AnnoncePressePapiers *annonce);
// Renvoie 1 si l'annonce contient ce format
int annonce_contient(const AnnoncePressePapiers *annonce, const char *format);

// MESSAGE_DEMANDE_PRESSE_PAPIERS : u32 numéro de l'annonce visée, u32 numéro de la demande, u8 longueur et nom du
// format
typedef struct {
    uint32_t numero_annonce;
    uint32_t numero;
    char format[TAILLE_MAX_NOM_FORMAT];
} DemandePressePapiers;

#define TAILLE_MAX_DEMANDE_PRESSE_PAPIERS (9 + TAILLE_MAX_NOM_FORMAT - 1)
size_t ecrire_demande_presse_papiers(const DemandePressePapiers *demande, uint8_t *tampon, size_t taille);
int lire_demande_presse_papiers(const uint8_t *tampon, size_t taille, DemandePressePapiers *demande);

// MESSAGE_CONTENU_PRESSE_PAPIERS, un morceau du contenu : u32 numéro de la demande, u8 état, u32 taille totale du
// contenu, u32 position du morceau dans le contenu, puis le morceau. Les morceaux partent dans l'ordre ; un contenu
// vide part en un morceau vide. CONTENU_INDISPONIBLE : un seul message, taille et position nulles, sans morceau.
typedef enum {
    CONTENU_FOURNI = 0,
    // L'annonce visée n'est plus la dernière, ou le contenu n'a pas pu être lu
    CONTENU_INDISPONIBLE = 1,
} EtatContenuPressePapiers;

typedef struct {
    uint32_t numero_demande;
    uint8_t etat;
    uint32_t taille_totale;
    uint32_t position;
    const uint8_t *morceau;  // dans le tampon lu
    uint32_t taille_morceau;
} MorceauPressePapiers;

#define TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS 13
// Écrit l'en-tête : le morceau le suit dans le même message
void ecrire_entete_contenu_presse_papiers(uint32_t numero_demande, uint8_t etat, uint32_t taille_totale,
                                          uint32_t position, uint8_t entete[TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS]);
// Vérifie aussi que le morceau tient dans le contenu, et que le contenu ne dépasse pas la taille maximale
int lire_contenu_presse_papiers(const uint8_t *tampon, size_t taille, MorceauPressePapiers *morceau);

// --- Fichiers et dossiers copiés

#define TAILLE_MAX_CHEMIN_FICHIER 1024  // octets UTF-8, zéro final compris
#define MAX_FICHIERS_PRESSE_PAPIERS 65536

// Chemin relatif à l'endroit où l'on colle, parties séparées par « / ». Un dossier précède ce qu'il contient.
typedef struct {
    char *chemin;
    uint8_t dossier;
    uint64_t taille;         // 0 pour un dossier
    int64_t date_ecriture;   // en microsecondes depuis le 1er janvier 1970, temps universel
    // Élément du premier niveau seulement : chemin complet chez le poste d'origine, sous la même forme que chemin
    // (« C/rep/x.txt », « serveur/partage/x.txt »), NULL s'il n'est pas connu
    char *chemin_source;
} FichierCopie;

// Contenu de FORMAT_FICHIERS : u32 nombre, puis pour chacun u16 longueur et chemin, u8 dossier, u64 taille,
// i64 date d'écriture, u16 longueur et chemin d'origine (longueur nulle sans lui)
size_t taille_liste_fichiers(const FichierCopie *fichiers, uint32_t nombre);
// Renvoie le nombre d'octets écrits, ou 0 si un chemin est refusé (chemin_relatif_valide) ou le tampon trop petit
size_t ecrire_liste_fichiers(const FichierCopie *fichiers, uint32_t nombre, uint8_t *tampon, size_t taille);
// *fichiers est à libérer par liberer_liste_fichiers. Chaque chemin est vérifié par chemin_relatif_valide.
int lire_liste_fichiers(const uint8_t *tampon, size_t taille, FichierCopie **fichiers, uint32_t *nombre);
void liberer_liste_fichiers(FichierCopie *fichiers, uint32_t nombre);

// Un chemin venu de l'autre poste ne doit rien désigner hors de l'endroit où l'on colle : parties non vides, ni « . »
// ni « .. », pas de « \ », de « : » ni de caractère de commande, pas de « / » au début ni à la fin
int chemin_relatif_valide(const char *chemin, size_t longueur);

// MESSAGE_DEMANDE_FICHIER_PRESSE_PAPIERS : u32 numéro de l'annonce, u32 numéro de la demande, u32 rang du fichier dans
// la liste, u64 position, u32 taille de la tranche. La réponse est un contenu (MESSAGE_CONTENU_PRESSE_PAPIERS), plus
// court que la tranche à la fin du fichier.
#define TAILLE_MAX_TRANCHE_FICHIER (4u * 1024u * 1024u)
typedef struct {
    uint32_t numero_annonce;
    uint32_t numero;
    uint32_t rang;
    uint64_t position;
    uint32_t taille;
} DemandeFichier;

#define TAILLE_DEMANDE_FICHIER 24
size_t ecrire_demande_fichier(const DemandeFichier *demande, uint8_t *tampon, size_t taille);
int lire_demande_fichier(const uint8_t *tampon, size_t taille, DemandeFichier *demande);

// --- Fichier modifié là où il a été copié ou glissé, renvoyé à son poste d'origine

// MESSAGE_FICHIER_MODIFIE : u32 numéro de l'annonce ou du glisser, u32 numéro de la tranche envoyée, u32 rang du fichier
// dans la liste, u64 taille et i64 date d'écriture de l'original que l'émetteur connaît, u64 nouvelle taille du fichier,
// i64 nouvelle date d'écriture, u64 position, puis les octets. L'original n'est remplacé que s'il est celui-là. Les tranches
// partent dans l'ordre, chacune après la réponse à la précédente ; un fichier vide part en une tranche vide.
#define TAILLE_MAX_TRANCHE_MODIFIEE (1024u * 1024u)
typedef struct {
    uint32_t numero_annonce;
    uint32_t numero;
    uint32_t rang;
    uint64_t taille_connue;
    int64_t date_connue;
    uint64_t taille_totale;
    int64_t date_ecriture;
    uint64_t position;
    const uint8_t *octets;  // dans le tampon lu
    uint32_t taille;
} TrancheModifiee;

#define TAILLE_ENTETE_TRANCHE_MODIFIEE 52
// Écrit l'en-tête : les octets le suivent dans le même message
void ecrire_entete_tranche_modifiee(const TrancheModifiee *tranche, uint8_t entete[TAILLE_ENTETE_TRANCHE_MODIFIEE]);
// Vérifie aussi que la tranche tient dans le fichier, et qu'elle n'est vide que pour un fichier vide
int lire_tranche_modifiee(const uint8_t *tampon, size_t taille, TrancheModifiee *tranche);

typedef enum {
    RENVOI_SUITE = 0,             // tranche écrite, la suivante est attendue
    RENVOI_FAIT = 1,              // tout est écrit, l'original est remplacé
    RENVOI_ORIGINAL_CHANGE = 2,   // modifié ou effacé chez lui depuis : pas touché
    RENVOI_IMPOSSIBLE = 3,        // fichier inconnu, écriture refusée, disque plein…
    RENVOI_LIAISON_COUPEE = 4,    // jamais envoyé : pas de réponse
    RENVOI_EXISTE_DEJA = 5,       // élément créé ou renommé : il y en a déjà un autre de ce nom, pas touché
    RENVOI_CONTENU_INCONNU = 6,   // dossier effacé : il reste, l'autre poste ne connaît pas tout ce qu'il contient
} EtatRenvoi;

// MESSAGE_REPONSE_RENVOI : u32 numéro de la tranche ou de la demande, u8 état, u32 rang du fichier dans la liste
#define TAILLE_REPONSE_RENVOI 9
void ecrire_reponse_renvoi(uint32_t numero, EtatRenvoi etat, uint32_t rang, uint8_t message[TAILLE_REPONSE_RENVOI]);
int lire_reponse_renvoi(const uint8_t *tampon, size_t taille, uint32_t *numero, EtatRenvoi *etat, uint32_t *rang);

// MESSAGE_ELEMENT_CREE : u32 numéro de l'annonce ou du glisser, u32 numéro de la demande,
// u32 rang dans la liste du dossier où l'élément a été créé, u8 dossier, puis son nom.
// Le poste d'origine l'ajoute à sa liste, et répond par son rang (MESSAGE_REPONSE_RENVOI).
// Un dossier y est créé tout de suite : RENVOI_FAIT.
// Un fichier attend son contenu, pour ne jamais se montrer incomplet : RENVOI_SUITE,
// puis il part comme un fichier modifié, de taille connue ORIGINAL_ABSENT.
#define TAILLE_MAX_NOM_ELEMENT 768  // octets UTF-8, zéro final compris
#define ORIGINAL_ABSENT UINT64_MAX
typedef struct {
    uint32_t numero_annonce;
    uint32_t numero;
    uint32_t rang_dossier;
    uint8_t dossier;
    char nom[TAILLE_MAX_NOM_ELEMENT];
} ElementCree;

#define TAILLE_MAX_ELEMENT_CREE (13 + TAILLE_MAX_NOM_ELEMENT)
// Renvoie le nombre d'octets écrits. Le nom doit être valide (chemin_relatif_valide, sans « / »).
size_t ecrire_element_cree(const ElementCree *element, uint8_t message[TAILLE_MAX_ELEMENT_CREE]);
int lire_element_cree(const uint8_t *tampon, size_t taille, ElementCree *element);

// MESSAGE_ELEMENT_DEPLACE : u32 numéro de l'annonce ou du glisser, u32 numéro de la demande, u32 rang de l'élément,
// u32 numéro et u32 rang du dossier où il va, puis son nom. Avec le rang MEME_DOSSIER, il est renommé là où il est.
// Son rang ne change pas. Réponse : MESSAGE_REPONSE_RENVOI.
#define MEME_DOSSIER UINT32_MAX
typedef struct {
    uint32_t numero_annonce;
    uint32_t numero;
    uint32_t rang;
    uint32_t numero_dossier, rang_dossier;
    char nom[TAILLE_MAX_NOM_ELEMENT];
} ElementDeplace;

#define TAILLE_MAX_ELEMENT_DEPLACE (20 + TAILLE_MAX_NOM_ELEMENT)
// Comme pour ecrire_element_cree
size_t ecrire_element_deplace(const ElementDeplace *element, uint8_t message[TAILLE_MAX_ELEMENT_DEPLACE]);
int lire_element_deplace(const uint8_t *tampon, size_t taille, ElementDeplace *element);

// MESSAGE_ELEMENT_EFFACE : u32 numéro de l'annonce ou du glisser, u32 numéro de la demande, u32 rang de l'élément,
// u64 taille et i64 date d'écriture de l'original que l'émetteur connaît, sans objet pour un dossier.
// Le poste d'origine le met à la corbeille. Réponse : MESSAGE_REPONSE_RENVOI.
typedef struct {
    uint32_t numero_annonce;
    uint32_t numero;
    uint32_t rang;
    uint64_t taille_connue;
    int64_t date_connue;
} ElementEfface;

#define TAILLE_ELEMENT_EFFACE 28
void ecrire_element_efface(const ElementEfface *element, uint8_t message[TAILLE_ELEMENT_EFFACE]);
int lire_element_efface(const uint8_t *tampon, size_t taille, ElementEfface *element);

// MESSAGE_ORIGINAL_CHANGE : u32 numéro de l'annonce ou du glisser, u32 rang du fichier dans la liste, u64 taille, i64 date
// d'écriture. Peut répéter ce que le destinataire sait déjà.
typedef struct {
    uint32_t numero_annonce;
    uint32_t rang;
    uint64_t taille;
    int64_t date_ecriture;
} VersionOriginal;

#define TAILLE_VERSION_ORIGINAL 24
void ecrire_version_original(const VersionOriginal *version, uint8_t message[TAILLE_VERSION_ORIGINAL]);
int lire_version_original(const uint8_t *tampon, size_t taille, VersionOriginal *version);

// MESSAGE_ORIGINAL_TENU : u32 numéro de l'annonce ou du glisser, u32 rang du fichier dans la liste, u32 ce que le programme
// qui l'a ouvert interdit aux autres. 0 : plus rien, l'original est à rendre.
enum {
    INTERDIT_ECRIRE = 1,
    INTERDIT_EFFACER = 2,  // ou remplacer
};
typedef struct {
    uint32_t numero_annonce;
    uint32_t rang;
    uint32_t interdits;
} TenueOriginal;

#define TAILLE_TENUE_ORIGINAL 12
void ecrire_tenue_original(const TenueOriginal *tenue, uint8_t message[TAILLE_TENUE_ORIGINAL]);
int lire_tenue_original(const uint8_t *tampon, size_t taille, TenueOriginal *tenue);

// --- Reconstitution d'un contenu, morceau par morceau

typedef struct {
    uint32_t numero_demande;
    uint8_t *donnees;  // alloué au premier morceau
    uint32_t taille_totale, recu;
} ContenuEnCours;

typedef enum {
    MORCEAU_REFUSE = -1,  // hors d'ordre, ou d'une autre taille totale : le contenu est abandonné
    MORCEAU_ATTENDU = 0,  // il en manque encore
    MORCEAU_DERNIER = 1,  // contenu complet
} SuiteMorceau;

// Ajoute un morceau CONTENU_FOURNI de la demande ; le contenu part à zéro, avec le numéro de la demande.
// En cas de refus ou de mémoire insuffisante, le contenu est libéré.
SuiteMorceau ajouter_morceau(ContenuEnCours *contenu, const MorceauPressePapiers *morceau);
void liberer_contenu(ContenuEnCours *contenu);

#endif
