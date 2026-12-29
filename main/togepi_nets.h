#pragma once
#include <stdbool.h>

/* Up to four remembered Wi-Fi networks, newest first. Pure list logic: tested on a PC in tests/nets. */
#define NETS_MAX 4
typedef struct {
    char ssid[33];
    char pass[65];
} net_t;
typedef struct {
    int   count;
    net_t n[NETS_MAX];
} nets_t;

/* Adds or moves a network to the front. An empty password keeps the one already stored for that name. */
void nets_add(nets_t *l, const char *ssid, const char *pass);
bool nets_remove(nets_t *l, int index);
/* Repairs anything unexpected read from flash */
void nets_sanitize(nets_t *l);
/* Which network to try next and how long to wait first. tries = failures since the last success. */
int  nets_next(int count, int current, int tries, int *wait_s);
void nets_html_escape(char *out, int cap, const char *in);
