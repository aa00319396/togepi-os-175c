/**
 * TogepiOS High-Speed PSRAM Pixel-Art Compositor (466x466 RGB565)
 * Directly decodes our 48 pre-converted LVGL v9 .bin files (/assets/img/*.bin)
 * with exact ground-anchor scaling, baked shadows, front-rim occlusion, and RGB565A8 alpha blending!
 */

#include "togepi_gfx.h"
#include "assets_manifest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "esp_log.h"
#include "esp_heap_caps.h"

static const char *TAG = "TogepiGFX";

#define SCREEN_W 466
#define SCREEN_H 466
#define CACHE_SLOTS 20

typedef struct __attribute__((packed)) {
    uint8_t  magic;
    uint8_t  cf;      /* 0x12 = RGB565, 0x14 = RGB565A8 */
    uint16_t flags;
    uint16_t w;
    uint16_t h;
    uint16_t stride;
    uint16_t reserved;
} lv9_bin_hdr_t;

typedef struct {
    char     key[32];
    uint16_t w, h;
    uint8_t  cf;
    uint16_t *rgb;    /* PSRAM pointer */
    uint8_t  *alpha;  /* PSRAM pointer (NULL for RGB565 backgrounds) */
    uint32_t last_use;
} cached_sheet_t;

static uint16_t *s_fb = NULL;
static cached_sheet_t s_cache[CACHE_SLOTS];
static uint32_t s_use_counter = 1;

bool tgfx_init(void) {
    if (s_fb) return true;
    s_fb = (uint16_t *)heap_caps_calloc(SCREEN_W * SCREEN_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_fb) {
        ESP_LOGE(TAG, "Failed to allocate 466x466 RGB565 PSRAM framebuffer!");
        return false;
    }
    memset(s_cache, 0, sizeof(s_cache));
    ESP_LOGI(TAG, "PSRAM 466x466 RGB565 canvas ready (%u KB)", (unsigned)(SCREEN_W * SCREEN_H * 2 / 1024));
    return true;
}

uint16_t *tgfx_framebuffer(void) { return s_fb; }

void tgfx_clear(uint16_t rgb565) {
    if (!s_fb) return;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) s_fb[i] = rgb565;
}

static const sprite_sheet_meta_t *find_meta(const char *key) {
    for (int i = 0; i < TOGEPI_SPRITE_SHEET_COUNT; i++) {
        if (strcmp(TOGEPI_SPRITE_SHEETS[i].key, key) == 0) {
            return &TOGEPI_SPRITE_SHEETS[i];
        }
    }
    return NULL;
}

static cached_sheet_t *load_sheet(const char *key) {
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (s_cache[i].rgb && strcmp(s_cache[i].key, key) == 0) {
            s_cache[i].last_use = ++s_use_counter;
            return &s_cache[i];
        }
    }
    /* Find free or LRU slot */
    int victim = 0;
    uint32_t oldest = UINT32_MAX;
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (!s_cache[i].rgb) { victim = i; break; }
        if (s_cache[i].last_use < oldest) { oldest = s_cache[i].last_use; victim = i; }
    }
    if (s_cache[victim].rgb) {
        free(s_cache[victim].rgb);
        s_cache[victim].rgb = NULL;
        s_cache[victim].alpha = NULL;
    }

    char path[64];
    snprintf(path, sizeof(path), "/assets/img/%s.bin", key);
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGW(TAG, "Missing asset: %s", path);
        return NULL;
    }
    lv9_bin_hdr_t hdr;
    if (fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) || hdr.magic != 0x19) {
        fclose(f);
        return NULL;
    }
    size_t px_count = (size_t)hdr.w * hdr.h;
    bool has_alpha = (hdr.cf == 0x14);
    size_t total_bytes = px_count * (has_alpha ? 3 : 2);
    uint8_t *buf = (uint8_t *)heap_caps_malloc(total_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, total_bytes, f);
    fclose(f);
    if (got != total_bytes) {
        free(buf);
        return NULL;
    }

    strncpy(s_cache[victim].key, key, sizeof(s_cache[victim].key) - 1);
    s_cache[victim].key[sizeof(s_cache[victim].key) - 1] = '\0';
    s_cache[victim].w = hdr.w;
    s_cache[victim].h = hdr.h;
    s_cache[victim].cf = hdr.cf;
    s_cache[victim].rgb = (uint16_t *)buf;
    s_cache[victim].alpha = has_alpha ? (buf + px_count * 2) : NULL;
    s_cache[victim].last_use = ++s_use_counter;
    return &s_cache[victim];
}

static inline uint16_t blend565(uint16_t dst, uint16_t src, uint8_t a) {
    if (a >= 250) return src;
    if (a <= 4) return dst;
    uint32_t inv = 255 - a;
    uint32_t sr = (src >> 11) & 0x1F, sg = (src >> 5) & 0x3F, sb = src & 0x1F;
    uint32_t dr = (dst >> 11) & 0x1F, dg = (dst >> 5) & 0x3F, db = dst & 0x1F;
    uint32_t rr = (sr * a + dr * inv) >> 8;
    uint32_t rg = (sg * a + dg * inv) >> 8;
    uint32_t rb = (sb * a + db * inv) >> 8;
    return (uint16_t)((rr << 11) | (rg << 5) | rb);
}

bool tgfx_blit_bg(const char *key) {
    if (!s_fb) return false;
    cached_sheet_t *sh = load_sheet(key);
    if (!sh || sh->w != SCREEN_W || sh->h != SCREEN_H) {
        tgfx_clear(0x0000);
        return false;
    }
    memcpy(s_fb, sh->rgb, SCREEN_W * SCREEN_H * sizeof(uint16_t));
    return true;
}

void tgfx_tint_screen(uint8_t r, uint8_t g, uint8_t b, uint8_t alpha) {
    if (!s_fb || alpha == 0) return;
    uint16_t col = tgfx_rgb565(r, g, b);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        if (s_fb[i] != 0x0000) s_fb[i] = blend565(s_fb[i], col, alpha);
    }
}

static void draw_soft_shadow(int cx, int cy, int rx, int ry) {
    if (rx < 2 || ry < 2) return;
    uint16_t sh_col = tgfx_rgb565(34, 18, 6);
    int y0 = cy - ry, y1 = cy + ry;
    int x0 = cx - rx, x1 = cx + rx;
    if (y0 < 0) y0 = 0;
    if (y1 >= SCREEN_H) y1 = SCREEN_H - 1;
    if (x0 < 0) x0 = 0;
    if (x1 >= SCREEN_W) x1 = SCREEN_W - 1;
    float inv_rx2 = 1.0f / (float)(rx * rx);
    float inv_ry2 = 1.0f / (float)(ry * ry);
    for (int y = y0; y <= y1; y++) {
        float dy2 = (float)((y - cy) * (y - cy)) * inv_ry2;
        uint16_t *row = &s_fb[y * SCREEN_W];
        for (int x = x0; x <= x1; x++) {
            float d = (float)((x - cx) * (x - cx)) * inv_rx2 + dy2;
            if (d < 1.0f) {
                uint8_t a = (uint8_t)((1.0f - d) * 84.0f);
                row[x] = blend565(row[x], sh_col, a);
            }
        }
    }
}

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
) {
    if (!s_fb || target_vis_h <= 0) return;
    const sprite_sheet_meta_t *meta = find_meta(key);
    cached_sheet_t *sh = load_sheet(key);
    if (!meta || !sh) return;

    int idx = row * meta->cols + col;
    if (idx < 0 || idx >= meta->cell_count) idx = 0;
    sprite_bbox_t bb = meta->cells[idx];
    int phys_w = bb.x1 - bb.x0;
    int phys_h = bb.y1 - bb.y0;
    if (phys_w < 1) phys_w = 1;
    if (phys_h < 1) phys_h = 1;

    float sc = (float)target_vis_h / (float)phys_h;
    int src_x0, src_y0, src_w, src_h;
    int dst_x0, dst_y0, dst_w, dst_h;

    if (meta->baked_shadow) {
        src_x0 = col * meta->cw;
        src_y0 = row * meta->ch;
        src_w  = meta->cw;
        src_h  = meta->ch;
        dst_w  = (int)roundf(src_w * sc);
        dst_h  = (int)roundf(src_h * sc);
        float phys_cx = (bb.x0 + bb.x1) * 0.5f;
        dst_x0 = (int)roundf(cx - phys_cx * sc);
        dst_y0 = (int)roundf(ground_y - bb.y1 * sc) - float_y;
    } else {
        src_x0 = col * meta->cw + bb.x0;
        src_y0 = row * meta->ch + bb.y0;
        src_w  = phys_w;
        src_h  = phys_h;
        dst_w  = (int)roundf(phys_w * sc);
        dst_h  = target_vis_h;
        dst_x0 = cx - dst_w / 2;
        dst_y0 = ground_y - dst_h - float_y;
        if (draw_shadow) {
            int sh_rx = (int)(dst_w * 0.36f);
            int sh_ry = (int)(dst_w * 0.11f);
            if (sh_ry < 4) sh_ry = 4;
            draw_soft_shadow(cx, ground_y - 2, sh_rx, sh_ry);
        }
    }

    if (dst_w <= 0 || dst_h <= 0) return;

    int cx0 = clip ? clip->x0 : 0;
    int cy0 = clip ? clip->y0 : 0;
    int cx1 = clip ? clip->x1 : SCREEN_W;
    int cy1 = clip ? clip->y1 : SCREEN_H;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > SCREEN_W) cx1 = SCREEN_W;
    if (cy1 > SCREEN_H) cy1 = SCREEN_H;

    int y_start = dst_y0 < cy0 ? cy0 : dst_y0;
    int y_end   = (dst_y0 + dst_h) > cy1 ? cy1 : (dst_y0 + dst_h);
    int x_start = dst_x0 < cx0 ? cx0 : dst_x0;
    int x_end   = (dst_x0 + dst_w) > cx1 ? cx1 : (dst_x0 + dst_w);

    for (int dy = y_start; dy < y_end; dy++) {
        int sy = src_y0 + ((dy - dst_y0) * src_h) / dst_h;
        if (sy < 0 || sy >= sh->h) continue;
        uint16_t *dst_row = &s_fb[dy * SCREEN_W];
        const uint16_t *src_rgb = &sh->rgb[sy * sh->w];
        const uint8_t  *src_alp = sh->alpha ? &sh->alpha[sy * sh->w] : NULL;

        for (int dx = x_start; dx < x_end; dx++) {
            int lx = ((dx - dst_x0) * src_w) / dst_w;
            if (flip_x) lx = (src_w - 1) - lx;
            int sx = src_x0 + lx;
            if (sx < 0 || sx >= sh->w) continue;
            uint8_t a = src_alp ? src_alp[sx] : 255;
            if (a > 6) {
                dst_row[dx] = blend565(dst_row[dx], src_rgb[sx], a);
            }
        }
    }
}

void tgfx_draw_arc_rim(float start_rad, float end_rad, float ratio, uint16_t color565) {
    if (!s_fb) return;
    if (ratio < 0.05f) ratio = 0.05f;
    if (ratio > 1.0f) ratio = 1.0f;
    float fill_end = start_rad + (end_rad - start_rad) * ratio;
    const float r_mid = 226.0f;
    for (float a = start_rad; a <= end_rad; a += 0.008f) {
        uint16_t c = (a <= fill_end) ? color565 : tgfx_rgb565(55, 65, 81);
        float ca = cosf(a), sa = sinf(a);
        for (int dr = -2; dr <= 2; dr++) {
            int x = 233 + (int)((r_mid + dr) * ca);
            int y = 233 + (int)((r_mid + dr) * sa);
            if (x >= 0 && x < SCREEN_W && y >= 0 && y < SCREEN_H) {
                s_fb[y * SCREEN_W + x] = c;
            }
        }
    }
}

void tgfx_draw_ellipse_outline(int cx, int cy, int rx, int ry, uint16_t color565) {
    if (!s_fb || rx <= 0 || ry <= 0) return;
    for (float a = 0; a < 6.283f; a += 0.06f) {
        int x = cx + (int)(cosf(a) * rx);
        int y = cy + (int)(sinf(a) * ry);
        if (x >= 0 && x < SCREEN_W && y >= 0 && y < SCREEN_H) {
            s_fb[y * SCREEN_W + x] = color565;
        }
    }
}

void tgfx_fill_rect_alpha(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha) {
    if (!s_fb) return;
    uint16_t col = tgfx_rgb565(r, g, b);
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = (x + w) > SCREEN_W ? SCREEN_W : (x + w);
    int y1 = (y + h) > SCREEN_H ? SCREEN_H : (y + h);
    for (int py = y0; py < y1; py++) {
        uint16_t *row = &s_fb[py * SCREEN_W];
        for (int px = x0; px < x1; px++) {
            row[px] = blend565(row[px], col, alpha);
        }
    }
}
