// Logiciels tiers et textes des licences (logiciels_tiers.h)
#include "logiciels_tiers.h"

#include <shellapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

const LogicielTiers LOGICIELS_TIERS[NB_LOGICIELS_TIERS] = {
    { L"SudoVDA", L"1.10.9.289", L"SudoMaker", L"https://github.com/SudoMaker/SudoVDA", "component.sudovda",
      "license.mit_or_cc0" },
    { L"nefcon", L"1.12.0", L"Nefarius Software Solutions e.U.", L"https://github.com/nefarius/nefcon",
      "component.nefcon", "license.mit" },
    { L"LZ4", L"1.10.0", L"Yann Collet", L"https://github.com/lz4/lz4", "component.lz4", "license.bsd" },
    { L"Monocypher", L"4.0.3", L"Loup Vaillant, Michael Savage, Fabio Scotoni", L"https://monocypher.org",
      "component.monocypher", "license.bsd_or_cc0" },
    { L"Inno Setup", L"7.1.1", L"Jordan Russell, Martijn Laan", L"https://jrsoftware.org", "component.inno_setup",
      "license.inno_setup" },
};

static const char *ressource(const WCHAR *nom, DWORD *taille)
{
    HRSRC trouvee = FindResourceW(NULL, nom, MAKEINTRESOURCEW(10));  // RT_RCDATA
    HGLOBAL chargee = trouvee ? LoadResource(NULL, trouvee) : NULL;
    *taille = trouvee ? SizeofResource(NULL, trouvee) : 0;
    return chargee ? LockResource(chargee) : NULL;
}

int lire_droits_du_projet(WCHAR *texte, int taille)
{
    static const char DEBUT[] = "Copyright";
    DWORD longueur;
    const char *licence = ressource(L"LICENCE_PROJET", &longueur);
    for (DWORD i = 0; licence && i + sizeof DEBUT <= longueur; i++) {
        if (memcmp(licence + i, DEBUT, sizeof DEBUT - 1) != 0)
            continue;
        DWORD fin = i;
        while (fin < longueur && licence[fin] != '\r' && licence[fin] != '\n')
            fin++;
        const int lus = MultiByteToWideChar(CP_UTF8, 0, licence + i, (int)(fin - i), texte, taille - 1);
        texte[lus] = 0;
        return lus > 0;
    }
    texte[0] = 0;
    return 0;
}

char *lire_textes_des_licences(void)
{
    static const char ENTRE[] = "\n\n";
    DWORD l, m;
    const char *licence = ressource(L"LICENCE_PROJET", &l), *mentions = ressource(L"MENTIONS_TIERS", &m);
    char *tout = licence && mentions ? malloc((size_t)l + m + sizeof ENTRE) : NULL;
    if (!tout)
        return NULL;
    memcpy(tout, licence, l);
    memcpy(tout + l, ENTRE, sizeof ENTRE - 1);
    memcpy(tout + l + sizeof ENTRE - 1, mentions, m);
    tout[l + sizeof ENTRE - 1 + m] = 0;
    return tout;
}

int montrer_textes_des_licences(HWND fenetre)
{
    WCHAR chemin[MAX_PATH + 64];
    const DWORD n = GetTempPathW(MAX_PATH, chemin);
    char *textes = lire_textes_des_licences();
    FILE *fichier = NULL;
    int ecrit = 0;
    if (n && n < MAX_PATH && textes) {
        wcscat_s(chemin, _countof(chemin), L"Fenêtres sans frontières - licences.txt");
        if (_wfopen_s(&fichier, chemin, L"wb") == 0 && fichier) {
            // La marque d'ordre des octets fait reconnaître l'UTF-8 partout
            ecrit = fputs("\xEF\xBB\xBF", fichier) >= 0 && fputs(textes, fichier) >= 0;
            ecrit = fclose(fichier) == 0 && ecrit;
        }
    }
    free(textes);
    return ecrit && (INT_PTR)ShellExecuteW(fenetre, NULL, chemin, NULL, NULL, SW_SHOWNORMAL) > 32;
}
