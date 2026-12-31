#include "morceaux.h"

#include <stdlib.h>
#include <string.h>

#include "protocole.h"

void ecrire_entete_morceau(const EnteteMorceau *entete, uint8_t tampon[TAILLE_ENTETE_MORCEAU])
{
    ecrire_u32_protocole(ecrire_u32_protocole(ecrire_u16_protocole(tampon, entete->type), entete->longueur_totale),
                         entete->position);
}

void abandonner_assemblage(Assemblage *a)
{
    a->en_cours = 0;
    a->recus = 0;
}

void liberer_assemblage(Assemblage *a)
{
    free(a->tampon);
    memset(a, 0, sizeof *a);
}

int assembler_morceau(Assemblage *a, const uint8_t *contenu, uint32_t longueur, uint16_t *type,
                      const uint8_t **message, uint32_t *longueur_message)
{
    if (longueur < TAILLE_ENTETE_MORCEAU) {
        abandonner_assemblage(a);
        return -1;
    }
    EnteteMorceau e;
    lire_u32_protocole(lire_u32_protocole(lire_u16_protocole(contenu, &e.type), &e.longueur_totale), &e.position);
    uint32_t taille = longueur - TAILLE_ENTETE_MORCEAU;
    if (e.position == 0)
        abandonner_assemblage(a);
    int coherent = e.type != MESSAGE_MORCEAU && e.longueur_totale > 0 && e.longueur_totale <= TAILLE_MAX_MESSAGE &&
                   taille > 0 && e.position == a->recus && taille <= e.longueur_totale - e.position &&
                   (!a->en_cours || (e.type == a->type && e.longueur_totale == a->longueur_totale));
    if (!coherent) {
        abandonner_assemblage(a);
        return -1;
    }
    if (!a->en_cours) {
        if (e.longueur_totale > a->capacite) {
            uint8_t *tampon = realloc(a->tampon, e.longueur_totale);
            if (!tampon)
                return -1;
            a->tampon = tampon;
            a->capacite = e.longueur_totale;
        }
        a->type = e.type;
        a->longueur_totale = e.longueur_totale;
        a->en_cours = 1;
    }
    memcpy(a->tampon + a->recus, contenu + TAILLE_ENTETE_MORCEAU, taille);
    a->recus += taille;
    if (a->recus < a->longueur_totale)
        return 0;
    *type = a->type;
    *message = a->tampon;
    *longueur_message = a->longueur_totale;
    abandonner_assemblage(a);
    return 1;
}
