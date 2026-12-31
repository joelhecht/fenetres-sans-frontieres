#include "description_ecrans.h"

#include <stdlib.h>
#include <string.h>

// Format sérialisé, entiers en petit-boutiste :
//   u16 version, u16 nombre d'écrans,
//   puis par écran : i32 x, i32 y, u32 largeur, u32 hauteur, u16 échelle, u16 fréquence, u8 principal,
//   u16 réserves gauche, haut, droite et bas
#define TAILLE_ENTETE 4
#define TAILLE_ECRAN 29
#define DIMENSION_MAX 16384
#define POSITION_MAX 1000000

static uint8_t *ecrire_u16(uint8_t *p, uint16_t valeur)
{
    p[0] = (uint8_t)valeur;
    p[1] = (uint8_t)(valeur >> 8);
    return p + 2;
}

static uint8_t *ecrire_u32(uint8_t *p, uint32_t valeur)
{
    p[0] = (uint8_t)valeur;
    p[1] = (uint8_t)(valeur >> 8);
    p[2] = (uint8_t)(valeur >> 16);
    p[3] = (uint8_t)(valeur >> 24);
    return p + 4;
}

static const uint8_t *lire_u16(const uint8_t *p, uint16_t *valeur)
{
    *valeur = (uint16_t)(p[0] | (p[1] << 8));
    return p + 2;
}

static const uint8_t *lire_u32(const uint8_t *p, uint32_t *valeur)
{
    *valeur = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return p + 4;
}

static int ecran_valide(const DescriptionEcran *e)
{
    return e->largeur >= 1 && e->largeur <= DIMENSION_MAX && e->hauteur >= 1 && e->hauteur <= DIMENSION_MAX &&
           e->x >= -POSITION_MAX && e->x <= POSITION_MAX && e->y >= -POSITION_MAX && e->y <= POSITION_MAX &&
           e->echelle >= 100 && e->echelle <= 500 && e->principal <= 1 &&
           // Il doit rester une zone de travail
           (uint32_t)e->reserve_gauche + e->reserve_droite < e->largeur &&
           (uint32_t)e->reserve_haut + e->reserve_bas < e->hauteur;
}

size_t taille_description_serialisee(const DescriptionPoste *description)
{
    return TAILLE_ENTETE + (size_t)description->nb_ecrans * TAILLE_ECRAN;
}

size_t serialiser_description_poste(const DescriptionPoste *description, uint8_t *tampon, size_t taille)
{
    if (description->nb_ecrans == 0 || description->nb_ecrans > MAX_ECRANS_POSTE)
        return 0;
    size_t necessaire = taille_description_serialisee(description);
    if (taille < necessaire)
        return 0;

    uint8_t *p = ecrire_u16(tampon, VERSION_DESCRIPTION);
    p = ecrire_u16(p, (uint16_t)description->nb_ecrans);
    for (uint32_t i = 0; i < description->nb_ecrans; i++) {
        const DescriptionEcran *e = &description->ecrans[i];
        if (!ecran_valide(e))
            return 0;
        p = ecrire_u32(p, (uint32_t)e->x);
        p = ecrire_u32(p, (uint32_t)e->y);
        p = ecrire_u32(p, e->largeur);
        p = ecrire_u32(p, e->hauteur);
        p = ecrire_u16(p, e->echelle);
        p = ecrire_u16(p, e->frequence);
        *p++ = e->principal;
        p = ecrire_u16(p, e->reserve_gauche);
        p = ecrire_u16(p, e->reserve_haut);
        p = ecrire_u16(p, e->reserve_droite);
        p = ecrire_u16(p, e->reserve_bas);
    }
    return necessaire;
}

int deserialiser_description_poste(const uint8_t *tampon, size_t taille, DescriptionPoste *description)
{
    if (taille < TAILLE_ENTETE)
        return 0;
    uint16_t version, nb_ecrans;
    const uint8_t *p = lire_u16(tampon, &version);
    p = lire_u16(p, &nb_ecrans);
    if (version != VERSION_DESCRIPTION || nb_ecrans == 0 || nb_ecrans > MAX_ECRANS_POSTE ||
        taille != TAILLE_ENTETE + (size_t)nb_ecrans * TAILLE_ECRAN)
        return 0;

    DescriptionPoste lue;
    memset(&lue, 0, sizeof lue);
    lue.nb_ecrans = nb_ecrans;
    for (uint32_t i = 0; i < nb_ecrans; i++) {
        DescriptionEcran *e = &lue.ecrans[i];
        uint32_t x, y;
        p = lire_u32(p, &x);
        p = lire_u32(p, &y);
        p = lire_u32(p, &e->largeur);
        p = lire_u32(p, &e->hauteur);
        p = lire_u16(p, &e->echelle);
        p = lire_u16(p, &e->frequence);
        e->principal = *p++;
        p = lire_u16(p, &e->reserve_gauche);
        p = lire_u16(p, &e->reserve_haut);
        p = lire_u16(p, &e->reserve_droite);
        p = lire_u16(p, &e->reserve_bas);
        e->x = (int32_t)x;
        e->y = (int32_t)y;
        if (!ecran_valide(e))
            return 0;
    }
    *description = lue;
    return 1;
}

static int est_chiffre(char c)
{
    return c >= '0' && c <= '9';
}

// strtol et strtoul acceptent des espaces et un signe en tête : on ne les appelle que sur un nombre bien formé
static int debut_entier_naturel(const char *p)
{
    return est_chiffre(*p);
}

static int debut_entier_relatif(const char *p)
{
    return est_chiffre(*p) || (*p == '-' && est_chiffre(p[1]));
}

int lire_description_texte(const char *texte, DescriptionPoste *description)
{
    DescriptionPoste lue;
    memset(&lue, 0, sizeof lue);
    const char *p = texte;
    int avec_positions = -1;
    char *fin;

    while (*p) {
        if (lue.nb_ecrans == MAX_ECRANS_POSTE)
            return 0;
        DescriptionEcran *e = &lue.ecrans[lue.nb_ecrans];

        if (!debut_entier_naturel(p))
            return 0;
        unsigned long largeur = strtoul(p, &fin, 10);
        if (*fin != 'x' || !debut_entier_naturel(fin + 1))
            return 0;
        p = fin + 1;
        unsigned long hauteur = strtoul(p, &fin, 10);
        if (largeur > DIMENSION_MAX || hauteur > DIMENSION_MAX)
            return 0;
        p = fin;
        e->largeur = (uint32_t)largeur;
        e->hauteur = (uint32_t)hauteur;
        e->echelle = 100;
        e->frequence = 60;

        if (*p == '@') {
            p++;
            if (!debut_entier_naturel(p))
                return 0;
            unsigned long echelle = strtoul(p, &fin, 10);
            if (echelle > 500)
                return 0;
            e->echelle = (uint16_t)echelle;
            p = fin;
        }

        int a_position = 0;
        if (*p == '+') {
            if (!debut_entier_relatif(p + 1))
                return 0;
            long x = strtol(p + 1, &fin, 10);
            if (*fin != '+' || !debut_entier_relatif(fin + 1))
                return 0;
            p = fin + 1;
            long y = strtol(p, &fin, 10);
            if (x < -POSITION_MAX || x > POSITION_MAX || y < -POSITION_MAX || y > POSITION_MAX)
                return 0;
            p = fin;
            e->x = (int32_t)x;
            e->y = (int32_t)y;
            a_position = 1;
        }

        if (*p == '[') {
            uint16_t *reserves[4] = { &e->reserve_gauche, &e->reserve_haut, &e->reserve_droite, &e->reserve_bas };
            p++;
            for (int i = 0; i < 4; i++) {
                if (!debut_entier_naturel(p))
                    return 0;
                unsigned long reserve = strtoul(p, &fin, 10);
                if (reserve > DIMENSION_MAX || *fin != (i < 3 ? ',' : ']'))
                    return 0;
                *reserves[i] = (uint16_t)reserve;
                p = fin + 1;
            }
        }
        if (avec_positions == -1)
            avec_positions = a_position;
        else if (avec_positions != a_position)
            return 0;
        if (!ecran_valide(e))
            return 0;
        lue.nb_ecrans++;

        if (*p == ',') {
            p++;
            if (!*p)
                return 0;
        } else if (*p) {
            return 0;
        }
    }
    if (lue.nb_ecrans == 0)
        return 0;

    if (!avec_positions) {
        int32_t x = 0;
        for (uint32_t i = 0; i < lue.nb_ecrans; i++) {
            lue.ecrans[i].x = x;
            x += (int32_t)lue.ecrans[i].largeur;
        }
    }
    trier_par_position(&lue);
    // Comme sous Windows, l'écran principal est celui dont le coin est à l'origine
    uint32_t principal = 0;
    for (uint32_t i = 0; i < lue.nb_ecrans; i++)
        if (lue.ecrans[i].x == 0 && lue.ecrans[i].y == 0)
            principal = i;
    lue.ecrans[principal].principal = 1;

    *description = lue;
    return 1;
}

int descriptions_egales(const DescriptionPoste *a, const DescriptionPoste *b)
{
    if (a->nb_ecrans != b->nb_ecrans)
        return 0;
    for (uint32_t i = 0; i < a->nb_ecrans; i++) {
        const DescriptionEcran *ea = &a->ecrans[i], *eb = &b->ecrans[i];
        if (ea->x != eb->x || ea->y != eb->y || ea->largeur != eb->largeur || ea->hauteur != eb->hauteur ||
            ea->echelle != eb->echelle || ea->frequence != eb->frequence || ea->principal != eb->principal ||
            ea->reserve_gauche != eb->reserve_gauche || ea->reserve_haut != eb->reserve_haut ||
            ea->reserve_droite != eb->reserve_droite || ea->reserve_bas != eb->reserve_bas)
            return 0;
    }
    return 1;
}

ComparaisonReserves comparer_reserves(const DescriptionEcran *distant, const DescriptionEcran *local)
{
    ComparaisonReserves comparaison = { { 0, 0, 0, 0 }, 0, 0 };
    const uint16_t distantes[4] = { distant->reserve_gauche, distant->reserve_haut, distant->reserve_droite, distant->reserve_bas };
    const uint16_t locales[4] = { local->reserve_gauche, local->reserve_haut, local->reserve_droite, local->reserve_bas };
    for (int i = 0; i < 4; i++) {
        comparaison.difference[i] = (int32_t)distantes[i] - (int32_t)locales[i];
        comparaison.manque |= comparaison.difference[i] > 0;
        comparaison.exces |= comparaison.difference[i] < 0;
    }
    return comparaison;
}

// Arrondis de l'échelle
#define ECART_ADMIS_BARRES 2

AccordBarres comparer_barres(const DescriptionEcran *distant, const DescriptionEcran *local)
{
    const uint16_t distantes[4] = { distant->reserve_gauche, distant->reserve_haut, distant->reserve_droite, distant->reserve_bas };
    const uint16_t locales[4] = { local->reserve_gauche, local->reserve_haut, local->reserve_droite, local->reserve_bas };
    int barre_distante = 0, barre_locale = 0, memes_bords = 1, memes_tailles = 1;
    for (int i = 0; i < 4; i++) {
        int d = distantes[i] > ECART_ADMIS_BARRES, l = locales[i] > ECART_ADMIS_BARRES;
        barre_distante |= d;
        barre_locale |= l;
        memes_bords &= d == l;
        memes_tailles &= abs((int)distantes[i] - (int)locales[i]) <= ECART_ADMIS_BARRES;
    }
    if (barre_distante != barre_locale)
        return BARRES_D_UN_SEUL_COTE;
    if (!memes_bords)
        return BARRES_SUR_D_AUTRES_BORDS;
    return memes_tailles ? BARRES_ACCORDEES : BARRES_DE_TAILLES_DIFFERENTES;
}

int memes_reserves(const DescriptionPoste *a, const DescriptionPoste *b)
{
    if (a->nb_ecrans != b->nb_ecrans)
        return 0;
    for (uint32_t i = 0; i < a->nb_ecrans; i++) {
        ComparaisonReserves c = comparer_reserves(&a->ecrans[i], &b->ecrans[i]);
        if (c.manque || c.exces)
            return 0;
    }
    return 1;
}

static int comparer_positions(const void *a, const void *b)
{
    const DescriptionEcran *ea = a, *eb = b;
    if (ea->x != eb->x)
        return ea->x < eb->x ? -1 : 1;
    if (ea->y != eb->y)
        return ea->y < eb->y ? -1 : 1;
    return 0;
}

void trier_par_position(DescriptionPoste *description)
{
    qsort(description->ecrans, description->nb_ecrans, sizeof description->ecrans[0], comparer_positions);
}

// Décale tous les écrans distants, qui ne peuvent pas devenir l'écran principal du poste local
static void decaler(const DescriptionPoste *distant, int32_t dx, int32_t dy, DescriptionPoste *resultat)
{
    *resultat = *distant;
    for (uint32_t i = 0; i < resultat->nb_ecrans; i++) {
        resultat->ecrans[i].x += dx;
        resultat->ecrans[i].y += dy;
        resultat->ecrans[i].principal = 0;
    }
}

CoteAutre cote_oppose(CoteAutre cote)
{
    switch (cote) {
    case COTE_DROITE: return COTE_GAUCHE;
    case COTE_GAUCHE: return COTE_DROITE;
    case COTE_DESSUS: return COTE_DESSOUS;
    case COTE_DESSOUS: return COTE_DESSUS;
    case COTE_LIBRE: return COTE_LIBRE;
    default: return COTE_NON_PRECISE;
    }
}

// Début et fin d'un écran, ou d'un groupe d'écrans, sur l'un des deux axes
typedef struct {
    int32_t debut, fin;
} Intervalle;

static Intervalle intervalle_ecran(const DescriptionEcran *e, int vertical)
{
    int32_t debut = vertical ? e->y : e->x;
    return (Intervalle){ debut, debut + (int32_t)(vertical ? e->hauteur : e->largeur) };
}

static Intervalle intervalle_poste(const DescriptionPoste *description, int vertical)
{
    Intervalle r = { 0, 0 };
    for (uint32_t i = 0; i < description->nb_ecrans; i++) {
        Intervalle e = intervalle_ecran(&description->ecrans[i], vertical);
        if (i == 0 || e.debut < r.debut)
            r.debut = e.debut;
        if (i == 0 || e.fin > r.fin)
            r.fin = e.fin;
    }
    return r;
}

void placer_poste(const DescriptionPoste *local, const DescriptionPoste *distant, CoteAutre cote, Alignement alignement,
                  DescriptionPoste *resultat)
{
    placer_poste_regle(local, distant, &(ReglagePlacement){ cote, alignement }, resultat);
}

// Décalage le long du bord commun qui aligne les deux groupes
static int32_t decalage_aligne(Intervalle local, Intervalle distant, Alignement alignement)
{
    if (alignement == ALIGNE_CENTRE)
        return local.debut - distant.debut + ((local.fin - local.debut) - (distant.fin - distant.debut)) / 2;
    return alignement == ALIGNE_FIN ? local.fin - distant.fin : local.debut - distant.debut;
}

static void ecarter_des_ecrans_locaux(const DescriptionPoste *local, const DescriptionPoste *distant,
                                      DescriptionPoste *place);

void placer_poste_regle(const DescriptionPoste *local, const DescriptionPoste *distant, const ReglagePlacement *place,
                        DescriptionPoste *resultat)
{
    if (place->cote == COTE_LIBRE) {
        decaler(distant, place->decalage_x, place->decalage_y, resultat);
        ecarter_des_ecrans_locaux(local, distant, resultat);
        return;
    }
    CoteAutre cote = place->cote;
    int empiles = cote == COTE_DESSUS || cote == COTE_DESSOUS;
    int apres = cote == COTE_DROITE || cote == COTE_DESSOUS;
    Intervalle l = intervalle_poste(local, !empiles), d = intervalle_poste(distant, !empiles);
    int32_t le_long = decalage_aligne(l, d, place->alignement) + place->ecart;
    int32_t moins = l.debut - d.fin + 1, plus = l.fin - d.debut - 1;
    le_long = le_long < moins ? moins : le_long > plus ? plus : le_long;

    // Le groupe distant est poussé contre le groupe local jusqu'au premier contact entre deux écrans. Les bords les plus
    // éloignés des deux groupes ne suffisent pas : si leurs écrans ne sont pas en face, il resterait un vide, que
    // Windows refuse.
    l = intervalle_poste(local, empiles);
    d = intervalle_poste(distant, empiles);
    int32_t ecart = apres ? l.fin - d.debut : l.debut - d.fin;
    int trouve = 0;
    for (uint32_t i = 0; i < local->nb_ecrans; i++) {
        Intervalle bord_l = intervalle_ecran(&local->ecrans[i], !empiles);
        for (uint32_t j = 0; j < distant->nb_ecrans; j++) {
            Intervalle bord_d = intervalle_ecran(&distant->ecrans[j], !empiles);
            if (bord_d.debut + le_long >= bord_l.fin || bord_d.fin + le_long <= bord_l.debut)
                continue;
            l = intervalle_ecran(&local->ecrans[i], empiles);
            d = intervalle_ecran(&distant->ecrans[j], empiles);
            int32_t contact = apres ? l.fin - d.debut : l.debut - d.fin;
            if (!trouve || (apres ? contact > ecart : contact < ecart))
                ecart = contact;
            trouve = 1;
        }
    }
    decaler(distant, empiles ? le_long : ecart, empiles ? ecart : le_long, resultat);
}

int memes_placements(const ReglagePlacement *a, const ReglagePlacement *b)
{
    if (a->cote == COTE_LIBRE || b->cote == COTE_LIBRE)
        return a->cote == b->cote && a->decalage_x == b->decalage_x && a->decalage_y == b->decalage_y;
    return a->cote == b->cote && a->alignement == b->alignement && a->ecart == b->ecart;
}

// Les deux écrans partagent un bord sur une longueur non nulle
static int se_touchent(const DescriptionEcran *a, const DescriptionEcran *b)
{
    Intervalle ax = intervalle_ecran(a, 0), ay = intervalle_ecran(a, 1);
    Intervalle bx = intervalle_ecran(b, 0), by = intervalle_ecran(b, 1);
    int en_face_x = ax.debut < bx.fin && bx.debut < ax.fin, en_face_y = ay.debut < by.fin && by.debut < ay.fin;
    return ((ax.fin == bx.debut || bx.fin == ax.debut) && en_face_y) ||
           ((ay.fin == by.debut || by.fin == ay.debut) && en_face_x);
}

static int se_chevauchent(const DescriptionEcran *a, const DescriptionEcran *b)
{
    Intervalle ax = intervalle_ecran(a, 0), ay = intervalle_ecran(a, 1);
    Intervalle bx = intervalle_ecran(b, 0), by = intervalle_ecran(b, 1);
    return ax.debut < bx.fin && bx.debut < ax.fin && ay.debut < by.fin && by.debut < ay.fin;
}

// Écrans des deux postes réunis dans tous ; renvoie leur nombre
static int reunir_ecrans(const DescriptionPoste *local, const DescriptionPoste *distant_place,
                         const DescriptionEcran *tous[2 * MAX_ECRANS_POSTE])
{
    int n = 0;
    for (uint32_t i = 0; i < local->nb_ecrans && i < MAX_ECRANS_POSTE; i++)
        tous[n++] = &local->ecrans[i];
    for (uint32_t i = 0; i < distant_place->nb_ecrans && i < MAX_ECRANS_POSTE; i++)
        tous[n++] = &distant_place->ecrans[i];
    return n;
}

static int sans_chevauchement(const DescriptionPoste *local, const DescriptionPoste *distant_place)
{
    const DescriptionEcran *tous[2 * MAX_ECRANS_POSTE];
    int n = reunir_ecrans(local, distant_place, tous);
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (se_chevauchent(tous[i], tous[j]))
                return 0;
    return 1;
}

// Sens qui éloigne l'écran e du centre c, sur l'axe où il en est le plus loin : 0 vers la droite, 1 vers la gauche,
// 2 vers le bas, 3 vers le haut
static int sens_eloigne(const DescriptionEcran *e, int64_t cx, int64_t cy)
{
    int64_t dx = 2 * (int64_t)e->x + e->largeur - cx, dy = 2 * (int64_t)e->y + e->hauteur - cy;
    if ((dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy))
        return dx >= 0 ? 0 : 1;
    return dy >= 0 ? 2 : 3;
}

// Placement libre : un écran de l'autre poste posé sur un écran d'ici en est écarté jusqu'au contact, avec ceux qui
// sont au-delà de lui, comme Windows quand il rouvre la place d'un écran intercalé. L'écran principal de l'autre poste
// porte le décalage et ne bouge pas : la poussée l'éloigne de lui, sinon prend le plus court des autres sens. Ses
// écrans resserrés le sont souvent parce que celui d'ici n'existe pas encore chez lui ; sa description suivante, une
// fois la place rouverte, fait foi.
static void ecarter_des_ecrans_locaux(const DescriptionPoste *local, const DescriptionPoste *distant,
                                      DescriptionPoste *place)
{
    // Centre de l'écran principal de l'autre poste, en coordonnées doublées
    int64_t cx = 0, cy = 0;
    for (uint32_t k = 0; k < place->nb_ecrans; k++)
        if (distant->ecrans[k].principal) {
            cx = 2 * (int64_t)place->ecrans[k].x + place->ecrans[k].largeur;
            cy = 2 * (int64_t)place->ecrans[k].y + place->ecrans[k].hauteur;
        }
    for (uint32_t tour = 0; tour < place->nb_ecrans; tour++) {
        const DescriptionEcran *pose = NULL, *dessous = NULL;
        for (uint32_t j = 0; j < place->nb_ecrans && !pose; j++)
            for (uint32_t i = 0; i < local->nb_ecrans && !pose; i++)
                if (se_chevauchent(&place->ecrans[j], &local->ecrans[i])) {
                    pose = &place->ecrans[j];
                    dessous = &local->ecrans[i];
                }
        if (!pose)
            return;
        // Le sens qui éloigne du principal d'abord, puis le plus court des autres qui ne chevauche plus rien
        DescriptionPoste meilleur = *place;
        int64_t moindre = -1;
        int prefere = sens_eloigne(pose, cx, cy);
        for (int i = 0; i < 4; i++) {
            // Le préféré, puis les trois autres dans l'ordre
            int sens = i == 0 ? prefere : i - (i <= prefere);
            int vertical = sens >= 2, apres = sens % 2 == 0;
            Intervalle p = intervalle_ecran(pose, vertical), d = intervalle_ecran(dessous, vertical);
            int32_t pas = apres ? d.fin - p.debut : d.debut - p.fin;
            DescriptionPoste essai = *place;
            int principal_bouge = 0;
            for (uint32_t k = 0; k < place->nb_ecrans; k++) {
                Intervalle e = intervalle_ecran(&place->ecrans[k], vertical);
                if (apres ? e.debut < p.debut : e.fin > p.fin)
                    continue;
                principal_bouge |= distant->ecrans[k].principal;
                if (vertical)
                    essai.ecrans[k].y += pas;
                else
                    essai.ecrans[k].x += pas;
            }
            int64_t longueur = pas < 0 ? -(int64_t)pas : pas;
            if (!principal_bouge && sans_chevauchement(local, &essai) && (moindre < 0 || longueur < moindre)) {
                moindre = longueur;
                meilleur = essai;
            }
            if (i == 0 && moindre >= 0)
                break;
        }
        if (moindre < 0)
            return;
        *place = meilleur;
    }
}

int disposition_admise(const DescriptionPoste *local, const DescriptionPoste *distant_place)
{
    if (!sans_chevauchement(local, distant_place))
        return 0;
    const DescriptionEcran *tous[2 * MAX_ECRANS_POSTE];
    int n = reunir_ecrans(local, distant_place, tous);
    // Écrans gagnés de proche en proche depuis le premier : tous doivent l'être
    int atteint[2 * MAX_ECRANS_POSTE] = { 0 }, pile[2 * MAX_ECRANS_POSTE], hauteur = 0, atteints = 0;
    if (n) {
        atteint[0] = 1;
        pile[hauteur++] = 0;
        atteints = 1;
    }
    while (hauteur) {
        int i = pile[--hauteur];
        for (int j = 0; j < n; j++) {
            if (atteint[j] || !se_touchent(tous[i], tous[j]))
                continue;
            atteint[j] = 1;
            pile[hauteur++] = j;
            atteints++;
        }
    }
    return atteints == n;
}

void deduire_placement(const DescriptionPoste *local, const DescriptionPoste *distant, int32_t dx, int32_t dy,
                       CoteAutre prefere, ReglagePlacement *place)
{
    int64_t meilleure = -1;
    for (int tour = COTE_NON_PRECISE; tour <= COTE_DESSOUS; tour++) {
        CoteAutre cote = tour == COTE_NON_PRECISE ? prefere : (CoteAutre)tour;
        if (cote == COTE_NON_PRECISE)
            continue;
        int empiles = cote == COTE_DESSUS || cote == COTE_DESSOUS;
        Intervalle l = intervalle_poste(local, !empiles), d = intervalle_poste(distant, !empiles);
        int32_t le_long = empiles ? dx : dy;
        ReglagePlacement essai = { cote, ALIGNE_DEBUT, 0, le_long - decalage_aligne(l, d, ALIGNE_DEBUT) };
        // Un alignement tombé juste est gardé : il suivra un changement de taille des écrans
        for (int a = ALIGNE_CENTRE; a <= ALIGNE_FIN && essai.ecart != 0; a++)
            if (le_long == decalage_aligne(l, d, (Alignement)a))
                essai = (ReglagePlacement){ cote, (Alignement)a };
        DescriptionPoste obtenu;
        placer_poste_regle(local, distant, &essai, &obtenu);
        int64_t x = (int64_t)obtenu.ecrans[0].x - distant->ecrans[0].x - dx;
        int64_t y = (int64_t)obtenu.ecrans[0].y - distant->ecrans[0].y - dy;
        int64_t distance = (x < 0 ? -x : x) + (y < 0 ? -y : y);
        if (meilleure < 0 || distance < meilleure) {
            meilleure = distance;
            *place = essai;
        }
    }
    if (meilleure == 0)
        return;
    // Jugée telle que relue, sans écran écarté
    ReglagePlacement libre = { COTE_LIBRE, ALIGNE_DEBUT, 0, 0, dx, dy };
    DescriptionPoste obtenu;
    decaler(distant, dx, dy, &obtenu);
    if (disposition_admise(local, &obtenu))
        *place = libre;
}

int vient_en_premier(const char *mon_nom, const char *son_nom, int ecoute)
{
    for (;; mon_nom++, son_nom++) {
        int a = *mon_nom >= 'a' && *mon_nom <= 'z' ? *mon_nom - 'a' + 'A' : (unsigned char)*mon_nom;
        int b = *son_nom >= 'a' && *son_nom <= 'z' ? *son_nom - 'a' + 'A' : (unsigned char)*son_nom;
        if (a != b)
            return a < b;
        if (!a)
            return ecoute != 0;
    }
}

PlacementChoisi choisir_placement(int premier, const ReglagePlacement *mien, const ReglagePlacement *sien,
                                  ReglagePlacement *retenu)
{
    if (mien->cote > COTE_LIBRE || sien->cote > COTE_LIBRE || mien->alignement > ALIGNE_FIN ||
        sien->alignement > ALIGNE_FIN || sien->ecart < -ECART_MAX_PLACEMENT || sien->ecart > ECART_MAX_PLACEMENT ||
        sien->decalage_x < -ECART_MAX_PLACEMENT || sien->decalage_x > ECART_MAX_PLACEMENT ||
        sien->decalage_y < -ECART_MAX_PLACEMENT || sien->decalage_y > ECART_MAX_PLACEMENT)
        return PLACEMENT_INCONNU;
    int le_mien = mien->date != sien->date ? mien->date > sien->date
                  : (mien->cote == COTE_NON_PRECISE) != (sien->cote == COTE_NON_PRECISE)
                      ? mien->cote != COTE_NON_PRECISE
                      : premier;
    *retenu = le_mien ? *mien : *sien;
    if (retenu->cote == COTE_NON_PRECISE) {
        *retenu = (ReglagePlacement){ premier ? COTE_DROITE : COTE_GAUCHE, ALIGNE_DEBUT, retenu->date };
    } else if (!le_mien) {
        retenu->cote = cote_oppose(sien->cote);
        retenu->ecart = -sien->ecart;
        retenu->decalage_x = -sien->decalage_x;
        retenu->decalage_y = -sien->decalage_y;
    }
    return le_mien ? PLACEMENT_D_ICI : PLACEMENT_DE_L_AUTRE;
}

static const char *const MOTS_COTES[] = { "auto", "droite", "gauche", "dessus", "dessous", "libre" };
static const char *const MOTS_ALIGNEMENTS[] = { "debut", "centre", "fin" };

const char *mot_cote(CoteAutre cote)
{
    return cote <= COTE_LIBRE ? MOTS_COTES[cote] : MOTS_COTES[0];
}

const char *mot_alignement(Alignement alignement)
{
    return alignement <= ALIGNE_FIN ? MOTS_ALIGNEMENTS[alignement] : MOTS_ALIGNEMENTS[0];
}

static int rang_du_mot(const char *const *mots, int nombre, const char *mot, size_t longueur)
{
    for (int i = 0; i < nombre; i++)
        if (strlen(mots[i]) == longueur && memcmp(mots[i], mot, longueur) == 0)
            return i;
    return -1;
}

int lire_mot_cote(const char *mot, size_t longueur, CoteAutre *cote)
{
    int rang = rang_du_mot(MOTS_COTES, 6, mot, longueur);
    if (rang >= 0)
        *cote = (CoteAutre)rang;
    return rang >= 0;
}

int lire_mot_alignement(const char *mot, size_t longueur, Alignement *alignement)
{
    int rang = rang_du_mot(MOTS_ALIGNEMENTS, 3, mot, longueur);
    if (rang >= 0)
        *alignement = (Alignement)rang;
    return rang >= 0;
}
