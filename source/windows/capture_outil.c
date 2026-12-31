// Outils de capture des deux postes ouverts ensemble (capture_outil.h)
#include "capture_outil.h"

#include "entrees_windows.h"
#include "lancement_explorateur.h"
#include "mode_capture.h"
#include "poste.h"
#include "presse_papiers_windows.h"
#include "video_rapportee.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define PERIODE_MS 15              // observation des fenêtres pendant une capture
#define PERIODE_BARRE_MS 100       // guet de la barre d'un enregistrement, tant que l'outil a une fenêtre
#define DELAI_GUET_MS 2000         // entre l'apparition d'une fenêtre de l'outil et son voile
#define DELAI_RACCOURCI_MS 3000    // entre le raccourci et le voile qu'il ouvre
#define DELAI_OUVERTURE_MS 6000    // du voile demandé par l'autre poste, premier lancement de l'outil compris
#define DELAI_FERMETURE_MS 1500    // d'un voile
#define DELAI_PRISE_MS 1500        // entre la fermeture du voile et l'image dans le presse-papiers
#define DELAI_ANNONCE_MS 3000      // de l'image prise chez l'autre
#define DELAI_IMAGE_MS 10000       // de son arrivée ici
#define DELAI_FENETRE_MS 3000      // du retour de la fenêtre de l'outil, une fois son voile fermé
#define PERIODE_MODE_MS 100        // lecture du mode, photo ou vidéo, du voile ouvert
#define DELAI_BASCULE_MS 500       // avant d'appuyer de nouveau sur le bouton du mode
#define ESSAIS_TOUCHER 3           // pour écarter la barre du voile
#define DUREE_TOUCHER_MS 60        // ou du clic
#define DELAI_DEMARRAGE_MS 1200    // entre la fermeture du voile et la barre d'enregistrement (0,15 s mesuré)
#define DELAI_VIDE_MS 700          // de l'outil revenu vide, avant d'en conclure à un abandon
#define DELAI_VIDEO_MS 60000       // entre la fin de l'enregistrement et la vidéo dans le presse-papiers
#define DELAI_RETOUR_OUTIL_MS 4000  // de la fenêtre de l'outil, une fois son voile fermé
#define MAX_VOILES 32
#define PROGRAMME_OUTIL L"SnippingTool.exe"
#define MESSAGE_ORDRE (WM_APP + 1)  // wParam : ActionCapture, lParam : numéro

typedef enum {
    REPOS = 0,
    VOILE_DEMANDE,      // par l'autre poste, pas encore ouvert ici
    VOILE_OUVERT,
    PRISE_ATTENDUE,     // voile demandé par l'autre, fermé ici : l'image arrive-t-elle dans le presse-papiers ?
    ANNONCE_ATTENDUE,   // voile fermé chez l'autre : y a-t-il une image ?
    IMAGE_ATTENDUE,     // elle vient de l'autre poste
} Etape;

static HANDLE fil = NULL, arret = NULL, raccourci = NULL;
static DWORD identifiant_fil = 0;

// Le reste n'est touché que par le fil de ce module
static struct {
    Etape etape;
    int demandee;             // par l'autre poste
    int a_fermer;             // l'autre a fini avant que le voile s'ouvre ici
    int par_raccourci;        // l'outil n'ouvre alors pas son éditeur
    uint32_t numero;          // donné par le poste où l'outil a été lancé
    uint32_t numero_croise;   // capture lancée au même moment chez l'autre
    DWORD presse_papiers;     // numéro d'ordre de son contenu à l'ouverture
    ModeCapture mode;         // celui du voile d'ici, connu de l'autre poste
    ModeCapture mode_voulu;   // demandé par l'autre, pas encore pris ici
    ULONGLONG lecture_mode, bascule_mode;
    enum { ZONE_AUCUNE = 0, ZONE_ICI, ZONE_AILLEURS } zone;  // d'une vidéo, choisie sur un écran de quel poste
    int bouton_enfonce;       // de la souris, au tour précédent
    int barre_a_ecarter;      // ZONE_AILLEURS : touchers encore permis pour écarter la barre d'ici
    ULONGLONG debut, limite;
} capture;
// Enregistrement fait ici. Il dure autant que l'utilisateur veut : à part de la capture, il en laisse
// passer d'autres.
static struct {
    enum { AUCUN = 0, DEMARRAGE, EN_COURS, FINI } etape;
    int pour_l_autre;         // la vidéo est à lui proposer
    uint32_t numero;
    DWORD presse_papiers;
    ULONGLONG limite, vide_depuis;
} enregistrement;
// Vidéo que l'autre poste enregistre pour celui-ci
static struct {
    int attendue;
    uint32_t numero;
    uint32_t annonce_avant;   // dernière annonce de fichiers de l'autre poste avant l'enregistrement
} video;
// Outil d'ici pendant que l'autre poste enregistre
static struct {
    HWND fenetre;      // masquée
    ULONGLONG limite;  // encore à masquer jusque-là : elle ne revient qu'après son voile
} outil_masque;
static HANDLE arret_videos = NULL;
static volatile LONG videos_en_copie = 0;
static ULONGLONG instant_raccourci = 0, fin_du_guet = 0;
static HWND derniere_montree = NULL;  // fenêtre ordinaire de l'outil

static int liaison_prete(void)
{
    return InterlockedCompareExchange(&poste.virtuels_prets, 0, 0) != 0;
}

static void dire_a_l_autre(ActionCapture action, uint32_t numero)
{
    uint8_t message[TAILLE_CAPTURE];
    ecrire_ordre_capture(action, numero, message);
    envoyer_message(poste.liaison, MESSAGE_CAPTURE, message, sizeof message);
}

// --- Les fenêtres de l'outil

static int processus_de_l_outil(HWND fenetre)
{
    WCHAR chemin[MAX_PATH] = L"";
    DWORD processus = 0, longueur = MAX_PATH;
    GetWindowThreadProcessId(fenetre, &processus);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus);
    if (!p)
        return 0;
    QueryFullProcessImageNameW(p, 0, chemin, &longueur);
    CloseHandle(p);
    const WCHAR *nom = wcsrchr(chemin, L'\\');
    return nom && _wcsicmp(nom + 1, PROGRAMME_OUTIL) == 0;
}

static int est_l_outil(HWND fenetre)
{
    WCHAR classe[64] = L"";
    return GetClassNameW(fenetre, classe, 64) && wcscmp(classe, L"XamlWindow") == 0 && processus_de_l_outil(fenetre);
}

static int a_l_ecran(HWND fenetre)
{
    DWORD masquee = 0;
    return IsWindowVisible(fenetre) &&
           !(SUCCEEDED(DwmGetWindowAttribute(fenetre, DWMWA_CLOAKED, &masquee, sizeof masquee)) && masquee);
}

static int est_fenetre_d_outil(HWND fenetre)
{
    return (GetWindowLongPtrW(fenetre, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0;
}

typedef struct {
    HWND voiles[MAX_VOILES];
    int nb, max;
} Voiles;

static BOOL CALLBACK chercher_voile(HWND fenetre, LPARAM parametre)
{
    Voiles *v = (Voiles *)parametre;
    RECT r;
    MONITORINFO ecran = { .cbSize = sizeof ecran };
    DWORD exclusion = WDA_NONE;
    if (!IsWindowVisible(fenetre) || !est_fenetre_d_outil(fenetre) || !GetWindowRect(fenetre, &r) ||
        !GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &ecran) || r.left > ecran.rcMonitor.left ||
        r.top > ecran.rcMonitor.top || r.right < ecran.rcMonitor.right || r.bottom < ecran.rcMonitor.bottom ||
        !est_l_outil(fenetre) || !a_l_ecran(fenetre))
        return TRUE;
    // Pendant un enregistrement vidéo, les fenêtres de l'outil sont exclues des captures : la sélection est finie
    if (GetWindowDisplayAffinity(fenetre, &exclusion) && exclusion != WDA_NONE)
        return TRUE;
    v->voiles[v->nb++] = fenetre;
    return v->nb < v->max;
}

static HWND voile_ouvert(void)
{
    Voiles v = { .max = 1 };
    EnumWindows(chercher_voile, (LPARAM)&v);
    return v.nb ? v.voiles[0] : NULL;
}

static BOOL CALLBACK chercher_barre(HWND fenetre, LPARAM parametre)
{
    DWORD exclusion = WDA_NONE;
    if (!a_l_ecran(fenetre) || !est_l_outil(fenetre) || !GetWindowDisplayAffinity(fenetre, &exclusion) ||
        exclusion == WDA_NONE)
        return TRUE;
    *(HWND *)parametre = fenetre;
    return FALSE;
}

// Décompte ou barre d'arrêt : l'outil les tient hors de la vidéo
static int enregistre_ici(void)
{
    HWND barre = NULL;
    EnumWindows(chercher_barre, (LPARAM)&barre);
    return barre != NULL;
}

static BOOL CALLBACK chercher_fenetre(HWND fenetre, LPARAM parametre)
{
    if (est_fenetre_d_outil(fenetre) || !a_l_ecran(fenetre) || !est_l_outil(fenetre))
        return TRUE;
    *(HWND *)parametre = fenetre;
    return FALSE;
}

static int fermer_le_voile(void)
{
    ULONGLONG debut = GetTickCount64();
    HWND voile, dernier = NULL;
    while ((voile = voile_ouvert()) != NULL) {
        if (GetTickCount64() - debut > DELAI_FERMETURE_MS)
            return 0;
        // Un écran, un voile : ils se ferment ensemble, mais pas au même instant
        if (voile != dernier)
            PostMessageW(voile, WM_CLOSE, 0, 0);
        dernier = voile;
        Sleep(10);
    }
    return 1;
}

static int ouvrir_l_outil(void)
{
    // L'Explorateur déjà ouvert le lance deux fois plus vite qu'un nouvel explorer.exe
    if (SUCCEEDED(lancer_par_l_explorateur(L"ms-screenclip:", NULL)))
        return 1;
    return (INT_PTR)ShellExecuteW(NULL, NULL, L"explorer.exe", L"ms-screenclip:", NULL, SW_SHOWNORMAL) > 32;
}

// --- L'image

static int presse_papiers_du_partage(void)
{
    DWORD processus = 0;
    HWND proprietaire = GetClipboardOwner();
    if (proprietaire)
        GetWindowThreadProcessId(proprietaire, &processus);
    return processus == GetCurrentProcessId();
}

static int nouvelle_image(int de_l_autre)
{
    return GetClipboardSequenceNumber() != capture.presse_papiers && IsClipboardFormatAvailable(CF_DIB) &&
           presse_papiers_du_partage() == de_l_autre;
}

// À libérer par l'appelant ; NULL si le contenu n'est pas venu de l'autre poste
static uint8_t *lire_image(size_t *taille)
{
    int ouvert = 0;
    // Un autre programme peut l'avoir ouvert un court instant
    for (int essai = 0; essai < 50 && !(ouvert = OpenClipboard(NULL)); essai++)
        Sleep(20);
    if (!ouvert)
        return NULL;
    uint8_t *copie = NULL;
    HANDLE bloc = GetClipboardData(RegisterClipboardFormatW(L"PNG"));
    const void *octets = bloc ? GlobalLock(bloc) : NULL;
    if (octets) {
        *taille = GlobalSize(bloc);
        copie = malloc(*taille);
        if (copie)
            memcpy(copie, octets, *taille);
        GlobalUnlock(bloc);
    }
    CloseClipboard();
    return copie;
}

// Dans le dossier des captures de l'utilisateur, sous le nom que l'outil leur donne
static int enregistrer_image(const uint8_t *octets, size_t taille, WCHAR chemin[MAX_PATH])
{
    WCHAR *dossier = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_Screenshots, KF_FLAG_CREATE, NULL, &dossier))) {
        printf("Capture d'écran : dossier des captures introuvable\n");
        return 0;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    HANDLE f = INVALID_HANDLE_VALUE;
    for (int n = 1; n < 100 && f == INVALID_HANDLE_VALUE; n++) {
        WCHAR suite[16] = L"";
        if (n > 1)
            swprintf(suite, 16, L" (%d)", n);
        if (swprintf(chemin, MAX_PATH, L"%ls\\Capture d'écran %04d-%02d-%02d %02d%02d%02d%ls.png", dossier, t.wYear,
                     t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, suite) <= 0)
            break;
        f = CreateFileW(chemin, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS)
            break;
    }
    DWORD erreur = GetLastError(), ecrits = 0;
    CoTaskMemFree(dossier);
    int reussi = f != INVALID_HANDLE_VALUE && WriteFile(f, octets, (DWORD)taille, &ecrits, NULL) && ecrits == taille;
    if (f != INVALID_HANDLE_VALUE) {
        if (!reussi)
            erreur = GetLastError();
        CloseHandle(f);
        if (!reussi)
            DeleteFileW(chemin);
    }
    if (!reussi)
        printf("Capture d'écran : enregistrement impossible dans le dossier des captures (erreur %lu)\n", erreur);
    return reussi;
}

static HRESULT donner_a_l_outil(const WCHAR *chemin)
{
    IEnumAssocHandlers *programmes = NULL;
    IAssocHandler *programme = NULL;
    IShellItem *element = NULL;
    IDataObject *donnees = NULL;
    HRESULT r = SHAssocEnumHandlers(L".png", ASSOC_FILTER_NONE, &programmes);
    HRESULT trouve = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    while (SUCCEEDED(r) && FAILED(trouve) && programmes->lpVtbl->Next(programmes, 1, &programme, NULL) == S_OK) {
        WCHAR *nom = NULL;
        if (SUCCEEDED(programme->lpVtbl->GetName(programme, &nom)) && nom) {
            const WCHAR *fin = wcsrchr(nom, L'\\');
            if (_wcsicmp(fin ? fin + 1 : nom, PROGRAMME_OUTIL) == 0)
                trouve = S_OK;
            CoTaskMemFree(nom);
        }
        if (FAILED(trouve))
            programme->lpVtbl->Release(programme);
    }
    if (SUCCEEDED(r))
        r = trouve;
    if (SUCCEEDED(r))
        r = SHCreateItemFromParsingName(chemin, NULL, &IID_IShellItem, (void **)&element);
    if (SUCCEEDED(r))
        r = element->lpVtbl->BindToHandler(element, NULL, &BHID_DataObject, &IID_IDataObject, (void **)&donnees);
    if (SUCCEEDED(r))
        r = programme->lpVtbl->Invoke(programme, donnees);
    if (donnees)
        donnees->lpVtbl->Release(donnees);
    if (element)
        element->lpVtbl->Release(element);
    if (SUCCEEDED(trouve))
        programme->lpVtbl->Release(programme);
    if (programmes)
        programmes->lpVtbl->Release(programmes);
    return r;
}

// Par le menu « Ouvrir avec » de Windows : ActivateForFile est refusée par l'outil, et un fichier donné à son lancement
// est ignoré
static void ouvrir_dans_l_outil(const WCHAR *chemin)
{
    HWND fenetre = NULL;
    ULONGLONG debut = GetTickCount64();
    // Capture lancée sans sa fenêtre (réglages rapides, adresse ms-screenclip) : l'éditeur ne s'ouvre pas non plus
    while (EnumWindows(chercher_fenetre, (LPARAM)&fenetre), !fenetre) {
        if (GetTickCount64() - debut > DELAI_FENETRE_MS) {
            printf("Outil de capture sans fenêtre : l'image n'y est pas ouverte\n");
            return;
        }
        Sleep(20);
    }
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED), r = donner_a_l_outil(chemin);
    if (SUCCEEDED(com))
        CoUninitialize();
    if (SUCCEEDED(r))
        printf("Capture d'écran donnée à l'outil en %llu ms\n", GetTickCount64() - debut);
    else
        printf("Capture d'écran impossible à ouvrir dans l'outil (erreur 0x%08lx)\n", (unsigned long)r);
}

static void ranger_image(void)
{
    WCHAR chemin[MAX_PATH];
    size_t taille = 0;
    ULONGLONG debut = GetTickCount64();
    uint8_t *octets = lire_image(&taille);
    if (!octets) {
        printf("Capture d'écran faite sur l'autre poste : image illisible dans le presse-papiers\n");
        return;
    }
    if (enregistrer_image(octets, taille, chemin)) {
        printf("Capture d'écran faite sur l'autre poste : image de %.1f Mo enregistrée ici en %llu ms\n",
               (double)taille / 1e6, GetTickCount64() - debut);
        if (!capture.par_raccourci)
            ouvrir_dans_l_outil(chemin);
    }
    free(octets);
}

// --- La vidéo enregistrée chez l'autre poste

static DWORD WINAPI copier_video(LPVOID parametre)
{
    uint32_t annonce_avant = (uint32_t)(UINT_PTR)parametre;
    WCHAR chemin[MAX_PATH];
    uint32_t annonce;
    ULONGLONG debut = GetTickCount64();
    // L'annonce du presse-papiers part d'un autre fil que l'ordre : elle peut arriver après lui
    while ((annonce = annonce_de_fichiers_de_l_autre()) == 0 || annonce == annonce_avant) {
        if (GetTickCount64() - debut > DELAI_IMAGE_MS || WaitForSingleObject(arret_videos, 20) == WAIT_OBJECT_0) {
            printf("Vidéo enregistrée sur l'autre poste : pas annoncée ici\n");
            annonce = 0;
            break;
        }
    }
    if (annonce)
        rapporter_video(annonce, arret_videos, chemin);
    InterlockedDecrement(&videos_en_copie);
    return 0;
}

static void video_prete(void)
{
    video.attendue = 0;
    InterlockedIncrement(&videos_en_copie);
    HANDLE fil_copie = CreateThread(NULL, 0, copier_video, (LPVOID)(UINT_PTR)video.annonce_avant, 0, NULL);
    if (fil_copie) {
        CloseHandle(fil_copie);
    } else {
        InterlockedDecrement(&videos_en_copie);
        printf("Vidéo enregistrée sur l'autre poste : copie impossible\n");
    }
}

// --- L'enregistrement

// Pendant que l'autre poste enregistre, l'outil d'ici est masqué : son bouton relancerait une capture
static void masquer_l_outil(void)
{
    HWND fenetre = NULL;
    if (!outil_masque.limite)
        return;
    EnumWindows(chercher_fenetre, (LPARAM)&fenetre);
    // Déjà réduit par l'utilisateur, il n'est pas à remettre
    if (fenetre && !IsIconic(fenetre)) {
        // Caché, et non réduit : Windows animerait la réduction
        ShowWindowAsync(fenetre, SW_HIDE);
        outil_masque.fenetre = fenetre;
        outil_masque.limite = 0;
        printf("Enregistrement vidéo sur l'autre poste : outil de capture d'ici masqué\n");
    } else if (GetTickCount64() > outil_masque.limite) {
        outil_masque.limite = 0;
    }
}

static void demasquer_l_outil(int fermer)
{
    HWND fenetre = outil_masque.fenetre;
    memset(&outil_masque, 0, sizeof outil_masque);
    if (!fenetre || !IsWindow(fenetre) || IsWindowVisible(fenetre))
        return;
    // Ce qu'il montrait est perdu, comme quand l'outil prend lui-même une nouvelle capture
    if (fermer)
        PostMessageW(fenetre, WM_CLOSE, 0, 0);
    else
        ShowWindowAsync(fenetre, SW_SHOWNOACTIVATE);
    printf("Enregistrement vidéo %s sur l'autre poste : outil de capture d'ici %s\n", fermer ? "fait" : "abandonné",
           fermer ? "fermé" : "remis");
}

static void finir_l_enregistrement(int reussi)
{
    dire_a_l_autre(reussi ? CAPTURE_REUSSIE : CAPTURE_RENONCE, enregistrement.numero);
    printf("Enregistrement vidéo %s\n", reussi ? "fini" : "annulé ou abandonné");
    enregistrement.etape = AUCUN;
}

static void suivre_l_enregistrement(void)
{
    ULONGLONG maintenant = GetTickCount64();
    HWND fenetre = NULL;
    switch (enregistrement.etape) {
    case AUCUN:
        return;
    case DEMARRAGE:
        if (enregistre_ici()) {
            enregistrement.etape = EN_COURS;
            dire_a_l_autre(CAPTURE_COMMENCE, enregistrement.numero);
            printf("Enregistrement vidéo fait ici%s\n", enregistrement.pour_l_autre ? ", pour l'autre poste" : "");
        } else if (maintenant > enregistrement.limite) {
            finir_l_enregistrement(0);
        }
        return;
    case EN_COURS:
        if (!enregistre_ici()) {
            enregistrement.etape = FINI;
            enregistrement.limite = maintenant + DELAI_VIDEO_MS;
            enregistrement.vide_depuis = 0;
        }
        return;
    case FINI:
        if (enregistrement.pour_l_autre && GetClipboardSequenceNumber() != enregistrement.presse_papiers &&
            IsClipboardFormatAvailable(CF_HDROP) && processus_de_l_outil(GetClipboardOwner())) {
            dire_a_l_autre(CAPTURE_VIDEO, enregistrement.numero);
            finir_l_enregistrement(1);
            return;
        }
        EnumWindows(chercher_fenetre, (LPARAM)&fenetre);
        ContenuOutil contenu = fenetre ? lire_contenu_outil(fenetre) : CONTENU_INCONNU;
        // Le lecteur montre la vidéo ; pour l'autre poste, elle est encore à attendre dans le presse-papiers
        if (contenu == CONTENU_CAPTURE && !enregistrement.pour_l_autre) {
            finir_l_enregistrement(1);
            return;
        }
        // Abandonné, l'outil revient vide ; le lecteur, lui, peut l'être un instant à son ouverture
        if (contenu != CONTENU_VIDE)
            enregistrement.vide_depuis = 0;
        else if (!enregistrement.vide_depuis)
            enregistrement.vide_depuis = maintenant;
        if (contenu == CONTENU_VIDE && maintenant - enregistrement.vide_depuis > DELAI_VIDE_MS) {
            finir_l_enregistrement(0);
            // L'utilisateur a lancé l'outil de l'autre poste, pas celui-ci
            if (enregistrement.pour_l_autre)
                PostMessageW(fenetre, WM_CLOSE, 0, 0);
        } else if (maintenant > enregistrement.limite) {
            printf("Enregistrement vidéo : pas mis dans le presse-papiers par l'outil\n");
            finir_l_enregistrement(contenu == CONTENU_CAPTURE);
        }
        return;
    }
}

// --- Le déroulement d'une capture

static void passer_a(Etape etape, DWORD delai_ms)
{
    if (etape != VOILE_OUVERT)
        oublier_mode_capture();
    capture.etape = etape;
    capture.debut = GetTickCount64();
    capture.limite = capture.debut + delai_ms;
}

static void ecarter_la_barre(void);

static void traiter_ordre(ActionCapture action, uint32_t numero)
{
    int en_cours = capture.etape == VOILE_DEMANDE || capture.etape == VOILE_OUVERT;
    int la_mienne = numero == capture.numero || numero == capture.numero_croise;
    if (action == CAPTURE_OUVRIR) {
        if (en_cours && !capture.demandee) {
            // Les deux outils ont été lancés en même temps : ils sont déjà ouverts
            capture.numero_croise = numero;
            return;
        }
        memset(&capture, 0, sizeof capture);
        capture.demandee = 1;
        capture.mode = MODE_PHOTO;
        capture.numero = capture.numero_croise = numero;
        capture.presse_papiers = GetClipboardSequenceNumber();
        passer_a(VOILE_DEMANDE, DELAI_OUVERTURE_MS);
        if (!voile_ouvert() && !ouvrir_l_outil()) {
            printf("Capture d'écran lancée sur l'autre poste : l'outil de capture d'ici ne s'ouvre pas\n");
            passer_a(REPOS, 0);
        }
    } else if ((action == CAPTURE_EN_PHOTO || action == CAPTURE_EN_VIDEO) && en_cours && la_mienne) {
        capture.mode_voulu = action == CAPTURE_EN_VIDEO ? MODE_VIDEO : MODE_PHOTO;
    } else if (action == CAPTURE_FERMER && en_cours && la_mienne) {
        if (capture.etape == VOILE_DEMANDE) {
            capture.a_fermer = 1;
            return;
        }
        if (!fermer_le_voile())
            printf("Capture d'écran finie sur l'autre poste : le voile d'ici ne se ferme pas\n");
        if (capture.demandee) {
            passer_a(REPOS, 0);
        } else if (capture.mode == MODE_VIDEO) {
            video.attendue = 1;
            video.numero = capture.numero;
            video.annonce_avant = annonce_de_fichiers_de_l_autre();
            passer_a(REPOS, 0);
        } else {
            passer_a(ANNONCE_ATTENDUE, DELAI_ANNONCE_MS);
        }
    } else if (action == CAPTURE_IMAGE && capture.etape == ANNONCE_ATTENDUE && numero == capture.numero) {
        passer_a(IMAGE_ATTENDUE, DELAI_IMAGE_MS);
    } else if (action == CAPTURE_ZONE && capture.etape == VOILE_OUVERT && la_mienne) {
        capture.zone = ZONE_AILLEURS;
        capture.barre_a_ecarter = ESSAIS_TOUCHER;
        // Tout de suite : l'utilisateur trace déjà sa zone
        if (capture.mode == MODE_VIDEO) {
            capture.barre_a_ecarter--;
            capture.bascule_mode = GetTickCount64();
            ecarter_la_barre();
        }
    } else if (action == CAPTURE_COMMENCE) {
        memset(&outil_masque, 0, sizeof outil_masque);
        outil_masque.limite = GetTickCount64() + DELAI_RETOUR_OUTIL_MS;
    } else if (action == CAPTURE_REUSSIE || action == CAPTURE_RENONCE) {
        demasquer_l_outil(action == CAPTURE_REUSSIE);
    } else if (action == CAPTURE_VIDEO && video.attendue && numero == video.numero) {
        video_prete();
    }
}

static int point_virtuel(POINT p)
{
    const Positions *pos = positions();
    for (int i = 0; i < pos->nb_virtuels; i++) {
        Zone v = pos->zones_virtuelles[i];
        if (p.x >= v.gauche && p.x < v.droite && p.y >= v.haut && p.y < v.bas)
            return 1;
    }
    return 0;
}

static int sur_un_ecran_virtuel(HWND fenetre)
{
    RECT r;
    return GetWindowRect(fenetre, &r) && point_virtuel((POINT){ (r.left + r.right) / 2, (r.top + r.bottom) / 2 });
}

// La barre du voile, celle du choix photo ou vidéo, suit l'écran touché : elle part sur un écran virtuel, que
// l'utilisateur ne voit pas. S'il trace sa zone avec la souris d'ici, le curseur est déjà sur un écran virtuel :
// un clic sur place suffit, et un toucher ferait relâcher par Windows le bouton qu'il tient.
// Sinon, un toucher simulé, qui ne déplace pas le curseur.
static void ecarter_la_barre(void)
{
    static int pret = 0;
    const Positions *pos = positions();
    POINT curseur;
    if (!pos->nb_virtuels)
        return;
    if (GetCursorPos(&curseur) && point_virtuel(curseur)) {
        cliquer_sur_place(DUREE_TOUCHER_MS);
        printf("Zone vidéo choisie sur l'autre poste : barre du voile d'ici écartée par un clic\n");
        return;
    }
    if (!pret && !(pret = InitializeTouchInjection(1, TOUCH_FEEDBACK_NONE))) {
        printf("Barre du voile de capture : toucher simulé impossible (erreur %lu)\n", GetLastError());
        return;
    }
    Zone v = pos->zones_virtuelles[0];
    POINTER_TOUCH_INFO contact = { .pointerInfo = { .pointerType = PT_TOUCH } };
    contact.pointerInfo.ptPixelLocation = (POINT){ (v.gauche + v.droite) / 2, (v.haut + v.bas) / 2 };
    contact.pointerInfo.pointerFlags = POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
    int touche = InjectTouchInput(1, &contact);
    DWORD erreur = GetLastError();
    if (touche) {
        Sleep(DUREE_TOUCHER_MS);
        contact.pointerInfo.pointerFlags = POINTER_FLAG_UP;
        InjectTouchInput(1, &contact);
        printf("Zone vidéo choisie sur l'autre poste : barre du voile d'ici écartée par un toucher\n");
    } else {
        printf("Barre du voile de capture : toucher simulé refusé (erreur %lu)\n", erreur);
    }
}

static void zone_choisie_ici(void)
{
    if (capture.zone == ZONE_ICI)
        return;
    capture.zone = ZONE_ICI;
    capture.barre_a_ecarter = 0;
    dire_a_l_autre(CAPTURE_ZONE, capture.numero);
}

// En vidéo, l'appui de la souris qui commence une zone. L'outil ne propose « Démarrer » aux programmes qu'au
// relâchement : ce serait trop tard pour écarter la barre de l'autre poste.
static void guetter_l_appui(void)
{
    int enfonce = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    int nouveau = enfonce && !capture.bouton_enfonce;
    POINT p;
    capture.bouton_enfonce = enfonce;
    if (!nouveau || capture.mode != MODE_VIDEO || capture.zone == ZONE_ICI || !GetCursorPos(&p))
        return;
    HWND voile = GetAncestor(WindowFromPoint(p), GA_ROOT);
    Voiles v = { .max = MAX_VOILES };
    if (voile)
        chercher_voile(voile, (LPARAM)&v);
    if (v.nb && !sur_un_ecran_virtuel(voile) && !point_sur_la_barre(voile, p))
        zone_choisie_ici();
}

// Tient les deux voiles dans le même mode, photo ou vidéo : le dernier changement de l'utilisateur l'emporte.
// La zone d'une vidéo choisie sur un écran d'ici, la barre du voile de l'autre poste n'a plus à se voir.
static void suivre_le_voile(void)
{
    ULONGLONG maintenant = GetTickCount64();
    if (maintenant - capture.lecture_mode < PERIODE_MODE_MS)
        return;
    capture.lecture_mode = maintenant;
    Voiles v = { .max = MAX_VOILES };
    EnumWindows(chercher_voile, (LPARAM)&v);
    // Le bouton du mode, caché une fois la zone choisie, répond encore : « Démarrer » se cherche d'abord
    HWND demarrer = capture.mode == MODE_VIDEO ? voile_de_demarrer(v.voiles, v.nb) : NULL;
    if (demarrer && sur_un_ecran_virtuel(demarrer)) {
        capture.barre_a_ecarter = 0;
        return;
    }
    if (capture.mode == MODE_VIDEO && capture.barre_a_ecarter) {
        if (maintenant - capture.bascule_mode < DELAI_BASCULE_MS)
            return;
        capture.bascule_mode = maintenant;
        capture.barre_a_ecarter--;
        ecarter_la_barre();
        return;
    }
    // Zone tracée au doigt ou au stylet : pas d'appui de souris
    if (demarrer) {
        zone_choisie_ici();
        return;
    }
    // Le voile se ferme : son bouton du mode revient déjà en photo
    if (capture.zone != ZONE_AUCUNE && capture.mode == MODE_VIDEO)
        return;
    ModeCapture mode = lire_mode_capture(v.voiles, v.nb);
    if (mode == MODE_INCONNU)
        return;
    if (mode == capture.mode_voulu) {
        capture.mode = mode;
        capture.mode_voulu = MODE_INCONNU;
    } else if (capture.mode_voulu != MODE_INCONNU) {
        if (maintenant - capture.bascule_mode < DELAI_BASCULE_MS)
            return;
        capture.bascule_mode = maintenant;
        choisir_mode_capture(v.voiles, v.nb, capture.mode_voulu);
    } else if (mode != capture.mode) {
        capture.mode = mode;
        dire_a_l_autre(mode == MODE_VIDEO ? CAPTURE_EN_VIDEO : CAPTURE_EN_PHOTO, capture.numero);
    }
}

static void lancee_ici(void)
{
    static uint32_t numero = 0;
    memset(&capture, 0, sizeof capture);
    capture.numero = capture.numero_croise = ++numero;
    capture.presse_papiers = GetClipboardSequenceNumber();
    capture.par_raccourci = instant_raccourci && GetTickCount64() - instant_raccourci < DELAI_RACCOURCI_MS;
    capture.mode = MODE_PHOTO;
    dire_a_l_autre(CAPTURE_OUVRIR, numero);
    printf("Outil de capture lancé ici%s : ouvert aussi sur l'autre poste\n",
           capture.par_raccourci ? " par son raccourci" : "");
    passer_a(VOILE_OUVERT, 0);
}

static void avancer(void)
{
    ULONGLONG maintenant = GetTickCount64();
    HWND voile;
    // Une nouvelle capture passe avant l'attente de l'image de la précédente
    if (capture.etape != VOILE_DEMANDE && capture.etape != VOILE_OUVERT && maintenant < fin_du_guet &&
        liaison_prete() && voile_ouvert())
        lancee_ici();
    switch (capture.etape) {
    case REPOS:
        break;
    case VOILE_DEMANDE:
        if ((voile = voile_ouvert()) != NULL) {
            printf("Outil de capture lancé sur l'autre poste : ouvert aussi ici en %llu ms\n",
                   maintenant - capture.debut);
            passer_a(VOILE_OUVERT, 0);
            if (capture.a_fermer) {
                fermer_le_voile();
                passer_a(REPOS, 0);
            } else {
                // Lancé par l'Explorateur, il n'a pas le clavier : Échap irait au programme actif
                activer_fenetre(voile);
            }
        } else if (maintenant > capture.limite) {
            printf("Outil de capture lancé sur l'autre poste : pas de voile ici au bout de %d ms\n",
                   DELAI_OUVERTURE_MS);
            passer_a(REPOS, 0);
        }
        break;
    case VOILE_OUVERT:
        if (!voile_ouvert()) {
            dire_a_l_autre(CAPTURE_FERMER, capture.numero);
            if (capture.mode == MODE_VIDEO) {
                enregistrement.etape = DEMARRAGE;
                enregistrement.pour_l_autre = capture.demandee;
                enregistrement.numero = capture.numero;
                enregistrement.presse_papiers = GetClipboardSequenceNumber();
                enregistrement.limite = maintenant + DELAI_DEMARRAGE_MS;
                passer_a(REPOS, 0);
            } else if (capture.demandee) {
                passer_a(PRISE_ATTENDUE, DELAI_PRISE_MS);
            } else {
                passer_a(REPOS, 0);
            }
        } else if (capture.demandee && !liaison_prete()) {
            // L'autre poste ne pourrait plus le fermer
            fermer_le_voile();
            passer_a(REPOS, 0);
        } else {
            guetter_l_appui();
            suivre_le_voile();
        }
        break;
    case PRISE_ATTENDUE:
        if (nouvelle_image(0)) {
            dire_a_l_autre(CAPTURE_IMAGE, capture.numero);
            printf("Capture d'écran faite ici, pour l'autre poste\n");
            passer_a(REPOS, 0);
        } else if (maintenant > capture.limite) {
            passer_a(REPOS, 0);
        }
        break;
    case ANNONCE_ATTENDUE:
        // Capture annulée chez l'autre
        if (maintenant > capture.limite)
            passer_a(REPOS, 0);
        break;
    case IMAGE_ATTENDUE:
        if (nouvelle_image(1)) {
            ranger_image();
            passer_a(REPOS, 0);
        } else if (maintenant > capture.limite) {
            printf("Capture d'écran faite sur l'autre poste : image pas reçue au bout de %d ms\n", DELAI_IMAGE_MS);
            passer_a(REPOS, 0);
        }
        break;
    }
}

// --- La barre d'un enregistrement vidéo

static long long distance(Zone a, Zone b)
{
    long long x = ((long long)a.gauche + a.droite - b.gauche - b.droite) / 2;
    long long y = ((long long)a.haut + a.bas - b.haut - b.bas) / 2;
    return x * x + y * y;
}

// La barre d'un enregistrement vidéo, avec son bouton d'arrêt, s'ouvre sur l'écran enregistré. L'outil interdit d'en
// prendre l'image, pour qu'elle ne soit pas dans la vidéo : l'autre poste ne peut pas la montrer. Ouverte sur un écran
// virtuel, elle est donc posée en haut de l'écran réel le plus proche.
static void ramener_la_barre(void)
{
    DWORD exclusion = WDA_NONE;
    RECT r;
    if (!derniere_montree || !liaison_prete() || !GetWindowDisplayAffinity(derniere_montree, &exclusion) ||
        exclusion == WDA_NONE || !IsWindowVisible(derniere_montree) || !GetWindowRect(derniere_montree, &r))
        return;
    const Positions *pos = positions();
    POINT milieu = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    for (int i = 0; i < pos->nb_virtuels; i++) {
        Zone v = pos->zones_virtuelles[i];
        if (milieu.x < v.gauche || milieu.x >= v.droite || milieu.y < v.haut || milieu.y >= v.bas || !pos->nb_reels)
            continue;
        Zone proche = pos->zones_reelles[0];
        for (int j = 1; j < pos->nb_reels; j++)
            if (distance(pos->zones_reelles[j], v) < distance(proche, v))
                proche = pos->zones_reelles[j];
        int x = (proche.gauche + proche.droite - (r.right - r.left)) / 2;
        int deplacee = SetWindowPos(derniere_montree, NULL, x, proche.haut, 0, 0,
                                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        printf("Enregistrement vidéo sur un écran de l'autre poste : barre d'arrêt %s\n",
               deplacee ? "ramenée sur un écran d'ici" : "impossible à ramener ici");
        // Une seule fois : l'utilisateur peut ensuite la placer où il veut
        derniere_montree = NULL;
        return;
    }
}

// --- Le fil

static void noter_fenetre(HWND fenetre)
{
    if (!est_l_outil(fenetre))
        return;
    if (!est_fenetre_d_outil(fenetre))
        derniere_montree = fenetre;
    fin_du_guet = GetTickCount64() + DELAI_GUET_MS;
}

static void CALLBACK fenetre_montree(HWINEVENTHOOK evenement, DWORD type, HWND fenetre, LONG objet, LONG enfant,
                                     DWORD emetteur, DWORD instant)
{
    (void)evenement, (void)type, (void)emetteur, (void)instant;
    if (objet == OBJID_WINDOW && !enfant && fenetre)
        noter_fenetre(fenetre);
}

static BOOL CALLBACK fenetre_deja_la(HWND fenetre, LPARAM parametre)
{
    (void)parametre;
    if (IsWindowVisible(fenetre))
        noter_fenetre(fenetre);
    return TRUE;
}

static DWORD WINAPI suivre_l_outil(LPVOID parametre)
{
    (void)parametre;
    // Montrée, ou découverte : l'outil garde des fenêtres prêtes, masquées par le bureau
    HWINEVENTHOOK montrees = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, NULL, fenetre_montree, 0, 0,
                                             WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    HWINEVENTHOOK decouvertes = SetWinEventHook(EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED, NULL, fenetre_montree,
                                                0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    EnumWindows(fenetre_deja_la, 0);
    prevenir_du_raccourci_de_capture(raccourci);
    // Pour lire le mode du voile
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    for (;;) {
        HANDLE attentes[2] = { arret, raccourci };
        if (derniere_montree && !IsWindow(derniere_montree))
            derniere_montree = NULL;
        int presse = capture.etape != REPOS || GetTickCount64() < fin_du_guet || outil_masque.limite ||
                     enregistrement.etape == DEMARRAGE;
        DWORD periode = presse                                      ? PERIODE_MS
                        : derniere_montree || enregistrement.etape ? PERIODE_BARRE_MS
                                                                   : INFINITE;
        DWORD r = MsgWaitForMultipleObjects(2, attentes, FALSE, periode, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0)
            break;
        if (r == WAIT_OBJECT_0 + 1)
            instant_raccourci = GetTickCount64();
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (!msg.hwnd && msg.message == MESSAGE_ORDRE)
                traiter_ordre((ActionCapture)msg.wParam, (uint32_t)msg.lParam);
            else
                DispatchMessageW(&msg);
        }
        avancer();
        suivre_l_enregistrement();
        masquer_l_outil();
        ramener_la_barre();
    }
    prevenir_du_raccourci_de_capture(NULL);
    if (capture.demandee && (capture.etape == VOILE_DEMANDE || capture.etape == VOILE_OUVERT))
        fermer_le_voile();
    memset(&capture, 0, sizeof capture);
    memset(&enregistrement, 0, sizeof enregistrement);
    memset(&video, 0, sizeof video);
    demasquer_l_outil(0);
    oublier_mode_capture();
    if (SUCCEEDED(com))
        CoUninitialize();
    UnhookWinEvent(montrees);
    UnhookWinEvent(decouvertes);
    return 0;
}

void recevoir_ordre_de_capture(const uint8_t *contenu, uint32_t longueur)
{
    ActionCapture action;
    uint32_t numero;
    if (!lire_ordre_capture(contenu, longueur, &action, &numero)) {
        InterlockedIncrement(&poste.compteurs.entrees_refusees);
        return;
    }
    if (fil)
        PostThreadMessageW(identifiant_fil, MESSAGE_ORDRE, (WPARAM)action, (LPARAM)numero);
}

int demarrer_capture_outil(void)
{
    arret = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!arret_videos)
        arret_videos = CreateEventW(NULL, TRUE, FALSE, NULL);
    else
        ResetEvent(arret_videos);
    // Gardé ensuite : le crochet du clavier peut encore s'en servir
    if (!raccourci)
        raccourci = CreateEventW(NULL, FALSE, FALSE, NULL);
    fil = arret && raccourci && arret_videos ? CreateThread(NULL, 0, suivre_l_outil, NULL, 0, &identifiant_fil) : NULL;
    return fil != NULL;
}

void arreter_capture_outil(void)
{
    if (!fil)
        return;
    SetEvent(arret_videos);
    SetEvent(arret);
    if (WaitForSingleObject(fil, 5000) == WAIT_OBJECT_0)
        CloseHandle(arret);
    CloseHandle(fil);
    fil = arret = NULL;
    // Une copie en cours s'arrête à la tranche suivante, et efface sa vidéo incomplète
    for (int i = 0; i < 100 && InterlockedCompareExchange(&videos_en_copie, 0, 0); i++)
        Sleep(20);
}
