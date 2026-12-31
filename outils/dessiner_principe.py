# Dessine le schéma en 3D du principe de fonctionnement (SVG).
# Utilisation : python dessiner_principe.py <fichier.svg>
#
# Deux zones de travail superposées, celle de A en haut, celle de B en bas, faites chacune de quatre écrans accolés.
# Un écran virtuel est dans la même colonne que l'écran réel de l'autre poste qu'il reproduit.
import math
import sys

LARGEUR, HAUTEUR = 1920, 1300
BLEU, BLEU_FONCE = "#2f7fe0", "#174a8c"
ORANGE, ORANGE_FONCE = "#ee8a1d", "#94500a"
ENCRE, GRIS = "#1d2733", "#55616f"
POLICE = "Segoe UI, Arial, sans-serif"

# Repère de la scène : x vers la droite, y vers le haut, z vers le spectateur
CAMERA, CIBLE, FOCALE = (1.8, 8.6, 19.0), (0.0, 3.5, 0.0), 2270
CENTRE = (LARGEUR / 2, 665)

LARGEUR_ECRAN, HAUTEUR_ECRAN = 3.0, 1.69
COLONNES = (-4.5, -1.5, 1.5, 4.5)
SOL_A, SOL_B = 4.75, 0.0
PIED = 0.45  # du sol au bas des écrans
LARGEUR_FENETRE, HAUTEUR_FENETRE = 1.3, 0.95
BAS_FENETRE = PIED + 0.52
PROFONDEUR_CLAVIER = 1.7

sortie = []


def difference(a, b):
    return tuple(p - q for p, q in zip(a, b))


def scalaire(a, b):
    return sum(p * q for p, q in zip(a, b))


def vectoriel(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unitaire(a):
    n = math.sqrt(scalaire(a, a))
    return tuple(p / n for p in a)


AVANT = unitaire(difference(CIBLE, CAMERA))
DROITE = unitaire(vectoriel(AVANT, (0, 1, 0)))
HAUT = vectoriel(DROITE, AVANT)


def projeter(p):
    d = difference(p, CAMERA)
    profondeur = scalaire(d, AVANT)
    return (CENTRE[0] + FOCALE * scalaire(d, DROITE) / profondeur,
            CENTRE[1] - FOCALE * scalaire(d, HAUT) / profondeur)


def polygone(points, fond, attributs=""):
    texte = " ".join("%.1f,%.1f" % projeter(p) for p in points)
    sortie.append(f'<polygon points="{texte}" fill="{fond}" {attributs}/>')


def ligne(points, couleur, epaisseur, attributs=""):
    texte = " ".join("%.1f,%.1f" % projeter(p) for p in points)
    sortie.append(f'<polyline points="{texte}" fill="none" stroke="{couleur}" stroke-width="{epaisseur}" '
                  f'stroke-linecap="round" stroke-linejoin="round" {attributs}/>')


def rectangle(x, y, l, h, z, fond, attributs=""):
    polygone([(x, y, z), (x + l, y, z), (x + l, y + h, z), (x, y + h, z)], fond, attributs)


def boite(x, y, z, l, h, p, face, cote, dessus):
    """Boîte dont (x, y, z) est le coin bas, gauche, arrière ; seules les faces visibles sont dessinées."""
    if CAMERA[0] > x + l:
        polygone([(x + l, y, z), (x + l, y, z + p), (x + l, y + h, z + p), (x + l, y + h, z)], cote)
    elif CAMERA[0] < x:
        polygone([(x, y, z), (x, y, z + p), (x, y + h, z + p), (x, y + h, z)], cote)
    if CAMERA[1] > y + h:
        polygone([(x, y + h, z), (x + l, y + h, z), (x + l, y + h, z + p), (x, y + h, z + p)], dessus)
    rectangle(x, y, l, h, z + p, face)


def texte_plan(x, y, z, contenu, taille, couleur, graisse=600, ancre="start"):
    """Texte couché sur un plan vertical de la scène ; taille en unités de la scène."""
    o, u, v = projeter((x, y, z)), projeter((x + 0.1, y, z)), projeter((x, y + 0.1, z))
    k = 10 * taille / 100
    m = [(u[0] - o[0]) * k, (u[1] - o[1]) * k, (o[0] - v[0]) * k, (o[1] - v[1]) * k]
    sortie.append('<text transform="matrix(%.4f %.4f %.4f %.4f %.1f %.1f)" font-size="100" font-weight="%d" '
                  'fill="%s" text-anchor="%s">%s</text>' % (*m, *o, graisse, couleur, ancre, contenu))


def texte(x, y, contenu, taille=22, couleur=ENCRE, graisse=400, ancre="middle"):
    sortie.append(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{taille}" font-weight="{graisse}" fill="{couleur}" '
                  f'text-anchor="{ancre}">{contenu}</text>')


def fenetre(x, y, z, genre, titre, miroir=False, choisie=None, couleur=None):
    """genre : « courbe » ou « paysage » ; choisie : rang de la barre en rose ; couleur : BLEU ou ORANGE."""
    couleur = couleur or (BLEU if genre == "courbe" else ORANGE)
    if couleur == BLEU:
        barres, courbe, ciel, monts = "#a9cdf6", BLEU_FONCE, "#cfe3fa", ("#5b8fc9", "#3b6aa3")
    else:
        barres, courbe, ciel, monts = "#f8cf9c", ORANGE_FONCE, "#ffe3b8", ("#c97a35", "#a65f22")
    l, h, barre = LARGEUR_FENETRE, HAUTEUR_FENETRE, 0.2
    rectangle(x, y, l, h, z, "#ffffff")
    rectangle(x, y + h - barre, l, barre, z, couleur)
    texte_plan(x + 0.06, y + h - 0.148, z, titre, 0.135, "#ffffff", 700)
    if genre == "courbe":
        for k, valeur in enumerate((0.18, 0.3, 0.24, 0.42, 0.52)):
            rectangle(x + 0.13 + k * 0.22, y + 0.09, 0.14, valeur, z, "#e2467c" if k == choisie else barres)
        ligne([(x + 0.2 + k * 0.22, y + v, z) for k, v in enumerate((0.33, 0.45, 0.39, 0.56, 0.66))], courbe, 3)
    else:
        rectangle(x + 0.06, y + 0.06, l - 0.12, h - barre - 0.12, z, ciel)
        soleil = [(x + 0.97 + 0.09 * math.cos(a * math.pi / 12), y + 0.54 + 0.09 * math.sin(a * math.pi / 12), z)
                  for a in range(24)]
        polygone(soleil, "#f4b02a")
        polygone([(x + 0.06, y + 0.06, z), (x + 0.44, y + 0.56, z), (x + 0.85, y + 0.06, z)], monts[0])
        polygone([(x + 0.55, y + 0.06, z), (x + 0.86, y + 0.38, z), (x + 1.24, y + 0.06, z)], monts[1])
    trait = 'stroke-dasharray="8 5"' if miroir else ""
    rectangle(x, y, l, h, z, "none", f'stroke="{couleur}" stroke-width="3.5" {trait}')


def depart(x, y, z, couleur):
    """Place que la fenêtre vient de quitter."""
    rectangle(x, y, LARGEUR_FENETRE, HAUTEUR_FENETRE, z, couleur,
              f'fill-opacity="0.16" stroke="{couleur}" stroke-opacity="0.6" stroke-width="2.5"')
    rectangle(x, y + HAUTEUR_FENETRE - 0.2, LARGEUR_FENETRE, 0.2, z, couleur, 'fill-opacity="0.35"')


def ecran_reel(centre, sol, fond, legende):
    x, bas = centre - LARGEUR_ECRAN / 2, sol + PIED
    boite(centre - 0.5, sol, -0.35, 1.0, 0.05, 0.7, "#39424d", "#2a3139", "#59646f")
    boite(centre - 0.12, sol + 0.05, -0.1, 0.24, 0.5, 0.12, "#39424d", "#2a3139", "#59646f")
    boite(x, bas, -0.05, LARGEUR_ECRAN, HAUTEUR_ECRAN, 0.16, "#1f262e", "#11161b", "#4a5561")
    rectangle(x + 0.06, bas + 0.06, LARGEUR_ECRAN - 0.12, HAUTEUR_ECRAN - 0.12, 0.112, fond)
    texte_plan(centre, bas + 0.2, 0.113, legende, 0.17, ENCRE, 600, "middle")


def a_plat(x1, x2, y, z1, z2, couleur, attributs=""):
    polygone([(x1, y, z1), (x2, y, z1), (x2, y, z2), (x1, y, z2)], couleur, attributs)


def touches(gauche, largeur, y, z, pas):
    """Quatre rangées de touches, puis celle de la barre d'espace."""
    nombre = 13
    for rangee in range(4):
        for k in range(nombre):
            debut = gauche + k * largeur / nombre
            a_plat(debut + 0.02, debut + largeur / nombre - 0.02, y, z, z + pas - 0.045, "#2a3139")
        z += pas
    for debut, fin in ((0.0, 0.27), (0.27, 0.73), (0.73, 1.0)):
        a_plat(gauche + debut * largeur + 0.02, gauche + fin * largeur - 0.02, y, z, z + pas - 0.045, "#2a3139")


def clavier_et_souris(centre, sol):
    """Clavier et souris posés devant les écrans ; « centre » est le milieu du clavier."""
    largeur, z = 2.6, 0.65
    boite(centre - largeur / 2, sol, z, largeur, 0.06, 1.0, "#8d98a5", "#77828f", "#c3cbd4")
    touches(centre - largeur / 2 + 0.08, largeur - 0.16, sol + 0.06, z + 0.06, 0.18)
    x, z = centre + largeur / 2 + 0.5, 1.15
    for hauteur, couleur in ((0.0, "#77828f"), (0.05, "#8d98a5"), (0.1, "#c3cbd4")):
        contour = [(x + 0.2 * math.cos(a * math.pi / 16), sol + hauteur, z + 0.36 * math.sin(a * math.pi / 16))
                   for a in range(32)]
        polygone(contour, couleur)
    ligne([(x, sol + 0.1, z - 0.24), (x, sol + 0.1, z - 0.1)], "#2a3139", 5)  # molette


def ecran_portable(centre, socle, sol, fond, legende):
    """Ordinateur portable ouvert, posé à la hauteur « socle » ; sa dalle est à la même place que celle d'ecran_reel."""
    x, bas, dessus = centre - LARGEUR_ECRAN / 2, sol + PIED, socle + 0.09
    boite(x, dessus, -0.05, LARGEUR_ECRAN, bas + HAUTEUR_ECRAN - dessus, 0.16, "#1f262e", "#11161b", "#4a5561")
    rectangle(x + 0.06, bas + 0.06, LARGEUR_ECRAN - 0.12, HAUTEUR_ECRAN - 0.12, 0.112, fond)
    texte_plan(centre, bas + 0.2, 0.113, legende, 0.17, ENCRE, 600, "middle")

    boite(x, socle, 0.11, LARGEUR_ECRAN, 0.09, PROFONDEUR_CLAVIER, "#8d98a5", "#77828f", "#c3cbd4")
    a_plat(x + 0.3, x + LARGEUR_ECRAN - 0.3, dessus, 0.14, 0.22, "#39424d")  # charnière
    touches(x + 0.2, LARGEUR_ECRAN - 0.4, dessus, 0.32, 0.19)
    a_plat(centre - 0.45, centre + 0.45, dessus, 1.34, 1.72, "#adb7c2", 'stroke="#77828f" stroke-width="2"')


def ecran_virtuel(centre, sol, couleur, couleur_foncee, legende):
    x, bas = centre - LARGEUR_ECRAN / 2, sol + PIED
    rectangle(x + 0.03, bas + 0.03, LARGEUR_ECRAN - 0.06, HAUTEUR_ECRAN - 0.06, 0.11, "#ffffff",
              f'fill-opacity="0.55" stroke="{couleur}" stroke-width="3" stroke-dasharray="11 8"')
    texte_plan(centre, bas + 0.2, 0.113, legende, 0.17, couleur_foncee, 600, "middle")


def zone(sol, couleur, couleur_foncee, rehausse=0.0, profondeur=1.5):
    """Socle et bandeau d'un seul tenant, sous et derrière les quatre écrans du poste."""
    boite(-6.3, sol + rehausse - 0.16, -0.7, 12.6, 0.16, profondeur, couleur, couleur_foncee, "#e3e8ee")
    rectangle(-6.2, sol + PIED - 0.16, 12.4, HAUTEUR_ECRAN + 0.32, -0.06, couleur,
              f'fill-opacity="0.28" stroke="{couleur}" stroke-width="5" stroke-linejoin="round"')


def titre_zone(x, y, lettre, couleur, composition):
    texte(x, y, f"Zone de travail de l’ordinateur {lettre}", 31, couleur, 700, "start")
    texte(x, y + 30, composition + ", côte à côte : la souris et les fenêtres y passent librement de l’un à l’autre",
          21, GRIS, 400, "start")


def deplacement(x1, x2, y, z):
    """Flèche du glisser, d'un écran à l'autre de la même zone."""
    ligne([(x1, y, z), (x2, y, z)], "#ffffff", 15)
    ligne([(x1, y, z), (x2, y, z)], ENCRE, 7, 'marker-end="url(#pointe_encre)"')


def pointeur(x, y, z, attributs=""):
    forme = ((0, 0), (0, -0.36), (0.085, -0.28), (0.14, -0.4), (0.195, -0.375), (0.14, -0.26), (0.25, -0.25))
    polygone([(x + a, y + b, z) for a, b in forme], "#ffffff", f'stroke="#111111" stroke-width="2.5" {attributs}')


def faisceau(x, couleur, image_vers_le_bas):
    """Volume clair entre la vraie fenêtre et son miroir, dans la même colonne, avec les deux flèches."""
    z = 0.13
    haut, bas = SOL_A + BAS_FENETRE, SOL_B + BAS_FENETRE + HAUTEUR_FENETRE
    polygone([(x, haut, z), (x + LARGEUR_FENETRE, haut, z), (x + LARGEUR_FENETRE, bas, z), (x, bas, z)], couleur,
             'fill-opacity="0.2"')
    haut, bas = SOL_A - 0.75, SOL_B + PIED + HAUTEUR_ECRAN + 0.3
    gauche, droite = x + 0.3, x + LARGEUR_FENETRE - 0.3
    y1, y2 = (haut, bas) if image_vers_le_bas else (bas, haut)
    ligne([(gauche, y1, z), (gauche, y2, z)], couleur, 9, f'marker-end="url(#pointe{couleur[1:]})"')
    ligne([(droite, y2, z), (droite, y1, z)], GRIS, 5, 'stroke-dasharray="4 11" marker-end="url(#pointe_grise)"')
    milieu = (haut + bas) / 2
    a, b = projeter((x - 0.1, milieu, z)), projeter((x + LARGEUR_FENETRE + 0.1, milieu, z))
    texte(a[0], a[1] + 8, "image", 24, couleur, 700, "end")
    texte(b[0], b[1] - 5, "souris", 21, GRIS, 600, "start")
    texte(b[0], b[1] + 20, "et clavier", 21, GRIS, 600, "start")


def dessiner():
    texte(LARGEUR / 2, 60, "Deux ordinateurs, un seul espace de travail", 42, ENCRE, 700)
    texte(LARGEUR / 2, 100, "Chaque ordinateur prolonge ses écrans réels par des écrans virtuels, "
          "à l’image des écrans de l’autre.", 24, GRIS)

    fenetre_a = COLONNES[3] + 0.08   # sur l'écran virtuel de A, et à la même place sur l'écran réel de B
    fenetre_b = COLONNES[1] - LARGEUR_FENETRE / 2

    zone(SOL_B, ORANGE, ORANGE_FONCE)
    for k in range(3):
        ecran_virtuel(COLONNES[k], SOL_B, ORANGE, ORANGE_FONCE, f"écran virtuel {k + 1}")
    ecran_reel(COLONNES[3], SOL_B, "#fdecd6", "écran réel de B")

    zone(SOL_A, BLEU, BLEU_FONCE)
    for k in range(3):
        ecran_reel(COLONNES[k], SOL_A, "#dbe9fa", f"écran réel {k + 1} de A")
    ecran_virtuel(COLONNES[3], SOL_A, BLEU, BLEU_FONCE, "écran virtuel")

    # Le titre de A est au-dessus de sa zone, celui de B sous la sienne : les faisceaux passent entre les deux
    x, y = projeter((-6.2, SOL_A + PIED + HAUTEUR_ECRAN + 0.16, -0.06))
    titre_zone(x, y - 48, "A", BLEU_FONCE, "3 écrans réels + 1 virtuel")
    x, y = projeter((-6.3, SOL_B - 0.16, 0.8))
    titre_zone(x, y + 62, "B", ORANGE_FONCE, "3 écrans virtuels + 1 réel")

    faisceau(fenetre_a, BLEU, True)
    faisceau(fenetre_b, ORANGE, False)

    # Fenêtre de A : glissée de l'écran réel 3 à l'écran virtuel, son miroir est sur l'écran de B
    y, z = SOL_A + BAS_FENETRE, 0.12
    milieu = HAUTEUR_FENETRE / 2
    depart(COLONNES[2] - 0.75, y, z, BLEU)
    fenetre(fenetre_a, y, z, "courbe", "Fenêtre de A")
    deplacement(COLONNES[2] + 0.3, fenetre_a - 0.12, y + milieu, z)
    fenetre(fenetre_a, SOL_B + BAS_FENETRE, z, "courbe", "Miroir", True)
    pointeur(fenetre_a + 0.86, SOL_B + BAS_FENETRE + 0.42, z)

    # Fenêtre de B : glissée de l'écran réel à l'écran virtuel 2, son miroir est sur l'écran 2 de A
    y = SOL_B + BAS_FENETRE
    depart(COLONNES[3] - 1.38, y, z, ORANGE)
    fenetre(fenetre_b, y, z, "paysage", "Fenêtre de B")
    deplacement(COLONNES[3] - 0.9, fenetre_b + LARGEUR_FENETRE + 0.12, y + milieu, z)
    fenetre(fenetre_b, SOL_A + BAS_FENETRE, z, "paysage", "Miroir", True)

    legende()


def legende():
    y = 1246
    sortie.append(f'<rect x="90" y="{y - 40}" width="1740" height="66" rx="12" fill="#ffffff" stroke="#cfd7e0"/>')
    sortie.append(f'<rect x="115" y="{y - 21}" width="46" height="28" fill="#e8edf3" stroke="#1f262e" '
                  'stroke-width="5"/>')
    texte(174, y + 1, "écran réel", 21, ENCRE, 400, "start")
    sortie.append(f'<rect x="300" y="{y - 21}" width="46" height="28" fill="#ffffff" '
                  f'stroke="{GRIS}" stroke-width="2.5" stroke-dasharray="7 5"/>')
    texte(359, y + 1, "écran virtuel, invisible", 21, ENCRE, 400, "start")
    sortie.append(f'<line x1="605" y1="{y - 7}" x2="648" y2="{y - 7}" stroke="{ENCRE}" stroke-width="6" '
                  'marker-end="url(#pointe_encre)"/>')
    texte(672, y + 1, "fenêtre déplacée à la souris", 21, ENCRE, 400, "start")
    texte(1805, y + 1, "Le miroir montre l’image de la vraie fenêtre, et lui renvoie la souris et le clavier.", 21,
          ENCRE, 600, "end")


def pointe(nom, couleur, taille):
    return (f'<marker id="{nom}" viewBox="0 0 10 10" refX="7" refY="5" markerWidth="{taille}" markerHeight="{taille}" '
            f'orient="auto"><path d="M0 0L10 5L0 10z" fill="{couleur}"/></marker>')


def assembler(contenu, hauteur=HAUTEUR, fond="url(#fond)"):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {LARGEUR} {hauteur}" width="{LARGEUR}" '
            f'height="{hauteur}" font-family="{POLICE}" role="img" '
            'aria-label="Les écrans réels et virtuels de chaque ordinateur forment une seule zone de travail ; le '
            'contenu des écrans virtuels est repris dans les fenêtres miroirs des écrans réels de l’autre">\n<defs>'
            '<linearGradient id="fond" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff"/>'
            '<stop offset="1" stop-color="#e9eef4"/></linearGradient>'
            + pointe("pointe" + BLEU[1:], BLEU, 3.6) + pointe("pointe" + ORANGE[1:], ORANGE, 3.6)
            + pointe("pointe_grise", GRIS, 5) + pointe("pointe_encre", ENCRE, 3.8)
            + f'</defs>\n<rect width="{LARGEUR}" height="{hauteur}" fill="{fond}"/>\n' + "\n".join(contenu)
            + "\n</svg>\n")


if __name__ == "__main__":
    dessiner()
    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as fichier:
        fichier.write(assembler(sortie))
