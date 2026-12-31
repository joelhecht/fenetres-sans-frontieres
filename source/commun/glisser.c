#include "glisser.h"

#include "protocole.h"

#include <string.h>

// u32 numéro puis u8 valeur, commun au début, à l'effet et à la fin
static size_t ecrire_numero_et_octet(uint32_t numero, uint8_t valeur, uint8_t *tampon, size_t taille)
{
    if (taille < 5 || !(numero & NUMERO_GLISSER))
        return 0;
    *ecrire_u32_protocole(tampon, numero) = valeur;
    return 5;
}

static int lire_numero_et_octet(const uint8_t *tampon, size_t taille, uint32_t *numero, uint8_t *valeur,
                                uint8_t maximum)
{
    if (taille != 5)
        return 0;
    *valeur = *lire_u32_protocole(tampon, numero);
    return (*numero & NUMERO_GLISSER) && *valeur <= maximum;
}

size_t ecrire_debut_glisser(const DebutGlisser *debut, uint8_t *tampon, size_t taille)
{
    if (debut->sens > GLISSER_DEPUIS_MIROIR || debut->source_elevee > 1 || debut->source_xaml > 1 || taille < 6 ||
        !ecrire_numero_et_octet(debut->numero, debut->sens, tampon, taille))
        return 0;
    tampon[5] =
        (uint8_t)((debut->source_elevee ? DEBUT_SOURCE_ELEVEE : 0) | (debut->source_xaml ? DEBUT_SOURCE_XAML : 0));
    uint8_t *p = ecrire_liste_formats(tampon + 6, tampon + taille, debut->nb_formats, debut->formats);
    return p ? (size_t)(p - tampon) : 0;
}

int lire_debut_glisser(const uint8_t *tampon, size_t taille, DebutGlisser *debut)
{
    if (taille < 6 || !lire_numero_et_octet(tampon, 5, &debut->numero, &debut->sens, GLISSER_DEPUIS_MIROIR) ||
        (tampon[5] & ~DEBUT_OPTIONS))
        return 0;
    debut->source_elevee = (tampon[5] & DEBUT_SOURCE_ELEVEE) != 0;
    debut->source_xaml = (tampon[5] & DEBUT_SOURCE_XAML) != 0;
    return lire_liste_formats(tampon + 6, tampon + taille, &debut->nb_formats, debut->formats) == tampon + taille;
}

size_t ecrire_position_glisser(const PositionGlisser *position, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_POSITION_GLISSER || !(position->numero & NUMERO_GLISSER) ||
        (position->touches & ~GLISSER_TOUCHES_CONNUES))
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, position->numero);
    p = ecrire_u32_protocole(ecrire_u32_protocole(p, (uint32_t)position->x), (uint32_t)position->y);
    *p = position->touches;
    return TAILLE_POSITION_GLISSER;
}

int lire_position_glisser(const uint8_t *tampon, size_t taille, PositionGlisser *position)
{
    if (taille != TAILLE_POSITION_GLISSER)
        return 0;
    uint32_t x, y;
    const uint8_t *p = lire_u32_protocole(lire_u32_protocole(lire_u32_protocole(tampon, &position->numero), &x), &y);
    position->x = (int32_t)x;
    position->y = (int32_t)y;
    position->touches = *p;
    return (position->numero & NUMERO_GLISSER) && !(position->touches & ~GLISSER_TOUCHES_CONNUES);
}

size_t ecrire_effet_glisser(const ReponseGlisser *reponse, uint8_t *tampon, size_t taille)
{
    return reponse->effet <= GLISSER_EFFET_COPIE
               ? ecrire_numero_et_octet(reponse->numero, reponse->effet, tampon, taille)
               : 0;
}

int lire_effet_glisser(const uint8_t *tampon, size_t taille, ReponseGlisser *reponse)
{
    return lire_numero_et_octet(tampon, taille, &reponse->numero, &reponse->effet, GLISSER_EFFET_COPIE);
}

size_t ecrire_fin_glisser(const FinGlisser *fin, uint8_t *tampon, size_t taille)
{
    return fin->issue <= GLISSER_DEPOSE ? ecrire_numero_et_octet(fin->numero, fin->issue, tampon, taille) : 0;
}

int lire_fin_glisser(const uint8_t *tampon, size_t taille, FinGlisser *fin)
{
    return lire_numero_et_octet(tampon, taille, &fin->numero, &fin->issue, GLISSER_DEPOSE);
}

static int image_valide(uint32_t numero, uint16_t largeur, uint16_t hauteur)
{
    return (numero & NUMERO_GLISSER) && largeur && hauteur && largeur <= COTE_MAX_IMAGE_GLISSER &&
           hauteur <= COTE_MAX_IMAGE_GLISSER;
}

size_t ecrire_entete_image_glisser(const ImageGlisser *image, uint8_t entete[TAILLE_ENTETE_IMAGE_GLISSER])
{
    if (!image_valide(image->numero, image->largeur, image->hauteur) || (image->options & ~IMAGE_GLISSER_OPTIONS))
        return 0;
    uint8_t *p = ecrire_u32_protocole(entete, image->numero);
    p = ecrire_u16_protocole(ecrire_u16_protocole(p, image->largeur), image->hauteur);
    p = ecrire_u32_protocole(ecrire_u32_protocole(p, (uint32_t)image->x), (uint32_t)image->y);
    *p = image->options;
    return TAILLE_ENTETE_IMAGE_GLISSER;
}

int lire_image_glisser(const uint8_t *tampon, size_t taille, ImageGlisser *image)
{
    if (taille < TAILLE_ENTETE_IMAGE_GLISSER)
        return 0;
    uint32_t x, y;
    const uint8_t *p = lire_u32_protocole(tampon, &image->numero);
    p = lire_u16_protocole(lire_u16_protocole(p, &image->largeur), &image->hauteur);
    p = lire_u32_protocole(lire_u32_protocole(p, &x), &y);
    image->x = (int32_t)x;
    image->y = (int32_t)y;
    image->options = *p++;
    image->points = p;
    return image_valide(image->numero, image->largeur, image->hauteur) && !(image->options & ~IMAGE_GLISSER_OPTIONS) &&
           taille - TAILLE_ENTETE_IMAGE_GLISSER == (size_t)image->largeur * image->hauteur * 4;
}

static int genre_description_valide(int32_t genre)
{
    return genre >= DESCRIPTION_GLISSER_AUCUNE && genre <= DESCRIPTION_GLISSER_GENRE_MAX;
}

// u16 longueur puis le texte ; NULL s'il ne tient pas
static uint8_t *ecrire_texte_description(uint8_t *p, const uint8_t *fin, const char *texte)
{
    size_t n = strlen(texte);
    if (n >= TAILLE_MAX_TEXTE_DESCRIPTION || (size_t)(fin - p) < 2 + n)
        return NULL;
    p = ecrire_u16_protocole(p, (uint16_t)n);
    memcpy(p, texte, n);
    return p + n;
}

// Texte terminé par un zéro dans texte ; NULL s'il dépasse fin, est trop long ou contient un zéro
static const uint8_t *lire_texte_description(const uint8_t *p, const uint8_t *fin, char *texte)
{
    uint16_t n;
    if (fin - p < 2)
        return NULL;
    p = lire_u16_protocole(p, &n);
    if (n >= TAILLE_MAX_TEXTE_DESCRIPTION || fin - p < n || memchr(p, 0, n))
        return NULL;
    memcpy(texte, p, n);
    texte[n] = 0;
    return p + n;
}

size_t ecrire_description_glisser(const DescriptionGlisser *description, uint8_t *tampon, size_t taille)
{
    if (taille < 4 || !genre_description_valide(description->genre))
        return 0;
    uint8_t *p = ecrire_u32_protocole(tampon, (uint32_t)description->genre);
    p = ecrire_texte_description(p, tampon + taille, description->message);
    p = p ? ecrire_texte_description(p, tampon + taille, description->insere) : NULL;
    return p ? (size_t)(p - tampon) : 0;
}

int lire_description_glisser(const uint8_t *tampon, size_t taille, DescriptionGlisser *description)
{
    if (taille < 4)
        return 0;
    uint32_t genre;
    const uint8_t *p = lire_u32_protocole(tampon, &genre);
    description->genre = (int32_t)genre;
    p = lire_texte_description(p, tampon + taille, description->message);
    p = p ? lire_texte_description(p, tampon + taille, description->insere) : NULL;
    return p == tampon + taille && genre_description_valide(description->genre);
}

size_t ecrire_liberation_glisser(uint32_t numero, uint8_t *tampon, size_t taille)
{
    if (taille < TAILLE_LIBERATION_GLISSER || !(numero & NUMERO_GLISSER))
        return 0;
    ecrire_u32_protocole(tampon, numero);
    return TAILLE_LIBERATION_GLISSER;
}

int lire_liberation_glisser(const uint8_t *tampon, size_t taille, uint32_t *numero)
{
    if (taille != TAILLE_LIBERATION_GLISSER)
        return 0;
    lire_u32_protocole(tampon, numero);
    return (*numero & NUMERO_GLISSER) != 0;
}
