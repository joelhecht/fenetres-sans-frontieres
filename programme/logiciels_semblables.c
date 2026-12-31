// Détection des logiciels de partage de souris et de clavier (logiciels_semblables.h)
#include "logiciels_semblables.h"

#include "textes.h"

#include <wtsapi32.h>

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

// L'ordre donne le bit de chaque logiciel. Mouse Without Borders existe seul, ou comme module de PowerToys (NULL ici),
// qui traduit son nom et se désactive dans ses réglages.
static const WCHAR *const NOMS[] = { NULL,          L"Synergy",        L"Deskflow",     L"Input Leap", L"Barrier",
                                     L"ShareMouse", L"Input Director", L"Multiplicity", L"Lan Mouse",
                                     L"Mouse Without Borders" };

static const struct {
    const WCHAR *programme;
    int logiciel;  // indice dans NOMS
} PROGRAMMES[] = {
    { L"PowerToys.MouseWithoutBorders.exe", 0 },
    { L"synergy-core.exe", 1 },
    { L"synergys.exe", 1 },
    { L"synergyc.exe", 1 },
    { L"deskflow-core.exe", 2 },
    { L"deskflow-server.exe", 2 },
    { L"deskflow-client.exe", 2 },
    { L"input-leaps.exe", 3 },
    { L"input-leapc.exe", 3 },
    { L"barriers.exe", 4 },
    { L"barrierc.exe", 4 },
    { L"ShareMouse.exe", 5 },
    { L"InputDirector.exe", 6 },
    { L"multipl2.exe", 7 },
    { L"multipl2_64.exe", 7 },
    { L"multi2_64.exe", 7 },
    { L"multiplv64.exe", 7 },
    { L"lan-mouse.exe", 8 },
    { L"MouseWithoutBorders.exe", 9 },
};

static const WCHAR *nom_montre(size_t logiciel)
{
    return NOMS[logiciel] ? NOMS[logiciel] : lire_texte("conflicts.powertoys_module");
}

LogicielsSemblables reconnaitre_logiciel(const WCHAR *programme)
{
    for (size_t i = 0; i < _countof(PROGRAMMES); i++)
        if (_wcsicmp(programme, PROGRAMMES[i].programme) == 0)
            return 1u << PROGRAMMES[i].logiciel;
    return 0;
}

int chercher_logiciels_semblables(LogicielsSemblables *trouves)
{
    DWORD session = 0, nombre = 0;
    WTS_PROCESS_INFOW *processus = NULL;
    *trouves = 0;
    // Donne aussi le nom des processus élevés ou du compte SYSTEM, sans droit particulier
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
        !WTSEnumerateProcessesW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &processus, &nombre))
        return 0;
    for (DWORD i = 0; i < nombre; i++)
        if (processus[i].SessionId == session && processus[i].pProcessName)
            *trouves |= reconnaitre_logiciel(processus[i].pProcessName);
    WTSFreeMemory(processus);
    return 1;
}

LogicielsSemblables logiciels_a_signaler(LogicielsSemblables presents, ULONGLONG maintenant, ULONGLONG vus[32])
{
    LogicielsSemblables nouveaux = 0;
    for (int i = 0; i < 32; i++) {
        if (!(presents & (1u << i)))
            continue;
        if (!vus[i] || maintenant - vus[i] >= ABSENCE_LOGICIEL_MS)
            nouveaux |= 1u << i;
        vus[i] = maintenant;
    }
    return nouveaux;
}

void nommer_logiciels(LogicielsSemblables logiciels, WCHAR *texte, size_t taille)
{
    texte[0] = 0;
    for (size_t i = 0; i < _countof(NOMS); i++) {
        if (!(logiciels & (1u << i)))
            continue;
        const LogicielsSemblables suivants = logiciels >> (i + 1);
        if (texte[0] && !suivants) {
            WCHAR debut[256];
            wcsncpy_s(debut, _countof(debut), texte, _TRUNCATE);
            composer_texte(texte, taille, "conflicts.list", { "start", debut }, { "last", nom_montre(i) });
            return;
        }
        if (texte[0])
            wcsncat_s(texte, taille, L", ", _TRUNCATE);
        wcsncat_s(texte, taille, nom_montre(i), _TRUNCATE);
    }
}

void texte_avis_logiciels(LogicielsSemblables logiciels, WCHAR *texte, size_t taille)
{
    WCHAR noms[192];
    nommer_logiciels(logiciels, noms, _countof(noms));
    composer_texte(texte, taille, "notice.conflicts", { "programs", noms });
}

void texte_conseil_logiciels(LogicielsSemblables logiciels, WCHAR *texte, size_t taille)
{
    WCHAR noms[192] = L"", ligne[TAILLE_TEXTE_MONTRE];
    for (size_t i = 0; i < _countof(NOMS); i++) {
        if (!(logiciels & (1u << i)))
            continue;
        if (noms[0])
            wcsncat_s(noms, _countof(noms), L", ", _TRUNCATE);
        wcsncat_s(noms, _countof(noms), nom_montre(i), _TRUNCATE);
    }
    composer_texte(texte, taille, "conflicts.running", { "programs", noms });
    wcsncat_s(texte, taille, L"\n\n", _TRUNCATE);
    wcsncat_s(texte, taille, lire_texte("conflicts.explanation"), _TRUNCATE);
    for (size_t i = 0; i < _countof(NOMS); i++) {
        if (!(logiciels & (1u << i)))
            continue;
        composer_texte(ligne, _countof(ligne), NOMS[i] ? "conflicts.quit" : "conflicts.powertoys",
                       { "program", nom_montre(i) });
        wcsncat_s(texte, taille, L"\n• ", _TRUNCATE);
        wcsncat_s(texte, taille, ligne, _TRUNCATE);
    }
}
