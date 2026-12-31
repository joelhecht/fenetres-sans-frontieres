// Tests de la règle de bascule entre tuiles et flux vidéo, et du comptage des tuiles changées.
#include "bascule_video.h"
#include "tuiles.h"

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

// Envoie des images à 30 par seconde pendant duree ms, chacune avec cette part (pour mille) de tuiles changées.
// L'envoi tourne plus vite : un tour sans image entre deux images. Renvoie le mode de la dernière image ;
// *maintenant avance d'autant.
static int images(BasculeVideo *b, uint64_t *maintenant, uint64_t duree, uint32_t part)
{
    int mode = 0;
    for (uint64_t t = 0; t < duree; t += 33) {
        bascule_immobile(b, *maintenant + 16);
        *maintenant += 33;
        mode = bascule_image(b, *maintenant, 1920, 1080, part, 1000);
    }
    return mode;
}

static void tester_entree(void)
{
    BasculeVideo b;
    initialiser_bascule(&b);
    uint64_t t = 1000;
    // Moins de 8 images : pas encore de vidéo, même si tout change
    VERIFIER(images(&b, &t, 200, 1000) == 0);
    VERIFIER(images(&b, &t, 100, 1000) == 1);

    // Texte qu'on tape : peu de tuiles changées, toujours en tuiles
    initialiser_bascule(&b);
    VERIFIER(images(&b, &t, 3000, 20) == 0);
    // Juste sous le seuil d'entrée, puis juste dessus
    VERIFIER(images(&b, &t, 2000, 249) == 0);
    VERIFIER(images(&b, &t, 1000, 250) == 1);

    // Fenêtre trop petite : en tuiles quoi qu'il arrive
    initialiser_bascule(&b);
    int mode = 0;
    for (int i = 0; i < 60; i++)
        mode = bascule_image(&b, t += 33, 319, 1080, 1000, 1000);
    VERIFIER(mode == 0);
    for (int i = 0; i < 60; i++)
        mode = bascule_image(&b, t += 33, 1920, 239, 1000, 1000);
    VERIFIER(mode == 0);

    // Fenêtre lente (5 images par seconde), l'envoi tournant plus vite qu'elle : des tours sans image entre ses images,
    // en tuiles
    initialiser_bascule(&b);
    for (int i = 0; i < 20; i++) {
        bascule_immobile(&b, t + 100);
        mode = bascule_image(&b, t += 200, 1920, 1080, 1000, 1000);
    }
    VERIFIER(mode == 0);
}

// Envoi trop lent pour la fenêtre : il prend 6 images par seconde, et en trouve une nouvelle à chaque tour
static void tester_envoi_sature(void)
{
    BasculeVideo b;
    initialiser_bascule(&b);
    uint64_t t = 1000;
    int mode = 0;
    for (int i = 0; i < 3; i++)
        mode = bascule_image(&b, t += 166, 1920, 1080, 1000, 1000);
    VERIFIER(mode == 0);
    VERIFIER(bascule_image(&b, t += 166, 1920, 1080, 1000, 1000) == 1);

    // Un tour sans image dans la dernière seconde : il faut 8 images
    initialiser_bascule(&b);
    t += 10000;
    bascule_immobile(&b, t);
    for (int i = 0; i < 6; i++)
        mode = bascule_image(&b, t += 166, 1920, 1080, 1000, 1000);
    VERIFIER(mode == 0);
    // Plus aucun tour sans image depuis une seconde : vidéo
    mode = bascule_image(&b, t += 166, 1920, 1080, 1000, 1000);
    VERIFIER(mode == 1);

    // Saturé, mais peu de tuiles changées : en tuiles
    initialiser_bascule(&b);
    for (int i = 0; i < 12; i++)
        mode = bascule_image(&b, t += 166, 1920, 1080, 100, 1000);
    VERIFIER(mode == 0);
}

static void tester_immobile(void)
{
    BasculeVideo b;
    initialiser_bascule(&b);
    uint64_t t = 1000;
    VERIFIER(images(&b, &t, 500, 800) == 1);
    uint64_t debut = b.debut_video;
    // Arrêt avant les 2 s en vidéo : on attend qu'elles soient passées
    VERIFIER(bascule_immobile(&b, t + 299) == 0);
    VERIFIER(bascule_immobile(&b, t + 400) == 0);
    VERIFIER(bascule_immobile(&b, debut + BASCULE_DUREE_MIN_MS - 1) == 0);
    VERIFIER(bascule_immobile(&b, debut + BASCULE_DUREE_MIN_MS) == 1);
    VERIFIER(b.en_video == 0);
    // Une fois revenue, plus rien à faire
    VERIFIER(bascule_immobile(&b, debut + 5000) == 0);

    // Après 2 s en vidéo : retour 300 ms après la dernière image, pas avant
    initialiser_bascule(&b);
    VERIFIER(images(&b, &t, 3000, 800) == 1);
    VERIFIER(bascule_immobile(&b, t + BASCULE_IMMOBILE_MS - 1) == 0);
    VERIFIER(bascule_immobile(&b, t + BASCULE_IMMOBILE_MS) == 1);
    // Le mouvement reprend : l'historique récent ramène vite la vidéo
    t += BASCULE_IMMOBILE_MS;
    VERIFIER(images(&b, &t, 100, 800) == 1);
}

static void tester_part_faible(void)
{
    BasculeVideo b;
    initialiser_bascule(&b);
    uint64_t t = 1000;
    VERIFIER(images(&b, &t, 3000, 800) == 1);
    // Sous 5 % pendant moins de 2 s : toujours en vidéo
    VERIFIER(images(&b, &t, 1900, 49) == 1);
    // Une image au-dessus remet le décompte à zéro
    VERIFIER(images(&b, &t, 33, 60) == 1);
    VERIFIER(images(&b, &t, 1900, 10) == 1);
    VERIFIER(images(&b, &t, 200, 10) == 0);
    // Entre 5 et 25 % : la vidéo reste
    initialiser_bascule(&b);
    VERIFIER(images(&b, &t, 1000, 800) == 1);
    VERIFIER(images(&b, &t, 5000, 100) == 1);
}

// Fenêtre qu'on étire : tout change à chaque image parce que la taille change, en tuiles du début à la fin
static void tester_etirement(void)
{
    BasculeVideo b;
    initialiser_bascule(&b);
    uint64_t t = 1000;
    int en_video = 0;
    for (uint32_t i = 0; i < 50; i++)
        en_video += bascule_image(&b, t += 100, 1000 + 12 * i, 600, 1000, 1000);
    VERIFIER(en_video == 0);
    // Chaque taille livrée deux fois
    initialiser_bascule(&b);
    for (uint32_t i = 0; i < 50; i++)
        en_video += bascule_image(&b, t += 50, 1000, 400 + 6 * (i / 2), 1000, 1000);
    VERIFIER(en_video == 0);

    // Vidéo étirée : en tuiles dès la première nouvelle taille, puis de nouveau en vidéo une fois la taille fixée
    initialiser_bascule(&b);
    VERIFIER(images(&b, &t, 1000, 1000) == 1);
    for (uint32_t i = 1; i <= 20; i++)
        en_video += bascule_image(&b, t += 33, 1920 - 10 * i, 1080, 1000, 1000);
    VERIFIER(en_video == 0);
    VERIFIER(images(&b, &t, 200, 1000) == 0);
    VERIFIER(images(&b, &t, 150, 1000) == 1);
}

static void tester_comptage(void)
{
    uint32_t largeur = 200, hauteur = 130;  // 4 × 3 tuiles, les dernières incomplètes
    size_t pas = (size_t)largeur * 4;
    uint8_t *a = calloc(pas * hauteur, 1), *b = calloc(pas * hauteur, 1);
    uint32_t total;
    VERIFIER(compter_tuiles_changees(a, b, largeur, hauteur, pas, &total) == 0);
    VERIFIER(total == 12);
    VERIFIER(compter_tuiles_changees(a, NULL, largeur, hauteur, pas, &total) == 12);
    b[0] = 1;                                     // tuile (0,0)
    b[(size_t)129 * pas + 199 * 4 + 3] = 1;       // dernier pixel : tuile du coin bas droit
    b[(size_t)64 * pas + 64 * 4] = 1;             // tuile (1,1)
    b[(size_t)63 * pas + 63 * 4] = 2;             // encore la tuile (0,0)
    VERIFIER(compter_tuiles_changees(a, b, largeur, hauteur, pas, &total) == 3);
    free(a);
    free(b);
}

int main(void)
{
    tester_entree();
    tester_envoi_sature();
    tester_immobile();
    tester_part_faible();
    tester_etirement();
    tester_comptage();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs ? 1 : 0;
}
