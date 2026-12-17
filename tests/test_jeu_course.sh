#!/bin/sh
# Essais sur le Mac (« Un petit bond », course à obstacles : saut, collisions, obstacles franchissables, vitesse,
# hasard reproductible, détecteur du coup de poignet).
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_jeu_course" tests/test_jeu_course.cpp components/montre/jeu_course.cpp
"$d/test_jeu_course"
rm -rf "$d"
