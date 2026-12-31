// Tests de la traduction d'une touche frappée en code USB (frappe_windows.h)
#include "frappe_windows.h"

#include <stdio.h>

static int nb_verifications = 0, nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

static uint16_t traduire(DWORD touche_virtuelle, DWORD balayage, DWORD drapeaux)
{
    KBDLLHOOKSTRUCT frappe = { .vkCode = touche_virtuelle, .scanCode = balayage, .flags = drapeaux };
    return usage_usb_de_frappe(&frappe);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    // Clavier ordinaire : le code de balayage décide, et distingue les flèches du pavé numérique
    VERIFIER(traduire(VK_SPACE, 0x39, 0) == 0x2C);
    VERIFIER(traduire(VK_LEFT, 0x4B, LLKHF_EXTENDED) == 0x50);
    VERIFIER(traduire(VK_LEFT, 0x4B, 0) == 0x5C);

    // Clavier tactile de Windows : ni code de balayage ni marque de touche étendue, à l'appui comme au relâchement
    static const struct { DWORD touche; uint16_t usage; } TACTILE[] = {
        { VK_SPACE, 0x2C }, { VK_LEFT, 0x50 }, { VK_RIGHT, 0x4F }, { VK_UP, 0x52 }, { VK_DOWN, 0x51 },
    };
    for (size_t i = 0; i < sizeof TACTILE / sizeof TACTILE[0]; i++) {
        VERIFIER(traduire(TACTILE[i].touche, 0, LLKHF_INJECTED) == TACTILE[i].usage);
        VERIFIER(traduire(TACTILE[i].touche, 0, LLKHF_INJECTED | LLKHF_UP) == TACTILE[i].usage);
    }

    // Texte sans touche : une espace n'est pas la touche de code 0x20
    VERIFIER(traduire(VK_PACKET, L' ', LLKHF_INJECTED) == 0);
    VERIFIER(traduire(VK_PACKET, 0x20AC, LLKHF_INJECTED) == 0);
    // Touches multimédia et de navigation, sans code USB dans la table : aucune ne doit passer pour une autre
    for (DWORD touche = VK_BROWSER_BACK; touche <= VK_LAUNCH_APP2; touche++)
        VERIFIER(traduire(touche, 0, LLKHF_INJECTED) == 0);
    VERIFIER(traduire(VK_PAUSE, 0, LLKHF_INJECTED) == 0);

    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
