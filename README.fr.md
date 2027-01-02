# Fenêtres sans frontières

*Lire dans d'autres langues : [Anglais](README.md), [Français](README.fr.md).*

![Deux ordinateurs, un seul espace de travail : une fenêtre glisse de l'écran de l'un à l'écran de l'autre](principe_fr.gif)

## Historique

Tout d'abord, je tiens à présenter tous mes remerciements à Truong Do, qui involontairement est à l'origine de ce projet.  
Car tout a commencé avec... **Mouse Without Borders** (https://www.microsoft.com/en-us/download/details.aspx?id=35460).

Disposant de deux ordinateurs, un ordinateur de bureau et une tablette Surface, que j'utilise parfois ensemble, Mouse Without Borders m'avait libéré de la contrainte de changer de souris et de clavier pour passer d'un ordinateur à l'autre. Il restait cependant un problème : pour voir l'affichage de la Surface, j'étais obligé de me tourner sur le côté, et avec un ordinateur de bureau à trois écrans, le côté il est loin.  
Je me suis donc dit : puisqu'on sait partager la souris et le clavier, pourquoi pas les fenêtres ? Et voilà : Fenêtres sans frontières.

## Les fonctionnalités

Fenêtres sans frontières permet de partager entre deux ordinateurs :
- la souris
- le clavier
- le presse-papiers : texte, images et fichiers
- les fenêtres : elles peuvent être glissées de l'écran d'un ordinateur vers l'écran de l'autre ordinateur
- le glisser/déposer entre les ordinateurs

## Prérequis

Testé avec Windows 11, 64 bits.

## Installation

L'exécutable d'installation est téléchargeable ici : [installer_fenetres_sans_frontieres.exe](https://github.com/joelhecht/fenetres-sans-frontieres/releases/latest/download/installer_fenetres_sans_frontieres.exe).  
Téléchargez-le et lancez-le.  
Cet exécutable n'a pas une signature reconnue par Windows, un avertissement « Windows a protégé votre ordinateur » sera donc probablement affiché au lancement.  
Pour que l'installation continue, il faut aller sur « Informations complémentaires », puis cliquer sur « Exécuter quand même ».  
Le programme s'installant dans `Program Files`, Windows demandera ensuite une confirmation, en mentionnant « Editeur : inconnu ».

Les étapes d'installation sont :
- la copie du programme dans Program Files
- l'installation du pilote vidéo, s'il n'est pas déjà présent. Ça nécessite les droits d'Administrateur.
- le démarrage du service
- le lancement de l'icône dans la zone de notification

## Paramétrage

Il se fait soit depuis l'icône de la zone de notification, soit, pour les utilisateurs avancés, par l'exécutable en ligne de commande.  
La disposition relative des écrans se choisit dans la page Disposition du tableau de bord ou depuis les paramètres de Windows.  

### Autorisation de partage

Avant de pouvoir partager quoi que ce soit, les deux ordinateurs doivent se reconnaître et s'autoriser l'un l'autre.  
Cette opération est automatiquement lancée dès l'instant où deux ordinateurs se connectent ensemble et qu'aucune autorisation de partage n'a encore été donnée.  
L'autorisation consiste à visualiser un nombre sur l'écran principal de chaque ordinateur et à valider qu'il s'agit du même.

Les autorisations sont mémorisées et ne sont à faire qu'une seule fois entre deux mêmes ordinateurs.
À tout instant il est possible de retirer une autorisation, dans ce cas elle sera bien entendu à refaire si les deux ordinateurs veulent à nouveau partager.

### Traductions

Le logiciel est traduit en plusieurs langues.  
S'il s'agit d'une traduction non relue, c'est précisé en tête du fichier de la langue, qui peut être récupéré depuis la page Options du tableau de bord.  

## Aspects techniques

### Développement

Le projet est codé en C, en français.
Il a été développé avec une assistance IA.

### Communication entre les ordinateurs

Seul le réseau local est utilisé ; aucune connexion Internet n'est nécessaire, excepté pour la mise à jour via le site officiel.  
Les ordinateurs sur lesquels le logiciel est installé utilisent le réseau de quatre manières :
- ils s'annoncent en UDP sur le port 47811 une fois par seconde. Cette annonce précise sur quel port l'ordinateur pourra communiquer : c'est un port libre choisi entre 47811 et 47831, ou si aucun n'est libre, un port donné par le système d'exploitation.
- ils écoutent les annonces des autres ordinateurs pour proposer à l'utilisateur de s'y connecter
- ils essaient de se connecter à un ordinateur présent, déjà mémorisé et autorisé
- ils acceptent les demandes de connexion reçues sur le port de communication annoncé

Les connexions acceptées sont systématiquement chiffrées.
Une poignée de main est faite afin de créer la clé de session qui sert au chiffrement : engagement préalable du répondeur, échange des clés publiques, trois Diffie-Hellman croisés entre clés d'identité et clés jetables, confirmations croisées.

Le partage nécessite ensuite une autorisation explicite de l'utilisateur.  
En l'absence d'autorisation préalablement mémorisée, une phase d'appairage démarre automatiquement.
Les deux ordinateurs affichent alors un même code à 6 chiffres, tiré de l'ensemble de la poignée de main.
L'utilisateur doit confirmer sur chacun des postes que le code est identique pour pouvoir continuer.  
Cette acceptation a valeur d'autorisation : les clés d'identité sont mémorisées et les ordinateurs se savent autorisés à partager ; l'appairage ne sera plus nécessaire lors des prochaines connexions.  

Dès l'instant où une connexion est acceptée, les annonces UDP cessent et les autres connexions ne sont plus acceptées. Les deux ne se réactivent que lorsque la connexion est fermée.  
Après une interruption réseau accidentelle, la connexion est retentée avec l'ordinateur perdu, sur ses différentes adresses IP, jusqu'à son retour. Pendant ce temps, les autres demandes de connexion sont refusées. Au bout de 30 secondes, les fenêtres restées sur les écrans virtuels sont ramenées sur l'écran principal.

### Le partage

La souris, le clavier et les fenêtres sont partagés entre les ordinateurs, avec glisser-déposer.

Chaque ordinateur crée un ou plusieurs écrans virtuels qui représentent le ou les écrans réels de l'autre ordinateur.
La souris et les fenêtres peuvent donc s'y déplacer sans contraintes particulières.  
Sur chaque écran réel des fenêtres miroir sont créées, qui représentent les fenêtres réelles de l'autre ordinateur quand elles sont sur ses écrans virtuels.  

Les évènements souris et clavier sont capturés pour être transmis à l'autre ordinateur lorsqu'ils ciblent une fenêtre miroir, de manière à rejouer les actions de l'utilisateur dans le bon contexte.

![Une fenêtre de B glisse sur un écran virtuel : A en montre l'image dans un miroir, et renvoie les clics à B](principe_fr.gif)

Remarque : les évènements clavier sont rejoués avec la place des touches correspondant à la disposition du clavier, pas le caractère tapé. Si les deux ordinateurs ont des configurations clavier différentes les caractères ne seront pas forcément ceux attendus : la touche "A" d'un clavier français envoyée vers la fenêtre miroir d'un ordinateur réglé en clavier anglais affichera un "q".

### Compiler le projet à partir des sources

#### Outils nécessaires

Pour la compilation :
- Visual Studio, avec « Développement Desktop en C++ ».
- CMake 3.20 ou plus récent.

Pour le paquet d'installation :
- PowerShell 7.
- Inno Setup 7. Il doit être dans `C:\Program Files\Inno Setup 7`.

#### Compilation

Après avoir récupéré les sources depuis GitHub, placez-vous dans le répertoire les contenant et lancez les commandes suivantes :

```
cmake -S . -B construction
cmake --build construction --config Release --target partage icone_partage
```

Les programmes générés sont dans `construction\Release`.

#### Tests

Les tests utilisent le projet compilé en mode Debug ; ils se lancent avec les commandes suivantes :

```
cmake --build construction --config Debug
ctest --test-dir construction -C Debug -j 6
```

Ils durent quelques minutes, sur un seul ordinateur.

#### Créer le paquet d'installation

```
pwsh -File outils\paquet\construire.ps1
```
Le paquet généré est : `construction\paquet\installer_fenetres_sans_frontieres.exe`.

## Composants tiers

L'installeur et le désinstalleur sont créés avec **Inno Setup**, sans modification, et contiennent son programme d'exécution :

* **Outil :** Inno Setup — **Version 7.1.1**
  * **Auteurs :** Jordan Russell, Martijn Laan
  * **Site officiel :** [https://jrsoftware.org](https://jrsoftware.org)
  * **Licence :** *Inno Setup License*, qui autorise tout usage, y compris commercial, et la redistribution.

L'installeur installe le pilote d'affichage virtuel **SudoVDA**, écrit par SudoMaker.
Le pilote est le binaire de l'auteur, sans modification.

* **Pilote :** SudoVDA (Virtual Display Driver) — **Version 1.10.9.289**
  * **Auteur :** [SudoMaker](https://github.com/SudoMaker)
  * **Dépôt officiel :** [https://github.com/SudoMaker/SudoVDA](https://github.com/SudoMaker/SudoVDA)
  * **Compatibilité :** Windows 10 et Windows 11 (le mode HDR nécessite Windows 11 24H2 ou supérieur).
  * **Licence :** Distribué sous licence **MIT / CC0 (Domaine Public)** par SudoMaker (basé sur le *Microsoft Indirect Display Driver Sample* sous licence MIT).
  * **Sources :** copie de sauvegarde publique, [https://github.com/joelhecht/SudoVDA](https://github.com/joelhecht/SudoVDA).
  * **Signature :** la DLL garde celle de son auteur, dont le certificat n'est reconnu par aucune autorité. Plutôt que de
    demander à l'utilisateur de l'approuver, le catalogue `sudovda.cat`, qui contient les empreintes des fichiers du pilote,
    porte un certificat propre à ce projet, « Signature locale du pilote SudoVDA ».
    L'installation l'approuve quelques secondes, le temps d'installer le pilote, puis le retire de Windows.
    Cette signature n'indique pas que le pilote est l'œuvre de ce projet.

Il embarque aussi, sans modification, l'utilitaire **nefcon** (`nefconc.exe`), qui installe et désinstalle le pilote :

* **Utilitaire :** nefcon (Nefarius' Device Console Utility) — **Version 1.12.0**
  * **Auteur :** Nefarius Software Solutions e.U.
  * **Dépôt officiel :** [https://github.com/nefarius/nefcon](https://github.com/nefarius/nefcon)
  * **Licence :** Distribué sous licence **MIT**.

Les programmes du projet intègrent enfin, compilées depuis leurs sources (répertoire `externe/`), deux bibliothèques :

* **LZ4** — **Version 1.10.0** — compression des images transmises.
  * **Auteur :** Yann Collet
  * **Dépôt officiel :** [https://github.com/lz4/lz4](https://github.com/lz4/lz4)
  * **Licence :** **BSD 2 clauses**.
* **Monocypher** — **Version 4.0.3** — chiffrement et authentification des échanges entre postes.
  * **Auteurs :** Loup Vaillant, Michael Savage, Fabio Scotoni
  * **Site officiel :** [https://monocypher.org](https://monocypher.org)
  * **Licence :** au choix **BSD 2 clauses** ou **CC0 (domaine public)**.

Consultez le fichier [THIRD-PARTY-NOTICES.txt](./THIRD-PARTY-NOTICES.txt) pour les mentions légales complètes.

## Remerciements

Encore une fois merci à **Truong Do** pour « Mouse Without Borders », qui m'a à la fois aidé et fortement inspiré.  
Merci à tous les contributeurs de logiciel libre ; en particulier à ceux dont le travail a permis de faire avancer ce projet, ils sont cités dans [Composants tiers](#composants-tiers).  

Un remerciement spécial à **Gribby**, pour le dessin original représentant l'icône de "Fenêtres sans frontières".

## Licence

Ce projet est distribué sous la licence MIT. Consultez le fichier [LICENSE](LICENSE) pour plus d'informations.

Ce projet n'est ni affilié à Microsoft, ni approuvé par Microsoft.
