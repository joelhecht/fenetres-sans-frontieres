// Logiciels tiers livrés avec le projet, et textes des licences. Ces licences demandent que leur texte accompagne les
// programmes : l'icône les porte en ressources (licences.rc). tests/test_logiciels_tiers.c compare la liste à README.md
// et à THIRD-PARTY-NOTICES.txt.
#ifndef LOGICIELS_TIERS_H
#define LOGICIELS_TIERS_H

#include <windows.h>

typedef struct {
    const WCHAR *nom, *version, *auteurs, *site;
    const char *role, *licence;  // noms de textes (textes.h)
} LogicielTiers;

#define NB_LOGICIELS_TIERS 5
extern const LogicielTiers LOGICIELS_TIERS[NB_LOGICIELS_TIERS];

// Ligne « Copyright… » de la licence du projet
int lire_droits_du_projet(WCHAR *texte, int taille);
// Licence du projet, puis mentions des logiciels tiers, en UTF-8 terminé par un zéro. À libérer par free ; NULL en cas
// d'échec.
char *lire_textes_des_licences(void);
// Les écrit dans un fichier temporaire, ouvert par le programme associé aux textes. Renvoie 0 en cas d'échec.
int montrer_textes_des_licences(HWND fenetre);

#endif
