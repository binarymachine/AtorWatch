/*
 * Cadran heure façon montre digitale (chiffres à segments DSEG).
 *
 * Le cadran est posé sur le calque « top » de LVGL, au-dessus de l'écran des
 * applications d'origine (Brookesia). Il contient un lv_tileview :
 *   [cadran heure] [(cadran Ator, caché)] [tuile vide]
 * Glisser vers la gauche amène la tuile vide : le cadran se cache et laisse
 * l'écran des applications d'origine (et ses barres) à sa place.
 * Retour au cadran : glisser vers la droite sur la première page des
 * applications, bouton BOOT, ou rallumage de l'écran.
 *
 * Deux styles : NOIR (fond noir, économe sur un écran AMOLED) et LCD (fond
 * gris-vert façon écran à cristaux liquides). Choix gardé en NVS (« montre » / « style »).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <initializer_list>

#include "bsp/esp-bsp.h"
#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "nvs.h"
#include "system_status.hpp"

using esp_brookesia::systems::phone::Phone;

namespace montre {

namespace {

constexpr char TAG[] = "montre_cadran";
constexpr char NVS_ESPACE[] = "montre";


constexpr uint32_t DETAIL_DUREE_MS = 5000;
constexpr int32_t GLISSER_MIN_PX = 90;

struct Couleurs {
    uint32_t fond;
    uint32_t segment;
    uint32_t fantome;   // segments éteints (« 88:88 » à peine visibles)
    uint32_t texte;     // texte secondaire
    uint32_t panneau;   // fond du détail de la batterie
};

// Un cadran de plus = une ligne ici + une valeur dans montre::Style (montre.hpp).
struct StyleCadran {
    const char *nom;
    Couleurs couleurs;
};
constexpr StyleCadran STYLES[] = {
    // Tous les cadrans sur fond noir pur (écran AMOLED : un point noir est éteint) ;
    // le détail de la batterie aussi (fond noir, bord de la couleur des chiffres). LCD : chiffres
    // gris-vert sur noir.
    {"Noir", {0x000000, 0xE6E6E6, 0x161616, 0x8A8A8A, 0x000000}},
    {"LCD gris-vert", {0x000000, 0xA3AD8F, 0x161A12, 0x7C8570, 0x000000}},
    // Cinq cadrans de plus (dessin dans montre_faces.cpp)
    {"Classique", {0x000000, 0xFFFFFF, 0x161616, 0x8A8A8A, 0x000000}},
    {"Sport", {0x000000, 0xFFFFFF, 0x1A2A40, 0x8FA0B8, 0x000000}},
    {"Minimal", {0x000000, 0xE6E6E6, 0x161616, 0x8A8A8A, 0x000000}},
    {"Mixte", {0x000000, 0xFFFFFF, 0x161616, 0x8A8A8A, 0x000000}},
    {"Grand numérique", {0x000000, 0xF5F5F5, 0x161616, 0x8A8A8A, 0x000000}},
};
constexpr int NB_STYLES = sizeof(STYLES) / sizeof(STYLES[0]);

const Couleurs &couleurs_de(Style style)
{
    const int i = static_cast<int>(style);
    return STYLES[(i >= 0 && i < NB_STYLES) ? i : 0].couleurs;
}

Phone *s_phone = nullptr;
lv_display_t *s_display = nullptr;

lv_obj_t *s_racine = nullptr;
lv_obj_t *s_tuiles = nullptr;
lv_obj_t *s_tuile_heure = nullptr;
lv_obj_t *s_tuile_applis = nullptr;

struct Segment {
    lv_obj_t *fantome = nullptr;
    lv_obj_t *valeur = nullptr;
};

Face *s_face = nullptr;
lv_obj_t *s_message = nullptr;
lv_obj_t *s_batterie_faible = nullptr;
int s_faible_affiche = -2;
int s_simulation_pourcent = -1;   // débogage : niveau de batterie simulé (-1 = mesure réelle)
constexpr int SEUIL_BATTERIE_FAIBLE = 20;
lv_obj_t *s_batterie = nullptr;

lv_obj_t *s_detail = nullptr;
lv_obj_t *s_detail_titre = nullptr;
lv_obj_t *s_detail_pourcent = nullptr;
lv_obj_t *s_detail_tension = nullptr;
lv_obj_t *s_detail_etat = nullptr;
lv_obj_t *s_detail_source = nullptr;   // Jauge de la puce et pourcentage selon la tension
lv_obj_t *s_detail_aide = nullptr;
lv_timer_t *s_detail_minuteur = nullptr;

Style s_style = Style::NOIR;
bool s_style_lu = false;

// Dernières valeurs affichées : on ne redessine que ce qui change.
int s_message_affiche = -1;

// Glissement vers la droite sur la première page des applications.
bool s_appui_suivi = false;
lv_point_t s_appui_depart = {0, 0};
uint32_t s_ignorer_jusqua = 0;

const char *const JOURS[] = {"DIM", "LUN", "MAR", "MER", "JEU", "VEN", "SAM"};

const Couleurs &couleurs()
{
    return couleurs_de(s_style);
}

void lire_style()
{
    if (s_style_lu) {
        return;
    }
    s_style_lu = true;
    nvs_handle_t h = 0;
    uint8_t v = 0;
    if (nvs_open(NVS_ESPACE, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "style", &v);
        nvs_close(h);
    }
    s_style = v < NB_STYLES ? static_cast<Style>(v) : Style::NOIR;
}

Segment creer_segment(lv_obj_t *parent, const lv_font_t *police, const char *fantome)
{
    Segment s;
    s.fantome = lv_label_create(parent);
    lv_label_set_text(s.fantome, fantome);
    lv_obj_set_style_text_font(s.fantome, police, LV_PART_MAIN);
    s.valeur = lv_label_create(parent);
    lv_label_set_text(s.valeur, "");
    lv_obj_set_style_text_font(s.valeur, police, LV_PART_MAIN);
    lv_obj_remove_flag(s.fantome, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s.valeur, LV_OBJ_FLAG_CLICKABLE);
    return s;
}

void placer(const Segment &s, lv_align_t align, int32_t x, int32_t y)
{
    lv_obj_align(s.fantome, align, x, y);
    lv_obj_align(s.valeur, align, x, y);
}

void colorer(const Segment &s)
{
    lv_obj_set_style_text_color(s.fantome, lv_color_hex(couleurs().fantome), LV_PART_MAIN);
    lv_obj_set_style_text_color(s.valeur, lv_color_hex(couleurs().segment), LV_PART_MAIN);
}

void appliquer_style()
{
    if (s_tuile_heure == nullptr) {
        return;
    }
    const Couleurs &c = couleurs();
    lv_obj_set_style_bg_color(s_tuile_heure, lv_color_hex(c.fond), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_tuile_heure, LV_OPA_COVER, LV_PART_MAIN);
    // Nouveau dessin du cadran pour le style choisi (le reste reste en place).
    if (s_face != nullptr) {
        lv_obj_delete(face_objet(s_face));
    }
    s_face = face_creer(s_tuile_heure, s_style);
    lv_obj_move_background(face_objet(s_face));
    // Sport : son compteur ouvre le détail de la batterie ; ailleurs, le bas au centre.
    if (s_batterie != nullptr) {
        if (s_style == Style::SPORT) {
            lv_obj_set_size(s_batterie, 90, 90);
            lv_obj_align(s_batterie, LV_ALIGN_CENTER, 0, 80);
            lv_obj_add_flag(s_batterie_faible, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_set_size(s_batterie, 200, 70);
            lv_obj_align(s_batterie, LV_ALIGN_BOTTOM_MID, 0, 0);
            lv_obj_remove_flag(s_batterie_faible, LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_set_style_text_color(s_message, lv_color_hex(c.texte), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_batterie_faible, lv_color_hex(c.segment), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_detail, lv_color_hex(c.panneau), LV_PART_MAIN);
    lv_obj_set_style_border_color(s_detail, lv_color_hex(c.segment), LV_PART_MAIN);
    for (lv_obj_t *l : {s_detail_titre, s_detail_pourcent, s_detail_tension, s_detail_etat}) {
        lv_obj_set_style_text_color(l, lv_color_hex(c.segment), LV_PART_MAIN);
    }
    lv_obj_set_style_text_color(s_detail_aide, lv_color_hex(c.texte), LV_PART_MAIN);
    if (s_detail_source != nullptr) {
        lv_obj_set_style_text_color(s_detail_source, lv_color_hex(c.texte), LV_PART_MAIN);
    }
}

void montrer_barres_systeme(bool montrer)
{
    if (s_phone == nullptr) {
        return;
    }
    lv_obj_t *systeme = s_phone->getDisplay().getSystemScreenObject();
    if (systeme == nullptr) {
        return;
    }
    if (montrer) {
        lv_obj_remove_flag(systeme, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(systeme, LV_OBJ_FLAG_HIDDEN);
    }
}

void fermer_detail()
{
    if (s_detail_minuteur != nullptr) {
        lv_timer_delete(s_detail_minuteur);
        s_detail_minuteur = nullptr;
    }
    if (s_detail != nullptr) {
        lv_obj_add_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
    }
}

void passer_aux_applications()
{
    fermer_detail();
    lv_obj_add_flag(s_racine, LV_OBJ_FLAG_HIDDEN);
    montrer_barres_systeme(true);
    // Revenir sur la tuile de l'heure pendant que le cadran est caché.
    lv_tileview_set_tile(s_tuiles, s_tuile_heure, LV_ANIM_OFF);
    lv_obj_invalidate(lv_display_get_screen_active(s_display));
    ESP_LOGI(TAG, "Écran des applications");
}

void sur_changement_tuile(lv_event_t *e)
{
    (void)e;
    if (lv_tileview_get_tile_active(s_tuiles) == s_tuile_applis) {
        passer_aux_applications();
    }
}

bool lire_batterie(brookesia::system_status::Snapshot &s)
{
    const bool ok = brookesia::system_status::get_snapshot(s);
    if (s_simulation_pourcent >= 0) {
        s.battery_valid = true;
        s.battery_present = true;
        s.battery_percent = s_simulation_pourcent;
        s.battery_voltage_mv = 3500 + s_simulation_pourcent * 7;
        s.vbus_present = false;
        s.battery_power_state = brookesia::system_status::BatteryPowerState::DISCHARGING;
        s.charger_status = 0;
        return true;
    }
    return ok;
}

const char *texte_etat(const brookesia::system_status::Snapshot &s)
{
    using brookesia::system_status::BatteryPowerState;
    if (!s.battery_valid) {
        return "État inconnu";
    }
    if (!s.battery_present) {
        return s.vbus_present ? "Sur USB, sans batterie" : "Pas de batterie";
    }
    if (s.battery_power_state == BatteryPowerState::CHARGING) {
        return "En charge";
    }
    if (s.charger_status == 4 || (s.vbus_present && s.battery_percent >= 100)) {
        return "Pleine";
    }
    if (s.vbus_present) {
        return "Sur USB";
    }
    return "Sur batterie";
}

void remplir_detail()
{
    brookesia::system_status::Snapshot s = {};
    const bool ok = lire_batterie(s);
    char ligne[48];
    if (ok && s.battery_valid && s.battery_present && s.battery_percent >= 0) {
        std::snprintf(ligne, sizeof(ligne), "%d %%", s.battery_percent);
    } else {
        std::snprintf(ligne, sizeof(ligne), "-- %%");
    }
    lv_label_set_text(s_detail_pourcent, ligne);
    if (ok && s.battery_voltage_mv > 0 && s.battery_present) {
        const int centiemes = (s.battery_voltage_mv + 5) / 10; // tension arrondie à 0,01 V
        std::snprintf(ligne, sizeof(ligne), "%d,%02d V", centiemes / 100, centiemes % 100);
    } else {
        std::snprintf(ligne, sizeof(ligne), "-,-- V");
    }
    lv_label_set_text(s_detail_tension, ligne);
    lv_label_set_text(s_detail_etat, ok ? texte_etat(s) : "État inconnu");
    // D'où vient le pourcentage affiché.
    if (ok && s.battery_present && s.battery_gauge_percent >= 0 && s.battery_voltage_percent >= 0) {
        if (s.battery_source == 1) {
            std::snprintf(ligne, sizeof(ligne), "Selon la tension, puce %d %%", s.battery_gauge_percent);
        } else {
            std::snprintf(ligne, sizeof(ligne), "Jauge puce, tension %d %%", s.battery_voltage_percent);
        }
    } else {
        ligne[0] = '\0';
    }
    lv_label_set_text(s_detail_source, ligne);
}

void sur_minuteur_detail(lv_timer_t *t)
{
    (void)t;
    ESP_LOGI(TAG, "Détail de la batterie fermé (5 s)");
    s_detail_minuteur = nullptr; // minuteur à un seul coup : LVGL le supprime
    if (s_detail != nullptr) {
        lv_obj_add_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
    }
}

void sur_clic_batterie(lv_event_t *e)
{
    (void)e;
    cadran_detail_batterie();
}

void sur_clic_detail(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Détail de la batterie fermé (toucher)");
    fermer_detail();
}

void sur_toucher(lv_event_t *e)
{
    lv_indev_t *indev = static_cast<lv_indev_t *>(lv_event_get_user_data(e));
    const lv_event_code_t code = lv_event_get_code(e);
    if (indev == nullptr || s_racine == nullptr) {
        return;
    }
    lv_point_t p = {0, 0};
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        // Seulement depuis la 1re page des applications, sans application ouverte.
        s_appui_suivi = lv_obj_has_flag(s_racine, LV_OBJ_FLAG_HIDDEN) && s_phone != nullptr &&
                        s_phone->getManager().getActiveApp() == nullptr &&
                        s_phone->getDisplay().getAppLauncher()->getActiveScreenIndex() == 0;
        s_appui_depart = p;
        return;
    }
    if (code != LV_EVENT_RELEASED || !s_appui_suivi) {
        return;
    }
    s_appui_suivi = false;
    const int32_t dx = p.x - s_appui_depart.x;
    const int32_t dy = p.y - s_appui_depart.y;
    if (dx >= GLISSER_MIN_PX && LV_ABS(dy) * 2 < dx &&
            s_phone->getManager().getActiveApp() == nullptr &&
            s_phone->getDisplay().getAppLauncher()->getActiveScreenIndex() == 0) {
        cadran_afficher();
    }
}

void sur_minuteur_heure(lv_timer_t *t)
{
    (void)t;
    if (s_racine != nullptr && !lv_obj_has_flag(s_racine, LV_OBJ_FLAG_HIDDEN)) {
        cadran_rafraichir();
    }
}

void mettre_texte(lv_obj_t *label, char *cache, size_t taille, const char *texte)
{
    if (std::strncmp(cache, texte, taille) != 0) {
        size_t i = 0;
        for (; i + 1 < taille && texte[i] != '\0'; ++i) {
            cache[i] = texte[i];
        }
        cache[i] = '\0';
        lv_label_set_text(label, texte);
    }
}

lv_obj_t *label_texte(lv_obj_t *parent, const lv_font_t *police)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, police, LV_PART_MAIN);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

void sur_appui_long(lv_event_t *e)
{
    (void)e;
    passer_aux_applications();
}

void creer_tuile_heure(lv_obj_t *tuile)
{
    lv_obj_remove_flag(tuile, LV_OBJ_FLAG_SCROLLABLE);
    // Appui long n'importe où sur le cadran : écran des applications.
    lv_obj_add_flag(tuile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(tuile, sur_appui_long, LV_EVENT_LONG_PRESSED, nullptr);

    // Le dessin du cadran (numérique ou à aiguilles) vient de montre_faces.cpp.
    s_face = face_creer(tuile, s_style);

    s_message = label_texte(tuile, &montserrat_fr_22);
    lv_obj_set_width(s_message, 220);
    lv_label_set_long_mode(s_message, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(s_message, LV_ALIGN_CENTER, -70, 74);
    lv_label_set_text(s_message, "");

    // Bas au centre : zone invisible à toucher pour le détail de la batterie.
    // Elle ne montre que le pourcentage, en tout petit, si une batterie est
    // présente et sous 20 % (demande de Steve) ; sinon le bas reste vide.
    s_batterie = lv_obj_create(tuile);
    lv_obj_remove_style_all(s_batterie);
    lv_obj_set_size(s_batterie, 200, 70);
    lv_obj_align(s_batterie, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(s_batterie, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_batterie, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_batterie, sur_clic_batterie, LV_EVENT_CLICKED, nullptr);

    s_batterie_faible = label_texte(s_batterie, &montserrat_fr_22);
    lv_label_set_text(s_batterie_faible, "");
    lv_obj_align(s_batterie_faible, LV_ALIGN_BOTTOM_MID, 0, -12);
}

void creer_detail()
{
    s_detail = lv_obj_create(s_racine);
    lv_obj_remove_style_all(s_detail);
    lv_obj_set_size(s_detail, 360, 330);
    lv_obj_center(s_detail);
    lv_obj_set_style_radius(s_detail, 26, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_detail, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_detail, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_flag(s_detail, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_detail, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_detail, sur_clic_detail, LV_EVENT_CLICKED, nullptr);

    s_detail_titre = label_texte(s_detail, &montserrat_fr_28);
    lv_label_set_text(s_detail_titre, "Batterie");
    lv_obj_align(s_detail_titre, LV_ALIGN_TOP_MID, 0, 22);
    s_detail_pourcent = label_texte(s_detail, &montserrat_fr_28);
    lv_obj_align(s_detail_pourcent, LV_ALIGN_TOP_MID, 0, 80);
    s_detail_tension = label_texte(s_detail, &montserrat_fr_28);
    lv_obj_align(s_detail_tension, LV_ALIGN_TOP_MID, 0, 124);
    s_detail_etat = label_texte(s_detail, &montserrat_fr_28);
    lv_obj_align(s_detail_etat, LV_ALIGN_TOP_MID, 0, 168);
    s_detail_source = label_texte(s_detail, &montserrat_fr_22);
    lv_obj_align(s_detail_source, LV_ALIGN_TOP_MID, 0, 216);
    s_detail_aide = label_texte(s_detail, &montserrat_fr_22);
    lv_label_set_text(s_detail_aide, "Touchez pour fermer");
    lv_obj_align(s_detail_aide, LV_ALIGN_BOTTOM_MID, 0, -22);
    lv_obj_add_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
}

} // namespace

Style style()
{
    lire_style();
    return s_style;
}

void essayer_style(Style style)
{
    // Style affiché sans être gardé en NVS ; un numéro hors liste
    // remet le style gardé.
    if (static_cast<int>(style) >= NB_STYLES) {
        s_style_lu = false;
        lire_style();
    } else {
        lire_style();
        s_style = style;
    }
    appliquer_style();
}

void definir_style(Style style)
{
    lire_style();
    s_style = style;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_ESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "style", static_cast<uint8_t>(style)); // 7 cadrans
        nvs_commit(h);
        nvs_close(h);
    }
    appliquer_style();
    ESP_LOGI(TAG, "Style du cadran : %s", cadran_style_nom(style));
}

bool cadran_creer(Phone *phone, lv_display_t *display)
{
    s_phone = phone;
    s_display = display;
    lire_style();

    s_racine = lv_obj_create(lv_display_get_layer_top(display));
    if (s_racine == nullptr) {
        return false;
    }
    lv_obj_remove_style_all(s_racine);
    lv_obj_set_size(s_racine, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_pos(s_racine, 0, 0);
    lv_obj_remove_flag(s_racine, LV_OBJ_FLAG_SCROLLABLE);

    s_tuiles = lv_tileview_create(s_racine);
    lv_obj_set_size(s_tuiles, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_style_bg_opa(s_tuiles, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_scrollbar_mode(s_tuiles, LV_SCROLLBAR_MODE_OFF);
    uint8_t col = 0;
    s_tuile_heure = lv_tileview_add_tile(s_tuiles, col++, 0, LV_DIR_RIGHT);
    s_tuile_applis = lv_tileview_add_tile(s_tuiles, col, 0, LV_DIR_LEFT);
    lv_obj_set_style_bg_opa(s_tuile_applis, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_add_event_cb(s_tuiles, sur_changement_tuile, LV_EVENT_VALUE_CHANGED, nullptr);

    creer_tuile_heure(s_tuile_heure);
    creer_detail();
    appliquer_style();

    int suivis = 0;
    for (lv_indev_t *indev = lv_indev_get_next(nullptr); indev != nullptr; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            cadran_suivre_indev(indev);
            ++suivis;
        }
    }
    if (suivis == 0) {
        ESP_LOGW(TAG, "Pas d'écran tactile trouvé : passage cadran / applications par BOOT seulement");
    }

    lv_timer_create(sur_minuteur_heure, 250, nullptr);
    cadran_afficher();
    ESP_LOGI(TAG, "Cadran créé (style %s)", s_style == Style::LCD ? "LCD" : "NOIR");
    return true;
}

void cadran_afficher()
{
    if (s_racine == nullptr) {
        return;
    }
    // Revenir au cadran ferme Cadrans ou Ator (le Bluetooth s'arrête).
    applis_fermer();
    lv_tileview_set_tile(s_tuiles, s_tuile_heure, LV_ANIM_OFF);
    lv_obj_remove_flag(s_racine, LV_OBJ_FLAG_HIDDEN);
    montrer_barres_systeme(false);
    cadran_rafraichir();
}

bool cadran_visible()
{
    return s_racine != nullptr && !lv_obj_has_flag(s_racine, LV_OBJ_FLAG_HIDDEN);
}

int cadran_page_courante()
{
    return cadran_visible() ? 0 : -1;
}

bool cadran_detail_visible()
{
    return s_detail != nullptr && !lv_obj_has_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
}

void cadran_page(int index)
{
    if (s_racine == nullptr) {
        return;
    }
    if (index <= 0) {
        cadran_afficher();
    } else {
        passer_aux_applications();
    }
}

void cadran_suivre_indev(lv_indev_t *indev)
{
    lv_indev_add_event_cb(indev, sur_toucher, LV_EVENT_PRESSED, indev);
    lv_indev_add_event_cb(indev, sur_toucher, LV_EVENT_RELEASED, indev);
}

void cadran_simuler_batterie(int pourcent)
{
    s_simulation_pourcent = pourcent > 100 ? 100 : pourcent;
    ESP_LOGI(TAG, "Batterie simulée : %d (-1 = mesure réelle)", s_simulation_pourcent);
    cadran_rafraichir();
}

void cadran_basculer()
{
    if (cadran_visible()) {
        passer_aux_applications();
    } else {
        cadran_afficher();
    }
}

void cadran_ignorer_toucher_ms(uint32_t ms)
{
    s_ignorer_jusqua = lv_tick_get() + ms;
}

void cadran_detail_batterie()
{
    if (s_detail == nullptr) {
        return;
    }
    if (lv_tick_elaps(s_ignorer_jusqua) > 0x7FFFFFFF) {
        ESP_LOGI(TAG, "Détail de la batterie ignoré (toucher du réveil)");
        return; // toucher qui a rallumé l'écran : ignoré
    }
    ESP_LOGI(TAG, "Détail de la batterie ouvert");
    remplir_detail();
    lv_obj_remove_flag(s_detail, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_detail);
    if (s_detail_minuteur != nullptr) {
        lv_timer_delete(s_detail_minuteur);
    }
    s_detail_minuteur = lv_timer_create(sur_minuteur_detail, DETAIL_DUREE_MS, nullptr);
    lv_timer_set_repeat_count(s_detail_minuteur, 1);
}

void cadran_rafraichir()
{
    if (s_racine == nullptr) {
        return;
    }
    const bool valide = temps_valide();
    const int message = valide ? 0 : 1;
    if (message != s_message_affiche) {
        s_message_affiche = message;
        lv_label_set_text(s_message, valide ? "" : "Heure à régler :\nactivez le Wi-Fi");
    }

    brookesia::system_status::Snapshot s = {};
    const bool ok = lire_batterie(s);
    // Pourcentage en bas seulement avec une batterie présente sous 20 %.
    const int faible = (ok && s.battery_valid && s.battery_present && s.battery_percent >= 0 &&
                        s.battery_percent < SEUIL_BATTERIE_FAIBLE) ? s.battery_percent : -1;
    if (faible != s_faible_affiche) {
        s_faible_affiche = faible;
        if (faible >= 0) {
            lv_label_set_text_fmt(s_batterie_faible, "%d %%", faible);
        } else {
            lv_label_set_text(s_batterie_faible, "");
        }
    }
    face_maj(s_face, valide, (ok && s.battery_valid && s.battery_present) ? s.battery_percent : -1);
    if (s_detail != nullptr && !lv_obj_has_flag(s_detail, LV_OBJ_FLAG_HIDDEN)) {
        remplir_detail();
    }
}

const void *appli_active()
{
    return s_phone != nullptr ? static_cast<const void *>(s_phone->getManager().getActiveApp()) : nullptr;
}

int cadran_styles_nombre()
{
    return NB_STYLES;
}

const char *cadran_style_nom(Style style)
{
    const int i = static_cast<int>(style);
    return STYLES[(i >= 0 && i < NB_STYLES) ? i : 0].nom;
}

lv_obj_t *cadran_apercu_creer(lv_obj_t *parent, Style style)
{
    Face *f = face_creer(parent, style);
    lv_obj_t *fond = face_objet(f);
    lv_obj_t *nom = label_texte(fond, &montserrat_fr_22);
    lv_label_set_text(nom, cadran_style_nom(style));
    lv_obj_set_style_text_color(nom, lv_color_hex(couleurs_de(style).texte), LV_PART_MAIN);
    if (style == Style::GRAND) {
        lv_obj_align(nom, LV_ALIGN_TOP_MID, 0, 8);   // le bas porte « VEN 27 »
    } else {
        lv_obj_align(nom, LV_ALIGN_BOTTOM_MID, 0, -46); // au-dessus de la barre de geste
    }
    lv_obj_set_user_data(fond, f);
    face_maj(f, temps_valide(), -1);
    return fond;
}

void cadran_apercu_maj(lv_obj_t *apercu)
{
    face_maj(static_cast<Face *>(lv_obj_get_user_data(apercu)), temps_valide(), -1);
}

} // namespace montre
