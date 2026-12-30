/**
 * TogepiOS v2.0 — Full Real-Hardware Firmware for Waveshare ESP32-S3-Touch-AMOLED-1.75C
 * -------------------------------------------------------------------------------------
 * - 466x466 CO5300 AMOLED + CST9217 Touch + AXP2101 19.6h Power Save + ES8311 Official Cries
 * - 48 Pre-converted LVGL v9 RGB565/RGB565A8 .bin sprites + 11 16kHz PCM .wav cries in LittleFS
 * - Complete 2.5D Room (Egg Bed, Bubble Bath, Berry Table, Toybox, Room Poops, 4 Seasons)
 * - 4 Friend Homes (Marill Cottage, Pikachu, Cerulean Gym + Misty 2-Turn Chat, Eevee) + Poké Center Visitors
 * - 3 Mini-Games (Berry Run, Metronome Guess, Marill Bubble Party) + Tamagotchi Care + 8 Pokédex Apps
 */

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_littlefs.h"
#include "lvgl.h"

#include "assets_manifest.h"
#include "togepi_hw.h"
#include "togepi_gfx.h"
#include "togepi_cloud.h"
#include "togepi_ancs.h"

#define APP_VERSION "2.5"

LV_FONT_DECLARE(togepi_font_tc_16);
LV_FONT_DECLARE(togepi_font_tc_20);


static const char *TAG = "TogepiOS";

/* ================= SCENE & APP ENUMS ================= */
typedef enum {
    LOC_ROOM = 0,
    LOC_HOME_MARILL,
    LOC_HOME_PIKACHU,
    LOC_HOME_CERULEAN,
    LOC_HOME_EEVEE,
    LOC_MEADOW,
    LOC_POKECENTER
} location_t;

typedef enum {
    MODE_PET = 0,
    MODE_WATCH,
    MODE_FLASHLIGHT,
    MODE_MINI_BERRY,
    MODE_MINI_GUESS,
    MODE_MINI_BUBBLE
} stage_mode_t;

typedef struct {
    uint8_t  stage;         /* 0=Egg, 1=Togepi, 2=Togetic, 3=Togekiss */
    uint8_t  egg_prog;
    uint8_t  hunger;        /* 0..100 */
    uint8_t  happy;         /* 0..100 */
    uint8_t  clean;         /* 0..100 */
    uint8_t  energy;        /* 0..100 */
    uint8_t  discipline;    /* no longer used; kept so old saves still load */
    uint8_t  friendship;    /* 0..255 */
    uint16_t weight_dg;     /* no longer used */
    uint16_t level;
    uint32_t coins;
    uint32_t steps;
    uint8_t  season;        /* 0=spring, 1=summer, 2=autumn, 3=winter */
    uint8_t  friend_idx;    /* 0=marill, 1=pikachu, 2=eevee, 3=psyduck, 4=staryu */
    uint8_t  poops;         /* 0..3 */
    uint8_t  status;        /* 0=normal, 1=dirty, 2=sick */
    uint8_t  fav_found;
    uint8_t  lights_off;
    uint8_t  everstone;     /* no longer used */
    uint8_t  soothe_bell;
    uint16_t sleep_sec;     /* 45 / 15 / 0 */
    uint8_t  items[6];      /* 0:oran, 1:sitrus, 2:pokepuff, 3:potion, 4:shiny_stone, 5:rare_candy */
    uint8_t  buddy_bond[5]; /* 0..100: marill, pikachu, eevee, psyduck, staryu */
    uint8_t  eevee_sylveon; /* 0=Eevee, 1=Sylveon (+new Eevee!) */
    uint8_t  eevee_everstone;   /* no longer used */
    uint8_t  staryu_starmie;/* 0=Staryu, 1=Starmie */
    uint8_t  staryu_everstone;  /* no longer used */
    /* v1.9 fields: append only, so older saves keep loading */
    uint32_t steps_today;
    uint16_t steps_yday;    /* day of year steps_today belongs to */
    uint8_t  season_month;  /* month the season was last set automatically */
    uint8_t  brightness;
    uint8_t  volume;
    uint8_t  muted;
    /* v2.0 fields */
    uint16_t xp;
    uint16_t ach;           /* achievement bits */
    uint16_t missions_total;/* days with all missions done */
    uint16_t streak;        /* days in a row */
    uint8_t  mission[3];
    uint8_t  mission_bonus;
    uint8_t  best[5];       /* records: berry, guess, bubble; the last two are spare, kept so the save layout never changes */
} save_state_t;

static save_state_t g = {
    .stage = 1, .egg_prog = 0,
    .hunger = 80, .happy = 88, .clean = 95, .energy = 86,
    .discipline = 72, .friendship = 150, .weight_dg = 15,
    .level = 5, .coins = 240, .steps = 540,
    .season = 3, .friend_idx = 0, .poops = 0, .status = 0,
    .fav_found = 0, .lights_off = 0, .everstone = 0, .soothe_bell = 0,
    .sleep_sec = 45,
    .items = { 4, 2, 2, 2, 1, 1 },
    .buddy_bond = { 65, 65, 65, 55, 65 },
    .eevee_sylveon = 0, .eevee_everstone = 0,
    .staryu_starmie = 0, .staryu_everstone = 0,
    .brightness = 85, .volume = 75
};

static const char *FRIEND_IDS[5]  = { "marill", "pikachu", "eevee", "psyduck", "staryu" };

static const char *friend_zh_name(const char *key) {
    if (!key) return "夥伴";
    if (strcmp(key, "marill") == 0) return "瑪力露";
    if (strcmp(key, "azurill") == 0) return "露力麗";
    if (strcmp(key, "pikachu") == 0) return "皮卡丘";
    if (strcmp(key, "pichu") == 0) return "皮丘";
    if (strcmp(key, "eevee") == 0) return "伊布";
    if (strcmp(key, "sylveon") == 0) return "仙子伊布";
    if (strcmp(key, "psyduck") == 0) return "可達鴨";
    if (strcmp(key, "staryu") == 0) return "海星星";
    if (strcmp(key, "starmie") == 0) return "寶石海星";
    return key;
}
static const int   FRIEND_VH[5]   = { 68, 76, 62, 96, 96 };
static const char *SEASON_BG[4]   = { "room_spring", "room_summer", "room_autumn", "room_winter" };
static const char *STAGE_CRIES[4] = { "togepi", "togepi", "togetic", "togekiss" };

/* Runtime entities */
static location_t   s_loc = LOC_ROOM;
static stage_mode_t s_mode = MODE_PET;

static float s_px = 198, s_py = 334, s_ptx = 198, s_pty = 334, s_pdist = 0;
static int   s_pdir = 0; /* 0=down, 1=up, 2=left, 3=right */
static bool  s_in_bed = false, s_want_bed = false, s_bath = false;
static float s_bath_prog = 0;
static int   s_food_item = -1, s_food_bites = 0;
static int64_t s_food_next_ms = 0, s_pose_until_ms = 0, s_last_act_ms = 0;
static int   s_pose = 0; /* 0=idle, 1=happy, 2=eat, 3=metro */

static float s_fx = 278, s_fy = 338, s_ftx = 278, s_fty = 338, s_fdist = 0;
static int   s_fdir = 2;
static float s_cx = 324, s_cy = 348, s_ctx = 320, s_cty = 346, s_cdist = 0;
static int   s_cdir = 2;

static bool  s_ball_on = false;
static float s_bx = 233, s_by = 320, s_bvx = 3, s_bvy = 2;
static int64_t s_ball_until_ms = 0;

/* Poké Ball Throw & Metronome Summon VFX */
static int64_t s_pball_start_ms = 0;
static float s_pball_sx = 198, s_pball_sy = 310, s_pball_tx = 294, s_pball_ty = 338;
static int   s_summon_kind = 0; /* 0=none, 1=jigglypuff, 2=delibird, 3=magikarp */
static int64_t s_summon_until_ms = 0;
static bool  s_pball_popped = false;

/* Poké Center visitors */
static int   s_pc_vis[2] = { 0, 1 };
static int   s_pc_cnt = 2;

/* Mini-game state */
typedef struct {
    float sx, tx, x, y, vy;
    bool  haz;
    uint8_t kind;
} drop_t;
static drop_t s_drops[12];
static int   s_drop_cnt = 0;
static int   s_mg_score = 0, s_mg_round = 1, s_mg_wins = 0, s_mg_phase = 0, s_mg_ans = 0, s_mg_pick = -1;
static float s_mg_time = 24.0f, s_mg_px = 233.0f, s_mg_tx = 233.0f;
static int64_t s_mg_spawn_ms = 0, s_mg_rev_ms = 0;

/* LVGL UI objects */
static lv_obj_t *s_canvas = NULL;
static lv_obj_t *s_hud_pill = NULL;
static lv_obj_t *s_watch_time_lbl = NULL;
static lv_obj_t *s_watch_date_lbl = NULL;
static lv_obj_t *s_watch_info_lbl = NULL;
static lv_obj_t *s_watch_next_lbl = NULL;
static lv_obj_t *s_home_btn = NULL;
static lv_obj_t *s_guess_l_lbl = NULL;
static lv_obj_t *s_guess_r_lbl = NULL;
static lv_obj_t *s_game_lbl = NULL;      /* score and time during a game */
static lv_obj_t *s_count_lbl = NULL;     /* 3, 2, 1 */
static lv_obj_t *s_pop_lbl = NULL;       /* +1 / -2 where it happened */
static lv_obj_t *s_toast_lbl = NULL;
static lv_obj_t *s_dlg_box = NULL;
static lv_obj_t *s_dlg_title = NULL;
static lv_obj_t *s_dlg_body = NULL;
static lv_obj_t *s_overlay = NULL;

static int64_t s_toast_until_ms = 0;
static int64_t s_dlg_until_ms = 0;
static bool    s_dlg_persist = false;
static int     s_misty_step = 0;
static int64_t s_misty_reply_at = 0;
static int     s_routine_slot = -1;
static int64_t s_routine_pause_until_ms = 0;
static int64_t s_routine_next_act_ms = 0;
static char    s_misty_reply_txt[96];

static int64_t s_timer_end_ms = 0;
static char    s_timer_name[48] = "";
static int64_t s_alarm_until_ms = 0, s_alarm_beep_ms = 0;
static int64_t s_alert_close_ms = 0;          /* an unattended alert closes itself */
static int64_t s_bed_ms = 0;                  /* when it fell asleep */
static int64_t s_go_ms = 0;                   /* a timed game starts moving at this moment */
static int64_t s_pop_ms = 0;
static int     s_pop_x = 0, s_pop_y = 0;
static uint8_t s_mg_hist[5];                  /* left/right game: 0 open, 1 right, 2 wrong */
static int64_t s_iris_ms = 0;                 /* scene change: the picture opens from the centre */
static int64_t s_gift_ms[8];                  /* friends hand out a present once per hour */
static int64_t s_levelup_ms = 0, s_note_ms = 0;  /* queued messages */
static char    s_note_txt[96];
static int64_t s_praise_ms = -600000;
static void  (*s_live_fn)(void) = NULL;       /* refreshes the open overlay 5x per second */
static lv_obj_t *s_live_lbl = NULL;
static lv_obj_t *s_shield = NULL;             /* swallows the touch that wakes the screen */

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* ================= NVS PERSISTENCE ================= */
static volatile bool s_save_dirty = false;

static void state_save(void) {
    s_save_dirty = true;
}

static void state_save_flush_now(void) {
    if (!s_save_dirty) return;
    togepi_hw_lock();
    s_save_dirty = false;
    save_state_t snap = g;
    togepi_hw_unlock();
    nvs_handle_t h;
    if (nvs_open("togepios", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "save_v2", &snap, sizeof(snap));
        nvs_commit(h);
        nvs_close(h);
    }
}
static void state_load(void) {
    nvs_handle_t h;
    if (nvs_open("togepios", NVS_READONLY, &h) != ESP_OK) return;
    save_state_t tmp = g;                      /* fields missing in an old save keep their defaults */
    size_t sz = 0;
    if (nvs_get_blob(h, "save_v2", NULL, &sz) == ESP_OK && sz >= offsetof(save_state_t, staryu_everstone) && sz <= sizeof(tmp)) {
        /* struct padding in the old layout may overlap new fields, so restore those defaults */
        if (nvs_get_blob(h, "save_v2", &tmp, &sz) == ESP_OK) {
            if (sz < sizeof(tmp)) {
                tmp.steps_today = 0; tmp.steps_yday = 0; tmp.season_month = 0;
                tmp.brightness = g.brightness; tmp.volume = g.volume; tmp.muted = 0;
                memset(&tmp.xp, 0, sizeof(tmp) - offsetof(save_state_t, xp));
            }
            g = tmp;
        }
    }
    nvs_close(h);
    if (g.stage < 1 || g.stage > 3) g.stage = 1;
    if (g.season > 3) g.season = 0;
    if (g.friend_idx > 4) g.friend_idx = 0;
    if (g.poops > 3) g.poops = 3;
    if (g.brightness < 10 || g.brightness > 100) g.brightness = 85;
    if (g.volume > 100) g.volume = 75;
}

static void apply_settings(void) {
    togepi_hw_set_volume(g.volume);
    togepi_hw_set_muted(g.muted != 0);
}

/* ================= SMALL STATE HELPERS ================= */
static const char *pet_name(void) { return g.stage == 2 ? "波克基古" : g.stage == 3 ? "波克基斯" : "波克比"; }
static void add_item(int k, int n) { g.items[k] = (uint8_t)(g.items[k] + n > 99 ? 99 : g.items[k] + n); }
/* Anything the owner asks for wakes a sleeping pet and turns the light on */
static void wake_pet(void) {
    if (s_in_bed) { s_px = ROOM_BED_X + 48; s_py = ROOM_BED_Y + 8; s_ptx = 198; s_pty = 334; }
    g.lights_off = 0;
    s_in_bed = false;
    s_want_bed = false;
}
static void go_room(void) {
    if (s_loc != LOC_ROOM) { s_px = 198; s_py = 334; s_ptx = 198; s_pty = 334; }
    s_loc = LOC_ROOM;
    s_mode = MODE_PET;
    s_bath = false;
    s_misty_reply_at = 0;
}
static bool clock_valid(struct tm *out) {
    time_t n = time(NULL);
    localtime_r(&n, out);
    return out->tm_year + 1900 >= 2026;
}

/* ================= BUDDY BOND, EVOLUTION & COMPANION HELPERS ================= */
static const char *resolve_friend_key(int fid) {
    if (fid == 2 && g.eevee_sylveon) return "sylveon";
    if (fid == 4 && g.staryu_starmie) return "starmie";
    return FRIEND_IDS[fid % 5];
}
static int resolve_friend_vh(int fid) {
    if (fid == 2 && g.eevee_sylveon) return 108;
    if (fid == 4 && g.staryu_starmie) return 114;
    return FRIEND_VH[fid % 5];
}
static const char *get_companion_key(int fid) {
    if (fid == 1 && g.buddy_bond[1] >= 80) return "pichu";
    if (fid == 2 && g.eevee_sylveon) return "eevee"; /* Sylveon + new baby Eevee! */
    if (fid == 0 && g.buddy_bond[0] >= 80) return "azurill";
    return NULL;
}
static int get_companion_vh(const char *ckey) {
    if (!ckey) return 0;
    if (strcmp(ckey, "pichu") == 0) return 56;
    if (strcmp(ckey, "eevee") == 0) return 62;
    return 46; /* azurill 0.2m */
}
static void show_toast(const char *txt, int ms);
static bool boost_buddy_bond(int fid, int delta) {
    if (fid < 0 || fid >= 5) return false;
    int prev = g.buddy_bond[fid];
    int next = prev + delta;
    if (next > 100) next = 100;
    g.buddy_bond[fid] = (uint8_t)next;
    bool unlocked = false;
    if (fid == 1 && prev < 80 && next >= 80) {
        togepi_hw_play_cry("pichu");
        show_toast("好感達 80%！皮丘加入皮卡丘了！", 3600);
        unlocked = true;
    } else if (fid == 0 && prev < 80 && next >= 80) {
        togepi_hw_play_cry("azurill");
        show_toast("好感達 80%！露力麗加入瑪力露了！", 3600);
        unlocked = true;
    } else if (fid == 4 && !g.staryu_starmie && next >= 80) {
        g.staryu_starmie = 1;
        togepi_hw_play_cry("starmie");
        show_toast("海星星進化成寶石海星了！", 3600);
        unlocked = true;
    }
    state_save();
    return unlocked;
}

/* ================= TEXT WRAPPING ================= */
static uint32_t utf8_at(const char *s, int *len) {
    const uint8_t *u = (const uint8_t *)s;
    if (u[0] < 0x80) { *len = 1; return u[0]; }
    int n = u[0] >= 0xF0 ? 4 : u[0] >= 0xE0 ? 3 : 2;
    uint32_t c = u[0] & (0x7F >> n);
    for (int i = 1; i < n; i++) {
        if ((u[i] & 0xC0) != 0x80) { *len = i; return ' '; }     /* damaged text: skip safely */
        c = (c << 6) | (u[i] & 0x3F);
    }
    *len = n;
    return c;
}
static bool char_in(const char *c, int len, const char *set) {
    char b[5] = {0};
    memcpy(b, c, (size_t)len);
    return strstr(set, b) != NULL;
}

/* Large type only when it has every character; otherwise sizes would mix within one sentence */
static const lv_font_t *pick_font(const char *txt) {
    while (*txt) {
        int len;
        uint32_t c = utf8_at(txt, &len);
        lv_font_glyph_dsc_t d;
        if (c > 127 && (!lv_font_get_glyph_dsc(&togepi_font_tc_20, &d, c, 0) || d.resolved_font != &togepi_font_tc_20)) return &togepi_font_tc_16;
        txt += len;
    }
    return &togepi_font_tc_20;
}

/* Breaks lines the way Chinese is set: no punctuation at the start of a line, no opening bracket at
 * the end, words and numbers stay whole. balance = lines of similar length, so no stray last character. */
static void wrap_text(char *dst, size_t cap, const char *src, const lv_font_t *font, int width, bool balance) {
    if (balance) {
        lv_point_t sz;
        lv_text_get_size(&sz, src, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x > width && !strchr(src, '\n')) {
            int lines = (sz.x + width - 1) / width;
            int even = sz.x / lines + 34;
            if (even < width) width = even;
        }
    }
    size_t o = 0;
    int x = 0;
    const char *p = src;
    while (*p && o + 1 < cap) {
        /* One unit that must not be split */
        const char *q = p;
        int w = 0, len;
        bool open = true, first = true;
        while (*q) {
            uint32_t c = utf8_at(q, &len);
            if (c == '\n') break;
            bool closing = c > 127 && char_in(q, len, "，。！？、；：」』）》】…～％");
            bool opening = c > 127 && char_in(q, len, "「『（《【");
            bool word = c > 32 && c < 127;
            bool prev_word = q > p && (uint8_t)q[-1] > 32 && (uint8_t)q[-1] < 127;
            if (!first && !closing && !open && !(word && prev_word)) break;
            w += lv_font_get_glyph_width(font, c, 0);
            open = opening;
            first = false;
            q += len;
        }
        if (*p == '\n') { dst[o++] = '\n'; p++; x = 0; continue; }
        if (x > 0 && x + w > width) {
            dst[o++] = '\n';
            x = 0;
            if (*p == ' ') { p++; continue; }
        }
        size_t n = (size_t)(q - p);
        if (o + n + 1 >= cap) break;
        memcpy(dst + o, p, n);
        o += n;
        x += w;
        p = q;
    }
    dst[o] = '\0';
}

/* ================= UI HELPERS ================= */
static void show_toast(const char *txt, int ms) {
    if (!s_toast_lbl) return;
    char wrapped[256];
    wrap_text(wrapped, sizeof(wrapped), txt, &togepi_font_tc_16, 238, true);
    lv_label_set_text(s_toast_lbl, wrapped);
    lv_obj_clear_flag(s_toast_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_toast_lbl);       /* menus are created later and would cover it */
    /* Default spot is y = -46. Step aside only for whatever is drawn there right now. */
    lv_obj_set_style_bg_opa(s_toast_lbl, s_overlay ? LV_OPA_COVER : LV_OPA_80, 0);
    bool dlg = s_dlg_box && !lv_obj_has_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
    if (s_mode >= MODE_MINI_BERRY) lv_obj_align(s_toast_lbl, LV_ALIGN_TOP_MID, 0, 104);
    else if (s_overlay) lv_obj_align(s_toast_lbl, LV_ALIGN_TOP_MID, 0, 32);   /* over the menu title, never over a button */
    else if (dlg) lv_obj_align(s_toast_lbl, LV_ALIGN_TOP_MID, 0, 152);
    else if (s_loc != LOC_ROOM) lv_obj_align(s_toast_lbl, LV_ALIGN_TOP_MID, 0, 58);   /* the ground belongs to the characters */
    else if (s_bath) lv_obj_align(s_toast_lbl, LV_ALIGN_BOTTOM_MID, 0, -64);
    else lv_obj_align(s_toast_lbl, LV_ALIGN_BOTTOM_MID, 0, -46);
    s_toast_until_ms = now_ms() + ms;
}

static void show_dialog(const char *speaker, const char *body, int ms, bool persist) {
    if (!s_dlg_box) return;
    if (s_toast_lbl) { lv_obj_add_flag(s_toast_lbl, LV_OBJ_FLAG_HIDDEN); s_toast_until_ms = 0; }
    char wrapped[256];
    wrap_text(wrapped, sizeof(wrapped), body, &togepi_font_tc_16, 272, true);
    lv_label_set_text(s_dlg_title, speaker);
    lv_label_set_text(s_dlg_body, wrapped);
    s_dlg_persist = persist;
    s_dlg_until_ms = persist ? INT64_MAX : (now_ms() + ms);
    if (!s_overlay) lv_obj_clear_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
}

static void hide_dialog(void) {
    s_dlg_persist = false;
    s_dlg_until_ms = 0;
    if (s_dlg_box) lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
}

static void voice_ui_closed(void);
static void close_overlay(void) {
    s_live_fn = NULL;
    s_live_lbl = NULL;
    s_alarm_until_ms = 0;
    s_alert_close_ms = 0;
    if (s_overlay) {
        lv_obj_t *old = s_overlay;
        s_overlay = NULL;
        lv_obj_add_flag(old, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(old, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_delete_async(old);
        voice_ui_closed();
    }
    if (s_dlg_box && (s_dlg_persist || now_ms() < s_dlg_until_ms)) {
        lv_obj_clear_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *make_overlay_shell(const char *title) {
    close_overlay();
    if (s_toast_lbl) { lv_obj_add_flag(s_toast_lbl, LV_OBJ_FLAG_HIDDEN); s_toast_until_ms = 0; }
    if (s_dlg_box) lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN); /* Zero overlap with Poké Center dialogue! */
    s_overlay = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_overlay, 466, 466);
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x0B1324), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_overlay, 0, 0);
    lv_obj_set_style_pad_all(s_overlay, 0, 0);   /* theme padding pushed every button off centre */
    lv_obj_set_style_radius(s_overlay, LV_RADIUS_CIRCLE, 0);
    lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hdr = lv_label_create(s_overlay);
    lv_label_set_text(hdr, title);
    lv_obj_set_style_text_color(hdr, lv_color_hex(0xFEF08A), 0);
    lv_obj_set_style_text_font(hdr, &togepi_font_tc_20, 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 32);
    return s_overlay;
}

static lv_obj_t *add_btn(lv_obj_t *parent, const char *txt, int x, int y, int w, int h, uint32_t bg, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = lv_btn_create(parent);
    lv_color_t c = lv_color_hex(bg);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, c, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, lv_color_lighten(c, LV_OPA_30), 0);
    lv_obj_set_style_bg_color(b, lv_color_darken(c, LV_OPA_40), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    /* Large type wherever it fits */
    lv_point_t sz;
    lv_text_get_size(&sz, txt, &togepi_font_tc_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_style_text_font(l, sz.x + 16 <= w ? &togepi_font_tc_20 : &togepi_font_tc_16, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *add_card(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_size(c, w, h);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_style_bg_color(c, lv_color_hex(bg), 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_radius(c, 16, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static lv_obj_t *add_live_label(lv_obj_t *ov, const lv_font_t *font, uint32_t color, int y) {
    lv_obj_t *l = lv_label_create(ov);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

/* Menu button with a picture on the left */
static lv_obj_t *add_icon_btn(lv_obj_t *ov, const char *sheet, int cell, const char *txt, int x, int y, uint32_t bg, lv_event_cb_t cb, int id) {
    bool two = strchr(txt, '\n') != NULL;
    lv_obj_t *b = add_btn(ov, txt, x < 233 ? 69 : 237, y, 160, two ? 76 : 62, bg, cb, (void *)(intptr_t)id);
    const lv_image_dsc_t *ic = tgfx_icon(sheet, cell, 40);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    lv_point_t sz;
    lv_text_get_size(&sz, txt, &togepi_font_tc_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_style_text_font(l, sz.x <= 98 ? &togepi_font_tc_20 : &togepi_font_tc_16, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, ic ? 23 : 0, 0);
    if (!ic) return b;
    lv_obj_t *im = lv_image_create(b);
    lv_image_set_src(im, ic);
    lv_obj_align(im, LV_ALIGN_LEFT_MID, 8, 0);
    return b;
}

static void on_close_btn(lv_event_t *e) {
    (void)e;
    togepi_hw_play_tone(680, 35);
    close_overlay();
}

static void on_go_home_btn(lv_event_t *e) {
    (void)e;
    togepi_hw_play_tone(780, 45);
    close_overlay();
    go_room();
    hide_dialog();
    show_toast("回到房間！", 2000);
}

/* Forward declarations of menus */
static void open_pet_dock(void);
static void open_feed_menu(void);
static void open_play_menu(void);
static void open_games_menu(void);
static void open_visit_menu(void);
static void open_buddy_menu(void);
static void open_buddy_bond_menu(void);
static void open_status_menu(void);
static void open_shop_menu(void);
static void open_launcher(void);
static void open_voice(void);
static void open_agenda(void);
static void open_timer_menu(void);
static void open_settings_menu(void);
static void do_feed(int k);
static void do_dock(int id);
static void do_ball(void);
static void do_praise(void);
static void do_sleep(void);
static void do_visit(int loc);
static void start_game(int id);
static void finish_game(int id, int score, int coins, const char *name);

static void clamp_floor(float *x, float *y) {
    if (s_loc == LOC_HOME_CERULEAN) {
        if (*y < 292) *y = 292;
        if (*y > 388) *y = 388;
        if (*x < 156) *x = 156;
        if (*x > 334) *x = 334;
    } else if (s_loc == LOC_HOME_MARILL || s_loc == LOC_HOME_PIKACHU || s_loc == LOC_MEADOW) {
        if (*y < 276) *y = 276;
        if (*y > 388) *y = 388;
        if (*x < 126) *x = 126;
        if (*x > 340) *x = 340;
    } else {
        if (*y < 268) *y = 268;
        if (*y > 386) *y = 386;
        if (*x < 130) *x = 130;
        if (*x > 336) *x = 336;
    }
}

/* ================= LEVELS, DAILY MISSIONS, ACHIEVEMENTS, GAME RECORDS ================= */
static uint16_t xp_need(void) { return (uint16_t)(20 + g.level * 10); }

static void add_xp(int n) {
    if (g.level >= 99) return;
    g.xp = (uint16_t)(g.xp + n);
    while (g.level < 99 && g.xp >= xp_need()) {
        g.xp = (uint16_t)(g.xp - xp_need());
        g.level++;
        g.coins += 30;
        s_levelup_ms = now_ms() + 1800;          /* shown after the message of the action itself */
    }
}

typedef enum { MI_FEED = 0, MI_BATH, MI_GAME, MI_VISIT, MI_PRAISE, MI_TALK, MI_BALL, MI_GIFT, MI_COUNT } mission_t;
static const struct { const char *name; uint8_t goal; } MISSIONS[MI_COUNT] = {
    { "餵牠吃東西", 2 }, { "幫牠洗澡", 1 }, { "玩小遊戲", 2 }, { "拜訪朋友", 1 },
    { "稱讚牠", 1 }, { "和語音助手聊天", 1 }, { "陪牠追球", 2 }, { "送禮給夥伴", 1 },
};

/* Three different missions a day, the same ones after a restart */
static void mission_ids(int out[3]) {
    uint32_t seed = g.steps_yday * 2654435761u + 12345u;
    int n = 0;
    while (n < 3) {
        seed = seed * 1103515245u + 12345u;
        int k = (int)((seed >> 16) % MI_COUNT);
        bool dup = false;
        for (int i = 0; i < n; i++) if (out[i] == k) dup = true;
        if (!dup) out[n++] = k;
    }
}

static void mission_event(mission_t what) {
    int id[3], done = 0;
    mission_ids(id);
    for (int i = 0; i < 3; i++) {
        if (id[i] == (int)what && g.mission[i] < MISSIONS[what].goal && ++g.mission[i] == MISSIONS[what].goal) {
            g.coins += 40;
            add_xp(10);
            s_note_ms = now_ms() + 1800;
            snprintf(s_note_txt, sizeof(s_note_txt), "任務完成：%s +40G！", MISSIONS[what].name);
        }
        if (g.mission[i] >= MISSIONS[id[i]].goal) done++;
    }
    if (done == 3 && !g.mission_bonus) {
        g.mission_bonus = 1;
        g.coins += 60;
        add_item(2, 1);
        if (g.missions_total < 65000) g.missions_total++;
        s_note_ms = now_ms() + 1800;
        snprintf(s_note_txt, sizeof(s_note_txt), "今日任務全完成！+60G、泡芙 x1！");
    }
    state_save();
}

static void open_missions(void) {
    lv_obj_t *ov = make_overlay_shell("今日任務");
    int id[3];
    mission_ids(id);
    for (int i = 0; i < 3; i++) {
        int goal = MISSIONS[id[i]].goal, now = g.mission[i] > goal ? goal : g.mission[i];
        lv_obj_t *c = add_card(ov, 73, 88 + i * 70, 320, 62, now >= goal ? 0x14532D : 0x1E293B);
        lv_obj_t *l = lv_label_create(c);
        lv_label_set_text(l, MISSIONS[id[i]].name);
        lv_obj_set_style_text_font(l, &togepi_font_tc_20, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0xF8FAFC), 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 18, 0);
        char b[24];
        if (now >= goal) snprintf(b, sizeof(b), LV_SYMBOL_OK " 完成");
        else snprintf(b, sizeof(b), "%d / %d", now, goal);
        lv_obj_t *r = lv_label_create(c);
        lv_label_set_text(r, b);
        lv_obj_set_style_text_font(r, &togepi_font_tc_16, 0);
        lv_obj_set_style_text_color(r, lv_color_hex(now >= goal ? 0x86EFAC : 0xFDE047), 0);
        lv_obj_align(r, LV_ALIGN_RIGHT_MID, -18, 0);
    }
    char b[96];
    lv_obj_t *t = add_live_label(ov, &togepi_font_tc_16, 0xCBD5E1, 306);
    snprintf(b, sizeof(b), "每項 40G，全完成再送 60G 和泡芙\n已連續照顧 %u 天", g.streak);
    lv_label_set_text(t, b);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

typedef struct { const char *name, *how; } ach_t;
static const ach_t ACH[12] = {
    { "初次進化", "進化一次" },          { "最終型態", "進化到最後階段" },
    { "等級 10", "升到 10 級" },          { "等級 30", "升到 30 級" },
    { "健走家", "累積走 10000 步" },      { "小富翁", "擁有 2000G" },
    { "七日之約", "連續照顧 7 天" },      { "任務達人", "全完成任務 10 天" },
    { "神準直覺", "左右猜 5 題全對" },    { "泡泡高手", "泡泡派對 25 分" },
    { "接果能手", "接樹果 25 分" },       { "最佳夥伴", "好感達到 255" },
};

static void check_achievements(void) {
    const bool ok[12] = { g.stage >= 2, g.stage >= 3, g.level >= 10, g.level >= 30, g.steps >= 10000, g.coins >= 2000,
                          g.streak >= 7, g.missions_total >= 10, g.best[1] >= 5, g.best[2] >= 25, g.best[0] >= 25, g.friendship >= 255 };
    for (int i = 0; i < 12; i++) {
        if (!ok[i] || (g.ach & (1u << i))) continue;
        g.ach |= (uint16_t)(1u << i);
        g.coins += 50;
        s_note_ms = now_ms();
        snprintf(s_note_txt, sizeof(s_note_txt), "獲得成就「%s」+50G！", ACH[i].name);
        togepi_hw_play_tone(1318, 160);
        state_save();
        return;                                   /* one message at a time */
    }
}

static void open_achievements(void) {
    int have = 0;
    for (int i = 0; i < 12; i++) if (g.ach & (1u << i)) have++;
    char ttl[32];
    snprintf(ttl, sizeof(ttl), "成就 %d/12", have);
    lv_obj_t *ov = make_overlay_shell(ttl);
    lv_obj_t *box = lv_obj_create(ov);
    lv_obj_set_size(box, 336, 290);
    lv_obj_set_pos(box, 65, 80);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    for (int i = 0; i < 12; i++) {
        bool got = g.ach & (1u << i);
        lv_obj_t *c = add_card(box, 4, i * 66, 316, 58, got ? 0x713F12 : 0x1E293B);
        lv_obj_t *m = lv_label_create(c);
        lv_label_set_text(m, got ? "★" : "☆");
        lv_obj_set_style_text_font(m, &togepi_font_tc_20, 0);
        lv_obj_set_style_text_color(m, lv_color_hex(got ? 0xFDE047 : 0x64748B), 0);
        lv_obj_align(m, LV_ALIGN_LEFT_MID, 14, 0);
        lv_obj_t *l = lv_label_create(c);
        lv_label_set_text(l, ACH[i].name);
        lv_obj_set_style_text_font(l, &togepi_font_tc_16, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(got ? 0xFFFFFF : 0xCBD5E1), 0);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 50, 5);
        lv_obj_t *h = lv_label_create(c);
        lv_label_set_text(h, ACH[i].how);
        lv_obj_set_style_text_font(h, &togepi_font_tc_16, 0);
        lv_obj_set_style_text_color(h, lv_color_hex(0x94A3B8), 0);
        lv_obj_align(h, LV_ALIGN_TOP_LEFT, 50, 29);
    }
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

/* Every mini-game ends here: reward, record, result card */
static int s_last_game = 0;
static void cb_again(lv_event_t *e) { (void)e; start_game(s_last_game); }

static void finish_game(int id, int score, int coins, const char *name) {
    bool record = score > g.best[id];
    if (record) { g.best[id] = (uint8_t)(score > 255 ? 255 : score); coins += 20; }
    g.coins += (uint32_t)coins;
    g.happy = (g.happy + 20 > 100) ? 100 : g.happy + 20;
    g.energy = g.energy > 14 ? g.energy - 4 : g.energy;
    add_xp(6 + (score > 20 ? 20 : score));
    s_mode = MODE_PET;
    s_last_game = id;
    s_last_act_ms = now_ms();
    s_routine_pause_until_ms = s_last_act_ms + 180000;
    togepi_hw_play_tone(record ? 1568 : 1318, 120);

    lv_obj_t *ov = make_overlay_shell(name);
    lv_obj_t *n = lv_label_create(ov);
    lv_label_set_text_fmt(n, "%d", score);
    lv_obj_set_style_text_font(n, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(n, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 112);
    char b[96];
    lv_obj_t *l = add_live_label(ov, &togepi_font_tc_20, record ? 0xFDE047 : 0x94A3B8, 176);
    if (record) snprintf(b, sizeof(b), "★ 新紀錄！★");
    else snprintf(b, sizeof(b), "最佳紀錄 %u", g.best[id]);
    lv_label_set_text(l, b);
    lv_obj_t *r = add_live_label(ov, &togepi_font_tc_20, 0x86EFAC, 222);
    snprintf(b, sizeof(b), "+%dG", coins);
    lv_label_set_text(r, b);
    add_btn(ov, "再玩一次", 98, 290, 130, 56, 0x15803D, cb_again, NULL);
    add_btn(ov, "回房間", 238, 290, 130, 56, 0x334155, on_close_btn, NULL);
    mission_event(MI_GAME);
}

/* ================= MISTY <-> TOGEPI 2-TURN CONVERSATION ================= */
static void talk_to_misty(void) {
    static const char *M_LINES[4] = {
        "波克比在道館玩得開心嗎？",
        "小心可達鴨又頭痛發作喔！",
        "你看海星星游得有多快！",
        "你是最可愛的蛋寶可夢了！"
    };
    static const char *T_LINES[4] = {
        "恰嘰ぷり！(開心地跳向小霞！)",
        "ぷり！(拉住小霞的手！)",
        "恰嘰恰嘰！(眼睛閃閃發亮！)",
        "恰嘰ぷり！(親密度 +12！)"
    };
    int idx = s_misty_step++ % 4;
    s_ptx = 166; s_pty = 336;
    s_pdir = 2;
    togepi_hw_play_tone(780, 45);
    show_dialog("小霞", M_LINES[idx], 2300, false);
    strncpy(s_misty_reply_txt, T_LINES[idx], sizeof(s_misty_reply_txt) - 1);
    s_misty_reply_at = now_ms() + 2100;
}

/* ================= MINI-GAME STARTERS ================= */
static void start_berry_game(void) {
    close_overlay();
    go_room(); wake_pet(); hide_dialog(); s_pose_until_ms = 0;
    s_mode = MODE_MINI_BERRY;
    s_mg_score = 0; s_mg_time = 24.0f; s_mg_px = 233; s_mg_tx = 233; s_drop_cnt = 0; s_mg_spawn_ms = 0;
    s_go_ms = now_ms() + 2100;
    togepi_hw_play_tone(880, 50);
    show_toast("左右滑動接果子，躲開電球！", 2100);
}

static void start_guess_game(void) {
    close_overlay();
    go_room(); wake_pet(); hide_dialog();
    s_mode = MODE_MINI_GUESS;
    s_mg_round = 1; s_mg_wins = 0; s_mg_phase = 0; s_mg_pick = -1;
    togepi_hw_play_tone(880, 50);
    memset(s_mg_hist, 0, sizeof(s_mg_hist));
    show_toast("猜猜會指左邊還是右邊？", 2400);
}

static void start_bubble_game(void) {
    close_overlay();
    go_room(); wake_pet(); hide_dialog();
    s_mode = MODE_MINI_BUBBLE;
    s_mg_score = 0; s_mg_time = 22.0f; s_drop_cnt = 0; s_mg_spawn_ms = 0;
    togepi_hw_play_cry("marill");
    s_go_ms = now_ms() + 2100;
    show_toast("點破泡泡，別點到電球！", 2100);
}

static void start_game(int id) {
    if (g.status == 2 || g.energy < 10) {
        close_overlay();
        show_toast(g.status == 2 ? "生病了，先治療再玩吧！" : "太累了，先睡一下再玩！", 2400);
        return;
    }
    if (id == 0) start_berry_game();
    else if (id == 1) start_guess_game();
    else start_bubble_game();
}

/* ================= MENU CALLBACKS ================= */
static void do_sleep(void) {
    close_overlay();
    go_room();
    hide_dialog();
    s_want_bed = true; s_food_item = -1; s_ball_on = false;
    togepi_hw_play_tone(520, 45);
    show_toast("回蛋床乖乖睡覺囉！", 2400);
}

static void do_dock(int id) {
    if (id == 0) open_feed_menu();
    else if (id == 1) {
        close_overlay(); go_room(); wake_pet(); hide_dialog();
        s_food_item = -1; s_ball_on = false;
        s_bath = true; s_bath_prog = 0;
        show_toast("在浴缸裡搓搓洗澎澎！", 3000);
    } else if (id == 2) {
        bool was_sick = (g.status == 2);
        close_overlay(); go_room(); wake_pet();
        s_loc = LOC_POKECENTER;
        s_food_item = -1; s_ball_on = false;
        if (was_sick) g.status = (g.clean < 32) ? 1 : 0;   /* the centre cures; dirt still needs a bath */
        g.energy = 100;
        s_pc_cnt = 2; s_pc_vis[0] = rand() % 4; s_pc_vis[1] = (s_pc_vis[0] + 1 + (rand() % 3)) % 4;
        togepi_hw_play_cry(STAGE_CRIES[g.stage]);
        show_dialog("喬伊小姐", was_sick ? "病都治好了！要記得好好照顧牠喔！" : "身體很健康，體力也補滿囉！", 6000, false);
        state_save();
    } else if (id == 3) open_play_menu();
    else if (id == 4) {
        close_overlay();
        if (s_loc == LOC_POKECENTER || s_bath) go_room();
        wake_pet(); hide_dialog();
        s_pose = 3; s_pose_until_ms = now_ms() + 1800;
        int roll = rand() % 5;
        if (roll == 0) { g.coins += 60; togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("揮指功：聚寶功！獲得 +60G！", 2800); }
        else if (roll == 1) { g.hunger = (g.hunger + 25 > 100) ? 100 : g.hunger + 25; togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("揮指功：祈願！飽食度 +25！", 2800); }
        else if (roll == 2 || roll == 3) {
            s_pball_start_ms = now_ms(); s_pball_popped = false;
            s_pball_sx = s_px; s_pball_sy = s_py - 26; s_pball_tx = 294; s_pball_ty = 338;
            s_summon_kind = (roll == 2) ? 1 : 2; /* 1=Jigglypuff, 2=Delibird */
            s_summon_until_ms = 0;
            togepi_hw_play_tone(640, 80);
            if (roll == 2) { g.happy = (g.happy + 25 > 100) ? 100 : g.happy + 25; show_toast("揮指功：召喚出胖丁唱歌！開心 +25！", 3200); }
            else { g.coins += 50; show_toast("揮指功：召喚出信使鳥送禮 +50G！", 3200); }
        }
        else {
            if (g.status < 1) g.status = 1;
            g.clean = 22; togepi_hw_play_tone(180, 120); show_toast("揮指功：大爆炸！全身髒兮兮快洗澡！", 2800); }
        state_save();
    } else if (id == 5) open_status_menu();
    else if (id == 6) open_shop_menu();
    else if (id == 7) do_sleep();
}

static void cb_dock(lv_event_t *e) {
    togepi_hw_play_tone(720, 35);
    do_dock((int)(intptr_t)lv_event_get_user_data(e));
}

static void do_feed(int k) {
    close_overlay();
    if (g.items[k] == 0) { show_toast("道具用完了！去商店補充吧。", 2400); return; }
    if (k == 3) { /* Potion */
        if (g.status != 2 && g.energy >= 95) { show_toast("現在很健康，不需要傷藥喔！", 2400); return; }
        g.items[3]--;
        if (g.status == 2) g.status = (g.clean < 32) ? 1 : 0;
        g.energy = (g.energy + 25 > 100) ? 100 : g.energy + 25;
        togepi_hw_play_tone(1046, 80); show_toast("使用傷藥！恢復健康與 +25 體力！", 2600); state_save(); return;
    }
    if (k < 3 && g.hunger >= 98) { show_toast("已經吃飽囉！樹果先幫你收起來。", 2400); return; }
    if (s_food_item >= 0) { show_toast("桌上的還沒吃完呢！", 2000); return; }
    g.items[k]--;
    go_room(); wake_pet(); hide_dialog(); s_ball_on = false;
    s_food_item = k; s_food_bites = 3; s_food_next_ms = now_ms() + 450;
    togepi_hw_play_tone(660, 40);
    show_toast("點心放桌上了！快去吃吧！", 2400);
    state_save();
}

static void cb_feed(lv_event_t *e) { do_feed((int)(intptr_t)lv_event_get_user_data(e)); }

static void do_ball(void) {
    close_overlay(); go_room(); wake_pet(); hide_dialog();
    if (g.status == 2 || g.energy < 15) { show_toast(g.status == 2 ? "生病了，先治療再玩吧！" : "太累了，先睡一下再玩！", 2400); return; }
    add_xp(3);
    mission_event(MI_BALL);
    s_ball_on = true; s_bx = 233; s_by = 320;
    s_bvx = 4.2f; s_bvy = 2.8f; s_ball_until_ms = now_ms() + 9000;
    g.happy = (g.happy + 6 > 100) ? 100 : g.happy + 6;
    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
    show_toast("追球去囉！", 2200);
    state_save();
}

static void cb_play(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 0) do_ball();
    else if (id == 1) open_games_menu();
    else if (id == 2) open_visit_menu();
    else if (id == 3) open_buddy_menu();
    else if (id == 4) open_buddy_bond_menu();
    else if (id == 5) open_missions();
}

static void cb_game(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    start_game(id);
}

static void do_visit(int loc) {
    close_overlay(); go_room(); wake_pet(); hide_dialog();
    s_food_item = -1; s_ball_on = false;
    s_loc = (location_t)loc;
    /* Walk in from the left; the host comes to say hello */
    s_px = 138; s_py = 366; s_ptx = 198; s_pty = 344;
    s_fx = 326; s_fy = 318; s_ftx = 276; s_fty = 340;
    s_cx = 338; s_cy = 312; s_ctx = 322; s_cty = 346;
    int64_t t = now_ms();
    bool gift = s_gift_ms[loc & 7] == 0 || t - s_gift_ms[loc & 7] > 3600000;
    if (gift) s_gift_ms[loc & 7] = t;
    mission_event(MI_VISIT);
    if (s_loc == LOC_HOME_MARILL) {
        togepi_hw_play_cry("marill");
        if (gift) { g.energy = (g.energy + 30 > 100) ? 100 : g.energy + 30; add_item(0, 1); }
        show_toast(gift ? "收到橙橙果，體力 +30！" : "歡迎再來玩！", 2800);
    } else if (s_loc == LOC_HOME_PIKACHU) {
        togepi_hw_play_cry("pikachu");
        if (gift) add_item(1, 1);
        show_toast(gift ? "收到文柚果 x1！" : "歡迎再來玩！", 2800);
    } else if (s_loc == LOC_HOME_CERULEAN) {
        talk_to_misty();
    } else if (s_loc == LOC_HOME_EEVEE) {
        togepi_hw_play_cry("eevee");
        if (gift) { add_item(2, 1); g.friendship = (g.friendship + 15 > 255) ? 255 : g.friendship + 15; }
        show_toast(gift ? "收到泡芙 x1！" : "歡迎再來玩！", 2800);
    }
    state_save();
}

static void cb_visit(lv_event_t *e) { do_visit((int)(intptr_t)lv_event_get_user_data(e)); }

static void cb_buddy(lv_event_t *e) {
    g.friend_idx = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    close_overlay(); go_room(); hide_dialog();
    s_fx = 330; s_fy = 278; s_ftx = 270; s_fty = 336;
    s_cx = 330; s_cy = 290; s_ctx = 312; s_cty = 340;
    togepi_hw_play_cry(resolve_friend_key(g.friend_idx));
    show_toast("新夥伴來房間一起玩了！", 2400);
    state_save();
}

static void do_praise(void) {
    close_overlay();
    wake_pet();
    int64_t t = now_ms();
    s_pose = 1; s_pose_until_ms = t + 1500;
    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
    if (t - s_praise_ms < 300000) { show_toast("剛剛才稱讚過，牠害羞了！", 2400); return; }
    s_praise_ms = t;
    add_xp(4);
    mission_event(MI_PRAISE);
    g.happy = (g.happy + 10 > 100) ? 100 : g.happy + 10;
    g.friendship = (g.friendship + 10 > 255) ? 255 : g.friendship + 10;
    show_toast("稱讚成功！好感和開心上升！", 2600);
    state_save();
}

static void cb_adopt(lv_event_t *e) {
    (void)e;
    /* New pet: coins, items and friends stay, the pet itself starts over */
    g.stage = 1; g.level = 1; g.xp = 0; g.friendship = 70;
    g.hunger = 80; g.happy = 80; g.clean = 95; g.energy = 90; g.status = 0; g.poops = 0; g.fav_found = 0;
    close_overlay(); go_room(); wake_pet();
    togepi_hw_play_cry("togepi");
    show_toast("新的波克比來報到了！", 2800);
    state_save();
}

static void cb_status(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 0) do_praise();
    else if (id == 1) { /* Evolve, or start over after the final stage */
        if (g.stage == 3) {
            lv_obj_t *ov = make_overlay_shell("領養新的波克比");
                    lv_obj_t *l = add_live_label(ov, &togepi_font_tc_20, 0xE2E8F0, 130);
            lv_label_set_text(l, "現在的波克基斯會離開，\n等級與好感重新開始。\n金幣和道具會保留。");
            add_btn(ov, "確定領養", 103, 270, 124, 52, 0xDC2626, cb_adopt, NULL);
            add_btn(ov, "先不要", 239, 270, 124, 52, 0x334155, on_close_btn, NULL);
            return;
        }
        if (g.stage == 1 && g.friendship < 200) {
            char m[80];
            snprintf(m, sizeof(m), "好感 200 才能進化（%u）", g.friendship);
            show_toast(m, 2800);
            return;
        }
        if (g.stage == 2 && g.items[4] == 0) { show_toast("需要光之石，商店有賣", 2400); return; }
        if (g.status == 2) { show_toast("生病了，先治好再進化吧！", 2400); return; }
        if (g.stage == 2) g.items[4]--;
        g.stage++;
        close_overlay(); go_room(); wake_pet(); hide_dialog();
        s_pose = 1; s_pose_until_ms = now_ms() + 3000;
        togepi_hw_play_cry(STAGE_CRIES[g.stage]);
        show_toast(g.stage == 2 ? "進化成波克基古了！" : "進化成波克基斯了！", 3000);
        state_save();
    } else if (id == 2) open_shop_menu();
    else if (id == 3) open_missions();
    else if (id == 4) open_achievements();
}

static void cb_shop(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    static const uint32_t PRICE[6] = { 20, 45, 60, 35, 100, 150 };
    if (g.coins < PRICE[k]) { show_toast("金幣不夠，去玩小遊戲吧", 2000); return; }
    if (g.items[k] >= 99) { show_toast("背包裝不下囉！", 2000); return; }
    g.coins -= PRICE[k]; add_item(k, 1);
    togepi_hw_play_tone(1318, 60); state_save();
    open_shop_menu();
}

static volatile bool s_care_call = false;

static bool s_doze = false;      /* put to sleep by hand: only a touch, a key, a timer, an event or a call wakes it */

static void screen_set(bool on) {
    if (on) s_doze = false;
    if (on == togepi_hw_display_is_on()) return;
    togepi_hw_display_on(on);
    if (s_shield) {
        if (on) lv_obj_add_flag(s_shield, LV_OBJ_FLAG_HIDDEN);
        else { lv_obj_clear_flag(s_shield, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(s_shield); }
    }
}

static void on_shield(lv_event_t *e) {
    (void)e;
    s_last_act_ms = now_ms();
    screen_set(true);
}

static void show_alert(const char *title, const char *sender, const char *body, const char *cry) {
    s_last_act_ms = now_ms();
    screen_set(true);
    if (cry) togepi_hw_play_cry(cry);
    if (s_mode == MODE_FLASHLIGHT) s_mode = MODE_PET;
    lv_obj_t *ov = make_overlay_shell(title);
    s_alert_close_ms = now_ms() + 25000;
    lv_obj_t *s_lbl = lv_label_create(ov);
    lv_label_set_text(s_lbl, sender);
    lv_obj_set_style_text_color(s_lbl, lv_color_hex(0x4ADE80), 0);
    lv_obj_set_style_text_font(s_lbl, pick_font(sender), 0);
    lv_label_set_long_mode(s_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_lbl, 340, 29);
    lv_obj_set_style_text_align(s_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_lbl, LV_ALIGN_TOP_MID, 0, 112);

    lv_obj_t *b_lbl = lv_label_create(ov);
    lv_label_set_long_mode(b_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_size(b_lbl, 372, 150);
    char wrapped[320];
    wrap_text(wrapped, sizeof(wrapped), body, pick_font(body), 360, true);
    lv_label_set_text(b_lbl, wrapped);
    lv_obj_set_style_text_color(b_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(b_lbl, pick_font(body), 0);
    lv_obj_set_style_text_align(b_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(b_lbl, LV_ALIGN_TOP_MID, 0, 162);

    add_btn(ov, "我知道了", 153, 356, 160, 48, 0xDC2626, on_close_btn, NULL);
}

static void cb_launcher(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id != 0) togepi_hw_play_tone(780, 40);
    if (id == 0) open_voice();
    else if (id == 1) open_agenda();
    else if (id == 2) open_timer_menu();
    else if (id == 3) { close_overlay(); s_mode = MODE_WATCH; }
    else if (id == 4) { close_overlay(); s_mode = MODE_FLASHLIGHT; }
    else if (id == 5) open_settings_menu();
    else if (id == 6) {
        g.muted = !g.muted;
        apply_settings();
        state_save();
        togepi_hw_play_tone(880, 80);              /* heard only when the sound is back on */
        open_launcher();
        show_toast(g.muted ? "已靜音" : "聲音已開啟", 1600);
    } else if (id == 7) {
        close_overlay();
        screen_set(false);
        s_doze = true;
    }
}

/* ================= MENU BUILDERS (CIRCULAR-SAFE 466x466) ================= */
static void open_pet_dock(void) {
    lv_obj_t *ov = make_overlay_shell("照顧選單");
    add_icon_btn(ov, "ui_icons", 0, "餵食",    78,  84, 0xC2410C, cb_dock, 0);
    add_icon_btn(ov, "ui_icons", 1, "洗澡",   238,  84, 0x0369A1, cb_dock, 1);
    add_icon_btn(ov, "ui_icons", 2, "治療",    78, 154, 0xBE185D, cb_dock, 2);
    add_icon_btn(ov, "ui_icons", 3, "玩耍",   238, 154, 0x15803D, cb_dock, 3);
    add_icon_btn(ov, "ui_icons", 4, "揮指功",  78, 224, 0x6D28D9, cb_dock, 4);
    add_icon_btn(ov, "ui_icons", 5, "狀態",   238, 224, 0xB91C1C, cb_dock, 5);
    add_icon_btn(ov, "ui_icons", 6, "商店",    78, 294, 0x1D4ED8, cb_dock, 6);
    add_icon_btn(ov, "ui_icons", 7, "睡覺",   238, 294, 0x3730A3, cb_dock, 7);
    if (s_loc != LOC_ROOM || s_bath) {
        add_btn(ov, "回房間", 163, 382, 140, 46, 0xDC2626, on_go_home_btn, NULL);
    } else {
        add_btn(ov, LV_SYMBOL_CLOSE " 關閉", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
    }
}

static void open_feed_menu(void) {
    lv_obj_t *ov = make_overlay_shell("樹果與道具");
    static const struct { const char *name, *sheet; uint8_t cell, item; uint32_t col; } F[5] = {
        { "橙橙果", "items", 0, 0, 0x0369A1 }, { "文柚果", "items", 1, 1, 0xA16207 }, { "泡芙", "items", 2, 2, 0xBE185D },
        { "糖果", "events", 2, 5, 0x6D28D9 },  { "傷藥", "items", 3, 3, 0x047857 },
    };
    char b[40];
    for (int i = 0; i < 5; i++) {
        snprintf(b, sizeof(b), "%s\nx%u", F[i].name, g.items[F[i].item]);
        add_icon_btn(ov, F[i].sheet, F[i].cell, b, i % 2 ? 237 : 69, 92 + (i / 2) * 86, F[i].col, cb_feed, F[i].item);
    }
    add_icon_btn(ov, "ui_icons", 6, "去商店\n補貨", 237, 264, 0x334155, cb_dock, 6);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void open_play_menu(void) {
    lv_obj_t *ov = make_overlay_shell("玩耍與夥伴");
    add_icon_btn(ov, "fx_toys", 0, "丟球",       69, 106, 0xB45309, cb_play, 0);
    add_icon_btn(ov, "ui_icons", 3, "小遊戲",   237, 106, 0x15803D, cb_play, 1);
    add_icon_btn(ov, "app_icons", 6, "拜訪",     69, 186, 0x0369A1, cb_play, 2);
    add_icon_btn(ov, "fx_toys", 1, "邀請",      237, 186, 0xBE185D, cb_play, 3);
    add_icon_btn(ov, "tama_care", 3, "送禮",     69, 266, 0x6D28D9, cb_play, 4);
    add_icon_btn(ov, "tama_care", 2, "任務",    237, 266, 0x1D4ED8, cb_play, 5);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void open_games_menu(void) {
    lv_obj_t *ov = make_overlay_shell("小遊戲");
    static const struct { const char *name; uint32_t col; const char *unit; } G[3] = {
        { "接樹果", 0x15803D, "分" }, { "左右猜", 0xB45309, "勝" }, { "泡泡派對", 0x0369A1, "分" },
    };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = add_btn(ov, G[i].name, 68, 116 + i * 80, 330, 66, G[i].col, cb_game, (void *)(intptr_t)i);
        lv_obj_align(lv_obj_get_child(b, 0), LV_ALIGN_LEFT_MID, 22, 0);
        lv_obj_t *r = lv_label_create(b);
        if (g.best[i]) lv_label_set_text_fmt(r, "最佳 %u %s", g.best[i], G[i].unit);
        else lv_label_set_text(r, "還沒玩過");
        lv_obj_set_style_text_font(r, &togepi_font_tc_16, 0);
        lv_obj_set_style_text_color(r, lv_color_hex(0xFDE68A), 0);
        lv_obj_align(r, LV_ALIGN_RIGHT_MID, -20, 0);
    }
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void open_visit_menu(void) {
    lv_obj_t *ov = make_overlay_shell("拜訪好友的家");
    static const struct { const char *name; uint8_t loc, fid; uint32_t col; } V[4] = {
        { "瑪力露小屋", LOC_HOME_MARILL, 0, 0x0E7490 }, { "皮卡丘的家", LOC_HOME_PIKACHU, 1, 0xA16207 },
        { "華藍道館", LOC_HOME_CERULEAN, 3, 0x0369A1 }, { "伊布花房", LOC_HOME_EEVEE, 2, 0xBE185D },
    };
    int64_t t = now_ms();
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = add_btn(ov, V[i].name, i % 2 ? 237 : 69, 100 + (i / 2) * 128, 160, 116, V[i].col, cb_visit, (void *)(intptr_t)V[i].loc);
        lv_obj_align(lv_obj_get_child(b, 0), LV_ALIGN_CENTER, 0, -18);
        int64_t last = s_gift_ms[V[i].loc & 7];
        bool gift = V[i].loc != LOC_HOME_CERULEAN && (last == 0 || t - last > 3600000);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text_fmt(l, "♥ %u%%%s", g.buddy_bond[V[i].fid], gift ? "  有禮物" : "");
        lv_obj_set_style_text_font(l, &togepi_font_tc_16, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(gift ? 0xFDE68A : 0xE2E8F0), 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 20);
    }
    add_btn(ov, "回房間", 163, 382, 140, 46, 0xDC2626, on_go_home_btn, NULL);
}


static void cb_bond_act(lv_event_t *e) {
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    bool gift = (code == 10 || code == 12 || code == 13 || code == 15);
    if (gift && g.items[2] == 0) { show_toast("送禮需要泡芙，商店有賣", 2600); return; }
    if (code == 10) { /* Eevee: a gift raises the bond; it evolves at 80% unless it holds an Everstone */
        g.items[2]--;
        mission_event(MI_GIFT);
        boost_buddy_bond(2, 15);
        if (!g.eevee_sylveon && g.buddy_bond[2] >= 80) {
            g.eevee_sylveon = 1;
            state_save();
            do_visit(LOC_HOME_EEVEE);
            togepi_hw_play_cry("sylveon");
            show_toast("伊布進化成仙子伊布，新伊布也來了！", 3400);
        } else {
            togepi_hw_play_cry(resolve_friend_key(2));
            open_buddy_bond_menu();
            show_toast("好感上升！", 1800);
        }
        return;
    }
    if (code == 12) { /* Gift Pikachu (+20 -> Pichu) */
        g.items[2]--;
        mission_event(MI_GIFT);
        if (boost_buddy_bond(1, 20)) { do_visit(LOC_HOME_PIKACHU); show_toast("好感達 80%！皮丘加入皮卡丘了！", 3600); }
        else { togepi_hw_play_cry("pikachu"); open_buddy_bond_menu(); }
        return;
    }
    if (code == 13) { /* Gift Staryu (+20 -> Starmie) or toggle */
        g.items[2]--;
        mission_event(MI_GIFT);
        if (boost_buddy_bond(4, 20)) {
            do_visit(LOC_HOME_CERULEAN);
            s_misty_reply_at = 0; hide_dialog();
            show_toast("海星星進化成寶石海星了！", 3600);
        } else {
            togepi_hw_play_cry(resolve_friend_key(4)); open_buddy_bond_menu();
            show_toast("好感上升！", 1800);
        }
        return;
    }
    if (code == 15) { /* Gift Marill (+20 -> Azurill) */
        g.items[2]--;
        mission_event(MI_GIFT);
        if (boost_buddy_bond(0, 20)) { do_visit(LOC_HOME_MARILL); show_toast("好感達 80%！露力麗加入瑪力露了！", 3600); }
        else { togepi_hw_play_cry("marill"); open_buddy_bond_menu(); }
        return;
    }
    if (code == 99) open_buddy_bond_menu();
}

static void open_buddy_bond_menu(void) {
    lv_obj_t *ov = make_overlay_shell("送泡芙給夥伴");
    char b1[64], b2[64], b3[64], b4[64];
    snprintf(b1, sizeof(b1), g.eevee_sylveon ? "仙子伊布 %d%%" : "伊布 %d%% → 進化", g.buddy_bond[2]);
    snprintf(b2, sizeof(b2), g.buddy_bond[1] >= 80 ? "皮卡丘 %d%%" : "皮卡丘 %d%% → 皮丘", g.buddy_bond[1]);
    snprintf(b3, sizeof(b3), g.staryu_starmie ? "寶石海星 %d%%" : "海星星 %d%% → 進化", g.buddy_bond[4]);
    snprintf(b4, sizeof(b4), g.buddy_bond[0] >= 80 ? "瑪力露 %d%%" : "瑪力露 %d%% → 露力麗", g.buddy_bond[0]);
    add_btn(ov, b1, 73,  92, 320, 60, 0xBE185D, cb_bond_act, (void *)10);
    add_btn(ov, b2, 73, 162, 320, 60, 0xA16207, cb_bond_act, (void *)12);
    add_btn(ov, b3, 73, 232, 320, 60, 0x6D28D9, cb_bond_act, (void *)13);
    add_btn(ov, b4, 73, 302, 320, 60, 0x0E7490, cb_bond_act, (void *)15);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void open_buddy_menu(void) {
    lv_obj_t *ov = make_overlay_shell("邀請夥伴來玩");
    add_btn(ov, g.buddy_bond[0] >= 80 ? "瑪力露\n＋露力麗" : "瑪力露",    69, 104, 160, 72, 0x0284C7, cb_buddy, (void *)0);
    add_btn(ov, g.buddy_bond[1] >= 80 ? "皮卡丘\n＋皮丘" : "皮卡丘",  237, 104, 160, 72, 0xCA8A04, cb_buddy, (void *)1);
    add_btn(ov, g.eevee_sylveon ? "仙子伊布\n＋伊布" : "伊布",           69, 190, 160, 72, 0xDB2777, cb_buddy, (void *)2);
    add_btn(ov, "可達鴨",                                         237, 190, 160, 72, 0xA16207, cb_buddy, (void *)3);
    add_btn(ov, g.staryu_starmie ? "寶石海星" : "海星星",            69, 276, 160, 72, 0x7C3AED, cb_buddy, (void *)4);
    add_btn(ov, "送禮",                                      237, 276, 160, 72, 0xEC4899, cb_bond_act, (void *)99);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void add_stat_bar(lv_obj_t *parent, const char *lbl, int val, uint32_t col_hex, int y) {
    lv_obj_t *t = lv_label_create(parent);
    lv_label_set_text(t, lbl);
    lv_obj_set_style_text_color(t, lv_color_hex(0xE2E8F0), 0);
    lv_obj_set_style_text_font(t, &togepi_font_tc_16, 0);
    lv_obj_set_pos(t, 76, y - 2);

    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_size(bar, 190, 12);
    lv_obj_set_pos(bar, 148, y + 1);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, val, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x334155), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(col_hex), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 6, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 6, LV_PART_INDICATOR);

    char pbuf[10];
    snprintf(pbuf, sizeof(pbuf), "%d%%", val);
    lv_obj_t *p = lv_label_create(parent);
    lv_label_set_text(p, pbuf);
    lv_obj_set_style_text_color(p, lv_color_hex(0xCBD5E1), 0);
    lv_obj_set_style_text_font(p, &togepi_font_tc_16, 0);
    lv_obj_set_pos(p, 346, y - 2);
}

static void open_status_menu(void) {
    lv_obj_t *ov = make_overlay_shell(pet_name());

    const char *cond_txt = "健康又開心";
    uint32_t cond_col = 0x16A34A;
    if (g.status == 2)      { cond_txt = "生病了！快用傷藥"; cond_col = 0xE11D48; }
    else if (g.poops > 0)   { cond_txt = "房間有便便！快掃"; cond_col = 0xD97706; }
    else if (g.status == 1 || g.clean < 35) { cond_txt = "髒兮兮！該洗澡囉"; cond_col = 0x0284C7; }
    else if (g.hunger < 25) { cond_txt = "肚子餓了！想吃東西";  cond_col = 0xEA580C; }
    else if (g.energy < 25) { cond_txt = "想睡覺了！回蛋床";  cond_col = 0x4F46E5; }

    lv_obj_t *badge = lv_label_create(ov);
    lv_label_set_text(badge, cond_txt);
    lv_obj_set_style_bg_color(badge, lv_color_hex(cond_col), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, 12, 0);
    lv_obj_set_style_pad_hor(badge, 12, 0);
    lv_obj_set_style_pad_ver(badge, 3, 0);
    lv_obj_set_style_text_color(badge, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(badge, &togepi_font_tc_16, 0);
    lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 74);

    add_stat_bar(ov, "飽食", g.hunger, 0xFB923C, 112);
    add_stat_bar(ov, "開心",  g.happy,  0xF472B6, 138);
    add_stat_bar(ov, "清潔",  g.clean,  0x38BDF8, 164);
    add_stat_bar(ov, "體力", g.energy, 0x4ADE80, 190);

    char meta[160];
    snprintf(meta, sizeof(meta), "好感 %u / 255｜愛吃%s",
             g.friendship, g.fav_found ? "文柚果" : "？");
    lv_obj_t *ml = lv_label_create(ov);
    lv_label_set_text(ml, meta);
    lv_obj_set_style_text_color(ml, lv_color_hex(0xFEF08A), 0);
    lv_obj_set_style_text_font(ml, &togepi_font_tc_16, 0);
    lv_obj_align(ml, LV_ALIGN_TOP_MID, 0, 244);
    char lv_txt[16];
    snprintf(lv_txt, sizeof(lv_txt), "Lv.%u", g.level);
    add_stat_bar(ov, lv_txt, g.xp * 100 / xp_need(), 0xFDE047, 216);

    add_btn(ov, "稱讚", 83, 274, 145, 46, 0x15803D, cb_status, (void *)0);
    add_btn(ov, g.stage == 3 ? "領養" : "進化", 238, 274, 145, 46, 0xB45309, cb_status, (void *)1);
    add_btn(ov, "任務", 83, 328, 145, 46, 0x1D4ED8, cb_status, (void *)3);
    add_btn(ov, "成就", 238, 328, 145, 46, 0x7E22CE, cb_status, (void *)4);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void open_shop_menu(void) {
    char ttl[64];
    snprintf(ttl, sizeof(ttl), "商店  %luG", (unsigned long)g.coins);
    lv_obj_t *ov = make_overlay_shell(ttl);
    static const struct { const char *name, *sheet; uint8_t cell; uint32_t col; } S[6] = {
        { "橙橙果\n20G", "items", 0, 0x0369A1 }, { "文柚果\n45G", "items", 1, 0xA16207 }, { "泡芙\n60G", "items", 2, 0xBE185D },
        { "傷藥\n35G", "items", 3, 0x047857 },   { "光之石\n100G", "items", 4, 0x6D28D9 }, { "糖果\n150G", "events", 2, 0x9D174D },
    };
    for (int i = 0; i < 6; i++) add_icon_btn(ov, S[i].sheet, S[i].cell, S[i].name, i % 2 ? 237 : 69, 92 + (i / 2) * 86, S[i].col, cb_shop, i);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}


/* ================= VOICE ASSISTANT SCREEN ================= */
static bool     s_voice_ui = false;
static lv_obj_t *s_v_state = NULL, *s_v_heard = NULL, *s_v_reply = NULL, *s_v_btn = NULL, *s_v_btn_lbl = NULL;
static voice_cmd_t s_vcmd;            /* scene command, runs after the answer has been spoken */
static bool     s_vcmd_wait = false;
static int64_t  s_v_done_ms = 0;
static int      s_v_shown = -1;
static float    s_v_bars[9];

static void voice_listen(void) {
    char ctx[240];
    snprintf(ctx, sizeof(ctx), "名字%s，等級%u，飽食%u，開心%u，清潔%u，體力%u，%s%s%s，今天走了%lu步",
             pet_name(), g.level, g.hunger, g.happy, g.clean, g.energy,
             s_in_bed ? "正在睡覺" : "醒著", g.status == 2 ? "，生病了" : g.status == 1 ? "，髒兮兮" : "",
             g.poops ? "，房間有便便" : "", (unsigned long)g.steps_today);
    s_v_shown = -1;
    s_v_done_ms = 0;
    togepi_voice_start(ctx);
}

static void on_voice_main(lv_event_t *e) {
    (void)e;
    voice_info_t v;
    togepi_voice_get(&v);
    if (v.state == VOICE_LISTENING) togepi_voice_finish();
    else if (v.state != VOICE_THINKING) voice_listen();
}

static void open_voice(void) {
    if (s_voice_ui) return;
    lv_obj_t *ov = make_overlay_shell("");
    lv_obj_set_style_bg_opa(ov, LV_OPA_TRANSP, 0);      /* the canvas below draws the animated scene */
    s_mode = MODE_PET;
    s_voice_ui = true;
    s_vcmd_wait = false;

    s_v_state = lv_label_create(ov);
    lv_obj_set_style_text_font(s_v_state, &togepi_font_tc_20, 0);
    lv_obj_align(s_v_state, LV_ALIGN_TOP_MID, 0, 202);

    s_v_heard = lv_label_create(ov);
    lv_label_set_long_mode(s_v_heard, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_v_heard, 340, 23);
    lv_obj_set_style_text_align(s_v_heard, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_v_heard, lv_color_hex(0x94A3B8), 0);
    lv_obj_set_style_text_font(s_v_heard, &togepi_font_tc_16, 0);
    lv_obj_align(s_v_heard, LV_ALIGN_TOP_MID, 0, 234);

    s_v_reply = lv_label_create(ov);
    lv_label_set_long_mode(s_v_reply, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_v_reply, 380, 106);
    lv_obj_set_style_text_align(s_v_reply, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_v_reply, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(s_v_reply, &togepi_font_tc_16, 0);
    lv_obj_align(s_v_reply, LV_ALIGN_TOP_MID, 0, 260);

    s_v_btn = add_btn(ov, "說完了", 112, 370, 118, 46, 0x0284C7, on_voice_main, NULL);
    s_v_btn_lbl = lv_obj_get_child(s_v_btn, 0);
    add_btn(ov, "關閉", 236, 370, 118, 46, 0x334155, on_close_btn, NULL);
    voice_listen();
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int parse_level(const char *arg, int now, int lo, int hi) {
    if (strcmp(arg, "up") == 0) return clampi(now + 20, lo, hi);
    if (strcmp(arg, "down") == 0) return clampi(now - 20, lo, hi);
    return arg[0] ? clampi(atoi(arg), lo, hi) : now;
}

static void start_timer(int secs, const char *name) {
    secs = clampi(secs, 1, 86400);
    s_timer_end_ms = now_ms() + (int64_t)secs * 1000;
    snprintf(s_timer_name, sizeof(s_timer_name), "%s", name && name[0] ? name : "計時器");
}

/* Settings and timers apply at once. Returns false for commands that change the scene. */
static bool voice_cmd_instant(const voice_cmd_t *c) {
    if (strcmp(c->name, "timer") == 0) {
        const char *bar = strchr(c->arg, '|');
        int secs = atoi(c->arg);
        if (secs > 0) start_timer(secs, bar ? bar + 1 : "");
    } else if (strcmp(c->name, "cancel_timer") == 0) {
        s_timer_end_ms = 0;
    } else if (strcmp(c->name, "volume") == 0) {
        g.volume = (uint8_t)parse_level(c->arg, g.volume, 0, 100);
        g.muted = (g.volume == 0);
        apply_settings();
    } else if (strcmp(c->name, "brightness") == 0) {
        g.brightness = (uint8_t)parse_level(c->arg, g.brightness, 10, 100);
        apply_settings();
    } else {
        return false;
    }
    state_save();
    return true;
}

static void voice_cmd_scene(const voice_cmd_t *c) {
    const char *n = c->name, *a = c->arg;
    if (strcmp(n, "feed") == 0) do_feed(strcmp(a, "sitrus") == 0 ? 1 : strcmp(a, "puff") == 0 ? 2 : 0);
    else if (strcmp(n, "bath") == 0) do_dock(1);
    else if (strcmp(n, "heal") == 0) do_dock(2);
    else if (strcmp(n, "play_ball") == 0) do_ball();
    else if (strcmp(n, "praise") == 0) do_praise();
    else if (strcmp(n, "sleep") == 0) do_sleep();
    else if (strcmp(n, "wake") == 0) { go_room(); wake_pet(); show_toast("起床囉！", 2200); }
    else if (strcmp(n, "room") == 0) { go_room(); show_toast("回到房間！", 2000); }
    else if (strcmp(n, "visit") == 0)
        do_visit(strcmp(a, "pikachu") == 0 ? LOC_HOME_PIKACHU : strcmp(a, "gym") == 0 ? LOC_HOME_CERULEAN :
                 strcmp(a, "eevee") == 0 ? LOC_HOME_EEVEE : LOC_HOME_MARILL);
    else if (strcmp(n, "game") == 0) start_game(strcmp(a, "guess") == 0 ? 1 : strcmp(a, "bubble") == 0 ? 2 : 0);
    else if (strcmp(n, "flashlight") == 0) s_mode = MODE_FLASHLIGHT;
    else if (strcmp(n, "clock") == 0) s_mode = MODE_WATCH;
    else if (strcmp(n, "agenda") == 0) open_agenda();
    else if (strcmp(n, "mute") == 0) { g.muted = 1; apply_settings(); state_save(); show_toast("已靜音", 2000); }
}

static void voice_tick(int64_t t) {
    voice_info_t v;
    togepi_voice_get(&v);
    s_last_act_ms = t;

    voice_cmd_t c;
    if (togepi_voice_take_cmd(&c) && !voice_cmd_instant(&c)) { s_vcmd = c; s_vcmd_wait = true; }

    int key = v.state * 8 + (v.speech_heard ? 1 : 0) + (v.reply[0] ? 2 : 0);
    if (key != s_v_shown) {
        s_v_shown = key;
        static const char *TITLE[6] = { "", "請說話…", "思考中…", "回答中", "還想聊什麼？", "出了點問題" };
        static const uint32_t COL[6] = { 0xFFFFFF, 0x38BDF8, 0xFACC15, 0x4ADE80, 0xF1F5F9, 0xFB923C };
        const char *title = (v.state == VOICE_LISTENING && v.speech_heard) ? "我在聽…" : TITLE[v.state];
        lv_label_set_text(s_v_state, title);
        lv_obj_set_style_text_color(s_v_state, lv_color_hex(COL[v.state]), 0);
        char h[180];
        snprintf(h, sizeof(h), v.heard[0] ? "「%s」" : "%s", v.heard);
        lv_label_set_text(s_v_heard, h);
        static char wrapped[480];
        lv_point_t sz;
        lv_text_get_size(&sz, v.reply, &togepi_font_tc_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        const lv_font_t *f = sz.x < 980 ? pick_font(v.reply) : &togepi_font_tc_16;      /* short answers in large type */
        wrap_text(wrapped, sizeof(wrapped), v.reply, f, 366, true);
        lv_obj_set_style_text_font(s_v_reply, f, 0);
        lv_label_set_text(s_v_reply, v.reply[0] ? wrapped : v.state == VOICE_LISTENING ? "可以問天氣、行程，\n或說「五分鐘後提醒我」" : "");
        lv_obj_set_style_text_color(s_v_reply, lv_color_hex(v.reply[0] ? 0xFFFFFF : 0x64748B), 0);
        lv_label_set_text(s_v_btn_lbl, v.state == VOICE_LISTENING ? "說完了" : v.state == VOICE_SPEAKING ? "插話" : "再說一次");
        if (v.state == VOICE_THINKING) lv_obj_add_state(s_v_btn, LV_STATE_DISABLED);
        else lv_obj_clear_state(s_v_btn, LV_STATE_DISABLED);
    }
    if (v.state == VOICE_DONE) {
        if (!s_v_done_ms) { s_v_done_ms = t; mission_event(MI_TALK); }
        /* Muted: no speech, so leave time to read before the scene changes */
        int64_t wait = togepi_hw_is_muted() ? 3500 : 700;
        if (s_vcmd_wait && t - s_v_done_ms > wait) { close_overlay(); return; }
        if (!s_vcmd_wait && v.follow_up && t - s_v_done_ms > wait) { voice_listen(); return; }
        if (t - s_v_done_ms > 25000) { close_overlay(); return; }
    } else if (v.state == VOICE_ERROR) {
        if (!s_v_done_ms) s_v_done_ms = t;
        if (t - s_v_done_ms > 25000) { close_overlay(); return; }
    }

    /* Animated scene */
    static const uint8_t CELL[6] = { 0, 1, 0, 3, 3, 2 };
    tgfx_clear(tgfx_rgb565(9, 14, 28));
    uint16_t ring = v.state == VOICE_LISTENING ? tgfx_rgb565(56, 189, 248) : v.state == VOICE_THINKING ? tgfx_rgb565(250, 204, 21) :
                    v.state == VOICE_ERROR ? tgfx_rgb565(251, 146, 60) : tgfx_rgb565(74, 222, 128);
    if (v.state == VOICE_THINKING) {
        float a = fmodf(t * 0.004f, 6.2832f);
        tgfx_draw_arc_rim(a, a + 1.6f, 1.0f, ring);
        tgfx_draw_arc_rim(a + 3.14f, a + 4.74f, 1.0f, ring);
    } else {
        tgfx_draw_arc_rim(-1.5708f, 4.7124f, v.state == VOICE_LISTENING ? 0.12f + v.level * 0.0088f : 1.0f, ring);
    }
    int cell = CELL[v.state];
    if (v.state == VOICE_SPEAKING) cell = (t / 220) % 2 ? 3 : 0;
    int bob = v.state == VOICE_SPEAKING ? (int)(fabsf(sinf(t * 0.012f)) * 5) : (int)(sinf(t * 0.004f) * 3) + 3;
    tgfx_blit_grounded("rotom_dex", cell % 2, cell / 2, 233, 160, 112, false, bob, false, NULL);
    if (v.state == VOICE_LISTENING || v.state == VOICE_SPEAKING) {
        for (int i = 0; i < 9; i++) {
            float w = 1.0f - fabsf((float)i - 4.0f) * 0.17f;
            float amp = v.state == VOICE_LISTENING ? v.level / 100.0f : 0.35f + 0.3f * sinf(t * 0.011f + i * 1.3f);
            float target = 4.0f + 24.0f * w * amp * (0.7f + 0.3f * sinf(t * 0.02f + i * 2.1f));
            s_v_bars[i] += (target - s_v_bars[i]) * 0.45f;
            int h = (int)s_v_bars[i];
            tgfx_fill_rect_alpha(233 - 58 + i * 13, 182 - h / 2, 8, h, 56, 189, 248, 235);
        }
    }
    lv_obj_invalidate(s_canvas);
}

/* ================= AGENDA ================= */
static void agenda_refresh(void) {
    static agenda_t a;
    static char txt[1500];
    togepi_agenda_get(&a);
    int n = 0;
#define ADD(...) do { if (n < (int)sizeof(txt)) n += snprintf(txt + n, sizeof(txt) - n, __VA_ARGS__); } while (0)
    if (a.valid) {
        ADD("【行程】\n");
        if (!a.n_events) ADD("兩天內沒有行程\n");
        for (int i = 0; i < a.n_events; i++) ADD("%s %s\n", a.events[i].when, a.events[i].title);
        ADD("\n【待辦】\n");
        if (!a.n_tasks) ADD("都完成了！\n");
        for (int i = 0; i < a.n_tasks; i++) ADD("・%s\n", a.tasks[i]);
        ADD("\n【未讀信件】\n");
        if (!a.n_mails) ADD("沒有未讀信件\n");
        for (int i = 0; i < a.n_mails; i++) ADD("%s：%s\n", a.mails[i].from, a.mails[i].text);
    }
    ADD("\n%s", a.syncing ? "同步中…" : a.status);
#undef ADD
    if (strcmp(lv_label_get_text(s_live_lbl), txt) != 0) lv_label_set_text(s_live_lbl, txt);
}

static void open_agenda(void) {
    lv_obj_t *ov = make_overlay_shell("今日行程");
    lv_obj_t *box = lv_obj_create(ov);
    lv_obj_set_size(box, 350, 286);
    lv_obj_set_pos(box, 58, 78);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 6, 0);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    s_live_lbl = lv_label_create(box);
    lv_label_set_long_mode(s_live_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_live_lbl, 330);
    lv_obj_set_style_text_color(s_live_lbl, lv_color_hex(0xE2E8F0), 0);
    lv_obj_set_style_text_font(s_live_lbl, &togepi_font_tc_16, 0);
    lv_label_set_text(s_live_lbl, "");
    s_live_fn = agenda_refresh;
    togepi_cloud_post(CLOUD_JOB_SYNC);
    agenda_refresh();
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

/* ================= TIMER ================= */
static void timer_refresh(void) {
    char b[80];
    if (s_timer_end_ms) {
        int left = (int)((s_timer_end_ms - now_ms() + 999) / 1000);
        if (left < 0) left = 0;
        if (left >= 3600) snprintf(b, sizeof(b), "%s\n%d:%02d:%02d", s_timer_name, left / 3600, left / 60 % 60, left % 60);
        else snprintf(b, sizeof(b), "%s\n%02d:%02d", s_timer_name, left / 60, left % 60);
    } else {
        snprintf(b, sizeof(b), "選一個時間開始\n也可以直接用說的");
    }
    lv_obj_set_style_text_font(s_live_lbl, pick_font(b), 0);
    lv_label_set_text(s_live_lbl, b);
}

static void cb_timer(lv_event_t *e) {
    int m = (int)(intptr_t)lv_event_get_user_data(e);
    togepi_hw_play_tone(880, 40);
    if (m == 0) s_timer_end_ms = 0;
    else start_timer(m * 60, "");
    timer_refresh();
}

static void open_timer_menu(void) {
    lv_obj_t *ov = make_overlay_shell("計時器");
    s_live_lbl = add_live_label(ov, &togepi_font_tc_20, 0xFEF08A, 84);
    s_live_fn = timer_refresh;
    static const int MIN[6] = { 1, 3, 5, 10, 25, 60 };
    for (int i = 0; i < 6; i++) {
        char b[16];
        snprintf(b, sizeof(b), "%d 分", MIN[i]);
        add_btn(ov, b, 76 + (i % 3) * 108, 170 + (i / 3) * 66, 98, 54, 0x0284C7, cb_timer, (void *)(intptr_t)MIN[i]);
    }
    add_btn(ov, "取消計時", 153, 310, 160, 48, 0x9F1239, cb_timer, (void *)0);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
    timer_refresh();
}

/* ================= SETTINGS ================= */
static void portal_refresh(void) {
    hw_status_t st;
    togepi_hw_get_status(&st);
    char b[260];
    if (togepi_hw_setup_mode())
        snprintf(b, sizeof(b), "%s", st.portal_on ? "1. 手機 Wi-Fi 選\nTogepiOS-175C\n2. 瀏覽器開\n192.168.4.1" : "熱點開啟中…");
    else if (st.wifi_connected) snprintf(b, sizeof(b), "已連上\n%s", st.wifi_name);
    else snprintf(b, sizeof(b), "%s", st.wifi_saved ? "正在尋找\n記住的 Wi-Fi…" : "還沒有設定 Wi-Fi");
    if (strcmp(lv_label_get_text(s_live_lbl), b) == 0) return;
    lv_obj_set_style_text_font(s_live_lbl, pick_font(b), 0);
    lv_label_set_text(s_live_lbl, b);
}

static void cb_enter_setup(lv_event_t *e) {
    (void)e;
    state_save();
    lv_obj_t *ov = make_overlay_shell("Wi-Fi 設定");
    lv_obj_t *l = add_live_label(ov, &togepi_font_tc_20, 0xFEF08A, 180);
    lv_label_set_text(l, "重新開機中…\n螢幕會暗幾秒，\n這是正常的");
    togepi_cloud_post(CLOUD_JOB_OPEN_PORTAL);
}

static void open_portal_screen(void) {
    bool setup = togepi_hw_setup_mode();
    lv_obj_t *ov = make_overlay_shell("Wi-Fi 設定");
    s_live_lbl = add_live_label(ov, &togepi_font_tc_20, 0xE0F2FE, setup ? 126 : 112);
    s_live_fn = portal_refresh;
    portal_refresh();
    if (setup) {
        add_btn(ov, "完成，回房間", 143, 372, 180, 50, 0x334155, on_close_btn, NULL);
        return;
    }
    lv_obj_t *l = add_live_label(ov, &togepi_font_tc_16, 0x94A3B8, 200);
    lv_label_set_text(l, "新增或更改 Wi-Fi 時，\n裝置會先重新開機，約 5 秒");
    add_btn(ov, "開啟設定熱點", 123, 272, 220, 64, 0x0891B2, cb_enter_setup, NULL);
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void open_settings_menu(void);
static void cb_setting(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 0) { open_portal_screen(); return; }
    if (id == 1) g.brightness = g.brightness < 40 ? 40 : g.brightness < 70 ? 70 : g.brightness < 100 ? 100 : 20;
    else if (id == 2) { g.volume = g.volume < 40 ? 40 : g.volume < 60 ? 60 : g.volume < 80 ? 80 : g.volume < 100 ? 100 : 20; g.muted = 0; }
    else if (id == 3) g.muted = !g.muted;
    else if (id == 4) g.sleep_sec = g.sleep_sec == 0 ? 15 : g.sleep_sec < 30 ? 30 : g.sleep_sec < 60 ? 60 : g.sleep_sec < 180 ? 180 : 0;
    apply_settings();
    state_save();
    togepi_hw_play_tone(880, 60);
    open_settings_menu();
}

static void open_settings_menu(void) {
    lv_obj_t *ov = make_overlay_shell("系統設定");
    hw_status_t st;
    togepi_hw_get_status(&st);
    char b[48];
    add_btn(ov, st.wifi_connected ? "Wi-Fi：已連線" : st.wifi_saved ? "Wi-Fi：未連線" : "設定 Wi-Fi", 93, 88, 280, 50, 0x0891B2, cb_setting, (void *)0);
    snprintf(b, sizeof(b), "亮度 %u%%", g.brightness);
    add_btn(ov, b, 78, 150, 150, 54, 0xCA8A04, cb_setting, (void *)1);
    snprintf(b, sizeof(b), "音量 %u%%", g.volume);
    add_btn(ov, b, 238, 150, 150, 54, 0x0284C7, cb_setting, (void *)2);
    add_btn(ov, g.muted ? "聲音：關" : "聲音：開", 78, 216, 150, 54, 0x475569, cb_setting, (void *)3);
    if (g.sleep_sec == 0) snprintf(b, sizeof(b), "自動休眠：關");
    else snprintf(b, sizeof(b), "%u 秒後休眠", g.sleep_sec);
    add_btn(ov, b, 238, 216, 150, 54, 0x475569, cb_setting, (void *)4);
    lv_obj_t *l = add_live_label(ov, &togepi_font_tc_16, 0x94A3B8, 288);
    snprintf(b, sizeof(b), "iPhone 通知：%s", st.ble_connected ? "已連線" : "未連線");
    lv_label_set_text(l, b);
    lv_obj_t *l2 = add_live_label(ov, &togepi_font_tc_16, 0x94A3B8, 314);
    snprintf(b, sizeof(b), "電量 %d%%%s｜v" APP_VERSION "｜%dK", st.battery_pct, st.charging ? " 充電中" : "", st.free_ram_kb);
    lv_label_set_text(l2, b);
    if (togepi_hw_crash_note()[0]) {
        lv_obj_t *l3 = add_live_label(ov, &togepi_font_tc_16, 0xFCA5A5, 342);
        lv_label_set_text(l3, togepi_hw_crash_note());
    }
    add_btn(ov, LV_SYMBOL_LEFT " 返回", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}


static void voice_ui_closed(void) {
    if (!s_voice_ui) return;
    s_voice_ui = false;
    togepi_voice_cancel();
    if (s_vcmd_wait) {                       /* run it even if the owner closed the screen early */
        s_vcmd_wait = false;
        voice_cmd_t c = s_vcmd;
        voice_cmd_scene(&c);
    }
}

static void open_launcher(void) {
    lv_obj_t *ov = make_overlay_shell("圖鑑 OS");
    static const struct { const char *sheet; uint8_t cell; const char *name; uint32_t col; } L[6] = {
        { "app_icons", 1, "語音助手", 0xB91C1C }, { "app_icons", 2, "今日行程", 0x0369A1 }, { "app_icons", 5, "計時器", 0x0F766E },
        { "ui_icons", 7, "時鐘", 0x3730A3 },      { "fx_toys", 2, "手電筒", 0xA16207 },     { "app_icons", 7, "設定", 0x475569 },
    };
    for (int i = 0; i < 6; i++) {
        lv_obj_t *b = add_icon_btn(ov, L[i].sheet, L[i].cell, L[i].name, i % 2 ? 237 : 69, 80 + (i / 2) * 76, L[i].col, cb_launcher, i);
        lv_obj_set_height(b, 68);
    }
    /* Quick switches: red while muted */
    add_btn(ov, g.muted ? LV_SYMBOL_MUTE " 靜音中" : LV_SYMBOL_VOLUME_MAX " 有聲音", 69, 310, 160, 60, g.muted ? 0xDC2626 : 0x15803D, cb_launcher, (void *)6);
    add_btn(ov, LV_SYMBOL_POWER " 休眠", 237, 310, 160, 60, 0x1E293B, cb_launcher, (void *)7);
    add_btn(ov, LV_SYMBOL_CLOSE " 關閉", 163, 382, 140, 46, 0x334155, on_close_btn, NULL);
}

static void score_pop(int pts, int x, int y) {
    s_pop_ms = now_ms();
    s_pop_x = x < 90 ? 90 : x > 376 ? 376 : x;
    s_pop_y = y;
    lv_label_set_text_fmt(s_pop_lbl, "%+d", pts);
    lv_obj_set_style_text_color(s_pop_lbl, lv_color_hex(pts > 0 ? 0xFDE047 : 0xFCA5A5), 0);
}

/* ================= STAGE TOUCH INTERACTION ================= */
static lv_point_t s_press_pt = {0, 0};
static bool       s_press_valid = false;

static void on_canvas_touch(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    s_last_act_ms = now_ms();
    if (s_overlay) { s_press_valid = false; return; }

    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);

    /* Hold the pet (or anywhere on the clock) to talk to the assistant */
    if (code == LV_EVENT_LONG_PRESSED) {
        bool on_pet = s_mode == MODE_PET && !s_bath && s_press_valid &&
                      hypotf(pt.x - (s_loc == LOC_POKECENTER ? 233 : s_px), pt.y - ((s_loc == LOC_POKECENTER ? 272 : s_py) - 28)) < 64;
        if (on_pet || s_mode == MODE_WATCH) { s_press_valid = false; open_voice(); }
        return;
    }

    if (code == LV_EVENT_PRESSED) {
        s_press_pt = pt;
        s_press_valid = true;
        if (s_mode == MODE_MINI_BERRY) {
            s_mg_tx = (float)pt.x;
            if (s_mg_tx < 95) s_mg_tx = 95;
            if (s_mg_tx > 370) s_mg_tx = 370;
        }
        return;
    }

    if (s_mode == MODE_MINI_BERRY) {
        s_mg_tx = (float)pt.x;
        if (s_mg_tx < 95) s_mg_tx = 95;
        if (s_mg_tx > 370) s_mg_tx = 370;
        return;
    }

    bool is_tap = false;
    if (code == LV_EVENT_RELEASED && s_press_valid) {
        s_press_valid = false;
        if (hypotf((float)(pt.x - s_press_pt.x), (float)(pt.y - s_press_pt.y)) < 48.0f) {
            is_tap = true;
            pt = s_press_pt;
        }
    }

    if (s_mode == MODE_FLASHLIGHT || s_mode == MODE_WATCH) {
        if (is_tap) { s_mode = MODE_PET; togepi_hw_play_tone(680, 35); }
        return;
    }

    if (s_mode == MODE_MINI_GUESS && is_tap && s_mg_phase == 0) {
        s_mg_pick = (pt.x < 233) ? 0 : 1;
        s_mg_ans = rand() % 2;
        s_mg_phase = 1;
        s_mg_hist[(s_mg_round - 1) % 5] = (s_mg_pick == s_mg_ans) ? 1 : 2;
        s_mg_rev_ms = now_ms() + 1000;
        if (s_mg_pick == s_mg_ans) { s_mg_wins++; togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("猜對了！", 900); }
        else { togepi_hw_play_tone(320, 70); show_toast("差一點！", 900); }
        return;
    }
    if (s_mode == MODE_MINI_BUBBLE && is_tap) {
        for (int i = s_drop_cnt - 1; i >= 0; i--) {
            if (hypotf(pt.x - s_drops[i].x, pt.y - (s_drops[i].y - 16)) < 42.0f) {
                bool haz = s_drops[i].haz;
                uint8_t k = s_drops[i].kind;
                s_drops[i] = s_drops[--s_drop_cnt];
                if (haz) { s_mg_score = s_mg_score > 2 ? s_mg_score - 2 : 0; togepi_hw_play_tone(180, 120); }
                else { s_mg_score += (k == 1 ? 3 : 1); togepi_hw_play_tone(980, 40); }
                score_pop(haz ? -2 : k == 1 ? 3 : 1, pt.x, pt.y);
                break;
            }
        }
        return;
    }

    /* Bubble bath scrubbing */
    if (s_bath && code == LV_EVENT_PRESSING) {
        if (hypotf(pt.x - 233, pt.y - 310) < 95) {
            s_bath_prog += 2.2f;
            if (s_bath_prog >= 100.0f) {
                s_bath = false; g.clean = 100;
                if (g.status == 1) g.status = 0;      /* a bath washes dirt off but does not cure illness */
                g.happy = (g.happy + 18 > 100) ? 100 : g.happy + 18;
                togepi_hw_play_cry(STAGE_CRIES[g.stage]);
                add_xp(6);
                mission_event(MI_BATH);
                show_toast("洗得香噴噴亮晶晶！", 2600);
                state_save();
            }
        }
        return;
    }
    if (!is_tap) return;

    /* Screen edge menu triggers disabled (Option 2): use BOOT short=Care, BOOT long=Pokedex */

    /* Poké Center visitors tap */
    if (s_loc == LOC_POKECENTER) {
        for (int i = 0; i < s_pc_cnt; i++) {
            int vx = (i == 0) ? 126 : 340;
            if (hypotf(pt.x - vx, pt.y - 236) < 54) {
                int fid = s_pc_vis[i];
                togepi_hw_play_cry(FRIEND_IDS[fid]);
                show_dialog(friend_zh_name(FRIEND_IDS[fid]), "在寶可夢中心開心打招呼！", 3200, false);
                return;
            }
        }
        togepi_hw_play_cry(STAGE_CRIES[g.stage]);
        return;
    }

    /* Cerulean Gym Misty & swimming Staryu/Starmie tap */
    if (s_loc == LOC_HOME_CERULEAN && hypotf(pt.x - 108, pt.y - 265) < 62) {
        talk_to_misty();
        return;
    }
    if (s_loc == LOC_HOME_CERULEAN) {
        int64_t t = now_ms();
        int sx = 246 + (int)(sinf(t * 0.0013f) * 50.0f);
        int sy = 200 + (int)(cosf(t * 0.0021f) * 5.0f);
        if (hypotf(pt.x - sx, pt.y - sy) < 46) {
            togepi_hw_play_cry(resolve_friend_key(4));
            if (!boost_buddy_bond(4, 15)) {
                char msg[96];
                snprintf(msg, sizeof(msg), g.staryu_starmie ? "寶石海星的核心閃閃發光！" : "海星星濺起水花！好感 %d%%", g.buddy_bond[4]);
                show_toast(msg, 2400);
            }
            return;
        }
    }

    /* Room Poop tap-to-sweep */
    if (s_loc == LOC_ROOM && g.poops > 0) {
        static const int PX[3] = { 174, 278, 224 };
        static const int PY[3] = { 360, 368, 378 };
        for (int i = 0; i < g.poops; i++) {
            if (hypotf(pt.x - PX[i], pt.y - (PY[i] - 12)) < 36) {
                g.poops--; g.clean = (g.clean + 14 > 100) ? 100 : g.clean + 14;
                g.coins += 10; togepi_hw_play_tone(1100, 50);
                show_toast("打掃乾淨了！+10G！", 2200); state_save(); return;
            }
        }
    }

    /* Room Furniture taps */
    if (s_loc == LOC_ROOM) {
        if (hypotf(pt.x - ROOM_BED_X, pt.y - (ROOM_BED_Y - 24)) < 44) {
            if (s_in_bed || s_want_bed) {
                s_in_bed = false; s_want_bed = false; g.lights_off = 0;
                s_px = ROOM_BED_X + 48; s_py = ROOM_BED_Y + 8; s_ptx = 198; s_pty = 334;
                togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("睡飽醒來囉！", 2200);
            } else {
                s_want_bed = true; s_food_item = -1; s_ball_on = false;
                togepi_hw_play_tone(520, 45); show_toast("回蛋床乖乖睡覺囉！", 2400);
            }
            return;
        }
        if (hypotf(pt.x - ROOM_TABLE_X, pt.y - (ROOM_TABLE_Y - 24)) < 42) { open_feed_menu(); return; }
        if (hypotf(pt.x - ROOM_TOYBOX_X, pt.y - (ROOM_TOYBOX_Y - 24)) < 40) {
            do_ball();
            if (s_ball_on) { s_bx = ROOM_TOYBOX_X + 18; s_by = ROOM_TOYBOX_Y + 26; }
            return;
        }
        if (hypotf(pt.x - 110, pt.y - 165) < 52) {
            g.season = (g.season + 1) % 4; state_save(); show_toast("窗外季節已切換！", 2000); return;
        }
    }

    /* Pet tap */
    if (!s_in_bed && hypotf(pt.x - s_px, pt.y - (s_py - 28)) < 48) {
        togepi_hw_play_cry(STAGE_CRIES[g.stage]);
        s_pose = 1; s_pose_until_ms = now_ms() + 1200;
        g.happy = (g.happy + 5 > 100) ? 100 : g.happy + 5;
        g.friendship = (g.friendship + 4 > 255) ? 255 : g.friendship + 4;
        state_save(); return;
    }

    /* Baby companion & Friend tap (+15 bond!) */
    int cur_fid = (s_loc == LOC_HOME_MARILL) ? 0 : (s_loc == LOC_HOME_PIKACHU) ? 1 : (s_loc == LOC_HOME_EEVEE) ? 2 : (s_loc == LOC_HOME_CERULEAN) ? 3 : g.friend_idx;
    const char *ckey = get_companion_key(cur_fid);
    if (ckey && hypotf(pt.x - s_cx, pt.y - (s_cy - 26)) < 40) {
        togepi_hw_play_cry(ckey); g.coins += 10; state_save();
        char msg[96]; snprintf(msg, sizeof(msg), "%s開心地跳了起來！+10G", friend_zh_name(ckey));
        show_toast(msg, 2200); return;
    }
    if (hypotf(pt.x - s_fx, pt.y - (s_fy - 40)) < 50) {
        const char *rkey = resolve_friend_key(cur_fid);
        togepi_hw_play_cry(rkey); g.coins += 12;
        if (!boost_buddy_bond(cur_fid, 15)) {
            char msg[96]; snprintf(msg, sizeof(msg), "%s很喜歡你！好感 %d%%", friend_zh_name(rkey), g.buddy_bond[cur_fid]);
            show_toast(msg, 2400);
        }
        return;
    }

    /* Tap walkable floor in ANY scene to walk there */
    if (pt.y < 240) return;                  /* walls and ceiling are not floor */
    wake_pet();
    s_ptx = (float)pt.x; s_pty = (float)pt.y;
    clamp_floor(&s_ptx, &s_pty);
    togepi_hw_play_tone(640, 25);
}

/* ================= MAIN 25FPS RENDER & GAME LOOP ================= */
static void draw_pet(int x, int y, int64_t t, bool in_bed, const tgfx_clip_t *clip) {
    if (g.stage >= 2) {
        /* cells: 0 idle, 1 happy, 2 metronome, 3 asleep */
        const char *sheet = g.stage == 2 ? "togetic" : "togekiss";
        bool moving = hypotf(s_ptx - s_px, s_pty - s_py) >= 5.0f;
        int cell = in_bed ? 3 : 0;
        if (!in_bed && t < s_pose_until_ms) cell = (s_pose == 3) ? 2 : 1;
        int amp = g.stage == 2 ? 4 : 5, base = g.stage == 2 ? 12 : 18;
        int fl = in_bed ? 0 : (g.status == 2 ? 3 : base + (int)(sinf(t * 0.006f) * amp));
        int vh = g.stage == 2 ? (in_bed ? 44 : 82) : (in_bed ? 46 : 104);
        if (moving && cell == 0) {
            int f = (int)((t / 130) % 4);
            tgfx_blit_grounded(g.stage == 2 ? "togetic_fly" : "togekiss_fly", f % 2, f / 2, x, y, vh, s_pdir == 3, fl, true, clip);
        } else {
            tgfx_blit_grounded(sheet, cell % 2, cell / 2, x, y, vh, s_pdir == 3 && !in_bed, fl, !in_bed, clip);
        }
        return;
    }
    if (in_bed || g.lights_off) {
        tgfx_blit_grounded("togepi_sleep_egg", 0, 0, x, y, in_bed ? 42 : 46, false, 0, !in_bed, clip);
        return;
    }
    bool moving = hypotf(s_ptx - s_px, s_pty - s_py) >= 5.0f;
    if (t < s_pose_until_ms && s_pose == 2) {
        tgfx_blit_grounded("togepi_interact", 1, 0, x, y, 52, false, 3, true, clip);
    } else if (t < s_pose_until_ms && s_pose == 3) {
        tgfx_blit_grounded("togepi_egg_metro", 0, 1, x, y, 52, false, 0, true, clip);
    } else if (t < s_pose_until_ms && s_pose == 1) {
        tgfx_blit_grounded("togepi_daily", 1, 1, x, y, 52, false, 10, true, clip);
    } else if (moving) {
        static const uint8_t seq[4] = { 0, 1, 2, 1 };
        uint8_t row = (s_pdir == 0) ? 0 : (s_pdir == 1) ? 1 : 2;
        uint8_t col = seq[((int)(s_pdist / 6.5f)) % 4];
        int bounce = (int)(fabsf(sinf(s_pdist * 0.44f)) * 4.2f);
        tgfx_blit_grounded("togepi_walk3", col, row, x, y, 52, s_pdir == 3, bounce, true, clip);
    } else if (g.status == 2) {
        tgfx_blit_grounded("togepi_mood", 1, 0, x, y, 52, false, 0, true, clip);
    } else if (g.status == 1 || g.clean < 30) {
        tgfx_blit_grounded("togepi_mood", 0, 1, x, y, 52, false, 0, true, clip);
    } else if (g.hunger < 25) {
        tgfx_blit_grounded("togepi_mood", 0, 0, x, y, 52, false, 0, true, clip);
    } else {
        int br = (int)(fmaxf(0.0f, sinf(t * 0.005f) * 1.5f));
        tgfx_blit_grounded("togepi_daily", 0, 0, x, y, 52, false, br, true, clip);
    }
}

/* The pet in a mini-game or scene that has its own pose, correct for every evolution stage */
static void draw_pet_pose(int pose, int x, int y, int vh, bool flip, int bounce, const tgfx_clip_t *clip) {
    if (g.stage == 1) {
        if (pose == 3) tgfx_blit_grounded("togepi_egg_metro", 0, 1, x, y, vh, flip, bounce, true, clip);
        else tgfx_blit_grounded("togepi_daily", 1, 1, x, y, vh, flip, bounce, true, clip);
        return;
    }
    int cell = pose == 3 ? 2 : 1;
    tgfx_blit_grounded(g.stage == 2 ? "togetic" : "togekiss", cell % 2, cell / 2, x, y, vh, flip, bounce + 6, true, clip);
}

static void draw_friend(int fid, int x, int y, int64_t t) {
    const char *rkey = resolve_friend_key(fid);
    int h = resolve_friend_vh(fid);
    if (strcmp(rkey, "staryu") == 0) {
        int f = (int)((t / 200) % 4);
        tgfx_blit_grounded("staryu_move", f % 2, f / 2, x, y, h, false, 4, true, NULL);
        return;
    }
    char wkey[32];
    snprintf(wkey, sizeof(wkey), "%s_walk3", rkey);
    bool moving = hypotf(s_ftx - s_fx, s_fty - s_fy) >= 6.0f;
    static const uint8_t seq[4] = { 0, 1, 2, 1 };
    uint8_t row = (s_fdir == 0) ? 0 : (s_fdir == 1) ? 1 : 2;
    uint8_t col = moving ? seq[((int)(s_fdist / 6.5f)) % 4] : 1;
    int bounce = moving ? (int)(fabsf(sinf(s_fdist * 0.44f)) * 3.5f) : (strcmp(rkey, "starmie") == 0 ? 4 : 0);
    tgfx_blit_grounded(wkey, col, row, x, y, h, s_fdir == 3, bounce, true, NULL);
}

static void draw_companion(const char *ckey, int x, int y) {
    if (!ckey) return;
    int h = get_companion_vh(ckey);
    char wkey[32];
    snprintf(wkey, sizeof(wkey), "%s_walk3", ckey);
    bool moving = hypotf(s_ctx - s_cx, s_cty - s_cy) >= 5.0f;
    static const uint8_t seq[4] = { 0, 1, 2, 1 };
    uint8_t row = (s_cdir == 0) ? 0 : (s_cdir == 1) ? 1 : 2;
    uint8_t col = moving ? seq[((int)(s_cdist / 6.5f)) % 4] : 1;
    int bounce = moving ? (int)(fabsf(sinf(s_cdist * 0.44f)) * 3.5f) : 0;
    tgfx_blit_grounded(wkey, col, row, x, y, h, s_cdir == 3, bounce, true, NULL);
}

static void draw_cute_hand(int cx, int cy, int scale, bool point_right, bool golden) {
    static const char *HAND[12] = {
        "....#####.......",
        "...#WWWWW#......",
        ".###WWWWW######.",
        "#CC#WWWWWWWWWWW#",
        "#CC#WWWWWWWWWWW#",
        "#CC#WWWWWWWW###.",
        "#CC#WWWWWW#.....",
        "#CC#WWWWWWW#....",
        "#CC#WWWWWSS#....",
        ".###WWWWSSS#....",
        "....#######.....",
        "................"
    };
    uint16_t *fb = tgfx_framebuffer();
    if (!fb) return;
    uint16_t c_out  = tgfx_rgb565(30, 41, 59);
    uint16_t c_wht  = golden ? tgfx_rgb565(254, 249, 195) : tgfx_rgb565(255, 251, 235);
    uint16_t c_shd  = golden ? tgfx_rgb565(253, 224, 71)  : tgfx_rgb565(253, 230, 138);
    uint16_t c_cuff = golden ? tgfx_rgb565(250, 204, 21)  : tgfx_rgb565(251, 113, 133);
    int w = 16 * scale, h = 12 * scale;
    int x0 = cx - w / 2, y0 = cy - h / 2;
    for (int r = 0; r < 12; r++) {
        for (int c = 0; c < 16; c++) {
            char ch = HAND[r][point_right ? c : (15 - c)];
            if (ch == '.') continue;
            uint16_t col = (ch == '#') ? c_out : (ch == 'W') ? c_wht : (ch == 'S') ? c_shd : c_cuff;
            int px0 = x0 + c * scale, py0 = y0 + r * scale;
            for (int dy = 0; dy < scale; dy++) {
                int py = py0 + dy;
                if (py < 0 || py >= 466) continue;
                uint16_t *row = &fb[py * 466];
                for (int dx = 0; dx < scale; dx++) {
                    int px = px0 + dx;
                    if (px >= 0 && px < 466) row[px] = col;
                }
            }
        }
    }
}

/* Remaining time runs around the edge of the round screen */
static void draw_game_ring(float left) {
    left = fmaxf(0.0f, fminf(1.0f, left));
    tgfx_draw_arc_rim(-1.5708f, 4.7124f, left, left < 0.25f ? tgfx_rgb565(248, 113, 113) : tgfx_rgb565(74, 222, 128));
}

static void game_labels(int64_t t) {
    bool on = s_mode >= MODE_MINI_BERRY && !s_overlay;
    bool timed = s_mode == MODE_MINI_BERRY || s_mode == MODE_MINI_BUBBLE;
    if (!on) {
        lv_obj_add_flag(s_game_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_count_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_pop_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char b[48];
    if (timed) snprintf(b, sizeof(b), "%d 分   %d 秒", s_mg_score, (int)ceilf(fmaxf(s_mg_time, 0.0f)));
    else snprintf(b, sizeof(b), "第 %d 題   %d 勝", s_mg_round, s_mg_wins);
    if (strcmp(lv_label_get_text(s_game_lbl), b) != 0) lv_label_set_text(s_game_lbl, b);
    lv_obj_clear_flag(s_game_lbl, LV_OBJ_FLAG_HIDDEN);

    if (timed && t < s_go_ms) {
        int n = (int)((s_go_ms - t) / 700) + 1;
        static int shown = 0;
        if (n > 3) n = 3;
        if (n != shown || lv_obj_has_flag(s_count_lbl, LV_OBJ_FLAG_HIDDEN)) {
            shown = n;
            lv_label_set_text_fmt(s_count_lbl, "%d", n);
            togepi_hw_play_tone(660, 70);
        }
        lv_obj_clear_flag(s_count_lbl, LV_OBJ_FLAG_HIDDEN);
    } else if (!lv_obj_has_flag(s_count_lbl, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_count_lbl, LV_OBJ_FLAG_HIDDEN);
        togepi_hw_play_tone(1047, 160);
    }
    int64_t age = t - s_pop_ms;
    if (s_pop_ms && age < 650) {
        lv_obj_align(s_pop_lbl, LV_ALIGN_TOP_MID, s_pop_x - 233, s_pop_y - 20 - (int)(age / 18));
        lv_obj_clear_flag(s_pop_lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_pop_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Where am I, and how close are we? Shown in the top pill while visiting */
static bool place_text(char *out, size_t cap) {
    const char *name = s_loc == LOC_HOME_MARILL ? "瑪力露小屋" : s_loc == LOC_HOME_PIKACHU ? "皮卡丘的家" :
                       s_loc == LOC_HOME_CERULEAN ? "華藍道館" : s_loc == LOC_HOME_EEVEE ? "伊布花房" :
                       s_loc == LOC_POKECENTER ? "寶可夢中心" : NULL;
    if (!name) return false;
    int fid = s_loc == LOC_HOME_MARILL ? 0 : s_loc == LOC_HOME_PIKACHU ? 1 : s_loc == LOC_HOME_EEVEE ? 2 : 3;
    if (s_loc == LOC_POKECENTER) snprintf(out, cap, "%s", name);
    else snprintf(out, cap, "%s ♥ %u%%", name, g.buddy_bond[fid]);
    return true;
}

/* ================= BACKGROUND EVENTS: TIMER, IPHONE NOTIFICATIONS, CALENDAR, CARE CALL ================= */
static const char *app_label(const char *id) {
    static const struct { const char *id, *name; } A[] = {
        {"jp.naver.line", "LINE"}, {"com.apple.MobileSMS", "訊息"}, {"com.google.Gmail", "Gmail"},
        {"com.apple.mobilemail", "郵件"}, {"com.apple.mobilephone", "電話"}, {"com.apple.mobilecal", "行事曆"},
        {"com.apple.reminders", "提醒事項"}, {"com.facebook.Messenger", "Messenger"}, {"com.burbn.instagram", "Instagram"},
    };
    for (size_t i = 0; i < sizeof(A) / sizeof(A[0]); i++) if (strcmp(A[i].id, id) == 0) return A[i].name;
    const char *dot = strrchr(id, '.');
    return dot ? dot + 1 : id;
}

static bool quiet_hours(void) {
    struct tm tm_i;
    return clock_valid(&tm_i) && (tm_i.tm_hour >= 22 || tm_i.tm_hour < 7);
}

static void background_events(int64_t t) {
    /* Alarm keeps beeping until it is dismissed */
    if (s_alarm_until_ms) {
        if (t >= s_alarm_until_ms) s_alarm_until_ms = 0;
        else if (t >= s_alarm_beep_ms) { s_alarm_beep_ms = t + 900; togepi_hw_play_tone(1175, 260); }
    }
    if (s_voice_ui) return;                          /* never interrupt a conversation */

    if (s_timer_end_ms && t >= s_timer_end_ms) {
        s_timer_end_ms = 0;
        show_alert("時間到！", s_timer_name, "計時結束囉！", NULL);
        s_alarm_until_ms = t + 30000;
        s_alert_close_ms = t + 60000;
        return;
    }
    if (s_alarm_until_ms) return;
    bool playing = s_mode == MODE_MINI_BERRY || s_mode == MODE_MINI_GUESS || s_mode == MODE_MINI_BUBBLE;

    ancs_note_t n;
    if (togepi_ancs_take(&n)) {
        char who[120];
        snprintf(who, sizeof(who), "%s・%s", app_label(n.app), n.title);
        if (n.is_call) show_alert("來電！", who, n.body[0] ? n.body : "手機正在響", "rotom");
        else if (s_doze) { }                         /* asleep on purpose: leave it to the phone */
        else if (playing || s_overlay) show_toast(who, 4000);
        else if (!(quiet_hours() && !togepi_hw_display_is_on())) show_alert("手機通知", who, n.body, "rotom");
        return;
    }

    /* Calendar reminder, 10 minutes ahead */
    static int64_t check_ms = 0;
    static int64_t reminded_ts[5];
    static int reminded_i = 0;
    if (t >= check_ms) {
        check_ms = t + 15000;
        static agenda_t a;
        struct tm tm_i;
        togepi_agenda_get(&a);
        if (a.valid && clock_valid(&tm_i)) {
            int64_t now_s = (int64_t)time(NULL);
            for (int i = 0; i < a.n_events; i++) {
                int64_t left = a.events[i].ts - now_s;
                bool seen = false;
                for (int k = 0; k < 5; k++) if (reminded_ts[k] == a.events[i].ts) seen = true;
                if (left > 0 && left <= 600 && !seen) {
                    reminded_ts[reminded_i++ % 5] = a.events[i].ts;
                    char m[64];
                    snprintf(m, sizeof(m), "再 %d 分鐘開始", (int)((left + 59) / 60));
                    if (playing) show_toast(a.events[i].title, 4000);
                    else show_alert("行程提醒", a.events[i].title, m, "rotom");
                    return;
                }
            }
        }
    }

    if (s_care_call) {
        s_care_call = false;
        if (!playing && !s_overlay && !quiet_hours() && !s_doze) {
            const char *why = g.status == 2 ? "身體不舒服，快帶牠去治療！" : g.hunger < 18 ? "肚子好餓，想吃東西！" :
                              g.poops >= 2 ? "房間有便便，快幫忙打掃！" : "全身髒兮兮，想洗澡！";
            show_alert("需要你！", pet_name(), why, STAGE_CRIES[g.stage]);
        }
    }
}

/* Calendar-driven room: season by month, decoration by date or by calendar titles */
static int holiday_cell(void) {
    static int cell = -1;
    static int64_t next = 0;
    int64_t t = now_ms();
    if (t < next) return cell;
    next = t + 60000;
    static agenda_t a;
    togepi_agenda_get(&a);
    struct tm tm_i;
    bool ok = clock_valid(&tm_i);
    int m = tm_i.tm_mon + 1, d = tm_i.tm_mday;
    if (strcmp(a.holiday, "birthday") == 0) cell = 1;
    else if (strcmp(a.holiday, "cny") == 0) cell = 2;
    else if (strcmp(a.holiday, "halloween") == 0) cell = 3;
    else if (strcmp(a.holiday, "xmas") == 0) cell = 0;
    else if (!ok) cell = -1;
    else if (m == 12) cell = 0;
    else if ((m == 1 && d >= 20) || (m == 2 && d <= 20)) cell = 2;
    else if (m == 10 && d >= 15) cell = 3;
    else cell = -1;
    return cell;
}

static void daily_housekeeping(int64_t t) {
    static int64_t next = 0;
    uint32_t st = togepi_hw_take_steps();
    if (st) {
        uint32_t before = g.steps;
        g.steps += st;
        g.steps_today += st;
        g.coins += g.steps / 20 - before / 20;                                        /* 20 steps = 1 coin */
        if (g.steps / 1000 != before / 1000) {                                       /* a real walk brings you closer */
            if (g.friendship < 252) g.friendship += 3;
            state_save();
        }
    }
    /* Queued messages appear one after another, only while the room is visible */
    if (togepi_hw_display_is_on() && s_mode == MODE_PET && !s_overlay && s_toast_until_ms == 0) {
        if (s_levelup_ms && t >= s_levelup_ms) {
            s_levelup_ms = 0;
            char m[64];
            snprintf(m, sizeof(m), "升到 %u 級了！+30G！", g.level);
            s_pose = 1; s_pose_until_ms = t + 1500;
            togepi_hw_play_tone(1568, 160);
            show_toast(m, 2600);
        } else if (s_note_ms && t >= s_note_ms) {
            s_note_ms = 0;
            show_toast(s_note_txt, 3200);
        } else if (!s_note_ms) check_achievements();
    }
    if (t < next) return;
    next = t + 5000;
    struct tm tm_i;
    if (!clock_valid(&tm_i)) return;
    if (g.steps_yday != tm_i.tm_yday + 1) {
        int today = tm_i.tm_yday + 1, prev = g.steps_yday;
        bool next_day = prev && (today == prev + 1 || (today == 1 && prev >= 365));
        g.streak = next_day ? (uint16_t)(g.streak + 1) : 1;
        int gift = 20 + 10 * (g.streak > 7 ? 7 : g.streak);
        g.coins += (uint32_t)gift;
        snprintf(s_note_txt, sizeof(s_note_txt), "連續照顧 %u 天！送你 %dG！", g.streak, gift);
        s_note_ms = t + 1500;
        memset(g.mission, 0, sizeof(g.mission));
        g.mission_bonus = 0;
        g.steps_yday = (uint16_t)today;
        g.steps_today = 0;
        state_save();
    }
    if (g.season_month != tm_i.tm_mon + 1) {
        static const uint8_t SEASON[12] = { 3, 3, 0, 0, 0, 1, 1, 1, 2, 2, 2, 3 };
        g.season_month = (uint8_t)(tm_i.tm_mon + 1);
        g.season = SEASON[tm_i.tm_mon];
        state_save();
    }
}

static void update_brightness(int64_t t) {
    static int cur = -1;
    int want = g.brightness;
    if (s_mode == MODE_FLASHLIGHT) want = 100;
    else if (s_mode == MODE_WATCH && t - s_last_act_ms > 20000) want = g.brightness > 25 ? 25 : g.brightness;
    if (s_alarm_until_ms && g.muted) want = (t / 400) % 2 ? 100 : 12;   /* a silent alarm flashes instead */
    if (want != cur) { cur = want; togepi_hw_set_brightness(want); }
}

static void frame_tick_cb(lv_timer_t *timer) {
    (void)timer;
    int64_t t = now_ms();
    static int64_t last_t = 0;
    float dt = (last_t && t - last_t < 200) ? (t - last_t) / 1000.0f : 0.05f;   /* real elapsed time for the games */
    last_t = t;

    /* Any touch, also on menu buttons, counts as activity and gives the owner 3 minutes of priority */
    if (togepi_hw_display_is_on() && lv_display_get_inactive_time(NULL) < 100) {
        s_last_act_ms = t;
        s_routine_pause_until_ms = t + 180000;
    }
    daily_housekeeping(t);

    /* Process hardware button events */
    hw_event_t ev;
    while ((ev = togepi_hw_poll_event()) != HW_EVT_NONE) {
        if (ev == HW_EVT_FACE_DOWN) {                /* turned over: quiet and dark */
            if (s_voice_ui || s_alarm_until_ms) close_overlay();
            screen_set(false);
            continue;
        }
        if (s_doze && (ev == HW_EVT_LIFT_WAKE || ev == HW_EVT_SHAKE)) continue;
        if (ev == HW_EVT_SHAKE) {
            static int64_t shake_ms = 0;
            if (!togepi_hw_display_is_on() || s_overlay || s_mode != MODE_PET || t - shake_ms < 8000) continue;
            shake_ms = t;
            s_last_act_ms = t;
            bool slept = s_in_bed;
            wake_pet();
            s_pose = 1; s_pose_until_ms = t + 1500;
            togepi_hw_play_cry(STAGE_CRIES[g.stage]);
            show_toast(slept ? "被搖醒了！" : "搖來搖去好好玩！", 2000);
            continue;
        }
        s_last_act_ms = t;
        s_routine_pause_until_ms = t + 180000;
        if (!togepi_hw_display_is_on()) { screen_set(true); continue; }
        if (ev == HW_EVT_LIFT_WAKE || ev == HW_EVT_PWR_LONG) continue;
        if (ev == HW_EVT_BOOT_SHORT) {
            if (s_overlay) close_overlay();
            else if (s_mode != MODE_PET) s_mode = MODE_PET;
            else open_pet_dock();
        } else if (ev == HW_EVT_BOOT_LONG) {
            hide_dialog();
            if (s_mode != MODE_PET) s_mode = MODE_PET;
            open_launcher();
        } else if (ev == HW_EVT_BOOT_DOUBLE) {
            close_overlay(); s_mode = (s_mode == MODE_FLASHLIGHT) ? MODE_PET : MODE_FLASHLIGHT;
        } else if (ev == HW_EVT_PWR_SHORT) {
            if (s_overlay) close_overlay();
            else if (s_mode == MODE_WATCH) screen_set(false);
            else if (s_mode != MODE_PET) s_mode = MODE_PET;
            else s_mode = MODE_WATCH;
        }
    }

    if (togepi_hw_setup_mode()) {
        /* Leaving the instructions in any way ends setup mode */
        static bool leaving = false;
        if (!s_overlay && !leaving) {
            leaving = true;
            state_save();
            togepi_cloud_post(CLOUD_JOB_LEAVE_SETUP);
            show_toast("重新開機中，請稍等…", 5000);
        }
    } else background_events(t);
    if (s_alert_close_ms && t >= s_alert_close_ms) {
        close_overlay();
        s_last_act_ms = t - 3600000;                  /* nobody reacted: allow the screen to sleep again */
    }

    /* Auto-sleep when idle on battery. Menus get longer, the clock and flashlight longest. */
    hw_status_t st;
    togepi_hw_get_status(&st);
    if (st.screen_on && !st.usb_plugged && g.sleep_sec > 0 && !s_voice_ui && !s_alert_close_ms && !togepi_hw_setup_mode()) {
        int64_t limit = (int64_t)g.sleep_sec * 1000;
        if (s_mode == MODE_FLASHLIGHT) limit = 300000;
        else if (s_mode == MODE_WATCH) limit = 600000;
        else if (s_mode != MODE_PET || s_overlay) limit = limit > 60000 ? limit : 60000;
        if (t - s_last_act_ms > limit) {
            close_overlay();
            if (s_mode != MODE_WATCH) s_mode = MODE_PET;
            screen_set(false);
            return;
        }
    }
    if (!st.screen_on) return;
    update_brightness(t);

    if (s_voice_ui) {
        if (s_hud_pill) lv_obj_add_flag(s_hud_pill, LV_OBJ_FLAG_HIDDEN);
        if (s_home_btn) lv_obj_add_flag(s_home_btn, LV_OBJ_FLAG_HIDDEN);
        voice_tick(t);
        return;
    }
    static int live_div = 0;
    if (s_live_fn && ++live_div >= 4) { live_div = 0; s_live_fn(); }

    /* Timed Misty Turn-2 reply */
    if (s_misty_reply_at > 0 && t >= s_misty_reply_at) {
        s_misty_reply_at = 0;
        togepi_hw_play_cry(STAGE_CRIES[g.stage]);
        s_pose = 1; s_pose_until_ms = t + 1200;
        g.happy = (g.happy + 8 > 100) ? 100 : g.happy + 8;
        g.friendship = (g.friendship + 10 > 255) ? 255 : g.friendship + 10;
        show_dialog("波克比", s_misty_reply_txt, 3000, false);
        state_save();
    }

    /* Hide expired toast/dialog */
    if (s_toast_lbl && s_toast_until_ms > 0 && t > s_toast_until_ms) {
        lv_obj_add_flag(s_toast_lbl, LV_OBJ_FLAG_HIDDEN);
        s_toast_until_ms = 0;
    }
    if (s_dlg_box && !s_dlg_persist && s_dlg_until_ms > 0 && t > s_dlg_until_ms) {
        lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
        s_dlg_until_ms = 0;
    }

    /* Update Top Pokédex Pill HUD */
    static int hud_div = 0;
    static location_t seen_loc = LOC_ROOM;
    static bool seen_bath = false;
    if (seen_loc != s_loc || seen_bath != s_bath) {
        seen_loc = s_loc;
        seen_bath = s_bath;
        s_iris_ms = t;
        hud_div = 12;
    }
    game_labels(t);
    if (++hud_div >= 12 && s_hud_pill) {
        hud_div = 0;
        struct tm tm_i;
        char hbuf[96], clk[8] = "--:--", tm_txt[16] = "";
        if (clock_valid(&tm_i)) snprintf(clk, sizeof(clk), "%02d:%02d", (unsigned)tm_i.tm_hour % 24, (unsigned)tm_i.tm_min % 60);
        if (s_timer_end_ms > t) {
            unsigned left = (unsigned)((s_timer_end_ms - t + 999) / 1000);
            snprintf(tm_txt, sizeof(tm_txt), " ▼%u:%02u", left / 60, left % 60);
        }
        const char *bat = st.usb_plugged ? LV_SYMBOL_CHARGE : st.battery_pct > 85 ? LV_SYMBOL_BATTERY_FULL : st.battery_pct > 60 ? LV_SYMBOL_BATTERY_3 :
                          st.battery_pct > 35 ? LV_SYMBOL_BATTERY_2 : st.battery_pct > 12 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
        snprintf(hbuf, sizeof(hbuf), "%s%s %s%s%s %s %d%%", clk, tm_txt, g.muted ? LV_SYMBOL_MUTE " " : "", st.wifi_connected ? LV_SYMBOL_WIFI " " : "", st.ble_connected ? LV_SYMBOL_BLUETOOTH : "", bat, st.battery_pct);
        if (s_mode == MODE_PET) place_text(hbuf, sizeof(hbuf));
        if (strcmp(lv_label_get_text(s_hud_pill), hbuf) != 0) lv_label_set_text(s_hud_pill, hbuf);
    }

    /* Show obvious floating Home button whenever away from Togepi's room */
    if (s_home_btn) {
        bool show_home = (s_mode == MODE_PET && s_overlay == NULL && (s_loc != LOC_ROOM || s_bath));
        if (show_home) lv_obj_clear_flag(s_home_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_home_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_guess_l_lbl && s_guess_r_lbl) {
        bool show_guess = (s_mode == MODE_MINI_GUESS && s_overlay == NULL);
        if (show_guess) {
            lv_obj_clear_flag(s_guess_l_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_guess_r_lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_guess_l_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_guess_r_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Sync Watch AOD big-clock visibility */
    bool show_watch_ui = (s_mode == MODE_WATCH && s_overlay == NULL);
    if (s_watch_time_lbl) {
        if (show_watch_ui) {
            lv_obj_clear_flag(s_watch_time_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_watch_date_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_watch_info_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_watch_next_lbl, LV_OBJ_FLAG_HIDDEN);
            if (s_hud_pill) lv_obj_add_flag(s_hud_pill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_watch_time_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_watch_date_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_watch_info_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_watch_next_lbl, LV_OBJ_FLAG_HIDDEN);
            if (s_hud_pill) {
                if (s_mode >= MODE_MINI_BERRY || s_mode == MODE_FLASHLIGHT) lv_obj_add_flag(s_hud_pill, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_clear_flag(s_hud_pill, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    /* Skip heavy full-screen canvas redraw while an overlay menu is open for instant touch */
    if (s_overlay != NULL) return;

    /* ===== RENDER BY MODE ===== */
    static stage_mode_t drawn_mode = MODE_PET;
    bool mode_changed = drawn_mode != s_mode;
    drawn_mode = s_mode;
    if (s_mode == MODE_FLASHLIGHT) {
        if (!mode_changed) return;                   /* a white page needs drawing only once */
        tgfx_clear(0xFFFF);
        lv_obj_invalidate(s_canvas);
        return;
    }
    if (s_mode == MODE_WATCH) {
        static int64_t watch_ms = 0;
        if (!mode_changed && t - watch_ms < 500) return;   /* twice a second is plenty for a clock */
        watch_ms = t;
        static const char *WDAYS[7] = { "週日", "週一", "週二", "週三", "週四", "週五", "週六" };
        static agenda_t a;
        struct tm tm_i;
        char tbuf[16] = "--:--", dbuf[48] = "等待網路校時", ibuf[64], nbuf[140] = "";
        bool ok = clock_valid(&tm_i);
        if (ok) {
            snprintf(tbuf, sizeof(tbuf), "%02u:%02u", (unsigned)tm_i.tm_hour % 24, (unsigned)tm_i.tm_min % 60);
            snprintf(dbuf, sizeof(dbuf), "%u月%u日 %s", (unsigned)tm_i.tm_mon % 12 + 1, (unsigned)tm_i.tm_mday % 32, WDAYS[tm_i.tm_wday % 7]);
        }
        snprintf(ibuf, sizeof(ibuf), "%s %d%%  %lu 步", st.charging ? "充電中" : "電量", st.battery_pct, (unsigned long)g.steps_today);
        togepi_agenda_get(&a);
        if (s_timer_end_ms > t) {
            unsigned left = (unsigned)((s_timer_end_ms - t + 999) / 1000);
            snprintf(nbuf, sizeof(nbuf), "%s %u:%02u", s_timer_name, left / 60, left % 60);
        } else if (ok && a.valid) {
            for (int i = 0; i < a.n_events; i++)
                if (a.events[i].ts > (int64_t)time(NULL)) { snprintf(nbuf, sizeof(nbuf), "%s %s", a.events[i].when, a.events[i].title); break; }
        }
        lv_label_set_text(s_watch_time_lbl, tbuf);
        lv_label_set_text(s_watch_date_lbl, dbuf);
        lv_label_set_text(s_watch_info_lbl, ibuf);
        lv_label_set_text(s_watch_next_lbl, nbuf);
        lv_obj_set_style_text_color(s_watch_info_lbl, lv_color_hex(st.charging ? 0x4ADE80 : 0xCBD5E1), 0);
        /* Move everything by a few pixels each minute so the AMOLED does not burn in */
        int k = ok ? tm_i.tm_min : 0, ox = (k % 5) * 2 - 4, oy = ((k / 5) % 5) * 2 - 4;
        lv_obj_align(s_watch_time_lbl, LV_ALIGN_CENTER, ox, -92 + oy);
        lv_obj_align(s_watch_date_lbl, LV_ALIGN_CENTER, ox, -44 + oy);
        lv_obj_align(s_watch_info_lbl, LV_ALIGN_CENTER, ox, -12 + oy);
        lv_obj_align(s_watch_next_lbl, LV_ALIGN_CENTER, ox, 18 + oy);
        tgfx_clear(0x0000);
        tgfx_draw_arc_rim(-1.57f, 4.71f, st.battery_pct / 100.0f, st.battery_pct <= 20 && !st.charging ? tgfx_rgb565(239, 68, 68) : tgfx_rgb565(74, 222, 128));
        draw_pet(233 + ox, 366 + oy, 0, false, NULL);
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* MINI-GAME 1: BERRY MEADOW RUN */
    if (s_mode == MODE_MINI_BERRY) {
        if (t < s_go_ms) s_mg_spawn_ms = t;            /* counting down: nothing moves yet */
        else s_mg_time -= dt;
        if (s_mg_time <= 0) {
            finish_game(0, s_mg_score, s_mg_score * 12, "接樹果");
            return;
        }
        tgfx_blit_bg("bg_day");
        if (t - s_mg_spawn_ms > 680 && s_drop_cnt < 10) {
            s_mg_spawn_ms = t;
            bool haz = (rand() % 100) < 34;
            float sx = haz ? (206 + (rand() % 54)) : (148 + (rand() % 170));
            s_drops[s_drop_cnt++] = (drop_t){ .sx = sx, .tx = (float)(112 + (rand() % 242)), .x = sx, .y = 266, .vy = haz ? 2.8f : 2.2f, .haz = haz, .kind = (uint8_t)(rand() % 2) };
        }
        float diff = s_mg_tx - s_mg_px;
        if (fabsf(diff) > 2) { float mv = fmaxf(-9.0f, fminf(9.0f, diff * 0.3f)); s_mg_px += mv; s_pdist += fabsf(mv); s_pdir = (mv < 0) ? 2 : 3; }
        for (int i = s_drop_cnt - 1; i >= 0; i--) {
            s_drops[i].y += s_drops[i].vy;
            float prog = fmaxf(0.0f, fminf(1.2f, (s_drops[i].y - 266.0f) / 108.0f));
            s_drops[i].x = s_drops[i].sx + (s_drops[i].tx - s_drops[i].sx) * prog;
            int vh = (int)((s_drops[i].haz ? 64 : 30) * (0.50f + prog * 0.50f));
            tgfx_blit_grounded("items", s_drops[i].haz ? 3 : s_drops[i].kind, s_drops[i].haz ? 1 : 0, (int)s_drops[i].x, (int)s_drops[i].y, vh, false, 0, true, NULL);
            if (fabsf(s_drops[i].x - s_mg_px) < 34 && fabsf(s_drops[i].y - 372) < 22) {
                if (s_drops[i].haz) { s_mg_score = s_mg_score > 2 ? s_mg_score - 2 : 0; togepi_hw_play_tone(180, 120); }
                else { s_mg_score += (s_drops[i].kind == 1 ? 2 : 1); togepi_hw_play_tone(1100, 40); }
                score_pop(s_drops[i].haz ? -2 : s_drops[i].kind == 1 ? 2 : 1, (int)s_mg_px, 300);
                s_drops[i] = s_drops[--s_drop_cnt];
            } else if (s_drops[i].y > 425) s_drops[i] = s_drops[--s_drop_cnt];
        }
        draw_pet((int)s_mg_px, 374, t, false, NULL);
        draw_game_ring(s_mg_time / 24.0f);
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* MINI-GAME 2: METRONOME LEFT/RIGHT GUESS */
    if (s_mode == MODE_MINI_GUESS) {
        if (s_mg_phase == 1 && t > s_mg_rev_ms) {
            if (s_mg_round >= 5) {
                s_mg_phase = 0; s_mg_pick = -1;
                lv_obj_add_flag(s_guess_l_lbl, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(s_guess_r_lbl, LV_OBJ_FLAG_HIDDEN);
                finish_game(1, s_mg_wins, s_mg_wins * 22 + (s_mg_wins >= 4 ? 50 : 0), "左右猜");
                return;
            }
            s_mg_round++; s_mg_phase = 0; s_mg_pick = -1;
        }
        tgfx_blit_bg(SEASON_BG[g.season]);
        if (s_mg_phase == 0) draw_pet_pose(3, 233, 294, 92, false, (int)(fabsf(sinf(t * 0.01f)) * 5), NULL);
        else if (g.stage == 1) tgfx_blit_grounded("togepi_walk3", 1, 2, 233, 294, 92, s_mg_ans == 1, s_mg_pick == s_mg_ans ? 14 : 0, true, NULL);
        else draw_pet_pose(1, 233, 294, 92, s_mg_ans == 1, s_mg_pick == s_mg_ans ? 14 : 0, NULL);
        for (int i = 0; i < 5; i++) {                   /* one dot per round: green won, red lost */
            int cx = 233 + (i - 2) * 26;
            bool cur = i + 1 == s_mg_round;
            if (cur) tgfx_fill_circle(cx, 80, 10, 255, 255, 255, 255);
            if (s_mg_hist[i] == 1) tgfx_fill_circle(cx, 80, 7, 34, 197, 94, 255);
            else if (s_mg_hist[i] == 2) tgfx_fill_circle(cx, 80, 7, 239, 68, 68, 255);
            else tgfx_fill_circle(cx, 80, 7, 71, 85, 105, 255);
        }
        int bob = (int)(sinf(t * 0.009f) * 4.0f);
        bool rev = (s_mg_phase == 1);
        for (int side = 0; side < 2; side++) {
            int x = side ? 240 : 70;
            bool hit = rev && s_mg_ans == side;
            tgfx_fill_round_rect(x, 334, 156, 66, 22, 15, 23, 42, 255);
            if (hit) tgfx_fill_round_rect(x + 3, 337, 150, 60, 19, 22, 163, 74, 255);
            else if (rev) tgfx_fill_round_rect(x + 3, 337, 150, 60, 19, 71, 85, 105, 255);
            else tgfx_fill_round_rect(x + 3, 337, 150, 60, 19, side ? 29 : 190, side ? 78 : 24, side ? 216 : 93, 255);
            draw_cute_hand(side ? 350 + bob : 116 - bob, 367, 3, side == 1, hit);
        }

        /* Big cute pointing hand beside Togepi during reveal! */
        if (rev) {
            if (s_mg_ans == 0) draw_cute_hand(142 - bob, 248, 4, false, true);
            else draw_cute_hand(324 + bob, 248, 4, true, true);
        }
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* MINI-GAME 3: MARILL BUBBLE PARTY */
    if (s_mode == MODE_MINI_BUBBLE) {
        if (t < s_go_ms) s_mg_spawn_ms = t;            /* counting down: nothing moves yet */
        else s_mg_time -= dt;
        if (s_mg_time <= 0) {
            finish_game(2, s_mg_score, s_mg_score * 10, "泡泡派對");
            return;
        }
        tgfx_blit_bg("home_marill");
        if (t - s_mg_spawn_ms > 560 && s_drop_cnt < 10) {
            s_mg_spawn_ms = t;
            int r = rand() % 100;
            s_drops[s_drop_cnt++] = (drop_t){ .x = (float)(112 + (rand() % 242)), .y = 368, .vy = 2.4f + (rand() % 10) * 0.15f, .haz = r < 22, .kind = (r >= 22 && r < 42) ? 1 : 0 };
        }
        draw_pet_pose(1, 182, 396, g.stage == 1 ? 54 : 78, false, (int)(fabsf(sinf(t * 0.008f)) * 6), NULL);
        tgfx_blit_grounded("marill", 1, 0, 286, 398, 68, false, (int)(fabsf(sinf(t * 0.008f + 1.4f)) * 6), true, NULL);
        for (int i = s_drop_cnt - 1; i >= 0; i--) {
            s_drops[i].y -= s_drops[i].vy;
            if (s_drops[i].haz) tgfx_blit_grounded("items", 3, 1, (int)s_drops[i].x, (int)s_drops[i].y, 34, false, 0, false, NULL);
            else if (s_drops[i].kind == 1) tgfx_blit_grounded("fx_toys", 2, 0, (int)s_drops[i].x, (int)s_drops[i].y, 34, false, 0, false, NULL);
            else tgfx_blit_grounded("fx_toys", 0, 1, (int)s_drops[i].x, (int)s_drops[i].y, 38, false, 0, false, NULL);
            if (s_drops[i].y < 70) s_drops[i] = s_drops[--s_drop_cnt];
        }
        draw_game_ring(s_mg_time / 22.0f);
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* ===== 24-HOUR DAILY LIFE ROUTINE (ACTIVE AFTER NTP TIME SYNC) ===== */
    if (s_loc == LOC_ROOM && s_mode == MODE_PET && !s_bath && s_food_item < 0 && t >= s_routine_pause_until_ms) {
        struct tm tm_i;
        if (clock_valid(&tm_i)) {
            int mins = tm_i.tm_hour * 60 + tm_i.tm_min;
            int slot;
            if (mins >= 420 && mins < 540)       slot = 0; /* 07:00-08:59 Wake up & Breakfast */
            else if (mins >= 540 && mins < 720)  slot = 1; /* 09:00-11:59 Morning Play */
            else if (mins >= 720 && mins < 810)  slot = 2; /* 12:00-13:29 Lunchtime */
            else if (mins >= 810 && mins < 900)  slot = 3; /* 13:30-14:59 Afternoon Nap */
            else if (mins >= 900 && mins < 1080) slot = 4; /* 15:00-17:59 Afternoon Play */
            else if (mins >= 1080 && mins < 1260)slot = 5; /* 18:00-20:59 Dinner & Wind-down */
            else                                 slot = 6; /* 21:00-06:59 Night Sleep */

            if (slot != s_routine_slot) {
                s_routine_slot = slot;
                s_routine_next_act_ms = t + 4000;
                if (slot == 0) {
                    g.lights_off = 0; s_want_bed = false; s_in_bed = false;
                    s_ptx = ROOM_TABLE_X - 36; s_pty = ROOM_TABLE_Y + 6;
                    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
                    char m[64]; snprintf(m, sizeof(m), "早安！%s起床囉！", pet_name()); show_toast(m, 2600);
                } else if (slot == 1) {
                    g.lights_off = 0; s_want_bed = false; s_in_bed = false;
                    s_ball_on = (g.status != 2 && g.energy >= 15); s_bx = 233; s_by = 320; s_bvx = 3.6f; s_bvy = 2.4f; s_ball_until_ms = t + 7000;
                    show_toast("自己跑去玩球囉！", 2400);
                } else if (slot == 2) {
                    g.lights_off = 0; s_want_bed = false;
                    s_ptx = ROOM_TABLE_X - 36; s_pty = ROOM_TABLE_Y + 6;
                    show_toast("到桌邊等點心囉！", 2400);
                } else if (slot == 3) {
                    g.lights_off = 0; s_want_bed = true;
                    show_toast("午睡時間，休息一下！", 2600);
                } else if (slot == 4) {
                    g.lights_off = 0; s_want_bed = false; s_in_bed = false;
                    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
                    show_toast("睡飽了！一起玩吧！", 2400);
                } else if (slot == 5) {
                    g.lights_off = 0; s_want_bed = false;
                    s_ptx = ROOM_TABLE_X - 36; s_pty = ROOM_TABLE_Y + 6;
                    show_toast("晚餐時間到了！", 2400);
                } else {
                    g.lights_off = 1; s_want_bed = true;
                    show_toast("很晚了，回蛋床睡覺囉！", 2600);
                }
            } else if (t >= s_routine_next_act_ms) {
                s_routine_next_act_ms = t + 35000 + (rand() % 25000);
                if (slot == 0 || slot == 2 || (slot == 5 && mins < 1170)) {
                    /* Mealtime: wander near the dining table */
                    s_ptx = ROOM_TABLE_X - 38 + (rand() % 24);
                    s_pty = ROOM_TABLE_Y + 4 + (rand() % 18);
                    clamp_floor(&s_ptx, &s_pty);
                } else if (slot == 1 || slot == 4) {
                    /* Playtime: occasionally roll the Poké Ball by itself */
                    if (!s_ball_on && g.status != 2 && g.energy >= 15 && (rand() % 100) < 45) {
                        s_ball_on = true; s_bx = ROOM_TOYBOX_X + 20; s_by = ROOM_TOYBOX_Y + 12;
                        s_bvx = 3.8f; s_bvy = 2.6f; s_ball_until_ms = t + 7000;
                    }
                } else if (slot == 3) {
                    s_want_bed = true;
                } else if (slot == 6) {
                    g.lights_off = 1; s_want_bed = true;
                }
            }
        }
    }

    /* ===== NORMAL PET STAGE AI + 2.5D RENDERING ===== */
    if (s_loc != LOC_POKECENTER && !s_bath) {
        if (s_loc == LOC_ROOM && (g.lights_off || s_want_bed)) {
            s_ptx = ROOM_BED_X + 24; s_pty = ROOM_BED_Y + 4;
            struct tm nt;
            bool night = clock_valid(&nt) && (nt.tm_hour >= 21 || nt.tm_hour < 7);
            if (s_in_bed && g.energy >= 100 && !night && s_routine_slot != 3 && t - s_bed_ms > 600000) {
                wake_pet();
                togepi_hw_play_cry(STAGE_CRIES[g.stage]);
                show_toast("睡飽了，精神百倍！", 2400);
            } else if (s_in_bed || hypotf(s_px - s_ptx, s_py - s_pty) < 12) {
                if (!s_in_bed) s_bed_ms = t;
                s_in_bed = true; s_px = ROOM_BED_X; s_py = ROOM_BED_Y;
            }
        } else {
            s_in_bed = false;
            if (s_food_item >= 0) {
                s_ptx = (s_loc == LOC_ROOM) ? (ROOM_TABLE_X - 36) : 240;
                s_pty = (s_loc == LOC_ROOM) ? (ROOM_TABLE_Y + 6) : 352;
                if (hypotf(s_px - s_ptx, s_py - s_pty) < 12 && t >= s_food_next_ms) {
                    s_food_bites--; s_food_next_ms = t + 680; s_pose = 2; s_pose_until_ms = t + 550; s_pdir = 3;
                    togepi_hw_play_tone(420, 45);
                    if (s_food_bites <= 0) {
                        int k = s_food_item; s_food_item = -1;
                        add_xp(4);
                        mission_event(MI_FEED);
                        if (k == 5) { if (g.level < 99) g.level++; show_toast("吃了神奇糖果！等級提升！", 2600); }
                        else if (k == 1) { g.fav_found = 1; g.hunger = (g.hunger + 48 > 100) ? 100 : g.hunger + 48; g.happy = (g.happy + 28 > 100) ? 100 : g.happy + 28; show_toast("發現最愛樹果：文柚果！", 2800); }
                        else { g.hunger = (g.hunger + 28 > 100) ? 100 : g.hunger + 28; g.happy = (g.happy + (k == 2 ? 32 : 14) > 100) ? 100 : g.happy + (k == 2 ? 32 : 14); show_toast("好好吃！全部吃光光！", 2200); }
                        if (s_loc == LOC_ROOM && g.poops < 3 && (rand() % 100) < 40) g.poops++;
                        togepi_hw_play_cry(STAGE_CRIES[g.stage]); state_save();
                    }
                }
            } else if (s_ball_on && t < s_ball_until_ms) {
                s_ptx = s_bx; s_pty = s_by;
                s_bx += s_bvx; s_by += s_bvy; s_bvx *= 0.95f; s_bvy *= 0.95f;
                clamp_floor(&s_bx, &s_by);
                if (hypotf(s_px - s_bx, s_py - s_by) < 26) { s_bvx = (float)((rand() % 13) - 6); s_bvy = (float)((rand() % 9) - 4); togepi_hw_play_tone(880, 35); }
            } else {
                s_ball_on = false;
                if (hypotf(s_ptx - s_px, s_pty - s_py) < 5 && (rand() % 100) < 2) {
                    s_ptx = 148 + (rand() % 170); s_pty = 278 + (rand() % 104); clamp_floor(&s_ptx, &s_pty);
                }
            }
        }
        if (!s_in_bed) {
            float dx = s_ptx - s_px, dy = s_pty - s_py, d = hypotf(dx, dy);
            if (d >= 5.0f) {
                float spd = (s_food_item >= 0 || s_ball_on || s_want_bed) ? 2.4f : 1.5f;
                s_px += (dx / d) * spd; s_py += (dy / d) * spd; s_pdist += spd;
                s_pdir = (fabsf(dy) > fabsf(dx)) ? ((dy < 0) ? 1 : 0) : ((dx < 0) ? 2 : 3);
            }
        }
        /* Friend autonomous walk */
        if (!g.lights_off) {
            float fdx = s_ftx - s_fx, fdy = s_fty - s_fy, fd = hypotf(fdx, fdy);
            if (fd >= 6.0f) {
                s_fx += (fdx / fd) * 1.4f; s_fy += (fdy / fd) * 1.4f; s_fdist += 1.4f;
                s_fdir = (fabsf(fdy) > fabsf(fdx)) ? ((fdy < 0) ? 1 : 0) : ((fdx < 0) ? 2 : 3);
            } else if ((rand() % 100) < 2) {
                s_ftx = 154 + (rand() % 162); s_fty = 278 + (rand() % 104); clamp_floor(&s_ftx, &s_fty);
            }
            /* Baby companion walk (Pichu / new Eevee / Azurill) */
            float cd = hypotf(s_cx - s_fx, s_cy - s_fy);
            if (cd > 68.0f || (hypotf(s_ctx - s_cx, s_cty - s_cy) < 6.0f && (rand() % 100) < 3)) {
                s_ctx = s_fx + ((s_cx >= s_fx) ? 42.0f : -42.0f);
                s_cty = s_fy + (float)((rand() % 24) - 12);
                clamp_floor(&s_ctx, &s_cty);
            }
            float cdx = s_ctx - s_cx, cdy = s_cty - s_cy, cdist = hypotf(cdx, cdy);
            if (cdist >= 5.0f) {
                s_cx += (cdx / cdist) * 1.45f; s_cy += (cdy / cdist) * 1.45f; s_cdist += 1.45f;
                s_cdir = (fabsf(cdy) > fabsf(cdx)) ? ((cdy < 0) ? 1 : 0) : ((cdx < 0) ? 2 : 3);
            }
        }
    }

    /* Draw Background */
    const char *bg = SEASON_BG[g.season];
    if (s_loc == LOC_POKECENTER) bg = "bg_pokecenter";
    else if (s_loc == LOC_HOME_MARILL) bg = "home_marill";
    else if (s_loc == LOC_HOME_PIKACHU) bg = "home_pikachu";
    else if (s_loc == LOC_HOME_CERULEAN) bg = "home_cerulean";
    else if (s_loc == LOC_HOME_EEVEE) bg = "home_eevee";
    else if (s_loc == LOC_MEADOW) bg = "bg_day";
    if (s_loc == LOC_ROOM && g.lights_off && !s_bath) {
        char nk[32];
        snprintf(nk, sizeof(nk), "%s#n", bg);
        tgfx_blit_bg(nk);
    } else tgfx_blit_bg(bg);

    if (s_loc == LOC_POKECENTER) {
        for (int i = 0; i < s_pc_cnt; i++) {
            int fid = s_pc_vis[i];
            int vx = (i == 0) ? 126 : 340;
            tgfx_blit_grounded(resolve_friend_key(fid), 0, 0, vx, 266, (resolve_friend_vh(fid) * 9) / 10, i == 0, (int)(fabsf(sinf(t * 0.004f + i)) * 2), true, NULL);
        }
        draw_pet(233, 272, t, false, NULL);
    } else if (s_bath) {
        tgfx_blit_grounded("furniture", 1, 1, ROOM_TUB_X, ROOM_TUB_Y, VIS_H_TUB, false, 0, false, NULL);
        tgfx_clip_t tub_clip = { ROOM_TUB_X - 58, ROOM_TUB_Y - 110, ROOM_TUB_X + 58, ROOM_TUB_Y - 28 };
        if (g.stage == 1) tgfx_blit_grounded("togepi_mood", s_bath_prog > 35 ? 1 : 0, 1, ROOM_TUB_X - 12, ROOM_TUB_Y - 23, 52, false, (int)(sinf(t * 0.006f) * 2), false, &tub_clip);
        else tgfx_blit_grounded(g.stage == 2 ? "togetic" : "togekiss", s_bath_prog > 35 ? 1 : 0, 0, ROOM_TUB_X - 8, ROOM_TUB_Y - 12, 78, false, (int)(sinf(t * 0.006f) * 2), false, &tub_clip);
        tgfx_blit_grounded("tub_front", 0, 0, ROOM_TUB_X, ROOM_TUB_Y, VIS_H_TUB, false, 0, false, NULL);
        tgfx_blit_grounded("fx_toys", 0, 1, ROOM_TUB_X - 20, ROOM_TUB_Y - 28, 13, false, 0, false, NULL);
        tgfx_blit_grounded("fx_toys", 0, 1, ROOM_TUB_X + 4,  ROOM_TUB_Y - 28, 12, false, 0, false, NULL);
        tgfx_fill_rect_alpha(143, 62, 180, 12, 15, 23, 42, 200);          /* scrub progress */
        tgfx_fill_rect_alpha(145, 64, (int)(176 * fminf(s_bath_prog, 100.0f) / 100.0f), 8, 56, 189, 248, 255);
    } else {
        if (s_loc == LOC_ROOM) {
            int hc = holiday_cell();
            if (hc >= 0) tgfx_blit_grounded("holiday", hc % 2, hc / 2, ROOM_HOLIDAY_X, ROOM_HOLIDAY_Y, VIS_H_HOLIDAY, false, 0, false, NULL);
            tgfx_blit_grounded("furniture", 0, 1, ROOM_TOYBOX_X, ROOM_TOYBOX_Y, VIS_H_TOYBOX, false, 0, false, NULL);
            tgfx_blit_grounded("furniture", 0, 0, ROOM_BED_X, ROOM_BED_Y, VIS_H_BED, false, 0, false, NULL);
            if (s_in_bed) {
                tgfx_clip_t bed_clip = { ROOM_BED_X - 42, ROOM_BED_Y - 95, ROOM_BED_X + 42, ROOM_BED_Y - 9 };
                draw_pet(ROOM_BED_X - 6, ROOM_BED_Y - 12, t, true, &bed_clip);
                tgfx_blit_grounded("bed_front", 0, 0, ROOM_BED_X, ROOM_BED_Y, VIS_H_BED, false, 0, false, NULL);
                tgfx_blit_grounded("fx_toys", 1, 1, ROOM_BED_X + 34, ROOM_BED_Y - 62 - (int)(sinf(t * 0.002f) * 5), 24, false, 0, false, NULL);
            }
            tgfx_blit_grounded("furniture", 1, 0, ROOM_TABLE_X, ROOM_TABLE_Y, VIS_H_TABLE, false, 0, false, NULL);
            if (s_food_item >= 0) {
                tgfx_blit_grounded(s_food_item == 5 ? "events" : "items", s_food_item == 5 ? 0 : s_food_item, s_food_item == 5 ? 1 : 0, ROOM_TABLE_X - 4, ROOM_TABLE_Y - 24, 24, false, 0, false, NULL);
            }
            static const int PX[3] = { 174, 278, 224 };
            static const int PY[3] = { 360, 368, 378 };
            for (int i = 0; i < g.poops; i++) {
                tgfx_blit_grounded("tama_care", 0, 0, PX[i], PY[i], 26, false, 0, true, NULL);
            }
        } else if (s_loc == LOC_HOME_CERULEAN) {
            int sx = 246 + (int)(sinf(t * 0.0013f) * 50.0f);
            int sy = 216 + (int)(cosf(t * 0.0021f) * 5.0f);
            tgfx_clip_t pool_clip = { 124, 150, 342, sy };
            if (g.staryu_starmie) {
                int col = (int)((t / 260) % 3);
                tgfx_blit_grounded("starmie_walk3", col, 0, sx, sy + 18, 82, false, 0, false, &pool_clip);
            } else {
                int f = (int)((t / 150) % 4);
                tgfx_blit_grounded("staryu_move", f % 2, f / 2, sx, sy + 14, 68, false, 0, false, &pool_clip);
            }
            tgfx_draw_ellipse_outline(sx, sy, 22, 5, tgfx_rgb565(224, 242, 254));
            tgfx_blit_grounded("misty_joy", 0, 1, 108, 336, 148, false, 0, true, NULL);
            tgfx_blit_grounded("fx_toys", 1, 0, 108, 178 + (int)(sinf(t * 0.005f) * 3), 16, false, 0, false, NULL);
        }

        if (s_ball_on) tgfx_blit_grounded("fx_toys", 0, 0, (int)s_bx, (int)s_by, 20, false, 0, true, NULL);

        int fid = (s_loc == LOC_HOME_MARILL) ? 0 : (s_loc == LOC_HOME_PIKACHU) ? 1 : (s_loc == LOC_HOME_EEVEE) ? 2 : (s_loc == LOC_HOME_CERULEAN) ? 3 : g.friend_idx;
        const char *ckey = get_companion_key(fid);
        if (s_py < s_fy) {
            if (!s_in_bed) draw_pet((int)s_px, (int)s_py, t, false, NULL);
            draw_friend(fid, (int)s_fx, (int)s_fy, t);
        } else {
            draw_friend(fid, (int)s_fx, (int)s_fy, t);
            if (!s_in_bed) draw_pet((int)s_px, (int)s_py, t, false, NULL);
        }
        if (ckey) draw_companion(ckey, (int)s_cx, (int)s_cy);

        /* Poké Ball Throw Arc & Summoned Pokémon VFX */
        if (s_pball_start_ms > 0) {
            int64_t dt = t - s_pball_start_ms;
            if (dt < 460) {
                float u = dt / 460.0f;
                int bx = (int)(s_pball_sx + (s_pball_tx - s_pball_sx) * u);
                int arc = (int)(sinf(u * 3.14159f) * 86.0f);
                int by = (int)(s_pball_sy + (s_pball_ty - s_pball_sy) * u) - arc;
                tgfx_blit_grounded("fx_toys", 0, 0, bx, by + 12, 24, false, 0, false, NULL);
            } else if (dt < 880) {
                if (!s_pball_popped) {
                    s_pball_popped = true;
                    s_summon_until_ms = t + 6500;
                    togepi_hw_play_tone(1320, 90);
                    if (s_summon_kind == 1) togepi_hw_play_cry("jigglypuff");
                }
                int r = 14 + (int)(((dt - 460) / 420.0f) * 44.0f);
                tgfx_draw_ellipse_outline((int)s_pball_tx, (int)s_pball_ty, r, r / 3, tgfx_rgb565(254, 202, 202));
            } else {
                s_pball_start_ms = 0;
            }
        }
        if (s_summon_until_ms > 0 && t < s_summon_until_ms) {
            if (s_summon_kind == 1) tgfx_blit_grounded("events", 1, 0, 294, 338, 72, false, (int)(fabsf(sinf(t * 0.006f)) * 5), true, NULL);
            else if (s_summon_kind == 2) tgfx_blit_grounded("specials", 1, 0, 294, 334, 104, false, 0, true, NULL);
        }
    }

    /* 4 Bezel-Hugging Tamagotchi Status Rim Arcs */
    if (s_loc == LOC_ROOM && !s_bath) {               /* guests see the place, not the gauges */
    tgfx_draw_arc_rim(2.58f, 3.61f, g.hunger / 100.0f, tgfx_rgb565(251, 146, 60));
    tgfx_draw_arc_rim(-0.47f, 0.56f, g.happy / 100.0f, tgfx_rgb565(244, 114, 182));
    tgfx_draw_arc_rim(1.95f, 2.45f, g.clean / 100.0f, tgfx_rgb565(56, 189, 248));
    tgfx_draw_arc_rim(0.69f, 1.19f, g.energy / 100.0f, tgfx_rgb565(74, 222, 128));

    /* A picture at each arc says what it measures; it blinks when the value is low */
    bool dim = (t / 400) % 2;
    if (g.hunger >= 25 || dim) tgfx_draw_icon(tgfx_icon("items", 0, 24), 24, 233);
    if (g.happy >= 25 || dim)  tgfx_draw_icon(tgfx_icon("fx_toys", 1, 24), 442, 233);
    if (g.clean >= 25 || dim)  tgfx_draw_icon(tgfx_icon("fx_toys", 4, 24), 108, 392);
    if (g.energy >= 25 || dim) tgfx_draw_icon(tgfx_icon("ui_icons", 7, 24), 358, 392);
    }

    /* Thought bubble: the pet shows what it needs, or how it feels */
    if (!s_bath && !s_in_bed && s_food_item < 0 && s_loc != LOC_POKECENTER) {
        bool need = g.status == 2 || g.hunger < 30 || g.clean < 32 || g.energy < 25;
        int64_t phase = t % (need ? 9000 : 26000);
        if (phase < 3200) {
            const lv_image_dsc_t *ic = g.status == 2 ? tgfx_icon("items", 3, 24) : g.hunger < 30 ? tgfx_icon("items", 0, 24) :
                                       g.clean < 32 ? tgfx_icon("fx_toys", 4, 24) : g.energy < 25 ? tgfx_icon("ui_icons", 7, 24) :
                                       g.happy > 60 ? tgfx_icon("fx_toys", 1, 24) : tgfx_icon("fx_toys", 0, 24);
            int bx = (int)s_px + 34, by = (int)s_py - (g.stage == 1 ? 76 : 112);
            tgfx_fill_circle(bx - 20, by + 22, 4, 255, 255, 255, 235);
            tgfx_fill_circle(bx - 14, by + 14, 6, 255, 255, 255, 235);
            tgfx_fill_circle(bx, by, 19, 255, 255, 255, 240);
            tgfx_draw_icon(ic, bx, by);
        }
    }

    if (s_iris_ms) {
        float u = (t - s_iris_ms) / 420.0f;
        if (u >= 1.0f) s_iris_ms = 0;
        else tgfx_iris((int)(240.0f * u * (2.0f - u)));
    }
    lv_obj_invalidate(s_canvas);
}

/* Needs change slowly enough for a normal day: about 5 hours from full to hungry, asleep time costs less */
static void care_minute(uint32_t minute) {
    bool asleep = s_in_bed || g.lights_off;
    if (asleep) {
        g.energy = (g.energy + 2 > 100) ? 100 : g.energy + 2;
        if (minute % 10 == 0 && g.hunger > 25) g.hunger--;
    } else {
        if (minute % 4 == 0 && g.hunger > 0) g.hunger--;
        if (minute % 5 == 0) g.clean = g.clean > 1 + g.poops ? g.clean - 1 - g.poops : 0;
        if (minute % 6 == 0) g.energy = g.energy > 1 ? g.energy - 1 : 0;
        if (minute % 8 == 0 && g.happy > 5) g.happy--;
        if (minute % 4 == 0 && g.happy > 5 && (g.hunger < 25 || g.clean < 30 || g.status > 0)) g.happy -= 2;
    }
    if (g.clean < 32 && g.status == 0) g.status = 1;                                  /* dirty */
    if (g.status == 1 && g.clean >= 60) g.status = 0;
    if (!asleep && g.status < 2 && (g.hunger < 10 || g.clean < 12) && rand() % 100 < 5) g.status = 2;   /* neglected: ill */

    static uint32_t last_call = 0;
    bool need = g.status == 2 || g.hunger < 18 || g.clean < 20 || g.poops >= 2;
    if (need && !asleep && !togepi_hw_display_is_on() && (last_call == 0 || minute - last_call >= 45)) {
        last_call = minute;
        s_care_call = true;                                                           /* at most once per 45 minutes */
    }
}

static void care_task(void *arg) {
    (void)arg;
    uint32_t ticks = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(500));
        state_save_flush_now();
        if (++ticks % 120) continue;
        uint32_t minute = ticks / 120;
        togepi_hw_lock();                     /* the LVGL task changes the same values */
        care_minute(minute);
        togepi_hw_unlock();
        if (minute % 10 == 0) state_save();   /* keeps needs and steps across a power cut */
    }
}

static esp_err_t mount_assets_littlefs(void) {
    esp_vfs_littlefs_conf_t conf = {
        .base_path = "/assets",
        .partition_label = "assets",
        .format_if_mount_failed = false,
        .dont_mount = false
    };
    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS /assets mount failed (%s)", esp_err_to_name(ret));
        return ret;
    }
    size_t total = 0, used = 0;
    esp_littlefs_info("assets", &total, &used);
    ESP_LOGI(TAG, "LittleFS /assets ready: %.2f MB / %.2f MB (%d sheets, %d cries)",
             used / 1048576.0f, total / 1048576.0f, TOGEPI_SPRITE_SHEET_COUNT, TOGEPI_POKEMON_CRY_COUNT);
    return ESP_OK;
}

void app_main(void) {
    ESP_LOGI(TAG, "TogepiOS v" APP_VERSION " booting on Waveshare ESP32-S3-Touch-AMOLED-1.75C");

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }
    state_load();
    mount_assets_littlefs();

    if (!togepi_hw_init() || !tgfx_init()) {
        ESP_LOGE(TAG, "Hardware or GFX init failed!");
        return;
    }
    s_last_act_ms = now_ms();
    srand((unsigned)esp_random());
    apply_settings();

    togepi_hw_lock();
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_canvas = lv_canvas_create(scr);
    lv_canvas_set_buffer(s_canvas, tgfx_framebuffer(), 466, 466, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, 0, 0);
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_canvas, on_canvas_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_canvas, on_canvas_touch, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_canvas, on_canvas_touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_canvas, on_canvas_touch, LV_EVENT_LONG_PRESSED, NULL);

    /* Top Pokédex Status Pill */
    s_hud_pill = lv_label_create(scr);
    lv_label_set_text(s_hud_pill, "--:--");
    lv_obj_set_style_bg_color(s_hud_pill, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_hud_pill, LV_OPA_70, 0);
    lv_obj_set_style_border_color(s_hud_pill, lv_color_hex(0x475569), 0);
    lv_obj_set_style_border_width(s_hud_pill, 2, 0);
    lv_obj_set_style_radius(s_hud_pill, 14, 0);
    lv_obj_set_style_pad_hor(s_hud_pill, 14, 0);
    lv_obj_set_style_pad_ver(s_hud_pill, 4, 0);
    lv_obj_set_style_text_color(s_hud_pill, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(s_hud_pill, &togepi_font_tc_16, 0);
    lv_obj_align(s_hud_pill, LV_ALIGN_TOP_MID, 0, 14);

    /* Center Big Digital Clock for Watch AOD Mode */
    s_watch_time_lbl = lv_label_create(scr);
    lv_label_set_text(s_watch_time_lbl, "12:00");
    lv_obj_set_style_text_color(s_watch_time_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(s_watch_time_lbl, &lv_font_montserrat_48, 0);
    lv_obj_align(s_watch_time_lbl, LV_ALIGN_CENTER, 0, -68);
    lv_obj_add_flag(s_watch_time_lbl, LV_OBJ_FLAG_HIDDEN);

    s_watch_date_lbl = lv_label_create(scr);
    lv_label_set_text(s_watch_date_lbl, "");
    lv_obj_set_style_text_color(s_watch_date_lbl, lv_color_hex(0x93C5FD), 0);
    lv_obj_set_style_text_font(s_watch_date_lbl, &togepi_font_tc_20, 0);
    lv_obj_align(s_watch_date_lbl, LV_ALIGN_CENTER, 0, -20);
    lv_obj_add_flag(s_watch_date_lbl, LV_OBJ_FLAG_HIDDEN);

    s_watch_info_lbl = lv_label_create(scr);
    lv_label_set_text(s_watch_info_lbl, "電量 92%  0步");
    lv_obj_set_style_text_color(s_watch_info_lbl, lv_color_hex(0xCBD5E1), 0);
    lv_obj_set_style_text_font(s_watch_info_lbl, &togepi_font_tc_16, 0);
    lv_obj_align(s_watch_info_lbl, LV_ALIGN_CENTER, 0, 14);
    lv_obj_add_flag(s_watch_info_lbl, LV_OBJ_FLAG_HIDDEN);

    s_watch_next_lbl = lv_label_create(scr);
    lv_label_set_long_mode(s_watch_next_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_watch_next_lbl, 340, 23);
    lv_label_set_text(s_watch_next_lbl, "");
    lv_obj_set_style_text_align(s_watch_next_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_watch_next_lbl, lv_color_hex(0xFEF08A), 0);
    lv_obj_set_style_text_font(s_watch_next_lbl, &togepi_font_tc_16, 0);
    lv_obj_add_flag(s_watch_next_lbl, LV_OBJ_FLAG_HIDDEN);

    /* Obvious Floating Return-to-Room Button (visible when visiting friends / Poké Center / bath) */
    s_home_btn = lv_btn_create(scr);
    lv_obj_set_size(s_home_btn, 136, 40);
    lv_obj_align(s_home_btn, LV_ALIGN_BOTTOM_MID, 0, -18);
    lv_obj_set_style_bg_color(s_home_btn, lv_color_hex(0xDC2626), 0);
    lv_obj_set_style_border_color(s_home_btn, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(s_home_btn, 2, 0);
    lv_obj_set_style_radius(s_home_btn, 20, 0);
    lv_obj_add_event_cb(s_home_btn, on_go_home_btn, LV_EVENT_CLICKED, NULL);
    lv_obj_t *hb_lbl = lv_label_create(s_home_btn);
    lv_label_set_text(hb_lbl, "回房間");
    lv_obj_set_style_text_color(hb_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(hb_lbl, &togepi_font_tc_16, 0);
    lv_obj_center(hb_lbl);
    lv_obj_add_flag(s_home_btn, LV_OBJ_FLAG_HIDDEN);

    /* Cute Left / Right Labels for Metronome Guess Mini-Game */
    s_guess_l_lbl = lv_label_create(scr);
    lv_label_set_text(s_guess_l_lbl, "左");
    lv_obj_set_style_text_color(s_guess_l_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(s_guess_l_lbl, &togepi_font_tc_20, 0);
    lv_obj_set_pos(s_guess_l_lbl, 174, 353);
    lv_obj_add_flag(s_guess_l_lbl, LV_OBJ_FLAG_HIDDEN);

    s_guess_r_lbl = lv_label_create(scr);
    lv_label_set_text(s_guess_r_lbl, "右");
    lv_obj_set_style_text_color(s_guess_r_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(s_guess_r_lbl, &togepi_font_tc_20, 0);
    lv_obj_set_pos(s_guess_r_lbl, 268, 353);
    lv_obj_add_flag(s_guess_r_lbl, LV_OBJ_FLAG_HIDDEN);

    s_game_lbl = lv_label_create(scr);
    lv_label_set_text(s_game_lbl, "");
    lv_obj_set_style_text_font(s_game_lbl, &togepi_font_tc_20, 0);
    lv_obj_set_style_text_color(s_game_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_color(s_game_lbl, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_game_lbl, LV_OPA_80, 0);
    lv_obj_set_style_radius(s_game_lbl, 18, 0);
    lv_obj_set_style_pad_hor(s_game_lbl, 18, 0);
    lv_obj_set_style_pad_ver(s_game_lbl, 5, 0);
    lv_obj_align(s_game_lbl, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_add_flag(s_game_lbl, LV_OBJ_FLAG_HIDDEN);

    s_count_lbl = lv_label_create(scr);
    lv_label_set_text(s_count_lbl, "3");
    lv_obj_set_style_text_font(s_count_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_count_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(s_count_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(s_count_lbl, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_count_lbl, LV_OPA_80, 0);
    lv_obj_set_style_radius(s_count_lbl, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_ver(s_count_lbl, 22, 0);
    lv_obj_set_size(s_count_lbl, 98, 98);
    lv_obj_align(s_count_lbl, LV_ALIGN_CENTER, 0, -20);
    lv_obj_add_flag(s_count_lbl, LV_OBJ_FLAG_HIDDEN);

    s_pop_lbl = lv_label_create(scr);
    lv_label_set_text(s_pop_lbl, "");
    lv_obj_set_style_text_font(s_pop_lbl, &togepi_font_tc_20, 0);
    lv_obj_set_style_bg_color(s_pop_lbl, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_pop_lbl, LV_OPA_70, 0);
    lv_obj_set_style_radius(s_pop_lbl, 12, 0);
    lv_obj_set_style_pad_hor(s_pop_lbl, 9, 0);
    lv_obj_add_flag(s_pop_lbl, LV_OBJ_FLAG_HIDDEN);

    /* Bottom Toast Pill (round-screen safe wrap & position) */
    s_toast_lbl = lv_label_create(scr);
    lv_label_set_long_mode(s_toast_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_max_width(s_toast_lbl, 268, 0);
    lv_obj_set_style_text_align(s_toast_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(s_toast_lbl, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_toast_lbl, LV_OPA_80, 0);
    lv_obj_set_style_radius(s_toast_lbl, 14, 0);
    lv_obj_set_style_pad_hor(s_toast_lbl, 14, 0);
    lv_obj_set_style_pad_ver(s_toast_lbl, 6, 0);
    lv_obj_set_style_text_color(s_toast_lbl, lv_color_hex(0xFEF08A), 0);
    lv_obj_set_style_text_font(s_toast_lbl, &togepi_font_tc_16, 0);
    lv_obj_align(s_toast_lbl, LV_ALIGN_BOTTOM_MID, 0, -46);
    lv_obj_add_flag(s_toast_lbl, LV_OBJ_FLAG_HIDDEN);

    /* RPG Portrait Dialogue Box (auto-hides when menus open) */
    s_dlg_box = lv_obj_create(scr);
    lv_obj_set_size(s_dlg_box, 300, 84);
    lv_obj_align(s_dlg_box, LV_ALIGN_TOP_MID, 0, 62);      /* above the characters instead of on top of them */
    lv_obj_set_style_bg_color(s_dlg_box, lv_color_hex(0xFFFBEB), 0);
    lv_obj_set_style_border_color(s_dlg_box, lv_color_hex(0xDC2626), 0);
    lv_obj_set_style_border_width(s_dlg_box, 3, 0);
    lv_obj_set_style_radius(s_dlg_box, 14, 0);
    lv_obj_set_style_pad_all(s_dlg_box, 10, 0);
    lv_obj_clear_flag(s_dlg_box, LV_OBJ_FLAG_SCROLLABLE);

    s_dlg_title = lv_label_create(s_dlg_box);
    lv_obj_set_style_text_color(s_dlg_title, lv_color_hex(0xDC2626), 0);
    lv_obj_set_style_text_font(s_dlg_title, &togepi_font_tc_16, 0);
    lv_obj_align(s_dlg_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_dlg_body = lv_label_create(s_dlg_box);
    lv_label_set_long_mode(s_dlg_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_dlg_body, 276);
    lv_obj_set_style_text_color(s_dlg_body, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_text_font(s_dlg_body, &togepi_font_tc_16, 0);
    lv_obj_align(s_dlg_body, LV_ALIGN_TOP_LEFT, 0, 24);
    lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);

    /* Transparent layer above everything while the screen is off: the waking touch presses nothing */
    s_shield = lv_obj_create(scr);
    lv_obj_remove_style_all(s_shield);
    lv_obj_set_size(s_shield, 466, 466);
    lv_obj_add_flag(s_shield, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_shield, on_shield, LV_EVENT_CLICKED, NULL);

    lv_timer_create(frame_tick_cb, 50, NULL);
    if (togepi_hw_setup_mode()) open_portal_screen();
    else show_toast(togepi_hw_crash_note()[0] ? togepi_hw_crash_note() : "v" APP_VERSION "｜長按夥伴可以對話", 4000);
    togepi_hw_unlock();

    xTaskCreate(care_task, "care_loop", 4096, NULL, 3, NULL);
    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
}
