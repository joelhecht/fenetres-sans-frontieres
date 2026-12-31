#include "noms_reseau.h"

#include <string.h>
#include <ws2tcpip.h>

#include "reglages.h"

#define MAX_NOMS_CHERCHES 64

typedef struct {
    char nom[TAILLE_MAX_ADRESSE];  // ne change pas pendant une recherche ; vide : place libre
    struct in_addr adresses[MAX_ADRESSES_NOM];
    int nb_adresses;
    int en_cours;
    int attendu;      // la tentative qui a lancé la recherche en attend la réponse
    int introuvable;  // d'après la dernière recherche finie
    ULONGLONG demande;
} NomCherche;

static SRWLOCK verrou = SRWLOCK_INIT;
static CONDITION_VARIABLE recherche_finie = CONDITION_VARIABLE_INIT;
static NomCherche cherches[MAX_NOMS_CHERCHES];

static int est_une_adresse(const char *nom, struct in_addr *adresse)
{
    return inet_pton(AF_INET, nom, adresse) == 1;
}

static DWORD WINAPI chercher_adresses(LPVOID parametre)
{
    NomCherche *cherche = parametre;
    struct in_addr trouvees[MAX_ADRESSES_NOM];
    int nombre = 0;
    WSADATA donnees;
    if (WSAStartup(MAKEWORD(2, 2), &donnees) == 0) {
        struct addrinfo voulu = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *liste = NULL;
        if (getaddrinfo(cherche->nom, NULL, &voulu, &liste) == 0) {
            for (struct addrinfo *a = liste; a && nombre < MAX_ADRESSES_NOM; a = a->ai_next)
                trouvees[nombre++] = ((struct sockaddr_in *)a->ai_addr)->sin_addr;
            freeaddrinfo(liste);
        }
        WSACleanup();
    }
    AcquireSRWLockExclusive(&verrou);
    memcpy(cherche->adresses, trouvees, nombre * sizeof trouvees[0]);
    cherche->nb_adresses = nombre;
    cherche->introuvable = nombre == 0;
    cherche->en_cours = cherche->attendu = 0;
    ReleaseSRWLockExclusive(&verrou);
    WakeAllConditionVariable(&recherche_finie);
    return 0;
}

// Sous verrou
static NomCherche *nom_connu(const char *nom)
{
    for (int k = 0; k < MAX_NOMS_CHERCHES; k++)
        if (cherches[k].nom[0] && _stricmp(cherches[k].nom, nom) == 0)
            return &cherches[k];
    return NULL;
}

// Sous verrou. Table pleine : le nom demandé il y a le plus longtemps laisse sa place, sauf pendant sa recherche.
static NomCherche *place_pour(const char *nom)
{
    NomCherche *place = NULL;
    for (int k = 0; k < MAX_NOMS_CHERCHES; k++)
        if (!cherches[k].en_cours && (!place || cherches[k].demande < place->demande))
            place = &cherches[k];
    if (place) {
        memset(place, 0, sizeof *place);
        strcpy_s(place->nom, sizeof place->nom, nom);
    }
    return place;
}

// Sous verrou
static void lancer_recherche(const char *nom)
{
    NomCherche *cherche = nom_connu(nom);
    if (!cherche)
        cherche = place_pour(nom);
    if (!cherche)
        return;
    cherche->demande = GetTickCount64();
    if (cherche->en_cours) {
        cherche->attendu = 0;
        return;
    }
    cherche->en_cours = 1;
    cherche->attendu = !cherche->introuvable;
    HANDLE fil = CreateThread(NULL, 0, chercher_adresses, cherche, 0, NULL);
    if (fil)
        CloseHandle(fil);
    else
        cherche->en_cours = cherche->attendu = 0;
}

static int reponse_attendue(void)
{
    for (int k = 0; k < MAX_NOMS_CHERCHES; k++)
        if (cherches[k].attendu)
            return 1;
    return 0;
}

void chercher_noms(const char *const *noms, int nombre, DWORD patience_ms)
{
    const ULONGLONG fin = GetTickCount64() + patience_ms;
    AcquireSRWLockExclusive(&verrou);
    // Une réponse trop lente pour la tentative d'avant n'est plus attendue
    for (int k = 0; k < MAX_NOMS_CHERCHES; k++)
        cherches[k].attendu = 0;
    for (int i = 0; i < nombre; i++) {
        struct in_addr adresse;
        if (!noms[i] || !noms[i][0] || strlen(noms[i]) >= TAILLE_MAX_ADRESSE || est_une_adresse(noms[i], &adresse))
            continue;
        int deja = 0;
        for (int k = 0; k < i && !deja; k++)
            deja = noms[k] && _stricmp(noms[k], noms[i]) == 0;
        if (!deja)
            lancer_recherche(noms[i]);
    }
    while (reponse_attendue()) {
        const ULONGLONG maintenant = GetTickCount64();
        if (maintenant >= fin || !SleepConditionVariableSRW(&recherche_finie, &verrou, (DWORD)(fin - maintenant), 0))
            break;
    }
    ReleaseSRWLockExclusive(&verrou);
}

int adresses_du_nom(const char *nom, struct in_addr *adresses, int max)
{
    if (!nom || !nom[0] || max < 1)
        return 0;
    if (est_une_adresse(nom, &adresses[0]))
        return 1;
    AcquireSRWLockShared(&verrou);
    const NomCherche *cherche = nom_connu(nom);
    int nombre = cherche ? min(cherche->nb_adresses, max) : 0;
    if (nombre)
        memcpy(adresses, cherche->adresses, nombre * sizeof adresses[0]);
    ReleaseSRWLockShared(&verrou);
    return nombre;
}
