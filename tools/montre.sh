#!/bin/sh
# Lance tools/montre.py avec le Python d'ESP-IDF (pyserial déjà installé).
# ESP-IDF est cherché dans $IDF_PATH, sinon dans ~/esp/esp-idf-v5.5.5.
IDF="${IDF_PATH:-$HOME/esp/esp-idf-v5.5.5}"
[ -f "$IDF/export.sh" ] || { echo "ESP-IDF introuvable dans $IDF (voir README.md, « Compiler »)"; exit 1; }
. "$IDF/export.sh" > /dev/null 2>&1
exec python3 "$(dirname "$0")/montre.py" "$@"
