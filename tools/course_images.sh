#!/bin/sh
# Reconvertit en C (ARGB8888, LVGL 9) les images du jeu « Course » (Clio II vue de derrière).
# Sources : components/montre/images/src/course-*.png (vues calculées depuis un modèle 3D de Clio II
# dessiné par Steve Colinet ; le modèle n'est pas dans ce dépôt : images fournies telles quelles, fond
# transparent ; on peut les remplacer par d'autres images, mêmes noms) ; sorties : components/montre/images/img_course_*.c
# et img_app_course.c (déjà dans CMakeLists.txt du composant).
# Le programme lit largeur et hauteur dans l'en-tête des images ; la caisse de chaque voiture (72 × 98 px)
# doit rester au centre de son image (course_auto.hpp, Params::voiture_l et voiture_h).
# Exemple : sh tools/course_images.sh
set -e
cd "$(dirname "$0")/.."
S=components/montre/images/src
D=components/montre/images
conv() {   # conv <png> <taille LxH> <nom C>
    python3 tools/png_vers_lvgl.py "$S/$1" "$2" "$3" "$D/$3.c"
    echo "$1 ($2) -> $D/$3.c"
}
conv course-clio.png 96x124 img_course_clio
conv course-clio-g.png 96x124 img_course_clio_g
conv course-clio-d.png 96x124 img_course_clio_d
conv course-auto-1.png 76x118 img_course_auto_1
conv course-auto-2.png 76x118 img_course_auto_2
conv course-auto-3.png 76x118 img_course_auto_3
conv course-auto-4.png 76x118 img_course_auto_4
conv course-icone.png 112 img_app_course
