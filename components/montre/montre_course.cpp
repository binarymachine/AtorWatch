/*
 * Application « Course » (NOM_APPLI) : une Clio II grise, vue de derrière, sur une
 * route de trois voies ; on penche le poignet pour changer de voie et doubler des voitures plus lentes ;
 * la vitesse monte ; le score est la distance parcourue (un point tous les 10 m). Règles :
 * course_auto.cpp ; essais sur le Mac : tests/test_course_auto.sh.
 *
 *  - écran : fond noir (AMOLED), route noire et FIXE (bords = traits gris de 4 px à x = 55 et 355) ;
 *    seuls bougent les marquages (deux lignes de tirets blancs de 4 × 36 px, pas de 84 px, à x = 155
 *    et 255), les bornes rouges des bas-côtés, les voitures (images calculées à l'avance depuis le
 *    modèle 3D de la Clio, aucune 3D en direct) et la Clio du joueur (de côté). Chaque ligne de tirets
 *    et chaque rangée de bornes est UN objet (bande étroite de toute la hauteur) déplacé de 0 à un pas :
 *    LVGL ne redessine que ces bandes, les voitures et les textes qui changent ; jamais tout l'écran
 *    (≈ 155 ms). Au plus 3 voitures du trafic à l'écran ;
 *  - en haut : score en chiffres à segments (DSEG7) à gauche, vitesse « 146 km/h » à droite ;
 *    messages courts au milieu, cachés pendant la partie ;
 *  - la Clio change d'image selon son mouvement de côté (tout droit, tourne à gauche, à droite) ;
 *  - commande : inclinaison gauche-droite du poignet (module commun inclinaison_jeu.cpp) ; neutre qui
 *    suit le poignet tant que la partie n'a pas commencé, figé au départ (la façon de tenir le poignet
 *    à ce moment-là vaut « milieu de la route »). Course (« crs_course », 18° par défaut : écart au
 *    neutre qui envoie la Clio au bord) et sens (« crs_inverse ») gardés en NVS ;
 *  - départ : coup de poignet (détecteur de « Un petit bond », seuil « jeu_seuil » lu seulement) ou appui ;
 *  - secours au doigt : toucher la moitié gauche ou droite de l'écran fait passer la Clio d'une voie
 *    de ce côté ; glisser la déplace avec le doigt ; le doigt garde la main jusqu'à ce que le poignet
 *    bouge nettement (commande changée de plus de 0,25) ou jusqu'à la partie suivante ;
 *  - une petite tâche lit l'accéléromètre toutes les 10 ms (mode jeu du capteur : ±4 g, 128 Hz,
 *    montre_geste.cpp, inchangé) ; le minuteur LVGL (30 ms) fait avancer la partie avec le temps réel
 *    écoulé (100 ms au plus) ;
 *  - écran gardé allumé tant que le jeu est ouvert ; 60 s sans jouer : retour au cadran ; aucun son ;
 *  - record en NVS (« montre » / « crs_record », écrit seulement quand il est battu) ;
 *  - toutes les 5 s en jeu, une ligne « Mesure » au journal : images par seconde, tours du minuteur,
 *    temps moyen et maximal d'un tour, voitures à l'écran (au plus pendant les 5 s), vitesse ;
 *  - démonstration (« course demo 1 ») : pilote automatique ; ne compte pas comme activité, ne change
 *    jamais le record.
 *
 * Outil USB (commande « course ») :
 *   course                     état : ouvert, état de la partie, score, record, vitesse, voitures à
 *                              l'écran, doublées, position de la Clio, angle, neutre, commande, course,
 *                              inversion, démonstration, images par seconde, capteur
 *   course demo 1|0            démonstration (pilote automatique)
 *   course inclinaison <deg>   course de l'inclinaison (6 à 45°), gardée
 *   course inverse 1|0         sens de la commande retourné, gardé
 *   course lancer              comme un appui (départ)
 *   course record 0            record remis à zéro
 *   course trace <n>           n lignes toutes les 100 ms : angle, neutre, commande, position (jeu ouvert)
 * et « ouvrir course » (montre_debug.cpp).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "bsp/esp-bsp.h"
#include "course_auto.hpp"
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

LV_IMAGE_DECLARE(img_app_course);
LV_IMAGE_DECLARE(img_course_clio);
LV_IMAGE_DECLARE(img_course_clio_g);
LV_IMAGE_DECLARE(img_course_clio_d);
LV_IMAGE_DECLARE(img_course_auto_1);
LV_IMAGE_DECLARE(img_course_auto_2);
LV_IMAGE_DECLARE(img_course_auto_3);
LV_IMAGE_DECLARE(img_course_auto_4);

namespace montre {

namespace {

namespace crs = course;
namespace inc = inclinaison;

constexpr char TAG[] = "course";
constexpr char NOM_APPLI[] = "Course";

// Écran (410 × 502).
constexpr int32_t LARGEUR = BSP_LCD_H_RES;
constexpr int32_t HAUTEUR = BSP_LCD_V_RES;
constexpr int32_t BORD_GAUCHE = 55;            // route : 3 voies de 100 px
constexpr int32_t BORD_DROIT = 355;
constexpr int32_t BORD_L = 4;                  // traits gris des bords (centrés sur le bord)
constexpr int32_t TIRET_L = 4;
constexpr int32_t TIRET_H = 36;
constexpr int32_t TIRET_PAS = 84;
constexpr int32_t TIRETS_X[] = {155, 255};     // centres des deux lignes de tirets
constexpr int32_t BORNE_L = 6;
constexpr int32_t BORNE_H = 14;
constexpr int32_t BORNE_PAS = 126;
constexpr int32_t BORNE_GAUCHE_X = 32;         // bas-côtés (bord gauche de la borne)
constexpr int32_t BORNE_DROITE_X = 372;
constexpr int32_t CLIO_IMAGE_Y = 330;          // haut de l'image de la Clio (124 px, caisse de 98 au milieu)
constexpr int32_t SCORE_X = 64;
constexpr int32_t SCORE_Y = 14;
constexpr int32_t VITESSE_X = 226;
constexpr int32_t VITESSE_Y = 26;
constexpr int32_t VITESSE_L = 120;
constexpr int32_t TEXTE_X = BORD_GAUCHE + 8;   // messages : dans la route, bords visibles
constexpr int32_t TEXTE_L = BORD_DROIT - BORD_GAUCHE - 16;
constexpr int32_t TITRE_Y = 100;               // messages : entre le bandeau et la Clio (image à 330)
constexpr int32_t MESSAGE_Y = 146;             // 5 lignes au plus (≈ 27 px chacune)

constexpr uint32_t C_BORD = 0x8E9196;
constexpr uint32_t C_TIRET = 0xE8E8E8;
constexpr uint32_t C_BORNE = 0xC8323C;
constexpr uint32_t C_SCORE = 0xF0F0F0;
constexpr uint32_t C_TEXTE = 0x9A9A9A;
constexpr uint32_t C_TITRE = 0xF0F0F0;

const lv_image_dsc_t *const AUTOS[crs::NB_COULEURS] = {&img_course_auto_1, &img_course_auto_2, &img_course_auto_3,
                                                       &img_course_auto_4};

constexpr uint32_t PERIODE_MS = 30;            // minuteur LVGL
constexpr uint32_t PERIODE_CAPTEUR_MS = 10;    // lecture de l'accéléromètre
constexpr int64_t INACTIF_US = 60000000;       // 60 s sans jouer : retour au cadran
constexpr int64_t MESURE_US = 5000000;         // ligne de mesure au journal
constexpr float DT_MAX_S = 0.1f;               // LVGL retardé : la partie n'avance pas d'un coup
constexpr float ACTIVITE_PX = 8.0f;            // Clio déplacée de plus : le joueur joue
constexpr int32_t GLISSE_PX = 10;              // doigt déplacé de plus : il pousse la Clio
constexpr float REPRISE_POIGNET = 0.25f;       // commande changée de plus : le poignet reprend la main
constexpr float DEMO_RELANCE_S = 1.5f;         // démonstration : nouvelle partie après un accident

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
std::atomic<bool> s_lancer_demande{false};     // « course lancer »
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
std::atomic<int> s_vitesse{0};
std::atomic<int> s_voitures{0};
std::atomic<uint32_t> s_doublees{0};
std::atomic<int> s_clio_x{0};
std::atomic<bool> s_doigt{false};

int course_deg()
{
    int c = s_course.load();
    if (c < 0) {
        c = course_valide(lire_u32("crs_course", static_cast<uint32_t>(inc::COURSE_DEFAUT_DEG)));
        s_course.store(c);
    }
    return c;
}

bool inverse()
{
    int i = s_inverse.load();
    if (i < 0) {
        i = lire_u32("crs_inverse", 0) != 0 ? 1 : 0;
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
    if (s_inc.reglages().course_deg != static_cast<float>(course_deg())) {
        s_inc.definir_course(static_cast<float>(course_deg()));
    }
    if (s_inc.reglages().inverse != inverse()) {
        s_inc.definir_inverse(inverse());
    }
}

// Tâche du capteur : une mesure toutes les 10 ms, donnée à l'inclinaison et au détecteur du coup
// (comme le casse-briques, montre_briques.cpp).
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

lv_obj_t *rectangle(lv_obj_t *parent, int32_t x, int32_t y, int32_t l, int32_t h, uint32_t couleur)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, l, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_bg_color(o, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(o, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return o;
}

// Bande transparente (une ligne de tirets ou une rangée de bornes) : n rectangles tous les « pas » px ;
// c'est la bande entière qui défile (un seul objet déplacé).
lv_obj_t *bande(lv_obj_t *parent, int32_t x, int32_t l, int32_t h, int32_t pas, uint32_t couleur)
{
    const int32_t n = HAUTEUR / pas + 2;
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, l, n * pas);
    lv_obj_set_pos(b, x, -pas);
    lv_obj_remove_flag(b, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    for (int32_t i = 0; i < n; ++i) {
        rectangle(b, 0, i * pas, l, h, couleur);
    }
    return b;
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

lv_obj_t *image(lv_obj_t *parent, const lv_image_dsc_t *src)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_image_set_src(i, src);
    lv_obj_remove_flag(i, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return i;
}

// Distance en texte : « 850 m » ou « 12,4 km ».
void texte_distance(char *t, size_t taille, float m)
{
    if (m < 1000.0f) {
        std::snprintf(t, taille, "%d m", static_cast<int>(m));
    } else {
        const int hm = static_cast<int>(m / 100.0f);
        std::snprintf(t, taille, "%d,%d km", hm / 10, hm % 10);
    }
}

class AppCourse : public esp_brookesia::systems::phone::App {
public:
    AppCourse() : App(NOM_APPLI, &img_app_course, true, false, false) {}

    bool run() override
    {
        crs::Params p;
        p.bord_gauche = static_cast<float>(BORD_GAUCHE);
        p.bord_droit = static_cast<float>(BORD_DROIT);
        p.bas_ecran = static_cast<float>(HAUTEUR);
        // Caisse de la Clio au milieu de son image (la caisse fait voiture_h, 98 px, dans 124 px).
        p.joueur_haut = static_cast<float>(CLIO_IMAGE_Y) + (static_cast<float>(img_course_clio.header.h) - p.voiture_h) / 2.0f;
        // Voiture qui arrive : image entièrement au-dessus de l'écran.
        p.apparition_y = -(static_cast<float>(AUTOS[0]->header.h) + p.voiture_h) / 2.0f - 2.0f;
        _params = p;
        _partie.initialiser(_params, esp_random());
        _partie.definir_record(lire_u32("crs_record", 0));
        s_coups.store(0);
        s_lectures.store(0);
        s_ratees.store(0);
        s_images_s_x10.store(-1);
        construire();
        _ouvert = true;
        demarrer();
        ESP_LOGI(TAG, "Course ouverte (record %lu, inclinaison %d°, sens %s, seuil du coup %d mg)",
                 static_cast<unsigned long>(_partie.record()), course_deg(), inverse() ? "inversé" : "normal", seuil_coup());
        return true;
    }

    bool back() override
    {
        return notifyCoreClosed();
    }

    bool pause() override
    {
        arreter();
        ESP_LOGI(TAG, "Course en pause");
        return true;
    }

    bool resume() override
    {
        // La partie reprend du début (le joueur n'est sans doute plus prêt).
        _partie.initialiser(_params, esp_random());
        _partie.definir_record(lire_u32("crs_record", 0));
        demarrer();
        ESP_LOGI(TAG, "Course reprise");
        return true;
    }

    bool close() override
    {
        arreter();
        _ouvert = false;
        _racine = _clio = _score = _vitesse = _titre = _message = nullptr;
        for (lv_obj_t *&o : _autos) o = nullptr;
        for (lv_obj_t *&o : _tirets) o = nullptr;
        for (lv_obj_t *&o : _bornes) o = nullptr;
        ESP_LOGI(TAG, "Course fermée (%lu coups de poignet, %lu mesures, %lu ratées)",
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
        lv_obj_set_size(_racine, LARGEUR, HAUTEUR);
        lv_obj_set_pos(_racine, 0, 0);
        lv_obj_set_style_bg_color(_racine, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(_racine, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_remove_flag(_racine, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(_racine, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(_racine, sur_toucher, LV_EVENT_ALL, this);

        // Route fixe : deux traits gris ; décor qui défile : tirets et bornes (une bande chacun).
        rectangle(_racine, BORD_GAUCHE - BORD_L / 2, 0, BORD_L, HAUTEUR, C_BORD);
        rectangle(_racine, BORD_DROIT - BORD_L / 2, 0, BORD_L, HAUTEUR, C_BORD);
        for (int i = 0; i < 2; ++i) {
            _tirets[i] = bande(_racine, TIRETS_X[i] - TIRET_L / 2, TIRET_L, TIRET_H, TIRET_PAS, C_TIRET);
        }
        _bornes[0] = bande(_racine, BORNE_GAUCHE_X, BORNE_L, BORNE_H, BORNE_PAS, C_BORNE);
        _bornes[1] = bande(_racine, BORNE_DROITE_X, BORNE_L, BORNE_H, BORNE_PAS, C_BORNE);
        _tirets_y = _bornes_y = INT32_MIN;

        // Voitures (cachées tant qu'elles ne roulent pas), puis la Clio, puis les textes par-dessus.
        for (int i = 0; i < crs::MAX_VOITURES; ++i) {
            _autos[i] = image(_racine, AUTOS[0]);
            lv_obj_add_flag(_autos[i], LV_OBJ_FLAG_HIDDEN);
            _autos_src[i] = AUTOS[0];
            _autos_x[i] = _autos_y[i] = INT32_MIN;
            _autos_visible[i] = false;
        }
        _clio = image(_racine, &img_course_clio);
        _clio_src = &img_course_clio;
        _clio_x = INT32_MIN;
        lv_obj_set_y(_clio, CLIO_IMAGE_Y);

        _score = texte(_racine, &dseg7_40, C_SCORE, SCORE_X, SCORE_Y, 150, LV_TEXT_ALIGN_LEFT);
        _vitesse = texte(_racine, &montserrat_fr_22, C_TEXTE, VITESSE_X, VITESSE_Y, VITESSE_L, LV_TEXT_ALIGN_RIGHT);
        _titre = texte(_racine, &montserrat_fr_28, C_TITRE, TEXTE_X, TITRE_Y, TEXTE_L, LV_TEXT_ALIGN_CENTER);
        _message = texte(_racine, &montserrat_fr_22, C_TEXTE, TEXTE_X, MESSAGE_Y, TEXTE_L, LV_TEXT_ALIGN_CENTER);
        // Fond noir sous les messages : les tirets ne coupent pas les lettres (les bords restent visibles).
        for (lv_obj_t *t : {_titre, _message}) {
            lv_obj_set_style_bg_color(t, lv_color_black(), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(t, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_pad_ver(t, 4, LV_PART_MAIN);
        }
        _score_aff = UINT32_MAX;
        _vitesse_aff = -1;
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
        _activite_x = _partie.joueur_x();
        _fermeture = false;
        _messages_cle = UINT32_MAX;
        mesure_remettre(_dernier_us);
        if (xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            inc::Reglages r;
            r.course_deg = static_cast<float>(course_deg());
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
        if (xTaskCreatePinnedToCore(tache_capteur, "crs_capteur", 4096, nullptr, 4, nullptr, tskNO_AFFINITY) != pdPASS) {
            s_tache_marche.store(false);
            s_tache_finie.store(true);
            ESP_LOGW(TAG, "Tâche du capteur non créée : Clio au doigt seulement");
        }
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            static_cast<AppCourse *>(lv_timer_get_user_data(t))->tour();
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

    // Appui : départ (hors partie) ou une voie de ce côté (en partie). Glisser : le doigt pousse la Clio.
    static void sur_toucher(lv_event_t *e)
    {
        auto *app = static_cast<AppCourse *>(lv_event_get_user_data(e));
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
        crs::Partie &partie = app->_partie;
        if (code == LV_EVENT_PRESSED) {
            app->_appui = true;
            app->_appui_x = p.x;
            app->_appui_clio = partie.joueur_x();
            app->_glisse = false;
            app->_activite_us = esp_timer_get_time();
            if (partie.etat() != crs::Etat::EN_JEU) {
                app->_lancer_appui = true;
                return;
            }
            const int depart = partie.voie_de(app->_doigt ? app->_doigt_x : partie.joueur_x());
            int voie = depart + (p.x < LARGEUR / 2 ? -1 : 1);
            if (voie < 0) voie = 0;
            if (voie >= crs::NB_VOIES) voie = crs::NB_VOIES - 1;
            app->prendre_doigt(partie.centre_voie(voie));
            return;
        }
        if (!app->_appui) {
            return;
        }
        if (code == LV_EVENT_PRESSING) {
            if (!app->_glisse && std::abs(p.x - app->_appui_x) > GLISSE_PX) {
                app->_glisse = true;
            }
            if (app->_glisse && partie.etat() == crs::Etat::EN_JEU) {
                app->prendre_doigt(app->_appui_clio + static_cast<float>(p.x - app->_appui_x));
                app->_activite_us = esp_timer_get_time();
            }
            return;
        }
        app->_appui = false;     // relâché ou perdu
    }

    void prendre_doigt(float x)
    {
        _doigt = true;
        _doigt_x = x;
        _doigt_commande = _commande;
    }

    static void sur_dessin(lv_event_t *e)
    {
        auto *app = static_cast<AppCourse *>(lv_event_get_user_data(e));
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
        _voitures_max = 0;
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

        // Départ (coup de poignet, appui, ou la démonstration).
        const crs::Etat avant = _partie.etat();
        bool lancer = poignet || appui;
        if (demo) {
            _demo_partie = true;
            lancer = lancer || avant == crs::Etat::PRET ||
                     (avant == crs::Etat::PERDU && _partie.temps_etat() > DEMO_RELANCE_S);
        }
        if (lancer && avant != crs::Etat::EN_JEU) {
            if (_partie.lancer() && !demo) {
                _demo_partie = false;     // nouvelle partie jouée à la main
            }
        }
        const crs::Etat etat = _partie.etat();
        if (etat == crs::Etat::EN_JEU && avant != crs::Etat::EN_JEU) {
            _doigt = _appui && _glisse;   // partie lancée : l'inclinaison reprend la main
        }
        // Neutre de l'inclinaison : figé en partie (pris au départ), il suit le poignet sinon.
        // Verrou pas obtenu : refait au tour suivant, dernière commande gardée.
        float commande = _commande;
        if (s_verrou != nullptr && xSemaphoreTake(s_verrou, pdMS_TO_TICKS(5)) == pdTRUE) {
            if (etat == crs::Etat::EN_JEU && s_inc.neutre_suit()) {
                s_inc.figer_neutre();
            } else if (etat != crs::Etat::EN_JEU && !s_inc.neutre_suit()) {
                s_inc.suivre_neutre();
            }
            commande = s_inc.commande();
            xSemaphoreGive(s_verrou);
        }
        _commande = commande;
        // Le poignet reprend la main au doigt dès qu'il bouge nettement.
        if (_doigt && !_appui && std::fabs(commande - _doigt_commande) > REPRISE_POIGNET) {
            _doigt = false;
        }

        // Clio.
        if (demo) {
            _partie.viser_x(crs::cible_pilote(_partie));
        } else if (_doigt) {
            _partie.viser_x(_doigt_x);
        } else {
            _partie.viser_commande(commande);
        }
        _partie.avancer(dt);
        if (demo) {
            _activite_x = _partie.joueur_x();   // la démonstration ne compte pas comme activité
        } else if (std::fabs(_partie.joueur_x() - _activite_x) > ACTIVITE_PX) {
            _activite_x = _partie.joueur_x();
            _activite_us = t0;
        }
        if (_partie.prendre_record_battu()) {
            if (_demo_partie) {
                _partie.definir_record(lire_u32("crs_record", 0));
            } else {
                ecrire_u32("crs_record", _partie.record());
                _nouveau_record = true;
                ESP_LOGI(TAG, "Nouveau record : %lu", static_cast<unsigned long>(_partie.record()));
            }
        }
        if (_partie.etat() == crs::Etat::EN_JEU) {
            _nouveau_record = false;
        }
        afficher();

        if (!_fermeture && t0 - _activite_us > INACTIF_US) {
            _fermeture = true;
            ESP_LOGI(TAG, "60 s sans jouer : retour au cadran");
            lv_async_call([](void *) { cadran_afficher(); }, nullptr);
        }

        // Mesure de la fluidité (en partie seulement).
        const int64_t duree = esp_timer_get_time() - t0;
        if (_partie.etat() == crs::Etat::EN_JEU) {
            ++_tours;
            _tour_total_us += duree;
            if (duree > _tour_max_us) _tour_max_us = duree;
            if (_partie.voitures_actives() > _voitures_max) _voitures_max = _partie.voitures_actives();
            if (t0 - _mesure_debut_us >= MESURE_US) {
                const float s = static_cast<float>(t0 - _mesure_debut_us) / 1e6f;
                const float images_s = static_cast<float>(_images) / s;
                s_images_s_x10.store(static_cast<int>(images_s * 10.0f + 0.5f));
                ESP_LOGI(TAG, "Mesure : %.1f images/s, %.1f tours/s, tour du minuteur %lld µs en moyenne, %lld µs au plus "
                         "(%d voitures au plus, %.0f km/h, score %lu)", images_s, static_cast<float>(_tours) / s,
                         static_cast<long long>(_tours > 0 ? _tour_total_us / _tours : 0),
                         static_cast<long long>(_tour_max_us), _voitures_max, _partie.vitesse_kmh(),
                         static_cast<unsigned long>(_partie.score()));
                mesure_remettre(t0);
            }
        } else {
            mesure_remettre(t0);
        }
    }

    // Objets touchés seulement s'ils ont changé (LVGL ne redessine que leurs anciennes et nouvelles zones).
    void afficher()
    {
        const crs::Etat etat = _partie.etat();
        // Décor : les bandes descendent de 0 à un pas (la route avance).
        const float d = _partie.defilement();
        const int32_t ty = -TIRET_PAS + static_cast<int32_t>(std::fmod(d, static_cast<float>(TIRET_PAS)));
        if (ty != _tirets_y) {
            for (lv_obj_t *t : _tirets) lv_obj_set_y(t, ty);
            _tirets_y = ty;
        }
        const int32_t by = -BORNE_PAS + static_cast<int32_t>(std::fmod(d, static_cast<float>(BORNE_PAS)));
        if (by != _bornes_y) {
            lv_obj_set_y(_bornes[0], by);
            // Bornes de droite décalées d'un demi-pas.
            lv_obj_set_y(_bornes[1], by + (by + BORNE_PAS / 2 > 0 ? -BORNE_PAS / 2 : BORNE_PAS / 2));
            _bornes_y = by;
        }
        // Voitures du trafic.
        const float demi_caisse = _params.voiture_h / 2.0f;
        for (int i = 0; i < crs::MAX_VOITURES; ++i) {
            const crs::Voiture &v = _partie.voiture(i);
            if (!v.active) {
                if (_autos_visible[i]) {
                    lv_obj_add_flag(_autos[i], LV_OBJ_FLAG_HIDDEN);
                    _autos_visible[i] = false;
                }
                continue;
            }
            const lv_image_dsc_t *src = AUTOS[v.couleur % crs::NB_COULEURS];
            if (src != _autos_src[i]) {
                lv_image_set_src(_autos[i], src);
                _autos_src[i] = src;
            }
            const int32_t x = static_cast<int32_t>(std::lround(v.x - static_cast<float>(src->header.w) / 2.0f));
            const int32_t y = static_cast<int32_t>(std::lround(v.y + demi_caisse - static_cast<float>(src->header.h) / 2.0f));
            if (x != _autos_x[i] || y != _autos_y[i]) {
                lv_obj_set_pos(_autos[i], x, y);
                _autos_x[i] = x;
                _autos_y[i] = y;
            }
            if (!_autos_visible[i]) {
                lv_obj_remove_flag(_autos[i], LV_OBJ_FLAG_HIDDEN);
                _autos_visible[i] = true;
            }
        }
        // Clio : image selon le mouvement de côté.
        const int virage = _partie.virage();
        const lv_image_dsc_t *src = virage < 0 ? &img_course_clio_g : (virage > 0 ? &img_course_clio_d : &img_course_clio);
        if (src != _clio_src) {
            lv_image_set_src(_clio, src);
            _clio_src = src;
        }
        const int32_t cx = static_cast<int32_t>(std::lround(_partie.joueur_x() - static_cast<float>(src->header.w) / 2.0f));
        if (cx != _clio_x) {
            lv_obj_set_x(_clio, cx);
            _clio_x = cx;
        }
        // Score et vitesse.
        const uint32_t score = _partie.score();
        if (score != _score_aff) {
            lv_label_set_text_fmt(_score, "%lu", static_cast<unsigned long>(score));
            _score_aff = score;
        }
        const int vitesse = static_cast<int>(_partie.vitesse_kmh() + 0.5f);
        if (vitesse != _vitesse_aff) {
            lv_label_set_text_fmt(_vitesse, "%d km/h", vitesse);
            _vitesse_aff = vitesse;
        }
        // Messages (changés seulement quand l'état ou le record changent).
        const uint32_t cle = static_cast<uint32_t>(etat) | (_nouveau_record ? 0x10u : 0u) |
                             (_partie.record() == 0 ? 0u : 0x20u);
        if (cle != _messages_cle) {
            _messages_cle = cle;
            if (etat == crs::Etat::PRET) {
                lv_label_set_text(_titre, "Prêt");
                if (_partie.record() > 0) {
                    lv_label_set_text_fmt(_message, "Incline le poignet pour tourner\nCoup de poignet ou touche pour partir\n"
                                          "Record %lu", static_cast<unsigned long>(_partie.record()));
                } else {
                    lv_label_set_text(_message, "Incline le poignet pour tourner\nCoup de poignet ou touche pour partir");
                }
            } else if (etat == crs::Etat::PERDU) {
                char distance[24];
                texte_distance(distance, sizeof(distance), _partie.distance_m());
                lv_label_set_text(_titre, "Accident");
                lv_label_set_text_fmt(_message, "Score %lu (%s)\n%s %lu\n%lu voitures doublées\nCoup de poignet ou touche pour repartir",
                                      static_cast<unsigned long>(score), distance,
                                      _nouveau_record ? "Nouveau record !" : "Record",
                                      static_cast<unsigned long>(_partie.record()),
                                      static_cast<unsigned long>(_partie.doublees()));
            }
            if (etat == crs::Etat::EN_JEU) {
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
        s_vitesse.store(vitesse);
        s_voitures.store(_partie.voitures_actives());
        s_doublees.store(_partie.doublees());
        s_clio_x.store(static_cast<int>(std::lround(_partie.joueur_x())));
        s_doigt.store(_doigt);
    }

    crs::Params _params;
    crs::Partie _partie;
    bool _ouvert = false;
    bool _fermeture = false;
    bool _demo_partie = false;      // la partie en cours a été jouée (au moins en partie) par la démonstration
    bool _nouveau_record = false;   // dernière partie : record battu (message)
    // Doigt.
    bool _appui = false;            // doigt posé
    bool _glisse = false;           // il a glissé de plus de GLISSE_PX
    bool _lancer_appui = false;     // appui pas encore donné à la partie
    bool _doigt = false;            // la Clio suit le doigt
    int32_t _appui_x = 0;
    float _appui_clio = 0.0f;
    float _doigt_x = 0.0f;
    float _doigt_commande = 0.0f;   // commande de l'inclinaison quand le doigt a pris la main
    float _commande = 0.0f;
    lv_timer_t *_minuteur = nullptr;
    lv_display_t *_disp = nullptr;
    lv_obj_t *_racine = nullptr;
    lv_obj_t *_tirets[2] = {};
    lv_obj_t *_bornes[2] = {};
    lv_obj_t *_autos[crs::MAX_VOITURES] = {};
    lv_obj_t *_clio = nullptr;
    lv_obj_t *_score = nullptr;
    lv_obj_t *_vitesse = nullptr;
    lv_obj_t *_titre = nullptr;
    lv_obj_t *_message = nullptr;
    // Ce qui est affiché (pour ne toucher LVGL que si ça change).
    int32_t _tirets_y = INT32_MIN;
    int32_t _bornes_y = INT32_MIN;
    const lv_image_dsc_t *_autos_src[crs::MAX_VOITURES] = {};
    int32_t _autos_x[crs::MAX_VOITURES] = {};
    int32_t _autos_y[crs::MAX_VOITURES] = {};
    bool _autos_visible[crs::MAX_VOITURES] = {};
    const lv_image_dsc_t *_clio_src = nullptr;
    int32_t _clio_x = INT32_MIN;
    uint32_t _score_aff = UINT32_MAX;
    int _vitesse_aff = -1;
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
    int _voitures_max = 0;
};

AppCourse *s_app = nullptr;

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

const char *const ETATS[] = {"pret", "en_jeu", "perdu"};

// « course trace <n> » : n lignes toutes les 100 ms (jeu ouvert).
void trace(int n)
{
    if (s_app == nullptr || !s_app->en_marche()) {
        printf("ERREUR course trace : jeu ferme (« ouvrir course » d'abord)\n");
        return;
    }
    printf("COURSE trace : %d lignes, une toutes les 100 ms (angle et neutre en degres, > 0 : 3 h plus bas ; "
           "commande -1..+1 ; x = centre de la Clio en px, 91 a 319, voies a 105, 205 et 305)\n", n);
    const int64_t t0 = esp_timer_get_time();
    TickType_t reveil = xTaskGetTickCount();
    for (int i = 0; i < n; ++i) {
        vTaskDelayUntil(&reveil, pdMS_TO_TICKS(100));
        if (s_app == nullptr || !s_app->en_marche()) {
            printf("COURSE trace arretee : jeu ferme\n");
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
        printf("COURSE t=%lu angle=%.2f brut=%.2f neutre=%.2f%s commande=%+.3f x=%d etat=%s%s%s\n",
               static_cast<unsigned long>((esp_timer_get_time() - t0) / 1000), static_cast<double>(angle),
               static_cast<double>(brut), static_cast<double>(neutre), suit ? " (suit)" : "", static_cast<double>(commande),
               s_clio_x.load(), e < 3 ? ETATS[e] : "?", s_doigt.load() ? " doigt" : "", pret ? "" : " (pas de mesure)");
    }
    printf("COURSE trace fin\n");
}

} // namespace

esp_brookesia::systems::phone::App *appli_course()
{
    if (s_verrou == nullptr) {
        s_verrou = xSemaphoreCreateMutex();
    }
    if (s_app == nullptr) {
        s_app = new AppCourse();
    }
    return s_app;
}

bool course_ouvert()
{
    return s_app != nullptr && s_app->ouvert();
}

bool course_fermer_si_ouvert()
{
    if (s_app != nullptr && s_app->ouvert()) {
        s_app->fermer();
        return true;
    }
    return false;
}

void course_lancer()
{
    lancer_appli();
}

void course_commande(const char *arg)
{
    const auto debut = [&](const char *c) { return std::strncmp(arg, c, std::strlen(c)) == 0; };
    const bool en_marche = s_app != nullptr && s_app->en_marche();
    if (arg == nullptr || arg[0] == '\0' || std::strcmp(arg, "etat") == 0) {
        const bool ouvert = course_ouvert();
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
        printf("COURSE ouvert=%s%s etat=%s score=%lu record=%lu vitesse=%d voitures=%d doublees=%lu x=%d angle=%s "
               "neutre=%s%s commande=%s inclinaison=%d inverse=%d doigt=%s demo=%s images_s=%s capteur=%s mesures=%lu "
               "ratees=%lu coups=%lu seuil_coup=%d\n",
               ouvert ? "oui" : "non", (ouvert && !en_marche) ? " (pause)" : "", ouvert ? (e < 3 ? ETATS[e] : "?") : "-",
               static_cast<unsigned long>(s_score.load()),
               static_cast<unsigned long>(ouvert ? s_record.load() : lire_u32("crs_record", 0)),
               s_vitesse.load(), s_voitures.load(), static_cast<unsigned long>(s_doublees.load()), s_clio_x.load(),
               angle, neutre, (ouvert && suit) ? " (suit)" : "", commande, course_deg(), inverse() ? 1 : 0,
               s_doigt.load() ? "oui" : "non", s_demo.load() ? "oui" : "non", images,
               geste_capteur_en_jeu() ? "jeu" : (geste_capteur_actif() ? "reveil" : "arret"),
               static_cast<unsigned long>(s_lectures.load()), static_cast<unsigned long>(s_ratees.load()),
               static_cast<unsigned long>(s_coups.load()), seuil_coup());
        return;
    }
    if (std::strcmp(arg, "demo 1") == 0 || std::strcmp(arg, "demo 0") == 0) {
        if (!en_marche) {
            printf("ERREUR course demo : jeu ferme (« ouvrir course » d'abord)\n");
            return;
        }
        s_demo.store(arg[5] == '1');
        printf("OK course demo %c (pilote automatique ; record jamais change ; s'arrete avec le jeu, "
               "60 s apres le dernier geste a la main)\n", arg[5]);
        return;
    }
    if (debut("inclinaison ")) {
        const int v = std::atoi(arg + 12);
        if (v < static_cast<int>(inc::COURSE_MIN_DEG) || v > static_cast<int>(inc::COURSE_MAX_DEG)) {
            printf("ERREUR course inclinaison <degres> (%d a %d)\n", static_cast<int>(inc::COURSE_MIN_DEG),
                   static_cast<int>(inc::COURSE_MAX_DEG));
            return;
        }
        s_course.store(v);
        ecrire_u32("crs_course", static_cast<uint32_t>(v));
        printf("OK course inclinaison %d degres (garde)\n", v);
        return;
    }
    if (std::strcmp(arg, "inverse 1") == 0 || std::strcmp(arg, "inverse 0") == 0) {
        const int v = arg[8] == '1' ? 1 : 0;
        s_inverse.store(v);
        ecrire_u32("crs_inverse", static_cast<uint32_t>(v));
        printf("OK course inverse %d (garde)\n", v);
        return;
    }
    if (std::strcmp(arg, "lancer") == 0) {
        if (!en_marche) {
            printf("ERREUR course lancer : jeu ferme (« ouvrir course » d'abord)\n");
            return;
        }
        s_lancer_demande.store(true);
        printf("OK course lancer\n");
        return;
    }
    if (std::strcmp(arg, "record 0") == 0) {
        ecrire_u32("crs_record", 0);
        s_record_raz.store(true);
        printf("OK course record 0\n");
        return;
    }
    if (debut("trace")) {
        const int n = std::atoi(arg + 5);
        if (n < 1 || n > 600) {
            printf("ERREUR course trace <n> (1 a 600 lignes, une toutes les 100 ms)\n");
            return;
        }
        trace(n);
        return;
    }
    printf("ERREUR course [etat]|demo 1|0|inclinaison <degres>|inverse 1|0|lancer|record 0|trace <n>\n");
}

} // namespace montre
