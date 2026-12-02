/*
 * Heure de la montre.
 *  - fuseau de Paris (heure d'été / d'hiver automatique) ;
 *  - au démarrage, l'heure est relue dans la RTC PCF85063 (pile de la montre),
 *    donc elle est juste même sans Wi-Fi ;
 *  - quand le SNTP (Internet) donne l'heure, elle est réécrite dans la RTC.
 * La RTC garde l'heure locale (comme l'appli « RTC » d'origine de Waveshare).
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
#include "pcf85063a.h"

namespace montre {

namespace {

constexpr char TAG[] = "montre_temps";
constexpr char FUSEAU_PARIS[] = "CET-1CEST,M3.5.0,M10.5.0/3";

pcf85063a_dev_t s_rtc = {};
bool s_rtc_ok = false;
std::atomic<int> s_source{0};
std::atomic<int> s_nb_synchro{0};   //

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
