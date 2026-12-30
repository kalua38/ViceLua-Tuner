/* test_fg_lag.h -- fg_tune= (vt/fg_choose.h) and the lag that is measured the same way with Frame Generation on and off
 * (vt/fg_lag.h): alone, and through the daemon. Included by test_fg_daemon.h. */
#ifndef TEST_FG_LAG_H
#define TEST_FG_LAG_H
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fg_lag.h"

/* Frames read every 33367 us and shown lag us later; each has the flipArg ix + 777. */
struct ll_game { struct fg_jit j; struct fg_pace_ctl s; uint64_t st[8]; uint32_t us, on, lag; };
static void ll_frame(struct ll_game *g, struct fg_lag *l, struct fg_lag_what w) {
    uint32_t i = g->j.ix + 1u, k, back = g->lag / 33367u, v;
    g->us += 33367u;
    g->j.rel_us[i % FG_JIT_RING] = g->us;
    g->j.ix = i;
    g->j.lock = 1u;
    g->j.on = g->on;
    if (g->on) {
        g->j.proved = 1u;
        g->s.held_q[i & 3u].arg = i + 777u;
        g->j.slot_ix[i & 3u] = i;
        fg_lag_learn(l, &g->j, &g->s);
    }
    for (v = 0u; v < 3u; v++) {                                 /* looks: before the flips of this frame, and after each of them */
        k = i - back - 1u;
        if (v && (g->on || v == 2u)) {
            g->st[0]++;
            g->st[1] = (uint32_t)(g->j.rel_us[k % FG_JIT_RING] + g->lag - (v == 1u ? 16683u : 0u));
            g->st[3] = k + 777u - (v == 1u);
            g->st[7] = v == 1u ? 2u : k & 1u;                   /* a generated image does not count, whatever its flipArg is */
        }
        fg_lag_look(l, &g->j, g->st, w);
    }
}
static void test_fg_lag(void) {
    static struct ll_game g;
    static struct fg_lag l;
    const struct fg_lag_what on = { 1u, 3u, 4u, 16u }, off = { 0u, 3u, 4u, 0u };
    char b[1024];
    uint32_t i, k;
    memset(&g, 0, sizeof(g));
    memset(&l, 0, sizeof(l));
    g.us = 0xfff00000u;                                         /* the clock of the game goes round in the middle */
    g.lag = 98000u;
    for (i = 0u; i < 50u; i++) { g.on = 0u; ll_frame(&g, &l, off); }
    assert(!l.know && !l.now.n && !fg_lag_of(&l, &g.j, g.st));  /* never on: it does not guess */
    for (k = 0u; k < 4u; k++) {
        g.on = !(k & 1u);
        g.lag = g.on ? 98000u : 124000u;
        for (i = 0u; i < 900u; i++) ll_frame(&g, &l, g.on ? on : off);
        assert(l.know && l.k == 777u && fg_lag_of(&l, &g.j, g.st) == g.lag);
        assert(l.closed == k && l.now.sum_us == (uint64_t)l.now.n * g.lag && l.now.n > 840u && l.now.frames == l.now.n);
        assert(l.now.images - (g.on ? 2u : 1u) * l.now.n <= 2u && fg_lag_pct(&l.now, 10u) <= g.lag / 1000u && fg_lag_pct(&l.now, 90u) >= g.lag / 1000u);
    }
    fg_lag_text(&l.old[0], b, sizeof(b));
    assert(strstr(b, " s with MOTION 2x: 98.0 ms from the pad read to the real frame on the screen (8 of 10 between 96 and 99), 30.0 real frames and 59.9 images"));
    fg_lag_text(&l.now, b, sizeof(b));
    assert(strstr(b, "Frame Generation off: 124.0 ms") && strstr(b, "30.0 real frames and 30.0 images"));
    { struct fg_lag_part p = l.now; p.what.fg = 2u; fg_lag_text(&p, b, sizeof(b)); assert(strstr(b, "with Low-Latency 2x: ")); }
    fg_lag_json(&l, b, sizeof(b));
    assert(strstr(b, "{\"known\":1,\"parts\":[{\"fg\":0,") && strstr(b, "\"ms\":124.0") && strstr(b, "\"ms\":98.0"));
    /* asked too seldom, not every real frame was seen: nothing is said about that part */
    assert(fg_lag_told(&l.now) && l.now.could == l.now.frames);
    { struct fg_lag_part p = l.now; p.n = p.could * 8u / 10u; assert(!fg_lag_told(&p)); }
    /* a menu: nothing is said until it was on again, also when the counts moved there */
    g.j.lock = 0u;
    fg_lag_learn(&l, &g.j, &g.s);
    assert(!l.know && !fg_lag_of(&l, &g.j, g.st));
    g.j.ix += 5u;
    for (i = 0u; i < 60u; i++) ll_frame(&g, &l, off);
    assert(!l.know && !fg_lag_of(&l, &g.j, g.st));
    /* a slot that is being written while it is read does not matter, and one odd one out neither */
    g.on = 1u; g.lag = 98000u;
    for (i = 0u; i < 10u; i++) ll_frame(&g, &l, on);
    g.s.held_q[g.j.ix & 3u].arg++;
    fg_lag_learn(&l, &g.j, &g.s);
    assert(l.know && l.k == 777u);
    g.s.held_q[(g.j.ix + 1u) & 3u].arg += 2u;
    l.know = 0u;
    fg_lag_learn(&l, &g.j, &g.s);
    assert(!l.know);
    /* the longest there can be fits in what the page gets */
    for (i = 0u; i < FG_LAG_PARTS; i++) {
        struct fg_lag_part *p = i ? &l.old[i - 1u] : &l.now;
        p->what = (struct fg_lag_what){ 1u, 3u, 4u, 16u };
        p->n = p->frames = p->could = 65535u; p->images = 99999u; p->us = 1000000000u; p->sum_us = 65535ull * 399999u; p->bin[79] = 65535u;
    }
    l.know = 1u;
    assert(fg_lag_json(&l, b, sizeof(b)) < (int)sizeof(b) - 40);
}
#endif
