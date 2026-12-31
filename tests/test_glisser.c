// Tests des messages du glisser-déposer : écriture, relecture, et refus des messages mal formés.
#include "glisser.h"
#include "presse_papiers.h"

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

static void tester_debut(void)
{
    DebutGlisser debut = { NUMERO_GLISSER | 0x010203, GLISSER_DEPUIS_MIROIR, 2, { FORMAT_TEXTE, FORMAT_HTML } };
    debut.source_elevee = 1;
    // 6 octets, puis le nombre de formats, puis chaque nom précédé de sa longueur
    const size_t attendue = 6 + 1 + 1 + sizeof FORMAT_TEXTE - 1 + 1 + sizeof FORMAT_HTML - 1;
    uint8_t message[TAILLE_MAX_DEBUT_GLISSER];
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == attendue);
    VERIFIER(message[0] == 3 && message[3] == 0x80 && message[4] == GLISSER_DEPUIS_MIROIR && message[5] == 1 &&
             message[6] == 2);
    DebutGlisser lu;
    VERIFIER(lire_debut_glisser(message, attendue, &lu) && lu.numero == (NUMERO_GLISSER | 0x010203) &&
             lu.sens == GLISSER_DEPUIS_MIROIR && lu.source_elevee == 1 && lu.nb_formats == 2 &&
             formats_contiennent(lu.nb_formats, lu.formats, FORMAT_TEXTE) &&
             formats_contiennent(lu.nb_formats, lu.formats, FORMAT_HTML));
    VERIFIER(!lire_debut_glisser(message, attendue - 1, &lu));
    VERIFIER(!lire_debut_glisser(message, attendue + 1, &lu));
    VERIFIER(!lire_debut_glisser(message, 6, &lu));
    VERIFIER(ecrire_debut_glisser(&debut, message, attendue - 1) == 0);
    // Source XAML, seule puis avec la source élevée
    debut.source_elevee = 0;
    debut.source_xaml = 1;
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == attendue && message[5] == DEBUT_SOURCE_XAML);
    VERIFIER(lire_debut_glisser(message, attendue, &lu) && lu.source_xaml == 1 && lu.source_elevee == 0);
    debut.source_elevee = 1;
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == attendue && message[5] == DEBUT_OPTIONS);
    VERIFIER(lire_debut_glisser(message, attendue, &lu) && lu.source_xaml == 1 && lu.source_elevee == 1);
    debut.source_xaml = 0;
    // Option inconnue
    message[5] = 4;
    VERIFIER(!lire_debut_glisser(message, attendue, &lu));
    debut.source_elevee = 2;
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == 0);
    debut.source_elevee = 1;
    debut.source_xaml = 2;
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == 0);
    debut.source_xaml = 0;
    // Sans format : 7 octets
    DebutGlisser vide = { NUMERO_GLISSER | 1, GLISSER_VERS_MIROIR, 0 };
    VERIFIER(ecrire_debut_glisser(&vide, message, sizeof message) == 7);
    VERIFIER(lire_debut_glisser(message, 7, &lu) && lu.nb_formats == 0 && lu.source_elevee == 0 &&
             lu.source_xaml == 0);
    VERIFIER(!lire_debut_glisser(message, 5, &lu));
    // Sens inconnu
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == attendue);
    message[4] = 2;
    VERIFIER(!lire_debut_glisser(message, attendue, &lu));
    debut.sens = 2;
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == 0);
    // Nom de format invalide
    debut.sens = GLISSER_VERS_MIROIR;
    snprintf(debut.formats[1], TAILLE_MAX_NOM_FORMAT, "avec espace");
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == 0);
    // Numéro d'annonce du presse-papiers, sans le bit des glissers
    debut = (DebutGlisser){ 5, GLISSER_VERS_MIROIR, 0 };
    VERIFIER(ecrire_debut_glisser(&debut, message, sizeof message) == 0);
    const uint8_t sans_bit[] = { 5, 0, 0, 0, GLISSER_VERS_MIROIR, 0, 0 };
    VERIFIER(!lire_debut_glisser(sans_bit, sizeof sans_bit, &lu));
}

static void tester_position(void)
{
    PositionGlisser position = { NUMERO_GLISSER | 9, -1920, 1079, GLISSER_TOUCHE_CTRL | GLISSER_TOUCHE_MAJ };
    uint8_t message[TAILLE_POSITION_GLISSER + 1];
    VERIFIER(ecrire_position_glisser(&position, message, sizeof message) == TAILLE_POSITION_GLISSER);
    PositionGlisser lue;
    VERIFIER(lire_position_glisser(message, TAILLE_POSITION_GLISSER, &lue) && lue.numero == (NUMERO_GLISSER | 9) &&
             lue.x == -1920 && lue.y == 1079 && lue.touches == (GLISSER_TOUCHE_CTRL | GLISSER_TOUCHE_MAJ));
    VERIFIER(!lire_position_glisser(message, TAILLE_POSITION_GLISSER - 1, &lue));
    VERIFIER(!lire_position_glisser(message, TAILLE_POSITION_GLISSER + 1, &lue));
    VERIFIER(ecrire_position_glisser(&position, message, TAILLE_POSITION_GLISSER - 1) == 0);
    // Touche inconnue
    message[12] = 0x08;
    VERIFIER(!lire_position_glisser(message, TAILLE_POSITION_GLISSER, &lue));
    position.touches = 0x08;
    VERIFIER(ecrire_position_glisser(&position, message, sizeof message) == 0);
    // Sans le bit des glissers
    position = (PositionGlisser){ 9, 0, 0, 0 };
    VERIFIER(ecrire_position_glisser(&position, message, sizeof message) == 0);
}

static void tester_effet_et_fin(void)
{
    ReponseGlisser reponse = { NUMERO_GLISSER | 1, GLISSER_EFFET_COPIE };
    uint8_t message[TAILLE_EFFET_GLISSER + 1];
    VERIFIER(ecrire_effet_glisser(&reponse, message, sizeof message) == TAILLE_EFFET_GLISSER);
    ReponseGlisser lue;
    VERIFIER(lire_effet_glisser(message, TAILLE_EFFET_GLISSER, &lue) && lue.numero == (NUMERO_GLISSER | 1) &&
             lue.effet == GLISSER_EFFET_COPIE);
    VERIFIER(!lire_effet_glisser(message, TAILLE_EFFET_GLISSER + 1, &lue));
    // Effet inconnu : le déplacement n'existe pas
    message[4] = 2;
    VERIFIER(!lire_effet_glisser(message, TAILLE_EFFET_GLISSER, &lue));
    reponse.effet = 2;
    VERIFIER(ecrire_effet_glisser(&reponse, message, sizeof message) == 0);

    FinGlisser fin = { NUMERO_GLISSER | 2, GLISSER_DEPOSE };
    VERIFIER(ecrire_fin_glisser(&fin, message, sizeof message) == TAILLE_FIN_GLISSER);
    FinGlisser lue_fin;
    VERIFIER(lire_fin_glisser(message, TAILLE_FIN_GLISSER, &lue_fin) && lue_fin.numero == (NUMERO_GLISSER | 2) &&
             lue_fin.issue == GLISSER_DEPOSE);
    VERIFIER(!lire_fin_glisser(message, TAILLE_FIN_GLISSER - 1, &lue_fin));
    message[4] = 2;
    VERIFIER(!lire_fin_glisser(message, TAILLE_FIN_GLISSER, &lue_fin));
    fin.numero = 2;
    VERIFIER(ecrire_fin_glisser(&fin, message, sizeof message) == 0);

    uint32_t numero = 0;
    VERIFIER(ecrire_liberation_glisser(NUMERO_GLISSER | 7, message, sizeof message) == TAILLE_LIBERATION_GLISSER);
    VERIFIER(lire_liberation_glisser(message, TAILLE_LIBERATION_GLISSER, &numero) && numero == (NUMERO_GLISSER | 7));
    VERIFIER(!lire_liberation_glisser(message, TAILLE_LIBERATION_GLISSER + 1, &numero));
    VERIFIER(ecrire_liberation_glisser(7, message, sizeof message) == 0);
    const uint8_t sans_bit[] = { 7, 0, 0, 0 };
    VERIFIER(!lire_liberation_glisser(sans_bit, sizeof sans_bit, &numero));
}

static void tester_image(void)
{
    static uint8_t message[TAILLE_ENTETE_IMAGE_GLISSER + 3 * 2 * 4];
    ImageGlisser image = { NUMERO_GLISSER | 4, 3, 2, -5, 17, NULL, IMAGE_GLISSER_CADRE };
    VERIFIER(ecrire_entete_image_glisser(&image, message) == TAILLE_ENTETE_IMAGE_GLISSER);
    for (int i = 0; i < 24; i++)
        message[TAILLE_ENTETE_IMAGE_GLISSER + i] = (uint8_t)i;
    ImageGlisser lue;
    VERIFIER(lire_image_glisser(message, sizeof message, &lue) && lue.numero == (NUMERO_GLISSER | 4) &&
             lue.largeur == 3 && lue.hauteur == 2 && lue.x == -5 && lue.y == 17 &&
             lue.options == IMAGE_GLISSER_CADRE && lue.points == message + TAILLE_ENTETE_IMAGE_GLISSER &&
             lue.points[23] == 23);
    // Signe de l'effet dans l'image
    image.options = IMAGE_GLISSER_SIGNE;
    VERIFIER(ecrire_entete_image_glisser(&image, message) == TAILLE_ENTETE_IMAGE_GLISSER);
    VERIFIER(lire_image_glisser(message, sizeof message, &lue) && lue.options == IMAGE_GLISSER_SIGNE);
    // Option inconnue
    message[TAILLE_ENTETE_IMAGE_GLISSER - 1] = 0x04;
    VERIFIER(!lire_image_glisser(message, sizeof message, &lue));
    image.options = 0x04;
    VERIFIER(ecrire_entete_image_glisser(&image, message) == 0);
    image.options = 0;
    VERIFIER(ecrire_entete_image_glisser(&image, message) == TAILLE_ENTETE_IMAGE_GLISSER);
    VERIFIER(lire_image_glisser(message, sizeof message, &lue) && lue.options == 0);
    // Points en trop ou en moins
    VERIFIER(!lire_image_glisser(message, sizeof message - 1, &lue));
    VERIFIER(!lire_image_glisser(message, TAILLE_ENTETE_IMAGE_GLISSER - 1, &lue));
    // Image vide, trop grande, ou sans numéro de glisser
    image.largeur = 0;
    VERIFIER(ecrire_entete_image_glisser(&image, message) == 0);
    image.largeur = COTE_MAX_IMAGE_GLISSER + 1;
    VERIFIER(ecrire_entete_image_glisser(&image, message) == 0);
    image = (ImageGlisser){ 4, 3, 2, 0, 0, NULL };
    VERIFIER(ecrire_entete_image_glisser(&image, message) == 0);
}

static void tester_description(void)
{
    static uint8_t message[TAILLE_MAX_DESCRIPTION_GLISSER];
    DescriptionGlisser d = { 1, "Copier vers %1", "Dossier é" }, lue;
    size_t n = ecrire_description_glisser(&d, message, sizeof message);
    VERIFIER(n == 4 + 2 + 14 + 2 + 10);
    VERIFIER(lire_description_glisser(message, n, &lue) && lue.genre == 1 && strcmp(lue.message, d.message) == 0 &&
             strcmp(lue.insere, d.insere) == 0);
    // Tronquée, trop longue, ou avec un octet en trop
    VERIFIER(!lire_description_glisser(message, n - 1, &lue));
    VERIFIER(!lire_description_glisser(message, n + 1, &lue));
    // Sans description valable, textes vides
    DescriptionGlisser aucune = { DESCRIPTION_GLISSER_AUCUNE, "", "" };
    n = ecrire_description_glisser(&aucune, message, sizeof message);
    VERIFIER(n == 8 && lire_description_glisser(message, n, &lue) && lue.genre == DESCRIPTION_GLISSER_AUCUNE &&
             !lue.message[0] && !lue.insere[0]);
    // Genre inconnu, à l'écriture comme à la lecture
    d.genre = DESCRIPTION_GLISSER_GENRE_MAX + 1;
    VERIFIER(ecrire_description_glisser(&d, message, sizeof message) == 0);
    const uint8_t genre_inconnu[] = { 9, 0, 0, 0, 0, 0, 0, 0 };
    VERIFIER(!lire_description_glisser(genre_inconnu, sizeof genre_inconnu, &lue));
    // Zéro dans un texte, longueur au-delà du maximum
    const uint8_t avec_zero[] = { 1, 0, 0, 0, 2, 0, 'a', 0, 0, 0 };
    VERIFIER(!lire_description_glisser(avec_zero, sizeof avec_zero, &lue));
    uint8_t trop_long[4 + 2 + TAILLE_MAX_TEXTE_DESCRIPTION + 2] = { 1, 0, 0, 0 };
    trop_long[4] = (uint8_t)(TAILLE_MAX_TEXTE_DESCRIPTION & 0xFF);
    trop_long[5] = (uint8_t)(TAILLE_MAX_TEXTE_DESCRIPTION >> 8);
    memset(trop_long + 6, 'a', TAILLE_MAX_TEXTE_DESCRIPTION);
    VERIFIER(!lire_description_glisser(trop_long, sizeof trop_long, &lue));
    // Le tampon trop petit est refusé à l'écriture
    d.genre = 1;
    VERIFIER(ecrire_description_glisser(&d, message, 10) == 0);
}

// Une annonce du presse-papiers ne peut pas prendre un numéro de glisser
static void tester_annonce_sans_numero_de_glisser(void)
{
    AnnoncePressePapiers annonce = { .numero = NUMERO_GLISSER | 1 };
    uint8_t message[TAILLE_MAX_ANNONCE_PRESSE_PAPIERS];
    VERIFIER(ecrire_annonce_presse_papiers(&annonce, message, sizeof message) == 0);
    const uint8_t recue[] = { 1, 0, 0, 0x80, 0 };
    AnnoncePressePapiers lue;
    VERIFIER(!lire_annonce_presse_papiers(recue, sizeof recue, &lue));
    // Les demandes, elles, visent une annonce ou un glisser
    DemandeFichier demande = { NUMERO_GLISSER | 1, 4, 0, 0, 1024 };
    DemandeFichier demande_lue;
    VERIFIER(ecrire_demande_fichier(&demande, message, sizeof message) == TAILLE_DEMANDE_FICHIER &&
             lire_demande_fichier(message, TAILLE_DEMANDE_FICHIER, &demande_lue) &&
             demande_lue.numero_annonce == (NUMERO_GLISSER | 1));
}

int main(void)
{
    tester_debut();
    tester_position();
    tester_effet_et_fin();
    tester_image();
    tester_description();
    tester_annonce_sans_numero_de_glisser();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs ? 1 : 0;
}
