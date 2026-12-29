/**
 * TogepiOS High-Speed PSRAM Pixel-Art Compositor (466x466 RGB565)
 * Directly decodes our 56 pre-converted LVGL v9 .bin files under /assets/img/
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
#define CACHE_SLOTS 24
#define CACHE_BUDGET (3200 * 1024)      /* PSRAM kept for sheets */
#define PSRAM_RESERVE (500 * 1024)      /* always left free for TLS, Wi-Fi and icons */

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
    size_t   bytes;
} cached_sheet_t;

static uint16_t *s_fb = NULL;
static cached_sheet_t s_cache[CACHE_SLOTS];
static uint32_t s_use_counter = 1;
static size_t s_cache_bytes = 0;
static int16_t s_span[SCREEN_H];         /* first visible column of each row on the round panel */

bool tgfx_init(void) {
    if (s_fb) return true;
    s_fb = (uint16_t *)heap_caps_calloc(SCREEN_W * SCREEN_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_fb) {
        ESP_LOGE(TAG, "Failed to allocate 466x466 RGB565 PSRAM framebuffer!");
        return false;
    }
    memset(s_cache, 0, sizeof(s_cache));
    for (int y = 0; y < SCREEN_H; y++) {
        float dy = y - 232.5f, in = 235.0f * 235.0f - dy * dy;
        int half = in > 0 ? (int)sqrtf(in) + 1 : 0;
        s_span[y] = (int16_t)(half >= 233 ? 0 : 233 - half);
    }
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

static bool evict_oldest(void) {
    int v = -1;
    for (int i = 0; i < CACHE_SLOTS; i++)
        if (s_cache[i].rgb && (v < 0 || s_cache[i].last_use < s_cache[v].last_use)) v = i;
    if (v < 0) return false;
    free(s_cache[v].rgb);
    s_cache_bytes -= s_cache[v].bytes;
    memset(&s_cache[v], 0, sizeof(s_cache[v]));
    return true;
}

static cached_sheet_t *load_sheet(const char *key) {
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (s_cache[i].rgb && strcmp(s_cache[i].key, key) == 0) {
            s_cache[i].last_use = ++s_use_counter;
            return &s_cache[i];
        }
    }
    /* "room_winter#n" = night version: tinted once here instead of on every frame */
    const char *mark = strchr(key, '#');
    char path[64];
    snprintf(path, sizeof(path), "/assets/img/%.*s.bin", mark ? (int)(mark - key) : (int)strlen(key), key);
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGW(TAG, "Missing asset: %s", path);
        return NULL;
    }
    lv9_bin_hdr_t hdr;
    if (fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) || hdr.magic != 0x19 || !hdr.w || !hdr.h) {
        fclose(f);
        return NULL;
    }
    size_t px_count = (size_t)hdr.w * hdr.h;
    bool has_alpha = (hdr.cf == 0x14);
    size_t total_bytes = px_count * (has_alpha ? 3 : 2);

    /* Make room: drop least recently used sheets until budget, slot and memory all fit */
    int slot = -1;
    uint8_t *buf = NULL;
    while (1) {
        slot = -1;
        for (int i = 0; i < CACHE_SLOTS; i++) if (!s_cache[i].rgb) { slot = i; break; }
        bool fits = s_cache_bytes + total_bytes <= CACHE_BUDGET &&
                    heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > total_bytes + PSRAM_RESERVE;
        if (slot >= 0 && fits) buf = (uint8_t *)heap_caps_malloc(total_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (buf || !evict_oldest()) break;
    }
    if (!buf) {
        fclose(f);
        ESP_LOGE(TAG, "No PSRAM for %s", path);
        return NULL;
    }
    size_t got = fread(buf, 1, total_bytes, f);
    fclose(f);
    if (got != total_bytes) {
        free(buf);
        return NULL;
    }
    if (mark && !has_alpha) {
        uint16_t *px = (uint16_t *)buf, col = tgfx_rgb565(6, 12, 34);
        for (size_t i = 0; i < px_count; i++) if (px[i]) px[i] = blend565(px[i], col, 130);
    }

    cached_sheet_t *c = &s_cache[slot];
    snprintf(c->key, sizeof(c->key), "%s", key);
    c->w = hdr.w;
    c->h = hdr.h;
    c->cf = hdr.cf;
    c->rgb = (uint16_t *)buf;
    c->alpha = has_alpha ? (buf + px_count * 2) : NULL;
    c->bytes = total_bytes;
    c->last_use = ++s_use_counter;
    s_cache_bytes += total_bytes;
    return c;
}

bool tgfx_blit_bg(const char *key) {
    if (!s_fb) return false;
    cached_sheet_t *sh = load_sheet(key);
    if (!sh || sh->w != SCREEN_W || sh->h != SCREEN_H) {
        tgfx_clear(0x0000);
        return false;
    }
    for (int y = 0; y < SCREEN_H; y++) {      /* corners outside the round panel are never copied */
        int x = s_span[y];
        memcpy(&s_fb[y * SCREEN_W + x], &sh->rgb[y * SCREEN_W + x], (SCREEN_W - 2 * x) * sizeof(uint16_t));
    }
    return true;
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
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    float fill_end = start_rad + (end_rad - start_rad) * ratio;
    const float r_mid = 226.0f;
    for (float a = start_rad; a <= end_rad; a += 0.004f) {
        uint16_t c = (a <= fill_end) ? color565 : tgfx_rgb565(55, 65, 81);
        float ca = cosf(a), sa = sinf(a);
        for (int k = -4; k <= 4; k++) {          /* half-pixel steps: no gaps on diagonals */
            float r = r_mid + k * 0.5f;
            int x = (int)(233.5f + r * ca);
            int y = (int)(233.5f + r * sa);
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

/* Menu icon: one cell of a sheet scaled to px * px, kept for the lifetime of the app */
const lv_image_dsc_t *tgfx_icon(const char *key, int cell, int px) {
    static struct { char id[28]; lv_image_dsc_t dsc; } icons[40];
    static int count = 0;
    char id[28];
    snprintf(id, sizeof(id), "%s/%d/%d", key, cell, px);
    for (int i = 0; i < count; i++) if (strcmp(icons[i].id, id) == 0) return &icons[i].dsc;
    const sprite_sheet_meta_t *m = find_meta(key);
    cached_sheet_t *sh = load_sheet(key);
    if (count >= 40 || !m || !sh || !sh->alpha || cell < 0 || cell >= m->cell_count) return NULL;
    uint8_t *buf = heap_caps_malloc(px * px * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return NULL;
    uint16_t *rgb = (uint16_t *)buf;
    uint8_t *al = buf + px * px * 2;
    int ox = (cell % m->cols) * m->cw, oy = (cell / m->cols) * m->ch;
    for (int y = 0; y < px; y++) {
        for (int x = 0; x < px; x++) {
            /* 2x2 average keeps the shrunken pixel art smooth */
            uint32_t r = 0, g = 0, b = 0, a = 0;
            for (int k = 0; k < 4; k++) {
                int sx = ox + ((2 * x + (k & 1)) * m->cw) / (2 * px), sy = oy + ((2 * y + (k >> 1)) * m->ch) / (2 * px);
                uint16_t c = sh->rgb[sy * sh->w + sx];
                uint8_t ca = sh->alpha[sy * sh->w + sx];
                r += ((c >> 11) & 31) * ca; g += ((c >> 5) & 63) * ca; b += (c & 31) * ca; a += ca;
            }
            rgb[y * px + x] = a ? (uint16_t)(((r / a) << 11) | ((g / a) << 5) | (b / a)) : 0;
            al[y * px + x] = (uint8_t)(a / 4);
        }
    }
    lv_image_dsc_t *d = &icons[count].dsc;
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565A8;
    d->header.w = px;
    d->header.h = px;
    d->header.stride = px * 2;
    d->data_size = px * px * 3;
    d->data = buf;
    snprintf(icons[count].id, sizeof(icons[count].id), "%s", id);
    count++;
    return d;
}

void tgfx_draw_icon(const lv_image_dsc_t *icon, int cx, int cy) {
    if (!s_fb || !icon) return;
    int w = icon->header.w, h = icon->header.h, x0 = cx - w / 2, y0 = cy - h / 2;
    const uint16_t *rgb = (const uint16_t *)icon->data;
    const uint8_t *al = icon->data + w * h * 2;
    for (int y = 0; y < h; y++) {
        int py = y0 + y;
        if (py < 0 || py >= SCREEN_H) continue;
        for (int x = 0; x < w; x++) {
            int px = x0 + x;
            if (px < 0 || px >= SCREEN_W) continue;
            uint16_t *d = &s_fb[py * SCREEN_W + px];
            *d = blend565(*d, rgb[y * w + x], al[y * w + x]);
        }
    }
}

void tgfx_fill_circle(int cx, int cy, int radius, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha) {
    if (!s_fb || radius <= 0) return;
    uint16_t col = tgfx_rgb565(r, g, b);
    for (int y = -radius; y <= radius; y++) {
        int py = cy + y;
        if (py < 0 || py >= SCREEN_H) continue;
        float half = sqrtf((radius + 0.5f) * (radius + 0.5f) - (float)(y * y));
        int full = (int)half;
        uint8_t edge = (uint8_t)((half - full) * alpha);        /* soft outline */
        uint16_t *row = &s_fb[py * SCREEN_W];
        for (int x = -full; x <= full; x++) {
            int px = cx + x;
            if (px >= 0 && px < SCREEN_W) row[px] = blend565(row[px], col, alpha);
        }
        int l = cx - full - 1, q = cx + full + 1;
        if (l >= 0 && l < SCREEN_W) row[l] = blend565(row[l], col, edge);
        if (q >= 0 && q < SCREEN_W) row[q] = blend565(row[q], col, edge);
    }
}

void tgfx_fill_round_rect(int x, int y, int w, int h, int rad, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha) {
    if (!s_fb) return;
    if (rad * 2 > h) rad = h / 2;
    uint16_t col = tgfx_rgb565(r, g, b);
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= SCREEN_H) continue;
        int dy = j < rad ? rad - j : j >= h - rad ? j - (h - rad) + 1 : 0;
        float in = dy ? rad - sqrtf((float)(rad * rad - dy * dy)) : 0.0f;
        int full = (int)ceilf(in);
        uint8_t edge = (uint8_t)((full - in) * alpha);
        uint16_t *row = &s_fb[py * SCREEN_W];
        for (int i = full; i < w - full; i++) {
            int px = x + i;
            if (px >= 0 && px < SCREEN_W) row[px] = blend565(row[px], col, alpha);
        }
        if (full > 0) {
            int l = x + full - 1, q = x + w - full;
            if (l >= 0 && l < SCREEN_W) row[l] = blend565(row[l], col, edge);
            if (q >= 0 && q < SCREEN_W) row[q] = blend565(row[q], col, edge);
        }
    }
}

void tgfx_iris(int radius) {
    if (!s_fb) return;
    for (int y = 0; y < SCREEN_H; y++) {
        int dy = y - SCREEN_H / 2, in = radius * radius - dy * dy;
        int half = in > 0 ? (int)sqrtf((float)in) : 0;
        int l = SCREEN_W / 2 - half, r = SCREEN_W / 2 + half;
        if (l < 0) l = 0;
        if (r > SCREEN_W) r = SCREEN_W;
        uint16_t *row = &s_fb[y * SCREEN_W];
        memset(row, 0, l * sizeof(uint16_t));
        memset(row + r, 0, (SCREEN_W - r) * sizeof(uint16_t));
    }
}
