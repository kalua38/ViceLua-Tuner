/* fg_keep.h -- keeps the line in front of the GPU short while the GPU sets the pace. Daemon only: nothing new inside the game.
 *
 * The pad of frame m can be read as soon as frame m - 2 has left the GPU; earlier than that only makes it older. But the wait of the runtime ends
 * 33.9 ms after the last pad read at the latest, so where a frame takes longer than that there is no wait at all: in the recording of 28 December
 * at 1440p the pad was read 31.7 ms before that end in places over 36 ms, almost a whole frame of lag that buys nothing. The byte of fg_follow=
 * (FG_PP_PACE_MAX) moves that end. Always on it costs frames at 34.6 to 35.5 ms: with no line at all every small delay of
 * the game reaches the GPU. So it is on only until the line is down to 8 ms, and let go until it is 12 ms again.
 *
 * Looked at every 500 ms instead of 100 it gives half as much. The limit moves by 2 ms per look at most, and the runtime itself never moves a pad read by
 * more than 1.5 ms per frame, so nothing jumps. Measured on the console on 28-12-2026, 25 pairs of turns with and without it: 19.7 ms less lag (error 2.6)
 * and 0.19 ms less per real frame (error 0.34). It works from the start since then. No access to the game: all of it runs in the tests. */
#ifndef FG_KEEP_H
#define FG_KEEP_H
#include <stdint.h>
#include <string.h>
#include "fg_sched.h"

#define FG_KEEP_PAIRS     25u       /* what was measured, for the page */
#define FG_KEEP_LAG_US    (-19674)
#define FG_KEEP_COST_US   (-193)

#define FG_KEEP_LOOK_MS   100u
#define FG_KEEP_NEAR_US   33800u    /* the game is about that slow: look every 100 ms. Below, the half second of the others is enough */
#define FG_KEEP_SLOW_US   34400u    /* mean time of a frame from which it may begin; */
#define FG_KEEP_LIGHT_US  34000u    /*   under this it is out at once: there the old limit works by itself */
#define FG_KEEP_FAR_US    12000     /* the pad is read so long before the end of m - 2: hold it, */
#define FG_KEEP_SHORT_US  8000      /*   until it is only this much */
#define FG_KEEP_OVER_US   1000      /* the limit goes by the time a frame takes now, and this much more: enough for the wait to move */
#define FG_KEEP_MOST_US   (FG_JIT_PERIOD_US + 8000u)    /* no more than the longest fg_follow= */
#define FG_KEEP_UP_US     2048      /* so much per 100 ms at most */
#define FG_KEEP_REPS      3u        /* more repeated images than this in a minute: out, */
#define FG_KEEP_OUT_MS    60000u    /*   for so long */

/* lag_soft= (version 1.2, off unless asked for). Today's rule lets the line go altogether under 8 ms and takes it up again over 12: on 28-12 that
 * was 145 changes in one game, the line swinging between 8 and 16 ms and more. The soft rule keeps what it has begun and steers the line to FG_SOFT_AIM_US:
 * the limit sits half a millisecond under the time the game takes (there the line stands still) and a little over or under it by what the line has too
 * much or too little. It never aims lower than that: at the aim and under it the line may only grow, under FG_SOFT_FLOOR_US the limit is given back whole
 * at once as today's rule does it, and it climbs no faster than today's. Its brakes are steady ones: only after FG_SOFT_CALM_MS of its own work, only for
 * what today's rule hardly ever shows in the recordings (the line under FG_SOFT_LOW_US in FG_SOFT_LOWS looks of FG_SOFT_LOWN; more than FG_SOFT_LATES late
 * frames in a minute), then today's rule for FG_SOFT_BACK_MS, and after FG_SOFT_BACKS of those today's rule until the next game. Nothing jumps at
 * the change: both rules go on from the limit that is there. */
#ifndef FG_SOFT_AIM_US
#define FG_SOFT_AIM_US    10000
#endif
#ifndef FG_SOFT_GAIN
#define FG_SOFT_GAIN      8         /* 1/8 ms of limit per ms of line */
#endif
#ifndef FG_SOFT_FLOOR_US
#define FG_SOFT_FLOOR_US  FG_KEEP_SHORT_US
#endif
#define FG_SOFT_EVEN_US   500       /* the runtime reads the pad this much after the limit (FG_JIT_SLIDE_US) */
#define FG_SOFT_LOW_US    6000      /* under this the time of a frame grows */
#ifndef FG_SOFT_LOWS
#define FG_SOFT_LOWS      8u
#endif
#define FG_SOFT_LOWN      16u
#ifndef FG_SOFT_LATES
#define FG_SOFT_LATES     6u
#endif
#define FG_SOFT_CALM_MS   3000u     /* its first seconds, and those after a menu, do not count */
#define FG_SOFT_BACK_MS   60000u
#define FG_SOFT_BACKS     3u        /* so often in a game; the next one is for the game */
#define FG_SOFT_TURN_MS   60000u    /* lag_soft=2: of heavy play */
#define FG_SOFT_SKIP_MS   3000u     /*   of which the first are not counted */
struct fg_soft_arm { uint32_t ms, frames, lag_n, late, reps; uint64_t lag, line; };
struct fg_soft {
    uint32_t back_ms, backs, gone, why;     /* why: 1 the line, 2 late frames */
    uint32_t calm_ms, lows, lates, late_was, late_seen, rep_was;
    uint32_t turn, turn_ms, pairs, ix_was, ix_seen, say;    /* say: 1 a turn began, 2 a brake, 4 a pair is complete */
    struct fg_soft_arm now[2], sum[2];      /* [1] = soft */
    int64_t d, d2;                          /* lag with soft less lag without, per pair: sum and sum of squares */
};
struct fg_keep_in {
    uint32_t can;                   /* the world is drawn, our passes have their own queue, and nobody set the wait by hand */
    uint32_t shown, shown_us;       /* images that reached the screen, and when the last one did */
};
struct fg_keep {
    uint32_t hold, lim, byte;       /* byte: what the game should have, in 256 us; 0 = the limit of the runtime */
    int32_t  early;                 /* us from the pad read to the end of m - 2 */
    uint32_t seen, flips, flips_us, reps, out_ms, outs;     /* reps: in ms, one is 60000 / FG_KEEP_REPS, and it runs out by itself */
    uint32_t soft, heavy, repn;     /* soft: the key, 0 = all below is never touched; heavy: this look the rule had two frames to go by; repn: images that stood twice */
    struct fg_soft s;
};
/* lag_soft=2: soft, today, today, soft, ... so that a game that gets heavier or lighter by and by does not favour one of them */
static inline uint32_t fg_soft_turn(uint32_t t) { return !((t + 1u) >> 1 & 1u); }
static inline uint32_t fg_soft_acts(const struct fg_keep *k) {
    return k->soft && !k->s.gone && !k->s.back_ms && (k->soft != 2u || fg_soft_turn(k->s.turn));
}
static inline void fg_soft_back(struct fg_keep *k, uint32_t why) {
    struct fg_soft *s = &k->s;
    s->why = why;
    s->lows = s->lates = s->calm_ms = 0u;
    s->back_ms = FG_SOFT_BACK_MS;
    if (++s->backs > FG_SOFT_BACKS)
        s->gone = 1u;
    s->say |= 2u;
}
/* The soft rule, with k->early known. 0 = it has just gone back: today's rule sets the limit of this look. */
static inline uint32_t fg_soft_rule(struct fg_keep *k, const struct fg_jit *j, int32_t step) {
    const int32_t was = (int32_t)(k->lim ? k->lim : FG_JIT_PERIOD_US);
    int32_t to;
    if (k->s.calm_ms >= FG_SOFT_CALM_MS) {
        k->s.lows = (k->s.lows << 1 | (k->early < FG_SOFT_LOW_US)) & ((1u << FG_SOFT_LOWN) - 1u);
        if ((uint32_t)__builtin_popcount(k->s.lows) >= FG_SOFT_LOWS) {
            fg_soft_back(k, 1u);
            return 0u;
        }
    }
    if (!k->hold && k->early <= FG_KEEP_FAR_US) {       /* it begins where today's rule begins */
        k->lim = k->byte = 0u;
        return 1u;
    }
    k->hold = 1u;
    to = (int32_t)j->mean_us - FG_SOFT_EVEN_US + (k->early - FG_SOFT_AIM_US) / FG_SOFT_GAIN;
    if (to > (int32_t)(j->mean_us + FG_KEEP_OVER_US))
        to = (int32_t)(j->mean_us + FG_KEEP_OVER_US);
    if (to > (int32_t)FG_KEEP_MOST_US)
        to = (int32_t)FG_KEEP_MOST_US;
    if (to > was + step)
        to = was + step;
    if (k->early > FG_SOFT_AIM_US && to < was - 2 * step)      /* down in steps as well while the line is long enough; at the aim and under it the line only grows from this look on */
        to = was - 2 * step;
    if (k->early < FG_SOFT_FLOOR_US || to < (int32_t)FG_JIT_PERIOD_US)
        to = (int32_t)FG_JIT_PERIOD_US;                 /* the whole limit back at once, as today's rule: the line grows as fast as it can */
    k->lim = (uint32_t)to;
    k->byte = to > (int32_t)FG_JIT_PERIOD_US ? ((uint32_t)to + 128u) >> 8 : 0u;
    return 1u;
}

/* The rule. The newest two frames of which both times are known. */
static inline void fg_keep_rule(struct fg_keep *k, const struct fg_jit *j, uint32_t ms) {
    const uint32_t done = j->done_ix, ix = j->ix;
    uint32_t i, n = 0u;
    int32_t sum = 0, to, step = FG_KEEP_UP_US * (int32_t)(ms < 200u ? ms : 200u) / 100;
    if (j->mean_us < (k->lim ? FG_KEEP_LIGHT_US : FG_KEEP_SLOW_US) || k->out_ms || ix - done > 4u) {
        k->hold = k->lim = k->byte = 0u;
        k->early = 0;
        return;
    }
    for (i = 0u; i < 2u; i++) {
        const uint32_t m = (ix - done < 2u ? ix : done + 2u) - i;
        const int32_t d = (int32_t)(j->done_us[(m - 2u) % FG_JIT_RING] - j->rel_us[m % FG_JIT_RING]);
        if (d > -100000 && d < 100000) {        /* else half written, or a pause */
            sum += d;
            n++;
        }
    }
    if (n < 2u)
        return;
    k->early = sum / 2;
    if (k->soft) {
        k->heavy = 1u;
        if (fg_soft_acts(k) && fg_soft_rule(k, j, step))
            return;
    }
    k->hold = k->early > FG_KEEP_FAR_US ? 1u : k->early < FG_KEEP_SHORT_US ? 0u : k->hold;
    if (!k->hold) {                             /* let go: no frame waits for nothing */
        k->lim = k->byte = 0u;
        return;
    }
    to = (int32_t)(j->mean_us + FG_KEEP_OVER_US < FG_KEEP_MOST_US ? j->mean_us + FG_KEEP_OVER_US : FG_KEEP_MOST_US);
    to -= (int32_t)(k->lim ? k->lim : FG_JIT_PERIOD_US);
    k->lim = (uint32_t)((int32_t)(k->lim ? k->lim : FG_JIT_PERIOD_US) + (to < step ? to : step));
    k->byte = (k->lim + 128u) >> 8;
}
/* Images that stood twice. One long frame is one of them, however long it was. */
static inline void fg_keep_repeats(struct fg_keep *k, const struct fg_keep_in *in, uint32_t ms) {
    const uint32_t n = in->shown - k->flips, us = in->shown_us - k->flips_us, one = 60000u / FG_KEEP_REPS;
    k->out_ms -= k->out_ms < ms ? k->out_ms : ms;
    k->reps -= k->reps < ms ? k->reps : ms;
    if (k->seen && n && n < 200u && us < 3000000u && (us + FG_JIT_VBLANK_US / 2u) / FG_JIT_VBLANK_US > n && (k->repn += k->soft != 0u, k->reps += one) > 60000u) {
        k->reps = 0u;
        k->out_ms = FG_KEEP_OUT_MS;
        k->outs++;
    }
    if (n || !k->seen) {
        k->flips = in->shown;
        k->flips_us = in->shown_us;
    }
    k->seen = 1u;
}

/* lag_soft= around the rule: its brakes, and with 2 the turns and what they count. */
static inline void fg_soft_look(struct fg_keep *k, const struct fg_jit *j, uint32_t ms) {
    struct fg_soft *s = &k->s;
    const uint32_t acted = fg_soft_acts(k), late = s->late_seen ? j->late - s->late_was : 0u, reps = k->repn - s->rep_was;
    const uint32_t frames = s->ix_seen && j->ix - s->ix_was < 64u ? j->ix - s->ix_was : 0u;
    s->late_was = j->late;
    s->late_seen = 1u;
    s->rep_was = k->repn;
    k->heavy = 0u;
    fg_keep_rule(k, j, ms);
    s->ix_seen = k->heavy;
    s->ix_was = j->ix;
    if (!k->heavy) {                            /* light, a turn of fg_keep's own brake, half written: none of it counts */
        s->calm_ms = 0u;
        s->lows = 0u;
        return;
    }
    s->back_ms -= s->back_ms < ms ? s->back_ms : ms;
    s->lates -= s->lates < ms ? s->lates : ms;
    if (acted && fg_soft_acts(k)) {
        if (s->calm_ms < FG_SOFT_CALM_MS)
            s->calm_ms += ms;
        else if (late && late < 8u && (s->lates += late * (60000u / FG_SOFT_LATES)) > 60000u)
            fg_soft_back(k, 2u);
    }
    if (k->soft != 2u || s->gone)
        return;
    s->turn_ms += ms;
    if (s->turn_ms > FG_SOFT_SKIP_MS) {
        struct fg_soft_arm *a = &s->now[fg_soft_turn(s->turn)];
        a->ms += ms;
        a->frames += frames;
        a->late += late < 8u ? late : 0u;
        a->reps += reps;
        a->line += (uint64_t)(k->early > 0 ? k->early : 0);
        if (j->lag_us && j->lag_us < 400000u) {
            a->lag += j->lag_us;
            a->lag_n++;
        }
    }
    if (s->turn_ms < FG_SOFT_TURN_MS)
        return;
    s->turn_ms = 0u;
    s->calm_ms = 0u;
    s->lows = 0u;
    s->say |= 1u;
    if (++s->turn & 1u)
        return;
    if (s->now[0].lag_n && s->now[1].lag_n) {   /* a pair */
        const int64_t d = (int64_t)(s->now[1].lag / s->now[1].lag_n) - (int64_t)(s->now[0].lag / s->now[0].lag_n);
        uint32_t i;
        for (i = 0u; i < 2u; i++) {
            s->sum[i].ms += s->now[i].ms; s->sum[i].frames += s->now[i].frames; s->sum[i].lag_n += s->now[i].lag_n;
            s->sum[i].late += s->now[i].late; s->sum[i].reps += s->now[i].reps; s->sum[i].lag += s->now[i].lag; s->sum[i].line += s->now[i].line;
        }
        s->d += d;
        s->d2 += d * d;
        s->pairs++;
        s->say |= 4u;
    }
    memset(s->now, 0, sizeof(s->now));
}

/* A look, ms after the last one. Afterwards k->byte says what the game should have. */
static inline void fg_keep_look(struct fg_keep *k, const struct fg_jit *j, const struct fg_keep_in *in, uint32_t ms) {
    if (!in->can || !j->lock || !j->proved || !j->on || ms > 2000u) {
        k->hold = k->lim = k->byte = k->seen = 0u;          /* a menu, loading, a pause */
        k->early = 0;
        if (k->soft)
            k->s.calm_ms = k->s.lows = k->s.ix_seen = k->s.late_seen = 0u;
        return;
    }
    fg_keep_repeats(k, in, ms);
    if (!k->soft) {
        fg_keep_rule(k, j, ms);
        return;
    }
    fg_soft_look(k, j, ms);
}
#endif
