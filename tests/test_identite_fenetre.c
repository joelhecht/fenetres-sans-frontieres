// Tests des règles de l'identité d'une fenêtre : bouton dans la barre des tâches, nom du programme, titre en UTF-8
// tronqué sans couper un caractère, opacité d'une icône déduite de deux rendus, sur fond noir et sur fond blanc, et
// identité donnée à son miroir (titre, identité d'application, nom du groupe de la barre des tâches).
#include "fenetres_windows.h"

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

static void tester_bouton(void)
{
    VERIFIER(a_un_bouton(0, 0));
    VERIFIER(a_un_bouton(WS_EX_OVERLAPPEDWINDOW, 0));
    VERIFIER(!a_un_bouton(WS_EX_TOOLWINDOW, 0));
    VERIFIER(!a_un_bouton(WS_EX_NOACTIVATE, 0));
    // Fenêtre possédée (dialogue, palette) : pas de bouton, sauf si elle le demande
    VERIFIER(!a_un_bouton(0, 1));
    VERIFIER(a_un_bouton(WS_EX_APPWINDOW, 1));
    VERIFIER(a_un_bouton(WS_EX_APPWINDOW | WS_EX_TOOLWINDOW, 0));
}

static void tester_nom_programme(void)
{
    char nom[TAILLE_MAX_PROGRAMME];
    nom_du_programme(L"C:\\Program Files\\Vim\\vim92\\gvim.exe", nom, sizeof nom);
    VERIFIER(strcmp(nom, "gvim") == 0);
    nom_du_programme(L"C:\\outils.v2\\prog.v2.exe", nom, sizeof nom);
    VERIFIER(strcmp(nom, "prog.v2") == 0);
    nom_du_programme(L"notepad", nom, sizeof nom);
    VERIFIER(strcmp(nom, "notepad") == 0);
    nom_du_programme(L"", nom, sizeof nom);
    VERIFIER(nom[0] == 0);
    nom_du_programme(L"C:\\Dossier\\Éditeur.exe", nom, sizeof nom);
    VERIFIER(strcmp(nom, "\xc3\x89" "diteur") == 0);
    // Trop long : tronqué
    WCHAR long_chemin[200] = L"C:\\";
    for (int i = 3; i < 150; i++)
        long_chemin[i] = L'p';
    long_chemin[150] = 0;
    nom_du_programme(long_chemin, nom, sizeof nom);
    VERIFIER(strlen(nom) == TAILLE_MAX_PROGRAMME - 1);
}

static void tester_titre(void)
{
    char texte[TAILLE_MAX_TITRE];
    titre_en_utf8(L"[Aucun nom] - GVIM", texte, sizeof texte);
    VERIFIER(strcmp(texte, "[Aucun nom] - GVIM") == 0);
    // 2 000 « é » : 4 000 octets en UTF-8, tronqués à un nombre pair d'octets, au plus 1 023
    static WCHAR long_titre[2001];
    for (int i = 0; i < 2000; i++)
        long_titre[i] = 0xE9;
    long_titre[2000] = 0;
    titre_en_utf8(long_titre, texte, sizeof texte);
    size_t n = strlen(texte);
    VERIFIER(n > 0 && n <= TAILLE_MAX_TITRE - 1 && n % 2 == 0);
    VERIFIER((unsigned char)texte[n - 2] == 0xC3 && (unsigned char)texte[n - 1] == 0xA9);
    // Caractère hors du plan de base (deux unités UTF-16, quatre octets) au bord de la troncature : jamais coupé
    static WCHAR emojis[1200];
    for (int i = 0; i < 1199; i += 2) {
        emojis[i] = 0xD83D;
        emojis[i + 1] = 0xDE00;
    }
    emojis[1198] = 0;
    titre_en_utf8(emojis, texte, sizeof texte);
    n = strlen(texte);
    VERIFIER(n > 0 && n % 4 == 0 && (unsigned char)texte[n - 4] == 0xF0);
    titre_en_utf8(L"", texte, sizeof texte);
    VERIFIER(texte[0] == 0);
}

static void tester_opacite(void)
{
    // Pixels BGRA : rouge opaque, transparent, rouge à moitié transparent
    const uint8_t sur_noir[] = { 0, 0, 255, 0, 0, 0, 0, 0, 0, 0, 128, 0 };
    const uint8_t sur_blanc[] = { 0, 0, 255, 0, 255, 255, 255, 0, 127, 127, 255, 0 };
    uint8_t bgra[12];
    deduire_opacite(sur_noir, sur_blanc, 3, bgra);
    VERIFIER(bgra[0] == 0 && bgra[1] == 0 && bgra[2] == 255 && bgra[3] == 255);
    VERIFIER(bgra[7] == 0);
    VERIFIER(bgra[11] == 128 && bgra[10] == 255 && bgra[8] == 0);
}

static void tester_identite_miroir(void)
{
    static IdentiteFenetre recue;
    static IdentiteMiroir miroir;
    memset(&recue, 0, sizeof recue);
    snprintf(recue.titre, sizeof recue.titre, "%s", "[Aucun nom] - GVIM");
    snprintf(recue.programme, sizeof recue.programme, "%s", "gvim");
    recue.drapeaux = IDENTITE_BARRE_DES_TACHES;
    preparer_identite_miroir(&recue, "PC-FIXE", &miroir);
    VERIFIER(wcscmp(miroir.titre, L"[Aucun nom] - GVIM (PC-FIXE)") == 0);
    VERIFIER(wcscmp(miroir.application, L"Partage.PC-FIXE.gvim") == 0);
    VERIFIER(wcscmp(miroir.nom_groupe, L"gvim (PC-FIXE)") == 0);
    VERIFIER(miroir.bouton && !miroir.eleve);
    recue.drapeaux = IDENTITE_BARRE_DES_TACHES | IDENTITE_ELEVEE;
    preparer_identite_miroir(&recue, "PC-FIXE", &miroir);
    VERIFIER(miroir.bouton && miroir.eleve && !miroir.message);
    recue.drapeaux = IDENTITE_BARRE_DES_TACHES | IDENTITE_PASTILLE;
    preparer_identite_miroir(&recue, "PC-FIXE", &miroir);
    VERIFIER(miroir.bouton && !miroir.eleve && miroir.message);
    recue.drapeaux = IDENTITE_BARRE_DES_TACHES;
    // Sans titre : le programme en tient lieu
    recue.titre[0] = 0;
    preparer_identite_miroir(&recue, "PC-FIXE", &miroir);
    VERIFIER(wcscmp(miroir.titre, L"gvim (PC-FIXE)") == 0);
    // Identité d'application : ni espace ni ponctuation hors du point, des chiffres et des lettres ASCII ; accents
    // remplacés ; programme inconnu
    snprintf(recue.programme, sizeof recue.programme, "%s", "Mon \xc3\x89" "diteur 2.0");
    recue.drapeaux = 0;
    preparer_identite_miroir(&recue, "POSTE B", &miroir);
    VERIFIER(wcscmp(miroir.application, L"Partage.POSTE_B.Mon__diteur_2_0") == 0);
    VERIFIER(!miroir.bouton);
    recue.programme[0] = 0;
    preparer_identite_miroir(&recue, "PC-FIXE", &miroir);
    VERIFIER(wcscmp(miroir.application, L"Partage.PC-FIXE.inconnu") == 0);
    // Au plus 128 caractères
    memset(recue.programme, 'p', TAILLE_MAX_PROGRAMME - 1);
    recue.programme[TAILLE_MAX_PROGRAMME - 1] = 0;
    preparer_identite_miroir(&recue, "UN-NOM-DE-POSTE-TRES-LONG-QUI-NE-FINIT-PAS-ET-QUI-CONTINUE-ENCORE-ET-ENCORE",
                             &miroir);
    VERIFIER(wcslen(miroir.application) <= 128 && wcsncmp(miroir.application, L"Partage.", 8) == 0);
}

int main(void)
{
    tester_bouton();
    tester_nom_programme();
    tester_titre();
    tester_opacite();
    tester_identite_miroir();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
