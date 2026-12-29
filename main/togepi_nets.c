#include "togepi_nets.h"

#include <stdio.h>
#include <string.h>

void nets_add(nets_t *l, const char *ssid, const char *pass) {
    if (!ssid || !ssid[0]) return;
    net_t e;
    memset(&e, 0, sizeof(e));
    snprintf(e.ssid, sizeof(e.ssid), "%s", ssid);
    snprintf(e.pass, sizeof(e.pass), "%s", pass ? pass : "");
    int at = -1;
    for (int i = 0; i < l->count; i++) if (strcmp(l->n[i].ssid, e.ssid) == 0) at = i;
    if (at >= 0) {
        if (!e.pass[0]) memcpy(e.pass, l->n[at].pass, sizeof(e.pass));
    } else {
        at = l->count < NETS_MAX ? l->count++ : NETS_MAX - 1;    /* full: the oldest one goes */
    }
    memmove(&l->n[1], &l->n[0], sizeof(net_t) * (size_t)at);
    l->n[0] = e;
}

bool nets_remove(nets_t *l, int index) {
    if (index < 0 || index >= l->count) return false;
    memmove(&l->n[index], &l->n[index + 1], sizeof(net_t) * (size_t)(l->count - index - 1));
    l->count--;
    memset(&l->n[l->count], 0, sizeof(net_t));
    return true;
}

void nets_sanitize(nets_t *l) {
    if (l->count < 0 || l->count > NETS_MAX) l->count = 0;
    for (int i = l->count - 1; i >= 0; i--) {
        l->n[i].ssid[sizeof(l->n[i].ssid) - 1] = '\0';
        l->n[i].pass[sizeof(l->n[i].pass) - 1] = '\0';
        if (!l->n[i].ssid[0]) nets_remove(l, i);
    }
}

int nets_next(int count, int current, int tries, int *wait_s) {
    static const int PAUSE[6] = { 2, 5, 15, 30, 60, 180 };
    if (count <= 0) { *wait_s = 180; return 0; }
    /* Go through every network quickly, then rest longer after each full round */
    int round = tries / count;
    bool round_done = tries > 0 && tries % count == 0;
    *wait_s = round_done ? PAUSE[round > 6 ? 5 : round - 1] : 1;
    return tries == 0 ? current : (current + 1) % count;
}

void nets_html_escape(char *out, int cap, const char *in) {
    int o = 0;
    for (; *in; in++) {
        const char *r = *in == '&' ? "&amp;" : *in == '<' ? "&lt;" : *in == '>' ? "&gt;" : *in == '"' ? "&quot;" : *in == '\'' ? "&#39;" : NULL;
        int n = r ? (int)strlen(r) : 1;
        if (o + n >= cap) break;
        if (r) memcpy(out + o, r, (size_t)n);
        else out[o] = *in;
        o += n;
    }
    out[o] = '\0';
}
