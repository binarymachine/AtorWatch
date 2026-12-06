/*
 * Application « AtorSpeed ».
 * Un compte-tours rond qui ne montre qu'une chose : le régime du moteur, lu
 * le plus vite possible sur un module OBD « ELM327 » en Bluetooth basse
 * consommation (montre_obd.cpp), trouvé tout seul, sans question.
 *
 *  - graduations : grandes tous les 1000 tr/min, petites tous les 250 ;
 *    chiffres en milliers ; zone rouge (arc) du seuil au maximum ;
 *  - seuil : 3500 tr/min au départ ; chaque toucher de l'écran l'augmente de
 *    250 ; s'il dépasserait le maximum du compte-tours, il retombe à 2000 ;
 *  - maximum : 5000 tr/min au départ ; un régime lu au-dessus le fait monter
 *    de 2000 (5000 → 7000 → 9000, jamais plus), tout de suite ;
 *  - seuil et maximum gardés en NVS (« montre » / « as_seuil », « as_max ») ;
 *  - régime ≥ seuil : tout l'écran clignote rouge 5 fois par seconde (100 ms
 *    rouge, 100 ms noir ; pendant l'alerte seuls les chiffres du régime restent
 *    affichés, pour que l'écran suive ce rythme) avec un bip court sur chaque éclat ;
 *  - écran toujours allumé tant qu'AtorSpeed est ouverte ; BOOT = cadran
 *    (le Bluetooth et le son sont alors coupés).
 *  - une trame manquée ne fait plus retomber l'aiguille : la dernière valeur (chiffres,
 *    aiguille, alerte et bip) est gardée 2 s au plus (FRAIS_US) tant que la lecture n'est pas
 *    déclarée « contact coupé » (3 mauvaises réponses de suite ou 2 s sans régime : suivi_trames.hpp).
 * Tout est dessiné par LVGL (pas d'image de fond).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bsp/esp-bsp.h"
#include "bsp_board_extra.h"
#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "suivi_trames.hpp"

LV_IMAGE_DECLARE(img_app_atorspeed);   // icône d'AtorSpeed
LV_FONT_DECLARE(dseg7_64);

namespace montre {

namespace {

constexpr char TAG[] = "atorspeed";

constexpr int32_t CX = BSP_LCD_H_RES / 2;   // 205
constexpr int32_t CY = 236;                 // centre du compte-tours (un peu au-dessus du milieu)
constexpr float ANGLE_DEBUT = -135.0f;      // 0 tr/min (0° = 12 h, sens horaire)
constexpr float ANGLE_COURSE = 270.0f;

constexpr int SEUIL_DEFAUT = 3500;
constexpr int SEUIL_PAS = 250;
constexpr int SEUIL_RETOUR = 2000;
constexpr int MAX_DEFAUT = 5000;
constexpr int MAX_PAS = 2000;
constexpr int MAX_PLAFOND = 9000;
constexpr int PAS_GRADUATION = 250;
constexpr int MAX_TRAITS = MAX_PLAFOND / PAS_GRADUATION + 1;   // 37

constexpr int64_t FRAIS_US = 2000000;           // une lecture plus vieille ne compte plus (la dernière
                                                // valeur est gardée jusque-là, chiffres et aiguille compris)
constexpr int64_t PERIODE_ALERTE_US = 200000;   // 5 éclats par seconde
constexpr int64_t ECLAT_US = 100000;            // 100 ms rouge, 100 ms normal

constexpr uint32_t C_FOND = 0x000000;
constexpr uint32_t C_ROUGE_ECRAN = 0xE00000;
constexpr uint32_t C_ROUGE_ZONE = 0xFF2A1F;
constexpr uint32_t C_BLANC = 0xF0F0F0;
constexpr uint32_t C_GRIS = 0x6A6A6A;
constexpr uint32_t C_TEXTE = 0x9A9A9A;
constexpr uint32_t C_AIGUILLE = 0xFF8A1F;
constexpr uint32_t C_ANNEAU = 0x2A2A2A;

// --- Son : bip court et net calé sur chaque éclat rouge ---
// ATORSPEED_SON = 1 : version normale, avec le bip.
// ATORSPEED_SON = 0 : version d'essai muette (le haut-parleur n'est jamais ouvert) ;
// chaque bip qui aurait sonné est seulement noté au journal avec son heure en ms,
// ainsi que chaque passage de l'écran au rouge ou au noir.
#ifndef ATORSPEED_SON
#define ATORSPEED_SON 1
#endif
constexpr int SON_FREQ_ECH = 24000;            // fréquence du bus audio de la carte
constexpr int SON_TRAMES = 240;                // blocs de 10 ms
constexpr float SON_FREQ_BIP = 2400.0f;        // aigu, bien rendu par le petit haut-parleur
constexpr int64_t SON_DUREE_US = 60000;        // 60 ms de bip dans les 100 ms rouges
constexpr int64_t SON_FONDU_US = 3000;         // fondu de 3 ms (pas de claquement)
constexpr float SON_AMPLITUDE = 9000.0f;       // sur 32767 : volume raisonnable
std::atomic<int> s_amplitude{static_cast<int>(SON_AMPLITUDE)};   // outil USB : « atorspeed amplitude <n> »
std::atomic<uint32_t> s_bips{0};               // bips demandés (un par éclat rouge)
std::atomic<uint32_t> s_bips_joues{0};         // bips vraiment envoyés au haut-parleur
constexpr int64_t SON_LATENCE_US = 55000;      // tampon audio (6 × 10 ms) moins l'affichage

std::atomic<int64_t> s_alerte_t0{0};           // début de l'alerte (0 = pas d'alerte)
std::atomic<bool> s_son_marche{false};
std::atomic<bool> s_son_fini{true};
bool s_son_session = false;

void tache_son(void *arg)
{
    (void)arg;
    static int16_t bloc[SON_TRAMES * 2];
    int64_t dernier_bip = -1;
    while (s_son_marche.load()) {
        const float amplitude = static_cast<float>(s_amplitude.load());
        const int64_t t0 = s_alerte_t0.load();
        const int64_t entendu = esp_timer_get_time() + SON_LATENCE_US;
        for (int j = 0; j < SON_TRAMES; ++j) {
            int16_t v = 0;
            const int64_t t = entendu + static_cast<int64_t>(j) * 1000000LL / SON_FREQ_ECH;
            if (t0 != 0 && t >= t0) {
                const int64_t pos = (t - t0) % PERIODE_ALERTE_US;
                if (pos < SON_DUREE_US) {
                    const int64_t n = (t - t0) / PERIODE_ALERTE_US;
                    if (n != dernier_bip) {
                        dernier_bip = n;
                        s_bips_joues.fetch_add(1);
                    }
                    float env = 1.0f;
                    if (pos < SON_FONDU_US) {
                        env = static_cast<float>(pos) / SON_FONDU_US;
                    } else if (pos > SON_DUREE_US - SON_FONDU_US) {
                        env = static_cast<float>(SON_DUREE_US - pos) / SON_FONDU_US;
                    }
                    const float ph = 2.0f * 3.14159265f * SON_FREQ_BIP * static_cast<float>(pos) / 1e6f;
                    v = static_cast<int16_t>(amplitude * env * sinf(ph));
                }
            }
            bloc[2 * j] = v;
            bloc[2 * j + 1] = v;
        }
        size_t ecrit = 0;
        if (bsp_extra_i2s_write(bloc, sizeof(bloc), &ecrit, 100) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    s_son_fini.store(true);
    vTaskDelete(nullptr);
}

void son_demarrer()
{
    if (!ATORSPEED_SON) {
        ESP_LOGI(TAG, "Version d'essai muette : haut-parleur non ouvert, bips notés au journal");
        return;
    }
    if (s_son_marche.load()) {
        return;
    }
    if (bsp_extra_audio_session_acquire(BSP_EXTRA_AUDIO_OWNER_ATORSPEED) != ESP_OK) {
        ESP_LOGW(TAG, "Son occupé : pas de bip");
        return;
    }
    s_son_session = true;
    if (bsp_extra_codec_set_fs(SON_FREQ_ECH, 16, I2S_SLOT_MODE_STEREO) != ESP_OK) {
        ESP_LOGW(TAG, "Codec audio indisponible : pas de bip");
        bsp_extra_audio_session_release(BSP_EXTRA_AUDIO_OWNER_ATORSPEED);
        s_son_session = false;
        return;
    }
    s_son_fini.store(false);
    s_son_marche.store(true);
    if (xTaskCreatePinnedToCore(tache_son, "atorspeed_son", 3072, nullptr, 6, nullptr, tskNO_AFFINITY) != pdPASS) {
        s_son_marche.store(false);
        s_son_fini.store(true);
        ESP_LOGW(TAG, "Tâche du son non créée");
    }
}

void son_arreter()
{
    s_alerte_t0.store(0);
    s_son_marche.store(false);
    for (int i = 0; i < 40 && !s_son_fini.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (s_son_session) {
        bsp_extra_codec_dev_stop();   // codec et amplificateur fermés
        bsp_extra_audio_session_release(BSP_EXTRA_AUDIO_OWNER_ATORSPEED);
        s_son_session = false;
    }
}

// --- Réglages ---

int lire_reglage(const char *cle, int defaut)
{
    nvs_handle_t h = 0;
    uint32_t v = static_cast<uint32_t>(defaut);
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, cle, &v);
        nvs_close(h);
    }
    return static_cast<int>(v);
}

void ecrire_reglage(const char *cle, int v)
{
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, cle, static_cast<uint32_t>(v));
        nvs_commit(h);
        nvs_close(h);
    }
}

int maximum_valide(int m)
{
    return (m == 5000 || m == 7000 || m == 9000) ? m : MAX_DEFAUT;
}

int seuil_valide(int s, int maximum)
{
    if (s < SEUIL_RETOUR || s > maximum || s % SEUIL_PAS != 0) {
        return SEUIL_DEFAUT <= maximum ? SEUIL_DEFAUT : SEUIL_RETOUR;
    }
    return s;
}

// Simulation (outil USB)
std::atomic<int> s_sim_regime{-1};
std::atomic<int> s_sim_etat{-1};
// Trou simulé (pendant une simulation de régime) : fin du trou (esp_timer), sans réponse ou NO DATA.
constexpr int64_t SIM_PERIODE_US = 100000;     // une lecture simulée toutes les 100 ms
constexpr int64_t SIM_DELAI_US = 2500000;      // « pas de réponse » compté toutes les 2,5 s (délai de la vraie lecture)
std::atomic<int64_t> s_sim_trou_debut_us{0};
std::atomic<int64_t> s_sim_trou_fin_us{0};
std::atomic<bool> s_sim_trou_muet{false};

float angle_de(int regime, int maximum)
{
    if (regime < 0) regime = 0;
    if (regime > maximum) regime = maximum;
    return ANGLE_DEBUT + ANGLE_COURSE * static_cast<float>(regime) / static_cast<float>(maximum);
}

lv_point_precise_t point(float angle, float r)
{
    const float rad = angle * 3.14159265f / 180.0f;
    return {static_cast<lv_value_precise_t>(CX + r * sinf(rad)), static_cast<lv_value_precise_t>(CY - r * cosf(rad))};
}

lv_obj_t *texte(lv_obj_t *parent, const lv_font_t *police, uint32_t couleur)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, police, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

const char *texte_etat(ObdEtat e)
{
    switch (e) {
    case ObdEtat::RECHERCHE: return "Recherche du module…";
    case ObdEtat::CONNEXION: return "Connexion…";
    case ObdEtat::CONTACT_COUPE: return "Contact coupé ?";
    case ObdEtat::PERDU: return "Module perdu,\nnouvelle recherche…";
    case ObdEtat::OCCUPE: return "Module occupé ?\nFermez l'appli OBD du téléphone";
    case ObdEtat::LECTURE: return "";
    case ObdEtat::ARRET:
    default: return "Bluetooth arrêté";
    }
}

class AppAtorSpeed : public esp_brookesia::systems::phone::App {
public:
    AppAtorSpeed() : App("AtorSpeed", &img_app_atorspeed, true, false, false) {}

    bool run() override
    {
        _maximum = maximum_valide(lire_reglage("as_max", MAX_DEFAUT));
        _seuil = seuil_valide(lire_reglage("as_seuil", SEUIL_DEFAUT), _maximum);

        lv_obj_t *ecran = lv_screen_active();
        lv_obj_set_style_bg_color(ecran, lv_color_hex(C_FOND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(ecran, LV_OPA_COVER, LV_PART_MAIN);
        _racine = lv_obj_create(ecran);
        lv_obj_remove_style_all(_racine);
        lv_obj_set_size(_racine, BSP_LCD_H_RES, BSP_LCD_V_RES);
        lv_obj_set_pos(_racine, 0, 0);
        lv_obj_set_style_bg_color(_racine, lv_color_hex(C_FOND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(_racine, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_remove_flag(_racine, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(_racine, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(_racine, sur_toucher, LV_EVENT_CLICKED, this);
        _sim_suivi.remettre_a_zero();
        _sim_prochaine_us = 0;
        _sim_utilisee = false;

        _graduations = lv_obj_create(_racine);
        lv_obj_remove_style_all(_graduations);
        lv_obj_set_size(_graduations, BSP_LCD_H_RES, BSP_LCD_V_RES);
        lv_obj_set_pos(_graduations, 0, 0);
        lv_obj_remove_flag(_graduations, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));

        // Aiguille : de l'anneau central au bord (le centre reste libre pour les chiffres).
        _aiguille = lv_line_create(_racine);
        lv_obj_set_style_line_width(_aiguille, 7, LV_PART_MAIN);
        lv_obj_set_style_line_color(_aiguille, lv_color_hex(C_AIGUILLE), LV_PART_MAIN);
        lv_obj_set_style_line_rounded(_aiguille, true, LV_PART_MAIN);
        lv_obj_remove_flag(_aiguille, LV_OBJ_FLAG_CLICKABLE);

        _chiffres = texte(_racine, &dseg7_64, C_BLANC);
        lv_obj_align(_chiffres, LV_ALIGN_TOP_MID, 0, CY - 40);
        _unite = texte(_racine, &montserrat_fr_22, C_TEXTE);
        lv_label_set_text(_unite, "tr/min");
        lv_obj_align(_unite, LV_ALIGN_TOP_MID, 0, CY + 34);
        _etat = texte(_racine, &montserrat_fr_22, C_BLANC);
        lv_obj_set_width(_etat, 330);
        lv_label_set_long_mode(_etat, LV_LABEL_LONG_WRAP);
        lv_obj_align(_etat, LV_ALIGN_TOP_MID, 0, CY + 146);
        _seuil_txt = texte(_racine, &montserrat_fr_22, C_GRIS);
        lv_obj_align(_seuil_txt, LV_ALIGN_TOP_MID, 0, CY + 212);

        // Voile de l'alerte : plein écran, rouge ou noir, avec seulement les chiffres du régime.
        // Le cadran complet demande ~125 ms par dessin (tampon de 20 lignes) : trop lent pour
        // 10 changements par seconde. Le voile cache tout le reste, LVGL ne dessine alors que
        // lui (un aplat + un texte), assez vite pour un clignotement régulier.
        _voile = lv_obj_create(_racine);
        lv_obj_remove_style_all(_voile);
        lv_obj_set_size(_voile, BSP_LCD_H_RES, BSP_LCD_V_RES);
        lv_obj_set_pos(_voile, 0, 0);
        lv_obj_set_style_bg_color(_voile, lv_color_hex(C_FOND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(_voile, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_remove_flag(_voile, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
        lv_obj_add_flag(_voile, LV_OBJ_FLAG_HIDDEN);
        _voile_chiffres = texte(_voile, &dseg7_64, C_BLANC);
        lv_obj_align(_voile_chiffres, LV_ALIGN_TOP_MID, 0, CY - 40);
        lv_obj_t *u = texte(_voile, &montserrat_fr_22, C_BLANC);
        lv_label_set_text(u, "tr/min");
        lv_obj_align(u, LV_ALIGN_TOP_MID, 0, CY + 34);

        construire_graduations();
        _regime_aff = 0;
        _angle_aff = -999;
        orienter(0);
        _numero_vu = 0;
        _rouge = false;
        _voile_vu = false;
        _texte_etat = nullptr;
        _chiffres_txt[0] = '\0';
        _seuil_vif_jusqua = 0;
        s_alerte_t0.store(0);
        maj_seuil_txt();
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            static_cast<AppAtorSpeed *>(lv_timer_get_user_data(t))->rafraichir();
        }, 20, this);

        veille_suspendre(true);       // écran allumé tant qu'AtorSpeed est ouverte
        _ouvert = true;
        rafraichir();
        son_demarrer();
        if (!obd_demarrer()) {
            ESP_LOGE(TAG, "Bluetooth non démarré");
        }
        ESP_LOGI(TAG, "AtorSpeed ouvert (seuil %d, maximum %d tr/min)", _seuil, _maximum);
        return true;
    }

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
        obd_arreter();
        son_arreter();
        veille_suspendre(false);
        if (_sim_utilisee) {   // Bilan des trames simulées
            const trames::Compteurs &c = _sim_suivi.compteurs();
            ESP_LOGI(TAG, "Trames simulées : %lu régimes, %lu manquées (pas de réponse %lu, NO DATA %lu), contact coupé "
                     "%lu fois, plus long trou %lu ms", static_cast<unsigned long>(c.regimes),
                     static_cast<unsigned long>(c.manquees()), static_cast<unsigned long>(c.pas_de_reponse),
                     static_cast<unsigned long>(c.no_data), static_cast<unsigned long>(c.contact_coupe),
                     static_cast<unsigned long>(c.plus_long_trou_ms));
        }
        _racine = nullptr;    // l'écran par défaut est nettoyé par Brookesia
        _graduations = nullptr;
        _arc = nullptr;
        _voile = nullptr;
        _voile_chiffres = nullptr;
        _nb_traits = 0;
        ESP_LOGI(TAG, "AtorSpeed fermé (Bluetooth et son coupés)");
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

    void toucher()
    {
        int s = _seuil + SEUIL_PAS;
        if (s > _maximum) {
            s = SEUIL_RETOUR;
        }
        definir_seuil(s);
        _seuil_vif_jusqua = esp_timer_get_time() + 1500000;
        ESP_LOGI(TAG, "Seuil : %d tr/min", _seuil);
    }

    void regler(int seuil, int maximum)
    {
        if (!_ouvert) {
            _maximum = maximum_valide(lire_reglage("as_max", MAX_DEFAUT));
            _seuil = seuil_valide(lire_reglage("as_seuil", SEUIL_DEFAUT), _maximum);
        }
        if (maximum > 0) {
            _maximum = maximum_valide(maximum);
            ecrire_reglage("as_max", _maximum);
            if (_ouvert) {
                construire_graduations();
            }
        }
        if (seuil > 0) {
            definir_seuil(seuil_valide(seuil, _maximum));
        } else if (_seuil > _maximum) {
            definir_seuil(seuil_valide(_seuil, _maximum));
        }
    }

    void decrire(char *t, size_t n) const
    {
        const ObdInfo i = obd_info();
        const ObdCompteurs k = obd_compteurs();
        const trames::Compteurs &s = _sim_suivi.compteurs();
        const int ecrit = std::snprintf(t, n,
                      "ATORSPEED ouvert=%d etat=%d regime=%u valide=%d lectures_s=%.1f duree_ms=%u numero=%lu "
                      "protocole=%s seuil=%d max=%d alerte=%d ble=%d module_retenu=%d filtre=%s sim_regime=%d sim_etat=%d "
                      "son=%d amplitude=%d bips=%lu bips_joues=%lu",
                      _ouvert ? 1 : 0, static_cast<int>(i.etat), i.regime, i.regime_ok ? 1 : 0, i.lectures_s,
                      i.duree_ms, static_cast<unsigned long>(i.numero), i.protocole,
                      _ouvert ? _seuil : seuil_valide(lire_reglage("as_seuil", SEUIL_DEFAUT),
                                                     maximum_valide(lire_reglage("as_max", MAX_DEFAUT))),
                      _ouvert ? _maximum : maximum_valide(lire_reglage("as_max", MAX_DEFAUT)),
                      s_alerte_t0.load() != 0 ? 1 : 0, obd_actif() ? 1 : 0, obd_module_retenu() ? 1 : 0,
                      obd_filtre_actuel()[0] ? obd_filtre_actuel() : "-", s_sim_regime.load(), s_sim_etat.load(),
                      ATORSPEED_SON, s_amplitude.load(), static_cast<unsigned long>(s_bips.load()),
                      static_cast<unsigned long>(s_bips_joues.load()));
        // Trames manquées (vraie lecture) et trames simulées.
        if (ecrit > 0 && static_cast<size_t>(ecrit) < n) {
            std::snprintf(t + ecrit, n - ecrit,
                          "\nTRAMES regimes=%lu manquees=%lu pas_de_reponse=%lu no_data=%lu stopped=%lu erreur=%lu autre=%lu "
                          "contact_coupe=%lu plus_long_trou_ms=%lu\nTRAMES_SIMULEES regimes=%lu pas_de_reponse=%lu no_data=%lu "
                          "contact_coupe=%lu plus_long_trou_ms=%lu trou_en_cours=%d",
                          static_cast<unsigned long>(k.regimes),
                          static_cast<unsigned long>(k.pas_de_reponse + k.no_data + k.stopped + k.erreur + k.autre),
                          static_cast<unsigned long>(k.pas_de_reponse), static_cast<unsigned long>(k.no_data),
                          static_cast<unsigned long>(k.stopped), static_cast<unsigned long>(k.erreur),
                          static_cast<unsigned long>(k.autre), static_cast<unsigned long>(k.contact_coupe),
                          static_cast<unsigned long>(k.plus_long_trou_ms), static_cast<unsigned long>(s.regimes),
                          static_cast<unsigned long>(s.pas_de_reponse), static_cast<unsigned long>(s.no_data),
                          static_cast<unsigned long>(s.contact_coupe), static_cast<unsigned long>(s.plus_long_trou_ms),
                          esp_timer_get_time() < s_sim_trou_fin_us.load() ? 1 : 0);
        }
    }

private:
    static void sur_toucher(lv_event_t *e)
    {
        static_cast<AppAtorSpeed *>(lv_event_get_user_data(e))->toucher();
    }

    void definir_seuil(int s)
    {
        _seuil = s;
        ecrire_reglage("as_seuil", _seuil);
        if (_ouvert) {
            colorer_zone();
            maj_seuil_txt();
        }
    }

    void maj_seuil_txt()
    {
        char t[32];
        std::snprintf(t, sizeof(t), "Seuil %d tr/min", _seuil);
        lv_label_set_text(_seuil_txt, t);
    }

    void construire_graduations()
    {
        lv_obj_clean(_graduations);
        _nb_traits = 0;
        // Anneau autour des chiffres
        lv_obj_t *anneau = lv_obj_create(_graduations);
        lv_obj_remove_style_all(anneau);
        lv_obj_set_size(anneau, 232, 232);
        lv_obj_set_pos(anneau, CX - 116, CY - 116);
        lv_obj_set_style_radius(anneau, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_border_width(anneau, 2, LV_PART_MAIN);
        lv_obj_set_style_border_color(anneau, lv_color_hex(C_ANNEAU), LV_PART_MAIN);
        lv_obj_remove_flag(anneau, LV_OBJ_FLAG_CLICKABLE);

        // Zone rouge : arc du seuil au maximum, juste à l'extérieur des graduations.
        _arc = lv_arc_create(_graduations);
        lv_obj_set_size(_arc, 396, 396);
        lv_obj_set_pos(_arc, CX - 198, CY - 198);
        lv_obj_remove_flag(_arc, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(_arc, 9, LV_PART_MAIN);
        lv_obj_set_style_arc_color(_arc, lv_color_hex(C_ROUGE_ZONE), LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(_arc, false, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(_arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(_arc, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_pad_all(_arc, 0, LV_PART_KNOB);
        lv_obj_set_style_pad_all(_arc, 0, LV_PART_MAIN);

        for (int r = 0; r <= _maximum && _nb_traits < MAX_TRAITS; r += PAS_GRADUATION) {
            const bool grand = r % 1000 == 0;
            const float a = angle_de(r, _maximum);
            _pts[_nb_traits][0] = point(a, grand ? 158.0f : 173.0f);
            _pts[_nb_traits][1] = point(a, 188.0f);
            lv_obj_t *l = lv_line_create(_graduations);
            lv_line_set_points(l, _pts[_nb_traits], 2);
            lv_obj_set_style_line_width(l, grand ? 6 : 3, LV_PART_MAIN);
            lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
            _traits[_nb_traits] = l;
            _traits_regime[_nb_traits] = r;
            ++_nb_traits;
            if (grand) {
                lv_obj_t *c = texte(_graduations, &montserrat_fr_28, C_BLANC);
                char t[12];
                std::snprintf(t, sizeof(t), "%d", r / 1000);
                lv_label_set_text(c, t);
                const lv_point_precise_t p = point(a, 135.0f);
                lv_obj_update_layout(c);
                lv_obj_set_pos(c, static_cast<int32_t>(p.x) - lv_obj_get_width(c) / 2,
                               static_cast<int32_t>(p.y) - lv_obj_get_height(c) / 2);
            }
        }
        colorer_zone();
        _angle_aff = -999;   // aiguille à replacer sur la nouvelle échelle
    }

    void colorer_zone()
    {
        if (_arc == nullptr) {
            return;
        }
        // Angles LVGL : 0° = 3 h, sens horaire.
        float debut = angle_de(_seuil, _maximum) - 90.0f;
        float fin = angle_de(_maximum, _maximum) - 90.0f;
        while (debut < 0) debut += 360.0f;
        while (fin < 0) fin += 360.0f;
        lv_arc_set_bg_angles(_arc, static_cast<lv_value_precise_t>(debut), static_cast<lv_value_precise_t>(fin));
        lv_obj_set_style_arc_opa(_arc, _seuil < _maximum ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
        for (int i = 0; i < _nb_traits; ++i) {
            const bool rouge = _traits_regime[i] >= _seuil;
            const bool grand = _traits_regime[i] % 1000 == 0;
            lv_obj_set_style_line_color(_traits[i], lv_color_hex(rouge ? C_ROUGE_ZONE : (grand ? C_BLANC : C_GRIS)),
                                        LV_PART_MAIN);
        }
    }

    void orienter(float regime)
    {
        const float a = angle_de(static_cast<int>(regime), _maximum);
        if (std::fabs(a - _angle_aff) < 0.25f) {
            return;
        }
        _angle_aff = a;
        _pts_aiguille[0] = point(a, 120.0f);
        _pts_aiguille[1] = point(a, 184.0f);
        lv_line_set_points(_aiguille, _pts_aiguille, 2);
    }

    void rafraichir()
    {
        const int64_t maintenant = esp_timer_get_time();
        ObdInfo i = obd_info();
        const int sim_etat = s_sim_etat.load();
        const int sim_regime = s_sim_regime.load();
        if (sim_etat >= 0) {
            i.etat = static_cast<ObdEtat>(sim_etat);
            i.regime_ok = false;
        }
        if (sim_regime >= 0) {
            // Lectures simulées toutes les 100 ms, avec les trous demandés (« atorspeed trou »),
            // passées par les mêmes règles que la vraie lecture (suivi_trames).
            simuler_lectures(maintenant, sim_regime);
            i.regime_ok = !_sim_coupe && _sim_recu_us > 0;
            i.regime = _sim_regime_lu;
            i.recu_us = _sim_recu_us;
            if (sim_etat < 0) {
                i.etat = _sim_coupe ? ObdEtat::CONTACT_COUPE : ObdEtat::LECTURE;
            }
        } else {
            _sim_prochaine_us = 0;
        }
        const bool valide = i.regime_ok && i.etat == ObdEtat::LECTURE && maintenant - i.recu_us < FRAIS_US;

        // Maximum du compte-tours : +2000 dès qu'un régime lu le dépasse (9000 au plus).
        if (valide && i.regime > _maximum && _maximum < MAX_PLAFOND) {
            while (i.regime > _maximum && _maximum < MAX_PLAFOND) {
                _maximum += MAX_PAS;
            }
            ecrire_reglage("as_max", _maximum);
            ESP_LOGI(TAG, "Maximum du compte-tours : %d tr/min (régime lu %u)", _maximum, i.regime);
            construire_graduations();
        }

        // Alerte : régime ≥ seuil → clignotement rouge 5 fois par seconde + bip.
        const bool alerte = valide && i.regime >= _seuil;
        int64_t t0 = s_alerte_t0.load();
        if (alerte && t0 == 0) {
            t0 = maintenant;
            s_alerte_t0.store(t0);
            ESP_LOGI(TAG, "Alerte : %u tr/min ≥ seuil %d", i.regime, _seuil);
        } else if (!alerte && t0 != 0) {
            t0 = 0;
            s_alerte_t0.store(0);
            ESP_LOGI(TAG, "Fin de l'alerte");
        }
        const bool rouge = t0 != 0 && ((maintenant - t0) % PERIODE_ALERTE_US) < ECLAT_US;
        if (t0 != 0) {
            const int64_t n = (maintenant - t0) / PERIODE_ALERTE_US;
            if (n != _bip_vu) {
                _bip_vu = n;
                s_bips.fetch_add(1);
                ESP_LOGI(TAG, "Bip%s n=%lld t=%lld ms", ATORSPEED_SON ? "" : " (muet)", static_cast<long long>(n),
                         static_cast<long long>((t0 + n * PERIODE_ALERTE_US) / 1000));
            }
        } else {
            _bip_vu = -1;
        }
        if ((t0 != 0) != _voile_vu) {
            _voile_vu = t0 != 0;
            if (_voile_vu) {
                lv_obj_remove_flag(_voile, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(_voile, LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (rouge != _rouge) {
            _rouge = rouge;
            if (!ATORSPEED_SON && t0 != 0) {   // version d'essai : heure de chaque changement de couleur
                ESP_LOGI(TAG, "Écran %s t=%lld ms", rouge ? "rouge" : "noir", static_cast<long long>(maintenant / 1000));
            }
            lv_obj_set_style_bg_color(_voile, lv_color_hex(rouge ? C_ROUGE_ECRAN : C_FOND), LV_PART_MAIN);
        }

        // Chiffres et aiguille
        char t[8];
        if (valide) {
            std::snprintf(t, sizeof(t), "%u", i.regime);
        } else {
            std::snprintf(t, sizeof(t), "----");
        }
        if (std::strcmp(t, _chiffres_txt) != 0) {
            std::snprintf(_chiffres_txt, sizeof(_chiffres_txt), "%s", t);
            lv_label_set_text(_chiffres, t);
            lv_label_set_text(_voile_chiffres, t);
        }
        const float cible = valide ? static_cast<float>(i.regime) : 0.0f;
        // Lissage léger de l'aiguille (≈ 60 ms) ; les chiffres et l'alerte suivent la valeur brute.
        _regime_aff += (cible - _regime_aff) * 0.5f;
        if (std::fabs(cible - _regime_aff) < 10.0f) {
            _regime_aff = cible;
        }
        orienter(_regime_aff);

        const char *e = valide ? "" : texte_etat(i.etat);
        if (e != _texte_etat) {
            _texte_etat = e;
            lv_label_set_text(_etat, e);
        }
        const bool vif = maintenant < _seuil_vif_jusqua;
        if (vif != _seuil_vif) {
            _seuil_vif = vif;
            lv_obj_set_style_text_color(_seuil_txt, lv_color_hex(vif ? C_BLANC : C_GRIS), LV_PART_MAIN);
        }
    }

    // Lectures simulées (une toutes les 100 ms) ; pendant un trou, NO DATA (ou rien si muet).
    void simuler_lectures(int64_t maintenant, int sim_regime)
    {
        if (_sim_prochaine_us == 0 || maintenant - _sim_prochaine_us > 1000000) {
            _sim_prochaine_us = maintenant;       // départ (ou retard d'affichage) : pas de rattrapage
            _sim_suivi.connexion();
            _sim_utilisee = true;
        }
        while (maintenant >= _sim_prochaine_us) {
            const int64_t t = _sim_prochaine_us;
            _sim_prochaine_us += SIM_PERIODE_US;
            if (t >= s_sim_trou_debut_us.load() && t < s_sim_trou_fin_us.load()) {
                if (s_sim_trou_muet.load()) {
                    if (t - _sim_dernier_delai_us >= SIM_DELAI_US) {
                        _sim_dernier_delai_us = t;
                        if (t > s_sim_trou_debut_us.load()) {
                            _sim_suivi.pas_de_reponse();
                        }
                    }
                } else if (_sim_suivi.mauvaise(trames::Trame::NO_DATA, true, t).contact_coupe) {
                    _sim_coupe = true;
                    ESP_LOGI(TAG, "Simulation : contact coupé (%lld ms après le dernier régime)",
                             static_cast<long long>((t - _sim_recu_us) / 1000));
                }
            } else {
                _sim_suivi.regime(t);
                _sim_dernier_delai_us = t;
                _sim_recu_us = t;
                _sim_coupe = false;
                _sim_regime_lu = static_cast<uint16_t>(sim_regime);
            }
        }
    }

    trames::Suivi _sim_suivi;
    int64_t _sim_prochaine_us = 0;
    int64_t _sim_recu_us = 0;
    int64_t _sim_dernier_delai_us = 0;
    bool _sim_coupe = false;
    bool _sim_utilisee = false;
    uint16_t _sim_regime_lu = 0;

    lv_obj_t *_racine = nullptr;
    lv_obj_t *_graduations = nullptr;
    lv_obj_t *_arc = nullptr;
    lv_obj_t *_aiguille = nullptr;
    lv_obj_t *_chiffres = nullptr;
    lv_obj_t *_unite = nullptr;
    lv_obj_t *_etat = nullptr;
    lv_obj_t *_seuil_txt = nullptr;
    lv_obj_t *_voile = nullptr;
    lv_obj_t *_voile_chiffres = nullptr;
    bool _voile_vu = false;
    lv_timer_t *_minuteur = nullptr;
    lv_obj_t *_traits[MAX_TRAITS] = {};
    int _traits_regime[MAX_TRAITS] = {};
    lv_point_precise_t _pts[MAX_TRAITS][2] = {};
    lv_point_precise_t _pts_aiguille[2] = {};
    int _nb_traits = 0;
    int _seuil = SEUIL_DEFAUT;
    int _maximum = MAX_DEFAUT;
    float _regime_aff = 0;
    float _angle_aff = -999;
    uint32_t _numero_vu = 0;
    bool _rouge = false;
    bool _ouvert = false;
    bool _seuil_vif = false;
    int64_t _seuil_vif_jusqua = 0;
    int64_t _bip_vu = -1;
    const char *_texte_etat = nullptr;
    char _chiffres_txt[8] = "";
};

AppAtorSpeed *s_app = nullptr;

} // namespace

esp_brookesia::systems::phone::App *appli_atorspeed()
{
    if (s_app == nullptr) {
        s_app = new AppAtorSpeed();
    }
    return s_app;
}

bool atorspeed_ouvert()
{
    return s_app != nullptr && s_app->ouvert();
}

bool atorspeed_fermer_si_ouvert()
{
    if (s_app != nullptr && s_app->ouvert()) {
        s_app->fermer();
        return true;
    }
    return false;
}

void atorspeed_simuler(int regime, int etat)
{
    s_sim_regime.store(regime);
    s_sim_etat.store(etat);
}

bool atorspeed_simuler_trou(uint32_t ms, bool muet)
{
    if (s_sim_regime.load() < 0 || ms == 0 || ms > 60000) {
        return false;
    }
    const int64_t debut = esp_timer_get_time();
    s_sim_trou_muet.store(muet);
    s_sim_trou_fin_us.store(0);
    s_sim_trou_debut_us.store(debut);
    s_sim_trou_fin_us.store(debut + static_cast<int64_t>(ms) * 1000);
    ESP_LOGI(TAG, "Simulation : trou de %lu ms (%s)", static_cast<unsigned long>(ms), muet ? "aucune réponse" : "NO DATA");
    return true;
}

void atorspeed_amplitude(int a)
{
    if (a < 0) a = 0;
    if (a > static_cast<int>(SON_AMPLITUDE)) a = static_cast<int>(SON_AMPLITUDE);
    s_amplitude.store(a);
}

void atorspeed_toucher()
{
    if (s_app != nullptr && s_app->ouvert()) {
        s_app->toucher();
    }
}

void atorspeed_regler(int seuil, int maximum)
{
    if (s_app == nullptr) {
        appli_atorspeed();
    }
    s_app->regler(seuil, maximum);
}

void atorspeed_etat(char *texte, size_t taille)
{
    if (s_app == nullptr) {
        appli_atorspeed();
    }
    s_app->decrire(texte, taille);
}

} // namespace montre
