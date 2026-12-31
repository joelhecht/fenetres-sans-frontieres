// Fichiers et dossiers copiés sur ce poste (CF_HDROP de l'explorateur) : leur liste à envoyer à l'autre poste, avec
// le contenu des dossiers, et la lecture de leur contenu, tranche par tranche.
#ifndef FICHIERS_SOURCE_H
#define FICHIERS_SOURCE_H

#include <windows.h>

#include <stdint.h>

#include "dossiers_refuses.h"
#include "presse_papiers.h"

typedef struct {
    FichierCopie *fichiers;
    WCHAR **chemins;  // chemin complet de chacun, sur ce poste
    uint32_t nombre;
    uint32_t nombre_donnes;  // ceux de la liste envoyée ; les suivants ont été créés par l'autre poste
    // Dernier fichier ouvert : les tranches d'un même fichier se suivent
    HANDLE ouvert;
    uint32_t rang_ouvert;
} FichiersSource;

// Lit un bloc CF_HDROP (DROPFILES) et parcourt les dossiers. Les points de montage et liens de dossiers ne sont pas
// suivis (ils pourraient boucler). Un dossier refusé (dossiers_refuses.h) est sauté, sans être parcouru.
// Renvoie 0 si le bloc est mal formé, au-delà de MAX_FICHIERS_PRESSE_PAPIERS, ou si tout est refusé.
int lister_fichiers_source(const uint8_t *bloc, size_t taille, FichiersSource *source);
// Fonction appelée quand une liste perd des éléments, une fois par liste : chemin complet (UTF-8) du premier
typedef void (*AvisNonDonne)(const char *chemin, RefusDeDon refus);
void annoncer_non_donnes(AvisNonDonne avertir);
void liberer_fichiers_source(FichiersSource *source);
// Place de ce chemin complet dans la liste ; renvoie 0 s'il n'y est pas
int rang_du_chemin(const FichiersSource *source, const WCHAR *complet, uint32_t *rang);
// Ajoute un élément que l'autre poste a créé dans le dossier de ce rang ; déjà connu sous ce chemin, il garde son rang.
// Renvoie 0 si la liste est pleine, si le chemin est trop long ou si la mémoire manque.
int ajouter_a_la_source(FichiersSource *source, uint32_t rang_dossier, const WCHAR *complet, const char *nom, int dossier,
                        uint32_t *rang);

// Chemin complet d'un élément de ce dossier, d'après le nom (UTF-8) donné par l'autre poste. Renvoie 0 s'il est trop
// long, ou si Windows l'entendrait autrement : nom de périphérique, point ou espace final.
int chemin_enfant(const WCHAR *dossier, const char *nom, WCHAR complet[MAX_PATH]);
// Ce chemin est-il celui du dossier, ou celui d'un élément qu'il contient ?
int est_dans_le_dossier(const WCHAR *chemin, const WCHAR *dossier);
// Remplace *chemin (alloué) s'il est ancien, ou dans ancien, qui se trouve maintenant à nouveau
void deplacer_chemin(WCHAR **chemin, const WCHAR *ancien, const WCHAR *nouveau);
void deplacer_dans_la_liste(FichiersSource *source, const WCHAR *ancien, const WCHAR *nouveau);

// Le fichier a-t-il encore la taille et la date de la liste ?
int source_inchangee(const FichiersSource *source, uint32_t rang);
// La liste prend la taille et la date actuelles du fichier. Renvoie 0 s'il est introuvable.
int relire_source(FichiersSource *source, uint32_t rang);
// Taille et date d'écriture (comme FichierCopie) d'un fichier de ce poste ; renvoie 0 s'il est introuvable
int lire_taille_et_date(const WCHAR *chemin, uint64_t *taille, int64_t *date_ecriture);
// Referme le fichier ouvert par lire_tranche_source : tant qu'il l'est, aucun programme ne peut le remplacer
void fermer_source(FichiersSource *source);
// Lit une tranche ; renvoie le nombre d'octets lus (moins à la fin du fichier), -1 en cas d'échec
int64_t lire_tranche_source(FichiersSource *source, uint32_t rang, uint64_t position, uint8_t *tampon,
                            uint32_t taille);

#endif
