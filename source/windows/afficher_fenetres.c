#include "poste.h"

#include "afficher_fenetres.h"

#include "entrees_windows.h"
#include "glisser_windows.h"
#include "inscription_listes.h"
#include "textes.h"
#include "tuiles.h"
#include "video.h"
#include "video_windows.h"
#include "zones_miroirs.h"

#include <stdlib.h>
#include <string.h>

// Flux vidéo reçus, un par fenêtre de l'autre poste, à la taille de sa fenêtre. Seul le fil des contenus s'en sert.
typedef struct {
    uint64_t identifiant;
    DecodeurVideo *decodeur;
    uint32_t largeur, hauteur;
} FluxRecu;
static FluxRecu flux_recus[MAX_FENETRES];
static int nb_flux_recus = 0;
static volatile LONG flux_ouverts = 0;  // nb_flux_recus, lisible par le fil de réception

// File du fil des contenus. La souris et le clavier de l'autre poste arrivent par la même liaison que les images :
// le fil de réception ne doit pas les faire attendre derrière un décodage (20 ms par image 1080p constatées sur A).
// Les paquets vidéo passent toujours par la file. Les tuiles aussi tant qu'un travail y attend ou s'y fait, pour ne
// pas être écrasées ensuite par une image vidéo plus ancienne ; sinon elles sont appliquées tout de suite.
#define CAPACITE_FILE_CONTENUS 64
typedef enum { TRAVAIL_TUILES, TRAVAIL_VIDEO, TRAVAIL_OUBLI } GenreTravail;
typedef struct {
    GenreTravail genre;
    uint8_t *contenu;  // copie du message ; pour un oubli, les identifiants des fenêtres présentes
    uint32_t longueur;
} Travail;
static Travail file_contenus[CAPACITE_FILE_CONTENUS];
static int tete_file = 0, nb_dans_file = 0, arret_contenus = 0;
static SRWLOCK verrou_file = SRWLOCK_INIT;
static CONDITION_VARIABLE file_garnie = CONDITION_VARIABLE_INIT;
static volatile LONG travaux_en_cours = 0;  // en file ou en train de se faire
static HANDLE fil_contenus = NULL;
// Fenêtres dont un paquet vidéo n'a pas trouvé de place dans la file : leur flux est rompu jusqu'au prochain paquet
// clé. Sous verrou_file.
static uint64_t flux_rompus[MAX_FENETRES];
static int nb_flux_rompus = 0;
static DWORD WINAPI faire_les_contenus(LPVOID parametre);

// Identité et icône reçues de chaque fenêtre de l'autre poste. Elles peuvent arriver avant l'état qui l'annonce ;
// une fenêtre absente de l'état reçu depuis DELAI_IDENTITE_ORPHELINE_MS est oubliée.
#define DELAI_IDENTITE_ORPHELINE_MS 10000
typedef struct {
    IdentiteFenetre identite;
    int identite_recue;
    uint16_t cote_icone;
    uint8_t *icone;  // cote_icone × cote_icone pixels BGRA
    ListeBouton *liste;  // de son bouton, NULL si rien n'a été reçu
    int liste_a_inscrire;  // changée depuis la dernière inscription
    ULONGLONG absente_depuis;
    int a_appliquer;  // identité ou icône changée depuis la dernière application à son miroir
} FenetreConnue;

static FenetreConnue fenetres_connues[MAX_FENETRES];
static int nb_fenetres_connues = 0;
static volatile LONG identites_a_appliquer = 0;

static Miroirs *miroirs = NULL;
// Curseur fabriqué à l'image de celui de l'autre poste, montré au-dessus des miroirs
static HCURSOR curseur_de_l_autre = NULL;
static SRWLOCK verrou_recu = SRWLOCK_INIT;
static EtatFenetres etat_recu;
static PositionCurseur curseur_recu;
static FormeCurseur forme_recue;
static uint8_t pixels_forme_recue[COTE_MAX_CURSEUR * COTE_MAX_CURSEUR * 4];
static volatile LONG notification_en_attente = 0;
static volatile LONG contenus_a_rafraichir = 0;
static volatile LONG etat_a_appliquer = 0, curseur_a_appliquer = 0, forme_a_appliquer = 0;
// Liaison coupée : les titres des miroirs le disent. Les titres réappliqués à la coupure et à la reprise sont écrits
// dans le journal, tels que Windows les relit.
static volatile LONG liaison_coupee = 0, titres_a_journaliser = 0, miroirs_a_compter = 0;

static FenetreConnue *fenetre_connue(uint64_t identifiant);
static void envoyer_commande(uint64_t identifiant, uint8_t commande, void *contexte);
static void notifier(void);

// Copie, sous le verrou, de ce qui a été reçu pour la fenêtre. Renvoie 0 si son identité n'est pas encore arrivée.
static int copier_fenetre_connue(uint64_t identifiant, IdentiteFenetre *identite, uint8_t *icone, uint16_t *cote)
{
    AcquireSRWLockShared(&verrou_recu);
    const FenetreConnue *f = fenetre_connue(identifiant);
    int connue = f && f->identite_recue;
    if (connue) {
        *identite = f->identite;
        *cote = f->icone ? f->cote_icone : 0;
        if (*cote)
            memcpy(icone, f->icone, (size_t)*cote * *cote * 4);
    }
    ReleaseSRWLockShared(&verrou_recu);
    return connue;
}

// Appelée par le fil principal, qui seul touche aux miroirs
static void appliquer_identite(HWND miroir, uint64_t identifiant)
{
    static IdentiteFenetre identite;
    static IdentiteMiroir pour_miroir;
    static uint8_t icone[COTE_MAX_ICONE * COTE_MAX_ICONE * 4];
    uint16_t cote;
    if (!copier_fenetre_connue(identifiant, &identite, icone, &cote))
        return;
    preparer_identite_miroir(&identite, poste.nom_de_l_autre, &pour_miroir);
    pour_miroir.liaison_coupee = InterlockedCompareExchange(&liaison_coupee, 0, 0) != 0;
    if (pour_miroir.liaison_coupee) {
        // Un titre trop long pour porter la mention reste entier : la pastille du bouton la dit aussi
        static WCHAR complet[_countof(pour_miroir.titre) + 100];
        composer_texte(complet, _countof(complet), "mirror.connection_lost", { "title", pour_miroir.titre });
        if (wcslen(complet) < _countof(pour_miroir.titre))
            wcscpy_s(pour_miroir.titre, _countof(pour_miroir.titre), complet);
    }
    appliquer_identite_miroir(miroir, &pour_miroir, icone, cote);
    static uint64_t dernier_identifiant = 0;
    static int dernier_message = 0;
    if (pour_miroir.message || (dernier_message && dernier_identifiant == identifiant))
        journaliser("pastille du miroir de %llx : %s\n", (unsigned long long)identifiant, couleur_pastille_miroir(miroir));
    dernier_identifiant = identifiant;
    dernier_message = pour_miroir.message;
}

// Donne à l'Explorateur les listes changées. Les fenêtres d'un même programme partagent un bouton, donc une liste : la
// dernière envoyée qui ne soit pas vide.
static void inscrire_listes_changees(void)
{
    static IdentiteMiroir pour_miroir;
    AcquireSRWLockExclusive(&verrou_recu);
    for (int i = 0; i < nb_fenetres_connues; i++) {
        FenetreConnue *f = &fenetres_connues[i];
        if (!f->liste_a_inscrire || !f->liste || !f->identite_recue || !(f->identite.drapeaux & IDENTITE_BARRE_DES_TACHES))
            continue;
        const FenetreConnue *choisie = f;
        for (int j = 0; j < nb_fenetres_connues; j++) {
            FenetreConnue *g = &fenetres_connues[j];
            if (!g->liste || !g->identite_recue || strcmp(g->identite.programme, f->identite.programme) != 0)
                continue;
            g->liste_a_inscrire = 0;
            if (g->liste->nb_elements && (!choisie->liste->nb_elements || g->liste->numero > choisie->liste->numero))
                choisie = g;
        }
        preparer_identite_miroir(&choisie->identite, poste.nom_de_l_autre, &pour_miroir);
        inscrire_liste_miroir(pour_miroir.application, choisie->liste, choisie->icone, choisie->icone ? choisie->cote_icone : 0);
    }
    ReleaseSRWLockExclusive(&verrou_recu);
}

void signaler_coupure_liaison(int coupee)
{
    InterlockedExchange(&liaison_coupee, coupee);
    if (coupee)
        relire_langue();
    AcquireSRWLockExclusive(&verrou_recu);
    for (int i = 0; i < nb_fenetres_connues; i++)
        fenetres_connues[i].a_appliquer = 1;
    // Le curseur de l'autre poste ne reste pas figé au-dessus des miroirs
    if (coupee)
        curseur_recu.visible = 0;
    ReleaseSRWLockExclusive(&verrou_recu);
    InterlockedExchange(&titres_a_journaliser, 1);
    InterlockedExchange(&identites_a_appliquer, 1);
    if (coupee)
        InterlockedExchange(&curseur_a_appliquer, 1);
    notifier();
}

static void preparer_miroir(HWND miroir, uint64_t identifiant, void *contexte)
{
    (void)contexte;
    appliquer_identite(miroir, identifiant);
}

static int miroir_avec_bouton(uint64_t identifiant, void *contexte)
{
    (void)contexte;
    AcquireSRWLockShared(&verrou_recu);
    const FenetreConnue *f = fenetre_connue(identifiant);
    int bouton = f && f->identite_recue && (f->identite.drapeaux & IDENTITE_BARRE_DES_TACHES);
    ReleaseSRWLockShared(&verrou_recu);
    return bouton;
}

// --- Zones des miroirs envoyées à l'autre poste (MESSAGE_ZONES_MIROIRS). Relevées à intervalle court plutôt que
// suivies par les événements de Windows : tout compte (déplacement, ordre, apparition, masquage d'une fenêtre devant
// un miroir), et le relevé coûte peu.

#define PERIODE_ZONES_MS 8
static HANDLE fil_zones = NULL;
static volatile LONG arret_zones = 0, zones_a_renvoyer = 0;

static DWORD WINAPI relever_zones(LPVOID parametre)
{
    (void)parametre;
    static Zone zones[MAX_ZONES_MIROIRS], envoyees[MAX_ZONES_MIROIRS];
    static uint8_t message[TAILLE_MAX_ZONES_MIROIRS];
    int nb_envoyees = -1, debordement_signale = 0;
    while (!InterlockedCompareExchange(&arret_zones, 0, 0)) {
        Sleep(PERIODE_ZONES_MS);
        int nb = calculer_zones_miroirs(zones, MAX_ZONES_MIROIRS);
        if (nb < 0) {
            // Trop de morceaux : sans zones, les gestes de l'autre sur ces miroirs viennent ici, et tombent sur eux
            if (!debordement_signale)
                printf("Zones des miroirs : plus de %d rectangles, aucune envoyée\n", MAX_ZONES_MIROIRS);
            debordement_signale = 1;
            nb = 0;
        } else {
            debordement_signale = 0;
        }
        int forcer = InterlockedExchange(&zones_a_renvoyer, 0) != 0;
        if (!forcer && nb == nb_envoyees && !memcmp(zones, envoyees, (size_t)nb * sizeof *zones))
            continue;
        size_t taille = ecrire_zones_miroirs(zones, (uint32_t)nb, message, sizeof message);
        if (taille && envoyer_message(poste.liaison, MESSAGE_ZONES_MIROIRS, message, (uint32_t)taille)) {
            memcpy(envoyees, zones, (size_t)nb * sizeof *zones);
            nb_envoyees = nb;
            InterlockedIncrement(&poste.compteurs.zones_envoyees);
        }
    }
    return 0;
}

void renvoyer_zones_miroirs(void)
{
    InterlockedExchange(&zones_a_renvoyer, 1);
}

// Miroir activé parce que sa fenêtre d'origine l'est déjà : l'autre poste n'a pas à l'activer de nouveau, ce qui la
// rétablirait si elle vient d'être réduite là-bas
#define DELAI_ORIGINE_DEJA_ACTIVE_MS 1000
static HWND origine_deja_active = NULL;
static ULONGLONG origine_active_depuis = 0;

// Une fenêtre devient active sur l'autre poste pendant que la souris d'ici est sur ses écrans :
// c'est l'utilisateur d'ici qui l'a activée (par la barre des tâches de là-bas, par exemple), et son clavier y est déjà.
// Son miroir devient actif ici aussi. Sinon, la fenêtre active d'ici le reste :
// l'utilisateur de l'autre poste ne prend pas le clavier de celui-ci.
static void activer_miroir_de_l_origine(HWND miroir)
{
    if (!souris_d_ici_chez_l_autre() || GetForegroundWindow() == miroir)
        return;
    origine_deja_active = miroir;
    origine_active_depuis = GetTickCount64();
    activer_fenetre(miroir);
    // Passé devant sa cible en s'activant : elle revient tout de suite devant lui
    aligner_cibles();
}

int demarrer_afficher_fenetres(HINSTANCE instance)
{
    miroirs = creer_miroirs(instance);
    if (!miroirs)
        return 0;
    PreparationMiroirs preparation = { preparer_miroir, miroir_avec_bouton, envoyer_commande, NULL,
                                       activer_miroir_de_l_origine };
    definir_preparation_miroirs(miroirs, &preparation);
    if (!demarrer_inscription_listes())
        printf("Listes des boutons des miroirs : inscription impossible\n");
    arret_contenus = 0;
    fil_contenus = CreateThread(NULL, 0, faire_les_contenus, NULL, 0, NULL);
    // Sur une seule machine, les deux rôles ont la même souris : rien à décider à la place de l'autre
    if (!poste.meme_machine) {
        InterlockedExchange(&arret_zones, 0);
        fil_zones = CreateThread(NULL, 0, relever_zones, NULL, 0, NULL);
    }
    return 1;
}

void arreter_afficher_fenetres(void)
{
    if (fil_zones) {
        InterlockedExchange(&arret_zones, 1);
        WaitForSingleObject(fil_zones, 2000);
        CloseHandle(fil_zones);
        fil_zones = NULL;
    }
    // Le fil de réception est arrêté : plus rien n'arrive dans la file. Le fil des contenus la vide, puis s'arrête,
    // et ses flux vidéo sont libres.
    if (fil_contenus) {
        AcquireSRWLockExclusive(&verrou_file);
        arret_contenus = 1;
        ReleaseSRWLockExclusive(&verrou_file);
        WakeConditionVariable(&file_garnie);
        WaitForSingleObject(fil_contenus, 5000);
        CloseHandle(fil_contenus);
        fil_contenus = NULL;
    }
    nb_flux_rompus = 0;
    for (int i = 0; i < nb_flux_recus; i++)
        fermer_decodeur_video(flux_recus[i].decodeur);
    nb_flux_recus = 0;
    InterlockedExchange(&flux_ouverts, 0);
    if (miroirs)
        detruire_miroirs(miroirs);
    miroirs = NULL;
    arreter_inscription_listes();
    AcquireSRWLockExclusive(&verrou_recu);
    for (int i = 0; i < nb_fenetres_connues; i++) {
        free(fenetres_connues[i].icone);
        free(fenetres_connues[i].liste);
    }
    nb_fenetres_connues = 0;
    ReleaseSRWLockExclusive(&verrou_recu);
    if (curseur_de_l_autre)
        DestroyCursor(curseur_de_l_autre);
    curseur_de_l_autre = NULL;
}

static void notifier(void)
{
    if (!InterlockedExchange(&notification_en_attente, 1))
        PostMessageW(poste.pilotage, MESSAGE_RECU, 0, 0);
}

static void appliquer_tuiles(const uint8_t *contenu, uint32_t longueur)
{
    uint64_t identifiant;
    uint32_t largeur, hauteur;
    if (!lire_entete_image(contenu, longueur, &identifiant, &largeur, &hauteur)) {
        printf("Image refusée : en-tête invalide\n");
        return;
    }
    size_t pas;
    LARGE_INTEGER debut;
    QueryPerformanceCounter(&debut);
    uint8_t *pixels = commencer_ecriture_contenu(miroirs, identifiant, largeur, hauteur, &pas);
    int appliquee = pixels && appliquer_image(contenu, longueur, pixels, pas);
    terminer_ecriture_contenu(miroirs);
    InterlockedAdd64(&poste.compteurs.duree_application_us, microsecondes_depuis(debut));
    if (!appliquee) {
        printf("Image refusée : contenu invalide\n");
        return;
    }
    InterlockedIncrement(&poste.compteurs.images_recues);
    InterlockedExchange64(&poste.compteurs.instant_derniere_image, (LONG64)GetTickCount64());
    // Pas de dessin ici : l'état qui suit les images du même tour déplace et redessine les miroirs ensemble
    InterlockedExchange(&contenus_a_rafraichir, 1);
}

static FluxRecu *flux_recu(uint64_t identifiant)
{
    for (int i = 0; i < nb_flux_recus; i++)
        if (flux_recus[i].identifiant == identifiant)
            return &flux_recus[i];
    return NULL;
}

static void oublier_flux(FluxRecu *f)
{
    fermer_decodeur_video(f->decodeur);
    *f = flux_recus[--nb_flux_recus];
    InterlockedDecrement(&flux_ouverts);
}

// Sous verrou_file
static int chercher_flux_rompu(uint64_t identifiant)
{
    for (int i = 0; i < nb_flux_rompus; i++)
        if (flux_rompus[i] == identifiant)
            return i;
    return -1;
}

// Un paquet clé répare un flux rompu ; un autre paquet d'un flux rompu est écarté. Renvoie 1 s'il est à décoder.
static int paquet_a_decoder(const EnteteVideo *entete)
{
    AcquireSRWLockExclusive(&verrou_file);
    int i = chercher_flux_rompu(entete->identifiant);
    if (i >= 0 && (entete->drapeaux & VIDEO_CLE))
        flux_rompus[i] = flux_rompus[--nb_flux_rompus];
    int a_decoder = i < 0 || (entete->drapeaux & VIDEO_CLE);
    ReleaseSRWLockExclusive(&verrou_file);
    return a_decoder;
}

// Le flux d'une fenêtre (re)commence à chaque paquet clé, avec un nouveau décodeur : la fenêtre a pu changer de
// taille, ou l'autre poste repartir d'un nouvel encodeur. Un paquet qui n'est pas clé ne se décode qu'à la suite
// du flux en cours.
static void decoder_paquet(const uint8_t *contenu, uint32_t longueur)
{
    EnteteVideo entete;
    const uint8_t *paquet;
    size_t taille;
    if (!lire_entete_video(contenu, longueur, &entete, &paquet, &taille)) {
        printf("Paquet vidéo refusé : en-tête invalide\n");
        return;
    }
    if (!paquet_a_decoder(&entete)) {
        InterlockedIncrement(&poste.compteurs.paquets_video_ecartes);
        return;
    }
    LARGE_INTEGER debut;
    QueryPerformanceCounter(&debut);
    FluxRecu *f = flux_recu(entete.identifiant);
    if (entete.drapeaux & VIDEO_CLE) {
        if (f)
            oublier_flux(f);
        f = NULL;
        DecodeurVideo *decodeur = nb_flux_recus < MAX_FENETRES ? ouvrir_decodeur_video(entete.largeur, entete.hauteur)
                                                               : NULL;
        if (decodeur) {
            f = &flux_recus[nb_flux_recus++];
            *f = (FluxRecu){ entete.identifiant, decodeur, entete.largeur, entete.hauteur };
            InterlockedIncrement(&flux_ouverts);
        } else {
            printf("Décodeur vidéo impossible à créer : fenêtre %llx\n", (unsigned long long)entete.identifiant);
        }
    }
    if (!f || f->largeur != entete.largeur || f->hauteur != entete.hauteur) {
        InterlockedIncrement(&poste.compteurs.paquets_video_ecartes);
        return;
    }
    LARGE_INTEGER etape;
    QueryPerformanceCounter(&etape);
    int prete = decoder_video(f->decodeur, paquet, taille);
    InterlockedAdd64(&poste.compteurs.duree_decodage_us, microsecondes_depuis(etape));
    if (!prete) {
        InterlockedAdd64(&poste.compteurs.duree_application_us, microsecondes_depuis(debut));
        return;
    }
    size_t pas;
    uint8_t *pixels = commencer_ecriture_contenu(miroirs, entete.identifiant, entete.largeur, entete.hauteur, &pas);
    QueryPerformanceCounter(&etape);
    if (pixels)
        copier_image_decodee(f->decodeur, pixels, pas);
    InterlockedAdd64(&poste.compteurs.duree_conversion_us, microsecondes_depuis(etape));
    terminer_ecriture_contenu(miroirs);
    InterlockedAdd64(&poste.compteurs.duree_application_us, microsecondes_depuis(debut));
    if (!pixels)
        return;
    InterlockedIncrement(&poste.compteurs.images_recues);
    InterlockedIncrement(&poste.compteurs.images_video_recues);
    InterlockedExchange64(&poste.compteurs.instant_derniere_image, (LONG64)GetTickCount64());
    InterlockedExchange(&contenus_a_rafraichir, 1);
}

// Ferme les flux des fenêtres absentes de l'état : elles ne sont plus suivies par l'autre poste, leur flux
// repartira d'un paquet clé
static void oublier_flux_absents(const uint64_t *presentes, uint32_t nombre)
{
    for (int i = nb_flux_recus - 1; i >= 0; i--) {
        int presente = 0;
        for (uint32_t k = 0; k < nombre && !presente; k++)
            presente = presentes[k] == flux_recus[i].identifiant;
        if (!presente)
            oublier_flux(&flux_recus[i]);
    }
}

// Met un travail dans la file, avec une copie du contenu. Renvoie 0 si la file est pleine ou la mémoire manque.
static int deposer_travail(GenreTravail genre, const uint8_t *contenu, uint32_t longueur)
{
    uint8_t *copie = malloc(longueur ? longueur : 1);
    if (!copie)
        return 0;
    memcpy(copie, contenu, longueur);
    AcquireSRWLockExclusive(&verrou_file);
    int depose = nb_dans_file < CAPACITE_FILE_CONTENUS && fil_contenus;
    if (depose) {
        file_contenus[(tete_file + nb_dans_file++) % CAPACITE_FILE_CONTENUS] = (Travail){ genre, copie, longueur };
        InterlockedIncrement(&travaux_en_cours);
        // Seul le fil de réception écrit ce maximum
        if (nb_dans_file > poste.compteurs.attente_max_contenus)
            InterlockedExchange(&poste.compteurs.attente_max_contenus, nb_dans_file);
    }
    ReleaseSRWLockExclusive(&verrou_file);
    WakeConditionVariable(&file_garnie);
    if (!depose)
        free(copie);
    return depose;
}

// L'autre poste attend cette réponse, que le paquet ait été montré ou écarté, pour en envoyer d'autres
static void annoncer_video_traitee(const uint8_t *contenu, uint32_t longueur)
{
    EnteteVideo entete;
    const uint8_t *paquet;
    size_t taille;
    if (poste.liaison && lire_entete_video(contenu, longueur, &entete, &paquet, &taille))
        envoyer_message(poste.liaison, MESSAGE_VIDEO_TRAITEE, (const uint8_t *)&entete.identifiant,
                        sizeof entete.identifiant);
}

static DWORD WINAPI faire_les_contenus(LPVOID parametre)
{
    (void)parametre;
    for (;;) {
        AcquireSRWLockExclusive(&verrou_file);
        while (!nb_dans_file && !arret_contenus)
            SleepConditionVariableSRW(&file_garnie, &verrou_file, INFINITE, 0);
        if (!nb_dans_file) {
            ReleaseSRWLockExclusive(&verrou_file);
            break;
        }
        Travail t = file_contenus[tete_file];
        tete_file = (tete_file + 1) % CAPACITE_FILE_CONTENUS;
        nb_dans_file--;
        ReleaseSRWLockExclusive(&verrou_file);
        if (t.genre == TRAVAIL_TUILES)
            appliquer_tuiles(t.contenu, t.longueur);
        else if (t.genre == TRAVAIL_VIDEO) {
            decoder_paquet(t.contenu, t.longueur);
            annoncer_video_traitee(t.contenu, t.longueur);
        } else
            oublier_flux_absents((const uint64_t *)t.contenu, t.longueur / sizeof(uint64_t));
        free(t.contenu);
        InterlockedDecrement(&travaux_en_cours);
        // L'état qui accompagnait cette image a pu être appliqué avant elle : le fil principal redessine
        if (t.genre != TRAVAIL_OUBLI)
            notifier();
    }
    return 0;
}

void recevoir_image(const uint8_t *contenu, uint32_t longueur)
{
    if (InterlockedCompareExchange(&travaux_en_cours, 0, 0) > 0 && deposer_travail(TRAVAIL_TUILES, contenu, longueur))
        return;
    appliquer_tuiles(contenu, longueur);
}

void recevoir_video(const uint8_t *contenu, uint32_t longueur)
{
    if (deposer_travail(TRAVAIL_VIDEO, contenu, longueur))
        return;
    // Plus de place : ce paquet perdu rendrait les suivants faux, le flux attend son prochain paquet clé
    EnteteVideo entete;
    const uint8_t *paquet;
    size_t taille;
    if (lire_entete_video(contenu, longueur, &entete, &paquet, &taille)) {
        AcquireSRWLockExclusive(&verrou_file);
        int nouveau = chercher_flux_rompu(entete.identifiant) < 0 && nb_flux_rompus < MAX_FENETRES;
        if (nouveau)
            flux_rompus[nb_flux_rompus++] = entete.identifiant;
        ReleaseSRWLockExclusive(&verrou_file);
        if (nouveau)
            InterlockedIncrement(&poste.compteurs.ruptures_video);
        if (nouveau)
            printf("Fenêtre %llx : file des contenus pleine, flux vidéo rompu jusqu'à son prochain paquet clé\n",
                   (unsigned long long)entete.identifiant);
    }
    InterlockedIncrement(&poste.compteurs.paquets_video_ecartes);
    annoncer_video_traitee(contenu, longueur);
}

static void deplacer_zone(Zone *z)
{
    const Positions *pos = positions();
    z->gauche += pos->decalage_x;
    z->droite += pos->decalage_x;
    z->haut += pos->decalage_y;
    z->bas += pos->decalage_y;
}

// Appelées sous le verrou de ce qui est reçu
static FenetreConnue *fenetre_connue(uint64_t identifiant)
{
    for (int i = 0; i < nb_fenetres_connues; i++)
        if (fenetres_connues[i].identite.identifiant == identifiant)
            return &fenetres_connues[i];
    return NULL;
}

static FenetreConnue *connaitre_fenetre(uint64_t identifiant)
{
    FenetreConnue *f = fenetre_connue(identifiant);
    if (f || nb_fenetres_connues == MAX_FENETRES)
        return f;
    f = &fenetres_connues[nb_fenetres_connues++];
    memset(f, 0, sizeof *f);
    f->identite.identifiant = identifiant;
    f->absente_depuis = GetTickCount64();
    return f;
}

static void oublier_fenetres_absentes(const EtatFenetres *etat)
{
    ULONGLONG maintenant = GetTickCount64();
    int gardees = 0;
    for (int i = 0; i < nb_fenetres_connues; i++) {
        FenetreConnue *f = &fenetres_connues[i];
        int presente = 0;
        for (uint32_t j = 0; j < etat->nb_fenetres && !presente; j++)
            presente = etat->fenetres[j].identifiant == f->identite.identifiant;
        if (presente)
            f->absente_depuis = 0;
        else if (!f->absente_depuis)
            f->absente_depuis = maintenant;
        if (f->absente_depuis && maintenant - f->absente_depuis > DELAI_IDENTITE_ORPHELINE_MS) {
            // Une autre fenêtre du même programme peut avoir à donner sa liste au bouton commun
            for (int j = 0; f->liste && j < nb_fenetres_connues; j++)
                fenetres_connues[j].liste_a_inscrire = 1;
            free(f->icone);
            free(f->liste);
        } else {
            fenetres_connues[gardees++] = *f;
        }
    }
    nb_fenetres_connues = gardees;
}

void recevoir_identite_fenetre(const uint8_t *contenu, uint32_t longueur)
{
    static IdentiteFenetre lue;
    if (!lire_identite_fenetre(contenu, longueur, &lue)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    AcquireSRWLockExclusive(&verrou_recu);
    FenetreConnue *f = connaitre_fenetre(lue.identifiant);
    int nouvelle = f && !f->identite_recue;
    if (f) {
        f->identite = lue;
        f->identite_recue = 1;
        f->a_appliquer = 1;
    }
    ReleaseSRWLockExclusive(&verrou_recu);
    InterlockedExchange(&identites_a_appliquer, 1);
    notifier();
    // Un titre peut changer souvent (terminal, éditeur) : seule la première identité s'affiche
    if (nouvelle)
        printf("Identité reçue : « %s » (%s)%s%s\n", lue.titre, lue.programme,
               lue.drapeaux & IDENTITE_BARRE_DES_TACHES ? ", bouton dans la barre des tâches" : "",
               lue.drapeaux & IDENTITE_ELEVEE ? ", programme élevé" : "");
    journaliser("identité reçue pour %llx : « %s » (%s), drapeaux %u\n", (unsigned long long)lue.identifiant,
                lue.titre, lue.programme, lue.drapeaux);
}

void recevoir_icone_fenetre(const uint8_t *contenu, uint32_t longueur)
{
    IconeFenetre icone;
    const uint8_t *pixels;
    if (!lire_icone_fenetre(contenu, longueur, &icone, &pixels)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    size_t octets = (size_t)icone.cote * icone.cote * 4;
    uint8_t *copie = octets ? malloc(octets) : NULL;
    if (octets && !copie)
        return;
    if (copie)
        memcpy(copie, pixels, octets);
    AcquireSRWLockExclusive(&verrou_recu);
    FenetreConnue *f = connaitre_fenetre(icone.identifiant);
    if (f) {
        free(f->icone);
        f->icone = copie;
        f->cote_icone = icone.cote;
        f->a_appliquer = 1;
        f->liste_a_inscrire = 1;  // les éléments sans icône prennent celle-ci
        copie = NULL;
    }
    ReleaseSRWLockExclusive(&verrou_recu);
    free(copie);
    InterlockedExchange(&identites_a_appliquer, 1);
    notifier();
    journaliser("icône reçue pour %llx : %u × %u\n", (unsigned long long)icone.identifiant, icone.cote, icone.cote);
}

void recevoir_liste_bouton(const uint8_t *contenu, uint32_t longueur)
{
    ListeBouton *liste = malloc(sizeof *liste);
    if (!liste)
        return;
    if (!lire_liste_bouton(contenu, longueur, liste)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        free(liste);
        return;
    }
    journaliser("liste du bouton reçue pour %llx : n° %u, %u élément(s), %u icône(s)\n",
                (unsigned long long)liste->identifiant, liste->numero, liste->nb_elements, liste->nb_icones);
    AcquireSRWLockExclusive(&verrou_recu);
    FenetreConnue *f = connaitre_fenetre(liste->identifiant);
    if (f) {
        free(f->liste);
        f->liste = liste;
        f->liste_a_inscrire = 1;
        liste = NULL;
    }
    ReleaseSRWLockExclusive(&verrou_recu);
    free(liste);
    InterlockedExchange(&identites_a_appliquer, 1);
    notifier();
}

void envoyer_choix_liste(const ChoixListe *choix)
{
    uint8_t message[TAILLE_CHOIX_LISTE];
    ecrire_choix_liste(choix, message);
    int parti = poste.liaison && envoyer_message(poste.liaison, MESSAGE_CHOIX_LISTE, message, sizeof message);
    printf("Élément choisi dans la liste d'un miroir : n° %u, rang %u%s\n", choix->numero, choix->rang,
           parti ? "" : ", pas envoyé (liaison coupée)");
}

int lire_liste_recue(uint64_t identifiant, ListeBouton *liste)
{
    AcquireSRWLockShared(&verrou_recu);
    const FenetreConnue *f = fenetre_connue(identifiant);
    int connue = f && f->liste;
    if (connue)
        *liste = *f->liste;
    ReleaseSRWLockShared(&verrou_recu);
    return connue;
}

int lire_identite_recue(uint64_t identifiant, IdentiteFenetre *identite)
{
    AcquireSRWLockShared(&verrou_recu);
    const FenetreConnue *f = fenetre_connue(identifiant);
    int connue = f && f->identite_recue;
    if (connue)
        *identite = f->identite;
    ReleaseSRWLockShared(&verrou_recu);
    return connue;
}

int lire_icone_recue(uint64_t identifiant, uint16_t *cote, uint8_t *pixels)
{
    AcquireSRWLockShared(&verrou_recu);
    const FenetreConnue *f = fenetre_connue(identifiant);
    int connue = f && f->icone;
    if (connue) {
        *cote = f->cote_icone;
        memcpy(pixels, f->icone, (size_t)f->cote_icone * f->cote_icone * 4);
    }
    ReleaseSRWLockShared(&verrou_recu);
    return connue;
}

// Range l'état des fenêtres de l'autre poste, dans le repère de celui-ci ; le fil principal l'applique aux miroirs
static void ranger_etat(const EtatFenetres *lu)
{
    // Les flux des fenêtres absentes de l'état sont fermés par le fil des contenus, après les paquets déjà en file
    if (InterlockedCompareExchange(&flux_ouverts, 0, 0) > 0 ||
        InterlockedCompareExchange(&travaux_en_cours, 0, 0) > 0) {
        uint64_t presentes[MAX_FENETRES];
        for (uint32_t i = 0; i < lu->nb_fenetres; i++)
            presentes[i] = lu->fenetres[i].identifiant;
        // File pleine : le prochain état réessaiera
        deposer_travail(TRAVAIL_OUBLI, (const uint8_t *)presentes, lu->nb_fenetres * (uint32_t)sizeof(uint64_t));
    }
    AcquireSRWLockExclusive(&verrou_recu);
    etat_recu = *lu;
    oublier_fenetres_absentes(lu);
    ReleaseSRWLockExclusive(&verrou_recu);
    InterlockedExchange(&etat_a_appliquer, 1);
    notifier();
}

void recevoir_etat_fenetres(const uint8_t *contenu, uint32_t longueur)
{
    static EtatFenetres lu;
    if (!lire_etat_fenetres(contenu, longueur, &lu))
        return;
    for (uint32_t i = 0; i < lu.nb_fenetres; i++) {
        deplacer_zone(&lu.fenetres[i].zone);
        deplacer_zone(&lu.fenetres[i].cadre);
    }
    ranger_etat(&lu);
}

void retirer_miroirs_coupure(void)
{
    static const EtatFenetres aucune = { 0 };
    InterlockedExchange(&miroirs_a_compter, 1);
    ranger_etat(&aucune);
}

void recevoir_curseur(const uint8_t *contenu, uint32_t longueur)
{
    PositionCurseur curseur;
    if (!lire_curseur(contenu, longueur, &curseur))
        return;
    if (curseur.visible) {
        const Positions *pos = positions();
        curseur.x += pos->decalage_x;
        curseur.y += pos->decalage_y;
        InterlockedIncrement(&poste.compteurs.curseurs_montres);
    }
    AcquireSRWLockExclusive(&verrou_recu);
    curseur_recu = curseur;
    ReleaseSRWLockExclusive(&verrou_recu);
    InterlockedExchange(&curseur_a_appliquer, 1);
    notifier();
}

void recevoir_forme_curseur(const uint8_t *contenu, uint32_t longueur)
{
    FormeCurseur forme;
    const uint8_t *pixels;
    if (!lire_forme_curseur(contenu, longueur, &forme, &pixels))
        return;
    AcquireSRWLockExclusive(&verrou_recu);
    forme_recue = forme;
    memcpy(pixels_forme_recue, pixels, taille_pixels_curseur(&forme));
    ReleaseSRWLockExclusive(&verrou_recu);
    InterlockedExchange(&forme_a_appliquer, 1);
    notifier();
}

void appliquer_messages_recus(void)
{
    noter_etape(FIL_PRINCIPAL, "application des messages reçus");
    InterlockedExchange(&notification_en_attente, 0);
    int contenus_arrives = InterlockedExchange(&contenus_a_rafraichir, 0);
    // Un contenu arrivé peut avoir changé de taille, et les miroirs prennent la taille de leur contenu
    if (InterlockedExchange(&etat_a_appliquer, 0) || contenus_arrives) {
        static EtatFenetres etat;
        lire_etat_recu(&etat);
        // Les positions reçues sont déjà dans le repère de ce poste : chaque miroir montre sa fenêtre entière
        Zone tout = { -1000000, -1000000, 1000000, 1000000 };
        Correspondance identite = { tout, tout };
        synchroniser_miroirs(miroirs, &etat, &identite);
    }
    // Pour le journal : miroirs retirés pendant une coupure qui dure, puis revenus à la reprise
    static int retour_a_noter = 0;
    int retires = InterlockedExchange(&miroirs_a_compter, 0);
    if (retires || (retour_a_noter && !InterlockedCompareExchange(&liaison_coupee, 0, 0))) {
        HWND montres[MAX_FENETRES];
        int n = lister_miroirs_montres(miroirs, montres, MAX_FENETRES);
        if (retires)
            printf("Coupure qui dure : %d miroir(s) encore montré(s)\n", n);
        else if (n)
            printf("Reprise : %d miroir(s) montré(s)\n", n);
        retour_a_noter = retires || !n;
    }
    // Identité ou icône changée d'une fenêtre qui a déjà son miroir ; un miroir créé plus tard la reçoit du
    // préparateur
    if (InterlockedExchange(&identites_a_appliquer, 0)) {
        uint64_t a_appliquer[MAX_FENETRES];
        int n = 0;
        AcquireSRWLockExclusive(&verrou_recu);
        for (int i = 0; i < nb_fenetres_connues; i++) {
            if (fenetres_connues[i].a_appliquer) {
                fenetres_connues[i].a_appliquer = 0;
                a_appliquer[n++] = fenetres_connues[i].identite.identifiant;
            }
        }
        ReleaseSRWLockExclusive(&verrou_recu);
        int journaliser_titres = InterlockedExchange(&titres_a_journaliser, 0);
        for (int i = 0; i < n; i++) {
            HWND miroir = trouver_miroir(miroirs, a_appliquer[i]);
            if (!miroir)
                continue;
            appliquer_identite(miroir, a_appliquer[i]);
            if (journaliser_titres) {
                WCHAR titre[TAILLE_MAX_TITRE + 64];
                char texte[4 * (TAILLE_MAX_TITRE + 64)];
                GetWindowTextW(miroir, titre, (int)_countof(titre));
                if (WideCharToMultiByte(CP_UTF8, 0, titre, -1, texte, sizeof texte, NULL, NULL))
                    printf("Titre du miroir : %s ; pastille : %s\n", texte, couleur_pastille_miroir(miroir));
            }
        }
        inscrire_listes_changees();
    }
    if (InterlockedExchange(&forme_a_appliquer, 0)) {
        static uint8_t forme_ecrite[TAILLE_ENTETE_FORME_CURSEUR + sizeof pixels_forme_recue];
        AcquireSRWLockShared(&verrou_recu);
        HCURSOR nouveau = creer_curseur_windows(&forme_recue, pixels_forme_recue);
        size_t taille_forme = ecrire_forme_curseur(&forme_recue, pixels_forme_recue, forme_ecrite, sizeof forme_ecrite);
        ReleaseSRWLockShared(&verrou_recu);
        // Les cibles posées devant les miroirs montrent le même curseur qu'eux
        if (taille_forme)
            transmettre_forme_curseur_aux_cibles(forme_ecrite, (uint32_t)taille_forme);
        if (nouveau) {
            definir_curseur_miroirs(miroirs, nouveau);
            if (curseur_de_l_autre)
                DestroyCursor(curseur_de_l_autre);
            curseur_de_l_autre = nouveau;
        }
    }
    if (contenus_arrives)
        rafraichir_miroirs(miroirs);
    if (InterlockedExchange(&curseur_a_appliquer, 0)) {
        AcquireSRWLockShared(&verrou_recu);
        PositionCurseur c = curseur_recu;
        ReleaseSRWLockShared(&verrou_recu);
        // L'utilisateur de l'autre poste bouge sa souris sur un de ses écrans virtuels : le curseur de ce poste la
        // suit. Le déplacement est marqué comme un rejeu, pour que l'interception ne le renvoie pas.
        POINT actuel;
        if (c.visible && GetCursorPos(&actuel) && (actuel.x != c.x || actuel.y != c.y)) {
            EvenementSouris deplacement = { c.x, c.y, SOURIS_DEPLACEMENT, BOUTON_AUCUN, 0 };
            rejouer_souris(&deplacement, c.x, c.y);
        }
    }
}

void activer_miroir_sous_le_point(POINT point)
{
    HWND miroir = fenetre_sous_le_point(point);
    if (!est_un_miroir(miroir))
        return;
    activer_fenetre(miroir);
    remettre_devant_un_miroir_actif(miroirs, miroir);
    // Passé devant sa cible en s'activant : elle revient tout de suite devant lui
    aligner_cibles();
}

void demander_activation_miroir(POINT point)
{
    PostMessageW(poste.pilotage, MESSAGE_ACTIVER_MIROIR, 0, MAKELPARAM(point.x, point.y));
}

static const char *const NOMS_COMMANDES[NB_COMMANDES_FENETRE] = { "activer", "réduire", "rétablir", "fermer",
                                                                  "agrandir", "remettre à sa taille" };

static void envoyer_commande(uint64_t identifiant, uint8_t commande, void *contexte)
{
    (void)contexte;
    uint8_t message[TAILLE_COMMANDE_FENETRE];
    if (!identifiant || !ecrire_commande_fenetre(identifiant, commande, message, sizeof message))
        return;
    envoyer_message(poste.liaison, MESSAGE_COMMANDE_FENETRE, message, sizeof message);
    printf("Commande envoyée à l'autre poste : %s une fenêtre\n", NOMS_COMMANDES[commande]);
}

void demander_activation_origine(HWND miroir)
{
    PostMessageW(poste.pilotage, MESSAGE_ACTIVER_ORIGINE, (WPARAM)miroir, 0);
}

void activer_origine_du_miroir(HWND miroir)
{
    // Réduit depuis son activation (Windows + M l'active un instant) : sa fenêtre d'origine serait rétablie
    if (IsIconic(miroir))
        return;
    if (miroir == origine_deja_active) {
        origine_deja_active = NULL;
        if (GetTickCount64() - origine_active_depuis < DELAI_ORIGINE_DEJA_ACTIVE_MS)
            return;
    }
    noter_activation_demandee(miroirs, miroir);
    remettre_devant_un_miroir_actif(miroirs, miroir);
    envoyer_commande(identifiant_du_miroir(miroirs, miroir), COMMANDE_ACTIVER, NULL);
}

// Les miroirs sont toujours au premier plan : une fenêtre de l'autre poste est donc sous le point dès que sa zone
// le contient. Une fenêtre réduite n'est nulle part.
int point_sur_fenetre_de_l_autre(POINT point)
{
    Position p = { point.x, point.y };
    int trouve = 0;
    AcquireSRWLockShared(&verrou_recu);
    for (uint32_t i = 0; i < etat_recu.nb_fenetres && !trouve; i++) {
        // Bords invisibles compris : les mouvements y partent aussi, comme l'appui qui saisit le bord
        const DescriptionFenetre *f = &etat_recu.fenetres[i];
        Zone prise = { f->cadre.gauche - f->bords[0], f->cadre.haut - f->bords[1], f->cadre.droite + f->bords[2],
                       f->cadre.bas + f->bords[3] };
        trouve = !(f->drapeaux & FENETRE_REDUITE) && zone_contient(prise, p);
    }
    ReleaseSRWLockShared(&verrou_recu);
    return trouve;
}

Miroirs *miroirs_du_poste(void)
{
    return miroirs;
}

void lire_etat_recu(EtatFenetres *etat)
{
    AcquireSRWLockShared(&verrou_recu);
    *etat = etat_recu;
    ReleaseSRWLockShared(&verrou_recu);
}
