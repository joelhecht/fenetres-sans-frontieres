// Tests de l'aiguillage des touches reçues de l'autre poste
#include "aiguillage_clavier.h"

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

#define LETTRE_A 0x04
#define TAB 0x2B
#define ECHAP 0x29
#define FLECHE_HAUT 0x52
#define LETTRE_E 0x08
#define CTRL 0xE0
#define MAJ 0xE1
#define ALT 0xE2
#define WINDOWS 0xE3

static ActionTouche actions[MAX_ACTIONS_TOUCHE];
static int nb_actions;

static void taper(AiguillageClavier *a, int *renvoyer, uint16_t usage, int enfoncee)
{
    nb_actions = aiguiller_touche(a, renvoyer, usage, enfoncee, actions);
}

static int action_est(int i, uint16_t usage, int enfoncee, uint8_t destination)
{
    return i < nb_actions && actions[i].usage == usage && actions[i].enfoncee == enfoncee &&
           actions[i].destination == destination;
}

static void tester_lettres(void)
{
    AiguillageClavier a;
    memset(&a, 0, sizeof a);
    int renvoyer = 1;
    taper(&a, &renvoyer, LETTRE_A, 1);
    VERIFIER(nb_actions == 1 && action_est(0, LETTRE_A, 1, TOUCHE_RENVOYEE));
    // Le clavier revient ici avant le relâchement : celui-ci va quand même où est allé l'appui
    renvoyer = 0;
    taper(&a, &renvoyer, LETTRE_A, 0);
    VERIFIER(nb_actions == 1 && action_est(0, LETTRE_A, 0, TOUCHE_RENVOYEE));
    taper(&a, &renvoyer, LETTRE_A, 1);
    VERIFIER(nb_actions == 1 && action_est(0, LETTRE_A, 1, TOUCHE_ICI));
    taper(&a, &renvoyer, LETTRE_A, 0);
    VERIFIER(nb_actions == 1 && action_est(0, LETTRE_A, 0, TOUCHE_ICI));
}

static void tester_alt_tab(void)
{
    AiguillageClavier a;
    memset(&a, 0, sizeof a);
    int renvoyer = 1;
    taper(&a, &renvoyer, ALT, 1);
    VERIFIER(nb_actions == 1 && action_est(0, ALT, 1, TOUCHE_RENVOYEE));
    // Tab avec Alt : Alt est relâché là-bas, enfoncé ici, puis Tab est joué ici
    taper(&a, &renvoyer, TAB, 1);
    VERIFIER(nb_actions == 3 && action_est(0, ALT, 0, TOUCHE_RENVOYEE) && action_est(1, ALT, 1, TOUCHE_ICI) &&
             action_est(2, TAB, 1, TOUCHE_ICI));
    VERIFIER(renvoyer == 0);
    taper(&a, &renvoyer, TAB, 0);
    VERIFIER(nb_actions == 1 && action_est(0, TAB, 0, TOUCHE_ICI));
    taper(&a, &renvoyer, TAB, 1);  // second Tab, Alt toujours enfoncé
    VERIFIER(nb_actions == 1 && action_est(0, TAB, 1, TOUCHE_ICI));
    taper(&a, &renvoyer, TAB, 0);
    taper(&a, &renvoyer, ALT, 0);
    VERIFIER(nb_actions == 1 && action_est(0, ALT, 0, TOUCHE_ICI));
}

static void tester_ctrl_echap(void)
{
    AiguillageClavier a;
    memset(&a, 0, sizeof a);
    int renvoyer = 1;
    taper(&a, &renvoyer, CTRL, 1);
    taper(&a, &renvoyer, ECHAP, 1);
    VERIFIER(nb_actions == 3 && action_est(0, CTRL, 0, TOUCHE_RENVOYEE) && action_est(1, CTRL, 1, TOUCHE_ICI) &&
             action_est(2, ECHAP, 1, TOUCHE_ICI));
    VERIFIER(renvoyer == 0);
    // Échap seul, clavier renvoyé : une touche ordinaire
    memset(&a, 0, sizeof a);
    renvoyer = 1;
    taper(&a, &renvoyer, ECHAP, 1);
    VERIFIER(nb_actions == 1 && action_est(0, ECHAP, 1, TOUCHE_RENVOYEE) && renvoyer == 1);
}

static void tester_windows(void)
{
    AiguillageClavier a;
    memset(&a, 0, sizeof a);
    int renvoyer = 1;
    // Windows + Maj + flèche haut : renvoyés, pour la fenêtre visée
    taper(&a, &renvoyer, WINDOWS, 1);
    VERIFIER(nb_actions == 0);
    taper(&a, &renvoyer, WINDOWS, 1);  // répétition automatique
    VERIFIER(nb_actions == 0);
    taper(&a, &renvoyer, MAJ, 1);
    VERIFIER(nb_actions == 0);
    taper(&a, &renvoyer, FLECHE_HAUT, 1);
    VERIFIER(nb_actions == 3 && action_est(0, WINDOWS, 1, TOUCHE_RENVOYEE) && action_est(1, MAJ, 1, TOUCHE_RENVOYEE) &&
             action_est(2, FLECHE_HAUT, 1, TOUCHE_RENVOYEE));
    taper(&a, &renvoyer, FLECHE_HAUT, 0);
    VERIFIER(nb_actions == 1 && action_est(0, FLECHE_HAUT, 0, TOUCHE_RENVOYEE));
    taper(&a, &renvoyer, MAJ, 0);
    VERIFIER(nb_actions == 1 && action_est(0, MAJ, 0, TOUCHE_RENVOYEE));
    taper(&a, &renvoyer, WINDOWS, 0);
    VERIFIER(nb_actions == 1 && action_est(0, WINDOWS, 0, TOUCHE_RENVOYEE) && renvoyer == 1);

    // Windows + E : joués ici, le clavier n'est plus renvoyé
    taper(&a, &renvoyer, WINDOWS, 1);
    taper(&a, &renvoyer, LETTRE_E, 1);
    VERIFIER(nb_actions == 2 && action_est(0, WINDOWS, 1, TOUCHE_ICI) && action_est(1, LETTRE_E, 1, TOUCHE_ICI));
    VERIFIER(renvoyer == 0);
    taper(&a, &renvoyer, LETTRE_E, 0);
    taper(&a, &renvoyer, WINDOWS, 0);
    VERIFIER(nb_actions == 1 && action_est(0, WINDOWS, 0, TOUCHE_ICI));

    // Windows seule : menu Démarrer de ce poste
    renvoyer = 1;
    taper(&a, &renvoyer, WINDOWS, 1);
    taper(&a, &renvoyer, WINDOWS, 0);
    VERIFIER(nb_actions == 2 && action_est(0, WINDOWS, 1, TOUCHE_ICI) && action_est(1, WINDOWS, 0, TOUCHE_ICI));
    VERIFIER(renvoyer == 0);
}

static void tester_clavier_ici(void)
{
    // Clavier non renvoyé : tout est joué ici, raccourcis compris, sans attente de la touche Windows
    AiguillageClavier a;
    memset(&a, 0, sizeof a);
    int renvoyer = 0;
    taper(&a, &renvoyer, WINDOWS, 1);
    VERIFIER(nb_actions == 1 && action_est(0, WINDOWS, 1, TOUCHE_ICI));
    taper(&a, &renvoyer, WINDOWS, 0);
    taper(&a, &renvoyer, ALT, 1);
    taper(&a, &renvoyer, TAB, 1);
    VERIFIER(nb_actions == 1 && action_est(0, TAB, 1, TOUCHE_ICI));
}

int main(void)
{
    tester_lettres();
    tester_alt_tab();
    tester_ctrl_echap();
    tester_windows();
    tester_clavier_ici();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
