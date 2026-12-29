#include "togepi_nets.h"
#include <stdio.h>
#include <string.h>
#define CHECK(c) printf("%s %s\n", (c) ? "PASS" : "**FAIL**", #c)
int main(void) {
    nets_t l;
    memset(&l, 0, sizeof(l));
    nets_add(&l, "home", "h1"); nets_add(&l, "phone", "p1");
    CHECK(l.count == 2 && !strcmp(l.n[0].ssid, "phone") && !strcmp(l.n[1].ssid, "home"));
    nets_add(&l, "home", "");
    CHECK(l.count == 2 && !strcmp(l.n[0].ssid, "home") && !strcmp(l.n[0].pass, "h1"));
    nets_add(&l, "home", "h2");
    CHECK(l.count == 2 && !strcmp(l.n[0].pass, "h2"));
    nets_add(&l, "school", "s"); nets_add(&l, "cafe", "c"); nets_add(&l, "fifth", "f");
    CHECK(l.count == NETS_MAX && !strcmp(l.n[0].ssid, "fifth") && !strcmp(l.n[3].ssid, "home"));
    CHECK(!nets_remove(&l, 9) && !nets_remove(&l, -1));
    CHECK(nets_remove(&l, 3) && nets_remove(&l, 0) && l.count == 2 && !strcmp(l.n[0].ssid, "cafe") && !strcmp(l.n[1].ssid, "school"));
    nets_add(&l, "", "x"); CHECK(l.count == 2);
    memset(&l, 0xFF, sizeof(l)); nets_sanitize(&l); CHECK(l.count == 0);
    int w, idx = 0, seen = 0;
    CHECK(nets_next(3, 1, 0, &w) == 1);                       /* dropped: same network again */
    for (int t = 1; t <= 3; t++) { seen |= 1 << idx; idx = nets_next(3, idx, t, &w); CHECK(t < 3 ? w == 1 : w == 2); }
    CHECK(seen == 7 && idx == 0);                             /* all three tried within one round */
    CHECK((nets_next(3, 0, 600, &w), w) == 180);
    CHECK(nets_next(1, 0, 1, &w) == 0 && w == 2);
    CHECK(nets_next(0, 0, 5, &w) == 0);
    char o[200]; nets_html_escape(o, sizeof(o), "<b>\"A&B'"); CHECK(!strcmp(o, "&lt;b&gt;&quot;A&amp;B&#39;"));
    nets_html_escape(o, 6, "<<<<"); CHECK(!strcmp(o, "&lt;"));
    return 0;
}
