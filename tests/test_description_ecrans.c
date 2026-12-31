// Tests de la description des écrans : lecture du texte, sérialisation, rejets et placement.
#include "description_ecrans.h"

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

static int ecran_est(const DescriptionEcran *e, int32_t x, int32_t y, uint32_t largeur, uint32_t hauteur,
                     uint16_t echelle)
{
    return e->x == x && e->y == y && e->largeur == largeur && e->hauteur == hauteur && e->echelle == echelle;
}

static void tester_lecture_texte(void)
{
    DescriptionPoste d;

    VERIFIER(lire_description_texte("1920x1080@100,1024x768@100,1024x768@100", &d));
    VERIFIER(d.nb_ecrans == 3);
    VERIFIER(ecran_est(&d.ecrans[0], 0, 0, 1920, 1080, 100) && d.ecrans[0].principal);
    VERIFIER(ecran_est(&d.ecrans[1], 1920, 0, 1024, 768, 100) && !d.ecrans[1].principal);
    VERIFIER(ecran_est(&d.ecrans[2], 2944, 0, 1024, 768, 100));

    // Échelle absente : 100 % ; positions données, dans le désordre : triées de gauche à droite
    VERIFIER(lire_description_texte("1024x768@125+1920+312,1920x1080+0+0,1024x768+-1024+0", &d));
    VERIFIER(d.nb_ecrans == 3);
    VERIFIER(ecran_est(&d.ecrans[0], -1024, 0, 1024, 768, 100) && !d.ecrans[0].principal);
    VERIFIER(ecran_est(&d.ecrans[1], 0, 0, 1920, 1080, 100) && d.ecrans[1].principal);
    VERIFIER(ecran_est(&d.ecrans[2], 1920, 312, 1024, 768, 125));

    // Même abscisse : le plus haut d'abord
    VERIFIER(lire_description_texte("1920x1080+0+1080,1920x1080+0+0", &d));
    VERIFIER(d.ecrans[0].y == 0 && d.ecrans[1].y == 1080);
}

static void tester_rejets_texte(void)
{
    DescriptionPoste d;
    const char *invalides[] = {
        "", "1920", "1920x", "x1080", "1920x1080,", "1920x1080@", "1920x1080@90", "1920x1080@600",
        "0x1080", "1920x0", "20000x1080", "1920x1080+0", "1920x1080+0+", "1920x1080+0+0,1024x768",
        "1920x1080;1024x768", "1920x1080 ",
        // Réserves de bord mal formées ou ne laissant aucune zone de travail
        "1920x1080[0,0,0]", "1920x1080[0,0,0,48", "1920x1080[0,0,0,48,0]", "1920x1080[,0,0,48]",
        "1920x1080[0,0,0,-48]", "1920x1080[0,540,0,540]", "1920x1080[1000,0,920,0]", "1920x1080[0,0,0,48]x",
    };
    for (size_t i = 0; i < sizeof invalides / sizeof invalides[0]; i++) {
        int lue = lire_description_texte(invalides[i], &d);
        if (lue)
            printf("Texte accepté à tort : \"%s\"\n", invalides[i]);
        VERIFIER(!lue);
    }
    // 17 écrans : un de trop
    char trop[512];
    size_t longueur = 0;
    for (int i = 0; i < MAX_ECRANS_POSTE + 1; i++)
        longueur += (size_t)snprintf(trop + longueur, sizeof trop - longueur, i ? ",800x600" : "800x600");
    VERIFIER(!lire_description_texte(trop, &d));
    // Signes et espaces que strtoul accepterait
    VERIFIER(!lire_description_texte(" 1920x1080", &d));
    VERIFIER(!lire_description_texte("+1920x1080", &d));
    VERIFIER(!lire_description_texte("1920x-1080", &d));
    VERIFIER(!lire_description_texte("1920x1080@+125", &d));
    VERIFIER(!lire_description_texte("1920x1080+ 0+0", &d));
}

static void tester_serialisation(void)
{
    DescriptionPoste d, relue;
    uint8_t tampon[512];

    VERIFIER(lire_description_texte("1024x768@125+1920+312,1920x1080+0+0[0,0,0,48],1024x768+-1024+0[10,20,30,300]", &d));
    size_t taille = serialiser_description_poste(&d, tampon, sizeof tampon);
    VERIFIER(taille == 4 + 3 * 29);
    VERIFIER(taille == taille_description_serialisee(&d));
    // Petit-boutiste : version 2, 3 écrans, puis x = -1024 = 0xFFFFFC00
    VERIFIER(tampon[0] == 2 && tampon[1] == 0 && tampon[2] == 3 && tampon[3] == 0);
    VERIFIER(tampon[4] == 0x00 && tampon[5] == 0xFC && tampon[6] == 0xFF && tampon[7] == 0xFF);
    // Réserves du premier écran, après l'octet « principal » (octet 24) : 10, 20, 30, 300 = 0x012C
    VERIFIER(tampon[25] == 10 && tampon[27] == 20 && tampon[29] == 30 && tampon[31] == 0x2C && tampon[32] == 0x01);

    VERIFIER(deserialiser_description_poste(tampon, taille, &relue));
    VERIFIER(descriptions_egales(&d, &relue));

    // Tampon trop petit pour écrire
    VERIFIER(serialiser_description_poste(&d, tampon, taille - 1) == 0);
    // Taille incohérente avec le nombre d'écrans annoncé
    VERIFIER(!deserialiser_description_poste(tampon, taille - 1, &relue));
    VERIFIER(!deserialiser_description_poste(tampon, taille + 1, &relue));
    VERIFIER(!deserialiser_description_poste(tampon, 3, &relue));

    // Version inconnue
    uint8_t modifie[512];
    memcpy(modifie, tampon, taille);
    modifie[0] = 1;
    VERIFIER(!deserialiser_description_poste(modifie, taille, &relue));
    modifie[0] = 3;
    VERIFIER(!deserialiser_description_poste(modifie, taille, &relue));
    // Nombre d'écrans nul ou trop grand
    memcpy(modifie, tampon, taille);
    modifie[2] = 0;
    VERIFIER(!deserialiser_description_poste(modifie, 4, &relue));
    modifie[2] = MAX_ECRANS_POSTE + 1;
    VERIFIER(!deserialiser_description_poste(modifie, 4 + (MAX_ECRANS_POSTE + 1) * 29, &relue));
    // Largeur nulle dans le premier écran (octets 12 à 15)
    memcpy(modifie, tampon, taille);
    memset(modifie + 12, 0, 4);
    VERIFIER(!deserialiser_description_poste(modifie, taille, &relue));
    // Échelle hors limites dans le premier écran (octets 20 et 21)
    memcpy(modifie, tampon, taille);
    modifie[20] = 50;
    modifie[21] = 0;
    VERIFIER(!deserialiser_description_poste(modifie, taille, &relue));
    // Réserve basse du premier écran (1024×768) portée à 758 : il ne resterait aucune zone de travail
    memcpy(modifie, tampon, taille);
    modifie[31] = 0xF6;
    modifie[32] = 0x02;
    VERIFIER(!deserialiser_description_poste(modifie, taille, &relue));
}

static void tester_reserves(void)
{
    DescriptionPoste d;
    VERIFIER(lire_description_texte("1920x1080[0,0,0,48],1024x768[5,6,7,8]", &d));
    VERIFIER(d.ecrans[0].reserve_bas == 48 && d.ecrans[0].reserve_gauche == 0 && d.ecrans[0].reserve_haut == 0 &&
             d.ecrans[0].reserve_droite == 0);
    VERIFIER(d.ecrans[1].reserve_gauche == 5 && d.ecrans[1].reserve_haut == 6 && d.ecrans[1].reserve_droite == 7 &&
             d.ecrans[1].reserve_bas == 8);
    // Sans crochets : aucune réserve
    VERIFIER(lire_description_texte("1920x1080@150+0+0", &d));
    VERIFIER(d.ecrans[0].reserve_bas == 0 && d.ecrans[0].echelle == 150);

    DescriptionEcran avec_barre = { 0 }, sans_barre = { 0 }, barre_haute = { 0 };
    avec_barre.reserve_bas = 48;
    barre_haute.reserve_bas = 72;
    ComparaisonReserves c = comparer_reserves(&avec_barre, &avec_barre);
    VERIFIER(!c.manque && !c.exces && c.difference[3] == 0);
    // Le poste distant réserve plus de place : le poste local doit en réserver davantage
    c = comparer_reserves(&barre_haute, &avec_barre);
    VERIFIER(c.manque && !c.exces && c.difference[3] == 24);
    // Le poste distant n'a pas de barre sur cet écran : le poste local en réserve trop
    c = comparer_reserves(&sans_barre, &avec_barre);
    VERIFIER(!c.manque && c.exces && c.difference[3] == -48);
    // Barre à gauche chez l'un, en bas chez l'autre : manque et excès à la fois
    DescriptionEcran a_gauche = { 0 };
    a_gauche.reserve_gauche = 48;
    c = comparer_reserves(&a_gauche, &avec_barre);
    VERIFIER(c.manque && c.exces && c.difference[0] == 48 && c.difference[3] == -48);

    DescriptionEcran presque = { 0 };
    presque.reserve_bas = 49;
    VERIFIER(comparer_barres(&avec_barre, &avec_barre) == BARRES_ACCORDEES);
    VERIFIER(comparer_barres(&sans_barre, &sans_barre) == BARRES_ACCORDEES);
    VERIFIER(comparer_barres(&avec_barre, &presque) == BARRES_ACCORDEES);
    VERIFIER(comparer_barres(&barre_haute, &avec_barre) == BARRES_DE_TAILLES_DIFFERENTES);
    VERIFIER(comparer_barres(&a_gauche, &avec_barre) == BARRES_SUR_D_AUTRES_BORDS);
    VERIFIER(comparer_barres(&sans_barre, &avec_barre) == BARRES_D_UN_SEUL_COTE);
    VERIFIER(comparer_barres(&avec_barre, &sans_barre) == BARRES_D_UN_SEUL_COTE);

    DescriptionPoste un = { .nb_ecrans = 2 }, autre = { .nb_ecrans = 2 };
    un.ecrans[1] = autre.ecrans[1] = avec_barre;
    autre.ecrans[1].x = 100;
    VERIFIER(memes_reserves(&un, &autre));
    autre.ecrans[1].reserve_bas = 72;
    VERIFIER(!memes_reserves(&un, &autre));
    autre.nb_ecrans = 1;
    VERIFIER(!memes_reserves(&un, &autre));
}

static void tester_placement(void)
{
    DescriptionPoste local, distant, place;

    // Le poste de développement : un seul écran 2736×1824
    VERIFIER(lire_description_texte("2736x1824@200", &local));
    VERIFIER(lire_description_texte("1024x768+-1024+0,1920x1080+0+0,1024x768+1920+312", &distant));
    placer_poste(&local, &distant, COTE_DROITE, ALIGNE_DEBUT, &place);
    VERIFIER(place.nb_ecrans == 3);
    VERIFIER(ecran_est(&place.ecrans[0], 2736, 0, 1024, 768, 100));
    VERIFIER(ecran_est(&place.ecrans[1], 3760, 0, 1920, 1080, 100));
    VERIFIER(ecran_est(&place.ecrans[2], 5680, 312, 1024, 768, 100));
    VERIFIER(!place.ecrans[0].principal && !place.ecrans[1].principal && !place.ecrans[2].principal);

    // Poste local dont un écran est à gauche de l'origine et un autre plus haut
    VERIFIER(lire_description_texte("1920x1080+-1920+-200,1920x1080+0+0", &local));
    VERIFIER(lire_description_texte("800x600+0+0", &distant));
    placer_poste(&local, &distant, COTE_DROITE, ALIGNE_DEBUT, &place);
    VERIFIER(ecran_est(&place.ecrans[0], 1920, -200, 800, 600, 100));

    // À gauche : les écrans de B, dans leur disposition réelle, à gauche de l'écran de développement
    VERIFIER(lire_description_texte("2736x1824@200", &local));
    VERIFIER(lire_description_texte("1280x1024+-1280+1,1920x1080+0+0,1280x1024+1920+0", &distant));
    distant.ecrans[1].principal = 1;
    placer_poste(&local, &distant, COTE_GAUCHE, ALIGNE_DEBUT, &place);
    VERIFIER(ecran_est(&place.ecrans[0], -4480, 1, 1280, 1024, 100));
    VERIFIER(ecran_est(&place.ecrans[1], -3200, 0, 1920, 1080, 100));
    VERIFIER(ecran_est(&place.ecrans[2], -1280, 0, 1280, 1024, 100));
    VERIFIER(!place.ecrans[1].principal);

    // À gauche d'un poste dont un écran est déjà à gauche de l'origine et plus haut
    VERIFIER(lire_description_texte("1920x1080+-1920+-200,1920x1080+0+0", &local));
    VERIFIER(lire_description_texte("800x600+0+0", &distant));
    placer_poste(&local, &distant, COTE_GAUCHE, ALIGNE_DEBUT, &place);
    VERIFIER(ecran_est(&place.ecrans[0], -2720, -200, 800, 600, 100));

    // Chaque poste place l'autre de son côté : les deux décalages obtenus sont opposés
    DescriptionPoste a, b, b_chez_a, a_chez_b;
    VERIFIER(lire_description_texte("1920x1080+-1920+-200,2736x1824+0+0", &a));
    VERIFIER(lire_description_texte("1280x1024+-1280+1,1920x1080+0+0", &b));
    placer_poste(&a, &b, COTE_DROITE, ALIGNE_DEBUT, &b_chez_a);
    placer_poste(&b, &a, COTE_GAUCHE, ALIGNE_DEBUT, &a_chez_b);
    VERIFIER(b_chez_a.ecrans[0].x - b.ecrans[0].x == -(a_chez_b.ecrans[0].x - a.ecrans[0].x));
    VERIFIER(b_chez_a.ecrans[0].y - b.ecrans[0].y == -(a_chez_b.ecrans[0].y - a.ecrans[0].y));
}

// Les deux groupes ne se chevauchent pas et se touchent par un bord, comme Windows l'exige
static int groupes_accoles(const DescriptionPoste *a, const DescriptionPoste *b)
{
    int contact = 0;
    for (uint32_t i = 0; i < a->nb_ecrans; i++) {
        for (uint32_t j = 0; j < b->nb_ecrans; j++) {
            const DescriptionEcran *p = &a->ecrans[i], *q = &b->ecrans[j];
            int32_t gauche = p->x > q->x ? p->x : q->x, haut = p->y > q->y ? p->y : q->y;
            int32_t pd = p->x + (int32_t)p->largeur, qd = q->x + (int32_t)q->largeur;
            int32_t pb = p->y + (int32_t)p->hauteur, qb = q->y + (int32_t)q->hauteur;
            int32_t l = (pd < qd ? pd : qd) - gauche, h = (pb < qb ? pb : qb) - haut;
            if (l > 0 && h > 0)
                return 0;
            contact |= (l == 0 && h > 0) || (h == 0 && l > 0);
        }
    }
    return contact;
}

static void tester_placement_universel(void)
{
    static const CoteAutre COTES[] = { COTE_DROITE, COTE_GAUCHE, COTE_DESSUS, COTE_DESSOUS };
    static const char *const DISPOSITIONS[] = {
        "2736x1824@200",
        "1824x2736@200",
        "1280x1024+-1280+1,1920x1080+0+0,1280x1024+1920+0",
        "1920x1080+0+0,800x600+1920+480",              // écran de droite plus bas
        "1920x1080+0+0,1920x1080+1920+-1080",          // en escalier : se touchent à peine
        "1920x1080+0+0,1280x1024+320+-1024",           // l'un au-dessus de l'autre
        "1920x1080+0+0,1025x769+-1025+-301,801x601+1920+700",  // dimensions impaires
    };
    const int nombre = (int)(sizeof DISPOSITIONS / sizeof DISPOSITIONS[0]);
    for (int i = 0; i < nombre; i++) {
        for (int j = 0; j < nombre; j++) {
            DescriptionPoste a, b, b_chez_a, a_chez_b;
            VERIFIER(lire_description_texte(DISPOSITIONS[i], &a) && lire_description_texte(DISPOSITIONS[j], &b));
            for (int c = 0; c < 4; c++) {
                for (int alignement = ALIGNE_DEBUT; alignement <= ALIGNE_FIN; alignement++) {
                    if (i == 4 && j == 4)
                        continue;
                    placer_poste(&a, &b, COTES[c], (Alignement)alignement, &b_chez_a);
                    placer_poste(&b, &a, cote_oppose(COTES[c]), (Alignement)alignement, &a_chez_b);
                    VERIFIER(groupes_accoles(&a, &b_chez_a));
                    // Les deux postes trouvent la même disposition : leurs décalages sont opposés
                    VERIFIER(b_chez_a.ecrans[0].x - b.ecrans[0].x == -(a_chez_b.ecrans[0].x - a.ecrans[0].x));
                    VERIFIER(b_chez_a.ecrans[0].y - b.ecrans[0].y == -(a_chez_b.ecrans[0].y - a.ecrans[0].y));
                }
            }
        }
    }

    // Places attendues, les écrans de B autour de celui de A
    DescriptionPoste local, distant, place;
    VERIFIER(lire_description_texte("2736x1824@200", &local));
    VERIFIER(lire_description_texte("1920x1080", &distant));
    placer_poste(&local, &distant, COTE_DESSUS, ALIGNE_DEBUT, &place);
    VERIFIER(ecran_est(&place.ecrans[0], 0, -1080, 1920, 1080, 100));
    placer_poste(&local, &distant, COTE_DESSOUS, ALIGNE_CENTRE, &place);
    VERIFIER(ecran_est(&place.ecrans[0], 408, 1824, 1920, 1080, 100));
    placer_poste(&local, &distant, COTE_DESSUS, ALIGNE_FIN, &place);
    VERIFIER(ecran_est(&place.ecrans[0], 816, -1080, 1920, 1080, 100));
    placer_poste(&local, &distant, COTE_DROITE, ALIGNE_FIN, &place);
    VERIFIER(ecran_est(&place.ecrans[0], 2736, 744, 1920, 1080, 100));

    // L'autre touche l'écran qui est à sa hauteur, et non le bord le plus éloigné, où rien ne le toucherait
    VERIFIER(lire_description_texte("1920x1080+0+0,800x600+1920+480", &local));
    VERIFIER(lire_description_texte("800x400", &distant));
    placer_poste(&local, &distant, COTE_DROITE, ALIGNE_DEBUT, &place);
    VERIFIER(ecran_est(&place.ecrans[0], 1920, 0, 800, 400, 100));

    VERIFIER(cote_oppose(COTE_DESSUS) == COTE_DESSOUS && cote_oppose(COTE_GAUCHE) == COTE_DROITE);
    VERIFIER(cote_oppose(COTE_NON_PRECISE) == COTE_NON_PRECISE);
}

static void tester_ordre_des_postes(void)
{
    // L'ordre des noms ne dépend pas de la casse ; à noms égaux, le poste qui écoute vient en premier
    VERIFIER(vient_en_premier("PC-FIXE", "PORTABLE-BIS", 0));
    VERIFIER(!vient_en_premier("PORTABLE-BIS", "PC-FIXE", 1));
    VERIFIER(vient_en_premier("pc-fixe", "PORTABLE-BIS", 0));
    VERIFIER(!vient_en_premier("portable-bis", "PC-FIXE", 1));
    VERIFIER(vient_en_premier("PORTABLE-BIS", "portable-bis", 1));
    VERIFIER(!vient_en_premier("PORTABLE-BIS", "portable-bis", 0));
    VERIFIER(vient_en_premier("PC", "PC-FIXE", 0));
}

// Les deux postes font le calcul, chacun avec ses réglages en premier : ils trouvent des côtés opposés
static int place_retenue(ReglagePlacement premier, ReglagePlacement second, CoteAutre attendu, Alignement alignement)
{
    ReglagePlacement a, b;
    return choisir_placement(1, &premier, &second, &a) && choisir_placement(0, &second, &premier, &b) &&
           a.cote == attendu && b.cote == cote_oppose(attendu) && a.alignement == alignement &&
           b.alignement == alignement && a.ecart == -b.ecart;
}

static void tester_choix_du_placement(void)
{
    const ReglagePlacement aucun = { COTE_NON_PRECISE, ALIGNE_DEBUT, 0 };
    const ReglagePlacement gauche = { COTE_GAUCHE, ALIGNE_DEBUT, 100 }, dessus = { COTE_DESSUS, ALIGNE_CENTRE, 200 };
    const ReglagePlacement sans_date = { COTE_DESSOUS, ALIGNE_FIN, 0 }, aucun_recent = { COTE_NON_PRECISE, ALIGNE_FIN, 900 };
    // Aucun réglage : celui qui vient en premier a l'autre à sa droite
    VERIFIER(place_retenue(aucun, aucun, COTE_DROITE, ALIGNE_DEBUT));
    // Un seul réglage : il l'emporte, vu de chaque côté
    VERIFIER(place_retenue(gauche, aucun, COTE_GAUCHE, ALIGNE_DEBUT));
    VERIFIER(place_retenue(aucun, gauche, COTE_DROITE, ALIGNE_DEBUT));
    // « Non précisé », réglé en dernier : retour au placement d'après les noms
    VERIFIER(place_retenue(aucun_recent, dessus, COTE_DROITE, ALIGNE_DEBUT));
    VERIFIER(place_retenue(dessus, aucun_recent, COTE_DROITE, ALIGNE_DEBUT));
    // Deux réglages : le plus récent, quel que soit le poste
    VERIFIER(place_retenue(gauche, dessus, COTE_DESSOUS, ALIGNE_CENTRE));
    VERIFIER(place_retenue(dessus, gauche, COTE_DESSUS, ALIGNE_CENTRE));
    VERIFIER(place_retenue(sans_date, gauche, COTE_DROITE, ALIGNE_DEBUT));
    // L'écart est opposé chez l'autre poste
    const ReglagePlacement avec_ecart = { COTE_DESSUS, ALIGNE_DEBUT, 300, -165 };
    VERIFIER(place_retenue(avec_ecart, dessus, COTE_DESSUS, ALIGNE_DEBUT));
    VERIFIER(place_retenue(dessus, avec_ecart, COTE_DESSOUS, ALIGNE_DEBUT));
    // À dates égales, celui du poste qui vient en premier
    VERIFIER(place_retenue(gauche, gauche, COTE_GAUCHE, ALIGNE_DEBUT));
    // Valeur inconnue venue du réseau
    ReglagePlacement inconnu = { (CoteAutre)7, ALIGNE_DEBUT, 0 }, mal_aligne = { COTE_GAUCHE, (Alignement)3, 0 }, r;
    VERIFIER(!choisir_placement(1, &aucun, &inconnu, &r) && !choisir_placement(1, &aucun, &mal_aligne, &r));
}

// Écran de PORTABLE-BIS glissé entre deux écrans de PC-FIXE, l'écran voisin écarté d'autant
static void tester_placement_libre(void)
{
    DescriptionPoste b, a, a_chez_b, b_chez_a;
    VERIFIER(lire_description_texte("1280x1024+-1280+1,1920x1080+0+0,1920x1080+4656+0", &b));
    VERIFIER(lire_description_texte("2736x1824+0+0", &a));
    ReglagePlacement lue;
    deduire_placement(&b, &a, 1920, 0, COTE_DROITE, &lue);
    VERIFIER(lue.cote == COTE_LIBRE && lue.decalage_x == 1920 && lue.decalage_y == 0);
    placer_poste_regle(&b, &a, &lue, &a_chez_b);
    VERIFIER(a_chez_b.ecrans[0].x == 1920 && a_chez_b.ecrans[0].y == 0 && disposition_admise(&b, &a_chez_b));
    // Chez l'autre poste, le décalage opposé : ses écrans de part et d'autre de celui d'ici
    lue.date = 500;
    ReglagePlacement retenue, aucune = { COTE_NON_PRECISE, ALIGNE_DEBUT, 0 };
    VERIFIER(choisir_placement(0, &aucune, &lue, &retenue) == PLACEMENT_DE_L_AUTRE && retenue.cote == COTE_LIBRE &&
             retenue.decalage_x == -1920 && retenue.decalage_y == 0);
    placer_poste_regle(&a, &b, &retenue, &b_chez_a);
    VERIFIER(b_chez_a.ecrans[1].x == -1920 && b_chez_a.ecrans[2].x == 2736 && disposition_admise(&a, &b_chez_a));
    // Un vide, un chevauchement ou un simple coin commun : Windows ne l'admet pas, la place reste en bloc
    deduire_placement(&b, &a, 1930, 0, COTE_DROITE, &lue);
    VERIFIER(lue.cote != COTE_LIBRE);
    deduire_placement(&b, &a, 1000, 0, COTE_DROITE, &lue);
    VERIFIER(lue.cote != COTE_LIBRE);
    deduire_placement(&b, &a, 1920, 1080, COTE_DROITE, &lue);
    VERIFIER(lue.cote != COTE_LIBRE);
    // Écrans de l'autre poste resserrés, faute d'y avoir encore celui d'ici : l'écran posé sur celui d'ici en est
    // écarté jusqu'au contact, et retrouve la place que sa description suivante lui donnera
    DescriptionPoste b_serre;
    VERIFIER(lire_description_texte("1280x1024+-1280+1,1920x1080+0+0,1280x1024+1920+0", &b_serre));
    ReglagePlacement b_libre = { COTE_LIBRE, ALIGNE_DEBUT, 0, 0, -1920, -241 };
    placer_poste_regle(&a, &b_serre, &b_libre, &b_chez_a);
    VERIFIER(b_chez_a.ecrans[0].x == -3200 && b_chez_a.ecrans[1].x == -1920 && b_chez_a.ecrans[2].x == 2736 &&
             b_chez_a.ecrans[2].y == -241 && disposition_admise(&a, &b_chez_a));
    // Chez l'autre poste, l'écran d'ici, seul et donc principal, ne bouge pas
    ReglagePlacement a_libre = { COTE_LIBRE, ALIGNE_DEBUT, 0, 0, 1920, 241 };
    placer_poste_regle(&b_serre, &a, &a_libre, &a_chez_b);
    VERIFIER(a_chez_b.ecrans[0].x == 1920 && a_chez_b.ecrans[0].y == 241);
    // Deux placements libres ne sont pareils qu'au même décalage
    ReglagePlacement p = { COTE_LIBRE, ALIGNE_DEBUT, 0, 0, 1920, 0 }, q = p;
    VERIFIER(memes_placements(&p, &q));
    q.decalage_y = 1;
    VERIFIER(!memes_placements(&p, &q));
    // Décalage hors bornes venu du réseau
    q.decalage_x = ECART_MAX_PLACEMENT + 1;
    VERIFIER(choisir_placement(1, &aucune, &q, &retenue) == PLACEMENT_INCONNU);
    CoteAutre cote;
    VERIFIER(lire_mot_cote("libre", 5, &cote) && cote == COTE_LIBRE && strcmp(mot_cote(COTE_LIBRE), "libre") == 0 &&
             cote_oppose(COTE_LIBRE) == COTE_LIBRE);
}

// Pour chaque place donnée à la main, la place déduite redonne les mêmes positions, et l'autre poste les positions
// opposées
static void tester_place_deduite(void)
{
    const char *textes[] = { "1280x1024+-1280+1,1920x1080+0+0,1280x1024+1920+0", "2736x1824@200+0+0",
                             "1920x1080+0+0,1920x1080+0+-1080", "1920x1080+0+0,1280x1024+1920+397,1024x768+3200+900" };
    const CoteAutre cotes[] = { COTE_DROITE, COTE_GAUCHE, COTE_DESSUS, COTE_DESSOUS };
    const int32_t ecarts[] = { 0, -165, 397, -1500, 900000 };
    DescriptionPoste a, b, b_chez_a, deduite, a_chez_b;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            for (int k = 0; k < 4 * 5 * 3; k++) {
                VERIFIER(lire_description_texte(textes[i], &a) && lire_description_texte(textes[j], &b));
                ReglagePlacement place = { cotes[k % 4], (Alignement)(k / 20), 0, ecarts[k / 4 % 5] }, lue, opposee;
                placer_poste_regle(&a, &b, &place, &b_chez_a);
                int32_t dx = b_chez_a.ecrans[0].x - b.ecrans[0].x, dy = b_chez_a.ecrans[0].y - b.ecrans[0].y;
                deduire_placement(&a, &b, dx, dy, place.cote, &lue);
                placer_poste_regle(&a, &b, &lue, &deduite);
                VERIFIER(descriptions_egales(&b_chez_a, &deduite) && lue.cote == place.cote);
                opposee = (ReglagePlacement){ cote_oppose(lue.cote), lue.alignement, 0, -lue.ecart };
                placer_poste_regle(&b, &a, &opposee, &a_chez_b);
                VERIFIER(a_chez_b.ecrans[0].x - a.ecrans[0].x == -dx && a_chez_b.ecrans[0].y - a.ecrans[0].y == -dy);
            }
        }
    }
    // Relevé sur PC-FIXE : écran de PORTABLE-BIS glissé au-dessus
    ReglagePlacement lue;
    lire_description_texte(textes[0], &a);
    lire_description_texte(textes[1], &b);
    deduire_placement(&a, &b, -165, -1824, COTE_DROITE, &lue);
    VERIFIER(lue.cote == COTE_DESSUS && lue.alignement == ALIGNE_DEBUT && lue.ecart == 1115);
    // Bas alignés : reconnus, sans écart
    deduire_placement(&a, &b, 3200, 1080 - 1824, COTE_DROITE, &lue);
    VERIFIER(lue.cote == COTE_DROITE && lue.alignement == ALIGNE_FIN && lue.ecart == 0);
}

int main(void)
{
    tester_lecture_texte();
    tester_rejets_texte();
    tester_serialisation();
    tester_reserves();
    tester_placement();
    tester_choix_du_placement();
    tester_place_deduite();
    tester_placement_libre();
    tester_placement_universel();
    tester_ordre_des_postes();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
