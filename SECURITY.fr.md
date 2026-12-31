# Sécurité

*Lire dans d'autres langues : [Anglais](SECURITY.md), [Français](SECURITY.fr.md).*

Ce logiciel transmet des images de fenêtres, des frappes au clavier et des fichiers d'un ordinateur à un autre, et il fonctionne avec des droits d'administrateur.
Cette page dit ce qui vous protège, ce qui a été essayé, et ce qu'il faut savoir avant de l'installer.

## Ce qui vous protège

### Entre les ordinateurs

* **Rien ne passe par Internet pour le partage** : les ordinateurs se parlent directement, sur le réseau local. Il n'y a ni serveur ni compte à créer.
* **Aucun ordinateur n'entre sans votre accord** : à la première connexion, les deux écrans affichent un code à 6 chiffres. La liaison ne se fait que si l'accord est donné des deux côtés. Sans réponse au bout de deux minutes, c'est non.
* **Un ordinateur autorisé est reconnu à sa clé, pas à son nom** : un appareil qui prend le nom d'un de vos ordinateurs n'est pas accepté à sa place.
* **Tout ce qui suit la connexion est chiffré** : images, clavier, souris, presse-papiers et fichiers. Les clés sont neuves à chaque connexion. Un message modifié, répété ou ajouté par un tiers est refusé, et la liaison est coupée.
* **Vous pouvez revenir sur votre accord** : la page « Ordinateurs » permet de mettre en pause ou d'oublier un ordinateur autorisé.

### Sur votre ordinateur

* La clé qui identifie votre ordinateur est chiffrée par Windows, dans un dossier réservé au système et aux administrateurs. Si d'autres comptes peuvent modifier ce dossier, le partage refuse de s'en servir.
* La règle ajoutée au pare-feu ne concerne que ce programme, et n'accepte que les appareils du réseau local.
* Les fichiers reçus d'un autre ordinateur sont rangés dans un dossier à part, et les noms qui permettraient d'en sortir sont refusés.

### Les mises à jour

Une nouvelle version peut venir d'un autre ordinateur, ou du site officiel, sur GitHub. Elle n'est installée que si :

* les deux ordinateurs se sont déjà autorisés, quand elle vient d'un autre ordinateur ;
* elle porte la signature du projet, vérifiée une première fois à la réception et une seconde juste avant l'installation ;
* elle est plus récente que la version en place ;
* vous l'acceptez. Seule une version venue d'un autre ordinateur peut s'installer sans vous le demander, si vous avez activé « L'installer automatiquement » dans la page « Mises à jour ». Cette option est désactivée au départ.

Le logiciel ne contacte le site officiel que si vous cliquez sur « Rechercher », ou chaque semaine si vous avez activé « Rechercher automatiquement chaque semaine ». Cette option est désactivée au départ. Le logiciel n'envoie rien sur vous ni sur votre ordinateur ; comme tout site, GitHub voit votre adresse Internet.

## Ce qui a été essayé

* Un faux ordinateur qui prend le nom d'un ordinateur autorisé, ou qui annonce sa clé sans la posséder : refusé.
* Des messages modifiés, répétés ou envoyés dans le désordre : refusés.
* Des mises à jour modifiées, mal signées ou plus anciennes : refusées. Chaque protection a aussi été retirée à son tour, pour vérifier que les essais s'en aperçoivent.

## Ce qu'il faut savoir

* **N'autorisez que des ordinateurs en qui vous avez toute confiance.** Un ordinateur autorisé peut se servir du vôtre comme s'il était devant : clavier, souris, fichiers, programmes lancés en administrateur, et même la saisie du mot de passe sur l'écran de verrouillage. Si l'un des deux est piraté, l'autre est en danger aussi.
* **Aucun spécialiste de la sécurité n'a contrôlé ce logiciel.** Les calculs de chiffrement viennent d'une bibliothèque reconnue, [Monocypher](https://monocypher.org), mais la façon dont les ordinateurs se reconnaissent est propre au projet.
* **Votre ordinateur est visible sur le réseau local.** Les autres appareils du réseau peuvent lire son nom, savoir qu'il utilise ce logiciel et à quel ordinateur il est relié. Ce que vous partagez, lui, est toujours chiffré.
* **Sur un réseau public**, comme celui d'un hôtel ou d'un café, le logiciel reste joignable par les appareils voisins. Ils ne peuvent pas entrer sans votre accord, mais ils peuvent faire apparaître une demande ou gêner la connexion. Refusez toute demande que vous n'attendez pas.
* **Le presse-papiers est partagé.** Ce que vous copiez est annoncé à l'autre ordinateur, et lui est envoyé dès qu'un programme le demande là-bas, en général au moment de coller. Les copies marquées confidentielles, comme le font des gestionnaires de mots de passe, gardent cette marque sur l'autre ordinateur : elles s'y collent, mais l'historique de Windows ne les retient pas.
* **Le journal technique contient des informations personnelles** : des titres de fenêtres, des noms de programmes et de fichiers, mais ni le texte que vous tapez, ni le contenu du presse-papiers. Il est gardé 30 jours sur votre ordinateur, n'est lisible que par un administrateur et n'est envoyé à personne. Relisez-le avant de le transmettre à quelqu'un.
* **Pendant l'installation, un certificat est approuvé quelques secondes** : Windows l'exige pour installer le pilote d'écran virtuel. Il est retiré aussitôt après.

## Signaler une faille

Merci de **ne pas la décrire dans un ticket public** : tout le monde la verrait avant qu'elle soit corrigée.

Sur la page GitHub du projet, ouvrez l'onglet **Security**, puis **Report a vulnerability** : votre message ne sera visible que de l'auteur du projet.
Indiquez la version utilisée, ce que vous avez fait et ce que vous avez constaté.

Le projet est tenu par une seule personne, sur son temps libre : aucun délai de réponse n'est garanti. Les corrections ne sont faites que dans la dernière version.
