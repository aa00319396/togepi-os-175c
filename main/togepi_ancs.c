/**
 * iPhone notifications over Bluetooth LE.
 * The board advertises with an ANCS solicitation, the iPhone connects and pairs, then the
 * board acts as a GATT client: Notification Source -> Control Point request -> Data Source text.
 */
#include "togepi_ancs.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "TogepiANCS";
#define DEVICE_NAME "TogepiOS-175C"

static const ble_uuid128_t UUID_ANCS = BLE_UUID128_INIT(
    0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4, 0x99, 0x4e, 0xce, 0xb5, 0x31, 0xf4, 0x05, 0x79);
static const ble_uuid128_t UUID_NOTIF_SRC = BLE_UUID128_INIT(
    0xbd, 0x1d, 0xa2, 0x99, 0xe6, 0x25, 0x58, 0x8c, 0xd9, 0x42, 0x01, 0x63, 0x0d, 0x12, 0xbf, 0x9f);
static const ble_uuid128_t UUID_CTRL_PT = BLE_UUID128_INIT(
    0xd9, 0xd9, 0xaa, 0xfd, 0xbd, 0x9b, 0x21, 0x98, 0xa8, 0x49, 0xe1, 0x45, 0xf3, 0xd8, 0xd1, 0x69);
static const ble_uuid128_t UUID_DATA_SRC = BLE_UUID128_INIT(
    0xfb, 0x7b, 0x7c, 0xce, 0x6a, 0xb3, 0x44, 0xbe, 0xb5, 0x4b, 0xd6, 0x24, 0xe9, 0xc6, 0xea, 0x22);

#define MAX_TITLE 60
#define MAX_BODY  156

static bool s_running = false;
static volatile bool s_connected = false;
static uint8_t s_addr_type = 0;
static QueueHandle_t s_notes = NULL;
static uint16_t s_h_ns = 0, s_h_ds = 0, s_h_cp = 0, s_h_end = 0;

/* Requests go out one at a time; Data Source fragments are collected in s_rx */
static struct { uint8_t uid[4]; bool call; } s_pend[6];
static int s_pend_n = 0;
static bool s_waiting = false;
static uint8_t s_rx[340];
static uint16_t s_rx_len = 0;

void ble_store_config_init(void);
static void advertise(void);

static void request_next(uint16_t conn) {
    if (s_waiting || s_pend_n == 0 || !s_h_cp) return;
    uint8_t cmd[12] = { 0, s_pend[0].uid[0], s_pend[0].uid[1], s_pend[0].uid[2], s_pend[0].uid[3],
                        0,                      /* app identifier */
                        1, MAX_TITLE, 0,        /* title, max length */
                        3, MAX_BODY, 0 };       /* message, max length */
    s_rx_len = 0;
    if (ble_gattc_write_flat(conn, s_h_cp, cmd, sizeof(cmd), NULL, NULL) == 0) s_waiting = true;
}

static void pend_pop(void) {
    if (s_pend_n > 0) {
        s_pend_n--;
        memmove(&s_pend[0], &s_pend[1], sizeof(s_pend[0]) * s_pend_n);
    }
    s_waiting = false;
}

/* Copies UTF-8 without leaving half a character at the end */
static void copy_utf8(char *dst, size_t cap, const uint8_t *src, size_t len) {
    size_t n = len < cap - 1 ? len : cap - 1;
    memcpy(dst, src, n);
    size_t k = n;
    while (k > 0 && (dst[k - 1] & 0xC0) == 0x80) k--;
    if (k > 0) {
        uint8_t lead = (uint8_t)dst[k - 1];
        size_t need = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        if (k - 1 + need > n) n = k - 1;
    }
    dst[n] = '\0';
    for (size_t i = 0; i < n; i++) if (dst[i] == '\n' || dst[i] == '\r') dst[i] = ' ';
}

static void on_data_source(uint16_t conn, struct os_mbuf *om) {
    uint16_t n = OS_MBUF_PKTLEN(om);
    if (s_rx_len + n > sizeof(s_rx)) { pend_pop(); request_next(conn); return; }
    os_mbuf_copydata(om, 0, n, s_rx + s_rx_len);
    s_rx_len += n;
    if (s_rx_len < 5) return;

    ancs_note_t note = {0};
    int seen = 0;
    size_t p = 5;
    while (seen < 3) {
        if (p + 3 > s_rx_len) return;                       /* wait for the next fragment */
        uint16_t len = (uint16_t)(s_rx[p + 1] | (s_rx[p + 2] << 8));
        if (p + 3 + len > s_rx_len) return;
        const uint8_t *v = &s_rx[p + 3];
        if (s_rx[p] == 0) copy_utf8(note.app, sizeof(note.app), v, len);
        else if (s_rx[p] == 1) copy_utf8(note.title, sizeof(note.title), v, len);
        else if (s_rx[p] == 3) copy_utf8(note.body, sizeof(note.body), v, len);
        p += 3 + len;
        seen++;
    }
    note.is_call = s_pend_n > 0 && s_pend[0].call;
    if (s_notes) xQueueSend(s_notes, &note, 0);
    pend_pop();
    request_next(conn);
}

static void on_notification_source(uint16_t conn, struct os_mbuf *om) {
    uint8_t b[8];
    if (OS_MBUF_PKTLEN(om) < 8) return;
    os_mbuf_copydata(om, 0, 8, b);
    bool added = (b[0] == 0), silent = b[1] & 0x01, old = b[1] & 0x04;
    if (!added || silent || old || s_pend_n >= 6) return;   /* only new notifications that would ring */
    memcpy(s_pend[s_pend_n].uid, &b[4], 4);
    s_pend[s_pend_n].call = (b[2] == 1);
    s_pend_n++;
    request_next(conn);
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr, const struct ble_gatt_dsc *dsc, void *arg);

static int subscribed_cb(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg) {
    (void)attr;
    if (err->status != 0) { ESP_LOGW(TAG, "subscribe failed: %d", err->status); return 0; }
    /* Data Source first, then Notification Source, so no reply can be missed */
    if (arg == NULL) ble_gattc_disc_all_dscs(conn, s_h_ns, s_h_end, dsc_cb, (void *)1);
    else ESP_LOGI(TAG, "iPhone notifications ready");
    return 0;
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr, const struct ble_gatt_dsc *dsc, void *arg) {
    static uint16_t found;
    if (err->status == 0) {
        /* The first CCCD after the value handle belongs to this characteristic */
        if (!found && dsc->handle > chr && ble_uuid_cmp(&dsc->uuid.u, BLE_UUID16_DECLARE(BLE_GATT_DSC_CLT_CFG_UUID16)) == 0)
            found = dsc->handle;
        return 0;
    }
    if (found) {
        static const uint8_t on[2] = { 1, 0 };
        uint16_t h = found;
        found = 0;
        ble_gattc_write_flat(conn, h, on, sizeof(on), subscribed_cb, arg);
    }
    return 0;
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg) {
    (void)arg;
    if (err->status == 0) {
        if (ble_uuid_cmp(&chr->uuid.u, &UUID_NOTIF_SRC.u) == 0) s_h_ns = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &UUID_DATA_SRC.u) == 0) s_h_ds = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &UUID_CTRL_PT.u) == 0) s_h_cp = chr->val_handle;
    } else if (s_h_ns && s_h_ds && s_h_cp) {
        ble_gattc_disc_all_dscs(conn, s_h_ds, s_h_end, dsc_cb, NULL);
    }
    return 0;
}

static int svc_cb(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg) {
    (void)arg;
    static uint16_t start;
    if (err->status == 0) {
        start = svc->start_handle;
        s_h_end = svc->end_handle;
    } else if (start) {
        uint16_t st = start;
        start = 0;
        ble_gattc_disc_all_chrs(conn, st, s_h_end, chr_cb, NULL);
    } else {
        ESP_LOGW(TAG, "ANCS not offered: allow system notifications for this device on the iPhone");
    }
    return 0;
}

static int gap_cb(struct ble_gap_event *ev, void *arg) {
    (void)arg;
    switch (ev->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (ev->connect.status == 0) {
                s_connected = true;
                s_h_ns = s_h_ds = s_h_cp = 0;
                s_pend_n = 0;
                s_waiting = false;
                ble_gap_security_initiate(ev->connect.conn_handle);
            } else {
                advertise();
            }
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            s_connected = false;
            advertise();
            break;
        case BLE_GAP_EVENT_ADV_COMPLETE:
            advertise();
            break;
        case BLE_GAP_EVENT_ENC_CHANGE:
            if (ev->enc_change.status == 0) {
                ble_gattc_exchange_mtu(ev->enc_change.conn_handle, NULL, NULL);
                ble_gattc_disc_svc_by_uuid(ev->enc_change.conn_handle, &UUID_ANCS.u, svc_cb, NULL);
            }
            break;
        case BLE_GAP_EVENT_NOTIFY_RX:
            if (ev->notify_rx.attr_handle == s_h_ns) on_notification_source(ev->notify_rx.conn_handle, ev->notify_rx.om);
            else if (ev->notify_rx.attr_handle == s_h_ds) on_data_source(ev->notify_rx.conn_handle, ev->notify_rx.om);
            break;
        case BLE_GAP_EVENT_REPEAT_PAIRING: {
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &desc) == 0) ble_store_util_delete_peer(&desc.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        default:
            break;
    }
    return 0;
}

static void advertise(void) {
    if (!s_running) return;
    struct ble_hs_adv_fields f;
    memset(&f, 0, sizeof(f));
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (uint8_t *)DEVICE_NAME;
    f.name_len = strlen(DEVICE_NAME);
    f.name_is_complete = 1;
    ble_gap_adv_set_fields(&f);

    /* AD type 0x15 = 128-bit service solicitation (17 bytes: type + UUID) */
    uint8_t rsp[18] = { 17, 0x15 };
    memcpy(&rsp[2], UUID_ANCS.value, 16);
    ble_gap_adv_rsp_set_data(rsp, sizeof(rsp));

    struct ble_gap_adv_params p;
    memset(&p, 0, sizeof(p));
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = BLE_GAP_ADV_ITVL_MS(400);   /* relaxed interval: saves battery */
    p.itvl_max = BLE_GAP_ADV_ITVL_MS(600);
    ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, gap_cb, NULL);
}

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_addr_type);
    advertise();
}

static void host_task(void *param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void togepi_ancs_start(void) {
    if (s_running) return;
    if (!s_notes) s_notes = xQueueCreate(4, sizeof(ancs_note_t));
    if (nimble_port_init() != ESP_OK) { ESP_LOGW(TAG, "NimBLE init failed"); return; }
    s_running = true;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(DEVICE_NAME);
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
}

void togepi_ancs_stop(void) {
    if (!s_running) return;
    s_running = false;
    s_connected = false;
    if (nimble_port_stop() == 0) nimble_port_deinit();
}

bool togepi_ancs_connected(void) { return s_connected; }

bool togepi_ancs_take(ancs_note_t *out) {
    return s_notes && xQueueReceive(s_notes, out, 0) == pdTRUE;
}
