// Question de la mise à jour (question_mise_a_jour.h)
#include "question_mise_a_jour.h"

#include "attente_mise_a_jour.h"
#include "liste_postes.h"
#include "question_panneau.h"
#include "texte_liaison.h"
#include "textes.h"

#include <stdlib.h>
#include <wchar.h>

int mise_a_jour_possible(const EtatLiaison *etat)
{
    return etat->mise_a_jour.etape == MISE_A_JOUR_PROPOSEE || etat->mise_a_jour.etape == MISE_A_JOUR_ECARTEE;
}

static void dire_plus_disponible(HWND parent, ThemePanneau theme)
{
    montrer_message(parent, theme, lire_texte("update.title"), lire_texte("update.no_longer_available"),
                    MB_ICONINFORMATION);
}

static IssueQuestion transmettre(HWND parent, ThemePanneau theme, const EtatLiaison *montre, int acceptee)
{
    const ReponseIcone reponse = { .version = VERSION_ETAT_LIAISON, .sujet = SUJET_MISE_A_JOUR,
                                   .reponse = acceptee ? REPONSE_OUI : REPONSE_NON,
                                   .programme = montre->mise_a_jour.proposee };
    EtatLiaison ensuite = { 0 };
    // Le partage traite la réponse avant de servir la lecture suivante
    int transmise = repondre_au_partage(&reponse) && lire_etat_liaison(&ensuite) &&
                    comparer_versions(&ensuite.mise_a_jour.proposee, &reponse.programme) == 0;
    uint32_t etape = transmise ? ensuite.mise_a_jour.etape : MISE_A_JOUR_AUCUNE;
    if (acceptee && etape != MISE_A_JOUR_ACCEPTEE && etape != MISE_A_JOUR_INSTALLEE) {
        dire_plus_disponible(parent, theme);
        return QUESTION_SANS_OBJET;
    }
    if (acceptee)
        lancer_attente(&reponse.programme);
    return acceptee ? QUESTION_ACCEPTEE : QUESTION_REFUSEE;
}

static int ouverte;

IssueQuestion demander_la_mise_a_jour(HWND parent, ThemePanneau theme)
{
    EtatLiaison etat;
    if (ouverte || !lire_etat_liaison(&etat) || !mise_a_jour_possible(&etat))
        return QUESTION_SANS_OBJET;
    WCHAR autre[TAILLE_AUTRE_POSTE], instruction[TAILLE_TEXTE_MONTRE], contenu[TAILLE_TEXTE_MONTRE];
    char numero[TAILLE_NUMERO_VERSION];
    lire_nom_de_l_autre(&etat, autre);
    ecrire_numero_version(&etat.mise_a_jour.proposee, numero);
    composer_texte(instruction, _countof(instruction), "update.question", { "version", .utf8 = numero });
    composer_texte(contenu, _countof(contenu), "update.explanation", { "computer", autre });
    const Question question = { .titre = lire_texte("update.title"), .instruction = instruction,
                                .contenu = contenu,
                                .boutons = { { BOUTON_METTRE_A_JOUR, lire_texte("button.install") },
                                             { BOUTON_REFUSER_VERSION, lire_texte("button.skip_version") },
                                             { IDCANCEL, lire_texte("button.later") } },
                                .nb_boutons = 3, .son = MB_ICONINFORMATION };
    ouverte = 1;
    const int bouton = ouvrir_question(parent, theme, &question);
    ouverte = 0;
    if (bouton == IDCANCEL)
        return QUESTION_REMISE;
    return transmettre(parent, theme, &etat, bouton == BOUTON_METTRE_A_JOUR);
}

// --- Site officiel

int version_du_site_disponible(const EtatLiaison *etat)
{
    const uint32_t etape = etat->mise_a_jour.etape;
    return (etat->site.etape == SITE_DISPONIBLE || etat->site.etape == SITE_COUPURE) &&
           etape != MISE_A_JOUR_ACCEPTEE && etape != MISE_A_JOUR_INSTALLEE;
}

int transmettre_au_site(DemandeSite demande, const FichePoste *version)
{
    const ReponseIcone reponse = { .version = VERSION_ETAT_LIAISON, .sujet = SUJET_SITE,
                                   .reponse = (uint32_t)demande, .programme = *version };
    return repondre_au_partage(&reponse);
}

IssueQuestion demander_la_version_du_site(HWND parent, ThemePanneau theme)
{
    EtatLiaison etat, ensuite;
    if (ouverte || !lire_etat_liaison(&etat) || !version_du_site_disponible(&etat))
        return QUESTION_SANS_OBJET;
    WCHAR instruction[TAILLE_TEXTE_MONTRE];
    char numero[TAILLE_NUMERO_VERSION];
    ecrire_numero_version(&etat.site.version, numero);
    composer_texte(instruction, _countof(instruction), "update.question", { "version", .utf8 = numero });
    const Question question = { .titre = lire_texte("update.title"), .instruction = instruction,
                                .contenu = lire_texte("update.explanation_website"),
                                .boutons = { { BOUTON_METTRE_A_JOUR, lire_texte("button.install") },
                                             { IDCANCEL, lire_texte("button.later") } },
                                .nb_boutons = 2, .son = MB_ICONINFORMATION };
    ouverte = 1;
    const int bouton = ouvrir_question(parent, theme, &question);
    ouverte = 0;
    if (bouton != BOUTON_METTRE_A_JOUR)
        return QUESTION_REMISE;
    // Le partage traite la demande avant de servir la lecture suivante
    if (!transmettre_au_site(DEMANDE_INSTALLER, &etat.site.version) || !lire_etat_liaison(&ensuite) ||
        comparer_versions(&ensuite.site.version, &etat.site.version) != 0) {
        dire_plus_disponible(parent, theme);
        return QUESTION_SANS_OBJET;
    }
    lancer_attente(&etat.site.version);
    return QUESTION_ACCEPTEE;
}
