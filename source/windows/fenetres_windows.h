// Fenêtres côté Windows : inventaire des fenêtres d'une zone, capture continue d'un écran,
// fenêtres miroirs et curseur dessiné. Coordonnées en pixels physiques : le processus doit être
// en mode DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2.
#ifndef FENETRES_WINDOWS_H
#define FENETRES_WINDOWS_H

#include <windows.h>

#include "etat_fenetres.h"
#include "protocole.h"

// --- inventaire_fenetres.c

// Fenêtres visibles des autres processus qui touchent au moins une des zones, de la plus haute à la plus basse.
// Une zone par écran : le rectangle qui engloberait plusieurs écrans virtuels peut contenir des écrans réels.
// Les barres des tâches et le bureau ne sont jamais retenus. Une fenêtre réduite est retenue, marquée
// FENETRE_REDUITE, si sa position rétablie touche une zone ; c'est cette position qui est donnée.
int inventorier_fenetres(const Zone *zones, int nb_zones, EtatFenetres *etat);

// Classe et titre de la fenêtre, en UTF-8, pour les journaux
void nommer_fenetre(uint64_t identifiant, char *texte, size_t taille);

// --- identite_fenetres.c

// Côté de l'icône envoyée : celle de la barre des tâches à 200 %
#define COTE_ICONE_ENVOYEE 48

// Titre, programme et bouton dans la barre des tâches. Le titre se lit sans envoyer de message à la fenêtre : une
// application bloquée ne bloque pas le relevé.
void relever_identite_fenetre(HWND fenetre, IdentiteFenetre *identite);
// Vrai si le processus de la fenêtre a le niveau d'intégrité haut ou plus ; faux s'il est illisible
int fenetre_d_un_programme_eleve(HWND fenetre);
// Icône de la fenêtre, ou à défaut celle de son programme, en COTE_ICONE_ENVOYEE × COTE_ICONE_ENVOYEE pixels BGRA.
// Renvoie 0 si elle n'en a aucune.
int relever_icone_fenetre(HWND fenetre, uint8_t *pixels);
// Dessin de l'icône à ce côté (COTE_ICONE_ENVOYEE au plus), en pixels BGRA à opacité ordinaire
int pixels_de_l_icone(HICON icone, int cote, uint8_t *pixels);

// --- curseur_interdit.c

// Le curseur « interdit » du système est dessiné en flèche (1), ou les curseurs du système sont remis (0). Vaut pour
// toute la session. Renvoie 1 si l'état a changé. Appelable depuis n'importe quel fil.
int interdit_en_fleche(int fleche);
// Remet les curseurs du système si le curseur « interdit » est dessiné comme la flèche, par ce processus ou par un
// autre arrêté avant de les remettre. Renvoie 1 s'ils ont été remis.
int remettre_interdit_si_remplace(void);

// Règles de Windows et conversions, séparées pour les tests
// Bouton dans la barre des tâches : fenêtre non possédée qui n'est ni d'outil ni inactivable, ou qui le demande
int a_un_bouton(uint32_t style_etendu, int possedee);
// Nom du fichier sans dossier ni extension, en UTF-8, tronqué à la taille
void nom_du_programme(const WCHAR *chemin, char *nom, size_t taille);
// Titre en UTF-8, tronqué à la taille sans couper un caractère
void titre_en_utf8(const WCHAR *titre, char *texte, size_t taille);
// Pixels BGRA avec opacité, d'après deux rendus du même dessin, sur fond noir et sur fond blanc
void deduire_opacite(const uint8_t *sur_noir, const uint8_t *sur_blanc, size_t nb_pixels, uint8_t *bgra);

// --- identite_miroirs.c

// Ce qu'un miroir reprend de l'identité de sa fenêtre d'origine, prêt pour Windows
typedef struct {
    WCHAR titre[TAILLE_MAX_TITRE + TAILLE_MAX_NOM_POSTE + 4];  // titre d'origine suivi du nom du poste
    // Identité d'application « Partage.<poste>.<programme> » : un groupe de la barre des tâches par programme et
    // par poste. Lettres et chiffres ASCII et tirets seulement, 128 caractères au plus.
    WCHAR application[129];
    WCHAR nom_groupe[TAILLE_MAX_PROGRAMME + TAILLE_MAX_NOM_POSTE + 4];  // « <programme> (<poste>) »
    int bouton;  // une vraie fenêtre, avec un bouton dans la barre des tâches ; sinon une fenêtre d'outil
    int eleve;   // la fenêtre d'origine est celle d'un programme élevé (IDENTITE_ELEVEE)
    int message;         // l'application a posé une pastille sur son bouton : point bleu sur celui du miroir
    int liaison_coupee;  // pastille rouge sur le bouton, à la place de ce point ; 0 par preparer_identite_miroir
} IdentiteMiroir;

void preparer_identite_miroir(const IdentiteFenetre *recue, const char *poste, IdentiteMiroir *miroir);
// Styles, identité d'application, titre et icône (côté nul : aucune). Le miroir peut être déjà visible : il est
// alors caché le temps de changer ce qui décide de son bouton dans la barre des tâches.
void appliquer_identite_miroir(HWND miroir, const IdentiteMiroir *identite, const uint8_t *icone, uint16_t cote);
// Vrai si la fenêtre d'origine du miroir est celle d'un programme élevé, d'après sa dernière identité appliquée
int miroir_d_un_programme_eleve(HWND miroir);
// Fichier .ico de cette image BGRA, dans le dossier temporaire ; son nom commence par prefixe (« Partage.… ») et
// dépend du contenu. Renvoie 0, et un chemin vide (MAX_PATH caractères), en cas d'échec. Appelable depuis n'importe
// quel fil.
int preparer_fichier_icone(const WCHAR *prefixe, const uint8_t *pixels, uint16_t cote, WCHAR *chemin);
// À la destruction du miroir : libère son icône
void liberer_identite_miroir(HWND miroir);
// Pose sur le bouton du miroir sa pastille, ou la retire ; à appeler quand la barre des tâches annonce le bouton
// (message « TaskbarButtonCreated »). Sans effet pour un miroir sans bouton.
void poser_pastille_miroir(HWND miroir);
// Pastille du bouton du miroir, pour les journaux et les essais : "aucune", "message", "rouge" (liaison coupée) ou
// "distante" (miroir sans icône, où l'indicateur « fenêtre distante » n'a pas d'autre place)
const char *couleur_pastille_miroir(HWND miroir);
// Couleur du fond de l'indicateur « fenêtre distante », incrusté en bas à gauche de l'icône des miroirs
#define COULEUR_PASTILLE RGB(30, 60, 140)
// Identité d'application de la fenêtre ; renvoie 0 si elle n'en a pas
int lire_application_fenetre(HWND fenetre, WCHAR *application, size_t taille);
// 1 si la barre des tâches refuse d'épingler la fenêtre
int epinglage_interdit(HWND fenetre);

// --- forme_fenetre.c

// Forme que Windows donne à la fenêtre (FORME_COINS_… et FORME_SANS_LISERE), déduite de ses attributs
uint8_t forme_fenetre(HWND fenetre);
// La même règle, à partir des attributs : préférence de coins (DWMWA_WINDOW_CORNER_PREFERENCE), styles, fenêtre
// agrandie ou ancrée (IsWindowArranged), fenêtre de menu (classe #32768), et fenêtre découpée par une région
// (GetWindowRgn)
uint8_t deduire_forme(uint32_t preference_coins, uint32_t style, uint32_t style_etendu, int agrandie_ou_ancree,
                      int menu, int decoupee);

// --- capture_ecran.c

typedef struct CaptureEcran CaptureEcran;

CaptureEcran *ouvrir_capture_ecran(const WCHAR *nom_ecran, HRESULT *resultat);

// Attend la prochaine image de l'écran. S_OK : nouvelle image, prête pour copier_image ;
// S_FALSE : seul le curseur a bougé ; DXGI_ERROR_WAIT_TIMEOUT : rien de nouveau dans le délai ;
// autre erreur, dont DXGI_ERROR_ACCESS_LOST après un changement de mode : il faut rouvrir la capture.
HRESULT attendre_image(CaptureEcran *capture, UINT delai_ms);

// Recopie la dernière image obtenue, en BGRA, lignes rangées de haut en bas
void copier_image(CaptureEcran *capture, uint8_t *destination, UINT pas_destination);

Zone zone_capture(const CaptureEcran *capture);

// Réunion des zones changées dans la dernière image obtenue, sur le bureau (nulle si inconnue)
Zone zone_modifiee(const CaptureEcran *capture);

// Curseur tel que Desktop Duplication le décrit, à part de l'image : visible ou non, et sa position sur le bureau.
// Renvoie 0 si aucune information sur le curseur n'a encore été reçue pour cet écran : il est alors peut-être
// dessiné directement dans l'image.
int etat_pointeur(const CaptureEcran *capture, int *visible, POINT *position);
void fermer_capture_ecran(CaptureEcran *capture);

// --- capture_fenetre.c : contenu d'une fenêtre par Windows.Graphics.Capture

typedef struct CaptureFenetre CaptureFenetre;

typedef struct {
    // Donné par l'appelant : fenêtre de taille fixe, réserve d'images sans marge pour grandir (grande fenêtre)
    int taille_fixe;
    HRESULT resultat;          // ouverture de la capture
    HRESULT resultat_curseur;  // désactivation du dessin du curseur dans les images
    HRESULT resultat_liseret;  // suppression du liseré jaune (demande l'autorisation préalable)
} OptionsCaptureFenetre;

// Prépare Direct3D et les fabriques de Windows.Graphics.Capture, une fois pour tout le processus
HRESULT demarrer_captures_fenetres(void);

// Demande à Windows le droit de capturer sans liseré jaune. statut reçoit la réponse
// (AppCapabilityAccessStatus : 4 si autorisé), ou -1 si la demande n'a pas abouti.
HRESULT autoriser_capture_sans_liseret(int *statut);

// Le curseur n'est pas dessiné dans les images ; le liseré est retiré si Windows l'autorise
CaptureFenetre *ouvrir_capture_fenetre(HWND fenetre, OptionsCaptureFenetre *options);

// Recopie dans *destination (agrandie au besoin) la dernière image arrivée, en BGRA, lignes de haut en bas.
// S_OK : nouvelle image ; S_FALSE : aucune image à livrer. La première image d'une nouvelle taille est retenue
// jusqu'à ce qu'une suivante de même taille la remplace, ou au plus 50 ms. Utilisable depuis n'importe quel fil.
HRESULT prendre_image_fenetre(CaptureFenetre *capture, uint8_t **destination, size_t *capacite, uint32_t *largeur,
                              uint32_t *hauteur);

// Recopie de même la partie zone (coordonnées dans la fenêtre, rognée à l'image) de la dernière image arrivée,
// sans attendre de confirmation : pour une grande fenêtre de taille fixe dont seule une partie sert.
// S_OK : nouvelle image ; S_FALSE : aucune image nouvelle, ou zone hors de l'image.
HRESULT prendre_partie_fenetre(CaptureFenetre *capture, const RECT *zone, uint8_t **destination, size_t *capacite,
                               uint32_t *largeur, uint32_t *hauteur);

// Nombre d'images livrées par Windows depuis l'ouverture, y compris celles remplacées avant d'avoir été prises
uint32_t images_recues_fenetre(const CaptureFenetre *capture);
// Nombre d'images arrivées rognées, parce que la fenêtre avait grandi au-delà de la réserve
uint32_t images_rognees_fenetre(const CaptureFenetre *capture);
void fermer_capture_fenetre(CaptureFenetre *capture);

// Pendant un changement de taille continu, chaque image a une taille nouvelle et n'est jamais confirmée : sans
// limite, rien n'est livré tant que la fenêtre ne s'immobilise pas. Avec une limite (en ms, 0 pour aucune,
// 50 par défaut), la plus récente est livrée au bout de cette durée, au risque de montrer l'ancien dessin.
void definir_retenue_max(DWORD duree_ms);

// --- miroirs.c

typedef struct Miroirs Miroirs;

#define CLASSE_MIROIR L"PartageFenetresMiroir"
// Propriété d'un miroir : largeur des bords invisibles de sa fenêtre d'origine qu'il prolonge, un octet par côté
// (gauche, haut, droite, bas, des bits de poids faible aux bits de poids fort). Un côté coupé par le bord de la zone
// montrée vaut 0.
#define PROPRIETE_BORDS_MIROIR L"PartageFenetresBords"
// Propriété lue par Windows : cette fenêtre n'est pas une application en plein écran. À poser avant de la montrer.
// Sans elle, une fenêtre invisible qui couvre un écran allume « Ne pas déranger », et les notifications sont retenues.
// Pas documentée par Microsoft ; vérifiée par un essai sur Windows 11.
#define PROPRIETE_PAS_PLEIN_ECRAN L"NonRudeHWND"
// Fenêtres du processus des cibles de dépôt (partage --cibles), posées devant les miroirs pendant un glisser
#define CLASSE_CIBLE_DEPOT L"PartageFenetresCibleDepot"
// Fenêtre du processus des cibles posée sous le curseur, d'où part un glisser miroir qu'il mène pour le partage
#define CLASSE_DEPART_CIBLES L"PartageFenetresDepartCibles"

// Appelées par le fil des miroirs. preparer donne à un miroir neuf, pas encore visible, l'identité de sa fenêtre
// d'origine ; avec_bouton dit si cette fenêtre a un bouton dans la barre des tâches : réduite, elle garde alors un
// miroir réduit. commande reçoit ce que Windows demande au miroir (CommandeFenetre : réduire, rétablir, agrandir,
// fermer), que seule la fenêtre d'origine doit faire ; l'état reçu ensuite décide de celui du miroir.
// origine_activee (facultative) : la fenêtre d'origine vient de devenir active sur l'autre poste.
typedef struct {
    void (*preparer)(HWND miroir, uint64_t identifiant, void *contexte);
    int (*avec_bouton)(uint64_t identifiant, void *contexte);
    void (*commande)(uint64_t identifiant, uint8_t commande, void *contexte);
    void *contexte;
    void (*origine_activee)(HWND miroir);
} PreparationMiroirs;

// Chaque miroir montre le contenu d'une fenêtre d'origine, gardé dans le repère de cette fenêtre.
// Les miroirs se rangent parmi les fenêtres de ce poste et s'activent au clic. Windows leur donne l'ombre de ses
// fenêtres, ainsi que les coins et le liseré de la fenêtre d'origine (sa forme, dans l'état des fenêtres) :
// le contenu attendu est opaque, sans pourtour (remplacer_pourtour).
Miroirs *creer_miroirs(HINSTANCE instance);

// Contenu d'une fenêtre d'origine, en BGRA, de la taille de la fenêtre. Il est créé à la première écriture,
// recréé si la taille change, et peut s'écrire depuis n'importe quel fil, sous verrou exclusif.
// Renvoie NULL s'il ne peut pas être créé ; terminer_ecriture_contenu doit être appelée dans tous les cas.
uint8_t *commencer_ecriture_contenu(Miroirs *miroirs, uint64_t identifiant, uint32_t largeur, uint32_t hauteur, size_t *pas);
void terminer_ecriture_contenu(Miroirs *miroirs);
// Renvoie NULL si la fenêtre n'a pas encore de contenu ; terminer_lecture_contenu doit être appelée dans tous les cas
const uint8_t *commencer_lecture_contenu(Miroirs *miroirs, uint64_t identifiant, uint32_t *largeur, uint32_t *hauteur,
                                         size_t *pas);
void terminer_lecture_contenu(Miroirs *miroirs);

// Crée, place, empile ou détruit les miroirs pour refléter l'état des fenêtres. Chaque miroir montre la partie
// de sa fenêtre qui est dans la source de la correspondance, à la place correspondante de la zone d'affichage.
// Une fenêtre dont le contenu est arrivé prend la taille de ce contenu ; seul son coin haut gauche vient de l'état.
// À rappeler après l'arrivée d'un contenu d'une autre taille. Renvoie 1 si quelque chose a changé.
int synchroniser_miroirs(Miroirs *miroirs, const EtatFenetres *etat, const Correspondance *correspondance);

// Sans préparation, les miroirs restent des fenêtres d'outil, et une fenêtre réduite n'a pas de miroir
void definir_preparation_miroirs(Miroirs *miroirs, const PreparationMiroirs *preparation);

// Redessine tous les miroirs, ou celui d'une fenêtre, après l'arrivée d'un nouveau contenu
void rafraichir_miroirs(Miroirs *miroirs);
void rafraichir_miroir(Miroirs *miroirs, uint64_t identifiant);

HWND trouver_miroir(Miroirs *miroirs, uint64_t identifiant);
// Miroirs visibles, non réduits, au plus max ; renvoie leur nombre. Appelée par le fil des miroirs.
int lister_miroirs_montres(Miroirs *miroirs, HWND *fenetres, int max);
// Identifiant de la fenêtre d'origine du miroir ; 0 si ce n'est pas un miroir. Appelée par le fil des miroirs.
uint64_t identifiant_du_miroir(Miroirs *miroirs, HWND miroir);
// Le miroir, devenu actif ici, fait activer sa fenêtre d'origine : quand l'état reçu la dira active, ce ne sera pas
// une raison de le passer devant les fenêtres de ce poste (ce poste a pu en poser une devant entre-temps).
// Appelée par le fil des miroirs.
void noter_activation_demandee(Miroirs *miroirs, HWND miroir);

// À appeler quand un miroir vient d'être activé ici. Si sa fenêtre d'origine était déjà active, l'autre poste n'a rien
// de nouveau à dire : les miroirs des fenêtres qui restent devant elle là-bas (une fenêtre « Copie de fichiers » devant
// son Explorateur) repassent devant le sien, tout de suite.
void remettre_devant_un_miroir_actif(Miroirs *miroirs, HWND miroir);
// Renvoie 1 si la fenêtre est un miroir de ce processus. Appelable depuis n'importe quel fil.
int est_un_miroir(HWND fenetre);
// Renvoie 1 si la fenêtre qui reçoit un clic en ce point du bureau est un miroir de ce processus
// (fenetre_sous_le_point)
int point_sur_un_miroir(POINT point);
void detruire_miroirs(Miroirs *miroirs);

// Le curseur montré au-dessus des miroirs ; NULL pour la flèche. Il est appliqué tout de suite si la souris est
// déjà sur un miroir. Le curseur reste à l'appelant, qui ne doit le détruire qu'après en avoir défini un autre.
void definir_curseur_miroirs(Miroirs *miroirs, HCURSOR curseur);

// --- forme_curseur.c

// Lit la forme du curseur, à la taille prévue pour un écran de cette résolution (96 pour 100 %).
// pixels doit pouvoir recevoir COTE_MAX_CURSEUR × COTE_MAX_CURSEUR × 4 octets. Renvoie 0 en cas d'échec.
int lire_forme_curseur_windows(HCURSOR curseur, UINT dpi, FormeCurseur *forme, uint8_t *pixels);

// Fabrique un curseur de cette forme, à détruire par DestroyCursor ; NULL en cas d'échec
HCURSOR creer_curseur_windows(const FormeCurseur *forme, const uint8_t *pixels);

// --- curseur_affiche.c

// Fenêtre qui dessine la forme actuelle du curseur, là où il apparaîtrait dans la zone d'affichage
HWND creer_curseur_affiche(HINSTANCE instance);
void placer_curseur_affiche(HWND curseur, POINT position, int visible);

#endif
