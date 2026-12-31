// Panneau de « Fenêtres sans frontières » (panneau.h). Chaque élément est un vrai contrôle de Windows, dont seul l'aspect
// est dessiné ici : le clavier et le Narrateur les trouvent, et le texte de chacun est celui que le Narrateur lit.
#include <stdint.h>

#include "panneau.h"

#include "diagnostic_poste.h"
#include "diffusion.h"
#include "disposition_montree.h"
#include "essai_traduction.h"
#include "icone_programme.h"
#include "liste_postes.h"
#include "lecture_tube.h"
#include "logiciels_tiers.h"
#include "menu_dessine.h"
#include "mise_a_jour_en_session.h"
#include "nom_produit.h"
#include "place_du_panneau.h"
#include "postes_montres.h"
#include "protocole.h"
#include "question_mise_a_jour.h"
#include "question_panneau.h"
#include "saisie_poste.h"
#include "texte_liaison.h"
#include "textes.h"
#include "version_produit.h"
#include "versions_montrees.h"

#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define TITRE NOM_LOGICIEL
#define CLASSE_PAGE L"PartageFenetresPage"
#define MINUTEUR_VERIFICATION 1
#define MINUTEUR_POSTES 2
#define MINUTEUR_VERSIONS 3
#define MINUTEUR_OPTIONS 4
#define MINUTEUR_REACTIVATION 5
#define MINUTEUR_SUIVI 6
#define PERIODE_REACTIVATION_MS 1000
// Entre deux vérifications faites d'elles-mêmes, tant que la page du diagnostic est montrée
#define PERIODE_SUIVI_MS 5000
#define DUREE_MAX_REACTIVATION_MS 60000  // écrans recréés compris ; ensuite, la page n'est plus revérifiée toute seule
#define PERIODE_POSTES_MS 200
#define TOURS_PENDANT_LE_SITE 2
#define TOURS_ENTRE_RELECTURES 10   // liste, liaison, versions, et question « qui est là ? »
#define DUREE_PREMIERE_RECHERCHE_MS 1500  // les postes qui n'ont pas répondu sont alors dits absents

// Mesures de la maquette, à 96 points par pouce
enum { LARGEUR_MENU = 208, HAUTEUR_ENTREE = 38, ECART_ENTREES = 4, MARGE_GAUCHE = 20, MARGE_DROITE = 28, RAYON = 5,
       HAUTEUR_BOUTON = 32, HAUTEUR_RESUME = 88, PLACE_MARQUE = 50, LARGEUR_MIN_TEXTE = 250,
       HAUTEUR_IMAGE = 250, LARGEUR_BASCULE = 40, HAUTEUR_BASCULE = 20 };

enum { ID_ENTREE = 1000, ID_TITRE = 1100, ID_RESUME, ID_POINTS, ID_REVERIFIER, ID_COPIER, ID_JOURNAL,
       ID_SERVICE, ID_AJOUTER, ID_METTRE_A_JOUR, ID_AUTOMATIQUE, ID_SECTION = 1110,
       ID_CHERCHER = 1120, ID_HEBDOMADAIRE, ID_LANGUE, ID_DOSSIER_ESSAIS, ID_RECHARGER, ID_CONTRIBUER, ID_REECHELLE,
       ID_REACTIVER, ID_LIGNE = 1200, ID_IMAGE = 1300, ID_GAUCHE = 1304, ID_DROITE, ID_APPLIQUER, ID_ANNULER,
       ID_ECRANS_WINDOWS, ID_LICENCES = 1500, ID_SITE = 1510, ID_CARTE = 2000, ID_ACTION = 2200, ID_AUTRES = 2400 };

// Titre, explication, et des boutons à droite ou dessous
#define TAILLE_DETAIL 1600  // les fautes d'une traduction à l'essai
typedef struct {
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_DETAIL];
    int largeur_texte;
    int haut_titre, hauteur_titre;
} Carte;
enum { CARTE_AUTOMATIQUE, CARTE_CHERCHER, CARTE_HEBDOMADAIRE, CARTE_COTE = 0, CARTE_CHANGEMENT, CARTE_WINDOWS, CARTE_PROGRAMME = 0, CARTE_LICENCE, CARTE_TIERS,
       CARTE_LANGUE = 0, CARTE_ESSAI, CARTE_REECHELLE, CARTE_TRADUCTIONS,
       // Page des postes : une carte par poste, puis celles-ci
       CARTE_PREMIER = MAX_POSTES_MONTRES, CARTE_AJOUTER, CARTE_ICI, NB_CARTES };
typedef enum { SECTION_CONFIANCE, SECTION_REFUSES, SECTION_AJOUTER, NB_SECTIONS } SectionPostes;

static const struct {
    const char *nom;  // du texte (textes.h)
    const WCHAR *symbole;  // caractère de Segoe Fluent Icons et de Segoe MDL2 Assets
} PAGES[NB_PAGES] = {
    [PAGE_POSTES] = { "page.computers", L"\xE977" },
    [PAGE_DISPOSITION] = { "page.layout", L"\xEBC6" },
    [PAGE_MISES_A_JOUR] = { "page.updates", L"\xE896" },
    [PAGE_DIAGNOSTIC] = { "page.diagnostics", L"\xE9D9" },
    [PAGE_OPTIONS] = { "page.options", L"\xE713" },
    [PAGE_A_PROPOS] = { "page.about", L"\xE946" },
};

static struct {
    HWND fenetre, page, survole;
    PagePanneau choisie;
    ThemePanneau theme;
    Couleurs couleurs;
    Polices polices;
    HBRUSH fond;
    int defilement, hauteur_page;
    ActionsPanneau actions;
    // Page de la disposition
    DispositionMontree disposition;
    PlaceMontree voulue;  // choisie, pas encore appliquée ; PLACE_INCONNUE sinon
    int relie;            // à l'autre poste, dont les écrans sont là
    WCHAR autre[TAILLE_AUTRE_POSTE];
    Carte cartes[NB_CARTES];
    // Page du diagnostic
    VerificationDiagnostic *en_cours;
    int verifie;  // lignes vaut quelque chose
    int discrete;  // vérification en cours faite d'elle-même : l'ancien résultat reste montré
    Verdict verdict;
    LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC];
    ULONGLONG fin_reactivation;  // la page suit une réactivation du pilote jusque-là ; 0 sinon
    int place_reactiver;         // prise par le bouton « Réactiver » à droite de sa ligne
    // Résumé en tête de page : diagnostic, et liaison sur la page des postes
    WCHAR resume[TAILLE_TEXTE_MONTRE], sous_resume[TAILLE_TEXTE_MONTRE];
    int droite_resume;  // place prise par les boutons à sa droite
    // Page des postes
    SourcesPostes sources;
    PostesMontres postes;
    LiaisonMontree liaison;
    int listes_lues, tour;
    ULONGLONG debut_recherche;
    HANDLE commande;  // icône élevée qui agit sur les postes ou les réglages ; NULL sinon
    // Page des mises à jour
    VersionsMontrees versions;
    SiteMontre site;
    int clavier_a_rendre;  // le bouton du site l'avait quand il s'est éteint
} p;

static int e(int mesure)
{
    return a_l_echelle(&p.polices, mesure);
}

// --- Contrôles

static LRESULT CALLBACK suivre_bouton(HWND bouton, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR donnees)
{
    (void)donnees;
    if (message == WM_MOUSEMOVE && p.survole != bouton) {
        TRACKMOUSEEVENT suivi = { .cbSize = sizeof suivi, .dwFlags = TME_LEAVE, .hwndTrack = bouton };
        TrackMouseEvent(&suivi);
        p.survole = bouton;
        InvalidateRect(bouton, NULL, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        if (p.survole == bouton)
            p.survole = NULL;
        InvalidateRect(bouton, NULL, FALSE);
    } else if (message == WM_NCDESTROY) {
        if (p.survole == bouton)
            p.survole = NULL;
        RemoveWindowSubclass(bouton, suivre_bouton, id);
    }
    return DefSubclassProc(bouton, message, wparam, lparam);
}

static HWND creer_bouton(HWND parent, const WCHAR *texte, int id, DWORD style)
{
    HWND bouton = CreateWindowExW(0, L"BUTTON", texte,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | BS_OWNERDRAW | style,
                                  0, 0, 0, 0, parent, (HMENU)(INT_PTR)id, NULL, NULL);
    if (bouton)
        SetWindowSubclass(bouton, suivre_bouton, 1, 0);
    return bouton;
}

static int est_bascule(int id)
{
    return id == ID_AUTOMATIQUE || id == ID_HEBDOMADAIRE || id == ID_REECHELLE;
}

// Case à cocher dessinée en interrupteur : le Narrateur en lit le texte et l'état.
// Elle ne change qu'avec le réglage.
static HWND creer_bascule(HWND parent, const WCHAR *texte, int id)
{
    HWND bascule = CreateWindowExW(0, L"BUTTON", texte,
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | WS_CLIPSIBLINGS | BS_CHECKBOX,
                                   0, 0, 0, 0, parent, (HMENU)(INT_PTR)id, NULL, NULL);
    if (bascule)
        SetWindowSubclass(bascule, suivre_bouton, 1, 0);
    return bascule;
}

// Carte entière qui est un bouton d'option : le Narrateur en lit le texte et l'état
static HWND creer_texte(HWND parent, const WCHAR *texte, int id)
{
    return CreateWindowExW(0, L"STATIC", texte, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | SS_OWNERDRAW, 0, 0, 0, 0, parent,
                           (HMENU)(INT_PTR)id, NULL, NULL);
}

// --- Dessin des éléments

static RECT rentrer(RECT r, int gauche, int haut, int droite, int bas)
{
    return (RECT){ r.left + gauche, r.top + haut, r.right - droite, r.bottom - bas };
}

static void dessiner_marque(Dessin *d, RECT r, Verdict verdict)
{
    static const WCHAR *const SYMBOLES[] = {
        [VERIFICATION_BONNE] = L"\xE73E", [VERIFICATION_SANS_OBJET] = L"\xE738",
        [VERIFICATION_A_REGARDER] = L"\xE7BA", [VERIFICATION_EN_DEFAUT] = L"\xE783",
    };
    const COLORREF couleurs[] = { p.couleurs.bon, p.couleurs.discret, p.couleurs.attention, p.couleurs.defaut };
    dessiner_texte(d, p.polices.polices[POLICE_SYMBOLES], couleurs[verdict], SYMBOLES[verdict], r,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void dessiner_entree(Dessin *d, RECT r, PagePanneau page, HWND bouton)
{
    const Couleurs *c = &p.couleurs;
    const int choisie = page == p.choisie;
    if (choisie || p.survole == bouton)
        dessiner_arrondi(d, r, e(4), c->survol, c->contraste ? c->trait : c->survol);
    if (choisie) {
        const int milieu = (r.top + r.bottom) / 2;
        dessiner_arrondi(d, (RECT){ r.left, milieu - e(8), r.left + e(3), milieu + e(8) }, e(1), c->accent, c->accent);
    }
    RECT symbole = { r.left + e(10), r.top, r.left + e(32), r.bottom };
    dessiner_texte(d, p.polices.polices[POLICE_SYMBOLES], c->texte, PAGES[page].symbole, symbole,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    dessiner_texte(d, p.polices.polices[POLICE_TEXTE], c->texte, lire_texte(PAGES[page].nom),
                   rentrer(r, e(42), 0, e(8), 0), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// Texte dessiné : ce qui suit une virgule (« , choisi », le nom du poste) n'est là que pour le Narrateur
static void lire_texte_bouton(HWND bouton, WCHAR *texte, int taille)
{
    const int id = GetDlgCtrlID(bouton);
    if (id >= ID_AUTRES && id < ID_AUTRES + MAX_POSTES_MONTRES) {
        wcscpy_s(texte, taille, L"•••");
        return;
    }
    GetWindowTextW(bouton, texte, taille);
    WCHAR *suite = wcschr(texte, L',');
    if (suite)
        *suite = 0;
}

static int est_sur_carte(int id)
{
    return (id >= ID_REVERIFIER && id <= ID_AUTOMATIQUE) || id == ID_CHERCHER ||
           (id >= ID_LANGUE && id <= ID_CONTRIBUER) ||
           id == ID_REACTIVER ||
           (id >= ID_GAUCHE && id <= ID_ECRANS_WINDOWS) ||
           (id >= ID_LICENCES && id < ID_SITE + NB_LOGICIELS_TIERS) ||
           (id >= ID_ACTION && id < ID_AUTRES + MAX_POSTES_MONTRES);
}

// Le côté montré par l'image
static int est_choisi(int id)
{
    return (id == ID_GAUCHE && p.disposition.place == PLACE_A_GAUCHE) ||
           (id == ID_DROITE && p.disposition.place == PLACE_A_DROITE);
}

static void dessiner_bouton(Dessin *d, RECT r, HWND bouton, int enfonce)
{
    const int id = GetDlgCtrlID(bouton);
    WCHAR texte[64];
    lire_texte_bouton(bouton, texte, _countof(texte));
    dessiner_bouton_texte(d, &p.couleurs, &p.polices, r, texte,
                          !IsWindowEnabled(bouton)                  ? BOUTON_EFFACE
                          : id == ID_APPLIQUER || est_choisi(id)    ? BOUTON_PRINCIPAL
                          : enfonce                                 ? BOUTON_EFFACE
                          : p.survole == bouton                     ? BOUTON_SURVOLE
                                                                    : BOUTON_ORDINAIRE);
}

// Interrupteur à droite, son état en toutes lettres à gauche
static LRESULT dessiner_bascule(const NMCUSTOMDRAW *element)
{
    if (element->dwDrawStage != CDDS_PREPAINT)
        return CDRF_DODEFAULT;
    const Couleurs *c = &p.couleurs;
    HWND bascule = element->hdr.hwndFrom;
    Dessin d;
    if (!commencer_dessin(&d, element->hdc, &element->rc, c->carte))
        return CDRF_DODEFAULT;
    const int active = SendMessageW(bascule, BM_GETCHECK, 0, 0) == BST_CHECKED, permise = IsWindowEnabled(bascule);
    const RECT r = { 0, 0, d.largeur, d.hauteur };
    const int haut = (d.hauteur - e(HAUTEUR_BASCULE)) / 2, droite = d.largeur - e(4);
    const RECT piste = { droite - e(LARGEUR_BASCULE), haut, droite, haut + e(HAUTEUR_BASCULE) };
    const COLORREF trait = !permise ? c->bord_bouton : active ? c->accent : c->discret;
    dessiner_arrondi(&d, piste, e(HAUTEUR_BASCULE) / 2,
                     active && permise ? c->accent : p.survole == bascule && permise ? c->bouton_survol : c->carte, trait);
    const int rayon = e(p.survole == bascule && permise ? 7 : 6), milieu = haut + e(HAUTEUR_BASCULE) / 2;
    const int centre = active ? piste.right - e(10) : piste.left + e(10);
    const COLORREF bouton = active && permise ? c->sur_accent : trait;
    dessiner_arrondi(&d, (RECT){ centre - rayon, milieu - rayon, centre + rayon, milieu + rayon }, rayon, bouton, bouton);
    dessiner_texte(&d, p.polices.polices[POLICE_TEXTE], permise ? c->texte : c->discret,
                   lire_texte(active ? "switch.on" : "switch.off"),
                   (RECT){ 0, 0, piste.left - e(10), d.hauteur }, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    if (GetFocus() == bascule && !(SendMessageW(bascule, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
        dessiner_cadre_clavier(&d, c, &p.polices, r);
    finir_dessin(&d);
    return CDRF_SKIPDEFAULT;
}

static void dessiner_resume(Dessin *d, RECT r)
{
    const Couleurs *c = &p.couleurs;
    dessiner_arrondi(d, r, e(RAYON), c->carte, c->trait);
    const int haut = e(HAUTEUR_RESUME) / 2 - e(22);
    if (p.choisie == PAGE_POSTES || p.choisie == PAGE_MISES_A_JOUR || (p.verifie && !p.en_cours && !p.fin_reactivation))
        dessiner_marque(d, (RECT){ r.left + e(16), haut, r.left + e(38), haut + e(44) }, p.verdict);
    // Seul, le résumé est au milieu de la hauteur
    const int decalage = p.sous_resume[0] ? 0 : e(9);
    RECT texte = { r.left + e(PLACE_MARQUE), haut + decalage, r.right - e(12) - p.droite_resume, haut + decalage + e(26) };
    dessiner_texte(d, p.polices.polices[POLICE_RESUME], c->texte, p.resume, texte, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    texte.top += e(26);
    texte.bottom += e(20);
    dessiner_texte(d, p.polices.polices[POLICE_PETITE], c->discret, p.sous_resume, texte,
                   DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static int bouton_reactiver_montre(const LigneDiagnostic *l)
{
    return l->reactivable && !p.fin_reactivation;
}

static void dessiner_ligne(Dessin *d, RECT r, const LigneDiagnostic *l)
{
    const Couleurs *c = &p.couleurs;
    dessiner_arrondi(d, r, e(RAYON), c->carte, c->trait);
    dessiner_marque(d, (RECT){ r.left + e(14), r.top, r.left + e(36), r.bottom }, l->verdict);
    RECT texte = { r.left + e(PLACE_MARQUE), r.top + e(5),
                   r.right - e(16) - (bouton_reactiver_montre(l) ? p.place_reactiver : 0), r.top + e(25) };
    dessiner_texte(d, p.polices.polices[POLICE_TEXTE], c->texte, l->partie, texte, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    texte.top = texte.bottom;
    texte.bottom = r.bottom;
    dessiner_texte(d, p.polices.polices[POLICE_PETITE], c->discret, l->constat, texte, DT_LEFT | DT_WORDBREAK);
    if (l->conseil[0]) {
        texte.top += mesurer_texte(p.page, p.polices.polices[POLICE_PETITE], l->constat, texte.right - texte.left).cy + e(2);
        dessiner_texte(d, p.polices.polices[POLICE_TEXTE], c->texte, l->conseil, texte, DT_LEFT | DT_WORDBREAK);
    }
}

static void dessiner_carte(Dessin *d, RECT r, const Carte *carte)
{
    const Couleurs *c = &p.couleurs;
    dessiner_arrondi(d, r, e(RAYON), c->carte, c->trait);
    const int gauche = r.left + e(16);
    RECT texte = { gauche, r.top + carte->haut_titre, gauche + carte->largeur_texte,
                   r.top + carte->haut_titre + carte->hauteur_titre };
    dessiner_texte(d, p.polices.polices[POLICE_TEXTE], c->texte, carte->titre, texte,
                   DT_LEFT | DT_WORDBREAK);
    texte.top = texte.bottom;
    texte.bottom = r.bottom;
    dessiner_texte(d, p.polices.polices[POLICE_PETITE], c->discret, carte->detail, texte, DT_LEFT | DT_WORDBREAK);
}

// Mêmes places, proportions et numéros que dans Système > Écran ; l'autre poste ressort, avec son nom
static void dessiner_image(Dessin *d, RECT r)
{
    const Couleurs *c = &p.couleurs;
    dessiner_arrondi(d, r, e(RAYON), c->scene, c->trait);
    const RECT cadre = rentrer(r, e(24), e(24), e(24), e(24));
    for (int i = 0; i < p.disposition.nombre; i++) {
        const EcranMontre *ecran = &p.disposition.ecrans[i];
        RECT place = place_dans_image(&p.disposition, i, cadre);
        InflateRect(&place, -1, -1);
        const COLORREF fond = ecran->autre ? c->accent : c->ecran, encre = ecran->autre ? c->sur_accent : c->texte;
        dessiner_arrondi(d, place, e(4), fond, c->contraste ? c->trait : fond);
        WCHAR numero[8];
        swprintf(numero, _countof(numero), L"%d", ecran->numero);
        const int milieu = (place.top + place.bottom) / 2, avec_nom = ecran->autre && place.bottom - place.top >= e(48);
        const RECT chiffre = { place.left, milieu - e(avec_nom ? 22 : 13), place.right, milieu + e(avec_nom ? 4 : 13) };
        dessiner_texte(d, p.polices.polices[POLICE_RESUME], encre, numero, chiffre, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (avec_nom)
            dessiner_texte(d, p.polices.polices[POLICE_PETITE], encre, p.autre,
                           (RECT){ place.left + e(4), milieu + e(4), place.right - e(4), milieu + e(22) },
                           DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static void dessiner_element(const DRAWITEMSTRUCT *element)
{
    const int id = (int)element->CtlID;
    const int sur_carte = est_sur_carte(id);
    Dessin d;
    if (!commencer_dessin(&d, element->hDC, &element->rcItem, sur_carte ? p.couleurs.carte : p.couleurs.fond))
        return;
    RECT r = { 0, 0, d.largeur, d.hauteur };
    WCHAR texte[TAILLE_TEXTE_MONTRE];
    if (id >= ID_ENTREE && id < ID_ENTREE + NB_PAGES) {
        dessiner_entree(&d, r, (PagePanneau)(id - ID_ENTREE), element->hwndItem);
    } else if (id >= ID_LIGNE && id < ID_LIGNE + NB_LIGNES_DIAGNOSTIC) {
        dessiner_ligne(&d, r, &p.lignes[id - ID_LIGNE]);
    } else if (sur_carte) {
        dessiner_bouton(&d, r, element->hwndItem, (element->itemState & ODS_SELECTED) != 0);
    } else if (id == ID_RESUME) {
        dessiner_resume(&d, r);
    } else if (id == ID_IMAGE) {
        dessiner_image(&d, r);
    } else if (id >= ID_CARTE && id < ID_CARTE + NB_CARTES) {
        dessiner_carte(&d, r, &p.cartes[id - ID_CARTE]);
    } else {
        GetWindowTextW(element->hwndItem, texte, _countof(texte));
        const int section = id >= ID_SECTION && id < ID_CHERCHER;
        dessiner_texte(&d, p.polices.polices[id == ID_TITRE ? POLICE_TITRE : POLICE_FORTE], p.couleurs.texte, texte, r,
                       section ? DT_LEFT | DT_WORDBREAK : DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    // Montré seulement quand l'utilisateur se sert du clavier
    if ((element->itemState & ODS_FOCUS) && !(element->itemState & ODS_NOFOCUSRECT))
        dessiner_cadre_clavier(&d, &p.couleurs, &p.polices, r);
    finir_dessin(&d);
}

// --- Page

static int hauteur_ligne(const LigneDiagnostic *l, int largeur)
{
    const int place = largeur - e(PLACE_MARQUE) - e(16) - (bouton_reactiver_montre(l) ? p.place_reactiver : 0);
    int hauteur = e(5) + e(20) + mesurer_texte(p.page, p.polices.polices[POLICE_PETITE], l->constat, place).cy + e(6);
    if (l->conseil[0])
        hauteur += e(2) + mesurer_texte(p.page, p.polices.polices[POLICE_TEXTE], l->conseil, place).cy;
    return hauteur;
}

static void placer(int id, int x, int y, int largeur, int hauteur)
{
    HWND element = GetDlgItem(p.page, id);
    if (element)
        SetWindowPos(element, NULL, x, y - p.defilement, largeur, hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Largeurs des boutons d'après leur texte ; renvoie leur total, écarts compris
static int mesurer_boutons(const int *boutons, int nombre, int largeurs[])
{
    int total = 0;
    for (int i = 0; i < nombre; i++) {
        const int bascule = est_bascule(boutons[i]);
        const HFONT police = p.polices.polices[POLICE_TEXTE];
        WCHAR texte[64];
        if (bascule) {
            // Place du plus long des deux états, pour que rien ne bouge en basculant
            const int activee = mesurer_texte(p.page, police, lire_texte("switch.on"), 0x7FFF).cx;
            const int desactivee = mesurer_texte(p.page, police, lire_texte("switch.off"), 0x7FFF).cx;
            largeurs[i] = max(activee, desactivee) + e(LARGEUR_BASCULE + 22);
        } else {
            lire_texte_bouton(GetDlgItem(p.page, boutons[i]), texte, _countof(texte));
            largeurs[i] = mesurer_texte(p.page, police, texte, 0x7FFF).cx + e(26);
        }
        total += largeurs[i] + e(8);
    }
    return total;
}

// boutons : de droite à gauche, à partir de droite
static void placer_boutons(const int *boutons, int nombre, const int largeurs[], int droite, int haut)
{
    for (int i = 0; i < nombre; i++) {
        droite -= largeurs[i];
        placer(boutons[i], droite, haut, largeurs[i], e(HAUTEUR_BOUTON));
        droite -= e(8);
    }
}

// boutons : de droite à gauche. Renvoie le bas de la carte.
static int placer_carte(int rang, const int *boutons, int nombre, int x, int y, int largeur)
{
    Carte *carte = &p.cartes[rang];
    int largeurs[4];
    const int total = mesurer_boutons(boutons, nombre, largeurs);
    const int dessous = largeur - total - e(40) < e(LARGEUR_MIN_TEXTE);
    carte->largeur_texte = largeur - e(32) - (dessous ? 0 : total + e(8));
    carte->hauteur_titre =
        max(e(20), mesurer_texte(p.page, p.polices.polices[POLICE_TEXTE], carte->titre, carte->largeur_texte).cy);
    const int detail = mesurer_texte(p.page, p.polices.polices[POLICE_PETITE], carte->detail, carte->largeur_texte).cy;
    const int texte = carte->hauteur_titre + (carte->detail[0] ? detail : 0);
    const int hauteur = max(e(26) + texte + (dessous ? e(HAUTEUR_BOUTON) + e(8) : 0), e(66));
    placer_boutons(boutons, nombre, largeurs, dessous ? x + e(16) + total - e(8) : x + largeur - e(16),
                   dessous ? y + e(21) + texte : y + (hauteur - e(HAUTEUR_BOUTON)) / 2);
    // Seul, le titre est au milieu de la hauteur
    carte->haut_titre = carte->detail[0] || dessous ? e(13) : (hauteur - carte->hauteur_titre) / 2;
    placer(ID_CARTE + rang, x, y, largeur, hauteur);
    return y + hauteur;
}

// Résumé et ses boutons, de droite à gauche. Renvoie le bas.
static int placer_resume(const int *boutons, int nombre, int x, int y, int largeur)
{
    int largeurs[4];
    const int total = mesurer_boutons(boutons, nombre, largeurs);
    // Les boutons passent sous le résumé quand la place manque
    const int resume = mesurer_texte(p.page, p.polices.polices[POLICE_RESUME], p.resume, 0x7FFF).cx;
    const int sous_resume = mesurer_texte(p.page, p.polices.polices[POLICE_PETITE], p.sous_resume, 0x7FFF).cx;
    const int prise = nombre ? total + e(8) : 0;
    const int dessous = nombre && largeur - e(PLACE_MARQUE) - e(12) - prise < max(resume, sous_resume);
    const int hauteur = e(HAUTEUR_RESUME) + (dessous ? e(HAUTEUR_BOUTON) + e(4) : 0);
    placer_boutons(boutons, nombre, largeurs, dessous ? x + e(PLACE_MARQUE) + total - e(8) : x + largeur - e(20),
                   dessous ? y + e(HAUTEUR_RESUME) - e(12) : y + (e(HAUTEUR_RESUME) - e(HAUTEUR_BOUTON)) / 2);
    p.droite_resume = dessous ? 0 : prise;
    placer(ID_RESUME, x, y, largeur, hauteur);
    return y + hauteur;
}

static int placer_section(int section, int x, int y, int largeur)
{
    WCHAR titre[TAILLE_TEXTE_MONTRE];
    GetDlgItemTextW(p.page, ID_SECTION + section, titre, _countof(titre));
    const int hauteur = max(e(20), mesurer_texte(p.page, p.polices.polices[POLICE_FORTE], titre, largeur).cy);
    placer(ID_SECTION + section, x, y + e(18), largeur, hauteur);
    return y + e(26) + hauteur;
}

static SectionPostes section_du_genre(GenreMontre genre)
{
    return genre == POSTE_DE_CONFIANCE ? SECTION_CONFIANCE : genre == POSTE_REFUSE ? SECTION_REFUSES : SECTION_AJOUTER;
}

static int placer_postes(int x, int y, int largeur)
{
    static const int SERVICE[] = { ID_SERVICE }, AJOUTER[] = { ID_AJOUTER };
    y = placer_resume(SERVICE, p.liaison.action != SERVICE_SANS_ACTION, x, y, largeur) + e(4);
    y = placer_carte(CARTE_ICI, NULL, 0, x, y, largeur) + e(4);
    if (GetDlgItem(p.page, ID_CARTE + CARTE_PREMIER))
        y = placer_carte(CARTE_PREMIER, NULL, 0, x, y, largeur) + e(4);
    int rang = 0;
    for (int section = 0; section < NB_SECTIONS; section++) {
        if (GetDlgItem(p.page, ID_SECTION + section))
            y = placer_section(section, x, y, largeur);
        for (; rang < p.postes.nombre && (int)section_du_genre(p.postes.postes[rang].genre) == section; rang++) {
            int boutons[2], nombre = 0;
            if (GetDlgItem(p.page, ID_AUTRES + rang))
                boutons[nombre++] = ID_AUTRES + rang;
            if (GetDlgItem(p.page, ID_ACTION + rang))
                boutons[nombre++] = ID_ACTION + rang;
            y = placer_carte(rang, boutons, nombre, x, y, largeur) + e(4);
        }
    }
    return placer_carte(CARTE_AJOUTER, AJOUTER, 1, x, y, largeur) + e(28);
}

static int placer_disposition(int x, int y, int largeur)
{
    static const int COTES[] = { ID_DROITE, ID_GAUCHE }, CHANGEMENT[] = { ID_ANNULER, ID_APPLIQUER },
                     WINDOWS[] = { ID_ECRANS_WINDOWS };
    placer(ID_IMAGE, x, y, largeur, e(HAUTEUR_IMAGE));
    y = placer_carte(CARTE_COTE, COTES, 2, x, y + e(HAUTEUR_IMAGE) + e(4), largeur) + e(4);
    if (p.voulue != PLACE_INCONNUE)
        y = placer_carte(CARTE_CHANGEMENT, CHANGEMENT, 2, x, y, largeur) + e(4);
    return placer_carte(CARTE_WINDOWS, WINDOWS, 1, x, y, largeur) + e(28);
}

static int placer_versions(int x, int y, int largeur)
{
    static const int METTRE_A_JOUR[] = { ID_METTRE_A_JOUR }, AUTOMATIQUE[] = { ID_AUTOMATIQUE };
    static const int CHERCHER[] = { ID_CHERCHER }, HEBDOMADAIRE[] = { ID_HEBDOMADAIRE };
    y = placer_resume(METTRE_A_JOUR, p.versions.proposee, x, y, largeur) + e(4);
    y = placer_section(0, x, y, largeur);
    y = placer_carte(CARTE_AUTOMATIQUE, AUTOMATIQUE, 1, x, y, largeur) + e(4);
    y = placer_section(1, x, y, largeur);
    y = placer_carte(CARTE_CHERCHER, CHERCHER, 1, x, y, largeur) + e(4);
    return placer_carte(CARTE_HEBDOMADAIRE, HEBDOMADAIRE, 1, x, y, largeur) + e(28);
}

static int placer_options(int x, int y, int largeur)
{
    static const int LANGUE[] = { ID_LANGUE }, REECHELLE[] = { ID_REECHELLE };
    static const int ESSAI[] = { ID_RECHARGER, ID_DOSSIER_ESSAIS }, TRADUCTIONS[] = { ID_CONTRIBUER };
    y = placer_carte(CARTE_LANGUE, LANGUE, 1, x, y, largeur) + e(4);
    if (GetDlgItem(p.page, ID_CONTRIBUER))
        y = placer_carte(CARTE_TRADUCTIONS, TRADUCTIONS, 1, x, y, largeur) + e(4);
    if (GetDlgItem(p.page, ID_RECHARGER))
        y = placer_carte(CARTE_ESSAI, ESSAI, _countof(ESSAI), x, y, largeur) + e(4);
    y = placer_section(0, x, y, largeur);
    return placer_carte(CARTE_REECHELLE, REECHELLE, 1, x, y, largeur) + e(28);
}

static int placer_a_propos(int x, int y, int largeur)
{
    static const int LICENCES[] = { ID_LICENCES };
    y = placer_carte(CARTE_PROGRAMME, NULL, 0, x, y, largeur) + e(4);
    y = placer_carte(CARTE_LICENCE, LICENCES, 1, x, y, largeur) + e(22);
    placer(ID_POINTS, x, y, largeur, e(20));
    y += e(28);
    for (int i = 0; i < NB_LOGICIELS_TIERS; i++) {
        const int site = ID_SITE + i;
        y = placer_carte(CARTE_TIERS + i, &site, 1, x, y, largeur) + e(4);
    }
    return y + e(24);
}

// Place les éléments dans cette largeur, renvoie la hauteur de la page
static int placer_elements(int largeur_page)
{
    static const int BOUTONS[] = { ID_JOURNAL, ID_COPIER, ID_REVERIFIER };
    const int x = e(MARGE_GAUCHE), largeur = largeur_page - x - e(MARGE_DROITE);
    int y = e(8);
    placer(ID_TITRE, x, y, largeur, e(36));
    y += e(52);
    if (p.choisie == PAGE_POSTES)
        return placer_postes(x, y, largeur);
    if (p.choisie == PAGE_DISPOSITION)
        return placer_disposition(x, y, largeur);
    if (p.choisie == PAGE_MISES_A_JOUR)
        return placer_versions(x, y, largeur);
    if (p.choisie == PAGE_A_PROPOS)
        return placer_a_propos(x, y, largeur);
    if (p.choisie == PAGE_OPTIONS)
        return placer_options(x, y, largeur);
    y = placer_resume(BOUTONS, _countof(BOUTONS), x, y, largeur) + e(22);
    placer(ID_POINTS, x, y, largeur, e(20));
    y += e(28);
    static const int REACTIVER[] = { ID_REACTIVER };
    int largeur_reactiver[1];
    p.place_reactiver = mesurer_boutons(REACTIVER, 1, largeur_reactiver);
    for (int i = 0; i < NB_LIGNES_DIAGNOSTIC && p.verifie; i++) {
        const int hauteur = hauteur_ligne(&p.lignes[i], largeur);
        if (bouton_reactiver_montre(&p.lignes[i]))
            placer_boutons(REACTIVER, 1, largeur_reactiver, x + largeur - e(16), y + (hauteur - e(HAUTEUR_BOUTON)) / 2);
        placer(ID_LIGNE + i, x, y, largeur, hauteur);
        y += hauteur + e(3);
    }
    return y + e(16);
}

static void disposer_page(void)
{
    static int en_cours;
    // Montrer ou cacher la barre de défilement change la taille de la page, qui rappelle cette fonction
    if (en_cours)
        return;
    en_cours = 1;
    for (int passe = 0; passe < 2; passe++) {
        RECT r;
        GetClientRect(p.page, &r);
        const int hauteur = placer_elements(r.right);
        p.defilement = max(0, min(p.defilement, hauteur - (int)r.bottom));
        p.hauteur_page = hauteur;
        SCROLLINFO defilement = { .cbSize = sizeof defilement, .fMask = SIF_RANGE | SIF_PAGE | SIF_POS, .nMax = hauteur - 1,
                                  .nPage = (UINT)r.bottom, .nPos = p.defilement };
        SetScrollInfo(p.page, SB_VERT, &defilement, TRUE);
    }
    RECT r;
    GetClientRect(p.page, &r);
    placer_elements(r.right);
    en_cours = 0;
    RedrawWindow(p.page, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void defiler_vers(int position)
{
    RECT r;
    GetClientRect(p.page, &r);
    position = max(0, min(position, p.hauteur_page - (int)r.bottom));
    if (position == p.defilement)
        return;
    p.defilement = position;
    disposer_page();
}

static void defiler(WORD geste)
{
    RECT r;
    GetClientRect(p.page, &r);
    SCROLLINFO lu = { .cbSize = sizeof lu, .fMask = SIF_TRACKPOS };
    switch (geste) {
    case SB_LINEUP: defiler_vers(p.defilement - e(48)); break;
    case SB_LINEDOWN: defiler_vers(p.defilement + e(48)); break;
    case SB_PAGEUP: defiler_vers(p.defilement - r.bottom + e(48)); break;
    case SB_PAGEDOWN: defiler_vers(p.defilement + r.bottom - e(48)); break;
    case SB_TOP: defiler_vers(0); break;
    case SB_BOTTOM: defiler_vers(p.hauteur_page); break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        GetScrollInfo(p.page, SB_VERT, &lu);
        defiler_vers(lu.nTrackPos);
        break;
    }
}

// --- Diagnostic

static void signaler(const WCHAR *texte);

// Texte lu par le Narrateur. Le titre porte parfois sa ponctuation : question, ou action en cours.
static void composer_lecture(const WCHAR *titre, const WCHAR *detail, WCHAR *lu, size_t taille)
{
    const WCHAR fin = titre[0] ? titre[wcslen(titre) - 1] : 0;
    const WCHAR *point = wcschr(titre, L'?') || fin == L'…' ? L"" : L".";
    _snwprintf_s(lu, taille, _TRUNCATE, L"%ls%ls%ls%ls", titre, point, detail[0] ? L" " : L"", detail);
}

static void montrer_resume(const WCHAR *resume, const WCHAR *sous_resume)
{
    WCHAR lu[2 * TAILLE_TEXTE_MONTRE];
    if (wcscmp(p.resume, resume) == 0 && wcscmp(p.sous_resume, sous_resume) == 0 &&
        GetWindowTextLengthW(GetDlgItem(p.page, ID_RESUME)))
        return;
    wcsncpy_s(p.resume, _countof(p.resume), resume, _TRUNCATE);
    wcsncpy_s(p.sous_resume, _countof(p.sous_resume), sous_resume, _TRUNCATE);
    composer_lecture(resume, sous_resume, lu, _countof(lu));
    // Ses boutons passent dessous ou à côté selon sa longueur : les placer avant que le texte se dessine
    disposer_page();
    SetDlgItemTextW(p.page, ID_RESUME, lu);
    InvalidateRect(GetDlgItem(p.page, ID_RESUME), NULL, FALSE);
}

static void verifier(int discrete)
{
    KillTimer(p.page, MINUTEUR_SUIVI);
    if (p.en_cours)
        discrete = p.discrete && discrete;
    else if (!(p.en_cours = lancer_verification()))
        return;
    p.discrete = discrete;
    if (!p.fin_reactivation && !discrete)
        montrer_resume(lire_texte("diagnostics.checking"), L"");
    SetTimer(p.page, MINUTEUR_VERIFICATION, 50, NULL);
}

static void montrer_bouton_reactiver(void)
{
    HWND bouton = GetDlgItem(p.page, ID_REACTIVER);
    const int montre = p.verifie && bouton_reactiver_montre(&p.lignes[DIAG_ECRANS]);
    // Un bouton caché ne doit pas garder le clavier
    if (!montre && GetFocus() == bouton)
        SetFocus(GetDlgItem(p.page, ID_REVERIFIER));
    ShowWindow(bouton, montre ? SW_SHOWNA : SW_HIDE);
}

static void lire_verification(void)
{
    const ReleveDiagnostic *releve = releve_de_la_verification(p.en_cours);
    if (!releve)
        return;
    KillTimer(p.page, MINUTEUR_VERIFICATION);
    composer_diagnostic(releve, p.lignes);
    quitter_verification(p.en_cours);
    p.en_cours = NULL;
    const int premiere = !p.verifie;
    int change = !p.discrete;
    WCHAR resume[TAILLE_TEXTE_MONTRE];
    p.verdict = resumer_diagnostic(p.lignes, resume, _countof(resume));
    p.verifie = 1;
    for (int i = 0; i < NB_LIGNES_DIAGNOSTIC; i++) {
        WCHAR ligne[400], lu[700];
        composer_texte(ligne, _countof(ligne), "diagnostics.line", { "check", p.lignes[i].partie },
                       { "finding", p.lignes[i].constat });
        _snwprintf_s(lu, _countof(lu), _TRUNCATE, L"%ls. %ls", ligne, p.lignes[i].conseil);
        WCHAR avant[700] = L"";
        if (premiere) {
            creer_texte(p.page, lu, ID_LIGNE + i);
        } else {
            GetDlgItemTextW(p.page, ID_LIGNE + i, avant, _countof(avant));
            // Texte repris à l'identique : le Narrateur le relirait
            if (wcscmp(avant, lu) != 0) {
                SetDlgItemTextW(p.page, ID_LIGNE + i, lu);
                change = 1;
            }
        }
    }
    // Suivie tant que le pilote, puis les écrans, sont en train de revenir
    if (p.fin_reactivation &&
        (GetTickCount64() >= p.fin_reactivation || p.lignes[DIAG_ECRANS].verdict != VERIFICATION_A_REGARDER))
        p.fin_reactivation = 0;
    if (p.fin_reactivation)
        SetTimer(p.page, MINUTEUR_REACTIVATION, PERIODE_REACTIVATION_MS, NULL);
    else
        montrer_resume(resume, lire_texte("diagnostics.this_computer_only"));
    if (!p.fin_reactivation)
        SetTimer(p.page, MINUTEUR_SUIVI, PERIODE_SUIVI_MS, NULL);
    if (!change)
        return;
    montrer_bouton_reactiver();
    disposer_page();
    InvalidateRect(p.page, NULL, FALSE);
}

// Le partage réactive lui-même le pilote : il a les droits d'administrateur
static void reactiver(void)
{
    const ReponseIcone demande = { .version = VERSION_ETAT_LIAISON, .sujet = SUJET_REACTIVATION };
    if (p.fin_reactivation)
        return;
    if (!repondre_au_partage(&demande)) {
        signaler(lire_texte("dashboard.action_failed"));
        return;
    }
    p.fin_reactivation = GetTickCount64() + DUREE_MAX_REACTIVATION_MS;
    montrer_resume(lire_texte("diagnostics.reactivating"), L"");
    montrer_bouton_reactiver();
    disposer_page();
    // Une vérification commencée avant la demande dirait encore le pilote désactivé
    if (p.en_cours)
        quitter_verification(p.en_cours);
    p.en_cours = NULL;
    verifier(0);
}

static void copier(void)
{
    static WCHAR texte[TAILLE_TEXTE_DIAGNOSTIC];
    if (!p.verifie || (p.en_cours && !p.discrete) || p.fin_reactivation)
        return;
    // La confirmation reste montrée jusqu'à la prochaine vérification
    KillTimer(p.page, MINUTEUR_VERIFICATION);
    if (p.en_cours)
        quitter_verification(p.en_cours);
    p.en_cours = NULL;
    SetTimer(p.page, MINUTEUR_SUIVI, PERIODE_SUIVI_MS, NULL);
    WCHAR resume[TAILLE_TEXTE_MONTRE];
    wcscpy_s(resume, _countof(resume), p.resume);
    ecrire_diagnostic(p.lignes, texte, _countof(texte));
    montrer_resume(resume, lire_texte(copier_diagnostic(p.fenetre, resume, texte) ? "diagnostics.copied"
                                                                                  : "diagnostics.copy_failed"));
}

static void abandonner_verification(void)
{
    KillTimer(p.page, MINUTEUR_VERIFICATION);
    if (p.en_cours)
        quitter_verification(p.en_cours);
    p.en_cours = NULL;
    p.verifie = 0;
    KillTimer(p.page, MINUTEUR_REACTIVATION);
    KillTimer(p.page, MINUTEUR_SUIVI);
    p.fin_reactivation = 0;
}

// --- Disposition

static void remplir_carte(int rang, const WCHAR *titre, const WCHAR *detail)
{
    WCHAR lu[TAILLE_DETAIL + 160];
    wcsncpy_s(p.cartes[rang].titre, _countof(p.cartes[rang].titre), titre, _TRUNCATE);
    wcsncpy_s(p.cartes[rang].detail, _countof(p.cartes[rang].detail), detail, _TRUNCATE);
    composer_lecture(titre, detail, lu, _countof(lu));
    SetDlgItemTextW(p.page, ID_CARTE + rang, lu);
}

static void lire_ecrans_au_narrateur(void)
{
    WCHAR ecrans[200] = L"", ecran[TAILLE_TEXTE_MONTRE], lu[800];
    for (int i = 0; i < p.disposition.nombre; i++) {
        const unsigned numero = (unsigned)p.disposition.ecrans[i].numero;
        if (p.disposition.ecrans[i].autre)
            composer_texte(ecran, _countof(ecran), "layout.other_screen", { "number", .nombre = numero },
                           { "computer", p.autre });
        else
            swprintf(ecran, _countof(ecran), L"%u", numero);
        if (i)
            wcsncat_s(ecrans, _countof(ecrans), L", ", _TRUNCATE);
        wcsncat_s(ecrans, _countof(ecrans), ecran, _TRUNCATE);
    }
    composer_texte(lu, _countof(lu), "layout.description", { "screens", ecrans });
    SetDlgItemTextW(p.page, ID_IMAGE, lu);
}

static void nommer_bouton_de_cote(int id, const char *nom)
{
    WCHAR lu[128];
    _snwprintf_s(lu, _countof(lu), _TRUNCATE, L"%ls, %ls", lire_texte(nom), lire_texte("narrator.selected"));
    SetDlgItemTextW(p.page, id, est_choisi(id) ? lu : lire_texte(nom));
}

// Relit les écrans, puis montre la place choisie s'il y en a une
static void montrer_disposition(void)
{
    EtatLiaison etat;
    const int lie = lire_etat_liaison(&etat) && etat.etat == LIAISON_CONNECTEE;
    if (!lie || !MultiByteToWideChar(CP_UTF8, 0, etat.autre, -1, p.autre, _countof(p.autre)))
        wcsncpy_s(p.autre, _countof(p.autre), lire_texte("computer.other_capitalized"), _TRUNCATE);
    lire_disposition_montree(&p.disposition);
    const PlaceMontree reglee = p.disposition.place;
    p.relie = lie && reglee != PLACE_INCONNUE;
    if (p.voulue == reglee)
        p.voulue = PLACE_INCONNUE;
    deplacer_autre_poste(&p.disposition, p.voulue);
    // Sans écran de l'autre poste à montrer, le bouton choisi ressort quand même
    if (p.voulue != PLACE_INCONNUE)
        p.disposition.place = p.voulue;

    lire_ecrans_au_narrateur();
    nommer_bouton_de_cote(ID_GAUCHE, "button.left");
    nommer_bouton_de_cote(ID_DROITE, "button.right");
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_TEXTE_MONTRE];
    if (lie) {
        composer_texte(titre, _countof(titre), "layout.position", { "computer", p.autre });
        composer_texte(detail, _countof(detail), "layout.precise_detail", { "computer", p.autre });
    }
    remplir_carte(CARTE_COTE, lie ? titre : lire_texte("layout.position_other"),
                  lire_texte(p.disposition.place == PLACE_DE_WINDOWS ? "layout.custom"
                             : p.disposition.place == PLACE_INCONNUE ? "layout.unknown"
                                                                     : "layout.centered"));
    remplir_carte(CARTE_CHANGEMENT, lire_texte("layout.apply"),
                  lire_texte(p.relie ? "layout.stays_connected" : "layout.next_connection"));
    remplir_carte(CARTE_WINDOWS, lire_texte("layout.precise"),
                  lie ? detail : lire_texte("layout.precise_later"));
    const int affichage = p.voulue != PLACE_INCONNUE ? SW_SHOWNA : SW_HIDE;
    // Un bouton caché ne doit pas garder le clavier
    HWND clavier = GetFocus();
    if (affichage == SW_HIDE && (clavier == GetDlgItem(p.page, ID_APPLIQUER) || clavier == GetDlgItem(p.page, ID_ANNULER)))
        SetFocus(GetDlgItem(p.page, ID_GAUCHE));
    ShowWindow(GetDlgItem(p.page, ID_CARTE + CARTE_CHANGEMENT), affichage);
    ShowWindow(GetDlgItem(p.page, ID_APPLIQUER), affichage);
    ShowWindow(GetDlgItem(p.page, ID_ANNULER), affichage);
    disposer_page();
}

static void choisir_cote(PlaceMontree place)
{
    p.voulue = place;
    montrer_disposition();
}

static void signaler(const WCHAR *texte)
{
    montrer_message(p.fenetre, p.theme, TITRE, texte, MB_ICONWARNING);
}

// Reliés, les écrans sont déplacés et le partage suit ; sinon, la place s'écrit dans les réglages, qui sont protégés
static void appliquer_cote(void)
{
    if (p.relie) {
        annoncer_place_appliquee(p.fenetre);
        if (!appliquer_place_montree(&p.disposition)) {
            signaler(lire_texte("layout.failed"));
            return;
        }
        choisir_cote(PLACE_INCONNUE);
        return;
    }
    HANDLE processus = NULL;
    if (!p.actions.executer_elevee(p.fenetre, p.voulue == PLACE_A_GAUCHE ? L"--reglage place gauche"
                                                                        : L"--reglage place droite", &processus))
        return;
    if (processus)
        CloseHandle(processus);
    choisir_cote(PLACE_INCONNUE);
}

static void creer_disposition(void)
{
    creer_texte(p.page, L"", ID_IMAGE);
    creer_bouton(p.page, lire_texte("button.left"), ID_GAUCHE, WS_GROUP);
    creer_bouton(p.page, lire_texte("button.right"), ID_DROITE, 0);
    creer_texte(p.page, L"", ID_CARTE + CARTE_COTE);
    creer_bouton(p.page, lire_texte("button.apply"), ID_APPLIQUER, WS_GROUP);
    creer_bouton(p.page, lire_texte("button.cancel"), ID_ANNULER, 0);
    creer_texte(p.page, L"", ID_CARTE + CARTE_CHANGEMENT);
    creer_bouton(p.page, lire_texte("button.display_settings"), ID_ECRANS_WINDOWS, WS_GROUP);
    creer_texte(p.page, L"", ID_CARTE + CARTE_WINDOWS);
    p.voulue = PLACE_INCONNUE;
    montrer_disposition();
}

// --- Commandes élevées, lancées par les pages des postes, des mises à jour et des options

static void autoriser_actions(void)
{
    for (HWND enfant = GetWindow(p.page, GW_CHILD); enfant; enfant = GetWindow(enfant, GW_HWNDNEXT)) {
        const int id = GetDlgCtrlID(enfant);
        if (id == ID_SERVICE || id == ID_AJOUTER || (id >= ID_ACTION && id < ID_AUTRES + MAX_POSTES_MONTRES))
            EnableWindow(enfant, !p.commande);
    }
}

static void executer(const WCHAR *commande)
{
    if (!p.commande && p.actions.executer_elevee(p.fenetre, commande, &p.commande))
        autoriser_actions();
}

// Vrai quand la commande vient de finir ; son échec est alors déjà dit
static int constater_fin_commande(void)
{
    DWORD code;
    if (!p.commande || WaitForSingleObject(p.commande, 0) != WAIT_OBJECT_0)
        return 0;
    // La fenêtre d'attente de « Se connecter » a éteint le panneau : il se rallume même si elle a été tuée
    EnableWindow(p.fenetre, TRUE);
    // Cette fenêtre a déjà tout dit pour les codes au-delà de 1
    const int echec = GetExitCodeProcess(p.commande, &code) && (code == 1 || code == 2);
    CloseHandle(p.commande);
    p.commande = NULL;
    autoriser_actions();
    if (echec)
        signaler(lire_texte("dashboard.action_failed"));
    return 1;
}

static void oublier_commande(void)
{
    if (p.commande)
        CloseHandle(p.commande);
    p.commande = NULL;
}

// --- Postes

static void relire_postes(PostesMontres *montres, LiaisonMontree *liaison)
{
    p.listes_lues = lire_listes_montrees(&p.sources);
    p.sources.etat_lu = lire_etat_liaison(&p.sources.etat);
    p.sources.recherche_finie = GetTickCount64() - p.debut_recherche >= DUREE_PREMIERE_RECHERCHE_MS;
    adresses_de_ce_poste(p.sources.adresses_ici, sizeof p.sources.adresses_ici);
    if (p.listes_lues)
        composer_postes(&p.sources, montres);
    else
        memset(montres, 0, sizeof *montres);
    composer_liaison(p.sources.etat_lu ? &p.sources.etat : NULL, lire_etat_du_service(), liaison);
}

static void creer_section(SectionPostes section, const WCHAR *titre)
{
    if (!GetDlgItem(p.page, ID_SECTION + section))
        creer_texte(p.page, titre, ID_SECTION + section);
}

static void creer_elements_postes(void)
{
    static const char *const SECTIONS[] = { "computers.allowed", "computers.blocked_title", "computers.add" };
    WCHAR lu[TAILLE_MAX_ADRESSE + 80];
    if (p.liaison.action != SERVICE_SANS_ACTION)
        creer_bouton(p.page, lire_texte(p.liaison.action == SERVICE_A_REPRENDRE ? "button.resume" : "button.pause"),
                     ID_SERVICE, WS_GROUP);
    creer_texte(p.page, L"", ID_RESUME);
    creer_texte(p.page, L"", ID_CARTE + CARTE_ICI);
    if (p.listes_lues && !p.sources.confiance.nombre)
        creer_texte(p.page, L"", ID_CARTE + CARTE_PREMIER);
    for (int i = 0; i < p.postes.nombre; i++) {
        const PosteMontre *m = &p.postes.postes[i];
        const SectionPostes section = section_du_genre(m->genre);
        creer_section(section, lire_texte(SECTIONS[section]));
        const char *action = m->genre == POSTE_REFUSE ? "button.unblock"
                             : m->suspendu            ? "button.resume"
                             : m->connectable         ? "button.connect"
                                                      : NULL;
        if (action && nom_sans_danger(m->nom)) {
            _snwprintf_s(lu, _countof(lu), _TRUNCATE, L"%ls, %ls", lire_texte(action), m->titre);
            creer_bouton(p.page, lu, ID_ACTION + i, WS_GROUP);
        }
        if ((m->genre == POSTE_DE_CONFIANCE || m->genre == POSTE_AJOUTE) && nom_sans_danger(m->nom)) {
            _snwprintf_s(lu, _countof(lu), _TRUNCATE, L"%ls, %ls", lire_texte("narrator.more_actions"), m->titre);
            creer_bouton(p.page, lu, ID_AUTRES + i, action ? 0 : WS_GROUP);
        }
        creer_texte(p.page, L"", ID_CARTE + i);
    }
    creer_section(SECTION_AJOUTER, lire_texte(SECTIONS[SECTION_AJOUTER]));
    creer_bouton(p.page, lire_texte("button.add_ask"), ID_AJOUTER, WS_GROUP);
    creer_texte(p.page, L"", ID_CARTE + CARTE_AJOUTER);
    autoriser_actions();
}

static void remplir_postes(void)
{
    p.verdict = p.liaison.verdict;
    montrer_resume(p.liaison.titre, p.liaison.detail);
    if (GetDlgItem(p.page, ID_CARTE + CARTE_PREMIER))
        remplir_carte(CARTE_PREMIER, lire_texte("computers.first"), lire_texte("computers.first_detail"));
    for (int i = 0; i < p.postes.nombre; i++)
        remplir_carte(i, p.postes.postes[i].titre, p.postes.postes[i].detail);
    remplir_carte(CARTE_AJOUTER, lire_texte(p.listes_lues ? "computers.not_listed" : "computers.list_unavailable"),
                  p.listes_lues ? lire_texte("computers.not_listed_detail") : L"");
    remplir_carte(CARTE_ICI, p.listes_lues ? p.postes.titre_ici : lire_texte("computers.this_one"),
                  p.listes_lues ? p.postes.detail_ici : L"");
    disposer_page();
}

// Les boutons changent : la page est refaite, à la même hauteur, le clavier restant sur le même bouton du même poste
static void refaire_postes(const PostesMontres *montres)
{
    const int id = GetParent(GetFocus()) == p.page ? GetDlgCtrlID(GetFocus()) : 0;
    const int genre = id >= ID_AUTRES ? ID_AUTRES : id >= ID_ACTION ? ID_ACTION : 0;
    char nom[TAILLE_MAX_ADRESSE] = "";
    if (genre)
        strcpy_s(nom, sizeof nom, p.postes.postes[id - genre].nom);
    HWND enfant = GetWindow(p.page, GW_CHILD);
    while (enfant) {
        HWND suivant = GetWindow(enfant, GW_HWNDNEXT);
        if (GetDlgCtrlID(enfant) != ID_TITRE)
            DestroyWindow(enfant);
        enfant = suivant;
    }
    p.postes = *montres;
    creer_elements_postes();
    remplir_postes();
    if (!id)
        return;
    HWND clavier = genre ? NULL : GetDlgItem(p.page, id);
    for (int i = 0; genre && i < p.postes.nombre; i++)
        if (strcmp(p.postes.postes[i].nom, nom) == 0)
            clavier = GetDlgItem(p.page, genre + i) ? GetDlgItem(p.page, genre + i) : GetDlgItem(p.page, ID_AUTRES + i);
    SetFocus(clavier ? clavier : GetDlgItem(p.fenetre, ID_ENTREE + PAGE_POSTES));
}

static void actualiser_postes(void)
{
    static PostesMontres montres;
    LiaisonMontree liaison;
    const int lues = p.listes_lues, premier = !p.sources.confiance.nombre;
    relire_postes(&montres, &liaison);
    const int memes_boutons = memes_postes_montres(&montres, &p.postes) && liaison.action == p.liaison.action &&
                              lues == p.listes_lues && premier == !p.sources.confiance.nombre;
    if (memes_boutons && memcmp(&liaison, &p.liaison, sizeof liaison) == 0 &&
        memcmp(&montres, &p.postes, sizeof montres) == 0)
        return;
    p.liaison = liaison;
    if (!memes_boutons) {
        refaire_postes(&montres);
        return;
    }
    p.postes = montres;
    remplir_postes();
}

static void suivre_postes(void)
{
    int relire = lire_reponses(&p.sources.presents);
    if (constater_fin_commande()) {
        // La page a pu changer pendant le message d'échec
        if (p.choisie != PAGE_POSTES)
            return;
        relire = 1;
    }
    if (++p.tour % TOURS_ENTRE_RELECTURES == 0) {
        demander_presents();
        oublier_absents(&p.sources.presents);
        relire = 1;
    }
    if (relire)
        actualiser_postes();
}

static void creer_postes(void)
{
    memset(&p.sources, 0, sizeof p.sources);
    p.tour = 0;
    p.debut_recherche = GetTickCount64();
    relire_postes(&p.postes, &p.liaison);
    if (ouvrir_presence())
        demander_presents();
    creer_elements_postes();
    remplir_postes();
    SetTimer(p.page, MINUTEUR_POSTES, PERIODE_POSTES_MS, NULL);
}

static void quitter_postes(void)
{
    if (KillTimer(p.page, MINUTEUR_POSTES))
        fermer_presence();
    oublier_commande();
}

// nom : UTF-8, déjà vérifié par nom_sans_danger
static void executer_sur(const WCHAR *debut, const char *nom, const WCHAR *suite)
{
    WCHAR large[TAILLE_MAX_ADRESSE], commande[TAILLE_MAX_ADRESSE + 64];
    if (!nom_sans_danger(nom) || !MultiByteToWideChar(CP_UTF8, 0, nom, -1, large, _countof(large)))
        return;
    swprintf(commande, _countof(commande), L"%ls \"%ls\"%ls", debut, large, suite);
    executer(commande);
}

// Poste relié en ce moment, qu'un geste couperait ; vide sans liaison
static void lire_poste_relie(WCHAR autre[TAILLE_AUTRE_POSTE])
{
    EtatLiaison etat;
    if (!lire_etat_liaison(&etat) || etat.etat != LIAISON_CONNECTEE ||
        !MultiByteToWideChar(CP_UTF8, 0, etat.autre, -1, autre, TAILLE_AUTRE_POSTE))
        autre[0] = 0;
}

// La fenêtre d'attente, d'un autre programme, reste devant le panneau
static void lancer_connexion(const char *nom)
{
    WCHAR suite[40];
    swprintf(suite, _countof(suite), L" --fenetre %llu", (unsigned long long)(UINT_PTR)p.fenetre);
    executer_sur(L"--choisir", nom, suite);
}

static void se_connecter(const PosteMontre *m)
{
    WCHAR relie[TAILLE_AUTRE_POSTE], contenu[TAILLE_TEXTE_MONTRE], instruction[TAILLE_TEXTE_MONTRE];
    lire_poste_relie(relie);
    composer_texte(instruction, _countof(instruction), "question.connect", { "computer", m->titre });
    composer_texte(contenu, _countof(contenu), "question.connect_detail", { "computer", m->titre },
                   { "other_computer", relie });
    if (!relie[0] || poser_question(p.fenetre, p.theme, TITRE, instruction, contenu, lire_texte("button.connect")))
        lancer_connexion(m->nom);
}

static void agir_sur_poste(int rang)
{
    if (rang >= p.postes.nombre)
        return;
    const PosteMontre m = p.postes.postes[rang];
    WCHAR instruction[TAILLE_TEXTE_MONTRE];
    if (m.genre == POSTE_REFUSE) {
        composer_texte(instruction, _countof(instruction), "question.unblock", { "computer", m.titre });
        if (poser_question(p.fenetre, p.theme, TITRE, instruction,
                           lire_texte("question.unblock_detail"), lire_texte("button.unblock")))
            executer_sur(L"--poste ne-plus-refuser", m.nom, L"");
    } else if (m.suspendu) {
        executer_sur(L"--poste reprendre", m.nom, L"");
    } else {
        se_connecter(&m);
    }
}

static void suspendre(const PosteMontre *m)
{
    WCHAR instruction[TAILLE_TEXTE_MONTRE];
    composer_texte(instruction, _countof(instruction), "question.pause", { "computer", m->titre });
    if (!m->relie || poser_question(p.fenetre, p.theme, TITRE, instruction,
                                    lire_texte("question.pause_detail"),
                                    lire_texte("button.pause")))
        executer_sur(L"--poste suspendre", m->nom, L"");
}

static void oublier(const PosteMontre *m)
{
    WCHAR instruction[TAILLE_TEXTE_MONTRE];
    composer_texte(instruction, _countof(instruction), "question.forget", { "computer", m->titre });
    if (poser_question(p.fenetre, p.theme, TITRE, instruction,
                       lire_texte(m->relie ? "question.forget_connected" : "question.forget_detail"),
                       lire_texte("button.forget")))
        executer_sur(L"--poste oublier", m->nom, L"");
}

static void montrer_autres_actions(int rang)
{
    enum { MENU_SUSPENDRE = 1, MENU_OUBLIER, MENU_RETIRER };
    if (rang >= p.postes.nombre)
        return;
    // Copié : la liste peut changer pendant que le menu est ouvert
    const PosteMontre m = p.postes.postes[rang];
    RECT r;
    GetWindowRect(GetDlgItem(p.page, ID_AUTRES + rang), &r);
    const POINT ou = { r.right, r.bottom };
    HMENU menu = commencer_menu(p.theme, ou);
    if (!menu)
        return;
    if (m.genre == POSTE_AJOUTE) {
        ajouter_entree(menu, MENU_RETIRER, 0xE74D, lire_texte("button.remove"), 0);
    } else {
        // Un poste suspendu a déjà son bouton « Reprendre »
        if (!m.suspendu)
            ajouter_entree(menu, MENU_SUSPENDRE, 0xE769, lire_texte("button.pause"), 0);
        ajouter_entree(menu, MENU_OUBLIER, 0xE74D, lire_texte("button.forget_ask"), 0);
    }
    switch (montrer_menu_dessine(menu, TPM_RETURNCMD | TPM_RIGHTALIGN, ou, p.fenetre)) {
    case MENU_SUSPENDRE: suspendre(&m); break;
    case MENU_OUBLIER: oublier(&m); break;
    case MENU_RETIRER: executer_sur(L"--poste retirer", m.nom, L""); break;
    }
}

static void ajouter_poste(void)
{
    char texte[TAILLE_MAX_ADRESSE];
    WCHAR relie[TAILLE_AUTRE_POSTE];
    lire_poste_relie(relie);
    switch (demander_poste(p.fenetre, p.theme, relie, texte)) {
    case SAISIE_PRINCIPALE: lancer_connexion(texte); break;
    case SAISIE_AJOUTER: executer_sur(L"--poste ajouter", texte, L""); break;
    default: break;
    }
}

static void changer_service(void)
{
    if (p.liaison.action == SERVICE_A_REPRENDRE) {
        executer(L"--reprendre");
        return;
    }
    WCHAR relie[TAILLE_AUTRE_POSTE], contenu[TAILLE_TEXTE_MONTRE];
    lire_poste_relie(relie);
    composer_texte(contenu, _countof(contenu), "question.pause_sharing_detail", { "computer", relie });
    if (!relie[0] || poser_question(p.fenetre, p.theme, TITRE, lire_texte("question.pause_sharing"), contenu,
                                    lire_texte("button.pause")))
        executer(L"--suspendre");
}

// --- Mises à jour

static void actualiser_site(const EtatLiaison *etat, const FichePoste *ici)
{
    HWND bouton = GetDlgItem(p.page, ID_CHERCHER), bascule = GetDlgItem(p.page, ID_HEBDOMADAIRE);
    composer_site(etat, ici, &p.site);
    SetWindowTextW(bouton, lire_texte(p.site.action == ACTION_SITE_INSTALLER ? "button.install_ask" : "button.search"));
    EnableWindow(bascule, p.listes_lues);
    // Un bouton éteint ne doit pas garder le clavier : il le reprend ensuite, si personne n'en a changé
    if (!p.site.possible && GetFocus() == bouton) {
        SetFocus(p.listes_lues ? bascule : GetDlgItem(p.fenetre, ID_ENTREE + PAGE_MISES_A_JOUR));
        p.clavier_a_rendre = 1;
    }
    EnableWindow(bouton, p.site.possible);
    if (p.site.possible && p.clavier_a_rendre) {
        if (GetFocus() == bascule)
            SetFocus(bouton);
        p.clavier_a_rendre = 0;
    }
    SendMessageW(bascule, BM_SETCHECK,
                 p.listes_lues && p.sources.reglages.recherche_hebdomadaire ? BST_CHECKED : BST_UNCHECKED, 0);
    remplir_carte(CARTE_CHERCHER, p.site.titre, p.site.detail);
    remplir_carte(CARTE_HEBDOMADAIRE, lire_texte("updates.weekly"),
                  lire_texte(p.listes_lues ? "updates.weekly_detail" : "dashboard.setting_unavailable"));
}

static void actualiser_versions(void)
{
    WCHAR ce_poste[64];
    DWORD taille = _countof(ce_poste);
    const FichePoste ici = fiche_de_ce_programme();
    EtatLiaison etat;
    if (!GetComputerNameW(ce_poste, &taille))
        wcsncpy_s(ce_poste, _countof(ce_poste), lire_texte("computer.this_one"), _TRUNCATE);
    const EtatLiaison *lu = lire_etat_liaison(&etat) ? &etat : NULL;
    composer_versions(lu, &ici, ce_poste, &p.versions);
    p.listes_lues = lire_listes_montrees(&p.sources);

    p.verdict = p.versions.verdict;
    montrer_resume(p.versions.titre, p.versions.detail);
    HWND bouton = GetDlgItem(p.page, ID_METTRE_A_JOUR), bascule = GetDlgItem(p.page, ID_AUTOMATIQUE);
    EnableWindow(bascule, p.listes_lues);
    // Un bouton caché ne doit pas garder le clavier
    if (!p.versions.proposee && GetFocus() == bouton)
        SetFocus(p.listes_lues ? bascule : GetDlgItem(p.fenetre, ID_ENTREE + PAGE_MISES_A_JOUR));
    ShowWindow(bouton, p.versions.proposee ? SW_SHOWNA : SW_HIDE);
    SendMessageW(bascule, BM_SETCHECK,
                 p.listes_lues && p.sources.reglages.mises_a_jour_automatiques ? BST_CHECKED : BST_UNCHECKED, 0);
    remplir_carte(CARTE_AUTOMATIQUE, lire_texte("updates.automatic"),
                  lire_texte(p.listes_lues ? "updates.automatic_detail" : "dashboard.setting_unavailable"));
    actualiser_site(lu, &ici);
}

static void suivre_versions(void)
{
    const int finie = constater_fin_commande();
    // La page a pu changer pendant le message d'échec
    if (p.choisie != PAGE_MISES_A_JOUR ||
        (!finie && ++p.tour % (p.site.en_cours ? TOURS_PENDANT_LE_SITE : TOURS_ENTRE_RELECTURES)))
        return;
    const VersionsMontrees avant = p.versions;
    const SiteMontre site_avant = p.site;
    const int lues = p.listes_lues;
    actualiser_versions();
    if (memcmp(&avant, &p.versions, sizeof avant) != 0 || memcmp(&site_avant, &p.site, sizeof site_avant) != 0 ||
        lues != p.listes_lues)
        disposer_page();
}

static void creer_site_officiel(void)
{
    creer_texte(p.page, lire_texte("updates.website_section"), ID_SECTION + 1);
    creer_bouton(p.page, lire_texte("button.search"), ID_CHERCHER, WS_GROUP);
    creer_texte(p.page, L"", ID_CARTE + CARTE_CHERCHER);
    creer_bascule(p.page, lire_texte("updates.weekly"), ID_HEBDOMADAIRE);
    creer_texte(p.page, L"", ID_CARTE + CARTE_HEBDOMADAIRE);
}

static void creer_versions(void)
{
    p.tour = p.clavier_a_rendre = 0;
    creer_bouton(p.page, lire_texte("button.install_ask"), ID_METTRE_A_JOUR, WS_GROUP);
    creer_texte(p.page, L"", ID_RESUME);
    creer_texte(p.page, lire_texte("updates.allowed_section"), ID_SECTION);
    creer_bascule(p.page, lire_texte("updates.automatic"), ID_AUTOMATIQUE);
    creer_texte(p.page, L"", ID_CARTE + CARTE_AUTOMATIQUE);
    creer_site_officiel();
    actualiser_versions();
    SetTimer(p.page, MINUTEUR_VERSIONS, PERIODE_POSTES_MS, NULL);
}

static void quitter_versions(void)
{
    KillTimer(p.page, MINUTEUR_VERSIONS);
    oublier_commande();
}

static void mettre_a_jour(void)
{
    demander_la_mise_a_jour(p.fenetre, p.theme);
    actualiser_versions();
    disposer_page();
}

static void agir_sur_le_site(void)
{
    static const FichePoste AUCUNE = { 0 };
    if (p.site.action == ACTION_SITE_INSTALLER)
        demander_la_version_du_site(p.fenetre, p.theme);
    else
        transmettre_au_site(DEMANDE_CHERCHER, &AUCUNE);
    actualiser_versions();
    disposer_page();
}

static void changer_hebdomadaire(void)
{
    executer(SendDlgItemMessageW(p.page, ID_HEBDOMADAIRE, BM_GETCHECK, 0, 0) == BST_CHECKED
                 ? L"--reglage recherche_hebdomadaire non"
                 : L"--reglage recherche_hebdomadaire oui");
}

static void changer_automatique(void)
{
    executer(SendDlgItemMessageW(p.page, ID_AUTOMATIQUE, BM_GETCHECK, 0, 0) == BST_CHECKED
                 ? L"--reglage mises_a_jour_automatiques non"
                 : L"--reglage mises_a_jour_automatiques oui");
}

// --- Options

static void actualiser_options(void)
{
    HWND bascule = GetDlgItem(p.page, ID_REECHELLE);
    p.listes_lues = lire_listes_montrees(&p.sources);
    EnableWindow(bascule, p.listes_lues);
    SendMessageW(bascule, BM_SETCHECK,
                 p.listes_lues && !p.sources.reglages.sans_reechelle_image_glisser ? BST_CHECKED : BST_UNCHECKED, 0);
    remplir_carte(CARTE_REECHELLE, lire_texte("options.drag_image"),
                  lire_texte(p.listes_lues ? "options.drag_image_detail" : "dashboard.setting_unavailable"));
}

static void suivre_options(void)
{
    const int finie = constater_fin_commande();
    // La page a pu changer pendant le message d'échec
    if (p.choisie != PAGE_OPTIONS || (!finie && ++p.tour % TOURS_ENTRE_RELECTURES))
        return;
    const int lues = p.listes_lues;
    actualiser_options();
    if (lues != p.listes_lues)
        disposer_page();
}

static void nommer_essai(const LangueOfferte *essai, WCHAR *texte, size_t taille)
{
    composer_texte(texte, taille, "options.trial_language", { "language", essai->nom });
}

// Celui de cette liste que l'utilisateur a choisi, sinon NULL
static const LangueOfferte *essai_choisi(const LangueOfferte *essais, int nombre)
{
    WCHAR code[TAILLE_CODE_LANGUE];
    langue_choisie(code);
    for (int i = 0; i < nombre; i++)
        if (wcscmp(essais[i].code, code) == 0)
            return &essais[i];
    return NULL;
}

static void ajouter_ligne(WCHAR texte[TAILLE_DETAIL], const WCHAR *ligne)
{
    wcsncat_s(texte, TAILLE_DETAIL, L"\n", _TRUNCATE);
    wcsncat_s(texte, TAILLE_DETAIL, ligne, _TRUNCATE);
}

// Montré seulement à qui a déposé un fichier dans le dossier d'essai
static void creer_essai(const LangueOfferte *choisi)
{
    enum { FAUTES_MONTREES = 10 };
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_DETAIL], ligne[TAILLE_TEXTE_MONTRE];
    creer_bouton(p.page, lire_texte("button.open_folder"), ID_DOSSIER_ESSAIS, WS_GROUP);
    creer_bouton(p.page, lire_texte("button.reload"), ID_RECHARGER, 0);
    creer_texte(p.page, L"", ID_CARTE + CARTE_ESSAI);
    const ControleLangue *c = choisi ? controle_de_l_essai(choisi->code) : NULL;
    if (!c) {
        remplir_carte(CARTE_ESSAI, lire_texte("options.trials"), lire_texte("options.trials_detail"));
        return;
    }
    _snwprintf_s(ligne, _countof(ligne), _TRUNCATE, L"%ls.txt", choisi->code + 1);
    composer_texte(titre, _countof(titre), "options.trial", { "file", ligne });
    composer_texte(detail, _countof(detail), "options.trial_count", { "count", .nombre = (unsigned)c->traduits },
                   { "total", .nombre = (unsigned)c->attendus }, { "errors", .nombre = (unsigned)c->nombre });
    const int montrees = min(c->nombre, FAUTES_MONTREES);
    for (int i = 0; i < montrees; i++) {
        decrire_faute(&c->fautes[i], ligne, _countof(ligne));
        ajouter_ligne(detail, ligne);
    }
    if (c->nombre > montrees) {
        composer_texte(ligne, _countof(ligne), "options.trial_more",
                       { "count", .nombre = (unsigned)(c->nombre - montrees) });
        ajouter_ligne(detail, ligne);
    }
    remplir_carte(CARTE_ESSAI, titre, detail);
}

static void creer_options(void)
{
    p.tour = 0;
    // « Français, Langue » : la suite est pour le Narrateur
    WCHAR nom[96], langue[128];
    LangueOfferte essais[MAX_ESSAIS];
    const int nombre = lister_essais(essais);
    const LangueOfferte *choisi = essai_choisi(essais, nombre);
    wcsncpy_s(nom, _countof(nom), lire_texte("language"), _TRUNCATE);
    if (choisi)
        nommer_essai(choisi, nom, _countof(nom));
    _snwprintf_s(langue, _countof(langue), _TRUNCATE, L"%ls, %ls", nom, lire_texte("options.language"));
    creer_bouton(p.page, langue, ID_LANGUE, WS_GROUP);
    creer_texte(p.page, L"", ID_CARTE + CARTE_LANGUE);
    remplir_carte(CARTE_LANGUE, lire_texte("options.language"), L"");
    if (essais_admis()) {
        creer_bouton(p.page, lire_texte("button.contribute"), ID_CONTRIBUER, WS_GROUP);
        creer_texte(p.page, L"", ID_CARTE + CARTE_TRADUCTIONS);
        remplir_carte(CARTE_TRADUCTIONS, lire_texte("options.translations"), lire_texte("options.translations_detail"));
    }
    if (nombre)
        creer_essai(choisi);

    creer_texte(p.page, lire_texte("options.advanced"), ID_SECTION);
    creer_bascule(p.page, lire_texte("options.drag_image"), ID_REECHELLE);
    creer_texte(p.page, L"", ID_CARTE + CARTE_REECHELLE);

    actualiser_options();
    SetTimer(p.page, MINUTEUR_OPTIONS, PERIODE_POSTES_MS, NULL);
}

static void quitter_options(void)
{
    KillTimer(p.page, MINUTEUR_OPTIONS);
    oublier_commande();
}

static void changer_reechelle(void)
{
    executer(SendDlgItemMessageW(p.page, ID_REECHELLE, BM_GETCHECK, 0, 0) == BST_CHECKED
                 ? L"--reglage reechelle_image_glisser non"
                 : L"--reglage reechelle_image_glisser oui");
}

// --- À propos

static void creer_a_propos(void)
{
    WCHAR titre[96], detail[TAILLE_TEXTE_MONTRE], lu[160];
    p.actions.dater_programme(lu, _countof(lu));
    swprintf(titre, _countof(titre), TITRE L" %hs", VERSION_PRODUIT);
    composer_texte(detail, _countof(detail), "about.description", { "date", lu },
                   { "number", .nombre = VERSION_PROTOCOLE });
    creer_texte(p.page, L"", ID_CARTE + CARTE_PROGRAMME);
    remplir_carte(CARTE_PROGRAMME, titre, detail);

    lire_droits_du_projet(lu, _countof(lu));
    composer_texte(detail, _countof(detail), "about.license_detail", { "copyright", lu });
    creer_bouton(p.page, lire_texte("button.licenses"), ID_LICENCES, WS_GROUP);
    creer_texte(p.page, L"", ID_CARTE + CARTE_LICENCE);
    remplir_carte(CARTE_LICENCE, lire_texte("about.license"), detail);

    creer_texte(p.page, lire_texte("about.third_party"), ID_POINTS);
    for (int i = 0; i < NB_LOGICIELS_TIERS; i++) {
        const LogicielTiers *l = &LOGICIELS_TIERS[i];
        swprintf(titre, _countof(titre), L"%ls %ls", l->nom, l->version);
        composer_texte(detail, _countof(detail), "about.third_party_detail", { "role", lire_texte(l->role) },
                       { "license", lire_texte(l->licence) }, { "authors", l->auteurs });
        // Le pilote en place peut être d'une autre version, ou en panne
        if (i == 0) {
            WCHAR installee[TAILLE_TEXTE_MONTRE];
            p.actions.decrire_pilote(lu, _countof(lu));
            composer_texte(installee, _countof(installee), "about.installed", { "driver", lu });
            wcsncat_s(detail, _countof(detail), L"\n", _TRUNCATE);
            wcsncat_s(detail, _countof(detail), installee, _TRUNCATE);
        }
        composer_texte(lu, _countof(lu), "about.website", { "program", l->nom });
        creer_bouton(p.page, lu, ID_SITE + i, WS_GROUP);
        creer_texte(p.page, L"", ID_CARTE + CARTE_TIERS + i);
        remplir_carte(CARTE_TIERS + i, titre, detail);
    }
}

static void montrer_page(PagePanneau page)
{
    abandonner_verification();
    quitter_postes();
    quitter_versions();
    quitter_options();
    p.droite_resume = 0;
    HWND enfant;
    while ((enfant = GetWindow(p.page, GW_CHILD)) != NULL)
        DestroyWindow(enfant);
    memset(p.cartes, 0, sizeof p.cartes);
    p.choisie = page;
    p.defilement = 0;
    creer_texte(p.page, lire_texte(PAGES[page].nom), ID_TITRE);
    if (page == PAGE_DIAGNOSTIC) {
        // Créés avant le résumé, les boutons restent au-dessus de lui
        creer_bouton(p.page, lire_texte("button.check_again"), ID_REVERIFIER, WS_GROUP);
        creer_bouton(p.page, lire_texte("button.copy"), ID_COPIER, 0);
        creer_bouton(p.page, lire_texte("button.open_log"), ID_JOURNAL, 0);
        ShowWindow(creer_bouton(p.page, lire_texte("button.reactivate"), ID_REACTIVER, WS_GROUP), SW_HIDE);
        creer_texte(p.page, L"", ID_RESUME);
        creer_texte(p.page, lire_texte("diagnostics.checks"), ID_POINTS);
        verifier(0);
    } else if (page == PAGE_POSTES) {
        creer_postes();
    } else if (page == PAGE_DISPOSITION) {
        creer_disposition();
    } else if (page == PAGE_MISES_A_JOUR) {
        creer_versions();
    } else if (page == PAGE_OPTIONS) {
        creer_options();
    } else {
        creer_a_propos();
    }
    disposer_page();
    for (int i = 0; i < NB_PAGES; i++)
        InvalidateRect(GetDlgItem(p.fenetre, ID_ENTREE + i), NULL, FALSE);
}

// La page est refaite, et le clavier rendu à ce bouton, sinon à celui de la langue
static void changer_de_langue(int bouton)
{
    SetWindowTextW(p.fenetre, lire_texte("dashboard.title"));
    for (int i = 0; i < NB_PAGES; i++)
        SetDlgItemTextW(p.fenetre, ID_ENTREE + i, lire_texte(PAGES[i].nom));
    montrer_page(PAGE_OPTIONS);
    SetFocus(GetDlgItem(p.page, GetDlgItem(p.page, bouton) ? bouton : ID_LANGUE));
}

static void recharger_essai(void)
{
    relire_langue();
    changer_de_langue(ID_RECHARGER);
}

// Sous ce bouton, aligné sur sa droite
static POINT lieu_du_menu(int bouton)
{
    RECT r;
    GetWindowRect(GetDlgItem(p.page, bouton), &r);
    return (POINT){ r.right, r.bottom };
}

static void montrer_langues(void)
{
    enum { MENU_WINDOWS = 1, MENU_LANGUE, MENU_ESSAI = MENU_LANGUE + MAX_LANGUES };
    static const WCHAR COCHE = 0xE73E;
    LangueOfferte langues[MAX_LANGUES], essais[MAX_ESSAIS];
    WCHAR choisie[TAILLE_CODE_LANGUE];
    const int nombre = lister_langues(langues), choix = langue_choisie(choisie);
    const int nb_essais = lister_essais(essais);
    const POINT ou = lieu_du_menu(ID_LANGUE);
    HMENU menu = commencer_menu(p.theme, ou);
    if (!menu)
        return;
    ajouter_entree(menu, MENU_WINDOWS, choix ? 0 : COCHE, lire_texte("options.windows_language"),
                   choix ? 0 : MF_CHECKED);
    for (int i = 0; i < nombre; i++) {
        const int cochee = choix && wcscmp(langues[i].code, choisie) == 0;
        ajouter_entree(menu, MENU_LANGUE + i, cochee ? COCHE : 0, langues[i].nom, cochee ? MF_CHECKED : 0);
    }
    for (int i = 0; i < nb_essais; i++) {
        const int cochee = choix && wcscmp(essais[i].code, choisie) == 0;
        WCHAR nom[96];
        nommer_essai(&essais[i], nom, _countof(nom));
        ajouter_entree(menu, MENU_ESSAI + i, cochee ? COCHE : 0, nom, cochee ? MF_CHECKED : 0);
    }
    const int commande = montrer_menu_dessine(menu, TPM_RETURNCMD | TPM_RIGHTALIGN, ou, p.fenetre);
    // La page a pu changer pendant que le menu était ouvert
    if (!commande || p.choisie != PAGE_OPTIONS)
        return;
    const int retenu = choisir_langue(commande == MENU_WINDOWS ? NULL
                                      : commande >= MENU_ESSAI ? essais[commande - MENU_ESSAI].code
                                                               : langues[commande - MENU_LANGUE].code);
    changer_de_langue(ID_LANGUE);
    if (!retenu)
        signaler(lire_texte("dashboard.action_failed"));
}

// --- Contribuer aux traductions

// Le fichier est créé s'il le faut, le tableau de bord passe dans cette langue, puis le fichier s'ouvre
static void traduire(const WCHAR *code, const WCHAR *nom)
{
    WCHAR essai[TAILLE_CODE_LANGUE];
    _snwprintf_s(essai, _countof(essai), _TRUNCATE, L"%lc%ls", MARQUE_ESSAI, code);
    const int pret = preparer_essai(code, nom) && choisir_langue(essai);
    changer_de_langue(ID_CONTRIBUER);
    if (!pret || !ouvrir_essai(p.fenetre, code))
        signaler(lire_texte("dashboard.action_failed"));
}

static void ajouter_langue(void)
{
    enum { MENU_AUTRE = MAX_A_AJOUTER + 1 };
    LangueOfferte langues[MAX_A_AJOUTER];
    const int nombre = lister_langues_a_ajouter(langues);
    const POINT ou = lieu_du_menu(ID_CONTRIBUER);
    HMENU menu = commencer_menu(p.theme, ou);
    if (!menu)
        return;
    for (int i = 0; i < nombre; i++)
        ajouter_entree(menu, (UINT)i + 1, 0, langues[i].nom, 0);
    ajouter_entree(menu, MENU_AUTRE, 0xE710, lire_texte("options.other_language"), 0);
    const int commande = montrer_menu_dessine(menu, TPM_RETURNCMD | TPM_RIGHTALIGN, ou, p.fenetre);
    if (!commande || p.choisie != PAGE_OPTIONS)
        return;
    WCHAR nom[TAILLE_NOM_LANGUE], code[TAILLE_CODE_LANGUE];
    if (commande != MENU_AUTRE)
        traduire(langues[commande - 1].code, langues[commande - 1].nom);
    else if (demander_langue(p.fenetre, p.theme, nom, code))
        traduire(code, nom);
}

static void signaler_erreur(const WCHAR *code)
{
    WCHAR adresse[300];
    _snwprintf_s(adresse, _countof(adresse), _TRUNCATE,
                 ADRESSE_PROJET L"/issues/new?title=%%5B%ls%%5D%%20&body=%%0A%%0A" L"Version%%20%hs", code,
                 VERSION_PRODUIT);
    ShellExecuteW(p.fenetre, NULL, adresse, NULL, NULL, SW_SHOWNORMAL);
}

static void contribuer(void)
{
    enum { MENU_MODIFIER = 1, MENU_AJOUTER, MENU_SIGNALER, MENU_ENVOYER };
    WCHAR code[TAILLE_CODE_LANGUE], modifier[TAILLE_TEXTE_MONTRE];
    code_en_cours(code);
    const int essai = code[0] == MARQUE_ESSAI;
    const POINT ou = lieu_du_menu(ID_CONTRIBUER);
    HMENU menu = commencer_menu(p.theme, ou);
    if (!menu)
        return;
    const WCHAR *langue = lire_texte("language");
    composer_texte(modifier, _countof(modifier), "options.edit_translation", { "language", langue });
    ajouter_entree(menu, MENU_MODIFIER, 0xE70F, modifier, 0);
    ajouter_entree(menu, MENU_AJOUTER, 0xE710, lire_texte("options.add_language"), 0);
    ajouter_entree(menu, MENU_SIGNALER, 0xE730, lire_texte("options.report_error"), 0);
    if (essai)
        ajouter_entree(menu, MENU_ENVOYER, 0xE724, lire_texte("options.send_translation"), 0);
    const int commande = montrer_menu_dessine(menu, TPM_RETURNCMD | TPM_RIGHTALIGN, ou, p.fenetre);
    // La page a pu changer pendant que le menu était ouvert
    if (p.choisie != PAGE_OPTIONS)
        return;
    switch (commande) {
    case MENU_MODIFIER: traduire(code + essai, langue); break;
    case MENU_AJOUTER: ajouter_langue(); break;
    case MENU_SIGNALER: signaler_erreur(code + essai); break;
    case MENU_ENVOYER:
        ShellExecuteW(p.fenetre, NULL, wcscmp(code + essai, L"fr") == 0 ? ADRESSE_PROJET L"/blob/main/i18n/LISEZMOI.md"
                                                                       : ADRESSE_PROJET L"/blob/main/i18n/README.md",
                      NULL, NULL, SW_SHOWNORMAL);
        break;
    }
}

static LRESULT CALLBACK procedure_page(HWND page, UINT message, WPARAM wparam, LPARAM lparam)
{
    static int molette;
    switch (message) {
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(page, &r);
        FillRect((HDC)wparam, &r, p.fond);
        return 1;
    }
    case WM_DRAWITEM: dessiner_element((const DRAWITEMSTRUCT *)lparam); return TRUE;
    case WM_NOTIFY: {
        const NMHDR *avis = (const NMHDR *)lparam;
        if (avis->code != NM_CUSTOMDRAW)
            break;
        if (est_bascule((int)avis->idFrom))
            return dessiner_bascule((const NMCUSTOMDRAW *)lparam);
        break;
    }
    case WM_SIZE:
        if (p.page)
            disposer_page();
        return 0;
    case WM_VSCROLL: defiler(LOWORD(wparam)); return 0;
    case WM_MOUSEWHEEL: {
        // Un pavé tactile envoie de petites fractions de cran : elles s'ajoutent
        molette += GET_WHEEL_DELTA_WPARAM(wparam);
        const int deplacement = molette * e(100) / WHEEL_DELTA;
        if (deplacement) {
            molette -= deplacement * WHEEL_DELTA / e(100);
            defiler_vers(p.defilement - deplacement);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == MINUTEUR_VERIFICATION && p.en_cours)
            lire_verification();
        if (wparam == MINUTEUR_REACTIVATION) {
            KillTimer(page, MINUTEUR_REACTIVATION);
            verifier(0);
        }
        // Réduit, le panneau attend d'être montré de nouveau
        if (wparam == MINUTEUR_SUIVI && !IsIconic(p.fenetre))
            verifier(1);
        if (wparam == MINUTEUR_POSTES)
            suivre_postes();
        if (wparam == MINUTEUR_VERSIONS)
            suivre_versions();
        if (wparam == MINUTEUR_OPTIONS)
            suivre_options();
        return 0;
    case WM_COMMAND:
        // Pendant une commande, les boutons des postes sont éteints ; un geste déjà parti est ignoré
        if (LOWORD(wparam) >= ID_ACTION && LOWORD(wparam) < ID_ACTION + MAX_POSTES_MONTRES)
            agir_sur_poste(LOWORD(wparam) - ID_ACTION);
        else if (LOWORD(wparam) >= ID_AUTRES && LOWORD(wparam) < ID_AUTRES + MAX_POSTES_MONTRES)
            montrer_autres_actions(LOWORD(wparam) - ID_AUTRES);
        switch (LOWORD(wparam)) {
        case ID_SERVICE: changer_service(); break;
        case ID_AJOUTER: ajouter_poste(); break;
        case ID_METTRE_A_JOUR: mettre_a_jour(); break;
        case ID_AUTOMATIQUE: changer_automatique(); break;
        case ID_CHERCHER: agir_sur_le_site(); break;
        case ID_HEBDOMADAIRE: changer_hebdomadaire(); break;
        case ID_REVERIFIER: verifier(0); break;
        case ID_COPIER: copier(); break;
        case ID_REACTIVER: reactiver(); break;
        case ID_JOURNAL: p.actions.ouvrir_journal(p.fenetre); break;
        case ID_GAUCHE: choisir_cote(PLACE_A_GAUCHE); break;
        case ID_DROITE: choisir_cote(PLACE_A_DROITE); break;
        case ID_ANNULER: choisir_cote(PLACE_INCONNUE); break;
        case ID_APPLIQUER: appliquer_cote(); break;
        case ID_REECHELLE: changer_reechelle(); break;
        case ID_LANGUE: montrer_langues(); break;
        case ID_DOSSIER_ESSAIS: ouvrir_dossier_des_essais(p.fenetre); break;
        case ID_RECHARGER: recharger_essai(); break;
        case ID_CONTRIBUER: contribuer(); break;
        case ID_ECRANS_WINDOWS: ShellExecuteW(p.fenetre, NULL, L"ms-settings:display", NULL, NULL, SW_SHOWNORMAL); break;
        case ID_LICENCES:
            if (!montrer_textes_des_licences(p.fenetre))
                signaler(lire_texte("about.licenses_failed"));
            break;
        case ID_SITE:
        case ID_SITE + 1:
        case ID_SITE + 2:
        case ID_SITE + 3:
            ShellExecuteW(p.fenetre, NULL, LOGICIELS_TIERS[LOWORD(wparam) - ID_SITE].site, NULL, NULL, SW_SHOWNORMAL);
            break;
        }
        return 0;
    }
    return DefWindowProcW(page, message, wparam, lparam);
}

// --- Fenêtre

static void appliquer_theme(void)
{
    lire_couleurs(p.theme, &p.couleurs);
    if (p.fond)
        DeleteObject(p.fond);
    p.fond = CreateSolidBrush(p.couleurs.fond);
    habiller_barre_de_titre(p.fenetre, &p.couleurs);
    // Nom de thème non documenté : s'il disparaît, la barre de défilement reste claire
    SetWindowTheme(p.page, p.couleurs.sombre ? L"DarkMode_Explorer" : NULL, NULL);
    RedrawWindow(p.fenetre, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void disposer_fenetre(void)
{
    RECT r;
    GetClientRect(p.fenetre, &r);
    int y = e(8);
    for (int i = 0; i < NB_PAGES; i++) {
        // « À propos » est en bas
        const int haut = i == PAGE_A_PROPOS ? max(y, (int)r.bottom - e(12) - e(HAUTEUR_ENTREE)) : y;
        SetWindowPos(GetDlgItem(p.fenetre, ID_ENTREE + i), NULL, e(8), haut, e(LARGEUR_MENU) - e(16), e(HAUTEUR_ENTREE),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        y += e(HAUTEUR_ENTREE) + e(ECART_ENTREES);
    }
    SetWindowPos(p.page, NULL, e(LARGEUR_MENU), 0, max(0, r.right - e(LARGEUR_MENU)), r.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Grande pour la barre des tâches, petite pour la barre de titre, à l'échelle de l'écran
static void poser_icones(HWND fenetre, UINT ppp)
{
    static const struct { WPARAM genre; int mesure; } ICONES[] = { { ICON_BIG, SM_CXICON }, { ICON_SMALL, SM_CXSMICON } };
    for (int i = 0; i < _countof(ICONES); i++) {
        const int cote = GetSystemMetricsForDpi(ICONES[i].mesure, ppp);
        HICON neuve = LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(ICONE_PROGRAMME), IMAGE_ICON, cote, cote, 0);
        HICON ancienne = (HICON)SendMessageW(fenetre, WM_SETICON, ICONES[i].genre, (LPARAM)neuve);
        if (ancienne)
            DestroyIcon(ancienne);
    }
}

static LRESULT CALLBACK procedure_panneau(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    LRESULT resultat;
    if (message_du_menu(message, lparam, &resultat))
        return resultat;
    switch (message) {
    case WM_CREATE:
        p.fenetre = fenetre;
        creer_polices(&p.polices, GetDpiForWindow(fenetre));
        for (int i = 0; i < NB_PAGES; i++)
            creer_bouton(fenetre, lire_texte(PAGES[i].nom), ID_ENTREE + i, i ? 0 : WS_GROUP);
        p.page = CreateWindowExW(WS_EX_CONTROLPARENT, CLASSE_PAGE, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
                                 0, 0, 0, 0, fenetre, NULL, NULL, NULL);
        if (!p.page)
            return -1;
        appliquer_theme();
        disposer_fenetre();
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(fenetre, &r);
        FillRect((HDC)wparam, &r, p.fond);
        return 1;
    }
    case WM_DRAWITEM: dessiner_element((const DRAWITEMSTRUCT *)lparam); return TRUE;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED && p.page)
            disposer_fenetre();
        return 0;
    case WM_GETMINMAXINFO:
        if (p.polices.ppp)
            ((MINMAXINFO *)lparam)->ptMinTrackSize = (POINT){ e(620), e(420) };
        return 0;
    case WM_DPICHANGED: {
        const RECT *propose = (const RECT *)lparam;
        creer_polices(&p.polices, HIWORD(wparam));
        poser_icones(fenetre, HIWORD(wparam));
        SetWindowPos(fenetre, NULL, propose->left, propose->top, propose->right - propose->left,
                     propose->bottom - propose->top, SWP_NOZORDER | SWP_NOACTIVATE);
        disposer_fenetre();
        disposer_page();
        return 0;
    }
    case WM_DISPLAYCHANGE:
        if (p.choisie == PAGE_DISPOSITION && p.page)
            montrer_disposition();
        break;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        if (p.page)
            appliquer_theme();
        break;
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        if (id == IDCANCEL)
            DestroyWindow(fenetre);
        else if (id == IDOK)
            // Entrée : le bouton qui a le clavier
            SendMessageW(GetFocus(), BM_CLICK, 0, 0);
        else if (id >= ID_ENTREE && id < ID_ENTREE + NB_PAGES && id - ID_ENTREE != (int)p.choisie) {
            // Demandée par l'icône : le contrôle qui a le clavier part avec sa page
            if (!lparam)
                SetFocus(GetDlgItem(fenetre, id));
            montrer_page((PagePanneau)(id - ID_ENTREE));
        }
        return 0;
    }
    case WM_DESTROY:
        abandonner_verification();
        quitter_postes();
        quitter_versions();
        quitter_options();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

// Page précédente ou suivante, début et fin : la page défile, où que soit le clavier.
static int defiler_au_clavier(const MSG *msg)
{
    static const struct {
        WPARAM touche;
        WORD geste;
    } TOUCHES[] = { { VK_PRIOR, SB_PAGEUP }, { VK_NEXT, SB_PAGEDOWN }, { VK_HOME, SB_TOP }, { VK_END, SB_BOTTOM } };
    for (int i = 0; msg->message == WM_KEYDOWN && i < (int)_countof(TOUCHES); i++)
        if (msg->wParam == TOUCHES[i].touche) {
            defiler(TOUCHES[i].geste);
            return 1;
        }
    return 0;
}

// Contrôle de la page atteint par Tab ou une flèche, alors que avant avait le clavier : la page défile jusqu'à lui
static void montrer_le_clavier(HWND avant)
{
    HWND clavier = GetFocus();
    if (clavier == avant || GetParent(clavier) != p.page)
        return;
    RECT r, vue;
    GetWindowRect(clavier, &r);
    MapWindowPoints(NULL, p.page, (POINT *)&r, 2);
    GetClientRect(p.page, &vue);
    if (r.top < e(24))
        defiler_vers(p.defilement + r.top - e(24));
    else if (r.bottom > vue.bottom - e(24))
        defiler_vers(p.defilement + r.bottom - vue.bottom + e(24));
}

static void ramener_panneau(HWND panneau, PagePanneau page)
{
    if (IsIconic(panneau))
        ShowWindow(panneau, SW_RESTORE);
    // Une question du panneau est ouverte : elle passe devant, et la page reste
    if (page != PAGE_COURANTE && IsWindowEnabled(panneau))
        PostMessageW(panneau, WM_COMMAND, ID_ENTREE + (WPARAM)page, 0);
    SetForegroundWindow(GetLastActivePopup(panneau));
}

int montrer_panneau(HINSTANCE instance, PagePanneau page, ThemePanneau theme, const ActionsPanneau *actions)
{
    HWND deja = FindWindowW(CLASSE_PANNEAU, NULL);
    if (deja) {
        ramener_panneau(deja, page);
        return 0;
    }
    if (page == PAGE_COURANTE)
        page = PAGE_POSTES;
    p.theme = theme;
    p.actions = *actions;
    INITCOMMONCONTROLSEX controles = { .dwSize = sizeof controles, .dwICC = ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controles);
    WNDCLASSW classe = { .lpfnWndProc = procedure_page, .hInstance = instance, .lpszClassName = CLASSE_PAGE,
                         .hCursor = LoadCursorW(NULL, IDC_ARROW) };
    RegisterClassW(&classe);
    classe.lpfnWndProc = procedure_panneau;
    classe.lpszClassName = CLASSE_PANNEAU;
    RegisterClassW(&classe);
    HWND fenetre = CreateWindowExW(WS_EX_CONTROLPARENT, CLASSE_PANNEAU, lire_texte("dashboard.title"),
                                   WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                   CW_USEDEFAULT, CW_USEDEFAULT, 0, 0, NULL, NULL, instance, NULL);
    if (!fenetre)
        return 1;
    RECT ou;
    GetWindowRect(fenetre, &ou);
    MONITORINFO ecran = { .cbSize = sizeof ecran };
    GetMonitorInfoW(MonitorFromWindow(fenetre, MONITOR_DEFAULTTONEAREST), &ecran);
    const RECT *travail = &ecran.rcWork;
    const int largeur = min(e(980), travail->right - travail->left), hauteur = min(e(690), travail->bottom - travail->top);
    SetWindowPos(fenetre, NULL, (travail->left + travail->right - largeur) / 2, (travail->top + travail->bottom - hauteur) / 2,
                 largeur, hauteur, SWP_NOZORDER | SWP_NOACTIVATE);
    poser_icones(fenetre, GetDpiForWindow(fenetre));
    montrer_page(page);
    // Le cadre du clavier n'apparaît qu'à la première touche de déplacement
    SendMessageW(fenetre, WM_CHANGEUISTATE, MAKEWPARAM(UIS_SET, UISF_HIDEFOCUS), 0);
    ShowWindow(fenetre, SW_SHOWNORMAL);
    SetForegroundWindow(fenetre);
    SetFocus(GetDlgItem(fenetre, ID_ENTREE + (int)page));
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        HWND avant = GetFocus();
        if (!defiler_au_clavier(&msg) && !IsDialogMessageW(fenetre, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (msg.message == WM_KEYDOWN)
            montrer_le_clavier(avant);
    }
    detruire_polices(&p.polices);
    DeleteObject(p.fond);
    return 0;
}
