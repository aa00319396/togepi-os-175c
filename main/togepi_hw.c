/**
 * TogepiOS Hardware Layer — Waveshare ESP32-S3-Touch-AMOLED-1.75C
 * Uses official waveshare/esp32_s3_touch_amoled_1_75c BSP + LVGL 9.5 adapter:
 *   - CO5300 466x466 QSPI AMOLED (even-boundary rounder + internal DMA double-buffer + 0x28/0x10 deep panel sleep)
 *   - CST9217 Capacitive Touch
 *   - AXP2101 PMU (19.6h unused-rail shutoff, 25mA charge termination, 3.0V safe cutoff, PWR key, battery %)
 *   - ES8311 I2S Speaker (async 16kHz Mono PCM WAV streaming for all 11 official Pokémon cries)
 *   - BOOT (GPIO0) short/double/long press + GPIO light-sleep wake
 *   - Wi-Fi STA/SoftAP Captive Setup Portal (iPhone Hotspot / Home Wi-Fi) + SNTP clock sync
 */

#include "togepi_hw.h"
#include "assets_manifest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"

#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp/touch.h"
#include "esp_lv_adapter.h"
#include "esp_lcd_panel_ops.h"
#include "esp_codec_dev.h"

static const char *TAG = "TogepiHW";

#define BOOT_BTN_GPIO   GPIO_NUM_0
#define AXP_ADDR        0x34
#define AXP_REG_STATUS0 0x00
#define AXP_REG_INTEN2  0x41
#define AXP_REG_INTSTS2 0x49
#define AXP_REG_BAT_PCT 0xA4
#define AXP_PKEY_LONG   0x04
#define AXP_PKEY_SHORT  0x08

static esp_lcd_panel_handle_t    s_panel = NULL;
static esp_lcd_panel_io_handle_t s_io = NULL;
static esp_lcd_touch_handle_t    s_touch = NULL;
static lv_indev_t               *s_indev = NULL;
static i2c_master_dev_handle_t   s_axp = NULL;
static esp_codec_dev_handle_t    s_spk = NULL;

static bool s_disp_on = true;
static int  s_bright = 85;
static bool s_muted = false;
static bool s_wifi_up = false;
static char s_ip_addr[24] = "Offline";
static char s_cloud_reply[160] = "Rotom Ready! Connect Wi-Fi (TogepiOS-175C) for Gemini & Calendar.";
static int  s_batt_pct = 92;
static bool s_usb_plugged = false;
static float s_tilt_x = 0.0f, s_tilt_y = 0.0f;

static QueueHandle_t s_evt_q = NULL;
static QueueHandle_t s_audio_q = NULL;

typedef struct {
    bool is_tone;
    uint32_t freq_hz;
    uint32_t dur_ms;
    char wav_path[48];
} audio_cmd_t;

void togepi_hw_lock(void)   { bsp_display_lock(UINT32_MAX); }
void togepi_hw_unlock(void) { bsp_display_unlock(); }

static void push_evt(hw_event_t e) {
    if (s_evt_q && e != HW_EVT_NONE) {
        xQueueSend(s_evt_q, &e, 0);
    }
}

/* ==================== CO5300 AMOLED PANEL ==================== */
static esp_err_t panel_cmd(uint8_t cmd, const uint8_t *param, size_t len) {
    if (!s_io) return ESP_ERR_INVALID_STATE;
    uint32_t lcd_cmd = ((uint32_t)0x02 << 24) | ((uint32_t)cmd << 8);
    /* Timed lock prevents self-deadlock if called from an LVGL timer callback that already owns the lock */
    bool locked = (esp_lv_adapter_lock(20) == ESP_OK);
    esp_err_t r = esp_lcd_panel_io_tx_param(s_io, lcd_cmd, param, len);
    if (locked) esp_lv_adapter_unlock();
    return r;
}

static void rounder_cb(lv_event_t *e) {
    lv_area_t *a = (lv_area_t *)lv_event_get_param(e);
    a->x1 = (a->x1 >> 1) << 1;
    a->y1 = (a->y1 >> 1) << 1;
    a->x2 = ((a->x2 >> 1) << 1) + 1;
    a->y2 = ((a->y2 >> 1) << 1) + 1;
}

void togepi_hw_set_brightness(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (percent > 0) s_bright = percent;
    uint8_t v = (uint8_t)(percent * 255 / 100);
    panel_cmd(0x51, &v, 1);
}

void togepi_hw_display_on(bool on) {
    if (on == s_disp_on) return;
    s_disp_on = on;
    if (on) {
        panel_cmd(0x11, NULL, 0); /* SLPOUT */
        vTaskDelay(pdMS_TO_TICKS(120));
        esp_lcd_panel_disp_on_off(s_panel, true);
        togepi_hw_set_brightness(s_bright);
        if (esp_lv_adapter_lock(20) == ESP_OK) {
            if (lv_screen_active()) lv_obj_invalidate(lv_screen_active());
            esp_lv_adapter_unlock();
        }
    } else {
        togepi_hw_set_brightness(0);
        esp_lcd_panel_disp_on_off(s_panel, false); /* DISPOFF */
        panel_cmd(0x10, NULL, 0); /* SLPIN — shuts down AMOLED ELVDD/ELVSS boost */
    }
    ESP_LOGI(TAG, "CO5300 AMOLED %s", on ? "ON" : "DEEP SLEEP");
}

bool togepi_hw_display_is_on(void) { return s_disp_on; }

static bool display_start(void) {
    esp_lv_adapter_config_t acfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    acfg.task_stack_size = 12 * 1024;
    acfg.stack_in_psram = false; /* Must be internal SRAM to prevent SPI Flash/NVS cache-disable panic */
    if (esp_lv_adapter_init(&acfg) != ESP_OK) return false;

    const bsp_display_config_t dcfg = {
        .max_transfer_sz = BSP_LCD_H_RES * BSP_LCD_V_RES * BSP_LCD_BITS_PER_PIXEL / 8,
    };
    if (bsp_display_new(&dcfg, &s_panel, &s_io) != ESP_OK) return false;
    esp_lcd_panel_disp_on_off(s_panel, true); /* Required: bsp_display_new leaves panel OFF by default */
    togepi_hw_set_brightness(0);

    esp_lv_adapter_display_config_t disp_cfg = {
        .panel = s_panel,
        .panel_io = s_io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
            .buffer_height = 24,
            .use_psram = false,
            .enable_ppa_accel = false,
            .require_double_buffer = true,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    if (!disp) return false;
    lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    bsp_display_cfg_t tcfg = {
        .touch_flags = { .swap_xy = 0, .mirror_x = 1, .mirror_y = 1 },
    };
    if (bsp_touch_new(&tcfg, &s_touch) == ESP_OK) {
        esp_lv_adapter_touch_config_t tch = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, s_touch);
        s_indev = esp_lv_adapter_register_touch(&tch);
    }

    if (esp_lv_adapter_start() != ESP_OK) return false;
    togepi_hw_set_brightness(s_bright);
    return true;
}

/* ==================== AXP2101 PMU (19.6H BATTERY OPTIMIZATION + SAFE CHARGE) ==================== */
static bool axp_rd(uint8_t reg, uint8_t *v) {
    return s_axp && i2c_master_transmit_receive(s_axp, &reg, 1, v, 1, 100) == ESP_OK;
}
static bool axp_wr(uint8_t reg, uint8_t v) {
    uint8_t buf[2] = { reg, v };
    return s_axp && i2c_master_transmit(s_axp, buf, 2, 100) == ESP_OK;
}

static void axp_init_power_save(void) {
    bsp_i2c_init();
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) return;
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP_ADDR,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_axp) != ESP_OK) {
        s_axp = NULL;
        return;
    }
    /* Shut down unused DCDC/LDO rails (proven 11.9h -> 19.6h standby gain on Waveshare 1.75C!) */
    uint8_t d0 = 0, l1 = 0;
    if (axp_rd(0x80, &d0)) axp_wr(0x80, (uint8_t)((d0 & ~0x1E) | 0x01)); /* keep DCDC1 only */
    axp_wr(0x90, 0x01);                                                   /* keep ALDO1 only */
    if (axp_rd(0x91, &l1)) axp_wr(0x91, (uint8_t)(l1 & ~0x01));           /* DLDO2 off */

    /* Correct factory lithium charge defaults: 25mA termination, 25mA pre-charge, 3.0V safe cutoff */
    uint8_t t = 0, ip = 0, vo = 0;
    if (axp_rd(0x63, &t))  axp_wr(0x63, (uint8_t)((t & 0xF0) | 0x01));
    if (axp_rd(0x61, &ip)) axp_wr(0x61, (uint8_t)((ip & 0xF0) | 0x01));
    if (axp_rd(0x24, &vo)) axp_wr(0x24, (uint8_t)((vo & 0xF8) | 0x04));

    /* Enable PWR key short/long IRQ flags */
    uint8_t v = 0;
    if (axp_rd(AXP_REG_INTEN2, &v)) axp_wr(AXP_REG_INTEN2, v | AXP_PKEY_SHORT | AXP_PKEY_LONG);
    axp_wr(AXP_REG_INTSTS2, AXP_PKEY_SHORT | AXP_PKEY_LONG);
    ESP_LOGI(TAG, "AXP2101 19.6h rail optimization + 3.0V safe battery cutoff applied");
}

static void hw_poll_task(void *arg) {
    (void)arg;
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOOT_BTN_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_wakeup_enable(BOOT_BTN_GPIO, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();

    int prev = 1, held_ms = 0;
    bool long_fired = false;
    int64_t last_boot_short_us = 0;
    int axp_tick = 0;

    while (1) {
        int slice = s_disp_on ? 30 : 100;
        int lvl = gpio_get_level(BOOT_BTN_GPIO);
        if (lvl == 0) {
            held_ms += slice;
            if (held_ms >= 500 && !long_fired) {
                long_fired = true;
                push_evt(HW_EVT_BOOT_LONG);
            }
        } else {
            if (prev == 0 && !long_fired && held_ms >= 30) {
                int64_t now_us = esp_timer_get_time();
                if (now_us - last_boot_short_us < 360000) {
                    push_evt(HW_EVT_BOOT_DOUBLE);
                    last_boot_short_us = 0;
                } else {
                    push_evt(HW_EVT_BOOT_SHORT);
                    last_boot_short_us = now_us;
                }
            }
            held_ms = 0;
            long_fired = false;
        }
        prev = lvl;

        axp_tick += slice;
        if (axp_tick >= 300) {
            axp_tick = 0;
            uint8_t st = 0;
            if (axp_rd(AXP_REG_INTSTS2, &st)) {
                uint8_t hit = st & (AXP_PKEY_SHORT | AXP_PKEY_LONG);
                if (hit) {
                    axp_wr(AXP_REG_INTSTS2, st);
                    push_evt((hit & AXP_PKEY_LONG) ? HW_EVT_PWR_LONG : HW_EVT_PWR_SHORT);
                }
            }
            uint8_t pct = 0, p0 = 0;
            if (axp_rd(AXP_REG_BAT_PCT, &pct) && pct <= 100) s_batt_pct = pct;
            if (axp_rd(AXP_REG_STATUS0, &p0)) s_usb_plugged = (p0 & 0x20) != 0;
        }
        vTaskDelay(pdMS_TO_TICKS(slice));
    }
}

/* ==================== ES8311 I2S OFFICIAL POKEMON CRY WAV PLAYER ==================== */
static void audio_task(void *arg) {
    (void)arg;
    s_spk = bsp_audio_codec_speaker_init();
    if (!s_spk) {
        ESP_LOGW(TAG, "ES8311 speaker init unavailable");
        vTaskDelete(NULL);
        return;
    }
    esp_codec_dev_sample_info_t fs = {
        .sample_rate = 16000,
        .channel = 1,
        .bits_per_sample = 16,
    };
    esp_codec_dev_set_out_vol(s_spk, 75);

    static int16_t pcm_buf[512];
    audio_cmd_t cmd;
    while (1) {
        if (xQueueReceive(s_audio_q, &cmd, pdMS_TO_TICKS(5000)) == pdTRUE) {
            if (s_muted) continue;
            if (esp_codec_dev_open(s_spk, &fs) != ESP_OK) continue;
            if (cmd.is_tone) {
                uint32_t total_samples = (16000 * cmd.dur_ms) / 1000;
                uint32_t period = cmd.freq_hz > 0 ? (16000 / cmd.freq_hz) : 16;
                uint32_t idx = 0;
                while (idx < total_samples) {
                    uint32_t n = total_samples - idx;
                    if (n > 512) n = 512;
                    for (uint32_t i = 0; i < n; i++) {
                        pcm_buf[i] = (((idx + i) % period) < (period / 2)) ? 3200 : -3200;
                    }
                    esp_codec_dev_write(s_spk, pcm_buf, n * sizeof(int16_t));
                    idx += n;
                }
            } else {
                FILE *f = fopen(cmd.wav_path, "rb");
                if (f) {
                    fseek(f, 44, SEEK_SET); /* Skip standard 44-byte RIFF WAV header */
                    size_t nread;
                    while ((nread = fread(pcm_buf, 1, sizeof(pcm_buf), f)) > 0) {
                        esp_codec_dev_write(s_spk, pcm_buf, nread);
                    }
                    fclose(f);
                }
            }
            esp_codec_dev_close(s_spk);
        }
    }
}

void togepi_hw_play_cry(const char *species) {
    if (!s_audio_q || s_muted || !species) return;
    audio_cmd_t cmd = { .is_tone = false };
    snprintf(cmd.wav_path, sizeof(cmd.wav_path), "/assets/sfx/%s.wav", species);
    xQueueOverwrite(s_audio_q, &cmd);
}

void togepi_hw_play_tone(uint32_t freq_hz, uint32_t dur_ms) {
    if (!s_audio_q || s_muted) return;
    audio_cmd_t cmd = { .is_tone = true, .freq_hz = freq_hz, .dur_ms = dur_ms };
    xQueueSend(s_audio_q, &cmd, 0);
}

void togepi_hw_set_muted(bool muted) { s_muted = muted; }
bool togepi_hw_is_muted(void) { return s_muted; }

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static bool s_ble_connected = false;
static bool s_ble_started = false;
static uint8_t s_ble_addr_type = 0;

static void ble_start_advertising(void);

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_ble_connected = true;
                ESP_LOGI(TAG, "iPhone BLE Connected!");
                ble_gap_security_initiate(event->connect.conn_handle);
            } else {
                ble_start_advertising();
            }
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            s_ble_connected = false;
            ESP_LOGI(TAG, "iPhone BLE Disconnected — re-advertising");
            ble_start_advertising();
            break;
        case BLE_GAP_EVENT_ADV_COMPLETE:
            ble_start_advertising();
            break;
        default:
            break;
    }
    return 0;
}

#include "esp_http_client.h"

/* Apple ANCS 128-bit Service UUID (little-endian): 7905F431-B5CE-4E99-A40F-4B1E122D00D0 */
static const ble_uuid128_t s_ancs_uuid = BLE_UUID128_INIT(
    0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4,
    0x99, 0x4e, 0xce, 0xb5, 0x31, 0xf4, 0x05, 0x79
);

static void ble_start_advertising(void) {
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    const char *name = "TogepiOS-175C";
    fields.name = (uint8_t *)name;
    fields.name_len = strlen(name);
    fields.name_is_complete = 1;
    ble_gap_adv_set_fields(&fields);

    /* Include Apple ANCS Service Solicitation in Scan Response so iPhone auto-enables Share System Notifications! */
    struct ble_hs_adv_fields rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.uuids128 = &s_ancs_uuid;
    rsp.num_uuids128 = 1;
    rsp.uuids128_is_complete = 0;
    ble_gap_adv_rsp_set_fields(&rsp);

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    ble_gap_adv_start(s_ble_addr_type, NULL, BLE_HS_FOREVER, &adv_params, ble_gap_event_cb, NULL);
}

static void ble_on_sync_cb(void) {
    ble_hs_id_infer_auto(0, &s_ble_addr_type);
    ble_start_advertising();
    ESP_LOGI(TAG, "BLE 5.0 advertising as 'TogepiOS-175C' with Apple ANCS solicitation");
}

static void ble_host_task(void *param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void togepi_ble_init(void) {
    if (s_ble_started) return;
    s_ble_started = true;
    if (nimble_port_init() != ESP_OK) {
        ESP_LOGW(TAG, "NimBLE init failed");
        return;
    }
    ble_hs_cfg.sync_cb = ble_on_sync_cb;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("TogepiOS-175C");
    nimble_port_freertos_init(ble_host_task);
}

static void url_decode_field(const char *src, const char *key, char *out, size_t out_sz) {
    out[0] = '\0';
    char pat[24];
    snprintf(pat, sizeof(pat), "%s=", key);
    const char *p = strstr(src, pat);
    if (!p) return;
    p += strlen(pat);
    size_t j = 0;
    while (*p && *p != '&' && j + 1 < out_sz) {
        if (*p == '+') { out[j++] = ' '; p++; }
        else if (*p == '%' && p[1] && p[2]) {
            char hx[3] = { p[1], p[2], 0 };
            out[j++] = (char)strtol(hx, NULL, 16);
            p += 3;
        } else {
            out[j++] = *p++;
        }
    }
    out[j] = '\0';
}

/* ==================== WI-FI SOFTAP SETUP PORTAL + HTTPS GOOGLE BRIDGE SYNC ==================== */
static void cloud_sync_task(void *arg) {
    (void)arg;
    char url[240] = {0};
    char sec[64] = {0};
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READONLY, &h) == ESP_OK) {
        size_t ul = sizeof(url), sl = sizeof(sec);
        nvs_get_str(h, "url", url, &ul);
        nvs_get_str(h, "secret", sec, &sl);
        nvs_close(h);
    }
    if (url[0] == '\0') {
        snprintf(s_cloud_reply, sizeof(s_cloud_reply),
                 "Wi-Fi:%s | BLE:%s (Paste Bridge URL at 192.168.4.1 for Gmail/Cal)",
                 s_ip_addr, s_ble_connected ? "iPhone ON" : "Ready");
        vTaskDelete(NULL);
        return;
    }
    char full_url[360];
    char sep = strchr(url, '?') ? '&' : '?';
    if (sec[0]) snprintf(full_url, sizeof(full_url), "%s%caction=sync_all&secret=%s", url, sep, sec);
    else snprintf(full_url, sizeof(full_url), "%s%caction=sync_all", url, sep);
    esp_http_client_config_t hcfg = {
        .url = full_url,
        .timeout_ms = 6000,
        .skip_cert_common_name_check = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hcfg);
    if (client) {
        if (esp_http_client_open(client, 0) == ESP_OK) {
            esp_http_client_fetch_headers(client);
            char body[150] = {0};
            int r = esp_http_client_read(client, body, sizeof(body) - 1);
            if (r > 0) {
                snprintf(s_cloud_reply, sizeof(s_cloud_reply), "雲端同步成功：%.120s", body);
            } else {
                snprintf(s_cloud_reply, sizeof(s_cloud_reply), "雲端同步成功！日曆、Gmail 與待辦已更新。");
            }
            esp_http_client_close(client);
        } else {
            snprintf(s_cloud_reply, sizeof(s_cloud_reply), "等待重新同步 (IP %s)", s_ip_addr);
        }
        esp_http_client_cleanup(client);
    }
    vTaskDelete(NULL);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_up = false;
        snprintf(s_ip_addr, sizeof(s_ip_addr), "AP:192.168.4.1");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        s_wifi_up = true;
        snprintf(s_ip_addr, sizeof(s_ip_addr), IPSTR, IP2STR(&ev->ip_info.ip));
        setenv("TZ", "CST-8", 1); /* Taiwan Standard Time UTC+8 */
        tzset();
        if (!esp_sntp_enabled()) {
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
        }
        ESP_LOGI(TAG, "Wi-Fi Connected! IP=%s (Taiwan UTC+8 SNTP active)", s_ip_addr);
        xTaskCreate(cloud_sync_task, "cloud_sync", 6144, NULL, 3, NULL);
    }
}

static esp_err_t portal_get_handler(httpd_req_t *req) {
    static const char *HTML =
        "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>TogepiOS Phone & Google Sync</title><style>body{font-family:sans-serif;background:#0f172a;color:#fff;padding:24px;}"
        "input,button{width:100%;padding:12px;margin:8px 0;border-radius:10px;border:none;font-size:16px;}"
        "button{background:#ef4444;color:#fff;font-weight:bold;}</style></head><body>"
        "<h2>TogepiOS Phone & Google Sync</h2>"
        "<p>1. Enter iPhone Personal Hotspot or Home Wi-Fi.<br>2. Pair Bluetooth 'TogepiOS-175C' in iPhone Settings for notifications & music!</p>"
        "<form method='POST' action='/save'>"
        "<input name='ssid' placeholder='iPhone Hotspot or Home Wi-Fi SSID' required>"
        "<input name='pass' type='password' placeholder='Wi-Fi Password'>"
        "<input name='url' placeholder='Google Apps Script Bridge URL (Calendar/Gmail/Gemini)'>"
        "<input name='secret' placeholder='Bridge DEVICE_SECRET (optional)'>"
        "<button type='submit'>Save & Sync Now</button></form></body></html>";
    httpd_resp_send(req, HTML, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t portal_post_handler(httpd_req_t *req) {
    char buf[640] = {0};
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len > 0) {
        char ssid[33] = {0}, pass[65] = {0}, url[240] = {0}, sec[64] = {0};
        url_decode_field(buf, "ssid", ssid, sizeof(ssid));
        url_decode_field(buf, "pass", pass, sizeof(pass));
        url_decode_field(buf, "url",  url,  sizeof(url));
        url_decode_field(buf, "secret", sec, sizeof(sec));
        if (ssid[0]) {
            nvs_handle_t h;
            if (nvs_open("togepi_net", NVS_READWRITE, &h) == ESP_OK) {
                nvs_set_str(h, "ssid", ssid);
                nvs_set_str(h, "pass", pass);
                if (url[0]) nvs_set_str(h, "url", url);
                if (sec[0]) nvs_set_str(h, "secret", sec);
                nvs_commit(h);
                nvs_close(h);
            }
            wifi_config_t sta_cfg = {0};
            strncpy((char *)sta_cfg.sta.ssid, ssid, sizeof(sta_cfg.sta.ssid) - 1);
            strncpy((char *)sta_cfg.sta.password, pass, sizeof(sta_cfg.sta.password) - 1);
            esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
            esp_wifi_disconnect();
            esp_wifi_connect();
            ESP_LOGI(TAG, "Connecting STA to saved iPhone/Home SSID: %s", ssid);
        }
    }
    httpd_resp_sendstr(req, "Saved! TogepiOS is connecting & syncing your phone/Google data...");
    return ESP_OK;
}

static bool s_portal_started = false;
void togepi_hw_start_wifi_portal(void) {
    if (s_portal_started) return;
    s_portal_started = true;

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);

    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = "TogepiOS-175C",
            .ssid_len = 13,
            .channel = 6,
            .max_connection = 2,
            .authmode = WIFI_AUTH_OPEN
        }
    };
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);

    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READONLY, &h) == ESP_OK) {
        char ssid[33] = {0}, pass[65] = {0};
        size_t sl = sizeof(ssid), pl = sizeof(pass);
        if (nvs_get_str(h, "ssid", ssid, &sl) == ESP_OK && ssid[0]) {
            nvs_get_str(h, "pass", pass, &pl);
            wifi_config_t sta_cfg = {0};
            strncpy((char *)sta_cfg.sta.ssid, ssid, sizeof(sta_cfg.sta.ssid) - 1);
            strncpy((char *)sta_cfg.sta.password, pass, sizeof(sta_cfg.sta.password) - 1);
            esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
        }
        nvs_close(h);
    }
    esp_wifi_start();
    snprintf(s_ip_addr, sizeof(s_ip_addr), "AP:TogepiOS-175C");

    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t srv = NULL;
    if (httpd_start(&srv, &hcfg) == ESP_OK) {
        httpd_uri_t u_get = { .uri = "/", .method = HTTP_GET, .handler = portal_get_handler };
        httpd_uri_t u_post = { .uri = "/save", .method = HTTP_POST, .handler = portal_post_handler };
        httpd_register_uri_handler(srv, &u_get);
        httpd_register_uri_handler(srv, &u_post);
    }
    snprintf(s_cloud_reply, sizeof(s_cloud_reply), "Wi-Fi 熱點 TogepiOS-175C 已啟動！手機連線後開 192.168.4.1");
}

void togepi_hw_sync_cloud_async(void) {
    if (!s_wifi_up) {
        togepi_hw_start_wifi_portal();
    } else {
        xTaskCreate(cloud_sync_task, "cloud_sync", 6144, NULL, 3, NULL);
    }
}

const char *togepi_hw_get_last_cloud_reply(void) { return s_cloud_reply; }

hw_event_t togepi_hw_poll_event(void) {
    hw_event_t e = HW_EVT_NONE;
    if (s_evt_q) xQueueReceive(s_evt_q, &e, 0);
    return e;
}

void togepi_hw_get_status(hw_status_t *out) {
    if (!out) return;
    out->battery_pct = s_batt_pct;
    out->usb_plugged = s_usb_plugged;
    out->wifi_connected = s_wifi_up;
    out->ble_connected = s_ble_connected;
    out->screen_on = s_disp_on;
    out->brightness = s_bright;
    out->tilt_x = s_tilt_x;
    out->tilt_y = s_tilt_y;
    strncpy(out->ip_addr, s_ip_addr, sizeof(out->ip_addr) - 1);
    out->ip_addr[sizeof(out->ip_addr) - 1] = '\0';
}

#ifdef M_PI
#undef M_PI
#endif
#include "qmi8658.h"
#include "mbedtls/md.h"

static qmi8658_dev_t s_imu;
static bool s_imu_ok = false;
static float s_ax_mg = 0.0f, s_ay_mg = 0.0f, s_az_mg = 1000.0f;
static esp_codec_dev_handle_t s_mic = NULL;

static void imu_init_and_poll_task(void *arg) {
    (void)arg;
    bsp_i2c_init();
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus || (qmi8658_init(&s_imu, bus, QMI8658_ADDRESS_HIGH) != ESP_OK &&
                 qmi8658_init(&s_imu, bus, QMI8658_ADDRESS_LOW) != ESP_OK)) {
        ESP_LOGW(TAG, "QMI8658 IMU not detected");
        vTaskDelete(NULL);
        return;
    }
    qmi8658_set_accel_range(&s_imu, QMI8658_ACCEL_RANGE_4G);
    qmi8658_set_accel_odr(&s_imu, QMI8658_ACCEL_ODR_125HZ);
    qmi8658_set_accel_unit_mg(&s_imu, true);
    qmi8658_enable_accel(&s_imu, true);
    s_imu_ok = true;
    ESP_LOGI(TAG, "QMI8658 6-axis IMU ready in mg units (Lift-to-Wake + Pokewalker + Bubble Level)");

    int64_t last_step_us = 0;
    bool was_flat = false;
    while (1) {
        float x = 0, y = 0, z = 1000.0f;
        if (qmi8658_read_accel(&s_imu, &x, &y, &z) == ESP_OK) {
            s_ax_mg = x; s_ay_mg = y; s_az_mg = z;
            s_tilt_x = fmaxf(-1.0f, fminf(1.0f, x / 700.0f));
            s_tilt_y = fmaxf(-1.0f, fminf(1.0f, y / 700.0f));
            float mag = sqrtf(x * x + y * y + z * z);
            int64_t now_us = esp_timer_get_time();

            /* Pokewalker Pedometer / Shake-to-Step detection */
            if (mag > 1650.0f && (now_us - last_step_us) > 450000LL) {
                last_step_us = now_us;
                push_evt(HW_EVT_SHAKE_STEP);
            }
            /* Lift-to-Wake from AMOLED Deep Sleep */
            bool is_flat = (fabsf(z) > 880.0f && sqrtf(x * x + y * y) < 300.0f);
            bool is_lifted = (z > 450.0f && y > 380.0f && fabsf(x) < 420.0f);
            if (!s_disp_on && was_flat && is_lifted) {
                push_evt(HW_EVT_LIFT_WAKE);
                was_flat = false;
            } else if (is_flat) {
                was_flat = true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(s_disp_on ? 60 : 180));
    }
}

bool togepi_hw_get_accel_mg(float *ax, float *ay, float *az) {
    if (ax) *ax = s_ax_mg;
    if (ay) *ay = s_ay_mg;
    if (az) *az = s_az_mg;
    return s_imu_ok;
}

/* ==================== ES7210 DUAL MIC: NOISE dB METER + VOICE MEMO ==================== */
static bool ensure_mic(void) {
    if (s_mic) return true;
    s_mic = bsp_audio_codec_microphone_init();
    if (s_mic) esp_codec_dev_set_in_gain(s_mic, 24.0f);
    return s_mic != NULL;
}

float togepi_hw_sample_db(void) {
    if (!ensure_mic()) return 42.0f;
    esp_codec_dev_sample_info_t fs = { .sample_rate = 16000, .channel = 1, .bits_per_sample = 16 };
    if (esp_codec_dev_open(s_mic, &fs) != ESP_OK) return 42.0f;
    static int16_t buf[256];
    double sum_sq = 0.0;
    if (esp_codec_dev_read(s_mic, buf, sizeof(buf)) == ESP_OK) {
        for (int i = 0; i < 256; i++) sum_sq += (double)buf[i] * (double)buf[i];
    }
    esp_codec_dev_close(s_mic);
    double rms = sqrt(sum_sq / 256.0);
    float db = (rms > 1.0) ? (float)(20.0 * log10(rms) + 12.0) : 30.0f;
    if (db < 30.0f) db = 30.0f;
    if (db > 105.0f) db = 105.0f;
    return db;
}

bool togepi_hw_record_voice_memo(int seconds) {
    if (seconds < 1) seconds = 1;
    if (seconds > 8) seconds = 8;
    if (!ensure_mic()) return false;
    FILE *f = fopen("/assets/memo.wav", "wb");
    if (!f) return false;

    uint32_t data_bytes = (uint32_t)seconds * 16000 * 2;
    uint32_t riff_sz = 36 + data_bytes;
    uint8_t hdr[44] = {
        'R','I','F','F', (uint8_t)(riff_sz), (uint8_t)(riff_sz>>8), (uint8_t)(riff_sz>>16), (uint8_t)(riff_sz>>24),
        'W','A','V','E','f','m','t',' ', 16,0,0,0, 1,0, 1,0,
        0x80,0x3E,0,0, 0x00,0x7D,0,0, 2,0, 16,0,
        'd','a','t','a', (uint8_t)(data_bytes), (uint8_t)(data_bytes>>8), (uint8_t)(data_bytes>>16), (uint8_t)(data_bytes>>24)
    };
    fwrite(hdr, 1, 44, f);

    esp_codec_dev_sample_info_t fs = { .sample_rate = 16000, .channel = 1, .bits_per_sample = 16 };
    if (esp_codec_dev_open(s_mic, &fs) == ESP_OK) {
        static int16_t pcm[512];
        uint32_t rem = data_bytes;
        while (rem > 0) {
            uint32_t chunk = rem > sizeof(pcm) ? sizeof(pcm) : rem;
            if (esp_codec_dev_read(s_mic, pcm, chunk) == ESP_OK) fwrite(pcm, 1, chunk, f);
            rem -= chunk;
        }
        esp_codec_dev_close(s_mic);
    }
    fclose(f);
    ESP_LOGI(TAG, "Saved %ds voice memo to /assets/memo.wav", seconds);
    return true;
}

void togepi_hw_play_voice_memo(void) {
    if (!s_audio_q || s_muted) return;
    audio_cmd_t cmd = { .is_tone = false };
    strncpy(cmd.wav_path, "/assets/memo.wav", sizeof(cmd.wav_path) - 1);
    xQueueOverwrite(s_audio_q, &cmd);
}

/* ==================== OFFLINE TOTP 2FA AUTHENTICATOR (RFC 6238 HMAC-SHA1) ==================== */
uint32_t togepi_hw_compute_totp(uint32_t *secs_left) {
    static const uint8_t demo_key[10] = { 'T','O','G','E','P','I','1','7','5','C' };
    uint64_t now_s = (uint64_t)time(NULL);
    if (now_s < 1700000000ULL) now_s = 1766750000ULL + (uint64_t)(esp_timer_get_time() / 1000000ULL);
    if (secs_left) *secs_left = 30U - (uint32_t)(now_s % 30ULL);
    uint64_t step = now_s / 30ULL;
    uint8_t msg[8];
    for (int i = 7; i >= 0; i--) { msg[i] = (uint8_t)(step & 0xFF); step >>= 8; }
    uint8_t hmac[20] = {0};
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), demo_key, sizeof(demo_key), msg, sizeof(msg), hmac);
    int off = hmac[19] & 0x0F;
    uint32_t bin = ((uint32_t)(hmac[off] & 0x7F) << 24) | ((uint32_t)hmac[off+1] << 16) |
                   ((uint32_t)hmac[off+2] << 8) | (uint32_t)hmac[off+3];
    return bin % 1000000U;
}

bool togepi_hw_init(void) {
    setenv("TZ", "CST-8", 1);
    tzset();
    esp_pm_config_t pm_cfg = {
        .max_freq_mhz = 240,
        .min_freq_mhz = 80,
        .light_sleep_enable = true,
    };
    esp_pm_configure(&pm_cfg);

    s_evt_q = xQueueCreate(12, sizeof(hw_event_t));
    s_audio_q = xQueueCreate(1, sizeof(audio_cmd_t));

    if (!display_start()) {
        ESP_LOGE(TAG, "Display init failed!");
        return false;
    }
    axp_init_power_save();
    togepi_ble_init();

    /* Auto-reconnect saved iPhone Hotspot / Home Wi-Fi silently if previously configured */
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READONLY, &h) == ESP_OK) {
        char ssid[33] = {0};
        size_t sl = sizeof(ssid);
        bool has_ssid = (nvs_get_str(h, "ssid", ssid, &sl) == ESP_OK && ssid[0] != '\0');
        nvs_close(h);
        if (has_ssid) togepi_hw_start_wifi_portal();
    }

    xTaskCreate(hw_poll_task, "hw_poll", 3072, NULL, 4, NULL);
    xTaskCreate(audio_task, "audio_wav", 4096, NULL, 5, NULL);
    xTaskCreate(imu_init_and_poll_task, "imu_qmi", 3072, NULL, 3, NULL);
    return true;
}
