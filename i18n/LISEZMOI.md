# Traductions

*[In English](README.md)*

Tous les textes du logiciel sont dans ce dossier : un fichier par langue, nommé d'après son code (`de.txt`, `pl.txt`…).
Pas besoin de savoir programmer, ni de compiler quoi que ce soit.

La plupart des traductions ont été faites automatiquement et n'ont pas encore été relues par quelqu'un dont c'est la langue.
**Corriger une seule phrase est déjà une aide précieuse.**

## Corriger un texte

1. Ouvrez le fichier de votre langue, ici sur GitHub, et cliquez sur le crayon.
2. Modifiez ce qui suit le signe égal : `button.cancel = Annuler`.
3. Cliquez sur **Commit changes**, puis sur **Propose changes**. C'est tout.

Vous préférez ne pas passer par là ? Ouvrez un ticket (« issue ») avec le texte actuel et celui que vous proposez.

## Ajouter une langue

Dans le logiciel, ouvrez le tableau de bord, puis la page Options, et choisissez **Contribuer…**, puis **Ajouter une langue…**.
Le fichier est créé et ouvert dans le Bloc-notes, en anglais, avec `??` devant chaque texte à faire :

```
button.cancel = ?? Cancel      à faire
button.cancel = Avbryt         fait
license.mit = MIT              relu, et gardé tel quel
```

Traduisez le texte et enlevez ses `??`. Si le texte convient tel quel, enlevez seulement les `??`.
Pour trouver le suivant, faites Ctrl+F et cherchez `??`. La page Options montre combien de textes sont déjà traduits.

Vous pouvez vous arrêter en route et envoyer votre fichier tel quel : quelqu'un d'autre pourra continuer.
Les textes à faire sont montrés tels qu'ils sont dans le fichier, et les textes absents en anglais.

Si votre langue n'est pas dans la liste, choisissez **Autre langue…** et donnez son nom et son
[code](https://fr.wikipedia.org/wiki/Liste_des_codes_ISO_639-1), comme `eo` pour l'espéranto.

Pour la variante d'un pays, comme le français canadien, choisissez aussi **Autre langue…**, avec le code `fr-ca`.
Le fichier part alors du français : gardez seulement les textes qui changent, et supprimez les autres lignes.
Les textes absents sont repris dans la langue principale, `fr.txt` dans cet exemple.

## Les règles

- Ne touchez pas aux noms de gauche, avant le signe égal `=`.
- Les mots entre accolades, comme `{computer}`, sont remplis par le logiciel. Déplacez-les dans la phrase, sans les traduire.
- `{computer}` est un nom, comme `SALON` : sa fin ne peut pas changer. Si votre langue le demande, mettez le mot
  « ordinateur » devant, comme en polonais : `Połączono z komputerem {computer}`.
- Quand une phrase cite un bouton, reprenez exactement le texte de ce bouton.
- Un bouton a 60 caractères au plus, et pas de virgule.
- Préférez des phrases courtes et simples, qui ne supposent pas que le lecteur est un homme ou une femme.
- Enregistrez le fichier au format UTF-8.

## Voir sa traduction dans le logiciel

Dans la page Options, **Contribuer…** puis **Modifier la traduction** ouvre une copie du fichier de la langue en cours.
Modifiez-la, enregistrez-la, puis cliquez sur **Recharger** : le logiciel montre vos textes, et indique les éventuelles anomalies qu'il aurait détectées.

Vos fichiers de traduction sont dans le dossier `Documents\Fenêtres sans frontières\i18n`. Ils peuvent être modifiés à tout moment.

Ces contributions apparaissent marquées « (à l'essai) » dans la liste des langues disponibles du logiciel.

## Envoyer son fichier

Sur GitHub, ouvrez ce dossier, cliquez sur **Add file**, puis **Upload files**, déposez-y votre fichier et cliquez sur
**Propose changes**.
