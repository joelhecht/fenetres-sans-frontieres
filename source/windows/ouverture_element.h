// Ouverture, sur son poste d'origine, d'un élément choisi par l'autre poste dans la liste d'un bouton (liste_bouton.h).
// Le partage est élevé : il fait lancer icone_partage.exe par l'Explorateur, et c'est lui qui ouvre l'élément, au niveau
// ordinaire.
#ifndef OUVERTURE_ELEMENT_H
#define OUVERTURE_ELEMENT_H

#include <windows.h>

#include <stdint.h>

// icone_partage --ouvrir-element <fenêtre> <empreinte de l'élément> <x> <y>
#define OPTION_OUVRIR_ELEMENT L"--ouvrir-element"

// Côté partage : demande l'ouverture sur l'écran qui contient point. Peut attendre l'Explorateur.
HRESULT demander_ouverture_element(HWND fenetre, uint64_t empreinte, POINT point);
// Le fichier récent choisi n'existe plus : renvoie 1 s'il faut le retirer de la liste
typedef int (*QuestionRetrait)(const WCHAR *nom, HMONITOR ecran);
// Côté icone_partage : relit la liste de la fenêtre et ouvre l'élément qui a cette empreinte. Rien ne s'ouvre s'il n'y
// est plus. Renvoie 1 si Windows a accepté de l'ouvrir.
// Sans demander_retrait, un fichier disparu est ouvert quand même : Windows montre son message d'erreur.
int ouvrir_element_liste(HWND fenetre, uint64_t empreinte, POINT point, QuestionRetrait demander_retrait);

#endif
