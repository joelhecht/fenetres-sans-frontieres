#define COBJMACROS
#include "presse_papiers_windows.h"
#include "changement_source.h"
#include "ecriture_source.h"
#include "fichiers_demande.h"

#include "fichiers_source.h"
#include "glisser.h"
#include "html_presse_papiers.h"
#include "image_presse_papiers.h"
#include "objet_donnees_presse_papiers.h"
#include "presse_papiers.h"
#include "protocole.h"
#include "suivi_originaux.h"
#include "tenue_originaux.h"
#include "tube_cibles.h"

#include <ole2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Pendant un collage, le contenu demandé à l'autre poste est abandonné après ce délai sans nouveau morceau
#define DELAI_CONTENU_MS 10000
// Liaison coupée : la lecture d'un fichier attend son retour jusqu'à ce délai après le dernier signe de l'autre poste. Au-delà,
// elle échoue aussitôt : Windows redemande plusieurs fois un morceau manqué, et chaque attente figerait le programme.
#define DELAI_REPRISE_LECTURE_MS 30000
// Pendant l'arrêt, l'autre poste peut être déjà parti : le délai est plus court, et tous les formats ensemble ne
// prennent pas plus de DUREE_MAX_ARRET_MS
#define DELAI_CONTENU_ARRET_MS 2000
#define DUREE_MAX_ARRET_MS 5000

#define CLASSE_PRESSE_PAPIERS L"PartageFenetresPressePapiers"
// Messages de la fenêtre du presse-papiers ; lParam : copie du message reçu, à libérer
#define MESSAGE_ANNONCE_RECUE (WM_APP + 1)
#define MESSAGE_DEMANDE_RECUE (WM_APP + 2)
#define MESSAGE_REANNONCER (WM_APP + 3)
// wParam : 1 pour garder le contenu de l'autre poste
#define MESSAGE_ARRETER (WM_APP + 4)
#define MESSAGE_DEMANDE_FICHIER_RECUE (WM_APP + 5)
// Envoyé et non posté : lParam adresse d'une PreparationGlisser ; renvoie le numéro du glisser, 0 en cas d'échec
#define MESSAGE_PREPARER_GLISSER (WM_APP + 6)
// wParam : numéro d'un glisser parti d'ici dont l'autre poste ne lira plus les fichiers
#define MESSAGE_GLISSER_LIBERE_RECU (WM_APP + 7)
#define MESSAGE_FICHIER_MODIFIE_RECU (WM_APP + 9)
#define MESSAGE_CREATION_RECUE (WM_APP + 12)
#define MESSAGE_DEPLACEMENT_RECU (WM_APP + 13)
#define MESSAGE_EFFACEMENT_RECU (WM_APP + 14)
#define MESSAGE_ORIGINAL_MODIFIE (WM_APP + 10)
#define MESSAGE_TENUE_RECUE (WM_APP + 11)
// Lecture abandonnée en route par l'autre poste : le fichier est refermé après ce délai
#define MINUTERIE_FERMETURE 1
#define DELAI_FERMETURE_MS 2000
// Original qu'un programme d'ici empêche de tenir pour l'autre poste
#define MINUTERIE_TENUE 2
#define PERIODE_ESSAI_TENUE_MS 1000

CompteursPressePapiers compteurs_presse_papiers;

static Liaison *liaison;
static HANDLE fil;
static DWORD identifiant_fil;
static HWND fenetre;
static HANDLE fenetre_prete;
static int garder_a_l_arret = 0;
static volatile LONG en_arret = 0;
static ULONGLONG limite_arret;

// Formats enregistrés de Windows : leur numéro est attribué au lancement
static UINT format_html, format_rtf, format_png, format_svg;
// Marques d'une copie confidentielle : leur présence suffit pour les deux premières, une valeur nulle pour les deux autres
static UINT marque_exclusion, marque_ignorer, marque_historique, marque_autres_appareils;

// Numéro de la dernière annonce de ce poste ; une demande qui en vise une autre est refusée
static uint32_t numero_annonce_locale = 0;
static int annonce_locale_confidentielle = 0;
// Une annonce n'a pas pu partir (liaison coupée) : elle part à la reprise
static int annonce_en_retard = 0;
// Fichiers de la dernière copie de fichiers faite ici, et le numéro de son annonce : un collage en cours chez l'autre
// poste continue même si l'utilisateur copie autre chose entre-temps
static FichiersSource fichiers_source;
static uint32_t annonce_fichiers_source = 0;
// Formats transportés, dans l'ordre de FORMATS
#define NB_FORMATS_TRANSPORTES 6
#define INDICE_IMAGE 3
#define INDICE_FICHIERS 4
#define INDICE_SVG 5

// Contenus des glissers partis d'ici, à part : un glisser ne touche pas au presse-papiers. Ils restent servis après
// la fin du glisser, la cible les lisant ensuite, jusqu'à ce que l'autre poste dise que plus rien ne les lira : une
// longue copie continue pendant les glissers suivants. Au-delà de MAX_GLISSERS_SERVIS, le moins récemment lu cesse
// d'être servi.
#define MAX_GLISSERS_SERVIS 8
typedef struct {
    uint32_t numero;  // 0 : place libre
    int avec_fichiers;
    int liste_envoyee;  // l'autre poste a demandé la liste des fichiers
    FichiersSource fichiers;
    // Lus à l'entrée du glisser dans une cible, au format transporté ; NULL pour un format absent et pour les fichiers
    uint8_t *contenus[NB_FORMATS_TRANSPORTES];
    size_t tailles[NB_FORMATS_TRANSPORTES];
    ULONGLONG dernier_usage;
} GlisserServi;
static GlisserServi glissers_servis[MAX_GLISSERS_SERVIS];

// Listes déjà envoyées à l'autre poste, gardées toute la session quand leur glisser ou leur copie n'est plus servi : un
// fichier à la demande peut être lu bien après. Rien d'autre que ces fichiers n'est servi, et seulement s'ils n'ont pas
// changé. Au-delà des limites, les plus anciennes sont oubliées.
#define MAX_LISTES_ENVOYEES 64
#define MAX_FICHIERS_LISTES_ENVOYEES 200000u
typedef struct {
    uint32_t numero;  // 0 : place libre
    FichiersSource fichiers;
} ListeEnvoyee;
static ListeEnvoyee listes_envoyees[MAX_LISTES_ENVOYEES];  // de la plus ancienne à la plus récente
static int nb_listes_envoyees = 0;
static int nb_places_glissers = MAX_GLISSERS_SERVIS;
static uint32_t compteur_glisser = 0;

// Dernière annonce de l'autre poste, et contenu attendu de lui. Le fil de réception reconstitue le contenu, morceau
// par morceau, et prévient le demandeur quand il est complet ou refusé.
static SRWLOCK verrou = SRWLOCK_INIT;
static AnnoncePressePapiers annonce_distante;
static uint32_t numero_demande = 0, demande_attendue = 0;
static HANDLE contenu_arrive;
static ContenuEnCours contenu_en_cours;
static int contenu_complet, contenu_indisponible;
static ULONGLONG dernier_morceau;  // instant, en ms
// Dernier signe de l'autre poste avant la coupure en cours, 0 quand la liaison est là, et nombre de reprises : une demande
// envoyée avant une coupure est perdue
static volatile LONG64 muet_depuis;
static volatile LONG nb_reprises;
// Une demande à la fois : l'objet de données peut être appelé depuis plusieurs fils de ce processus
static CRITICAL_SECTION verrou_demandes;
// Objet de données mis dans le presse-papiers OLE pour une annonce avec des fichiers
static IDataObject *objet_courant;

// Contenus reçus de l'autre poste pour son annonce en cours : coller une image en PNG puis en image Windows ne la
// fait venir qu'une fois. Protégés par verrou_demandes.
typedef struct {
    uint32_t numero_annonce;  // 0 : vide
    uint8_t *donnees;
    size_t taille;
} ContenuGarde;
static ContenuGarde contenus_gardes[NB_FORMATS_TRANSPORTES];
// Contenus du dernier glisser de l'autre poste, liste des fichiers comprise : une nouvelle annonce ne les efface pas
static ContenuGarde contenus_glisser_gardes[NB_FORMATS_TRANSPORTES];
// Formats des derniers glissers annoncés par l'autre poste, pour leur objet de données ; protégés par verrou
#define FORMATS_GLISSERS_NOTES 4
static DebutGlisser formats_glissers[FORMATS_GLISSERS_NOTES];
static int prochain_formats_glisser = 0;

// Formats transportés, dans l'ordre de ContenuGarde, avec leur nom dans les traces
static const char *const FORMATS[NB_FORMATS_TRANSPORTES] = { FORMAT_TEXTE, FORMAT_HTML, FORMAT_RTF, FORMAT_PNG,
                                                              FORMAT_FICHIERS, FORMAT_SVG };
static const char *const NOMS_FORMATS[NB_FORMATS_TRANSPORTES] = { "texte", "HTML", "RTF", "image",
                                                                   "liste des fichiers", "image SVG" };

static int indice_format(const char *format)
{
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++)
        if (strcmp(FORMATS[i], format) == 0)
            return i;
    return -1;
}

// Format transporté qui donne ce format de Windows, -1 si aucun
static int format_transporte(UINT format)
{
    if (format == CF_UNICODETEXT)
        return 0;
    if (format == format_html)
        return 1;
    if (format == format_rtf)
        return 2;
    if (format == format_png || format == CF_DIBV5 || format == CF_DIB)
        return INDICE_IMAGE;
    if (format == format_svg)
        return INDICE_SVG;
    return -1;
}

void nommer_detenteur_presse_papiers(char *programme, size_t taille)
{
    snprintf(programme, taille, "personne");
    HWND detenteur = GetOpenClipboardWindow();
    if (!detenteur)
        return;
    DWORD processus = 0;
    GetWindowThreadProcessId(detenteur, &processus);
    snprintf(programme, taille, "le processus %lu", processus);
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus);
    if (!h)
        return;
    WCHAR chemin[MAX_PATH];
    DWORD longueur = MAX_PATH;
    if (QueryFullProcessImageNameW(h, 0, chemin, &longueur)) {
        const WCHAR *nom = wcsrchr(chemin, L'\\');
        WideCharToMultiByte(CP_UTF8, 0, nom ? nom + 1 : chemin, -1, programme, (int)taille, NULL, NULL);
    }
    CloseHandle(h);
}

// Le presse-papiers propose le contenu de l'autre poste : sa fenêtre propriétaire est la nôtre, ou celle qu'OLE a
// créée sur ce fil pour l'objet de données
static int presse_papiers_a_nous(void)
{
    HWND proprietaire = GetClipboardOwner();
    return proprietaire && GetWindowThreadProcessId(proprietaire, NULL) == identifiant_fil;
}

static int ouvrir_presse_papiers(void)
{
    // Un autre programme peut l'avoir ouvert un court instant
    DWORD erreur = 0;
    for (int essai = 0; essai < 20; essai++) {
        if (OpenClipboard(fenetre))
            return 1;
        erreur = GetLastError();
        Sleep(10);
    }
    char programme[MAX_PATH];
    nommer_detenteur_presse_papiers(programme, sizeof programme);
    printf("Presse-papiers : ouverture impossible (erreur %lu), tenu par %s\n", erreur, programme);
    return 0;
}

static double millisecondes_entre(LARGE_INTEGER debut, LARGE_INTEGER fin)
{
    LARGE_INTEGER frequence;
    QueryPerformanceFrequency(&frequence);
    return (double)(fin.QuadPart - debut.QuadPart) * 1000.0 / (double)frequence.QuadPart;
}

static void oublier_contenus_gardes(void)
{
    EnterCriticalSection(&verrou_demandes);
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++) {
        free(contenus_gardes[i].donnees);
        contenus_gardes[i] = (ContenuGarde){ 0 };
    }
    LeaveCriticalSection(&verrou_demandes);
}

// --- Copie ici : annonce à l'autre poste

// Marque qui vaut 0, ou illisible ; presse-papiers ouvert
static int marque_interdit(UINT marque)
{
    if (!IsClipboardFormatAvailable(marque))
        return 0;
    HANDLE donnees = GetClipboardData(marque);
    const DWORD *valeur = donnees && GlobalSize(donnees) >= sizeof *valeur ? GlobalLock(donnees) : NULL;
    const int interdit = !valeur || !*valeur;
    if (valeur)
        GlobalUnlock(donnees);
    return interdit;
}

// Le programme qui a fait cette copie (gestionnaire de mots de passe…) demande qu'elle ne soit pas gardée.
// deja_ouvert : l'appelant a ouvert le presse-papiers. Dans le doute, elle est confidentielle.
static int copie_confidentielle(int deja_ouvert)
{
    if (IsClipboardFormatAvailable(marque_exclusion) || IsClipboardFormatAvailable(marque_ignorer))
        return 1;
    if (!IsClipboardFormatAvailable(marque_historique) && !IsClipboardFormatAvailable(marque_autres_appareils))
        return 0;
    if (!deja_ouvert && !ouvrir_presse_papiers())
        return 1;
    const int interdit = marque_interdit(marque_historique) || marque_interdit(marque_autres_appareils);
    if (!deja_ouvert)
        CloseClipboard();
    return interdit;
}

static void annoncer(void)
{
    // Ce poste propose le contenu de l'autre : rien à lui annoncer
    if (presse_papiers_a_nous())
        return;
    AnnoncePressePapiers annonce = { .numero = ++numero_annonce_locale };
    int disponible[NB_FORMATS_TRANSPORTES] = {
        IsClipboardFormatAvailable(CF_UNICODETEXT),
        IsClipboardFormatAvailable(format_html),
        IsClipboardFormatAvailable(format_rtf),
        // Une image Windows de n'importe quel genre : Windows sait en donner CF_DIB
        IsClipboardFormatAvailable(format_png) || IsClipboardFormatAvailable(CF_DIB),
        IsClipboardFormatAvailable(CF_HDROP),
        IsClipboardFormatAvailable(format_svg),
    };
    // Des fichiers confidentiels restent ici : l'autre poste les poserait dans un dossier
    const int confidentielle = annonce_locale_confidentielle = copie_confidentielle(0);
    if (confidentielle)
        disponible[INDICE_FICHIERS] = 0;
    char liste[160] = "";
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++)
        if (disponible[i]) {
            strcpy_s(annonce.formats[annonce.nb_formats++], TAILLE_MAX_NOM_FORMAT, FORMATS[i]);
            strcat_s(liste, sizeof liste, liste[0] ? ", " : "");
            strcat_s(liste, sizeof liste, NOMS_FORMATS[i]);
        }
    if (confidentielle && annonce.nb_formats)
        strcpy_s(annonce.formats[annonce.nb_formats++], TAILLE_MAX_NOM_FORMAT, FORMAT_CONFIDENTIEL);
    uint8_t message[TAILLE_MAX_ANNONCE_PRESSE_PAPIERS];
    size_t taille = ecrire_annonce_presse_papiers(&annonce, message, sizeof message);
    annonce_en_retard = !envoyer_message(liaison, MESSAGE_ANNONCE_PRESSE_PAPIERS, message, (uint32_t)taille);
    if (annonce_en_retard) {
        printf("Presse-papiers : annonce n° %u pas envoyée (liaison coupée), elle partira à la reprise\n",
               annonce.numero);
        return;
    }
    InterlockedIncrement(&compteurs_presse_papiers.annonces_envoyees);
    printf("Presse-papiers : annonce n° %u envoyée, %s%s\n", annonce.numero, liste[0] ? liste : "rien de transportable",
           confidentielle ? " (copie confidentielle)" : "");
}

// --- L'autre poste colle : il demande un contenu annoncé, ou une tranche de fichier

// Demande reçue, avec son instant d'arrivée : le délai de la réponse est mesuré
typedef struct {
    DemandePressePapiers demande;
    LARGE_INTEGER arrivee;
} DemandeRecue;

// Copie du contenu d'un format de Windows, presse-papiers ouvert. Le bloc peut être plus grand que le contenu.
static uint8_t *copier_format(UINT format, size_t *taille)
{
    HANDLE donnees = GetClipboardData(format);
    const uint8_t *source = donnees ? GlobalLock(donnees) : NULL;
    if (!source)
        return NULL;
    *taille = GlobalSize(donnees);
    uint8_t *copie = *taille <= TAILLE_MAX_CONTENU_PRESSE_PAPIERS ? malloc(*taille ? *taille : 1) : NULL;
    if (copie)
        memcpy(copie, source, *taille);
    GlobalUnlock(donnees);
    return copie;
}

// Texte, HTML, texte enrichi ou image SVG de Windows (CF_UNICODETEXT, « HTML Format », « Rich Text Format »,
// « image/svg+xml ») converti au format transporté ; NULL si la conversion est impossible
static uint8_t *transporter(int indice, const uint8_t *brut, size_t taille_brute, size_t *taille)
{
    if (indice == 0) {
        // Texte Unicode, terminé par un zéro dans un bloc parfois plus grand, converti en UTF-8
        const WCHAR *texte = (const WCHAR *)brut;
        int longueur = (int)wcsnlen(texte, taille_brute / sizeof(WCHAR));
        int octets = longueur ? WideCharToMultiByte(CP_UTF8, 0, texte, longueur, NULL, 0, NULL, NULL) : 0;
        uint8_t *utf8 = (longueur == 0 || octets > 0) ? malloc(octets ? (size_t)octets : 1) : NULL;
        if (utf8 && octets)
            WideCharToMultiByte(CP_UTF8, 0, texte, longueur, (char *)utf8, octets, NULL, NULL);
        *taille = (size_t)octets;
        return utf8;
    }
    if (indice == 1) {
        const char *document;
        size_t longueur;
        uint8_t *resultat = NULL;
        if (extraire_html_windows((const char *)brut, taille_brute, &document, &longueur) &&
            (resultat = malloc(longueur ? longueur : 1)) != NULL) {
            memcpy(resultat, document, longueur);
            *taille = longueur;
        }
        return resultat;
    }
    if (indice == 2 || indice == INDICE_SVG) {
        // Texte enrichi ou XML : sans zéro dans le texte, mais un bloc plus grand peut en contenir après
        *taille = strnlen((const char *)brut, taille_brute);
        uint8_t *resultat = malloc(*taille ? *taille : 1);
        if (resultat)
            memcpy(resultat, brut, *taille);
        return resultat;
    }
    return NULL;
}

// Image transportée, en PNG : un PNG est gardé tel quel, une image Windows (CF_DIB) est convertie. *taille reçoit
// la taille du PNG ; NULL si l'image est illisible.
static uint8_t *image_en_png(const uint8_t *brut, size_t taille_brute, int dib, size_t *taille)
{
    uint8_t *png = NULL;
    if (!dib) {
        // Le PNG porte sa propre fin : les octets du bloc au-delà ne gênent pas
        png = malloc(taille_brute ? taille_brute : 1);
        if (png) {
            memcpy(png, brut, taille_brute);
            *taille = taille_brute;
        }
        return png;
    }
    uint8_t *pixels;
    uint32_t largeur, hauteur;
    if (decoder_image(brut, taille_brute, 1, &pixels, &largeur, &hauteur)) {
        if (!encoder_png(pixels, largeur, hauteur, &png, taille))
            png = NULL;
        free(pixels);
    }
    return png;
}

// Liste à envoyer de fichiers déjà parcourus, sans ceux que l'autre poste y a créés
static uint8_t *ecrire_liste(const FichiersSource *source, size_t *taille)
{
    *taille = taille_liste_fichiers(source->fichiers, source->nombre_donnes);
    uint8_t *liste = *taille <= TAILLE_MAX_CONTENU_PRESSE_PAPIERS ? malloc(*taille) : NULL;
    if (liste && !ecrire_liste_fichiers(source->fichiers, source->nombre_donnes, liste, *taille)) {
        free(liste);
        liste = NULL;
    }
    return liste;
}

static double megaoctets(const FichiersSource *source)
{
    uint64_t octets = 0;
    for (uint32_t i = 0; i < source->nombre; i++)
        octets += source->fichiers[i].taille;
    return (double)octets / 1e6;
}

static void oublier_plus_ancienne_liste(void)
{
    liberer_fichiers_source(&listes_envoyees[0].fichiers);
    memmove(listes_envoyees, listes_envoyees + 1, (size_t)--nb_listes_envoyees * sizeof *listes_envoyees);
}

// Reprend la liste à source, qui se retrouve vide
static void garder_liste_envoyee(uint32_t numero, FichiersSource *source)
{
    if (source->ouvert != INVALID_HANDLE_VALUE)
        CloseHandle(source->ouvert);
    source->ouvert = INVALID_HANDLE_VALUE;
    if (nb_listes_envoyees == MAX_LISTES_ENVOYEES)
        oublier_plus_ancienne_liste();
    listes_envoyees[nb_listes_envoyees++] = (ListeEnvoyee){ numero, *source };
    memset(source, 0, sizeof *source);
    source->ouvert = INVALID_HANDLE_VALUE;
    uint32_t total = 0;
    for (int i = 0; i < nb_listes_envoyees; i++)
        total += listes_envoyees[i].fichiers.nombre;
    while (total > MAX_FICHIERS_LISTES_ENVOYEES && nb_listes_envoyees > 1) {
        total -= listes_envoyees[0].fichiers.nombre;
        oublier_plus_ancienne_liste();
    }
}

// Liste envoyée où lire ce fichier ; NULL s'il n'a pas été proposé, ou s'il a changé depuis
static FichiersSource *liste_envoyee(uint32_t numero, uint32_t rang)
{
    for (int i = nb_listes_envoyees - 1; i >= 0; i--)
        if (listes_envoyees[i].numero == numero)
            return source_inchangee(&listes_envoyees[i].fichiers, rang) ? &listes_envoyees[i].fichiers : NULL;
    return NULL;
}

// Liste des fichiers copiés ici, gardée pour les demandes de tranches qui suivront
static uint8_t *lister_fichiers(const uint8_t *bloc, size_t taille_bloc, uint32_t numero_annonce, size_t *taille)
{
    // Redemandée : les rangs déjà donnés doivent désigner les mêmes fichiers
    if (annonce_fichiers_source == numero_annonce) {
        for (uint32_t i = 0; i < fichiers_source.nombre_donnes; i++)
            if (!fichiers_source.fichiers[i].dossier)
                relire_source(&fichiers_source, i);
        return ecrire_liste(&fichiers_source, taille);
    }
    if (annonce_fichiers_source)
        garder_liste_envoyee(annonce_fichiers_source, &fichiers_source);
    annonce_fichiers_source = 0;
    if (!lister_fichiers_source(bloc, taille_bloc, &fichiers_source))
        return NULL;
    annonce_fichiers_source = numero_annonce;
    printf("Presse-papiers : %u fichier(s) et dossier(s) copiés ici, %.1f Mo\n", fichiers_source.nombre,
           megaoctets(&fichiers_source));
    return ecrire_liste(&fichiers_source, taille);
}

static GlisserServi *glisser_servi(uint32_t numero)
{
    for (int i = 0; i < MAX_GLISSERS_SERVIS; i++)
        if (numero && glissers_servis[i].numero == numero)
            return &glissers_servis[i];
    return NULL;
}

static void vider_glisser_servi(GlisserServi *g)
{
    if (g->liste_envoyee)
        garder_liste_envoyee(g->numero, &g->fichiers);
    liberer_fichiers_source(&g->fichiers);
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++) {
        free(g->contenus[i]);
        g->contenus[i] = NULL;
        g->tailles[i] = 0;
    }
    g->avec_fichiers = g->liste_envoyee = 0;
    g->numero = 0;
}

static void cesser_de_servir(GlisserServi *g, const char *raison)
{
    printf("Glisser n° %u : contenus plus servis, %s\n", g->numero & ~NUMERO_GLISSER, raison);
    vider_glisser_servi(g);
}

// Contenus lus par une cible à l'entrée d'un glisser (TUBE_ENTREE), avec le début du glisser à compléter
typedef struct {
    const uint8_t *contenus;
    size_t taille;
    DebutGlisser *debut;
} PreparationGlisser;

// Range les contenus d'un glisser qui part d'ici, au format transporté ; renvoie le nombre de formats gardés
static int ranger_contenus(GlisserServi *g, const uint8_t *contenus, size_t taille)
{
    const uint8_t *p = contenus, *fin = contenus + taille, *donnees;
    uint8_t genre;
    uint32_t longueur;
    int gardes = 0;
    while (lire_contenu_cible(&p, fin, &genre, &donnees, &longueur)) {
        if (genre == CONTENU_CIBLE_FICHIERS && !g->avec_fichiers) {
            g->avec_fichiers = lister_fichiers_source(donnees, longueur, &g->fichiers);
            if (!g->avec_fichiers)
                printf("Glisser : fichiers glissés illisibles\n");
            gardes += g->avec_fichiers;
            continue;
        }
        int indice = -1;
        if (genre == CONTENU_CIBLE_TEXTE)
            indice = 0;
        else if (genre == CONTENU_CIBLE_HTML)
            indice = 1;
        else if (genre == CONTENU_CIBLE_RTF)
            indice = 2;
        else if (genre == CONTENU_CIBLE_PNG || genre == CONTENU_CIBLE_DIB)
            indice = INDICE_IMAGE;
        else if (genre == CONTENU_CIBLE_SVG)
            indice = INDICE_SVG;
        if (indice < 0 || g->contenus[indice])
            continue;
        if (indice == INDICE_IMAGE) {
            g->contenus[indice] = image_en_png(donnees, longueur, genre == CONTENU_CIBLE_DIB, &g->tailles[indice]);
            if (!g->contenus[indice])
                printf("Glisser : image glissée illisible\n");
        } else {
            g->contenus[indice] = transporter(indice, donnees, longueur, &g->tailles[indice]);
        }
        if (g->contenus[indice] && g->tailles[indice] > TAILLE_MAX_CONTENU_PRESSE_PAPIERS) {
            free(g->contenus[indice]);
            g->contenus[indice] = NULL;
        }
        gardes += g->contenus[indice] != NULL;
    }
    return gardes;
}

// Contenus d'un glisser qui part d'ici ; renvoie son numéro, et complète le début avec ses formats.
// Si rien ne peut être donné : 0 vers un miroir, dont la cible refuse alors ici même ; depuis un miroir ou un écran,
// un numéro sans aucun format. L'autre poste reproduit ce glisser vide sans permettre aucun effet : Windows y montre
// son sens interdit.
static uint32_t preparer_glisser_ici(const PreparationGlisser *preparation)
{
    GlisserServi *place = NULL;
    for (int i = 0; i < nb_places_glissers && !place; i++)
        if (!glissers_servis[i].numero)
            place = &glissers_servis[i];
    if (!place) {
        place = &glissers_servis[0];
        for (int i = 1; i < nb_places_glissers; i++)
            if (glissers_servis[i].dernier_usage < place->dernier_usage)
                place = &glissers_servis[i];
        cesser_de_servir(place, "le moins récemment lu des glissers servis");
    }
    if (!ranger_contenus(place, preparation->contenus, preparation->taille)) {
        vider_glisser_servi(place);
        printf("Glisser : aucun contenu à donner\n");
        if (preparation->debut->sens != GLISSER_DEPUIS_MIROIR)
            return 0;
    }
    compteur_glisser = (compteur_glisser + 1) & ~NUMERO_GLISSER;
    if (!compteur_glisser)
        compteur_glisser = 1;
    place->numero = NUMERO_GLISSER | compteur_glisser;
    place->dernier_usage = GetTickCount64();
    InterlockedIncrement(&compteurs_presse_papiers.glissers_prepares);
    DebutGlisser *debut = preparation->debut;
    debut->numero = place->numero;
    debut->nb_formats = 0;
    char liste[160] = "";
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++)
        if (i == INDICE_FICHIERS ? place->avec_fichiers : place->contenus[i] != NULL) {
            strcpy_s(debut->formats[debut->nb_formats++], TAILLE_MAX_NOM_FORMAT, FORMATS[i]);
            strcat_s(liste, sizeof liste, liste[0] ? ", " : "");
            strcat_s(liste, sizeof liste, NOMS_FORMATS[i]);
        }
    if (place->avec_fichiers)
        printf("Glisser n° %u : %u fichier(s) et dossier(s) glissés ici, %.1f Mo\n", compteur_glisser,
               place->fichiers.nombre, megaoctets(&place->fichiers));
    printf("Glisser n° %u : %s\n", compteur_glisser, liste[0] ? liste : "vide, refusé partout chez l'autre poste");
    return place->numero;
}

// Lit le contenu demandé, au format transporté. Le presse-papiers n'est ouvert que le temps de copier : une
// conversion d'image peut être longue, et les autres programmes l'attendraient.
static uint8_t *lire_contenu(int indice, uint32_t numero_annonce, size_t *taille)
{
    if (!ouvrir_presse_papiers())
        return NULL;
    uint8_t *brut = NULL;
    size_t taille_brute = 0;
    int dib = 0;
    // Une copie confidentielle vient de remplacer celle que vise la demande : l'autre poste ne la marquerait pas
    if (!annonce_locale_confidentielle && copie_confidentielle(1)) {
        CloseClipboard();
        return NULL;
    }
    if (indice == 0) {
        brut = copier_format(CF_UNICODETEXT, &taille_brute);
    } else if (indice == 1) {
        brut = copier_format(format_html, &taille_brute);
    } else if (indice == 2) {
        brut = copier_format(format_rtf, &taille_brute);
    } else if (indice == INDICE_FICHIERS) {
        brut = copier_format(CF_HDROP, &taille_brute);
    } else if (indice == INDICE_SVG) {
        brut = copier_format(format_svg, &taille_brute);
    } else if (IsClipboardFormatAvailable(format_png)) {
        brut = copier_format(format_png, &taille_brute);
    } else {
        // CF_DIB plutôt que CF_DIBV5 : quand Windows fabrique un CF_DIBV5 à partir d'une image de 32 bits, l'octet
        // inutilisé de chaque point peut passer pour une opacité nulle
        brut = copier_format(CF_DIB, &taille_brute);
        dib = 1;
    }
    CloseClipboard();
    if (!brut)
        return NULL;
    uint8_t *resultat = NULL;
    if (indice <= 2 || indice == INDICE_SVG) {
        resultat = transporter(indice, brut, taille_brute, taille);
    } else if (indice == INDICE_FICHIERS) {
        resultat = lister_fichiers(brut, taille_brute, numero_annonce, taille);
    } else {
        resultat = image_en_png(brut, taille_brute, dib, taille);
    }
    free(brut);
    return resultat;
}

// Envoie le contenu en morceaux ; renvoie 0 si la liaison tombe en route
static int envoyer_contenu(uint32_t demande, const uint8_t *donnees, size_t taille, uint32_t *morceaux)
{
    uint8_t *message = malloc(TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + TAILLE_MORCEAU_PRESSE_PAPIERS);
    if (!message)
        return 0;
    size_t position = 0;
    *morceaux = 0;
    int envoye;
    do {
        size_t n = taille - position < TAILLE_MORCEAU_PRESSE_PAPIERS ? taille - position : TAILLE_MORCEAU_PRESSE_PAPIERS;
        ecrire_entete_contenu_presse_papiers(demande, CONTENU_FOURNI, (uint32_t)taille, (uint32_t)position, message);
        memcpy(message + TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, donnees + position, n);
        envoye = envoyer_message(liaison, MESSAGE_CONTENU_PRESSE_PAPIERS, message,
                                 (uint32_t)(TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + n));
        position += n;
        (*morceaux)++;
    } while (envoye && position < taille);
    free(message);
    return envoye;
}

static void refuser(uint32_t numero)
{
    uint8_t refus[TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS];
    ecrire_entete_contenu_presse_papiers(numero, CONTENU_INDISPONIBLE, 0, 0, refus);
    envoyer_message(liaison, MESSAGE_CONTENU_PRESSE_PAPIERS, refus, sizeof refus);
    InterlockedIncrement(&compteurs_presse_papiers.contenus_refuses);
}

static void fournir_contenu(const DemandeRecue *recue)
{
    const DemandePressePapiers *demande = &recue->demande;
    LARGE_INTEGER debut, lu, envoye;
    QueryPerformanceCounter(&debut);
    int indice = indice_format(demande->format);
    uint8_t *donnees = NULL;
    size_t taille = 0;
    if (demande->numero_annonce & NUMERO_GLISSER) {
        GlisserServi *g = glisser_servi(demande->numero_annonce);
        if (g && indice >= 0)
            g->dernier_usage = GetTickCount64();
        if (g && indice == INDICE_FICHIERS && g->avec_fichiers) {
            donnees = ecrire_liste(&g->fichiers, &taille);
            g->liste_envoyee = 1;
        } else if (g && indice >= 0 && indice != INDICE_FICHIERS && g->contenus[indice]) {
            taille = g->tailles[indice];
            if ((donnees = malloc(taille ? taille : 1)) != NULL)
                memcpy(donnees, g->contenus[indice], taille);
        }
    } else if (demande->numero_annonce == numero_annonce_locale && indice >= 0 && !presse_papiers_a_nous()) {
        // Ce poste qui ne propose que le contenu de l'autre ne le lit pas : ce serait redemander à l'autre
        donnees = lire_contenu(indice, demande->numero_annonce, &taille);
    }
    if (donnees && taille > TAILLE_MAX_CONTENU_PRESSE_PAPIERS) {
        printf("Presse-papiers : %s de %zu octets, trop grand pour être transporté\n", NOMS_FORMATS[indice], taille);
        free(donnees);
        donnees = NULL;
    }
    QueryPerformanceCounter(&lu);
    if (!donnees) {
        refuser(demande->numero);
        if (demande->numero_annonce & NUMERO_GLISSER)
            printf("Glisser : demande de « %s » sur le glisser n° %u refusée (plus servi)\n", demande->format,
                   demande->numero_annonce & ~NUMERO_GLISSER);
        else
            printf("Presse-papiers : demande de « %s » sur l'annonce n° %u refusée (dernière annonce : n° %u)\n",
                   demande->format, demande->numero_annonce, numero_annonce_locale);
        return;
    }
    uint32_t morceaux;
    int complet = envoyer_contenu(demande->numero, donnees, taille, &morceaux);
    QueryPerformanceCounter(&envoye);
    free(donnees);
    if (!complet) {
        printf("Presse-papiers : envoi de %s interrompu, liaison coupée\n", NOMS_FORMATS[indice]);
        return;
    }
    InterlockedIncrement(&compteurs_presse_papiers.contenus_fournis);
    InterlockedAdd64(&compteurs_presse_papiers.octets_fournis, (LONG64)taille);
    printf("Presse-papiers : %s fourni à l'autre poste, %zu octet(s) en %u morceau(x) ; demande en attente du fil "
           "%.1f ms, lecture %.1f ms, envoi %.1f ms\n", NOMS_FORMATS[indice], taille, morceaux,
           millisecondes_entre(recue->arrivee, debut), millisecondes_entre(debut, lu),
           millisecondes_entre(lu, envoye));
}

// Liste envoyée qui porte ce numéro, que son glisser ou sa copie soit encore servi ou non ; NULL si inconnue
static FichiersSource *liste_numero(uint32_t numero)
{
    if (numero & NUMERO_GLISSER) {
        GlisserServi *g = glisser_servi(numero);
        if (g)
            return &g->fichiers;
    } else if (numero && numero == annonce_fichiers_source) {
        return &fichiers_source;
    }
    for (int i = nb_listes_envoyees - 1; i >= 0; i--)
        if (listes_envoyees[i].numero == numero)
            return &listes_envoyees[i].fichiers;
    return NULL;
}

// Un fichier de ce poste, que l'autre a lu, a changé : l'autre reçoit sa nouvelle date
static void signaler_original(uint32_t numero, uint32_t rang)
{
    FichiersSource *source = liste_numero(numero);
    if (!source || !relire_source(source, rang))
        return;
    const FichierCopie *f = &source->fichiers[rang];
    suivre_original(numero, rang, source->chemins[rang], f->taille, f->date_ecriture);
    VersionOriginal version = { numero, rang, f->taille, f->date_ecriture };
    uint8_t message[TAILLE_VERSION_ORIGINAL];
    ecrire_version_original(&version, message);
    envoyer_message(liaison, MESSAGE_ORIGINAL_CHANGE, message, sizeof message);
}

// Un programme de l'autre poste garde ouvert un fichier de celui-ci, ou l'a refermé
static void tenir_pour_l_autre(const TenueOriginal *tenue)
{
    // Reçu avant la coupure et traité après : l'autre poste le redira à la reprise
    if (InterlockedCompareExchange64(&muet_depuis, 0, 0))
        return;
    FichiersSource *source = liste_numero(tenue->numero_annonce);
    const WCHAR *chemin = source && tenue->rang < source->nombre && !source->fichiers[tenue->rang].dossier
                              ? source->chemins[tenue->rang] : NULL;
    tenir_original(tenue, chemin);
    if (chemin)
        printf("Fichier tenu pour l'autre poste : « %ls », %s\n", chemin,
               !tenue->interdits                    ? "rendu"
               : tenue->interdits & INTERDIT_ECRIRE ? "écriture interdite"
                                                    : "effacement interdit");
    if (tenue->interdits && retenter_tenues())
        SetTimer(fenetre, MINUTERIE_TENUE, PERIODE_ESSAI_TENUE_MS, NULL);
}

static void annoncer_tenue_ici(const TenueOriginal *tenue)
{
    uint8_t message[TAILLE_TENUE_ORIGINAL];
    ecrire_tenue_original(tenue, message);
    envoyer_message(liaison, MESSAGE_ORIGINAL_TENU, message, sizeof message);
}

static void original_modifie(uint32_t numero, uint32_t rang)
{
    PostMessageW(fenetre, MESSAGE_ORIGINAL_MODIFIE, (WPARAM)numero, (LPARAM)rang);
}

static void repondre_changement(uint32_t numero, EtatRenvoi etat, uint32_t rang)
{
    uint8_t reponse[TAILLE_REPONSE_RENVOI];
    ecrire_reponse_renvoi(numero, etat, rang, reponse);
    envoyer_message(liaison, MESSAGE_REPONSE_RENVOI, reponse, sizeof reponse);
}

static const char *raison_du_refus(EtatRenvoi etat)
{
    return etat == RENVOI_ORIGINAL_CHANGE ? "refusé, l'original a changé ici"
           : etat == RENVOI_EXISTE_DEJA   ? "refusé, un autre porte déjà ce nom ici"
           : etat == RENVOI_CONTENU_INCONNU ? "refusé, son contenu ici n'est pas tout connu de l'autre poste"
                                          : "refusé";
}

// Toutes les listes que l'autre poste a reçues
static ListesDonnees listes_donnees(void)
{
    static FichiersSource *listes[MAX_GLISSERS_SERVIS + 1 + MAX_LISTES_ENVOYEES];
    int n = 0;
    for (int i = 0; i < MAX_GLISSERS_SERVIS; i++)
        if (glissers_servis[i].numero && glissers_servis[i].liste_envoyee)
            listes[n++] = &glissers_servis[i].fichiers;
    if (annonce_fichiers_source)
        listes[n++] = &fichiers_source;
    for (int i = 0; i < nb_listes_envoyees; i++)
        listes[n++] = &listes_envoyees[i].fichiers;
    return (ListesDonnees){ listes, n };
}

static void recevoir_deplacement(const ElementDeplace *e)
{
    const FichiersSource *source = liste_numero(e->numero_annonce);
    EtatRenvoi etat = source ? deplacer_element_source(e, source, liste_numero(e->numero_dossier), listes_donnees())
                             : RENVOI_IMPOSSIBLE;
    if (etat > RENVOI_FAIT)
        printf("Renvoi : élément n° %u de la liste n° %u, renommé « %s » par l'autre poste, %s\n", e->rang,
               e->numero_annonce & ~NUMERO_GLISSER, e->nom, !source ? "refusé, liste inconnue" : raison_du_refus(etat));
    repondre_changement(e->numero, etat, e->rang);
}

static void recevoir_effacement(const ElementEfface *e)
{
    const FichiersSource *source = liste_numero(e->numero_annonce);
    EtatRenvoi etat = source ? effacer_element_source(e, source, listes_donnees()) : RENVOI_IMPOSSIBLE;
    if (etat > RENVOI_FAIT)
        printf("Renvoi : élément n° %u de la liste n° %u, effacé par l'autre poste, %s\n", e->rang,
               e->numero_annonce & ~NUMERO_GLISSER, !source ? "refusé, liste inconnue" : raison_du_refus(etat));
    repondre_changement(e->numero, etat, e->rang);
}

// L'autre poste a créé un fichier ou un dossier dans un dossier de celui-ci
static void recevoir_creation(const ElementCree *e)
{
    uint32_t rang = 0;
    FichiersSource *source = liste_numero(e->numero_annonce);
    EtatRenvoi etat = source ? creer_element_source(source, e, &rang) : RENVOI_IMPOSSIBLE;
    if (etat > RENVOI_FAIT)
        printf("Renvoi : « %s », créé par l'autre poste dans la liste n° %u, %s\n", e->nom,
               e->numero_annonce & ~NUMERO_GLISSER, !source ? "refusé, liste inconnue" : raison_du_refus(etat));
    repondre_changement(e->numero, etat, rang);
}

// L'autre poste renvoie un fichier de celui-ci qu'il a modifié
static void recevoir_modification(const uint8_t *message, size_t taille)
{
    TrancheModifiee t;
    if (!lire_tranche_modifiee(message, taille, &t))
        return;
    FichiersSource *source = liste_numero(t.numero_annonce);
    EtatRenvoi etat = source ? ecrire_tranche_source(source, &t) : RENVOI_IMPOSSIBLE;
    if (etat > RENVOI_FAIT)
        printf("Renvoi : fichier n° %u de la liste n° %u %s\n", t.rang, t.numero_annonce & ~NUMERO_GLISSER,
               !source ? "refusé, liste inconnue" : raison_du_refus(etat));
    repondre_changement(t.numero, etat, t.rang);
    if (etat == RENVOI_FAIT) {
        const FichierCopie *f = &source->fichiers[t.rang];
        suivre_original(t.numero_annonce, t.rang, source->chemins[t.rang], f->taille, f->date_ecriture);
        // Clé USB, par exemple, dont les dates sont arrondies : l'autre poste doit connaître la date gardée
        if (f->date_ecriture != t.date_ecriture)
            signaler_original(t.numero_annonce, t.rang);
    }
}

static void fournir_tranche(const DemandeFichier *demande)
{
    static uint8_t *tampon;
    if (!tampon && !(tampon = malloc(TAILLE_MAX_TRANCHE_FICHIER))) {
        refuser(demande->numero);
        return;
    }
    int glisser = (demande->numero_annonce & NUMERO_GLISSER) != 0;
    FichiersSource *source = NULL;
    if (glisser) {
        GlisserServi *g = glisser_servi(demande->numero_annonce);
        if (g) {
            g->dernier_usage = GetTickCount64();
            source = &g->fichiers;
        }
    } else if (demande->numero_annonce == annonce_fichiers_source && annonce_fichiers_source != 0) {
        source = &fichiers_source;
    }
    if (!source)
        source = liste_envoyee(demande->numero_annonce, demande->rang);
    int64_t lus = source ? lire_tranche_source(source, demande->rang, demande->position, tampon, demande->taille) : -1;
    SetTimer(fenetre, MINUTERIE_FERMETURE, DELAI_FERMETURE_MS, NULL);
    if (lus < 0) {
        refuser(demande->numero);
        if (glisser)
            printf("Glisser : tranche du fichier n° %u refusée (glisser n° %u, %s)\n", demande->rang,
                   demande->numero_annonce & ~NUMERO_GLISSER, source ? "lecture impossible" : "plus servi");
        else
            printf("Presse-papiers : tranche du fichier n° %u refusée (annonce n° %u, fichiers de l'annonce n° %u)\n",
                   demande->rang, demande->numero_annonce, annonce_fichiers_source);
        // Changé depuis : la prochaine lecture se fera avec sa nouvelle taille
        if (!source)
            signaler_original(demande->numero_annonce, demande->rang);
        return;
    }
    if (demande->position == 0)
        suivre_original(demande->numero_annonce, demande->rang, source->chemins[demande->rang],
                        source->fichiers[demande->rang].taille, source->fichiers[demande->rang].date_ecriture);
    uint32_t morceaux;
    if (envoyer_contenu(demande->numero, tampon, (size_t)lus, &morceaux))
        InterlockedAdd64(&compteurs_presse_papiers.octets_fournis, lus);
}

// --- Un programme colle ici le contenu de l'autre poste

static int liaison_coupee(void)
{
    return InterlockedCompareExchange64(&muet_depuis, 0, 0) != 0;
}

// Attend le retour de la liaison coupée ; renvoie 0 s'il tarde trop ou si la session s'arrête
static int attendre_retour_liaison(void)
{
    for (;;) {
        LONG64 depuis = InterlockedCompareExchange64(&muet_depuis, 0, 0);
        if (InterlockedCompareExchange(&en_arret, 0, 0))
            return 0;
        if (!depuis)
            return 1;
        if ((LONG64)GetTickCount64() - depuis > DELAI_REPRISE_LECTURE_MS)
            return 0;
        Sleep(50);
    }
}

// Envoie la demande préparée, et attend que le contenu soit complet. Renvoie 0 s'il est indisponible, s'il n'arrive
// pas, ou si la liaison est coupée ; *etat dit pourquoi. Appelée avec verrou_demandes tenu.
static int attendre_reponse(uint16_t type, const uint8_t *message, size_t longueur, uint32_t numero,
                            uint8_t **donnees, size_t *taille, const char **etat)
{
    AcquireSRWLockExclusive(&verrou);
    demande_attendue = numero;
    liberer_contenu(&contenu_en_cours);
    contenu_en_cours.numero_demande = numero;
    contenu_complet = contenu_indisponible = 0;
    dernier_morceau = GetTickCount64();
    ResetEvent(contenu_arrive);
    ReleaseSRWLockExclusive(&verrou);
    LONG reprises = InterlockedCompareExchange(&nb_reprises, 0, 0);
    *etat = "pas envoyée, liaison coupée";
    if (!envoyer_message(liaison, type, message, (uint32_t)longueur)) {
        AcquireSRWLockExclusive(&verrou);
        demande_attendue = 0;
        ReleaseSRWLockExclusive(&verrou);
        return 0;
    }
    // Le délai court depuis le dernier morceau reçu : un gros contenu peut prendre plus longtemps au total
    DWORD delai = InterlockedCompareExchange(&en_arret, 0, 0) ? DELAI_CONTENU_ARRET_MS : DELAI_CONTENU_MS;
    int signale = 0, perdue = 0;
    for (;;) {
        if (WaitForSingleObject(contenu_arrive, 100) == WAIT_OBJECT_0) {
            signale = 1;
            break;
        }
        perdue = liaison_coupee() || InterlockedCompareExchange(&nb_reprises, 0, 0) != reprises;
        if (perdue)
            break;
        AcquireSRWLockShared(&verrou);
        ULONGLONG silence = GetTickCount64() - dernier_morceau;
        ReleaseSRWLockShared(&verrou);
        if (silence > delai || (InterlockedCompareExchange(&en_arret, 0, 0) && GetTickCount64() > limite_arret))
            break;
    }
    AcquireSRWLockExclusive(&verrou);
    demande_attendue = 0;
    int complet = signale && contenu_complet;
    *etat = perdue ? "perdu, liaison coupée" : !signale ? "pas arrivé à temps" : contenu_indisponible ? "indisponible" : complet ? "" : "mal formé";
    if (complet) {
        *donnees = contenu_en_cours.donnees;
        *taille = contenu_en_cours.taille_totale;
        contenu_en_cours.donnees = NULL;
    }
    liberer_contenu(&contenu_en_cours);
    ReleaseSRWLockExclusive(&verrou);
    return complet;
}

static int demander_contenu(int indice, uint32_t numero_annonce, uint8_t **donnees, size_t *taille,
                            const char **etat)
{
    DemandePressePapiers demande = { .numero_annonce = numero_annonce, .numero = ++numero_demande };
    strcpy_s(demande.format, sizeof demande.format, FORMATS[indice]);
    uint8_t message[TAILLE_MAX_DEMANDE_PRESSE_PAPIERS];
    size_t longueur = ecrire_demande_presse_papiers(&demande, message, sizeof message);
    return attendre_reponse(MESSAGE_DEMANDE_PRESSE_PAPIERS, message, longueur, demande.numero, donnees, taille, etat);
}

// Contenu d'un format transporté pour l'annonce donnée, gardé ou demandé. Appelée avec verrou_demandes tenu.
// *venu dit s'il vient d'arriver.
static ContenuGarde *obtenir_contenu(int indice, uint32_t numero_annonce, int *venu, double *duree_ms)
{
    ContenuGarde *garde =
        (numero_annonce & NUMERO_GLISSER) ? &contenus_glisser_gardes[indice] : &contenus_gardes[indice];
    *venu = 0;
    if (garde->numero_annonce == numero_annonce && garde->donnees)
        return garde;
    LARGE_INTEGER debut, fin;
    QueryPerformanceCounter(&debut);
    free(garde->donnees);
    *garde = (ContenuGarde){ 0 };
    const char *etat = "";
    if (!demander_contenu(indice, numero_annonce, &garde->donnees, &garde->taille, &etat)) {
        InterlockedIncrement(&compteurs_presse_papiers.contenus_manques);
        printf("Presse-papiers : %s de l'autre poste %s (annonce n° %u)\n", NOMS_FORMATS[indice], etat,
               numero_annonce);
        return NULL;
    }
    QueryPerformanceCounter(&fin);
    garde->numero_annonce = numero_annonce;
    *venu = 1;
    *duree_ms = millisecondes_entre(debut, fin);
    InterlockedIncrement(&compteurs_presse_papiers.contenus_recus);
    InterlockedAdd64(&compteurs_presse_papiers.octets_recus, (LONG64)garde->taille);
    return garde;
}

// Bloc mémoire du presse-papiers, avec un zéro final s'il est demandé
static HGLOBAL bloc_global(const void *donnees, size_t taille, size_t zeros)
{
    HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, taille + zeros + (taille + zeros == 0));
    uint8_t *p = global ? GlobalLock(global) : NULL;
    if (!p) {
        if (global)
            GlobalFree(global);
        return NULL;
    }
    memcpy(p, donnees, taille);
    memset(p + taille, 0, zeros);
    GlobalUnlock(global);
    return global;
}

// Convertit le contenu reçu dans le format de Windows demandé
static HGLOBAL convertir_pour_windows(UINT format, const uint8_t *donnees, size_t taille)
{
    if (format == CF_UNICODETEXT) {
        int longueur = taille ? MultiByteToWideChar(CP_UTF8, 0, (const char *)donnees, (int)taille, NULL, 0) : 0;
        if (taille && longueur <= 0)
            return NULL;
        HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, ((size_t)longueur + 1) * sizeof(WCHAR));
        WCHAR *texte = global ? GlobalLock(global) : NULL;
        if (!texte) {
            if (global)
                GlobalFree(global);
            return NULL;
        }
        if (longueur)
            MultiByteToWideChar(CP_UTF8, 0, (const char *)donnees, (int)taille, texte, longueur);
        texte[longueur] = 0;
        GlobalUnlock(global);
        return global;
    }
    if (format == format_html) {
        size_t taille_windows;
        char *html = fabriquer_html_windows((const char *)donnees, taille, &taille_windows);
        HGLOBAL global = html ? bloc_global(html, taille_windows, 0) : NULL;
        free(html);
        return global;
    }
    if (format == format_rtf)
        return bloc_global(donnees, taille, 1);
    if (format == format_png || format == format_svg)
        return bloc_global(donnees, taille, 0);
    // CF_DIBV5 ou CF_DIB
    uint8_t *pixels, *dib;
    uint32_t largeur, hauteur;
    size_t taille_dib;
    if (!decoder_image(donnees, taille, 0, &pixels, &largeur, &hauteur))
        return NULL;
    HGLOBAL global = NULL;
    if (fabriquer_dib(pixels, largeur, hauteur, format == CF_DIBV5, &dib, &taille_dib)) {
        global = bloc_global(dib, taille_dib, 0);
        free(dib);
    }
    free(pixels);
    return global;
}

// Contenu d'un format ordinaire de Windows pour l'annonce donnée, NULL s'il ne vient pas. Appelable depuis
// n'importe quel fil.
static HGLOBAL contenu_pour_windows(uint32_t numero_annonce, UINT format)
{
    int indice = format_transporte(format);
    if (indice < 0)
        return NULL;
    // Celui qui colle tient le presse-papiers ouvert ; un glisser est lu par sa cible, à travers l'objet de données
    int glisser = (numero_annonce & NUMERO_GLISSER) != 0;
    char demandeur[MAX_PATH] = "la cible";
    if (!glisser)
        nommer_detenteur_presse_papiers(demandeur, sizeof demandeur);
    EnterCriticalSection(&verrou_demandes);
    int venu;
    double reception = 0;
    ContenuGarde *garde = obtenir_contenu(indice, numero_annonce, &venu, &reception);
    HGLOBAL global = NULL;
    LARGE_INTEGER debut, fin;
    QueryPerformanceCounter(&debut);
    if (garde)
        global = convertir_pour_windows(format, garde->donnees, garde->taille);
    QueryPerformanceCounter(&fin);
    size_t taille = garde ? garde->taille : 0;
    LeaveCriticalSection(&verrou_demandes);
    if (!garde)
        return NULL;
    const char *quoi = glisser ? "Glisser" : "Presse-papiers";
    const char *resultat = global ? (glisser ? "fourni" : "collé") : "NON FOURNI (conversion impossible)";
    double conversion = millisecondes_entre(debut, fin);
    if (venu)
        printf("%s : %s de l'autre poste (format Windows %u) demandé par %s, %s, %zu octet(s) reçu(s) en %.1f ms "
               "(%.1f Mo/s), conversion %.1f ms\n", quoi, NOMS_FORMATS[indice], format, demandeur, resultat, taille,
               reception, reception > 0 ? (double)taille / 1e3 / reception : 0.0, conversion);
    else
        printf("%s : %s de l'autre poste (format Windows %u) demandé par %s, %s, %zu octet(s) déjà reçu(s), "
               "conversion %.1f ms\n", quoi, NOMS_FORMATS[indice], format, demandeur, resultat, taille, conversion);
    return global;
}

// --- Fournisseur de l'objet de données : appelé par OLE sur ce fil, ou depuis un autre fil de ce processus

static int liste_pour_objet(uint32_t numero_annonce, FichierCopie **fichiers, uint32_t *nombre)
{
    EnterCriticalSection(&verrou_demandes);
    int venu;
    double duree = 0;
    ContenuGarde *garde = obtenir_contenu(INDICE_FICHIERS, numero_annonce, &venu, &duree);
    int lue = garde && lire_liste_fichiers(garde->donnees, garde->taille, fichiers, nombre);
    LeaveCriticalSection(&verrou_demandes);
    if (garde && !lue)
        printf("Presse-papiers : liste des fichiers de l'autre poste refusée (mal formée)\n");
    else if (lue)
        printf("Presse-papiers : liste de %u fichier(s) et dossier(s) reçue de l'autre poste en %.1f ms\n", *nombre,
               duree);
    return lue;
}

static int64_t tranche_pour_objet(uint32_t numero_annonce, uint32_t rang, uint64_t position, uint8_t *tampon,
                                  uint32_t taille)
{
    uint8_t *donnees = NULL;
    size_t recus = 0;
    const char *etat = "pas demandée, liaison coupée depuis trop longtemps";
    int complet = 0, coupee;
    ULONGLONG debut = GetTickCount64();
    // Un morceau perdu par une coupure est redemandé à la reprise. L'attente se fait sans le verrou : les autres demandes
    // et l'annonce de la reprise passent.
    do {
        if (!attendre_retour_liaison())
            break;
        EnterCriticalSection(&verrou_demandes);
        LONG reprises = InterlockedCompareExchange(&nb_reprises, 0, 0);
        DemandeFichier demande = { numero_annonce, ++numero_demande, rang, position, taille };
        uint8_t message[TAILLE_DEMANDE_FICHIER];
        ecrire_demande_fichier(&demande, message, sizeof message);
        complet = attendre_reponse(MESSAGE_DEMANDE_FICHIER_PRESSE_PAPIERS, message, sizeof message, demande.numero,
                                   &donnees, &recus, &etat);
        coupee = liaison_coupee() || InterlockedCompareExchange(&nb_reprises, 0, 0) != reprises;
        LeaveCriticalSection(&verrou_demandes);
        if (!complet && coupee)
            printf("Presse-papiers : tranche du fichier n° %u à la position %llu %s ; redemandée à la reprise\n", rang,
                   position, etat);
    } while (!complet && coupee);
    if (complet && GetTickCount64() - debut > DELAI_CONTENU_MS / 5)
        printf("Presse-papiers : tranche du fichier n° %u à la position %llu reçue après %llu ms\n", rang, position,
               GetTickCount64() - debut);
    if (!complet || recus > taille) {
        printf("Presse-papiers : tranche du fichier n° %u à la position %llu %s\n", rang, position,
               complet ? "trop longue" : etat);
        free(donnees);
        return -1;
    }
    memcpy(tampon, donnees, recus);
    free(donnees);
    InterlockedAdd64(&compteurs_presse_papiers.octets_recus, (LONG64)recus);
    return (int64_t)recus;
}

uint32_t annonce_de_fichiers_de_l_autre(void)
{
    AcquireSRWLockShared(&verrou);
    uint32_t numero = annonce_contient(&annonce_distante, FORMAT_FICHIERS) ? annonce_distante.numero : 0;
    ReleaseSRWLockShared(&verrou);
    return numero;
}

int lister_fichiers_de_l_autre(uint32_t numero_annonce, FichierCopie **fichiers, uint32_t *nombre)
{
    return liste_pour_objet(numero_annonce, fichiers, nombre);
}

int64_t lire_fichier_de_l_autre(uint32_t numero_annonce, uint32_t rang, uint64_t position, uint8_t *tampon,
                                uint32_t taille)
{
    return tranche_pour_objet(numero_annonce, rang, position, tampon, taille);
}

// --- Fichier modifié ou créé ici : ce qui part vers son poste d'origine, une demande à la fois, d'un seul fil

static HANDLE reponse_renvoi;
static volatile LONG renvoi_attendu, etat_renvoi, rang_renvoi;

static uint32_t numero_de_renvoi(void)
{
    static uint32_t numero;
    return ++numero;
}

// Envoie la demande et attend sa réponse
static EtatRenvoi attendre_renvoi(uint16_t type, const uint8_t *message, uint32_t longueur, uint32_t numero)
{
    LONG reprises = InterlockedCompareExchange(&nb_reprises, 0, 0);
    ResetEvent(reponse_renvoi);
    InterlockedExchange(&renvoi_attendu, (LONG)numero);
    int recue = 0;
    if (!liaison_coupee() && envoyer_message(liaison, type, message, longueur)) {
        ULONGLONG debut = GetTickCount64();
        DWORD delai = InterlockedCompareExchange(&en_arret, 0, 0) ? DELAI_CONTENU_ARRET_MS : DELAI_CONTENU_MS;
        do
            recue = WaitForSingleObject(reponse_renvoi, 100) == WAIT_OBJECT_0;
        while (!recue && !liaison_coupee() && InterlockedCompareExchange(&nb_reprises, 0, 0) == reprises &&
               GetTickCount64() - debut < delai);
    }
    InterlockedExchange(&renvoi_attendu, 0);
    return recue ? (EtatRenvoi)InterlockedCompareExchange(&etat_renvoi, 0, 0) : RENVOI_LIAISON_COUPEE;
}

static EtatRenvoi renvoyer_tranche(const TrancheModifiee *tranche)
{
    static uint8_t message[TAILLE_ENTETE_TRANCHE_MODIFIEE + TAILLE_MAX_TRANCHE_MODIFIEE];
    TrancheModifiee t = *tranche;
    t.numero = numero_de_renvoi();
    ecrire_entete_tranche_modifiee(&t, message);
    memcpy(message + TAILLE_ENTETE_TRANCHE_MODIFIEE, t.octets, t.taille);
    return attendre_renvoi(MESSAGE_FICHIER_MODIFIE, message, TAILLE_ENTETE_TRANCHE_MODIFIEE + t.taille, t.numero);
}

static EtatRenvoi creer_la_bas(const ElementCree *element, uint32_t *rang)
{
    uint8_t message[TAILLE_MAX_ELEMENT_CREE];
    ElementCree e = *element;
    e.numero = numero_de_renvoi();
    size_t longueur = ecrire_element_cree(&e, message);
    EtatRenvoi etat = attendre_renvoi(MESSAGE_ELEMENT_CREE, message, (uint32_t)longueur, e.numero);
    *rang = (uint32_t)InterlockedCompareExchange(&rang_renvoi, 0, 0);
    return etat;
}

static EtatRenvoi deplacer_la_bas(const ElementDeplace *element)
{
    uint8_t message[TAILLE_MAX_ELEMENT_DEPLACE];
    ElementDeplace e = *element;
    e.numero = numero_de_renvoi();
    size_t longueur = ecrire_element_deplace(&e, message);
    return attendre_renvoi(MESSAGE_ELEMENT_DEPLACE, message, (uint32_t)longueur, e.numero);
}

static EtatRenvoi effacer_la_bas(const ElementEfface *element)
{
    uint8_t message[TAILLE_ELEMENT_EFFACE];
    ElementEfface e = *element;
    e.numero = numero_de_renvoi();
    ecrire_element_efface(&e, message);
    return attendre_renvoi(MESSAGE_ELEMENT_EFFACE, message, sizeof message, e.numero);
}

static const FournisseurPressePapiers FOURNISSEUR = { contenu_pour_windows, liste_pour_objet, tranche_pour_objet,
                                                      NULL, 0 };

// Contenus gardés des glissers de l'autre poste : seulement ceux de ce numéro, ou tous avec 0. Avec verrou_demandes.
static void oublier_contenus_glisser(uint32_t numero)
{
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++)
        if (!numero || contenus_glisser_gardes[i].numero_annonce == numero) {
            free(contenus_glisser_gardes[i].donnees);
            contenus_glisser_gardes[i] = (ContenuGarde){ 0 };
        }
}

// L'objet d'un glisser de l'autre poste n'est plus tenu par personne : l'autre poste cesse de servir ses contenus
static void glisser_libere(uint32_t numero)
{
    EnterCriticalSection(&verrou_demandes);
    oublier_contenus_glisser(numero);
    LeaveCriticalSection(&verrou_demandes);
    uint8_t message[TAILLE_LIBERATION_GLISSER];
    if (ecrire_liberation_glisser(numero, message, sizeof message))
        envoyer_message(liaison, MESSAGE_GLISSER_LIBERE, message, sizeof message);
    printf("Glisser n° %u : plus rien ne lit ses contenus ici\n", numero & ~NUMERO_GLISSER);
}

static const FournisseurPressePapiers FOURNISSEUR_GLISSER = { contenu_pour_windows, liste_pour_objet,
                                                              tranche_pour_objet, glisser_libere, 1 };

// --- L'autre poste a copié ou glisse : ses formats sont proposés ici, en rendu différé ou par l'objet de données

// Formats ordinaires de Windows qui donnent les formats annoncés
static int formats_windows(int nb_annonces, const char annonces[][TAILLE_MAX_NOM_FORMAT], UINT *formats)
{
    int n = 0;
    if (formats_contiennent(nb_annonces, annonces, FORMAT_TEXTE))
        formats[n++] = CF_UNICODETEXT;
    if (formats_contiennent(nb_annonces, annonces, FORMAT_HTML))
        formats[n++] = format_html;
    if (formats_contiennent(nb_annonces, annonces, FORMAT_RTF))
        formats[n++] = format_rtf;
    // Avant l'image en points : une cible qui sait lire l'image vectorielle la garde à toutes les tailles
    if (formats_contiennent(nb_annonces, annonces, FORMAT_SVG))
        formats[n++] = format_svg;
    if (formats_contiennent(nb_annonces, annonces, FORMAT_PNG)) {
        // Les programmes récents préfèrent le PNG, qui garde la transparence ; les autres prennent une image Windows
        formats[n++] = format_png;
        formats[n++] = CF_DIBV5;
        formats[n++] = CF_DIB;
    }
    return n;
}

// L'objet de données quitte le presse-papiers OLE, s'il y est encore
static void retirer_objet(void)
{
    if (!objet_courant)
        return;
    if (OleIsCurrentClipboard(objet_courant) == S_OK)
        OleSetClipboard(NULL);
    IDataObject_Release(objet_courant);
    objet_courant = NULL;
}

// Presse-papiers ouvert : la copie de l'autre poste est marquée ici comme elle l'est chez lui
static void marquer_confidentielle(void)
{
    const UINT marques[] = { marque_exclusion, marque_ignorer, marque_historique, marque_autres_appareils };
    for (int i = 0; i < (int)_countof(marques); i++) {
        // Quatre octets nuls : « non » pour les marques qui ont une valeur
        HGLOBAL valeur = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
        if (valeur && !SetClipboardData(marques[i], valeur))
            GlobalFree(valeur);
    }
}

// À l'arrêt : une copie confidentielle de l'autre poste, même déjà collée ici, ne reste pas. Le programme qui l'a faite ne
// pourrait plus l'effacer.
static void effacer_copie_confidentielle(void)
{
    AcquireSRWLockShared(&verrou);
    const int confidentielle = annonce_contient(&annonce_distante, FORMAT_CONFIDENTIEL);
    ReleaseSRWLockShared(&verrou);
    if (!confidentielle || !presse_papiers_a_nous() || !ouvrir_presse_papiers())
        return;
    if (presse_papiers_a_nous())
        EmptyClipboard();
    CloseClipboard();
}

static void proposer_annonce(const AnnoncePressePapiers *annonce)
{
    AcquireSRWLockExclusive(&verrou);
    annonce_distante = *annonce;
    ReleaseSRWLockExclusive(&verrou);
    oublier_contenus_gardes();
    InterlockedIncrement(&compteurs_presse_papiers.annonces_recues);
    int proposes = 0;
    char liste[160] = "";
    for (int i = 0; i < NB_FORMATS_TRANSPORTES; i++)
        if (annonce_contient(annonce, FORMATS[i])) {
            proposes++;
            strcat_s(liste, sizeof liste, liste[0] ? ", " : "");
            strcat_s(liste, sizeof liste, NOMS_FORMATS[i]);
        }
    // Rien de transportable : le contenu précédent de l'autre poste, s'il est encore proposé ici, n'est plus le sien.
    // Une copie faite ici entre-temps reste en place.
    if (!proposes && !presse_papiers_a_nous()) {
        printf("Presse-papiers : annonce n° %u reçue, rien de transportable\n", annonce->numero);
        return;
    }
    retirer_objet();
    UINT formats[MAX_FORMATS_PRESSE_PAPIERS];
    int nb_formats = formats_windows(annonce->nb_formats, annonce->formats, formats);
    if (annonce_contient(annonce, FORMAT_FICHIERS)) {
        // L'explorateur ne colle des fichiers absents du disque que par le presse-papiers OLE
        objet_courant = creer_objet_donnees(annonce->numero, formats, nb_formats, 1, &FOURNISSEUR);
        HRESULT resultat = objet_courant ? OleSetClipboard(objet_courant) : E_OUTOFMEMORY;
        printf("Presse-papiers : annonce n° %u reçue, %s%s\n", annonce->numero, liste,
               SUCCEEDED(resultat) ? "" : " (proposition impossible)");
        return;
    }
    if (!ouvrir_presse_papiers())
        return;
    EmptyClipboard();
    // La marque d'abord : une copie que Windows ne pourrait pas marquer n'est jamais proposée sans elle
    const int confidentielle = annonce_contient(annonce, FORMAT_CONFIDENTIEL);
    if (confidentielle)
        marquer_confidentielle();
    if (!confidentielle || IsClipboardFormatAvailable(marque_exclusion))
        for (int i = 0; i < nb_formats; i++)
            SetClipboardData(formats[i], NULL);
    CloseClipboard();
    printf("Presse-papiers : annonce n° %u reçue, %s%s\n", annonce->numero, proposes ? liste : "presse-papiers vidé",
           confidentielle ? " (copie confidentielle)" : "");
}

// Appelée pendant WM_RENDERFORMAT, presse-papiers déjà ouvert par celui qui colle
static void rendre_format(UINT format)
{
    AcquireSRWLockShared(&verrou);
    uint32_t numero = annonce_distante.numero;
    ReleaseSRWLockShared(&verrou);
    HGLOBAL global = contenu_pour_windows(numero, format);
    if (global && !SetClipboardData(format, global))
        GlobalFree(global);
}

// Ce poste s'arrête alors qu'il propose encore le contenu de l'autre : chaque format ordinaire est rendu
static void rendre_tous_les_formats(HWND f)
{
    if (!garder_a_l_arret || !OpenClipboard(f))
        return;
    if (GetClipboardOwner() == f) {
        UINT formats[] = { CF_UNICODETEXT, format_html, format_rtf, format_svg, format_png, CF_DIBV5, CF_DIB };
        for (size_t i = 0; i < sizeof formats / sizeof formats[0]; i++)
            if (IsClipboardFormatAvailable(formats[i]) && GetTickCount64() < limite_arret)
                rendre_format(formats[i]);
    }
    CloseClipboard();
}

// L'objet de données ne survit pas à l'arrêt : ses formats ordinaires sont rendus dans le presse-papiers, les
// fichiers sont perdus (leur contenu reste sur l'autre poste)
static void quitter_objet(void)
{
    if (!objet_courant || OleIsCurrentClipboard(objet_courant) != S_OK) {
        retirer_objet();
        return;
    }
    UINT formats[MAX_FORMATS_PRESSE_PAPIERS];
    HGLOBAL contenus[MAX_FORMATS_PRESSE_PAPIERS] = { 0 };
    int n = garder_a_l_arret ? formats_ordinaires_objet(objet_courant, formats, MAX_FORMATS_PRESSE_PAPIERS) : 0;
    AcquireSRWLockShared(&verrou);
    uint32_t numero = annonce_distante.numero;
    ReleaseSRWLockShared(&verrou);
    for (int i = 0; i < n && GetTickCount64() < limite_arret; i++)
        contenus[i] = contenu_pour_windows(numero, formats[i]);
    retirer_objet();
    if (n && OpenClipboard(fenetre)) {
        EmptyClipboard();
        for (int i = 0; i < n; i++)
            if (contenus[i] && !SetClipboardData(formats[i], contenus[i]))
                GlobalFree(contenus[i]);
        CloseClipboard();
    } else {
        for (int i = 0; i < n; i++)
            if (contenus[i])
                GlobalFree(contenus[i]);
    }
}

static LRESULT CALLBACK procedure_presse_papiers(HWND f, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CLIPBOARDUPDATE:
        annoncer();
        return 0;
    case WM_RENDERFORMAT:
        rendre_format((UINT)wparam);
        return 0;
    case WM_RENDERALLFORMATS:
        rendre_tous_les_formats(f);
        return 0;
    case MESSAGE_ANNONCE_RECUE:
        proposer_annonce((const AnnoncePressePapiers *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_DEMANDE_RECUE:
        fournir_contenu((const DemandeRecue *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_DEMANDE_FICHIER_RECUE:
        fournir_tranche((const DemandeFichier *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_PREPARER_GLISSER:
        return (LRESULT)preparer_glisser_ici((const PreparationGlisser *)lparam);
    case MESSAGE_FICHIER_MODIFIE_RECU:
        recevoir_modification((const uint8_t *)lparam, (size_t)wparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_CREATION_RECUE:
        recevoir_creation((const ElementCree *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_DEPLACEMENT_RECU:
        recevoir_deplacement((const ElementDeplace *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_EFFACEMENT_RECU:
        recevoir_effacement((const ElementEfface *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_GLISSER_LIBERE_RECU: {
        GlisserServi *g = glisser_servi((uint32_t)wparam);
        if (g) {
            cesser_de_servir(g, "plus rien ne les lit sur l'autre poste");
            InterlockedIncrement(&compteurs_presse_papiers.glissers_liberes);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == MINUTERIE_TENUE) {
            if (!retenter_tenues())
                KillTimer(f, wparam);
            return 0;
        }
        KillTimer(f, wparam);
        fermer_source(&fichiers_source);
        for (int i = 0; i < MAX_GLISSERS_SERVIS; i++)
            fermer_source(&glissers_servis[i].fichiers);
        for (int i = 0; i < nb_listes_envoyees; i++)
            fermer_source(&listes_envoyees[i].fichiers);
        return 0;
    case MESSAGE_TENUE_RECUE:
        tenir_pour_l_autre((const TenueOriginal *)lparam);
        free((void *)lparam);
        return 0;
    case MESSAGE_ORIGINAL_MODIFIE:
        signaler_original((uint32_t)wparam, (uint32_t)lparam);
        return 0;
    case MESSAGE_REANNONCER:
        redire_originaux();
        // Un renvoi interrompu par la coupure ne reprend pas
        abandonner_ecriture_source();
        if (annonce_en_retard)
            annoncer();
        return 0;
    case MESSAGE_ARRETER:
        garder_a_l_arret = (int)wparam;
        limite_arret = GetTickCount64() + DUREE_MAX_ARRET_MS;
        InterlockedExchange(&en_arret, 1);
        RemoveClipboardFormatListener(f);
        effacer_copie_confidentielle();
        quitter_objet();
        DestroyWindow(f);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(f, message, wparam, lparam);
}

static DWORD WINAPI faire_vivre_presse_papiers(LPVOID parametre)
{
    (void)parametre;
    // Presse-papiers OLE pour les fichiers ; les images passent par WIC, un composant COM
    HRESULT ole = OleInitialize(NULL);
    WNDCLASSW classe = { .lpfnWndProc = procedure_presse_papiers, .hInstance = GetModuleHandleW(NULL),
                         .lpszClassName = CLASSE_PRESSE_PAPIERS };
    RegisterClassW(&classe);
    fenetre = CreateWindowExW(0, CLASSE_PRESSE_PAPIERS, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, classe.hInstance,
                              NULL);
    if (fenetre && (FAILED(ole) || !AddClipboardFormatListener(fenetre))) {
        DestroyWindow(fenetre);
        fenetre = NULL;
    }
    SetEvent(fenetre_prete);
    if (fenetre) {
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    retirer_objet();
    oublier_contenus_gardes();
    EnterCriticalSection(&verrou_demandes);
    oublier_contenus_glisser(0);
    LeaveCriticalSection(&verrou_demandes);
    arreter_suivi_originaux();
    rendre_originaux();
    abandonner_ecriture_source();
    liberer_fichiers_source(&fichiers_source);
    for (int i = 0; i < MAX_GLISSERS_SERVIS; i++)
        vider_glisser_servi(&glissers_servis[i]);
    while (nb_listes_envoyees)
        oublier_plus_ancienne_liste();
    if (SUCCEEDED(ole))
        OleUninitialize();
    return 0;
}

int demarrer_presse_papiers(Liaison *l, const char *nom_autre_poste)
{
    liaison = l;
    nettoyer_fichiers_rapatries();
    InitializeCriticalSection(&verrou_demandes);
    fichiers_source.ouvert = INVALID_HANDLE_VALUE;
    for (int i = 0; i < MAX_GLISSERS_SERVIS; i++)
        glissers_servis[i].fichiers.ouvert = INVALID_HANDLE_VALUE;
    format_html = RegisterClipboardFormatW(L"HTML Format");
    format_rtf = RegisterClipboardFormatW(L"Rich Text Format");
    format_png = RegisterClipboardFormatW(L"PNG");
    format_svg = RegisterClipboardFormatW(L"image/svg+xml");
    marque_exclusion = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    marque_ignorer = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    marque_historique = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    marque_autres_appareils = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
    contenu_arrive = CreateEventW(NULL, TRUE, FALSE, NULL);
    fenetre_prete = CreateEventW(NULL, TRUE, FALSE, NULL);
    reponse_renvoi = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!contenu_arrive || !reponse_renvoi || !fenetre_prete || !format_html || !format_rtf || !format_png || !format_svg ||
        !marque_exclusion || !marque_ignorer || !marque_historique || !marque_autres_appareils)
        return 0;
    preparer_suivi_originaux(original_modifie);
    annoncer_tenues(annoncer_tenue_ici);
    annoncer_changements(&(ChangementsLaBas){ creer_la_bas, deplacer_la_bas, effacer_la_bas });
    fil = CreateThread(NULL, 0, faire_vivre_presse_papiers, NULL, 0, &identifiant_fil);
    if (!fil)
        return 0;
    WaitForSingleObject(fenetre_prete, INFINITE);
    if (!fenetre) {
        WaitForSingleObject(fil, INFINITE);
        CloseHandle(fil);
        fil = NULL;
        return 0;
    }
    preparer_fichiers_demande(nom_autre_poste, tranche_pour_objet, renvoyer_tranche);
    return 1;
}

void arreter_presse_papiers(int garder_contenu)
{
    if (!fil)
        return;
    PostMessageW(fenetre, MESSAGE_ARRETER, (WPARAM)garder_contenu, 0);
    // La dernière demande peut commencer juste avant la limite, puis attendre son délai
    WaitForSingleObject(fil, DUREE_MAX_ARRET_MS + DELAI_CONTENU_ARRET_MS + 3000);
    arreter_fichiers_demande();
    CloseHandle(fil);
    fil = NULL;
    fenetre = NULL;
}

void recevoir_message_presse_papiers(uint16_t type, const uint8_t *contenu, uint32_t longueur)
{
    if (!fil)
        return;
    if (type == MESSAGE_ANNONCE_PRESSE_PAPIERS) {
        AnnoncePressePapiers *annonce = malloc(sizeof *annonce);
        if (annonce && lire_annonce_presse_papiers(contenu, longueur, annonce) &&
            PostMessageW(fenetre, MESSAGE_ANNONCE_RECUE, 0, (LPARAM)annonce))
            return;
        free(annonce);
    } else if (type == MESSAGE_DEMANDE_PRESSE_PAPIERS) {
        DemandeRecue *recue = malloc(sizeof *recue);
        if (recue) {
            QueryPerformanceCounter(&recue->arrivee);
            if (lire_demande_presse_papiers(contenu, longueur, &recue->demande) &&
                PostMessageW(fenetre, MESSAGE_DEMANDE_RECUE, 0, (LPARAM)recue))
                return;
        }
        free(recue);
    } else if (type == MESSAGE_DEMANDE_FICHIER_PRESSE_PAPIERS) {
        DemandeFichier *demande = malloc(sizeof *demande);
        if (demande && lire_demande_fichier(contenu, longueur, demande) &&
            PostMessageW(fenetre, MESSAGE_DEMANDE_FICHIER_RECUE, 0, (LPARAM)demande))
            return;
        free(demande);
    } else if (type == MESSAGE_FICHIER_MODIFIE) {
        uint8_t *copie = malloc(longueur ? longueur : 1);
        if (copie) {
            memcpy(copie, contenu, longueur);
            if (PostMessageW(fenetre, MESSAGE_FICHIER_MODIFIE_RECU, (WPARAM)longueur, (LPARAM)copie))
                return;
        }
        free(copie);
    } else if (type == MESSAGE_ELEMENT_CREE) {
        ElementCree *e = malloc(sizeof *e);
        if (e && lire_element_cree(contenu, longueur, e) && PostMessageW(fenetre, MESSAGE_CREATION_RECUE, 0, (LPARAM)e))
            return;
        free(e);
    } else if (type == MESSAGE_ELEMENT_DEPLACE) {
        ElementDeplace *e = malloc(sizeof *e);
        if (e && lire_element_deplace(contenu, longueur, e) &&
            PostMessageW(fenetre, MESSAGE_DEPLACEMENT_RECU, 0, (LPARAM)e))
            return;
        free(e);
    } else if (type == MESSAGE_ELEMENT_EFFACE) {
        ElementEfface *e = malloc(sizeof *e);
        if (e && lire_element_efface(contenu, longueur, e) &&
            PostMessageW(fenetre, MESSAGE_EFFACEMENT_RECU, 0, (LPARAM)e))
            return;
        free(e);
    } else if (type == MESSAGE_ORIGINAL_TENU) {
        TenueOriginal *tenue = malloc(sizeof *tenue);
        if (tenue && lire_tenue_original(contenu, longueur, tenue) &&
            PostMessageW(fenetre, MESSAGE_TENUE_RECUE, 0, (LPARAM)tenue))
            return;
        free(tenue);
    } else if (type == MESSAGE_ORIGINAL_CHANGE) {
        VersionOriginal version;
        if (lire_version_original(contenu, longueur, &version))
            suivre_version_originale(&version);
    } else if (type == MESSAGE_REPONSE_RENVOI) {
        uint32_t numero, rang;
        EtatRenvoi etat;
        if (lire_reponse_renvoi(contenu, longueur, &numero, &etat, &rang) && numero &&
            (LONG)numero == InterlockedCompareExchange(&renvoi_attendu, 0, 0)) {
            InterlockedExchange(&etat_renvoi, (LONG)etat);
            InterlockedExchange(&rang_renvoi, (LONG)rang);
            SetEvent(reponse_renvoi);
        }
    } else if (type == MESSAGE_GLISSER_LIBERE) {
        uint32_t numero;
        if (lire_liberation_glisser(contenu, longueur, &numero))
            PostMessageW(fenetre, MESSAGE_GLISSER_LIBERE_RECU, (WPARAM)numero, 0);
    } else if (type == MESSAGE_CONTENU_PRESSE_PAPIERS) {
        MorceauPressePapiers morceau;
        if (!lire_contenu_presse_papiers(contenu, longueur, &morceau))
            return;
        AcquireSRWLockExclusive(&verrou);
        // Un morceau arrivé après le délai, ou d'une demande abandonnée, est ignoré
        if (morceau.numero_demande == demande_attendue && demande_attendue != 0 && !contenu_complet &&
            !contenu_indisponible) {
            dernier_morceau = GetTickCount64();
            if (morceau.etat == CONTENU_INDISPONIBLE) {
                contenu_indisponible = 1;
                SetEvent(contenu_arrive);
            } else {
                SuiteMorceau suite = ajouter_morceau(&contenu_en_cours, &morceau);
                if (suite == MORCEAU_DERNIER)
                    contenu_complet = 1;
                if (suite != MORCEAU_ATTENDU) {
                    // Refusé : la demande est abandonnée, ses morceaux suivants ignorés
                    if (suite == MORCEAU_REFUSE)
                        demande_attendue = 0;
                    SetEvent(contenu_arrive);
                }
            }
        }
        ReleaseSRWLockExclusive(&verrou);
    }
}

void suspendre_presse_papiers(uint64_t silence_ms)
{
    InterlockedExchange64(&muet_depuis, (LONG64)(GetTickCount64() - silence_ms));
    bloquer_fichiers_demande(1);
}

void reprendre_presse_papiers(void)
{
    InterlockedIncrement(&nb_reprises);
    InterlockedExchange64(&muet_depuis, 0);
    bloquer_fichiers_demande(0);
    if (fil)
        PostMessageW(fenetre, MESSAGE_REANNONCER, 0, 0);
}

uint32_t preparer_glisser(const uint8_t *contenus, size_t taille, DebutGlisser *debut)
{
    if (!fil || !contenus)
        return 0;
    PreparationGlisser preparation = { contenus, taille, debut };
    DWORD_PTR numero = 0;
    // Le parcours d'un gros dossier peut être long
    if (!SendMessageTimeoutW(fenetre, MESSAGE_PREPARER_GLISSER, 0, (LPARAM)&preparation, SMTO_NORMAL, 30000,
                             &numero))
        return 0;
    return (uint32_t)numero;
}

void noter_formats_glisser(const DebutGlisser *debut)
{
    AcquireSRWLockExclusive(&verrou);
    formats_glissers[prochain_formats_glisser] = *debut;
    prochain_formats_glisser = (prochain_formats_glisser + 1) % FORMATS_GLISSERS_NOTES;
    ReleaseSRWLockExclusive(&verrou);
}

void limiter_glissers_servis(int nombre)
{
    nb_places_glissers = nombre < 1 ? 1 : nombre > MAX_GLISSERS_SERVIS ? MAX_GLISSERS_SERVIS : nombre;
}

IDataObject *creer_objet_glisser(uint32_t numero)
{
    if (!(numero & NUMERO_GLISSER))
        return NULL;
    DebutGlisser debut = { 0 };
    AcquireSRWLockShared(&verrou);
    for (int i = 0; i < FORMATS_GLISSERS_NOTES; i++)
        if (formats_glissers[i].numero == numero)
            debut = formats_glissers[i];
    ReleaseSRWLockShared(&verrou);
    if (!debut.numero) {
        printf("Glisser n° %u : formats inconnus\n", numero & ~NUMERO_GLISSER);
        return NULL;
    }
    UINT formats[MAX_FORMATS_PRESSE_PAPIERS];
    int nb_formats = formats_windows(debut.nb_formats, debut.formats, formats);
    int avec_fichiers = formats_contiennent(debut.nb_formats, debut.formats, FORMAT_FICHIERS);
    return creer_objet_donnees(numero, formats, nb_formats, avec_fichiers, &FOURNISSEUR_GLISSER);
}
