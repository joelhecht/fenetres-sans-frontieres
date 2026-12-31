// Écrans virtuels créés par le pilote SudoVDA.
#include "ecrans_windows.h"

#include <setupapi.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <winioctl.h>

#include "sudovda-ioctl.h"

#define DELAI_COMMANDE_MS 5000
#define FREQUENCE_PAR_DEFAUT 60
// Écart minimal entre deux demandes d'extension du bureau, le temps que Windows applique la précédente
#define ECART_EXTENSIONS_MS 2000

typedef struct {
    GUID identifiant;  // choisi ici, il désigne l'écran dans les commandes au pilote
    LUID adaptateur;   // avec la cible, désigne l'écran dans la configuration d'affichage de Windows
    UINT32 cible;
} EcranAjoute;

// Une commande en cours : gardée hors de la pile, car le pilote peut y écrire après l'abandon de l'attente
typedef struct {
    OVERLAPPED attente;
    BYTE reponse[64];
} Commande;

static HANDLE pilote = INVALID_HANDLE_VALUE;
static HANDLE fil_signal_de_vie = NULL;
static volatile LONG arret_demande = 0;
static DWORD periode_signal_ms = 750;
static EcranAjoute ajoutes[MAX_ECRANS_VIRTUELS];
static int nb_ajoutes = 0;
// Le poste avait déjà deux écrans en duplication avant le premier ajout
static int duplication_initiale = 0;

// L'accès au pilote est asynchrone, pour qu'un pilote qui ne répond plus ne bloque pas l'appelant
static BOOL commander(DWORD code, void *demande, DWORD taille_demande, void *reponse, DWORD taille_reponse)
{
    Commande *commande = calloc(1, sizeof *commande);
    if (!commande || taille_reponse > sizeof commande->reponse) {
        free(commande);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    commande->attente.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!commande->attente.hEvent) {
        free(commande);
        return FALSE;
    }
    DWORD transferes = 0;
    BOOL reussie = DeviceIoControl(pilote, code, demande, taille_demande, commande->reponse, taille_reponse, NULL,
                                   &commande->attente);
    if (!reussie && GetLastError() == ERROR_IO_PENDING)
        reussie = GetOverlappedResultEx(pilote, &commande->attente, &transferes, DELAI_COMMANDE_MS, FALSE);
    DWORD erreur = GetLastError();
    if (!reussie && (erreur == WAIT_TIMEOUT || erreur == ERROR_IO_INCOMPLETE)) {
        // La commande est toujours en cours chez le pilote : sa mémoire est abandonnée plutôt que libérée
        CancelIoEx(pilote, &commande->attente);
        SetLastError(WAIT_TIMEOUT);
        return FALSE;
    }
    if (reussie && reponse)
        memcpy(reponse, commande->reponse, taille_reponse);
    CloseHandle(commande->attente.hEvent);
    free(commande);
    SetLastError(erreur);
    return reussie;
}

// Sans commande pendant le délai de garde du pilote (3 s par défaut), celui-ci retire tous ses écrans
static DWORD WINAPI boucle_signal_de_vie(LPVOID parametre)
{
    (void)parametre;
    while (!InterlockedCompareExchange(&arret_demande, 0, 0)) {
        commander(IOCTL_DRIVER_PING, NULL, 0, NULL, 0);
        Sleep(periode_signal_ms);
    }
    return 0;
}

static ResultatEcransVirtuels ouvrir_pilote(void)
{
    HDEVINFO liste = SetupDiGetClassDevsW(&SUVDA_INTERFACE_GUID, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (liste == INVALID_HANDLE_VALUE)
        return ECRANS_PILOTE_ABSENT;
    ResultatEcransVirtuels resultat = ECRANS_PILOTE_ABSENT;
    SP_DEVICE_INTERFACE_DATA interface_pilote = { .cbSize = sizeof interface_pilote };
    if (SetupDiEnumDeviceInterfaces(liste, NULL, &SUVDA_INTERFACE_GUID, 0, &interface_pilote)) {
        resultat = ECRANS_OUVERTURE_IMPOSSIBLE;
        DWORD taille = 0;
        SetupDiGetDeviceInterfaceDetailW(liste, &interface_pilote, NULL, 0, &taille, NULL);
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail = calloc(1, taille);
        if (detail) {
            detail->cbSize = sizeof *detail;
            if (SetupDiGetDeviceInterfaceDetailW(liste, &interface_pilote, detail, taille, NULL, NULL)) {
                HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                                       NULL);
                if (h != INVALID_HANDLE_VALUE) {
                    pilote = h;
                    resultat = ECRANS_OK;
                }
            }
            free(detail);
        }
    }
    SetupDiDestroyDeviceInfoList(liste);
    return resultat;
}

static void fermer_pilote(void)
{
    CloseHandle(pilote);
    pilote = INVALID_HANDLE_VALUE;
}

int est_ecran_virtuel(const WCHAR *nom)
{
    DISPLAY_DEVICEW peripherique = { .cb = sizeof peripherique };
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &peripherique, 0); i++) {
        if (wcscmp(peripherique.DeviceName, nom) == 0)
            return wcsstr(peripherique.DeviceString, L"SudoMaker") != NULL;
        peripherique.cb = sizeof peripherique;
    }
    return 0;
}

int compter_surfaces_virtuelles(void)
{
    int n = 0;
    DISPLAY_DEVICEW peripherique = { .cb = sizeof peripherique };
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &peripherique, 0); i++) {
        if ((peripherique.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) &&
            wcsstr(peripherique.DeviceString, L"SudoMaker"))
            n++;
        peripherique.cb = sizeof peripherique;
    }
    return n;
}

// Pour chaque écran ajouté, dans l'ordre des ajouts, donne le nom de la surface de bureau qu'il montre,
// ou une chaîne vide s'il n'étend pas encore le bureau. Renvoie le nombre d'écrans qui l'étendent.
// *duplication signale que deux écrans du poste montrent la même surface : aucun écran n'est alors compté.
static int relever_surfaces(WCHAR noms[][TAILLE_NOM_ECRAN], int *duplication)
{
    *duplication = 0;
    for (int k = 0; noms && k < nb_ajoutes; k++)
        noms[k][0] = 0;
    UINT32 nb_chemins = 0, nb_modes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &nb_chemins, &nb_modes) != ERROR_SUCCESS)
        return 0;
    DISPLAYCONFIG_PATH_INFO *chemins = calloc(nb_chemins, sizeof *chemins);
    DISPLAYCONFIG_MODE_INFO *modes = calloc(nb_modes, sizeof *modes);
    int prets = 0;
    if (chemins && modes &&
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &nb_chemins, chemins, &nb_modes, modes, NULL) == ERROR_SUCCESS) {
        // Deux écrans actifs qui montrent la même surface sont en duplication. Constaté : un écran virtuel qui
        // duplique un écran réel apparaît comme une cible de la carte graphique de celui-ci, sous un autre numéro.
        // La duplication se cherche donc parmi tous les écrans, sans essayer d'y reconnaître ceux du pilote.
        for (UINT32 i = 0; i < nb_chemins && !*duplication; i++) {
            const DISPLAYCONFIG_PATH_SOURCE_INFO *a = &chemins[i].sourceInfo;
            for (UINT32 j = 0; j < i && !*duplication; j++) {
                const DISPLAYCONFIG_PATH_SOURCE_INFO *b = &chemins[j].sourceInfo;
                *duplication = a->id == b->id && memcmp(&a->adapterId, &b->adapterId, sizeof(LUID)) == 0;
            }
        }
        for (int k = 0; k < nb_ajoutes && !*duplication; k++) {
            for (UINT32 i = 0; i < nb_chemins; i++) {
                if (chemins[i].targetInfo.id != ajoutes[k].cible ||
                    memcmp(&chemins[i].targetInfo.adapterId, &ajoutes[k].adaptateur, sizeof(LUID)) != 0)
                    continue;
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source = { 0 };
                source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                source.header.size = sizeof source;
                source.header.adapterId = chemins[i].sourceInfo.adapterId;
                source.header.id = chemins[i].sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS) {
                    if (noms)
                        wcscpy_s(noms[k], TAILLE_NOM_ECRAN, source.viewGdiDeviceName);
                    prets++;
                }
                break;
            }
        }
    }
    free(chemins);
    free(modes);
    return prets;
}

ResultatEcransVirtuels demarrer_ecrans_virtuels(void)
{
    if (pilote != INVALID_HANDLE_VALUE)
        return ECRANS_OK;
    if (compter_surfaces_virtuelles() > 0)
        return ECRANS_DEJA_UTILISES;
    ResultatEcransVirtuels resultat = ouvrir_pilote();
    if (resultat != ECRANS_OK)
        return resultat;

    VIRTUAL_DISPLAY_GET_PROTOCOL_VERSION_OUT version = { 0 };
    if (!commander(IOCTL_GET_PROTOCOL_VERSION, NULL, 0, &version, sizeof version) ||
        version.Version.Major != VDAProtocolVersion.Major) {
        fermer_pilote();
        return ECRANS_PILOTE_INCOMPATIBLE;
    }
    // Quatre signaux par délai de garde, pour qu'un signal en retard ne suffise pas à faire retirer les écrans
    VIRTUAL_DISPLAY_GET_WATCHDOG_OUT garde = { 0 };
    if (commander(IOCTL_GET_WATCHDOG, NULL, 0, &garde, sizeof garde) && garde.Timeout > 0)
        periode_signal_ms = garde.Timeout * 1000 / 4;

    nb_ajoutes = 0;
    relever_surfaces(NULL, &duplication_initiale);
    InterlockedExchange(&arret_demande, 0);
    fil_signal_de_vie = CreateThread(NULL, 0, boucle_signal_de_vie, NULL, 0, NULL);
    if (!fil_signal_de_vie) {
        fermer_pilote();
        return ECRANS_OUVERTURE_IMPOSSIBLE;
    }
    return ECRANS_OK;
}

// Le même identifiant d'un lancement à l'autre : Windows reconnaît l'écran et lui rend ses réglages
static GUID identifiant_d_ecran(int rang)
{
    GUID identifiant = { 0x50415254u + (unsigned long)rang, 0x4147, 0x4546, { 'E', 'N', 'E', 'T', 'R', 'E', 'S', 0 } };
    return identifiant;
}

int retrouver_ecrans_virtuels(int nombre, const DescriptionEcran *ecrans, WCHAR noms[][TAILLE_NOM_ECRAN])
{
    WCHAR trouves[MAX_ECRANS_VIRTUELS][TAILLE_NOM_ECRAN];
    DWORD largeurs[MAX_ECRANS_VIRTUELS], hauteurs[MAX_ECRANS_VIRTUELS];
    int nb_trouves = 0;
    DISPLAY_DEVICEW peripherique = { .cb = sizeof peripherique };
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &peripherique, 0); i++) {
        if ((peripherique.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) &&
            wcsstr(peripherique.DeviceString, L"SudoMaker")) {
            DEVMODEW mode = { .dmSize = sizeof mode };
            if (nb_trouves == MAX_ECRANS_VIRTUELS ||
                !EnumDisplaySettingsW(peripherique.DeviceName, ENUM_CURRENT_SETTINGS, &mode))
                return 0;
            wcscpy_s(trouves[nb_trouves], TAILLE_NOM_ECRAN, peripherique.DeviceName);
            largeurs[nb_trouves] = mode.dmPelsWidth;
            hauteurs[nb_trouves] = mode.dmPelsHeight;
            nb_trouves++;
        }
        peripherique.cb = sizeof peripherique;
    }
    if (nb_trouves != nombre)
        return 0;
    // Deux écrans de même résolution sont interchangeables : la disposition voulue leur sera appliquée ensuite
    int pris[MAX_ECRANS_VIRTUELS] = { 0 };
    for (int i = 0; i < nombre; i++) {
        int k = 0;
        while (k < nb_trouves && (pris[k] || largeurs[k] != ecrans[i].largeur || hauteurs[k] != ecrans[i].hauteur))
            k++;
        if (k == nb_trouves)
            return 0;
        pris[k] = 1;
        wcscpy_s(noms[i], TAILLE_NOM_ECRAN, trouves[k]);
    }
    return 1;
}

int retirer_ecrans_du_partage(DWORD delai_max_ms)
{
    int ouvert_ici = pilote == INVALID_HANDLE_VALUE;
    if (ouvert_ici && ouvrir_pilote() != ECRANS_OK)
        return 0;
    for (int rang = 0; rang < MAX_ECRANS_VIRTUELS; rang++) {
        VIRTUAL_DISPLAY_REMOVE_PARAMS demande = { identifiant_d_ecran(rang) };
        commander(IOCTL_REMOVE_VIRTUAL_DISPLAY, &demande, sizeof demande, NULL, 0);
    }
    ULONGLONG fin = GetTickCount64() + delai_max_ms;
    while (compter_surfaces_virtuelles() > 0 && GetTickCount64() < fin)
        Sleep(50);
    if (ouvert_ici)
        fermer_pilote();
    return compter_surfaces_virtuelles() == 0;
}

int ajouter_ecrans_virtuels(int nombre, const DescriptionEcran *ecrans, WCHAR noms[][TAILLE_NOM_ECRAN],
                            DWORD delai_max_ms)
{
    if (pilote == INVALID_HANDLE_VALUE || nombre < 1 || nb_ajoutes + nombre > MAX_ECRANS_VIRTUELS)
        return 0;
    for (int i = 0; i < nombre; i++) {
        VIRTUAL_DISPLAY_ADD_PARAMS demande = { 0 };
        demande.Width = ecrans[i].largeur;
        demande.Height = ecrans[i].hauteur;
        demande.RefreshRate = ecrans[i].frequence ? ecrans[i].frequence : FREQUENCE_PAR_DEFAUT;
        demande.MonitorGuid = identifiant_d_ecran(nb_ajoutes);
        sprintf_s(demande.DeviceName, sizeof demande.DeviceName, "Partage %d", nb_ajoutes + 1);
        sprintf_s(demande.SerialNumber, sizeof demande.SerialNumber, "PARTAGE%04d", nb_ajoutes + 1);
        VIRTUAL_DISPLAY_ADD_OUT reponse = { 0 };
        if (!commander(IOCTL_ADD_VIRTUAL_DISPLAY, &demande, sizeof demande, &reponse, sizeof reponse))
            break;
        ajoutes[nb_ajoutes].identifiant = demande.MonitorGuid;
        ajoutes[nb_ajoutes].adaptateur = reponse.AdapterLuid;
        ajoutes[nb_ajoutes].cible = reponse.TargetId;
        nb_ajoutes++;
    }

    // Windows peut mettre un nouvel écran en duplication d'un écran existant : on impose alors l'extension du bureau,
    // sauf si le poste avait déjà une duplication, voulue par l'utilisateur, que cette demande déferait
    ULONGLONG fin = GetTickCount64() + delai_max_ms;
    ULONGLONG derniere_extension = 0;
    int prets, duplication;
    while ((prets = relever_surfaces(noms, &duplication)) < nb_ajoutes && GetTickCount64() < fin) {
        if (duplication && !duplication_initiale && GetTickCount64() - derniere_extension > ECART_EXTENSIONS_MS) {
            SetDisplayConfig(0, NULL, 0, NULL, SDC_APPLY | SDC_TOPOLOGY_EXTEND);
            derniere_extension = GetTickCount64();
        }
        Sleep(50);
    }
    return prets;
}

static int frequence_disponible(const WCHAR *nom, uint32_t largeur, uint32_t hauteur, uint32_t frequence)
{
    DEVMODEW mode = { .dmSize = sizeof mode };
    for (DWORD i = 0; EnumDisplaySettingsExW(nom, i, &mode, 0); i++)
        if (mode.dmPelsWidth == largeur && mode.dmPelsHeight == hauteur && mode.dmDisplayFrequency == frequence)
            return 1;
    return 0;
}

LONG appliquer_disposition(int nombre, const WCHAR noms[][TAILLE_NOM_ECRAN], const DescriptionEcran *ecrans,
                           LONG *resultats)
{
    for (int i = 0; i < nombre; i++) {
        DEVMODEW mode = { .dmSize = sizeof mode };
        mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_POSITION;
        mode.dmPelsWidth = ecrans[i].largeur;
        mode.dmPelsHeight = ecrans[i].hauteur;
        mode.dmPosition.x = ecrans[i].x;
        mode.dmPosition.y = ecrans[i].y;
        // Constaté : une fréquence non proposée pour cette résolution fait refuser tout le mode. Elle n'a pas
        // d'importance pour un écran virtuel, on ne la demande donc que si elle existe.
        if (ecrans[i].frequence &&
            frequence_disponible(noms[i], ecrans[i].largeur, ecrans[i].hauteur, ecrans[i].frequence)) {
            mode.dmFields |= DM_DISPLAYFREQUENCY;
            mode.dmDisplayFrequency = ecrans[i].frequence;
        }
        resultats[i] = ChangeDisplaySettingsExW(noms[i], &mode, NULL, CDS_UPDATEREGISTRY | CDS_NORESET, NULL);
    }
    // Les changements préparés ci-dessus sont appliqués ensemble
    return ChangeDisplaySettingsExW(NULL, NULL, NULL, 0, NULL);
}

int mode_disponible(const WCHAR *nom, uint32_t largeur, uint32_t hauteur)
{
    DEVMODEW mode = { .dmSize = sizeof mode };
    for (DWORD i = 0; EnumDisplaySettingsExW(nom, i, &mode, 0); i++)
        if (mode.dmPelsWidth == largeur && mode.dmPelsHeight == hauteur)
            return 1;
    return 0;
}

int lister_resolutions(const WCHAR *nom, uint32_t resolutions[][2], int max)
{
    int n = 0;
    DEVMODEW mode = { .dmSize = sizeof mode };
    for (DWORD i = 0; n < max && EnumDisplaySettingsExW(nom, i, &mode, 0); i++) {
        int deja_vue = 0;
        for (int k = 0; k < n && !deja_vue; k++)
            deja_vue = resolutions[k][0] == mode.dmPelsWidth && resolutions[k][1] == mode.dmPelsHeight;
        if (!deja_vue) {
            resolutions[n][0] = mode.dmPelsWidth;
            resolutions[n][1] = mode.dmPelsHeight;
            n++;
        }
    }
    return n;
}

int arreter_ecrans_virtuels(DWORD delai_max_ms)
{
    if (pilote == INVALID_HANDLE_VALUE)
        return 1;
    // Dans l'ordre inverse de l'ajout : Windows retient une disposition par combinaison d'écrans branchés
    for (int i = nb_ajoutes - 1; i >= 0; i--) {
        VIRTUAL_DISPLAY_REMOVE_PARAMS demande = { ajoutes[i].identifiant };
        commander(IOCTL_REMOVE_VIRTUAL_DISPLAY, &demande, sizeof demande, NULL, 0);
    }
    nb_ajoutes = 0;

    ULONGLONG fin = GetTickCount64() + delai_max_ms;
    while (compter_surfaces_virtuelles() > 0 && GetTickCount64() < fin)
        Sleep(50);
    int tous_retires = compter_surfaces_virtuelles() == 0;

    InterlockedExchange(&arret_demande, 1);
    WaitForSingleObject(fil_signal_de_vie, 3000);
    CloseHandle(fil_signal_de_vie);
    fil_signal_de_vie = NULL;
    fermer_pilote();
    return tous_retires;
}
