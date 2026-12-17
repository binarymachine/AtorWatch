/*
 * Application « Un petit bond » (NOM_APPLI) : course à obstacles jouée avec le
 * capteur de mouvement. Un coup de poignet vers le haut fait sauter le personnage (un appui sur
 * l'écran aussi, en secours) ; les obstacles viennent de la droite, la course accélère, le score est
 * la distance parcourue. Règles : jeu_course.cpp (essayées sur le Mac, tests/test_jeu_course.sh).
 *
 *  - écran : fond noir (AMOLED), score en haut, sol fixe à SOL_Y avec de petites marques qui
 *    défilent, personnage et obstacles en images déplacées (seuls de petits objets bougent : la
 *    montre ne redessine que leurs zones, un dessin de tout l'écran prend ≈ 155 ms) ; sous le sol, le
 *    record et une aide courte ; aucune ombre, aucun dégradé, aucun calque plein écran ;
 *  - décor (l'astronaute sur la Lune) : sol et marques
 *    gris-bleu, 26 petites étoiles et la Terre (image 46 × 46) en haut à droite, tous FIXES,
 *    créés une seule fois à l'ouverture. Les étoiles placées derrière « Prêt » / « Perdu » et leur message
 *    sont cachées tant que ces textes sont affichés (changement d'état seulement : quelques zones de 3 ou
 *    5 px) ; la Terre est au-dessus de ces textes, jamais dessous ;
 *  - une petite tâche lit l'accéléromètre toutes les 10 ms (capteur en mode jeu : ±4 g, 128 Hz,
 *    montre_geste.cpp) et lève un drapeau à chaque coup de poignet ; le minuteur LVGL (30 ms) fait
 *    avancer la partie avec le temps réel écoulé et déplace les objets (LVGL n'est touché que là) ;
 *  - écran gardé allumé tant que le jeu est ouvert ; 60 s sans saut ni appui : retour au cadran ;
 *  - aucun son, aucun vibreur ;
 *  - record gardé en NVS (« montre » / « jeu_record », écrit seulement quand il est battu) ; seuil du
 *    coup de poignet en NVS (« jeu_seuil », mg, 150 à 3000, 300 par défaut : jeu::SEUIL_DEFAUT_MG) ;
 *  - toutes les 5 s en jeu, une ligne au journal : images par seconde, temps moyen et maximal d'un
 *    tour du minuteur.
 * Les images (components/montre/images/src/jeu-*.png, reconverties par tools/jeu_images.sh) peuvent
 * changer de taille : largeur et hauteur sont lues dans leur en-tête.
 *
 * Outil USB (commande « jeu ») :
 *   jeu                 état : ouvert ou non, état de la partie, score, record, seuil, sauts détectés,
 *                       pic maximal (mg au-dessus de 1 g), images par seconde
 *   jeu seuil <mg>      seuil du coup de poignet (150 à 3000), gardé en NVS
 *   jeu trace <n>       n mesures à 100 Hz (norme, 3 axes de l'écran, écart à 1 g, coup) pour régler
 *                       le seuil ; capteur mis en mode jeu le temps de la mesure si le jeu est fermé
 *   jeu sauter          saut simulé (jeu ouvert)
 *   jeu record 0        record remis à zéro
 * et « ouvrir jeu » (montre_debug.cpp).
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
#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "jeu_course.hpp"
#include "montre_geste.hpp"
#include "nvs.h"

LV_IMAGE_DECLARE(img_app_jeu);
LV_IMAGE_DECLARE(img_jeu_perso_course1);
LV_IMAGE_DECLARE(img_jeu_perso_course2);
LV_IMAGE_DECLARE(img_jeu_perso_saut);
LV_IMAGE_DECLARE(img_jeu_perso_chute);
LV_IMAGE_DECLARE(img_jeu_obstacle_1);
LV_IMAGE_DECLARE(img_jeu_obstacle_2);
LV_IMAGE_DECLARE(img_jeu_obstacle_3);
LV_IMAGE_DECLARE(img_jeu_decor_terre);

namespace montre {

namespace {

constexpr char TAG[] = "jeu";
constexpr char NOM_APPLI[] = "Un petit bond";  // nom affiché sous l'icône : 13 caractères, comme « Casse-briques »

// Écran (410 × 502) : marges de 24 px (coins arrondis).
constexpr int32_t LARGEUR = BSP_LCD_H_RES;
constexpr int32_t MARGE = 24;
constexpr int32_t SOL_Y = 360;                 // ligne du sol : pieds du personnage et bas des obstacles
constexpr int32_t SOL_EPAISSEUR = 3;
constexpr int32_t PERSO_X = 40;                // bord gauche du personnage
constexpr int32_t SCORE_Y = 30;
constexpr int32_t TITRE_Y = 92;                // « Prêt » / « Perdu »
constexpr int32_t MESSAGE_Y = 136;
constexpr int32_t RECORD_Y = SOL_Y + 24;
constexpr int32_t AIDE_Y = SOL_Y + 60;
constexpr float PAS_FOULEE_PX = 28.0f;         // image de course changée tous les 28 px parcourus

// Marques du sol : une rangée de traits de longueurs variées
// sous le sol, une rangée de petits traits plus bas ; toutes défilent à la vitesse de la course.
struct Marque {
    int16_t depart;    // position à la distance 0, depuis la marge gauche (px)
    int16_t l, h, y;
};
constexpr Marque MARQUES[] = {
    {22, 21, 3, SOL_Y + 10}, {94, 15, 3, SOL_Y + 10}, {147, 15, 3, SOL_Y + 10},
    {223, 9, 3, SOL_Y + 10}, {277, 15, 3, SOL_Y + 10}, {328, 9, 3, SOL_Y + 10},
    {58, 11, 2, SOL_Y + 20}, {181, 11, 2, SOL_Y + 20}, {306, 11, 2, SOL_Y + 20},
};
constexpr int NB_MARQUES = sizeof(MARQUES) / sizeof(MARQUES[0]);
constexpr int32_t MARQUE_L_MAX = 21;           // aucune marque ne dépasse la marge droite

// Ciel (fixe) : étoiles (centre, rayon 1 : point de 3 px, rayon 2 : 5 px).
struct Etoile {
    int16_t x, y;
    uint8_t r;
};
constexpr Etoile ETOILES[] = {
    {62, 189, 2}, {152, 224, 1}, {157, 253, 1}, {279, 157, 2}, {293, 142, 1}, {212, 152, 2}, {260, 273, 1},
    {296, 138, 2}, {95, 204, 1}, {30, 162, 2}, {340, 162, 1}, {335, 233, 1}, {129, 184, 1}, {128, 192, 1},
    {233, 129, 1}, {70, 213, 1}, {34, 266, 1}, {205, 231, 2}, {54, 277, 2}, {313, 135, 2}, {187, 232, 1},
    {213, 165, 1}, {28, 190, 1}, {32, 182, 2}, {190, 259, 2}, {199, 118, 1},
};
constexpr int NB_ETOILES = sizeof(ETOILES) / sizeof(ETOILES[0]);
// Bande des textes « Prêt » / « Perdu » et de leur message (3 lignes au plus) : étoiles cachées tant qu'ils
// sont affichés.
constexpr int32_t TEXTES_HAUT = TITRE_Y - 4;
constexpr int32_t TEXTES_BAS = MESSAGE_Y + 3 * 28 + 4;
// La Terre : en haut à droite, sous le score et au-dessus des textes (jamais derrière eux).
constexpr int32_t TERRE_X = 322;
constexpr int32_t TERRE_Y = 84;

// Couleurs : nuit, sol lunaire gris-bleu.
constexpr uint32_t C_SOL = 0x969EAA;
constexpr uint32_t C_MARQUE = 0x606773;
constexpr uint32_t C_ETOILE = 0xC8D2E6;        // petites étoiles
constexpr uint32_t C_ETOILE_VIVE = 0xFFFFFF;   // grandes étoiles
constexpr uint32_t C_SCORE = 0xEBEEF4;
constexpr uint32_t C_TITRE = 0xEBEEF4;
constexpr uint32_t C_TEXTE = 0xAAB2BE;         // message et record
constexpr uint32_t C_AIDE = 0x6E7682;

constexpr uint32_t PERIODE_MS = 30;            // minuteur LVGL
constexpr uint32_t PERIODE_CAPTEUR_MS = 10;    // lecture de l'accéléromètre
constexpr int64_t INACTIF_US = 60000000;       // 60 s sans saut ni appui : retour au cadran
constexpr int64_t MESURE_US = 5000000;         // ligne de mesure au journal
constexpr float DT_MAX_S = 0.1f;               // LVGL retardé : la partie n'avance pas d'un coup

const lv_image_dsc_t *const OBSTACLES[jeu::NB_TYPES] = {&img_jeu_obstacle_1, &img_jeu_obstacle_2, &img_jeu_obstacle_3};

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

int seuil_valide(int v)
{
    return (v >= jeu::SEUIL_MIN_MG && v <= jeu::SEUIL_MAX_MG) ? v : jeu::SEUIL_DEFAUT_MG;
}

// --- Partagé entre la tâche du capteur, le minuteur LVGL et l'outil USB ---
std::atomic<int> s_seuil{-1};                  // -1 : pas encore lu en NVS
std::atomic<bool> s_saut_poignet{false};       // coup de poignet vu par la tâche du capteur
std::atomic<bool> s_saut_demande{false};       // appui sur l'écran ou « jeu sauter »
std::atomic<bool> s_record_raz{false};         // « jeu record 0 » (le minuteur remet la partie à 0)
std::atomic<bool> s_demo{false};               // « jeu demo 1 » : la montre joue seule (mesure de la fluidité, outil USB)
std::atomic<uint32_t> s_coups{0};              // sauts détectés depuis l'ouverture
std::atomic<int> s_pic_max{0};                 // plus grand écart à 1 g depuis l'ouverture (mg)
std::atomic<uint32_t> s_lectures{0};
std::atomic<uint32_t> s_ratees{0};
std::atomic<bool> s_tache_marche{false};
std::atomic<bool> s_tache_finie{true};
std::atomic<int> s_images_s_x10{-1};           // images par seconde × 10 (dernière mesure)
// Copie de l'état pour l'outil USB (écrite par le minuteur LVGL).
std::atomic<uint8_t> s_etat{0};
std::atomic<uint32_t> s_score{0};
std::atomic<uint32_t> s_record{0};

int seuil()
{
    int s = s_seuil.load();
    if (s < 0) {
        s = seuil_valide(static_cast<int>(lire_u32("jeu_seuil", jeu::SEUIL_DEFAUT_MG)));
        s_seuil.store(s);
    }
    return s;
}

// Tâche du capteur : une mesure toutes les 10 ms, donnée au détecteur du coup de poignet.
void tache_capteur(void *arg)
{
    (void)arg;
    jeu::DetecteurCoup det;
    det.regler(seuil());
    const geste::Axes axes = geste_axes();
    TickType_t reveil = xTaskGetTickCount();
    int64_t dernier_essai_us = 0;
    while (s_tache_marche.load()) {
        if (!veille_ecran_allume()) {
            // Écran éteint (application gardée « au poignet ») : capteur rendu, la veille s'en sert
            // pour le réveil si c'est le réglage. Repris au rallumage.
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
        if (det.seuil_mg() != s_seuil.load()) {
            det.regler(s_seuil.load());
        }
        int32_t c[3] = {0, 0, 0}, e[3] = {0, 0, 0};
        if (!geste_capteur_lire_jeu(c)) {
            s_ratees.fetch_add(1);
            continue;
        }
        s_lectures.fetch_add(1);
        geste::vers_ecran(axes, c, e);
        if (det.mesure(static_cast<uint32_t>(esp_timer_get_time() / 1000), e[0], e[1], e[2])) {
            s_saut_poignet.store(true);
            s_coups.fetch_add(1);
        }
        if (det.pic_max_mg() > s_pic_max.load()) {
            s_pic_max.store(det.pic_max_mg());
        }
    }
    s_tache_finie.store(true);
    vTaskDelete(nullptr);
}

lv_obj_t *rectangle(lv_obj_t *parent, int32_t x, int32_t y, int32_t l, int32_t h, uint32_t couleur, int32_t rayon = 0)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, l, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_bg_color(o, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    if (rayon != 0) {
        lv_obj_set_style_radius(o, rayon, LV_PART_MAIN);
    }
    lv_obj_remove_flag(o, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return o;
}

lv_obj_t *texte(lv_obj_t *parent, const lv_font_t *police, uint32_t couleur, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_width(l, LARGEUR - 2 * MARGE);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(l, police, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(l, MARGE, y);
    return l;
}

lv_obj_t *image(lv_obj_t *parent, const lv_image_dsc_t *src)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_image_set_src(i, src);
    lv_obj_remove_flag(i, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return i;
}

class AppJeu : public esp_brookesia::systems::phone::App {
public:
    AppJeu() : App(NOM_APPLI, &img_app_jeu, true, false, false) {}

    bool run() override
    {
        jeu::Params p;
        p.perso = {static_cast<float>(img_jeu_perso_course1.header.w), static_cast<float>(img_jeu_perso_course1.header.h)};
        for (int t = 0; t < jeu::NB_TYPES; ++t) {
            p.obstacles[t] = {static_cast<float>(OBSTACLES[t]->header.w), static_cast<float>(OBSTACLES[t]->header.h)};
        }
        p.largeur_ecran = static_cast<float>(LARGEUR);
        p.perso_x = static_cast<float>(PERSO_X);
        _params = p;
        _partie.initialiser(_params, esp_random());
        _partie.definir_record(lire_u32("jeu_record", 0));
        s_coups.store(0);
        s_pic_max.store(0);
        s_lectures.store(0);
        s_ratees.store(0);
        s_images_s_x10.store(-1);
        construire();
        _ouvert = true;
        demarrer();
        ESP_LOGI(TAG, "Jeu ouvert (record %lu, seuil %d mg ; personnage %dx%d, obstacles %dx%d %dx%d %dx%d)",
                 static_cast<unsigned long>(_partie.record()), seuil(), static_cast<int>(p.perso.l),
                 static_cast<int>(p.perso.h), static_cast<int>(p.obstacles[0].l), static_cast<int>(p.obstacles[0].h),
                 static_cast<int>(p.obstacles[1].l), static_cast<int>(p.obstacles[1].h),
                 static_cast<int>(p.obstacles[2].l), static_cast<int>(p.obstacles[2].h));
        return true;
    }

    bool back() override
    {
        return notifyCoreClosed();
    }

    bool pause() override
    {
        arreter();
        ESP_LOGI(TAG, "Jeu en pause");
        return true;
    }

    bool resume() override
    {
        // La partie reprend « prête » (le joueur ne l'est sans doute plus).
        _partie.initialiser(_params, esp_random());
        _partie.definir_record(lire_u32("jeu_record", 0));
        demarrer();
        ESP_LOGI(TAG, "Jeu repris");
        return true;
    }

    bool close() override
    {
        arreter();
        _ouvert = false;
        _racine = nullptr;    // l'écran par défaut est nettoyé par Brookesia
        _perso = nullptr;
        for (lv_obj_t *&o : _obstacles) o = nullptr;
        for (lv_obj_t *&m : _marques) m = nullptr;
        for (lv_obj_t *&e : _etoiles) e = nullptr;
        _score = _titre = _message = _record = _aide = nullptr;
        ESP_LOGI(TAG, "Jeu fermé (%lu sauts détectés, pic %d mg, %lu mesures, %lu ratées)",
                 static_cast<unsigned long>(s_coups.load()), s_pic_max.load(),
                 static_cast<unsigned long>(s_lectures.load()), static_cast<unsigned long>(s_ratees.load()));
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
        lv_obj_add_event_cb(_racine, sur_appui, LV_EVENT_PRESSED, this);

        // Décor fixe (créé une fois) : étoiles, Terre, sol. Rien n'y bouge.
        for (int k = 0; k < NB_ETOILES; ++k) {
            const Etoile &s = ETOILES[k];
            const int32_t d = 2 * s.r + 1;
            _etoiles[k] = rectangle(_racine, s.x - s.r, s.y - s.r, d, d, s.r > 1 ? C_ETOILE_VIVE : C_ETOILE,
                                    s.r > 1 ? LV_RADIUS_CIRCLE : 1);
        }
        lv_obj_set_pos(image(_racine, &img_jeu_decor_terre), TERRE_X, TERRE_Y);
        rectangle(_racine, MARGE, SOL_Y, LARGEUR - 2 * MARGE, SOL_EPAISSEUR, C_SOL);
        for (int k = 0; k < NB_MARQUES; ++k) {
            _marques[k] = rectangle(_racine, MARGE + MARQUES[k].depart, MARQUES[k].y, MARQUES[k].l, MARQUES[k].h, C_MARQUE);
        }
        for (lv_obj_t *&o : _obstacles) {
            o = image(_racine, OBSTACLES[0]);
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
        _perso = image(_racine, &img_jeu_perso_course2);
        _score = texte(_racine, &dseg7_40, C_SCORE, SCORE_Y);
        _titre = texte(_racine, &montserrat_fr_28, C_TITRE, TITRE_Y);
        _message = texte(_racine, &montserrat_fr_22, C_TEXTE, MESSAGE_Y);
        _record = texte(_racine, &montserrat_fr_22, C_TEXTE, RECORD_Y);
        _aide = texte(_racine, &montserrat_fr_22, C_AIDE, AIDE_Y);
        lv_label_set_text(_aide, "Coup de poignet pour sauter");
        for (const lv_image_dsc_t *&s : _obstacles_src) s = OBSTACLES[0];
        for (int32_t &x : _obstacles_x) x = INT32_MIN;
        for (int32_t &x : _marques_x) x = INT32_MIN;
        _perso_src = &img_jeu_perso_course2;
        _perso_y = INT32_MIN;
        _score_aff = UINT32_MAX;
        _record_aff = UINT32_MAX;
        _etat_aff = 255;
    }

    void demarrer()
    {
        if (_minuteur != nullptr) {
            return;
        }
        veille_suspendre(true);    // écran allumé tant que le jeu est ouvert
        s_saut_poignet.store(false);
        s_saut_demande.store(false);
        s_record_raz.store(false);
        s_demo.store(false);
        _demo_partie = false;
        _dernier_us = esp_timer_get_time();
        _geste_us = _dernier_us;
        _fermeture = false;
        _etat_aff = 255;
        mesure_remettre(_dernier_us);
        _disp = lv_display_get_default();
        if (_disp != nullptr) {
            lv_display_add_event_cb(_disp, sur_dessin, LV_EVENT_REFR_READY, this);
        }
        // Capteur en mode jeu (la tâche réessaie s'il refuse) puis tâche de lecture.
        geste_capteur_mode_jeu();
        s_tache_finie.store(false);
        s_tache_marche.store(true);
        if (xTaskCreatePinnedToCore(tache_capteur, "jeu_capteur", 4096, nullptr, 4, nullptr, tskNO_AFFINITY) != pdPASS) {
            s_tache_marche.store(false);
            s_tache_finie.store(true);
            ESP_LOGW(TAG, "Tâche du capteur non créée : saut par l'écran seulement");
        }
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            static_cast<AppJeu *>(lv_timer_get_user_data(t))->tour();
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

    static void sur_appui(lv_event_t *e)
    {
        (void)e;
        s_saut_demande.store(true);
    }

    static void sur_dessin(lv_event_t *e)
    {
        auto *app = static_cast<AppJeu *>(lv_event_get_user_data(e));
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
        const bool poignet = s_saut_poignet.exchange(false);
        const bool appui = s_saut_demande.exchange(false);
        if (poignet || appui) {
            _geste_us = t0;
            if (!s_demo.load() && _partie.etat() != jeu::Etat::EN_JEU) {
                _demo_partie = false;     // nouvelle partie jouée à la main
            }
            _partie.sauter();
        }
        if (s_demo.load()) {
            // Démonstration (outil USB) : la montre joue seule, comme le joueur automatique des essais (sommet du
            // saut au-dessus du milieu de l'obstacle). Ne compte pas comme une activité : les 60 s d'inactivité la
            // terminent. Une partie de démonstration ne change jamais le record.
            _demo_partie = true;
            if (_partie.etat() != jeu::Etat::EN_JEU) {
                if (_partie.etat() == jeu::Etat::ATTENTE || _partie.temps_perdu() > 1.0f) {
                    _partie.sauter();
                }
            } else if (!_partie.en_l_air()) {
                const jeu::Params &p = _partie.params();
                const float centre = p.perso_x + p.perso.l / 2.0f;
                for (int i = 0; i < jeu::MAX_OBSTACLES; ++i) {
                    const jeu::Obstacle &o = _partie.obstacle(i);
                    if (!o.actif) {
                        continue;
                    }
                    const float dist = o.x + p.obstacles[o.type].l / 2.0f - centre;
                    if (dist > 0.0f && dist / _partie.vitesse() - _partie.duree_saut() / 2.0f <= 0.0f) {
                        _partie.sauter();
                        break;
                    }
                }
            }
        }
        _partie.avancer(dt);
        if (_partie.prendre_record_battu()) {
            if (_demo_partie) {
                _partie.definir_record(lire_u32("jeu_record", 0));
            } else {
                ecrire_u32("jeu_record", _partie.record());
                ESP_LOGI(TAG, "Nouveau record : %lu", static_cast<unsigned long>(_partie.record()));
            }
        }
        afficher();

        if (!_fermeture && t0 - _geste_us > INACTIF_US) {
            _fermeture = true;
            ESP_LOGI(TAG, "60 s sans saut ni appui : retour au cadran");
            lv_async_call([](void *) { cadran_afficher(); }, nullptr);
        }

        // Mesure de la fluidité (en jeu seulement).
        const int64_t duree = esp_timer_get_time() - t0;
        if (_partie.etat() == jeu::Etat::EN_JEU) {
            ++_tours;
            _tour_total_us += duree;
            if (duree > _tour_max_us) _tour_max_us = duree;
            if (t0 - _mesure_debut_us >= MESURE_US) {
                const float s = static_cast<float>(t0 - _mesure_debut_us) / 1e6f;
                const float images_s = static_cast<float>(_images) / s;
                s_images_s_x10.store(static_cast<int>(images_s * 10.0f + 0.5f));
                ESP_LOGI(TAG, "Mesure : %.1f images/s, %.1f tours/s, tour du minuteur %lld µs en moyenne, %lld µs au plus "
                         "(vitesse %.0f px/s, score %lu)", images_s, static_cast<float>(_tours) / s,
                         static_cast<long long>(_tours > 0 ? _tour_total_us / _tours : 0),
                         static_cast<long long>(_tour_max_us), _partie.vitesse(),
                         static_cast<unsigned long>(_partie.score()));
                mesure_remettre(t0);
            }
        } else {
            mesure_remettre(t0);
        }
    }

    // Objets déplacés seulement s'ils ont bougé (LVGL ne redessine que leurs anciennes et nouvelles zones).
    void afficher()
    {
        const jeu::Etat etat = _partie.etat();
        // Personnage.
        const lv_image_dsc_t *src = &img_jeu_perso_course2;
        if (etat == jeu::Etat::PERDU) {
            src = &img_jeu_perso_chute;
        } else if (_partie.en_l_air()) {
            src = _partie.vitesse_verticale() > 0.0f ? &img_jeu_perso_saut : &img_jeu_perso_chute;
        } else if (etat == jeu::Etat::EN_JEU) {
            src = (static_cast<int32_t>(_partie.distance() / PAS_FOULEE_PX) & 1) ? &img_jeu_perso_course2 : &img_jeu_perso_course1;
        }
        if (src != _perso_src) {
            lv_image_set_src(_perso, src);
            _perso_src = src;
            _perso_y = INT32_MIN;
        }
        const int32_t py = SOL_Y - static_cast<int32_t>(src->header.h) - static_cast<int32_t>(std::lround(_partie.hauteur()));
        if (py != _perso_y) {
            lv_obj_set_pos(_perso, PERSO_X, py);
            _perso_y = py;
        }
        // Obstacles.
        for (int i = 0; i < jeu::MAX_OBSTACLES; ++i) {
            const jeu::Obstacle &o = _partie.obstacle(i);
            lv_obj_t *img = _obstacles[i];
            if (!o.actif) {
                if (_obstacles_x[i] != INT32_MIN) {
                    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
                    _obstacles_x[i] = INT32_MIN;
                }
                continue;
            }
            const lv_image_dsc_t *os = OBSTACLES[o.type];
            if (os != _obstacles_src[i]) {
                lv_image_set_src(img, os);
                _obstacles_src[i] = os;
                _obstacles_x[i] = INT32_MIN;
            }
            const int32_t x = static_cast<int32_t>(std::lround(o.x));
            if (x != _obstacles_x[i]) {
                if (_obstacles_x[i] == INT32_MIN) {
                    lv_obj_remove_flag(img, LV_OBJ_FLAG_HIDDEN);
                }
                lv_obj_set_pos(img, x, SOL_Y - static_cast<int32_t>(os->header.h));
                _obstacles_x[i] = x;
            }
        }
        // Marques du sol (elles défilent avec la distance, entre les marges).
        const float course = static_cast<float>(LARGEUR - 2 * MARGE - MARQUE_L_MAX);
        for (int k = 0; k < NB_MARQUES; ++k) {
            float x = std::fmod(static_cast<float>(MARQUES[k].depart) - _partie.distance(), course);
            if (x < 0.0f) x += course;
            const int32_t xi = MARGE + static_cast<int32_t>(x);
            if (xi != _marques_x[k]) {
                lv_obj_set_x(_marques[k], xi);
                _marques_x[k] = xi;
            }
        }
        // Score et record.
        const uint32_t score = _partie.score();
        if (score != _score_aff) {
            lv_label_set_text_fmt(_score, "%lu", static_cast<unsigned long>(score));
            _score_aff = score;
        }
        if (_partie.record() != _record_aff) {
            lv_label_set_text_fmt(_record, "Record %lu", static_cast<unsigned long>(_partie.record()));
            _record_aff = _partie.record();
        }
        // Textes de l'état (changés seulement au changement d'état).
        if (static_cast<uint8_t>(etat) != _etat_aff) {
            _etat_aff = static_cast<uint8_t>(etat);
            if (etat == jeu::Etat::ATTENTE) {
                lv_label_set_text(_titre, "Prêt");
                lv_label_set_text(_message, "Coup de poignet ou touche pour commencer");
            } else if (etat == jeu::Etat::PERDU) {
                lv_label_set_text(_titre, "Perdu");
                lv_label_set_text_fmt(_message, "Score %lu  -  record %lu\nCoup de poignet ou touche pour rejouer",
                                      static_cast<unsigned long>(score), static_cast<unsigned long>(_partie.record()));
            }
            if (etat == jeu::Etat::EN_JEU) {
                lv_obj_add_flag(_titre, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(_message, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_remove_flag(_titre, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(_message, LV_OBJ_FLAG_HIDDEN);
            }
            // Étoiles de la bande des textes : visibles en jeu seulement (chacune ne redessine que sa zone).
            for (int k = 0; k < NB_ETOILES; ++k) {
                const Etoile &s = ETOILES[k];
                if (s.y + s.r >= TEXTES_HAUT && s.y - s.r <= TEXTES_BAS) {
                    lv_obj_set_flag(_etoiles[k], LV_OBJ_FLAG_HIDDEN, etat != jeu::Etat::EN_JEU);
                }
            }
        }
        s_etat.store(static_cast<uint8_t>(etat));
        s_score.store(score);
        s_record.store(_partie.record());
    }

    jeu::Params _params;
    jeu::Partie _partie;
    bool _ouvert = false;
    bool _fermeture = false;
    bool _demo_partie = false;      // la partie en cours a été jouée (au moins en partie) par la démonstration
    lv_timer_t *_minuteur = nullptr;
    lv_display_t *_disp = nullptr;
    lv_obj_t *_racine = nullptr;
    lv_obj_t *_perso = nullptr;
    lv_obj_t *_obstacles[jeu::MAX_OBSTACLES] = {};
    lv_obj_t *_marques[NB_MARQUES] = {};
    lv_obj_t *_etoiles[NB_ETOILES] = {};
    lv_obj_t *_score = nullptr;
    lv_obj_t *_titre = nullptr;
    lv_obj_t *_message = nullptr;
    lv_obj_t *_record = nullptr;
    lv_obj_t *_aide = nullptr;
    // Ce qui est affiché (pour ne toucher LVGL que si ça change).
    const lv_image_dsc_t *_perso_src = nullptr;
    int32_t _perso_y = INT32_MIN;
    const lv_image_dsc_t *_obstacles_src[jeu::MAX_OBSTACLES] = {};
    int32_t _obstacles_x[jeu::MAX_OBSTACLES] = {};
    int32_t _marques_x[NB_MARQUES] = {};
    uint32_t _score_aff = UINT32_MAX;
    uint32_t _record_aff = UINT32_MAX;
    uint8_t _etat_aff = 255;
    int64_t _dernier_us = 0;
    int64_t _geste_us = 0;
    // Mesure de la fluidité.
    int64_t _mesure_debut_us = 0;
    uint32_t _images = 0;
    uint32_t _tours = 0;
    int64_t _tour_total_us = 0;
    int64_t _tour_max_us = 0;
};

AppJeu *s_app = nullptr;

void lancer()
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

// « jeu trace <n> » : n mesures à 100 Hz, détecteur au seuil réglé (le jeu n'en voit rien).
void trace(int n)
{
    if (!veille_ecran_allume()) {
        printf("ERREUR jeu trace : ecran eteint (commande « allumer » d'abord)\n");
        return;
    }
    const bool mis_ici = !geste_capteur_en_jeu();
    if (mis_ici && !geste_capteur_mode_jeu()) {
        printf("ERREUR jeu trace : capteur muet ou occupe\n");
        return;
    }
    jeu::DetecteurCoup det;
    det.regler(seuil());
    const geste::Axes axes = geste_axes();
    const int64_t t0 = esp_timer_get_time();
    TickType_t reveil = xTaskGetTickCount();
    int lues = 0;
    printf("JEU trace : %d mesures, seuil %d mg (t ms, norme et axes de l'ecran en mg, ecart a 1 g, coup)\n", n, det.seuil_mg());
    for (int i = 0; i < n; ++i) {
        vTaskDelayUntil(&reveil, pdMS_TO_TICKS(PERIODE_CAPTEUR_MS));
        int32_t c[3] = {0, 0, 0}, e[3] = {0, 0, 0};
        if (!geste_capteur_lire_jeu(c)) {
            printf("JEU trace illisible (capteur repris par la veille ?)\n");
            break;
        }
        ++lues;
        geste::vers_ecran(axes, c, e);
        const uint32_t t = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
        const bool coup = det.mesure(t, e[0], e[1], e[2]);
        const float fx = static_cast<float>(e[0]), fy = static_cast<float>(e[1]), fz = static_cast<float>(e[2]);
        printf("JEU t=%lu n=%ld x=%ld y=%ld z=%ld ecart=%d%s\n", static_cast<unsigned long>(t),
               static_cast<long>(std::lround(std::sqrt(fx * fx + fy * fy + fz * fz))), static_cast<long>(e[0]),
               static_cast<long>(e[1]), static_cast<long>(e[2]), det.ecart_mg(), coup ? " COUP" : "");
    }
    // Jeu fermé (ou en pause) : capteur rendu. Jeu en marche : sa tâche continue de s'en servir.
    if (mis_ici && (s_app == nullptr || !s_app->en_marche())) {
        geste_capteur_fin_jeu();
    }
    printf("JEU trace fin : %d mesures, %lu coup(s), pic %d mg au-dessus de 1 g (seuil %d)\n", lues,
           static_cast<unsigned long>(det.coups()), det.pic_max_mg(), det.seuil_mg());
}

} // namespace

esp_brookesia::systems::phone::App *appli_jeu()
{
    if (s_app == nullptr) {
        s_app = new AppJeu();
    }
    return s_app;
}

bool jeu_ouvert()
{
    return s_app != nullptr && s_app->ouvert();
}

bool jeu_fermer_si_ouvert()
{
    if (s_app != nullptr && s_app->ouvert()) {
        s_app->fermer();
        return true;
    }
    return false;
}

void jeu_lancer()
{
    lancer();
}

void jeu_commande(const char *arg)
{
    const auto debut = [&](const char *c) { return std::strncmp(arg, c, std::strlen(c)) == 0; };
    if (arg == nullptr || arg[0] == '\0' || std::strcmp(arg, "etat") == 0) {
        static const char *const ETATS[] = {"attente", "en_jeu", "perdu"};
        const bool ouvert = jeu_ouvert();
        const uint8_t e = s_etat.load();
        const int ims = s_images_s_x10.load();
        char images[16];
        if (ims < 0) {
            std::snprintf(images, sizeof(images), "-");
        } else {
            std::snprintf(images, sizeof(images), "%d.%d", ims / 10, ims % 10);
        }
        printf("JEU ouvert=%s%s etat=%s score=%lu record=%lu seuil=%d sauts_detectes=%lu pic_max=%d mg images_s=%s "
               "capteur=%s mesures=%lu ratees=%lu\n", ouvert ? "oui" : "non",
               (ouvert && !s_app->en_marche()) ? " (pause)" : "", ouvert ? (e < 3 ? ETATS[e] : "?") : "-",
               static_cast<unsigned long>(s_score.load()),
               static_cast<unsigned long>(ouvert ? s_record.load() : lire_u32("jeu_record", 0)), seuil(),
               static_cast<unsigned long>(s_coups.load()), s_pic_max.load(), images,
               geste_capteur_en_jeu() ? "jeu" : (geste_capteur_actif() ? "reveil" : "arret"),
               static_cast<unsigned long>(s_lectures.load()), static_cast<unsigned long>(s_ratees.load()));
        return;
    }
    if (debut("seuil ")) {
        const int v = std::atoi(arg + 6);
        if (v < jeu::SEUIL_MIN_MG || v > jeu::SEUIL_MAX_MG) {
            printf("ERREUR jeu seuil <mg> (%d a %d)\n", jeu::SEUIL_MIN_MG, jeu::SEUIL_MAX_MG);
            return;
        }
        s_seuil.store(v);
        ecrire_u32("jeu_seuil", static_cast<uint32_t>(v));
        printf("OK jeu seuil %d mg (garde)\n", v);
        return;
    }
    if (debut("trace")) {
        const int n = std::atoi(arg + 5);
        if (n < 1 || n > 1000) {
            printf("ERREUR jeu trace <n> (1 a 1000 mesures, une toutes les 10 ms)\n");
            return;
        }
        trace(n);
        return;
    }
    if (std::strcmp(arg, "sauter") == 0) {
        if (s_app == nullptr || !s_app->en_marche()) {
            printf("ERREUR jeu sauter : jeu ferme (« ouvrir jeu » d'abord)\n");
            return;
        }
        s_saut_demande.store(true);
        printf("OK jeu sauter\n");
        return;
    }
    if (std::strcmp(arg, "demo 1") == 0 || std::strcmp(arg, "demo 0") == 0) {
        if (s_app == nullptr || !s_app->en_marche()) {
            printf("ERREUR jeu demo : jeu ferme (« ouvrir jeu » d'abord)\n");
            return;
        }
        s_demo.store(arg[5] == '1');
        printf("OK jeu demo %c (la montre joue seule ; s'arrete avec le jeu, 60 s apres le dernier saut a la main)\n", arg[5]);
        return;
    }
    if (std::strcmp(arg, "record 0") == 0) {
        ecrire_u32("jeu_record", 0);
        s_record_raz.store(true);
        printf("OK jeu record 0\n");
        return;
    }
    printf("ERREUR jeu [etat]|seuil <mg>|trace <n>|sauter|demo 1|0|record 0\n");
}

} // namespace montre
