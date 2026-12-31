// Tests des textes montrés à l'utilisateur : état de la liaison, et poste présent sur le réseau, d'après sa réponse à la
// question « qui est là ? », envoyée ici par ce même programme.
#include "presents.h"
#include "textes.h"
#include "texte_liaison.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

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

static int decrit(EtatLiaison etat, const WCHAR *attendu)
{
    WCHAR texte[128];
    decrire_liaison(&etat, texte, _countof(texte));
    return wcscmp(texte, attendu) == 0;
}

static int explique(uint32_t protocole, const WCHAR *debut, const WCHAR *fin)
{
    EtatLiaison etat = { .etat = LIAISON_VERSIONS_DIFFERENTES, .autre = "PC-FIXE", .protocole_autre = protocole };
    WCHAR texte[TAILLE_TEXTE_VERSIONS];
    expliquer_versions_differentes(&etat, texte, _countof(texte));
    size_t longueur = wcslen(texte), longueur_fin = wcslen(fin);
    return wcsncmp(texte, debut, wcslen(debut)) == 0 && longueur >= longueur_fin &&
           wcscmp(texte + longueur - longueur_fin, fin) == 0;
}

static int present(PostePresent poste, const char *attendu)
{
    char tampon[TAILLE_TEXTE_PRESENCE];
    return strcmp(texte_presence(&poste, "ICI", tampon, sizeof tampon), attendu) == 0;
}

// Réponse d'un poste AUTRE de ce protocole, lue comme la fenêtre des postes la lit. Le protocole suit la marque.
static void tester_reponse(uint32_t protocole, const char *attendu)
{
    uint8_t reponse[TAILLE_MAX_REPONSE];
    size_t taille = ecrire_reponse("AUTRE", PRESENCE_LIBRE, "", PORT_PARTAGE, reponse, sizeof reponse);
    for (int k = 0; k < 4; k++)
        reponse[4 + k] = (uint8_t)(protocole >> (8 * k));
    static Presents presents;
    memset(&presents, 0, sizeof presents);
    struct sockaddr_in ici = { 0 };
    int longueur = sizeof ici;
    VERIFIER(ouvrir_presence());
    VERIFIER(getsockname(prise_presence(), (struct sockaddr *)&ici, &longueur) == 0);
    ici.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    VERIFIER(sendto(prise_presence(), (const char *)reponse, (int)taille, 0, (struct sockaddr *)&ici, sizeof ici) ==
             (int)taille);
    for (int k = 0; k < 100 && presents.nombre == 0; k++) {
        lire_reponses(&presents);
        Sleep(10);
    }
    fermer_presence();
    const PostePresent *autre = poste_present(&presents, "AUTRE");
    VERIFIER(autre != NULL);
    VERIFIER(autre && present(*autre, attendu));
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    // Nom inconnu : la phrase reste juste, avec un ou plusieurs autres postes
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_RECHERCHE, .heure = 9, .minute = 5 },
                    L"aucun ordinateur connecté"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_APPAIRAGE }, L"code à comparer avec un autre ordinateur"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_APPAIRAGE, .autre = "PC-FIXE" }, L"code à comparer avec PC-FIXE"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_CONNECTEE, .autre = "PC-FIXE", .heure = 9, .minute = 5 },
                    L"connecté à PC-FIXE depuis 09:05"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_CONNECTEE, .autre = "PC-FIXE", .pilote = PILOTE_EN_PANNE },
                    L"connecté à PC-FIXE, mais les écrans ne peuvent pas être partagés"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_CONNECTEE, .autre = "PC-FIXE", .pilote = PILOTE_DESACTIVE },
                    L"connecté à PC-FIXE, mais les écrans ne peuvent pas être partagés"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_ATTENDU_OCCUPE, .autre = "PC-FIXE", .detail = "TIERS" },
                    L"PC-FIXE est connecté à TIERS"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_ATTENDU_ABSENT, .autre = "PC-FIXE", .detail = "TIERS" },
                    L"PC-FIXE introuvable ; à choisir : TIERS"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_ATTENDU_ABSENT, .autre = "PC-FIXE", .detail = "TIERS, GRENIER" },
                    L"PC-FIXE introuvable ; à choisir : TIERS, GRENIER"));
    VERIFIER(decrit((EtatLiaison){ .etat = NB_ETATS_LIAISON, .autre = "PC-FIXE" }, L""));

    // Le plus petit protocole est le plus ancien
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_VERSIONS_DIFFERENTES, .autre = "PC-FIXE",
                                   .protocole_autre = VERSION_PROTOCOLE - 1 },
                    L"version trop ancienne sur PC-FIXE"));
    VERIFIER(decrit((EtatLiaison){ .etat = LIAISON_VERSIONS_DIFFERENTES, .autre = "PC-FIXE",
                                   .protocole_autre = VERSION_PROTOCOLE + 1 },
                    L"version trop ancienne pour se connecter à PC-FIXE"));
    VERIFIER(explique(VERSION_PROTOCOLE - 1, L"PC-FIXE a une version trop ancienne pour se connecter.",
                      L" Installez la même version sur PC-FIXE."));
    VERIFIER(explique(VERSION_PROTOCOLE + 1, L"Cet ordinateur a une version trop ancienne pour se connecter à PC-FIXE.",
                      L" Installez sur cet ordinateur la même version que sur PC-FIXE."));

    const FichePoste ici = fiche_de_ce_programme();
    FichePoste recente = ici;
    recente.majeure = (uint16_t)(ici.majeure + 1);
    char numero_ici[TAILLE_NUMERO_VERSION], numero_recent[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&ici, numero_ici);
    ecrire_numero_version(&recente, numero_recent);
    EtatLiaison versions = { .etat = LIAISON_VERSIONS_DIFFERENTES, .autre = "PC-FIXE" };
    WCHAR attendu[TAILLE_TEXTE_VERSIONS];
    versions.protocole_autre = VERSION_PROTOCOLE + 1;
    versions.fiche_autre = recente;
    WCHAR explication[TAILLE_TEXTE_VERSIONS];
    // Mise à jour : que faire de ce côté, selon l'étape
    versions.mise_a_jour.proposee = recente;
    static const struct {
        EtapeMiseAJour etape;
        const WCHAR *fin;
    } ETAPES[] = {
        { MISE_A_JOUR_PROPOSEE, L"Mettez-le à jour depuis le tableau de bord de Fenêtres sans frontières." },
        { MISE_A_JOUR_ECARTEE, L"Mettez-le à jour depuis le tableau de bord de Fenêtres sans frontières." },
        { MISE_A_JOUR_ACCEPTEE, L"La mise à jour est en cours." },
        { MISE_A_JOUR_INSTALLEE, L"La mise à jour est en cours." },
    };
    for (size_t k = 0; k < _countof(ETAPES); k++) {
        versions.mise_a_jour.etape = ETAPES[k].etape;
        expliquer_versions_differentes(&versions, explication, _countof(explication));
        const WCHAR *trouvee = wcsstr(explication, L" PC-FIXE. ");
        VERIFIER(trouvee && wcscmp(trouvee + 10, ETAPES[k].fin) == 0);
        int en_cours = ETAPES[k].etape >= MISE_A_JOUR_ACCEPTEE;
        swprintf(attendu, _countof(attendu),
                 en_cours ? L"mise à jour vers la version %hs…" : L"mise à jour nécessaire pour se connecter à PC-FIXE",
                 numero_recent);
        VERIFIER(decrit(versions, attendu));
    }
    decrire_proposition(&versions, explication, _countof(explication));
    swprintf(attendu, _countof(attendu), L"La version %hs est nécessaire pour se connecter à PC-FIXE.", numero_recent);
    VERIFIER(wcscmp(explication, attendu) == 0);
    versions.mise_a_jour = (SuiviMiseAJour){ .etape = MISE_A_JOUR_FOURNIE };
    versions.protocole_autre = VERSION_PROTOCOLE - 1;
    expliquer_versions_differentes(&versions, explication, _countof(explication));
    VERIFIER(wcsstr(explication, L"se connecter. Acceptez la mise à jour sur PC-FIXE.") != NULL);
    VERIFIER(decrit(versions, L"mise à jour à accepter sur PC-FIXE"));
    // Notification quand le poste attendu n'est pas libre
    const EtatLiaison occupe = { .etat = LIAISON_ATTENDU_OCCUPE, .autre = "PC-FIXE", .detail = "TIERS" };
    expliquer_attendu(&occupe, explication, _countof(explication));
    VERIFIER(wcscmp(explication, L"PC-FIXE est déjà connecté à TIERS. Cliquez pour choisir un autre ordinateur.") == 0);
    const EtatLiaison absent = { .etat = LIAISON_ATTENDU_ABSENT, .autre = "PC-FIXE", .detail = "TIERS" };
    expliquer_attendu(&absent, explication, _countof(explication));
    VERIFIER(wcscmp(explication, L"PC-FIXE est introuvable. Cliquez pour choisir un autre ordinateur.") == 0);
    versions.mise_a_jour.etape = MISE_A_JOUR_AUCUNE;
    versions.protocole_autre = VERSION_PROTOCOLE + 1;

    // Résultat de la dernière mise à jour
    static const struct {
        ResultatMiseAJour resultat;
        const WCHAR *texte;
    } RESULTATS[] = {
        { { { 0, 10, 0 }, { 0, 9, 0 }, INSTALLATION_REUSSIE, "" }, L"La version 0.10.0 est installée." },
        { { { 0, 11, 0 }, { 0, 9, 0 }, INSTALLATION_ANNULEE, "la nouvelle version ne démarre pas" },
          L"La mise à jour a échoué. La version 0.9.0 est conservée." },
        { { { 0 }, { 0 }, INSTALLATION_ANNULEE, "" },
          L"La mise à jour a échoué. L'ancienne version est conservée." },
        { { { 0, 11, 0 }, { 0, 9, 0 }, INSTALLATION_PERDUE, "disque plein" },
          L"La mise à jour a échoué. Réinstallez Fenêtres sans frontières." },
    };
    for (size_t k = 0; k < _countof(RESULTATS); k++) {
        decrire_resultat(&RESULTATS[k].resultat, explication, _countof(explication));
        VERIFIER(wcscmp(explication, RESULTATS[k].texte) == 0);
    }
    // Mise à jour proposée, puis en cours, partage possible en attendant
    EtatLiaison egale = { .etat = LIAISON_CONNECTEE, .autre = "PC-FIXE", .heure = 9, .minute = 5,
                          .fiche_autre = recente,
                          .mise_a_jour = { .etape = MISE_A_JOUR_PROPOSEE, .proposee = recente } };
    decrire_liaison(&egale, explication, _countof(explication));
    VERIFIER(wcscmp(explication, L"connecté à PC-FIXE depuis 09:05") == 0);
    egale.mise_a_jour.etape = MISE_A_JOUR_ACCEPTEE;
    decrire_liaison(&egale, explication, _countof(explication));
    swprintf(attendu, _countof(attendu), L"mise à jour vers la version %hs…", numero_recent);
    VERIFIER(wcscmp(explication, attendu) == 0);
    // Version ajoutée à l'état montré d'un poste : seulement au poste de la liaison
    char etat_montre[TAILLE_TEXTE_PRESENCE] = "présent, version plus récente", complet[TAILLE_TEXTE_PRESENCE];
    ajouter_version(&versions, "TIERS", etat_montre, sizeof etat_montre);
    VERIFIER(strcmp(etat_montre, "présent, version plus récente") == 0);
    ajouter_version(&versions, "pc-fixe", etat_montre, sizeof etat_montre);
    snprintf(complet, sizeof complet, "présent, version plus récente (%s)", numero_recent);
    VERIFIER(strcmp(etat_montre, complet) == 0);
    EtatLiaison liee = { .etat = LIAISON_CONNECTEE, .autre = "PC-FIXE" };
    strcpy_s(etat_montre, sizeof etat_montre, "lié à ce poste");
    ajouter_version(&liee, "PC-FIXE", etat_montre, sizeof etat_montre);
    VERIFIER(strcmp(etat_montre, "lié à ce poste") == 0);
    liee.fiche_autre = ici;
    ajouter_version(&liee, "PC-FIXE", etat_montre, sizeof etat_montre);
    snprintf(complet, sizeof complet, "lié à ce poste, version %s", numero_ici);
    VERIFIER(strcmp(etat_montre, complet) == 0);

    // Le nom le plus long tient dans l'explication
    EtatLiaison long_nom = { .etat = LIAISON_VERSIONS_DIFFERENTES, .protocole_autre = VERSION_PROTOCOLE + 1 };
    memset(long_nom.autre, 'X', 15);
    long_nom.fiche_autre = (FichePoste){ 100, 100, 100, SYSTEME_WINDOWS, PROCESSEUR_X64 };
    WCHAR texte[TAILLE_TEXTE_VERSIONS];
    expliquer_versions_differentes(&long_nom, texte, _countof(texte));
    VERIFIER(texte[wcslen(texte) - 1] == L'.');
    // Et l'infobulle de l'icône, limitée à 127 caractères : « Fenêtres sans frontières : » la précède
    decrire_liaison(&long_nom, texte, _countof(texte));
    VERIFIER(wcslen(L"Fenêtres sans frontières : en marche ; ") + wcslen(texte) < 128);
    long_nom.etat = LIAISON_CONNECTEE;
    long_nom.mise_a_jour = (SuiviMiseAJour){ .etape = MISE_A_JOUR_ACCEPTEE, .proposee = long_nom.fiche_autre };
    decrire_liaison(&long_nom, texte, _countof(texte));
    VERIFIER(wcslen(L"Fenêtres sans frontières : en marche ; ") + wcslen(texte) < 128);
    long_nom.pilote = PILOTE_DESACTIVE;
    decrire_liaison(&long_nom, texte, _countof(texte));
    VERIFIER(wcslen(L"Fenêtres sans frontières : en marche ; ") + wcslen(texte) < 128);

    char tampon[TAILLE_TEXTE_PRESENCE];
    VERIFIER(strcmp(texte_presence(NULL, "ICI", tampon, sizeof tampon), "absent") == 0);
    VERIFIER(present((PostePresent){ .etat = PRESENCE_LIBRE, .protocole = VERSION_PROTOCOLE }, "présent"));
    VERIFIER(present((PostePresent){ .etat = PRESENCE_LIE, .lie_a = "ici", .protocole = VERSION_PROTOCOLE },
                     "lié à ce poste"));
    VERIFIER(present((PostePresent){ .etat = PRESENCE_LIBRE, .protocole = VERSION_PROTOCOLE - 1 },
                     "présent, version plus ancienne"));
    VERIFIER(present((PostePresent){ .etat = PRESENCE_LIE, .lie_a = "TIERS", .protocole = VERSION_PROTOCOLE + 1 },
                     "lié à TIERS, version plus récente"));

    tester_reponse(VERSION_PROTOCOLE, "présent");
    tester_reponse(VERSION_PROTOCOLE - 1, "présent, version plus ancienne");
    tester_reponse(VERSION_PROTOCOLE + 1, "présent, version plus récente");

    printf("%d vérifications, %d échecs\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
