/*
 * Application « Cadrans » de l'écran des applications.
 * Chaque cadran est montré en plein écran avec l'heure réelle ; on glisse à
 * gauche ou à droite pour passer de l'un à l'autre et on touche pour le
 * choisir (gardé en NVS) : la montre revient alors au cadran.
 * Un cadran de plus s'ajoute dans la table STYLES de montre_cadran.cpp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <vector>

#include "esp_brookesia.hpp"
#include "esp_log.h"

LV_IMAGE_DECLARE(img_app_cadrans); // icône : horloge à aiguilles

namespace montre {

namespace {

constexpr char TAG[] = "montre_cadrans";

class AppCadrans : public esp_brookesia::systems::phone::App {
public:
    AppCadrans() : App("Cadrans", &img_app_cadrans, true, false, false) {}

    bool run() override
    {
        lv_obj_t *ecran = lv_screen_active();
        lv_obj_set_style_bg_color(ecran, lv_color_black(), LV_PART_MAIN);
        _tuiles = lv_tileview_create(ecran);
        lv_obj_set_size(_tuiles, lv_pct(100), lv_pct(100));
        lv_obj_set_scrollbar_mode(_tuiles, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_bg_opa(_tuiles, LV_OPA_TRANSP, LV_PART_MAIN);
        const int n = cadran_styles_nombre();
        const int actuel = static_cast<int>(style());
        _apercus.clear();
        lv_obj_t *tuile_actuelle = nullptr;
        for (int i = 0; i < n; ++i) {
            const lv_dir_t dir = static_cast<lv_dir_t>((i > 0 ? LV_DIR_LEFT : 0) | (i < n - 1 ? LV_DIR_RIGHT : 0));
            lv_obj_t *tuile = lv_tileview_add_tile(_tuiles, i, 0, dir);
            lv_obj_t *apercu = cadran_apercu_creer(tuile, static_cast<Style>(i));
            lv_obj_add_flag(apercu, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_flag(apercu, LV_OBJ_FLAG_EVENT_BUBBLE);
            lv_obj_add_event_cb(apercu, sur_choix, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(i)));
            _apercus.push_back(apercu);
            if (i == actuel) {
                tuile_actuelle = tuile;
            }
        }
        if (tuile_actuelle != nullptr) {
            lv_tileview_set_tile(_tuiles, tuile_actuelle, LV_ANIM_OFF);
        }
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            auto *app = static_cast<AppCadrans *>(lv_timer_get_user_data(t));
            for (lv_obj_t *a : app->_apercus) {
                cadran_apercu_maj(a);
            }
        }, 1000, this);
        ESP_LOGI(TAG, "Cadrans ouvert (%d cadrans)", n);
        return true;
    }

    bool back() override
    {
        return notifyCoreClosed();
    }

    bool close() override
    {
        if (_minuteur != nullptr) {
            lv_timer_delete(_minuteur);
            _minuteur = nullptr;
        }
        _apercus.clear();
        _tuiles = nullptr; // l'écran par défaut est nettoyé par Brookesia
        ESP_LOGI(TAG, "Cadrans fermé");
        return true;
    }

    void fermer()
    {
        notifyCoreClosed();
    }

private:
    static void sur_choix(lv_event_t *e)
    {
        const int i = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
        ESP_LOGI(TAG, "Cadran choisi : %s", cadran_style_nom(static_cast<Style>(i)));
        definir_style(static_cast<Style>(i));
        // Retour au cadran après le traitement de l'événement (l'appli se ferme).
        lv_async_call([](void *) { cadran_afficher(); }, nullptr);
    }

    lv_obj_t *_tuiles = nullptr;
    lv_timer_t *_minuteur = nullptr;
    std::vector<lv_obj_t *> _apercus;
};

AppCadrans *s_cadrans = nullptr;

} // namespace

esp_brookesia::systems::phone::App *appli_cadrans()
{
    if (s_cadrans == nullptr) {
        s_cadrans = new AppCadrans();
    }
    return s_cadrans;
}

bool atorspeed_fermer_si_ouvert(); // montre_atorspeed.cpp

void applis_fermer()
{
    if (s_cadrans != nullptr && appli_active() == s_cadrans) {
        s_cadrans->fermer();
    }
    atorspeed_fermer_si_ouvert();
    jeu_fermer_si_ouvert();         // Un petit bond
    niveau_fermer_si_ouvert();      // Niveau
    briques_fermer_si_ouvert();     // Casse-briques
    course_fermer_si_ouvert();      // Course
}

} // namespace montre
