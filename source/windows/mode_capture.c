#define COBJMACROS
#include "mode_capture.h"

#include <ole2.h>
// En C, cet en-tête définit ses constantes au lieu de les déclarer : deux fichiers d'un programme ne peuvent pas les
// prendre. Les deux utiles sont redonnées ici.
#define __UIA_PatternIds_MODULE_DEFINED__
#define __UIA_EventIds_MODULE_DEFINED__
#define __UIA_PropertyIds_MODULE_DEFINED__
#define __UIA_TextAttributeIds_MODULE_DEFINED__
#define __UIA_ControlTypeIds_MODULE_DEFINED__
#define __UIA_AnnotationTypes_MODULE_DEFINED__
#define __UIA_StyleIds_MODULE_DEFINED__
#define __UIA_LandmarkTypeIds_MODULE_DEFINED__
#define __UIA_HeadingLevelIds_MODULE_DEFINED__
#define __UIA_ChangeIds_MODULE_DEFINED__
#define __UIA_MetadataIds_MODULE_DEFINED__
#define __UIA_OtherConstants_MODULE_DEFINED__
#include <UIAutomationClient.h>

#define UIA_AutomationIdPropertyId 30011
#define UIA_TogglePatternId 10015
#define MARGE_BARRE 24        // autour de ses boutons, en pixels
#define ATTENTE_OUTIL_MS 500  // l'outil figé ne doit pas figer ce fil (22 s par défaut)

static IUIAutomationTogglePattern *bouton = NULL;

void oublier_mode_capture(void)
{
    if (bouton)
        IUIAutomationTogglePattern_Release(bouton);
    bouton = NULL;
}

// Le premier bouton de cet identifiant dans ces fenêtres, à libérer ; NULL s'il n'y en a pas
static IUIAutomationElement *trouver_bouton(const WCHAR *nom, const HWND *fenetres, int nb_fenetres)
{
    IUIAutomationElement *trouve = NULL;
    IUIAutomation2 *automatisation = NULL;
    IUIAutomationCondition *condition = NULL;
    VARIANT identifiant = { .vt = VT_BSTR };
    if (FAILED(CoCreateInstance(&CLSID_CUIAutomation8, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation2,
                                (void **)&automatisation)))
        return NULL;
    IUIAutomation2_put_ConnectionTimeout(automatisation, ATTENTE_OUTIL_MS);
    IUIAutomation2_put_TransactionTimeout(automatisation, ATTENTE_OUTIL_MS);
    identifiant.bstrVal = SysAllocString(nom);
    HRESULT r = IUIAutomation2_CreatePropertyCondition(automatisation, UIA_AutomationIdPropertyId, identifiant, &condition);
    VariantClear(&identifiant);
    for (int i = 0; i < nb_fenetres && SUCCEEDED(r) && !trouve; i++) {
        IUIAutomationElement *fenetre = NULL;
        if (FAILED(IUIAutomation2_ElementFromHandle(automatisation, fenetres[i], &fenetre)) || !fenetre)
            continue;
        if (FAILED(IUIAutomationElement_FindFirst(fenetre, TreeScope_Descendants, condition, &trouve)))
            trouve = NULL;
        IUIAutomationElement_Release(fenetre);
    }
    if (condition)
        IUIAutomationCondition_Release(condition);
    IUIAutomation2_Release(automatisation);
    return trouve;
}

static void chercher_bouton_du_mode(const HWND *voiles, int nb_voiles)
{
    IUIAutomationElement *element = trouver_bouton(L"CaptureModeToggleSwitch", voiles, nb_voiles);
    if (!element)
        return;
    if (FAILED(IUIAutomationElement_GetCurrentPatternAs(element, UIA_TogglePatternId, &IID_IUIAutomationTogglePattern,
                                                        (void **)&bouton)))
        bouton = NULL;
    IUIAutomationElement_Release(element);
}

static int bouton_present(const WCHAR *nom, const HWND *fenetres, int nb_fenetres)
{
    IUIAutomationElement *element = trouver_bouton(nom, fenetres, nb_fenetres);
    if (element)
        IUIAutomationElement_Release(element);
    return element != NULL;
}

HWND voile_de_demarrer(const HWND *voiles, int nb_voiles)
{
    for (int i = 0; i < nb_voiles; i++)
        if (bouton_present(L"StartButton", &voiles[i], 1))
            return voiles[i];
    return NULL;
}

int point_sur_la_barre(HWND voile, POINT point)
{
    // Les boutons des deux bouts de la barre
    const WCHAR *bouts[] = { L"CaptureModeToggleSwitch", L"CloseButton" };
    RECT barre = { 0 }, r;
    for (int i = 0; i < 2; i++) {
        IUIAutomationElement *element = trouver_bouton(bouts[i], &voile, 1);
        if (!element)
            continue;
        if (SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(element, &r)))
            UnionRect(&barre, &barre, &r);
        IUIAutomationElement_Release(element);
    }
    if (IsRectEmpty(&barre))
        return 0;
    InflateRect(&barre, MARGE_BARRE, MARGE_BARRE);
    return PtInRect(&barre, point);
}

ContenuOutil lire_contenu_outil(HWND fenetre)
{
    // « Enregistrer sous » d'une photo, puis d'une vidéo
    if (bouton_present(L"SaveBarButton", &fenetre, 1) || bouton_present(L"saveButton", &fenetre, 1))
        return CONTENU_CAPTURE;
    // « Nouveau » est toujours là : le trouver montre que la fenêtre est prête et se lit
    return bouton_present(L"NewCaptureButton", &fenetre, 1) ? CONTENU_VIDE : CONTENU_INCONNU;
}

ModeCapture lire_mode_capture(const HWND *voiles, int nb_voiles)
{
    enum ToggleState etat;
    if (!bouton)
        chercher_bouton_du_mode(voiles, nb_voiles);
    if (!bouton)
        return MODE_INCONNU;
    if (FAILED(IUIAutomationTogglePattern_get_CurrentToggleState(bouton, &etat))) {
        oublier_mode_capture();
        return MODE_INCONNU;
    }
    return etat == ToggleState_On ? MODE_VIDEO : MODE_PHOTO;
}

void choisir_mode_capture(const HWND *voiles, int nb_voiles, ModeCapture mode)
{
    ModeCapture actuel = lire_mode_capture(voiles, nb_voiles);
    if (actuel != MODE_INCONNU && actuel != mode)
        IUIAutomationTogglePattern_Toggle(bouton);
}
