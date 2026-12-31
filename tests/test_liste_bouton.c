// Tests du message qui porte la liste du bouton d'une fenêtre
#include "liste_bouton.h"

#include <stdio.h>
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

static ListeBouton liste, relue;
static uint8_t message[TAILLE_MAX_LISTE_BOUTON + 1], pixels[TAILLE_ICONE_LISTE];

static void ajouter(uint8_t genre, uint8_t icone, const char *categorie, const char *titre)
{
    ElementListe *e = &liste.elements[liste.nb_elements++];
    memset(e, 0, sizeof *e);
    e->genre = genre;
    e->icone = icone;
    memcpy(e->categorie, categorie, strlen(categorie));
    memcpy(e->titre, titre, strlen(titre));
}

static void preparer(void)
{
    memset(&liste, 0, sizeof liste);
    liste.identifiant = 0x1122334455667788ull;
    liste.numero = 0xA0B0C0D0u;
    memset(pixels, 17, sizeof pixels);
    uint8_t a = ajouter_icone_liste(&liste, pixels);
    pixels[5] = 200;
    uint8_t b = ajouter_icone_liste(&liste, pixels);
    ajouter(ELEMENT_RECENT, a, "", "rapport.txt");
    ajouter(ELEMENT_DE_CATEGORIE, b, "Dossiers", "Été");
    ajouter(ELEMENT_TACHE, a, "", "Nouvelle fenêtre");
    ajouter(ELEMENT_SEPARATEUR, SANS_ICONE, "", "");
    ajouter(ELEMENT_TACHE, SANS_ICONE, "", "Quitter");
}

static void ajouter_plusieurs(uint8_t genre, const char *categorie, int nombre)
{
    for (int i = 0; i < nombre; i++)
        ajouter(genre, SANS_ICONE, categorie, "titre");
}

// Éléments inscrits pour deux rubriques et des tâches, sous la forme premiers * 100 + seconds
static int montres(int premiers, int seconds, int taches)
{
    RubriqueListe rubriques[MAX_ELEMENTS_LISTE];
    memset(&liste, 0, sizeof liste);
    ajouter_plusieurs(ELEMENT_DE_CATEGORIE, "Dossiers", premiers);
    ajouter_plusieurs(ELEMENT_RECENT, "", seconds);
    ajouter_plusieurs(ELEMENT_TACHE, "", taches);
    if (taches)
        ajouter(ELEMENT_SEPARATEUR, SANS_ICONE, "", "");
    int nb = decouper_en_rubriques(&liste, rubriques);
    if (nb != (premiers > 0) + (seconds > 0) + (taches > 0) ||
        (taches && rubriques[nb - 1].montres != taches + 1))
        return -1;
    return (premiers ? rubriques[0].montres * 100 : 0) + (seconds ? rubriques[premiers > 0].montres : 0);
}

int main(void)
{
    // Aller et retour ; une icône déjà dans la liste n'y est pas mise deux fois
    preparer();
    VERIFIER(liste.nb_icones == 2 && ajouter_icone_liste(&liste, pixels) == 1 && liste.nb_icones == 2);
    size_t taille = ecrire_liste_bouton(&liste, message, sizeof message);
    VERIFIER(taille > 2 * TAILLE_ICONE_LISTE && lire_liste_bouton(message, taille, &relue));
    VERIFIER(relue.identifiant == liste.identifiant && relue.numero == liste.numero && relue.nb_elements == 5 &&
             relue.nb_icones == 2);
    for (int i = 0; i < 5; i++)
        VERIFIER(relue.elements[i].genre == liste.elements[i].genre && relue.elements[i].icone == liste.elements[i].icone &&
                 strcmp(relue.elements[i].categorie, liste.elements[i].categorie) == 0 &&
                 strcmp(relue.elements[i].titre, liste.elements[i].titre) == 0);
    VERIFIER(memcmp(relue.icones, liste.icones, 2 * TAILLE_ICONE_LISTE) == 0);

    // Tout message coupé ou trop long est refusé, et un tampon trop petit aussi
    int acceptes = 0;
    for (size_t t = 0; t < taille; t++)
        acceptes += lire_liste_bouton(message, t, &relue);
    VERIFIER(acceptes == 0 && !lire_liste_bouton(message, taille + 1, &relue));
    VERIFIER(ecrire_liste_bouton(&liste, message, taille - 1) == 0);

    // Liste vide : le programme n'en a pas, ou n'en a plus
    memset(&liste, 0, sizeof liste);
    taille = ecrire_liste_bouton(&liste, message, sizeof message);
    VERIFIER(taille == 14 && lire_liste_bouton(message, taille, &relue) && relue.nb_elements == 0);

    // Liste pleine, textes les plus longs
    memset(&liste, 0, sizeof liste);
    for (int i = 0; i < MAX_ELEMENTS_LISTE; i++) {
        pixels[0] = (uint8_t)i;
        ElementListe *e = &liste.elements[liste.nb_elements++];
        e->genre = ELEMENT_DE_CATEGORIE;
        e->icone = ajouter_icone_liste(&liste, pixels);
        memset(e->categorie, 'c', TAILLE_MAX_CATEGORIE - 1);
        memset(e->titre, 't', TAILLE_MAX_TITRE_ELEMENT - 1);
    }
    pixels[0] = 99;
    VERIFIER(ajouter_icone_liste(&liste, pixels) == SANS_ICONE);
    taille = ecrire_liste_bouton(&liste, message, sizeof message);
    VERIFIER(taille == TAILLE_MAX_LISTE_BOUTON && lire_liste_bouton(message, taille, &relue));

    // Lignes de l'Explorateur : les tâches d'abord, le séparateur ne compte pas
    VERIFIER(montres(0, 13, 0) == 13 && montres(0, 13, 1) == 12 && montres(0, 13, 10) == 3);
    // Une rubrique ne se voit que s'il lui reste deux lignes
    VERIFIER(montres(10, 1, 2) == 901 && montres(10, 1, 3) == 801 && montres(8, 1, 3) == 801);
    VERIFIER(montres(8, 5, 0) == 805 && montres(8, 8, 0) == 706);
    // Plus de place du tout : une ligne par rubrique, l'Explorateur choisit
    VERIFIER(montres(3, 3, 13) == 101 && montres(0, 0, 4) == 0);

    // Contenus incohérents, à l'écriture comme à la lecture
    preparer();
    liste.elements[0].genre = NB_GENRES_ELEMENT;
    VERIFIER(ecrire_liste_bouton(&liste, message, sizeof message) == 0);
    preparer();
    liste.elements[0].icone = 2;
    VERIFIER(ecrire_liste_bouton(&liste, message, sizeof message) == 0);
    preparer();
    liste.elements[0].titre[0] = 0;
    VERIFIER(ecrire_liste_bouton(&liste, message, sizeof message) == 0);
    preparer();
    memset(liste.elements[0].titre, 't', TAILLE_MAX_TITRE_ELEMENT);
    VERIFIER(ecrire_liste_bouton(&liste, message, sizeof message) == 0);
    preparer();
    taille = ecrire_liste_bouton(&liste, message, sizeof message);
    message[14] = NB_GENRES_ELEMENT;
    VERIFIER(!lire_liste_bouton(message, taille, &relue));
    message[14] = ELEMENT_RECENT;
    message[15] = 2;
    VERIFIER(!lire_liste_bouton(message, taille, &relue));
    message[15] = 0;
    message[19] = 0;  // zéro au milieu du premier titre
    VERIFIER(!lire_liste_bouton(message, taille, &relue));
    message[19] = 'r';
    VERIFIER(lire_liste_bouton(message, taille, &relue));
    message[12] = MAX_ELEMENTS_LISTE + 1;
    VERIFIER(!lire_liste_bouton(message, taille, &relue));

    ChoixListe choix = { 0x1122334455667788u, 7, MAX_ELEMENTS_LISTE - 1, -1280, 1079 }, choix_relu;
    uint8_t choix_ecrit[TAILLE_CHOIX_LISTE + 1] = { 0 };
    ecrire_choix_liste(&choix, choix_ecrit);
    VERIFIER(lire_choix_liste(choix_ecrit, TAILLE_CHOIX_LISTE, &choix_relu) && choix_relu.identifiant == choix.identifiant &&
             choix_relu.numero == 7 && choix_relu.rang == choix.rang && choix_relu.x == -1280 && choix_relu.y == 1079);
    VERIFIER(!lire_choix_liste(choix_ecrit, TAILLE_CHOIX_LISTE - 1, &choix_relu) &&
             !lire_choix_liste(choix_ecrit, TAILLE_CHOIX_LISTE + 1, &choix_relu));
    choix.rang = MAX_ELEMENTS_LISTE;
    ecrire_choix_liste(&choix, choix_ecrit);
    VERIFIER(!lire_choix_liste(choix_ecrit, TAILLE_CHOIX_LISTE, &choix_relu));

    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
