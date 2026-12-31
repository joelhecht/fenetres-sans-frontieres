// Logiciels qui partagent aussi la souris et le clavier entre des postes (Mouse Without Borders, Synergy, Barrier…) :
// en marche avec le partage, ils se disputent avec lui la souris, le clavier et le presse-papiers.
#ifndef LOGICIELS_SEMBLABLES_H
#define LOGICIELS_SEMBLABLES_H

#include <windows.h>

#include <stddef.h>
#include <stdint.h>

// Un logiciel par bit
typedef uint32_t LogicielsSemblables;

// Logiciel auquel appartient ce programme (nom du fichier, sans chemin), 0 si aucun. Les services et les fenêtres de
// réglage qui restent en marche sans rien partager ne comptent pas.
LogicielsSemblables reconnaitre_logiciel(const WCHAR *programme);

// Logiciels en marche dans la session de l'appelant. Renvoie 0 si la liste des processus est illisible.
int chercher_logiciels_semblables(LogicielsSemblables *trouves);

// Durée sans le voir après laquelle un logiciel est de nouveau à signaler : il a pu se relancer de lui-même entre-temps
#define ABSENCE_LOGICIEL_MS 60000
// Logiciels de presents pas encore signalés, ou revenus après une vraie absence. vus : 32 cases, à 0 au départ.
LogicielsSemblables logiciels_a_signaler(LogicielsSemblables presents, ULONGLONG maintenant, ULONGLONG vus[32]);

// « Synergy, Barrier et Mouse Without Borders »
void nommer_logiciels(LogicielsSemblables logiciels, WCHAR *texte, size_t taille);
// Texte de la notification, puis explication détaillée : pourquoi ils gênent, et que faire
#define TAILLE_AVIS_LOGICIELS 256
#define TAILLE_CONSEIL_LOGICIELS 1536
void texte_avis_logiciels(LogicielsSemblables logiciels, WCHAR *texte, size_t taille);
void texte_conseil_logiciels(LogicielsSemblables logiciels, WCHAR *texte, size_t taille);

#endif
