#!/usr/bin/env python3
# Convertit une police TTF (ici DSEG, licence SIL OFL 1.1) en police C pour LVGL 9
# (format lv_font_fmt_txt, 4 bits par pixel, sans compression).
# Remplace lv_font_conv (qui demande Node.js) : seul Pillow est nécessaire.
#
# Usage : python3 dseg_vers_lvgl.py <police.ttf> <taille_px> <caracteres> <nom_c> <sortie.c>
import sys
from PIL import Image, ImageDraw, ImageFont


def main():
    ttf, size, chars, name, out = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4], sys.argv[5]
    chars = sorted(set(chars), key=ord)
    font = ImageFont.truetype(ttf, size)
    ascent, descent = font.getmetrics()
    pad = size  # marge autour du glyphe (italique)
    bitmap = []
    glyphs = []
    for ch in chars:
        img = Image.new("L", (size * 3, size * 3), 0)
        d = ImageDraw.Draw(img)
        base_y = pad + ascent
        d.text((pad, base_y), ch, font=font, fill=255, anchor="ls")
        adv = font.getlength(ch)
        box = img.getbbox()
        if box is None:
            glyphs.append(dict(ch=ch, idx=len(bitmap), adv=adv, w=0, h=0, x=0, y=0))
            continue
        x0, y0, x1, y1 = box
        w, h = x1 - x0, y1 - y0
        bits = []
        for yy in range(y0, y1):
            for xx in range(x0, x1):
                bits.append(img.getpixel((xx, yy)) >> 4)
        if len(bits) % 2:
            bits.append(0)
        idx = len(bitmap)
        for i in range(0, len(bits), 2):
            bitmap.append((bits[i] << 4) | bits[i + 1])
        glyphs.append(dict(ch=ch, idx=idx, adv=adv, w=w, h=h, x=x0 - pad, y=base_y - y1))

    o = []
    o.append("/* Police générée par tools/dseg_vers_lvgl.py */")
    o.append("/* Source : %s, %d px, 4 bpp. Police DSEG (c) keshikan, SIL OFL 1.1 (DSEG-LICENSE.txt) */" % (ttf.split('/')[-1], size))
    o.append('#include "lvgl.h"\n')
    o.append("static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {")
    for i in range(0, len(bitmap), 24):
        o.append("    " + ", ".join("0x%02x" % b for b in bitmap[i:i + 24]) + ",")
    if not bitmap:
        o.append("    0x00,")
    o.append("};\n")
    o.append("static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {")
    o.append("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},")
    for g in glyphs:
        o.append("    {.bitmap_index = %d, .adv_w = %d, .box_w = %d, .box_h = %d, .ofs_x = %d, .ofs_y = %d}, /* %r */"
                 % (g["idx"], int(round(g["adv"] * 16)), g["w"], g["h"], g["x"], g["y"], g["ch"]))
    o.append("};\n")
    o.append("static const uint16_t unicode_list[] = {")
    first = ord(chars[0])
    o.append("    " + ", ".join("0x%x" % (ord(c) - first) for c in chars) + ",")
    o.append("};\n")
    o.append("static const lv_font_fmt_txt_cmap_t cmaps[] = {")
    o.append("    {.range_start = %d, .range_length = %d, .glyph_id_start = 1, .unicode_list = unicode_list,"
             " .glyph_id_ofs_list = NULL, .list_length = %d, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY},"
             % (first, ord(chars[-1]) - first + 1, len(chars)))
    o.append("};\n")
    o.append("static const lv_font_fmt_txt_dsc_t font_dsc = {")
    o.append("    .glyph_bitmap = glyph_bitmap, .glyph_dsc = glyph_dsc, .cmaps = cmaps, .kern_dsc = NULL,")
    o.append("    .kern_scale = 0, .cmap_num = 1, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,")
    o.append("};\n")
    o.append("const lv_font_t %s = {" % name)
    o.append("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,")
    o.append("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,")
    o.append("    .line_height = %d," % (ascent + descent))
    o.append("    .base_line = %d," % descent)
    o.append("    .subpx = LV_FONT_SUBPX_NONE,")
    o.append("    .underline_position = -2, .underline_thickness = 1,")
    o.append("    .dsc = &font_dsc, .fallback = NULL, .user_data = NULL,")
    o.append("};")
    open(out, "w").write("\n".join(o) + "\n")
    print("%s : %d glyphes, %d octets" % (name, len(glyphs), len(bitmap)))


if __name__ == "__main__":
    main()
