// Adresses de diffusion du poste : la diffusion générale, puis celle de chaque réseau IPv4 des cartes en service.
// La diffusion générale ne sort que par une carte, pas forcément celle du réseau local : un poste en filaire et en
// Wi-Fi, ou avec une carte virtuelle, a besoin des deux.
#ifndef DIFFUSION_H
#define DIFFUSION_H

#include <winsock2.h>

#include <stdint.h>

#define MAX_DIFFUSIONS 16

// Renvoie le nombre d'adresses écrites, au moins 1 (la diffusion générale)
int adresses_de_diffusion(struct in_addr *adresses, int max);
// Adresses IPv4 de ce poste, « 192.168.1.24, 10.0.0.5 » : celles des cartes reliées à un routeur, sinon toutes. Vide si
// aucune n'est connue.
void adresses_de_ce_poste(char *texte, size_t taille);
// Envoie le message à chacune, sur ce port
void diffuser_message(SOCKET prise, const struct in_addr *adresses, int nombre, uint16_t port, const uint8_t *message,
                      int taille);

#endif
