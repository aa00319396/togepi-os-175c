#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Background worker: everything that blocks (Wi-Fi setup, HTTPS, microphone) runs here,
 * so the LVGL task never freezes. */
typedef enum {
    CLOUD_JOB_BOOT = 0,
    CLOUD_JOB_OPEN_PORTAL,
    CLOUD_JOB_APPLY_WIFI,
    CLOUD_JOB_PORTAL_TIMEOUT,
    CLOUD_JOB_ONLINE,
    CLOUD_JOB_SYNC,
    CLOUD_JOB_VOICE,
    CLOUD_JOB_MEMO,
    CLOUD_JOB_DB_METER,
} cloud_job_t;

void togepi_cloud_init(void);
void togepi_cloud_post(cloud_job_t job);

/* ---- Voice assistant ---- */
typedef enum {
    VOICE_IDLE = 0,
    VOICE_LISTENING,
    VOICE_THINKING,
    VOICE_SPEAKING,
    VOICE_DONE,
    VOICE_ERROR,
} voice_state_t;

typedef struct {
    voice_state_t state;
    bool speech_heard;     /* listening: the user has started to talk */
    bool follow_up;        /* the assistant asked something back */
    int  level;            /* 0..100 microphone level */
    char heard[160];
    char reply[400];       /* also holds the error text */
} voice_info_t;

typedef struct {
    char name[20];
    char arg[96];
} voice_cmd_t;

void togepi_voice_start(const char *pet_context);
void togepi_voice_finish(void);   /* stop listening now and send */
void togepi_voice_cancel(void);
void togepi_voice_get(voice_info_t *out);
bool togepi_voice_take_cmd(voice_cmd_t *out);

/* ---- Agenda (calendar, mail, tasks) ---- */
typedef struct {
    bool valid;
    bool syncing;
    char status[96];
    char holiday[12];      /* auto, birthday, cny, halloween, xmas (from calendar titles) */
    int  n_events, n_mails, n_tasks;
    struct { int64_t ts; char when[16]; char title[80]; } events[5];
    struct { char from[48]; char text[112]; } mails[3];
    char tasks[5][80];
} agenda_t;
void togepi_agenda_get(agenda_t *out);

/* ---- Microphone tools ---- */
void togepi_db_meter_enable(bool on);
float togepi_db_meter_value(void);
typedef enum { MEMO_IDLE = 0, MEMO_RECORDING, MEMO_SAVED, MEMO_FAILED } memo_state_t;
memo_state_t togepi_memo_state(void);
