// Clés et réglages gardés sur le poste : hasard du système, identité du poste, postes appairés et réglages, rangés
// soit dans un dossier propre au compte Windows (%LOCALAPPDATA%\PartageFenetres), soit dans celui de la machine
// (%ProgramData%\PartageFenetres), pour le service système.
// La clé privée d'identité est protégée par Windows (DPAPI) : au nom du compte, seul le même compte sur le même poste
// peut la relire ; au nom de la machine, tout programme du poste le pourrait, c'est donc le dossier qui la protège :
// il est réservé au compte SYSTEM et aux administrateurs.
#ifndef CLES_WINDOWS_H
#define CLES_WINDOWS_H

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

#include "chiffrement.h"
#include "postes_appaires.h"
#include "reglages.h"

// Renvoie 0 si le système n'a pas pu fournir de hasard
int tirer_hasard(uint8_t *sortie, size_t taille);

typedef struct {
    WCHAR dossier[MAX_PATH];
    int machine;  // rangement de la machine (dossier réservé, DPAPI au nom de la machine)
} Rangement;

// %LOCALAPPDATA%\PartageFenetres ou %ProgramData%\PartageFenetres, sans le créer
int rangement_utilisateur(Rangement *rangement);
int rangement_machine(Rangement *rangement);

// Fichiers qu'une autre version du programme pourrait réécrire sous une forme différente : identité, listes et réglages
#define NB_FICHIERS_DU_RANGEMENT 4
extern const WCHAR *const FICHIERS_DU_RANGEMENT[NB_FICHIERS_DU_RANGEMENT];

typedef enum {
    RANGEMENT_PRET,
    // Dossier de la machine modifiable par d'autres que SYSTEM et les administrateurs : créé à l'avance par un autre
    // compte, il aurait pu recevoir une fausse liste de postes appairés. Il est laissé tel quel.
    RANGEMENT_DOUTEUX,
    RANGEMENT_ECHEC,  // dossier impossible à créer ou à examiner (droits insuffisants, par exemple)
} EtatRangement;

// Crée le dossier s'il manque ; pour la machine, avec ses droits réservés, puis les vérifie. À appeler avant de lire
// quoi que ce soit dans le dossier.
// Un simple droit de lecture ajouté, par l'Explorateur par exemple, est retiré : il n'a rien pu changer au dossier.
EtatRangement preparer_rangement(const Rangement *rangement);
// Vrai si ce programme vient de retirer un droit de lecture : à noter au journal, ouvert après
int droit_de_lecture_retire(void);

typedef enum {
    IDENTITE_CHARGEE,
    IDENTITE_CREEE,
    // Le fichier existe mais ne se relit pas (autre compte, profil copié d'un autre poste, fichier abîmé) : il est
    // laissé tel quel, l'appelant décide s'il faut en créer une autre
    IDENTITE_ILLISIBLE,
    IDENTITE_ECHEC,  // dossier ou fichier impossible à créer, ou pas de hasard
} EtatIdentite;

// Relit l'identité du poste, ou la crée au premier lancement. Le dossier est créé s'il manque.
EtatIdentite charger_ou_creer_identite(const Rangement *rangement, IdentitePoste *identite);
// Remplace l'identité par une nouvelle : les autres postes devront refaire l'appairage
EtatIdentite recreer_identite(const Rangement *rangement, IdentitePoste *identite);

// Un fichier absent donne une liste vide. Renvoie 0 si le fichier est illisible ou mal formé : *ligne_fautive
// reçoit alors le numéro de la ligne en cause, ou 0.
int charger_postes_appaires(const Rangement *rangement, PostesAppaires *liste, int *ligne_fautive);
int enregistrer_postes_appaires(const Rangement *rangement, const PostesAppaires *liste);
// postes_refuses.txt, même format : postes refusés par « Bloquer… si je refuse », refusés ensuite sans question
int charger_postes_refuses(const Rangement *rangement, PostesAppaires *liste, int *ligne_fautive);
int enregistrer_postes_refuses(const Rangement *rangement, const PostesAppaires *liste);

// reglages.txt. Un fichier absent donne des réglages vides. Renvoie 0 si le fichier est illisible ou mal formé :
// *ligne_fautive reçoit alors le numéro de la ligne en cause, ou 0.
int charger_reglages(const Rangement *rangement, Reglages *reglages, int *ligne_fautive);
int enregistrer_reglages(const Rangement *rangement, const Reglages *reglages);

// Donnée de taille fixe dans un fichier du rangement. lire_donnee renvoie 0 si le fichier manque ou a une autre taille.
int lire_donnee(const Rangement *rangement, const WCHAR *nom, void *donnee, size_t taille);
int enregistrer_donnee(const Rangement *rangement, const WCHAR *nom, const void *donnee, size_t taille);

// Copies des listes et des réglages de la machine, dans son sous-dossier « visible » : lisibles sans droits d'administrateur
// par qui a une session ouverte sur le poste, pour le panneau. Jamais l'identité. Refaites à chaque enregistrement
// et au lancement du partage.
void publier_copies(const Rangement *rangement);
void dossier_des_copies(const Rangement *rangement, Rangement *copies);
// Celles de la machine ; à défaut de copies, le dossier réservé, pour un programme élevé. Lecture seulement.
int rangement_des_copies(Rangement *copies);

// AAAA-MM-JJ, date locale
void date_du_jour(char date[TAILLE_DATE]);

#endif
