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
 *  - La veille légère ne se faisait jamais (le canal I2S du son,
 *    ouvert au démarrage, gardait un verrou d'énergie). Écran éteint, la tâche
 *    ne lit plus le tactile 10 fois par seconde : elle dort jusqu'à une
 *    interruption (broche INT du tactile, PWR, BOOT), qui réveille aussi le
 *    processeur de la veille légère ; un appui trop bref pour la lecture est
 *    compté grâce au front INT (double appui reconnu du premier coup). Sommeil
 *    profond après le délai réglé (2 h par défaut) sans rallumage ; mise à
 *    l'heure par Internet vers 4 h si le réglage est mis ; part du temps passé
 *    en veille légère au journal.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <initializer_list>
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
#include "esp_sleep.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "driver/rtc_io.h"
#include "reveil_ecran.hpp"

namespace montre {

namespace {

constexpr char TAG[] = "montre_veille";
constexpr gpio_num_t GPIO_BOOT = GPIO_NUM_0;   // actif à l'état bas
constexpr gpio_num_t GPIO_PWR = GPIO_NUM_10;   // actif à l'état haut (inverseur sur la carte)
constexpr uint32_t PERIODE_MS = 150;
constexpr uint32_t EXTINCTION_DEFAUT_S = 10;
// Pendant un geste (entre le 1er appui et la fin du 2e, au plus 1,5 s), lecture du
// tactile toutes les 20 ms. Sinon, plus de lecture régulière écran éteint (la broche INT
// du tactile réveille la tâche).
constexpr uint32_t PERIODE_GESTE_MS = 20;
constexpr uint32_t EXTINCTION_COURTE_MS = 3000;   // rallumé par l'écran sans vrai appui ensuite
constexpr int64_t JOURNAL_BATTERIE_US = 5LL * 60 * 1000000;
constexpr int HISTORIQUE_TAILLE = 288;            // 24 h à raison d'une mesure toutes les 5 min
// Broche INT du tactile (FT3168, active à l'état bas) et attentes écran éteint.
constexpr gpio_num_t GPIO_TACTILE_INT = GPIO_NUM_38;
constexpr uint32_t PERIODE_CONTACT_LONG_MS = 250; // contact qui dure (pull) : relu lentement
constexpr uint32_t PERIODE_BOUTON_TENU_MS = 100;  // bouton encore enfoncé
constexpr uint32_t ATTENTE_MAX_MS = 5000;         // toutes les 5 s au plus : câble USB branché vu vite
                                                  // (veille légère interdite), sommeil profond, 4 h
constexpr uint32_t SOMMEIL_DEFAUT_MIN = 120;      // sommeil profond après 2 h (0 = jamais)
constexpr int HEURE_WIFI_JOUR = 4;                // mise à l'heure par Internet vers 4 h
constexpr uint32_t WIFI_JOUR_MAX_MS = 30000;      // Wi-Fi allumé 30 s au plus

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

// Réveils par interruption (écran éteint seulement).
TaskHandle_t s_tache = nullptr;
std::atomic<uint32_t> s_fronts_tactile{0};
std::atomic<int64_t> s_front_tactile_us{0};
bool s_tactile_arme = false;
bool s_boot_arme = false;
bool s_pwr_arme = false;
uint32_t s_fronts_vus = 0;
int64_t s_eteint_us = 0;                 // heure (esp_timer) de la dernière extinction
std::atomic<int64_t> s_virtuel_fin_us{0};

// Réglages et état du sommeil profond et du Wi-Fi de la nuit.
uint32_t s_sommeil_min = SOMMEIL_DEFAUT_MIN;
bool s_wifi_jour = false;
bool s_reglages_350_lus = false;
std::atomic<bool> s_wifi_jour_en_cours{false};
int s_wifi_jour_fait = -1;               // jour (année * 1000 + jour) de la dernière mise à l'heure de nuit
std::atomic<int64_t> s_essai_profond_s{0};
char s_derniere_cause[48] = "démarrage";
char s_demarrage[96] = "";
uint32_t s_delai_allumage_ms = 0;

// Part du temps en veille légère (profilage de la gestion d'énergie).
int64_t s_ls_avant_us = -1;
int64_t s_ls_avant_t_us = 0;
uint32_t s_ls_avant_nb = 0;
int s_ls_pourcent = -1;                  // depuis la mesure précédente (5 min)
float s_ls_reveils_s = -1.0f;

// Gardé dans la mémoire RTC pendant le sommeil profond.
struct SommeilProfond {
    uint32_t magique;
    int64_t heure;          // time() à l'entrée
    int16_t mv;             // tension de la batterie à l'entrée
    uint16_t minutes;       // délai réglé
    uint32_t nombre;        // sommeils profonds depuis la mise sous tension
};
constexpr uint32_t MAGIQUE_SOMMEIL = 0x53503530;   // « SP50 »
RTC_DATA_ATTR SommeilProfond s_rtc_sommeil = {};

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
    int8_t veille_pourcent;     // Part du temps en veille légère (-1 inconnue)
    uint16_t reveils_min;       // Sorties de veille légère par minute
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

void lire_reglages_350()
{
    if (s_reglages_350_lus) {
        return;
    }
    s_reglages_350_lus = true;
    nvs_handle_t h = 0;
    uint16_t minutes = SOMMEIL_DEFAUT_MIN;
    uint8_t wifi = 0;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u16(h, "sommeil_min", &minutes);
        nvs_get_u8(h, "wifi_jour", &wifi);
        nvs_close(h);
    }
    s_sommeil_min = minutes;
    s_wifi_jour = wifi != 0;
}

// Temps passé en veille légère, lu dans le rapport du profilage (CONFIG_PM_PROFILING).
// Le rapport ne donne ce compteur (cumulé depuis le démarrage) que pendant que la veille légère
// est permise : la dernière valeur lue est gardée (rien ne s'ajoute tant qu'elle est interdite).
int64_t s_ls_cumul_us = 0;
uint32_t s_ls_cumul_nb = 0;
uint32_t s_ls_cumul_refus = 0;   // veilles légères refusées (une source de réveil déjà active)

bool lire_profil_pm(int64_t &veille_us, uint32_t &nombre)
{
#if CONFIG_PM_PROFILING
    static char texte[4096];
    FILE *f = fmemopen(texte, sizeof(texte) - 1, "w");
    if (f == nullptr) {
        return false;
    }
    esp_pm_dump_locks(f);
    const long n = ftell(f);
    fclose(f);
    texte[n >= 0 && n < static_cast<long>(sizeof(texte)) ? n : sizeof(texte) - 1] = '\0';
    const char *l = std::strstr(texte, "\nSLEEP ");
    if (l != nullptr) {
        long long us = 0;
        unsigned mhz = 0;
        if (std::sscanf(l + 1, "SLEEP %u M %lld", &mhz, &us) == 2) {
            s_ls_cumul_us = us;
        }
    }
    const char *c = std::strstr(texte, "light_sleep_counts:");
    if (c != nullptr) {
        unsigned long nb = 0, refus = 0;
        std::sscanf(c, "light_sleep_counts:%lu light_sleep_reject_counts:%lu", &nb, &refus);
        s_ls_cumul_nb = static_cast<uint32_t>(nb);
        s_ls_cumul_refus = static_cast<uint32_t>(refus);
    }
    veille_us = s_ls_cumul_us;
    nombre = s_ls_cumul_nb;
    return true;
#else
    (void)veille_us;
    (void)nombre;
    return false;
#endif
}

// Part du temps en veille légère et réveils par seconde depuis l'appel précédent.
void mesurer_veille_legere()
{
    int64_t veille_us = 0;
    uint32_t nombre = 0;
    const int64_t maintenant = esp_timer_get_time();
    if (!lire_profil_pm(veille_us, nombre)) {
        return;
    }
    // Le compteur de la veille légère n'est écrit au rapport que pendant qu'elle est permise.
    if (s_ls_avant_us >= 0 && maintenant > s_ls_avant_t_us && veille_us >= s_ls_avant_us && nombre >= s_ls_avant_nb) {
        const int64_t duree = maintenant - s_ls_avant_t_us;
        s_ls_pourcent = static_cast<int>((veille_us - s_ls_avant_us) * 100 / duree);
        s_ls_reveils_s = static_cast<float>(nombre - s_ls_avant_nb) * 1e6f / static_cast<float>(duree);
    } else {
        s_ls_pourcent = -1;
        s_ls_reveils_s = -1.0f;
    }
    s_ls_avant_us = veille_us;
    s_ls_avant_nb = nombre;
    s_ls_avant_t_us = maintenant;
}

void configurer_pm(bool veille_legere)
{
#if CONFIG_PM_ENABLE
    if (veille_legere == s_veille_legere) {
        return;
    }
    if (!veille_legere) {
        int64_t us = 0;
        uint32_t nb = 0;
        lire_profil_pm(us, nb);   // Dernier compteur de veille légère, avant de l'interdire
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
    mesurer_veille_legere();
    m.veille_pourcent = static_cast<int8_t>(s_ls_pourcent);
    m.reveils_min = s_ls_reveils_s < 0 ? 0xFFFF : static_cast<uint16_t>(s_ls_reveils_s * 60.0f + 0.5f);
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
             "écran %s ; réveils du jour : boutons %u, écran %u, contacts ignorés %u ; veille légère %d %% "
             "(%.2f sorties/s)",
             s.battery_voltage_mv, s.battery_rest_mv, s.battery_gauge_percent, s.battery_voltage_percent,
             s.battery_percent, s.battery_source == 1 ? "tension" : "jauge",
             s.vbus_present ? "USB" : "sur batterie", s.charging ? ", en charge" : "",
             s_allume.load() ? "allumé" : "éteint", static_cast<unsigned>(m.reveils_bouton),
             static_cast<unsigned>(m.reveils_ecran), static_cast<unsigned>(m.ignores), s_ls_pourcent,
             static_cast<double>(s_ls_reveils_s));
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

// Interruptions de réveil, écran éteint. L'interruption est « au niveau » (seul type qui
// réveille de la veille légère) : la routine la coupe aussitôt et la tâche la remet quand la broche
// est revenue au repos.
// L'interruption du tactile sert d'abord à LVGL : esp_lvgl_port lit le tactile « sur événement »
// (LV_INDEV_MODE_EVENT), réveillé par cette interruption (front descendant). Son gestionnaire
// (esp_lcd_touch) est gardé et appelé par le nôtre : sans lui, écran allumé, plus aucun toucher,
// glissement ni appui n'arrivait à l'interface (erreur corrigée avant la version 2.0).
esp_lcd_touch_interrupt_callback_t s_isr_lvgl = nullptr;
esp_lcd_touch_handle_t s_tp = nullptr;

void isr_tactile(void *arg)
{
    if (!s_allume.load()) {
        // Écran éteint : interruption « au niveau » (réveil de la veille légère), coupée ici et
        // remise par la tâche quand la broche est revenue au repos.
        gpio_intr_disable(GPIO_TACTILE_INT);
        s_front_tactile_us.store(esp_timer_get_time());
        s_fronts_tactile.fetch_add(1);
        BaseType_t reveiller = pdFALSE;
        if (s_tache != nullptr) {
            vTaskNotifyGiveFromISR(s_tache, &reveiller);
        }
        if (reveiller == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
    if (s_isr_lvgl != nullptr) {
        s_isr_lvgl(static_cast<esp_lcd_touch_handle_t>(arg));
    }
}

// Écran allumé : la broche INT redevient celle d'origine (front descendant, interruption active)
// pour LVGL.
void tactile_pour_lvgl()
{
    gpio_wakeup_disable(GPIO_TACTILE_INT);
    gpio_set_intr_type(GPIO_TACTILE_INT, GPIO_INTR_NEGEDGE);
    gpio_intr_enable(GPIO_TACTILE_INT);
    s_tactile_arme = false;
}

void isr_reveil(void *arg)
{
    const gpio_num_t broche = static_cast<gpio_num_t>(reinterpret_cast<intptr_t>(arg));
    gpio_intr_disable(broche);
    BaseType_t reveiller = pdFALSE;
    if (s_tache != nullptr) {
        vTaskNotifyGiveFromISR(s_tache, &reveiller);
    }
    portYIELD_FROM_ISR(reveiller);
}

void armer(gpio_num_t broche, bool &arme, bool oui)
{
    if (oui == arme) {
        return;
    }
    if (oui) {
        const gpio_int_type_t niveau = broche == GPIO_PWR ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL;
        gpio_wakeup_enable(broche, niveau);   // règle aussi le type d'interruption
        gpio_intr_enable(broche);
    } else {
        gpio_intr_disable(broche);
        gpio_wakeup_disable(broche);
    }
    arme = oui;
}

void configurer_interruptions()
{
    const esp_log_level_t niveau_gpio = esp_log_level_get("gpio");
    esp_log_level_set("gpio", ESP_LOG_NONE);   // « déjà installé » n'est pas une erreur ici
    const esp_err_t err = gpio_install_isr_service(0);
    esp_log_level_set("gpio", niveau_gpio);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Service d'interruptions : %s", esp_err_to_name(err));
    }
    for (gpio_num_t b : {GPIO_BOOT, GPIO_PWR}) {
        gpio_intr_disable(b);
        gpio_isr_handler_add(b, isr_reveil, reinterpret_cast<void *>(static_cast<intptr_t>(b)));
    }
    // Tactile : notre gestionnaire remplace celui d'esp_lcd_touch et l'appelle (voir isr_tactile).
    s_tp = bsp_touch_get_handle();
    if (s_tp != nullptr && s_tp->config.int_gpio_num == GPIO_TACTILE_INT) {
        s_isr_lvgl = s_tp->config.interrupt_callback;
        gpio_isr_handler_add(GPIO_TACTILE_INT, isr_tactile, s_tp);
        if (s_allume.load()) {
            tactile_pour_lvgl();
        }
    } else {
        ESP_LOGW(TAG, "Broche INT du tactile introuvable : réveil par le tactile seulement par lecture");
    }
    esp_sleep_enable_gpio_wakeup();
}

void desarmer_tout()
{
    armer(GPIO_TACTILE_INT, s_tactile_arme, false);
    armer(GPIO_BOOT, s_boot_arme, false);
    armer(GPIO_PWR, s_pwr_arme, false);
}

// Écran éteint, la tâche LVGL est suspendue. Avec ses minuteurs arrêtés
// (lvgl_port_stop), lv_timer_handler() rend 1 ms et la tâche tournait toutes les 1 à 2 ms sans fin :
// le processeur ne pouvait jamais passer en veille légère. Suspendue sous le verrou LVGL, elle n'est
// ni en train de dessiner ni en train de lire le tactile.
TaskHandle_t s_tache_lvgl = nullptr;
bool s_lvgl_suspendue = false;

void lvgl_suspendre()
{
    if (s_tache_lvgl == nullptr) {
        s_tache_lvgl = xTaskGetHandle("taskLVGL");
    }
    if (s_tache_lvgl == nullptr || s_lvgl_suspendue) {
        return;
    }
    if (bsp_display_lock(1000)) {
        vTaskSuspend(s_tache_lvgl);
        s_lvgl_suspendue = true;
        bsp_display_unlock();
    } else {
        ESP_LOGW(TAG, "Verrou LVGL non obtenu : tâche LVGL non suspendue");
    }
}

void lvgl_reprendre()
{
    if (s_lvgl_suspendue && s_tache_lvgl != nullptr) {
        vTaskResume(s_tache_lvgl);
        s_lvgl_suspendue = false;
    }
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
    lvgl_suspendre();
    bsp_display_sleep();
    if (s_couper_aldo2.load()) {
        const esp_err_t err = brookesia::system_status::set_display_power(false);
        if (err == ESP_OK) {
            s_aldo2_coupe = true;
            ESP_LOGI(TAG, "ALDO2 (alimentation de l'écran) coupée");
        } else {
            ESP_LOGW(TAG, "ALDO2 non coupée : %s", esp_err_to_name(err));
        }
    }
    s_allume.store(false);
    s_extinction_courte = false;
    s_detecteur.remettre_a_zero();
    s_fronts_vus = s_fronts_tactile.load();
    s_eteint_us = esp_timer_get_time();
    brookesia::system_status::set_display_on(false);
    // Écran éteint, le contrôleur tactile ne répond pas toujours : pas de messages d'erreur.
    esp_log_level_set("FT5x06", ESP_LOG_NONE);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    ESP_LOGI(TAG, "Écran éteint");
}

void allumer_maintenant(Cause cause, const char *detail = nullptr)
{
    if (s_allume.load()) {
        return;
    }
    const int64_t t0 = esp_timer_get_time();
    desarmer_tout();
    tactile_pour_lvgl();   // LVGL retrouve l'interruption du tactile
    configurer_pm(false);
    int64_t t_aldo2 = 0;
    if (s_aldo2_coupe) {
        brookesia::system_status::set_display_power(true);
        vTaskDelay(pdMS_TO_TICKS(20));
        const esp_err_t err = bsp_display_reinit();
        t_aldo2 = esp_timer_get_time() - t0;
        ESP_LOGI(TAG, "ALDO2 rallumée, écran réinitialisé : %s (%lld ms)", esp_err_to_name(err),
                 static_cast<long long>(t_aldo2 / 1000));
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
    lvgl_reprendre();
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
    s_delai_allumage_ms = static_cast<uint32_t>((s_allume_us - t0) / 1000);
    std::snprintf(s_derniere_cause, sizeof(s_derniere_cause), "%s",
                  detail != nullptr ? detail
                                    : (cause == Cause::BOUTON ? "bouton" : (cause == Cause::ECRAN ? "écran" : "outil USB")));
    ESP_LOGI(TAG, "Écran rallumé par %s (luminosité %d %%, %lu ms)%s", s_derniere_cause, luminosite,
             static_cast<unsigned long>(s_delai_allumage_ms), s_poignet.load() ? ", application gardée" : "");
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

// Vrai si le Bluetooth (compagnon Ator ou AtorSpeed) tourne.
bool bluetooth_actif()
{
    return ble_actif() || obd_actif();
}

// Sommeil profond (le processeur s'arrête, la montre redémarre au réveil).
void entrer_sommeil_profond(uint32_t minuterie_s)
{
    brookesia::system_status::Snapshot snap = {};
    brookesia::system_status::get_snapshot(snap);
    journal_batterie(true);
    s_rtc_sommeil.magique = MAGIQUE_SOMMEIL;
    s_rtc_sommeil.heure = static_cast<int64_t>(time(nullptr));
    s_rtc_sommeil.mv = static_cast<int16_t>(snap.battery_valid ? snap.battery_voltage_mv : 0);
    s_rtc_sommeil.minutes = static_cast<uint16_t>(s_sommeil_min);
    s_rtc_sommeil.nombre += 1;
    ESP_LOGI(TAG, "Sommeil profond (%s) : réveil par PWR ou BOOT%s", minuterie_s > 0 ? "essai" : "délai écoulé",
             minuterie_s > 0 ? " ou par la minuterie" : "");
    // Tactile en hibernation (il ne peut pas réveiller : sa broche INT n'est pas une broche RTC),
    // alimentation de l'écran (ALDO2) coupée : elle est remise au démarrage suivant.
    bsp_touch_hiberner();
    brookesia::system_status::set_display_power(false);
    vTaskDelay(pdMS_TO_TICKS(50));
    // Broches gardées pendant le sommeil : remises à zéro de l'écran et du tactile hautes,
    // sélection de l'écran haute, amplificateur coupé.
    gpio_set_level(GPIO_NUM_46, 0);
    for (gpio_num_t b : {GPIO_NUM_8, GPIO_NUM_9, GPIO_NUM_12, GPIO_NUM_46}) {
        gpio_hold_en(b);
    }
    gpio_deep_sleep_hold_en();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_ext0_wakeup(GPIO_PWR, 1);                          // PWR : haut quand enfoncé
    esp_sleep_enable_ext1_wakeup_io(1ULL << GPIO_BOOT, ESP_EXT1_WAKEUP_ANY_LOW);   // BOOT : bas
    if (minuterie_s > 0) {
        esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(minuterie_s) * 1000000ULL);
    }
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_deep_sleep_start();
}

bool sommeil_profond_permis()
{
    return !s_poignet.load() && !s_garder.load() && !s_suspendu.load() && !bluetooth_actif() &&
           !s_wifi_jour_en_cours.load() && sur_batterie() && s_essai_ls_fin_us.load() == 0;
}

// Wi-Fi de la nuit (tâche à part, 30 s au plus).
void tache_wifi_jour(void *arg)
{
    (void)arg;
    const int64_t debut = esp_timer_get_time();
    const int synchros_avant = temps_nb_synchro();
    ESP_LOGI(TAG, "Mise à l'heure de la nuit : Wi-Fi allumé (30 s au plus)");
    brookesia::system_status::set_wifi_temporary(true);
    bool connecte = false;
    bool relance = false;
    while (esp_timer_get_time() - debut < static_cast<int64_t>(WIFI_JOUR_MAX_MS) * 1000) {
        wifi_ap_record_t ap = {};
        connecte = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
        if (connecte && !relance) {
            vTaskDelay(pdMS_TO_TICKS(1500));   // adresse IP
            if (esp_sntp_enabled()) {
                esp_sntp_restart();            // déjà lancé un autre jour : nouvelle demande tout de suite
            }
            relance = true;
        }
        if (temps_nb_synchro() != synchros_avant) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    const bool ok = temps_nb_synchro() != synchros_avant;
    brookesia::system_status::set_wifi_temporary(false);
    ESP_LOGI(TAG, "Mise à l'heure de la nuit : %s en %lld s, Wi-Fi recoupé",
             ok ? "heure reçue" : (connecte ? "connecté mais pas d'heure" : "pas de connexion"),
             static_cast<long long>((esp_timer_get_time() - debut) / 1000000));
    s_wifi_jour_en_cours.store(false);
    vTaskDelete(nullptr);
}

void lancer_wifi_jour()
{
    if (s_wifi_jour_en_cours.exchange(true)) {
        return;
    }
    if (xTaskCreatePinnedToCore(tache_wifi_jour, "wifi_jour", 4096, nullptr, 2, nullptr, tskNO_AFFINITY) != pdPASS) {
        s_wifi_jour_en_cours.store(false);
    }
}

void verifier_wifi_jour()
{
    lire_reglages_350();
    if (!s_wifi_jour || !temps_valide() || s_wifi_jour_en_cours.load()) {
        return;
    }
    brookesia::system_status::Snapshot snap = {};
    if (brookesia::system_status::get_snapshot(snap) && snap.wifi_enabled) {
        return;   // Wi-Fi déjà allumé par le réglage : l'heure se met déjà à jour
    }
    const time_t maintenant = time(nullptr);
    struct tm t = {};
    localtime_r(&maintenant, &t);
    const int jour = (t.tm_year + 1900) * 1000 + t.tm_yday;
    if (t.tm_hour == HEURE_WIFI_JOUR && s_wifi_jour_fait != jour) {
        s_wifi_jour_fait = jour;
        lancer_wifi_jour();
    }
}

void tache(void *arg)
{
    (void)arg;
    s_tache = xTaskGetCurrentTaskHandle();
    configurer_boutons();
    configurer_interruptions();
    lire_reglages_350();
    if (s_demarrage[0] != '\0') {
        ESP_LOGI(TAG, "%s", s_demarrage);
    }
    bool boot_avant = false;
    bool pwr_avant = false;
    // Au démarrage, ignorer un bouton déjà enfoncé.
    vTaskDelay(pdMS_TO_TICKS(500));
    boot_avant = gpio_get_level(GPIO_BOOT) == 0;
    pwr_avant = gpio_get_level(GPIO_PWR) == 1;
    mesurer_veille_legere();

    while (true) {
        const bool boot = gpio_get_level(GPIO_BOOT) == 0;
        const bool pwr = gpio_get_level(GPIO_PWR) == 1;
        const bool boot_appui = boot && !boot_avant;
        const bool pwr_appui = pwr && !pwr_avant;
        boot_avant = boot;
        pwr_avant = pwr;
        uint32_t attente_ms = PERIODE_MS;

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
                attente_ms = 0;
            }
        } else {
            Cause cause = Cause::AUCUNE;
            const char *detail = nullptr;
            const int64_t maintenant_us = esp_timer_get_time();
            const uint32_t t_ms = static_cast<uint32_t>(maintenant_us / 1000);
            lire_mode_reveil();
            const reveil::Mode mode = static_cast<reveil::Mode>(s_mode_reveil.load());
            if (mode != s_detecteur.mode()) {
                s_detecteur.configurer(mode);
            }
            const bool virtuel = s_virtuel_fin_us.load() > maintenant_us;
            if (s_demande_allumer.exchange(false)) {
                cause = Cause::AUTRE;
            } else if (boot_appui || pwr_appui) {
                cause = Cause::BOUTON;
                detail = boot_appui ? "BOOT" : "PWR";
            } else if (mode != reveil::Mode::JAMAIS) {
                // Mode « Jamais » : le tactile n'est plus interrogé du tout.
                const uint32_t fronts = s_fronts_tactile.load();
                const bool front = fronts != s_fronts_vus;
                s_fronts_vus = fronts;
                if (front || virtuel || s_detecteur.interroger_vite() || s_detecteur.attend_lever()) {
                    int32_t x = 0, y = 0;
                    const bool contact = lire_contact(x, y);
                    const uint32_t t_front = static_cast<uint32_t>(s_front_tactile_us.load() / 1000);
                    const reveil::Resultat r = s_detecteur.lecture(t_ms, contact, x, y,
                                                                   front && !s_detecteur.attend_lever(), t_front);
                    if (r == reveil::Resultat::REVEIL) {
                        cause = Cause::ECRAN;
                        detail = mode == reveil::Mode::DOUBLE ? "double appui" : "appui";
                    } else if (r == reveil::Resultat::IGNORE) {
                        verifier_jour();
                        s_jour_ignores.fetch_add(1);
                    }
                }
            }
            s_demande_eteindre.store(false);
            if (cause != Cause::AUCUNE) {
                s_detecteur.remettre_a_zero();
                allumer_maintenant(cause, detail);
            } else {
                const int64_t fin_essai = s_essai_ls_fin_us.load();
                const bool essai = fin_essai > maintenant_us;
                if (fin_essai != 0 && !essai) {
                    s_essai_ls_fin_us.store(0);
                }
                configurer_pm(essai || (!s_poignet.load() && sur_batterie()));

                // Réveils armés : tactile (sauf pendant un geste ou un contact qui dure, relus à
                // intervalles), PWR et BOOT (sauf tant qu'ils sont enfoncés).
                const bool int_basse = gpio_get_level(GPIO_TACTILE_INT) == 0;
                const bool geste = s_detecteur.interroger_vite() || virtuel;
                armer(GPIO_TACTILE_INT, s_tactile_arme,
                      mode != reveil::Mode::JAMAIS && !geste && !s_detecteur.attend_lever() && !int_basse);
                armer(GPIO_BOOT, s_boot_arme, !boot);
                armer(GPIO_PWR, s_pwr_arme, !pwr);

                if (geste) {
                    attente_ms = PERIODE_GESTE_MS;
                } else if (s_detecteur.attend_lever() || (int_basse && mode != reveil::Mode::JAMAIS)) {
                    attente_ms = PERIODE_CONTACT_LONG_MS;
                } else if (boot || pwr) {
                    attente_ms = PERIODE_BOUTON_TENU_MS;
                } else {
                    attente_ms = ATTENTE_MAX_MS;
                }

                // Sommeil profond : essai demandé, ou écran éteint depuis le délai réglé.
                const int64_t essai_profond = s_essai_profond_s.exchange(0);
                if (essai_profond > 0) {
                    entrer_sommeil_profond(static_cast<uint32_t>(essai_profond));
                }
                lire_reglages_350();
                if (s_sommeil_min > 0 && !geste &&
                        maintenant_us - s_eteint_us >= static_cast<int64_t>(s_sommeil_min) * 60 * 1000000 &&
                        sommeil_profond_permis()) {
                    entrer_sommeil_profond(0);
                }
            }
        }
        verifier_wifi_jour();
        journal_batterie(false);
        // Attente jusqu'à la prochaine chose à faire : journal de la batterie, ou une interruption.
        const int64_t avant_journal_ms = (s_journal_prochain_us - esp_timer_get_time()) / 1000 + 5;
        if (avant_journal_ms > 0 && static_cast<int64_t>(attente_ms) > avant_journal_ms) {
            attente_ms = static_cast<uint32_t>(avant_journal_ms);
        }
        if (attente_ms > 0) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(attente_ms));
        }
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

namespace {
void reveiller_tache()
{
    if (s_tache != nullptr) {
        xTaskNotifyGive(s_tache);
    }
}
} // namespace

void veille_eteindre()
{
    s_demande_eteindre.store(true);
    reveiller_tache();
}

void veille_allumer()
{
    s_demande_allumer.store(true);
    reveiller_tache();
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
    reveiller_tache();
}

// Sommeil profond, Wi-Fi de la nuit, état de la veille.
void veille_demarrage()
{
    // Broches gardées pendant le sommeil profond : rendues avant que l'écran et le tactile
    // soient initialisés.
    gpio_deep_sleep_hold_dis();
    for (gpio_num_t b : {GPIO_NUM_8, GPIO_NUM_9, GPIO_NUM_12, GPIO_NUM_46}) {
        gpio_hold_dis(b);
    }
    // ALDO2 coupée pendant un sommeil profond (ou écran éteint, essai « aldo2 1 », avant un
    // redémarrage) : remise avant l'initialisation de l'écran.
    bsp_alim_ecran_remettre();
    const esp_sleep_wakeup_cause_t c = esp_sleep_get_wakeup_cause();
    if (esp_reset_reason() == ESP_RST_DEEPSLEEP && s_rtc_sommeil.magique == MAGIQUE_SOMMEIL) {
        const char *par = c == ESP_SLEEP_WAKEUP_EXT0 ? "PWR"
                          : (c == ESP_SLEEP_WAKEUP_EXT1 ? "BOOT" : (c == ESP_SLEEP_WAKEUP_TIMER ? "minuterie (essai)" : "?"));
        std::snprintf(s_demarrage, sizeof(s_demarrage), "Réveil du sommeil profond par %s (n° %lu, tension avant %d mV)",
                      par, static_cast<unsigned long>(s_rtc_sommeil.nombre), s_rtc_sommeil.mv);
        std::snprintf(s_derniere_cause, sizeof(s_derniere_cause), "sommeil profond, %s", par);
    } else {
        std::snprintf(s_demarrage, sizeof(s_demarrage), "Démarrage (cause %d)", static_cast<int>(esp_reset_reason()));
    }
}

uint32_t sommeil_profond_min()
{
    lire_reglages_350();
    return s_sommeil_min;
}

void definir_sommeil_profond_min(uint32_t minutes)
{
    lire_reglages_350();
    s_sommeil_min = minutes;
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u16(h, "sommeil_min", static_cast<uint16_t>(minutes));
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Sommeil profond après %lu min (0 = jamais)", static_cast<unsigned long>(minutes));
}

bool heure_internet_jour()
{
    lire_reglages_350();
    return s_wifi_jour;
}

void definir_heure_internet_jour(bool actif)
{
    lire_reglages_350();
    s_wifi_jour = actif;
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "wifi_jour", actif ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Heure par Internet chaque jour (vers 4 h) : %s", actif ? "oui" : "non");
}

void veille_essai_profond(uint32_t secondes)
{
    s_essai_profond_s.store(secondes);
    s_demande_eteindre.store(true);
    reveiller_tache();
}

void veille_wifi_jour_maintenant()
{
    lancer_wifi_jour();
}

VeilleInfos veille_infos()
{
    VeilleInfos v;
    lire_reglages_350();
    v.veille_pourcent = s_ls_pourcent;
    v.sorties_s = s_ls_reveils_s;
    v.sommeil_min = s_sommeil_min;
    v.wifi_jour = s_wifi_jour;
    v.wifi_jour_en_cours = s_wifi_jour_en_cours.load();
    v.eteint_depuis_s = s_allume.load() ? -1 : static_cast<int32_t>((esp_timer_get_time() - s_eteint_us) / 1000000);
    v.delai_allumage_ms = s_delai_allumage_ms;
    v.derniere_cause = s_derniere_cause;
    v.demarrage = s_demarrage;
    v.sommeils_profonds = s_rtc_sommeil.magique == MAGIQUE_SOMMEIL ? s_rtc_sommeil.nombre : 0;
    v.veilles_total = s_ls_cumul_nb;
    v.fronts_tactile = s_fronts_tactile.load();
    v.int_tactile = gpio_get_level(GPIO_TACTILE_INT);
    v.veilles_refusees = s_ls_cumul_refus;
    v.veille_total_s = static_cast<uint32_t>(s_ls_cumul_us / 1000000);
    return v;
}

void veille_mesurer_maintenant()
{
    mesurer_veille_legere();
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
    s_virtuel_fin_us.store(t + 100000);   // La tâche relit toutes les 20 ms jusque-là
    reveiller_tache();
    return true;
}

void veille_journal_batterie()
{
    journal_batterie(true);
}

void veille_historique_batterie()
{
    // Une ligne par mesure (toutes les 5 min, 24 h au plus) ; écrit avec printf (outil USB).
    printf("HIST heure;depuis_s;mV;mV_repos;jauge;tension;affiche;source;usb;charge;ecran;rev_boutons;rev_ecran;ignores;"
           "veille_pc;sorties_min\n");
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
        printf("HIST %s;%lld;%d;%d;%d;%d;%d;%s;%d;%d;%d;%u;%u;%u;%d;%d\n", heure, static_cast<long long>(m.depuis_s),
               m.mv, m.mv_repos, m.jauge, m.tension, m.affiche, (m.drapeaux & 8) ? "tension" : "jauge",
               (m.drapeaux & 1) ? 1 : 0, (m.drapeaux & 2) ? 1 : 0, (m.drapeaux & 4) ? 1 : 0,
               m.reveils_bouton, m.reveils_ecran, m.ignores, m.veille_pourcent,
               m.reveils_min == 0xFFFF ? -1 : static_cast<int>(m.reveils_min));
    }
    printf("HIST fin (%d mesures)\n", nb);
}

} // namespace montre
