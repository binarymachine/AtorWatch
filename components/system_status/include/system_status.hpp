/*
 * SPDX-FileCopyrightText: 2026 Waveshare
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

#include "esp_err.h"
#include "esp_wifi_types_generic.h"

namespace esp_brookesia::systems::phone {
class StatusBar;
}

namespace brookesia::system_status {

enum class BatteryPowerState : uint8_t {
    UNKNOWN = 0,
    STANDBY,
    CHARGING,
    DISCHARGING,
};

struct Snapshot {
    bool battery_valid = false;
    bool battery_present = false;
    int battery_percent = -1;
    bool charging = false;
    BatteryPowerState battery_power_state = BatteryPowerState::UNKNOWN;
    uint8_t charger_status = 0;
    bool wifi_enabled = false;
    bool wifi_connected = false;
    int wifi_rssi = -127;
    // Ajouts : tension de la batterie et présence de l'USB.
    int battery_voltage_mv = -1;
    bool vbus_present = false;
    // Battery_percent est le pourcentage affiché ; il vient de la jauge de l'AXP2101
    // ou, si elle n'est pas jugée fiable, de la tension (courbe LiPo 4,2 V au repos).
    int battery_gauge_percent = -1;     // jauge de la puce
    int battery_voltage_percent = -1;   // calculé à partir de la tension corrigée
    int battery_rest_mv = -1;           // tension corrigée (estimation au repos)
    uint8_t battery_source = 0;         // 0 = jauge, 1 = tension
};

/**
 * Start real board-status monitoring.
 *
 * The caller retains ownership of status_bar, which must remain alive until
 * stop() is called. The AXP2101 is read through the BSP I2C bus and Wi-Fi
 * state is sourced from native ESP-IDF Wi-Fi/IP events plus AP RSSI polling.
 */
esp_err_t start(
    esp_brookesia::systems::phone::StatusBar *status_bar,
    uint32_t refresh_period_ms = 1000
);

esp_err_t stop();

/** Return the most recent hardware snapshot. */
bool get_snapshot(Snapshot &snapshot);

/**
 * Apply and persist the system-wide Wi-Fi switch state.
 *
 * The resident monitor owns STA start/stop and reconnection. UI applications
 * should use this entry point rather than starting or stopping the driver
 * directly.
 */
esp_err_t set_wifi_enabled(bool enabled);

/** Connect using a new STA configuration under the resident reconnect policy. */
esp_err_t connect_wifi(const wifi_config_t &config);

/** Request a connection attempt using the currently stored STA configuration. */
esp_err_t request_wifi_connect();

/**
 * Wi-Fi allumé un moment (mise à l'heure de la nuit) sans toucher au réglage Wi-Fi
 * gardé en NVS ; false le recoupe si le réglage est sur arrêt.
 */
esp_err_t set_wifi_temporary(bool on);

/** Allume ou coupe la sortie ALDO2 de l'AXP2101 (alimentation de l'écran). */
esp_err_t set_display_power(bool on);

/**
 * Coupe (true) ou rallume (false, état de l'AXP2101 au démarrage) les sorties inutilisées de l'AXP2101
 * (ALDO3 vibreur, ALDO4, BLDO1, BLDO2, CPUSLDO, DLDO1, DLDO2). Ne touche ni ALDO1, ni ALDO2, ni les DCDC.
 */
esp_err_t set_unused_ldo_off(bool off);

/** Lit des registres bruts de l'AXP2101 (journal de débogage). */
esp_err_t read_pmu_registers(uint8_t reg, uint8_t *data, uint8_t len);

/** « Recharge rapide » (400 mA) ou normale (200 mA), gardé en NVS. */
esp_err_t set_fast_charge(bool fast);
bool fast_charge();

/** Écran allumé ou éteint (correction de la tension, contrôle de la jauge au repos). */
void set_display_on(bool on);

/**
 * Bouton « Nouvelle batterie ». Remet la jauge de l'AXP2101 à zéro (REG17 bit 2, comme
 * XPowersLib avant de charger un modèle de batterie) et affiche le pourcentage selon la tension
 * jusqu'à ce que la jauge redevienne cohérente. Ne touche ni à la tension de fin de charge ni au
 * courant de charge.
 */
esp_err_t new_battery();

/** Contrôles de la jauge (de suite) : cohérents, et en fort écart. */
void gauge_checks(int &good, int &bad);

} // namespace brookesia::system_status
