#!/usr/bin/env python3
# Image de décor du jeu « Un petit bond » (l'astronaute sur la Lune) : la Terre au loin (disque bleu,
# terres vertes), dessinée 8 fois plus grande puis réduite (bords lisses), fond transparent.
# Sortie : components/montre/images/src/jeu-decor-terre.png (46 x 46), convertie en C par tools/jeu_images.sh.
# Exemple : python3 tools/jeu_decor.py
import os
from PIL import Image, ImageDraw

S = 8
TAILLE = 46
BLEU, VERT = (54, 120, 214, 255), (86, 170, 110, 255)


def terre():
    n = TAILLE * S
    im = Image.new('RGBA', (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    boite = [0, 0, n - 1, n - 1]
    d.ellipse(boite, fill=BLEU)
    d.pieslice(boite, 200, 320, fill=VERT)                     # terres du haut
    d.ellipse([18 * S, 18 * S, 34 * S, 30 * S], fill=VERT)     # île au milieu
    return im.resize((TAILLE, TAILLE), Image.LANCZOS)


if __name__ == '__main__':
    racine = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
    sortie = os.path.join(racine, 'components', 'montre', 'images', 'src', 'jeu-decor-terre.png')
    terre().save(sortie)
    print('fait :', os.path.normpath(sortie))
