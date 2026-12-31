// Tests de la vignette d'un objet de glisser (confier_vignette) : ravivée, transparence gardée, recadrée sans les bords
// transparents, puis retirée au dépôt.
#define COBJMACROS
#include "objet_donnees_presse_papiers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static HGLOBAL aucun_contenu(uint32_t numero, UINT format)
{
    (void)numero, (void)format;
    return NULL;
}

static const FournisseurPressePapiers FOURNISSEUR = { .contenu = aucun_contenu, .lecture_differee = 1 };
// Contenu annoncé par les objets : un glisser vide ne reçoit pas de vignette
static const UINT TEXTE[] = { CF_UNICODETEXT };

#define LARGEUR 10
#define HAUTEUR 8
#define MARGE 2

// Image telle que l'aide de Windows la range : un bloc bleu opaque, multiplié par 191/255, entouré d'une marge
// transparente de MARGE points
static void remplir_image(uint8_t *points)
{
    memset(points, 0, LARGEUR * HAUTEUR * 4);
    for (int y = MARGE; y < HAUTEUR - MARGE; y++)
        for (int x = MARGE; x < LARGEUR - MARGE; x++) {
            uint8_t *p = points + (y * LARGEUR + x) * 4;
            p[0] = 0xC0 * 191 / 255;  // bleu
            p[1] = 0x60 * 191 / 255;
            p[2] = 0x20 * 191 / 255;
            p[3] = 191;
        }
}

static void tester_recadrage(void)
{
    IDataObject *objet = creer_objet_donnees(1, TEXTE, 1, 0, &FOURNISSEUR);
    static uint8_t points[LARGEUR * HAUTEUR * 4];
    remplir_image(points);
    VERIFIER(confier_vignette(objet, points, LARGEUR, HAUTEUR, 0) == 1);
    FORMATETC format = { CF_DIB, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    VERIFIER(IDataObject_QueryGetData(objet, &format) == S_OK);
    STGMEDIUM support;
    VERIFIER(IDataObject_GetData(objet, &format, &support) == S_OK);
    const BITMAPV5HEADER *e = GlobalLock(support.hGlobal);
    VERIFIER(e && e->bV5Size == sizeof *e && e->bV5Width == LARGEUR - 2 * MARGE &&
             e->bV5Height == HAUTEUR - 2 * MARGE && e->bV5BitCount == 32 && e->bV5AlphaMask == 0xFF000000);
    // Les trois masques répétés après l'en-tête, puis le premier point (ligne du bas) : la couleur d'origine, à un près,
    // opaque
    const DWORD *masques = (const DWORD *)(e + 1);
    VERIFIER(masques[0] == e->bV5RedMask && masques[1] == e->bV5GreenMask && masques[2] == e->bV5BlueMask);
    const uint8_t *p = (const uint8_t *)(masques + 3);
    VERIFIER(abs(p[0] - 0xC0) <= 1 && abs(p[1] - 0x60) <= 1 && abs(p[2] - 0x20) <= 1 && p[3] == 255);
    GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
    // Pas de CF_BITMAP : Windows le prendrait de préférence, et y ignore l'opacité
    FORMATETC format_bitmap = { CF_BITMAP, NULL, DVASPECT_CONTENT, -1, TYMED_GDI };
    VERIFIER(IDataObject_QueryGetData(objet, &format_bitmap) != S_OK);
    // Retirée au dépôt : plus proposée à personne
    retirer_vignette(objet);
    VERIFIER(IDataObject_QueryGetData(objet, &format) != S_OK);
    VERIFIER(IDataObject_GetData(objet, &format, &support) != S_OK);
    IDataObject_Release(objet);
}

// Ombre portée de l'Explorateur autour de sa miniature : deux points noirs presque transparents (alpha 25 puis 51,
// relevés sur une vraie image) à droite et en bas du bloc. Elle ne doit pas compter dans la taille de l'image : la
// vignette est recadrée sur le bloc seul.
static void tester_ombre(void)
{
    IDataObject *objet = creer_objet_donnees(4, TEXTE, 1, 0, &FOURNISSEUR);
    static uint8_t points[LARGEUR * HAUTEUR * 4];
    remplir_image(points);
    const uint8_t alphas[2] = { 51, 25 };
    for (int k = 0; k < 2; k++) {
        for (int y = MARGE; y < HAUTEUR - MARGE + k + 1 && y < HAUTEUR; y++)
            points[(y * LARGEUR + LARGEUR - MARGE + k) * 4 + 3] = alphas[k];
        for (int x = MARGE; x < LARGEUR - MARGE + k + 1 && x < LARGEUR; x++)
            points[((HAUTEUR - MARGE + k) * LARGEUR + x) * 4 + 3] = alphas[k];
    }
    VERIFIER(confier_vignette(objet, points, LARGEUR, HAUTEUR, 0) == 1);
    FORMATETC format = { CF_DIB, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM support;
    VERIFIER(IDataObject_GetData(objet, &format, &support) == S_OK);
    const BITMAPINFOHEADER *e = GlobalLock(support.hGlobal);
    VERIFIER(e && e->biWidth == LARGEUR - 2 * MARGE && e->biHeight == HAUTEUR - 2 * MARGE);
    GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
    IDataObject_Release(objet);
}

// Coin transparent d'un dossier, dans le cadre de l'image : il reste transparent, et un bord à demi opaque garde sa
// couleur
static void tester_transparence(void)
{
    IDataObject *objet = creer_objet_donnees(5, TEXTE, 1, 0, &FOURNISSEUR);
    static uint8_t points[LARGEUR * HAUTEUR * 4];
    remplir_image(points);
    // Première ligne du bloc, en haut dans l'image : dernier point transparent, l'avant-dernier à demi opaque
    uint8_t *coin = points + (MARGE * LARGEUR + LARGEUR - MARGE - 1) * 4;
    memset(coin, 0, 4);
    for (int c = 0; c < 4; c++)
        coin[c - 4] /= 2;
    VERIFIER(confier_vignette(objet, points, LARGEUR, HAUTEUR, 0) == 1);
    FORMATETC format = { CF_DIB, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM support;
    VERIFIER(IDataObject_GetData(objet, &format, &support) == S_OK);
    const BITMAPV5HEADER *e = GlobalLock(support.hGlobal);
    VERIFIER(e && e->bV5Width == LARGEUR - 2 * MARGE && e->bV5Height == HAUTEUR - 2 * MARGE);
    // Lignes de bas en haut : celle du haut est la dernière
    const uint8_t *fin = (const uint8_t *)(e + 1) + 3 * sizeof(DWORD) + (size_t)e->bV5Width * e->bV5Height * 4;
    VERIFIER(fin[-1] == 0);
    VERIFIER(abs(fin[-5] - 127) <= 2 && abs(fin[-8] - 0xC0) <= 3 && abs(fin[-7] - 0x60) <= 3 &&
             abs(fin[-6] - 0x20) <= 3);
    GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
    IDataObject_Release(objet);
}

// Image toute transparente : gardée entière
static void tester_toute_transparente(void)
{
    IDataObject *objet = creer_objet_donnees(2, TEXTE, 1, 0, &FOURNISSEUR);
    static uint8_t points[LARGEUR * HAUTEUR * 4];
    VERIFIER(confier_vignette(objet, points, LARGEUR, HAUTEUR, 0) == 1);
    FORMATETC format = { CF_DIB, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM support;
    VERIFIER(IDataObject_GetData(objet, &format, &support) == S_OK);
    const BITMAPINFOHEADER *e = GlobalLock(support.hGlobal);
    VERIFIER(e && e->biWidth == LARGEUR && e->biHeight == HAUTEUR);
    GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
    IDataObject_Release(objet);
}

// Un objet qui porte déjà une vraie image ne reçoit pas de vignette
static void tester_vraie_image(void)
{
    UINT formats[] = { CF_DIB };
    IDataObject *objet = creer_objet_donnees(3, formats, 1, 0, &FOURNISSEUR);
    static uint8_t points[LARGEUR * HAUTEUR * 4];
    remplir_image(points);
    VERIFIER(confier_vignette(objet, points, LARGEUR, HAUTEUR, 0) == 0);
    IDataObject_Release(objet);
}

// Glisser vide, dont l'autre poste ne peut rien donner : la vignette serait son seul contenu, elle est refusée
static void tester_glisser_vide(void)
{
    IDataObject *objet = creer_objet_donnees(6, NULL, 0, 0, &FOURNISSEUR);
    static uint8_t points[LARGEUR * HAUTEUR * 4];
    remplir_image(points);
    VERIFIER(objet_sans_contenu(objet));
    VERIFIER(confier_vignette(objet, points, LARGEUR, HAUTEUR, 0) == 0);
    FORMATETC format = { CF_DIB, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    VERIFIER(IDataObject_QueryGetData(objet, &format) != S_OK);
    IDataObject_Release(objet);
    objet = creer_objet_donnees(7, TEXTE, 1, 0, &FOURNISSEUR);
    VERIFIER(!objet_sans_contenu(objet));
    IDataObject_Release(objet);
}

int main(void)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    tester_recadrage();
    tester_glisser_vide();
    tester_ombre();
    tester_transparence();
    tester_toute_transparente();
    tester_vraie_image();
    CoUninitialize();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
