#include "video_rapportee.h"

#include "presse_papiers_windows.h"

#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

// L'outil nomme ce dossier dans la langue de Windows : celui qui existe est pris, sinon le premier est créé
static int dossier_des_videos(WCHAR dossier[MAX_PATH])
{
    static const WCHAR *const NOMS[] = { L"Enregistrements d\u2019écran", L"Screen Recordings" };
    WCHAR *videos = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_Videos, KF_FLAG_CREATE, NULL, &videos))) {
        CoTaskMemFree(videos);
        return 0;
    }
    int trouve = 0;
    for (int i = 0; i < 2 && !trouve; i++) {
        swprintf(dossier, MAX_PATH, L"%ls\\%ls", videos, NOMS[i]);
        DWORD attributs = GetFileAttributesW(dossier);
        trouve = attributs != INVALID_FILE_ATTRIBUTES && (attributs & FILE_ATTRIBUTE_DIRECTORY);
    }
    if (!trouve) {
        swprintf(dossier, MAX_PATH, L"%ls\\%ls", videos, NOMS[0]);
        trouve = CreateDirectoryW(dossier, NULL);
    }
    CoTaskMemFree(videos);
    return trouve;
}

// La seule vidéo de la liste ; renvoie 0 si la liste contient autre chose
static int trouver_video(uint32_t numero_annonce, FichierCopie *video)
{
    FichierCopie *fichiers = NULL;
    uint32_t nombre = 0;
    if (!lister_fichiers_de_l_autre(numero_annonce, &fichiers, &nombre))
        return 0;
    const char *fin = nombre == 1 && !fichiers[0].dossier ? strrchr(fichiers[0].chemin, '.') : NULL;
    int trouvee = fin && _stricmp(fin, ".mp4") == 0;
    if (trouvee)
        *video = fichiers[0];
    liberer_liste_fichiers(fichiers, nombre);
    // Les textes viennent d'être libérés
    video->chemin = video->chemin_source = NULL;
    return trouvee;
}

int rapporter_video(uint32_t numero_annonce, HANDLE arret, WCHAR chemin[MAX_PATH])
{
    WCHAR dossier[MAX_PATH], partiel[MAX_PATH];
    FichierCopie video;
    ULONGLONG debut = GetTickCount64();
    if (!trouver_video(numero_annonce, &video)) {
        printf("Vidéo de l'autre poste : pas dans son presse-papiers\n");
        return 0;
    }
    if (!dossier_des_videos(dossier)) {
        printf("Vidéo de l'autre poste : dossier des enregistrements introuvable\n");
        return 0;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    swprintf(partiel, MAX_PATH, L"%ls\\Vidéo d'un autre poste %llu.partiel", dossier, debut);
    HANDLE f = CreateFileW(partiel, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    uint8_t *tampon = malloc(TAILLE_MAX_TRANCHE_FICHIER);
    uint64_t position = 0;
    int complete = f != INVALID_HANDLE_VALUE && tampon != NULL;
    while (complete && position < video.taille) {
        uint64_t reste = video.taille - position;
        uint32_t n = reste < TAILLE_MAX_TRANCHE_FICHIER ? (uint32_t)reste : TAILLE_MAX_TRANCHE_FICHIER;
        DWORD ecrits = 0;
        int64_t recu = WaitForSingleObject(arret, 0) == WAIT_OBJECT_0
                           ? -1 : lire_fichier_de_l_autre(numero_annonce, 0, position, tampon, n);
        complete = recu > 0 && WriteFile(f, tampon, (DWORD)recu, &ecrits, NULL) && ecrits == (DWORD)recu;
        position += complete ? (uint64_t)recu : 0;
    }
    free(tampon);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    int rangee = 0;
    for (int n = 1; n < 100 && complete && !rangee; n++) {
        WCHAR suite[16] = L"";
        if (n > 1)
            swprintf(suite, 16, L" (%d)", n);
        swprintf(chemin, MAX_PATH, L"%ls\\Enregistrement de l'écran %04d-%02d-%02d %02d%02d%02d%ls.mp4", dossier, t.wYear,
                 t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, suite);
        rangee = MoveFileW(partiel, chemin);
        if (!rangee && GetLastError() != ERROR_ALREADY_EXISTS)
            break;
    }
    if (rangee) {
        printf("Vidéo de l'autre poste : %.1f Mo enregistrés ici en %llu ms\n", (double)video.taille / 1e6,
               GetTickCount64() - debut);
    } else {
        if (f != INVALID_HANDLE_VALUE)
            DeleteFileW(partiel);
        printf("Vidéo de l'autre poste : copie interrompue ou impossible, à %llu octets sur %llu\n",
               (unsigned long long)position, (unsigned long long)video.taille);
    }
    return rangee;
}
