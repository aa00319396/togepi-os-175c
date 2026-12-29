/**
 * TogepiOS cloud worker: voice assistant, agenda sync, microphone tools.
 *
 * Voice round trip (Google Apps Script bridge -> Gemini):
 *   microphone -> action=voice (WAV)  -> {heard, reply, cmd, arg, follow}
 *   reply text -> action=tts          -> base64 mu-law 16kHz -> speaker
 */
#include "togepi_cloud.h"
#include "togepi_hw.h"
#include "togepi_ancs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "mbedtls/base64.h"
#include "nvs.h"
#include "cJSON.h"

static const char *TAG = "TogepiCloud";

#define MIC_RATE      16000
#define FRAME         512                       /* 32 ms */
#define MAX_REC_S     12
#define WAV_HDR       44
#define AUDIO_CAP     (WAV_HDR + MAX_REC_S * MIC_RATE * 2)
#define TEXT_CAP      (24 * 1024)

static QueueHandle_t s_jobs = NULL;
static SemaphoreHandle_t s_mx = NULL;
static uint8_t *s_audio = NULL;                 /* PSRAM: recording, then the spoken reply */
static char *s_text = NULL;                     /* PSRAM: JSON replies */

static voice_info_t s_voice;
static voice_cmd_t s_cmd;
static bool s_cmd_ready = false;
static char s_ctx[256];
static volatile uint32_t s_voice_gen = 0;       /* bumped on start/cancel: older work is dropped */
static volatile bool s_finish_now = false;

static agenda_t s_agenda;
static volatile bool s_db_on = false;
static volatile float s_db = 40.0f;
static volatile memo_state_t s_memo = MEMO_IDLE;

static void lock(void)   { xSemaphoreTake(s_mx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mx); }

/* Copies UTF-8 and never cuts a character in half */
static void copy_text(char *dst, size_t cap, const char *src) {
    size_t n = src ? strlen(src) : 0;
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((uint8_t)src[n] & 0xC0) == 0x80) n--;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

static const char *jstr(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItem(o, key);
    return (cJSON_IsString(v) && v->valuestring) ? v->valuestring : "";
}

static bool online(void) {
    hw_status_t st;
    togepi_hw_get_status(&st);
    return st.wifi_connected;
}

/* ==================== HTTPS TO THE APPS SCRIPT BRIDGE ==================== */
typedef struct { char *loc; size_t cap; } redirect_t;

static esp_err_t http_event(esp_http_client_event_t *e) {
    redirect_t *r = (redirect_t *)e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && r && e->header_key && strcasecmp(e->header_key, "Location") == 0)
        snprintf(r->loc, r->cap, "%s", e->header_value);
    return ESP_OK;
}

static bool http_write_all(esp_http_client_handle_t c, const char *p, int len) {
    while (len > 0) {
        int w = esp_http_client_write(c, p, len);
        if (w <= 0) return false;
        p += w;
        len -= w;
    }
    return true;
}

/* POST head + base64(audio) + tail. Apps Script always answers 302 to another host, which must be
 * fetched with GET. Returns body length, or a negative value: -1 network, -2 no bridge URL, <=-100 HTTP status. */
static int bridge_post(const char *head, const uint8_t *audio, size_t audio_len, const char *tail,
                       char *out, size_t out_cap, uint32_t gen) {
    static char url[240];
    url[0] = '\0';
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READONLY, &h) == ESP_OK) {
        size_t ul = sizeof(url);
        if (nvs_get_str(h, "url", url, &ul) != ESP_OK) url[0] = '\0';
        nvs_close(h);
    }
    if (strncmp(url, "https://", 8) != 0) return -2;

    char *loc = heap_caps_calloc(1, 2048, MALLOC_CAP_SPIRAM);
    if (!loc) return -1;
    redirect_t redir = { loc, 2048 };
    int b64_len = (int)(((audio_len + 2) / 3) * 4);
    int body_len = (int)strlen(head) + b64_len + (int)strlen(tail);
    int result = -1;
    bool post = true;

    for (int hop = 0; hop < 4; hop++) {
        esp_http_client_config_t cfg = {
            .url = post ? url : loc,
            .method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
            .timeout_ms = 30000,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .event_handler = http_event,
            .user_data = &redir,
            .buffer_size = 2048,
            .buffer_size_tx = 2560,
            .disable_auto_redirect = true,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) break;
        loc[0] = '\0';   /* the client copied the URL */
        bool ok = true;
        if (post) esp_http_client_set_header(c, "Content-Type", "application/json");
        if (esp_http_client_open(c, post ? body_len : 0) != ESP_OK) {
            esp_http_client_cleanup(c);
            break;
        }
        if (post) {
            ok = http_write_all(c, head, strlen(head));
            static unsigned char b64[2052];      /* not on the stack: the TLS handshake needs that room */
            for (size_t i = 0; ok && i < audio_len; i += 1536) {
                size_t n = audio_len - i > 1536 ? 1536 : audio_len - i, olen = 0;
                mbedtls_base64_encode(b64, sizeof(b64), &olen, audio + i, n);
                ok = http_write_all(c, (const char *)b64, (int)olen);
                if (gen && gen != s_voice_gen) ok = false;
            }
            ok = ok && http_write_all(c, tail, strlen(tail));
        }
        int status = 0;
        if (ok) {
            esp_http_client_fetch_headers(c);
            status = esp_http_client_get_status_code(c);
        }
        if (status == 200) {
            size_t got = 0;
            while (got + 1 < out_cap) {
                int r = esp_http_client_read(c, out + got, (int)(out_cap - 1 - got));
                if (r <= 0) break;
                got += (size_t)r;
                if (gen && gen != s_voice_gen) { got = 0; break; }
            }
            out[got] = '\0';
            result = got ? (int)got : -1;
        } else if (status) {
            result = -status;
        }
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        if (status >= 301 && status <= 308 && loc[0]) {
            post = false;
            result = -1;
            continue;
        }
        break;
    }
    free(loc);
    return result;
}

/* {"action":"..","secret":".." plus one optional text field, correctly escaped, without the closing brace */
static char *json_head(const char *action, const char *key, const char *val) {
    char sec[64] = {0};
    nvs_handle_t h;
    if (nvs_open("togepi_net", NVS_READONLY, &h) == ESP_OK) {
        size_t sl = sizeof(sec);
        if (nvs_get_str(h, "secret", sec, &sl) != ESP_OK) sec[0] = '\0';
        nvs_close(h);
    }
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    cJSON_AddStringToObject(o, "action", action);
    cJSON_AddStringToObject(o, "secret", sec);
    if (key) cJSON_AddStringToObject(o, key, val);
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) s[strlen(s) - 1] = '\0';
    return s;
}

static const char *error_text(int code) {
    if (code == -2) return "還沒有設定 Google 雲端橋接網址。請到「系統設定」開啟熱點，用手機填入。";
    if (code == -1) return "連不到雲端，請確認網路後再試一次。";
    if (code == -401 || code == -403) return "雲端橋接拒絕連線。請確認部署時「誰可以存取」選的是「所有人」。";
    if (code == -404) return "找不到雲端橋接，請確認網址是 /exec 結尾。";
    return "雲端暫時沒有回應，請稍後再試。";
}

/* ==================== VOICE ==================== */
static void voice_set(uint32_t gen, voice_state_t st, const char *reply) {
    lock();
    if (gen == s_voice_gen) {
        s_voice.state = st;
        if (st != VOICE_LISTENING) s_voice.level = 0;
        if (reply) copy_text(s_voice.reply, sizeof(s_voice.reply), reply);
    }
    unlock();
}

static float frame_rms(const int16_t *p, int n) {
    int64_t sum = 0, sq = 0;
    for (int i = 0; i < n; i++) { sum += p[i]; sq += (int32_t)p[i] * p[i]; }
    float mean = (float)sum / n, v = (float)sq / n - mean * mean;
    return v > 0 ? sqrtf(v) : 0;
}

static void wav_header(uint8_t *h, uint32_t bytes) {
    uint32_t riff = 36 + bytes, rate = MIC_RATE, bps = MIC_RATE * 2;
    const uint8_t t[44] = {
        'R','I','F','F', riff, riff >> 8, riff >> 16, riff >> 24, 'W','A','V','E','f','m','t',' ', 16,0,0,0, 1,0, 1,0,
        rate, rate >> 8, rate >> 16, rate >> 24, bps, bps >> 8, bps >> 16, bps >> 24, 2,0, 16,0,
        'd','a','t','a', bytes, bytes >> 8, bytes >> 16, bytes >> 24 };
    memcpy(h, t, 44);
}

/* Records until the speaker pauses. Returns bytes of PCM after the WAV header, 0 = nothing said, -1 = mic error */
static int record_speech(uint32_t gen) {
    int16_t *pcm = (int16_t *)(s_audio + WAV_HDR);
    static int16_t frame[FRAME];
    togepi_hw_play_tone(988, 70);
    vTaskDelay(pdMS_TO_TICKS(240));             /* the beep must not end up in the recording */
    togepi_hw_audio_hold(true);
    if (!togepi_hw_mic_open()) { togepi_hw_audio_hold(false); return -1; }

    const int max_frames = MAX_REC_S * MIC_RATE / FRAME;
    float noise = 0;
    int n = 0, loud = 0, quiet = 0, first = -1, seen = 0;
    bool fail = false;
    while (n < max_frames && gen == s_voice_gen) {
        if (!togepi_hw_mic_read(frame, FRAME)) { fail = true; break; }
        if (++seen <= 4) continue;              /* ADC settling */
        memcpy(pcm + n * FRAME, frame, sizeof(frame));
        float rms = frame_rms(frame, FRAME);
        if (n < 6) noise = n ? fminf(noise, rms) : rms;
        float thr = fmaxf(noise * 2.6f, 260.0f);
        bool talk = rms > thr;
        if (!talk) noise += (rms - noise) * 0.05f;
        loud = talk ? loud + 1 : 0;
        quiet = talk ? 0 : quiet + 1;
        if (first < 0 && loud >= 3) first = n - 2;
        n++;

        int lvl = (int)(20.0f * log10f(rms / 60.0f + 1.0f) * 2.2f);
        lock();
        if (gen == s_voice_gen) {
            s_voice.level = lvl > 100 ? 100 : lvl;
            s_voice.speech_heard = first >= 0;
        }
        unlock();
        if (s_finish_now) break;
        if (first >= 0 && quiet > 34) break;    /* 1.1 s pause = finished talking */
        if (first < 0 && n > 190) break;        /* 6 s of silence */
    }
    togepi_hw_mic_close();
    togepi_hw_audio_hold(false);
    if (fail) return -1;
    if (first < 0 || gen != s_voice_gen) return 0;

    /* Keep 0.3 s before the first word, drop most of the closing silence */
    int start = first > 9 ? first - 9 : 0, end = quiet > 8 ? n - quiet + 8 : n;
    int samples = (end - start) * FRAME;
    memmove(pcm, pcm + start * FRAME, samples * 2);
    int peak = 1;
    for (int i = 0; i < samples; i++) { int a = abs(pcm[i]); if (a > peak) peak = a; }
    float gain = fminf(24000.0f / peak, 8.0f);
    if (gain > 1.1f) for (int i = 0; i < samples; i++) pcm[i] = (int16_t)(pcm[i] * gain);
    return samples * 2;
}

/* In-place base64 decode: output never overtakes input */
static size_t b64_inplace(uint8_t *buf, size_t len) {
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = buf[i];
        int v = (c >= 'A' && c <= 'Z') ? c - 'A' : (c >= 'a' && c <= 'z') ? c - 'a' + 26 :
                (c >= '0' && c <= '9') ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; buf[o++] = (uint8_t)(acc >> bits); }
    }
    return o;
}

static void speak(uint32_t gen, const char *text) {
    if (togepi_hw_is_muted()) return;
    char *head = json_head("tts", "text", text);
    if (!head) return;
    int r = bridge_post(head, NULL, 0, "}", (char *)s_audio, AUDIO_CAP, gen);
    cJSON_free(head);
    if (r < 200 || s_audio[0] == '{' || s_audio[0] == '<') {
        ESP_LOGW(TAG, "TTS unavailable (%d): %.80s", r, r > 0 ? (char *)s_audio : "");
        return;                                  /* the reply is still on screen */
    }
    size_t len = b64_inplace(s_audio, (size_t)r), off = 0;
    if (len > 60 && memcmp(s_audio, "RIFF", 4) == 0) {
        for (size_t i = 12; i + 8 < len && i < 400; i++)
            if (memcmp(s_audio + i, "data", 4) == 0) { off = i + 8; break; }
    }
    if (gen != s_voice_gen || len <= off) return;
    voice_set(gen, VOICE_SPEAKING, NULL);
    togepi_hw_play_speech(s_audio + off, len - off);
    while (togepi_hw_speech_busy()) {
        if (gen != s_voice_gen) togepi_hw_stop_speech();
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

static void run_voice(void) {
    uint32_t gen = s_voice_gen;
    lock();
    bool wanted = (s_voice.state == VOICE_LISTENING);
    unlock();
    if (!wanted) return;
    for (int i = 0; i < 60 && !online() && gen == s_voice_gen; i++) {
        if (i == 0) togepi_hw_wifi_kick();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (gen != s_voice_gen) return;
    if (!online()) {
        voice_set(gen, VOICE_ERROR, "還沒連上網路。請到「系統設定」開啟熱點，用手機填入 Wi-Fi。");
        return;
    }
    int bytes = record_speech(gen);
    if (gen != s_voice_gen) return;
    if (bytes < 0)  { voice_set(gen, VOICE_ERROR, "麥克風沒有回應，請重新開機再試。"); return; }
    if (bytes == 0) { voice_set(gen, VOICE_ERROR, "沒有聽到聲音，靠近一點再說一次吧。"); return; }

    voice_set(gen, VOICE_THINKING, NULL);
    togepi_hw_play_tone(740, 60);
    wav_header(s_audio, (uint32_t)bytes);
    lock();
    char *head = json_head("voice", "context", s_ctx);
    unlock();
    if (!head) { voice_set(gen, VOICE_ERROR, "記憶體不足，請重新開機。"); return; }
    size_t hl = strlen(head);
    char *full = heap_caps_malloc(hl + 16, MALLOC_CAP_SPIRAM);
    if (!full) { cJSON_free(head); voice_set(gen, VOICE_ERROR, "記憶體不足，請重新開機。"); return; }
    snprintf(full, hl + 16, "%s,\"audio\":\"", head);
    cJSON_free(head);
    int r = bridge_post(full, s_audio, WAV_HDR + (size_t)bytes, "\"}", s_text, TEXT_CAP, gen);
    free(full);
    if (gen != s_voice_gen) return;
    if (r < 0) { voice_set(gen, VOICE_ERROR, error_text(r)); return; }

    cJSON *o = cJSON_Parse(s_text);
    if (!o) { voice_set(gen, VOICE_ERROR, "雲端橋接的版本太舊或沒有授權，請更新腳本並重新部署。"); return; }
    static char reply[400];
    copy_text(reply, sizeof(reply), jstr(o, "reply"));
    bool ok = cJSON_IsTrue(cJSON_GetObjectItem(o, "ok")) && reply[0];
    if (ok) {
        lock();
        copy_text(s_voice.heard, sizeof(s_voice.heard), jstr(o, "heard"));
        copy_text(s_voice.reply, sizeof(s_voice.reply), reply);
        s_voice.follow_up = cJSON_IsTrue(cJSON_GetObjectItem(o, "follow"));
        const char *cmd = jstr(o, "cmd");
        if (cmd[0] && strcmp(cmd, "none") != 0) {
            copy_text(s_cmd.name, sizeof(s_cmd.name), cmd);
            copy_text(s_cmd.arg, sizeof(s_cmd.arg), jstr(o, "arg"));
            s_cmd_ready = true;
        }
        unlock();
    } else {
        const char *err = jstr(o, "error");
        voice_set(gen, VOICE_ERROR, reply[0] ? reply :
                  strcmp(err, "unauthorized") == 0 ? "橋接密碼不一致，請在設定頁重新輸入。" :
                  strcmp(err, "unknown_action") == 0 ? "雲端橋接是舊版，請貼上新版腳本並重新部署。" : "雲端處理失敗，請再試一次。");
    }
    cJSON_Delete(o);
    if (!ok) return;
    speak(gen, reply);
    voice_set(gen, VOICE_DONE, NULL);
}

void togepi_voice_start(const char *pet_context) {
    lock();
    s_voice_gen++;
    memset(&s_voice, 0, sizeof(s_voice));
    s_voice.state = VOICE_LISTENING;
    s_cmd_ready = false;
    copy_text(s_ctx, sizeof(s_ctx), pet_context);
    unlock();
    s_finish_now = false;
    togepi_hw_stop_speech();
    togepi_cloud_post(CLOUD_JOB_VOICE);
}
void togepi_voice_finish(void) { s_finish_now = true; }
void togepi_voice_cancel(void) {
    lock();
    s_voice_gen++;
    s_voice.state = VOICE_IDLE;
    s_cmd_ready = false;
    unlock();
    togepi_hw_stop_speech();
}
void togepi_voice_get(voice_info_t *out) { lock(); *out = s_voice; unlock(); }
bool togepi_voice_take_cmd(voice_cmd_t *out) {
    lock();
    bool r = s_cmd_ready;
    if (r) { *out = s_cmd; s_cmd_ready = false; }
    unlock();
    return r;
}

/* ==================== AGENDA ==================== */
static void run_sync(void) {
    if (!online()) {
        lock(); s_agenda.syncing = false; copy_text(s_agenda.status, sizeof(s_agenda.status), "尚未連上網路"); unlock();
        return;
    }
    lock(); s_agenda.syncing = true; unlock();
    char *head = json_head("sync_all", NULL, NULL);
    int r = head ? bridge_post(head, NULL, 0, "}", s_text, TEXT_CAP, 0) : -1;
    if (head) cJSON_free(head);
    cJSON *o = r > 0 ? cJSON_Parse(s_text) : NULL;
    lock();
    s_agenda.syncing = false;
    if (o && cJSON_IsTrue(cJSON_GetObjectItem(o, "ok"))) {
        s_agenda.valid = true;
        s_agenda.n_events = s_agenda.n_mails = s_agenda.n_tasks = 0;
        copy_text(s_agenda.holiday, sizeof(s_agenda.holiday), jstr(o, "holiday"));
        const cJSON *it;
        cJSON_ArrayForEach(it, cJSON_GetObjectItem(o, "events")) {
            if (s_agenda.n_events >= 5) break;
            int k = s_agenda.n_events++;
            const cJSON *ts = cJSON_GetObjectItem(it, "ts");
            s_agenda.events[k].ts = cJSON_IsNumber(ts) ? (int64_t)ts->valuedouble : 0;
            copy_text(s_agenda.events[k].when, sizeof(s_agenda.events[k].when), jstr(it, "time"));
            copy_text(s_agenda.events[k].title, sizeof(s_agenda.events[k].title), jstr(it, "title"));
        }
        cJSON_ArrayForEach(it, cJSON_GetObjectItem(o, "mails")) {
            if (s_agenda.n_mails >= 3) break;
            int k = s_agenda.n_mails++;
            copy_text(s_agenda.mails[k].from, sizeof(s_agenda.mails[k].from), jstr(it, "from"));
            copy_text(s_agenda.mails[k].text, sizeof(s_agenda.mails[k].text), jstr(it, "summary"));
        }
        cJSON_ArrayForEach(it, cJSON_GetObjectItem(o, "tasks")) {
            if (s_agenda.n_tasks >= 5) break;
            copy_text(s_agenda.tasks[s_agenda.n_tasks++], sizeof(s_agenda.tasks[0]), jstr(it, "title"));
        }
        time_t now = time(NULL);
        struct tm t;
        localtime_r(&now, &t);
        snprintf(s_agenda.status, sizeof(s_agenda.status), "%02d:%02d 更新", t.tm_hour, t.tm_min);
    } else {
        copy_text(s_agenda.status, sizeof(s_agenda.status), r < 0 ? error_text(r) : "雲端橋接回應異常，請重新部署新版腳本。");
    }
    unlock();
    if (o) cJSON_Delete(o);
}
void togepi_agenda_get(agenda_t *out) { lock(); *out = s_agenda; unlock(); }

/* ==================== MICROPHONE TOOLS ==================== */
static void run_db_meter(void) {
    static int16_t f[FRAME];
    if (!s_db_on || !togepi_hw_mic_open()) return;
    for (int i = 0; i < 4; i++) togepi_hw_mic_read(f, FRAME);
    while (s_db_on && uxQueueMessagesWaiting(s_jobs) == 0) {
        if (!togepi_hw_mic_read(f, FRAME)) break;
        float rms = frame_rms(f, FRAME);
        float db = rms > 1.0f ? 20.0f * log10f(rms) + 6.0f : 30.0f;   /* estimate, not calibrated */
        db = fmaxf(30.0f, fminf(105.0f, db));
        s_db += (db - s_db) * (db > s_db ? 0.5f : 0.15f);
    }
    togepi_hw_mic_close();
}
void togepi_db_meter_enable(bool on) {
    if (on && !s_db_on) { s_db_on = true; togepi_cloud_post(CLOUD_JOB_DB_METER); }
    else if (!on) s_db_on = false;
}
float togepi_db_meter_value(void) { return s_db; }

static void run_memo(void) {
    const uint32_t bytes = 4 * MIC_RATE * 2;
    int16_t *pcm = (int16_t *)(s_audio + WAV_HDR);
    vTaskDelay(pdMS_TO_TICKS(250));
    togepi_hw_audio_hold(true);
    bool ok = togepi_hw_mic_open();
    if (ok) {
        static int16_t f[FRAME];
        for (int i = 0; i < 4; i++) togepi_hw_mic_read(f, FRAME);
        for (uint32_t i = 0; ok && i < bytes / 2; i += FRAME) ok = togepi_hw_mic_read(pcm + i, FRAME);
        togepi_hw_mic_close();
    }
    togepi_hw_audio_hold(false);
    if (ok) {
        wav_header(s_audio, bytes);
        FILE *fp = fopen("/assets/memo.wav", "wb");
        ok = fp && fwrite(s_audio, 1, WAV_HDR + bytes, fp) == WAV_HDR + bytes;
        if (fp) fclose(fp);
    }
    s_memo = ok ? MEMO_SAVED : MEMO_FAILED;
}
memo_state_t togepi_memo_state(void) {
    memo_state_t m = s_memo;
    if (m == MEMO_SAVED || m == MEMO_FAILED) s_memo = MEMO_IDLE;
    return m;
}

/* ==================== WORKER ==================== */
static void worker(void *arg) {
    (void)arg;
    cloud_job_t job;
    int64_t last_sync_us = 0;
    while (1) {
        if (xQueueReceive(s_jobs, &job, pdMS_TO_TICKS(60000)) != pdTRUE) {
            /* Refresh the agenda every 30 minutes while online */
            if (s_agenda.valid && online() && esp_timer_get_time() - last_sync_us > 1800000000LL) {
                last_sync_us = esp_timer_get_time();
                run_sync();
            }
            continue;
        }
        switch (job) {
            case CLOUD_JOB_BOOT:           togepi_ancs_start(); togepi_hw_wifi_boot(); break;
            case CLOUD_JOB_OPEN_PORTAL:    togepi_hw_start_wifi_portal(); break;
            case CLOUD_JOB_APPLY_WIFI:     togepi_hw_apply_wifi_creds(); break;
            case CLOUD_JOB_PORTAL_TIMEOUT: togepi_hw_portal_timeout(); break;
            case CLOUD_JOB_ONLINE:         togepi_ancs_start(); /* fall through */
            case CLOUD_JOB_SYNC:           last_sync_us = esp_timer_get_time(); run_sync(); break;
            case CLOUD_JOB_VOICE:          run_voice(); break;
            case CLOUD_JOB_MEMO:           run_memo(); break;
            case CLOUD_JOB_DB_METER:       run_db_meter(); break;
        }
    }
}

void togepi_cloud_post(cloud_job_t job) {
    if (job == CLOUD_JOB_MEMO) s_memo = MEMO_RECORDING;
    if (s_jobs) xQueueSend(s_jobs, &job, 0);
}

void togepi_cloud_init(void) {
    s_mx = xSemaphoreCreateMutex();
    s_jobs = xQueueCreate(12, sizeof(cloud_job_t));
    s_audio = heap_caps_malloc(AUDIO_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_text = heap_caps_malloc(TEXT_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    copy_text(s_agenda.status, sizeof(s_agenda.status), "尚未同步");
    if (!s_mx || !s_jobs || !s_audio || !s_text) { ESP_LOGE(TAG, "cloud worker: out of memory"); return; }
    /* Internal RAM stack: this task reads and writes NVS */
    xTaskCreate(worker, "cloud", 11264, NULL, 3, NULL);
}
