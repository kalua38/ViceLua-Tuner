/* fg_summary.h -- what frame generation did over a stretch of play, in one log line.
 * Pure arithmetic on counters sampled by the bridge every 500 ms, so it can be tested on a PC. */
#ifndef FG_SUMMARY_H
#define FG_SUMMARY_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fg_sched.h"

#define FG_SUM_WIN_MS 10000u
/* Is it the GPU that holds the game back? fg_jit.gpu says so only when the last commands of a frame alone keep it busy for a whole
 * period, which hardly happens: the log of 28 December said 0 % in places with 25 real frames. But there the last commands reached a
 * GPU that still had 22 ms to do, and when they came 7 ms sooner or later the frame was finished at the same moment (0.03 to 0.13 ms
 * per ms, 1800 frames). With less than 2 ms left it is finished later by all of it (0.9 ms per ms). So that is what is asked here. */
#define FG_SUM_TAIL_US 8000u                    /* the GPU had this much to do when the last commands of the frame came */
#define FG_SUM_SLOW_US 34400u                   /* a game that is slower than this: 29 frames a second */
static inline uint32_t fg_sum_held(const struct fg_jit *j, uint32_t *of) {      /* of the last finished frames, *of = how many are known */
    uint32_t i, n = 0u, gpu = 0u;
    for (i = 0u; i < 4u; i++) {
        uint32_t ix = j->slot_ix[i], us = j->done_us[ix % FG_JIT_RING] - j->slot_sub_us[i];
        if (!ix || j->done_ix - ix > 2u || us > 200000u)        /* not finished, or the time is of the frame that had this slot before */
            continue;
        n++;
        gpu += us > j->pass_us + FG_SUM_TAIL_US;
    }
    *of = n;
    return gpu;
}

struct fg_sum_in {                   /* counters as read from the game */
    uint32_t frames, gen, skips, execs, fills, late;
    uint32_t lag_us, busy_us, pass_us;
    uint32_t gpu, gpu_of, slow, rest; /* gpu: of so many frames (gpu_of) the GPU held back, slow: the game does not reach 29 */
    uint32_t blind;                  /* the world is drawn, and the lag is not confirmed: no number, and nothing holds it down */
    uint32_t shown, shown_us, vblank_us; /* flips that reached the screen, time of the last one, time of one vblank */
    uint32_t copy_step, copy_hit, copy_miss; /* step of fg_copy that acts, passes that found the copy of their frame or not */
    uint32_t nomv;                   /* the sampled pixel had no motion vector */
    uint32_t gate_us, margin_us;     /* commands of the last frame held back for the pass; time kept against hitches */
    uint32_t iv_n, iv_long;          /* last intervals between real frames, and those over 42 ms */
};
struct fg_sum {
    struct fg_sum_in prev;
    int      have;
    uint32_t ms;                     /* time covered */
    uint32_t frames, gen, skips, execs, fills, late;
    uint32_t lag_n, lag_max_us, lag_jumps; /* jumps: more than 8 ms from one sample to the next */
    uint64_t lag_sum_us;
    uint32_t blind_polls;
    uint32_t polls, rest_polls, nomv_polls;
    uint32_t gpu, gpu_of, slow, slow_of; /* frames the GPU held back, of how many; and the same where the game is slow */
    int32_t  repeats;                /* vblanks minus flips while the world is drawn: images seen twice */
    uint32_t vblanks;
    uint32_t copy_hit, copy_miss;
    uint32_t win_ms, win_frames, worst_x10; /* lowest real frame rate over 10 s of 3D, x10 */
    uint32_t still_ms;               /* time since the game last presented a frame */
    uint32_t iv_n, iv_long;
    uint64_t gate_sum_us, margin_sum_us;
};

static inline void fg_sum_reset(struct fg_sum *s) { memset(s, 0, sizeof(*s)); }

static inline uint32_t fg_sum_delta(uint32_t now, uint32_t before) {
    return now >= before ? now - before : 0u; /* counters start over when the game registers its buffers again */
}

/* On the console a read of the game may say that all is well and copy nothing, or zeros: the last lines of 27 December said
 * "real 14083962.0 fps". No counter goes back, or faster than 500 per second. */
static inline int fg_sum_wild(const struct fg_sum_in *a, const struct fg_sum_in *b, uint32_t dt_ms) {
    uint32_t most = dt_ms / 2u + 20u;
    return b->frames - a->frames > most || b->execs - a->execs > most || b->gen - a->gen > most || b->shown - a->shown > most ||
           b->fills - a->fills > most || b->late - a->late > most || b->shown_us - a->shown_us > 10000000u || b->pass_us > 1000000u;
}
static inline void fg_sum_add(struct fg_sum *s, uint32_t dt_ms, const struct fg_sum_in *in) {
    if (s->have && dt_ms < 5000u && fg_sum_wild(&s->prev, in, dt_ms)) {
        s->have = 0;                 /* one of the two is wrong, or they started over: begin again with the next one */
        return;
    }
    if (s->have && dt_ms && dt_ms < 5000u) {
        uint32_t f = fg_sum_delta(in->frames, s->prev.frames), e = fg_sum_delta(in->execs, s->prev.execs);
        s->still_ms = f ? 0u : s->still_ms + dt_ms;
        if (s->still_ms > 2000u) {   /* suspended or frozen: not part of the averages */
            s->prev = *in;
            return;
        }
        s->ms        += dt_ms;
        s->frames    += f;
        s->execs     += e;
        s->gen       += fg_sum_delta(in->gen, s->prev.gen);
        s->skips     += fg_sum_delta(in->skips, s->prev.skips);
        s->fills     += fg_sum_delta(in->fills, s->prev.fills);
        s->late      += fg_sum_delta(in->late, s->prev.late);
        s->polls++;
        s->gpu     += in->gpu;
        s->gpu_of  += in->gpu_of;
        s->slow    += in->slow ? in->gpu : 0u;
        s->slow_of += in->slow ? in->gpu_of : 0u;
        s->rest_polls += in->rest != 0u;
        s->nomv_polls += in->nomv != 0u;
        s->blind_polls += in->blind != 0u;
        s->gate_sum_us   += in->gate_us;
        s->margin_sum_us += in->margin_us;
        s->iv_n    += in->iv_n;
        s->iv_long += in->iv_long;
        s->copy_hit  += fg_sum_delta(in->copy_hit, s->prev.copy_hit);
        s->copy_miss += fg_sum_delta(in->copy_miss, s->prev.copy_miss);
        if (in->lag_us && in->lag_us < 400000u) {
            s->lag_n++;
            s->lag_sum_us += in->lag_us;
            if (in->lag_us > s->lag_max_us)
                s->lag_max_us = in->lag_us;
            if (s->prev.lag_us && s->prev.lag_us < 400000u && (in->lag_us > s->prev.lag_us + 8000u || in->lag_us + 8000u < s->prev.lag_us))
                s->lag_jumps++;
        }
        if (e * 2u >= f && f) {      /* 3D: loading screens and videos say nothing about the frame rate */
            /* Both ends are flips that landed, so this is exact however unevenly the samples were taken. */
            if (in->vblank_us && in->shown > s->prev.shown && in->gen > s->prev.gen && in->shown_us - s->prev.shown_us < 5000000u) {
                uint32_t v = (in->shown_us - s->prev.shown_us + in->vblank_us / 2u) / in->vblank_us;
                s->vblanks += v;
                s->repeats += (int32_t)(v - (in->shown - s->prev.shown));
            }
            s->win_ms     += dt_ms;
            s->win_frames += f;
            if (s->win_ms >= FG_SUM_WIN_MS) {
                uint32_t x10 = s->win_frames * 10000u / s->win_ms;
                if (!s->worst_x10 || x10 < s->worst_x10)
                    s->worst_x10 = x10;
                s->win_ms = s->win_frames = 0u;
            }
        } else {
            s->win_ms = s->win_frames = 0u;
        }
    }
    if (!s->have && !in->busy_us && s->prev.busy_us) {      /* the last good times stay for the line that is written at the end */
        struct fg_sum_in was = s->prev;
        s->prev = *in;
        s->prev.busy_us = was.busy_us;
        s->prev.pass_us = was.pass_us;
        s->prev.vblank_us = was.vblank_us;
        s->prev.copy_step = was.copy_step;
    } else {
        s->prev = *in;
    }
    s->have = 1;
}

/* Writes the line; returns 0 when there is too little to tell (< 10 s). */
static inline int fg_sum_text(const struct fg_sum *s, const char *what, char *buf, size_t cap) {
    double sec = s->ms / 1000.0, min = sec / 60.0;
    int n;
    if (s->ms < 10000u || !buf || !cap)
        return 0;
    n = snprintf(buf, cap, "fg_sum: %.0f s %s | real %.1f + gen %.1f fps",
                 sec, what, s->frames / sec, s->gen / sec);
    if (n > 0 && (size_t)n < cap && s->worst_x10)
        n += snprintf(buf + n, cap - (size_t)n, ", worst 10 s %.1f real", s->worst_x10 / 10.0);
    if (n > 0 && (size_t)n < cap)
        n += snprintf(buf + n, cap - (size_t)n, " | per min: repeats %.0f, fills %.0f, late %.0f, skipped %.0f, lag jumps %.0f",
                      s->vblanks && s->repeats > 0 ? s->repeats * 60e6 / ((double)s->vblanks * s->prev.vblank_us) : 0.0,
                      s->fills / min, s->late / min, s->skips / min, s->lag_jumps / min);
    if (n > 0 && (size_t)n < cap && s->lag_n)
        n += snprintf(buf + n, cap - (size_t)n, " | lag %.0f ms avg, %.0f max",
                      (double)s->lag_sum_us / s->lag_n / 1000.0, s->lag_max_us / 1000.0);
    if (n > 0 && (size_t)n < cap && s->blind_polls)
        n += snprintf(buf + n, cap - (size_t)n, "%s not confirmed for %u%% of the play", s->lag_n ? "," : " | lag",
                      (s->blind_polls * 100u + (s->lag_n + s->blind_polls) / 2u) / (s->lag_n + s->blind_polls));
    /* gpu-limited: of all frames / of those where the game does not reach 29 */
    if (n > 0 && (size_t)n < cap && s->polls && s->prev.busy_us)
        n += snprintf(buf + n, cap - (size_t)n, " | last cmds %.1f ms, pass %.1f ms, gpu-limited %u/%u%%, stepped aside %u%%, 3D %u%%, no vector %u%%",
                      s->prev.busy_us / 1000.0, s->prev.pass_us / 1000.0,
                      s->gpu_of ? s->gpu * 100u / s->gpu_of : 0u, s->slow_of ? s->slow * 100u / s->slow_of : 0u, s->rest_polls * 100u / s->polls,
                      s->frames ? (unsigned)((uint64_t)s->execs * 100u / s->frames) : 0u,
                      s->nomv_polls * 100u / s->polls);
    if (n > 0 && (size_t)n < cap && s->iv_n)
        n += snprintf(buf + n, cap - (size_t)n, ", long frames %u%%, held %.1f ms, margin %.1f ms",
                      s->iv_long * 100u / s->iv_n, s->gate_sum_us / 1000.0 / s->polls, s->margin_sum_us / 1000.0 / s->polls);
    if (n > 0 && (size_t)n < cap && s->prev.copy_step >= 3u)
        n += snprintf(buf + n, cap - (size_t)n, " | copies %s %u, missed %u", s->prev.copy_step >= 4u ? "used" : "ready, not used",
                      s->copy_hit, s->copy_miss);
    return n > 0;
}

/* How much of the play (percent) was slow because of the GPU: what lighter graphics or a lower resolution could win back. -1 = not
 * known: with Frame Generation off, in Low latency or without the lock no frame is ever judged, and 0 would tell the page that the
 * GPU is hardly ever the brake. */
#define FG_SUM_HELD_MIN 120u                    /* frames: about half a minute */
static inline int fg_sum_gpu_pct(const struct fg_sum *s) {
    return s->gpu_of >= FG_SUM_HELD_MIN ? (int)((uint64_t)s->slow * 100u / s->gpu_of) : -1;
}

/* The same as JSON, for /api/status. runtime: which one is in the game. */
static inline int fg_sum_json(const struct fg_sum *s, const char *what, const char *runtime, char *buf, size_t cap) {
    double sec = s->ms / 1000.0, per = s->ms ? 60.0 / sec : 0.0;
    return snprintf(buf, cap,
        "{\"runtime\":\"%s\",\"what\":\"%s\",\"s\":%.0f,\"real_fps\":%.1f,\"gen_fps\":%.1f,\"worst_real_fps\":%.1f,"
        "\"repeats_min\":%.1f,\"fills_min\":%.1f,\"late_min\":%.1f,\"skipped_min\":%.1f,\"lag_ms\":%.0f,\"lag_max_ms\":%.0f,\"lag_unsure_pct\":%u,"
        "\"lag_jumps_min\":%.1f,\"gpu_pct\":%u,\"gpu_slow_pct\":%u,\"slow_pct\":%u,\"pass_ms\":%.1f,\"scene_pct\":%u,\"aside_pct\":%u,\"copies_used\":%u,\"copies_missed\":%u}",
        runtime, s->ms ? what : "", sec, s->ms ? s->frames / sec : 0.0, s->ms ? s->gen / sec : 0.0, s->worst_x10 / 10.0,
        s->vblanks && s->repeats > 0 ? s->repeats * 60e6 / ((double)s->vblanks * s->prev.vblank_us) : 0.0,
        s->fills * per, s->late * per, s->skips * per, s->lag_n ? (double)s->lag_sum_us / s->lag_n / 1000.0 : 0.0, s->lag_max_us / 1000.0,
        s->blind_polls ? (s->blind_polls * 100u + (s->lag_n + s->blind_polls) / 2u) / (s->lag_n + s->blind_polls) : 0u,
        s->lag_jumps * per, s->gpu_of ? s->gpu * 100u / s->gpu_of : 0u, s->slow_of ? s->slow * 100u / s->slow_of : 0u,
        s->gpu_of ? s->slow_of * 100u / s->gpu_of : 0u, s->prev.pass_us / 1000.0, s->frames ? (unsigned)((uint64_t)s->execs * 100u / s->frames) : 0u,
        s->polls ? s->rest_polls * 100u / s->polls : 0u, s->copy_hit, s->copy_miss);
}
#endif
