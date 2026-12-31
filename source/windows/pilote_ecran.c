// État, relance et réactivation du pilote d'écran virtuel (pilote_ecran.h)
#include "pilote_ecran.h"

#include <initguid.h>
#include <cfgmgr32.h>
#include <devguid.h>
#include <devpkey.h>
#include <setupapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

// Cherché parmi les adaptateurs d'affichage, et non par son interface, absente quand le périphérique est en erreur.
// Renvoie la liste à détruire, info désignant le pilote, ou INVALID_HANDLE_VALUE s'il n'est pas installé.
static HDEVINFO chercher(SP_DEVINFO_DATA *info, WCHAR *description, DWORD octets)
{
    HDEVINFO liste = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, NULL, NULL, DIGCF_PRESENT);
    if (liste == INVALID_HANDLE_VALUE)
        return liste;
    *info = (SP_DEVINFO_DATA){ .cbSize = sizeof *info };
    for (DWORD k = 0; SetupDiEnumDeviceInfo(liste, k, info); k++)
        if (SetupDiGetDeviceRegistryPropertyW(liste, info, SPDRP_DEVICEDESC, NULL, (BYTE *)description, octets, NULL) &&
            wcsstr(description, L"SudoMaker"))
            return liste;
    SetupDiDestroyDeviceInfoList(liste);
    return INVALID_HANDLE_VALUE;
}

int lire_pilote_ecran(PiloteEcran *lu)
{
    *lu = (PiloteEcran){ 0 };
    SP_DEVINFO_DATA info;
    HDEVINFO liste = chercher(&info, lu->description, sizeof lu->description);
    if (liste == INVALID_HANDLE_VALUE)
        return 0;
    DEVPROPTYPE type;
    if (!SetupDiGetDevicePropertyW(liste, &info, &DEVPKEY_Device_DriverVersion, &type, (BYTE *)lu->version,
                                   sizeof lu->version, NULL, 0))
        wcscpy_s(lu->version, _countof(lu->version), L"version inconnue");
    lu->statut_lu = CM_Get_DevNode_Status(&lu->statut, &lu->probleme, info.DevInst, 0) == CR_SUCCESS;
    SetupDiDestroyDeviceInfoList(liste);
    return 1;
}

// CM_PROB_…, ou 0 si le pilote n'a pas de problème connu
static ULONG probleme_du_pilote(void)
{
    PiloteEcran lu;
    return lire_pilote_ecran(&lu) && lu.statut_lu && (lu.statut & DN_HAS_PROBLEM) ? lu.probleme : 0;
}

int pilote_ecran_en_panne(void)
{
    ULONG probleme = probleme_du_pilote();
    return probleme == CM_PROB_FAILED_POST_START || probleme == CM_PROB_FAILED_START;
}

int pilote_ecran_desactive(void)
{
    return probleme_du_pilote() == CM_PROB_DISABLED;
}

// changement : DICS_… ; portee : DICS_FLAG_…. Renvoie 0 si Windows refuse, avec l'erreur dans GetLastError.
static int changer_pilote(HDEVINFO liste, SP_DEVINFO_DATA *info, DWORD changement, DWORD portee)
{
    SP_PROPCHANGE_PARAMS demande = {
        .ClassInstallHeader = { .cbSize = sizeof(SP_CLASSINSTALL_HEADER), .InstallFunction = DIF_PROPERTYCHANGE },
        .StateChange = changement,
        .Scope = portee,
    };
    return SetupDiSetClassInstallParamsW(liste, info, &demande.ClassInstallHeader, sizeof demande) &&
           SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, liste, info);
}

static int attendre_en_service(PiloteEcran *lu, ULONGLONG fin)
{
    for (;;) {
        if (lire_pilote_ecran(lu) && lu->statut_lu && (lu->statut & DN_STARTED) && !(lu->statut & DN_HAS_PROBLEM))
            return 1;
        if (GetTickCount64() >= fin)
            return 0;
        Sleep(100);
    }
}

int activer_pilote_ecran(DWORD delai_max_ms)
{
    ULONGLONG debut = GetTickCount64();
    WCHAR description[256];
    SP_DEVINFO_DATA info;
    HDEVINFO liste = chercher(&info, description, sizeof description);
    if (liste == INVALID_HANDLE_VALUE) {
        printf("Pilote d'écran virtuel : réactivation impossible, il n'est pas installé\n");
        return 0;
    }
    // Il peut être désactivé pour tout Windows, ou seulement dans la configuration matérielle du moment
    int partout = changer_pilote(liste, &info, DICS_ENABLE, DICS_FLAG_GLOBAL);
    int ici = changer_pilote(liste, &info, DICS_ENABLE, DICS_FLAG_CONFIGSPECIFIC);
    DWORD erreur = GetLastError();
    SetupDiDestroyDeviceInfoList(liste);
    if (!partout && !ici) {
        printf("Pilote d'écran virtuel : réactivation refusée par Windows (erreur 0x%08lX)\n", erreur);
        return 0;
    }
    PiloteEcran lu = { 0 };
    if (!attendre_en_service(&lu, debut + delai_max_ms)) {
        printf("Pilote d'écran virtuel : toujours pas en service %llu ms après sa réactivation (problème %lu)\n",
               GetTickCount64() - debut, lu.probleme);
        return 0;
    }
    printf("Pilote d'écran virtuel réactivé en %llu ms\n", GetTickCount64() - debut);
    return 1;
}

int relancer_pilote_ecran(DWORD delai_max_ms)
{
    ULONGLONG debut = GetTickCount64();
    WCHAR description[256];
    SP_DEVINFO_DATA info;
    HDEVINFO liste = chercher(&info, description, sizeof description);
    if (liste == INVALID_HANDLE_VALUE) {
        printf("Pilote d'écran virtuel : relance impossible, il n'est pas installé\n");
        return 0;
    }
    int demandee = changer_pilote(liste, &info, DICS_PROPCHANGE, DICS_FLAG_CONFIGSPECIFIC);
    DWORD erreur = GetLastError();
    // Un programme qui tient encore le pilote oblige Windows à attendre son redémarrage
    SP_DEVINSTALL_PARAMS_W reglages = { .cbSize = sizeof reglages };
    int redemarrage = demandee && SetupDiGetDeviceInstallParamsW(liste, &info, &reglages) &&
                      (reglages.Flags & (DI_NEEDREBOOT | DI_NEEDRESTART));
    SetupDiDestroyDeviceInfoList(liste);
    if (!demandee) {
        printf("Pilote d'écran virtuel : relance refusée par Windows (erreur 0x%08lX)\n", erreur);
        return 0;
    }
    PiloteEcran lu = { 0 };
    int en_service = attendre_en_service(&lu, debut + delai_max_ms);
    if (en_service)
        printf("Pilote d'écran virtuel relancé en %llu ms\n", GetTickCount64() - debut);
    else
        printf("Pilote d'écran virtuel : toujours pas en service %llu ms après sa relance (problème %lu)%s\n",
               GetTickCount64() - debut, lu.probleme, redemarrage ? " ; Windows demande à redémarrer" : "");
    return en_service;
}
