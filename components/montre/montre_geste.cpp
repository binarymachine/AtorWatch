/*
 * Capteur de mouvement QMI8658 pour le réveil par le geste du poignet.
 *
 * Le capteur n'est en marche que dans le réglage « Geste du poignet », écran éteint (et jamais en
 * sommeil profond : seuls PWR et BOOT en réveillent). Le reste du temps il est arrêté comme dans la
 * version 2 (bsp_imu_sommeil : accéléromètre et gyroscope coupés, horloge arrêtée).
 *
 * Mode choisi (fiche technique QMI8658A, registres écrits d'après sa table ; à vérifier sur la montre) :
 *  - CTRL1 (02h) = 40h | INT1_EN (08h) ou INT2_EN (10h) : adresses qui s'incrémentent (lecture des 6
 *    octets d'un coup), données en petit-boutiste, horloge interne en marche, sortie INT choisie active ;
 *  - CTRL2 (03h) = 0Dh : accéléromètre ±2 g, cadence basse consommation 21 Hz (« Low Power », codes
 *    0Ch 128 Hz, 0Dh 21 Hz, 0Eh 11 Hz, 0Fh 3 Hz) ;
 *  - CTRL8 (09h) = 80h : la poignée de main des commandes CTRL9 passe par STATUSINT bit 7 (et non
 *    par INT1, qui ferait un réveil de plus) ; aucun moteur de mouvement (podomètre, tapotement…) ;
 *  - « Wake on Motion » : CAL1_L (0Bh) = seuil en mg, CAL1_H (0Ch) = sortie choisie et niveau de
 *    départ (bits 7-6 : 00 INT1, 10 INT2, niveau de départ 0) + mesures ignorées au départ (bits 5-0),
 *    puis commande CTRL9 (0Ah) = 08h (CTRL_CMD_WRITE_WOM_SETTING), fin attendue sur STATUSINT (2Dh)
 *    bit 7, acquittée par CTRL9 = 00h ;
 *  - CTRL7 (08h) = 01h : accéléromètre seul (gyroscope coupé).
 * À chaque mouvement au-dessus du seuil, la sortie INT change de niveau (ou envoie une impulsion,
 * selon la version du capteur) et STATUS1 (2Fh) bit 2 passe à 1 jusqu'à sa lecture. La veille arme
 * donc GPIO21 sur le niveau OPPOSÉ à celui qu'elle lit (les deux cas marchent) et lit STATUS1.
 * INT1 est bien reliée à
 * GPIO21 (seuil de 1 mg : GPIO21 change de niveau sans arrêt ; routé sur INT2 : plus rien) ; en « Wake
 * on Motion », AUCUNE mesure n'est sortie (données et horodatage 30h-32h à 0). La mesure du geste
 * retire donc d'abord le réveil par le mouvement (seuil 0 et commande CTRL9 refaite : les mesures
 * reviennent, essayé), puis la veille le remet si l'écran reste éteint.
 *
 * Axes : d'après l'application de démonstration Gravitysphere de Waveshare (la bille roule vers le
 * bas de la pente : x écran -= accY, y écran += accX), le Y du capteur va vers 3 h et le X vers 12 h ;
 * le capteur suivant la règle de la main droite, son Z entre alors dans l'écran. Écran = (Y, X, -Z),
 * à vérifier sur la montre (« geste lire » à plat, puis haut de l'écran relevé).
 *
 * Outil USB :
 *   geste                       état : réglage, capteur, registres, interruptions, gestes, seuils, axes
 *   geste lire [n]              n mesures (10 par défaut, une toutes les 100 ms) : capteur et écran (mg),
 *                               « lecture » si la position rallumerait l'écran (capteur mis en marche
 *                               le temps de la mesure s'il était arrêté)
 *   geste simuler oui|non|deja  écran éteint : geste simulé, accepté (bras qui arrive puis montre regardée),
 *                               refusé (à plat) ou refusé dès le début (déjà en position : volant)
 *   geste seuils [z=… y=… x=… nmin=… nmax=… n=… fenetre=… wom=…] | defaut   (gardés en NVS)
 *   geste axes <a,b,c> | defaut axes du capteur vers l'écran (ex. « y,x,-z »), gardés en NVS
 *   geste broche 1|2            sortie INT1 ou INT2 du capteur (essai, non gardé ; 1 par défaut)
 *   geste hiberner 0|1          tactile en hibernation écran éteint hors « Tapoter » (essai, non gardé)
 *   geste registres             registres 00h à 3Fh (lecture seule)
 *   geste ecrire <reg> <val>    écrit un registre (hexadécimal), pour les essais
 *
 * Mode jeu (jeux et niveau à bulle), écran allumé seulement. Fonctions AJOUTÉES,
 * celles du réveil par le geste sont inchangées (elles oublient seulement le mode jeu) :
 *  - CTRL1 = 40h : horloge en marche, sorties INT inactives (aucune interruption) ;
 *  - réveil par le mouvement retiré (CAL1 = 0 et commande CTRL9 = 08h, comme passer_en_mesure) ;
 *  - CTRL2 = 1Ch : accéléromètre ±4 g (8192 par g), 128 Hz basse consommation ; CTRL7 = 01h.
 * geste_capteur_fin_jeu() arrête le capteur (couper_capteur) s'il est toujours en mode jeu : c'est
 * l'état attendu écran allumé (montre_veille.cpp l'arrête au rallumage). À l'extinction suivante, la
 * veille voit le capteur arrêté et, dans le réglage « Geste du poignet », le réarme comme avant
 * (geste_capteur_armer, qui réécrit toute la configuration).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre_geste.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "montre.hpp"
#include "nvs.h"

namespace montre {

namespace {

constexpr char TAG[] = "montre_geste";

constexpr uint8_t ADRESSE = 0x6B;          // QMI8658 (SA0 à 1), comme bsp_imu_sommeil
constexpr uint8_t R_WHO_AM_I = 0x00;       // 05h
constexpr uint8_t R_CTRL1 = 0x02;
constexpr uint8_t R_CTRL2 = 0x03;
constexpr uint8_t R_CTRL7 = 0x08;
constexpr uint8_t R_CTRL8 = 0x09;
constexpr uint8_t R_CTRL9 = 0x0A;
constexpr uint8_t R_CAL1_L = 0x0B;
constexpr uint8_t R_CAL1_H = 0x0C;
constexpr uint8_t R_STATUSINT = 0x2D;
constexpr uint8_t R_STATUS0 = 0x2E;        // bit 0 : nouvelle mesure de l'accéléromètre
constexpr uint8_t R_STATUS1 = 0x2F;
constexpr uint8_t R_AX_L = 0x35;

constexpr uint8_t CTRL1_ADDR_AI = 0x40;
constexpr uint8_t CTRL1_INT2_EN = 0x10;
constexpr uint8_t CTRL1_INT1_EN = 0x08;
constexpr uint8_t CTRL1_ARRET = 0x01;      // horloge interne arrêtée
constexpr uint8_t CTRL2_2G_21HZ_BASSE_CONSO = 0x0D;
constexpr uint8_t CTRL2_4G_128HZ_BASSE_CONSO = 0x1C;   // mode jeu
constexpr uint8_t CTRL8_POIGNEE_STATUSINT = 0x80;
constexpr uint8_t CMD_ACK = 0x00;
constexpr uint8_t CMD_WOM = 0x08;
constexpr uint8_t WOM_MESURES_IGNOREES = 4;   // CAL1_H bits 5-0 : mesures ignorées après l'armement
constexpr int32_t LSB_PAR_G = 16384;          // ±2 g
constexpr int32_t LSB_PAR_G_4G = 8192;        // ±4 g (mode jeu)

i2c_master_dev_handle_t s_dev = nullptr;
SemaphoreHandle_t s_verrou = nullptr;
std::atomic<bool> s_actif{false};
std::atomic<bool> s_mesure{false};            // Réveil par le mouvement retiré, mesures sorties
std::atomic<bool> s_jeu{false};               // Mode jeu (±4 g, 128 Hz, aucune interruption)
std::atomic<int> s_broche{1};                 // sortie INT1 (schéma : INT1 sur GPIO21)
std::atomic<bool> s_hiberner{true};

// Réglages gardés en NVS.
constexpr uint8_t REGLAGES_VERSION = 1;
struct Reglages {
    uint8_t version;
    geste::Seuils seuils;
    geste::Axes axes;
};
Reglages s_reglages = {REGLAGES_VERSION, {}, {}};
bool s_reglages_lus = false;
portMUX_TYPE s_reglages_mux = portMUX_INITIALIZER_UNLOCKED;

void lire_reglages()
{
    if (s_reglages_lus) {
        return;
    }
    s_reglages_lus = true;
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    Reglages r = {};
    size_t taille = sizeof(r);
    if (nvs_get_blob(h, "geste_reg", &r, &taille) == ESP_OK && taille == sizeof(r) && r.version == REGLAGES_VERSION) {
        portENTER_CRITICAL(&s_reglages_mux);
        s_reglages = r;
        portEXIT_CRITICAL(&s_reglages_mux);
    }
    nvs_close(h);
}

void garder_reglages()
{
    Reglages r;
    portENTER_CRITICAL(&s_reglages_mux);
    r = s_reglages;
    portEXIT_CRITICAL(&s_reglages_mux);
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "geste_reg", &r, sizeof(r));
        nvs_commit(h);
        nvs_close(h);
    }
}

bool preparer()
{
    if (s_verrou == nullptr) {
        s_verrou = xSemaphoreCreateMutex();
    }
    if (s_dev != nullptr) {
        return true;
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus == nullptr) {
        return false;
    }
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = ADRESSE;
    cfg.scl_speed_hz = 100000;
    return i2c_master_bus_add_device(bus, &cfg, &s_dev) == ESP_OK;
}

esp_err_t ecrire(uint8_t reg, uint8_t v)
{
    const uint8_t w[2] = {reg, v};
    return i2c_master_transmit(s_dev, w, 2, 100);
}

int lire(uint8_t reg)
{
    uint8_t v = 0;
    return i2c_master_transmit_receive(s_dev, &reg, 1, &v, 1, 100) == ESP_OK ? v : -1;
}

// Commande CTRL9 : attend la fin (STATUSINT bit 7) puis l'acquitte.
esp_err_t commande_ctrl9(uint8_t cmd)
{
    esp_err_t err = ecrire(R_CTRL9, cmd);
    if (err != ESP_OK) {
        return err;
    }
    bool fini = false;
    for (int i = 0; i < 50 && !fini; ++i) {
        const int s = lire(R_STATUSINT);
        fini = s >= 0 && (s & 0x80) != 0;
        if (!fini) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
    }
    err = ecrire(R_CTRL9, CMD_ACK);
    for (int i = 0; i < 10; ++i) {
        const int s = lire(R_STATUSINT);
        if (s >= 0 && (s & 0x80) == 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return fini ? err : ESP_ERR_TIMEOUT;
}

bool prendre()
{
    return preparer() && xSemaphoreTake(s_verrou, pdMS_TO_TICKS(500)) == pdTRUE;
}

void rendre()
{
    xSemaphoreGive(s_verrou);
}

// Capteur en marche (verrou pris) : accéléromètre seul, basse consommation, réveil par le mouvement.
esp_err_t armer_capteur()
{
    if (lire(R_WHO_AM_I) != 0x05) {
        return ESP_ERR_NOT_FOUND;
    }
    const geste::Seuils s = geste_seuils();
    const bool int2 = s_broche.load() == 2;
    esp_err_t err = ecrire(R_CTRL7, 0x00);                                  // tout coupé avant de régler
    if (err == ESP_OK) err = ecrire(R_CTRL1, CTRL1_ADDR_AI | (int2 ? CTRL1_INT2_EN : CTRL1_INT1_EN));
    vTaskDelay(pdMS_TO_TICKS(2));                                         // horloge interne relancée
    if (err == ESP_OK) err = ecrire(R_CTRL8, CTRL8_POIGNEE_STATUSINT);
    if (err == ESP_OK) err = ecrire(R_CTRL2, CTRL2_2G_21HZ_BASSE_CONSO);
    if (err == ESP_OK) err = ecrire(R_CAL1_L, s.wom_mg > 0 ? s.wom_mg : 1);
    if (err == ESP_OK) err = ecrire(R_CAL1_H, static_cast<uint8_t>((int2 ? 0x80 : 0x00) | WOM_MESURES_IGNOREES));
    if (err == ESP_OK) err = commande_ctrl9(CMD_WOM);
    if (err == ESP_OK) err = ecrire(R_CTRL7, 0x01);                       // accéléromètre seul
    lire(R_STATUS1);                                                      // indication ancienne effacée
    return err;
}

// Réveil par le mouvement retiré, accéléromètre seul, mesures sorties (verrou pris).
esp_err_t passer_en_mesure()
{
    if (lire(R_WHO_AM_I) != 0x05) {
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = ecrire(R_CTRL7, 0x00);
    if (err == ESP_OK) err = ecrire(R_CAL1_L, 0x00);   // seuil 0 : réveil par le mouvement retiré
    if (err == ESP_OK) err = ecrire(R_CAL1_H, 0x00);
    if (err == ESP_OK) err = commande_ctrl9(CMD_WOM);
    if (err == ESP_OK) err = ecrire(R_CTRL2, CTRL2_2G_21HZ_BASSE_CONSO);
    if (err == ESP_OK) err = ecrire(R_CTRL7, 0x01);
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 20; ++i) {   // première mesure : 48 ms à 21 Hz
        const int s = lire(R_STATUS0);
        if (s >= 0 && (s & 0x01) != 0) {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return ESP_ERR_TIMEOUT;
}

void couper_capteur()
{
    if (lire(R_WHO_AM_I) != 0x05) {
        return;
    }
    ecrire(R_CTRL7, 0x00);
    ecrire(R_CAL1_L, 0x00);                // seuil 0 : réveil par le mouvement retiré
    ecrire(R_CAL1_H, 0x00);
    commande_ctrl9(CMD_WOM);
    ecrire(R_CTRL8, 0x00);
    ecrire(R_CTRL1, CTRL1_ADDR_AI | CTRL1_ARRET);   // sorties INT inactives, horloge arrêtée
    lire(R_STATUS1);
}

bool lire_mesure(int32_t c[3], int32_t lsb_par_g = LSB_PAR_G)
{
    uint8_t reg = R_AX_L;
    uint8_t d[6] = {};
    if (i2c_master_transmit_receive(s_dev, &reg, 1, d, sizeof(d), 100) != ESP_OK) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        const int16_t brut = static_cast<int16_t>(static_cast<uint16_t>(d[2 * i]) | (static_cast<uint16_t>(d[2 * i + 1]) << 8));
        c[i] = static_cast<int32_t>(brut) * 1000 / lsb_par_g;
    }
    return true;
}

// Mode jeu (verrou pris) : accéléromètre seul ±4 g à 128 Hz, sans réveil par le mouvement
// ni interruption. Attend la première mesure.
esp_err_t passer_en_jeu()
{
    if (lire(R_WHO_AM_I) != 0x05) {
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = ecrire(R_CTRL7, 0x00);                                  // tout coupé avant de régler
    if (err == ESP_OK) err = ecrire(R_CTRL1, CTRL1_ADDR_AI);                // horloge en marche, INT inactives
    vTaskDelay(pdMS_TO_TICKS(2));                                         // horloge interne relancée
    if (err == ESP_OK) err = ecrire(R_CTRL8, CTRL8_POIGNEE_STATUSINT);      // poignée de main de CTRL9
    if (err == ESP_OK) err = ecrire(R_CAL1_L, 0x00);                        // seuil 0 : réveil par le mouvement retiré
    if (err == ESP_OK) err = ecrire(R_CAL1_H, 0x00);
    if (err == ESP_OK) err = commande_ctrl9(CMD_WOM);
    if (err == ESP_OK) err = ecrire(R_CTRL2, CTRL2_4G_128HZ_BASSE_CONSO);
    if (err == ESP_OK) err = ecrire(R_CTRL7, 0x01);                       // accéléromètre seul
    lire(R_STATUS1);
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 20; ++i) {   // première mesure : 8 ms à 128 Hz
        const int s = lire(R_STATUS0);
        if (s >= 0 && (s & 0x01) != 0) {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return ESP_ERR_TIMEOUT;
}

void afficher_reglages()
{
    const geste::Seuils s = geste_seuils();
    char axes[16];
    geste::ecrire_axes(geste_axes(), axes, sizeof(axes));
    printf("GESTE seuils z=%d y=%d x=%d nmin=%d nmax=%d n=%u fenetre=%u wom=%u (mg, ms) axes=%s broche=INT%d "
           "hiberner_tactile=%d\n", s.z_min_mg, s.y_min_mg, s.x_max_mg, s.norme_min_mg, s.norme_max_mg,
           static_cast<unsigned>(s.mesures), static_cast<unsigned>(s.fenetre_ms), static_cast<unsigned>(s.wom_mg),
           axes, s_broche.load(), s_hiberner.load() ? 1 : 0);
}

} // namespace

bool geste_capteur_armer()
{
    if (!prendre()) {
        return false;
    }
    const esp_err_t err = armer_capteur();
    s_actif.store(err == ESP_OK);
    s_mesure.store(false);
    s_jeu.store(false);              // configuration du jeu remplacée
    rendre();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Capteur de mouvement en marche (accéléromètre seul, 21 Hz basse consommation, réveil "
                 "par le mouvement au-dessus de %u mg sur INT%d)", static_cast<unsigned>(geste_seuils().wom_mg),
                 s_broche.load());
    } else {
        ESP_LOGW(TAG, "Capteur de mouvement non mis en marche : %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

void geste_capteur_couper()
{
    if (!prendre()) {
        return;
    }
    const bool etait = s_actif.exchange(false);
    s_mesure.store(false);
    s_jeu.store(false);              // mode jeu fini
    couper_capteur();
    rendre();
    if (etait) {
        ESP_LOGI(TAG, "Capteur de mouvement arrêté");
    }
}

bool geste_capteur_actif()
{
    return s_actif.load();
}

bool geste_capteur_mode_mesure()
{
    if (!s_actif.load()) {
        return false;
    }
    if (s_mesure.load()) {
        return true;
    }
    if (!prendre()) {
        return false;
    }
    const esp_err_t err = passer_en_mesure();
    s_mesure.store(err == ESP_OK);
    rendre();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Capteur de mouvement : mesures non sorties : %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool geste_capteur_en_mesure()
{
    return s_mesure.load();
}

bool geste_capteur_lire(int32_t capteur_mg[3])
{
    if (!s_actif.load() || !prendre()) {
        return false;
    }
    const bool ok = lire_mesure(capteur_mg);
    rendre();
    return ok;
}

int geste_capteur_statut()
{
    if (!prendre()) {
        return -1;
    }
    const int v = lire(R_STATUS1);
    rendre();
    return v;
}

// Mode jeu (voir l'en-tête). Refusé écran éteint ou capteur armé pour le réveil (c'est
// alors la veille qui s'en sert) : le réveil par le geste n'est jamais dérangé.
bool geste_capteur_mode_jeu()
{
    if (s_jeu.load()) {
        return true;
    }
    if (!prendre()) {
        return false;
    }
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (veille_ecran_allume() && !s_actif.load()) {
        err = passer_en_jeu();
        s_jeu.store(err == ESP_OK);
        if (err != ESP_OK) {
            couper_capteur();        // à moitié réglé : arrêté, comme écran allumé
        }
    }
    rendre();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Capteur de mouvement en mode jeu (accéléromètre seul, ±4 g, 128 Hz, sans réveil par le mouvement)");
    } else {
        ESP_LOGW(TAG, "Capteur de mouvement : mode jeu refusé : %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool geste_capteur_en_jeu()
{
    return s_jeu.load();
}

bool geste_capteur_lire_jeu(int32_t capteur_mg[3])
{
    if (!s_jeu.load() || !prendre()) {
        return false;
    }
    // Relu sous le verrou : la veille a pu reprendre le capteur entre-temps.
    const bool ok = s_jeu.load() && lire_mesure(capteur_mg, LSB_PAR_G_4G);
    rendre();
    return ok;
}

void geste_capteur_fin_jeu()
{
    if (!prendre()) {
        return;
    }
    // Seulement s'il est encore en mode jeu : si la veille l'a réarmé pour le réveil entre-temps
    // (geste_capteur_armer remet s_jeu à faux), on n'y touche pas.
    const bool etait = s_jeu.exchange(false);
    if (etait) {
        // Cadence et échelle d'origine remises avant l'arrêt : les registres retrouvent leurs valeurs d'avant le jeu
        // (CTRL2 = 0Dh). Sans effet sur un capteur arrêté, mais « geste registres » redevient identique.
        ecrire(R_CTRL7, 0x00);
        ecrire(R_CTRL2, CTRL2_2G_21HZ_BASSE_CONSO);
        couper_capteur();
    }
    rendre();
    if (etait) {
        ESP_LOGI(TAG, "Capteur de mouvement rendu (mode jeu fini : arrêté)");
    }
}

geste::Seuils geste_seuils()
{
    lire_reglages();
    portENTER_CRITICAL(&s_reglages_mux);
    const geste::Seuils s = s_reglages.seuils;
    portEXIT_CRITICAL(&s_reglages_mux);
    return s;
}

geste::Axes geste_axes()
{
    lire_reglages();
    portENTER_CRITICAL(&s_reglages_mux);
    const geste::Axes a = s_reglages.axes;
    portEXIT_CRITICAL(&s_reglages_mux);
    return a;
}

bool geste_hiberner_tactile()
{
    return s_hiberner.load();
}

void geste_commande(const char *arg)
{
    const auto debut = [&](const char *c) { return std::strncmp(arg, c, std::strlen(c)) == 0; };
    if (arg == nullptr || arg[0] == '\0' || std::strcmp(arg, "etat") == 0) {
        static const char *const MODES[] = {"tapoter", "poignet", "bouton"};
        const uint8_t m = reveil_mode();
        const GesteInfos g = veille_geste_infos();
        int regs[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
        static const uint8_t R[8] = {R_WHO_AM_I, R_CTRL1, R_CTRL2, R_CTRL7, R_CTRL8, R_CAL1_L, R_CAL1_H, R_STATUSINT};
        if (prendre()) {
            for (int i = 0; i < 8; ++i) {
                regs[i] = lire(R[i]);
            }
            rendre();
        }
        printf("GESTE reveil=%s capteur=%s%s broche21=%d armee=%d fenetre=%d interruptions=%lu gestes=%lu acceptes=%lu "
               "refuses=%lu deja_en_position=%lu echecs_capteur=%lu derniere=%ld,%ld,%ld (ecran, mg) "
               "delai_1re_mesure=%lums (max %lums)\n", m < 3 ? MODES[m] : "?",
               g.capteur_actif ? "marche" : "arret", g.capteur_actif ? (s_mesure.load() ? " (mesures)" : " (reveil par le mouvement)") : "",
               g.niveau_broche, g.broche_armee ? 1 : 0, g.fenetre ? 1 : 0,
               static_cast<unsigned long>(g.interruptions), static_cast<unsigned long>(g.fenetres),
               static_cast<unsigned long>(g.acceptes), static_cast<unsigned long>(g.refuses),
               static_cast<unsigned long>(g.deja), static_cast<unsigned long>(g.echecs_capteur),
               static_cast<long>(g.derniere[0]), static_cast<long>(g.derniere[1]), static_cast<long>(g.derniere[2]),
               static_cast<unsigned long>(g.delai_ms), static_cast<unsigned long>(g.delai_max_ms));
        printf("GESTE registres 00=%d CTRL1=%d CTRL2=%d CTRL7=%d CTRL8=%d CAL1_L=%d CAL1_H=%d STATUSINT=%d "
               "(lecture seule ; STATUS1 non lu ici)\n", regs[0], regs[1], regs[2], regs[3], regs[4], regs[5], regs[6],
               regs[7]);
        afficher_reglages();
        const ReveilsJour r = veille_reveils_jour();
        printf("GESTE aujourd'hui : rallumages par le geste %lu, gestes ignores %lu\n",
               static_cast<unsigned long>(r.geste), static_cast<unsigned long>(r.gestes_ignores));
        return;
    }
    if (debut("lire")) {
        int n = std::atoi(arg + 4);
        if (n <= 0 || n > 100) {
            n = 10;
        }
        bool allume_ici = false;
        if (!s_actif.load()) {
            allume_ici = geste_capteur_armer();
            if (!allume_ici) {
                printf("ERREUR geste lire : capteur muet\n");
                return;
            }
        }
        // En « Wake on Motion » le capteur ne sort aucune mesure : réveil par le mouvement
        // retiré pendant la lecture, remis après (si l'écran est toujours éteint en « Geste du poignet »).
        const bool etait_arme = !s_mesure.load();
        if (!geste_capteur_mode_mesure()) {
            printf("ERREUR geste lire : mesures non sorties\n");
            return;
        }
        const geste::Seuils s = geste_seuils();
        const geste::Axes a = geste_axes();
        for (int i = 0; i < n; ++i) {
            int32_t c[3] = {}, e[3] = {};
            if (geste_capteur_lire(c)) {
                geste::vers_ecran(a, c, e);
                printf("GESTE mesure capteur=%ld,%ld,%ld ecran=%ld,%ld,%ld lecture=%s\n", static_cast<long>(c[0]),
                       static_cast<long>(c[1]), static_cast<long>(c[2]), static_cast<long>(e[0]),
                       static_cast<long>(e[1]), static_cast<long>(e[2]),
                       geste::position_lecture(s, e[0], e[1], e[2]) ? "oui" : "non");
            } else {
                printf("GESTE mesure illisible\n");
            }
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (veille_ecran_allume() || reveil_mode() != static_cast<uint8_t>(Reveil::POIGNET)) {
            if (allume_ici) {
                geste_capteur_couper();
            }
        } else if (etait_arme) {
            geste_capteur_armer();   // réveil par le mouvement remis
        }
        return;
    }
    if (debut("simuler ")) {
        const char *quoi = arg + 8;
        const bool oui = std::strcmp(quoi, "oui") == 0;
        const bool deja = std::strcmp(quoi, "deja") == 0;   // Déjà en position (volant)
        if (!oui && !deja && std::strcmp(quoi, "non") != 0) {
            printf("ERREUR geste simuler oui|non|deja\n");
        } else if (deja ? veille_geste_simuler_deja() : veille_geste_simuler(oui)) {
            printf("OK geste simule (%s) ; resultat : commande « geste » ou « etat »\n",
                   oui ? "accepte attendu" : (deja ? "refuse attendu : deja en position" : "refuse attendu"));
        } else {
            printf("ERREUR geste simuler : écran allumé (commande « eteindre » d'abord)\n");
        }
        return;
    }
    if (debut("seuils")) {
        lire_reglages();
        const char *p = arg + 6;
        while (*p == ' ') {
            ++p;
        }
        portENTER_CRITICAL(&s_reglages_mux);
        geste::Seuils s = s_reglages.seuils;
        portEXIT_CRITICAL(&s_reglages_mux);
        if (std::strcmp(p, "defaut") == 0) {
            s = geste::Seuils();
        } else {
            char copie[80];
            std::snprintf(copie, sizeof(copie), "%s", p);
            char *reste = nullptr;
            for (char *mot = strtok_r(copie, " ", &reste); mot != nullptr; mot = strtok_r(nullptr, " ", &reste)) {
                char *egal = std::strchr(mot, '=');
                if (egal == nullptr) {
                    continue;
                }
                *egal = '\0';
                const int v = std::atoi(egal + 1);
                if (std::strcmp(mot, "z") == 0) s.z_min_mg = static_cast<int16_t>(v);
                else if (std::strcmp(mot, "y") == 0) s.y_min_mg = static_cast<int16_t>(v);
                else if (std::strcmp(mot, "x") == 0) s.x_max_mg = static_cast<int16_t>(v);
                else if (std::strcmp(mot, "nmin") == 0) s.norme_min_mg = static_cast<int16_t>(v);
                else if (std::strcmp(mot, "nmax") == 0) s.norme_max_mg = static_cast<int16_t>(v);
                else if (std::strcmp(mot, "n") == 0 && v >= 1 && v <= 20) s.mesures = static_cast<uint8_t>(v);
                else if (std::strcmp(mot, "fenetre") == 0 && v >= 200 && v <= 5000) s.fenetre_ms = static_cast<uint16_t>(v);
                else if (std::strcmp(mot, "wom") == 0 && v >= 1 && v <= 255) s.wom_mg = static_cast<uint8_t>(v);
            }
        }
        if (*p != '\0') {
            portENTER_CRITICAL(&s_reglages_mux);
            s_reglages.seuils = s;
            portEXIT_CRITICAL(&s_reglages_mux);
            garder_reglages();
            printf("OK geste seuils (le seuil « wom » vaut a la prochaine extinction de l'ecran)\n");
        }
        afficher_reglages();
        return;
    }
    if (debut("axes ")) {
        lire_reglages();
        geste::Axes a;
        if (std::strcmp(arg + 5, "defaut") == 0 || geste::lire_axes(arg + 5, a)) {
            if (std::strcmp(arg + 5, "defaut") == 0) {
                a = geste::Axes();
            }
            portENTER_CRITICAL(&s_reglages_mux);
            s_reglages.axes = a;
            portEXIT_CRITICAL(&s_reglages_mux);
            garder_reglages();
            printf("OK geste axes\n");
        } else {
            printf("ERREUR geste axes : trois axes du capteur, ex. « y,x,-z »\n");
        }
        afficher_reglages();
        return;
    }
    if (debut("broche ")) {
        const int b = std::atoi(arg + 7);
        if (b == 1 || b == 2) {
            s_broche.store(b);
            printf("OK geste broche INT%d (a la prochaine extinction de l'ecran)\n", b);
        } else {
            printf("ERREUR geste broche 1|2\n");
        }
        return;
    }
    if (std::strcmp(arg, "registres") == 0) {
        // Diagnostic, lecture seule des registres 00h à 3Fh du capteur.
        if (!prendre()) {
            printf("ERREUR geste registres : capteur occupe\n");
            return;
        }
        printf("GESTE registres 00h-3Fh :");
        for (int r = 0; r < 0x40; ++r) {
            const int v = lire(static_cast<uint8_t>(r));
            printf("%s%02X=%s", r % 16 == 0 ? "\n  " : " ", r, v < 0 ? "--" : "");
            if (v >= 0) {
                printf("%02X", v);
            }
        }
        rendre();
        printf("\n");
        return;
    }
    if (debut("ecrire ")) {
        // Diagnostic, écriture d'un registre (« geste ecrire 08 01 », en hexadécimal).
        unsigned r = 0, v = 0;
        if (std::sscanf(arg + 7, "%x %x", &r, &v) != 2 || r > 0x7F || v > 0xFF) {
            printf("ERREUR geste ecrire <registre> <valeur> (hexadecimal)\n");
            return;
        }
        if (!prendre()) {
            printf("ERREUR geste ecrire : capteur occupe\n");
            return;
        }
        const esp_err_t err = ecrire(static_cast<uint8_t>(r), static_cast<uint8_t>(v));
        const int relu = lire(static_cast<uint8_t>(r));
        rendre();
        printf("OK geste ecrire %02X=%02X : %s, relu %d\n", r, v, esp_err_to_name(err), relu);
        return;
    }
    if (debut("hiberner ")) {
        s_hiberner.store(std::atoi(arg + 9) != 0);
        printf("OK geste hiberner %d (a la prochaine extinction de l'ecran)\n", s_hiberner.load() ? 1 : 0);
        return;
    }
    printf("ERREUR geste [etat]|lire [n]|simuler oui|non|deja|seuils [z= y= x= nmin= nmax= n= fenetre= wom=]|defaut|"
           "axes <a,b,c>|defaut|broche 1|2|hiberner 0|1|registres|ecrire <reg> <val>\n");
}

} // namespace montre
