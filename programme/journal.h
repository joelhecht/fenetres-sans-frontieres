// Journal du jour d'un programme lancé sans console, dans le dossier de la machine
#ifndef JOURNAL_H
#define JOURNAL_H

#include "cles_windows.h"

// La sortie du programme va au bout du journal du jour, journaux\<prefixe>_AAAA-MM-JJ.log.
// Ceux de plus de 30 jours sont supprimés. Renvoie 0 si le fichier ne s'ouvre pas.
int ecrire_dans_journal(const Rangement *rangement, const WCHAR *prefixe);

#endif
