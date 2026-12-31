// Aiguillage des touches qu'un poste reçoit de l'autre, quand le clavier de l'utilisateur de l'autre poste vise une
// de ses propres fenêtres, montrée ici par un miroir : ces touches lui sont renvoyées, sauf les raccourcis du système,
// qui concernent le bureau que l'utilisateur regarde, celui de ce poste. Code portable.
//   - Alt+Tab, Alt+Échap, Ctrl+Échap sont joués ici. Les touches de modification déjà renvoyées y sont relâchées,
//     puis enfoncées ici ; le clavier cesse ensuite d'être renvoyé.
//   - La touche Windows, et Maj après elle, attendent la touche suivante : avec une flèche, elles sont renvoyées
//     (agrandir, ancrer ou changer d'écran la fenêtre visée) ; sinon, ou seules (menu Démarrer), elles sont jouées
//     ici, et le clavier cesse d'être renvoyé.
//   - Le relâchement d'une touche va là où est allé son appui.
#ifndef AIGUILLAGE_CLAVIER_H
#define AIGUILLAGE_CLAVIER_H

#include <stdint.h>

#define NB_USAGES_AIGUILLAGE 256
#define MAX_ACTIONS_TOUCHE 16

typedef enum {
    TOUCHE_ICI = 1,     // jouée sur ce poste
    TOUCHE_RENVOYEE = 2,  // renvoyée à l'autre poste
} DestinationTouche;

typedef struct {
    uint16_t usage;  // code USB
    uint8_t enfoncee;
    uint8_t destination;  // DestinationTouche
} ActionTouche;

typedef struct {
    uint8_t destinations[NB_USAGES_AIGUILLAGE];  // où est allé l'appui de chaque touche enfoncée, 0 sinon
    uint16_t windows_en_attente, maj_en_attente;
} AiguillageClavier;

// *renvoyer : 1 si le clavier vise une fenêtre de l'autre poste ; il passe à 0 après un raccourci du système.
// Écrit dans actions ce qu'il faut faire de la touche, dans l'ordre, et renvoie leur nombre (0 : touche en attente).
int aiguiller_touche(AiguillageClavier *aiguillage, int *renvoyer, uint16_t usage, int enfoncee,
                     ActionTouche actions[MAX_ACTIONS_TOUCHE]);

#endif
