#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HW_EVT_NONE = 0,
    HW_EVT_BOOT_SHORT,
    HW_EVT_BOOT_DOUBLE,
    HW_EVT_BOOT_LONG,
    HW_EVT_PWR_SHORT,
    HW_EVT_PWR_LONG,
    HW_EVT_SHAKE,
    HW_EVT_LIFT_WAKE,
    HW_EVT_FACE_DOWN
} hw_event_t;

typedef struct {
    int battery_pct;
    bool usb_plugged;
    bool wifi_connected;
    bool wifi_saved;
    char wifi_name[33];     /* in use, or being tried */
    bool portal_on;
    int  free_ram_kb;       /* lowest free internal RAM since start */
    bool ble_connected;
    bool charging;
    bool screen_on;
    int brightness;
    float tilt_x;
    float tilt_y;
    char ip_addr[24];
} hw_status_t;

bool togepi_hw_init(void);
void togepi_hw_lock(void);
void togepi_hw_unlock(void);

void togepi_hw_display_on(bool on);
bool togepi_hw_display_is_on(void);
void togepi_hw_set_brightness(int percent);

void togepi_hw_play_cry(const char *species);
void togepi_hw_play_tone(uint32_t freq_hz, uint32_t dur_ms);
void togepi_hw_set_muted(bool muted);
bool togepi_hw_is_muted(void);

hw_event_t togepi_hw_poll_event(void);
void togepi_hw_get_status(hw_status_t *out);

/* Wi-Fi: call these from the cloud worker task (togepi_cloud_post), not from LVGL callbacks */
void togepi_hw_wifi_boot(void);
void togepi_hw_start_wifi_portal(void);
void togepi_hw_restart(bool into_setup);
void togepi_hw_portal_timeout(void);
void togepi_hw_wifi_kick(void);

/* Setup mode: a separate start with only the hotspot running */
bool togepi_hw_setup_mode(void);
bool togepi_hw_ble_allowed(void);
typedef enum { HW_STAGE_NORMAL = 0, HW_STAGE_BLE, HW_STAGE_WIFI, HW_STAGE_PORTAL } hw_stage_t;
void togepi_hw_stage(hw_stage_t st);
const char *togepi_hw_crash_note(void);     /* "" when the last restart was normal */

/* Speaker */
void togepi_hw_set_volume(int percent);
int  togepi_hw_get_volume(void);
void togepi_hw_audio_hold(bool hold);
void togepi_hw_play_speech(const uint8_t *ulaw16k, size_t len);
void togepi_hw_stop_speech(void);
bool togepi_hw_speech_busy(void);

/* Dual microphone, 16kHz mono mix. Blocking: worker task only */
bool togepi_hw_mic_open(void);
bool togepi_hw_mic_read(int16_t *out, int samples);
void togepi_hw_mic_close(void);

/* Motion */
uint32_t togepi_hw_take_steps(void);

#ifdef __cplusplus
}
#endif
