/*
 * Heure de la montre.
 *  - fuseau de Paris (heure d'été / d'hiver automatique) ;
 *  - au démarrage, l'heure est relue dans la RTC PCF85063 (pile de la montre),
 *    donc elle est juste même sans Wi-Fi ;
 *  - quand le SNTP (Internet) donne l'heure, elle est réécrite dans la RTC.
 * La RTC garde l'heure locale (comme l'appli « RTC » d'origine de Waveshare).
 * Sans sommeil profond, la montre ne redémarre plus chaque nuit, donc l'heure n'est plus relue
 * dans la RTC chaque nuit (elle l'était au réveil du sommeil profond). Écran éteint, l'heure du processeur
 * avance en veille légère sur l'horloge lente interne (oscillateur RC, pas de quartz) : elle peut dériver.
 * « etat » donne l'écart avec la RTC (temps_ecart_rtc_s) pour le mesurer.
 * −36 s en une journée en mode « Geste du poignet » (−2 s la veille en « Tapoter »). À chaque
 * rallumage de l'écran (une fois par minute au plus), temps_recaler_rtc() relit la RTC (une lecture I2C de
 * 7 octets, ≈ 1 ms) et, si l'écart dépasse 1 s, remet l'heure du processeur sur celle de la RTC. La RTC n'est
 * jamais réécrite à partir du processeur (seulement par Internet ou l'outil USB, comme avant).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cstdlib>
#include <ctime>
#include <sys/time.h>

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pcf85063a.h"

namespace montre {

namespace {

constexpr char TAG[] = "montre_temps";
constexpr char FUSEAU_PARIS[] = "CET-1CEST,M3.5.0,M10.5.0/3";

pcf85063a_dev_t s_rtc = {};
bool s_rtc_ok = false;
std::atomic<int> s_source{0};
std::atomic<int> s_nb_synchro{0};   //
// Heure du processeur remise sur la RTC.
constexpr int64_t RECALAGE_INTERVALLE_US = 60LL * 1000000;
constexpr int64_t RECALAGE_MAX_S = 1800;     // au-delà de 30 min, ce n'est pas une dérive : pas de correction
int64_t s_recalage_verif_us = 0;              // dernière vérification (esp_timer) ; 0 = jamais
std::atomic<uint32_t> s_recalages{0};         // corrections faites depuis le démarrage
std::atomic<int64_t> s_recalage_dernier_s{0}; // écart corrigé la dernière fois (processeur moins RTC)
std::atomic<uint32_t> s_recalage_verifs{0};   // vérifications faites

bool ouvrir_rtc()
{
    if (s_rtc_ok) {
        return true;
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus == nullptr) {
        return false;
    }
    const esp_err_t err = pcf85063a_init(&s_rtc, bus, PCF85063A_ADDRESS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RTC PCF85063 absente : %s", esp_err_to_name(err));
        return false;
    }
    s_rtc_ok = true;
    return true;
}

} // namespace

void temps_init()
{
    setenv("TZ", FUSEAU_PARIS, 1);
    tzset();

    if (!ouvrir_rtc()) {
        return;
    }
    pcf85063a_datetime_t dt = {};
    const esp_err_t err = pcf85063a_get_time_date(&s_rtc, &dt);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Lecture de la RTC impossible : %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "RTC : %04u-%02u-%02u %02u:%02u:%02u", dt.year, dt.month, dt.day, dt.hour, dt.min, dt.sec);
    if (dt.year < 2025 || dt.year > 2069 || dt.month < 1 || dt.month > 12 || dt.day < 1 || dt.day > 31) {
        ESP_LOGW(TAG, "RTC pas encore réglée : on attend l'heure d'Internet");
        return;
    }
    struct tm t = {};
    t.tm_year = dt.year - 1900;
    t.tm_mon = dt.month - 1;
    t.tm_mday = dt.day;
    t.tm_hour = dt.hour;
    t.tm_min = dt.min;
    t.tm_sec = dt.sec;
    t.tm_isdst = -1;
    const time_t secondes = mktime(&t);
    if (secondes == static_cast<time_t>(-1)) {
        return;
    }
    struct timeval tv = {.tv_sec = secondes, .tv_usec = 0};
    settimeofday(&tv, nullptr);
    s_source.store(1);
    ESP_LOGI(TAG, "Heure reprise de la RTC");
}

void temps_definir(time_t secondes)
{
    struct timeval tv = {.tv_sec = secondes, .tv_usec = 0};
    settimeofday(&tv, nullptr);
    ESP_LOGI(TAG, "Heure donnée par l'outil de contrôle USB");
    temps_sntp_synchronise();
    s_source.store(3);
}

void temps_sntp_synchronise()
{
    // Le fuseau a pu être modifié par un autre code : on le remet.
    setenv("TZ", FUSEAU_PARIS, 1);
    tzset();
    s_source.store(2);
    s_nb_synchro.fetch_add(1);

    const time_t maintenant = time(nullptr);
    struct tm t = {};
    localtime_r(&maintenant, &t);
    ESP_LOGI(TAG, "Heure Internet reçue : %04d-%02d-%02d %02d:%02d:%02d (%s)", t.tm_year + 1900, t.tm_mon + 1,
             t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, t.tm_isdst > 0 ? "heure d'été" : "heure d'hiver");
    if (!ouvrir_rtc()) {
        return;
    }
    const pcf85063a_datetime_t dt = {
        .year = static_cast<uint16_t>(t.tm_year + 1900),
        .month = static_cast<uint8_t>(t.tm_mon + 1),
        .day = static_cast<uint8_t>(t.tm_mday),
        .dotw = static_cast<uint8_t>(t.tm_wday),
        .hour = static_cast<uint8_t>(t.tm_hour),
        .min = static_cast<uint8_t>(t.tm_min),
        .sec = static_cast<uint8_t>(t.tm_sec),
    };
    const esp_err_t err = pcf85063a_set_time_date(&s_rtc, dt);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Heure écrite dans la RTC");
    } else {
        ESP_LOGW(TAG, "Écriture de la RTC impossible : %s", esp_err_to_name(err));
    }
}

// Écart en secondes entre l'heure du processeur et celle de la RTC (positif : processeur en
// avance). Lecture seule, rien n'est corrigé. Faux si la RTC est illisible ou pas réglée.
namespace {

// Heure de la RTC en secondes (heure locale gardée par la RTC, convertie par le fuseau). Faux si illisible
// ou pas réglée.
bool lire_rtc_s(time_t &rtc_s)
{
    if (!ouvrir_rtc()) {
        return false;
    }
    pcf85063a_datetime_t dt = {};
    if (pcf85063a_get_time_date(&s_rtc, &dt) != ESP_OK) {
        return false;
    }
    if (dt.year < 2025 || dt.year > 2069 || dt.month < 1 || dt.month > 12 || dt.day < 1 || dt.day > 31) {
        return false;
    }
    struct tm t = {};
    t.tm_year = dt.year - 1900;
    t.tm_mon = dt.month - 1;
    t.tm_mday = dt.day;
    t.tm_hour = dt.hour;
    t.tm_min = dt.min;
    t.tm_sec = dt.sec;
    t.tm_isdst = -1;
    const time_t rtc = mktime(&t);
    if (rtc == static_cast<time_t>(-1)) {
        return false;
    }
    rtc_s = rtc;
    return true;
}

} // namespace

bool temps_ecart_rtc_s(int64_t &ecart_s)
{
    const time_t avant = time(nullptr);
    time_t rtc = 0;
    if (!lire_rtc_s(rtc)) {
        return false;
    }
    ecart_s = static_cast<int64_t>(avant) - static_cast<int64_t>(rtc);
    return true;
}

// Appelé à chaque rallumage de l'écran. Une vérification par minute au plus. La RTC ne donne que
// la seconde entière : l'heure du processeur est mise à « seconde de la RTC + 0,5 s » (erreur 0,5 s au plus),
// et seulement si l'écart lu dépasse 1 s (2 s ou plus en secondes entières), pour ne pas la toucher à chaque
// rallumage à cause de l'arrondi. Écart de plus de 30 min : pas corrigé (heure d'été ambiguë, RTC fausse).
void temps_recaler_rtc()
{
    const int64_t maintenant_us = esp_timer_get_time();
    if (s_recalage_verif_us != 0 && maintenant_us - s_recalage_verif_us < RECALAGE_INTERVALLE_US) {
        return;
    }
    s_recalage_verif_us = maintenant_us;
    if (s_source.load() == 0) {
        return;   // heure jamais connue (RTC pas réglée au démarrage) : rien à recaler
    }
    struct timeval avant = {};
    gettimeofday(&avant, nullptr);
    time_t rtc = 0;
    if (!lire_rtc_s(rtc)) {
        return;
    }
    s_recalage_verifs.fetch_add(1);
    const int64_t ecart = static_cast<int64_t>(avant.tv_sec) - static_cast<int64_t>(rtc);
    if (ecart >= -1 && ecart <= 1) {
        return;
    }
    if (ecart > RECALAGE_MAX_S || ecart < -RECALAGE_MAX_S) {
        // Pas une dérive : heure d'été/d'hiver ambiguë dans la RTC (heure locale), ou RTC fausse. On ne touche à rien.
        ESP_LOGW(TAG, "Écart avec la RTC de %+lld s : trop grand pour une dérive, heure non corrigée",
                 static_cast<long long>(ecart));
        return;
    }
    struct timeval tv = {.tv_sec = rtc, .tv_usec = 500000};
    settimeofday(&tv, nullptr);
    s_recalages.fetch_add(1);
    s_recalage_dernier_s.store(ecart);
    ESP_LOGI(TAG, "Heure du processeur remise sur la RTC (écart %+lld s, lecture en %lld ms)",
             static_cast<long long>(ecart), static_cast<long long>((esp_timer_get_time() - maintenant_us) / 1000));
}

// Décale l'heure du processeur seule, la RTC n'est pas touchée,
// pour vérifier la remise à l'heure au rallumage suivant.
void temps_decaler_processeur(int secondes)
{
    struct timeval tv = {};
    gettimeofday(&tv, nullptr);
    tv.tv_sec += secondes;
    settimeofday(&tv, nullptr);
    ESP_LOGI(TAG, "Essai : heure du processeur décalée de %+d s (RTC inchangée)", secondes);
}

void temps_recalage_infos(uint32_t &verifs, uint32_t &corrections, int64_t &dernier_ecart_s)
{
    verifs = s_recalage_verifs.load();
    corrections = s_recalages.load();
    dernier_ecart_s = s_recalage_dernier_s.load();
}

bool temps_valide()
{
    return s_source.load() != 0 || time(nullptr) > 1735689600; // après le 01/01/2025
}

int temps_nb_synchro()
{
    return s_nb_synchro.load();
}

int temps_source()
{
    return s_source.load();
}

} // namespace montre
