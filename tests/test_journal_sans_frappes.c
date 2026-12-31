// Le journal ne dit pas ce que l'utilisateur tape : deux touches différentes y laissent les mêmes lignes.
// Le test compile lui-même rejeu_distant.c, avec un rejeu et une fenêtre active simulés : aucune touche n'est frappée.
#include "poste.h"

#include "entrees_windows.h"
#include "protocole.h"
#include "saisie_invisible.h"

#include <io.h>
#include <stdio.h>
#include <string.h>

static HWND fenetre_simulee;
static int nb_rejouees = 0;

static HWND fenetre_active_simulee(void)
{
    return fenetre_simulee;
}

static int toujours_montree(HWND fenetre)
{
    (void)fenetre;
    return 1;
}

static void rejeu_simule(const EvenementTouche *touche)
{
    (void)touche;
    nb_rejouees++;
}

#define GetForegroundWindow fenetre_active_simulee
#define fenetre_sur_un_ecran_virtuel toujours_montree
#define rejouer_touche rejeu_simule
#define rejouer_touche_renvoyee rejeu_simule
#include "../source/windows/rejeu_distant.c"

void reprendre_la_main_au_clavier(DWORD touche);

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

static void rejouer(int touche)
{
    EvenementTouche evenement = { (uint16_t)touche, 1 };
    uint8_t message[TAILLE_TOUCHE];
    recevoir_touche(message, (uint32_t)ecrire_touche(&evenement, message, sizeof message), 0);
}

static void rejouer_renvoyee(int touche)
{
    EvenementTouche evenement = { (uint16_t)touche, 1 };
    uint8_t message[TAILLE_TOUCHE];
    recevoir_touche(message, (uint32_t)ecrire_touche(&evenement, message, sizeof message), 1);
}

static void reprendre(int touche)
{
    reprendre_la_main_au_clavier((DWORD)touche);
}

// Ce que ce geste écrit au journal, sans l'heure ni la place du curseur, qui changent d'une fois à l'autre
static void relever(void (*geste)(int), int touche, char *lignes, size_t taille)
{
    FILE *fichier = NULL;
    lignes[0] = 0;
    if (tmpfile_s(&fichier) || !fichier)
        return;
    fflush(stdout);
    int sortie = _dup(1);
    _dup2(_fileno(fichier), 1);
    geste(touche);
    fflush(stdout);
    _dup2(sortie, 1);
    _close(sortie);
    rewind(fichier);
    size_t lus = fread(lignes, 1, taille - 1, fichier);
    lignes[lus] = 0;
    fclose(fichier);
    char *cause = strstr(lignes, "déclenchée");
    if (cause)
        memmove(lignes, cause, strlen(cause) + 1);
}

static void comparer(const char *cas, void (*geste)(int), int une, int autre)
{
    char premiere[1024], seconde[1024];
    relever(geste, une, premiere, sizeof premiere);
    relever(geste, autre, seconde, sizeof seconde);
    printf("%s\n  %s  %s", cas, premiere, seconde);
    VERIFIER(premiere[0] != 0);
    VERIFIER(strcmp(premiere, seconde) == 0);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    fenetre_simulee = CreateWindowExW(0, L"Static", L"Fenêtre d'essai", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    VERIFIER(fenetre_simulee != NULL);
    // Codes du protocole pour A et B, puis ceux de Windows
    comparer("Touche de l'autre poste rejouée ici :", rejouer, 0x04, 0x05);
    comparer("Touche renvoyée par l'autre poste :", rejouer_renvoyee, 0x04, 0x05);
    VERIFIER(nb_rejouees == 4);
    comparer("Reprise de la main au clavier :", reprendre, 'A', 'B');
    DestroyWindow(fenetre_simulee);
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
