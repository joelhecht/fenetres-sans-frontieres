// La liste des logiciels tiers d'« À propos » dit la même chose que README.md, THIRD-PARTY-NOTICES.txt et les sources
// d'externe/ ; les textes portés par l'icône sont ceux des fichiers. Lancé depuis la racine du dépôt.
#include "logiciels_tiers.h"

#include <lz4.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int nb_echecs = 0;

static void verifier(int juste, const char *quoi, const char *detail)
{
    if (!juste) {
        printf("ÉCHEC : %s, %s\n", quoi, detail);
        nb_echecs++;
    }
}

static char *lire(const char *chemin)
{
    FILE *f = NULL;
    static const char VIDE[] = "";
    if (fopen_s(&f, chemin, "rb") != 0 || !f) {
        verifier(0, "lecture", chemin);
        return _strdup(VIDE);
    }
    fseek(f, 0, SEEK_END);
    const long taille = ftell(f);
    rewind(f);
    char *texte = calloc((size_t)taille + 1, 1);
    if (texte && fread(texte, 1, (size_t)taille, f) != (size_t)taille)
        verifier(0, "lecture", chemin);
    fclose(f);
    return texte ? texte : _strdup(VIDE);
}

static const char *utf8(const WCHAR *large, char *texte, int taille)
{
    WideCharToMultiByte(CP_UTF8, 0, large, -1, texte, taille, NULL, NULL);
    return texte;
}

int main(void)
{
    SetConsoleOutputCP(CP_UTF8);
    char *lisez = lire("README.md"), *mentions = lire("THIRD-PARTY-NOTICES.txt"), *licence = lire("LICENSE"),
         *monocypher = lire("externe/monocypher/monocypher.h");
    for (int i = 0; i < NB_LOGICIELS_TIERS; i++) {
        const LogicielTiers *l = &LOGICIELS_TIERS[i];
        char nom[64], version[64], t[256], attendu[512];
        utf8(l->nom, nom, sizeof nom);
        sprintf_s(version, sizeof version, "Version %s", utf8(l->version, t, sizeof t));
        // Dans les mentions, une ligne numérotée porte le nom et la version
        sprintf_s(attendu, sizeof attendu, "\n%d. %s", i + 1, nom);
        const char *ligne = strstr(mentions, attendu);
        const char *trouvee = ligne ? strstr(ligne, version) : NULL;
        verifier(trouvee && trouvee < strstr(ligne + 1, "\n"), "mentions, nom et version", nom);
        verifier(strstr(lisez, nom) != NULL, "README, nom", nom);
        verifier(strstr(lisez, version) != NULL, "README, version", nom);
        utf8(l->site, t, sizeof t);
        verifier(strstr(lisez, t) && strstr(mentions, t), "site", nom);
        utf8(l->auteurs, t, sizeof t);
        verifier(strstr(lisez, t) && strstr(mentions, t), "auteurs", nom);
        if (strcmp(nom, "LZ4") == 0)
            verifier(strstr(version, LZ4_VERSION_STRING) != NULL, "version des sources", nom);
        if (strcmp(nom, "Monocypher") == 0) {
            sprintf_s(attendu, sizeof attendu, "version %s", version + strlen("Version "));
            verifier(strstr(monocypher, attendu) != NULL, "version des sources", nom);
        }
    }
    char suivant[16];
    sprintf_s(suivant, sizeof suivant, "\n%d. ", NB_LOGICIELS_TIERS + 1);
    verifier(!strstr(mentions, suivant), "mentions", "un logiciel de plus que dans la liste");

    char *textes = lire_textes_des_licences();
    verifier(textes && strncmp(textes, licence, strlen(licence)) == 0, "textes portés", "LICENSE");
    verifier(textes && strstr(textes, mentions) != NULL, "textes portés", "THIRD-PARTY-NOTICES.txt");
    verifier(textes && !strchr(textes, '\r'), "textes portés", "fins de ligne mélangées");
    WCHAR droits[128];
    char lus[256];
    verifier(lire_droits_du_projet(droits, _countof(droits)) && strstr(licence, utf8(droits, lus, sizeof lus)),
             "droits du projet", "LICENSE");
    printf("%s\n", nb_echecs ? "Des écarts" : "Tout correspond");
    free(textes);
    free(lisez);
    free(mentions);
    free(licence);
    free(monocypher);
    return nb_echecs != 0;
}
