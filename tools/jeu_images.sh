#!/bin/sh
# Reconvertit en C (ARGB8888, LVGL 9) toutes les images du jeu « Un petit bond ».
# Sources : components/montre/images/src/jeu-*.png (l'astronaute, les obstacles et l'icône : dessins faits
# par programme, fournis tels quels ; le programme qui les a dessinés n'est pas dans ce dépôt) ;
# sorties : components/montre/images/img_jeu_*.c et img_app_jeu.c (dans CMakeLists.txt du composant).
# Le programme lit largeur et hauteur dans l'en-tête des images : une autre taille ici suffit (puis compiler).
# Exemple : sh tools/jeu_images.sh
set -e
cd "$(dirname "$0")/.."
S=components/montre/images/src
D=components/montre/images
conv() {   # conv <png> <taille LxH> <nom C>
    python3 tools/png_vers_lvgl.py "$S/$1" "$2" "$3" "$D/$3.c"
    echo "$1 ($2) -> $D/$3.c"
}
conv jeu-perso-course1.png 72x72 img_jeu_perso_course1
conv jeu-perso-course2.png 72x72 img_jeu_perso_course2
conv jeu-perso-saut.png 72x72 img_jeu_perso_saut
conv jeu-perso-chute.png 72x72 img_jeu_perso_chute
conv jeu-obstacle-1.png 36x48 img_jeu_obstacle_1
conv jeu-obstacle-2.png 48x72 img_jeu_obstacle_2
conv jeu-obstacle-3.png 84x48 img_jeu_obstacle_3
conv jeu-icone.png 112 img_app_jeu
# Décor : la Terre, dessinée par tools/jeu_decor.py
conv jeu-decor-terre.png 46x46 img_jeu_decor_terre
