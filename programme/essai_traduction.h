// Traductions à l'essai : fichiers qu'un traducteur dépose dans Documents\Fenêtres sans frontières\i18n, et qu'il voit dans
// le logiciel sans rien compiler. Réservé à l'icône et au tableau de bord : tout programme peut modifier ce dossier, un
// programme aux droits élevés ne doit donc pas le lire.
#ifndef ESSAI_TRADUCTION_H
#define ESSAI_TRADUCTION_H

#include "controle_langue.h"

#define MAX_ESSAIS 10
#define TAILLE_MAX_ESSAI (256 * 1024)  // octets ; fr.txt en fait 30 000

// À appeler au lancement, avant de lire un texte. Sans effet dans un programme lancé avec les droits d'administrateur.
void admettre_les_essais(void);
// Fichiers du dossier, avec leur nom de langue. Leur code commence par MARQUE_ESSAI : choisir_langue le prend tel quel.
int lister_essais(LangueOfferte essais[MAX_ESSAIS]);
// code : avec ou sans sa marque. NULL si le fichier n'existe pas.
const ControleLangue *controle_de_l_essai(const WCHAR *code);
void ouvrir_dossier_des_essais(HWND proprietaire);

// --- Pour qui commence une traduction

int essais_admis(void);
// Code possible pour un fichier : « pl », « pt-br ». La langue peut être inconnue de Windows.
int est_un_code(const WCHAR *code);
// Ni incluse, ni à l'essai
int est_nouvelle(const WCHAR *code);
// Langues nouvelles les plus attendues, dans l'ordre de leur nom
#define MAX_A_AJOUTER 30
int lister_langues_a_ajouter(LangueOfferte langues[MAX_A_AJOUTER]);
// Crée le fichier s'il n'existe pas : copie de la langue incluse sous ce code,
// sinon de sa langue générale (« pt » pour « pt-br ») ou de l'anglais, sous ce nom de langue,
// avec la marque « à faire » devant chaque texte.
// Un fichier déjà là n'est jamais modifié. Renvoie 0 s'il n'y a pas de fichier à la fin.
int preparer_essai(const WCHAR *code, const WCHAR *nom_langue);
// Dans le Bloc-notes
int ouvrir_essai(HWND proprietaire, const WCHAR *code);

// Pour les essais du programme : ce dossier, quels que soient les droits
void fixer_dossier_des_essais(const WCHAR *dossier);

#endif
