cmake_minimum_required(VERSION 3.16)

get_filename_component(REPOSITORY_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(TO_CMAKE_PATH "${REPOSITORY_ROOT}" REPOSITORY_ROOT)
add_compile_options(
    "-ffile-prefix-map=${REPOSITORY_ROOT}=."
    "-fmacro-prefix-map=${REPOSITORY_ROOT}=."
)

# Applications de démonstration Waveshare retirées (demande de Steve).
# La carte microSD ne sert plus (version 3) : service de la carte (storage_service) et historique
# des conversations sur la carte (chat_history) retirés aussi.
set(EXCLUDE_COMPONENTS
    ButtonTest Gallery Gravitysphere MusicPlayer Recorder Rtc SpecAnalyzer VideoPlayer
    VibrationTest XiaozhiApp brookesia_app_calculator brookesia_app_squareline_demo draw
    storage_service chat_history
)

# Version du programme (description de l'image, « esptool image_info », commande « etat »).
set(PROJECT_VER "3.1")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32-s3-touch-amoled-2-06-brookesia)

include("${CMAKE_CURRENT_LIST_DIR}/patches/esp-audio-player/override.cmake")

# mcp-c-sdk 2.0.1 contains bounded strncpy calls that GCC 14 cannot prove are
# terminated. Keep this compatibility exception on that managed target only.
if(TARGET __idf_espressif__mcp-c-sdk AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    target_compile_options(__idf_espressif__mcp-c-sdk PRIVATE
        -Wno-error=stringop-truncation
    )
endif()
