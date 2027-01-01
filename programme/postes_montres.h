// Postes et liaison tels que les montre la page Ordinateurs du panneau : textes et actions possibles, sans fenêtre ni réseau.
#ifndef POSTES_MONTRES_H
#define POSTES_MONTRES_H

#include "presents.h"

#include <windows.h>

#include "cles_windows.h"
#include "diagnostic_poste.h"
#include "etat_liaison.h"
#include "textes.h"

typedef enum {
    POSTE_DE_CONFIANCE,
    POSTE_REFUSE,
    POSTE_VU,      // sur le réseau, ni de confiance ni refusé
    POSTE_AJOUTE,  // par son nom ou son adresse, pas encore joint
} GenreMontre;

typedef struct {
    GenreMontre genre;
    int suspendu;
    int relie;        // à ce poste
    int connectable;  // « Se connecter » a un sens
    char nom[TAILLE_MAX_ADRESSE];  // avec son port s'il a été ajouté avec lui : SALON:47900
    WCHAR titre[96], detail[TAILLE_TEXTE_MONTRE];
} PosteMontre;

#define MAX_POSTES_MONTRES (2 * MAX_POSTES_APPAIRES + MAX_PRESENTS + MAX_CANDIDATS)

typedef struct {
    int nombre;
    PosteMontre postes[MAX_POSTES_MONTRES];  // par genre, dans l'ordre de GenreMontre
    // Ce poste : ce qu'il faut donner à celui qui ne le trouve pas
    WCHAR titre_ici[TAILLE_TEXTE_MONTRE], detail_ici[TAILLE_TEXTE_MONTRE];
} PostesMontres;

typedef struct {
    PostesAppaires confiance, refuses;
    Reglages reglages;
    Presents presents;
    int recherche_finie;  // les postes présents ont eu le temps de répondre
    int etat_lu;
    EtatLiaison etat;  // vaut quelque chose si etat_lu
    char ce_poste[TAILLE_MAX_NOM_POSTE];
    char adresses_ici[64];  // vide si elles ne sont pas connues
} SourcesPostes;

// Listes et réglages, d'après les copies lisibles sans droits d'administrateur. Renvoie 0 si elles manquent.
int lire_listes_montrees(SourcesPostes *sources);
void composer_postes(const SourcesPostes *sources, PostesMontres *montres);
// Mêmes postes avec les mêmes actions, dans le même ordre : seuls des textes ont pu changer
int memes_postes_montres(const PostesMontres *a, const PostesMontres *b);

typedef enum { SERVICE_SANS_ACTION, SERVICE_A_SUSPENDRE, SERVICE_A_REPRENDRE } ActionService;

typedef struct {
    Verdict verdict;
    ActionService action;
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_TEXTE_MONTRE];
} LiaisonMontree;

// etat : NULL si le partage ne répond pas ; service : SERVICE_RUNNING…, SERVICE_DOSSIER_DOUTEUX, ou 0 s'il n'est pas installé
void composer_liaison(const EtatLiaison *etat, DWORD service, LiaisonMontree *montree);

typedef enum { SAISIE_BONNE, SAISIE_NOM_REFUSE, SAISIE_PORT_REFUSE } VerdictSaisie;

// Nom ou adresse, et port facultatif, saisis pour ajouter un poste : texte reçoit SALON ou SALON:47900. Les espaces autour
// sont retirés ; un port écrit à la suite du nom convient aussi.
VerdictSaisie composer_saisie(const WCHAR *nom, const WCHAR *port, char texte[TAILLE_MAX_ADRESSE]);

// Un nom reçu du réseau finit dans la ligne de commande d'un programme élevé : rien qui puisse en sortir
int nom_sans_danger(const char *nom);

#endif
