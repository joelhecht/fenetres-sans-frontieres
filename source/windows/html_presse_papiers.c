#include "html_presse_papiers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MARQUE_DEBUT "<!--StartFragment-->"
#define MARQUE_FIN "<!--EndFragment-->"

// Cherche une suite d'octets dans une zone qui n'est pas forcément terminée par un zéro
static const char *chercher(const char *zone, size_t longueur, const char *motif)
{
    size_t n = strlen(motif);
    for (size_t i = 0; i + n <= longueur; i++)
        if (memcmp(zone + i, motif, n) == 0)
            return zone + i;
    return NULL;
}

// Valeur d'une clé de l'en-tête (« StartHTML:0000000105 »), -1 si elle est absente ou négative
static long long lire_position(const char *entete, size_t longueur, const char *cle)
{
    const char *p = chercher(entete, longueur, cle);
    if (!p)
        return -1;
    p += strlen(cle);
    const char *fin = entete + longueur;
    if (p >= fin || *p == '-')
        return -1;
    long long valeur = 0;
    int chiffres = 0;
    for (; p < fin && *p >= '0' && *p <= '9' && chiffres < 12; p++, chiffres++)
        valeur = valeur * 10 + (*p - '0');
    return chiffres ? valeur : -1;
}

int extraire_html_windows(const char *contenu, size_t taille, const char **document, size_t *longueur)
{
    size_t total = 0;
    while (total < taille && contenu[total])
        total++;
    // L'en-tête s'arrête au premier « < » ; au-delà, une clé serait du texte du document
    const char *chevron = memchr(contenu, '<', total);
    size_t entete = chevron ? (size_t)(chevron - contenu) : total;
    long long debut = lire_position(contenu, entete, "StartHTML:");
    long long fin = lire_position(contenu, entete, "EndHTML:");
    if (debut < 0 || fin < 0) {
        debut = lire_position(contenu, entete, "StartFragment:");
        fin = lire_position(contenu, entete, "EndFragment:");
    }
    if (debut < (long long)entete || fin < debut || fin > (long long)total)
        return 0;
    *document = contenu + debut;
    *longueur = (size_t)(fin - debut);
    return 1;
}

char *fabriquer_html_windows(const char *document, size_t longueur, size_t *taille)
{
    static const char ouverture[] = "<html><body>\r\n" MARQUE_DEBUT;
    static const char fermeture[] = MARQUE_FIN "\r\n</body></html>";
    const char *marque_debut = chercher(document, longueur, MARQUE_DEBUT);
    const char *marque_fin =
        marque_debut ? chercher(marque_debut, longueur - (size_t)(marque_debut - document), MARQUE_FIN) : NULL;
    int entourer = !marque_fin;
    size_t corps = longueur + (entourer ? sizeof ouverture - 1 + sizeof fermeture - 1 : 0);
    // Chaque position s'écrit sur 10 chiffres : la longueur de l'en-tête ne dépend pas des valeurs
    const char *modele = "Version:0.9\r\nStartHTML:%010zu\r\nEndHTML:%010zu\r\nStartFragment:%010zu\r\n"
                         "EndFragment:%010zu\r\n";
    size_t entete = (size_t)snprintf(NULL, 0, modele, (size_t)0, (size_t)0, (size_t)0, (size_t)0);
    char *resultat = malloc(entete + corps + 1);
    if (!resultat)
        return NULL;
    size_t debut_fragment, fin_fragment;
    char *p = resultat + entete;
    if (entourer) {
        memcpy(p, ouverture, sizeof ouverture - 1);
        p += sizeof ouverture - 1;
        debut_fragment = (size_t)(p - resultat);
        memcpy(p, document, longueur);
        p += longueur;
        fin_fragment = (size_t)(p - resultat);
        memcpy(p, fermeture, sizeof fermeture - 1);
    } else {
        memcpy(p, document, longueur);
        debut_fragment = entete + (size_t)(marque_debut - document) + strlen(MARQUE_DEBUT);
        fin_fragment = entete + (size_t)(marque_fin - document);
    }
    // snprintf écrit son zéro final sur le premier octet du corps : celui-ci est remis ensuite
    char premier = resultat[entete];
    snprintf(resultat, entete + 1, modele, entete, entete + corps, debut_fragment, fin_fragment);
    resultat[entete] = premier;
    resultat[entete + corps] = 0;
    *taille = entete + corps + 1;
    return resultat;
}
