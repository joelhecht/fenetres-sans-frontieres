// Codes des touches du clavier. Sur le réseau, une touche est désignée par son code USB (page « clavier » des
// périphériques d'interface humaine), qui ne dépend ni du système ni de la disposition du clavier :
// c'est la place de la touche, pas le caractère qu'elle produit. Code portable.
#ifndef CODES_TOUCHES_H
#define CODES_TOUCHES_H

#include <stdint.h>

// Code de balayage du jeu n° 1 (celui de Windows), avec 0xE000 ajouté pour les touches étendues (préfixe E0)
#define BALAYAGE_ETENDU 0xE000u

// Renvoie 0 si la touche n'a pas de code USB connu
uint16_t usage_usb_de_balayage(uint16_t balayage);

// Renvoie 0 si le code USB ne correspond à aucune touche connue
uint16_t balayage_d_usage_usb(uint16_t usage);

#endif
