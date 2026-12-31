// Postes et liaison pour la page Ordinateurs du panneau (postes_montres.h)
#include "postes_montres.h"

#include "protocole.h"
#include "texte_liaison.h"
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

int nom_sans_danger(const char *nom)
{
    for (const char *c = nom; *c; c++)
        if ((unsigned char)*c < 0x20 || *c == 0x7F || *c == '"' || *c == '\\')
            return 0;
    return nom[0] != 0;
}

// En UTF-8, sans les espaces autour. Renvoie 0 si le texte est trop long.
static int lire_champ(const WCHAR *saisi, char *texte, int taille)
{
    saisi += wcsspn(saisi, L" ");
    int n = (int)wcslen(saisi);
    while (n > 0 && saisi[n - 1] == L' ')
        n--;
    const int ecrits = n ? WideCharToMultiByte(CP_UTF8, 0, saisi, n, texte, taille - 1, NULL, NULL) : 0;
    texte[ecrits] = 0;
    return !n || ecrits;
}

VerdictSaisie composer_saisie(const WCHAR *nom, const WCHAR *port, char texte[TAILLE_MAX_ADRESSE])
{
    char lu[TAILLE_MAX_ADRESSE], seul[TAILLE_MAX_ADRESSE], chiffres[16];
    if (!lire_champ(nom, lu, sizeof lu) || !adresse_valide(lu, strlen(lu)) || !nom_sans_danger(lu))
        return SAISIE_NOM_REFUSE;
    uint16_t numero = separer_port(lu, seul);
    // Un seul « : » annonce un port : il devait convenir
    const char *deux_points = strchr(seul, ':');
    if (deux_points && !strchr(deux_points + 1, ':'))
        return SAISIE_NOM_REFUSE;
    if (!lire_champ(port, chiffres, sizeof chiffres))
        return SAISIE_PORT_REFUSE;
    if (chiffres[0] && !(numero = lire_port(chiffres, strlen(chiffres))))
        return SAISIE_PORT_REFUSE;
    if (!numero) {
        strcpy_s(texte, TAILLE_MAX_ADRESSE, seul);
        return SAISIE_BONNE;
    }
    if (deux_points || _snprintf_s(texte, TAILLE_MAX_ADRESSE, _TRUNCATE, "%s:%u", seul, (unsigned)numero) < 0)
        return SAISIE_NOM_REFUSE;
    return SAISIE_BONNE;
}

int lire_listes_montrees(SourcesPostes *sources)
{
    Rangement copies;
    int ligne;
    DWORD taille = sizeof sources->ce_poste;
    if (!GetComputerNameA(sources->ce_poste, &taille))
        sources->ce_poste[0] = 0;
    if (!rangement_des_copies(&copies) || !charger_postes_appaires(&copies, &sources->confiance, &ligne) ||
        !charger_reglages(&copies, &sources->reglages, &ligne))
        return 0;
    // Une liste des refusés abîmée compte pour vide, comme pour le partage
    if (!charger_postes_refuses(&copies, &sources->refuses, &ligne))
        memset(&sources->refuses, 0, sizeof sources->refuses);
    return 1;
}

static void en_large(const char *texte, WCHAR *large, int taille)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, texte, -1, large, taille))
        large[0] = 0;
}

static const PosteAppaire *chercher(const PostesAppaires *liste, const char *nom)
{
    for (int k = 0; k < liste->nombre; k++)
        if (_stricmp(liste->postes[k].nom, nom) == 0)
            return &liste->postes[k];
    return NULL;
}

static const PostePresent *vu(const SourcesPostes *s, const char *nom)
{
    for (int k = 0; k < s->presents.nombre; k++)
        if (_stricmp(s->presents.postes[k].nom, nom) == 0)
            return &s->presents.postes[k];
    return NULL;
}

static int relie_a(const SourcesPostes *s, const char *nom)
{
    const uint32_t etat = s->etat.etat;
    return s->etat_lu && _stricmp(s->etat.autre, nom) == 0 &&
           (etat == LIAISON_CONNEXION || etat == LIAISON_CONNECTEE || etat == LIAISON_COUPEE || etat == LIAISON_APPAIRAGE);
}

// Lié à un troisième poste, ou en pause : il ne répondrait pas
static int occupe(const SourcesPostes *s, const PostePresent *present)
{
    return present && (present->etat == PRESENCE_PAUSE ||
                       (present->etat == PRESENCE_LIE && _stricmp(present->lie_a, s->ce_poste) != 0));
}

// date : AAAA-MM-JJ
static void lire_date(const char *date, WCHAR texte[TAILLE_DATE_MONTREE])
{
    unsigned annee, mois, jour;
    texte[0] = 0;
    if (strlen(date) == 10 && sscanf_s(date, "%4u-%2u-%2u", &annee, &mois, &jour) == 3)
        ecrire_date(&(SYSTEMTIME){ .wYear = (WORD)annee, .wMonth = (WORD)mois, .wDay = (WORD)jour }, texte);
}

// Écart de version avec un poste vu sur le réseau, à la suite de sa situation
static const char *ecart_de_version(const PostePresent *present)
{
    return present->protocole < VERSION_PROTOCOLE   ? "computers.state_older"
           : present->protocole > VERSION_PROTOCOLE ? "computers.state_newer"
                                                    : "computers.state";
}

static void decrire_presence(const SourcesPostes *s, const PosteMontre *m, const PostePresent *present, const char *date,
                             WCHAR *texte, int taille)
{
    WCHAR situation[TAILLE_TEXTE_MONTRE], autre[TAILLE_MAX_NOM_POSTE], jour[TAILLE_DATE_MONTREE];
    char numero[TAILLE_NUMERO_VERSION];
    if (m->relie) {
        if (lire_version_de(&s->etat, m->nom, numero))
            composer_texte(texte, taille, "computers.state_version", { "state", lire_texte("state.connected") },
                           { "version", .utf8 = numero });
        else
            composer_texte(texte, taille, "computers.state", { "state", lire_texte("state.connected") });
    } else if (!present) {
        lire_date(date, jour);
        if (s->recherche_finie)
            composer_texte(texte, taille, "computers.not_found", { "date", jour });
        else
            wcsncpy_s(texte, taille, lire_texte("computers.searching"), _TRUNCATE);
    } else {
        en_large(present->lie_a, autre, _countof(autre));
        if (present->etat == PRESENCE_PAUSE)
            composer_texte(situation, _countof(situation), "state.sharing_paused", { "computer", m->titre });
        else if (occupe(s, present))
            composer_texte(situation, _countof(situation), "state.busy", { "other_computer", autre });
        else
            wcsncpy_s(situation, _countof(situation), lire_texte("state.available"), _TRUNCATE);
        composer_texte(texte, taille, ecart_de_version(present), { "state", situation });
    }
    if (present) {
        WCHAR adresse[TAILLE_MAX_ADRESSE_IP + 4];
        swprintf(adresse, _countof(adresse), L" %hs.", present->adresse);
        wcsncat_s(texte, taille, adresse, _TRUNCATE);
    }
}

static PosteMontre *ajouter(PostesMontres *montres, GenreMontre genre, const char *nom)
{
    PosteMontre *m = &montres->postes[montres->nombre++];
    m->genre = genre;
    strcpy_s(m->nom, sizeof m->nom, nom);
    WCHAR large[TAILLE_MAX_ADRESSE];
    en_large(nom, large, _countof(large));
    wcsncpy_s(m->titre, _countof(m->titre), large, _TRUNCATE);
    return m;
}

void composer_postes(const SourcesPostes *s, PostesMontres *montres)
{
    WCHAR jour[TAILLE_DATE_MONTREE];
    memset(montres, 0, sizeof *montres);
    for (int k = 0; k < s->confiance.nombre; k++) {
        const PosteAppaire *a = &s->confiance.postes[k];
        const PostePresent *present = vu(s, a->nom);
        PosteMontre *m = ajouter(montres, POSTE_DE_CONFIANCE, a->nom);
        m->suspendu = a->suspendu != 0;
        m->relie = relie_a(s, a->nom);
        m->connectable = !m->suspendu && !m->relie && !occupe(s, present) && nom_sans_danger(a->nom);
        if (m->suspendu)
            wcsncpy_s(m->detail, _countof(m->detail), lire_texte("computers.paused"), _TRUNCATE);
        else
            decrire_presence(s, m, present, a->date, m->detail, _countof(m->detail));
    }
    for (int k = 0; k < s->refuses.nombre; k++) {
        const PosteAppaire *a = &s->refuses.postes[k];
        PosteMontre *m = ajouter(montres, POSTE_REFUSE, a->nom);
        lire_date(a->date, jour);
        composer_texte(m->detail, _countof(m->detail), "computers.blocked", { "date", jour });
    }
    for (int k = 0; k < s->presents.nombre; k++) {
        const PostePresent *present = &s->presents.postes[k];
        if (chercher(&s->confiance, present->nom) || chercher(&s->refuses, present->nom))
            continue;
        PosteMontre *m = ajouter(montres, POSTE_VU, present->nom);
        m->relie = relie_a(s, present->nom);
        m->connectable = !m->relie && !occupe(s, present) && nom_sans_danger(present->nom);
        decrire_presence(s, m, present, "", m->detail, _countof(m->detail));
    }
    for (int k = 0; k < s->reglages.nb_candidats; k++) {
        char seul[TAILLE_MAX_ADRESSE];
        WCHAR large[TAILLE_MAX_ADRESSE];
        const uint16_t port = separer_port(s->reglages.candidats[k], seul);
        PosteMontre *m = ajouter(montres, POSTE_AJOUTE, s->reglages.candidats[k]);
        en_large(seul, large, _countof(large));
        wcsncpy_s(m->titre, _countof(m->titre), large, _TRUNCATE);
        m->connectable = nom_sans_danger(m->nom);
        if (port)
            composer_texte(m->detail, _countof(m->detail), "computers.never_connected_port",
                           { "port", .nombre = port });
        else
            wcsncpy_s(m->detail, _countof(m->detail), lire_texte("computers.never_connected"), _TRUNCATE);
    }
    const unsigned port_ici = port_reglages(&s->reglages);
    composer_texte(montres->titre_ici, _countof(montres->titre_ici), "computers.this_one_named",
                   { "computer", .utf8 = s->ce_poste });
    if (s->adresses_ici[0])
        composer_texte(montres->detail_ici, _countof(montres->detail_ici), "computers.address",
                       { "address", .utf8 = s->adresses_ici }, { "port", .nombre = port_ici });
    else
        composer_texte(montres->detail_ici, _countof(montres->detail_ici), "computers.port",
                       { "port", .nombre = port_ici });
}

int memes_postes_montres(const PostesMontres *a, const PostesMontres *b)
{
    if (a->nombre != b->nombre)
        return 0;
    for (int i = 0; i < a->nombre; i++) {
        const PosteMontre *x = &a->postes[i], *y = &b->postes[i];
        if (x->genre != y->genre || x->suspendu != y->suspendu || x->connectable != y->connectable ||
            strcmp(x->nom, y->nom) != 0)
            return 0;
    }
    return 1;
}

static void remplir(LiaisonMontree *m, Verdict verdict, ActionService action, const WCHAR *titre, const WCHAR *detail)
{
    m->verdict = verdict;
    m->action = action;
    wcsncpy_s(m->titre, _countof(m->titre), titre, _TRUNCATE);
    wcsncpy_s(m->detail, _countof(m->detail), detail, _TRUNCATE);
}

void composer_liaison(const EtatLiaison *etat, DWORD service, LiaisonMontree *m)
{
    memset(m, 0, sizeof *m);
    if (!service) {
        remplir(m, VERIFICATION_EN_DEFAUT, SERVICE_SANS_ACTION, lire_texte("connection.incomplete"),
                lire_texte("connection.reinstall"));
        return;
    }
    if (service == SERVICE_PAUSED) {
        remplir(m, VERIFICATION_SANS_OBJET, SERVICE_A_REPRENDRE, lire_texte("connection.paused"),
                lire_texte("connection.resume"));
        return;
    }
    if (service != SERVICE_RUNNING) {
        remplir(m, VERIFICATION_EN_DEFAUT, SERVICE_SANS_ACTION, lire_texte("connection.stopped"),
                lire_texte("connection.see_diagnostics"));
        return;
    }
    if (!etat) {
        remplir(m, VERIFICATION_A_REGARDER, SERVICE_A_SUSPENDRE, lire_texte("connection.starting"), L"");
        return;
    }
    WCHAR titre[TAILLE_TEXTE_MONTRE], detail[TAILLE_TEXTE_MONTRE] = L"";
    if (etat->etat == LIAISON_CONNECTEE) {
        WCHAR autre[TAILLE_AUTRE_POSTE];
        en_large(etat->autre, autre, _countof(autre));
        composer_texte(titre, _countof(titre), "connection.connected", { "computer", autre });
        if (etat->pilote != PILOTE_NORMAL)
            remplir(m, VERIFICATION_A_REGARDER, SERVICE_A_SUSPENDRE, titre,
                    lire_texte("connection.without_screens"));
        else {
            WCHAR heure[TAILLE_DATE_MONTREE];
            ecrire_heure(etat->heure, etat->minute, heure);
            composer_texte(detail, _countof(detail), "connection.since", { "time", heure });
            remplir(m, VERIFICATION_BONNE, SERVICE_A_SUSPENDRE, titre, detail);
        }
        return;
    }
    if (etat->etat == LIAISON_RECHERCHE && !etat->autre[0]) {
        remplir(m, VERIFICATION_A_REGARDER, SERVICE_A_SUSPENDRE, lire_texte("connection.none"),
                lire_texte("connection.choose"));
        return;
    }
    decrire_liaison(etat, titre, _countof(titre));
    titre[0] = towupper(titre[0]);
    switch (etat->etat) {
    case LIAISON_RECHERCHE:
    case LIAISON_ATTENDU_ABSENT:
        wcsncpy_s(detail, _countof(detail), lire_texte("connection.check_computer"), _TRUNCATE);
        break;
    case LIAISON_APPAIRAGE:
        wcsncpy_s(detail, _countof(detail), lire_texte("connection.compare_codes"), _TRUNCATE);
        break;
    case LIAISON_VERSIONS_DIFFERENTES:
        wcsncpy_s(detail, _countof(detail), lire_texte("connection.see_updates"), _TRUNCATE);
        break;
    default: break;
    }
    remplir(m, VERIFICATION_A_REGARDER, SERVICE_A_SUSPENDRE, titre, detail);
}
