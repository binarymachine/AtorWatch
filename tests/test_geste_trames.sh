#!/bin/sh
# Essais sur le Mac (geste du poignet ; trames manquées d'AtorSpeed),
# puis relecture du code : plus de sommeil profond automatique.
set -e
cd "$(dirname "$0")/.."
d=$(mktemp -d)
c++ -std=c++17 -Wall -Wextra -O1 -o "$d/test_geste_trames" tests/test_geste_trames.cpp components/montre/geste_poignet.cpp \
    components/montre/suivi_trames.cpp
"$d/test_geste_trames"
rm -rf "$d"

# Motifs simples (grep -F), erreurs de grep visibles, avec un contrôle positif d'abord.
bons=0
echecs=0
present() {   # present <fichier> <texte> <message>
    if grep -F -q -- "$2" "$1"; then bons=$((bons + 1)); else echo "ÉCHEC : $3"; echecs=$((echecs + 1)); fi
}
absent() {    # absent <fichier> <texte> <message>
    if grep -F -q -- "$2" "$1"; then echo "ÉCHEC : $3"; echecs=$((echecs + 1)); else bons=$((bons + 1)); fi
}
V=components/montre/montre_veille.cpp
R=components/Settings/ui/DisplayPage.cpp
D=components/montre/montre_debug.cpp
present "$R" "Heure par Internet" "contrôle positif : la page des Réglages est bien lue"
present "$V" "constexpr bool SOMMEIL_PROFOND_DEFAUT = false;" "SOMMEIL_PROFOND_DEFAUT doit valoir false"
present "$V" "s_sommeil_actif = SOMMEIL_PROFOND_DEFAUT;" "au démarrage, le sommeil profond automatique doit être à l'arrêt"
absent "$V" "\"sommeil_on\"" "la clé NVS sommeil_on ne doit plus être lue ni écrite"
absent "$V" "nvs_set_u16(h, \"sommeil_min\"" "le délai de l'essai ne doit plus être écrit en NVS"
absent "$R" "lv_label_set_text(title7, \"Sommeil profond\")" "interrupteur « Sommeil profond » encore dans les Réglages"
absent "$R" "\"Sommeil profond après\"" "ligne « Sommeil profond après » encore dans les Réglages"
absent "$R" "definir_sommeil_profond" "les Réglages ne doivent plus régler le sommeil profond"
absent "$R" "seuls PWR et BOOT rallument" "texte du sommeil profond encore à l'écran"
present "$V" "void entrer_sommeil_profond(uint32_t minuterie_s)" "le code du sommeil profond doit rester (essais)"
present "$D" "est(\"essai_profond\")" "la commande USB essai_profond doit rester"
present "$D" "ESSAI, non garde" "« sommeil marche » doit se présenter comme un essai"
echo "Relecture du code : $((bons + echecs)) essais, $echecs échec(s)"
[ "$echecs" -eq 0 ]
