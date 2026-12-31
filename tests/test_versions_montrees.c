// Tests de la page Mises à jour du panneau : versions des deux postes, et ce qui est proposé
#include "versions_montrees.h"
#include "textes.h"

#include "protocole.h"

#include <stdio.h>
#include <string.h>

static int nb_echecs = 0;
#define VERIFIER(condition)                                        \
    do {                                                           \
        if (!(condition)) {                                        \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            nb_echecs++;                                           \
        }                                                          \
    } while (0)

// Une fiche sans système passe pour non reçue
static const FichePoste ANCIENNE = { 0, 10, 0, SYSTEME_WINDOWS }, ICI = { 0, 11, 0, SYSTEME_WINDOWS },
                        RECENTE = { 0, 12, 0, SYSTEME_WINDOWS };
static VersionsMontrees m;

static void composer(const EtatLiaison *etat)
{
    composer_versions(etat, &ICI, L"BUREAU", &m);
}

static int dit(const WCHAR *titre, const WCHAR *detail)
{
    const int bon = wcscmp(m.titre, titre) == 0 && wcscmp(m.detail, detail) == 0;
    if (!bon)
        printf("« %ls » / « %ls »\n", m.titre, m.detail);
    return bon;
}

static void tester_sans_mise_a_jour(void)
{
    composer(NULL);
    VERIFIER(m.verdict == VERIFICATION_SANS_OBJET && !m.proposee);
    VERIFIER(dit(L"Version 0.11.0", L""));
    // Cherché, pas encore joint
    EtatLiaison etat = { .etat = LIAISON_RECHERCHE, .autre = "SALON" };
    composer(&etat);
    VERIFIER(m.verdict == VERIFICATION_SANS_OBJET);

    etat = (EtatLiaison){ .etat = LIAISON_CONNECTEE, .autre = "SALON", .fiche_autre = ICI };
    composer(&etat);
    VERIFIER(m.verdict == VERIFICATION_BONNE && !m.proposee);
    VERIFIER(dit(L"Vos ordinateurs ont la même version", L"0.11.0 sur BUREAU et SALON."));

    // Rien à proposer : l'un des deux ne sait pas échanger de version, ou n'a pas le paquet
    etat.fiche_autre = RECENTE;
    composer(&etat);
    VERIFIER(m.verdict == VERIFICATION_A_REGARDER && !m.proposee);
    VERIFIER(dit(L"SALON a une version plus récente", L"Installez la même version sur cet ordinateur."));
    etat.fiche_autre = ANCIENNE;
    composer(&etat);
    VERIFIER(dit(L"SALON n'est pas à jour", L"Installez la même version sur SALON."));
}

static void tester_protocoles_differents(void)
{
    // Numéros inconnus, égaux ou contraires : le protocole décide
    const FichePoste fiches[] = { { 0 }, ICI, RECENTE };
    for (int i = 0; i < 3; i++) {
        const EtatLiaison etat = { .etat = LIAISON_VERSIONS_DIFFERENTES, .autre = "SALON", .fiche_autre = fiches[i],
                                   .protocole_autre = VERSION_PROTOCOLE - 1 };
        composer(&etat);
        VERIFIER(m.verdict == VERIFICATION_A_REGARDER);
        VERIFIER(dit(L"SALON n'est pas à jour", L"Installez la même version sur SALON."));
    }
    EtatLiaison etat = { .etat = LIAISON_VERSIONS_DIFFERENTES, .autre = "SALON", .fiche_autre = RECENTE,
                         .protocole_autre = VERSION_PROTOCOLE + 1,
                         .mise_a_jour = { .etape = MISE_A_JOUR_PROPOSEE, .proposee = RECENTE } };
    composer(&etat);
    VERIFIER(m.proposee);
    VERIFIER(dit(L"La version 0.12.0 est disponible",
                 L"Elle est nécessaire pour se connecter à SALON. Vous avez la 0.11.0."));
    // Numéro proposé inconnu : pas cité
    etat.mise_a_jour.proposee = (FichePoste){ 0 };
    composer(&etat);
    VERIFIER(dit(L"SALON a une version plus récente", L"Elle est nécessaire pour se connecter à SALON."));
    etat.autre[0] = 0;
    composer(&etat);
    VERIFIER(dit(L"Un autre ordinateur a une version plus récente",
                 L"Elle est nécessaire pour se connecter à un autre ordinateur."));
}

static void tester_mise_a_jour(void)
{
    EtatLiaison etat = { .etat = LIAISON_CONNECTEE, .autre = "SALON", .fiche_autre = RECENTE,
                         .mise_a_jour = { .etape = MISE_A_JOUR_PROPOSEE, .proposee = RECENTE } };
    composer(&etat);
    VERIFIER(m.proposee && m.verdict == VERIFICATION_A_REGARDER);
    VERIFIER(dit(L"La version 0.12.0 est disponible", L"Vous avez la 0.11.0."));
    etat.mise_a_jour.etape = MISE_A_JOUR_ECARTEE;
    composer(&etat);
    VERIFIER(m.proposee);
    VERIFIER(dit(L"La version 0.12.0 est disponible", L"Vous avez la 0.11.0."));
    // Acceptée : plus rien à demander
    for (uint32_t etape = MISE_A_JOUR_ACCEPTEE; etape <= MISE_A_JOUR_INSTALLEE; etape++) {
        etat.mise_a_jour.etape = etape;
        composer(&etat);
        VERIFIER(!m.proposee && m.verdict == VERIFICATION_SANS_OBJET);
        VERIFIER(dit(L"Installation de la version 0.12.0…", L"Le partage est interrompu environ une minute."));
    }
    etat = (EtatLiaison){ .etat = LIAISON_CONNECTEE, .autre = "SALON", .fiche_autre = ANCIENNE,
                          .mise_a_jour = { .etape = MISE_A_JOUR_FOURNIE } };
    composer(&etat);
    VERIFIER(!m.proposee);
    VERIFIER(dit(L"SALON n'est pas à jour", L"Acceptez la mise à jour sur SALON."));
}

// Le plus long nom possible ne coupe pas les textes
static void tester_nom_long(void)
{
    EtatLiaison etat = { .etat = LIAISON_CONNECTEE, .fiche_autre = ICI };
    memset(etat.autre, 'W', sizeof etat.autre - 1);
    for (uint32_t etape = 0; etape < NB_ETAPES_MISE_A_JOUR; etape++) {
        etat.mise_a_jour = (SuiviMiseAJour){ .etape = etape, .proposee = RECENTE };
        composer(&etat);
        VERIFIER(m.titre[0] && m.detail[0] && m.detail[wcslen(m.detail) - 1] == L'.');
    }
}

static int site(EtapeSite etape, uint32_t mise_a_jour, const WCHAR *titre, const WCHAR *detail, ActionSite action,
                int possible)
{
    SiteMontre s;
    const EtatLiaison etat = { .site = { .etape = etape, .pourcent = 42, .version = RECENTE,
                                         .windows = "Windows 11 24H2" },
                               .mise_a_jour = { .etape = mise_a_jour } };
    composer_site(&etat, &ICI, &s);
    const int bon = !wcscmp(s.titre, titre) && !wcscmp(s.detail, detail) && s.action == action && s.possible == possible;
    if (!bon)
        printf("« %ls » / « %ls », action %d, possible %d\n", s.titre, s.detail, s.action, s.possible);
    return bon;
}

static void tester_site_officiel(void)
{
    const WCHAR *chercher = L"Rechercher une nouvelle version", *trouvee = L"La version 0.12.0 est disponible";
    SiteMontre s;
    composer_site(NULL, &ICI, &s);
    VERIFIER(!s.possible && s.action == ACTION_SITE_CHERCHER && s.detail[0]);
    VERIFIER(site(SITE_AU_REPOS, 0, chercher, L"Vous avez la 0.11.0.", ACTION_SITE_CHERCHER, 1));
    VERIFIER(site(SITE_RECHERCHE, 0, chercher, L"Recherche en cours…", ACTION_SITE_CHERCHER, 0));
    VERIFIER(site(SITE_A_JOUR, 0, chercher, L"Vous avez la dernière version.", ACTION_SITE_CHERCHER, 1));
    VERIFIER(site(SITE_DISPONIBLE, 0, trouvee, L"Vous avez la 0.11.0.", ACTION_SITE_INSTALLER, 1));
    VERIFIER(site(SITE_TELECHARGEMENT, 0, trouvee, L"Téléchargement : 42 %", ACTION_SITE_INSTALLER, 0));
    VERIFIER(site(SITE_COUPURE, 0, trouvee, L"Le téléchargement a été interrompu. Réessayez.", ACTION_SITE_INSTALLER, 1));
    VERIFIER(site(SITE_INJOIGNABLE, 0, chercher, L"Le site officiel ne répond pas. Réessayez plus tard.",
                  ACTION_SITE_CHERCHER, 1));
    VERIFIER(site(SITE_WINDOWS_TROP_ANCIEN, 0, chercher,
                  L"La version 0.12.0 demande au moins Windows 11 24H2.", ACTION_SITE_CHERCHER, 1));
    VERIFIER(site(SITE_REFUSE, 0, chercher,
                  L"La version trouvée n'a pas pu être vérifiée : elle ne sera pas installée.", ACTION_SITE_CHERCHER, 1));
    // Une installation est déjà partie
    VERIFIER(site(SITE_DISPONIBLE, MISE_A_JOUR_INSTALLEE, trouvee, L"Vous avez la 0.11.0.", ACTION_SITE_INSTALLER, 0));
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    tester_sans_mise_a_jour();
    tester_protocoles_differents();
    tester_mise_a_jour();
    tester_nom_long();
    tester_site_officiel();
    printf(nb_echecs ? "%d échec(s)\n" : "Tout est bon\n", nb_echecs);
    return nb_echecs != 0;
}
