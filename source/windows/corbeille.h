// Mise à la corbeille de Windows, sans aucune question à l'écran.
#ifndef CORBEILLE_H
#define CORBEILLE_H

#include <windows.h>

#include <stdint.h>

// Met à la corbeille un fichier ou un dossier, d'un seul tenant. taille : celle de tout son contenu.
// Renvoie 0, sans y toucher, quand la corbeille ne peut pas le prendre : disque qui n'en a pas (réseau, clé USB),
// corbeille désactivée ou trop petite, fichier utilisé par un programme. Rien n'est jamais effacé pour de bon.
int mettre_a_la_corbeille(const WCHAR *chemin, uint64_t taille);

#endif
