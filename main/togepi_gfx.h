#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t x0, y0, x1, y1;
} tgfx_clip_t;

bool tgfx_init(void);
uint16_t *tgfx_framebuffer(void);

void tgfx_clear(uint16_t rgb565);
bool tgfx_blit_bg(const char *key);   /* add "#n" to the key for the night version */
const lv_image_dsc_t *tgfx_icon(const char *key, int cell, int px);
void tgfx_fill_round_rect(int x, int y, int w, int h, int rad, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha);
void tgfx_iris(int radius);   /* black outside a centred circle */
void tgfx_draw_icon(const lv_image_dsc_t *icon, int cx, int cy);
void tgfx_fill_circle(int cx, int cy, int radius, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha);

void tgfx_blit_grounded(
    const char *key,
    uint8_t col,
    uint8_t row,
    int cx,
    int ground_y,
    int target_vis_h,
    bool flip_x,
    int float_y,
    bool draw_shadow,
    const tgfx_clip_t *clip
);

void tgfx_draw_arc_rim(float start_rad, float end_rad, float ratio, uint16_t color565);
void tgfx_draw_ellipse_outline(int cx, int cy, int rx, int ry, uint16_t color565);
void tgfx_fill_rect_alpha(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha);

static inline uint16_t tgfx_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

#ifdef __cplusplus
}
#endif
