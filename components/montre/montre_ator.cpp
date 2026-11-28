/*
 * Application « Ator », compagnon de l'application Android Ator.
 * Trois écrans plein écran (glisser à gauche / à droite) : régime, vitesse,
 * température du moteur. Messages reçus par Bluetooth (montre_ble.cpp), envoyés
 * par l'application Ator. Le Bluetooth ne tourne que pendant que cet écran est
 * ouvert ; l'écran reste allumé tout ce temps. BOOT ramène au cadran.
 *
 * Si un autre mode a été ajouté (ator_ajouter_mode, composant à part),
 * Ator s'ouvre d'abord sur un écran de départ à deux choix, « Avec le téléphone »
 * (ce compagnon, inchangé) et l'autre mode ; le dernier choix est entouré et
 * retenu (NVS « montre » / « ator_mode »). Sans autre mode, Ator s'ouvre
 * directement sur le compagnon, comme avant.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

LV_IMAGE_DECLARE(img_app_ator);

namespace montre {

namespace {

constexpr char TAG[] = "montre_ator";
constexpr int64_t SILENCE_US = 3 * 1000000LL;   // 3 s sans message : « en attente d'Ator »
constexpr int NB_ECRANS = 3;
constexpr uint32_t COULEUR_FOND = 0x000000;
constexpr uint32_t COULEUR_CHIFFRES = 0xF0F0F0;
constexpr uint32_t COULEUR_FANTOME = 0x161616;
constexpr uint32_t COULEUR_ROUGE = 0xFF2A1F;
constexpr uint32_t COULEUR_TEXTE = 0x9A9A9A;
constexpr uint32_t COULEUR_BOUTON = 0x1C1C1C;
constexpr uint32_t COULEUR_CHOIX = 0xFF8A1F;   // entoure le dernier choix

const AtorMode *s_mode_supp = nullptr;          // autre mode (composant à part)

void ator_effacer_ancien_code()
{
    // Plus de code d'association ; l'ancien code gardé est effacé.
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_erase_key(h, "ator_code") == ESP_OK) {
            nvs_commit(h);
            ESP_LOGI(TAG, "Ancien code d'association effacé");
        }
        nvs_close(h);
    }
}

// Dernier message accepté (écrit par la tâche Bluetooth ou l'outil USB).
portMUX_TYPE s_verrou = portMUX_INITIALIZER_UNLOCKED;
AtorMesures s_mesures = {};
int64_t s_recu_us = 0;
bool s_simule_connecte = false;

struct Ecran {
    const char *titre;
    const char *unite;
    const char *fantome;   // segments éteints, aussi large que la valeur
    lv_obj_t *valeur = nullptr;
};

Ecran s_ecrans[NB_ECRANS] = {
    {"Régime", "tr/min", "8888"},
    {"Vitesse", "km/h", "888"},
    {"Température", "°C", "888"},
};

uint32_t lire_u32(const char *cle, uint32_t defaut)
{
    nvs_handle_t h = 0;
    uint32_t v = defaut;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, cle, &v);
        nvs_close(h);
    }
    return v;
}

void ecrire_u32(const char *cle, uint32_t v)
{
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, cle, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

// Texte à droite dans la largeur du fantôme ; « ! » = chiffre éteint (DSEG).
void texte_aligne(char *sortie, size_t taille, const char *texte, size_t largeur)
{
    const size_t n = std::strlen(texte);
    size_t i = 0;
    for (; n + i < largeur && i + 1 < taille; ++i) {
        sortie[i] = '!';
    }
    std::snprintf(sortie + i, taille - i, "%s", texte);
}

class AppAtor : public esp_brookesia::systems::phone::App {
public:
    AppAtor() : App("Ator", &img_app_ator, true, false, false) {}

    bool run() override
    {
        lv_obj_t *ecran = lv_screen_active();
        lv_obj_set_style_bg_color(ecran, lv_color_hex(COULEUR_FOND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(ecran, LV_OPA_COVER, LV_PART_MAIN);
        _ecran = ecran;
        _mode = -1;
        _depart = nullptr;
        _ouvert = true;
        if (s_mode_supp == nullptr) {
            demarrer_compagnon();
            return true;
        }
        creer_depart();
        return true;
    }

    // Choix de l'écran de départ (0 = compagnon, 1 = autre mode).
    void choisir(int mode)
    {
        if (!_ouvert || _mode >= 0 || (mode == 1 && s_mode_supp == nullptr) || mode < 0 || mode > 1) {
            return;
        }
        if (_depart != nullptr) {
            lv_obj_delete_async(_depart);   // peut être appelé depuis un de ses boutons
            _depart = nullptr;
        }
        ecrire_u32("ator_mode", static_cast<uint32_t>(mode));
        if (mode == 0) {
            demarrer_compagnon();
        } else {
            _mode = 1;
            ESP_LOGI(TAG, "Ator : mode « %s »", s_mode_supp->titre);
            s_mode_supp->ouvrir(_ecran);
        }
    }

    int mode() const
    {
        return _ouvert ? _mode : -1;
    }

private:
    void creer_depart()
    {
        const int dernier = static_cast<int>(lire_u32("ator_mode", 0)) == 1 ? 1 : 0;
        _depart = lv_obj_create(_ecran);
        lv_obj_remove_style_all(_depart);
        lv_obj_set_size(_depart, lv_pct(100), lv_pct(100));
        lv_obj_remove_flag(_depart, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *titre = lv_label_create(_depart);
        lv_label_set_text(titre, "Ator");
        lv_obj_set_style_text_font(titre, &montserrat_fr_28, LV_PART_MAIN);
        lv_obj_set_style_text_color(titre, lv_color_hex(COULEUR_TEXTE), LV_PART_MAIN);
        lv_obj_align(titre, LV_ALIGN_TOP_MID, 0, 40);
        bouton_depart(0, "Avec le téléphone", "Mesures de l'appli Ator", 100, dernier == 0);
        bouton_depart(1, s_mode_supp->titre, s_mode_supp->detail, 270, dernier == 1);
        ESP_LOGI(TAG, "Ator ouvert : écran de départ (dernier choix : %s)",
                 dernier == 0 ? "avec le téléphone" : s_mode_supp->titre);
    }

    void bouton_depart(int mode, const char *titre, const char *detail, int32_t y, bool entoure)
    {
        lv_obj_t *b = lv_obj_create(_depart);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 340, 140);
        lv_obj_align(b, LV_ALIGN_TOP_MID, 0, y);
        lv_obj_set_style_radius(b, 28, LV_PART_MAIN);
        lv_obj_set_style_bg_color(b, lv_color_hex(COULEUR_BOUTON), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x333333), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(b, lv_color_hex(COULEUR_CHOIX), LV_PART_MAIN);
        lv_obj_set_style_border_width(b, entoure ? 3 : 0, LV_PART_MAIN);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *t = lv_label_create(b);
        lv_label_set_text(t, titre);
        lv_obj_set_style_text_font(t, &montserrat_fr_28, LV_PART_MAIN);
        lv_obj_set_style_text_color(t, lv_color_hex(COULEUR_CHIFFRES), LV_PART_MAIN);
        lv_obj_align(t, LV_ALIGN_CENTER, 0, -18);
        lv_obj_t *d = lv_label_create(b);
        lv_label_set_text(d, detail != nullptr ? detail : "");
        lv_obj_set_style_text_font(d, &montserrat_fr_22, LV_PART_MAIN);
        lv_obj_set_style_text_color(d, lv_color_hex(COULEUR_TEXTE), LV_PART_MAIN);
        lv_obj_align(d, LV_ALIGN_CENTER, 0, 24);
        lv_obj_add_event_cb(b, [](lv_event_t *e) {
            auto *app = static_cast<AppAtor *>(lv_event_get_user_data(e));
            const int m = static_cast<int>(reinterpret_cast<intptr_t>(
                lv_obj_get_user_data(lv_event_get_current_target_obj(e))));
            app->choisir(m);
        }, LV_EVENT_CLICKED, this);
        lv_obj_set_user_data(b, reinterpret_cast<void *>(static_cast<intptr_t>(mode)));
    }

    // Le compagnon.
    void demarrer_compagnon()
    {
        _mode = 0;
        lv_obj_t *ecran = _ecran;
        _tuiles = lv_tileview_create(ecran);
        lv_obj_set_size(_tuiles, lv_pct(100), lv_pct(100));
        lv_obj_set_scrollbar_mode(_tuiles, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_bg_opa(_tuiles, LV_OPA_TRANSP, LV_PART_MAIN);
        for (int i = 0; i < NB_ECRANS; ++i) {
            const lv_dir_t dir = static_cast<lv_dir_t>((i > 0 ? LV_DIR_LEFT : 0) | (i < NB_ECRANS - 1 ? LV_DIR_RIGHT : 0));
            _tuile[i] = lv_tileview_add_tile(_tuiles, i, 0, dir);
            creer_ecran(_tuile[i], s_ecrans[i]);
        }
        _etat = lv_label_create(ecran);
        lv_obj_set_style_text_font(_etat, &montserrat_fr_28, LV_PART_MAIN);
        lv_obj_set_style_text_color(_etat, lv_color_hex(COULEUR_TEXTE), LV_PART_MAIN);
        lv_obj_set_style_text_align(_etat, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_align(_etat, LV_ALIGN_BOTTOM_MID, 0, -70);
        lv_label_set_text(_etat, "");   // jamais le texte par défaut « Text » de LVGL

        int dernier = static_cast<int>(lire_u32("ator_ecran", 0));
        if (dernier < 0 || dernier >= NB_ECRANS) {
            dernier = 0;
        }
        lv_tileview_set_tile(_tuiles, _tuile[dernier], LV_ANIM_OFF);
        _ecran_actif = dernier;
        lv_obj_add_event_cb(_tuiles, sur_changement, LV_EVENT_VALUE_CHANGED, this);

        // Nouvelles étiquettes à chaque ouverture : on oublie ce qui était affiché avant,
        // sinon l'état (et donc le texte) n'est pas réécrit et LVGL montre « Text ».
        _etat_affiche = -1;
        _rouge = false;
        lv_label_set_text(_etat, "");
        _derniere_notif_us = 0;
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            static_cast<AppAtor *>(lv_timer_get_user_data(t))->rafraichir();
        }, 200, this);
        rafraichir();

        veille_suspendre(true);
        if (!ble_demarrer()) {
            ESP_LOGE(TAG, "Bluetooth non démarré");
        }
        ESP_LOGI(TAG, "Ator ouvert (écran %d)", dernier);
    }

public:
    bool back() override
    {
        return notifyCoreClosed();
    }

    bool close() override
    {
        _ouvert = false;
        if (_minuteur != nullptr) {
            lv_timer_delete(_minuteur);
            _minuteur = nullptr;
        }
        if (_mode == 0) {
            ble_arreter();
            veille_suspendre(false);
        } else if (_mode == 1 && s_mode_supp != nullptr && s_mode_supp->fermer != nullptr) {
            s_mode_supp->fermer();
        }
        _mode = -1;
        _tuiles = nullptr;
        _depart = nullptr;   // l'écran par défaut est nettoyé par Brookesia
        ESP_LOGI(TAG, "Ator fermé");
        return true;
    }

    void fermer()
    {
        notifyCoreClosed();
    }

    bool ouvert() const
    {
        return _ouvert;
    }

    void aller(int i)
    {
        if (_mode == 0 && _tuiles != nullptr && i >= 0 && i < NB_ECRANS) {
            lv_tileview_set_tile(_tuiles, _tuile[i], LV_ANIM_OFF);
            changer_ecran(i);
        }
    }

    int ecran_actif() const
    {
        return _ecran_actif;
    }

private:
    void creer_ecran(lv_obj_t *tuile, Ecran &e)
    {
        lv_obj_remove_flag(tuile, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *titre = lv_label_create(tuile);
        lv_label_set_text(titre, e.titre);
        lv_obj_set_style_text_font(titre, &montserrat_fr_28, LV_PART_MAIN);
        lv_obj_set_style_text_color(titre, lv_color_hex(COULEUR_TEXTE), LV_PART_MAIN);
        lv_obj_align(titre, LV_ALIGN_TOP_MID, 0, 56);

        lv_obj_t *fantome = lv_label_create(tuile);
        lv_label_set_text(fantome, e.fantome);
        lv_obj_set_style_text_font(fantome, &dseg7_104, LV_PART_MAIN);
        lv_obj_set_style_text_color(fantome, lv_color_hex(COULEUR_FANTOME), LV_PART_MAIN);
        lv_obj_align(fantome, LV_ALIGN_CENTER, 0, -30);
        e.valeur = lv_label_create(tuile);
        lv_label_set_text(e.valeur, "");
        lv_obj_set_style_text_font(e.valeur, &dseg7_104, LV_PART_MAIN);
        lv_obj_set_style_text_color(e.valeur, lv_color_hex(COULEUR_CHIFFRES), LV_PART_MAIN);
        lv_obj_align(e.valeur, LV_ALIGN_CENTER, 0, -30);

        lv_obj_t *unite = lv_label_create(tuile);
        lv_label_set_text(unite, e.unite);
        lv_obj_set_style_text_font(unite, &montserrat_fr_28, LV_PART_MAIN);
        lv_obj_set_style_text_color(unite, lv_color_hex(COULEUR_TEXTE), LV_PART_MAIN);
        lv_obj_align_to(unite, fantome, LV_ALIGN_OUT_BOTTOM_RIGHT, 0, 10);
    }

    static void sur_changement(lv_event_t *e)
    {
        auto *app = static_cast<AppAtor *>(lv_event_get_user_data(e));
        lv_obj_t *actif = lv_tileview_get_tile_active(app->_tuiles);
        for (int i = 0; i < NB_ECRANS; ++i) {
            if (app->_tuile[i] == actif) {
                app->changer_ecran(i);
            }
        }
    }

    void changer_ecran(int i)
    {
        if (i == _ecran_actif) {
            return;
        }
        _ecran_actif = i;
        ecrire_u32("ator_ecran", static_cast<uint32_t>(i));
        ble_ecran_change(i);
        ESP_LOGI(TAG, "Écran %s", s_ecrans[i].titre);
    }

    void rafraichir()
    {
        AtorMesures m;
        int64_t recu;
        bool simule;
        portENTER_CRITICAL(&s_verrou);
        m = s_mesures;
        recu = s_recu_us;
        simule = s_simule_connecte;
        portEXIT_CRITICAL(&s_verrou);

        const bool connecte = ble_connecte() || simule;
        const bool frais = recu != 0 && esp_timer_get_time() - recu < SILENCE_US;
        char txt[16];
        char aligne[16];
        // Régime (rouge à partir du seuil)
        if (frais && m.regime_ok) {
            std::snprintf(txt, sizeof(txt), "%u", m.regime);
        } else {
            std::snprintf(txt, sizeof(txt), "-");
        }
        texte_aligne(aligne, sizeof(aligne), txt, 4);
        mettre(s_ecrans[0].valeur, aligne);
        const bool rouge = frais && m.regime_ok && m.seuil > 0 && m.regime >= m.seuil;
        if (rouge != _rouge) {
            _rouge = rouge;
            lv_obj_set_style_text_color(s_ecrans[0].valeur, lv_color_hex(rouge ? COULEUR_ROUGE : COULEUR_CHIFFRES),
                                        LV_PART_MAIN);
        }
        // Vitesse (dixièmes de km/h, arrondie à l'entier le plus proche)
        if (frais && m.vitesse_ok) {
            std::snprintf(txt, sizeof(txt), "%ld", std::lround(m.vitesse / 10.0));
        } else {
            std::snprintf(txt, sizeof(txt), "-");
        }
        texte_aligne(aligne, sizeof(aligne), txt, 3);
        mettre(s_ecrans[1].valeur, aligne);
        // Température (dixièmes de °C)
        if (frais && m.temperature_ok) {
            std::snprintf(txt, sizeof(txt), "%ld", std::lround(m.temperature / 10.0));
        } else {
            std::snprintf(txt, sizeof(txt), "-");
        }
        texte_aligne(aligne, sizeof(aligne), txt, 3);
        mettre(s_ecrans[2].valeur, aligne);

        // État de la liaison
        const int etat = !connecte ? 0 : (frais ? 2 : 1);
        if (etat != _etat_affiche) {
            _etat_affiche = etat;
            lv_label_set_text(_etat, etat == 0 ? "Ator non connecté" : (etat == 1 ? "En attente d'Ator" : ""));
        }
        // ETAT notifié au plus une fois toutes les 10 s
        const int64_t maintenant = esp_timer_get_time();
        if (ble_connecte() && maintenant - _derniere_notif_us > 10 * 1000000LL) {
            _derniere_notif_us = maintenant;
            ble_ecran_change(_ecran_actif);
        }
    }

    static void mettre(lv_obj_t *label, const char *texte)
    {
        if (std::strcmp(lv_label_get_text(label), texte) != 0) {
            lv_label_set_text(label, texte);
        }
    }

    lv_obj_t *_ecran = nullptr;
    lv_obj_t *_depart = nullptr;     // écran de départ
    int _mode = -1;                  // -1 écran de départ, 0 compagnon, 1 autre mode
    lv_obj_t *_tuiles = nullptr;
    lv_obj_t *_tuile[NB_ECRANS] = {};
    lv_obj_t *_etat = nullptr;
    lv_timer_t *_minuteur = nullptr;
    int _ecran_actif = 0;
    int _etat_affiche = -1;
    bool _rouge = false;
    bool _ouvert = false;
    int64_t _derniere_notif_us = 0;
};

AppAtor *s_ator = nullptr;

} // namespace

esp_brookesia::systems::phone::App *appli_ator()
{
    if (s_ator == nullptr) {
        ator_effacer_ancien_code();
        s_ator = new AppAtor();
    }
    return s_ator;
}

bool ator_fermer_si_ouvert()
{
    if (s_ator != nullptr && s_ator->ouvert()) {
        s_ator->fermer();
        return true;
    }
    return false;
}

bool ator_ouvert()
{
    return s_ator != nullptr && s_ator->ouvert();
}

int ator_ecran_actif()
{
    return s_ator != nullptr ? s_ator->ecran_actif() : static_cast<int>(lire_u32("ator_ecran", 0));
}

bool ator_decoder(const uint8_t *o, size_t n, AtorMesures &m)
{
    if (o == nullptr || n != 12) {
        ESP_LOGW(TAG, "MESURES ignoré : %u octets au lieu de 12", static_cast<unsigned>(n));
        return false;
    }
    if (o[0] != 1) {
        ESP_LOGW(TAG, "MESURES ignoré : version %u inconnue", o[0]);
        return false;
    }
    const uint8_t d = o[1];
    m.regime_ok = d & 0x01;
    m.vitesse_ok = d & 0x02;
    m.temperature_ok = d & 0x04;
    m.moteur = d & 0x08;
    m.regime = static_cast<uint16_t>(o[2] | (o[3] << 8));
    m.vitesse = static_cast<uint16_t>(o[4] | (o[5] << 8));
    m.temperature = static_cast<int16_t>(static_cast<uint16_t>(o[6] | (o[7] << 8)));
    m.seuil = static_cast<uint16_t>(o[8] | (o[9] << 8));
    m.numero = static_cast<uint16_t>(o[10] | (o[11] << 8));
    return true;
}

void ator_injecter(const uint8_t *octets, size_t longueur)
{
    AtorMesures m = {};
    if (!ator_decoder(octets, longueur, m)) {
        return;
    }
    portENTER_CRITICAL(&s_verrou);
    s_mesures = m;
    s_recu_us = esp_timer_get_time();
    portEXIT_CRITICAL(&s_verrou);
    ESP_LOGD(TAG, "MESURES n°%u : %u tr/min, %u dixièmes km/h, %d dixièmes °C, seuil %u", m.numero, m.regime,
             m.vitesse, m.temperature, m.seuil);
}

void ator_simuler_connexion(bool connecte)
{
    portENTER_CRITICAL(&s_verrou);
    s_simule_connecte = connecte;
    if (!connecte) {
        s_recu_us = 0;
    }
    portEXIT_CRITICAL(&s_verrou);
}

void ator_ajouter_mode(const AtorMode *mode)
{
    s_mode_supp = mode;
    ESP_LOGI(TAG, "Mode ajouté à Ator : %s", mode != nullptr ? mode->titre : "(aucun)");
}

int ator_mode_actif()
{
    return s_ator != nullptr ? s_ator->mode() : -1;
}

void ator_choisir(int mode)
{
    if (s_ator != nullptr && s_ator->ouvert()) {
        s_ator->choisir(mode);
    }
}

void ator_ecran(int ecran)
{
    if (s_ator != nullptr && s_ator->ouvert()) {
        s_ator->aller(ecran);
    }
}


} // namespace montre
