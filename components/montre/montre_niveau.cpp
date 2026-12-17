/*
 * Application « Niveau » (NOM_APPLI) : niveau à bulle avec le capteur de mouvement.
 * Calcul (angles, mode, lissage, zéro, « de niveau ») : niveau_calcul.cpp (essayé sur le Mac,
 * tests/test_niveau.sh), conventions de signe dans niveau_calcul.hpp.
 *
 *  - montre posée à plat : un grand cercle avec une mire, une bulle qui va vers le côté le plus HAUT
 *    (bornée au cercle) ; dessous, les deux pentes (gauche-droite, haut-bas) avec une décimale et
 *    l'inclinaison de l'écran ;
 *  - montre posée sur la tranche : une barre le long du bord posé (horizontale sur le bord bas ou
 *    haut, verticale sur un côté), sa bulle, l'angle en grand ;
 *  - bulle et chiffres verts quand c'est de niveau (±0,5°), blancs jusqu'à 2°, ambre au-delà, gris
 *    quand la montre bouge (la dernière valeur stable reste affichée) ;
 *  - calibrage par position (à plat, chacun des 4 bords), méthode du demi-tour (calcul et
 *    raisonnement : niveau_calcul.hpp, essais : tests/test_niveau_calibrage.sh). Quand la position où est posée la
 *    montre n'est pas calibrée (premier lancement, ou un bord jamais calibré), le calibrage guidé
 *    remplace le niveau : « Calibrage 1/2 » (poser, toucher), « Ne bouge pas… » (1 s), « Calibrage
 *    2/2 » (demi-tour sur place, toucher), « Ne bouge pas… », « Calibré » (2,5 s, avec la pente
 *    trouvée pour la surface) puis le niveau. Refus (la montre bouge, n'est plus posée pareil,
 *    décalage de plus de 15°) : la raison, et l'étape recommence. Le bouton retour quitte sans rien
 *    garder (un calibrage n'est gardé qu'une fois les deux relevés faits) ;
 *  - appuis en mode niveau : appui court = « zéro ici » relatif, PAS gardé (pour comparer à une
 *    surface), repère « (zéro ici) » dans le titre tant qu'il s'applique ; un nouvel appui court
 *    revient à la mesure absolue ; il est oublié à la fermeture. Appui d'une seconde : refaire le
 *    calibrage de la position en cours. Message bref à la place de l'aide ;
 *  - écran : fond noir, marges de 24 px ; rien n'est redessiné en plein écran à chaque mesure : seule
 *    la bulle bouge (minuteur de 40 ms, seulement si elle change de pixel) et les chiffres changent au
 *    plus 10 fois par seconde (seulement si le texte change) ; plein écran seulement au changement de
 *    mode ;
 *  - une petite tâche lit l'accéléromètre toutes les 10 ms (mode jeu du capteur : ±4 g, 128 Hz,
 *    montre_geste.cpp, inchangé) et donne chaque mesure au calcul (verrou : la tâche, le minuteur
 *    LVGL et l'outil USB s'en servent) ;
 *  - écran gardé allumé tant que le niveau est ouvert ; 3 min sans mouvement de plus de 1° ni appui :
 *    retour au cadran ; aucun son, aucun vibreur ;
 *  - calibrages en NVS (« montre », centièmes de degré) : « niv_cal_px » et « niv_cal_py » (à plat),
 *    « niv_cal_b », « niv_cal_d », « niv_cal_h », « niv_cal_g » (posée sur le bord bas, droit, haut,
 *    gauche). Une position est calibrée quand sa clé existe et ne vaut pas NON_CALIBRE (INT32_MIN,
 *    écrit par « niveau calibrer 0 » : rien n'est effacé). Écrits seulement à la fin d'un calibrage.
 *    Les clés d'un essai plus ancien (« niv_zero_px », « niv_zero_py », « niv_zero_t ») ne sont pas lues.
 *
 * Outil USB (commande « niveau ») :
 *   niveau              état : ouvert ou non, écran (niveau, calibrage, calibré), mode, bord, angles
 *                       lissés (affichés et bruts), de niveau, la montre bouge, calibrage de chaque
 *                       position (« non » ou son décalage), étape du calibrage en cours, dernier refus,
 *                       zéro relatif, mesures lues, ratées (capteur), invalides, recalages
 *   niveau calibrer     calibrage guidé de la position en cours (niveau ouvert), comme un appui d'une seconde
 *   niveau etape        pendant le calibrage, ce que fait un appui (relevé 1 ou 2) : essai montre posée
 *   niveau calibrer 0   oublie tous les calibrages (retour au premier lancement ; NON_CALIBRE écrit en NVS)
 *   niveau zero         zéro relatif ici / retour à la mesure absolue (pas gardé), comme un appui court
 *   niveau zero 0       retour à la mesure absolue
 *   niveau trace <n>    n lignes, une toutes les 100 ms : pesanteur brute (mg, repère de l'écran), norme,
 *                       mode, angles lissés ; capteur mis en mode mesure le temps de la trace si le
 *                       niveau est fermé (avec un calcul à part, calibrages relus en NVS)
 * et « ouvrir niveau » (montre_debug.cpp).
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
#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "montre_geste.hpp"
#include "niveau_calcul.hpp"
#include "nvs.h"

LV_IMAGE_DECLARE(img_app_niveau);
LV_FONT_DECLARE(montserrat_niv_72);

namespace montre {

namespace {

namespace nv = niveau;

constexpr char TAG[] = "niveau";
constexpr char NOM_APPLI[] = "Niveau";         // nom affiché sous l'icône
constexpr char AIDE[] = "Touche : zéro ici   1 s : calibrer";   // 322 px (362 au plus)
constexpr char AIDE_CALIBRAGE[] = "Retour : quitter sans garder";

// Écran (410 × 502) : marges de 24 px (coins arrondis).
constexpr int32_t LARGEUR = BSP_LCD_H_RES;
constexpr int32_t MARGE = 24;
constexpr int32_t TITRE_Y = 26;                // « À plat » / « Sur la tranche »
constexpr int32_t AIDE_Y = 450;
// À plat : cercle, mire, bulle.
constexpr int32_t CX = LARGEUR / 2;
constexpr int32_t CY = 206;
constexpr int32_t R_CERCLE = 140;
constexpr int32_t EP_CERCLE = 3;
constexpr int32_t R_BULLE = 26;
constexpr int32_t LEGENDE_Y = 360;             // « Gauche-droite », « Haut-bas »
constexpr int32_t PENTES_Y = 386;
constexpr int32_t INCLINAISON_Y = 422;
// Sur la tranche : angle en grand, barre.
constexpr int32_t ANGLE_Y = 66;
constexpr int32_t BARRE_H_Y = 290;             // centre de la barre horizontale
constexpr int32_t BARRE_V_Y = 300;             // centre de la barre verticale
constexpr int32_t BARRE_LONG_H = 350;
constexpr int32_t BARRE_LONG_V = 260;
constexpr int32_t BARRE_EP = 64;
constexpr int32_t BARRE_BORD = 3;
constexpr int32_t BULLE_LONG = 76;             // bulle allongée le long de la barre
constexpr int32_t BULLE_EP = 44;
constexpr float A0_DEG = 5.0f;                 // sensibilité de la bulle (niveau_calcul.hpp, decalage_bulle)
// Calibrage.
constexpr int32_t CAL_TITRE_Y = 40;
constexpr int32_t CAL_POSITION_Y = 84;
constexpr int32_t CAL_CONSIGNE_Y = 140;           // 4 lignes de 36 px au plus
constexpr int32_t CAL_ETAT_Y = 320;               // 3 lignes de 28 px au plus

constexpr uint32_t C_VERT = 0x3CD25A;
constexpr uint32_t C_BLANC = 0xF0F0F0;
constexpr uint32_t C_AMBRE = 0xFFB020;
constexpr uint32_t C_GRIS = 0x6A6A6A;
constexpr uint32_t C_TEXTE = 0x9A9A9A;
constexpr uint32_t C_CERCLE = 0x8A8A8A;
constexpr uint32_t C_MIRE = 0x3A3A3A;
constexpr float BLANC_MAX_DEG = 2.0f;          // au-delà : ambre

constexpr uint32_t PERIODE_MS = 40;            // minuteur LVGL (bulle)
constexpr int64_t TEXTES_US = 100000;          // chiffres : 10 fois par seconde au plus
constexpr uint32_t PERIODE_CAPTEUR_MS = 10;    // lecture de l'accéléromètre
constexpr uint32_t INACTIF_MS = 180000;        // 3 min sans mouvement ni appui : retour au cadran
constexpr int64_t MESSAGE_US = 1500000;        // message après un appui
constexpr int64_t APPUI_LONG_US = 1000000;     // appui d'une seconde : calibrage
constexpr int64_t CALIBRE_US = 2500000;        // « Calibré » montré 2,5 s
constexpr int32_t APPUI_GLISSE_PX = 24;        // au-delà, l'appui est un glissement (ignoré)

// --- Partagé entre la tâche du capteur, le minuteur LVGL et l'outil USB ---
SemaphoreHandle_t s_verrou = nullptr;          // protège s_calc
nv::Niveau s_calc;
std::atomic<int32_t> s_brut[3] = {{0}, {0}, {0}};   // dernière mesure (mg, repère de l'écran)
std::atomic<uint32_t> s_lectures{0};
std::atomic<uint32_t> s_ratees{0};
std::atomic<bool> s_tache_marche{false};
std::atomic<bool> s_tache_finie{true};
std::atomic<int> s_message{0};                 // message à afficher (Message), lu par le minuteur
std::atomic<int> s_vue{0};                     // écran montré (Vue), lu par l'outil USB

enum Message : int { AUCUN = 0, RELATIF_PRIS, RELATIF_ANNULE, RELATIF_BOUGE };
enum Vue : int { VUE_NIVEAU = 0, VUE_CALIBRAGE, VUE_CALIBRE };

nv::Etat etat_calc()
{
    nv::Etat e;
    if (s_verrou != nullptr && xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
        e = s_calc.etat();
        xSemaphoreGive(s_verrou);
    }
    return e;
}

// --- Calibrages (NVS « montre », centièmes de degré) ---

constexpr int32_t NON_CALIBRE = INT32_MIN;     // écrit par « niveau calibrer 0 » : position pas calibrée
struct CleCalibrage {
    const char *a;
    const char *b;                             // à plat seulement
};
constexpr CleCalibrage CLES[nv::NB_POSITIONS] = {
    {"niv_cal_px", "niv_cal_py"}, {"niv_cal_b", nullptr}, {"niv_cal_d", nullptr}, {"niv_cal_h", nullptr}, {"niv_cal_g", nullptr},
};

int32_t centiemes(float deg)
{
    return static_cast<int32_t>(std::lround(deg * 100.0f));
}

const char *nom_position(nv::Position p)
{
    static const char *const NOMS[] = {"plat", "bas", "droite", "haut", "gauche"};
    return NOMS[static_cast<int>(p) % nv::NB_POSITIONS];
}

// Calibrages gardés (fait = la clé existe et ne vaut pas NON_CALIBRE). Les valeurs sont vérifiées
// (bornes) par Niveau::definir_calibrage.
void lire_calibrages(nv::Calibrage cal[nv::NB_POSITIONS])
{
    for (int i = 0; i < nv::NB_POSITIONS; ++i) cal[i] = nv::Calibrage();
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    for (int i = 0; i < nv::NB_POSITIONS; ++i) {
        int32_t a = NON_CALIBRE, b = 0;
        bool fait = nvs_get_i32(h, CLES[i].a, &a) == ESP_OK && a != NON_CALIBRE;
        if (CLES[i].b != nullptr) {
            fait = fait && nvs_get_i32(h, CLES[i].b, &b) == ESP_OK && b != NON_CALIBRE;
        }
        cal[i].fait = fait;
        cal[i].a = fait ? a / 100.0f : 0.0f;
        cal[i].b = fait ? b / 100.0f : 0.0f;
    }
    nvs_close(h);
}

// Donne les calibrages gardés au calcul (sous le verrou si c'est s_calc).
void appliquer_calibrages(nv::Niveau &calc, const nv::Calibrage cal[nv::NB_POSITIONS])
{
    for (int i = 0; i < nv::NB_POSITIONS; ++i) {
        const nv::Position p = static_cast<nv::Position>(i);
        if (cal[i].fait && !calc.definir_calibrage(p, true, cal[i].a, cal[i].b)) {
            ESP_LOGW(TAG, "Calibrage gardé (%s) hors bornes : position pas calibrée", nom_position(p));
        } else if (!cal[i].fait) {
            calc.definir_calibrage(p, false, 0.0f, 0.0f);
        }
    }
}

void ecrire_calibrage(nv::Position p, const nv::Calibrage &c)
{
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "NVS illisible : calibrage non gardé");
        return;
    }
    const CleCalibrage &k = CLES[static_cast<int>(p) % nv::NB_POSITIONS];
    nvs_set_i32(h, k.a, c.fait ? centiemes(c.a) : NON_CALIBRE);
    if (k.b != nullptr) {
        nvs_set_i32(h, k.b, c.fait ? centiemes(c.b) : NON_CALIBRE);
    }
    nvs_commit(h);
    nvs_close(h);
}

// « niveau calibrer 0 » : toutes les positions « pas calibrées » (NON_CALIBRE écrit, rien d'effacé).
void oublier_calibrages_nvs()
{
    for (int i = 0; i < nv::NB_POSITIONS; ++i) {
        ecrire_calibrage(static_cast<nv::Position>(i), nv::Calibrage());
    }
}

// Calibrage fini (vu par le minuteur ou à la fermeture) : gardé en NVS.
void enregistrer_calibrage(nv::Position p)
{
    nv::Calibrage c;
    if (s_verrou == nullptr || xSemaphoreTake(s_verrou, portMAX_DELAY) != pdTRUE) {
        return;
    }
    c = s_calc.calibrage(p);
    xSemaphoreGive(s_verrou);
    if (!c.fait) {
        return;
    }
    ecrire_calibrage(p, c);
    if (p == nv::Position::PLAT) {
        ESP_LOGI(TAG, "Calibré à plat : décalage %.2f° gauche-droite, %.2f° haut-bas (gardé)", c.a, c.b);
    } else {
        ESP_LOGI(TAG, "Calibré sur le bord %s : décalage %.2f° (gardé)", nom_position(p), c.a);
    }
}

// Appui court en mode niveau : zéro relatif ici / mesure absolue. Rien n'est gardé.
Message basculer_relatif()
{
    if (s_verrou == nullptr || xSemaphoreTake(s_verrou, portMAX_DELAY) != pdTRUE) {
        return AUCUN;
    }
    const nv::Relatif r = s_calc.basculer_relatif();
    const nv::Etat e = s_calc.etat();
    xSemaphoreGive(s_verrou);
    Message m = RELATIF_BOUGE;
    if (r == nv::Relatif::PRIS) {
        m = RELATIF_PRIS;
        ESP_LOGI(TAG, "Zéro relatif (pas gardé) : %+.2f° %+.2f° à plat, %+.2f° sur le bord", e.relatif_x, e.relatif_y, e.relatif_t);
    } else if (r == nv::Relatif::ANNULE) {
        m = RELATIF_ANNULE;
        ESP_LOGI(TAG, "Mesure absolue");
    } else {
        ESP_LOGI(TAG, "Zéro relatif refusé (la montre bouge)");
    }
    s_message.store(m);
    return m;
}

void commencer_calibrage(bool automatique)
{
    if (s_verrou != nullptr && xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
        s_calc.calibrer_commencer(automatique);
        const nv::Etat e = s_calc.etat();
        xSemaphoreGive(s_verrou);
        ESP_LOGI(TAG, "Calibrage demandé (%s)", nom_position(e.position));
    }
}

// Appui pendant le calibrage : relevé 1 ou 2. Faux s'il ne fait rien.
bool faire_etape(nv::Etat *apres = nullptr)
{
    if (s_verrou == nullptr || xSemaphoreTake(s_verrou, portMAX_DELAY) != pdTRUE) {
        return false;
    }
    const bool ok = s_calc.calibrer_etape(static_cast<uint32_t>(esp_timer_get_time() / 1000));
    const nv::Etat e = s_calc.etat();
    xSemaphoreGive(s_verrou);
    if (ok) {
        ESP_LOGI(TAG, "Calibrage : relevé %d (%s)", e.etape == nv::Etape::RELEVE_1 ? 1 : 2, nom_position(e.etape_position));
    }
    if (apres != nullptr) *apres = e;
    return ok;
}

// Tâche du capteur : une mesure toutes les 10 ms, donnée au calcul.
void tache_capteur(void *arg)
{
    (void)arg;
    const geste::Axes axes = geste_axes();
    TickType_t reveil = xTaskGetTickCount();
    int64_t dernier_essai_us = 0;
    while (s_tache_marche.load()) {
        if (!veille_ecran_allume()) {
            // Écran éteint (application gardée « au poignet ») : capteur rendu, la veille s'en sert
            // pour le réveil si c'est le réglage. Repris au rallumage (comme le jeu).
            if (geste_capteur_en_jeu()) {
                geste_capteur_fin_jeu();
            }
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
        for (int i = 0; i < 3; ++i) s_brut[i].store(e[i]);
        if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(20)) == pdTRUE) {
            s_calc.mesure(static_cast<uint32_t>(esp_timer_get_time() / 1000), e[0], e[1], e[2]);
            xSemaphoreGive(s_verrou);
        }
    }
    s_tache_finie.store(true);
    vTaskDelete(nullptr);
}

// « +1,2° » (virgule française ; « 0,0° » sans signe).
void texte_angle(char *t, size_t taille, float a, bool signe)
{
    if (std::fabs(a) < 0.05f) {
        a = 0.0f;
        signe = false;
    }
    std::snprintf(t, taille, signe ? "%+.1f°" : "%.1f°", static_cast<double>(a));
    for (char *p = t; *p != '\0'; ++p) {
        if (*p == '.') *p = ',';
    }
}

lv_obj_t *objet(lv_obj_t *parent, int32_t x, int32_t y, int32_t l, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, l, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_remove_flag(o, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return o;
}

lv_obj_t *rectangle(lv_obj_t *parent, int32_t x, int32_t y, int32_t l, int32_t h, uint32_t couleur, int32_t rayon = 0)
{
    lv_obj_t *o = objet(parent, x, y, l, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(o, rayon, LV_PART_MAIN);
    return o;
}

// Contour seul (cercle ou barre arrondie), fond transparent.
lv_obj_t *contour(lv_obj_t *parent, int32_t x, int32_t y, int32_t l, int32_t h, int32_t rayon, int32_t ep, uint32_t couleur)
{
    lv_obj_t *o = objet(parent, x, y, l, h);
    lv_obj_set_style_radius(o, rayon, LV_PART_MAIN);
    lv_obj_set_style_border_width(o, ep, LV_PART_MAIN);
    lv_obj_set_style_border_color(o, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    return o;
}

lv_obj_t *texte(lv_obj_t *parent, const lv_font_t *police, uint32_t couleur, int32_t x, int32_t y, int32_t l)
{
    lv_obj_t *t = lv_label_create(parent);
    lv_label_set_text(t, "");
    lv_obj_set_width(t, l);
    lv_label_set_long_mode(t, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(t, police, LV_PART_MAIN);
    lv_obj_set_style_text_color(t, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(t, x, y);
    return t;
}

// Label dont le texte n'est changé que s'il est différent.
struct Libelle {
    lv_obj_t *obj = nullptr;
    char texte[128] = "";
    uint32_t couleur = 0xFFFFFFFF;

    void mettre(const char *t)
    {
        if (obj != nullptr && std::strcmp(t, texte) != 0) {
            std::snprintf(texte, sizeof(texte), "%s", t);
            lv_label_set_text(obj, texte);
        }
    }
    void colorer(uint32_t c)
    {
        if (obj != nullptr && c != couleur) {
            couleur = c;
            lv_obj_set_style_text_color(obj, lv_color_hex(c), LV_PART_MAIN);
        }
    }
    void oublier()
    {
        obj = nullptr;
        texte[0] = '\0';
        couleur = 0xFFFFFFFF;
    }
};

class AppNiveau : public esp_brookesia::systems::phone::App {
public:
    AppNiveau() : App(NOM_APPLI, &img_app_niveau, true, false, false) {}

    bool run() override
    {
        nv::Calibrage cal[nv::NB_POSITIONS];
        lire_calibrages(cal);
        if (xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            s_calc.remettre_a_zero();
            appliquer_calibrages(s_calc, cal);
            _evenements_vus = s_calc.etat().evenements;
            xSemaphoreGive(s_verrou);
        }
        s_lectures.store(0);
        s_ratees.store(0);
        construire();
        _ouvert = true;
        demarrer();
        ESP_LOGI(TAG, "Niveau ouvert (calibré : plat %s, bords bas %s, droite %s, haut %s, gauche %s)",
                 cal[0].fait ? "oui" : "non", cal[1].fait ? "oui" : "non", cal[2].fait ? "oui" : "non",
                 cal[3].fait ? "oui" : "non", cal[4].fait ? "oui" : "non");
        return true;
    }

    bool back() override
    {
        return notifyCoreClosed();
    }

    bool pause() override
    {
        arreter();
        ESP_LOGI(TAG, "Niveau en pause");
        return true;
    }

    bool resume() override
    {
        demarrer();
        ESP_LOGI(TAG, "Niveau repris");
        return true;
    }

    bool close() override
    {
        arreter();
        _ouvert = false;
        // Un calibrage fini juste avant la fermeture (pas encore vu par le minuteur) est gardé ; un
        // calibrage en cours est abandonné (rien de gardé), le zéro relatif oublié.
        nv::Etat e = etat_calc();
        if (e.evenements != _evenements_vus && e.fini) {
            enregistrer_calibrage(e.fini_position);
        }
        _evenements_vus = e.evenements;
        if (xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            s_calc.calibrer_annuler();
            s_calc.annuler_relatif();
            xSemaphoreGive(s_verrou);
        }
        // L'écran par défaut est nettoyé par Brookesia.
        _racine = _plat = _tranche = _calib = _bulle = _barre = _barre_bulle = nullptr;
        _marques[0] = _marques[1] = nullptr;
        for (Libelle *l : {&_titre, &_aide, &_pente_x, &_pente_y, &_inclinaison, &_angle, &_c_titre, &_c_position,
                           &_c_consigne, &_c_etat}) {
            l->oublier();
        }
        s_vue.store(VUE_NIVEAU);
        ESP_LOGI(TAG, "Niveau fermé (%lu mesures, %lu ratées, %lu invalides, %lu recalages)",
                 static_cast<unsigned long>(s_lectures.load()), static_cast<unsigned long>(s_ratees.load()),
                 static_cast<unsigned long>(e.invalides), static_cast<unsigned long>(e.recalages));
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
        _racine = objet(ecran, 0, 0, BSP_LCD_H_RES, BSP_LCD_V_RES);
        lv_obj_set_style_bg_color(_racine, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(_racine, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_add_flag(_racine, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(_racine, sur_toucher, LV_EVENT_ALL, this);

        const int32_t l = LARGEUR - 2 * MARGE;
        _titre.obj = texte(_racine, &montserrat_fr_22, C_TEXTE, MARGE, TITRE_Y, l);
        _aide.obj = texte(_racine, &montserrat_fr_22, C_TEXTE, MARGE, AIDE_Y, l);
        _aide.mettre(AIDE);

        // À plat.
        _plat = objet(_racine, 0, 0, BSP_LCD_H_RES, BSP_LCD_V_RES);
        const int32_t interieur = R_CERCLE - EP_CERCLE;
        rectangle(_plat, CX - interieur, CY - 1, 2 * interieur, 2, C_MIRE);
        rectangle(_plat, CX - 1, CY - interieur, 2, 2 * interieur, C_MIRE);
        _course_plat = static_cast<float>(interieur - R_BULLE);
        // Cercle de la mire : la bulle y tient entière jusqu'à 0,5° (dans toutes les directions).
        const int32_t r_mire = R_BULLE + static_cast<int32_t>(std::lround(nv::decalage_bulle(0.5f, _course_plat, A0_DEG))) + 2;
        contour(_plat, CX - r_mire, CY - r_mire, 2 * r_mire, 2 * r_mire, LV_RADIUS_CIRCLE, 2, C_CERCLE);
        contour(_plat, CX - R_CERCLE, CY - R_CERCLE, 2 * R_CERCLE, 2 * R_CERCLE, LV_RADIUS_CIRCLE, EP_CERCLE, C_CERCLE);
        _bulle = rectangle(_plat, CX - R_BULLE, CY - R_BULLE, 2 * R_BULLE, 2 * R_BULLE, C_GRIS, LV_RADIUS_CIRCLE);
        const int32_t col = l / 2;
        lv_label_set_text(texte(_plat, &montserrat_fr_22, C_TEXTE, MARGE, LEGENDE_Y, col), "Gauche-droite");
        lv_label_set_text(texte(_plat, &montserrat_fr_22, C_TEXTE, MARGE + col, LEGENDE_Y, col), "Haut-bas");
        _pente_x.obj = texte(_plat, &montserrat_fr_28, C_BLANC, MARGE, PENTES_Y, col);
        _pente_y.obj = texte(_plat, &montserrat_fr_28, C_BLANC, MARGE + col, PENTES_Y, col);
        _inclinaison.obj = texte(_plat, &montserrat_fr_22, C_TEXTE, MARGE, INCLINAISON_Y, l);

        // Sur la tranche (barre placée par placer_barre selon le bord posé).
        _tranche = objet(_racine, 0, 0, BSP_LCD_H_RES, BSP_LCD_V_RES);
        _angle.obj = texte(_tranche, &montserrat_niv_72, C_BLANC, MARGE, ANGLE_Y, l);
        _barre = contour(_tranche, 0, 0, BARRE_LONG_H, BARRE_EP, BARRE_EP / 2, BARRE_BORD, C_CERCLE);
        _marques[0] = rectangle(_tranche, 0, 0, 2, BARRE_EP, C_CERCLE);
        _marques[1] = rectangle(_tranche, 0, 0, 2, BARRE_EP, C_CERCLE);
        _barre_bulle = rectangle(_tranche, 0, 0, BULLE_LONG, BULLE_EP, C_GRIS, BULLE_EP / 2);
        _barre_verticale = false;
        placer_barre(false);

        // Calibrage guidé : titre, position, consigne, état du relevé ou refus.
        _calib = objet(_racine, 0, 0, BSP_LCD_H_RES, BSP_LCD_V_RES);
        _c_titre.obj = texte(_calib, &montserrat_fr_28, C_BLANC, MARGE, CAL_TITRE_Y, l);
        _c_position.obj = texte(_calib, &montserrat_fr_22, C_TEXTE, MARGE, CAL_POSITION_Y, l);
        _c_consigne.obj = texte(_calib, &montserrat_fr_28, C_BLANC, MARGE, CAL_CONSIGNE_Y, l);
        lv_label_set_long_mode(_c_consigne.obj, LV_LABEL_LONG_WRAP);
        _c_etat.obj = texte(_calib, &montserrat_fr_22, C_BLANC, MARGE, CAL_ETAT_Y, l);
        lv_label_set_long_mode(_c_etat.obj, LV_LABEL_LONG_WRAP);
        lv_obj_add_flag(_calib, LV_OBJ_FLAG_HIDDEN);

        _vue = VUE_NIVEAU;
        s_vue.store(VUE_NIVEAU);
        _mode_aff = -1;
        _titre_aff = -1;
        _bulle_x = _bulle_y = INT32_MIN;
        _bulle_couleur = 0xFFFFFFFF;
        _textes_us = 0;
        _message_fin_us = 0;
        _calibre_fin_us = 0;
        montrer_mode(nv::Mode::PLAT);
    }

    // Barre horizontale (bord bas ou haut posé) ou verticale (un côté posé), et ses marques de 0,5°.
    void placer_barre(bool verticale)
    {
        _barre_verticale = verticale;
        const int32_t longueur = verticale ? BARRE_LONG_V : BARRE_LONG_H;
        const int32_t cy = verticale ? BARRE_V_Y : BARRE_H_Y;
        _course_barre = static_cast<float>(longueur / 2 - BARRE_BORD - BULLE_LONG / 2 - 4);
        const int32_t ecart = BULLE_LONG / 2 + static_cast<int32_t>(std::lround(nv::decalage_bulle(0.5f, _course_barre, A0_DEG))) + 2;
        if (verticale) {
            lv_obj_set_size(_barre, BARRE_EP, longueur);
            lv_obj_set_pos(_barre, CX - BARRE_EP / 2, cy - longueur / 2);
            for (int i = 0; i < 2; ++i) {
                lv_obj_set_size(_marques[i], BARRE_EP, 2);
                lv_obj_set_pos(_marques[i], CX - BARRE_EP / 2, cy + (i == 0 ? -ecart - 1 : ecart - 1));
            }
            lv_obj_set_size(_barre_bulle, BULLE_EP, BULLE_LONG);
        } else {
            lv_obj_set_size(_barre, longueur, BARRE_EP);
            lv_obj_set_pos(_barre, CX - longueur / 2, cy - BARRE_EP / 2);
            for (int i = 0; i < 2; ++i) {
                lv_obj_set_size(_marques[i], 2, BARRE_EP);
                lv_obj_set_pos(_marques[i], CX + (i == 0 ? -ecart - 1 : ecart - 1), cy - BARRE_EP / 2);
            }
            lv_obj_set_size(_barre_bulle, BULLE_LONG, BULLE_EP);
        }
        _bulle_x = _bulle_y = INT32_MIN;
    }

    void montrer_mode(nv::Mode m)
    {
        if (static_cast<int>(m) == _mode_aff) {
            return;
        }
        _mode_aff = static_cast<int>(m);
        const bool plat = m == nv::Mode::PLAT;
        if (plat) {
            lv_obj_add_flag(_tranche, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(_plat, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(_plat, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(_tranche, LV_OBJ_FLAG_HIDDEN);
        }
        _bulle_x = _bulle_y = INT32_MIN;
        _bulle_couleur = 0xFFFFFFFF;
        _textes_us = 0;
    }

    // Niveau, calibrage guidé ou « Calibré » (plein écran seulement au changement).
    void montrer_vue(Vue v)
    {
        if (v == _vue) {
            return;
        }
        _vue = v;
        s_vue.store(v);
        _message_fin_us = 0;
        _textes_us = 0;
        if (v == VUE_NIVEAU) {
            lv_obj_add_flag(_calib, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(_titre.obj, LV_OBJ_FLAG_HIDDEN);
            _mode_aff = -1;        // montrer_mode remontre la bonne page
            _titre_aff = -1;
            _aide.mettre(AIDE);
            _aide.colorer(C_TEXTE);
            s_message.store(AUCUN);
            return;
        }
        lv_obj_add_flag(_plat, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_tranche, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(_titre.obj, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(_calib, LV_OBJ_FLAG_HIDDEN);
        _aide.mettre(v == VUE_CALIBRAGE ? AIDE_CALIBRAGE : "");
        _aide.colorer(C_TEXTE);
    }

    void demarrer()
    {
        if (_minuteur != nullptr) {
            return;
        }
        veille_suspendre(true);    // écran allumé tant que le niveau est ouvert
        const int64_t maintenant = esp_timer_get_time();
        _activite.commencer(static_cast<uint32_t>(maintenant / 1000));
        _fermeture = false;
        _appui_en_cours = false;
        s_message.store(AUCUN);
        // Capteur en mode mesure (la tâche réessaie s'il refuse) puis tâche de lecture.
        geste_capteur_mode_jeu();
        s_tache_finie.store(false);
        s_tache_marche.store(true);
        if (xTaskCreatePinnedToCore(tache_capteur, "niveau_capteur", 4096, nullptr, 4, nullptr, tskNO_AFFINITY) != pdPASS) {
            s_tache_marche.store(false);
            s_tache_finie.store(true);
            ESP_LOGW(TAG, "Tâche du capteur non créée");
        }
        _minuteur = lv_timer_create([](lv_timer_t *t) {
            static_cast<AppNiveau *>(lv_timer_get_user_data(t))->tour();
        }, PERIODE_MS, this);
        tour();
    }

    // Tout arrêté et rendu : minuteur, tâche, capteur, écran gardé allumé.
    void arreter()
    {
        if (_minuteur != nullptr) {
            lv_timer_delete(_minuteur);
            _minuteur = nullptr;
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
    }

    // Niveau : appui court = zéro relatif, appui d'une seconde = calibrage de la position en cours.
    // Calibrage : appui court = étape (relevé). « Calibré » : appui court = niveau tout de suite.
    // Glissement : rien.
    static void sur_toucher(lv_event_t *e)
    {
        auto *app = static_cast<AppNiveau *>(lv_event_get_user_data(e));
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
        const int64_t maintenant = esp_timer_get_time();
        if (code == LV_EVENT_PRESSED) {
            app->_appui_en_cours = true;
            app->_appui_long = false;
            app->_appui_debut_us = maintenant;
            app->_appui_x = p.x;
            app->_appui_y = p.y;
            app->_activite.appui(static_cast<uint32_t>(maintenant / 1000));
            return;
        }
        if (!app->_appui_en_cours) {
            return;
        }
        const bool glisse = std::abs(p.x - app->_appui_x) > APPUI_GLISSE_PX || std::abs(p.y - app->_appui_y) > APPUI_GLISSE_PX;
        if (code == LV_EVENT_PRESS_LOST || glisse) {
            app->_appui_en_cours = false;
            return;
        }
        if (code == LV_EVENT_PRESSING) {
            if (!app->_appui_long && maintenant - app->_appui_debut_us >= APPUI_LONG_US) {
                app->_appui_long = true;
                if (app->_vue == VUE_NIVEAU) {
                    commencer_calibrage(false);
                    app->tour();
                }
            }
            return;
        }
        // Relâché.
        app->_appui_en_cours = false;
        app->_activite.appui(static_cast<uint32_t>(maintenant / 1000));
        if (app->_appui_long) {
            return;
        }
        if (app->_vue == VUE_NIVEAU) {
            basculer_relatif();
        } else if (app->_vue == VUE_CALIBRAGE) {
            faire_etape();
        } else {
            app->_calibre_fin_us = 0;
        }
        app->tour();
    }

    uint32_t couleur(const nv::Etat &e, float pire) const
    {
        if (!e.pret || e.bouge) return C_GRIS;
        if (e.de_niveau) return C_VERT;
        return pire <= BLANC_MAX_DEG ? C_BLANC : C_AMBRE;
    }

    void tour()
    {
        const int64_t maintenant = esp_timer_get_time();
        const uint32_t t_ms = static_cast<uint32_t>(maintenant / 1000);
        nv::Etat e;
        if (xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            // Position pas calibrée (et montre immobile) : calibrage proposé ; revenue sur une position
            // calibrée avant tout relevé : proposition retirée.
            s_calc.calibrage_auto();
            e = s_calc.etat();
            xSemaphoreGive(s_verrou);
        }
        if (e.evenements != _evenements_vus) {
            _evenements_vus = e.evenements;
            if (e.fini) {
                enregistrer_calibrage(e.fini_position);
                _calibre_fin_us = maintenant + CALIBRE_US;
                _calibre_position = e.fini_position;
                _calibre_sx = e.surface_x;
                _calibre_sy = e.surface_y;
            }
        }
        Vue v = VUE_NIVEAU;
        if (_calibre_fin_us != 0 && maintenant < _calibre_fin_us) {
            v = VUE_CALIBRE;
        } else {
            _calibre_fin_us = 0;
            if (e.etape != nv::Etape::AUCUNE) v = VUE_CALIBRAGE;
        }
        montrer_vue(v);
        if (v == VUE_NIVEAU) {
            tour_niveau(e, maintenant);
        } else if (maintenant - _textes_us >= TEXTES_US) {
            _textes_us = maintenant;
            textes_calibrage(e, v);
        }

        // Fermeture faute d'activité.
        if (e.pret && !e.bouge) {
            _activite.mesure(t_ms, e.gx, e.gy, e.gz, 1.0f);
        }
        if (_appui_en_cours) {
            _activite.appui(t_ms);
        }
        if (!_fermeture && _activite.inactif(t_ms, INACTIF_MS)) {
            _fermeture = true;
            ESP_LOGI(TAG, "3 min sans mouvement ni appui : retour au cadran");
            lv_async_call([](void *) { cadran_afficher(); }, nullptr);
        }
    }

    void textes_calibrage(const nv::Etat &e, Vue v)
    {
        char t[128];
        if (v == VUE_CALIBRE) {
            const bool plat = nv::est_plat(_calibre_position);
            _c_titre.mettre("Calibré");
            _c_titre.colorer(C_VERT);
            _c_position.mettre(plat ? "À plat" : "Sur la tranche");
            char a[24], b[24];
            texte_angle(a, sizeof(a), _calibre_sx, true);
            if (plat) {
                texte_angle(b, sizeof(b), _calibre_sy, true);
                std::snprintf(t, sizeof(t), "Pente de la surface :\n%s gauche-droite\n%s haut-bas", a, b);
            } else {
                std::snprintf(t, sizeof(t), "Pente de la surface :\n%s", a);
            }
            _c_consigne.mettre(t);
            _c_etat.mettre("");
            return;
        }
        const bool etape2 = e.etape == nv::Etape::TOURNER || e.etape == nv::Etape::RELEVE_2;
        const bool releve = e.etape == nv::Etape::RELEVE_1 || e.etape == nv::Etape::RELEVE_2;
        const bool plat = nv::est_plat(e.etape_position);
        _c_titre.mettre(etape2 ? "Calibrage 2/2" : "Calibrage 1/2");
        _c_titre.colorer(C_BLANC);
        _c_position.mettre(plat ? "À plat" : "Sur la tranche");
        if (!etape2) {
            _c_consigne.mettre(plat ? "Pose la montre à plat, sans la bouger. Puis touche l'écran."
                                    : "Pose la montre sur ce côté, sans la bouger. Puis touche l'écran.");
        } else {
            _c_consigne.mettre(plat ? "Fais-lui faire un demi-tour sur place. Puis touche l'écran."
                                    : "Fais-lui faire un demi-tour sur place, sur ce même côté. Puis touche l'écran.");
        }
        if (releve) {
            _c_etat.mettre("Ne bouge pas…");
            _c_etat.colorer(C_BLANC);
            return;
        }
        const char *raison = "";
        switch (e.refus) {
        case nv::Refus::BOUGE: raison = "Refusé : la montre a bougé. Recommence."; break;
        case nv::Refus::POSITION_CHANGEE:
            raison = plat ? "Refusé : la montre n'est plus à plat. Recommence."
                          : "Refusé : la montre n'est plus sur le même côté. Recommence.";
            break;
        case nv::Refus::TROP_DECALE: raison = "Refusé : plus de 15°, la montre est mal posée. Recommence."; break;
        case nv::Refus::PAS_PRET: raison = "Refusé : pas encore de mesure. Recommence."; break;
        case nv::Refus::AUCUN: break;
        }
        _c_etat.mettre(raison);
        _c_etat.colorer(C_AMBRE);
    }

    void tour_niveau(const nv::Etat &e, int64_t maintenant)
    {
        montrer_mode(e.mode);
        const bool plat = e.mode == nv::Mode::PLAT;
        const float pire = plat ? std::fmax(std::fabs(e.pente_x), std::fabs(e.pente_y)) : std::fabs(e.tranche);
        const uint32_t c = couleur(e, pire);

        // Titre, avec le repère du zéro relatif tant qu'il s'applique.
        const int titre = (plat ? 0 : 1) + (e.relatif_ici ? 2 : 0);
        if (titre != _titre_aff) {
            _titre_aff = titre;
            static const char *const TITRES[] = {"À plat", "Sur la tranche", "À plat (zéro ici)", "Sur la tranche (zéro ici)"};
            _titre.mettre(TITRES[titre]);
            _titre.colorer(e.relatif_ici ? C_AMBRE : C_TEXTE);
        }

        // Bulle (à chaque tour, seulement si elle change de pixel ou de couleur).
        lv_obj_t *bulle = plat ? _bulle : _barre_bulle;
        int32_t x = 0, y = 0;
        if (plat) {
            float dx = 0, dy = 0;
            nv::bulle_plat(e.pente_x, e.pente_y, _course_plat, dx, dy, A0_DEG);
            x = CX + static_cast<int32_t>(std::lround(dx)) - R_BULLE;
            y = CY - static_cast<int32_t>(std::lround(dy)) - R_BULLE;
        } else {
            int ax = 1, ay = 0;
            nv::direction_bord(e.bord, ax, ay);
            const bool verticale = ay != 0;
            if (verticale != _barre_verticale) {
                placer_barre(verticale);
            }
            const float d = nv::decalage_bulle(e.tranche, _course_barre, A0_DEG);
            const int32_t cy = verticale ? BARRE_V_Y : BARRE_H_Y;
            const int32_t l = verticale ? BULLE_EP : BULLE_LONG, h = verticale ? BULLE_LONG : BULLE_EP;
            x = CX + static_cast<int32_t>(std::lround(d * ax)) - l / 2;
            y = cy - static_cast<int32_t>(std::lround(d * ay)) - h / 2;
        }
        if (x != _bulle_x || y != _bulle_y) {
            lv_obj_set_pos(bulle, x, y);
            _bulle_x = x;
            _bulle_y = y;
        }
        if (c != _bulle_couleur) {
            lv_obj_set_style_bg_color(bulle, lv_color_hex(c), LV_PART_MAIN);
            _bulle_couleur = c;
        }

        // Chiffres : 10 fois par seconde au plus.
        if (maintenant - _textes_us >= TEXTES_US) {
            _textes_us = maintenant;
            char t[40];
            if (plat) {
                if (e.pret) {
                    texte_angle(t, sizeof(t), e.pente_x, true);
                    _pente_x.mettre(t);
                    texte_angle(t, sizeof(t), e.pente_y, true);
                    _pente_y.mettre(t);
                    char a[24];
                    texte_angle(a, sizeof(a), e.inclinaison, false);
                    std::snprintf(t, sizeof(t), "Inclinaison %s", a);
                    _inclinaison.mettre(t);
                } else {
                    _pente_x.mettre("--");
                    _pente_y.mettre("--");
                    _inclinaison.mettre("Mesure...");
                }
                _pente_x.colorer(c);
                _pente_y.colorer(c);
            } else {
                if (e.pret) {
                    texte_angle(t, sizeof(t), e.tranche, true);
                    _angle.mettre(t);
                } else {
                    _angle.mettre("-");
                }
                _angle.colorer(c);
            }
            // Message après un appui, puis l'aide revient.
            const int m = s_message.exchange(AUCUN);
            if (m != AUCUN) {
                static const char *const MESSAGES[] = {"", "Zéro ici (pas gardé)", "Mesure absolue", "Refusé : la montre bouge"};
                _aide.mettre(MESSAGES[m]);
                _aide.colorer(m == RELATIF_BOUGE ? C_AMBRE : C_BLANC);
                _message_fin_us = maintenant + MESSAGE_US;
            } else if (_message_fin_us != 0 && maintenant >= _message_fin_us) {
                _message_fin_us = 0;
                _aide.mettre(AIDE);
                _aide.colorer(C_TEXTE);
            }
        }
    }

    bool _ouvert = false;
    bool _fermeture = false;
    lv_timer_t *_minuteur = nullptr;
    lv_obj_t *_racine = nullptr;
    lv_obj_t *_plat = nullptr;
    lv_obj_t *_tranche = nullptr;
    lv_obj_t *_calib = nullptr;
    lv_obj_t *_bulle = nullptr;
    lv_obj_t *_barre = nullptr;
    lv_obj_t *_barre_bulle = nullptr;
    lv_obj_t *_marques[2] = {nullptr, nullptr};
    Libelle _titre, _aide, _pente_x, _pente_y, _inclinaison, _angle;
    Libelle _c_titre, _c_position, _c_consigne, _c_etat;
    bool _barre_verticale = false;
    float _course_plat = 100.0f;
    float _course_barre = 100.0f;
    // Ce qui est affiché (pour ne toucher LVGL que si ça change).
    Vue _vue = VUE_NIVEAU;
    int _mode_aff = -1;
    int _titre_aff = -1;
    int32_t _bulle_x = INT32_MIN;
    int32_t _bulle_y = INT32_MIN;
    uint32_t _bulle_couleur = 0xFFFFFFFF;
    int64_t _textes_us = 0;
    int64_t _message_fin_us = 0;
    // Calibrage : événements déjà vus (fini ou refusé), « Calibré » montré jusqu'à _calibre_fin_us.
    uint32_t _evenements_vus = 0;
    int64_t _calibre_fin_us = 0;
    nv::Position _calibre_position = nv::Position::PLAT;
    float _calibre_sx = 0.0f, _calibre_sy = 0.0f;
    // Appui en cours.
    bool _appui_en_cours = false;
    bool _appui_long = false;
    int64_t _appui_debut_us = 0;
    int32_t _appui_x = 0;
    int32_t _appui_y = 0;
    nv::Activite _activite;
};

AppNiveau *s_app = nullptr;

const char *nom_mode(nv::Mode m)
{
    return m == nv::Mode::PLAT ? "plat" : "tranche";
}

const char *nom_bord(nv::Bord b)
{
    static const char *const NOMS[] = {"bas", "droite", "haut", "gauche"};
    return NOMS[static_cast<int>(b) & 3];
}

void ligne_trace(uint32_t t, const int32_t g[3], const nv::Etat &e)
{
    const float fx = static_cast<float>(g[0]), fy = static_cast<float>(g[1]), fz = static_cast<float>(g[2]);
    printf("NIVEAU t=%lu x=%ld y=%ld z=%ld n=%ld mode=%s", static_cast<unsigned long>(t), static_cast<long>(g[0]),
           static_cast<long>(g[1]), static_cast<long>(g[2]),
           static_cast<long>(std::lround(std::sqrt(fx * fx + fy * fy + fz * fz))), nom_mode(e.mode));
    if (e.mode == nv::Mode::PLAT) {
        printf(" pente_x=%+.2f pente_y=%+.2f inclinaison=%.2f brut_x=%+.2f brut_y=%+.2f", e.pente_x, e.pente_y,
               e.inclinaison, e.brut_x, e.brut_y);
    } else {
        printf(" bord=%s tranche=%+.2f brut=%+.2f", nom_bord(e.bord), e.tranche, e.brut_tranche);
    }
    printf("%s%s%s\n", e.calibre ? "" : " PAS_CALIBRE", e.de_niveau ? " NIVEAU" : "", e.bouge ? " BOUGE" : "");
}

// « niveau trace <n> » : n lignes, une toutes les 100 ms.
void trace(int n)
{
    const int64_t t0 = esp_timer_get_time();
    if (s_app != nullptr && s_app->en_marche()) {
        // Niveau ouvert : la tâche lit déjà le capteur ; on lit son dernier état.
        printf("NIVEAU trace : %d lignes (niveau ouvert ; t ms, pesanteur brute en mg, angles lisses en degres)\n", n);
        TickType_t reveil = xTaskGetTickCount();
        for (int i = 0; i < n; ++i) {
            vTaskDelayUntil(&reveil, pdMS_TO_TICKS(100));
            const int32_t g[3] = {s_brut[0].load(), s_brut[1].load(), s_brut[2].load()};
            ligne_trace(static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000), g, etat_calc());
        }
        printf("NIVEAU trace fin : %lu mesures, %lu ratees depuis l'ouverture\n",
               static_cast<unsigned long>(s_lectures.load()), static_cast<unsigned long>(s_ratees.load()));
        return;
    }
    if (!veille_ecran_allume()) {
        printf("ERREUR niveau trace : ecran eteint (commande « allumer » d'abord)\n");
        return;
    }
    const bool mis_ici = !geste_capteur_en_jeu();
    if (mis_ici && !geste_capteur_mode_jeu()) {
        printf("ERREUR niveau trace : capteur muet ou occupe\n");
        return;
    }
    // Niveau fermé : calcul à part, avec les calibrages gardés.
    nv::Niveau calc;
    nv::Calibrage cal[nv::NB_POSITIONS];
    lire_calibrages(cal);
    appliquer_calibrages(calc, cal);
    const geste::Axes axes = geste_axes();
    TickType_t reveil = xTaskGetTickCount();
    int lues = 0, ratees = 0;
    printf("NIVEAU trace : %d lignes (niveau ferme ; t ms, pesanteur brute en mg, angles lisses en degres)\n", n);
    for (int i = 0; i < n * 10; ++i) {
        vTaskDelayUntil(&reveil, pdMS_TO_TICKS(PERIODE_CAPTEUR_MS));
        int32_t c[3] = {0, 0, 0}, e[3] = {0, 0, 0};
        if (!geste_capteur_lire_jeu(c)) {
            if (!geste_capteur_en_jeu()) {
                printf("NIVEAU trace illisible (capteur repris par la veille ?)\n");
                break;
            }
            ++ratees;
            continue;
        }
        ++lues;
        geste::vers_ecran(axes, c, e);
        const uint32_t t = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
        calc.mesure(t, e[0], e[1], e[2]);
        if (i % 10 == 9) {
            ligne_trace(t, e, calc.etat());
        }
    }
    // Niveau fermé : capteur rendu (sauf si le niveau ou le jeu s'en sert entre-temps).
    if (mis_ici && (s_app == nullptr || !s_app->en_marche()) && !jeu_ouvert()) {
        geste_capteur_fin_jeu();
    }
    const nv::Etat e = calc.etat();
    printf("NIVEAU trace fin : %d mesures, %d ratees, %lu invalides, %lu recalages\n", lues, ratees,
           static_cast<unsigned long>(e.invalides), static_cast<unsigned long>(e.recalages));
}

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

} // namespace

esp_brookesia::systems::phone::App *appli_niveau()
{
    if (s_verrou == nullptr) {
        s_verrou = xSemaphoreCreateMutex();
    }
    if (s_app == nullptr) {
        s_app = new AppNiveau();
    }
    return s_app;
}

bool niveau_ouvert()
{
    return s_app != nullptr && s_app->ouvert();
}

bool niveau_fermer_si_ouvert()
{
    if (s_app != nullptr && s_app->ouvert()) {
        s_app->fermer();
        return true;
    }
    return false;
}

void niveau_lancer()
{
    lancer();
}

const char *nom_etape(nv::Etape e)
{
    switch (e) {
    case nv::Etape::AUCUNE: return "aucun";
    case nv::Etape::POSER: return "etape1";
    case nv::Etape::RELEVE_1: return "releve1";
    case nv::Etape::TOURNER: return "etape2";
    case nv::Etape::RELEVE_2: return "releve2";
    }
    return "?";
}

const char *nom_refus(nv::Refus r)
{
    switch (r) {
    case nv::Refus::AUCUN: return "aucun";
    case nv::Refus::BOUGE: return "bouge";
    case nv::Refus::POSITION_CHANGEE: return "position_changee";
    case nv::Refus::TROP_DECALE: return "plus_de_15_degres";
    case nv::Refus::PAS_PRET: return "aucune_mesure";
    }
    return "?";
}

// « cal_plat=-0.80,-3.20 cal_bas=non … » (calibrages en cours d'usage si ouvert, sinon gardés en NVS).
void imprimer_calibrages(const nv::Calibrage cal[nv::NB_POSITIONS])
{
    for (int i = 0; i < nv::NB_POSITIONS; ++i) {
        printf(" cal_%s=", nom_position(static_cast<nv::Position>(i)));
        if (!cal[i].fait) {
            printf("non");
        } else if (i == 0) {
            printf("%+.2f,%+.2f", cal[i].a, cal[i].b);
        } else {
            printf("%+.2f", cal[i].a);
        }
    }
}

bool niveau_en_marche(const char *commande)
{
    if (s_app == nullptr || !s_app->en_marche()) {
        printf("ERREUR niveau %s : niveau ferme (« ouvrir niveau » d'abord)\n", commande);
        return false;
    }
    return true;
}

void niveau_commande(const char *arg)
{
    if (s_verrou == nullptr) {
        printf("ERREUR niveau : application non installee\n");
        return;
    }
    if (arg == nullptr || arg[0] == '\0' || std::strcmp(arg, "etat") == 0) {
        const bool ouvert = niveau_ouvert();
        nv::Etat e;
        nv::Calibrage cal[nv::NB_POSITIONS];
        if (ouvert && xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            e = s_calc.etat();
            for (int i = 0; i < nv::NB_POSITIONS; ++i) cal[i] = s_calc.calibrage(static_cast<nv::Position>(i));
            xSemaphoreGive(s_verrou);
        } else {
            e = etat_calc();
            lire_calibrages(cal);
        }
        printf("NIVEAU ouvert=%s%s", ouvert ? "oui" : "non", (ouvert && !s_app->en_marche()) ? " (pause)" : "");
        if (ouvert) {
            static const char *const VUES[] = {"niveau", "calibrage", "calibre"};
            printf(" ecran=%s pret=%s mode=%s bord=%s calibre=%s pente_x=%+.2f pente_y=%+.2f inclinaison=%.2f tranche=%+.2f "
                   "brut_x=%+.2f brut_y=%+.2f brut_tranche=%+.2f de_niveau=%s bouge=%s g=%.0f,%.0f,%.0f",
                   VUES[s_vue.load() % 3], e.pret ? "oui" : "non", nom_mode(e.mode),
                   e.mode == nv::Mode::TRANCHE ? nom_bord(e.bord) : "-", e.calibre ? "oui" : "non", e.pente_x, e.pente_y,
                   e.inclinaison, e.tranche, e.brut_x, e.brut_y, e.brut_tranche, e.de_niveau ? "oui" : "non",
                   e.bouge ? "oui" : "non", e.gx, e.gy, e.gz);
        }
        imprimer_calibrages(cal);
        if (ouvert) {
            printf(" calibrage=%s", nom_etape(e.etape));
            if (e.etape != nv::Etape::AUCUNE) {
                printf(" calibrage_position=%s calibrage_propose=%s releve_ms=%lu", nom_position(e.etape_position),
                       e.etape_auto ? "oui" : "non", static_cast<unsigned long>(e.releve_ms));
            }
            printf(" refus=%s", nom_refus(e.refus));
            if (e.fini) {
                printf(" dernier=%s surface=%+.2f,%+.2f", nom_position(e.fini_position), e.surface_x, e.surface_y);
            }
            if (e.relatif) {
                printf(" zero_relatif=%s(%s:%+.2f,%+.2f,%+.2f)", e.relatif_ici ? "applique" : "autre_position",
                       nom_position(e.relatif_position), e.relatif_x, e.relatif_y, e.relatif_t);
            } else {
                printf(" zero_relatif=non");
            }
        }
        printf(" mesures=%lu ratees=%lu invalides=%lu recalages=%lu capteur=%s\n", static_cast<unsigned long>(s_lectures.load()),
               static_cast<unsigned long>(s_ratees.load()), static_cast<unsigned long>(e.invalides),
               static_cast<unsigned long>(e.recalages),
               geste_capteur_en_jeu() ? "mesure" : (geste_capteur_actif() ? "reveil" : "arret"));
        return;
    }
    if (std::strcmp(arg, "calibrer 0") == 0) {
        // Retour au premier lancement : NON_CALIBRE écrit pour chaque position (rien d'effacé).
        oublier_calibrages_nvs();
        if (niveau_ouvert() && xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            s_calc.oublier_calibrages();
            s_calc.calibrer_annuler();
            xSemaphoreGive(s_verrou);
        }
        ESP_LOGI(TAG, "Calibrages oubliés (premier lancement)");
        printf("OK niveau calibrer 0 (aucune position calibree ; calibrage propose a l'ouverture)\n");
        return;
    }
    if (std::strcmp(arg, "calibrer") == 0) {
        if (!niveau_en_marche("calibrer")) {
            return;
        }
        commencer_calibrage(false);
        const nv::Etat e = etat_calc();
        printf("OK niveau calibrer : etape 1 (%s) ; « niveau etape » ou un appui pour le releve 1\n", nom_position(e.position));
        return;
    }
    if (std::strcmp(arg, "etape") == 0) {
        if (!niveau_en_marche("etape")) {
            return;
        }
        if (s_vue.load() == VUE_CALIBRE) {
            printf("ERREUR niveau etape : « Calibre » a l'ecran (calibrage fini)\n");
            return;
        }
        nv::Etat e;
        if (faire_etape(&e)) {
            printf("OK niveau etape : releve %d commence (%s), 0,5 s d'attente puis 1 s immobile\n",
                   e.etape == nv::Etape::RELEVE_1 ? 1 : 2, nom_position(e.etape_position));
        } else if (e.etape == nv::Etape::AUCUNE) {
            printf("ERREUR niveau etape : pas de calibrage en cours (« niveau calibrer »)\n");
        } else if (e.etape == nv::Etape::RELEVE_1 || e.etape == nv::Etape::RELEVE_2) {
            printf("ERREUR niveau etape : releve deja en cours\n");
        } else {
            printf("ERREUR niveau etape refuse : %s\n", nom_refus(e.refus));
        }
        return;
    }
    if (std::strcmp(arg, "zero 0") == 0) {
        if (xSemaphoreTake(s_verrou, portMAX_DELAY) == pdTRUE) {
            const bool actif = s_calc.etat().relatif;
            s_calc.annuler_relatif();
            xSemaphoreGive(s_verrou);
            if (actif) s_message.store(RELATIF_ANNULE);
        }
        printf("OK niveau zero 0 (mesure absolue)\n");
        return;
    }
    if (std::strcmp(arg, "zero") == 0) {
        if (!niveau_en_marche("zero")) {
            return;
        }
        if (s_vue.load() != VUE_NIVEAU) {
            printf("ERREUR niveau zero : calibrage a l'ecran\n");
            return;
        }
        const Message m = basculer_relatif();
        const nv::Etat e = etat_calc();
        if (m == RELATIF_PRIS) {
            printf("OK niveau zero : zero relatif ici (%s : %+.2f,%+.2f,%+.2f), pas garde\n", nom_position(e.relatif_position),
                   e.relatif_x, e.relatif_y, e.relatif_t);
        } else if (m == RELATIF_ANNULE) {
            printf("OK niveau zero : mesure absolue\n");
        } else {
            printf("ERREUR niveau zero refuse : la montre bouge ou aucune mesure\n");
        }
        return;
    }
    if (std::strncmp(arg, "trace", 5) == 0) {
        const int n = std::atoi(arg + 5);
        if (n < 1 || n > 3000) {
            printf("ERREUR niveau trace <n> (1 a 3000 lignes, une toutes les 100 ms)\n");
            return;
        }
        trace(n);
        return;
    }
    printf("ERREUR niveau [etat]|calibrer|etape|calibrer 0|zero|zero 0|trace <n>\n");
}

} // namespace montre
