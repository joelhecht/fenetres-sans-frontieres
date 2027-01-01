// Service système du partage. Lancé avec Windows sous le compte SYSTEM, il lance partage.exe dans la session de la
// console : avec le compte de l'utilisateur connecté, dans sa version élevée, ou avec le compte SYSTEM quand personne
// n'est connecté ; à côté, le rejoueur (rejoueur.h), avec le compte SYSTEM. Il le relance s'il s'arrête, à chaque ouverture de session et quand la console change de session,
// et le met en mode essai pendant une pause (poste.h) : seuls ses écrans virtuels restent, pour les essais. Le programme du service est une copie de partage.exe dans
// %ProgramFiles%\PartageFenetres, modifiable par les seuls administrateurs.
#ifndef SERVICE_H
#define SERVICE_H

#include "description_ecrans.h"
#include "nom_produit.h"

#include <windows.h>

#include <stdint.h>

#define NOM_SERVICE NOM_PRODUIT
// Événement d'arrêt du partage lancé par le service, dans l'espace global : distinct de celui des partages lancés à
// la main et des essais, propre à chaque session
#define NOM_EVENEMENT_ARRET_SERVICE L"Global\\" NOM_PRODUIT L"ArretService"
// Commande propre au service (ControlService) : les réglages, les postes appairés ou refusés ont changé, le partage
// est relancé pour les relire. Demande le droit SERVICE_USER_DEFINED_CONTROL (administrateurs).
#define COMMANDE_RELANCER_PARTAGE 128
// Commande propre au service : Ctrl+Alt+Suppr simulé sur ce poste (SendSAS), demandé par le partage quand l'autre
// poste frappe Ctrl+Alt+Fin. Même droit.
#define COMMANDE_CTRL_ALT_SUPPR 129
// Commande propre au service : vérifier le paquet de mise à jour reçu (mise_a_jour.h), puis le lancer. Même droit.
#define COMMANDE_METTRE_A_JOUR 130
// Commande propre au service : suspendre le partage jusqu'à la reprise du service (SERVICE_CONTROL_CONTINUE). Les écrans
// virtuels sont retirés, alors que la pause du service les garde pour les essais. Même droit.
#define COMMANDE_SUSPENDRE_PARTAGE 131

// Code de retour du partage quand le dossier de la machine est modifiable par d'autres comptes (RANGEMENT_DOUTEUX).
// Loin des petits nombres : 3 est aussi celui d'un programme que abort() interrompt.
#define CODE_DOSSIER_DOUTEUX 40
// Le service le dit alors à l'icône par cette valeur, à 1 : tout compte peut la lire, seul un administrateur peut l'écrire
#define CLE_DU_SERVICE L"SYSTEM\\CurrentControlSet\\Services\\" NOM_SERVICE
#define VALEUR_DOSSIER_DOUTEUX L"DossierDouteux"

// Demande au service installé un Ctrl+Alt+Suppr (COMMANDE_CTRL_ALT_SUPPR), depuis le partage
void demander_ctrl_alt_suppr(void);
// Demande au service installé COMMANDE_METTRE_A_JOUR, depuis le partage qui vient de recevoir ce paquet.
// Renvoie 0 si le service ne répond pas.
int demander_mise_a_jour(const WCHAR *paquet);

// Copie le programme, écrit les réglages, installe ou met à jour le service, et le démarre. Admet aussi les
// Ctrl+Alt+Suppr simulés par les services (stratégie SoftwareSASGeneration), en notant la valeur d'avant pour la
// désinstallation. Adresse vide, côté non précisé ou port 0 : ceux des réglages déjà en place. Sans aucun
// poste connu, le partage écoute et s'annonce. N'ouvre aucune fenêtre. Renvoie le code de sortie du programme.
int installer_service(const char *adresse, CoteAutre cote, uint16_t port);
// Enregistre le port dans les réglages et fait relancer le partage par le service. La règle du pare-feu admet le
// programme sur tous ses ports. Les autres postes apprennent ce port par les annonces. Renvoie le code de sortie du
// programme.
int regler_port_service(uint16_t port);
// Arrête et retire le service et son programme. L'identité, les postes appairés, les réglages et les journaux restent,
// sauf avec tout_effacer.
int desinstaller_service(int tout_effacer);
// Appelée quand le gestionnaire de services lance le programme
int executer_service(void);

#endif
