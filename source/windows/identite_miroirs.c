#define COBJMACROS
#include "fenetres_windows.h"

#include <math.h>
#include <ole2.h>
#include <propkey.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define PROPRIETE_ICONE L"PartageIcone"
#define PROPRIETE_ELEVEE L"PartageElevee"
// Genre de la pastille posée par la barre des tâches sur le bouton du miroir
#define PROPRIETE_PASTILLE L"PartagePastille"
#define COTE_PASTILLE 32
// Un bouton n'admet qu'une pastille : l'indicateur « fenêtre distante » est incrusté dans l'icône du miroir, en bas à
// gauche, et la pastille, en haut à droite, reste au message non lu et à la liaison coupée. SANS_BOUTON vaut 0, ce que
// rend une propriété absente.
typedef enum {
    SANS_BOUTON,
    PASTILLE_AUCUNE,
    PASTILLE_MESSAGE,
    PASTILLE_COUPEE,
    PASTILLE_DISTANTE,
    NB_PASTILLES
} Pastille;
// Côté de l'indicateur et largeur du bord transparent qui l'entoure, pour une icône de 48 points
#define COTE_INDICATEUR 20.0
#define BORD_INDICATEUR 2.0

// Parties de l'identité d'application, pour tenir en 128 caractères avec « Partage. » et le point qui les sépare
#define LONGUEUR_MAX_PARTIE_POSTE 40
#define LONGUEUR_MAX_PARTIE_PROGRAMME 63

// Une partie de l'identité d'application : lettres et chiffres ASCII et tirets gardés, tout autre caractère (UTF-8
// compris, compté une fois) remplacé par « _ »
static size_t ajouter_partie(WCHAR *sortie, size_t position, const char *texte, size_t longueur_max)
{
    size_t ecrits = 0;
    for (const unsigned char *p = (const unsigned char *)texte; *p && ecrits < longueur_max; p++) {
        if ((*p & 0xC0) == 0x80)
            continue;  // suite d'un caractère UTF-8 déjà remplacé
        int garde = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-';
        sortie[position + ecrits++] = garde ? (WCHAR)*p : L'_';
    }
    sortie[position + ecrits] = 0;
    return position + ecrits;
}

static void vers_utf16(const char *texte, WCHAR *sortie, int taille)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, texte, -1, sortie, taille))
        sortie[0] = 0;
}

void preparer_identite_miroir(const IdentiteFenetre *recue, const char *poste, IdentiteMiroir *miroir)
{
    WCHAR titre[TAILLE_MAX_TITRE], programme[TAILLE_MAX_PROGRAMME], nom_poste[TAILLE_MAX_NOM_POSTE];
    vers_utf16(recue->titre, titre, (int)_countof(titre));
    vers_utf16(recue->programme[0] ? recue->programme : "inconnu", programme, (int)_countof(programme));
    vers_utf16(poste, nom_poste, (int)_countof(nom_poste));
    // Sans titre, le programme en tient lieu
    swprintf_s(miroir->titre, _countof(miroir->titre), L"%ls (%ls)", titre[0] ? titre : programme, nom_poste);
    swprintf_s(miroir->nom_groupe, _countof(miroir->nom_groupe), L"%ls (%ls)", programme, nom_poste);
    size_t n = ajouter_partie(miroir->application, 0, "Partage", 7);
    miroir->application[n++] = L'.';
    n = ajouter_partie(miroir->application, n, poste, LONGUEUR_MAX_PARTIE_POSTE);
    miroir->application[n++] = L'.';
    ajouter_partie(miroir->application, n, recue->programme[0] ? recue->programme : "inconnu",
                   LONGUEUR_MAX_PARTIE_PROGRAMME);
    miroir->bouton = (recue->drapeaux & IDENTITE_BARRE_DES_TACHES) != 0;
    miroir->eleve = (recue->drapeaux & IDENTITE_ELEVEE) != 0;
    miroir->message = (recue->drapeaux & IDENTITE_PASTILLE) != 0;
    miroir->liaison_coupee = 0;
}

// Icône BGRA, opacité ordinaire, de côté donné
static HICON creer_icone(const uint8_t *pixels, uint16_t cote)
{
    BITMAPV5HEADER entete = { .bV5Size = sizeof entete, .bV5Width = cote, .bV5Height = -(LONG)cote, .bV5Planes = 1,
                              .bV5BitCount = 32, .bV5Compression = BI_BITFIELDS, .bV5RedMask = 0x00FF0000,
                              .bV5GreenMask = 0x0000FF00, .bV5BlueMask = 0x000000FF, .bV5AlphaMask = 0xFF000000 };
    void *bits = NULL;
    HDC dc = GetDC(NULL);
    HBITMAP couleurs = CreateDIBSection(dc, (BITMAPINFO *)&entete, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!couleurs)
        return NULL;
    memcpy(bits, pixels, (size_t)cote * cote * 4);
    HBITMAP masque = CreateBitmap(cote, cote, 1, 1, NULL);
    ICONINFO info = { .fIcon = TRUE, .hbmMask = masque, .hbmColor = couleurs };
    HICON icone = CreateIconIndirect(&info);
    DeleteObject(couleurs);
    DeleteObject(masque);
    return icone;
}

// Fichier .ico d'une seule image 32 bits : la barre des tâches y prend l'icône du groupe
static int ecrire_ico(const WCHAR *chemin, const uint8_t *pixels, uint16_t cote)
{
    FILE *f = NULL;
    if (_wfopen_s(&f, chemin, L"wb") || !f)
        return 0;
    DWORD taille_masque = (DWORD)((cote + 31) / 32 * 4) * cote;
    DWORD taille_image = (DWORD)(sizeof(BITMAPINFOHEADER) + (size_t)cote * cote * 4 + taille_masque);
    WORD entete[3] = { 0, 1, 1 };
    fwrite(entete, sizeof entete, 1, f);
    // Côté 256 : noté 0
    BYTE entree[16] = { (BYTE)(cote == 256 ? 0 : cote), (BYTE)(cote == 256 ? 0 : cote), 0, 0, 1, 0, 32, 0 };
    memcpy(entree + 8, &taille_image, 4);
    DWORD decalage = 6 + 16;
    memcpy(entree + 12, &decalage, 4);
    fwrite(entree, sizeof entree, 1, f);
    BITMAPINFOHEADER bi = { .biSize = sizeof bi, .biWidth = cote, .biHeight = cote * 2, .biPlanes = 1,
                            .biBitCount = 32, .biCompression = BI_RGB };
    fwrite(&bi, sizeof bi, 1, f);
    // Lignes de bas en haut, puis le masque, vide : l'opacité est dans les pixels
    for (int y = cote - 1; y >= 0; y--)
        fwrite(pixels + (size_t)y * cote * 4, 4, cote, f);
    BYTE zeros[4096] = { 0 };
    for (DWORD reste = taille_masque; reste;) {
        DWORD n = reste < sizeof zeros ? reste : (DWORD)sizeof zeros;
        fwrite(zeros, 1, n, f);
        reste -= n;
    }
    int ecrit = !ferror(f);
    fclose(f);
    return ecrit;
}

// L'Explorateur garde en mémoire l'icône d'un fichier d'après
// son seul nom : le nom dépend donc du contenu, pour qu'une icône changée soit relue. Les fichiers laissés par un
// lancement précédent sont effacés à la première demande. Renvoie 0, et un chemin vide, en cas d'échec.
int preparer_fichier_icone(const WCHAR *prefixe, const uint8_t *pixels, uint16_t cote, WCHAR *chemin)
{
    static SRWLOCK verrou = SRWLOCK_INIT;
    static int menage_fait = 0;
    WCHAR dossier[MAX_PATH], ancien[MAX_PATH];
    chemin[0] = 0;
    if (!GetTempPathW(MAX_PATH, dossier) || wcscat_s(dossier, MAX_PATH, L"partage_fenetres"))
        return 0;
    AcquireSRWLockExclusive(&verrou);
    CreateDirectoryW(dossier, NULL);
    if (!menage_fait) {
        menage_fait = 1;
        WIN32_FIND_DATAW trouve;
        swprintf_s(ancien, MAX_PATH, L"%ls\\Partage.*.ico", dossier);
        HANDLE recherche = FindFirstFileW(ancien, &trouve);
        if (recherche != INVALID_HANDLE_VALUE) {
            do {
                swprintf_s(ancien, MAX_PATH, L"%ls\\%ls", dossier, trouve.cFileName);
                DeleteFileW(ancien);
            } while (FindNextFileW(recherche, &trouve));
            FindClose(recherche);
        }
    }
    uint32_t empreinte = 2166136261u;
    for (size_t i = 0; i < (size_t)cote * cote * 4; i++)
        empreinte = (empreinte ^ pixels[i]) * 16777619u;
    swprintf_s(chemin, MAX_PATH, L"%ls\\%ls.%08x.ico", dossier, prefixe, empreinte);
    int pret = GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES || ecrire_ico(chemin, pixels, cote);
    ReleaseSRWLockExclusive(&verrou);
    if (!pret)
        chemin[0] = 0;
    return pret;
}

static void definir_chaine(IPropertyStore *magasin, const PROPERTYKEY *cle, const WCHAR *valeur)
{
    // InitPropVariantFromString n'existe qu'en C++
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_LPWSTR;
    if (SUCCEEDED(SHStrDupW(valeur, &pv.pwszVal))) {
        IPropertyStore_SetValue(magasin, cle, &pv);
        PropVariantClear(&pv);
    }
}

// Identité d'application et ce que la barre des tâches montre pour son groupe : nom et icône. Sans commande de
// relance, Windows ignore le nom et l'icône (constaté, sonde_barre_identites).
// Cette commande relancerait partage.exe et non le programme de l'autre poste : l'épinglage est interdit, ce qui
// retire aussi du menu du bouton la ligne qui lance l'application.
static void definir_application(HWND miroir, const IdentiteMiroir *identite, const WCHAR *fichier_icone)
{
    IPropertyStore *magasin = NULL;
    if (FAILED(SHGetPropertyStoreForWindow(miroir, &IID_IPropertyStore, (void **)&magasin)) || !magasin)
        return;
    WCHAR programme[MAX_PATH];
    if (!GetModuleFileNameW(NULL, programme, MAX_PATH))
        programme[0] = 0;
    PROPVARIANT interdit;
    PropVariantInit(&interdit);
    interdit.vt = VT_BOOL;
    interdit.boolVal = VARIANT_TRUE;
    IPropertyStore_SetValue(magasin, &PKEY_AppUserModel_PreventPinning, &interdit);
    definir_chaine(magasin, &PKEY_AppUserModel_ID, identite->application);
    definir_chaine(magasin, &PKEY_AppUserModel_RelaunchCommand, programme);
    definir_chaine(magasin, &PKEY_AppUserModel_RelaunchDisplayNameResource, identite->nom_groupe);
    if (fichier_icone)
        definir_chaine(magasin, &PKEY_AppUserModel_RelaunchIconResource, fichier_icone);
    IPropertyStore_Commit(magasin);
    IPropertyStore_Release(magasin);
}

int lire_application_fenetre(HWND fenetre, WCHAR *application, size_t taille)
{
    application[0] = 0;
    IPropertyStore *magasin = NULL;
    if (FAILED(SHGetPropertyStoreForWindow(fenetre, &IID_IPropertyStore, (void **)&magasin)) || !magasin)
        return 0;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    int lue = SUCCEEDED(IPropertyStore_GetValue(magasin, &PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR;
    if (lue)
        wcsncpy_s(application, taille, pv.pwszVal, _TRUNCATE);
    PropVariantClear(&pv);
    IPropertyStore_Release(magasin);
    return lue;
}

int epinglage_interdit(HWND fenetre)
{
    IPropertyStore *magasin = NULL;
    if (FAILED(SHGetPropertyStoreForWindow(fenetre, &IID_IPropertyStore, (void **)&magasin)) || !magasin)
        return 0;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    int interdit = SUCCEEDED(IPropertyStore_GetValue(magasin, &PKEY_AppUserModel_PreventPinning, &pv)) &&
                   pv.vt == VT_BOOL && pv.boolVal == VARIANT_TRUE;
    PropVariantClear(&pv);
    IPropertyStore_Release(magasin);
    return interdit;
}

static int meme_application(HWND miroir, const WCHAR *application)
{
    WCHAR actuelle[129];
    return lire_application_fenetre(miroir, actuelle, _countof(actuelle)) && wcscmp(actuelle, application) == 0;
}

// Symbole des polices d'icônes du système (Windows 11, puis Windows 10)
#define SYMBOLE_COUPURE 0xE711  // croix

static HFONT police_des_icones(int hauteur, int graisse)
{
    static const WCHAR *const POLICES[] = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" };
    for (size_t i = 0; i < _countof(POLICES); i++) {
        HFONT police = CreateFontW(-hauteur, 0, 0, 0, graisse, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, POLICES[i]);
        // Une police absente est remplacée sans erreur par une autre, sans ce symbole : le nom obtenu le dit
        HDC dc = CreateCompatibleDC(NULL);
        WCHAR obtenue[LF_FACESIZE] = L"";
        HGDIOBJ ancienne = SelectObject(dc, police);
        GetTextFaceW(dc, LF_FACESIZE, obtenue);
        SelectObject(dc, ancienne);
        DeleteDC(dc);
        if (wcscmp(obtenue, POLICES[i]) == 0)
            return police;
        DeleteObject(police);
    }
    return NULL;
}

#define COULEUR_PASTILLE_COUPEE RGB(200, 30, 30)  // rouge : la liaison avec ce poste est coupée
#define COULEUR_MESSAGE RGB(76, 194, 255)         // celle du point que Windows montre sur les boutons resserrés

// Disque de la couleur donnée portant en blanc un symbole de la police d'icônes, opaque sur fond transparent.
// COTE_PASTILLE × COTE_PASTILLE pixels BGRA ; renvoie 0 si Windows n'a pas pu le dessiner.
static int dessiner_pastille(COLORREF couleur, WCHAR symbole, int hauteur, int graisse, uint32_t *sortie)
{
    BITMAPV5HEADER entete = { .bV5Size = sizeof entete, .bV5Width = COTE_PASTILLE, .bV5Height = -COTE_PASTILLE,
                              .bV5Planes = 1, .bV5BitCount = 32, .bV5Compression = BI_BITFIELDS,
                              .bV5RedMask = 0x00FF0000, .bV5GreenMask = 0x0000FF00, .bV5BlueMask = 0x000000FF,
                              .bV5AlphaMask = 0xFF000000 };
    void *bits = NULL;
    HDC ecran = GetDC(NULL);
    HDC dc = CreateCompatibleDC(ecran);
    HBITMAP couleurs = CreateDIBSection(ecran, (BITMAPINFO *)&entete, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, ecran);
    if (!dc || !couleurs) {
        if (couleurs)
            DeleteObject(couleurs);
        if (dc)
            DeleteDC(dc);
        return 0;
    }
    memset(bits, 0, (size_t)COTE_PASTILLE * COTE_PASTILLE * 4);
    HGDIOBJ ancienne = SelectObject(dc, couleurs);
    // GDI ne pose pas l'opacité : le disque et le symbole sont dessinés, puis tout pixel touché devient opaque
    HBRUSH fond = CreateSolidBrush(couleur);
    HGDIOBJ ancien_pinceau = SelectObject(dc, fond);
    HGDIOBJ ancien_crayon = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, 0, 0, COTE_PASTILLE + 1, COTE_PASTILLE + 1);
    HFONT police = police_des_icones(hauteur, graisse);
    HGDIOBJ ancienne_police = police ? SelectObject(dc, police) : NULL;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT tout = { 0, 0, COTE_PASTILLE, COTE_PASTILLE };
    // Sans police d'icônes, le disque seul
    if (police)
        DrawTextW(dc, &symbole, 1, &tout, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    GdiFlush();
    uint32_t *pixels = bits;
    for (int i = 0; i < COTE_PASTILLE * COTE_PASTILLE; i++)
        if (pixels[i])
            pixels[i] |= 0xFF000000u;
    memcpy(sortie, bits, (size_t)COTE_PASTILLE * COTE_PASTILLE * 4);
    if (ancienne_police)
        SelectObject(dc, ancienne_police);
    SelectObject(dc, ancien_crayon);
    SelectObject(dc, ancien_pinceau);
    SelectObject(dc, ancienne);
    if (police)
        DeleteObject(police);
    DeleteObject(fond);
    DeleteDC(dc);
    DeleteObject(couleurs);
    return 1;
}

// Part d'un point d'image couverte par un disque, sur une grille de 4 sur 4
static double couverture(int x, int y, double cx, double cy, double rayon)
{
    int n = 0;
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) {
            double dx = x + (i + 0.5) / 4 - cx, dy = y + (j + 0.5) / 4 - cy;
            n += dx * dx + dy * dy <= rayon * rayon;
        }
    return n / 16.0;
}

// Pose une couleur (bleu, vert, rouge) sur une part du point BGRA, d'opacité ordinaire
static void poser_couleur(uint8_t *p, const double bvr[3], double part)
{
    double dessous = p[3] / 255.0 * (1 - part), opacite = part + dessous;
    for (int c = 0; c < 3 && opacite > 0; c++)
        p[c] = (uint8_t)((bvr[c] * part + p[c] * dessous) / opacite + 0.5);
    p[3] = (uint8_t)(opacite * 255 + 0.5);
}

// De même pour un carré aux coins arrondis
static double couverture_carre(int x, int y, double cx, double cy, double demi_cote, double rayon)
{
    int n = 0;
    for (int k = 0; k < 16; k++) {
        const double dx = max(fabs(x + (k % 4 + 0.5) / 4 - cx) - demi_cote + rayon, 0);
        const double dy = max(fabs(y + (k / 4 + 0.5) / 4 - cy) - demi_cote + rayon, 0);
        n += dx * dx + dy * dy <= rayon * rayon;
    }
    return n / 16.0;
}

// Symbole du projet simplifié, sur une grille de 10 sur 10 : les coins de deux écrans, et une fenêtre pleine entre eux.
// Renvoie 1 si le point (u,v) est blanc.
static int dans_le_symbole(double u, double v)
{
    if (u >= 3 && u < 7 && v >= 3 && v < 7)
        return 1;
    // Le second coin est le premier, retourné
    if (u + v > 10)
        u = 10 - u, v = 10 - v;
    return u >= 1 && v >= 1 && u < 6 && v < 6 && (u < 2 || v < 2);
}

// Incruste l'indicateur « fenêtre distante » en bas à gauche de l'icône BGRA, bordé de transparent. Son côté est donné
// pour une icône de 48 points.
static void incruster_indicateur(uint8_t *pixels, uint16_t cote, COLORREF couleur, double cote_48)
{
    const double c = cote * cote_48 / 48, bord = cote * BORD_INDICATEUR / 48, demi = c / 2, rayon = c / 5, haut = cote - c;
    const double fond[3] = { GetBValue(couleur), GetGValue(couleur), GetRValue(couleur) };
    for (int y = 0; y < cote; y++)
        for (int x = 0; x < cote; x++) {
            uint8_t *p = pixels + ((size_t)y * cote + x) * 4;
            p[3] = (uint8_t)(p[3] * (1 - couverture_carre(x, y, demi, haut + demi, demi + bord, rayon + bord)) + 0.5);
            const double part = couverture_carre(x, y, demi, haut + demi, demi, rayon);
            if (part <= 0)
                continue;
            int blancs = 0;
            for (int k = 0; k < 16; k++)
                blancs += dans_le_symbole((x + (k % 4 + 0.5) / 4) * 10 / c, (y - haut + (k / 4 + 0.5) / 4) * 10 / c);
            double teinte[3];
            for (int k = 0; k < 3; k++)
                teinte[k] = (fond[k] * (16 - blancs) + 255 * blancs) / 16;
            poser_couleur(p, teinte, part);
        }
}

// Pastille d'un genre, commune à tous les miroirs, créée à la première demande et gardée jusqu'à la fin du programme.
// NULL pour un bouton sans pastille.
static HICON icone_pastille(Pastille genre)
{
    static HICON icones[NB_PASTILLES];
    if (icones[genre] || genre <= PASTILLE_AUCUNE)
        return icones[genre];
    uint32_t pixels[COTE_PASTILLE * COTE_PASTILLE] = { 0 };
    if (genre == PASTILLE_MESSAGE) {
        COLORREF bleu = COULEUR_MESSAGE;
        const double bvr[3] = { GetBValue(bleu), GetGValue(bleu), GetRValue(bleu) };
        for (int y = 0; y < COTE_PASTILLE; y++)
            for (int x = 0; x < COTE_PASTILLE; x++)
                poser_couleur((uint8_t *)&pixels[y * COTE_PASTILLE + x], bvr, couverture(x, y, 18, 14, 8));
    } else if (genre == PASTILLE_DISTANTE) {
        // Toute la pastille
        incruster_indicateur((uint8_t *)pixels, COTE_PASTILLE, COULEUR_PASTILLE, 48);
    } else if (!dessiner_pastille(COULEUR_PASTILLE_COUPEE, SYMBOLE_COUPURE, 18, FW_BOLD, pixels)) {
        return NULL;
    }
    icones[genre] = creer_icone((const uint8_t *)pixels, COTE_PASTILLE);
    return icones[genre];
}

static Pastille pastille_du_miroir(HWND miroir)
{
    return (Pastille)(INT_PTR)GetPropW(miroir, PROPRIETE_PASTILLE);
}

const char *couleur_pastille_miroir(HWND miroir)
{
    static const char *const NOMS[NB_PASTILLES] = { "aucune", "aucune", "message", "rouge", "distante" };
    return NOMS[pastille_du_miroir(miroir)];
}

void poser_pastille_miroir(HWND miroir)
{
    Pastille genre = pastille_du_miroir(miroir);
    if (genre == SANS_BOUTON)
        return;
    // La barre des tâches s'utilise en COM : initialisé ici pour le fil des miroirs, s'il ne l'est pas déjà
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ITaskbarList3 *barre = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList3,
                                   (void **)&barre)) && barre) {
        WCHAR titre[512] = L"";
        GetWindowTextW(miroir, titre, (int)_countof(titre));
        if (SUCCEEDED(ITaskbarList3_HrInit(barre)))
            ITaskbarList3_SetOverlayIcon(barre, miroir, icone_pastille(genre), titre);
        ITaskbarList3_Release(barre);
    }
}

void appliquer_identite_miroir(HWND miroir, const IdentiteMiroir *identite, const uint8_t *icone, uint16_t cote)
{
    // Appelée par le seul fil des miroirs
    static uint8_t marquee[COTE_MAX_ICONE * COTE_MAX_ICONE * 4];
    if (cote) {
        memcpy(marquee, icone, (size_t)cote * cote * 4);
        incruster_indicateur(marquee, cote, COULEUR_PASTILLE, COTE_INDICATEUR);
    }
    WCHAR fichier[MAX_PATH] = L"";
    if (identite->bouton && cote)
        preparer_fichier_icone(identite->application, marquee, cote, fichier);

    LONG_PTR style = GetWindowLongPtrW(miroir, GWL_STYLE), etendu = GetWindowLongPtrW(miroir, GWL_EXSTYLE);
    // Menu système et boutons déclarés, non dessinés (pas de barre de titre) : sans eux, la barre des tâches ne
    // réduit ni ne rétablit la fenêtre (constaté, sonde_commandes_miroir)
    const LONG_PTR BOUTONS = WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    LONG_PTR style_voulu = identite->bouton ? style | BOUTONS : style & ~BOUTONS;
    LONG_PTR etendu_voulu = identite->bouton ? etendu & ~WS_EX_TOOLWINDOW : etendu | WS_EX_TOOLWINDOW;
    int changer = style != style_voulu || etendu != etendu_voulu ||
                  (identite->bouton && !meme_application(miroir, identite->application));
    // La barre des tâches décide du bouton et de son groupe à l'apparition de la fenêtre
    int visible = IsWindowVisible(miroir), reduit = IsIconic(miroir);
    if (changer && visible)
        ShowWindow(miroir, SW_HIDE);
    if (changer) {
        SetWindowLongPtrW(miroir, GWL_STYLE, style_voulu);
        SetWindowLongPtrW(miroir, GWL_EXSTYLE, etendu_voulu);
        SetWindowPos(miroir, NULL, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (identite->bouton)
        definir_application(miroir, identite, fichier[0] ? fichier : NULL);
    SetWindowTextW(miroir, identite->titre);
    if (identite->eleve)
        SetPropW(miroir, PROPRIETE_ELEVEE, (HANDLE)1);
    else
        RemovePropW(miroir, PROPRIETE_ELEVEE);
    HICON nouvelle = cote ? creer_icone(marquee, cote) : NULL;
    SendMessageW(miroir, WM_SETICON, ICON_BIG, (LPARAM)nouvelle);
    SendMessageW(miroir, WM_SETICON, ICON_SMALL, (LPARAM)nouvelle);
    HICON ancienne = (HICON)GetPropW(miroir, PROPRIETE_ICONE);
    if (nouvelle)
        SetPropW(miroir, PROPRIETE_ICONE, nouvelle);
    else
        RemovePropW(miroir, PROPRIETE_ICONE);
    if (ancienne)
        DestroyIcon(ancienne);
    if (changer && visible)
        ShowWindow(miroir, reduit ? SW_SHOWMINNOACTIVE : SW_SHOWNA);
    // Pastille : posée quand la barre des tâches annonce le bouton (poser_pastille_miroir,
    // appelée par le miroir), ou tout de suite si le bouton existe déjà
    if (identite->bouton) {
        Pastille genre = identite->liaison_coupee ? PASTILLE_COUPEE
                         : identite->message      ? PASTILLE_MESSAGE
                         : cote                   ? PASTILLE_AUCUNE
                                                  : PASTILLE_DISTANTE;
        SetPropW(miroir, PROPRIETE_PASTILLE, (HANDLE)(INT_PTR)genre);
        if (visible && !changer)
            poser_pastille_miroir(miroir);
    } else {
        RemovePropW(miroir, PROPRIETE_PASTILLE);
    }
}

void liberer_identite_miroir(HWND miroir)
{
    HICON icone = (HICON)RemovePropW(miroir, PROPRIETE_ICONE);
    if (icone)
        DestroyIcon(icone);
    RemovePropW(miroir, PROPRIETE_PASTILLE);
    RemovePropW(miroir, PROPRIETE_ELEVEE);
}

int miroir_d_un_programme_eleve(HWND miroir)
{
    return GetPropW(miroir, PROPRIETE_ELEVEE) != NULL;
}
