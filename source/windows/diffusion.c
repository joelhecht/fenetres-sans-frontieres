#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "diffusion.h"

// À libérer par free ; NULL en cas d'échec
static IP_ADAPTER_ADDRESSES *lire_cartes(void)
{
    ULONG taille = 16 * 1024;
    IP_ADAPTER_ADDRESSES *cartes = NULL;
    ULONG resultat = ERROR_BUFFER_OVERFLOW;
    for (int essai = 0; essai < 3 && resultat == ERROR_BUFFER_OVERFLOW; essai++) {
        free(cartes);
        cartes = malloc(taille);
        if (!cartes)
            return NULL;
        resultat = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                                     GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS,
                                        NULL, cartes, &taille);
    }
    if (resultat == NO_ERROR)
        return cartes;
    free(cartes);
    return NULL;
}

static int en_service(const IP_ADAPTER_ADDRESSES *carte)
{
    return carte->OperStatus == IfOperStatusUp && carte->IfType != IF_TYPE_SOFTWARE_LOOPBACK;
}

int adresses_de_diffusion(struct in_addr *adresses, int max)
{
    int nombre = 0;
    if (max < 1)
        return 0;
    adresses[nombre++].s_addr = htonl(INADDR_BROADCAST);
    IP_ADAPTER_ADDRESSES *cartes = lire_cartes();
    for (IP_ADAPTER_ADDRESSES *carte = cartes; carte; carte = carte->Next) {
        if (!en_service(carte))
            continue;
        for (IP_ADAPTER_UNICAST_ADDRESS *a = carte->FirstUnicastAddress; a && nombre < max; a = a->Next) {
            ULONG longueur = a->OnLinkPrefixLength;
            if (a->Address.lpSockaddr->sa_family != AF_INET || longueur == 0 || longueur >= 31)
                continue;
            ULONG ip = ntohl(((struct sockaddr_in *)a->Address.lpSockaddr)->sin_addr.s_addr);
            ULONG masque = 0xFFFFFFFFu << (32 - longueur);
            adresses[nombre++].s_addr = htonl(ip | ~masque);
        }
    }
    free(cartes);
    return nombre;
}

void adresses_de_ce_poste(char *texte, size_t taille)
{
    texte[0] = 0;
    IP_ADAPTER_ADDRESSES *cartes = lire_cartes();
    // Les cartes virtuelles n'ont pas de routeur : elles ne comptent que si aucune carte n'en a
    for (int toutes = 0; toutes < 2 && !texte[0]; toutes++)
        for (IP_ADAPTER_ADDRESSES *carte = cartes; carte; carte = carte->Next) {
            if (!en_service(carte) || (!toutes && !carte->FirstGatewayAddress))
                continue;
            for (IP_ADAPTER_UNICAST_ADDRESS *a = carte->FirstUnicastAddress; a; a = a->Next) {
                char ip[INET_ADDRSTRLEN];
                if (a->Address.lpSockaddr->sa_family != AF_INET ||
                    !inet_ntop(AF_INET, &((struct sockaddr_in *)a->Address.lpSockaddr)->sin_addr, ip, sizeof ip) ||
                    strlen(texte) + strlen(ip) + 3 > taille)
                    continue;
                if (texte[0])
                    strcat_s(texte, taille, ", ");
                strcat_s(texte, taille, ip);
            }
        }
    free(cartes);
}

void diffuser_message(SOCKET prise, const struct in_addr *adresses, int nombre, uint16_t port, const uint8_t *message,
                      int taille)
{
    for (int k = 0; k < nombre; k++) {
        struct sockaddr_in cible = {0};
        cible.sin_family = AF_INET;
        cible.sin_port = htons(port);
        cible.sin_addr = adresses[k];
        sendto(prise, (const char *)message, taille, 0, (struct sockaddr *)&cible, sizeof cible);
    }
}
