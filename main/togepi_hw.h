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
    bool portal_on;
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
void togepi_hw_apply_wifi_creds(void);
void togepi_hw_portal_timeout(void);
void togepi_hw_wifi_kick(void);

/* Speaker */
void togepi_hw_set_volume(int percent);
int  togepi_hw_get_volume(void);
void togepi_hw_audio_hold(bool hold);
void togepi_hw_play_speech(const uint8_t *ulaw16k, size_t len);
void togepi_hw_stop_speech(void);
bool togepi_hw_speech_busy(void);
void togepi_hw_play_voice_memo(void);

/* Dual microphone, 16kHz mono mix. Blocking: worker task only */
bool togepi_hw_mic_open(void);
bool togepi_hw_mic_read(int16_t *out, int samples);
void togepi_hw_mic_close(void);

/* Motion, steps, 2FA */
bool togepi_hw_get_accel_mg(float *ax, float *ay, float *az);
uint32_t togepi_hw_take_steps(void);
bool togepi_hw_compute_totp(uint32_t *code_out, uint32_t *secs_left);

#ifdef __cplusplus
}
#endif
