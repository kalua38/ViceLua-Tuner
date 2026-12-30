/* vt_gain.h -- what a graphics setting gives: the seconds before it went into the game against those after it. GPL-3.0.
 *
 * Only with the camera at rest in both, the same road (the commands of a frame take as long), and nothing else changed. What is wanted is the work of
 * the GPU, and there are two ways to see it, each in its own place:
 *   the line: this frame's commands came while the GPU was still at the last one. Then it did not rest, and the time from one end to the next IS its work.
 *   no line:  it had to wait for the commands. Then its work is what it still has to do after the last of them ("tail", without our own pass), and
 *             a constant. With the GPU done as soon as the commands are (FREE), a lighter setting wins nothing there.
 * Until v28 the tail was used in both. In a line the tail is mostly waiting: fg_keep.h makes it 10 ms shorter by holding the pad, and a line that goes
 * away because of the setting does the same. In a replay 4 ms less work were called 13 and 14 ms.
 * With a line in one half and none in the other the truth lies between the two differences: the time per frame says "at least", as the screen hides the rest.
 *
 * Why so strict: on 28 December the GPU ended 0.5 ms behind the commands with the lowest shadows and 5.5 ms with the original ones, and that looked
 * like their price. But he had turned the camera in between. In the ten seconds in which he stood still while they changed it was 0.5 ms before and
 * after. test_gain.c has both.
 *
 * Pure arithmetic on what the bridge reads anyway, twice a second. No access to the game and none to the disk. */
#ifndef VT_GAIN_H
#define VT_GAIN_H
#include <stdint.h>
#include <string.h>
#include "fg_sched.h"

#define GN_KEEP       12u           /* seconds that are kept */
#define GN_BEFORE     3u            /* seconds at rest before the change, at least, */
#define GN_AFTER      3u            /*   and after it */
#define GN_MOST       10u           /* and by then the error has to be small enough */
#define GN_SETTLE_MS  1000u         /* frames that were under way, and what the game makes again */
#define GN_RESUME_MS  1000u         /* the first frames after a menu are unlike any other: 18 ms on 28 December */
#define GN_BREAK_MS   180000u       /* a menu; longer than that the light is another one */
#define GN_WAIT_MS    25000u
#define GN_BRAKE_US   2000          /* the GPU is this far behind the commands: it is the brake */
#define GN_LINE_US    20000         /* the last commands of a frame came so soon after the end of the one before, or sooner: a line. fg_keep.h leaves 14 to 18 ms */
#define GN_CLEAR_US   25000         /* and so late: none. In the recording of 28 December the GPU began to rest at some 27 ms */
#define GN_FLOOR_US   600           /* a tail this short cannot get shorter (0.2 to 0.5 ms with the GPU at rest): the rest of a gain is not seen */
#define GN_SUB_US     1500          /* the commands take longer or shorter by more than this: another road */
#define GN_ERR_US     1000          /* two standard errors of the difference: more is no answer */
#define GN_STEP_US    1000          /* less than this is "menos de 1 ms" */
#define GN_STICK      24            /* of 128: below this the camera of the game does not turn (vectors 0.0 at 20) */
#define GN_VEC        3u            /* samples in a row in which the picture moved: one car that goes by is not the camera */

enum gn_r { GN_NONE = 0, GN_LESS, GN_MORE, GN_SAME, GN_FREE, GN_STILL, GN_ROAD, GN_NOISY, GN_OTHER, GN_BUSY };
static const char *const GN_NAME[] = { "nothing", "sooner", "later", "less than 1 ms", "the GPU was not the brake", "not at rest", "another road", "too uneven", "something else changed", "measuring" };

/* us, of one second. sub: without the wait for the GPU; per: from one end to the next; gap: from the end of the last frame to these commands; tail_w: how sure its own middle is */
struct gn_sec { int32_t tail, sub, lag, per, gap, tail_w; };
struct gn_mean { uint32_t n; int32_t tail, sub, lag, per, gap, gap_lo, gap_hi, tail_e, sub_e, per_e; };      /* e: standard error; lo, hi: of its seconds */
struct gn {
    struct gn_sec s[GN_KEEP];
    uint32_t n;                     /* seconds seen since the last change, or since he moved */
    int32_t  t[16], u[16], g[16];
    uint32_t k, gk, last_ix, vec;
    uint32_t end_ix, end_us, has_end;       /* the end from which this second counts */
    int64_t  lag;
    uint32_t lag_n, key, has_key;
    unsigned long at, settle, seen, t0;
    uint32_t state;                 /* GN_BUSY, or how the last one ended */
    struct gn_mean a, b;            /* before, after */
    int32_t  d, err;                /* us: positive = the GPU ends later than before */
    uint32_t least;                 /* it is that much or more */
};

static inline void gn_forget(struct gn *v) { v->n = v->k = v->gk = v->lag_n = v->has_end = 0u; v->lag = 0; }
static inline void gn_end(struct gn *v, uint32_t how) { if (v->state == GN_BUSY) v->state = how; }

static inline void gn_end_is(struct gn *v, const struct fg_jit *j) { v->end_ix = j->done_ix; v->end_us = j->done_us[j->done_ix % FG_JIT_RING]; v->has_end = 1u; }
static inline int32_t gn_mid(int32_t *x, uint32_t n) {
    uint32_t i, j;
    for (i = 1u; i < n; i++) {
        int32_t y = x[i];
        for (j = i; j && x[j - 1u] > y; j--) x[j] = x[j - 1u];
        x[j] = y;
    }
    return n & 1u ? x[n / 2u] : (x[n / 2u - 1u] + x[n / 2u]) / 2;
}
static inline uint32_t gn_root(uint64_t x) {
    uint64_t r = 0u, b = 1ull << 31;
    for (; b; b >>= 1) if ((r + b) * (r + b) <= x) r += b;
    return (uint32_t)r;
}
static inline struct gn_mean gn_mean_of(const struct gn *v) {
    struct gn_mean m;
    int64_t t = 0, s = 0, l = 0, p = 0, g = 0;
    uint64_t tt = 0u, ss = 0u, ww = 0u, pp = 0u;
    uint32_t w;
    uint32_t i, n = v->n < GN_KEEP ? v->n : GN_KEEP;
    memset(&m, 0, sizeof(m));
    m.n = n;
    if (!n) return m;
    for (i = 0u; i < n; i++) t += v->s[i].tail, s += v->s[i].sub, l += v->s[i].lag, p += v->s[i].per, g += v->s[i].gap;
    m.tail = (int32_t)(t / n); m.sub = (int32_t)(s / n); m.lag = (int32_t)(l / n); m.per = (int32_t)(p / n); m.gap = (int32_t)(g / n);
    m.gap_lo = m.gap_hi = v->s[0].gap;
    for (i = 0u; i < n; i++) {
        const int64_t a = v->s[i].tail - m.tail, b = v->s[i].sub - m.sub, c = v->s[i].per - m.per;
        if (v->s[i].gap < m.gap_lo) m.gap_lo = v->s[i].gap;
        if (v->s[i].gap > m.gap_hi) m.gap_hi = v->s[i].gap;
        tt += (uint64_t)(a * a); ss += (uint64_t)(b * b); pp += (uint64_t)(c * c); ww += (uint64_t)((int64_t)v->s[i].tail_w * v->s[i].tail_w);
    }
    m.tail_e = (int32_t)gn_root(n > 1u ? tt / ((uint64_t)n * (n - 1u)) : 1000000u);
    m.sub_e = (int32_t)gn_root(n > 1u ? ss / ((uint64_t)n * (n - 1u)) : 1000000u);
    m.per_e = (int32_t)gn_root(n > 1u ? pp / ((uint64_t)n * (n - 1u)) : 1000000u);
    if (m.per_e < 100) m.per_e = 100;
    w = gn_root(ww) / n;                                    /* few seconds can be alike by chance: what the frames in them say counts too */
    if (m.tail_e < (int32_t)w) m.tail_e = (int32_t)w;
    if (m.tail_e < 100) m.tail_e = 100;
    return m;
}
static inline int32_t gn_err2(int32_t a, int32_t b) { return (int32_t)(2u * gn_root((uint64_t)((int64_t)a * a + (int64_t)b * b))); }
static inline int32_t gn_abs(int32_t x) { return x < 0 ? -x : x; }
static inline void gn_judge(struct gn *v) {
    const struct gn_mean b = gn_mean_of(v);
    const int32_t ds = b.sub - v->a.sub, wide = 2 * (v->a.sub_e + b.sub_e), room = GN_SUB_US + (wide < GN_SUB_US ? wide : GN_SUB_US);
    const int32_t dt = b.tail - v->a.tail, et = gn_err2(v->a.tail_e, b.tail_e), dp = b.per - v->a.per, ep = gn_err2(v->a.per_e, b.per_e);
    const int line = v->a.gap_hi < GN_LINE_US && b.gap_hi < GN_LINE_US, clear = v->a.gap_lo > GN_CLEAR_US && b.gap_lo > GN_CLEAR_US;
    if (b.n < GN_AFTER) return;
    v->b = b;
    /* no line: the last commands can come 1.4 ms later (GN_SUB_US lets that through) while the frame ends when it did. Then nothing was won: the smaller of the two counts */
    v->d = !clear ? dp : gn_abs(ds) < GN_STEP_US / 2 ? dt : (dt < 0) != (dt + ds < 0) ? 0 : gn_abs(dt + ds) < gn_abs(dt) ? dt + ds : dt;
    v->err = clear ? et : ep;
    v->least = clear ? (v->a.tail < GN_FLOOR_US) != (b.tail < GN_FLOOR_US) : 0u;
    if (v->err > GN_ERR_US || v->a.sub_e > GN_SUB_US || b.sub_e > GN_SUB_US) { if (b.n >= GN_MOST) gn_end(v, GN_NOISY); return; }
    if (ds > room || ds < -room) { gn_end(v, GN_ROAD); return; }
    if (clear && v->a.tail < GN_BRAKE_US && b.tail < GN_BRAKE_US) { gn_end(v, GN_FREE); return; }
    if (!clear && !line && !(et <= GN_ERR_US && gn_abs(dt - dp) <= GN_STEP_US)) {          /* they do not say the same: the smaller one is sure, when it is one */
        if (gn_abs(dp) < GN_STEP_US || gn_abs(dp) <= ep || (dt < 0) != (dp < 0)) { if (b.n >= GN_MOST) gn_end(v, GN_NOISY); return; }
        v->least = 1u;
    }
    if ((v->d < GN_STEP_US && v->d > -GN_STEP_US) || (v->d <= v->err && v->d >= -v->err)) { gn_end(v, GN_SAME); return; }
    if (gn_abs(v->d) - v->err < GN_STEP_US) { if (b.n >= GN_MOST) gn_end(v, GN_NOISY); return; }     /* 1.4 ms, sure to 0.6, can be a street that changed: four times in a thousand on 28 December */
    gn_end(v, v->d < 0 ? GN_LESS : GN_MORE);
}

/* The setting went into the game just now. 1 = it is being measured. */
static inline int gn_change(struct gn *v, unsigned long now) {
    v->a = gn_mean_of(v);
    memset(&v->b, 0, sizeof(v->b));
    v->d = v->err = 0;
    v->least = 0u;
    gn_forget(v);
    v->settle = now + GN_SETTLE_MS;
    v->t0 = now;
    v->state = v->a.n >= GN_BEFORE ? GN_BUSY : GN_STILL;
    return v->state == GN_BUSY;
}
static inline void gn_moved(struct gn *v) { gn_forget(v); gn_end(v, GN_STILL); }
/* Every quarter of a second, also in a menu. */
static inline void gn_tick(struct gn *v, unsigned long now) { if (v->state == GN_BUSY && now - v->t0 > GN_WAIT_MS) gn_end(v, GN_STILL); }

/* A sample while the world is drawn. stick: the right stick is not at rest; vec: the picture moved; key: everything else that could change the times */
static inline void gn_feed(struct gn *v, const struct fg_jit *j, int stick, int vec, uint32_t lag, uint32_t key, unsigned long now) {
    uint32_t i, newest = v->last_ix;
    unsigned long was = v->seen;
    if (v->has_key && key != v->key) { gn_forget(v); gn_end(v, GN_OTHER); }
    v->key = key; v->has_key = 1u;
    if (now - v->seen > 1200u) {                            /* a menu, or nobody looked */
        const unsigned long gone = now - v->seen;
        v->k = v->gk = v->lag_n = v->has_end = 0u; v->lag = 0;
        if (gone > GN_BREAK_MS) gn_moved(v);
        if ((long)(now + GN_RESUME_MS - v->settle) > 0) v->settle = now + GN_RESUME_MS;
        v->last_ix = j->done_ix;
        v->vec = 0u;
        was = now;
    }
    v->seen = now;
    v->vec = vec ? v->vec + 1u : 0u;
    if (stick || v->vec >= GN_VEC) { gn_moved(v); v->last_ix = j->done_ix; if (!stick) gn_end_is(v, j); return; }
    if (vec || !j->lock || (long)(now - v->settle) < 0) { v->last_ix = j->done_ix; gn_end_is(v, j); v->k = v->gk = 0u; return; }
    if (!v->has_end) { gn_end_is(v, j); v->k = v->gk = 0u; v->last_ix = j->done_ix; return; }
    if (!v->k) v->at = was;                                 /* its frames began behind the last sample */
    for (i = 0u; i < 4u; i++) {
        const uint32_t ix = j->slot_ix[i], r = j->rel_us[ix % FG_JIT_RING], d = j->done_us[ix % FG_JIT_RING] - r, s = j->slot_sub_us[i] - r, gate = j->slot_gate_us[i] < s ? j->slot_gate_us[i] : 0u;
        const int32_t gap = (int32_t)(j->slot_sub_us[i] - j->done_us[(ix - 1u) % FG_JIT_RING]);
        int32_t t;
        if (!ix || j->done_ix - ix > 2u || (int32_t)(ix - v->last_ix) <= 0 || d - 1000u > 199000u || s - 1000u > 199000u || v->k >= 16u) continue;
        if (gap > -100000 && gap < 100000) v->g[v->gk++] = gap;
        t = (int32_t)(d - s) - (int32_t)(j->pass_us < 30000u ? j->pass_us : 0u);
        v->t[v->k] = t > 0 ? t : 0;
        v->u[v->k++] = (int32_t)(s - gate);
        if ((int32_t)(ix - newest) > 0) newest = ix;
    }
    v->last_ix = newest;
    if (lag && lag < 400000u) v->lag += lag, v->lag_n++;
    if (now - v->at < 1000u || v->k < 4u || !v->gk || !v->has_end || j->done_ix - v->end_ix - 4u > 200u) { if (now - v->at > 3000u) v->k = v->gk = v->has_end = 0u; return; }
    {
        const uint32_t us = j->done_us[j->done_ix % FG_JIT_RING], per = (us - v->end_us) / (j->done_ix - v->end_ix);
        struct gn_sec *s = &v->s[v->n++ % GN_KEEP];
        s->tail = gn_mid(v->t, v->k);                       /* and they are in order now */
        s->tail_w = (int32_t)((uint64_t)(uint32_t)(v->t[v->k * 3u / 4u] - v->t[v->k / 4u]) * 930u / gn_root((uint64_t)v->k * 1000000u));
        s->sub = gn_mid(v->u, v->k);
        s->lag = v->lag_n ? (int32_t)(v->lag / v->lag_n) : 0;
        s->per = (int32_t)(per < 200000u ? per : 200000u);
        s->gap = gn_mid(v->g, v->gk);
        gn_end_is(v, j);
        v->k = v->gk = v->lag_n = 0u; v->lag = 0;
    }
    if (v->state == GN_BUSY) gn_judge(v);
}
/* Whole milliseconds, never more than was measured to the half; "at least" only what is full. */
static inline uint32_t gn_ms_of(const struct gn *v) { return (uint32_t)(gn_abs(v->d) + (v->least ? 0 : 500)) / 1000u; }

/* ---- what is kept for the page until the game closes ---- */
#define GN_SETS   4u                /* shadows, reflections, clouds and fog, ray tracing: in the order of the settings */
#define GN_LEVELS 5u
struct gn_row { uint32_t how, ms, vs, least; unsigned long at; };  /* how: GN_LESS.. GN_FREE; vs: the level it was compared with */
static inline void gn_keep(struct gn_row *t, uint32_t from, uint32_t to, uint32_t how, uint32_t ms, uint32_t least, unsigned long at) {
    struct gn_row *r;
    if (from >= GN_LEVELS || to >= GN_LEVELS || from == to || how < GN_LESS || how > GN_FREE) return;
    if (!to) {                                              /* back to the original: the same difference, seen from the other side */
        to = from; from = 0u;
        how = how == GN_LESS ? GN_MORE : how == GN_MORE ? GN_LESS : how;
    }
    r = &t[to];
    if (how == GN_FREE && r->how && r->how != GN_FREE) return;      /* that says less than what is there */
    if (from && r->how && r->how != GN_FREE && !r->vs) return;      /* against the original is worth more than against another level */
    r->how = how; r->ms = how <= GN_MORE ? ms : 0u; r->least = how <= GN_MORE && least; r->vs = from; r->at = at;
}
#endif
