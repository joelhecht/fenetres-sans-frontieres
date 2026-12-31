// Textes montrés à l'utilisateur, demandés par leur nom : ils viennent des fichiers d'i18n/, un par langue.
// tests/test_textes.c vérifie que chaque nom demandé existe, et que ses repères sont ceux que le code remplit.
#ifndef TEXTES_H
#define TEXTES_H

#include <windows.h>

#include <stddef.h>

#include "nom_produit.h"

// Zone qui reçoit un texte montré, repères remplis : un texte a 300 caractères au plus (controle_langue.c)
#define TAILLE_TEXTE_MONTRE 400

// Valeur d'un repère : pour {computer}, repere vaut "computer". Une seule des trois dernières est donnée.
typedef struct {
    const char *repere;
    const WCHAR *texte;
    const char *utf8;
    unsigned nombre;
} ValeurRepere;

// Texte de ce nom dans la langue en cours, sinon dans sa langue générale (« fr » pour « fr-ca »), sinon en anglais ;
// « ? » si le nom est inconnu.
// Il reste valable jusqu'à la fin du programme, même si la langue change.
const WCHAR *lire_texte(const char *nom);

// composer_texte(sortie, taille, "status.lost", { "computer", autre }, { "version", .utf8 = numero });
// Coupe ce qui dépasse. Une valeur n'est jamais relue : ses accolades restent telles quelles.
#define composer_texte(sortie, taille, nom, ...) \
    remplir_reperes(sortie, taille, lire_texte(nom), (const ValeurRepere[]){ __VA_ARGS__, { NULL } })
void remplir_reperes(WCHAR *sortie, size_t taille, const WCHAR *modele, const ValeurRepere *valeurs);

// --- Choix de la langue : celle que l'utilisateur a choisie,
// sinon la première des langues de Windows qui existe ici, sinon l'anglais

// Sous HKEY_CURRENT_USER : le choix se fait sans droits d'administrateur. Valeur absente : la langue de Windows.
#define CLE_LANGUE L"Software\\" NOM_PRODUIT
#define VALEUR_LANGUE L"Langue"
#define TAILLE_CODE_LANGUE 8
#define MAX_LANGUES 40

typedef struct {
    WCHAR code[TAILLE_CODE_LANGUE];  // « fr »
    const WCHAR *nom;                // « Français »
} LangueOfferte;

// Langues incluses dans le programme, dans l'ordre de leur nom. Renvoie leur nombre.
int lister_langues(LangueOfferte langues[MAX_LANGUES]);
// Pour qsort : LangueOfferte dans l'ordre de leur nom
int comparer_noms(const void *a, const void *b);
// Langue des textes montrés ; MARQUE_ESSAI devant celui d'une traduction à l'essai
void code_en_cours(WCHAR code[TAILLE_CODE_LANGUE]);
// Renvoie 0, et un code vide, si l'utilisateur suit la langue de Windows
int langue_choisie(WCHAR code[TAILLE_CODE_LANGUE]);
// NULL : celle de Windows. Le choix est retenu, et vaut aussitôt. Renvoie 0 s'il ne peut pas être retenu.
int choisir_langue(const WCHAR *code);
// Le choix a pu être fait par un autre programme (tableau de bord). Renvoie 1 si la langue change.
int relire_langue(void);
// Pour les essais : cette langue, quel que soit le choix
void fixer_langue(const WCHAR *code);

// Date courte et heure, à la façon de la langue en cours.
// Si Windows est réglé dans cette langue, la forme choisie dans ses réglages sert :
// un Américain et un Britannique lisent tous deux l'anglais, mais pas « 05/12/2026 » de même.
#define TAILLE_DATE_MONTREE 40
void ecrire_date(const SYSTEMTIME *date, WCHAR texte[TAILLE_DATE_MONTREE]);
void ecrire_heure(unsigned heure, unsigned minute, WCHAR texte[TAILLE_DATE_MONTREE]);

// --- Fichiers de langue

// Au début d'un texte, dans le fichier : pas encore traduit, ou pas relu. Il est montré quand même, sans cette marque.
#define MARQUE_A_FAIRE "??"

typedef struct {
    char *nom;
    WCHAR *texte;
    int ligne;
    int a_faire;
} TexteNomme;

#define MAX_LIGNES_FAUTIVES 20
typedef struct {
    TexteNomme *textes;
    int nombre;
    int fautives[MAX_LIGNES_FAUTIVES];  // les premières lignes qui ne sont pas de la forme « nom = texte »
    int nb_fautives;                    // de toutes ces lignes
} Langue;

// Lit le contenu d'un fichier de langue, en UTF-8. Une ligne fautive est sautée. Renvoie 0 si la mémoire manque.
int lire_langue(const char *contenu, size_t taille, Langue *langue);
void liberer_langue(Langue *langue);
// Pour « fr-ca », le code « fr ». Renvoie 0 si ce code n'est pas celui d'une variante.
int code_general(const WCHAR *code, WCHAR general[TAILLE_CODE_LANGUE]);
// Le fichier inclus dans le programme sous ce code, tel quel et sans zéro à la fin ; NULL s'il n'existe pas
const char *contenu_inclus(const WCHAR *code, size_t *taille);
// L'anglais inclus dans le programme : ses noms et ses repères servent de modèle
const Langue *langue_de_reference(void);

// --- Traductions à l'essai (essai_traduction.h). Elles ne sont lues que dans un programme qui le demande.

typedef struct LangueLue {
    WCHAR code[TAILLE_CODE_LANGUE];
    Langue textes;
    volatile LONG lue;
    struct LangueLue *generale;  // « fr » pour « fr-ca », NULL s'il n'y en a pas
} LangueLue;

// Devant le code d'une langue choisie : celle du dossier d'essai.
// Un programme qui ne lit pas ce dossier prend, sous le même code, la langue incluse si elle existe.
#define MARQUE_ESSAI L'*'
// lire : renvoie NULL si le fichier n'existe pas.
// Elle est appelée à chaque relecture du choix, et ne doit pas demander de texte.
void lire_les_essais_avec(LangueLue *(*lire)(const WCHAR *code, const Langue *reference));

#endif
