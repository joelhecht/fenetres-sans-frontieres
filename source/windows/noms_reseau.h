// Adresses des noms de postes, cherchées par un fil à part : Windows met près de 3 s à déclarer un nom introuvable,
// et le partage n'écoute pas pendant qu'il prépare une tentative.
#ifndef NOMS_RESEAU_H
#define NOMS_RESEAU_H

#include <winsock2.h>
#include <windows.h>

#define MAX_ADRESSES_NOM 8

// Lance la recherche de ces noms, sauf ceux déjà en cours de recherche et les adresses, qui n'en ont pas besoin.
// Attend les réponses au plus patience_ms ; un nom introuvable la dernière fois, ou déjà en cours, n'est pas attendu.
void chercher_noms(const char *const *noms, int nombre, DWORD patience_ms);

// Adresses données par la dernière recherche finie de ce nom, ou l'adresse elle-même si c'en est une. Renvoie leur
// nombre, 0 pour un nom introuvable ou pas encore trouvé.
int adresses_du_nom(const char *nom, struct in_addr *adresses, int max);

#endif
