// Tests des réglages rangés sur le poste : lecture, refus des fichiers mal formés, écriture puis relecture.
#include "reglages.h"

#include "protocole.h"

#include <stdio.h>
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

static int lire(const char *texte, Reglages *r, int *ligne)
{
    return lire_reglages(texte, strlen(texte), r, ligne);
}

// Champ par champ : les octets de remplissage de la structure ne sont pas forcément nuls
static int memes(const Reglages *a, const Reglages *b)
{
    return strcmp(a->adresse, b->adresse) == 0 && a->cote == b->cote && a->port == b->port &&
           a->alignement == b->alignement && a->date_cote == b->date_cote && a->ecart_cote == b->ecart_cote &&
           a->decalage_x == b->decalage_x && a->decalage_y == b->decalage_y;
}

static void tester_lecture(void)
{
    Reglages r;
    int ligne = -1;
    VERIFIER(lire("", &r, &ligne) && r.adresse[0] == 0 && r.cote == COTE_NON_PRECISE && ligne == 0);
    VERIFIER(lire("# commentaire\r\n\r\nadresse=pc-fixe\r\ncote=gauche\r\n", &r, &ligne));
    VERIFIER(strcmp(r.adresse, "pc-fixe") == 0 && r.cote == COTE_GAUCHE);
    VERIFIER(lire("cote=droite\nadresse=192.168.1.7", &r, &ligne));
    VERIFIER(strcmp(r.adresse, "192.168.1.7") == 0 && r.cote == COTE_DROITE);
    VERIFIER(lire("cote=auto\n", &r, &ligne) && r.cote == COTE_NON_PRECISE && r.adresse[0] == 0);
    // Nom accentué : l'UTF-8 passe tel quel
    VERIFIER(lire("adresse=poste-noël\n", &r, &ligne) && strcmp(r.adresse, "poste-noël") == 0);
    // Port : absent, il vaut celui du protocole
    VERIFIER(r.port == 0 && port_reglages(&r) == PORT_PARTAGE);
    VERIFIER(lire("adresse=pc-fixe\nport=47900\n", &r, &ligne) && r.port == 47900 && port_reglages(&r) == 47900);
    VERIFIER(lire("port=1024\n", &r, &ligne) && r.port == 1024);
    VERIFIER(lire("port=65535\n", &r, &ligne) && r.port == 65535);
}

static void tester_refus(void)
{
    Reglages r;
    int ligne = 0;
    const char *refuses[] = {
        "adresse=pc-fixe\nvitesse=1234\n",     // clé inconnue
        "adresse=pc-fixe\nadresse=autre\n",    // clé répétée
        "port=47900\nport=47901\n",
        "port=1023\n",                         // port réservé
        "port=65536\n",                        // trop grand
        "port=99999999999\n",
        "port=047900\n",                       // zéro en tête
        "port=0\n",
        "port=\n",
        "port=-1\n",
        "port=47 900\n",
        "adresse=pc-fixe\ncote=haut\n",        // valeur inconnue
        "adresse=pc-fixe\ncote=gauche\ncote=droite\n",
        "cote=dessus\nalignement=milieu\n",    // valeur inconnue
        "date_cote=demain\n",
        "ecart_cote=-\n",
        "ecart_cote=999999\n",
        "adresse=\n",                          // adresse vide
        "adresse=pc 2016\n",                   // espace
        "adresse = pc-fixe\n",                 // espaces autour du signe égal
        "adresse=pc-fixe\nn'importe quoi\n",   // pas de signe égal
        "\n\nadresse=a\tb\n",                  // caractère de commande
    };
    const int lignes[] = {2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 3, 2, 1, 1, 1, 1, 1, 1, 2, 3};
    VERIFIER(sizeof lignes / sizeof lignes[0] == sizeof refuses / sizeof refuses[0]);
    for (size_t k = 0; k < sizeof refuses / sizeof refuses[0]; k++) {
        VERIFIER(!lire(refuses[k], &r, &ligne) && ligne == lignes[k]);
        VERIFIER(r.adresse[0] == 0 && r.cote == COTE_NON_PRECISE && r.port == 0);
    }
    // Adresse trop longue
    char longue[TAILLE_MAX_ADRESSE + 20] = "adresse=";
    memset(longue + 8, 'a', TAILLE_MAX_ADRESSE);
    longue[8 + TAILLE_MAX_ADRESSE] = 0;
    VERIFIER(!lire(longue, &r, &ligne) && ligne == 1);
}

static void tester_ecriture(void)
{
    char tampon[TAILLE_MAX_REGLAGES];
    Reglages r = {"pc-fixe", COTE_DROITE}, relus;
    int ligne;
    size_t taille = ecrire_reglages(&r, tampon, sizeof tampon);
    VERIFIER(taille > 0 && taille < sizeof tampon);
    VERIFIER(lire_reglages(tampon, taille, &relus, &ligne) && memes(&r, &relus));
    VERIFIER(strstr(tampon, "adresse=pc-fixe\n") != NULL && strstr(tampon, "cote=droite\n") != NULL);
    // Sans port réglé, pas de ligne port=
    VERIFIER(strstr(tampon, "port") == NULL);

    // Port réglé : écrit puis relu
    Reglages avec_port = {"pc-fixe", COTE_GAUCHE, 47900};
    taille = ecrire_reglages(&avec_port, tampon, sizeof tampon);
    VERIFIER(taille > 0 && strstr(tampon, "port=47900\n") != NULL);
    VERIFIER(lire_reglages(tampon, taille, &relus, &ligne) && memes(&avec_port, &relus));
    // Place complète : écrite puis relue
    Reglages place = {"pc-fixe", COTE_DESSOUS, .alignement = ALIGNE_CENTRE, .date_cote = 1797000000, .ecart_cote = -165};
    taille = ecrire_reglages(&place, tampon, sizeof tampon);
    VERIFIER(strstr(tampon, "cote=dessous\nalignement=centre\necart_cote=-165\ndate_cote=1797000000\n") != NULL);
    VERIFIER(lire_reglages(tampon, taille, &relus, &ligne) && memes(&place, &relus));
    // Placement libre : son décalage écrit puis relu
    Reglages libre = {"pc-fixe", COTE_LIBRE, .date_cote = 1797000001, .decalage_x = -1920, .decalage_y = 56};
    taille = ecrire_reglages(&libre, tampon, sizeof tampon);
    VERIFIER(strstr(tampon, "cote=libre\ndecalage_x=-1920\ndecalage_y=56\ndate_cote=1797000001\n") != NULL);
    VERIFIER(lire_reglages(tampon, taille, &relus, &ligne) && memes(&libre, &relus));
    ReglagePlacement retour = placement_reglages(&relus);
    VERIFIER(retour.cote == COTE_LIBRE && retour.decalage_x == -1920 && retour.decalage_y == 56);
    // Port réservé : refusé, il ne se relirait pas
    Reglages reserve = {"pc-fixe", COTE_GAUCHE, 80};
    VERIFIER(ecrire_reglages(&reserve, tampon, sizeof tampon) == 0);

    // Sans adresse : seul le côté est écrit
    Reglages sans = {"", COTE_NON_PRECISE};
    taille = ecrire_reglages(&sans, tampon, sizeof tampon);
    VERIFIER(taille > 0 && strstr(tampon, "adresse") == NULL && strstr(tampon, "cote=auto\n") != NULL);
    VERIFIER(lire_reglages(tampon, taille, &relus, &ligne) && memes(&sans, &relus));

    // Adresse avec espace : refusée, elle ne se relirait pas
    Reglages espace = {"pc 2016", COTE_GAUCHE};
    VERIFIER(ecrire_reglages(&espace, tampon, sizeof tampon) == 0);
    // Tampon trop petit
    VERIFIER(ecrire_reglages(&r, tampon, 10) == 0);

    // Adresse et port de longueur maximale : écrits puis relus
    Reglages longue = {"", COTE_GAUCHE, 65535};
    memset(longue.adresse, 'b', TAILLE_MAX_ADRESSE - 1);
    taille = ecrire_reglages(&longue, tampon, sizeof tampon);
    VERIFIER(taille > 0 && lire_reglages(tampon, taille, &relus, &ligne) && memes(&longue, &relus));
}

static void tester_postes(void)
{
    Reglages r;
    int ligne;
    const char *texte = "adresse=pc-fixe\ncote=auto\n"
                        "poste=PORTABLE-BIS 192.168.1.36 192.168.1.41\n"
                        "poste=PC-FIXE 192.168.1.7\n"
                        "candidat=bureau\ncandidat=10.1.2.3\n"
                        "dernier=PC-FIXE\n";
    VERIFIER(lire(texte, &r, &ligne));
    VERIFIER(r.nb_postes == 2 && strcmp(r.postes[0].nom, "PORTABLE-BIS") == 0 && r.postes[0].nb_adresses == 2);
    VERIFIER(strcmp(r.postes[0].adresses[1], "192.168.1.41") == 0 && r.postes[1].nb_adresses == 1);
    VERIFIER(r.nb_candidats == 2 && strcmp(r.candidats[1], "10.1.2.3") == 0 && strcmp(r.dernier, "PC-FIXE") == 0);
    VERIFIER(lire("poste=SEUL\n", &r, &ligne) && r.nb_postes == 1 && r.postes[0].nb_adresses == 0);

    // Écrit puis relu à l'identique
    VERIFIER(lire(texte, &r, &ligne));
    char tampon[TAILLE_MAX_REGLAGES];
    size_t taille = ecrire_reglages(&r, tampon, sizeof tampon);
    VERIFIER(taille > 0 && strstr(tampon, "poste=PORTABLE-BIS 192.168.1.36 192.168.1.41\n") != NULL);
    Reglages relus;
    VERIFIER(lire_reglages(tampon, taille, &relus, &ligne));
    VERIFIER(relus.nb_postes == 2 && relus.nb_candidats == 2 && strcmp(relus.dernier, "PC-FIXE") == 0 &&
             strcmp(relus.postes[1].adresses[0], "192.168.1.7") == 0 && strcmp(relus.adresse, "pc-fixe") == 0);

    // Refus
    const char *refuses[] = {
        "poste=\n", "poste=A  192.168.1.1\n", "poste=A 192.168.1.1 \n", "poste=A 1 2 3 4 5\n",
        "poste=A 1\nposte=a 2\n",  // même poste, casse ignorée
        "candidat=\n", "candidat=a b\n", "dernier=A\ndernier=B\n", "dernier=\n",
    };
    for (size_t k = 0; k < sizeof refuses / sizeof refuses[0]; k++)
        VERIFIER(!lire(refuses[k], &r, &ligne) && ligne > 0 && r.nb_postes == 0 && r.nb_candidats == 0);
    char trop[4096] = "";
    for (int k = 0; k <= MAX_POSTES_CONNUS; k++)
        snprintf(trop + strlen(trop), sizeof trop - strlen(trop), "poste=P%d 10.0.0.%d\n", k, k);
    VERIFIER(!lire(trop, &r, &ligne) && ligne == MAX_POSTES_CONNUS + 1);
}

static int rang(const Reglages *r, const char *nom)
{
    for (int k = 0; k < r->nb_postes; k++)
        if (strcmp(r->postes[k].nom, nom) == 0)
            return k;
    return -1;
}

static void tester_noter_liaison(void)
{
    Reglages r;
    int ligne;
    VERIFIER(lire("adresse=pc-fixe\ncandidat=pc-fixe\ncandidat=10.1.2.3\n", &r, &ligne));
    // Premier joint : poste créé, candidat qui le désignait retiré
    VERIFIER(noter_liaison(&r, "PC-FIXE", "192.168.1.7", 0, "pc-fixe"));
    VERIFIER(r.nb_postes == 1 && r.postes[0].nb_adresses == 1 && strcmp(r.postes[0].adresses[0], "192.168.1.7") == 0);
    VERIFIER(strcmp(r.dernier, "PC-FIXE") == 0 && r.nb_candidats == 1 && strcmp(r.candidats[0], "10.1.2.3") == 0);
    // Rien de neuf : pas de changement
    VERIFIER(!noter_liaison(&r, "PC-FIXE", "192.168.1.7", 0, NULL));
    VERIFIER(!noter_liaison(&r, "pc-fixe", "192.168.1.7", 0, NULL));
    // Le poste s'est connecté depuis une autre adresse (Wi-Fi), puis revient sur la première
    VERIFIER(noter_liaison(&r, "PC-FIXE", "192.168.1.41", 0, NULL));
    VERIFIER(r.postes[0].nb_adresses == 2 && strcmp(r.postes[0].adresses[0], "192.168.1.41") == 0);
    VERIFIER(noter_liaison(&r, "PC-FIXE", "192.168.1.7", 0, NULL));
    VERIFIER(r.postes[0].nb_adresses == 2 && strcmp(r.postes[0].adresses[0], "192.168.1.7") == 0 &&
             strcmp(r.postes[0].adresses[1], "192.168.1.41") == 0);
    // Au plus MAX_ADRESSES_POSTE adresses : la plus ancienne sort
    char ip[32];
    for (int k = 0; k < MAX_ADRESSES_POSTE + 2; k++) {
        snprintf(ip, sizeof ip, "10.9.9.%d", k);
        noter_liaison(&r, "PC-FIXE", ip, 0, NULL);
    }
    VERIFIER(r.postes[0].nb_adresses == MAX_ADRESSES_POSTE);
    snprintf(ip, sizeof ip, "10.9.9.%d", MAX_ADRESSES_POSTE + 1);
    VERIFIER(strcmp(r.postes[0].adresses[0], ip) == 0);
    // Un autre poste passe en tête et devient le dernier
    VERIFIER(noter_liaison(&r, "PORTABLE-BIS", "192.168.1.36", 0, "10.1.2.3"));
    VERIFIER(r.nb_postes == 2 && strcmp(r.postes[0].nom, "PORTABLE-BIS") == 0 && strcmp(r.dernier, "PORTABLE-BIS") == 0);
    VERIFIER(r.nb_candidats == 0);
    VERIFIER(noter_liaison(&r, "PC-FIXE", NULL, 0, NULL) && strcmp(r.postes[0].nom, "PC-FIXE") == 0);
    // Nom qui ne se relirait pas : ignoré
    VERIFIER(!noter_liaison(&r, "POSTE AVEC ESPACE", "10.0.0.1", 0, NULL) && r.nb_postes == 2);
    // Liste pleine : le moins récent laisse sa place
    for (int k = 0; k < MAX_POSTES_CONNUS + 3; k++) {
        char nom[16];
        snprintf(nom, sizeof nom, "P%d", k);
        noter_liaison(&r, nom, "10.0.0.1", 0, NULL);
    }
    snprintf(ip, sizeof ip, "P%d", MAX_POSTES_CONNUS + 2);
    VERIFIER(r.nb_postes == MAX_POSTES_CONNUS && strcmp(r.postes[0].nom, ip) == 0);
    VERIFIER(rang(&r, "PC-FIXE") < 0 && rang(&r, "PORTABLE-BIS") < 0 && rang(&r, "P3") == MAX_POSTES_CONNUS - 1);
    char tampon[TAILLE_MAX_REGLAGES];
    size_t taille = ecrire_reglages(&r, tampon, sizeof tampon);
    Reglages relus;
    VERIFIER(taille > 0 && lire_reglages(tampon, taille, &relus, &ligne) && relus.nb_postes == MAX_POSTES_CONNUS);
}

static void tester_candidats(void)
{
    Reglages r;
    int ligne;
    VERIFIER(lire("adresse=pc-fixe\n"
                  "poste=PORTABLE-BIS 192.168.1.36 192.168.1.41\n"
                  "poste=PC-FIXE 192.168.1.7\n"
                  "poste=VIEUX 10.0.0.9\n"
                  "candidat=10.1.2.3\ncandidat=192.168.1.7\n"
                  "dernier=PC-FIXE\n",
                  &r, &ligne));
    char liste[MAX_TENTATIVES][TAILLE_MAX_ADRESSE];
    uint16_t ports[MAX_TENTATIVES];
    // Le dernier poste est attendu seul : son nom, puis ses adresses
    VERIFIER(strcmp(poste_attendu(&r, NULL), "PC-FIXE") == 0);
    int n = candidats_reglages(&r, NULL, liste, ports, MAX_TENTATIVES);
    VERIFIER(n == 2 && strcmp(liste[0], "PC-FIXE") == 0 && strcmp(liste[1], "192.168.1.7") == 0);
    VERIFIER(candidats_reglages(&r, NULL, liste, ports, 1) == 1);
    // Dernier poste suspendu (reconnu à son nom) : plus attendu ; comme au premier lancement, adresse= (celle du
    // poste suspendu, écartée), les autres postes, les candidats sans doublon
    PostesAppaires appaires = {0};
    appaires.nombre = 1;
    snprintf(appaires.postes[0].nom, sizeof appaires.postes[0].nom, "pc-fixe");
    appaires.postes[0].suspendu = 1;
    VERIFIER(poste_attendu(&r, &appaires)[0] == 0);
    n = candidats_reglages(&r, &appaires, liste, ports, MAX_TENTATIVES);
    const char *attendus[] = {"PORTABLE-BIS", "192.168.1.36", "192.168.1.41", "VIEUX", "10.0.0.9", "10.1.2.3",
                              "192.168.1.7"};
    VERIFIER(n == (int)(sizeof attendus / sizeof attendus[0]));
    for (int k = 0; k < n && k < (int)(sizeof attendus / sizeof attendus[0]); k++)
        VERIFIER(strcmp(liste[k], attendus[k]) == 0);
    // Sans dernier poste (premier lancement) : tout, adresse= d'abord
    Reglages premier;
    VERIFIER(lire("adresse=pc-fixe\nposte=PORTABLE-BIS 192.168.1.36\ncandidat=10.1.2.3\n", &premier, &ligne));
    VERIFIER(poste_attendu(&premier, NULL)[0] == 0);
    n = candidats_reglages(&premier, NULL, liste, ports, MAX_TENTATIVES);
    VERIFIER(n == 4 && strcmp(liste[0], "pc-fixe") == 0 && strcmp(liste[3], "10.1.2.3") == 0);
    // Dernier poste sans ligne poste= (fichier écrit à la main) : pas attendu
    VERIFIER(lire("adresse=pc-fixe\ndernier=INCONNU\n", &premier, &ligne) && poste_attendu(&premier, NULL)[0] == 0);
    // Choix dans la fenêtre : ce poste seul, son nom, l'adresse où il a été vu, ses adresses connues
    Reglages choisi = r;
    VERIFIER(lire("adresse=pc-fixe\nposte=PORTABLE-BIS 192.168.1.36 192.168.1.41\nposte=PC-FIXE 192.168.1.7\n"
                  "candidat=10.1.2.3\ndernier=PC-FIXE\nchoix=PORTABLE-BIS 192.168.1.50\n",
                  &choisi, &ligne));
    VERIFIER(strcmp(choisi.choix, "PORTABLE-BIS") == 0 && strcmp(choisi.adresse_choix, "192.168.1.50") == 0);
    n = candidats_reglages(&choisi, NULL, liste, ports, MAX_TENTATIVES);
    VERIFIER(n == 4 && strcmp(liste[0], "PORTABLE-BIS") == 0 && strcmp(liste[1], "192.168.1.50") == 0 &&
             strcmp(liste[2], "192.168.1.36") == 0 && strcmp(liste[3], "192.168.1.41") == 0);
    // Choix d'un poste inconnu, sans adresse : son nom seul
    VERIFIER(lire("adresse=pc-fixe\nchoix=NOUVEAU\n", &choisi, &ligne) && choisi.adresse_choix[0] == 0);
    n = candidats_reglages(&choisi, NULL, liste, ports, MAX_TENTATIVES);
    VERIFIER(n == 1 && strcmp(liste[0], "NOUVEAU") == 0);
    // Écrit puis relu
    VERIFIER(lire("choix=NOUVEAU 10.0.0.5\n", &choisi, &ligne));
    char texte_choix[TAILLE_MAX_REGLAGES];
    size_t taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "choix=NOUVEAU 10.0.0.5\n") != NULL);
    // Effacé par la liaison avec ce poste, pas par une autre
    VERIFIER(noter_liaison(&choisi, "AUTRE", "10.0.0.9", 0, NULL) && strcmp(choisi.choix, "NOUVEAU") == 0);
    VERIFIER(noter_liaison(&choisi, "nouveau", "10.0.0.5", 0, "10.0.0.5") && choisi.choix[0] == 0 &&
             choisi.adresse_choix[0] == 0);
    // Écoute seule : lue, écrite avec le choix seulement, effacée avec lui
    VERIFIER(lire("choix=NOUVEAU\necoute_seule=oui\n", &choisi, &ligne) && choisi.ecoute_seule == 1);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "ecoute_seule=oui\n") != NULL);
    VERIFIER(noter_liaison(&choisi, "NOUVEAU", "10.0.0.5", 0, NULL) && choisi.ecoute_seule == 0);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "ecoute_seule") == NULL);
    VERIFIER(!lire("ecoute_seule=non\n", &choisi, &ligne) && !lire("ecoute_seule=oui\necoute_seule=oui\n", &choisi,
                                                                   &ligne));
    // Remise à l'échelle de l'image du glisser : seulement débrayée, gardée par la liaison
    VERIFIER(lire("dernier=A\n", &choisi, &ligne) && choisi.sans_reechelle_image_glisser == 0);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "reechelle_image_glisser") == NULL);
    VERIFIER(lire("reechelle_image_glisser=non\n", &choisi, &ligne) && choisi.sans_reechelle_image_glisser == 1);
    VERIFIER(noter_liaison(&choisi, "NOUVEAU", "10.0.0.5", 0, NULL) && choisi.sans_reechelle_image_glisser == 1);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "reechelle_image_glisser=non\n") != NULL);
    VERIFIER(!lire("reechelle_image_glisser=oui\n", &choisi, &ligne) &&
             !lire("reechelle_image_glisser=non\nreechelle_image_glisser=non\n", &choisi, &ligne) && ligne == 2);
    // Mises à jour automatiques : décochées au départ, gardées par la liaison
    VERIFIER(lire("dernier=A\n", &choisi, &ligne) && choisi.mises_a_jour_automatiques == 0);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "mises_a_jour_automatiques") == NULL);
    VERIFIER(lire("mises_a_jour_automatiques=oui\n", &choisi, &ligne) && choisi.mises_a_jour_automatiques == 1);
    VERIFIER(noter_liaison(&choisi, "NOUVEAU", "10.0.0.5", 0, NULL) && choisi.mises_a_jour_automatiques == 1);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "mises_a_jour_automatiques=oui\n") != NULL);
    VERIFIER(!lire("mises_a_jour_automatiques=non\n", &choisi, &ligne) &&
             !lire("mises_a_jour_automatiques=oui\nmises_a_jour_automatiques=oui\n", &choisi, &ligne) && ligne == 2);
    // Recherche de chaque semaine : même chose
    VERIFIER(lire("dernier=A\n", &choisi, &ligne) && choisi.recherche_hebdomadaire == 0);
    VERIFIER(lire("recherche_hebdomadaire=oui\n", &choisi, &ligne) && choisi.recherche_hebdomadaire == 1);
    taille_choix = ecrire_reglages(&choisi, texte_choix, sizeof texte_choix);
    VERIFIER(taille_choix > 0 && strstr(texte_choix, "recherche_hebdomadaire=oui\n") != NULL);
    VERIFIER(!lire("recherche_hebdomadaire=non\n", &choisi, &ligne) &&
             !lire("recherche_hebdomadaire=oui\nrecherche_hebdomadaire=oui\n", &choisi, &ligne) && ligne == 2);
    // Choisi par son adresse : effacé par la liaison venue de cette adresse
    VERIFIER(lire("choix=10.0.0.5\n", &choisi, &ligne));
    VERIFIER(noter_liaison(&choisi, "NOUVEAU", "10.0.0.5", 0, NULL) && choisi.choix[0] == 0);
    // Refus : répété, nom vide, adresse vide après l'espace
    VERIFIER(!lire("choix=A\nchoix=B\n", &choisi, &ligne) && ligne == 2);
    VERIFIER(!lire("choix=\n", &choisi, &ligne) && !lire("choix=A \n", &choisi, &ligne) &&
             !lire("choix=A 1 2\n", &choisi, &ligne));

    // Pour la reprise : le poste perdu seul, son nom puis toutes ses adresses
    char reprise[MAX_ADRESSES_REPRISE][TAILLE_MAX_ADRESSE];
    n = adresses_du_poste(&r, "portable-bis", reprise, MAX_ADRESSES_REPRISE);
    VERIFIER(n == 3 && strcmp(reprise[0], "PORTABLE-BIS") == 0 && strcmp(reprise[1], "192.168.1.36") == 0 &&
             strcmp(reprise[2], "192.168.1.41") == 0);
    VERIFIER(adresses_du_poste(&r, "INCONNU", reprise, MAX_ADRESSES_REPRISE) == 0);
    // Port d'un poste : appris à la liaison, écrit s'il n'est pas le port habituel, donné avec chaque adresse
    Reglages avec_port;
    char ecrit[TAILLE_MAX_REGLAGES];
    VERIFIER(lire("poste=SALON 10.0.0.5\ndernier=SALON\n", &avec_port, &ligne) && !avec_port.postes[0].port);
    VERIFIER(!noter_liaison(&avec_port, "SALON", "10.0.0.5", PORT_PARTAGE, NULL));
    VERIFIER(noter_liaison(&avec_port, "SALON", "10.0.0.5", 50123, NULL) && avec_port.postes[0].port == 50123);
    VERIFIER(!noter_liaison(&avec_port, "SALON", "10.0.0.5", 0, NULL) && avec_port.postes[0].port == 50123);
    size_t taille_port = ecrire_reglages(&avec_port, ecrit, sizeof ecrit);
    VERIFIER(taille_port > 0 && strstr(ecrit, "poste=SALON 10.0.0.5\nport_poste=SALON 50123\n") != NULL);
    VERIFIER(lire_reglages(ecrit, taille_port, &avec_port, &ligne) && avec_port.postes[0].port == 50123);
    VERIFIER(candidats_reglages(&avec_port, NULL, liste, ports, MAX_TENTATIVES) == 2 && ports[0] == 50123 &&
             ports[1] == 50123);
    VERIFIER(noter_liaison(&avec_port, "SALON", "10.0.0.5", PORT_PARTAGE, NULL) && !avec_port.postes[0].port);
    taille_port = ecrire_reglages(&avec_port, ecrit, sizeof ecrit);
    VERIFIER(taille_port > 0 && strstr(ecrit, "port_poste") == NULL);
    // Refus : poste inconnu, port absent ou hors bornes, ligne répétée
    VERIFIER(!lire("port_poste=SALON 50123\n", &avec_port, &ligne) && ligne == 1);
    VERIFIER(!lire("poste=SALON\nport_poste=SALON\n", &avec_port, &ligne) &&
             !lire("poste=SALON\nport_poste=SALON 80\n", &avec_port, &ligne) &&
             !lire("poste=SALON\nport_poste=SALON 50123\nport_poste=SALON 50124\n", &avec_port, &ligne));
    // Port de ce poste : choisi par le partage, sauf s'il en est imposé un
    VERIFIER(lire("port_choisi=47812\n", &avec_port, &ligne) && port_reglages(&avec_port) == 47812);
    taille_port = ecrire_reglages(&avec_port, ecrit, sizeof ecrit);
    VERIFIER(taille_port > 0 && strstr(ecrit, "port_choisi=47812\n") != NULL && strstr(ecrit, "port=") == NULL);
    VERIFIER(lire("port=47900\nport_choisi=47812\n", &avec_port, &ligne) && port_reglages(&avec_port) == 47900);
    VERIFIER(!lire("port_choisi=80\n", &avec_port, &ligne) && !lire("port_choisi=1024\nport_choisi=1025\n", &avec_port, &ligne));
    // Port donné avec le poste choisi : il l'emporte sur le port retenu, à toutes ses adresses, et part avec le choix
    VERIFIER(lire("poste=SALON 10.0.0.5\nport_poste=SALON 50123\nchoix=SALON\nport_choix=50124\n", &avec_port, &ligne));
    VERIFIER(candidats_reglages(&avec_port, NULL, liste, ports, MAX_TENTATIVES) == 2 && ports[0] == 50124 &&
             ports[1] == 50124);
    taille_port = ecrire_reglages(&avec_port, ecrit, sizeof ecrit);
    VERIFIER(taille_port > 0 && strstr(ecrit, "choix=SALON\nport_choix=50124\n") != NULL);
    VERIFIER(noter_liaison(&avec_port, "SALON", "10.0.0.5", 50124, NULL) && !avec_port.port_choix && !avec_port.choix[0] &&
             avec_port.postes[0].port == 50124);
    // Candidat avec son port : séparés pour la tentative, retiré une fois joint
    VERIFIER(lire("candidat=BUREAU:47900\ncandidat=fe80::1\n", &avec_port, &ligne));
    VERIFIER(candidats_reglages(&avec_port, NULL, liste, ports, MAX_TENTATIVES) == 2 && strcmp(liste[0], "BUREAU") == 0 &&
             ports[0] == 47900 && strcmp(liste[1], "fe80::1") == 0 && ports[1] == 0);
    VERIFIER(noter_liaison(&avec_port, "bureau", "10.0.0.6", 47900, NULL) && avec_port.nb_candidats == 1);
    char seul[TAILLE_MAX_ADRESSE];
    VERIFIER(separer_port("SALON", seul) == 0 && strcmp(seul, "SALON") == 0);
    VERIFIER(separer_port("10.0.0.5:47900", seul) == 47900 && strcmp(seul, "10.0.0.5") == 0);
    VERIFIER(separer_port("SALON:80", seul) == 0 && strcmp(seul, "SALON:80") == 0);
    VERIFIER(separer_port(":47900", seul) == 0 && separer_port("fe80::1:47900", seul) == 0);
    // Rien de réglé : aucun candidat
    Reglages vide;
    VERIFIER(lire("cote=auto\n", &vide, &ligne) && candidats_reglages(&vide, NULL, liste, ports, MAX_TENTATIVES) == 0);
}

// Deux postes reliés tour à tour, placés chacun de son côté : chacun retrouve sa place
static void tester_place_par_poste(void)
{
    static Reglages r;
    memset(&r, 0, sizeof r);
    const ReglagePlacement a_droite = { COTE_DROITE, ALIGNE_CENTRE, 1000, 12 };
    const ReglagePlacement a_gauche = { COTE_GAUCHE, ALIGNE_DEBUT, 2000 };
    noter_liaison(&r, "PORTABLE-BIS", "192.168.1.36", 0, NULL);
    regler_placement(&r, &a_droite);
    noter_liaison(&r, "TROISIEME", "192.168.1.16", 0, NULL);
    regler_placement(&r, &a_gauche);
    noter_liaison(&r, "PORTABLE-BIS", "192.168.1.36", 0, NULL);
    ReglagePlacement lue = placement_reglages(&r);
    VERIFIER(memes_placements(&lue, &a_droite) && lue.date == 1000);
    noter_liaison(&r, "TROISIEME", "192.168.1.16", 0, NULL);
    lue = placement_reglages(&r);
    VERIFIER(memes_placements(&lue, &a_gauche) && lue.date == 2000);

    // Un poste jamais placé ne reprend pas la place d'un autre
    lue = placement_du_poste(&r, "NOUVEAU");
    VERIFIER(lue.cote == COTE_NON_PRECISE && lue.date == 0);
    noter_liaison(&r, "NOUVEAU", "192.168.1.50", 0, NULL);
    lue = placement_reglages(&r);
    VERIFIER(lue.cote == COTE_NON_PRECISE && lue.date == 0);

    // Place reprise de l'autre poste avant que la liaison soit notée, relue du fichier, puis retrouvée à la liaison
    const ReglagePlacement libre = { COTE_LIBRE, ALIGNE_DEBUT, 3000, 0, -1280, 40 };
    regler_placement_du_poste(&r, "QUATRIEME", &libre);
    lue = placement_reglages(&r);
    VERIFIER(lue.cote == COTE_NON_PRECISE);
    char texte[TAILLE_MAX_REGLAGES];
    static Reglages relus;
    int ligne;
    size_t taille = ecrire_reglages(&r, texte, sizeof texte);
    VERIFIER(taille && lire_reglages(texte, taille, &relus, &ligne));
    lue = placement_du_poste(&relus, "portable-bis");
    VERIFIER(memes_placements(&lue, &a_droite) && lue.date == 1000);
    lue = placement_du_poste(&relus, "TROISIEME");
    VERIFIER(memes_placements(&lue, &a_gauche) && lue.date == 2000);
    noter_liaison(&relus, "QUATRIEME", "192.168.1.51", 0, NULL);
    lue = placement_reglages(&relus);
    VERIFIER(memes_placements(&lue, &libre) && lue.date == 3000);

    // Côté donné à l'installation : pour le premier poste joint
    memset(&r, 0, sizeof r);
    regler_placement(&r, &a_gauche);
    noter_liaison(&r, "PORTABLE-BIS", "192.168.1.36", 0, NULL);
    lue = placement_du_poste(&r, "PORTABLE-BIS");
    VERIFIER(memes_placements(&lue, &a_gauche) && lue.date == 2000);

    static const char *const REFUSES[] = {
        "place_poste=X gauche debut 0 0 0 0\n",                     // poste inconnu
        "poste=X\nplace_poste=X gauche debut 0 0 0\n",              // mot manquant
        "poste=X\nplace_poste=X gauche debut 0 0 0 0 0\n",          // mot en trop
        "poste=X\nplace_poste=X ailleurs debut 0 0 0 0\n",
        "poste=X\nplace_poste=X gauche debut 999999 0 0 0\n",
        "poste=X\nplace_poste=X gauche debut 0 0 0 5\nplace_poste=X droite debut 0 0 0 5\n",
    };
    for (int k = 0; k < (int)(sizeof REFUSES / sizeof *REFUSES); k++)
        VERIFIER(!lire_reglages(REFUSES[k], strlen(REFUSES[k]), &relus, &ligne));
}

int main(void)
{
    tester_lecture();
    tester_refus();
    tester_ecriture();
    tester_postes();
    tester_noter_liaison();
    tester_place_par_poste();
    tester_candidats();
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
