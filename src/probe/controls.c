/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * ap-controls: a sound card's mixer controls, for probing a head unit by hand over adb. Not part of the mod.
 *   ap-controls [CARD=0]              every control: number, type, name and value(s)
 *   ap-controls CARD get ID           one control's name and first value
 *   ap-controls CARD set ID VALUE     sets its first value, then shows it
 * Lines start "CONTROLS".
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tinyalsa/asoundlib.h>

static void values(struct mixer_ctl *c) {
    enum mixer_ctl_type t = mixer_ctl_get_type(c);
    unsigned n = mixer_ctl_get_num_values(c);
    if (t == MIXER_CTL_TYPE_ENUM) {
        int cur = mixer_ctl_get_value(c, 0);
        printf(" = %s [", cur >= 0 ? mixer_ctl_get_enum_string(c, cur) : "?");
        for (unsigned e = 0; e < mixer_ctl_get_num_enums(c); e++) printf("%s%s", e ? "|" : "", mixer_ctl_get_enum_string(c, e));
        printf("]");
    } else if (t == MIXER_CTL_TYPE_BOOL || t == MIXER_CTL_TYPE_INT) {
        printf(" =");
        for (unsigned i = 0; i < n && i < 16; i++) printf("%s%d", i ? "," : " ", mixer_ctl_get_value(c, i));
        if (n > 16) printf(",...");
        if (t == MIXER_CTL_TYPE_INT) printf(" (%d to %d)", mixer_ctl_get_range_min(c), mixer_ctl_get_range_max(c));
    } else {
        printf(" (%u values)", n);
    }
}

static void one(struct mixer_ctl *c, unsigned id) {
    printf("CONTROLS %u %s \"%s\"", id, mixer_ctl_get_type_string(c), mixer_ctl_get_name(c));
    values(c);
    printf("\n");
}

int main(int argc, char **argv) {
    unsigned card = argc > 1 ? atoi(argv[1]) : 0;
    struct mixer *m = mixer_open(card);
    if (!m) { printf("CONTROLS card %u: FAILED to open its mixer\n", card); return 1; }
    if (argc > 3 && (!strcmp(argv[2], "get") || !strcmp(argv[2], "set"))) {
        unsigned id = atoi(argv[3]);
        struct mixer_ctl *c = mixer_get_ctl(m, id);
        if (!c) { printf("CONTROLS card %u has no control %u\n", card, id); mixer_close(m); return 1; }
        if (!strcmp(argv[2], "set")) {
            if (argc < 5) { fprintf(stderr, "usage: %s CARD set ID VALUE\n", argv[0]); mixer_close(m); return 2; }
            int ok = mixer_ctl_set_value(c, 0, atoi(argv[4])) == 0;
            printf("CONTROLS set %u to %s: %s\n", id, argv[4], ok ? "ok" : "FAILED");
        }
        printf("CONTROLS %u \"%s\" = %d\n", id, mixer_ctl_get_name(c), mixer_ctl_get_value(c, 0));
        mixer_close(m);
        return 0;
    }
    unsigned n = mixer_get_num_ctls(m);
    printf("CONTROLS card %u \"%s\": %u controls\n", card, mixer_get_name(m), n);
    for (unsigned i = 0; i < n; i++) {
        struct mixer_ctl *c = mixer_get_ctl(m, i);
        if (c) one(c, i);
    }
    mixer_close(m);
    return 0;
}
