#pragma once
#include <stdbool.h>
#include <stdint.h>

/* iPhone notifications over Bluetooth LE (Apple Notification Center Service client) */
typedef struct {
    bool is_call;
    char app[40];
    char title[64];
    char body[160];
} ancs_note_t;

void togepi_ancs_start(void);
void togepi_ancs_stop(void);
bool togepi_ancs_connected(void);
/* Pops the next unread notification; returns false when there is none */
bool togepi_ancs_take(ancs_note_t *out);
