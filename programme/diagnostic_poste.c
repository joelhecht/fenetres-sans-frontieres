// Rédaction du diagnostic de ce poste (diagnostic_poste.h)
#include "diagnostic_poste.h"

#include "description_ecrans.h"
#include "protocole.h"
#include "texte_liaison.h"
#include "textes.h"

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define PREMIERE_CONSTRUCTION_WINDOWS_11 22000

static void poser(LigneDiagnostic *ligne, Verdict verdict, const WCHAR *conseil, const WCHAR *constat)
{
    ligne->verdict = verdict;
    wcsncpy_s(ligne->constat, _countof(ligne->constat), constat, _TRUNCATE);
    wcsncpy_s(ligne->conseil, _countof(ligne->conseil), conseil, _TRUNCATE);
}

// conseil et constat : noms de textes ; conseil vaut NULL s'il n'y a rien à faire
static void juger(LigneDiagnostic *ligne, Verdict verdict, const char *conseil, const char *constat)
{
    poser(ligne, verdict, conseil ? lire_texte(conseil) : L"", lire_texte(constat));
}

static void juger_service(LigneDiagnostic *ligne, DWORD service)
{
    switch (service) {
    case SERVICE_RUNNING: juger(ligne, VERIFICATION_BONNE, NULL, "finding.running"); break;
    case SERVICE_PAUSED: juger(ligne, VERIFICATION_A_REGARDER, "advice.resume", "finding.paused"); break;
    case SERVICE_DOSSIER_DOUTEUX: juger(ligne, VERIFICATION_EN_DEFAUT, "notice.unsafe_settings", "finding.stopped"); break;
    case SERVICE_STOPPED: juger(ligne, VERIFICATION_EN_DEFAUT, "advice.restart_or_reinstall", "finding.stopped"); break;
    case 0: juger(ligne, VERIFICATION_EN_DEFAUT, "advice.reinstall", "finding.not_installed"); break;
    default: juger(ligne, VERIFICATION_A_REGARDER, "advice.one_minute", "finding.starting_or_stopping"); break;
    }
}

static void juger_partage(LigneDiagnostic *ligne, const ReleveDiagnostic *releve)
{
    const DiagnosticPartage *p = &releve->partage;
    switch (releve->lecture) {
    case LECTURE_FAITE: {
        WCHAR constat[_countof(ligne->constat)];
        if (!p->blocage_ms) {
            juger(ligne, VERIFICATION_BONNE, NULL, "finding.sharing_answers");
            break;
        }
        composer_texte(constat, _countof(constat), "finding.stuck", { "seconds", .nombre = p->blocage_ms / 1000 });
        poser(ligne, VERIFICATION_EN_DEFAUT, lire_texte("advice.pause_then_resume"), constat);
        break;
    }
    case LECTURE_MUETTE:
        juger(ligne, VERIFICATION_EN_DEFAUT, "advice.pause_then_resume", "finding.sharing_silent");
        break;
    case LECTURE_ILLISIBLE:
        juger(ligne, VERIFICATION_A_REGARDER, "advice.sign_in_again", "finding.other_version");
        break;
    default:
        if (releve->service == SERVICE_RUNNING)
            juger(ligne, VERIFICATION_EN_DEFAUT, "advice.restarting_one_minute", "finding.missing");
        else
            juger(ligne, VERIFICATION_SANS_OBJET, NULL, "finding.missing_like_service");
        break;
    }
}

static void juger_rejoueur(LigneDiagnostic *ligne, const DiagnosticPartage *p)
{
    if (p->rejoueur == REJOUEUR_REPOND) {
        WCHAR constat[_countof(ligne->constat)];
        composer_texte(constat, _countof(constat), "finding.answers_in",
                       { "milliseconds", .nombre = p->reponse_rejoueur_ms });
        poser(ligne, VERIFICATION_BONNE, L"", constat);
    } else if (p->rejoueur == REJOUEUR_FIGE) {
        juger(ligne, VERIFICATION_EN_DEFAUT, "advice.restarting_few_seconds", "finding.program_frozen");
    } else {
        juger(ligne, VERIFICATION_EN_DEFAUT, "advice.local_keyboard", "finding.program_missing");
    }
}

static void juger_cibles(LigneDiagnostic *ligne, const DiagnosticPartage *p)
{
    // Le second processus sert les fenêtres élevées
    static const char *const FIGEES[NB_PROCESSUS_CIBLES] = { "finding.drag_frozen", "finding.drag_admin_frozen" };
    static const char *const ARRETEES[NB_PROCESSUS_CIBLES] = { "finding.drag_stopped",
                                                                "finding.drag_admin_stopped" };
    int repondent = 0, au_demarrage = 0;
    for (int i = 0; i < NB_PROCESSUS_CIBLES; i++) {
        uint32_t etat = p->cibles[i].etat;
        if (etat == CIBLES_FIGEES) {
            juger(ligne, VERIFICATION_EN_DEFAUT, "advice.drag_frozen", FIGEES[i]);
            return;
        }
        if (etat == CIBLES_ARRETEES) {
            WCHAR constat[_countof(ligne->constat)];
            composer_texte(constat, _countof(constat), ARRETEES[i],
                           { "seconds", .nombre = (p->cibles[i].relance_ms + 999) / 1000 });
            poser(ligne, VERIFICATION_EN_DEFAUT, lire_texte("advice.drag_coming_back"), constat);
            return;
        }
        repondent += etat == CIBLES_REPONDENT;
        au_demarrage += etat == CIBLES_AU_DEMARRAGE;
    }
    if (au_demarrage)
        juger(ligne, VERIFICATION_A_REGARDER, "advice.few_seconds", "finding.starting");
    else if (repondent)
        juger(ligne, VERIFICATION_BONNE, NULL, "finding.answers");
    else
        juger(ligne, VERIFICATION_SANS_OBJET, NULL, "finding.not_in_use");
}

static void juger_nombre_d_ecrans(LigneDiagnostic *ligne, const DiagnosticPartage *p)
{
    WCHAR constat[_countof(ligne->constat)];
    const char *nom = "finding.screens_good", *conseil = NULL;
    Verdict verdict = VERIFICATION_BONNE;
    unsigned presents = p->ecrans_presents;
    if (!p->ecrans_prets) {
        nom = "finding.screens_starting";
        conseil = "advice.few_seconds";
        verdict = VERIFICATION_A_REGARDER;
    } else if (p->ecrans_presents < p->ecrans_voulus) {
        nom = "finding.screens_missing";
        conseil = "advice.screens_coming_back";
        verdict = VERIFICATION_EN_DEFAUT;
    } else {
        presents = p->ecrans_voulus;
    }
    composer_texte(constat, _countof(constat), nom, { "found", .nombre = presents },
                   { "expected", .nombre = p->ecrans_voulus });
    poser(ligne, verdict, conseil ? lire_texte(conseil) : L"", constat);
}

static void juger_ecrans(LigneDiagnostic *ligne, const DiagnosticPartage *p, uint32_t pilote)
{
    if (pilote == PILOTE_EN_PANNE)
        juger(ligne, VERIFICATION_EN_DEFAUT, "advice.restart_or_reinstall", "finding.driver_failed");
    else if (pilote == PILOTE_DESACTIVE)
        juger(ligne, VERIFICATION_EN_DEFAUT, "advice.reactivate", "finding.driver_disabled");
    else if (pilote == PILOTE_EN_REACTIVATION)
        juger(ligne, VERIFICATION_A_REGARDER, "advice.few_seconds", "finding.reactivating");
    else if (pilote == PILOTE_REACTIVATION_RATEE)
        juger(ligne, VERIFICATION_EN_DEFAUT, "advice.restart", "finding.reactivation_failed");
    else
        juger_nombre_d_ecrans(ligne, p);
    ligne->reactivable = pilote == PILOTE_DESACTIVE;
}

static void juger_barres(LigneDiagnostic *ligne, const DiagnosticPartage *p, const EtatLiaison *etat)
{
    const uint32_t barres = p->barres;
    static const char *const CONSTATS[NB_ACCORDS_BARRES] = {
        [BARRES_ACCORDEES] = "finding.taskbars_match",
        [BARRES_DE_TAILLES_DIFFERENTES] = "finding.taskbars_size",
        [BARRES_SUR_D_AUTRES_BORDS] = "finding.taskbars_edge",
        [BARRES_D_UN_SEUL_COTE] = "finding.taskbars_screens",
    };
    if (barres == BARRES_INCONNUES || barres >= NB_ACCORDS_BARRES) {
        juger(ligne, VERIFICATION_SANS_OBJET, NULL, "finding.not_checked");
        return;
    }
    WCHAR constat[_countof(ligne->constat)], autre[TAILLE_AUTRE_POSTE];
    lire_nom_de_l_autre(etat, autre);
    composer_texte(constat, _countof(constat), CONSTATS[barres], { "computer", autre });
    if (barres == BARRES_ACCORDEES) {
        poser(ligne, VERIFICATION_BONNE, L"", constat);
    } else if (p->barres_compensees) {
        WCHAR compense[_countof(ligne->constat)];
        composer_texte(compense, _countof(compense), "finding.taskbars_compensated", { "finding", constat });
        poser(ligne, VERIFICATION_BONNE, L"", compense);
    } else {
        poser(ligne, VERIFICATION_A_REGARDER, lire_texte("advice.taskbars"), constat);
    }
}

static void juger_liaison(LigneDiagnostic *liaison, LigneDiagnostic *versions, const EtatLiaison *etat)
{
    WCHAR texte[_countof(liaison->constat)], constat[_countof(versions->constat)], conseil[TAILLE_TEXTE_VERSIONS],
        autre[TAILLE_AUTRE_POSTE];
    lire_nom_de_l_autre(etat, autre);
    decrire_liaison(etat, texte, _countof(texte));
    // La version du protocole est vérifiée avant toute liaison
    juger(versions, VERIFICATION_SANS_OBJET, NULL, "finding.versions_unknown");
    if (etat->etat == LIAISON_CONNECTEE || etat->etat == LIAISON_COUPEE) {
        composer_texte(constat, _countof(constat), "finding.compatible",
                       { "this_protocol", .nombre = VERSION_PROTOCOLE });
        poser(versions, VERIFICATION_BONNE, L"", constat);
    }
    switch (etat->etat) {
    case LIAISON_CONNECTEE: poser(liaison, VERIFICATION_BONNE, L"", texte); break;
    case LIAISON_COUPEE:
        composer_texte(conseil, _countof(conseil), "advice.check_network", { "computer", autre });
        poser(liaison, VERIFICATION_A_REGARDER, conseil, texte);
        break;
    case LIAISON_VERSIONS_DIFFERENTES:
        expliquer_versions_differentes(etat, conseil, _countof(conseil));
        composer_texte(constat, _countof(constat), "finding.incompatible",
                       { "other_protocol", .nombre = etat->protocole_autre }, { "computer", autre },
                       { "this_protocol", .nombre = VERSION_PROTOCOLE });
        poser(versions, VERIFICATION_EN_DEFAUT, conseil, constat);
        poser(liaison, VERIFICATION_A_REGARDER, L"", texte);
        break;
    case LIAISON_MODE_ESSAI: juger(liaison, VERIFICATION_SANS_OBJET, NULL, "finding.paused"); break;
    case LIAISON_ATTENDU_OCCUPE:
    case LIAISON_REFUSE_PAR_ATTENDU:
    case LIAISON_ATTENDU_ABSENT: poser(liaison, VERIFICATION_A_REGARDER, lire_texte("advice.choose"), texte); break;
    case LIAISON_RECHERCHE:
        if (!etat->autre[0]) {
            juger(liaison, VERIFICATION_A_REGARDER, "advice.choose", "finding.no_computer");
            break;
        }
        composer_texte(conseil, _countof(conseil), "advice.check_computer", { "computer", autre });
        poser(liaison, VERIFICATION_A_REGARDER, conseil, texte);
        break;
    default: poser(liaison, VERIFICATION_A_REGARDER, lire_texte("advice.few_seconds"), texte); break;
    }
}

static void juger_logiciels(LigneDiagnostic *ligne, LogicielsSemblables logiciels)
{
    if (!logiciels) {
        juger(ligne, VERIFICATION_BONNE, NULL, "finding.no_program");
        return;
    }
    WCHAR noms[192], constat[_countof(ligne->constat)], conseil[_countof(ligne->conseil)];
    nommer_logiciels(logiciels, noms, _countof(noms));
    composer_texte(constat, _countof(constat), "finding.programs_running", { "programs", noms });
    composer_texte(conseil, _countof(conseil), "advice.quit_programs", { "programs", noms });
    poser(ligne, VERIFICATION_A_REGARDER, conseil, constat);
}

// Windows 11 porte lui aussi le numéro 10.0 : seule la construction le distingue
static void juger_windows(LigneDiagnostic *ligne, VersionSysteme windows)
{
    if (!windows.construction)
        return;
    const int essaye = windows.construction >= PREMIERE_CONSTRUCTION_WINDOWS_11;
    WCHAR nom[32], constat[_countof(ligne->constat)];
    _snwprintf_s(nom, _countof(nom), _TRUNCATE, L"Windows %d (%u)", essaye ? 11 : 10, windows.construction);
    if (essaye) {
        poser(ligne, VERIFICATION_BONNE, L"", nom);
        return;
    }
    // Pas un défaut à corriger : le résumé peut rester « Tout est en ordre »
    composer_texte(constat, _countof(constat), "finding.windows_untested", { "windows", nom });
    poser(ligne, VERIFICATION_SANS_OBJET, lire_texte("advice.windows_untested"), constat);
}

void composer_diagnostic(const ReleveDiagnostic *releve, LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC])
{
    static const char *const PARTIES[NB_LIGNES_DIAGNOSTIC] = {
        "check.service", "check.sharing",   "check.keyboard",  "check.drag_and_drop",
        "check.screens",  "check.taskbars",  "check.connection", "check.versions",
        "check.other_programs", "check.windows",
    };
    for (int i = 0; i < NB_LIGNES_DIAGNOSTIC; i++) {
        lignes[i].partie = lire_texte(PARTIES[i]);
        lignes[i].reactivable = 0;
        juger(&lignes[i], VERIFICATION_SANS_OBJET, NULL, "finding.not_checked");
    }
    juger_service(&lignes[DIAG_SERVICE], releve->service);
    juger_partage(&lignes[DIAG_PARTAGE], releve);
    juger_logiciels(&lignes[DIAG_LOGICIELS], releve->logiciels);
    juger_windows(&lignes[DIAG_WINDOWS], releve->windows);
    if (releve->liaison_lue)
        juger_liaison(&lignes[DIAG_LIAISON], &lignes[DIAG_VERSIONS], &releve->liaison);
    if (releve->lecture != LECTURE_FAITE)
        return;
    juger_rejoueur(&lignes[DIAG_REJOUEUR], &releve->partage);
    // Les cibles et les écrans virtuels ne vivent qu'avec l'autre poste
    if (releve->liaison_lue && releve->liaison.etat == LIAISON_CONNECTEE) {
        juger_cibles(&lignes[DIAG_CIBLES], &releve->partage);
        juger_ecrans(&lignes[DIAG_ECRANS], &releve->partage, releve->liaison.pilote);
        juger_barres(&lignes[DIAG_BARRES], &releve->partage, &releve->liaison);
    } else {
        juger(&lignes[DIAG_CIBLES], VERIFICATION_SANS_OBJET, NULL, "finding.waiting_for_connection");
        juger(&lignes[DIAG_ECRANS], VERIFICATION_SANS_OBJET, NULL, "finding.waiting_for_connection");
        juger(&lignes[DIAG_BARRES], VERIFICATION_SANS_OBJET, NULL, "finding.waiting_for_connection");
    }
}

Verdict resumer_diagnostic(const LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC], WCHAR *texte, size_t taille)
{
    int defauts = 0, a_regarder = 0;
    for (int i = 0; i < NB_LIGNES_DIAGNOSTIC; i++) {
        defauts += lignes[i].verdict == VERIFICATION_EN_DEFAUT;
        a_regarder += lignes[i].verdict == VERIFICATION_A_REGARDER;
    }
    if (defauts)
        composer_texte(texte, taille, "diagnostics.problems", { "count", .nombre = (unsigned)defauts });
    else if (a_regarder)
        composer_texte(texte, taille, "diagnostics.to_check", { "count", .nombre = (unsigned)a_regarder });
    else
        wcsncpy_s(texte, taille, lire_texte("diagnostics.all_good"), _TRUNCATE);
    return defauts ? VERIFICATION_EN_DEFAUT : a_regarder ? VERIFICATION_A_REGARDER : VERIFICATION_BONNE;
}

void ecrire_diagnostic(const LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC], WCHAR *texte, size_t taille)
{
    static const WCHAR *const MARQUES[] = { L"✔", L"—", L"⚠", L"✖" };
    texte[0] = 0;
    for (int i = 0; i < NB_LIGNES_DIAGNOSTIC; i++) {
        WCHAR ligne[700], constat[400];
        composer_texte(constat, _countof(constat), "diagnostics.line", { "check", lignes[i].partie },
                       { "finding", lignes[i].constat });
        _snwprintf_s(ligne, _countof(ligne), _TRUNCATE, L"%ls%ls  %ls%ls%ls", i ? L"\n" : L"",
                     MARQUES[lignes[i].verdict], constat, lignes[i].conseil[0] ? L"\n      " : L"", lignes[i].conseil);
        wcsncat_s(texte, taille, ligne, _TRUNCATE);
    }
}
