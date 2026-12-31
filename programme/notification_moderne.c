// Notifications de Windows 10 et 11, appelées en C par leurs interfaces COM (notification_moderne.h)
#define COBJMACROS
#include "notification_moderne.h"

#include <roapi.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <wincodec.h>
#include <winstring.h>

#include <windows.data.xml.dom.h>
#include <windows.ui.notifications.h>

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

// Identifiants relevés dans les en-têtes du kit Windows 10.0.26100.0
static const IID ID_GESTION = { 0x50ac103f, 0xd235, 0x4598, { 0xbb, 0xef, 0x98, 0xfe, 0x4d, 0x1a, 0x3a, 0xd4 } };
static const IID ID_GESTION_2 = { 0x7ab93c52, 0x0e48, 0x4750, { 0xba, 0x9d, 0x1a, 0x41, 0x13, 0x98, 0x18, 0x47 } };
static const IID ID_FABRIQUE = { 0x04124b20, 0x82c6, 0x4229, { 0xb1, 0x09, 0xfd, 0x9e, 0xd4, 0x66, 0x2b, 0x53 } };
static const IID ID_DOCUMENT = { 0xf7f3a506, 0x1e87, 0x42d6, { 0xbc, 0xfb, 0xb8, 0xc8, 0x09, 0xfa, 0x54, 0x94 } };
static const IID ID_LECTURE_XML = { 0x6cd0e74e, 0xee65, 0x4489, { 0x9e, 0xbf, 0xca, 0x43, 0xe8, 0x7b, 0xa6, 0x37 } };
static const IID ID_ECOUTE_CLIC = { 0xab54de2d, 0x97d9, 0x5528, { 0xb6, 0xad, 0x10, 0x5a, 0xfe, 0x15, 0x65, 0x30 } };
static const IID ID_ECOUTE_ECHEC = { 0x95e3e803, 0xc969, 0x5e3a, { 0x97, 0x53, 0xea, 0x2a, 0xd2, 0x2a, 0x9a, 0x33 } };

typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationManagerStatics Gestion;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationManagerStatics2 Gestion2;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationHistory Historique;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotificationFactory Fabrique;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotification Notification;
typedef __x_ABI_CWindows_CUI_CNotifications_CIToastNotifier Annonceur;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlDocument Document;
typedef __x_ABI_CWindows_CData_CXml_CDom_CIXmlDocumentIO LectureXml;
typedef __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_IInspectable EcouteClic;
typedef __FITypedEventHandler_2_Windows__CUI__CNotifications__CToastNotification_Windows__CUI__CNotifications__CToastFailedEventArgs
    EcouteEchec;

#define CLASSE_GESTION L"Windows.UI.Notifications.ToastNotificationManager"
#define LIBERER(objet)                        \
    do {                                      \
        if (objet)                            \
            (objet)->lpVtbl->Release(objet);  \
    } while (0)

// --- Écoute du clic et de l'échec : même forme pour les deux, seul l'identifiant change. Windows l'appelle dans un fil à
// lui : elle ne fait que poster un message.

typedef struct Ecoute Ecoute;
typedef struct {
    HRESULT(STDMETHODCALLTYPE *QueryInterface)(Ecoute *, REFIID, void **);
    ULONG(STDMETHODCALLTYPE *AddRef)(Ecoute *);
    ULONG(STDMETHODCALLTYPE *Release)(Ecoute *);
    HRESULT(STDMETHODCALLTYPE *Invoke)(Ecoute *, Notification *, void *);
} EcouteVtbl;
struct Ecoute {
    const EcouteVtbl *lpVtbl;
    LONG references;
    const IID *identifiant;
    HWND fenetre;
    UINT message;
    WPARAM numero;
    LPARAM devenir;
};

static ULONG STDMETHODCALLTYPE ecoute_retenir(Ecoute *ecoute)
{
    return (ULONG)InterlockedIncrement(&ecoute->references);
}

static ULONG STDMETHODCALLTYPE ecoute_liberer(Ecoute *ecoute)
{
    LONG reste = InterlockedDecrement(&ecoute->references);
    if (!reste)
        free(ecoute);
    return (ULONG)reste;
}

static HRESULT STDMETHODCALLTYPE ecoute_interface(Ecoute *ecoute, REFIID identifiant, void **objet)
{
    // IAgileObject : appelable depuis tout fil
    if (IsEqualIID(identifiant, &IID_IUnknown) || IsEqualIID(identifiant, &IID_IAgileObject) ||
        IsEqualIID(identifiant, ecoute->identifiant)) {
        *objet = ecoute;
        ecoute_retenir(ecoute);
        return S_OK;
    }
    *objet = NULL;
    return E_NOINTERFACE;
}

static HRESULT STDMETHODCALLTYPE ecoute_appeler(Ecoute *ecoute, Notification *notification, void *details)
{
    (void)notification, (void)details;
    PostMessageW(ecoute->fenetre, ecoute->message, ecoute->numero, ecoute->devenir);
    return S_OK;
}

static const EcouteVtbl ECOUTE = { ecoute_interface, ecoute_retenir, ecoute_liberer, ecoute_appeler };

static Ecoute *creer_ecoute(const IID *identifiant, HWND fenetre, UINT message, WPARAM numero, LPARAM devenir)
{
    Ecoute *ecoute = malloc(sizeof *ecoute);
    if (ecoute)
        *ecoute = (Ecoute){ .lpVtbl = &ECOUTE, .references = 1, .identifiant = identifiant, .fenetre = fenetre,
                            .message = message, .numero = numero, .devenir = devenir };
    return ecoute;
}

// --- Identité et image

static HSTRING chaine(const WCHAR *texte)
{
    HSTRING resultat = NULL;
    WindowsCreateString(texte, (UINT32)wcslen(texte), &resultat);
    return resultat;
}

static HRESULT fabrique_de(const WCHAR *classe, const IID *identifiant, void **objet)
{
    HSTRING nom = chaine(classe);
    HRESULT r = RoGetActivationFactory(nom, identifiant, objet);
    WindowsDeleteString(nom);
    return r;
}

static int ecrire_png(HICON image, const WCHAR *chemin)
{
    IWICImagingFactory *wic = NULL;
    IWICBitmap *dessin = NULL;
    IWICStream *flux = NULL;
    IWICBitmapEncoder *codeur = NULL;
    IWICBitmapFrameEncode *cadre = NULL;
    int ecrite =
        SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory,
                                   (void **)&wic)) &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapFromHICON(wic, image, &dessin)) &&
        SUCCEEDED(IWICImagingFactory_CreateStream(wic, &flux)) &&
        SUCCEEDED(IWICStream_InitializeFromFilename(flux, chemin, GENERIC_WRITE)) &&
        SUCCEEDED(IWICImagingFactory_CreateEncoder(wic, &GUID_ContainerFormatPng, NULL, &codeur)) &&
        SUCCEEDED(IWICBitmapEncoder_Initialize(codeur, (IStream *)flux, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(codeur, &cadre, NULL)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Initialize(cadre, NULL)) &&
        SUCCEEDED(IWICBitmapFrameEncode_WriteSource(cadre, (IWICBitmapSource *)dessin, NULL)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Commit(cadre)) && SUCCEEDED(IWICBitmapEncoder_Commit(codeur));
    LIBERER(cadre);
    LIBERER(codeur);
    LIBERER(flux);
    LIBERER(dessin);
    LIBERER(wic);
    return ecrite;
}

static void inscrire_valeur(const WCHAR *nom, const WCHAR *valeur)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, CLE_NOTIFICATIONS, nom, REG_SZ, valeur,
                    (DWORD)((wcslen(valeur) + 1) * sizeof(WCHAR)));
}

void preparer_notifications(HICON image)
{
    PWSTR donnees = NULL;
    WCHAR chemin[MAX_PATH];
    inscrire_valeur(L"DisplayName", NOM_AFFICHE);
    if (image && SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &donnees)) &&
        swprintf(chemin, MAX_PATH, L"%ls\\" NOM_PRODUIT, donnees) > 0) {
        CreateDirectoryW(chemin, NULL);
        if (swprintf(chemin, MAX_PATH, L"%ls\\" NOM_PRODUIT L"\\icone.png", donnees) > 0 && ecrire_png(image, chemin))
            inscrire_valeur(L"IconUri", chemin);
    }
    CoTaskMemFree(donnees);
    retirer_notifications();
}

void retirer_notifications(void)
{
    Gestion2 *gestion = NULL;
    Historique *historique = NULL;
    HSTRING identite = chaine(IDENTITE_NOTIFICATIONS);
    if (SUCCEEDED(fabrique_de(CLASSE_GESTION, &ID_GESTION_2, (void **)&gestion)) &&
        SUCCEEDED(gestion->lpVtbl->get_History(gestion, &historique)))
        historique->lpVtbl->ClearWithId(historique, identite);
    LIBERER(historique);
    LIBERER(gestion);
    WindowsDeleteString(identite);
}

// --- Envoi

// Un nom de fichier peut contenir « & »
static void ajouter_texte_xml(WCHAR *xml, size_t taille, const WCHAR *texte)
{
    for (; *texte; texte++) {
        const WCHAR seul[2] = { *texte, 0 };
        wcsncat_s(xml, taille, *texte == L'&' ? L"&amp;" : *texte == L'<' ? L"&lt;" : *texte == L'>' ? L"&gt;" : seul,
                  _TRUNCATE);
    }
}

static Document *lire_document(const WCHAR *xml)
{
    IInspectable *objet = NULL;
    LectureXml *lecture = NULL;
    Document *document = NULL;
    HSTRING classe = chaine(L"Windows.Data.Xml.Dom.XmlDocument"), contenu = chaine(xml);
    if (SUCCEEDED(RoActivateInstance(classe, &objet)) &&
        SUCCEEDED(objet->lpVtbl->QueryInterface(objet, &ID_LECTURE_XML, (void **)&lecture)) &&
        SUCCEEDED(lecture->lpVtbl->LoadXml(lecture, contenu)))
        objet->lpVtbl->QueryInterface(objet, &ID_DOCUMENT, (void **)&document);
    LIBERER(lecture);
    LIBERER(objet);
    WindowsDeleteString(classe);
    WindowsDeleteString(contenu);
    return document;
}

// Une notification libérée ne signale plus son clic : les dernières sont gardées
#define NB_GARDEES 16
static Notification *gardees[NB_GARDEES];
static int prochaine_gardee = 0;

int envoyer_notification(HWND fenetre, UINT message, WPARAM numero, const WCHAR *titre, const WCHAR *texte,
                         Urgence urgence)
{
    static WCHAR xml[4096];
    Gestion *gestion = NULL;
    Fabrique *fabrique = NULL;
    Annonceur *annonceur = NULL;
    Notification *notification = NULL;
    __x_ABI_CWindows_CUI_CNotifications_CNotificationSetting reglage = NotificationSetting_Enabled;
    EventRegistrationToken jeton;
    int envoyee = 0;
    swprintf(xml, _countof(xml), L"<toast%ls><visual><binding template=\"ToastGeneric\"><text>",
             urgence == NOTIFICATION_URGENTE ? L" scenario=\"urgent\"" : L"");
    ajouter_texte_xml(xml, _countof(xml), titre);
    wcscat_s(xml, _countof(xml), L"</text><text>");
    ajouter_texte_xml(xml, _countof(xml), texte);
    wcsncat_s(xml, _countof(xml), L"</text></binding></visual></toast>", _TRUNCATE);
    HSTRING identite = chaine(IDENTITE_NOTIFICATIONS);
    Document *document = lire_document(xml);
    Ecoute *clic = creer_ecoute(&ID_ECOUTE_CLIC, fenetre, message, numero, NOTIFICATION_CLIQUEE);
    Ecoute *echec = creer_ecoute(&ID_ECOUTE_ECHEC, fenetre, message, numero, NOTIFICATION_MANQUEE);
    if (document && clic && echec && SUCCEEDED(fabrique_de(CLASSE_GESTION, &ID_GESTION, (void **)&gestion)) &&
        SUCCEEDED(gestion->lpVtbl->CreateToastNotifierWithId(gestion, identite, &annonceur))) {
        // Illisible avant la toute première notification
        if (SUCCEEDED(annonceur->lpVtbl->get_Setting(annonceur, &reglage)) && reglage != NotificationSetting_Enabled)
            envoyee = 1;
        else if (SUCCEEDED(fabrique_de(L"Windows.UI.Notifications.ToastNotification", &ID_FABRIQUE,
                                       (void **)&fabrique)) &&
                 SUCCEEDED(fabrique->lpVtbl->CreateToastNotification(fabrique, document, &notification)) &&
                 SUCCEEDED(notification->lpVtbl->add_Activated(notification, (EcouteClic *)clic, &jeton)) &&
                 SUCCEEDED(notification->lpVtbl->add_Failed(notification, (EcouteEchec *)echec, &jeton)))
            envoyee = SUCCEEDED(annonceur->lpVtbl->Show(annonceur, notification));
    }
    if (notification) {
        LIBERER(gardees[prochaine_gardee]);
        gardees[prochaine_gardee] = notification;
        prochaine_gardee = (prochaine_gardee + 1) % NB_GARDEES;
    }
    LIBERER(echec);
    LIBERER(clic);
    LIBERER(fabrique);
    LIBERER(annonceur);
    LIBERER(gestion);
    LIBERER(document);
    WindowsDeleteString(identite);
    return envoyee;
}
