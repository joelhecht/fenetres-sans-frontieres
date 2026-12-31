// Tests de l'image des écrans du panneau : numéros de Windows, place de l'autre poste, mise à l'échelle. Les deux premières
// dispositions, et leurs numéros, ont été lus dans Système > Écran de Windows 11.
#include "disposition_montree.h"

#include <stdio.h>
#include <stdlib.h>

static int nb_echecs = 0;
#define VERIFIER(condition)                                                 \
    do {                                                                    \
        if (!(condition)) {                                                 \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition);          \
            nb_echecs++;                                                    \
        }                                                                   \
    } while (0)

static const DescriptionPoste ECRANS_B = { 4, { { .x = -1280, .y = 56, .largeur = 1280, .hauteur = 1024 },
                                                { .x = 0, .y = 0, .largeur = 1920, .hauteur = 1080, .principal = 1 },
                                                { .x = 1920, .y = 56, .largeur = 1280, .hauteur = 1024 },
                                                { .x = 3200, .y = 0, .largeur = 2736, .hauteur = 1824 } } };
static const WCHAR NOMS_B[4][TAILLE_NOM_ECRAN] = { L"\\\\.\\DISPLAY3", L"\\\\.\\DISPLAY2", L"\\\\.\\DISPLAY1",
                                                   L"\\\\.\\DISPLAY5" };
static const int AUTRES_B[4] = { 0, 0, 0, 1 };

static void tester_numeros(void)
{
    static const WCHAR NOMS_A[4][TAILLE_NOM_ECRAN] = { L"\\\\.\\DISPLAY5", L"\\\\.\\DISPLAY6", L"\\\\.\\DISPLAY7",
                                                       L"\\\\.\\DISPLAY1" };
    // DISPLAY10 vient après DISPLAY9 : comparaison des nombres, pas des textes
    static const WCHAR NOMS_LONGS[3][TAILLE_NOM_ECRAN] = { L"\\\\.\\DISPLAY10", L"\\\\.\\DISPLAY9", L"\\\\.\\DISPLAY2" };
    int n[4];
    numeroter_ecrans(4, NOMS_B, n);
    VERIFIER(n[0] == 3 && n[1] == 2 && n[2] == 1 && n[3] == 4);
    numeroter_ecrans(4, NOMS_A, n);
    VERIFIER(n[0] == 2 && n[1] == 3 && n[2] == 4 && n[3] == 1);
    numeroter_ecrans(3, NOMS_LONGS, n);
    VERIFIER(n[0] == 3 && n[1] == 2 && n[2] == 1);
}

static void tester_place(void)
{
    DispositionMontree d;
    composer_disposition(&ECRANS_B, NOMS_B, AUTRES_B, &d);
    // À droite, hauts alignés
    VERIFIER(d.nombre == 4 && d.place == PLACE_DE_WINDOWS);
    for (int tour = 0; tour < 2; tour++) {
        const PlaceMontree voulue = tour ? PLACE_A_DROITE : PLACE_A_GAUCHE;
        deplacer_autre_poste(&d, voulue);
        const RECT *autre = &d.ecrans[3].ou;
        VERIFIER(d.place == voulue && autre->top == (1080 - 1824) / 2);
        VERIFIER(tour ? autre->left == 3200 : autre->right == -1280);
        // La place ainsi montrée se relit comme telle
        DescriptionPoste ecrans = ECRANS_B;
        ecrans.ecrans[3].x = autre->left;
        ecrans.ecrans[3].y = autre->top;
        DispositionMontree relue;
        composer_disposition(&ecrans, NOMS_B, AUTRES_B, &relue);
        VERIFIER(relue.place == voulue);
    }
    // Intercalé entre deux écrans d'ici
    DescriptionPoste ecrans = ECRANS_B;
    ecrans.ecrans[2].x = 1920 + 2736;
    ecrans.ecrans[3].x = 1920;
    composer_disposition(&ecrans, NOMS_B, AUTRES_B, &d);
    VERIFIER(d.place == PLACE_DE_WINDOWS);
    // Sans liaison
    ecrans.nb_ecrans = 3;
    composer_disposition(&ecrans, NOMS_B, AUTRES_B, &d);
    VERIFIER(d.nombre == 3 && d.place == PLACE_INCONNUE);
    deplacer_autre_poste(&d, PLACE_A_GAUCHE);
    VERIFIER(d.place == PLACE_INCONNUE);
}

static void tester_image(void)
{
    static const RECT CADRES[] = { { 10, 10, 710, 210 }, { 0, 0, 200, 500 } };
    DispositionMontree d;
    composer_disposition(&ECRANS_B, NOMS_B, AUTRES_B, &d);
    for (int c = 0; c < 2; c++) {
        RECT places[4], cadre = CADRES[c];
        for (int i = 0; i < 4; i++) {
            places[i] = place_dans_image(&d, i, cadre);
            const RECT *r = &places[i];
            VERIFIER(r->left >= cadre.left && r->top >= cadre.top && r->right <= cadre.right && r->bottom <= cadre.bottom);
            VERIFIER(r->right > r->left && r->bottom > r->top);
        }
        // Voisins à l'écran, voisins dans l'image ; proportions gardées, à un point près
        VERIFIER(places[0].right == places[1].left && places[2].right == places[3].left);
        const LONG l = places[3].right - places[3].left, h = places[3].bottom - places[3].top;
        VERIFIER(abs((int)(l * 1824 / 2736 - h)) <= 2);
    }
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    tester_numeros();
    tester_place();
    tester_image();
    DispositionMontree ici;
    VERIFIER(lire_disposition_montree(&ici) && ici.nombre > 0);
    for (int i = 0; i < ici.nombre; i++)
        printf("ici : écran %d en (%ld,%ld)%s\n", ici.ecrans[i].numero, ici.ecrans[i].ou.left, ici.ecrans[i].ou.top,
               ici.ecrans[i].autre ? ", de l'autre poste" : "");
    printf(nb_echecs ? "%d échec(s)\n" : "Tout est bon\n", nb_echecs);
    return nb_echecs != 0;
}
