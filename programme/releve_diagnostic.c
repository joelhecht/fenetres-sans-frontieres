// Relevé et copie du diagnostic de ce poste (diagnostic_poste.h)
#include "diagnostic_poste.h"

#include "lecture_tube.h"
#include "liste_postes.h"
#include "mise_a_jour.h"
#include "textes.h"
#include "version_produit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static IssueLecture lire_diagnostic_du_partage(DiagnosticPartage *partage)
{
    HANDLE tube = ouvrir_tube_du_partage(FORMAT_NOM_TUBE_DIAGNOSTIC, GENERIC_READ, DELAI_DIAGNOSTIC_MS);
    if (tube == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? LECTURE_ABSENT : LECTURE_MUETTE;
    DWORD lus = lire_tube(tube, partage, sizeof *partage, DELAI_DIAGNOSTIC_MS);
    DWORD erreur = GetLastError();
    CloseHandle(tube);
    if (!lus)
        // Tube rompu : le partage s'est arrêté pendant la vérification
        return erreur == WAIT_TIMEOUT ? LECTURE_MUETTE : LECTURE_ABSENT;
    if (lus != sizeof *partage || partage->version != VERSION_DIAGNOSTIC)
        return LECTURE_ILLISIBLE;
    return LECTURE_FAITE;
}

static void relever(ReleveDiagnostic *releve)
{
    memset(releve, 0, sizeof *releve);
    releve->service = lire_etat_du_service();
    releve->lecture = lire_diagnostic_du_partage(&releve->partage);
    releve->liaison_lue = lire_etat_liaison(&releve->liaison);
    // Un partage qui publie son état sans connaître le diagnostic est plus ancien que cette icône
    if (releve->lecture == LECTURE_ABSENT && releve->liaison_lue)
        releve->lecture = LECTURE_ILLISIBLE;
    chercher_logiciels_semblables(&releve->logiciels);
    releve->windows = systeme_de_ce_poste();
}

int ecrire_diagnostic_dans(const WCHAR *fichier)
{
    static ReleveDiagnostic releve;
    static LigneDiagnostic lignes[NB_LIGNES_DIAGNOSTIC];
    static WCHAR texte[TAILLE_TEXTE_DIAGNOSTIC];
    WCHAR resume[64];
    relever(&releve);
    composer_diagnostic(&releve, lignes);
    Verdict verdict = resumer_diagnostic(lignes, resume, _countof(resume));
    ecrire_diagnostic(lignes, texte, _countof(texte));
    FILE *sortie = NULL;
    if (_wfopen_s(&sortie, fichier, L"w, ccs=UTF-8") != 0 || !sortie)
        return -1;
    fwprintf(sortie, L"%ls\n%ls\n", resume, texte);
    fclose(sortie);
    return (int)verdict;
}

// --- Relevé dans un fil

struct VerificationDiagnostic {
    ReleveDiagnostic releve;
    volatile LONG fini;
    volatile LONG quittes;  // le fil et la fenêtre : le second à le quitter le libère
};

void quitter_verification(VerificationDiagnostic *v)
{
    if (InterlockedIncrement(&v->quittes) == 2)
        free(v);
}

static DWORD WINAPI verifier(LPVOID parametre)
{
    VerificationDiagnostic *v = parametre;
    relever(&v->releve);
    InterlockedExchange(&v->fini, 1);
    quitter_verification(v);
    return 0;
}

VerificationDiagnostic *lancer_verification(void)
{
    VerificationDiagnostic *v = calloc(1, sizeof *v);
    HANDLE fil = v ? CreateThread(NULL, 0, verifier, v, 0, NULL) : NULL;
    if (!fil) {
        free(v);
        return NULL;
    }
    CloseHandle(fil);
    return v;
}

const ReleveDiagnostic *releve_de_la_verification(VerificationDiagnostic *v)
{
    return InterlockedCompareExchange(&v->fini, 0, 0) ? &v->releve : NULL;
}

// Avec le poste, la version et l'heure : le texte est fait pour être envoyé à quelqu'un d'autre
int copier_diagnostic(HWND proprietaire, const WCHAR *resume, const WCHAR *texte_diagnostic)
{
    WCHAR poste[MAX_COMPUTERNAME_LENGTH + 1] = L"", *texte;
    DWORD longueur = _countof(poste);
    GetComputerNameW(poste, &longueur);
    SYSTEMTIME t;
    GetLocalTime(&t);
    size_t taille = TAILLE_TEXTE_DIAGNOSTIC + 256;
    HGLOBAL bloc = GlobalAlloc(GMEM_MOVEABLE, taille * sizeof(WCHAR));
    if (!bloc || !(texte = GlobalLock(bloc)))
        return 0;
    WCHAR date[TAILLE_DATE_MONTREE], heure[TAILLE_DATE_MONTREE], en_tete[TAILLE_TEXTE_MONTRE];
    ecrire_date(&t, date);
    ecrire_heure(t.wHour, t.wMinute, heure);
    composer_texte(en_tete, _countof(en_tete), "diagnostics.header", { "version", .utf8 = VERSION_PRODUIT },
                   { "computer", poste }, { "date", date }, { "time", heure });
    int n = _snwprintf_s(texte, taille, _TRUNCATE, L"%ls\r\n%ls\r\n", en_tete, resume);
    // Fins de ligne attendues par les programmes de Windows
    size_t i = n > 0 ? (size_t)n : 0;
    for (const WCHAR *lu = texte_diagnostic; *lu && i + 3 < taille; lu++) {
        if (*lu == L'\n')
            texte[i++] = L'\r';
        texte[i++] = *lu;
    }
    texte[i] = 0;
    GlobalUnlock(bloc);
    int pose = 0;
    if (OpenClipboard(proprietaire)) {
        EmptyClipboard();
        pose = SetClipboardData(CF_UNICODETEXT, bloc) != NULL;
        CloseClipboard();
    }
    if (!pose)
        GlobalFree(bloc);
    return pose;
}
