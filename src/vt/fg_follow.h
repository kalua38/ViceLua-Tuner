/* fg_follow.h -- keeps fg_follow= from setting the pace of the game itself.
 *
 * With fg_follow= the limit between two pad reads goes by the time the game takes for a frame (fg_jit_wait_us). When the
 * game gives the GPU its first commands late, a longer wait makes that time longer, which makes the wait longer: it climbs
 * to its end, and a game that could give 29.5 real frames per second gives 26.4. A game that really needs that long looks
 * the same from outside, so the daemon tries: while the game is slow, it leaves the longer wait out for a moment now and
 * then. The road changes from one moment to the next too, so what was gained adds up over the tries; when it is enough,
 * the longer wait was the cause and stays out for a while. No access to the game and none to the disk: all of it runs in
 * the tests. */
#ifndef FG_FOLLOW_H
#define FG_FOLLOW_H
#include <stdint.h>
#include "fg_sched.h"

#define FG_FOLLOW_SLOW_US   34400u  /* a game this fast has nothing to lose: 33.9 is the best it can do without */
#define FG_FOLLOW_GAIN_US     900   /* a try has to gain more than this to count at all, */
#define FG_FOLLOW_MOST_US    1200   /*   counts for this much at most (the traffic may thin out just then), */
#define FG_FOLLOW_SURE_US    2000   /*   and together they need this. One that did not gain takes from it */
#define FG_FOLLOW_ON_MS      8000u  /* with the wait before a try, twice as long after each one that gained nothing, */
#define FG_FOLLOW_ON_MAX_MS 40000u  /*   up to this */
#define FG_FOLLOW_TRY_MS     4000u
#define FG_FOLLOW_OUT_MS    60000u  /* the wait stays out, twice as long when the next try says the same */
#define FG_FOLLOW_SETTLE_ON  2400u  /* the first moment of each says nothing: the wait climbs, */
#define FG_FOLLOW_SETTLE_TRY 1200u  /*   or one more frame gets in line */

enum { FG_FOLLOW_ON = 0, FG_FOLLOW_TRY, FG_FOLLOW_OUT };
struct fg_follow {
    uint32_t state, ms;             /* and the time in it */
    uint32_t have, ix[2], us[2], at_ms; /* finished frames the pace is counted from: at_ms = since when from the newer one */
    uint32_t every_ms, out_ms;      /* with the wait until the next try; out the last time. 0 = not yet */
    int32_t  sum_us;                /* what the tries gained */
    uint32_t with_us, without_us;   /* time per real frame around and in the last try, for the log */
    uint32_t tries, outs;
};

static inline uint32_t fg_follow_to(struct fg_follow *f, uint32_t state) {
    uint32_t changed = (f->state == FG_FOLLOW_ON) != (state == FG_FOLLOW_ON);
    f->state = state;
    f->ms = f->have = 0u;
    return changed;
}

/* Every half second, ms after the last time, while fg_follow= can act. 1 = the longer wait has to go out or come back:
 * tell the game. */
static inline uint32_t fg_follow_tick(struct fg_follow *f, const struct fg_jit *j, uint32_t ms) {
    uint32_t ix = j->done_ix, us = j->done_us[ix % FG_JIT_RING], n, pace;
    int32_t gain;
    f->ms += ms;
    if (f->state == FG_FOLLOW_OUT) {
        if (f->ms < f->out_ms)
            return 0u;
        f->every_ms = 0u;
        f->sum_us = FG_FOLLOW_SURE_US - 1;      /* one more that counts is enough */
        return fg_follow_to(f, FG_FOLLOW_ON);
    }
    /* Menus, loading, a pause, or the GPU sets the pace and the limit is another one: start this part again. */
    if (!j->lock || !j->proved || j->rest || j->gpu || ms > 2000u ||
        (f->have && (us - f->us[1]) / 60000u >= ix - f->ix[1] + 2u))
        return fg_follow_to(f, FG_FOLLOW_ON);
    if (f->ms < (f->state == FG_FOLLOW_ON ? FG_FOLLOW_SETTLE_ON : FG_FOLLOW_SETTLE_TRY))
        return 0u;
    if (!f->have || f->ms - f->at_ms >= FG_FOLLOW_ON_MS) {      /* the pace of the last 8 to 16 s */
        f->ix[0] = f->have ? f->ix[1] : ix;
        f->us[0] = f->have ? f->us[1] : us;
        f->ix[1] = ix;
        f->us[1] = us;
        f->at_ms = f->ms;
        if (!f->have) {
            f->have = 1u;
            return 0u;
        }
    }
    if (f->ms < (f->state == FG_FOLLOW_TRY ? FG_FOLLOW_TRY_MS : f->every_ms ? f->every_ms : FG_FOLLOW_ON_MS))
        return 0u;
    n = ix - f->ix[0];
    if (!n)
        return fg_follow_to(f, FG_FOLLOW_ON);
    pace = (us - f->us[0]) / n;
    if (f->state == FG_FOLLOW_ON) {
        if (pace < FG_FOLLOW_SLOW_US) {         /* a wait that sets the pace would not let it get here */
            f->sum_us = 0;
            return 0u;
        }
        f->with_us = pace;
        return fg_follow_to(f, FG_FOLLOW_TRY);
    }
    f->without_us = pace;
    f->tries++;
    gain = (int32_t)(f->with_us - pace) - FG_FOLLOW_GAIN_US;
    f->sum_us += gain < FG_FOLLOW_MOST_US ? gain : FG_FOLLOW_MOST_US;
    if (f->sum_us >= FG_FOLLOW_SURE_US) {
        f->outs++;
        f->out_ms = f->out_ms ? 2u * FG_FOLLOW_OUT_MS : FG_FOLLOW_OUT_MS;
        return fg_follow_to(f, FG_FOLLOW_OUT);
    }
    if (f->sum_us > 0) {
        f->every_ms = 0u;                       /* find out soon */
    } else {
        f->sum_us = 0;
        f->out_ms = 0u;
        f->every_ms = f->every_ms ? 2u * f->every_ms : 2u * FG_FOLLOW_ON_MS;
        if (f->every_ms > FG_FOLLOW_ON_MAX_MS)
            f->every_ms = FG_FOLLOW_ON_MAX_MS;
    }
    return fg_follow_to(f, FG_FOLLOW_ON);
}
#endif
