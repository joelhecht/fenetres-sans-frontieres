// Touche frappée, telle que la reçoit un crochet clavier de bas niveau, traduite en code USB (codes_touches.h)
#ifndef FRAPPE_WINDOWS_H
#define FRAPPE_WINDOWS_H

#include <windows.h>

#include <stdint.h>

// D'après le code de balayage ou, s'il manque, d'après la touche virtuelle : le clavier tactile de Windows simule ainsi
// l'espace et les flèches. Renvoie 0 si la touche n'a pas de code USB connu, ou si c'est du texte simulé sans touche.
uint16_t usage_usb_de_frappe(const KBDLLHOOKSTRUCT *frappe);

#endif
