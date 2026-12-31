// Tests du protocole entre les postes : en-têtes, bonjour, état, identité, icône et commandes des fenêtres, curseur
// et images en tuiles, en-tête des paquets vidéo.
#include "protocole.h"
#include "tuiles.h"
#include "video.h"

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

static int memes_fiches(const FichePoste *a, const FichePoste *b)
{
    return comparer_versions(a, b) == 0 && a->systeme == b->systeme && a->processeur == b->processeur &&
           a->echange_mise_a_jour == b->echange_mise_a_jour;
}

static void tester_fiche(void)
{
    const FichePoste fiche = { 0, 10, 258, SYSTEME_LINUX, PROCESSEUR_ARM64, 3 };
    FichePoste lue;
    uint8_t octets[TAILLE_FICHE + 3];
    memset(octets, 0xEE, sizeof octets);
    ecrire_fiche(&fiche, octets);
    // Ce qui suit la fiche n'en fait pas partie
    VERIFIER(lire_fiche(octets, sizeof octets, &lue) == TAILLE_FICHE && memes_fiches(&lue, &fiche));
    // Champs ajoutés par une version ultérieure : sautés
    octets[0] = TAILLE_FICHE - 2 + 3;
    VERIFIER(lire_fiche(octets, sizeof octets, &lue) == TAILLE_FICHE + 3 && memes_fiches(&lue, &fiche));
    // Plus longue que ce qui est reçu, trop courte, tronquée, sans système : refusée, et vide
    octets[0] = TAILLE_FICHE - 2 + 4;
    VERIFIER(lire_fiche(octets, sizeof octets, &lue) == 0 && !fiche_connue(&lue));
    octets[0] = TAILLE_FICHE - 3;
    VERIFIER(lire_fiche(octets, sizeof octets, &lue) == 0 && !fiche_connue(&lue));
    octets[0] = TAILLE_FICHE - 2;
    VERIFIER(lire_fiche(octets, TAILLE_FICHE - 1, &lue) == 0 && !fiche_connue(&lue));
    VERIFIER(lire_fiche(octets, 0, &lue) == 0);
    octets[8] = SYSTEME_INCONNU;
    VERIFIER(lire_fiche(octets, TAILLE_FICHE, &lue) == 0 && !fiche_connue(&lue));

    const FichePoste a = { 0, 9, 0, SYSTEME_WINDOWS, PROCESSEUR_X64 }, b = { 0, 10, 0, SYSTEME_LINUX, PROCESSEUR_X64 },
                     c = { 1, 0, 0, SYSTEME_WINDOWS, PROCESSEUR_X64 }, d = { 0, 9, 1, SYSTEME_WINDOWS, PROCESSEUR_X64 };
    VERIFIER(comparer_versions(&a, &b) < 0 && comparer_versions(&b, &a) > 0 && comparer_versions(&b, &c) < 0);
    VERIFIER(comparer_versions(&a, &d) < 0 && comparer_versions(&d, &b) < 0 && comparer_versions(&a, &a) == 0);

    char texte[TAILLE_TEXTE_FICHE];
    decrire_fiche(&fiche, texte);
    VERIFIER(strcmp(texte, "version 0.10.258, Linux ARM64, échange de mise à jour 3") == 0);
    decrire_fiche(&lue, texte);
    VERIFIER(strcmp(texte, "version inconnue") == 0);
    // Système et processeur qu'une version ultérieure aurait ajoutés, numéro le plus long
    decrire_fiche(&(FichePoste){ 65535, 65535, 65535, 9, 9, 255 }, texte);
    VERIFIER(strcmp(texte, "version 65535.65535.65535, système inconnu processeur inconnu, "
                           "échange de mise à jour 255") == 0);
    const FichePoste ici = fiche_de_ce_programme();
    VERIFIER(fiche_connue(&ici) && ici.processeur != PROCESSEUR_INCONNU);
}

static void tester_entete_et_bonjour(void)
{
    uint8_t entete[TAILLE_ENTETE_MESSAGE];
    uint16_t type;
    uint32_t longueur;
    ecrire_entete_message(entete, MESSAGE_IMAGE, 123456);
    VERIFIER(entete[0] == 4 && entete[1] == 0 && entete[2] == 0x40 && entete[3] == 0xE2 && entete[4] == 0x01);
    VERIFIER(lire_entete_message(entete, &type, &longueur) && type == MESSAGE_IMAGE && longueur == 123456);
    ecrire_entete_message(entete, MESSAGE_IMAGE, TAILLE_MAX_MESSAGE + 1);
    VERIFIER(!lire_entete_message(entete, &type, &longueur));

    uint8_t bonjour[TAILLE_MAX_BONJOUR];
    uint32_t version = 0;
    ReglagePlacement place = { COTE_DESSOUS, ALIGNE_FIN, 1797000000123ull, -165 }, lue = { (CoteAutre)9 };
    const ReglagePlacement aucune = { COTE_NON_PRECISE, ALIGNE_DEBUT, 0 };
    char nom[TAILLE_MAX_NOM_POSTE];
    const SessionsBonjour sessions = { 0x0123456789ABCDEFull, 0xFEDCBA9876543210ull, 50123 };
    SessionsBonjour sessions_lues = { 7, 7, 7 };
    const FichePoste fiche = { 0, 10, 2, SYSTEME_LINUX, PROCESSEUR_ARM64, 5 };
    FichePoste fiche_lue;
    size_t taille_bonjour = ecrire_bonjour(&fiche, &place, &sessions, "PC-FIXE", bonjour, sizeof bonjour);
    VERIFIER(taille_bonjour == 56 + 7);
    VERIFIER(lire_bonjour(bonjour, taille_bonjour, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             memes_fiches(&fiche_lue, &fiche) &&
             version == VERSION_PROTOCOLE && lue.cote == COTE_DESSOUS && lue.alignement == ALIGNE_FIN &&
             lue.date == place.date && lue.ecart == -165 && sessions_lues.emetteur == sessions.emetteur &&
             sessions_lues.poursuivie == sessions.poursuivie && strcmp(nom, "PC-FIXE") == 0);
    VERIFIER(sessions_lues.port == 50123);
    VERIFIER(!lire_bonjour(bonjour, taille_bonjour + 1, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom));
    VERIFIER(!lire_bonjour(bonjour, taille_bonjour - 1, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom));
    VERIFIER(ecrire_bonjour(&fiche, &place, &sessions, "PC-FIXE", bonjour, taille_bonjour - 1) == 0);
    // Fiche allongée par une version ultérieure de même protocole : la suite se lit à sa place
    uint8_t allonge[TAILLE_MAX_BONJOUR + 3] = { 0 };
    memcpy(allonge, bonjour, 4 + TAILLE_FICHE);
    allonge[4] += 3;
    memcpy(allonge + 4 + TAILLE_FICHE + 3, bonjour + 4 + TAILLE_FICHE, taille_bonjour - 4 - TAILLE_FICHE);
    VERIFIER(lire_bonjour(allonge, taille_bonjour + 3, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             memes_fiches(&fiche_lue, &fiche) && lue.date == place.date && strcmp(nom, "PC-FIXE") == 0);
    // Fiche mal formée dans ce protocole : le bonjour est refusé
    allonge[4] = 1;
    VERIFIER(!lire_bonjour(allonge, taille_bonjour + 3, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom));
    // Placement libre : son décalage passe
    const ReglagePlacement libre = { COTE_LIBRE, ALIGNE_DEBUT, 1797000000124ull, 0, 1920, -56 };
    taille_bonjour = ecrire_bonjour(&fiche, &libre, &sessions, "PC-FIXE", bonjour, sizeof bonjour);
    VERIFIER(lire_bonjour(bonjour, taille_bonjour, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             lue.cote == COTE_LIBRE && lue.decalage_x == 1920 && lue.decalage_y == -56 && lue.date == libre.date);
    uint8_t message_place[TAILLE_PLACEMENT];
    ecrire_placement(&libre, message_place);
    lire_placement(message_place, &lue);
    VERIFIER(memes_placements(&lue, &libre) && lue.date == libre.date);
    // Nom trop long : refusé à l'écriture
    char long_nom[TAILLE_MAX_NOM_POSTE + 1];
    memset(long_nom, 'X', TAILLE_MAX_NOM_POSTE);
    long_nom[TAILLE_MAX_NOM_POSTE] = 0;
    VERIFIER(ecrire_bonjour(&fiche, &aucune, &sessions, long_nom, bonjour, sizeof bonjour) == 0);
    // Tampon de lecture du nom trop petit
    VERIFIER(!lire_bonjour(bonjour, taille_bonjour, &version, &fiche_lue, &lue, &sessions_lues, nom, 4));
    // Réduit à sa version : refusé dans ce protocole
    VERIFIER(!lire_bonjour(bonjour, 4, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom));
    // Protocole plus récent, d'une autre forme après la fiche : sa version et sa fiche se lisent, rien d'autre
    bonjour[0] = (uint8_t)(VERSION_PROTOCOLE + 1);
    VERIFIER(lire_bonjour(bonjour, 4 + TAILLE_FICHE + 5, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             version == VERSION_PROTOCOLE + 1 && memes_fiches(&fiche_lue, &fiche) && lue.cote == COTE_NON_PRECISE &&
             lue.date == 0 && sessions_lues.emetteur == 0 && nom[0] == 0);
    // Sa fiche est mal formée ou manque : la version se lit quand même, pour signaler l'écart
    VERIFIER(lire_bonjour(bonjour, 4 + TAILLE_FICHE - 1, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             version == VERSION_PROTOCOLE + 1 && !fiche_connue(&fiche_lue));
    // Protocole d'avant la fiche, réduit à sa version ou entier : ce qui la suit n'est pas une fiche
    bonjour[0] = PREMIER_PROTOCOLE_AVEC_FICHE - 1;
    VERIFIER(lire_bonjour(bonjour, 4, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             version == PREMIER_PROTOCOLE_AVEC_FICHE - 1 && !fiche_connue(&fiche_lue));
    VERIFIER(lire_bonjour(bonjour, taille_bonjour, &version, &fiche_lue, &lue, &sessions_lues, nom, sizeof nom) &&
             version == PREMIER_PROTOCOLE_AVEC_FICHE - 1 && !fiche_connue(&fiche_lue) &&
             lue.cote == COTE_NON_PRECISE && sessions_lues.poursuivie == 0 && nom[0] == 0);
}

static void tester_reconnaissance(void)
{
    uint8_t message[TAILLE_MAX_RECONNAISSANCE + 4];
    char nom[TAILLE_MAX_NOM_POSTE];
    int connu = -1;
    size_t taille = ecrire_reconnaissance(1, "PC-FIXE", message, sizeof message);
    VERIFIER(taille == 2 + 7 && message[0] == 1 && message[1] == 7);
    VERIFIER(lire_reconnaissance(message, taille, &connu, nom, sizeof nom) && connu == 1 &&
             strcmp(nom, "PC-FIXE") == 0);
    taille = ecrire_reconnaissance(RECONNU_NON_ATTENDU, "PC-FIXE", message, sizeof message);
    VERIFIER(lire_reconnaissance(message, taille, &connu, nom, sizeof nom) && connu == RECONNU_NON_ATTENDU);
    VERIFIER(ecrire_reconnaissance(3, "PC-FIXE", message, sizeof message) == 0);
    taille = ecrire_reconnaissance(0, "Surface", message, sizeof message);
    VERIFIER(lire_reconnaissance(message, taille, &connu, nom, sizeof nom) && connu == 0);
    // Longueurs fausses, drapeau inconnu, nom vide ou avec un zéro intérieur, tampons trop petits : refusés
    VERIFIER(!lire_reconnaissance(message, taille - 1, &connu, nom, sizeof nom));
    VERIFIER(!lire_reconnaissance(message, taille + 1, &connu, nom, sizeof nom));
    VERIFIER(!lire_reconnaissance(message, 1, &connu, nom, sizeof nom));
    message[0] = 3;
    VERIFIER(!lire_reconnaissance(message, taille, &connu, nom, sizeof nom));
    message[0] = 0;
    message[4] = 0;
    VERIFIER(!lire_reconnaissance(message, taille, &connu, nom, sizeof nom));
    const uint8_t vide[2] = {0, 0};
    VERIFIER(!lire_reconnaissance(vide, sizeof vide, &connu, nom, sizeof nom));
    taille = ecrire_reconnaissance(0, "Surface", message, sizeof message);
    VERIFIER(!lire_reconnaissance(message, taille, &connu, nom, 7));
    VERIFIER(ecrire_reconnaissance(0, "Surface", message, 8) == 0);
    VERIFIER(ecrire_reconnaissance(0, "", message, sizeof message) == 0);
    char long_nom[TAILLE_MAX_NOM_POSTE + 1];
    memset(long_nom, 'X', TAILLE_MAX_NOM_POSTE);
    long_nom[TAILLE_MAX_NOM_POSTE] = 0;
    VERIFIER(ecrire_reconnaissance(0, long_nom, message, sizeof message) == 0);
}

static void tester_etat_fenetres(void)
{
    static EtatFenetres etat, relu;
    static uint8_t tampon[TAILLE_MAX_ETAT_FENETRES + 16];
    memset(&etat, 0, sizeof etat);
    etat.nb_fenetres = 2;
    etat.fenetres[0].identifiant = 0x0000123400ABCDEFull;
    Zone z0 = { -1280, 1, -100, 900 };
    etat.fenetres[0].zone = z0;
    etat.fenetres[0].cadre = (Zone){ -1400, 1, -100, 900 };
    etat.fenetres[1].identifiant = 42;
    Zone z1 = { 100, 100, 700, 500 };
    etat.fenetres[1].zone = z1;
    etat.fenetres[1].cadre = z1;
    etat.fenetres[1].forme = FORME_COINS_PETITS | FORME_SANS_LISERE;
    etat.fenetres[1].drapeaux = FENETRE_REDUITE;
    etat.fenetres[0].bords[0] = 7;
    etat.fenetres[0].bords[2] = 14;
    etat.fenetres[0].bords[3] = 255;

    size_t taille = ecrire_etat_fenetres(&etat, tampon, sizeof tampon);
    VERIFIER(taille == 4 + 2 * TAILLE_FENETRE_ETAT && TAILLE_FENETRE_ETAT == 46);
    VERIFIER(lire_etat_fenetres(tampon, taille, &relu));
    VERIFIER(etats_fenetres_egaux(&etat, &relu));
    VERIFIER(relu.fenetres[0].identifiant == 0x0000123400ABCDEFull);
    VERIFIER(relu.fenetres[0].bords[0] == 7 && relu.fenetres[0].bords[1] == 0 && relu.fenetres[0].bords[2] == 14 &&
             relu.fenetres[0].bords[3] == 255 && relu.fenetres[1].bords[0] == 0);
    // Des bords qui changent changent l'état
    relu.fenetres[0].bords[1] = 1;
    VERIFIER(!etats_fenetres_egaux(&etat, &relu));
    VERIFIER(lire_etat_fenetres(tampon, taille, &relu));
    VERIFIER(relu.fenetres[0].cadre.gauche == -1400 && relu.fenetres[0].cadre.bas == 900);
    VERIFIER(relu.fenetres[0].forme == FORME_COINS_ARRONDIS &&
             relu.fenetres[1].forme == (FORME_COINS_PETITS | FORME_SANS_LISERE));
    VERIFIER(relu.fenetres[0].drapeaux == 0 && relu.fenetres[1].drapeaux == FENETRE_REDUITE);
    // Une fenêtre qui se réduit change l'état
    relu.fenetres[0].drapeaux = FENETRE_REDUITE;
    VERIFIER(!etats_fenetres_egaux(&etat, &relu));
    VERIFIER(lire_etat_fenetres(tampon, taille, &relu));
    // La fenêtre active est marquée
    EtatFenetres active = etat;
    active.fenetres[0].drapeaux = FENETRE_ACTIVE;
    uint8_t marque[sizeof tampon];
    size_t taille_marque = ecrire_etat_fenetres(&active, marque, sizeof marque);
    VERIFIER(lire_etat_fenetres(marque, taille_marque, &relu) && relu.fenetres[0].drapeaux == FENETRE_ACTIVE);
    // Tous les drapeaux connus passent
    active.fenetres[0].drapeaux = DRAPEAUX_FENETRE;
    VERIFIER(ecrire_etat_fenetres(&active, marque, sizeof marque) == taille_marque &&
             lire_etat_fenetres(marque, taille_marque, &relu) && relu.fenetres[0].drapeaux == DRAPEAUX_FENETRE);
    VERIFIER(lire_etat_fenetres(tampon, taille, &relu));

    // Taille incohérente, nombre excessif, zone inversée : refusés sans toucher à l'état déjà connu
    VERIFIER(!lire_etat_fenetres(tampon, taille - 1, &relu));
    VERIFIER(!lire_etat_fenetres(tampon, taille + 1, &relu));
    uint8_t modifie[sizeof tampon];
    memcpy(modifie, tampon, taille);
    modifie[0] = 0xFF;
    modifie[1] = 0xFF;
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    memcpy(modifie, tampon, taille);
    // Première fenêtre : gauche (octets 12 à 15) portée au-delà de droite
    ecrire_u32_protocole(modifie + 12, 5000);
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    VERIFIER(etats_fenetres_egaux(&etat, &relu));
    // Cadre inversé (première fenêtre : gauche du cadre, octets 28 à 31, au-delà de sa droite)
    memcpy(modifie, tampon, taille);
    ecrire_u32_protocole(modifie + 28, 5000);
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    // Forme inconnue (première fenêtre : octet 44) : coins hors des trois formes, ou indicateur inconnu
    memcpy(modifie, tampon, taille);
    modifie[44] = 3;
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    modifie[44] = 8;
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    // Drapeau inconnu (première fenêtre : octet 45)
    memcpy(modifie, tampon, taille);
    modifie[45] = DRAPEAUX_FENETRE + 1;
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    // Coordonnée absurde
    memcpy(modifie, tampon, taille);
    ecrire_u32_protocole(modifie + 20, 2000000000u);
    VERIFIER(!lire_etat_fenetres(modifie, taille, &relu));
    // Aucune fenêtre : valide
    etat.nb_fenetres = 0;
    VERIFIER(ecrire_etat_fenetres(&etat, tampon, sizeof tampon) == 4);
    VERIFIER(lire_etat_fenetres(tampon, 4, &relu) && relu.nb_fenetres == 0);
}

static void tester_curseur(void)
{
    uint8_t tampon[TAILLE_CURSEUR];
    PositionCurseur c = { -1000, 512, 1 }, relu;
    VERIFIER(ecrire_curseur(&c, tampon, sizeof tampon) == TAILLE_CURSEUR);
    VERIFIER(lire_curseur(tampon, sizeof tampon, &relu) && relu.x == -1000 && relu.y == 512 && relu.visible == 1);
    tampon[8] = 2;
    VERIFIER(!lire_curseur(tampon, sizeof tampon, &relu));
    VERIFIER(!lire_curseur(tampon, sizeof tampon - 1, &relu));

    uint8_t ordre[TAILLE_CAPTURE];
    ActionCapture action;
    uint32_t numero;
    ecrire_ordre_capture(CAPTURE_FERMER, 0xFEDCBA98u, ordre);
    VERIFIER(lire_ordre_capture(ordre, sizeof ordre, &action, &numero) && action == CAPTURE_FERMER && numero == 0xFEDCBA98u);
    VERIFIER(!lire_ordre_capture(ordre, sizeof ordre - 1, &action, &numero));
    ordre[0] = 0;
    VERIFIER(!lire_ordre_capture(ordre, sizeof ordre, &action, &numero));
    ordre[0] = CAPTURE_RENONCE;
    VERIFIER(lire_ordre_capture(ordre, sizeof ordre, &action, &numero) && action == CAPTURE_RENONCE);
    ordre[0] = CAPTURE_RENONCE + 1;
    VERIFIER(!lire_ordre_capture(ordre, sizeof ordre, &action, &numero));

    uint8_t mesure_ecrite[TAILLE_MESURE];
    Mesure m = { 7, 0xFEDCBA98u, 1 }, m_relue;
    VERIFIER(ecrire_mesure(&m, mesure_ecrite, sizeof mesure_ecrite) == TAILLE_MESURE);
    VERIFIER(lire_mesure(mesure_ecrite, TAILLE_MESURE, &m_relue) && m_relue.numero == 7 &&
             m_relue.instant_us == 0xFEDCBA98u && m_relue.retour == 1);
    VERIFIER(!lire_mesure(mesure_ecrite, TAILLE_MESURE - 1, &m_relue));
    VERIFIER(ecrire_mesure(&m, mesure_ecrite, 4) == 0);
}

static void tester_souris_et_touche(void)
{
    uint8_t tampon[TAILLE_SOURIS];
    EvenementSouris s = { -4480, 1023, SOURIS_APPUI, BOUTON_DROIT, 0 }, relu;
    VERIFIER(ecrire_souris(&s, tampon, sizeof tampon) == TAILLE_SOURIS);
    VERIFIER(lire_souris(tampon, sizeof tampon, &relu) && relu.x == -4480 && relu.y == 1023 &&
             relu.action == SOURIS_APPUI && relu.bouton == BOUTON_DROIT && relu.molette == 0);
    VERIFIER(!lire_souris(tampon, sizeof tampon - 1, &relu));
    VERIFIER(ecrire_souris(&s, tampon, sizeof tampon - 1) == 0);

    EvenementSouris molette = { 10, 20, SOURIS_MOLETTE, BOUTON_AUCUN, -240 };
    ecrire_souris(&molette, tampon, sizeof tampon);
    VERIFIER(lire_souris(tampon, sizeof tampon, &relu) && relu.molette == -240 && relu.bouton == BOUTON_AUCUN);

    // Valeurs incohérentes ou hors limites, comme pourrait en contenir un message altéré
    EvenementSouris refuses[] = {
        { 0, 0, 5, BOUTON_AUCUN, 0 },                    // action inconnue
        { 0, 0, SOURIS_APPUI, BOUTON_AUCUN, 0 },         // appui sans bouton
        { 0, 0, SOURIS_RELACHEMENT, 6, 0 },              // bouton inconnu
        { 0, 0, SOURIS_DEPLACEMENT, BOUTON_GAUCHE, 0 },  // déplacement avec bouton
        { 0, 0, SOURIS_DEPLACEMENT, BOUTON_AUCUN, 120 }, // déplacement avec molette
        { 0, 0, SOURIS_MOLETTE, BOUTON_AUCUN, 0 },       // molette immobile
        { 2000000, 0, SOURIS_DEPLACEMENT, BOUTON_AUCUN, 0 },
    };
    for (size_t i = 0; i < sizeof refuses / sizeof refuses[0]; i++) {
        ecrire_souris(&refuses[i], tampon, sizeof tampon);
        relu = s;
        VERIFIER(!lire_souris(tampon, sizeof tampon, &relu) && relu.x == s.x);
    }

    uint8_t touche_ecrite[TAILLE_TOUCHE];
    EvenementTouche t = { 0xE6, 1 }, t_relue;
    VERIFIER(ecrire_touche(&t, touche_ecrite, sizeof touche_ecrite) == TAILLE_TOUCHE);
    VERIFIER(touche_ecrite[0] == 0xE6 && touche_ecrite[1] == 0 && touche_ecrite[2] == 1);
    VERIFIER(lire_touche(touche_ecrite, TAILLE_TOUCHE, &t_relue) && t_relue.usage == 0xE6 && t_relue.enfoncee == 1);
    VERIFIER(!lire_touche(touche_ecrite, TAILLE_TOUCHE + 1, &t_relue));
    touche_ecrite[2] = 2;
    VERIFIER(!lire_touche(touche_ecrite, TAILLE_TOUCHE, &t_relue));
    EvenementTouche nulle = { 0, 0 };
    ecrire_touche(&nulle, touche_ecrite, sizeof touche_ecrite);
    VERIFIER(!lire_touche(touche_ecrite, TAILLE_TOUCHE, &t_relue));

    uint8_t passage[TAILLE_PASSAGE_SOURIS];
    int sur_l_autre = -1, clavier = -1;
    VERIFIER(ecrire_passage_souris(1, 1, passage, sizeof passage) == TAILLE_PASSAGE_SOURIS && passage[0] == 1 &&
             passage[1] == 1);
    VERIFIER(lire_passage_souris(passage, sizeof passage, &sur_l_autre, &clavier) && sur_l_autre == 1 && clavier == 1);
    VERIFIER(ecrire_passage_souris(1, 0, passage, sizeof passage) &&
             lire_passage_souris(passage, sizeof passage, &sur_l_autre, &clavier) && sur_l_autre == 1 && clavier == 0);
    VERIFIER(ecrire_passage_souris(0, 0, passage, sizeof passage) &&
             lire_passage_souris(passage, sizeof passage, &sur_l_autre, &clavier) && sur_l_autre == 0);
    VERIFIER(!lire_passage_souris(passage, 1, &sur_l_autre, &clavier));
    VERIFIER(!lire_passage_souris(passage, 3, &sur_l_autre, &clavier));
    passage[0] = 2;
    VERIFIER(!lire_passage_souris(passage, sizeof passage, &sur_l_autre, &clavier));
    passage[0] = 1;
    passage[1] = 2;
    VERIFIER(!lire_passage_souris(passage, sizeof passage, &sur_l_autre, &clavier));
    VERIFIER(!ecrire_passage_souris(1, 0, passage, 1));
}

static void tester_forme_curseur(void)
{
    static uint8_t pixels[COTE_MAX_CURSEUR * COTE_MAX_CURSEUR * 4], tampon[TAILLE_ENTETE_FORME_CURSEUR + sizeof pixels];
    for (size_t i = 0; i < sizeof pixels; i++)
        pixels[i] = (uint8_t)(i * 7);
    FormeCurseur couleurs = { 32, 24, 11, 4, CURSEUR_COULEURS }, lue;
    const uint8_t *relus = NULL;
    size_t taille = ecrire_forme_curseur(&couleurs, pixels, tampon, sizeof tampon);
    VERIFIER(taille == TAILLE_ENTETE_FORME_CURSEUR + 32 * 24 * 4);
    VERIFIER(lire_forme_curseur(tampon, taille, &lue, &relus) && lue.largeur == 32 && lue.hauteur == 24 &&
             lue.point_chaud_x == 11 && lue.point_chaud_y == 4 && lue.genre == CURSEUR_COULEURS &&
             memcmp(relus, pixels, 32 * 24 * 4) == 0);
    VERIFIER(!lire_forme_curseur(tampon, taille - 1, &lue, &relus));
    VERIFIER(ecrire_forme_curseur(&couleurs, pixels, tampon, taille - 1) == 0);

    // Monochrome : un octet par point, de valeur 0 à 3
    uint8_t points[16 * 16];
    for (size_t i = 0; i < sizeof points; i++)
        points[i] = (uint8_t)(i % 4);
    FormeCurseur monochrome = { 16, 16, 0, 0, CURSEUR_MONOCHROME };
    taille = ecrire_forme_curseur(&monochrome, points, tampon, sizeof tampon);
    VERIFIER(taille == TAILLE_ENTETE_FORME_CURSEUR + 256);
    VERIFIER(lire_forme_curseur(tampon, taille, &lue, &relus) && lue.genre == CURSEUR_MONOCHROME);
    tampon[TAILLE_ENTETE_FORME_CURSEUR + 5] = 4;
    VERIFIER(!lire_forme_curseur(tampon, taille, &lue, &relus));

    // Formes impossibles
    FormeCurseur refusees[] = {
        { 0, 16, 0, 0, CURSEUR_COULEURS },
        { 16, COTE_MAX_CURSEUR + 1, 0, 0, CURSEUR_COULEURS },
        { 16, 16, 16, 0, CURSEUR_COULEURS },  // point chaud hors du dessin
        { 16, 16, 0, 0, 2 },
    };
    for (size_t i = 0; i < sizeof refusees / sizeof refusees[0]; i++)
        VERIFIER(ecrire_forme_curseur(&refusees[i], pixels, tampon, sizeof tampon) == 0);
    // Les mêmes, écrites à la main dans un message
    ecrire_forme_curseur(&monochrome, points, tampon, sizeof tampon);
    tampon[4] = 16;  // point chaud x = 16, hors d'un dessin de 16 de large
    VERIFIER(!lire_forme_curseur(tampon, TAILLE_ENTETE_FORME_CURSEUR + 256, &lue, &relus));
}

static void tester_identite_fenetre(void)
{
    static IdentiteFenetre identite, relue;
    static uint8_t tampon[TAILLE_MAX_IDENTITE_FENETRE + 16];
    memset(&identite, 0, sizeof identite);
    identite.identifiant = 0x8000000012345678ull;
    identite.drapeaux = IDENTITE_BARRE_DES_TACHES;
    snprintf(identite.titre, sizeof identite.titre, "%s", "fichier.txt - GVIM \xc3\xa9t\xc3\xa9");  // « été »
    snprintf(identite.programme, sizeof identite.programme, "%s", "gvim");
    size_t taille = ecrire_identite_fenetre(&identite, tampon, sizeof tampon);
    VERIFIER(taille == 8 + 1 + 2 + strlen(identite.titre) + 1 + 4);
    VERIFIER(lire_identite_fenetre(tampon, taille, &relue) && relue.identifiant == identite.identifiant &&
             relue.drapeaux == IDENTITE_BARRE_DES_TACHES && strcmp(relue.titre, identite.titre) == 0 &&
             strcmp(relue.programme, "gvim") == 0);
    // Tronqué ou prolongé
    VERIFIER(!lire_identite_fenetre(tampon, taille - 1, &relue));
    VERIFIER(!lire_identite_fenetre(tampon, taille + 1, &relue));
    VERIFIER(ecrire_identite_fenetre(&identite, tampon, taille - 1) == 0);
    // Fenêtre d'un programme élevé (octet 8)
    uint8_t modifie[sizeof tampon];
    memcpy(modifie, tampon, taille);
    modifie[8] = IDENTITE_BARRE_DES_TACHES | IDENTITE_ELEVEE;
    VERIFIER(lire_identite_fenetre(modifie, taille, &relue) &&
             relue.drapeaux == (IDENTITE_BARRE_DES_TACHES | IDENTITE_ELEVEE));
    // Bouton portant une pastille
    modifie[8] = IDENTITE_BARRE_DES_TACHES | IDENTITE_PASTILLE;
    VERIFIER(lire_identite_fenetre(modifie, taille, &relue) &&
             relue.drapeaux == (IDENTITE_BARRE_DES_TACHES | IDENTITE_PASTILLE));
    // Drapeau inconnu
    modifie[8] = 8;
    VERIFIER(!lire_identite_fenetre(modifie, taille, &relue));
    // Zéro au milieu du titre (octet 11 : premier caractère du titre)
    memcpy(modifie, tampon, taille);
    modifie[11] = 0;
    VERIFIER(!lire_identite_fenetre(modifie, taille, &relue));
    // Titre et programme vides : valides (fenêtre sans titre, programme inconnu)
    identite.titre[0] = 0;
    identite.programme[0] = 0;
    taille = ecrire_identite_fenetre(&identite, tampon, sizeof tampon);
    VERIFIER(taille == 8 + 1 + 2 + 1);
    VERIFIER(lire_identite_fenetre(tampon, taille, &relue) && relue.titre[0] == 0 && relue.programme[0] == 0);
    // Titre ou programme trop longs : refusés à l'écriture
    memset(identite.titre, 'x', TAILLE_MAX_TITRE - 1);
    identite.titre[TAILLE_MAX_TITRE - 1] = 0;
    VERIFIER(ecrire_identite_fenetre(&identite, tampon, sizeof tampon) == 8 + 1 + 2 + TAILLE_MAX_TITRE - 1 + 1);
    static IdentiteFenetre trop_longue;
    trop_longue = identite;
    memset(trop_longue.programme, 'p', sizeof trop_longue.programme);
    VERIFIER(ecrire_identite_fenetre(&trop_longue, tampon, sizeof tampon) == 0);
    // Longueur de titre annoncée au-delà du maximum
    taille = ecrire_identite_fenetre(&identite, tampon, sizeof tampon);
    ecrire_u16_protocole(tampon + 9, TAILLE_MAX_TITRE);
    VERIFIER(!lire_identite_fenetre(tampon, taille, &relue));
}

static void tester_icone_fenetre(void)
{
    static uint8_t pixels[COTE_MAX_ICONE * COTE_MAX_ICONE * 4], tampon[TAILLE_ENTETE_ICONE + sizeof pixels + 16];
    for (size_t i = 0; i < sizeof pixels; i++)
        pixels[i] = (uint8_t)(i * 13);
    IconeFenetre icone = { 0x1122334455667788ull, 32 }, relue;
    const uint8_t *relus = NULL;
    size_t taille = ecrire_icone_fenetre(&icone, pixels, tampon, sizeof tampon);
    VERIFIER(taille == TAILLE_ENTETE_ICONE + 32 * 32 * 4 && TAILLE_ENTETE_ICONE == 10);
    VERIFIER(lire_icone_fenetre(tampon, taille, &relue, &relus) && relue.identifiant == icone.identifiant &&
             relue.cote == 32 && memcmp(relus, pixels, 32 * 32 * 4) == 0);
    VERIFIER(!lire_icone_fenetre(tampon, taille - 1, &relue, &relus));
    VERIFIER(!lire_icone_fenetre(tampon, taille + 1, &relue, &relus));
    VERIFIER(ecrire_icone_fenetre(&icone, pixels, tampon, taille - 1) == 0);
    // Côté nul : la fenêtre n'a pas d'icône, aucun pixel
    IconeFenetre sans = { 7, 0 };
    taille = ecrire_icone_fenetre(&sans, pixels, tampon, sizeof tampon);
    VERIFIER(taille == TAILLE_ENTETE_ICONE);
    VERIFIER(lire_icone_fenetre(tampon, taille, &relue, &relus) && relue.cote == 0);
    // Côté excessif
    IconeFenetre geante = { 7, COTE_MAX_ICONE + 1 };
    VERIFIER(ecrire_icone_fenetre(&geante, pixels, tampon, sizeof tampon) == 0);
    taille = ecrire_icone_fenetre(&icone, pixels, tampon, sizeof tampon);
    ecrire_u16_protocole(tampon + 8, COTE_MAX_ICONE + 1);
    VERIFIER(!lire_icone_fenetre(tampon, taille, &relue, &relus));
}

static void tester_commande_fenetre(void)
{
    uint8_t tampon[TAILLE_COMMANDE_FENETRE + 1];
    uint64_t identifiant = 0;
    uint8_t commande = 99;
    VERIFIER(ecrire_commande_fenetre(0xFEDCBA9876543210ull, COMMANDE_FERMER, tampon, sizeof tampon) ==
             TAILLE_COMMANDE_FENETRE && TAILLE_COMMANDE_FENETRE == 9);
    VERIFIER(lire_commande_fenetre(tampon, TAILLE_COMMANDE_FENETRE, &identifiant, &commande) &&
             identifiant == 0xFEDCBA9876543210ull && commande == COMMANDE_FERMER);
    VERIFIER(!lire_commande_fenetre(tampon, TAILLE_COMMANDE_FENETRE - 1, &identifiant, &commande));
    VERIFIER(!lire_commande_fenetre(tampon, TAILLE_COMMANDE_FENETRE + 1, &identifiant, &commande));
    VERIFIER(ecrire_commande_fenetre(1, COMMANDE_ACTIVER, tampon, TAILLE_COMMANDE_FENETRE - 1) == 0);
    // Commande inconnue
    VERIFIER(ecrire_commande_fenetre(1, NB_COMMANDES_FENETRE, tampon, sizeof tampon) == 0);
    ecrire_commande_fenetre(1, COMMANDE_ACTIVER, tampon, sizeof tampon);
    tampon[8] = NB_COMMANDES_FENETRE;
    VERIFIER(!lire_commande_fenetre(tampon, TAILLE_COMMANDE_FENETRE, &identifiant, &commande));
}

// Image de test : dégradé avec un peu de variation, pour que la compression ait du travail
static void remplir(uint8_t *image, uint32_t largeur, uint32_t hauteur, unsigned graine)
{
    for (uint32_t y = 0; y < hauteur; y++)
        for (uint32_t x = 0; x < largeur; x++) {
            uint8_t *p = image + ((size_t)y * largeur + x) * 4;
            p[0] = (uint8_t)(x + graine);
            p[1] = (uint8_t)(y * 3);
            p[2] = (uint8_t)((x ^ y) + graine);
            p[3] = 255;
        }
}

static void tester_images(void)
{
    // Dimensions qui ne sont pas des multiples de 64, pour tester les tuiles du bord
    const uint32_t largeur = 200, hauteur = 130;
    const size_t pas = (size_t)largeur * 4, octets = pas * hauteur;
    uint8_t *avant = malloc(octets), *apres = malloc(octets), *recu = calloc(1, octets);
    size_t taille_max = taille_max_message_image(largeur, hauteur);
    uint8_t *message = malloc(taille_max);
    uint32_t nb_tuiles;

    remplir(avant, largeur, hauteur, 0);
    // Image complète : 4 × 3 tuiles, pour une fenêtre dont l'identifiant occupe les 64 bits
    const uint64_t fenetre = 0x8000123456789ABCull;
    size_t taille = encoder_image(fenetre, avant, NULL, largeur, hauteur, pas, message, taille_max, &nb_tuiles);
    VERIFIER(taille > 0 && nb_tuiles == 12);
    uint64_t identifiant;
    uint32_t l, h;
    VERIFIER(lire_entete_image(message, taille, &identifiant, &l, &h) && identifiant == fenetre && l == largeur &&
             h == hauteur);
    VERIFIER(appliquer_image(message, taille, recu, pas));
    VERIFIER(memcmp(recu, avant, octets) == 0);

    // Rien n'a changé : aucun message
    VERIFIER(encoder_image(fenetre, avant, avant, largeur, hauteur, pas, message, taille_max, &nb_tuiles) == 0);
    VERIFIER(nb_tuiles == 0);

    // Un pixel change dans la dernière tuile (coin bas droit, tuile de 8 × 2 pixels) : une seule tuile envoyée
    memcpy(apres, avant, octets);
    apres[((size_t)129 * largeur + 199) * 4] ^= 0xFF;
    taille = encoder_image(fenetre, apres, avant, largeur, hauteur, pas, message, taille_max, &nb_tuiles);
    VERIFIER(taille > 0 && nb_tuiles == 1);
    VERIFIER(appliquer_image(message, taille, recu, pas));
    VERIFIER(memcmp(recu, apres, octets) == 0);

    // Messages malformés : tronqué, prolongé, tuile hors de l'image
    taille = encoder_image(fenetre, apres, NULL, largeur, hauteur, pas, message, taille_max, &nb_tuiles);
    VERIFIER(!appliquer_image(message, taille - 1, recu, pas));
    VERIFIER(!appliquer_image(message, 13, recu, pas));
    uint8_t *prolonge = malloc(taille + 1);
    memcpy(prolonge, message, taille);
    prolonge[taille] = 0;
    VERIFIER(!appliquer_image(prolonge, taille + 1, recu, pas));
    free(prolonge);
    // Première tuile (son en-tête suit les 14 octets de l'en-tête d'image) déplacée à x = 190 :
    // elle déborderait de l'image de 200 pixels
    ecrire_u16_protocole(message + 14, 190);
    VERIFIER(!appliquer_image(message, taille, recu, pas));
    // Taille compressée annoncée plus grande que le reste du message
    taille = encoder_image(fenetre, apres, NULL, largeur, hauteur, pas, message, taille_max, &nb_tuiles);
    ecrire_u32_protocole(message + 22, (uint32_t)taille);
    VERIFIER(!appliquer_image(message, taille, recu, pas));
    // Tampon trop petit pour encoder
    VERIFIER(encoder_image(fenetre, apres, NULL, largeur, hauteur, pas, message, 100, &nb_tuiles) == 0);

    // Contenu identique mais décalé dans l'écran : dans le repère de la fenêtre, rien n'a changé
    VERIFIER(encoder_image(fenetre, apres, apres, largeur, hauteur, pas, message, taille_max, &nb_tuiles) == 0);

    free(avant);
    free(apres);
    free(recu);
    free(message);
}

static void tester_texte(void)
{
    // Un émoji fait deux unités UTF-16
    const uint16_t texte[] = { 0xD83D, 0xDE00, 0x00E9 };
    uint8_t message[TAILLE_MAX_TEXTE + 2] = { 0 };
    uint16_t lu[MAX_UNITES_TEXTE], long_texte[MAX_UNITES_TEXTE + 1];
    int nombre = 0;
    VERIFIER(ecrire_texte_saisi(texte, 3, message, sizeof message) == 6);
    VERIFIER(lire_texte_saisi(message, 6, lu, &nombre) && nombre == 3 && memcmp(lu, texte, sizeof texte) == 0);
    // Vide, taille impaire, unité nulle, tampon trop petit
    VERIFIER(!lire_texte_saisi(message, 0, lu, &nombre) && !lire_texte_saisi(message, 5, lu, &nombre));
    VERIFIER(!lire_texte_saisi(message, 8, lu, &nombre));
    VERIFIER(ecrire_texte_saisi(texte, 0, message, sizeof message) == 0 && ecrire_texte_saisi(texte, 3, message, 5) == 0);
    // Texte le plus long, puis une unité de trop
    for (int i = 0; i <= MAX_UNITES_TEXTE; i++)
        long_texte[i] = 'a';
    VERIFIER(ecrire_texte_saisi(long_texte, MAX_UNITES_TEXTE, message, sizeof message) == TAILLE_MAX_TEXTE);
    VERIFIER(lire_texte_saisi(message, TAILLE_MAX_TEXTE, lu, &nombre) && nombre == MAX_UNITES_TEXTE);
    VERIFIER(ecrire_texte_saisi(long_texte, MAX_UNITES_TEXTE + 1, message, sizeof message) == 0);
    VERIFIER(!lire_texte_saisi(message, TAILLE_MAX_TEXTE + 2, lu, &nombre));
}

static void tester_verrouillages(void)
{
    uint8_t message[TAILLE_VERROUILLAGES + 1], lus = 0xFF;
    uint8_t tous = VERROUILLAGE_MAJUSCULES | VERROUILLAGE_NUMERIQUE | VERROUILLAGE_DEFILEMENT;
    VERIFIER(ecrire_verrouillages(tous, message, sizeof message) == TAILLE_VERROUILLAGES && message[0] == 7);
    VERIFIER(lire_verrouillages(message, TAILLE_VERROUILLAGES, &lus) && lus == tous);
    VERIFIER(ecrire_verrouillages(0, message, sizeof message) == 1 && lire_verrouillages(message, 1, &lus) && lus == 0);
    // Bit inconnu, taille fausse
    VERIFIER(ecrire_verrouillages(8, message, sizeof message) == 0);
    message[0] = 8;
    VERIFIER(!lire_verrouillages(message, 1, &lus));
    message[0] = 1;
    VERIFIER(!lire_verrouillages(message, 2, &lus) && !lire_verrouillages(message, 0, &lus));
    VERIFIER(ecrire_verrouillages(1, message, 0) == 0);
}

static void tester_zones_miroirs(void)
{
    static uint8_t tampon[TAILLE_MAX_ZONES_MIROIRS + 16];
    static Zone zones[MAX_ZONES_MIROIRS + 1], relues[MAX_ZONES_MIROIRS];
    Zone deux[2] = { { -1920, 0, -1000, 500 }, { 0, 0, 2736, 1824 } };
    uint32_t nb = 99;
    size_t n = ecrire_zones_miroirs(deux, 2, tampon, sizeof tampon);
    VERIFIER(n == 4 + 2 * 16);
    VERIFIER(lire_zones_miroirs(tampon, n, relues, &nb) && nb == 2 && relues[0].gauche == -1920 &&
             relues[0].bas == 500 && relues[1].droite == 2736 && relues[1].bas == 1824);
    // Aucune zone : valide
    VERIFIER(ecrire_zones_miroirs(deux, 0, tampon, sizeof tampon) == 4);
    VERIFIER(lire_zones_miroirs(tampon, 4, relues, &nb) && nb == 0);
    // Le maximum passe, un de plus non
    for (int i = 0; i <= MAX_ZONES_MIROIRS; i++)
        zones[i] = (Zone){ i, 0, i + 1, 1 };
    VERIFIER(ecrire_zones_miroirs(zones, MAX_ZONES_MIROIRS, tampon, sizeof tampon) == TAILLE_MAX_ZONES_MIROIRS);
    VERIFIER(lire_zones_miroirs(tampon, TAILLE_MAX_ZONES_MIROIRS, relues, &nb) && nb == MAX_ZONES_MIROIRS);
    VERIFIER(ecrire_zones_miroirs(zones, MAX_ZONES_MIROIRS + 1, tampon, sizeof tampon) == 0);
    // Tampon trop petit, taille fausse, nombre excessif, rectangle à l'envers ou hors limites
    VERIFIER(ecrire_zones_miroirs(deux, 2, tampon, 4 + 16) == 0);
    n = ecrire_zones_miroirs(deux, 2, tampon, sizeof tampon);
    VERIFIER(!lire_zones_miroirs(tampon, n - 1, relues, &nb) && !lire_zones_miroirs(tampon, 3, relues, &nb));
    tampon[3] = 0xFF;
    VERIFIER(!lire_zones_miroirs(tampon, n, relues, &nb));
    Zone envers[1] = { { 10, 0, 5, 5 } }, loin[1] = { { 0, 0, 2000000, 5 } };
    n = ecrire_zones_miroirs(envers, 1, tampon, sizeof tampon);
    VERIFIER(!lire_zones_miroirs(tampon, n, relues, &nb));
    n = ecrire_zones_miroirs(loin, 1, tampon, sizeof tampon);
    VERIFIER(!lire_zones_miroirs(tampon, n, relues, &nb));
}

static void tester_entete_video(void)
{
    uint8_t message[TAILLE_ENTETE_VIDEO + 3];
    EnteteVideo ecrit = { 0x0123456789ABCDEFull, 1919, 1081, VIDEO_CLE }, lu;
    const uint8_t *paquet;
    size_t taille;
    VERIFIER(ecrire_entete_video(&ecrit, message));
    message[TAILLE_ENTETE_VIDEO] = 0, message[TAILLE_ENTETE_VIDEO + 1] = 0, message[TAILLE_ENTETE_VIDEO + 2] = 1;
    VERIFIER(lire_entete_video(message, sizeof message, &lu, &paquet, &taille));
    VERIFIER(lu.identifiant == ecrit.identifiant && lu.largeur == 1919 && lu.hauteur == 1081 &&
             lu.drapeaux == VIDEO_CLE);
    VERIFIER(paquet == message + TAILLE_ENTETE_VIDEO && taille == 3);
    // Sans paquet, ou de dimensions impossibles : refusé
    VERIFIER(!lire_entete_video(message, TAILLE_ENTETE_VIDEO, &lu, &paquet, &taille));
    EnteteVideo vide = { 1, 0, 10, 0 }, immense = { 1, DIMENSION_MAX_IMAGE + 1, 10, 0 };
    VERIFIER(!ecrire_entete_video(&vide, message) && !ecrire_entete_video(&immense, message));
    message[8] = 0, message[9] = 0;  // largeur nulle
    VERIFIER(!lire_entete_video(message, sizeof message, &lu, &paquet, &taille));
}

int main(void)
{
    tester_entete_video();
    tester_zones_miroirs();
    tester_verrouillages();
    tester_texte();
    tester_fiche();
    tester_entete_et_bonjour();
    tester_reconnaissance();
    tester_etat_fenetres();
    tester_curseur();
    tester_souris_et_touche();
    tester_forme_curseur();
    tester_identite_fenetre();
    tester_icone_fenetre();
    tester_commande_fenetre();
    tester_images();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
