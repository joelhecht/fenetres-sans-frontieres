# Fenêtres sans frontières — architecture

Deux ordinateurs sous Windows partagent leur souris, leur clavier, leur presse-papiers et leurs fenêtres, avec
glisser-déposer. Une fenêtre glissée d'un ordinateur vers l'autre continue de tourner sur son ordinateur d'origine :
l'autre ne fait qu'en afficher l'image, dans une fenêtre « miroir », et lui renvoie la souris et le clavier.

Le même programme, `partage.exe`, tourne sur les deux ordinateurs. Il n'y a ni client ni serveur : chaque ordinateur est
à la fois **propriétaire** de ses fenêtres et **afficheur** de celles de l'autre.

Ce document emploie les mots que le logiciel montre à l'utilisateur (`i18n/fr.txt`). Le code en a parfois d'autres :

| Dans ce document | Dans le code |
|---|---|
| ordinateur | `poste` |
| connexion | `liaison` |
| autorisation de partage, ordinateur autorisé | `appairage`, `postes_appaires` |
| tableau de bord, page Ordinateurs | `panneau`, `PAGE_POSTES` |
| mettre en pause | `suspendre`, `suspension` |

Les diagrammes sont en Mermaid (rendus par GitHub, GitLab, ou VS Code avec une extension Mermaid).

---

## 1. Principe : les écrans virtuels

Chaque ordinateur crée des **écrans virtuels** (pilote SudoVDA) qui reproduisent les écrans de l'autre : résolution,
échelle, position. Ses écrans réels et virtuels forment une seule zone de travail, où la souris et les fenêtres se
déplacent librement, et cette zone est disposée de la même façon sur les deux ordinateurs.

![Une fenêtre de B glisse sur un écran virtuel : A en montre l'image dans un miroir, et renvoie les clics à B](principe_fr.gif)

Ici, B est placé à droite de A :

- Une fenêtre de A glissée au-delà du bord droit de A arrive sur l'écran virtuel de A. Personne ne la voit
  physiquement, mais A la **capture** (Windows.Graphics.Capture) et envoie son image à B.
- B affiche cette image dans un **miroir**, une vraie fenêtre de B posée au même endroit sur son écran réel.
- Un clic de l'utilisateur de B sur le miroir part vers A, qui le **rejoue** (`SendInput`) sur la vraie fenêtre.
- La souris qui franchit le bord de l'écran passe à l'autre ordinateur ; le clavier la suit.

L'autre ordinateur peut être à gauche, à droite, au-dessus, en dessous, ou placé librement (`reglages.h`). Sa place se
règle dans la page « Disposition » du tableau de bord, ou en déplaçant les écrans virtuels dans les paramètres de
Windows ; elle change sans couper la connexion, et elle est retenue pour chaque ordinateur (`place_poste=`).

Fichiers : `ecrans_virtuels.c` (pilote), `zone_de_travail.c` (barre des tâches et zone de travail des écrans virtuels),
`capture_fenetre.c` et `montrer_fenetres.c` (côté propriétaire), `miroirs.c` et `afficher_fenetres.c` (côté afficheur),
`entrees.c` et `rejeu_distant.c` (souris et clavier).

---

## 2. Organisation des sources

| Dossier | Rôle |
|---|---|
| `programme/` | Point d'entrée `partage.c` (options), `service.c` (service système, installation), `icone_partage.c` (icône de la zone de notification, § 5.6) et `panneau.c` (tableau de bord), `paquet_echange.c` (paquet de mise à jour, qui remplace les programmes par `mise_en_place.c`) |
| `source/windows/` | Tout ce qui dépend de Windows : réseau, capture, miroirs, entrées, presse-papiers, glisser-déposer, fichiers à la demande, écrans virtuels, clés |
| `source/commun/` | Code portable, sans type Windows : protocole, chiffrement, géométrie, tuiles, en-tête des paquets vidéo, presse-papiers, réglages |
| `i18n/` | Textes montrés à l'utilisateur : un fichier par langue (24), mis dans les programmes à la construction. Mode d'emploi pour les traducteurs : `i18n/LISEZMOI.md` |
| `externe/` | LZ4 (compression des tuiles), Monocypher (cryptographie), en-têtes des pilotes d'écran |
| `pilotes/sudovda/` | Pilote d'écrans virtuels signé localement, et ses scripts d'installation |
| `tests/` | Tests unitaires (`ctest`) |
| `outils/` | Signature des paquets, dessin de l'icône et du principe |
| `outils/paquet/` | Paquet d'installation (Inno Setup) et sa construction |

Les essais entre deux ordinateurs et les sondes, petits programmes jetables qui ont servi à vérifier un comportement de
Windows, ne sont pas publiés : ils dépendent des ordinateurs de l'auteur. Des commentaires du code nomment la sonde
(`sonde_…`) d'où vient un constat.

Le cœur portable (`source/commun`) est séparé de la couche Windows pour garder ouverte une version Linux (X11).

---

## 3. Les fils d'exécution du partage

Sur chaque ordinateur, le partage est un processus principal ; son état est la variable globale `poste` (`poste.h`). Il
fait vivre une trentaine de fils, dont une dizaine portent l'essentiel. Le principe directeur : **aucun fil qui reçoit
des événements du système ne doit attendre le réseau**, et **un seul fil lit la connexion**.

### 3.1 Vue d'ensemble

Seuls les fils essentiels sont dessinés ; les autres sont au § 3.2.

```mermaid
flowchart TB
    subgraph proc["partage.exe — un ordinateur"]
        P["<b>Fil principal</b><br/>poste.c : patienter(), procedure_pilotage<br/>afficher_fenetres.c, miroirs.c, curseur_affiche.c"]
        R["<b>Fil de réception</b><br/>poste.c : recevoir()<br/>rejeu_distant.c, entrees.c (rejeu)"]
        CR["<b>Fil des contenus reçus</b><br/>afficher_fenetres.c : faire_les_contenus()"]
        I["<b>Fil d'interception</b> (priorité haute)<br/>entrees.c : boucle_interception()<br/>crochets WH_MOUSE_LL, WH_KEYBOARD_LL"]
        EE["<b>Fil d'envoi des entrées</b><br/>poste.c : envoyer_entrees()"]
        EC["<b>Fil d'envoi des contenus</b><br/>montrer_fenetres.c : envoyer_contenus()<br/>capture_fenetre.c, tuiles.c, video_windows.c"]
        PP["<b>Fil du presse-papiers</b><br/>presse_papiers_windows.c : faire_vivre_presse_papiers()"]
        GL["<b>Fil du glisser-déposer</b><br/>glisser_windows.c : faire_vivre_glisser()<br/>avec les processus des cibles (§ 3.3)"]
        PR["<b>Fil de présence</b><br/>reseau.c : envoyer_presence()"]
        EV["<b>Fil de création des écrans virtuels</b><br/>poste.c : creer_ecrans_virtuels() — éphémère"]
        SV["<b>Fil du signal de vie du pilote</b><br/>ecrans_virtuels.c : boucle_signal_de_vie()"]
        SU["<b>Fil de surveillance</b><br/>poste.c : surveiller_fils()"]
        AR["<b>Fil d'attente de l'arrêt</b><br/>poste.c : attendre_demande_arret()"]
    end
    L[("Connexion TCP chiffrée<br/>reseau.c — port 47811, réglable")]
    D[["Pilote SudoVDA"]]

    I -- "PostThreadMessage<br/>(souris, touche, passage, verrouillages)" --> EE
    EE -- "envoyer_message" --> L
    EC -- "images, état des fenêtres" --> L
    PP -- "annonces, contenus" --> L
    PR -- "MESSAGE_PRESENCE" --> L
    L -- "recevoir_message" --> R
    R -- "PostMessage MESSAGE_RECU<br/>(images rangées sous verrou)" --> P
    R -- "paquets vidéo" --> CR
    CR -- "MESSAGE_RECU" --> P
    R -- "PostMessage<br/>(messages du presse-papiers)" --> PP
    R -- "messages du glisser" --> GL
    EV -- "virtuels_prets = 1" --> EC
    EV --> D
    SV -- "IOCTL_DRIVER_PING" --> D
    AR -- "WM_QUIT" --> P
    SU -. "lit les battements<br/>noter_etape()" .-> P
    SU -.-> R
    SU -.-> EC
```

### 3.2 Rôle de chaque fil

**Les fils essentiels**

| Fil | Fonction, fichier | Créé par | Rôle |
|---|---|---|---|
| **Principal** | `wmain` (`partage.c`), puis `patienter` et `procedure_pilotage` (`poste.c`) | — | Établit la connexion (`ouvrir_poste`), démarre tout (`demarrer_poste`), puis traite ses messages : applique aux **miroirs** les images rangées par la réception (`appliquer_messages_recus`, `afficher_fenetres.c`), met un miroir devant, active une fenêtre d'origine. Minuteur de 15 ms : position du curseur envoyée à l'autre, cibles de dépôt alignées sur les miroirs, pose des fenêtres « capteurs » sur les écrans virtuels. Minuteur de 500 ms : cibles de dépôt et écrans virtuels surveillés. Possède les fenêtres miroirs : elles doivent être créées et traitées par lui. |
| **Réception** | `recevoir` (`poste.c`) | `demarrer_poste` | Seul lecteur de la connexion. Aiguille chaque message : images et état des fenêtres (rangés, puis signalés au fil principal ; paquets vidéo confiés au fil des contenus reçus), souris et clavier de l'autre (**rejoués ici** par `SendInput`), commandes de fenêtre, presse-papiers et glisser-déposer (transmis à leur fil), au revoir. Quand la connexion tombe, c'est lui qui la **reprend** (`reprendre_apres_coupure`, § 3.5). |
| **Contenus reçus** | `faire_les_contenus` (`afficher_fenetres.c`) | `demarrer_afficher_fenetres` | Décode les paquets vidéo, dans l'ordre d'une file de 64 travaux ; les tuiles y passent aussi tant qu'un travail y attend. Prévient le fil principal après chaque image. Fil à part pour que la réception reste libre pour la souris et le clavier. |
| **Interception** | `boucle_interception` (`entrees.c`) | `demarrer_interception`, priorité `THREAD_PRIORITY_HIGHEST` | Porte les crochets bas niveau souris et clavier. Windows attend la réponse d'un crochet avant de livrer l'événement : ce fil doit répondre vite, il ne fait donc jamais d'envoi lui-même. Il décide si l'événement reste ici ou part chez l'autre (souris sur un écran virtuel ou sur un miroir), puis le remet au fil d'envoi des entrées. Suit aussi la fenêtre active (`SetWinEventHook`). |
| **Envoi des entrées** | `envoyer_entrees` (`poste.c`) | `demarrer_renvoi_entrees` | Reçoit les événements de l'interception par sa file de messages, les envoie dans l'ordre. Regroupe les déplacements de souris (au plus un toutes les 8 ms, le plus récent) pour que l'autre ordinateur suive une fenêtre glissée sans à-coups. |
| **Envoi des contenus** | `envoyer_contenus` (`montrer_fenetres.c`) | `demarrer_montrer_fenetres` | Attend que les écrans virtuels soient prêts, puis boucle : inventaire des fenêtres posées sur les écrans virtuels, capture de chacune, découpage en tuiles, envoi des seules tuiles changées (compressées en LZ4), ou, en mode vidéo, d'un paquet H.264 par image (`video_windows.c`, un encodeur par fenêtre ; fenêtres transparentes en tuiles ; en mode automatique, `bascule_video.c` choisit par fenêtre selon la part de l'image qui change, et l'image redevient nette en tuiles quand la fenêtre est immobile), puis état des fenêtres (positions, empilement). Après une reprise, renvoie tout (`remettre_envoi_a_niveau`). |
| **Presse-papiers** | `faire_vivre_presse_papiers` (`presse_papiers_windows.c`) | `demarrer_presse_papiers` | Fenêtre cachée abonnée aux changements du presse-papiers, OLE initialisé. Annonce les formats copiés ici ; propose en rendu différé ce que l'autre a copié, et va chercher le contenu au moment du collage. Fil à part car un collage peut attendre la réponse de l'autre ordinateur sans figer le reste. |
| **Glisser-déposer** | `faire_vivre_glisser` (`glisser_windows.c`) | `demarrer_glisser` | Reproduit ici un glisser commencé sur l'autre ordinateur, par un « glisser miroir » de fichiers fournis par lui, et transmet les glissers d'ici. Lance les processus des cibles de dépôt (§ 3.3). |
| **Présence** | `envoyer_presence` (`reseau.c`) | `entretenir_presence` | Envoie un message de présence si rien n'est parti depuis une seconde. L'autre ordinateur tient la connexion pour coupée après 5 s de silence. Fil à part pour que la présence continue même si le fil principal est occupé. |
| **Création des écrans virtuels** | `creer_ecrans_virtuels` (`poste.c`) | `demarrer_poste`, puis `surveiller_ecrans_virtuels` (fil principal) s'il faut les recréer | Éphémère (quelques secondes) : ajoute les écrans virtuels, applique et vérifie la disposition, puis lève `poste.virtuels_prets`. Fil à part pour ne bloquer ni la réception ni la surveillance. Deux autres fils éphémères du même genre : `remettre_en_place` (écrans déplacés, ou nouvelle place de l'autre ordinateur) et `retirer_ecrans_coupure` (coupure qui dure). |
| **Signal de vie du pilote** | `boucle_signal_de_vie` (`ecrans_virtuels.c`) | `demarrer_ecrans_virtuels` | Envoie un signal au pilote SudoVDA quatre fois par délai de garde. Si le processus meurt, le pilote retire seul les écrans virtuels. |
| **Surveillance** | `surveiller_fils` (`poste.c`) | `demarrer_surveillance` | Toutes les 500 ms, lit les battements des fils principal, de réception et d'envoi des contenus (`noter_etape` / `noter_attente`). Un fil resté plus de 5 s sur la même étape est signalé, et une image mémoire (`blocage_*.dmp`) est écrite dans le dossier des journaux pour le partage du service, à côté du programme sinon. |
| **Attente de l'arrêt** | `attendre_demande_arret` (`poste.c`) | `ouvrir_poste` | Attend l'événement d'arrêt (§ 5.1) et poste `WM_QUIT` au fil principal. Ctrl+C fait de même par `gestion_console`. À côté, `attendre_mode_essai` attend la mise en pause, pour le partage du service. |

**Recherche de l'autre ordinateur et échanges avec l'icône**

| Fil | Fonction, fichier | Rôle |
|---|---|---|
| Découverte | `faire_vivre` (`decouverte.c`) | Tant que cet ordinateur cherche l'autre, s'annonce en UDP chaque seconde. Répond toujours à « qui est là ? », même pendant une connexion ou une pause. |
| Recherche d'un nom | `chercher_adresses` (`noms_reseau.c`) | Éphémère, un seul à la fois par nom : Windows met près de 3 s à déclarer un nom introuvable. La tentative attend sa réponse 0,3 s au plus ; trouvée plus tard, l'adresse sert à la suivante. |
| État pour l'icône | `servir_etat` (`etat_liaison.c`) | Tube nommé propre à la session : l'icône y lit l'état de la connexion, et y écrit les réponses de l'utilisateur |
| Diagnostic | `servir_diagnostic` (`diagnostic.c`) | Second tube : fait, à la demande de l'icône, les vérifications qu'elle ne peut pas faire sans droits d'administrateur |
| Mise à jour | `echanger_en_session` (`mise_a_jour_en_session.c`) | Échange du paquet pendant le partage, quand les deux ordinateurs ont le même protocole mais pas la même version |
| Site officiel | `suivre_le_site` (`site_officiel.c`) | Recherche d'une nouvelle version sur Internet et téléchargement, pour que rien d'autre n'attende |

**Souris, clavier et écrans virtuels**

| Fil | Fonction, fichier | Rôle |
|---|---|---|
| Zones des miroirs | `relever_zones` (`afficher_fenetres.c`) | Relève toutes les 8 ms la partie visible des miroirs, pour que l'autre ordinateur sache où un clic tombe sur l'un d'eux |
| Déplacements retenus | `relancer_deplacements_retenus` (`entrees.c`) | Créé au premier besoin : rejoue le déplacement le plus récent dès que la fenêtre a absorbé le précédent |
| File des saisies | `espacer_saisies` (`entrees.c`) | Créé au premier texte sans touche : rejoue le texte de l'autre ordinateur une unité toutes les 20 ms, et les touches reçues entre-temps à leur tour |
| Saisie invisible | `faire_vivre_saisie` (`saisie_invisible.c`) | Porte un champ de saisie invisible, rendu actif quand le clavier tactile est affiché et que la souris et le clavier d'ici visent l'autre ordinateur : les émojis, que les crochets ne voient pas, y arrivent et partent vers l'autre |
| Barres des tâches | `tenir_barres` (`zone_de_travail.c`) | Accorde la zone de travail de chaque écran virtuel à celle de l'écran qu'il reproduit : une fenêtre agrandie y prend la même place |
| Activation, ouverture | `activer_en_fond`, `ouvrir_en_fond` (`rejeu_distant.c`) | Éphémères : activent une fenêtre, ou ouvrent un élément choisi dans la liste de son bouton. Windows peut faire attendre : pas dans le fil de réception. |

**Fichiers, glisser-déposer, barre des tâches et captures d'écran**

| Fil | Fonction, fichier | Rôle |
|---|---|---|
| Dossier des fichiers posés | `surveiller_dossier` (`fichiers_demande.c`) | Renvoie à l'autre ordinateur ce qui est modifié, créé, renommé ou effacé ici dans ses fichiers |
| Originaux | `suivre` (`suivi_originaux.c`) | Regarde chaque seconde les fichiers d'ici que l'autre a lus ou modifiés, et le prévient d'un changement |
| Corbeille | `jeter` (`corbeille.c`) | Éphémère : met à la corbeille un original effacé depuis l'autre ordinateur |
| Écoute des cibles | `ecouter_cibles` (`glisser_windows.c`) | Un par processus des cibles : lit ce qu'il rapporte |
| Image du glisser | `faire_vivre`, `faire_vivre_rangee` (`image_glisser_montree.c`) | Envoient l'image d'un glisser mené sur un écran virtuel, et montrent celle qui vient de l'autre |
| Pastilles | `suivre_pastilles` (`pastilles_boutons.c`) | Cherche chaque seconde les pastilles (« message non lu ») des boutons, pour les reporter sur ceux des miroirs |
| Listes des boutons | `suivre_listes` (`suivi_listes.c`), `inscrire_les_listes` (`inscription_listes.c`) | Relève la liste du clic droit sur le bouton des fenêtres montrées à l'autre ; donne à l'Explorateur celle des miroirs |
| Outil de capture | `suivre_l_outil`, `copier_video` (`capture_outil.c`) | Ouvre l'outil de capture de Windows sur les deux ordinateurs à la fois, et rapporte l'image ou la vidéo là où il a été lancé |

Un dernier fil, `attendre_trou_noir` (`poste.c`), ne sert qu'aux essais : il simule une coupure du réseau
(`trou_noir_ms`).

### 3.3 Les processus des cibles de dépôt

Une cible de dépôt presque transparente est posée devant chaque miroir et devant chaque écran virtuel : elle voit un
glisser arriver, et le partage le transmet. Windows ne laisse pas un programme ordinaire, comme l'Explorateur, déposer
dans un programme élevé ; ces cibles vivent donc dans deux autres processus (`cibles_depot.c`), reliés au partage par
des tubes :

- `partage --cibles`, au niveau ordinaire ;
- `partage --cibles-elevees`, au niveau du partage, pour les seuls miroirs de fenêtres élevées.

Ils s'arrêtent quand le partage ferme leur tube ; le fil principal les relance s'ils meurent (`surveiller_cibles`).

Les fichiers copiés ou glissés depuis l'autre ordinateur apparaissent dans `%USERPROFILE%\partage\<ordinateur>`, sans que
leur contenu soit copié d'avance : il ne vient qu'à la lecture (fichiers « cloud » de Windows, `fichiers_demande.h`).
À la fin de la session, tout y est effacé, sauf les fichiers modifiés que l'autre n'a pas reçus, ajoutés ou encore
ouverts.

### 3.4 Ce que les fils partagent

- **La connexion** (`reseau.c`) : plusieurs fils envoient (entrées, contenus, presse-papiers, présence, réception pour
  les mesures) ; `verrou_envoi` (SRWLOCK) sérialise le chiffrement et l'écriture d'un message complet. Un seul fil lit.
  Un message de plus de 64 Ko part en morceaux (`morceaux.c`), un seul à la fois (`verrou_grands`) : la souris et le
  clavier passent entre deux morceaux. La file d'envoi de Windows est bornée à 256 Ko pour la même raison.
- **Les images reçues** (`afficher_fenetres.c`) : la réception les range sous `verrou_recu`, puis poste une seule
  notification `MESSAGE_RECU` tant que la précédente n'est pas traitée ; le fil principal applique le tout d'un coup.
- **La place des écrans** (`positions()`, `poste.h`) : un bloc publié ne change plus, une nouvelle disposition en publie
  un autre. Une fonction qui en lit plusieurs valeurs prend le bloc une seule fois.
- **Les drapeaux** (`virtuels_prets`, `fin_de_session`, `au_revoir_recu`, `arret_capture`…) sont lus et écrits par
  `Interlocked*`.

### 3.5 Démarrage, coupure et arrêt

```mermaid
sequenceDiagram
    participant M as Fil principal
    participant L as Connexion
    participant X as Autres fils
    M->>M: ouvrir_poste()
    Note over M: identité et ordinateurs autorisés (cles_postes.c)
    M->>L: connexion (tente, puis écoute au hasard, jusqu'à se trouver)
    M->>L: poignée de main, chiffrement (chiffrement.c)
    M->>L: reconnaissance : ordinateur autorisé ? sinon code à comparer
    M->>L: bonjour + place réglée + description des écrans
    Note over M: disposition commune, d'après la place réglée le plus récemment
    M->>X: demarrer_poste() : surveillance, miroirs, présence,<br/>presse-papiers, glisser-déposer, réception,<br/>écrans virtuels, envoi des contenus,<br/>interception + envoi des entrées, captures, saisie invisible
    M->>M: patienter(INFINITE) — boucle de messages
    Note over M: WM_QUIT : Ctrl+C, événement d'arrêt,<br/>ou fin de la connexion (fil de réception)
    M->>X: arreter_poste() : crochets retirés, glisser abandonné,<br/>presse-papiers rendu, MESSAGE_AU_REVOIR, fils attendus
    M->>M: fenêtres ramenées des écrans virtuels,<br/>écrans virtuels retirés, bilan
```

**Coupure.** Sans au revoir, une connexion perdue est à reprendre : le fil de réception recommence les tentatives,
refait la poignée de main et vérifie que c'est le même ordinateur ; si ses écrans ont changé, ils sont suivis. Au bout de 30 s, les fenêtres posées sur les écrans
virtuels reviennent sur l'écran principal, les miroirs et les écrans virtuels sont retirés ; tout est recréé à la reprise.

---

## 4. Connexion, chiffrement et autorisation de partage

- **Une seule connexion TCP**, entre deux ordinateurs. **Port** propre à chaque ordinateur : 47811 (`PORT_PARTAGE`,
  `protocole.h`). S'il est pris au lancement, le partage choisit un des vingt suivants, sinon un port donné par Windows,
  et le garde (`port_choisi=` de `reglages.txt`). `port=`, posé à la main ou par `partage --regler-port`, impose le port :
  il n'est alors jamais remplacé.
- **Découverte** (`decouverte.h`, `annonce.h`) : les annonces et la question « qui est là ? » passent toujours par le port
  UDP 47811 (`PORT_ANNONCES`) et disent le port TCP de leur auteur ; le bonjour le dit aussi, et les autres le retiennent
  (`port_poste=`). Une annonce récente l'emporte sur le port retenu. Si les annonces ne passent pas, le port se donne
  avec l'ordinateur (« Ajouter… », ou `SALON:47900` en commande) ; chaque ordinateur montre le sien dans sa page
  « Ordinateurs ».
- **Ordinateur attendu** : celui que l'utilisateur a choisi (`choix=`), sinon le dernier connecté. Lui seul est tenté et
  accepté ; un autre est refusé, même autorisé. S'il ne répond pas au bout de 15 s, l'icône le dit et la recherche
  continue.
- **Messages** : en-tête fixe, puis contenu, entiers en petit-boutiste. Chaque ordinateur écrit dans **son** repère ; le
  destinataire convertit à la lecture.
- **Poignée de main** (`chiffrement.h`) : trois Diffie-Hellman croisés entre les clés d'identité et des clés jetables,
  précédés d'un engagement. Seul le détenteur de la clé privée d'identité annoncée peut calculer la clé de session.
  Ensuite tout est chiffré et authentifié ; un message altéré, rejoué ou étranger coupe la connexion.
- **Autorisation de partage** : à la première connexion, chaque ordinateur affiche un code à 6 chiffres.
  L'utilisateur vérifie qu'il est le même des deux côtés et l'accepte sur chacun, dans la fenêtre ouverte par l'icône
  (`question_appairage.c`), ou dans la console pour un partage lancé à la main. Sans réponse en 2 minutes, c'est un
  refus ; un refus peut aussi bloquer l'autre ordinateur pour la suite. Accepté, il est enregistré dans
  `postes_appaires.txt` et reconnu ensuite à sa clé publique. La page « Ordinateurs » permet de l'oublier ou de le
  débloquer.
- **Fiche de l'ordinateur** (`fiche_poste.h`) : version du programme, système, processeur et version de l'échange de mise
  à jour (0 : ce programme ne sait pas en faire), juste après la version du protocole dans le bonjour. Elle se lit même
  d'un autre protocole. Reçue par la connexion chiffrée, elle est publiée avec l'état (`EtatLiaison.fiche_autre`) et
  montrée par l'icône et le tableau de bord.
- **Paquet de mise à jour signé** (`paquet_signe.h`) : signature du descriptif, puis taille et empreinte du paquet.
  L'outil `signer_paquet` écrit le descriptif, l'ordinateur qui reçoit le vérifie. Les deux fichiers ont le même nom sur le
  site officiel et dans le dossier `paquets` des ordinateurs : `windows-x64.paquet` et `windows-x64.paquet.descriptif`.
  L'installateur les y dépose.
- **Échange de mise à jour** (`echange_mise_a_jour.h`, `mise_a_jour.h`) : l'ordinateur dont la version est la plus ancienne
  demande le paquet morceau par morceau, si son utilisateur a accepté cette version. L'échange a lieu juste après les
  bonjours entre deux protocoles différents, pendant le partage sinon (`mise_a_jour_en_session.h`). Le service vérifie de
  nouveau le paquet reçu, puis le lance ; le paquet s'installe lui-même, et remet l'ancienne version si la nouvelle ne
  tient pas.
- **Site officiel** (`site_officiel.h`) : le partage y lit le descriptif signé de la dernière version, au clic ou chaque
  semaine (`recherche_hebdomadaire=`), et y télécharge le paquet si l'utilisateur l'accepte. L'état passe par
  `EtatLiaison.site` et les demandes de l'icône par `SUJET_SITE` (`suivi_site.h`). Le paquet reçu suit ensuite le même
  chemin que celui d'un autre ordinateur ; une seule réception a lieu à la fois. L'adresse (`ADRESSE_VERSIONS`), le nom
  des fichiers et l'étiquette `vX.Y.Z` ne changent plus : les versions installées s'en servent.
- **Accord de l'utilisateur** (`accord_mise_a_jour.h`) : le partage propose la version de l'autre ordinateur dans l'état
  qu'il publie (`etat_liaison.h`) ; l'icône pose la question (`question_mise_a_jour.h`) et renvoie la réponse, qui nomme la
  version montrée. Le résultat de l'installation suit le même chemin, dans l'autre sens. Cet accord peut être donné
  d'avance (`mises_a_jour_automatiques=`) : pendant un partage, l'installation attend alors que plus personne ne se
  serve des deux ordinateurs.
- **Formes figées** : l'en-tête des messages, la poignée de main, la reconnaissance, l'autorisation, le début du bonjour
  et l'échange de mise à jour ne changent plus, pour que deux versions quelconques puissent se reconnaître.
  `tests/test_formes_figees.c` les compare à des octets écrits en dur ; s'il échoue, c'est le code qui est à corriger.
- **Protocoles différents** : chaque ordinateur donne sa version au début de son bonjour, une fois la connexion chiffrée
  et l'autre reconnu. Si elles diffèrent, la connexion est fermée, mais le partage continue d'écouter et de s'annoncer,
  avec une tentative par minute : mis à jour, l'autre ordinateur revient de lui-même. L'état publié
  (`LIAISON_VERSIONS_DIFFERENTES`) dit à l'icône et à la fenêtre de connexion lequel est à mettre à jour : le plus petit
  numéro. La page « Ordinateurs » le montre d'après les réponses à sa question (`presents.h`), non authentifiées : à
  titre d'information seulement. Les textes sont composés dans `programme/texte_liaison.c`.

---

## 5. Mise en service et changements de privilèges

### 5.1 Deux façons de lancer le partage

| | Lancement à la main | Service système |
|---|---|---|
| Commande | `partage <autre ordinateur> [--gauche\|--droite\|--dessus\|--dessous]` | Paquet d'installation, ou `partage --installer` une fois ; puis automatique |
| Rangement des clés | `%LOCALAPPDATA%\PartageFenetres`, clé d'identité protégée par DPAPI **au nom du compte** | `%ProgramData%\PartageFenetres` (option `--machine`), DPAPI **au nom de la machine**, dossier réservé à SYSTEM et aux administrateurs |
| Sortie | console | `journaux\partage_AAAA-MM-JJ.log` et `journaux\service_AAAA-MM-JJ.log`, purgés après 30 jours |
| Arrêt | Ctrl+C, ou événement `PartageFenetresArret` (propre à la session) | `Global\PartageFenetresArretService`, créé par le service |
| Usage | essais, bancs d'essai | usage courant, dès le démarrage de Windows |

### 5.2 Installation

**Le paquet d'installation** (`outils/paquet/paquet.iss`, Inno Setup, construit par `outils/paquet/construire.ps1`) est la
voie ordinaire. Il pose le pilote d'écrans virtuels s'il manque, puis lance `partage --installer`. Il s'installe aussi
par-dessus une version en place, en gardant réglages et autorisations, mais refuse de remplacer une version plus récente.

**`partage --installer`** (`installer_service`, `service.c`), à lancer dans une **console d'administrateur** :

1. Crée ou vérifie `%ProgramData%\PartageFenetres` avec des droits protégés `D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)`, arrête
   le service s'il est déjà là, puis écrit `reglages.txt` (côté, port et adresse s'ils sont donnés). Ce qui n'est pas
   donné garde sa valeur : une mise à jour se fait par `--installer` seul. Un droit de lecture ajouté au dossier, comme le fait
   l'Explorateur quand on l'ouvre, est retiré à chaque démarrage ; un droit d'écriture fait refuser le dossier.
2. Copie `partage.exe` et `icone_partage.exe` dans `%ProgramFiles%\PartageFenetres`. Le service lance cette copie,
   modifiable par les seuls administrateurs : lancer en SYSTEM un programme modifiable par un compte ordinaire lui
   donnerait les droits SYSTEM.
3. Crée la règle de pare-feu « Fenêtres sans frontières (service) » : entrées admises pour ce programme, en TCP et en UDP,
   depuis le sous-réseau local seulement. Un processus SYSTEM ne peut pas faire poser la question d'autorisation de
   Windows ; sans règle, il serait bloqué sans bruit.
4. Permet aux services de simuler Ctrl+Alt+Suppr (stratégie `SoftwareSASGeneration` de Windows), en notant la valeur
   d'origine.
5. Crée (ou met à jour) le service `PartageFenetres`, démarrage automatique, compte **LocalSystem**, commande
   `"…\partage.exe" --service`, relancé par Windows s'il plante (5 s, 5 s, 60 s), et le démarre.
6. Inscrit l'icône au démarrage des sessions (clé `Run` de la machine) et la lance au niveau ordinaire par l'explorateur
   de la session (§ 5.6).

L'installation n'ouvre aucune fenêtre. Si aucun ordinateur n'est connu, le partage s'annonce et écoute sans rien tenter,
jusqu'à ce qu'un ordinateur soit choisi dans la page « Ordinateurs » du tableau de bord (menu de l'icône, ou
`icone_partage --panneau`).

L'adresse est facultative. Trouver l'autre ordinateur est le rôle de la découverte (annonces UDP), le choisir celui de
la page « Ordinateurs », lui faire confiance celui de l'autorisation de partage (§ 4). L'adresse sert quand, dans le même
sous-réseau, les annonces UDP sont filtrées mais que le port TCP passe ; « Ajouter… » permet aussi de la donner après
l'installation. Entre deux sous-réseaux, elle ne suffit pas : la règle du pare-feu n'admet que le sous-réseau local.

**Désinstallation.** Depuis les applications installées de Windows, le paquet demande s'il faut garder les réglages et les
ordinateurs autorisés (`/TOUTEFFACER` efface tout), lance `partage --desinstaller`, et ne retire le pilote que si c'est le
nôtre. `--desinstaller` arrête et retire le service, l'icône, les programmes copiés et la règle du pare-feu, et remet la
stratégie de Ctrl+Alt+Suppr ; il garde identité, ordinateurs autorisés, réglages et journaux, sauf avec
`--tout-effacer`.

### 5.3 Le service et les processus qu'il lance

Le service ne partage rien lui-même : il **lance `partage.exe` dans la session de la console**, le relance quand il
s'arrête, et le remplace quand la session change. À côté du partage, il lance un second processus, le **rejoueur** :

```mermaid
flowchart TB
    SCM["Gestionnaire de services"] -->|"lance en LocalSystem, session 0"| S
    subgraph S0["Session 0"]
        S["<b>partage.exe --service</b><br/>compte SYSTEM<br/>service.c : faire_vivre_le_partage()"]
    end
    S -->|"lance, arrête"| C
    S -->|"lance"| J
    subgraph SN["Session de la console (1, 2, …)"]
        C["<b>partage.exe --machine --journal-fichier --lance-par-service</b><br/>compte de l'utilisateur élevé, ou SYSTEM si personne n'est connecté<br/>= le partage complet (§ 3)"]
        J["<b>partage.exe --rejoueur</b><br/>compte SYSTEM<br/>rejoueur.c"]
        K["<b>partage.exe --cibles, --cibles-elevees</b><br/>cibles de dépôt (§ 3.3)"]
        N["<b>icone_partage.exe</b><br/>compte de l'utilisateur, niveau ordinaire (§ 5.6)"]
    end
    C -->|"gestes à rejouer"| J
    C <--> K
    N <-->|"état, réponses"| C
    C <-->|"TCP chiffré"| B["Autre ordinateur"]
```

Le partage et le rejoueur sont lancés par `CreateProcessAsUserW` sur le bureau `winsta0\default`, et rattachés à un
même objet de travail : ils sont tués avec le service. L'arrêt du partage est demandé par l'événement
`Global\PartageFenetresArretService`, réservé à SYSTEM et aux administrateurs. Entre les processus de la session,
tout passe par des tubes.

Les **fils du service** sont peu nombreux :

| Fil | Fonction | Rôle |
|---|---|---|
| Fil du répartiteur | `executer_service` → `StartServiceCtrlDispatcherW` | Fil de `wmain`, rendu au gestionnaire de services |
| Fil des commandes | `recevoir_commande` (appelée par Windows) | Lève un drapeau dans `demandes` et signale `reveil`. Seule exception : Ctrl+Alt+Suppr, simulé aussitôt (`SendSAS`). |
| Fil du service | `demarrer_service` → `faire_vivre_le_partage` | Boucle : traite les demandes, lance le partage et le rejoueur, attend `reveil` ou la fin d'un processus. Partage relancé avec une attente croissante (5 s doublées jusqu'à 60 s s'il n'a pas tenu 30 s) ; rejoueur arrêté ou figé remplacé (`suivre_rejoueur`). |

Commandes propres au service (`service.h`), en plus de l'arrêt, de la pause, de la reprise et du changement de session :

| N° | Commande | Effet |
|---|---|---|
| 128 | `COMMANDE_RELANCER_PARTAGE` | Réglages ou ordinateurs modifiés : partage relancé |
| 129 | `COMMANDE_CTRL_ALT_SUPPR` | Ctrl+Alt+Suppr simulé, quand l'utilisateur de l'autre ordinateur fait Ctrl+Alt+Fin |
| 130 | `COMMANDE_METTRE_A_JOUR` | Paquet de mise à jour vérifié de nouveau, puis lancé hors de l'objet de travail : il doit survivre à l'arrêt du service |
| 131 | `COMMANDE_SUSPENDRE_PARTAGE` | Mise en pause demandée par l'utilisateur |

### 5.4 Quand changent les privilèges

```mermaid
sequenceDiagram
    autonumber
    actor Adm as Administrateur
    participant Inst as partage --installer<br/>(élevé)
    participant SCM as Gestionnaire<br/>de services
    participant Svc as Service<br/>(SYSTEM, session 0)
    participant Part as Partage<br/>(session de la console)
    participant Rej as Rejoueur<br/>(SYSTEM, même session)
    Adm->>Inst: paquet d'installation, ou console d'administrateur
    Inst->>Inst: ProgramData (droits SYSTEM + admins),<br/>copie dans Program Files, pare-feu
    Inst->>SCM: CreateServiceW (LocalSystem), StartServiceW
    SCM->>Svc: partage.exe --service
    Svc->>Svc: vérifie le dossier ProgramData<br/>(douteux : refus, journal des événements,<br/>valeur DossierDouteux lue par l'icône)
    Svc->>Svc: crée Global\PartageFenetresArretService
    loop à chaque lancement
        Svc->>Svc: session = WTSGetActiveConsoleSessionId()
        alt un utilisateur est connecté
            Svc->>Svc: WTSQueryUserToken(session)<br/>jeton filtré par l'UAC ? → TokenLinkedToken (élevé)
            Svc->>Svc: accès d'interface (TokenUIAccess),<br/>CreateEnvironmentBlock (dossiers de l'utilisateur)
        else écran d'ouverture de session
            Svc->>Svc: jeton du service dupliqué,<br/>TokenSessionId = session
        end
        Svc->>Part: CreateProcessAsUserW (suspendu),<br/>rattaché à un objet de travail neuf, puis repris
        Svc->>Rej: jeton SYSTEM placé dans la session,<br/>même objet de travail
        Part->>Part: partage complet (§ 3)
    end
    Note over Svc: ouverture de session ou console rattachée<br/>→ arrêt du partage, relance dans la nouvelle session
    Svc->>Part: arrêt : SetEvent(arret_partage)<br/>60 s (5 s à l'arrêt de Windows), puis TerminateProcess
```

Détail des passages :

1. **Administrateur → service SYSTEM.** Seul un processus élevé peut créer le service, écrire dans Program Files,
   créer la règle du pare-feu et le dossier protégé de ProgramData. Le service tourne ensuite en **LocalSystem** dans
   la session 0, sans bureau visible.
2. **SYSTEM → utilisateur élevé** (session ouverte). Le service possède le privilège « agir en tant que partie du
   système d'exploitation », nécessaire à `WTSQueryUserToken`. Si l'UAC a filtré le jeton de l'utilisateur
   (`TokenElevationTypeLimited`), le service prend le **jeton lié**, sa version élevée ; appelé avec ce privilège, le
   jeton lié est un jeton principal, utilisable pour lancer un processus. Pourquoi ce compte et pas SYSTEM :
   - la capture des fenêtres passe par un service Windows **propre à chaque utilisateur** (« OneCore Capture
     Service ») : sous SYSTEM, l'ouverture d'une capture échoue (0x80070424) et aucun miroir n'apparaît ;
   - élevé, le groupe Administrateurs est actif : le partage peut lire le dossier de ProgramData et sa clé ;
   - élevé, son niveau d'intégrité est haut : il peut rejouer souris et clavier sur une **fenêtre d'administrateur**
     (un processus de niveau moyen en est empêché par Windows). L'accès d'interface y ajoute les fenêtres de niveau
     système, comme les boîtes d'erreur que Windows affiche pour un programme ;
   - l'environnement de l'utilisateur lui est donné (`CreateEnvironmentBlock`) : ses dossiers, dont `%TEMP%`, où
     sont écrites les icônes des miroirs pour la barre des tâches (`identite_miroirs.c`).
3. **SYSTEM → SYSTEM dans la session de la console.** Le jeton du service est dupliqué et sa session changée
   (`SetTokenInformation(TokenSessionId)`). C'est le compte du rejoueur, toujours, et celui du partage quand personne
   n'est connecté : il pilote alors souris et clavier, sans capture de fenêtres, et l'autre ordinateur peut ouvrir la
   session.
4. **Bureau sécurisé** (saisie du code ou du mot de passe, Ctrl+Alt+Suppr). Seul le compte SYSTEM y a accès, et un geste
   rejoué depuis un autre bureau s'y perd sans erreur. Quand ce bureau reçoit les entrées, le partage passe donc les
   gestes de l'autre ordinateur au **rejoueur** (`injecter_entrees`, `rejoueur.h`), par un tube réservé à SYSTEM et aux
   administrateurs, après avoir vérifié que ce tube est bien tenu par un processus SYSTEM de sa session.
5. **Retour.** Le partage et le rejoueur meurent avec le service grâce à l'objet de travail
   (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`). Un objet neuf est créé à chaque lancement : un objet refuse un processus d'une
   autre session que celle de son premier processus.

Les changements suivis par le service :

| Événement | Effet |
|---|---|
| Ouverture de session (`WTS_SESSION_LOGON`) | Partage arrêté puis relancé, avec le compte de l'utilisateur |
| Console rattachée à une autre session (`WTS_CONSOLE_CONNECT`) | Partage arrêté puis relancé dans cette session |
| Fermeture de session | Windows tue le partage ; le service le relance, puis le déplace au rattachement suivant |
| Verrouillage, déverrouillage | Aucun : le partage continue, et l'autre ordinateur peut déverrouiller la session grâce au rejoueur |
| Mise en pause par l'utilisateur (`icone_partage --suspendre`, commande 131) | Partage arrêté, écrans virtuels retirés ; le programme reste pour répondre « en pause » aux autres ordinateurs. Reprise par `--reprendre` |
| Pause du service (`sc pause`), pour les bancs d'essai | Partage arrêté sauf ses écrans virtuels, gardés jusqu'à `sc continue` |
| Arrêt de Windows | Partage arrêté en 5 s au plus |

### 5.5 Limites actuelles

- **Deux ordinateurs à la fois.** Plusieurs peuvent être autorisés, mais un seul est connecté : l'utilisateur choisit
  lequel dans la page « Ordinateurs ».
- **Même sous-réseau** : la règle du pare-feu n'admet rien d'autre.
- **Session verrouillée ou bureau sécurisé** : la souris et le clavier de l'autre ordinateur y agissent, mais les miroirs
  ne peuvent pas y être affichés (`annoncer_affichage`, `poste.c`).
- **Sans session ouverte**, pas de partage de fenêtres (§ 5.4, point 3).
- **Sans pilote d'écran virtuel**, ou s'il est en panne, la souris et les fenêtres restent sur leur ordinateur ; l'icône
  et la page « Diagnostic » le disent.

### 5.6 L'icône de la zone de notification et le tableau de bord

`icone_partage.exe` (`programme/icone_partage.c`) est un programme à part, sans console, lancé à l'ouverture de
chaque session **au niveau ordinaire**, une instance par session. Il reste là quand le partage est arrêté ou en pause.

- **État** : celui du service, relu chaque seconde (lecture permise à tout utilisateur), et celui de la connexion, publié
  par le partage. L'icône n'est verte que si l'autre ordinateur est connecté et que les écrans virtuels marchent.
- **Menu** : Ouvrir le tableau de bord, Mettre en pause ou Reprendre, Diagnostic, Ouvrir le journal, À propos, Masquer
  cette icône ; et, selon le moment, la version à installer et les logiciels semblables en marche.
- **Tableau de bord** (`panneau.c`) : ouvert par le menu ou par le clic sur une notification, dans un second exemplaire du
  programme, sans droits d'administrateur. Un seul par session : déjà ouvert, il revient devant, à la page demandée. Ses
  pages : Ordinateurs, Disposition, Mises à jour, Diagnostic, Options, À propos. Il lit les copies de
  `ProgramData\PartageFenetres\visible` et l'état publié par le partage ; il change les réglages en lançant l'icône élevée
  (`--reglage`, `--poste`, `liste_postes.c`).
- **Actions qui modifient** : l'icône se relance élevée avec une commande (`--suspendre`, `--reprendre`). L'UAC
  demande l'accord, ou le donne sans question selon son réglage. Le journal s'ouvre dans un bloc-notes élevé, le
  dossier étant réservé aux administrateurs.
- **Questions à l'utilisateur** : code à comparer pour autoriser un ordinateur (`question_appairage.c`), mise à jour
  proposée (`question_mise_a_jour.c`). Une fois acceptée, une petite fenêtre (`attente_mise_a_jour.c`), dans son propre
  programme, reste ouverte pendant que le partage et l'icône sont remplacés. Le tableau de bord se ferme quand
  l'installation commence.
- **Textes** (`textes.c`) : dans la langue de Windows, ou celle choisie dans la page « Options ». Les traductions de
  l'utilisateur sont lues dans `Documents\Fenêtres sans frontières\i18n`.
- **Logiciels semblables** (`logiciels_semblables.c`) : toutes les 5 s, l'icône cherche dans sa session Mouse Without
  Borders, Synergy, Barrier… et prévient par une notification ; le menu les nomme tant qu'ils tournent.
- **Notifications** (`notification_moderne.c`) : celles de Windows 10 et 11, sous une identité que l'icône inscrit pour
  l'utilisateur ; urgentes pour ce qui risque de faire perdre quelque chose. L'ancienne bulle sert de secours.
- **Point d'avertissement** : rond rouge sur l'icône tant que dure ce qui demande l'attention (logiciel semblable, pilote
  d'écran virtuel en panne) ; l'infobulle dit pourquoi.
- **Redémarrage de l'explorateur** : l'icône est reposée à l'annonce `TaskbarCreated`, que reçoit sa fenêtre cachée
  de premier niveau.

---

## 6. Construction et essais

- Construction : CMake, générateur Visual Studio, MSVC (`cl.exe`), C17. Cibles principales : programmes `partage`,
  `icone_partage` et `paquet_echange` ; bibliothèques `commun`, `plateforme_windows`, `poste` et `textes` ; bancs d'essai
  dans `outils/` ; tests unitaires lancés par `ctest`.
- **Numéro de version** : `majeur.mineur.correctif`, écrit au seul endroit `project(… VERSION …)` de `CMakeLists.txt`.
  CMake en tire `construction/genere/version_produit.h`, que reprennent `partage --version`, le journal (ligne qui suit
  « === Lancement »), « À propos », les propriétés Windows des deux programmes (`programme/version_produit.rc`) et le paquet
  d'installation. À relever à chaque version remise à des utilisateurs : le correctif pour des corrections, le mineur
  pour une nouveauté ou un changement de protocole. Le protocole garde son propre numéro (`VERSION_PROTOCOLE`,
  `protocole.h`), le seul que les deux ordinateurs comparent pour se connecter : deux versions du produit de même
  protocole se connectent.
- Un seul partage à la fois sur un ordinateur : deux se disputeraient les crochets, les écrans virtuels et le
  presse-papiers. Pour essayer une version compilée, mettre d'abord le service en pause.
- L'image du principe (§ 1) est dessinée par `outils/animer_principe.py`, avec les éléments de
  `outils/dessiner_principe.py`.
