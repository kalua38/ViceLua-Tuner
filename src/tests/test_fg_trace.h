/* test_fg_trace.h -- fg_measure=: the trace of the frame times (vt/fg_trace.h) and the clock of the game (fg/fg_clock.h),
 * against a made-up game whose times are known. Included by test_fg_daemon.h. */
#ifndef TEST_FG_TRACE_H
#define TEST_FG_TRACE_H
#include <math.h>
#include "fg_trace.h"

#define TR_BUF 0x10000000ull
#define TR_CTX 0x500ull
static struct fg_rt_ctx    tr_ctx;
static struct fg_trace_jit tr_jit;
static uint32_t            tr_tab[2][38];           /* 0x40..0xd7 of both tables */
static uint32_t            tr_reads, tr_fail;
static uint32_t tr_seed = 12345u;
static uint32_t tr_rnd(uint32_t n) { tr_seed = tr_seed * 1664525u + 1013904223u; return (tr_seed >> 8) % n; }
static double tr_gauss(void) { double s = -6.0; int i; for (i = 0; i < 12; i++) s += tr_rnd(1u << 20) / 1048576.0; return s; }

#define TR_TIMER 0x20000300ull
#define TR_FLOOR 0x20002000ull
static int tr_rd_step(uint64_t a, uint8_t *o, uint32_t n);

static int32_t tr_stick(uint32_t ix) { if (ix / 300u % 3u) return (int32_t)(ix % 5u) - 2; return (int32_t)(ix * 37u % 255u) - 127; }
static int tr_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    uint64_t sc = TR_BUF + FG_SCRATCH_OFF;
    (void)pid;
    tr_reads++;
    if (tr_fail && !--tr_fail) return -1;
    if (a == TR_CTX) { assert(n == sizeof(tr_ctx)); memcpy(o, &tr_ctx, n); return 0; }
    if (a - (TR_TIMER - FG_WORLD_BACK) < FG_WORLD_WIN || a - TR_FLOOR < 8u) return tr_rd_step(a, o, n);
    if (a == sc + FG_JIT_OFF) { assert(n == sizeof(tr_jit)); memcpy(o, &tr_jit, n); return 0; }
    if (a == sc + FG_SCHED_OFF + offsetof(struct fg_pace_ctl, pad_rx)) {
        int32_t at[2] = { tr_stick(tr_jit.j.ix), -tr_stick(tr_jit.j.ix) };
        assert(n == sizeof(at)); memcpy(o, at, n); return 0;
    }
    assert(n == sizeof(tr_tab[0]) && (a == sc + FG_DESC0_OFF + 0x40u || a == sc + FG_DESC0_OFF + 0x2040u));
    memcpy(o, tr_tab[a != sc + FG_DESC0_OFF + 0x40u], n);
    return 0;
}

/* ---- the game: a frame every 33 ms or so, two flips for each, now and then a fill ---- */
#define TR_MAX 170000u
struct tr_true { uint32_t rel, wait, sub, done, pass, shown; float rho; uint8_t filled; };
static struct tr_true *tr_f;
static uint32_t tr_ix, tr_from, tr_flips, tr_seq;
static double tr_now, tr_rel, tr_wait;              /* when frame tr_ix + 1 reads the pad, and how long it waits before */
static double tr_v0, tr_g0;
static struct { double at; uint32_t ix, buf, us; } tr_q[64];     /* flips to come */
static uint32_t tr_qn;
static uint32_t tr_clock;
static double tr_uneven, tr_noise = 0.03;           /* of the frame times, us; and of the camera, in ln RHO */
/* games that move by something that is not in the list of fg_clock.h */
enum { TR_CLOCK_VBLANKS = 20, TR_CLOCK_FLIP, TR_CLOCK_NOISE, TR_CLOCK_NOISE_SMALL };
/* by the last real frame that was on the screen when the pad was read */
static double tr_last_flip(uint32_t i) {
    uint32_t g = i - 2u;
    while (g > tr_from + 1u && (!tr_f[g - tr_from].shown || (int32_t)(tr_f[i - tr_from].rel - tr_f[g - tr_from].shown) < 0))
        g--;
    return floor(tr_f[g - tr_from].shown / (double)FG_JIT_VBLANK_US) * FG_JIT_VBLANK_US;
}

static void tr_reset(uint32_t ix, uint32_t us, uint32_t clock, double uneven) {
    memset(&tr_ctx, 0, sizeof(tr_ctx));
    memset(&tr_jit, 0, sizeof(tr_jit));
    memset(tr_tab, 0, sizeof(tr_tab));
    tr_ctx.fg_buf_va = TR_BUF;
    tr_ctx.reg_state = FG_BUFFER_REGISTERED;
    tr_ctx.flip_st_raw[0] = 1000u;
    tr_ctx.flip_st_raw[1] = us;
    tr_flips = 1000u; tr_seq = 9u;
    tr_ctx.pending_seq = tr_ctx.gpu_done_seq = tr_seq;
    tr_jit.j.ix = tr_ix = tr_from = ix;
    tr_jit.j.lock = tr_jit.j.on = tr_jit.j.proved = 1u;
    tr_jit.j.pass_us = 2000u;
    for (uint32_t i = 0u; i < FG_JIT_RING; i++)
        tr_jit.j.rel_us[(ix - i) % FG_JIT_RING] = us - i * 33000u;
    tr_jit.fill_cost = 4000u;
    tr_jit.j.done_ix = ix - 2u;
    tr_now = us; tr_rel = us + 20000.0; tr_wait = 3000.0;
    tr_clock = clock; tr_uneven = uneven;
    tr_v0 = 0.0; tr_g0 = 33367.0; tr_qn = 0u;
}
static void tr_table(uint32_t flags, uint32_t b, float rho) {
    uint32_t *w = tr_tab[++tr_seq & 1u];
    w[0] = (uint32_t)((TR_BUF + (b ? FG_BUF3_OFF : 0ull)) >> 8);
    memcpy(&w[21], &rho, 4u);
    w[35] = flags;
    tr_ctx.pending_seq = tr_ctx.gpu_done_seq = tr_seq;
}
/* the next pad read, and with it the end of the frame two before */
static void tr_step(void) {
    struct fg_jit *j = &tr_jit.j;
    uint32_t i = ++tr_ix, k = i % FG_JIT_RING, d = i - 2u;
    struct tr_true *f = &tr_f[i - tr_from];
    double step, v;
    assert(i - tr_from < TR_MAX);
    f->rel = (uint32_t)(uint64_t)tr_rel;
    f->wait = (uint32_t)tr_wait;
    f->sub = 24000u + tr_rnd(9000u);
    f->pass = 1700u + tr_rnd(1500u);
    j->sleep_us = f->wait;
    j->rel_us[k] = f->rel;
    j->rel_ex[k] = 6400u;
    j->ix = i;
    j->slot_ix[i & 3u] = i;
    j->slot_sub_us[i & 3u] = f->rel + f->sub;
    j->slot_gate_us[i & 3u] = 400u;
    if (d - tr_from - 1u < i) {
        struct tr_true *g = &tr_f[d - tr_from];
        uint32_t b = d & 1u;
        g->filled = tr_rnd(12u) == 0u;
        if (g->filled) {                            /* the frame before this one was moved on once more */
            tr_table(2u | 1u << 22, !b, 0.0f);
            *(b ? &j->back : &tr_jit.back_b) = 0x3f2aaaabu;
            tr_jit.fill_cost = ((tr_jit.fill_cost > j->pass_us + (j->pass_us >> 1) ? tr_jit.fill_cost : j->pass_us + (j->pass_us >> 1)) * 3u + 3000u) >> 2;
        }
        g->done = f->rel - g->rel + 40u;
        tr_table((g->filled ? 3u : 1u) | 1u << 22, b, g->rho);
        {   /* what this frame turned by */
            float turn = (float)tr_stick(d) * 0.25f, down = -turn, junk = -10000.0f;
            memcpy(&tr_tab[tr_seq & 1u][36], d % 9u ? &turn : &junk, 4u);
            memcpy(&tr_tab[tr_seq & 1u][37], &down, 4u);
            if (d % 5u) { memcpy(&tr_tab[tr_seq & 1u][32], &down, 4u); memcpy(&tr_tab[tr_seq & 1u][34], &turn, 4u); }
            else tr_tab[tr_seq & 1u][32] = tr_tab[tr_seq & 1u][34] = 0u;
        }
        *(b ? &tr_jit.back_b : &j->back) = g->filled ? 0x3eaaaaabu : 0x3f000000u;
        j->pass_us = (j->pass_us * 7u + g->pass) >> 3;
        j->every_ix++;
        j->done_us[d % FG_JIT_RING] = g->rel + g->done;
        j->slack_us = 9000;
        j->lag_us = g->done + 9000u + FG_JIT_VBLANK_US;
        j->done_ix = d;
        g->shown = g->rel + j->lag_us;
    }
    /* the game moves by the clock tr_clock, and the camera is never quite steady */
    if (i - tr_from > 8u) {
        const struct tr_true *t = f;
        uint32_t over = tr_clock == FG_CLOCK_SMOOTH3 ? 3u : tr_clock == FG_CLOCK_SMOOTH5 ? 5u : 1u;
        step = tr_clock == FG_CLOCK_EQUAL ? 33367.0 : tr_clock == FG_CLOCK_NONE ? 33367.0 * exp(0.3 * tr_gauss()) :
               tr_clock == FG_CLOCK_BEFORE ? (double)(uint32_t)(t->rel - t->wait - t[-1].rel + t[-1].wait) :
               tr_clock == TR_CLOCK_VBLANKS ? fmax(1.0, floor((t->rel - t[-1].rel) / (double)FG_JIT_VBLANK_US + 0.5)) :
               tr_clock == TR_CLOCK_FLIP ? fmax(8000.0, tr_last_flip(i) - tr_last_flip(i - 1u)) :
               tr_clock == FG_CLOCK_LATE ? (double)(uint32_t)(t[-1].rel - t[-2].rel) : (double)(uint32_t)(t->rel - (t - over)->rel) / over;
        v = tr_noise * tr_gauss();
        f->rho = (float)(tr_g0 / step * exp(tr_v0 - v));
        if (tr_clock >= TR_CLOCK_NOISE)             /* nothing to do with the game at all */
            f->rho = (float)(tr_clock == TR_CLOCK_NOISE ? 0.9 + tr_rnd(2000u) / 10000.0 : 0.96 + tr_rnd(800u) / 10000.0);
        if (f->rho <= 0.5f || f->rho >= 2.0f) f->rho = 0.0f;
        if (i % 97u == 0u) f->rho = 4.0f;
        if (i % 3u == 0u) f->rho = -f->rho;         /* the sign says something else */
        tr_g0 = step; tr_v0 = v;
    }
    /* ten seconds of every thirty are calm: those pairs show how noisy RHO is, and without them there is no verdict */
    v = i / 300u % 3u == 2u ? fmin(tr_uneven, 60.0) : tr_uneven;
    tr_wait = fmax(0.0, 4000.0 + v * tr_gauss());
    tr_rel += fmax(17000.0, 33367.0 + v * tr_gauss());
}
/* Lets us pass; looks every `every` us. */
static void tr_play(struct fg_trace *t, double us, double every, const struct fg_trace_set *set) {
    double end = tr_now + us;
    while (tr_now < end) {
        double next = tr_now + every;
        while (tr_rel <= next)
            tr_step();
        tr_now = next;
        while ((int32_t)((uint32_t)(uint64_t)tr_now - (uint32_t)tr_ctx.flip_st_raw[1]) >= (int32_t)FG_JIT_VBLANK_US) {   /* a flip every vblank */
            tr_ctx.flip_st_raw[0] = ++tr_flips;
            tr_ctx.flip_st_raw[1] = (uint32_t)((uint32_t)tr_ctx.flip_st_raw[1] + FG_JIT_VBLANK_US + (tr_flips % 5u == 0u ? 6u : 0u));
            tr_ctx.flip_st_raw[7] = tr_flips & 1u ? 14u : tr_flips >> 1 & 1u;
            tr_ctx.flip_st_raw[3] = tr_flips >> 1;
        }
        if (t)
            fg_trace_look(t, tr_rd, 1u, TR_CTX, FG_SH_DESC_SHIFT, set, (unsigned long)(tr_now / 1000.0));
    }
}

/* ---- the block with the game's own step, fw frames ahead of the pad reads: tw_kind says how the game makes the step ---- */
enum { TW_AFTER = 1, TW_BEFORE, TW_SMOOTH3, TW_EQUAL, TW_VBLANKS, TW_FLOOR, TW_HELD, TW_ODD, TW_LOOSE };
static uint32_t tw_kind, tw_ahead, tw_torn, tw_reads, tw_wins, tw_n, tw_from;
static double tw_ms, tw_was;                        /* the game's clock */
static uint32_t tw_gap;                             /* us, TW_LOOSE: another thread writes it, any time up to so long after the pad read */
static float tw_step, tw_least = 1.0f / 3000.0f;    /* s */
static struct fg_world_block tw_old, tw_now;
/* pad read ix, or the one to come */
static double tw_time(uint32_t ix, int before) {
    const struct tr_true *f = &tr_f[ix - tr_from];
    return ix == tr_ix + 1u ? tr_rel - (before ? tr_wait : 0.0) : (double)f->rel - (before ? (double)f->wait : 0.0);
}
static double tw_late(uint32_t ix) { return tw_kind == TW_LOOSE && tw_gap ? (double)(ix * 2654435761u >> 12) / 1048576.0 * tw_gap : 0.0; }
static float tw_true(uint32_t ix) {                 /* us */
    int before = tw_kind == TW_BEFORE;
    double d = tw_time(ix, before) - tw_time(ix - 1u, before) + tw_late(ix) - tw_late(ix - 1u);
    if (tw_kind == TW_SMOOTH3) d = (tw_time(ix, 0) - tw_time(ix - 3u, 0)) / 3.0;
    if (tw_kind == TW_EQUAL) d = 33333.0;
    if (tw_kind == TW_VBLANKS) d = floor(d / FG_JIT_VBLANK_US + 0.5) * FG_JIT_VBLANK_US;
    if (tw_kind == TW_FLOOR) d = fmax(d, 33333.3);
    if (tw_kind == TW_HELD && ix / 60u % 10u == 3u) d = 1200.0;         /* the streaming cannot keep up: 2 s in 20 */
    if (tw_kind == TW_ODD) d = 20000.0 + 1000.0 * (ix * 7919u % 31u);
    return (float)fmax(d, 1e6 * (double)tw_least);
}
static void tw_go(uint32_t n) {                     /* the game writes the block of frame n */
    while (tw_n != n) {
        double ms;
        tw_n++;
        tw_step = tw_true(tw_n - tw_ahead) * 1e-6f;
        tw_was = tw_ms;
        tw_ms += (double)tw_step * 1000.0;
        ms = floor(tw_ms);
        tw_old = tw_now;
        tw_now = (struct fg_world_block){ (uint32_t)ms, tw_n, (uint32_t)floor(tw_was), tw_step, (uint32_t)(tw_step * 1000.0f), 1.0f / tw_step, (float)(tw_ms - ms) };
    }
}
static int tr_rd_step(uint64_t a, uint8_t *o, uint32_t n) {
    static const uint32_t cut[] = { 4u, 8u };     /* a tear further back shows only when the steps differ by over 2 ms */
    struct fg_world_block b;
    uint32_t ix = tr_ix, i;
    if (a >= TR_FLOOR) {
        float f[2] = { 1.0f / 3000.0f, tw_least };
        assert(a + n <= TR_FLOOR + 8u);
        memcpy(o, (uint8_t *)f + (a - TR_FLOOR), n);
        return 0;
    }
    /* written right after the pad was read, or while we still hold that read back */
    if (tw_kind == TW_BEFORE && tr_now >= tr_rel - tr_wait)
        ix++;
    else if (tw_kind != TW_BEFORE && tr_now < (double)tr_f[ix - tr_from].rel + 300.0 + tw_late(ix))
        ix--;
    tw_go(ix + tw_ahead);
    b = tw_now;
    tw_reads++;
    if (tw_torn && tr_rnd(tw_torn) == 0u)           /* half of it is still that of the frame before */
        i = cut[tr_rnd(2u)], memcpy((uint8_t *)&b + i, (uint8_t *)&tw_old + i, sizeof(b) - i);
    if (n == sizeof(b)) {
        assert(a == TR_TIMER);
        memcpy(o, &b, n);
        return 0;
    }
    assert(n == FG_WORLD_WIN && a == TR_TIMER - FG_WORLD_BACK);
    for (i = 0u; i < n; i++) o[i] = (uint8_t)i;
    memcpy(o + FG_WORLD_BACK, &b, sizeof(b));
    tw_wins++;
    return 0;
}

/* ---- reads a file back, the way tools/read_trace.py does ---- */
struct tr_back {
    uint32_t pieces, first, last, frames, flips, fills, marks, sets, lost, no_wait, no_sub, no_done, no_pass, no_rho, wrong, size, sticks, turns, wrong_k;
    uint32_t kinds[4], why[8];
    uint32_t steps, gaps, around, late;             /* the game's own step */
    uint32_t times, held, over, queues;             /* the times of the passes: all that were written, held, over 6 ms; and looks at the driver's table */
};
static uint8_t tr_file[FG_TRACE_CHUNK * FG_TRACE_CHUNKS + 1u];
static const char *tr_path;
static uint32_t tr_t(const uint8_t *p) { uint32_t v = p[0] | (uint32_t)p[1] << 8; return v == 0xffffu ? ~0u : v * 4u; }
static int tr_near(uint32_t a, uint32_t b, uint32_t by) { return a - b + by <= 2u * by; }
/* TRSHOW=1 in the environment: what every file held */
static void tr_show(const struct tr_back *r) {
    fprintf(stderr, "frames %u wrong %u lost %u | without wait %u sub %u done %u pass %u rho %u | kinds %u %u %u %u | marks %u %u %u %u %u %u %u | sets %u\n",
            r->frames, r->wrong, r->lost, r->no_wait, r->no_sub, r->no_done, r->no_pass, r->no_rho, r->kinds[0], r->kinds[1], r->kinds[2],
            r->kinds[3], r->why[0], r->why[1], r->why[2], r->why[3], r->why[4], r->why[5], r->why[6], r->sets);
}
static struct tr_back tr_read_(int truth) {
    struct tr_back r;
    uint32_t i, seq;
    int fd = open(tr_path, O_RDONLY);
    memset(&r, 0, sizeof(r));
    r.first = ~0u;
    if (fd < 0)
        return r;
    ssize_t n = read(fd, tr_file, sizeof(tr_file));
    close(fd);
    assert(n >= 0 && n <= (ssize_t)(FG_TRACE_CHUNK * FG_TRACE_CHUNKS));
    r.size = (uint32_t)n;
    memset(tr_file + n, 0, sizeof(tr_file) - (size_t)n);
    for (i = 0u; i < FG_TRACE_CHUNKS; i++) {
        struct fg_trace_head h;
        memcpy(&h, tr_file + i * FG_TRACE_CHUNK, sizeof(h));
        if (h.magic != FG_TRACE_MAGIC) continue;
        assert((h.seq - 1u) % FG_TRACE_CHUNKS == i);
        r.pieces++;
        r.first = h.seq < r.first ? h.seq : r.first;
        r.last = h.seq > r.last ? h.seq : r.last;
    }
    for (seq = r.first; r.pieces && seq <= r.last; seq++) {
        const uint8_t *b = tr_file + ((seq - 1u) % FG_TRACE_CHUNKS) * FG_TRACE_CHUNK;
        uint32_t o = 32u, ix = 0u, rel = 0u, started = 0u, m[7], clk = 0u, was = 0u;
        while (o < FG_TRACE_CHUNK && b[o]) {
            uint32_t len = b[o] >> 4 == 1u ? 22u : b[o] >> 4 == 2u ? 6u : b[o] >> 4 == 3u ? 4u : b[o] >> 4 == 4u ? 28u : b[o] >> 4 == 5u ? 16u : b[o] >> 4 == 6u ? 10u : b[o] >> 4 == 7u ? 528u : b[o] >> 4 == 8u ? 8u : b[o] >> 4 == 9u ? 18u : b[o] >> 4 == 10u ? 120u : 0u;
            assert(len && o + len <= FG_TRACE_CHUNK && (started || b[o] >> 4 == 4u));      /* every piece stands on its own */
            switch (b[o] >> 4) {
            case 4:
                memcpy(m, b + o, 28u);
                started = 1u; ix = m[1]; rel = m[2];
                r.lost += m[0] >> 16; r.marks++; r.why[b[o] & 7u]++;
                break;
            case 5: r.sets++; break;
            case 8:                                 /* of the F right before it */
                if (truth) {
                    int32_t at = tr_stick(ix), far = ix % 5u && at;
                    int16_t v[2];
                    memcpy(v, b + o + 4, 4u);
                    r.sticks += b[o] & 1u;
                    r.turns += (b[o] & 2u) >> 1;
                    if (b[o] & 1u) r.wrong_k += (int8_t)b[o + 1] != at || (int8_t)b[o + 2] != -at;
                    if (b[o] & 2u) r.wrong_k += (b[o] >> 2 & 1u) != (uint32_t)far || v[0] != (far ? -at * 4 : ix % 9u ? at * 4 : INT16_MIN) || v[1] != (far ? at * 4 : -at * 4);
                }
                break;
            case 9: r.times++; r.held += (b[o] & 7u) == FG_WAIT_HELD; r.over += (b[o] & 7u) != 0u; break;
            case 10: r.queues++; break;
            case 3: r.flips++; break;
            case 2: r.fills += (b[o] & 7u) == 1u; break;
            case 6: {                               /* the frame the step belongs to, by the constant between the counts */
                uint32_t i = ix + (uint32_t)(int32_t)(int8_t)(uint8_t)(b[o + 1] - (uint8_t)tw_ahead - (uint8_t)ix), us = tr_t(b + o + 4);
                memcpy(&clk, b + o + 6, 4u);
                r.steps++;
                r.gaps += b[o] & 1u;
                r.late += (b[o] & 4u) != 0u;
                r.wrong += b[o + 3] == 0u;
                if (truth && i - tr_from - 9u < TR_MAX && i <= tr_ix)
                    r.wrong += !tr_near(us, (uint32_t)tw_true(i), 6u);
                if (!(b[o] & 1u) && was) r.wrong += !tr_near(clk - was, us, 6u);    /* the clock is the sum of the steps */
                was = clk;
                break; }
            case 7: {
                struct fg_world_block w;
                memcpy(&w, b + o + 16u + FG_WORLD_BACK, sizeof(w));
                r.around++;
                r.wrong += !fg_world_ok(&w) || (uint8_t)w.n != b[o + 1] || b[o + 16u] != 0u || b[o + 16u + 255u] != 255u;
                memcpy(&w.dt, b + o + 12, 4u);
                r.wrong += w.dt != tw_least;
                break; }
            default: {
                ix++; rel += (b[o + 2] | (uint32_t)b[o + 3] << 8) * 4u;
                assert((ix & 15u) == b[o + 1] >> 4);
                r.frames++;
                r.no_wait += tr_t(b + o + 4) == ~0u; r.no_sub += tr_t(b + o + 6) == ~0u;
                r.no_done += tr_t(b + o + 10) == ~0u; r.no_pass += tr_t(b + o + 16) == ~0u;
                r.no_rho += (b[o + 18] | b[o + 19] << 8) == 0xffff;
                r.kinds[b[o + 21] & 3u]++;
                if (truth && ix - tr_from - 1u < TR_MAX) {
                    const struct tr_true *f = &tr_f[ix - tr_from];
                    float rho = (float)((b[o + 18] | (uint32_t)b[o + 19] << 8) & 0x7fffu) / 4096.0f;
                    uint32_t k = b[o + 21] & 3u;
                    r.wrong += !tr_near(rel, f->rel, 3u);
                    r.wrong += tr_t(b + o + 4) != ~0u && !tr_near(tr_t(b + o + 4), f->wait, 3u);
                    r.wrong += tr_t(b + o + 6) != ~0u && !tr_near(tr_t(b + o + 6), f->sub, 3u);
                    r.wrong += tr_t(b + o + 10) != ~0u && !tr_near(tr_t(b + o + 10), f->done, 3u);
                    r.wrong += tr_t(b + o + 14) != ~0u && !tr_near(tr_t(b + o + 14), f->shown - f->rel, 3u);
                    r.wrong += tr_t(b + o + 16) != ~0u && !tr_near(tr_t(b + o + 16), f->pass, 9u);
                    r.wrong += k && (b[o + 18] | b[o + 19] << 8) != 0xffff && fabs((double)rho - fabs((double)f->rho)) > 3e-4;
                    r.wrong += k && k != (f->filled ? 3u : 1u);
                }
            } }
            o += len;
        }
        assert(o > 32u);
    }
    return r;
}

static struct tr_back tr_read(int truth) {
    struct tr_back r = tr_read_(truth);
    if (getenv("TRSHOW"))
        tr_show(&r);
    return r;
}
/* a disk that is full */
static uint32_t tr_full, tr_writes, tr_most;
static ssize_t tr_pwrite(int fd, const void *p, size_t n, off_t at) {
    tr_writes++;
    tr_most = n > tr_most ? (uint32_t)n : tr_most;
    assert(at + (off_t)n <= (off_t)(FG_TRACE_CHUNK * FG_TRACE_CHUNKS));
    if (tr_full == 1u) return -1;
    if (tr_full == 2u) return n > 100u ? pwrite(fd, p, 100u, at) : pwrite(fd, p, n / 2u, at);    /* only a part of it fits */
    return pwrite(fd, p, n, at);
}

/* The game's own step (vt/fg_world.h): in the file for every frame, with the right frame, and the clock follows from it. */
static void test_fg_world(void) {
    static struct fg_trace t;
    static const struct { uint32_t kind, want, say; } k[] = {
        { TW_AFTER, FG_CLOCK_AFTER, 1u }, { TW_BEFORE, FG_CLOCK_BEFORE, 1u }, { TW_SMOOTH3, FG_CLOCK_SMOOTH3, 1u }, { TW_EQUAL, FG_CLOCK_EQUAL, 1u },
        { TW_VBLANKS, FG_CLOCK_VBLANKS, 1u }, { TW_FLOOR, FG_CLOCK_AFTER, 1u }, { TW_HELD, FG_CLOCK_AFTER, 1u }, { TW_ODD, 0u, 1u } };
    struct fg_trace_set set = { { 1u, 3u, 1u, 4u, 8u, 0u }, 0u };
    struct tr_back r;
    char s[900];
    uint32_t i, j;
    const uint32_t seed = tr_seed;                  /* the tests behind this one go on with the numbers they always had */
    for (i = 0u; i < 3u * sizeof(k) / sizeof(k[0]); i++) {
        double lat = 0.0;
        const uint32_t kind = k[i % 8u].kind, long_ = i < 8u;
        unlink(tr_path);
        tr_reset(1000u + 77u * i, i & 1u ? 0xffffffffu - 9000000u : 5000000u, TR_CLOCK_NOISE, 3500.0);
        tw_kind = kind; tw_ahead = i % 3u ? 7000u + 41u * i : (uint32_t)-300; tw_torn = i & 2u && kind != TW_HELD ? 9u : 0u;
        tw_least = kind == TW_FLOOR ? 1.0f / 30.0f : 1.0f / 3000.0f;
        tr_play(NULL, 2e6, 12000.0, &set);
        tw_ms = 1234567.25; tw_n = tr_ix + tw_ahead - 2u;
        fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
        t.w.timer_va = TR_TIMER; t.w.floor_va = TR_FLOOR;
        tw_reads = tw_wins = 0u;
        for (j = 0u; j < (kind == TW_ODD ? 60u : 120u) && !t.w.kind; j++, lat += 1e6)
            tr_play(&t, 1e6, 12000.0, &set);
        if (long_) tr_play(&t, 400e6, 12000.0, &set);
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
        fg_trace_step_text(&t, s, sizeof(s));
        if (getenv("TRSHOW")) fprintf(stderr, "kind %u after %.0f s, %u reads for %u steps: %s\n", kind, lat / 1e6, tw_reads, t.w.seen, s);
        r = tr_read(1);
        assert(t.w.kind == k[i % 8u].want && (!t.w.kind || (t.w.side == 0 && t.w.off == tw_ahead)) && strstr(s, fg_world_name(k[i % 8u].want)) && strlen(s) < 490u);
        assert((kind == TW_ODD || lat <= 30e6) && (t.c.kind == FG_CLOCK_UNKNOWN || t.c.kind == FG_CLOCK_NONE));     /* RHO is all noise here */
        if (getenv("TRSHOW")) fprintf(stderr, "steps %u gaps %u around %u wrong %u\n", r.steps, r.gaps, r.around, r.wrong);
        assert(!r.wrong && !r.wrong_k && r.steps == t.w.seen && r.steps + t.w.lost + 3u >= r.frames && r.around == (long_ ? 2u : 1u) * FG_TRACE_AROUND);
        assert(r.gaps <= 3u + r.steps / 200u && t.w.lost <= 2u + r.steps / 200u);
        assert(tw_reads < 2u * t.w.seen + 40u);                                     /* so few reads */
        assert((t.w.torn > 0u) == (tw_torn != 0u) && (kind == TW_HELD ? !long_ || t.w.slow > 300u : kind == TW_ODD || t.w.slow <= 3u));
        fg_trace_json(&t, 1u, s, sizeof(s));
        assert(strstr(s, kind == TW_ODD ? "\"clock_from\":\"picture\"" : "\"clock_from\":\"step\"") && strstr(s, "\"step_side\":") && strlen(s) < 680u && s[strlen(s) - 1u] == '}');
    }
    /* The clock is written by another thread, any time up to tw_gap after the pad read. A name, when there is one, has to be
     * right, and so has the frame; and with much of it there is none. The steps in the file are right all the same. */
    for (i = 0u; i < 60u; i++) {
        static const uint32_t gap[6] = { 0u, 500u, 1500u, 3000u, 5000u, 8000u };
        static uint32_t named[6];
        unlink(tr_path);
        tr_reset(4000u + 131u * i, 5000000u, TR_CLOCK_NOISE, i / 6u & 1u ? 3500.0 : 1200.0);
        tw_kind = TW_LOOSE; tw_gap = gap[i % 6u]; tw_ahead = 900u + i; tw_torn = 0u; tw_least = 1.0f / 3000.0f;
        tr_play(NULL, 2e6, 12000.0, &set);
        tw_ms = 1234567.25; tw_n = tr_ix + tw_ahead - 2u;
        fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
        t.w.timer_va = TR_TIMER; t.w.floor_va = TR_FLOOR;
        for (j = 0u; j < 90u; j++) {
            tr_play(&t, 1e6, 12000.0, &set);
            assert(!t.w.kind || (fg_clock_family(t.w.kind) == 1u && t.w.side == 0 && t.w.off == tw_ahead && t.w.err < 0.3f * 1000.0f));
        }
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
        fg_trace_step_text(&t, s, sizeof(s));
        if (getenv("TRSHOW")) fprintf(stderr, "up to %u us: %s\n", tw_gap, s);
        r = tr_read(1);
        if (getenv("TRSHOW")) fprintf(stderr, "  written after a look had seen the pad read: %u of %u, so %.1f ms after it; %u wrong\n", r.late, r.steps, 12.0 * r.late / r.steps, r.wrong);
        assert(!r.wrong && !r.wrong_k && r.steps == t.w.seen && strlen(s) < 490u);
        assert(fabs(12000.0 * r.late / r.steps - (300.0 + tw_gap / 2.0)) < 400.0 + tw_gap / 6.0);  /* and how long after it, on average */
        named[i % 6u] += t.w.kind != 0u;
        assert(i < 54u || (i % 6u ? i % 6u < 3u || !named[i % 6u] : named[0] == 10u));
        if (tw_gap > 1000u) {
            fg_trace_json(&t, 1u, s, sizeof(s));
            assert(strstr(s, "\"clock_from\":\"picture\"") && strstr(s, "\"clock_id\":0,"));
        }
    }
    tw_gap = 0u;
    /* Written late, and the next frame asks for the pad a fixed time after that: "read before the pad, one frame on" fits to
     * the microsecond, and still it is not the frame of the step. So it is shown, and gets no name. */
    {
        static struct fg_world w;
        static struct fg_clock c;
        uint32_t at = 5000000u, was = 0u, ask;
        memset(&w, 0, sizeof(w)); memset(&c, 0, sizeof(c));
        for (i = 100u; i < 1000u; i++) {
            struct fg_world_block b = { at / 1000u, i + 50u, was / 1000u, 0.0f, 0u, 0.0f, 0.0f };
            uint32_t pad;
            ask = was + 12000u;
            pad = at - tr_rnd(5000u);
            fg_clock_pad(&c, i, pad, pad - ask, 1u);
            b.dt = (float)(at - was) * 1e-6f;
            fg_world_add(&w, &b, i);
            fg_world_frame(&w, &c, i);
            assert(fg_world_judge(&w) == 0u);
            was = at;
            at += 30000u + tr_rnd(8000u);
        }
        assert(w.best == FG_CLOCK_BEFORE && w.side == 1 && w.err < 5.0f && w.next > 500.0f && w.cnt > 800u);
    }
    /* the constant between the two counts changes (a menu without pad reads); the block cannot be read; it is not there */
    unlink(tr_path);
    tr_reset(1000u, 5000000u, FG_CLOCK_AFTER, 3500.0);
    tw_kind = TW_AFTER; tw_ahead = 50u; tw_torn = 0u; tw_least = 1.0f / 3000.0f;
    tr_play(NULL, 2e6, 12000.0, &set);
    tw_n = tr_ix + tw_ahead - 2u;
    fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
    t.w.timer_va = TR_TIMER;
    tr_play(&t, 60e6, 12000.0, &set);
    assert(t.w.kind == FG_CLOCK_AFTER && t.w.off == 50u);
    tw_ahead = 170u;                                /* tw_go makes up the frames nobody read the pad for */
    tr_play(&t, 60e6, 12000.0, &set);
    assert(t.w.kind == FG_CLOCK_AFTER && t.w.off == 170u && t.w.side == 0 && t.w.cnt > 1000u && t.w.cnt < 1900u);
    i = t.w.seen;
    t.w.timer_va = 0ull;
    tr_play(&t, 5e6, 12000.0, &set);
    assert(t.w.seen == i && t.w.kind == FG_CLOCK_AFTER);
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    /* nonsense in the block */
    fg_trace_begin(&t, tr_path, 1u, 1u, 0u);
    t.w.timer_va = TR_TIMER;
    for (i = 0u; i < 60000u; i++) {
        uint32_t *w = (uint32_t *)(void *)&tw_now;
        struct fg_world_block keep = tw_now;
        tr_ix++; tr_jit.j.ix = tr_ix;
        if (tr_ix - tr_from + 9u > TR_MAX) break;
        tr_f[tr_ix - tr_from].rel = tr_jit.j.rel_us[tr_ix % FG_JIT_RING] = (uint32_t)(5000000u + i * 33000u);
        tr_now = 6000000.0 + i * 33000.0; tr_rel = tr_now + 33000.0;
        tw_n = tr_ix + tw_ahead;
        for (j = tr_rnd(3u); j; j--) w[tr_rnd(7u)] = tr_rnd(2u) ? tr_seed : tr_rnd(2000u);
        fg_trace_look(&t, tr_rd, 1u, TR_CTX, FG_SH_DESC_SHIFT, &set, i * 33u);
        if (tr_rnd(9u)) tw_now = keep;
    }
    fg_trace_end(&t, i * 33u);
    assert(fg_trace_step_text(&t, s, sizeof(s)) < 490);
    r = tr_read_(0);
    assert(t.w.torn > 1000u && t.w.err == t.w.err && r.pieces);
    tw_kind = 0u;
    tr_seed = seed;
}

static void test_fg_trace_file(void) {
    static struct fg_trace t;
    struct fg_trace_set set = { { 1u, 3u, 1u, 4u, 7u, 7u }, 0u }, set2 = set;
    struct tr_back r;
    uint32_t i, k, seq, most;
    struct stat st;
    set2.v[1] = 1u;
    fg_trace_pwrite = tr_pwrite;

    /* ten minutes, looked at every 12 ms, across the end of a 32-bit clock: every frame, with everything, and right */
    unlink(tr_path);
    tr_reset(500u, 0xffffffffu - 200000000u, FG_CLOCK_AFTER, 3500.0);
    fg_trace_begin(&t, tr_path, 1u, 1000u, (unsigned long)(tr_now / 1000.0));
    tr_reads = 0u;
    tr_play(&t, 600e6, 12000.0, &set);
    assert(tr_reads < 600u * 245u);                             /* so many reads per second */
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    r = tr_read(1);
    assert(!r.wrong && !r.wrong_k && !r.lost && !t.lost && r.frames == t.frames && tr_ix - tr_from - r.frames <= 1u);
    assert(!r.no_wait && r.no_sub == 0u && r.no_done <= 4u && r.no_pass <= 6u && r.no_rho <= 4u && r.kinds[0] <= 4u && r.kinds[3] > 1000u);
    if (getenv("TRSHOW")) fprintf(stderr, "K %u of %u, %u with a vector, %u wrong; %u B/s; %u reads/s\n", r.sticks, r.frames, r.turns, r.wrong_k, r.size / 600u, tr_reads / 600u);
    /* the stick of every frame of the turns and of a while after them, and only of those (a third of the time, plus 20 of 900) */
    assert(!r.wrong_k && r.sticks > r.frames * 345u / 1000u && r.sticks < r.frames * 365u / 1000u && r.turns + 8u >= r.sticks);
    assert(r.fills == r.kinds[3] && r.flips + 5u + r.pieces * 2u >= (uint32_t)(600e6 / FG_JIT_VBLANK_US) && !r.why[FG_TRACE_M_FLIPS]);
    assert(r.size / 600u < 2097152u / 1800u && r.pieces == t.seq && r.why[FG_TRACE_M_TIME] >= 10u);     /* 30 minutes fit */
    assert(t.c.kind == FG_CLOCK_AFTER && t.state == FG_TRACE_OFF && tr_most <= FG_TRACE_PIECE + 100u && tr_writes < 600u);

    /* looks that come too late: single values go first, then whole frames, and the file says so */
    tr_reset(9000u, 5000000u, FG_CLOCK_AFTER, 3500.0);
    unlink(tr_path);
    fg_trace_begin(&t, tr_path, 1u, 1000u, (unsigned long)(tr_now / 1000.0));
    tr_play(&t, 5e6, 12000.0, &set);
    tr_play(NULL, 120000.0, 1000.0, &set);
    tr_play(&t, 5e6, 12000.0, &set);
    fg_trace_save(&t, 0u);
    r = tr_read(1);
    assert(!r.wrong && !r.wrong_k && !r.lost && r.no_wait >= 2u && r.no_wait <= 4u);
    k = tr_ix;
    tr_play(NULL, 1e6, 1000.0, &set);
    k = tr_ix - k;                                              /* frames in that second */
    tr_play(&t, 5e6, 12000.0, &set);
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    r = tr_read(1);
    assert(!r.wrong && !r.wrong_k && r.lost == t.lost && r.lost + 8u >= k && r.lost <= k && r.why[FG_TRACE_M_LOST] == 1u && r.why[FG_TRACE_M_FLIPS] == 1u);
    assert(r.frames + r.lost + 1u >= tr_ix - tr_from);
    for (i = 0u; i < 60u; i++) {                                /* looks at any time */
        tr_play(&t, 1e5, 12000.0, &set);
        if (!t.active) fg_trace_begin(&t, tr_path, 1u, 2000u, (unsigned long)(tr_now / 1000.0));
        tr_play(NULL, tr_rnd(400u) * 1000.0, 1000.0, &set);
    }
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    r = tr_read(1);
    assert(!r.wrong && !r.wrong_k && r.lost > 20u);

    /* a pause: the pad is not read for a while, then goes on */
    tr_rel += 3e6;
    fg_trace_begin(&t, tr_path, 1u, 3000u, (unsigned long)(tr_now / 1000.0));
    tr_play(&t, 5e6, 12000.0, &set2);
    tr_play(&t, 1e6, 12000.0, &set);                            /* and another mode */
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    r = tr_read(1);
    assert(!r.wrong && !r.wrong_k && r.why[FG_TRACE_M_PAUSE] >= 1u && r.sets >= 4u);

    /* the limit: an hour and a half. The file never gets bigger, and the newest pieces are the ones that stay */
    seq = t.seq;
    tr_reset(40000u, 77u, FG_CLOCK_EQUAL, 5000.0);
    fg_trace_begin(&t, tr_path, 1u, 4000u, (unsigned long)(tr_now / 1000.0));
    assert(t.seq == seq);                                       /* goes on behind what is there */
    for (i = 0u, most = 0u; i < 45u; i++) {
        tr_play(&t, 120e6, 12000.0, &set);
        assert(stat(tr_path, &st) == 0 && st.st_size <= 2097152);
        most = (uint32_t)st.st_size;
        if (i == 2u) { r = tr_read(0); assert(r.first == 1u && r.last + 1u >= t.seq); }     /* nothing older was lost so far */
    }
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    r = tr_read(1);
    assert(most > 2097000u && r.pieces == 64u && r.last == t.seq && r.first == t.seq - 63u && !r.wrong && !r.lost && t.seq > 130u);
    assert(r.frames > 30u * 60u * 30u && t.c.kind == FG_CLOCK_EQUAL);       /* half an hour is always there */

    /* the disk is full, then has room again: the looks go on, nothing that still fits in memory is missing */
    for (k = 1u; k <= 2u; k++) {
        unlink(tr_path);
        tr_reset(100u, 1000u, FG_CLOCK_AFTER, 3500.0);
        fg_trace_begin(&t, tr_path, 1u, 5000u, (unsigned long)(tr_now / 1000.0));
        tr_play(&t, 6e6, 12000.0, &set);
        tr_full = k;
        tr_play(&t, 12e6, 12000.0, &set);
        assert(t.state == FG_TRACE_NO_DISK && t.errors >= 2u && t.errors <= 4u && t.active);
        i = t.errors;
        tr_full = 0u;
        tr_play(&t, 6e6, 12000.0, &set);
        assert(t.state == FG_TRACE_RUN && t.errors == i);
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
        r = tr_read(1);
        assert(!r.wrong && !r.wrong_k && !r.lost && tr_ix - tr_from - r.frames <= 1u);
        /* for so long that pieces are lost: the reader sees which */
        fg_trace_begin(&t, tr_path, 1u, 6000u, (unsigned long)(tr_now / 1000.0));
        tr_full = k;
        tr_play(&t, 100e6, 12000.0, &set);
        tr_full = 0u;
        tr_play(&t, 60e6, 12000.0, &set);
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
        assert(t.state == FG_TRACE_OFF && t.errors);
    }
    unlink(tr_path);                                            /* no such directory: measures, writes nothing */
    fg_trace_begin(&t, "/nonexistent/dir/trace.bin", 1u, 1u, (unsigned long)(tr_now / 1000.0));
    tr_play(&t, 60e6, 12000.0, &set);
    assert(t.state == FG_TRACE_NO_DISK && t.bytes == 0u && t.c.n > 100u);
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));

    /* the game closes at any moment: every read fails from there on, and what was seen is on the disk */
    for (i = 0u; i < 40u; i++) {
        unlink(tr_path);
        tr_reset(100u, 1000u, FG_CLOCK_AFTER, 3500.0);
        fg_trace_begin(&t, tr_path, 1u, 5000u, (unsigned long)(tr_now / 1000.0));
        tr_play(&t, 3e6 + i * 7000.0, 12000.0, &set);
        for (k = 1u; k < 5u; k++) {
            tr_fail = k;
            fg_trace_look(&t, tr_rd, 1u, TR_CTX, FG_SH_DESC_SHIFT, &set, (unsigned long)(tr_now / 1000.0));
            tr_fail = 0u;
        }
        assert(t.bad >= 2u && t.active);
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
        r = tr_read(1);
        assert(!r.wrong && !r.wrong_k && !r.lost && tr_ix - tr_from - r.frames <= 1u);
    }
    /* another game under the same daemon: the counters go back */
    unlink(tr_path);
    tr_reset(70000u, 1000u, FG_CLOCK_AFTER, 3500.0);
    fg_trace_begin(&t, tr_path, 1u, 5000u, (unsigned long)(tr_now / 1000.0));
    tr_play(&t, 3e6, 12000.0, &set);
    tr_reset(5u, 1000u, FG_CLOCK_AFTER, 3500.0);
    tr_play(&t, 3e6, 12000.0, &set);
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    r = tr_read(0);
    assert(r.why[FG_TRACE_M_AGAIN] == 1u && !r.lost && r.frames > 150u);
    /* a file of something else, or cut short */
    {
        FILE *f = fopen(tr_path, "wb");
        for (i = 0u; i < 100000u; i++) fputc((int)tr_rnd(256u), f);
        fclose(f);
        fg_trace_begin(&t, tr_path, 1u, 1u, 0u);
        assert(t.seq == 0u);
        tr_play(&t, 3e6, 12000.0, &set);
        fg_trace_end(&t, 9u);
    }
    /* anything at all in the memory of the game */
    unlink(tr_path);
    fg_trace_begin(&t, tr_path, 1u, 1u, 0u);
    for (i = 0u; i < 200000u; i++) {
        uint32_t *w = (uint32_t *)(void *)&tr_jit;
        for (k = tr_rnd(6u); k; k--) w[tr_rnd(sizeof(tr_jit) / 4u)] = tr_rnd(3u) ? tr_rnd(40u) : tr_seed;
        if (tr_rnd(2u)) tr_jit.j.ix += tr_rnd(3u);
        if (tr_rnd(2u)) tr_jit.j.done_ix = tr_jit.j.ix - tr_rnd(12u);
        for (k = 0u; k < 4u; k++) if (tr_rnd(3u) == 0u) { tr_jit.j.slot_ix[k] = tr_jit.j.ix - tr_rnd(9u); tr_jit.j.slot_sub_us[k] = tr_jit.j.rel_us[tr_rnd(8u)] + tr_rnd(90000u); }
        w = (uint32_t *)(void *)tr_tab;
        w[tr_rnd(76u)] = tr_rnd(2u) ? tr_seed : tr_rnd(4u) | 1u << 22;
        tr_ctx.pending_seq += tr_rnd(4u); tr_ctx.gpu_done_seq = tr_ctx.pending_seq - tr_rnd(2u);
        if (tr_rnd(500u) == 0u) tr_ctx.pending_seq = tr_seed;
        tr_ctx.flip_st_raw[0] += tr_rnd(3u); tr_ctx.flip_st_raw[1] += tr_rnd(4u) * 16683u + tr_rnd(20u); tr_ctx.flip_st_raw[7] = tr_rnd(17u);
        if (tr_rnd(300u) == 0u) tr_ctx.flip_st_raw[1] = tr_seed;
        fg_trace_look(&t, tr_rd, 1u, TR_CTX, tr_rnd(2u) ? FG_SH_DESC_SHIFT : FG_SH_DESC_SHIFT, tr_rnd(50u) ? &set : &set2, i * 12u);
    }
    fg_trace_end(&t, i * 12u);
    r = tr_read(0);
    assert(r.pieces && r.size <= 2097152u);
    fg_trace_pwrite = pwrite;
    unlink(tr_path);
}

static void test_fg_clock_kinds(void) {
    static struct fg_trace t;
    struct fg_trace_set set = { { 1u, 3u, 1u, 4u, 7u, 7u }, 0u };
    static const uint8_t kinds[] = { FG_CLOCK_AFTER, FG_CLOCK_BEFORE, FG_CLOCK_SMOOTH3, FG_CLOCK_SMOOTH5, FG_CLOCK_EQUAL, FG_CLOCK_LATE, FG_CLOCK_NONE };
    char line[900], js[704];
    uint32_t i, k, n;
    struct fg_clock c;
    for (k = 0u; k <= 60u; k++) {
        float x = 0.3f + 0.05f * (float)k;
        assert(fabs((double)fg_clock_ln(x) - log((double)x)) < 2e-3);
    }
    for (i = 0u; i < 3u * sizeof(kinds); i++) {                 /* every clock is recognised from what the trace sees */
        k = kinds[i % sizeof(kinds)];
        unlink(tr_path);
        tr_reset(100u, 0xfff00000u, k, 5000.0);
        fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
        tr_play(&t, 180e6, 12000.0, &set);
        assert(fg_clock_family(t.c.kind) == fg_clock_family(k) && (k == FG_CLOCK_NONE || t.c.sure >= FG_CLOCK_SURE));
        n = (uint32_t)fg_trace_text(&t, line, sizeof(line));
        assert(n < 700u && strstr(line, fg_clock_name[t.c.kind]) && !strstr(line, "nan") && !strstr(line, "inf"));
        n = (uint32_t)fg_trace_json(&t, 1u, js, sizeof(js));
        assert(n < 380u && strstr(js, "\"state\":2") && strstr(js, "\"what\":\"running\""));
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
        assert(t.c.kind && fg_trace_json(&t, 1u, js, sizeof(js)) > 0 && strstr(js, "\"state\":1") && fg_trace_json(&t, 0u, js, sizeof(js)) > 0 && strstr(js, "\"state\":0"));
    }
    for (i = 0u; i < 6u; i++) {                                 /* even frames say nothing */
        tr_reset(100u, 1000u, FG_CLOCK_EQUAL, 60.0);
        fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
        tr_play(&t, 100e6, 12000.0, &set);
        assert(t.c.kind == FG_CLOCK_UNKNOWN && t.c.seen > 2000u);
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    }
    /* A game that moves by something else, or a RHO that has nothing to do with it: no name, not even for a while. Each of
     * them had one, with 5 to 20 standard errors, before the last three rules of fg_clock_judge() were there. */
    for (i = 0u; i < 20u; i++) {
        static const uint8_t other[] = { TR_CLOCK_VBLANKS, TR_CLOCK_FLIP, TR_CLOCK_NOISE, TR_CLOCK_NOISE_SMALL, TR_CLOCK_VBLANKS };
        tr_noise = i % 5u == 4u ? 0.1 : 0.03;
        tr_reset(100u, 0xfff00000u, other[i % 5u], i < 10u ? 5000.0 : 8000.0);
        fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
        for (k = 0u; k < 24u; k++) {
            tr_play(&t, 10e6, 12000.0, &set);
            assert(t.c.kind == FG_CLOCK_UNKNOWN || t.c.kind == FG_CLOCK_NONE);
        }
        assert(t.c.n > 700u && t.c.calms > 200u);               /* it had all it needs (both halve at 1500) */
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    }
    /* so much noise that the right one cannot be told: no name either; and none as long as nobody knows how much there is */
    for (i = 0u; i < 4u; i++) {
        tr_noise = i & 1u ? 0.03 : 0.25;
        tr_reset(100u, 1000u, i < 2u ? FG_CLOCK_AFTER : FG_CLOCK_EQUAL, 5000.0);
        fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
        tr_play(&t, i & 1u ? 15e6 : 180e6, 12000.0, &set);      /* 15 s: before the first calm stretch */
        assert(i & 1u ? t.c.kind == FG_CLOCK_UNKNOWN && t.c.n > 300u && t.c.calms < FG_CLOCK_EVENS : t.c.kind == FG_CLOCK_NONE);
        fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    }
    tr_noise = 0.03;
    /* frames so nearly even that whole vblanks are always two: that is the same as equal steps, so neither is said */
    tr_reset(100u, 1000u, FG_CLOCK_EQUAL, 3000.0);
    fg_trace_begin(&t, tr_path, 1u, 1u, (unsigned long)(tr_now / 1000.0));
    tr_play(&t, 180e6, 12000.0, &set);
    assert(t.c.kind == FG_CLOCK_UNKNOWN && t.c.n > 300u && fg_clock_linked(&t.c));
    fg_trace_end(&t, (unsigned long)(tr_now / 1000.0));
    /* the longest answer for the page there can be */
    memset(&t, 0, sizeof(t));
    t.state = t.active = FG_TRACE_NO_DISK; t.bytes = 2097152u; t.frames = t.lost = t.errors = t.c.n = t.c.seen = ~0u; t.c.kind = FG_CLOCK_SMOOTH3_BEFORE; t.c.sure = 99.0f;
    assert(fg_trace_json(&t, 1u, js, sizeof(js)) < (int)sizeof(js));
    t.w.kind = t.w.best = FG_CLOCK_SMOOTH3_BEFORE; t.w.cnt = t.w.seen = t.w.slow = t.w.lost = t.w.torn = ~0u; t.w.side = -2; t.w.err = t.w.next = FG_WORLD_CLIP;
    assert(fg_trace_json(&t, 1u, js, sizeof(js)) < (int)sizeof(js) - 64 && fg_trace_step_text(&t, line, sizeof(line)) < 490);
    /* without our wait only the clocks behind it are not known; nothing is reckoned across a gap */
    memset(&c, 0, sizeof(c));
    for (i = 10u; i < 30u; i++) fg_clock_pad(&c, i, i * 33000u, 1000u, i != 20u);
    assert(fg_clock_step(&c, FG_CLOCK_AFTER, 20u) == 33000.0f && fg_clock_step(&c, FG_CLOCK_BEFORE, 20u) == 0.0f && fg_clock_step(&c, FG_CLOCK_BEFORE, 21u) == 0.0f &&
           fg_clock_step(&c, FG_CLOCK_BEFORE, 22u) == 33000.0f && fg_clock_step(&c, FG_CLOCK_SMOOTH5_BEFORE, 25u) == 0.0f && fg_clock_step(&c, FG_CLOCK_SMOOTH5, 25u) == 33000.0f);
    assert(fg_clock_step(&c, FG_CLOCK_AFTER, 10u) == 0.0f && fg_clock_step(&c, FG_CLOCK_AFTER, 11u) == 33000.0f && fg_clock_step(&c, FG_CLOCK_LATE, 11u) == 0.0f);
    fg_clock_pad(&c, 31u, 31u * 33000u, 0u, 1u);
    assert(fg_clock_step(&c, FG_CLOCK_AFTER, 31u) == 0.0f && c.have == 1u);
    unlink(tr_path);
}

/* The way through vt_bridge.c: live, off by default, only reads. */
extern const char *vt_bridge_test_trace;
static int fd_trace_has(const char *what) {
    static char js[704];
    int n = vt_bridge_trace_json(js, sizeof(js));
    return n > 0 && n < (int)sizeof(js) && strstr(js, what) != NULL;
}
static uint32_t fd_trace_size(void) { struct stat st; return stat(tr_path, &st) == 0 ? (uint32_t)st.st_size : 0u; }
#endif
