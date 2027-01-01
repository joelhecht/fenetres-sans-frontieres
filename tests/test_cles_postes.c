// Tests des clés gardées sur le poste, dans des dossiers temporaires : hasard, identité créée puis relue, protégée et
// jamais écrasée quand elle est illisible ; postes appairés et réglages enregistrés puis relus. Le tout pour le
// rangement de l'utilisateur, puis pour celui de la machine (dossier réservé), qui demande un lancement en
// administrateur ; un dossier de la machine aux droits ordinaires doit être jugé douteux.
#include "cles_windows.h"

#include <aclapi.h>

#include <stdio.h>
#include <string.h>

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

static Rangement rangement;

static size_t lire_fichier(const WCHAR *nom, uint8_t *tampon, size_t taille)
{
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\%ls", rangement.dossier, nom);
    FILE *f = NULL;
    if (_wfopen_s(&f, chemin, L"rb") || !f)
        return 0;
    size_t lus = fread(tampon, 1, taille, f);
    fclose(f);
    return lus;
}

static void ecrire_fichier(const WCHAR *nom, const void *contenu, size_t taille)
{
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\%ls", rangement.dossier, nom);
    FILE *f = NULL;
    if (_wfopen_s(&f, chemin, L"wb") || !f)
        return;
    fwrite(contenu, 1, taille, f);
    fclose(f);
}

static int existe(const WCHAR *nom)
{
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\%ls", rangement.dossier, nom);
    return GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES;
}

static int contient(const uint8_t *texte, size_t taille, const uint8_t *motif, size_t taille_motif)
{
    for (size_t k = 0; k + taille_motif <= taille; k++)
        if (memcmp(texte + k, motif, taille_motif) == 0)
            return 1;
    return 0;
}

static int lance_en_administrateur(void)
{
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD taille = sizeof sid;
    BOOL membre = FALSE;
    return CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, sid, &taille) &&
           CheckTokenMembership(NULL, sid, &membre) && membre;
}

static void tester_hasard(void)
{
    uint8_t a[32], b[32];
    VERIFIER(tirer_hasard(a, sizeof a) && tirer_hasard(b, sizeof b));
    VERIFIER(memcmp(a, b, sizeof a) != 0);
    Rangement defaut;
    VERIFIER(rangement_utilisateur(&defaut) && !defaut.machine && wcsstr(defaut.dossier, L"\\PartageFenetres") &&
             wcsstr(defaut.dossier, L"Local"));
    VERIFIER(rangement_machine(&defaut) && defaut.machine && wcsstr(defaut.dossier, L"\\PartageFenetres") &&
             !wcsstr(defaut.dossier, L"Users"));
    char date[TAILLE_DATE];
    date_du_jour(date);
    VERIFIER(strlen(date) == 10 && date[4] == '-' && date[7] == '-');
}

static void tester_identite(void)
{
    IdentitePoste creee, relue, autre;
    // Premier lancement : dossier créé, identité créée
    VERIFIER(charger_ou_creer_identite(&rangement, &creee) == IDENTITE_CREEE);
    VERIFIER(charger_ou_creer_identite(&rangement, &relue) == IDENTITE_CHARGEE);
    VERIFIER(memcmp(&creee, &relue, sizeof creee) == 0);

    // La clé privée n'apparaît pas en clair dans le fichier
    static uint8_t contenu[4096], contenu_apres[4096];
    size_t taille = lire_fichier(L"identite.cle", contenu, sizeof contenu);
    VERIFIER(taille > TAILLE_CLE);
    VERIFIER(!contient(contenu, taille, creee.privee, TAILLE_CLE));
    VERIFIER(!existe(L"identite.cle.tmp"));

    // Fichier abîmé : illisible, et laissé tel quel
    contenu[taille / 2] ^= 0x55;
    ecrire_fichier(L"identite.cle", contenu, taille);
    VERIFIER(charger_ou_creer_identite(&rangement, &autre) == IDENTITE_ILLISIBLE);
    VERIFIER(lire_fichier(L"identite.cle", contenu_apres, sizeof contenu_apres) == taille);
    VERIFIER(memcmp(contenu, contenu_apres, taille) == 0);
    // Fichier vide : illisible aussi
    ecrire_fichier(L"identite.cle", "", 0);
    VERIFIER(charger_ou_creer_identite(&rangement, &autre) == IDENTITE_ILLISIBLE);
    // Fichier trop gros pour être lu : illisible, et laissé tel quel
    static uint8_t gros[70000];
    memset(gros, 0x5A, sizeof gros);
    ecrire_fichier(L"identite.cle", gros, sizeof gros);
    VERIFIER(charger_ou_creer_identite(&rangement, &autre) == IDENTITE_ILLISIBLE);
    VERIFIER(lire_fichier(L"identite.cle", contenu, sizeof contenu) == sizeof contenu && contenu[0] == 0x5A);

    // Nouvelle identité sur demande : différente, puis relue
    VERIFIER(recreer_identite(&rangement, &autre) == IDENTITE_CREEE);
    VERIFIER(memcmp(autre.publique, creee.publique, TAILLE_CLE) != 0);
    VERIFIER(charger_ou_creer_identite(&rangement, &relue) == IDENTITE_CHARGEE);
    VERIFIER(memcmp(&autre, &relue, sizeof autre) == 0);
}

static void tester_postes(void)
{
    static PostesAppaires liste, relue;
    int ligne = -1;
    // Fichier absent : liste vide
    VERIFIER(charger_postes_appaires(&rangement, &liste, &ligne) && liste.nombre == 0);

    uint8_t cle[TAILLE_CLE];
    VERIFIER(tirer_hasard(cle, sizeof cle));
    VERIFIER(ajouter_poste_appaire(&liste, cle, "Poste de Joël", "2026-11-22"));
    VERIFIER(enregistrer_postes_appaires(&rangement, &liste));
    VERIFIER(!existe(L"postes_appaires.txt.tmp"));
    VERIFIER(charger_postes_appaires(&rangement, &relue, &ligne));
    VERIFIER(relue.nombre == 1 && memcmp(&relue.postes[0], &liste.postes[0], sizeof(PosteAppaire)) == 0);

    // Réécriture : remplace l'ancien contenu
    VERIFIER(ajouter_poste_appaire(&liste, cle, "Surface", "2026-11-23"));
    VERIFIER(enregistrer_postes_appaires(&rangement, &liste));
    VERIFIER(charger_postes_appaires(&rangement, &relue, &ligne) && relue.nombre == 1);
    VERIFIER(strcmp(relue.postes[0].nom, "Surface") == 0);

    // Fichier mal formé : refusé, avec la ligne en cause
    const char *abime = "# commentaire\nn'importe quoi\n";
    ecrire_fichier(L"postes_appaires.txt", abime, strlen(abime));
    VERIFIER(!charger_postes_appaires(&rangement, &relue, &ligne) && ligne == 2);
}

static void tester_reglages(void)
{
    Reglages reglages = {"pc-fixe", COTE_GAUCHE}, relus;
    int ligne = -1;
    // Fichier absent : réglages vides
    VERIFIER(charger_reglages(&rangement, &relus, &ligne) && relus.adresse[0] == 0 && relus.cote == COTE_NON_PRECISE);
    VERIFIER(enregistrer_reglages(&rangement, &reglages));
    VERIFIER(!existe(L"reglages.txt.tmp"));
    VERIFIER(charger_reglages(&rangement, &relus, &ligne) && memcmp(&reglages, &relus, sizeof relus) == 0);
    // Adresse qui ne se relirait pas : rien n'est écrit, l'ancien fichier reste
    Reglages espace = {"pc 2016", COTE_DROITE};
    VERIFIER(!enregistrer_reglages(&rangement, &espace));
    VERIFIER(charger_reglages(&rangement, &relus, &ligne) && strcmp(relus.adresse, "pc-fixe") == 0);
    // Fichier mal formé : refusé, avec la ligne en cause
    const char *abime = "adresse=pc-fixe\r\ncote=devant\r\n";
    ecrire_fichier(L"reglages.txt", abime, strlen(abime));
    VERIFIER(!charger_reglages(&rangement, &relus, &ligne) && ligne == 2 && relus.adresse[0] == 0);
}

static void supprimer_dossier(void)
{
    const WCHAR *noms[] = {L"identite.cle", L"identite.cle.tmp", L"postes_appaires.txt", L"postes_appaires.txt.tmp",
                           L"reglages.txt", L"reglages.txt.tmp", L"postes_refuses.txt"};
    for (size_t k = 0; k < sizeof noms / sizeof noms[0]; k++) {
        WCHAR chemin[MAX_PATH];
        swprintf(chemin, MAX_PATH, L"%ls\\%ls", rangement.dossier, noms[k]);
        DeleteFileW(chemin);
    }
    RemoveDirectoryW(rangement.dossier);
    VERIFIER(GetFileAttributesW(rangement.dossier) == INVALID_FILE_ATTRIBUTES);
}

static void nommer_dossier(const WCHAR *temporaire, const WCHAR *genre, int machine)
{
    swprintf(rangement.dossier, MAX_PATH, L"%lsessai_cles_%ls_%lu_%lu", temporaire, genre, GetCurrentProcessId(),
             GetTickCount());
    rangement.machine = machine;
}

// Les fichiers créés dans le dossier de la machine en reçoivent les droits, sans rien d'autre
static int fichier_reserve(const WCHAR *nom)
{
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\%ls", rangement.dossier, nom);
    PACL droits = NULL;
    PSECURITY_DESCRIPTOR descripteur = NULL;
    if (GetNamedSecurityInfoW(chemin, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &droits, NULL,
                              &descripteur) != ERROR_SUCCESS)
        return 0;
    int reserve = droits != NULL;
    for (DWORD k = 0; reserve && k < droits->AceCount; k++) {
        ACCESS_ALLOWED_ACE *entree;
        reserve = GetAce(droits, k, (void **)&entree) && entree->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
                  (IsWellKnownSid((PSID)&entree->SidStart, WinLocalSystemSid) ||
                   IsWellKnownSid((PSID)&entree->SidStart, WinBuiltinAdministratorsSid));
    }
    LocalFree(descripteur);
    return reserve;
}

// Copies pour le panneau : lisibles par les sessions ouvertes, jamais modifiables par elles, et sans l'identité
static void tester_copies(void)
{
    const Rangement machine = rangement;
    Rangement copies;
    PostesAppaires liste, relue;
    Reglages reglages, relus;
    int ligne;
    dossier_des_copies(&machine, &copies);
    memset(&liste, 0, sizeof liste);
    memset(&reglages, 0, sizeof reglages);
    const uint8_t cle[TAILLE_CLE] = { 1 };
    VERIFIER(ajouter_poste_appaire(&liste, cle, "Surface", "2026-11-23") && enregistrer_postes_appaires(&machine, &liste) &&
             enregistrer_reglages(&machine, &reglages));
    VERIFIER(charger_postes_appaires(&machine, &liste, &ligne) && charger_postes_appaires(&copies, &relue, &ligne) &&
             liste.nombre == 1 && relue.nombre == 1);
    // Refaites au lancement du partage
    WCHAR chemin[MAX_PATH];
    swprintf(chemin, MAX_PATH, L"%ls\\reglages.txt", copies.dossier);
    VERIFIER(DeleteFileW(chemin));
    publier_copies(&machine);
    VERIFIER(charger_reglages(&machine, &reglages, &ligne) && charger_reglages(&copies, &relus, &ligne) &&
             memcmp(&reglages, &relus, sizeof reglages) == 0);

    PACL droits = NULL;
    PSECURITY_DESCRIPTOR descripteur = NULL;
    BYTE interactifs[SECURITY_MAX_SID_SIZE];
    DWORD taille = sizeof interactifs;
    ACCESS_MASK permis = 0;
    int autres = 0;
    CreateWellKnownSid(WinInteractiveSid, NULL, interactifs, &taille);
    VERIFIER(GetNamedSecurityInfoW(chemin, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &droits, NULL,
                                   &descripteur) == ERROR_SUCCESS);
    for (DWORD k = 0; droits && k < droits->AceCount; k++) {
        ACCESS_ALLOWED_ACE *entree;
        if (!GetAce(droits, k, (void **)&entree))
            continue;
        PSID sid = (PSID)&entree->SidStart;
        if (EqualSid(sid, interactifs))
            permis |= entree->Mask;
        else if (!IsWellKnownSid(sid, WinLocalSystemSid) && !IsWellKnownSid(sid, WinBuiltinAdministratorsSid))
            autres++;
    }
    VERIFIER(permis == FILE_GENERIC_READ && !autres);
    if (descripteur)
        LocalFree(descripteur);

    rangement = copies;
    VERIFIER(!existe(L"identite.cle"));
    supprimer_dossier();
    rangement = machine;
}

// Ajoute un droit au dossier, comme l'Explorateur quand on clique sur « Continuer » pour l'ouvrir
static int ajouter_un_droit(const WCHAR *compte, DWORD droits)
{
    PACL anciens = NULL, nouveaux = NULL;
    PSECURITY_DESCRIPTOR descripteur = NULL;
    EXPLICIT_ACCESSW ajout;
    BuildExplicitAccessWithNameW(&ajout, (WCHAR *)compte, droits, GRANT_ACCESS, SUB_CONTAINERS_AND_OBJECTS_INHERIT);
    int fait = GetNamedSecurityInfoW(rangement.dossier, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &anciens, NULL,
                                     &descripteur) == ERROR_SUCCESS &&
               SetEntriesInAclW(1, &ajout, anciens, &nouveaux) == ERROR_SUCCESS &&
               SetNamedSecurityInfoW(rangement.dossier, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, nouveaux,
                                     NULL) == ERROR_SUCCESS;
    LocalFree(nouveaux);
    LocalFree(descripteur);
    return fait;
}

// Une lecture en trop n'a rien pu changer au dossier : retirée. Une écriture : dossier refusé, et laissé tel quel.
static void tester_droits_ajoutes(void)
{
    WCHAR compte[256];
    DWORD taille = ARRAYSIZE(compte);
    VERIFIER(GetUserNameW(compte, &taille));
    VERIFIER(ajouter_un_droit(compte, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE) && !fichier_reserve(L"reglages.txt"));
    VERIFIER(!droit_de_lecture_retire());
    VERIFIER(preparer_rangement(&rangement) == RANGEMENT_PRET && droit_de_lecture_retire());
    VERIFIER(fichier_reserve(L"reglages.txt") && fichier_reserve(L"identite.cle"));
    VERIFIER(ajouter_un_droit(compte, FILE_GENERIC_READ | FILE_ADD_FILE));
    VERIFIER(preparer_rangement(&rangement) == RANGEMENT_DOUTEUX);
    VERIFIER(preparer_rangement(&rangement) == RANGEMENT_DOUTEUX);
}

int main(void)
{
    WCHAR temporaire[MAX_PATH];
    GetTempPathW(MAX_PATH, temporaire);
    tester_hasard();

    nommer_dossier(temporaire, L"utilisateur", 0);
    VERIFIER(preparer_rangement(&rangement) == RANGEMENT_PRET);
    tester_identite();
    tester_postes();
    tester_reglages();
    supprimer_dossier();

    // Dossier de la machine créé à l'avance avec les droits ordinaires (ceux du dossier temporaire) : douteux, et
    // laissé tel quel
    nommer_dossier(temporaire, L"douteux", 1);
    VERIFIER(CreateDirectoryW(rangement.dossier, NULL));
    VERIFIER(preparer_rangement(&rangement) == RANGEMENT_DOUTEUX);
    VERIFIER(preparer_rangement(&rangement) == RANGEMENT_DOUTEUX);
    supprimer_dossier();

    if (lance_en_administrateur()) {
        nommer_dossier(temporaire, L"machine", 1);
        VERIFIER(preparer_rangement(&rangement) == RANGEMENT_PRET);
        VERIFIER(preparer_rangement(&rangement) == RANGEMENT_PRET);
        tester_identite();
        tester_postes();
        tester_reglages();
        VERIFIER(fichier_reserve(L"identite.cle") && fichier_reserve(L"postes_appaires.txt") &&
                 fichier_reserve(L"reglages.txt"));
        tester_copies();
        tester_droits_ajoutes();
        supprimer_dossier();
    } else {
        printf("Rangement de la machine non essayé : lancer le test en administrateur\n");
    }

    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
