#include "protocole.h"

#include <string.h>

#define POSITION_MAX 1000000

uint8_t *ecrire_u16_protocole(uint8_t *p, uint16_t valeur)
{
    p[0] = (uint8_t)valeur;
    p[1] = (uint8_t)(valeur >> 8);
    return p + 2;
}

uint8_t *ecrire_u32_protocole(uint8_t *p, uint32_t valeur)
{
    p[0] = (uint8_t)valeur;
    p[1] = (uint8_t)(valeur >> 8);
    p[2] = (uint8_t)(valeur >> 16);
    p[3] = (uint8_t)(valeur >> 24);
    return p + 4;
}

const uint8_t *lire_u16_protocole(const uint8_t *p, uint16_t *valeur)
{
    *valeur = (uint16_t)(p[0] | (p[1] << 8));
    return p + 2;
}

const uint8_t *lire_u32_protocole(const uint8_t *p, uint32_t *valeur)
{
    *valeur = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return p + 4;
}

static uint8_t *ecrire_i32(uint8_t *p, int32_t valeur)
{
    return ecrire_u32_protocole(p, (uint32_t)valeur);
}

static const uint8_t *lire_i32(const uint8_t *p, int32_t *valeur)
{
    uint32_t v;
    p = lire_u32_protocole(p, &v);
    *valeur = (int32_t)v;
    return p;
}

void ecrire_entete_message(uint8_t entete[TAILLE_ENTETE_MESSAGE], uint16_t type, uint32_t longueur)
{
    ecrire_u32_protocole(ecrire_u16_protocole(entete, type), longueur);
}

int lire_entete_message(const uint8_t entete[TAILLE_ENTETE_MESSAGE], uint16_t *type, uint32_t *longueur)
{
    lire_u32_protocole(lire_u16_protocole(entete, type), longueur);
    return *longueur <= TAILLE_MAX_MESSAGE;
}

static uint8_t *ecrire_u64(uint8_t *p, uint64_t valeur)
{
    return ecrire_u32_protocole(ecrire_u32_protocole(p, (uint32_t)valeur), (uint32_t)(valeur >> 32));
}

static const uint8_t *lire_u64(const uint8_t *p, uint64_t *valeur)
{
    uint32_t bas, haut;
    p = lire_u32_protocole(lire_u32_protocole(p, &bas), &haut);
    *valeur = ((uint64_t)haut << 32) | bas;
    return p;
}

void ecrire_placement(const ReglagePlacement *placement, uint8_t tampon[TAILLE_PLACEMENT])
{
    tampon[0] = (uint8_t)placement->cote;
    tampon[1] = (uint8_t)placement->alignement;
    uint8_t *p = ecrire_u64(ecrire_i32(tampon + 2, placement->ecart), placement->date);
    ecrire_i32(ecrire_i32(p, placement->decalage_x), placement->decalage_y);
}

void lire_placement(const uint8_t tampon[TAILLE_PLACEMENT], ReglagePlacement *placement)
{
    placement->cote = (CoteAutre)tampon[0];
    placement->alignement = (Alignement)tampon[1];
    const uint8_t *p = lire_u64(lire_i32(tampon + 2, &placement->ecart), &placement->date);
    lire_i32(lire_i32(p, &placement->decalage_x), &placement->decalage_y);
}

// Entre la fiche et le nom, longueur du nom comprise
#define TAILLE_AVANT_NOM_BONJOUR (TAILLE_PLACEMENT + 16 + 2 + 1)

size_t ecrire_bonjour(const FichePoste *fiche, const ReglagePlacement *placement, const SessionsBonjour *sessions,
                      const char *nom, uint8_t *tampon, size_t taille)
{
    size_t longueur = strlen(nom), total = 4 + TAILLE_FICHE + TAILLE_AVANT_NOM_BONJOUR + longueur;
    if (longueur >= TAILLE_MAX_NOM_POSTE || taille < total)
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, VERSION_PROTOCOLE);
    ecrire_fiche(fiche, p);
    p += TAILLE_FICHE;
    ecrire_placement(placement, p);
    p = ecrire_u64(ecrire_u64(p + TAILLE_PLACEMENT, sessions->emetteur), sessions->poursuivie);
    *p++ = (uint8_t)sessions->port;
    *p++ = (uint8_t)(sessions->port >> 8);
    *p++ = (uint8_t)longueur;
    memcpy(p, nom, longueur);
    return total;
}

int lire_bonjour(const uint8_t *tampon, size_t taille, uint32_t *version, FichePoste *fiche,
                 ReglagePlacement *placement, SessionsBonjour *sessions, char *nom, size_t taille_nom)
{
    if (taille < 4 || taille_nom == 0)
        return 0;
    lire_u32_protocole(tampon, version);
    memset(fiche, 0, sizeof *fiche);
    memset(placement, 0, sizeof *placement);
    memset(sessions, 0, sizeof *sessions);
    nom[0] = 0;
    const uint8_t *p = tampon + 4;
    size_t reste = taille - 4, taille_fiche = 0;
    if (*version >= PREMIER_PROTOCOLE_AVEC_FICHE)
        taille_fiche = lire_fiche(p, reste, fiche);
    // La suite d'une autre version a une autre forme
    if (*version != VERSION_PROTOCOLE)
        return 1;
    if (!taille_fiche || reste - taille_fiche < TAILLE_AVANT_NOM_BONJOUR)
        return 0;
    p += taille_fiche;
    reste -= taille_fiche;
    size_t longueur = p[TAILLE_AVANT_NOM_BONJOUR - 1];
    if (reste != TAILLE_AVANT_NOM_BONJOUR + longueur || longueur >= taille_nom)
        return 0;
    lire_placement(p, placement);
    const uint8_t *port = lire_u64(lire_u64(p + TAILLE_PLACEMENT, &sessions->emetteur), &sessions->poursuivie);
    sessions->port = (uint16_t)(port[0] | port[1] << 8);
    memcpy(nom, p + TAILLE_AVANT_NOM_BONJOUR, longueur);
    nom[longueur] = 0;
    return 1;
}

size_t ecrire_reconnaissance(int connu, const char *nom, uint8_t *tampon, size_t taille)
{
    size_t longueur = strlen(nom);
    if (longueur == 0 || longueur >= TAILLE_MAX_NOM_POSTE || taille < 2 + longueur || connu < RECONNU_INCONNU ||
        connu > RECONNU_NON_ATTENDU)
        return 0;
    tampon[0] = (uint8_t)connu;
    tampon[1] = (uint8_t)longueur;
    memcpy(tampon + 2, nom, longueur);
    return 2 + longueur;
}

int lire_reconnaissance(const uint8_t *tampon, size_t taille, int *connu, char *nom, size_t taille_nom)
{
    if (taille < 2 || tampon[0] > RECONNU_NON_ATTENDU)
        return 0;
    size_t longueur = tampon[1];
    if (longueur == 0 || taille != 2 + longueur || longueur >= taille_nom || memchr(tampon + 2, 0, longueur))
        return 0;
    *connu = tampon[0];
    memcpy(nom, tampon + 2, longueur);
    nom[longueur] = 0;
    return 1;
}

size_t taille_etat_fenetres(const EtatFenetres *etat)
{
    return 4 + (size_t)etat->nb_fenetres * TAILLE_FENETRE_ETAT;
}

static uint8_t *ecrire_zone(uint8_t *p, Zone zone)
{
    p = ecrire_i32(p, zone.gauche);
    p = ecrire_i32(p, zone.haut);
    p = ecrire_i32(p, zone.droite);
    return ecrire_i32(p, zone.bas);
}

size_t ecrire_etat_fenetres(const EtatFenetres *etat, uint8_t *tampon, size_t taille)
{
    if (etat->nb_fenetres > MAX_FENETRES || taille < taille_etat_fenetres(etat))
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, etat->nb_fenetres);
    for (uint32_t i = 0; i < etat->nb_fenetres; i++) {
        const DescriptionFenetre *f = &etat->fenetres[i];
        p = ecrire_u32_protocole(p, (uint32_t)f->identifiant);
        p = ecrire_u32_protocole(p, (uint32_t)(f->identifiant >> 32));
        p = ecrire_zone(p, f->zone);
        p = ecrire_zone(p, f->cadre);
        *p++ = f->forme;
        *p++ = f->drapeaux;
        memcpy(p, f->bords, sizeof f->bords);
        p += sizeof f->bords;
    }
    return taille_etat_fenetres(etat);
}

static int coordonnee_valide(int32_t v)
{
    return v >= -POSITION_MAX && v <= POSITION_MAX;
}

static const uint8_t *lire_zone(const uint8_t *p, Zone *zone)
{
    p = lire_i32(p, &zone->gauche);
    p = lire_i32(p, &zone->haut);
    p = lire_i32(p, &zone->droite);
    return lire_i32(p, &zone->bas);
}

static int zone_valide(Zone z)
{
    return coordonnee_valide(z.gauche) && coordonnee_valide(z.haut) && coordonnee_valide(z.droite) &&
           coordonnee_valide(z.bas) && z.droite >= z.gauche && z.bas >= z.haut;
}

int lire_etat_fenetres(const uint8_t *tampon, size_t taille, EtatFenetres *etat)
{
    if (taille < 4)
        return 0;
    uint32_t nb;
    const uint8_t *p = lire_u32_protocole(tampon, &nb);
    if (nb > MAX_FENETRES || taille != 4 + (size_t)nb * TAILLE_FENETRE_ETAT)
        return 0;
    // Décodage dans une copie : l'état de l'appelant reste intact si le message est invalide
    EtatFenetres lu;
    for (uint32_t i = 0; i < nb; i++) {
        DescriptionFenetre *f = &lu.fenetres[i];
        uint32_t bas_identifiant, haut_identifiant;
        p = lire_u32_protocole(p, &bas_identifiant);
        p = lire_u32_protocole(p, &haut_identifiant);
        f->identifiant = ((uint64_t)haut_identifiant << 32) | bas_identifiant;
        p = lire_zone(p, &f->zone);
        p = lire_zone(p, &f->cadre);
        f->forme = *p++;
        f->drapeaux = *p++;
        memcpy(f->bords, p, sizeof f->bords);
        p += sizeof f->bords;
        int forme_connue = !(f->forme & ~(FORME_MASQUE_COINS | FORME_SANS_LISERE)) &&
                           (f->forme & FORME_MASQUE_COINS) <= FORME_COINS_CARRES;
        if (!zone_valide(f->zone) || !zone_valide(f->cadre) || !forme_connue || (f->drapeaux & ~DRAPEAUX_FENETRE))
            return 0;
    }
    lu.nb_fenetres = nb;
    *etat = lu;
    return 1;
}

size_t ecrire_identite_fenetre(const IdentiteFenetre *identite, uint8_t *tampon, size_t taille)
{
    // Textes sans zéro final dans leur tableau : refusés
    size_t titre = strnlen(identite->titre, TAILLE_MAX_TITRE);
    size_t programme = strnlen(identite->programme, TAILLE_MAX_PROGRAMME);
    size_t total = 8 + 1 + 2 + titre + 1 + programme;
    if (titre == TAILLE_MAX_TITRE || programme == TAILLE_MAX_PROGRAMME || taille < total)
        return 0;
    uint8_t *p = ecrire_u64(tampon, identite->identifiant);
    *p++ = identite->drapeaux;
    p = ecrire_u16_protocole(p, (uint16_t)titre);
    memcpy(p, identite->titre, titre);
    p += titre;
    *p++ = (uint8_t)programme;
    memcpy(p, identite->programme, programme);
    return total;
}

// Texte de longueur donnée, sans zéro intérieur, copié avec son zéro final
static int lire_texte(const uint8_t *p, size_t longueur, char *texte)
{
    if (memchr(p, 0, longueur))
        return 0;
    memcpy(texte, p, longueur);
    texte[longueur] = 0;
    return 1;
}

int lire_identite_fenetre(const uint8_t *tampon, size_t taille, IdentiteFenetre *identite)
{
    if (taille < 8 + 1 + 2 + 1)
        return 0;
    IdentiteFenetre lue;
    const uint8_t *p = lire_u64(tampon, &lue.identifiant);
    lue.drapeaux = *p++;
    uint16_t titre;
    p = lire_u16_protocole(p, &titre);
    if ((lue.drapeaux & ~(IDENTITE_BARRE_DES_TACHES | IDENTITE_ELEVEE | IDENTITE_PASTILLE)) || titre >= TAILLE_MAX_TITRE ||
        taille < 8 + 1 + 2 + (size_t)titre + 1)
        return 0;
    if (!lire_texte(p, titre, lue.titre))
        return 0;
    p += titre;
    size_t programme = *p++;
    if (programme >= TAILLE_MAX_PROGRAMME || taille != 8 + 1 + 2 + (size_t)titre + 1 + programme ||
        !lire_texte(p, programme, lue.programme))
        return 0;
    *identite = lue;
    return 1;
}

size_t ecrire_icone_fenetre(const IconeFenetre *icone, const uint8_t *pixels, uint8_t *tampon, size_t taille)
{
    size_t octets = (size_t)icone->cote * icone->cote * 4;
    if (icone->cote > COTE_MAX_ICONE || taille < TAILLE_ENTETE_ICONE + octets)
        return 0;
    uint8_t *p = ecrire_u16_protocole(ecrire_u64(tampon, icone->identifiant), icone->cote);
    if (octets)
        memcpy(p, pixels, octets);
    return TAILLE_ENTETE_ICONE + octets;
}

int lire_icone_fenetre(const uint8_t *tampon, size_t taille, IconeFenetre *icone, const uint8_t **pixels)
{
    if (taille < TAILLE_ENTETE_ICONE)
        return 0;
    IconeFenetre lue;
    *pixels = lire_u16_protocole(lire_u64(tampon, &lue.identifiant), &lue.cote);
    if (lue.cote > COTE_MAX_ICONE || taille != TAILLE_ENTETE_ICONE + (size_t)lue.cote * lue.cote * 4)
        return 0;
    *icone = lue;
    return 1;
}

size_t ecrire_commande_fenetre(uint64_t identifiant, uint8_t commande, uint8_t *tampon, size_t taille)
{
    if (commande >= NB_COMMANDES_FENETRE || taille < TAILLE_COMMANDE_FENETRE)
        return 0;
    *ecrire_u64(tampon, identifiant) = commande;
    return TAILLE_COMMANDE_FENETRE;
}

int lire_commande_fenetre(const uint8_t *tampon, size_t taille, uint64_t *identifiant, uint8_t *commande)
{
    if (taille != TAILLE_COMMANDE_FENETRE || tampon[8] >= NB_COMMANDES_FENETRE)
        return 0;
    lire_u64(tampon, identifiant);
    *commande = tampon[8];
    return 1;
}

size_t ecrire_zones_miroirs(const Zone *zones, uint32_t nb, uint8_t *tampon, size_t taille)
{
    size_t total = 4 + (size_t)nb * 16;
    if (nb > MAX_ZONES_MIROIRS || taille < total)
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, nb);
    for (uint32_t i = 0; i < nb; i++)
        p = ecrire_zone(p, zones[i]);
    return total;
}

int lire_zones_miroirs(const uint8_t *tampon, size_t taille, Zone *zones, uint32_t *nb)
{
    if (taille < 4)
        return 0;
    uint32_t n;
    const uint8_t *p = lire_u32_protocole(tampon, &n);
    if (n > MAX_ZONES_MIROIRS || taille != 4 + (size_t)n * 16)
        return 0;
    for (uint32_t i = 0; i < n; i++) {
        p = lire_zone(p, &zones[i]);
        if (!zone_valide(zones[i]))
            return 0;
    }
    *nb = n;
    return 1;
}

void ecrire_ordre_capture(ActionCapture action, uint32_t numero, uint8_t tampon[TAILLE_CAPTURE])
{
    tampon[0] = (uint8_t)action;
    ecrire_u32_protocole(tampon + 1, numero);
}

int lire_ordre_capture(const uint8_t *tampon, size_t taille, ActionCapture *action, uint32_t *numero)
{
    if (taille != TAILLE_CAPTURE || tampon[0] < CAPTURE_OUVRIR || tampon[0] > CAPTURE_RENONCE)
        return 0;
    *action = (ActionCapture)tampon[0];
    lire_u32_protocole(tampon + 1, numero);
    return 1;
}

size_t ecrire_mesure(const Mesure *mesure, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_MESURE)
        return 0;
    *ecrire_u32_protocole(ecrire_u32_protocole(tampon, mesure->numero), mesure->instant_us) = mesure->retour;
    return TAILLE_MESURE;
}

int lire_mesure(const uint8_t *tampon, size_t taille, Mesure *mesure)
{
    if (taille != TAILLE_MESURE)
        return 0;
    mesure->retour = *lire_u32_protocole(lire_u32_protocole(tampon, &mesure->numero), &mesure->instant_us);
    return mesure->retour <= 1;
}

size_t ecrire_curseur(const PositionCurseur *curseur, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_CURSEUR)
        return 0;
    uint8_t *p = ecrire_i32(tampon, curseur->x);
    p = ecrire_i32(p, curseur->y);
    *p = curseur->visible ? 1 : 0;
    return TAILLE_CURSEUR;
}

int lire_curseur(const uint8_t *tampon, size_t taille, PositionCurseur *curseur)
{
    if (taille != TAILLE_CURSEUR)
        return 0;
    const uint8_t *p = lire_i32(tampon, &curseur->x);
    p = lire_i32(p, &curseur->y);
    curseur->visible = *p;
    return curseur->visible <= 1 && coordonnee_valide(curseur->x) && coordonnee_valide(curseur->y);
}

size_t ecrire_souris(const EvenementSouris *souris, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_SOURIS)
        return 0;
    uint8_t *p = ecrire_i32(ecrire_i32(tampon, souris->x), souris->y);
    *p++ = souris->action;
    *p++ = souris->bouton;
    ecrire_u16_protocole(p, (uint16_t)souris->molette);
    return TAILLE_SOURIS;
}

int lire_souris(const uint8_t *tampon, size_t taille, EvenementSouris *souris)
{
    if (taille != TAILLE_SOURIS)
        return 0;
    EvenementSouris lu;
    const uint8_t *p = lire_i32(lire_i32(tampon, &lu.x), &lu.y);
    lu.action = *p++;
    lu.bouton = *p++;
    uint16_t molette;
    lire_u16_protocole(p, &molette);
    lu.molette = (int16_t)molette;
    int avec_bouton = lu.action == SOURIS_APPUI || lu.action == SOURIS_RELACHEMENT;
    int avec_molette = lu.action == SOURIS_MOLETTE || lu.action == SOURIS_MOLETTE_HORIZONTALE;
    if (lu.action > SOURIS_MOLETTE_HORIZONTALE || !coordonnee_valide(lu.x) || !coordonnee_valide(lu.y) ||
        (avec_bouton ? lu.bouton == BOUTON_AUCUN || lu.bouton > BOUTON_SUIVANT : lu.bouton != BOUTON_AUCUN) ||
        (avec_molette ? lu.molette == 0 : lu.molette != 0))
        return 0;
    *souris = lu;
    return 1;
}

size_t ecrire_touche(const EvenementTouche *touche, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_TOUCHE)
        return 0;
    ecrire_u16_protocole(tampon, touche->usage)[0] = touche->enfoncee;
    return TAILLE_TOUCHE;
}

#define TOUS_LES_VERROUILLAGES (VERROUILLAGE_MAJUSCULES | VERROUILLAGE_NUMERIQUE | VERROUILLAGE_DEFILEMENT)

size_t ecrire_verrouillages(uint8_t verrouillages, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_VERROUILLAGES || (verrouillages & ~TOUS_LES_VERROUILLAGES))
        return 0;
    tampon[0] = verrouillages;
    return TAILLE_VERROUILLAGES;
}

int lire_verrouillages(const uint8_t *tampon, size_t taille, uint8_t *verrouillages)
{
    if (taille != TAILLE_VERROUILLAGES || (tampon[0] & ~TOUS_LES_VERROUILLAGES))
        return 0;
    *verrouillages = tampon[0];
    return 1;
}

size_t ecrire_passage_souris(int sur_l_autre, int clavier_sur_ses_fenetres, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_PASSAGE_SOURIS)
        return 0;
    tampon[0] = sur_l_autre ? 1 : 0;
    tampon[1] = clavier_sur_ses_fenetres ? 1 : 0;
    return TAILLE_PASSAGE_SOURIS;
}

int lire_passage_souris(const uint8_t *tampon, size_t taille, int *sur_l_autre, int *clavier_sur_ses_fenetres)
{
    if (taille != TAILLE_PASSAGE_SOURIS || tampon[0] > 1 || tampon[1] > 1)
        return 0;
    *sur_l_autre = tampon[0];
    *clavier_sur_ses_fenetres = tampon[1];
    return 1;
}

int lire_touche(const uint8_t *tampon, size_t taille, EvenementTouche *touche)
{
    if (taille != TAILLE_TOUCHE)
        return 0;
    EvenementTouche lu;
    lu.enfoncee = lire_u16_protocole(tampon, &lu.usage)[0];
    if (lu.usage == 0 || lu.enfoncee > 1)
        return 0;
    *touche = lu;
    return 1;
}

size_t ecrire_texte_saisi(const uint16_t *unites, int nombre, uint8_t *tampon, size_t taille)
{
    if (nombre < 1 || nombre > MAX_UNITES_TEXTE || taille < (size_t)nombre * 2)
        return 0;
    uint8_t *p = tampon;
    for (int i = 0; i < nombre; i++) {
        if (!unites[i])
            return 0;
        p = ecrire_u16_protocole(p, unites[i]);
    }
    return (size_t)nombre * 2;
}

int lire_texte_saisi(const uint8_t *tampon, size_t taille, uint16_t unites[MAX_UNITES_TEXTE], int *nombre)
{
    if (taille < 2 || taille > TAILLE_MAX_TEXTE || taille % 2)
        return 0;
    for (size_t i = 0; i < taille / 2; i++) {
        tampon = lire_u16_protocole(tampon, &unites[i]);
        if (!unites[i])
            return 0;
    }
    *nombre = (int)(taille / 2);
    return 1;
}

static int forme_curseur_valide(const FormeCurseur *forme)
{
    return forme->largeur >= 1 && forme->largeur <= COTE_MAX_CURSEUR && forme->hauteur >= 1 &&
           forme->hauteur <= COTE_MAX_CURSEUR && forme->point_chaud_x < forme->largeur &&
           forme->point_chaud_y < forme->hauteur && forme->genre <= CURSEUR_MONOCHROME;
}

size_t taille_pixels_curseur(const FormeCurseur *forme)
{
    size_t points = (size_t)forme->largeur * forme->hauteur;
    return forme->genre == CURSEUR_COULEURS ? points * 4 : points;
}

size_t ecrire_forme_curseur(const FormeCurseur *forme, const uint8_t *pixels, uint8_t *tampon, size_t taille)
{
    if (!forme_curseur_valide(forme))
        return 0;
    size_t total = TAILLE_ENTETE_FORME_CURSEUR + taille_pixels_curseur(forme);
    if (taille < total)
        return 0;
    uint8_t *p = ecrire_u16_protocole(tampon, forme->largeur);
    p = ecrire_u16_protocole(p, forme->hauteur);
    p = ecrire_u16_protocole(p, forme->point_chaud_x);
    p = ecrire_u16_protocole(p, forme->point_chaud_y);
    *p++ = forme->genre;
    memcpy(p, pixels, taille_pixels_curseur(forme));
    return total;
}

int lire_forme_curseur(const uint8_t *tampon, size_t taille, FormeCurseur *forme, const uint8_t **pixels)
{
    if (taille < TAILLE_ENTETE_FORME_CURSEUR)
        return 0;
    FormeCurseur lue;
    const uint8_t *p = lire_u16_protocole(tampon, &lue.largeur);
    p = lire_u16_protocole(p, &lue.hauteur);
    p = lire_u16_protocole(p, &lue.point_chaud_x);
    p = lire_u16_protocole(p, &lue.point_chaud_y);
    lue.genre = *p++;
    if (!forme_curseur_valide(&lue) || taille != TAILLE_ENTETE_FORME_CURSEUR + taille_pixels_curseur(&lue))
        return 0;
    if (lue.genre == CURSEUR_MONOCHROME)
        for (size_t i = 0; i < taille_pixels_curseur(&lue); i++)
            if (p[i] > PIXEL_CURSEUR_INVERSE)
                return 0;
    *forme = lue;
    *pixels = p;
    return 1;
}
