// Diagnostic de ce poste, montré par le panneau : une ligne par partie vérifiée, et ce qu'il faut faire si elle est en défaut.
// La rédaction (diagnostic_poste.c) est séparée du relevé (releve_diagnostic.c), pour être testée.
#ifndef DIAGNOSTIC_POSTE_H
#define DIAGNOSTIC_POSTE_H

#include <windows.h>

#include <stddef.h>

#include "diagnostic.h"
#include "etat_liaison.h"
#include "logiciels_semblables.h"
#include "paquet_signe.h"
#include "textes.h"

typedef enum {
    LECTURE_FAITE,
    LECTURE_ABSENT,     // pas de tube : le partage n'est pas là
    LECTURE_MUETTE,     // tube ouvert, pas de réponse dans le délai
    LECTURE_ILLISIBLE,  // réponse d'une autre version
} IssueLecture;

// Valeur ajoutée à celles de Windows : d'autres comptes peuvent modifier le dossier du partage, qui refuse de démarrer
#define SERVICE_DOSSIER_DOUTEUX 0x100

typedef struct {
    DWORD service;  // SERVICE_RUNNING…, 0 si le service n'est pas installé
    IssueLecture lecture;
    DiagnosticPartage partage;  // si lecture vaut LECTURE_FAITE
    int liaison_lue;
    EtatLiaison liaison;
    LogicielsSemblables logiciels;
    VersionSysteme windows;  // 0 si elle est illisible
} ReleveDiagnostic;

typedef enum {
    VERIFICATION_BONNE,
    VERIFICATION_SANS_OBJET,  // pas vérifiable en ce moment, sans que ce soit un défaut
    VERIFICATION_A_REGARDER,
    VERIFICATION_EN_DEFAUT,
} Verdict;

typedef struct {
    Verdict verdict;
    const WCHAR *partie;
    WCHAR constat[TAILLE_TEXTE_MONTRE];
    WCHAR conseil[TAILLE_TEXTE_MONTRE];  // vide s'il n'y a rien à faire
    int reactivable;     // le panneau y met le bouton « Réactiver »
} LigneDiagnostic;

enum { DIAG_SERVICE, DIAG_PARTAGE, DIAG_REJOUEUR, DIAG_CIBLES, DIAG_ECRANS, DIAG_BARRES, DIAG_LIAISON, DIAG_VERSIONS, DIAG_LOGICIELS,
       DIAG_WINDOWS, NB_LIGNES_DIAGNOSTIC };

void composer_diagnostic(const ReleveDiagnostic *releve, LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC]);
// « Tout est en ordre », « Points à vérifier : 1 »… Renvoie le verdict le plus grave.
Verdict resumer_diagnostic(const LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC], WCHAR *texte, size_t taille);
#define TAILLE_TEXTE_DIAGNOSTIC 8192
void ecrire_diagnostic(const LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC], WCHAR *texte, size_t taille);

// Relevé dans un fil : un partage figé le fait durer DELAI_DIAGNOSTIC_MS, et une fenêtre doit pouvoir être fermée sans
// l'attendre.
typedef struct VerificationDiagnostic VerificationDiagnostic;
VerificationDiagnostic *lancer_verification(void);  // NULL si elle ne peut pas être lancée
const ReleveDiagnostic *releve_de_la_verification(VerificationDiagnostic *v);  // NULL tant qu'elle n'est pas finie
void quitter_verification(VerificationDiagnostic *v);                          // finie ou non
// Avec le poste, la version et l'heure. Renvoie 0 si le presse-papiers est occupé.
int copier_diagnostic(HWND proprietaire, const WCHAR *resume, const WCHAR *texte);

// Pour les essais : le même texte, écrit dans ce fichier. Renvoie le verdict le plus grave, ou -1.
int ecrire_diagnostic_dans(const WCHAR *fichier);

#endif
