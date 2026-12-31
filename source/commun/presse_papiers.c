#include "presse_papiers.h"

#include "glisser.h"
#include "protocole.h"

#include <stdlib.h>
#include <string.h>

// Un nom de format : de 1 à TAILLE_MAX_NOM_FORMAT - 1 caractères ASCII visibles
static int nom_valide(const char *nom, size_t longueur)
{
    if (longueur == 0 || longueur >= TAILLE_MAX_NOM_FORMAT)
        return 0;
    for (size_t i = 0; i < longueur; i++)
        if (nom[i] < 0x21 || nom[i] > 0x7E)
            return 0;
    return 1;
}

// Écrit u8 longueur puis le nom ; renvoie NULL si le nom est invalide ou dépasse la fin
static uint8_t *ecrire_nom(uint8_t *p, const uint8_t *fin, const char *nom)
{
    size_t longueur = strlen(nom);
    if (!nom_valide(nom, longueur) || (size_t)(fin - p) < 1 + longueur)
        return NULL;
    *p++ = (uint8_t)longueur;
    memcpy(p, nom, longueur);
    return p + longueur;
}

// Lit u8 longueur puis le nom, terminé ensuite par un zéro ; renvoie NULL s'il est invalide ou dépasse la fin
static const uint8_t *lire_nom(const uint8_t *p, const uint8_t *fin, char nom[TAILLE_MAX_NOM_FORMAT])
{
    if (fin - p < 1)
        return NULL;
    size_t longueur = *p++;
    if ((size_t)(fin - p) < longueur || !nom_valide((const char *)p, longueur))
        return NULL;
    memcpy(nom, p, longueur);
    nom[longueur] = 0;
    return p + longueur;
}

uint8_t *ecrire_liste_formats(uint8_t *p, const uint8_t *fin, int nb_formats,
                              const char formats[][TAILLE_MAX_NOM_FORMAT])
{
    if (nb_formats < 0 || nb_formats > MAX_FORMATS_PRESSE_PAPIERS || fin - p < 1)
        return NULL;
    *p++ = (uint8_t)nb_formats;
    for (int i = 0; i < nb_formats && p; i++)
        p = ecrire_nom(p, fin, formats[i]);
    return p;
}

const uint8_t *lire_liste_formats(const uint8_t *p, const uint8_t *fin, int *nb_formats,
                                  char formats[][TAILLE_MAX_NOM_FORMAT])
{
    if (fin - p < 1)
        return NULL;
    *nb_formats = *p++;
    if (*nb_formats > MAX_FORMATS_PRESSE_PAPIERS)
        return NULL;
    for (int i = 0; i < *nb_formats && p; i++)
        p = lire_nom(p, fin, formats[i]);
    return p;
}

size_t ecrire_annonce_presse_papiers(const AnnoncePressePapiers *annonce, uint8_t *tampon, size_t taille)
{
    if (taille < 5 || (annonce->numero & NUMERO_GLISSER))
        return 0;
    uint8_t *p = ecrire_liste_formats(ecrire_u32_protocole(tampon, annonce->numero), tampon + taille,
                                      annonce->nb_formats, annonce->formats);
    return p ? (size_t)(p - tampon) : 0;
}

int lire_annonce_presse_papiers(const uint8_t *tampon, size_t taille, AnnoncePressePapiers *annonce)
{
    if (taille < 5)
        return 0;
    const uint8_t *fin = tampon + taille;
    const uint8_t *p = lire_u32_protocole(tampon, &annonce->numero);
    if (annonce->numero & NUMERO_GLISSER)
        return 0;
    p = lire_liste_formats(p, fin, &annonce->nb_formats, annonce->formats);
    return p == fin;
}

int formats_contiennent(int nb_formats, const char formats[][TAILLE_MAX_NOM_FORMAT], const char *format)
{
    for (int i = 0; i < nb_formats; i++)
        if (strcmp(formats[i], format) == 0)
            return 1;
    return 0;
}

int annonce_contient(const AnnoncePressePapiers *annonce, const char *format)
{
    return formats_contiennent(annonce->nb_formats, annonce->formats, format);
}

size_t ecrire_demande_presse_papiers(const DemandePressePapiers *demande, uint8_t *tampon, size_t taille)
{
    if (taille < 8)
        return 0;
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(tampon, demande->numero_annonce), demande->numero);
    p = ecrire_nom(p, tampon + taille, demande->format);
    return p ? (size_t)(p - tampon) : 0;
}

int lire_demande_presse_papiers(const uint8_t *tampon, size_t taille, DemandePressePapiers *demande)
{
    if (taille < 8)
        return 0;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(tampon, &demande->numero_annonce), &demande->numero);
    p = lire_nom(p, tampon + taille, demande->format);
    return p == tampon + taille;
}

void ecrire_entete_contenu_presse_papiers(uint32_t numero_demande, uint8_t etat, uint32_t taille_totale,
                                          uint32_t position, uint8_t entete[TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS])
{
    uint8_t *p = ecrire_u32_protocole(entete, numero_demande);
    *p++ = etat;
    ecrire_u32_protocole(ecrire_u32_protocole(p, taille_totale), position);
}

int lire_contenu_presse_papiers(const uint8_t *tampon, size_t taille, MorceauPressePapiers *morceau)
{
    if (taille < TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS ||
        taille - TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS > TAILLE_MORCEAU_PRESSE_PAPIERS)
        return 0;
    const uint8_t *p = lire_u32_protocole(tampon, &morceau->numero_demande);
    morceau->etat = *p++;
    lire_u32_protocole(lire_u32_protocole(p, &morceau->taille_totale), &morceau->position);
    morceau->morceau = tampon + TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS;
    morceau->taille_morceau = (uint32_t)(taille - TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS);
    if (morceau->etat == CONTENU_INDISPONIBLE)
        return morceau->taille_totale == 0 && morceau->position == 0 && morceau->taille_morceau == 0;
    return morceau->etat == CONTENU_FOURNI && morceau->taille_totale <= TAILLE_MAX_CONTENU_PRESSE_PAPIERS &&
           morceau->position <= morceau->taille_totale &&
           morceau->taille_morceau <= morceau->taille_totale - morceau->position;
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

int chemin_relatif_valide(const char *chemin, size_t longueur)
{
    if (longueur == 0 || longueur >= TAILLE_MAX_CHEMIN_FICHIER || chemin[0] == '/' || chemin[longueur - 1] == '/')
        return 0;
    size_t debut_partie = 0;
    for (size_t i = 0; i <= longueur; i++) {
        if (i == longueur || chemin[i] == '/') {
            size_t n = i - debut_partie;
            const char *partie = chemin + debut_partie;
            if (n == 0 || (n == 1 && partie[0] == '.') || (n == 2 && partie[0] == '.' && partie[1] == '.'))
                return 0;
            debut_partie = i + 1;
            continue;
        }
        unsigned char c = (unsigned char)chemin[i];
        if (c < 0x20 || c == 0x7F || c == '\\' || c == ':')
            return 0;
    }
    return 1;
}

// Le chemin d'origine ne va qu'à un élément du premier niveau
static int chemin_source_permis(const FichierCopie *f)
{
    return !f->chemin_source ||
           (!strchr(f->chemin, '/') && chemin_relatif_valide(f->chemin_source, strlen(f->chemin_source)));
}

// Chemin facultatif : u16 longueur, nulle sans chemin, puis le chemin
static uint8_t *ecrire_chemin_facultatif(uint8_t *p, const char *chemin)
{
    size_t n = chemin ? strlen(chemin) : 0;
    p = ecrire_u16_protocole(p, (uint16_t)n);
    if (n)
        memcpy(p, chemin, n);
    return p + n;
}

// Renvoie la position qui suit, NULL si le chemin dépasse fin ou si la mémoire manque
static const uint8_t *lire_chemin_facultatif(const uint8_t *p, const uint8_t *fin, char **chemin)
{
    uint16_t n;
    if (fin - p < 2)
        return NULL;
    p = lire_u16_protocole(p, &n);
    if (!n)
        return p;
    if ((size_t)(fin - p) < n || memchr(p, 0, n) || !(*chemin = malloc((size_t)n + 1)))
        return NULL;
    memcpy(*chemin, p, n);
    (*chemin)[n] = 0;
    return p + n;
}

size_t taille_liste_fichiers(const FichierCopie *fichiers, uint32_t nombre)
{
    size_t taille = 4;
    for (uint32_t i = 0; i < nombre; i++)
        taille += 2 + strlen(fichiers[i].chemin) + 1 + 8 + 8 + 2 +
                  (fichiers[i].chemin_source ? strlen(fichiers[i].chemin_source) : 0);
    return taille;
}

size_t ecrire_liste_fichiers(const FichierCopie *fichiers, uint32_t nombre, uint8_t *tampon, size_t taille)
{
    if (nombre > MAX_FICHIERS_PRESSE_PAPIERS || taille < taille_liste_fichiers(fichiers, nombre))
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, nombre);
    for (uint32_t i = 0; i < nombre; i++) {
        const FichierCopie *f = &fichiers[i];
        size_t longueur = strlen(f->chemin);
        if (!chemin_relatif_valide(f->chemin, longueur) || (f->dossier && f->taille) || !chemin_source_permis(f))
            return 0;
        p = ecrire_u16_protocole(p, (uint16_t)longueur);
        memcpy(p, f->chemin, longueur);
        p += longueur;
        *p++ = f->dossier ? 1 : 0;
        p = ecrire_u64(ecrire_u64(p, f->taille), (uint64_t)f->date_ecriture);
        p = ecrire_chemin_facultatif(p, f->chemin_source);
    }
    return (size_t)(p - tampon);
}

void liberer_liste_fichiers(FichierCopie *fichiers, uint32_t nombre)
{
    if (!fichiers)
        return;
    for (uint32_t i = 0; i < nombre; i++) {
        free(fichiers[i].chemin);
        free(fichiers[i].chemin_source);
    }
    free(fichiers);
}

int lire_liste_fichiers(const uint8_t *tampon, size_t taille, FichierCopie **fichiers, uint32_t *nombre)
{
    *fichiers = NULL;
    *nombre = 0;
    if (taille < 4)
        return 0;
    const uint8_t *fin = tampon + taille;
    uint32_t annonce;
    const uint8_t *p = lire_u32_protocole(tampon, &annonce);
    // Chaque entrée occupe au moins 22 octets : un nombre plus grand que le message ne peut qu'être faux
    if (annonce > MAX_FICHIERS_PRESSE_PAPIERS || annonce > (taille - 4) / 22)
        return 0;
    FichierCopie *liste = calloc(annonce ? annonce : 1, sizeof *liste);
    if (!liste)
        return 0;
    uint32_t lus = 0;
    for (; lus < annonce; lus++) {
        FichierCopie *f = &liste[lus];
        uint16_t longueur;
        if (fin - p < 2)
            break;
        p = lire_u16_protocole(p, &longueur);
        if ((size_t)(fin - p) < (size_t)longueur + 19 || !chemin_relatif_valide((const char *)p, longueur) ||
            memchr(p, 0, longueur))
            break;
        if (!(f->chemin = malloc((size_t)longueur + 1)))
            break;
        memcpy(f->chemin, p, longueur);
        f->chemin[longueur] = 0;
        p += longueur;
        f->dossier = *p++;
        uint64_t date;
        p = lire_u64(lire_u64(p, &f->taille), &date);
        f->date_ecriture = (int64_t)date;
        if (f->dossier > 1 || (f->dossier && f->taille)) {
            free(f->chemin);
            f->chemin = NULL;
            break;
        }
        const uint8_t *suite = lire_chemin_facultatif(p, fin, &f->chemin_source);
        if (!suite || !chemin_source_permis(f)) {
            free(f->chemin);
            free(f->chemin_source);
            f->chemin = f->chemin_source = NULL;
            break;
        }
        p = suite;
    }
    if (lus != annonce || p != fin) {
        liberer_liste_fichiers(liste, lus);
        return 0;
    }
    *fichiers = liste;
    *nombre = annonce;
    return 1;
}

size_t ecrire_demande_fichier(const DemandeFichier *demande, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_DEMANDE_FICHIER || demande->taille == 0 || demande->taille > TAILLE_MAX_TRANCHE_FICHIER)
        return 0;
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(tampon, demande->numero_annonce), demande->numero);
    p = ecrire_u64(ecrire_u32_protocole(p, demande->rang), demande->position);
    ecrire_u32_protocole(p, demande->taille);
    return TAILLE_DEMANDE_FICHIER;
}

int lire_demande_fichier(const uint8_t *tampon, size_t taille, DemandeFichier *demande)
{
    if (taille != TAILLE_DEMANDE_FICHIER)
        return 0;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(tampon, &demande->numero_annonce), &demande->numero);
    p = lire_u64(lire_u32_protocole(p, &demande->rang), &demande->position);
    lire_u32_protocole(p, &demande->taille);
    return demande->taille > 0 && demande->taille <= TAILLE_MAX_TRANCHE_FICHIER;
}

void ecrire_entete_tranche_modifiee(const TrancheModifiee *t, uint8_t entete[TAILLE_ENTETE_TRANCHE_MODIFIEE])
{
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(entete, t->numero_annonce), t->numero);
    p = ecrire_u64(ecrire_u32_protocole(p, t->rang), t->taille_connue);
    p = ecrire_u64(ecrire_u64(p, (uint64_t)t->date_connue), t->taille_totale);
    ecrire_u64(ecrire_u64(p, (uint64_t)t->date_ecriture), t->position);
}

int lire_tranche_modifiee(const uint8_t *tampon, size_t taille, TrancheModifiee *t)
{
    if (taille < TAILLE_ENTETE_TRANCHE_MODIFIEE ||
        taille - TAILLE_ENTETE_TRANCHE_MODIFIEE > TAILLE_MAX_TRANCHE_MODIFIEE)
        return 0;
    uint64_t connue, date;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(tampon, &t->numero_annonce), &t->numero);
    p = lire_u64(lire_u32_protocole(p, &t->rang), &t->taille_connue);
    p = lire_u64(lire_u64(p, &connue), &t->taille_totale);
    t->date_connue = (int64_t)connue;
    t->octets = lire_u64(lire_u64(p, &date), &t->position);
    t->date_ecriture = (int64_t)date;
    t->taille = (uint32_t)(taille - TAILLE_ENTETE_TRANCHE_MODIFIEE);
    return t->position <= t->taille_totale && t->taille <= t->taille_totale - t->position &&
           (t->taille > 0 || t->taille_totale == 0);
}

void ecrire_reponse_renvoi(uint32_t numero, EtatRenvoi etat, uint32_t rang, uint8_t message[TAILLE_REPONSE_RENVOI])
{
    uint8_t *p = ecrire_u32_protocole(message, numero);
    *p++ = (uint8_t)etat;
    ecrire_u32_protocole(p, rang);
}

int lire_reponse_renvoi(const uint8_t *tampon, size_t taille, uint32_t *numero, EtatRenvoi *etat, uint32_t *rang)
{
    if (taille != TAILLE_REPONSE_RENVOI || tampon[4] > RENVOI_CONTENU_INCONNU || tampon[4] == RENVOI_LIAISON_COUPEE)
        return 0;
    lire_u32_protocole(tampon, numero);
    *etat = (EtatRenvoi)tampon[4];
    lire_u32_protocole(tampon + 5, rang);
    return 1;
}

// Nom d'un élément, à la fin de son message ; renvoie le nombre d'octets écrits
static size_t ecrire_nom_element(const char *nom, uint8_t *p)
{
    size_t longueur = strnlen(nom, TAILLE_MAX_NOM_ELEMENT - 1);
    memcpy(p, nom, longueur);
    return longueur;
}

// Un seul élément de chemin, qui ne remonte pas
static int lire_nom_element(const uint8_t *p, size_t longueur, char nom[TAILLE_MAX_NOM_ELEMENT])
{
    if (!longueur || longueur >= TAILLE_MAX_NOM_ELEMENT || memchr(p, 0, longueur) || memchr(p, '/', longueur) ||
        !chemin_relatif_valide((const char *)p, longueur))
        return 0;
    memcpy(nom, p, longueur);
    nom[longueur] = 0;
    return 1;
}

size_t ecrire_element_cree(const ElementCree *e, uint8_t message[TAILLE_MAX_ELEMENT_CREE])
{
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(message, e->numero_annonce), e->numero);
    p = ecrire_u32_protocole(p, e->rang_dossier);
    *p++ = e->dossier ? 1 : 0;
    return (size_t)(p - message) + ecrire_nom_element(e->nom, p);
}

int lire_element_cree(const uint8_t *tampon, size_t taille, ElementCree *e)
{
    if (taille < 13)
        return 0;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(tampon, &e->numero_annonce), &e->numero);
    p = lire_u32_protocole(p, &e->rang_dossier);
    e->dossier = *p++;
    return e->dossier <= 1 && lire_nom_element(p, taille - 13, e->nom);
}

size_t ecrire_element_deplace(const ElementDeplace *e, uint8_t message[TAILLE_MAX_ELEMENT_DEPLACE])
{
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(message, e->numero_annonce), e->numero);
    p = ecrire_u32_protocole(ecrire_u32_protocole(p, e->rang), e->numero_dossier);
    p = ecrire_u32_protocole(p, e->rang_dossier);
    return (size_t)(p - message) + ecrire_nom_element(e->nom, p);
}

int lire_element_deplace(const uint8_t *tampon, size_t taille, ElementDeplace *e)
{
    if (taille < 20)
        return 0;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(tampon, &e->numero_annonce), &e->numero);
    p = lire_u32_protocole(lire_u32_protocole(p, &e->rang), &e->numero_dossier);
    p = lire_u32_protocole(p, &e->rang_dossier);
    return lire_nom_element(p, taille - 20, e->nom);
}

void ecrire_element_efface(const ElementEfface *e, uint8_t message[TAILLE_ELEMENT_EFFACE])
{
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(message, e->numero_annonce), e->numero);
    ecrire_u64(ecrire_u64(ecrire_u32_protocole(p, e->rang), e->taille_connue), (uint64_t)e->date_connue);
}

int lire_element_efface(const uint8_t *tampon, size_t taille, ElementEfface *e)
{
    if (taille != TAILLE_ELEMENT_EFFACE)
        return 0;
    uint64_t date;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(tampon, &e->numero_annonce), &e->numero);
    lire_u64(lire_u64(lire_u32_protocole(p, &e->rang), &e->taille_connue), &date);
    e->date_connue = (int64_t)date;
    return 1;
}

void ecrire_version_original(const VersionOriginal *v, uint8_t message[TAILLE_VERSION_ORIGINAL])
{
    uint8_t *p = ecrire_u32_protocole(ecrire_u32_protocole(message, v->numero_annonce), v->rang);
    ecrire_u64(ecrire_u64(p, v->taille), (uint64_t)v->date_ecriture);
}

int lire_version_original(const uint8_t *tampon, size_t taille, VersionOriginal *v)
{
    if (taille != TAILLE_VERSION_ORIGINAL)
        return 0;
    uint64_t date;
    lire_u64(lire_u64(lire_u32_protocole(lire_u32_protocole(tampon, &v->numero_annonce), &v->rang), &v->taille), &date);
    v->date_ecriture = (int64_t)date;
    return 1;
}

void ecrire_tenue_original(const TenueOriginal *t, uint8_t message[TAILLE_TENUE_ORIGINAL])
{
    ecrire_u32_protocole(ecrire_u32_protocole(ecrire_u32_protocole(message, t->numero_annonce), t->rang), t->interdits);
}

int lire_tenue_original(const uint8_t *tampon, size_t taille, TenueOriginal *t)
{
    if (taille != TAILLE_TENUE_ORIGINAL)
        return 0;
    lire_u32_protocole(lire_u32_protocole(lire_u32_protocole(tampon, &t->numero_annonce), &t->rang), &t->interdits);
    return !(t->interdits & ~(uint32_t)(INTERDIT_ECRIRE | INTERDIT_EFFACER));
}

void liberer_contenu(ContenuEnCours *contenu)
{
    free(contenu->donnees);
    contenu->donnees = NULL;
    contenu->taille_totale = contenu->recu = 0;
}

SuiteMorceau ajouter_morceau(ContenuEnCours *contenu, const MorceauPressePapiers *morceau)
{
    if (morceau->numero_demande != contenu->numero_demande || morceau->etat != CONTENU_FOURNI)
        return MORCEAU_REFUSE;
    if (morceau->position == 0 && !contenu->donnees) {
        // Premier morceau : un contenu vide demande quand même un tampon, qui marque le début
        contenu->donnees = malloc(morceau->taille_totale ? morceau->taille_totale : 1);
        if (!contenu->donnees)
            return MORCEAU_REFUSE;
        contenu->taille_totale = morceau->taille_totale;
        contenu->recu = 0;
    }
    if (!contenu->donnees || morceau->taille_totale != contenu->taille_totale || morceau->position != contenu->recu ||
        (morceau->taille_morceau == 0 && morceau->taille_totale != 0)) {
        liberer_contenu(contenu);
        return MORCEAU_REFUSE;
    }
    memcpy(contenu->donnees + contenu->recu, morceau->morceau, morceau->taille_morceau);
    contenu->recu += morceau->taille_morceau;
    return contenu->recu == contenu->taille_totale ? MORCEAU_DERNIER : MORCEAU_ATTENDU;
}
