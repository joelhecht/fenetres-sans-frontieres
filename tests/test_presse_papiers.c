// Tests des messages du presse-papiers partagé : annonce, demande, morceaux du contenu et leur reconstitution, et
// refus des messages mal formés.
#define _CRT_SECURE_NO_WARNINGS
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

static void tester_annonce(void)
{
    AnnoncePressePapiers annonce = { .numero = 0x01020304, .nb_formats = 2 };
    strcpy_s(annonce.formats[0], TAILLE_MAX_NOM_FORMAT, FORMAT_TEXTE);
    strcpy_s(annonce.formats[1], TAILLE_MAX_NOM_FORMAT, "text/html");
    uint8_t message[TAILLE_MAX_ANNONCE_PRESSE_PAPIERS];
    size_t taille = ecrire_annonce_presse_papiers(&annonce, message, sizeof message);
    VERIFIER(taille == 5 + 1 + strlen(FORMAT_TEXTE) + 1 + 9);
    VERIFIER(message[0] == 4 && message[3] == 1 && message[4] == 2);
    AnnoncePressePapiers lue;
    VERIFIER(lire_annonce_presse_papiers(message, taille, &lue) && lue.numero == 0x01020304 && lue.nb_formats == 2 &&
             strcmp(lue.formats[0], FORMAT_TEXTE) == 0 && strcmp(lue.formats[1], "text/html") == 0);
    VERIFIER(annonce_contient(&lue, "text/html") && !annonce_contient(&lue, "image/png"));
    // Tronquée ou suivie d'octets en trop
    VERIFIER(!lire_annonce_presse_papiers(message, taille - 1, &lue));
    VERIFIER(!lire_annonce_presse_papiers(message, taille + 1, &lue));
    VERIFIER(!lire_annonce_presse_papiers(message, 4, &lue));
    // Tampon d'écriture trop petit
    VERIFIER(ecrire_annonce_presse_papiers(&annonce, message, taille - 1) == 0);

    // Aucun format : le presse-papiers de l'émetteur ne contient rien de transportable
    AnnoncePressePapiers vide = { .numero = 7 };
    taille = ecrire_annonce_presse_papiers(&vide, message, sizeof message);
    VERIFIER(taille == 5 && lire_annonce_presse_papiers(message, taille, &lue) && lue.numero == 7 &&
             lue.nb_formats == 0);

    // Trop de formats annoncés
    message[4] = MAX_FORMATS_PRESSE_PAPIERS + 1;
    VERIFIER(!lire_annonce_presse_papiers(message, sizeof message, &lue));

    // Noms invalides : vide, trop long, caractère de commande, espace, octet hors de l'ASCII
    const uint8_t nom_vide[] = { 1, 0, 0, 0, 1, 0 };
    VERIFIER(!lire_annonce_presse_papiers(nom_vide, sizeof nom_vide, &lue));
    uint8_t nom_long[5 + 1 + TAILLE_MAX_NOM_FORMAT] = { 1, 0, 0, 0, 1, TAILLE_MAX_NOM_FORMAT };
    memset(nom_long + 6, 'x', TAILLE_MAX_NOM_FORMAT);
    VERIFIER(!lire_annonce_presse_papiers(nom_long, sizeof nom_long, &lue));
    const uint8_t commande[] = { 1, 0, 0, 0, 1, 2, 'a', '\n' };
    VERIFIER(!lire_annonce_presse_papiers(commande, sizeof commande, &lue));
    const uint8_t espace[] = { 1, 0, 0, 0, 1, 2, 'a', ' ' };
    VERIFIER(!lire_annonce_presse_papiers(espace, sizeof espace, &lue));
    const uint8_t accent[] = { 1, 0, 0, 0, 1, 2, 0xC3, 0xA9 };
    VERIFIER(!lire_annonce_presse_papiers(accent, sizeof accent, &lue));
    // Le nom le plus long admis
    uint8_t nom_max[5 + 1 + TAILLE_MAX_NOM_FORMAT - 1] = { 1, 0, 0, 0, 1, TAILLE_MAX_NOM_FORMAT - 1 };
    memset(nom_max + 6, 'x', TAILLE_MAX_NOM_FORMAT - 1);
    VERIFIER(lire_annonce_presse_papiers(nom_max, sizeof nom_max, &lue) &&
             strlen(lue.formats[0]) == TAILLE_MAX_NOM_FORMAT - 1);
    // Refusés aussi à l'écriture
    AnnoncePressePapiers mauvaise = { .numero = 1, .nb_formats = 1 };
    strcpy_s(mauvaise.formats[0], TAILLE_MAX_NOM_FORMAT, "text plain");
    VERIFIER(ecrire_annonce_presse_papiers(&mauvaise, message, sizeof message) == 0);
    mauvaise.nb_formats = MAX_FORMATS_PRESSE_PAPIERS + 1;
    VERIFIER(ecrire_annonce_presse_papiers(&mauvaise, message, sizeof message) == 0);
}

static void tester_demande(void)
{
    DemandePressePapiers demande = { .numero_annonce = 12, .numero = 345 };
    strcpy_s(demande.format, TAILLE_MAX_NOM_FORMAT, FORMAT_TEXTE);
    uint8_t message[TAILLE_MAX_DEMANDE_PRESSE_PAPIERS];
    size_t taille = ecrire_demande_presse_papiers(&demande, message, sizeof message);
    VERIFIER(taille == 9 + strlen(FORMAT_TEXTE));
    DemandePressePapiers lue;
    VERIFIER(lire_demande_presse_papiers(message, taille, &lue) && lue.numero_annonce == 12 && lue.numero == 345 &&
             strcmp(lue.format, FORMAT_TEXTE) == 0);
    VERIFIER(!lire_demande_presse_papiers(message, taille - 1, &lue));
    VERIFIER(!lire_demande_presse_papiers(message, taille + 1, &lue));
    VERIFIER(!lire_demande_presse_papiers(message, 8, &lue));
    VERIFIER(ecrire_demande_presse_papiers(&demande, message, taille - 1) == 0);
}

// Morceau CONTENU_FOURNI : les taille premiers octets du texte, à la position donnée d'un contenu de total octets
static size_t ecrire_morceau(uint8_t *message, uint32_t numero, uint32_t total, uint32_t position, const char *texte,
                             uint32_t taille)
{
    ecrire_entete_contenu_presse_papiers(numero, CONTENU_FOURNI, total, position, message);
    memcpy(message + TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, texte, taille);
    return TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + taille;
}

static void tester_contenu(void)
{
    uint8_t message[TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + 16];
    MorceauPressePapiers m;
    size_t taille = ecrire_morceau(message, 345, 9, 4, "Noël", 5);
    VERIFIER(message[4] == CONTENU_FOURNI && message[5] == 9 && message[9] == 4);
    VERIFIER(lire_contenu_presse_papiers(message, taille, &m) && m.numero_demande == 345 &&
             m.etat == CONTENU_FOURNI && m.taille_totale == 9 && m.position == 4 && m.taille_morceau == 5 &&
             memcmp(m.morceau, "Noël", 5) == 0);
    // Morceau qui dépasse la fin du contenu
    taille = ecrire_morceau(message, 345, 9, 5, "Noël", 5);
    VERIFIER(!lire_contenu_presse_papiers(message, taille, &m));
    taille = ecrire_morceau(message, 345, 9, 10, "", 0);
    VERIFIER(!lire_contenu_presse_papiers(message, taille, &m));
    // Contenu trop grand
    ecrire_entete_contenu_presse_papiers(345, CONTENU_FOURNI, TAILLE_MAX_CONTENU_PRESSE_PAPIERS + 1, 0, message);
    VERIFIER(!lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, &m));
    ecrire_entete_contenu_presse_papiers(345, CONTENU_FOURNI, TAILLE_MAX_CONTENU_PRESSE_PAPIERS, 0, message);
    VERIFIER(lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, &m));
    // Morceau plus grand que la taille d'un morceau : refusé avant même de regarder son contenu
    VERIFIER(!lire_contenu_presse_papiers(message,
                                          TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + TAILLE_MORCEAU_PRESSE_PAPIERS + 1, &m));
    // Indisponible : sans morceau, taille et position nulles
    ecrire_entete_contenu_presse_papiers(346, CONTENU_INDISPONIBLE, 0, 0, message);
    VERIFIER(lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, &m) &&
             m.numero_demande == 346 && m.etat == CONTENU_INDISPONIBLE);
    VERIFIER(!lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + 1, &m));
    ecrire_entete_contenu_presse_papiers(346, CONTENU_INDISPONIBLE, 3, 0, message);
    VERIFIER(!lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, &m));
    // État inconnu, message trop court
    ecrire_entete_contenu_presse_papiers(346, 2, 0, 0, message);
    VERIFIER(!lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, &m));
    VERIFIER(!lire_contenu_presse_papiers(message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS - 1, &m));
}

static void tester_reconstitution(void)
{
    uint8_t message[TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + 16];
    MorceauPressePapiers m;
    // Deux morceaux dans l'ordre
    ContenuEnCours c = { .numero_demande = 7 };
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 7, 9, 0, "Joël", 5), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_ATTENDU && c.recu == 5);
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 7, 9, 5, "Noël", 4), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_DERNIER && c.recu == 9 && memcmp(c.donnees, "JoëlNoë", 9) == 0);
    liberer_contenu(&c);
    VERIFIER(c.donnees == NULL);

    // Contenu vide : un seul morceau vide
    c = (ContenuEnCours){ .numero_demande = 8 };
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 8, 0, 0, "", 0), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_DERNIER && c.donnees != NULL && c.taille_totale == 0);
    liberer_contenu(&c);

    // Morceau hors d'ordre : le contenu est abandonné
    c = (ContenuEnCours){ .numero_demande = 9 };
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 9, 9, 0, "Joël", 5), &m);
    ajouter_morceau(&c, &m);
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 9, 9, 6, "oël", 3), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_REFUSE && c.donnees == NULL);
    // Un morceau du milieu sans début
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_REFUSE);

    // Taille totale qui change en cours de route
    c = (ContenuEnCours){ .numero_demande = 10 };
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 10, 9, 0, "Joël", 5), &m);
    ajouter_morceau(&c, &m);
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 10, 10, 5, "Noël", 5), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_REFUSE && c.donnees == NULL);

    // Morceau vide au milieu d'un contenu qui n'est pas vide : il ne ferait pas avancer
    c = (ContenuEnCours){ .numero_demande = 11 };
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 11, 9, 0, "Joël", 5), &m);
    ajouter_morceau(&c, &m);
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 11, 9, 5, "", 0), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_REFUSE);

    // Autre demande
    c = (ContenuEnCours){ .numero_demande = 12 };
    lire_contenu_presse_papiers(message, ecrire_morceau(message, 13, 9, 0, "Joël", 5), &m);
    VERIFIER(ajouter_morceau(&c, &m) == MORCEAU_REFUSE && c.donnees == NULL);
}

static void tester_chemins(void)
{
#define VALIDE(c) chemin_relatif_valide(c, strlen(c))
    VERIFIER(VALIDE("a.txt") && VALIDE("dossier/sous-dossier/été.txt") && VALIDE("..a") && VALIDE("a..") &&
             VALIDE(".cache/x"));
    VERIFIER(!VALIDE("") && !VALIDE("/a") && !VALIDE("a/") && !VALIDE("a//b") && !VALIDE(".") && !VALIDE("..") &&
             !VALIDE("a/../b") && !VALIDE("../a") && !VALIDE("a/.") && !VALIDE("a\\b") && !VALIDE("C:/a") &&
             !VALIDE("a:flux") && !VALIDE("a\tb") && !VALIDE("a\x7f"));
    char long_chemin[TAILLE_MAX_CHEMIN_FICHIER + 1];
    memset(long_chemin, 'x', sizeof long_chemin);
    VERIFIER(chemin_relatif_valide(long_chemin, TAILLE_MAX_CHEMIN_FICHIER - 1));
    VERIFIER(!chemin_relatif_valide(long_chemin, TAILLE_MAX_CHEMIN_FICHIER));
#undef VALIDE
}

static void tester_liste_fichiers(void)
{
    FichierCopie fichiers[] = {
        { "Photos", 1, 0, 1700000000000000, "C/Users/Joël/Photos" },
        { "Photos/Noël.jpg", 0, 5000000000ull, -1 },
        { "lisez-moi.txt", 0, 0, 0 },
    };
    size_t taille = taille_liste_fichiers(fichiers, 3);
    VERIFIER(taille == 4 + (2 + 6 + 19 + 20) + (2 + 16 + 19) + (2 + 13 + 19));
    uint8_t message[256];
    VERIFIER(ecrire_liste_fichiers(fichiers, 3, message, sizeof message) == taille);
    FichierCopie *lus;
    uint32_t nombre;
    VERIFIER(lire_liste_fichiers(message, taille, &lus, &nombre) && nombre == 3);
    if (nombre == 3) {
        VERIFIER(strcmp(lus[0].chemin, "Photos") == 0 && lus[0].dossier == 1 && lus[0].taille == 0 &&
                 lus[0].date_ecriture == 1700000000000000);
        VERIFIER(lus[0].chemin_source && strcmp(lus[0].chemin_source, "C/Users/Joël/Photos") == 0 &&
                 !lus[1].chemin_source);
        VERIFIER(strcmp(lus[1].chemin, "Photos/Noël.jpg") == 0 && lus[1].dossier == 0 &&
                 lus[1].taille == 5000000000ull && lus[1].date_ecriture == -1);
        VERIFIER(strcmp(lus[2].chemin, "lisez-moi.txt") == 0 && !lus[2].chemin_source);
    }
    liberer_liste_fichiers(lus, nombre);
    // Tronquée, octets en trop, nombre exagéré
    VERIFIER(!lire_liste_fichiers(message, taille - 1, &lus, &nombre) && lus == NULL);
    VERIFIER(!lire_liste_fichiers(message, taille + 1, &lus, &nombre));
    message[0] = 200;
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
    message[0] = 3;
    // Liste vide
    VERIFIER(ecrire_liste_fichiers(fichiers, 0, message, sizeof message) == 4 &&
             lire_liste_fichiers(message, 4, &lus, &nombre) && nombre == 0);
    liberer_liste_fichiers(lus, nombre);

    // Chemin qui remonte hors de l'endroit où l'on colle : refusé à l'écriture comme à la lecture
    FichierCopie remonte[] = { { "../Windows/x.dll", 0, 1, 0 } };
    VERIFIER(ecrire_liste_fichiers(remonte, 1, message, sizeof message) == 0);
    FichierCopie sain[] = { { "aa/Windows/x.dll", 0, 1, 0 } };
    taille = ecrire_liste_fichiers(sain, 1, message, sizeof message);
    message[6] = '.';
    message[7] = '.';
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
    // Zéro dans le chemin, dossier avec une taille, drapeau de dossier inconnu
    taille = ecrire_liste_fichiers(sain, 1, message, sizeof message);
    message[8] = 0;
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
    FichierCopie dossier[] = { { "d", 1, 0, 0 } };
    taille = ecrire_liste_fichiers(dossier, 1, message, sizeof message);
    message[4 + 2 + 1 + 1] = 1;  // taille non nulle
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
    taille = ecrire_liste_fichiers(dossier, 1, message, sizeof message);
    message[4 + 2 + 1] = 2;
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
    FichierCopie dossier_plein[] = { { "d", 1, 5, 0 } };
    VERIFIER(ecrire_liste_fichiers(dossier_plein, 1, message, sizeof message) == 0);

    // Chemin d'origine : mêmes refus que chemin, et au premier niveau seulement
    FichierCopie origines[] = { { "x", 0, 1, 0, "C/../x" },
                                { "x", 0, 1, 0, "C:/x" },
                                { "d/x", 0, 1, 0, "C/d/x" } };
    for (int i = 0; i < 3; i++)
        VERIFIER(ecrire_liste_fichiers(&origines[i], 1, message, sizeof message) == 0);
    // Reçu malgré tout : la liste est refusée
    FichierCopie origine[] = { { "x", 0, 1, 0, "C/r/x" } };
    taille = ecrire_liste_fichiers(origine, 1, message, sizeof message);
    VERIFIER(taille == 4 + 2 + 1 + 19 + 5);
    message[taille - 4] = ':';
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
    // Longueur du chemin d'origine au-delà du message
    taille = ecrire_liste_fichiers(origine, 1, message, sizeof message);
    message[taille - 7] = 6;
    VERIFIER(!lire_liste_fichiers(message, taille, &lus, &nombre));
}

static void tester_demande_fichier(void)
{
    DemandeFichier demande = { 3, 77, 12, 0x123456789ull, TAILLE_MAX_TRANCHE_FICHIER };
    uint8_t message[TAILLE_DEMANDE_FICHIER + 1];
    VERIFIER(ecrire_demande_fichier(&demande, message, sizeof message) == TAILLE_DEMANDE_FICHIER);
    DemandeFichier lue;
    VERIFIER(lire_demande_fichier(message, TAILLE_DEMANDE_FICHIER, &lue) && lue.numero_annonce == 3 &&
             lue.numero == 77 && lue.rang == 12 && lue.position == 0x123456789ull &&
             lue.taille == TAILLE_MAX_TRANCHE_FICHIER);
    VERIFIER(!lire_demande_fichier(message, TAILLE_DEMANDE_FICHIER - 1, &lue));
    VERIFIER(!lire_demande_fichier(message, TAILLE_DEMANDE_FICHIER + 1, &lue));
    // Tranche nulle ou trop grande
    demande.taille = 0;
    VERIFIER(ecrire_demande_fichier(&demande, message, sizeof message) == 0);
    demande.taille = TAILLE_MAX_TRANCHE_FICHIER + 1;
    VERIFIER(ecrire_demande_fichier(&demande, message, sizeof message) == 0);
    message[20] = 0xFF;
    message[23] = 0xFF;
    VERIFIER(!lire_demande_fichier(message, TAILLE_DEMANDE_FICHIER, &lue));
}

static void tester_renvoi(void)
{
    TrancheModifiee t = { 0x80000003u, 77, 12, 0x123456789ull, -5, 0x223456789ull, 1700000000000001, 0x1FFull, NULL, 3 }, lue;
    uint8_t message[TAILLE_ENTETE_TRANCHE_MODIFIEE + 3];
    ecrire_entete_tranche_modifiee(&t, message);
    memcpy(message + TAILLE_ENTETE_TRANCHE_MODIFIEE, "abc", 3);
    VERIFIER(lire_tranche_modifiee(message, sizeof message, &lue) && lue.numero_annonce == t.numero_annonce &&
             lue.numero == 77 && lue.rang == 12 && lue.taille_connue == t.taille_connue && lue.date_connue == -5 &&
             lue.taille_totale == t.taille_totale && lue.date_ecriture == t.date_ecriture && lue.position == 0x1FF &&
             lue.taille == 3 && !memcmp(lue.octets, "abc", 3));
    VERIFIER(!lire_tranche_modifiee(message, TAILLE_ENTETE_TRANCHE_MODIFIEE - 1, &lue));
    // Vide alors que le fichier ne l'est pas, ou plus longue que lui
    VERIFIER(!lire_tranche_modifiee(message, TAILLE_ENTETE_TRANCHE_MODIFIEE, &lue));
    t.taille_totale = 0x1FF + 2;
    ecrire_entete_tranche_modifiee(&t, message);
    VERIFIER(!lire_tranche_modifiee(message, sizeof message, &lue));

    uint8_t reponse[TAILLE_REPONSE_RENVOI];
    uint32_t numero, rang;
    EtatRenvoi etat;
    ecrire_reponse_renvoi(9, RENVOI_ORIGINAL_CHANGE, 70000, reponse);
    VERIFIER(lire_reponse_renvoi(reponse, sizeof reponse, &numero, &etat, &rang) && numero == 9 &&
             etat == RENVOI_ORIGINAL_CHANGE && rang == 70000);
    reponse[4] = RENVOI_EXISTE_DEJA;
    VERIFIER(lire_reponse_renvoi(reponse, sizeof reponse, &numero, &etat, &rang));
    reponse[4] = RENVOI_LIAISON_COUPEE;
    VERIFIER(!lire_reponse_renvoi(reponse, sizeof reponse, &numero, &etat, &rang));
    reponse[4] = RENVOI_CONTENU_INCONNU + 1;
    VERIFIER(!lire_reponse_renvoi(reponse, sizeof reponse, &numero, &etat, &rang));

    ElementCree e = { 0x80000004u, 78, 13, 1, "Noël été" }, cree;
    uint8_t creation[TAILLE_MAX_ELEMENT_CREE + 1];
    size_t n = ecrire_element_cree(&e, creation);
    VERIFIER(n == 13 + strlen(e.nom) && lire_element_cree(creation, n, &cree) && cree.numero_annonce == e.numero_annonce &&
             cree.numero == 78 && cree.rang_dossier == 13 && cree.dossier == 1 && !strcmp(cree.nom, e.nom));
    VERIFIER(!lire_element_cree(creation, 13, &cree));  // sans nom
    // Un seul élément de chemin, qui ne remonte pas
    const char *noms_refuses[] = { "..", ".", "a/b", "a\\b", "C:x", "/x" };
    for (size_t i = 0; i < sizeof noms_refuses / sizeof *noms_refuses; i++) {
        strcpy(e.nom, noms_refuses[i]);
        VERIFIER(!lire_element_cree(creation, ecrire_element_cree(&e, creation), &cree));
    }
    memset(e.nom, 'n', sizeof e.nom - 1);
    e.nom[sizeof e.nom - 1] = 0;
    VERIFIER((n = ecrire_element_cree(&e, creation)) == TAILLE_MAX_ELEMENT_CREE - 1 && lire_element_cree(creation, n, &cree));
    creation[n] = 'n';
    VERIFIER(!lire_element_cree(creation, n + 1, &cree));

    ElementDeplace d = { 0x80000005u, 79, 14, 6, MEME_DOSSIER, "Été 2026.txt" }, deplace;
    uint8_t deplacement[TAILLE_MAX_ELEMENT_DEPLACE];
    n = ecrire_element_deplace(&d, deplacement);
    VERIFIER(n == 20 + strlen(d.nom) && lire_element_deplace(deplacement, n, &deplace) &&
             deplace.numero_annonce == d.numero_annonce && deplace.numero == 79 && deplace.rang == 14 &&
             deplace.numero_dossier == 6 && deplace.rang_dossier == MEME_DOSSIER && !strcmp(deplace.nom, d.nom));
    VERIFIER(!lire_element_deplace(deplacement, 20, &deplace) && !lire_element_deplace(deplacement, 19, &deplace));
    strcpy(d.nom, "a/b");
    VERIFIER(!lire_element_deplace(deplacement, ecrire_element_deplace(&d, deplacement), &deplace));
    ElementEfface f = { 8, 80, 15, 0x423456789ull, -9 }, efface;
    uint8_t effacement[TAILLE_ELEMENT_EFFACE];
    ecrire_element_efface(&f, effacement);
    VERIFIER(lire_element_efface(effacement, sizeof effacement, &efface) && efface.numero_annonce == 8 &&
             efface.numero == 80 && efface.rang == 15 && efface.taille_connue == f.taille_connue &&
             efface.date_connue == -9);
    VERIFIER(!lire_element_efface(effacement, sizeof effacement - 1, &efface));

    VersionOriginal v = { 4, 5, 0x323456789ull, -7 }, relue;
    uint8_t version[TAILLE_VERSION_ORIGINAL];
    ecrire_version_original(&v, version);
    VERIFIER(lire_version_original(version, sizeof version, &relue) && relue.numero_annonce == 4 && relue.rang == 5 &&
             relue.taille == v.taille && relue.date_ecriture == -7);
    VERIFIER(!lire_version_original(version, sizeof version - 1, &relue));

    TenueOriginal tenue = { 6, 7, INTERDIT_EFFACER }, lue_tenue;
    uint8_t message_tenue[TAILLE_TENUE_ORIGINAL];
    ecrire_tenue_original(&tenue, message_tenue);
    VERIFIER(lire_tenue_original(message_tenue, sizeof message_tenue, &lue_tenue) && lue_tenue.numero_annonce == 6 &&
             lue_tenue.rang == 7 && lue_tenue.interdits == INTERDIT_EFFACER);
    VERIFIER(!lire_tenue_original(message_tenue, sizeof message_tenue - 1, &lue_tenue));
    tenue.interdits = 4;
    ecrire_tenue_original(&tenue, message_tenue);
    VERIFIER(!lire_tenue_original(message_tenue, sizeof message_tenue, &lue_tenue));
}

int main(void)
{
    tester_renvoi();
    tester_chemins();
    tester_liste_fichiers();
    tester_demande_fichier();
    tester_annonce();
    tester_demande();
    tester_contenu();
    tester_reconstitution();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs ? 1 : 0;
}
