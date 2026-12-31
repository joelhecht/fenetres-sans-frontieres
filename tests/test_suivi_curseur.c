// Critère des scénarios secouer : un retard sur le curseur n'est pas un saut, une place où il n'est pas passé en est un
#include <stdio.h>

#include "../outils/suivi_curseur.h"

static int echecs;
#define VERIFIER(condition) \
    do { \
        if (!(condition)) { \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            echecs++; \
        } \
    } while (0)

#define NB_PAS 200
#define PAS_MS 16.0

static Position trajet[NB_PAS];

// Un secouage à moins de 150 px de (1000, 500), 30 px au plus par pas, toujours le même
static void secouer(void)
{
    uint32_t graine = 12345;
    Position p = { 1000, 500 };
    for (int i = 0; i < NB_PAS; i++) {
        graine = graine * 1103515245u + 12345u;
        int32_t dx = (int32_t)((graine >> 16) % 61) - 30;
        graine = graine * 1103515245u + 12345u;
        int32_t dy = (int32_t)((graine >> 16) % 61) - 30;
        p.x += p.x + dx > 1150 || p.x + dx < 850 ? -dx : dx;
        p.y += p.y + dy > 650 || p.y + dy < 350 ? -dy : dy;
        trajet[i] = p;
    }
}

static Zone fenetre_sous(Position curseur, int32_t ecart_x, int32_t ecart_y, int32_t largeur, int32_t hauteur)
{
    Zone z = { curseur.x - ecart_x, curseur.y - ecart_y, curseur.x - ecart_x + largeur, curseur.y - ecart_y + hauteur };
    return z;
}

// La fenêtre, en retard d'un nombre de pas, est décalée une fois sur periode (0 : jamais)
static SuiviCurseur jouer(int retard, int periode, int32_t decalage)
{
    static SuiviCurseur s;
    commencer_suivi(&s, trajet[0], fenetre_sous(trajet[0], 109, 16, 1378, 889), 0);
    for (int i = 1; i < NB_PAS; i++) {
        Zone z = fenetre_sous(trajet[i > retard ? i - retard : 0], 109, 16, 1378, 889);
        if (periode && i % periode == 0) {
            z.gauche += decalage;
            z.droite += decalage;
        }
        suivre_curseur(&s, trajet[i], z, i * PAS_MS);
    }
    return s;
}

int main(void)
{
    secouer();
    SuiviCurseur s = jouer(0, 0, 0);
    VERIFIER(s.sauts == 0 && s.retard_max == 0 && s.releves == NB_PAS - 1);
    // Deux pas de retard : ce que montre un miroir qui suit bien
    s = jouer(2, 0, 0);
    VERIFIER(s.sauts == 0 && s.retard_max > 0 && s.retard_max <= 2 * PAS_MS);
    // Trop en retard : elle ne suit plus
    s = jouer(20, 0, 0);
    VERIFIER(s.sauts > NB_PAS / 4);
    // Une fois sur dix à 200 px de sa place, sans autre défaut
    s = jouer(1, 10, 200);
    VERIFIER(s.sauts >= (NB_PAS - 1) / 10 - 2);

    // L'échelle de l'écran change : la moitié de la taille, donc de l'écart
    commencer_suivi(&s, trajet[0], fenetre_sous(trajet[0], 109, 16, 1378, 889), 0);
    suivre_curseur(&s, trajet[1], fenetre_sous(trajet[1], 54, 8, 686, 443), PAS_MS);
    suivre_curseur(&s, trajet[2], fenetre_sous(trajet[1], 109, 16, 1378, 889), 2 * PAS_MS);
    VERIFIER(s.sauts == 0 && s.changements_de_taille == 2);
    // Largeur arrondie par le programme, à la même échelle
    suivre_curseur(&s, trajet[2], fenetre_sous(trajet[2], 109, 16, 1245, 860), 2 * PAS_MS);
    VERIFIER(s.sauts == 0 && s.changements_de_taille == 3);
    // Taille changée, mais écart gardé : le curseur n'est plus au même point de la fenêtre
    suivre_curseur(&s, trajet[2], fenetre_sous(trajet[2], 109, 16, 686, 443), 3 * PAS_MS);
    VERIFIER(s.sauts == 1);

    // Curseur immobile : le retard compte depuis son dernier passage, pas depuis son arrivée
    commencer_suivi(&s, trajet[0], fenetre_sous(trajet[0], 10, 10, 100, 100), 0);
    for (int i = 1; i < 100; i++)
        suivre_curseur(&s, trajet[0], fenetre_sous(trajet[0], 10, 10, 100, 100), i * PAS_MS);
    VERIFIER(s.sauts == 0 && s.retard_max == 0);

    printf("%s\n", echecs ? "DES ÉCHECS" : "Tout est bon");
    return echecs != 0;
}
