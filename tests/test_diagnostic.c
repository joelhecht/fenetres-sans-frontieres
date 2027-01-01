// Tests du diagnostic montré par l'icône : verdict et texte de chaque ligne, puis lecture d'un tube dont le serveur répond,
// se tait ou s'arrête.
#include "description_ecrans.h"
#include "diagnostic_poste.h"
#include "textes.h"
#include "lecture_tube.h"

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

static LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC];

static ReleveDiagnostic releve_sain(void)
{
    ReleveDiagnostic r = {
        .service = SERVICE_RUNNING,
        .lecture = LECTURE_FAITE,
        .partage = { .rejoueur = REJOUEUR_REPOND, .reponse_rejoueur_ms = 1, .ecrans_voulus = 3, .ecrans_presents = 3,
                     .ecrans_prets = 1, .barres = BARRES_ACCORDEES },
        .liaison_lue = 1,
        .liaison = { .etat = LIAISON_CONNECTEE, .autre = "PC-FIXE", .heure = 9, .minute = 5 },
        .windows = { 10, 0, 26300 },
    };
    return r;
}

// Vrai si la ligne a ce verdict et ce constat, et un conseil quand elle est en défaut
static int juge(const ReleveDiagnostic *r, int ligne, Verdict verdict, const WCHAR *constat)
{
    composer_diagnostic(r, lignes);
    if (lignes[ligne].verdict == verdict && wcscmp(lignes[ligne].constat, constat) == 0 &&
        (verdict != VERIFICATION_EN_DEFAUT || lignes[ligne].conseil[0]))
        return 1;
    printf("Obtenu : verdict %d, « %ls »\n", lignes[ligne].verdict, lignes[ligne].constat);
    return 0;
}

static void tester_lignes(void)
{
    ReleveDiagnostic r = releve_sain();
    WCHAR resume[64], texte[TAILLE_TEXTE_DIAGNOSTIC];
    composer_diagnostic(&r, lignes);
    VERIFIER(resumer_diagnostic(lignes, resume, _countof(resume)) == VERIFICATION_BONNE);
    VERIFIER(wcscmp(resume, L"Tout est en ordre") == 0);
    ecrire_diagnostic(lignes, texte, _countof(texte));
    VERIFIER(wcsstr(texte, L"✔  Service Windows : en marche\n✔  Partage : en marche, répond\n"
                           L"✔  Clavier sur l'écran de verrouillage : répond en 1 ms\n✔  Glisser-déposer : répond\n") == texte);
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_BONNE, L"3 sur 3, pilote normal"));
    VERIFIER(juge(&r, DIAG_LIAISON, VERIFICATION_BONNE, L"connecté à PC-FIXE depuis 09:05"));

    r.partage.rejoueur = REJOUEUR_FIGE;
    VERIFIER(juge(&r, DIAG_REJOUEUR, VERIFICATION_EN_DEFAUT, L"programme figé, pas de réponse"));
    VERIFIER(resumer_diagnostic(lignes, resume, _countof(resume)) == VERIFICATION_EN_DEFAUT);
    VERIFIER(wcscmp(resume, L"Problèmes trouvés : 1") == 0);
    r.partage.rejoueur = REJOUEUR_INJOIGNABLE;
    VERIFIER(juge(&r, DIAG_REJOUEUR, VERIFICATION_EN_DEFAUT, L"programme absent"));

    r = releve_sain();
    r.partage.cibles[CIBLES_ELEVEES].etat = CIBLES_PAS_VOULUES;
    VERIFIER(juge(&r, DIAG_CIBLES, VERIFICATION_BONNE, L"répond"));
    r.partage.cibles[CIBLES_ELEVEES].etat = CIBLES_FIGEES;
    VERIFIER(juge(&r, DIAG_CIBLES, VERIFICATION_EN_DEFAUT, L"programme des fenêtres élevées figé"));
    r.partage.cibles[CIBLES_ORDINAIRES].etat = CIBLES_ARRETEES;
    r.partage.cibles[CIBLES_ORDINAIRES].relance_ms = 3200;
    VERIFIER(juge(&r, DIAG_CIBLES, VERIFICATION_EN_DEFAUT, L"programme arrêté, relance dans 4 s"));

    r = releve_sain();
    r.partage.ecrans_presents = 2;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_EN_DEFAUT, L"2 sur 3 seulement"));
    r.partage.ecrans_prets = 0;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_A_REGARDER, L"en cours de création, 2 sur 3"));
    r.liaison.pilote = PILOTE_EN_PANNE;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_EN_DEFAUT, L"pilote d'écran virtuel en panne"));
    VERIFIER(!lignes[DIAG_ECRANS].reactivable);
    r.liaison.pilote = PILOTE_DESACTIVE;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_EN_DEFAUT, L"pilote d'écran virtuel désactivé"));
    VERIFIER(lignes[DIAG_ECRANS].reactivable);
    r.liaison.pilote = PILOTE_EN_REACTIVATION;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_A_REGARDER, L"réactivation en cours"));
    VERIFIER(!lignes[DIAG_ECRANS].reactivable);
    r.liaison.pilote = PILOTE_REACTIVATION_RATEE;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_EN_DEFAUT, L"la réactivation a échoué"));
    VERIFIER(!lignes[DIAG_ECRANS].reactivable);
    // Le bouton ne reste pas quand la liaison se coupe
    r.liaison.pilote = PILOTE_DESACTIVE;
    r.liaison.etat = LIAISON_COUPEE;
    composer_diagnostic(&r, lignes);
    VERIFIER(!lignes[DIAG_ECRANS].reactivable);

    r = releve_sain();
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_BONNE, L"comme sur PC-FIXE"));
    r.partage.barres = BARRES_DE_TAILLES_DIFFERENTES;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_A_REGARDER, L"pas de la même taille que sur PC-FIXE"));
    VERIFIER(lignes[DIAG_BARRES].conseil[0]);
    r.partage.barres = BARRES_SUR_D_AUTRES_BORDS;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_A_REGARDER, L"pas du même côté de l'écran que sur PC-FIXE"));
    r.partage.barres = BARRES_D_UN_SEUL_COTE;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_A_REGARDER, L"pas affichée sur les mêmes écrans que sur PC-FIXE"));
    VERIFIER(resumer_diagnostic(lignes, resume, _countof(resume)) == VERIFICATION_A_REGARDER);
    r.partage.barres_compensees = 1;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_BONNE,
                  L"pas affichée sur les mêmes écrans que sur PC-FIXE (écart compensé)"));
    VERIFIER(!lignes[DIAG_BARRES].conseil[0]);
    r.partage.barres = BARRES_ACCORDEES;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_BONNE, L"comme sur PC-FIXE"));
    r.partage.barres = BARRES_INCONNUES;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_SANS_OBJET, L"pas vérifié"));
    r.liaison.etat = LIAISON_COUPEE;
    VERIFIER(juge(&r, DIAG_BARRES, VERIFICATION_SANS_OBJET, L"en attente d'une connexion"));

    r = releve_sain();
    VERIFIER(juge(&r, DIAG_WINDOWS, VERIFICATION_BONNE, L"Windows 11 (26300)"));
    r.windows.construction = 22000;
    VERIFIER(juge(&r, DIAG_WINDOWS, VERIFICATION_BONNE, L"Windows 11 (22000)"));
    r.windows.construction = 19045;
    VERIFIER(juge(&r, DIAG_WINDOWS, VERIFICATION_SANS_OBJET, L"Windows 10 (19045), pas essayé avec Fenêtres sans frontières"));
    VERIFIER(lignes[DIAG_WINDOWS].conseil[0]);
    VERIFIER(resumer_diagnostic(lignes, resume, _countof(resume)) == VERIFICATION_BONNE);
    r.windows = (VersionSysteme){ 0 };
    VERIFIER(juge(&r, DIAG_WINDOWS, VERIFICATION_SANS_OBJET, L"pas vérifié"));

    r = releve_sain();
    r.partage.blocage_ms = 12400;
    VERIFIER(juge(&r, DIAG_PARTAGE, VERIFICATION_EN_DEFAUT, L"bloqué depuis 12 s"));

    // Sans l'autre poste, ni cibles ni écrans virtuels : ce n'est pas un défaut
    r = releve_sain();
    r.liaison.etat = LIAISON_RECHERCHE;
    r.partage.ecrans_presents = 0;
    VERIFIER(juge(&r, DIAG_ECRANS, VERIFICATION_SANS_OBJET, L"en attente d'une connexion"));
    VERIFIER(juge(&r, DIAG_LIAISON, VERIFICATION_A_REGARDER, L"recherche de PC-FIXE…"));
    r.liaison.autre[0] = 0;
    VERIFIER(juge(&r, DIAG_LIAISON, VERIFICATION_A_REGARDER, L"aucun ordinateur connecté"));
    r.logiciels = reconnaitre_logiciel(L"MouseWithoutBorders.exe");
    VERIFIER(juge(&r, DIAG_LOGICIELS, VERIFICATION_A_REGARDER, L"Mouse Without Borders en marche"));
    VERIFIER(resumer_diagnostic(lignes, resume, _countof(resume)) == VERIFICATION_A_REGARDER);
    VERIFIER(wcscmp(resume, L"Points à vérifier : 2") == 0);

    r = (ReleveDiagnostic){ .service = SERVICE_RUNNING, .lecture = LECTURE_MUETTE };
    VERIFIER(juge(&r, DIAG_PARTAGE, VERIFICATION_EN_DEFAUT, L"présent, mais ne répond pas"));
    VERIFIER(juge(&r, DIAG_REJOUEUR, VERIFICATION_SANS_OBJET, L"pas vérifié"));
    r.lecture = LECTURE_ABSENT;
    VERIFIER(juge(&r, DIAG_PARTAGE, VERIFICATION_EN_DEFAUT, L"absent"));
    r.service = SERVICE_STOPPED;
    VERIFIER(juge(&r, DIAG_SERVICE, VERIFICATION_EN_DEFAUT, L"arrêté"));
    VERIFIER(juge(&r, DIAG_PARTAGE, VERIFICATION_SANS_OBJET, L"absent, comme le service"));
    r.service = SERVICE_DOSSIER_DOUTEUX;
    VERIFIER(juge(&r, DIAG_SERVICE, VERIFICATION_EN_DEFAUT, L"arrêté") && wcsstr(lignes[DIAG_SERVICE].conseil, L"comptes"));
}

#define FORMAT_ESSAI L"\\\\.\\pipe\\PartageFenetresTestDiagnostic-%lu"

static void tester_tube(void)
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    WCHAR nom[64];
    swprintf(nom, _countof(nom), FORMAT_ESSAI, session);
    char recu[16] = "";
    VERIFIER(ouvrir_tube_du_partage(FORMAT_ESSAI, GENERIC_READ, 100) == INVALID_HANDLE_VALUE);
    VERIFIER(GetLastError() == ERROR_FILE_NOT_FOUND);
    HANDLE serveur = CreateNamedPipeW(nom, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_MESSAGE, 1, 64, 64, 0, NULL);
    HANDLE client = ouvrir_tube_du_partage(FORMAT_ESSAI, GENERIC_READ, 100);
    VERIFIER(serveur != INVALID_HANDLE_VALUE && client != INVALID_HANDLE_VALUE);
    // Une seule instance, déjà prise
    VERIFIER(ouvrir_tube_du_partage(FORMAT_ESSAI, GENERIC_READ, 100) == INVALID_HANDLE_VALUE);
    VERIFIER(GetLastError() != ERROR_FILE_NOT_FOUND);
    ULONGLONG debut = GetTickCount64();
    VERIFIER(lire_tube(client, recu, sizeof recu, 300) == 0 && GetLastError() == WAIT_TIMEOUT);
    VERIFIER(GetTickCount64() - debut < 1000);
    DWORD ecrits = 0;
    VERIFIER(WriteFile(serveur, "abc", 4, &ecrits, NULL));
    VERIFIER(lire_tube(client, recu, sizeof recu, 300) == 4 && strcmp(recu, "abc") == 0);
    CloseHandle(serveur);
    VERIFIER(lire_tube(client, recu, sizeof recu, 300) == 0 && GetLastError() == ERROR_BROKEN_PIPE);
    CloseHandle(client);
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    fixer_langue(L"fr");
    tester_lignes();
    tester_tube();
    printf("%d vérification(s), %d échec(s)\n", nb_verifications, nb_echecs);
    return nb_echecs != 0;
}
