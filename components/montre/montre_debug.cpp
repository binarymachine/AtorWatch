/*
 * Outil de contrôle par le câble USB (port USB-Serial/JTAG).
 * Une commande par ligne (voir « aide ») :
 *   etat              état de la montre (écran, batterie, heure…)
 *   capture           image de l'écran (RLE + base64, lue par tools/capture.py)
 *   style noir|lcd    style du cadran
 *   page heure|applis cadran ou écran des applications
 *   batterie          ouvre le détail de la batterie
 *   eteindre|allumer  écran
 *   garder 1|0        garder l'écran allumé (pour les essais)
 *   aldo2 1|0         essai : couper l'alimentation de l'écran quand il est éteint
 *   essai_ls <s>      essai : veille légère forcée pendant <s> secondes (coupe l'USB)
 *   pmu               registres de l'AXP2101 (lecture seule)
 *   atorspeed …       info, regime <n>|reel, etat <nom>|reel, toucher,
 *                     seuil <n>, max <n>, defaut, oublier, filtre <texte>|aucun,
 *                     trou <ms> [muet] (trou simulé) ; « info » donne les trames manquées
 *   reveil [tapoter|poignet|bouton] Réglage « Réveil » (double|jamais acceptés aussi)
 *   geste …           Geste du poignet (capteur, mesures, simulation, seuils ; montre_geste.cpp)
 *   contact <ms> [<pause> <ms>…]    Doigt virtuel écran éteint (ex. « contact 150 150 150 »)
 *   contact_glisse <ms> <dx>        Contact qui glisse de dx points, écran éteint
 *   batterie_journal | batterie_hist   Ligne « Batterie : … » maintenant, ou 24 h de mesures
 *   pm | veille       Verrous d'énergie ; part du temps en veille légère
 *   sommeil [marche [<min>]|<min>|arret]  Sommeil profond après <min> écran éteint : ESSAI seulement
 *                     (plus de sommeil profond automatique) : en mémoire, rien en NVS, arrêt au
 *                     prochain démarrage ; <min> de 1 à 240 ; 0 ou « arret » : arrêt
 *   essai_profond <s> [ls] Sommeil profond tout de suite, réveil par la minuterie après <s> s (ls : avec la
 *                     veille légère active avant, comme sur batterie)
 *   wifi_jour [0|1|maintenant]  Heure par Internet chaque jour vers 4 h
 *   style_essai <n>|-1  Cadran n (0 à 6) montré sans être gardé ; -1 : celui gardé
 *   diag | taches     Registres de sommeil (tactile, son, capteur, AXP2101) et
 *                     statistiques des veilles légères ; tâches et temps de calcul
 *   eco [broches|rails|tactile 0|1|defaut]  Économies écran éteint, une par une
 *   cycles [n] | te   N cycles éteindre / rallumer vérifiés ; signal TE de l'écran
 *   ouvrir jeu        ouvre « Un petit bond » (course à obstacles)
 *   jeu [etat]|seuil <mg>|trace <n>|sauter|demo 1|0|record 0   « Un petit bond » (montre_jeu.cpp)
 *   ouvrir niveau     ouvre le niveau à bulle
 *   niveau [etat]|calibrer|etape|calibrer 0|zero|zero 0|trace <n>   niveau à bulle
 *                     (montre_niveau.cpp) : calibrer = calibrage guidé de la position en cours,
 *                     etape = ce que fait un appui pendant le calibrage (relevé 1 ou 2), calibrer 0 =
 *                     oublier tous les calibrages, zero = zéro relatif / mesure absolue (pas gardé)
 *   ouvrir briques    ouvre le casse-briques
 *   briques [etat]|demo 1|0|course <degrés>|inverse 1|0|lancer|record 0|trace <n>
 *                     casse-briques (montre_briques.cpp) : course = écart d'inclinaison au neutre qui
 *                     envoie la raquette au bord (6 à 45°, gardée), inverse = sens retourné (gardé),
 *                     lancer = comme un appui, trace = n lignes toutes les 100 ms (angle, neutre,
 *                     commande, raquette)
 *   ouvrir course     ouvre la course en voiture
 *   course [etat]|demo 1|0|inclinaison <degrés>|inverse 1|0|lancer|record 0|trace <n>
 *                     course en voiture (montre_course.cpp) : inclinaison = écart au neutre qui envoie
 *                     la Clio au bord de la route (6 à 45°, gardée), inverse = sens retourné (gardé),
 *                     lancer = comme un appui, demo = pilote automatique, trace = n lignes toutes les
 *                     100 ms (angle, neutre, commande, position de la Clio)
 * Un autre composant peut ajouter ses commandes (debug_ajouter_commande).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "soc/gpio_struct.h"
#include <initializer_list>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "system_status.hpp"
#include "esp_bt.h"
#include "esp_wifi.h"
#include "esp_app_desc.h"
#include "montre_geste.hpp"

namespace montre {

namespace {

constexpr char TAG[] = "montre_debug";

lv_display_t *s_display = nullptr;
uint16_t *s_image = nullptr;          // copie de l'écran (RGB565), en PSRAM
// 0 = rien ; 1 = demandée (écran invalidé) ; 2 = image en cours de copie ; 3 = finie.
// La tâche LVGL dessine elle-même l'écran : on n'appelle pas lv_refr_now depuis
// une autre tâche (l'attente de fin d'envoi à l'écran est faite pour la tâche LVGL).
volatile int s_capture_etape = 0;

void sur_rendu(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_REFR_START && s_capture_etape == 1) {
        s_capture_etape = 2;
    } else if (lv_event_get_code(e) == LV_EVENT_REFR_READY && s_capture_etape == 2) {
        s_capture_etape = 3;
    }
}

void sur_flush(lv_event_t *e)
{
    if (s_capture_etape != 2 || s_image == nullptr) {
        return;
    }
    const lv_area_t *zone = static_cast<const lv_area_t *>(lv_event_get_param(e));
    lv_draw_buf_t *buf = lv_display_get_buf_active(s_display);
    if (zone == nullptr || buf == nullptr) {
        return;
    }
    const int32_t largeur = lv_area_get_width(zone);
    const uint32_t pas = buf->header.stride != 0 ? buf->header.stride : largeur * 2;
    for (int32_t y = zone->y1; y <= zone->y2; ++y) {
        if (y < 0 || y >= BSP_LCD_V_RES) {
            continue;
        }
        const uint8_t *ligne = buf->data + (y - zone->y1) * pas;
        for (int32_t x = zone->x1; x <= zone->x2; ++x) {
            if (x < 0 || x >= BSP_LCD_H_RES) {
                continue;
            }
            uint16_t px;
            std::memcpy(&px, ligne + (x - zone->x1) * 2, 2);
            s_image[y * BSP_LCD_H_RES + x] = px;
        }
    }
}

// Toucher virtuel (essais des gestes sans doigt) : de (x0, y0) à (x1, y1) en n lectures.
lv_indev_t *s_doigt = nullptr;
volatile int s_doigt_pas = -1;   // -1 = levé
int s_doigt_n = 1;
int32_t s_doigt_x0, s_doigt_y0, s_doigt_x1, s_doigt_y1;

void lire_doigt(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    const int pas = s_doigt_pas;
    if (pas < 0) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    const int n = s_doigt_n;
    data->point.x = s_doigt_x0 + (s_doigt_x1 - s_doigt_x0) * pas / n;
    data->point.y = s_doigt_y0 + (s_doigt_y1 - s_doigt_y0) * pas / n;
    data->state = LV_INDEV_STATE_PRESSED;
    if (pas >= n) {
        s_doigt_pas = -2;          // dernière lecture appuyée, puis levé
    } else {
        s_doigt_pas = pas + 1;
    }
}

void doigt(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int lectures)
{
    if (s_doigt == nullptr) {
        printf("ERREUR toucher virtuel absent\n");
        return;
    }
    s_doigt_x0 = x0;
    s_doigt_y0 = y0;
    s_doigt_x1 = x1;
    s_doigt_y1 = y1;
    s_doigt_n = lectures < 1 ? 1 : lectures;
    s_doigt_pas = 0;
    for (int i = 0; i < 400 && s_doigt_pas != -2; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    vTaskDelay(pdMS_TO_TICKS(60));
    s_doigt_pas = -1;
}

// Position des icônes sur la 1re page des applications (vérifiée sur capture).
constexpr int32_t ICONE_Y = 120;
constexpr int32_t ICONE_CADRANS_X = 205;
constexpr int32_t ICONE_ATORSPEED_X = 340;    // 3e icône (1re rangée)
constexpr int32_t ICONE_ATORSPEED_Y = 120;

// Commandes ajoutées par d'autres composants.
struct CommandeAjoutee {
    const char *nom;
    void (*f)(const char *arg);
    const char *aide;
};
CommandeAjoutee s_ajoutees[4] = {};
int s_nb_ajoutees = 0;
esp_log_level_t s_niveau_avant_muet = ESP_LOG_INFO;
bool s_muet = false;

const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Sortie base64 par lignes de 76 caractères.
struct Sortie {
    uint8_t reste[3];
    int n = 0;
    char ligne[80];
    int col = 0;
    size_t total = 0;

    void octet(uint8_t o)
    {
        reste[n++] = o;
        total++;
        if (n == 3) {
            bloc(3);
        }
    }
    void bloc(int k)
    {
        const uint32_t v = (reste[0] << 16) | ((k > 1 ? reste[1] : 0) << 8) | (k > 2 ? reste[2] : 0);
        ligne[col++] = B64[(v >> 18) & 63];
        ligne[col++] = B64[(v >> 12) & 63];
        ligne[col++] = k > 1 ? B64[(v >> 6) & 63] : '=';
        ligne[col++] = k > 2 ? B64[v & 63] : '=';
        n = 0;
        if (col >= 76) {
            vider();
        }
    }
    void vider()
    {
        if (col > 0) {
            ligne[col++] = '\n';
            fwrite(ligne, 1, col, stdout);
            col = 0;
        }
    }
    void fin()
    {
        if (n > 0) {
            bloc(n);
        }
        vider();
    }
};

void capture()
{
    if (s_image == nullptr) {
        s_image = static_cast<uint16_t *>(
            heap_caps_malloc(BSP_LCD_H_RES * BSP_LCD_V_RES * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (s_image == nullptr) {
            printf("ERREUR capture : mémoire\n");
            return;
        }
    }
    std::memset(s_image, 0, BSP_LCD_H_RES * BSP_LCD_V_RES * 2);
    if (!veille_ecran_allume()) {
        printf("ERREUR capture : écran éteint (commande « allumer »)\n");
        return;
    }
    if (!bsp_display_lock(2000)) {
        printf("ERREUR capture : LVGL occupé\n");
        return;
    }
    s_capture_etape = 1;
    lv_obj_invalidate(lv_display_get_screen_active(s_display));
    bsp_display_unlock();
    for (int i = 0; i < 300 && s_capture_etape != 3; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    const bool finie = s_capture_etape == 3;
    s_capture_etape = 0;
    if (!finie) {
        printf("ERREUR capture : l'écran n'a pas été redessiné\n");
        return;
    }

    // RLE : (nombre sur 2 octets, pixel RGB565 sur 2 octets), petit-boutiste.
    const int nb = BSP_LCD_H_RES * BSP_LCD_V_RES;
    flockfile(stdout);
    esp_log_level_t ancien = esp_log_level_get("*");
    esp_log_level_set("*", ESP_LOG_NONE);
    printf("\n=== CAPTURE %d %d RLE565 ===\n", BSP_LCD_H_RES, BSP_LCD_V_RES);
    Sortie out;
    int i = 0;
    while (i < nb) {
        const uint16_t px = s_image[i];
        int n = 1;
        while (i + n < nb && n < 65535 && s_image[i + n] == px) {
            ++n;
        }
        out.octet(n & 0xFF);
        out.octet(n >> 8);
        out.octet(px & 0xFF);
        out.octet(px >> 8);
        i += n;
    }
    out.fin();
    printf("=== FIN CAPTURE %u ===\n", static_cast<unsigned>(out.total));
    fflush(stdout);
    esp_log_level_set("*", ancien);
    funlockfile(stdout);
}

void etat()
{
    brookesia::system_status::Snapshot s = {};
    const bool ok = brookesia::system_status::get_snapshot(s);
    const time_t maintenant = time(nullptr);
    struct tm t = {};
    localtime_r(&maintenant, &t);
    char heure[32];
    strftime(heure, sizeof(heure), "%Y-%m-%d %H:%M:%S", &t);
    int page = -2;
    bool lcd = false;
    const char *nom_style = "?";
    bool detail = false;
    if (bsp_display_lock(500)) {
        page = cadran_page_courante();
        detail = cadran_detail_visible();
        lcd = style() == Style::LCD;
        nom_style = cadran_style_nom(style());
        bsp_display_unlock();
    }
    printf("ETAT version=%s detail_batterie=%d\n", esp_app_get_description()->version, detail ? 1 : 0);
    printf("ETAT ecran=%s cadran=%s style=%s extinction=%lus reveils=%lu\n",
           veille_ecran_allume() ? "allume" : "eteint", page == 0 ? "heure" : (page == -1 ? "applis" : "?"),
           nom_style, static_cast<unsigned long>(extinction_s()),
           static_cast<unsigned long>(veille_reveils()));
    {
        // Réveils du jour, réglage « Réveil » et geste du poignet.
        static const char *const MODES[] = {"tapoter", "poignet", "bouton"};
        const ReveilsJour r = veille_reveils_jour();
        const uint8_t m = reveil_mode();
        printf("ETAT reveil=%s reveils_jour boutons=%lu ecran=%lu ignores=%lu geste=%lu gestes_ignores=%lu\n",
               m < 3 ? MODES[m] : "?", static_cast<unsigned long>(r.bouton), static_cast<unsigned long>(r.ecran),
               static_cast<unsigned long>(r.ignores), static_cast<unsigned long>(r.geste),
               static_cast<unsigned long>(r.gestes_ignores));
    }
    printf("ETAT heure=%s source=%d (0 aucune, 1 RTC, 2 Internet, 3 USB)\n", heure, temps_source());
    {
        // Plus de redémarrage chaque nuit, donc plus de relecture de la RTC : écart mesuré ici.
        int64_t ecart = 0;
        if (temps_ecart_rtc_s(ecart)) {
            printf("ETAT ecart_rtc=%llds (heure du processeur moins celle de la RTC, a la seconde pres)\n",
                   static_cast<long long>(ecart));
        } else {
            printf("ETAT ecart_rtc=illisible\n");
        }
        // Remises à l'heure sur la RTC faites aux rallumages de l'écran.
        uint32_t verifs = 0, corrections = 0;
        int64_t dernier = 0;
        temps_recalage_infos(verifs, corrections, dernier);
        printf("ETAT heure_recalee verifications=%lu corrections=%lu dernier_ecart=%llds (au rallumage, 1 fois/min au plus)\n",
               static_cast<unsigned long>(verifs), static_cast<unsigned long>(corrections), static_cast<long long>(dernier));
    }
    if (ok) {
        printf("ETAT batterie valide=%d presente=%d pourcent=%d tension=%dmV usb=%d etat_charge=%u etat_alim=%u recharge_rapide=%d\n",
               s.battery_valid, s.battery_present, s.battery_percent, s.battery_voltage_mv, s.vbus_present,
               s.charger_status, static_cast<unsigned>(s.battery_power_state),
               brookesia::system_status::fast_charge() ? 1 : 0);
        int bons = 0, mauvais = 0;
        brookesia::system_status::gauge_checks(bons, mauvais);
        printf("ETAT jauge=%d tension_pourcent=%d tension_repos=%dmV source=%s controles_bons=%d controles_mauvais=%d\n",
               s.battery_gauge_percent, s.battery_voltage_percent, s.battery_rest_mv,
               s.battery_source == 1 ? "tension" : "jauge", bons, mauvais);
        printf("ETAT wifi actif=%d connecte=%d rssi=%d\n", s.wifi_enabled, s.wifi_connected, s.wifi_rssi);
        // Veille légère, sommeil profond, mise à l'heure de la nuit.
        const VeilleInfos v = veille_infos();
        printf("ETAT veille legere=%d%% sorties_s=%.2f (depuis la mesure precedente) ecran_eteint_depuis=%lds "
               "dernier_reveil=\"%s\" (%lu ms)\n", v.veille_pourcent, static_cast<double>(v.sorties_s),
               static_cast<long>(v.eteint_depuis_s), v.derniere_cause, static_cast<unsigned long>(v.delai_allumage_ms));
        // « marche » n'existe plus que pendant un essai « sommeil marche » (jamais tout seul).
        printf("ETAT sommeil_profond=%s delai=%lumin heure_internet_jour=%d (en cours %d) sommeils_profonds=%lu demarrage=\"%s\"\n",
               v.sommeil_actif ? "marche(essai)" : "arret", static_cast<unsigned long>(v.sommeil_delai_min), v.wifi_jour,
               v.wifi_jour_en_cours,
               static_cast<unsigned long>(v.sommeils_profonds), v.demarrage);
    } else {
        printf("ETAT batterie indisponible\n");
    }
    printf("ETAT memoire interne=%u psram=%u\n",
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

void pmu()
{
    // Lecture seule : rien n'est écrit dans le circuit d'alimentation.
    static const uint8_t debuts[] = {0x00, 0x10, 0x18, 0x20, 0x60, 0x80, 0x90};
    for (uint8_t d : debuts) {
        uint8_t v[16] = {};
        if (brookesia::system_status::read_pmu_registers(d, v, sizeof(v)) == ESP_OK) {
            printf("PMU %02X:", d);
            for (uint8_t x : v) {
                printf(" %02X", x);
            }
            printf("\n");
        } else {
            printf("PMU %02X: lecture impossible\n", d);
        }
    }
}

// Liste des tâches et part du temps de calcul de chacune depuis l'appel précédent.
void taches()
{
#if CONFIG_FREERTOS_USE_TRACE_FACILITY && CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    constexpr int MAX = 48;
    static TaskStatus_t *t = nullptr;
    static struct { TaskHandle_t h; configRUN_TIME_COUNTER_TYPE avant; } prec[MAX];
    static int nb_prec = 0;
    static configRUN_TIME_COUNTER_TYPE total_avant = 0;
    if (t == nullptr) {
        t = static_cast<TaskStatus_t *>(heap_caps_malloc(sizeof(TaskStatus_t) * MAX, MALLOC_CAP_SPIRAM));
        if (t == nullptr) {
            printf("ERREUR taches : memoire\n");
            return;
        }
    }
    configRUN_TIME_COUNTER_TYPE total = 0;
    const UBaseType_t n = uxTaskGetSystemState(t, MAX, &total);
    const configRUN_TIME_COUNTER_TYPE duree = total - total_avant;
    static const char ETATS[] = "XRBSD?";
    for (UBaseType_t i = 0; i < n; ++i) {
        configRUN_TIME_COUNTER_TYPE avant = 0;
        for (int k = 0; k < nb_prec; ++k) {
            if (prec[k].h == t[i].xHandle) {
                avant = prec[k].avant;
            }
        }
        const configRUN_TIME_COUNTER_TYPE d = t[i].ulRunTimeCounter - avant;
        printf("TACHE %-16s etat=%c prio=%2u temps=%llu us (%.3f %%)\n", t[i].pcTaskName,
               ETATS[t[i].eCurrentState < 5 ? t[i].eCurrentState : 5], static_cast<unsigned>(t[i].uxCurrentPriority),
               static_cast<unsigned long long>(d),
               duree > 0 ? 100.0 * static_cast<double>(d) / static_cast<double>(duree) : 0.0);
    }
    nb_prec = 0;
    for (UBaseType_t i = 0; i < n && nb_prec < MAX; ++i) {
        prec[nb_prec].h = t[i].xHandle;
        prec[nb_prec].avant = t[i].ulRunTimeCounter;
        ++nb_prec;
    }
    total_avant = total;
    printf("TACHES %u, periode %llu us\n", static_cast<unsigned>(n), static_cast<unsigned long long>(duree));
#else
    printf("ERREUR taches : CONFIG_FREERTOS_USE_TRACE_FACILITY et GENERATE_RUN_TIME_STATS absents\n");
#endif
}

void avec_lvgl(void (*f)())
{
    if (bsp_display_lock(1000)) {
        f();
        lv_display_trigger_activity(s_display);
        bsp_display_unlock();
    } else {
        printf("ERREUR : LVGL occupé\n");
    }
}

// Commandes d'AtorSpeed (simulation sans Bluetooth, réglages, essais).
void atorspeed_commande(const char *arg)
{
    static const char *const ETATS[] = {"arret", "recherche", "connexion", "contact", "lecture", "perdu", "occupe"};
    const auto debut = [&](const char *c) { return std::strncmp(arg, c, std::strlen(c)) == 0; };
    char t[768];
    if (std::strcmp(arg, "info") == 0) {
        atorspeed_etat(t, sizeof(t));
        printf("%s\n", t);
        return;
    }
    static int sim_regime = -1, sim_etat = -1;
    if (debut("regime ")) {
        sim_regime = std::strcmp(arg + 7, "reel") == 0 ? -1 : std::atoi(arg + 7);
        atorspeed_simuler(sim_regime, sim_etat);
    } else if (debut("etat ")) {
        sim_etat = -1;
        for (int i = 0; i < 7; ++i) {
            if (std::strcmp(arg + 5, ETATS[i]) == 0) {
                sim_etat = i;
            }
        }
        atorspeed_simuler(sim_regime, sim_etat);
    } else if (std::strcmp(arg, "toucher") == 0) {
        avec_lvgl([] { atorspeed_toucher(); });
    } else if (debut("seuil ")) {
        static int s;
        s = std::atoi(arg + 6);
        avec_lvgl([] { atorspeed_regler(s, -1); });
    } else if (debut("max ")) {
        static int m;
        m = std::atoi(arg + 4);
        avec_lvgl([] { atorspeed_regler(-1, m); });
    } else if (std::strcmp(arg, "defaut") == 0) {
        avec_lvgl([] { atorspeed_regler(-1, 5000); atorspeed_regler(3500, -1); });
    } else if (debut("trou ")) {
        // Trou simulé pendant « atorspeed regime <n> » : « trou 100 » = une trame manquée (NO DATA),
        // « trou 3000 » = 3 s ; « trou <ms> muet » : aucune réponse du module.
        const int ms = std::atoi(arg + 5);
        const bool muet = std::strstr(arg, "muet") != nullptr;
        if (ms <= 0 || !atorspeed_simuler_trou(static_cast<uint32_t>(ms), muet)) {
            printf("ERREUR atorspeed trou <ms> [muet] : 1 a 60000 ms, pendant « atorspeed regime <n> » (AtorSpeed ouverte)\n");
            return;
        }
    } else if (debut("amplitude ")) {
        atorspeed_amplitude(std::atoi(arg + 10));
    } else if (std::strcmp(arg, "oublier") == 0) {
        obd_oublier_module();
    } else if (debut("filtre ")) {
        obd_filtre(std::strcmp(arg + 7, "aucun") == 0 ? "" : arg + 7);
    } else {
        printf("ERREUR atorspeed : info|regime <n>|reel|etat <nom>|reel|trou <ms> [muet]|toucher|seuil <n>|max <n>|defaut|amplitude <n>|oublier|filtre <texte>|aucun\n");
        return;
    }
    atorspeed_etat(t, sizeof(t));
    printf("OK %s\n", t);
}

void executer(char *ligne)
{
    char *arg = std::strchr(ligne, ' ');
    if (arg != nullptr) {
        *arg++ = '\0';
        while (*arg == ' ') {
            ++arg;
        }
    }
    const auto est = [&](const char *c) { return std::strcmp(ligne, c) == 0; };
    const auto arg_est = [&](const char *c) { return arg != nullptr && std::strcmp(arg, c) == 0; };

    for (int i = 0; i < s_nb_ajoutees; ++i) {
        if (est(s_ajoutees[i].nom)) {
            s_ajoutees[i].f(arg != nullptr ? arg : "");
            fflush(stdout);
            return;
        }
    }
    if (est("aide")) {
        for (int i = 0; i < s_nb_ajoutees; ++i) {
            printf("%s %s\n", s_ajoutees[i].nom, s_ajoutees[i].aide);
        }
        printf("Commandes : etat, capture, style noir|lcd, page heure|applis, batterie, eteindre, allumer, "
               "garder 1|0, aldo2 1|0, essai_ls <secondes>, pmu, heure <secondes depuis 1970>, heure_decaler <s> (essai), simuler_batterie <pourcent>|-1, ouvrir cadrans|atorspeed|jeu|niveau|briques|course, jeu [etat]|seuil <mg>|trace <n>|sauter|demo 1|0|record 0, niveau [etat]|calibrer|etape|calibrer 0|zero|zero 0|trace <n>, briques [etat]|demo 1|0|course <degres>|inverse 1|0|lancer|record 0|trace <n>, course [etat]|demo 1|0|inclinaison <degres>|inverse 1|0|lancer|record 0|trace <n>, atorspeed info|regime <n>|reel|etat <nom>|reel|trou <ms> [muet]|toucher|seuil <n>|max <n>|defaut|amplitude <n>|oublier|filtre <texte>|aucun, toucher x y [ms], glisser gauche|droite|x0 y0 x1 y1, reveil [tapoter|poignet|bouton], geste [etat|lire [n]|simuler oui|non|deja|seuils ...|axes a,b,c|broche 1|2|hiberner 0|1], contact <ms> [<pause> <ms>...], contact_glisse <ms> <dx>, batterie_journal, batterie_hist, pm, veille, sommeil [marche [<min>]|<min>|arret] (essai), essai_profond <s> [ls], wifi_jour [0|1|maintenant], diag, taches, eco [broches|rails|tactile 0|1|defaut], cycles [n], te, redemarrer\n");
    } else if (est("etat")) {
        etat();
    } else if (est("capture")) {
        capture();
    } else if (est("style") && arg != nullptr) {
        static Style voulu;
        voulu = arg_est("lcd") ? Style::LCD : (arg_est("noir") ? Style::NOIR : static_cast<Style>(std::atoi(arg)));
        avec_lvgl([] { definir_style(voulu); });
        printf("OK style\n");
    } else if (est("style_essai") && arg != nullptr) {
        // Style montré sans être gardé (le choix de l'utilisateur n'est pas touché).
        static Style essai;
        essai = static_cast<Style>(std::atoi(arg) < 0 ? 255 : std::atoi(arg));   // -1 : style gardé
        avec_lvgl([] { essayer_style(essai); });
        printf("OK style_essai\n");
    } else if (est("page") && (arg_est("heure") || arg_est("applis"))) {
        if (arg_est("heure")) {
            avec_lvgl([] { cadran_page(0); });
        } else {
            avec_lvgl([] { cadran_page(1); });
        }
        printf("OK page\n");
    } else if (est("batterie")) {
        avec_lvgl([] { cadran_afficher(); cadran_detail_batterie(); });
        printf("OK batterie\n");
    } else if (est("reveil")) {
        // Trois choix exclusifs (« double » et « jamais » de la version 2 restent acceptés).
        if (arg_est("tapoter") || arg_est("double")) {
            definir_reveil_mode(static_cast<uint8_t>(Reveil::TAPOTER));
        } else if (arg_est("poignet")) {
            definir_reveil_mode(static_cast<uint8_t>(Reveil::POIGNET));
        } else if (arg_est("bouton") || arg_est("jamais")) {
            definir_reveil_mode(static_cast<uint8_t>(Reveil::BOUTON));
        } else if (arg != nullptr) {
            printf("ERREUR reveil tapoter|poignet|bouton\n");
        }
        static const char *const MODES[] = {"tapoter", "poignet", "bouton"};
        const ReveilsJour r = veille_reveils_jour();
        const uint8_t m = reveil_mode();
        printf("OK reveil %s ; reveils du jour : boutons %lu, ecran %lu, contacts ignores %lu, geste %lu, "
               "gestes ignores %lu ; ecran %s\n", m < 3 ? MODES[m] : "?", static_cast<unsigned long>(r.bouton),
               static_cast<unsigned long>(r.ecran), static_cast<unsigned long>(r.ignores),
               static_cast<unsigned long>(r.geste), static_cast<unsigned long>(r.gestes_ignores),
               veille_ecran_allume() ? "allume" : "eteint");
    } else if (est("geste")) {
        // Geste du poignet (montre_geste.cpp).
        geste_commande(arg != nullptr ? arg : "");
    } else if ((est("contact") || est("contact_glisse")) && arg != nullptr) {
        // Doigt virtuel lu par la tâche de veille (écran éteint seulement).
        uint32_t d[7] = {};
        int n = 0;
        int32_t dx = 0;
        if (est("contact_glisse")) {
            int ms = 0, g = 0;
            if (std::sscanf(arg, "%d %d", &ms, &g) == 2 && ms > 0) {
                d[0] = static_cast<uint32_t>(ms);
                n = 1;
                dx = g;
            }
        } else {
            int v[7] = {};
            n = std::sscanf(arg, "%d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
            for (int i = 0; i < n; ++i) {
                d[i] = v[i] > 0 ? static_cast<uint32_t>(v[i]) : 0;
            }
        }
        if (veille_ecran_allume()) {
            printf("ERREUR contact : écran allumé (commande « eteindre » d'abord)\n");
        } else if (n >= 1 && veille_contact_virtuel(d, n, dx)) {
            printf("OK contact (%d durées)\n", n);
        } else {
            printf("ERREUR contact : contact <ms> [<pause> <ms>…] ou contact_glisse <ms> <dx>\n");
        }
    } else if (est("batterie_journal")) {
        veille_journal_batterie();
        printf("OK batterie_journal\n");
    } else if (est("batterie_hist")) {
        veille_historique_batterie();
    } else if (est("eteindre")) {
        veille_eteindre();
        printf("OK eteindre\n");
    } else if (est("allumer")) {
        veille_allumer();
        printf("OK allumer\n");
    } else if (est("garder") && arg != nullptr) {
        veille_garder_allume(std::atoi(arg) != 0);
        printf("OK garder %d\n", std::atoi(arg) != 0);
    } else if (est("aldo2") && arg != nullptr) {
        veille_couper_aldo2(std::atoi(arg) != 0);
        printf("OK aldo2 %d\n", std::atoi(arg) != 0);
    } else if (est("essai_ls") && arg != nullptr) {
        const int s = std::atoi(arg);
        if (s > 0 && s <= 600) {
            printf("OK essai_ls %d (l'USB va se couper)\n", s);
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(100));
            veille_essai_legere(static_cast<uint32_t>(s));
        } else {
            printf("ERREUR essai_ls : 1 à 600 secondes\n");
        }
    } else if (est("pmu")) {
        pmu();
    } else if (est("pm")) {
        // Verrous de gestion d'énergie (et temps par mode si CONFIG_PM_PROFILING).
        esp_pm_dump_locks(stdout);
    } else if (est("broches")) {
        // Configuration des broches INT du tactile (38), BOOT (0), PWR (10) et INT du capteur de
        // mouvement (21).
        gpio_dump_io_configuration(stdout, (1ULL << 38) | (1ULL << 0) | (1ULL << 10) | (1ULL << 21));
        for (int b : {38, 0, 10, 21}) {
            // type : 0 aucune, 1 front montant, 2 front descendant, 4 niveau bas, 5 niveau haut ;
            // active : bits des cœurs qui la reçoivent ; reveil : réveil de la veille légère.
            printf("BROCHE %d niveau=%d type=%u active=%u reveil=%u\n", b, gpio_get_level(static_cast<gpio_num_t>(b)),
                   static_cast<unsigned>(GPIO.pin[b].int_type), static_cast<unsigned>(GPIO.pin[b].int_ena),
                   static_cast<unsigned>(GPIO.pin[b].wakeup_enable));
        }
    } else if (est("taches")) {
        // Tâches FreeRTOS, temps de calcul depuis l'appel précédent.
        taches();
    } else if (est("diag")) {
        // Relecture des registres de sommeil (tactile, son, capteur, écran), de l'AXP2101,
        // et statistiques des veilles légères depuis l'appel précédent.
        bsp_diag_sommeil(stdout);
        uint8_t v[2] = {};
        if (brookesia::system_status::read_pmu_registers(0x80, v, 1) == ESP_OK &&
                brookesia::system_status::read_pmu_registers(0x90, v + 1, 1) == ESP_OK) {
            uint8_t w = 0;
            brookesia::system_status::read_pmu_registers(0x91, &w, 1);
            printf("DIAG axp2101 80=%02X 90=%02X 91=%02X\n", v[0], v[1], w);
        }
        veille_diag(stdout);
        // Bluetooth ; Wi-Fi (plus de carte microSD depuis la version 3).
        wifi_mode_t mode_wifi = WIFI_MODE_NULL;
        const esp_err_t err_wifi = esp_wifi_get_mode(&mode_wifi);
        printf("DIAG bluetooth controleur=%d (0 absent, 1 initialise, 2 actif) wifi=%s mode=%d\n",
               static_cast<int>(esp_bt_controller_get_status()), esp_err_to_name(err_wifi), static_cast<int>(mode_wifi));
    } else if (est("eco")) {
        // Économies écran éteint, une par une (gardées en NVS).
        static const struct { const char *nom; uint8_t bit; } ECO[] = {
            {"broches", 1}, {"rails", 2}, {"tactile", 4}};
        if (arg != nullptr) {
            char nom[16] = {};
            int v = -1;
            if (std::sscanf(arg, "%15s %d", nom, &v) == 2 && (v == 0 || v == 1)) {
                for (const auto &e : ECO) {
                    if (std::strcmp(nom, e.nom) == 0) {
                        const uint8_t bits = veille_eco();
                        definir_veille_eco(v ? (bits | e.bit) : (bits & ~e.bit));
                    }
                }
            } else if (std::strcmp(arg, "defaut") == 0) {
                definir_veille_eco(7);
            }
        }
        const uint8_t b = veille_eco();
        printf("OK eco broches=%d rails=%d tactile=%d (a la prochaine extinction de l'ecran)\n",
               (b & 1) ? 1 : 0, (b & 2) ? 1 : 0, (b & 4) ? 1 : 0);
    } else if (est("cycles")) {
        // N cycles éteindre / rallumer sans lumière, avec vérifications (résultat : « cycles »).
        const int n = arg != nullptr ? std::atoi(arg) : 0;
        if (n > 0 && n <= 500) {
            veille_essai_cycles(n);
            printf("OK cycles %d lances (resultat : commande « cycles »)\n", n);
        } else {
            printf("CYCLES %s\n", veille_resultat_cycles());
        }
    } else if (est("te")) {
        // Fronts du signal TE de l'écran en 200 ms (écran allumé : environ 24 ; en sommeil : 0).
        printf("OK te %lu fronts en 200 ms ; dernier rallumage jusqu'a l'image %lu ms\n",
               static_cast<unsigned long>(veille_compter_te(200)), static_cast<unsigned long>(veille_delai_image_ms()));
    } else if (est("minuteries")) {
        // Minuteries esp_timer (une minuterie rapide empêche la veille légère).
        esp_timer_dump(stdout);
    } else if (est("veille")) {
        // Mesure de la veille légère depuis la mesure précédente (puis nouvelle période).
        veille_mesurer_maintenant();
        const VeilleInfos v = veille_infos();
        printf("OK veille legere %d %% du temps, %.2f sorties/s ; dernier reveil \"%s\" en %lu ms ; "
               "depuis le demarrage : %lu veilles, %lu refusees, %lu s ; tactile INT=%d fronts=%lu\n",
               v.veille_pourcent, static_cast<double>(v.sorties_s), v.derniere_cause,
               static_cast<unsigned long>(v.delai_allumage_ms), static_cast<unsigned long>(v.veilles_total),
               static_cast<unsigned long>(v.veilles_refusees), static_cast<unsigned long>(v.veille_total_s),
               v.int_tactile, static_cast<unsigned long>(v.fronts_tactile));
    } else if (est("sommeil")) {
        // Sommeil profond après <minutes>. Plus de sommeil profond automatique depuis la version 3 :
        // cette commande n'est plus qu'un ESSAI : « marche [<min>] » ou « <min> » (1 à 240) le met en marche
        // en mémoire seulement (rien en NVS) jusqu'au prochain démarrage ; 0 ou « arret » : arrêt.
        if (arg_est("arret") || arg_est("0")) {
            definir_sommeil_profond_actif(false);
        } else if (arg != nullptr) {
            const bool marche = std::strncmp(arg, "marche", 6) == 0;
            const char *nombre = marche ? arg + 6 : arg;
            while (*nombre == ' ') {
                ++nombre;
            }
            const int m = *nombre != '\0' ? std::atoi(nombre) : 0;
            if ((marche && *nombre == '\0') || (m >= 1 && m <= 240)) {
                if (m >= 1) {
                    definir_sommeil_profond_min(static_cast<uint32_t>(m));
                }
                definir_sommeil_profond_actif(true);
            } else {
                printf("ERREUR sommeil : marche [<min>]|<min>|arret|0 (min de 1 a 240 ; essai seulement)\n");
            }
        }
        printf("OK sommeil profond automatique %s, apres %lu min%s\n",
               sommeil_profond_actif() ? "marche (ESSAI, non garde : arret au prochain demarrage)" : "arret",
               static_cast<unsigned long>(sommeil_profond_delai_min()),
               sommeil_profond_actif() ? " ; ne part que sur batterie, ecran eteint" : "");
    } else if (est("essai_profond") && arg != nullptr) {
        const int s = std::atoi(arg);
        // « ls » : veille légère forcée puis sommeil profond 8 s après (conditions de la batterie).
        const bool ls = std::strstr(arg, " ls") != nullptr;
        if (s >= 5 && s <= 3600) {
            printf("OK essai_profond %d%s (l'USB va se couper ; reveil par la minuterie, PWR ou BOOT)\n", s,
                   ls ? " avec veille legere (depart dans 8 s)" : "");
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(100));
            veille_essai_profond(static_cast<uint32_t>(s), ls);
        } else {
            printf("ERREUR essai_profond : 5 a 3600 secondes\n");
        }
    } else if (est("wifi_jour")) {
        // « Heure par Internet chaque jour » ; « maintenant » : essai tout de suite.
        if (arg_est("1") || arg_est("0")) {
            definir_heure_internet_jour(arg_est("1"));
        } else if (arg_est("maintenant")) {
            veille_wifi_jour_maintenant();
        }
        printf("OK heure par Internet chaque jour : %d\n", heure_internet_jour() ? 1 : 0);
    } else if (est("toucher") && arg != nullptr) {
        int x = 0, y = 0, ms = 80;
        if (std::sscanf(arg, "%d %d %d", &x, &y, &ms) >= 2) {
            veille_allumer();
            doigt(x, y, x, y, ms / 30);
            printf("OK toucher %d %d\n", x, y);
        }
    } else if (est("glisser") && arg != nullptr) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (std::sscanf(arg, "%d %d %d %d", &x0, &y0, &x1, &y1) == 4) {
            doigt(x0, y0, x1, y1, 10);
            printf("OK glisser\n");
        } else if (arg_est("gauche")) {
            doigt(330, 250, 80, 250, 10);
            printf("OK glisser gauche\n");
        } else if (arg_est("droite")) {
            doigt(80, 250, 330, 250, 10);
            printf("OK glisser droite\n");
        }
    } else if (est("simuler_batterie") && arg != nullptr) {
        static int pct;
        pct = std::atoi(arg);
        avec_lvgl([] { cadran_simuler_batterie(pct); });
        printf("OK simuler_batterie %d\n", pct);
    } else if (est("atorspeed") && arg != nullptr) {
        atorspeed_commande(arg);
    } else if (est("jeu")) {
        // « Un petit bond » (montre_jeu.cpp).
        jeu_commande(arg != nullptr ? arg : "");
    } else if (est("ouvrir") && arg_est("jeu")) {
        // Page des applications puis ouverture directe (sans toucher l'icône : sa place
        // dépend de la grille des applications).
        avec_lvgl([] { cadran_page(1); });
        vTaskDelay(pdMS_TO_TICKS(300));
        avec_lvgl([] { jeu_lancer(); });
        vTaskDelay(pdMS_TO_TICKS(300));
        printf("%s\n", jeu_ouvert() ? "OK ouvrir jeu" : "ERREUR ouvrir jeu : pas ouvert");
    } else if (est("niveau")) {
        // Niveau à bulle et son calibrage (montre_niveau.cpp).
        niveau_commande(arg != nullptr ? arg : "");
    } else if (est("ouvrir") && arg_est("niveau")) {
        // Comme « ouvrir jeu » (ouverture directe, sans toucher l'icône).
        avec_lvgl([] { cadran_page(1); });
        vTaskDelay(pdMS_TO_TICKS(300));
        avec_lvgl([] { niveau_lancer(); });
        vTaskDelay(pdMS_TO_TICKS(300));
        printf("%s\n", niveau_ouvert() ? "OK ouvrir niveau" : "ERREUR ouvrir niveau : pas ouvert");
    } else if (est("briques")) {
        // Casse-briques (montre_briques.cpp).
        briques_commande(arg != nullptr ? arg : "");
    } else if (est("ouvrir") && arg_est("briques")) {
        // Comme « ouvrir jeu » (ouverture directe, sans toucher l'icône).
        avec_lvgl([] { cadran_page(1); });
        vTaskDelay(pdMS_TO_TICKS(300));
        avec_lvgl([] { briques_lancer(); });
        vTaskDelay(pdMS_TO_TICKS(300));
        printf("%s\n", briques_ouvert() ? "OK ouvrir briques" : "ERREUR ouvrir briques : pas ouvert");
    } else if (est("course")) {
        // Course en voiture (montre_course.cpp).
        course_commande(arg != nullptr ? arg : "");
    } else if (est("ouvrir") && arg_est("course")) {
        // Comme « ouvrir jeu » (ouverture directe, sans toucher l'icône : elle est sur la
        // seconde page des applications).
        avec_lvgl([] { cadran_page(1); });
        vTaskDelay(pdMS_TO_TICKS(300));
        avec_lvgl([] { course_lancer(); });
        vTaskDelay(pdMS_TO_TICKS(300));
        printf("%s\n", course_ouvert() ? "OK ouvrir course" : "ERREUR ouvrir course : pas ouvert");
    } else if (est("ouvrir") && (arg_est("cadrans") || arg_est("atorspeed"))) {
        // Toucher virtuel sur l'icône (page des applications)
        avec_lvgl([] { cadran_page(1); });
        vTaskDelay(pdMS_TO_TICKS(300));
        if (arg_est("cadrans")) {
            doigt(ICONE_CADRANS_X, ICONE_Y, ICONE_CADRANS_X, ICONE_Y, 3);
        } else {
            doigt(ICONE_ATORSPEED_X, ICONE_ATORSPEED_Y, ICONE_ATORSPEED_X, ICONE_ATORSPEED_Y, 3);
        }
        printf("OK ouvrir\n");
    } else if (est("heure") && arg != nullptr) {
        const long long t = std::atoll(arg);
        if (t > 1735689600LL) {
            temps_definir(static_cast<time_t>(t));
            printf("OK heure\n");
        } else {
            printf("ERREUR heure : secondes depuis 1970 attendues\n");
        }
    } else if (est("heure_decaler") && arg != nullptr) {
        // Heure du processeur seule décalée (RTC inchangée), remise sur la RTC au rallumage.
        const int d = std::atoi(arg);
        if (d >= -3600 && d <= 3600 && d != 0) {
            temps_decaler_processeur(d);
            printf("OK heure_decaler %d (RTC inchangee ; corrigee au prochain rallumage de l'ecran)\n", d);
        } else {
            printf("ERREUR heure_decaler <secondes> (-3600 a 3600)\n");
        }
    } else if (est("redemarrer")) {
        printf("OK redemarrer\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    } else if (ligne[0] != '\0') {
        printf("ERREUR commande inconnue : %s (aide)\n", ligne);
    }
    fflush(stdout);
}

void tache(void *arg)
{
    (void)arg;
    char ligne[96];
    int n = 0;
    while (true) {
        uint8_t c = 0;
        const int lu = usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY);
        if (lu <= 0) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            ligne[n] = '\0';
            if (n > 0) {
                executer(ligne);
            }
            n = 0;
        } else if (n < static_cast<int>(sizeof(ligne)) - 1) {
            ligne[n++] = static_cast<char>(c);
        }
    }
}

} // namespace

void debug_ajouter_commande(const char *nom, void (*f)(const char *arg), const char *aide)
{
    if (s_nb_ajoutees < static_cast<int>(sizeof(s_ajoutees) / sizeof(s_ajoutees[0])) && nom != nullptr && f != nullptr) {
        s_ajoutees[s_nb_ajoutees++] = {nom, f, aide != nullptr ? aide : ""};
    }
}

void debug_avec_lvgl(void (*f)())
{
    veille_allumer();
    for (int i = 0; i < 20 && !veille_ecran_allume(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    avec_lvgl(f);
}

void debug_toucher(int32_t x, int32_t y)
{
    veille_allumer();
    for (int i = 0; i < 20 && !veille_ecran_allume(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    doigt(x, y, x, y, 3);
}

void debug_journal_muet(bool muet)
{
    if (muet && !s_muet) {
        s_niveau_avant_muet = esp_log_level_get("*");
        esp_log_level_set("*", ESP_LOG_NONE);
        s_muet = true;
    } else if (!muet && s_muet) {
        esp_log_level_set("*", s_niveau_avant_muet);
        s_muet = false;
    }
}

void debug_demarrer(lv_display_t *display)
{
    s_display = display;
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        cfg.rx_buffer_size = 512;
        cfg.tx_buffer_size = 4096;
        const esp_err_t err = usb_serial_jtag_driver_install(&cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Pilote USB-Serial/JTAG : %s", esp_err_to_name(err));
            return;
        }
    }
    // printf et le journal passent maintenant par le pilote (sans mélange).
    usb_serial_jtag_vfs_use_driver();

    if (bsp_display_lock(1000)) {
        lv_display_add_event_cb(display, sur_flush, LV_EVENT_FLUSH_START, nullptr);
        s_doigt = lv_indev_create();
        if (s_doigt != nullptr) {
            lv_indev_set_type(s_doigt, LV_INDEV_TYPE_POINTER);
            lv_indev_set_read_cb(s_doigt, lire_doigt);
            lv_indev_set_display(s_doigt, display);
            cadran_suivre_indev(s_doigt);
        }
        lv_display_add_event_cb(display, sur_rendu, LV_EVENT_REFR_START, nullptr);
        lv_display_add_event_cb(display, sur_rendu, LV_EVENT_REFR_READY, nullptr);
        bsp_display_unlock();
    }
    if (xTaskCreatePinnedToCore(tache, "montre_debug", 6144, nullptr, 2, nullptr, tskNO_AFFINITY) != pdPASS) {
        ESP_LOGE(TAG, "Tâche de débogage non créée");
        return;
    }
    ESP_LOGI(TAG, "Outil de contrôle USB prêt (commande « aide »)");
}

} // namespace montre
