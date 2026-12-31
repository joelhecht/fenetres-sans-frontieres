# Translations

*[En français](LISEZMOI.md)*

Every text of the program is in this folder: one file per language, named after its code (`de.txt`, `pl.txt`…).
You don't need to know programming, or to build anything.

Most translations were made automatically and have not been reviewed by a native speaker yet.
**Fixing a single sentence is already a great help.**

## Fix a text

1. Open the file of your language, here on GitHub, and click the pencil.
2. Change what follows the equals sign: `button.cancel = Annuler`.
3. Click **Commit changes**, then **Propose changes**. That's it.

Rather not use GitHub that way? Open an issue with the current text and the one you suggest.

## Add a language

In the program, open the dashboard, then the Options page, and choose **Contribute…**, then **Add a language…**.
The file is created and opened in Notepad, in English, with `??` in front of each text still to be done:

```
button.cancel = ?? Cancel      to do
button.cancel = Avbryt         done
license.mit = MIT              checked, and fine as it is
```

Translate the text and remove its `??`. If the text is fine as it is, just remove the `??`.
To find the next one, press Ctrl+F and search for `??`. The Options page shows how many texts are already translated.

You can stop halfway and send your file as it is: someone else can go on from there.
Texts still to be done are shown as they are in the file, and missing ones in English.

If your language isn't listed, choose **Other language…** and give its name and its
[code](https://en.wikipedia.org/wiki/List_of_ISO_639_language_codes), such as `eo` for Esperanto.

For a country's variant, such as Canadian French, also choose **Other language…**, with the code `fr-ca`.
The file then starts from French: keep only the texts that change, and delete the other lines.
Missing texts are taken from the main language, `fr.txt` in this example.

## The rules

- Leave the names on the left, before the equals sign `=`, as they are.
- Words in braces, such as `{computer}`, are filled in by the program. Move them within the sentence, but don't translate them.
- `{computer}` is a name, such as `OFFICE`: its ending can't change. If your language needs one, put the word "computer"
  before it, as in Polish: `Połączono z komputerem {computer}`.
- When a sentence quotes a button, use exactly the text of that button.
- Buttons have 60 characters at most, and no comma.
- Prefer short, simple sentences, and avoid wording that assumes the reader is a man or a woman.
- Save the file in UTF-8 format.

## See your translation in the program

On the Options page, **Contribute…** then **Edit the translation** opens a copy of the file of the language in use.
Edit it, save it, then click **Reload**: the program shows your texts, and points out any problems it has found.

Your translation files are in the folder `Documents\Fenêtres sans frontières\i18n`.
You can edit them at any time.

They appear in the program's list of languages, marked "(test)".

## Send your file

On GitHub, open this folder, click **Add file**, then **Upload files**, drop your file there and click **Propose changes**.
