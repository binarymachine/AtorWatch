#!/bin/sh
# Essais sur le Mac (calibrage du niveau à bulle : méthode du demi-tour à plat et sur
# chaque bord, un calibrage par position, sans demi-tour, refus, « pas calibré », zéro relatif).
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_niveau_calibrage" tests/test_niveau_calibrage.cpp components/montre/niveau_calcul.cpp
"$d/test_niveau_calibrage"
rm -rf "$d"
