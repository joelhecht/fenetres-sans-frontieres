# Range une traduction comme en.txt : même ordre, mêmes commentaires, et l'en-tête de sa langue.
# Les textes absents de la traduction restent absents : le programme les montre en anglais.
#
# Utilisation : python outils/ranger_langue.py <traduction> <code> <nom anglais de la langue> [relue]
#   exemple : python outils/ranger_langue.py brouillon.txt de German
#   relue : sans la mention « à relire »
import re
import sys
from pathlib import Path

I18N = Path(__file__).resolve().parent.parent / "i18n"
LIGNE = re.compile(r"^([a-z0-9_.]+) = (.*)$")
# Textes qui en citent un autre : le bouton ou la page nommés doivent s'y retrouver mot pour mot
CITATIONS = {
    "connecting.give_up_reconnects": ["button.give_up"], "connecting.paused_here": ["button.resume"],
    "connection.resume": ["button.resume"], "question.pause_detail": ["button.resume"],
    "advice.resume": ["button.resume", "page.computers"], "advice.reactivate": ["button.reactivate"],
    "advice.choose": ["page.computers"], "add.help": ["page.computers"],
    "connection.see_diagnostics": ["page.diagnostics"], "connection.without_screens": ["page.diagnostics"],
    "connection.see_updates": ["page.updates"],
}


def lire(chemin):
    return chemin.read_bytes().decode("utf-8").replace("\r\n", "\n").split("\n")


def main():
    if len(sys.argv) not in (4, 5):
        sys.exit("Utilisation : ranger_langue.py <traduction> <code> <nom anglais de la langue> [relue]")
    source, code, langue = Path(sys.argv[1]), sys.argv[2], sys.argv[3]
    textes = {}
    for ligne in lire(source):
        trouve = LIGNE.match(ligne)
        if trouve:
            if trouve[1] in textes:
                sys.exit(f"{trouve[1]} : donné deux fois")
            textes[trouve[1]] = trouve[2].strip()

    sortie = [f"# Texts shown by the program, in {langue}: one line per text, \"name = text\"."]
    if len(sys.argv) == 4:
        sortie.append("# First version, not yet reviewed by a native speaker: corrections are welcome.")
    sortie += ["#", "# To fix a text, change what follows the equals sign. Leave the names as they are."]
    anglais = lire(I18N / "en.txt")
    # L'en-tête d'en.txt, sans sa présentation : ses règles commencent au premier tiret
    debut = next(i for i, ligne in enumerate(anglais) if ligne.startswith("# - "))
    sortie.append("#")
    absents = []
    for ligne in anglais[debut:]:
        trouve = LIGNE.match(ligne)
        if not trouve:
            sortie.append(ligne)
        elif trouve[1] in textes:
            sortie.append(f"{trouve[1]} = {textes.pop(trouve[1])}")
        else:
            absents.append(trouve[1])
    (I18N / f"{code}.txt").write_bytes("\n".join(sortie).encode("utf-8"))

    ranges = {t[1]: t[2] for t in map(LIGNE.match, sortie) if t}
    for nom, cites in CITATIONS.items():
        for cite in cites:
            if nom in ranges and ranges.get(cite, "") not in ranges[nom]:
                print(f"{code} : {nom} ne cite pas {cite} (« {ranges.get(cite)} »)")
    for nom in absents:
        print(f"{code} : {nom} absent, montré en anglais")
    for nom in textes:
        print(f"{code} : {nom} inconnu, retiré")
    print(f"{code}.txt : {len(ranges)} textes")


main()
