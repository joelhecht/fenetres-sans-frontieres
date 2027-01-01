// Tests de la page Ordinateurs du panneau : textes et actions de chaque poste et de la liaison
#include "postes_montres.h"
#include "textes.h"

#include "protocole.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int nb_echecs = 0;
#define VERIFIER(condition)                                        \
    do {                                                           \
        if (!(condition)) {                                        \
            printf("ÉCHEC ligne %d : %s\n", __LINE__, #condition); \
            nb_echecs++;                                           \
        }                                                          \
    } while (0)

static SourcesPostes s;
static PostesMontres m;

static void ajouter(PostesAppaires *liste, const char *nom, const char *date, int suspendu)
{
    PosteAppaire *a = &liste->postes[liste->nombre++];
    strcpy_s(a->nom, sizeof a->nom, nom);
    strcpy_s(a->date, sizeof a->date, date);
    a->suspendu = (uint8_t)suspendu;
}

static PostePresent *repondre(const char *nom, EtatPresence etat, const char *lie_a)
{
    PostePresent *v = &s.presents.postes[s.presents.nombre++];
    strcpy_s(v->nom, sizeof v->nom, nom);
    strcpy_s(v->adresse, sizeof v->adresse, "192.168.1.24");
    strcpy_s(v->lie_a, sizeof v->lie_a, lie_a);
    v->etat = etat;
    v->protocole = VERSION_PROTOCOLE;
    return v;
}

static const PosteMontre *poste(const char *nom)
{
    static const PosteMontre AUCUN = { 0 };
    for (int i = 0; i < m.nombre; i++)
        if (strcmp(m.postes[i].nom, nom) == 0)
            return &m.postes[i];
    return &AUCUN;
}

static int dit(const char *nom, const WCHAR *texte)
{
    const int trouve = wcsstr(poste(nom)->detail, texte) != NULL;
    if (!trouve)
        printf("%s : « %ls »\n", nom, poste(nom)->detail);
    return trouve;
}

static void tester_postes(void)
{
    strcpy_s(s.ce_poste, sizeof s.ce_poste, "ICI");
    ajouter(&s.confiance, "RELIE", "2026-11-28", 0);
    ajouter(&s.confiance, "ABSENT", "2026-12-03", 0);
    ajouter(&s.confiance, "SUSPENDU", "2026-12-03", 1);
    ajouter(&s.confiance, "OCCUPE", "2026-12-03", 0);
    ajouter(&s.confiance, "EN-PAUSE", "2026-12-03", 0);
    ajouter(&s.refuses, "REFUSE", "2026-12-12", 0);
    repondre("RELIE", PRESENCE_LIE, "ICI");
    repondre("OCCUPE", PRESENCE_LIE, "TIERS");
    repondre("EN-PAUSE", PRESENCE_PAUSE, "");
    repondre("REFUSE", PRESENCE_LIBRE, "");
    repondre("NOUVEAU", PRESENCE_LIBRE, "")->protocole = VERSION_PROTOCOLE - 1;
    repondre("pi\"ege", PRESENCE_LIBRE, "");
    strcpy_s(s.reglages.candidats[s.reglages.nb_candidats++], TAILLE_MAX_ADRESSE, "192.168.7.7");
    s.etat_lu = 1;
    s.etat.etat = LIAISON_CONNECTEE;
    strcpy_s(s.etat.autre, sizeof s.etat.autre, "relie");

    composer_postes(&s, &m);
    VERIFIER(m.nombre == 9);
    // Rangés par genre
    for (int i = 1; i < m.nombre; i++)
        VERIFIER(m.postes[i].genre >= m.postes[i - 1].genre);
    VERIFIER(dit("ABSENT", L"Recherche en cours"));
    s.recherche_finie = 1;
    PostesMontres avant = m;
    composer_postes(&s, &m);
    VERIFIER(dit("ABSENT", L"Introuvable. Autorisé le 03/12/2026.") && poste("ABSENT")->connectable);
    VERIFIER(memes_postes_montres(&avant, &m));

    VERIFIER(poste("RELIE")->relie && !poste("RELIE")->connectable && dit("RELIE", L"Connecté. 192.168.1.24."));
    VERIFIER(poste("SUSPENDU")->suspendu && !poste("SUSPENDU")->connectable && dit("SUSPENDU", L"En pause."));
    VERIFIER(!poste("OCCUPE")->connectable && dit("OCCUPE", L"Connecté à TIERS."));
    VERIFIER(!poste("EN-PAUSE")->connectable && dit("EN-PAUSE", L"Le partage est en pause sur EN-PAUSE."));
    // Refusé, il n'apparaît pas une seconde fois parmi les postes vus
    VERIFIER(poste("REFUSE")->genre == POSTE_REFUSE && dit("REFUSE", L"Bloqué le 12/12/2026."));
    VERIFIER(poste("NOUVEAU")->genre == POSTE_VU && poste("NOUVEAU")->connectable && dit("NOUVEAU", L"version plus ancienne"));
    // Un nom reçu du réseau ne sort pas de la ligne de commande
    VERIFIER(poste("pi\"ege")->genre == POSTE_VU && !poste("pi\"ege")->connectable);
    VERIFIER(poste("192.168.7.7")->genre == POSTE_AJOUTE && poste("192.168.7.7")->connectable);
    // Ajouté avec son port : montré sans lui dans le titre, mais gardé pour les commandes
    strcpy_s(s.reglages.candidats[s.reglages.nb_candidats++], TAILLE_MAX_ADRESSE, "GRENIER:47900");
    composer_postes(&s, &m);
    VERIFIER(wcscmp(poste("GRENIER:47900")->titre, L"GRENIER") == 0 && dit("GRENIER:47900", L"port 47900"));

    // Ce poste : ce qu'il faut donner à un autre
    VERIFIER(wcscmp(m.titre_ici, L"Cet ordinateur : ICI") == 0 && wcsstr(m.detail_ici, L"Port 47811. À saisir") == m.detail_ici);
    strcpy_s(s.adresses_ici, sizeof s.adresses_ici, "192.168.1.7");
    s.reglages.port_choisi = 47812;
    composer_postes(&s, &m);
    VERIFIER(wcsstr(m.detail_ici, L"Adresse 192.168.1.7, port 47812. ") == m.detail_ici);

    // Un poste de confiance suspendu : ses boutons changent
    s.confiance.postes[1].suspendu = 1;
    avant = m;
    composer_postes(&s, &m);
    VERIFIER(!memes_postes_montres(&avant, &m));
}

static int saisie(const WCHAR *nom, const WCHAR *port, VerdictSaisie voulu, const char *attendu)
{
    char texte[TAILLE_MAX_ADRESSE] = "";
    const VerdictSaisie rendu = composer_saisie(nom, port, texte);
    const int bon = rendu == voulu && (rendu != SAISIE_BONNE || strcmp(texte, attendu) == 0);
    if (!bon)
        printf("saisie « %ls » « %ls » : %d, « %s »\n", nom, port, (int)rendu, texte);
    return bon;
}

static void tester_saisie(void)
{
    WCHAR long_nom[TAILLE_MAX_ADRESSE];
    VERIFIER(saisie(L"SALON", L"", SAISIE_BONNE, "SALON") && saisie(L"  SALON ", L" 47900 ", SAISIE_BONNE, "SALON:47900"));
    VERIFIER(saisie(L"192.168.1.24", L"65535", SAISIE_BONNE, "192.168.1.24:65535"));
    // Port écrit à la suite du nom ; celui du champ l'emporte
    VERIFIER(saisie(L"SALON:47900", L"", SAISIE_BONNE, "SALON:47900") &&
             saisie(L"SALON:47900", L"50000", SAISIE_BONNE, "SALON:50000"));
    VERIFIER(saisie(L"", L"", SAISIE_NOM_REFUSE, "") && saisie(L"", L"47900", SAISIE_NOM_REFUSE, ""));
    VERIFIER(saisie(L"deux mots", L"", SAISIE_NOM_REFUSE, "") && saisie(L"a\"b", L"", SAISIE_NOM_REFUSE, ""));
    VERIFIER(saisie(L"SALON:80", L"", SAISIE_NOM_REFUSE, "") && saisie(L"SALON:", L"", SAISIE_NOM_REFUSE, ""));
    VERIFIER(saisie(L"SALON", L"80", SAISIE_PORT_REFUSE, "") && saisie(L"SALON", L"65536", SAISIE_PORT_REFUSE, "") &&
             saisie(L"SALON", L"４７９００", SAISIE_PORT_REFUSE, ""));
    wmemset(long_nom, L'a', _countof(long_nom) - 1);
    long_nom[_countof(long_nom) - 1] = 0;
    VERIFIER(saisie(long_nom, L"47900", SAISIE_NOM_REFUSE, ""));
}

static void tester_noms(void)
{
    VERIFIER(nom_sans_danger("PC-FIXE") && nom_sans_danger("fe80::1") && nom_sans_danger("Poste de Joël"));
    VERIFIER(!nom_sans_danger("") && !nom_sans_danger("a\nb") && !nom_sans_danger("a\"b") && !nom_sans_danger("a\\"));
}

static void tester_plein(void)
{
    memset(&s, 0, sizeof s);
    char nom[16];
    for (int k = 0; k < MAX_POSTES_APPAIRES; k++) {
        sprintf_s(nom, sizeof nom, "C%d", k);
        ajouter(&s.confiance, nom, "2026-12-03", 0);
        sprintf_s(nom, sizeof nom, "R%d", k);
        ajouter(&s.refuses, nom, "2026-12-03", 0);
    }
    for (int k = 0; k < MAX_PRESENTS; k++) {
        sprintf_s(nom, sizeof nom, "V%d", k);
        repondre(nom, PRESENCE_LIBRE, "");
    }
    for (int k = 0; k < MAX_CANDIDATS; k++)
        sprintf_s(s.reglages.candidats[s.reglages.nb_candidats++], TAILLE_MAX_ADRESSE, "A%d", k);
    composer_postes(&s, &m);
    VERIFIER(m.nombre == MAX_POSTES_MONTRES);
}

static void tester_liaison(void)
{
    LiaisonMontree l;
    EtatLiaison etat = { .etat = LIAISON_CONNECTEE, .autre = "SALON", .heure = 9, .minute = 5 };
    composer_liaison(&etat, SERVICE_RUNNING, &l);
    VERIFIER(wcscmp(l.titre, L"Connecté à SALON") == 0 && wcscmp(l.detail, L"Depuis 09:05.") == 0);
    VERIFIER(l.verdict == VERIFICATION_BONNE && l.action == SERVICE_A_SUSPENDRE);
    etat.pilote = PILOTE_EN_PANNE;
    composer_liaison(&etat, SERVICE_RUNNING, &l);
    VERIFIER(l.verdict == VERIFICATION_A_REGARDER);
    composer_liaison(NULL, SERVICE_PAUSED, &l);
    VERIFIER(l.action == SERVICE_A_REPRENDRE && wcscmp(l.titre, L"Partage en pause") == 0);
    composer_liaison(NULL, 0, &l);
    VERIFIER(l.action == SERVICE_SANS_ACTION && l.verdict == VERIFICATION_EN_DEFAUT);
    composer_liaison(NULL, SERVICE_DOSSIER_DOUTEUX, &l);
    VERIFIER(l.verdict == VERIFICATION_EN_DEFAUT && wcsstr(l.detail, L"Diagnostic"));
    composer_liaison(NULL, SERVICE_RUNNING, &l);
    VERIFIER(l.titre[0] && l.verdict == VERIFICATION_A_REGARDER);
    etat = (EtatLiaison){ .etat = LIAISON_RECHERCHE };
    composer_liaison(&etat, SERVICE_RUNNING, &l);
    VERIFIER(wcscmp(l.titre, L"Aucun ordinateur connecté") == 0 && l.verdict == VERIFICATION_A_REGARDER);
    // Tout état connu a un titre, qui commence par une majuscule
    for (uint32_t k = 0; k < NB_ETATS_LIAISON; k++) {
        etat = (EtatLiaison){ .etat = k, .autre = "SALON", .detail = "TIERS" };
        composer_liaison(&etat, SERVICE_RUNNING, &l);
        VERIFIER(l.titre[0] && !(l.titre[0] >= L'a' && l.titre[0] <= L'z'));
    }
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    tester_postes();
    tester_noms();
    tester_saisie();
    tester_plein();
    tester_liaison();
    printf(nb_echecs ? "%d échec(s)\n" : "Tout est bon\n", nb_echecs);
    return nb_echecs != 0;
}
