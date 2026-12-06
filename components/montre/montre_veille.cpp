/*
 * Extinction de l'écran et veille.
 *  - l'écran s'éteint après le délai réglé sans toucher (10 s par défaut,
 *    réglage « Extinction de l'écran », NVS « montre » / « extinction ») ou
 *    par un appui sur PWR ;
 *  - il se rallume par PWR, BOOT ou en touchant l'écran, toujours sur le cadran ;
 *  - écran éteint, LVGL est arrêté ; la veille légère du processeur n'est
 *    permise que si l'écran est éteint ET que la montre est sur batterie
 *    (jamais sur USB).
 *  - « au poignet » (veille_poignet), l'application ouverte reste
 *    ouverte écran éteint et revient au rallumage (pas de cadran), et la veille
 *    légère est interdite (le Bluetooth continue).
 *  - Écran éteint, le tactile ne rallume que par DEUX appuis courts
 *    et nets (réglage « Réveil par l'écran » : double appui, simple appui ou
 *    jamais) ; un contact qui dure ou qui glisse (un pull) est ignoré. Rallumé
 *    par l'écran sans vrai appui ensuite, l'écran se rééteint après 3 s.
 *    Réveils du jour comptés (boutons, écran, contacts ignorés) ; journal de
 *    la batterie toutes les 5 min (gardé 24 h en mémoire : « batterie_hist »).
 *  - La veille légère ne se faisait jamais (le canal I2S du son,
 *    ouvert au démarrage, gardait un verrou d'énergie). Écran éteint, la tâche
 *    ne lit plus le tactile 10 fois par seconde : elle dort jusqu'à une
 *    interruption (broche INT du tactile, PWR, BOOT), qui réveille aussi le
 *    processeur de la veille légère ; un appui trop bref pour la lecture est
 *    compté grâce au front INT (double appui reconnu du premier coup). Sommeil
 *    profond après le délai réglé (2 h par défaut) sans rallumage ; mise à
 *    l'heure par Internet vers 4 h si le réglage est mis ; part du temps passé
 *    en veille légère au journal.
 *  - Écran éteint, les broches de l'écran et du son gardent leur état en veille légère
 *    (au lieu de flotter face aux entrées de l'écran et des codecs), les sorties inutilisées de
 *    l'AXP2101 sont coupées et le tactile passe tout de suite en veille « monitor » ; chaque économie
 *    se coupe par l'outil USB (« eco »). L'historique de la batterie survit au sommeil profond (écrit
 *    en NVS juste avant, relu au réveil), avec une ligne avant et une ligne au réveil.
 *  - Version 3 : réglage « Réveil » à trois choix exclusifs : « Tapoter deux fois » (double appui de
 *    la version 2), « Geste du poignet » (capteur de mouvement, montre_geste.cpp : il réveille le
 *    processeur par GPIO21, la montre ne se rallume que tournée vers le visage) et « Bouton
 *    seulement ». Hors « Tapoter », le tactile ne réveille plus rien écran éteint : son interruption
 *    est désarmée et le contrôleur est mis en hibernation (réveillé par sa broche RESET au rallumage).
 *  - Version 3 : la montre ne passe PLUS JAMAIS seule en sommeil profond (une nuit mesurée : 9 h 27 de
 *    sommeil profond, jauge 89 → 71 %, plus que la veille légère). Veille légère seule, écran éteint.
 *    Le code du sommeil profond reste pour les essais par l'outil USB (« essai_profond » et
 *    « sommeil marche » : essai non gardé, perdu au prochain démarrage).
 *    L'historique de la batterie n'est plus écrit en NVS qu'avant un sommeil profond d'essai : le reste
 *    du temps il vit en mémoire (24 h).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <ctime>

#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "system_status.hpp"
#include "esp_heap_caps.h"
#include "esp_sleep.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "driver/rtc_io.h"
#include "reveil_ecran.hpp"
#include "montre_geste.hpp"
#include "soc/gpio_struct.h"

namespace montre {

namespace {

constexpr char TAG[] = "montre_veille";
constexpr gpio_num_t GPIO_BOOT = GPIO_NUM_0;   // actif à l'état bas
constexpr gpio_num_t GPIO_PWR = GPIO_NUM_10;   // actif à l'état haut (inverseur sur la carte)
constexpr uint32_t PERIODE_MS = 150;
constexpr uint32_t EXTINCTION_DEFAUT_S = 10;
// Pendant un geste (entre le 1er appui et la fin du 2e, au plus 1,5 s), lecture du
// tactile toutes les 20 ms. Sinon, plus de lecture régulière écran éteint (la broche INT
// du tactile réveille la tâche).
constexpr uint32_t PERIODE_GESTE_MS = 20;
constexpr uint32_t EXTINCTION_COURTE_MS = 3000;   // rallumé par l'écran sans vrai appui ensuite
constexpr int64_t JOURNAL_BATTERIE_US = 5LL * 60 * 1000000;
constexpr int HISTORIQUE_TAILLE = 288;            // 24 h à raison d'une mesure toutes les 5 min
// Broche INT du tactile (FT3168, active à l'état bas) et attentes écran éteint.
constexpr gpio_num_t GPIO_TACTILE_INT = GPIO_NUM_38;
constexpr uint32_t PERIODE_CONTACT_LONG_MS = 250; // contact qui dure (pull) : relu lentement
constexpr uint32_t PERIODE_BOUTON_TENU_MS = 100;  // bouton encore enfoncé
constexpr uint32_t ATTENTE_MAX_MS = 5000;         // toutes les 5 s au plus : câble USB branché vu vite
                                                  // (veille légère interdite), sommeil profond, 4 h
constexpr uint32_t SOMMEIL_DEFAUT_MIN = 120;      // délai du sommeil profond par défaut : 2 h
// SOMMEIL PROFOND AUTOMATIQUE SUPPRIMÉ dans la version 3 (une nuit mesurée : 18 points de jauge en 9 h 27,
// plus que la veille légère). Il est à l'arrêt à chaque démarrage,
// quoi que dise la NVS : « sommeil_on » n'est plus lu (ni effacé), l'interrupteur des Réglages est retiré.
// Seule la commande USB « sommeil marche » le remet, pour un essai, jusqu'au prochain démarrage (le réveil
// d'un sommeil profond est un démarrage : un seul sommeil profond par essai). « sommeil_min » donne encore
// le délai de départ de cet essai.
constexpr bool SOMMEIL_PROFOND_DEFAUT = false;
constexpr int HEURE_WIFI_JOUR = 4;                // mise à l'heure par Internet vers 4 h
constexpr uint32_t WIFI_JOUR_MAX_MS = 30000;      // Wi-Fi allumé 30 s au plus

lv_display_t *s_display = nullptr;
// Compteur des dessins terminés (LV_EVENT_REFR_READY : rendu fait et envoyé à l'écran).
std::atomic<uint32_t> s_dessins{0};
uint32_t s_attente_dessin_ms = 0;   // Dernière attente du dessin avant la lumière
void sur_dessin_fini(lv_event_t *e)
{
    (void)e;
    s_dessins.fetch_add(1);
}
std::atomic<bool> s_allume{true};
std::atomic<bool> s_garder{false};
std::atomic<bool> s_suspendu{false};
std::atomic<bool> s_poignet{false};
std::atomic<bool> s_couper_aldo2{false};
std::atomic<uint32_t> s_reveils{0};
std::atomic<int64_t> s_essai_ls_fin_us{0};
std::atomic<bool> s_demande_eteindre{false};
std::atomic<bool> s_demande_allumer{false};
bool s_aldo2_coupe = false;
bool s_veille_legere = false;

uint32_t s_extinction_s = EXTINCTION_DEFAUT_S;
bool s_extinction_lue = false;

// Réveil par l'écran. Version 3 : réglage « Réveil » (Reveil), défaut « Tapoter deux fois ».
enum class Cause : uint8_t { AUCUNE, BOUTON, ECRAN, AUTRE, GESTE };
reveil::Detecteur s_detecteur;
std::atomic<uint8_t> s_mode_reveil{static_cast<uint8_t>(Reveil::TAPOTER)};
bool s_mode_lu = false;
std::atomic<uint32_t> s_jour_bouton{0};
std::atomic<uint32_t> s_jour_ecran{0};
std::atomic<uint32_t> s_jour_ignores{0};
std::atomic<uint32_t> s_jour_geste{0};
std::atomic<uint32_t> s_jour_gestes_ignores{0};
// Geste du poignet (écran éteint, réglage « Geste du poignet »).
constexpr uint32_t PERIODE_POIGNET_MS = 50;        // mesures pendant le geste (capteur à 21 Hz)
geste::Decision s_geste;
std::atomic<uint32_t> s_fronts_geste{0};           // interruptions du capteur (GPIO21)
uint32_t s_fronts_geste_vus = 0;
bool s_geste_arme = false;                         // GPIO21 armée comme réveil
bool s_geste_broche_prete = false;
bool s_geste_isr = false;
bool s_geste_echec = false;                        // capteur muet : pas de nouvel essai avant le rallumage
std::atomic<int> s_geste_sim_demande{0};           // 1 accepté, 2 refusé, 3 déjà en position (outil USB)
int s_geste_sim = 0;                               // simulation en cours
uint32_t s_geste_fenetres = 0, s_geste_acceptes = 0, s_geste_refuses = 0, s_geste_echecs = 0;
uint32_t s_geste_deja = 0;                         // Refusés, montre déjà en position au début
std::atomic<int64_t> s_front_geste_us{0};          // Heure de la dernière interruption du capteur
int64_t s_geste_fenetre_us = 0;                    // Interruption qui a ouvert la fenêtre en cours
bool s_geste_premiere_vue = false;
// Les 8 premières mesures (écran, mg) de chaque réveil, écrites dans le journal à la
// fin de la fenêtre, pour comprendre les vrais gestes refusés et les manipulations acceptées.
char s_geste_trace[200] = {0};
size_t s_geste_trace_n = 0;
uint32_t s_geste_trace_mesures = 0;
uint32_t s_geste_delai_ms = 0, s_geste_delai_max_ms = 0;   // Interruption → 1re mesure
int32_t s_geste_derniere[3] = {0, 0, 0};
bool s_tactile_hiberne = false;                    // contrôleur tactile en hibernation (écran éteint)

// Mode du détecteur de contacts : seul « Tapoter deux fois » lit le tactile écran éteint.
reveil::Mode mode_detecteur(uint8_t mode)
{
    return mode == static_cast<uint8_t>(Reveil::TAPOTER) ? reveil::Mode::DOUBLE : reveil::Mode::JAMAIS;
}
int s_jour = -1;                         // jour (année * 1000 + jour de l'année) des compteurs
bool s_extinction_courte = false;        // rallumé par l'écran : 3 s sans vrai appui
int64_t s_allume_us = 0;

// Doigt virtuel écran éteint (outil USB « contact ») : contacts [début, fin[ en µs.
struct ContactVirtuel {
    int64_t debut_us;
    int64_t fin_us;
    int32_t x0, y0, dx;
};
constexpr int CONTACTS_MAX = 4;
ContactVirtuel s_virtuels[CONTACTS_MAX] = {};
int s_nb_virtuels = 0;
portMUX_TYPE s_virtuels_verrou = portMUX_INITIALIZER_UNLOCKED;

// Réveils par interruption (écran éteint seulement).
TaskHandle_t s_tache = nullptr;
std::atomic<uint32_t> s_fronts_tactile{0};
std::atomic<int64_t> s_front_tactile_us{0};
bool s_tactile_arme = false;
bool s_boot_arme = false;
bool s_pwr_arme = false;
uint32_t s_fronts_vus = 0;
int64_t s_eteint_us = 0;                 // heure (esp_timer) de la dernière extinction
std::atomic<int64_t> s_virtuel_fin_us{0};

// Réglages et état du sommeil profond et du Wi-Fi de la nuit.
uint32_t s_sommeil_min = SOMMEIL_DEFAUT_MIN;      // délai de l'essai « sommeil »
bool s_sommeil_actif = SOMMEIL_PROFOND_DEFAUT;    // sommeil profond automatique (essai seulement, en mémoire)
bool s_wifi_jour = false;
bool s_reglages_lus = false;
std::atomic<bool> s_wifi_jour_en_cours{false};
int s_wifi_jour_fait = -1;               // jour (année * 1000 + jour) de la dernière mise à l'heure de nuit
std::atomic<int64_t> s_essai_profond_s{0};
// Essai du sommeil profond avec la veille légère automatique active (comme sur batterie) : départ différé.
std::atomic<int64_t> s_essai_profond_quand_us{0};
// Façon de dormir en sommeil profond (seulement par les essais de l'outil USB depuis la version 3) :
// ALDO2 (écran) gardée, écran en sommeil (0x28, 0x10), broches tenues, et ce qui distingue encore le
// sommeil profond de la veille légère :
//  - sorties inutilisées de l'AXP2101 laissées COUPÉES (ALDO3 du vibreur, ALDO4, BLDO1-2, CPUSLDO,
//    DLDO1-2), comme écran éteint ;
//  - commande du moteur du vibreur (GPIO18, jamais configurée) tirée vers la masse par le tirage RTC ;
//  - broches RTC sans usage isolées (rtc_gpio_isolate : ni entrée, ni sortie, ni tirage) : celles de la
//    carte microSD, qui ne sert plus (GPIO1 CMD, GPIO2 CLK, GPIO3 D0, résistances de 10 kΩ vers VCC3V3 sur
//    la carte), TE de l'écran (GPIO13), GPIO17 et GPIO21.
// Rendues au démarrage suivant (veille_demarrage), avant l'écran.
// Mesure (2 h de sommeil profond chacune, montre posée) : sorties inutilisées rallumées, 20 mV perdus ;
// laissées coupées avec les broches isolées, 3 mV.
constexpr gpio_num_t BROCHES_ISOLEES_VARIANTE[] = {GPIO_NUM_1, GPIO_NUM_2, GPIO_NUM_3, GPIO_NUM_13, GPIO_NUM_17,
                                                   GPIO_NUM_21};
constexpr gpio_num_t GPIO_VIBREUR = GPIO_NUM_18;
RTC_DATA_ATTR uint32_t s_rtc_broches_rtc = 0;   // broches passées aux fonctions RTC avant le sommeil profond
char s_derniere_cause[48] = "démarrage";
char s_demarrage[96] = "";
uint32_t s_delai_allumage_ms = 0;

// Économies écran éteint, coupables une par une (NVS « montre » / « eco_veille », bits) :
//  1 BROCHES : écran, tactile et son gardent leurs sorties pendant la veille légère (au lieu de broches
//    « en l'air » face aux entrées de l'écran et des codecs), et tenues pendant le sommeil profond ;
//  2 RAILS : sorties inutilisées de l'AXP2101 coupées (ALDO3 vibreur, ALDO4, BLDO1-2, CPUSLDO, DLDO1-2) ;
//  4 TACTILE : contrôleur tactile mis tout de suite en veille « monitor » (30 µA au lieu de 1,5 mA ;
//    seul, il n'y passe qu'après 10 s sans toucher, registres 86h = 1 et 87h = 10). Il repasse de
//    lui-même en mode actif au premier contact (comme après 10 s sans toucher, écran allumé ou non).
// Essayé et abandonné : couper ALDO2 (DSI_PWR_EN de l'écran) et la remettre sans réinitialiser l'écran :
// l'écran ne repart pas (plus aucun signal TE) ; avec la réinitialisation, 365 ms de plus.
constexpr uint8_t ECO_BROCHES = 1;
constexpr uint8_t ECO_RAILS = 2;
constexpr uint8_t ECO_TACTILE = 4;
constexpr uint8_t ECO_DEFAUT = ECO_BROCHES | ECO_RAILS | ECO_TACTILE;
std::atomic<uint8_t> s_eco{ECO_DEFAUT};
bool s_eco_lu = false;
bool s_broches_tenues = false;
bool s_rails_coupes = false;
// Broches tenues : écran (QSPI 4-7 et 11, CS 12, RESET 8), tactile (RESET 9), son (MCLK 16, BCLK 41,
// LRCK 45, DOUT 40).
constexpr gpio_num_t BROCHES_TENUES[] = {BSP_LCD_DATA0, BSP_LCD_DATA1, BSP_LCD_DATA2, BSP_LCD_DATA3,
                                         BSP_LCD_PCLK,  BSP_LCD_CS,    BSP_LCD_RST,   BSP_LCD_TOUCH_RST,
                                         BSP_I2S_MCLK,  BSP_I2S_SCLK,  BSP_I2S_LCLK,  BSP_I2S_DOUT};
// Délai du rallumage jusqu'à l'image envoyée à l'écran (fin du premier rendu LVGL).
std::atomic<int64_t> s_image_t0_us{0};
std::atomic<uint32_t> s_delai_image_ms{0};
// Signal TE de l'écran (GPIO13) : impulsions à chaque image quand l'écran tourne, rien en sommeil.
constexpr gpio_num_t GPIO_TE = GPIO_NUM_13;
std::atomic<uint32_t> s_fronts_te{0};
bool s_te_pret = false;
// Essai de cycles éteindre / rallumer (commande « cycles »).
std::atomic<int> s_cycles_demande{0};
std::atomic<bool> s_cycles_noir{false};
char s_cycles_resultat[512] = "aucun essai";

void lire_eco()
{
    if (s_eco_lu) {
        return;
    }
    s_eco_lu = true;
    nvs_handle_t h = 0;
    uint8_t v = ECO_DEFAUT;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "eco_veille", &v);
        nvs_close(h);
    }
    s_eco.store(v);
}

bool eco(uint8_t bit)
{
    lire_eco();
    return (s_eco.load() & bit) != 0;
}

// Écran éteint : les broches gardent leur état (sorties) pendant la veille légère ; écran allumé :
// retour au réglage par défaut d'ESP-IDF (broches isolées en veille, ce qui ne sert pas écran allumé).
void tenir_broches(bool tenir)
{
    if (tenir == s_broches_tenues) {
        return;
    }
    for (gpio_num_t b : BROCHES_TENUES) {
        if (tenir) {
            gpio_sleep_sel_dis(b);
        } else {
            gpio_sleep_sel_en(b);
        }
    }
    s_broches_tenues = tenir;
}

void IRAM_ATTR isr_te(void *arg)
{
    (void)arg;
    s_fronts_te.fetch_add(1);
}

// Fronts du signal TE de l'écran pendant <ms> (preuve que l'écran tourne ou dort).
uint32_t compter_te(uint32_t ms)
{
    if (!s_te_pret) {
        gpio_config_t cfg = {};
        cfg.pin_bit_mask = 1ULL << GPIO_TE;
        cfg.mode = GPIO_MODE_INPUT;
        cfg.intr_type = GPIO_INTR_DISABLE;
        gpio_config(&cfg);
        gpio_isr_handler_add(GPIO_TE, isr_te, nullptr);
        s_te_pret = true;
    }
    const uint32_t avant = s_fronts_te.load();
    gpio_set_intr_type(GPIO_TE, GPIO_INTR_ANYEDGE);
    gpio_intr_enable(GPIO_TE);
    vTaskDelay(pdMS_TO_TICKS(ms));
    gpio_intr_disable(GPIO_TE);
    return s_fronts_te.load() - avant;
}

void sur_image(lv_event_t *e)
{
    (void)e;
    const int64_t t0 = s_image_t0_us.exchange(0);
    if (t0 > 0) {
        s_delai_image_ms.store(static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000));
    }
}

// Part du temps en veille légère (profilage de la gestion d'énergie).
int64_t s_ls_avant_us = -1;
int64_t s_ls_avant_t_us = 0;
uint32_t s_ls_avant_nb = 0;
int s_ls_pourcent = -1;                  // depuis la mesure précédente (5 min)
float s_ls_reveils_s = -1.0f;

// Gardé dans la mémoire RTC pendant le sommeil profond.
struct SommeilProfond {
    uint32_t magique;
    int64_t heure;          // time() à l'entrée
    int16_t mv;             // tension de la batterie à l'entrée
    uint16_t minutes;       // délai réglé
    uint32_t nombre;        // sommeils profonds depuis la mise sous tension
};
constexpr uint32_t MAGIQUE_SOMMEIL = 0x53503530;   // « SP50 »
RTC_DATA_ATTR SommeilProfond s_rtc_sommeil = {};

// Historique de la batterie (mémoire PSRAM, perdu au redémarrage).
// 40 octets comme avant (depuis_s sur 32 bits) avec deux compteurs de plus : rallumages par
// le geste du poignet et gestes ignorés.
struct MesureBatterie {
    int64_t heure;          // time() (heure locale lisible si l'heure est connue)
    int32_t depuis_s;       // secondes depuis le démarrage
    int16_t mv;
    int16_t mv_repos;
    int8_t jauge;
    int8_t tension;
    int8_t affiche;
    uint8_t drapeaux;       // 1 USB, 2 en charge, 4 écran allumé, 8 source tension
    uint16_t reveils_bouton;
    uint16_t reveils_ecran;
    uint16_t ignores;
    uint16_t reveils_geste;     // Rallumages par le geste du poignet (jour)
    uint16_t gestes_ignores;    // Gestes ignorés (jour)
    int8_t veille_pourcent;     // Part du temps en veille légère (-1 inconnue)
    uint8_t evenement;          // 0 mesure, 1 avant le sommeil profond, 2 réveil du sommeil profond
    uint16_t reveils_min;       // Sorties de veille légère par minute
    uint32_t dormi_s;           // Durée du sommeil profond (ligne « réveil »)
};
// L'historique survit au sommeil profond : écrit dans la NVS (une seule écriture, juste
// avant l'endormissement), relu au réveil. Ainsi « batterie_hist » donne la nuit entière.
// Plus de sommeil profond automatique : l'historique n'est écrit en NVS qu'avant un sommeil
// profond d'essai. Sinon il reste en mémoire (24 h
// glissantes, sans trou la nuit) et il est perdu à une réinstallation, un plantage ou une batterie vide.
constexpr char HIST_CLE[] = "hist_batt";
constexpr uint32_t HIST_VERSION = 0x48353601;   // version du format (version 3 : compteurs du geste)
static_assert(sizeof(MesureBatterie) == 40, "historique : 40 octets par mesure");
bool s_hist_relu = false;
bool s_reveil_a_noter = false;          // ligne « réveil du sommeil profond » à écrire dès que possible
MesureBatterie *s_hist = nullptr;
int s_hist_debut = 0;
int s_hist_nb = 0;
portMUX_TYPE s_hist_verrou = portMUX_INITIALIZER_UNLOCKED;
int64_t s_journal_prochain_us = 0;

// Clé « reveil » (Reveil) ; sinon reprise de l'ancien « reveil_mode » de la version 2
// (0 double appui, 1 simple appui → Tapoter deux fois ; 2 jamais → Bouton seulement). L'ancienne clé
// n'est ni effacée ni réécrite.
void lire_mode_reveil()
{
    if (s_mode_lu) {
        return;
    }
    s_mode_lu = true;
    nvs_handle_t h = 0;
    uint8_t v = static_cast<uint8_t>(Reveil::TAPOTER);
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, "reveil", &v) != ESP_OK) {
            uint8_t ancien = 0;
            v = static_cast<uint8_t>(Reveil::TAPOTER);
            if (nvs_get_u8(h, "reveil_mode", &ancien) == ESP_OK && ancien == 2) {
                v = static_cast<uint8_t>(Reveil::BOUTON);
            }
        }
        nvs_close(h);
    }
    if (v > static_cast<uint8_t>(Reveil::BOUTON)) {
        v = static_cast<uint8_t>(Reveil::TAPOTER);
    }
    s_mode_reveil.store(v);
}

// Compteurs remis à zéro au changement de jour (si l'heure est connue).
void verifier_jour()
{
    if (!temps_valide()) {
        return;
    }
    const time_t maintenant = time(nullptr);
    struct tm t = {};
    localtime_r(&maintenant, &t);
    const int jour = (t.tm_year + 1900) * 1000 + t.tm_yday;
    if (s_jour < 0) {
        s_jour = jour;      // premier jour connu : on garde ce qui a déjà été compté
    } else if (jour != s_jour) {
        s_jour = jour;
        s_jour_bouton.store(0);
        s_jour_ecran.store(0);
        s_jour_ignores.store(0);
        s_jour_geste.store(0);
        s_jour_gestes_ignores.store(0);
    }
}

void lire_extinction()
{
    if (s_extinction_lue) {
        return;
    }
    s_extinction_lue = true;
    nvs_handle_t h = 0;
    uint32_t v = EXTINCTION_DEFAUT_S;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "extinction", &v);
        nvs_close(h);
    }
    s_extinction_s = v;
}

void lire_reglages_veille()
{
    if (s_reglages_lus) {
        return;
    }
    s_reglages_lus = true;
    nvs_handle_t h = 0;
    uint16_t minutes = SOMMEIL_DEFAUT_MIN;
    uint8_t wifi = 0;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u16(h, "sommeil_min", &minutes);
        nvs_get_u8(h, "wifi_jour", &wifi);
        nvs_close(h);
    }
    if (minutes != 30 && minutes != 60 && minutes != 120 && minutes != 240) {
        minutes = SOMMEIL_DEFAUT_MIN;
    }
    s_sommeil_min = minutes;
    // « sommeil_on » (ou un ancien délai) ne remet plus le sommeil profond automatique.
    s_sommeil_actif = SOMMEIL_PROFOND_DEFAUT;
    s_wifi_jour = wifi != 0;
}

// Temps passé en veille légère, lu dans le rapport du profilage (CONFIG_PM_PROFILING).
// Le rapport ne donne ce compteur (cumulé depuis le démarrage) que pendant que la veille légère
// est permise : la dernière valeur lue est gardée (rien ne s'ajoute tant qu'elle est interdite).
int64_t s_ls_cumul_us = 0;
uint32_t s_ls_cumul_nb = 0;
uint32_t s_ls_cumul_refus = 0;   // veilles légères refusées (une source de réveil déjà active)

bool lire_profil_pm(int64_t &veille_us, uint32_t &nombre)
{
#if CONFIG_PM_PROFILING
    static char texte[4096];
    FILE *f = fmemopen(texte, sizeof(texte) - 1, "w");
    if (f == nullptr) {
        return false;
    }
    esp_pm_dump_locks(f);
    const long n = ftell(f);
    fclose(f);
    texte[n >= 0 && n < static_cast<long>(sizeof(texte)) ? n : sizeof(texte) - 1] = '\0';
    const char *l = std::strstr(texte, "\nSLEEP ");
    if (l != nullptr) {
        long long us = 0;
        unsigned mhz = 0;
        if (std::sscanf(l + 1, "SLEEP %u M %lld", &mhz, &us) == 2) {
            s_ls_cumul_us = us;
        }
    }
    const char *c = std::strstr(texte, "light_sleep_counts:");
    if (c != nullptr) {
        unsigned long nb = 0, refus = 0;
        std::sscanf(c, "light_sleep_counts:%lu light_sleep_reject_counts:%lu", &nb, &refus);
        s_ls_cumul_nb = static_cast<uint32_t>(nb);
        s_ls_cumul_refus = static_cast<uint32_t>(refus);
    }
    veille_us = s_ls_cumul_us;
    nombre = s_ls_cumul_nb;
    return true;
#else
    (void)veille_us;
    (void)nombre;
    return false;
#endif
}

// Part du temps en veille légère et réveils par seconde depuis l'appel précédent.
void mesurer_veille_legere()
{
    int64_t veille_us = 0;
    uint32_t nombre = 0;
    const int64_t maintenant = esp_timer_get_time();
    if (!lire_profil_pm(veille_us, nombre)) {
        return;
    }
    // Le compteur de la veille légère n'est écrit au rapport que pendant qu'elle est permise.
    if (s_ls_avant_us >= 0 && maintenant > s_ls_avant_t_us && veille_us >= s_ls_avant_us && nombre >= s_ls_avant_nb) {
        const int64_t duree = maintenant - s_ls_avant_t_us;
        s_ls_pourcent = static_cast<int>((veille_us - s_ls_avant_us) * 100 / duree);
        s_ls_reveils_s = static_cast<float>(nombre - s_ls_avant_nb) * 1e6f / static_cast<float>(duree);
    } else {
        s_ls_pourcent = -1;
        s_ls_reveils_s = -1.0f;
    }
    s_ls_avant_us = veille_us;
    s_ls_avant_nb = nombre;
    s_ls_avant_t_us = maintenant;
}

// Statistiques de chaque veille légère (rappels d'entrée et de sortie de la gestion
// d'énergie, appelés par la tâche IDLE) : durée prévue, cause du réveil, temps éveillé ensuite.
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
struct StatsVeille {
    uint32_t nb;                 // veilles entrées
    uint32_t prevue[7];          // durée prévue : <20 ms, <100, <500, <1000, <2000, <5000, >=5000
    uint32_t cause_minuterie;
    uint32_t cause_gpio;
    uint32_t cause_autre;
    int64_t eveille_us;          // temps éveillé entre deux veilles (somme)
    int64_t eveille_max_us;
    int64_t dormi_us;
    int64_t derniere_sortie_us;
};
StatsVeille s_sv = {};
portMUX_TYPE s_sv_verrou = portMUX_INITIALIZER_UNLOCKED;

esp_err_t sur_entree_veille(int64_t prevue_us, void *arg)
{
    (void)arg;
    const int64_t maintenant = esp_timer_get_time();
    static const int64_t BORNES[6] = {20000, 100000, 500000, 1000000, 2000000, 5000000};
    int i = 0;
    while (i < 6 && prevue_us >= BORNES[i]) {
        ++i;
    }
    portENTER_CRITICAL_SAFE(&s_sv_verrou);
    s_sv.nb++;
    s_sv.prevue[i]++;
    if (s_sv.derniere_sortie_us > 0) {
        const int64_t e = maintenant - s_sv.derniere_sortie_us;
        s_sv.eveille_us += e;
        if (e > s_sv.eveille_max_us) {
            s_sv.eveille_max_us = e;
        }
    }
    portEXIT_CRITICAL_SAFE(&s_sv_verrou);
    return ESP_OK;
}

esp_err_t sur_sortie_veille(int64_t dormi_us, void *arg)
{
    (void)arg;
    if (dormi_us <= 0) {
        return ESP_OK;   // veille non faite (trop courte ou refusée)
    }
    const uint32_t causes = esp_sleep_get_wakeup_causes();
    portENTER_CRITICAL_SAFE(&s_sv_verrou);
    if (causes & BIT(ESP_SLEEP_WAKEUP_GPIO)) {
        s_sv.cause_gpio++;
    } else if (causes & BIT(ESP_SLEEP_WAKEUP_TIMER)) {
        s_sv.cause_minuterie++;
    } else {
        s_sv.cause_autre++;
    }
    s_sv.dormi_us += dormi_us;
    s_sv.derniere_sortie_us = esp_timer_get_time();
    portEXIT_CRITICAL_SAFE(&s_sv_verrou);
    return ESP_OK;
}

void installer_stats_veille()
{
    static bool fait = false;
    if (fait) {
        return;
    }
    fait = true;
    esp_pm_sleep_cbs_register_config_t cfg = {};
    cfg.enter_cb = sur_entree_veille;
    cfg.exit_cb = sur_sortie_veille;
    esp_pm_light_sleep_register_cbs(&cfg);
}
#else
void installer_stats_veille() {}
#endif

void configurer_pm(bool veille_legere)
{
#if CONFIG_PM_ENABLE
    if (veille_legere == s_veille_legere) {
        return;
    }
    if (!veille_legere) {
        int64_t us = 0;
        uint32_t nb = 0;
        lire_profil_pm(us, nb);   // Dernier compteur de veille légère, avant de l'interdire
    }
    esp_pm_config_t cfg = {
        .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz = veille_legere ? 40 : CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .light_sleep_enable = veille_legere,
    };
    const esp_err_t err = esp_pm_configure(&cfg);
    if (err == ESP_OK) {
        s_veille_legere = veille_legere;
        ESP_LOGI(TAG, "Veille légère %s", veille_legere ? "permise" : "interdite");
    } else {
        ESP_LOGW(TAG, "esp_pm_configure : %s", esp_err_to_name(err));
    }
#else
    (void)veille_legere;
#endif
}

// Veille légère seulement sur batterie (USB absent, batterie présente et lue).
bool sur_batterie()
{
    brookesia::system_status::Snapshot s = {};
    if (!brookesia::system_status::get_snapshot(s)) {
        return false;
    }
    return s.battery_valid && s.battery_present && !s.vbus_present;
}

// Contact sur l'écran (position du premier point) : vrai doigt, tissu, ou doigt virtuel.
bool lire_contact(int32_t &x, int32_t &y)
{
    const int64_t maintenant = esp_timer_get_time();
    bool virtuel = false;
    portENTER_CRITICAL(&s_virtuels_verrou);
    for (int i = 0; i < s_nb_virtuels; ++i) {
        const ContactVirtuel &c = s_virtuels[i];
        if (maintenant >= c.debut_us && maintenant < c.fin_us) {
            const int64_t duree = c.fin_us - c.debut_us;
            x = c.x0 + static_cast<int32_t>(c.dx * (maintenant - c.debut_us) / (duree > 0 ? duree : 1));
            y = c.y0;
            virtuel = true;
        }
    }
    portEXIT_CRITICAL(&s_virtuels_verrou);
    if (virtuel) {
        return true;
    }
    esp_lcd_touch_handle_t tp = bsp_touch_get_handle();
    if (tp == nullptr || esp_lcd_touch_read_data(tp) != ESP_OK) {
        return false;
    }
    esp_lcd_touch_point_data_t points[1] = {};
    uint8_t n = 0;
    if (esp_lcd_touch_get_data(tp, points, &n, 1) != ESP_OK || n == 0) {
        return false;
    }
    x = points[0].x;
    y = points[0].y;
    return true;
}

void relire_historique();

void journal_batterie(bool forcer, uint8_t evenement = 0)
{
    const int64_t maintenant = esp_timer_get_time();
    if (!forcer && maintenant < s_journal_prochain_us) {
        return;
    }
    brookesia::system_status::Snapshot s = {};
    if (!brookesia::system_status::get_snapshot(s) || !s.battery_valid || !s.battery_present) {
        return;   // Réessayé au tour suivant (batterie pas encore lue au démarrage)
    }
    s_journal_prochain_us = maintenant + JOURNAL_BATTERIE_US;
    relire_historique();
    if (s_reveil_a_noter && evenement == 0) {
        evenement = 2;
        s_reveil_a_noter = false;
    }
    verifier_jour();
    MesureBatterie m = {};
    m.heure = static_cast<int64_t>(time(nullptr));
    m.depuis_s = static_cast<int32_t>(maintenant / 1000000);
    m.mv = static_cast<int16_t>(s.battery_voltage_mv);
    m.mv_repos = static_cast<int16_t>(s.battery_rest_mv);
    m.jauge = static_cast<int8_t>(s.battery_gauge_percent);
    m.tension = static_cast<int8_t>(s.battery_voltage_percent);
    m.affiche = static_cast<int8_t>(s.battery_percent);
    m.drapeaux = (s.vbus_present ? 1 : 0) | (s.charging ? 2 : 0) | (s_allume.load() ? 4 : 0) |
                 (s.battery_source == 1 ? 8 : 0);
    m.reveils_bouton = static_cast<uint16_t>(s_jour_bouton.load());
    m.reveils_ecran = static_cast<uint16_t>(s_jour_ecran.load());
    m.ignores = static_cast<uint16_t>(s_jour_ignores.load());
    m.reveils_geste = static_cast<uint16_t>(s_jour_geste.load());
    m.gestes_ignores = static_cast<uint16_t>(s_jour_gestes_ignores.load());
    mesurer_veille_legere();
    m.veille_pourcent = static_cast<int8_t>(s_ls_pourcent);
    m.reveils_min = s_ls_reveils_s < 0 ? 0xFFFF : static_cast<uint16_t>(s_ls_reveils_s * 60.0f + 0.5f);
    m.evenement = evenement;
    // Durée du sommeil profond = heure actuelle (RTC) - heure d'entrée - temps depuis le réveil.
    m.dormi_s = 0;
    if (evenement == 2 && s_rtc_sommeil.magique == MAGIQUE_SOMMEIL && temps_valide()) {
        const int64_t d = m.heure - s_rtc_sommeil.heure - m.depuis_s;
        m.dormi_s = d > 0 ? static_cast<uint32_t>(d) : 0;
    }
    if (s_hist == nullptr) {
        s_hist = static_cast<MesureBatterie *>(
            heap_caps_calloc(HISTORIQUE_TAILLE, sizeof(MesureBatterie), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (s_hist != nullptr) {
        portENTER_CRITICAL(&s_hist_verrou);
        const int i = (s_hist_debut + s_hist_nb) % HISTORIQUE_TAILLE;
        s_hist[i] = m;
        if (s_hist_nb < HISTORIQUE_TAILLE) {
            ++s_hist_nb;
        } else {
            s_hist_debut = (s_hist_debut + 1) % HISTORIQUE_TAILLE;
        }
        portEXIT_CRITICAL(&s_hist_verrou);
    }
    ESP_LOGI(TAG, "Batterie%s : %d mV (repos %d mV), jauge %d %%, tension %d %%, affiché %d %% (%s), %s%s, "
             "écran %s ; réveils du jour : boutons %u, écran %u, contacts ignorés %u, geste %u, gestes ignorés %u ; "
             "veille légère %d %% (%.2f sorties/s)",
             evenement == 1 ? " (avant le sommeil profond)" : (evenement == 2 ? " (réveil du sommeil profond)" : ""),
             s.battery_voltage_mv, s.battery_rest_mv, s.battery_gauge_percent, s.battery_voltage_percent,
             s.battery_percent, s.battery_source == 1 ? "tension" : "jauge",
             s.vbus_present ? "USB" : "sur batterie", s.charging ? ", en charge" : "",
             s_allume.load() ? "allumé" : "éteint", static_cast<unsigned>(m.reveils_bouton),
             static_cast<unsigned>(m.reveils_ecran), static_cast<unsigned>(m.ignores),
             static_cast<unsigned>(m.reveils_geste), static_cast<unsigned>(m.gestes_ignores), s_ls_pourcent,
             static_cast<double>(s_ls_reveils_s));
}

// Historique écrit dans la NVS avant le sommeil profond (format : version, nombre, mesures).
void sauver_historique()
{
    if (s_hist == nullptr || s_hist_nb == 0) {
        return;
    }
    const size_t taille = 8 + static_cast<size_t>(s_hist_nb) * sizeof(MesureBatterie);
    uint8_t *tampon = static_cast<uint8_t *>(heap_caps_malloc(taille, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (tampon == nullptr) {
        return;
    }
    const uint32_t entete[2] = {HIST_VERSION, static_cast<uint32_t>(s_hist_nb)};
    std::memcpy(tampon, entete, 8);
    for (int k = 0; k < s_hist_nb; ++k) {
        std::memcpy(tampon + 8 + k * sizeof(MesureBatterie), &s_hist[(s_hist_debut + k) % HISTORIQUE_TAILLE],
                    sizeof(MesureBatterie));
    }
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open("montre", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, HIST_CLE, tampon, taille);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    heap_caps_free(tampon);
    ESP_LOGI(TAG, "Historique de la batterie gardé pour le réveil (%d mesures, %u octets) : %s", s_hist_nb,
             static_cast<unsigned>(taille), esp_err_to_name(err));
}

// Au réveil du sommeil profond seulement, l'historique gardé est relu (avant la 1re mesure).
void relire_historique()
{
    if (s_hist_relu) {
        return;
    }
    s_hist_relu = true;
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) {
        return;
    }
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t taille = 0;
    uint8_t *tampon = nullptr;
    if (nvs_get_blob(h, HIST_CLE, nullptr, &taille) == ESP_OK && taille >= 8 &&
            taille <= 8 + HISTORIQUE_TAILLE * sizeof(MesureBatterie)) {
        tampon = static_cast<uint8_t *>(heap_caps_malloc(taille, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (tampon != nullptr && nvs_get_blob(h, HIST_CLE, tampon, &taille) != ESP_OK) {
            heap_caps_free(tampon);
            tampon = nullptr;
        }
    }
    nvs_close(h);
    if (tampon == nullptr) {
        return;
    }
    uint32_t entete[2] = {};
    std::memcpy(entete, tampon, 8);
    const uint32_t nb = entete[1];
    if (s_hist == nullptr) {
        s_hist = static_cast<MesureBatterie *>(
            heap_caps_calloc(HISTORIQUE_TAILLE, sizeof(MesureBatterie), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (entete[0] == HIST_VERSION && nb <= HISTORIQUE_TAILLE && taille == 8 + nb * sizeof(MesureBatterie) &&
            s_hist != nullptr) {
        portENTER_CRITICAL(&s_hist_verrou);
        std::memcpy(s_hist, tampon + 8, nb * sizeof(MesureBatterie));
        s_hist_debut = 0;
        s_hist_nb = static_cast<int>(nb);
        portEXIT_CRITICAL(&s_hist_verrou);
        ESP_LOGI(TAG, "Historique de la batterie relu après le sommeil profond : %lu mesures",
                 static_cast<unsigned long>(nb));
    }
    heap_caps_free(tampon);
}

int touches()
{
    esp_lcd_touch_handle_t tp = bsp_touch_get_handle();
    if (tp == nullptr) {
        return 0;
    }
    if (esp_lcd_touch_read_data(tp) != ESP_OK) {
        return 0;
    }
    esp_lcd_touch_point_data_t points[1] = {};
    uint8_t n = 0;
    if (esp_lcd_touch_get_data(tp, points, &n, 1) != ESP_OK) {
        return 0;
    }
    return n;
}

// Interruptions de réveil, écran éteint. L'interruption est « au niveau » (seul type qui
// réveille de la veille légère) : la routine la coupe aussitôt et la tâche la remet quand la broche
// est revenue au repos.
// L'interruption du tactile sert d'abord à LVGL : esp_lvgl_port lit le tactile « sur événement »
// (LV_INDEV_MODE_EVENT), réveillé par cette interruption (front descendant). Son gestionnaire
// (esp_lcd_touch) est gardé et appelé par le nôtre : sans lui, écran allumé, plus aucun toucher,
// glissement ni appui n'arrivait à l'interface (erreur corrigée avant la version 2.0).
esp_lcd_touch_interrupt_callback_t s_isr_lvgl = nullptr;
esp_lcd_touch_handle_t s_tp = nullptr;

void isr_tactile(void *arg)
{
    if (!s_allume.load()) {
        // Écran éteint : interruption « au niveau » (réveil de la veille légère), coupée ici et
        // remise par la tâche quand la broche est revenue au repos.
        gpio_intr_disable(GPIO_TACTILE_INT);
        s_front_tactile_us.store(esp_timer_get_time());
        s_fronts_tactile.fetch_add(1);
        BaseType_t reveiller = pdFALSE;
        if (s_tache != nullptr) {
            vTaskNotifyGiveFromISR(s_tache, &reveiller);
        }
        if (reveiller == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
    if (s_isr_lvgl != nullptr) {
        s_isr_lvgl(static_cast<esp_lcd_touch_handle_t>(arg));
    }
}

// Écran allumé : la broche INT redevient celle d'origine (front descendant, interruption active)
// pour LVGL.
void tactile_pour_lvgl()
{
    gpio_wakeup_disable(GPIO_TACTILE_INT);
    gpio_set_intr_type(GPIO_TACTILE_INT, GPIO_INTR_NEGEDGE);
    gpio_intr_enable(GPIO_TACTILE_INT);
    s_tactile_arme = false;
}

void isr_reveil(void *arg)
{
    const gpio_num_t broche = static_cast<gpio_num_t>(reinterpret_cast<intptr_t>(arg));
    gpio_intr_disable(broche);
    BaseType_t reveiller = pdFALSE;
    if (s_tache != nullptr) {
        vTaskNotifyGiveFromISR(s_tache, &reveiller);
    }
    portYIELD_FROM_ISR(reveiller);
}

void armer(gpio_num_t broche, bool &arme, bool oui)
{
    if (oui == arme) {
        return;
    }
    if (oui) {
        const gpio_int_type_t niveau = broche == GPIO_PWR ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL;
        gpio_wakeup_enable(broche, niveau);   // règle aussi le type d'interruption
        gpio_intr_enable(broche);
    } else {
        gpio_intr_disable(broche);
        gpio_wakeup_disable(broche);
    }
    arme = oui;
}

void configurer_interruptions()
{
    const esp_log_level_t niveau_gpio = esp_log_level_get("gpio");
    esp_log_level_set("gpio", ESP_LOG_NONE);   // « déjà installé » n'est pas une erreur ici
    const esp_err_t err = gpio_install_isr_service(0);
    esp_log_level_set("gpio", niveau_gpio);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Service d'interruptions : %s", esp_err_to_name(err));
    }
    for (gpio_num_t b : {GPIO_BOOT, GPIO_PWR}) {
        gpio_intr_disable(b);
        gpio_isr_handler_add(b, isr_reveil, reinterpret_cast<void *>(static_cast<intptr_t>(b)));
    }
    // Tactile : notre gestionnaire remplace celui d'esp_lcd_touch et l'appelle (voir isr_tactile).
    s_tp = bsp_touch_get_handle();
    if (s_tp != nullptr && s_tp->config.int_gpio_num == GPIO_TACTILE_INT) {
        s_isr_lvgl = s_tp->config.interrupt_callback;
        gpio_isr_handler_add(GPIO_TACTILE_INT, isr_tactile, s_tp);
        if (s_allume.load()) {
            tactile_pour_lvgl();
        }
    } else {
        ESP_LOGW(TAG, "Broche INT du tactile introuvable : réveil par le tactile seulement par lecture");
    }
    esp_sleep_enable_gpio_wakeup();
}

// Interruption du capteur de mouvement (GPIO21), écran éteint, « Geste du poignet ».
void isr_geste(void *arg)
{
    (void)arg;
    gpio_intr_disable(GPIO_GESTE_INT);
    s_front_geste_us.store(esp_timer_get_time());
    s_fronts_geste.fetch_add(1);
    BaseType_t reveiller = pdFALSE;
    if (s_tache != nullptr) {
        vTaskNotifyGiveFromISR(s_tache, &reveiller);
    }
    portYIELD_FROM_ISR(reveiller);
}

// La sortie INT du capteur change de niveau à chaque mouvement (ou envoie une impulsion, selon la
// version) : la broche est armée sur le niveau opposé à celui lu maintenant, ce qui marche dans les
// deux cas. Broche configurée (entrée sans tirage, le capteur la pilote) seulement au premier emploi.
void armer_geste(bool oui)
{
    if (!oui) {
        if (s_geste_arme) {
            gpio_intr_disable(GPIO_GESTE_INT);
            gpio_wakeup_disable(GPIO_GESTE_INT);
            s_geste_arme = false;
        }
        return;
    }
    if (s_geste_arme) {
        return;
    }
    if (!s_geste_broche_prete) {
        gpio_config_t cfg = {};
        cfg.pin_bit_mask = 1ULL << GPIO_GESTE_INT;
        cfg.mode = GPIO_MODE_INPUT;
        cfg.pull_up_en = GPIO_PULLUP_DISABLE;
        cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
        cfg.intr_type = GPIO_INTR_DISABLE;
        gpio_config(&cfg);
        if (!s_geste_isr) {
            s_geste_isr = gpio_isr_handler_add(GPIO_GESTE_INT, isr_geste, nullptr) == ESP_OK;
        }
        s_geste_broche_prete = true;
    }
    const int niveau = gpio_get_level(GPIO_GESTE_INT);
    gpio_wakeup_enable(GPIO_GESTE_INT, niveau ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL);
    gpio_intr_enable(GPIO_GESTE_INT);
    s_geste_arme = true;
}

// Capteur arrêté et broche rendue (tirage vers le haut, entrée coupée : rien ne flotte ni ne consomme
// quand le capteur ne pilote plus sa sortie INT).
void arreter_geste()
{
    armer_geste(false);
    s_geste.arreter();
    s_geste_sim = 0;
    if (geste_capteur_actif()) {
        geste_capteur_couper();
    }
    if (s_geste_broche_prete) {
        gpio_reset_pin(GPIO_GESTE_INT);
        s_geste_broche_prete = false;
    }
}

void desarmer_tout()
{
    armer(GPIO_TACTILE_INT, s_tactile_arme, false);
    armer(GPIO_BOOT, s_boot_arme, false);
    armer(GPIO_PWR, s_pwr_arme, false);
    armer_geste(false);
}

// Écran éteint, la tâche LVGL est suspendue. Avec ses minuteurs arrêtés
// (lvgl_port_stop), lv_timer_handler() rend 1 ms et la tâche tournait toutes les 1 à 2 ms sans fin :
// le processeur ne pouvait jamais passer en veille légère. Suspendue sous le verrou LVGL, elle n'est
// ni en train de dessiner ni en train de lire le tactile.
TaskHandle_t s_tache_lvgl = nullptr;
bool s_lvgl_suspendue = false;

void lvgl_suspendre()
{
    if (s_tache_lvgl == nullptr) {
        s_tache_lvgl = xTaskGetHandle("taskLVGL");
    }
    if (s_tache_lvgl == nullptr || s_lvgl_suspendue) {
        return;
    }
    if (bsp_display_lock(1000)) {
        vTaskSuspend(s_tache_lvgl);
        s_lvgl_suspendue = true;
        bsp_display_unlock();
    } else {
        ESP_LOGW(TAG, "Verrou LVGL non obtenu : tâche LVGL non suspendue");
    }
}

void lvgl_reprendre()
{
    if (s_lvgl_suspendue && s_tache_lvgl != nullptr) {
        vTaskResume(s_tache_lvgl);
        s_lvgl_suspendue = false;
    }
}

void eteindre_maintenant()
{
    if (!s_allume.load()) {
        return;
    }
    // Le cadran est remis avant l'extinction : au rallumage, c'est lui qui apparaît.
    // Sauf « au poignet » (l'application ouverte continue écran éteint).
    if (!s_poignet.load() && bsp_display_lock(500)) {
        cadran_afficher();
        bsp_display_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(120)); // la tâche LVGL dessine le cadran avant l'arrêt
    lvgl_port_stop();
    lvgl_suspendre();
    bsp_display_sleep();
    // Économies écran éteint (chacune coupable par « eco »).
    lire_eco();
    // Écran éteint, le contrôleur tactile ne répond pas toujours (veille « monitor ») : pas de messages
    // d'erreur.
    esp_log_level_set("FT5x06", ESP_LOG_NONE);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    lire_mode_reveil();
    const bool tapoter = s_mode_reveil.load() == static_cast<uint8_t>(Reveil::TAPOTER);
    if (!tapoter) {
        // Le tactile ne réveille plus rien : interruption de GPIO38 coupée (aussi comme
        // réveil de la veille légère) et contrôleur en hibernation (10 µA d'après FocalTech, aucune
        // réaction au contact d'une manche ; il n'en sort que par sa broche RESET, au rallumage).
        gpio_intr_disable(GPIO_TACTILE_INT);
        gpio_wakeup_disable(GPIO_TACTILE_INT);
        s_tactile_arme = false;
    }
    if (!tapoter && geste_hiberner_tactile()) {
        const esp_err_t err = bsp_touch_hiberner();
        s_tactile_hiberne = err == ESP_OK;
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Tactile non mis en hibernation : %s", esp_err_to_name(err));
        }
    } else if (eco(ECO_TACTILE)) {
        const esp_err_t err = bsp_touch_ecrire_registre(0xA5, 0x01);   // veille « monitor »
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Tactile non mis en veille monitor : %s", esp_err_to_name(err));
        }
    }
    if (eco(ECO_BROCHES)) {
        tenir_broches(true);
    }
    if (eco(ECO_RAILS) && !s_poignet.load()) {
        const esp_err_t err = brookesia::system_status::set_unused_ldo_off(true);
        s_rails_coupes = err == ESP_OK;
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Sorties inutilisées de l'AXP2101 non coupées : %s", esp_err_to_name(err));
        }
    }
    if (s_couper_aldo2.load()) {
        const esp_err_t err = brookesia::system_status::set_display_power(false);
        if (err == ESP_OK) {
            s_aldo2_coupe = true;
            ESP_LOGI(TAG, "ALDO2 (alimentation de l'écran) coupée");
        } else {
            ESP_LOGW(TAG, "ALDO2 non coupée : %s", esp_err_to_name(err));
        }
    }
    s_allume.store(false);
    s_extinction_courte = false;
    s_detecteur.remettre_a_zero();
    s_fronts_vus = s_fronts_tactile.load();
    s_eteint_us = esp_timer_get_time();
    brookesia::system_status::set_display_on(false);
    // Écran éteint, le contrôleur tactile ne répond pas toujours : pas de messages d'erreur.
    esp_log_level_set("FT5x06", ESP_LOG_NONE);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    ESP_LOGI(TAG, "Écran éteint");
}

void allumer_maintenant(Cause cause, const char *detail = nullptr)
{
    if (s_allume.load()) {
        return;
    }
    const int64_t t0 = esp_timer_get_time();
    desarmer_tout();
    tactile_pour_lvgl();   // LVGL retrouve l'interruption du tactile
    configurer_pm(false);
    s_image_t0_us.store(t0);
    int64_t t_aldo2 = 0;
    if (s_aldo2_coupe) {
        brookesia::system_status::set_display_power(true);
        vTaskDelay(pdMS_TO_TICKS(20));
        const esp_err_t err = bsp_display_reinit();
        t_aldo2 = esp_timer_get_time() - t0;
        ESP_LOGI(TAG, "ALDO2 rallumée, écran réinitialisé : %s (%lld ms)", esp_err_to_name(err),
                 static_cast<long long>(t_aldo2 / 1000));
        s_aldo2_coupe = false;
    }
    int luminosite = bsp_display_brightness_get();
    if (luminosite < 20 || luminosite > 100) {
        luminosite = 60;
    }
    if (s_cycles_noir.load()) {
        luminosite = 0;   // Essai de cycles sans lumière
    }
    // Écran réveillé lumière ÉTEINTE ; la lumière ne revient qu'une fois la bonne heure dessinée
    // (sinon l'image gardée par l'écran, l'heure de l'extinction, se voyait un instant).
    bsp_display_wake(0);
    // Broches rendues à ESP-IDF, tactile en mode actif, sorties de l'AXP2101 remises.
    tenir_broches(false);
    if (s_rails_coupes) {
        brookesia::system_status::set_unused_ldo_off(false);
        s_rails_coupes = false;
    }
    // Tactile sorti de l'hibernation (broche RESET), capteur de mouvement arrêté.
    if (s_tactile_hiberne) {
        const esp_err_t err = bsp_touch_reveiller();
        s_tactile_hiberne = false;
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Tactile : sortie d'hibernation incomplète : %s", esp_err_to_name(err));
        }
    }
    arreter_geste();
    s_geste_echec = false;
    // Heure du processeur remise sur la RTC si elle a dérivé (≈ 1 ms, une fois par minute au plus),
    // avant que le cadran ne soit redessiné.
    temps_recaler_rtc();
    // Le doigt qui a rallumé l'écran ne doit rien toucher : on attend qu'il se lève.
    for (int i = 0; i < 20 && touches() > 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    esp_log_level_set("FT5x06", ESP_LOG_INFO);
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_INFO);
    lvgl_reprendre();
    lvgl_port_resume();
    uint32_t dessins_avant = s_dessins.load();
    if (bsp_display_lock(500)) {
        cadran_ignorer_toucher_ms(400);
        if (!s_poignet.load()) {
            cadran_afficher();
        }
        lv_display_trigger_activity(s_display);
        cadran_rafraichir();   // Heure à jour avant d'allumer la lumière
        lv_obj_invalidate(lv_display_get_screen_active(s_display));
        dessins_avant = s_dessins.load();
        bsp_display_unlock();
    }
    // La tâche LVGL redessine l'heure (pas lv_refr_now ici : pile trop petite, plantage constaté).
    // 60 ms fixes ne suffisaient pas toujours (l'ancienne heure se voyait encore) : on attend le premier dessin
    // terminé après l'invalidation (LV_EVENT_REFR_READY), 300 ms au plus, puis on allume la lumière.
    {
        const int64_t t_dessin = esp_timer_get_time();
        while (s_dessins.load() == dessins_avant && esp_timer_get_time() - t_dessin < 300000) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        s_attente_dessin_ms = static_cast<uint32_t>((esp_timer_get_time() - t_dessin) / 1000);
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    bsp_display_brightness_set(luminosite);
    s_allume.store(true);
    brookesia::system_status::set_display_on(true);
    s_reveils.fetch_add(1);
    verifier_jour();
    if (cause == Cause::BOUTON) {
        s_jour_bouton.fetch_add(1);
    } else if (cause == Cause::ECRAN) {
        s_jour_ecran.fetch_add(1);
    } else if (cause == Cause::GESTE) {
        s_jour_geste.fetch_add(1);
    }
    // Rallumé par l'écran : 3 s seulement si aucun vrai appui ne suit (pas « au poignet »,
    // où l'écran garde le délai normal). De même après un geste du poignet.
    s_extinction_courte = (cause == Cause::ECRAN || cause == Cause::GESTE) && !s_poignet.load();
    s_allume_us = esp_timer_get_time();
    s_delai_allumage_ms = static_cast<uint32_t>((s_allume_us - t0) / 1000);
    std::snprintf(s_derniere_cause, sizeof(s_derniere_cause), "%s",
                  detail != nullptr ? detail
                                    : (cause == Cause::BOUTON ? "bouton"
                                       : (cause == Cause::ECRAN ? "écran" : (cause == Cause::GESTE ? "geste" : "outil USB"))));
    ESP_LOGI(TAG, "Écran rallumé par %s (luminosité %d %%, %lu ms, dessin attendu %lu ms)%s", s_derniere_cause, luminosite,
             static_cast<unsigned long>(s_delai_allumage_ms), static_cast<unsigned long>(s_attente_dessin_ms),
             s_poignet.load() ? ", application gardée" : "");
}

void configurer_boutons()
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << GPIO_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    // PWR : tirage et inverseur sur la carte, pas de tirage interne (comme ButtonTest).
    cfg.pin_bit_mask = 1ULL << GPIO_PWR;
    cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&cfg);
}

// Vrai si le Bluetooth (AtorSpeed) tourne.
bool bluetooth_actif()
{
    return obd_actif();
}

// Sommeil profond (le processeur s'arrête, la montre redémarre au réveil).
void entrer_sommeil_profond(uint32_t minuterie_s)
{
    // Défaut de la version 2.0 : sur batterie, la veille légère automatique (gestion d'énergie) arme sa
    // propre minuterie de réveil (esp_sleep_enable_timer_wakeup, dans vApplicationSleep) à chaque veille.
    // Elle tournait pendant les attentes ci-dessous, APRÈS esp_sleep_disable_wakeup_source() : le sommeil
    // profond partait avec une minuterie de quelques ms et la montre redémarrait aussitôt (dormi 0 à 1 s).
    // Sur USB, pas de veille légère : les essais passaient. Correction : veille légère interdite dès le
    // début, et sources de réveil réglées en tout dernier, sans aucune attente avant esp_deep_sleep_start().
    configurer_pm(false);
    brookesia::system_status::Snapshot snap = {};
    brookesia::system_status::get_snapshot(snap);
    journal_batterie(true, 1);
    sauver_historique();
    s_rtc_sommeil.magique = MAGIQUE_SOMMEIL;
    s_rtc_sommeil.heure = static_cast<int64_t>(time(nullptr));
    s_rtc_sommeil.mv = static_cast<int16_t>(snap.battery_valid ? snap.battery_voltage_mv : 0);
    s_rtc_sommeil.minutes = static_cast<uint16_t>(s_sommeil_min);
    s_rtc_sommeil.nombre += 1;
    ESP_LOGI(TAG, "Sommeil profond (%s) : réveil par PWR ou BOOT%s", minuterie_s > 0 ? "essai" : "délai écoulé",
             minuterie_s > 0 ? " ou par la minuterie" : "");
    // Capteur de mouvement arrêté (le geste du poignet ne réveille pas d'un sommeil profond).
    arreter_geste();
    // Tactile en hibernation (il ne peut pas réveiller : sa broche INT n'est pas une broche RTC).
    // L'alimentation de l'écran (ALDO2) n'est plus coupée : coupée, avec les broches reliées à l'écran non
    // alimenté, la montre consommait environ 10 mA de plus ; l'écran reste en sommeil.
    // Pas deux fois (déjà en hibernation hors « Tapoter » : il ne répond plus, et une nouvelle demande le
    // remettrait à zéro pour rien, 140 ms).
    if (!s_tactile_hiberne) {
        bsp_touch_hiberner();
    }
    // Sorties inutilisées de l'AXP2101 laissées coupées, comme écran éteint (bsp_alim_ecran_remettre les
    // rallume au démarrage).
    brookesia::system_status::set_unused_ldo_off(true);
    vTaskDelay(pdMS_TO_TICKS(50));
    // Broches gardées pendant le sommeil : remises à zéro de l'écran et du tactile hautes,
    // sélection de l'écran haute, amplificateur coupé.
    gpio_set_level(GPIO_NUM_46, 0);
    for (gpio_num_t b : {GPIO_NUM_8, GPIO_NUM_9, GPIO_NUM_12, GPIO_NUM_46}) {
        gpio_hold_en(b);
    }
    // Horloge et données de l'écran, horloges et sortie du son tenues aussi (au niveau actuel).
    if (eco(ECO_BROCHES)) {
        for (gpio_num_t b : BROCHES_TENUES) {
            gpio_hold_en(b);
        }
    }
    {
        uint32_t masque = 0;
        rtc_gpio_init(GPIO_VIBREUR);
        rtc_gpio_set_direction(GPIO_VIBREUR, RTC_GPIO_MODE_DISABLED);
        rtc_gpio_pullup_dis(GPIO_VIBREUR);
        rtc_gpio_pulldown_en(GPIO_VIBREUR);
        rtc_gpio_hold_en(GPIO_VIBREUR);
        masque |= 1U << GPIO_VIBREUR;
        for (gpio_num_t b : BROCHES_ISOLEES_VARIANTE) {
            rtc_gpio_init(b);
            rtc_gpio_isolate(b);   // ni entrée, ni sortie, ni tirage ; tenue
            masque |= 1U << b;
        }
        s_rtc_broches_rtc = masque;
    }
    gpio_deep_sleep_hold_en();
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(20));
    // Plus aucune attente à partir d'ici : sources de réveil réglées en dernier.
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);              // minuterie de la veille légère comprise
    esp_sleep_enable_ext0_wakeup(GPIO_PWR, 1);                          // PWR : haut quand enfoncé
    esp_sleep_enable_ext1_wakeup_io(1ULL << GPIO_BOOT, ESP_EXT1_WAKEUP_ANY_LOW);   // BOOT : bas
    if (minuterie_s > 0) {
        esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(minuterie_s) * 1000000ULL);   // essai seulement
    }
    esp_deep_sleep_start();
}

bool sommeil_profond_permis()
{
    return !s_poignet.load() && !s_garder.load() && !s_suspendu.load() && !bluetooth_actif() &&
           !s_wifi_jour_en_cours.load() && sur_batterie() && s_essai_ls_fin_us.load() == 0;
}

// Wi-Fi de la nuit (tâche à part, 30 s au plus).
void tache_wifi_jour(void *arg)
{
    (void)arg;
    const int64_t debut = esp_timer_get_time();
    const int synchros_avant = temps_nb_synchro();
    ESP_LOGI(TAG, "Mise à l'heure de la nuit : Wi-Fi allumé (30 s au plus)");
    brookesia::system_status::set_wifi_temporary(true);
    bool connecte = false;
    bool relance = false;
    while (esp_timer_get_time() - debut < static_cast<int64_t>(WIFI_JOUR_MAX_MS) * 1000) {
        wifi_ap_record_t ap = {};
        connecte = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
        if (connecte && !relance) {
            vTaskDelay(pdMS_TO_TICKS(1500));   // adresse IP
            if (esp_sntp_enabled()) {
                esp_sntp_restart();            // déjà lancé un autre jour : nouvelle demande tout de suite
            }
            relance = true;
        }
        if (temps_nb_synchro() != synchros_avant) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    const bool ok = temps_nb_synchro() != synchros_avant;
    brookesia::system_status::set_wifi_temporary(false);
    ESP_LOGI(TAG, "Mise à l'heure de la nuit : %s en %lld s, Wi-Fi recoupé",
             ok ? "heure reçue" : (connecte ? "connecté mais pas d'heure" : "pas de connexion"),
             static_cast<long long>((esp_timer_get_time() - debut) / 1000000));
    s_wifi_jour_en_cours.store(false);
    vTaskDelete(nullptr);
}

void lancer_wifi_jour()
{
    if (s_wifi_jour_en_cours.exchange(true)) {
        return;
    }
    if (xTaskCreatePinnedToCore(tache_wifi_jour, "wifi_jour", 4096, nullptr, 2, nullptr, tskNO_AFFINITY) != pdPASS) {
        s_wifi_jour_en_cours.store(false);
    }
}

void verifier_wifi_jour()
{
    lire_reglages_veille();
    if (!s_wifi_jour || !temps_valide() || s_wifi_jour_en_cours.load()) {
        return;
    }
    brookesia::system_status::Snapshot snap = {};
    if (brookesia::system_status::get_snapshot(snap) && snap.wifi_enabled) {
        return;   // Wi-Fi déjà allumé par le réglage : l'heure se met déjà à jour
    }
    const time_t maintenant = time(nullptr);
    struct tm t = {};
    localtime_r(&maintenant, &t);
    const int jour = (t.tm_year + 1900) * 1000 + t.tm_yday;
    if (t.tm_hour == HEURE_WIFI_JOUR && s_wifi_jour_fait != jour) {
        s_wifi_jour_fait = jour;
        lancer_wifi_jour();
    }
}

// N cycles éteindre / rallumer ; après chaque rallumage, la broche INT du tactile (38), les
// registres du tactile, les sorties de l'AXP2101 doivent être revenus exactement comme avant l'essai, et
// le signal TE de l'écran doit battre (écran éteint : aucun front).
void essai_cycles(int n)
{
    if (!s_allume.load()) {
        allumer_maintenant(Cause::AUTRE, "essai cycles");
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    const int luminosite = bsp_display_brightness_get();
    static const uint8_t REGS[] = {0xA5, 0x86, 0x87, 0x88, 0x89};
    int ref[5];
    for (int k = 0; k < 5; ++k) {
        ref[k] = bsp_touch_lire_registre(REGS[k]);
    }
    uint8_t ref90 = 0, ref91 = 0;
    brookesia::system_status::read_pmu_registers(0x90, &ref90, 1);
    brookesia::system_status::read_pmu_registers(0x91, &ref91, 1);
    const uint32_t ref_type = GPIO.pin[38].int_type;
    const uint32_t ref_ena = GPIO.pin[38].int_ena;
    const uint32_t ref_wake = GPIO.pin[38].wakeup_enable;
    int illisible = 0;
    int bons = 0, mauvais_tactile = 0, mauvais_broche = 0, mauvais_axp = 0, te_eteint = 0, te_absent = 0;
    uint32_t delai_max = 0, delai_total = 0, image_max = 0;
    int off90_mauvais = 0;
    s_cycles_noir.store(true);
    for (int i = 0; i < n; ++i) {
        eteindre_maintenant();
        vTaskDelay(pdMS_TO_TICKS(150));
        if (compter_te(60) != 0) {
            ++te_eteint;
        }
        if (eco(ECO_RAILS) && !s_poignet.load()) {
            uint8_t v = 0;
            brookesia::system_status::read_pmu_registers(0x90, &v, 1);
            if (v != (ref90 & 0x03)) {
                ++off90_mauvais;
            }
        }
        allumer_maintenant(Cause::AUTRE, "essai cycles");
        delai_total += s_delai_allumage_ms;
        if (s_delai_allumage_ms > delai_max) {
            delai_max = s_delai_allumage_ms;
        }
        vTaskDelay(pdMS_TO_TICKS(60));
        if (s_delai_image_ms.load() > image_max) {
            image_max = s_delai_image_ms.load();
        }
        if (compter_te(60) == 0) {
            ++te_absent;
        }
        bool ok = true;
        // Registres du tactile : comparés seulement s'il répond (en veille « monitor », il ne répond pas
        // tant qu'aucun doigt ne l'a réveillé ; A5h est 0 ou 1 selon qu'il est actif ou en veille).
        int lu[5];
        for (int k = 0; k < 5; ++k) {
            lu[k] = bsp_touch_lire_registre(REGS[k]);
        }
        if (lu[1] < 0) {
            ++illisible;
        } else {
            for (int k = 0; k < 5; ++k) {
                if (ref[k] < 0) {
                    ref[k] = lu[k];   // première lecture réussie : référence
                }
            }
            for (int k = 1; k < 5; ++k) {
                if (lu[k] != ref[k]) {
                    ok = false;
                    ++mauvais_tactile;
                    break;
                }
            }
            if (lu[0] != 0 && lu[0] != 1) {
                ok = false;
                ++mauvais_tactile;
            }
        }
        if (GPIO.pin[38].int_type != ref_type || GPIO.pin[38].int_ena != ref_ena ||
                GPIO.pin[38].wakeup_enable != ref_wake || gpio_get_level(GPIO_TACTILE_INT) != 1) {
            ok = false;
            ++mauvais_broche;
        }
        uint8_t v90 = 0, v91 = 0;
        brookesia::system_status::read_pmu_registers(0x90, &v90, 1);
        brookesia::system_status::read_pmu_registers(0x91, &v91, 1);
        if (v90 != ref90 || v91 != ref91) {
            ok = false;
            ++mauvais_axp;
        }
        if (ok) {
            ++bons;
        }
    }
    s_cycles_noir.store(false);
    bsp_display_brightness_set(luminosite);
    std::snprintf(s_cycles_resultat, sizeof(s_cycles_resultat),
                  "%d cycles : %d bons ; tactile illisible %d (veille monitor), ecarts tactile %d, broche INT %d, AXP2101 %d (eteint : 90h faux %d) ; "
                  "TE eteint %d, TE absent allume %d ; rallumage moyen %lu ms, max %lu ms, image max %lu ms ; "
                  "reference tactile A5=%d 86=%d 87=%d 88=%d 89=%d, INT type=%lu active=%lu reveil=%lu, 90h=%02X 91h=%02X",
                  n, bons, illisible, mauvais_tactile, mauvais_broche, mauvais_axp, off90_mauvais, te_eteint, te_absent,
                  static_cast<unsigned long>(n > 0 ? delai_total / n : 0), static_cast<unsigned long>(delai_max),
                  static_cast<unsigned long>(image_max), ref[0], ref[1], ref[2], ref[3], ref[4],
                  static_cast<unsigned long>(ref_type), static_cast<unsigned long>(ref_ena),
                  static_cast<unsigned long>(ref_wake), ref90, ref91);
    ESP_LOGI(TAG, "Essai : %s", s_cycles_resultat);
    eteindre_maintenant();
}

void tache(void *arg)
{
    (void)arg;
    s_tache = xTaskGetCurrentTaskHandle();
    configurer_boutons();
    configurer_interruptions();
    installer_stats_veille();
    lire_reglages_veille();
    if (s_demarrage[0] != '\0') {
        ESP_LOGI(TAG, "%s", s_demarrage);
    }
    bool boot_avant = false;
    bool pwr_avant = false;
    // Au démarrage, ignorer un bouton déjà enfoncé.
    vTaskDelay(pdMS_TO_TICKS(500));
    boot_avant = gpio_get_level(GPIO_BOOT) == 0;
    pwr_avant = gpio_get_level(GPIO_PWR) == 1;
    mesurer_veille_legere();

    while (true) {
        const int cycles = s_cycles_demande.exchange(0);
        if (cycles > 0) {
            essai_cycles(cycles);
        }
        const bool boot = gpio_get_level(GPIO_BOOT) == 0;
        const bool pwr = gpio_get_level(GPIO_PWR) == 1;
        const bool boot_appui = boot && !boot_avant;
        const bool pwr_appui = pwr && !pwr_avant;
        boot_avant = boot;
        pwr_avant = pwr;
        uint32_t attente_ms = PERIODE_MS;

        if (s_allume.load()) {
            bool eteindre = s_demande_eteindre.exchange(false);
            if (pwr_appui) {
                eteindre = true;
            }
            if (boot_appui && bsp_display_lock(200)) {
                cadran_basculer();          // BOOT : cadran <-> applications
                lv_display_trigger_activity(s_display);
                bsp_display_unlock();
            }
            lire_extinction();
            if (!eteindre && !s_garder.load() && !s_suspendu.load() && (s_extinction_s > 0 || s_extinction_courte) &&
                    bsp_display_lock(100)) {
                const uint32_t inactif_ms = lv_display_get_inactive_time(s_display);
                bsp_display_unlock();
                uint32_t delai_ms = s_extinction_s * 1000U;
                if (s_extinction_courte) {
                    // Un vrai appui après le rallumage (activité LVGL plus récente que le rallumage) :
                    // on revient au délai réglé.
                    const int64_t depuis_ms = (esp_timer_get_time() - s_allume_us) / 1000;
                    if (depuis_ms - static_cast<int64_t>(inactif_ms) > 100) {
                        s_extinction_courte = false;
                        ESP_LOGI(TAG, "Vrai appui après le rallumage : délai normal");
                    } else {
                        delai_ms = EXTINCTION_COURTE_MS;
                    }
                }
                eteindre = delai_ms > 0 && inactif_ms > delai_ms;
                if (eteindre && s_extinction_courte) {
                    ESP_LOGI(TAG, "Aucun appui après le rallumage par l'écran : extinction après 3 s");
                }
            }
            s_demande_allumer.store(false);
            if (eteindre) {
                eteindre_maintenant();
                attente_ms = 0;
            }
        } else {
            Cause cause = Cause::AUCUNE;
            const char *detail = nullptr;
            const int64_t maintenant_us = esp_timer_get_time();
            const uint32_t t_ms = static_cast<uint32_t>(maintenant_us / 1000);
            lire_mode_reveil();
            const uint8_t reglage = s_mode_reveil.load();
            const bool poignet = reglage == static_cast<uint8_t>(Reveil::POIGNET);
            const reveil::Mode mode = mode_detecteur(reglage);
            if (mode != s_detecteur.mode()) {
                s_detecteur.configurer(mode);
            }
            if (mode != reveil::Mode::JAMAIS && s_tactile_hiberne) {
                // Réglage passé à « Tapoter » écran éteint (outil USB) : tactile réveillé.
                s_tactile_hiberne = false;
                bsp_touch_reveiller();
                if (eco(ECO_TACTILE)) {
                    bsp_touch_ecrire_registre(0xA5, 0x01);   // veille « monitor »
                }
            }
            const bool virtuel = s_virtuel_fin_us.load() > maintenant_us;
            if (s_demande_allumer.exchange(false)) {
                cause = Cause::AUTRE;
            } else if (boot_appui || pwr_appui) {
                cause = Cause::BOUTON;
                detail = boot_appui ? "BOOT" : "PWR";
            } else if (mode != reveil::Mode::JAMAIS) {
                // Mode « Jamais » : le tactile n'est plus interrogé du tout.
                const uint32_t fronts = s_fronts_tactile.load();
                const bool front = fronts != s_fronts_vus;
                s_fronts_vus = fronts;
                if (front || virtuel || s_detecteur.interroger_vite() || s_detecteur.attend_lever()) {
                    int32_t x = 0, y = 0;
                    const bool contact = lire_contact(x, y);
                    const uint32_t t_front = static_cast<uint32_t>(s_front_tactile_us.load() / 1000);
                    const reveil::Resultat r = s_detecteur.lecture(t_ms, contact, x, y,
                                                                   front && !s_detecteur.attend_lever(), t_front);
                    if (r == reveil::Resultat::REVEIL) {
                        cause = Cause::ECRAN;
                        detail = mode == reveil::Mode::DOUBLE ? "double appui" : "appui";
                    } else if (r == reveil::Resultat::IGNORE) {
                        verifier_jour();
                        s_jour_ignores.fetch_add(1);
                    }
                }
            }
            // Geste du poignet. Capteur en marche seulement dans ce réglage (écran éteint).
            if (cause == Cause::AUCUNE) {
                if (poignet && !geste_capteur_actif() && !s_geste_echec) {
                    if (!geste_capteur_armer()) {
                        s_geste_echec = true;    // pas de nouvel essai avant le prochain rallumage
                        ++s_geste_echecs;
                    }
                } else if (!poignet && geste_capteur_actif()) {
                    arreter_geste();
                }
                const uint32_t fronts = s_fronts_geste.load();
                const bool front = fronts != s_fronts_geste_vus;
                s_fronts_geste_vus = fronts;
                const int sim = s_geste_sim_demande.exchange(0);
                if (!s_geste.en_cours() && (sim != 0 || (front && poignet && geste_capteur_actif()))) {
                    s_geste_sim = sim;
                    ++s_geste_fenetres;
                    s_geste_fenetre_us = sim == 0 ? s_front_geste_us.load() : esp_timer_get_time();
                    s_geste_premiere_vue = false;
                    s_geste_trace[0] = 0;
                    s_geste_trace_n = 0;
                    s_geste_trace_mesures = 0;
                    if (sim == 0) {
                        geste_capteur_statut();   // STATUS1 lu : indication du capteur effacée
                        // Aucune mesure en « Wake on Motion » : mesures sorties le temps du geste.
                        if (!geste_capteur_mode_mesure()) {
                            ++s_geste_echecs;
                        }
                    }
                    s_geste.commencer(t_ms, geste_seuils());
                }
                if (s_geste.en_cours()) {
                    int32_t e[3] = {0, 0, 0};
                    bool lu = true;
                    if (s_geste_sim == 1) {
                        // Le bras arrive d'abord (hors position), puis montre regardée.
                        if (s_geste.mesures_vues() < geste::MESURES_DEBUT) {
                            e[0] = 300; e[1] = -700; e[2] = 600;   // bras qui monte
                        } else {
                            e[0] = 50; e[1] = 500; e[2] = 850;     // montre regardée (haut de l'écran relevé de 30°)
                        }
                    } else if (s_geste_sim == 2) {
                        e[0] = 0; e[1] = 0; e[2] = 1000;       // montre posée à plat
                    } else if (s_geste_sim == 3) {
                        e[0] = 158; e[1] = 325; e[2] = 946;    // Déjà en position (mains sur le volant)
                    } else {
                        int32_t c[3] = {0, 0, 0};
                        lu = geste_capteur_lire(c);
                        if (lu) {
                            geste::vers_ecran(geste_axes(), c, e);
                        } else {
                            ++s_geste_echecs;
                        }
                    }
                    if (lu) {
                        std::memcpy(s_geste_derniere, e, sizeof(e));
                        if (s_geste_trace_mesures < 8 && s_geste_trace_n < sizeof(s_geste_trace) - 24) {
                            const int k = std::snprintf(s_geste_trace + s_geste_trace_n, sizeof(s_geste_trace) - s_geste_trace_n,
                                                        "%s%ld,%ld,%ld", s_geste_trace_mesures ? " " : "",
                                                        static_cast<long>(e[0]), static_cast<long>(e[1]), static_cast<long>(e[2]));
                            if (k > 0) {
                                s_geste_trace_n += static_cast<size_t>(k);
                            }
                            ++s_geste_trace_mesures;
                        }
                        if (!s_geste_premiere_vue) {   // Délai entre l'interruption et la 1re mesure
                            s_geste_premiere_vue = true;
                            const int64_t d = (esp_timer_get_time() - s_geste_fenetre_us) / 1000;
                            s_geste_delai_ms = d < 0 ? 0 : static_cast<uint32_t>(d);
                            if (s_geste_delai_ms > s_geste_delai_max_ms) {
                                s_geste_delai_max_ms = s_geste_delai_ms;
                            }
                        }
                    }
                    const geste::Resultat r = lu ? s_geste.mesure(t_ms, e[0], e[1], e[2]) : s_geste.temps(t_ms);
                    if (r != geste::Resultat::ATTENTE && s_geste_sim == 0) {
                        ESP_LOGI(TAG, "Geste %s, premières mesures x,y,z (mg) : %s",
                                 r == geste::Resultat::ACCEPTE ? "ACCEPTÉ" : (s_geste.deja_en_position() ? "REFUSÉ déjà là" : "REFUSÉ"),
                                 s_geste_trace);
                    }
                    if (r == geste::Resultat::ACCEPTE) {
                        ++s_geste_acceptes;
                        cause = Cause::GESTE;
                        detail = s_geste_sim != 0 ? "geste simulé" : "geste du poignet";
                    } else if (r == geste::Resultat::REFUSE) {
                        ++s_geste_refuses;
                        if (s_geste.deja_en_position()) {
                            ++s_geste_deja;
                        }
                        verifier_jour();
                        s_jour_gestes_ignores.fetch_add(1);
                        ESP_LOGI(TAG, "Geste ignoré%s%s (%lu mesures, dernière x=%ld y=%ld z=%ld mg)",
                                 s_geste_sim != 0 ? " (simulé)" : "",
                                 s_geste.deja_en_position() ? " : déjà en position au début" : "",
                                 static_cast<unsigned long>(s_geste.mesures_vues()),
                                 static_cast<long>(s_geste_derniere[0]), static_cast<long>(s_geste_derniere[1]),
                                 static_cast<long>(s_geste_derniere[2]));
                    }
                    if (!s_geste.en_cours()) {
                        s_geste_sim = 0;
                    }
                }
                // Geste fini et écran toujours éteint : réveil par le mouvement remis.
                if (cause == Cause::AUCUNE && !s_geste.en_cours() && poignet && geste_capteur_en_mesure()) {
                    if (!geste_capteur_armer()) {
                        s_geste_echec = true;
                        ++s_geste_echecs;
                    }
                }
            }
            s_demande_eteindre.store(false);
            if (cause != Cause::AUCUNE) {
                s_detecteur.remettre_a_zero();
                allumer_maintenant(cause, detail);
            } else {
                const int64_t fin_essai = s_essai_ls_fin_us.load();
                const bool essai = fin_essai > maintenant_us;
                if (fin_essai != 0 && !essai) {
                    s_essai_ls_fin_us.store(0);
                }
                configurer_pm(essai || (!s_poignet.load() && sur_batterie()));

                // Réveils armés : tactile (sauf pendant un geste ou un contact qui dure, relus à
                // intervalles), PWR et BOOT (sauf tant qu'ils sont enfoncés).
                const bool int_basse = gpio_get_level(GPIO_TACTILE_INT) == 0;
                const bool geste = s_detecteur.interroger_vite() || virtuel;
                armer(GPIO_TACTILE_INT, s_tactile_arme,
                      mode != reveil::Mode::JAMAIS && !geste && !s_detecteur.attend_lever() && !int_basse);
                armer(GPIO_BOOT, s_boot_arme, !boot);
                armer(GPIO_PWR, s_pwr_arme, !pwr);
                // Capteur de mouvement (GPIO21), sauf pendant la mesure d'un geste.
                armer_geste(poignet && geste_capteur_actif() && !s_geste.en_cours());

                if (geste) {
                    attente_ms = PERIODE_GESTE_MS;
                } else if (s_geste.en_cours()) {
                    attente_ms = PERIODE_POIGNET_MS;
                } else if (s_detecteur.attend_lever() || (int_basse && mode != reveil::Mode::JAMAIS)) {
                    attente_ms = PERIODE_CONTACT_LONG_MS;
                } else if (boot || pwr) {
                    attente_ms = PERIODE_BOUTON_TENU_MS;
                } else {
                    attente_ms = ATTENTE_MAX_MS;
                }

                // Sommeil profond : essai demandé, ou écran éteint depuis le délai réglé.
                if (s_essai_profond_s.load() > 0 && maintenant_us >= s_essai_profond_quand_us.load()) {
                    const int64_t essai_profond = s_essai_profond_s.exchange(0);
                    if (essai_profond > 0) {
                        entrer_sommeil_profond(static_cast<uint32_t>(essai_profond));
                    }
                } else if (s_essai_profond_s.load() > 0) {
                    const int64_t reste_ms = (s_essai_profond_quand_us.load() - maintenant_us) / 1000 + 5;
                    if (reste_ms < static_cast<int64_t>(attente_ms)) {
                        attente_ms = static_cast<uint32_t>(reste_ms);
                    }
                }
                // s_sommeil_actif n'est vrai que pendant un essai « sommeil marche » (outil USB).
                lire_reglages_veille();
                if (s_sommeil_actif && s_sommeil_min > 0 && !geste && !s_geste.en_cours() &&
                        maintenant_us - s_eteint_us >= static_cast<int64_t>(s_sommeil_min) * 60 * 1000000 &&
                        sommeil_profond_permis()) {
                    entrer_sommeil_profond(0);
                }
            }
        }
        verifier_wifi_jour();
        journal_batterie(false);
        // Attente jusqu'à la prochaine chose à faire : journal de la batterie, ou une interruption.
        const int64_t avant_journal_ms = (s_journal_prochain_us - esp_timer_get_time()) / 1000 + 5;
        if (avant_journal_ms > 0 && static_cast<int64_t>(attente_ms) > avant_journal_ms) {
            attente_ms = static_cast<uint32_t>(avant_journal_ms);
        }
        if (attente_ms > 0) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(attente_ms));
        }
    }
}

} // namespace

uint32_t extinction_s()
{
    lire_extinction();
    return s_extinction_s;
}

void definir_extinction_s(uint32_t secondes)
{
    lire_extinction();
    s_extinction_s = secondes;
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u32(h, "extinction", secondes);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Extinction de l'écran : %lu s (0 = jamais)", static_cast<unsigned long>(secondes));
}

void veille_demarrer(lv_display_t *display)
{
    s_display = display;
    if (display != nullptr) {
        lv_display_add_event_cb(display, sur_dessin_fini, LV_EVENT_REFR_READY, nullptr);
    }
    if (bsp_display_lock(1000)) {
        lv_display_add_event_cb(display, sur_image, LV_EVENT_REFR_READY, nullptr);
        bsp_display_unlock();
    }
    lire_extinction();
    if (xTaskCreatePinnedToCore(tache, "montre_veille", 4096, nullptr, 3, nullptr, tskNO_AFFINITY) != pdPASS) {
        ESP_LOGE(TAG, "Tâche de veille non créée");
    }
}

namespace {
void reveiller_tache()
{
    if (s_tache != nullptr) {
        xTaskNotifyGive(s_tache);
    }
}
} // namespace

void veille_eteindre()
{
    s_demande_eteindre.store(true);
    reveiller_tache();
}

void veille_allumer()
{
    s_demande_allumer.store(true);
    reveiller_tache();
}

bool veille_ecran_allume()
{
    return s_allume.load();
}

void veille_garder_allume(bool garder)
{
    s_garder.store(garder);
}

void veille_suspendre(bool suspendre)
{
    s_suspendu.store(suspendre);
}

void veille_poignet(bool actif)
{
    // Écran allumé, la veille légère est déjà interdite (allumer_maintenant) ; écran éteint,
    // la tâche de veille la refuse tant que « au poignet » est actif.
    s_poignet.store(actif);
    ESP_LOGI(TAG, "Au poignet : %s", actif ? "oui (application gardée écran éteint)" : "non");
}

bool veille_poignet_actif()
{
    return s_poignet.load();
}

void veille_couper_aldo2(bool couper)
{
    s_couper_aldo2.store(couper);
}

void veille_essai_legere(uint32_t secondes)
{
    s_essai_ls_fin_us.store(esp_timer_get_time() + static_cast<int64_t>(secondes) * 1000000LL);
    s_demande_eteindre.store(true);
    reveiller_tache();
}

// Sommeil profond, Wi-Fi de la nuit, état de la veille.
void veille_demarrage()
{
    // Broches gardées pendant le sommeil profond : rendues avant que l'écran et le tactile
    // soient initialisés.
    gpio_deep_sleep_hold_dis();
    for (gpio_num_t b : {GPIO_NUM_8, GPIO_NUM_9, GPIO_NUM_12, GPIO_NUM_46}) {
        gpio_hold_dis(b);
    }
    for (gpio_num_t b : BROCHES_TENUES) {
        gpio_hold_dis(b);
    }
    // Broches passées aux fonctions RTC avant le sommeil profond : rendues au numérique.
    if (s_rtc_broches_rtc != 0) {
        for (int b = 0; b < 22; ++b) {
            if (s_rtc_broches_rtc & (1U << b)) {
                rtc_gpio_hold_dis(static_cast<gpio_num_t>(b));
                rtc_gpio_deinit(static_cast<gpio_num_t>(b));
            }
        }
        s_rtc_broches_rtc = 0;
    }
    // ALDO2 coupée pendant un sommeil profond (ou écran éteint, essai « aldo2 1 », avant un
    // redémarrage) : remise avant l'initialisation de l'écran.
    bsp_alim_ecran_remettre();
    const esp_sleep_wakeup_cause_t c = esp_sleep_get_wakeup_cause();
    if (esp_reset_reason() == ESP_RST_DEEPSLEEP && s_rtc_sommeil.magique == MAGIQUE_SOMMEIL) {
        const char *par = c == ESP_SLEEP_WAKEUP_EXT0 ? "PWR"
                          : (c == ESP_SLEEP_WAKEUP_EXT1 ? "BOOT" : (c == ESP_SLEEP_WAKEUP_TIMER ? "minuterie (essai)" : "?"));
        std::snprintf(s_demarrage, sizeof(s_demarrage), "Réveil du sommeil profond par %s (n° %lu, tension avant %d mV)",
                      par, static_cast<unsigned long>(s_rtc_sommeil.nombre), s_rtc_sommeil.mv);
        std::snprintf(s_derniere_cause, sizeof(s_derniere_cause), "sommeil profond, %s", par);
        // L'heure vient de la RTC (relue au démarrage, avant la 1re mesure de la batterie).
        s_reveil_a_noter = true;
    } else {
        std::snprintf(s_demarrage, sizeof(s_demarrage), "Démarrage (cause %d)", static_cast<int>(esp_reset_reason()));
    }
}

uint32_t sommeil_profond_min()
{
    lire_reglages_veille();
    return s_sommeil_actif ? s_sommeil_min : 0;
}

bool sommeil_profond_actif()
{
    lire_reglages_veille();
    return s_sommeil_actif;
}

uint32_t sommeil_profond_delai_min()
{
    lire_reglages_veille();
    return s_sommeil_min;
}

// ESSAI seulement (outil USB) : rien n'est écrit en NVS, tout est perdu au prochain démarrage.
void definir_sommeil_profond_actif(bool actif)
{
    lire_reglages_veille();
    s_sommeil_actif = actif;
    ESP_LOGI(TAG, "Sommeil profond automatique : %s (après %lu min)%s", actif ? "marche" : "arrêt",
             static_cast<unsigned long>(s_sommeil_min),
             actif ? " : ESSAI, non gardé, arrêt au prochain démarrage" : "");
}

// Délai de l'essai, 1 à 240 min, gardé en mémoire seulement (« sommeil_min » en NVS inchangé).
void definir_sommeil_profond_min(uint32_t minutes)
{
    lire_reglages_veille();
    if (minutes < 1 || minutes > 240) {
        ESP_LOGW(TAG, "Délai du sommeil profond refusé : %lu min (1 à 240)", static_cast<unsigned long>(minutes));
        return;
    }
    s_sommeil_min = minutes;
    ESP_LOGI(TAG, "Sommeil profond (essai) après %lu min (%s)", static_cast<unsigned long>(minutes),
             s_sommeil_actif ? "marche" : "arrêt");
}

bool heure_internet_jour()
{
    lire_reglages_veille();
    return s_wifi_jour;
}

void definir_heure_internet_jour(bool actif)
{
    lire_reglages_veille();
    s_wifi_jour = actif;
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "wifi_jour", actif ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Heure par Internet chaque jour (vers 4 h) : %s", actif ? "oui" : "non");
}

void veille_essai_profond(uint32_t secondes, bool veille_legere)
{
    // « veille_legere » : veille légère forcée 60 s, sommeil profond 8 s après (les conditions de la
    // batterie, même sur USB).
    const int64_t maintenant = esp_timer_get_time();
    if (veille_legere) {
        s_essai_ls_fin_us.store(maintenant + 60LL * 1000000LL);
        s_essai_profond_quand_us.store(maintenant + 8LL * 1000000LL);
    } else {
        s_essai_profond_quand_us.store(0);
    }
    s_essai_profond_s.store(secondes);
    s_demande_eteindre.store(true);
    reveiller_tache();
}

void veille_wifi_jour_maintenant()
{
    lancer_wifi_jour();
}

VeilleInfos veille_infos()
{
    VeilleInfos v;
    lire_reglages_veille();
    v.veille_pourcent = s_ls_pourcent;
    v.sorties_s = s_ls_reveils_s;
    v.sommeil_min = s_sommeil_actif ? s_sommeil_min : 0;
    v.sommeil_actif = s_sommeil_actif;
    v.sommeil_delai_min = s_sommeil_min;
    v.wifi_jour = s_wifi_jour;
    v.wifi_jour_en_cours = s_wifi_jour_en_cours.load();
    v.eteint_depuis_s = s_allume.load() ? -1 : static_cast<int32_t>((esp_timer_get_time() - s_eteint_us) / 1000000);
    v.delai_allumage_ms = s_delai_allumage_ms;
    v.derniere_cause = s_derniere_cause;
    v.demarrage = s_demarrage;
    v.sommeils_profonds = s_rtc_sommeil.magique == MAGIQUE_SOMMEIL ? s_rtc_sommeil.nombre : 0;
    v.veilles_total = s_ls_cumul_nb;
    v.fronts_tactile = s_fronts_tactile.load();
    v.int_tactile = gpio_get_level(GPIO_TACTILE_INT);
    v.veilles_refusees = s_ls_cumul_refus;
    v.veille_total_s = static_cast<uint32_t>(s_ls_cumul_us / 1000000);
    return v;
}

void veille_diag(FILE *f)
{
#if CONFIG_PM_LIGHT_SLEEP_CALLBACKS
    StatsVeille v;
    portENTER_CRITICAL(&s_sv_verrou);
    v = s_sv;
    s_sv = {};
    portEXIT_CRITICAL(&s_sv_verrou);
    const uint32_t reveils = v.cause_minuterie + v.cause_gpio + v.cause_autre;
    fprintf(f, "DIAG veilles=%lu reveils=%lu (minuterie %lu, broche %lu, autre %lu) dormi=%lld ms "
            "eveille=%lld ms (moyenne %lld ms, max %lld ms)\n", static_cast<unsigned long>(v.nb),
            static_cast<unsigned long>(reveils), static_cast<unsigned long>(v.cause_minuterie),
            static_cast<unsigned long>(v.cause_gpio), static_cast<unsigned long>(v.cause_autre),
            static_cast<long long>(v.dormi_us / 1000), static_cast<long long>(v.eveille_us / 1000),
            static_cast<long long>(reveils > 0 ? v.eveille_us / 1000 / reveils : 0),
            static_cast<long long>(v.eveille_max_us / 1000));
    fprintf(f, "DIAG duree_prevue <20ms=%lu <100ms=%lu <500ms=%lu <1s=%lu <2s=%lu <5s=%lu >=5s=%lu\n",
            static_cast<unsigned long>(v.prevue[0]), static_cast<unsigned long>(v.prevue[1]),
            static_cast<unsigned long>(v.prevue[2]), static_cast<unsigned long>(v.prevue[3]),
            static_cast<unsigned long>(v.prevue[4]), static_cast<unsigned long>(v.prevue[5]),
            static_cast<unsigned long>(v.prevue[6]));
#else
    fprintf(f, "DIAG statistiques de veille absentes (CONFIG_PM_LIGHT_SLEEP_CALLBACKS)\n");
#endif
}

uint8_t veille_eco()
{
    lire_eco();
    return s_eco.load();
}

void definir_veille_eco(uint8_t bits)
{
    lire_eco();
    s_eco.store(bits);
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "eco_veille", bits);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Économies écran éteint : broches %d, sorties AXP2101 %d, tactile %d",
             (bits & ECO_BROCHES) ? 1 : 0, (bits & ECO_RAILS) ? 1 : 0, (bits & ECO_TACTILE) ? 1 : 0);
}

void veille_essai_cycles(int n)
{
    s_cycles_demande.store(n);
    reveiller_tache();
}

const char *veille_resultat_cycles()
{
    return s_cycles_resultat;
}

uint32_t veille_compter_te(uint32_t ms)
{
    return compter_te(ms);
}

uint32_t veille_delai_image_ms()
{
    return s_delai_image_ms.load();
}

void veille_mesurer_maintenant()
{
    mesurer_veille_legere();
}

uint32_t veille_reveils()
{
    return s_reveils.load();
}

uint8_t reveil_mode()
{
    lire_mode_reveil();
    return s_mode_reveil.load();
}

void definir_reveil_mode(uint8_t mode)
{
    if (mode > static_cast<uint8_t>(Reveil::BOUTON)) {
        return;
    }
    lire_mode_reveil();
    s_mode_reveil.store(mode);
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "reveil", mode);
        nvs_commit(h);
        nvs_close(h);
    }
    static const char *const NOMS[] = {"tapoter deux fois", "geste du poignet", "bouton seulement"};
    ESP_LOGI(TAG, "Réveil : %s", NOMS[mode]);
    reveiller_tache();   // écran éteint : capteur mis en marche ou arrêté tout de suite
}

ReveilsJour veille_reveils_jour()
{
    verifier_jour();
    ReveilsJour r;
    r.bouton = s_jour_bouton.load();
    r.ecran = s_jour_ecran.load();
    r.ignores = s_jour_ignores.load();
    r.geste = s_jour_geste.load();
    r.gestes_ignores = s_jour_gestes_ignores.load();
    return r;
}

GesteInfos veille_geste_infos()
{
    GesteInfos g;
    g.capteur_actif = geste_capteur_actif();
    g.broche_armee = s_geste_arme;
    g.fenetre = s_geste.en_cours();
    g.niveau_broche = s_geste_broche_prete ? gpio_get_level(GPIO_GESTE_INT) : -1;
    g.interruptions = s_fronts_geste.load();
    g.fenetres = s_geste_fenetres;
    g.acceptes = s_geste_acceptes;
    g.refuses = s_geste_refuses;
    g.echecs_capteur = s_geste_echecs;
    g.deja = s_geste_deja;
    g.delai_ms = s_geste_delai_ms;
    g.delai_max_ms = s_geste_delai_max_ms;
    std::memcpy(g.derniere, s_geste_derniere, sizeof(g.derniere));
    return g;
}

bool veille_geste_simuler(bool accepte)
{
    if (s_allume.load()) {
        return false;
    }
    s_geste_sim_demande.store(accepte ? 1 : 2);
    reveiller_tache();
    return true;
}

bool veille_geste_simuler_deja()
{
    if (s_allume.load()) {
        return false;
    }
    s_geste_sim_demande.store(3);
    reveiller_tache();
    return true;
}

bool veille_contact_virtuel(const uint32_t *durees_ms, int nombre, int32_t dx)
{
    // durees_ms : contact, pause, contact, pause… (au plus 4 contacts), à partir de maintenant + 50 ms.
    if (nombre < 1 || nombre > CONTACTS_MAX * 2 - 1) {
        return false;
    }
    int64_t t = esp_timer_get_time() + 50000;
    portENTER_CRITICAL(&s_virtuels_verrou);
    s_nb_virtuels = 0;
    for (int i = 0; i < nombre; ++i) {
        const int64_t d = static_cast<int64_t>(durees_ms[i]) * 1000;
        if (i % 2 == 0) {
            s_virtuels[s_nb_virtuels++] = {t, t + d, 200, 250, dx};
        }
        t += d;
    }
    portEXIT_CRITICAL(&s_virtuels_verrou);
    s_virtuel_fin_us.store(t + 100000);   // La tâche relit toutes les 20 ms jusque-là
    reveiller_tache();
    return true;
}

void veille_journal_batterie()
{
    journal_batterie(true);
}

void veille_garder_historique()
{
    sauver_historique();
}

void veille_historique_batterie()
{
    // Une ligne par mesure (toutes les 5 min, 24 h au plus) ; écrit avec printf (outil USB).
    printf("HIST heure;depuis_s;mV;mV_repos;jauge;tension;affiche;source;usb;charge;ecran;rev_boutons;rev_ecran;ignores;"
           "veille_pc;sorties_min;evenement;dormi_s;rev_geste;gestes_ignores\n");
    if (s_hist == nullptr) {
        printf("HIST (vide)\n");
        return;
    }
    int nb = 0;
    int debut = 0;
    portENTER_CRITICAL(&s_hist_verrou);
    nb = s_hist_nb;
    debut = s_hist_debut;
    portEXIT_CRITICAL(&s_hist_verrou);
    for (int k = 0; k < nb; ++k) {
        MesureBatterie m;
        portENTER_CRITICAL(&s_hist_verrou);
        m = s_hist[(debut + k) % HISTORIQUE_TAILLE];
        portEXIT_CRITICAL(&s_hist_verrou);
        const time_t h = static_cast<time_t>(m.heure);
        struct tm t = {};
        localtime_r(&h, &t);
        char heure[24];
        strftime(heure, sizeof(heure), "%d/%m %H:%M", &t);
        static const char *const EVENEMENTS[] = {"-", "avant_sommeil_profond", "reveil_sommeil_profond"};
        printf("HIST %s;%lld;%d;%d;%d;%d;%d;%s;%d;%d;%d;%u;%u;%u;%d;%d;%s;%lu;%u;%u\n", heure, static_cast<long long>(m.depuis_s),
               m.mv, m.mv_repos, m.jauge, m.tension, m.affiche, (m.drapeaux & 8) ? "tension" : "jauge",
               (m.drapeaux & 1) ? 1 : 0, (m.drapeaux & 2) ? 1 : 0, (m.drapeaux & 4) ? 1 : 0,
               m.reveils_bouton, m.reveils_ecran, m.ignores, m.veille_pourcent,
               m.reveils_min == 0xFFFF ? -1 : static_cast<int>(m.reveils_min),
               m.evenement < 3 ? EVENEMENTS[m.evenement] : "?", static_cast<unsigned long>(m.dormi_s),
               static_cast<unsigned>(m.reveils_geste), static_cast<unsigned>(m.gestes_ignores));
    }
    printf("HIST fin (%d mesures)\n", nb);
}

} // namespace montre
