/* fg_lag.h -- from the pad read to the screen, in the same way with Frame Generation on and off.
 *
 * The game counts its frames in the flipArg of every flip. While frames are generated we know which pad read belongs to
 * which frame (fg_sched.h), so we know how far the two counts are apart, and that stays the same when Frame Generation is
 * switched off: from then on the flips alone tell when the frame of a pad read came to the screen. Nothing is reckoned, both
 * times are the console's own. A menu may move the counts, so afterwards nothing is said until Frame Generation was on again.
 *
 * It ends where the picture leaves the console for the TV. A generated image shows half of what a frame brings one refresh
 * earlier; here only the real frames count. No access to the game and none to the disk: all of it runs in the tests. */
#ifndef FG_LAG_H
#define FG_LAG_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fg_runtime.h"
#include "fg_sched.h"

#define FG_LAG_PARTS     6u
#define FG_LAG_SETTLE_US 1500000u       /* the frames that were under way when a setting changed belong to neither */
#define FG_LAG_LONG_US   120000000u     /* a part lasts no longer: later on it is another place */
#define FG_LAG_BINS      80u            /* of 3 ms, from 30 ms on */

struct fg_lag_what { uint8_t fg, mode, copy, follow; };     /* fg 0: no image is generated, 1: between two frames, 2: Low-Latency 2x, ahead of the frame; follow: ms at work, and 16 = it is choosing */
struct fg_lag_part {
    struct fg_lag_what what;
    uint32_t n, us, frames, images;     /* frames whose lag is known; time, real frames and images in it */
    uint32_t could;                     /* real frames whose lag could have been known */
    uint64_t sum_us;
    uint16_t bin[FG_LAG_BINS];
};
struct fg_lag {
    uint32_t know, k;                   /* flipArg less the number of the pad read */
    uint32_t have, flips, us, ix, skip_us;
    struct fg_lag_part now, old[FG_LAG_PARTS - 1u];         /* old: newest first */
    uint32_t closed;                    /* parts that ended, for the log: the newest one is old[0] */
};

/* Which flipArg belongs to which pad read? held_q and slot_ix are written one after the other while frames are held back
 * for their generated image, and read here a moment apart: three of the four have to agree. */
static inline void fg_lag_learn(struct fg_lag *l, const struct fg_jit *j, const struct fg_pace_ctl *s) {
    uint32_t i, m, n;
    if (!j->lock) {
        l->know = 0u;
        return;
    }
    if (!j->on || !j->proved)
        return;
    for (i = 0u; i < 2u; i++) {
        uint32_t k = (uint32_t)s->held_q[i].arg - j->slot_ix[i];
        for (m = 0u, n = 0u; m < 4u; m++)
            n += (uint32_t)s->held_q[m].arg - j->slot_ix[m] == k;
        if (n >= 3u) {
            l->k = k;
            l->know = 1u;
            return;
        }
    }
}

/* The console says which image is on the screen only when the game or the runtime asks. Asked too seldom, some real frames are
 * missed, and those are not just any: the ones that stood longer are seen more often. In the simulator the mean was up to 11 ms
 * too low then. Nothing is said about a part like that. */
static inline int fg_lag_told(const struct fg_lag_part *p) {
    return p->n >= 60u && p->us && p->n >= p->could - p->could / 10u;
}

/* Lag of the frame this flip brought to the screen, us. 0 = not known. st: struct fg_rt_ctx.flip_st_raw. */
static inline uint32_t fg_lag_of(const struct fg_lag *l, const struct fg_jit *j, const uint64_t *st) {
    uint32_t ix = (uint32_t)st[3] - l->k, us;
    if (!l->know || !j->lock || (uint32_t)st[7] > 1u || j->ix - ix >= FG_JIT_RING - 1u)
        return 0u;
    us = (uint32_t)st[1] - j->rel_us[ix % FG_JIT_RING];
    return us - 10000u < 390000u ? us : 0u;
}

static inline void fg_lag_close(struct fg_lag *l) {
    if (fg_lag_told(&l->now)) {
        memmove(&l->old[1], &l->old[0], sizeof(l->old) - sizeof(l->old[0]));
        l->old[0] = l->now;
        l->closed++;
    }
    memset(&l->now, 0, sizeof(l->now));
}

/* A look, every 12 ms while fg_measure= is on: every flip is seen. */
static inline void fg_lag_look(struct fg_lag *l, const struct fg_jit *j, const uint64_t *st, struct fg_lag_what what) {
    uint32_t flips = (uint32_t)st[0], us = (uint32_t)st[1], dt = us - l->us, lag, b;
    if (memcmp(&what, &l->now.what, sizeof(what)) != 0 || l->now.us >= FG_LAG_LONG_US) {
        if (memcmp(&what, &l->now.what, sizeof(what)) != 0)
            l->skip_us = FG_LAG_SETTLE_US;
        fg_lag_close(l);
        l->now.what = what;
    }
    if (l->have && flips == l->flips)
        return;
    b = l->have && flips - l->flips < 16u && dt < 400000u && j->ix - l->ix < 32u && j->lock;
    if (b && l->skip_us) {
        l->skip_us -= l->skip_us < dt ? l->skip_us : dt;
    } else if (b) {
        l->now.us += dt;
        l->now.frames += j->ix - l->ix;
        l->now.images += flips - l->flips;
        l->now.could += l->know ? j->ix - l->ix : 0u;
        lag = fg_lag_of(l, j, st);
        if (lag) {
            l->now.n++;
            l->now.sum_us += lag;
            b = lag < 30000u ? 0u : (lag - 30000u) / 3000u;
            l->now.bin[b < FG_LAG_BINS ? b : FG_LAG_BINS - 1u]++;
        }
    }
    l->have = 1u;
    l->flips = flips;
    l->us = us;
    l->ix = j->ix;
}

/* The value below which pct % of the frames are, ms. */
static inline uint32_t fg_lag_pct(const struct fg_lag_part *p, uint32_t pct) {
    uint32_t i, sum = 0u;
    for (i = 0u; i < FG_LAG_BINS; i++) {
        sum += p->bin[i];
        if (sum && sum * 100u >= p->n * pct)
            return 30u + 3u * i + (pct > 50u ? 3u : 0u);
    }
    return 0u;
}
static inline int fg_lag_text(const struct fg_lag_part *p, char *buf, size_t cap) {
    double s = p->us / 1e6;
    return snprintf(buf, cap, "fg_measure: %.0f s with %s: %.1f ms from the pad read to the real frame on the screen (8 of 10 between %u and %u), %.1f real frames and %.1f images per second",
                    s, !p->what.fg ? "Frame Generation off" : p->what.fg == 2u ? "Low-Latency 2x" : p->what.mode == 3u ? "MOTION 2x" : "Smooth 2x", (double)p->sum_us / p->n / 1000.0, fg_lag_pct(p, 10u), fg_lag_pct(p, 90u),
                    p->frames / s, p->images / s);
}
/* For /api/status: the newest part first. */
static inline int fg_lag_json(const struct fg_lag *l, char *buf, size_t cap) {
    int n = snprintf(buf, cap, "{\"known\":%u,\"parts\":[", l->know), i, first = 1;
    for (i = -1; i < (int)FG_LAG_PARTS - 1 && n > 0 && (size_t)n < cap; i++) {
        const struct fg_lag_part *p = i < 0 ? &l->now : &l->old[i];
        if (!fg_lag_told(p))
            continue;
        n += snprintf(buf + n, cap - (size_t)n, "%s{\"fg\":%u,\"mode\":%u,\"copy\":%u,\"follow\":%u,\"s\":%.0f,\"n\":%u,\"ms\":%.1f,\"p10\":%u,\"p90\":%u,\"real\":%.1f,\"images\":%.1f}",
                      first ? "" : ",", p->what.fg, p->what.mode, p->what.copy, p->what.follow, p->us / 1e6, p->n, (double)p->sum_us / p->n / 1000.0,
                      fg_lag_pct(p, 10u), fg_lag_pct(p, 90u), p->frames * 1e6 / p->us, p->images * 1e6 / p->us);
        first = 0;
    }
    if (n > 0 && (size_t)n < cap)
        n += snprintf(buf + n, cap - (size_t)n, "]}");
    return n;
}
#endif
