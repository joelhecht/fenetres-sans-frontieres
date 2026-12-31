// Tests du format « HTML Format » de Windows : lecture des positions de l'en-tête, fabrication, aller et retour.
#include "html_presse_papiers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

// Vérifie qu'une position de l'en-tête désigne bien le texte attendu
static int position_juste(const char *contenu, const char *cle, const char *attendu)
{
    const char *p = strstr(contenu, cle);
    if (!p)
        return 0;
    size_t position = (size_t)strtoull(p + strlen(cle), NULL, 10);
    return strncmp(contenu + position, attendu, strlen(attendu)) == 0;
}

static void tester_fabrication(void)
{
    // Document sans marques : copié en entier, entre les marques
    const char *document = "<b>Joël</b> été";
    size_t taille;
    char *contenu = fabriquer_html_windows(document, strlen(document), &taille);
    VERIFIER(contenu && taille == strlen(contenu) + 1);
    VERIFIER(strncmp(contenu, "Version:0.9\r\nStartHTML:", 23) == 0);
    VERIFIER(position_juste(contenu, "StartHTML:", "<html><body>"));
    VERIFIER(position_juste(contenu, "StartFragment:", "<b>Joël</b> été<!--EndFragment-->"));
    VERIFIER(position_juste(contenu, "EndFragment:", "<!--EndFragment-->"));
    VERIFIER(strcmp(contenu + strtoull(strstr(contenu, "EndHTML:") + 8, NULL, 10), "") == 0);
    const char *lu;
    size_t longueur;
    VERIFIER(extraire_html_windows(contenu, taille, &lu, &longueur) && strncmp(lu, "<html><body>", 12) == 0 &&
             lu + longueur == contenu + taille - 1);
    // Le document retrouvé, renvoyé tel quel, redonne le même contenu : il a maintenant ses marques
    size_t taille2;
    char *contenu2 = fabriquer_html_windows(lu, longueur, &taille2);
    VERIFIER(contenu2 && taille2 == taille && memcmp(contenu, contenu2, taille) == 0);
    free(contenu2);
    free(contenu);

    // Document avec ses marques : gardé tel quel, positions sur les marques
    const char *marque = "<html><body><p>avant<!--StartFragment--><i>x</i><!--EndFragment-->après</p></body></html>";
    contenu = fabriquer_html_windows(marque, strlen(marque), &taille);
    VERIFIER(contenu && strstr(contenu, marque) && position_juste(contenu, "StartFragment:", "<i>x</i><!--End"));
    VERIFIER(position_juste(contenu, "EndFragment:", "<!--EndFragment-->après"));
    free(contenu);

    // Document vide
    contenu = fabriquer_html_windows("", 0, &taille);
    VERIFIER(contenu && position_juste(contenu, "StartFragment:", "<!--EndFragment-->"));
    free(contenu);
}

static void tester_extraction(void)
{
    // Contenu produit par un navigateur, suivi d'octets en trop dans le bloc mémoire. « Noël » est à 36 octets du
    // début du document.
    const char *corps = "<html>\r\n<body>\r\n<!--StartFragment-->Noël<!--EndFragment-->\r\n</body>\r\n</html>";
    const size_t n = strlen(corps), fragment = 36;
    const char *modele = "Version:0.9\r\nStartHTML:%010zu\r\nEndHTML:%010zu\r\nStartFragment:%010zu\r\n"
                         "EndFragment:%010zu\r\nSourceURL:https://exemple.fr/page\r\n";
    size_t entete = (size_t)snprintf(NULL, 0, modele, (size_t)0, (size_t)0, (size_t)0, (size_t)0);
    char contenu[512];
    memset(contenu, 'x', sizeof contenu);
    snprintf(contenu, sizeof contenu, modele, entete, entete + n, entete + fragment, entete + fragment + 5);
    memcpy(contenu + entete, corps, n + 1);
    const char *lu;
    size_t longueur;
    VERIFIER(extraire_html_windows(contenu, sizeof contenu, &lu, &longueur) && longueur == n &&
             memcmp(lu, corps, n) == 0);

    // StartHTML à -1 : seule la partie copiée est donnée
    const char *modele_partiel = "Version:0.9\r\nStartHTML:-1\r\nEndHTML:-1\r\nStartFragment:%010zu\r\n"
                                 "EndFragment:%010zu\r\n";
    entete = (size_t)snprintf(NULL, 0, modele_partiel, (size_t)0, (size_t)0);
    char sans_document[512];
    snprintf(sans_document, sizeof sans_document, modele_partiel, entete + fragment, entete + fragment + 5);
    memcpy(sans_document + entete, corps, n + 1);
    VERIFIER(extraire_html_windows(sans_document, strlen(sans_document), &lu, &longueur) && longueur == 5 &&
             memcmp(lu, "Noël", 5) == 0);

    // Incohérent : sans en-tête, fin avant le début, au-delà du contenu, dans l'en-tête
    VERIFIER(!extraire_html_windows(corps, n, &lu, &longueur));
    char faux[256];
    snprintf(faux, sizeof faux, "Version:0.9\r\nStartHTML:0000000090\r\nEndHTML:0000000080\r\n<html></html>");
    VERIFIER(!extraire_html_windows(faux, strlen(faux), &lu, &longueur));
    snprintf(faux, sizeof faux, "Version:0.9\r\nStartHTML:0000000040\r\nEndHTML:0000009999\r\n<html></html>");
    VERIFIER(!extraire_html_windows(faux, strlen(faux), &lu, &longueur));
    snprintf(faux, sizeof faux, "Version:0.9\r\nStartHTML:0000000002\r\nEndHTML:0000000050\r\n<html></html>");
    VERIFIER(!extraire_html_windows(faux, strlen(faux), &lu, &longueur));
    // Une clé dans le document n'est pas lue
    snprintf(faux, sizeof faux, "Version:0.9\r\n<p>StartHTML:0000000013 EndHTML:0000000020</p>");
    VERIFIER(!extraire_html_windows(faux, strlen(faux), &lu, &longueur));
}

int main(void)
{
    tester_fabrication();
    tester_extraction();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs ? 1 : 0;
}
