#include "aiguillage_clavier.h"

// Codes USB des touches concernées
#define USAGE_TAB 0x2B
#define USAGE_ECHAP 0x29
#define USAGE_FLECHE_DROITE 0x4F
#define USAGE_FLECHE_HAUT 0x52
#define USAGE_CTRL_GAUCHE 0xE0
#define USAGE_MAJ_GAUCHE 0xE1
#define USAGE_ALT 0xE2
#define USAGE_WINDOWS_GAUCHE 0xE3
#define USAGE_CTRL_DROIT 0xE4
#define USAGE_MAJ_DROITE 0xE5
#define USAGE_ALT_GR 0xE6
#define USAGE_WINDOWS_DROITE 0xE7

typedef struct {
    AiguillageClavier *aiguillage;
    ActionTouche *actions;
    int nombre;
} Sortie;

// Ajoute une action et note où va la touche, pour son relâchement
static void sortir(Sortie *sortie, uint16_t usage, int enfoncee, uint8_t destination)
{
    if (sortie->nombre < MAX_ACTIONS_TOUCHE)
        sortie->actions[sortie->nombre++] = (ActionTouche){ usage, (uint8_t)(enfoncee != 0), destination };
    if (usage < NB_USAGES_AIGUILLAGE)
        sortie->aiguillage->destinations[usage] = enfoncee ? destination : 0;
}

static int est_windows(uint16_t usage)
{
    return usage == USAGE_WINDOWS_GAUCHE || usage == USAGE_WINDOWS_DROITE;
}

static int est_maj(uint16_t usage)
{
    return usage == USAGE_MAJ_GAUCHE || usage == USAGE_MAJ_DROITE;
}

static int renvoyee(const AiguillageClavier *a, uint16_t usage)
{
    return a->destinations[usage] == TOUCHE_RENVOYEE;
}

int aiguiller_touche(AiguillageClavier *aiguillage, int *renvoyer, uint16_t usage, int enfoncee,
                     ActionTouche actions[MAX_ACTIONS_TOUCHE])
{
    Sortie sortie = { aiguillage, actions, 0 };
    if (usage >= NB_USAGES_AIGUILLAGE) {
        sortir(&sortie, usage, enfoncee, *renvoyer ? TOUCHE_RENVOYEE : TOUCHE_ICI);
        return sortie.nombre;
    }

    // Windows en attente de la touche suivante
    uint16_t windows = aiguillage->windows_en_attente;
    if (windows) {
        if (usage == windows && enfoncee)
            return 0;  // répétition automatique
        if (est_maj(usage)) {
            aiguillage->maj_en_attente = enfoncee ? usage : 0;
            return 0;
        }
        uint16_t maj = aiguillage->maj_en_attente;
        if (enfoncee && usage >= USAGE_FLECHE_DROITE && usage <= USAGE_FLECHE_HAUT) {
            aiguillage->windows_en_attente = aiguillage->maj_en_attente = 0;
            sortir(&sortie, windows, 1, TOUCHE_RENVOYEE);
            if (maj)
                sortir(&sortie, maj, 1, TOUCHE_RENVOYEE);
            sortir(&sortie, usage, 1, TOUCHE_RENVOYEE);
            return sortie.nombre;
        }
        if (enfoncee || usage == windows) {
            // Raccourci de ce poste, ou Windows seule : le clavier revient ici
            aiguillage->windows_en_attente = aiguillage->maj_en_attente = 0;
            *renvoyer = 0;
            sortir(&sortie, windows, 1, TOUCHE_ICI);
            if (maj)
                sortir(&sortie, maj, 1, TOUCHE_ICI);
            sortir(&sortie, usage, enfoncee, TOUCHE_ICI);
            return sortie.nombre;
        }
        // Relâchement d'une touche enfoncée avant Windows : ci-dessous, comme les autres
    }

    // Relâchement, ou répétition d'une touche déjà enfoncée : là où est allé l'appui
    uint8_t deja = aiguillage->destinations[usage];
    if (!enfoncee || deja) {
        sortir(&sortie, usage, enfoncee, deja ? deja : *renvoyer ? TOUCHE_RENVOYEE : TOUCHE_ICI);
        return sortie.nombre;
    }
    if (!*renvoyer) {
        sortir(&sortie, usage, 1, TOUCHE_ICI);
        return sortie.nombre;
    }
    if (est_windows(usage)) {
        aiguillage->windows_en_attente = usage;
        return 0;
    }
    int alt = renvoyee(aiguillage, USAGE_ALT);
    int ctrl = renvoyee(aiguillage, USAGE_CTRL_GAUCHE) || renvoyee(aiguillage, USAGE_CTRL_DROIT);
    if ((alt && (usage == USAGE_TAB || usage == USAGE_ECHAP)) || (ctrl && usage == USAGE_ECHAP)) {
        // Les touches de modification déjà renvoyées sont relâchées là-bas et enfoncées ici, puis le raccourci suit
        static const uint16_t MODIFICATEURS[] = { USAGE_CTRL_GAUCHE, USAGE_MAJ_GAUCHE, USAGE_ALT, USAGE_CTRL_DROIT,
                                                  USAGE_MAJ_DROITE, USAGE_ALT_GR };
        for (unsigned i = 0; i < sizeof MODIFICATEURS / sizeof MODIFICATEURS[0]; i++) {
            if (renvoyee(aiguillage, MODIFICATEURS[i])) {
                sortir(&sortie, MODIFICATEURS[i], 0, TOUCHE_RENVOYEE);
                sortir(&sortie, MODIFICATEURS[i], 1, TOUCHE_ICI);
            }
        }
        *renvoyer = 0;
        sortir(&sortie, usage, 1, TOUCHE_ICI);
        return sortie.nombre;
    }
    sortir(&sortie, usage, 1, TOUCHE_RENVOYEE);
    return sortie.nombre;
}
