// Curseur « interdit » du système dessiné en flèche, le temps du survol d'une fenêtre élevée par un glisser miroir
// parti d'un contrôle XAML de l'autre poste. Windows y refuse le glisser d'un processus de niveau moyen avant de
// consulter la source et impose ce curseur (sens interdit rouge), alors qu'en local un tel glisser garde la flèche.
// Le remplacement vaut pour toute la session : il est retiré dès la sortie de la fenêtre et à la fin du glisser.
#include "fenetres_windows.h"

#include <stdlib.h>
#include <string.h>

// OCR_NO, que windows.h ne donne qu'avec OEMRESOURCE
#define CURSEUR_SYSTEME_INTERDIT 32648

static volatile LONG remplace;

int interdit_en_fleche(int fleche)
{
    fleche = fleche != 0;
    if (InterlockedExchange(&remplace, fleche) == fleche)
        return 0;
    if (fleche) {
        // SetSystemCursor détruit le curseur donné : une copie de la flèche partagée
        HCURSOR copie = CopyIcon(LoadCursorW(NULL, IDC_ARROW));
        if (copie && SetSystemCursor(copie, CURSEUR_SYSTEME_INTERDIT))
            return 1;
        if (copie)
            DestroyCursor(copie);
        InterlockedExchange(&remplace, 0);
        return 0;
    }
    // Recharge les curseurs du système depuis le registre
    SystemParametersInfoW(SPI_SETCURSORS, 0, NULL, 0);
    return 1;
}

// Points d'une image du curseur, NULL si illisible ; à libérer
static uint8_t *lire_points(HBITMAP image, LONG *taille)
{
    BITMAP b;
    if (!image || !GetObjectW(image, sizeof b, &b))
        return NULL;
    *taille = b.bmWidthBytes * b.bmHeight;
    uint8_t *points = *taille > 0 ? malloc((size_t)*taille) : NULL;
    if (points && GetBitmapBits(image, *taille, points) != *taille) {
        free(points);
        points = NULL;
    }
    return points;
}

static int memes_points(HBITMAP a, HBITMAP b)
{
    if (!a || !b)
        return !a && !b;
    LONG taille_a = 0, taille_b = 0;
    uint8_t *points_a = lire_points(a, &taille_a), *points_b = lire_points(b, &taille_b);
    int memes = points_a && points_b && taille_a == taille_b && !memcmp(points_a, points_b, (size_t)taille_a);
    free(points_a);
    free(points_b);
    return memes;
}

int remettre_interdit_si_remplace(void)
{
    ICONINFO fleche = { 0 }, interdit = { 0 };
    int lus = GetIconInfo(LoadCursorW(NULL, IDC_ARROW), &fleche);
    lus = GetIconInfo(LoadCursorW(NULL, IDC_NO), &interdit) && lus;
    int dessine_en_fleche =
        lus && memes_points(fleche.hbmMask, interdit.hbmMask) && memes_points(fleche.hbmColor, interdit.hbmColor);
    HBITMAP images[4] = { fleche.hbmMask, fleche.hbmColor, interdit.hbmMask, interdit.hbmColor };
    for (int i = 0; i < 4; i++)
        if (images[i])
            DeleteObject(images[i]);
    if (!dessine_en_fleche)
        return 0;
    InterlockedExchange(&remplace, 0);
    SystemParametersInfoW(SPI_SETCURSORS, 0, NULL, 0);
    return 1;
}
