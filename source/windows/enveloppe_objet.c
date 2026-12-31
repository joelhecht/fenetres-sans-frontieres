// Enveloppe d'un objet de données (enveloppe_objet.h) : transmet chaque appel reçu à l'objet enveloppé, et le note
// si la trace est demandée. Seule exception : CF_HDROP, réservé aux applications qui ne lisent pas les fichiers
// virtuels.
#define COBJMACROS
#include "enveloppe_objet.h"

#include "objet_donnees_presse_papiers.h"

#include <shlobj.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    IDataObjectVtbl *lpVtbl;
    LONG references;
    IDataObject *interieur;
    const char *nom;
    int trace;
} Enveloppe;

static void (*sortie_redirigee)(const char *texte);

void rediriger_trace_enveloppe(void (*ecrire)(const char *texte))
{
    sortie_redirigee = ecrire;
}

static void noter(const Enveloppe *e, const char *format, ...)
{
    if (!e->trace)
        return;
    char texte[1200];
    va_list args;
    va_start(args, format);
    vsnprintf(texte, sizeof texte, format, args);
    va_end(args);
    if (sortie_redirigee) {
        char ligne[1300];
        snprintf(ligne, sizeof ligne, "Enveloppe %s : %s", e->nom, texte);
        sortie_redirigee(ligne);
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    printf("[%02u:%02u:%02u.%03u] Enveloppe %s : %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, e->nom, texte);
}

static void nom_format(CLIPFORMAT format, char *texte, size_t taille)
{
    WCHAR nom[128];
    if (GetClipboardFormatNameW(format, nom, 128))
        WideCharToMultiByte(CP_UTF8, 0, nom, -1, texte, (int)taille, NULL, NULL);
    else
        snprintf(texte, taille, "n° %u", (unsigned)format);
}

static void decrire_formatetc(const FORMATETC *f, char *texte, size_t taille)
{
    char nom[200];
    nom_format(f->cfFormat, nom, sizeof nom);
    snprintf(texte, taille, "« %s » tymed 0x%lx aspect %lu lindex %ld", nom, (unsigned long)f->tymed,
             (unsigned long)f->dwAspect, f->lindex);
}

static HRESULT STDMETHODCALLTYPE enveloppe_interface(IDataObject *objet, REFIID iid, void **resultat)
{
    Enveloppe *e = (Enveloppe *)objet;
    WCHAR texte[64];
    StringFromGUID2(iid, texte, 64);
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IDataObject)) {
        *resultat = objet;
        InterlockedIncrement(&e->references);
        noter(e, "QueryInterface %ls -> l'enveloppe", texte);
        return S_OK;
    }
    // Rien d'autre n'est transmis : un IMarshal de l'objet enveloppé ferait passer à l'autre processus une référence
    // directe vers lui, sans l'enveloppe
    *resultat = NULL;
    noter(e, "QueryInterface %ls -> refusé", texte);
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE enveloppe_ajouter(IDataObject *objet)
{
    return (ULONG)InterlockedIncrement(&((Enveloppe *)objet)->references);
}

static ULONG STDMETHODCALLTYPE enveloppe_liberer(IDataObject *objet)
{
    Enveloppe *e = (Enveloppe *)objet;
    LONG reste = InterlockedDecrement(&e->references);
    if (!reste) {
        IDataObject_Release(e->interieur);
        free(e);
    }
    return (ULONG)reste;
}

// CF_HDROP (fichiers rapatriés) n'est servi, sous le format privé de l'objet enveloppé, qu'à une application qui ne
// lit pas les fichiers virtuels ; une autre cible, l'Explorateur notamment, garde les fichiers virtuels, lus au fil de
// la copie. Renvoie 0 si la demande est refusée, sinon la demande à transmettre dans *transmis. lecture : demande de
// GetData. L'enveloppe ne sert qu'aux glissers.
static int demande_transmise(const FORMATETC *f, FORMATETC *transmis, int lecture)
{
    *transmis = *f;
    if (f->cfFormat != CF_HDROP)
        return 1;
    if (!appelant_veut_hdrop(1, lecture))
        return 0;
    transmis->cfFormat = (CLIPFORMAT)RegisterClipboardFormatW(FORMAT_FICHIERS_RAPATRIES);
    return 1;
}

static HRESULT STDMETHODCALLTYPE enveloppe_get_data(IDataObject *objet, FORMATETC *f, STGMEDIUM *support)
{
    Enveloppe *e = (Enveloppe *)objet;
    FORMATETC transmis;
    HRESULT r =
        demande_transmise(f, &transmis, 1) ? IDataObject_GetData(e->interieur, &transmis, support) : DV_E_FORMATETC;
    char texte[300];
    decrire_formatetc(f, texte, sizeof texte);
    noter(e, "GetData %s -> 0x%08lx%s", texte, (unsigned long)r,
          r != S_OK                          ? ""
          : support->tymed == TYMED_HGLOBAL ? " (mémoire)"
          : support->tymed == TYMED_ISTREAM ? " (flux)"
                                             : " (autre)");
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_get_data_here(IDataObject *objet, FORMATETC *f, STGMEDIUM *support)
{
    Enveloppe *e = (Enveloppe *)objet;
    HRESULT r = IDataObject_GetDataHere(e->interieur, f, support);
    char texte[300];
    decrire_formatetc(f, texte, sizeof texte);
    noter(e, "GetDataHere %s -> 0x%08lx", texte, (unsigned long)r);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_query_get_data(IDataObject *objet, FORMATETC *f)
{
    Enveloppe *e = (Enveloppe *)objet;
    FORMATETC transmis;
    HRESULT r = demande_transmise(f, &transmis, 0) ? IDataObject_QueryGetData(e->interieur, &transmis) : DV_E_FORMATETC;
    char texte[300];
    decrire_formatetc(f, texte, sizeof texte);
    noter(e, "QueryGetData %s -> 0x%08lx", texte, (unsigned long)r);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_canonique(IDataObject *objet, FORMATETC *f, FORMATETC *canonique)
{
    Enveloppe *e = (Enveloppe *)objet;
    HRESULT r = IDataObject_GetCanonicalFormatEtc(e->interieur, f, canonique);
    char texte[300];
    decrire_formatetc(f, texte, sizeof texte);
    noter(e, "GetCanonicalFormatEtc %s -> 0x%08lx", texte, (unsigned long)r);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_set_data(IDataObject *objet, FORMATETC *f, STGMEDIUM *support, BOOL garder)
{
    Enveloppe *e = (Enveloppe *)objet;
    DWORD tymed = support->tymed;
    // Les 4 premiers octets, lus avant que l'objet ne prenne le support
    unsigned long valeur = 0xFFFFFFFF;
    if (tymed == TYMED_HGLOBAL && support->hGlobal && GlobalSize(support->hGlobal) >= 4) {
        const void *p = GlobalLock(support->hGlobal);
        if (p) {
            memcpy(&valeur, p, 4);
            GlobalUnlock(support->hGlobal);
        }
    }
    // S_FALSE : l'appelant est dans un autre processus
    DWORD fil_appelant = 0;
    HRESULT provenance = CoGetCallerTID(&fil_appelant);
    HRESULT r = IDataObject_SetData(e->interieur, f, support, garder);
    char texte[300];
    decrire_formatetc(f, texte, sizeof texte);
    noter(e, "SetData %s, support 0x%lx, garder %d, valeur 0x%lx, appelant %s fil %lu -> 0x%08lx", texte,
          (unsigned long)tymed, garder, valeur,
          provenance == S_OK ? "d'ici" : provenance == S_FALSE ? "d'un autre processus" : "direct",
          (unsigned long)fil_appelant, (unsigned long)r);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_enum(IDataObject *objet, DWORD sens, IEnumFORMATETC **liste)
{
    Enveloppe *e = (Enveloppe *)objet;
    HRESULT r = IDataObject_EnumFormatEtc(e->interieur, sens, liste);
    // CF_HDROP s'ajoute à la liste si l'objet enveloppé fournit les fichiers rapatriés
    FORMATETC hdrop = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    FORMATETC rapatries = hdrop;
    rapatries.cfFormat = (CLIPFORMAT)RegisterClipboardFormatW(FORMAT_FICHIERS_RAPATRIES);
    if (r == S_OK && *liste && sens == DATADIR_GET && appelant_veut_hdrop(1, 0) &&
        IDataObject_QueryGetData(e->interieur, &rapatries) == S_OK) {
        FORMATETC formats[64];
        ULONG n = 0;
        int deja = 0;
        while (n < 63 && IEnumFORMATETC_Next(*liste, 1, &formats[n], NULL) == S_OK)
            deja |= formats[n++].cfFormat == CF_HDROP;
        if (!deja)
            formats[n++] = hdrop;
        IEnumFORMATETC *complete = NULL;
        if (SHCreateStdEnumFmtEtc(n, formats, &complete) == S_OK) {
            IEnumFORMATETC_Release(*liste);
            *liste = complete;
        } else {
            IEnumFORMATETC_Reset(*liste);
        }
    }
    char texte[1000] = "";
    IEnumFORMATETC *copie = NULL;
    if (e->trace && r == S_OK && *liste && IEnumFORMATETC_Clone(*liste, &copie) == S_OK) {
        FORMATETC f;
        while (IEnumFORMATETC_Next(copie, 1, &f, NULL) == S_OK) {
            char nom[200];
            nom_format(f.cfFormat, nom, sizeof nom);
            size_t n = strlen(texte);
            snprintf(texte + n, sizeof texte - n, " « %s »/0x%lx", nom, (unsigned long)f.tymed);
        }
        IEnumFORMATETC_Release(copie);
    }
    noter(e, "EnumFormatEtc sens %lu -> 0x%08lx :%s", (unsigned long)sens, (unsigned long)r, texte);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_d_advise(IDataObject *objet, FORMATETC *f, DWORD drapeaux, IAdviseSink *s,
                                                 DWORD *connexion)
{
    Enveloppe *e = (Enveloppe *)objet;
    HRESULT r = IDataObject_DAdvise(e->interieur, f, drapeaux, s, connexion);
    noter(e, "DAdvise -> 0x%08lx", (unsigned long)r);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_d_unadvise(IDataObject *objet, DWORD connexion)
{
    Enveloppe *e = (Enveloppe *)objet;
    HRESULT r = IDataObject_DUnadvise(e->interieur, connexion);
    noter(e, "DUnadvise -> 0x%08lx", (unsigned long)r);
    return r;
}

static HRESULT STDMETHODCALLTYPE enveloppe_enum_d_advise(IDataObject *objet, IEnumSTATDATA **liste)
{
    Enveloppe *e = (Enveloppe *)objet;
    HRESULT r = IDataObject_EnumDAdvise(e->interieur, liste);
    noter(e, "EnumDAdvise -> 0x%08lx", (unsigned long)r);
    return r;
}

static IDataObjectVtbl table_enveloppe = { enveloppe_interface,  enveloppe_ajouter,       enveloppe_liberer,
                                           enveloppe_get_data,   enveloppe_get_data_here, enveloppe_query_get_data,
                                           enveloppe_canonique,  enveloppe_set_data,      enveloppe_enum,
                                           enveloppe_d_advise,   enveloppe_d_unadvise,    enveloppe_enum_d_advise };

IDataObject *envelopper_objet(IDataObject *objet, const char *nom)
{
    IDataObject_AddRef(objet);
    Enveloppe *e = calloc(1, sizeof *e);
    if (!e)
        return objet;
    e->lpVtbl = &table_enveloppe;
    e->references = 1;
    e->interieur = objet;
    e->nom = nom;
    e->trace = trace_enveloppe_demandee();
    return (IDataObject *)e;
}

int trace_enveloppe_demandee(void)
{
#ifdef _DEBUG
    return GetFileAttributesW(L"C:\\ProgramData\\PartageFenetres\\espion_glisser") != INVALID_FILE_ATTRIBUTES;
#else
    return 0;
#endif
}
