#include "poste.h"

#include "montrer_fenetres.h"

#include "bascule_video.h"
#include "entrees_windows.h"
#include "fenetres_windows.h"
#include "glisser_windows.h"
#include "pourtour.h"
#include "tuiles.h"
#include "video.h"
#include "video_windows.h"
#include "pastilles_boutons.h"
#include "suivi_listes.h"

#include <dwmapi.h>
#include <stdlib.h>
#include <string.h>
#include <timeapi.h>

#define TAILLE_HISTORIQUE 64  // environ 0,3 s de relevés
#define DELAI_NOUVEL_ESSAI_MS 1000
#define PERIODE_RELEVE_MS 4
#define DELAI_FENETRE_ACTIVE_MS 250  // attente au plus d'une fenêtre active visible avant d'envoyer l'état
#define DELAI_RETOUR_REDEMANDE_MS 500
// Titre et icône changent rarement : ils sont relevés moins souvent que la position
#define PERIODE_IDENTITE_MS 250
#define PERIODE_ICONE_MS 1000
#define PERIODE_LISTE_MS 500
// Juste après son rétablissement, une fenêtre peut être capturée avant d'avoir été redessinée : l'image est presque
// noire (constaté avec gvim : 87 %, scénario retablir-gvim). Pendant ce délai, une telle image n'est pas envoyée si
// la dernière envoyée ne l'était pas : l'autre poste garde l'ancienne jusqu'à la suivante.
#define DELAI_APRES_RETABLISSEMENT_MS 500
#define PART_NOIRE_ECARTEE 80  // en pour cent

// Chaque fenêtre posée sur les écrans virtuels a sa propre capture, et garde le dernier contenu envoyé :
// on n'envoie ensuite que ses tuiles changées. Son contenu ne dépend pas de sa position : une fenêtre
// déplacée sans changer ne produit aucune image, seul l'état des fenêtres part.
typedef struct {
    uint64_t identifiant;
    CaptureFenetre *capture;
    uint8_t bords_capture[4];  // bords invisibles de la fenêtre à l'ouverture de sa capture
    uint8_t bords_releves[4];  // et au dernier relevé
    ULONGLONG prochain_essai;  // capture refusée par Windows : nouvel essai à cet instant
    uint8_t *image, *envoye;   // dernière image prise, et dernier contenu envoyé qui sert de référence
    size_t capacite_image, capacite_envoye;
    uint32_t largeur_envoyee, hauteur_envoyee;
    int contenu_envoye;  // l'autre poste a reçu au moins une image de cette fenêtre
    // Dernières zones relevées, différentes les unes des autres, pour retrouver où était la fenêtre
    // quand elle avait la taille de son image
    Zone historique[TAILLE_HISTORIQUE];
    int nb_historique, prochaine;
    int annonce_comptee;
    int vu;  // encore présente au dernier relevé
    // Identité et icône envoyées en dernier, pour ne les renvoyer que si elles changent
    IdentiteFenetre identite;
    int identite_envoyee, icone_envoyee;
    uint32_t empreinte_icone;
    uint32_t numero_liste;  // de la liste du bouton envoyée en dernier, 0 : aucune
    ULONGLONG prochaine_identite, prochaine_icone, prochaine_liste;
    int reduite;            // réduite au dernier relevé
    ULONGLONG retablie_a;  // instant où elle a cessé d'être réduite
    // Flux vidéo : son encodeur, à la taille de l'image, et s'il a déjà rendu un paquet. en_video : le dernier
    // contenu envoyé est une image du flux, avec perte ; il ne peut pas servir de référence aux tuiles.
    EncodeurVideo *encodeur;
    uint32_t largeur_video, hauteur_video;
    int en_video, paquet_rendu, video_impossible;
    BasculeVideo bascule;  // choix entre tuiles et vidéo, en mode VIDEO_AUTO
} FenetreSuivie;

// Ce que le fil d'envoi garde d'un tour à l'autre
typedef struct {
    FenetreSuivie fenetres[MAX_FENETRES];
    int nb_fenetres;
    uint8_t *message;
    size_t capacite_message;
    uint8_t *paquet;  // paquet rendu par un encodeur vidéo
    size_t capacite_paquet;
} EnvoiContenus;

static HANDLE fil_envoi = NULL;
static volatile LONG arret_capture = 0;
static EtatFenetres dernier_etat_envoye;
// Après une remise à niveau, l'autre poste montre peut-être des fenêtres parties depuis : l'état part même sans
// aucune fenêtre
static int etat_a_renvoyer = 0;
// Fenêtres annoncées en dernier à l'autre poste, lues aussi par le fil de réception : ses commandes ne visent
// qu'elles
static SRWLOCK verrou_montrees = SRWLOCK_INIT;
static uint64_t fenetres_montrees[MAX_FENETRES];
static uint32_t nb_fenetres_montrees = 0;
static PositionCurseur dernier_curseur_envoye = { 0, 0, 2 };  // 2 : valeur impossible, pour forcer le premier envoi
static HCURSOR derniere_forme_envoyee = NULL;
static volatile LONG64 position_rejouee = -1;
// Demandées à la reprise après une coupure : l'une au fil d'envoi, l'autre au fil principal (curseur)
static volatile LONG remise_demandee = 0, remise_curseur = 0;

// --- Paquets vidéo en attente chez l'autre poste
//
// Encoder toutes les images d'une fenêtre pour un poste trop lent remplirait sa file, et romprait le flux. Chaque paquet
// envoyé compte jusqu'à ce que l'autre annonce l'avoir traité ; d'ici là, les images en trop sont sautées avant l'encodage.
// Trois : un en train d'être décodé, un autre prêt, et un en route.
#define PAQUETS_VIDEO_EN_ATTENTE_MAX 3
// Sans nouvelle depuis ce délai, les réponses sont tenues pour perdues
#define DELAI_REPONSE_VIDEO_MS 2000
static SRWLOCK verrou_attentes = SRWLOCK_INIT;
static struct {
    uint64_t identifiant;
    int paquets;
    ULONGLONG depuis;  // dernière réponse, ou envoi du premier paquet en attente
} attentes_video[MAX_FENETRES];
static int nb_attentes_video = 0;

// Sous verrou_attentes ; -1 si aucun paquet n'est en attente
static int chercher_attente(uint64_t identifiant)
{
    for (int i = 0; i < nb_attentes_video; i++)
        if (attentes_video[i].identifiant == identifiant)
            return i;
    return -1;
}

static void compter_paquet_video(uint64_t identifiant)
{
    AcquireSRWLockExclusive(&verrou_attentes);
    int i = chercher_attente(identifiant);
    if (i < 0 && nb_attentes_video < MAX_FENETRES) {
        i = nb_attentes_video++;
        attentes_video[i].identifiant = identifiant;
        attentes_video[i].paquets = 0;
        attentes_video[i].depuis = GetTickCount64();
    }
    if (i >= 0)
        attentes_video[i].paquets++;
    ReleaseSRWLockExclusive(&verrou_attentes);
}

void noter_video_traitee(const uint8_t *contenu, uint32_t longueur)
{
    uint64_t identifiant;
    if (longueur != sizeof identifiant) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    memcpy(&identifiant, contenu, sizeof identifiant);
    AcquireSRWLockExclusive(&verrou_attentes);
    int i = chercher_attente(identifiant);
    if (i >= 0) {
        attentes_video[i].depuis = GetTickCount64();
        if (--attentes_video[i].paquets <= 0)
            attentes_video[i] = attentes_video[--nb_attentes_video];
    }
    ReleaseSRWLockExclusive(&verrou_attentes);
}

static int autre_poste_en_retard(uint64_t identifiant)
{
    int retard = 0;
    AcquireSRWLockExclusive(&verrou_attentes);
    int i = chercher_attente(identifiant);
    if (i >= 0 && GetTickCount64() - attentes_video[i].depuis >= DELAI_REPONSE_VIDEO_MS)
        attentes_video[i] = attentes_video[--nb_attentes_video];
    else if (i >= 0)
        retard = attentes_video[i].paquets >= PAQUETS_VIDEO_EN_ATTENTE_MAX;
    ReleaseSRWLockExclusive(&verrou_attentes);
    return retard;
}

static void oublier_attentes_video(void)
{
    AcquireSRWLockExclusive(&verrou_attentes);
    nb_attentes_video = 0;
    ReleaseSRWLockExclusive(&verrou_attentes);
}

static int agrandir(uint8_t **tampon, size_t *capacite, size_t taille)
{
    if (taille <= *capacite)
        return 1;
    uint8_t *agrandi = realloc(*tampon, taille);
    if (!agrandi)
        return 0;
    *tampon = agrandi;
    *capacite = taille;
    return 1;
}

static FenetreSuivie *trouver_fenetre_suivie(EnvoiContenus *e, uint64_t identifiant)
{
    for (int i = 0; i < e->nb_fenetres; i++)
        if (e->fenetres[i].identifiant == identifiant)
            return &e->fenetres[i];
    return NULL;
}

static FenetreSuivie *suivre_fenetre(EnvoiContenus *e, uint64_t identifiant)
{
    FenetreSuivie *trouvee = trouver_fenetre_suivie(e, identifiant);
    if (trouvee)
        return trouvee;
    if (e->nb_fenetres == MAX_FENETRES)
        return NULL;
    FenetreSuivie *s = &e->fenetres[e->nb_fenetres++];
    memset(s, 0, sizeof *s);
    s->identifiant = identifiant;
    return s;
}

static void noter_zone(FenetreSuivie *s, Zone zone)
{
    if (s->nb_historique &&
        zones_egales(s->historique[(s->prochaine + TAILLE_HISTORIQUE - 1) % TAILLE_HISTORIQUE], zone))
        return;
    s->historique[s->prochaine] = zone;
    s->prochaine = (s->prochaine + 1) % TAILLE_HISTORIQUE;
    if (s->nb_historique < TAILLE_HISTORIQUE)
        s->nb_historique++;
}

// L'image a du retard sur la fenêtre pendant un redimensionnement. La zone annoncée est donc celle qu'avait la
// fenêtre quand elle avait la taille de l'image : la plus récente des zones relevées de cette taille. Sans elle,
// un bord qu'on tire à gauche ou en haut décalerait le bord opposé du miroir.
static Zone zone_de_l_image(const FenetreSuivie *s, Zone actuelle)
{
    int32_t largeur = (int32_t)s->largeur_envoyee, hauteur = (int32_t)s->hauteur_envoyee;
    if (largeur_zone(actuelle) == largeur && hauteur_zone(actuelle) == hauteur)
        return actuelle;
    for (int k = 1; k <= s->nb_historique; k++) {
        Zone z = s->historique[(s->prochaine - k + TAILLE_HISTORIQUE) % TAILLE_HISTORIQUE];
        if (largeur_zone(z) == largeur && hauteur_zone(z) == hauteur)
            return z;
    }
    Zone coin_actuel = { actuelle.gauche, actuelle.haut, actuelle.gauche + largeur, actuelle.haut + hauteur };
    return coin_actuel;
}

static void fermer_capture_suivie(FenetreSuivie *s)
{
    if (!s->capture)
        return;
    noter_etape(FIL_ENVOI, "fermeture d'une capture");
    fermer_capture_fenetre(s->capture);
    s->capture = NULL;
    InterlockedDecrement(&poste.compteurs.captures_ouvertes);
}

static void fermer_encodeur(FenetreSuivie *s)
{
    fermer_encodeur_video(s->encodeur);
    s->encodeur = NULL;
    s->paquet_rendu = 0;
}

static void oublier_fenetre(FenetreSuivie *s)
{
    fermer_encodeur(s);
    fermer_capture_suivie(s);
    free(s->image);
    free(s->envoye);
}

// Ouvre la capture de la fenêtre si besoin. Renvoie 0 si Windows la refuse : on réessaiera plus tard.
static int preparer_capture(FenetreSuivie *s)
{
    if (s->capture)
        return 1;
    if (GetTickCount64() < s->prochain_essai)
        return 0;
    OptionsCaptureFenetre options = { 0 };
    noter_etape(FIL_ENVOI, "ouverture d'une capture");
    s->capture = ouvrir_capture_fenetre((HWND)(uintptr_t)s->identifiant, &options);
    if (!s->capture) {
        s->prochain_essai = GetTickCount64() + DELAI_NOUVEL_ESSAI_MS;
        InterlockedIncrement(&poste.compteurs.captures_refusees);
        journaliser("fenêtre %llx : capture refusée (0x%08lx)\n", (unsigned long long)s->identifiant,
                    (unsigned long)options.resultat);
        return 0;
    }
    InterlockedIncrement(&poste.compteurs.captures_ouvertes);
    journaliser("fenêtre %llx : capture ouverte, curseur retiré 0x%08lx, liseré retiré 0x%08lx\n",
                (unsigned long long)s->identifiant, (unsigned long)options.resultat_curseur,
                (unsigned long)options.resultat_liseret);
    return 1;
}

// Part de pixels presque noirs, en pour cent, relevée sur un pixel sur 8 dans chaque sens
static int part_noire(const uint8_t *image, uint32_t largeur, uint32_t hauteur)
{
    uint64_t noirs = 0, total = 0;
    for (uint32_t y = 0; y < hauteur; y += 8)
        for (uint32_t x = 0; x < largeur; x += 8, total++) {
            const uint8_t *p = image + ((size_t)y * largeur + x) * 4;
            noirs += p[0] < 16 && p[1] < 16 && p[2] < 16;
        }
    return total ? (int)(noirs * 100 / total) : 0;
}

// Image prise juste après le rétablissement de la fenêtre, avant qu'elle soit redessinée : presque noire alors que
// la dernière envoyée ne l'était pas
static int image_pas_encore_redessinee(const FenetreSuivie *s, uint32_t largeur, uint32_t hauteur)
{
    return s->retablie_a && GetTickCount64() - s->retablie_a < DELAI_APRES_RETABLISSEMENT_MS && s->envoye &&
           s->largeur_envoyee && part_noire(s->image, largeur, hauteur) >= PART_NOIRE_ECARTEE &&
           part_noire(s->envoye, s->largeur_envoyee, s->hauteur_envoyee) < PART_NOIRE_ECARTEE;
}

// Encode l'image prise dans le flux vidéo de la fenêtre, et en fait un message MESSAGE_VIDEO. L'encodeur est
// (re)créé à la taille de l'image : son premier paquet se décode seul. Renvoie la taille du message, 0 si
// l'encodeur n'a encore rien rendu, ou -1 si l'image doit partir en tuiles.
static long preparer_message_video(EnvoiContenus *e, FenetreSuivie *s, uint32_t largeur, uint32_t hauteur)
{
    if (s->encodeur && (s->largeur_video != largeur || s->hauteur_video != hauteur))
        fermer_encodeur(s);
    if (!s->encodeur) {
        noter_etape(FIL_ENVOI, "ouverture d'un encodeur vidéo");
        s->encodeur = ouvrir_encodeur_video(largeur, hauteur);
        if (!s->encodeur) {
            // Pas d'autre essai pour cette fenêtre : son contenu reste en tuiles
            s->video_impossible = 1;
            InterlockedIncrement(&poste.compteurs.encodeurs_video_en_echec);
            journaliser("fenêtre %llx : aucun encodeur vidéo utilisable, contenu en tuiles\n",
                        (unsigned long long)s->identifiant);
            return -1;
        }
        s->largeur_video = largeur;
        s->hauteur_video = hauteur;
        journaliser("fenêtre %llx : encodeur vidéo %ux%u (%s)\n", (unsigned long long)s->identifiant, largeur, hauteur,
                    decrire_encodeur_video(s->encodeur));
    }
    int cle;
    noter_etape(FIL_ENVOI, "encodage vidéo d'une image");
    long paquet = encoder_video(s->encodeur, s->image, (size_t)largeur * 4, &e->paquet, &e->capacite_paquet, &cle);
    if (paquet < 0) {
        s->video_impossible = 1;
        InterlockedIncrement(&poste.compteurs.encodeurs_video_en_echec);
        journaliser("fenêtre %llx : encodeur vidéo hors d'usage, contenu en tuiles\n",
                    (unsigned long long)s->identifiant);
        fermer_encodeur(s);
        return -1;
    }
    if (paquet == 0)
        return 0;
    // Un paquet perdu ici rendrait les suivants faux : le flux repartira d'un nouvel encodeur
    if (!agrandir(&e->message, &e->capacite_message, TAILLE_ENTETE_VIDEO + (size_t)paquet)) {
        fermer_encodeur(s);
        return -1;
    }
    EnteteVideo entete = { s->identifiant, largeur, hauteur, cle || !s->paquet_rendu ? VIDEO_CLE : 0 };
    ecrire_entete_video(&entete, e->message);
    memcpy(e->message + TAILLE_ENTETE_VIDEO, e->paquet, (size_t)paquet);
    s->paquet_rendu = 1;
    return TAILLE_ENTETE_VIDEO + paquet;
}

static int renvoyer_image_entiere(EnvoiContenus *e, FenetreSuivie *s);

// Windows retranche de chaque image les bords invisibles qu'avait la fenêtre à l'ouverture de la capture, même s'ils
// ont changé depuis (constaté, sonde_capture_agrandie) : agrandie ou rétablie, la fenêtre serait montrée décalée de 8
// points, et ses dernières lignes manqueraient. Sa capture est alors rouverte, une fois les nouveaux bords relevés
// deux fois de suite : le contour et le cadre étant lus l'un après l'autre, un relevé isolé peut être faux pendant un
// déplacement. Renvoie 0 tant que les images de la capture seraient décalées.
static int accorder_capture_aux_bords(FenetreSuivie *s, const uint8_t bords[4])
{
    int stables = memcmp(bords, s->bords_releves, sizeof s->bords_releves) == 0;
    memcpy(s->bords_releves, bords, sizeof s->bords_releves);
    if (s->capture && memcmp(bords, s->bords_capture, sizeof s->bords_capture) != 0) {
        if (!stables)
            return 0;
        journaliser("fenêtre %llx : bords changés, capture rouverte\n", (unsigned long long)s->identifiant);
        fermer_capture_suivie(s);
    }
    if (!s->capture)
        memcpy(s->bords_capture, bords, sizeof s->bords_capture);
    return 1;
}

// Tour sans image nouvelle, noté par la règle de bascule. Fenêtre en vidéo qui ne change plus : l'autre poste
// reçoit sa dernière image entière, nette, en tuiles. Renvoie 1 si elle est partie, 0 sinon, et -1 si la liaison
// est coupée.
static int revenir_si_immobile(EnvoiContenus *e, FenetreSuivie *s)
{
    if (poste.video != VIDEO_AUTO || !bascule_immobile(&s->bascule, GetTickCount64()) || !s->en_video)
        return 0;
    fermer_encodeur(s);
    s->en_video = 0;
    InterlockedIncrement(&poste.compteurs.retours_immobile);
    journaliser("fenêtre %llx : immobile, retour aux tuiles, image entière\n", (unsigned long long)s->identifiant);
    return renvoyer_image_entiere(e, s);
}

// Choisit le flux vidéo ou les tuiles pour l'image prise, selon le mode du poste
static int choisir_video(FenetreSuivie *s, uint32_t largeur, uint32_t hauteur, int transparente)
{
    if (transparente || s->video_impossible) {
        initialiser_bascule(&s->bascule);
        return 0;
    }
    if (poste.video == VIDEO_TOUJOURS)
        return 1;
    if (poste.video != VIDEO_AUTO)
        return 0;
    // La dernière image prise reste la référence, qu'elle soit partie en tuiles ou en vidéo
    const uint8_t *precedente =
        s->envoye && s->largeur_envoyee == largeur && s->hauteur_envoyee == hauteur ? s->envoye : NULL;
    uint32_t total;
    uint32_t changees = compter_tuiles_changees(s->image, precedente, largeur, hauteur, (size_t)largeur * 4, &total);
    int video = bascule_image(&s->bascule, GetTickCount64(), largeur, hauteur, changees, total);
    if (video && !s->en_video) {
        InterlockedIncrement(&poste.compteurs.passages_video);
        journaliser("fenêtre %llx : image qui change beaucoup, passage en flux vidéo\n",
                    (unsigned long long)s->identifiant);
    } else if (!video && s->en_video) {
        int redimensionnee = s->largeur_envoyee != largeur || s->hauteur_envoyee != hauteur;
        if (!redimensionnee)
            InterlockedIncrement(&poste.compteurs.retours_part_faible);
        journaliser("fenêtre %llx : %s, retour aux tuiles\n", (unsigned long long)s->identifiant,
                    redimensionnee ? "nouvelle taille" : "image qui change peu");
    }
    return video;
}

// Envoie l'image de la fenêtre si Windows en a livré une nouvelle. Renvoie 1 si une image est partie,
// 0 sinon, et -1 si la liaison est coupée.
static int envoyer_image_fenetre(EnvoiContenus *e, FenetreSuivie *s, const DescriptionFenetre *f)
{
    Compteurs *c = &poste.compteurs;
    if (!accorder_capture_aux_bords(s, f->bords) || !preparer_capture(s))
        return 0;
    // L'image reste dans la capture : la plus récente sera prise quand l'autre poste aura rattrapé son retard
    if (s->en_video && autre_poste_en_retard(s->identifiant)) {
        InterlockedIncrement(&c->attentes_video);
        return 0;
    }
    uint32_t largeur, hauteur;
    noter_etape(FIL_ENVOI, "prise d'une image");
    HRESULT hr = prendre_image_fenetre(s->capture, &s->image, &s->capacite_image, &largeur, &hauteur);
    if (FAILED(hr)) {
        // Capture perdue : elle sera rouverte, et tout le contenu repartira
        fermer_capture_suivie(s);
        s->largeur_envoyee = s->hauteur_envoyee = 0;
        s->prochain_essai = GetTickCount64() + DELAI_NOUVEL_ESSAI_MS;
        return 0;
    }
    if (hr != S_OK)
        return revenir_si_immobile(e, s);
    InterlockedIncrement64(&c->images_prises);
    if (largeur == 0 || hauteur == 0 || largeur > DIMENSION_MAX_IMAGE || hauteur > DIMENSION_MAX_IMAGE ||
        !agrandir(&e->message, &e->capacite_message, taille_max_message_image(largeur, hauteur)))
        return 0;
    // L'image n'est pas gardée comme référence : la prochaine sera comparée à la dernière envoyée
    if (image_pas_encore_redessinee(s, largeur, hauteur)) {
        journaliser("fenêtre %llx : image presque noire écartée après le rétablissement\n",
                    (unsigned long long)s->identifiant);
        return 0;
    }

    // L'autre poste dessine lui-même le liseré, les coins arrondis et l'ombre de ses miroirs : l'image part entièrement
    // opaque. Une fenêtre qui gère elle-même sa transparence part telle quelle, et l'autre poste la montre avec.
    int transparente = transparence_propre(s->image, largeur, hauteur, (size_t)largeur * 4);
    if (!transparente)
        remplacer_pourtour(s->image, largeur, hauteur, (size_t)largeur * 4);

    LARGE_INTEGER debut;
    QueryPerformanceCounter(&debut);
    // Le flux vidéo ne garde pas la transparence : une fenêtre transparente part toujours en tuiles
    long taille_video = -1;
    if (choisir_video(s, largeur, hauteur, transparente))
        taille_video = preparer_message_video(e, s, largeur, hauteur);
    uint16_t type = MESSAGE_IMAGE;
    uint32_t nb_tuiles = 0;
    size_t taille;
    if (taille_video >= 0) {
        type = MESSAGE_VIDEO;
        taille = (size_t)taille_video;
        s->en_video = 1;
        journaliser("fenêtre %llx en (%d,%d) %dx%d : image %ux%u, paquet vidéo de %zu octets\n",
                    (unsigned long long)s->identifiant, f->zone.gauche, f->zone.haut, largeur_zone(f->zone),
                    hauteur_zone(f->zone), largeur, hauteur, taille);
    } else {
        // Fenêtre nouvelle ou redimensionnée, ou dont l'autre poste montre une image du flux vidéo, avec perte :
        // tout son contenu part
        int reference_valable = !s->en_video && s->largeur_envoyee == largeur && s->hauteur_envoyee == hauteur;
        const uint8_t *reference = reference_valable ? s->envoye : NULL;
        if (s->en_video)
            fermer_encodeur(s);
        s->en_video = 0;
        taille = encoder_image(s->identifiant, s->image, reference, largeur, hauteur, (size_t)largeur * 4, e->message,
                               e->capacite_message, &nb_tuiles);
        journaliser("fenêtre %llx en (%d,%d) %dx%d : image %ux%u, %u tuile(s)\n", (unsigned long long)s->identifiant,
                    f->zone.gauche, f->zone.haut, largeur_zone(f->zone), hauteur_zone(f->zone), largeur, hauteur,
                    taille ? nb_tuiles : 0);
    }
    InterlockedAdd64(&c->duree_encodage_us, microsecondes_depuis(debut));

    // Cette image devient la référence ; l'ancienne référence servira de tampon à la prochaine image
    uint8_t *tampon = s->envoye;
    size_t capacite = s->capacite_envoye;
    s->envoye = s->image;
    s->capacite_envoye = s->capacite_image;
    s->image = tampon;
    s->capacite_image = capacite;
    s->largeur_envoyee = largeur;
    s->hauteur_envoyee = hauteur;
    if (!taille)
        return 0;

    QueryPerformanceCounter(&debut);
    noter_etape(FIL_ENVOI, "envoi d'une image");
    // Avant l'envoi : la réponse peut arriver aussitôt
    if (type == MESSAGE_VIDEO)
        compter_paquet_video(s->identifiant);
    if (!envoyer_message(poste.liaison, type, e->message, (uint32_t)taille))
        return -1;
    InterlockedAdd64(&c->duree_envoi_us, microsecondes_depuis(debut));
    InterlockedAdd64(&c->octets_envoyes, (LONG64)taille);
    InterlockedAdd64(&c->tuiles_envoyees, nb_tuiles);
    InterlockedIncrement(&c->images_envoyees);
    if (type == MESSAGE_VIDEO)
        InterlockedIncrement(&c->images_video);
    s->contenu_envoye = 1;
    if (poste.mesurer) {
        // Envoyée juste derrière l'image : son retour dit quand l'autre poste a fini d'appliquer l'image
        Mesure mesure = { (uint32_t)InterlockedIncrement(&c->mesures_envoyees), instant_mesure_us(), 0 };
        uint8_t message[TAILLE_MESURE];
        ecrire_mesure(&mesure, message, sizeof message);
        envoyer_message(poste.liaison, MESSAGE_MESURE, message, sizeof message);
    }
    return 1;
}

static uint32_t empreinte(const uint8_t *octets, size_t taille)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < taille; i++)
        h = (h ^ octets[i]) * 16777619u;
    return h;
}

// Envoie l'identité de la fenêtre à sa première apparition puis quand elle change, et de même son icône et la liste
// de son bouton si elle en a un dans la barre des tâches. Renvoie 0 si la liaison est coupée.
static int envoyer_identite_fenetre(FenetreSuivie *s)
{
    HWND fenetre = (HWND)(uintptr_t)s->identifiant;
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant >= s->prochaine_identite) {
        s->prochaine_identite = maintenant + PERIODE_IDENTITE_MS;
        static IdentiteFenetre relevee;
        static uint8_t tampon[TAILLE_MAX_IDENTITE_FENETRE];
        noter_etape(FIL_ENVOI, "relevé de l'identité d'une fenêtre");
        relever_identite_fenetre(fenetre, &relevee);
        if ((relevee.drapeaux & IDENTITE_BARRE_DES_TACHES) && pastille_sur_le_bouton(fenetre))
            relevee.drapeaux |= IDENTITE_PASTILLE;
        int changee = !s->identite_envoyee || relevee.drapeaux != s->identite.drapeaux ||
                      strcmp(relevee.titre, s->identite.titre) != 0 ||
                      strcmp(relevee.programme, s->identite.programme) != 0;
        size_t taille = changee ? ecrire_identite_fenetre(&relevee, tampon, sizeof tampon) : 0;
        if (taille) {
            if (!envoyer_message(poste.liaison, MESSAGE_IDENTITE_FENETRE, tampon, (uint32_t)taille))
                return 0;
            s->identite = relevee;
            s->identite_envoyee = 1;
            journaliser("fenêtre %llx : identité « %s » (%s)%s%s%s\n", (unsigned long long)s->identifiant,
                        relevee.titre, relevee.programme,
                        relevee.drapeaux & IDENTITE_BARRE_DES_TACHES ? ", bouton" : "",
                        relevee.drapeaux & IDENTITE_ELEVEE ? ", élevée" : "",
                        relevee.drapeaux & IDENTITE_PASTILLE ? ", pastille" : "");
        }
    }
    if (s->identite_envoyee && (s->identite.drapeaux & IDENTITE_BARRE_DES_TACHES) && maintenant >= s->prochaine_icone) {
        s->prochaine_icone = maintenant + PERIODE_ICONE_MS;
        static uint8_t tampon[TAILLE_ENTETE_ICONE + COTE_ICONE_ENVOYEE * COTE_ICONE_ENVOYEE * 4];
        static uint8_t pixels[COTE_ICONE_ENVOYEE * COTE_ICONE_ENVOYEE * 4];
        noter_etape(FIL_ENVOI, "relevé de l'icône d'une fenêtre");
        int trouvee = relever_icone_fenetre(fenetre, pixels);
        uint32_t e = trouvee ? empreinte(pixels, sizeof pixels) : 0;
        if (!s->icone_envoyee || e != s->empreinte_icone) {
            IconeFenetre icone = { s->identifiant, trouvee ? COTE_ICONE_ENVOYEE : 0 };
            size_t taille = ecrire_icone_fenetre(&icone, pixels, tampon, sizeof tampon);
            if (taille && !envoyer_message(poste.liaison, MESSAGE_ICONE_FENETRE, tampon, (uint32_t)taille))
                return 0;
            s->empreinte_icone = e;
            s->icone_envoyee = 1;
        }
    }
    if (s->identite_envoyee && (s->identite.drapeaux & IDENTITE_BARRE_DES_TACHES) && maintenant >= s->prochaine_liste) {
        s->prochaine_liste = maintenant + PERIODE_LISTE_MS;
        uint8_t *liste;
        size_t taille = prendre_liste_bouton(fenetre, &s->numero_liste, &liste);
        int partie = !taille || envoyer_message(poste.liaison, MESSAGE_LISTE_BOUTON, liste, (uint32_t)taille);
        free(liste);
        if (!partie)
            return 0;
    }
    return 1;
}

// Envoie les nouvelles images des fenêtres du relevé, et oublie les fenêtres qui n'y sont plus. Une fenêtre réduite
// n'a pas d'image : seule son identité part.
// Renvoie le nombre d'images envoyées, ou -1 si la liaison est coupée.
static int envoyer_images_du_tour(EnvoiContenus *e, const EtatFenetres *etat)
{
    int images = 0;
    for (int i = 0; i < e->nb_fenetres; i++)
        e->fenetres[i].vu = 0;
    for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
        FenetreSuivie *s = suivre_fenetre(e, etat->fenetres[i].identifiant);
        if (!s)
            continue;
        s->vu = 1;
        // L'identité précède la première image : l'autre poste connaît la fenêtre avant de la montrer
        if (!envoyer_identite_fenetre(s))
            return -1;
        int reduite = (etat->fenetres[i].drapeaux & FENETRE_REDUITE) != 0;
        if (s->reduite && !reduite)
            s->retablie_a = GetTickCount64();
        s->reduite = reduite;
        if (reduite)
            continue;
        noter_zone(s, etat->fenetres[i].zone);
        int envoyee = envoyer_image_fenetre(e, s, &etat->fenetres[i]);
        if (envoyee < 0)
            return -1;
        images += envoyee;
    }
    // Une fenêtre qui revient plus tard repartira d'une capture neuve, et tout son contenu sera envoyé
    int gardees = 0;
    for (int i = 0; i < e->nb_fenetres; i++) {
        if (e->fenetres[i].vu)
            e->fenetres[gardees++] = e->fenetres[i];
        else
            oublier_fenetre(&e->fenetres[i]);
    }
    e->nb_fenetres = gardees;
    return images;
}

// Ne garde, dans l'ordre d'empilement, que les fenêtres dont l'autre poste a déjà reçu le contenu : sinon il
// montrerait un miroir noir le temps que la première image arrive. Chacune est annoncée là où était son image.
static void preparer_annonce(EnvoiContenus *e, const EtatFenetres *releve, EtatFenetres *annonce)
{
    annonce->nb_fenetres = 0;
    for (uint32_t i = 0; i < releve->nb_fenetres; i++) {
        FenetreSuivie *s = trouver_fenetre_suivie(e, releve->fenetres[i].identifiant);
        if (!s || !s->contenu_envoye)
            continue;
        DescriptionFenetre *a = &annonce->fenetres[annonce->nb_fenetres++];
        a->identifiant = releve->fenetres[i].identifiant;
        a->zone = zone_de_l_image(s, releve->fenetres[i].zone);
        a->cadre = releve->fenetres[i].zone;
        a->forme = releve->fenetres[i].forme;
        a->drapeaux = releve->fenetres[i].drapeaux;
        memcpy(a->bords, releve->fenetres[i].bords, sizeof a->bords);
    }
}

// Compte, à sa première apparition dans l'état, chaque fenêtre annoncée avant que l'autre poste ait reçu son contenu
static void compter_annonces(EnvoiContenus *e, const EtatFenetres *etat)
{
    for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
        FenetreSuivie *s = trouver_fenetre_suivie(e, etat->fenetres[i].identifiant);
        if (!s || s->annonce_comptee)
            continue;
        s->annonce_comptee = 1;
        InterlockedIncrement(&poste.compteurs.fenetres_annoncees);
        if (!s->contenu_envoye) {
            InterlockedIncrement(&poste.compteurs.annonces_sans_contenu);
            journaliser("fenêtre %llx annoncée avant son premier contenu\n", (unsigned long long)s->identifiant);
        }
    }
}

// Bords droit et bas de chaque miroir tel que l'autre poste le montrera, comparés à ceux de la fenêtre relevée
static void mesurer_bords(EnvoiContenus *e, const EtatFenetres *releve, const EtatFenetres *annonce)
{
    for (uint32_t i = 0; i < annonce->nb_fenetres; i++) {
        const DescriptionFenetre *a = &annonce->fenetres[i];
        if (a->drapeaux & FENETRE_REDUITE)
            continue;
        FenetreSuivie *s = trouver_fenetre_suivie(e, a->identifiant);
        for (uint32_t j = 0; s && j < releve->nb_fenetres; j++) {
            if (releve->fenetres[j].identifiant != a->identifiant)
                continue;
            Zone reelle = releve->fenetres[j].zone;
            LONG ecart = (LONG)max(abs(a->zone.gauche + (int32_t)s->largeur_envoyee - reelle.droite),
                                   abs(a->zone.haut + (int32_t)s->hauteur_envoyee - reelle.bas));
            InterlockedAdd64(&poste.compteurs.cumul_ecarts_bord, ecart);
            InterlockedIncrement64(&poste.compteurs.mesures_bord);
            noter_maximum(&poste.compteurs.ecart_bord_max, ecart);
        }
    }
}

// Envoie l'état des fenêtres s'il a changé ou si des images viennent de partir : c'est lui qui déclenche le dessin
// des miroirs chez l'autre. Appelée seulement par le fil d'envoi. Renvoie 0 si la liaison est coupée.
static int envoyer_etat(const EtatFenetres *etat, int images_envoyees_avant)
{
    if (!images_envoyees_avant && !etat_a_renvoyer && etats_fenetres_egaux(etat, &dernier_etat_envoye))
        return 1;
    if (!memes_fenetres(etat, &dernier_etat_envoye)) {
        printf("Fenêtres sur les écrans virtuels : %u\n", etat->nb_fenetres);
        for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
            char nom[512];
            nommer_fenetre(etat->fenetres[i].identifiant, nom, sizeof nom);
            printf("  %s\n", nom);
        }
    }
    static uint8_t tampon[TAILLE_MAX_ETAT_FENETRES];
    size_t taille = ecrire_etat_fenetres(etat, tampon, sizeof tampon);
    if (!taille)
        return 1;
    if (!envoyer_message(poste.liaison, MESSAGE_ETAT_FENETRES, tampon, (uint32_t)taille))
        return 0;
    dernier_etat_envoye = *etat;
    etat_a_renvoyer = 0;
    AcquireSRWLockExclusive(&verrou_montrees);
    for (uint32_t i = 0; i < etat->nb_fenetres; i++)
        fenetres_montrees[i] = etat->fenetres[i].identifiant;
    nb_fenetres_montrees = etat->nb_fenetres;
    ReleaseSRWLockExclusive(&verrou_montrees);
    return 1;
}

int fenetre_montree(uint64_t identifiant)
{
    int montree = 0;
    AcquireSRWLockShared(&verrou_montrees);
    for (uint32_t i = 0; i < nb_fenetres_montrees && !montree; i++)
        montree = fenetres_montrees[i] == identifiant;
    ReleaseSRWLockShared(&verrou_montrees);
    return montree;
}

void remettre_a_niveau(void)
{
    InterlockedExchange(&remise_demandee, 1);
    InterlockedExchange(&remise_curseur, 1);
}

// Renvoie la dernière image prise de la fenêtre, entière : elle a pu changer pendant la coupure, puis ne plus
// bouger, et Windows ne livrerait alors plus de nouvelle image. Renvoie -1 si la liaison est coupée.
static int renvoyer_image_entiere(EnvoiContenus *e, FenetreSuivie *s)
{
    if (!s->envoye || !s->largeur_envoyee || !s->hauteur_envoyee)
        return 0;
    if (!agrandir(&e->message, &e->capacite_message, taille_max_message_image(s->largeur_envoyee, s->hauteur_envoyee)))
        return 0;
    uint32_t nb_tuiles;
    size_t taille = encoder_image(s->identifiant, s->envoye, NULL, s->largeur_envoyee, s->hauteur_envoyee,
                                  (size_t)s->largeur_envoyee * 4, e->message, e->capacite_message, &nb_tuiles);
    if (!taille)
        return 0;
    if (!envoyer_message(poste.liaison, MESSAGE_IMAGE, e->message, (uint32_t)taille))
        return -1;
    InterlockedAdd64(&poste.compteurs.octets_envoyes, (LONG64)taille);
    InterlockedIncrement(&poste.compteurs.images_envoyees);
    s->contenu_envoye = 1;
    return 1;
}

// Après une reprise, l'autre poste peut avoir manqué n'importe quel message : tout repart. Renvoie 0 si la liaison
// est de nouveau coupée.
static int remettre_envoi_a_niveau(EnvoiContenus *e)
{
    memset(&dernier_etat_envoye, 0, sizeof dernier_etat_envoye);
    etat_a_renvoyer = 1;
    oublier_attentes_video();
    int images = 0;
    for (int i = 0; i < e->nb_fenetres; i++) {
        FenetreSuivie *s = &e->fenetres[i];
        s->identite_envoyee = s->icone_envoyee = 0;
        s->numero_liste = 0;
        s->prochaine_identite = s->prochaine_icone = s->prochaine_liste = 0;
        // L'identité précède l'image, comme pour une fenêtre nouvelle
        if (!envoyer_identite_fenetre(s))
            return 0;
        // L'autre poste a pu perdre des paquets du flux vidéo : il repartira d'un nouvel encodeur. L'image entière
        // renvoyée, sans perte, sert de nouveau de référence aux tuiles.
        fermer_encodeur(s);
        s->en_video = 0;
        initialiser_bascule(&s->bascule);
        if (s->reduite)
            continue;
        int envoyee = renvoyer_image_entiere(e, s);
        if (envoyee < 0)
            return 0;
        images += envoyee;
    }
    printf("Remise à niveau de l'autre poste : %d fenêtre(s), %d image(s) entière(s) renvoyée(s)\n", e->nb_fenetres,
           images);
    return 1;
}

// La liaison est coupée : le fil attend la reprise (ou l'arrêt), qui demandera une remise à niveau
static void attendre_reprise(void)
{
    noter_attente(FIL_ENVOI);
    while (!InterlockedCompareExchange(&arret_capture, 0, 0) && !InterlockedCompareExchange(&remise_demandee, 0, 0))
        Sleep(50);
}

// Un seul fil envoie les images et l'état des fenêtres. À chaque tour, il relève les fenêtres, envoie celles dont
// Windows a livré une nouvelle image, puis l'état tiré du même relevé : l'autre poste redessine alors les miroirs
// ensemble.
// --- L'autre poste ne peut rien afficher (session verrouillée, bureau sécurisé)

static volatile LONG autre_sans_affichage = 0;

void noter_affichage_de_l_autre(int possible)
{
    LONG avant = InterlockedExchange(&autre_sans_affichage, !possible);
    if (avant != !possible)
        printf(possible ? "L'autre poste peut de nouveau afficher les fenêtres de ce poste\n"
                        : "L'autre poste ne peut plus afficher les fenêtres de ce poste : celles qui arriveront sur "
                          "ses écrans reviendront ici\n");
}

// Sur l'écran réel le plus proche, entière si elle y tient. Le cadre visible peut être plus petit que la fenêtre
// (bordures invisibles) : la fenêtre est décalée de ce qu'il faut au cadre.
static void ramener_fenetre(HWND fenetre, Zone cadre)
{
    const Positions *pos = positions();
    Position centre = { (cadre.gauche + cadre.droite) / 2, (cadre.haut + cadre.bas) / 2 };
    Position proche = ramener_dans_zones(centre, pos->zones_reelles, pos->nb_reels);
    Zone ecran = pos->zones_reelles[0];
    for (int i = 0; i < pos->nb_reels; i++)
        if (zone_contient(pos->zones_reelles[i], proche))
            ecran = pos->zones_reelles[i];
    int32_t largeur = cadre.droite - cadre.gauche, hauteur = cadre.bas - cadre.haut;
    int32_t x = max(ecran.gauche, min(cadre.gauche, ecran.droite - largeur));
    int32_t y = max(ecran.haut, min(cadre.haut, ecran.bas - hauteur));
    RECT fenetre_entiere;
    if (!GetWindowRect(fenetre, &fenetre_entiere))
        return;
    int32_t dx = x - cadre.gauche, dy = y - cadre.haut;
    if (IsZoomed(fenetre)) {
        // Agrandie : sa place d'origine passe sur cet écran, où elle est agrandie de nouveau
        WINDOWPLACEMENT place = { .length = sizeof place };
        if (GetWindowPlacement(fenetre, &place)) {
            OffsetRect(&place.rcNormalPosition, dx, dy);
            place.showCmd = SW_SHOWMAXIMIZED;
            SetWindowPlacement(fenetre, &place);
        }
    } else {
        // Asynchrone : une fenêtre qui ne répond plus ne bloque pas ce fil
        SetWindowPos(fenetre, NULL, fenetre_entiere.left + dx, fenetre_entiere.top + dy, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
    char nom[256];
    nommer_fenetre((uint64_t)(uintptr_t)fenetre, nom, sizeof nom);
    printf("L'autre poste ne peut rien afficher : fenêtre ramenée sur les écrans de ce poste : %s\n", nom);
}

static int64_t surface_dans(Zone cadre, const Zone *zones, int nombre)
{
    int64_t surface = 0;
    for (int k = 0; k < nombre; k++) {
        const Zone partie = intersection_zones(cadre, zones[k]);
        if (!zone_vide(partie))
            surface += (int64_t)(partie.droite - partie.gauche) * (partie.bas - partie.haut);
    }
    return surface;
}

// Comparée par surfaces : lâchée à cheval sur un bord extérieur, une fenêtre peut avoir son centre hors de tout écran
static int surtout_chez_l_autre(Zone cadre, const Positions *pos)
{
    return surface_dans(cadre, pos->zones_virtuelles, pos->nb_virtuels) >
           surface_dans(cadre, pos->zones_reelles, pos->nb_reels);
}

// Tant que l'autre ne peut rien afficher, les fenêtres qui arrivent sur ses écrans reviennent ici ; celles qui y
// étaient quand il a cessé d'afficher restent, elles réapparaîtront chez lui
static void ramener_les_arrivees(const EtatFenetres *etat)
{
    static uint64_t deja_la[MAX_FENETRES];
    static uint32_t nb_deja_la = 0;
    static int sans_affichage = 0;
    // Le déplacement demandé est asynchrone, et certaines fenêtres le font attendre (Directory Opus) : une fenêtre
    // ramenée n'est redemandée qu'après ce délai, si elle n'est toujours pas revenue
    static uint64_t ramenees[MAX_FENETRES];
    static ULONGLONG instants[MAX_FENETRES];
    ULONGLONG instant = GetTickCount64();
    int maintenant = InterlockedCompareExchange(&autre_sans_affichage, 0, 0) != 0;
    if (maintenant && !sans_affichage) {
        nb_deja_la = etat->nb_fenetres;
        for (uint32_t i = 0; i < etat->nb_fenetres; i++)
            deja_la[i] = etat->fenetres[i].identifiant;
    }
    sans_affichage = maintenant;
    // Pendant un geste, la fenêtre suit peut-être un glisser : elle reviendra à la fin
    if (!maintenant || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000))
        return;
    const Positions *pos = positions();
    for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
        const DescriptionFenetre *f = &etat->fenetres[i];
        int deja = 0;
        for (uint32_t k = 0; k < nb_deja_la && !deja; k++)
            deja = deja_la[k] == f->identifiant;
        if (deja || !surtout_chez_l_autre(f->cadre, pos))
            continue;
        int libre = -1, recente = 0;
        for (int k = 0; k < MAX_FENETRES && !recente; k++) {
            int perimee = instant - instants[k] >= DELAI_RETOUR_REDEMANDE_MS;
            recente = ramenees[k] == f->identifiant && !perimee;
            if (libre < 0 && (perimee || ramenees[k] == f->identifiant))
                libre = k;
        }
        if (recente)
            continue;
        ramener_fenetre((HWND)(uintptr_t)f->identifiant, f->cadre);
        if (libre >= 0) {
            ramenees[libre] = f->identifiant;
            instants[libre] = instant;
        }
    }
}

// Un écran réel est là où une zone publiée annonce un écran virtuel : Windows vient de déplacer les écrans, et les
// nouvelles places ne sont pas encore publiées. Sans aucun écran à cet endroit, la zone garde le bénéfice du doute.
static int zone_prise_par_un_ecran_reel(Zone zone)
{
    RECT r = { zone.gauche, zone.haut, zone.droite, zone.bas };
    MONITORINFOEXW ecran = { .cbSize = sizeof ecran };
    HMONITOR moniteur = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
    if (!moniteur || !GetMonitorInfoW(moniteur, (MONITORINFO *)&ecran))
        return 0;
    for (int i = 0; i < poste.nb_virtuels; i++)
        if (wcscmp(ecran.szDevice, poste.noms_virtuels[i]) == 0)
            return 0;
    return 1;
}

// Retire du relevé les fenêtres qui ne touchent aucun écran virtuel tel que Windows le place en ce moment
static void ecarter_les_ecrans_reels(EtatFenetres *etat, const Positions *pos)
{
    uint32_t gardees = 0;
    for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
        int montree = 0;
        for (int k = 0; k < pos->nb_virtuels && !montree; k++) {
            Zone partie = intersection_zones(etat->fenetres[i].zone, pos->zones_virtuelles[k]);
            montree = !zone_vide(partie) && !zone_prise_par_un_ecran_reel(partie);
        }
        if (montree)
            etat->fenetres[gardees++] = etat->fenetres[i];
    }
    etat->nb_fenetres = gardees;
}

// Pendant qu'une fenêtre active se ferme, elle peut être déjà cachée sans qu'une autre soit active (2 à 7 ms pour
// Firefox) : l'autre poste, qui doit alors choisir un autre miroir actif, ne saurait pas lequel. L'état attend donc
// qu'une fenêtre visible soit active, mais pas longtemps : il peut ne pas y en avoir (session verrouillée).
// active : fenêtre active juste avant le relevé ; elle doit l'être encore après, sinon il mélange deux moments.
static int etat_en_attente(HWND active)
{
    static ULONGLONG depuis = 0;
    DWORD masquee = 0;
    if (active && GetForegroundWindow() == active && IsWindowVisible(active) &&
        (FAILED(DwmGetWindowAttribute(active, DWMWA_CLOAKED, &masquee, sizeof masquee)) || !masquee)) {
        depuis = 0;
        return 0;
    }
    ULONGLONG maintenant = GetTickCount64();
    if (!depuis)
        depuis = maintenant;
    return maintenant - depuis < DELAI_FENETRE_ACTIVE_MS;
}

static DWORD WINAPI envoyer_contenus(LPVOID parametre)
{
    (void)parametre;
    static EnvoiContenus envoi;
    static EtatFenetres etat, annonce;
    while (!InterlockedCompareExchange(&arret_capture, 0, 0)) {
        if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0)) {
            // Écrans virtuels perdus : l'autre poste retire les miroirs, et tout lui sera renvoyé à leur retour
            if (annonce.nb_fenetres) {
                annonce.nb_fenetres = 0;
                envoyer_etat(&annonce, 0);
                InterlockedExchange(&remise_demandee, 1);
            }
            noter_attente(FIL_ENVOI);
            Sleep(50);
            continue;
        }
        if (InterlockedExchange(&remise_demandee, 0) && !remettre_envoi_a_niveau(&envoi)) {
            attendre_reprise();
            continue;
        }
        noter_etape(FIL_ENVOI, "relevé des fenêtres");
        const Positions *pos = positions();
        HWND active = GetForegroundWindow();
        inventorier_fenetres(pos->zones_virtuelles, pos->nb_virtuels, &etat);
        int en_attente = etat_en_attente(active);
        ecarter_les_ecrans_reels(&etat, pos);
        InterlockedIncrement64(&poste.compteurs.releves);
        ramener_les_arrivees(&etat);
        int images = envoyer_images_du_tour(&envoi, &etat);
        if (images < 0) {
            attendre_reprise();
            continue;
        }
        if (en_attente) {
            // Les images parties ne seront dessinées qu'avec l'état
            etat_a_renvoyer |= images > 0;
            Sleep(PERIODE_RELEVE_MS);
            continue;
        }
        preparer_annonce(&envoi, &etat, &annonce);
        compter_annonces(&envoi, &annonce);
        mesurer_bords(&envoi, &etat, &annonce);
        noter_etape(FIL_ENVOI, "envoi de l'état");
        if (!envoyer_etat(&annonce, images > 0)) {
            attendre_reprise();
            continue;
        }
        noter_etape(FIL_ENVOI, "pause entre deux relevés");
        Sleep(PERIODE_RELEVE_MS);
    }
    noter_attente(FIL_ENVOI);
    for (int i = 0; i < envoi.nb_fenetres; i++)
        oublier_fenetre(&envoi.fenetres[i]);
    free(envoi.message);
    free(envoi.paquet);
    return 0;
}

int demarrer_montrer_fenetres(void)
{
    HRESULT hr = demarrer_captures_fenetres();
    if (FAILED(hr)) {
        printf("Capture des fenêtres impossible (0x%08lx)\n", (unsigned long)hr);
        return 0;
    }
    // Sans cette autorisation, Windows encadre de jaune chaque fenêtre capturée
    int statut;
    hr = autoriser_capture_sans_liseret(&statut);
    if (statut != 4)
        printf("Capture sans liseré jaune non autorisée (0x%08lx, réponse %d)\n", (unsigned long)hr, statut);
    // Relevés rapprochés des fenêtres : par défaut, une attente dure au moins 15,6 ms
    timeBeginPeriod(1);
    InterlockedExchange(&arret_capture, 0);
    if (!demarrer_pastilles_boutons())
        printf("Pastilles des boutons de la barre des tâches : suivi impossible\n");
    if (!demarrer_listes_boutons())
        printf("Listes des boutons de la barre des tâches : suivi impossible\n");
    fil_envoi = CreateThread(NULL, 0, envoyer_contenus, NULL, 0, NULL);
    return fil_envoi != NULL;
}

void arreter_montrer_fenetres(void)
{
    if (!fil_envoi)
        return;
    InterlockedExchange(&arret_capture, 1);
    WaitForSingleObject(fil_envoi, 5000);
    CloseHandle(fil_envoi);
    fil_envoi = NULL;
    arreter_pastilles_boutons();
    arreter_listes_boutons();
    timeEndPeriod(1);
}

static LONG64 empaqueter_position(int32_t x, int32_t y)
{
    return (LONG64)(((uint64_t)(uint32_t)x << 32) | (uint32_t)y);
}

void noter_curseur_rejoue(int32_t x, int32_t y)
{
    InterlockedExchange64(&position_rejouee, empaqueter_position(x, y));
}

// Sur un écran virtuel, le curseur de ce poste est montré par l'autre, que ce soit l'utilisateur de ce poste ou
// celui de l'autre qui s'en serve : sa forme part chaque fois qu'elle change, à la taille prévue pour l'échelle
// de l'écran de l'autre qui l'affiche
static void envoyer_forme_curseur(Position position)
{
    static uint8_t pixels[COTE_MAX_CURSEUR * COTE_MAX_CURSEUR * 4];
    static uint8_t tampon[TAILLE_ENTETE_FORME_CURSEUR + sizeof pixels];
    int ecran = -1;
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels && ecran < 0; i++)
        if (zone_contient(pos->zones_virtuelles[i], position))
            ecran = i;
    CURSORINFO info = { .cbSize = sizeof info };
    if (ecran < 0 || !GetCursorInfo(&info) || !(info.flags & CURSOR_SHOWING) || !info.hCursor ||
        info.hCursor == derniere_forme_envoyee)
        return;
    FormeCurseur forme;
    UINT dpi = (UINT)(96 * pos->echelles_virtuelles[ecran] / 100);
    if (!lire_forme_curseur_windows(info.hCursor, dpi, &forme, pixels))
        return;
    size_t taille = ecrire_forme_curseur(&forme, pixels, tampon, sizeof tampon);
    if (taille && envoyer_message(poste.liaison, MESSAGE_FORME_CURSEUR, tampon, (uint32_t)taille))
        derniere_forme_envoyee = info.hCursor;
}

// Le curseur part à part : il ne dépend d'aucune image
void envoyer_curseur(void)
{
    if (!InterlockedCompareExchange(&poste.virtuels_prets, 0, 0))
        return;
    // Après une reprise, position et forme repartent même si elles n'ont pas changé
    if (InterlockedExchange(&remise_curseur, 0)) {
        dernier_curseur_envoye.visible = 2;
        derniere_forme_envoyee = NULL;
    }
    POINT p;
    GetCursorPos(&p);
    Position position = { p.x, p.y };
    PositionCurseur curseur = { p.x, p.y, 0 };
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels; i++)
        if (zone_contient(pos->zones_virtuelles[i], position))
            curseur.visible = 1;
    if (InterlockedCompareExchange64(&position_rejouee, 0, 0) == empaqueter_position(p.x, p.y))
        curseur.visible = 0;
    // Pendant un glisser de l'autre poste, le curseur d'ici suit sa souris, qui a déjà le sien. Il est souvent en retard
    // sur la dernière position rejouée : le montrer chez l'autre ferait un second curseur, à la traîne.
    if (glisser_de_l_autre_en_cours())
        curseur.visible = 0;
    // Mené par la souris de l'autre poste (fenêtre déplacée par un appui sur son miroir, par exemple), le curseur d'ici
    // ne fait que la suivre, souvent en retard, les déplacements étant retenus pendant celui d'une fenêtre. Montré, il
    // ramènerait la souris de l'autre en arrière ; celle-ci reprendrait la main sans cesse, et le geste finirait mal.
    if (curseur_mene_par_l_autre())
        curseur.visible = 0;
    if (!curseur.visible)
        curseur.x = curseur.y = 0;
    if (curseur.x != dernier_curseur_envoye.x || curseur.y != dernier_curseur_envoye.y ||
        curseur.visible != dernier_curseur_envoye.visible) {
        uint8_t tampon[TAILLE_CURSEUR];
        ecrire_curseur(&curseur, tampon, sizeof tampon);
        if (envoyer_message(poste.liaison, MESSAGE_CURSEUR, tampon, sizeof tampon))
            dernier_curseur_envoye = curseur;
    }
    envoyer_forme_curseur(position);
}

uint32_t instant_mesure_us(void)
{
    static LARGE_INTEGER frequence;
    if (!frequence.QuadPart)
        QueryPerformanceFrequency(&frequence);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    // En deux parties, pour ne pas déborder après des semaines de marche. Seules comptent les différences : le
    // nombre peut repartir de zéro.
    uint64_t f = (uint64_t)frequence.QuadPart, tops = (uint64_t)t.QuadPart;
    return (uint32_t)(tops / f * 1000000u + tops % f * 1000000u / f);
}

void noter_mesure_revenue(const Mesure *mesure)
{
    LONG aller_retour = (LONG)(((uint32_t)(instant_mesure_us() - mesure->instant_us) + 500u) / 1000u);
    InterlockedIncrement(&poste.compteurs.mesures_revenues);
    InterlockedAdd64(&poste.compteurs.cumul_aller_retour_ms, aller_retour);
    noter_maximum(&poste.compteurs.aller_retour_max_ms, aller_retour);
}
