#include "reglages.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

int adresse_valide(const char *adresse, size_t longueur)
{
    if (longueur == 0 || longueur >= TAILLE_MAX_ADRESSE)
        return 0;
    for (size_t k = 0; k < longueur; k++)
        if ((unsigned char)adresse[k] <= 0x20 || adresse[k] == 0x7F)
            return 0;
    return 1;
}

static int egal(const char *texte, size_t longueur, const char *mot)
{
    return longueur == strlen(mot) && memcmp(texte, mot, longueur) == 0;
}

// Les noms de poste et d'hôte ne tiennent pas compte de la casse ; seules les lettres ASCII sont ramenées
static char minuscule(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static int meme_texte(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (minuscule(*a) != minuscule(*b))
            return 0;
    return *a == *b;
}

static int nom_valide(const char *nom, size_t longueur)
{
    return longueur < TAILLE_MAX_NOM_POSTE && adresse_valide(nom, longueur);
}

static int ip_valide(const char *ip, size_t longueur)
{
    return longueur < TAILLE_MAX_ADRESSE_IP && adresse_valide(ip, longueur);
}

static int chercher_poste(const Reglages *reglages, const char *nom)
{
    for (int k = 0; k < reglages->nb_postes; k++)
        if (meme_texte(reglages->postes[k].nom, nom))
            return k;
    return -1;
}

static int place_reglee(const ReglagePlacement *place)
{
    return place->cote != COTE_NON_PRECISE || place->date != 0;
}

static void copier(char *cible, const char *texte, size_t longueur)
{
    memcpy(cible, texte, longueur);
    cible[longueur] = 0;
}

// « nom adresse adresse… », mots séparés par une seule espace. Renvoie 0 si la valeur est mal formée.
static int lire_poste(const char *valeur, size_t longueur, PosteConnu *poste)
{
    memset(poste, 0, sizeof *poste);
    size_t debut = 0;
    for (int mot = 0; debut <= longueur; mot++) {
        const char *espace = memchr(valeur + debut, ' ', longueur - debut);
        size_t fin = espace ? (size_t)(espace - valeur) : longueur;
        const char *texte = valeur + debut;
        size_t taille = fin - debut;
        if (mot == 0) {
            if (!nom_valide(texte, taille))
                return 0;
            copier(poste->nom, texte, taille);
        } else {
            if (poste->nb_adresses == MAX_ADRESSES_POSTE || !ip_valide(texte, taille))
                return 0;
            copier(poste->adresses[poste->nb_adresses++], texte, taille);
        }
        if (!espace)
            break;
        debut = fin + 1;
    }
    return 1;
}

// Nombre positif, sans zéro en tête ; onze chiffres au plus : plusieurs millénaires pour une date en secondes
static int lire_entier(const char *texte, size_t longueur, uint64_t *entier)
{
    if (longueur == 0 || longueur > 11 || texte[0] == '0')
        return 0;
    uint64_t valeur = 0;
    for (size_t k = 0; k < longueur; k++) {
        if (texte[k] < '0' || texte[k] > '9')
            return 0;
        valeur = valeur * 10 + (uint64_t)(texte[k] - '0');
    }
    *entier = valeur;
    return 1;
}

// Entier de signe quelconque, borné comme les écarts de place
static int lire_relatif(const char *valeur, size_t longueur, int32_t *lu)
{
    int negatif = longueur > 0 && valeur[0] == '-';
    uint64_t absolu;
    if (!lire_entier(valeur + negatif, longueur - negatif, &absolu) || absolu > ECART_MAX_PLACEMENT)
        return 0;
    *lu = negatif ? -(int32_t)absolu : (int32_t)absolu;
    return 1;
}

// « nom port », d'un poste déjà lu et sans port
static int lire_port_poste(const char *valeur, size_t longueur, Reglages *reglages)
{
    char nom[TAILLE_MAX_NOM_POSTE];
    const char *espace = memchr(valeur, ' ', longueur);
    if (!espace || !nom_valide(valeur, (size_t)(espace - valeur)))
        return 0;
    copier(nom, valeur, (size_t)(espace - valeur));
    const int k = chercher_poste(reglages, nom);
    if (k < 0 || reglages->postes[k].port)
        return 0;
    reglages->postes[k].port = lire_port(espace + 1, longueur - (size_t)(espace + 1 - valeur));
    return reglages->postes[k].port != 0;
}

// Comme lire_relatif et lire_entier, zéro compris
static int lire_relatif_ou_zero(const char *valeur, size_t longueur, int32_t *lu)
{
    *lu = 0;
    return egal(valeur, longueur, "0") || lire_relatif(valeur, longueur, lu);
}

// « nom cote alignement ecart decalage_x decalage_y date », d'un poste déjà lu et sans place
static int lire_place_poste(const char *valeur, size_t longueur, Reglages *reglages)
{
    const char *mots[7];
    size_t tailles[7], debut = 0;
    for (int m = 0; m < 7; m++) {
        const char *espace = memchr(valeur + debut, ' ', longueur - debut);
        // Une espace après chaque mot, sauf après le dernier
        if ((espace != NULL) != (m < 6))
            return 0;
        mots[m] = valeur + debut;
        tailles[m] = espace ? (size_t)(espace - mots[m]) : longueur - debut;
        debut += tailles[m] + 1;
    }
    char nom[TAILLE_MAX_NOM_POSTE];
    if (!nom_valide(mots[0], tailles[0]))
        return 0;
    copier(nom, mots[0], tailles[0]);
    const int k = chercher_poste(reglages, nom);
    ReglagePlacement place = { 0 };
    if (k < 0 || place_reglee(&reglages->postes[k].place) || !lire_mot_cote(mots[1], tailles[1], &place.cote) ||
        !lire_mot_alignement(mots[2], tailles[2], &place.alignement) ||
        !lire_relatif_ou_zero(mots[3], tailles[3], &place.ecart) ||
        !lire_relatif_ou_zero(mots[4], tailles[4], &place.decalage_x) ||
        !lire_relatif_ou_zero(mots[5], tailles[5], &place.decalage_y) ||
        (!egal(mots[6], tailles[6], "0") && !lire_entier(mots[6], tailles[6], &place.date)))
        return 0;
    reglages->postes[k].place = place;
    return 1;
}

// Renvoie 0 si la ligne est mal formée ; *vus retient les clés uniques déjà lues
static int lire_ligne(const char *ligne, size_t longueur, Reglages *reglages, unsigned *vus)
{
    const char *egalite = memchr(ligne, '=', longueur);
    if (!egalite)
        return 0;
    size_t longueur_cle = (size_t)(egalite - ligne);
    const char *valeur = egalite + 1;
    size_t longueur_valeur = longueur - longueur_cle - 1;
    if (egal(ligne, longueur_cle, "adresse")) {
        if ((*vus & 1) || !adresse_valide(valeur, longueur_valeur))
            return 0;
        copier(reglages->adresse, valeur, longueur_valeur);
        *vus |= 1;
        return 1;
    }
    if (egal(ligne, longueur_cle, "cote")) {
        if ((*vus & 2) || !lire_mot_cote(valeur, longueur_valeur, &reglages->cote))
            return 0;
        *vus |= 2;
        return 1;
    }
    if (egal(ligne, longueur_cle, "port_poste"))
        return lire_port_poste(valeur, longueur_valeur, reglages);
    if (egal(ligne, longueur_cle, "place_poste"))
        return lire_place_poste(valeur, longueur_valeur, reglages);
    if (egal(ligne, longueur_cle, "alignement")) {
        if ((*vus & 128) || !lire_mot_alignement(valeur, longueur_valeur, &reglages->alignement))
            return 0;
        *vus |= 128;
        return 1;
    }
    if (egal(ligne, longueur_cle, "ecart_cote")) {
        if ((*vus & 512) || !lire_relatif(valeur, longueur_valeur, &reglages->ecart_cote))
            return 0;
        *vus |= 512;
        return 1;
    }
    if (egal(ligne, longueur_cle, "decalage_x")) {
        if ((*vus & 1024) || !lire_relatif(valeur, longueur_valeur, &reglages->decalage_x))
            return 0;
        *vus |= 1024;
        return 1;
    }
    if (egal(ligne, longueur_cle, "decalage_y")) {
        if ((*vus & 2048) || !lire_relatif(valeur, longueur_valeur, &reglages->decalage_y))
            return 0;
        *vus |= 2048;
        return 1;
    }
    if (egal(ligne, longueur_cle, "date_cote")) {
        if ((*vus & 256) || !lire_entier(valeur, longueur_valeur, &reglages->date_cote))
            return 0;
        *vus |= 256;
        return 1;
    }
    if (egal(ligne, longueur_cle, "port")) {
        if ((*vus & 4) || !(reglages->port = lire_port(valeur, longueur_valeur)))
            return 0;
        *vus |= 4;
        return 1;
    }
    if (egal(ligne, longueur_cle, "port_choisi")) {
        if ((*vus & 8192) || !(reglages->port_choisi = lire_port(valeur, longueur_valeur)))
            return 0;
        *vus |= 8192;
        return 1;
    }
    if (egal(ligne, longueur_cle, "port_choix")) {
        if ((*vus & 16384) || !(reglages->port_choix = lire_port(valeur, longueur_valeur)))
            return 0;
        *vus |= 16384;
        return 1;
    }
    if (egal(ligne, longueur_cle, "dernier")) {
        if ((*vus & 8) || !nom_valide(valeur, longueur_valeur))
            return 0;
        copier(reglages->dernier, valeur, longueur_valeur);
        *vus |= 8;
        return 1;
    }
    if (egal(ligne, longueur_cle, "choix")) {
        // « nom » ou « nom adresse »
        const char *espace = memchr(valeur, ' ', longueur_valeur);
        size_t longueur_nom = espace ? (size_t)(espace - valeur) : longueur_valeur;
        size_t longueur_adresse = espace ? longueur_valeur - longueur_nom - 1 : 0;
        if ((*vus & 16) || !nom_valide(valeur, longueur_nom) ||
            (espace && !adresse_valide(espace + 1, longueur_adresse)))
            return 0;
        copier(reglages->choix, valeur, longueur_nom);
        copier(reglages->adresse_choix, espace ? espace + 1 : "", longueur_adresse);
        *vus |= 16;
        return 1;
    }
    if (egal(ligne, longueur_cle, "ecoute_seule")) {
        if ((*vus & 32) || !egal(valeur, longueur_valeur, "oui"))
            return 0;
        reglages->ecoute_seule = 1;
        *vus |= 32;
        return 1;
    }
    if (egal(ligne, longueur_cle, "reechelle_image_glisser")) {
        if ((*vus & 64) || !egal(valeur, longueur_valeur, "non"))
            return 0;
        reglages->sans_reechelle_image_glisser = 1;
        *vus |= 64;
        return 1;
    }
    if (egal(ligne, longueur_cle, "mises_a_jour_automatiques")) {
        if ((*vus & 4096) || !egal(valeur, longueur_valeur, "oui"))
            return 0;
        reglages->mises_a_jour_automatiques = 1;
        *vus |= 4096;
        return 1;
    }
    if (egal(ligne, longueur_cle, "recherche_hebdomadaire")) {
        if ((*vus & 32768) || !egal(valeur, longueur_valeur, "oui"))
            return 0;
        reglages->recherche_hebdomadaire = 1;
        *vus |= 32768;
        return 1;
    }
    if (egal(ligne, longueur_cle, "poste")) {
        PosteConnu poste;
        if (reglages->nb_postes == MAX_POSTES_CONNUS || !lire_poste(valeur, longueur_valeur, &poste) ||
            chercher_poste(reglages, poste.nom) >= 0)
            return 0;
        reglages->postes[reglages->nb_postes++] = poste;
        return 1;
    }
    if (egal(ligne, longueur_cle, "candidat")) {
        if (reglages->nb_candidats == MAX_CANDIDATS || !adresse_valide(valeur, longueur_valeur))
            return 0;
        copier(reglages->candidats[reglages->nb_candidats++], valeur, longueur_valeur);
        return 1;
    }
    return 0;
}

uint16_t lire_port(const char *texte, size_t longueur)
{
    if (longueur == 0 || longueur > 5 || texte[0] == '0')
        return 0;
    unsigned valeur = 0;
    for (size_t k = 0; k < longueur; k++) {
        if (texte[k] < '0' || texte[k] > '9')
            return 0;
        valeur = valeur * 10 + (unsigned)(texte[k] - '0');
    }
    return valeur >= PORT_MIN && valeur <= 65535 ? (uint16_t)valeur : 0;
}

uint16_t separer_port(const char *texte, char seul[TAILLE_MAX_ADRESSE])
{
    const size_t longueur = strnlen(texte, TAILLE_MAX_ADRESSE - 1);
    const char *separateur = memchr(texte, ':', longueur);
    uint16_t port = 0;
    // Un second « : » ne passerait pas pour un chiffre du port
    if (separateur && separateur != texte)
        port = lire_port(separateur + 1, longueur - (size_t)(separateur + 1 - texte));
    copier(seul, texte, port ? (size_t)(separateur - texte) : longueur);
    return port;
}

ReglagePlacement placement_reglages(const Reglages *reglages)
{
    return (ReglagePlacement){ reglages->cote,       reglages->alignement, reglages->date_cote,
                               reglages->ecart_cote, reglages->decalage_x, reglages->decalage_y };
}

void regler_placement(Reglages *reglages, const ReglagePlacement *placement)
{
    reglages->cote = placement->cote;
    reglages->alignement = placement->alignement;
    reglages->date_cote = placement->date;
    reglages->ecart_cote = placement->ecart;
    reglages->decalage_x = placement->cote == COTE_LIBRE ? placement->decalage_x : 0;
    reglages->decalage_y = placement->cote == COTE_LIBRE ? placement->decalage_y : 0;
}

// La place des réglages est la sienne : dernier poste joint, ou premier à l'être
static int a_la_place_des_reglages(const Reglages *reglages, const char *nom)
{
    return !reglages->dernier[0] || meme_texte(reglages->dernier, nom);
}

ReglagePlacement placement_du_poste(const Reglages *reglages, const char *nom)
{
    if (a_la_place_des_reglages(reglages, nom))
        return placement_reglages(reglages);
    const int k = chercher_poste(reglages, nom);
    return k >= 0 ? reglages->postes[k].place : (ReglagePlacement){ 0 };
}

void regler_placement_du_poste(Reglages *reglages, const char *nom, const ReglagePlacement *placement)
{
    if (a_la_place_des_reglages(reglages, nom)) {
        regler_placement(reglages, placement);
        return;
    }
    if (!nom_valide(nom, strlen(nom)))
        return;
    int k = chercher_poste(reglages, nom);
    if (k < 0) {
        // Liste pleine : le poste le moins récent, à la fin, laisse sa place
        k = reglages->nb_postes < MAX_POSTES_CONNUS ? reglages->nb_postes++ : MAX_POSTES_CONNUS - 1;
        memset(&reglages->postes[k], 0, sizeof reglages->postes[k]);
        copier(reglages->postes[k].nom, nom, strlen(nom));
    }
    reglages->postes[k].place = *placement;
}

uint16_t port_reglages(const Reglages *reglages)
{
    return reglages->port ? reglages->port : reglages->port_choisi ? reglages->port_choisi : PORT_PARTAGE;
}

int lire_reglages(const char *texte, size_t taille, Reglages *reglages, int *ligne_fautive)
{
    memset(reglages, 0, sizeof *reglages);
    *ligne_fautive = 0;
    unsigned vus = 0;
    size_t position = 0;
    for (int numero = 1; position < taille; numero++) {
        const char *ligne = texte + position;
        const char *fin = memchr(ligne, '\n', taille - position);
        size_t longueur = fin ? (size_t)(fin - ligne) : taille - position;
        position += longueur + (fin ? 1 : 0);
        if (longueur > 0 && ligne[longueur - 1] == '\r')
            longueur--;
        if (longueur == 0 || ligne[0] == '#')
            continue;
        if (!lire_ligne(ligne, longueur, reglages, &vus)) {
            *ligne_fautive = numero;
            memset(reglages, 0, sizeof *reglages);
            return 0;
        }
    }
    return 1;
}

// Ajoute au tampon ; *position passe au-delà de taille si le tampon est trop petit
static void ajouter_texte(char *tampon, size_t taille, size_t *position, const char *format, ...)
{
    if (*position >= taille)
        return;
    va_list arguments;
    va_start(arguments, format);
    int ecrits = vsnprintf(tampon + *position, taille - *position, format, arguments);
    va_end(arguments);
    *position = ecrits < 0 ? taille : *position + (size_t)ecrits;
}

static int texte_valide(const char *texte, size_t taille_max, int (*valide)(const char *, size_t))
{
    size_t longueur = strnlen(texte, taille_max);
    return longueur < taille_max && valide(texte, longueur);
}

size_t ecrire_reglages(const Reglages *reglages, char *tampon, size_t taille)
{
    if ((reglages->adresse[0] && !texte_valide(reglages->adresse, TAILLE_MAX_ADRESSE, adresse_valide)) ||
        (reglages->port && reglages->port < PORT_MIN) ||
        (reglages->port_choisi && reglages->port_choisi < PORT_MIN) ||
        (reglages->port_choix && reglages->port_choix < PORT_MIN) ||
        (reglages->dernier[0] && !texte_valide(reglages->dernier, TAILLE_MAX_NOM_POSTE, nom_valide)) ||
        (reglages->choix[0] && !texte_valide(reglages->choix, TAILLE_MAX_NOM_POSTE, nom_valide)) ||
        (reglages->choix[0] && reglages->adresse_choix[0] &&
         !texte_valide(reglages->adresse_choix, TAILLE_MAX_ADRESSE, adresse_valide)) ||
        reglages->nb_postes < 0 || reglages->nb_postes > MAX_POSTES_CONNUS || reglages->nb_candidats < 0 ||
        reglages->nb_candidats > MAX_CANDIDATS)
        return 0;
    size_t position = 0;
    ajouter_texte(tampon, taille, &position, "# Réglages du partage de fenêtres\n");
    if (reglages->adresse[0])
        ajouter_texte(tampon, taille, &position, "adresse=%s\n", reglages->adresse);
    ajouter_texte(tampon, taille, &position, "cote=%s\n", mot_cote(reglages->cote));
    if (reglages->alignement != ALIGNE_DEBUT)
        ajouter_texte(tampon, taille, &position, "alignement=%s\n", mot_alignement(reglages->alignement));
    if (reglages->ecart_cote)
        ajouter_texte(tampon, taille, &position, "ecart_cote=%d\n", (int)reglages->ecart_cote);
    if (reglages->cote == COTE_LIBRE)
        ajouter_texte(tampon, taille, &position, "decalage_x=%d\ndecalage_y=%d\n", (int)reglages->decalage_x,
                      (int)reglages->decalage_y);
    if (reglages->date_cote)
        ajouter_texte(tampon, taille, &position, "date_cote=%llu\n", (unsigned long long)reglages->date_cote);
    if (reglages->port)
        ajouter_texte(tampon, taille, &position, "port=%u\n", (unsigned)reglages->port);
    if (reglages->port_choisi)
        ajouter_texte(tampon, taille, &position, "port_choisi=%u\n", (unsigned)reglages->port_choisi);
    for (int k = 0; k < reglages->nb_postes; k++) {
        const PosteConnu *poste = &reglages->postes[k];
        if (!texte_valide(poste->nom, TAILLE_MAX_NOM_POSTE, nom_valide) || poste->nb_adresses < 0 ||
            poste->nb_adresses > MAX_ADRESSES_POSTE)
            return 0;
        ajouter_texte(tampon, taille, &position, "poste=%s", poste->nom);
        for (int a = 0; a < poste->nb_adresses; a++) {
            if (!texte_valide(poste->adresses[a], TAILLE_MAX_ADRESSE_IP, ip_valide))
                return 0;
            ajouter_texte(tampon, taille, &position, " %s", poste->adresses[a]);
        }
        ajouter_texte(tampon, taille, &position, "\n");
        if (poste->port && poste->port < PORT_MIN)
            return 0;
        if (poste->port)
            ajouter_texte(tampon, taille, &position, "port_poste=%s %u\n", poste->nom, (unsigned)poste->port);
        const ReglagePlacement *place = &poste->place;
        if (place_reglee(place))
            ajouter_texte(tampon, taille, &position, "place_poste=%s %s %s %d %d %d %llu\n", poste->nom,
                          mot_cote(place->cote), mot_alignement(place->alignement), (int)place->ecart,
                          (int)place->decalage_x, (int)place->decalage_y, (unsigned long long)place->date);
    }
    for (int k = 0; k < reglages->nb_candidats; k++) {
        if (!texte_valide(reglages->candidats[k], TAILLE_MAX_ADRESSE, adresse_valide))
            return 0;
        ajouter_texte(tampon, taille, &position, "candidat=%s\n", reglages->candidats[k]);
    }
    if (reglages->dernier[0])
        ajouter_texte(tampon, taille, &position, "dernier=%s\n", reglages->dernier);
    if (reglages->choix[0])
        ajouter_texte(tampon, taille, &position, "choix=%s%s%s\n", reglages->choix,
                      reglages->adresse_choix[0] ? " " : "", reglages->adresse_choix);
    if (reglages->choix[0] && reglages->port_choix)
        ajouter_texte(tampon, taille, &position, "port_choix=%u\n", (unsigned)reglages->port_choix);
    if (reglages->choix[0] && reglages->ecoute_seule)
        ajouter_texte(tampon, taille, &position, "ecoute_seule=oui\n");
    if (reglages->sans_reechelle_image_glisser)
        ajouter_texte(tampon, taille, &position, "reechelle_image_glisser=non\n");
    if (reglages->mises_a_jour_automatiques)
        ajouter_texte(tampon, taille, &position, "mises_a_jour_automatiques=oui\n");
    if (reglages->recherche_hebdomadaire)
        ajouter_texte(tampon, taille, &position, "recherche_hebdomadaire=oui\n");
    return position < taille ? position : 0;
}

int noter_liaison(Reglages *reglages, const char *nom, const char *ip, uint16_t port, const char *adresse_tentee)
{
    if (!nom || !nom_valide(nom, strlen(nom)))
        return 0;
    int change = 0;
    int k = chercher_poste(reglages, nom);
    PosteConnu poste;
    if (k >= 0) {
        poste = reglages->postes[k];
    } else {
        memset(&poste, 0, sizeof poste);
        copier(poste.nom, nom, strlen(nom));
        // Liste pleine : le poste le moins récent, à la fin, laisse sa place
        k = reglages->nb_postes < MAX_POSTES_CONNUS ? reglages->nb_postes++ : MAX_POSTES_CONNUS - 1;
        change = 1;
    }
    if (ip && ip_valide(ip, strlen(ip)) && !(poste.nb_adresses > 0 && strcmp(poste.adresses[0], ip) == 0)) {
        int n = poste.nb_adresses;
        for (int a = 0; a < n; a++)
            if (meme_texte(poste.adresses[a], ip)) {
                memmove(poste.adresses[a], poste.adresses[a + 1], (size_t)(n - a - 1) * TAILLE_MAX_ADRESSE_IP);
                n--;
                break;
            }
        if (n == MAX_ADRESSES_POSTE)
            n--;
        memmove(poste.adresses[1], poste.adresses[0], (size_t)n * TAILLE_MAX_ADRESSE_IP);
        copier(poste.adresses[0], ip, strlen(ip));
        poste.nb_adresses = n + 1;
        change = 1;
    }
    const uint16_t retenu = port == PORT_PARTAGE ? 0 : port;
    if (port >= PORT_MIN && poste.port != retenu) {
        poste.port = retenu;
        change = 1;
    }
    // Le poste passe en tête : la liste va du plus récent au moins récent
    if (k > 0)
        change = 1;
    memmove(&reglages->postes[1], &reglages->postes[0], (size_t)k * sizeof poste);
    reglages->postes[0] = poste;

    if (!meme_texte(reglages->dernier, nom)) {
        // La place des réglages est rangée avec le poste qui l'occupait, et celle de ce poste la remplace
        if (reglages->dernier[0]) {
            const int ancien = chercher_poste(reglages, reglages->dernier);
            const ReglagePlacement sienne = reglages->postes[0].place;
            if (ancien >= 0)
                reglages->postes[ancien].place = placement_reglages(reglages);
            regler_placement(reglages, &sienne);
        }
        memset(&reglages->postes[0].place, 0, sizeof reglages->postes[0].place);
        copier(reglages->dernier, nom, strlen(nom));
        change = 1;
    }
    // Un poste peut avoir été choisi par son nom ou par une adresse
    if (reglages->choix[0] &&
        (meme_texte(reglages->choix, nom) || (ip && meme_texte(reglages->choix, ip)) ||
         (adresse_tentee && meme_texte(reglages->choix, adresse_tentee)))) {
        reglages->choix[0] = 0;
        reglages->adresse_choix[0] = 0;
        reglages->port_choix = 0;
        reglages->ecoute_seule = 0;
        change = 1;
    }
    for (int c = 0; c < reglages->nb_candidats;) {
        char candidat[TAILLE_MAX_ADRESSE];
        separer_port(reglages->candidats[c], candidat);
        if (meme_texte(candidat, nom) || (ip && meme_texte(candidat, ip)) ||
            (adresse_tentee && meme_texte(candidat, adresse_tentee))) {
            memmove(reglages->candidats[c], reglages->candidats[c + 1],
                    (size_t)(reglages->nb_candidats - c - 1) * TAILLE_MAX_ADRESSE);
            reglages->nb_candidats--;
            change = 1;
        } else {
            c++;
        }
    }
    return change;
}

static int est_suspendu(const PostesAppaires *appaires, const char *nom)
{
    if (!appaires)
        return 0;
    for (int k = 0; k < appaires->nombre; k++)
        if (appaires->postes[k].suspendu && meme_texte(appaires->postes[k].nom, nom))
            return 1;
    return 0;
}

// ports peut être NULL
static void ajouter_candidat(char liste[][TAILLE_MAX_ADRESSE], uint16_t *ports, int *nombre, int max, const char *texte,
                             uint16_t port)
{
    if (!texte[0] || *nombre >= max || strlen(texte) >= TAILLE_MAX_ADRESSE)
        return;
    for (int k = 0; k < *nombre; k++)
        if (meme_texte(liste[k], texte))
            return;
    if (ports)
        ports[*nombre] = port;
    copier(liste[(*nombre)++], texte, strlen(texte));
}

static void ajouter_poste(const PosteConnu *poste, const PostesAppaires *appaires, char liste[][TAILLE_MAX_ADRESSE],
                          uint16_t *ports, int *nombre, int max)
{
    if (est_suspendu(appaires, poste->nom))
        return;
    ajouter_candidat(liste, ports, nombre, max, poste->nom, poste->port);
    for (int a = 0; a < poste->nb_adresses; a++)
        ajouter_candidat(liste, ports, nombre, max, poste->adresses[a], poste->port);
}

int adresses_du_poste(const Reglages *reglages, const char *nom, char liste[][TAILLE_MAX_ADRESSE], int max)
{
    int k = chercher_poste(reglages, nom);
    int nombre = 0;
    if (k >= 0)
        ajouter_poste(&reglages->postes[k], NULL, liste, NULL, &nombre, max);
    return nombre;
}

const char *poste_attendu(const Reglages *reglages, const PostesAppaires *appaires)
{
    if (reglages->choix[0])
        return reglages->choix;
    if (reglages->dernier[0] && chercher_poste(reglages, reglages->dernier) >= 0 &&
        !est_suspendu(appaires, reglages->dernier))
        return reglages->dernier;
    return "";
}

int candidats_reglages(const Reglages *reglages, const PostesAppaires *appaires, char liste[][TAILLE_MAX_ADRESSE],
                       uint16_t *ports, int max)
{
    int nombre = 0;
    if (reglages->choix[0]) {
        // Choix explicite de l'utilisateur : la suspension ne l'écarte pas, la fenêtre ne le permet que hors suspension
        int k = chercher_poste(reglages, reglages->choix);
        const uint16_t port = reglages->port_choix ? reglages->port_choix : k >= 0 ? reglages->postes[k].port : 0;
        ajouter_candidat(liste, ports, &nombre, max, reglages->choix, port);
        ajouter_candidat(liste, ports, &nombre, max, reglages->adresse_choix, port);
        if (k >= 0) {
            PosteConnu poste = reglages->postes[k];
            poste.port = port;
            ajouter_poste(&poste, NULL, liste, ports, &nombre, max);
        }
        return nombre;
    }
    // Le dernier poste joint est attendu seul : un autre ne doit pas prendre sa place
    int dernier = poste_attendu(reglages, appaires)[0] ? chercher_poste(reglages, reglages->dernier) : -1;
    if (dernier >= 0) {
        ajouter_poste(&reglages->postes[dernier], appaires, liste, ports, &nombre, max);
        return nombre;
    }
    if (!est_suspendu(appaires, reglages->adresse))
        ajouter_candidat(liste, ports, &nombre, max, reglages->adresse, 0);
    for (int k = 0; k < reglages->nb_postes; k++)
        if (k != dernier)
            ajouter_poste(&reglages->postes[k], appaires, liste, ports, &nombre, max);
    for (int k = 0; k < reglages->nb_candidats; k++) {
        char seul[TAILLE_MAX_ADRESSE];
        const uint16_t port = separer_port(reglages->candidats[k], seul);
        if (!est_suspendu(appaires, seul))
            ajouter_candidat(liste, ports, &nombre, max, seul, port);
    }
    return nombre;
}
