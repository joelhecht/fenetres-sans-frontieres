// Enveloppe d'un objet de données : chaque appel reçu est transmis à l'objet enveloppé. Elle refuse toute autre
// interface, IMarshal compris : passé à un autre processus, l'objet l'est par COM, qui appelle l'enveloppe, et non
// directement l'objet enveloppé. Ainsi l'objet d'un glisser mené par le processus des cibles paraît venir de lui, au
// niveau ordinaire, même quand le partage élevé l'a créé. Sur demande, elle note chaque appel au journal.
#pragma once
#include <ole2.h>

// Enveloppe l'objet, en prenant sa propre référence sur lui ; renvoie l'objet lui-même (référence ajoutée) si la
// mémoire manque. nom préfixe chaque ligne de la trace.
IDataObject *envelopper_objet(IDataObject *objet, const char *nom);

// Les lignes de la trace vont à cette fonction plutôt qu'à la sortie standard (processus des cibles, dont la sortie
// est le tube vers le partage)
void rediriger_trace_enveloppe(void (*ecrire)(const char *texte));

// Vrai si la trace est demandée : version Debug seulement, et fichier C:\ProgramData\PartageFenetres\espion_glisser
// présent
int trace_enveloppe_demandee(void);
