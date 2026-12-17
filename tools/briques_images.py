#!/usr/bin/env python3
"""Icône du casse-briques, dessinée par ce script.
 - components/montre/images/src/briques-icone.png (112 × 112 : carré arrondi sombre, trois rangées de
   briques de couleur dont une entamée, une balle claire, une raquette), convertie en C :
   components/montre/images/img_app_briques.c (tools/png_vers_lvgl.py).
Pour une autre icône : remplacer le PNG (même nom), puis relancer ce script avec --sans-dessin.
Exemple : python3 tools/briques_images.py"""
import os
import subprocess
import sys
from PIL import Image, ImageDraw

RACINE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SRC = os.path.join(RACINE, "components", "montre", "images", "src")
IMAGES = os.path.join(RACINE, "components", "montre", "images")
OUTILS = os.path.dirname(os.path.abspath(__file__))
F = 4   # dessin 4 fois plus grand puis réduit (bords adoucis)

FOND = (22, 26, 30, 255)
# Mêmes couleurs que les rangées du jeu (montre_briques.cpp, COULEURS).
RANGEES = [(229, 72, 77, 255), (240, 140, 46, 255), (242, 201, 76, 255)]
BALLE = (240, 240, 240, 255)
RAQUETTE = (200, 205, 210, 255)


def rect(d, x, y, l, h, r, couleur):
    d.rounded_rectangle([x * F, y * F, (x + l) * F - 1, (y + h) * F - 1], radius=r * F, fill=couleur)


def icone():
    img = Image.new("RGBA", (112 * F, 112 * F), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, 112 * F - 1, 112 * F - 1], radius=26 * F, fill=FOND)
    # Briques : 4 colonnes × 3 rangées, deux briques déjà cassées.
    l, h, ex, ey = 18, 9, 4, 4
    x0 = (112 - (4 * l + 3 * ex)) // 2
    y0 = 24
    cassees = {(2, 2), (3, 1)}
    for r, couleur in enumerate(RANGEES):
        for c in range(4):
            if (c, r) in cassees:
                continue
            rect(d, x0 + c * (l + ex), y0 + r * (h + ey), l, h, 2.5, couleur)
    # Balle et raquette.
    bx, by, br = 70, 70, 5
    d.ellipse([(bx - br) * F, (by - br) * F, (bx + br) * F, (by + br) * F], fill=BALLE)
    rect(d, 38, 84, 36, 7, 3.5, RAQUETTE)
    chemin = os.path.join(SRC, "briques-icone.png")
    img.resize((112, 112), Image.LANCZOS).save(chemin)
    print("écrit", chemin)


def convertir():
    subprocess.check_call([sys.executable, os.path.join(OUTILS, "png_vers_lvgl.py"),
                           os.path.join(SRC, "briques-icone.png"), "112", "img_app_briques",
                           os.path.join(IMAGES, "img_app_briques.c")])
    print("écrit", os.path.join(IMAGES, "img_app_briques.c"))


def main():
    if "--sans-dessin" not in sys.argv:
        icone()
    convertir()


if __name__ == "__main__":
    main()
