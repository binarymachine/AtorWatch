#include "DisplayPage.hpp"
#include "SettingsUI.hpp"
#include "esp_log.h"
#include "../Settings.hpp"
#include "montre.hpp"

#define ESP_UTILS_LOG_TAG "BS:DisplayPage"
#include "esp_lib_utils.h"

namespace esp_brookesia::apps
{
    DisplayPage *DisplayPage::_instance = nullptr;

    DisplayPage *DisplayPage::requestInstance(bool use_status_bar, bool use_navigation_bar)
    {
        if (_instance == nullptr)
        {
            _instance = new DisplayPage(use_status_bar, use_navigation_bar);
        }
        return _instance;
    }

    DisplayPage::DisplayPage(bool use_status_bar, bool use_navigation_bar)
        : App("Display", nullptr, true, use_status_bar, use_navigation_bar),
          page_root(nullptr), label(nullptr), list1(nullptr)
    {
    }

    DisplayPage::~DisplayPage()
    {
    }

    bool DisplayPage::run()
    {
        ESP_UTILS_LOGD("DisplayPage Run");
        lv_obj_clean(lv_scr_act());
        if (reveils_timer != nullptr) {
            lv_timer_delete(reveils_timer);
            reveils_timer = nullptr;
        }
        reveils_label = nullptr;

        page_root = settings_ui::create_page(lv_scr_act());
        settings_ui::create_header(page_root, "Display", [](lv_event_t *e) {
            (void)e;
            lv_async_call([](void *param) {
                (void)param;
                Settings::requestInstance()->showRootPage();
            }, nullptr);
        });

        settings_ui::init_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);
        list1 = settings_ui::create_content_list(page_root);
        lv_obj_add_style(list1, &style_list, LV_PART_MAIN);

        settings_ui::add_section(list1, "Screen", style_list_text);

        lv_obj_t *slider_container = lv_obj_create(list1);
        lv_obj_add_style(slider_container, &style_list_btn, LV_PART_MAIN);
        lv_obj_set_size(slider_container, lv_pct(100), settings_ui::CONTROL_PANEL_HEIGHT);
        lv_obj_set_style_pad_all(slider_container, 20, LV_PART_MAIN);
        lv_obj_clear_flag(slider_container, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(slider_container, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *title = lv_label_create(slider_container);
        lv_label_set_text(title, "Brightness");
        lv_obj_set_style_text_font(title, &lv_font_montserrat_24, LV_PART_MAIN);
        lv_obj_set_style_text_color(title, lv_color_hex(settings_ui::COLOR_PRIMARY_TEXT), LV_PART_MAIN);
        lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

        int32_t value = bsp_display_brightness_get();
        if (value < 20) {
            value = 20;
        } else if (value > 100) {
            value = 100;
        }

        label = lv_label_create(slider_container);
        lv_label_set_text_fmt(label, "%ld%%", static_cast<long>(value));
        lv_obj_set_style_text_font(label, &lv_font_montserrat_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, lv_color_hex(settings_ui::COLOR_ACCENT), LV_PART_MAIN);
        lv_obj_align(label, LV_ALIGN_TOP_RIGHT, 0, 1);

        lv_obj_t *brightness_slider = lv_slider_create(slider_container);
        lv_obj_set_width(brightness_slider, lv_pct(100));
        lv_obj_set_height(brightness_slider, 14);
        lv_obj_align(brightness_slider, LV_ALIGN_BOTTOM_MID, 0, -5);
        lv_slider_set_range(brightness_slider, 20, 100);
        lv_slider_set_value(brightness_slider, value, LV_ANIM_OFF);

        lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(0x505050), LV_PART_MAIN);
        lv_obj_set_style_bg_color(brightness_slider, lv_color_hex(settings_ui::COLOR_ACCENT), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(brightness_slider, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_pad_all(brightness_slider, 7, LV_PART_KNOB);
        lv_obj_set_style_radius(brightness_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
        lv_obj_add_event_cb(brightness_slider, event_handler_cb, LV_EVENT_VALUE_CHANGED, this);

        add_watch_settings();
        return true;
    }

    // Réglages de la montre (en français, police avec accents).
    namespace
    {
        constexpr uint32_t DELAIS_S[] = {5, 10, 15, 30, 60, 300, 0};
        constexpr const char *DELAIS_TEXTE = "5 secondes\n10 secondes\n15 secondes\n30 secondes\n1 minute\n5 minutes\nJamais";
        // Réveil par l'écran (même ordre que montre::reveil::Mode).
        constexpr const char *REVEIL_TEXTE = "Double appui\nSimple appui\nJamais (boutons seuls)";
        // Sommeil profond après ce délai écran éteint (0 = jamais).
        constexpr uint32_t SOMMEIL_MIN[] = {30, 60, 120, 240, 0};
        constexpr const char *SOMMEIL_TEXTE = "30 minutes\n1 heure\n2 heures\n4 heures\nJamais";

        lv_obj_t *watch_dropdown(lv_obj_t *row, const char *options)
        {
            lv_obj_t *dd = lv_dropdown_create(row);
            lv_dropdown_set_options(dd, options);
            lv_obj_set_width(dd, lv_pct(100));
            lv_obj_align(dd, LV_ALIGN_BOTTOM_MID, 0, -2);
            lv_obj_set_style_text_font(dd, &montserrat_fr_22, LV_PART_MAIN);
            lv_obj_set_style_bg_color(dd, lv_color_hex(0x343438), LV_PART_MAIN);
            lv_obj_set_style_text_color(dd, lv_color_hex(settings_ui::COLOR_PRIMARY_TEXT), LV_PART_MAIN);
            lv_obj_set_style_border_width(dd, 0, LV_PART_MAIN);
            lv_obj_set_style_text_font(dd, &lv_font_montserrat_22, LV_PART_INDICATOR);
            lv_obj_set_style_text_font(lv_dropdown_get_list(dd), &montserrat_fr_22, LV_PART_MAIN);
            return dd;
        }

        lv_obj_t *watch_row(lv_obj_t *list, lv_style_t &row_style, const char *text)
        {
            lv_obj_t *row = lv_obj_create(list);
            lv_obj_add_style(row, &row_style, LV_PART_MAIN);
            lv_obj_set_size(row, lv_pct(100), settings_ui::ROW_HEIGHT);
            lv_obj_set_style_pad_hor(row, 20, LV_PART_MAIN);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t *label = lv_label_create(row);
            lv_label_set_text(label, text);
            lv_obj_set_style_text_font(label, &montserrat_fr_22, LV_PART_MAIN);
            lv_obj_set_style_text_color(label, lv_color_hex(settings_ui::COLOR_PRIMARY_TEXT), LV_PART_MAIN);
            lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
            return row;
        }
    }

    void DisplayPage::add_watch_settings()
    {
        lv_obj_t *section = settings_ui::add_section(list1, "Montre", style_list_text);
        (void)section;

        // Le choix du cadran se fait dans l'application « Cadrans ».
        lv_obj_t *row2 = watch_row(list1, style_list_btn, "Extinction de l\u2019écran");
        lv_obj_set_height(row2, settings_ui::ROW_HEIGHT + 40);
        lv_obj_t *label2 = lv_obj_get_child(row2, 0);
        lv_obj_align(label2, LV_ALIGN_TOP_LEFT, 0, 4);
        lv_obj_t *dd = lv_dropdown_create(row2);
        lv_dropdown_set_options(dd, DELAIS_TEXTE);
        lv_obj_set_width(dd, lv_pct(100));
        lv_obj_align(dd, LV_ALIGN_BOTTOM_MID, 0, -2);
        lv_obj_set_style_text_font(dd, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_bg_color(dd, lv_color_hex(0x343438), LV_PART_MAIN);
        lv_obj_set_style_text_color(dd, lv_color_hex(settings_ui::COLOR_PRIMARY_TEXT), LV_PART_MAIN);
        lv_obj_set_style_border_width(dd, 0, LV_PART_MAIN);
        // La flèche vient de la police Montserrat d'origine (symboles LVGL).
        lv_obj_set_style_text_font(dd, &lv_font_montserrat_22, LV_PART_INDICATOR);
        lv_obj_t *dd_list = lv_dropdown_get_list(dd);
        lv_obj_set_style_text_font(dd_list, &montserrat_fr_22, LV_PART_MAIN);
        const uint32_t actuel = montre::extinction_s();
        for (uint32_t i = 0; i < sizeof(DELAIS_S) / sizeof(DELAIS_S[0]); ++i) {
            if (DELAIS_S[i] == actuel) {
                lv_dropdown_set_selected(dd, i);
            }
        }
        lv_obj_add_event_cb(dd, [](lv_event_t *e) {
            lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
            const uint32_t i = lv_dropdown_get_selected(target);
            if (i < sizeof(DELAIS_S) / sizeof(DELAIS_S[0])) {
                montre::definir_extinction_s(DELAIS_S[i]);
            }
        }, LV_EVENT_VALUE_CHANGED, nullptr);

        // Réveil par l'écran (double appui par défaut) et réveils du jour.
        lv_obj_t *row3 = watch_row(list1, style_list_btn, "Réveil par l\u2019écran");
        lv_obj_set_height(row3, settings_ui::ROW_HEIGHT + 40);
        lv_obj_align(lv_obj_get_child(row3, 0), LV_ALIGN_TOP_LEFT, 0, 4);
        lv_obj_t *dd3 = lv_dropdown_create(row3);
        lv_dropdown_set_options(dd3, REVEIL_TEXTE);
        lv_obj_set_width(dd3, lv_pct(100));
        lv_obj_align(dd3, LV_ALIGN_BOTTOM_MID, 0, -2);
        lv_obj_set_style_text_font(dd3, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_bg_color(dd3, lv_color_hex(0x343438), LV_PART_MAIN);
        lv_obj_set_style_text_color(dd3, lv_color_hex(settings_ui::COLOR_PRIMARY_TEXT), LV_PART_MAIN);
        lv_obj_set_style_border_width(dd3, 0, LV_PART_MAIN);
        lv_obj_set_style_text_font(dd3, &lv_font_montserrat_22, LV_PART_INDICATOR);
        lv_obj_set_style_text_font(lv_dropdown_get_list(dd3), &montserrat_fr_22, LV_PART_MAIN);
        lv_dropdown_set_selected(dd3, montre::reveil_mode());
        lv_obj_add_event_cb(dd3, [](lv_event_t *e) {
            lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
            montre::definir_reveil_mode(static_cast<uint8_t>(lv_dropdown_get_selected(target)));
        }, LV_EVENT_VALUE_CHANGED, nullptr);

        // Sommeil profond (2 h par défaut) et heure par Internet chaque nuit (arrêt par défaut).
        lv_obj_t *row5 = watch_row(list1, style_list_btn, "Sommeil profond après");
        lv_obj_set_height(row5, settings_ui::ROW_HEIGHT + 40);
        lv_obj_align(lv_obj_get_child(row5, 0), LV_ALIGN_TOP_LEFT, 0, 4);
        lv_obj_t *dd5 = watch_dropdown(row5, SOMMEIL_TEXTE);
        const uint32_t sommeil = montre::sommeil_profond_min();
        for (uint32_t i = 0; i < sizeof(SOMMEIL_MIN) / sizeof(SOMMEIL_MIN[0]); ++i) {
            if (SOMMEIL_MIN[i] == sommeil) {
                lv_dropdown_set_selected(dd5, i);
            }
        }
        lv_obj_add_event_cb(dd5, [](lv_event_t *e) {
            lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
            const uint32_t i = lv_dropdown_get_selected(target);
            if (i < sizeof(SOMMEIL_MIN) / sizeof(SOMMEIL_MIN[0])) {
                montre::definir_sommeil_profond_min(SOMMEIL_MIN[i]);
            }
        }, LV_EVENT_VALUE_CHANGED, nullptr);

        lv_obj_t *row6 = watch_row(list1, style_list_btn, "Heure par Internet\nchaque nuit (4 h)");
        lv_obj_set_height(row6, settings_ui::ROW_HEIGHT + 30);
        lv_obj_t *sw6 = lv_switch_create(row6);
        lv_obj_align(sw6, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_style_bg_color(sw6, lv_color_hex(settings_ui::COLOR_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
        if (montre::heure_internet_jour()) {
            lv_obj_add_state(sw6, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(sw6, [](lv_event_t *e) {
            lv_obj_t *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
            montre::definir_heure_internet_jour(lv_obj_has_state(target, LV_STATE_CHECKED));
        }, LV_EVENT_VALUE_CHANGED, nullptr);

        lv_obj_t *row4 = watch_row(list1, style_list_btn, "Réveils aujourd\u2019hui");
        lv_obj_set_height(row4, settings_ui::ROW_HEIGHT + 30);
        lv_obj_align(lv_obj_get_child(row4, 0), LV_ALIGN_TOP_LEFT, 0, 4);
        reveils_label = lv_label_create(row4);
        lv_obj_set_width(reveils_label, lv_pct(100));
        lv_label_set_long_mode(reveils_label, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_font(reveils_label, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(reveils_label, lv_color_hex(settings_ui::COLOR_SECONDARY_TEXT), LV_PART_MAIN);
        lv_obj_align(reveils_label, LV_ALIGN_BOTTOM_LEFT, 0, -6);
        refresh_reveils();
        reveils_timer = lv_timer_create([](lv_timer_t *t) {
            auto *page = static_cast<DisplayPage *>(lv_timer_get_user_data(t));
            if (page != nullptr) {
                page->refresh_reveils();
            }
        }, 1000, this);
    }

    void DisplayPage::refresh_reveils()
    {
        if (reveils_label == nullptr) {
            return;
        }
        const montre::ReveilsJour r = montre::veille_reveils_jour();
        const unsigned long total = static_cast<unsigned long>(r.bouton + r.ecran);
        lv_label_set_text_fmt(reveils_label, "%lu : boutons %lu, écran %lu (ignorés %lu)", total,
                              static_cast<unsigned long>(r.bouton), static_cast<unsigned long>(r.ecran),
                              static_cast<unsigned long>(r.ignores));
    }

    void DisplayPage::event_handler_cb(lv_event_t *e)
    {
        DisplayPage *instance = static_cast<DisplayPage *>(lv_event_get_user_data(e));
        lv_obj_t *slider = static_cast<lv_obj_t *>(lv_event_get_target(e));
        if (instance == nullptr || slider == nullptr || !lv_obj_has_class(slider, &lv_slider_class)) {
            return;
        }

        const int32_t value = lv_slider_get_value(slider);
        if (instance->label != nullptr) {
            lv_label_set_text_fmt(instance->label, "%ld%%", static_cast<long>(value));
        }
        bsp_display_brightness_set(value);
    }

    bool DisplayPage::back()
    {
        ESP_UTILS_LOGD("DisplayPage Back");
        Settings::requestInstance()->showRootPage();
        return true;
    }

    bool DisplayPage::close()
    {
        ESP_UTILS_LOGD("DisplayPage Close");
        if (reveils_timer != nullptr) {
            lv_timer_delete(reveils_timer);
            reveils_timer = nullptr;
        }
        reveils_label = nullptr;
        if (page_root != nullptr)
        {
            lv_obj_del(page_root);
            page_root = nullptr;
            label = nullptr;
            list1 = nullptr;
            settings_ui::reset_list_styles(style_list, style_list_btn, style_list_text, style_list_btn_pressed);
        }
        return true;
    }

} // namespace esp_brookesia::apps
