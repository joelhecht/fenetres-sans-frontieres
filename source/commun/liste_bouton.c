#include "liste_bouton.h"

#include "protocole.h"

#include <string.h>

uint8_t ajouter_icone_liste(ListeBouton *liste, const uint8_t *pixels)
{
    for (uint8_t i = 0; i < liste->nb_icones; i++)
        if (memcmp(liste->icones[i], pixels, TAILLE_ICONE_LISTE) == 0)
            return i;
    if (liste->nb_icones >= MAX_ELEMENTS_LISTE)
        return SANS_ICONE;
    memcpy(liste->icones[liste->nb_icones], pixels, TAILLE_ICONE_LISTE);
    return liste->nb_icones++;
}

// Longueurs mesurées par l'appelant, zéro final exclu
static int element_valide(const ElementListe *e, size_t categorie, size_t titre, uint8_t nb_icones)
{
    return e->genre < NB_GENRES_ELEMENT && (e->icone == SANS_ICONE || e->icone < nb_icones) &&
           categorie < TAILLE_MAX_CATEGORIE && titre < TAILLE_MAX_TITRE_ELEMENT &&
           (e->genre == ELEMENT_DE_CATEGORIE) == (categorie > 0) && (e->genre == ELEMENT_SEPARATEUR) == (titre == 0);
}

size_t ecrire_liste_bouton(const ListeBouton *liste, uint8_t *tampon, size_t taille)
{
    if (liste->nb_elements > MAX_ELEMENTS_LISTE || liste->nb_icones > MAX_ELEMENTS_LISTE || taille < 14)
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, (uint32_t)liste->identifiant);
    p = ecrire_u32_protocole(p, (uint32_t)(liste->identifiant >> 32));
    p = ecrire_u32_protocole(p, liste->numero);
    *p++ = liste->nb_elements;
    *p++ = liste->nb_icones;
    const uint8_t *fin = tampon + taille;
    for (int i = 0; i < liste->nb_elements; i++) {
        const ElementListe *e = &liste->elements[i];
        size_t categorie = strnlen(e->categorie, TAILLE_MAX_CATEGORIE), titre = strnlen(e->titre, TAILLE_MAX_TITRE_ELEMENT);
        if (!element_valide(e, categorie, titre, liste->nb_icones) || (size_t)(fin - p) < 5 + categorie + titre)
            return 0;
        *p++ = e->genre;
        *p++ = e->icone;
        *p++ = (uint8_t)categorie;
        memcpy(p, e->categorie, categorie);
        p = ecrire_u16_protocole(p + categorie, (uint16_t)titre);
        memcpy(p, e->titre, titre);
        p += titre;
    }
    size_t icones = (size_t)liste->nb_icones * TAILLE_ICONE_LISTE;
    if ((size_t)(fin - p) < icones)
        return 0;
    memcpy(p, liste->icones, icones);
    return (size_t)(p - tampon) + icones;
}

// Texte de longueur donnée, pris s'il tient et n'a pas de zéro intérieur
static int prendre_texte(const uint8_t **p, const uint8_t *fin, size_t longueur, char *texte, size_t taille)
{
    if (longueur >= taille || (size_t)(fin - *p) < longueur || memchr(*p, 0, longueur))
        return 0;
    memcpy(texte, *p, longueur);
    texte[longueur] = 0;
    *p += longueur;
    return 1;
}

static uint32_t u32_lu(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int lire_liste_bouton(const uint8_t *tampon, size_t taille, ListeBouton *liste)
{
    if (taille < 14)
        return 0;
    const uint8_t *p = tampon, *fin = tampon + taille;
    liste->identifiant = (uint64_t)u32_lu(p + 4) << 32 | u32_lu(p);
    liste->numero = u32_lu(p + 8);
    liste->nb_elements = p[12];
    liste->nb_icones = p[13];
    p += 14;
    if (liste->nb_elements > MAX_ELEMENTS_LISTE || liste->nb_icones > MAX_ELEMENTS_LISTE)
        return 0;
    for (int i = 0; i < liste->nb_elements; i++) {
        ElementListe *e = &liste->elements[i];
        if (fin - p < 5)
            return 0;
        e->genre = p[0];
        e->icone = p[1];
        size_t categorie = p[2];
        p += 3;
        if (!prendre_texte(&p, fin, categorie, e->categorie, sizeof e->categorie) || fin - p < 2)
            return 0;
        size_t titre = (size_t)p[0] | (size_t)p[1] << 8;
        p += 2;
        if (!prendre_texte(&p, fin, titre, e->titre, sizeof e->titre) ||
            !element_valide(e, categorie, titre, liste->nb_icones))
            return 0;
    }
    size_t icones = (size_t)liste->nb_icones * TAILLE_ICONE_LISTE;
    if ((size_t)(fin - p) != icones)
        return 0;
    memcpy(liste->icones, p, icones);
    return 1;
}

void ecrire_choix_liste(const ChoixListe *choix, uint8_t tampon[TAILLE_CHOIX_LISTE])
{
    uint8_t *p = ecrire_u32_protocole(tampon, (uint32_t)choix->identifiant);
    p = ecrire_u32_protocole(p, (uint32_t)(choix->identifiant >> 32));
    p = ecrire_u32_protocole(p, choix->numero);
    p = ecrire_u32_protocole(p, choix->rang);
    p = ecrire_u32_protocole(p, (uint32_t)choix->x);
    ecrire_u32_protocole(p, (uint32_t)choix->y);
}

int lire_choix_liste(const uint8_t *tampon, size_t taille, ChoixListe *choix)
{
    if (taille != TAILLE_CHOIX_LISTE)
        return 0;
    choix->identifiant = (uint64_t)u32_lu(tampon + 4) << 32 | u32_lu(tampon);
    choix->numero = u32_lu(tampon + 8);
    choix->rang = u32_lu(tampon + 12);
    choix->x = (int32_t)u32_lu(tampon + 16);
    choix->y = (int32_t)u32_lu(tampon + 20);
    return choix->rang < MAX_ELEMENTS_LISTE;
}

int est_tache_liste(const ElementListe *element)
{
    return element->genre == ELEMENT_TACHE || element->genre == ELEMENT_SEPARATEUR;
}

static int meme_rubrique(const ElementListe *a, const ElementListe *b)
{
    if (est_tache_liste(a) || est_tache_liste(b))
        return est_tache_liste(a) && est_tache_liste(b);
    return a->genre == b->genre && strcmp(a->categorie, b->categorie) == 0;
}

static int rubriques_montrees_en_entier(const ListeBouton *liste, const RubriqueListe *rubriques, int nb, int lignes)
{
    for (int i = 0; i < nb; i++) {
        if (est_tache_liste(&liste->elements[rubriques[i].debut]))
            continue;
        if (lignes < 2 || rubriques[i].montres > lignes)
            return 0;
        lignes -= rubriques[i].montres;
    }
    return 1;
}

int decouper_en_rubriques(const ListeBouton *liste, RubriqueListe rubriques[MAX_ELEMENTS_LISTE])
{
    int nb = 0, lignes = LIGNES_MONTREES_LISTE;
    for (int debut = 0, fin; debut < liste->nb_elements; debut = fin) {
        for (fin = debut + 1; fin < liste->nb_elements; fin++)
            if (!meme_rubrique(&liste->elements[debut], &liste->elements[fin]))
                break;
        rubriques[nb++] = (RubriqueListe){ debut, fin, fin - debut };
    }
    for (int i = 0; i < liste->nb_elements; i++)
        lignes -= liste->elements[i].genre == ELEMENT_TACHE;
    while (!rubriques_montrees_en_entier(liste, rubriques, nb, lignes)) {
        // À longueur égale, la dernière : c'est elle que l'Explorateur couperait
        RubriqueListe *longue = NULL;
        for (int i = 0; i < nb; i++)
            if (!est_tache_liste(&liste->elements[rubriques[i].debut]) && (!longue || rubriques[i].montres >= longue->montres))
                longue = &rubriques[i];
        if (longue->montres <= 1)
            break;
        longue->montres--;
    }
    return nb;
}
