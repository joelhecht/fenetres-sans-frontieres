# Limites connues, comportements de Windows et compatibilité

État au 31/12/2026, version 0.12.0. L'architecture est décrite dans `architecture.md`.

Le logiciel a été essayé entre deux ordinateurs sous Windows 11 : une tablette dont l'écran est réglé à 200 %, et un
ordinateur de bureau à trois écrans réglés à 100 %. L'installation a aussi été essayée sur un troisième, sous Windows 11
également. Les échelles de 125 % et 150 % sont prévues par le calcul, mais presque pas essayées.

Dans ce document, un **miroir** est la fenêtre qui montre, sur un ordinateur, une fenêtre de l'autre. Les **écrans virtuels**
d'un ordinateur représentent les écrans réels de l'autre.

## 1. Limites du logiciel

- **Deux ordinateurs reliés à la fois.** Plusieurs peuvent être autorisés, mais un seul peut être connecté à la fois.
- **Même réseau local** : la règle du pare-feu n'admet que le même sous-réseau.
- **Windows 64 bits** (x64) seulement.
- **Le son reste sur l'ordinateur d'origine** de la fenêtre.
- **Session verrouillée, ou demande d'autorisation de Windows** : la souris et le clavier de l'autre ordinateur sont opérationnels, mais
  les fenêtres n'y sont pas montrées. Sans session ouverte il n'y a pas de partage de fenêtres.
- **Sans le pilote d'écran virtuel**, le partage ne fonctionne pas et la souris et les fenêtres restent sur leur ordinateur. L'icône et la page
  « Diagnostic » signalent cette anomalie.
- **Claviers de langues différentes** : c'est la place de la touche qui est transmise, pas le caractère. Le caractère écrit dépend donc de la langue de clavier réglée sur l'ordinateur d'origine de la fenêtre où l'on écrit, et non sur celui où le clavier est branché. Par exemple, la touche « A » d'un clavier français écrit « q » dans une fenêtre venant d'un ordinateur réglé en anglais (États-Unis). Pour l'éviter, il faut ajouter la langue du clavier utilisé dans le Windows de l'ordinateur d'origine de la fenêtre, puis la choisir avec Windows + Espace. Le presse-papiers et les émojis ne sont pas concernés.
- **Fichiers dont la copie est marquée confidentielle dans un geste de copier/coller** : ils restent sur leur ordinateur. Un texte
  ou une image confidentiels se collent sur l'autre, sans entrer dans son historique du presse-papiers.
- **Touches propres à certains claviers** : celles des claviers coréens (Hangul, Hanja) et le séparateur du pavé numérique
  brésilien ne sont pas transmis. À priori, leur frappe reste sur l'ordinateur où on la tape ; pas essayé.
- **Bouton d'un miroir dans la barre des tâches** : il ne peut pas être épinglé, et sa liste est limitée aux 13 lignes que
  montre Windows.
- **Enregistrement vidéo de l'outil de capture** : le son est celui de l'ordinateur enregistré, et la zone tient sur un seul écran.
- **Fichiers glissés ou copiés d'un ordinateur à l'autre** : leur contenu est lu à la demande. Un dossier montre son contenu au
  moment du geste ; ce qui est créé ensuite sur l'ordinateur d'origine n'apparaît pas. Un fichier jamais lu ne peut plus
  l'être si l'autre ordinateur est déconnecté.

## 2. Anomalies connues

| Anomalie | État |
|---|---|
| Le pilote d'écran virtuel SudoVDA plante parfois au réveil des écrans (3 fois sur 73 réveils) | Défaut du pilote. Le partage le relance et recrée les écrans ; s'il n'y arrive pas, l'icône le signale |
| Texte du dépôt (« Copier vers… ») décalé quand un glisser part d'un écran virtuel d'une autre échelle et revient sur un écran réel | Pas de solution connue (§ 3.1) |
| Ordinateur portable sur batterie : une fenêtre à cheval entre deux ordinateurs fait quelques sauts | Cause non cherchée |
| Barre des tâches figée quelques secondes à la connexion | Vient de l'Explorateur (§ 3.2) |
| Après une suite de changements d'écrans, le clic droit sur le bouton d'un miroir n'ouvre plus de menu | Redémarrer l'Explorateur. Vu seulement dans les essais automatiques |
| Glisser figé, Explorateur qui dessine mal ou refuse un dépôt après des glissers ratés | Vus rarement, pas reproduits. Redémarrer l'Explorateur dans le second cas |
| Explorateur planté pendant un glisser, à la remise à l'échelle de l'image | Vu une fois ; 0 fois sur 20 en essayant de le reproduire |
| Fenêtre réduite vers la barre des tâches d'un autre écran | Vu une fois, disparu en redémarrant l'Explorateur |
| Survoler certaines applications avec des fichiers de l'autre ordinateur suffit à les copier | Ces applications demandent les fichiers dès le survol |
| Un terminal réglé transparent sans flou paraît flouté dans son miroir | L'image reçue ne permet pas de distinguer les deux |

## 3. Comportements de Windows rencontrés

Contourné : l'utilisateur ne devrait pas le voir. Laissé : le comportement reste visible.

### 3.1 Écrans d'échelles différentes

C'est la première source d'incohérences. Une fenêtre qui passe d'un ordinateur à l'autre change souvent d'échelle, comme entre
deux écrans d'un même ordinateur.

| Comportement | Traitement |
|---|---|
| Une fenêtre à cheval prend l'échelle de l'écran qui en porte la plus grande partie. Elle change donc brusquement de taille pendant le déplacement, et le curseur peut se retrouver hors d'elle | Laissé : c'est aussi le cas sans le partage |
| Un programme qui ne connaît que l'échelle générale de l'ordinateur est redimensionné par Windows : texte flou sur les écrans d'une autre échelle | Laissé. Remède : propriétés du programme, Compatibilité, mise à l'échelle « Système (avancé) » : à essayer au cas par cas, car certains menus s'affichent parfois mal dans ce mode. |
| L'image d'un glisser est préparée à l'échelle de l'écran de départ et n'est plus adaptée ensuite : trop grande, trop petite ou loin du curseur sur un autre écran | Contourné : le partage remet l'image à la bonne échelle |
| L'Explorateur place le texte du dépôt d'après l'échelle de départ, même si l'image a été corrigée. Mesuré : (+26, +30) du curseur au lieu de (+12, +13) | Laissé. Une correction essayée ne valait que dans certains cas |
| L'image d'un glisser parti du fil d'Ariane d'un explorateur, ou de certaines applications, est dessinée à l'échelle générale de l'ordinateur, quel que soit l'écran | Contourné en partie |
| La taille montrée dépend de la façon dont la fenêtre survolée gère l'échelle, et pas seulement de l'écran | Contourné quand l'image est connue du partage |
| La position (-32000, -32000) des fenêtres réduites est elle-même mise à l'échelle : lue (-16000, -16000) pour une fenêtre à 100 %, l'écran principal étant à 200 % | Contourné : le seuil tient compte des échelles jusqu'à 500 % |
| Menu de certaines applications deux fois trop petit et mal placé, Maj tenue pendant le clic droit sur leur bouton | Laissé : reproduit sans le partage |
| Fenêtre « Copie de fichiers » : texte à la ligne à chaque lettre | Laissé |
| Informations du compte, dans le menu Démarrer, deux fois trop grandes sur l'écran voisin | Laissé. Très probablement Windows, pas vérifié sans le partage |

### 3.2 Écrans et barre des tâches

| Comportement | Traitement |
|---|---|
| Une disposition d'écrans « acceptée » est seulement enregistrée : Windows peut déplacer les écrans voisins, ou en refuser un | Contourné : le résultat est toujours relu |
| Windows retient une disposition par ensemble d'écrans branchés. Quand les écrans virtuels reviennent, il rétablit l'ancienne, écran principal compris | Contourné : écrans relus, place recalculée. Un écran principal changé pendant une longue coupure redevient l'ancien |
| Un nouvel écran peut être mis en duplication d'un écran réel | Contourné : le mode étendu est demandé |
| Les fenêtres d'un écran qui disparaît sont tantôt déplacées, tantôt réduites | Contourné : le partage les ramène avant de retirer un écran |
| À l'arrivée d'écrans, l'Explorateur se fige par à-coups : 1,5 s au total pour un écran, environ 4 s pour trois, sans le partage | Laissé |
| L'Explorateur rétablit la zone de travail des écrans virtuels selon sa propre barre des tâches, alors qu'elle doit suivre celle de l'autre ordinateur | Contourné : barre de l'écran virtuel retirée de la liste de l'Explorateur, ou barre invisible déclarée |
| La barre des tâches d'un écran virtuel, que personne ne voit, reçoit les clics faits au bas d'une fenêtre en plein écran | Contourné : elle laisse passer les clics |
| Une fenêtre invisible aussi grande qu'un écran déclenche « Ne pas déranger », et les notifications sont retenues | Contourné (§ 4) |

### 3.3 Fenêtres

| Comportement | Traitement |
|---|---|
| L'image capturée d'une fenêtre ne contient ni le flou ajouté par Windows, ni son ombre, ni son opacité d'ensemble | Contourné : flou et ombre refaits sur le miroir |
| La fin d'une capture peut attendre sans limite quand la fenêtre vient d'être détruite | Contourné : elle se fait à part |
| La première demande « toujours devant » d'une fenêtre neuve est parfois acceptée sans effet | Contourné : la demande est répétée |
| Windows limite le droit d'un programme à activer une fenêtre | Contourné |
| Échap est ignoré par un menu ouvert avec Maj + clic droit, si Maj se répète pendant l'appui | Laissé : 12 fois sur 12 sans le partage. Un clic ailleurs ferme le menu |
| Pendant un redimensionnement, le bord s'arrête parfois à 2 ou 3 pixels du curseur, jusqu'au relâchement du bouton | Laissé : vu aussi partage en pause |
| La liste de la fenêtre « Copie de fichiers » ignore la molette | Laissé : vu aussi avec une souris branchée sur le même ordinateur |

### 3.4 Glisser-déposer, clavier et fichiers

| Comportement | Traitement |
|---|---|
| L'image d'un glisser est cachée au-dessus d'une fenêtre qui n'accepte pas de dépôt, ou lancée en administrateur | Laissé |
| L'Explorateur ne fournit parfois pas d'image : un cadre blanc apparaît | Laissé |
| Il faut plusieurs appuis sur Échap pour arrêter un glisser parti d'un Explorateur en arrière-plan | Laissé |
| Déposer des fichiers dont le contenu vient à la demande ouvre l'ancienne fenêtre « Copie de fichiers » | Laissé |
| Certaines applications (celles faites avec Qt, GTK, JavaFX, Windows Forms…) n'acceptent que de vrais fichiers | Contourné : de vrais chemins leur sont donnés |
| Le Bloc-notes de Windows 11 perd ou répète des caractères simulés envoyés trop vite | Contourné : un caractère toutes les 20 ms, soit 20 s pour 1 000 |
| Les émojis du clavier tactile vont à la fenêtre active sans passer par les frappes | Contourné : un champ de saisie invisible les reçoit |
| Un dossier surveillé empêche de renommer celui qui le contient | Laissé |

## 4. Fonctions et réglages non documentés

Microsoft peut les changer ou les retirer sans prévenir. La dernière colonne vient de la lecture du code : ces pannes
n'ont pas été provoquées.

| Élément | Emploi | S'il disparaît |
|---|---|---|
| Types internes -3 et -4 de `DisplayConfigGetDeviceInfo` et `DisplayConfigSetDeviceInfo` (`mise_a_echelle.c`) | Donner à l'écran virtuel l'échelle de l'écran qu'il représente | **Bloquant dès que l'échelle voulue n'est pas celle que Windows donne d'office** : la disposition est jugée non conforme, et les fenêtres ne sont pas partagées |
| `SetWindowCompositionAttribute` (`miroirs.c`) | Flou derrière un miroir translucide | Plus de flou |
| Propriété de fenêtre `NonRudeHWND` (`fenetres_windows.h`) | Ne pas déclencher « Ne pas déranger » | Notifications retenues pendant le partage |
| Interface `IApplicationResolver` (`liste_bouton_windows.c`, `pastilles_boutons.c`) | Identité du bouton d'une fenêtre dans la barre des tâches | Pastille et liste absentes pour certains programmes |
| Fichiers `Recent\CustomDestinations` (`liste_bouton_windows.c`) | Tâches de la liste d'un bouton | Tâches absentes de la liste |
| Thème `DarkMode_Explorer` (`panneau.c`) | Barre de défilement sombre | Barre claire |

S'y ajoutent des éléments internes de Windows reconnus par leur nom, que Microsoft ne garantit pas non plus : fenêtres
de la barre des tâches (`Shell_TrayWnd`, `Shell_SecondaryTrayWnd`), ses boutons (`Taskbar.TaskListButtonAutomationPeer`),
images de glisser (`SysDragImage`, `DragVisualWindow`), outil de capture (`SnippingTool.exe`). Le numéro d'un écran suit
une règle observée, pas documentée.

`IsWindowArranged` et `RtlGetVersion` sont documentées, mais cherchées au lancement.

## 5. Windows 10

**Le logiciel n'a jamais été lancé sous Windows 10.** Ce qui suit vient d'une étude du code, faite le 30/12/2026.

### 5.1 Ce qui a été vérifié

- **Compilation** en ne déclarant que les fonctions de Windows 10 version 2004 (19041) : aucune erreur. Les programmes
  n'appellent donc directement aucune fonction réservée à Windows 11, et devraient se lancer.
- **Ce que le compilateur ne voit pas** (attributs, interfaces demandées en marche) : relu dans le code. Une absence y est
  tolérée, sans arrêter le partage.
- **Pilote SudoVDA** : ses sources demandent au moins la version 1.4 du système d'écrans indirects de Windows et contrôlent la
  présence des fonctions récentes. Windows 10, de 2004 à 22H2, a la version 1.5 d'après Microsoft. Pas de HDR.
- **Paquet d'installation** : accepte Windows 10 à partir de la version 2004. Il prévient que le logiciel n'y a pas été essayé, et
  demande s'il faut continuer.
- **Mise à jour**, par un autre ordinateur ou par le site officiel : acceptée à partir de la même version, pour les paquets
  signés après la 0.11.0.
- **Page « Diagnostic »** : donne la version de Windows, et rappelle sous Windows 10 qu'elle n'a pas été essayée.

### 5.2 Différences attendues

| Élément | Demande | Conséquence sous Windows 10 |
|---|---|---|
| **Capture sans cadre** (`IsBorderRequired`) | 20348 | **Cadre jaune de Windows autour de chaque fenêtre partagée**, sur son ordinateur d'origine. Il est sur l'écran virtuel, donc visible surtout quand la fenêtre est à cheval. Son absence dans le miroir n'est pas vérifiée |
| Capture d'écran suivie sur les deux ordinateurs | Outil Capture d'écran de Windows 11 | L'outil de Windows 10 a un autre nom : pas suivi. La capture ordinaire reste possible |
| Pastilles des boutons (messages non lus) | Barre des tâches de Windows 11 | Absentes des miroirs dont la fenêtre vient de Windows 10 |
| Coins arrondis et liseré | 22000 | Miroirs à coins carrés. Dans l'autre sens, une fenêtre de Windows 10 paraît arrondie dans son miroir sous Windows 11 |
| Couleur de la barre de titre du tableau de bord | 22000 | Couleur ordinaire de Windows |
| Notifications urgentes | 22546 d'après Microsoft | Notifications sans doute ordinaires, donc retenues par l'assistant de concentration |
| Polices du tableau de bord | Windows 11 | Remplacées par celles de Windows 10, comme prévu dans le code |

### 5.3 Ce que seul un essai dirait

- Les contournements du § 3 sont réglés sur Windows 11, surtout ceux de la barre des tâches, du glisser-déposer et de
  l'Explorateur. Rien ne dit qu'ils conviennent à Windows 10, ni qu'il n'en faudrait pas d'autres.
- Le bon fonctionnement des éléments non documentés du § 4, à commencer par le réglage de l'échelle, dont dépend le partage des
  fenêtres.
- L'installation et la tenue du pilote.

### 5.4 Conclusion

Le logiciel est annoncé compatible avec **Windows 11** seulement. L'étude n'a trouvé aucun obstacle certain
sous Windows 10, mais son fonctionnement y reste hypothétique tant qu'aucun essai n'a été fait.

### 5.5 Sources

- [IsBorderRequired](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession.isborderrequired)
- [Attributs de fenêtre DWM](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute)
- [Notifications urgentes](https://learn.microsoft.com/en-us/windows/apps/develop/notifications/app-notifications/app-notifications-content).
  Une autre page de Microsoft donne la version 19041 : les deux se contredisent.
- [Versions du système d'écrans indirects](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/iddcx-versions)
