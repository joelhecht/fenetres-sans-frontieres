// Partage de fenêtres, de la souris et du clavier entre deux postes (poste.h).
//
// Utilisation : partage <adresse de l'autre poste> [<côté>] [--port <port>] [--nouvelle-identite]
//                       [--appairer] [--appairer-sans-question]
//               partage --machine [<adresse de l'autre poste>] [<côté>] [--port <port>]
//                       [--nouvelle-identite] [--appairer] [--journal-fichier]
//               partage --installer [<adresse de l'autre poste>] [<côté>] [--port <port>]
//               partage --regler-port <port>
//               partage --desinstaller [--tout-effacer]
//               partage --version
//
// Le même programme tourne sur les deux postes, lancés dans n'importe quel ordre : chacun tente de se connecter à
// l'autre, puis l'attend un court moment, jusqu'à ce qu'ils se trouvent. <côté> dit où l'utilisateur de ce
// poste voit l'autre : --gauche, --droite, --dessus ou --dessous ; sans réglage, le poste dont le nom vient en premier a l'autre à sa droite.
// --port donne le port TCP où ce poste écoute (par défaut 47811). Les autres l'apprennent par ses annonces.
// Les échanges sont chiffrés. À la première liaison, chaque poste affiche un code : l'utilisateur vérifie qu'il est le
// même sur les deux, et confirme des deux côtés. --appairer s'arrête là, sans partager. --nouvelle-identite remplace
// l'identité de ce poste (fichier illisible, par exemple). --appairer-sans-question, pour les essais, accepte l'autre
// poste sans le demander, pour cette liaison seulement.
// --machine range l'identité, les postes appairés et les réglages dans %ProgramData%\PartageFenetres, réservé au
// compte SYSTEM et aux administrateurs : c'est le rangement du service système. Sans adresse, elle est lue dans
// reglages.txt, avec le côté et le port (ceux de la ligne de commande l'emportent). Si aucun poste n'y est connu,
// ce poste s'annonce et écoute, jusqu'au choix d'un poste dans le panneau. --journal-fichier écrit la sortie dans
// journaux\partage_AAAA-MM-JJ.log de ce dossier, pour un lancement sans console ; les journaux de plus de 30 jours
// sont supprimés.
// --installer installe le service système (service.h) avec ces réglages, et le démarre. L'adresse est facultative : elle
// sert aux réseaux où les postes ne se voient pas d'eux-mêmes. --desinstaller le retire,
// en gardant l'identité, les postes appairés, les réglages et les journaux, sauf avec --tout-effacer. Le gestionnaire
// de services lance le programme avec --service, --regler-port change le port du service installé (réglages,
// partage relancé), et le service lance le partage avec --lance-par-service. La pause
// du service met alors le partage en mode essai (poste.h) : tout s'arrête sauf ses écrans virtuels, jusqu'à l'arrêt.
// Le service lance aussi, avec le compte SYSTEM, partage --rejoueur (rejoueur.h), qui rejoue sur le bureau sécurisé
// les gestes de l'autre poste. Le partage lance lui-même partage --cibles, ses cibles de dépôt (glisser_windows.h). --par-le-rejoueur, pour les essais, lui fait passer toutes les entrées rejouées.
// Lancé par le service, le partage remplace par Ctrl+Alt+Suppr le Ctrl+Alt+Fin frappé par l'autre poste.
// Arrêt par Ctrl+C, ou quand l'autre poste s'arrête.
#include "cles_windows.h"
#include "entrees_windows.h"
#include "glisser_windows.h"
#include "journal.h"
#include "poste.h"
#include "rejoueur.h"
#include "service.h"
#include "site_officiel.h"
#include "version_produit.h"

#include <wchar.h>

static void afficher_utilisation(void)
{
    printf("Utilisation : partage <adresse de l'autre poste> [<côté>] [--port <port>] "
           "[--nouvelle-identite]\n"
           "                      [--appairer] [--appairer-sans-question]\n"
           "              partage --machine [<adresse de l'autre poste>] [<côté>] [--port <port>]\n"
           "                      [--nouvelle-identite] [--appairer] [--journal-fichier]\n"
           "              partage --installer [<adresse de l'autre poste>] [<côté>] [--port <port>]\n"
           "              partage --regler-port <port>\n"
           "              partage --desinstaller [--tout-effacer]\n"
           "              partage --version\n"
           "Côté où se trouve l'autre poste : --gauche, --droite, --dessus ou --dessous\n"
           "Port : de %d à 65535, propre à ce poste (par défaut %d)\n",
           PORT_MIN, PORT_PARTAGE);
}

// Noms et adresses de l'autre poste tirés des réglages (candidats_reglages)
static char candidats[MAX_TENTATIVES][TAILLE_MAX_ADRESSE];
static const char *noms_candidats[MAX_TENTATIVES];
static uint16_t ports_candidats[MAX_TENTATIVES];
static int nb_candidats;
static Rangement rangement_reglages;

// Le partage relit les réglages au moment de la liaison, au cas où ils auraient changé depuis son lancement, et ne les
// réécrit que si l'adresse, le port ou le dernier poste ont changé
static void noter_la_liaison(const char *nom, const char *ip, uint16_t port, const char *adresse_tentee)
{
    static Reglages reglages;
    int ligne;
    if (!charger_reglages(&rangement_reglages, &reglages, &ligne)) {
        printf("Réglages illisibles (ligne %d) : liaison avec %s non notée\n", ligne, nom);
        return;
    }
    if (!noter_liaison(&reglages, nom, ip, port, adresse_tentee))
        return;
    if (enregistrer_reglages(&rangement_reglages, &reglages))
        printf("Réglages : %s noté, adresse %s, port %u\n", nom, ip ? ip : "inconnue", (unsigned)port);
    else
        printf("Écriture des réglages impossible : liaison avec %s non notée\n", nom);
}

// Relue à chaque liaison : chaque poste a sa place
static void lire_le_placement(const char *nom, ReglagePlacement *placement)
{
    static Reglages reglages;
    int ligne;
    if (charger_reglages(&rangement_reglages, &reglages, &ligne))
        *placement = placement_du_poste(&reglages, nom);
}

// Place reprise de l'autre poste, ou donnée dans les paramètres de Windows : la fenêtre des réglages montre la place en
// vigueur
static void noter_le_placement(const char *nom, const ReglagePlacement *placement)
{
    static Reglages reglages;
    int ligne;
    if (!charger_reglages(&rangement_reglages, &reglages, &ligne))
        return;
    regler_placement_du_poste(&reglages, nom, placement);
    printf(enregistrer_reglages(&rangement_reglages, &reglages)
               ? "Réglages : place de l'autre poste notée\n"
               : "Écriture des réglages impossible : place de l'autre poste non notée\n");
}

#define PATIENCE_PORT_MS 3000

// Le port de ce poste, tiré des réglages. Imposé, il est gardé même pris. Sinon, un autre est choisi à sa place, et gardé
// pour les lancements suivants : les autres postes l'apprennent par les annonces et à chaque liaison.
static void prendre_un_port(const Rangement *rangement, const Reglages *reglages)
{
    poste.port = port_reglages(reglages);
    if (!demarrer_reseau())
        return;
    if (reglages->port) {
        if (!port_libre(poste.port))
            printf("Port %u imposé par les réglages, mais pris par un autre programme\n", (unsigned)poste.port);
        return;
    }
    const uint16_t choisi = choisir_port(poste.port, PATIENCE_PORT_MS);
    if (!choisi) {
        printf("Port %u pris, et aucun autre n'est libre : ce poste ne peut pas être joint\n", (unsigned)poste.port);
        return;
    }
    if (choisi == poste.port)
        return;
    printf("Port %u pris par un autre programme : port %u choisi\n", (unsigned)poste.port, (unsigned)choisi);
    poste.port = choisi;
    // Relus : le panneau a pu les changer pendant l'attente
    static Reglages relus;
    int ligne;
    if (!charger_reglages(rangement, &relus, &ligne))
        return;
    relus.port_choisi = choisi == PORT_PARTAGE ? 0 : choisi;
    if (!enregistrer_reglages(rangement, &relus))
        printf("Écriture des réglages impossible : port choisi non noté\n");
}

// Relu à chaque fois : le changer ne relance pas le partage
static int mises_a_jour_automatiques(void)
{
    Reglages reglages;
    int ligne;
    return charger_reglages(&rangement_reglages, &reglages, &ligne) && reglages.mises_a_jour_automatiques;
}

static int recherche_hebdomadaire(void)
{
    static Reglages reglages;
    int ligne;
    return charger_reglages(&rangement_reglages, &reglages, &ligne) && reglages.recherche_hebdomadaire;
}

// Pas pour un partage lancé à la main : le service doit être là pour installer
static void chercher_sur_le_site(void)
{
    const ReglagesSite site = {
        .versions = ADRESSE_VERSIONS,
        .local = { .dossier = poste.dossier_mises_a_jour, .cles = CLES_DU_PROJET, .nb_cles = NB_CLES_DU_PROJET },
        .installer = demander_mise_a_jour,
        .chaque_semaine = recherche_hebdomadaire,
        // Windows vient peut-être de démarrer, sans réseau encore
        .attente_au_depart_ms = 60 * 1000,
    };
    if (!demarrer_le_site_officiel(&site))
        printf("Site officiel : recherche de nouvelles versions indisponible\n");
}

// Relu à chaque glisser qui arrive sur un écran virtuel
static int reechelle_image_glisser(void)
{
    static Reglages reglages;
    int ligne;
    if (!charger_reglages(&rangement_reglages, &reglages, &ligne) || !reglages.sans_reechelle_image_glisser)
        return 1;
    printf("Image d'un glisser laissée telle que Windows la place (reechelle_image_glisser=non)\n");
    return 0;
}

// Relues à chaque tentative de reprise : une liaison notée entre-temps compte
static int adresses_connues(const char *nom, char liste[][TAILLE_MAX_ADRESSE], int max)
{
    static Reglages reglages;
    int ligne;
    return charger_reglages(&rangement_reglages, &reglages, &ligne) ? adresses_du_poste(&reglages, nom, liste, max)
                                                                     : 0;
}

int wmain(int argc, WCHAR **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    setvbuf(stdout, NULL, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Lancé par le partage lui-même : sa sortie standard est un tube, rien d'autre ne doit y être écrit
    if (argc == 2 && wcscmp(argv[1], L"--cibles") == 0)
        return executer_cibles(0);
    if (argc == 2 && wcscmp(argv[1], L"--cibles-elevees") == 0)
        return executer_cibles(1);
    if (argc == 2 && wcscmp(argv[1], L"--version") == 0) {
        printf("Fenêtres sans frontières %s (protocole %d)\n", VERSION_PRODUIT, VERSION_PROTOCOLE);
        return 0;
    }

    char adresse[TAILLE_MAX_ADRESSE] = "";
    int appairer = 0, journal_fichier = 0, installer = 0, desinstaller = 0, tout_effacer = 0;
    uint16_t port_regle = 0;  // par --regler-port
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--port") == 0 || wcscmp(argv[i], L"--regler-port") == 0) {
            char texte[8] = "";
            uint16_t port = 0;
            if (i + 1 < argc && WideCharToMultiByte(CP_UTF8, 0, argv[i + 1], -1, texte, sizeof texte, NULL, NULL))
                port = lire_port(texte, strlen(texte));
            if (!port) {
                afficher_utilisation();
                return 2;
            }
            if (wcscmp(argv[i], L"--port") == 0)
                poste.port = port;
            else
                port_regle = port;
            i++;
        } else if (wcscmp(argv[i], L"--gauche") == 0)
            poste.placement.cote = COTE_GAUCHE;
        else if (wcscmp(argv[i], L"--droite") == 0)
            poste.placement.cote = COTE_DROITE;
        else if (wcscmp(argv[i], L"--dessus") == 0)
            poste.placement.cote = COTE_DESSUS;
        else if (wcscmp(argv[i], L"--dessous") == 0)
            poste.placement.cote = COTE_DESSOUS;
        else if (wcscmp(argv[i], L"--nouvelle-identite") == 0)
            poste.nouvelle_identite = 1;
        else if (wcscmp(argv[i], L"--appairer-sans-question") == 0)
            poste.appairer_sans_question = 1;
        else if (wcscmp(argv[i], L"--appairer") == 0)
            appairer = 1;
        else if (wcscmp(argv[i], L"--machine") == 0)
            poste.rangement_machine = 1;
        else if (wcscmp(argv[i], L"--journal-fichier") == 0)
            journal_fichier = 1;
        else if (wcscmp(argv[i], L"--installer") == 0)
            installer = 1;
        else if (wcscmp(argv[i], L"--desinstaller") == 0)
            desinstaller = 1;
        else if (wcscmp(argv[i], L"--tout-effacer") == 0)
            tout_effacer = 1;
        else if (wcscmp(argv[i], L"--service") == 0 && argc == 2)
            return executer_service();
        else if (wcscmp(argv[i], L"--rejoueur") == 0 && argc == 2) {
            Rangement rangement;
            if (rangement_machine(&rangement) && preparer_rangement(&rangement) == RANGEMENT_PRET)
                ecrire_dans_journal(&rangement, L"rejoueur");
            return executer_rejoueur();
        }
        else if (wcscmp(argv[i], L"--par-le-rejoueur") == 0)
            toujours_par_le_rejoueur();
        else if (wcscmp(argv[i], L"--lance-par-service") == 0) {
            poste.nom_evenement_arret = NOM_EVENEMENT_ARRET_SERVICE;
            poste.mode_essai_possible = 1;
            poste.publier_etat = 1;
            remplacer_ctrl_alt_fin(demander_ctrl_alt_suppr);
        }
        else if (argv[i][0] != L'-' && !adresse[0])
            WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, adresse, sizeof adresse, NULL, NULL);
        else {
            afficher_utilisation();
            return 2;
        }
    }
    if (installer || desinstaller || port_regle) {
        int autres = poste.rangement_machine || appairer || journal_fichier || poste.nouvelle_identite ||
                     poste.appairer_sans_question || poste.nom_evenement_arret;
        if (autres || installer + desinstaller + (port_regle != 0) > 1 ||
            (installer && tout_effacer) ||
            (!installer && (adresse[0] || poste.placement.cote != COTE_NON_PRECISE || poste.port)) ||
            (port_regle && tout_effacer)) {
            afficher_utilisation();
            return 2;
        }
        if (port_regle)
            return regler_port_service(port_regle);
        return installer ? installer_service(adresse, poste.placement.cote, poste.port) : desinstaller_service(tout_effacer);
    }
    if ((journal_fichier && !poste.rangement_machine) || (!adresse[0] && !poste.rangement_machine) || tout_effacer) {
        afficher_utilisation();
        return 2;
    }

    if (poste.rangement_machine) {
        Rangement rangement;
        EtatRangement etat = rangement_machine(&rangement) ? preparer_rangement(&rangement) : RANGEMENT_ECHEC;
        // Un dossier douteux ne reçoit pas le journal
        if (journal_fichier && etat == RANGEMENT_PRET && !ecrire_dans_journal(&rangement, L"partage"))
            return 1;
        if (droit_de_lecture_retire())
            printf("Un autre compte pouvait lire le dossier du partage : ce droit est retiré\n");
        if (etat == RANGEMENT_DOUTEUX) {
            printf("Le dossier %ls est modifiable par d'autres comptes que SYSTEM et les administrateurs : il a pu\n"
                   "recevoir une fausse liste de postes appairés. Le supprimer, puis relancer.\n", rangement.dossier);
            return CODE_DOSSIER_DOUTEUX;
        }
        if (etat == RANGEMENT_PRET) {
            static WCHAR dossier[MAX_PATH];
            wcscpy_s(dossier, MAX_PATH, rangement.dossier);
            poste.dossier_mises_a_jour = dossier;
            poste.cles_mises_a_jour = CLES_DU_PROJET;
            poste.nb_cles_mises_a_jour = NB_CLES_DU_PROJET;
            poste.mise_a_jour_recue = demander_mise_a_jour;
            rangement_reglages = rangement;
            poste.mises_a_jour_automatiques = mises_a_jour_automatiques;
            if (poste.publier_etat)
                chercher_sur_le_site();
            regler_reechelle_image_glisser(reechelle_image_glisser);
        }
        if (etat == RANGEMENT_PRET && !adresse[0]) {
            static Reglages reglages;
            int ligne;
            if (!charger_reglages(&rangement, &reglages, &ligne)) {
                printf("Réglages illisibles ou mal formés (ligne %d) : %ls\\reglages.txt\n", ligne, rangement.dossier);
                return 1;
            }
            // Les postes suspendus ne sont pas tentés ; une liste illisible est signalée par poste.c
            static PostesAppaires appaires;
            if (!charger_postes_appaires(&rangement, &appaires, &ligne))
                appaires.nombre = 0;
            nb_candidats = candidats_reglages(&reglages, &appaires, candidats, ports_candidats, MAX_TENTATIVES);
            // Personne à tenter : ce poste s'annonce et accepte un poste qui se connecte. Les postes suspendus sont
            // refusés, un poste inconnu passe par l'appairage.
            if (nb_candidats == 0) {
                int aucun_connu = !reglages.adresse[0] && reglages.nb_postes == 0 && reglages.nb_candidats == 0;
                printf(aucun_connu ? "Aucun poste connu : écoute seule, jusqu'au choix d'un poste dans la page "
                                     "Postes\n"
                                   : "Aucun poste à tenter (postes suspendus) : écoute seule\n");
                poste.ecoute_seule = 1;
            }
            for (int k = 0; k < nb_candidats; k++)
                noms_candidats[k] = candidats[k];
            poste.candidats = noms_candidats;
            poste.nb_candidats = nb_candidats;
            poste.ports_candidats = ports_candidats;
            rangement_reglages = rangement;
            poste.liaison_etablie = noter_la_liaison;
            if (reglages.choix[0] && reglages.ecoute_seule) {
                poste.ecoute_seule = 1;
                printf("Poste choisi dans la fenêtre des postes : %s ; écoute seule, accepté s'il se connecte\n",
                       reglages.choix);
            } else if (reglages.choix[0]) {
                printf("Poste choisi dans la fenêtre des postes : %s, seul tenté\n", reglages.choix);
            }
            // Le poste attendu est le seul tenté et accepté
            const char *attendu = poste_attendu(&reglages, &appaires);
            poste.poste_attendu = attendu[0] ? attendu : NULL;
            if (attendu[0] && !reglages.choix[0])
                printf("Poste attendu : %s, dernier joint\n", attendu);
            poste.adresses_connues = adresses_connues;
            strcpy_s(adresse, sizeof adresse, candidats[0]);
            if (poste.placement.cote == COTE_NON_PRECISE) {
                poste.placement = placement_du_poste(&reglages, attendu);
                poste.placement_regle = lire_le_placement;
            }
            poste.placement_change = noter_le_placement;
            if (!poste.port)
                prendre_un_port(&rangement, &reglages);
            printf("Réglages lus : autre poste %s, côté %s, port %u\n", adresse[0] ? adresse : "aucun à tenter",
                   poste.placement.cote == COTE_NON_PRECISE ? "non précisé" : mot_cote(poste.placement.cote),
                   (unsigned)poste.port);
        }
    }

    poste.adresse = adresse[0] ? adresse : NULL;
    poste.alterner = 1;
    poste.decouverte = 1;
    // Une fenêtre dont l'image change beaucoup part en flux vidéo, les autres en tuiles
    poste.video = VIDEO_AUTO;
    if (!ouvrir_poste()) {
        if (partage_suspendu())
            rester_suspendu();
        return 1;
    }
    if (appairer) {
        printf("Appairage seul : arrêt\n");
        fermer_poste_ouvert();
        return 0;
    }
    int reussi = demarrer_poste(GetModuleHandleW(NULL));
    if (reussi)
        patienter(INFINITE);
    // En mode essai, le programme attend l'arrêt demandé par le service avant de retirer ses écrans
    int retires = reussi && mode_essai_demande() ? garder_les_ecrans_pour_les_essais() : arreter_poste();
    return reussi && retires ? 0 : 1;
}
