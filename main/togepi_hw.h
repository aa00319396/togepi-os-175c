#pragma once
#include <stdbool.h>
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
    HW_EVT_SHAKE_STEP,
    HW_EVT_LIFT_WAKE
} hw_event_t;

typedef struct {
    int battery_pct;
    bool usb_plugged;
    bool wifi_connected;
    bool ble_connected;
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

void togepi_hw_start_wifi_portal(void);
void togepi_hw_sync_cloud_async(void);
const char *togepi_hw_get_last_cloud_reply(void);

#ifdef __cplusplus
}
#endif
