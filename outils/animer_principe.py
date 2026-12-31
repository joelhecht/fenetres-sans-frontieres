# Dessine l'animation du principe de fonctionnement (GIF), avec les éléments de dessiner_principe.py.
# Utilisation : python animer_principe.py <fichier.gif> <dossier temporaire> <chrome.exe ou msedge.exe> [fr|en]
# Demande le module Pillow. Le navigateur sert à convertir les dessins en images.
import pathlib
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

from PIL import Image

import dessiner_principe as d

IMAGES_PAR_SECONDE = 10
DUREE = 21.0
HAUTEUR = 1180
LARGEUR_GIF, HAUTEUR_GIF = 960, 590
PAR_PLANCHE = 15
FRONTIERE = 3.0  # entre la colonne 3 et la colonne 4
Z = 0.12
# A, le poste principal, est au premier plan, en bas ; B est derrière, en haut
SOL_A, SOL_B = 0.3, 5.0
PROFONDEUR_A = 2.6  # place pour le clavier et la souris
# Le portable de B n'a pas de pied : le socle monte jusqu'à lui, et s'avance pour porter le clavier
REHAUSSE_B, PROFONDEUR_B = d.PIED - 0.16, 2.7

B_DEPART, B_ARRIVEE = 3.85, -2.15  # fenêtre de B, vers la colonne 2
A_DEPART, A_ARRIVEE = 0.85, 3.85   # fenêtre de A, depuis la colonne 3
PRISE = (0.8, d.HAUTEUR_FENETRE - 0.08)  # le pointeur tient la barre de titre
BARRE = (0.85, 0.3)  # point du clic, sur la quatrième barre

# Instants, en secondes
PRISE_B, POSE_B = 2.0, 5.5
VERS_BARRE, CLIC, RECU, REJOUE, REVENU = 8.3, 9.2, 10.2, 10.6, 11.6
VERS_A, PRISE_A, POSE_A = 13.6, 14.6, 17.6

DEBUTS_LEGENDES = (0.0, PRISE_B, POSE_B + 0.3, CLIC, REJOUE, PRISE_A)
TEXTES = {
    "fr": {
        "titre": "Deux ordinateurs, un seul espace de travail",
        "legendes": (
            "Chaque ordinateur prolonge ses écrans réels par des écrans virtuels, à l’image des écrans de l’autre.",
            "Une fenêtre de B glisse de son écran réel vers un écran virtuel : elle apparaît sur un écran de A.",
            "La vraie fenêtre reste sur B. A n’en montre que l’image, dans une fenêtre miroir.",
            "Un clic dans le miroir est envoyé à B, qui le rejoue dans la vraie fenêtre…",
            "… et l’image à jour revient dans le miroir.",
            "Dans l’autre sens, c’est pareil : une fenêtre de A passe sur l’écran de B.",
        ),
        "zone_a": "Ordinateur A : 3 écrans réels + 1 virtuel",
        "zone_b": "Ordinateur B : 3 écrans virtuels + 1 réel",
        "reel_a": "écran réel {} de A",
        "reel_b": "écran réel de B",
        "virtuel_a": "écran virtuel",
        "virtuel_b": "écran virtuel {}",
        "fenetre_a": "Fenêtre de A",
        "fenetre_b": "Fenêtre de B",
        "miroir": "Miroir",
        "clic": "clic",
        "image": "image",
    },
    "en": {
        "titre": "Two computers, a single workspace",
        "legendes": (
            "Each computer extends its real screens with virtual screens that match the other computer’s screens.",
            "A window on B is dragged from its real screen to a virtual screen: it appears on one of A’s screens.",
            "The real window stays on B. A only shows its image, in a mirror window.",
            "A click in the mirror is sent to B, which replays it in the real window…",
            "… and the updated image comes back to the mirror.",
            "It works the same the other way round: a window from A moves onto B’s screen.",
        ),
        "zone_a": "Computer A: 3 real screens + 1 virtual",
        "zone_b": "Computer B: 3 virtual screens + 1 real",
        "reel_a": "A’s real screen {}",
        "reel_b": "B’s real screen",
        "virtuel_a": "virtual screen",
        "virtuel_b": "virtual screen {}",
        "fenetre_a": "A’s window",
        "fenetre_b": "B’s window",
        "miroir": "Mirror",
        "clic": "click",
        "image": "image",
    },
}
textes = TEXTES[sys.argv[4] if len(sys.argv) > 4 else "fr"]


def avance(t, debut, fin):
    """De 0 à 1 entre les deux instants, avec départ et arrivée en douceur."""
    p = min(1.0, max(0.0, (t - debut) / (fin - debut)))
    return p * p * (3 - 2 * p)


def entre(a, b, p):
    return a + (b - a) * p


def position_souris(t, xa, xb):
    """Colonne et hauteur du pointeur, au-dessus du bas des fenêtres."""
    arrivee_barre = (B_ARRIVEE + BARRE[0], BARRE[1])
    prise_a = (A_DEPART + PRISE[0], PRISE[1])
    if t < PRISE_B:
        p = avance(t, 0.5, PRISE_B - 0.2)
        return entre(3.3, B_DEPART + PRISE[0], p), entre(0.2, PRISE[1], p)
    if t < VERS_BARRE:
        return xb + PRISE[0], PRISE[1]
    if t < VERS_A:
        p = avance(t, VERS_BARRE, CLIC - 0.2)
        return entre(B_ARRIVEE + PRISE[0], arrivee_barre[0], p), entre(PRISE[1], arrivee_barre[1], p)
    if t < PRISE_A:
        p = avance(t, VERS_A, PRISE_A - 0.2)
        return entre(arrivee_barre[0], prise_a[0], p), entre(arrivee_barre[1], prise_a[1], p)
    return xa + PRISE[0], PRISE[1]


def onde(x, y, age):
    """Cercle qui s'élargit à l'endroit d'un clic."""
    if 0 <= age < 0.6:
        cx, cy = d.projeter((x, y, Z))
        d.sortie.append(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{8 + age * 60:.1f}" fill="none" stroke="#e2467c" '
                        f'stroke-width="6" stroke-opacity="{1 - age / 0.6:.2f}"/>')


def pastille(x, y, contenu, couleur):
    cx, cy = d.projeter((x, y, Z))
    largeur = 26 + 13 * len(contenu)
    d.sortie.append(f'<rect x="{cx - largeur / 2:.1f}" y="{cy - 20:.1f}" width="{largeur}" height="40" rx="20" '
                    f'fill="{couleur}" stroke="#ffffff" stroke-width="3"/>')
    d.texte(cx, cy + 8, contenu, 23, "#ffffff", 700)


def faisceau(t, gauche, droite, couleur, vers_le_bas, en_pause):
    """Volume entre la partie de la fenêtre posée sur l'écran virtuel et son miroir, avec le flot d'images."""
    haut, bas = SOL_B + d.BAS_FENETRE, SOL_A + d.BAS_FENETRE + d.HAUTEUR_FENETRE
    d.polygone([(gauche, haut, Z), (droite, haut, Z), (droite, bas, Z), (gauche, bas, Z)], couleur,
               'fill-opacity="0.22"')
    if droite - gauche < 0.9 or en_pause:
        return
    y1, y2 = SOL_B - 0.75, SOL_A + d.PIED + d.HAUTEUR_ECRAN + 0.3
    if not vers_le_bas:
        y1, y2 = y2, y1
    milieu = (gauche + droite) / 2
    d.ligne([(milieu, y1, Z), (milieu, y2, Z)], couleur, 9,
            f'stroke-dasharray="4 20" stroke-dashoffset="{-t * 72 % 24:.1f}" marker-end="url(#pointe{couleur[1:]})"')
    x, y = d.projeter((gauche - 0.1, (y1 + y2) / 2, Z))
    d.texte(x, y + 8, textes["image"], 25, couleur, 700, "end")


def rognage(nom, gauche, droite, sol):
    """Un miroir ne dépasse pas des écrans réels où il est montré."""
    coins = ((gauche, sol), (droite, sol), (droite, sol + 3), (gauche, sol + 3))
    points = " ".join("%.1f,%.1f" % d.projeter((x, y, Z)) for x, y in coins)
    d.sortie.append(f'<clipPath id="{nom}"><polygon points="{points}"/></clipPath><g clip-path="url(#{nom})">')


def dessiner_image(t):
    d.sortie.clear()
    xa = entre(A_DEPART, A_ARRIVEE, avance(t, PRISE_A + 0.2, POSE_A))
    xb = entre(B_DEPART, B_ARRIVEE, avance(t, PRISE_B + 0.2, POSE_B))
    sx, sy = position_souris(t, xa, xb)
    ya, yb = SOL_A + d.BAS_FENETRE, SOL_B + d.BAS_FENETRE

    d.texte(d.LARGEUR / 2, 60, textes["titre"], 44, d.ENCRE, 700)
    legende = [contenu for debut, contenu in zip(DEBUTS_LEGENDES, textes["legendes"]) if t >= debut][-1]
    d.texte(d.LARGEUR / 2, 112, legende, 30, d.ENCRE, 600)

    clic_en_route = CLIC <= t < REVENU
    a_passee, b_passee = xa + d.LARGEUR_FENETRE > FRONTIERE, xb < FRONTIERE
    d.zone(SOL_A, d.BLEU, d.BLEU_FONCE, profondeur=PROFONDEUR_A)
    for k in range(3):
        d.ecran_reel(d.COLONNES[k], SOL_A, "#dbe9fa", textes["reel_a"].format(k + 1))
    d.ecran_virtuel(d.COLONNES[3], SOL_A, d.BLEU, d.BLEU_FONCE, textes["virtuel_a"])
    d.clavier_et_souris(d.COLONNES[1], SOL_A)
    # Le titre de A est sous sa zone : le faisceau de la fenêtre de B passe au-dessus
    x, y = d.projeter((-6.3, SOL_A - 0.16, PROFONDEUR_A - 0.7))
    d.texte(x, y + 58, textes["zone_a"], 30, d.BLEU_FONCE, 700, "start")
    # Dessiné avant la zone de B, ce faisceau passe derrière le portable et son clavier
    if a_passee:
        faisceau(t, max(xa, FRONTIERE), xa + d.LARGEUR_FENETRE, d.BLEU, False, False)

    d.zone(SOL_B, d.ORANGE, d.ORANGE_FONCE, REHAUSSE_B, PROFONDEUR_B)
    for k in range(3):
        d.ecran_virtuel(d.COLONNES[k], SOL_B, d.ORANGE, d.ORANGE_FONCE, textes["virtuel_b"].format(k + 1))
    d.ecran_portable(d.COLONNES[3], SOL_B + REHAUSSE_B, SOL_B, "#fdecd6", textes["reel_b"])
    x, y = d.projeter((-6.2, SOL_B + d.PIED + d.HAUTEUR_ECRAN + 0.16, -0.06))
    d.texte(x, y - 18, textes["zone_b"], 30, d.ORANGE_FONCE, 700, "start")
    if b_passee:
        faisceau(t, xb, min(xb + d.LARGEUR_FENETRE, FRONTIERE), d.ORANGE, True, clic_en_route)

    # Vraies fenêtres, puis miroirs
    d.fenetre(xb, yb, Z, "courbe", textes["fenetre_b"], choisie=3 if t >= RECU + 0.1 else None, couleur=d.ORANGE)
    d.fenetre(xa, ya, Z, "paysage", textes["fenetre_a"], couleur=d.BLEU)
    if a_passee:
        rognage("rogne_b", FRONTIERE + 0.06, 5.94, SOL_B)
        d.fenetre(xa, yb, Z, "paysage", textes["miroir"], True, couleur=d.BLEU)
        d.sortie.append("</g>")
    if b_passee:
        rognage("rogne_a", -5.94, FRONTIERE - 0.06, SOL_A)
        d.fenetre(xb, ya, Z, "courbe", textes["miroir"], True, 3 if t >= REVENU else None, d.ORANGE)
        d.sortie.append("</g>")

    # Le clic monte vers la vraie fenêtre, puis l'image à jour redescend
    milieu = B_ARRIVEE + d.LARGEUR_FENETRE / 2
    haut, bas = yb - 0.1, ya + d.HAUTEUR_FENETRE + 0.25
    if CLIC + 0.2 <= t < RECU:
        pastille(milieu, entre(bas, haut, avance(t, CLIC + 0.2, RECU)), textes["clic"], "#e2467c")
    if REJOUE <= t < REVENU:
        pastille(milieu, entre(haut, bas, avance(t, REJOUE, REVENU)), textes["image"], d.ORANGE)
    onde(B_ARRIVEE + BARRE[0], ya + BARRE[1], t - CLIC)
    onde(B_ARRIVEE + BARRE[0], yb + BARRE[1], t - RECU)

    # Le pointeur vu par l'utilisateur est toujours sur un écran réel ; son double agit sur l'écran virtuel
    chez_a = sx < FRONTIERE
    double = (chez_a and t < VERS_A) or (not chez_a and t >= PRISE_A)
    if double:
        d.pointeur(sx, (yb if chez_a else ya) + sy, Z, 'opacity="0.35"')
    d.pointeur(sx, (ya if chez_a else yb) + sy, Z)


def lire_photo(photo):
    """Le navigateur peut rendre la main avant d'avoir fini d'écrire la photo."""
    limite = time.monotonic() + 30
    while True:
        try:
            with Image.open(photo) as image:
                return image.convert("RGB")
        except OSError:
            if time.monotonic() > limite:
                raise
            time.sleep(0.2)


def photographier(navigateur, dossier, rangs):
    """Une planche d'images, photographiée par un navigateur qui a son propre profil."""
    nom = f"planche_{rangs[0]:03d}"
    page, photo = dossier / f"{nom}.html", dossier / f"{nom}.png"
    page.write_text('<!doctype html><meta charset="utf-8"><style>body{margin:0}img{display:block;width:%dpx;'
                    'height:%dpx}</style>' % (LARGEUR_GIF, HAUTEUR_GIF)
                    + "".join(f'<img src="image_{k:03d}.svg">' for k in rangs), encoding="utf-8")
    photo.unlink(missing_ok=True)
    subprocess.run([navigateur, "--headless=new", "--disable-gpu", "--hide-scrollbars",
                    f"--user-data-dir={dossier / f'profil_{nom}'}",
                    f"--window-size={LARGEUR_GIF},{HAUTEUR_GIF * PAR_PLANCHE}", f"--screenshot={photo}",
                    page.as_uri()], check=True, capture_output=True, timeout=60)
    planche = lire_photo(photo)
    return [planche.crop((0, n * HAUTEUR_GIF, LARGEUR_GIF, (n + 1) * HAUTEUR_GIF)) for n in range(len(rangs))]


def convertir(navigateur, dossier, nombre):
    """Rend les images une à une, dans l'ordre ; quatre navigateurs au plus travaillent en même temps."""
    planches = [range(debut, min(debut + PAR_PLANCHE, nombre)) for debut in range(0, nombre, PAR_PLANCHE)]
    with ThreadPoolExecutor(4) as equipe:
        for images in equipe.map(lambda rangs: photographier(navigateur, dossier, rangs), planches):
            yield from images


def main():
    destination, dossier, navigateur = sys.argv[1], pathlib.Path(sys.argv[2]).resolve(), sys.argv[3]
    dossier.mkdir(parents=True, exist_ok=True)
    nombre = int(DUREE * IMAGES_PAR_SECONDE)
    for k in range(nombre):
        dessiner_image(k / IMAGES_PAR_SECONDE)
        (dossier / f"image_{k:03d}.svg").write_text(d.assembler(d.sortie, HAUTEUR, "#f6f8fb"), encoding="utf-8")
    images = list(convertir(navigateur, dossier, nombre))
    # Une seule palette pour toutes les images, sinon les couleurs scintillent
    reperes = [images[int(t * IMAGES_PAR_SECONDE)] for t in (0, POSE_B + 1, CLIC + 0.6, DUREE - 1)]
    mosaique = Image.new("RGB", (LARGEUR_GIF, HAUTEUR_GIF * len(reperes)))
    for k, image in enumerate(reperes):
        mosaique.paste(image, (0, k * HAUTEUR_GIF))
    # Le rose du clic occupe trop peu de place pour être retenu de lui-même
    mosaique.paste("#e2467c", (0, 0, LARGEUR_GIF, 40))
    palette = mosaique.quantize(96, dither=Image.Dither.NONE)
    images = [image.quantize(palette=palette, dither=Image.Dither.NONE) for image in images]
    images[0].save(destination, save_all=True, append_images=images[1:], duration=round(1000 / IMAGES_PAR_SECONDE),
                   loop=0, disposal=1, optimize=False)
    print(f"{nombre} images, {DUREE} s : {destination}")


if __name__ == "__main__":
    main()
