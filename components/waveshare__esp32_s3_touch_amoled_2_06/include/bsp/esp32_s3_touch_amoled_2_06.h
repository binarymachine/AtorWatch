#pragma once

#include <stdio.h>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/sdmmc_host.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "bsp/config.h"
#include "bsp/display.h"
#include "esp_codec_dev.h"


#include "lvgl.h"
#include "esp_lvgl_port.h"


/**************************************************************************************************
 *  BSP Capabilities
 **************************************************************************************************/

#define BSP_CAPS_DISPLAY        1
#define BSP_CAPS_TOUCH          1
#define BSP_CAPS_BUTTONS        0
#define BSP_CAPS_AUDIO          1
#define BSP_CAPS_AUDIO_SPEAKER  1
#define BSP_CAPS_AUDIO_MIC      1
#define BSP_CAPS_SDCARD         1
#define BSP_CAPS_IMU            0

/**************************************************************************************************
 * ESP-SparkBot-BSP pinout
 **************************************************************************************************/

/* I2C */
#define BSP_I2C_SCL           (GPIO_NUM_14)
#define BSP_I2C_SDA           (GPIO_NUM_15)

#define BSP_I2S_SCLK          (GPIO_NUM_41)
#define BSP_I2S_MCLK          (GPIO_NUM_16)
#define BSP_I2S_LCLK          (GPIO_NUM_45)
#define BSP_I2S_DOUT          (GPIO_NUM_40)
#define BSP_I2S_DSIN          (GPIO_NUM_42)
#define BSP_POWER_AMP_IO      (GPIO_NUM_46)

/* Display */
#define BSP_LCD_CS        (GPIO_NUM_12)
#define BSP_LCD_PCLK      (GPIO_NUM_11)
#define BSP_LCD_DATA0     (GPIO_NUM_4)
#define BSP_LCD_DATA1     (GPIO_NUM_5)
#define BSP_LCD_DATA2     (GPIO_NUM_6)
#define BSP_LCD_DATA3     (GPIO_NUM_7)

#define BSP_LCD_BACKLIGHT     (GPIO_NUM_NC)
#define BSP_LCD_RST           (GPIO_NUM_8)
#define BSP_LCD_TOUCH_RST     (GPIO_NUM_9)
#define BSP_LCD_TOUCH_INT     (GPIO_NUM_38)

/* uSD card */
#define BSP_SD_D0            (GPIO_NUM_3)
#define BSP_SD_CMD           (GPIO_NUM_1)
#define BSP_SD_CLK           (GPIO_NUM_2)

#define LVGL_BUFFER_HEIGHT          (CONFIG_BSP_DISPLAY_LVGL_BUF_HEIGHT)

#ifdef __cplusplus
extern "C" {
#endif

/**************************************************************************************************
 *
 * I2C interface
 *
 * There are two devices connected to I2C peripheral:
 *  - QMA7981 Inertial measurement unit
 *  - OV2640 Camera module
 **************************************************************************************************/
#define BSP_I2C_NUM     CONFIG_BSP_I2C_NUM

/**
 * @brief Init I2C driver
 *
 * @return
 *      - ESP_OK                On success
 *      - ESP_ERR_INVALID_ARG   I2C parameter error
 *      - ESP_FAIL              I2C driver installation error
 *
 */
esp_err_t bsp_i2c_init(void);

/**
 * @brief Deinit I2C driver and free its resources
 *
 * @return
 *      - ESP_OK                On success
 *      - ESP_ERR_INVALID_ARG   I2C parameter error
 *
 */
esp_err_t bsp_i2c_deinit(void);

/**
 * @brief Get I2C driver handle
 *
 * @return
 *      - I2C handle
 *
 */
i2c_master_bus_handle_t bsp_i2c_get_handle(void);


/**************************************************************************************************
 *
 * I2S audio interface
 *
 * ES8311 drives playback over standard stereo I2S. ES7210 captures four TDM
 * slots on the same physical clocks. Codec handles returned here are BSP-owned.
 **************************************************************************************************/

#define BSP_AUDIO_ES7210_MIC1_FL_MASK          (1U << 0)
#define BSP_AUDIO_ES7210_MIC2_FR_MASK          (1U << 1)
#define BSP_AUDIO_ES7210_MIC3_RE_MASK          (1U << 2)
#define BSP_AUDIO_ES7210_MIC4_NA_MASK          (1U << 3)
#define BSP_AUDIO_ES7210_CONNECTED_MIC_MASK    \
    (BSP_AUDIO_ES7210_MIC1_FL_MASK | BSP_AUDIO_ES7210_MIC2_FR_MASK | BSP_AUDIO_ES7210_MIC3_RE_MASK)
#define BSP_AUDIO_TDM_SLOT_COUNT                (4U)

/**
 * @brief Initialize legacy standard-I2S TX and RX audio.
 *
 * @param[in] i2s_config Pass NULL for mono, duplex, 16-bit, 22050 Hz.
 * @return
 *      - ESP_OK                On success
 *      - ESP_ERR_NOT_SUPPORTED The communication mode is not supported on the current chip
 *      - ESP_ERR_INVALID_ARG   NULL pointer or invalid configuration
 *      - ESP_ERR_NOT_FOUND     No available I2S channel found
 *      - ESP_ERR_NO_MEM        No memory for storing the channel information
 *      - ESP_ERR_INVALID_STATE This channel has not initialized or already started
 */
esp_err_t bsp_audio_init(const i2s_std_config_t *i2s_config);

/**
 * @brief Initialize standard-I2S TX and four-slot TDM RX.
 *
 * TX and RX share MCLK/BCLK/LRCK, so both configurations must use the same
 * sample rate. Call this before creating codec devices.
 */
esp_err_t bsp_audio_init_tx_std_rx_tdm(const i2s_std_config_t *tx_config,
                                       const i2s_tdm_config_t *rx_config);

/**
 * @brief Initialize the 24 kHz, 16-bit voice profile.
 */
esp_err_t bsp_audio_init_voice_24k(void);

/**
 * @brief Delete BSP-owned codec, data-interface, and I2S resources.
 *
 * Stop all codec users before calling. Returned codec handles become invalid.
 */
esp_err_t bsp_audio_deinit(void);

/**
 * @brief Met le son en sommeil tant qu'aucune application ne joue.
 *
 * Arrête les deux canaux I2S (leur verrou de gestion d'énergie empêchait toute
 * veille légère du processeur et l'horloge MCLK du codec tournait sans cesse),
 * met l'ES8311 (haut-parleur) et l'ES7210 (micros) en sommeil par leurs registres et
 * coupe l'amplificateur. esp_codec_dev rouvre tout au prochain son (esp_codec_dev_open).
 * À n'appeler que lorsque les deux codecs sont fermés.
 */
esp_err_t bsp_audio_sommeil(void);

/**
 * @brief Capteur de mouvement QMI8658 (adresse 0x6B) arrêté : accéléromètre et
 * gyroscope coupés, horloge interne arrêtée. Rien dans le programme ne s'en sert.
 */
esp_err_t bsp_imu_sommeil(void);

/**
 * @brief Remet la sortie ALDO2 de l'AXP2101 (alimentation de l'écran, DSI_PWR_EN),
 * coupée pendant un sommeil profond. À appeler avant bsp_display_start. Rallume aussi les
 * sorties inutilisées (90h bits 2 à 7, 91h bit 0) coupées écran éteint, comme au démarrage de l'AXP2101
 * (un redémarrage de l'ESP32 ne la remet pas à zéro). Ne touche ni ALDO1, ni les DCDC, ni la charge.
 */
esp_err_t bsp_alim_ecran_remettre(void);

/**
 * @brief Relecture seule des registres de sommeil (tactile FT3168, ES8311, ES7210,
 * QMI8658, écran) écrite dans f, lignes « DIAG … » (-1 : lecture impossible).
 */
void bsp_diag_sommeil(FILE *f);

/** @brief Un registre du tactile FT3168 (-1 si illisible, 3 essais). */
int bsp_touch_lire_registre(uint8_t reg);

/** @brief Écrit un registre du tactile FT3168 (3 essais). */
esp_err_t bsp_touch_ecrire_registre(uint8_t reg, uint8_t valeur);

/** @brief Lit un registre de l'écran (commande de lecture 03h, -1 si impossible). */
int bsp_display_lire_registre(uint8_t reg);

/**
 * @brief Initialize speaker codec device
 *
 * @return Pointer to codec device handle or NULL when error occurred
 */
esp_codec_dev_handle_t bsp_audio_codec_speaker_init(void);

/**
 * @brief Initialize microphone codec device
 *
 * @return Pointer to codec device handle or NULL when error occurred
 */
esp_codec_dev_handle_t bsp_audio_codec_microphone_init(void);

/**************************************************************************************************
 *
 * SPIFFS
 *
 * After mounting the SPIFFS, it can be accessed with stdio functions ie.:
 * \code{.c}
 * FILE* f = fopen(BSP_SPIFFS_MOUNT_POINT"/hello.txt", "w");
 * fprintf(f, "Hello World!\n");
 * fclose(f);
 * \endcode
 **************************************************************************************************/
#define BSP_SPIFFS_MOUNT_POINT      CONFIG_BSP_SPIFFS_MOUNT_POINT

/**
 * @brief Mount SPIFFS to virtual file system
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_STATE if esp_vfs_spiffs_register was already called
 *      - ESP_ERR_NO_MEM if memory can not be allocated
 *      - ESP_FAIL if partition can not be mounted
 *      - other error codes
 */
esp_err_t bsp_spiffs_mount(void);

/**
 * @brief Unmount SPIFFS from virtual file system
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_STATE if already unmounted
 */
esp_err_t bsp_spiffs_unmount(void);

/**************************************************************************************************
 *
 * uSD card
 *
 * After mounting the uSD card, it can be accessed with stdio functions ie.:
 * \code{.c}
 * FILE* f = fopen(BSP_MOUNT_POINT"/hello.txt", "w");
 * fprintf(f, "Hello %s!\n", bsp_sdcard->cid.name);
 * fclose(f);
 * \endcode
 **************************************************************************************************/
#define BSP_SD_MOUNT_POINT      CONFIG_BSP_SD_MOUNT_POINT
extern sdmmc_card_t *bsp_sdcard;

/**
 * @brief Mount microSD card to virtual file system
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_STATE if esp_vfs_fat_sdmmc_mount was already called
 *      - ESP_ERR_NO_MEM if memory cannot be allocated
 *      - ESP_FAIL if partition cannot be mounted
 *      - other error codes from SDMMC or SPI drivers, SDMMC protocol, or FATFS drivers
 */
esp_err_t bsp_sdcard_mount(void);

/**
 * @brief Unmount microSD card from virtual file system
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_NOT_FOUND if the partition table does not contain FATFS partition with given label
 *      - ESP_ERR_INVALID_STATE if esp_vfs_fat_spiflash_mount was already called
 *      - ESP_ERR_NO_MEM if memory can not be allocated
 *      - ESP_FAIL if partition can not be mounted
 *      - other error codes from wear levelling library, SPI flash driver, or FATFS drivers
 */
esp_err_t bsp_sdcard_unmount(void);

/**************************************************************************************************
 *
 * LCD interface
 *
 * LVGL is used as graphics library. LVGL is NOT thread safe, therefore the user must take LVGL mutex
 * by calling bsp_display_lock() before calling any LVGL API (lv_...) and then give the mutex with
 * bsp_display_unlock().
 *
 * If you want to use the display without LVGL, see bsp/display.h API and use BSP version with 'noglib' suffix.
 **************************************************************************************************/
#define BSP_LCD_SPI_NUM            (SPI2_HOST)

#if (BSP_CONFIG_NO_GRAPHIC_LIB == 0)
#define BSP_LCD_DRAW_BUFF_SIZE     (BSP_LCD_H_RES * CONFIG_BSP_LCD_RGB_BOUNCE_BUFFER_HEIGHT)
#define BSP_LCD_DRAW_BUFF_DOUBLE   (0)

/**
 * @brief BSP display configuration structure
 */
typedef struct {
    lvgl_port_cfg_t lvgl_port_cfg;  /*!< LVGL port configuration */
    uint32_t        buffer_size;    /*!< Size of the buffer for the screen in pixels */
    uint32_t        trans_size;
    bool            double_buffer;  /*!< True, if should be allocated two buffers */
    struct {
        unsigned int buff_dma: 1;    /*!< Allocated LVGL buffer will be DMA capable */
        unsigned int buff_spiram: 1; /*!< Allocated LVGL buffer will be in PSRAM */
    } flags;
} bsp_display_cfg_t;

/**
 * @brief Initialize display
 *
 * This function initializes SPI, display controller and starts LVGL handling task.
 *
 * @return Pointer to LVGL display or NULL when error occurred
 */
lv_display_t *bsp_display_start(void);

/**
 * @brief Initialize display
 *
 * This function initializes SPI, display controller and starts LVGL handling task.
 * LCD backlight must be enabled separately by calling bsp_display_brightness_set()
 *
 * @param cfg display configuration
 *
 * @return Pointer to LVGL display or NULL when error occurred
 */
lv_display_t *bsp_display_start_with_config(const bsp_display_cfg_t *cfg);

/**
 * @brief Get pointer to input device (touch, buttons, ...)
 *
 * @note The LVGL input device is initialized in bsp_display_start() function.
 *
 * @return Pointer to LVGL input device or NULL when not initialized
 */
lv_indev_t *bsp_display_get_input_dev(void);

/**
 * @brief Take LVGL mutex
 *
 * @param timeout_ms Timeout in [ms]. 0 will block indefinitely.
 * @return true  Mutex was taken
 * @return false Mutex was NOT taken
 */
bool bsp_display_lock(uint32_t timeout_ms);

/**
 * @brief Give LVGL mutex
 *
 */
void bsp_display_unlock(void);

/**
 * @brief Rotate screen
 *
 * Display must be already initialized by calling bsp_display_start()
 *
 * @param[in] disp Pointer to LVGL display
 * @param[in] rotation Angle of the display rotation
 */
void bsp_display_rotate(lv_display_t *disp, lv_disp_rotation_t rotation);
#endif // BSP_CONFIG_NO_GRAPHIC_LIB == 0

#ifdef __cplusplus
}
#endif
