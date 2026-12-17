#!/usr/bin/env python3
# Aperçu de l'écran du jeu « Un petit bond » (410 x 502) tel que le programme le dessine.
# Les positions, tailles et couleurs sont LUES dans components/montre/montre_jeu.cpp (constantes, étoiles,
# marques du sol, Terre) : l'aperçu suit le code. Images : components/montre/images/src/jeu-*.png ; polices :
# components/montre/fonts/ (TTF d'où viennent les polices C). Le lissage des bords et le placement exact des
# lettres peuvent différer de quelques pixels de LVGL ; les coins arrondis sont ceux de la vitre.
# Exemple : python3 tools/jeu_apercu.py <dossier de sortie>
#   écrit apercu-ecran.png (partie en cours : astronaute en plein saut, un rocher et un cristal)
#   et apercu-ecran-pret.png (écran « Prêt » : étoiles de la bande des textes cachées).
import os
import re
import sys
from PIL import Image, ImageDraw, ImageFont

RACINE = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
SRC = os.path.join(RACINE, 'components', 'montre', 'images', 'src')
POLICES = os.path.join(RACINE, 'components', 'montre', 'fonts')
L, H = 410, 502          # BSP_LCD_H_RES x BSP_LCD_V_RES
S = 8                    # petits objets dessinés 8 fois plus grands puis réduits (bords lissés comme LVGL)

code = open(os.path.join(RACINE, 'components', 'montre', 'montre_jeu.cpp'), encoding='utf-8').read()


def const(nom):
    """Valeur d'une constante « constexpr … NOM = expr; » (expressions simples avec d'autres constantes)."""
    m = re.search(r'constexpr\s+\w+\s+%s\s*=\s*([^;]+);' % nom, code)
    if not m:
        raise SystemExit('constante introuvable : ' + nom)
    expr = re.sub(r'//.*', '', m.group(1)).strip()
    if expr == 'BSP_LCD_H_RES':
        return L
    expr = re.sub(r'\b(\d+)\.\d*f\b', r'\1', expr)
    noms = {n: const(n) for n in re.findall(r'\b[A-Z][A-Z_0-9]+\b', expr)}
    return eval(expr, {}, noms)


def tableau(nom):
    """Lignes « {a, b, c} » du tableau constexpr NOM[] (valeurs évaluées avec les constantes)."""
    m = re.search(r'constexpr\s+\w+\s+%s\[\]\s*=\s*\{(.*?)\n\};' % nom, code, re.S)
    if not m:
        raise SystemExit('tableau introuvable : ' + nom)
    lignes = []
    for t in re.findall(r'\{([^{}]+)\}', m.group(1)):
        vals = []
        for v in t.split(','):
            v = v.strip()
            noms = {n: const(n) for n in re.findall(r'\b[A-Z][A-Z_0-9]+\b', v)}
            vals.append(eval(v, {}, noms))
        lignes.append(vals)
    return lignes


def couleur(nom):
    v = const(nom)
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255, 255)


def petit_rect(fond, x, y, l, h, c, rayon):
    """Rectangle LVGL (rayon 0, n px ou cercle) posé sur l'image, bords lissés."""
    t = Image.new('RGBA', (l * S, h * S), (0, 0, 0, 0))
    r = min(l, h) / 2 if rayon == 'cercle' else rayon
    ImageDraw.Draw(t).rounded_rectangle([0, 0, l * S - 1, h * S - 1], radius=r * S, fill=c)
    fond.alpha_composite(t.resize((l, h), Image.LANCZOS), (x, y))


def lignes_coupees(d, texte, police, largeur):
    """Coupure aux mots comme LV_LABEL_LONG_WRAP (largeur du label)."""
    sortie = []
    for para in texte.split('\n'):
        ligne = ''
        for mot in para.split(' '):
            essai = mot if not ligne else ligne + ' ' + mot
            if d.textlength(essai, font=police) <= largeur or not ligne:
                ligne = essai
            else:
                sortie.append(ligne)
                ligne = mot
        sortie.append(ligne)
    return sortie


def texte(d, y, chaine, police, hauteur_ligne, base_ligne, c, marge, largeur):
    """Label LVGL centré de largeur L - 2 x MARGE : ligne de base à y + hauteur de ligne - base_line."""
    for k, ligne in enumerate(lignes_coupees(d, chaine, police, largeur)):
        w = d.textlength(ligne, font=police)
        d.text((marge + (largeur - w) / 2, y + k * hauteur_ligne + hauteur_ligne - base_ligne), ligne,
               font=police, fill=c, anchor='ls')


def ecran(etat, score, record, saut_px=74, obstacles=((150, 1), (306, 2))):
    MARGE, SOL_Y = const('MARGE'), const('SOL_Y')
    e = Image.new('RGBA', (L, H), (0, 0, 0, 255))
    d = ImageDraw.Draw(e)
    # Étoiles (cachées dans la bande des textes hors jeu, comme afficher()).
    haut, bas = const('TEXTES_HAUT'), const('TEXTES_BAS')
    for x, y, r in tableau('ETOILES'):
        if etat != 'jeu' and y + r >= haut and y - r <= bas:
            continue
        n = 2 * r + 1
        petit_rect(e, x - r, y - r, n, n, couleur('C_ETOILE_VIVE' if r > 1 else 'C_ETOILE'), 'cercle' if r > 1 else 1)
    terre = Image.open(os.path.join(SRC, 'jeu-decor-terre.png')).convert('RGBA')
    e.alpha_composite(terre, (const('TERRE_X'), const('TERRE_Y')))
    # Sol et marques (distance 0).
    d.rectangle([MARGE, SOL_Y, L - MARGE - 1, SOL_Y + const('SOL_EPAISSEUR') - 1], fill=couleur('C_SOL'))
    for depart, l, h, y in tableau('MARQUES'):
        d.rectangle([MARGE + depart, y, MARGE + depart + l - 1, y + h - 1], fill=couleur('C_MARQUE'))
    # Obstacles et personnage.
    if etat == 'jeu':
        for x, t in obstacles:
            o = Image.open(os.path.join(SRC, 'jeu-obstacle-%d.png' % t)).convert('RGBA')
            e.alpha_composite(o, (x, SOL_Y - o.height))
        p = Image.open(os.path.join(SRC, 'jeu-perso-saut.png')).convert('RGBA')
        e.alpha_composite(p, (const('PERSO_X'), SOL_Y - p.height - saut_px))
    else:
        p = Image.open(os.path.join(SRC, 'jeu-perso-course2.png')).convert('RGBA')
        e.alpha_composite(p, (const('PERSO_X'), SOL_Y - p.height))
    # Textes (polices des fichiers C : dseg7_40 et montserrat_fr_22 / _28, hauteurs de ligne relevées).
    seg = ImageFont.truetype(os.path.join(POLICES, 'DSEG7Classic-BoldItalic.ttf'), 40)
    m22 = ImageFont.truetype(os.path.join(POLICES, 'Montserrat-Medium.ttf'), 22)
    m28 = ImageFont.truetype(os.path.join(POLICES, 'Montserrat-Medium.ttf'), 28)
    lg = L - 2 * MARGE
    texte(d, const('SCORE_Y'), '%d' % score, seg, 40, 0, couleur('C_SCORE'), MARGE, lg)
    if etat == 'pret':
        texte(d, const('TITRE_Y'), 'Prêt', m28, 36, 8, couleur('C_TITRE'), MARGE, lg)
        texte(d, const('MESSAGE_Y'), 'Coup de poignet ou touche pour commencer', m22, 28, 6, couleur('C_TEXTE'), MARGE, lg)
    texte(d, const('RECORD_Y'), 'Record %d' % record, m22, 28, 6, couleur('C_TEXTE'), MARGE, lg)
    texte(d, const('AIDE_Y'), 'Coup de poignet pour sauter', m22, 28, 6, couleur('C_AIDE'), MARGE, lg)
    # Coins arrondis de la vitre.
    m = Image.new('L', (L * 4, H * 4), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, L * 4, H * 4], radius=58 * 4, fill=255)
    e.putalpha(m.resize((L, H), Image.LANCZOS))
    return e


if __name__ == '__main__':
    sortie = sys.argv[1]
    os.makedirs(sortie, exist_ok=True)
    ecran('jeu', 128, 342).save(os.path.join(sortie, 'apercu-ecran.png'))
    ecran('pret', 0, 342).save(os.path.join(sortie, 'apercu-ecran-pret.png'))
    print('fait :', sortie)
