/* fg_sched.h -- Hardware flip-timing & adaptive midpoint pacing for FrameGen.
 *
 * Mirrors lfc_sched.h's wait-compensated render-time estimation:
 *   finished_dt = dt_us - wait(this frame) + wait(previous frame)
 * combined with a 3-frame median so single-frame hitches do not disturb pacing,
 * while sustained FPS changes on 120 Hz VRR smoothly shift the buf[2] midpoint
 * to the exact 50% mark between real frames.
 *
 * Pure header (no I/O, no globals): shared by fg_runtime.c and test_fg_sched.c. */
#pragma once
#include <stdint.h>

#define FG_SCHED_STALL_US     250000u  /* >= 250 ms gap resets history */
#define FG_SCHED_WAIT_UNKNOWN (~0u)
#define FG_SCHED_MIN_FRAME_US 12500u   /* 80 FPS real floor */
#define FG_SCHED_MAX_FRAME_US 45000u   /* 22 FPS real ceiling */

struct fg_held_slot {
    uint32_t buf;             /* swapchain buffer index (0 or 1) */
    uint32_t mode;            /* flip_mode */
    uint32_t eop_val;         /* target 32-bit EOP fence value from IT_RELEASE_MEM (0 = pending) */
    uint32_t ready;           /* 1 once SubmitDcb (rc==0) released this slot */
    uint64_t arg;             /* real flipArg */
    uint64_t eop_va;          /* GPU EOP label address (from IT_RELEASE_MEM) */
};
_Static_assert(sizeof(struct fg_held_slot) == 32u, "fg_held_slot must be 32 bytes (power-of-2)");

struct fg_pace_ctl {
    /* Hot cross-thread fields kept within +0x00..+0x7f (1-byte disp8 in x86-64 XOM) */
    uint32_t held_head;       /* +0x00: consumer index (fg_pace_thread) */
    uint32_t held_tail;       /* +0x04: producer index (fg_hook_dcb_set_flip) */
    uint32_t held_flush;      /* +0x08: 1 = Pause/mode-change drain requested */
    uint32_t fg_done_head;    /* +0x0c: slots < fg_done_head finished FG compute (vel/depth/prev safe) */
    uint32_t pace_busy;       /* +0x10: 1 while fg_pace_thread is executing an active frame iteration */
    uint32_t td_seq;          /* +0x14: 32-bit seqlock guarding FG_VEL_TD_OFF + FG_DEP_TD_OFF */
    uint32_t smooth_us;       /* +0x18: GPU-adaptive Smooth 2x/3x period (us) */
    uint32_t last_eop_us;     /* +0x1c: low 32-bit process_time_us of previous Smooth EOP */
    uint32_t real_flips;      /* +0x20: total real (buf 0/1) flips observed via GetFlipStatus */
    uint32_t busy;            /* +0x24: spin-try lock for GetFlipStatus hook */
    uint64_t last_real_us;    /* +0x28: process_time_us of last real (buf 0/1) flip */
    int64_t  last_flip_arg;   /* +0x30: flipArg of last real (buf 0/1) flip */
    uint64_t last_flip_count; /* +0x38: last SceVideoOutFlipStatus.count observed */
    uint32_t render_us[3];    /* +0x40: ring buffer of last 3 real-frame render times */
    uint32_t seen;            /* +0x4c: valid real frames since last reset */
    uint32_t prev_wait_us;    /* +0x50: wait_us of previous real frame, or FG_SCHED_WAIT_UNKNOWN */
    uint32_t paced_frame_us;  /* +0x54: smoothed real-frame interval (median3), 0 if unseeded */
    int32_t  last_vo_handle;  /* +0x58: last VideoOut handle seen in GetFlipStatus */
    uint32_t dcb_calls;       /* +0x5c: total sceAgcDriverSubmitDcb calls */
    uint32_t sf_calls;        /* +0x60: total sceAgcDcbSetFlip calls */
    uint32_t last_sf_exec;    /* +0x64: c->exec_count at last sceAgcDcbSetFlip */
    uint32_t pad_calls;       /* +0x68: total scePadReadState calls observed */
    uint32_t skip_fence;      /* +0x6c: GPU compute fence missed deadline or next real frame arrived */
    uint32_t skip_gap;        /* +0x70: min_gap guard (< frame_us/2 since previous FG flip) */
    uint32_t skip_late;       /* +0x74: real frame already landed before SubmitFlip(buf[2]) */
    uint32_t skip_pend;       /* +0x78: flip queue pending > max_pending */
    uint32_t skip_rc;         /* +0x7c: sceVideoOutSubmitFlip returned non-zero */
    int32_t  pad_rx;          /* +0x80: latest right-stick X (-128..+127) */
    int32_t  pad_ry;          /* +0x84: latest right-stick Y (-128..+127) */
    int32_t  game_rx;         /* +0x88: right-stick X at previous frame submit */
    int32_t  game_ry;         /* +0x8c: right-stick Y at previous frame submit */
    uint32_t atw_calib_n;     /* +0x90: auto-calibration X sample count */
    uint32_t atw_calib_y;     /* +0x94: auto-calibration Y sample count */
    int32_t  atw_sens_x_q8;   /* +0x98: Q8 half-frame px per full right-stick X */
    int32_t  atw_sens_y_q8;   /* +0x9c: Q8 half-frame px per full right-stick Y */
    uint64_t fn_dcb_set_flip; /* late-resolved libSceAgc sceAgcDcbSetFlip (writable) */
    uint64_t reflex_eop_va;   /* PS5 Reflex / Anti-Lag: Frame N-1 EOP label VA */
    uint32_t reflex_eop_val;
    uint32_t reflex_prev_val;
    struct fg_held_slot held_q[4];
    uint64_t held_dcb[4];     /* DCB write cursor per held_q slot recorded at sceAgcDcbSetFlip */
    /* Host-only / infrequent telemetry */
    int32_t  pad_handle;      /* ScePad handle observed via scePadReadState */
    uint32_t sf_pkt0;         /* last PM4 header or "SMTH" marker */
    uint32_t sf_taken_over;   /* 1 = Smooth took over SetFlip; never mix back to GPU DCB flip */
    uint32_t vrr_probed;      /* 1 once probed */
    int32_t  vrr_on;          /* -1 unknown, 0 OFF, 1 ON */
    uint32_t vrr_rc;          /* sceVideoOutGetOutputStatusWithVrr rc */
    uint32_t vrr_flags;       /* raw[4] (+0x10 flags word) */
    uint16_t vrr_min_hz;      /* +0x30 VRR min Hz */
    uint16_t vrr_max_hz;      /* +0x32 VRR max Hz */
};
_Static_assert(sizeof(struct fg_pace_ctl) <= 0x300u, "fg_pace_ctl must fit in FG_SCHED_OFF..FG_DESC0_OFF (768 B)");
_Static_assert((sizeof(struct fg_pace_ctl) % sizeof(uint32_t)) == 0u, "fg_pace_ctl must be 4-byte aligned");

static inline uint32_t fg_sched_median3(uint32_t a, uint32_t b, uint32_t c) {
    if (a > b) { uint32_t t = a; a = b; b = t; }
    if (b > c) b = c;
    return a > b ? a : b;
}

static inline void fg_sched_reset_pacing(struct fg_pace_ctl *s) {
    if (!s) return;
    s->seen = 0u;
    s->paced_frame_us = 0u;
    s->prev_wait_us = FG_SCHED_WAIT_UNKNOWN;
    s->render_us[0] = 0u;
    s->render_us[1] = 0u;
    s->render_us[2] = 0u;
}

static inline void fg_sched_reset(struct fg_pace_ctl *s) {
    /* XOM-safe zeroing: volatile writes prevent LLVM from vectorizing
     * {0xffffffff, 0, 0, 0} into a RIP-relative .rodata.cst16 load. */
    volatile uint32_t *p = (volatile uint32_t *)(void *)s;
    unsigned i;
    for (i = 0u; i < (unsigned)(sizeof(*s) / sizeof(uint32_t)); i++)
        p[i] = 0u;
    *(volatile uint32_t *)&s->prev_wait_us = FG_SCHED_WAIT_UNKNOWN;
}

static inline uint32_t fg_sched_wait_us(uint64_t tsc, uint64_t submit_tsc, uint32_t tsc_khz) {
    if (!tsc_khz || tsc < submit_tsc)
        return FG_SCHED_WAIT_UNKNOWN;
    uint64_t ticks = tsc - submit_tsc;
    uint64_t max_ticks = (uint64_t)tsc_khz * 1000ull; /* 1 second */
    if (ticks >= max_ticks)
        return FG_SCHED_WAIT_UNKNOWN;
    return (uint32_t)((ticks * 1000ull) / (uint64_t)tsc_khz);
}

static inline uint32_t fg_sched_render_us(uint32_t dt_us, uint32_t wait_us, uint32_t prev_wait_us) {
    if (wait_us != FG_SCHED_WAIT_UNKNOWN && prev_wait_us != FG_SCHED_WAIT_UNKNOWN) {
        int64_t finished_dt = (int64_t)dt_us - (int64_t)wait_us + (int64_t)prev_wait_us;
        if (finished_dt > 0 && finished_dt < (int64_t)FG_SCHED_STALL_US)
            return (uint32_t)finished_dt;
    }
    return dt_us;
}

/* Feed a newly displayed real game frame (buf 0 or buf 1; never buf 2).
 * Returns the current median-filtered real frame interval, or 0 while warming up. */
static inline uint32_t fg_sched_on_real_flip(struct fg_pace_ctl *s,
                                             uint64_t proc_time_us,
                                             uint32_t wait_us) {
    uint64_t prev_us = s->last_real_us;
    if (prev_us) {
        if (proc_time_us <= prev_us)
            return s->paced_frame_us;
        uint64_t dt64 = proc_time_us - prev_us;
        if (dt64 >= (uint64_t)FG_SCHED_STALL_US) {
            s->seen = 0u;
            s->paced_frame_us = 0u;
        } else {
            uint32_t render_us = fg_sched_render_us((uint32_t)dt64, wait_us, s->prev_wait_us);
            s->render_us[s->seen++ % 3u] = render_us;
            if (s->seen >= 3u) {
                uint32_t med = fg_sched_median3(s->render_us[0], s->render_us[1], s->render_us[2]);
                if (med < FG_SCHED_MIN_FRAME_US)
                    med = FG_SCHED_MIN_FRAME_US;
                if (med > FG_SCHED_MAX_FRAME_US)
                    med = FG_SCHED_MAX_FRAME_US;
                s->paced_frame_us = med;
            }
        }
    }
    s->last_real_us = proc_time_us;
    s->prev_wait_us = wait_us;
    __atomic_fetch_add(&s->real_flips, 1u, __ATOMIC_RELEASE);
    return s->paced_frame_us;
}

/* Select the effective real-frame interval used to place buf[2] at the 50% midpoint.
 * On 60 Hz TVs (is_60hz != 0), keep the fixed base_frame_us VBlank cadence.
 * On 120 Hz / VRR, prefer the hardware flip-timed median (paced_frame_us), falling
 * back to avg_dt_us during initial warmup before 3 real flips have landed. */
static inline uint32_t fg_sched_select_frame_us(uint32_t base_frame_us,
                                                uint32_t paced_frame_us,
                                                uint32_t avg_dt_us,
                                                int is_60hz) {
    uint32_t frame_us = base_frame_us;
    if (is_60hz)
        return frame_us;
    if (paced_frame_us > 0u) {
        frame_us = paced_frame_us;
    } else if (avg_dt_us > 0u) {
        frame_us = avg_dt_us;
    }
    if (frame_us < FG_SCHED_MIN_FRAME_US)
        frame_us = FG_SCHED_MIN_FRAME_US;
    if (frame_us > FG_SCHED_MAX_FRAME_US)
        frame_us = FG_SCHED_MAX_FRAME_US;
    return frame_us;
}

/* Update Smooth 2x/3x pacing period from real GPU EOP readiness without
 * feeding pace_smooth_slot's own sleep duration back into a runaway ratchet:
 *   - When GPU was already finished on wakeup (eop_waited == 0), smoothly decay
 *     back toward base_us so full target FPS recovers immediately after load clears.
 *   - When GPU genuinely stalled pace_smooth_slot (eop_waited != 0), track the
 *     measured EOP-to-EOP delivery period dt_eop clamped to [base_us, 40000]. */
static inline uint32_t fg_sched_smooth_update(uint32_t cur_us, uint32_t base_us,
                                              int eop_waited, uint32_t dt_eop) {
    uint32_t target = base_us;
    if (cur_us < base_us || cur_us > 40000u)
        cur_us = base_us;
    if (eop_waited) {
        if (dt_eop <= base_us || dt_eop >= 42000u)
            return cur_us;
        target = (dt_eop > 40000u) ? 40000u : dt_eop;
    }
    return (cur_us * 3u + target) >> 2;
}

/* ---- Just-in-time input sampling (reflex=1, Smooth and MOTION at 60 Hz) ---------------------------
 * Whatever a frame waits for between scePadReadState and its flip is added input lag. fg_jit finds
 * out how long that is and spends it before the pad read instead, so the same frames reach the same
 * vblanks with fresher input. For every finished frame it knows
 *   slack: how early its interpolated frame was ready for the vblank it needed
 *   spare: how much longer than needed its commands took from the pad read to the GPU
 * and it caps how many frames are in flight. When that leaves the GPU without work it steps aside.
 * Times are the low 32 bits of the process time in us and only ever compared as signed
 * differences. Integer only, no globals, no .rodata: shared by fg_runtime.c and the host tests. */
#define FG_JIT_VBLANK_US   16683u
#define FG_JIT_PERIOD_US   33367u
#define FG_JIT_RING        8u       /* power of 2 */
#define FG_JIT_DEPTH       2u       /* pad read m waits until frame m - 2 has left the GPU */
#define FG_JIT_BUCKET      8u       /* frames per window entry: 8 x 8 frames = 2 s */
#define FG_JIT_MARGIN_US   3000     /* kept below the worst slack of the last 2 s */
#define FG_JIT_EXTRA_MAX   12000u   /* on top of it: grows to cover the hitches of this game, */
#define FG_JIT_EXTRA_LOW   3000u    /*   up to this with reflex=2, */
#define FG_JIT_EXTRA_FADE  12       /*   forgets 1/2^12 of what they needed per frame, 1/2^10 when late frames are filled, */
#define FG_JIT_EXTRA_DOWN  100u     /*   and it goes down by this per frame at most: 3 ms per second */
#define FG_JIT_HITCH_US    5000u    /* later than this = a hitch, not jitter */
#define FG_JIT_GATE_US     2500     /* GPU limited: commands arrive this early */
#define FG_JIT_SLIDE_US    500      /* a pad read moves later by this per frame, plus 1/16 of the way */
#define FG_JIT_SLIDE_GPU   3000     /* the same while the GPU sets an uneven pace anyway */
#define FG_JIT_LOCK_READS  16u
#define FG_JIT_DRY_US      45000u   /* no new frame for this long = nothing left between pad and flip */
#define FG_JIT_DRAIN_GAP   10000000u /* between two such checks; doubles when they come one after another */
#define FG_JIT_DRAIN_MAX   640000000u
#define FG_JIT_LOSS_US     184u     /* GPU limited: lost time per frame that is accepted, 0.6% */
#define FG_JIT_LOSS_MAX    100000u  /* this much more = step aside */
#define FG_JIT_REST        768u     /* frames to step aside for */
#define FG_JIT_RETRY       4800u    /* 3 minutes without stepping aside after it did not help */
#define FG_JIT_AHEAD       255u     /* 8 s */
/* The full build of the runtime fills the vblank a late frame misses (fill_hitch in fg_runtime.c). The compact
 * build (-DFG_ELASTIC=0) leaves that out to fit in the 12 KB that are always free. */
#ifndef FG_ELASTIC
#define FG_ELASTIC 1
#endif
/* The third build (-DFG_ELASTIC=1 -DFG_ONLY60=1) is the full one without everything that only exists for a 120 Hz
 * output. The room this gives holds the shaders that come after the one in the data page (fg_shkit.h). */
#ifndef FG_ONLY60
#define FG_ONLY60 0
#endif
#if FG_ONLY60 && !FG_ELASTIC
#error "FG_ONLY60 needs FG_ELASTIC"
#endif
#define FG_JIT_EVERY       8u       /* intervals kept for the log */
#define FG_JIT_SAME_US     1000     /* two pad reads this close belong to the same frame */
#define FG_FILL_SLOW_US    55000u   /* no fills while frames take longer than this on average: they cost GPU time */
#define FG_FILL_BACK_US    47500    /* the last fill stands for 3 vblanks at most, then the real frame comes back: queued so
                                     * late that whatever finishes from there on could not have had that vblank */
#define FG_FILL_BACK       4u       /* fg_jit.filled after that: so many vblanks were covered, one more after two fills */
#define FG_FILL_SPARE_US   700      /* a fill is queued this long before its vblank, its pass even sooner */
#define FG_FILL_REST       8u       /* 60 Hz build: a fill may stand for the interpolation once in this many frames */
#define FG_FILL_OFTEN      4u       /*   and so close together two of them mean that this game does it all the time */
#define FG_FILL_TIGHT_US   2000     /* 60 Hz build: less time than this besides its pass = show the real frame at once */
#define FG_JIT_MISSED      1000     /* a frame late without a stretch before it: stretch this much sooner */
#define FG_JIT_ENOUGH      20000    /* time to spare after a stretch: more = it came too soon, less = it was right */
#define FG_JIT_BIAS_MAX    8000
#define FG_EVEN_SLOW_US    34560u   /* fg_even=: a game that takes longer than this for a frame (28.9 a second) cannot fill two vblanks */
#define FG_JIT_TAIL_US     18000    /* more GPU time than this in the last commands of a frame: not only their end */

#define FG_JIT_CALL __attribute__((noinline))   /* smaller code than letting the compiler merge them */
/* The same for functions that call nothing: they save the few registers they use, and their callers save none. clang 18
 * breaks this promise in two cases, without a word, so the code must not have them:
 *  - an argument narrower than 64 bits (FG_JIT_ARG): the caller takes its register for untouched after the call;
 *  - a real call inside: the stack is evened out with "pop %rcx", and the rcx of the caller is gone. */
#if FG_ONLY60 && defined(__x86_64__)
#pragma clang diagnostic ignored "-Wexcessive-regsave"  /* it warns about inline functions too */
#define FG_JIT_LEAF __attribute__((noinline, no_caller_saved_registers))
#define FG_JIT_ARG uint64_t
#else
#define FG_JIT_LEAF FG_JIT_CALL
#define FG_JIT_ARG uint32_t
#endif

struct fg_jit {
    /* scalars first: one-byte offsets keep the injected code small */
    uint32_t ix;                   /* pad reads so far (index of the last one) */
    uint32_t done_ix;              /* index of the last finished frame */
    uint32_t w, gw;                /* frames recorded in ok_us / gate_ok */
    uint32_t lk_reads, lk_flips, lk_execs, last_execs, idle;
    uint32_t lock;                 /* 1 = one pad read per presented 3D frame: waiting allowed */
    uint32_t on;                   /* waiting was enabled at the last pad read */
    uint32_t off, off_ok;          /* pad index - frame counter */
    uint32_t proved;               /* off was confirmed by letting the pipeline run dry */
    uint32_t fails;                /* checks that failed: after 3 the pad read does not drive the frames, stay out */
    uint32_t drain_us, drain_gap;  /* time of the last such check, and until the next one */
    uint32_t gpu;                  /* 1 = the GPU, not the display, limits the frame rate */
    uint32_t busy_us;              /* smoothed GPU time per frame, interpolation included */
    uint32_t extra_us;             /* adaptive part of the margin, */
    uint32_t top[2];               /*   what the worst two hitches of the last minute needed, */
    uint32_t cheap;                /*   and not 0 = late frames are filled. One bit per frame: it had a copy of its own */
    uint32_t shy, shy_len;         /* so many frames are not filled any more, and how many the next time */
    uint32_t bad;                  /* leaky sum of the time lost to late frames or a starving GPU */
    uint32_t rest, rest_loss, retry; /* stepping aside, and whether it helped */
    uint32_t bad_n;                /* frames it took to build up */
    uint32_t ahead;                /* frames in a row with an impossible number of newer pad reads */
    int32_t  slack_us;             /* of the last finished frame, negative = late */
    uint32_t late, sleep_us, lag_us; /* telemetry: late frames, last wait, pad read -> on screen */
    uint32_t rel_us[FG_JIT_RING];  /* pad read time, by pad index */
    uint32_t done_us[FG_JIT_RING]; /* interpolation finished, by pad index */
    uint32_t ok_us[FG_JIT_RING];   /* display limited: latest harmless pad read, moved to index 0 */
    int32_t  gate_ok[FG_JIT_RING]; /* GPU limited: harmless delay after done_us[ix - FG_JIT_DEPTH] */
    uint32_t slot_ix[4];           /* held_q[i]: pad index of the frame, */
    uint32_t slot_sub_us[4];       /*   when its commands were submitted */
    uint32_t slot_gate_us[4];      /*   and how long they had waited for the GPU */
    /* full build only */
    uint32_t ready_us, every_ix;   /* last finished interpolation */
    uint32_t every_us[8];          /* last times between them */
    uint32_t pass_us;              /* smoothed time of one interpolation pass */
    uint32_t dst;                  /* generated buffer used last (0 or 1) */
    uint32_t stretched;            /* telemetry: late frames that were filled instead of repeating an image */
    uint32_t fill_on;              /* the next frame may still be late: watch the clock; 2 = the image is ready; 3 = shown */
    uint32_t filled;               /* the image on screen is a fill: the next one goes to t = 2/3; 2 = just queued.
                                    * 60 Hz build: how many fills in a row, or FG_FILL_BACK and more = the last one stood
                                    * too long and the real frame is back */
    uint32_t early, steps;         /* telemetry: frames whose end label was already reached when submitted, label steps left then */
    uint32_t over;                 /* telemetry: passes during which the GPU already finished work of the next frame */
    uint32_t fill_us;              /* do not look before this time */
    uint32_t rel_ex[FG_JIT_RING];  /* margin when the pad was read, by pad index */
    uint32_t mean_us;              /* smoothed time between finished interpolations */
    /* 60 Hz build only */
    uint32_t back;                 /* how far before the next real frame the image in generated buffer A lies, a float */
#if FG_ONLY60
    uint32_t back_b;               /*   and the one in B */
    uint32_t direct;               /* every_ix when a fill stood for the interpolation last */
    int32_t  bias_us;              /* stretch this much sooner (or later, negative) than the mean asks for */
    uint32_t owed;                 /* 2 = stretched, not measured yet; 1 = measured, not judged yet */
    uint32_t fill_cost;            /* smoothed time of a fill, from the look at the clock to its fence, and a quarter more */
    uint32_t lift_us;              /* daemon: a stretched frame moves the limits of all frames by a vblank; its own by this much */
#endif
};

/* The same pointer, but in the code a register "mid" bytes further on: the fields up to 128 bytes on both sides of that
 * take one-byte offsets instead of four. */
static inline struct fg_jit *fg_jit_at(const struct fg_jit *j, uint32_t mid) {
    const char *p = (const char *)j + mid;
    __asm__("" : "+r"(p));
    return (struct fg_jit *)(uintptr_t)(p - mid);
}

/* Forget what was learned about timing (not which pad read belongs to which frame). */
static inline void fg_jit_restart(struct fg_jit *j) {
    j->w = 0u;
    j->gw = 0u;
    j->bad = 0u;
    j->bad_n = 0u;
    j->rest = 0u;
    j->ahead = 0u;
    j->extra_us = 0u;
    j->top[0] = 0u;
    j->top[1] = 0u;
}

/* Every pad read: is there still exactly one per presented 3D frame? Menus and loading screens
 * flip without the upscaler or poll the pad freely and must not be delayed. */
static inline FG_JIT_CALL void fg_jit_lock(struct fg_jit *j, uint32_t flips, uint32_t execs) {
    j->idle = (execs == j->last_execs) ? j->idle + 1u : 0u;
    j->last_execs = execs;
    if (j->idle > 2u || j->lk_reads > flips - j->lk_flips + 5u) {
        j->lock = 0u;
        j->lk_reads = 0u;
    }
    if (j->lk_reads == 0u || j->lk_reads > FG_JIT_LOCK_READS) {
        if (j->lk_reads)
            j->lock = (execs - j->lk_execs - (FG_JIT_LOCK_READS - 2u)) <= 4u &&
                      (flips - j->lk_flips - (FG_JIT_LOCK_READS - 2u)) <= 4u;
        j->lk_reads = 0u;
        j->lk_execs = execs;
        j->lk_flips = flips;
    }
    j->lk_reads++;
    if (!j->lock) {
        j->off_ok = 0u;
        j->proved = 0u;
        j->lag_us = 0u;
    }
}

/* A frame reaches sceAgcDcbSetFlip: which pad read belongs to it? The offset between both counters
 * is constant and the smallest one ever seen is the true one (a pad read cannot come after). It only
 * grows when the game reads the pad for a frame it never shows: then, while the depth is capped, more
 * than one newer pad read keeps showing up. */
static inline FG_JIT_LEAF uint32_t fg_jit_frame_ix(struct fg_jit *j, FG_JIT_ARG flips_) {
    uint32_t flips = (uint32_t)flips_;
    uint32_t off = j->ix - flips;
    int32_t e = (int32_t)(off - j->off);
    if (e < 2 || !j->on || j->rest)
        j->ahead = 0u;
    else if (++j->ahead > FG_JIT_AHEAD)
        e = -1, off--;
    if (e < 0 || !j->off_ok) {
        j->off_ok = 1u;
        j->off = off;
        j->ahead = 0u;
        j->w = 0u;
        j->gw = 0u;
    }
    return flips + j->off;
}

/* The pipeline ran dry before pad read ix + 1: the last flipped frame used the last pad read. */
static inline void fg_jit_prove(struct fg_jit *j, uint32_t flips) {
    j->off = j->ix - flips;
    j->proved = 1u;
    j->fails = 0u;
    j->w = 0u;
    j->gw = 0u;
}

/* Never trade frame rate for latency: when the GPU sets the pace and keeps waiting for commands (loss = that time),
 * step aside for a while. As soon as that turns out not to save the GPU's time, the pad read was not the cause: carry
 * on, and try again much later. Not when the display sets the pace: measured on the console, stepping aside in heavy
 * zones gave more repeated images, not fewer, and 30 ms more lag; the limits in ok_us already give way there. */
static inline void fg_jit_watch(struct fg_jit *j, uint32_t loss) {
    if (j->rest) {
        uint32_t same;
        j->rest_loss += loss;
        same = (uint64_t)j->rest_loss * j->bad_n >= (uint64_t)j->bad * FG_JIT_REST;
        if (--j->rest && !same)
            return;
        if (same)
            j->retry = FG_JIT_RETRY;
        fg_jit_restart(j);
        return;
    }
    if (j->retry) {
        j->retry--;
        return;
    }
    j->bad += loss;
    if (j->bad <= FG_JIT_LOSS_US) {
        j->bad = 0u;
        j->bad_n = 0u;
        return;
    }
    j->bad -= FG_JIT_LOSS_US;
    j->bad_n++;
    if (j->bad > FG_JIT_LOSS_MAX) {
        j->rest = FG_JIT_REST;
        j->rest_loss = 0u;
    }
}

static inline int32_t fg_atw_clampi(int32_t v, int32_t lo, int32_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* The margin against hitches. need_us: how late this frame would have been without one (negative = not at all), so it
 * is learnt from hidden hitches too and does not have to fail to stay where it is. A late frame that is filled costs
 * less than the lag that would hide it: then only the second worst of the last half minute counts. When it repeats an
 * image, the worst of the last minutes does. */
static inline void fg_jit_margin(struct fg_jit *j, int32_t need_us) {
    /* 1 ms more, so the same hitch still fits when some of it was forgotten. What cannot be hidden asks for nothing. */
    uint32_t v = (uint32_t)need_us < FG_JIT_EXTRA_MAX ? (uint32_t)need_us + 1000u : 0u, i, cheap = FG_ELASTIC && j->cheap;
#pragma clang loop unroll(disable)
    for (i = 0u; i < 2u; i++)
        j->top[i] -= (j->top[i] >> (FG_JIT_EXTRA_FADE - cheap * 2u)) + (j->top[i] != 0u);
    if (v > j->top[0]) {
        j->top[1] = j->top[0];
        j->top[0] = v;
    } else if (v > j->top[1]) {
        j->top[1] = v;
    }
    v = j->top[cheap];
    if (v + FG_JIT_EXTRA_DOWN < j->extra_us)
        v = j->extra_us - FG_JIT_EXTRA_DOWN;
    j->extra_us = v;
}

#if FG_ONLY60
/* A late frame can only be filled with vectors of its own (copy stage 4). There is one other way not to repeat an image,
 * without them and also at stage 4 when the game is slow all the time (its fills stop then: shy, FG_FILL_SLOW_US): two
 * generated ones (1/3 and 2/3) for the frame that is ready now, when the next one will not make it in two vblanks. Not
 * for a frame that comes after a fill. Nothing that is known at this moment tells it better than the mean time between frames, plus a
 * threshold that learns: was the last stretch right? With it the next frame has one more vblank to spare. A little
 * sooner after every frame that was late without one. slack_us: before the pass. on_real: a real frame is on screen
 * and nothing is queued, so both generated buffers are free.
 * even_us (fg_even=, 0 = as always): while the game is too slow for two vblanks a frame, some frames have to take three,
 * as three even images or as one image that stands twice. Keep this much more time in hand then: in the trace of the
 * console nearly every late frame is one whose pass took 10 or 25 ms instead of 2.5, and nothing tells that before. */
static inline uint32_t fg_jit_stretch(struct fg_jit *j, int32_t slack_us, uint32_t on_real, int32_t even_us) {
    int32_t s = slack_us - (int32_t)j->pass_us, b = j->bias_us;
    uint32_t to = 0u;
    if (j->mean_us < FG_EVEN_SLOW_US)
        even_us = 0;
    if (j->owed)
        b -= (s - even_us - FG_JIT_ENOUGH) >> 2;
    else if (s < 0)
        b += FG_JIT_MISSED;
    if (b > FG_JIT_BIAS_MAX)
        b = FG_JIT_BIAS_MAX;
    j->bias_us = b;
    while (s < 0)
        s += (int32_t)FG_JIT_VBLANK_US;
    if (on_real && s + (int32_t)FG_JIT_PERIOD_US < (int32_t)j->mean_us + b + even_us) {
        j->stretched++;
        to = 2u;
    }
    return j->owed = to;
}
#endif

/* The interpolation of held slot qi is finished at now_us, slack_us before the vblank it needed (negative = late).
 * filled: that vblank shows a fill, and slack_us is the time to the next one; 2 = finished while the fill was made;
 * FG_FILL_BACK: so many vblanks were covered.
 * 60 Hz build: filled = how many vblanks were covered; + FG_FILL_DIRECT = no interpolation, the real frame comes next. */
#define FG_FILL_DIRECT 8u
#if FG_ONLY60
#define FG_JIT_LATE(j) fg_jit_at(j, 0x140u)
#else
#define FG_JIT_LATE(j) (j)
#endif
static inline FG_JIT_CALL void fg_jit_measure(struct fg_jit *j, uint32_t qi, int32_t slack_us, uint32_t now_us,
                                               uint32_t filled) {
    struct fg_jit *jl = FG_JIT_LATE(j);
    uint32_t ix = jl->slot_ix[qi], i = ix % FG_JIT_RING, k, late = 0u, lost;
    uint32_t sub = jl->slot_sub_us[qi], rel = j->rel_us[i], total = sub - rel;
    int32_t gate = (int32_t)jl->slot_gate_us[qi], spare, v;
    int32_t idle = (int32_t)(sub - j->done_us[(ix - 1u) % FG_JIT_RING]);

#if FG_ELASTIC
    k = now_us - jl->ready_us;
    jl->ready_us = now_us;
    if (k < 100000u) {              /* a pause says nothing */
        jl->every_us[jl->every_ix++ % FG_JIT_EVERY] = k;
        jl->mean_us = (jl->mean_us * 7u + k) >> 3;
    }
    j->shy -= j->shy != 0u;
#endif
    /* One long frame must not look like a trend. Unsigned: sub may be of another frame, even hours old. */
    k = now_us - sub;
    if (k > j->busy_us + 6000u)
        k = j->busy_us + 6000u;
    j->busy_us += (uint32_t)((int32_t)(k - j->busy_us) >> 3);
    k = j->busy_us > FG_JIT_PERIOD_US + 400u - j->gpu * 800u;
    if (k != j->gpu) {
        j->gpu = k;
        j->rest = 0u;               /* only the GPU limited case steps aside, and only it counts that down */
        j->w = 0u;
        j->gw = 0u;
    }
    j->done_us[i] = now_us;
    __atomic_store_n(&j->done_ix, ix, __ATOMIC_RELEASE);
    if (j->ix - ix >= FG_JIT_RING - 1u || total > 400000u)
        return;

#if FG_ONLY60
    /* From here on slack_us is the time to the vblank the fill took. */
    slack_us -= (int32_t)((filled & (FG_FILL_DIRECT - 1u)) * FG_JIT_VBLANK_US);
    if (filled) {
        /* Finished before that vblank: the fill hardly had to be. Once in a while that costs nothing, the real frame just
         * follows it. A game that keeps finishing in the last moment would get fills only: leave its next frames alone,
         * twice as many after each one like that. Fills that were needed clear it. */
        if (slack_us <= 0)
            j->shy_len >>= 2;
        else if (jl->every_ix - jl->direct > FG_FILL_OFTEN + j->shy_len)
            j->shy_len = 0u;
        else
            j->shy = j->shy_len = (uint8_t)(j->shy_len * 2u + 2u);
    }
#elif FG_ELASTIC
    /* Was the fill right? A frame that was finished before the fill itself may have been on time without it, and a
     * game that always finishes just in time would lose a vblank every time. Leave the next frames alone, twice as
     * many after each one like that; a few fills that were needed clear it. */
    if (filled) {
        slack_us -= (int32_t)FG_JIT_VBLANK_US;
        if (filled == 2u)
            j->shy = j->shy_len = (j->shy_len * 2u + 2u) & 1023u;
        else
            j->shy_len >>= 2;
    }
#else
    (void)filled;
#endif
    j->slack_us = slack_us;
    k = 0u;                         /* how far everything after this frame moves */
    fg_jit_margin(j, (int32_t)jl->rel_ex[i] - slack_us);
    if (slack_us < 0) {
        late = (uint32_t)-slack_us;
        k = (late / FG_JIT_VBLANK_US + 1u) * FG_JIT_VBLANK_US;
#if !FG_ONLY60
        slack_us += (int32_t)k;
#endif
        j->late++;
    }
#if FG_ONLY60
    if (filled & FG_FILL_DIRECT)    /* the fill stood for the interpolation: the sequence did not move */
        k = (filled - FG_FILL_DIRECT - 1u) * FG_JIT_VBLANK_US;
    slack_us += (int32_t)k;
    if (jl->owed) {                  /* this frame is stretched */
        jl->owed = 1u;
        k += FG_JIT_VBLANK_US;
    }
#endif
    /* The whole sequence moves on by the vblanks it missed, and all earlier limits with it. */
    for (i = 0u; i < FG_JIT_RING; i++)
        j->ok_us[i] += k;
    if (j->gpu) {
        /* how long the GPU waited for these commands, except while they were held back here */
        lost = (uint32_t)idle - (uint32_t)gate - 1000u;
        fg_jit_watch(j, lost < 60000u ? lost : 0u);
    }
    j->lag_us = now_us - rel + (uint32_t)slack_us + FG_JIT_VBLANK_US;

    if (j->gpu) {
        /* Commands that queued for the GPU could have started later; an idle GPU wanted them earlier. */
        v = (int32_t)(rel - j->done_us[(ix - FG_JIT_DEPTH) % FG_JIT_RING]);
        if (gate <= 0 && idle > 0)
            gate = -idle;
        j->gate_ok[j->gw++ % FG_JIT_RING] = v + gate - FG_JIT_GATE_US;
        return;
    }
    if (late > FG_JIT_HITCH_US)
        return;                     /* one hitch says nothing about the next 2 s */
    spare = slack_us - FG_JIT_MARGIN_US - (int32_t)j->extra_us;
    rel += (uint32_t)spare - ix * FG_JIT_PERIOD_US;
#if FG_ONLY60
    if (jl->owed)                   /* without it the pad is read up to a vblank too early for the next FG_JIT_RING frames */
        rel += jl->lift_us;
#endif
    i = (j->w / FG_JIT_BUCKET) % FG_JIT_RING;
    if (j->w++ % FG_JIT_BUCKET == 0u || (int32_t)(rel - j->ok_us[i]) < 0)
        j->ok_us[i] = rel;
}

/* Is the pad read setting the pace right now? If not, the upscaler hook has to. */
static inline uint32_t fg_jit_paces(const struct fg_jit *j, uint32_t now_us) {
    return j->on && j->proved && !j->rest && now_us - j->rel_us[j->ix % FG_JIT_RING] < 150000u;
}

/* Next pad read (index ix + 1): how long to wait from now_us on, <= 0 = go. *pending = 1 while the
 * answer still depends on frame ix + 1 - FG_JIT_DEPTH finishing.
 * pace_max (60 Hz build, us, below FG_JIT_PERIOD_US = as always): a pad read may come a period and SLIDE after the last one,
 * not later. While the game needs longer than that for a frame, the limit is always over already: there is no wait at all,
 * one frame more than needed stands in front of the GPU, and the commands of the next frame come just when the GPU is done
 * with this one. In the trace of the console our pass then takes 10 or 25 ms instead of 2.5, and nearly every late frame
 * is one of those. With pace_max the limit goes by the time the game really takes, up to that much. */
static inline FG_JIT_CALL int32_t fg_jit_wait_us(const struct fg_jit *j, uint32_t now_us, uint32_t *pending, uint32_t pace_max) {
#if FG_ONLY60
    j = fg_jit_at(j, 0x80u);
#endif
    uint32_t k, n, m = j->ix + 1u, dep = m - FG_JIT_DEPTH;
    int32_t cap = (int32_t)(j->rel_us[j->ix % FG_JIT_RING] - now_us), t, d;
    *pending = 0u;
    if (!j->proved || j->rest)
        return 0;
#if FG_ONLY60
    k = j->busy_us > j->mean_us ? j->busy_us : j->mean_us;  /* or every pad read comes a little earlier, until the queue is full */
    if (!j->gpu) {
        if (k > pace_max)
            k = pace_max;
        if (k < FG_JIT_PERIOD_US)
            k = FG_JIT_PERIOD_US;
        k -= FG_JIT_SLIDE_GPU - FG_JIT_SLIDE_US;
    }
    cap += (int32_t)k + FG_JIT_SLIDE_GPU;
#else
    (void)pace_max;
    cap += j->gpu ? (int32_t)j->busy_us + FG_JIT_SLIDE_GPU : (int32_t)FG_JIT_PERIOD_US + FG_JIT_SLIDE_US;
#endif
    if ((int32_t)(__atomic_load_n(&j->done_ix, __ATOMIC_ACQUIRE) - dep) < 0) {
        *pending = 1u;
        return cap;
    }
    t = (int32_t)(j->done_us[dep % FG_JIT_RING] - now_us);
    /* The last frame had more than a vblank to spare: that much is only lag, start this one later. */
    if (!j->gpu && j->slack_us > (int32_t)FG_JIT_VBLANK_US)
        t += j->slack_us - (int32_t)FG_JIT_VBLANK_US;
    if (j->gpu) {
        d = j->gate_ok[0];
        for (k = 1u; k < FG_JIT_RING; k++)
            if (j->gate_ok[k] < d)
                d = j->gate_ok[k];
        if (d > 0 && j->gw >= FG_JIT_RING)
            t += d;
    } else if (j->w) {
        n = (j->w - 1u) / FG_JIT_BUCKET;
        now_us -= m * FG_JIT_PERIOD_US;
        d = (int32_t)(j->ok_us[0] - now_us);
        for (k = 1u; k <= n && k < FG_JIT_RING; k++)
            if ((int32_t)(j->ok_us[k] - now_us) < d)
                d = (int32_t)(j->ok_us[k] - now_us);
        if (d > t)
            t = d;
        if (t > cap) {
            d = (t - cap) >> 4;
            cap += d < 1000 ? d : 1000;
        }
    }
    return t < cap ? t : cap;
}

/* Daemon side: is the output 120 Hz although nothing in the game says so? Every flip lands on a vblank, so at 60 Hz
 * the time between two of them is a whole number of 16.7 ms, and at 120 Hz it is often half a vblank off. Fed with the
 * newest flip the game saw (fg_rt_ctx.flip_st_raw[0] and [1], low words), as often as the daemon likes. 1 = 120 Hz.
 * It never says so at 60 Hz, also not with repeated or lost images; at 120 Hz it needs 24 readings, less than half a
 * minute at one per second, and cannot tell while every single frame takes an even number of vblanks. */
struct fg_hz_watch {
    uint32_t count, us, n, half;
};
static inline int fg_hz_seen_120(struct fg_hz_watch *h, uint32_t count, uint32_t us) {
    uint32_t d = us - h->us, had = h->count, r = d % FG_JIT_VBLANK_US;
    if (count == had)
        return 0;
    h->count = count;
    h->us = us;
    if (!had || d - 1u >= 3000000u)     /* the first one, a pause: the clocks drift 21 us a second */
        return 0;
    h->n++;
    h->half += r - FG_JIT_VBLANK_US / 4u < FG_JIT_VBLANK_US / 2u;
    if (h->n < 24u)
        return 0;
    d = h->half;
    h->n = 0u;
    h->half = 0u;
    return d >= 6u;
}

/* Convert a Q8 signed fixed-point value (256 = 1.0f) to IEEE-754 float32 bits
 * using pure integer math (100% XOM-safe: zero .rodata float literals). */
static inline uint32_t fg_q8_to_f32_bits(int32_t q8) {
    if (q8 == 0)
        return 0u;
    uint32_t sign = (q8 < 0) ? 0x80000000u : 0u;
    uint32_t mag = (q8 < 0) ? (0u - (uint32_t)q8) : (uint32_t)q8;
    int lz = __builtin_clz(mag);
    uint32_t exp = (uint32_t)(150 - lz);
    uint32_t mant = (lz < 8) ? (mag >> (8 - lz)) : (mag << (lz - 8));
    return sign | (exp << 23) | (mant & 0x007fffffu);
}

/* Convert IEEE-754 float32 bits to Q8 signed integer (clamped to [-32768..+32767] px),
 * pure integer math (zero .rodata). Returns 0 for NaN/Inf/huge sentinels. */
static inline int32_t fg_f32_bits_to_q8(uint32_t bits) {
    uint32_t e = ((bits >> 23) & 0xffu) - 119u; /* exp in [-8..+12] -> exp_raw in [119..139] */
    if (e > 20u)
        return 0;
    uint32_t mag = ((bits & 0x007fffffu) | 0x00800000u) >> (23u - e);
    return (bits & 0x80000000u) ? -(int32_t)mag : (int32_t)mag;
}

/* Single-axis ATW sensitivity auto-calibration helper (compact X/Y sharing). */
static inline void fg_atw_update_axis(int32_t *sens, uint32_t *cnt,
                                      int32_t stick, int32_t mv_q8, int32_t max_px) {
    uint32_t amv = (mv_q8 < 0) ? (0u - (uint32_t)mv_q8) : (uint32_t)mv_q8;
    if ((amv - 769u) < (250u * 256u - 769u) && (uint32_t)(stick + 24) > 48u) {
        int32_t est = fg_atw_clampi((mv_q8 * 128) / stick,
                                    -max_px * 256, max_px * 256);
        *sens = (*cnt == 0u) ? est : ((*sens * 15 + est) / 16);
        (*cnt)++;
    }
}

/* Auto-calibrate camera sensitivity directly from measured half-frame background MV
 * (mv_dx_q8, mv_dy_q8 in Q8 output px) vs right-stick deflection (rx, ry in -128..+127). */
static inline void fg_atw_update_calib(struct fg_pace_ctl *s,
                                       int32_t rx, int32_t ry,
                                       int32_t mv_dx_q8, int32_t mv_dy_q8) {
    fg_atw_update_axis(&s->atw_sens_x_q8, &s->atw_calib_n, rx, mv_dx_q8, 120);
    fg_atw_update_axis(&s->atw_sens_y_q8, &s->atw_calib_y, ry, mv_dy_q8, 90);
}

static inline uint32_t fg_atw_axis_nudge_bits(uint32_t calib, int32_t live, int32_t game,
                                              int32_t sens_q8, int32_t max_px) {
    int32_t d_q8 = 0;
    if (calib >= 8u) {
        int32_t ds = live - game;
        if ((uint32_t)(ds + 6) > 12u)
            d_q8 = fg_atw_clampi((ds * sens_q8) / 256,
                                 -max_px * 256, max_px * 256);
    }
    return fg_q8_to_f32_bits(d_q8);
}

/* Compute background-only ATW nudge (IEEE-754 float32 bits) from the delta right-stick
 * input between the previous frame and live hardware pad state. */
static inline void fg_atw_compute_nudge_bits(const struct fg_pace_ctl *s,
                                             int32_t live_rx, int32_t live_ry,
                                             uint32_t *out_dx_bits, uint32_t *out_dy_bits) {
    *out_dx_bits = fg_atw_axis_nudge_bits(s->atw_calib_n, live_rx, s->game_rx, s->atw_sens_x_q8, 24);
    *out_dy_bits = fg_atw_axis_nudge_bits(s->atw_calib_y, live_ry, s->game_ry, s->atw_sens_y_q8, 18);
}
