/*
 * Extinction de l'écran et veille.
 *  - l'écran s'éteint après le délai réglé sans toucher (10 s par défaut,
 *    réglage « Extinction de l'écran », NVS « montre » / « extinction ») ou
 *    par un appui sur PWR ;
 *  - il se rallume par PWR, BOOT ou en touchant l'écran, toujours sur le cadran ;
 *  - écran éteint, LVGL est arrêté ; la veille légère du processeur n'est
 *    permise que si l'écran est éteint ET que la montre est sur batterie
 *    (jamais sur USB).
 *  - « au poignet » (veille_poignet), l'application ouverte reste
 *    ouverte écran éteint et revient au rallumage (pas de cadran), et la veille
 *    légère est interdite (le Bluetooth continue).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>

#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "system_status.hpp"

namespace montre {

namespace {

constexpr char TAG[] = "montre_veille";
constexpr gpio_num_t GPIO_BOOT = GPIO_NUM_0;   // actif à l'état bas
constexpr gpio_num_t GPIO_PWR = GPIO_NUM_10;   // actif à l'état haut (inverseur sur la carte)
constexpr uint32_t PERIODE_MS = 150;
constexpr uint32_t EXTINCTION_DEFAUT_S = 10;

lv_display_t *s_display = nullptr;
std::atomic<bool> s_allume{true};
std::atomic<bool> s_garder{false};
std::atomic<bool> s_suspendu{false};
std::atomic<bool> s_poignet{false};
std::atomic<bool> s_couper_aldo2{false};
std::atomic<uint32_t> s_reveils{0};
std::atomic<int64_t> s_essai_ls_fin_us{0};
std::atomic<bool> s_demande_eteindre{false};
std::atomic<bool> s_demande_allumer{false};
bool s_aldo2_coupe = false;
bool s_veille_legere = false;

uint32_t s_extinction_s = EXTINCTION_DEFAUT_S;
bool s_extinction_lue = false;

void lire_extinction()
{
    if (s_extinction_lue) {
        return;
    }
    s_extinction_lue = true;
    nvs_handle_t h = 0;
    uint32_t v = EXTINCTION_DEFAUT_S;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "extinction", &v);
        nvs_close(h);
    }
    s_extinction_s = v;
}

void configurer_pm(bool veille_legere)
{
#if CONFIG_PM_ENABLE
    if (veille_legere == s_veille_legere) {
        return;
    }
    esp_pm_config_t cfg = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = veille_legere ? 40 : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .light_sleep_enable = veille_legere,
    };
    const esp_err_t err = esp_pm_configure(&cfg);
    if (err == ESP_OK) {
        s_veille_legere = veille_legere;
        ESP_LOGI(TAG, "Veille légère %s", veille_legere ? "permise" : "interdite");
    } else {
        ESP_LOGW(TAG, "esp_pm_configure : %s", esp_err_to_name(err));
    }
#else
    (void)veille_legere;
#endif
}

// Veille légère seulement sur batterie (USB absent, batterie présente et lue).
bool sur_batterie()
{
    brookesia::system_status::Snapshot s = {};
    if (!brookesia::system_status::get_snapshot(s)) {
        return false;
    }
    return s.battery_valid && s.battery_present && !s.vbus_present;
}

int touches()
{
    esp_lcd_touch_handle_t tp = bsp_touch_get_handle();
    if (tp == nullptr) {
        return 0;
    }
    if (esp_lcd_touch_read_data(tp) != ESP_OK) {
        return 0;
    }
    esp_lcd_touch_point_data_t points[1] = {};
    uint8_t n = 0;
    if (esp_lcd_touch_get_data(tp, points, &n, 1) != ESP_OK) {
        return 0;
    }
    return n;
}

void eteindre_maintenant()
{
    if (!s_allume.load()) {
        return;
    }
    // Le cadran est remis avant l'extinction : au rallumage, c'est lui qui apparaît.
    // Sauf « au poignet » (l'application ouverte continue écran éteint).
    if (!s_poignet.load() && bsp_display_lock(500)) {
        cadran_afficher();
        bsp_display_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(120)); // la tâche LVGL dessine le cadran avant l'arrêt
    lvgl_port_stop();
    bsp_display_sleep();
    if (s_couper_aldo2.load()) {
        if (brookesia::system_status::set_display_power(false) == ESP_OK) {
            s_aldo2_coupe = true;
            ESP_LOGI(TAG, "ALDO2 (alimentation de l'écran) coupée");
        }
    }
    s_allume.store(false);
    // Écran éteint, le contrôleur tactile ne répond pas toujours : pas de messages d'erreur.
    esp_log_level_set("FT5x06", ESP_LOG_NONE);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    ESP_LOGI(TAG, "Écran éteint");
}

void allumer_maintenant()
{
    if (s_allume.load()) {
        return;
    }
    configurer_pm(false);
    if (s_aldo2_coupe) {
        brookesia::system_status::set_display_power(true);
        vTaskDelay(pdMS_TO_TICKS(20));
        const esp_err_t err = bsp_display_reinit();
        ESP_LOGI(TAG, "ALDO2 rallumée, écran réinitialisé : %s", esp_err_to_name(err));
        s_aldo2_coupe = false;
    }
    int luminosite = bsp_display_brightness_get();
    if (luminosite < 20 || luminosite > 100) {
        luminosite = 60;
    }
    bsp_display_wake(luminosite);
    // Le doigt qui a rallumé l'écran ne doit rien toucher : on attend qu'il se lève.
    for (int i = 0; i < 20 && touches() > 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    esp_log_level_set("FT5x06", ESP_LOG_INFO);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_INFO);
    lvgl_port_resume();
    if (bsp_display_lock(500)) {
        cadran_ignorer_toucher_ms(400);
        if (!s_poignet.load()) {
            cadran_afficher();
        }
        lv_display_trigger_activity(s_display);
        lv_obj_invalidate(lv_display_get_screen_active(s_display));
        bsp_display_unlock();
    }
    s_allume.store(true);
    s_reveils.fetch_add(1);
    ESP_LOGI(TAG, "Écran rallumé (luminosité %d %%)%s", luminosite, s_poignet.load() ? ", application gardée" : "");
}

void configurer_boutons()
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << GPIO_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    // PWR : tirage et inverseur sur la carte, pas de tirage interne (comme ButtonTest).
    cfg.pin_bit_mask = 1ULL << GPIO_PWR;
    cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&cfg);
}

void tache(void *arg)
{
    (void)arg;
    configurer_boutons();
    bool boot_avant = false;
    bool pwr_avant = false;
    // Au démarrage, ignorer un bouton déjà enfoncé.
    vTaskDelay(pdMS_TO_TICKS(500));
    boot_avant = gpio_get_level(GPIO_BOOT) == 0;
    pwr_avant = gpio_get_level(GPIO_PWR) == 1;

    while (true) {
        const bool boot = gpio_get_level(GPIO_BOOT) == 0;
        const bool pwr = gpio_get_level(GPIO_PWR) == 1;
        const bool boot_appui = boot && !boot_avant;
        const bool pwr_appui = pwr && !pwr_avant;
        boot_avant = boot;
        pwr_avant = pwr;

        if (s_allume.load()) {
            bool eteindre = s_demande_eteindre.exchange(false);
            if (pwr_appui) {
                eteindre = true;
            }
            if (boot_appui && bsp_display_lock(200)) {
                cadran_basculer();          // BOOT : cadran <-> applications
                lv_display_trigger_activity(s_display);
                bsp_display_unlock();
            }
            lire_extinction();
            if (!eteindre && !s_garder.load() && !s_suspendu.load() && s_extinction_s > 0 && bsp_display_lock(100)) {
                const uint32_t inactif_ms = lv_display_get_inactive_time(s_display);
                bsp_display_unlock();
                eteindre = inactif_ms > s_extinction_s * 1000U;
            }
            s_demande_allumer.store(false);
            if (eteindre) {
                eteindre_maintenant();
            }
        } else {
            const bool reveil = s_demande_allumer.exchange(false) || boot_appui || pwr_appui || touches() > 0;
            s_demande_eteindre.store(false);
            if (reveil) {
                allumer_maintenant();
            } else {
                const int64_t fin_essai = s_essai_ls_fin_us.load();
                const bool essai = fin_essai > esp_timer_get_time();
                if (fin_essai != 0 && !essai) {
                    s_essai_ls_fin_us.store(0);
                }
                configurer_pm(essai || (!s_poignet.load() && sur_batterie()));
            }
        }
        vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
    }
}

} // namespace

uint32_t extinction_s()
{
    lire_extinction();
    return s_extinction_s;
}

void definir_extinction_s(uint32_t secondes)
{
    lire_extinction();
    s_extinction_s = secondes;
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "extinction", secondes);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Extinction de l'écran : %lu s (0 = jamais)", static_cast<unsigned long>(secondes));
}

void veille_demarrer(lv_display_t *display)
{
    s_display = display;
    lire_extinction();
    if (xTaskCreatePinnedToCore(tache, "montre_veille", 4096, nullptr, 3, nullptr, tskNO_AFFINITY) != pdPASS) {
        ESP_LOGE(TAG, "Tâche de veille non créée");
    }
}

void veille_eteindre()
{
    s_demande_eteindre.store(true);
}

void veille_allumer()
{
    s_demande_allumer.store(true);
}

bool veille_ecran_allume()
{
    return s_allume.load();
}

void veille_garder_allume(bool garder)
{
    s_garder.store(garder);
}

void veille_suspendre(bool suspendre)
{
    s_suspendu.store(suspendre);
}

void veille_poignet(bool actif)
{
    // Écran allumé, la veille légère est déjà interdite (allumer_maintenant) ; écran éteint,
    // la tâche de veille la refuse tant que « au poignet » est actif.
    s_poignet.store(actif);
    ESP_LOGI(TAG, "Au poignet : %s", actif ? "oui (application gardée écran éteint)" : "non");
}

bool veille_poignet_actif()
{
    return s_poignet.load();
}

void veille_couper_aldo2(bool couper)
{
    s_couper_aldo2.store(couper);
}

void veille_essai_legere(uint32_t secondes)
{
    s_essai_ls_fin_us.store(esp_timer_get_time() + static_cast<int64_t>(secondes) * 1000000LL);
    s_demande_eteindre.store(true);
}

uint32_t veille_reveils()
{
    return s_reveils.load();
}

} // namespace montre
