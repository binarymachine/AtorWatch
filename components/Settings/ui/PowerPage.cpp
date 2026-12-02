/*
 * SPDX-FileCopyrightText: 2026 Waveshare
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "PowerPage.hpp"

#include "../Settings.hpp"
#include "SettingsUI.hpp"
#include "system_status.hpp"
#include "montre.hpp"

#ifdef ESP_UTILS_LOG_TAG
#undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BS:PowerPage"
#include "esp_lib_utils.h"

LV_IMG_DECLARE(battery);

namespace esp_brookesia::apps {

namespace {

lv_obj_t *getValueLabel(lv_obj_t *row)
{
    if (row == nullptr) {
        return nullptr;
    }
    const uint32_t child_count = lv_obj_get_child_count(row);
    return child_count > 0 ? lv_obj_get_child(row, static_cast<int32_t>(child_count - 1)) : nullptr;
}

// Ligne d'information avec la police à accents.
lv_obj_t *addInfoRowFr(lv_obj_t *list, const char *name, const char *value, lv_style_t &style)
{
    lv_obj_t *row = settings_ui::add_info_row(list, nullptr, name, value, style);
    const uint32_t n = lv_obj_get_child_count(row);
    if (n >= 2) {
        lv_obj_set_style_text_font(lv_obj_get_child(row, static_cast<int32_t>(n - 2)), &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_font(lv_obj_get_child(row, static_cast<int32_t>(n - 1)), &montserrat_fr_22, LV_PART_MAIN);
    }
    return row;
}

const char *chargeStateText(const brookesia::system_status::Snapshot &snapshot)
{
    if (!snapshot.battery_present) {
        return "No battery";
    }

    switch (snapshot.battery_power_state) {
    case brookesia::system_status::BatteryPowerState::CHARGING:
        switch (snapshot.charger_status) {
        case 1:
            return "Pre-charging";
        case 2:
            return "Charging (CC)";
        case 3:
            return "Charging (CV)";
        default:
            return "Charging";
        }
    case brookesia::system_status::BatteryPowerState::DISCHARGING:
        return "Discharging";
    case brookesia::system_status::BatteryPowerState::STANDBY:
        return snapshot.charger_status == 4 ? "Charged" : "Standby";
    case brookesia::system_status::BatteryPowerState::UNKNOWN:
    default:
        return snapshot.charger_status == 4 ? "Charged" : "Unknown";
    }
}

} // namespace

PowerPage *PowerPage::_instance = nullptr;

PowerPage *PowerPage::requestInstance(bool use_status_bar, bool use_navigation_bar)
{
    if (_instance == nullptr) {
        _instance = new PowerPage(use_status_bar, use_navigation_bar);
    }
    return _instance;
}

PowerPage::PowerPage(bool use_status_bar, bool use_navigation_bar)
    : App("Power", nullptr, true, use_status_bar, use_navigation_bar)
{
}

PowerPage::~PowerPage()
{
}

bool PowerPage::run()
{
    ESP_UTILS_LOGD("PowerPage Run");
    if (page_root != nullptr) {
        close();
    }
    lv_obj_clean(lv_screen_active());

    page_root = settings_ui::create_page(lv_screen_active());
    settings_ui::create_header(page_root, "Power & Network", [](lv_event_t *event) {
        (void)event;
        lv_async_call([](void *param) {
            (void)param;
            Settings::requestInstance()->showRootPage();
        }, nullptr);
    });

    settings_ui::init_list_styles(style_list, style_row, style_section, style_pressed);
    list = settings_ui::create_content_list(page_root);
    lv_obj_add_style(list, &style_list, LV_PART_MAIN);

    settings_ui::add_section(list, "Battery", style_section);
    percent_value = getValueLabel(
        settings_ui::add_info_row(list, &battery, "Level", "--", style_row)
    );
    charge_value = getValueLabel(
        settings_ui::add_info_row(list, nullptr, "State", "Measuring...", style_row)
    );
    present_value = getValueLabel(
        settings_ui::add_info_row(list, nullptr, "Present", "Unknown", style_row)
    );
    // Tension de la batterie et réglage « Recharge rapide ».
    voltage_value = getValueLabel(
        settings_ui::add_info_row(list, nullptr, "Tension", "--", style_row)
    );
    {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_add_style(row, &style_row, LV_PART_MAIN);
        lv_obj_set_size(row, lv_pct(100), settings_ui::ROW_HEIGHT + 60);
        lv_obj_set_style_pad_hor(row, 20, LV_PART_MAIN);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *title = lv_label_create(row);
        lv_label_set_text(title, "Recharge rapide");
        lv_obj_set_style_text_font(title, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(title, lv_color_hex(settings_ui::COLOR_PRIMARY_TEXT), LV_PART_MAIN);
        lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 6);
        lv_obj_t *hint = lv_label_create(row);
        lv_label_set_text(hint, "400 mA au lieu de 200 mA, seulement pour une batterie de 400 mAh ou plus");
        lv_obj_set_width(hint, lv_pct(100));
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_font(hint, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(hint, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), LV_PART_MAIN);
        lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, 0, -6);
        lv_obj_t *sw = lv_switch_create(row);
        lv_obj_align(sw, LV_ALIGN_TOP_RIGHT, 0, 4);
        lv_obj_set_style_bg_color(sw, lv_color_hex(settings_ui::COLOR_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
        if (brookesia::system_status::fast_charge()) {
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(sw, [](lv_event_t *e) {
            lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
            brookesia::system_status::set_fast_charge(lv_obj_has_state(target, LV_STATE_CHECKED));
        }, LV_EVENT_VALUE_CHANGED, nullptr);
    }

    // Les deux pourcentages, la source du pourcentage affiché (« Level ») et le
    // bouton « Nouvelle batterie » (deux appuis : le premier demande de confirmer).
    gauge_value = getValueLabel(addInfoRowFr(list, "Jauge de la puce", "--", style_row));
    voltage_percent_value = getValueLabel(addInfoRowFr(list, "Selon la tension", "--", style_row));
    source_value = getValueLabel(addInfoRowFr(list, "Affiché selon", "--", style_row));
    {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_add_style(row, &style_row, LV_PART_MAIN);
        lv_obj_set_size(row, lv_pct(100), settings_ui::ROW_HEIGHT + 90);
        lv_obj_set_style_pad_hor(row, 20, LV_PART_MAIN);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *btn = lv_button_create(row);
        lv_obj_set_size(btn, lv_pct(100), 56);
        lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 6);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x343438), LV_PART_MAIN);
        lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
        new_battery_label = lv_label_create(btn);
        lv_label_set_text(new_battery_label, "Nouvelle batterie");
        lv_obj_set_style_text_font(new_battery_label, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(new_battery_label, lv_color_hex(settings_ui::COLOR_ACCENT), LV_PART_MAIN);
        lv_obj_center(new_battery_label);
        lv_obj_t *hint = lv_label_create(row);
        lv_label_set_text(hint, "Après un changement de batterie : jauge remise à zéro, pourcentage selon la tension");
        lv_obj_set_width(hint, lv_pct(100));
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_font(hint, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(hint, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), LV_PART_MAIN);
        lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, 0, -6);
        new_battery_confirm = false;
        lv_obj_add_event_cb(btn, [](lv_event_t *e) {
            auto *page = static_cast<PowerPage *>(lv_event_get_user_data(e));
            if (page == nullptr || page->new_battery_label == nullptr) {
                return;
            }
            if (!page->new_battery_confirm) {
                page->new_battery_confirm = true;
                lv_label_set_text(page->new_battery_label, "Confirmer ?");
                return;
            }
            page->new_battery_confirm = false;
            brookesia::system_status::new_battery();
            lv_label_set_text(page->new_battery_label, "Fait : selon la tension");
        }, LV_EVENT_CLICKED, this);
    }

    settings_ui::add_section(list, "Network", style_section);
    wifi_value = getValueLabel(
        settings_ui::add_info_row(list, nullptr, "Wi-Fi", "Disconnected", style_row)
    );
    rssi_value = getValueLabel(
        settings_ui::add_info_row(list, nullptr, "Signal", "--", style_row)
    );

    refreshValues();
    refresh_timer = lv_timer_create(refreshTimerCallback, 1000, this);
    return refresh_timer != nullptr;
}

bool PowerPage::back()
{
    ESP_UTILS_LOGD("PowerPage Back");
    Settings::requestInstance()->showRootPage();
    return true;
}

bool PowerPage::close()
{
    ESP_UTILS_LOGD("PowerPage Close");
    if (refresh_timer != nullptr) {
        lv_timer_delete(refresh_timer);
        refresh_timer = nullptr;
    }

    if (page_root != nullptr) {
        lv_obj_delete(page_root);
        page_root = nullptr;
        list = nullptr;
        percent_value = nullptr;
        charge_value = nullptr;
        present_value = nullptr;
        voltage_value = nullptr;
        gauge_value = nullptr;
        voltage_percent_value = nullptr;
        source_value = nullptr;
        new_battery_label = nullptr;
        wifi_value = nullptr;
        rssi_value = nullptr;
        settings_ui::reset_list_styles(style_list, style_row, style_section, style_pressed);
    }
    return true;
}

void PowerPage::refreshTimerCallback(lv_timer_t *timer)
{
    auto *page = static_cast<PowerPage *>(lv_timer_get_user_data(timer));
    if (page != nullptr) {
        page->refreshValues();
    }
}

void PowerPage::refreshValues()
{
    if (percent_value == nullptr || charge_value == nullptr || present_value == nullptr ||
            wifi_value == nullptr || rssi_value == nullptr) {
        return;
    }

    brookesia::system_status::Snapshot snapshot = {};
    if (!brookesia::system_status::get_snapshot(snapshot)) {
        lv_label_set_text(percent_value, "--");
        lv_label_set_text(charge_value, "Unavailable");
        lv_label_set_text(present_value, "Unknown");
        lv_label_set_text(wifi_value, "Unavailable");
        lv_label_set_text(rssi_value, "--");
        return;
    }

    if (!snapshot.battery_valid) {
        lv_label_set_text(percent_value, "--");
        lv_label_set_text(charge_value, "Unknown");
        lv_label_set_text(present_value, "Unknown");
    } else if (!snapshot.battery_present) {
        lv_label_set_text(percent_value, "--");
        lv_label_set_text(charge_value, "No battery");
        lv_label_set_text(present_value, "No");
    } else {
        lv_label_set_text_fmt(percent_value, "%d%%", snapshot.battery_percent);
        lv_label_set_text(charge_value, chargeStateText(snapshot));
        lv_label_set_text(present_value, "Yes");
    }
    if (voltage_value != nullptr) {
        if (snapshot.battery_valid && snapshot.battery_present && snapshot.battery_voltage_mv > 0) {
            const int c = (snapshot.battery_voltage_mv + 5) / 10;
            lv_label_set_text_fmt(voltage_value, "%d,%02d V", c / 100, c % 100);
        } else {
            lv_label_set_text(voltage_value, "--");
        }
    }


    if (gauge_value != nullptr && voltage_percent_value != nullptr && source_value != nullptr) {
        const bool ok = snapshot.battery_valid && snapshot.battery_present;
        if (ok && snapshot.battery_gauge_percent >= 0) {
            lv_label_set_text_fmt(gauge_value, "%d %%", snapshot.battery_gauge_percent);
        } else {
            lv_label_set_text(gauge_value, "--");
        }
        if (ok && snapshot.battery_voltage_percent >= 0) {
            const int c = (snapshot.battery_rest_mv + 5) / 10;
            lv_label_set_text_fmt(voltage_percent_value, "%d %% (%d,%02d V)", snapshot.battery_voltage_percent,
                                  c / 100, c % 100);
        } else {
            lv_label_set_text(voltage_percent_value, "--");
        }
        lv_label_set_text(source_value, !ok ? "--" : (snapshot.battery_source == 1 ? "la tension" : "la jauge"));
    }

    if (!snapshot.wifi_enabled) {
        lv_label_set_text(wifi_value, "Off");
        lv_label_set_text(rssi_value, "--");
    } else if (snapshot.wifi_connected) {
        lv_label_set_text(wifi_value, "Connected");
        if (snapshot.wifi_rssi > -127) {
            lv_label_set_text_fmt(rssi_value, "%d dBm", snapshot.wifi_rssi);
        } else {
            lv_label_set_text(rssi_value, "Acquiring...");
        }
    } else {
        lv_label_set_text(wifi_value, "Disconnected");
        lv_label_set_text(rssi_value, "--");
    }
}

} // namespace esp_brookesia::apps
