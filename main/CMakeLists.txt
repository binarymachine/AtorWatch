set(MAIN_REQUIRES bsp_extra Settings chat_history storage_service system_status montre)
# Composant optionnel (absent de ce dépôt) : s'il est ajouté dans components/, il ajoute un mode
# à l'application Ator. Sans lui, Ator s'ouvre directement sur le compagnon.
set(AVEC_ATOR_AUTONOME OFF)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../components/ator_autonome/CMakeLists.txt")
    list(APPEND MAIN_REQUIRES ator_autonome)
    set(AVEC_ATOR_AUTONOME ON)
endif()

idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES ${MAIN_REQUIRES}
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
if(AVEC_ATOR_AUTONOME)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MONTRE_ATOR_AUTONOME=1)
endif()

# LVGL 9.5 emits attributes that GCC 14 diagnoses more strictly than earlier
# toolchains. Apply the existing example's compatibility setting to LVGL only.
idf_build_get_property(build_components BUILD_COMPONENTS)
if("lvgl__lvgl" IN_LIST build_components)
    idf_component_get_property(LVGL_LIB lvgl__lvgl COMPONENT_LIB)
    if(TARGET ${LVGL_LIB})
        target_compile_options(${LVGL_LIB} PRIVATE -Wno-error=attributes -Wno-error=cpp)
    endif()
endif()

if("chmorgan__esp-audio-player" IN_LIST build_components AND "esp_driver_i2s" IN_LIST build_components)
    idf_component_get_property(AUDIO_PLAYER_LIB chmorgan__esp-audio-player COMPONENT_LIB)
    if(TARGET ${AUDIO_PLAYER_LIB})
        target_link_libraries(${AUDIO_PLAYER_LIB} PUBLIC idf::esp_driver_i2s)
    endif()
endif()

set(STORAGE_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../spiffs")
set(STORAGE_STAGING_DIR "${CMAKE_BINARY_DIR}/storage_spiffs")
set(STORAGE_STAGING_STAMP "${CMAKE_BINARY_DIR}/storage_spiffs.stamp")
set(STORAGE_SOURCE_MANIFEST "${CMAKE_BINARY_DIR}/storage_spiffs_sources.txt")

file(GLOB_RECURSE STORAGE_SOURCE_FILES CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${STORAGE_SOURCE_DIR}/*")
list(SORT STORAGE_SOURCE_FILES)
string(JOIN "\n" STORAGE_SOURCE_MANIFEST_CONTENT ${STORAGE_SOURCE_FILES})
file(GENERATE
    OUTPUT "${STORAGE_SOURCE_MANIFEST}"
    CONTENT "${STORAGE_SOURCE_MANIFEST_CONTENT}\n"
)

add_custom_command(
    OUTPUT "${STORAGE_STAGING_STAMP}"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${STORAGE_STAGING_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${STORAGE_STAGING_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${STORAGE_SOURCE_DIR}" "${STORAGE_STAGING_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${STORAGE_STAGING_STAMP}"
    DEPENDS
        ${STORAGE_SOURCE_FILES}
        "${STORAGE_SOURCE_MANIFEST}"
    COMMENT "Staging Brookesia SPIFFS resources"
    VERBATIM
)
add_custom_target(storage_spiffs_stage DEPENDS "${STORAGE_STAGING_STAMP}")

spiffs_create_partition_image(
    storage "${STORAGE_STAGING_DIR}"
    FLASH_IN_PROJECT
    DEPENDS storage_spiffs_stage
)
