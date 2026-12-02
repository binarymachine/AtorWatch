idf_component_register(
    SRCS "system_status.cpp" "batterie_calcul.cpp"
    INCLUDE_DIRS "include"
    REQUIRES
        brookesia_core
        waveshare__esp32_s3_touch_amoled_2_06
        esp_driver_i2c
        esp_event
        esp_netif
        esp_wifi
        nvs_flash
        esp_timer
        cube32esp__xpowerslib
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
