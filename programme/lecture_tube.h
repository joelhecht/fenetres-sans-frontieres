// Échanges de l'icône avec les tubes du partage, avec un délai : un partage figé ne doit pas figer l'icône
#ifndef LECTURE_TUBE_H
#define LECTURE_TUBE_H

#include <windows.h>

// Ouvre le tube de cette session, dont le nom suit format (numéro de session). Le partage ne sert qu'un client à la
// fois : une seconde tentative après attente_ms s'il est occupé. INVALID_HANDLE_VALUE en cas d'échec (GetLastError).
HANDLE ouvrir_tube_du_partage(const WCHAR *format, DWORD acces, DWORD attente_ms);
// Renvoient le nombre d'octets lus ou écrits ; 0 en cas d'échec, GetLastError valant alors WAIT_TIMEOUT si le délai est
// passé
DWORD lire_tube(HANDLE tube, void *tampon, DWORD taille, DWORD delai_ms);
DWORD ecrire_tube(HANDLE tube, const void *tampon, DWORD taille, DWORD delai_ms);

#endif
