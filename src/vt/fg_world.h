/* fg_world.h -- the step of the game's world, as the game itself writes it down. Read-only, from the daemon.
 *
 * RAGE keeps a block of 28 bytes in its data (fwTimer; vt_bridge.c finds it for the live FPS number) and fills it in once
 * per frame: its clock, the number of the frame and the step of this frame. fg_clock.h has to guess the step from the
 * motion in the picture (RHO), which takes a steady camera and minutes. This is the number itself. What counts is the raw
 * record of it in the trace, one per frame: tools/read_trace.py judges it on the computer. The verdict here is only a first
 * word, and a careful one.
 *
 * Which thread fills it in, and how long before or after the pad read, is NOT known. If that time changes from frame to
 * frame (ViceFX docs/fsr3.md saw the pad read on a pool of eight worker threads), the steps no longer are the ones between
 * our pad reads, and a wrong clock or the neighbouring frame may fit as well as the right one. In the simulator, with 0 to
 * 12 ms of it, every wrong name came with 0.34 ms or more between step and clock. So there is a name only well below that.
 *
 * Which frame is which: the block has the game's own number of the frame and the trace counts pad reads. The two go up
 * together, so they are a constant apart. It is taken from what most looks see. The times only check it: fg_world_frame
 * tries two frames to each side, and there is no name when a neighbour fits about as well, nor when one fits better. (The
 * next frame asks for the pad a while after this one wrote its clock, so "read before the pad, one frame on" fits a clock
 * that is written late, too: up to 5 ms late, it had 0.65 ms against 1.66 for the next answer, and was wrong.)
 *
 * What is known from outside (layout and floor: ViceTuner's own patch_data.h, ViceFX patches/make_xml.py, ps5-fgng
 * games/gta6/game.c): there is a smallest step, 1/30 s as shipped, 1/3000 s with ViceTuner, right behind another float.
 * And ViceTuner's SETUP.md, "LOD Lock": the step follows real time, but once fell to 1.2 ms for 2 s while frames came at
 * 40 per second. Such frames are counted here (slow). */
#ifndef FG_WORLD_H
#define FG_WORLD_H
#include <stdint.h>
#include <string.h>
#include "fg_clock.h"

struct fg_world_block {
    uint32_t ms, n, was_ms;                     /* the game's clock; frames, menus and pauses too; the clock one frame before */
    float    dt;                                /* s */
    uint32_t dt_ms;
    float    inv, frac;                         /* 1 / dt; what of a ms is not in ms */
};
_Static_assert(sizeof(struct fg_world_block) == 28u, "fg_world_block");

#define FG_WORLD_RING   32u     /* steps kept, power of 2 */
#define FG_WORLD_SIDE   2u      /* so many frames to each side are tried */
#define FG_WORLD_BEHIND 3u      /* a frame is compared when so many more were read: then the steps of its neighbours are there */
#define FG_WORLD_FRAMES 150u    /* frames compared before an answer */
#define FG_WORLD_CLIP   8000.0f /* us: one frame weighs no more than this */
#define FG_WORLD_FITS   250.0f  /* us off on average, at most: more, and it was not written together with the pad read */
#define FG_WORLD_WORSE  60.0f   /*   and every other answer has to be off by twice as much as the best, and this */
#define FG_WORLD_KEEP   3000u   /* frames: then the older ones weigh half */
#define FG_WORLD_BACK   256u    /* the picture of what lies around the block begins so far before it */
#define FG_WORLD_WIN    512u

struct fg_world {
    uint64_t timer_va, floor_va;                /* from vt_bridge.c, 0 = not known */
    uint32_t have, ix;                          /* have: ix, n and ms are of the newest block seen, and the pad read then */
    uint32_t n, ms;
    uint32_t old_ix;                            /* a look saw this pad read, and still the block from before */
    unsigned long look_ms;                      /* the look before this one */
    uint32_t off, odd;                          /* n - pad read; how many looks in a row said something else */
    uint32_t at[FG_WORLD_RING];                 /* by n: which one, */
    float    step[FG_WORLD_RING];               /*   and its step, us */
    float    mean, least;                       /* usual step; the game's smallest one (us) */
    float    bad[2u * FG_WORLD_SIDE + 1u][FG_CLOCK_ALL];    /* sums of |step - what the clock says|, us */
    uint32_t cnt, kind, said;                   /* frames compared; verdict: enum fg_clock_kind, FG_CLOCK_VBLANKS too, 0 not known; what the log said */
    uint32_t best;                              /* what fits best, whether that is enough for a name or not, */
    int32_t  side;                              /*   and with which pad read: 1 is the one after that the looks saw with the step */
    float    err, next;                         /* us off on average: the best one, and the best of another kind or of another frame */
    uint32_t seen, lost, torn, slow, burst;     /* steps; missed; blocks that were being written; frames whose step is far below real time */
    unsigned long burst_ms;
};

static inline float fg_world_abs(float x) { return x < 0.0f ? -x : x; }

/* All seven belong to the same frame. The game may be writing them while they are read. */
static inline int fg_world_ok(const struct fg_world_block *b) {
    uint32_t d = b->ms - b->was_ms;
    float one = b->dt * b->inv;
    return b->n && b->dt >= 0.0002f && b->dt <= 1.0f && one > 0.999f && one < 1.001f && b->frac >= 0.0f && b->frac < 1.001f &&
           b->dt_ms <= 1000u && fg_world_abs(b->dt * 1000.0f - (float)b->dt_ms) <= 1.01f && d + 1u >= b->dt_ms && d <= b->dt_ms + 2u;
}

/* A new block, seen while pad read ix was the newest. */
static inline void fg_world_add(struct fg_world *w, const struct fg_world_block *b, uint32_t ix) {
    uint32_t by = b->n - w->n, i = b->n % FG_WORLD_RING;
    float us = b->dt * 1e6f;
    if (!w->have) {
        w->off = b->n - ix;
        w->odd = 0u;
    } else if (b->n - ix == w->off) {           /* one more or less now and then only says when the look came */
        w->odd = 0u;
    } else if (++w->odd > 8u) {                 /* a menu: frames without a pad read, or the other way round. A new start */
        w->off = b->n - ix;
        w->odd = w->cnt = 0u;
        memset(w->bad, 0, sizeof(w->bad));
    }
    if (w->have && by - 2u < 1000u)
        w->lost += by - 1u;
    w->have = 1u;
    w->ix = ix;
    w->n = b->n;
    w->ms = b->ms;
    w->at[i] = b->n;
    w->step[i] = us;
    w->mean += ((us < 100000.0f ? us : 100000.0f) - w->mean) * (w->seen < 32u ? 1.0f / (float)(w->seen + 1u) : 1.0f / 64.0f);
    w->seen++;
}

/* fg_clock_pad has had frame ix: compares the one FG_WORLD_BEHIND before it with every clock. */
static inline void fg_world_frame(struct fg_world *w, const struct fg_clock *c, uint32_t ix) {
    float s[FG_CLOCK_ALL], got[2u * FG_WORLD_SIDE + 1u];
    uint32_t k, z;
    if (!w->have)
        return;
    ix -= FG_WORLD_BEHIND;
    for (z = 0u; z <= 2u * FG_WORLD_SIDE; z++) {
        uint32_t n = ix + w->off + z - FG_WORLD_SIDE;
        if (w->at[n % FG_WORLD_RING] != n)
            return;
        got[z] = w->step[n % FG_WORLD_RING];
    }
    for (k = 1u; k < FG_CLOCK_ALL; k++) {
        s[k] = k == FG_CLOCK_EQUAL ? w->mean : fg_clock_step(c, k, ix);
        if (s[k] == 0.0f)
            return;
        if (k >= FG_CLOCK_VBLANKS)
            s[k] *= (float)FG_CLOCK_VBLANK;
        if (s[k] < w->least)
            s[k] = w->least;
    }
    if (got[FG_WORLD_SIDE] < 0.6f * s[FG_CLOCK_AFTER] && got[FG_WORLD_SIDE] < 0.6f * s[FG_CLOCK_BEFORE]) {
        w->slow++;                              /* held back: it says nothing about which clock it is */
        if (w->slow * 3u < w->seen)
            return;
    }
    if (w->cnt >= FG_WORLD_KEEP) {
        for (z = 0u; z <= 2u * FG_WORLD_SIDE; z++)
            for (k = 1u; k < FG_CLOCK_ALL; k++)
                w->bad[z][k] *= 0.5f;
        w->cnt /= 2u;
    }
    w->cnt++;
    for (z = 0u; z <= 2u * FG_WORLD_SIDE; z++)
        for (k = 1u; k < FG_CLOCK_ALL; k++) {
            float e = fg_world_abs(got[z] - s[k]);
            w->bad[z][k] += e < FG_WORLD_CLIP ? e : FG_WORLD_CLIP;
        }
}

/* The verdict: one clock, with the frames as the looks saw them, and nothing else that comes near; or "not known". "One
 * frame late" is left out: it is "as it is" with the other constant. A name goes away again when it no longer fits. */
static inline uint32_t fg_world_judge(struct fg_world *w) {
    uint32_t k, z, bk = 1u, bz = 0u;
    float n = (float)w->cnt;
    if (w->cnt < FG_WORLD_FRAMES)               /* also after a menu, where the count starts again */
        return w->kind;
    for (z = 0u; z <= 2u * FG_WORLD_SIDE; z++)
        for (k = 1u; k < FG_CLOCK_ALL; k++)
            if (k != FG_CLOCK_LATE && w->bad[z][k] < w->bad[bz][bk]) {
                bk = k;
                bz = z;
            }
    w->err = w->bad[bz][bk] / n;
    w->next = FG_WORLD_CLIP;
    for (z = 0u; z <= 2u * FG_WORLD_SIDE; z++)
        for (k = 1u; k < FG_CLOCK_ALL; k++)
            if (k != FG_CLOCK_LATE && (fg_clock_family(k) != fg_clock_family(bk) || (z != bz && k != FG_CLOCK_EQUAL)) && w->bad[z][k] / n < w->next)
                w->next = w->bad[z][k] / n;
    w->best = bk;
    w->side = bk == FG_CLOCK_EQUAL ? 0 : (int32_t)FG_WORLD_SIDE - (int32_t)bz;
    if (w->side == 0 && w->err <= FG_WORLD_FITS && w->next >= 2.0f * w->err + FG_WORLD_WORSE)
        return w->kind = bk;
    /* close to the limit it stays, else the log would say both in turn */
    if (w->side || fg_clock_family(bk) != fg_clock_family(w->kind) || w->err > 1.2f * FG_WORLD_FITS || w->next < 1.5f * w->err + 0.5f * FG_WORLD_WORSE)
        w->kind = 0u;
    return w->kind;
}
static inline const char *fg_world_name(uint32_t kind) {
    return kind == FG_CLOCK_VBLANKS ? "real time in whole refreshes, read after the pad" :
           kind == FG_CLOCK_VBLANKS_BEFORE ? "real time in whole refreshes, read before the pad" :
           fg_clock_name[kind < FG_CLOCKS ? kind : 0u];
}
/* For the page, which knows the names of fg_clock.h only: no clock of its list is the whole refreshes. */
static inline uint32_t fg_world_id(uint32_t kind) { return kind < FG_CLOCKS ? kind : FG_CLOCK_NONE; }
/* How many times further off the next answer is than this one; 2 are needed for a name. */
static inline float fg_world_sure(const struct fg_world *w) {
    float x = w->next / (w->err > 10.0f ? w->err : 10.0f);
    return x < 99.0f ? x : 99.0f;
}
#endif
