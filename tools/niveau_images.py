#!/usr/bin/env python3
"""Icône du niveau à bulle (dessinée par ce script) et grande police de son angle.
 - components/montre/images/src/niveau-icone.png (112 × 112 : carré arrondi sombre, cercle, mire,
   bulle verte un peu décentrée), convertie en C : components/montre/images/img_app_niveau.c ;
 - components/montre/fonts/montserrat_niv_72.c : Montserrat Medium 72 px, chiffres, « , », « - », « + »,
   « ° » et l'espace seulement (angle sur la tranche), par tools/dseg_vers_lvgl.py.
Pour une autre icône : remplacer le PNG (même nom), puis relancer ce script avec --sans-dessin.
Exemple : python3 tools/niveau_images.py"""
import os
import subprocess
import sys
from PIL import Image, ImageDraw

RACINE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SRC = os.path.join(RACINE, "components", "montre", "images", "src")
IMAGES = os.path.join(RACINE, "components", "montre", "images")
POLICES = os.path.join(RACINE, "components", "montre", "fonts")
OUTILS = os.path.dirname(os.path.abspath(__file__))
F = 4   # dessin 4 fois plus grand puis réduit (bords adoucis)

FOND = (22, 26, 30, 255)
CERCLE = (200, 205, 210, 255)
MIRE = (95, 100, 108, 255)
BULLE = (60, 210, 90, 255)
REFLET = (175, 245, 190, 255)


def cercle(d, cx, cy, r, **kw):
    d.ellipse([(cx - r) * F, (cy - r) * F, (cx + r) * F, (cy + r) * F], **kw)


def icone():
    img = Image.new("RGBA", (112 * F, 112 * F), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, 112 * F - 1, 112 * F - 1], radius=26 * F, fill=FOND)
    c = 56
    d.line([(c - 38) * F, c * F, (c + 38) * F, c * F], fill=MIRE, width=2 * F)
    d.line([c * F, (c - 38) * F, c * F, (c + 38) * F], fill=MIRE, width=2 * F)
    cercle(d, c, c, 15, outline=MIRE, width=2 * F)
    cercle(d, c, c, 40, outline=CERCLE, width=4 * F)
    bx, by = c + 9, c - 7
    cercle(d, bx, by, 12, fill=BULLE)
    cercle(d, bx - 4, by - 4, 3.5, fill=REFLET)
    chemin = os.path.join(SRC, "niveau-icone.png")
    img.resize((112, 112), Image.LANCZOS).save(chemin)
    print("écrit", chemin)


def convertir():
    subprocess.check_call([sys.executable, os.path.join(OUTILS, "png_vers_lvgl.py"),
                           os.path.join(SRC, "niveau-icone.png"), "112", "img_app_niveau",
                           os.path.join(IMAGES, "img_app_niveau.c")])
    print("écrit", os.path.join(IMAGES, "img_app_niveau.c"))


def police():
    sortie = os.path.join(POLICES, "montserrat_niv_72.c")
    subprocess.check_call([sys.executable, os.path.join(OUTILS, "dseg_vers_lvgl.py"),
                           os.path.join(POLICES, "Montserrat-Medium.ttf"), "72", "0123456789,-+° ",
                           "montserrat_niv_72", sortie])
    # dseg_vers_lvgl.py écrit la licence de DSEG : celle de Montserrat ici.
    with open(sortie) as f:
        lignes = f.read().split("\n")
    lignes[1] = "/* Source : Montserrat-Medium.ttf, 72 px, 4 bpp. Police Montserrat, SIL OFL 1.1 (Montserrat-OFL.txt) ; tools/niveau_images.py */"
    with open(sortie, "w") as f:
        f.write("\n".join(lignes))


def main():
    if "--sans-dessin" not in sys.argv:
        icone()
    convertir()
    police()


if __name__ == "__main__":
    main()
