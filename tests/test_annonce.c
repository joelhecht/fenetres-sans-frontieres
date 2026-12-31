// Tests de l'annonce des postes : écriture puis relecture, refus des messages mal formés.
#include "annonce.h"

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

int main(void)
{
    uint8_t message[TAILLE_MAX_ANNONCE + 8];
    char nom[TAILLE_MAX_NOM_POSTE];
    uint32_t version;
    uint16_t port;

    size_t taille = ecrire_annonce("PC-FIXE", PORT_PARTAGE, message, sizeof message);
    VERIFIER(taille == 9 + 7 && memcmp(message, "PFEN", 4) == 0);
    VERIFIER(lire_annonce(message, taille, nom, sizeof nom, &port, &version));
    VERIFIER(strcmp(nom, "PC-FIXE") == 0 && version == VERSION_PROTOCOLE);

    // Nom de longueur maximale, accentué
    char long_nom[TAILLE_MAX_NOM_POSTE];
    memset(long_nom, 'x', sizeof long_nom - 1);
    long_nom[sizeof long_nom - 1] = 0;
    memcpy(long_nom, "poste-noël", strlen("poste-noël"));
    taille = ecrire_annonce(long_nom, PORT_PARTAGE, message, sizeof message);
    VERIFIER(taille == TAILLE_MAX_ANNONCE - 2);
    VERIFIER(lire_annonce(message, taille, nom, sizeof nom, &port, &version) && strcmp(nom, long_nom) == 0);

    // Écriture refusée
    VERIFIER(ecrire_annonce("", PORT_PARTAGE, message, sizeof message) == 0);
    VERIFIER(ecrire_annonce("PC-FIXE", PORT_PARTAGE, message, 10) == 0);
    char trop_long[TAILLE_MAX_NOM_POSTE + 1];
    memset(trop_long, 'y', sizeof trop_long - 1);
    trop_long[sizeof trop_long - 1] = 0;
    VERIFIER(ecrire_annonce(trop_long, PORT_PARTAGE, message, sizeof message) == 0);

    // Lecture refusée
    taille = ecrire_annonce("PC-FIXE", PORT_PARTAGE, message, sizeof message);
    VERIFIER(!lire_annonce(message, taille - 1, nom, sizeof nom, &port, &version));   // tronquée
    VERIFIER(!lire_annonce(message, 8, nom, sizeof nom, &port, &version));
    uint8_t copie[64];
    memcpy(copie, message, taille);
    copie[taille] = 'z';
    VERIFIER(!lire_annonce(copie, taille + 1, nom, sizeof nom, &port, &version));     // octet en trop
    memcpy(copie, message, taille);
    copie[0] = 'X';
    VERIFIER(!lire_annonce(copie, taille, nom, sizeof nom, &port, &version));         // autre marque
    memcpy(copie, message, taille);
    copie[10] = 0;
    VERIFIER(!lire_annonce(copie, taille, nom, sizeof nom, &port, &version));         // zéro dans le nom
    memcpy(copie, message, taille);
    copie[10] = '\n';
    VERIFIER(!lire_annonce(copie, taille, nom, sizeof nom, &port, &version));         // caractère de commande
    memcpy(copie, message, taille);
    copie[8] = 0;
    VERIFIER(!lire_annonce(copie, 9, nom, sizeof nom, &port, &version));              // nom vide
    char petit[4];
    VERIFIER(!lire_annonce(message, taille, petit, sizeof petit, &port, &version));   // tampon du nom trop petit

    // Question
    uint8_t question[TAILLE_QUESTION + 2];
    VERIFIER(ecrire_question(question, sizeof question) == TAILLE_QUESTION && memcmp(question, "PFEQ", 4) == 0);
    VERIFIER(lire_question(question, TAILLE_QUESTION, &version) && version == VERSION_PROTOCOLE);
    VERIFIER(!lire_question(question, TAILLE_QUESTION + 1, &version) && !lire_question(message, 9, &version));
    VERIFIER(ecrire_question(question, TAILLE_QUESTION - 1) == 0);
    // Une annonce n'est pas une question, ni l'inverse
    taille = ecrire_annonce("PC-FIXE", PORT_PARTAGE, message, sizeof message);
    VERIFIER(!lire_question(message, taille, &version) && !lire_annonce(question, TAILLE_QUESTION, nom, sizeof nom, &port, &version));

    // Réponse
    uint8_t reponse[TAILLE_MAX_REPONSE + 4];
    char lie[TAILLE_MAX_NOM_POSTE];
    EtatPresence etat;
    taille = ecrire_reponse("PC-FIXE", PRESENCE_LIE, "PORTABLE-BIS", PORT_PARTAGE, reponse, sizeof reponse);
    VERIFIER(taille == 9 + 7 + 2 + 12 && memcmp(reponse, "PFER", 4) == 0);
    VERIFIER(lire_reponse(reponse, taille, nom, &etat, lie, &port, &version));
    VERIFIER(strcmp(nom, "PC-FIXE") == 0 && etat == PRESENCE_LIE && strcmp(lie, "PORTABLE-BIS") == 0);
    taille = ecrire_reponse("PC-FIXE", PRESENCE_LIBRE, NULL, PORT_PARTAGE, reponse, sizeof reponse);
    VERIFIER(lire_reponse(reponse, taille, nom, &etat, lie, &port, &version) && etat == PRESENCE_LIBRE && lie[0] == 0);
    taille = ecrire_reponse("PC-FIXE", PRESENCE_PAUSE, "", PORT_PARTAGE, reponse, sizeof reponse);
    VERIFIER(lire_reponse(reponse, taille, nom, &etat, lie, &port, &version) && etat == PRESENCE_PAUSE);
    taille = ecrire_reponse(long_nom, PRESENCE_LIE, long_nom, PORT_PARTAGE, reponse, sizeof reponse);
    VERIFIER(taille == TAILLE_MAX_REPONSE - 2 && lire_reponse(reponse, taille, nom, &etat, lie, &port, &version) &&
             strcmp(lie, long_nom) == 0);
    // Réponses refusées à l'écriture : lié sans poste, libre avec un poste, état inconnu, tampon trop petit
    VERIFIER(ecrire_reponse("PC-FIXE", PRESENCE_LIE, "", PORT_PARTAGE, reponse, sizeof reponse) == 0);
    VERIFIER(ecrire_reponse("PC-FIXE", PRESENCE_LIBRE, "X", PORT_PARTAGE, reponse, sizeof reponse) == 0);
    VERIFIER(ecrire_reponse("PC-FIXE", (EtatPresence)3, NULL, PORT_PARTAGE, reponse, sizeof reponse) == 0);
    VERIFIER(ecrire_reponse("PC-FIXE", PRESENCE_LIBRE, NULL, PORT_PARTAGE, reponse, 10) == 0);
    // ... et à la lecture
    taille = ecrire_reponse("PC-FIXE", PRESENCE_LIE, "PORTABLE-BIS", PORT_PARTAGE, reponse, sizeof reponse);
    VERIFIER(!lire_reponse(reponse, taille - 1, nom, &etat, lie, &port, &version));
    VERIFIER(!lire_reponse(reponse, 17, nom, &etat, lie, &port, &version));
    uint8_t abime[TAILLE_MAX_REPONSE];
    memcpy(abime, reponse, taille);
    abime[16] = 7;  // état inconnu
    VERIFIER(!lire_reponse(abime, taille, nom, &etat, lie, &port, &version));
    memcpy(abime, reponse, taille);
    abime[16] = PRESENCE_LIBRE;  // libre, mais un poste lié
    VERIFIER(!lire_reponse(abime, taille, nom, &etat, lie, &port, &version));
    memcpy(abime, reponse, taille);
    abime[20] = '\t';
    VERIFIER(!lire_reponse(abime, taille, nom, &etat, lie, &port, &version));
    VERIFIER(!lire_reponse(message, 16, nom, &etat, lie, &port, &version));  // une annonce

    // Port : absent du message quand c'est le port habituel, sinon à la fin
    taille = ecrire_annonce("PC-FIXE", PORT_PARTAGE, message, sizeof message);
    VERIFIER(taille == 9 + 7 && lire_annonce(message, taille, nom, sizeof nom, &port, &version) && port == PORT_PARTAGE);
    taille = ecrire_annonce("PC-FIXE", 50123, message, sizeof message);
    VERIFIER(taille == 9 + 7 + 2 && lire_annonce(message, taille, nom, sizeof nom, &port, &version) && port == 50123 &&
             strcmp(nom, "PC-FIXE") == 0);
    VERIFIER(!lire_annonce(message, taille - 1, nom, sizeof nom, &port, &version));
    VERIFIER(ecrire_annonce("PC-FIXE", 50123, message, 9 + 7) == 0);
    VERIFIER(ecrire_annonce(long_nom, 50123, message, sizeof message) == TAILLE_MAX_ANNONCE);
    taille = ecrire_annonce("PC-FIXE", 50123, message, sizeof message);
    message[taille - 1] = message[taille - 2] = 0;  // port nul
    VERIFIER(!lire_annonce(message, taille, nom, sizeof nom, &port, &version));
    taille = ecrire_reponse("PC-FIXE", PRESENCE_LIE, "SALON", 50123, reponse, sizeof reponse);
    VERIFIER(taille == 9 + 7 + 2 + 5 + 2 && lire_reponse(reponse, taille, nom, &etat, lie, &port, &version) &&
             port == 50123 && strcmp(lie, "SALON") == 0);
    VERIFIER(!lire_reponse(reponse, taille - 1, nom, &etat, lie, &port, &version));
    taille = ecrire_reponse("PC-FIXE", PRESENCE_LIBRE, "", PORT_PARTAGE, reponse, sizeof reponse);
    VERIFIER(lire_reponse(reponse, taille, nom, &etat, lie, &port, &version) && port == PORT_PARTAGE);

    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
