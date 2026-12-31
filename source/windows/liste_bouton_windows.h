// Liste du clic droit sur le bouton d'une fenêtre, lue pour un autre programme (liste_bouton.h)
#ifndef LISTE_BOUTON_WINDOWS_H
#define LISTE_BOUTON_WINDOWS_H

#include "liste_bouton.h"

#include <windows.h>

#include <objbase.h>

#define TAILLE_IDENTITE_APPLICATION 512

// À appeler d'un fil qui a initialisé COM. Une icône ou un fichier sur un réseau lent peuvent faire attendre longtemps :
// pas dans un fil dont dépend la fluidité.

// Identité d'application sous laquelle la barre des tâches range la fenêtre. Renvoie 0 si elle n'est pas connue.
int identite_du_bouton(HWND fenetre, WCHAR *identite, int taille);
// Change quand la liste de ce programme a changé ; 0 s'il n'en a pas. Ne lit que les dates des fichiers de Windows.
uint64_t marque_liste_bouton(const WCHAR *identite);
// Remplit les éléments et les icônes ; l'identifiant et le numéro restent à l'appelant. Renvoie le nombre d'éléments,
// ou -1 si le fichier de Windows ne peut pas être lu pour l'instant.
// empreintes, au même rang que les éléments, reconnaît chacun par son titre et ce qu'il ouvre ; 0 pour un séparateur.
// Elle peut être NULL.
int relever_liste_bouton(const WCHAR *identite, ListeBouton *liste, uint64_t empreintes[MAX_ELEMENTS_LISTE]);
// Relit la liste : l'élément qui a cette empreinte (IShellLinkW, ou IShellItem pour un fichier récent), à libérer, ou NULL
IUnknown *trouver_element_liste(const WCHAR *identite, uint64_t empreinte);
// Ce que l'élément d'une application du Store lui donne à l'ouverture : son raccourci n'a qu'un chemin factice. Renvoie 0
// pour un raccourci ordinaire.
int contexte_d_activation(IUnknown *element, WCHAR *contexte, UINT taille);
// Type de fichier (« AppX… ») que cette application du Store a inscrit pour l'extension. Renvoie 0 s'il n'y en a pas.
int classe_de_l_application(const WCHAR *extension, const WCHAR *identite, WCHAR *classe, DWORD taille);

// Vrai si ce programme sait ouvrir les fichiers de cette extension sans être celui que Windows prend d'office
int autre_programme_connu(const WCHAR *extension, const WCHAR *programme);

#endif
