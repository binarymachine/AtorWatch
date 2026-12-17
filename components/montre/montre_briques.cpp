/*
 * Application « Casse-briques » (NOM_APPLI) : casse-briques joué en penchant le poignet.
 * La raquette suit l'inclinaison gauche-droite de la montre (module commun inclinaison_jeu.cpp) ; la
 * balle part au coup de poignet (détecteur de « Un petit bond ») ou à l'appui. Règles :
 * casse_briques.cpp ; essais sur le Mac : tests/test_casse_briques.sh.
 *
 *  - écran : fond noir (AMOLED), marges de 24 px ; en haut le score, le niveau et les vies (trois
 *    petits disques) ; briques = rectangles arrondis de couleurs franches (une couleur par rangée),
 *    cachées une à une ; balle = petit disque clair ; raquette = rectangle arrondi à y = 432. Seules
 *    la balle et la raquette bougent (LVGL ne redessine que leurs zones ; un dessin de tout l'écran
 *    prend ≈ 155 ms) ; une brique n'est redessinée que quand elle disparaît, la grille entière qu'au
 *    changement de niveau ; les messages (au centre) ne changent qu'au changement d'état ;
 *  - commande : neutre de l'inclinaison qui suit le poignet tant que la balle est posée (raquette
 *    au milieu), figé au lancer (la façon de tenir le poignet à ce moment-là vaut « milieu ») : repris
 *    à chaque vie, chaque niveau, chaque partie. Course (« brq_course », 18° par défaut) et sens
 *    (« brq_inverse ») gardés en NVS ;
 *  - secours au doigt : glisser le doigt déplace la raquette (le doigt garde la main jusqu'au
 *    prochain lancer) ; un appui lance la balle ;
 *  - une petite tâche lit l'accéléromètre toutes les 10 ms (mode jeu du capteur : ±4 g, 128 Hz,
 *    montre_geste.cpp, inchangé), donne chaque mesure à l'inclinaison (sous un verrou) et au
 *    détecteur du coup de poignet (seuil du jeu de course, « jeu_seuil », lu seulement) ; le
 *    minuteur LVGL (30 ms) fait avancer la partie avec le temps réel écoulé (100 ms au plus) ;
 *  - écran gardé allumé tant que le jeu est ouvert ; 60 s sans jouer (ni raquette déplacée de plus
 *    de 8 px, ni appui, ni coup de poignet) : retour au cadran ; aucun son, aucun vibreur ;
 *  - record en NVS (« montre » / « brq_record », écrit seulement quand il est battu) ;
 *  - toutes les 5 s en jeu, une ligne au journal : images par seconde, temps moyen et maximal d'un
 *    tour du minuteur, briques restantes ;
 *  - démonstration (« briques demo 1 ») : la raquette suit la balle toute seule ; ne compte pas
 *    comme activité, ne change jamais le record.
 *
 * Outil USB (commande « briques ») :
 *   briques                état : ouvert, état de la partie, score, record, niveau, vies, briques
 *                          restantes, angle lissé, neutre, commande, course, inversion, images par
 *                          seconde, capteur
 *   briques demo 1|0       démonstration
 *   briques course <deg>   course de l'inclinaison (6 à 45°, écart au neutre pour aller au bord), gardée
 *   briques inverse 1|0    sens de la commande retourné, gardé
 *   briques lancer         comme un appui
 *   briques record 0       record remis à zéro
 *   briques trace <n>      n lignes toutes les 100 ms : angle, neutre, commande, raquette (jeu ouvert)
 * et « ouvrir briques » (montre_debug.cpp).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "bsp/esp-bsp.h"
#include "casse_briques.hpp"
#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "inclinaison_jeu.hpp"
#include "jeu_course.hpp"
#include "montre_geste.hpp"
#include "nvs.h"

LV_IMAGE_DECLARE(img_app_briques);

namespace montre {

namespace {

namespace br = briques;
namespace inc = inclinaison;

constexpr char TAG[] = "briques";
constexpr char NOM_APPLI[] = "Casse-briques";  // 116 px en Montserrat 16 : tient sous l'icône (case de 130 px)

// Écran (410 × 502) : marges de 24 px (coins arrondis).
constexpr int32_t LARGEUR = BSP_LCD_H_RES;
constexpr int32_t MARGE = 24;
constexpr int32_t BANDEAU_Y = 24;              // score, niveau, vies
constexpr int32_t SCORE_X = 56;
constexpr int VIES_AFFICHEES = 3;              // br::Params::vies
constexpr int32_t VIE_D = 12;                  // disque d'une vie
constexpr int32_t VIE_ECART = 8;
constexpr int32_t VIE_DROITE = 354;            // bord droit du dernier disque
constexpr int32_t VIE_Y = BANDEAU_Y + 10;
constexpr int32_t TERRAIN_HAUT = 72;
constexpr int32_t TITRE_Y = 258;               // messages, sous les briques
constexpr int32_t MESSAGE_Y = 298;
constexpr int32_t BRIQUE_RAYON = 4;
constexpr int32_t RAQUETTE_Y = 432;
constexpr int32_t TERRAIN_BAS = 490;

constexpr uint32_t C_TEXTE = 0x9A9A9A;
constexpr uint32_t C_BLANC = 0xF0F0F0;
constexpr uint32_t C_LIGNE = 0x2A2A2A;
constexpr uint32_t C_BALLE = 0xF0F0F0;
constexpr uint32_t C_RAQUETTE = 0xC8CDD2;
constexpr uint32_t C_VIE = 0xE5484D;
constexpr uint32_t C_VIE_PERDUE = 0x3A3A3A;
// Une couleur franche par rangée (du haut vers le bas) : rouge, orange, jaune, vert, bleu, violet.
constexpr uint32_t COULEURS[br::NB_COULEURS] = {0xE5484D, 0xF08C2E, 0xF2C94C, 0x4CC38A, 0x3E8EDE, 0x9B6BDF};

constexpr uint32_t PERIODE_MS = 30;            // minuteur LVGL
constexpr uint32_t PERIODE_CAPTEUR_MS = 10;    // lecture de l'accéléromètre
constexpr int64_t INACTIF_US = 60000000;       // 60 s sans jouer : retour au cadran
constexpr int64_t MESURE_US = 5000000;         // ligne de mesure au journal
constexpr float DT_MAX_S = 0.1f;               // LVGL retardé : la partie n'avance pas d'un coup
constexpr float ACTIVITE_PX = 8.0f;            // raquette déplacée de plus : le joueur joue
constexpr int32_t GLISSE_PX = 10;              // doigt déplacé de plus : il pousse la raquette

// --- Réglages (NVS « montre ») ---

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

int course_valide(uint32_t v)
{
    return (v >= static_cast<uint32_t>(inc::COURSE_MIN_DEG) && v <= static_cast<uint32_t>(inc::COURSE_MAX_DEG))
               ? static_cast<int>(v) : static_cast<int>(inc::COURSE_DEFAUT_DEG);
}

// --- Partagé entre la tâche du capteur, le minuteur LVGL et l'outil USB ---
SemaphoreHandle_t s_verrou = nullptr;          // protège s_inc
inc::Inclinaison s_inc;
std::atomic<int> s_course{-1};                 // degrés ; -1 : pas encore lu en NVS
std::atomic<int> s_inverse{-1};                // 0 / 1 ; -1 : pas encore lu en NVS
std::atomic<bool> s_lancer_poignet{false};     // coup de poignet vu par la tâche du capteur
std::atomic<bool> s_lancer_demande{false};     // « briques lancer »
std::atomic<bool> s_record_raz{false};
std::atomic<bool> s_demo{false};
std::atomic<uint32_t> s_coups{0};
std::atomic<uint32_t> s_lectures{0};
std::atomic<uint32_t> s_ratees{0};
std::atomic<bool> s_tache_marche{false};
std::atomic<bool> s_tache_finie{true};
std::atomic<int> s_images_s_x10{-1};
// Copie de l'état pour l'outil USB (écrite par le minuteur LVGL).
std::atomic<uint8_t> s_etat{0};
std::atomic<uint32_t> s_score{0};
std::atomic<uint32_t> s_record{0};
std::atomic<int> s_niveau{1};
std::atomic<int> s_vies{0};
std::atomic<int> s_restantes{0};
std::atomic<int> s_raquette_x{0};
std::atomic<bool> s_doigt{false};

int course()
{
    int c = s_course.load();
    if (c < 0) {
        c = course_valide(lire_u32("brq_course", static_cast<uint32_t>(inc::COURSE_DEFAUT_DEG)));
        s_course.store(c);
    }
    return c;
}

bool inverse()
{
    int i = s_inverse.load();
    if (i < 0) {
        i = lire_u32("brq_inverse", 0) != 0 ? 1 : 0;
        s_inverse.store(i);
    }
    return i != 0;
}

int seuil_coup()
{
    const uint32_t v = lire_u32("jeu_seuil", jeu::SEUIL_DEFAUT_MG);   // seuil réglé dans « Un petit bond »
    return (v >= static_cast<uint32_t>(jeu::SEUIL_MIN_MG) && v <= static_cast<uint32_t>(jeu::SEUIL_MAX_MG))
               ? static_cast<int>(v) : jeu::SEUIL_DEFAUT_MG;
}

// Réglages de l'inclinaison relus (sous le verrou).
void appliquer_reglages()
{
    if (s_inc.reglages().course_deg != static_cast<float>(course())) {
        s_inc.definir_course(static_cast<float>(course()));
    }
    if (s_inc.reglages().inverse != inverse()) {
        s_inc.definir_inverse(inverse());
    }
}

// Tâche du capteur : une mesure toutes les 10 ms, donnée à l'inclinaison et au détecteur du coup.
void tache_capteur(void *arg)
{
    (void)arg;
    jeu::DetecteurCoup det;
    det.regler(seuil_coup());
    const geste::Axes axes = geste_axes();
    TickType_t reveil = xTaskGetTickCount();
    int64_t dernier_essai_us = 0;
    while (s_tache_marche.load()) {
        if (!veille_ecran_allume()) {
            // Écran éteint (application gardée « au poignet ») : capteur rendu, la veille s'en sert
            // pour le réveil si c'est le réglage. Repris au rallumage (comme le jeu et le niveau).
            if (geste_capteur_en_jeu()) {
                geste_capteur_fin_jeu();
            }
            det.remettre_a_zero();
            vTaskDelay(pdMS_TO_TICKS(200));
            reveil = xTaskGetTickCount();
            continue;
        }
        vTaskDelayUntil(&reveil, pdMS_TO_TICKS(PERIODE_CAPTEUR_MS));
        if (!geste_capteur_en_jeu()) {
            const int64_t maintenant = esp_timer_get_time();
            if (maintenant - dernier_essai_us >= 1000000) {   // un essai par seconde au plus
                dernier_essai_us = maintenant;
                geste_capteur_mode_jeu();
                det.remettre_a_zero();
            }
            continue;
        }
        int32_t c[3] = {0, 0, 0}, e[3] = {0, 0, 0};
        if (!geste_capteur_lire_jeu(c)) {
            s_ratees.fetch_add(1);
            continue;
        }
        s_lectures.fetch_add(1);
        geste::vers_ecran(axes, c, e);
        const uint32_t t_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        if (det.mesure(t_ms, e[0], e[1], e[2])) {
            s_lancer_poignet.store(true);
            s_coups.fetch_add(1);
        }
        if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(20)) == pdTRUE) {
            appliquer_reglages();
            s_inc.mesure(t_ms, e[0], e[1], e[2]);
            xSemaphoreGive(s_verrou);
        }
    }
    s_tache_finie.store(true);
    vTaskDelete(nullptr);
}

lv_obj_t *rectangle(lv_obj_t *parent, int32_t x, int32_t y, int32_t l, int32_t h, uint32_t couleur, int32_t rayon)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, l, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_radius(o, rayon, LV_PART_MAIN);
    lv_obj_set_style_bg_color(o, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(o, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return o;
}

lv_obj_t *texte(lv_obj_t *parent, const lv_font_t *police, uint32_t couleur, int32_t x, int32_t y, int32_t l,
                lv_text_align_t alignement)
{
    lv_obj_t *t = lv_label_create(parent);
    lv_label_set_text(t, "");
    lv_obj_set_width(t, l);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(t, police, LV_PART_MAIN);
    lv_obj_set_style_text_color(t, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_text_align(t, alignement, LV_PART_MAIN);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(t, x, y);
    return t;
}

class AppBriques : public esp_brookesia::systems::phone::App {
public:
    AppBriques() : App(NOM_APPLI, &img_app_briques, true, false, false) {}

    bool run() override
    {
        br::Params p;
        p.gauche = static_cast<float>(MARGE);
        p.droite = static_cast<float>(LARGEUR - MARGE);
        p.haut = static_cast<float>(TERRAIN_HAUT);
        p.bas = static_cast<float>(TERRAIN_BAS);
        p.raquette_y = static_cast<float>(RAQUETTE_Y);
        _params = p;
        _partie.initialiser(_params, esp_random());
        _partie.definir_record(lire_u32("brq_record", 0));
        s_coups.store(0);
        s_lectures.store(0);
        s_ratees.store(0);
        s_images_s_x10.store(-1);
        construire();
        _ouvert = true;
        demarrer();
        ESP_LOGI(TAG, "Casse-briques ouvert (record %lu, course %d°, sens %s, seuil du coup %d mg)",
                 static_cast<unsigned long>(_partie.record()), course(), inverse() ? "inversé" : "normal", seuil_coup());
        return true;
    }

    bool back() override
    {
        return notifyCoreClosed();
    }

    bool pause() override
    {
        arreter();
        ESP_LOGI(TAG, "Casse-briques en pause");
        return true;
    }

    bool resume() override
    {
        // La partie reprend du début, balle posée (le joueur n'est sans doute plus prêt).
        _partie.initialiser(_params, esp_random());
        _partie.definir_record(lire_u32("brq_record", 0));
        demarrer();
        ESP_LOGI(TAG, "Casse-briques repris");
        return true;
    }

    bool close() override
    {
        arreter();
        _ouvert = false;
        _racine = _balle = _raquette = _score = _niveau = _titre = _message = nullptr;
        for (lv_obj_t *&o : _briques) o = nullptr;
        for (lv_obj_t *&o : _vies) o = nullptr;
        ESP_LOGI(TAG, "Casse-briques fermé (%lu coups de poignet, %lu mesures, %lu ratées)",
                 static_cast<unsigned long>(s_coups.load()), static_cast<unsigned long>(s_lectures.load()),
                 static_cast<unsigned long>(s_ratees.load()));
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

    bool en_marche() const
    {
        return _minuteur != nullptr;
    }

private:
    void construire()
    {
        lv_obj_t *ecran = lv_screen_active();
        lv_obj_set_style_bg_color(ecran, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(ecran, LV_OPA_COVER, LV_PART_MAIN);
        _racine = lv_obj_create(ecran);
        lv_obj_remove_style_all(_racine);
        lv_obj_set_size(_racine, BSP_LCD_H_RES, BSP_LCD_V_RES);
        lv_obj_set_pos(_racine, 0, 0);
        lv_obj_set_style_bg_color(_racine, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(_racine, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_remove_flag(_racine, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(_racine, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(_racine, sur_toucher, LV_EVENT_ALL, this);

        // Bandeau : score à gauche, niveau au milieu, vies à droite ; fine ligne au-dessus du terrain.
        _score = texte(_racine, &montserrat_fr_28, C_BLANC, SCORE_X, BANDEAU_Y, 130, LV_TEXT_ALIGN_LEFT);
        _niveau = texte(_racine, &montserrat_fr_22, C_TEXTE, LARGEUR / 2 - 70, BANDEAU_Y + 4, 140, LV_TEXT_ALIGN_CENTER);
        for (int i = 0; i < VIES_AFFICHEES; ++i) {
            const int32_t x = VIE_DROITE - (VIES_AFFICHEES - i) * VIE_D - (VIES_AFFICHEES - 1 - i) * VIE_ECART;
            _vies[i] = rectangle(_racine, x, VIE_Y, VIE_D, VIE_D, C_VIE, LV_RADIUS_CIRCLE);
        }
        rectangle(_racine, MARGE, TERRAIN_HAUT - 4, LARGEUR - 2 * MARGE, 1, C_LIGNE, 0);

        // Briques : toutes les cases de la grille, montrées ou cachées selon le niveau.
        for (int i = 0; i < br::MAX_BRIQUES; ++i) {
            const br::Brique &b = _partie.brique(i);
            _briques[i] = rectangle(_racine, static_cast<int32_t>(std::lround(b.x)), static_cast<int32_t>(std::lround(b.y)),
                                    static_cast<int32_t>(_params.brique_l), static_cast<int32_t>(_params.brique_h),
                                    COULEURS[b.couleur], BRIQUE_RAYON);
            lv_obj_add_flag(_briques[i], LV_OBJ_FLAG_HIDDEN);
            _brique_aff[i] = 0;    // 0 : cachée ; sinon couleur + 1
        }
        _titre = texte(_racine, &montserrat_fr_28, C_BLANC, MARGE, TITRE_Y, LARGEUR - 2 * MARGE, LV_TEXT_ALIGN_CENTER);
        _message = texte(_racine, &montserrat_fr_22, C_TEXTE, MARGE, MESSAGE_Y, LARGEUR - 2 * MARGE, LV_TEXT_ALIGN_CENTER);
        const int32_t d = static_cast<int32_t>(2.0f * _params.balle_r);
        _raquette = rectangle(_racine, 0, RAQUETTE_Y, static_cast<int32_t>(_params.raquette_l),
                              static_cast<int32_t>(_params.raquette_h), C_RAQUETTE, static_cast<int32_t>(_params.raquette_h / 2));
        _balle = rectangle(_racine, 0, 0, d, d, C_BALLE, LV_RADIUS_CIRCLE);
        _balle_x = _balle_y = _raquette_x = INT32_MIN;
        _balle_visible = true;
        _score_aff = UINT32_MAX;
        _niveau_aff = -1;
        _vies_aff = -1;
        _messages_cle = UINT32_MAX;
    }

    void demarrer()
    {
        if (_minuteur != nullptr) {
            return;
        }
        veille_suspendre(true);    // écran allumé tant que le jeu est ouvert
        s_lancer_poignet.store(false);
        s_lancer_demande.store(false);
        s_record_raz.store(false);
        s_demo.store(false);
        _demo_partie = false;
        _doigt = false;
        _appui = false;
        _lancer_appui = false;
        _dernier_us = esp_timer_get_time();
        _activite_us = _dernier_us;
        _activite_x = _partie.raquette_x();
        _fermeture = false;
        _messages_cle = UINT32_MAX;
        mesure_remettre(_dernier_us);
        if (xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            inc::Reglages r;
            r.course_deg = static_cast<float>(course());
            r.inverse = inverse();
            s_inc.regler(r);
            s_inc.remettre_a_zero();
            s_inc.suivre_neutre();
            xSemaphoreGive(s_verrou);
        }
        _disp = lv_display_get_default();
        if (_disp != nullptr) {
            lv_display_add_event_cb(_disp, sur_dessin, LV_EVENT_REFR_READY, this);
        }
        // Capteur en mode jeu (la tâche réessaie s'il refuse) puis tâche de lecture.
        geste_capteur_mode_jeu();
        s_tache_finie.store(false);
        s_tache_marche.store(true);
        if (xTaskCreatePinnedToCore(tache_capteur, "brq_capteur", 4096, nullptr, 4, nullptr, tskNO_AFFINITY) != pdPASS) {
            s_tache_marche.store(false);
            s_tache_finie.store(true);
            ESP_LOGW(TAG, "Tâche du capteur non créée : raquette au doigt seulement");
        }
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            static_cast<AppBriques *>(lv_timer_get_user_data(t))->tour();
        }, PERIODE_MS, this);
        afficher();
    }

    // Tout arrêté et rendu : tâche, capteur, minuteur, écran gardé allumé.
    void arreter()
    {
        if (_minuteur != nullptr) {
            lv_timer_delete(_minuteur);
            _minuteur = nullptr;
        }
        if (_disp != nullptr) {
            lv_display_remove_event_cb_with_user_data(_disp, sur_dessin, this);
            _disp = nullptr;
        }
        s_tache_marche.store(false);
        for (int i = 0; i < 50 && !s_tache_finie.load(); ++i) {   // 20 ms au plus d'habitude (une lecture)
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        if (!s_tache_finie.load()) {
            ESP_LOGW(TAG, "Tâche du capteur pas encore finie");
        }
        geste_capteur_fin_jeu();
        veille_suspendre(false);
        _partie.prendre_record_battu();
    }

    // Appui : lance la balle. Glisser : le doigt pousse la raquette (déplacement relatif).
    static void sur_toucher(lv_event_t *e)
    {
        auto *app = static_cast<AppBriques *>(lv_event_get_user_data(e));
        const lv_event_code_t code = lv_event_get_code(e);
        if (app == nullptr || (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED &&
                               code != LV_EVENT_PRESS_LOST)) {
            return;
        }
        lv_point_t p = {0, 0};
        lv_indev_t *indev = lv_indev_active();
        if (indev != nullptr) {
            lv_indev_get_point(indev, &p);
        }
        if (code == LV_EVENT_PRESSED) {
            app->_appui = true;
            app->_lancer_appui = true;
            app->_appui_x = p.x;
            app->_appui_raquette = app->_partie.raquette_x();
            app->_glisse = false;
            return;
        }
        if (!app->_appui) {
            return;
        }
        if (code == LV_EVENT_PRESSING) {
            if (!app->_glisse && std::abs(p.x - app->_appui_x) > GLISSE_PX) {
                app->_glisse = true;
            }
            if (app->_glisse) {
                app->_doigt = true;
                app->_doigt_x = app->_appui_raquette + static_cast<float>(p.x - app->_appui_x);
            }
            return;
        }
        app->_appui = false;     // relâché ou perdu
    }

    static void sur_dessin(lv_event_t *e)
    {
        auto *app = static_cast<AppBriques *>(lv_event_get_user_data(e));
        if (app != nullptr) {
            ++app->_images;
        }
    }

    void mesure_remettre(int64_t maintenant)
    {
        _mesure_debut_us = maintenant;
        _images = 0;
        _tours = 0;
        _tour_total_us = 0;
        _tour_max_us = 0;
    }

    void tour()
    {
        const int64_t t0 = esp_timer_get_time();
        float dt = static_cast<float>(t0 - _dernier_us) / 1e6f;
        _dernier_us = t0;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > DT_MAX_S) dt = DT_MAX_S;

        if (s_record_raz.exchange(false)) {
            _partie.definir_record(0);
        }
        const bool demo = s_demo.load();
        const bool poignet = s_lancer_poignet.exchange(false);
        const bool appui = s_lancer_demande.exchange(false) || _lancer_appui;
        _lancer_appui = false;
        if (poignet || appui) {
            _activite_us = t0;
        }
        if (_doigt && _appui) {
            _activite_us = t0;
        }

        // Lancer (coup de poignet, appui, ou la démonstration quand la balle est posée).
        const br::Etat avant = _partie.etat();
        bool lancer = poignet || appui;
        if (demo) {
            _demo_partie = true;
            lancer = lancer || (avant == br::Etat::PRET) || (avant == br::Etat::FIN && _partie.temps_etat() > 1.5f);
        }
        if (lancer) {
            if (!demo && avant == br::Etat::FIN) {
                _demo_partie = false;     // nouvelle partie jouée à la main
            }
            _partie.lancer();
        }
        const br::Etat etat = _partie.etat();
        if (etat == br::Etat::EN_JEU && avant != br::Etat::EN_JEU) {
            _doigt = _appui && _glisse;   // lancé : l'inclinaison reprend la main (sauf doigt en train de glisser)
        }
        // Neutre de l'inclinaison : figé en jeu (pris au lancer : la façon de tenir le poignet à ce
        // moment-là vaut « milieu »), il suit le poignet sinon (balle posée, raquette au milieu).
        // Verrou pas obtenu : refait au tour suivant, dernière commande gardée.
        float commande = _commande;
        if (s_verrou != nullptr && xSemaphoreTake(s_verrou, pdMS_TO_TICKS(5)) == pdTRUE) {
            if (etat == br::Etat::EN_JEU && s_inc.neutre_suit()) {
                s_inc.figer_neutre();
            } else if (etat != br::Etat::EN_JEU && !s_inc.neutre_suit()) {
                s_inc.suivre_neutre();
            }
            commande = s_inc.commande();
            xSemaphoreGive(s_verrou);
        }
        _commande = commande;

        // Raquette.
        if (demo) {
            _partie.viser_x(br::cible_demo(_partie));
        } else if (_doigt) {
            _partie.viser_x(_doigt_x);
        } else {
            _partie.viser_commande(commande);
        }
        _partie.avancer(dt);
        if (demo) {
            _activite_x = _partie.raquette_x();   // la démonstration ne compte pas comme activité
        } else if (std::fabs(_partie.raquette_x() - _activite_x) > ACTIVITE_PX) {
            _activite_x = _partie.raquette_x();
            _activite_us = t0;
        }
        if (_partie.prendre_record_battu()) {
            if (_demo_partie) {
                _partie.definir_record(lire_u32("brq_record", 0));
            } else {
                ecrire_u32("brq_record", _partie.record());
                ESP_LOGI(TAG, "Nouveau record : %lu", static_cast<unsigned long>(_partie.record()));
            }
        }
        afficher();

        if (!_fermeture && t0 - _activite_us > INACTIF_US) {
            _fermeture = true;
            ESP_LOGI(TAG, "60 s sans jouer : retour au cadran");
            lv_async_call([](void *) { cadran_afficher(); }, nullptr);
        }

        // Mesure de la fluidité (en jeu seulement).
        const int64_t duree = esp_timer_get_time() - t0;
        if (_partie.etat() == br::Etat::EN_JEU) {
            ++_tours;
            _tour_total_us += duree;
            if (duree > _tour_max_us) _tour_max_us = duree;
            if (t0 - _mesure_debut_us >= MESURE_US) {
                const float s = static_cast<float>(t0 - _mesure_debut_us) / 1e6f;
                const float images_s = static_cast<float>(_images) / s;
                s_images_s_x10.store(static_cast<int>(images_s * 10.0f + 0.5f));
                ESP_LOGI(TAG, "Mesure : %.1f images/s, %.1f tours/s, tour du minuteur %lld µs en moyenne, %lld µs au plus "
                         "(niveau %d, vitesse %.0f px/s, %d briques, score %lu)", images_s, static_cast<float>(_tours) / s,
                         static_cast<long long>(_tours > 0 ? _tour_total_us / _tours : 0),
                         static_cast<long long>(_tour_max_us), _partie.niveau(), _partie.vitesse(),
                         _partie.briques_restantes(), static_cast<unsigned long>(_partie.score()));
                mesure_remettre(t0);
            }
        } else {
            mesure_remettre(t0);
        }
    }

    void texte_vies(char *t, size_t taille, int vies)
    {
        std::snprintf(t, taille, vies > 1 ? "Encore %d balles" : "Dernière balle", vies);
    }

    // Objets touchés seulement s'ils ont changé (LVGL ne redessine que leurs anciennes et nouvelles zones).
    void afficher()
    {
        const br::Etat etat = _partie.etat();
        // Briques.
        for (int i = 0; i < br::MAX_BRIQUES; ++i) {
            const br::Brique &b = _partie.brique(i);
            const uint8_t voulu = b.vivante ? static_cast<uint8_t>(b.couleur + 1) : 0;
            if (voulu == _brique_aff[i]) {
                continue;
            }
            if (voulu == 0) {
                lv_obj_add_flag(_briques[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_set_style_bg_color(_briques[i], lv_color_hex(COULEURS[b.couleur]), LV_PART_MAIN);
                if (_brique_aff[i] == 0) {
                    lv_obj_remove_flag(_briques[i], LV_OBJ_FLAG_HIDDEN);
                }
            }
            _brique_aff[i] = voulu;
        }
        // Raquette.
        const int32_t rx = static_cast<int32_t>(std::lround(_partie.raquette_x() - _params.raquette_l / 2.0f));
        if (rx != _raquette_x) {
            lv_obj_set_x(_raquette, rx);
            _raquette_x = rx;
        }
        // Balle (cachée quand le niveau est fini ou la partie perdue).
        const bool visible = etat == br::Etat::PRET || etat == br::Etat::EN_JEU;
        if (visible != _balle_visible) {
            if (visible) {
                lv_obj_remove_flag(_balle, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(_balle, LV_OBJ_FLAG_HIDDEN);
            }
            _balle_visible = visible;
        }
        if (visible) {
            const int32_t bx = static_cast<int32_t>(std::lround(_partie.balle_x() - _params.balle_r));
            const int32_t by = static_cast<int32_t>(std::lround(_partie.balle_y() - _params.balle_r));
            if (bx != _balle_x || by != _balle_y) {
                lv_obj_set_pos(_balle, bx, by);
                _balle_x = bx;
                _balle_y = by;
            }
        }
        // Bandeau.
        const uint32_t score = _partie.score();
        if (score != _score_aff) {
            lv_label_set_text_fmt(_score, "%lu", static_cast<unsigned long>(score));
            _score_aff = score;
        }
        if (_partie.niveau() != _niveau_aff) {
            lv_label_set_text_fmt(_niveau, "Niveau %d", _partie.niveau());
            _niveau_aff = _partie.niveau();
        }
        if (_partie.vies() != _vies_aff) {
            for (int i = 0; i < VIES_AFFICHEES; ++i) {
                lv_obj_set_style_bg_color(_vies[i], lv_color_hex(i < _partie.vies() ? C_VIE : C_VIE_PERDUE), LV_PART_MAIN);
            }
            _vies_aff = _partie.vies();
        }
        // Messages (changés seulement quand l'état, le niveau ou les vies changent).
        const uint32_t cle = static_cast<uint32_t>(etat) | (static_cast<uint32_t>(_partie.niveau()) << 4) |
                             (static_cast<uint32_t>(_partie.vies()) << 16) | (_partie.record() == 0 ? 0u : 1u << 24);
        if (cle != _messages_cle) {
            _messages_cle = cle;
            char ligne[48];
            if (etat == br::Etat::PRET) {
                const bool balle_perdue = _partie.dernier_contact() == br::Contact::PERDUE;
                if (balle_perdue) {
                    texte_vies(ligne, sizeof(ligne), _partie.vies());
                    lv_label_set_text(_titre, "Balle perdue");
                    lv_label_set_text_fmt(_message, "%s\nCoup de poignet ou touche pour lancer", ligne);
                } else if (_partie.niveau() > 1) {
                    lv_label_set_text_fmt(_titre, "Niveau %d", _partie.niveau());
                    lv_label_set_text(_message, "Coup de poignet ou touche pour lancer");
                } else {
                    lv_label_set_text(_titre, "Prêt");
                    if (_partie.record() > 0) {
                        lv_label_set_text_fmt(_message, "Coup de poignet ou touche pour lancer\nRecord %lu",
                                              static_cast<unsigned long>(_partie.record()));
                    } else {
                        lv_label_set_text(_message, "Coup de poignet ou touche pour lancer");
                    }
                }
            } else if (etat == br::Etat::NIVEAU_FINI) {
                lv_label_set_text_fmt(_titre, "Niveau %d", _partie.niveau() + 1);
                lv_label_set_text(_message, "Toutes les briques sont cassées");
            } else if (etat == br::Etat::FIN) {
                lv_label_set_text(_titre, "Perdu");
                lv_label_set_text_fmt(_message, "Score %lu  -  record %lu\nCoup de poignet ou touche pour rejouer",
                                      static_cast<unsigned long>(score), static_cast<unsigned long>(_partie.record()));
            }
            if (etat == br::Etat::EN_JEU) {
                lv_obj_add_flag(_titre, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(_message, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_remove_flag(_titre, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(_message, LV_OBJ_FLAG_HIDDEN);
            }
        }
        s_etat.store(static_cast<uint8_t>(etat));
        s_score.store(score);
        s_record.store(_partie.record());
        s_niveau.store(_partie.niveau());
        s_vies.store(_partie.vies());
        s_restantes.store(_partie.briques_restantes());
        s_raquette_x.store(static_cast<int>(std::lround(_partie.raquette_x())));
        s_doigt.store(_doigt);
    }

    br::Params _params;
    br::Partie _partie;
    bool _ouvert = false;
    bool _fermeture = false;
    bool _demo_partie = false;      // la partie en cours a été jouée (au moins en partie) par la démonstration
    // Doigt.
    bool _appui = false;            // doigt posé
    bool _glisse = false;           // il a glissé de plus de GLISSE_PX
    bool _lancer_appui = false;     // appui pas encore donné à la partie
    bool _doigt = false;            // la raquette suit le doigt (jusqu'au prochain lancer)
    int32_t _appui_x = 0;
    float _appui_raquette = 0.0f;
    float _doigt_x = 0.0f;
    float _commande = 0.0f;
    lv_timer_t *_minuteur = nullptr;
    lv_display_t *_disp = nullptr;
    lv_obj_t *_racine = nullptr;
    lv_obj_t *_briques[br::MAX_BRIQUES] = {};
    lv_obj_t *_vies[VIES_AFFICHEES] = {};
    lv_obj_t *_balle = nullptr;
    lv_obj_t *_raquette = nullptr;
    lv_obj_t *_score = nullptr;
    lv_obj_t *_niveau = nullptr;
    lv_obj_t *_titre = nullptr;
    lv_obj_t *_message = nullptr;
    // Ce qui est affiché (pour ne toucher LVGL que si ça change).
    uint8_t _brique_aff[br::MAX_BRIQUES] = {};
    int32_t _balle_x = INT32_MIN;
    int32_t _balle_y = INT32_MIN;
    bool _balle_visible = true;
    int32_t _raquette_x = INT32_MIN;
    uint32_t _score_aff = UINT32_MAX;
    int _niveau_aff = -1;
    int _vies_aff = -1;
    uint32_t _messages_cle = UINT32_MAX;
    int64_t _dernier_us = 0;
    int64_t _activite_us = 0;
    float _activite_x = 0.0f;
    // Mesure de la fluidité.
    int64_t _mesure_debut_us = 0;
    uint32_t _images = 0;
    uint32_t _tours = 0;
    int64_t _tour_total_us = 0;
    int64_t _tour_max_us = 0;
};

AppBriques *s_app = nullptr;

void lancer_appli()
{
    if (s_app == nullptr || s_app->getSystemContext() == nullptr) {
        return;
    }
    esp_brookesia::systems::base::Context::AppEventData d = {};
    d.id = s_app->getId();
    d.type = esp_brookesia::systems::base::Context::AppEventType::START;
    d.data = nullptr;
    s_app->getSystemContext()->sendAppEvent(&d);
}

void texte_reel(char *t, size_t taille, float v)
{
    std::snprintf(t, taille, "%.2f", static_cast<double>(v));
}

// « briques trace <n> » : n lignes toutes les 100 ms (jeu ouvert).
void trace(int n)
{
    if (s_app == nullptr || !s_app->en_marche()) {
        printf("ERREUR briques trace : jeu ferme (« ouvrir briques » d'abord)\n");
        return;
    }
    static const char *const ETATS[] = {"pret", "en_jeu", "niveau_fini", "fin"};
    printf("BRIQUES trace : %d lignes, une toutes les 100 ms (angle et neutre en degres, > 0 : 3 h plus bas ; "
           "commande -1..+1 ; raquette = centre en px, %d a %d)\n", n,
           static_cast<int>(MARGE + 38), static_cast<int>(LARGEUR - MARGE - 38));
    const int64_t t0 = esp_timer_get_time();
    TickType_t reveil = xTaskGetTickCount();
    for (int i = 0; i < n; ++i) {
        vTaskDelayUntil(&reveil, pdMS_TO_TICKS(100));
        if (s_app == nullptr || !s_app->en_marche()) {
            printf("BRIQUES trace arretee : jeu ferme\n");
            return;
        }
        float angle = 0.0f, neutre = 0.0f, commande = 0.0f, brut = 0.0f;
        bool suit = true, pret = false;
        if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(50)) == pdTRUE) {
            angle = s_inc.angle();
            brut = s_inc.angle_brut();
            neutre = s_inc.neutre();
            commande = s_inc.commande();
            suit = s_inc.neutre_suit();
            pret = s_inc.pret();
            xSemaphoreGive(s_verrou);
        }
        const uint8_t e = s_etat.load();
        printf("BRIQUES t=%lu angle=%.2f brut=%.2f neutre=%.2f%s commande=%+.3f raquette=%d etat=%s%s%s\n",
               static_cast<unsigned long>((esp_timer_get_time() - t0) / 1000), static_cast<double>(angle),
               static_cast<double>(brut), static_cast<double>(neutre), suit ? " (suit)" : "", static_cast<double>(commande),
               s_raquette_x.load(), e < 4 ? ETATS[e] : "?", s_doigt.load() ? " doigt" : "", pret ? "" : " (pas de mesure)");
    }
    printf("BRIQUES trace fin\n");
}

} // namespace

esp_brookesia::systems::phone::App *appli_briques()
{
    if (s_verrou == nullptr) {
        s_verrou = xSemaphoreCreateMutex();
    }
    if (s_app == nullptr) {
        s_app = new AppBriques();
    }
    return s_app;
}

bool briques_ouvert()
{
    return s_app != nullptr && s_app->ouvert();
}

bool briques_fermer_si_ouvert()
{
    if (s_app != nullptr && s_app->ouvert()) {
        s_app->fermer();
        return true;
    }
    return false;
}

void briques_lancer()
{
    lancer_appli();
}

void briques_commande(const char *arg)
{
    const auto debut = [&](const char *c) { return std::strncmp(arg, c, std::strlen(c)) == 0; };
    const bool en_marche = s_app != nullptr && s_app->en_marche();
    if (arg == nullptr || arg[0] == '\0' || std::strcmp(arg, "etat") == 0) {
        static const char *const ETATS[] = {"pret", "en_jeu", "niveau_fini", "fin"};
        const bool ouvert = briques_ouvert();
        const uint8_t e = s_etat.load();
        const int ims = s_images_s_x10.load();
        char images[16];
        if (ims < 0) {
            std::snprintf(images, sizeof(images), "-");
        } else {
            std::snprintf(images, sizeof(images), "%d.%d", ims / 10, ims % 10);
        }
        char angle[16] = "-", neutre[16] = "-", commande[16] = "-";
        bool suit = true;
        if (ouvert && s_verrou != nullptr && xSemaphoreTake(s_verrou, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (s_inc.pret()) {
                texte_reel(angle, sizeof(angle), s_inc.angle());
                texte_reel(neutre, sizeof(neutre), s_inc.neutre());
                texte_reel(commande, sizeof(commande), s_inc.commande());
            }
            suit = s_inc.neutre_suit();
            xSemaphoreGive(s_verrou);
        }
        printf("BRIQUES ouvert=%s%s etat=%s score=%lu record=%lu niveau=%d vies=%d briques=%d angle=%s neutre=%s%s "
               "commande=%s course=%d inverse=%d doigt=%s demo=%s images_s=%s capteur=%s mesures=%lu ratees=%lu "
               "coups=%lu seuil_coup=%d\n",
               ouvert ? "oui" : "non", (ouvert && !en_marche) ? " (pause)" : "", ouvert ? (e < 4 ? ETATS[e] : "?") : "-",
               static_cast<unsigned long>(s_score.load()),
               static_cast<unsigned long>(ouvert ? s_record.load() : lire_u32("brq_record", 0)),
               s_niveau.load(), s_vies.load(), s_restantes.load(), angle, neutre, (ouvert && suit) ? " (suit)" : "",
               commande, course(), inverse() ? 1 : 0, s_doigt.load() ? "oui" : "non", s_demo.load() ? "oui" : "non",
               images, geste_capteur_en_jeu() ? "jeu" : (geste_capteur_actif() ? "reveil" : "arret"),
               static_cast<unsigned long>(s_lectures.load()), static_cast<unsigned long>(s_ratees.load()),
               static_cast<unsigned long>(s_coups.load()), seuil_coup());
        return;
    }
    if (std::strcmp(arg, "demo 1") == 0 || std::strcmp(arg, "demo 0") == 0) {
        if (!en_marche) {
            printf("ERREUR briques demo : jeu ferme (« ouvrir briques » d'abord)\n");
            return;
        }
        s_demo.store(arg[5] == '1');
        printf("OK briques demo %c (la raquette suit la balle toute seule ; record jamais change ; s'arrete avec le jeu, "
               "60 s apres le dernier geste a la main)\n", arg[5]);
        return;
    }
    if (debut("course ")) {
        const int v = std::atoi(arg + 7);
        if (v < static_cast<int>(inc::COURSE_MIN_DEG) || v > static_cast<int>(inc::COURSE_MAX_DEG)) {
            printf("ERREUR briques course <degres> (%d a %d)\n", static_cast<int>(inc::COURSE_MIN_DEG),
                   static_cast<int>(inc::COURSE_MAX_DEG));
            return;
        }
        s_course.store(v);
        ecrire_u32("brq_course", static_cast<uint32_t>(v));
        printf("OK briques course %d degres (garde)\n", v);
        return;
    }
    if (std::strcmp(arg, "inverse 1") == 0 || std::strcmp(arg, "inverse 0") == 0) {
        const int v = arg[8] == '1' ? 1 : 0;
        s_inverse.store(v);
        ecrire_u32("brq_inverse", static_cast<uint32_t>(v));
        printf("OK briques inverse %d (garde)\n", v);
        return;
    }
    if (std::strcmp(arg, "lancer") == 0) {
        if (!en_marche) {
            printf("ERREUR briques lancer : jeu ferme (« ouvrir briques » d'abord)\n");
            return;
        }
        s_lancer_demande.store(true);
        printf("OK briques lancer\n");
        return;
    }
    if (std::strcmp(arg, "record 0") == 0) {
        ecrire_u32("brq_record", 0);
        s_record_raz.store(true);
        printf("OK briques record 0\n");
        return;
    }
    if (debut("trace")) {
        const int n = std::atoi(arg + 5);
        if (n < 1 || n > 600) {
            printf("ERREUR briques trace <n> (1 a 600 lignes, une toutes les 100 ms)\n");
            return;
        }
        trace(n);
        return;
    }
    printf("ERREUR briques [etat]|demo 1|0|course <degres>|inverse 1|0|lancer|record 0|trace <n>\n");
}

} // namespace montre
