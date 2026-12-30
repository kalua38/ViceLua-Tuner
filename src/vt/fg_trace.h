/* fg_trace.h -- fg_measure=1: writes down when every frame was read, drawn and shown, and finds the clock of the game
 * (fg_clock.h). Read-only and from outside, and nothing in the game ever waits for this. Only the times of the passes (G below)
 * come from the game itself: the runtime for 60 Hz writes them when it is asked to (fg/fg_lane.h, fg_queue.h).
 *
 * The runtime keeps rings of its own: the pad reads and the ends of the last 8 frames, the submits of the last 4, one
 * value each for our wait, the time to spare and the pass of the newest frame, and the last flip. A look (fg_trace_look)
 * every 12 ms sees all of that before it is written over, also at 60 real frames per second. It costs two or three reads
 * of a few hundred bytes. When the daemon was busy for longer, single values are missing ("not known"), and only after
 * more than 7 frames whole frames are; both can be seen in the file.
 *
 * The file is a ring of 64 pieces of 32 KiB, so 2 MiB at most, 25 to 30 minutes; the oldest piece is written over. Every
 * piece can be read on its own. What is not on the disk yet is 4 KiB or 5 s. tools/read_trace.py reads it. */
#ifndef FG_TRACE_H
#define FG_TRACE_H
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include "fg_clock.h"
#include "fg_lag.h"
#include "fg_runtime.h"
#include "fg_sched.h"
#include "fg_queue.h"
#include "fg_shkit.h"
#include "fg_world.h"

#define FG_TRACE_MAGIC    0x31525456u           /* "VTR1" */
#define FG_TRACE_CHUNK    32768u
#define FG_TRACE_CHUNKS   64u
#define FG_TRACE_PIECE    4096u                 /* written when so much is waiting, */
#define FG_TRACE_PIECE_MS 5000u                 /*   or something for so long */
#define FG_TRACE_EVERY_MS 12u                   /* between two looks: less than a vblank, so every flip is seen */
#define FG_TRACE_MARK_MS  20000u                /* a record with absolute times */
#define FG_TRACE_HOLD     16u                   /* frames kept until everything about them is known */
#define FG_TRACE_REST     20u                   /* frames: the camera comes to rest after the stick */
#define FG_TRACE_NONE     0xffffu               /* a time that is not known */
#define FG_TRACE_AROUND   6u                    /* frames whose surroundings are written too, */
#define FG_TRACE_AGAIN_MS 300000u               /*   and again after so long: the ring keeps half an hour */

/* The file. All little-endian, times in 4 us. A piece: struct fg_trace_head, then records, then a zero.
 * The high half of the first byte says what it is:
 *  1 F, 22 bytes, a frame. low half: 1 one pad read per frame, 2 which frame is which is certain, 4 the GPU sets the
 *      pace, 8 stepping aside. +1: 1 it was late, 2 a fill stood for its generated image; high half: index & 15.
 *      +2 pad read let through, after that of the frame before; then relative to it: +4 our wait before, +6 its last
 *      commands submitted, +8 how long they had waited for the pass before, +10 its pass measured, +12 time to spare
 *      then (signed, negative = late), +14 the real frame on screen as the runtime reckons (one vblank later when it was
 *      stretched), +16 its pass, +18 RHO * 4096 with the sign on top, +20 margin / 64 us, +21: 0-1 images: 0 none seen,
 *      1 one at 1/2, 2 two at 1/3 and 2/3, 3 one at 2/3; 4 with the history of the frame before, so the new shader;
 *      8 first image in buffer B
 *  2 P, 6 bytes, a pass that belongs to no frame. low half: 0 unknown, 1 a fill, 2 the second fill in a row; 8 buffer B.
 *      +1: 1 with history, 2 new shader. +2 what it took. +4 the frame it goes on from (low 16 bits)
 *  3 S, 4 bytes, a flip. low half: 0, 1 the game's buffers, 2 generated A, 3 generated B, 4 another. +1: flips since the
 *      last one << 4 | vblanks of 16683 us; +2 what is left, signed, 8 us; +3 flipArg & 255
 *  4 M, 28 bytes, absolute. low half: why (enum). +2 frames lost. +4 index and +8 pad read (us) the next F counts from,
 *      +12 flips and +16 time of the last one (us), +20 ms since the session began, +24 the same in s since 1970
 *  6 T, 10 bytes, the game's own step of a frame, as read when it was seen first (fg_world.h). low half: 1 frames are
 *      missing before it, 2 the game's smallest step is 8 ms or more, 4 an earlier look had the same pad read and still
 *      the block from before. +1 the game's number of the frame & 255, +2 the newest pad read then & 255, +3 ms since the
 *      look before (255: or more), +4 the step, +6 the game's clock in us (low 32 bits)
 *  7 W, 528 bytes, what lies around it, six frames in a row, at the start and every 5 minutes. +1 and +2 as in T, +4 where
 *      it begins (low 32 bits), +8 the game's smallest step and the float before it, +16 the 512 bytes from 256 before it
 *  5 C, 16 bytes, the settings: fg, mode, reflex, copy step at work, fg_shaders, shaders at work, fg_early + 2 * fg_even,
 *      atw, shadows, reflections, volumetric, bvh, lod, runtime (1 full, 2 60 Hz), 120 Hz. low half: ms of fg_follow.
 *      fg_even and fg_follow: what is at work at that moment, also when ViceTuner chose it (fg_tune=)
 * With Frame Generation off the records F go on, with nothing but the pad read, and so do the S: their flipArg says which
 * frame came to the screen, see fg_lag.h.
 *  8 K, 8 bytes, right behind its F, while the right stick is not at rest and FG_TRACE_REST frames more: what the thumb said
 *      and how the picture turned, to find out how the game makes a turn of the camera out of the stick. low half: 1 the stick
 *      is known, 2 the vector is, 4 it is that of the far things, as the pre-pass of the new shader found it, and not the one
 *      at (1600, 1000) of 3840x2160. +1, +2 the stick right and down (signed, 0 = centre) as the game read it for this frame,
 *      +4, +6 the vector, from this frame to the one before, 1/16 of a texel of the vector image, -32768 = none
 *  9 G, 18 bytes, the times of a pass (fg_queue.h), only from a runtime with fg_lane.h: every one over 6 ms, and one in eight of
 *      the others. low half: where it lost them (FG_WAIT_*). +1 the queue it went to, +2 how many steps the GPU was into the game's
 *      next frame when it was done, +4 sent (us, absolute), +8 before that, +10 held, +12 at work, +14 seen after its end
 * 10 Q, 120 bytes, about every 10 s: +1 the queue of our passes, +2 how many of them, +4 ms since the last one, then for each of
 *      the 56 queues 0x20..0x57 how much was sent to it (65535 = that or more) */
enum { FG_TRACE_F = 0x10, FG_TRACE_P = 0x20, FG_TRACE_S = 0x30, FG_TRACE_M = 0x40, FG_TRACE_C = 0x50, FG_TRACE_T = 0x60, FG_TRACE_W = 0x70, FG_TRACE_K = 0x80, FG_TRACE_G = 0x90, FG_TRACE_Q = 0xa0 };
enum { FG_TRACE_M_START = 0, FG_TRACE_M_PIECE, FG_TRACE_M_TIME, FG_TRACE_M_LOST, FG_TRACE_M_PAUSE, FG_TRACE_M_FLIPS, FG_TRACE_M_AGAIN };
struct fg_trace_head {
    uint32_t magic, seq, session, at_s;         /* seq from 1, never the same; session: when it began, s since 1970 */
    uint32_t build, f_len, every_ms, zero;
};
_Static_assert(sizeof(struct fg_trace_head) == 32u, "fg_trace_head");

enum fg_trace_state { FG_TRACE_OFF = 0, FG_TRACE_WAIT, FG_TRACE_RUN, FG_TRACE_NO_DISK };
static const char *const fg_trace_state_name[] = { "off", "waiting for the game", "running", "cannot write the file" };

/* struct fg_jit of the 60 Hz build has five words more than this side sees */
struct fg_trace_jit { struct fg_jit j; uint32_t back_b, direct, bias, owed, fill_cost; };
_Static_assert(offsetof(struct fg_trace_jit, back_b) == 432u && sizeof(struct fg_trace_jit) == 452u, "the end of struct fg_jit, see test_fg_sched.c");
#if FG_ONLY60
_Static_assert(0, "fg_trace.h is for the daemon");
#endif

struct fg_trace_set { uint8_t v[15], follow; }; /* record C without its first byte, and what goes into that */

struct fg_trace_frame {
    uint32_t ix, rel;
    uint16_t sleep, sub, gate, done, lag, pass, rho;
    int16_t  slack;
    uint8_t  margin, bits, bits1, image, got;   /* got: 1 its pass was found, or never will be */
    uint8_t  know;                              /* record K: 1 stick, 2 vector, 4 of the far things */
    int8_t   stick[2];
    int16_t  v[2];
};
/* What fg_record=1 (fg_rec.h) wants to know of a look. The looks read it anyway, and with it off nothing of this is touched. */
#define FG_TRACE_TAB ((FG_LANE_CPU - 0x40u + sizeof(struct fg_lane_cpu)) / 4u)
struct fg_trace;
struct fg_trace_state_at { uint32_t ix, us, flips, flip_us; uint8_t set[16]; };         /* where the reader of the file stands */
struct fg_trace_more {
    void (*tee)(const struct fg_trace *t, uint32_t from, uint32_t to, unsigned long now);   /* what goes to the disk goes there too */
    uint32_t teed;                              /* of this piece: so much of it did */
    struct fg_trace_state_at at;                /* and that is how things stood there */
    struct fg_rt_ctx ctx;                       /* of the newest look */
    struct fg_pace_ctl pace;                    /* of the newest pad read */
    uint32_t pace_ix, tabs, tab_seq[2], tab_all[2], tab[2][FG_TRACE_TAB];      /* the tables of the passes this look has seen, from 0x40 on; tab_all: also what lies behind 0xd8 */
};
struct fg_trace_pass { uint32_t seq; uint16_t rho; uint8_t kind, hist, b, far; int16_t v[2]; };
enum { FG_TP_NONE = 0, FG_TP_HALF, FG_TP_THIRD, FG_TP_TWO, FG_TP_FILL, FG_TP_FILL2 };

typedef int (*fg_trace_rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
struct fg_trace {
    uint32_t state, active;
    /* the file */
    const char *path;
    uint8_t  buf[FG_TRACE_CHUNK];
    uint32_t pos, saved;                        /* in this piece: filled, and of that on the disk */
    uint32_t seq, bytes;                        /* newest piece; size of the file */
    uint32_t session, build, errors;
    unsigned long begin_ms, save_ms, mark_ms;
    /* what was seen last */
    uint32_t have, ix, done_ix, seen_done, pass_us, every_ix, fill_cost, late;
    uint32_t flips, flip_us, read_seq, flip_have, shift;
    struct fg_trace_frame f[FG_TRACE_HOLD];
    uint32_t next, turn;                        /* first frame that is not written yet; records K to come */
    struct fg_trace_pass u[4];                  /* interpolations whose frame is not known yet */
    uint32_t un, odd, third;                    /* third: the last pass was the first of a stretched frame */
    uint32_t out_ix, out_us;                    /* where the reader of the file stands */
    uint32_t out_flips, out_flip_us;
    struct fg_trace_set set;
    /* counters for the status */
    uint32_t frames, lost, looks, bad, no_wait, no_pass, no_flip;
    struct fg_clock c;
    uint32_t clocks;                            /* set by the caller: the runtime writes the times of its passes */
    struct fg_waits waits;                      /* what they say */
    struct fg_world w;                          /* timer_va and floor_va: set by the caller, after fg_trace_begin */
    struct fg_lag *lag;                         /* set by the caller too, and what it is about now */
    struct fg_lag_what what;
    struct fg_trace_more *more;                 /* NULL: nobody records. Set by the caller, with fg_trace_tee_from */
};

static ssize_t (*fg_trace_pwrite)(int, const void *, size_t, off_t) = pwrite;     /* the tests fill the disk here */

/* ---- the file ---- */
static inline void fg_trace_stands(const struct fg_trace *t, struct fg_trace_state_at *a) {
    a->ix = t->out_ix; a->us = t->out_us; a->flips = t->out_flips; a->flip_us = t->out_flip_us;
    a->set[0] = (uint8_t)(FG_TRACE_C | (t->set.follow & 15u));
    memcpy(a->set + 1, t->set.v, sizeof(t->set.v));
}
static inline void fg_trace_tee_from(struct fg_trace *t, struct fg_trace_more *m) {      /* from here on, in the middle of a piece or not */
    t->more = m;
    m->teed = t->pos;
    fg_trace_stands(t, &m->at);
}
static inline void fg_trace_tee(struct fg_trace *t, unsigned long now) {
    if (!t->more || !t->seq || t->pos <= t->more->teed)
        return;
    t->more->tee(t, t->more->teed, t->pos, now);
    t->more->teed = t->pos;
    fg_trace_stands(t, &t->more->at);
}
static inline void fg_trace_save(struct fg_trace *t, unsigned long now) {
    uint32_t n = t->pos + 1u < FG_TRACE_CHUNK ? t->pos + 1u : t->pos;   /* the zero behind the last record goes too */
    off_t at = (off_t)((t->seq - 1u) % FG_TRACE_CHUNKS) * (off_t)FG_TRACE_CHUNK;
    int fd, ok = 0;
    fg_trace_tee(t, now);
    if (!t->seq || t->pos <= t->saved)
        return;
    t->save_ms = now;
    fd = open(t->path, O_RDWR | O_CREAT, 0666);
    if (fd >= 0) {
        ok = fg_trace_pwrite(fd, t->buf + t->saved, n - t->saved, at + (off_t)t->saved) == (ssize_t)(n - t->saved);
        ok = close(fd) == 0 && ok;
    }
    if (!ok) {                                  /* the same again in a while, with what came since */
        t->errors++;
        t->state = FG_TRACE_NO_DISK;
        return;
    }
    t->saved = t->pos;
    if ((uint32_t)at + n > t->bytes)
        t->bytes = (uint32_t)at + n;
    if (t->active)
        t->state = FG_TRACE_RUN;
}

/* Where the file goes on: behind its newest piece. */
static inline void fg_trace_find(struct fg_trace *t) {
    struct fg_trace_head h;
    struct stat st;
    uint32_t i;
    int fd = open(t->path, O_RDONLY);
    t->seq = t->bytes = 0u;
    if (fd < 0)
        return;
    if (fstat(fd, &st) == 0)
        t->bytes = st.st_size > (off_t)(FG_TRACE_CHUNK * FG_TRACE_CHUNKS) ? FG_TRACE_CHUNK * FG_TRACE_CHUNKS : (uint32_t)st.st_size;
    for (i = 0u; i < FG_TRACE_CHUNKS; i++)
        if (pread(fd, &h, sizeof(h), (off_t)(i * FG_TRACE_CHUNK)) == (ssize_t)sizeof(h) && h.magic == FG_TRACE_MAGIC &&
            (h.seq - 1u) % FG_TRACE_CHUNKS == i && h.seq > t->seq && h.seq < 0x7fffffffu)
            t->seq = h.seq;
    close(fd);
}

static inline void fg_trace_put(struct fg_trace *t, const void *rec, uint32_t n) {
    memcpy(t->buf + t->pos, rec, n);
    t->pos += n;
    if (t->pos < FG_TRACE_CHUNK)
        t->buf[t->pos] = 0u;
}
static inline void fg_trace_mark(struct fg_trace *t, uint32_t why, uint32_t lost, uint32_t ix, uint32_t rel, unsigned long now) {
    uint32_t r[7] = { FG_TRACE_M | why | (lost < 65535u ? lost : 65535u) << 16, ix, rel, t->flips, t->flip_us,
                      (uint32_t)(now - t->begin_ms), t->session + (uint32_t)((now - t->begin_ms) / 1000u) };
    fg_trace_put(t, r, sizeof(r));
    t->out_ix = ix;
    t->out_us = rel;
    t->out_flips = t->flips;
    t->out_flip_us = t->flip_us;
    t->mark_ms = now;
}
/* Room for n bytes more, in a new piece if need be. */
static inline void fg_trace_room(struct fg_trace *t, uint32_t n, uint32_t why, unsigned long now) {
    struct fg_trace_head h = { FG_TRACE_MAGIC, 0u, t->session, 0u, t->build, 22u, FG_TRACE_EVERY_MS, 0u };
    uint8_t c[16] = { (uint8_t)(FG_TRACE_C | (t->set.follow & 15u)) };
    if (t->pos && t->pos + n + 32u <= FG_TRACE_CHUNK && why == FG_TRACE_M_PIECE)
        return;
    if (t->pos)
        fg_trace_save(t, now);
    h.seq = ++t->seq;
    h.at_s = t->session + (uint32_t)((now - t->begin_ms) / 1000u);
    t->pos = t->saved = 0u;
    if (t->more)
        t->more->teed = 0u;
    t->save_ms = now;
    fg_trace_put(t, &h, sizeof(h));
    fg_trace_mark(t, why, 0u, t->out_ix, t->out_us, now);
    memcpy(c + 1, t->set.v, sizeof(t->set.v));
    fg_trace_put(t, c, sizeof(c));
}

static inline uint16_t fg_trace_t(uint32_t us) { return (uint16_t)(us < 262000u ? (us + 2u) >> 2 : FG_TRACE_NONE); }

static inline void fg_trace_w16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* The oldest frame goes to the file and to the clock. */
static inline void fg_trace_out(struct fg_trace *t, unsigned long now) {
    struct fg_trace_frame *f = &t->f[t->next % FG_TRACE_HOLD];
    uint32_t d;
    uint8_t r[22];
    fg_trace_room(t, 22u + 28u + 8u, FG_TRACE_M_PIECE, now);
    if (f->ix != t->out_ix + 1u || f->rel - t->out_us > 260000u)
        fg_trace_mark(t, f->ix != t->out_ix + 1u ? FG_TRACE_M_LOST : FG_TRACE_M_PAUSE, f->ix - t->out_ix - 1u, f->ix - 1u, f->rel, now);
    d = (f->rel - t->out_us + 2u) >> 2;
    t->out_us += d << 2;
    t->out_ix = f->ix;
    r[0] = (uint8_t)(FG_TRACE_F | f->bits);
    r[1] = (uint8_t)(f->bits1 | f->ix << 4);
    fg_trace_w16(r + 2, d);
    fg_trace_w16(r + 4, f->sleep);
    fg_trace_w16(r + 6, f->sub);
    fg_trace_w16(r + 8, f->gate);
    fg_trace_w16(r + 10, f->done);
    fg_trace_w16(r + 12, (uint16_t)f->slack);
    fg_trace_w16(r + 14, f->lag);
    fg_trace_w16(r + 16, f->pass);
    fg_trace_w16(r + 18, f->rho);
    r[20] = f->margin;
    r[21] = f->image;
    fg_trace_put(t, r, sizeof(r));
    if ((f->know & 1u) && (uint32_t)(f->stick[0] + 8) > 16u)
        t->turn = FG_TRACE_REST + 1u;
    if ((f->know & 1u) && (uint32_t)(f->stick[1] + 8) > 16u)
        t->turn = FG_TRACE_REST + 1u;
    if (f->know && t->turn) {
        uint8_t k[8] = { (uint8_t)(FG_TRACE_K | f->know), (uint8_t)f->stick[0], (uint8_t)f->stick[1] };
        fg_trace_w16(k + 4, (uint16_t)f->v[0]);
        fg_trace_w16(k + 6, (uint16_t)f->v[1]);
        fg_trace_put(t, k, sizeof(k));
        t->turn--;
    }
    t->frames++;
    t->next++;
    t->no_wait += f->sleep == FG_TRACE_NONE;
    if ((f->bits & 3u) == 3u) {
        fg_clock_pad(&t->c, f->ix, f->rel, (uint32_t)f->sleep << 2, f->sleep != FG_TRACE_NONE);
        if (f->rho != FG_TRACE_NONE && (f->image & 4u))
            fg_clock_pair(&t->c, f->ix, (float)(f->rho & 0x7fffu) / 4096.0f);
        fg_world_frame(&t->w, &t->c, f->ix);
    } else {
        t->c.have = 0u;                         /* a menu, loading: the times are not those of the world */
    }
}

/* ---- a look ---- */
static inline struct fg_trace_frame *fg_trace_at(struct fg_trace *t, uint32_t ix) {
    struct fg_trace_frame *f = &t->f[ix % FG_TRACE_HOLD];
    return ix - t->next < FG_TRACE_HOLD && f->ix == ix ? f : NULL;
}

static inline void fg_trace_loose(struct fg_trace *t, const struct fg_trace_pass *p, uint32_t took, unsigned long now) {
    uint8_t r[6] = { (uint8_t)(FG_TRACE_P | (p->kind >= FG_TP_FILL ? p->kind - FG_TP_FILL + 1u : 0u) | (p->b ? 8u : 0u)), p->hist };
    fg_trace_room(t, 6u, FG_TRACE_M_PIECE, now);
    fg_trace_w16(r + 2, took);
    fg_trace_w16(r + 4, t->seen_done);
    fg_trace_put(t, r, sizeof(r));
}

/* The step of the game. One read, and only until the block of this pad read's frame was seen: about one per frame. */
static inline void fg_trace_world(struct fg_trace *t, fg_trace_rd rd, uint32_t pid, unsigned long now) {
    struct fg_world *w = &t->w;
    struct fg_world_block b = { 0 };            /* zeros: a read may say it is fine and copy nothing */
    uint8_t win[16u + FG_WORLD_WIN] = { 0 }, r[10];
    uint32_t around, at;
    unsigned long since = now - w->look_ms;
    float least = 0.0f;
    w->look_ms = now;
    if (!w->timer_va || (w->have && w->ix == t->ix) || t->ix - t->out_ix > 100u)    /* the last: 8 bits of the pad read would not do */
        return;
    if (now - w->burst_ms > FG_TRACE_AGAIN_MS || !w->burst_ms) {
        w->burst = FG_TRACE_AROUND;
        w->burst_ms = now ? now : 1u;
        w->least = 0.0f;
        if (w->floor_va && rd(pid, w->floor_va + 4u, (uint8_t *)&least, 4u) == 0 && least > 0.0f && least < 0.2f)
            w->least = least * 1e6f;
    }
    around = w->burst && rd(pid, w->timer_va - FG_WORLD_BACK, win + 16u, FG_WORLD_WIN) == 0;
    if (around)
        memcpy(&b, win + 16u + FG_WORLD_BACK, sizeof(b));
    else if (rd(pid, w->timer_va, (uint8_t *)&b, sizeof(b)) != 0)
        return;
    if (w->have && b.n == w->n && b.ms == w->ms) {  /* the game has not come to it yet: the next look */
        w->old_ix = t->ix;
        return;
    }
    if (!fg_world_ok(&b)) {                     /* it is being written, which takes less than a read does */
        w->torn++;
        around = 0u;
        if (rd(pid, w->timer_va, (uint8_t *)&b, sizeof(b)) != 0 || !fg_world_ok(&b) || (w->have && b.n == w->n))
            return;
    }
    if (w->have && b.n - w->n > 1000u)          /* went back, or a long gap */
        w->have = 0u;
    r[0] = (uint8_t)(FG_TRACE_T | (!w->have || b.n != w->n + 1u ? 1u : 0u) | (w->least >= 8000.0f ? 2u : 0u) | (w->have && w->old_ix == t->ix ? 4u : 0u));
    r[1] = (uint8_t)b.n;
    r[2] = (uint8_t)t->ix;
    r[3] = (uint8_t)(since < 255u ? since : 255u);
    fg_trace_w16(r + 4, fg_trace_t((uint32_t)(b.dt * 1e6f)));
    at = b.ms * 1000u + (uint32_t)(b.frac * 1000.0f);
    memcpy(r + 6, &at, 4u);
    fg_world_add(w, &b, t->ix);
    fg_trace_room(t, sizeof(r), FG_TRACE_M_PIECE, now);
    fg_trace_put(t, r, sizeof(r));
    if (!around)
        return;
    w->burst--;
    memset(win, 0, 16u);
    win[0] = FG_TRACE_W;
    win[1] = r[1];
    win[2] = r[2];
    at = (uint32_t)(w->timer_va - FG_WORLD_BACK);
    memcpy(win + 4, &at, 4u);
    if (!w->floor_va || rd(pid, w->floor_va, win + 8, 8u) != 0)
        memset(win + 8, 0, 8u);
    fg_trace_room(t, sizeof(win), FG_TRACE_M_PIECE, now);
    fg_trace_put(t, win, sizeof(win));
}

static inline int16_t fg_trace_v(uint32_t bits) {
    float v;
    memcpy(&v, &bits, 4u);
    return v > -2000.0f && v < 2000.0f ? (int16_t)(v * 16.0f + (v < 0.0f ? -0.5f : 0.5f)) : INT16_MIN;     /* not NaN either */
}

/* What was sent to the queues of the GPU between two looks at the driver's table. */
static inline void fg_trace_queues(struct fg_trace *t, const struct fg_q_look *a, const struct fg_q_look *b, uint32_t at, uint32_t ours, uint32_t ms, unsigned long now) {
    uint8_t r[120] = { FG_TRACE_Q, (uint8_t)at };
    uint32_t k;
    if (!t->active || !t->have || !t->pos)
        return;
    fg_trace_w16(r + 2, ours < 65535u ? ours : 65535u);
    memcpy(r + 4, &ms, 4u);
    for (k = 0u; k < FG_Q_COUNT; k++) {
        uint64_t d = b->subs[k] - a->subs[k];
        fg_trace_w16(r + 8u + 2u * k, d < 65535u ? (uint32_t)d : 65535u);
    }
    fg_trace_room(t, sizeof(r), FG_TRACE_M_PIECE, now);
    fg_trace_put(t, r, sizeof(r));
}
/* The times of one pass, w: its table from 0x40 on. */
static inline void fg_trace_times(struct fg_trace *t, const uint32_t *w, uint32_t seq, unsigned long now) {
    struct fg_pass_time p;
    struct fg_wait_part o;
    uint8_t r[18];
    uint32_t sent;
    memcpy(p.gpu, w + (FG_LANE_GPU - 0x40u) / 4u, sizeof(p.gpu));
    memcpy(&p.cpu, w + (FG_LANE_CPU - 0x40u) / 4u, sizeof(p.cpu));
    if (!fg_wait_add(&t->waits, &p, seq, &o) || (o.kind == FG_WAIT_FINE && seq % 8u && !t->more))
        return;
    sent = p.cpu.sent;
    r[0] = (uint8_t)(FG_TRACE_G | o.kind);
    r[1] = (uint8_t)p.cpu.queue;
    fg_trace_w16(r + 2, p.cpu.label < 65535u ? p.cpu.label : 65535u);
    memcpy(r + 4, &sent, 4u);
    fg_trace_w16(r + 8, fg_trace_t(o.before));
    fg_trace_w16(r + 10, fg_trace_t(o.held));
    fg_trace_w16(r + 12, fg_trace_t(o.run));
    fg_trace_w16(r + 14, p.cpu.seen ? fg_trace_t(o.unseen) : FG_TRACE_NONE);
    fg_trace_w16(r + 16, t->waits.clock_ok);
    fg_trace_room(t, sizeof(r), FG_TRACE_M_PIECE, now);
    fg_trace_put(t, r, sizeof(r));
}

/* Tables of the passes that finished since the last look, at most two: older ones are gone. */
static inline int fg_trace_passes(struct fg_trace *t, fg_trace_rd rd, uint32_t pid, uint64_t fg_buf_va, const struct fg_rt_ctx *c,
                                  struct fg_trace_pass *p, unsigned long now) {
    uint32_t to = c->gpu_done_seq, s, n = 0u, w[FG_TRACE_TAB];
    const uint32_t times = t->clocks && t->shift == FG_SH_DESC_SHIFT, len = times || (t->more && t->shift == FG_SH_DESC_SHIFT) ? (uint32_t)sizeof(w) : 0x98u;
    if (to > c->pending_seq || to < t->read_seq || !t->have) {
        t->read_seq = to < c->pending_seq ? to : c->pending_seq;    /* the first look, or it began to count again */
        return 0;
    }
    s = t->read_seq + 1u;
    if (c->pending_seq >= 2u && s + 1u < c->pending_seq) {
        t->no_pass += c->pending_seq - 1u - s;
        s = c->pending_seq - 1u;
    }
    for (; s <= to && n < 2u; s++) {
        struct fg_trace_pass *q = &p[n];
        float v;
        if (rd(pid, fg_buf_va + FG_SCRATCH_OFF + FG_DESC0_OFF + ((uint64_t)(s & 1u) << t->shift) + 0x40u, (uint8_t *)w, len) != 0)
            return -1;
        /* w: 0x40 the image, 0x94 RHO, 0xc0 and 0xc8 the far things, 0xcc flags, 0xd0 one vector */
        q->seq = s;
        q->kind = (w[35] & 3u) == 1u ? FG_TP_HALF : (w[35] & 3u) == 3u ? FG_TP_TWO : (w[35] & 3u) == 2u ? FG_TP_THIRD : FG_TP_FILL;
        q->hist = (uint8_t)((w[35] >> 22 & 1u) | (w[35] & 2u));     /* a fill of the first shader has 0 in the low bits */
        q->b = w[0] != (uint32_t)(fg_buf_va >> 8);
        memcpy(&v, &w[21], 4u);
        v = fg_clock_abs(v);
        q->rho = v < 7.0f ? (uint16_t)((uint32_t)(v * 4096.0f + 0.5f) | (w[21] >> 31) << 15) : FG_TRACE_NONE;
        q->far = (q->hist & 1u) && ((w[32] | w[34]) << 1) != 0u;    /* without the new shader a nudge, not a vector */
        q->v[0] = fg_trace_v(w[q->far ? 32 : 36]);
        q->v[1] = fg_trace_v(w[q->far ? 34 : 37]);
        t->read_seq = s;
        n++;
        if (t->more) {
            struct fg_trace_more *m = t->more;
            m->tab_seq[m->tabs] = s;
            m->tab_all[m->tabs] = len > 0x98u;
            memcpy(m->tab[m->tabs++], w, len);
        }
        if (times)
            fg_trace_times(t, w, s, now);
    }
    return (int)n;
}

/* shift: how far apart the two tables are (FG_SH_DESC_SHIFT, or 8 in the full build). ctx_va: struct fg_rt_ctx.
 * Returns 1 when the look was good. */
static inline int fg_trace_look(struct fg_trace *t, fg_trace_rd rd, uint32_t pid, uint64_t ctx_va, uint32_t shift,
                                const struct fg_trace_set *set, unsigned long now) {
    struct fg_rt_ctx c;
    struct fg_trace_jit x;
    struct fg_trace_pass p[2], fill[2];
    const struct fg_jit *j = &x.j;
    uint32_t i, n, done[FG_JIT_RING], nd = 0u, fills = 0u, missed = t->no_pass;
    int np;
    if (!t->active)
        return 0;
    t->looks++;
    t->shift = shift;
    if (t->more)
        t->more->tabs = 0u;
    if (rd(pid, ctx_va, (uint8_t *)&c, sizeof(c)) != 0 || !c.fg_buf_va || !(c.reg_state & FG_BUFFER_REGISTERED) ||
        (np = fg_trace_passes(t, rd, pid, c.fg_buf_va, &c, p, now)) < 0 ||
        rd(pid, c.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, (uint8_t *)&x, sizeof(x)) != 0) {
        t->bad++;
        return 0;
    }
    if (memcmp(set, &t->set, sizeof(*set)) != 0 || !t->pos) {
        uint8_t r[16] = { (uint8_t)(FG_TRACE_C | (set->follow & 15u)) };
        t->set = *set;
        if (t->pos) {
            fg_trace_room(t, sizeof(r), FG_TRACE_M_PIECE, now);
            memcpy(r + 1, set->v, sizeof(set->v));
            fg_trace_put(t, r, sizeof(r));
        }
    }
    if (t->more)
        t->more->ctx = c;
    if (t->lag)
        fg_lag_look(t->lag, j, c.flip_st_raw, t->what);
    /* The first look, or the counters went back: nothing before this is known. Only what comes next is written. */
    if (!t->have || j->ix - t->ix > 0x7fffffffu || j->ix - t->ix > 100000u) {
        t->flips = t->out_flips = (uint32_t)c.flip_st_raw[0];
        t->flip_us = t->out_flip_us = (uint32_t)c.flip_st_raw[1];
        t->out_ix = t->ix = j->ix;
        t->out_us = j->rel_us[j->ix % FG_JIT_RING];
        t->next = j->ix + 1u;
        t->done_ix = t->seen_done = j->done_ix;
        t->pass_us = j->pass_us;
        t->every_ix = j->every_ix;
        t->fill_cost = x.fill_cost;
        t->late = j->late;
        t->un = t->odd = t->third = 0u;
        t->c.have = t->w.have = 0u;
        fg_trace_room(t, 0u, t->have ? FG_TRACE_M_AGAIN : FG_TRACE_M_START, now);
        t->have = 1u;
        return 1;
    }

    /* flips */
    if ((uint32_t)c.flip_st_raw[0] != t->flips) {
        uint32_t cnt = (uint32_t)c.flip_st_raw[0] - t->flips, us = (uint32_t)c.flip_st_raw[1], cb = (uint32_t)c.flip_st_raw[7];
        uint32_t dt = us - t->out_flip_us, v = (dt + FG_JIT_VBLANK_US / 2u) / FG_JIT_VBLANK_US;
        int32_t rest = (int32_t)(dt - v * FG_JIT_VBLANK_US), e = (rest + (rest < 0 ? -4 : 4)) / 8;
        t->flips = (uint32_t)c.flip_st_raw[0];
        t->flip_us = us;
        fg_trace_room(t, 28u + 4u, FG_TRACE_M_PIECE, now);
        if (t->out_flips == t->flips)
            ;                                   /* a new piece began just now: its first record says it */
        else if (cnt > 15u || dt > 16u * FG_JIT_VBLANK_US || v > 15u || e < -127 || e > 127)
            fg_trace_mark(t, FG_TRACE_M_FLIPS, 0u, t->out_ix, t->out_us, now);
        {
            uint8_t r[4] = { (uint8_t)(FG_TRACE_S | (cb <= 1u ? cb : cb == FG_BUF_IDX_A ? 2u : cb == FG_BUF_IDX_B ? 3u : 4u)), 0u, 0u, (uint8_t)c.flip_st_raw[3] };
            if (t->out_flips != t->flips) {     /* else 0 flips, 0 vblanks: which one it was that the mark is about */
                r[1] = (uint8_t)(cnt << 4 | v);
                r[2] = (uint8_t)(int8_t)e;
                t->no_flip += cnt - 1u;
                t->out_flips = t->flips;
                t->out_flip_us += v * FG_JIT_VBLANK_US + (uint32_t)(e * 8);
            }
            fg_trace_put(t, r, sizeof(r));
        }
        if (j->lock && cnt <= 15u && v <= 15u) {
            t->waits.flips += cnt;
            t->waits.vblanks += v;
            t->waits.frame_us += v * FG_JIT_VBLANK_US;
        }
    }

    /* new pad reads; the oldest place of the ring may be the one being written */
    n = j->ix - t->ix;
    if (n > FG_JIT_RING - 1u) {
        t->lost += n - (FG_JIT_RING - 1u);
        while (t->next != t->ix + 1u)
            fg_trace_out(t, now);
        t->next = j->ix + 1u - (FG_JIT_RING - 1u);
        t->ix = t->next - 1u;
    }
    for (i = t->ix + 1u; i != j->ix + 1u; i++) {
        struct fg_trace_frame *f = &t->f[i % FG_TRACE_HOLD];
        while (i - t->next >= FG_TRACE_HOLD)
            fg_trace_out(t, now);
        memset(f, 0, sizeof(*f));
        f->ix = i;
        f->rel = j->rel_us[i % FG_JIT_RING];
        f->sleep = f->sub = f->gate = f->done = f->lag = f->pass = f->rho = FG_TRACE_NONE;
        f->slack = INT16_MIN;
        f->margin = (uint8_t)(j->rel_ex[i % FG_JIT_RING] / 64u < 255u ? j->rel_ex[i % FG_JIT_RING] / 64u : 255u);
        f->bits = (uint8_t)((j->lock ? 1u : 0u) | (j->on && j->proved ? 2u : 0u) | (j->gpu ? 4u : 0u) | (j->rest ? 8u : 0u));
    }
    if (n) {                                    /* the stick: only of the newest, the game writes it right behind its time */
        struct fg_trace_frame *f = fg_trace_at(t, j->ix);
        int32_t at[2];
        int ok;
        if (t->more) {                          /* the same read, only longer */
            ok = rd(pid, c.fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF, (uint8_t *)&t->more->pace, sizeof(t->more->pace)) == 0;
            at[0] = t->more->pace.pad_rx;
            at[1] = t->more->pace.pad_ry;
            t->more->pace_ix = ok ? j->ix : t->more->pace_ix;
        } else {
            ok = f && rd(pid, c.fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF + offsetof(struct fg_pace_ctl, pad_rx), (uint8_t *)at, sizeof(at)) == 0;
        }
        if (f && ok &&
            at[0] >= -128 && at[0] < 128 && at[1] >= -128 && at[1] < 128) {
            f->stick[0] = (int8_t)at[0];
            f->stick[1] = (int8_t)at[1];
            f->know |= 1u;
        }
    }
    t->ix = j->ix;
    fg_trace_world(t, rd, pid, now);
    {   /* our wait: only of the newest, and not while the next one is being written */
        struct fg_trace_frame *f = fg_trace_at(t, j->ix);
        if (f && f->sleep == FG_TRACE_NONE && (int32_t)(j->rel_us[(j->ix + 1u) % FG_JIT_RING] - f->rel) <= 0)
            f->sleep = fg_trace_t(j->sleep_us);
    }
    for (i = 0u; i < 4u; i++) {
        struct fg_trace_frame *f = fg_trace_at(t, j->slot_ix[i]);
        if (f && j->slot_sub_us[i] - f->rel - 1u < 260000u) {       /* else it stems from the frame that had this slot before */
            f->sub = fg_trace_t(j->slot_sub_us[i] - f->rel);
            f->gate = fg_trace_t(j->slot_gate_us[i]);
        }
    }

    /* ends */
    if (j->done_ix != t->done_ix) {
        uint32_t back = j->done_ix - t->done_ix;
        if (back > FG_JIT_RING - 1u)
            back = back > 0x7fffffffu ? 1u : FG_JIT_RING - 1u;      /* which frame is which was corrected; or a pause */
        if (j->lock) {
            t->waits.frames += back;
            t->waits.lag_n += j->proved && j->lag_us < 400000u;
            t->waits.lag_us += j->proved && j->lag_us < 400000u ? j->lag_us : 0u;
        }
        while (back--) {
            struct fg_trace_frame *f = fg_trace_at(t, j->done_ix - back);
            uint32_t d;
            if (!f)
                continue;
            d = j->done_us[f->ix % FG_JIT_RING] - f->rel;
            if (d - 1u < 260000u) {
                f->done = fg_trace_t(d);
                if (back == 0u && x.direct == j->every_ix && shift == FG_SH_DESC_SHIFT)
                    f->bits1 |= 2u;             /* no pass of its own */
                else if (nd < FG_JIT_RING)
                    done[nd++] = f->ix;
            }
        }
    }
    {   /* of the newest finished one, as long as it is that */
        struct fg_trace_frame *f = fg_trace_at(t, j->done_ix);
        if (f && f->done != FG_TRACE_NONE) {
            int32_t s = j->slack_us / 4;
            int64_t one = 8 * (int64_t)j->pass_us - 7 * (int64_t)t->pass_us + 4;
            f->slack = (int16_t)(s < -32767 ? -32767 : s > 32767 ? 32767 : s);
            f->lag = fg_trace_t(j->lag_us);
            if (j->done_ix != t->done_ix) {
                /* pass_us is 7/8 of what it was and 1/8 of this pass */
                if (j->every_ix - t->every_ix <= 1u && !(f->bits1 & 2u) && one > 0 && one < 60000)
                    f->pass = fg_trace_t((uint32_t)one);
                f->bits1 |= j->late != t->late;
                t->pass_us = j->pass_us;
                t->every_ix = j->every_ix;
            }
            t->late = j->late;
        } else if (j->done_ix != t->done_ix) {
            t->pass_us = j->pass_us;
            t->every_ix = j->every_ix;
            t->late = j->late;
        }
    }
    t->done_ix = j->done_ix;

    /* passes: which one was for which frame */
    for (i = 0u; i < (uint32_t)np; i++) {
        uint32_t back = p[i].b ? x.back_b : j->back;    /* 2/3, 3/4: a fill; 1/2: that, or the second one in a row */
        if (shift == FG_SH_DESC_SHIFT) {
            if (p[i].kind == FG_TP_THIRD && back != 0x3eaaaaabu)
                p[i].kind = FG_TP_FILL;
            if (p[i].kind == FG_TP_FILL && back == 0x3f000000u)
                p[i].kind = FG_TP_FILL2;
        }
        if (p[i].kind >= FG_TP_FILL) {
            fill[fills++] = p[i];
        } else if (p[i].kind == FG_TP_TWO && t->third) {
            ;                                           /* the second image of a stretched frame */
        } else if (t->un < 4u) {
            t->u[t->un++] = p[i];
        }
        t->third = p[i].kind == FG_TP_THIRD;
    }
    /* Both in order, and both are seen in the same look or in the next one. One without the other for longer: it was missed
     * or came to nothing, and it must not wait for that of the next frame. After missed passes nothing here is certain. */
    for (i = 0u; i < nd; i++) {
        struct fg_trace_frame *f = fg_trace_at(t, done[i]);
        if (f)
            f->got = t->no_pass != missed ? 1u : 2u;    /* 2: waits for its pass */
    }
    if (t->no_pass != missed) {
        for (i = t->next; i != t->ix + 1u; i++)
            if (t->f[i % FG_TRACE_HOLD].got == 2u)
                t->f[i % FG_TRACE_HOLD].got = 1u;
        t->un = t->odd = 0u;
    }
    for (;;) {
        struct fg_trace_frame *f = NULL;
        for (i = t->next; i != t->ix + 1u && !f; i++)
            if (t->f[i % FG_TRACE_HOLD].got == 2u)
                f = &t->f[i % FG_TRACE_HOLD];
        if (!f || !t->un) {
            t->odd = f || t->un ? t->odd + 1u : 0u;
            if (t->odd >= 2u) {
                if (f)
                    f->got = 1u;
                if (t->un) {
                    fg_trace_loose(t, &t->u[0], FG_TRACE_NONE, now);
                    memmove(t->u, t->u + 1, sizeof(t->u[0]) * --t->un);
                }
                t->odd = 0u;
            }
            break;
        }
        f->got = 1u;
        f->image = (uint8_t)(t->u[0].kind | (t->u[0].hist & 1u) << 2 | (t->u[0].b ? 8u : 0u));
        f->rho = t->u[0].hist & 1u ? t->u[0].rho : FG_TRACE_NONE;
        memcpy(f->v, t->u[0].v, sizeof(f->v));
        f->know |= t->u[0].far ? 6u : 2u;
        memmove(t->u, t->u + 1, sizeof(t->u[0]) * --t->un);
    }
    for (i = 0u; i < fills; i++) {
        /* fill_cost is 3/4 of what it was (or of 1.5 passes, if more) and 1/4 of this fill, itself taken as a quarter longer */
        uint32_t cost = j->pass_us + (j->pass_us >> 1), took;
        cost = t->fill_cost > cost ? t->fill_cost : cost;
        took = 4u * x.fill_cost + 2u - 3u * cost;
        fg_trace_loose(t, &fill[i], fills == 1u && x.fill_cost != t->fill_cost && took < 12100u ? fg_trace_t(took * 4u / 5u) : FG_TRACE_NONE, now);
    }
    t->fill_cost = x.fill_cost;
    t->seen_done = j->done_ix;

    /* What is complete, in order: a later frame is finished too. Or so old that nothing more will come. */
    while (t->next != t->ix + 1u) {
        const struct fg_trace_frame *f = &t->f[t->next % FG_TRACE_HOLD];
        int32_t behind = (int32_t)(t->done_ix - f->ix);
        if (t->ix - f->ix < 10u && !(behind > 0 && behind < 1000 && f->got != 2u))
            break;
        fg_trace_out(t, now);
    }
    if (now - t->mark_ms >= FG_TRACE_MARK_MS) {
        fg_trace_room(t, 28u, FG_TRACE_M_PIECE, now);
        if (now - t->mark_ms >= FG_TRACE_MARK_MS)
            fg_trace_mark(t, FG_TRACE_M_TIME, 0u, t->out_ix, t->out_us, now);
        fg_clock_judge(&t->c);
        fg_world_judge(&t->w);
    } else if (t->looks % 64u == 0u) {
        fg_clock_judge(&t->c);
        fg_world_judge(&t->w);
    }
    if ((t->pos - t->saved >= FG_TRACE_PIECE && t->state != FG_TRACE_NO_DISK) || now - t->save_ms >= FG_TRACE_PIECE_MS)
        fg_trace_save(t, now);
    return 1;
}

/* A game to look at (or the same one after fg_measure= was switched on again). wall: s since 1970. */
static inline void fg_trace_begin(struct fg_trace *t, const char *path, uint32_t build, uint32_t wall, unsigned long now) {
    memset(t, 0, sizeof(*t));
    t->path = path;
    fg_trace_find(t);
    t->build = build;
    t->session = wall;
    t->begin_ms = t->save_ms = t->mark_ms = now;
    t->active = 1u;
    t->state = FG_TRACE_RUN;
}
/* The game closed, or fg_measure=0: what is still held goes to the disk. The counters and the verdict stay for the page. */
static inline void fg_trace_end(struct fg_trace *t, unsigned long now) {
    if (!t->active)
        return;
    while (t->have && t->next != t->ix + 1u)
        fg_trace_out(t, now);
    t->active = 0u;
    t->state = FG_TRACE_OFF;
    fg_trace_save(t, now);
}

/* Something new to say about the clock? */
static inline int fg_trace_news(const struct fg_trace *t) {
    return fg_clock_family(t->c.kind) != fg_clock_family(t->c.said) || t->w.kind != t->w.said;
}

/* For the log, when the verdict changes (to another family) and at the end. */
static inline int fg_trace_text(const struct fg_trace *t, char *buf, size_t cap) {
    const struct fg_clock *c = &t->c;
    uint32_t b = c->kind && c->kind < FG_CLOCKS ? c->kind : 0u;
    double n = c->n ? (double)c->n : 1.0;
    if (t->w.kind && !c->n)                     /* the game's own step has answered, so the picture was not asked: only the counts */
        return snprintf(buf, cap, "fg_measure: %u frames written, %u lost, %u without our wait | %u looks, %u failed | file %u KiB%s", t->frames, t->lost, t->no_wait,
                        t->looks, t->bad, t->bytes / 1024u, t->errors ? ", NOT everything could be written" : "");
    return snprintf(buf, cap, "fg_measure: %sthe game moves by %s (%.1f standard errors from the next one, %u pairs, mean error %.3f; equal steps %.3f, "
                    "after the pad %.3f, before it %.3f) | %u frames written, %u lost, %u without our wait | %u frames without motion or pace, "
                    "%u alike with every clock, %u next to a gap | %u looks, %u failed | file %u KiB%s",
                    t->w.kind ? "by the picture " : "", fg_clock_name[c->kind], (double)c->sure, c->n, b ? (double)c->bad[b] / n : 0.0, (double)c->bad[FG_CLOCK_EQUAL] / n,
                    (double)c->bad[FG_CLOCK_AFTER] / n, (double)c->bad[FG_CLOCK_BEFORE] / n, t->frames, t->lost, t->no_wait, c->still, c->unsure,
                    c->blind, t->looks, t->bad, t->bytes / 1024u, t->errors ? ", NOT everything could be written" : "");
}

/* The same from the game's own step (fg_world.h). A line of its own: the log cuts at 512 characters. */
static inline int fg_trace_step_text(const struct fg_trace *t, char *buf, size_t cap) {
    const struct fg_world *w = &t->w;
    return snprintf(buf, cap, "fg_measure: the game's own step: %s | %u frames compared; fits best: %s, frames moved by %+d, %.2f ms off on average, the next answer %.2f "
                    "(a name takes +0, 0.25 and twice that) | %u steps written, %u missed, %u read half written, %u far below real time, smallest step %.1f ms",
                    fg_world_name(w->kind), w->cnt, w->best ? fg_world_name(w->best) : "nothing yet", (int)w->side, (double)w->err / 1000.0, (double)w->next / 1000.0,
                    w->seen, w->lost, w->torn, w->slow, (double)w->least / 1000.0);
}

/* For /api/status. */
static inline int fg_trace_json(const struct fg_trace *t, uint32_t on, char *buf, size_t cap) {
    uint32_t state = t->active || !on ? t->state : FG_TRACE_WAIT, own = t->w.kind != 0u;    /* the game's word goes before a guess */
    return snprintf(buf, cap, "{\"on\":%u,\"state\":%u,\"what\":\"%s\",\"bytes\":%u,\"frames\":%u,\"lost\":%u,\"errors\":%u,"
                    "\"clock\":\"%s\",\"clock_id\":%u,\"clock_sure\":%.1f,\"clock_pairs\":%u,\"rho_seen\":%u,\"clock_from\":\"%s\",\"clock_picture\":%u,"
                    "\"step_frames\":%u,\"step_best\":%u,\"step_side\":%d,\"step_off_us\":%.0f,\"step_next_us\":%.0f,\"step_held\":%u}",
                    on, state, fg_trace_state_name[state], t->bytes, t->frames, t->lost, t->errors,
                    own ? fg_world_name(t->w.kind) : fg_clock_name[t->c.kind], own ? fg_world_id(t->w.kind) : t->c.kind, own ? (double)fg_world_sure(&t->w) : (double)t->c.sure,
                    own ? t->w.cnt : t->c.n, t->c.seen, own ? "step" : "picture", t->c.kind, t->w.seen,
                    t->w.best ? fg_world_id(t->w.best) : 0u, (int)t->w.side, (double)t->w.err, (double)t->w.next, t->w.slow);
}
#endif
