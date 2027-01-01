// Commandes des postes et des réglages, dans l'icône relancée élevée : les fichiers sont dans le dossier de la machine,
// réservé à SYSTEM et aux administrateurs. Le panneau (panneau.h) les lance.
// Un changement qui concerne le poste connecté, ou fait pendant que le partage cherche l'autre poste,
// fait relancer le partage par le service pour qu'il relise les listes.
// Choisir un poste (« Se connecter ») le note dans les réglages (choix=) : le partage relancé ne tente que lui.
//
// Utilisation : icone_partage --poste suspendre|reprendre|oublier <nom>     un poste appairé
//               icone_partage --poste ne-plus-refuser <nom>                 un poste refusé
// Un nom ou une adresse peut être suivi du port de ce poste : SALON:47900.
//               icone_partage --poste choisir <nom ou adresse>              se connecter à ce poste seul
//               icone_partage --choisir <nom ou adresse> [--fenetre <n>]    pareil, avec la fenêtre d'attente, qui
//                                                                           dépend du panneau si sa fenêtre est donnée
//               icone_partage --poste ajouter|retirer <nom ou adresse>      un poste candidat
//               icone_partage --presents <fichier>                          postes présents, écrits dans ce fichier
//               icone_partage --reglage cote auto|gauche|droite|dessus|dessous   côté où se trouve l'autre poste
//               icone_partage --reglage alignement debut|centre|fin         hauts ou bords gauches en face, etc.
//               icone_partage --reglage place gauche|droite                 côté, et centré
//               icone_partage --reglage port <port>                         port TCP imposé à ce poste ; 47811 : le
//                                                                           partage choisit de nouveau le sien
//               icone_partage --reglage mises_a_jour_automatiques oui|non   versions installées sans question
//               icone_partage --reglage recherche_hebdomadaire oui|non      nouvelle version cherchée chaque semaine
//               icone_partage --reglage reechelle_image_glisser oui|non     image d'un glisser adaptée à chaque écran
// Code de retour de --poste et --reglage : 0 si fait, 1 si le poste est inconnu, occupé, ou l'enregistrement
// impossible, 2 si la commande est mal formée. Un réglage changé fait relancer le partage,
// sauf mises_a_jour_automatiques, recherche_hebdomadaire et reechelle_image_glisser, que le partage relit à chaque fois.
#ifndef LISTE_POSTES_H
#define LISTE_POSTES_H

#include <winsock2.h>
#include <windows.h>

#include "etat_liaison.h"
#include "nom_produit.h"
#include "reglages.h"

int commander_poste(const WCHAR *action, const WCHAR *nom);
int ecrire_presents(const WCHAR *fichier);
int commander_reglage(const WCHAR *reglage, const WCHAR *valeur);
// Fenêtre d'attente de « Se connecter » : la liaison en cours n'est coupée qu'une fois ce poste trouvé et libre. parent :
// fenêtre dont elle dépend, ou NULL. Code de retour : 0 lié, 1 impossible, 3 abandonné.
int commander_choix(const WCHAR *nom, HWND parent);

// Fournie par icone_partage.c
int lire_etat_liaison(EtatLiaison *etat);
// SERVICE_RUNNING, SERVICE_PAUSED…, ou SERVICE_DOSSIER_DOUTEUX (diagnostic_poste.h) ; 0 si le service n'est pas installé
DWORD lire_etat_du_service(void);
// Envoie une réponse au partage de cette session (icone_partage.c). Renvoie 0 si elle n'est pas partie.
int repondre_au_partage(const ReponseIcone *reponse);

#endif
