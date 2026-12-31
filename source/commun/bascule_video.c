#include "bascule_video.h"

#include <string.h>

void initialiser_bascule(BasculeVideo *b)
{
    memset(b, 0, sizeof *b);
}

static void passer_en_tuiles(BasculeVideo *b)
{
    b->en_video = 0;
    b->debut_faible = 0;
}

// Moyenne des parts changées des images de la dernière seconde, et leur nombre
static uint32_t part_moyenne(const BasculeVideo *b, uint64_t maintenant, int *nb_images)
{
    uint64_t somme = 0;
    int nb = 0;
    for (int k = 1; k <= b->nb; k++) {
        int i = (b->prochaine - k + BASCULE_MAX_IMAGES) % BASCULE_MAX_IMAGES;
        if (maintenant - b->instants[i] >= BASCULE_FENETRE_MS)
            break;
        somme += b->parts[i];
        nb++;
    }
    *nb_images = nb;
    return nb ? (uint32_t)(somme / (uint64_t)nb) : 0;
}

int bascule_image(BasculeVideo *b, uint64_t maintenant, uint32_t largeur, uint32_t hauteur, uint32_t changees,
                  uint32_t total)
{
    int redimensionnee = b->largeur && (b->largeur != largeur || b->hauteur != hauteur);
    b->largeur = largeur;
    b->hauteur = hauteur;
    if (redimensionnee) {
        b->nb = 0;
        b->derniere_image = maintenant;
        passer_en_tuiles(b);
        return 0;
    }
    uint16_t part = total ? (uint16_t)((uint64_t)(changees > total ? total : changees) * 1000 / total) : 0;
    b->instants[b->prochaine] = maintenant;
    b->parts[b->prochaine] = part;
    b->prochaine = (b->prochaine + 1) % BASCULE_MAX_IMAGES;
    if (b->nb < BASCULE_MAX_IMAGES)
        b->nb++;
    b->derniere_image = maintenant;

    if (largeur < BASCULE_LARGEUR_MIN || hauteur < BASCULE_HAUTEUR_MIN) {
        passer_en_tuiles(b);
        return 0;
    }
    if (part < BASCULE_PART_SORTIE) {
        if (!b->debut_faible)
            b->debut_faible = maintenant;
    } else {
        b->debut_faible = 0;
    }

    if (b->en_video) {
        if (maintenant - b->debut_video >= BASCULE_DUREE_MIN_MS && b->debut_faible &&
            maintenant - b->debut_faible >= BASCULE_FAIBLE_MS)
            passer_en_tuiles(b);
        return b->en_video;
    }
    int nb_images;
    uint32_t moyenne = part_moyenne(b, maintenant, &nb_images);
    int sans_absence = !b->derniere_absence || maintenant - b->derniere_absence >= BASCULE_FENETRE_MS;
    int rapide = nb_images >= BASCULE_IMAGES_MIN || (nb_images >= BASCULE_IMAGES_SATUREES && sans_absence);
    if (rapide && moyenne >= BASCULE_PART_ENTREE) {
        b->en_video = 1;
        b->debut_video = maintenant;
    }
    return b->en_video;
}

int bascule_immobile(BasculeVideo *b, uint64_t maintenant)
{
    b->derniere_absence = maintenant;
    if (!b->en_video || maintenant - b->debut_video < BASCULE_DUREE_MIN_MS ||
        maintenant - b->derniere_image < BASCULE_IMMOBILE_MS)
        return 0;
    passer_en_tuiles(b);
    return 1;
}
