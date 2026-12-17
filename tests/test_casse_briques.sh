#!/bin/sh
# Essais sur le Mac (casse-briques : rebonds sur les murs, le plafond, la raquette et les
# briques, pas de traversée à la vitesse maximale, angles bornés, vies, niveaux, vitesse, hasard
# reproductible, joueur de démonstration ; commande par l'inclinaison : sens, neutre, zone morte,
# saturation, lissage, inversion, mesures invalides).
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_casse_briques" tests/test_casse_briques.cpp components/montre/casse_briques.cpp \
    components/montre/inclinaison_jeu.cpp components/montre/jeu_course.cpp
"$d/test_casse_briques"
rm -rf "$d"
