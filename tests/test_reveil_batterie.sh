#!/bin/sh
# Essais sur le Mac (réveil par double appui, pourcentage selon la tension).
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_reveil_batterie" tests/test_reveil_batterie.cpp \
    components/montre/reveil_ecran.cpp components/system_status/batterie_calcul.cpp
"$d/test_reveil_batterie"
rm -rf "$d"
