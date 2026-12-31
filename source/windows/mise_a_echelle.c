// Facteur d'échelle des écrans.
// Windows ne documente pas la modification de ce réglage : on passe par les types internes -3 et -4
// de DisplayConfigGetDeviceInfo et DisplayConfigSetDeviceInfo, connus par des outils qui les emploient.
// Le résultat est contrôlé par GetDpiForMonitor, qui est documentée.
#include "ecrans_windows.h"

#include <shellscalingapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define TYPE_LIRE_ECHELLE ((DISPLAYCONFIG_DEVICE_INFO_TYPE)-3)
#define TYPE_ECRIRE_ECHELLE ((DISPLAYCONFIG_DEVICE_INFO_TYPE)-4)

// Échelles proposées par Windows. Le réglage interne est un décalage dans ce tableau
// par rapport à l'échelle recommandée pour l'écran.
static const int ECHELLES[] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };
#define NB_ECHELLES ((int)(sizeof ECHELLES / sizeof ECHELLES[0]))

typedef struct {
    DISPLAYCONFIG_DEVICE_INFO_HEADER entete;
    INT32 minimum;  // décalages relatifs à l'échelle recommandée
    INT32 actuelle;
    INT32 maximum;
} LectureEchelle;

typedef struct {
    DISPLAYCONFIG_DEVICE_INFO_HEADER entete;
    INT32 valeur;
} EcritureEchelle;

// Le réglage porte sur la surface de bureau, repérée par son adaptateur et son numéro
static int trouver_surface(const WCHAR *nom, LUID *adaptateur, UINT32 *id)
{
    UINT32 nb_chemins = 0, nb_modes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &nb_chemins, &nb_modes) != ERROR_SUCCESS)
        return 0;
    DISPLAYCONFIG_PATH_INFO *chemins = calloc(nb_chemins, sizeof *chemins);
    DISPLAYCONFIG_MODE_INFO *modes = calloc(nb_modes, sizeof *modes);
    int trouve = 0;
    if (chemins && modes &&
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &nb_chemins, chemins, &nb_modes, modes, NULL) == ERROR_SUCCESS) {
        for (UINT32 i = 0; i < nb_chemins && !trouve; i++) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source = { 0 };
            source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            source.header.size = sizeof source;
            source.header.adapterId = chemins[i].sourceInfo.adapterId;
            source.header.id = chemins[i].sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS &&
                wcscmp(source.viewGdiDeviceName, nom) == 0) {
                *adaptateur = chemins[i].sourceInfo.adapterId;
                *id = chemins[i].sourceInfo.id;
                trouve = 1;
            }
        }
    }
    free(chemins);
    free(modes);
    return trouve;
}

static int lire_decalages(const WCHAR *nom, LectureEchelle *lecture)
{
    memset(lecture, 0, sizeof *lecture);
    lecture->entete.type = TYPE_LIRE_ECHELLE;
    lecture->entete.size = sizeof *lecture;
    if (!trouver_surface(nom, &lecture->entete.adapterId, &lecture->entete.id))
        return 0;
    if (DisplayConfigGetDeviceInfo(&lecture->entete) != ERROR_SUCCESS)
        return 0;
    int recommande = -lecture->minimum;
    return recommande >= 0 && recommande < NB_ECHELLES && recommande + lecture->actuelle >= 0 &&
           recommande + lecture->actuelle < NB_ECHELLES;
}

int lire_echelle(const WCHAR *nom, int *actuelle, int *recommandee, int *maximale)
{
    LectureEchelle lecture;
    if (!lire_decalages(nom, &lecture))
        return 0;
    int recommande = -lecture.minimum;
    int maximum = min(recommande + lecture.maximum, NB_ECHELLES - 1);
    *actuelle = ECHELLES[recommande + lecture.actuelle];
    *recommandee = ECHELLES[recommande];
    *maximale = ECHELLES[max(maximum, 0)];
    return 1;
}

int definir_echelle(const WCHAR *nom, int pourcent)
{
    LectureEchelle lecture;
    if (!lire_decalages(nom, &lecture))
        return 0;
    int voulu = -1;
    for (int i = 0; i < NB_ECHELLES; i++)
        if (ECHELLES[i] == pourcent)
            voulu = i;
    int recommande = -lecture.minimum;
    // Windows plafonne l'échelle selon la définition de l'écran
    if (voulu < 0 || voulu > recommande + lecture.maximum)
        return 0;
    if (voulu == recommande + lecture.actuelle)
        return 1;

    EcritureEchelle ecriture = { 0 };
    ecriture.entete.type = TYPE_ECRIRE_ECHELLE;
    ecriture.entete.size = sizeof ecriture;
    ecriture.entete.adapterId = lecture.entete.adapterId;
    ecriture.entete.id = lecture.entete.id;
    ecriture.valeur = voulu - recommande;
    return DisplayConfigSetDeviceInfo(&ecriture.entete) == ERROR_SUCCESS;
}

int echelle_de_moniteur(HMONITOR moniteur)
{
    UINT points_x, points_y;
    if (FAILED(GetDpiForMonitor(moniteur, MDT_EFFECTIVE_DPI, &points_x, &points_y)))
        return 0;
    // 96 points par pouce correspondent à 100 %
    return (int)((points_x * 100 + 48) / 96);
}

typedef struct {
    const WCHAR *nom;
    HMONITOR moniteur;
} RechercheMoniteur;

static BOOL CALLBACK comparer_moniteur(HMONITOR moniteur, HDC dc, LPRECT zone, LPARAM parametre)
{
    (void)dc;
    (void)zone;
    RechercheMoniteur *recherche = (RechercheMoniteur *)parametre;
    MONITORINFOEXW info = { .cbSize = sizeof info };
    if (GetMonitorInfoW(moniteur, (MONITORINFO *)&info) && wcscmp(info.szDevice, recherche->nom) == 0) {
        recherche->moniteur = moniteur;
        return FALSE;
    }
    return TRUE;
}

int echelle_effective(const WCHAR *nom)
{
    RechercheMoniteur recherche = { nom, NULL };
    EnumDisplayMonitors(NULL, NULL, comparer_moniteur, (LPARAM)&recherche);
    return recherche.moniteur ? echelle_de_moniteur(recherche.moniteur) : 0;
}
