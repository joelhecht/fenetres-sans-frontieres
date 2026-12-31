// Découverte des postes sur le réseau local (annonce.h). Un fil écoute les annonces sur PORT_ANNONCES (UDP) et, tant que
// ce poste cherche l'autre, diffuse la sienne chaque seconde sur chaque réseau local : à l'adresse de diffusion de
// chaque carte, un poste en filaire et en Wi-Fi étant sur deux réseaux.
// Une diffusion bloquée (Wi-Fi qui isole les postes, autre sous-réseau) laisse les questions posées directement aux
// adresses connues (interroger_aussi), et les tentatives directes.
#ifndef DECOUVERTE_H
#define DECOUVERTE_H

#include <stdint.h>

#include "annonce.h"
#include "protocole.h"
#include "reglages.h"

#define DUREE_ANNONCE_MS 7000  // une annonce ou une réponse plus ancienne ne compte plus : le poste a pu partir
#define MAX_POSTES_ANNONCES 16

// port : port TCP de ce poste, dit dans ses annonces et ses réponses.
// Renvoie 0 si la découverte ne peut pas démarrer (port UDP déjà pris, par un autre partage sur ce poste par exemple).
// La première annonce de chaque poste et de chaque adresse est écrite au journal ; connu (peut être NULL), appelée
// par le fil de la découverte, dit si ce poste sera tenté, pour le préciser.
int demarrer_decouverte(const char *nom, uint16_t port, int (*connu)(const char *nom));
// Ce poste diffuse son annonce, ou cesse de la diffuser
void annoncer_ce_poste(int oui);
// La question est posée aussi à ces adresses, au plus MAX_INTERROGES ; les noms de la liste sont ignorés
#define MAX_INTERROGES 32
void interroger_aussi(const char *const *adresses, int nombre);
// État de ce poste, donné à qui demande « qui est là ? » (la fenêtre des postes) : lie_a, le poste lié, ne compte
// que pour PRESENCE_LIE
void decrire_presence(EtatPresence etat, const char *lie_a);

typedef struct {
    char nom[TAILLE_MAX_NOM_POSTE];
    char adresse[TAILLE_MAX_ADRESSE_IP];
    EtatPresence etat;  // PRESENCE_LIBRE pour une annonce : le poste cherche
    char lie_a[TAILLE_MAX_NOM_POSTE];
    uint16_t port;  // port TCP où le joindre
} PosteAnnonce;

// Postes annoncés, ou qui ont répondu à la question de ce poste (posée toutes les 5 s pendant les annonces), depuis
// moins de DUREE_ANNONCE_MS, le plus récent d'abord ; un poste vu à deux adresses y figure deux fois. Ce poste n'y
// figure pas. Renvoie leur nombre.
int postes_annonces(PosteAnnonce *postes, int max);

#endif
