#!/usr/bin/env python3
"""Parler à la montre par le câble USB (outil de contrôle).

Exemples (avec le Python d'ESP-IDF, qui a pyserial) :
  sh tools/montre.sh etat
  sh tools/montre.sh capture captures/cadran.png
  sh tools/montre.sh mettre_a_l_heure  # heure du Mac -> montre (et sa RTC)
  sh tools/montre.sh "style lcd"
  sh tools/montre.sh suite batterie capture=b.png   # plusieurs commandes d'un coup
  sh tools/montre.sh suite eteindre lire=3 veille     # lire=N : attendre N s en écrivant le journal
  sh tools/montre.sh journal 20        # lit le journal pendant 20 s
  sh tools/montre.sh demarrage 30      # redémarre la montre et lit le journal 30 s
  sh tools/montre.sh "geste lire 30"   # 30 mesures du capteur de mouvement (attente allongée)

Le port s'ouvre avec DTR actif et RTS inactif : la montre ne redémarre pas.
L'image est écrite en PNG sans bibliothèque extérieure (zlib + struct).
"""
import base64
import glob
import os
import struct
import sys
import time
import zlib

import serial


def trouver_port():
    # MONTRE_PORT force le port ; sinon : macOS (/dev/cu.usbmodem*), puis Linux (/dev/ttyACM*)
    if os.environ.get("MONTRE_PORT"):
        return os.environ["MONTRE_PORT"]
    ports = sorted(glob.glob("/dev/cu.usbmodem*")) + sorted(glob.glob("/dev/ttyACM*"))
    if not ports:
        sys.exit("Montre introuvable : aucun /dev/cu.usbmodem* ni /dev/ttyACM* (ou MONTRE_PORT=...)")
    return ports[0]


def ouvrir(port, redemarrer=False):
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.2
    # USB-Serial/JTAG : la puce redémarre si RTS est actif quand DTR ne l'est pas.
    # On garde DTR actif et RTS inactif (appliqués dans cet ordre à l'ouverture).
    s.dtr = not redemarrer   # DTR inactif + RTS actif à l'ouverture = redémarrage voulu
    s.rts = False
    s.open()
    return s


def ecrire_png(chemin, largeur, hauteur, pixels565):
    lignes = bytearray()
    for y in range(hauteur):
        lignes.append(0)
        for x in range(largeur):
            p = pixels565[y * largeur + x]
            r = (p >> 11) & 0x1F
            g = (p >> 5) & 0x3F
            b = p & 0x1F
            lignes += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))

    def bloc(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(chemin, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(bloc(b"IHDR", struct.pack(">IIBBBBB", largeur, hauteur, 8, 2, 0, 0, 0)))
        f.write(bloc(b"IDAT", zlib.compress(bytes(lignes), 9)))
        f.write(bloc(b"IEND", b""))


def commande(s, texte, attente=1.5):
    s.reset_input_buffer()
    s.write((texte + "\n").encode())
    s.flush()
    fin = time.time() + attente
    sortie = b""
    while time.time() < fin:
        sortie += s.read(4096)
    return sortie.decode("utf-8", "replace")


def capture(s, chemin):
    s.reset_input_buffer()
    s.write(b"capture\n")
    s.flush()
    tampon = b""
    debut = time.time()
    while b"=== FIN CAPTURE" not in tampon:
        tampon += s.read(65536)
        if time.time() - debut > 60:
            sys.exit("Capture : pas de fin reçue\n" + tampon[-500:].decode("utf-8", "replace"))
        if b"ERREUR capture" in tampon:
            sys.exit(tampon.decode("utf-8", "replace"))
    texte = tampon.decode("ascii", "replace")
    entete = texte.index("=== CAPTURE ")
    l, h = [int(v) for v in texte[entete:].split("\n", 1)[0].split()[2:4]]
    corps = texte[entete:].split("\n", 1)[1]
    corps = corps[: corps.index("=== FIN CAPTURE")]
    donnees = base64.b64decode("".join(ligne.strip() for ligne in corps.splitlines()
                                       if ligne.strip() and not ligne.startswith("I (")))
    pixels = []
    for i in range(0, len(donnees) - 3, 4):
        n, p = struct.unpack("<HH", donnees[i:i + 4])
        pixels.extend([p] * n)
    if len(pixels) != l * h:
        sys.exit("Capture incomplète : %d pixels au lieu de %d" % (len(pixels), l * h))
    ecrire_png(chemin, l, h, pixels)
    print("Capture %dx%d écrite : %s (%.1f s)" % (l, h, chemin, time.time() - debut))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    port = trouver_port()
    s = ouvrir(port, redemarrer=sys.argv[1] == "demarrage")
    try:
        if sys.argv[1] == "suite":
            # plusieurs commandes dans la même connexion : "batterie" "capture=x.png" "pause=1"
            for c in sys.argv[2:]:
                if c.startswith("capture="):
                    capture(s, c.split("=", 1)[1])
                elif c.startswith("pause="):
                    time.sleep(float(c.split("=", 1)[1]))
                elif c.startswith("lire="):
                    # Comme pause=, mais en écrivant le journal reçu pendant l'attente
                    fin = time.time() + float(c.split("=", 1)[1])
                    while time.time() < fin:
                        d = s.read(4096)
                        if d:
                            sys.stdout.write(d.decode("utf-8", "replace"))
                            sys.stdout.flush()
                else:
                    print(commande(s, c, 0.8))
        elif sys.argv[1] == "capture":
            capture(s, sys.argv[2] if len(sys.argv) > 2 else "capture.png")
        elif sys.argv[1] == "mettre_a_l_heure":
            print(commande(s, "heure %d" % int(time.time())))
        elif sys.argv[1] in ("journal", "demarrage"):
            duree = float(sys.argv[2]) if len(sys.argv) > 2 else 10
            fin = time.time() + duree
            while time.time() < fin:
                d = s.read(4096)
                if d:
                    sys.stdout.write(d.decode("utf-8", "replace"))
                    sys.stdout.flush()
        else:
            texte = " ".join(sys.argv[1:])
            attente = 1.5
            if texte.startswith("geste lire"):
                # une mesure toutes les 100 ms
                mots = texte.split()
                n = int(mots[2]) if len(mots) > 2 and mots[2].isdigit() else 10
                attente = 1.5 + 0.12 * n
            elif texte.startswith("jeu trace"):
                # une mesure toutes les 10 ms
                mots = texte.split()
                n = int(mots[2]) if len(mots) > 2 and mots[2].isdigit() else 0
                attente = 2.0 + 0.012 * n
            print(commande(s, texte, attente))
    finally:
        s.close()


if __name__ == "__main__":
    main()
