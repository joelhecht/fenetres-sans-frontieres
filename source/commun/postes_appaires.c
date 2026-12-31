#include "postes_appaires.h"

#include <string.h>

static int valeur_hexa(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int date_valide(const char *date, size_t longueur)
{
    if (longueur != TAILLE_DATE - 1)
        return 0;
    for (size_t k = 0; k < longueur; k++) {
        int tiret = k == 4 || k == 7;
        if (tiret ? date[k] != '-' : (date[k] < '0' || date[k] > '9'))
            return 0;
    }
    return 1;
}

// Non vide, sans caractère de commande ni espace au début : il doit se relire tel quel en fin de ligne
static int nom_valide(const char *nom, size_t longueur)
{
    if (longueur == 0 || longueur >= TAILLE_MAX_NOM_POSTE || nom[0] == ' ')
        return 0;
    for (size_t k = 0; k < longueur; k++)
        if ((unsigned char)nom[k] < 0x20 || nom[k] == 0x7F)
            return 0;
    return 1;
}

static int lire_ligne(const char *ligne, size_t longueur, PosteAppaire *poste)
{
    poste->suspendu = longueur > 0 && ligne[0] == '-';
    if (poste->suspendu)
        ligne++, longueur--;
    const size_t debut_date = 2 * TAILLE_CLE + 1;
    const size_t debut_nom = debut_date + TAILLE_DATE;
    if (longueur <= debut_nom || ligne[debut_date - 1] != ' ' || ligne[debut_nom - 1] != ' ')
        return 0;
    for (int k = 0; k < TAILLE_CLE; k++) {
        int fort = valeur_hexa(ligne[2 * k]), faible = valeur_hexa(ligne[2 * k + 1]);
        if (fort < 0 || faible < 0)
            return 0;
        poste->cle[k] = (uint8_t)(fort << 4 | faible);
    }
    if (!date_valide(ligne + debut_date, TAILLE_DATE - 1) || !nom_valide(ligne + debut_nom, longueur - debut_nom))
        return 0;
    memcpy(poste->date, ligne + debut_date, TAILLE_DATE - 1);
    poste->date[TAILLE_DATE - 1] = 0;
    memcpy(poste->nom, ligne + debut_nom, longueur - debut_nom);
    poste->nom[longueur - debut_nom] = 0;
    return 1;
}

int lire_postes_appaires(const char *texte, size_t taille, PostesAppaires *liste, int *ligne_fautive)
{
    memset(liste, 0, sizeof *liste);
    *ligne_fautive = 0;
    size_t position = 0;
    for (int numero = 1; position < taille; numero++) {
        const char *ligne = texte + position;
        const char *fin = memchr(ligne, '\n', taille - position);
        size_t longueur = fin ? (size_t)(fin - ligne) : taille - position;
        position += longueur + (fin ? 1 : 0);
        if (longueur > 0 && ligne[longueur - 1] == '\r')
            longueur--;
        if (longueur == 0 || ligne[0] == '#')
            continue;
        if (liste->nombre == MAX_POSTES_APPAIRES || !lire_ligne(ligne, longueur, &liste->postes[liste->nombre])) {
            *ligne_fautive = numero;
            memset(liste, 0, sizeof *liste);
            return 0;
        }
        liste->nombre++;
    }
    return 1;
}

static const char ENTETE_FICHIER[] = "# Postes appairés : clé publique d'identité, date de l'appairage, nom du poste\n";

size_t taille_max_postes_appaires(void)
{
    return sizeof ENTETE_FICHIER - 1 + (size_t)MAX_POSTES_APPAIRES * TAILLE_LIGNE_POSTE;
}

size_t ecrire_postes_appaires(const PostesAppaires *liste, char *tampon, size_t taille)
{
    size_t position = sizeof ENTETE_FICHIER - 1;
    if (position > taille)
        return 0;
    memcpy(tampon, ENTETE_FICHIER, position);
    for (int k = 0; k < liste->nombre; k++) {
        const PosteAppaire *poste = &liste->postes[k];
        size_t longueur =
            (poste->suspendu ? 1 : 0) + 2 * TAILLE_CLE + 1 + (TAILLE_DATE - 1) + 1 + strlen(poste->nom) + 1;
        if (position + longueur > taille)
            return 0;
        if (poste->suspendu)
            tampon[position++] = '-';
        for (int i = 0; i < TAILLE_CLE; i++) {
            static const char chiffres[] = "0123456789abcdef";
            tampon[position++] = chiffres[poste->cle[i] >> 4];
            tampon[position++] = chiffres[poste->cle[i] & 15];
        }
        tampon[position++] = ' ';
        memcpy(tampon + position, poste->date, TAILLE_DATE - 1);
        position += TAILLE_DATE - 1;
        tampon[position++] = ' ';
        memcpy(tampon + position, poste->nom, strlen(poste->nom));
        position += strlen(poste->nom);
        tampon[position++] = '\n';
    }
    return position;
}

const PosteAppaire *chercher_poste_appaire(const PostesAppaires *liste, const uint8_t cle[TAILLE_CLE])
{
    // Les clés publiques ne sont pas secrètes : une comparaison ordinaire suffit
    for (int k = 0; k < liste->nombre; k++)
        if (memcmp(liste->postes[k].cle, cle, TAILLE_CLE) == 0)
            return &liste->postes[k];
    return NULL;
}

int ajouter_poste_appaire(PostesAppaires *liste, const uint8_t cle[TAILLE_CLE], const char *nom, const char *date)
{
    size_t longueur_nom = strlen(nom);
    if (!nom_valide(nom, longueur_nom) || !date_valide(date, strlen(date)))
        return 0;
    // Retire les entrées de la même clé ou du même nom, en gardant l'ordre des autres
    int gardes = 0;
    for (int k = 0; k < liste->nombre; k++) {
        const PosteAppaire *poste = &liste->postes[k];
        if (memcmp(poste->cle, cle, TAILLE_CLE) != 0 && strcmp(poste->nom, nom) != 0)
            liste->postes[gardes++] = *poste;
    }
    if (gardes == MAX_POSTES_APPAIRES) {
        liste->nombre = gardes;
        return 0;
    }
    PosteAppaire *nouveau = &liste->postes[gardes];
    memcpy(nouveau->cle, cle, TAILLE_CLE);
    memset(nouveau->date, 0, sizeof nouveau->date);
    memcpy(nouveau->date, date, TAILLE_DATE - 1);
    memset(nouveau->nom, 0, sizeof nouveau->nom);
    memcpy(nouveau->nom, nom, longueur_nom);
    nouveau->suspendu = 0;
    liste->nombre = gardes + 1;
    return 1;
}

int suspendre_poste_appaire(PostesAppaires *liste, const uint8_t cle[TAILLE_CLE], int suspendu)
{
    for (int k = 0; k < liste->nombre; k++)
        if (memcmp(liste->postes[k].cle, cle, TAILLE_CLE) == 0) {
            liste->postes[k].suspendu = suspendu != 0;
            return 1;
        }
    return 0;
}

int retirer_poste_appaire(PostesAppaires *liste, const uint8_t cle[TAILLE_CLE])
{
    for (int k = 0; k < liste->nombre; k++)
        if (memcmp(liste->postes[k].cle, cle, TAILLE_CLE) == 0) {
            memmove(&liste->postes[k], &liste->postes[k + 1],
                    (size_t)(liste->nombre - k - 1) * sizeof liste->postes[0]);
            liste->nombre--;
            memset(&liste->postes[liste->nombre], 0, sizeof liste->postes[0]);
            return 1;
        }
    return 0;
}
