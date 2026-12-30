/* vt_gain.h: cc -DHOST_TEST -Isrc/fg -Isrc/vt src/tests/test_gain.c && ./a.out [frames.txt of the recording] */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "vt_gain.h"
static struct gn v;
static struct fg_jit j;
static unsigned long T;
static uint32_t ix, us, seed = 7u, key = 1u;
static int32_t noise(int32_t w) { seed = seed * 1664525u + 1013904223u; return w ? (int32_t)((seed >> 12) % (uint32_t)(2 * w + 1)) - w : 0; }
static void frame(uint32_t sub, uint32_t tail, int32_t wob) {
    const uint32_t s = (uint32_t)((int32_t)sub + noise(300)), d = s + 2000u + (uint32_t)((int32_t)tail + noise(wob));
    ix++; us += 33367u;
    j.ix = j.done_ix = ix; j.lock = 1u; j.pass_us = 2000u; j.mean_us = 33400u;
    j.rel_us[ix % 8u] = us; j.done_us[ix % 8u] = us + d;
    j.slot_ix[ix % 4u] = ix; j.slot_sub_us[ix % 4u] = us + s;
}
static void play(uint32_t halves, uint32_t sub, uint32_t tail, int32_t wob, int stick, int vec) {
    for (; halves--; ) { for (int i = 0; i < 15; i++) frame(sub, tail, wob); T += 500u; gn_feed(&v, &j, stick, vec, 90000u, key, T); gn_tick(&v, T); }
}
static void again(void) { memset(&v, 0, sizeof(v)); memset(&j, 0, sizeof(j)); ix = 100u; us = 4000000000u; T = 100000u; key = 1u; }     /* us goes round */
static uint32_t one(uint32_t s0, uint32_t t0, uint32_t s1, uint32_t t1, int32_t wob) {
    again(); play(12u, s0, t0, wob, 0, 0); assert(gn_change(&v, T)); play(26u, s1, t1, wob, 0, 0); return v.state;
}
/* A street with a line in front of the GPU, which begins with a frame 27 ms before its last commands. hold: the pad is held until the line is short, as fg_keep.h
 * does it: 0 never, 1 always, 2 in turns of 3 s, 3 from the change on, 4 until the change. Returns how it ended; what it says must hold for the load that was taken out. */
static uint32_t street(int32_t load, int32_t gain, uint32_t hold) {
    int64_t e[3] = { 0, 0, 0 }, r = 0, shown = 0;
    uint32_t i;
    again();
    for (i = 0u; i < 900u; i++) {
        const int after = i >= 450u, on = hold == 1u || (hold == 2u && i / 90u % 2u) || (hold == 3u && after) || (hold == 4u && !after);
        const int32_t w = load - (after ? gain : 0) + noise(700);
        int64_t pad = e[1] - (on ? 9000 : 31000), s, d;
        if (pad < r + 20000) pad = r + 20000;
        if (pad < e[1] - 31000) pad = e[1] - 31000;
        if (i < 3u || pad < shown - 33367 - 4000) pad = r + 33367;                             /* the screen does not take them faster */
        s = pad + 61000 + noise(400);
        d = s > e[2] + 200 ? s : e[2] + 200;
        r = pad; shown = shown + 33367 > pad + 33367 ? shown + 33367 : pad + 33367;
        ix++; j.ix = j.done_ix = ix; j.lock = 1u; j.pass_us = 2000u; j.mean_us = (uint32_t)(load > 33367 ? load : 33367);
        j.rel_us[ix % 8u] = (uint32_t)pad; j.slot_ix[ix % 4u] = ix; j.slot_sub_us[ix % 4u] = (uint32_t)d; j.slot_gate_us[ix % 4u] = (uint32_t)(d - s);
        s = d; d = (s - 27000 > e[2] ? s - 27000 : e[2]) + w; if (d < s + 2300) d = s + 2300;
        e[0] = e[1]; e[1] = e[2]; e[2] = d; j.done_us[ix % 8u] = (uint32_t)d; e[0] = 0;
        if (i == 450u) (void)gn_change(&v, T);
        if (i % 15u == 14u) { T += 500u; gn_feed(&v, &j, 0, 0, 90000u, 1u, T); gn_tick(&v, T); }
    }
    return v.state;
}
static void streets(void) {
    static const int32_t load[4] = { 36000, 38000, 40000, 42000 }, gain[5] = { 0, 2000, 4000, 6000, -4000 };
    uint32_t a, b, h, exact = 0u, least = 0u;
    for (a = 0u; a < 4u; a++) for (b = 0u; b < 5u; b++) for (h = 0u; h < 5u; h++) {
        const uint32_t s = street(load[a], gain[b], h);
        const int32_t off = -v.d - gain[b];
        if (!gain[b]) { assert(s == GN_SAME); continue; }
        if (s != (gain[b] > 0 ? GN_LESS : GN_MORE) || (v.least ? (int32_t)gn_ms_of(&v) * 1000 > gn_abs(gain[b]) + 300 : gn_abs(off) > 1000))
            printf("  %d us, %d less, hold %u: %s %d +-%d least %u, gap %d -> %d\n", load[a], gain[b], h, GN_NAME[s], v.d, v.err, v.least, v.a.gap, v.b.gap), assert(0);
        if (load[a] - gain[b] > 33800) assert(!v.least);
        exact += !v.least; least += v.least;
    }
    printf("  with a line in front of the GPU, its hold off, on, in turns and switched with the setting: %u numbers within 1 ms, %u \"at least\", none wrong\n", exact, least);
}
static void recording(const char *path) {       /* ms sub tail pass lag per stick lock, one frame per line; "C" = a change went in */
    FILE *f = fopen(path, "r"); char l[200]; unsigned long next = 0ul; int stick = 0, n = 0;
    assert(f); again();
    while (fgets(l, sizeof(l), f)) {
        double ms, sub, tail, pass, lag, per; int st, lock;
        if (l[0] == 'C') { ms = atof(l + 2); T = (unsigned long)ms; printf("  %.1f s: a change went in, %u s at rest before it (tail %d us) -> %s\n", ms / 1000., gn_mean_of(&v).n, gn_mean_of(&v).tail, gn_change(&v, T) ? "measuring" : "nothing to compare"); n = 1; continue; }
        if (sscanf(l, "%lf %lf %lf %lf %lf %lf %d %d", &ms, &sub, &tail, &pass, &lag, &per, &st, &lock) != 8) continue;
        ix++; j.ix = j.done_ix = ix; j.lock = (uint32_t)lock; j.pass_us = (uint32_t)pass; j.mean_us = (uint32_t)per;
        us = (uint32_t)(ms * 1000.); j.rel_us[ix % 8u] = us; j.slot_ix[ix % 4u] = ix; j.slot_sub_us[ix % 4u] = us + (uint32_t)sub; j.done_us[ix % 8u] = us + (uint32_t)(sub + tail + pass);
        stick |= st;
        if (ms < next) continue;
        next = (unsigned long)ms + 500u; T = (unsigned long)ms;
        if (lock) gn_feed(&v, &j, stick, 0, (uint32_t)lag, 1u, T);
        gn_tick(&v, T); stick = 0;
        if (n && v.state != GN_BUSY) { printf("  %.1f s: %s; before %.2f ms, after %.2f ms, difference %.2f +- %.2f, commands %.1f -> %.1f, lag %.0f -> %.0f\n", ms / 1000., GN_NAME[v.state], v.a.tail / 1000., v.b.tail / 1000., v.d / 1000., v.err / 1000., v.a.sub / 1000., v.b.sub / 1000., v.a.lag / 1000., v.b.lag / 1000.); n = 0; }
    }
    fclose(f);
}
int main(int argc, char **argv) {
    struct gn_row t[GN_LEVELS];
    if (argc > 1) { recording(argv[1]); return 0; }
    assert(one(61000u, 5500u, 61000u, 1500u, 300) == GN_LESS && gn_ms_of(&v) == 4u && !v.least && v.err <= 1000);
    assert(one(61000u, 5500u, 61000u, 300u, 300) == GN_LESS && v.least && gn_ms_of(&v) == 5u);      /* done with the commands: the rest of it is not seen */
    assert(one(61000u, 400u, 61000u, 4700u, 300) == GN_MORE && v.least && gn_ms_of(&v) == 4u);
    { uint32_t i, bad = 0u;                                                                 /* the commands come 1.4 ms later and the frame ends when it did: no gain; and with a real one of 4 ms only what the end says */
      for (i = 0u; i < 200u; i++) { uint32_t r = one(61000u, 5500u, 62400u, 4100u, 300 + (int32_t)(i % 3u) * 600); bad += r == GN_LESS || r == GN_MORE; }
      assert(!bad); assert(one(61000u, 5500u, 62000u, 1000u, 300) == GN_LESS && gn_ms_of(&v) <= 4u && gn_ms_of(&v) >= 3u); }
    streets();
    assert(one(61000u, 5500u, 61000u, 5200u, 300) == GN_SAME && one(61000u, 5500u, 61000u, 5500u, 0) == GN_SAME);
    assert(one(61000u, 500u, 61000u, 500u, 100) == GN_FREE);                                /* what was recorded on 28 December */
    assert(one(61000u, 5500u, 57000u, 500u, 300) == GN_ROAD && one(61000u, 5500u, 66000u, 5500u, 300) == GN_ROAD);       /* the road falls away at the same moment */
    { uint32_t i, no = 0u, bad = 0u;                                                        /* very uneven: an answer only when it is a right one */
      for (i = 0u; i < 200u; i++) { uint32_t r = one(61000u, 9000u, 61000u, 9000u, 8000); no += r == GN_NOISY; bad += r == GN_LESS || r == GN_MORE; }
      printf("  very uneven, 200 times without a change: no answer %u, a wrong one %u\n", no, bad); assert(bad <= 10u); }
    /* not at rest: before, after, one car that goes by, and the one that stays */
    again(); play(3u, 61000u, 5000u, 200, 0, 0); assert(!gn_change(&v, T) && v.state == GN_STILL);
    again(); play(12u, 61000u, 5000u, 200, 0, 0); play(1u, 61000u, 5000u, 200, 1, 0); assert(!gn_change(&v, T));
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(4u, 61000u, 500u, 200, 0, 0); play(1u, 61000u, 500u, 200, 1, 0); assert(v.state == GN_STILL); play(20u, 61000u, 500u, 200, 0, 0); assert(v.state == GN_STILL);
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(4u, 61000u, 500u, 200, 0, 0); play(2u, 61000u, 500u, 200, 0, 1); play(16u, 61000u, 500u, 200, 0, 0); assert(v.state == GN_LESS);
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(6u, 61000u, 500u, 200, 0, 1); assert(v.state == GN_STILL);
    /* changed in a menu: the seconds before the menu count, those behind it settle first */
    again(); play(12u, 61000u, 5000u, 200, 0, 0); T += 20000u; play(4u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(16u, 61000u, 500u, 200, 0, 0); assert(v.state == GN_LESS && v.least && gn_ms_of(&v) == 4u);
    again(); play(12u, 61000u, 5000u, 200, 0, 0); T += 400000u; play(3u, 61000u, 5000u, 200, 0, 0); assert(!gn_change(&v, T));
    /* a menu while it measures, and he never comes back */
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); for (int i = 0; i < 120; i++) { T += 250u; gn_tick(&v, T); } assert(v.state == GN_STILL);
    /* twice without moving: the second one begins with the seconds of the first; too soon, and there is nothing to compare */
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(14u, 61000u, 500u, 200, 0, 0); assert(v.state == GN_LESS); assert(gn_change(&v, T)); play(14u, 61000u, 5000u, 200, 0, 0); assert(v.state == GN_MORE);
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(4u, 61000u, 500u, 200, 0, 0); assert(!gn_change(&v, T));
    /* something else at the same time */
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); play(6u, 61000u, 500u, 200, 0, 0); key = 2u; play(1u, 61000u, 500u, 200, 0, 0); assert(v.state == GN_OTHER);
    /* garbage from a game that is closing */
    again(); play(12u, 61000u, 5000u, 200, 0, 0); assert(gn_change(&v, T)); memset(&j, 0, sizeof(j)); for (int i = 0; i < 80; i++) { T += 500u; gn_feed(&v, &j, 0, 0, 0u, 1u, T); gn_tick(&v, T); } assert(v.state == GN_STILL);
    memset(&j, 0xa5, sizeof(j)); again(); memset(&j, 0xa5, sizeof(j)); for (int i = 0; i < 80; i++) { T += 500u; gn_feed(&v, &j, 0, 0, ~0u, 1u, T); } assert(v.n == 0u);
    /* the table */
    memset(t, 0, sizeof(t));
    gn_keep(t, 0u, 4u, GN_LESS, 4u, 0u, 10ul); assert(t[4].how == GN_LESS && t[4].ms == 4u && !t[4].vs && t[4].at == 10ul);
    gn_keep(t, 4u, 0u, GN_MORE, 5u, 0u, 11ul); assert(t[4].how == GN_LESS && t[4].ms == 5u && t[4].at == 11ul && !t[0].how);
    gn_keep(t, 1u, 4u, GN_LESS, 2u, 0u, 12ul); assert(!t[4].vs && t[4].ms == 5u);
    gn_keep(t, 0u, 4u, GN_FREE, 0u, 0u, 13ul); assert(t[4].ms == 5u);
    gn_keep(t, 1u, 3u, GN_LESS, 2u, 0u, 14ul); assert(t[3].vs == 1u && t[3].ms == 2u); gn_keep(t, 0u, 3u, GN_SAME, 7u, 0u, 15ul); assert(t[3].how == GN_SAME && !t[3].vs && !t[3].ms);
    gn_keep(t, 2u, 2u, GN_LESS, 9u, 0u, 16ul); gn_keep(t, 9u, 1u, GN_LESS, 9u, 0u, 16ul); gn_keep(t, 0u, 1u, GN_ROAD, 9u, 0u, 16ul); assert(!t[2].how && !t[1].how);
    puts("test_gain: all good");
    return 0;
}
