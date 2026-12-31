// Programmes installés sur ce poste et leur service, vus par l'installation (service.c) et par le paquet de mise à jour
// (paquet_echange.c). Demande les droits d'administrateur.
#ifndef PROGRAMMES_INSTALLES_H
#define PROGRAMMES_INSTALLES_H

#include <windows.h>

#define NOM_PROGRAMME_PARTAGE L"partage.exe"

// %ProgramFiles%\PartageFenetres, et partage.exe dedans, présents ou non
int programme_installe(WCHAR dossier[MAX_PATH], WCHAR programme[MAX_PATH]);
int chemin_icone(const WCHAR *dossier, WCHAR icone[MAX_PATH]);

// Un programme qui vient de s'arrêter reste pris un court moment : nouveaux essais pendant 5 s
int copier_avec_patience(const WCHAR *source, const WCHAR *cible);
int supprimer_avec_patience(const WCHAR *chemin);
// Retire les programmes écartés par une mise à jour (mise_en_place.h).
// Celui que quelqu'un exécute encore est d'abord arrêté si arreter vaut 1 ; sinon, il partira au prochain démarrage de Windows.
void retirer_programmes_ecartes(const WCHAR *dossier, int arreter);

// Ferme l'icône de cette session, pour remplacer ou retirer son programme, et ses autres exemplaires, dont le panneau.
// Renvoie 0 s'il n'y avait pas d'icône.
int fermer_icone(void);
// Arrête les exemplaires de ce programme encore en marche, dans toutes les sessions : une fenêtre d'une autre session ne reçoit
// aucun message d'ici. Renvoie leur nombre.
int arreter_exemplaires(const WCHAR *programme);

// Jeton du compte SYSTEM, dont ce programme doit avoir les droits, transporté dans la session. NULL en cas d'échec.
HANDLE jeton_systeme(DWORD session);

// Demande l'arrêt et attend que le service soit arrêté
int arreter_service_installe(SC_HANDLE service);
// Attend que le service démarré soit en marche. Renvoie 0 s'il s'arrête, ou au bout de 30 s.
int attendre_service_demarre(SC_HANDLE service);

#endif
