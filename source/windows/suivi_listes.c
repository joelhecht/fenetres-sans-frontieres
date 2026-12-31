#include "suivi_listes.h"

#include "etat_fenetres.h"
#include "fenetres_windows.h"
#include "liste_bouton_windows.h"

#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PERIODE_LISTES_MS 2000
#define DELAI_OUBLI_MS 10000
#define PLACE_NUMERO 8  // du numéro dans le message, après l'identifiant (liste_bouton.h)

typedef struct {
    HWND fenetre;
    ULONGLONG demandee_a;
    WCHAR identite[TAILLE_IDENTITE_APPLICATION];
    uint64_t marque;
    uint32_t numero;   // 0 : pas encore relevée
    uint8_t *message;  // prêt à partir
    size_t taille;
    uint64_t empreintes[MAX_ELEMENTS_LISTE];  // 0 au-delà du dernier élément
} ListeSuivie;

static SRWLOCK verrou = SRWLOCK_INIT;
static ListeSuivie suivies[MAX_FENETRES];
static int nb_suivies = 0;
static HANDLE fil_listes = NULL, arret_listes = NULL;

// Appelée sous le verrou
static ListeSuivie *trouver(HWND fenetre)
{
    for (int i = 0; i < nb_suivies; i++)
        if (suivies[i].fenetre == fenetre)
            return &suivies[i];
    return NULL;
}

size_t prendre_liste_bouton(HWND fenetre, uint32_t *numero, uint8_t **message)
{
    size_t taille = 0;
    *message = NULL;
    AcquireSRWLockExclusive(&verrou);
    ListeSuivie *s = trouver(fenetre);
    if (!s && nb_suivies < MAX_FENETRES) {
        s = &suivies[nb_suivies++];
        *s = (ListeSuivie){ .fenetre = fenetre };
    }
    if (s) {
        s->demandee_a = GetTickCount64();
        if (s->numero != *numero && s->message && (*message = malloc(s->taille)) != NULL) {
            memcpy(*message, s->message, s->taille);
            taille = s->taille;
            *numero = s->numero;
        }
    }
    ReleaseSRWLockExclusive(&verrou);
    return taille;
}

uint64_t element_de_la_liste(HWND fenetre, uint32_t numero, uint32_t rang)
{
    AcquireSRWLockShared(&verrou);
    const ListeSuivie *s = trouver(fenetre);
    uint64_t empreinte = s && s->numero && s->numero == numero && rang < MAX_ELEMENTS_LISTE ? s->empreintes[rang] : 0;
    ReleaseSRWLockShared(&verrou);
    return empreinte;
}

// Oublie les fenêtres qui ne sont plus demandées, et copie les autres
static int fenetres_a_relever(HWND *fenetres)
{
    ULONGLONG maintenant = GetTickCount64();
    int nb = 0;
    AcquireSRWLockExclusive(&verrou);
    for (int i = 0; i < nb_suivies; i++) {
        if (maintenant - suivies[i].demandee_a < DELAI_OUBLI_MS) {
            fenetres[nb] = suivies[i].fenetre;
            suivies[nb++] = suivies[i];
        } else {
            free(suivies[i].message);
        }
    }
    nb_suivies = nb;
    ReleaseSRWLockExclusive(&verrou);
    return nb;
}

static void relever_liste(HWND fenetre)
{
    static ListeBouton liste;
    static uint8_t tampon[TAILLE_MAX_LISTE_BOUTON];
    // Parti de l'heure : un numéro ne sert pas deux fois, même après une relance du partage
    static uint32_t dernier_numero = 0;
    if (!dernier_numero)
        dernier_numero = (uint32_t)time(NULL);
    WCHAR identite[TAILLE_IDENTITE_APPLICATION];
    // Une fenêtre sans identité connue a une liste vide
    int connue = identite_du_bouton(fenetre, identite, (int)_countof(identite));
    if (!connue)
        identite[0] = 0;
    uint64_t marque = connue ? marque_liste_bouton(identite) : 0;
    AcquireSRWLockShared(&verrou);
    const ListeSuivie *vue = trouver(fenetre);
    int a_jour = !vue || (vue->numero && vue->marque == marque && wcscmp(vue->identite, identite) == 0);
    ReleaseSRWLockShared(&verrou);
    if (a_jour)
        return;

    uint64_t empreintes[MAX_ELEMENTS_LISTE] = { 0 };
    liste.nb_elements = liste.nb_icones = 0;
    // Fichier en cours d'écriture par l'Explorateur : nouvel essai au passage suivant
    if (connue && relever_liste_bouton(identite, &liste, empreintes) < 0)
        return;
    liste.identifiant = (uint64_t)(uintptr_t)fenetre;
    liste.numero = dernier_numero + 1;
    size_t taille = ecrire_liste_bouton(&liste, tampon, sizeof tampon);
    uint8_t *message = taille ? malloc(taille) : NULL;
    if (!message)
        return;
    memcpy(message, tampon, taille);

    int changee = 0;
    AcquireSRWLockExclusive(&verrou);
    ListeSuivie *s = trouver(fenetre);
    if (s) {
        wcscpy_s(s->identite, _countof(s->identite), identite);
        s->marque = marque;
        // Les fichiers de Windows sont souvent réécrits à l'identique
        size_t suite = PLACE_NUMERO + sizeof(uint32_t);
        changee = !s->message || s->taille != taille || memcmp(s->message + suite, message + suite, taille - suite) != 0 ||
                  memcmp(s->empreintes, empreintes, sizeof empreintes) != 0;
        if (changee) {
            free(s->message);
            s->message = message;
            s->taille = taille;
            memcpy(s->empreintes, empreintes, sizeof empreintes);
            s->numero = ++dernier_numero;
            message = NULL;
        }
    }
    ReleaseSRWLockExclusive(&verrou);
    free(message);
    if (changee && liste.nb_elements) {
        char nom[TAILLE_IDENTITE_APPLICATION * 3];
        titre_en_utf8(identite, nom, sizeof nom);
        printf("Liste du bouton n° %u : %u élément(s), %zu octets, pour %s\n", liste.numero, liste.nb_elements, taille,
               nom);
    }
}

static DWORD WINAPI suivre_listes(LPVOID parametre)
{
    (void)parametre;
    static HWND fenetres[MAX_FENETRES];
    // Les objets de l'Explorateur sont faits pour un fil de ce genre
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return 1;
    while (WaitForSingleObject(arret_listes, PERIODE_LISTES_MS) == WAIT_TIMEOUT) {
        int nb = fenetres_a_relever(fenetres);
        for (int i = 0; i < nb && WaitForSingleObject(arret_listes, 0) == WAIT_TIMEOUT; i++)
            relever_liste(fenetres[i]);
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
    }
    CoUninitialize();
    return 0;
}

int demarrer_listes_boutons(void)
{
    arret_listes = CreateEventW(NULL, TRUE, FALSE, NULL);
    fil_listes = arret_listes ? CreateThread(NULL, 0, suivre_listes, NULL, 0, NULL) : NULL;
    return fil_listes != NULL;
}

void arreter_listes_boutons(void)
{
    if (!fil_listes)
        return;
    SetEvent(arret_listes);
    // Un fichier sur un réseau lent peut retenir le fil : l'événement n'est fermé que s'il a fini
    if (WaitForSingleObject(fil_listes, 2000) == WAIT_OBJECT_0)
        CloseHandle(arret_listes);
    CloseHandle(fil_listes);
    fil_listes = NULL;
    arret_listes = NULL;
}
