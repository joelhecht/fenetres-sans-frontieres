// Fichiers de ce poste que l'autre a lus ou modifiés : leur date et leur taille sont regardées chaque seconde, pour le
// prévenir quand un programme d'ici les change.
#ifndef SUIVI_ORIGINAUX_H
#define SUIVI_ORIGINAUX_H

#include <windows.h>

#include <stdint.h>

// L'original a changé, et ne bouge plus depuis une seconde. Appelée par le fil du suivi.
typedef void (*OriginalModifie)(uint32_t numero_annonce, uint32_t rang);

void preparer_suivi_originaux(OriginalModifie prevenir);
// Suit ce fichier, dont l'autre poste connaît la version donnée ; déjà suivi, retient cette version. Au-delà de
// MAX_ORIGINAUX_SUIVIS, le plus ancien n'est plus suivi.
#define MAX_ORIGINAUX_SUIVIS 1024
void suivre_original(uint32_t numero_annonce, uint32_t rang, const WCHAR *chemin, uint64_t taille, int64_t date_ecriture);
// Renommé ou déplacé ici pour l'autre poste : il est suivi là où il est, et ce qu'il contient aussi
void deplacer_suivis(const WCHAR *ancien, const WCHAR *nouveau);
// Liaison rétablie : un avis a pu se perdre, tous sont redonnés
void redire_originaux(void);
void arreter_suivi_originaux(void);

#endif
