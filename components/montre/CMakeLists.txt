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
        "images/img_app_atorspeed.c"   # icône d'AtorSpeed
        "images/img_app_cadrans.c"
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
