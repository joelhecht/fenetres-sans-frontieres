// Postes présents sur le réseau local, pour la fenêtre des postes : la question « qui est là ? » (annonce.h) est
// diffusée sur PORT_ANNONCES, et chaque partage qui tourne répond, lié ou non, à la prise de cette fenêtre.
// Le pare-feu de Windows laisse entrer une réponse directe à une diffusion pendant 3 s.
#ifndef PRESENTS_H
#define PRESENTS_H

#include <winsock2.h>

#include "annonce.h"
#include "reglages.h"

#define MAX_PRESENTS 32
#define DUREE_PRESENCE_MS 7000  // sans réponse depuis, le poste est compté absent

typedef struct {
    char nom[TAILLE_MAX_NOM_POSTE];
    char adresse[TAILLE_MAX_ADRESSE_IP];
    EtatPresence etat;
    char lie_a[TAILLE_MAX_NOM_POSTE];
    uint32_t protocole;  // sa version du protocole
    ULONGLONG instant;  // dernière réponse
} PostePresent;

typedef struct {
    int nombre;
    PostePresent postes[MAX_PRESENTS];
} Presents;

// Ouvre la prise des réponses. Renvoie 0 en cas d'échec.
int ouvrir_presence(void);
SOCKET prise_presence(void);
void demander_presents(void);
// La question est désormais posée aussi à ce nom ou cette adresse, qu'une diffusion n'atteint pas forcément. Il est cherché
// en arrière-plan, jusqu'à ce qu'il soit trouvé. NULL : plus aucun.
void viser_poste(const char *nom);
// Le poste visé s'il a répondu, reconnu à son nom ou à son adresse ; NULL sinon
const PostePresent *poste_vise(const Presents *presents);
// Lit les réponses arrivées, sans attendre, et les range dans presents (ce poste écarté). Renvoie 1 si la table a
// changé.
int lire_reponses(Presents *presents);
// Retire les postes muets depuis DUREE_PRESENCE_MS. Renvoie 1 si la table a changé.
int oublier_absents(Presents *presents);
void fermer_presence(void);

// Pour la ligne de commande : question, puis réponses pendant duree_ms
int chercher_presents(DWORD duree_ms, Presents *presents);
// Le poste nom (casse ignorée), ou NULL
const PostePresent *poste_present(const Presents *presents, const char *nom);
// État montré à l'utilisateur, NULL étant un poste absent. Le texte renvoyé est dans tampon, ou constant.
#define TAILLE_TEXTE_PRESENCE 128
const char *texte_presence(const PostePresent *present, const char *ce_poste, char *tampon, size_t taille);

#endif
