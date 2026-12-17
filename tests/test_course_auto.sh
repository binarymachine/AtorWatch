#!/bin/sh
# Essais sur le Mac (jeu « Course » : position latérale de la Clio, vitesse latérale
# maximale, bords ; accidents (même voie, voie d'à côté, de côté, marge) ; vitesse qui monte et
# plafonne ; score et voitures doublées ; trafic : au plus 3 voitures, jamais trois voies fermées, temps
# de changer de voie garanti à la vitesse minimale et maximale ; hasard reproductible ; pilote
# automatique (tours de 33 et 100 ms, décisions toutes les 300 ms) ; sans conduire : accident).
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_course_auto" tests/test_course_auto.cpp components/montre/course_auto.cpp \
    components/montre/jeu_course.cpp
"$d/test_course_auto"
rm -rf "$d"
