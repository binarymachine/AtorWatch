/*
 * AtorSpeed, lecture du régime moteur par un module OBD « ELM327 »
 * en Bluetooth basse consommation (la montre est le central, NimBLE).
 *
 * Écrit uniquement à partir des commandes publiques de l'ELM327 (fiche technique
 * ELM327) et du mode 01 de l'OBD-II (PID 0C = régime) :
 *   ATZ (réinitialisation), ATE0 (pas d'écho), ATL0, ATS0 (pas d'espaces),
 *   ATH0 (pas d'en-têtes), ATSP0 (protocole automatique), ATAT2 / ATAT1 (délai
 *   adaptatif, gardé seulement si le module répond « OK »), ATDPN (numéro du
 *   protocole, pour le journal), puis « 01 0C » en boucle, avec le nombre de
 *   réponses attendues (« 010C1 », ELM ≥ 1.3) si le module l'accepte.
 * Aucune autre commande n'est envoyée à la voiture (aucun autre mode, aucun
 * effacement, aucune écriture). Une seule requête à la fois : la suivante part
 * dès la réponse précédente, sans file d'attente.
 *
 * Recherche automatique, sans question : seuls les modules reconnus comme OBD
 * (nom typique, ou service courant des clones sans nom) sont retenus ; le plus
 * fort s'il y en a plusieurs. Le dernier module qui a répondu comme un ELM327
 * est retenu (NVS « montre » / « as_adr ») et essayé en premier. Son adresse
 * n'est jamais écrite dans le journal.
 *
 * La pile Bluetooth ne tourne que pendant qu'AtorSpeed est ouverte.
 *
 * La recherche, la connexion, le module retenu et l'initialisation
 * sont communs ; une autre application peut donner sa propre boucle de lecture
 * (ObdLecteur) et utiliser obd_commande(), une requête à la fois, comme ici.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "suivi_trames.hpp"

namespace montre {

namespace {

constexpr char TAG[] = "atorspeed_obd";

// Bits d'événements (tâche Bluetooth -> tâche de lecture)
constexpr EventBits_t EV_SYNC = 1 << 0;
constexpr EventBits_t EV_DISC_FINI = 1 << 1;
constexpr EventBits_t EV_RETENU_VU = 1 << 2;     // le module retenu a été vu pendant la recherche
constexpr EventBits_t EV_CONNEXION = 1 << 3;     // résultat de la connexion (s_conn_ok)
constexpr EventBits_t EV_DECONNECTE = 1 << 4;
constexpr EventBits_t EV_GATT_FINI = 1 << 5;     // fin d'une procédure GATT (s_gatt_statut)
constexpr EventBits_t EV_REPONSE = 1 << 6;       // invite « > » reçue
constexpr EventBits_t EV_ARRET = 1 << 7;
constexpr EventBits_t EV_TACHE_FINIE = 1 << 8;

constexpr int NB_CANDIDATS = 16;
constexpr int64_t MISE_A_L_ECART_US = 30 * 1000000LL;   // module qui n'a pas répondu en ELM327

struct Candidat {
    bool utilise;
    ble_addr_t adresse;
    int8_t rssi;
    bool service_obd;      // service courant d'un clone annoncé
    bool connectable;
    char nom[24];
};

struct Ecart {
    ble_addr_t adresse;
    int64_t jusqua_us;
};

// Services courants des clones ELM327 en Bluetooth basse consommation.
enum class Famille : uint8_t { AUCUNE, FFF0, FFE0, F18F0, E781, NUS, GENERIQUE };

// E7810A71-73AE-499D-8C15-FAA9AEF0C3F2 (modules « vLinker » / « iCar »), caractéristique BEF8D6C9-…
const ble_uuid128_t UUID_E781 = BLE_UUID128_INIT(0xf2, 0xc3, 0xf0, 0xae, 0xa9, 0xfa, 0x15, 0x8c, 0x9d, 0x49, 0xae,
                                                 0x73, 0x71, 0x0a, 0x81, 0xe7);
const ble_uuid128_t UUID_E781_CAR = BLE_UUID128_INIT(0x9f, 0x9f, 0x00, 0xc1, 0x58, 0xbd, 0x32, 0xb6, 0x9e, 0x4c,
                                                     0x21, 0x9c, 0xc9, 0xd6, 0xf8, 0xbe);
// Service série « Nordic UART » (générique) : 6E400001-B5A3-F393-E0A9-E50E24DCCA9E
const ble_uuid128_t UUID_NUS = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                                0xb5, 0x01, 0x00, 0x40, 0x6e);
const ble_uuid128_t UUID_NUS_RX = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                                   0xb5, 0x02, 0x00, 0x40, 0x6e);   // écriture
const ble_uuid128_t UUID_NUS_TX = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                                   0xb5, 0x03, 0x00, 0x40, 0x6e);   // notification

// --- État partagé ---
portMUX_TYPE s_verrou = portMUX_INITIALIZER_UNLOCKED;
EventGroupHandle_t s_ev = nullptr;
std::atomic<bool> s_actif{false};
TaskHandle_t s_tache = nullptr;
uint8_t s_own_addr_type = 0;

Candidat s_candidats[NB_CANDIDATS];
Ecart s_ecarts[4];
bool s_retenu_ok = false;
ble_addr_t s_retenu = {};
char s_filtre[24] = "";            // essais : seulement les noms qui contiennent ce texte (vide = aucun filtre)
const ObdLecteur *s_lecteur = nullptr;   // boucle de lecture d'une autre application
uint16_t s_conn_lecture = BLE_HS_CONN_HANDLE_NONE;

std::atomic<uint16_t> s_conn{BLE_HS_CONN_HANDLE_NONE};
std::atomic<bool> s_conn_ok{false};
std::atomic<int> s_gatt_statut{0};

// Découverte GATT
struct Service { uint16_t debut, fin; Famille famille; };
Service s_services[12];
int s_nb_services = 0;
struct Carac { uint16_t def, val; uint8_t props; ble_uuid_any_t uuid; };
Carac s_caracs[12];
int s_nb_caracs = 0;
uint16_t s_cccd = 0;

// Liaison série du module
uint16_t s_h_notif = 0;
uint16_t s_h_ecrire = 0;
bool s_ecrire_sans_reponse = false;
char s_rx[512];
size_t s_rx_n = 0;

// Ce que voit l'application
ObdInfo s_info = {};
// Trames manquées (tâche de lecture) ; copie lue par les autres tâches sous s_verrou.
trames::Suivi s_suivi;
ObdCompteurs s_compteurs = {};

void publier_compteurs()
{
    const trames::Compteurs &c = s_suivi.compteurs();
    portENTER_CRITICAL(&s_verrou);
    s_compteurs.regimes = c.regimes;
    s_compteurs.pas_de_reponse = c.pas_de_reponse;
    s_compteurs.no_data = c.no_data;
    s_compteurs.stopped = c.stopped;
    s_compteurs.erreur = c.erreur;
    s_compteurs.autre = c.autre;
    s_compteurs.contact_coupe = c.contact_coupe;
    s_compteurs.plus_long_trou_ms = c.plus_long_trou_ms;
    portEXIT_CRITICAL(&s_verrou);
}
int64_t s_horodatages[24];
int s_nb_horo = 0;
int s_idx_horo = 0;

void etat(ObdEtat e)
{
    portENTER_CRITICAL(&s_verrou);
    const bool change = s_info.etat != e;
    s_info.etat = e;
    if (e != ObdEtat::LECTURE) {
        s_info.regime_ok = false;
    }
    portEXIT_CRITICAL(&s_verrou);
    if (change) {
        static const char *const NOMS[] = {"arrêt", "recherche", "connexion", "contact coupé", "lecture",
                                           "module perdu", "module occupé"};
        ESP_LOGI(TAG, "État : %s", NOMS[static_cast<int>(e)]);
    }
}

bool arret_demande()
{
    return !s_actif.load();
}

EventBits_t attendre(EventBits_t bits, int ms)
{
    return xEventGroupWaitBits(s_ev, bits | EV_ARRET, pdTRUE, pdFALSE, pdMS_TO_TICKS(ms));
}

bool meme_adresse(const ble_addr_t &a, const ble_addr_t &b)
{
    return a.type == b.type && std::memcmp(a.val, b.val, 6) == 0;
}

bool contient_sans_casse(const char *texte, const char *motif)
{
    const size_t n = std::strlen(texte), m = std::strlen(motif);
    for (size_t i = 0; m > 0 && i + m <= n; ++i) {
        size_t j = 0;
        while (j < m && std::toupper(static_cast<unsigned char>(texte[i + j])) ==
                            std::toupper(static_cast<unsigned char>(motif[j]))) {
            ++j;
        }
        if (j == m) {
            return true;
        }
    }
    return false;
}

// Noms typiques des modules OBD (sans tenir compte des majuscules).
bool nom_obd(const char *nom)
{
    static const char *const MOTIFS[] = {"OBD", "ELM", "V-LINK", "VLINK", "VIECAR", "VEEPEAK", "VGATE",
                                         "KONNWEI", "ICAR", "CARLY"};
    for (const char *m : MOTIFS) {
        if (contient_sans_casse(nom, m)) {
            return true;
        }
    }
    return false;
}

void lire_retenu()
{
    nvs_handle_t h = 0;
    uint8_t o[7] = {};
    size_t n = sizeof(o);
    s_retenu_ok = false;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "as_adr", o, &n) == ESP_OK && n == sizeof(o)) {
            s_retenu.type = o[0];
            std::memcpy(s_retenu.val, o + 1, 6);
            s_retenu_ok = true;
        }
        nvs_close(h);
    }
}

void garder_retenu(const ble_addr_t &a)
{
    if (s_retenu_ok && meme_adresse(a, s_retenu)) {
        return;
    }
    uint8_t o[7];
    o[0] = a.type;
    std::memcpy(o + 1, a.val, 6);
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "as_adr", o, sizeof(o));
        nvs_commit(h);
        nvs_close(h);
    }
    s_retenu = a;
    s_retenu_ok = true;
    ESP_LOGI(TAG, "Module retenu pour les prochaines fois (adresse gardée, non affichée)");
}

bool mis_a_l_ecart(const ble_addr_t &a)
{
    const int64_t t = esp_timer_get_time();
    for (const Ecart &e : s_ecarts) {
        if (e.jusqua_us > t && meme_adresse(e.adresse, a)) {
            return true;
        }
    }
    return false;
}

void mettre_a_l_ecart(const ble_addr_t &a)
{
    int plus_vieux = 0;
    for (int i = 0; i < 4; ++i) {
        if (s_ecarts[i].jusqua_us < s_ecarts[plus_vieux].jusqua_us) {
            plus_vieux = i;
        }
    }
    s_ecarts[plus_vieux].adresse = a;
    s_ecarts[plus_vieux].jusqua_us = esp_timer_get_time() + MISE_A_L_ECART_US;
}

bool uuid16_obd(uint16_t u)
{
    return u == 0xFFF0 || u == 0xFFE0 || u == 0x18F0;
}

// --- Événements Bluetooth (tâche hôte NimBLE) ---

void noter_annonce(const struct ble_gap_disc_desc &d)
{
    struct ble_hs_adv_fields f = {};
    if (ble_hs_adv_parse_fields(&f, d.data, d.length_data) != 0) {
        return;
    }
    bool service = false;
    for (int i = 0; i < f.num_uuids16; ++i) {
        service = service || uuid16_obd(ble_uuid_u16(&f.uuids16[i].u));
    }
    for (int i = 0; i < f.num_uuids128; ++i) {
        service = service || ble_uuid_cmp(&f.uuids128[i].u, &UUID_E781.u) == 0 ||
                  ble_uuid_cmp(&f.uuids128[i].u, &UUID_NUS.u) == 0;
    }
    portENTER_CRITICAL(&s_verrou);
    Candidat *c = nullptr;
    for (Candidat &x : s_candidats) {
        if (x.utilise && meme_adresse(x.adresse, d.addr)) {
            c = &x;
            break;
        }
    }
    if (c == nullptr) {
        for (Candidat &x : s_candidats) {
            if (!x.utilise) {
                c = &x;
                std::memset(c, 0, sizeof(*c));
                c->utilise = true;
                c->adresse = d.addr;
                c->rssi = d.rssi;
                break;
            }
        }
    }
    if (c != nullptr) {
        c->rssi = d.rssi > c->rssi ? d.rssi : c->rssi;
        c->service_obd = c->service_obd || service;
        if (d.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND || d.event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) {
            c->connectable = true;
        }
        if (f.name != nullptr && f.name_len > 0) {
            const size_t n = f.name_len < sizeof(c->nom) - 1 ? f.name_len : sizeof(c->nom) - 1;
            std::memcpy(c->nom, f.name, n);
            c->nom[n] = '\0';
        }
    }
    portEXIT_CRITICAL(&s_verrou);
    if (s_retenu_ok && meme_adresse(d.addr, s_retenu) && (s_filtre[0] == '\0' || (c && contient_sans_casse(c->nom, s_filtre)))) {
        xEventGroupSetBits(s_ev, EV_RETENU_VU);
    }
}

void recevoir(const struct os_mbuf *om)
{
    uint8_t tampon[256];
    const uint16_t n = OS_MBUF_PKTLEN(om) < sizeof(tampon) ? OS_MBUF_PKTLEN(om) : sizeof(tampon);
    os_mbuf_copydata(om, 0, n, tampon);
    bool invite = false;
    portENTER_CRITICAL(&s_verrou);
    for (uint16_t i = 0; i < n; ++i) {
        const char c = static_cast<char>(tampon[i]);
        if (c == '\0') {
            continue;       // certains clones envoient des octets nuls
        }
        if (s_rx_n < sizeof(s_rx) - 1) {
            s_rx[s_rx_n++] = c;
        }
        invite = invite || c == '>';
    }
    portEXIT_CRITICAL(&s_verrou);
    if (invite) {
        xEventGroupSetBits(s_ev, EV_REPONSE);
    }
}

int sur_gap(struct ble_gap_event *ev, void *arg)
{
    (void)arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_DISC:
        noter_annonce(ev->disc);
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        xEventGroupSetBits(s_ev, EV_DISC_FINI);
        break;
    case BLE_GAP_EVENT_CONNECT:
        s_conn_ok.store(ev->connect.status == 0);
        if (ev->connect.status == 0) {
            s_conn.store(ev->connect.conn_handle);
        }
        xEventGroupSetBits(s_ev, EV_CONNEXION);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "Module déconnecté (raison %d)", ev->disconnect.reason);
        s_conn.store(BLE_HS_CONN_HANDLE_NONE);
        xEventGroupSetBits(s_ev, EV_DECONNECTE);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (ev->notify_rx.attr_handle == s_h_notif) {
            recevoir(ev->notify_rx.om);
        }
        break;
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU %u", ev->mtu.value);
        break;
    default:
        break;
    }
    return 0;
}

Famille famille_de(const ble_uuid_t *u)
{
    if (u->type == BLE_UUID_TYPE_16) {
        switch (ble_uuid_u16(u)) {
        case 0xFFF0: return Famille::FFF0;
        case 0xFFE0: return Famille::FFE0;
        case 0x18F0: return Famille::F18F0;
        case 0x1800: case 0x1801: case 0x180A: case 0x180F: return Famille::AUCUNE;   // services standard
        default: return Famille::GENERIQUE;
        }
    }
    if (ble_uuid_cmp(u, &UUID_E781.u) == 0) {
        return Famille::E781;
    }
    if (ble_uuid_cmp(u, &UUID_NUS.u) == 0) {
        return Famille::NUS;
    }
    return Famille::GENERIQUE;
}

int sur_service(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    (void)conn;
    (void)arg;
    if (err->status == 0 && svc != nullptr) {
        if (s_nb_services < 12) {
            s_services[s_nb_services++] = {svc->start_handle, svc->end_handle, famille_de(&svc->uuid.u)};
        }
        return 0;
    }
    s_gatt_statut.store(err->status == BLE_HS_EDONE ? 0 : err->status);
    xEventGroupSetBits(s_ev, EV_GATT_FINI);
    return 0;
}

int sur_carac(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    (void)conn;
    (void)arg;
    if (err->status == 0 && chr != nullptr) {
        if (s_nb_caracs < 12) {
            s_caracs[s_nb_caracs++] = {chr->def_handle, chr->val_handle, chr->properties, chr->uuid};
        }
        return 0;
    }
    s_gatt_statut.store(err->status == BLE_HS_EDONE ? 0 : err->status);
    xEventGroupSetBits(s_ev, EV_GATT_FINI);
    return 0;
}

int sur_descripteur(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_val, const struct ble_gatt_dsc *dsc,
                    void *arg)
{
    (void)conn;
    (void)chr_val;
    (void)arg;
    if (err->status == 0 && dsc != nullptr) {
        if (dsc->uuid.u.type == BLE_UUID_TYPE_16 && ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) {
            s_cccd = dsc->handle;
        }
        return 0;
    }
    s_gatt_statut.store(err->status == BLE_HS_EDONE ? 0 : err->status);
    xEventGroupSetBits(s_ev, EV_GATT_FINI);
    return 0;
}

int sur_ecriture(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    (void)conn;
    (void)attr;
    (void)arg;
    s_gatt_statut.store(err->status);
    xEventGroupSetBits(s_ev, EV_GATT_FINI);
    return 0;
}

void sur_sync()
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    xEventGroupSetBits(s_ev, EV_SYNC);
}

void sur_reset(int raison)
{
    ESP_LOGW(TAG, "Pile Bluetooth remise à zéro (%d)", raison);
}

void tache_hote(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// --- Tâche de lecture ---

// Attend la fin d'une procédure GATT ; faux si erreur, coupure ou arrêt.
bool attendre_gatt(int ms)
{
    const EventBits_t b = attendre(EV_GATT_FINI | EV_DECONNECTE, ms);
    if (b & (EV_ARRET | EV_DECONNECTE)) {
        if (b & EV_DECONNECTE) {
            xEventGroupSetBits(s_ev, EV_DECONNECTE);   // laissé pour l'appelant
        }
        return false;
    }
    return (b & EV_GATT_FINI) && s_gatt_statut.load() == 0;
}

bool uuid16_est(const ble_uuid_any_t &u, uint16_t v)
{
    return u.u.type == BLE_UUID_TYPE_16 && ble_uuid_u16(&u.u) == v;
}

bool peut_ecrire(uint8_t p)
{
    return p & (BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP);
}

bool peut_notifier(uint8_t p)
{
    return p & (BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE);
}

// Trouve la liaison série du module (service connu, sinon le premier service qui a
// une caractéristique « notification » et une « écriture »).
bool preparer_liaison(uint16_t conn)
{
    s_nb_services = 0;
    xEventGroupClearBits(s_ev, EV_GATT_FINI);
    if (ble_gattc_disc_all_svcs(conn, sur_service, nullptr) != 0 || !attendre_gatt(5000)) {
        ESP_LOGW(TAG, "Services du module non lus");
        return false;
    }
    static const Famille ORDRE[] = {Famille::FFF0, Famille::FFE0, Famille::F18F0, Famille::E781, Famille::NUS,
                                    Famille::GENERIQUE};
    for (Famille voulue : ORDRE) {
        for (int i = 0; i < s_nb_services; ++i) {
            const Service sv = s_services[i];
            if (sv.famille != voulue) {
                continue;
            }
            s_nb_caracs = 0;
            xEventGroupClearBits(s_ev, EV_GATT_FINI);
            if (ble_gattc_disc_all_chrs(conn, sv.debut, sv.fin, sur_carac, nullptr) != 0 || !attendre_gatt(5000)) {
                continue;
            }
            int notif = -1, ecr = -1;
            for (int k = 0; k < s_nb_caracs; ++k) {
                const Carac &c = s_caracs[k];
                bool n = false, w = false;
                switch (voulue) {
                case Famille::FFF0: n = uuid16_est(c.uuid, 0xFFF1); w = uuid16_est(c.uuid, 0xFFF2); break;
                case Famille::FFE0: n = w = uuid16_est(c.uuid, 0xFFE1); break;
                case Famille::F18F0: n = uuid16_est(c.uuid, 0x2AF0); w = uuid16_est(c.uuid, 0x2AF1); break;
                case Famille::E781: n = w = ble_uuid_cmp(&c.uuid.u, &UUID_E781_CAR.u) == 0; break;
                case Famille::NUS:
                    n = ble_uuid_cmp(&c.uuid.u, &UUID_NUS_TX.u) == 0;
                    w = ble_uuid_cmp(&c.uuid.u, &UUID_NUS_RX.u) == 0;
                    break;
                default: break;
                }
                if (n && notif < 0 && peut_notifier(c.props)) notif = k;
                if (w && ecr < 0 && peut_ecrire(c.props)) ecr = k;
            }
            // Repli dans le même service : premières caractéristiques qui conviennent.
            for (int k = 0; k < s_nb_caracs; ++k) {
                if (notif < 0 && peut_notifier(s_caracs[k].props)) notif = k;
                if (ecr < 0 && peut_ecrire(s_caracs[k].props)) ecr = k;
            }
            if (notif < 0 || ecr < 0) {
                continue;
            }
            const uint16_t fin_carac = (notif + 1 < s_nb_caracs) ? s_caracs[notif + 1].def - 1 : sv.fin;
            s_cccd = 0;
            xEventGroupClearBits(s_ev, EV_GATT_FINI);
            if (fin_carac > s_caracs[notif].val &&
                ble_gattc_disc_all_dscs(conn, s_caracs[notif].val, fin_carac, sur_descripteur, nullptr) == 0) {
                attendre_gatt(3000);
            }
            if (s_cccd == 0) {
                s_cccd = s_caracs[notif].val + 1;   // place habituelle
            }
            const uint8_t abonnement[2] = {
                static_cast<uint8_t>((s_caracs[notif].props & BLE_GATT_CHR_PROP_NOTIFY) ? 0x01 : 0x02), 0x00};
            s_h_notif = s_caracs[notif].val;
            s_h_ecrire = s_caracs[ecr].val;
            s_ecrire_sans_reponse = s_caracs[ecr].props & BLE_GATT_CHR_PROP_WRITE_NO_RSP;
            xEventGroupClearBits(s_ev, EV_GATT_FINI);
            if (ble_gattc_write_flat(conn, s_cccd, abonnement, sizeof(abonnement), sur_ecriture, nullptr) != 0 ||
                !attendre_gatt(3000)) {
                ESP_LOGW(TAG, "Abonnement aux réponses refusé");
                return false;
            }
            ESP_LOGI(TAG, "Liaison série trouvée (famille %d, écriture %s)", static_cast<int>(voulue),
                     s_ecrire_sans_reponse ? "sans réponse" : "avec réponse");
            return true;
        }
    }
    ESP_LOGW(TAG, "Aucune liaison série sur ce module");
    return false;
}

enum class Reponse { OK, DELAI, COUPE };

// Attend l'invite « > » d'une commande déjà envoyée, sans rien renvoyer
// (un retour seul ferait répéter la dernière commande à l'ELM327).
void attendre_invite(int ms)
{
    portENTER_CRITICAL(&s_verrou);
    const bool deja = std::memchr(s_rx, '>', s_rx_n) != nullptr;
    portEXIT_CRITICAL(&s_verrou);
    if (!deja) {
        const EventBits_t b = attendre(EV_REPONSE | EV_DECONNECTE, ms);
        if (b & EV_DECONNECTE) {
            xEventGroupSetBits(s_ev, EV_DECONNECTE);
        }
    }
}

// Envoie une commande et attend l'invite « > ». Le texte reçu (sans « > ») va dans rep.
Reponse commande(uint16_t conn, const char *cmd, char *rep, size_t taille, int ms)
{
    portENTER_CRITICAL(&s_verrou);
    s_rx_n = 0;
    portEXIT_CRITICAL(&s_verrou);
    xEventGroupClearBits(s_ev, EV_REPONSE);
    char ligne[24];
    const int n = std::snprintf(ligne, sizeof(ligne), "%s\r", cmd);
    int rc = 0;
    for (int essai = 0; essai < 5; ++essai) {
        if (s_ecrire_sans_reponse) {
            rc = ble_gattc_write_no_rsp_flat(conn, s_h_ecrire, ligne, n);
        } else {
            rc = ble_gattc_write_flat(conn, s_h_ecrire, ligne, n, nullptr, nullptr);
        }
        if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));   // tampons Bluetooth pleins : on réessaie
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "Écriture refusée (%d)", rc);
        return Reponse::COUPE;
    }
    const EventBits_t b = attendre(EV_REPONSE | EV_DECONNECTE, ms);
    if (b & (EV_ARRET | EV_DECONNECTE)) {
        if (b & EV_DECONNECTE) {
            xEventGroupSetBits(s_ev, EV_DECONNECTE);
        }
        return Reponse::COUPE;
    }
    portENTER_CRITICAL(&s_verrou);
    size_t k = 0;
    for (size_t i = 0; i < s_rx_n && s_rx[i] != '>' && k + 1 < taille; ++i) {
        rep[k++] = s_rx[i];
    }
    rep[k] = '\0';
    portEXIT_CRITICAL(&s_verrou);
    return (b & EV_REPONSE) ? Reponse::OK : Reponse::DELAI;
}

// Texte sans espaces, retours et en majuscules (pour comparer).
void compacter(const char *src, char *dst, size_t taille)
{
    size_t k = 0;
    for (; *src && k + 1 < taille; ++src) {
        if (*src != ' ' && *src != '\r' && *src != '\n' && *src != '\t') {
            dst[k++] = static_cast<char>(std::toupper(static_cast<unsigned char>(*src)));
        }
    }
    dst[k] = '\0';
}

// Pour le journal : retours remplacés par « | ».
const char *lisible(const char *src)
{
    static char t[96];
    size_t k = 0;
    for (; *src && k + 1 < sizeof(t); ++src) {
        t[k++] = (*src == '\r' || *src == '\n') ? '|' : *src;
    }
    t[k] = '\0';
    return t;
}

int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Cherche « 410C » suivi de 2 octets : régime = (A × 256 + B) / 4.
bool lire_regime(const char *compact, uint16_t &regime)
{
    for (const char *p = std::strstr(compact, "410C"); p != nullptr; p = std::strstr(p + 1, "410C")) {
        int v[4];
        bool ok = true;
        for (int i = 0; i < 4; ++i) {
            v[i] = hex(p[4 + i]);
            ok = ok && v[i] >= 0;
        }
        if (ok) {
            const unsigned brut = (v[0] << 12) | (v[1] << 8) | (v[2] << 4) | v[3];
            regime = static_cast<uint16_t>(brut / 4);
            return true;
        }
    }
    return false;
}

void noter_lecture(uint16_t regime, int64_t duree_us)
{
    const int64_t t = esp_timer_get_time();
    s_horodatages[s_idx_horo] = t;
    s_idx_horo = (s_idx_horo + 1) % 24;
    if (s_nb_horo < 24) {
        ++s_nb_horo;
    }
    float par_s = 0;
    if (s_nb_horo >= 2) {
        const int64_t premier = s_horodatages[(s_idx_horo - s_nb_horo + 24) % 24];
        if (t > premier) {
            par_s = (s_nb_horo - 1) * 1e6f / static_cast<float>(t - premier);
        }
    }
    portENTER_CRITICAL(&s_verrou);
    const bool nouveau = s_info.etat != ObdEtat::LECTURE;
    s_info.regime = regime;
    s_info.regime_ok = true;
    s_info.numero++;
    s_info.recu_us = t;
    s_info.lectures_s = par_s;
    s_info.duree_ms = static_cast<uint16_t>(duree_us / 1000);
    s_info.etat = ObdEtat::LECTURE;
    portEXIT_CRITICAL(&s_verrou);
    if (nouveau) {
        ESP_LOGI(TAG, "État : lecture du régime (%u tr/min)", regime);
    }
}

// Commandes de réglage du module (réponses « ? » abandonnées sans bloquer).
bool initialiser(uint16_t conn)
{
    char rep[128];
    char c[128];
    bool elm = false;
    // ATZ : réinitialisation (environ 1 s) ; réponse attendue « ELM327 v… ».
    Reponse r = commande(conn, "ATZ", rep, sizeof(rep), 4000);
    if (r == Reponse::COUPE) return false;
    compacter(rep, c, sizeof(c));
    elm = std::strstr(c, "ELM") != nullptr;
    ESP_LOGI(TAG, "ATZ -> %s", r == Reponse::OK ? lisible(rep) : "(pas de réponse)");
    if (!elm) {
        const bool rien = r != Reponse::OK;
        r = commande(conn, "ATI", rep, sizeof(rep), 2000);
        if (r == Reponse::COUPE) return false;
        if (rien && r != Reponse::OK) {
            ESP_LOGI(TAG, "ATI -> (pas de réponse) : module muet, déconnexion");
            return false;   // ni ATZ ni ATI : inutile d'essayer les réglages (gagne ~7 s)
        }
        compacter(rep, c, sizeof(c));
        elm = std::strstr(c, "ELM") != nullptr;
    }
    static const char *const REGLAGES[] = {"ATE0", "ATL0", "ATS0", "ATH0", "ATSP0"};
    int ok = 0;
    for (const char *cmd : REGLAGES) {
        r = commande(conn, cmd, rep, sizeof(rep), 1500);
        if (r == Reponse::COUPE) return false;
        compacter(rep, c, sizeof(c));
        const bool accepte = r == Reponse::OK && std::strstr(c, "OK") != nullptr;
        ok += accepte ? 1 : 0;
        ESP_LOGI(TAG, "%s -> %s", cmd, r == Reponse::OK ? lisible(rep) : "(pas de réponse)");
    }
    if (!elm && ok == 0) {
        return false;       // ce n'est pas un ELM327 (ou il ne répond pas)
    }
    // Délai adaptatif : le plus rapide accepté.
    for (const char *cmd : {"ATAT2", "ATAT1"}) {
        r = commande(conn, cmd, rep, sizeof(rep), 1500);
        if (r == Reponse::COUPE) return false;
        compacter(rep, c, sizeof(c));
        ESP_LOGI(TAG, "%s -> %s", cmd, r == Reponse::OK ? lisible(rep) : "(pas de réponse)");
        if (r == Reponse::OK && std::strstr(c, "OK") != nullptr) {
            break;
        }
    }
    return true;
}

bool reponse_sans_moteur(const char *c)
{
    return std::strstr(c, "NODATA") || std::strstr(c, "UNABLE") || std::strstr(c, "ERROR") ||
           std::strstr(c, "STOPPED") || std::strstr(c, "BUSINIT") || std::strstr(c, "SEARCHING") ||
           std::strstr(c, "?") || c[0] == '\0';
}

// Boucle de lecture : rend la main à la coupure (vrai = module perdu).
// Une mauvaise réponse ne fait plus passer à « contact coupé » tout de suite : voir
// suivi_trames.hpp (3 mauvaises réponses de suite ou 2 s sans régime valide). Commandes inchangées.
void lire_en_boucle(uint16_t conn)
{
    char rep[160];
    char c[160];
    bool premier = true;
    int compte = -1;          // réponse unique « 010C1 » : -1 à essayer, 0 refusée, 1 acceptée
    int delais = 0;
    s_suivi.connexion();
    bool protocole_lu = false;
    int64_t dernier_journal = esp_timer_get_time();
    uint32_t lectures_journal = 0;
    while (!arret_demande()) {
        const char *cmd = (compte == 1 || (compte == -1 && !premier)) ? "010C1" : "010C";
        const int64_t debut = esp_timer_get_time();
        // La première requête lance la recherche du protocole (jusqu'à ~15 s en ligne K).
        const Reponse r = commande(conn, cmd, rep, sizeof(rep), premier ? 20000 : 2500);
        if (r == Reponse::COUPE) {
            return;
        }
        if (r == Reponse::DELAI) {
            ESP_LOGW(TAG, "%s : pas de réponse", cmd);
            s_suivi.pas_de_reponse();
            publier_compteurs();
            // Laisser au module le temps de finir (sinon il répond « STOPPED »).
            attendre_invite(1500);
            if (++delais >= 3) {
                ESP_LOGW(TAG, "Module muet : nouvelle initialisation");
                if (!initialiser(conn)) {
                    etat(ObdEtat::OCCUPE);
                    return;
                }
                delais = 0;
                premier = true;
            }
            continue;
        }
        delais = 0;
        compacter(rep, c, sizeof(c));
        uint16_t regime = 0;
        if (compte == -1 && !premier && std::strchr(c, '?') != nullptr) {
            compte = 0;   // « 010C1 » refusé (ELM < 1.3) : on garde « 010C »
            ESP_LOGI(TAG, "010C1 refusé : lecture sans nombre de réponses");
            continue;
        }
        if (lire_regime(c, regime) && regime <= 16000) {
            if (compte == -1 && !premier) {
                compte = 1;
                ESP_LOGI(TAG, "010C1 accepté (réponse unique)");
            }
            premier = false;
            s_suivi.regime(esp_timer_get_time());
            publier_compteurs();
            noter_lecture(regime, esp_timer_get_time() - debut);
            ++lectures_journal;
            if (!protocole_lu) {
                protocole_lu = true;
                char p[32];
                if (commande(conn, "ATDPN", p, sizeof(p), 1500) == Reponse::OK) {
                    compacter(p, c, sizeof(c));
                    portENTER_CRITICAL(&s_verrou);
                    std::snprintf(s_info.protocole, sizeof(s_info.protocole), "%.7s", c);
                    portEXIT_CRITICAL(&s_verrou);
                    ESP_LOGI(TAG, "Protocole %s", c);
                }
            }
        } else {
            ESP_LOGI(TAG, "%s -> %s", cmd, lisible(rep));
            bool sans_moteur = false;
            const trames::Trame type = trames::classer(c, sans_moteur);
            const trames::Decision d = s_suivi.mauvaise(type, sans_moteur, esp_timer_get_time());
            publier_compteurs();
            if (d.contact_coupe) {
                etat(ObdEtat::CONTACT_COUPE);
            }
            if (d.relancer_protocole) {
                premier = true;    // nouvelle recherche du protocole à la prochaine requête
            }
            if (d.pause) {
                attendre(EV_DECONNECTE, 1000);   // sans marteler le module
                if (!s_actif.load() || s_conn.load() == BLE_HS_CONN_HANDLE_NONE) {
                    return;
                }
            }
        }
        const int64_t t = esp_timer_get_time();
        if (t - dernier_journal >= 10 * 1000000LL) {
            ObdInfo i = obd_info();
            ESP_LOGI(TAG, "%lu lectures en %.1f s (%.1f par seconde, dernière en %u ms, protocole %s, réponse unique %s)",
                     static_cast<unsigned long>(lectures_journal), (t - dernier_journal) / 1e6,
                     lectures_journal * 1e6 / (t - dernier_journal), i.duree_ms, i.protocole,
                     compte == 1 ? "oui" : (compte == 0 ? "non" : "?"));
            dernier_journal = t;
            lectures_journal = 0;
        }
    }
}

bool choisir(ble_addr_t &choix, char *nom, size_t taille_nom)
{
    int meilleur = -1;
    int8_t rssi = -128;
    bool retenu = false;
    int vus = 0, obd = 0;
    portENTER_CRITICAL(&s_verrou);
    for (int i = 0; i < NB_CANDIDATS; ++i) {
        const Candidat &c = s_candidats[i];
        if (!c.utilise) {
            continue;
        }
        ++vus;
        bool accepte;
        if (s_filtre[0] != '\0') {
            accepte = contient_sans_casse(c.nom, s_filtre);
        } else {
            accepte = (s_retenu_ok && meme_adresse(c.adresse, s_retenu)) || nom_obd(c.nom) ||
                      (c.service_obd && c.nom[0] == '\0');
        }
        if (!accepte || !c.connectable || mis_a_l_ecart(c.adresse)) {
            continue;
        }
        ++obd;
        const bool est_retenu = s_retenu_ok && meme_adresse(c.adresse, s_retenu);
        if (est_retenu && !retenu) {
            retenu = true;
            meilleur = i;
            rssi = c.rssi;
        } else if (!retenu && c.rssi > rssi) {
            meilleur = i;
            rssi = c.rssi;
        }
    }
    if (meilleur >= 0) {
        choix = s_candidats[meilleur].adresse;
        std::snprintf(nom, taille_nom, "%s", s_candidats[meilleur].nom);
    }
    portEXIT_CRITICAL(&s_verrou);
    ESP_LOGI(TAG, "Recherche : %d appareils vus, %d modules OBD%s", vus, obd,
             meilleur < 0 ? "" : (retenu ? " (module retenu trouvé)" : " (le plus fort est choisi)"));
    if (meilleur >= 0) {
        ESP_LOGI(TAG, "Module choisi : « %s », %d dBm", nom, rssi);
    }
    return meilleur >= 0;
}

void tache_lecture(void *arg)
{
    (void)arg;
    if (!(attendre(EV_SYNC, 5000) & EV_SYNC)) {
        ESP_LOGE(TAG, "Pile Bluetooth pas prête");
    }
    lire_retenu();
    int recherches_vides = 0;
    bool perdu = false;
    while (!arret_demande()) {
        // 1. Recherche
        etat(perdu ? ObdEtat::PERDU : (recherches_vides >= 2 && s_retenu_ok ? ObdEtat::OCCUPE : ObdEtat::RECHERCHE));
        portENTER_CRITICAL(&s_verrou);
        std::memset(s_candidats, 0, sizeof(s_candidats));
        portEXIT_CRITICAL(&s_verrou);
        xEventGroupClearBits(s_ev, EV_DISC_FINI | EV_RETENU_VU);
        struct ble_gap_disc_params p = {};
        p.itvl = 0x50;       // 50 ms
        p.window = 0x40;     // 40 ms
        p.passive = 0;       // demande aussi la réponse d'annonce (nom)
        p.filter_duplicates = 0;
        int rc = ble_gap_disc(s_own_addr_type, 3000, &p, sur_gap, nullptr);
        if (rc != 0) {
            ESP_LOGW(TAG, "Recherche impossible (%d)", rc);
            attendre(0, 1000);
            continue;
        }
        EventBits_t b = attendre(EV_DISC_FINI | EV_RETENU_VU, 4000);
        if (b & EV_RETENU_VU) {
            vTaskDelay(pdMS_TO_TICKS(150));    // le temps de recevoir son nom
            ble_gap_disc_cancel();
        } else if (!(b & EV_DISC_FINI)) {
            ble_gap_disc_cancel();
        }
        if (arret_demande()) {
            break;
        }
        ble_addr_t adresse;
        char nom[24] = "";
        if (!choisir(adresse, nom, sizeof(nom))) {
            ++recherches_vides;
            continue;
        }
        // 2. Connexion
        etat(ObdEtat::CONNEXION);
        struct ble_gap_conn_params cp = {};
        cp.scan_itvl = 0x30;
        cp.scan_window = 0x30;
        cp.itvl_min = 6;              // 7,5 ms : réponses du module reçues au plus tôt
        cp.itvl_max = 12;             // 15 ms
        cp.latency = 0;
        cp.supervision_timeout = 300; // 3 s
        xEventGroupClearBits(s_ev, EV_CONNEXION | EV_DECONNECTE | EV_GATT_FINI | EV_REPONSE);
        s_conn_ok.store(false);
        rc = ble_gap_connect(s_own_addr_type, &adresse, 6000, &cp, sur_gap, nullptr);
        if (rc != 0) {
            ESP_LOGW(TAG, "Connexion impossible (%d)", rc);
            attendre(0, 500);
            continue;
        }
        b = attendre(EV_CONNEXION, 7000);
        if (!(b & EV_CONNEXION) || !s_conn_ok.load()) {
            ESP_LOGW(TAG, "Le module n'a pas accepté la connexion");
            ble_gap_conn_cancel();
            etat(ObdEtat::OCCUPE);
            ++recherches_vides;
            attendre(0, 2000);
            continue;
        }
        const uint16_t conn = s_conn.load();
        recherches_vides = 0;
        ble_gattc_exchange_mtu(conn, nullptr, nullptr);
        bool ok = preparer_liaison(conn);
        if (ok) {
            ok = initialiser(conn);
            if (!ok && !(xEventGroupGetBits(s_ev) & EV_DECONNECTE) && !arret_demande()) {
                // Il est connecté mais ne répond pas en ELM327 : occupé par un autre appareil ?
                ESP_LOGW(TAG, "Pas de réponse ELM327 : module occupé ?");
                etat(ObdEtat::OCCUPE);
                mettre_a_l_ecart(adresse);
            }
        }
        if (ok) {
            garder_retenu(adresse);
            perdu = false;
            if (s_lecteur != nullptr && s_lecteur->boucle != nullptr) {
                s_conn_lecture = conn;
                s_lecteur->boucle(s_lecteur->contexte);   // lecture d'une autre application
                s_conn_lecture = BLE_HS_CONN_HANDLE_NONE;
            } else {
                lire_en_boucle(conn);   // « Connexion… » jusqu'à la première réponse du moteur
            }
        }
        perdu = !arret_demande();
        if (s_conn.load() != BLE_HS_CONN_HANDLE_NONE) {
            ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
            attendre(EV_DECONNECTE, 2000);
        }
        if (!ok && !arret_demande() && obd_info().etat != ObdEtat::OCCUPE) {
            mettre_a_l_ecart(adresse);   // pas de liaison série : ce n'est pas un module OBD
        }
        if (!ok && !arret_demande()) {
            const bool occupe = obd_info().etat == ObdEtat::OCCUPE;
            perdu = false;
            if (occupe) {
                attendre(0, 3000);
            }
        }
    }
    xEventGroupSetBits(s_ev, EV_TACHE_FINIE);
    s_tache = nullptr;
    vTaskDelete(nullptr);
}

} // namespace

bool obd_demarrer(const ObdLecteur *lecteur)
{
    if (s_actif.load()) {
        return true;
    }
    s_lecteur = lecteur;
    if (s_ev == nullptr) {
        s_ev = xEventGroupCreate();
    }
    xEventGroupClearBits(s_ev, 0xFFFFFF);
    portENTER_CRITICAL(&s_verrou);
    s_info = {};
    std::snprintf(s_info.protocole, sizeof(s_info.protocole), "?");
    s_suivi.remettre_a_zero();
    s_compteurs = {};
    s_info.etat = ObdEtat::RECHERCHE;
    s_nb_horo = 0;
    s_idx_horo = 0;
    portEXIT_CRITICAL(&s_verrou);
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
    ble_svc_gap_device_name_set(lecteur != nullptr && lecteur->nom_bluetooth != nullptr ? lecteur->nom_bluetooth
                                                                                         : "AtorSpeed");
    s_actif.store(true);
    s_conn.store(BLE_HS_CONN_HANDLE_NONE);
    nimble_port_freertos_init(tache_hote);
    if (xTaskCreatePinnedToCore(tache_lecture, "obd_lecture", 6144, nullptr, 5, &s_tache, tskNO_AFFINITY) != pdPASS) {
        ESP_LOGE(TAG, "Tâche de lecture non créée");
    }
    ESP_LOGI(TAG, "Bluetooth démarré (central ; mémoire interne : %u -> %u octets libres)",
             static_cast<unsigned>(avant), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return true;
}

void obd_arreter()
{
    if (!s_actif.exchange(false)) {
        return;
    }
    xEventGroupSetBits(s_ev, EV_ARRET);
    ble_gap_disc_cancel();
    const uint16_t conn = s_conn.load();
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    // La tâche de lecture voit EV_ARRET dans chaque attente et se termine.
    for (int i = 0; i < 60 && s_tache != nullptr; ++i) {
        xEventGroupSetBits(s_ev, EV_ARRET);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (s_tache != nullptr) {
        ESP_LOGW(TAG, "Tâche de lecture encore active");
    }
    const int rc = nimble_port_stop();
    if (rc == 0) {
        nimble_port_deinit();
    } else {
        ESP_LOGW(TAG, "nimble_port_stop : %d", rc);
    }
    s_conn.store(BLE_HS_CONN_HANDLE_NONE);
    portENTER_CRITICAL(&s_verrou);
    s_info.etat = ObdEtat::ARRET;
    s_info.regime_ok = false;
    const ObdCompteurs t = s_compteurs;
    portEXIT_CRITICAL(&s_verrou);
    // Bilan des trames de la séance.
    ESP_LOGI(TAG, "Trames : %lu régimes lus, %lu manquées (pas de réponse %lu, NO DATA %lu, STOPPED %lu, erreur %lu, "
             "autre %lu), contact coupé %lu fois, plus long trou %lu ms", static_cast<unsigned long>(t.regimes),
             static_cast<unsigned long>(t.pas_de_reponse + t.no_data + t.stopped + t.erreur + t.autre),
             static_cast<unsigned long>(t.pas_de_reponse), static_cast<unsigned long>(t.no_data),
             static_cast<unsigned long>(t.stopped), static_cast<unsigned long>(t.erreur),
             static_cast<unsigned long>(t.autre), static_cast<unsigned long>(t.contact_coupe),
             static_cast<unsigned long>(t.plus_long_trou_ms));
    ESP_LOGI(TAG, "Bluetooth arrêté (mémoire interne libre : %u octets)",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
}

// --- Outils pour la boucle de lecture d'une autre application ---

ObdReponse obd_commande(const char *cmd, char *rep, size_t taille, int ms)
{
    const uint16_t conn = s_conn_lecture;
    if (conn == BLE_HS_CONN_HANDLE_NONE || s_conn.load() == BLE_HS_CONN_HANDLE_NONE || arret_demande()) {
        if (taille > 0) {
            rep[0] = '\0';
        }
        return ObdReponse::COUPE;
    }
    switch (commande(conn, cmd, rep, taille, ms)) {
    case Reponse::OK: return ObdReponse::OK;
    case Reponse::DELAI: return ObdReponse::DELAI;
    default: return ObdReponse::COUPE;
    }
}

void obd_attendre_invite(int ms)
{
    attendre_invite(ms);
}

bool obd_reinitialiser()
{
    const uint16_t conn = s_conn_lecture;
    return conn != BLE_HS_CONN_HANDLE_NONE && initialiser(conn);
}

bool obd_arret_demande()
{
    return arret_demande() || s_conn.load() == BLE_HS_CONN_HANDLE_NONE;
}

bool obd_pause(int ms)
{
    if (obd_arret_demande()) {
        return false;
    }
    const EventBits_t b = attendre(EV_DECONNECTE, ms);
    if (b & EV_DECONNECTE) {
        xEventGroupSetBits(s_ev, EV_DECONNECTE);   // laissé pour la tâche de lecture
    }
    return !(b & (EV_ARRET | EV_DECONNECTE)) && !obd_arret_demande();
}

void obd_signaler(ObdEtat e)
{
    etat(e);
}

void obd_compacter(const char *src, char *dst, size_t taille)
{
    compacter(src, dst, taille);
}

bool obd_sans_moteur(const char *compact)
{
    return reponse_sans_moteur(compact);
}

bool obd_actif()
{
    return s_actif.load();
}

ObdCompteurs obd_compteurs()
{
    portENTER_CRITICAL(&s_verrou);
    const ObdCompteurs c = s_compteurs;
    portEXIT_CRITICAL(&s_verrou);
    return c;
}

ObdInfo obd_info()
{
    portENTER_CRITICAL(&s_verrou);
    ObdInfo i = s_info;
    portEXIT_CRITICAL(&s_verrou);
    return i;
}

void obd_oublier_module()
{
    nvs_handle_t h = 0;
    if (nvs_open("montre", NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_key(h, "as_adr");
        nvs_commit(h);
        nvs_close(h);
    }
    s_retenu_ok = false;
    ESP_LOGI(TAG, "Module retenu oublié");
}

bool obd_module_retenu()
{
    nvs_handle_t h = 0;
    size_t n = 0;
    bool ok = false;
    if (nvs_open("montre", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "as_adr", nullptr, &n) == ESP_OK && n == 7;
        nvs_close(h);
    }
    return ok;
}

void obd_filtre(const char *texte)
{
    portENTER_CRITICAL(&s_verrou);
    std::snprintf(s_filtre, sizeof(s_filtre), "%s", texte != nullptr ? texte : "");
    portEXIT_CRITICAL(&s_verrou);
}

const char *obd_filtre_actuel()
{
    return s_filtre;
}

} // namespace montre
