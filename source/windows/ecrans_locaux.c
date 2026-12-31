#include "ecrans_windows.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    DescriptionPoste *description;
    WCHAR (*noms)[TAILLE_NOM_ECRAN];
    int inclure_virtuels;
} Collecte;

static BOOL CALLBACK collecter_ecran(HMONITOR moniteur, HDC dc, LPRECT zone, LPARAM parametre)
{
    (void)dc;
    (void)zone;
    Collecte *collecte = (Collecte *)parametre;
    MONITORINFOEXW info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(moniteur, (MONITORINFO *)&info))
        return TRUE;
    if (!collecte->inclure_virtuels && est_ecran_virtuel(info.szDevice))
        return TRUE;

    DescriptionPoste *d = collecte->description;
    if (d->nb_ecrans == MAX_ECRANS_POSTE)
        return FALSE;
    DescriptionEcran *e = &d->ecrans[d->nb_ecrans];
    e->x = info.rcMonitor.left;
    e->y = info.rcMonitor.top;
    e->largeur = (uint32_t)(info.rcMonitor.right - info.rcMonitor.left);
    e->hauteur = (uint32_t)(info.rcMonitor.bottom - info.rcMonitor.top);
    e->echelle = (uint16_t)echelle_de_moniteur(moniteur);
    DEVMODEW mode = { .dmSize = sizeof mode };
    e->frequence = EnumDisplaySettingsExW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode, 0)
                       ? (uint16_t)mode.dmDisplayFrequency
                       : 0;
    e->principal = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    // Windows donne la zone de travail : la place prise par les barres en est l'écart avec l'écran entier
    e->reserve_gauche = (uint16_t)(info.rcWork.left - info.rcMonitor.left);
    e->reserve_haut = (uint16_t)(info.rcWork.top - info.rcMonitor.top);
    e->reserve_droite = (uint16_t)(info.rcMonitor.right - info.rcWork.right);
    e->reserve_bas = (uint16_t)(info.rcMonitor.bottom - info.rcWork.bottom);
    if (collecte->noms)
        wcscpy_s(collecte->noms[d->nb_ecrans], TAILLE_NOM_ECRAN, info.szDevice);
    d->nb_ecrans++;
    return TRUE;
}

int decrire_ecrans(DescriptionPoste *description, int inclure_virtuels, WCHAR noms[][TAILLE_NOM_ECRAN])
{
    memset(description, 0, sizeof *description);
    // Les noms sont collectés à part pour pouvoir les réordonner avec les écrans
    WCHAR noms_collectes[MAX_ECRANS_POSTE][TAILLE_NOM_ECRAN];
    Collecte collecte = { description, noms_collectes, inclure_virtuels };
    if (!EnumDisplayMonitors(NULL, NULL, collecter_ecran, (LPARAM)&collecte))
        return 0;

    DescriptionPoste avant_tri = *description;
    trier_par_position(description);
    if (noms) {
        for (uint32_t i = 0; i < description->nb_ecrans; i++) {
            // Les positions sont uniques : elles suffisent à retrouver chaque écran après le tri
            for (uint32_t j = 0; j < avant_tri.nb_ecrans; j++) {
                if (avant_tri.ecrans[j].x == description->ecrans[i].x &&
                    avant_tri.ecrans[j].y == description->ecrans[i].y) {
                    wcscpy_s(noms[i], TAILLE_NOM_ECRAN, noms_collectes[j]);
                    break;
                }
            }
        }
    }
    return 1;
}

typedef struct {
    UINT32 nb_chemins, nb_modes;
    DISPLAYCONFIG_PATH_INFO chemins[64];
    DISPLAYCONFIG_MODE_INFO modes[128];
} Disposition;

static int lire_disposition(UINT32 demande, Disposition *d)
{
    DISPLAYCONFIG_TOPOLOGY_ID topologie;
    d->nb_chemins = _countof(d->chemins);
    d->nb_modes = _countof(d->modes);
    return QueryDisplayConfig(demande, &d->nb_chemins, d->chemins, &d->nb_modes, d->modes,
                              demande == QDC_DATABASE_CURRENT ? &topologie : NULL) == ERROR_SUCCESS;
}

static const DISPLAYCONFIG_SOURCE_MODE *mode_du_chemin(const Disposition *d, UINT32 rang)
{
    const DISPLAYCONFIG_PATH_INFO *c = &d->chemins[rang];
    if (!(c->flags & DISPLAYCONFIG_PATH_ACTIVE) || c->sourceInfo.modeInfoIdx >= d->nb_modes)
        return NULL;
    return &d->modes[c->sourceInfo.modeInfoIdx].sourceMode;
}

static int est_chemin_reel(const DISPLAYCONFIG_PATH_INFO *chemin)
{
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source = { .header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof source,
                                                            chemin->sourceInfo.adapterId, chemin->sourceInfo.id } };
    return DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS && !est_ecran_virtuel(source.viewGdiDeviceName);
}

int disposition_memorisee(void)
{
    Disposition *appliquee = malloc(sizeof *appliquee), *memorisee = malloc(sizeof *memorisee);
    int pareilles = 1;
    if (appliquee && memorisee && lire_disposition(QDC_ONLY_ACTIVE_PATHS, appliquee) &&
        lire_disposition(QDC_DATABASE_CURRENT, memorisee)) {
        for (UINT32 i = 0; i < appliquee->nb_chemins && pareilles; i++) {
            const DISPLAYCONFIG_PATH_SOURCE_INFO *a = &appliquee->chemins[i].sourceInfo;
            const DISPLAYCONFIG_SOURCE_MODE *mode_a = mode_du_chemin(appliquee, i);
            if (!mode_a || !est_chemin_reel(&appliquee->chemins[i]))
                continue;
            for (UINT32 j = 0; j < memorisee->nb_chemins; j++) {
                const DISPLAYCONFIG_PATH_SOURCE_INFO *m = &memorisee->chemins[j].sourceInfo;
                const DISPLAYCONFIG_SOURCE_MODE *mode_m = mode_du_chemin(memorisee, j);
                if (mode_m && m->id == a->id && memcmp(&m->adapterId, &a->adapterId, sizeof a->adapterId) == 0 &&
                    (mode_a->width != mode_m->width || mode_a->height != mode_m->height ||
                     mode_a->position.x != mode_m->position.x || mode_a->position.y != mode_m->position.y))
                    pareilles = 0;
            }
        }
    }
    free(appliquee);
    free(memorisee);
    return pareilles;
}
