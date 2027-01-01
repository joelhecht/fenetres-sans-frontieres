#include "service.h"

#include "cles_windows.h"
#include "icone_partage.h"
#include "notification_moderne.h"
#include "lancement_explorateur.h"
#include "mise_a_jour.h"
#include "nom_produit.h"
#include "poste.h"
#include "programmes_installes.h"
#include "rejoueur.h"
#include "textes.h"
#include "version_produit.h"

// Avant netfw.h, qui en dépend : WIN32_LEAN_AND_MEAN retire OLE de windows.h
#include <ole2.h>

#include <netfw.h>
#include <oleauto.h>
#include <sas.h>
#include <sddl.h>
#include <shlobj.h>
#include <userenv.h>
#include <wtsapi32.h>

#include <share.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

#define DELAI_ARRET_PARTAGE_MS 60000   // retrait des écrans virtuels compris
#define DELAI_ARRET_WINDOWS_MS 5000    // à l'arrêt de Windows, le retrait des écrans virtuels n'importe plus
#define RELANCE_MIN_MS 5000
#define RELANCE_MAX_MS 60000
#define DUREE_STABLE_MS 30000  // un partage qui a tenu au moins ce temps est relancé sans attente allongée

// Un rejoueur qui a vécu plus longtemps est relancé tout de suite. Sinon après une attente, doublée à chaque fois :
// une panne qui se répète ne doit pas lancer des processus sans fin.
#define VIE_SAINE_REJOUEUR_MS 60000
#define RELANCE_REJOUEUR_MIN_MS 1000

// Réservé au compte SYSTEM et aux administrateurs
#define DROITS_EVENEMENT L"D:P(A;;GA;;;SY)(A;;GA;;;BA)"

// --- Ctrl+Alt+Suppr simulé : SendSAS n'agit que si cette stratégie admet les services (bit 1)
#define CLE_STRATEGIES L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System"
#define VALEUR_SAS L"SoftwareSASGeneration"
#define SAS_DES_SERVICES 1u

// La valeur d'avant l'installation, ou « absente », notée dans le dossier de la machine
static void chemin_strategie_notee(const Rangement *rangement, WCHAR chemin[MAX_PATH])
{
    swprintf(chemin, MAX_PATH, L"%ls\\strategie_sas.txt", rangement->dossier);
}

// La valeur d'avant n'est notée qu'une fois : une réinstallation ne la remplace pas par la sienne
static int admettre_sas_des_services(const Rangement *rangement)
{
    DWORD valeur = 0, taille = sizeof valeur;
    int presente = RegGetValueW(HKEY_LOCAL_MACHINE, CLE_STRATEGIES, VALEUR_SAS, RRF_RT_REG_DWORD, NULL, &valeur,
                                &taille) == ERROR_SUCCESS;
    if (presente && (valeur & SAS_DES_SERVICES))
        return 1;
    WCHAR chemin[MAX_PATH];
    chemin_strategie_notee(rangement, chemin);
    if (GetFileAttributesW(chemin) == INVALID_FILE_ATTRIBUTES) {
        FILE *fichier = NULL;
        if (_wfopen_s(&fichier, chemin, L"w") || !fichier)
            return 0;
        if (presente)
            fprintf(fichier, "%lu\n", valeur);
        else
            fprintf(fichier, "absente\n");
        fclose(fichier);
    }
    DWORD nouvelle = (presente ? valeur : 0) | SAS_DES_SERVICES;
    return RegSetKeyValueW(HKEY_LOCAL_MACHINE, CLE_STRATEGIES, VALEUR_SAS, REG_DWORD, &nouvelle, sizeof nouvelle) ==
           ERROR_SUCCESS;
}

// Remet la valeur notée à l'installation. Renvoie 1 s'il n'y avait rien à remettre.
static int remettre_strategie_sas(const Rangement *rangement)
{
    WCHAR chemin[MAX_PATH];
    chemin_strategie_notee(rangement, chemin);
    FILE *fichier = NULL;
    if (_wfopen_s(&fichier, chemin, L"r") || !fichier)
        return 1;
    char ligne[32] = "";
    int lue = fgets(ligne, sizeof ligne, fichier) != NULL;
    fclose(fichier);
    LSTATUS resultat;
    if (lue && strncmp(ligne, "absente", 7) == 0) {
        resultat = RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, CLE_STRATEGIES, VALEUR_SAS);
        if (resultat == ERROR_FILE_NOT_FOUND)
            resultat = ERROR_SUCCESS;
    } else {
        char *fin = NULL;
        DWORD valeur = strtoul(ligne, &fin, 10);
        resultat = lue && fin != ligne ? RegSetKeyValueW(HKEY_LOCAL_MACHINE, CLE_STRATEGIES, VALEUR_SAS, REG_DWORD,
                                                         &valeur, sizeof valeur)
                                       : ERROR_INVALID_DATA;
    }
    if (resultat != ERROR_SUCCESS)
        return 0;
    DeleteFileW(chemin);
    return 1;
}

static int commander_le_service(DWORD commande)
{
    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE service = gestionnaire ? OpenServiceW(gestionnaire, NOM_SERVICE, SERVICE_USER_DEFINED_CONTROL) : NULL;
    SERVICE_STATUS etat;
    int recue = service && ControlService(service, commande, &etat);
    DWORD erreur = GetLastError();
    if (service)
        CloseServiceHandle(service);
    if (gestionnaire)
        CloseServiceHandle(gestionnaire);
    SetLastError(erreur);
    return recue;
}

void demander_ctrl_alt_suppr(void)
{
    if (!commander_le_service(COMMANDE_CTRL_ALT_SUPPR))
        printf("Ctrl+Alt+Suppr non demandé au service (erreur %lu)\n", GetLastError());
}

int demander_mise_a_jour(const WCHAR *paquet)
{
    (void)paquet;
    if (!commander_le_service(COMMANDE_METTRE_A_JOUR)) {
        printf("Mise à jour : installation non demandée au service (erreur %lu)\n", GetLastError());
        return 0;
    }
    printf("Mise à jour : installation demandée au service\n");
    return 1;
}

static void supprimer_arborescence(const WCHAR *dossier)
{
    WCHAR motif[MAX_PATH];
    swprintf(motif, MAX_PATH, L"%ls\\*", dossier);
    WIN32_FIND_DATAW trouve;
    HANDLE recherche = FindFirstFileW(motif, &trouve);
    if (recherche != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(trouve.cFileName, L".") == 0 || wcscmp(trouve.cFileName, L"..") == 0)
                continue;
            WCHAR chemin[MAX_PATH];
            swprintf(chemin, MAX_PATH, L"%ls\\%ls", dossier, trouve.cFileName);
            // Un lien vers un dossier est retiré sans être suivi
            if ((trouve.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                !(trouve.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                supprimer_arborescence(chemin);
            else if (trouve.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                RemoveDirectoryW(chemin);
            else
                DeleteFileW(chemin);
        } while (FindNextFileW(recherche, &trouve));
        FindClose(recherche);
    }
    RemoveDirectoryW(dossier);
}

// --- Pare-feu : un processus SYSTEM ne peut pas faire poser à l'utilisateur la question d'autorisation de Windows,
// il serait bloqué sans bruit. La règle laisse entrer ce programme seul, depuis le sous-réseau local seulement, sur
// tous ses ports : la liaison en TCP et les annonces des postes en UDP (decouverte.h), quel que soit le port réglé.

#define NOM_REGLE_PARE_FEU NOM_AFFICHE L" (service)"
#define ANCIEN_NOM_REGLE_PARE_FEU ANCIEN_NOM_AFFICHE L" (service)"

static void retirer_regles_pare_feu(INetFwRules *regles, BSTR nom)
{
    for (int k = 0; k < 16; k++) {
        INetFwRule *regle = NULL;
        if (FAILED(regles->lpVtbl->Item(regles, nom, &regle)))
            return;
        regle->lpVtbl->Release(regle);
        if (FAILED(regles->lpVtbl->Remove(regles, nom)))
            return;
    }
}

static HRESULT ajouter_regle_pare_feu(INetFwRules *regles, BSTR nom, const WCHAR *programme)
{
    INetFwRule *regle = NULL;
    HRESULT r = CoCreateInstance(&CLSID_NetFwRule, NULL, CLSCTX_INPROC_SERVER, &IID_INetFwRule, (void **)&regle);
    if (FAILED(r))
        return r;
    BSTR application = SysAllocString(programme);
    BSTR distantes = SysAllocString(L"LocalSubnet"), groupe = SysAllocString(NOM_AFFICHE);
    BSTR description = SysAllocString(L"Connexion entre les ordinateurs du réseau local");
    r = regle->lpVtbl->put_Name(regle, nom);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_Description(regle, description);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_Grouping(regle, groupe);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_ApplicationName(regle, application);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_RemoteAddresses(regle, distantes);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_Direction(regle, NET_FW_RULE_DIR_IN);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_Action(regle, NET_FW_ACTION_ALLOW);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_Profiles(regle, NET_FW_PROFILE2_ALL);
    if (SUCCEEDED(r))
        r = regle->lpVtbl->put_Enabled(regle, VARIANT_TRUE);
    if (SUCCEEDED(r))
        r = regles->lpVtbl->Add(regles, regle);
    SysFreeString(application), SysFreeString(distantes), SysFreeString(groupe);
    SysFreeString(description);
    regle->lpVtbl->Release(regle);
    return r;
}

// Remplace la règle du service par une règle pour ce programme ; sans programme, la retire seulement
static HRESULT regler_pare_feu(const WCHAR *programme)
{
    HRESULT initialise = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INetFwPolicy2 *politique = NULL;
    INetFwRules *regles = NULL;
    HRESULT r = CoCreateInstance(&CLSID_NetFwPolicy2, NULL, CLSCTX_INPROC_SERVER, &IID_INetFwPolicy2,
                                 (void **)&politique);
    if (SUCCEEDED(r))
        r = politique->lpVtbl->get_Rules(politique, &regles);
    if (SUCCEEDED(r)) {
        BSTR nom = SysAllocString(NOM_REGLE_PARE_FEU), ancien = SysAllocString(ANCIEN_NOM_REGLE_PARE_FEU);
        retirer_regles_pare_feu(regles, nom);
        retirer_regles_pare_feu(regles, ancien);
        if (programme)
            r = ajouter_regle_pare_feu(regles, nom, programme);
        SysFreeString(nom), SysFreeString(ancien);
    }
    if (regles)
        regles->lpVtbl->Release(regles);
    if (politique)
        politique->lpVtbl->Release(politique);
    if (SUCCEEDED(initialise))
        CoUninitialize();
    return r;
}

// --- Icône de la zone de notification (icone_partage.h) : un programme à part, lancé à l'ouverture de chaque session
// par la clé Run de la machine, au niveau ordinaire

#define CLE_DEMARRAGE L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"

// Inscrit l'icône au démarrage des sessions ; sans programme, la désinscrit
static int inscrire_icone(const WCHAR *icone)
{
    HKEY cle;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, CLE_DEMARRAGE, 0, KEY_SET_VALUE, &cle) != ERROR_SUCCESS)
        return 0;
    LSTATUS r;
    if (icone) {
        WCHAR valeur[MAX_PATH + 2];
        swprintf(valeur, _countof(valeur), L"\"%ls\"", icone);
        r = RegSetValueExW(cle, VALEUR_DEMARRAGE_ICONE, 0, REG_SZ, (const BYTE *)valeur,
                           (DWORD)((wcslen(valeur) + 1) * sizeof(WCHAR)));
    } else {
        r = RegDeleteValueW(cle, VALEUR_DEMARRAGE_ICONE);
        if (r == ERROR_FILE_NOT_FOUND)
            r = ERROR_SUCCESS;
    }
    RegCloseKey(cle);
    return r == ERROR_SUCCESS;
}

// Identité sous laquelle l'icône montre ses notifications (notification_moderne.h), et son image. Chaque utilisateur a la
// sienne : sont retirées celles des sessions ouvertes, les seules accessibles.
static void retirer_identites_notifications(void)
{
    WCHAR utilisateur[128], cle[256], image[MAX_PATH];
    for (DWORD i = 0; RegEnumKeyW(HKEY_USERS, i, utilisateur, _countof(utilisateur)) == ERROR_SUCCESS; i++) {
        DWORD taille = sizeof image;
        swprintf(cle, _countof(cle), L"%ls\\" CLE_NOTIFICATIONS, utilisateur);
        if (RegGetValueW(HKEY_USERS, cle, L"IconUri", RRF_RT_REG_SZ, NULL, image, &taille) == ERROR_SUCCESS) {
            DeleteFileW(image);
            WCHAR *barre = wcsrchr(image, L'\\');
            // Le dossier ne part que s'il est vide
            if (barre) {
                *barre = 0;
                RemoveDirectoryW(image);
            }
        }
        RegDeleteTreeW(HKEY_USERS, cle);
        // La langue choisie par cet utilisateur
        swprintf(cle, _countof(cle), L"%ls\\" CLE_LANGUE, utilisateur);
        RegDeleteTreeW(HKEY_USERS, cle);
    }
}

// --- Installation

int installer_service(const char *adresse, CoteAutre cote, uint16_t port)
{
    Rangement rangement;
    EtatRangement etat = rangement_machine(&rangement) ? preparer_rangement(&rangement) : RANGEMENT_ECHEC;
    if (etat != RANGEMENT_PRET) {
        printf(etat == RANGEMENT_DOUTEUX
                   ? "Le dossier %ls est modifiable par d'autres comptes que SYSTEM et les administrateurs : le "
                     "supprimer, puis relancer\n"
                   : "Dossier %ls impossible à créer ou à examiner : lancer en administrateur\n",
               rangement.dossier);
        return 1;
    }
    // Les réglages en place sont repris : une mise à jour du programme ne perd ni le côté ni le port (s'ils ne sont pas donnés), ni les
    // postes déjà joints, ni les candidats
    static Reglages reglages;
    int ligne;
    if (!charger_reglages(&rangement, &reglages, &ligne))
        memset(&reglages, 0, sizeof reglages);
    if (cote != COTE_NON_PRECISE) {
        regler_placement(&reglages, &(ReglagePlacement){ cote, ALIGNE_DEBUT, (uint64_t)time(NULL) });
    }
    if (port)
        reglages.port = port;
    if (reglages.port == PORT_PARTAGE)
        reglages.port = 0;
    if (adresse[0]) {
        if (strlen(adresse) >= sizeof reglages.adresse || !adresse_valide(adresse, strlen(adresse))) {
            printf("Adresse de l'autre poste invalide : %s\n", adresse);
            return 2;
        }
        strcpy_s(reglages.adresse, sizeof reglages.adresse, adresse);
    }

    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!gestionnaire) {
        printf("Gestionnaire de services inaccessible (erreur %lu) : lancer en administrateur\n", GetLastError());
        return 1;
    }
    int reussi = 0;
    SC_HANDLE service = OpenServiceW(gestionnaire, NOM_SERVICE, SERVICE_ALL_ACCESS);
    WCHAR source[MAX_PATH], dossier[MAX_PATH], programme[MAX_PATH], commande[MAX_PATH + 16];
    WCHAR source_icone[MAX_PATH] = L"", icone[MAX_PATH] = L"";
    int avec_icone = 0;
    if (service && !arreter_service_installe(service)) {
        printf("Le service déjà installé ne s'arrête pas\n");
        goto fin;
    }
    if (!enregistrer_reglages(&rangement, &reglages)) {
        printf("Écriture des réglages impossible : %ls\\reglages.txt\n", rangement.dossier);
        goto fin;
    }
    printf("Réglages enregistrés dans %ls\\reglages.txt : autre poste %s, côté %s, port %u\n", rangement.dossier,
           reglages.adresse[0] ? reglages.adresse : "sans adresse réglée",
           reglages.cote == COTE_NON_PRECISE ? "non précisé" : mot_cote(reglages.cote),
           (unsigned)port_reglages(&reglages));

    if (!GetModuleFileNameW(NULL, source, MAX_PATH) || !programme_installe(dossier, programme) ||
        (!CreateDirectoryW(dossier, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)) {
        printf("Dossier du programme impossible à créer\n");
        goto fin;
    }
    if (_wcsicmp(source, programme) != 0 && !copier_avec_patience(source, programme)) {
        printf("Copie du programme impossible vers %ls (erreur %lu)\n", programme, GetLastError());
        goto fin;
    }
    printf("Programme copié dans %ls\n", programme);
    // L'icône est construite à côté de ce programme
    const WCHAR *separateur = wcsrchr(source, L'\\');
    avec_icone = separateur &&
                 swprintf(source_icone, MAX_PATH, L"%.*ls%ls", (int)(separateur - source + 1), source,
                          NOM_PROGRAMME_ICONE) > 0 &&
                 GetFileAttributesW(source_icone) != INVALID_FILE_ATTRIBUTES && chemin_icone(dossier, icone);
    if (!avec_icone) {
        printf("Attention : %ls absent à côté de ce programme : pas d'icône dans la zone de notification\n",
               NOM_PROGRAMME_ICONE);
    } else {
        fermer_icone();
        arreter_exemplaires(icone);
        retirer_programmes_ecartes(dossier, 1);
        if (_wcsicmp(source_icone, icone) != 0 && !copier_avec_patience(source_icone, icone)) {
            printf("Copie de l'icône impossible vers %ls (erreur %lu)\n", icone, GetLastError());
            goto fin;
        }
        printf("Icône copiée dans %ls\n", icone);
    }
    HRESULT pare_feu = regler_pare_feu(programme);
    if (FAILED(pare_feu)) {
        printf("Règle du pare-feu impossible à créer (erreur 0x%08lx)\n", (unsigned long)pare_feu);
        goto fin;
    }
    printf("Pare-feu : ce programme admis depuis le sous-réseau local, en TCP et en UDP\n");
    if (admettre_sas_des_services(&rangement))
        printf("Ctrl+Alt+Suppr simulé par les services admis (stratégie %ls)\n", VALEUR_SAS);
    else
        printf("Attention : stratégie %ls impossible à régler (erreur %lu) : Ctrl+Alt+Fin sera sans effet\n",
               VALEUR_SAS, GetLastError());
    swprintf(commande, sizeof commande / sizeof commande[0], L"\"%ls\" --service", programme);
    if (service) {
        if (!ChangeServiceConfigW(service, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                                  commande, NULL, NULL, NULL, NULL, NULL, NOM_AFFICHE)) {
            printf("Mise à jour du service impossible (erreur %lu)\n", GetLastError());
            goto fin;
        }
        printf("Service mis à jour\n");
    } else {
        service = CreateServiceW(gestionnaire, NOM_SERVICE, NOM_AFFICHE, SERVICE_ALL_ACCESS,
                                 SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, commande, NULL,
                                 NULL, NULL, NULL, NULL);
        if (!service) {
            printf("Création du service impossible (erreur %lu)\n", GetLastError());
            goto fin;
        }
        printf("Service créé : %ls\n", NOM_SERVICE);
    }
    SERVICE_DESCRIPTIONW description = {
        L"Partage des fenêtres, de la souris, du clavier et du presse-papiers entre ordinateurs, avec glisser-déposer"};
    ChangeServiceConfig2W(service, SERVICE_CONFIG_DESCRIPTION, &description);
    // Le service lui-même relance le partage ; Windows relance le service s'il plante
    SC_ACTION actions[3] = {{SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 60000}};
    SERVICE_FAILURE_ACTIONSW echecs = {24 * 3600, NULL, NULL, 3, actions};
    ChangeServiceConfig2W(service, SERVICE_CONFIG_FAILURE_ACTIONS, &echecs);

    PostesAppaires appaires;
    if (!charger_postes_appaires(&rangement, &appaires, &ligne) || appaires.nombre == 0)
        printf("Aucun poste appairé : installer aussi le partage sur l'autre poste, le choisir dans « Postes et "
               "réglages » (menu de l'icône),\npuis confirmer sur les deux postes que le code affiché est le même\n");
    if (!StartServiceW(service, 0, NULL) || !attendre_service_demarre(service)) {
        printf("Le service ne démarre pas (erreur %lu) : voir le journal des événements de Windows\n", GetLastError());
        goto fin;
    }
    printf("Service démarré ; journaux dans %ls\\journaux\n", rangement.dossier);
    if (avec_icone) {
        if (!inscrire_icone(icone)) {
            printf("Inscription de l'icône au démarrage des sessions impossible\n");
            goto fin;
        }
        HRESULT lancee = lancer_par_l_explorateur(icone, NULL);
        if (SUCCEEDED(lancee))
            printf("Icône inscrite au démarrage des sessions, et lancée\n");
        else
            printf("Icône inscrite au démarrage des sessions ; explorateur injoignable (erreur 0x%08lx) : elle "
                   "apparaîtra à la prochaine ouverture de session\n",
                   (unsigned long)lancee);
    }
    reussi = 1;
fin:
    if (service)
        CloseServiceHandle(service);
    CloseServiceHandle(gestionnaire);
    return reussi ? 0 : 1;
}

int desinstaller_service(int tout_effacer)
{
    SC_HANDLE gestionnaire = OpenSCManagerW(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!gestionnaire) {
        printf("Gestionnaire de services inaccessible (erreur %lu) : lancer en administrateur\n", GetLastError());
        return 1;
    }
    int reussi = 1;
    SC_HANDLE service = OpenServiceW(gestionnaire, NOM_SERVICE, SERVICE_ALL_ACCESS);
    if (!service) {
        printf("Service non installé\n");
    } else {
        if (!arreter_service_installe(service))
            printf("Le service ne s'arrête pas : il sera retiré au prochain démarrage de Windows\n");
        if (DeleteService(service))
            printf("Service retiré\n");
        else
            printf("Retrait du service impossible (erreur %lu)\n", GetLastError()), reussi = 0;
        CloseServiceHandle(service);
    }
    CloseServiceHandle(gestionnaire);

    fermer_icone();
    retirer_identites_notifications();
    if (inscrire_icone(NULL))
        printf("Icône retirée du démarrage des sessions\n");
    else
        printf("Retrait de l'icône du démarrage des sessions impossible\n"), reussi = 0;

    WCHAR source[MAX_PATH], dossier[MAX_PATH], programme[MAX_PATH], icone[MAX_PATH];
    if (GetModuleFileNameW(NULL, source, MAX_PATH) && programme_installe(dossier, programme) &&
        chemin_icone(dossier, icone) && GetFileAttributesW(programme) != INVALID_FILE_ATTRIBUTES) {
        retirer_programmes_ecartes(dossier, 1);
        // Icône ouverte par un autre utilisateur, ou retrait lancé d'une session sans bureau
        arreter_exemplaires(icone);
        if (_wcsicmp(source, programme) == 0) {
            // Ce programme est celui qu'il faut retirer : Windows le fera au prochain démarrage
            MoveFileExW(icone, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            MoveFileExW(programme, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            MoveFileExW(dossier, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
            printf("Programme retiré au prochain démarrage de Windows : %ls\n", programme);
        } else if (supprimer_avec_patience(icone) && supprimer_avec_patience(programme) && RemoveDirectoryW(dossier)) {
            printf("Programme retiré : %ls\n", dossier);
        } else {
            printf("Retrait du programme impossible : %ls\n", dossier);
            reussi = 0;
        }
    }

    HRESULT pare_feu = regler_pare_feu(NULL);
    if (SUCCEEDED(pare_feu))
        printf("Règle du pare-feu retirée\n");
    else
        printf("Retrait de la règle du pare-feu impossible (erreur 0x%08lx)\n", (unsigned long)pare_feu), reussi = 0;

    Rangement rangement;
    if (rangement_machine(&rangement)) {
        if (remettre_strategie_sas(&rangement))
            printf("Stratégie %ls remise comme avant l'installation\n", VALEUR_SAS);
        else
            printf("Stratégie %ls impossible à remettre comme avant l'installation\n", VALEUR_SAS), reussi = 0;
        if (tout_effacer) {
            supprimer_arborescence(rangement.dossier);
            printf("Identité, postes appairés, réglages et journaux effacés : %ls\n", rangement.dossier);
        } else {
            printf("Identité, postes appairés, réglages et journaux gardés dans %ls (--tout-effacer pour les retirer)\n",
                   rangement.dossier);
        }
    }
    return reussi ? 0 : 1;
}

int regler_port_service(uint16_t port)
{
    Rangement rangement;
    Reglages reglages;
    int ligne;
    if (!rangement_machine(&rangement) || preparer_rangement(&rangement) != RANGEMENT_PRET) {
        printf("Dossier des réglages inaccessible : lancer en administrateur\n");
        return 1;
    }
    if (!charger_reglages(&rangement, &reglages, &ligne)) {
        printf("Réglages illisibles ou mal formés (ligne %d) : %ls\\reglages.txt\n", ligne, rangement.dossier);
        return 1;
    }
    reglages.port = port == PORT_PARTAGE ? 0 : port;
    reglages.port_choisi = 0;
    if (!enregistrer_reglages(&rangement, &reglages)) {
        printf("Écriture des réglages impossible : %ls\\reglages.txt\n", rangement.dossier);
        return 1;
    }
    printf("Port %u enregistré dans %ls\\reglages.txt\n", (unsigned)port, rangement.dossier);

    WCHAR dossier[MAX_PATH], programme[MAX_PATH];
    if (!programme_installe(dossier, programme) || GetFileAttributesW(programme) == INVALID_FILE_ATTRIBUTES) {
        printf("Service non installé : le port comptera à son installation\n");
        return 0;
    }
    // La règle du pare-feu admet ce programme sur tous ses ports : elle n'a pas à changer.
    // Le partage a lu les réglages à son lancement : relancé, il écoute sur le nouveau port
    if (!commander_le_service(COMMANDE_RELANCER_PARTAGE)) {
        printf("Relance du partage impossible (erreur %lu) : le port comptera au prochain lancement du service\n",
               GetLastError());
        return 1;
    }
    printf("Relance du partage demandée au service\n");
    return 0;
}

// --- Le service

static Rangement rangement;
static SRWLOCK verrou_journal = SRWLOCK_INIT;
static SERVICE_STATUS_HANDLE poignee_etat;
static SERVICE_STATUS etat_service = {SERVICE_WIN32_OWN_PROCESS};
static HANDLE reveil;        // signalé à chaque commande du gestionnaire de services
static HANDLE arret_partage; // demande au partage lancé de s'arrêter
// Pendant la pause, le partage passe en mode essai et le confirme (poste.h)
static HANDLE mode_essai, essai_pret, suspension;
// Le partage lancé y est rattaché : il meurt avec le service. Un objet neuf par lancement, car un objet refuse un
// processus d'une autre session que celle de son premier processus.
static HANDLE travail = NULL;
// Le rejoueur (rejoueur.h) vit avec le partage, dans le même objet de travail
static HANDLE rejoueur = NULL;
static HANDLE rejoueur_fige;  // signalé par le partage
static DWORD session_du_rejoueur, attente_rejoueur_ms = 0;
static ULONGLONG rejoueur_lance_a = 0, prochain_rejoueur = 0;
static WCHAR programme[MAX_PATH];

enum {
    DEMANDE_ARRET = 1,
    DEMANDE_ARRET_WINDOWS = 2,
    DEMANDE_PAUSE = 4,
    DEMANDE_REPRISE = 8,
    DEMANDE_RELANCE = 16,
    DEMANDE_RELANCE_POSTES = 32,
    DEMANDE_MISE_A_JOUR = 64,
    DEMANDE_SUSPENSION = 128,
};
static volatile LONG demandes = 0;

// Une ligne horodatée dans journaux\service_AAAA-MM-JJ.log, ouvert à chaque ligne : le fichier suit la date
static void noter(const char *format, ...)
{
    char date[TAILLE_DATE];
    date_du_jour(date);
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\journaux\\service_%hs.log", rangement.dossier, date);
    AcquireSRWLockExclusive(&verrou_journal);
    // Ouvert en partage : il reste lisible, et une lecture en cours ne fait pas perdre la ligne
    FILE *journal = _wfsopen(chemin, L"a", _SH_DENYNO);
    if (journal) {
        SYSTEMTIME heure;
        GetLocalTime(&heure);
        fprintf(journal, "%02u:%02u:%02u ", heure.wHour, heure.wMinute, heure.wSecond);
        va_list arguments;
        va_start(arguments, format);
        vfprintf(journal, format, arguments);
        va_end(arguments);
        fputc('\n', journal);
        fclose(journal);
    }
    ReleaseSRWLockExclusive(&verrou_journal);
}

// Pour ce qui empêche le service de démarrer, quand son dossier ne peut pas recevoir le journal
static void signaler_a_windows(const WCHAR *message)
{
    HANDLE source = RegisterEventSourceW(NULL, NOM_SERVICE);
    if (!source)
        return;
    ReportEventW(source, EVENTLOG_ERROR_TYPE, 0, 1, NULL, 1, 0, &message, NULL);
    DeregisterEventSource(source);
}

static void annoncer(DWORD etat, DWORD attente_ms)
{
    static DWORD etape = 1;
    etat_service.dwCurrentState = etat;
    etat_service.dwWaitHint = attente_ms;
    int en_cours = etat == SERVICE_START_PENDING || etat == SERVICE_STOP_PENDING || etat == SERVICE_PAUSE_PENDING ||
                   etat == SERVICE_CONTINUE_PENDING;
    etat_service.dwCheckPoint = en_cours ? etape++ : 0;
    etat_service.dwControlsAccepted =
        etat == SERVICE_START_PENDING || etat == SERVICE_STOP_PENDING
            ? 0
            : SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_PAUSE_CONTINUE |
                  SERVICE_ACCEPT_SESSIONCHANGE;
    SetServiceStatus(poignee_etat, &etat_service);
}

static DWORD WINAPI recevoir_commande(DWORD commande, DWORD type, LPVOID donnees, LPVOID contexte)
{
    (void)contexte;
    switch (commande) {
    case SERVICE_CONTROL_STOP:
        InterlockedOr(&demandes, DEMANDE_ARRET);
        break;
    case SERVICE_CONTROL_SHUTDOWN:
        InterlockedOr(&demandes, DEMANDE_ARRET | DEMANDE_ARRET_WINDOWS);
        break;
    case SERVICE_CONTROL_PAUSE:
        InterlockedOr(&demandes, DEMANDE_PAUSE);
        break;
    case COMMANDE_SUSPENDRE_PARTAGE:
        InterlockedOr(&demandes, DEMANDE_SUSPENSION);
        break;
    case SERVICE_CONTROL_CONTINUE:
        InterlockedOr(&demandes, DEMANDE_REPRISE);
        break;
    case SERVICE_CONTROL_SESSIONCHANGE: {
        DWORD session = ((WTSSESSION_NOTIFICATION *)donnees)->dwSessionId;
        if (type != WTS_CONSOLE_CONNECT && type != WTS_SESSION_LOGON)
            return NO_ERROR;
        noter("%s, session %lu", type == WTS_CONSOLE_CONNECT ? "Console rattachée" : "Ouverture de session", session);
        InterlockedOr(&demandes, DEMANDE_RELANCE);
        break;
    }
    case COMMANDE_RELANCER_PARTAGE:
        noter("Réglages ou postes modifiés : relance du partage demandée");
        InterlockedOr(&demandes, DEMANDE_RELANCE_POSTES);
        break;
    case COMMANDE_CTRL_ALT_SUPPR:
        // Le gestionnaire de services ne transmet cette commande qu'à un compte qui a le droit de l'envoyer
        // (administrateurs, SYSTEM)
        noter("Ctrl+Alt+Suppr demandé au service");
        SendSAS(FALSE);
        return NO_ERROR;
    case COMMANDE_METTRE_A_JOUR:
        noter("Mise à jour demandée au service");
        InterlockedOr(&demandes, DEMANDE_MISE_A_JOUR);
        break;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    default:
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
    SetEvent(reveil);
    return NO_ERROR;
}

// Lu par l'icône : le partage arrêté ne peut rien lui dire
static int dossier_douteux;

static void ecrire_dossier_douteux(DWORD douteux)
{
    dossier_douteux = (int)douteux;
    RegSetKeyValueW(HKEY_LOCAL_MACHINE, CLE_DU_SERVICE, VALEUR_DOSSIER_DOUTEUX, REG_DWORD, &douteux, sizeof douteux);
}

static void publier_dossier_douteux(int douteux)
{
    if (dossier_douteux == douteux)
        return;
    ecrire_dossier_douteux(douteux);
    noter(douteux ? "Le dossier du partage est modifiable par d'autres comptes que SYSTEM et les administrateurs : le partage "
                    "refuse de démarrer"
                  : "Le dossier du partage est de nouveau réservé");
}

// Jeton de l'utilisateur connecté à la session, dans sa version élevée si l'UAC l'a filtré. Renvoie NULL si personne
// n'est connecté (écran d'ouverture de session).
static HANDLE jeton_utilisateur(DWORD session)
{
    HANDLE jeton = NULL;
    if (!WTSQueryUserToken(session, &jeton))
        return NULL;
    TOKEN_ELEVATION_TYPE elevation;
    DWORD taille;
    if (GetTokenInformation(jeton, TokenElevationType, &elevation, sizeof elevation, &taille) &&
        elevation == TokenElevationTypeLimited) {
        // Appelé avec le privilège du système, le jeton lié est un jeton principal, utilisable pour lancer
        TOKEN_LINKED_TOKEN lie;
        if (GetTokenInformation(jeton, TokenLinkedToken, &lie, sizeof lie, &taille)) {
            CloseHandle(jeton);
            return lie.LinkedToken;
        }
        noter("Version élevée du compte de l'utilisateur introuvable (erreur %lu)", GetLastError());
    }
    return jeton;
}

// Le rejoueur, avec le compte SYSTEM, dans la session du partage. Sans lui, le partage marche, mais les gestes de
// l'autre poste n'atteignent pas le bureau sécurisé.
static void lancer_rejoueur(DWORD session)
{
    session_du_rejoueur = session;
    rejoueur_lance_a = GetTickCount64();
    ResetEvent(rejoueur_fige);
    static WCHAR bureau[] = L"winsta0\\default";
    WCHAR ligne[MAX_PATH + 32];
    swprintf(ligne, sizeof ligne / sizeof ligne[0], L"\"%ls\" --rejoueur", programme);
    STARTUPINFOW demarrage = {sizeof demarrage};
    demarrage.lpDesktop = bureau;
    PROCESS_INFORMATION processus = {0};
    HANDLE jeton = jeton_systeme(session);
    int lance = jeton && CreateProcessAsUserW(jeton, programme, ligne, NULL, NULL, FALSE,
                                              CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &demarrage,
                                              &processus);
    DWORD erreur = GetLastError();
    if (jeton)
        CloseHandle(jeton);
    if (!lance) {
        noter("Lancement du rejoueur impossible dans la session %lu (erreur %lu)", session, erreur);
        return;
    }
    if (!travail || !AssignProcessToJobObject(travail, processus.hProcess))
        noter("Rattachement du rejoueur au service impossible (erreur %lu)", GetLastError());
    ResumeThread(processus.hThread);
    CloseHandle(processus.hThread);
    rejoueur = processus.hProcess;
    noter("Rejoueur lancé dans la session %lu (processus %lu)", session, processus.dwProcessId);
}

// Remplace le rejoueur arrêté ou figé. À appeler tant que le partage est en marche ; renvoie le délai avant le
// prochain appel utile, INFINITE s'il n'y a qu'à attendre une panne.
static DWORD suivre_rejoueur(void)
{
    int fige = WaitForSingleObject(rejoueur_fige, 0) == WAIT_OBJECT_0;
    ResetEvent(rejoueur_fige);
    ULONGLONG maintenant = GetTickCount64();
    if (rejoueur && !fige && WaitForSingleObject(rejoueur, 0) != WAIT_OBJECT_0)
        return INFINITE;
    // Une seule fois par panne : arrêt constaté, ou lancement impossible
    if (!prochain_rejoueur) {
        ULONGLONG vie = maintenant - rejoueur_lance_a;
        DWORD code = 0;
        attente_rejoueur_ms = vie >= VIE_SAINE_REJOUEUR_MS ? 0
                              : attente_rejoueur_ms        ? min(2 * attente_rejoueur_ms, RELANCE_MAX_MS)
                                                           : RELANCE_REJOUEUR_MIN_MS;
        if (rejoueur) {
            if (fige) {
                TerminateProcess(rejoueur, 1);
                WaitForSingleObject(rejoueur, 5000);
            }
            GetExitCodeProcess(rejoueur, &code);
            CloseHandle(rejoueur);
            rejoueur = NULL;
            noter("SURVEILLANCE : rejoueur %s après %llu s (code %lu), relance dans %lu ms",
                  fige ? "figé, arrêté" : "arrêté", vie / 1000, code, attente_rejoueur_ms);
        }
        prochain_rejoueur = maintenant + attente_rejoueur_ms;
    }
    if (maintenant < prochain_rejoueur)
        return (DWORD)(prochain_rejoueur - maintenant);
    prochain_rejoueur = 0;
    lancer_rejoueur(session_du_rejoueur);
    return rejoueur ? INFINITE : 0;
}

// Lance partage.exe dans la session : avec le compte de l'utilisateur connecté, élevé, car la capture des fenêtres
// demande un service propre à l'utilisateur, que le compte SYSTEM n'a pas ; avec le compte SYSTEM quand personne
// n'est connecté. Renvoie le processus, ou NULL.
static HANDLE lancer_partage(DWORD session)
{
    static WCHAR bureau[] = L"winsta0\\default";
    WCHAR ligne[MAX_PATH + 64];
    swprintf(ligne, sizeof ligne / sizeof ligne[0], L"\"%ls\" --machine --journal-fichier --lance-par-service",
             programme);
    STARTUPINFOW demarrage = {sizeof demarrage};
    demarrage.lpDesktop = bureau;
    PROCESS_INFORMATION processus = {0};
    HANDLE jeton = jeton_utilisateur(session);
    int utilisateur = jeton != NULL;
    // Accès d'interface : sans lui, les gestes de l'autre poste rejoués ici n'atteignent pas les fenêtres de niveau
    // système, comme les boîtes d'erreur que Windows affiche pour un programme (sonde_boite_systeme). Seul le compte
    // SYSTEM peut le poser ; le partage lancé avec ce compte est déjà à ce niveau.
    DWORD acces_interface = 1;
    if (utilisateur && !SetTokenInformation(jeton, TokenUIAccess, &acces_interface, sizeof acces_interface))
        noter("Accès d'interface refusé au partage (erreur %lu) : les fenêtres de niveau système ne lui obéiront pas",
              GetLastError());
    if (!jeton)
        jeton = jeton_systeme(session);
    // Environnement de l'utilisateur : ses dossiers (%LOCALAPPDATA%, %TEMP%…)
    void *environnement = NULL;
    if (utilisateur && !CreateEnvironmentBlock(&environnement, jeton, FALSE))
        environnement = NULL;
    int lance = jeton && CreateProcessAsUserW(jeton, programme, ligne, NULL, NULL, FALSE,
                                              CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
                                              environnement, NULL, &demarrage, &processus);
    DWORD erreur = GetLastError();
    if (environnement)
        DestroyEnvironmentBlock(environnement);
    if (jeton)
        CloseHandle(jeton);
    if (!lance) {
        noter("Lancement du partage impossible dans la session %lu (erreur %lu)", session, erreur);
        return NULL;
    }
    travail = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limites = {0};
    limites.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!travail || !SetInformationJobObject(travail, JobObjectExtendedLimitInformation, &limites, sizeof limites) ||
        !AssignProcessToJobObject(travail, processus.hProcess))
        noter("Rattachement du partage au service impossible (erreur %lu)", GetLastError());
    ResumeThread(processus.hThread);
    CloseHandle(processus.hThread);
    noter("Partage lancé dans la session %lu (processus %lu), compte %s", session, processus.dwProcessId,
          utilisateur ? "de l'utilisateur" : "SYSTEM");
    lancer_rejoueur(session);
    return processus.hProcess;
}

// Le partage est fini : son processus et son objet de travail sont libérés
static void liberer_partage(HANDLE *partage)
{
    CloseHandle(*partage);
    *partage = NULL;
    // Le rejoueur ne garde rien : il est simplement tué
    if (rejoueur) {
        TerminateProcess(rejoueur, 0);
        WaitForSingleObject(rejoueur, 5000);
        CloseHandle(rejoueur);
        rejoueur = NULL;
    }
    prochain_rejoueur = 0;
    attente_rejoueur_ms = 0;
    if (travail)
        CloseHandle(travail);
    travail = NULL;
}

static void arreter_partage(HANDLE *partage, DWORD delai_ms, const char *raison)
{
    if (!*partage)
        return;
    noter("Arrêt du partage : %s", raison);
    SetEvent(arret_partage);
    DWORD code = 0;
    if (WaitForSingleObject(*partage, delai_ms) != WAIT_OBJECT_0) {
        TerminateProcess(*partage, 1);
        WaitForSingleObject(*partage, 5000);
        noter("Le partage ne s'arrêtait pas en %lu s : arrêt forcé", delai_ms / 1000);
    } else {
        GetExitCodeProcess(*partage, &code);
        noter("Partage arrêté (code %lu)", code);
    }
    liberer_partage(partage);
    ResetEvent(arret_partage);
    ResetEvent(mode_essai);
    ResetEvent(essai_pret);
    ResetEvent(suspension);
}

// Le partage arrête tout sauf ses écrans virtuels, qu'il garde pour les essais jusqu'à son arrêt. S'il ne confirme
// pas dans le délai, il est arrêté.
// suspendre : demandé par l'utilisateur, le partage retire aussi ses écrans, y compris ceux déjà gardés pour les essais.
static void passer_en_mode_essai(HANDLE *partage, int suspendre)
{
    if (!*partage)
        return;
    noter(suspendre ? "Suspension demandée au partage" : "Mode essai demandé au partage");
    if (suspendre)
        SetEvent(suspension);
    SetEvent(mode_essai);
    HANDLE attentes[2] = {essai_pret, *partage};
    DWORD reponse = WaitForMultipleObjects(2, attentes, FALSE, DELAI_ARRET_PARTAGE_MS);
    if (reponse == WAIT_OBJECT_0) {
        noter(suspendre ? "Partage suspendu" : "Partage en mode essai : ses écrans virtuels restent pour les essais");
        // Aucun écran gardé : les essais créent les leurs
        if (suspendre)
            ResetEvent(essai_pret);
    } else if (reponse == WAIT_OBJECT_0 + 1) {
        DWORD code = 0;
        GetExitCodeProcess(*partage, &code);
        noter("Le partage s'est arrêté au lieu de passer en mode essai (code %lu)", code);
        liberer_partage(partage);
        ResetEvent(mode_essai);
        ResetEvent(suspension);
    } else {
        arreter_partage(partage, DELAI_ARRET_PARTAGE_MS, "mode essai non confirmé");
    }
}

// Le partage a reçu et vérifié un paquet que l'utilisateur a accepté. Le service le vérifie lui-même,
// puis le lance hors de l'objet de travail : le paquet arrête ce service, et doit lui survivre.
static void installer_mise_a_jour(void)
{
    static HANDLE en_cours = NULL;
    if (en_cours && WaitForSingleObject(en_cours, 0) == WAIT_TIMEOUT) {
        noter("Mise à jour déjà en cours : demande ignorée");
        return;
    }
    if (en_cours)
        CloseHandle(en_cours);
    const EchangeLocal local = { rangement.dossier, CLES_DU_PROJET, NB_CLES_DU_PROJET, NULL };
    DescriptifPaquet descriptif;
    const char *raison;
    en_cours = lancer_paquet_recu(&local, &descriptif, &raison);
    char numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&descriptif.fiche, numero);
    if (en_cours) {
        noter("Mise à jour vers la version %s lancée (processus %lu)", numero, GetProcessId(en_cours));
        return;
    }
    noter("Mise à jour refusée : %s", raison);
    effacer_paquet_recu(rangement.dossier);
    ResultatMiseAJour resultat = { .version = descriptif.fiche, .depuis = fiche_de_ce_programme(),
                                   .issue = INSTALLATION_ANNULEE };
    strcpy_s(resultat.raison, sizeof resultat.raison, raison);
    enregistrer_resultat(rangement.dossier, &resultat);
}

#define DUREE_REFUS_MS 3000  // en vie depuis ce temps, le partage a accepté son dossier

static void faire_vivre_le_partage(void)
{
    HANDLE partage = NULL;
    ULONGLONG debut_partage = 0, prochain_lancement = 0;
    DWORD attente_relance = RELANCE_MIN_MS;
    int en_pause = 0;
    for (;;) {
        LONG demande = InterlockedExchange(&demandes, 0);
        if (demande & DEMANDE_ARRET) {
            int windows = (demande & DEMANDE_ARRET_WINDOWS) != 0;
            annoncer(SERVICE_STOP_PENDING, (windows ? DELAI_ARRET_WINDOWS_MS : DELAI_ARRET_PARTAGE_MS) + 10000);
            arreter_partage(&partage, windows ? DELAI_ARRET_WINDOWS_MS : DELAI_ARRET_PARTAGE_MS,
                            windows ? "arrêt de Windows" : "arrêt du service");
            return;
        }
        // La pause ne rend pas ses écrans à un partage déjà suspendu
        if ((demande & DEMANDE_SUSPENSION) || ((demande & DEMANDE_PAUSE) && !en_pause)) {
            annoncer(SERVICE_PAUSE_PENDING, 2 * DELAI_ARRET_PARTAGE_MS + 10000);
            passer_en_mode_essai(&partage, (demande & DEMANDE_SUSPENSION) != 0);
            en_pause = 1;
            annoncer(SERVICE_PAUSED, 0);
            noter("Service en pause");
        }
        if (demande & DEMANDE_REPRISE) {
            // Le partage en mode essai est relancé : il retire ses écrans, le nouveau refait la liaison
            annoncer(SERVICE_CONTINUE_PENDING, DELAI_ARRET_PARTAGE_MS + 10000);
            arreter_partage(&partage, DELAI_ARRET_PARTAGE_MS, "reprise du service");
            en_pause = 0;
            prochain_lancement = 0;
            attente_relance = RELANCE_MIN_MS;
            annoncer(SERVICE_RUNNING, 0);
            noter("Reprise du service");
        }
        if ((demande & (DEMANDE_RELANCE | DEMANDE_RELANCE_POSTES)) && !en_pause) {
            arreter_partage(&partage, DELAI_ARRET_PARTAGE_MS,
                            demande & DEMANDE_RELANCE ? "changement de session" : "réglages ou postes modifiés");
            prochain_lancement = 0;
            attente_relance = RELANCE_MIN_MS;
        }

        if (demande & DEMANDE_MISE_A_JOUR)
            installer_mise_a_jour();

        ULONGLONG maintenant = GetTickCount64();
        if (!partage && !en_pause && maintenant >= prochain_lancement) {
            DWORD session = WTSGetActiveConsoleSessionId();
            partage = session != 0xFFFFFFFF ? lancer_partage(session) : NULL;
            if (partage)
                debut_partage = maintenant;
            else
                prochain_lancement = maintenant + attente_relance;
        }
        DWORD delai = partage ? suivre_rejoueur() : INFINITE;
        if (partage && dossier_douteux) {
            // Refusé, le partage se serait déjà arrêté
            const ULONGLONG vie = maintenant - debut_partage;
            if (vie >= DUREE_REFUS_MS)
                publier_dossier_douteux(0);
            else
                delai = min(delai, (DWORD)(DUREE_REFUS_MS - vie));
        }
        // Le rejoueur en dernier : il manque entre sa panne et sa relance
        HANDLE attentes[4] = {reveil, partage, rejoueur_fige, rejoueur};
        if (!partage && !en_pause)
            delai = prochain_lancement > maintenant ? (DWORD)(prochain_lancement - maintenant) : 0;
        DWORD reveille = WaitForMultipleObjects(!partage ? 1 : rejoueur ? 4 : 3, attentes, FALSE, delai);
        if (reveille == WAIT_OBJECT_0 + 1) {
            DWORD code = 0;
            GetExitCodeProcess(partage, &code);
            ULONGLONG duree = GetTickCount64() - debut_partage;
            liberer_partage(&partage);
            // Un partage qui s'arrête aussitôt (autre poste injoignable, réglages faux) est relancé de moins en
            // moins souvent
            if (duree >= DUREE_STABLE_MS)
                attente_relance = RELANCE_MIN_MS;
            prochain_lancement = GetTickCount64() + attente_relance;
            noter("Le partage s'est arrêté (code %lu) après %llu s ; relance dans %lu s", code, duree / 1000,
                  attente_relance / 1000);
            attente_relance = min(attente_relance * 2, RELANCE_MAX_MS);
            publier_dossier_douteux(code == CODE_DOSSIER_DOUTEUX);
        }
    }
}

// Inscription du paquet d'installation dans les applications installées de Windows (outils/paquet/paquet.iss)
#define CLE_APPLICATION L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" NOM_PRODUIT L"_is1"

// Une mise à jour venue d'un autre poste remplace les programmes sans passer par le paquet d'installation,
// et un retour à l'ancienne version aussi : à chaque démarrage, Windows reçoit la version en marche.
static void tenir_a_jour_la_version_inscrite(void)
{
    static const WCHAR version[] = L"" VERSION_PRODUIT;
    WCHAR inscrite[64];
    DWORD taille = sizeof inscrite;
    HKEY cle;
    // Pas de clé : le partage a été installé sans le paquet
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, CLE_APPLICATION, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &cle) != ERROR_SUCCESS)
        return;
    if (RegGetValueW(cle, NULL, L"DisplayVersion", RRF_RT_REG_SZ, NULL, inscrite, &taille) != ERROR_SUCCESS ||
        wcscmp(inscrite, version) != 0) {
        const DWORD majeure = VERSION_MAJEURE, mineure = VERSION_MINEURE;
        LSTATUS etat = RegSetValueExW(cle, L"DisplayVersion", 0, REG_SZ, (const BYTE *)version, sizeof version);
        RegSetValueExW(cle, L"VersionMajor", 0, REG_DWORD, (const BYTE *)&majeure, sizeof majeure);
        RegSetValueExW(cle, L"VersionMinor", 0, REG_DWORD, (const BYTE *)&mineure, sizeof mineure);
        if (etat == ERROR_SUCCESS)
            noter("Version %s inscrite dans les applications installées", VERSION_PRODUIT);
        else
            noter("Version %s impossible à inscrire dans les applications installées (erreur %ld)", VERSION_PRODUIT, etat);
    }
    RegCloseKey(cle);
}

static void WINAPI demarrer_service(DWORD argc, LPWSTR *argv)
{
    (void)argc, (void)argv;
    poignee_etat = RegisterServiceCtrlHandlerExW(NOM_SERVICE, recevoir_commande, NULL);
    if (!poignee_etat)
        return;
    annoncer(SERVICE_START_PENDING, 10000);

    EtatRangement etat = rangement_machine(&rangement) ? preparer_rangement(&rangement) : RANGEMENT_ECHEC;
    ecrire_dossier_douteux(etat == RANGEMENT_DOUTEUX);
    if (etat != RANGEMENT_PRET) {
        WCHAR message[MAX_PATH + 256];
        swprintf(message, sizeof message / sizeof message[0],
                 etat == RANGEMENT_DOUTEUX
                     ? L"Le dossier %ls est modifiable par d'autres comptes que SYSTEM et les administrateurs : il a "
                       L"pu recevoir une fausse liste de postes appairés. Le supprimer, puis réinstaller le service."
                     : L"Le dossier %ls ne peut être ni créé ni examiné.",
                 rangement.dossier);
        signaler_a_windows(message);
        etat_service.dwWin32ExitCode = ERROR_SERVICE_SPECIFIC_ERROR;
        etat_service.dwServiceSpecificExitCode = (DWORD)etat;
        annoncer(SERVICE_STOPPED, 0);
        return;
    }
    WCHAR journaux[MAX_PATH];
    swprintf(journaux, MAX_PATH, L"%ls\\journaux", rangement.dossier);
    CreateDirectoryW(journaux, NULL);

    SECURITY_ATTRIBUTES attributs = {sizeof attributs, NULL, FALSE};
    ConvertStringSecurityDescriptorToSecurityDescriptorW(DROITS_EVENEMENT, SDDL_REVISION_1,
                                                         &attributs.lpSecurityDescriptor, NULL);
    arret_partage = CreateEventW(&attributs, TRUE, FALSE, NOM_EVENEMENT_ARRET_SERVICE);
    mode_essai = CreateEventW(&attributs, TRUE, FALSE, NOM_EVENEMENT_MODE_ESSAI);
    essai_pret = CreateEventW(&attributs, TRUE, FALSE, NOM_EVENEMENT_ESSAI_PRET);
    suspension = CreateEventW(&attributs, TRUE, FALSE, NOM_EVENEMENT_SUSPENSION);
    rejoueur_fige = CreateEventW(&attributs, TRUE, FALSE, NOM_EVENEMENT_REJOUEUR_FIGE);
    LocalFree(attributs.lpSecurityDescriptor);
    reveil = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!arret_partage || !mode_essai || !essai_pret || !suspension || !rejoueur_fige || !reveil ||
        !GetModuleFileNameW(NULL, programme, MAX_PATH)) {
        noter("Démarrage du service impossible (erreur %lu)", GetLastError());
        etat_service.dwWin32ExitCode = GetLastError();
        annoncer(SERVICE_STOPPED, 0);
        return;
    }
    // Un événement resté signalé viserait un partage d'avant
    ResetEvent(arret_partage);
    ResetEvent(mode_essai);
    ResetEvent(essai_pret);
    ResetEvent(suspension);
    noter("Service démarré (processus %lu)", GetCurrentProcessId());
    if (droit_de_lecture_retire())
        noter("Un autre compte pouvait lire le dossier du partage : ce droit est retiré");
    tenir_a_jour_la_version_inscrite();
    annoncer(SERVICE_RUNNING, 0);
    faire_vivre_le_partage();
    noter("Service arrêté");
    annoncer(SERVICE_STOPPED, 0);
}

int executer_service(void)
{
    static WCHAR nom[] = NOM_SERVICE;
    SERVICE_TABLE_ENTRYW table[] = {{nom, demarrer_service}, {NULL, NULL}};
    if (!StartServiceCtrlDispatcherW(table)) {
        printf("--service est réservé au gestionnaire de services de Windows (erreur %lu)\n", GetLastError());
        return 1;
    }
    return 0;
}
