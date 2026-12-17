#!/usr/bin/env python3
"""Convertit une image PNG en image C pour LVGL 9 (ARGB8888), sans la redessiner.
Exemple : python3 tools/png_vers_lvgl.py source.png 112 img_app_atorspeed sortie.c
Taille « LxH » pour une image qui n'est pas carrée (ex. 84x48) ; un seul nombre = carrée."""
import sys
from PIL import Image

src, taille, nom, sortie = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
if "x" in taille:
    largeur, hauteur = (int(v) for v in taille.split("x", 1))
else:
    largeur = hauteur = int(taille)
img = Image.open(src).convert("RGBA")
if img.size != (largeur, hauteur):
    img = img.resize((largeur, hauteur), Image.LANCZOS)
octets = []
for r, g, b, a in img.getdata():
    octets += [b, g, r, a]          # ordre mémoire LVGL : B, G, R, A
lignes = []
for i in range(0, len(octets), 24):
    lignes.append("    " + ", ".join("0x%02x" % o for o in octets[i:i + 24]) + ",")
with open(sortie, "w") as f:
    f.write("/* Image convertie par tools/png_vers_lvgl.py depuis %s */\n" % src.split("/")[-1])
    f.write('#include "lvgl.h"\n\n')
    f.write("static LV_ATTRIBUTE_LARGE_CONST const uint8_t %s_map[] = {\n%s\n};\n\n" % (nom, "\n".join(lignes)))
    f.write("const lv_image_dsc_t %s = {\n" % nom)
    f.write("    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = %d, .h = %d, .stride = %d},\n" % (largeur, hauteur, largeur * 4))
    f.write("    .data_size = %d,\n    .data = %s_map,\n};\n" % (len(octets), nom))
