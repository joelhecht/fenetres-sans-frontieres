#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "presents.h"

#include "diffusion.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SOCKET prise = INVALID_SOCKET;
static char nom_ici[TAILLE_MAX_NOM_POSTE];

// Poste visé : une recherche dont le numéro n'est plus le bon est abandonnée
#define MAX_ADRESSES_VISEES 8
#define PERIODE_RECHERCHE_NOM_MS 2000
typedef struct {
    LONG numero;
    char nom[TAILLE_MAX_ADRESSE];
} RechercheNom;
static SRWLOCK verrou_vise = SRWLOCK_INIT;
static LONG numero_vise;
static char nom_vise[TAILLE_MAX_ADRESSE];
static struct in_addr adresses_visees[MAX_ADRESSES_VISEES];
static int nb_visees;

int ouvrir_presence(void)
{
    WSADATA donnees;
    if (WSAStartup(MAKEWORD(2, 2), &donnees) != 0)
        return 0;
    DWORD taille = sizeof nom_ici;
    if (!GetComputerNameA(nom_ici, &taille))
        nom_ici[0] = 0;
    prise = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (prise == INVALID_SOCKET)
        return 0;
    BOOL oui = TRUE;
    setsockopt(prise, SOL_SOCKET, SO_BROADCAST, (const char *)&oui, sizeof oui);
    // Port choisi par Windows : celui des annonces est au partage
    struct sockaddr_in adresse = {0};
    adresse.sin_family = AF_INET;
    adresse.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(prise, (struct sockaddr *)&adresse, sizeof adresse) == SOCKET_ERROR) {
        closesocket(prise);
        prise = INVALID_SOCKET;
        return 0;
    }
    u_long non_bloquant = 1;
    ioctlsocket(prise, FIONBIO, &non_bloquant);
    return 1;
}

SOCKET prise_presence(void)
{
    return prise;
}

void demander_presents(void)
{
    struct in_addr diffusions[MAX_DIFFUSIONS];
    int nombre = adresses_de_diffusion(diffusions, MAX_DIFFUSIONS);
    uint8_t question[TAILLE_QUESTION];
    size_t taille = ecrire_question(question, sizeof question);
    if (taille && prise != INVALID_SOCKET)
        diffuser_message(prise, diffusions, nombre, PORT_ANNONCES, question, (int)taille);
    AcquireSRWLockShared(&verrou_vise);
    if (taille && prise != INVALID_SOCKET && nb_visees)
        diffuser_message(prise, adresses_visees, nb_visees, PORT_ANNONCES, question, (int)taille);
    ReleaseSRWLockShared(&verrou_vise);
}

// Windows peut mettre plusieurs secondes à dire qu'un nom est introuvable, et un poste qui s'allume le devient plus tard
static DWORD WINAPI chercher_nom(LPVOID parametre)
{
    RechercheNom *recherche = parametre;
    WSADATA donnees;
    int trouve = WSAStartup(MAKEWORD(2, 2), &donnees) != 0;
    const int demarre = !trouve;
    while (!trouve && InterlockedCompareExchange(&numero_vise, 0, 0) == recherche->numero) {
        struct addrinfo voulu = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *liste = NULL;
        if (getaddrinfo(recherche->nom, NULL, &voulu, &liste) == 0) {
            AcquireSRWLockExclusive(&verrou_vise);
            if (numero_vise == recherche->numero)
                for (struct addrinfo *a = liste; a && nb_visees < MAX_ADRESSES_VISEES; a = a->ai_next)
                    adresses_visees[nb_visees++] = ((struct sockaddr_in *)a->ai_addr)->sin_addr;
            ReleaseSRWLockExclusive(&verrou_vise);
            freeaddrinfo(liste);
            trouve = 1;
        } else {
            Sleep(PERIODE_RECHERCHE_NOM_MS);
        }
    }
    if (demarre)
        WSACleanup();
    free(recherche);
    return 0;
}

void viser_poste(const char *nom)
{
    RechercheNom *recherche = nom ? calloc(1, sizeof *recherche) : NULL;
    AcquireSRWLockExclusive(&verrou_vise);
    const LONG numero = InterlockedIncrement(&numero_vise);
    nb_visees = 0;
    strcpy_s(nom_vise, sizeof nom_vise, nom ? nom : "");
    ReleaseSRWLockExclusive(&verrou_vise);
    if (!recherche)
        return;
    recherche->numero = numero;
    strcpy_s(recherche->nom, sizeof recherche->nom, nom);
    HANDLE fil = CreateThread(NULL, 0, chercher_nom, recherche, 0, NULL);
    if (fil)
        CloseHandle(fil);
    else
        free(recherche);
}

const PostePresent *poste_vise(const Presents *presents)
{
    const PostePresent *vise = nom_vise[0] ? poste_present(presents, nom_vise) : NULL;
    AcquireSRWLockShared(&verrou_vise);
    for (int k = 0; !vise && k < presents->nombre; k++)
        for (int i = 0; i < nb_visees; i++) {
            char adresse[TAILLE_MAX_ADRESSE_IP];
            if (inet_ntop(AF_INET, &adresses_visees[i], adresse, sizeof adresse) &&
                strcmp(adresse, presents->postes[k].adresse) == 0)
                vise = &presents->postes[k];
        }
    ReleaseSRWLockShared(&verrou_vise);
    return vise;
}

int lire_reponses(Presents *presents)
{
    int change = 0;
    for (;;) {
        uint8_t message[TAILLE_MAX_REPONSE + 1];
        struct sockaddr_in source = {0};
        int longueur_source = sizeof source;
        int taille = recvfrom(prise, (char *)message, sizeof message, 0, (struct sockaddr *)&source, &longueur_source);
        if (taille <= 0)
            return change;
        PostePresent reponse = {0};
        uint16_t port;
        if (!lire_reponse(message, (size_t)taille, reponse.nom, &reponse.etat, reponse.lie_a, &port, &reponse.protocole) ||
            _stricmp(reponse.nom, nom_ici) == 0 ||
            !inet_ntop(AF_INET, &source.sin_addr, reponse.adresse, sizeof reponse.adresse))
            continue;
        reponse.instant = GetTickCount64();
        // Un poste qui répond depuis deux adresses (filaire et Wi-Fi) garde celle de sa dernière réponse
        int k = 0;
        while (k < presents->nombre && _stricmp(presents->postes[k].nom, reponse.nom) != 0)
            k++;
        if (k == presents->nombre) {
            if (presents->nombre == MAX_PRESENTS)
                continue;
            presents->nombre++;
            change = 1;
        } else {
            const PostePresent *avant = &presents->postes[k];
            change |= avant->etat != reponse.etat || avant->protocole != reponse.protocole ||
                      strcmp(avant->lie_a, reponse.lie_a) != 0 || strcmp(avant->adresse, reponse.adresse) != 0;
        }
        presents->postes[k] = reponse;
    }
}

int oublier_absents(Presents *presents)
{
    ULONGLONG maintenant = GetTickCount64();
    int change = 0;
    for (int k = 0; k < presents->nombre;) {
        if (maintenant - presents->postes[k].instant >= DUREE_PRESENCE_MS) {
            presents->postes[k] = presents->postes[--presents->nombre];
            change = 1;
        } else {
            k++;
        }
    }
    return change;
}

void fermer_presence(void)
{
    if (prise != INVALID_SOCKET)
        closesocket(prise);
    prise = INVALID_SOCKET;
}

int chercher_presents(DWORD duree_ms, Presents *presents)
{
    memset(presents, 0, sizeof *presents);
    if (!ouvrir_presence())
        return 0;
    demander_presents();
    ULONGLONG fin = GetTickCount64() + duree_ms;
    while (GetTickCount64() < fin) {
        fd_set lisibles;
        FD_ZERO(&lisibles);
        FD_SET(prise, &lisibles);
        struct timeval attente = {0, 100 * 1000};
        if (select(0, &lisibles, NULL, NULL, &attente) > 0)
            lire_reponses(presents);
    }
    fermer_presence();
    return 1;
}

const PostePresent *poste_present(const Presents *presents, const char *nom)
{
    for (int k = 0; k < presents->nombre; k++)
        if (_stricmp(presents->postes[k].nom, nom) == 0)
            return &presents->postes[k];
    return NULL;
}

const char *texte_presence(const PostePresent *present, const char *ce_poste, char *tampon, size_t taille)
{
    if (!present)
        return "absent";
    const char *version = present->protocole < VERSION_PROTOCOLE   ? ", version plus ancienne"
                          : present->protocole > VERSION_PROTOCOLE ? ", version plus récente"
                                                                   : "";
    if (present->etat != PRESENCE_LIE)
        snprintf(tampon, taille, "%s%s", present->etat == PRESENCE_PAUSE ? "en pause" : "présent", version);
    else if (_stricmp(present->lie_a, ce_poste) == 0)
        snprintf(tampon, taille, "lié à ce poste%s", version);
    else
        snprintf(tampon, taille, "lié à %s%s", present->lie_a, version);
    return tampon;
}
