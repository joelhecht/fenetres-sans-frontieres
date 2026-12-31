// Zone de travail d'un écran virtuel, accordée à celle de l'écran qu'il reproduit : une fenêtre agrandie y prend alors la
// même place, même si les barres des tâches des deux postes diffèrent. Personne ne voit la barre d'un écran virtuel.
#ifndef ZONE_DE_TRAVAIL_H
#define ZONE_DE_TRAVAIL_H

#include "description_ecrans.h"

// Deux moyens, selon la barre que Windows a mise sur l'écran virtuel :
// - affichée : elle est désenregistrée (ABM_REMOVE), puis la zone de travail est écrite. L'Explorateur ne la recalcule plus,
//   jusqu'à ce que l'écran soit recréé ou que la barre du poste change ;
// - absente, ou masquée automatiquement : l'Explorateur remet sans cesse une zone entière, même après ce retrait. Une barre
//   invisible lui est déclarée, qu'il compte dans ses calculs.
// Un fil à part s'en charge, car l'Explorateur peut tarder à répondre.

// Réserves de la barre de Windows sur cet écran secondaire : nulles si elle est absente. Masquée automatiquement, elle peut
// garder sa place à l'écran : à l'appelant de le savoir.
void lire_barre_de_windows(const DescriptionEcran *ecran, DescriptionEcran *reserves);

// Écrans virtuels dont la barre de Windows doit laisser passer les clics : personne ne la voit, mais elle recevrait ceux de
// l'autre poste au bas d'une vidéo en plein écran, ou d'une fenêtre agrandie plus grande que la zone de travail d'ici.
// À appeler régulièrement : l'Explorateur peut refaire une barre, ou en déplacer une vers un écran réel, qui retrouve alors
// ses clics. retirer_barres_invisibles et fermer_barres_invisibles les rendent toutes.
void demander_barres_traversables(const DescriptionEcran *ecrans, int nb);

// Barre invisible sur chaque bord que voulu réserve, pour l'écran virtuel de ce rang ; aucune si voulu est NULL
void demander_barres_invisibles(int rang, const DescriptionEcran *ecran, const DescriptionEcran *voulu);

// Déclare de nouveau les barres invisibles de cet écran virtuel, restées sans effet
void redeclarer_barres_invisibles(int rang);

// Barre du poste affichée seulement : une barre invisible n'a plus d'effet sur un écran dont la barre est désenregistrée pendant
// qu'elle est masquée. Désenregistre la barre de Windows de l'écran virtuel, écrit les réserves de voulu dans sa zone de travail, et ajuste les
// fenêtres qui y sont déjà agrandies. actuel : l'écran, avec ses réserves du moment.
void demander_zone_de_travail(int rang, const DescriptionEcran *actuel, const DescriptionEcran *voulu);

// À appeler avant de déplacer ou de retirer les écrans virtuels : une barre invisible restée à l'ancienne place réserverait
// celle d'un autre écran
void retirer_barres_invisibles(void);

// Les retire, attend que ce soit fait, et arrête leur fil
void fermer_barres_invisibles(void);

#endif
