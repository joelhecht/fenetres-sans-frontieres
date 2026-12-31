// Outil de signature des paquets de mise à jour : crée les clés, signe un paquet, et contrôle un paquet signé comme le
// fera le programme du partage (paquet_signe.h).
//
//   signer_paquet creer-cle <clé privée>
//       Crée une paire de clés. Le fichier est protégé par un mot de passe demandé deux fois ;
//       la clé publique est écrite à l'écran, pour source/commun/cles_du_projet.c.
//       Le fichier est refusé dans un dépôt git, et jamais remplacé.
//   signer_paquet cle-publique <clé privée>
//   signer_paquet signer <paquet> --cle <clé privée> --version a.b.c --protocole <numéro> --systeme windows|linux
//                 --processeur x64|arm64 --systeme-minimal a.b.c [--nom-systeme "Windows 11 24H2"]
//                 [--arguments "<arguments de lancement>"]
//       Écrit <paquet>.descriptif, en remplaçant l'ancien.
//   signer_paquet verifier <paquet> [--cle-publique <64 chiffres hexadécimaux>]…
//       Contrôle avec les clés données, ou avec celles du projet. Renvoie 0 si ce poste pourrait installer le paquet.
//
// Le mot de passe se tape dans la console, sans s'afficher.
// Avec --mot-de-passe-entree, il est lu sur l'entrée standard, en UTF-8 (essais).
#include <winsock2.h>
#include <windows.h>

#include <locale.h>
#include <share.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cle_privee.h"
#include "cles_windows.h"
#include "mise_a_jour.h"
#include "paquet_signe.h"
#include "protocole.h"

#define TAILLE_MIN_MOT_DE_PASSE 12
#define TAILLE_MAX_MOT_DE_PASSE 1024
#define MAX_CLES 8

static int mot_de_passe_sur_entree;

static DWORD mode_console;

static BOOL WINAPI sur_interruption(DWORD cause)
{
    (void)cause;
    // Sans cela, la console resterait sans affichage de la frappe après Ctrl + C
    SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), mode_console);
    return FALSE;
}

static int lire_console(char *mot_de_passe)
{
    HANDLE entree = GetStdHandle(STD_INPUT_HANDLE);
    if (!GetConsoleMode(entree, &mode_console)) {
        fprintf(stderr, "Le mot de passe se tape dans une vraie console\n");
        return 0;
    }
    WCHAR frappe[TAILLE_MAX_MOT_DE_PASSE / 4];
    DWORD lus = 0;
    SetConsoleCtrlHandler(sur_interruption, TRUE);
    SetConsoleMode(entree, ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
    BOOL reussi = ReadConsoleW(entree, frappe, ARRAYSIZE(frappe), &lus, NULL);
    SetConsoleMode(entree, mode_console);
    SetConsoleCtrlHandler(sur_interruption, FALSE);
    fprintf(stderr, "\n");
    int taille = 0;
    // Une ligne sans sa fin est trop longue : la suite ne doit pas partir vers l'interpréteur de commandes
    if (!reussi || lus < 2 || frappe[lus - 1] != L'\n') {
        FlushConsoleInputBuffer(entree);
    } else {
        taille = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, frappe, (int)lus - 2, mot_de_passe,
                                     TAILLE_MAX_MOT_DE_PASSE - 1, NULL, NULL);
        mot_de_passe[taille] = '\0';
    }
    SecureZeroMemory(frappe, sizeof frappe);
    return taille > 0;
}

static int demander_mot_de_passe(const char *invite, char mot_de_passe[TAILLE_MAX_MOT_DE_PASSE])
{
    if (!mot_de_passe_sur_entree) {
        fprintf(stderr, "%s : ", invite);
        return lire_console(mot_de_passe);
    }
    if (!fgets(mot_de_passe, TAILLE_MAX_MOT_DE_PASSE, stdin))
        return 0;
    mot_de_passe[strcspn(mot_de_passe, "\r\n")] = '\0';
    return mot_de_passe[0] != '\0';
}

static int nombre_caracteres(const char *utf8)
{
    int nombre = 0;
    for (; *utf8; utf8++)
        nombre += (*utf8 & 0xC0) != 0x80;
    return nombre;
}

// Le fichier serait-il dans un dépôt git, d'où il pourrait partir sur GitHub ?
static int dans_un_depot(const WCHAR *chemin)
{
    WCHAR dossier[MAX_PATH], essai[MAX_PATH + 8];
    DWORD taille = GetFullPathNameW(chemin, MAX_PATH, dossier, NULL);
    // Un chemin trop long n'est pas examiné : il est refusé aussi
    if (!taille || taille >= MAX_PATH)
        return 1;
    for (WCHAR *fin = wcsrchr(dossier, L'\\'); fin; fin = wcsrchr(dossier, L'\\')) {
        *fin = L'\0';
        swprintf_s(essai, ARRAYSIZE(essai), L"%s\\.git", dossier);
        if (GetFileAttributesW(essai) != INVALID_FILE_ATTRIBUTES)
            return 1;
    }
    return 0;
}

static int ecrire_fichier(const WCHAR *chemin, DWORD creation, const uint8_t *octets, size_t taille)
{
    HANDLE fichier = CreateFileW(chemin, GENERIC_WRITE, 0, NULL, creation, FILE_ATTRIBUTE_NORMAL, NULL);
    if (fichier == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_EXISTS)
            fprintf(stderr, "%ls existe déjà : il n'est pas remplacé\n", chemin);
        else
            fprintf(stderr, "Écriture de %ls impossible (erreur %lu)\n", chemin, GetLastError());
        return 0;
    }
    DWORD ecrits = 0;
    int reussi = WriteFile(fichier, octets, (DWORD)taille, &ecrits, NULL) && ecrits == taille;
    reussi = FlushFileBuffers(fichier) && reussi;
    reussi = CloseHandle(fichier) && reussi;
    if (!reussi)
        fprintf(stderr, "Écriture de %ls incomplète\n", chemin);
    return reussi;
}

// Renvoie la taille lue, ou 0 après l'avoir dit : fichier absent, vide ou plus grand que le tampon
static size_t lire_petit_fichier(const WCHAR *chemin, uint8_t *tampon, size_t capacite)
{
    FILE *fichier;
    if (_wfopen_s(&fichier, chemin, L"rb") != 0) {
        fprintf(stderr, "Lecture de %ls impossible\n", chemin);
        return 0;
    }
    size_t taille = fread(tampon, 1, capacite, fichier);
    int trop_grand = taille == capacite && fgetc(fichier) != EOF;
    fclose(fichier);
    if (!taille || trop_grand) {
        fprintf(stderr, "%ls : %s\n", chemin, taille ? "fichier trop grand" : "fichier vide");
        return 0;
    }
    return taille;
}

static int lire_paquet(void *contexte, uint8_t *tampon, int taille)
{
    FILE *fichier = contexte;
    size_t lus = fread(tampon, 1, (size_t)taille, fichier);
    return ferror(fichier) ? -1 : (int)lus;
}

static FILE *ouvrir_paquet(const WCHAR *chemin)
{
    // Personne ne doit écrire dans le paquet pendant sa lecture
    FILE *fichier = _wfsopen(chemin, L"rb", _SH_DENYWR);
    if (!fichier)
        fprintf(stderr, "Lecture du paquet %ls impossible\n", chemin);
    return fichier;
}

static void montrer_cle_publique(const ClePublique *cle)
{
    printf("Clé publique : ");
    for (int k = 0; k < TAILLE_CLE_PUBLIQUE; k++)
        printf("%02x", cle->octets[k]);
    printf("\nPour source/commun/cles_du_projet.c :\n    { { ");
    for (int k = 0; k < TAILLE_CLE_PUBLIQUE; k++)
        printf("0x%02x,%s", cle->octets[k], k == TAILLE_CLE_PUBLIQUE - 1 ? " " : k % 16 == 15 ? "\n        " : " ");
    printf("} },\n");
}

static int creer_cle(const WCHAR *chemin)
{
    if (dans_un_depot(chemin)) {
        fprintf(stderr, "Clé refusée ici : %ls est dans un dépôt git, d'où elle pourrait être publiée\n", chemin);
        return 1;
    }
    if (GetFileAttributesW(chemin) != INVALID_FILE_ATTRIBUTES) {
        fprintf(stderr, "%ls existe déjà : il n'est pas remplacé\n", chemin);
        return 1;
    }
    char mot_de_passe[TAILLE_MAX_MOT_DE_PASSE] = "", confirmation[TAILLE_MAX_MOT_DE_PASSE] = "";
    uint8_t alea[TAILLE_ALEA_CLE], fichier[TAILLE_FICHIER_CLE];
    ClePublique publique;
    int cree = 0;
    if (!demander_mot_de_passe("Mot de passe de la clé", mot_de_passe) ||
        nombre_caracteres(mot_de_passe) < TAILLE_MIN_MOT_DE_PASSE)
        fprintf(stderr, "Mot de passe refusé : au moins %d caractères, une phrase par exemple\n",
                TAILLE_MIN_MOT_DE_PASSE);
    else if (!demander_mot_de_passe("Le même, une seconde fois", confirmation) || strcmp(mot_de_passe, confirmation))
        fprintf(stderr, "Les deux mots de passe diffèrent\n");
    else if (!tirer_hasard(alea, sizeof alea) ||
             !creer_cle_privee(alea, mot_de_passe, COUT_HABITUEL, fichier, &publique))
        fprintf(stderr, "Clé impossible à créer : hasard ou mémoire indisponible\n");
    else
        cree = ecrire_fichier(chemin, CREATE_NEW, fichier, sizeof fichier);
    SecureZeroMemory(alea, sizeof alea);
    SecureZeroMemory(mot_de_passe, sizeof mot_de_passe);
    SecureZeroMemory(confirmation, sizeof confirmation);
    if (!cree)
        return 1;
    printf("Clé privée écrite dans %ls\n", chemin);
    montrer_cle_publique(&publique);
    return 0;
}

static int ouvrir_cle(const WCHAR *chemin, ClesSignature *cles)
{
    uint8_t fichier[TAILLE_FICHIER_CLE];
    size_t taille = lire_petit_fichier(chemin, fichier, sizeof fichier);
    if (!taille)
        return 0;
    char mot_de_passe[TAILLE_MAX_MOT_DE_PASSE] = "";
    if (!demander_mot_de_passe("Mot de passe de la clé", mot_de_passe)) {
        fprintf(stderr, "Pas de mot de passe\n");
        return 0;
    }
    OuvertureCle ouverture = ouvrir_cle_privee(fichier, taille, mot_de_passe, cles);
    SecureZeroMemory(mot_de_passe, sizeof mot_de_passe);
    if (ouverture == CLE_FICHIER_INCONNU)
        fprintf(stderr, "%ls n'est pas une clé privée de signature\n", chemin);
    else if (ouverture == CLE_REFUSEE)
        fprintf(stderr, "Mauvais mot de passe, ou fichier de clé abîmé\n");
    else if (ouverture == CLE_SANS_MEMOIRE)
        fprintf(stderr, "Mémoire insuffisante pour ouvrir la clé\n");
    return ouverture == CLE_OUVERTE;
}

static int afficher_cle_publique(const WCHAR *chemin)
{
    ClesSignature cles;
    if (!ouvrir_cle(chemin, &cles))
        return 1;
    montrer_cle_publique(&cles.publique);
    effacer_cles(&cles);
    return 0;
}

static int lire_trois_nombres(const WCHAR *texte, uint16_t *a, uint16_t *b, uint16_t *c)
{
    uint16_t *nombres[3] = { a, b, c };
    for (int k = 0; k < 3; k++) {
        WCHAR *fin;
        unsigned long valeur = wcstoul(texte, &fin, 10);
        if (*texte < L'0' || *texte > L'9' || valeur > UINT16_MAX || *fin != (k < 2 ? L'.' : L'\0'))
            return 0;
        *nombres[k] = (uint16_t)valeur;
        texte = fin + 1;
    }
    return 1;
}

static void montrer_descriptif(const DescriptifPaquet *d)
{
    char programme[TAILLE_TEXTE_FICHE];
    decrire_fiche(&d->fiche, programme);
    printf("Programme : %s, protocole %u\n", programme, d->protocole);
    printf("Système minimal : %u.%u.%u « %s » ; taille %u octets ; arguments « %s »\n", d->systeme_minimal.majeure,
           d->systeme_minimal.mineure, d->systeme_minimal.construction, d->nom_systeme, d->taille, d->arguments);
}

static int signer(const WCHAR *paquet, const WCHAR *chemin_cle, DescriptifPaquet *d)
{
    FILE *fichier = ouvrir_paquet(paquet);
    if (!fichier)
        return 1;
    int lu = calculer_empreinte(lire_paquet, fichier, &d->taille, d->empreinte);
    fclose(fichier);
    if (!lu) {
        fprintf(stderr, "Paquet vide, illisible ou de plus de %u octets\n", TAILLE_MAX_PAQUET);
        return 1;
    }
    uint8_t descriptif[TAILLE_MAX_DESCRIPTIF], signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    size_t taille = ecrire_descriptif(d, descriptif);
    if (!taille) {
        fprintf(stderr, "Descriptif refusé : arguments de lancement mal formés\n");
        return 1;
    }
    ClesSignature cles;
    if (!ouvrir_cle(chemin_cle, &cles))
        return 1;
    ClePublique publique = cles.publique;
    taille = signer_descriptif(&cles, descriptif, taille, signe);
    effacer_cles(&cles);
    // Relu comme le fera l'autre poste, avant d'être écrit
    DescriptifPaquet relu;
    if (lire_descriptif_signe(signe, taille, &publique, 1, &relu) != PAQUET_ACCEPTE) {
        fprintf(stderr, "Le descriptif signé ne se relit pas : rien n'est écrit\n");
        return 1;
    }
    WCHAR sortie[MAX_PATH + 16];
    if (swprintf(sortie, ARRAYSIZE(sortie), L"%ls.descriptif", paquet) < 0 ||
        !ecrire_fichier(sortie, CREATE_ALWAYS, signe, taille))
        return 1;
    montrer_descriptif(&relu);
    int connue = 0;
    for (int k = 0; k < NB_CLES_DU_PROJET; k++)
        connue |= memcmp(&publique, &CLES_DU_PROJET[k], sizeof publique) == 0;
    printf("Signé dans %ls\n", sortie);
    if (!connue)
        printf("Attention : cette clé n'est pas dans source/commun/cles_du_projet.c, aucun poste ne l'acceptera\n");
    return 0;
}

static int verifier(const WCHAR *paquet, const ClePublique *cles, int nb_cles)
{
    WCHAR chemin[MAX_PATH + 16];
    uint8_t signe[TAILLE_MAX_DESCRIPTIF_SIGNE];
    if (swprintf(chemin, ARRAYSIZE(chemin), L"%ls.descriptif", paquet) < 0)
        return 1;
    size_t taille = lire_petit_fichier(chemin, signe, sizeof signe);
    DescriptifPaquet descriptif;
    VerdictPaquet verdict = lire_descriptif_signe(signe, taille, cles, nb_cles, &descriptif);
    printf("Signature : %s\n", texte_verdict(verdict));
    if (verdict != PAQUET_ACCEPTE)
        return 1;
    montrer_descriptif(&descriptif);
    FILE *fichier = ouvrir_paquet(paquet);
    if (!fichier)
        return 1;
    VerdictPaquet contenu = verifier_contenu(&descriptif, lire_paquet, fichier);
    fclose(fichier);
    printf("Contenu : %s\n", texte_verdict(contenu));
    FichePoste ici = fiche_de_ce_programme();
    VersionSysteme systeme = systeme_de_ce_poste();
    VerdictPaquet poste = juger_descriptif(&descriptif, &ici, &systeme);
    printf("Pour ce poste, en version %u.%u.%u : %s\n", ici.majeure, ici.mineure, ici.correctif, texte_verdict(poste));
    return contenu != PAQUET_ACCEPTE || poste != PAQUET_ACCEPTE;
}

static int lire_cle_publique(const WCHAR *texte, ClePublique *cle)
{
    if (wcslen(texte) != 2 * TAILLE_CLE_PUBLIQUE || wcsspn(texte, L"0123456789abcdefABCDEF") != wcslen(texte))
        return 0;
    for (int k = 0; k < TAILLE_CLE_PUBLIQUE; k++) {
        WCHAR octet[3] = { texte[2 * k], texte[2 * k + 1], L'\0' };
        cle->octets[k] = (uint8_t)wcstoul(octet, NULL, 16);
    }
    return 1;
}

static int utilisation(void)
{
    fprintf(stderr,
            "Utilisation :\n"
            "  signer_paquet creer-cle <clé privée>\n"
            "  signer_paquet cle-publique <clé privée>\n"
            "  signer_paquet signer <paquet> --cle <clé privée> --version a.b.c --protocole <numéro>\n"
            "                --systeme windows|linux --processeur x64|arm64 --systeme-minimal a.b.c\n"
            "                [--nom-systeme \"Windows 11 24H2\"] [--arguments \"<arguments de lancement>\"]\n"
            "  signer_paquet verifier <paquet> [--cle-publique <64 chiffres hexadécimaux>]…\n");
    return 2;
}

int wmain(int argc, WCHAR **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    // Chemins accentués écrits par %ls
    setlocale(LC_CTYPE, ".UTF8");
    if (argc > 1 && wcscmp(argv[argc - 1], L"--mot-de-passe-entree") == 0) {
        mot_de_passe_sur_entree = 1;
        argc--;
    }
    if (argc < 3)
        return utilisation();
    const WCHAR *commande = argv[1], *fichier = argv[2];
    if (wcscmp(commande, L"creer-cle") == 0 && argc == 3)
        return creer_cle(fichier);
    if (wcscmp(commande, L"cle-publique") == 0 && argc == 3)
        return afficher_cle_publique(fichier);

    // Options par paires, chacune vérifiée
    int pour_signer = wcscmp(commande, L"signer") == 0, pour_verifier = wcscmp(commande, L"verifier") == 0;
    if ((!pour_signer && !pour_verifier) || argc % 2 == 0)
        return utilisation();
    const WCHAR *cle = NULL;
    ClePublique cles[MAX_CLES];
    int nb_cles = 0, avec_version = 0, avec_systeme_minimal = 0;
    DescriptifPaquet d = { 0 };
    for (int k = 3; k < argc; k += 2) {
        const WCHAR *option = argv[k], *valeur = argv[k + 1];
        int comprise = 0;
        if (pour_verifier) {
            if (wcscmp(option, L"--cle-publique") == 0 && nb_cles < MAX_CLES)
                comprise = lire_cle_publique(valeur, &cles[nb_cles++]);
        } else if (wcscmp(option, L"--cle") == 0) {
            cle = valeur;
            comprise = 1;
        } else if (wcscmp(option, L"--version") == 0) {
            comprise = avec_version =
                lire_trois_nombres(valeur, &d.fiche.majeure, &d.fiche.mineure, &d.fiche.correctif);
        } else if (wcscmp(option, L"--systeme-minimal") == 0) {
            comprise = avec_systeme_minimal = lire_trois_nombres(
                valeur, &d.systeme_minimal.majeure, &d.systeme_minimal.mineure, &d.systeme_minimal.construction);
        } else if (wcscmp(option, L"--protocole") == 0) {
            d.protocole = (uint32_t)_wtoi(valeur);
            comprise = d.protocole > 0;
        } else if (wcscmp(option, L"--systeme") == 0) {
            d.fiche.systeme = wcscmp(valeur, L"windows") == 0 ? SYSTEME_WINDOWS
                              : wcscmp(valeur, L"linux") == 0 ? SYSTEME_LINUX
                                                              : SYSTEME_INCONNU;
            comprise = d.fiche.systeme != SYSTEME_INCONNU;
        } else if (wcscmp(option, L"--processeur") == 0) {
            d.fiche.processeur = wcscmp(valeur, L"x64") == 0     ? PROCESSEUR_X64
                                 : wcscmp(valeur, L"arm64") == 0 ? PROCESSEUR_ARM64
                                                                 : PROCESSEUR_INCONNU;
            comprise = d.fiche.processeur != PROCESSEUR_INCONNU;
        } else if (wcscmp(option, L"--nom-systeme") == 0) {
            comprise = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, valeur, -1, d.nom_systeme,
                                           sizeof d.nom_systeme, NULL, NULL) > 0;
        } else if (wcscmp(option, L"--arguments") == 0) {
            comprise = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, valeur, -1, d.arguments, sizeof d.arguments,
                                           NULL, NULL) > 0;
        }
        if (!comprise) {
            fprintf(stderr, "Option ou valeur refusée : %ls %ls\n", option, valeur);
            return utilisation();
        }
    }
    if (pour_verifier)
        return nb_cles ? verifier(fichier, cles, nb_cles) : verifier(fichier, CLES_DU_PROJET, NB_CLES_DU_PROJET);
    if (!cle || !avec_version || !avec_systeme_minimal || !d.protocole || !d.fiche.systeme || !d.fiche.processeur)
        return utilisation();
    // Le programme du paquet sort des mêmes sources que cet outil
    d.fiche.echange_mise_a_jour = VERSION_ECHANGE_MISE_A_JOUR;
    return signer(fichier, cle, &d);
}
