// Touche frappée traduite en code USB (frappe_windows.h)
#include "frappe_windows.h"

#include "codes_touches.h"

// Touches étendues que MapVirtualKey peut donner sans leur préfixe, sous le code de la touche du pavé numérique
static int touche_etendue(DWORD touche_virtuelle)
{
    switch (touche_virtuelle) {
    case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
    case VK_LEFT: case VK_UP: case VK_RIGHT: case VK_DOWN:
    case VK_INSERT: case VK_DELETE: case VK_DIVIDE:
    case VK_LWIN: case VK_RWIN: case VK_APPS: case VK_RCONTROL: case VK_RMENU:
        return 1;
    default:
        return 0;
    }
}

static uint16_t balayage_de_touche_virtuelle(DWORD touche_virtuelle)
{
    if (touche_virtuelle == VK_SNAPSHOT)
        return BALAYAGE_ETENDU | 0x37;  // MapVirtualKey donne le code d'Alt + Impression écran
    // Préfixe gardé : sans lui, « Volume + » (E0 30) passerait pour la touche B (30)
    UINT balayage = MapVirtualKeyW(touche_virtuelle, MAPVK_VK_TO_VSC_EX);
    if (!balayage)
        return 0;
    return (uint16_t)(balayage | (touche_etendue(touche_virtuelle) ? BALAYAGE_ETENDU : 0));
}

uint16_t usage_usb_de_frappe(const KBDLLHOOKSTRUCT *frappe)
{
    // Texte simulé sans touche : le code de balayage est celui du caractère
    if (frappe->vkCode == VK_PACKET || frappe->scanCode > 0xFF)
        return 0;
    uint16_t balayage = frappe->scanCode
                            ? (uint16_t)(frappe->scanCode | ((frappe->flags & LLKHF_EXTENDED) ? BALAYAGE_ETENDU : 0))
                            : balayage_de_touche_virtuelle(frappe->vkCode);
    return usage_usb_de_balayage(balayage);
}
