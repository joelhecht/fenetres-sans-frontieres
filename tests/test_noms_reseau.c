// Recherche des noms de postes en arrière-plan, et tentative de connexion qui s'en sert. Le test compile lui-même
// noms_reseau.c, avec une recherche simulée : les durées ne dépendent pas du réseau.
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>

#include <stdio.h>
#include <string.h>

#include "reseau_windows.h"

static int echecs;
#define VERIFIER(condition) \
    do { \
        if (!(condition)) { \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            echecs++; \
        } \
    } while (0)

#define DUREE_LENTE_MS 1500
#define PATIENCE_MS 300
#define PROMPT_MS 150  // au plus, pour un appel qui n'attend rien

static volatile LONG recherches, en_meme_temps, le_plus_en_meme_temps, tardif_present, mobile_parti;

// ABSENT, INCONNU et TARDIF : introuvables au bout de DUREE_LENTE_MS, TARDIF jusqu'à son arrivée ;
// LENT : trouvé, mais aussi lentement ; MOBILE : trouvé tout de suite, jusqu'à son départ ; ICI : trouvé tout de suite
static int chercher_simule(const char *nom, const char *service, const struct addrinfo *voulu, struct addrinfo **liste)
{
    (void)service;
    (void)voulu;
    InterlockedIncrement(&recherches);
    const LONG ensemble = InterlockedIncrement(&en_meme_temps);
    if (ensemble > le_plus_en_meme_temps)
        le_plus_en_meme_temps = ensemble;
    const int absent = strcmp(nom, "ABSENT") == 0 || strcmp(nom, "INCONNU") == 0 ||
                       (strcmp(nom, "TARDIF") == 0 && !tardif_present) ||
                       (strcmp(nom, "MOBILE") == 0 && mobile_parti);
    if (absent || strcmp(nom, "LENT") == 0)
        Sleep(DUREE_LENTE_MS);
    InterlockedDecrement(&en_meme_temps);
    if (absent)
        return WSAHOST_NOT_FOUND;
    static struct sockaddr_in ici = { .sin_family = AF_INET };
    ici.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    static struct addrinfo reponse = { .ai_family = AF_INET, .ai_addrlen = sizeof ici };
    reponse.ai_addr = (struct sockaddr *)&ici;
    *liste = &reponse;
    return 0;
}

static void liberer_simule(struct addrinfo *liste)
{
    (void)liste;
}

#define getaddrinfo chercher_simule
#define freeaddrinfo liberer_simule
#include "../source/windows/noms_reseau.c"
#undef getaddrinfo
#undef freeaddrinfo

static DWORD duree_recherche(const char *nom)
{
    const ULONGLONG debut = GetTickCount64();
    chercher_noms(&nom, 1, PATIENCE_MS);
    return (DWORD)(GetTickCount64() - debut);
}

static int trouve(const char *nom)
{
    struct in_addr adresses[MAX_ADRESSES_NOM];
    return adresses_du_nom(nom, adresses, MAX_ADRESSES_NOM);
}

static void essayer_les_noms(void)
{
    struct in_addr adresse;
    // Une adresse n'est pas cherchée ; ni nom, ni nom vide
    recherches = 0;
    VERIFIER(duree_recherche("192.0.2.60") < PROMPT_MS);
    VERIFIER(adresses_du_nom("192.0.2.60", &adresse, 1) == 1 && adresse.s_addr == inet_addr("192.0.2.60"));
    VERIFIER(duree_recherche("") < PROMPT_MS && duree_recherche(NULL) < PROMPT_MS);
    VERIFIER(trouve("") == 0 && trouve(NULL) == 0 && recherches == 0);

    // Un nom trouvé tout de suite sert dès la première tentative, quelle que soit la casse
    VERIFIER(duree_recherche("ICI") < PROMPT_MS);
    VERIFIER(trouve("ICI") == 1 && trouve("ici") == 1);
    const char *double_nom[] = { "ICI", "ici", "ICI" };
    recherches = 0;
    chercher_noms(double_nom, 3, PATIENCE_MS);
    VERIFIER(recherches == 1);

    // Un absent : attendu le temps de la patience la première fois, puis plus du tout, une seule recherche à la fois
    recherches = le_plus_en_meme_temps = 0;
    const DWORD premiere = duree_recherche("ABSENT");
    VERIFIER(premiere >= PATIENCE_MS - 20 && premiere < PATIENCE_MS + PROMPT_MS);
    VERIFIER(duree_recherche("ABSENT") < PROMPT_MS && recherches == 1);
    Sleep(DUREE_LENTE_MS);
    VERIFIER(duree_recherche("ABSENT") < PROMPT_MS);
    Sleep(50);
    VERIFIER(recherches == 2 && le_plus_en_meme_temps == 1 && trouve("ABSENT") == 0);

    // Il n'empêche pas d'attendre un nom qui répond
    const char *deux[] = { "ABSENT", "ICI" };
    chercher_noms(deux, 2, PATIENCE_MS);
    VERIFIER(trouve("ICI") == 1);

    // Trouvé lentement : connu à la tentative suivante
    duree_recherche("LENT");
    VERIFIER(trouve("LENT") == 0);
    Sleep(DUREE_LENTE_MS);
    VERIFIER(trouve("LENT") == 1);

    // Absent puis présent : retrouvé sans relancer le partage
    duree_recherche("TARDIF");
    Sleep(DUREE_LENTE_MS);
    tardif_present = 1;
    duree_recherche("TARDIF");
    Sleep(100);
    VERIFIER(trouve("TARDIF") == 1);

    // Présent puis parti : sa dernière adresse sert jusqu'à la fin de la recherche, puis il est introuvable
    duree_recherche("MOBILE");
    mobile_parti = 1;
    duree_recherche("MOBILE");
    VERIFIER(trouve("MOBILE") == 1);
    Sleep(DUREE_LENTE_MS);
    VERIFIER(trouve("MOBILE") == 0);
}

// Plus de noms que de places : les plus anciens laissent la leur, les derniers sont trouvés
static void essayer_table_pleine(void)
{
    char noms[MAX_NOMS_CHERCHES][20];
    const char *liste[MAX_NOMS_CHERCHES];
    for (int k = 0; k < MAX_NOMS_CHERCHES; k++) {
        sprintf_s(noms[k], sizeof noms[k], "POSTE-%d", k);
        liste[k] = noms[k];
    }
    chercher_noms(liste, MAX_NOMS_CHERCHES, 2000);
    int nombre = 0;
    for (int k = 0; k < MAX_NOMS_CHERCHES; k++)
        nombre += trouve(noms[k]);
    VERIFIER(nombre == MAX_NOMS_CHERCHES);
}

// Un nom introuvable ne retarde pas la connexion à un poste présent
static void essayer_tentative(void)
{
    SOCKET ecoute = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in ici = { .sin_family = AF_INET };
    ici.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int taille = sizeof ici;
    VERIFIER(bind(ecoute, (struct sockaddr *)&ici, sizeof ici) == 0 && listen(ecoute, 4) == 0);
    VERIFIER(getsockname(ecoute, (struct sockaddr *)&ici, &taille) == 0);

    // Le premier port d'ICI est faux : c'est l'autre qui répond
    const char *candidats[] = { "INCONNU", "ICI", "127.0.0.1" };
    const uint16_t ports[] = { 0, 0, ntohs(ici.sin_port) };
    int rang = -1;
    const ULONGLONG debut = GetTickCount64();
    Liaison *liaison = tenter_liaisons(candidats, ports, 3, 1, 1000, &rang);
    const ULONGLONG duree = GetTickCount64() - debut;
    VERIFIER(liaison != NULL && rang == 2);
    VERIFIER(duree < 1000);
    printf("Tentative avec un nom introuvable : %llu ms\n", duree);
    if (liaison)
        fermer_liaison(liaison);
    closesocket(ecoute);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    if (!demarrer_reseau())
        return 1;
    essayer_les_noms();
    essayer_table_pleine();
    essayer_tentative();
    printf(echecs ? "%d échec(s)\n" : "Tout est réussi\n", echecs);
    return echecs != 0;
}
