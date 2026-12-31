// Noms sous lesquels le programme s'inscrit dans le système.
// Deux programmes de noms différents vivent côte à côte sans se voir :
// les essais d'installation en construisent un sous un autre nom, à côté du partage en service.
// Ne changent pas avec eux : les étiquettes du chiffrement et des signatures
// (chiffrement.c, paquet_signe.c, cles_postes.c).
#ifndef NOM_PRODUIT_H
#define NOM_PRODUIT_H

// Service, dossiers des programmes et des réglages, tubes, événements, clé de démarrage de l'icône
#define NOM_PRODUIT L"PartageFenetres"
// Nom du logiciel, dans ses fenêtres
#define NOM_LOGICIEL L"Fenêtres sans frontières"
// Nom inscrit dans Windows : liste des services, règle du pare-feu, notifications
#define NOM_AFFICHE NOM_LOGICIEL
// Celui de versions déjà installées : leur règle du pare-feu est à retirer
#define ANCIEN_NOM_AFFICHE L"Partage de fenêtres"

// Page du projet
#define ADRESSE_PROJET L"https://github.com/joelhecht/fenetres-sans-frontieres"
// Où chercher les nouvelles versions (site_officiel.h) : les versions installées gardent cette adresse
#define ADRESSE_VERSIONS ADRESSE_PROJET L"/releases"

#endif
