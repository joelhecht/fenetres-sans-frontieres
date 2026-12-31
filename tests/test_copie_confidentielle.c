// Copie marquée confidentielle par le programme qui la fait (gestionnaire de mots de passe…) : elle est annoncée comme
// telle, et l'autre poste marque la sienne de même. Une copie ordinaire ne l'est jamais.
// Le test se relance dans un espace de Windows à part, qui a son propre presse-papiers : celui de l'utilisateur ne sert pas.
#include "presse_papiers_windows.h"
#include "protocole.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define PORT_ESSAI 47931

static int nb_verifications = 0;
static int nb_echecs = 0;

#define VERIFIER(condition)                                                        \
    do {                                                                           \
        nb_verifications++;                                                        \
        if (!(condition)) {                                                        \
            printf("Échec %s:%d : %s\n", __FILE__, __LINE__, #condition);          \
            nb_echecs++;                                                           \
        }                                                                          \
    } while (0)

static Liaison *ici, *la_bas;
static HWND proprietaire;

static DWORD WINAPI attendre_ici(LPVOID parametre)
{
    (void)parametre;
    char adresse[64];
    ici = guetter_liaison(PORT_ESSAI, 10000, NULL, adresse, sizeof adresse);
    return 0;
}

static DWORD WINAPI recevoir_ici(LPVOID parametre)
{
    (void)parametre;
    uint16_t type;
    const uint8_t *contenu;
    uint32_t longueur;
    while (recevoir_message(ici, &type, &contenu, &longueur))
        recevoir_message_presse_papiers(type, contenu, longueur);
    return 0;
}

static int poser(const WCHAR *format, UINT numero, const void *donnees, size_t taille)
{
    HGLOBAL bloc = GlobalAlloc(GMEM_MOVEABLE, taille);
    if (!bloc)
        return 0;
    memcpy(GlobalLock(bloc), donnees, taille);
    GlobalUnlock(bloc);
    return SetClipboardData(format ? RegisterClipboardFormatW(format) : numero, bloc) != NULL;
}

// Copie un texte, avec cette marque et sa valeur (marque NULL : copie ordinaire)
static int copier(const WCHAR *texte, const WCHAR *marque, DWORD valeur)
{
    if (!OpenClipboard(proprietaire))
        return 0;
    int copie = EmptyClipboard() && poser(NULL, CF_UNICODETEXT, texte, (wcslen(texte) + 1) * sizeof *texte) &&
                (!marque || poser(marque, 0, &valeur, sizeof valeur));
    CloseClipboard();
    return copie;
}

static int attendre_type(uint16_t attendu, const uint8_t **contenu, uint32_t *longueur)
{
    uint16_t type;
    while (recevoir_message(la_bas, &type, contenu, longueur))
        if (type == attendu)
            return 1;
    return 0;
}

// Copie, puis demande le texte comme l'autre poste au moment de coller. confidentielle : ce qui est attendu.
static void essayer(const char *cas, const WCHAR *texte, const WCHAR *marque, DWORD valeur, int confidentielle)
{
    static uint32_t numero_demande = 0;
    const uint8_t *contenu;
    uint32_t longueur;
    AnnoncePressePapiers annonce = { 0 };
    VERIFIER(copier(texte, marque, valeur));
    int recue = attendre_type(MESSAGE_ANNONCE_PRESSE_PAPIERS, &contenu, &longueur) &&
                lire_annonce_presse_papiers(contenu, longueur, &annonce);
    VERIFIER(recue);
    if (!recue)
        return;
    VERIFIER(annonce_contient(&annonce, FORMAT_TEXTE));
    const int marquee = annonce_contient(&annonce, FORMAT_CONFIDENTIEL);

    DemandePressePapiers demande = { annonce.numero, ++numero_demande, FORMAT_TEXTE };
    uint8_t message[TAILLE_MAX_DEMANDE_PRESSE_PAPIERS];
    size_t taille = ecrire_demande_presse_papiers(&demande, message, sizeof message);
    MorceauPressePapiers morceau = { 0 };
    VERIFIER(envoyer_message(la_bas, MESSAGE_DEMANDE_PRESSE_PAPIERS, message, (uint32_t)taille));
    VERIFIER(attendre_type(MESSAGE_CONTENU_PRESSE_PAPIERS, &contenu, &longueur) &&
             lire_contenu_presse_papiers(contenu, longueur, &morceau));
    VERIFIER(morceau.etat == CONTENU_FOURNI);
    printf("%-45s : %s\n", cas, marquee ? "confidentielle" : "ordinaire");
    VERIFIER(marquee == confidentielle);
}

// L'autre poste répond à la demande que fait naître un collage ici
static DWORD WINAPI fournir_la_bas(LPVOID texte)
{
    const uint8_t *contenu;
    uint32_t longueur;
    DemandePressePapiers demande;
    uint8_t message[TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + 64];
    const uint32_t taille = (uint32_t)strlen(texte);
    if (attendre_type(MESSAGE_DEMANDE_PRESSE_PAPIERS, &contenu, &longueur) &&
        lire_demande_presse_papiers(contenu, longueur, &demande)) {
        ecrire_entete_contenu_presse_papiers(demande.numero, CONTENU_FOURNI, taille, 0, message);
        memcpy(message + TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS, texte, taille);
        envoyer_message(la_bas, MESSAGE_CONTENU_PRESSE_PAPIERS, message, TAILLE_ENTETE_CONTENU_PRESSE_PAPIERS + taille);
    }
    return 0;
}

// Présente et nulle, presse-papiers ouvert
static int marque_nulle(const WCHAR *nom)
{
    HANDLE donnees = GetClipboardData(RegisterClipboardFormatW(nom));
    const DWORD *valeur = donnees ? GlobalLock(donnees) : NULL;
    const int nulle = valeur && !*valeur;
    if (valeur)
        GlobalUnlock(donnees);
    return nulle;
}

// Copie faite chez l'autre poste, puis collée ici
static void recevoir_copie(uint32_t numero, char *texte, const WCHAR *attendu, int confidentielle)
{
    AnnoncePressePapiers annonce = { .numero = numero, .nb_formats = 1 + confidentielle,
                                     .formats = { FORMAT_TEXTE, FORMAT_CONFIDENTIEL } };
    uint8_t message[TAILLE_MAX_ANNONCE_PRESSE_PAPIERS];
    const DWORD avant = GetClipboardSequenceNumber();
    size_t taille = ecrire_annonce_presse_papiers(&annonce, message, sizeof message);
    VERIFIER(envoyer_message(la_bas, MESSAGE_ANNONCE_PRESSE_PAPIERS, message, (uint32_t)taille));
    int proposee = 0;
    for (int essai = 0; essai < 100 && !proposee; essai++) {
        // Vider le presse-papiers prévient la fenêtre qui y a copié, et attend qu'elle réponde
        MsgWaitForMultipleObjects(0, NULL, FALSE, 20, QS_ALLINPUT);
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        if (GetClipboardSequenceNumber() == avant || !OpenClipboard(proprietaire))
            continue;
        proposee = IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;
        if (!proposee)
            CloseClipboard();
    }
    VERIFIER(proposee);
    if (!proposee)
        return;
    static const WCHAR *const MARQUES[] = { L"ExcludeClipboardContentFromMonitorProcessing", L"Clipboard Viewer Ignore",
                                            L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard" };
    int marques = 0;
    for (int i = 0; i < (int)_countof(MARQUES); i++)
        marques += marque_nulle(MARQUES[i]);
    HANDLE autre = CreateThread(NULL, 0, fournir_la_bas, texte, 0, NULL);
    HANDLE donnees = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *colle = donnees ? GlobalLock(donnees) : NULL;
    VERIFIER(colle && wcscmp(colle, attendu) == 0);
    if (colle)
        GlobalUnlock(donnees);
    CloseClipboard();
    WaitForSingleObject(autre, INFINITE);
    CloseHandle(autre);
    printf("Copie %s de l'autre poste : collée ici, %d marque(s) sur 4\n", confidentielle ? "confidentielle" : "ordinaire",
           marques);
    VERIFIER(marques == (confidentielle ? 4 : 0));
}

static int essayer_ici(void)
{
    proprietaire = CreateWindowExW(0, L"Static", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    VERIFIER(proprietaire != NULL);
    VERIFIER(demarrer_reseau());
    ecouter_ce_poste_seulement();
    HANDLE attente = CreateThread(NULL, 0, attendre_ici, NULL, 0, NULL);
    for (int k = 0; k < 5 && !la_bas; k++)
        la_bas = tenter_liaison("127.0.0.1", PORT_ESSAI, 2000);
    WaitForSingleObject(attente, INFINITE);
    CloseHandle(attente);
    VERIFIER(ici && la_bas);
    if (ici && la_bas) {
        surveiller_silence(la_bas, 5000);
        HANDLE reception = CreateThread(NULL, 0, recevoir_ici, NULL, 0, NULL);
        // Sans nom d'autre poste, aucun dossier de fichiers à la demande
        VERIFIER(demarrer_presse_papiers(ici, ""));
        essayer("Copie ordinaire", L"bonjour", NULL, 0, 0);
        essayer("ExcludeClipboardContentFromMonitorProcessing", L"secret 1", L"ExcludeClipboardContentFromMonitorProcessing",
                0, 1);
        essayer("Clipboard Viewer Ignore", L"secret 2", L"Clipboard Viewer Ignore", 0, 1);
        essayer("CanUploadToCloudClipboard = 0", L"secret 3", L"CanUploadToCloudClipboard", 0, 1);
        essayer("CanIncludeInClipboardHistory = 0", L"secret 4", L"CanIncludeInClipboardHistory", 0, 1);
        essayer("CanUploadToCloudClipboard = 1", L"permis 1", L"CanUploadToCloudClipboard", 1, 0);
        essayer("CanIncludeInClipboardHistory = 1", L"permis 2", L"CanIncludeInClipboardHistory", 1, 0);
        essayer("Copie ordinaire, après les autres", L"au revoir", NULL, 0, 0);
        recevoir_copie(1, "texte de là-bas", L"texte de là-bas", 0);
        recevoir_copie(2, "secret de là-bas", L"secret de là-bas", 1);
        // Même en gardant le contenu de l'autre poste, et déjà collé, un secret ne reste pas après l'arrêt
        arreter_presse_papiers(1);
        VERIFIER(!IsClipboardFormatAvailable(CF_UNICODETEXT));
        couper_liaison(ici);
        couper_liaison(la_bas);
        VERIFIER(WaitForSingleObject(reception, 5000) == WAIT_OBJECT_0);
        CloseHandle(reception);
        fermer_liaison(ici);
        fermer_liaison(la_bas);
    }
    DestroyWindow(proprietaire);
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}

static int relancer_a_part(void)
{
    HWINSTA la_mienne = GetProcessWindowStation();
    HWINSTA a_part = CreateWindowStationW(NULL, 0, GENERIC_ALL, NULL);
    WCHAR nom[128], bureau[160], programme[MAX_PATH], ligne[MAX_PATH + 16];
    if (!a_part || !SetProcessWindowStation(a_part) ||
        !CreateDesktopW(L"Default", NULL, NULL, 0, GENERIC_ALL, NULL) ||
        !GetUserObjectInformationW(a_part, UOI_NAME, nom, sizeof nom, NULL)) {
        printf("Espace de Windows à part impossible (erreur %lu)\n", GetLastError());
        return 1;
    }
    SetProcessWindowStation(la_mienne);
    swprintf(bureau, _countof(bureau), L"%ls\\Default", nom);
    GetModuleFileNameW(NULL, programme, MAX_PATH);
    swprintf(ligne, _countof(ligne), L"\"%ls\" ici", programme);
    STARTUPINFOW demarrage = { .cb = sizeof demarrage, .lpDesktop = bureau };
    PROCESS_INFORMATION p;
    if (!CreateProcessW(programme, ligne, NULL, NULL, TRUE, 0, NULL, NULL, &demarrage, &p)) {
        printf("Relance impossible (erreur %lu)\n", GetLastError());
        return 1;
    }
    DWORD code = 1;
    if (WaitForSingleObject(p.hProcess, 60000) != WAIT_OBJECT_0)
        TerminateProcess(p.hProcess, 1);
    else
        GetExitCodeProcess(p.hProcess, &code);
    CloseHandle(p.hThread);
    CloseHandle(p.hProcess);
    return (int)code;
}

int main(int argc, char **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    return argc > 1 && strcmp(argv[1], "ici") == 0 ? essayer_ici() : relancer_a_part();
}
