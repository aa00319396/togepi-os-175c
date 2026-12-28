/**
 * TogepiOS v1.0 — Full Real-Hardware Firmware for Waveshare ESP32-S3-Touch-AMOLED-1.75C
 * -------------------------------------------------------------------------------------
 * - 466x466 CO5300 AMOLED + CST9217 Touch + AXP2101 19.6h Power Save + ES8311 Official Cries
 * - 48 Pre-converted LVGL v9 RGB565/RGB565A8 .bin sprites + 11 16kHz PCM .wav cries in LittleFS
 * - Complete 2.5D Room (Egg Bed, Bubble Bath, Berry Table, Toybox, Room Poops, 4 Seasons)
 * - 4 Friend Homes (Marill Cottage, Pikachu, Cerulean Gym + Misty 2-Turn Chat, Eevee) + Poké Center Visitors
 * - 3 Mini-Games (Berry Run, Metronome Guess, Marill Bubble Party) + Tamagotchi Care + 8 Pokédex Apps
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_littlefs.h"
#include "lvgl.h"

#include "assets_manifest.h"
#include "togepi_hw.h"
#include "togepi_gfx.h"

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
    uint8_t  discipline;    /* 0..100 */
    uint8_t  friendship;    /* 0..255 */
    uint16_t weight_dg;     /* 15 = 1.5kg */
    uint16_t level;
    uint32_t coins;
    uint32_t steps;
    uint8_t  season;        /* 0=spring, 1=summer, 2=autumn, 3=winter */
    uint8_t  friend_idx;    /* 0=marill, 1=pikachu, 2=eevee, 3=psyduck, 4=staryu */
    uint8_t  poops;         /* 0..3 */
    uint8_t  status;        /* 0=normal, 1=dirty, 2=sick */
    uint8_t  fav_found;
    uint8_t  lights_off;
    uint8_t  everstone;
    uint8_t  soothe_bell;
    uint16_t sleep_sec;     /* 45 / 15 / 0 */
    uint8_t  items[6];      /* 0:oran, 1:sitrus, 2:pokepuff, 3:potion, 4:shiny_stone, 5:rare_candy */
    uint8_t  buddy_bond[5]; /* 0..100: marill, pikachu, eevee, psyduck, staryu */
    uint8_t  eevee_sylveon; /* 0=Eevee, 1=Sylveon (+new Eevee!) */
    uint8_t  eevee_everstone;
    uint8_t  staryu_starmie;/* 0=Staryu, 1=Starmie */
    uint8_t  staryu_everstone;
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
    .staryu_starmie = 0, .staryu_everstone = 0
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
static lv_obj_t *s_home_btn = NULL;
static lv_obj_t *s_guess_l_lbl = NULL;
static lv_obj_t *s_guess_r_lbl = NULL;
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

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

/* ================= NVS PERSISTENCE ================= */
static volatile bool s_save_dirty = false;

static void state_save(void) {
    s_save_dirty = true;
}

static void state_save_flush_now(void) {
    if (!s_save_dirty) return;
    s_save_dirty = false;
    save_state_t snap = g;
    nvs_handle_t h;
    if (nvs_open("togepios", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "save_v2", &snap, sizeof(snap));
        nvs_commit(h);
        nvs_close(h);
    }
}
static void state_load(void) {
    nvs_handle_t h;
    size_t sz = sizeof(g);
    if (nvs_open("togepios", NVS_READONLY, &h) == ESP_OK) {
        save_state_t tmp;
        if (nvs_get_blob(h, "save_v2", &tmp, &sz) == ESP_OK && sz == sizeof(g)) g = tmp;
        nvs_close(h);
    }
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
    } else if (fid == 4 && !g.staryu_starmie && next >= 80 && !g.staryu_everstone) {
        g.staryu_starmie = 1;
        togepi_hw_play_cry("starmie");
        show_toast("海星星進化成寶石海星了！", 3600);
        unlocked = true;
    }
    state_save();
    return unlocked;
}

/* ================= UI HELPERS ================= */
static void show_toast(const char *txt, int ms) {
    if (!s_toast_lbl) return;
    lv_label_set_text(s_toast_lbl, txt);
    lv_obj_clear_flag(s_toast_lbl, LV_OBJ_FLAG_HIDDEN);
    s_toast_until_ms = now_ms() + ms;
}

static void show_dialog(const char *speaker, const char *body, int ms, bool persist) {
    if (!s_dlg_box) return;
    lv_label_set_text(s_dlg_title, speaker);
    lv_label_set_text(s_dlg_body, body);
    s_dlg_persist = persist;
    s_dlg_until_ms = persist ? INT64_MAX : (now_ms() + ms);
    if (!s_overlay) lv_obj_clear_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
}

static void hide_dialog(void) {
    s_dlg_persist = false;
    s_dlg_until_ms = 0;
    if (s_dlg_box) lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
}

static void close_overlay(void) {
    if (s_overlay) {
        lv_obj_t *old = s_overlay;
        s_overlay = NULL;
        lv_obj_add_flag(old, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(old, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_delete_async(old);
    }
    if (s_dlg_box && (s_dlg_persist || now_ms() < s_dlg_until_ms)) {
        lv_obj_clear_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *make_overlay_shell(const char *title) {
    close_overlay();
    if (s_dlg_box) lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN); /* Zero overlap with Poké Center dialogue! */
    s_overlay = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_overlay, 466, 466);
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x0B1324), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_90, 0);
    lv_obj_set_style_border_width(s_overlay, 0, 0);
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
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0xF87171), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &togepi_font_tc_16, 0);
    lv_obj_center(l);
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
    s_loc = LOC_ROOM;
    s_mode = MODE_PET;
    s_bath = false;
    s_in_bed = false;
    hide_dialog();
    s_px = 198; s_py = 334; s_ptx = 198; s_pty = 334;
    show_toast("回到波克比房間！", 2000);
}

/* Forward declarations of menus */
static void open_pet_dock(void);
static void open_feed_menu(void);
static void open_play_menu(void);
static void open_games_menu(void);
static void open_visit_menu(void);
static void open_buddy_menu(void);
static void open_status_menu(void);
static void open_shop_menu(void);
static void open_launcher(void);
static void open_pro_tools_menu(void);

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

/* ================= MISTY <-> TOGEPI 2-TURN CONVERSATION ================= */
static void talk_to_misty(void) {
    static const char *M_LINES[4] = {
        "小霞：波克比在道館玩得開心嗎？",
        "小霞：小心可達鴨又頭痛發作喔！",
        "小霞：你看海星星游得有多快！",
        "小霞：你是最可愛的蛋寶可夢了！"
    };
    static const char *T_LINES[4] = {
        "波克比：恰嘰ぷり！(開心地跳向小霞！)",
        "波克比：ぷり！(拉住小霞的手！)",
        "波克比：恰嘰恰嘰！(眼睛閃閃發亮！)",
        "波克比：恰嘰ぷり！(親密度 +12！)"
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
    s_mode = MODE_MINI_BERRY;
    s_mg_score = 0; s_mg_time = 24.0f; s_mg_px = 233; s_mg_tx = 233; s_drop_cnt = 0; s_mg_spawn_ms = 0;
    togepi_hw_play_tone(880, 50);
}

static void start_guess_game(void) {
    close_overlay();
    s_mode = MODE_MINI_GUESS;
    s_mg_round = 1; s_mg_wins = 0; s_mg_phase = 0; s_mg_pick = -1;
    togepi_hw_play_tone(880, 50);
    show_toast("點擊螢幕左邊或右邊猜方向！", 2400);
}

static void start_bubble_game(void) {
    close_overlay();
    s_mode = MODE_MINI_BUBBLE;
    s_mg_score = 0; s_mg_time = 22.0f; s_drop_cnt = 0; s_mg_spawn_ms = 0;
    togepi_hw_play_cry("marill");
    show_toast("戳破泡泡！小心別點到霹靂電球！", 2400);
}

/* ================= MENU CALLBACKS ================= */
static void cb_dock(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    togepi_hw_play_tone(720, 35);
    if (id == 0) open_feed_menu();
    else if (id == 1) {
        close_overlay(); s_loc = LOC_ROOM; g.lights_off = 0; s_in_bed = false; s_want_bed = false;
        s_bath = true; s_bath_prog = 0; hide_dialog();
        show_toast("在浴缸裡搓搓波克比洗澎澎！", 3000);
    } else if (id == 2) {
        close_overlay(); s_loc = LOC_POKECENTER; g.status = 0; g.clean = 100; g.energy = 100;
        s_bath = false; s_in_bed = false;
        s_pc_cnt = 2; s_pc_vis[0] = rand() % 4; s_pc_vis[1] = (s_pc_vis[0] + 1 + (rand() % 3)) % 4;
        togepi_hw_play_cry(STAGE_CRIES[g.stage]);
        show_dialog("喬伊小姐", "已經完全恢復活力囉！點大廳訪客打招呼吧！", 0, true);
        state_save();
    } else if (id == 3) open_play_menu();
    else if (id == 4) {
        close_overlay(); s_pose = 3; s_pose_until_ms = now_ms() + 1800;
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
        else { g.status = 1; g.clean = 22; togepi_hw_play_tone(180, 120); show_toast("揮指功：大爆炸！全身髒兮兮快洗澡！", 2800); }
        state_save();
    } else if (id == 5) open_status_menu();
}

static void cb_feed(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    close_overlay();
    if (g.items[k] == 0) { show_toast("道具用完了！去商店補充吧。", 2400); return; }
    if (k == 3) { /* Potion */
        g.items[3]--; g.status = 0; g.energy = (g.energy + 25 > 100) ? 100 : g.energy + 25;
        togepi_hw_play_tone(1046, 80); show_toast("使用傷藥！恢復健康與 +25 體力！", 2600); state_save(); return;
    }
    if (k < 3 && g.hunger >= 98) { show_toast("已經吃飽囉！樹果先幫你收起來。", 2400); return; }
    g.items[k]--; g.lights_off = 0; s_in_bed = false; s_want_bed = false;
    s_food_item = k; s_food_bites = 3; s_food_next_ms = now_ms() + 450;
    togepi_hw_play_tone(660, 40);
    show_toast("點心放桌上了！波克比跑過去吃囉！", 2400);
    state_save();
}

static void cb_play(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 0) {
        close_overlay(); s_loc = LOC_ROOM; s_ball_on = true; s_bx = 233; s_by = 320;
        s_bvx = 4.2f; s_bvy = 2.8f; s_ball_until_ms = now_ms() + 9000;
        togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("波克比正在追精靈球！", 2200);
    } else if (id == 1) open_games_menu();
    else if (id == 2) open_visit_menu();
    else if (id == 3) open_buddy_menu();
}

static void cb_game(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 0) start_berry_game();
    else if (id == 1) start_guess_game();
    else start_bubble_game();
}

static void cb_visit(lv_event_t *e) {
    int loc = (int)(intptr_t)lv_event_get_user_data(e);
    close_overlay(); s_loc = (location_t)loc; s_in_bed = false; s_bath = false; hide_dialog();
    s_px = 212; s_py = 342; s_ptx = 212; s_pty = 342;
    s_fx = 292; s_fy = 348; s_ftx = 292; s_fty = 348;
    if (s_loc == LOC_HOME_MARILL) {
        togepi_hw_play_cry("marill"); g.energy = (g.energy + 30 > 100) ? 100 : g.energy + 30; g.items[0]++;
        show_toast("來到瑪力露小屋！體力 +30！", 2800);
    } else if (s_loc == LOC_HOME_PIKACHU) {
        togepi_hw_play_cry("pikachu"); g.items[1]++; show_toast("來到皮卡丘家！獲得文柚果 x1！", 2800);
    } else if (s_loc == LOC_HOME_CERULEAN) {
        g.clean = 100; g.status = 0; talk_to_misty();
    } else if (s_loc == LOC_HOME_EEVEE) {
        togepi_hw_play_cry("eevee"); g.items[2]++; g.friendship = (g.friendship + 15 > 255) ? 255 : g.friendship + 15;
        show_toast("來到伊布花房！獲得寶可泡芙 x1！", 2800);
    }
    state_save();
}

static void cb_buddy(lv_event_t *e) {
    g.friend_idx = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    close_overlay(); s_loc = LOC_ROOM; hide_dialog();
    s_fx = 330; s_fy = 278; s_ftx = 270; s_fty = 336;
    togepi_hw_play_cry(FRIEND_IDS[g.friend_idx]);
    show_toast("新夥伴來房間一起玩了！", 2400);
    state_save();
}

static void cb_status(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 0) { /* Praise */
        close_overlay(); g.discipline = (g.discipline + 12 > 100) ? 100 : g.discipline + 12;
        g.happy = (g.happy + 10 > 100) ? 100 : g.happy + 10;
        g.friendship = (g.friendship + 10 > 255) ? 255 : g.friendship + 10;
        togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("稱讚成功！乖巧與開心度上升！", 2600); state_save();
    } else if (id == 1) { /* Evolve */
        if (g.stage < 3) {
            if (g.stage == 2 && g.items[4] == 0) { show_toast("需要從商店購買「光之石」才能進化！", 2400); return; }
            if (g.stage == 2) g.items[4]--;
            g.stage++; togepi_hw_play_cry(STAGE_CRIES[g.stage]);
            close_overlay(); show_toast(g.stage == 2 ? "進化成波克基古了！" : "進化成波克基斯了！", 3000);
        } else {
            g.stage = 1; close_overlay(); show_toast("領養了新的波克比蛋！", 2600);
        }
        state_save();
    } else if (id == 2) open_shop_menu();
}

static void cb_shop(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    static const uint32_t PRICE[5] = { 20, 45, 60, 35, 100 };
    if (g.coins < PRICE[k]) { show_toast("金幣不夠喔！去玩小遊戲賺錢吧！", 2000); return; }
    g.coins -= PRICE[k]; g.items[k]++;
    togepi_hw_play_tone(1318, 60); state_save();
    open_shop_menu();
}

static int64_t s_test_alert_at = 0;

static void togepi_wake_with_alert(const char *sender, const char *body) {
    s_last_act_ms = now_ms();
    s_routine_pause_until_ms = s_last_act_ms + 180000;
    togepi_hw_display_on(true);
    togepi_hw_play_cry("rotom");
    s_mode = MODE_PET;
    lv_obj_t *ov = make_overlay_shell("收到新通知！");
    lv_obj_t *s_lbl = lv_label_create(ov);
    lv_label_set_text(s_lbl, sender);
    lv_obj_set_style_text_color(s_lbl, lv_color_hex(0x4ADE80), 0);
    lv_obj_set_style_text_font(s_lbl, &togepi_font_tc_16, 0);
    lv_obj_align(s_lbl, LV_ALIGN_TOP_MID, 0, 118);

    lv_obj_t *b_lbl = lv_label_create(ov);
    lv_label_set_long_mode(b_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(b_lbl, 310);
    lv_label_set_text(b_lbl, body);
    lv_obj_set_style_text_color(b_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(b_lbl, &togepi_font_tc_16, 0);
    lv_obj_set_style_text_align(b_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(b_lbl, LV_ALIGN_CENTER, 0, 6);

    add_btn(ov, "我知道了", 153, 356, 160, 48, 0xDC2626, on_close_btn, NULL);
}

static void cb_launcher(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    togepi_hw_play_tone(780, 40);
    if (id == 0) { close_overlay(); s_loc = LOC_ROOM; hide_dialog(); s_mode = MODE_PET; }
    else if (id == 1) { /* Rotom AI / Wi-Fi */
        togepi_hw_play_cry("rotom");
        togepi_hw_sync_cloud_async();
        lv_obj_t *ov = make_overlay_shell("洛托姆 AI 助手");
        lv_obj_t *msg = lv_label_create(ov);
        lv_label_set_long_mode(msg, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(msg, 310);
        lv_label_set_text(msg, togepi_hw_get_last_cloud_reply());
        lv_obj_set_style_text_color(msg, lv_color_hex(0xE0F2FE), 0);
        lv_obj_set_style_text_font(msg, &togepi_font_tc_16, 0);
        lv_obj_align(msg, LV_ALIGN_CENTER, 0, -10);
        add_btn(ov, "返回", 173, 388, 120, 42, 0xDC2626, on_close_btn, NULL);
    } else if (id == 2) { /* Season / Weather */
        g.season = (g.season + 1) % 4;
        close_overlay(); s_loc = LOC_ROOM; state_save();
        show_toast("已切換房間季節！", 2200);
    } else if (id == 3) { /* Flashlight */
        close_overlay(); s_mode = MODE_FLASHLIGHT;
    } else if (id == 4) { /* Watch AOD */
        close_overlay(); s_mode = MODE_WATCH;
    } else if (id == 5) { /* Sleep + Wake-on-Message Test */
        close_overlay();
        togepi_hw_display_on(false);
        s_test_alert_at = now_ms() + 4000;
    } else if (id == 6) { /* 1.75C Hardware Pro Tools */
        open_pro_tools_menu();
    } else if (id == 7) { /* Wi-Fi Portal */
        togepi_hw_start_wifi_portal();
        close_overlay(); show_toast("熱點 TogepiOS-175C (192.168.4.1)", 3800);
    }
}

/* ================= MENU BUILDERS (CIRCULAR-SAFE 466x466) ================= */
static void open_pet_dock(void) {
    lv_obj_t *ov = make_overlay_shell("波克比照顧選單");
    add_btn(ov, "餵食",   78, 130, 145, 58, 0xEA580C, cb_dock, (void *)0);
    add_btn(ov, "洗澡",  243, 130, 145, 58, 0x0284C7, cb_dock, (void *)1);
    add_btn(ov, "治療",   78, 204, 145, 58, 0xDB2777, cb_dock, (void *)2);
    add_btn(ov, "玩耍",  243, 204, 145, 58, 0x16A34A, cb_dock, (void *)3);
    add_btn(ov, "揮指功",  78, 278, 145, 58, 0x7C3AED, cb_dock, (void *)4);
    add_btn(ov, "狀態",243, 278, 145, 58, 0xDC2626, cb_dock, (void *)5);
    if (s_loc != LOC_ROOM || s_bath) {
        add_btn(ov, "回波克比房間", 153, 376, 160, 44, 0xDC2626, on_go_home_btn, NULL);
    } else {
        add_btn(ov, "關閉", 173, 376, 120, 44, 0x334155, on_close_btn, NULL);
    }
}

static void open_feed_menu(void) {
    lv_obj_t *ov = make_overlay_shell("樹果與道具");
    char b0[28], b1[28], b2[28], b3[28], b4[28];
    snprintf(b0, sizeof(b0), "橙橙果 x%u", g.items[0]);
    snprintf(b1, sizeof(b1), "文柚果 x%u", g.items[1]);
    snprintf(b2, sizeof(b2), "泡芙 x%u", g.items[2]);
    snprintf(b3, sizeof(b3), "糖果 x%u", g.items[5]);
    snprintf(b4, sizeof(b4), "傷藥治療 x%u", g.items[3]);
    add_btn(ov, b0, 78, 126, 145, 58, 0x0284C7, cb_feed, (void *)0);
    add_btn(ov, b1,243, 126, 145, 58, 0xCA8A04, cb_feed, (void *)1);
    add_btn(ov, b2, 78, 198, 145, 58, 0xDB2777, cb_feed, (void *)2);
    add_btn(ov, b3,243, 198, 145, 58, 0x7C3AED, cb_feed, (void *)5);
    add_btn(ov, b4,113, 272, 240, 52, 0x059669, cb_feed, (void *)3);
    add_btn(ov, "返回", 173, 376, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_play_menu(void) {
    lv_obj_t *ov = make_overlay_shell("玩耍與夥伴");
    add_btn(ov, "丟精靈球",  78, 140, 145, 66, 0xD97706, cb_play, (void *)0);
    add_btn(ov, "小遊戲",    243, 140, 145, 66, 0x16A34A, cb_play, (void *)1);
    add_btn(ov, "拜訪好友",     78, 224, 145, 66, 0x0284C7, cb_play, (void *)2);
    add_btn(ov, "邀請夥伴",  243, 224, 145, 66, 0xDB2777, cb_play, (void *)3);
    add_btn(ov, "返回",       173, 376, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_games_menu(void) {
    lv_obj_t *ov = make_overlay_shell("三款小遊戲");
    add_btn(ov, "1. 草原接樹果",   93, 126, 280, 58, 0x16A34A, cb_game, (void *)0);
    add_btn(ov, "2. 揮指功左右猜",93, 198, 280, 58, 0xD97706, cb_game, (void *)1);
    add_btn(ov, "3. 瑪力露泡泡派對",93, 270, 280, 58, 0x0284C7, cb_game, (void *)2);
    add_btn(ov, "返回",                 173, 376, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_visit_menu(void) {
    lv_obj_t *ov = make_overlay_shell("拜訪好友的家");
    add_btn(ov, "瑪力露小屋",  78, 138, 145, 64, 0x0891B2, cb_visit, (void *)LOC_HOME_MARILL);
    add_btn(ov, "皮卡丘的家",   243, 138, 145, 64, 0xCA8A04, cb_visit, (void *)LOC_HOME_PIKACHU);
    add_btn(ov, "華藍道館",    78, 218, 145, 64, 0x0284C7, cb_visit, (void *)LOC_HOME_CERULEAN);
    add_btn(ov, "伊布花房",   243, 218, 145, 64, 0xDB2777, cb_visit, (void *)LOC_HOME_EEVEE);
    add_btn(ov, "回波克比房間",        153, 376, 160, 44, 0xDC2626, on_go_home_btn, NULL);
}

static void open_buddy_bond_menu(void);

static void cb_bond_act(lv_event_t *e) {
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    if (code == 10) { /* Gift Eevee -> Sylveon + new Eevee */
        if (g.eevee_everstone) {
            togepi_hw_play_cry("eevee");
            show_toast("伊布正帶著不變之石喔！", 2600);
            return;
        }
        g.eevee_sylveon = !g.eevee_sylveon;
        g.buddy_bond[2] = 100;
        g.friend_idx = 2;
        s_loc = LOC_HOME_EEVEE;
        state_save(); close_overlay();
        togepi_hw_play_cry(g.eevee_sylveon ? "sylveon" : "eevee");
        show_toast(g.eevee_sylveon ? "仙子伊布與新伊布加入了！" : "已切換回伊布！", 3400);
        return;
    }
    if (code == 11) { /* Eevee Everstone toggle */
        g.eevee_everstone = !g.eevee_everstone; state_save();
        togepi_hw_play_tone(780, 40);
        open_buddy_bond_menu();
        show_toast(g.eevee_everstone ? "已給伊布不變之石！" : "已取下伊布的不變之石", 2400);
        return;
    }
    if (code == 12) { /* Gift Pikachu (+20 -> Pichu) */
        if (boost_buddy_bond(1, 20)) { s_loc = LOC_HOME_PIKACHU; g.friend_idx = 1; close_overlay(); }
        else { togepi_hw_play_cry("pikachu"); open_buddy_bond_menu(); }
        return;
    }
    if (code == 13) { /* Gift Staryu (+20 -> Starmie) or toggle */
        if (g.staryu_starmie) {
            g.staryu_starmie = 0; state_save(); togepi_hw_play_cry("staryu"); open_buddy_bond_menu();
            show_toast("已切換回海星星！", 2400);
        } else if (g.staryu_everstone) {
            togepi_hw_play_cry("staryu"); show_toast("海星星正帶著不變之石喔！", 2400);
        } else if (boost_buddy_bond(4, 20)) {
            s_loc = LOC_HOME_CERULEAN; close_overlay();
        } else {
            togepi_hw_play_cry("staryu"); open_buddy_bond_menu();
        }
        return;
    }
    if (code == 14) { /* Staryu Everstone toggle */
        g.staryu_everstone = !g.staryu_everstone; state_save();
        togepi_hw_play_tone(780, 40);
        open_buddy_bond_menu();
        return;
    }
    if (code == 15) { /* Gift Marill (+20 -> Azurill) */
        if (boost_buddy_bond(0, 20)) { s_loc = LOC_HOME_MARILL; g.friend_idx = 0; close_overlay(); }
        else { togepi_hw_play_cry("marill"); open_buddy_bond_menu(); }
        return;
    }
    if (code == 99) open_buddy_bond_menu();
}

static void open_buddy_bond_menu(void) {
    lv_obj_t *ov = make_overlay_shell("夥伴送禮與進化");
    char b1[64], b2[64], b3[64], b4[64];
    snprintf(b1, sizeof(b1), g.eevee_sylveon ? "仙子伊布→伊布" : "伊布→仙子伊布");
    snprintf(b2, sizeof(b2), "皮卡丘 %d%% (+皮丘)", g.buddy_bond[1]);
    snprintf(b3, sizeof(b3), g.staryu_starmie ? "寶石海星→海星星" : "海星星 %d%%→進化", g.buddy_bond[4]);
    snprintf(b4, sizeof(b4), "瑪力露 %d%% (+露力麗)", g.buddy_bond[0]);
    add_btn(ov, b1,  56, 108, 198, 52, 0xDB2777, cb_bond_act, (void *)10);
    add_btn(ov, g.eevee_everstone ? "不變石:開" : "不變之石", 262, 108, 148, 52, g.eevee_everstone ? 0xD97706 : 0x475569, cb_bond_act, (void *)11);
    add_btn(ov, b2,  74, 170, 318, 50, 0xCA8A04, cb_bond_act, (void *)12);
    add_btn(ov, b3,  56, 230, 198, 52, 0x7C3AED, cb_bond_act, (void *)13);
    add_btn(ov, g.staryu_everstone ? "不變石:開" : "不變之石", 262, 230, 148, 52, g.staryu_everstone ? 0xD97706 : 0x475569, cb_bond_act, (void *)14);
    add_btn(ov, b4,  74, 292, 318, 50, 0x0891B2, cb_bond_act, (void *)15);
    add_btn(ov, "返回", 173, 368, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_buddy_menu(void) {
    lv_obj_t *ov = make_overlay_shell("邀請夥伴來玩");
    add_btn(ov, g.buddy_bond[0] >= 80 ? "瑪力露+露力麗" : "瑪力露",    74, 108, 152, 52, 0x0284C7, cb_buddy, (void *)0);
    add_btn(ov, g.buddy_bond[1] >= 80 ? "皮卡丘+皮丘" : "皮卡丘",  240, 108, 152, 52, 0xCA8A04, cb_buddy, (void *)1);
    add_btn(ov, g.eevee_sylveon ? "仙子伊布+伊布" : "伊布",           74, 172, 152, 52, 0xDB2777, cb_buddy, (void *)2);
    add_btn(ov, "可達鴨",                                         240, 172, 152, 52, 0xEAB308, cb_buddy, (void *)3);
    add_btn(ov, g.staryu_starmie ? "寶石海星" : "海星星",            74, 236, 152, 52, 0x7C3AED, cb_buddy, (void *)4);
    add_btn(ov, "送禮與進化",                                      240, 236, 152, 52, 0xEC4899, cb_bond_act, (void *)99);
    add_btn(ov, "返回",                                            173, 368, 120, 44, 0x334155, on_close_btn, NULL);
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
    lv_obj_t *ov = make_overlay_shell("波克比狀態");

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
    snprintf(meta, sizeof(meta), "Lv.%u｜%.1fkg｜乖巧:%u%%｜好感:%u｜最愛:%s",
             g.level, g.weight_dg / 10.0f, g.discipline, g.friendship, g.fav_found ? "文柚果" : "???");
    lv_obj_t *ml = lv_label_create(ov);
    lv_label_set_text(ml, meta);
    lv_obj_set_style_text_color(ml, lv_color_hex(0xFEF08A), 0);
    lv_obj_set_style_text_font(ml, &togepi_font_tc_16, 0);
    lv_obj_align(ml, LV_ALIGN_TOP_MID, 0, 218);

    add_btn(ov, "稱讚",  72, 254, 102, 50, 0x16A34A, cb_status, (void *)0);
    add_btn(ov, "進化", 182, 254, 102, 50, 0xD97706, cb_status, (void *)1);
    add_btn(ov, "商店",   292, 254, 102, 50, 0x0284C7, cb_status, (void *)2);
    add_btn(ov, "返回",   173, 376, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_shop_menu(void) {
    char ttl[64];
    snprintf(ttl, sizeof(ttl), "商店 (%luG)", (unsigned long)g.coins);
    lv_obj_t *ov = make_overlay_shell(ttl);
    add_btn(ov, "橙橙果 20G",    78, 126, 145, 54, 0x0284C7, cb_shop, (void *)0);
    add_btn(ov, "文柚果 45G", 243, 126, 145, 54, 0xCA8A04, cb_shop, (void *)1);
    add_btn(ov, "泡芙 60G",    78, 194, 145, 54, 0xDB2777, cb_shop, (void *)2);
    add_btn(ov, "傷藥 35G", 243, 194, 145, 54, 0x059669, cb_shop, (void *)3);
    add_btn(ov, "光之石 100G", 113, 264, 240, 52, 0x7C3AED, cb_shop, (void *)4);
    add_btn(ov, "返回",       173, 376, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_pro_tools_menu(void);

static void cb_pro_tool(lv_event_t *e) {
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    togepi_hw_play_tone(780, 35);
    if (id == 0) { /* QMI8658 Bubble Level */
        float ax = 0, ay = 0, az = 1000;
        togepi_hw_get_accel_mg(&ax, &ay, &az);
        float pitch = atan2f(ax, sqrtf(ay * ay + az * az)) * 57.2958f;
        float roll  = atan2f(ay, sqrtf(ax * ax + az * az)) * 57.2958f;
        lv_obj_t *ov = make_overlay_shell("六軸水平儀");
        char txt[160];
        snprintf(txt, sizeof(txt), "俯仰角：%+.1f°\n橫滾角：%+.1f°\n%s",
                 pitch, roll, (fabsf(pitch) < 2.5f && fabsf(roll) < 2.5f) ? "完全水平！" : "請微調角度");
        lv_obj_t *l = lv_label_create(ov);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_color(l, lv_color_hex(0x4ADE80), 0);
        lv_obj_set_style_text_font(l, &togepi_font_tc_20, 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -10);
        add_btn(ov, "重新整理", 108, 300, 120, 44, 0x0284C7, cb_pro_tool, (void *)0);
        add_btn(ov, "返回",    238, 300, 120, 44, 0x334155, on_close_btn, NULL);
    } else if (id == 1) { /* ES7210 Noise dB Meter */
        float db = togepi_hw_sample_db();
        lv_obj_t *ov = make_overlay_shell("環境分貝計");
        char txt[80];
        snprintf(txt, sizeof(txt), "%.1f dB\n%s", db, db < 50 ? "安靜室內" : db < 72 ? "一般音量" : "環境偏吵！");
        lv_obj_t *l = lv_label_create(ov);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_color(l, lv_color_hex(db < 72 ? 0x38BDF8 : 0xF87171), 0);
        lv_obj_set_style_text_font(l, &togepi_font_tc_20, 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -12);
        add_btn(ov, "重新量測", 108, 300, 120, 44, 0x16A34A, cb_pro_tool, (void *)1);
        add_btn(ov, "返回",    238, 300, 120, 44, 0x334155, on_close_btn, NULL);
    } else if (id == 2) { /* ES7210 4s Voice Memo Record */
        close_overlay();
        show_toast("正在錄製 4 秒語音備忘...", 4200);
        togepi_hw_record_voice_memo(4);
        togepi_hw_play_tone(1046, 70);
        show_toast("已儲存語音備忘錄！", 2600);
    } else if (id == 3) { /* ES8311 Play Voice Memo */
        close_overlay();
        togepi_hw_play_voice_memo();
        show_toast("正在播放語音備忘...", 2800);
    } else if (id == 4) { /* Offline 6-Digit TOTP 2FA */
        uint32_t left = 30;
        uint32_t code = togepi_hw_compute_totp(&left);
        lv_obj_t *ov = make_overlay_shell("離線 2FA 驗證碼");
        char txt[72];
        snprintf(txt, sizeof(txt), "%03lu %03lu\n%lu 秒後更新", (unsigned long)(code / 1000), (unsigned long)(code % 1000), (unsigned long)left);
        lv_obj_t *l = lv_label_create(ov);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_color(l, lv_color_hex(0xFEF08A), 0);
        lv_obj_set_style_text_font(l, &togepi_font_tc_20, 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -12);
        add_btn(ov, "重新整理", 108, 300, 120, 44, 0x7C3AED, cb_pro_tool, (void *)4);
        add_btn(ov, "返回",    238, 300, 120, 44, 0x334155, on_close_btn, NULL);
    } else if (id == 5) { /* Mute Toggle */
        togepi_hw_set_muted(!togepi_hw_is_muted());
        close_overlay(); show_toast(togepi_hw_is_muted() ? "音效：已靜音" : "音效：開啟", 2000);
    }
}

static void open_pro_tools_menu(void) {
    lv_obj_t *ov = make_overlay_shell("實用小工具");
    add_btn(ov, "水平儀",    78, 126, 145, 56, 0x16A34A, cb_pro_tool, (void *)0);
    add_btn(ov, "分貝計",  243, 126, 145, 56, 0x0284C7, cb_pro_tool, (void *)1);
    add_btn(ov, "錄音 4 秒", 78, 196, 145, 56, 0xDC2626, cb_pro_tool, (void *)2);
    add_btn(ov, "播錄音", 243, 196, 145, 56, 0xD97706, cb_pro_tool, (void *)3);
    add_btn(ov, "2FA 碼",   78, 266, 145, 56, 0x7C3AED, cb_pro_tool, (void *)4);
    add_btn(ov, togepi_hw_is_muted() ? "音效:關" : "音效:開", 243, 266, 145, 56, 0x475569, cb_pro_tool, (void *)5);
    add_btn(ov, "返回",      173, 376, 120, 44, 0x334155, on_close_btn, NULL);
}

static void open_launcher(void) {
    lv_obj_t *ov = make_overlay_shell("波克比圖鑑 OS");
    add_btn(ov, "寵物房間",   78, 110, 145, 50, 0xDC2626, cb_launcher, (void *)0);
    add_btn(ov, "洛托姆 AI",  243, 110, 145, 50, 0x0284C7, cb_launcher, (void *)1);
    add_btn(ov, "切換季節",     78, 172, 145, 50, 0x16A34A, cb_launcher, (void *)2);
    add_btn(ov, "手電筒",243, 172, 145, 50, 0xCA8A04, cb_launcher, (void *)3);
    add_btn(ov, "時鐘模式",  78, 234, 145, 50, 0x475569, cb_launcher, (void *)4);
    add_btn(ov, "休眠測試",243, 234, 145, 50, 0x1E293B, cb_launcher, (void *)5);
    add_btn(ov, "實用工具",  78, 296, 145, 50, 0x7C3AED, cb_launcher, (void *)6);
    add_btn(ov, "Wi-Fi 設定",  243, 296, 145, 50, 0x0891B2, cb_launcher, (void *)7);
    add_btn(ov, "關閉",     173, 378, 120, 42, 0x334155, on_close_btn, NULL);
}

/* ================= STAGE TOUCH INTERACTION ================= */
static lv_point_t s_press_pt = {0, 0};
static bool       s_press_valid = false;

static void on_canvas_touch(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    s_last_act_ms = now_ms();
    if (!togepi_hw_display_is_on()) { togepi_hw_display_on(true); s_press_valid = false; return; }
    if (s_overlay) { s_press_valid = false; return; }

    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);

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
        s_mg_rev_ms = now_ms() + 1000;
        if (s_mg_pick == s_mg_ans) { s_mg_wins++; togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("猜對了！+1 勝！", 900); }
        else { togepi_hw_play_tone(320, 70); show_toast("差一點！再猜一次！", 900); }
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
                s_bath = false; g.clean = 100; g.status = 0; g.poops = 0;
                g.happy = (g.happy + 18 > 100) ? 100 : g.happy + 18;
                togepi_hw_play_cry(STAGE_CRIES[g.stage]);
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
                togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("早安，波克比！", 2200);
            } else {
                s_want_bed = true; s_food_item = -1; s_ball_on = false;
                togepi_hw_play_tone(520, 45); show_toast("縮回蛋殼裡乖乖睡覺囉！", 2400);
            }
            return;
        }
        if (hypotf(pt.x - ROOM_TABLE_X, pt.y - (ROOM_TABLE_Y - 24)) < 42) { open_feed_menu(); return; }
        if (hypotf(pt.x - ROOM_TOYBOX_X, pt.y - (ROOM_TOYBOX_Y - 24)) < 40) {
            s_ball_on = true; s_bx = ROOM_TOYBOX_X + 18; s_by = ROOM_TOYBOX_Y + 26;
            s_bvx = 3.8f; s_bvy = 2.6f; s_ball_until_ms = now_ms() + 9000;
            togepi_hw_play_cry(STAGE_CRIES[g.stage]); show_toast("在玩具箱找到精靈球了！", 2200); return;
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

    /* Tap walkable floor in ANY scene to walk Togepi there! */
    s_in_bed = false; s_want_bed = false;
    s_ptx = (float)pt.x; s_pty = (float)pt.y;
    clamp_floor(&s_ptx, &s_pty);
    togepi_hw_play_tone(640, 25);
}

/* ================= MAIN 25FPS RENDER & GAME LOOP ================= */
static void draw_pet(int x, int y, int64_t t, bool in_bed, const tgfx_clip_t *clip) {
    if (g.stage == 2) {
        int fl = in_bed ? 0 : (12 + (int)(sinf(t * 0.006f) * 4));
        tgfx_blit_grounded("togetic", 0, in_bed ? 1 : 0, x, y, in_bed ? 52 : 82, s_pdir == 3, fl, !in_bed, clip);
        return;
    }
    if (g.stage == 3) {
        int fl = in_bed ? 0 : (18 + (int)(sinf(t * 0.005f) * 5));
        tgfx_blit_grounded("togekiss", 0, in_bed ? 1 : 0, x, y, in_bed ? 60 : 134, s_pdir == 3, fl, !in_bed, clip);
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

static void frame_tick_cb(lv_timer_t *timer) {
    (void)timer;
    int64_t t = now_ms();

    /* Process hardware button events */
    hw_event_t ev;
    while ((ev = togepi_hw_poll_event()) != HW_EVT_NONE) {
        s_last_act_ms = t;
        if (ev == HW_EVT_LIFT_WAKE) {
            togepi_hw_display_on(true);
            continue;
        }
        if (ev == HW_EVT_SHAKE_STEP) {
            g.steps += 5;
            g.coins += 2;
            if (g.weight_dg > 12) g.weight_dg--;
            continue;
        }
        if (!togepi_hw_display_is_on()) { togepi_hw_display_on(true); continue; }
        if (ev == HW_EVT_BOOT_SHORT) {
            if (s_overlay) close_overlay();
            else if (s_mode != MODE_PET) s_mode = MODE_PET;
            else open_pet_dock();
        } else if (ev == HW_EVT_BOOT_LONG) {
            open_launcher();
        } else if (ev == HW_EVT_BOOT_DOUBLE) {
            close_overlay(); s_mode = (s_mode == MODE_FLASHLIGHT) ? MODE_PET : MODE_FLASHLIGHT;
        } else if (ev == HW_EVT_PWR_SHORT) {
            if (s_overlay) close_overlay();
            else if (s_mode == MODE_WATCH) togepi_hw_display_on(false);
            else if (s_mode != MODE_PET) s_mode = MODE_PET;
            else s_mode = MODE_WATCH;
        }
    }

    /* Auto-wake on new message / Care Call alert even while AMOLED is in deep sleep! */
    if (s_test_alert_at > 0 && t >= s_test_alert_at) {
        s_test_alert_at = 0;
        togepi_wake_with_alert("手機 / Gmail 通知", "收到新訊息！螢幕已自動從休眠喚醒！");
        return;
    }

    /* Auto-sleep when idle on battery */
    hw_status_t st;
    togepi_hw_get_status(&st);
    if (st.screen_on && !st.usb_plugged && g.sleep_sec > 0 && s_mode == MODE_PET && !s_overlay) {
        if ((t - s_last_act_ms) > (int64_t)g.sleep_sec * 1000) {
            togepi_hw_display_on(false);
            return;
        }
    }
    if (!st.screen_on) return;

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
    if (++hud_div >= 12 && s_hud_pill) {
        hud_div = 0;
        time_t now_t = time(NULL);
        struct tm tm_i;
        localtime_r(&now_t, &tm_i);
        char hbuf[64];
        snprintf(hbuf, sizeof(hbuf), "%02d:%02d %s%d%%", tm_i.tm_hour, tm_i.tm_min, st.usb_plugged ? "+" : "", st.battery_pct);
        lv_label_set_text(s_hud_pill, hbuf);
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
            if (s_hud_pill) lv_obj_add_flag(s_hud_pill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_watch_time_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_watch_date_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_watch_info_lbl, LV_OBJ_FLAG_HIDDEN);

            if (s_hud_pill) lv_obj_clear_flag(s_hud_pill, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Skip heavy full-screen canvas redraw while an overlay menu is open for instant touch */
    if (s_overlay != NULL) return;

    /* ===== RENDER BY MODE ===== */
    if (s_mode == MODE_FLASHLIGHT) {
        tgfx_clear(0xFFFF);
        lv_obj_invalidate(s_canvas);
        return;
    }
    if (s_mode == MODE_WATCH) {
        static int watch_div = 12;
        if (++watch_div >= 12 && s_watch_time_lbl) {
            watch_div = 0;
            time_t now_t = time(NULL);
            struct tm tm_i;
            localtime_r(&now_t, &tm_i);
            static const char *WDAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
            int wd = (tm_i.tm_wday >= 0 && tm_i.tm_wday < 7) ? tm_i.tm_wday : 0;
            char tbuf[16], dbuf[32], ibuf[48];
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d", tm_i.tm_hour, tm_i.tm_min);
            snprintf(dbuf, sizeof(dbuf), "%04d/%02d/%02d  %s", tm_i.tm_year + 1900, tm_i.tm_mon + 1, tm_i.tm_mday, WDAYS[wd]);
            snprintf(ibuf, sizeof(ibuf), "%s %d%%  %lu步", st.usb_plugged ? "充電中" : "電量", st.battery_pct, (unsigned long)g.steps);
            lv_label_set_text(s_watch_time_lbl, tbuf);
            lv_label_set_text(s_watch_date_lbl, dbuf);
            lv_label_set_text(s_watch_info_lbl, ibuf);
            lv_obj_set_style_text_color(s_watch_info_lbl, lv_color_hex(st.usb_plugged ? 0x4ADE80 : 0xCBD5E1), 0);
        }
        tgfx_clear(0x0000);
        tgfx_draw_arc_rim(-1.57f, 4.71f, st.battery_pct / 100.0f, st.usb_plugged ? tgfx_rgb565(74, 222, 128) : tgfx_rgb565(239, 68, 68));
        draw_pet(233, 366, t, false, NULL);
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* MINI-GAME 1: BERRY MEADOW RUN */
    if (s_mode == MODE_MINI_BERRY) {
        s_mg_time -= 0.04f;
        if (s_mg_time <= 0) {
            int reward = s_mg_score * 12;
            g.coins += reward; g.happy = (g.happy + 20 > 100) ? 100 : g.happy + 20;
            if (g.weight_dg > 12) g.weight_dg--;
            s_mode = MODE_PET; s_last_act_ms = t; s_routine_pause_until_ms = t + 180000;
            state_save(); togepi_hw_play_tone(1318, 90);
            char msg[96]; snprintf(msg, sizeof(msg), "接樹果 %d 分！+%dG！", s_mg_score, reward);
            show_toast(msg, 3000);
            tgfx_blit_bg(SEASON_BG[g.season]); lv_obj_invalidate(s_canvas); return;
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
                s_drops[i] = s_drops[--s_drop_cnt];
            } else if (s_drops[i].y > 425) s_drops[i] = s_drops[--s_drop_cnt];
        }
        draw_pet((int)s_mg_px, 374, t, false, NULL);
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* MINI-GAME 2: METRONOME LEFT/RIGHT GUESS */
    if (s_mode == MODE_MINI_GUESS) {
        if (s_mg_phase == 1 && t > s_mg_rev_ms) {
            if (s_mg_round >= 5) {
                int reward = s_mg_wins * 22 + (s_mg_wins >= 4 ? 50 : 0);
                g.coins += reward; g.happy = (g.happy + 22 > 100) ? 100 : g.happy + 22;
                g.discipline = (g.discipline + 8 > 100) ? 100 : g.discipline + 8;
                s_mode = MODE_PET; s_mg_phase = 0; s_mg_pick = -1;
                s_last_act_ms = t; s_routine_pause_until_ms = t + 180000;
                if (s_guess_l_lbl) lv_obj_add_flag(s_guess_l_lbl, LV_OBJ_FLAG_HIDDEN);
                if (s_guess_r_lbl) lv_obj_add_flag(s_guess_r_lbl, LV_OBJ_FLAG_HIDDEN);
                state_save(); togepi_hw_play_tone(1318, 90);
                char msg[96]; snprintf(msg, sizeof(msg), "揮指猜中 %d/5 題！+%dG！", s_mg_wins, reward);
                show_toast(msg, 3000);
                tgfx_blit_bg(SEASON_BG[g.season]); lv_obj_invalidate(s_canvas); return;
            }
            s_mg_round++; s_mg_phase = 0; s_mg_pick = -1;
        }
        tgfx_blit_bg(SEASON_BG[g.season]);
        if (s_mg_phase == 0) tgfx_blit_grounded("togepi_egg_metro", 0, 1, 233, 294, 92, false, (int)(fabsf(sinf(t * 0.01f)) * 5), true, NULL);
        else tgfx_blit_grounded("togepi_walk3", 1, 2, 233, 294, 92, s_mg_ans == 1, s_mg_pick == s_mg_ans ? 14 : 0, true, NULL);
        int bob = (int)(sinf(t * 0.009f) * 4.0f);
        bool rev = (s_mg_phase == 1);
        /* Left & Right choice boxes with cute animated pointing hands */
        if (rev && s_mg_ans == 0) tgfx_fill_rect_alpha(78, 338, 138, 58, 22, 163, 74, 235);
        else if (rev) tgfx_fill_rect_alpha(78, 338, 138, 58, 71, 85, 105, 195);
        else tgfx_fill_rect_alpha(78, 338, 138, 58, 220, 38, 38, 225);

        if (rev && s_mg_ans == 1) tgfx_fill_rect_alpha(250, 338, 138, 58, 22, 163, 74, 235);
        else if (rev) tgfx_fill_rect_alpha(250, 338, 138, 58, 71, 85, 105, 195);
        else tgfx_fill_rect_alpha(250, 338, 138, 58, 220, 38, 38, 225);

        draw_cute_hand(124 - bob, 367, 3, false, rev && s_mg_ans == 0);
        draw_cute_hand(342 + bob, 367, 3, true,  rev && s_mg_ans == 1);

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
        s_mg_time -= 0.04f;
        if (s_mg_time <= 0) {
            int reward = s_mg_score * 10;
            g.coins += reward; g.clean = (g.clean + 15 > 100) ? 100 : g.clean + 15;
            g.happy = (g.happy + 24 > 100) ? 100 : g.happy + 24;
            if (g.status == 1 && g.clean >= 80) g.status = 0;
            s_mode = MODE_PET; s_last_act_ms = t; s_routine_pause_until_ms = t + 180000;
            state_save(); togepi_hw_play_tone(1318, 90);
            char msg[96]; snprintf(msg, sizeof(msg), "泡泡派對 %d 分！+%dG！", s_mg_score, reward);
            show_toast(msg, 3000);
            tgfx_blit_bg(SEASON_BG[g.season]); lv_obj_invalidate(s_canvas); return;
        }
        tgfx_blit_bg("home_marill");
        if (t - s_mg_spawn_ms > 560 && s_drop_cnt < 10) {
            s_mg_spawn_ms = t;
            int r = rand() % 100;
            s_drops[s_drop_cnt++] = (drop_t){ .x = (float)(112 + (rand() % 242)), .y = 368, .vy = 2.4f + (rand() % 10) * 0.15f, .haz = r < 22, .kind = (r >= 22 && r < 42) ? 1 : 0 };
        }
        tgfx_blit_grounded("togepi_daily", 1, 1, 182, 396, 54, false, (int)(fabsf(sinf(t * 0.008f)) * 6), true, NULL);
        tgfx_blit_grounded("marill", 1, 0, 286, 398, 68, false, (int)(fabsf(sinf(t * 0.008f + 1.4f)) * 6), true, NULL);
        for (int i = s_drop_cnt - 1; i >= 0; i--) {
            s_drops[i].y -= s_drops[i].vy;
            if (s_drops[i].haz) tgfx_blit_grounded("items", 3, 1, (int)s_drops[i].x, (int)s_drops[i].y, 34, false, 0, false, NULL);
            else if (s_drops[i].kind == 1) tgfx_blit_grounded("fx_toys", 2, 0, (int)s_drops[i].x, (int)s_drops[i].y, 34, false, 0, false, NULL);
            else tgfx_blit_grounded("fx_toys", 0, 1, (int)s_drops[i].x, (int)s_drops[i].y, 38, false, 0, false, NULL);
            if (s_drops[i].y < 70) s_drops[i] = s_drops[--s_drop_cnt];
        }
        lv_obj_invalidate(s_canvas);
        return;
    }

    /* ===== 24-HOUR DAILY LIFE ROUTINE (ACTIVE AFTER NTP TIME SYNC) ===== */
    if (s_loc == LOC_ROOM && s_mode == MODE_PET && !s_bath && s_food_item < 0 && t >= s_routine_pause_until_ms) {
        time_t now_t = time(NULL);
        struct tm tm_i;
        localtime_r(&now_t, &tm_i);
        if (tm_i.tm_year + 1900 >= 2024) {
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
                    show_toast("早安！波克比起床囉！", 2600);
                } else if (slot == 1) {
                    g.lights_off = 0; s_want_bed = false;
                    s_ball_on = true; s_bx = 233; s_by = 320; s_bvx = 3.6f; s_bvy = 2.4f; s_ball_until_ms = t + 7000;
                    show_toast("波克比跑去玩精靈球囉！", 2400);
                } else if (slot == 2) {
                    g.lights_off = 0; s_want_bed = false;
                    s_ptx = ROOM_TABLE_X - 36; s_pty = ROOM_TABLE_Y + 6;
                    show_toast("波克比到桌邊等點心囉！", 2400);
                } else if (slot == 3) {
                    g.lights_off = 0; s_want_bed = true;
                    show_toast("波克比縮回蛋殼休息一下！", 2600);
                } else if (slot == 4) {
                    g.lights_off = 0; s_want_bed = false; s_in_bed = false;
                    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
                    show_toast("波克比醒來囉！一起玩耍！", 2400);
                } else if (slot == 5) {
                    g.lights_off = 0; s_want_bed = false;
                    s_ptx = ROOM_TABLE_X - 36; s_pty = ROOM_TABLE_Y + 6;
                    show_toast("波克比想去桌邊吃點心！", 2400);
                } else {
                    g.lights_off = 1; s_want_bed = true;
                    show_toast("時間到了，波克比回蛋床睡覺囉！", 2600);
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
                    if (!s_ball_on && (rand() % 100) < 45) {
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
            if (s_in_bed || hypotf(s_px - s_ptx, s_py - s_pty) < 12) { s_in_bed = true; s_px = ROOM_BED_X; s_py = ROOM_BED_Y; }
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
                        if (k == 5) { g.level++; show_toast("吃了神奇糖果！等級提升！", 2600); }
                        else if (k == 1) { g.fav_found = 1; g.hunger = (g.hunger + 48 > 100) ? 100 : g.hunger + 48; g.happy = (g.happy + 28 > 100) ? 100 : g.happy + 28; show_toast("發現最愛樹果：文柚果！", 2800); }
                        else { g.hunger = (g.hunger + 28 > 100) ? 100 : g.hunger + 28; g.happy = (g.happy + (k == 2 ? 32 : 14) > 100) ? 100 : g.happy + (k == 2 ? 32 : 14); if (g.weight_dg < 35) g.weight_dg++; show_toast("好好吃！全部吃光光！", 2200); }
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
    tgfx_blit_bg(bg);
    if (s_loc == LOC_ROOM && g.lights_off) tgfx_tint_screen(6, 12, 34, 130);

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
        tgfx_blit_grounded("togepi_mood", s_bath_prog > 35 ? 1 : 0, 1, ROOM_TUB_X - 12, ROOM_TUB_Y - 23, 52, false, (int)(sinf(t * 0.006f) * 2), false, &tub_clip);
        tgfx_blit_grounded("tub_front", 0, 0, ROOM_TUB_X, ROOM_TUB_Y, VIS_H_TUB, false, 0, false, NULL);
        tgfx_blit_grounded("fx_toys", 0, 1, ROOM_TUB_X - 20, ROOM_TUB_Y - 28, 13, false, 0, false, NULL);
        tgfx_blit_grounded("fx_toys", 0, 1, ROOM_TUB_X + 4,  ROOM_TUB_Y - 28, 12, false, 0, false, NULL);
    } else {
        if (s_loc == LOC_ROOM) {
            tgfx_blit_grounded("holiday", g.season == 3 ? 0 : 1, 0, ROOM_HOLIDAY_X, ROOM_HOLIDAY_Y, VIS_H_HOLIDAY, false, 0, false, NULL);
            tgfx_blit_grounded("furniture", 0, 1, ROOM_TOYBOX_X, ROOM_TOYBOX_Y, VIS_H_TOYBOX, false, 0, false, NULL);
            tgfx_blit_grounded("furniture", 0, 0, ROOM_BED_X, ROOM_BED_Y, VIS_H_BED, false, 0, false, NULL);
            if (s_in_bed) {
                tgfx_clip_t bed_clip = { ROOM_BED_X - 42, ROOM_BED_Y - 95, ROOM_BED_X + 42, ROOM_BED_Y - 9 };
                draw_pet(ROOM_BED_X - 6, ROOM_BED_Y - 12, t, true, &bed_clip);
                tgfx_blit_grounded("bed_front", 0, 0, ROOM_BED_X, ROOM_BED_Y, VIS_H_BED, false, 0, false, NULL);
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
    tgfx_draw_arc_rim(2.58f, 3.61f, g.hunger / 100.0f, tgfx_rgb565(251, 146, 60));
    tgfx_draw_arc_rim(-0.47f, 0.56f, g.happy / 100.0f, tgfx_rgb565(244, 114, 182));
    tgfx_draw_arc_rim(1.95f, 2.45f, g.clean / 100.0f, tgfx_rgb565(56, 189, 248));
    tgfx_draw_arc_rim(0.69f, 1.19f, g.energy / 100.0f, tgfx_rgb565(74, 222, 128));

    lv_obj_invalidate(s_canvas);
}

/* 15-Second Tamagotchi Care Decay / Sleep Recovery / Sickness & Care Call Task */
static void care_task(void *arg) {
    (void)arg;
    int ticks = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(500));
        state_save_flush_now();
        if (++ticks < 30) continue;
        ticks = 0;
        if (s_in_bed || g.lights_off) {
            g.energy = (g.energy + 6 > 100) ? 100 : g.energy + 6;
        } else {
            uint8_t heavy = (g.weight_dg > 24) ? 1 : 0;
            if (g.hunger > 8) g.hunger -= 1;
            if (g.clean > 12) g.clean = (g.clean > (uint8_t)(1 + g.poops)) ? (g.clean - 1 - g.poops) : 10;
            if (g.energy > 10) g.energy = (g.energy > (uint8_t)(1 + heavy)) ? (g.energy - 1 - heavy) : 10;
            if (g.happy > 10 && (g.hunger < 30 || g.clean < 30 || g.status > 0)) g.happy -= 2;

            if (g.clean < 32 && g.status == 0) g.status = 1; /* dirty */
            if ((g.hunger < 16 || g.clean < 18) && g.status < 2 && (rand() % 100) < 12) g.status = 2; /* sick */
            if (g.status == 1 && g.clean >= 80 && g.poops == 0) g.status = 0;

            /* Care Call: Wake sleeping AMOLED screen with urgent alert card! */
            if (!togepi_hw_display_is_on() && (g.status == 2 || g.hunger < 18 || g.clean < 20 || g.poops >= 2)) {
                s_test_alert_at = now_ms() + 100;
            }
        }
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
    ESP_LOGI(TAG, "TogepiOS v1.0 booting on Waveshare ESP32-S3-Touch-AMOLED-1.75C");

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

    /* Top Pokédex Status Pill */
    s_hud_pill = lv_label_create(scr);
    lv_label_set_text(s_hud_pill, "12:00 92%");
    lv_obj_set_style_bg_color(s_hud_pill, lv_color_hex(0x0F172A), 0);
    lv_obj_set_style_bg_opa(s_hud_pill, LV_OPA_70, 0);
    lv_obj_set_style_border_color(s_hud_pill, lv_color_hex(0xDC2626), 0);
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
    lv_label_set_text(s_watch_date_lbl, "2026/12/28  MON");
    lv_obj_set_style_text_color(s_watch_date_lbl, lv_color_hex(0x93C5FD), 0);
    lv_obj_set_style_text_font(s_watch_date_lbl, &lv_font_montserrat_20, 0);
    lv_obj_align(s_watch_date_lbl, LV_ALIGN_CENTER, 0, -20);
    lv_obj_add_flag(s_watch_date_lbl, LV_OBJ_FLAG_HIDDEN);

    s_watch_info_lbl = lv_label_create(scr);
    lv_label_set_text(s_watch_info_lbl, "電量 92%  0步");
    lv_obj_set_style_text_color(s_watch_info_lbl, lv_color_hex(0xCBD5E1), 0);
    lv_obj_set_style_text_font(s_watch_info_lbl, &togepi_font_tc_16, 0);
    lv_obj_align(s_watch_info_lbl, LV_ALIGN_CENTER, 0, 14);
    lv_obj_add_flag(s_watch_info_lbl, LV_OBJ_FLAG_HIDDEN);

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
    lv_obj_set_pos(s_guess_r_lbl, 270, 353);
    lv_obj_add_flag(s_guess_r_lbl, LV_OBJ_FLAG_HIDDEN);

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
    lv_obj_set_size(s_dlg_box, 336, 90);
    lv_obj_align(s_dlg_box, LV_ALIGN_BOTTOM_MID, 0, -76);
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
    lv_obj_set_width(s_dlg_body, 304);
    lv_obj_set_style_text_color(s_dlg_body, lv_color_hex(0x1E293B), 0);
    lv_obj_set_style_text_font(s_dlg_body, &togepi_font_tc_16, 0);
    lv_obj_align(s_dlg_body, LV_ALIGN_TOP_LEFT, 0, 24);
    lv_obj_add_flag(s_dlg_box, LV_OBJ_FLAG_HIDDEN);

    lv_timer_create(frame_tick_cb, 50, NULL);
    togepi_hw_unlock();

    xTaskCreate(care_task, "care_loop", 4096, NULL, 3, NULL);
    togepi_hw_play_cry(STAGE_CRIES[g.stage]);
    show_toast("歡迎來到波克比電子寵物 v1.2！", 3000);
}
