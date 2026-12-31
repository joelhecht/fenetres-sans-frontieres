#ifndef CLAVIER_VISUEL_H
#define CLAVIER_VISUEL_H

// Ouvre ou ferme le clavier visuel de Windows, comme son bouton de la barre des tâches. Le fil appelant doit avoir
// initialisé COM. Renvoie 0 en cas d'échec.
int basculer_clavier_visuel(void);

#endif
