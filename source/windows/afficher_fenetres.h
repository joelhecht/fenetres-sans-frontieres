// Fenêtres de l'autre poste montrées sur celui-ci, chacune par un miroir. Le fil de réception range ce qui
// arrive ; le fil principal l'applique aux miroirs.
#ifndef AFFICHER_FENETRES_H
#define AFFICHER_FENETRES_H

#include "liste_bouton.h"

#include <windows.h>

#include <stdint.h>

#include "fenetres_windows.h"

int demarrer_afficher_fenetres(HINSTANCE instance);
void arreter_afficher_fenetres(void);

// Appelées par le fil de réception, contenu déjà vérifié par la relecture du protocole. Les paquets vidéo sont
// décodés par un fil à part, et les tuiles qui les suivent appliquées par lui : le fil de réception reste libre pour
// la souris et le clavier de l'autre poste.
void recevoir_image(const uint8_t *contenu, uint32_t longueur);
void recevoir_video(const uint8_t *contenu, uint32_t longueur);
void recevoir_etat_fenetres(const uint8_t *contenu, uint32_t longueur);
void recevoir_curseur(const uint8_t *contenu, uint32_t longueur);
void recevoir_forme_curseur(const uint8_t *contenu, uint32_t longueur);
void recevoir_identite_fenetre(const uint8_t *contenu, uint32_t longueur);
void recevoir_icone_fenetre(const uint8_t *contenu, uint32_t longueur);
void recevoir_liste_bouton(const uint8_t *contenu, uint32_t longueur);
// Élément choisi ici dans la liste d'un miroir : l'autre poste l'ouvre
void envoyer_choix_liste(const ChoixListe *choix);

// La liaison est coupée (1) ou rétablie (0) : les titres des miroirs le disent, et le curseur de l'autre poste est
// caché pendant la coupure. Appelable depuis n'importe quel fil.
void signaler_coupure_liaison(int coupee);
// La coupure dure : les miroirs, figés jusque-là, sont retirés. Ceux des fenêtres encore montrées par l'autre poste
// reviennent à la reprise. Appelée par le fil de réception.
void retirer_miroirs_coupure(void);

// Les zones des miroirs (MESSAGE_ZONES_MIROIRS) partent au prochain relevé, même inchangées : liaison établie ou
// rétablie. Appelable depuis n'importe quel fil.
void renvoyer_zones_miroirs(void);

// Appelées par le fil principal
void appliquer_messages_recus(void);

// Appui sur un miroir, de l'utilisateur d'ici (la cible posée devant l'a reçu sans s'activer) ou de la souris de
// l'autre poste (l'appui est resté chez lui) : le miroir sous ce point est activé ici. demander_activation_miroir est
// appelable depuis n'importe quel fil ; activer_miroir_sous_le_point le fait, dans le fil principal.
void activer_miroir_sous_le_point(POINT point);
void demander_activation_miroir(POINT point);

// Appelable depuis n'importe quel fil : le miroir est devenu actif sans clic, l'autre poste activera la fenêtre
// d'origine. activer_origine_du_miroir fait l'envoi, dans le fil principal.
void demander_activation_origine(HWND miroir);
void activer_origine_du_miroir(HWND miroir);

// Appelée par le fil de l'interception. Renvoie 1 si le point est dans le cadre d'une fenêtre de l'autre poste.
int point_sur_fenetre_de_l_autre(POINT point);

// Pour les essais
Miroirs *miroirs_du_poste(void);
void lire_etat_recu(EtatFenetres *etat);
// Renvoient 0 si rien n'a encore été reçu pour cette fenêtre. pixels : COTE_MAX_ICONE × COTE_MAX_ICONE × 4 octets.
int lire_identite_recue(uint64_t identifiant, IdentiteFenetre *identite);
int lire_icone_recue(uint64_t identifiant, uint16_t *cote, uint8_t *pixels);
int lire_liste_recue(uint64_t identifiant, ListeBouton *liste);

#endif
