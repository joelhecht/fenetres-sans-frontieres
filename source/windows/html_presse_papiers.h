// Format « HTML Format » du presse-papiers de Windows : un en-tête de positions en octets (StartHTML, EndHTML,
// StartFragment, EndFragment), puis le document en UTF-8, où la partie copiée est entre <!--StartFragment--> et
// <!--EndFragment-->. Sur le réseau, le document voyage seul (FORMAT_HTML).
#ifndef HTML_PRESSE_PAPIERS_H
#define HTML_PRESSE_PAPIERS_H

#include <stddef.h>

// Désigne dans le contenu Windows le document (de StartHTML à EndHTML), ou, sans document, la partie copiée.
// taille peut dépasser le contenu (taille du bloc mémoire) : il s'arrête au premier zéro. Renvoie 0 si l'en-tête est
// absent ou ses positions incohérentes.
int extraire_html_windows(const char *contenu, size_t taille, const char **document, size_t *longueur);

// Fabrique le contenu Windows d'un document, terminé par un zéro compté dans *taille. Un document sans les marques
// de la partie copiée est copié en entier, entre ces marques. Renvoie NULL si la mémoire manque.
char *fabriquer_html_windows(const char *document, size_t longueur, size_t *taille);

#endif
