# Cadran heure, heure (SNTP + RTC), veille de l'écran, débogage série.
file(GLOB MONTRE_FONTS "${CMAKE_CURRENT_LIST_DIR}/fonts/*.c")
idf_component_register(
    SRCS
        "montre_cadran.cpp"
        "montre_temps.cpp"
        "montre_veille.cpp"
        "montre_debug.cpp"
        "montre_applis.cpp"
        "montre_faces.cpp"
        "montre_atorspeed.cpp"
        "montre_obd.cpp"
        "reveil_ecran.cpp"
        "geste_poignet.cpp"
        "montre_geste.cpp"
        "suivi_trames.cpp"
        "jeu_course.cpp"          # « Un petit bond » : règles
        "montre_jeu.cpp"          # « Un petit bond » : écran, capteur
        "niveau_calcul.cpp"       # Niveau à bulle : calcul
        "montre_niveau.cpp"       # Niveau à bulle : écran, capteur
        "inclinaison_jeu.cpp"     # inclinaison du poignet comme commande (commun aux jeux)
        "casse_briques.cpp"       # Casse-briques : règles
        "montre_briques.cpp"      # Casse-briques : écran, capteur
        "course_auto.cpp"         # Course : règles
        "montre_course.cpp"       # Course : écran, capteur
        "images/img_app_atorspeed.c"   # icône d'AtorSpeed
        "images/img_app_cadrans.c"
        # Images de « Un petit bond » (tools/jeu_images.sh les reconvertit depuis images/src/jeu-*.png)
        "images/img_app_jeu.c"
        "images/img_jeu_perso_course1.c"
        "images/img_jeu_perso_course2.c"
        "images/img_jeu_perso_saut.c"
        "images/img_jeu_perso_chute.c"
        "images/img_jeu_obstacle_1.c"
        "images/img_jeu_obstacle_2.c"
        "images/img_jeu_obstacle_3.c"
        "images/img_jeu_decor_terre.c"   # décor : la Terre (tools/jeu_decor.py)
        # Icône du niveau (tools/niveau_images.py) ; sa police est dans fonts/
        "images/img_app_niveau.c"
        # Icône du casse-briques (tools/briques_images.py)
        "images/img_app_briques.c"
        # Images de la course (Clio II vue de derrière ; tools/course_images.sh les reconvertit
        # depuis images/src/course-*.png)
        "images/img_app_course.c"
        "images/img_course_clio.c"
        "images/img_course_clio_g.c"
        "images/img_course_clio_d.c"
        "images/img_course_auto_1.c"
        "images/img_course_auto_2.c"
        "images/img_course_auto_3.c"
        "images/img_course_auto_4.c"
        ${MONTRE_FONTS}
    INCLUDE_DIRS "include"
    REQUIRES
        brookesia_core
        waveshare__esp32_s3_touch_amoled_2_06
        espressif__esp_lcd_touch
        espressif__esp_lvgl_port
        system_status
        bsp_extra
        esp_driver_i2c
        esp_driver_gpio
        esp_driver_usb_serial_jtag
        esp_pm
        esp_wifi
        esp_timer
        lwip
        nvs_flash
        bt
        esp_hw_support
        esp_app_format
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
