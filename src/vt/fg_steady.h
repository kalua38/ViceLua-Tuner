/* fg_steady.h -- the pad read is not left a refresh too early while the game holds its 30. Daemon only: nothing new inside the game.
 *
 * At a true 30 the runtime stretches frames that were in time (fg_jit_stretch: its bias_us gives itself the reason, 3.9 to 4.5 ms), and after each of
 * them the pad is read a refresh too early for 64 frames: 100 ms of lag instead of 84 in half of the play (recordings of 27 to 29 December 2026).
 * The runtime has a word for the second half, lift_us, that nobody wrote; alone it makes it worse (more stretches). So three things together, all of
 * them words of the runtime's own notes: bias_us is kept from climbing (only ever lowered, to a limit), lift_us is one refresh, and top[0] / top[1]
 * (the margin against hitches) are kept from sinking under a floor, because the time the stretches gave away was also what hid the hitches.
 *
 * Late images come first, and the guard itself is steady. Every game begins at the mildest of four levels. A level is one step of at most
 * 1 ms of margin (0.7 ms of lag in the replay) or 0.5 ms of the limit of bias_us. One step tighter after three minutes of play at 30 without one late or
 * repeated image, six times in a game at most. Heavy places, menus, loading and the first three seconds after each of them are not counted: what
 * happens there is not of this rule. When it is worse:
 *   lag_steady=1: twelve late or repeated images within three minutes of play at 30 (four a minute) are one step looser, and at the mildest level off
 *     for the rest of the game; no two steps within 30 s. Without the rule the recordings of 27 to 29 December have 0.8 to 1.4 of them a minute at 30
 *     (late 0 to 0.5, repeated 0.4 to 0.9), and in their worst three minutes 4, 3, 4 and 6: half of what trips it. A rule that does harm (the replay
 *     with the limit at 0: 6 to 11 late a minute) trips it within two minutes.
 *   lag_steady=2: no such count at all while the turns run: the turns without it are the comparison that 1 cannot have. After every finished pair,
 *     over all pairs so far: off for the rest of the game when there were at least three pairs and the turns with it had 2 late or repeated images a
 *     minute more than those without AND more than half as many again. No steps either: one thing is measured.
 * Where the game does not hold 30 (the GPU sets the pace, or a frame takes
 * 34.4 ms and more) it lets go of everything, lift_us too (kept there it gave more stretches in the replay), and hands bias_us back at 4 ms, where
 * the runtime keeps it by itself today: else the runtime learns it anew with late images (replay: 1.2 late per thousand without that, 0.3 to 0.9 with).
 *
 * The numbers come from the replay of the console's own frames (research/lag-study-20261229 in the workspace, jit/replay.c with this very header). No access
 * to the game here: all of it runs in the tests. */
#ifndef FG_STEADY_H
#define FG_STEADY_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "fg_sched.h"

#define FG_STEADY_LOOK_MS  100u     /* a look of its own this often while the key is on (the replay: fewer late images than with two looks a second) */
#define FG_STEADY_LEVELS   4u
#define FG_STEADY_LIFT_US  FG_JIT_VBLANK_US
/* what may ever be written, whatever the table says */
#define FG_STEADY_CAP_LOW  1500
#define FG_STEADY_CAP_HIGH 4000
#define FG_STEADY_TOP_MOST 8000u    /* the runtime itself goes up to FG_JIT_EXTRA_MAX + 1000 */
#define FG_STEADY_TOP_SLOP 128u     /* top[] sinks by some 4 us a frame: written again when it is this much under the floor */
#define FG_STEADY_RING     16u
enum { FG_STEADY_ACT_NONE = 0, FG_STEADY_ACT_LOOSER, FG_STEADY_ACT_TIGHTER, FG_STEADY_ACT_OFF };

/* The words that only the runtime for 60 Hz has, behind the ones of every runtime. The daemon is built without FG_ONLY60, so for it they lie right
 * behind its struct fg_jit; both builds check that here. Never read or written in a game with another runtime. */
struct fg_jit60 {
    uint32_t back_b, direct;
    int32_t  bias_us;
    uint32_t owed, fill_cost, lift_us;
};
#if FG_ONLY60
_Static_assert(offsetof(struct fg_jit, back_b) == offsetof(struct fg_jit, back) + 4u && offsetof(struct fg_jit, bias_us) == offsetof(struct fg_jit, back_b) + offsetof(struct fg_jit60, bias_us) &&
               offsetof(struct fg_jit, lift_us) == offsetof(struct fg_jit, back_b) + offsetof(struct fg_jit60, lift_us) && sizeof(struct fg_jit) == offsetof(struct fg_jit, back_b) + sizeof(struct fg_jit60),
               "fg_jit60 is not the end of the 60 Hz notes");
#define FG_JIT60_OFF offsetof(struct fg_jit, back_b)
#else
_Static_assert(sizeof(struct fg_jit) == offsetof(struct fg_jit, back) + 4u, "fg_jit60 does not begin where the common notes end");
#define FG_JIT60_OFF sizeof(struct fg_jit)
#endif

struct fg_steady_par {
    int32_t  cap[FG_STEADY_LEVELS];     /* bias_us is not left above this, mildest first */
    uint32_t floor[FG_STEADY_LEVELS];   /* top[] is not left under this */
    uint32_t start;                     /* the level every game begins with */
    uint32_t slow_us, light_us;         /* mean time of a frame from which it lets go, and under which it may begin again, */
    uint32_t back_ms, grace_ms;         /*   after so long; and so long after that nothing is counted */
    uint32_t bad, win_ms;               /* so many late or repeated images in so much play: one step looser, or off at the mildest */
    uint32_t gap_ms;                    /* no two steps closer than this */
    uint32_t calm_ms, ups_most;         /* so much play without a single one: one step tighter, so often in a game at most */
    int32_t  give_us; uint32_t give_ms; /* when it lets go: bias_us not under this again, looked after for so long. Else the runtime learns it anew with late images */
    uint32_t boost_ms, boost_us;        /* after each of them: so long so much more margin. No step: the runtime does the same with its own */
};
#ifndef FG_STEADY_PAR_INIT
#define FG_STEADY_PAR_INIT { { 3500, 3000, 3000, 2500 }, { 4000u, 4000u, 3000u, 3000u }, 0u, 34400u, 34000u, 1000u, 3000u, 12u, 180000u, 30000u, 180000u, 6u, 4000, 500u, 0u, 0u }
#endif
static const struct fg_steady_par FG_STEADY_PAR = FG_STEADY_PAR_INIT;

struct fg_steady_in {
    uint32_t can;                   /* Smooth, 60 Hz runtime, the copies in use, the delay control on: all that is not in the notes */
    uint32_t shown, shown_us;       /* images that reached the screen, and when the last one did */
};
struct fg_steady {
    uint32_t in;                    /* the game holds its 30: the place of this rule */
    uint32_t begun, level, off;     /* 0 = mildest; off: for the rest of the game */
    uint32_t back_ms, grace_ms, boost_ms, since_ms, calm_ms;
    uint32_t seen, late, flips, flips_us;
    uint32_t at[FG_STEADY_RING], n; /* play_ms of the last late or repeated images */
    /* what the notes should have */
    uint32_t cap_on, lift, floor, give_ms;
    int32_t  cap, give;
    /* for the log and the page */
    uint32_t bads, ups, downs, play_ms, new_bad, new_late, new_rep, act;
};

static inline void fg_steady_free(struct fg_steady *s, const struct fg_steady_par *p, uint32_t ms) {
    if (s->cap_on) {                /* it held until now */
        s->give_ms = p->give_ms;
        s->give = p->give_us > FG_STEADY_CAP_HIGH ? FG_STEADY_CAP_HIGH : p->give_us;
    } else {
        s->give_ms -= s->give_ms < ms ? s->give_ms : ms;
    }
    s->cap_on = s->lift = s->floor = 0u;
    s->cap = 0;
}
/* Late images and images that stood twice since the last look. A late one that was not filled is both: counted once. */
static inline uint32_t fg_steady_bad(struct fg_steady *s, const struct fg_jit *j, const struct fg_steady_in *in) {
    const uint32_t n = in->shown - s->flips, us = in->shown_us - s->flips_us;
    uint32_t late = j->late - s->late, rep = 0u;
    if (s->seen && n && n < 200u && us < 3000000u && (us + FG_JIT_VBLANK_US / 2u) / FG_JIT_VBLANK_US > n)
        rep = 1u;
    if (!s->seen || late > 60u)     /* the first look, or the notes began again */
        late = 0u;
    if (n || !s->seen) {
        s->flips = in->shown;
        s->flips_us = in->shown_us;
    }
    s->late = j->late;
    rep = s->seen ? rep : 0u;
    s->new_rep = rep;
    s->new_late = late;
    s->seen = 1u;
    return late > rep ? late : rep;
}
/* A look, ms after the last one. act: 0 = only watch (the turn without it). Afterwards cap_on / cap, lift and floor say what the notes should have,
 * and s->act what the guard did in this look (FG_STEADY_ACT_*). */
static inline void fg_steady_look(struct fg_steady *s, const struct fg_jit *j, const struct fg_steady_in *in, uint32_t ms, uint32_t act,
                                  const struct fg_steady_par *p) {
    uint32_t bad, i;
    s->new_bad = s->new_late = s->new_rep = 0u;
    s->act = FG_STEADY_ACT_NONE;
    if (!s->begun) {
        s->begun = 1u;
        s->level = p->start < FG_STEADY_LEVELS ? p->start : 0u;
    }
    if (!in->can || !j->lock || !j->proved || !j->on || ms > 2000u) {      /* a menu, loading, a pause */
        fg_steady_free(s, p, ms);
        s->in = s->seen = s->back_ms = 0u;
        return;
    }
    bad = fg_steady_bad(s, j, in);
    if (j->gpu || j->mean_us >= (s->in ? p->slow_us : p->light_us)) {       /* heavy: the stretches are right */
        fg_steady_free(s, p, ms);
        s->in = s->back_ms = 0u;
        return;
    }
    if (!s->in) {
        fg_steady_free(s, p, ms);
        if ((s->back_ms += ms) < p->back_ms)
            return;
        s->in = 1u;
        s->grace_ms = p->grace_ms;
    }
    if (s->grace_ms) {              /* what comes out of a heavy place or a menu is not of this rule */
        s->grace_ms -= s->grace_ms < ms ? s->grace_ms : ms;
        bad = s->new_late = s->new_rep = 0u;
    }
    s->new_bad = bad;
    if (s->off || !act) {
        fg_steady_free(s, p, ms);
        return;
    }
    s->play_ms += ms;
    s->since_ms += s->since_ms < 0x7fffffffu ? ms : 0u;
    s->calm_ms += s->calm_ms < 0x7fffffffu ? ms : 0u;
    s->boost_ms -= s->boost_ms < ms ? s->boost_ms : ms;
    if (bad) {
        s->bads += bad;
        s->calm_ms = 0u;
        s->boost_ms = p->boost_ms;
        for (i = 0u; i < bad && i < FG_STEADY_RING; i++)
            s->at[s->n++ % FG_STEADY_RING] = s->play_ms;
        if (s->n >= p->bad && p->bad && p->bad <= FG_STEADY_RING && s->play_ms - s->at[(s->n - p->bad) % FG_STEADY_RING] < p->win_ms &&
            s->since_ms >= p->gap_ms) {
            s->since_ms = 0u;
            s->n = 0u;              /* those are paid for */
            if (!s->level) {
                s->off = 1u;
                s->act = FG_STEADY_ACT_OFF;
                fg_steady_free(s, p, ms);
                return;
            }
            s->level--;
            s->downs++;
            s->act = FG_STEADY_ACT_LOOSER;
        }
    } else if (s->calm_ms >= p->calm_ms && s->since_ms >= p->calm_ms && s->level + 1u < FG_STEADY_LEVELS && s->ups < p->ups_most) {
        s->level++;
        s->ups++;
        s->since_ms = s->calm_ms = 0u;
        s->act = FG_STEADY_ACT_TIGHTER;
    }
    s->cap = p->cap[s->level] < FG_STEADY_CAP_LOW ? FG_STEADY_CAP_LOW : p->cap[s->level] > FG_STEADY_CAP_HIGH ? FG_STEADY_CAP_HIGH : p->cap[s->level];
    s->cap_on = 1u;
    s->give_ms = 0u;
    s->lift = FG_STEADY_LIFT_US;
    s->floor = p->floor[s->level] + (s->boost_ms ? p->boost_us : 0u);
    if (s->floor > FG_STEADY_TOP_MOST)
        s->floor = FG_STEADY_TOP_MOST;
}

/* What to write, given the notes as just read. Each returns 1 when the word differs from what it should be; *v is the value. */
static inline uint32_t fg_steady_w_lift(const struct fg_steady *s, const struct fg_jit60 *t, uint32_t *v) {
    *v = s->lift ? FG_STEADY_LIFT_US : 0u;
    return t->lift_us != *v;
}
static inline uint32_t fg_steady_w_bias(const struct fg_steady *s, const struct fg_jit60 *j, int32_t *v) {
    *v = s->cap;
    if (s->give_ms && !s->cap_on) {
        *v = s->give;
        return s->give >= FG_STEADY_CAP_LOW && s->give <= FG_STEADY_CAP_HIGH && j->bias_us < s->give;
    }
    return s->cap_on && s->cap >= FG_STEADY_CAP_LOW && s->cap <= FG_STEADY_CAP_HIGH && j->bias_us > s->cap;
}
static inline uint32_t fg_steady_w_top(const struct fg_steady *s, const struct fg_jit *j, uint32_t i, uint32_t *v) {
    *v = s->floor;
    return s->floor && s->floor <= FG_STEADY_TOP_MOST && j->top[i & 1u] + FG_STEADY_TOP_SLOP < s->floor;
}

/* ---- measuring (lag_steady=2): a minute of play at 30 with it, a minute without, in turns. Heavy places and menus are no part of a turn. ---- */
#define FG_STEADY_TURN_MS 60000u
#define FG_STEADY_SKIP_MS 6000u     /* the first seconds of a turn still belong to the one before */
#define FG_STEADY_BINS    100u      /* 2 ms each, from 40 ms */
struct fg_steady_side {
    uint32_t turns, ms, n, jumps, fills, late, reps, bad, frames;      /* bad: late or repeated, as the guard counts them */
    uint64_t lag_sum;
    uint16_t hist[FG_STEADY_BINS];
};
struct fg_steady_cmp {
    uint32_t on, turn, turn_ms, have, lag, fills, done_ix;
    struct fg_steady_side side[2];  /* [1] = with it */
};
static inline uint32_t fg_steady_pairs(const struct fg_steady_cmp *c) { return c->side[0].turns < c->side[1].turns ? c->side[0].turns : c->side[1].turns; }
static inline uint32_t fg_steady_median(const struct fg_steady_side *d) {
    uint32_t i, n = 0u, all = 0u;
    for (i = 0u; i < FG_STEADY_BINS; i++)
        all += d->hist[i];
    for (i = 0u; i < FG_STEADY_BINS && all; i++)
        if ((n += d->hist[i]) * 2u >= all)
            return 41000u + i * 2000u;
    return 0u;
}
/* The guard of the measuring. Late or repeated images a minute, x100, and: is it clearly worse with the rule? Asked when a pair is complete.
 * Three pairs are 2.7 minutes on each side; at today's 1.4 a minute on both sides the difference of 2 a minute is 5.4 images, twice what chance gives
 * there (its spread is 2.7), and with every pair more it gets harder to reach by chance. */
#define FG_STEADY_PAIRS_MIN 3u
#define FG_STEADY_MORE_X100 200u
static inline uint32_t fg_steady_rate(const struct fg_steady_side *d) { return d->ms ? (uint32_t)((uint64_t)d->bad * 6000000u / d->ms) : 0u; }
static inline uint32_t fg_steady_worse(const struct fg_steady_cmp *c) {
    const uint32_t on = fg_steady_rate(&c->side[1]), off = fg_steady_rate(&c->side[0]);
    return fg_steady_pairs(c) >= FG_STEADY_PAIRS_MIN && on >= off + FG_STEADY_MORE_X100 && on * 2u > off * 3u;
}
/* After fg_steady_look, with the same notes. 1 = another turn begins now (c->on, c->turn). */
static inline uint32_t fg_steady_turn(struct fg_steady_cmp *c, const struct fg_steady *s, const struct fg_jit *j, uint32_t ms) {
    struct fg_steady_side *d = &c->side[c->on & 1u];
    if (!s->in || s->off || j->lag_us >= 400000u) {
        c->have = 0u;               /* time stands still */
        return 0u;
    }
    c->turn_ms += ms;
    if (c->turn_ms >= FG_STEADY_SKIP_MS) {
        if (c->have) {
            const uint32_t jump = j->lag_us > c->lag ? j->lag_us - c->lag : c->lag - j->lag_us, bin = j->lag_us < 40000u ? 0u : (j->lag_us - 40000u) / 2000u;
            d->ms += ms;
            d->n++;
            d->lag_sum += j->lag_us;
            d->hist[bin < FG_STEADY_BINS ? bin : FG_STEADY_BINS - 1u] += d->hist[bin < FG_STEADY_BINS ? bin : FG_STEADY_BINS - 1u] < 0xffffu;
            d->jumps += jump > 9000u;
            d->fills += j->stretched - c->fills < 60u ? j->stretched - c->fills : 0u;
            d->frames += j->done_ix - c->done_ix < 60u ? j->done_ix - c->done_ix : 0u;
            d->late += s->new_late;
            d->bad += s->new_bad;
            d->reps += s->new_rep;
        }
        c->have = 1u;
        c->lag = j->lag_us;
        c->fills = j->stretched;
        c->done_ix = j->done_ix;
    }
    if (c->turn_ms < FG_STEADY_TURN_MS)
        return 0u;
    d->turns++;
    c->on = !c->on;
    c->turn++;
    c->turn_ms = c->have = 0u;
    return 1u;
}
#endif
