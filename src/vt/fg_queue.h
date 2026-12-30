/* fg_queue.h -- why does one pass of frame generation in ten take 10 or 25 ms, and does another queue cure it? The daemon's
 * side of fg/fg_lane.h. No access to the game, the disk or the clock of its own: all of it runs in the tests.
 *
 * 1. Where a long pass loses its time (fg_waits), with fg_measure=1: before it was sent (the image it draws into was still on
 *    screen), held (sent, but the GPU takes it up late), slow (taken up at once, but it runs long), unseen (done in time, but
 *    our thread did not run).
 * 2. Who uses which queue (fg_q_*): libSceAgcDriver keeps a table of its 56 queues, 0x20..0x57, with a counter of the
 *    submissions in each. Published for firmware 13.00 by Darkatek7/ps5-fsr-framegen (tools/fsr/uphook.h, run 108); its place
 *    is another one in every firmware, so it is looked for by its shape, and only read.
 * 3. Into it (fg_queue_try), with fg_queue=1: our passes go to queue 2f, which nobody else uses and where long passes were measured to go away
 *    (28-12-2026: 3 of 22856), after ten words that have to come back in every game. */
#ifndef FG_QUEUE_H
#define FG_QUEUE_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fg_lane.h"

/* ---- 1. where the time goes ---- */
#define FG_WAIT_LONG_US   6000u                 /* a long pass; most take 2400 */
#define FG_WAIT_USUAL_US  2400u
enum { FG_WAIT_FINE = 0, FG_WAIT_BEFORE, FG_WAIT_HELD, FG_WAIT_SLOW, FG_WAIT_UNSEEN, FG_WAIT_GIVEN_UP, FG_WAIT_KINDS };
struct fg_pass_time { uint64_t gpu[2]; struct fg_lane_cpu cpu; };       /* as the game leaves them */
struct fg_waits {
    /* All of these only grow. */
    uint32_t passes, n[FG_WAIT_KINDS];          /* seen with their times; how many of each kind */
    uint64_t us[FG_WAIT_KINDS];                 /* what the long ones lost there */
    uint32_t frames, lag_n, flips, vblanks, odd;
    uint64_t lag_us, frame_us;
    /* The clock of the GPU against that of the processor: the smallest distance of the last 64 to 128 passes. */
    uint32_t have, seen, least[2], ref_cpu, clock_ok;
    uint64_t ref_gpu;
};
struct fg_wait_part { uint32_t kind, before, held, run, unseen; };      /* us */

static inline uint32_t fg_wait_less(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0 ? a : b; }

/* One pass. 0 = these are not its times (not written, or another pass wrote over them). */
static inline int fg_wait_add(struct fg_waits *w, const struct fg_pass_time *p, uint32_t seq, struct fg_wait_part *o) {
    const struct fg_lane_cpu *c = &p->cpu;
    uint64_t run = p->gpu[1] - p->gpu[0];
    uint32_t start = (uint32_t)(p->gpu[0] / 100u), off, most;
    memset(o, 0, sizeof(*o));
    if (c->seq != seq || !p->gpu[0] || run > 100000000ull) {
        w->odd++;
        return 0;
    }
    if (!w->have || p->gpu[0] < w->ref_gpu) {   /* the first one, or a clock that began again */
        w->least[0] = w->least[1] = start - c->sent;
        w->have = 1u;
        w->seen = w->clock_ok = 0u;
        w->ref_cpu = c->sent;
        w->ref_gpu = p->gpu[0];
    } else if (c->sent - w->ref_cpu >= 8000000u) {
        /* Is it 100 MHz, as published? After 8 s a hundredth is more than any delay here. */
        uint64_t g = p->gpu[0] - w->ref_gpu, u = c->sent - w->ref_cpu;
        w->clock_ok = g > u * 99u && g < u * 101u ? 1u : 2u;
        if (u >= 60000000u) {
            w->ref_cpu = c->sent;
            w->ref_gpu = p->gpu[0];
        }
    }
    if (++w->seen % 64u == 0u) {
        w->least[1] = w->least[0];
        w->least[0] = start - c->sent;
    }
    w->least[0] = fg_wait_less(w->least[0], start - c->sent);
    off = fg_wait_less(w->least[0], w->least[1]);
    if (w->seen < 16u && w->have == 1u)         /* the first one may be a long one itself */
        return 0;
    w->have = 2u;
    o->before = c->sent - c->begin;
    o->held = start - c->sent - off;
    o->run = (uint32_t)(run / 100u);
    o->unseen = c->seen ? c->seen + off - (uint32_t)(p->gpu[1] / 100u) : 0u;
    if ((int32_t)o->unseen < 0)                 /* the smallest distance is not nothing: a few us */
        o->unseen = 0u;
    if (c->begin == 0u || o->before > 1000000u)
        o->before = 0u;
    w->passes++;
    most = o->run > FG_WAIT_USUAL_US ? o->run - FG_WAIT_USUAL_US : 0u;
    if (!c->seen) {
        o->kind = FG_WAIT_GIVEN_UP;
        most = most > o->held ? most : o->held;
    } else if (c->seen - c->sent + o->before > FG_WAIT_LONG_US) {
        o->kind = FG_WAIT_SLOW;
        if (o->held >= most)   { most = o->held;   o->kind = FG_WAIT_HELD; }
        if (o->unseen > most)  { most = o->unseen; o->kind = FG_WAIT_UNSEEN; }
        if (o->before > most)  { most = o->before; o->kind = FG_WAIT_BEFORE; }
    } else {
        most = 0u;
    }
    w->n[o->kind]++;
    w->us[o->kind] += most;
    return 1;
}
static inline uint32_t fg_waits_long(const struct fg_waits *w) { return w->passes - w->n[FG_WAIT_FINE]; }

static inline int fg_waits_text(const struct fg_waits *w, char *buf, size_t cap) {
#define FG_WAIT_MS(k) (w->n[k] ? (double)w->us[k] / 1000.0 / w->n[k] : 0.0)
    return snprintf(buf, cap, "fg_queue: %u of %u passes took more than 6 ms: %u held before the GPU took them up (%.1f ms on average), %u ran slowly (+%.1f ms), "
                    "%u done in time but seen late (%.1f ms), %u sent late (%.1f ms), %u given up | the GPU's clock %s, %u without times",
                    fg_waits_long(w), w->passes, w->n[FG_WAIT_HELD], FG_WAIT_MS(FG_WAIT_HELD), w->n[FG_WAIT_SLOW], FG_WAIT_MS(FG_WAIT_SLOW),
                    w->n[FG_WAIT_UNSEEN], FG_WAIT_MS(FG_WAIT_UNSEEN), w->n[FG_WAIT_BEFORE], FG_WAIT_MS(FG_WAIT_BEFORE), w->n[FG_WAIT_GIVEN_UP],
                    w->clock_ok == 1u ? "is as expected" : w->clock_ok ? "IS NOT 100 MHz" : "not checked yet", w->odd);
}

/* The answer in one sentence for the page. on: fg_measure=. */
static inline int fg_waits_say(const struct fg_waits *w, uint32_t on, char *buf, size_t cap) {
    static const char *const why[FG_WAIT_KINDS] = { "", "waited for a frame buffer to become free", "waited in the GPU queue",
        "rendered slowly because the GPU was saturated", "finished on time but was read back late",
        "waited in the GPU queue" };
    const uint32_t all = fg_waits_long(w);
    uint32_t k, best = 0u, n[FG_WAIT_KINDS];
    memcpy(n, w->n, sizeof(n));
    n[FG_WAIT_HELD] += n[FG_WAIT_GIVEN_UP];
    n[FG_WAIT_FINE] = n[FG_WAIT_GIVEN_UP] = 0u;
    for (k = 1u; k < FG_WAIT_KINDS; k++)
        best = n[k] > n[best] ? k : best;
    if (!on)
        return snprintf(buf, cap, "Logs per-frame timings for analysis. Does not alter image quality.");
    if (!w->passes)
        return snprintf(buf, cap, "Logs per-frame timings. After a short while in-game, also measures GPU stalls.");
    if (w->clock_ok == 2u)
        return snprintf(buf, cap, "Logs per-frame timings. GPU clock is unexpected, so stall breakdown is unavailable.");
    if (all < 30u || !w->clock_ok)
        return snprintf(buf, cap, "Measuring GPU stalls: %u of 30 stalls seen. Drive through heavy areas.", all < 30u ? all : 30u);
    k = all < 100u ? all / 10u * 10u : all / 100u * 100u;       /* a number that stands still for a while */
    if (n[best] * 10u < all * 6u)
        return snprintf(buf, cap, "Measured over %u stalls: mixed causes; %u%% waited in the GPU queue.", k, n[FG_WAIT_HELD] * 100u / all);
    return snprintf(buf, cap, "Measured over %u stalls: %u%% %s.", k, n[best] * 100u / all, why[best]);
}

/* ---- 2. the driver's table ---- */
#define FG_Q_FIRST  0x20u
#define FG_Q_COUNT  56u
#define FG_Q_ENTRY  0x90u
#define FG_Q_MOST   0x400000u                   /* bytes to look through, at most */
typedef int (*fg_q_rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
struct fg_q_look { uint64_t subs[FG_Q_COUNT], wr[FG_Q_COUNT]; };

static inline uint64_t fg_q_u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static inline uint32_t fg_q_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline int fg_q_is(const uint8_t *e, uint64_t at, uint32_t id) {
    return fg_q_u64(e) == id && fg_q_u32(e + 8) == 0x38u && fg_q_u32(e + 12) == id && fg_q_u64(e + 0x48) == at;
}
/* Never more than a page of 16 KiB in one read: whether a read that begins well and ends in what cannot be read copies its good
 * part or nothing at all is not known on this console. */
#define FG_Q_PAGE   0x4000u
static inline int fg_q_read(fg_q_rd rd, uint32_t pid, uint64_t table, struct fg_q_look *l) {
    static uint8_t b[FG_Q_COUNT * FG_Q_ENTRY];
    uint32_t k, n;
    memset(b, 0, sizeof(b));                    /* a read may say it is fine and copy nothing */
    if (!table)
        return 0;
    for (k = 0u; k < sizeof(b); k += n) {
        n = FG_Q_PAGE - (uint32_t)((table + k) & (FG_Q_PAGE - 1u));
        n = n < sizeof(b) - k ? n : (uint32_t)sizeof(b) - k;
        if (rd(pid, table + k, b + k, n) != 0)
            return 0;
    }
    for (k = 0u; k < FG_Q_COUNT; k++) {
        if (!fg_q_is(b + k * FG_Q_ENTRY, table + (uint64_t)k * FG_Q_ENTRY, FG_Q_FIRST + k))
            return 0;
        l->subs[k] = fg_q_u64(b + k * FG_Q_ENTRY + 0x30);
        l->wr[k] = fg_q_u64(b + k * FG_Q_ENTRY + 0x88);
    }
    return 1;
}
/* The table in [lo, hi), the data of the library, or 0. All 56 entries must have the shape: anything else is not the table
 * that was published, and nothing may be concluded from it (fg_qlook.h says what is there instead). Page by page and never past
 * hi, where code may follow; the end of a page stays in front of the next one, for an entry that lies in both. */
static inline uint64_t fg_q_find(fg_q_rd rd, uint32_t pid, uint64_t lo, uint64_t hi) {
    static uint8_t b[FG_Q_ENTRY + FG_Q_PAGE];
    static struct fg_q_look l;
    uint64_t a;
    uint32_t before = 0u, i, n;
    if (hi <= lo)
        return 0ull;
    if (hi - lo > FG_Q_MOST)
        hi = lo + FG_Q_MOST;
    for (a = lo & ~(uint64_t)(FG_Q_PAGE - 1u); a < hi; a += FG_Q_PAGE) {
        n = hi - a < FG_Q_PAGE ? (uint32_t)(hi - a) : FG_Q_PAGE;
        memset(b + FG_Q_ENTRY, 0, FG_Q_PAGE);
        if (rd(pid, a, b + FG_Q_ENTRY, n) != 0) {
            before = 0u;
            continue;
        }
        for (i = before ? 8u : FG_Q_ENTRY; i <= n; i += 8u)
            if (fg_q_is(b + i, a + i - FG_Q_ENTRY, FG_Q_FIRST) && fg_q_read(rd, pid, a + i - FG_Q_ENTRY, &l))
                return a + i - FG_Q_ENTRY;
        memcpy(b, b + FG_Q_PAGE, FG_Q_ENTRY);
        before = 1u;
    }
    return 0ull;
}
/* Never used since the driver set it up: one submission, write offset 8. */
static inline int fg_q_idle(const struct fg_q_look *l, uint32_t q) {
    return l->subs[q - FG_Q_FIRST] == 1u && l->wr[q - FG_Q_FIRST] == 8u;
}
static inline int fg_q_text(const struct fg_q_look *a, const struct fg_q_look *b, uint32_t ours, uint32_t at, uint32_t ms, char *buf, size_t cap) {
    int n = snprintf(buf, cap, "fg_queue: sent to the compute queues in %u.%u s:", ms / 1000u, ms % 1000u / 100u);
    uint32_t k;
    for (k = 0u; k < FG_Q_COUNT && n > 0 && (size_t)n + 24u < cap; k++) {
        uint64_t d = b->subs[k] - a->subs[k];
        if (d)
            n += snprintf(buf + n, cap - (size_t)n, " %02x:%llu", FG_Q_FIRST + k, (unsigned long long)d);
    }
    if (n > 0 && (size_t)n < cap)
        n += snprintf(buf + n, cap - (size_t)n, " | our passes: %u, in %02x", ours, at);
    return n;
}

/* ---- 3. into it ---- */
/* The queue was proven on the console; still, in every game it is asked first: ten words that only write the clock have to come back (rest mode, another place). */
#define FG_QT_PROBES      10u
#define FG_QT_PROBE_MS    500u
#define FG_QT_AGAIN_MS    3000u                 /* good play with it, and then it is settled */
#define FG_QT_DEAD_MS     2000u                 /* a pass that is not back after so much play does not come back; a stall of the whole GPU is shorter */
#define FG_QT_DEAD_LONG_MS 10000u               /* once the queue has worked in this game: nothing is sent meanwhile either way, so waiting costs nothing, and taking a long wait
                                                 * for a dead queue costs the queue */

enum fg_qt_phase { FG_QT_IDLE = 0, FG_QT_NOTICE, FG_QT_PROBE, FG_QT_IN, FG_QT_OVER };
enum fg_qt_do { FG_QT_NOTHING = 0, FG_QT_SEND, FG_QT_SWITCH, FG_QT_PROVED, FG_QT_DEAD, FG_QT_REFUSED, FG_QT_TAKEN };

struct fg_queue_try {
    uint32_t phase, queue;                      /* queue: the one it is about */
    uint32_t on;                                /* our passes go there now */
    uint32_t wait_ms, probes, probe_at, good_ms, stuck_ms, stuck_seq;
    uint32_t settled;                           /* some good seconds with it in this game */
    uint64_t probe_out, probe_subs;
};
struct fg_qt_now {                              /* what the bridge sees, every half second */
    uint32_t want;                              /* fg_queue= */
    uint32_t able;                              /* everything it needs is there */
    uint32_t play;                              /* the world is drawn, and our passes with it */
    uint32_t queue;                             /* the queue, 0 = not known yet, or somebody uses it */
    uint32_t idle;                              /*   and it (or the one at work) has seen no submission but ours */
    uint32_t pending, fence;                    /* last pass sent, last pass done */
    int32_t  rc;                                /* what the driver said to the last pass */
    struct fg_lane lane;                        /* as it is in the game */
    uint64_t probe_out, subs;                   /* the clock the probe writes; what the driver counts in that queue */
};
static inline enum fg_qt_do fg_qt_over(struct fg_queue_try *t, enum fg_qt_do why) {
    t->on = 0u;
    t->phase = FG_QT_OVER;
    return why;
}

/* ms: since the last call. Where the passes go afterwards is t->on ? t->queue : 0; the caller writes it to the game. */
static inline enum fg_qt_do fg_qt_tick(struct fg_queue_try *t, const struct fg_qt_now *n, uint32_t ms) {
    enum fg_qt_do d = FG_QT_NOTHING;
    if (ms > 2000u)
        ms = 0u;                                /* asleep, or busy: that is no play */
    if (t->phase == FG_QT_OVER)
        return d;
    if (!n->want || (!n->able && t->phase != FG_QT_IDLE)) {     /* switched off, or something else changed: from the beginning */
        uint32_t was = t->on;
        memset(t, 0, sizeof(*t));
        return was ? FG_QT_SWITCH : d;
    }
    if (!n->able)
        return d;
    /* A pass that does not come back. The runtime never sends another one after two of those, and changes the queue only when
     * all are back: frame generation is over until the game is opened again, and the game goes on with its own frames. */
    if (t->on && n->pending != n->fence && n->pending == t->stuck_seq)
        t->stuck_ms += n->play ? ms : 0u;       /* a loading screen, or a game that stands still, says nothing about the queue */
    else
        t->stuck_ms = 0u;
    t->stuck_seq = n->pending;
    if (t->stuck_ms >= (t->settled ? FG_QT_DEAD_LONG_MS : FG_QT_DEAD_MS))
        return fg_qt_over(t, FG_QT_DEAD);
    if (t->on && n->rc != 0)
        return fg_qt_over(t, FG_QT_REFUSED);
    if (t->on && !n->idle)                      /* the game (or the system) sends there too now */
        return fg_qt_over(t, FG_QT_TAKEN);

    switch (t->phase) {
    case FG_QT_IDLE:
        if (!n->play || !n->queue || !n->idle)
            return d;
        t->queue = n->queue;
        t->phase = FG_QT_NOTICE;
        return d;
    case FG_QT_NOTICE:                          /* one more look: is it still quiet? */
        if (!n->play)
            return d;
        if (n->queue != t->queue || !n->idle) { /* the game has begun to use it */
            t->phase = FG_QT_IDLE;
            return d;
        }
        t->phase = FG_QT_PROBE;
        t->probes = t->probe_at = 0u;
        t->wait_ms = FG_QT_PROBE_MS;
        return d;
    case FG_QT_PROBE:
        t->wait_ms += ms;
        if (t->probe_at) {                      /* one is out */
            if (n->lane.probe) {                /* not sent yet: no pass since then, a menu */
                t->wait_ms = 0u;
                return d;
            }
            if (n->lane.rc != 0)
                return fg_qt_over(t, FG_QT_REFUSED);
            if (n->probe_out == t->probe_out || n->subs != t->probe_subs + 1u)
                return t->wait_ms >= FG_QT_DEAD_MS ? fg_qt_over(t, FG_QT_DEAD) : d;
            t->probe_at = 0u;
            t->probes++;
        }
        if (t->probes < FG_QT_PROBES) {
            if (!n->play || t->wait_ms < FG_QT_PROBE_MS)
                return d;
            t->probe_at = 1u;
            t->probe_out = n->probe_out;
            t->probe_subs = n->subs;
            t->wait_ms = 0u;
            return FG_QT_SEND;
        }
        t->phase = FG_QT_IN;
        t->good_ms = 0u;
        t->on = 1u;
        return FG_QT_SWITCH;
    case FG_QT_IN:
        if (t->settled || !n->play)
            return d;
        t->good_ms += ms;
        if (t->good_ms < FG_QT_AGAIN_MS)
            return d;
        t->settled = 1u;
        return FG_QT_PROVED;
    default:
        return d;
    }
}

/* What the page and the log say about where it stands. */
static inline const char *fg_qt_state(const struct fg_queue_try *t, uint32_t dead) {
    return t->phase == FG_QT_NOTICE || t->phase == FG_QT_PROBE ? "asking the other queue" : t->phase == FG_QT_IN ? "in use" :
           t->phase == FG_QT_OVER ? "over for this session" : dead ? "off: the other queue did not work" : "waiting";
}
#endif
