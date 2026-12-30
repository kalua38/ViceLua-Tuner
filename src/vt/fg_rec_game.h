/* fg_rec_game.h -- fg_record=1: what is written down of the game, from what every look of fg_trace.h reads anyway and some 120 small reads a second more. Only reads.
 *
 * Once a second: the counters (struct fg2_second), the queues, a few numbers of the small pass. Every frame: when the upscaler was recorded and how many steps the
 * GPU has done. Every generated image: what the small pass said of it. Five times a second: where the camera stands. And of the last ten seconds every look, in
 * memory only: they go to the file when he marks a moment. */
#ifndef FG_REC_GAME_H
#define FG_REC_GAME_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "fg_queue.h"
#include "fg_rec.h"
#include "fg_trace.h"

#define FG2_DETAIL     1024u                    /* looks: more than ten seconds of them */
#define FG2_DETAIL_MS  10000u
#define FG2_PLACE_MS   200u
#define FG2_FRAMES_RVA 0x0dbe49d0u              /* the camera's published frames, as vt_fov.h has them (01.003.001); deduced, so it has to check itself */
#define FG2_ROWS       0x1c0u
#define FG2_DEGREES    0x6d8u
#define FG2_HOUR_RVA   0x0dc08d60u              /* hour, minute, second; deduced, perhaps up to 0xb0 further */
#define FG2_SKY_RVA    0x0d6b2750u              /* weather: from, to, share */
#define FG2_HINTS      0x8fe900u                /* behind the mask of a pass: reach of the reticle, the six tries for the ground of the map (fg_inter_pre.s) */

struct fg2_frame { uint16_t execs, ix; uint32_t exec_us, eop; } __attribute__((packed));       /* the newest pad read then; both times on the clock of the pad reads */
struct fg2_image { uint16_t seq, rho; uint8_t how, used, more, all; uint32_t reticle[2], text, tell[4]; } __attribute__((packed));     /* text: the corner of the box of the subtitles, word 0xa8; tell: 0x170 to 0x17c as they are */
struct fg2_place { uint32_t at_ms; float at[3]; int16_t to[3]; uint16_t deg; } __attribute__((packed));          /* metres; where it looks * 32767; degrees * 100 */
struct fg2_detail { uint32_t at_ms, eop, buttons; uint16_t ix, execs, done_ix, seq, flips; uint8_t held, look_ms; } __attribute__((packed));
struct fg2_second {
    uint32_t ix, pad_us, execs, dcb, sf, pads, flips, seq, made, skipped;          /* counters, not differences */
    uint16_t fps_x100, height;
    uint8_t  world, copies, copies_state, shaders, masks, trial, queue, pace, focus, how;        /* how: 1 fast looks, 2 protected copy, 4 generation in the game */
    uint8_t  hour[3], sky_ok;
    uint32_t sky[3];
    /* our own price since the last one: looks, reads for the recording and their bytes, us in all and the longest, longest gap between two looks (ms) */
    uint16_t looks, reads; uint32_t bytes; uint32_t us; uint16_t worst_us, gap_ms;
    uint32_t file, lost;
} __attribute__((packed));
_Static_assert(sizeof(struct fg2_frame) == 12u && sizeof(struct fg2_image) == 36u && sizeof(struct fg2_place) == 24u && sizeof(struct fg2_detail) == 24u && sizeof(struct fg2_second) == 94u, "the file");

typedef int (*fg2_rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
struct fg2 {
    struct fg2_frame f[80]; uint32_t fn, execs, eop_ix;
    struct fg2_image i[80]; uint32_t in, iseq;
    struct fg2_place p[12]; uint32_t pn;
    struct fg2_detail d[FG2_DETAIL]; uint32_t dn;
    unsigned long f_ms, i_ms, p_ms, place_ms, hunt_ms, look_ms;
    uint32_t place_at, place_ok, hour_at, hour_ok, hour_was;     /* place_at, hour_at: how much further than said, plus one */
    float    deg;
    uint64_t mask;                              /* of the newest pass */
    struct fg_q_look q; uint32_t q_have; unsigned long q_ms;
    uint32_t btn_ix, btn;
    uint32_t pad_ix, pad_us;
    /* the price */
    fg2_rd   rd;
    uint32_t pid, reads, bytes, looks, us, worst_us, gap_ms;
};
static inline int fg2_read(struct fg2 *g, uint64_t a, void *o, uint32_t n) {
    g->reads++; g->bytes += n;
    memset(o, 0, n);                            /* a read may say it is fine and copy nothing */
    return g->rd(g->pid, a, (uint8_t *)o, n) == 0;
}
static inline uint16_t fg2_16(uint32_t v) { return (uint16_t)(v < 65535u ? v : 65535u); }

/* ---- where the camera stands ---- */
static inline int fg2_unit(const float *r) { const float s = r[0] * r[0] + r[1] * r[1] + r[2] * r[2]; return s > 0.98f && s < 1.02f; }
static inline int fg2_across(const float *a, const float *b) { const float s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; return s > -0.02f && s < 0.02f; }
static inline int fg2_is_place(const float m[16]) {             /* right, up, back and the place */
    uint32_t k;
    for (k = 0u; k < 16u; k++) if (!(m[k] > -1e6f && m[k] < 1e6f)) return 0;
    return fg2_unit(m) && fg2_unit(m + 4) && fg2_unit(m + 8) && fg2_across(m, m + 4) && fg2_across(m, m + 8) && fg2_across(m + 4, m + 8) &&
           m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f && m[15] == 1.0f && (m[12] != 0.0f || m[13] != 0.0f || m[14] != 0.0f);
}
static inline void fg2_where(struct fg2 *g, uint64_t base, struct fr *r, unsigned long now) {
    float m[16];
    uint32_t k;
    if (now - g->place_ms < FG2_PLACE_MS) return;
    g->place_ms = now;
    if (!g->place_at) {                         /* once in five seconds until it is found */
        uint8_t w[64u + 0xc0u];
        if (g->hunt_ms && now - g->hunt_ms < 5000u) return;
        g->hunt_ms = now ? now : 1u;
        if (!fg2_read(g, base + FG2_FRAMES_RVA + FG2_ROWS, w, sizeof(w))) return;
        for (k = 0u; k <= 0xc0u && !g->place_at; k += 16u) { memcpy(m, w + k, sizeof(m)); if (fg2_is_place(m)) g->place_at = k + 1u; }
        if (!g->place_at) return;
    }
    if (!fg2_read(g, base + FG2_FRAMES_RVA + FG2_ROWS + g->place_at - 1u, m, sizeof(m)) || !fg2_is_place(m)) {
        if (++g->place_ok >= 25u) g->place_at = g->place_ok = 0u;        /* five seconds of nonsense: look again */
        return;
    }
    g->place_ok = 0u;
    if (g->pn < 12u) {
        struct fg2_place *p = &g->p[g->pn++];
        p->at_ms = (uint32_t)(now - r->begin_ms);
        for (k = 0u; k < 3u; k++) { p->at[k] = m[12u + k]; p->to[k] = (int16_t)(-m[8u + k] * 32000.0f); }
        p->deg = (uint16_t)(g->deg * 100.0f);
    }
}

/* ---- what is waiting goes to the file ---- */
static inline void fg2_flush(struct fg2 *g, struct fr *r, unsigned long now) {
    if (g->fn) fr_put(r, FR_T_FRAMES, g->f, g->fn * (uint32_t)sizeof(g->f[0]), now, now);
    if (g->in) fr_put(r, FR_T_IMAGE, g->i, g->in * (uint32_t)sizeof(g->i[0]), now, now);
    if (g->pn) fr_put(r, FR_T_PLACE, g->p, g->pn * (uint32_t)sizeof(g->p[0]), now, now);
    g->fn = g->in = g->pn = 0u;
}

/* ---- every look that was good ---- */
static inline void fg2_look(struct fg2 *g, struct fr *r, const struct fg_trace *t, const struct fg_trace_more *m, uint64_t base, uint64_t buttons_va, unsigned long now) {
    const struct fg_rt_ctx *c = &m->ctx;
    const struct fg_held_slot *h = &m->pace.held_q[(m->pace.held_tail - 1u) & 3u];
    struct fg2_detail *d;
    uint32_t k, eop = 0u;
    /* each upscaler, with the pad read that was the newest one then */
    if (c->exec_count != g->execs) {
        if (g->fn < 80u) g->f[g->fn++] = (struct fg2_frame){ (uint16_t)c->exec_count, (uint16_t)t->ix, (uint32_t)c->last_exec_us, m->pace_ix ? h->eop_val : 0u };
        g->execs = c->exec_count;
    }
    for (k = 0u; k < m->tabs; k++) {
        const uint32_t *w = m->tab[k];          /* w[n]: 0x40 + 4 n */
        struct fg2_image i;
        uint32_t v = w[21] & 0x7fffffffu;
        float rho;
        memcpy(&rho, &v, 4u);
        i.seq = (uint16_t)m->tab_seq[k];
        i.rho = (uint16_t)((rho < 7.0f ? (uint32_t)(rho * 4096.0f) : 0x7fffu) | (w[21] >> 31) << 15);
        i.how = (uint8_t)w[18]; i.used = (uint8_t)w[33]; i.more = (uint8_t)w[34]; i.all = (uint8_t)m->tab_all[k];
        i.reticle[0] = w[30]; i.reticle[1] = w[31];
        i.text = w[26];
        memset(i.tell, 0, sizeof(i.tell));
        if (m->tab_all[k]) {
            memcpy(i.tell, w + 76, sizeof(i.tell));
            memcpy(&g->mask, w + 72, 8u);
        }
        if (g->in < 80u) g->i[g->in++] = i;
        g->iseq = m->tab_seq[k];
    }
    if (t->ix != g->btn_ix) {                   /* the game has read the pad again */
        uint32_t b;
        g->btn_ix = t->ix;
        g->pad_ix = t->ix;
        g->pad_us = t->f[t->ix % FG_TRACE_HOLD].ix == t->ix ? t->f[t->ix % FG_TRACE_HOLD].rel : g->pad_us;
        if (buttons_va && fg2_read(g, buttons_va, &b, 4u)) g->btn = b;
        fg2_where(g, base, r, now);
    }
    if ((g->dn & 1u) && m->pace_ix && h->eop_va && !(h->eop_va & 3u)) (void)fg2_read(g, h->eop_va, &eop, 4u);      /* how far the GPU is right now; every second look, 0 in the others */
    d = &g->d[g->dn++ % FG2_DETAIL];
    *d = (struct fg2_detail){ (uint32_t)(now - r->begin_ms), eop, g->btn, (uint16_t)t->ix, (uint16_t)c->exec_count, (uint16_t)t->done_ix, (uint16_t)c->gpu_done_seq, (uint16_t)t->flips,
                              (uint8_t)(m->pace.held_tail - m->pace.held_head), (uint8_t)(g->look_ms && now - g->look_ms < 255u ? now - g->look_ms : 255u) };
    g->look_ms = now;
}

/* ---- once a second ---- */
static inline void fg2_queues(struct fg2 *g, struct fr *r, uint64_t table, unsigned long now) {
    struct fg_q_look l;
    struct { uint32_t ms; struct { uint8_t q, many; uint16_t n; } e[FG_Q_COUNT]; } o;
    uint32_t k, n = 0u;
    if (!table) { g->q_have = 0u; return; }
    g->reads += 2u; g->bytes += FG_Q_COUNT * FG_Q_ENTRY;
    if (!fg_q_read(g->rd, g->pid, table, &l)) { g->q_have = 0u; return; }
    if (g->q_have) {
        o.ms = (uint32_t)(now - g->q_ms);
        for (k = 0u; k < FG_Q_COUNT; k++) {
            const uint64_t d = l.subs[k] - g->q.subs[k];
            if (!d) continue;
            o.e[n].q = (uint8_t)(FG_Q_FIRST + k); o.e[n].many = d > 65535ull; o.e[n++].n = (uint16_t)(d < 65535ull ? d : 65535ull);
        }
        fr_put(r, FR_T_QUEUES, &o, 4u + n * 4u, now, now);
    }
    g->q = l; g->q_have = 1u; g->q_ms = now;
}
static inline int fg2_is_hour(const uint32_t h[3]) { return h[0] < 24u && h[1] < 60u && h[2] < 60u && (h[0] | h[1] | h[2]); }
/* The counters. The caller has filled in what only it knows. */
static inline void fg2_a_second(struct fg2 *g, struct fr *r, const struct fg_trace *t, const struct fg_trace_more *m, uint64_t base, uint64_t table, int ours, struct fg2_second *s, unsigned long now) {
    uint32_t w[(12u + 0xb0u) / 4u], k;
    float deg = 0.0f;
    fg2_flush(g, r, now);
    if (t->active) {
        const struct fg_rt_ctx *c = &m->ctx;
        s->ix = g->pad_ix; s->pad_us = g->pad_us;
        s->execs = c->exec_count; s->flips = t->flips; s->seq = c->gpu_done_seq; s->made = c->fg_flip_cnt; s->skipped = c->fg_skip_cnt;
        s->dcb = m->pace.dcb_calls; s->sf = m->pace.sf_calls; s->pads = m->pace.pad_calls;
    }
    if (ours) {                                 /* 01.003.001: the places are of that version */
        if (g->place_at && fg2_read(g, base + FG2_FRAMES_RVA + g->place_at - 1u + FG2_DEGREES, &deg, 4u) && deg >= 1.0f && deg <= 130.0f) g->deg = deg;
        if (fg2_read(g, base + FG2_HOUR_RVA, w, g->hour_at ? 12u + (g->hour_at - 1u) * 4u : (uint32_t)sizeof(w))) {
            if (!g->hour_at) {                  /* three numbers that can be a time, and a minute later they still are and have moved on */
                for (k = 0u; k + 3u <= sizeof(w) / 4u && !fg2_is_hour(w + k); k++) { }
                if (k + 3u <= sizeof(w) / 4u) { g->hour_at = k + 1u; g->hour_ok = 0u; g->hour_was = w[k] * 3600u + w[k + 1u] * 60u + w[k + 2u]; }
            } else {
                const uint32_t *h = w + g->hour_at - 1u, at = h[0] * 3600u + h[1] * 60u + h[2], on = (at + 86400u - g->hour_was) % 86400u;
                if (!fg2_is_hour(h) || on > 3600u) { g->hour_at = g->hour_ok = 0u; }
                else { g->hour_ok += on != 0u; g->hour_was = at; for (k = 0u; k < 3u; k++) s->hour[k] = (uint8_t)h[k]; if (g->hour_ok < 3u) memset(s->hour, 255, 3u); }
            }
        }
        if (!g->hour_at || g->hour_ok < 3u) memset(s->hour, 255, 3u);
        s->sky_ok = (uint8_t)fg2_read(g, base + FG2_SKY_RVA, s->sky, 12u);
    } else {
        memset(s->hour, 255, 3u);
    }
    fg2_queues(g, r, table, now);
    if (g->mask && t->active && g->iseq == m->ctx.gpu_done_seq) {
        struct { uint32_t seq, b[40]; } o;
        o.seq = g->iseq;
        if (fg2_read(g, g->mask + FG2_HINTS, o.b, sizeof(o.b))) fr_put(r, FR_T_MAP, &o, sizeof(o), now, now);
    }
    s->looks = fg2_16(g->looks); s->reads = fg2_16(g->reads); s->bytes = g->bytes; s->us = g->us; s->worst_us = fg2_16(g->worst_us); s->gap_ms = fg2_16(g->gap_ms);
    s->file = FR_GET(r->bytes); s->lost = r->lost;
    g->looks = g->reads = g->bytes = g->us = g->worst_us = g->gap_ms = 0u;
    fr_put(r, FR_T_SECOND, s, sizeof(*s), now, now);
}
/* The last ten seconds, look by look. */
static inline void fg2_details(struct fg2 *g, struct fr *r, unsigned long now) {
    uint32_t n = g->dn < FG2_DETAIL ? g->dn : FG2_DETAIL, k, m;
    static struct fg2_detail b[300];
    const uint32_t since = (uint32_t)(now - r->begin_ms);
    fg2_flush(g, r, now);
    for (k = g->dn - n, m = 0u; k != g->dn; k++) {
        const struct fg2_detail *d = &g->d[k % FG2_DETAIL];
        if (since - d->at_ms > FG2_DETAIL_MS) continue;
        b[m++] = *d;
        if (m == 300u) { fr_put(r, FR_T_DETAIL, b, sizeof(b), now, now); m = 0u; }
    }
    if (m) fr_put(r, FR_T_DETAIL, b, m * (uint32_t)sizeof(b[0]), now, now);
}
#endif
