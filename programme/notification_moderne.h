// Notifications de Windows 10 et 11 (WinRT), qui peuvent être urgentes : affichées malgré « Ne pas déranger », si
// l'utilisateur l'a accordé. Windows le lui demande de lui-même, à la place de la première urgente retenue.
// Elles demandent une identité d'application, inscrite pour chaque utilisateur.
#ifndef NOTIFICATION_MODERNE_H
#define NOTIFICATION_MODERNE_H

#include <windows.h>

#include "nom_produit.h"

#define IDENTITE_NOTIFICATIONS NOM_PRODUIT L".Icone"
// Sous HKEY_CURRENT_USER ; la valeur IconUri donne l'image montrée avec le nom
#define CLE_NOTIFICATIONS L"Software\\Classes\\AppUserModelId\\" IDENTITE_NOTIFICATIONS

typedef enum {
    NOTIFICATION_ORDINAIRE,
    NOTIFICATION_URGENTE,
} Urgence;

// Ce que devient une notification, dans le lparam du message reçu
enum {
    NOTIFICATION_CLIQUEE = 1,
    NOTIFICATION_MANQUEE = 2,  // Windows n'a pas pu la montrer
};

// Inscrit l'identité et son image, et retire les notifications d'une icône précédente : leur clic ne mènerait à rien.
// COM doit être initialisé dans le fil appelant.
void preparer_notifications(HICON image);
void retirer_notifications(void);

// Montre une notification. fenetre recevra message, avec numero dans wparam et ce qu'elle devient dans lparam.
// Renvoie 0 si elle n'a pas pu être envoyée ; 1 si l'utilisateur les a bloquées, c'est son choix.
int envoyer_notification(HWND fenetre, UINT message, WPARAM numero, const WCHAR *titre, const WCHAR *texte,
                         Urgence urgence);

#endif
