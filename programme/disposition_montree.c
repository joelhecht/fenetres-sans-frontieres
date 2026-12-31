// Disposition des écrans pour l'image du panneau (disposition_montree.h)
#include "disposition_montree.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int numero_de_nom(const WCHAR *nom)
{
    const WCHAR *fin = wcspbrk(nom, L"0123456789");
    return fin ? _wtoi(fin) : 0;
}

void numeroter_ecrans(int nombre, const WCHAR noms[][TAILLE_NOM_ECRAN], int numeros[])
{
    for (int i = 0; i < nombre; i++) {
        numeros[i] = 1;
        for (int j = 0; j < nombre; j++)
            numeros[i] += numero_de_nom(noms[j]) < numero_de_nom(noms[i]);
    }
}

static DescriptionPoste ecrans_du_poste(const DispositionMontree *d, int autre)
{
    DescriptionPoste poste = { 0 };
    for (int i = 0; i < d->nombre; i++)
        if (d->ecrans[i].autre == autre) {
            const RECT *r = &d->ecrans[i].ou;
            poste.ecrans[poste.nb_ecrans++] = (DescriptionEcran){
                .x = r->left, .y = r->top, .largeur = (uint32_t)(r->right - r->left), .hauteur = (uint32_t)(r->bottom - r->top)
            };
        }
    return poste;
}

void composer_disposition(const DescriptionPoste *ecrans, const WCHAR noms[][TAILLE_NOM_ECRAN], const int autres[],
                          DispositionMontree *d)
{
    int numeros[MAX_ECRANS_POSTE];
    memset(d, 0, sizeof *d);
    d->nombre = (int)ecrans->nb_ecrans;
    numeroter_ecrans(d->nombre, noms, numeros);
    for (int i = 0; i < d->nombre; i++) {
        const DescriptionEcran *e = &ecrans->ecrans[i];
        d->ecrans[i] = (EcranMontre){ { e->x, e->y, e->x + (LONG)e->largeur, e->y + (LONG)e->hauteur }, numeros[i], autres[i], L"" };
        wcscpy_s(d->ecrans[i].nom, TAILLE_NOM_ECRAN, noms[i]);
    }
    const DescriptionPoste ici = ecrans_du_poste(d, 0), autre = ecrans_du_poste(d, 1);
    if (!ici.nb_ecrans || !autre.nb_ecrans)
        return;
    // Les écrans de l'autre poste sont déjà dans le repère d'ici
    ReglagePlacement lue;
    deduire_placement(&ici, &autre, 0, 0, COTE_DROITE, &lue);
    const int en_bloc = lue.alignement == ALIGNE_CENTRE && !lue.ecart;
    d->place = en_bloc && lue.cote == COTE_GAUCHE   ? PLACE_A_GAUCHE
               : en_bloc && lue.cote == COTE_DROITE ? PLACE_A_DROITE
                                                    : PLACE_DE_WINDOWS;
}

int lire_disposition_montree(DispositionMontree *d)
{
    DescriptionPoste ecrans;
    WCHAR noms[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN] = { 0 };
    int autres[MAX_ECRANS_POSTE] = { 0 };
    memset(d, 0, sizeof *d);
    if (!decrire_ecrans(&ecrans, 1, noms))
        return 0;
    for (uint32_t i = 0; i < ecrans.nb_ecrans; i++)
        autres[i] = est_ecran_virtuel(noms[i]) != 0;
    composer_disposition(&ecrans, noms, autres, d);
    return 1;
}

void deplacer_autre_poste(DispositionMontree *d, PlaceMontree place)
{
    const DescriptionPoste ici = ecrans_du_poste(d, 0), autre = ecrans_du_poste(d, 1);
    DescriptionPoste deplace;
    if (!ici.nb_ecrans || !autre.nb_ecrans || (place != PLACE_A_GAUCHE && place != PLACE_A_DROITE))
        return;
    placer_poste(&ici, &autre, place == PLACE_A_GAUCHE ? COTE_GAUCHE : COTE_DROITE, ALIGNE_CENTRE, &deplace);
    for (int i = 0, k = 0; i < d->nombre; i++)
        if (d->ecrans[i].autre) {
            const DescriptionEcran *e = &deplace.ecrans[k++];
            d->ecrans[i].ou = (RECT){ e->x, e->y, e->x + (LONG)e->largeur, e->y + (LONG)e->hauteur };
        }
    d->place = place;
}

int appliquer_place_montree(const DispositionMontree *d)
{
    int prepares = 0, refus = 0;
    for (int i = 0; i < d->nombre; i++) {
        if (!d->ecrans[i].autre)
            continue;
        DEVMODEW mode = { .dmSize = sizeof mode, .dmFields = DM_POSITION };
        mode.dmPosition = (POINTL){ d->ecrans[i].ou.left, d->ecrans[i].ou.top };
        refus += ChangeDisplaySettingsExW(d->ecrans[i].nom, &mode, NULL, CDS_UPDATEREGISTRY | CDS_NORESET, NULL) !=
                 DISP_CHANGE_SUCCESSFUL;
        prepares++;
    }
    // Tous les écrans préparés bougent ensemble
    return prepares && !refus && ChangeDisplaySettingsExW(NULL, NULL, NULL, 0, NULL) == DISP_CHANGE_SUCCESSFUL;
}

RECT place_dans_image(const DispositionMontree *d, int rang, RECT cadre)
{
    RECT tous = d->ecrans[0].ou;
    for (int i = 1; i < d->nombre; i++) {
        const RECT *r = &d->ecrans[i].ou;
        tous = (RECT){ min(tous.left, r->left), min(tous.top, r->top), max(tous.right, r->right), max(tous.bottom, r->bottom) };
    }
    const double largeur = tous.right - tous.left, hauteur = tous.bottom - tous.top;
    const double place_l = cadre.right - cadre.left, place_h = cadre.bottom - cadre.top;
    const double echelle = min(place_l / largeur, place_h / hauteur);
    const double gauche = cadre.left + (place_l - largeur * echelle) / 2, haut = cadre.top + (place_h - hauteur * echelle) / 2;
    const RECT *r = &d->ecrans[rang].ou;
    return (RECT){ (LONG)(gauche + (r->left - tous.left) * echelle), (LONG)(haut + (r->top - tous.top) * echelle),
                   (LONG)(gauche + (r->right - tous.left) * echelle), (LONG)(haut + (r->bottom - tous.top) * echelle) };
}
