// Processus des cibles de dépôt (partage --cibles), lancé par le partage au niveau d'intégrité moyen : Windows ne
// laisse pas un programme ordinaire comme l'Explorateur déposer dans les fenêtres d'un programme élevé.
// Il tient MAX_CIBLES fenêtres presque transparentes, inscrites comme cibles de dépôt. Le partage les place devant
// ses miroirs et devant ses écrans virtuels, en permanence ; ce processus ne fait que rapporter les glissers qui y
// entrent, proposer l'effet que le partage lui donne, découper les cibles des écrans virtuels comme le partage le
// demande et poser au-dessus d'elles le curseur des miroirs.
// Un second processus (partage --cibles-elevees), au niveau du partage, ne tient que les cibles des miroirs de
// fenêtres élevées : un programme ordinaire n'y dépose pas, comme dans la vraie fenêtre.
// Il s'arrête quand le partage ferme son tube.
#define COBJMACROS
#include "glisser_windows.h"
#include "enveloppe_objet.h"

#include "fenetres_windows.h"
#include "glisser.h"
#include "objet_donnees_presse_papiers.h"
#include "tube_cibles.h"

#include <ole2.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>

#include <stdarg.h>
#include <stdio.h>

static HANDLE vers_partage;
// Plusieurs fils écrivent vers le partage (le principal, celui du glisser miroir mené ici) : un message à la fois
static SRWLOCK verrou_vers_partage = SRWLOCK_INIT;

static int envoyer_au_partage(uint8_t type, const void *debut, uint32_t taille_debut, const void *suite,
                              uint32_t taille_suite)
{
    AcquireSRWLockExclusive(&verrou_vers_partage);
    int envoye = ecrire_tube_cibles(vers_partage, type, debut, taille_debut, suite, taille_suite);
    ReleaseSRWLockExclusive(&verrou_vers_partage);
    return envoye;
}

static DWORD fil_principal;
// Effet proposé par la cible chez l'autre poste (GLISSER_EFFET_…), donné par le partage
static volatile LONG effet_distant = GLISSER_EFFET_COPIE;
// L'image du glisser montrée par le partage porte le signe de l'effet (TUBE_FLECHE) : la flèche reste le curseur
static volatile LONG fleche_gardee;

typedef struct {
    IDropTarget com;
    uint32_t rang;
    int accepte;  // le glisser en cours porte un contenu transportable, transmis au partage
    // Le glisser en cours est un glisser miroir du partage, au-dessus d'un miroir : la copie lui est proposée, sans
    // rien transmettre
    int glisser_miroir;
    // Objet du glisser au-dessus d'un miroir, glisser miroir ou vrai glisser d'ici, où la description de la vraie
    // cible de l'autre poste est écrite, et la version écrite
    IDataObject *objet_decrit;
    uint32_t version_ecrite;
    PositionCible derniere;
} Cible;

// Description du dépôt de la vraie cible de l'autre poste (TUBE_DESCRIPTION), écrite par le fil d'écoute
static SRWLOCK verrou_description_distante = SRWLOCK_INIT;
static DROPDESCRIPTION description_distante = { DROPIMAGE_INVALID };
static uint32_t version_description_distante = 1;

static Cible cibles[MAX_CIBLES];
static HWND fenetres[MAX_CIBLES];
// Curseur de l'autre poste, celui des miroirs ; NULL tant qu'il n'est pas connu. Lu et écrit par le fil principal.
static HCURSOR curseur_miroirs;
// Posté à la première cible par le fil d'écoute : wParam, le nouveau curseur, que le fil principal prend en charge
#define MESSAGE_CURSEUR (WM_APP + 1)
// Montre au-dessus des cibles l'image qui accompagne le curseur : c'est à la cible de le faire. NULL si indisponible.
static IDropTargetHelper *aide_image;
// Processus des cibles élevées (partage --cibles-elevees), qui ne tient que des cibles de miroirs
static int cibles_elevees;
// Objet du dernier glisser miroir entré dans une cible, gardé pour y changer l'image (TUBE_IMAGE_MIROIR) ;
// propre au fil principal
static IDataObject *objet_glisser_miroir;
static void appliquer_origine_miroir(void);
// --- L'aide qui dessine l'image du glisser au-dessus des cibles. Le partage peut la faire masquer
// (TUBE_MASQUER_IMAGE) : elle est alors sortie du glisser (DragLeave), et plus appelée jusqu'à ce qu'il la fasse
// remontrer (DragEnter). IDropTargetHelper::Show(FALSE) ne cache pas l'image. Propre au fil principal.

// Masquée jusqu'à ce que le partage la fasse remontrer (fin de l'image de l'autre poste, liaison perdue) ou jusqu'à
// un dépôt. Le glisser n'est pas reconnu à son objet : rentré dans une cible après une relance, il en donne un autre.
static int image_aide_masquee;
// Survol en cours d'une cible : sa fenêtre, l'objet, le dernier point et le dernier effet ; NULL hors des cibles
static HWND fenetre_survolee;
static IDataObject *objet_survole;
static POINT point_survole;
static DWORD effet_survole;
// L'aide est sortie du glisser pendant le survol en cours, image masquée
static int aide_sortie;
// Masquage demandé par le partage pendant un survol, appliqué au prochain DragOver
static int masquage_a_appliquer;

// Écrit dans l'objet un format fait d'un seul mot de 32 bits
static void ecrire_mot(IDataObject *objet, const wchar_t *nom, DWORD mot)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(nom), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM support = { TYMED_HGLOBAL };
    support.hGlobal = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    DWORD *valeur = support.hGlobal ? GlobalLock(support.hGlobal) : NULL;
    if (!valeur) {
        if (support.hGlobal)
            GlobalFree(support.hGlobal);
        return;
    }
    *valeur = mot;
    GlobalUnlock(support.hGlobal);
    if (FAILED(IDataObject_SetData(objet, &format, &support, TRUE)))
        GlobalFree(support.hGlobal);
}

// L'image de l'autre poste, montrée à la place de celle de l'aide, porte le refus ou l'effet, comme DragVisualWindow :
// « IsShowingLayered » demande alors à la source la flèche, comme quand l'aide dessine elle-même l'effet
static void annoncer_image_qui_dessine_l_effet(IDataObject *objet)
{
    if (objet)
        ecrire_mot(objet, L"IsShowingLayered", 1);
}

static void aide_entree(HWND f, IDataObject *objet, POINT p, DWORD effet)
{
    fenetre_survolee = f;
    objet_survole = objet;
    point_survole = p;
    effet_survole = effet;
    aide_sortie = image_aide_masquee;
    masquage_a_appliquer = 0;
    if (aide_image && !aide_sortie)
        IDropTargetHelper_DragEnter(aide_image, f, objet, &p, effet);
    if (aide_sortie)
        annoncer_image_qui_dessine_l_effet(objet);
}

static void appliquer_masquage(void);

static void aide_survol(POINT p, DWORD effet)
{
    point_survole = p;
    effet_survole = effet;
    if (masquage_a_appliquer) {
        masquage_a_appliquer = 0;
        appliquer_masquage();
    }
    if (aide_image && !aide_sortie)
        IDropTargetHelper_DragOver(aide_image, &p, effet);
}

static void aide_fin(IDataObject *objet_depose, POINT p, DWORD effet)
{
    if (aide_image && !aide_sortie) {
        if (objet_depose)
            IDropTargetHelper_Drop(aide_image, objet_depose, &p, effet);
        else
            IDropTargetHelper_DragLeave(aide_image);
    }
    fenetre_survolee = NULL;
    objet_survole = NULL;
    aide_sortie = 0;
    masquage_a_appliquer = 0;
}

// Sort l'aide du glisser survolant ou l'y fait rentrer, selon image_aide_masquee. Appelée seulement pendant un appel
// d'OLE à la cible : l'aide lit l'objet du glisser, qui est à un autre fil ; pendant cette lecture, COM traite les
// messages, et un DragLeave du glisser passerait au milieu de l'appel à l'aide, qui finirait sur un objet nul.
// Pendant un appel d'OLE, le fil du glisser attend la réponse : rien ne peut s'intercaler.
static void appliquer_masquage(void)
{
    int masquer = image_aide_masquee;
    if (!fenetre_survolee)
        return;
    if (masquer && !aide_sortie) {
        if (aide_image)
            IDropTargetHelper_DragLeave(aide_image);
        aide_sortie = 1;
        annoncer_image_qui_dessine_l_effet(objet_survole);
    } else if (!masquer && aide_sortie) {
        // « IsShowingLayered » est laissé à l'aide, qui le tient : remis à 0 ici, l'image du glisser revient réduite à
        // un coin, dans une fenêtre de la taille d'un curseur
        aide_sortie = 0;
        if (aide_image)
            IDropTargetHelper_DragEnter(aide_image, fenetre_survolee, objet_survole, &point_survole, effet_survole);
    }
}

// Demande du partage : pour le glisser qui survole les cibles en ce moment, au prochain DragOver ; sans survol, pour
// celui qui y entrera
static void masquer_image_aide(int masquer)
{
    image_aide_masquee = masquer;
    masquage_a_appliquer = fenetre_survolee != NULL;
}

static void tracer(const char *format, ...)
{
    char texte[512];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int debut = snprintf(texte, sizeof texte, "[%02u:%02u:%02u.%03u] ", t.wHour, t.wMinute, t.wSecond,
                         t.wMilliseconds);
    va_list arguments;
    va_start(arguments, format);
    int n = vsnprintf(texte + debut, sizeof texte - debut, format, arguments);
    va_end(arguments);
    if (n > 0)
        envoyer_au_partage(TUBE_TRACE, texte, (uint32_t)strlen(texte), NULL, 0);
}

static uint8_t touches_glisser(DWORD touches)
{
    return (uint8_t)(((touches & MK_SHIFT) ? GLISSER_TOUCHE_MAJ : 0) |
                     ((touches & MK_CONTROL) ? GLISSER_TOUCHE_CTRL : 0) | ((touches & MK_ALT) ? GLISSER_TOUCHE_ALT : 0));
}

// Copie seulement, si la source la permet et si la cible de l'autre poste l'accepte. Au dépôt, une cible d'écran
// virtuel refuse toujours : l'autre poste reproduit le glisser, l'original ne doit pas bouger. Avant, elle annonce
// l'effet de l'autre poste, pour que la source dessine le bon signe : un glisser XAML (fil d'Ariane de l'Explorateur)
// met son sens interdit dans l'image même, que l'autre poste montre.
static DWORD effet_propose(const Cible *c, DWORD permis, int depot)
{
    if (c->glisser_miroir) {
        // La vraie cible refuse : le glisser miroir est refusé aussi
        AcquireSRWLockShared(&verrou_description_distante);
        int refus = description_distante.type == DROPIMAGE_NONE;
        ReleaseSRWLockShared(&verrou_description_distante);
        return refus ? DROPEFFECT_NONE : permis & DROPEFFECT_COPY;
    }
    if (!c->accepte || !(permis & DROPEFFECT_COPY) || (depot && c->rang >= PREMIERE_CIBLE_ECRAN))
        return DROPEFFECT_NONE;
    return InterlockedCompareExchange(&effet_distant, 0, 0) == GLISSER_EFFET_COPIE ? DROPEFFECT_COPY
                                                                                    : DROPEFFECT_NONE;
}

// Écrit dans l'objet du glisser la description de la vraie cible de l'autre poste, quand elle a changé, comme le
// fait toute cible : sa source montre alors la flèche et le texte (« Copier vers… »). À la sortie, effacer remet une
// description sans valeur, que la cible suivante remplace.
static void ecrire_description_distante(Cible *c, int effacer)
{
    if (!c->objet_decrit)
        return;
    AcquireSRWLockShared(&verrou_description_distante);
    DROPDESCRIPTION d = description_distante;
    uint32_t version = version_description_distante;
    ReleaseSRWLockShared(&verrou_description_distante);
    if (effacer) {
        d = (DROPDESCRIPTION){ DROPIMAGE_INVALID };
        version = 0;
    }
    if (version == c->version_ecrite)
        return;
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_DROPDESCRIPTION), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support = { TYMED_HGLOBAL };
    support.hGlobal = GlobalAlloc(GMEM_MOVEABLE, sizeof d);
    DROPDESCRIPTION *p = support.hGlobal ? GlobalLock(support.hGlobal) : NULL;
    if (!p)
        return;
    *p = d;
    GlobalUnlock(support.hGlobal);
    if (FAILED(IDataObject_SetData(c->objet_decrit, &format, &support, TRUE)))
        GlobalFree(support.hGlobal);
    c->version_ecrite = version;
}

static void rendre_objet_decrit(Cible *c)
{
    ecrire_description_distante(c, 1);
    if (c->objet_decrit)
        IDataObject_Release(c->objet_decrit);
    c->objet_decrit = NULL;
}

static void garder_objet_decrit(Cible *c, IDataObject *objet)
{
    c->objet_decrit = objet;
    IDataObject_AddRef(objet);
    c->version_ecrite = 0;
    ecrire_description_distante(c, 0);
}

static int envoyer_position(uint8_t type, Cible *c, POINTL point, DWORD touches, const void *suite,
                            uint32_t taille_suite)
{
    c->derniere = (PositionCible){ c->rang, point.x, point.y, touches_glisser(touches) };
    uint8_t message[TAILLE_POSITION_CIBLE];
    ecrire_position_cible(&c->derniere, message);
    return envoyer_au_partage(type, message, sizeof message, suite, taille_suite);
}

static HRESULT STDMETHODCALLTYPE cible_interface(IDropTarget *c, REFIID iid, void **objet)
{
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IDropTarget)) {
        *objet = c;
        return S_OK;
    }
    *objet = NULL;
    return E_NOINTERFACE;
}

// Les cibles vivent autant que le processus
static ULONG STDMETHODCALLTYPE cible_ajouter(IDropTarget *c)
{
    (void)c;
    return 2;
}

static ULONG STDMETHODCALLTYPE cible_liberer(IDropTarget *c)
{
    (void)c;
    return 1;
}

// L'Explorateur range parfois une image vide dans le glisser, puis la vraie un peu plus tard (constaté : de 60 à
// 220 ms après l'entrée dans une cible), ou jamais : Windows montre alors un cadre blanc, même d'un Explorateur à un
// autre. Une image vide à l'entrée est relue pendant le survol ; une fois remplie, l'aide la remontre.
static IDataObject *objet_image_vide;
// Objet du dernier glisser entré dans une cible d'écran virtuel, gardé jusqu'à la réponse du partage
// (TUBE_SUIVRE_IMAGE) ; propre au fil des cibles
static IDataObject *objet_entree_ecran;
static ULONGLONG instant_entree, derniere_lecture;
#define PERIODE_LECTURE_IMAGE_MS 50
#define ATTENTE_MAX_IMAGE_MS 3000

// Options de l'image du glisser : IMAGE_GLISSER_CADRE quand la source laisse l'aide de Windows composer l'image
// (« UsingDefaultDragImage », posé par l'Explorateur), qui la montre alors sur un fond blanc, dans un cadre
static uint32_t options_image(IDataObject *objet)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"UsingDefaultDragImage"), NULL, DVASPECT_CONTENT,
                         -1, TYMED_HGLOBAL };
    STGMEDIUM support;
    uint32_t options = 0;
    if (IDataObject_GetData(objet, &format, &support) != S_OK)
        return 0;
    const DWORD *valeur = support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= sizeof(DWORD)
                              ? GlobalLock(support.hGlobal)
                              : NULL;
    if (valeur) {
        options = *valeur ? IMAGE_GLISSER_CADRE : 0;
        GlobalUnlock(support.hGlobal);
    }
    ReleaseStgMedium(&support);
    return options;
}

// Côté de l'image que Windows dessine pour un glisser parti du fil d'Ariane, à 96 ppp
#define COTE_IMAGE_XAML 80

// Image du premier élément glissé, faite par le Shell ; NULL sans elle. À libérer par DeleteObject.
static HBITMAP fabriquer_image_element(IDataObject *objet, int cote)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"Shell IDList Array"), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    if (IDataObject_GetData(objet, &format, &support) != S_OK)
        return NULL;
    HBITMAP image = NULL;
    const CIDA *liste = support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= 3 * sizeof(UINT)
                            ? GlobalLock(support.hGlobal)
                            : NULL;
    if (liste) {
        const uint8_t *base = (const uint8_t *)liste;
        PIDLIST_ABSOLUTE element = liste->cidl ? ILCombine((PCIDLIST_ABSOLUTE)(base + liste->aoffset[0]),
                                                           (PCUIDLIST_RELATIVE)(base + liste->aoffset[1]))
                                               : NULL;
        IShellItemImageFactory *fabrique = NULL;
        SIZE taille = { cote, cote };
        if (element &&
            SUCCEEDED(SHCreateItemFromIDList(element, &IID_IShellItemImageFactory, (void **)&fabrique))) {
            if (FAILED(IShellItemImageFactory_GetImage(fabrique, taille, SIIGBF_RESIZETOFIT, &image)))
                image = NULL;
            IShellItemImageFactory_Release(fabrique);
        }
        ILFree(element);
        GlobalUnlock(support.hGlobal);
    }
    ReleaseStgMedium(&support);
    return image;
}

// Glisser sans image rangée (contrôle XAML) : image faite par le Shell, à l'échelle de l'écran virtuel survolé, envoyée
// au format de « DragImageBits ». L'autre poste la donne à son glisser, et sa cible y ajoute son texte.
static int envoyer_image_fabriquee(const Cible *c, IDataObject *objet, POINTL point)
{
    ULONGLONG debut = GetTickCount64();
    POINT p = { point.x, point.y };
    UINT ppp = 96, inutile;
    if (FAILED(GetDpiForMonitor(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &ppp, &inutile)))
        ppp = 96;
    HBITMAP image = fabriquer_image_element(objet, MulDiv(COTE_IMAGE_XAML, ppp, 96));
    BITMAP b;
    if (!image || !GetObjectW(image, sizeof b, &b) || b.bmWidth <= 0 || b.bmHeight <= 0 ||
        b.bmWidth > COTE_MAX_IMAGE_GLISSER || b.bmHeight > COTE_MAX_IMAGE_GLISSER) {
        if (image)
            DeleteObject(image);
        return 0;
    }
    size_t octets = (size_t)b.bmWidth * b.bmHeight * 4;
    uint8_t *bits = calloc(1, 24 + octets);
    BITMAPINFO info = { .bmiHeader = { sizeof(BITMAPINFOHEADER), b.bmWidth, b.bmHeight, 1, 32, BI_RGB } };
    HDC dc = GetDC(NULL);
    int lues = bits && dc ? GetDIBits(dc, image, 0, (UINT)b.bmHeight, bits + 24, &info, DIB_RGB_COLORS) : 0;
    if (dc)
        ReleaseDC(NULL, dc);
    DeleteObject(image);
    if (lues != b.bmHeight) {
        free(bits);
        return 0;
    }
    // Curseur au milieu, vers le bas, comme dans les images de l'Explorateur : (48,89) pour 96 points
    int32_t entete_image[4] = { b.bmWidth, b.bmHeight, b.bmWidth / 2, b.bmHeight * 89 / 96 };
    memcpy(bits, entete_image, sizeof entete_image);
    // Couleurs pas encore multipliées par l'opacité : une couleur dépasse alors l'opacité
    uint8_t *points = bits + 24;
    int a_multiplier = 0;
    for (size_t i = 0; i < octets && !a_multiplier; i += 4)
        a_multiplier = points[i] > points[i + 3] || points[i + 1] > points[i + 3] || points[i + 2] > points[i + 3];
    for (size_t i = 0; i < octets; i += 4) {
        for (int k = 0; k < 3 && a_multiplier; k++)
            points[i + k] = (uint8_t)(points[i + k] * points[i + 3] / 255);
        // Translucide comme l'aide de Windows rend les images qu'elle range
        for (int k = 0; k < 4; k++)
            points[i + k] = (uint8_t)(points[i + k] * 191 / 255);
    }
    uint32_t entete[2] = { (uint32_t)c->rang, IMAGE_FABRIQUEE };
    int envoyee = envoyer_au_partage(TUBE_IMAGE, entete, sizeof entete, bits, (uint32_t)(24 + octets));
    free(bits);
    tracer("glisser sans image rangée : image de %ldx%ld faite par le Shell en %llu ms, à %u ppp", b.bmWidth,
           b.bmHeight, GetTickCount64() - debut, ppp);
    return envoyee;
}

// Lit l'image du glisser (format « DragImageBits », lignes de bas en haut après un en-tête de 24 octets) et l'écrit
// dans le tube sous le type donné, 0 pour ne rien écrire. Renvoie le nombre de points visibles, -1 sans image.
static int envoyer_origine_suivie(const Cible *c, uint8_t type);

static long lire_image(const Cible *c, IDataObject *objet, uint8_t type, POINTL point)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"DragImageBits"), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    HRESULT lu = IDataObject_GetData(objet, &format, &support);
    if (lu != S_OK) {
        if (type == TUBE_IMAGE && !envoyer_image_fabriquee(c, objet, point)) {
            tracer("glisser sans image pour le curseur (0x%08lx)", (unsigned long)lu);
            // Message sans image : le partage oublie celle qu'il garde peut-être d'un glisser précédent
            uint32_t entete[2] = { (uint32_t)c->rang, 0 };
            envoyer_au_partage(type, entete, sizeof entete, NULL, 0);
        }
        return -1;
    }
    const uint8_t *bits = GlobalLock(support.hGlobal);
    SIZE_T taille = GlobalSize(support.hGlobal);
    long visibles = 0;
    for (SIZE_T i = 24 + 3; bits && i < taille; i += 4)
        visibles += bits[i] != 0;
    uint32_t entete[2] = { (uint32_t)c->rang, type && bits ? options_image(objet) : 0 };
    if (type && bits && taille <= MAX_MESSAGE_TUBE_CIBLES - sizeof entete)
        envoyer_au_partage(type, entete, sizeof entete, bits, (uint32_t)taille);
    if (bits)
        GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
    return visibles;
}

static void oublier_image_vide(void)
{
    if (objet_image_vide)
        IDataObject_Release(objet_image_vide);
    objet_image_vide = NULL;
}

// Pendant le survol : l'image vide à l'entrée est-elle remplie ?
static void relire_image_vide(const Cible *c, POINTL point, DWORD effet)
{
    ULONGLONG maintenant = GetTickCount64();
    if (!objet_image_vide || maintenant - derniere_lecture < PERIODE_LECTURE_IMAGE_MS)
        return;
    derniere_lecture = maintenant;
    if (maintenant - instant_entree > ATTENTE_MAX_IMAGE_MS) {
        tracer("image du glisser toujours vide %llu ms après l'entrée dans la cible %u", maintenant - instant_entree,
               c->rang);
        oublier_image_vide();
        return;
    }
    if (lire_image(c, objet_image_vide, 0, point) <= 0)
        return;
    // Cible d'écran virtuel : l'image remplie part aussi au glisser miroir de l'autre poste, qui a reçu l'image vide
    if (c->rang >= PREMIERE_CIBLE_ECRAN && !envoyer_origine_suivie(c, TUBE_IMAGE_REMPLIE))
        lire_image(c, objet_image_vide, TUBE_IMAGE_REMPLIE, point);
    tracer("image du glisser remplie %llu ms après l'entrée dans la cible %u", maintenant - instant_entree, c->rang);
    POINT p = { point.x, point.y };
    aide_fin(NULL, p, effet);
    aide_entree(fenetres[c->rang], objet_image_vide, p, effet);
    oublier_image_vide();
}

// Contenus lus à l'entrée d'un glisser, mis à la suite pour TUBE_ENTREE
typedef struct {
    uint8_t *octets;
    uint32_t total;
    char liste[96];  // genres lus, pour la trace
} ContenusLus;

// Ajoute un contenu ; renvoie 0 s'il ne tient pas dans le message
static int ajouter_contenu(ContenusLus *lus, uint8_t genre, const void *donnees, size_t taille)
{
    const uint32_t place = MAX_MESSAGE_TUBE_CIBLES - TAILLE_POSITION_CIBLE;
    if (taille > place - lus->total - TAILLE_ENTETE_CONTENU_CIBLE) {
        tracer("contenu %u de %zu octets trop grand, laissé de côté", genre, taille);
        return 0;
    }
    uint8_t *agrandi = realloc(lus->octets, lus->total + TAILLE_ENTETE_CONTENU_CIBLE + taille);
    if (!agrandi)
        return 0;
    uint32_t t = (uint32_t)taille;
    agrandi[lus->total] = genre;
    memcpy(agrandi + lus->total + 1, &t, 4);
    memcpy(agrandi + lus->total + TAILLE_ENTETE_CONTENU_CIBLE, donnees, taille);
    lus->octets = agrandi;
    lus->total += TAILLE_ENTETE_CONTENU_CIBLE + t;
    snprintf(lus->liste + strlen(lus->liste), sizeof lus->liste - strlen(lus->liste), " %u", genre);
    return 1;
}

// Contenu d'un flux, depuis son début ; NULL s'il est vide, illisible ou trop grand
static uint8_t *lire_flux(IStream *flux, size_t *taille)
{
    LARGE_INTEGER zero = { 0 };
    IStream_Seek(flux, zero, STREAM_SEEK_SET, NULL);
    size_t capacite = 1u << 20;
    uint8_t *octets = malloc(capacite);
    *taille = 0;
    ULONG lus = 0;
    while (octets) {
        if (*taille == capacite) {
            uint8_t *agrandi = capacite < MAX_MESSAGE_TUBE_CIBLES ? realloc(octets, capacite * 2) : NULL;
            if (!agrandi) {
                free(octets);
                return NULL;
            }
            octets = agrandi;
            capacite *= 2;
        }
        if (FAILED(IStream_Read(flux, octets + *taille, (ULONG)(capacite - *taille), &lus)) || !lus)
            break;
        *taille += lus;
    }
    if (octets && !*taille) {
        free(octets);
        return NULL;
    }
    return octets;
}

// Lit un format en mémoire, ou aussi dans un flux si flux_admis, et l'ajoute ; renvoie 1 s'il a été ajouté
static int lire_format(ContenusLus *lus, IDataObject *objet, uint8_t genre, UINT format, int flux_admis)
{
    FORMATETC f = { (CLIPFORMAT)format, NULL, DVASPECT_CONTENT, -1,
                    TYMED_HGLOBAL | (flux_admis ? TYMED_ISTREAM : 0) };
    STGMEDIUM support;
    if (!format || IDataObject_GetData(objet, &f, &support) != S_OK)
        return 0;
    int ajoute = 0;
    if (support.tymed == TYMED_HGLOBAL) {
        const void *bloc = GlobalLock(support.hGlobal);
        if (bloc) {
            ajoute = ajouter_contenu(lus, genre, bloc, GlobalSize(support.hGlobal));
            GlobalUnlock(support.hGlobal);
        }
    } else if (support.tymed == TYMED_ISTREAM && support.pstm) {
        size_t taille;
        uint8_t *octets = lire_flux(support.pstm, &taille);
        if (octets)
            ajoute = ajouter_contenu(lus, genre, octets, taille);
        free(octets);
    }
    ReleaseStgMedium(&support);
    return ajoute;
}

// Contenus transportables de l'objet glissé, à la suite (TUBE_ENTREE) ; renvoie leur taille totale, 0 s'il n'y en a
// aucun. *contenus est à libérer par free.
static uint32_t lire_contenus(IDataObject *objet, uint8_t **contenus)
{
    ContenusLus lus = { 0 };
    lire_format(&lus, objet, CONTENU_CIBLE_FICHIERS, CF_HDROP, 0);
    lire_format(&lus, objet, CONTENU_CIBLE_TEXTE, CF_UNICODETEXT, 0);
    lire_format(&lus, objet, CONTENU_CIBLE_HTML, RegisterClipboardFormatW(L"HTML Format"), 0);
    lire_format(&lus, objet, CONTENU_CIBLE_RTF, RegisterClipboardFormatW(L"Rich Text Format"), 0);
    // Office ne donne son PNG que dans un flux. Une image Windows, bien plus grosse, ne sert qu'à défaut de PNG.
    if (!lire_format(&lus, objet, CONTENU_CIBLE_PNG, RegisterClipboardFormatW(L"PNG"), 1))
        lire_format(&lus, objet, CONTENU_CIBLE_DIB, CF_DIB, 0);
    // L'image vectorielle voyage à côté de l'image en points, pour les cibles qui savent la lire
    lire_format(&lus, objet, CONTENU_CIBLE_SVG, RegisterClipboardFormatW(L"image/svg+xml"), 1);
    if (lus.total)
        tracer("contenus du glisser lus :%s (%u octets)", lus.liste, lus.total);
    *contenus = lus.octets;
    return lus.total;
}

static HRESULT STDMETHODCALLTYPE cible_entree(IDropTarget *com, IDataObject *objet, DWORD touches,
                                             POINTL point, DWORD *effet)
{
    Cible *c = (Cible *)com;
    c->accepte = c->glisser_miroir = 0;
    oublier_image_vide();
    FORMATETC numero_glisser = { (CLIPFORMAT)RegisterClipboardFormatW(FORMAT_NUMERO_GLISSER), NULL, DVASPECT_CONTENT,
                                 -1, TYMED_HGLOBAL };
    if (IDataObject_QueryGetData(objet, &numero_glisser) == S_OK) {
        // Glisser miroir du partage, au-dessus du miroir d'une fenêtre de l'autre poste : le glisser d'origine, chez
        // l'autre, est lui-même au-dessus de cette fenêtre, et c'est lui qui déposera. Une cible d'écran virtuel le
        // refuse, sans rien transmettre.
        c->glisser_miroir = c->rang < PREMIERE_CIBLE_ECRAN;
        rendre_objet_decrit(c);
        if (c->glisser_miroir)
            garder_objet_decrit(c, objet);
        // Objet gardé dès la première cible, d'écran virtuel comprise, pour pouvoir changer son image partout
        if (objet_glisser_miroir != objet) {
            if (objet_glisser_miroir)
                IDataObject_Release(objet_glisser_miroir);
            objet_glisser_miroir = objet;
            IDataObject_AddRef(objet);
            tracer("glisser miroir entré dans la cible %u : objet gardé", c->rang);
            // Image remplie par la source de l'autre poste avant que le glisser miroir entre ici
            appliquer_origine_miroir();
        }
    } else {
        // Devant un miroir aussi, l'image part, avant l'entrée : l'autre poste en fait la vignette que montre une
        // application du Windows Store au-dessus de laquelle il reproduit le glisser. Pas pour le processus élevé :
        // aucune de ces applications n'est élevée, et une seule image attend à la fois chez le partage.
        int ecran = c->rang >= PREMIERE_CIBLE_ECRAN;
        int envoyer = ecran ? !envoyer_origine_suivie(c, TUBE_IMAGE) : !cibles_elevees;
        long visibles = lire_image(c, objet, envoyer ? TUBE_IMAGE : 0, point);
        if (visibles >= 0 && c->rang >= PREMIERE_CIBLE_ECRAN) {
            if (objet_entree_ecran)
                IDataObject_Release(objet_entree_ecran);
            objet_entree_ecran = objet;
            IDataObject_AddRef(objet);
        }
        if (visibles == 0) {
            objet_image_vide = objet;
            IDataObject_AddRef(objet);
            instant_entree = derniere_lecture = GetTickCount64();
        }
        uint8_t *contenus;
        uint32_t taille = lire_contenus(objet, &contenus);
        if (taille) {
            // L'effet de l'autre poste n'est pas encore connu : la copie est proposée d'ici là. Sa description non
            // plus : celle d'avant, d'une autre fenêtre, est oubliée.
            InterlockedExchange(&effet_distant, GLISSER_EFFET_COPIE);
            AcquireSRWLockExclusive(&verrou_description_distante);
            description_distante = (DROPDESCRIPTION){ DROPIMAGE_INVALID };
            version_description_distante++;
            ReleaseSRWLockExclusive(&verrou_description_distante);
            c->accepte = envoyer_position(TUBE_ENTREE, c, point, touches, contenus, taille);
        }
        // Au-dessus d'un miroir, la description de la vraie cible arrive de l'autre poste
        rendre_objet_decrit(c);
        if (c->accepte && c->rang < PREMIERE_CIBLE_ECRAN)
            garder_objet_decrit(c, objet);
        free(contenus);
    }
    if (!c->accepte && !c->glisser_miroir)
        tracer("glisser sans contenu transportable entré dans la cible %u : refusé", c->rang);
    *effet = effet_propose(c, *effet, 0);
    POINT p = { point.x, point.y };
    aide_entree(fenetres[c->rang], objet, p, *effet);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cible_survol(IDropTarget *com, DWORD touches, POINTL point, DWORD *effet)
{
    Cible *c = (Cible *)com;
    if (c->accepte && (point.x != c->derniere.x || point.y != c->derniere.y ||
                       touches_glisser(touches) != c->derniere.touches))
        envoyer_position(TUBE_SURVOL, c, point, touches, NULL, 0);
    ecrire_description_distante(c, 0);
    *effet = effet_propose(c, *effet, 0);
    relire_image_vide(c, point, *effet);
    POINT p = { point.x, point.y };
    aide_survol(p, *effet);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cible_sortie(IDropTarget *com)
{
    Cible *c = (Cible *)com;
    oublier_image_vide();
    if (c->accepte) {
        tracer("sortie du glisser de la cible %u, effet de l'autre poste : %ld", c->rang,
               InterlockedCompareExchange(&effet_distant, 0, 0));
        envoyer_au_partage(TUBE_SORTIE, &c->rang, 4, NULL, 0);
    }
    rendre_objet_decrit(c);
    c->accepte = c->glisser_miroir = 0;
    aide_fin(NULL, point_survole, effet_survole);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cible_depot(IDropTarget *com, IDataObject *objet, DWORD touches,
                                            POINTL point, DWORD *effet)
{
    Cible *c = (Cible *)com;
    oublier_image_vide();
    *effet = effet_propose(c, *effet, 1);
    if (c->accepte)
        envoyer_position(TUBE_DEPOT, c, point, touches, NULL, 0);
    rendre_objet_decrit(c);
    c->accepte = c->glisser_miroir = 0;
    POINT p = { point.x, point.y };
    aide_fin(objet, p, *effet);
    image_aide_masquee = 0;
    return S_OK;
}

static IDropTargetVtbl TABLE_CIBLE = { cible_interface, cible_ajouter, cible_liberer, cible_entree, cible_survol,
                                       cible_sortie, cible_depot };

// --- Fenêtres de capture du glisser
// Un glisser d'un programme d'ici mené sur un écran virtuel, qui passe d'une fenêtre d'ici à une autre, n'entre dans
// aucune cible : son image rangée et le texte du dépôt resteraient inconnus. Sur ordre du partage, une fenêtre couvre
// un instant chaque écran virtuel, devant tout ; le glisser y entre au mouvement suivant et y laisse son objet, relu
// ensuite jusqu'à la fin du glisser. Personne ne voit ce détour : ces écrans ne sont montrés par personne.
// Tout se passe dans le fil principal, celui de l'objet reçu.

static HWND fenetres_capture[MAX_CAPTURES];
static int nb_fenetres_capture;
// Fenêtres posées, en attente de l'entrée du glisser
static int capture_en_attente;
static IDataObject *objet_capture;
static ULONGLONG instant_capture;
static int image_capture_envoyee, image_vide_envoyee;
static uint8_t description_envoyee[TAILLE_DESCRIPTION_CAPTURE];
static int description_connue;
static UINT_PTR minuterie_garde_capture, minuterie_lecture_capture;
#define ATTENTE_ENTREE_CAPTURE_MS 1000
#define PERIODE_LECTURE_CAPTURE_MS 30
#define ATTENTE_IMAGE_CAPTURE_MS 3000
// Image encore vide à ce délai, avec le cadre du système : elle part telle quelle, et l'autre poste dessine le cadre
// à son échelle. Avant les 500 ms au bout desquelles le partage capture l'image montrée ici (image_glisser_montree.c),
// dont le cadre est à l'échelle générale de ce poste.
#define ATTENTE_IMAGE_VIDE_MS 300
// Garde-fou, si le partage ne disait jamais la fin du glisser
#define DUREE_MAX_CAPTURE_MS 120000
// Postés à la première cible par le fil d'écoute. Poser : lParam, les rectangles (u32 nombre, puis 4 × i32 chacun),
// à libérer par free.
#define MESSAGE_CAPTURE_POSER (WM_APP + 2)
#define MESSAGE_CAPTURE_FIN (WM_APP + 3)
// Posté par l'entrée du glisser : les fenêtres de capture sont rangées hors de DragEnter
#define MESSAGE_CAPTURE_RANGER (WM_APP + 4)
// Posté à la réception de TUBE_BOUTON_RELACHE
#define MESSAGE_BOUTON_RELACHE (WM_APP + 6)
// Posté à la réception de TUBE_SUIVRE_IMAGE ; wParam : échelle où la source a rangé l'image
#define MESSAGE_SUIVRE_IMAGE (WM_APP + 7)
// Posté par le fil d'écoute pour TUBE_IMAGE_MIROIR : wParam, la longueur ; lParam, l'image (NULL sans image)
#define MESSAGE_IMAGE_MIROIR (WM_APP + 8)
// Posté par le fil d'écoute pour TUBE_IMAGE_MIROIR_ORIGINE : wParam, la longueur ; lParam, le contenu
#define MESSAGE_IMAGE_MIROIR_ORIGINE (WM_APP + 9)
// Posté par le fil d'écoute pour TUBE_MASQUER_IMAGE ; wParam : 1 masquer, 0 montrer
#define MESSAGE_MASQUER_IMAGE (WM_APP + 10)

static void ranger_captures(void)
{
    for (int i = 0; i < nb_fenetres_capture; i++)
        SetWindowPos(fenetres_capture[i], NULL, 0, 0, 0, 0,
                     SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// --- Image rangée remise à l'échelle de l'écran sous le curseur (regler_reechelle_image_glisser)
// Windows place l'image selon le décalage rangé, à l'échelle de l'écran de départ, mais la dessine à celle de l'écran
// sous le curseur : sur un écran d'une autre échelle, le curseur tombe loin dans l'image, ou en dehors. L'objet gardé
// reçoit alors l'image rangée d'origine, taille et décalage mis à l'échelle de cet écran, et la retrouve au retour.
// Avant, la place de la fenêtre de l'image est contrôlée : si Windows l'a déjà mise au décalage remis à l'échelle,
// il fait le travail lui-même, et rien n'est touché jusqu'à la fin du glisser.
// L'objet est gardé pour cela jusqu'au relâchement du bouton, au-delà du détour : un glisser revenu sur un écran
// d'ici y reste suivi, et un nouveau détour du même glisser retrouve l'image d'origine, pas celle déjà remise à
// l'échelle. Une cible ne relit l'image qu'à l'entrée du glisser : après chaque changement, une fenêtre de relance,
// presque transparente, se pose un instant sous le curseur ; le glisser la quitte quand elle s'efface et rentre de
// nouveau dans la cible survolée (le bureau ne change jamais de cible sinon).

// Échelle où la source a rangé l'image, 0 sans remise à l'échelle, demandée pour le prochain glisser ; échelle de
// l'image dans l'objet
static uint32_t ppp_rangee_capture, ppp_image_capture, ppp_rangee_demandee;
// Objet dont l'image est suivie, gardé jusqu'au relâchement ; sa minuterie ; son image rangée d'origine et ses options
static IDataObject *objet_reechelle;
static UINT_PTR minuterie_reechelle;
static ULONGLONG instant_reechelle;
static uint8_t *bits_origine;
static SIZE_T taille_origine;
static uint32_t options_origine;
// Image d'origine vide : la source la remplira peut-être plus tard, ou jamais (Windows ne montre alors que le cadre)
static int origine_vide;
// Pour le journal : remises à l'échelle de ce suivi ; fenêtre de l'image introuvable déjà notée
static int remises_suivi, fenetre_image_tracee;
// Écran déjà examiné sans rien à faire, avec l'échelle de l'image d'alors ; mesures qui disent Windows déjà juste ;
// Windows juste pour ce glisser
static HMONITOR ecran_examine;
static uint32_t ppp_image_examinee;
static int mesures_windows_juste, windows_juste;
// Écart en points en dessous duquel la remise à l'échelle ne se voit pas
#define ECART_NEGLIGEABLE 8
// Mesures successives qui doivent dire Windows juste : une mesure prise pendant un geste vif peut se tromper
#define MESURES_WINDOWS_JUSTE 2

// Glisser dont l'image est suivie : l'objet porte peut-être une image remise à l'échelle d'un autre écran, c'est donc
// l'image d'origine qui part pour le glisser miroir. À l'entrée (TUBE_IMAGE), même vide : le cadre du système garde
// ainsi la taille voulue par la source. Remplie ensuite (TUBE_IMAGE_REMPLIE) : seulement si elle n'est plus vide.
static int envoyer_origine_suivie(const Cible *c, uint8_t type)
{
    if (!objet_reechelle || !bits_origine || (origine_vide && type != TUBE_IMAGE))
        return 0;
    uint32_t entete[2] = { (uint32_t)c->rang, options_origine };
    if (taille_origine > MAX_MESSAGE_TUBE_CIBLES - sizeof entete)
        return 0;
    envoyer_au_partage(type, entete, sizeof entete, bits_origine, (uint32_t)taille_origine);
    tracer("cible %u : image rangée d'origine de ce glisser envoyée (%s)", c->rang,
           type == TUBE_IMAGE ? origine_vide ? "entrée, encore vide" : "entrée" : "remplie");
    return 1;
}

// Fenêtre de relance de la cible survolée, et sa minuterie de garde
static HWND fenetre_relance;
static UINT_PTR minuterie_relance;
static ULONGLONG instant_relance;
#define GARDE_RELANCE_MS 300
// Posté par l'entrée du glisser dans la fenêtre de relance
#define MESSAGE_RELANCE_ENTREE (WM_APP + 5)

static void effacer_relance(void)
{
    if (minuterie_relance)
        KillTimer(NULL, minuterie_relance);
    minuterie_relance = 0;
    if (fenetre_relance)
        SetWindowPos(fenetre_relance, NULL, 0, 0, 0, 0,
                     SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

#define PERIODE_RELANCE_MS 15

static void centrer_relance(void)
{
    POINT p;
    if (GetCursorPos(&p))
        SetWindowPos(fenetre_relance, HWND_TOPMOST, p.x - 16, p.y - 16, 32, 32, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// Un curseur rapide laisserait la fenêtre derrière lui : elle le suit jusqu'à l'entrée du glisser ou la fin de la garde
static VOID CALLBACK garder_relance(HWND f, UINT message, UINT_PTR minuterie, DWORD instant)
{
    (void)f, (void)message, (void)minuterie, (void)instant;
    if (GetTickCount64() - instant_relance < GARDE_RELANCE_MS) {
        centrer_relance();
        return;
    }
    effacer_relance();
    tracer("image du glisser : pas d'entrée dans la fenêtre de relance au bout de %d ms", GARDE_RELANCE_MS);
}

static void poser_relance(void)
{
    if (!fenetre_relance)
        return;
    centrer_relance();
    instant_relance = GetTickCount64();
    if (minuterie_relance)
        KillTimer(NULL, minuterie_relance);
    minuterie_relance = SetTimer(NULL, 0, PERIODE_RELANCE_MS, garder_relance);
}

static HRESULT STDMETHODCALLTYPE relance_entree(IDropTarget *com, IDataObject *objet, DWORD touches, POINTL point,
                                               DWORD *effet)
{
    (void)com, (void)objet, (void)touches, (void)point;
    *effet = DROPEFFECT_NONE;
    PostMessageW(fenetres[0], MESSAGE_RELANCE_ENTREE, 0, 0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE relance_survol(IDropTarget *com, DWORD touches, POINTL point, DWORD *effet)
{
    (void)com, (void)touches, (void)point;
    *effet = DROPEFFECT_NONE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE relance_sortie(IDropTarget *com)
{
    (void)com;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE relance_depot(IDropTarget *com, IDataObject *objet, DWORD touches, POINTL point,
                                              DWORD *effet)
{
    (void)com, (void)objet, (void)touches, (void)point;
    *effet = DROPEFFECT_NONE;
    effacer_relance();
    tracer("image du glisser : relâché sur la fenêtre de relance, rien n'est déposé");
    return S_OK;
}

static IDropTargetVtbl TABLE_RELANCE = { cible_interface, cible_ajouter, cible_liberer, relance_entree,
                                         relance_survol, relance_sortie, relance_depot };
static IDropTarget cible_relance = { &TABLE_RELANCE };

static void oublier_reechelle(void)
{
    if (minuterie_reechelle)
        KillTimer(NULL, minuterie_reechelle);
    minuterie_reechelle = 0;
    if (objet_reechelle)
        IDataObject_Release(objet_reechelle);
    objet_reechelle = NULL;
    effacer_relance();
    free(bits_origine);
    bits_origine = NULL;
    taille_origine = 0;
    origine_vide = 0;
    ppp_image_capture = ppp_rangee_capture;
    ecran_examine = NULL;
    mesures_windows_juste = windows_juste = 0;
}

// Fenêtre de l'image de ce glisser, que l'objet désigne (format « DragWindow ») ; NULL si inconnue ou cachée. Près
// du bord d'un écran, elle peut déborder surtout sur l'écran voisin : elle n'est pas cherchée par écran.
static HWND fenetre_image_glisser(void)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"DragWindow"), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    HWND image = NULL;
    if (IDataObject_GetData(objet_reechelle, &format, &support) != S_OK)
        return NULL;
    const uint32_t *poignee =
        support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= 4 ? GlobalLock(support.hGlobal) : NULL;
    if (poignee) {
        image = (HWND)(ULONG_PTR)*poignee;
        GlobalUnlock(support.hGlobal);
    }
    ReleaseStgMedium(&support);
    return image && IsWindow(image) && IsWindowVisible(image) ? image : NULL;
}

// Avec bug (1) ou Windows juste (0) d'après la place de la fenêtre de l'image sous le curseur, -1 sans mesure possible
static int windows_place_mal(POINT curseur, POINT decalage, POINT decalage_vise)
{
    HWND image = fenetre_image_glisser();
    RECT r;
    if (!image || !GetWindowRect(image, &r))
        return -1;
    long dx = r.left - curseur.x, dy = r.top - curseur.y;
    long ecart_bug = labs(dx + decalage.x) + labs(dy + decalage.y);
    long ecart_juste = labs(dx + decalage_vise.x) + labs(dy + decalage_vise.y);
    return ecart_juste < ecart_bug ? 0 : 1;
}

static void reechelonner_capture(void)
{
    if (!ppp_rangee_capture || !bits_origine || !objet_reechelle || windows_juste)
        return;
    POINT curseur;
    UINT ppp = 0, inutile;
    if (!GetCursorPos(&curseur))
        return;
    HMONITOR ecran = MonitorFromPoint(curseur, MONITOR_DEFAULTTONEAREST);
    if ((ecran == ecran_examine && ppp_image_capture == ppp_image_examinee) ||
        FAILED(GetDpiForMonitor(ecran, MDT_EFFECTIVE_DPI, &ppp, &inutile)) || ppp == ppp_image_capture)
        return;
    int32_t entete[4];
    memcpy(entete, bits_origine, sizeof entete);
    int l0 = entete[0], h0 = entete[1];
    POINT decalage = { (LONG)((int64_t)entete[2] * ppp_image_capture / ppp_rangee_capture),
                       (LONG)((int64_t)entete[3] * ppp_image_capture / ppp_rangee_capture) };
    POINT vise = { (LONG)((int64_t)entete[2] * ppp / ppp_rangee_capture),
                   (LONG)((int64_t)entete[3] * ppp / ppp_rangee_capture) };
    if (labs(vise.x - decalage.x) + labs(vise.y - decalage.y) < ECART_NEGLIGEABLE) {
        ecran_examine = ecran, ppp_image_examinee = ppp_image_capture;
        return;
    }
    // Retour à l'échelle de départ : l'image d'origine, sans contrôle. Ailleurs, contrôle de la place.
    if (ppp != ppp_rangee_capture) {
        int mal = windows_place_mal(curseur, decalage, vise);
        if (mal < 0) {
            if (!fenetre_image_tracee)
                tracer("image du glisser : fenêtre de l'image introuvable ou cachée, écran à %u ppp", ppp);
            fenetre_image_tracee = 1;
            return;
        }
        if (!mal) {
            if (++mesures_windows_juste < MESURES_WINDOWS_JUSTE)
                return;
            windows_juste = 1;
            tracer("image du glisser : Windows la place déjà à l'échelle de l'écran à %u ppp, laissée telle quelle",
                   ppp);
            return;
        }
        mesures_windows_juste = 0;
    }
    int l = (int)(((int64_t)l0 * ppp + ppp_rangee_capture / 2) / ppp_rangee_capture);
    int h = (int)(((int64_t)h0 * ppp + ppp_rangee_capture / 2) / ppp_rangee_capture);
    if (l <= 0 || h <= 0 || l > COTE_MAX_IMAGE_GLISSER || h > COTE_MAX_IMAGE_GLISSER)
        return;
    // Lignes de bas en haut, comme dans l'image rangée
    BITMAPINFO info = { .bmiHeader = { sizeof(BITMAPINFOHEADER), l, h, 1, 32, BI_RGB } };
    uint8_t *points = NULL;
    HBITMAP image = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&points, NULL, 0);
    uint8_t *opaques = malloc((size_t)l0 * h0 * 4);
    if (!image || !opaques) {
        if (image)
            DeleteObject(image);
        free(opaques);
        return;
    }
    // Points rangés multipliés par 191/255 : l'aide de Windows le refait
    for (size_t i = 0; i < (size_t)l0 * h0 * 4; i++) {
        uint32_t v = ((uint32_t)bits_origine[24 + i] * 255 + 95) / 191;
        opaques[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    redimensionner_points(opaques, l0, h0, points, l, h);
    free(opaques);
    IDragSourceHelper *aide = NULL;
    HRESULT resultat =
        CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER, &IID_IDragSourceHelper, (void **)&aide);
    if (SUCCEEDED(resultat)) {
        IDragSourceHelper2 *aide2 = NULL;
        if (SUCCEEDED(IDragSourceHelper_QueryInterface(aide, &IID_IDragSourceHelper2, (void **)&aide2))) {
            IDragSourceHelper2_SetFlags(aide2, DSH_ALLOWDROPDESCRIPTIONTEXT);
            IDragSourceHelper2_Release(aide2);
        }
        SHDRAGIMAGE donnee = { { l, h }, vise, image, CLR_NONE };
        resultat = IDragSourceHelper_InitializeFromBitmap(aide, &donnee, objet_reechelle);
        IDragSourceHelper_Release(aide);
    }
    if (FAILED(resultat)) {
        DeleteObject(image);
        ecran_examine = ecran, ppp_image_examinee = ppp_image_capture;
        tracer("image du glisser : remise à l'échelle de l'écran à %u ppp refusée (0x%08lx)", ppp,
               (unsigned long)resultat);
        return;
    }
    marquer_image_cadre(objet_reechelle, (uint8_t)options_origine);
    remises_suivi++;
    poser_relance();
    ppp_image_capture = ppp;
    ecran_examine = NULL;
    tracer("image du glisser : remise à l'échelle de l'écran à %u ppp, %dx%d, décalage (%ld,%ld)", ppp, l, h, vise.x,
           vise.y);
}

static void finir_suivi_image(const char *raison)
{
    if (!objet_reechelle)
        return;
    tracer("image du glisser : suivi fini au bout de %llu ms (%s), %d remise(s) à l'échelle",
           GetTickCount64() - instant_reechelle, raison, remises_suivi);
    oublier_reechelle();
}

// Suivi de l'image jusqu'au relâchement du bouton, que le partage annonce (TUBE_BOUTON_RELACHE)
static VOID CALLBACK suivre_reechelle(HWND f, UINT message, UINT_PTR minuterie, DWORD instant)
{
    (void)f, (void)message, (void)minuterie, (void)instant;
    ULONGLONG ecoule = GetTickCount64() - instant_reechelle;
    if (ecoule > DUREE_MAX_CAPTURE_MS) {
        finir_suivi_image("délai");
        return;
    }
    reechelonner_capture();
}

// L'image rangée de l'objet, même vide, à suivre ; ses points d'origine sont copiés
static void suivre_image(IDataObject *objet, const uint8_t *bits, SIZE_T taille, uint32_t options, int vide)
{
    origine_vide = vide;
    remises_suivi = 0;
    fenetre_image_tracee = 0;
    int32_t entete[2];
    memcpy(entete, bits, sizeof entete);
    if (!ppp_rangee_capture || entete[0] <= 0 || entete[1] <= 0 ||
        taille != 24 + (SIZE_T)entete[0] * entete[1] * 4 || (bits_origine = malloc(taille)) == NULL) {
        tracer("image du glisser : pas suivie (échelle de départ %u, %dx%d)", ppp_rangee_capture, entete[0],
               entete[1]);
        return;
    }
    memcpy(bits_origine, bits, taille);
    taille_origine = taille;
    options_origine = options;
    objet_reechelle = objet;
    IDataObject_AddRef(objet_reechelle);
    instant_reechelle = GetTickCount64();
    minuterie_reechelle = SetTimer(NULL, 0, PERIODE_LECTURE_CAPTURE_MS, suivre_reechelle);
}

// Réponse du partage à l'entrée d'un glisser dans une cible d'écran virtuel : son image est suivie dès maintenant,
// sauf si un détour du même glisser la suit déjà
static void suivre_image_entree(uint32_t ppp_rangee)
{
    IDataObject *objet = objet_entree_ecran;
    objet_entree_ecran = NULL;
    if (!objet)
        return;
    if (!objet_reechelle) {
        FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"DragImageBits"), NULL, DVASPECT_CONTENT, -1,
                             TYMED_HGLOBAL };
        STGMEDIUM support;
        if (IDataObject_GetData(objet, &format, &support) == S_OK) {
            const uint8_t *bits = support.tymed == TYMED_HGLOBAL ? GlobalLock(support.hGlobal) : NULL;
            SIZE_T taille = bits ? GlobalSize(support.hGlobal) : 0;
            long visibles = 0;
            for (SIZE_T i = 24 + 3; i < taille; i += 4)
                visibles += bits[i] != 0;
            if (bits && taille >= 24) {
                ppp_rangee_capture = ppp_image_capture = ppp_rangee;
                suivre_image(objet, bits, taille, options_image(objet), visibles == 0);
                if (bits_origine)
                    tracer("image du glisser : suivie dès l'entrée dans une cible d'écran virtuel (rangée à %u ppp)",
                           ppp_rangee);
            }
            if (bits)
                GlobalUnlock(support.hGlobal);
            ReleaseStgMedium(&support);
        }
    }
    IDataObject_Release(objet);
}

static void rendre_objet_capture(void)
{
    if (minuterie_lecture_capture)
        KillTimer(NULL, minuterie_lecture_capture);
    minuterie_lecture_capture = 0;
    if (objet_capture)
        IDataObject_Release(objet_capture);
    objet_capture = NULL;
}

static VOID CALLBACK garder_capture(HWND f, UINT message, UINT_PTR minuterie, DWORD instant)
{
    (void)f, (void)message, (void)instant;
    KillTimer(NULL, minuterie);
    minuterie_garde_capture = 0;
    if (!capture_en_attente)
        return;
    capture_en_attente = 0;
    ranger_captures();
    tracer("fenêtre de capture : pas d'entrée du glisser au bout de %d ms, rangée", ATTENTE_ENTREE_CAPTURE_MS);
    envoyer_au_partage(TUBE_CAPTURE_ECHEC, NULL, 0, NULL, 0);
}

// Description du dépôt de l'objet gardé, au format de TUBE_CAPTURE_DESCRIPTION ; genre -1 sans description lisible
static void lire_description_capture(uint8_t description[TAILLE_DESCRIPTION_CAPTURE])
{
    DROPDESCRIPTION d = { DROPIMAGE_INVALID };
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_DROPDESCRIPTION), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    if (IDataObject_GetData(objet_capture, &format, &support) == S_OK) {
        const DROPDESCRIPTION *p =
            support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= sizeof d ? GlobalLock(support.hGlobal)
                                                                                     : NULL;
        if (p) {
            d = *p;
            GlobalUnlock(support.hGlobal);
        }
        ReleaseStgMedium(&support);
    }
    int32_t genre = (int32_t)d.type;
    d.szMessage[MAX_PATH - 1] = d.szInsert[MAX_PATH - 1] = 0;
    memcpy(description, &genre, 4);
    memcpy(description + 4, d.szMessage, sizeof d.szMessage);
    memcpy(description + 4 + sizeof d.szMessage, d.szInsert, sizeof d.szInsert);
}

// L'image rangée, envoyée une fois dessinée : juste après l'entrée, elle peut avoir sa taille sans aucun point visible
static void lire_image_capture(void)
{
    // Nouveau détour d'un glisser déjà suivi : l'image de l'objet est peut-être remise à l'échelle, l'origine part.
    // Le glisser se reconnaît au suivi encore en cours (bouton tenu depuis), pas à l'adresse de l'objet : chaque
    // entrée dans une cible peut en donner un nouveau représentant.
    if (objet_reechelle && bits_origine && !origine_vide) {
        uint32_t options = options_origine;
        if (taille_origine <= MAX_MESSAGE_TUBE_CIBLES - sizeof options)
            envoyer_au_partage(TUBE_CAPTURE_IMAGE, &options, sizeof options, bits_origine,
                               (uint32_t)taille_origine);
        image_capture_envoyee = 1;
        tracer("fenêtre de capture : image rangée d'origine de ce glisser reprise");
        return;
    }
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"DragImageBits"), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    if (IDataObject_GetData(objet_capture, &format, &support) != S_OK)
        return;
    const uint8_t *bits = support.tymed == TYMED_HGLOBAL ? GlobalLock(support.hGlobal) : NULL;
    SIZE_T taille = bits ? GlobalSize(support.hGlobal) : 0;
    long visibles = 0;
    for (SIZE_T i = 24 + 3; i < taille; i += 4)
        visibles += bits[i] != 0;
    uint32_t options = bits ? options_image(objet_capture) : 0;
    if (visibles && taille <= MAX_MESSAGE_TUBE_CIBLES - sizeof options) {
        envoyer_au_partage(TUBE_CAPTURE_IMAGE, &options, sizeof options, bits, (uint32_t)taille);
        image_capture_envoyee = 1;
        oublier_reechelle();
        ppp_rangee_capture = ppp_image_capture = ppp_rangee_demandee;
        suivre_image(objet_capture, bits, taille, options, 0);
        tracer("fenêtre de capture : image rangée dessinée %llu ms après l'entrée (%ld points visibles)",
               GetTickCount64() - instant_capture, visibles);
    }
    else if (bits && !visibles && !bits_origine) {
        // Encore vide : suivie quand même, sinon Windows place son cadre à l'échelle de l'écran de départ. Une image
        // remise à l'échelle reste vide ; une image visible lue ensuite vient donc de la source et devient l'origine.
        ppp_rangee_capture = ppp_image_capture = ppp_rangee_demandee;
        suivre_image(objet_capture, bits, taille, options, 1);
        if (bits_origine)
            tracer("fenêtre de capture : image rangée encore vide %llu ms après l'entrée, suivie",
                   GetTickCount64() - instant_capture);
    }
    // Lecture poursuivie ensuite : une image remplie plus tard part encore
    if (bits && !visibles && (options & IMAGE_GLISSER_CADRE) && !image_vide_envoyee &&
        GetTickCount64() - instant_capture >= ATTENTE_IMAGE_VIDE_MS &&
        taille <= MAX_MESSAGE_TUBE_CIBLES - sizeof options) {
        // Image suivie : celle de l'objet est peut-être déjà remise à l'échelle d'un autre écran, l'origine part
        const uint8_t *envoi = objet_reechelle && bits_origine ? bits_origine : bits;
        SIZE_T taille_envoi = envoi == bits ? taille : taille_origine;
        if (taille_envoi <= MAX_MESSAGE_TUBE_CIBLES - sizeof options)
            envoyer_au_partage(TUBE_CAPTURE_IMAGE, &options, sizeof options, envoi,
                               (uint32_t)taille_envoi);
        image_vide_envoyee = 1;
        tracer("fenêtre de capture : image rangée toujours vide %llu ms après l'entrée, envoyée avec le cadre du "
               "système", GetTickCount64() - instant_capture);
    }
    if (bits)
        GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
}

static VOID CALLBACK lire_capture(HWND f, UINT message, UINT_PTR minuterie, DWORD instant)
{
    (void)f, (void)message, (void)minuterie, (void)instant;
    if (!objet_capture)
        return;
    ULONGLONG ecoule = GetTickCount64() - instant_capture;
    if (ecoule > DUREE_MAX_CAPTURE_MS) {
        tracer("fenêtre de capture : objet rendu au bout de %d s sans fin du glisser", DUREE_MAX_CAPTURE_MS / 1000);
        rendre_objet_capture();
        return;
    }
    // La description d'abord : la cible survolée peut la changer vite
    uint8_t description[TAILLE_DESCRIPTION_CAPTURE];
    lire_description_capture(description);
    if (!description_connue || memcmp(description, description_envoyee, sizeof description)) {
        memcpy(description_envoyee, description, sizeof description);
        description_connue = 1;
        envoyer_au_partage(TUBE_CAPTURE_DESCRIPTION, description, sizeof description, NULL, 0);
    }
    if (!image_capture_envoyee && ecoule < ATTENTE_IMAGE_CAPTURE_MS)
        lire_image_capture();
}

static void poser_captures(const uint8_t *rectangles, uint32_t ppp_rangee)
{
    uint32_t n;
    memcpy(&n, rectangles, 4);
    rendre_objet_capture();
    ppp_rangee_demandee = ppp_rangee;
    for (uint32_t i = 0; i < n && (int)i < nb_fenetres_capture; i++) {
        int32_t r[4];
        memcpy(r, rectangles + 4 + i * 16, sizeof r);
        SetWindowPos(fenetres_capture[i], HWND_TOPMOST, r[0], r[1], r[2] - r[0], r[3] - r[1],
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    capture_en_attente = 1;
    if (minuterie_garde_capture)
        KillTimer(NULL, minuterie_garde_capture);
    minuterie_garde_capture = SetTimer(NULL, 0, ATTENTE_ENTREE_CAPTURE_MS, garder_capture);
}

static HRESULT STDMETHODCALLTYPE capture_entree(IDropTarget *com, IDataObject *objet, DWORD touches, POINTL point,
                                               DWORD *effet)
{
    (void)com, (void)touches;
    *effet = DROPEFFECT_NONE;
    FORMATETC numero_glisser = { (CLIPFORMAT)RegisterClipboardFormatW(FORMAT_NUMERO_GLISSER), NULL, DVASPECT_CONTENT,
                                 -1, TYMED_HGLOBAL };
    // Rien n'est lu ici : la source attend la fin de DragEnter, et un appel vers elle figerait la boucle du glisser
    if (!capture_en_attente || IDataObject_QueryGetData(objet, &numero_glisser) == S_OK)
        return S_OK;
    capture_en_attente = 0;
    if (minuterie_garde_capture)
        KillTimer(NULL, minuterie_garde_capture);
    minuterie_garde_capture = 0;
    objet_capture = objet;
    IDataObject_AddRef(objet);
    instant_capture = GetTickCount64();
    image_capture_envoyee = image_vide_envoyee = description_connue = 0;
    PostMessageW(fenetres[0], MESSAGE_CAPTURE_RANGER, 0, 0);
    envoyer_au_partage(TUBE_CAPTURE_ENTREE, NULL, 0, NULL, 0);
    tracer("fenêtre de capture : glisser entré en (%ld,%ld), objet gardé", point.x, point.y);
    minuterie_lecture_capture = SetTimer(NULL, 0, PERIODE_LECTURE_CAPTURE_MS, lire_capture);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE capture_survol(IDropTarget *com, DWORD touches, POINTL point, DWORD *effet)
{
    (void)com, (void)touches, (void)point;
    *effet = DROPEFFECT_NONE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE capture_sortie(IDropTarget *com)
{
    (void)com;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE capture_depot(IDropTarget *com, IDataObject *objet, DWORD touches, POINTL point,
                                              DWORD *effet)
{
    (void)com, (void)objet, (void)touches, (void)point;
    *effet = DROPEFFECT_NONE;
    tracer("fenêtre de capture : glisser relâché sur elle, rien n'est déposé");
    return S_OK;
}

static IDropTargetVtbl TABLE_CAPTURE = { cible_interface, cible_ajouter, cible_liberer, capture_entree,
                                         capture_survol, capture_sortie, capture_depot };
static IDropTarget cible_capture = { &TABLE_CAPTURE };

// --- Image du glisser miroir remplacée sur demande du partage (TUBE_IMAGE_MIROIR)
// L'image rangée d'origine (« DragImageBits ») et ses options sont gardées à la première remise, pour être rendues
static uint8_t *image_miroir_origine;
static SIZE_T taille_image_miroir_origine;
static uint32_t options_image_miroir_origine;
static int image_miroir_remplacee;

// Écrit « UsingDefaultDragImage » : 0 retire le fond blanc et le cadre que l'aide de Windows mettrait autour
static void ecrire_option_cadre(IDataObject *objet, DWORD avec_cadre)
{
    ecrire_mot(objet, L"UsingDefaultDragImage", avec_cadre);
}

// Range dans l'objet une image (points multipliés par l'opacité et par 191/255, comme l'aide les montre), puis relance
// la cible survolée pour qu'elle la relise. Lignes de bas en haut si de_bas_en_haut.
static HRESULT ranger_image_miroir(int largeur, int hauteur, int x, int y, const uint8_t *points, int de_bas_en_haut,
                                   uint32_t options)
{
    if (largeur <= 0 || hauteur <= 0 || largeur > COTE_MAX_IMAGE_GLISSER || hauteur > COTE_MAX_IMAGE_GLISSER)
        return E_INVALIDARG;
    BITMAPINFO info = { .bmiHeader = { sizeof(BITMAPINFOHEADER), largeur, de_bas_en_haut ? hauteur : -hauteur, 1, 32,
                                       BI_RGB } };
    uint8_t *cible = NULL;
    HBITMAP image = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&cible, NULL, 0);
    if (!image)
        return E_OUTOFMEMORY;
    // L'aide refait la multiplication par 191/255
    for (size_t i = 0; i < (size_t)largeur * hauteur * 4; i++) {
        uint32_t v = ((uint32_t)points[i] * 255 + 95) / 191;
        cible[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    IDragSourceHelper *aide = NULL;
    HRESULT resultat =
        CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER, &IID_IDragSourceHelper, (void **)&aide);
    if (SUCCEEDED(resultat)) {
        IDragSourceHelper2 *aide2 = NULL;
        if (SUCCEEDED(IDragSourceHelper_QueryInterface(aide, &IID_IDragSourceHelper2, (void **)&aide2))) {
            IDragSourceHelper2_SetFlags(aide2, DSH_ALLOWDROPDESCRIPTIONTEXT);
            IDragSourceHelper2_Release(aide2);
        }
        SHDRAGIMAGE donnee = { { largeur, hauteur }, { x, y }, image, CLR_NONE };
        resultat = IDragSourceHelper_InitializeFromBitmap(aide, &donnee, objet_glisser_miroir);
        IDragSourceHelper_Release(aide);
    }
    // L'aide garde l'image si elle l'accepte
    if (FAILED(resultat)) {
        DeleteObject(image);
        return resultat;
    }
    ecrire_option_cadre(objet_glisser_miroir, (options & IMAGE_GLISSER_CADRE) != 0);
    poser_relance();
    return S_OK;
}

// Garde l'image rangée de l'objet avant de la remplacer ; 0 si elle est illisible
static int garder_image_miroir_origine(void)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(L"DragImageBits"), NULL, DVASPECT_CONTENT, -1,
                         TYMED_HGLOBAL };
    STGMEDIUM support;
    if (IDataObject_GetData(objet_glisser_miroir, &format, &support) != S_OK)
        return 0;
    const uint8_t *bits = support.tymed == TYMED_HGLOBAL ? GlobalLock(support.hGlobal) : NULL;
    SIZE_T taille = bits ? GlobalSize(support.hGlobal) : 0;
    int32_t entete[2] = { 0, 0 };
    if (taille >= 24)
        memcpy(entete, bits, sizeof entete);
    int juste = entete[0] > 0 && entete[1] > 0 && taille >= 24 + (SIZE_T)entete[0] * entete[1] * 4;
    free(image_miroir_origine);
    image_miroir_origine = juste ? malloc(taille) : NULL;
    if (image_miroir_origine) {
        memcpy(image_miroir_origine, bits, taille);
        taille_image_miroir_origine = taille;
    }
    if (bits)
        GlobalUnlock(support.hGlobal);
    ReleaseStgMedium(&support);
    options_image_miroir_origine = options_image(objet_glisser_miroir);
    return image_miroir_origine != NULL;
}

// Contenu de TUBE_IMAGE_MIROIR, NULL pour rendre l'image d'origine. Le glisser miroir n'est pas forcément au-dessus
// d'une cible d'ici : au-dessus du bureau, c'est l'Explorateur qui relit l'image, après la relance.
static void remplacer_image_miroir(const uint8_t *contenu, uint32_t longueur)
{
    if (!objet_glisser_miroir)
        return;
    if (!contenu) {
        if (image_miroir_remplacee && image_miroir_origine) {
            int32_t entete[4];
            memcpy(entete, image_miroir_origine, sizeof entete);
            HRESULT r = ranger_image_miroir(entete[0], entete[1], entete[2], entete[3], image_miroir_origine + 24, 1,
                                            options_image_miroir_origine);
            tracer("image du glisser miroir : image d'origine rendue (0x%08lx)", (unsigned long)r);
        }
        image_miroir_remplacee = 0;
        free(image_miroir_origine);
        image_miroir_origine = NULL;
        return;
    }
    int32_t entete[4];
    memcpy(entete, contenu, sizeof entete);
    if (entete[0] <= 0 || entete[1] <= 0 || longueur != 16 + (uint64_t)entete[0] * entete[1] * 4)
        return;
    if (!image_miroir_remplacee && !garder_image_miroir_origine())
        tracer("image du glisser miroir : image d'origine illisible, elle ne pourra pas être rendue");
    HRESULT r = ranger_image_miroir(entete[0], entete[1], entete[2], entete[3], contenu + 16, 0, 0);
    if (SUCCEEDED(r) && !image_miroir_remplacee)
        tracer("image du glisser miroir : remplacée (%dx%d)", entete[0], entete[1]);
    else if (FAILED(r))
        tracer("image du glisser miroir : remplacement refusé (0x%08lx)", (unsigned long)r);
    image_miroir_remplacee |= SUCCEEDED(r);
}

// Nouvelle image d'origine (contenu de TUBE_IMAGE_MIROIR_ORIGINE), en attente de l'objet du glisser miroir tant
// qu'il n'est entré dans aucune cible
static uint8_t *origine_miroir_attente;
static uint32_t longueur_origine_attente;

static void appliquer_origine_miroir(void)
{
    uint8_t *contenu = origine_miroir_attente;
    uint32_t longueur = longueur_origine_attente;
    if (!contenu || !objet_glisser_miroir)
        return;
    origine_miroir_attente = NULL;
    int32_t entete[4];
    uint32_t options;
    memcpy(entete, contenu, sizeof entete);
    memcpy(&options, contenu + 16, sizeof options);
    int l = entete[0], h = entete[1];
    if (l <= 0 || h <= 0 || l > COTE_MAX_IMAGE_GLISSER || h > COTE_MAX_IMAGE_GLISSER ||
        longueur != 20 + (uint64_t)l * h * 4) {
        free(contenu);
        return;
    }
    const uint8_t *points = contenu + 20;
    if (image_miroir_remplacee) {
        // Gardée au format de « DragImageBits » (lignes de bas en haut), pour être rendue à la place de l'ancienne
        size_t ligne = (size_t)l * 4, taille = 24 + ligne * h;
        uint8_t *bits = calloc(1, taille);
        if (bits) {
            memcpy(bits, entete, sizeof entete);
            for (int y = 0; y < h; y++)
                memcpy(bits + 24 + ligne * (h - 1 - y), points + ligne * y, ligne);
            free(image_miroir_origine);
            image_miroir_origine = bits;
            taille_image_miroir_origine = taille;
            options_image_miroir_origine = options;
            tracer("image du glisser miroir : image d'origine remplie par la source, gardée pour être rendue (%dx%d)",
                   l, h);
        }
    } else {
        HRESULT r = ranger_image_miroir(l, h, entete[2], entete[3], points, 0, options);
        tracer("image du glisser miroir : image d'origine remplie par la source, rangée (%dx%d, 0x%08lx)", l, h,
               (unsigned long)r);
    }
    free(contenu);
}

static void changer_origine_miroir(uint8_t *contenu, uint32_t longueur)
{
    free(origine_miroir_attente);
    origine_miroir_attente = contenu;
    longueur_origine_attente = longueur;
    // Sans l'objet : le partage l'a déjà rangée dans l'objet, la cible survolée (bureau, fenêtre d'ici) la relit
    if (!objet_glisser_miroir) {
        tracer("image du glisser miroir : image d'origine remplie par la source, cible survolée relancée");
        poser_relance();
    }
    appliquer_origine_miroir();
}

// Fin du glisser miroir : l'objet n'est plus tenu ici (le partage attend qu'il ne le soit plus nulle part)
static void oublier_glisser_miroir(void)
{
    if (origine_miroir_attente)
        tracer("image du glisser miroir : image d'origine remplie jamais rangée, objet entré dans aucune cible");
    free(origine_miroir_attente);
    origine_miroir_attente = NULL;
    image_miroir_remplacee = 0;
    free(image_miroir_origine);
    image_miroir_origine = NULL;
    if (objet_glisser_miroir)
        IDataObject_Release(objet_glisser_miroir);
    objet_glisser_miroir = NULL;
}

static LRESULT CALLBACK procedure_cible(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    // L'appui atteint la cible, qui ne s'active pas : c'est le partage qui active le miroir derrière elle
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (message == WM_SETCURSOR) {
        SetCursor(curseur_miroirs ? curseur_miroirs : LoadCursorW(NULL, IDC_ARROW));
        return TRUE;
    }
    if (message == MESSAGE_CURSEUR) {
        HCURSOR ancien = curseur_miroirs;
        curseur_miroirs = (HCURSOR)wparam;
        // Windows ne redemande le curseur qu'au prochain mouvement : si la souris est déjà sur une cible, on l'applique.
        // Sauf pendant un glisser dont l'image de l'autre poste dessine l'effet : la source y garde la flèche.
        POINT position;
        HWND dessous = !(image_aide_masquee && fenetre_survolee) && GetCursorPos(&position) ? WindowFromPoint(position)
                                                                                         : NULL;
        for (int i = 0; dessous && i < MAX_CIBLES; i++) {
            if (fenetres[i] == dessous) {
                SetCursor(curseur_miroirs);
                break;
            }
        }
        if (ancien)
            DestroyCursor(ancien);
        return 0;
    }
    if (message == MESSAGE_CAPTURE_POSER) {
        poser_captures((const uint8_t *)lparam, (uint32_t)wparam);
        free((void *)lparam);
        return 0;
    }
    if (message == MESSAGE_CAPTURE_RANGER) {
        ranger_captures();
        return 0;
    }
    if (message == MESSAGE_RELANCE_ENTREE) {
        effacer_relance();
        tracer("image du glisser : cible survolée relancée en %llu ms", GetTickCount64() - instant_relance);
        return 0;
    }
    if (message == MESSAGE_CAPTURE_FIN) {
        capture_en_attente = 0;
        ranger_captures();
        if (objet_capture)
            tracer("fenêtre de capture : fin du glisser, objet rendu");
        rendre_objet_capture();
        return 0;
    }
    if (message == MESSAGE_BOUTON_RELACHE) {
        finir_suivi_image("bouton gauche relâché");
        return 0;
    }
    if (message == MESSAGE_SUIVRE_IMAGE) {
        suivre_image_entree((uint32_t)wparam);
        return 0;
    }
    if (message == MESSAGE_IMAGE_MIROIR) {
        if (wparam == 1)
            oublier_glisser_miroir();
        else
            remplacer_image_miroir((const uint8_t *)lparam, (uint32_t)wparam);
        free((void *)lparam);
        return 0;
    }
    if (message == MESSAGE_IMAGE_MIROIR_ORIGINE) {
        changer_origine_miroir((uint8_t *)lparam, (uint32_t)wparam);
        return 0;
    }
    if (message == MESSAGE_MASQUER_IMAGE) {
        int masquer = wparam != 0;
        if (masquer != image_aide_masquee)
            tracer("image de l'aide %s%s", masquer ? "masquée" : "de nouveau montrée",
                   fenetre_survolee ? "" : " (aucune cible survolée)");
        masquer_image_aide(masquer);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

// Région d'une cible d'écran virtuel : tout l'écran, moins les rectangles reçus (TUBE_DECOUPE)
static void decouper_cible(const uint8_t *contenu, uint32_t longueur)
{
    uint32_t rang;
    int32_t gauche, haut;
    if (longueur < 12 || (longueur - 12) % 16)
        return;
    memcpy(&rang, contenu, 4);
    memcpy(&gauche, contenu + 4, 4);
    memcpy(&haut, contenu + 8, 4);
    if (rang < PREMIERE_CIBLE_ECRAN || rang >= MAX_CIBLES || !fenetres[rang])
        return;
    HRGN region = CreateRectRgn(0, 0, 32767, 32767);
    HRGN trou = CreateRectRgn(0, 0, 0, 0);
    for (uint32_t i = 0; region && trou && i < (longueur - 12) / 16; i++) {
        int32_t r[4];
        memcpy(r, contenu + 12 + i * 16, sizeof r);
        SetRectRgn(trou, r[0] - gauche, r[1] - haut, r[2] - gauche, r[3] - haut);
        CombineRgn(region, region, trou, RGN_DIFF);
    }
    if (trou)
        DeleteObject(trou);
    // Windows garde la région donnée
    if (region && !SetWindowRgn(fenetres[rang], region, FALSE))
        DeleteObject(region);
}

// --- Glisser miroir mené ici pour le partage (TUBE_GLISSER_LANCER) : au niveau d'intégrité ordinaire, Windows
// consulte l'objet au-dessus d'une application du Windows Store, ce qu'il ne fait pas pour le partage élevé.
// L'objet reste dans le partage ; une enveloppe d'ici transmet chaque appel.

#define CLASSE_FIL_GLISSERS L"PartageFenetresFilGlissersCibles"
// Demande de glisser pour le fil des glissers : lParam, contenu de TUBE_GLISSER_LANCER précédé de sa longueur
#define MESSAGE_MENER_GLISSER (WM_APP + 1)

// Les glissers sont tous menés par un même fil, comme le fait le partage : un glisser lancé pendant qu'un autre est
// en cours s'imbrique dans sa boucle (la demande arrive par un message à une fenêtre de ce fil), et le premier
// reprend à la fin du second. Deux glissers simultanés sur deux fils ont fait planter l'Explorateur.
static HWND fenetre_fil_glissers;

// Ordre de fin du partage (TUBE_GLISSER_ORDRE) et fenêtre de départ à réveiller, pour les derniers glissers, par
// numéro
typedef struct {
    uint32_t numero;
    int32_t ordre;
    HWND depart;
} SuiviGlisserMene;
// Assez pour une longue suite de glissers imbriqués : l'ordre d'un glisser englobant ne doit pas être écrasé
#define SUIVIS_MENES 64
static SuiviGlisserMene suivis_menes[SUIVIS_MENES];
static SRWLOCK verrou_suivis_menes = SRWLOCK_INIT;

static void inscrire_glisser_mene(uint32_t numero)
{
    AcquireSRWLockExclusive(&verrou_suivis_menes);
    suivis_menes[numero % SUIVIS_MENES] = (SuiviGlisserMene){ .numero = numero };
    ReleaseSRWLockExclusive(&verrou_suivis_menes);
}

static void poser_depart_mene(uint32_t numero, HWND depart)
{
    AcquireSRWLockExclusive(&verrou_suivis_menes);
    if (suivis_menes[numero % SUIVIS_MENES].numero == numero)
        suivis_menes[numero % SUIVIS_MENES].depart = depart;
    ReleaseSRWLockExclusive(&verrou_suivis_menes);
}

static int32_t ordre_mene(uint32_t numero)
{
    int32_t ordre = 0;
    AcquireSRWLockShared(&verrou_suivis_menes);
    if (suivis_menes[numero % SUIVIS_MENES].numero == numero)
        ordre = suivis_menes[numero % SUIVIS_MENES].ordre;
    ReleaseSRWLockShared(&verrou_suivis_menes);
    return ordre;
}

// Renvoie la fenêtre de départ à réveiller, NULL si le glisser n'est plus suivi
static HWND poser_ordre_mene(uint32_t numero, int32_t ordre)
{
    HWND depart = NULL;
    AcquireSRWLockExclusive(&verrou_suivis_menes);
    if (suivis_menes[numero % SUIVIS_MENES].numero == numero) {
        suivis_menes[numero % SUIVIS_MENES].ordre = ordre;
        depart = suivis_menes[numero % SUIVIS_MENES].depart;
    }
    ReleaseSRWLockExclusive(&verrou_suivis_menes);
    return depart;
}

// Glisser que mène la boucle en cours du fil des glissers ; un glisser imbriqué le remplace le temps de sa boucle
typedef struct {
    uint32_t numero;
    HWND depart;
    int consulte;
    IDataObject *objet;
    DWORD effet_envoye;
    // Glisser miroir : au-dessus des cibles des miroirs, le curseur est celui de l'autre poste (curseur_miroirs)
    uint32_t curseur_de_l_autre;
} GlisserMene;
static GlisserMene *glisser_actuel;
// Sa fenêtre de départ, lue par la minuterie de réveil
static HWND volatile depart_actuel;
#define PERIODE_REVEIL_MENE_MS 100

// La boucle d'un glisser ne consulte sa source qu'à l'arrivée d'une entrée : un déplacement posté l'y oblige
static void reveiller_depart(HWND depart)
{
    POINT p;
    if (depart && GetCursorPos(&p))
        PostMessageW(depart, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(p.x, p.y));
}

// Le glisser en cours est consulté au moins toutes les PERIODE_REVEIL_MENE_MS : un ordre arrivé pendant un glisser
// imbriqué n'a réveillé que la boucle de celui-ci, et la souris peut rester immobile une fois revenue
static VOID CALLBACK reveil_periodique_mene(PVOID parametre, BOOLEAN echeance)
{
    (void)parametre, (void)echeance;
    reveiller_depart(depart_actuel);
}

// GWLP_USERDATA de la fenêtre de départ : 1 dès que l'appui l'a atteinte
static LRESULT CALLBACK procedure_depart_cibles(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (message == WM_LBUTTONDOWN)
        SetWindowLongPtrW(fenetre, GWLP_USERDATA, 1);
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

static HRESULT STDMETHODCALLTYPE source_mene_interface(IDropSource *s, REFIID iid, void **objet)
{
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IDropSource)) {
        *objet = s;
        return S_OK;
    }
    *objet = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE source_mene_ajouter(IDropSource *s)
{
    (void)s;
    return 2;
}

static ULONG STDMETHODCALLTYPE source_mene_liberer(IDropSource *s)
{
    (void)s;
    return 1;
}

// Le partage décide de la fin (relâchement, abandon) ; Échap seul est vu ici
static HRESULT STDMETHODCALLTYPE source_mene_continuer(IDropSource *s, BOOL echap, DWORD touches)
{
    (void)s;
    GlisserMene *g = glisser_actuel;
    if (!g->consulte) {
        g->consulte = 1;
        ShowWindow(g->depart, SW_HIDE);
    }
    (void)touches;
    int32_t ordre = ordre_mene(g->numero);
    if (ordre)
        return (HRESULT)ordre;
    return echap ? DRAGDROP_S_CANCEL : S_OK;
}

// Donnée de type HGLOBAL rangée sous ce format dans l'objet, copiée dans valeur si elle fait au moins taille octets
static int lire_donnee_menee(const WCHAR *nom, void *valeur, SIZE_T taille)
{
    FORMATETC format = { (CLIPFORMAT)RegisterClipboardFormatW(nom), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM support;
    if (FAILED(IDataObject_GetData(glisser_actuel->objet, &format, &support)))
        return 0;
    int lue = 0;
    const void *p = support.tymed == TYMED_HGLOBAL && GlobalSize(support.hGlobal) >= taille
                        ? GlobalLock(support.hGlobal) : NULL;
    if (p) {
        memcpy(valeur, p, taille);
        GlobalUnlock(support.hGlobal);
        lue = 1;
    }
    ReleaseStgMedium(&support);
    return lue;
}

// Le curseur est-il au-dessus de la cible d'un miroir (et non d'un écran virtuel) ?
static int sous_le_curseur_une_cible_de_miroir(void)
{
    POINT p;
    HWND dessous = GetCursorPos(&p) ? WindowFromPoint(p) : NULL;
    for (int i = 0; dessous && i < PREMIERE_CIBLE_ECRAN && i < MAX_CIBLES; i++)
        if (fenetres[i] == dessous)
            return 1;
    return 0;
}

// Fenêtre élevée survolée par un glisser dont l'image porte le signe (glisser XAML de l'autre poste) : Windows refuse
// le glisser de ce processus de niveau moyen avant de consulter la source, et impose le sens interdit rouge par-dessus
// la flèche qu'elle pose. Le curseur « interdit » du système est alors dessiné en flèche, comme en local. Windows ne
// rappelle la source qu'à l'entrée et à la sortie de la fenêtre (sonde_taille_image_glisser, relevé « survol ») :
// le niveau n'est lu qu'au changement de fenêtre. Retenu, il sert aussi au fil d'écoute
// (fleche_gardee_sur_fenetre_elevee).
static HWND racine_survolee;
static volatile LONG racine_elevee;

static void suivre_fenetre_elevee(int fleche)
{
    POINT p;
    HWND dessous = cibles_elevees || !GetCursorPos(&p) ? NULL : WindowFromPoint(p);
    HWND racine = dessous ? GetAncestor(dessous, GA_ROOT) : NULL;
    if (racine != racine_survolee) {
        racine_survolee = racine;
        int elevee = racine && fenetre_d_un_programme_eleve(racine);
        InterlockedExchange(&racine_elevee, elevee);
        char classe[64] = "aucune";
        if (racine)
            GetClassNameA(racine, classe, (int)sizeof classe);
        tracer("glisser mené ici : survol de %p (%s, %s)", (void *)racine, classe, elevee ? "élevée" : "pas élevée");
    }
    int remplacer = fleche && InterlockedCompareExchange(&racine_elevee, 0, 0);
    if (interdit_en_fleche(remplacer))
        tracer("glisser mené ici : curseur interdit du système %s", remplacer ? "dessiné en flèche, au-dessus d'une "
                                                                                 "fenêtre élevée" : "remis");
}

// Flèche gardée après l'entrée dans une fenêtre élevée (l'image de l'autre poste arrive après le premier survol) :
// la source n'y sera plus rappelée avant la sortie, le fil d'écoute décide d'après le niveau retenu au dernier rappel.
static void fleche_gardee_sur_fenetre_elevee(void)
{
    if (InterlockedCompareExchange(&racine_elevee, 0, 0) && interdit_en_fleche(1))
        tracer("glisser mené ici : curseur interdit du système dessiné en flèche, flèche gardée au-dessus d'une "
               "fenêtre élevée");
}

static void oublier_fenetre_elevee(const char *moment)
{
    racine_survolee = NULL;
    InterlockedExchange(&racine_elevee, 0);
    if (interdit_en_fleche(0))
        tracer("glisser mené ici : curseur interdit du système remis (%s)", moment);
}

// L'effet de la cible survolée est donné au partage, qui le suit (glisser vers un miroir). Quand la cible survolée
// a écrit une description valable (« Copier vers… »), la fenêtre de l'image ne l'affiche que sur demande de la
// source (WM_USER + 2, wParam 0) ; la source pose alors elle-même la flèche (sonde_taille_image_glisser). Sans
// description, les curseurs habituels du glisser. Un glisser miroir reproduit celui de l'autre poste : au-dessus des
// miroirs, ses vraies cibles décident du curseur, que l'autre poste envoie.
static HRESULT STDMETHODCALLTYPE source_mene_retour(IDropSource *s, DWORD effet)
{
    (void)s;
    GlisserMene *g = glisser_actuel;
    effet &= DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK;
    if (effet != g->effet_envoye) {
        g->effet_envoye = effet;
        uint32_t e[2] = { g->numero, effet };
        envoyer_au_partage(TUBE_GLISSER_EFFET, e, sizeof e, NULL, 0);
    }
    HCURSOR de_l_autre =
        g->curseur_de_l_autre && curseur_miroirs && sous_le_curseur_une_cible_de_miroir() ? curseur_miroirs : NULL;
    int fleche = !de_l_autre && InterlockedCompareExchange(&fleche_gardee, 0, 0);
    static int fleche_tracee = -1;
    if (fleche != fleche_tracee) {
        fleche_tracee = fleche;
        tracer("glisser mené ici : curseur %s (effet %lu, curseur de l'autre %s)",
               fleche ? "flèche, l'image porte le signe" : "choisi plus bas", effet, de_l_autre ? "oui" : "non");
    }
    suivre_fenetre_elevee(fleche);
    if (fleche) {
        // Sans la demande à la fenêtre de l'image, elle remet le curseur de l'effet par-dessus la flèche
        DWORD fenetre_image;
        DWORD_PTR reponse;
        if (lire_donnee_menee(L"DragWindow", &fenetre_image, sizeof fenetre_image))
            SendMessageTimeoutW((HWND)(ULONG_PTR)fenetre_image, WM_USER + 2, 0, 0, SMTO_ABORTIFHUNG, 200, &reponse);
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        return S_OK;
    }
    DROPDESCRIPTION description;
    DWORD fenetre_image;
    if (!lire_donnee_menee(CFSTR_DROPDESCRIPTION, &description, sizeof description) ||
        description.type == DROPIMAGE_INVALID ||
        !lire_donnee_menee(L"DragWindow", &fenetre_image, sizeof fenetre_image)) {
        if (!de_l_autre)
            return DRAGDROP_S_USEDEFAULTCURSORS;
        SetCursor(de_l_autre);
        return S_OK;
    }
    DWORD_PTR reponse;
    SendMessageTimeoutW((HWND)(ULONG_PTR)fenetre_image, WM_USER + 2, 0, 0, SMTO_ABORTIFHUNG, 200, &reponse);
    SetCursor(de_l_autre ? de_l_autre : LoadCursorW(NULL, IDC_ARROW));
    return S_OK;
}

static IDropSourceVtbl TABLE_SOURCE_MENEE = { source_mene_interface, source_mene_ajouter, source_mene_liberer,
                                              source_mene_continuer, source_mene_retour };
static IDropSource source_menee = { &TABLE_SOURCE_MENEE };

static void tracer_enveloppe(const char *texte)
{
    tracer("%s", texte);
}

// Contenu de TUBE_GLISSER_LANCER précédé de sa longueur, à libérer ici. Sur le fil des glissers.
static void mener_glisser(uint8_t *contenu)
{
    uint32_t longueur;
    int32_t x, y;
    // Aucun effet envoyé encore : le premier part même nul (cible qui refuse dès l'entrée), sinon l'autre poste garde
    // la copie qu'il suppose en attendant
    GlisserMene g = { .effet_envoye = (DWORD)-1 };
    memcpy(&longueur, contenu, 4);
    memcpy(&g.numero, contenu + 4, 4);
    memcpy(&x, contenu + 8, 4);
    memcpy(&y, contenu + 12, 4);
    int32_t options;
    memcpy(&options, contenu + 16, 4);
    g.curseur_de_l_autre = (options & LANCER_CURSEUR_DE_L_AUTRE) != 0;
    int32_t resultat = E_FAIL;
    uint32_t effet = DROPEFFECT_NONE;
    IDataObject *objet = NULL;
    IStream *flux = NULL;
    HRESULT lu = CreateStreamOnHGlobal(NULL, TRUE, &flux);
    if (SUCCEEDED(lu))
        lu = IStream_Write(flux, contenu + 20, longueur - 16, NULL);
    LARGE_INTEGER zero = { 0 };
    if (SUCCEEDED(lu))
        lu = IStream_Seek(flux, zero, STREAM_SEEK_SET, NULL);
    if (SUCCEEDED(lu))
        lu = CoUnmarshalInterface(flux, &IID_IDataObject, (void **)&objet);
    if (flux)
        IStream_Release(flux);
    free(contenu);
    g.depart = objet ? CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                       CLASSE_DEPART_CIBLES, L"", WS_POPUP, x - 8, y - 8, 16, 16, NULL, NULL,
                                       GetModuleHandleW(NULL), NULL)
                     : NULL;
    tracer("Glisser mené ici : n° %u, objet du partage %s (0x%08lx), fenêtre de départ %s%s",
           g.numero & 0x7FFFFFFF, objet ? "reçu" : "ABSENT", (unsigned long)lu, g.depart ? "posée" : "ABSENTE",
           glisser_actuel ? ", dans un autre glisser" : "");
    if (g.depart) {
        SetLayeredWindowAttributes(g.depart, 0, 1, LWA_ALPHA);
        SetWindowPos(g.depart, HWND_TOPMOST, x - 8, y - 8, 16, 16, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        poser_depart_mene(g.numero, g.depart);
        // Dans un autre glisser, la boucle de celui-ci tient la souris : l'appui irait à sa fenêtre de capture
        if (glisser_actuel && GetCapture()) {
            tracer("Glisser mené ici : n° %u, souris tenue par le glisser englobant, rendue", g.numero & 0x7FFFFFFF);
            ReleaseCapture();
        }
        envoyer_au_partage(TUBE_GLISSER_PRET, &g.numero, sizeof g.numero, NULL, 0);
        // L'appui simulé par le partage tombe sur la fenêtre de départ : DoDragDrop reçoit alors la souris
        ULONGLONG limite = GetTickCount64() + 2000;
        while (!GetWindowLongPtrW(g.depart, GWLP_USERDATA) && GetTickCount64() < limite && !ordre_mene(g.numero)) {
            MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
            MSG msg;
            while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (ordre_mene(g.numero))
            resultat = DRAGDROP_S_CANCEL;
        else if (GetWindowLongPtrW(g.depart, GWLP_USERDATA)) {
            rediriger_trace_enveloppe(tracer_enveloppe);
            rediriger_journal_presse_papiers(tracer_enveloppe);
            g.objet = envelopper_objet(objet, "glisser mené par les cibles");
            GlisserMene *englobant = glisser_actuel;
            glisser_actuel = &g;
            depart_actuel = g.depart;
            DWORD effet_obtenu = DROPEFFECT_NONE;
            resultat = DoDragDrop(g.objet, &source_menee,
                                  options & LANCER_SANS_EFFET ? DROPEFFECT_NONE : DROPEFFECT_COPY, &effet_obtenu);
            // Glisser fini au-dessus d'une fenêtre élevée : la source n'a pas été rappelée à la sortie
            oublier_fenetre_elevee("fin du glisser");
            glisser_actuel = englobant;
            // Le glisser englobant reprend : il consulte tout de suite un ordre arrivé entre-temps
            depart_actuel = englobant ? englobant->depart : NULL;
            reveiller_depart(depart_actuel);
            effet = effet_obtenu;
            IDataObject_Release(g.objet);
        } else
            tracer("Glisser mené ici : appui pas vu par la fenêtre de départ");
        poser_depart_mene(g.numero, NULL);
        DestroyWindow(g.depart);
    }
    if (objet)
        IDataObject_Release(objet);
    uint8_t fin[12];
    memcpy(fin, &g.numero, 4);
    memcpy(fin + 4, &resultat, 4);
    memcpy(fin + 8, &effet, 4);
    tracer("Glisser mené ici : n° %u fini (0x%08lx)", g.numero & 0x7FFFFFFF, (unsigned long)resultat);
    envoyer_au_partage(TUBE_GLISSER_FINI, fin, sizeof fin, NULL, 0);
}

static LRESULT CALLBACK procedure_fil_glissers(HWND fenetre, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == MESSAGE_MENER_GLISSER) {
        mener_glisser((uint8_t *)lparam);
        return 0;
    }
    return DefWindowProcW(fenetre, message, wparam, lparam);
}

// Fil des glissers : sa fenêtre reçoit les demandes, y compris pendant la boucle d'un glisser
static DWORD WINAPI fil_des_glissers(LPVOID parametre)
{
    HANDLE pret = parametre;
    HRESULT ole = OleInitialize(NULL);
    WNDCLASSW depart = { .lpfnWndProc = procedure_depart_cibles, .hInstance = GetModuleHandleW(NULL),
                         .lpszClassName = CLASSE_DEPART_CIBLES };
    WNDCLASSW fil = { .lpfnWndProc = procedure_fil_glissers, .hInstance = GetModuleHandleW(NULL),
                      .lpszClassName = CLASSE_FIL_GLISSERS };
    RegisterClassW(&depart);
    RegisterClassW(&fil);
    if (SUCCEEDED(ole))
        fenetre_fil_glissers = CreateWindowExW(0, CLASSE_FIL_GLISSERS, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL,
                                               GetModuleHandleW(NULL), NULL);
    HANDLE minuterie = NULL;
    if (fenetre_fil_glissers &&
        !CreateTimerQueueTimer(&minuterie, NULL, reveil_periodique_mene, NULL, PERIODE_REVEIL_MENE_MS,
                               PERIODE_REVEIL_MENE_MS, WT_EXECUTEDEFAULT))
        tracer("Glisser mené ici : minuterie de réveil impossible (erreur %lu)", GetLastError());
    SetEvent(pret);
    MSG msg;
    while (fenetre_fil_glissers && GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (SUCCEEDED(ole))
        OleUninitialize();
    return 0;
}

// Fin immédiate d'un glisser jamais commencé ici
static void finir_glisser_pas_mene(uint32_t numero, int32_t resultat)
{
    int32_t fin[3] = { (int32_t)numero, resultat, DROPEFFECT_NONE };
    envoyer_au_partage(TUBE_GLISSER_FINI, fin, sizeof fin, NULL, 0);
}

// Lance le fil des glissers à la première demande ; renvoie sa fenêtre, NULL s'il n'a pu être lancé
static HWND fenetre_des_glissers(void)
{
    if (fenetre_fil_glissers)
        return fenetre_fil_glissers;
    HANDLE pret = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE fil = pret ? CreateThread(NULL, 0, fil_des_glissers, pret, 0, NULL) : NULL;
    if (fil) {
        WaitForSingleObject(pret, 5000);
        CloseHandle(fil);
    }
    if (pret)
        CloseHandle(pret);
    return fenetre_fil_glissers;
}

// Windows ne redemande l'effet à la cible survolée (DragOver) et le curseur à la source (GiveFeedback) qu'au
// mouvement suivant de la souris, et la boucle d'un glisser XAML ne traite même pas la dernière position tant que rien
// ne bouge : un changement arrivé curseur arrêté resterait invisible. Un aller-retour d'un point, en position
// absolue, les fait redemander.
static void relancer_survol(const char *raison)
{
    POINT p;
    if (!GetCursorPos(&p))
        return;
    int gauche = GetSystemMetrics(SM_XVIRTUALSCREEN), haut = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int largeur = GetSystemMetrics(SM_CXVIRTUALSCREEN), hauteur = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT entrees[2];
    for (int i = 0; i < 2; i++) {
        int x = p.x + (i == 0 ? 1 : 0);
        entrees[i] = (INPUT){ .type = INPUT_MOUSE };
        entrees[i].mi.dx = (LONG)(((double)(x - gauche) + 0.5) * 65536.0 / largeur);
        entrees[i].mi.dy = (LONG)(((double)(p.y - haut) + 0.5) * 65536.0 / hauteur);
        entrees[i].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    }
    UINT jouees = SendInput(2, entrees, sizeof(INPUT));
    tracer("%s, curseur arrêté en (%ld,%ld) : survol relancé (%u mouvements joués)", raison, p.x, p.y, jouees);
}

// Lit les messages du partage ; son départ arrête ce processus
static DWORD WINAPI ecouter_partage(LPVOID parametre)
{
    HANDLE depuis_partage = parametre;
    uint8_t type;
    uint8_t *contenu;
    uint32_t longueur;
    while (lire_tube_cibles(depuis_partage, &type, &contenu, &longueur)) {
        if (type == TUBE_EFFET && longueur == 1 && contenu[0] <= GLISSER_EFFET_COPIE &&
            InterlockedExchange(&effet_distant, contenu[0]) != contenu[0] && fenetre_survolee)
            relancer_survol("effet de l'autre poste changé");
        if (type == TUBE_GLISSER_LANCER && longueur > 16) {
            // Longueur, puis le contenu, pour le fil des glissers, qui le libère
            uint32_t numero;
            memcpy(&numero, contenu, 4);
            inscrire_glisser_mene(numero);
            uint8_t *copie = malloc((size_t)longueur + 4);
            HWND fil = copie ? fenetre_des_glissers() : NULL;
            if (copie) {
                memcpy(copie, &longueur, 4);
                memcpy(copie + 4, contenu, longueur);
            }
            if (!fil || !PostMessageW(fil, MESSAGE_MENER_GLISSER, 0, (LPARAM)copie)) {
                free(copie);
                finir_glisser_pas_mene(numero, E_OUTOFMEMORY);
            }
        }
        if (type == TUBE_GLISSER_ORDRE && longueur == 8) {
            uint32_t numero;
            int32_t ordre;
            memcpy(&numero, contenu, 4);
            memcpy(&ordre, contenu + 4, 4);
            reveiller_depart(poser_ordre_mene(numero, ordre));
        }
        if (type == TUBE_DECOUPE)
            decouper_cible(contenu, longueur);
        if (type == TUBE_CAPTURE_POSER && longueur >= 4 && (longueur - 4) % 16 == 0 &&
            (longueur - 4) / 16 <= MAX_CAPTURES && fenetres[0]) {
            uint32_t n = (longueur - 4) / 16, ppp_rangee;
            memcpy(&ppp_rangee, contenu, 4);
            uint8_t *rectangles = malloc(longueur);
            if (rectangles) {
                memcpy(rectangles, &n, 4);
                memcpy(rectangles + 4, contenu + 4, longueur - 4);
                if (!PostMessageW(fenetres[0], MESSAGE_CAPTURE_POSER, ppp_rangee, (LPARAM)rectangles))
                    free(rectangles);
            }
        }
        if (type == TUBE_CAPTURE_FIN && fenetres[0])
            PostMessageW(fenetres[0], MESSAGE_CAPTURE_FIN, 0, 0);
        if (type == TUBE_BOUTON_RELACHE && fenetres[0])
            PostMessageW(fenetres[0], MESSAGE_BOUTON_RELACHE, 0, 0);
        if (type == TUBE_SUIVRE_IMAGE && longueur == 4 && fenetres[0]) {
            uint32_t ppp_rangee;
            memcpy(&ppp_rangee, contenu, 4);
            PostMessageW(fenetres[0], MESSAGE_SUIVRE_IMAGE, ppp_rangee, 0);
        }
        if (type == TUBE_IMAGE_MIROIR && fenetres[0] && (longueur <= 1 || longueur >= 16)) {
            // Le message garde l'image, que le fil principal libère
            uint8_t *image = longueur >= 16 ? contenu : NULL;
            if (!PostMessageW(fenetres[0], MESSAGE_IMAGE_MIROIR, longueur, (LPARAM)image))
                image = NULL;
            if (image)
                contenu = NULL;
        }
        if (type == TUBE_FLECHE && longueur == 1 &&
            InterlockedExchange(&fleche_gardee, contenu[0] != 0) != (contenu[0] != 0) && glisser_actuel) {
            // Au-dessus d'une fenêtre élevée, la source ne serait rappelée qu'à la sortie
            if (!contenu[0] && interdit_en_fleche(0))
                tracer("glisser mené ici : curseur interdit du système remis (flèche rendue)");
            if (contenu[0])
                fleche_gardee_sur_fenetre_elevee();
            relancer_survol("flèche gardée ou rendue");
        }
        if (type == TUBE_MASQUER_IMAGE && longueur == 1 && fenetres[0])
            PostMessageW(fenetres[0], MESSAGE_MASQUER_IMAGE, contenu[0] != 0, 0);
        if (type == TUBE_IMAGE_MIROIR_ORIGINE && fenetres[0] && longueur > 20 &&
            PostMessageW(fenetres[0], MESSAGE_IMAGE_MIROIR_ORIGINE, longueur, (LPARAM)contenu))
            contenu = NULL;
        if (type == TUBE_DESCRIPTION && longueur == TAILLE_DESCRIPTION_CAPTURE) {
            AcquireSRWLockExclusive(&verrou_description_distante);
            memcpy(&description_distante.type, contenu, 4);
            memcpy(description_distante.szMessage, contenu + 4, sizeof description_distante.szMessage);
            memcpy(description_distante.szInsert, contenu + 4 + sizeof description_distante.szMessage,
                   sizeof description_distante.szInsert);
            version_description_distante++;
            ReleaseSRWLockExclusive(&verrou_description_distante);
        }
        FormeCurseur forme;
        const uint8_t *pixels;
        if (type == TUBE_CURSEUR && lire_forme_curseur(contenu, longueur, &forme, &pixels)) {
            HCURSOR curseur = creer_curseur_windows(&forme, pixels);
            if (curseur && (!fenetres[0] || !PostMessageW(fenetres[0], MESSAGE_CURSEUR, (WPARAM)curseur, 0)))
                DestroyCursor(curseur);
        }
        free(contenu);
    }
    PostThreadMessageW(fil_principal, WM_QUIT, 0, 0);
    return 0;
}

int executer_cibles(int miroirs_seulement)
{
    cibles_elevees = miroirs_seulement;
    vers_partage = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE depuis_partage = GetStdHandle(STD_INPUT_HANDLE);
    if (!vers_partage || vers_partage == INVALID_HANDLE_VALUE || !depuis_partage ||
        depuis_partage == INVALID_HANDLE_VALUE)
        return 1;
    fil_principal = GetCurrentThreadId();
    // Un processus des cibles arrêté en plein survol d'une fenêtre élevée a pu laisser l'interdit en flèche
    if (!miroirs_seulement && remettre_interdit_si_remplace())
        tracer("curseur interdit du système remis au démarrage");
    // La file de messages existe avant que le fil d'écoute puisse y poster
    MSG msg;
    PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);
    if (FAILED(OleInitialize(NULL))) {
        tracer("OleInitialize impossible");
        return 1;
    }
    if (FAILED(CoCreateInstance(&CLSID_DragDropHelper, NULL, CLSCTX_INPROC_SERVER, &IID_IDropTargetHelper,
                                (void **)&aide_image))) {
        aide_image = NULL;
        tracer("image du glisser indisponible au-dessus des miroirs");
    }
    WNDCLASSW classe = { .lpfnWndProc = procedure_cible, .hInstance = GetModuleHandleW(NULL),
                         .hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH), .lpszClassName = CLASSE_CIBLE_DEPOT };
    RegisterClassW(&classe);
    uint64_t poignees[MAX_CIBLES];
    uint32_t nombre = 0;
    uint32_t voulues = miroirs_seulement ? PREMIERE_CIBLE_ECRAN : MAX_CIBLES;
    for (uint32_t i = 0; i < voulues; i++) {
        // Une opacité nulle laisserait passer la souris, et le glisser, à la fenêtre du dessous ; 1 sur 255 ne se voit
        // pas (sonde_cible_transparente)
        HWND f = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, CLASSE_CIBLE_DEPOT, L"", WS_POPUP,
                                 0, 0, 1, 1, NULL, NULL, classe.hInstance, NULL);
        if (!f)
            break;
        SetPropW(f, PROPRIETE_PAS_PLEIN_ECRAN, (HANDLE)1);
        SetLayeredWindowAttributes(f, 0, 1, LWA_ALPHA);
        cibles[i] = (Cible){ { &TABLE_CIBLE }, i, 0, { 0 } };
        HRESULT inscrite = RegisterDragDrop(f, &cibles[i].com);
        if (FAILED(inscrite)) {
            tracer("inscription de la cible %u impossible (0x%08lx)", i, (unsigned long)inscrite);
            DestroyWindow(f);
            break;
        }
        fenetres[i] = f;
        poignees[i] = (uint64_t)(uintptr_t)f;
        nombre++;
    }
    // Fenêtres de capture du glisser : même classe, pour que le partage les ignore comme les cibles. Elles servent aux
    // cibles des écrans virtuels, comme la fenêtre de relance : pas de l'une ni de l'autre pour les miroirs seuls.
    for (int i = 0; !miroirs_seulement && i < MAX_CAPTURES; i++) {
        HWND f = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, CLASSE_CIBLE_DEPOT, L"", WS_POPUP,
                                 0, 0, 1, 1, NULL, NULL, classe.hInstance, NULL);
        if (!f)
            break;
        SetPropW(f, PROPRIETE_PAS_PLEIN_ECRAN, (HANDLE)1);
        SetLayeredWindowAttributes(f, 0, 1, LWA_ALPHA);
        if (FAILED(RegisterDragDrop(f, &cible_capture))) {
            DestroyWindow(f);
            break;
        }
        fenetres_capture[nb_fenetres_capture++] = f;
    }
    if (!miroirs_seulement && nb_fenetres_capture < MAX_CAPTURES)
        tracer("fenêtres de capture du glisser : %d sur %d", nb_fenetres_capture, MAX_CAPTURES);
    // Fenêtre de relance de la cible survolée : opacité 1 sur 255, invisible mais touchée par le curseur
    fenetre_relance = miroirs_seulement ? NULL
                                        : CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                                          CLASSE_CIBLE_DEPOT, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL,
                                                          classe.hInstance, NULL);
    if (fenetre_relance) {
        SetLayeredWindowAttributes(fenetre_relance, 0, 1, LWA_ALPHA);
        if (FAILED(RegisterDragDrop(fenetre_relance, &cible_relance))) {
            DestroyWindow(fenetre_relance);
            fenetre_relance = NULL;
        }
    }
    if (!fenetre_relance && !miroirs_seulement)
        tracer("fenêtre de relance du glisser impossible");
    HANDLE ecoute = CreateThread(NULL, 0, ecouter_partage, depuis_partage, 0, NULL);
    int pret = ecoute && envoyer_au_partage(TUBE_CIBLES_PRETES, &nombre, 4, poignees,
                                           nombre * (uint32_t)sizeof poignees[0]);
    while (pret && GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    rendre_objet_capture();
    oublier_reechelle();
    oublier_glisser_miroir();
    if (fenetre_relance) {
        RevokeDragDrop(fenetre_relance);
        DestroyWindow(fenetre_relance);
    }
    for (int i = 0; i < nb_fenetres_capture; i++) {
        RevokeDragDrop(fenetres_capture[i]);
        DestroyWindow(fenetres_capture[i]);
    }
    for (uint32_t i = 0; i < nombre; i++) {
        RevokeDragDrop(fenetres[i]);
        DestroyWindow(fenetres[i]);
    }
    if (aide_image)
        IDropTargetHelper_Release(aide_image);
    OleUninitialize();
    if (ecoute)
        CloseHandle(ecoute);
    return 0;
}
