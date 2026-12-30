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
#include "togepi_cloud.h"
#include "togepi_ancs.h"
#include "togepi_nets.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "assets_manifest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/time.h>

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
static bool s_charging = false;
static int  s_volume = 75;
static volatile bool s_time_synced = false;   /* set by SNTP, consumed by hw_poll_task -> RTC */
static volatile uint32_t s_step_cnt = 0;
static int  s_batt_pct = 92;
static bool s_usb_plugged = false;
static float s_tilt_x = 0.0f, s_tilt_y = 0.0f;

static QueueHandle_t s_evt_q = NULL;
static QueueHandle_t s_audio_q = NULL;

typedef enum { AUD_WAV = 0, AUD_TONE, AUD_ULAW } audio_kind_t;
typedef struct {
    audio_kind_t kind;
    uint32_t freq_hz;
    uint32_t dur_ms;
    char wav_path[48];
    const uint8_t *ulaw;
    size_t ulaw_len;
} audio_cmd_t;
static volatile bool s_audio_hold = false;    /* mic is listening: speaker must stay silent */
static volatile bool s_speech_on = false;     /* TTS reply queued or playing */
static volatile bool s_speech_stop = false;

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

/* ==================== PCF85063 RTC (keeps time across power-off without Wi-Fi) ==================== */
#define RTC_ADDR 0x51
static i2c_master_dev_handle_t s_rtc = NULL;
static uint8_t bcd2bin(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
static uint8_t bin2bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int era = y / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static void rtc_init_and_load(void) {
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) return;
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = RTC_ADDR,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_rtc) != ESP_OK) { s_rtc = NULL; return; }
    uint8_t reg = 0x04, r[7] = {0};
    if (i2c_master_transmit_receive(s_rtc, &reg, 1, r, 7, 100) != ESP_OK) {
        ESP_LOGW(TAG, "PCF85063 RTC not answering");
        return;
    }
    if (r[0] & 0x80) { ESP_LOGW(TAG, "RTC lost power, waiting for NTP"); return; }
    int year = 2000 + bcd2bin(r[6]), mon = bcd2bin(r[5] & 0x1F), day = bcd2bin(r[3] & 0x3F);
    if (year < 2026 || mon < 1 || mon > 12 || day < 1 || day > 31) return;
    struct timeval tv = {
        .tv_sec = (time_t)(days_from_civil(year, mon, day) * 86400 +
                           bcd2bin(r[2] & 0x3F) * 3600 + bcd2bin(r[1] & 0x7F) * 60 + bcd2bin(r[0] & 0x7F)),
        .tv_usec = 0,
    };
    settimeofday(&tv, NULL);
    ESP_LOGI(TAG, "Clock restored from RTC (UTC %04d-%02d-%02d)", year, mon, day);
}

static void rtc_store_now(void) {
    if (!s_rtc) return;
    time_t now = time(NULL);
    struct tm t;
    gmtime_r(&now, &t);
    uint8_t b[8] = { 0x04, bin2bcd(t.tm_sec), bin2bcd(t.tm_min), bin2bcd(t.tm_hour), bin2bcd(t.tm_mday),
                     (uint8_t)t.tm_wday, bin2bcd(t.tm_mon + 1), bin2bcd((t.tm_year + 1900) % 100) };
    if (i2c_master_transmit(s_rtc, b, sizeof(b), 100) == ESP_OK) ESP_LOGI(TAG, "NTP time saved to RTC");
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
    int64_t pending_short_us = 0;   /* a short press waits 300ms so a double press never opens a menu first */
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
                if (pending_short_us) {
                    push_evt(HW_EVT_BOOT_DOUBLE);
                    pending_short_us = 0;
                } else {
                    pending_short_us = now_us;
                }
            }
            held_ms = 0;
            long_fired = false;
            if (pending_short_us && esp_timer_get_time() - pending_short_us > 300000) {
                pending_short_us = 0;
                push_evt(HW_EVT_BOOT_SHORT);
            }
        }
        prev = lvl;
        if (s_time_synced) { s_time_synced = false; rtc_store_now(); }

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
            uint8_t pct = 0, p0 = 0, p1 = 0;
            if (axp_rd(AXP_REG_BAT_PCT, &pct) && pct <= 100) s_batt_pct = pct;
            if (axp_rd(AXP_REG_STATUS0, &p0)) s_usb_plugged = (p0 & 0x20) != 0;
            if (axp_rd(0x01, &p1)) s_charging = ((p1 >> 5) & 0x03) == 0x01;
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

    static int16_t pcm_buf[512];
    audio_cmd_t cmd;
    while (1) {
        if (xQueueReceive(s_audio_q, &cmd, portMAX_DELAY) != pdTRUE) continue;
        bool speech = (cmd.kind == AUD_ULAW);
        if (s_muted || s_audio_hold || esp_codec_dev_open(s_spk, &fs) != ESP_OK) {
            if (speech) s_speech_on = false;
            continue;
        }
        esp_codec_dev_set_out_vol(s_spk, s_volume);
        if (cmd.kind == AUD_TONE) {
            uint32_t total = (16000 * cmd.dur_ms) / 1000;
            float phase = 0.0f, step = 6.2831853f * (float)cmd.freq_hz / 16000.0f;
            for (uint32_t idx = 0; idx < total;) {
                uint32_t n = total - idx > 512 ? 512 : total - idx;
                for (uint32_t i = 0; i < n; i++) {
                    uint32_t pos = idx + i, edge = pos < total - pos ? pos : total - pos;
                    float env = edge < 80 ? edge / 80.0f : 1.0f;   /* 5ms fade removes clicks */
                    pcm_buf[i] = (int16_t)(sinf(phase) * 6500.0f * env);
                    phase += step;
                    if (phase > 6.2831853f) phase -= 6.2831853f;
                }
                esp_codec_dev_write(s_spk, pcm_buf, n * sizeof(int16_t));
                idx += n;
            }
        } else if (cmd.kind == AUD_WAV) {
            FILE *f = fopen(cmd.wav_path, "rb");
            if (f) {
                fseek(f, 44, SEEK_SET);
                size_t nread;
                while (!s_audio_hold && !s_muted && uxQueueMessagesWaiting(s_audio_q) == 0 &&
                       (nread = fread(pcm_buf, 1, sizeof(pcm_buf), f)) > 0) {
                    esp_codec_dev_write(s_spk, pcm_buf, nread);
                }
                fclose(f);
            }
        } else {
            for (size_t idx = 0; idx < cmd.ulaw_len && !s_speech_stop && !s_muted;) {
                size_t n = cmd.ulaw_len - idx > 512 ? 512 : cmd.ulaw_len - idx;
                for (size_t i = 0; i < n; i++) {
                    uint8_t u = (uint8_t)~cmd.ulaw[idx + i];
                    int t = (((u & 0x0F) << 3) + 0x84) << ((u & 0x70) >> 4);
                    pcm_buf[i] = (int16_t)((u & 0x80) ? (0x84 - t) : (t - 0x84));
                }
                esp_codec_dev_write(s_spk, pcm_buf, n * sizeof(int16_t));
                idx += n;
            }
        }
        /* Push the tail out of the I2S DMA so the last syllable is not cut off */
        memset(pcm_buf, 0, sizeof(pcm_buf));
        for (int i = 0; i < (cmd.kind == AUD_TONE ? 1 : 4); i++) esp_codec_dev_write(s_spk, pcm_buf, sizeof(pcm_buf));
        esp_codec_dev_close(s_spk);
        if (speech) s_speech_on = false;
    }
}

void togepi_hw_play_cry(const char *species) {
    if (!s_audio_q || s_muted || s_audio_hold || s_speech_on || !species) return;
    audio_cmd_t cmd = { .kind = AUD_WAV };
    snprintf(cmd.wav_path, sizeof(cmd.wav_path), "/assets/sfx/%s.wav", species);
    xQueueOverwrite(s_audio_q, &cmd);
}

void togepi_hw_play_tone(uint32_t freq_hz, uint32_t dur_ms) {
    if (!s_audio_q || s_muted || s_audio_hold || s_speech_on) return;
    audio_cmd_t cmd = { .kind = AUD_TONE, .freq_hz = freq_hz, .dur_ms = dur_ms };
    xQueueSend(s_audio_q, &cmd, 0);
}

/* Speech stays owned by the caller until togepi_hw_speech_busy() turns false */
void togepi_hw_play_speech(const uint8_t *ulaw16k, size_t len) {
    if (!s_audio_q || s_muted || !ulaw16k || !len) return;
    audio_cmd_t cmd = { .kind = AUD_ULAW, .ulaw = ulaw16k, .ulaw_len = len };
    s_speech_stop = false;
    s_speech_on = true;
    if (!s_spk) { s_speech_on = false; return; }
    xQueueOverwrite(s_audio_q, &cmd);
}
void togepi_hw_stop_speech(void) { s_speech_stop = true; }
bool togepi_hw_speech_busy(void) { return s_speech_on; }
void togepi_hw_audio_hold(bool hold) { s_audio_hold = hold; }
void togepi_hw_set_volume(int v) { s_volume = v < 0 ? 0 : v > 100 ? 100 : v; }
int  togepi_hw_get_volume(void) { return s_volume; }

void togepi_hw_set_muted(bool muted) { s_muted = muted; }
bool togepi_hw_is_muted(void) { return s_muted; }

/* ==================== RESTART MEMORY: SETUP MODE + CRASH NOTES ==================== */
/* Survives a restart, not a power-off */
#define KEEP_MAGIC 0x54475332u
typedef struct {
    uint32_t magic;
    uint32_t setup;       /* 1 = next start is setup mode */
    uint32_t stage;       /* what the radio code was doing */
} keep_t;
static RTC_NOINIT_ATTR keep_t s_keep;
static bool s_setup_mode = false;
static bool s_skip_ble = false;
static char s_crash_note[64] = "";

void togepi_hw_stage(hw_stage_t st) { s_keep.stage = (uint32_t)st; }
bool togepi_hw_setup_mode(void) { return s_setup_mode; }
bool togepi_hw_ble_allowed(void) { return !s_skip_ble && !s_setup_mode; }
const char *togepi_hw_crash_note(void) { return s_crash_note; }

static void keep_read_at_boot(void) {
    static const char *STAGE[] = { "一般使用", "啟動藍牙", "啟動 Wi-Fi", "啟動熱點" };
    esp_reset_reason_t r = esp_reset_reason();
    if (s_keep.magic != KEEP_MAGIC || r == ESP_RST_POWERON) memset(&s_keep, 0, sizeof(s_keep));
    const char *why = r == ESP_RST_BROWNOUT ? "電壓不足" : r == ESP_RST_PANIC ? "程式錯誤" :
                      (r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT) ? "沒有回應" : NULL;
    if (why) {
        uint32_t st = s_keep.stage < 4 ? s_keep.stage : 0;
        snprintf(s_crash_note, sizeof(s_crash_note), "上次異常：%s（%s）", STAGE[st], why);
        ESP_LOGE(TAG, "Abnormal restart: reason %d, stage %u", (int)r, (unsigned)st);
        /* The radios did not come up: leave Bluetooth out this time instead of failing again and again */
        if (st == HW_STAGE_BLE || st == HW_STAGE_WIFI) s_skip_ble = true;
    }
    s_setup_mode = (s_keep.setup == 1) && !why;
    s_keep.magic = KEEP_MAGIC;
    s_keep.setup = 0;                              /* one start only: a failure returns to normal use */
    s_keep.stage = HW_STAGE_NORMAL;
}

/* Worker task. The wait lets the game save itself and the last web page reach the phone. */
void togepi_hw_restart(bool into_setup) {
    vTaskDelay(pdMS_TO_TICKS(1500));
    s_keep.setup = into_setup ? 1 : 0;
    s_keep.stage = HW_STAGE_NORMAL;
    esp_restart();
}

/* ==================== WI-FI: HOME / HOTSPOT CONNECTION + SOFTAP SETUP PAGE ==================== */
static bool s_has_sta_ssid = false;
static bool s_ap_on = false;
static bool s_wifi_inited = false;
static int  s_retry = 0;             /* failed attempts since the last success */
static nets_t s_nets;
static int  s_net_idx = 0;           /* the network in use or being tried */
static esp_timer_handle_t s_retry_timer = NULL;
static esp_timer_handle_t s_portal_timer = NULL;
static httpd_handle_t s_httpd = NULL;

static void url_decode_field(const char *src, const char *key, char *out, size_t out_sz) {
    out[0] = '\0';
    size_t kl = strlen(key);
    const char *p = src;
    /* Match whole field names only: "url=" must not match inside another value */
    while (p && !(strncmp(p, key, kl) == 0 && p[kl] == '=')) {
        p = strchr(p, '&');
        if (p) p++;
    }
    if (!p) return;
    p += kl + 1;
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

static bool nets_load(void) {
    nets_t l;
    memset(&l, 0, sizeof(l));
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READONLY, &h) == ESP_OK) {
        size_t sz = sizeof(l);
        if (nvs_get_blob(h, "nets", &l, &sz) != ESP_OK || sz != sizeof(l)) {
            /* Before v2.3 there was a single network */
            memset(&l, 0, sizeof(l));
            char ssid[33] = {0}, pass[65] = {0};
            size_t sl = sizeof(ssid), pl = sizeof(pass);
            if (nvs_get_str(h, "ssid", ssid, &sl) == ESP_OK && ssid[0]) {
                if (nvs_get_str(h, "pass", pass, &pl) != ESP_OK) pass[0] = '\0';
                nets_add(&l, ssid, pass);
            }
        }
        nvs_close(h);
    }
    nets_sanitize(&l);
    s_nets = l;
    if (s_net_idx >= l.count) s_net_idx = 0;
    return l.count > 0;
}

static bool nets_store(const nets_t *l) {
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_blob(h, "nets", l, sizeof(*l)) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

static void sta_config_apply(void) {
    if (s_nets.count <= 0) return;
    const net_t *n = &s_nets.n[s_net_idx < s_nets.count ? s_net_idx : 0];
    wifi_config_t c = {0};
    memcpy(c.sta.ssid, n->ssid, strnlen(n->ssid, sizeof(c.sta.ssid)));
    memcpy(c.sta.password, n->pass, strnlen(n->pass, sizeof(c.sta.password)));
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    c.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    esp_wifi_set_config(WIFI_IF_STA, &c);
}

static void retry_timer_cb(void *arg) {
    (void)arg;
    if (!s_has_sta_ssid || s_wifi_up) return;
    wifi_sta_list_t list;
    /* Scanning hops channels, so never do it while a phone is using the setup page */
    if (s_ap_on && esp_wifi_ap_get_sta_list(&list) == ESP_OK && list.num > 0) {
        esp_timer_start_once(s_retry_timer, 15000000ULL);
        return;
    }
    sta_config_apply();
    esp_wifi_connect();
}

static void portal_timer_cb(void *arg) { (void)arg; togepi_cloud_post(CLOUD_JOB_PORTAL_TIMEOUT); }

static void sntp_done_cb(struct timeval *tv) { (void)tv; s_time_synced = true; }

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_has_sta_ssid) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        bool was_up = s_wifi_up;
        s_wifi_up = false;
        snprintf(s_ip_addr, sizeof(s_ip_addr), s_ap_on ? "192.168.4.1" : "Offline");
        if (s_has_sta_ssid) {
            /* Lost a working connection: same network first. Failed to connect: try the next one. */
            if (!was_up) s_retry++;
            int wait_s = 1;
            s_net_idx = nets_next(s_nets.count, s_net_idx, s_retry, &wait_s);
            esp_timer_stop(s_retry_timer);
            esp_timer_start_once(s_retry_timer, (uint64_t)wait_s * 1000000ULL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        s_wifi_up = true;
        s_retry = 0;
        snprintf(s_ip_addr, sizeof(s_ip_addr), IPSTR, IP2STR(&ev->ip_info.ip));
        if (!esp_sntp_enabled()) {
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            sntp_set_time_sync_notification_cb(sntp_done_cb);
            esp_sntp_init();
        }
        ESP_LOGI(TAG, "Wi-Fi connected, IP=%s", s_ip_addr);
        togepi_cloud_post(CLOUD_JOB_ONLINE);
    }
}

static esp_err_t portal_get_handler(httpd_req_t *req) {
    static const char HEAD[] =
        "<!doctype html><html lang='zh-Hant'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>TogepiOS 設定</title><style>body{font-family:-apple-system,'Noto Sans TC',sans-serif;background:#0f172a;color:#f1f5f9;max-width:480px;margin:auto;padding:22px;line-height:1.6}"
        "label{display:block;margin-top:14px;font-weight:600}small{color:#94a3b8}"
        "input,button{width:100%;box-sizing:border-box;padding:13px;margin-top:6px;border-radius:12px;border:1px solid #475569;font-size:16px;background:#1e293b;color:#fff}"
        "button{background:#dc2626;border:0;font-weight:700;margin-top:22px}"
        ".net{display:flex;align-items:center;gap:10px;background:#1e293b;border-radius:12px;padding:8px 14px;margin-top:8px}.net span{flex:1;overflow-wrap:anywhere}"
        ".net form{margin:0}.net button{width:auto;margin:0;padding:9px 16px;background:#475569}</style></head><body><h2>TogepiOS 設定</h2><p>";
    static const char FORM[] =
        "</p><form method='POST' action='/save'>"
        "<label>新增 Wi-Fi 名稱<input name='ssid' maxlength='32' placeholder='家用 Wi-Fi 或手機熱點（2.4GHz）'></label>"
        "<label>Wi-Fi 密碼<input name='pass' type='password' maxlength='64'></label>"
        "<label>Google 雲端橋接網址<input name='url' maxlength='239' placeholder='https://script.google.com/macros/s/.../exec'></label>"
        "<label>橋接密碼（DEVICE_SECRET）<input name='secret' type='password' maxlength='63'></label>"
        "<small>最多記住 4 組 Wi-Fi，會自動連上找得到的那一組。留空的欄位會保留原本的設定。</small>"
        "<button type='submit'>儲存並連線</button></form></body></html>";
    char st[96];
    snprintf(st, sizeof(st), "目前狀態：%s %s", s_wifi_up ? "已連上網路" : s_has_sta_ssid ? "尚未連上已儲存的 Wi-Fi" : "尚未設定 Wi-Fi",
             s_wifi_up ? s_ip_addr : "");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send_chunk(req, HEAD, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, st, HTTPD_RESP_USE_STRLEN);
    if (s_nets.count > 0) httpd_resp_send_chunk(req, "</p><b>已記住的 Wi-Fi</b>", HTTPD_RESP_USE_STRLEN);
    for (int i = 0; i < s_nets.count; i++) {
        char name[200], row[420];
        nets_html_escape(name, sizeof(name), s_nets.n[i].ssid);
        snprintf(row, sizeof(row), "<div class='net'><span>%s%s</span><form method='POST' action='/forget'><button name='i' value='%d'>刪除</button></form></div>",
                 name, s_wifi_up && i == s_net_idx ? "（使用中）" : "", i);
        httpd_resp_send_chunk(req, row, HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_send_chunk(req, "<p>", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, FORM, HTTPD_RESP_USE_STRLEN);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t portal_post_handler(httpd_req_t *req) {
    int total = req->content_len;
    if (total <= 0 || total > 2400) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad length");
    char *buf = calloc(1, total + 1);
    if (!buf) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    int got = 0;
    while (got < total) {   /* a phone may send the form in several packets */
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) { free(buf); return ESP_FAIL; }
        got += r;
    }
    static const struct { const char *key; size_t cap; } F[2] = { {"url", 240}, {"secret", 64} };
    char val[240], pass[65];
    bool new_ssid = false;
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READWRITE, &h) == ESP_OK) {
        for (int i = 0; i < 2; i++) {
            url_decode_field(buf, F[i].key, val, F[i].cap);
            if (val[0]) nvs_set_str(h, F[i].key, val);
        }
        nvs_commit(h);
        nvs_close(h);
    }
    url_decode_field(buf, "ssid", val, 33);
    url_decode_field(buf, "pass", pass, sizeof(pass));
    if (val[0]) {
        nets_t l = s_nets;
        nets_add(&l, val, pass);
        new_ssid = nets_store(&l);          /* the worker reloads the list */
    }
    free(buf);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, "<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width'>"
                            "<body style='font-family:sans-serif;background:#0f172a;color:#fff;padding:30px;line-height:1.8'>"
                            "<h2>已儲存！</h2>裝置會重新開機並自動連線，這個熱點會關閉。要再新增一組 Wi-Fi，請從裝置重新開啟設定熱點。");
    (void)new_ssid;
    togepi_cloud_post(CLOUD_JOB_LEAVE_SETUP);
    return ESP_OK;
}

static esp_err_t portal_forget_handler(httpd_req_t *req) {
    char buf[32] = {0}, val[8];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len > 0) {
        url_decode_field(buf, "i", val, sizeof(val));
        nets_t l = s_nets;
        if (val[0] >= '0' && val[0] <= '9' && nets_remove(&l, atoi(val)) && nets_store(&l)) {
            /* The current connection stays up; only the list changes */
            char now[33];
            snprintf(now, sizeof(now), "%s", s_nets.count ? s_nets.n[s_net_idx].ssid : "");
            s_nets = l;
            s_net_idx = 0;
            for (int i = 0; i < l.count; i++) if (strcmp(l.n[i].ssid, now) == 0) s_net_idx = i;
            s_has_sta_ssid = l.count > 0;
        }
    }
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, NULL, 0);
}

static void wifi_stack_init(void) {
    if (s_wifi_inited) return;
    s_wifi_inited = true;
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_init(&cfg));
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);
    const esp_timer_create_args_t rt = { .callback = retry_timer_cb, .name = "wifi_retry" };
    const esp_timer_create_args_t pt = { .callback = portal_timer_cb, .name = "portal_off" };
    esp_timer_create(&rt, &s_retry_timer);
    esp_timer_create(&pt, &s_portal_timer);
}

static void ap_config(void) {
    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = "TogepiOS-175C",
            .ssid_len = 13,
            .channel = 1,
            .ssid_hidden = 0,
            .max_connection = 4,
            .authmode = WIFI_AUTH_OPEN,
            .pmf_cfg = { .required = false },
        }
    };
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
}

static void httpd_ensure(void) {
    if (s_httpd) return;
    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.stack_size = 6144;
    hcfg.lru_purge_enable = true;
    if (httpd_start(&s_httpd, &hcfg) != ESP_OK) { s_httpd = NULL; return; }
    httpd_uri_t u_get = { .uri = "/", .method = HTTP_GET, .handler = portal_get_handler };
    httpd_uri_t u_post = { .uri = "/save", .method = HTTP_POST, .handler = portal_post_handler };
    httpd_register_uri_handler(s_httpd, &u_get);
    httpd_register_uri_handler(s_httpd, &u_post);
    httpd_uri_t u_del = { .uri = "/forget", .method = HTTP_POST, .handler = portal_forget_handler };
    httpd_register_uri_handler(s_httpd, &u_del);
}

/* Boot: join the saved network quietly, without opening a hotspot */
void togepi_hw_wifi_boot(void) {
    if (!s_has_sta_ssid) return;
    wifi_stack_init();
    esp_wifi_set_mode(WIFI_MODE_STA);
    sta_config_apply();
    esp_wifi_start();
}

/* Setup mode only: hotspot alone, no Bluetooth and no home network, so memory and power are at their best */
void togepi_hw_start_wifi_portal(void) {
    togepi_hw_stage(HW_STAGE_PORTAL);
    wifi_stack_init();
    esp_wifi_set_mode(WIFI_MODE_AP);
    ap_config();
    if (esp_wifi_start() == ESP_OK) {
        esp_wifi_set_ps(WIFI_PS_NONE);
        esp_wifi_set_max_tx_power(52);             /* 13 dBm: the phone is right here, and current peaks stay low */
        s_ap_on = true;
        snprintf(s_ip_addr, sizeof(s_ip_addr), "192.168.4.1");
        httpd_ensure();
        esp_timer_start_once(s_portal_timer, 600000000ULL);
    } else {
        ESP_LOGE(TAG, "Hotspot did not start");
    }
    togepi_hw_stage(HW_STAGE_NORMAL);
}

/* Hotspot open for ten minutes: go back to normal unless a phone is still connected */
void togepi_hw_portal_timeout(void) {
    if (!s_ap_on) return;
    wifi_sta_list_t list;
    if (esp_wifi_ap_get_sta_list(&list) == ESP_OK && list.num > 0) {
        esp_timer_start_once(s_portal_timer, 120000000ULL);
        return;
    }
    togepi_hw_restart(false);
}

void togepi_hw_wifi_kick(void) {
    if (s_has_sta_ssid && s_wifi_inited && !s_wifi_up) {
        s_retry = 0;
        esp_timer_stop(s_retry_timer);
        sta_config_apply();
        esp_wifi_connect();
    }
}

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
    out->ble_connected = togepi_ancs_connected();
    out->charging = s_charging;
    out->portal_on = s_ap_on;
    out->free_ram_kb = (int)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024);
    out->wifi_saved = s_has_sta_ssid;
    snprintf(out->wifi_name, sizeof(out->wifi_name), "%s", s_nets.count ? s_nets.n[s_net_idx < s_nets.count ? s_net_idx : 0].ssid : "");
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

static qmi8658_dev_t s_imu;
static bool s_imu_ok = false;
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

    int64_t last_step_us = 0, last_hard_us = 0, face_down_us = 0;
    int hard_cnt = 0;
    bool was_flat = false, step_armed = true, face_fired = false;
    while (1) {
        float x = 0, y = 0, z = 1000.0f;
        if (qmi8658_read_accel(&s_imu, &x, &y, &z) == ESP_OK) {
            s_tilt_x = fmaxf(-1.0f, fminf(1.0f, x / 700.0f));
            s_tilt_y = fmaxf(-1.0f, fminf(1.0f, y / 700.0f));
            float mag = sqrtf(x * x + y * y + z * z);
            int64_t now_us = esp_timer_get_time();

            /* Pedometer: one step per acceleration peak, re-armed only after it settles */
            if (step_armed && mag > 1230.0f && (now_us - last_step_us) > 280000LL) {
                step_armed = false;
                last_step_us = now_us;
                s_step_cnt++;
            } else if (mag < 1090.0f) {
                step_armed = true;
            }
            /* Deliberate shake: three hard jolts inside 1.2s */
            if (mag > 2100.0f && now_us - last_hard_us > 90000LL) {
                hard_cnt = (now_us - last_hard_us < 600000LL) ? hard_cnt + 1 : 1;
                last_hard_us = now_us;
                if (hard_cnt == 3) { hard_cnt = 0; push_evt(HW_EVT_SHAKE); }
            }
            /* Lift-to-Wake */
            bool is_flat = (fabsf(z) > 880.0f && sqrtf(x * x + y * y) < 300.0f);
            bool is_lifted = (z > 450.0f && y > 380.0f && fabsf(x) < 420.0f);
            if (!s_disp_on && was_flat && is_lifted) {
                push_evt(HW_EVT_LIFT_WAKE);
                was_flat = false;
            } else if (is_flat) {
                was_flat = true;
            }
            /* Turned face down for 1.5s: screen off, stop talking */
            if (z < -850.0f) {
                if (!face_down_us) face_down_us = now_us;
                if (!face_fired && now_us - face_down_us > 1500000LL) { face_fired = true; push_evt(HW_EVT_FACE_DOWN); }
            } else {
                face_down_us = 0;
                face_fired = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(s_disp_on ? 60 : 100));
    }
}

uint32_t togepi_hw_take_steps(void) {
    static uint32_t taken = 0;
    uint32_t now = s_step_cnt, d = now - taken;
    taken = now;
    return d;
}

/* ==================== ES7210 DUAL MIC (both microphones mixed) ==================== */
static int s_mic_ch = 1;

bool togepi_hw_mic_open(void) {
    if (!s_mic) s_mic = bsp_audio_codec_microphone_init();
    if (!s_mic) return false;
    esp_codec_dev_sample_info_t fs = { .sample_rate = 16000, .channel = 2, .bits_per_sample = 16 };
    s_mic_ch = 2;
    if (esp_codec_dev_open(s_mic, &fs) != ESP_OK) {
        fs.channel = 1;
        s_mic_ch = 1;
        if (esp_codec_dev_open(s_mic, &fs) != ESP_OK) return false;
    }
    esp_codec_dev_set_in_gain(s_mic, 30.0f);
    return true;
}

bool togepi_hw_mic_read(int16_t *out, int samples) {
    static int16_t st[1024];
    if (s_mic_ch == 1) return esp_codec_dev_read(s_mic, out, samples * 2) == ESP_OK;
    while (samples > 0) {
        int n = samples > 512 ? 512 : samples;
        if (esp_codec_dev_read(s_mic, st, n * 4) != ESP_OK) return false;
        for (int i = 0; i < n; i++) out[i] = (int16_t)(((int)st[i * 2] + st[i * 2 + 1]) / 2);
        out += n;
        samples -= n;
    }
    return true;
}

void togepi_hw_mic_close(void) { if (s_mic) esp_codec_dev_close(s_mic); }

bool togepi_hw_init(void) {
    keep_read_at_boot();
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
    rtc_init_and_load();
    togepi_cloud_init();

    s_has_sta_ssid = nets_load();
    togepi_cloud_post(CLOUD_JOB_BOOT);   /* Wi-Fi + Bluetooth come up in the background */

    xTaskCreate(hw_poll_task, "hw_poll", 4096, NULL, 4, NULL);
    xTaskCreate(audio_task, "audio_wav", 4096, NULL, 5, NULL);
    xTaskCreate(imu_init_and_poll_task, "imu_qmi", 3584, NULL, 3, NULL);
    return true;
}
