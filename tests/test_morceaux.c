// Tests du réassemblage des grands messages envoyés en morceaux.
#include "morceaux.h"
#include "protocole.h"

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

static uint8_t morceau[TAILLE_ENTETE_MORCEAU + TAILLE_MORCEAU];

// Prépare le morceau [position, position + taille) du message ; renvoie sa longueur
static uint32_t preparer(uint16_t type, const uint8_t *message, uint32_t total, uint32_t position, uint32_t taille)
{
    EnteteMorceau e = { type, total, position };
    ecrire_entete_morceau(&e, morceau);
    memcpy(morceau + TAILLE_ENTETE_MORCEAU, message + position, taille);
    return TAILLE_ENTETE_MORCEAU + taille;
}

int main(void)
{
    uint32_t total = 3 * TAILLE_MORCEAU + 123;
    uint8_t *message = malloc(total);
    for (uint32_t i = 0; i < total; i++)
        message[i] = (uint8_t)(i * 7 + 3);
    Assemblage a = { 0 };
    uint16_t type = 0;
    const uint8_t *assemble = NULL;
    uint32_t longueur = 0;

    // Message entier, morceau par morceau
    int resultat = 0;
    for (uint32_t position = 0; position < total; position += TAILLE_MORCEAU) {
        uint32_t taille = total - position < TAILLE_MORCEAU ? total - position : TAILLE_MORCEAU;
        resultat = assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, position, taille), &type,
                                   &assemble, &longueur);
        if (position + taille < total)
            VERIFIER(resultat == 0);
    }
    VERIFIER(resultat == 1);
    VERIFIER(type == MESSAGE_IMAGE);
    VERIFIER(longueur == total);
    VERIFIER(assemble && memcmp(assemble, message, total) == 0);

    // Morceau hors de sa place : refusé, l'assemblage repart à zéro
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, 0, 1000), &type, &assemble,
                             &longueur) == 0);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, 2000, 1000), &type, &assemble,
                             &longueur) == -1);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, 1000, 1000), &type, &assemble,
                             &longueur) == -1);

    // Un morceau en position 0 recommence le message, même au milieu d'un autre
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, 0, 1000), &type, &assemble,
                             &longueur) == 0);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_VIDEO, message, 1500, 0, 1000), &type, &assemble,
                             &longueur) == 0);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_VIDEO, message, 1500, 1000, 500), &type, &assemble,
                             &longueur) == 1);
    VERIFIER(type == MESSAGE_VIDEO && longueur == 1500 && memcmp(assemble, message, 1500) == 0);

    // Autre type ou autre longueur au milieu d'un message : refusé
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, 0, 1000), &type, &assemble,
                             &longueur) == 0);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_VIDEO, message, total, 1000, 1000), &type, &assemble,
                             &longueur) == -1);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total, 0, 1000), &type, &assemble,
                             &longueur) == 0);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, total + 1, 1000, 1000), &type, &assemble,
                             &longueur) == -1);

    // Morceau qui déborde du message, vide, trop court, message trop grand, morceau de morceau
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, 500, 0, 1000), &type, &assemble,
                             &longueur) == -1);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, 500, 0, 0), &type, &assemble,
                             &longueur) == -1);
    VERIFIER(assembler_morceau(&a, morceau, 5, &type, &assemble, &longueur) == -1);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, TAILLE_MAX_MESSAGE + 1, 0, 1000), &type,
                             &assemble, &longueur) == -1);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_MORCEAU, message, 2000, 0, 1000), &type, &assemble,
                             &longueur) == -1);

    // Abandon après une coupure : le message suivant repart de zéro
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, 2000, 0, 1000), &type, &assemble,
                             &longueur) == 0);
    abandonner_assemblage(&a);
    VERIFIER(assembler_morceau(&a, morceau, preparer(MESSAGE_IMAGE, message, 2000, 1000, 1000), &type, &assemble,
                             &longueur) == -1);

    liberer_assemblage(&a);
    free(message);
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
