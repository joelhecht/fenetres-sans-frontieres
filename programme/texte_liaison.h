// Textes qui décrivent la liaison à l'utilisateur, d'après l'état publié par le partage (etat_liaison.h) : infobulle,
// titre et notifications de l'icône, panneau.
#ifndef TEXTE_LIAISON_H
#define TEXTE_LIAISON_H

#include <windows.h>

#include <stddef.h>

#include "etat_liaison.h"
#include "textes.h"

// Nom de l'autre poste, ou « un autre ordinateur » s'il n'est pas connu
void lire_nom_de_l_autre(const EtatLiaison *etat, WCHAR nom[TAILLE_AUTRE_POSTE]);

// Une ligne courte ; vide pour un état inconnu
void decrire_liaison(const EtatLiaison *etat, WCHAR *texte, size_t taille);

// Pour LIAISON_VERSIONS_DIFFERENTES : lequel des deux postes a la version la plus ancienne, et que faire
#define TAILLE_TEXTE_VERSIONS TAILLE_TEXTE_MONTRE
void expliquer_versions_differentes(const EtatLiaison *etat, WCHAR *texte, size_t taille);

// Pour LIAISON_ATTENDU_ABSENT et LIAISON_ATTENDU_OCCUPE : texte de la notification
void expliquer_attendu(const EtatLiaison *etat, WCHAR *texte, size_t taille);

// Mise à jour proposée à ce poste, sans laquelle il ne peut pas se lier à l'autre
void decrire_proposition(const EtatLiaison *etat, WCHAR *texte, size_t taille);
// Ce qu'a donné la dernière mise à jour de ce poste
void decrire_resultat(const ResultatMiseAJour *resultat, WCHAR *texte, size_t taille);

// Version du programme du poste nom (UTF-8). Renvoie 0 si etat ne porte pas sur lui, ne la connaît pas, ou si les deux
// protocoles diffèrent.
int lire_version_de(const EtatLiaison *etat, const char *nom, char numero[TAILLE_NUMERO_VERSION]);
// Pour la ligne de commande : complète l'état montré du poste nom (UTF-8) par la version de son programme,
// si etat porte sur lui et la connaît
void ajouter_version(const EtatLiaison *etat, const char *nom, char *texte, size_t taille);

#endif
