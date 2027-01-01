// Icône du partage dans la zone de notification (icone_partage.exe) : ce que l'essai et l'installation en connaissent.
#ifndef ICONE_PARTAGE_H
#define ICONE_PARTAGE_H

#include "nom_produit.h"

#define NOM_PROGRAMME_ICONE L"icone_partage.exe"
// Fenêtre cachée de l'icône : son titre est le texte de l'état affiché, pour les essais
#define CLASSE_ICONE NOM_PRODUIT L"Icone"
// Fenêtre montrée pendant une mise à jour (attente_mise_a_jour.h)
#define CLASSE_ATTENTE NOM_PRODUIT L"Attente"
#define IDENTIFIANT_ICONE 1
// Valeur de la clé Run de la machine qui lance l'icône à l'ouverture de chaque session
#define VALEUR_DEMARRAGE_ICONE NOM_PRODUIT L"Icone"

// Commandes du menu, aussi reçues par WM_COMMAND
enum {
    COMMANDE_SUSPENDRE = 101,
    COMMANDE_REPRENDRE = 102,
    COMMANDE_JOURNAL = 103,
    COMMANDE_QUITTER = 105,
    COMMANDE_PANNEAU = 106,
    COMMANDE_QUESTION_MISE_A_JOUR = 107,
    COMMANDE_LOGICIELS_SEMBLABLES = 108,
    COMMANDE_QUESTION_SITE = 109,
    COMMANDE_PAGE = 120,  // le panneau ouvert sur une page : 120 + son rang (panneau.h)
};

// Fenêtre de confirmation d'un appairage : son titre donne le code (« Connexion à X : code 123 456 ») ;
// ses boutons répondent aussi au message TDM_CLICK_BUTTON,
// et la case « Bloquer X si je refuse » à TDM_CLICK_VERIFICATION
enum {
    BOUTON_APPAIRAGE_OUI = 201,
    BOUTON_APPAIRAGE_NON = 202,
};

#endif
