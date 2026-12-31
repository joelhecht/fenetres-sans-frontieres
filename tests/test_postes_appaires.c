// Tests de la liste des postes appairés : lecture et écriture du fichier, recherche, ajout et remplacement,
// suspension et retrait.
#include "postes_appaires.h"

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

static void cle(uint8_t sortie[TAILLE_CLE], uint8_t graine)
{
    for (int i = 0; i < TAILLE_CLE; i++)
        sortie[i] = (uint8_t)(graine + i);
}

static int lire(const char *texte, PostesAppaires *liste, int *ligne)
{
    return lire_postes_appaires(texte, strlen(texte), liste, ligne);
}

#define CLE_A "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"

static void tester_lecture(void)
{
    static PostesAppaires liste;
    int ligne = 0;
    uint8_t a[TAILLE_CLE];
    cle(a, 0);

    VERIFIER(lire("", &liste, &ligne) && liste.nombre == 0);
    // Commentaire, ligne vide, fin de ligne Windows, nom avec espaces et accents, majuscules hexadécimales
    VERIFIER(lire("# postes\n\n" CLE_A " 2026-11-22 Poste de Joël\r\n"
                  "202122232425262728292A2B2C2D2E2F303132333435363738393A3B3C3D3E3F 2026-11-23 PC-FIXE",
                  &liste, &ligne));
    VERIFIER(liste.nombre == 2);
    VERIFIER(memcmp(liste.postes[0].cle, a, TAILLE_CLE) == 0);
    VERIFIER(strcmp(liste.postes[0].date, "2026-11-22") == 0);
    VERIFIER(strcmp(liste.postes[0].nom, "Poste de Joël") == 0);
    VERIFIER(liste.postes[1].cle[0] == 0x20 && liste.postes[1].cle[31] == 0x3F);
    VERIFIER(strcmp(liste.postes[1].nom, "PC-FIXE") == 0);

    // Lignes mal formées : refusées, avec leur numéro
    VERIFIER(!lire("# ok\n" CLE_A " 2026-11-22\n", &liste, &ligne) && ligne == 2);  // sans nom
    VERIFIER(!lire(CLE_A " 2026-11-22 \n", &liste, &ligne) && ligne == 1);          // nom vide
    VERIFIER(!lire(CLE_A " 2026-11-22  nom\n", &liste, &ligne));                     // nom qui commence par une espace
    VERIFIER(!lire(CLE_A " 26-11-22 nom\n", &liste, &ligne));                        // date
    VERIFIER(!lire(CLE_A " 2026/11/22 nom\n", &liste, &ligne));
    VERIFIER(!lire("000102 2026-11-22 nom\n", &liste, &ligne));                      // clé trop courte
    VERIFIER(!lire("g00102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f 2026-11-22 nom", &liste,
                   &ligne));                                                         // chiffre hexadécimal faux
    VERIFIER(!lire(CLE_A "2026-11-22 nom\n", &liste, &ligne));                       // séparateur manquant
    VERIFIER(!lire(CLE_A " 2026-11-22 a\tb\n", &liste, &ligne));                     // caractère de commande
    char texte[TAILLE_LIGNE_POSTE + 16];
    snprintf(texte, sizeof texte, CLE_A " 2026-11-22 %0*d", TAILLE_MAX_NOM_POSTE, 0);  // nom trop long
    VERIFIER(!lire(texte, &liste, &ligne));

    // Trop de postes
    static char long_texte[(MAX_POSTES_APPAIRES + 1) * TAILLE_LIGNE_POSTE];
    size_t n = 0;
    for (int k = 0; k <= MAX_POSTES_APPAIRES; k++)
        n += (size_t)snprintf(long_texte + n, sizeof long_texte - n, "%02x%s 2026-11-22 poste %d\n", k,
                              &CLE_A[2], k);
    VERIFIER(!lire(long_texte, &liste, &ligne) && ligne == MAX_POSTES_APPAIRES + 1);
}

static void tester_ajout_et_ecriture(void)
{
    static PostesAppaires liste, relue;
    uint8_t a[TAILLE_CLE], b[TAILLE_CLE], c[TAILLE_CLE];
    cle(a, 0);
    cle(b, 100);
    cle(c, 200);
    memset(&liste, 0, sizeof liste);

    VERIFIER(chercher_poste_appaire(&liste, a) == NULL);
    VERIFIER(ajouter_poste_appaire(&liste, a, "Surface", "2026-11-22"));
    VERIFIER(ajouter_poste_appaire(&liste, b, "Bureau", "2026-11-22"));
    VERIFIER(liste.nombre == 2);
    const PosteAppaire *p = chercher_poste_appaire(&liste, b);
    VERIFIER(p && strcmp(p->nom, "Bureau") == 0);

    // Même clé, autre nom : l'entrée est mise à jour
    VERIFIER(ajouter_poste_appaire(&liste, a, "Surface Pro", "2026-11-23"));
    VERIFIER(liste.nombre == 2);
    p = chercher_poste_appaire(&liste, a);
    VERIFIER(p && strcmp(p->nom, "Surface Pro") == 0 && strcmp(p->date, "2026-11-23") == 0);

    // Même nom, autre clé (poste réinstallé) : l'ancienne clé est oubliée
    VERIFIER(ajouter_poste_appaire(&liste, c, "Bureau", "2026-11-24"));
    VERIFIER(liste.nombre == 2);
    VERIFIER(chercher_poste_appaire(&liste, b) == NULL);
    VERIFIER(chercher_poste_appaire(&liste, c) != NULL);

    // Nom ou date refusés
    VERIFIER(!ajouter_poste_appaire(&liste, b, "", "2026-11-22"));
    VERIFIER(!ajouter_poste_appaire(&liste, b, " Bureau", "2026-11-22"));
    VERIFIER(!ajouter_poste_appaire(&liste, b, "a\nb", "2026-11-22"));
    VERIFIER(!ajouter_poste_appaire(&liste, b, "Bureau", "22/11/2026"));
    VERIFIER(liste.nombre == 2);

    // Écriture puis relecture : identique
    char tampon[4096];
    size_t taille = ecrire_postes_appaires(&liste, tampon, sizeof tampon);
    VERIFIER(taille > 0 && taille <= taille_max_postes_appaires());
    int ligne = 0;
    VERIFIER(lire_postes_appaires(tampon, taille, &relue, &ligne));
    VERIFIER(relue.nombre == liste.nombre);
    for (int k = 0; k < liste.nombre && k < relue.nombre; k++)
        VERIFIER(memcmp(&relue.postes[k], &liste.postes[k], sizeof(PosteAppaire)) == 0);
    VERIFIER(ecrire_postes_appaires(&liste, tampon, taille - 1) == 0);

    // Liste pleine
    memset(&liste, 0, sizeof liste);
    char nom[16];
    for (int k = 0; k < MAX_POSTES_APPAIRES; k++) {
        cle(a, (uint8_t)k);
        a[0] = (uint8_t)(0x80 + k);
        snprintf(nom, sizeof nom, "poste %d", k);
        VERIFIER(ajouter_poste_appaire(&liste, a, nom, "2026-11-22"));
    }
    VERIFIER(!ajouter_poste_appaire(&liste, c, "un de trop", "2026-11-22"));
    // Le fichier d'une liste pleine tient dans la taille maximale annoncée
    static char grand[MAX_POSTES_APPAIRES * TAILLE_LIGNE_POSTE + 256];
    taille = ecrire_postes_appaires(&liste, grand, sizeof grand);
    VERIFIER(taille > 0 && taille <= taille_max_postes_appaires());
}

static void tester_suspension_et_retrait(void)
{
    static PostesAppaires liste, relue;
    int ligne = 0;
    uint8_t a[TAILLE_CLE], b[TAILLE_CLE], c[TAILLE_CLE];
    cle(a, 0);
    cle(b, 100);
    cle(c, 200);

    // Un « - » devant la clé : suspendu ; sans lui, comme avant
    VERIFIER(lire("-" CLE_A " 2026-11-22 Surface\n", &liste, &ligne));
    VERIFIER(liste.nombre == 1 && liste.postes[0].suspendu && strcmp(liste.postes[0].nom, "Surface") == 0);
    VERIFIER(memcmp(liste.postes[0].cle, a, TAILLE_CLE) == 0);
    VERIFIER(lire(CLE_A " 2026-11-22 Surface\n", &liste, &ligne) && !liste.postes[0].suspendu);
    VERIFIER(!lire("--" CLE_A " 2026-11-22 Surface\n", &liste, &ligne));
    VERIFIER(!lire("- " CLE_A " 2026-11-22 Surface\n", &liste, &ligne));

    memset(&liste, 0, sizeof liste);
    VERIFIER(ajouter_poste_appaire(&liste, a, "Surface", "2026-11-22"));
    VERIFIER(ajouter_poste_appaire(&liste, b, "Bureau", "2026-11-22"));
    VERIFIER(ajouter_poste_appaire(&liste, c, "Portable", "2026-11-23"));
    VERIFIER(suspendre_poste_appaire(&liste, b, 1) && liste.postes[1].suspendu);
    uint8_t inconnue[TAILLE_CLE];
    cle(inconnue, 50);
    VERIFIER(!suspendre_poste_appaire(&liste, inconnue, 1));

    // La marque se relit telle quelle
    char tampon[4096];
    size_t taille = ecrire_postes_appaires(&liste, tampon, sizeof tampon);
    VERIFIER(taille > 0 && lire_postes_appaires(tampon, taille, &relue, &ligne) && relue.nombre == 3);
    VERIFIER(!relue.postes[0].suspendu && relue.postes[1].suspendu && !relue.postes[2].suspendu);
    VERIFIER(memcmp(&relue, &liste, sizeof liste) == 0);

    // Reprise, puis un nouvel appairage efface la suspension
    VERIFIER(suspendre_poste_appaire(&liste, b, 0) && !liste.postes[1].suspendu);
    VERIFIER(suspendre_poste_appaire(&liste, b, 1));
    VERIFIER(ajouter_poste_appaire(&liste, b, "Bureau", "2026-11-28"));
    const PosteAppaire *p = chercher_poste_appaire(&liste, b);
    VERIFIER(p && !p->suspendu && strcmp(p->date, "2026-11-28") == 0);

    // Retrait : les autres gardent leur ordre
    VERIFIER(retirer_poste_appaire(&liste, a));
    VERIFIER(liste.nombre == 2 && chercher_poste_appaire(&liste, a) == NULL);
    VERIFIER(strcmp(liste.postes[0].nom, "Portable") == 0 && strcmp(liste.postes[1].nom, "Bureau") == 0);
    VERIFIER(!retirer_poste_appaire(&liste, a));
    VERIFIER(retirer_poste_appaire(&liste, b) && retirer_poste_appaire(&liste, c) && liste.nombre == 0);
    taille = ecrire_postes_appaires(&liste, tampon, sizeof tampon);
    VERIFIER(taille > 0 && lire_postes_appaires(tampon, taille, &relue, &ligne) && relue.nombre == 0);
}

int main(void)
{
    tester_lecture();
    tester_ajout_et_ecriture();
    tester_suspension_et_retrait();
    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
