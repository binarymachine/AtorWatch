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
 *  - Écran éteint, le tactile ne rallume que par DEUX appuis courts
 *    et nets (réglage « Réveil par l'écran » : double appui, simple appui ou
 *    jamais) ; un contact qui dure ou qui glisse (un pull) est ignoré. Rallumé
 *    par l'écran sans vrai appui ensuite, l'écran se rééteint après 3 s.
 *    Réveils du jour comptés (boutons, écran, contacts ignorés) ; journal de
 *    la batterie toutes les 5 min (gardé 24 h en mémoire : « batterie_hist »).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cstdio>
#include <ctime>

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
#include "esp_heap_caps.h"
#include "reveil_ecran.hpp"

namespace montre {

namespace {

constexpr char TAG[] = "montre_veille";
constexpr gpio_num_t GPIO_BOOT = GPIO_NUM_0;   // actif à l'état bas
constexpr gpio_num_t GPIO_PWR = GPIO_NUM_10;   // actif à l'état haut (inverseur sur la carte)
constexpr uint32_t PERIODE_MS = 150;
constexpr uint32_t EXTINCTION_DEFAUT_S = 10;
// Écran éteint, lecture du tactile toutes les 100 ms (150 ms avant) ; pendant un
// geste (entre le 1er appui et la fin du 2e, au plus 1,5 s) toutes les 20 ms.
constexpr uint32_t PERIODE_ETEINT_MS = 100;
constexpr uint32_t PERIODE_GESTE_MS = 20;
constexpr uint32_t EXTINCTION_COURTE_MS = 3000;   // rallumé par l'écran sans vrai appui ensuite
constexpr int64_t JOURNAL_BATTERIE_US = 5LL * 60 * 1000000;
constexpr int HISTORIQUE_TAILLE = 288;            // 24 h à raison d'une mesure toutes les 5 min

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

// Réveil par l'écran.
enum class Cause : uint8_t { AUCUNE, BOUTON, ECRAN, AUTRE };
reveil::Detecteur s_detecteur;
std::atomic<uint8_t> s_mode_reveil{static_cast<uint8_t>(reveil::Mode::DOUBLE)};
bool s_mode_lu = false;
std::atomic<uint32_t> s_jour_bouton{0};
std::atomic<uint32_t> s_jour_ecran{0};
std::atomic<uint32_t> s_jour_ignores{0};
int s_jour = -1;                         // jour (année * 1000 + jour de l'année) des compteurs
bool s_extinction_courte = false;        // rallumé par l'écran : 3 s sans vrai appui
int64_t s_allume_us = 0;

// Doigt virtuel écran éteint (outil USB « contact ») : contacts [début, fin[ en µs.
struct ContactVirtuel {
    int64_t debut_us;
    int64_t fin_us;
    int32_t x0, y0, dx;
};
constexpr int CONTACTS_MAX = 4;
ContactVirtuel s_virtuels[CONTACTS_MAX] = {};
int s_nb_virtuels = 0;
portMUX_TYPE s_virtuels_verrou = portMUX_INITIALIZER_UNLOCKED;

// Historique de la batterie (mémoire PSRAM, perdu au redémarrage).
struct MesureBatterie {
    int64_t heure;          // time() (heure locale lisible si l'heure est connue)
    int64_t depuis_s;       // secondes depuis le démarrage
    int16_t mv;
    int16_t mv_repos;
    int8_t jauge;
    int8_t tension;
    int8_t affiche;
    uint8_t drapeaux;       // 1 USB, 2 en charge, 4 écran allumé, 8 source tension
    uint16_t reveils_bouton;
    uint16_t reveils_ecran;
    uint16_t ignores;
};
MesureBatterie *s_hist = nullptr;
int s_hist_debut = 0;
int s_hist_nb = 0;
portMUX_TYPE s_hist_verrou = portMUX_INITIALIZER_UNLOCKED;
int64_t s_journal_prochain_us = 0;

void lire_mode_reveil()
{
    if (s_mode_lu) {
        return;
    }
    s_mode_lu = true;
    nvs_handle_t h = 0;
    uint8_t v = static_cast<uint8_t>(reveil::Mode::DOUBLE);
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "reveil_mode", &v);
        nvs_close(h);
    }
    if (v > static_cast<uint8_t>(reveil::Mode::JAMAIS)) {
        v = static_cast<uint8_t>(reveil::Mode::DOUBLE);
    }
    s_mode_reveil.store(v);
}

// Compteurs remis à zéro au changement de jour (si l'heure est connue).
void verifier_jour()
{
    if (!temps_valide()) {
        return;
    }
    const time_t maintenant = time(nullptr);
    struct tm t = {};
    localtime_r(&maintenant, &t);
    const int jour = (t.tm_year + 1900) * 1000 + t.tm_yday;
    if (s_jour < 0) {
        s_jour = jour;      // premier jour connu : on garde ce qui a déjà été compté
    } else if (jour != s_jour) {
        s_jour = jour;
        s_jour_bouton.store(0);
        s_jour_ecran.store(0);
        s_jour_ignores.store(0);
    }
}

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

// Contact sur l'écran (position du premier point) : vrai doigt, tissu, ou doigt virtuel.
bool lire_contact(int32_t &x, int32_t &y)
{
    const int64_t maintenant = esp_timer_get_time();
    bool virtuel = false;
    portENTER_CRITICAL(&s_virtuels_verrou);
    for (int i = 0; i < s_nb_virtuels; ++i) {
        const ContactVirtuel &c = s_virtuels[i];
        if (maintenant >= c.debut_us && maintenant < c.fin_us) {
            const int64_t duree = c.fin_us - c.debut_us;
            x = c.x0 + static_cast<int32_t>(c.dx * (maintenant - c.debut_us) / (duree > 0 ? duree : 1));
            y = c.y0;
            virtuel = true;
        }
    }
    portEXIT_CRITICAL(&s_virtuels_verrou);
    if (virtuel) {
        return true;
    }
    esp_lcd_touch_handle_t tp = bsp_touch_get_handle();
    if (tp == nullptr || esp_lcd_touch_read_data(tp) != ESP_OK) {
        return false;
    }
    esp_lcd_touch_point_data_t points[1] = {};
    uint8_t n = 0;
    if (esp_lcd_touch_get_data(tp, points, &n, 1) != ESP_OK || n == 0) {
        return false;
    }
    x = points[0].x;
    y = points[0].y;
    return true;
}

void journal_batterie(bool forcer)
{
    const int64_t maintenant = esp_timer_get_time();
    if (!forcer && maintenant < s_journal_prochain_us) {
        return;
    }
    s_journal_prochain_us = maintenant + JOURNAL_BATTERIE_US;
    brookesia::system_status::Snapshot s = {};
    if (!brookesia::system_status::get_snapshot(s) || !s.battery_valid || !s.battery_present) {
        return;
    }
    verifier_jour();
    MesureBatterie m = {};
    m.heure = static_cast<int64_t>(time(nullptr));
    m.depuis_s = maintenant / 1000000;
    m.mv = static_cast<int16_t>(s.battery_voltage_mv);
    m.mv_repos = static_cast<int16_t>(s.battery_rest_mv);
    m.jauge = static_cast<int8_t>(s.battery_gauge_percent);
    m.tension = static_cast<int8_t>(s.battery_voltage_percent);
    m.affiche = static_cast<int8_t>(s.battery_percent);
    m.drapeaux = (s.vbus_present ? 1 : 0) | (s.charging ? 2 : 0) | (s_allume.load() ? 4 : 0) |
                 (s.battery_source == 1 ? 8 : 0);
    m.reveils_bouton = static_cast<uint16_t>(s_jour_bouton.load());
    m.reveils_ecran = static_cast<uint16_t>(s_jour_ecran.load());
    m.ignores = static_cast<uint16_t>(s_jour_ignores.load());
    if (s_hist == nullptr) {
        s_hist = static_cast<MesureBatterie *>(
            heap_caps_calloc(HISTORIQUE_TAILLE, sizeof(MesureBatterie), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (s_hist != nullptr) {
        portENTER_CRITICAL(&s_hist_verrou);
        const int i = (s_hist_debut + s_hist_nb) % HISTORIQUE_TAILLE;
        s_hist[i] = m;
        if (s_hist_nb < HISTORIQUE_TAILLE) {
            ++s_hist_nb;
        } else {
            s_hist_debut = (s_hist_debut + 1) % HISTORIQUE_TAILLE;
        }
        portEXIT_CRITICAL(&s_hist_verrou);
    }
    ESP_LOGI(TAG, "Batterie : %d mV (repos %d mV), jauge %d %%, tension %d %%, affiché %d %% (%s), %s%s, "
             "écran %s ; réveils du jour : boutons %u, écran %u, contacts ignorés %u",
             s.battery_voltage_mv, s.battery_rest_mv, s.battery_gauge_percent, s.battery_voltage_percent,
             s.battery_percent, s.battery_source == 1 ? "tension" : "jauge",
             s.vbus_present ? "USB" : "sur batterie", s.charging ? ", en charge" : "",
             s_allume.load() ? "allumé" : "éteint", static_cast<unsigned>(m.reveils_bouton),
             static_cast<unsigned>(m.reveils_ecran), static_cast<unsigned>(m.ignores));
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
    s_extinction_courte = false;
    s_detecteur.remettre_a_zero();
    brookesia::system_status::set_display_on(false);
    // Écran éteint, le contrôleur tactile ne répond pas toujours : pas de messages d'erreur.
    esp_log_level_set("FT5x06", ESP_LOG_NONE);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    ESP_LOGI(TAG, "Écran éteint");
}

void allumer_maintenant(Cause cause)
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
    brookesia::system_status::set_display_on(true);
    s_reveils.fetch_add(1);
    verifier_jour();
    if (cause == Cause::BOUTON) {
        s_jour_bouton.fetch_add(1);
    } else if (cause == Cause::ECRAN) {
        s_jour_ecran.fetch_add(1);
    }
    // Rallumé par l'écran : 3 s seulement si aucun vrai appui ne suit (pas « au poignet »,
    // où l'écran garde le délai normal).
    s_extinction_courte = cause == Cause::ECRAN && !s_poignet.load();
    s_allume_us = esp_timer_get_time();
    ESP_LOGI(TAG, "Écran rallumé par %s (luminosité %d %%)%s",
             cause == Cause::BOUTON ? "un bouton" : (cause == Cause::ECRAN ? "l'écran" : "l'outil USB"),
             luminosite, s_poignet.load() ? ", application gardée" : "");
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
            if (!eteindre && !s_garder.load() && !s_suspendu.load() && (s_extinction_s > 0 || s_extinction_courte) &&
                    bsp_display_lock(100)) {
                const uint32_t inactif_ms = lv_display_get_inactive_time(s_display);
                bsp_display_unlock();
                uint32_t delai_ms = s_extinction_s * 1000U;
                if (s_extinction_courte) {
                    // Un vrai appui après le rallumage (activité LVGL plus récente que le rallumage) :
                    // on revient au délai réglé.
                    const int64_t depuis_ms = (esp_timer_get_time() - s_allume_us) / 1000;
                    if (depuis_ms - static_cast<int64_t>(inactif_ms) > 100) {
                        s_extinction_courte = false;
                        ESP_LOGI(TAG, "Vrai appui après le rallumage : délai normal");
                    } else {
                        delai_ms = EXTINCTION_COURTE_MS;
                    }
                }
                eteindre = delai_ms > 0 && inactif_ms > delai_ms;
                if (eteindre && s_extinction_courte) {
                    ESP_LOGI(TAG, "Aucun appui après le rallumage par l'écran : extinction après 3 s");
                }
            }
            s_demande_allumer.store(false);
            if (eteindre) {
                eteindre_maintenant();
            }
        } else {
            Cause cause = Cause::AUCUNE;
            if (s_demande_allumer.exchange(false)) {
                cause = Cause::AUTRE;
            } else if (boot_appui || pwr_appui) {
                cause = Cause::BOUTON;
            } else {
                lire_mode_reveil();
                const reveil::Mode mode = static_cast<reveil::Mode>(s_mode_reveil.load());
                if (mode != s_detecteur.mode()) {
                    s_detecteur.configurer(mode);
                }
                if (mode != reveil::Mode::JAMAIS) {
                    // Mode « Jamais » : le tactile n'est plus interrogé du tout.
                    int32_t x = 0, y = 0;
                    const bool contact = lire_contact(x, y);
                    const uint32_t t_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
                    const reveil::Resultat r = s_detecteur.echantillon(t_ms, contact, x, y);
                    if (r == reveil::Resultat::REVEIL) {
                        cause = Cause::ECRAN;
                    } else if (r == reveil::Resultat::IGNORE) {
                        verifier_jour();
                        s_jour_ignores.fetch_add(1);
                    }
                }
            }
            s_demande_eteindre.store(false);
            if (cause != Cause::AUCUNE) {
                s_detecteur.remettre_a_zero();
                allumer_maintenant(cause);
            } else {
                const int64_t fin_essai = s_essai_ls_fin_us.load();
                const bool essai = fin_essai > esp_timer_get_time();
                if (fin_essai != 0 && !essai) {
                    s_essai_ls_fin_us.store(0);
                }
                configurer_pm(essai || (!s_poignet.load() && sur_batterie()));
            }
        }
        journal_batterie(false);
        uint32_t periode = PERIODE_MS;
        if (!s_allume.load()) {
            periode = s_detecteur.interroger_vite() ? PERIODE_GESTE_MS : PERIODE_ETEINT_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(periode));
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

uint8_t reveil_mode()
{
    lire_mode_reveil();
    return s_mode_reveil.load();
}

void definir_reveil_mode(uint8_t mode)
{
    if (mode > static_cast<uint8_t>(reveil::Mode::JAMAIS)) {
        return;
    }
    lire_mode_reveil();
    s_mode_reveil.store(mode);
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "reveil_mode", mode);
        nvs_commit(h);
        nvs_close(h);
    }
    static const char *const NOMS[] = {"double appui", "simple appui", "jamais (boutons seuls)"};
    ESP_LOGI(TAG, "Réveil par l'écran : %s", NOMS[mode]);
}

ReveilsJour veille_reveils_jour()
{
    verifier_jour();
    ReveilsJour r;
    r.bouton = s_jour_bouton.load();
    r.ecran = s_jour_ecran.load();
    r.ignores = s_jour_ignores.load();
    return r;
}

bool veille_contact_virtuel(const uint32_t *durees_ms, int nombre, int32_t dx)
{
    // durees_ms : contact, pause, contact, pause… (au plus 4 contacts), à partir de maintenant + 50 ms.
    if (nombre < 1 || nombre > CONTACTS_MAX * 2 - 1) {
        return false;
    }
    int64_t t = esp_timer_get_time() + 50000;
    portENTER_CRITICAL(&s_virtuels_verrou);
    s_nb_virtuels = 0;
    for (int i = 0; i < nombre; ++i) {
        const int64_t d = static_cast<int64_t>(durees_ms[i]) * 1000;
        if (i % 2 == 0) {
            s_virtuels[s_nb_virtuels++] = {t, t + d, 200, 250, dx};
        }
        t += d;
    }
    portEXIT_CRITICAL(&s_virtuels_verrou);
    return true;
}

void veille_journal_batterie()
{
    journal_batterie(true);
}

void veille_historique_batterie()
{
    // Une ligne par mesure (toutes les 5 min, 24 h au plus) ; écrit avec printf (outil USB).
    printf("HIST heure;depuis_s;mV;mV_repos;jauge;tension;affiche;source;usb;charge;ecran;rev_boutons;rev_ecran;ignores\n");
    if (s_hist == nullptr) {
        printf("HIST (vide)\n");
        return;
    }
    int nb = 0;
    int debut = 0;
    portENTER_CRITICAL(&s_hist_verrou);
    nb = s_hist_nb;
    debut = s_hist_debut;
    portEXIT_CRITICAL(&s_hist_verrou);
    for (int k = 0; k < nb; ++k) {
        MesureBatterie m;
        portENTER_CRITICAL(&s_hist_verrou);
        m = s_hist[(debut + k) % HISTORIQUE_TAILLE];
        portEXIT_CRITICAL(&s_hist_verrou);
        const time_t h = static_cast<time_t>(m.heure);
        struct tm t = {};
        localtime_r(&h, &t);
        char heure[24];
        strftime(heure, sizeof(heure), "%d/%m %H:%M", &t);
        printf("HIST %s;%lld;%d;%d;%d;%d;%d;%s;%d;%d;%d;%u;%u;%u\n", heure, static_cast<long long>(m.depuis_s),
               m.mv, m.mv_repos, m.jauge, m.tension, m.affiche, (m.drapeaux & 8) ? "tension" : "jauge",
               (m.drapeaux & 1) ? 1 : 0, (m.drapeaux & 2) ? 1 : 0, (m.drapeaux & 4) ? 1 : 0,
               m.reveils_bouton, m.reveils_ecran, m.ignores);
    }
    printf("HIST fin (%d mesures)\n", nb);
}

} // namespace montre
