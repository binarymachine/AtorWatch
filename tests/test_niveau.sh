#!/bin/sh
# Essais sur le Mac (niveau à bulle : angles à plat et sur la tranche, signes, bascule de
# mode, zéro, lissage, « de niveau », mesures invalides, bulle, fermeture faute d'activité).
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_niveau" tests/test_niveau.cpp components/montre/niveau_calcul.cpp
"$d/test_niveau"
rm -rf "$d"
