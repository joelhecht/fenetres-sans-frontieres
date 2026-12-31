#include "annonce.h"

#include <string.h>

static const uint8_t marque_annonce[4] = {'P', 'F', 'E', 'N'};
static const uint8_t marque_question[4] = {'P', 'F', 'E', 'Q'};
static const uint8_t marque_reponse[4] = {'P', 'F', 'E', 'R'};

static void ecrire_entete(uint8_t *tampon, const uint8_t marque[4])
{
    memcpy(tampon, marque, 4);
    uint32_t version = VERSION_PROTOCOLE;
    for (int k = 0; k < 4; k++)
        tampon[4 + k] = (uint8_t)(version >> (8 * k));
}

static uint32_t lire_version(const uint8_t *message)
{
    uint32_t version = 0;
    for (int k = 0; k < 4; k++)
        version |= (uint32_t)message[4 + k] << (8 * k);
    return version;
}

// Un nom de longueur longueur, à position ; vide refusé sauf si vide_permis. Renvoie 0 s'il est mal formé.
static int lire_nom(const uint8_t *message, size_t taille, size_t position, size_t longueur, char *nom,
                    size_t taille_nom, int vide_permis)
{
    if ((longueur == 0 && !vide_permis) || longueur >= TAILLE_MAX_NOM_POSTE || longueur >= taille_nom ||
        position + longueur > taille)
        return 0;
    // Un nom qui contient un zéro ou un caractère de commande n'en est pas un
    for (size_t k = 0; k < longueur; k++)
        if (message[position + k] < 0x20 || message[position + k] == 0x7F)
            return 0;
    memcpy(nom, message + position, longueur);
    nom[longueur] = 0;
    return 1;
}

static size_t taille_port(uint16_t port)
{
    return port == PORT_PARTAGE ? 0 : 2;
}

static void ecrire_port(uint8_t *tampon, uint16_t port)
{
    if (!taille_port(port))
        return;
    tampon[0] = (uint8_t)port;
    tampon[1] = (uint8_t)(port >> 8);
}

// Le port, à position, finit le message ; absent, c'est PORT_PARTAGE. Renvoie 0 si la fin est mal formée.
static int lire_port_final(const uint8_t *message, size_t taille, size_t position, uint16_t *port)
{
    *port = PORT_PARTAGE;
    if (taille == position)
        return 1;
    if (taille != position + 2)
        return 0;
    *port = (uint16_t)(message[position] | message[position + 1] << 8);
    return *port != 0;
}

size_t ecrire_annonce(const char *nom, uint16_t port, uint8_t *tampon, size_t taille)
{
    size_t longueur = strlen(nom);
    size_t total = 4 + 4 + 1 + longueur + taille_port(port);
    if (longueur == 0 || longueur >= TAILLE_MAX_NOM_POSTE || total > taille)
        return 0;
    ecrire_entete(tampon, marque_annonce);
    tampon[8] = (uint8_t)longueur;
    memcpy(tampon + 9, nom, longueur);
    ecrire_port(tampon + 9 + longueur, port);
    return total;
}

int lire_annonce(const uint8_t *message, size_t taille, char *nom, size_t taille_nom, uint16_t *port, uint32_t *version)
{
    if (taille < 9 || memcmp(message, marque_annonce, 4) != 0 ||
        !lire_port_final(message, taille, 9 + (size_t)message[8], port) ||
        !lire_nom(message, taille, 9, message[8], nom, taille_nom, 0))
        return 0;
    *version = lire_version(message);
    return 1;
}

size_t ecrire_question(uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_QUESTION)
        return 0;
    ecrire_entete(tampon, marque_question);
    return TAILLE_QUESTION;
}

int lire_question(const uint8_t *message, size_t taille, uint32_t *version)
{
    if (taille != TAILLE_QUESTION || memcmp(message, marque_question, 4) != 0)
        return 0;
    *version = lire_version(message);
    return 1;
}

size_t ecrire_reponse(const char *nom, EtatPresence etat, const char *lie_a, uint16_t port, uint8_t *tampon,
                      size_t taille)
{
    size_t longueur = strlen(nom), longueur_lie = lie_a ? strlen(lie_a) : 0;
    size_t total = 4 + 4 + 1 + longueur + 1 + 1 + longueur_lie + taille_port(port);
    if (longueur == 0 || longueur >= TAILLE_MAX_NOM_POSTE || longueur_lie >= TAILLE_MAX_NOM_POSTE ||
        (etat == PRESENCE_LIE) != (longueur_lie > 0) || etat > PRESENCE_PAUSE || total > taille)
        return 0;
    ecrire_entete(tampon, marque_reponse);
    size_t p = 8;
    tampon[p++] = (uint8_t)longueur;
    memcpy(tampon + p, nom, longueur);
    p += longueur;
    tampon[p++] = (uint8_t)etat;
    tampon[p++] = (uint8_t)longueur_lie;
    memcpy(tampon + p, lie_a ? lie_a : "", longueur_lie);
    ecrire_port(tampon + p + longueur_lie, port);
    return total;
}

int lire_reponse(const uint8_t *message, size_t taille, char nom[TAILLE_MAX_NOM_POSTE], EtatPresence *etat,
                 char lie_a[TAILLE_MAX_NOM_POSTE], uint16_t *port, uint32_t *version)
{
    if (taille < 9 || memcmp(message, marque_reponse, 4) != 0)
        return 0;
    size_t longueur = message[8];
    size_t p = 9 + longueur;
    if (!lire_nom(message, taille, 9, longueur, nom, TAILLE_MAX_NOM_POSTE, 0) || p + 2 > taille)
        return 0;
    uint8_t e = message[p];
    size_t longueur_lie = message[p + 1];
    if (e > PRESENCE_PAUSE || (e == PRESENCE_LIE) != (longueur_lie > 0) || !lire_port_final(message, taille, p + 2 + longueur_lie, port) ||
        !lire_nom(message, taille, p + 2, longueur_lie, lie_a, TAILLE_MAX_NOM_POSTE, 1))
        return 0;
    *etat = (EtatPresence)e;
    *version = lire_version(message);
    return 1;
}
