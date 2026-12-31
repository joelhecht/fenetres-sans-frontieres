// Tests de la correspondance entre codes de balayage et codes USB des touches.
#include "codes_touches.h"

#include <stdio.h>

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

int main(void)
{
    // Quelques touches dont le code USB est connu par la norme
    VERIFIER(usage_usb_de_balayage(0x01) == 0x29);                    // Échap
    VERIFIER(usage_usb_de_balayage(0x10) == 0x14);                    // A en AZERTY, Q en QWERTY
    VERIFIER(usage_usb_de_balayage(0x1C) == 0x28);                    // entrée
    VERIFIER(usage_usb_de_balayage(BALAYAGE_ETENDU | 0x1C) == 0x58);  // entrée du pavé
    VERIFIER(usage_usb_de_balayage(BALAYAGE_ETENDU | 0x38) == 0xE6);  // Alt Gr
    VERIFIER(usage_usb_de_balayage(0x38) == 0xE2);                    // Alt
    VERIFIER(usage_usb_de_balayage(BALAYAGE_ETENDU | 0x4B) == 0x50);  // flèche gauche
    VERIFIER(usage_usb_de_balayage(0x4B) == 0x5C);                    // 4 du pavé, même code sans E0
    VERIFIER(usage_usb_de_balayage(0x56) == 0x64);                    // < >
    VERIFIER(usage_usb_de_balayage(0x58) == 0x45);                    // F12
    // Maj droite : Windows la signale aussi comme étendue ; le rejeu se fait par la forme ordinaire
    VERIFIER(usage_usb_de_balayage(0x36) == 0xE5);
    VERIFIER(usage_usb_de_balayage(BALAYAGE_ETENDU | 0x36) == 0xE5);
    VERIFIER(balayage_d_usage_usb(0xE5) == 0x36);

    // Inconnues
    VERIFIER(usage_usb_de_balayage(0) == 0);
    VERIFIER(usage_usb_de_balayage(0x7F) == 0);
    VERIFIER(usage_usb_de_balayage(BALAYAGE_ETENDU | 0x01) == 0);
    VERIFIER(balayage_d_usage_usb(0) == 0);
    VERIFIER(balayage_d_usage_usb(0x01) == 0);  // code USB d'une erreur, pas d'une touche

    // Aller-retour sur tous les codes possibles : chaque touche connue retrouve son code, et un code USB
    // ne désigne jamais deux touches, hormis les deux formes de Maj droite
    int connues = 0;
    for (uint32_t prefixe = 0; prefixe <= BALAYAGE_ETENDU; prefixe += BALAYAGE_ETENDU) {
        for (uint32_t code = 1; code < 0x100; code++) {
            uint16_t balayage = (uint16_t)(prefixe | code);
            uint16_t usage = usage_usb_de_balayage(balayage);
            if (!usage)
                continue;
            connues++;
            uint16_t retour = balayage == (BALAYAGE_ETENDU | 0x36) ? 0x36 : balayage;
            VERIFIER(balayage_d_usage_usb(usage) == retour);
        }
    }
    VERIFIER(connues >= 104);
    printf("%d touche(s) connue(s)\n", connues);

    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
