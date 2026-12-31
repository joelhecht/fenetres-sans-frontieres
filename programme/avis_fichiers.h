// Avertissements de l'icône sur les fichiers de l'autre poste ouverts ici (fichiers_demande.h) : ce qui n'a pas pu lui être
// renvoyé, et ce qui reste ici une fois la session finie.
#ifndef AVIS_FICHIERS_H
#define AVIS_FICHIERS_H

#include <windows.h>

#include <stddef.h>

#include "etat_liaison.h"

// Fichiers modifiés ou ajoutés dans les dossiers des autres postes (%USERPROFILE%\partage\NOM_DU_POSTE) ; ceux du partage
// restés intacts ne comptent pas, ni les autres dossiers de l'utilisateur. dossier reçoit le premier qui en contient.
int compter_fichiers_laisses(WCHAR dossier[MAX_PATH]);

// Textes des notifications. nouveaux : fichiers pas renvoyés depuis le dernier avis, dont le dernier est dans etat.
void texte_non_renvoye(const EtatLiaison *etat, uint32_t nouveaux, WCHAR *texte, size_t taille);
void texte_laisses(int nombre, const WCHAR *dossier, WCHAR *texte, size_t taille);

#endif
