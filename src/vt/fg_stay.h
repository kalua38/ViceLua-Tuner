/* fg_stay.h -- lag_stay= (version 1.2, off unless asked for): the delay control does not step aside while the GPU sets the pace. Daemon only.
 *
 * Under about 25 frames a second the runtime goes by the GPU (fg_jit.gpu). There fg_jit_watch adds up the time the GPU waited for commands, and over
 * 100 ms of it (some 15 frames in this game) it steps aside for 768 frames (fg_jit.rest): no wait before the pad read, the line in front of the GPU
 * fills, 148 ms of lag in the recording of 29-12 instead of 133. While fg_jit.retry is not 0 the watch only counts it down and adds nothing up, so
 * no rest begins. This keeps it between FG_STAY_LOW and FG_STAY_KEEP, both far inside what the runtime itself writes there (4800 and down).
 * fg_jit.rest is never written: a rest that runs ends by itself. Letting go is not writing: the word runs out in FG_STAY_KEEP frames at most.
 *
 * It may cost frames: that is what the runtime steps aside for, and the few frames of the recordings in this branch without a rest took longer
 * (42.9 and 41.3 ms) than those around them (39.4 and 38.5). So it proves itself before it stays: it holds for FG_STAY_TRY frames, lets one rest
 * happen, and compares the time of a frame, late frames and images that stood twice, with and without. Worse once: let go until the next game.
 * Not worse FG_STAY_GOOD times: it holds from then on, and goes on comparing with the last rest it saw. */
#ifndef FG_STAY_H
#define FG_STAY_H
#include <stdint.h>
#include <string.h>
#include "fg_sched.h"

#define FG_STAY_KEEP   300u     /* frames; about 12 s */
#define FG_STAY_LOW    150u     /* written again under this: one write in 150 frames */
#define FG_STAY_TRY    256u     /* frames held before a rest is let happen */
#define FG_STAY_MIN    96u      /* frames on each side before they are compared */
#define FG_STAY_GOOD   2u
#define FG_STAY_BAD    3u       /* writes that did not stay */
_Static_assert(FG_STAY_KEEP > FG_STAY_LOW && FG_STAY_KEEP <= FG_JIT_RETRY && FG_STAY_LOW > 64u, "fg_stay: only values the runtime has there itself");

struct fg_stay_in { uint32_t can, shown, shown_us; };       /* the key is on and the runtime for 60 Hz is at work; flips seen, and when the last */
struct fg_stay_side { uint32_t frames, late, reps; uint64_t us; };
struct fg_stay {
    uint32_t seen, ix, late, flips, flips_us;
    uint32_t holds, gone, why, good, tried;                 /* holds: it is at work now; why: 1 slower, 2 late or repeated, 3 the write does not stay, 4 refused */
    uint32_t writes, bad, sent_ix, held, rests, first, say; /* held: frames; rests: seen since the key; say: 1 it holds for the first time, 2 it let go */
    uint32_t with_us, without_us, judged, told;                   /* the last comparison */
    struct fg_stay_side with, without;
};
static inline void fg_stay_off(struct fg_stay *s, uint32_t why) {
    s->gone = 1u;
    s->why = why;
    s->holds = 0u;
    s->say |= 2u;
}
/* A look. The answer is what fg_jit.retry should be written to, 0 = nothing. */
static inline uint32_t fg_stay_look(struct fg_stay *s, const struct fg_jit *j, const struct fg_stay_in *in) {
    struct fg_stay_side *side;
    uint32_t frames, late, reps = 0u, n, us;
    if (!in->can || !j->lock || !j->on || !j->proved || j->fails || !j->gpu) {  /* a menu, loading, or the display sets the pace: not its business */
        s->seen = s->holds = 0u;
        return 0u;
    }
    frames = s->seen ? j->ix - s->ix : 0u;
    late = s->seen ? j->late - s->late : 0u;
    n = in->shown - s->flips;
    us = in->shown_us - s->flips_us;
    if (s->seen && n && n < 200u && us < 3000000u && (us + FG_JIT_VBLANK_US / 2u) / FG_JIT_VBLANK_US > n)
        reps = (us + FG_JIT_VBLANK_US / 2u) / FG_JIT_VBLANK_US - n;
    s->seen = 1u;
    s->ix = j->ix;
    s->late = j->late;
    s->flips = in->shown;
    s->flips_us = in->shown_us;
    if (frames > 64u || late > 64u)                         /* a pause */
        frames = late = reps = 0u;
    s->rests += j->rest && !s->first;
    s->first = j->rest != 0u;
    side = j->rest ? &s->without : j->retry ? &s->with : NULL;
    if (side && j->mean_us > 20000u && j->mean_us < 100000u) {
        side->frames += frames;
        side->late += late;
        side->reps += reps;
        side->us += (uint64_t)j->mean_us * frames;
    }
    s->holds = !s->gone && s->writes && !j->rest && j->retry != 0u;
    if (s->holds) {
        s->held += frames;
        s->tried += frames;
        if (!s->told) {
            s->told = 1u;
            s->say |= 1u;
        }
    }
    if (s->gone)
        return 0u;
    if (s->with.frames >= FG_STAY_MIN && s->without.frames >= FG_STAY_MIN && (!j->rest || s->good >= FG_STAY_GOOD)) {
        const struct fg_stay_side *a = &s->with, *b = &s->without;
        s->with_us = (uint32_t)(a->us / a->frames);
        s->without_us = (uint32_t)(b->us / b->frames);
        s->judged++;
        if (s->with_us > s->without_us + s->without_us / 64u) {         /* 1.5 % slower, 0.6 ms at 25 frames a second */
            fg_stay_off(s, 1u);
            return 0u;
        }
        if ((uint64_t)(a->late + a->reps) * b->frames * 100u > (uint64_t)(b->late + b->reps) * a->frames * 125u + (uint64_t)2u * a->frames * b->frames) {
            fg_stay_off(s, 2u);                             /* a quarter more of them, and 2 in 100 frames */
            return 0u;
        }
        s->good++;
        memset(&s->with, 0, sizeof(s->with));
        if (s->good < FG_STAY_GOOD)
            memset(&s->without, 0, sizeof(s->without));
        s->tried = 0u;
    }
    if (s->good < FG_STAY_GOOD && (s->tried >= FG_STAY_TRY || (j->rest && s->without.frames < FG_STAY_MIN)))
        return 0u;                                          /* the rest it is compared with */
    if (j->retry >= FG_STAY_LOW)
        return 0u;
    if (s->writes && j->ix - s->sent_ix < FG_STAY_LOW - 32u) {          /* the last one should still be there */
        if (++s->bad >= FG_STAY_BAD) {
            fg_stay_off(s, 3u);
            return 0u;
        }
    } else
        s->bad = 0u;
    return FG_STAY_KEEP;
}
/* The write was made (ok) or refused. */
static inline void fg_stay_wrote(struct fg_stay *s, const struct fg_jit *j, int ok) {
    if (!ok) {
        fg_stay_off(s, 4u);
        return;
    }
    s->writes++;
    s->sent_ix = j->ix;
}
#endif
