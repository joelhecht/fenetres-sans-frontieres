// Petite fenêtre à deux champs, dans le style du panneau (dessin_panneau.h) :
// « Ajouter un ordinateur », un nom ou une adresse et un port facultatif ; « Ajouter une langue », son nom et son code.
#ifndef SAISIE_POSTE_H
#define SAISIE_POSTE_H

#include <windows.h>

#include "dessin_panneau.h"
#include "reglages.h"
#include "textes.h"

// Le champ du nom a l'identifiant 200, celui du port ou du code 205, « Ajouter à la liste » 201,
// « Se connecter » ou « Créer le fichier » 207 (pour les essais)
#define CLASSE_SAISIE_POSTE L"PartageFenetresAjout"

typedef enum { SAISIE_ANNULEE, SAISIE_PRINCIPALE, SAISIE_AJOUTER } IssueSaisie;

// SAISIE_PRINCIPALE : se connecter. relie : poste relié en ce moment, NULL sinon.
// texte : UTF-8, sans danger dans une ligne de commande, suivi du port s'il
// est donné (composer_saisie).
IssueSaisie demander_poste(HWND parent, ThemePanneau theme, const WCHAR *relie, char texte[TAILLE_MAX_ADRESSE]);

// Code en minuscules, d'une langue ni incluse ni à l'essai. Renvoie 0 si l'utilisateur renonce.
#define TAILLE_NOM_LANGUE 41
int demander_langue(HWND parent, ThemePanneau theme, WCHAR nom[TAILLE_NOM_LANGUE], WCHAR code[TAILLE_CODE_LANGUE]);

#endif
