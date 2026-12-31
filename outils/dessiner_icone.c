// Images de l'icône du partage, dessinées par icone_dessinee.c, pour fabriquer_icone.ps1.
// Utilisation : dessiner_icone <fichier> <rouge> <vert> <bleu> <avertie : 0 ou 1> <côté>…
// Le fichier reçoit les images l'une après l'autre : 4 octets par point (bleu, vert, rouge, opacité), couleurs déjà
// multipliées par l'opacité, de haut en bas.
#include "icone_dessinee.h"

#include <stdio.h>

int wmain(int argc, WCHAR **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    FILE *sortie = NULL;
    if (argc < 7 || _wfopen_s(&sortie, argv[1], L"wb") != 0) {
        printf("dessiner_icone <fichier> <rouge> <vert> <bleu> <avertie : 0 ou 1> <côté>…\n");
        return 2;
    }
    int reussi = 1;
    for (int i = 6; i < argc && reussi; i++) {
        const int cote = _wtoi(argv[i]);
        HBITMAP image = cote > 0 ? creer_image_etat(RGB(_wtoi(argv[2]), _wtoi(argv[3]), _wtoi(argv[4])), cote, _wtoi(argv[5])) : NULL;
        DIBSECTION forme;
        reussi = image && GetObjectW(image, sizeof forme, &forme) == sizeof forme &&
                 fwrite(forme.dsBm.bmBits, 4, (size_t)cote * cote, sortie) == (size_t)cote * cote;
        DeleteObject(image);
    }
    if (fclose(sortie) != 0)
        reussi = 0;
    if (!reussi)
        printf("Image impossible à dessiner ou à écrire\n");
    return reussi ? 0 : 1;
}
