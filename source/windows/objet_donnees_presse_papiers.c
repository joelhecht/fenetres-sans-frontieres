#define COBJMACROS
#include "objet_donnees_presse_papiers.h"
#include "fichiers_demande.h"

#include "zones_miroirs.h"

#include <shellapi.h>
#include <shlobj.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MAX_FORMATS_ORDINAIRES 16
#define MAX_FORMATS_CONFIES 16
// Vignette : un point moins opaque (atténuation défaite) compte comme fond, pour le recadrage ; l'ombre portée que
// l'Explorateur met autour de sa miniature a 25 et 51 sur 191
#define SEUIL_OPACITE_RECADRAGE 128
// Écart entre le 1er janvier 1601 (origine des dates de Windows) et le 1er janvier 1970, en centaines de nanosecondes
#define ECART_1601_1970 116444736000000000LL

// --- Flux qui lit le contenu d'un fichier de l'autre poste, tranche par tranche, au rythme du lecteur

typedef struct {
    const IStreamVtbl *lpVtbl;
    LONG references;
    // Le flux tient l'objet : l'objet n'est libéré qu'une fois tous ses fichiers lus
    IDataObject *objet;
    FournisseurPressePapiers fournisseur;
    uint32_t numero_annonce, rang;
    uint64_t taille, position;
    WCHAR nom[MAX_PATH];
    FILETIME date;
    // Dernière tranche reçue
    uint8_t *tampon;
    uint64_t debut_tampon;
    uint32_t dans_tampon;
} FluxFichier;

static HRESULT STDMETHODCALLTYPE flux_query_interface(IStream *flux, REFIID iid, void **objet)
{
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IStream) || IsEqualIID(iid, &IID_ISequentialStream)) {
        *objet = flux;
        IStream_AddRef(flux);
        return S_OK;
    }
    *objet = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE flux_add_ref(IStream *flux)
{
    return (ULONG)InterlockedIncrement(&((FluxFichier *)flux)->references);
}

static ULONG STDMETHODCALLTYPE flux_release(IStream *flux)
{
    FluxFichier *f = (FluxFichier *)flux;
    LONG reste = InterlockedDecrement(&f->references);
    if (reste == 0) {
        IDataObject *objet = f->objet;
        free(f->tampon);
        free(f);
        IDataObject_Release(objet);
    }
    return (ULONG)reste;
}

static HRESULT STDMETHODCALLTYPE flux_read(IStream *flux, void *destination, ULONG demande, ULONG *lus)
{
    FluxFichier *f = (FluxFichier *)flux;
    ULONG copie = 0;
    HRESULT resultat = S_OK;
    while (copie < demande && f->position < f->taille) {
        if (!f->tampon || f->position < f->debut_tampon || f->position >= f->debut_tampon + f->dans_tampon) {
            if (!f->tampon && !(f->tampon = malloc(TAILLE_MAX_TRANCHE_FICHIER))) {
                resultat = E_OUTOFMEMORY;
                break;
            }
            uint64_t reste = f->taille - f->position;
            uint32_t n = reste < TAILLE_MAX_TRANCHE_FICHIER ? (uint32_t)reste : TAILLE_MAX_TRANCHE_FICHIER;
            int64_t recu = f->fournisseur.tranche(f->numero_annonce, f->rang, f->position, f->tampon, n);
            if (recu < 0) {
                resultat = STG_E_READFAULT;
                break;
            }
            f->debut_tampon = f->position;
            f->dans_tampon = (uint32_t)recu;
            // Fichier plus court qu'annoncé : il a changé depuis la copie
            if (recu == 0)
                break;
        }
        uint64_t disponible = f->debut_tampon + f->dans_tampon - f->position;
        ULONG n = demande - copie < disponible ? demande - copie : (ULONG)disponible;
        memcpy((uint8_t *)destination + copie, f->tampon + (f->position - f->debut_tampon), n);
        copie += n;
        f->position += n;
    }
    if (lus)
        *lus = copie;
    if (FAILED(resultat))
        return resultat;
    return copie < demande ? S_FALSE : S_OK;
}

static HRESULT STDMETHODCALLTYPE flux_write(IStream *flux, const void *source, ULONG taille, ULONG *ecrits)
{
    (void)flux, (void)source, (void)taille;
    if (ecrits)
        *ecrits = 0;
    return STG_E_ACCESSDENIED;
}

static HRESULT STDMETHODCALLTYPE flux_seek(IStream *flux, LARGE_INTEGER deplacement, DWORD origine,
                                           ULARGE_INTEGER *nouvelle)
{
    FluxFichier *f = (FluxFichier *)flux;
    LONGLONG base = origine == STREAM_SEEK_SET ? 0
                    : origine == STREAM_SEEK_CUR ? (LONGLONG)f->position
                    : origine == STREAM_SEEK_END ? (LONGLONG)f->taille
                                                 : -1;
    if (base < 0 || base + deplacement.QuadPart < 0)
        return STG_E_INVALIDFUNCTION;
    f->position = (uint64_t)(base + deplacement.QuadPart);
    if (nouvelle)
        nouvelle->QuadPart = f->position;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE flux_set_size(IStream *flux, ULARGE_INTEGER taille)
{
    (void)flux, (void)taille;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE flux_copy_to(IStream *flux, IStream *destination, ULARGE_INTEGER taille,
                                              ULARGE_INTEGER *lus, ULARGE_INTEGER *ecrits)
{
    uint8_t tampon[65536];
    ULONGLONG total_lus = 0, total_ecrits = 0;
    HRESULT resultat = S_OK;
    while (total_lus < taille.QuadPart) {
        ULONG voulu = taille.QuadPart - total_lus < sizeof tampon ? (ULONG)(taille.QuadPart - total_lus)
                                                                   : (ULONG)sizeof tampon;
        ULONG n = 0, e = 0;
        resultat = flux_read(flux, tampon, voulu, &n);
        total_lus += n;
        if (n) {
            HRESULT ecriture = IStream_Write(destination, tampon, n, &e);
            total_ecrits += e;
            if (FAILED(ecriture)) {
                resultat = ecriture;
                break;
            }
        }
        if (resultat != S_OK || n == 0)
            break;
    }
    if (lus)
        lus->QuadPart = total_lus;
    if (ecrits)
        ecrits->QuadPart = total_ecrits;
    return FAILED(resultat) ? resultat : S_OK;
}

static HRESULT STDMETHODCALLTYPE flux_commit(IStream *flux, DWORD drapeaux)
{
    (void)flux, (void)drapeaux;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE flux_revert(IStream *flux)
{
    (void)flux;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE flux_lock_region(IStream *flux, ULARGE_INTEGER debut, ULARGE_INTEGER taille,
                                                  DWORD genre)
{
    (void)flux, (void)debut, (void)taille, (void)genre;
    return STG_E_INVALIDFUNCTION;
}

static HRESULT STDMETHODCALLTYPE flux_stat(IStream *flux, STATSTG *etat, DWORD drapeaux)
{
    FluxFichier *f = (FluxFichier *)flux;
    memset(etat, 0, sizeof *etat);
    etat->type = STGTY_STREAM;
    etat->cbSize.QuadPart = f->taille;
    etat->mtime = f->date;
    etat->grfMode = STGM_READ;
    if (!(drapeaux & STATFLAG_NONAME)) {
        size_t octets = (wcslen(f->nom) + 1) * sizeof(WCHAR);
        if (!(etat->pwcsName = CoTaskMemAlloc(octets)))
            return E_OUTOFMEMORY;
        memcpy(etat->pwcsName, f->nom, octets);
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE flux_clone(IStream *flux, IStream **copie)
{
    (void)flux;
    *copie = NULL;
    return E_NOTIMPL;
}

static const IStreamVtbl TABLE_FLUX = {
    flux_query_interface, flux_add_ref, flux_release, flux_read, flux_write, flux_seek, flux_set_size,
    flux_copy_to, flux_commit, flux_revert, flux_lock_region, flux_lock_region, flux_stat, flux_clone,
};

// --- Objet de données

typedef struct {
    const IDataObjectVtbl *lpVtbl;
    // Lecture différée (fournisseur.lecture_differee) : la cible lit après la fin du glisser, et le dit
    const IDataObjectAsyncCapabilityVtbl *vtbl_differee;
    LONG references;
    volatile LONG mode_differe, en_operation;
    uint32_t numero_annonce;
    UINT formats[MAX_FORMATS_ORDINAIRES];
    int nb_formats;
    int avec_fichiers;
    FournisseurPressePapiers fournisseur;
    UINT format_descripteurs, format_contenus, format_effet;
    // Objet de glisser : format privé qui porte son numéro (FORMAT_NUMERO_GLISSER)
    UINT format_numero;
    UINT format_rapatries;
    // Liste demandée à la première lecture ; rangs : rang dans la liste de chaque descripteur proposé. Un programme
    // de ce processus peut appeler l'objet depuis un autre fil que celui du presse-papiers.
    SRWLOCK verrou_liste;
    int liste_demandee;
    FichierCopie *fichiers;
    uint32_t nombre, nb_descripteurs;
    uint32_t *rangs;
    // Données confiées à un objet de glisser (SetData) : l'aide de Windows y range l'image qui accompagne le curseur
    SRWLOCK verrou_confies;
    struct {
        FORMATETC format;
        STGMEDIUM support;
    } confies[MAX_FORMATS_CONFIES];
    int nb_confies;
    // Vignette (confier_vignette) : CF_DIB sur 32 bits, lignes de bas en haut ; sous verrou_confies
    HGLOBAL vignette;
    DWORD processus_permis;
    volatile LONG vignette_retiree, vignette_refusee_notee, vignette_lue_notee;
    // CF_HDROP (fichiers rapatriés dans un dossier temporaire), fait une fois, sous verrou_liste ; hdrop_essaye
    // évite de refaire un rapatriement manqué
    HGLOBAL hdrop;
    int hdrop_essaye;
} ObjetDonnees;

static HRESULT lire_confie(ObjetDonnees *o, const FORMATETC *f, STGMEDIUM *support);
static int indice_confie(const ObjetDonnees *o, const FORMATETC *f);
static HGLOBAL copier_global(HGLOBAL source);

static FILETIME date_windows(int64_t microsecondes)
{
    ULARGE_INTEGER valeur;
    valeur.QuadPart = (ULONGLONG)(microsecondes * 10 + ECART_1601_1970);
    return (FILETIME){ valeur.LowPart, valeur.HighPart };
}

// Nom Windows d'un chemin de la liste : « / » devient « \ ». Renvoie 0 s'il dépasse MAX_PATH, la limite des
// descripteurs de fichiers.
static int nom_windows(const char *chemin, WCHAR nom[MAX_PATH])
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, chemin, -1, nom, MAX_PATH);
    if (n <= 0)
        return 0;
    for (WCHAR *p = nom; *p; p++)
        if (*p == L'/')
            *p = L'\\';
    return 1;
}

static void demander_liste(ObjetDonnees *o)
{
    o->liste_demandee = 1;
    if (!o->fournisseur.liste(o->numero_annonce, &o->fichiers, &o->nombre))
        return;
    o->rangs = malloc((o->nombre ? o->nombre : 1) * sizeof *o->rangs);
    if (!o->rangs) {
        liberer_liste_fichiers(o->fichiers, o->nombre);
        o->fichiers = NULL;
        return;
    }
    WCHAR nom[MAX_PATH];
    for (uint32_t i = 0; i < o->nombre; i++) {
        if (nom_windows(o->fichiers[i].chemin, nom))
            o->rangs[o->nb_descripteurs++] = i;
        else
            printf("Presse-papiers : « %s » écarté, chemin trop long pour l'explorateur\n", o->fichiers[i].chemin);
    }
}

static int charger_liste(ObjetDonnees *o)
{
    AcquireSRWLockExclusive(&o->verrou_liste);
    if (!o->liste_demandee)
        demander_liste(o);
    int chargee = o->fichiers != NULL;
    ReleaseSRWLockExclusive(&o->verrou_liste);
    return chargee;
}

static HGLOBAL fabriquer_descripteurs(ObjetDonnees *o)
{
    uint32_t n = o->nb_descripteurs;
    size_t taille = sizeof(FILEGROUPDESCRIPTORW) + (n ? n - 1 : 0) * sizeof(FILEDESCRIPTORW);
    HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, taille);
    FILEGROUPDESCRIPTORW *groupe = global ? GlobalLock(global) : NULL;
    if (!groupe) {
        if (global)
            GlobalFree(global);
        return NULL;
    }
    groupe->cItems = n;
    for (uint32_t i = 0; i < n; i++) {
        const FichierCopie *f = &o->fichiers[o->rangs[i]];
        FILEDESCRIPTORW *d = &groupe->fgd[i];
        // FD_UNICODE est défini comme un entier signé (0x80000000)
        d->dwFlags = (DWORD)(FD_ATTRIBUTES | FD_FILESIZE | FD_WRITESTIME | FD_PROGRESSUI | FD_UNICODE);
        d->dwFileAttributes = f->dossier ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        d->nFileSizeLow = (DWORD)f->taille;
        d->nFileSizeHigh = (DWORD)(f->taille >> 32);
        d->ftLastWriteTime = date_windows(f->date_ecriture);
        nom_windows(f->chemin, d->cFileName);
    }
    GlobalUnlock(global);
    return global;
}

static IStream *creer_flux(ObjetDonnees *o, uint32_t rang)
{
    FluxFichier *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    const FichierCopie *fichier = &o->fichiers[rang];
    f->lpVtbl = &TABLE_FLUX;
    f->references = 1;
    f->objet = (IDataObject *)o;
    IDataObject_AddRef(f->objet);
    f->fournisseur = o->fournisseur;
    f->numero_annonce = o->numero_annonce;
    f->rang = rang;
    f->taille = fichier->taille;
    f->date = date_windows(fichier->date_ecriture);
    // Le nom du flux est le dernier élément du chemin
    WCHAR complet[MAX_PATH];
    nom_windows(fichier->chemin, complet);
    const WCHAR *dernier = wcsrchr(complet, L'\\');
    wcscpy_s(f->nom, MAX_PATH, dernier ? dernier + 1 : complet);
    return (IStream *)f;
}

// --- Fichiers rapatriés (CF_HDROP), pour les applications qui ne lisent pas les fichiers virtuels
//
// Bien des bibliothèques de fenêtrage (Qt, GTK, .NET…) ne reconnaissent un dépôt de fichiers que sous forme
// CF_HDROP : des chemins de vrais fichiers. Les fichiers virtuels ne leur sont rien (Webex refuse le dépôt). À ces
// applications seulement, l'objet propose aussi CF_HDROP ; quand elles le demandent, les fichiers sont lus en entier
// chez l'autre poste et écrits dans un dossier temporaire de ce poste. La lecture se fait pendant la demande :
// l'application attend, d'où la taille limite.

#define TAILLE_MAX_RAPATRIEMENT (50ull * 1024 * 1024)
// Un dossier de fichiers rapatriés est effacé passé ce délai : l'application peut s'en servir bien après le dépôt
// (Webex envoie la pièce jointe quand le message part)
#define AGE_MAX_RAPATRIEMENT_MS (24ull * 3600 * 1000)
#define PROCESSUS_NOTES 8

typedef struct {
    DWORD processus;
    int hdrop;
    int du_partage;  // autre processus de ce programme (processus des cibles) : la décision suit la fenêtre survolée
} ProcessusNote;

static ProcessusNote processus_notes[PROCESSUS_NOTES];
static int prochain_processus_note;
static SRWLOCK verrou_notes = SRWLOCK_INIT;

typedef struct {
    DWORD processus;
    int trouve;
    WCHAR classe[64];
} RechercheHdrop;

static void (*journal_redirige)(const char *texte);

void rediriger_journal_presse_papiers(void (*ecrire)(const char *texte))
{
    journal_redirige = ecrire;
}

// Débuts de classe de fenêtre des bibliothèques qui ne lisent que CF_HDROP. Qt (« Qt683QWindowIcon ») se reconnaît
// à part : le numéro de version est au milieu.
static const WCHAR *const DEBUTS_CLASSE_HDROP[] = {
    L"gdk",              // GTK 3 et 4 : gdkWindowToplevel, gdkSurfaceToplevel
    L"GlassWndClass",    // JavaFX
    L"wxWindow",         // wxWidgets : wxWindowNR
    L"WindowsForms",     // .NET Windows Forms : WindowsForms10.Window.8.app…
    L"HwndWrapper[",     // .NET WPF
    L"TkTopLevel",       // Tk (Python tkinter…)
    L"Scintilla",        // zone de texte de Notepad++, SciTE… : sa cible de dépôt passe les fichiers à son parent
    L"Notepad",          // Bloc-notes, Notepad++ : fenêtre principale
};

static int classe_hdrop(const WCHAR *classe)
{
    if (!wcsncmp(classe, L"Qt", 2) && wcsstr(classe, L"QWindow"))
        return 1;
    for (size_t i = 0; i < sizeof DEBUTS_CLASSE_HDROP / sizeof *DEBUTS_CLASSE_HDROP; i++)
        if (!wcsncmp(classe, DEBUTS_CLASSE_HDROP[i], wcslen(DEBUTS_CLASSE_HDROP[i])))
            return 1;
    return 0;
}

static BOOL CALLBACK chercher_fenetre_hdrop(HWND fenetre, LPARAM parametre)
{
    RechercheHdrop *r = (RechercheHdrop *)parametre;
    DWORD processus = 0;
    GetWindowThreadProcessId(fenetre, &processus);
    if (processus != r->processus)
        return TRUE;
    if (GetClassNameW(fenetre, r->classe, 64) && classe_hdrop(r->classe)) {
        r->trouve = 1;
        return FALSE;
    }
    return TRUE;
}

// Note au journal ce qui a été décidé pour ce processus, avec son programme et la classe qui l'a fait reconnaître
static void noter_processus(const RechercheHdrop *r)
{
    WCHAR chemin[MAX_PATH] = L"?";
    DWORD taille = MAX_PATH;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, r->processus);
    if (h) {
        QueryFullProcessImageNameW(h, 0, chemin, &taille);
        CloseHandle(h);
    }
    const WCHAR *programme = wcsrchr(chemin, L'\\') ? wcsrchr(chemin, L'\\') + 1 : chemin;
    char texte[300];
    if (r->trouve)
        snprintf(texte, sizeof texte,
                 "Presse-papiers : processus %lu (%ls) ne lit pas les fichiers virtuels (fenêtre de classe %ls) : "
                 "CF_HDROP proposé",
                 r->processus, programme, r->classe);
    else
        snprintf(texte, sizeof texte, "Presse-papiers : processus %lu (%ls) lit les fichiers virtuels", r->processus,
                 programme);
    if (journal_redirige)
        journal_redirige(texte);
    else
        printf("%s\n", texte);
}

// Le processus fait-il tourner ce même programme ?
static int processus_du_partage(DWORD processus)
{
    WCHAR le_sien[MAX_PATH], le_notre[MAX_PATH];
    DWORD taille = MAX_PATH;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus);
    int lu = h && QueryFullProcessImageNameW(h, 0, le_sien, &taille);
    if (h)
        CloseHandle(h);
    return lu && GetModuleFileNameW(NULL, le_notre, MAX_PATH) && !_wcsicmp(le_sien, le_notre);
}

// Décision notée pour ce processus : 1 s'il veut CF_HDROP ; *du_partage s'il fait tourner ce programme
static int processus_veut_hdrop(DWORD processus, int *du_partage)
{
    AcquireSRWLockShared(&verrou_notes);
    for (int i = 0; i < PROCESSUS_NOTES; i++)
        if (processus_notes[i].processus == processus) {
            ProcessusNote note = processus_notes[i];
            ReleaseSRWLockShared(&verrou_notes);
            *du_partage = note.du_partage;
            return note.hdrop;
        }
    ReleaseSRWLockShared(&verrou_notes);
    RechercheHdrop r = { processus, 0 };
    *du_partage = processus_du_partage(processus);
    if (*du_partage) {
        char texte[200];
        snprintf(texte, sizeof texte,
                 "Presse-papiers : processus %lu, autre processus du partage : CF_HDROP selon la fenêtre du dépôt",
                 (unsigned long)processus);
        if (journal_redirige)
            journal_redirige(texte);
        else
            printf("%s\n", texte);
    } else {
        EnumWindows(chercher_fenetre_hdrop, (LPARAM)&r);
        noter_processus(&r);
    }
    AcquireSRWLockExclusive(&verrou_notes);
    processus_notes[prochain_processus_note] = (ProcessusNote){ processus, r.trouve, *du_partage };
    prochain_processus_note = (prochain_processus_note + 1) % PROCESSUS_NOTES;
    ReleaseSRWLockExclusive(&verrou_notes);
    return r.trouve;
}

// Processus qui appelle l'objet depuis un autre processus, 0 sinon
static DWORD processus_appelant(void)
{
    DWORD fil = 0;
    CoGetCallerTID(&fil);
    HANDLE h = fil ? OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, fil) : NULL;
    DWORD processus = h ? GetProcessIdOfThread(h) : 0;
    if (h)
        CloseHandle(h);
    return processus != GetCurrentProcessId() ? processus : 0;
}

// Fenêtre d'un autre programme sous le curseur qui accepte les fichiers à l'ancienne (WS_EX_ACCEPTFILES, message
// WM_DROPFILES) sans cible de dépôt inscrite (gvim). Windows y fait lui-même office de cible, dans le processus qui
// mène le glisser (celui-ci, ou le processus des cibles) : il ne lit que CF_HDROP, puis envoie la liste à la fenêtre.
// Comme lui, la fenêtre et ses parents sont parcourus jusqu'à la première qui a une cible inscrite ou accepte les
// fichiers. Une cible inscrite peut aussi lire sans qu'on reconnaisse son processus (Notepad++, Bloc-notes) : elle
// reçoit CF_HDROP si sa classe est de celles qui ne lisent que lui.
static int sous_le_curseur_cible_ancienne(void)
{
    // WindowFromPoint pourrait donner une fenêtre du partage posée sous le curseur (l'image du glisser)
    POINT p;
    HWND f = GetCursorPos(&p) ? fenetre_sous_le_point(p) : NULL;
    for (HWND enfant = f; enfant;) {
        f = enfant;
        POINT c = p;
        ScreenToClient(f, &c);
        enfant = ChildWindowFromPointEx(f, c, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
        if (enfant == f)
            enfant = NULL;
    }
    static HWND examinee;
    if (f && InterlockedExchangePointer((PVOID *)&examinee, f) != f) {
        WCHAR classe[64] = L"?";
        GetClassNameW(f, classe, 64);
        char texte[200];
        snprintf(texte, sizeof texte, "Presse-papiers : CF_HDROP lu par le glisser mené ici, au-dessus de %p (%ls)",
                 (void *)f, classe);
        if (journal_redirige)
            journal_redirige(texte);
        else
            printf("%s\n", texte);
    }
    HWND bureau = GetDesktopWindow();
    for (; f && f != bureau; f = GetAncestor(f, GA_PARENT)) {
        // Cible de dépôt inscrite : selon sa classe, ou celle de sa fenêtre principale (zone de texte du Bloc-notes)
        WCHAR classe[64], principale[64];
        if (GetPropW(f, L"OleDropTargetInterface"))
            return (GetClassNameW(f, classe, 64) && classe_hdrop(classe)) ||
                   (GetClassNameW(GetAncestor(f, GA_ROOT), principale, 64) && classe_hdrop(principale));
        if (!(GetWindowLongW(f, GWL_EXSTYLE) & WS_EX_ACCEPTFILES))
            continue;
        DWORD processus = 0;
        GetWindowThreadProcessId(f, &processus);
        if (!processus || processus == GetCurrentProcessId() || processus_du_partage(processus))
            return 0;
        // Une ligne au journal par fenêtre
        static HWND notee;
        if (InterlockedExchangePointer((PVOID *)&notee, f) != f) {
            RechercheHdrop r = { processus, 1 };
            GetClassNameW(f, r.classe, 64);
            WCHAR chemin[MAX_PATH] = L"?";
            DWORD taille = MAX_PATH;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus);
            if (h) {
                QueryFullProcessImageNameW(h, 0, chemin, &taille);
                CloseHandle(h);
            }
            const WCHAR *programme = wcsrchr(chemin, L'\\') ? wcsrchr(chemin, L'\\') + 1 : chemin;
            char texte[300];
            snprintf(texte, sizeof texte,
                     "Presse-papiers : processus %lu (%ls) accepte les fichiers à l'ancienne (fenêtre de classe %ls, "
                     "WM_DROPFILES) : CF_HDROP proposé",
                     r.processus, programme, r.classe);
            if (journal_redirige)
                journal_redirige(texte);
            else
                printf("%s\n", texte);
        }
        return 1;
    }
    return 0;
}

int appelant_veut_hdrop(int glisser, int lecture)
{
    DWORD processus = processus_appelant();
    int du_partage = 0;
    if (processus && processus_veut_hdrop(processus, &du_partage))
        return 1;
    if (processus && !du_partage)
        return 0;
    // Le processus qui mène le glisser : Windows demande au départ si l'objet a des fichiers, et sa réponse vaut pour
    // tout le glisser (fenêtres qui acceptent les fichiers à l'ancienne). Seule la lecture, au dépôt, dépend de la
    // fenêtre visée : elle seule rapatrie les fichiers.
    if (!glisser)
        return 0;
    return !lecture || sous_le_curseur_cible_ancienne();
}

// Écrit un fichier de la liste dans chemin, tranche par tranche ; renvoie 1 s'il est complet
static int rapatrier_fichier(ObjetDonnees *o, uint32_t rang, const WCHAR *chemin, uint8_t *tampon)
{
    HANDLE f = CreateFileW(chemin, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    uint64_t taille = o->fichiers[rang].taille, position = 0;
    int complet = 1;
    while (position < taille) {
        uint64_t reste = taille - position;
        uint32_t n = reste < TAILLE_MAX_TRANCHE_FICHIER ? (uint32_t)reste : TAILLE_MAX_TRANCHE_FICHIER;
        int64_t recu = o->fournisseur.tranche(o->numero_annonce, rang, position, tampon, n);
        DWORD ecrits = 0;
        if (recu <= 0 || !WriteFile(f, tampon, (DWORD)recu, &ecrits, NULL) || ecrits != (DWORD)recu) {
            complet = 0;
            break;
        }
        position += (uint64_t)recu;
    }
    FILETIME date = date_windows(o->fichiers[rang].date_ecriture);
    SetFileTime(f, NULL, NULL, &date);
    CloseHandle(f);
    return complet;
}

void nettoyer_fichiers_rapatries(void)
{
    WCHAR base[MAX_PATH], motif[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, base))
        return;
    swprintf(motif, MAX_PATH, L"%lsPartageFenetres\\glisser_*", base);
    WIN32_FIND_DATAW trouve;
    HANDLE recherche = FindFirstFileW(motif, &trouve);
    if (recherche == INVALID_HANDLE_VALUE)
        return;
    FILETIME maintenant;
    GetSystemTimeAsFileTime(&maintenant);
    ULARGE_INTEGER n = { .LowPart = maintenant.dwLowDateTime, .HighPart = maintenant.dwHighDateTime };
    int effaces = 0;
    do {
        if (!(trouve.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        ULARGE_INTEGER c = { .LowPart = trouve.ftCreationTime.dwLowDateTime,
                             .HighPart = trouve.ftCreationTime.dwHighDateTime };
        if (n.QuadPart < c.QuadPart || (n.QuadPart - c.QuadPart) / 10000 < AGE_MAX_RAPATRIEMENT_MS)
            continue;
        // Double zéro final exigé par SHFileOperationW
        WCHAR chemin[MAX_PATH + 2] = { 0 };
        swprintf(chemin, MAX_PATH, L"%lsPartageFenetres\\%ls", base, trouve.cFileName);
        SHFILEOPSTRUCTW operation = { .wFunc = FO_DELETE, .pFrom = chemin,
                                      .fFlags = FOF_NO_UI };
        if (!SHFileOperationW(&operation) && !operation.fAnyOperationsAborted)
            effaces++;
    } while (FindNextFileW(recherche, &trouve));
    FindClose(recherche);
    if (effaces)
        printf("Presse-papiers : %d dossier(s) de fichiers rapatriés de plus de 24 h effacé(s)\n", effaces);
}

// CF_HDROP de chemins à la suite, chacun suivi de son zéro, avec le zéro de plus final ; occupe les compte tous
static HGLOBAL fabriquer_hdrop(const WCHAR *chemins, size_t occupe)
{
    HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + occupe * sizeof(WCHAR));
    DROPFILES *d = global ? GlobalLock(global) : NULL;
    if (!d) {
        if (global)
            GlobalFree(global);
        return NULL;
    }
    d->pFiles = sizeof(DROPFILES);
    d->fWide = TRUE;
    memcpy(d + 1, chemins, occupe * sizeof(WCHAR));
    GlobalUnlock(global);
    return global;
}

// Rapatrie tous les fichiers dans un dossier temporaire neuf et fabrique le CF_HDROP de ce qui est au premier niveau.
// Appelée sous verrou_liste, liste chargée.
static HGLOBAL rapatrier(ObjetDonnees *o)
{
    nettoyer_fichiers_rapatries();
    uint64_t total = 0;
    for (uint32_t i = 0; i < o->nb_descripteurs; i++)
        total += o->fichiers[o->rangs[i]].taille;
    if (total > TAILLE_MAX_RAPATRIEMENT) {
        printf("Presse-papiers : objet n° %u, %.1f Mo à rapatrier, au-delà de la limite de %llu Mo : pas de CF_HDROP\n",
               o->numero_annonce & 0x7FFFFFFFu, total / 1048576.0, TAILLE_MAX_RAPATRIEMENT / 1048576);
        return NULL;
    }
    WCHAR base[MAX_PATH], dossier[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, base))
        return NULL;
    swprintf(dossier, MAX_PATH, L"%lsPartageFenetres", base);
    CreateDirectoryW(dossier, NULL);
    swprintf(dossier, MAX_PATH, L"%lsPartageFenetres\\glisser_%u_%llu", base, o->numero_annonce & 0x7FFFFFFFu,
             (unsigned long long)GetTickCount64());
    if (!CreateDirectoryW(dossier, NULL))
        return NULL;
    uint8_t *tampon = malloc(TAILLE_MAX_TRANCHE_FICHIER);
    if (!tampon)
        return NULL;
    ULONGLONG debut = GetTickCount64();
    // Chemins complets des éléments du premier niveau, à la suite, chacun suivi de son zéro ; un zéro de plus à la fin
    size_t occupe = 0;
    WCHAR *premiers = NULL;
    int reussi = 1;
    for (uint32_t i = 0; i < o->nb_descripteurs && reussi; i++) {
        uint32_t rang = o->rangs[i];
        WCHAR nom[MAX_PATH], chemin[MAX_PATH * 2];
        nom_windows(o->fichiers[rang].chemin, nom);
        swprintf(chemin, MAX_PATH * 2, L"%ls\\%ls", dossier, nom);
        reussi = o->fichiers[rang].dossier ? CreateDirectoryW(chemin, NULL) || GetLastError() == ERROR_ALREADY_EXISTS
                                           : rapatrier_fichier(o, rang, chemin, tampon);
        if (reussi && !wcschr(nom, L'\\')) {
            size_t n = wcslen(chemin) + 1;
            WCHAR *agrandi = realloc(premiers, (occupe + n + 1) * sizeof *premiers);
            if (!agrandi) {
                reussi = 0;
                break;
            }
            premiers = agrandi;
            memcpy(premiers + occupe, chemin, n * sizeof *chemin);
            occupe += n;
        }
    }
    free(tampon);
    HGLOBAL global = NULL;
    if (reussi && premiers) {
        premiers[occupe++] = 0;
        global = fabriquer_hdrop(premiers, occupe);
    }
    free(premiers);
    printf("Presse-papiers : objet n° %u, %s rapatriés dans %ls (%.1f Mo en %llu ms)\n",
           o->numero_annonce & 0x7FFFFFFFu, global ? "fichiers" : "échec : fichiers incomplètement", dossier,
           total / 1048576.0, GetTickCount64() - debut);
    return global;
}

// CF_HDROP des fichiers à la demande : posés tout de suite, sans limite de taille, leur contenu vient à la lecture. NULL si
// Windows les refuse. Appelée sous verrou_liste, liste chargée.
static HGLOBAL hdrop_demande(ObjetDonnees *o)
{
    size_t occupe;
    ULONGLONG debut = GetTickCount64();
    WCHAR *chemins = poser_fichiers_demande(o->numero_annonce, o->fichiers, o->rangs, o->nb_descripteurs, &occupe);
    HGLOBAL global = chemins ? fabriquer_hdrop(chemins, occupe) : NULL;
    printf("Presse-papiers : objet n° %u, fichiers à la demande %s en %llu ms (%ls)\n", o->numero_annonce & 0x7FFFFFFFu,
           global ? "donnés" : "pas possibles", GetTickCount64() - debut, chemins ? chemins : L"");
    free(chemins);
    return global;
}

static HGLOBAL lire_hdrop(ObjetDonnees *o)
{
    AcquireSRWLockExclusive(&o->verrou_liste);
    if (!o->liste_demandee)
        demander_liste(o);
    if (o->fichiers && !o->hdrop_essaye) {
        o->hdrop_essaye = 1;
        o->hdrop = hdrop_demande(o);
        if (!o->hdrop)
            o->hdrop = rapatrier(o);
    }
    HGLOBAL copie = o->hdrop ? copier_global(o->hdrop) : NULL;
    ReleaseSRWLockExclusive(&o->verrou_liste);
    return copie;
}

static int format_ordinaire(const ObjetDonnees *o, UINT format)
{
    for (int i = 0; i < o->nb_formats; i++)
        if (o->formats[i] == format)
            return 1;
    return 0;
}

// Le format et le support demandés sont-ils proposés ? S_OK, ou la raison du refus. lecture : demande de GetData.
static HRESULT verifier_format(const ObjetDonnees *o, const FORMATETC *f, int lecture)
{
    if (f->dwAspect != DVASPECT_CONTENT)
        return DV_E_DVASPECT;
    if (o->avec_fichiers && f->cfFormat == o->format_contenus)
        return f->tymed & TYMED_ISTREAM ? S_OK : DV_E_TYMED;
    if (o->fournisseur.lecture_differee && f->cfFormat == o->format_numero)
        return f->tymed & TYMED_HGLOBAL ? S_OK : DV_E_TYMED;
    if ((o->avec_fichiers && (f->cfFormat == o->format_descripteurs || f->cfFormat == o->format_effet)) ||
        format_ordinaire(o, f->cfFormat))
        return f->tymed & TYMED_HGLOBAL ? S_OK : DV_E_TYMED;
    if (o->avec_fichiers &&
        (f->cfFormat == o->format_rapatries ||
         (f->cfFormat == CF_HDROP && appelant_veut_hdrop(o->fournisseur.lecture_differee, lecture))))
        return f->tymed & TYMED_HGLOBAL ? S_OK : DV_E_TYMED;
    return DV_E_FORMATETC;
}

static HRESULT STDMETHODCALLTYPE objet_query_interface(IDataObject *objet, REFIID iid, void **resultat)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IDataObject)) {
        *resultat = objet;
        IDataObject_AddRef(objet);
        return S_OK;
    }
    if (o->fournisseur.lecture_differee && IsEqualIID(iid, &IID_IDataObjectAsyncCapability)) {
        *resultat = &o->vtbl_differee;
        IDataObject_AddRef(objet);
        return S_OK;
    }
    *resultat = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE objet_add_ref(IDataObject *objet)
{
    return (ULONG)InterlockedIncrement(&((ObjetDonnees *)objet)->references);
}

static ULONG STDMETHODCALLTYPE objet_release(IDataObject *objet)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    LONG reste = InterlockedDecrement(&o->references);
    if (reste == 0) {
        uint32_t numero = o->numero_annonce;
        void (*liberation)(uint32_t) = o->fournisseur.liberation;
        for (int i = 0; i < o->nb_confies; i++)
            ReleaseStgMedium(&o->confies[i].support);
        if (o->vignette)
            GlobalFree(o->vignette);
        if (o->hdrop)
            GlobalFree(o->hdrop);
        liberer_liste_fichiers(o->fichiers, o->nombre);
        free(o->rangs);
        free(o);
        if (liberation)
            liberation(numero);
    }
    return (ULONG)reste;
}

// --- Vignette (confier_vignette)

// En-tête de la vignette. DataExchangeHost ne respecte l'opacité que si elle est déclarée par un masque, et ne lit
// l'image que si les trois masques de couleur sont répétés après l'en-tête (sonde_taille_image_glisser, -alpha7).
// CF_BITMAP n'est pas proposé : il le lirait de préférence, sans l'opacité, et les points transparents seraient noirs.
typedef struct {
    BITMAPV5HEADER v5;
    DWORD masques[3];
} EnteteVignette;

// Opacité d'un point de l'image du glisser, l'atténuation de l'aide de Windows (191/255) défaite
static uint32_t opacite_ravivee(const uint8_t *point)
{
    uint32_t a = ((uint32_t)point[3] * 255 + 95) / 191;
    return a > 255 ? 255 : a;
}

// Processus de DataExchangeHost.exe, une fois reconnu
static volatile LONG processus_dessin;

static int est_processus_dessin(DWORD processus)
{
    if ((DWORD)InterlockedCompareExchange(&processus_dessin, 0, 0) == processus)
        return 1;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processus);
    WCHAR chemin[MAX_PATH];
    DWORD taille = MAX_PATH;
    int reconnu = 0;
    if (h && QueryFullProcessImageNameW(h, 0, chemin, &taille)) {
        const WCHAR *nom = wcsrchr(chemin, L'\\');
        reconnu = _wcsicmp(nom ? nom + 1 : chemin, L"DataExchangeHost.exe") == 0;
    }
    if (h)
        CloseHandle(h);
    if (reconnu)
        InterlockedExchange(&processus_dessin, (LONG)processus);
    return reconnu;
}

// L'appelant peut-il voir la vignette ? DataExchangeHost pose ses premières questions par un fil de ce processus,
// hors de tout appel d'un autre (CoGetCallerTID ne répond pas S_OK) ; ses lectures, elles, viennent de chez lui.
// Un appelant qu'on ne peut identifier la voit aussi.
static int appelant_voit_vignette(ObjetDonnees *o)
{
    if (InterlockedCompareExchange(&o->vignette_retiree, 0, 0))
        return 0;
    DWORD fil = 0;
    if (CoGetCallerTID(&fil) != S_OK)
        return 1;
    HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, fil);
    DWORD processus = h ? GetProcessIdOfThread(h) : 0;
    if (h)
        CloseHandle(h);
    if (!processus || processus == GetCurrentProcessId() || processus == o->processus_permis ||
        est_processus_dessin(processus))
        return 1;
    if (!InterlockedExchange(&o->vignette_refusee_notee, 1))
        printf("Presse-papiers : vignette de l'objet n° %u cachée au processus %lu\n",
               o->numero_annonce & 0x7FFFFFFFu, processus);
    return 0;
}

// La vignette est-elle proposée à cet appelant, sous ce format et ce support ? S_OK, S_FALSE si ce n'est pas une
// demande de vignette, ou la raison du refus
static HRESULT verifier_vignette(ObjetDonnees *o, const FORMATETC *f)
{
    if (f->cfFormat != CF_DIB)
        return S_FALSE;
    AcquireSRWLockShared(&o->verrou_confies);
    int presente = o->vignette != NULL;
    ReleaseSRWLockShared(&o->verrou_confies);
    if (!presente)
        return S_FALSE;
    if (!appelant_voit_vignette(o))
        return DV_E_FORMATETC;
    if (f->dwAspect != DVASPECT_CONTENT)
        return DV_E_DVASPECT;
    return f->tymed & TYMED_HGLOBAL ? S_OK : DV_E_TYMED;
}

static HRESULT lire_vignette(ObjetDonnees *o, const FORMATETC *f, STGMEDIUM *support)
{
    HRESULT verification = verifier_vignette(o, f);
    if (verification != S_OK)
        return verification;
    memset(support, 0, sizeof *support);
    AcquireSRWLockShared(&o->verrou_confies);
    support->tymed = TYMED_HGLOBAL;
    support->hGlobal = o->vignette ? copier_global(o->vignette) : NULL;
    ReleaseSRWLockShared(&o->verrou_confies);
    int fourni = support->hGlobal != NULL;
    DWORD fil = 0;
    if (fourni && !InterlockedExchange(&o->vignette_lue_notee, 1))
        printf("Presse-papiers : vignette de l'objet n° %u lue, fil appelant %lu\n", o->numero_annonce & 0x7FFFFFFFu,
               CoGetCallerTID(&fil) == S_OK ? fil : 0);
    return fourni ? S_OK : E_OUTOFMEMORY;
}

int objet_sans_contenu(IDataObject *objet)
{
    const ObjetDonnees *o = (const ObjetDonnees *)objet;
    return !o->nb_formats && !o->avec_fichiers;
}

int confier_vignette(IDataObject *objet, const uint8_t *points, uint32_t largeur, uint32_t hauteur,
                     DWORD processus_permis)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    if (!o || !o->fournisseur.lecture_differee || !points || !largeur || !hauteur ||
        format_ordinaire(o, CF_DIB) || format_ordinaire(o, CF_BITMAP) || format_ordinaire(o, CF_DIBV5))
        return 0;
    // Glisser vide : une application pourrait accepter la vignette, seule image qu'il contiendrait
    if (objet_sans_contenu(objet))
        return 0;
    // Recadrée sur ce qui est assez opaque : les bords transparents de l'image et l'ombre que l'Explorateur laisse
    // autour de sa miniature la feraient paraître plus petite et décalée
    uint32_t gauche = largeur, droite = 0, haut = hauteur, bas = 0;
    for (uint32_t y = 0; y < hauteur; y++)
        for (uint32_t x = 0; x < largeur; x++) {
            if (opacite_ravivee(points + ((size_t)y * largeur + x) * 4) < SEUIL_OPACITE_RECADRAGE)
                continue;
            gauche = x < gauche ? x : gauche;
            droite = x > droite ? x : droite;
            haut = y < haut ? y : haut;
            bas = y > bas ? y : bas;
        }
    // Toute transparente : gardée entière
    if (gauche > droite) {
        gauche = haut = 0;
        droite = largeur - 1;
        bas = hauteur - 1;
    }
    uint32_t l = droite - gauche + 1, h = bas - haut + 1;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(EnteteVignette) + (size_t)l * h * 4);
    EnteteVignette *e = g ? GlobalLock(g) : NULL;
    if (!e) {
        if (g)
            GlobalFree(g);
        return 0;
    }
    *e = (EnteteVignette){ .v5 = { .bV5Size = sizeof e->v5, .bV5Width = (LONG)l, .bV5Height = (LONG)h, .bV5Planes = 1,
                                   .bV5BitCount = 32, .bV5Compression = BI_BITFIELDS, .bV5SizeImage = l * h * 4,
                                   .bV5RedMask = 0x00FF0000, .bV5GreenMask = 0x0000FF00, .bV5BlueMask = 0x000000FF,
                                   .bV5AlphaMask = 0xFF000000, .bV5CSType = LCS_sRGB, .bV5Intent = LCS_GM_IMAGES },
                           .masques = { 0x00FF0000, 0x0000FF00, 0x000000FF } };
    // Lignes de bas en haut, couleurs d'origine : ni multipliées par l'opacité, ni atténuées par l'aide
    uint8_t *cible = (uint8_t *)(e + 1);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < l; x++) {
            const uint8_t *p = points + ((size_t)(haut + y) * largeur + gauche + x) * 4;
            uint8_t *q = cible + ((size_t)(h - 1 - y) * l + x) * 4;
            for (int c = 0; c < 3; c++) {
                uint32_t v = p[3] ? ((uint32_t)p[c] * 255 + p[3] / 2) / p[3] : 0;
                q[c] = (uint8_t)(v > 255 ? 255 : v);
            }
            q[3] = (uint8_t)opacite_ravivee(p);
        }
    GlobalUnlock(g);
    AcquireSRWLockExclusive(&o->verrou_confies);
    HGLOBAL ancienne = o->vignette;
    o->vignette = g;
    o->processus_permis = processus_permis;
    ReleaseSRWLockExclusive(&o->verrou_confies);
    if (ancienne)
        GlobalFree(ancienne);
    printf("Presse-papiers : vignette de %ux%u (image de %ux%u recadrée) confiée à l'objet n° %u\n", l, h, largeur,
           hauteur, o->numero_annonce & 0x7FFFFFFFu);
    return 1;
}

void retirer_vignette(IDataObject *objet)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    if (!o || InterlockedExchange(&o->vignette_retiree, 1))
        return;
    AcquireSRWLockShared(&o->verrou_confies);
    int presente = o->vignette != NULL;
    ReleaseSRWLockShared(&o->verrou_confies);
    if (presente)
        printf("Presse-papiers : dépôt décidé, vignette de l'objet n° %u retirée\n", o->numero_annonce & 0x7FFFFFFFu);
}

static HRESULT STDMETHODCALLTYPE objet_get_data(IDataObject *objet, FORMATETC *f, STGMEDIUM *support)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    HRESULT vignette = lire_vignette(o, f, support);
    if (vignette != S_FALSE)
        return vignette;
    HRESULT confie = lire_confie(o, f, support);
    if (confie != S_FALSE)
        return confie;
    HRESULT verification = verifier_format(o, f, 1);
    if (FAILED(verification))
        return verification;
    memset(support, 0, sizeof *support);
    if (o->avec_fichiers && f->cfFormat == o->format_contenus) {
        if (!charger_liste(o))
            return E_FAIL;
        if (f->lindex < 0 || (uint32_t)f->lindex >= o->nb_descripteurs)
            return DV_E_LINDEX;
        uint32_t rang = o->rangs[f->lindex];
        if (o->fichiers[rang].dossier)
            return DV_E_LINDEX;
        support->tymed = TYMED_ISTREAM;
        support->pstm = creer_flux(o, rang);
        return support->pstm ? S_OK : E_OUTOFMEMORY;
    }
    HGLOBAL global = NULL;
    if (f->cfFormat == CF_HDROP || f->cfFormat == o->format_rapatries) {
        global = lire_hdrop(o);
    } else if (o->avec_fichiers && f->cfFormat == o->format_descripteurs) {
        if (!charger_liste(o))
            return E_FAIL;
        global = fabriquer_descripteurs(o);
    } else if (o->fournisseur.lecture_differee && f->cfFormat == o->format_numero) {
        if ((global = GlobalAlloc(GMEM_MOVEABLE, sizeof(uint32_t))) != NULL) {
            *(uint32_t *)GlobalLock(global) = o->numero_annonce;
            GlobalUnlock(global);
        }
    } else if (o->avec_fichiers && f->cfFormat == o->format_effet) {
        // Un fichier collé d'ici est toujours copié : l'original reste sur l'autre poste
        if ((global = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD))) != NULL) {
            *(DWORD *)GlobalLock(global) = DROPEFFECT_COPY;
            GlobalUnlock(global);
        }
    } else {
        global = o->fournisseur.contenu(o->numero_annonce, f->cfFormat);
    }
    if (!global)
        return E_FAIL;
    support->tymed = TYMED_HGLOBAL;
    support->hGlobal = global;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE objet_get_data_here(IDataObject *objet, FORMATETC *f, STGMEDIUM *support)
{
    (void)objet, (void)f, (void)support;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE objet_query_get_data(IDataObject *objet, FORMATETC *f)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    HRESULT vignette = verifier_vignette(o, f);
    if (vignette != S_FALSE)
        return vignette;
    AcquireSRWLockShared(&o->verrou_confies);
    int confie = indice_confie(o, f) >= 0;
    ReleaseSRWLockShared(&o->verrou_confies);
    return confie ? S_OK : verifier_format(o, f, 0);
}

static HRESULT STDMETHODCALLTYPE objet_get_canonical(IDataObject *objet, FORMATETC *f, FORMATETC *canonique)
{
    (void)objet, (void)f;
    canonique->ptd = NULL;
    return DATA_S_SAMEFORMATETC;
}

static HGLOBAL copier_global(HGLOBAL source)
{
    SIZE_T taille = GlobalSize(source);
    const void *p = GlobalLock(source);
    HGLOBAL copie = p ? GlobalAlloc(GMEM_MOVEABLE, taille ? taille : 1) : NULL;
    void *q = copie ? GlobalLock(copie) : NULL;
    if (q) {
        memcpy(q, p, taille);
        GlobalUnlock(copie);
    } else if (copie) {
        GlobalFree(copie);
        copie = NULL;
    }
    if (p)
        GlobalUnlock(source);
    return copie;
}

// Indice de la donnée confiée sous ce format et ce support, -1 sinon. Appelée avec verrou_confies tenu.
static int indice_confie(const ObjetDonnees *o, const FORMATETC *f)
{
    for (int i = 0; i < o->nb_confies; i++)
        if (o->confies[i].format.cfFormat == f->cfFormat && (o->confies[i].support.tymed & f->tymed))
            return i;
    return -1;
}

static HRESULT STDMETHODCALLTYPE objet_set_data(IDataObject *objet, FORMATETC *f, STGMEDIUM *support, BOOL garder)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    // L'explorateur dépose dans l'objet du presse-papiers l'effet du collage : rien à en faire. Un objet de glisser
    // garde ce qu'on lui confie en mémoire ou en flux, l'image du glisser notamment.
    int gardable = o->fournisseur.lecture_differee &&
                   (support->tymed == TYMED_HGLOBAL || support->tymed == TYMED_ISTREAM);
    if (!gardable) {
        if (garder)
            ReleaseStgMedium(support);
        return S_OK;
    }
    STGMEDIUM copie = { support->tymed };
    if (garder) {
        copie = *support;
    } else if (support->tymed == TYMED_HGLOBAL) {
        if (!(copie.hGlobal = copier_global(support->hGlobal)))
            return E_OUTOFMEMORY;
    } else {
        copie.pstm = support->pstm;
        IStream_AddRef(copie.pstm);
    }
    // L'ancien support est libéré hors du verrou : sa libération peut appeler le processus qui l'a donné, et COM fait
    // alors entrer sur ce fil d'autres appels vers l'objet (GetData), qui attendraient ce verrou sans fin
    STGMEDIUM ancien = { TYMED_NULL };
    AcquireSRWLockExclusive(&o->verrou_confies);
    FORMATETC cherche = *f;
    cherche.tymed = copie.tymed;
    int i = indice_confie(o, &cherche), nouveau = 0;
    if (i >= 0)
        ancien = o->confies[i].support;
    else if (o->nb_confies < MAX_FORMATS_CONFIES)
        i = o->nb_confies++, nouveau = 1;
    if (i >= 0) {
        o->confies[i].format = cherche;
        o->confies[i].format.ptd = NULL;
        o->confies[i].support = copie;
    }
    ReleaseSRWLockExclusive(&o->verrou_confies);
    if (ancien.tymed != TYMED_NULL)
        ReleaseStgMedium(&ancien);
    if (nouveau) {
        WCHAR nom[64] = L"?";
        GetClipboardFormatNameW(f->cfFormat, nom, 64);
        printf("Presse-papiers : « %ls » confié à l'objet n° %u (%s)\n", nom, o->numero_annonce & 0x7FFFFFFFu,
               copie.tymed == TYMED_HGLOBAL ? "mémoire" : "flux");
    }
    if (i < 0)
        ReleaseStgMedium(&copie);
    return i >= 0 ? S_OK : E_OUTOFMEMORY;
}

// Copie d'une donnée confiée, pour GetData ; renvoie S_FALSE si ce format n'a pas été confié
static HRESULT lire_confie(ObjetDonnees *o, const FORMATETC *f, STGMEDIUM *support)
{
    HRESULT resultat = S_FALSE;
    AcquireSRWLockShared(&o->verrou_confies);
    int i = indice_confie(o, f);
    if (i >= 0) {
        const STGMEDIUM *s = &o->confies[i].support;
        memset(support, 0, sizeof *support);
        support->tymed = s->tymed;
        if (s->tymed == TYMED_HGLOBAL) {
            support->hGlobal = copier_global(s->hGlobal);
            resultat = support->hGlobal ? S_OK : E_OUTOFMEMORY;
        } else {
            support->pstm = s->pstm;
            IStream_AddRef(support->pstm);
            resultat = S_OK;
        }
    }
    ReleaseSRWLockShared(&o->verrou_confies);
    // Hors du verrou : le flux peut venir d'un autre processus (voir objet_set_data)
    if (resultat == S_OK && support->tymed == TYMED_ISTREAM) {
        LARGE_INTEGER debut = { 0 };
        IStream_Seek(support->pstm, debut, STREAM_SEEK_SET, NULL);
    }
    return resultat;
}

static HRESULT STDMETHODCALLTYPE objet_enum_format_etc(IDataObject *objet, DWORD sens, IEnumFORMATETC **liste)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    *liste = NULL;
    if (sens != DATADIR_GET)
        return E_NOTIMPL;
    FORMATETC formats[MAX_FORMATS_ORDINAIRES + 7 + MAX_FORMATS_CONFIES];
    UINT n = 0;
    if (o->fournisseur.lecture_differee)
        formats[n++] = (FORMATETC){ (CLIPFORMAT)o->format_numero, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    AcquireSRWLockShared(&o->verrou_confies);
    for (int i = 0; i < o->nb_confies; i++)
        formats[n++] = o->confies[i].format;
    int vignette = o->vignette != NULL;
    ReleaseSRWLockShared(&o->verrou_confies);
    if (o->avec_fichiers) {
        formats[n++] = (FORMATETC){ (CLIPFORMAT)o->format_descripteurs, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        formats[n++] = (FORMATETC){ (CLIPFORMAT)o->format_contenus, NULL, DVASPECT_CONTENT, -1, TYMED_ISTREAM };
        formats[n++] = (FORMATETC){ (CLIPFORMAT)o->format_effet, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        if (appelant_veut_hdrop(o->fournisseur.lecture_differee, 0))
            formats[n++] = (FORMATETC){ CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    }
    if (vignette && appelant_voit_vignette(o)) {
        formats[n++] = (FORMATETC){ CF_DIB, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    }
    for (int i = 0; i < o->nb_formats; i++)
        formats[n++] = (FORMATETC){ (CLIPFORMAT)o->formats[i], NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    return SHCreateStdEnumFmtEtc(n, formats, liste);
}

static HRESULT STDMETHODCALLTYPE objet_d_advise(IDataObject *objet, FORMATETC *f, DWORD drapeaux, IAdviseSink *sink,
                                                DWORD *connexion)
{
    (void)objet, (void)f, (void)drapeaux, (void)sink, (void)connexion;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE objet_d_unadvise(IDataObject *objet, DWORD connexion)
{
    (void)objet, (void)connexion;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE objet_enum_d_advise(IDataObject *objet, IEnumSTATDATA **liste)
{
    (void)objet;
    *liste = NULL;
    return OLE_E_ADVISENOTSUPPORTED;
}

static const IDataObjectVtbl TABLE_OBJET = {
    objet_query_interface, objet_add_ref, objet_release, objet_get_data, objet_get_data_here,
    objet_query_get_data, objet_get_canonical, objet_set_data, objet_enum_format_etc, objet_d_advise,
    objet_d_unadvise, objet_enum_d_advise,
};

// --- Lecture différée : la cible annonce le début et la fin de sa lecture, qu'elle fait après le glisser

#define OBJET_DE_DIFFEREE(d) ((ObjetDonnees *)((char *)(d) - offsetof(ObjetDonnees, vtbl_differee)))

static HRESULT STDMETHODCALLTYPE differee_query_interface(IDataObjectAsyncCapability *d, REFIID iid, void **resultat)
{
    return objet_query_interface((IDataObject *)OBJET_DE_DIFFEREE(d), iid, resultat);
}

static ULONG STDMETHODCALLTYPE differee_add_ref(IDataObjectAsyncCapability *d)
{
    return objet_add_ref((IDataObject *)OBJET_DE_DIFFEREE(d));
}

static ULONG STDMETHODCALLTYPE differee_release(IDataObjectAsyncCapability *d)
{
    return objet_release((IDataObject *)OBJET_DE_DIFFEREE(d));
}

static HRESULT STDMETHODCALLTYPE differee_set_mode(IDataObjectAsyncCapability *d, BOOL differe)
{
    InterlockedExchange(&OBJET_DE_DIFFEREE(d)->mode_differe, differe ? 1 : 0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE differee_get_mode(IDataObjectAsyncCapability *d, BOOL *differe)
{
    if (!differe)
        return E_INVALIDARG;
    *differe = InterlockedCompareExchange(&OBJET_DE_DIFFEREE(d)->mode_differe, 0, 0) != 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE differee_start(IDataObjectAsyncCapability *d, IBindCtx *contexte)
{
    (void)contexte;
    InterlockedExchange(&OBJET_DE_DIFFEREE(d)->en_operation, 1);
    printf("Presse-papiers : la cible lira les contenus de l'objet n° %u après le glisser\n",
           OBJET_DE_DIFFEREE(d)->numero_annonce & 0x7FFFFFFFu);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE differee_in_operation(IDataObjectAsyncCapability *d, BOOL *en_cours)
{
    if (!en_cours)
        return E_INVALIDARG;
    *en_cours = InterlockedCompareExchange(&OBJET_DE_DIFFEREE(d)->en_operation, 0, 0) != 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE differee_end(IDataObjectAsyncCapability *d, HRESULT resultat, IBindCtx *contexte,
                                              DWORD effet)
{
    (void)contexte;
    InterlockedExchange(&OBJET_DE_DIFFEREE(d)->en_operation, 0);
    printf("Presse-papiers : la cible a fini de lire les contenus de l'objet n° %u (0x%08lx, effet %lu)\n",
           OBJET_DE_DIFFEREE(d)->numero_annonce & 0x7FFFFFFFu, (unsigned long)resultat, effet);
    return S_OK;
}

static const IDataObjectAsyncCapabilityVtbl TABLE_DIFFEREE = {
    differee_query_interface, differee_add_ref, differee_release, differee_set_mode,
    differee_get_mode,        differee_start,   differee_in_operation, differee_end,
};

IDataObject *creer_objet_donnees(uint32_t numero_annonce, const UINT *formats, int nb_formats, int avec_fichiers,
                                 const FournisseurPressePapiers *fournisseur)
{
    if (nb_formats > MAX_FORMATS_ORDINAIRES)
        return NULL;
    ObjetDonnees *o = calloc(1, sizeof *o);
    if (!o)
        return NULL;
    o->lpVtbl = &TABLE_OBJET;
    o->vtbl_differee = &TABLE_DIFFEREE;
    o->mode_differe = fournisseur->lecture_differee != 0;
    o->references = 1;
    InitializeSRWLock(&o->verrou_liste);
    InitializeSRWLock(&o->verrou_confies);
    o->numero_annonce = numero_annonce;
    memcpy(o->formats, formats, (size_t)nb_formats * sizeof *formats);
    o->nb_formats = nb_formats;
    o->avec_fichiers = avec_fichiers;
    o->fournisseur = *fournisseur;
    o->format_descripteurs = RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW);
    o->format_contenus = RegisterClipboardFormatW(CFSTR_FILECONTENTS);
    o->format_effet = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    o->format_numero = RegisterClipboardFormatW(FORMAT_NUMERO_GLISSER);
    o->format_rapatries = RegisterClipboardFormatW(FORMAT_FICHIERS_RAPATRIES);
    return (IDataObject *)o;
}

int formats_ordinaires_objet(IDataObject *objet, UINT *formats, int taille)
{
    ObjetDonnees *o = (ObjetDonnees *)objet;
    int n = o->nb_formats < taille ? o->nb_formats : taille;
    memcpy(formats, o->formats, (size_t)n * sizeof *formats);
    return n;
}
