/* fg_clock.h -- by which clock does the game move? Every generated image stands half way between two frames, which is only
 * the right place if the world moves by equal steps. It may as well take the time as it is, or smooth it over a few frames.
 * This finds out while the user plays, from outside the game and read-only, and changes nothing.
 *
 * The small pass before every interpolation (fg_inter_pre.s) measures how much longer the motion of the frame before was
 * than that of this one, RHO. With a steady camera that is the ratio of the two steps of the game's clock, and the times
 * of the pad reads say what that ratio should be with each clock. One pair says little, because the camera speeds up and
 * slows down too. Many pairs do, as that is the same for all clocks. Pairs whose clocks all say the same are left out.
 *
 * Being the best of the list is not enough for a name, as the game may move by something that is not in it. So:
 *  - the best one may fit no worse than RHO's own noise lets it. The pairs that all clocks call even show that noise.
 *  - two clocks without a name take part, the time in whole vblanks. When one of them is about as good, there is no name.
 *  - "equal steps" is also what comes out when RHO has nothing to do with the game. A ratio of the motion of two frames in a
 *    row leaves a mark: what is wrong with one frame is in two pairs. Without a trace of that, it is not said.
 *
 * The times come from fg_trace.h, frame by frame. Plain arithmetic, no maths library; all of it runs in the tests. */
#ifndef FG_CLOCK_H
#define FG_CLOCK_H
#include <stdint.h>
#include <string.h>

enum fg_clock_kind {
    FG_CLOCK_UNKNOWN = 0,
    FG_CLOCK_AFTER,         /* the time as it is, read after the pad (our wait is in it one frame later) */
    FG_CLOCK_BEFORE,        /* the time as it is, read before the pad, so before our wait */
    FG_CLOCK_SMOOTH3, FG_CLOCK_SMOOTH3_BEFORE,
    FG_CLOCK_SMOOTH5, FG_CLOCK_SMOOTH5_BEFORE,
    FG_CLOCK_EQUAL,         /* the same step every frame */
    FG_CLOCK_LATE,          /* the time of the frame before: right, but one frame late */
    FG_CLOCKS,
    FG_CLOCK_NONE = FG_CLOCKS,      /* enough pairs, but no clock explains them, or RHO is too noisy to tell */
    /* only to compare with, never a verdict: the first two in whole vblanks */
    FG_CLOCK_VBLANKS = FG_CLOCKS, FG_CLOCK_VBLANKS_BEFORE,
    FG_CLOCK_ALL
};
static const char *const fg_clock_name[FG_CLOCKS + 1] = {
    "not known yet", "real time, read after the pad", "real time, read before the pad", "real time smoothed over 3 frames",
    "real time smoothed over 3 frames, read before the pad", "real time smoothed over 5 frames",
    "real time smoothed over 5 frames, read before the pad", "equal steps", "real time, one frame late",
    "none of those tried, or there is too much noise"
};

#define FG_CLOCK_RING     32u       /* frames kept, power of 2 */
#define FG_CLOCK_PAIRS    60u       /* pairs that tell clocks apart, at least */
#define FG_CLOCK_SURE     5.0f      /* standard errors between the best clock and any of another family */
#define FG_CLOCK_WORSE    0.005f    /*   and it has to fit worse by this much on average, in ln RHO */
#define FG_CLOCK_APART    0.08f     /* a pair counts when the clocks differ by this much about it */
#define FG_CLOCK_CLIP     0.30f     /* a pair that fits none (a turn that stops, a cut) weighs no more than this */
#define FG_CLOCK_EVEN     0.02f     /* a pair whose clocks all say "even" within this shows how noisy RHO is: */
#define FG_CLOCK_EVENS    20u       /*   so many of them, at least, */
#define FG_CLOCK_NOISE    1.25f     /*   and the best clock may be wrong by this much more than they are */
#define FG_CLOCK_VBLANK   16683u    /* us */
#define FG_CLOCK_KEEP     1500u     /* pairs: then the older ones weigh half, so a change of mind is possible */

struct fg_clock {
    uint32_t n, seen, still, unsure, blind;     /* pairs used; seen; without motion or pace; whose clocks all said the same;
                                                 * next to a frame whose times were missed */
    float bad[FG_CLOCK_ALL];                      /* sum of |ln RHO - what the clock says| */
    float d[FG_CLOCK_ALL][FG_CLOCK_ALL], dd[FG_CLOCK_ALL][FG_CLOCK_ALL];   /* sums of the differences between two of them, and squares */
    uint32_t pad[FG_CLOCK_RING][2];             /* pad reads, us: when it was let through, when it was asked for */
    uint32_t both;                              /* bit per place in pad: the second one is known too */
    uint32_t ix, have;                          /* the newest frame in pad, and how many without a gap up to it */
    float calm; uint32_t calms;                 /* pairs that every clock calls even: sum of |ln RHO|, which is all noise */
    float link, link2, y, ys; uint32_t links, y_ix, yn; /* ln RHO of two pairs in a row, multiplied: sum and squares; the last
                                                 * one and its frame; and the sum of all, for the mean */
    uint32_t kind, said;                        /* verdict, and what the log said last */
    float sure;                                 /* standard errors to the best clock of another family */
};

/* ln x for 0.25 < x < 4, to 1e-3; no libm in here */
static inline float fg_clock_ln(float x) {
    float z = (x - 1.0f) / (x + 1.0f), q = z * z;
    return 2.0f * z * (1.0f + q * (1.0f / 3.0f + q * (0.2f + q * (1.0f / 7.0f + q * (1.0f / 9.0f + q / 11.0f)))));
}
static inline float fg_clock_abs(float x) { return x < 0.0f ? -x : x; }
/* Which ones may be mixed up without harm: the same clock seen from the two sides of our wait, or smoothed a little more. */
static inline uint32_t fg_clock_family(uint32_t k) {
    return !k ? 0u : k <= FG_CLOCK_BEFORE ? 1u : k <= FG_CLOCK_SMOOTH5_BEFORE ? 2u : k <= FG_CLOCK_VBLANKS ? k : FG_CLOCK_VBLANKS;
}

/* The next frame: when its pad read was let through, and how long it had waited (known = 0: that was missed). Any index
 * but the one after the last starts over: nothing is counted across a gap. */
static inline void fg_clock_pad(struct fg_clock *c, uint32_t ix, uint32_t rel, uint32_t wait, uint32_t known) {
    uint32_t i = ix % FG_CLOCK_RING;
    c->have = c->have && ix == c->ix + 1u ? c->have + 1u : 1u;
    c->ix = ix;
    c->pad[i][0] = rel;
    c->pad[i][1] = rel - wait;
    c->both = (c->both & ~(1u << i)) | (known ? 1u << i : 0u);
}

/* Step of the clock k in frame ix, us; 0 = not known. */
static inline float fg_clock_step(const struct fg_clock *c, uint32_t k, uint32_t ix) {
    uint32_t before = k == FG_CLOCK_BEFORE || k == FG_CLOCK_SMOOTH3_BEFORE || k == FG_CLOCK_SMOOTH5_BEFORE ||
                      k == FG_CLOCK_VBLANKS_BEFORE;
    uint32_t over = k == FG_CLOCK_SMOOTH3 || k == FG_CLOCK_SMOOTH3_BEFORE ? 3u :
                    k == FG_CLOCK_SMOOTH5 || k == FG_CLOCK_SMOOTH5_BEFORE ? 5u : 1u, us, a, b;
    if (k == FG_CLOCK_EQUAL)
        return 1.0f;
    ix -= k == FG_CLOCK_LATE;
    a = ix % FG_CLOCK_RING;
    b = (ix - over) % FG_CLOCK_RING;
    if (c->ix - (ix - over) >= (c->have < FG_CLOCK_RING ? c->have : FG_CLOCK_RING) || (before && !(c->both >> a & c->both >> b & 1u)))
        return 0.0f;
    us = c->pad[a][before] - c->pad[b][before];
    if (us / over - 8000u > 112000u)
        return 0.0f;
    if (k >= FG_CLOCK_VBLANKS)
        us = us < FG_CLOCK_VBLANK ? 1u : (us + FG_CLOCK_VBLANK / 2u) / FG_CLOCK_VBLANK;     /* only the ratio of two is used */
    return (float)us / (float)over;
}

/* RHO of frame ix, which has to be in the ring. Returns 1 when the pair was used. */
static inline int fg_clock_pair(struct fg_clock *c, uint32_t ix, float rho) {
    float e[FG_CLOCK_ALL], lo = 9.0f, hi = -9.0f, y, z;
    uint32_t k, m;
    c->seen++;
    rho = fg_clock_abs(rho);                    /* the sign says something else */
    if (!(rho > 0.5f && rho < 2.0f) || rho == 1.0f) {   /* 0 no common pace, 4 a cut, 1 nothing moves */
        c->still++;
        return 0;
    }
    y = fg_clock_ln(rho);
    z = y > FG_CLOCK_CLIP ? FG_CLOCK_CLIP : y < -FG_CLOCK_CLIP ? -FG_CLOCK_CLIP : y;
    if (c->yn >= FG_CLOCK_KEEP) {
        c->link *= 0.5f; c->link2 *= 0.5f; c->ys *= 0.5f;
        c->links /= 2u; c->yn /= 2u;
    }
    if (c->yn && ix == c->y_ix + 1u) {
        c->link += z * c->y;
        c->link2 += z * c->y * z * c->y;
        c->links++;
    }
    c->y = z;
    c->ys += z;
    c->y_ix = ix;
    c->yn++;
    for (k = 1u; k < FG_CLOCK_ALL; k++) {
        float a = fg_clock_step(c, k, ix - 1u), b = fg_clock_step(c, k, ix), x;
        if (a == 0.0f || b == 0.0f || (k < FG_CLOCKS && (a / b < 0.3f || a / b > 3.3f))) {
            c->blind++;
            return 0;
        }
        x = fg_clock_ln(a / b);
        if (k < FG_CLOCKS) {
            lo = x < lo ? x : lo;
            hi = x > hi ? x : hi;
        }
        e[k] = fg_clock_abs(y - x);
        e[k] = e[k] > FG_CLOCK_CLIP ? FG_CLOCK_CLIP : e[k];
    }
    if (hi - lo < FG_CLOCK_APART) {
        if (hi < FG_CLOCK_EVEN && lo > -FG_CLOCK_EVEN) {
            if (c->calms >= FG_CLOCK_KEEP) {
                c->calm *= 0.5f;
                c->calms /= 2u;
            }
            c->calm += fg_clock_abs(z);
            c->calms++;
        }
        c->unsure++;
        return 0;
    }
    if (c->n >= FG_CLOCK_KEEP) {
        for (k = 1u; k < FG_CLOCK_ALL; k++) {
            c->bad[k] *= 0.5f;
            for (m = 1u; m < FG_CLOCK_ALL; m++) {
                c->d[k][m] *= 0.5f;
                c->dd[k][m] *= 0.5f;
            }
        }
        c->n /= 2u;
    }
    c->n++;
    for (k = 1u; k < FG_CLOCK_ALL; k++) {
        c->bad[k] += e[k];
        for (m = 1u; m < FG_CLOCK_ALL; m++) {
            c->d[k][m] += e[k] - e[m];
            c->dd[k][m] += (e[k] - e[m]) * (e[k] - e[m]);
        }
    }
    return 1;
}

/* Standard errors by which clock k fits worse than the best one b, squared: sum^2 / (n var). No square root needed. */
static inline float fg_clock_apart2(const struct fg_clock *c, uint32_t k, uint32_t b) {
    float n = (float)c->n, s = c->d[k][b], v = c->dd[k][b] - s * s / n;
    /* and by something worth the name: where frames come evenly, all clocks are the same but for a hair */
    return s < FG_CLOCK_WORSE * n ? 0.0f : s * s / (v + 1e-4f);
}

/* Do pairs in a row hang together (either way: a frame that was measured wrong turns the next one round, a camera that
 * speeds up goes on doing so)? Noise that has nothing to do with the game does not. */
static inline int fg_clock_linked(const struct fg_clock *c) {
    float n = (float)c->links, m = c->yn ? c->ys / (float)c->yn : 0.0f, s = c->link - n * m * m;
    return c->links >= FG_CLOCK_EVENS && s * s >= FG_CLOCK_SURE * FG_CLOCK_SURE * (c->link2 + 1e-12f);
}

/* The verdict. Stays "not known yet" until every clock of another family fits clearly worse. */
static inline uint32_t fg_clock_judge(struct fg_clock *c) {
    uint32_t k, b = 1u;
    float least = 1e4f;
    if (c->n < FG_CLOCK_PAIRS)
        return c->kind;
    for (k = 2u; k < FG_CLOCK_ALL; k++)
        if (c->bad[k] < c->bad[b])
            b = k;
    for (k = 1u; k < FG_CLOCK_ALL; k++) {
        float z = fg_clock_apart2(c, k, b);
        if (fg_clock_family(k) != fg_clock_family(b) && z < least)
            least = z;
    }
    for (c->sure = 0.0f; (c->sure + 0.1f) * (c->sure + 0.1f) <= least && c->sure < 99.0f; )
        c->sure += 0.1f;
    /* It has to explain something: one without any meaning comes close to the clip. */
    if (c->bad[b] > 0.5f * FG_CLOCK_CLIP * (float)c->n)
        return c->kind = FG_CLOCK_NONE;
    if (c->calms < FG_CLOCK_EVENS)              /* how noisy RHO is has not been seen yet */
        return c->kind;
    /* And no worse than RHO's own noise lets it: else the game moves by something that is not in the list. */
    if (c->bad[b] / (float)c->n > FG_CLOCK_NOISE * c->calm / (float)c->calms + 0.005f)
        return c->kind = FG_CLOCK_NONE;
    if (b == FG_CLOCK_EQUAL && !fg_clock_linked(c))
        return c->kind = FG_CLOCK_UNKNOWN;
    /* Once known it stays, until another one is just as clear. Inside a family the best one may change. */
    if (c->sure >= FG_CLOCK_SURE || fg_clock_family(b) == fg_clock_family(c->kind))
        return c->kind = b < FG_CLOCKS ? b : FG_CLOCK_NONE;
    return c->kind == FG_CLOCK_NONE ? (c->kind = FG_CLOCK_UNKNOWN) : c->kind;
}
#endif
