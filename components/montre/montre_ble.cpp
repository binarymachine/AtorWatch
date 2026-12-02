/*
 * Bluetooth basse consommation (NimBLE) pour le compagnon Ator.
 * Format : celui de l'application Ator (service 710aa701-…, MESURES, ETAT), sans code d'association.
 * La pile ne tourne que pendant que l'écran Ator est ouvert : ble_demarrer()
 * à l'ouverture, ble_arreter() à la fermeture (pile et contrôleur arrêtés).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "system_status.hpp"

namespace montre {

int ator_ecran_actif(); // montre_ator.cpp

namespace {

constexpr char TAG[] = "montre_ble";
constexpr char NOM[] = "Montre Ator";

// 710aa70X-117b-42cd-b8ef-008c0ccdfafc, octets dans l'ordre petit-boutiste de NimBLE.
#define UUID_ATOR(x) BLE_UUID128_INIT(0xfc, 0xfa, 0xcd, 0x0c, 0x8c, 0x00, 0xef, 0xb8, 0xcd, 0x42, 0x7b, 0x11, \
                                      x, 0xa7, 0x0a, 0x71)
const ble_uuid128_t UUID_SERVICE = UUID_ATOR(0x01);
const ble_uuid128_t UUID_MESURES = UUID_ATOR(0x02);
const ble_uuid128_t UUID_ETAT = UUID_ATOR(0x03);

std::atomic<bool> s_actif{false};
std::atomic<bool> s_connecte{false};
std::atomic<uint16_t> s_conn{BLE_HS_CONN_HANDLE_NONE};
std::atomic<int64_t> s_dernier_message_us{0};
uint16_t s_etat_handle = 0;
uint8_t s_own_addr_type = 0;

void annoncer();

void remplir_etat(uint8_t etat[4])
{
    brookesia::system_status::Snapshot s = {};
    const bool ok = brookesia::system_status::get_snapshot(s);
    etat[0] = 1;
    etat[1] = static_cast<uint8_t>(ator_ecran_actif());
    etat[2] = (ok && s.battery_valid && s.battery_present && s.battery_percent >= 0) ?
              static_cast<uint8_t>(s.battery_percent > 100 ? 100 : s.battery_percent) : 255;
    const bool recent = esp_timer_get_time() - s_dernier_message_us.load() < 3 * 1000000LL;
    etat[3] = 0x01 | (recent ? 0x02 : 0);   // bit 0 toujours à 1 (plus de code d'association)
}

int acces(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    const intptr_t quoi = reinterpret_cast<intptr_t>(arg);
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        uint8_t etat[4];
        remplir_etat(etat);
        return os_mbuf_append(ctxt->om, etat, sizeof(etat)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    uint8_t octets[20];
    uint16_t n = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, octets, sizeof(octets), &n) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    (void)conn;
    (void)quoi;
    // MESURES : acceptées dès qu'un téléphone est connecté (pas de code d'association).
    AtorMesures m = {};
    if (ator_decoder(octets, n, m)) {
        ator_injecter(octets, n);
        s_dernier_message_us.store(esp_timer_get_time());
    }
    return 0;
}

const struct ble_gatt_chr_def CARACTERISTIQUES[] = {
    {.uuid = &UUID_MESURES.u, .access_cb = acces, .arg = reinterpret_cast<void *>(2),
     .flags = BLE_GATT_CHR_F_WRITE_NO_RSP},
    {.uuid = &UUID_ETAT.u, .access_cb = acces, .arg = reinterpret_cast<void *>(3),
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_etat_handle},
    {},
};

const struct ble_gatt_svc_def SERVICES[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &UUID_SERVICE.u, .characteristics = CARACTERISTIQUES},
    {},
};

int sur_gap(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            s_conn.store(ev->connect.conn_handle);
            s_connecte.store(true);
            s_dernier_message_us.store(0);
            ESP_LOGI(TAG, "Téléphone connecté");
        } else {
            annoncer();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "Téléphone déconnecté (raison %d)", ev->disconnect.reason);
        s_connecte.store(false);
        s_conn.store(BLE_HS_CONN_HANDLE_NONE);
        annoncer();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        annoncer();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (ev->subscribe.attr_handle == s_etat_handle && ev->subscribe.cur_notify) {
            ble_gatts_chr_updated(s_etat_handle);
        }
        break;
    default:
        break;
    }
    return 0;
}

void annoncer()
{
    if (!s_actif.load() || s_connecte.load()) {
        return;
    }
    struct ble_hs_adv_fields champs = {};
    champs.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    champs.uuids128 = &UUID_SERVICE;
    champs.num_uuids128 = 1;
    champs.uuids128_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&champs);
    struct ble_hs_adv_fields reponse = {};
    reponse.name = reinterpret_cast<const uint8_t *>(NOM);
    reponse.name_len = sizeof(NOM) - 1;
    reponse.name_is_complete = 1;
    if (rc == 0) {
        rc = ble_gap_adv_rsp_set_fields(&reponse);
    }
    struct ble_gap_adv_params p = {};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = 400;   // 250 ms
    p.itvl_max = 640;   // 400 ms
    if (rc == 0) {
        rc = ble_gap_adv_start(s_own_addr_type, nullptr, BLE_HS_FOREVER, &p, sur_gap, nullptr);
    }
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "Annonce impossible (%d)", rc);
    } else {
        ESP_LOGI(TAG, "Annonce « %s »", NOM);
    }
}

void sur_sync()
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    annoncer();
}

void sur_reset(int raison)
{
    ESP_LOGW(TAG, "Pile Bluetooth remise à zéro (%d)", raison);
}

void tache_hote(void *arg)
{
    (void)arg;
    nimble_port_run();            // rend la main quand nimble_port_stop() est appelé
    nimble_port_freertos_deinit();
}

} // namespace

bool ble_demarrer()
{
    if (s_actif.load()) {
        return true;
    }
    const size_t avant = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init : %s", esp_err_to_name(err));
        return false;
    }
    ble_hs_cfg.sync_cb = sur_sync;
    ble_hs_cfg.reset_cb = sur_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(SERVICES);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(SERVICES);
    }
    if (rc == 0) {
        rc = ble_svc_gap_device_name_set(NOM);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "Services GATT : %d", rc);
    }
    s_actif.store(true);
    s_connecte.store(false);
    nimble_port_freertos_init(tache_hote);
    ESP_LOGI(TAG, "Bluetooth démarré (mémoire interne : %u -> %u octets libres)", static_cast<unsigned>(avant),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return true;
}

void ble_arreter()
{
    if (!s_actif.exchange(false)) {
        return;
    }
    if (s_connecte.load()) {
        ble_gap_terminate(s_conn.load(), BLE_ERR_REM_USER_CONN_TERM);
    }
    ble_gap_adv_stop();
    const int rc = nimble_port_stop();
    if (rc == 0) {
        nimble_port_deinit();
    } else {
        ESP_LOGW(TAG, "nimble_port_stop : %d", rc);
    }
    s_connecte.store(false);
    ESP_LOGI(TAG, "Bluetooth arrêté (mémoire interne libre : %u octets)",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
}

bool ble_actif()
{
    return s_actif.load();
}

bool ble_connecte()
{
    return s_actif.load() && s_connecte.load();
}

void ble_ecran_change(int ecran)
{
    (void)ecran;
    if (s_actif.load() && s_connecte.load()) {
        ble_gatts_chr_updated(s_etat_handle);
    }
}

} // namespace montre
