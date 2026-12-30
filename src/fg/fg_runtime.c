/* fg_runtime.c -- position-independent C runtime injected into a clean PF_X
 * cave for Frame Generation (RDNA2 MCFG compute shader + adaptive pacing). */
#include "fg_runtime.h"
#include "fg_sched.h"
#include "fg_copy.h"
#include "fg_shkit.h"
#include "fg_lane.h"
#ifndef FG_TINT                         /* a build of its own, put in only when somebody asks for what fg_tint.h does */
#define FG_TINT 0
#endif
#if FG_TINT
#include "fg_tint.h"
#endif

_Static_assert(__builtin_offsetof(struct fg_jit, filled) == __builtin_offsetof(struct fg_jit, fill_on) + 4u &&
               __builtin_offsetof(struct fg_jit, fill_on) % 8u == 0u, "fill_on/filled are cleared together");
/* Descriptor table of a pass: of the odd ones this far behind the other. */
#define FG_DESC_XOR (FG_ONLY60 ? 1ull << FG_SH_DESC_SHIFT : 0x300ull)
_Static_assert((FG_DESC0_OFF ^ 0x300ull) == FG_DESC1_OFF && !(FG_DESC0_OFF & (1u << FG_SH_DESC_SHIFT)), "DESC0/DESC1 xor toggle");
_Static_assert(FG_SCHED_OFF + sizeof(struct fg_pace_ctl) <= FG_DESC0_OFF,
               "fg_pace_ctl overlaps FG_DESC0_OFF");
_Static_assert(FG_SHADER_OFF + sizeof(((struct fg_rt_syms *)0)->shader_code) <= FG_CB0_OFF,
               "shader_code overlaps FG_CB0_OFF");
_Static_assert(FG_COPY_OFF >= FG_JIT_OFF + sizeof(struct fg_jit) &&
               FG_COPY_SLOT_OFF + FG_COPY_SLOTS * 256u <= FG_BUF3_OFF - FG_SCRATCH_OFF, "fg_copy scratch");
_Static_assert(FG_RT_SYMS_RVA - FG_RT_CTRL_RVA == sizeof(struct fg_rt_ctrl),
               "fg_rt_ctrl must immediately precede fg_rt_syms in RELRO");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, pad_ry) == __builtin_offsetof(struct fg_pace_ctl, pad_rx) + 4u, "pad_rx/ry adjacent");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, game_ry) == __builtin_offsetof(struct fg_pace_ctl, game_rx) + 4u, "game_rx/ry adjacent");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, atw_calib_y) == __builtin_offsetof(struct fg_pace_ctl, atw_calib_n) + 4u, "atw_calib adjacent");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, atw_sens_y_q8) == __builtin_offsetof(struct fg_pace_ctl, atw_sens_x_q8) + 4u, "atw_sens adjacent");
#if FG_ONLY60
_Static_assert(__builtin_offsetof(struct fg_jit, back_b) == __builtin_offsetof(struct fg_jit, back) + 4u, "back/back_b adjacent");
#endif
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, skip_gap)  == __builtin_offsetof(struct fg_pace_ctl, skip_fence) + 4u,  "skip_gap contiguous");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, skip_late) == __builtin_offsetof(struct fg_pace_ctl, skip_fence) + 8u,  "skip_late contiguous");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, skip_pend) == __builtin_offsetof(struct fg_pace_ctl, skip_fence) + 12u, "skip_pend contiguous");
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, skip_rc)   == __builtin_offsetof(struct fg_pace_ctl, skip_fence) + 16u, "skip_rc contiguous");

typedef int32_t  (*fn_vo_cfg_t)(int32_t, int32_t, int32_t, int32_t, int32_t);
typedef int32_t  (*fn_reg_bufs2_t)(int32_t, int32_t, int32_t, const void *, int32_t, const void *, int32_t, void *);
typedef int32_t  (*fn_unreg_bufs_t)(int32_t, int32_t);
typedef int32_t  (*fn_submit_flip_t)(int32_t, int32_t, int32_t, int64_t);
typedef int32_t  (*fn_get_flip_st_t)(int32_t, void *);
typedef int32_t  (*fn_set_flip_rate_t)(int32_t, int32_t);
typedef void    *(*fn_upscaler_exec_t)(void *, void *, void *);
typedef int32_t  (*fn_alloc_dmem_t)(int64_t, int64_t, uint64_t, uint64_t, int32_t, int64_t *);
typedef int32_t  (*fn_map_dmem_t)(void **, uint64_t, int32_t, int32_t, int64_t, uint64_t);
typedef uint64_t (*fn_dmem_size_t)(void);
typedef uint64_t (*fn_proc_time_us_t)(void);
typedef int32_t  (*fn_agc_compute_t)(uint32_t pipe_id, const void *submit_info);
typedef int32_t  (*fn_pth_create_t)(void **, const void *, void *(*)(void *), void *, const char *);
typedef int32_t  (*fn_usleep_t)(uint32_t);
typedef int32_t  (*fn_pad_read_t)(int32_t, void *, int32_t);
typedef int64_t  (*fn_submit_dcb_t)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
typedef uint32_t *(*fn_dcb_set_flip_t)(void *, uint32_t, int32_t, uint32_t, int64_t);

struct agc_submit_info {
    uint64_t cmd_va;
    uint32_t num_dwords;
    uint32_t flags;
};

struct dcb_probe {
    volatile struct fg_held_slot *slot;
    uint64_t eop_va;
    uint32_t eop_val;
};

/* Only use FG_LEAF on strictly zero-call pure leaf functions (x86_64-sie-ps5
 * rejects preserve_most, while no_caller_saved_registers is a standard x86
 * attribute that never fires -Wexcessive-regsave when the callee makes 0 calls). */
#define FG_LEAF __attribute__((noinline, no_caller_saved_registers))
#define FG_NOINLINE __attribute__((noinline))
/* Leaf functions of the 60 Hz build only; the other two builds stay as they were, byte for byte. See FG_JIT_LEAF for what
 * such a function must not do. */
#if FG_ONLY60
#define FG_LEAF60 FG_LEAF
#else
#define FG_LEAF60 FG_NOINLINE
#endif
/* The installer (fg_host.c) does not put a runtime into the game without these functions, so the 60 Hz build, where every
 * byte counts, does not ask again. */
#if FG_ONLY60
#define FG_NO_FN(fn) 0
#else
#define FG_NO_FN(fn) (!(fn))
#endif
/* A function with one caller: the 60 Hz build is smaller with it inside that one, the other two without. */
#if FG_ONLY60
#define FG_ONCE static inline __attribute__((always_inline))
#define FG_APART static FG_NOINLINE     /* the other way round */
#else
#define FG_ONCE static FG_NOINLINE
#define FG_APART static inline
#endif

/* scePadRead is only hooked by the installer for a console without execute-only memory, which never takes the 60 Hz build. */
#if FG_ONLY60
#define FG_PAD_READ_HOOK "fg_hook_pad_read_state"
#else
#define FG_PAD_READ_HOOK "fg_hook_pad_read"
#endif
__asm__(
    ".section .text.entry,\"ax\",@progbits\n"
    ".p2align 3\n"
    "fg_entry_table:\n"
    "  jmp fg_hook_reg_bufs2\n"
    "  .p2align 3\n"
    "  jmp fg_hook_submit_flip\n"
    "  .p2align 3\n"
    "  jmp fg_hook_taa2u_exec\n"
    "  .p2align 3\n"
    "  jmp fg_hook_pssr_exec\n"
    "  .p2align 3\n"
    "  jmp fg_hook_set_flip_rate\n"
    "  .p2align 3\n"
    "  jmp fg_hook_get_flip_status\n"
    "  .p2align 3\n"
    "  jmp fg_hook_pad_read_state\n"
    "  .p2align 3\n"
    "  jmp " FG_PAD_READ_HOOK "\n"
    "  .p2align 3\n"
    "  jmp fg_hook_submit_dcb\n"
    "  .p2align 3\n"
    "  jmp fg_hook_dcb_set_flip\n"
    "  .p2align 3\n"
    ".previous\n"
);

#if FG_ONLY60
#define FG_SYMS_FN inline         /* only in fg_env: the immediate must be in the blob once */
#else
#define FG_SYMS_FN FG_LEAF
#endif
/* PS5 .text is execute-only (XOM): return fg_rt_syms via a single host-patched
 * movabsq immediate of (base + profile->fg_rt_syms_rva) so one blob serves all builds. */
static FG_SYMS_FN const struct fg_rt_syms *fg_syms(void) {
    uintptr_t syms_va;
    __asm__("movabsq $" FG_RT_BASE_MAGIC_ASM ", %0" : "=r"(syms_va));
    return (const struct fg_rt_syms *)syms_va;
}
static inline struct fg_rt_ctx *fg_ctx(const struct fg_rt_syms *s) {
    return (struct fg_rt_ctx *)(uintptr_t)s->base;
}
static inline const volatile struct fg_rt_ctrl *fg_ctrl(const struct fg_rt_syms *s) {
    return (const volatile struct fg_rt_ctrl *)((const char *)s - sizeof(struct fg_rt_ctrl));
}
#if !FG_ONLY60
static FG_NOINLINE struct fg_pace_ctl *fg_sched(const struct fg_rt_ctx *c) {
    uint64_t va = __atomic_load_n(&c->fg_buf_va, __ATOMIC_ACQUIRE);
    return va ? (struct fg_pace_ctl *)(uintptr_t)(va + FG_SCRATCH_OFF + FG_SCHED_OFF) : (struct fg_pace_ctl *)0;
}
#endif
/* What every hook starts with. The 60 Hz build has it in one place, and both answers come back in registers. */
#if FG_ONLY60
struct fg_env {
    const struct fg_rt_syms *s;
    struct fg_pace_ctl *sched;
};
static FG_LEAF struct fg_env fg_env(void) {
    struct fg_env e;
    uint64_t va;
    e.s = fg_syms();
    va = __atomic_load_n(&fg_ctx(e.s)->fg_buf_va, __ATOMIC_ACQUIRE);
    if (va)
        va += FG_SCRATCH_OFF + FG_SCHED_OFF;
    e.sched = (struct fg_pace_ctl *)(uintptr_t)va;
    return e;
}
#define FG_ENV(s, sched) \
    const struct fg_env env_ = fg_env(); \
    const struct fg_rt_syms *s = env_.s; \
    struct fg_pace_ctl *sched = env_.sched
#define fg_syms() (fg_env().s)
#define fg_sched(c) (fg_env().sched)
#else
#define FG_ENV(s, sched) \
    const struct fg_rt_syms *s = fg_syms(); \
    struct fg_pace_ctl *sched = fg_sched(fg_ctx(s))
#endif
#define VALID_VA(va) (((va) >> 20) != 0ull && ((va) >> 47) == 0ull && ((va) & 3ull) == 0ull)
static FG_LEAF int valid_va(uint64_t va) {
    return VALID_VA(va);
}
static inline int is_reg(const struct fg_rt_ctx *c) {
    return (__atomic_load_n(&c->reg_state, __ATOMIC_ACQUIRE) & FG_BUFFER_REGISTERED) != 0u;
}
static inline int is_fg_buf(int32_t cb) {
    return (uint32_t)(cb - FG_BUF_IDX_A) <= 1u;
}
#if FG_ONLY60
/* The same question for the 60 Hz build, target included: 60 Hz output, SetFlipRate(1), and a target of 30 fps or none
 * (more than 28 ms, 0 = none). Otherwise it stands aside, exactly as if Frame Generation was switched off. */
static FG_LEAF int is_60hz_mode(const struct fg_rt_ctx *c) {
    uint32_t g_us = *(const volatile uint32_t *)((const char *)c + (FG_TARGET_FT_US_RVA - FG_RT_CTX_RVA));
    return *(const volatile uint32_t *)((const char *)c - (FG_RT_CTX_RVA - FORCE120_STATUS_RVA)) != 1u &&
           *(const volatile int32_t *)&c->game_flip_rate == 1 && g_us - 1u >= 28000u;
}
#else
static FG_LEAF int is_60hz_mode(const struct fg_rt_ctx *c, uint32_t base_us) {
    /* True ONLY on real 60 Hz TVs (SetFlipRate(1) at 30 FPS). On 120 Hz HDMI
     * (force120_status==1 or rate==3) always use full 120 Hz symmetric pacing. */
    if (*(const volatile uint32_t *)((const char *)c - (FG_RT_CTX_RVA - FORCE120_STATUS_RVA)) == 1u)
        return 0;
    return *(const volatile int32_t *)&c->game_flip_rate == 1 && base_us > 28000u;
}
#endif
static FG_LEAF60 int pace_ready(const struct fg_rt_syms *s, const struct fg_rt_ctx *c) {
    return fg_ctrl(s)->fg_paused == 0u && is_reg(c) &&
           __atomic_load_n(&c->pace_started, __ATOMIC_ACQUIRE) == 1u &&
           c->pace_thr_rc == 0;
}
#if FG_ONLY60
static FG_NOINLINE int pace_active(const struct fg_rt_syms *s, const struct fg_rt_ctx *c) {
    return is_60hz_mode(c) && pace_ready(s, c);
}
#else
#define pace_active pace_ready
#endif
static FG_LEAF60 int ok_vel_dim(FG_JIT_ARG w, FG_JIT_ARG h) {
    return ((uint32_t)w - 640u) <= 3200u && ((uint32_t)h - 360u) <= 1800u;
}
static FG_LEAF uint32_t td_dim2d(const volatile uint32_t *td, uint32_t *out_h) {
    if (!td || !td[0] || (td[3] >> 28) != 9u) /* SQ_RSRC_IMG_2D */
        return 0u;
    *out_h = ((td[2] >> 14) & 0x3fffu) + 1u;
    return (((td[2] & 0xfffu) << 2) | ((td[1] >> 30) & 3u)) + 1u;
}
static inline void copydw(volatile void *dst, const volatile void *src, uint32_t n) {
    __asm__ volatile("rep movsl" : "+D"(dst), "+S"(src), "+c"(n) :: "memory");
}
/* n words to a, and the n after them to b */
static inline __attribute__((unused)) void copydw2(volatile void *a, volatile void *b, const volatile void *src, uint32_t n) {
    uint32_t left = n;
    __asm__ volatile("rep movsl" : "+D"(a), "+S"(src), "+c"(left) :: "memory");
    __asm__ volatile("rep movsl" : "+D"(b), "+S"(src), "+c"(n) :: "memory");
}
static inline void zerodw(volatile void *dst, uint32_t n) {
    uint32_t z = 0u;
    __asm__ volatile("rep stosl" : "+D"(dst), "+c"(n) : "a"(z) : "memory");
}
enum { SKIP_FENCE = 0u, SKIP_GAP = 1u, SKIP_LATE = 2u, SKIP_PEND = 3u, SKIP_RC = 4u };
static inline void note_skip(struct fg_rt_ctx *c, struct fg_pace_ctl *sched, uint32_t why) {
    (&sched->skip_fence)[why]++;
    c->fg_skip_cnt++;
}
#if FG_ONLY60
#define FG_DRAIN(s, c, sched) drain_held_q(s, c, sched)
static FG_NOINLINE void drain_held_q(const struct fg_rt_syms *s, struct fg_rt_ctx *c, struct fg_pace_ctl *sched) {
#else
#define FG_DRAIN(s, c, sched) drain_held_q(s, c)
static FG_NOINLINE void drain_held_q(const struct fg_rt_syms *s, struct fg_rt_ctx *c) {
    struct fg_pace_ctl *sched = fg_sched(c);
#endif
    if (!sched || FG_NO_FN(s->fn_usleep)) return;
    volatile uint32_t *fence = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_FENCE_OFF));
    uint32_t spins = 0u;
    __atomic_store_n(&sched->held_flush, 1u, __ATOMIC_SEQ_CST);
    while (spins++ < 1000u) {
        if (__atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE) ==
            __atomic_load_n(&sched->held_tail, __ATOMIC_ACQUIRE) &&
            __atomic_load_n(&sched->pace_busy, __ATOMIC_ACQUIRE) == 0u &&
            *fence >= __atomic_load_n(&c->pending_seq, __ATOMIC_ACQUIRE))
            break;
        ((fn_usleep_t)(uintptr_t)s->fn_usleep)(200u);
    }
    __atomic_store_n(&sched->held_flush, 0u, __ATOMIC_RELEASE);
}
#if !FG_ONLY60
static FG_NOINLINE uint32_t target_frame_us(const struct fg_rt_ctx *c) {
    uint32_t g_us = *(const volatile uint32_t *)((const char *)c + (FG_TARGET_FT_US_RVA - FG_RT_CTX_RVA));
    if (g_us > 0u) {
        if ((g_us - 32000u) <= 3000u)
            return 33367u; /* 30 -> 60 FPS on 59.94/119.88 Hz HDMI */
        if (g_us < FG_SCHED_MIN_FRAME_US)
            return FG_SCHED_MIN_FRAME_US;
        if (g_us > FG_SCHED_MAX_FRAME_US)
            return FG_SCHED_MAX_FRAME_US;
        return g_us;
    }
    int32_t rate = __atomic_load_n(&c->game_flip_rate, __ATOMIC_RELAXED);
    return (rate == 1 || rate == 3) ? 33367u : 25000u;
}
static inline uint32_t select_frame_us(uint32_t base_us, uint32_t paced_us,
                                       uint32_t avg_us, int is_60hz) {
    return fg_sched_select_frame_us(base_us, paced_us, avg_us, is_60hz);
}
#endif
static inline void fill_swap_tsharp(uint32_t *t, uint64_t va,
                                    uint32_t w1_hi, uint32_t w2) {
    uint64_t va8 = va >> 8;
    t[0] = (uint32_t)va8;
    t[1] = w1_hi | (uint32_t)(va8 >> 32);
    t[2] = w2;
    t[3] = 0x91b00facu; /* 2D, sw_mode=27, RGBA */
    t[4] = 0u;
    t[5] = 0x00700000u;
    *(uint64_t *)(void *)(t + 6) = 0ull;
}
#if FG_ONLY60
static inline volatile struct fg_lane *fg_lane_of(const struct fg_rt_syms *s) {
    volatile struct fg_lane *ln = (volatile struct fg_lane *)((uintptr_t)s + (FG_LANE_PAGE_OFF - sizeof(struct fg_rt_ctrl) - 0x30u));
    __asm__("" : "+r"(ln));
    return ln;
}
/* The GPU's clock to va (fg_lane.h). */
static FG_LEAF uint32_t *lane_clock(uint32_t *cb, uint64_t va) {
    cb[0] = FG_LANE_CLOCK_0;
    cb[1] = FG_LANE_CLOCK_1;
    cb[2] = FG_LANE_CLOCK_2;
    *(uint64_t *)(void *)(cb + 3) = va;
    *(uint64_t *)(void *)(cb + 5) = 0ull;
    cb[7] = 0u;
    return cb + 8;
}
/* The same 50 words as below. With clocks the end of the pass writes one before the fence, so that nothing of ours is
 * still to come when the fence is seen. Returns the end. */
static inline uint32_t *emit_fg_cb60(uint32_t *cb, const uint32_t *tpl, uint64_t pgm, uint64_t desc_va, uint64_t f_va,
                                     uint32_t out_w, uint32_t out_h, uint32_t seq, uint32_t clocks) {
    __asm__("" : "+r"(cb));
    copydw(cb, tpl, 42u);
    *(uint64_t *)(void *)(cb + 2)  = pgm;
    *(uint64_t *)(void *)(cb + 27) = desc_va;
    cb += 32;
    __asm__("" : "+r"(cb));
    *(uint64_t *)(void *)(cb + 1)  = desc_va >> 8;
    cb[6]  = out_w >> 3;
    cb[7]  = out_h >> 3;
    cb += 10;
    if (clocks)
        cb = lane_clock(cb, desc_va + FG_LANE_GPU + 8u);
    copydw(cb, tpl + 42, 8u);
    *(uint64_t *)(void *)(cb + 3) = f_va;
    cb[5] = seq;
    return cb + 8;
}
#else
/* Emit exact 50-dword GFX10 MEC compute PM4 packet stream into cb[0..49]
 * from host-populated fg_rt_syms.pm4_init[50] template + 9 dynamic dwords. */
static inline void emit_fg_cb(uint32_t *cb, const uint32_t *tpl, uint64_t pgm,
                              uint64_t desc_va, uint64_t f_va,
                              uint32_t out_w, uint32_t out_h, uint32_t seq) {
    __asm__("" : "+r"(cb));
    copydw(cb, tpl, 50u);
    *(uint64_t *)(void *)(cb + 2)  = pgm;
    *(uint64_t *)(void *)(cb + 27) = desc_va;
    uint32_t *cb2 = cb + 32;
    __asm__("" : "+r"(cb2));
    *(uint64_t *)(void *)(cb2 + 1)  = desc_va >> 8;
    cb2[6]  = out_w >> 3;
    cb2[7]  = out_h >> 3;
    *(uint64_t *)(void *)(cb2 + 13) = f_va;
    cb2[15] = seq;
}
#endif
static FG_NOINLINE uint64_t sleep_until(const struct fg_rt_syms *s, uint64_t target,
                                        const volatile uint32_t *abort_flag) {
    uint64_t now;
    while ((now = ((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)()) < target) {
        if (abort_flag && __atomic_load_n(abort_flag, __ATOMIC_ACQUIRE) != 0u)
            break;
        uint64_t rem = target - now;
        if (rem > 1500ull) {
            uint32_t slp = (uint32_t)(rem - 1000ull);
            if (abort_flag && slp > 400u)
                slp = 400u;
            ((fn_usleep_t)(uintptr_t)s->fn_usleep)(slp);
        } else {
            __asm__ volatile("pause" ::: "memory");
        }
    }
    return now;
}
static FG_NOINLINE int32_t poll_flip_st(const struct fg_rt_syms *s, int32_t vo_h,
                                        uint64_t *out_ts, int32_t *out_cb) {
    uint64_t st[16];
    if (FG_NO_FN(s->fn_get_flip_st) || ((fn_get_flip_st_t)(uintptr_t)s->fn_get_flip_st)(vo_h, st) != 0)
        return -1;
    if (out_ts) *out_ts = st[1];
    if (out_cb) *out_cb = (int32_t)st[7];
    return (int32_t)(uint32_t)(st[6] >> 32);
}
static FG_NOINLINE int32_t wait_buf_idle(const struct fg_rt_syms *s,
                                         const struct fg_pace_ctl *sched,
                                         int32_t target_idx, uint32_t max_spins) {
    int32_t vo_h = __atomic_load_n(&fg_ctx(s)->vo_handle, __ATOMIC_RELAXED);
    uint32_t spins = 0u;
    for (;;) {
        if (__atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) != 0u)
            return -1;
        int32_t cb = -1, pend = poll_flip_st(s, vo_h, 0, &cb);
        if (pend < 0)
            return -1;
        if (cb != target_idx)
            return pend;
        if (spins++ >= max_spins)
            return -1;
        ((fn_usleep_t)(uintptr_t)s->fn_usleep)(200u);
    }
}
static FG_NOINLINE uint64_t try_fg_flip(const struct fg_rt_syms *s,
                                        struct fg_pace_ctl *sched,
                                        int32_t idx, int32_t fmode, int64_t farg) {
    struct fg_rt_ctx *c = fg_ctx(s);
    if (__atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) != 0u || !is_reg(c))
        return 0ull;
    int32_t rc = ((fn_submit_flip_t)(uintptr_t)s->fn_submit_flip)(
        __atomic_load_n(&c->vo_handle, __ATOMIC_RELAXED), idx, fmode, farg);
    c->test_flip_rc = rc;
    if (rc == 0) {
        c->fg_flip_cnt++;
        return ((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
    }
    note_skip(c, sched, SKIP_RC);
    return 0ull;
}
static FG_NOINLINE int wait_fence(const struct fg_rt_syms *s,
                                  const volatile uint32_t *fence, uint32_t seq,
                                  uint32_t max_spins) {
    if (!fence || !seq || FG_NO_FN(s->fn_usleep))
        return 0;
#if FG_ONLY60
    while (*fence < seq) {
        if (!max_spins--)
            return 0;
        ((fn_usleep_t)(uintptr_t)s->fn_usleep)(100u);
    }
    return 1;
#else
    uint32_t spins = 0u;
    while (*fence < seq && spins < max_spins) {
        spins++;
        ((fn_usleep_t)(uintptr_t)s->fn_usleep)(100u);
    }
    return (*fence >= seq) ? (spins ? 2 : 1) : 0;
#endif
}
#if !FG_ONLY60
static FG_NOINLINE void pace_wait_step(const struct fg_rt_syms *s, const struct fg_pace_ctl *sched,
                                       uint64_t t_next, uint64_t t_prev) {
    if (t_next < t_prev + 8100ull)
        t_next = t_prev + 8100ull;
    sleep_until(s, t_next, &sched->held_flush);
}
#endif
static FG_NOINLINE uint32_t dispatch_fg_compute(const struct fg_rt_syms *s, struct fg_rt_ctx *c,
                                                uint32_t curr_idx, uint32_t bidi_mode);
static FG_NOINLINE int run_fg_pass(const struct fg_rt_syms *s,
                                   struct fg_pace_ctl *sched,
                                   uint32_t cidx, uint32_t bidi_mode, int32_t max_q) {
    struct fg_rt_ctx *c = fg_ctx(s);
    /* bidi_mode: bits 0-1 phase, 2 = post pass on the real frame, 3 = generated buffer B, 4 = fill,
     * 5 = (60 Hz build) t = 1/3; with bit 4: the second fill in a row */
    int32_t target = (bidi_mode & 12u) ? FG_BUF_IDX_B : FG_BUF_IDX_A;
#if FG_ONLY60
    uint32_t clocks = fg_lane_of(s)->clocks, begin = 0u;
    if (clocks)
        begin = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
#endif
    int32_t cur_q = wait_buf_idle(s, sched, target, (bidi_mode & 20u) ? 25u : 85u);
    uint32_t why = SKIP_PEND;
    if (cur_q >= 0 && cur_q <= max_q) {
        uint32_t seq = dispatch_fg_compute(s, c, cidx, bidi_mode);
        volatile uint32_t *fence = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_FENCE_OFF));
        int ok = wait_fence(s, fence, seq, (bidi_mode & 20u) ? 40u : 200u);
#if FG_ONLY60
        /* before gpu_done_seq: once the daemon sees the pass there, its times are complete */
        if (clocks && ok) {
            struct fg_lane_cpu *t = (struct fg_lane_cpu *)((uintptr_t)fence + (FG_DESC0_OFF + FG_LANE_CPU - FG_FENCE_OFF) +
                                                           ((uintptr_t)(seq & 1u) << FG_SH_DESC_SHIFT));
            const volatile struct fg_held_slot *slot = &sched->held_q[sched->held_head & 3u];
            uint64_t va = slot->eop_va;
            __asm__("" : "+r"(t));
            t->begin = begin;
            t->label = va ? *(const volatile uint32_t *)(uintptr_t)va - slot->eop_val : 0u;
            t->seen = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
        }
#endif
        __atomic_store_n(&c->gpu_done_seq, *fence, __ATOMIC_RELAXED);
        if (ok)
            return 1;
        why = SKIP_FENCE;
    }
    if (!(bidi_mode & 20u))
        note_skip(c, sched, why);
    return 0;
}
static inline struct fg_jit *fg_jit_of(const struct fg_pace_ctl *sched) {
    return (struct fg_jit *)((uintptr_t)sched + (FG_JIT_OFF - FG_SCHED_OFF));
}
#if FG_ONLY60
/* The same, for code that uses the fields from "back" to "every_ix": one register in their middle, one-byte offsets. */
static inline struct fg_jit *fg_jit_late(const struct fg_pace_ctl *sched) {
    return fg_jit_at(fg_jit_of(sched), 0x180u);
}
#else
#define fg_jit_late fg_jit_of
#endif
#if FG_ELASTIC
static inline struct fg_copy *fg_copy_of(const struct fg_pace_ctl *sched) {
    struct fg_copy *cp = (struct fg_copy *)((uintptr_t)sched + (FG_COPY_OFF - FG_SCHED_OFF));
    __asm__("" : "+r"(cp));             /* one base register, one-byte offsets */
    return cp;
}
static inline volatile struct fg_copy_kit *fg_copy_kit_of(const struct fg_rt_syms *s) {
    volatile struct fg_copy_kit *kit =
        (volatile struct fg_copy_kit *)((uintptr_t)s + sizeof(*s) + FG_COPY_KIT_OFF);
    __asm__("" : "+r"(kit));
    return kit;
}
#endif
#if FG_ONLY60
static inline volatile struct fg_sh_kit *fg_sh_kit_of(const struct fg_rt_syms *s) {
    return (volatile struct fg_sh_kit *)((uintptr_t)s + (FG_SH_PAGE_OFF - sizeof(struct fg_rt_ctrl) - 0x30u));
}
#endif
/* How early (us, negative = late) would a generated frame queued now be for the vblank it needs?
 * *shown = buffer on screen when nothing is pending, else -1 (full build). INT32_MIN when unknown. */
static int32_t jit_slack(const struct fg_rt_syms *s, uint32_t *out_now, int32_t *shown) {
    uint64_t ts = 0ull;
    int32_t cb = -1, pend = poll_flip_st(s, __atomic_load_n(&fg_ctx(s)->vo_handle, __ATOMIC_RELAXED), &ts,
                                          FG_ELASTIC ? &cb : 0);
    uint32_t now = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
    int32_t slack = (int32_t)((uint32_t)ts + (uint32_t)(pend + 1) * FG_JIT_VBLANK_US - now);
    *out_now = now;
    if (FG_ELASTIC)
        *shown = pend ? -1 : cb;
    return ((uint32_t)pend <= 2u && (uint32_t)(slack + 60000) <= 120000u) ? slack : INT32_MIN;
}
#if FG_ELASTIC
#if FG_ONLY60
#define FILL_STEP(j) ((j)->fill_on & 3u)
#define FILL_AGAIN(j) ((j)->fill_on >> 2 << 5)
#else
#define FILL_STEP(j) ((j)->fill_on)
#define FILL_AGAIN(j) 0u
#endif
/* A real frame is on screen and the next one is not finished. Once it is too late to interpolate towards it, the
 * screen would repeat an image: show the last real frame moved on by about a quarter of a frame instead, and the frame
 * after it at t = 2/3. Called again and again while waiting; acts once per frame at most, and only on time. The
 * next frame loses nothing: whatever finishes from here on has the vblank after this one.
 * 60 Hz build: when the next frame misses that vblank too, a second fill follows, moved on by half a frame. The first
 * shader checks it against the real frame before N: when that one is not there any more, the first fill stays.
 * fill_on: 1 = watch, 2 = the image is ready; 5, 6 = the same for the second one; 3 = the last one is shown. */
static FG_NOINLINE void fill_hitch(const struct fg_rt_syms *s, struct fg_pace_ctl *sched) {
    struct fg_jit *j = fg_jit_late(sched);
    uint32_t now, dst = j->dst ^ 1u;
    int32_t shown;
    const volatile struct fg_held_slot *last = &sched->held_q[(sched->held_head - 1u) & 3u];
#if FG_ONLY60
    __asm__("" : "+r"(last));
#endif
    /* Asked again after a fill: the next frame was not finished during its pass. */
#if !FG_ONLY60
    j->filled = j->filled != 0u;
#endif
    if (!j->fill_on || (int32_t)((uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)() - j->fill_us) < 0)
        return;
    int32_t left;
    for (;;) {
        left = jit_slack(s, &now, &shown);
#if FG_ONLY60
        if (j->fill_on == 3u) {
            /* The fill has stood for 3 vblanks: a real hitch, or loading. Better the last real frame than a guess. The
             * game cannot be drawing into its buffer: that is for the frame after the one still awaited here, and the
             * GPU takes them in order. */
            if (shown == FG_BUF_IDX_A + (int32_t)j->dst && try_fg_flip(s, sched, (int32_t)last->buf, 1, (int64_t)last->arg))
                j->filled += FG_FILL_BACK - 1u;
            break;
        }
#endif
        if (left < 0)
            left += (int32_t)FG_JIT_VBLANK_US;  /* the last vblank was missed: there is another one */
        /* 1: time for the pass of the fill itself. 2: until the pass of the next frame could not be on time any more. */
        int32_t rem = left - (int32_t)j->pass_us;
#if FG_ONLY60
        /* A fill runs while the game draws and may take much longer than an interpolation: go by its own time. */
        uint32_t cost = j->pass_us + (j->pass_us >> 1);
        if (j->fill_cost > cost)
            cost = j->fill_cost;
        if (FILL_STEP(j) == 1u)
            rem = left - (int32_t)cost - FG_FILL_SPARE_US;
#else
        if (FILL_STEP(j) == 1u)
            rem -= (int32_t)(j->pass_us >> 1) + FG_FILL_SPARE_US;
#endif
        if (shown != (FG_ONLY60 && j->filled ? FG_BUF_IDX_A + (int32_t)j->dst : (int32_t)last->buf))
            rem = 500;                          /* not on screen yet */
        if (rem > 100) {                        /* or too soon to give the next frame up */
            j->fill_us = now + (uint32_t)rem;
            return;
        }
        /* The pass. If it takes too long, the image is still good for the vblank after this one. Nothing at all
         * when the screen has stood still for longer (loading, a pause) or the game went to a menu meanwhile. */
        if (left < 0 || FILL_STEP(j) != 1u)
            break;
#if FG_ONLY60
        int ok = run_fg_pass(s, sched, last->buf, 16u | (dst << 3) | FILL_AGAIN(j), 0);
        uint32_t took = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)() - now;
        took += took >> 2;
        if (took > 12000u)
            took = 12000u;
        j->fill_cost = (cost * 3u + took) >> 2;
        if (!ok || !j->fill_on)
            break;
#else
        if (!run_fg_pass(s, sched, last->buf, 16u | (dst << 3) | FILL_AGAIN(j), 0) || !j->fill_on)
            break;
#endif
#if FG_ONLY60
        j->fill_on++;
#else
        j->fill_on = 2u;
#endif
    }
    if (left >= 0 && FILL_STEP(j) == 2u &&
        try_fg_flip(s, sched, FG_BUF_IDX_A + (int32_t)dst, 1, (int64_t)last->arg)) {
        j->dst = dst;
#if FG_ONLY60
        j->stretched++;
        j->fill_us = now + (uint32_t)left;
        if (!j->filled++ && (fg_ctrl(s)->pp_flags & FG_PP_FILL_TWICE)) {
            j->fill_on = 5u;
            return;
        }
        j->fill_us += FG_FILL_BACK_US;
        j->fill_on = 3u;
        return;
#else
        j->filled = 2u;
        j->stretched++;
#endif
    }
#if FG_ONLY60
    if (j->fill_on & 4u) {              /* no second fill: the first one stays, but not longer than any other */
        j->fill_us = now + (uint32_t)left + FG_FILL_BACK_US - FG_JIT_VBLANK_US;
        j->fill_on = 3u;
        return;
    }
#endif
    j->fill_on = 0u;
}
#endif
FG_ONCE void pace_smooth_slot(const struct fg_rt_syms *s, struct fg_rt_ctx *c,
                                         struct fg_pace_ctl *sched) {
    __atomic_store_n(&sched->pace_busy, 1u, __ATOMIC_SEQ_CST);
    uint32_t qh = __atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE);
    volatile struct fg_held_slot *slot = &sched->held_q[qh & 3u];
    uint32_t spins = 0u;
    int gpu_ready = 0;
    /* Until its commands were submitted (0.2 s at most) and the GPU is done with them. Never flip a frame the GPU
     * is still drawing: with a GPU-side wait for that buffer the game would not recover. Up to ~1.5 s, a sixteenth
     * of that when the queue has to be emptied. 1 = it was finished already, 2 = had to wait. */
    for (;; spins++) {
        uint32_t most = 1000u;
        if (__atomic_load_n(&slot->ready, __ATOMIC_ACQUIRE)) {
            uint32_t val = slot->eop_val;
            if (!val)
                break;
            if (*(const volatile uint32_t *)(uintptr_t)slot->eop_va >= val) {
                gpu_ready = 1 + (spins != 0u);
                break;
            }
            most = 15000u >> (__atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) * 4u);
        } else if (!is_reg(c)) {
            goto done;
        }
        if (spins > most)
            break;
#if FG_ELASTIC
        fill_hitch(s, sched);
#endif
        ((fn_usleep_t)(uintptr_t)s->fn_usleep)(100u);
    }
    uint32_t sbuf = slot->buf & 1u;
    int32_t smode = (int32_t)slot->mode;
    int64_t sarg = (int64_t)slot->arg;
    const volatile struct fg_rt_ctrl *ctrl = fg_ctrl(s);
    uint32_t fmode_cfg = ctrl->fg_mode;
#if FG_ONLY60
    const int is_60hz = is_60hz_mode(c);
#else
    uint32_t base_us = target_frame_us(c);
    int is_60hz = is_60hz_mode(c, base_us);
#endif
    if (is_60hz && (smode == 2 || smode == 3 || smode == 6))
        smode = 1;                     /* the game asked for a flip that ignores vblank: it would tear */
#if !FG_ONLY60
    uint32_t sm_us = base_us;
    if (!is_60hz) {
        uint32_t dt_eop = 0u;
        if (gpu_ready) {
            uint32_t t_eop = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
            if (sched->last_eop_us)
                dt_eop = t_eop - sched->last_eop_us;
            sched->last_eop_us = t_eop;
        }
        sm_us = fg_sched_smooth_update(sched->smooth_us, base_us, gpu_ready != 1, dt_eop);
        sched->smooth_us = sm_us;
    }
    const int single = 0;              /* nothing sets FG_BUFFER_SINGLE_BUF: always two generated buffers */
    int do_3x = !single && (fmode_cfg == 2u && !is_60hz && sm_us <= 36000u && base_us >= 22000u);
    uint32_t step_us = do_3x ? (sm_us / 3u) : (sm_us >> 1);
    if (step_us < 8333u)
        step_us = 8333u;
#endif
    int64_t fg_arg = (sarg > 0) ? (sarg - 1) : 0;
    int mid_ok = 0;
    uint64_t t_prev = 0ull;
#if !FG_ONLY60
    int two_ok = 0;
    uint32_t pp_on = !single && ((ctrl->pp_flags & 0x3ffu) != 0u);
    /* On 60 Hz displays (is_60hz != 0), bidi_mode=4 never uses FG_BUF_IDX_B, so keep
     * full 64 MiB dual-buffer ping-pong (buf[2] <-> buf[3]) active even with RCAS on! */
    uint32_t dst_b = (!single && !do_3x && !(pp_on && !is_60hz)) ? (qh & 1u) : 0u;
#else
    uint32_t dst_b = 0u, stretch = 0u;
    int32_t hold = 0;              /* > 0: the next frame may start that many us after t1 */
#endif
    struct fg_jit *j = fg_jit_late(sched);
    uint32_t t1;
    int32_t shown;
#if FG_ELASTIC
    uint32_t t0 = 0u, filled = j->filled;
    j->filled = 0u;
    j->fill_on = 0u;
#else
    const uint32_t filled = 0u;
#endif
    if (!ctrl->fg_paused && fmode_cfg >= 1u && (!FG_ONLY60 || is_60hz) &&
        !__atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) && is_reg(c)) {
        if (!gpu_ready) {
            note_skip(c, sched, SKIP_FENCE);
        } else {
            /* Render BOTH FG1 and (in 3x) FG2 BEFORE releasing fg_done_head or flipping
             * FG1 so prev=swap[sbuf^1] and G-buffer vel/depth stay 100% pure Frame N. */
#if FG_ELASTIC
            t0 = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
#endif
#if FG_ONLY60
            dst_b = j->dst ^ 1u;
            int32_t slack = jit_slack(s, &t1, &shown);
            if (slack != INT32_MIN && !filled)
                stretch = fg_jit_stretch(j, slack, (uint32_t)shown <= 1u, FG_PP_EVEN_US(&ctrl->pp_flags));
            /* After a fill this frame is interpolated at t = 2/3 and everything moves on by a vblank. Unless the fill is
             * not even on screen yet: then it was the generated image of this frame, which follows it now, and nothing
             * moves. The same when the pass would miss the next vblank and the frame alone would not, but not again for
             * a few frames: a game that always finishes a little late needs that vblank. */
            if (filled - 1u < 2u && slack > 0 &&
                (slack > (int32_t)FG_JIT_VBLANK_US ||
                 (slack < (int32_t)j->pass_us + FG_FILL_TIGHT_US && j->every_ix - j->direct > FG_FILL_REST))) {
                fg_jit_measure(j, qh & 3u, slack, t1, filled + FG_FILL_DIRECT);
                j->direct = j->every_ix;
                t_prev = 1ull;
            } else {
                mid_ok = run_fg_pass(s, sched, sbuf, (stretch ? 34u : filled - 1u < 2u ? 3u : 1u) | (dst_b << 3), 1);
            }
#else
#if FG_ELASTIC
            if (is_60hz && !single)
                dst_b = j->dst ^ 1u;
#endif
            mid_ok = run_fg_pass(s, sched, sbuf, (do_3x ? 2u : filled ? 3u : 1u) | (dst_b << 3), 1);
            if (mid_ok && do_3x)
                two_ok = run_fg_pass(s, sched, sbuf, 11u, 99);
#endif
        }
    }
    /* FG compute for slot qh finished reading vel/depth/prev: unblock next frame's DCBs
     * immediately so the game GPU overlaps with display pacing sleeps (zero GPU bubble). */
#if !FG_ONLY60
    __atomic_store_n(&sched->fg_done_head, qh + 1u, __ATOMIC_RELEASE);
    uint64_t t_next = c->last_real_flip_ts;
#endif
    if (mid_ok) {
#if !FG_ONLY60
        if (is_60hz)
#endif
        {
            /* Measured with reflex=0 too, so the lag of both settings can be compared. After a fill the vblank
             * this frame needed is already gone, although it had one more (filled). */
            int32_t slack = jit_slack(s, &t1, &shown);
#if FG_ELASTIC
            j->pass_us = (j->pass_us * 7u + (t1 - t0)) >> 3;
#endif
            if (slack != INT32_MIN)
                fg_jit_measure(j, qh & 3u, slack, t1, filled);
#if FG_ONLY60
            /* Not when the frame came early: the buffer the next one draws into stays on screen for slack us more, and
             * what it does until then is only lag. Hold its last commands back until that buffer is free. */
            if (slack > (j->owed ? 0 : (int32_t)FG_JIT_VBLANK_US)) {
                int32_t tail = (int32_t)(j->busy_us - j->pass_us) - FG_JIT_TAIL_US;
                hold = slack + 1000 - (tail > 0 ? tail : 0);
            }
#endif
        }
#if !FG_ONLY60
        else if (t_next) {
            t_next += (uint64_t)step_us;
            pace_wait_step(s, sched, t_next, 0ull);
        }
#endif
        t_prev = try_fg_flip(s, sched, FG_BUF_IDX_A + (int32_t)dst_b, smode, fg_arg);
#if FG_ONLY60
        /* the second image of a stretched frame, in the other buffer; it carries the flipArg of the real frame */
        if (stretch && t_prev && run_fg_pass(s, sched, sbuf, 3u | (j->dst << 3), 99))
            try_fg_flip(s, sched, FG_BUF_IDX_A + (int32_t)j->dst, smode, sarg);
        else
#endif
        j->dst = dst_b;
#if !FG_ONLY60
        if (t_prev > t_next + 1000ull)
            t_next = t_prev;
#endif
    }
    int32_t real_idx = (int32_t)sbuf;
#if FG_ONLY60
    if (hold <= 0)
        __atomic_store_n(&sched->fg_done_head, qh + 1u, __ATOMIC_RELEASE);
#endif
#if !FG_ONLY60
    if (t_prev && !is_60hz) {
        if (two_ok) {
            t_next += (uint64_t)step_us;
            pace_wait_step(s, sched, t_next, t_prev);
            uint64_t t2 = try_fg_flip(s, sched, FG_BUF_IDX_B, smode, fg_arg);
            if (t2) {
                t_prev = t2;
                if (t2 > t_next + 1000ull)
                    t_next = t2;
            }
        } else if (fmode_cfg != 2u && pp_on &&
                   run_fg_pass(s, sched, sbuf, 4u, 99)) {
            real_idx = FG_BUF_IDX_B;
        }
        pace_wait_step(s, sched, t_next + (uint64_t)step_us, t_prev);
    }
    if (real_idx == FG_BUF_IDX_B &&
        (__atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) != 0u || !is_reg(c)))
        real_idx = (int32_t)sbuf;
#endif
    {
        int32_t vo_h = __atomic_load_n(&c->vo_handle, __ATOMIC_RELAXED);
        uint32_t tries = 0u;
        while (((fn_submit_flip_t)(uintptr_t)s->fn_submit_flip)(vo_h, real_idx, smode, sarg) != 0 &&
               tries++ < 400u && (tries < 40u || is_reg(c)))
            ((fn_usleep_t)(uintptr_t)s->fn_usleep)(250u);
        c->last_real_flip_ts = ((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
#if FG_ELASTIC
        /* Only 3D frames, and only while they have vectors of their own that nothing overwrites (dispatch_fg_compute
         * looks at that of this very frame again). */
        j->fill_us = (uint32_t)c->last_real_flip_ts;
        j->fill_on = (FG_ONLY60 || is_60hz) && t_prev && j->cheap && j->lock && !j->shy && j->mean_us < FG_FILL_SLOW_US;
#endif
    }
#if FG_ONLY60
    if (hold > 0)
        sleep_until(s, c->last_real_flip_ts + (uint64_t)(int64_t)(int32_t)(t1 + (uint32_t)hold - (uint32_t)c->last_real_flip_ts),
                    &sched->held_flush);
#endif
done:
    __atomic_store_n(&sched->fg_done_head, qh + 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&sched->held_head, qh + 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&sched->pace_busy, 0u, __ATOMIC_RELEASE);
}
static void *fg_pace_thread(void *arg) {
    FG_ENV(s, sched);
    struct fg_rt_ctx *c = fg_ctx(s);
#if !FG_ONLY60                  /* start_fg_pace_thread asked already */
    if (!sched)
        return 0;
#endif
    uint32_t last_rf = __atomic_load_n(&sched->real_flips, __ATOMIC_ACQUIRE);
    uint32_t idle_spins = 0u;
    uint64_t last_fg_flip_us = 0ull;
    (void)arg;
    for (;;) {
        int32_t vo_h = __atomic_load_n(&c->vo_handle, __ATOMIC_RELAXED);
        uint32_t rf = __atomic_load_n(&sched->real_flips, __ATOMIC_ACQUIRE);
        if (vo_h > 0 &&
            __atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE) !=
            __atomic_load_n(&sched->held_tail, __ATOMIC_ACQUIRE)) {
            pace_smooth_slot(s, c, sched);
            last_rf = __atomic_load_n(&sched->real_flips, __ATOMIC_ACQUIRE);
            continue;
        }
        uint32_t paused = fg_ctrl(s)->fg_paused;
#if FG_ONLY60
        paused |= !is_60hz_mode(c);
#endif
        uint32_t fmode_cfg = fg_ctrl(s)->fg_mode;
        int smooth_idle = (fmode_cfg >= 1u && __atomic_load_n(&sched->sf_calls, __ATOMIC_RELAXED) > 0u);
        if (smooth_idle || rf == last_rf || vo_h <= 0 || paused != 0u || !is_reg(c)) {
            if (smooth_idle || paused != 0u)
                last_rf = rf;
#if FG_ELASTIC
            /* the late frame may not even have asked for its flip yet; pace_busy: nobody frees the buffers meanwhile */
            __atomic_store_n(&sched->pace_busy, 1u, __ATOMIC_SEQ_CST);
            fill_hitch(s, sched);
            __atomic_store_n(&sched->pace_busy, 0u, __ATOMIC_RELEASE);
#endif
            ((fn_usleep_t)(uintptr_t)s->fn_usleep)(
                paused ? 5000u : ((!smooth_idle && ++idle_spins >= 10u) ? 1500u : 200u));
            continue;
        }
        __atomic_store_n(&sched->pace_busy, 1u, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&sched->held_flush, __ATOMIC_SEQ_CST) != 0u || !is_reg(c)) {
            ((fn_usleep_t)(uintptr_t)s->fn_usleep)(200u);
            goto ll_done;
        }
        idle_spins = 0u;
        last_rf = rf;
        uint64_t base_real_ts = __atomic_load_n(&sched->last_real_us, __ATOMIC_ACQUIRE);
        uint32_t curr_idx = __atomic_load_n(&c->last_real_buf, __ATOMIC_ACQUIRE) & 1u;
        if (__atomic_load_n(&sched->real_flips, __ATOMIC_ACQUIRE) != rf)
            goto ll_done;
        if (wait_buf_idle(s, sched, FG_BUF_IDX_A, 50u) < 0) {
            note_skip(c, sched, SKIP_PEND);
            goto ll_done;
        }
        uint32_t seq = dispatch_fg_compute(s, c, curr_idx, (fmode_cfg == 1u || fmode_cfg == 3u) ? 1u : 0u);
        if (seq == 0u)
            goto ll_done;
        {
#if FG_ONLY60
            const int is_60hz = 1;
            const uint32_t frame_us = FG_JIT_PERIOD_US;
#else
            uint32_t base_frame_us = target_frame_us(c);
            int is_60hz = is_60hz_mode(c, base_frame_us);
            uint32_t frame_us = select_frame_us(
                base_frame_us, __atomic_load_n(&sched->paced_frame_us, __ATOMIC_RELAXED),
                __atomic_load_n(&c->avg_dt_us, __ATOMIC_RELAXED), is_60hz);
#endif
            uint32_t half_dt = frame_us >> 1;
            uint32_t lead_dt = is_60hz ? 0u : (half_dt - 1000u);
            uint64_t target_us = base_real_ts + (uint64_t)lead_dt;
            uint64_t deadline_us = base_real_ts + (uint64_t)(is_60hz ? 14500u : (frame_us - 1500u));
            uint32_t cur_pending = 1u;
            volatile uint32_t *fence = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_FENCE_OFF));
            uint64_t now_flip = 0ull;
            int wait_ok = 0;
            for (;;) {
                now_flip = ((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
                uint32_t fv = *fence;
                __atomic_store_n(&c->gpu_done_seq, fv, __ATOMIC_RELAXED);
                if (__atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) != 0u ||
                    __atomic_load_n(&sched->real_flips, __ATOMIC_ACQUIRE) != rf)
                    break;
                if (is_60hz && cur_pending) {
                    int32_t p = poll_flip_st(s, vo_h, 0, 0);
                    if (p >= 0) cur_pending = (uint32_t)p;
                }
                int rdy = (fv >= seq && (!is_60hz || !cur_pending));
#if FG_ONLY60                           /* the same: the target always comes before the deadline */
                if (now_flip >= (rdy ? target_us : deadline_us)) {
#else
                if ((rdy && now_flip >= target_us) || now_flip >= deadline_us) {
#endif
                    wait_ok = rdy;
                    break;
                }
                uint32_t slp = (target_us > now_flip + 1500ull) ? 500u : ((is_60hz && cur_pending) ? 100u : 0u);
                if (slp)
                    ((fn_usleep_t)(uintptr_t)s->fn_usleep)(slp);
                else
                    __asm__ volatile("pause" ::: "memory");
            }
            if (wait_ok) {
                if (last_fg_flip_us && (now_flip - last_fg_flip_us) < (uint64_t)half_dt) {
                    note_skip(c, sched, SKIP_GAP);
                } else {
                    uint64_t fst_ts = 0ull;
                    int32_t cb = -1, pend = poll_flip_st(s, vo_h, &fst_ts, &cb);
                    if (pend >= 0) {
                        int late = ((uint32_t)cb <= 1u && base_real_ts && fst_ts > base_real_ts);
                        if (!late && pend <= (is_60hz ? 0 : 1)) {
                            uint64_t tf = try_fg_flip(s, sched, FG_BUF_IDX_A, 1,
                                                      __atomic_load_n(&sched->last_flip_arg, __ATOMIC_RELAXED));
                            if (tf)
                                last_fg_flip_us = tf;
                        } else {
                            note_skip(c, sched, late ? SKIP_LATE : SKIP_PEND);
                        }
                    } else {
                        c->fg_skip_cnt++;
                    }
                }
            } else {
                note_skip(c, sched, SKIP_FENCE);
            }
        }
    ll_done:
        __atomic_store_n(&sched->pace_busy, 0u, __ATOMIC_RELEASE);
    }
    return 0;
}
FG_APART void start_fg_pace_thread(const struct fg_rt_syms *s, struct fg_rt_ctx *c, struct fg_pace_ctl *sched) {
#if !FG_ONLY60
    sched = fg_sched(c);
#endif
    if (__atomic_load_n(&c->pace_started, __ATOMIC_RELAXED) || c->exec_count < 35u ||
        !sched || FG_NO_FN(s->fn_pth_create) || FG_NO_FN(s->fn_usleep) || FG_NO_FN(s->fn_proc_time_us) ||
        FG_NO_FN(s->fn_get_flip_st) || FG_NO_FN(s->fn_submit_flip))
        return;
    void *thr = 0;
    *(volatile uint64_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_FENCE_OFF)) = 0ull;
    volatile uint8_t *sh_dst = (volatile uint8_t *)((uintptr_t)sched + (FG_SHADER_OFF - FG_SCHED_OFF));
    copydw(sh_dst, s->shader_code, s->shader_size >> 2);
    __asm__ volatile("sfence" ::: "memory");
    c->pace_thr_rc = ((fn_pth_create_t)(uintptr_t)s->fn_pth_create)(
        &thr, 0, fg_pace_thread, 0, s->thr_name);
    c->pace_thr_handle = (uint64_t)(uintptr_t)thr;
    __atomic_store_n(&c->pace_started, (c->pace_thr_rc == 0) ? 1u : 2u, __ATOMIC_RELEASE);
    if (c->pace_thr_rc == 0 && c->vo_handle > 0 && s->fn_set_flip_rate &&
        fg_ctrl(s)->fg_paused == 0u)
        ((fn_set_flip_rate_t)(uintptr_t)s->fn_set_flip_rate)(c->vo_handle, 0);
}
/* pad_rx .. atw_sens_y_q8 of fg_pace_ctl, by axis */
struct atw_axes {
    int32_t  pad[2], game[2];
    uint32_t calib[2];
    int32_t  sens_q8[2];
};
_Static_assert(__builtin_offsetof(struct fg_pace_ctl, game_rx) - __builtin_offsetof(struct fg_pace_ctl, pad_rx) == 8u &&
               __builtin_offsetof(struct fg_pace_ctl, atw_calib_n) - __builtin_offsetof(struct fg_pace_ctl, pad_rx) == 16u &&
               __builtin_offsetof(struct fg_pace_ctl, atw_sens_x_q8) - __builtin_offsetof(struct fg_pace_ctl, pad_rx) == 24u, "atw_axes");
static inline void run_atw(const struct fg_rt_syms *s, struct fg_pace_ctl *sched,
                           const volatile uint32_t *pd, uint32_t *d) {
    int pd_ok = (pd && ok_vel_dim(pd[0], pd[1]));
    int nudge_on = (fg_ctrl(s)->atw_disabled == 0u);
    struct atw_axes *ax = (struct atw_axes *)(void *)&sched->pad_rx;
    int a;
#if FG_ONLY60
    __asm__("" : "+r"(ax));             /* a register of its own: one-byte offsets */
#endif
#pragma clang loop unroll(disable)
    for (a = 0; a < 2; a++) {
        int32_t game = ax->game[a];
        int32_t live = __atomic_load_n(&ax->pad[a], __ATOMIC_RELAXED);
        if (pd_ok) {
            int32_t mv_q8 = (fg_f32_bits_to_q8(pd[20 + a]) *
                             (int32_t)(d[12 + a] >> 1)) / (int32_t)pd[a];
            fg_atw_update_axis(&ax->sens_q8[a], &ax->calib[a],
                               game, mv_q8, a ? 90 : 120);
        }
        if (nudge_on)
            d[16 + a * 2] = fg_atw_axis_nudge_bits(ax->calib[a], live, game,
                                                   ax->sens_q8[a], a ? 18 : 24);
        ax->game[a] = live;
    }
}
static FG_NOINLINE uint32_t dispatch_fg_compute(const struct fg_rt_syms *s, struct fg_rt_ctx *c,
                                                uint32_t curr_idx, uint32_t bidi_mode) {
    struct fg_pace_ctl *sched = fg_sched(c);
    if (!sched || FG_NO_FN(s->fn_agc_compute) || !c->swap_bufs[0] || !c->swap_bufs[1] ||
        !is_reg(c) || __atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) != 0u)
        return 0u;
    uint64_t scratch_va = (uint64_t)(uintptr_t)sched - FG_SCHED_OFF;
    volatile uint32_t *fence = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_FENCE_OFF));
    uint32_t prev_seq = __atomic_load_n(&c->pending_seq, __ATOMIC_RELAXED);
    uint32_t seq = prev_seq + 1u;
    if (seq == 0u)
        seq = 2u; /* skip 0 sentinel while preserving odd/even CB/DESC slot parity */
    if (prev_seq > 1u && !wait_fence(s, fence, prev_seq - 1u, 40u))
        return 0u;
#if FG_ONLY60
    /* What a pass finds in its table: 0x00 T# of the frame, 0x20 of the older image, 0x40 of the output, 0x60 of the
     * vectors, 0x80 sizes and constants, 0xcc flags (fg_shader_flags), 0xe0 T# of the depth. And with a shader of
     * fg_shkit.h: 0xd8 how far back the older image lies (1, 1/2, 1/3, behind a fill 2/3 or 3/4, or -1/3 = the first fill,
     * ahead of N, for the second one), 0xdc how far ahead a fill goes, both in frames, or 1/3 = t of the first image of a
     * stretched frame, else 0; 0x100 and 0x120 T# of the vectors and
     * depth of the frame before, when bit 22 of the flags is set; 0x94, 0xc0 and 0xc8 what the pre-pass found out about the
     * whole frame, 0 before it.
     * The shaders write too: the vector at one pixel to 0xd0, for the log, and the first shader two more floats to 0xd8,
     * which nobody reads. A table belongs to one pass at a time and is written again before every pass, so that harms nothing. */
    uint64_t desc_va = scratch_va + FG_DESC0_OFF + ((uint64_t)(seq & 1u) << FG_SH_DESC_SHIFT);
#else
    uint64_t desc_va = scratch_va + FG_DESC0_OFF + ((uint64_t)(seq & 1u) << 8);
#endif
    uint32_t *dt = (uint32_t *)(uintptr_t)desc_va;
    uint32_t *d = dt + 32;
    __asm__("" : "+r"(d));
    uint32_t vel_w = 0u, vel_h = 0u, tries = 0u;
    uint32_t fill = FG_ONLY60 ? (bidi_mode >> 4) & 1u : bidi_mode >> 4, held = bidi_mode & 23u; /* held: the vectors are those of a queued frame */
#if FG_ONLY60
    const volatile struct fg_sh_kit *kit = fg_sh_kit_of(s);
    const volatile struct fg_sh_entry *sh = 0;      /* another shader than the first one */
    uint32_t again = bidi_mode >> 5;                /* the second fill in a row; without fill: t = 1/3 */
    bidi_mode &= 31u;
#endif
    /* A queued frame is the one at held_head; a fill is made after held_head moved on. */
    uint32_t qi = (__atomic_load_n(&sched->held_head, __ATOMIC_RELAXED) - fill) & 3u;
    const volatile uint32_t *vel_td = (const volatile uint32_t *)(uintptr_t)(scratch_va +
        (held ? (FG_SLOT_TD_OFF + ((uint64_t)qi << 6)) : FG_VEL_TD_OFF));
#if FG_ELASTIC
    if (held) {
        const volatile uint32_t *game_td = vel_td;
        struct fg_copy *cp = fg_copy_of(sched);
        struct fg_jit *j = fg_jit_of(sched);
        uint32_t tok = cp->slot_tok[qi], own;
        vel_td = fg_copy_pick(cp, tok, FG_COPY_STAGE(fg_ctrl(s)->pp_flags), vel_td, fill);
        own = vel_td != game_td;
        if (fill > own)
            return 0u;              /* the game is long drawing over its own */
        j->cheap = (j->cheap >> 1) | (own << 31);
#if FG_ONLY60
        if (own) {
            const volatile uint32_t *before = vel_td;
            uint32_t prev = cp->slot_tok[(qi - 1u) & 3u];
            sh = &kit->e[fill ? FG_SH_FILL : (bidi_mode | again) & 3u];     /* t = 1/3 goes with 2/3: the same frame, one look */
            if (sh->open != FG_SH_OPEN)
                sh = 0;
            if (fg_copy_prev(cp, tok, prev)) {
                before = fg_copy_desc(cp, prev);
                bidi_mode |= 1u << 8;
            } else if (!fill) {
                sh = 0;
            } else if (again && !sh) {
                return 0u;      /* the next frame is as good as finished, and drawn over the image this second fill needs */
            }
            copydw(dt + 64, before, 16u);
        }
#endif
    }
#endif
    while (tries++ < 8u) {
        uint32_t s1 = __atomic_load_n(&sched->td_seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1u) && !held) {
            __asm__ volatile("pause" ::: "memory");
            continue;
        }
        __asm__ volatile("" ::: "memory");
#if FG_ONLY60
        copydw2(dt + 24, d + 24, vel_td, 8u);
#else
        copydw(dt + 24, vel_td, 8u);
        copydw(d + 24, vel_td + 8, 8u);
#endif
        __asm__ volatile("" ::: "memory");
        if (held || s1 == __atomic_load_n(&sched->td_seq, __ATOMIC_ACQUIRE)) {
            vel_w = td_dim2d(dt + 24, &vel_h);
            break;
        }
    }
    if (!ok_vel_dim(vel_w, vel_h))
        return 0u;
    uint32_t rs = __atomic_load_n(&c->reg_state, __ATOMIC_ACQUIRE);
    if (!(rs & FG_BUFFER_REGISTERED)) return 0u;
#if FG_ONLY60
    /* A fill compares with the last generated image: the game may already be drawing over the previous real frame. Not
     * the second one in a row: that image is the first fill, ahead of N, and the first shader moves half a frame, so it
     * looks for what it moves in the real frame before. The fill shader takes any image, wherever it lies. */
    if (!sh)
        fill &= ~again;
    uint32_t from_ours = fill;
    if (sh && (sh->real | again) && (bidi_mode >> 8))
        from_ours = 0u;                /* hardly: the copy of the frame before is replaced earlier in the same frame */
#elif FG_ELASTIC
    /* A fill compares with the generated image before the real one, half a frame back: the game may already be
     * drawing over the previous real frame. */
    uint32_t from_ours = fill;
#endif
    uint32_t sw = __atomic_load_n(&c->swap_w, __ATOMIC_ACQUIRE);
    const uint32_t *rd = s->res_desc[(sw == 2560u) ? 1u : ((sw == 1920u) ? 2u : 0u)];
    {
        uint32_t w1_hi = (rs & FG_BUFFER_SDR) ? 0xc3800000u : 0xc3200000u;
        uint32_t w2 = (rd[1] >> 2) | (rd[2] << 14);
        uint64_t dst = c->fg_buf_va + ((bidi_mode & 12u) ? FG_BUF3_OFF : 0ull);
        int bi;
#pragma clang loop unroll(disable)
        for (bi = 0; bi < 3; bi++)
            fill_swap_tsharp(dt + bi * 8,
                             (bi == 2) ? dst :
#if FG_ELASTIC
                             (bi && from_ours) ? 2ull * c->fg_buf_va + FG_BUF3_OFF - dst :
#endif
                             c->swap_bufs[(curr_idx ^ (uint32_t)bi) & 1u],
                             w1_hi, w2);
    }
    d[0] = vel_w;
    d[1] = vel_h;
    copydw(d + 2, rd, 14u);
#if FG_ONLY60
    struct fg_jit *j = fg_jit_of(sched);
    /* This image, seen from the next real frame: a fill lies 2/3 before it (3/4 when the first shader made it), the
     * second one in a row 1/2. */
    uint32_t back = fill > again ? 0x3f2aaaabu : bidi_mode & 2u ? 0x3eaaaaabu : 0x3f000000u;
    uint32_t *backs = &j->back, mine = (bidi_mode >> 3) & 1u;       /* of this image; the older one is in the other buffer */
    if (sh) {
        d[22] = backs[mine ^ 1u];
        d[23] = sh->ahead;
        if (again) {
            d[22] = 0xbeaaaaabu;        /* the first fill, 1/3 ahead of N */
            d[23] = back;               /* 1/2 ahead of N; without fill it is the moment to show, t = 1/3 */
        }
        if (!from_ours)
            d[22] = 0x3f800000u;        /* 1: the real frame before */
        bidi_mode |= fill << 1 | (again & ~fill);       /* FG_SH_FILL; and t = 1/3 says 3: with 2 it would be a fill */
    } else if (fill) {
        /* The first shader finds what it moves in the older image only if it moves by half of what lies between that
         * image and N: 1/4 of a frame behind an interpolation at 1/2, 1/6 behind one at 2/3, 3/8 behind another fill.
         * So half_out_w/h, which are floats, times that distance (x87: this build has no SSE). */
        back = 0x3f400000u;
        __asm__("flds %2\n\tfld %%st\n\tfmuls %0\n\tfstps %0\n\tfmuls %1\n\tfstps %1"
                : "+m"(d[10]), "+m"(d[11]) : "m"(backs[mine ^ 1u]) : "st", "st(1)");
    }
    backs[mine] = back;
#elif FG_ELASTIC
    d[10] -= fill << 23;               /* half_out_w/h, floats: half of them, a quarter of a frame of motion */
    d[11] -= fill << 23;
#endif
    d[16] = 0u;
    d[18] = 0u;
    {
        uint32_t dh = 0u, dw = td_dim2d(d + 24, &dh);
        uint32_t dep_ok = (dw == vel_w && dh == vel_h);
        d[17] = dep_ok;
        if (!held && dep_ok &&
            __atomic_load_n(&sched->pad_calls, __ATOMIC_RELAXED) > 0u) {
            const volatile uint32_t *pd = (prev_seq != 0u && *fence >= prev_seq)
                ? ((const volatile uint32_t *)(uintptr_t)(desc_va ^ FG_DESC_XOR) + 32)
                : 0;
            run_atw(s, sched, pd, d);
        }
        uint32_t pp = __atomic_load_n(&fg_ctrl(s)->pp_flags, __ATOMIC_RELAXED);
        if (held
#if !FG_ONLY60
            && is_60hz_mode(c, target_frame_us(c))
#endif
        )
            pp &= 0xff000000u;         /* real frames go out untouched here: sharpening half of them pulses */
        d[19] = fg_shader_flags(bidi_mode, pp, rs & FG_BUFFER_SDR);
#if FG_ONLY60
        if (sh)
            d[19] |= (bidi_mode & (1u << 8)) << 14;
#endif
    }
    uint64_t cb_va = scratch_va + FG_CB0_OFF + ((uint64_t)(seq & 1u) << 12), pgm = (scratch_va + FG_SHADER_OFF) >> 8;
    uint32_t *cb = (uint32_t *)(uintptr_t)cb_va;
    uint32_t pre_dw = 0u;
#if FG_ONLY60
    volatile struct fg_lane *ln = fg_lane_of(s);
    uint32_t clocks = ln->clocks;
    if (clocks)
        cb = lane_clock(cb, desc_va + FG_LANE_GPU);
    if (sh) {
        pgm = sh->pgm;
        pre_dw = sh->pre_dw;            /* the packets of a pre-pass, if it has one, go before */
        copydw(cb, kit->pre[seq & 1u], pre_dw);
        cb += pre_dw;
    }
#endif
#if FG_ONLY60
    struct agc_submit_info info;
    info.flags = 0u;
    uint32_t *end = emit_fg_cb60(cb, s->pm4_init, pgm, desc_va, (uint64_t)(uintptr_t)fence, d[12], d[13], seq, clocks);
    if (sh)
        cb[6] = sh->rsrc1;
    volatile uint32_t *cur = (volatile uint32_t *)(uintptr_t)(scratch_va + FG_LANE_CUR_OFF);
    if (*fence >= prev_seq)             /* nothing of ours is at work: passes never overtake each other */
        *cur = ln->queue;
    uint32_t queue = *cur, probe = ln->probe;
    if (!FG_LANE_FREE(queue))
        queue = FG_LANE_ALWAYS;
    if (probe) {
        lane_clock((uint32_t *)(uintptr_t)(scratch_va + FG_LANE_PROBE_CB), scratch_va + FG_LANE_PROBE_OUT);
        __asm__ volatile("sfence" ::: "memory");
        info.cmd_va = scratch_va + FG_LANE_PROBE_CB;
        info.num_dwords = 8u;
        ln->rc = FG_LANE_FREE(probe) ? ((fn_agc_compute_t)(uintptr_t)s->fn_agc_compute)(probe, &info) : -1;
        ln->probes++;
        __atomic_store_n(&ln->probe, 0u, __ATOMIC_RELEASE);
    }
    info.cmd_va = cb_va;
    info.num_dwords = (uint32_t)((uint64_t)(uintptr_t)end - cb_va) >> 2;
    if (clocks) {
        struct fg_lane_cpu *t = (struct fg_lane_cpu *)(uintptr_t)(desc_va + FG_LANE_CPU);
        t->queue = queue;
        t->seq = seq;
        t->seen = 0u;                   /* stays so when nobody waited for its end any more */
        t->sent = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
    }
    __asm__ volatile("sfence" ::: "memory");
    c->gpu_rc1 = ((fn_agc_compute_t)(uintptr_t)s->fn_agc_compute)(queue, &info);
#else
    emit_fg_cb(cb, s->pm4_init, pgm, desc_va, (uint64_t)(uintptr_t)fence, d[12], d[13], seq);
    __asm__ volatile("sfence" ::: "memory");
    struct agc_submit_info info;
    info.cmd_va = cb_va;
    info.num_dwords = 50u + pre_dw;
    info.flags = 0u;
    c->gpu_rc1 = ((fn_agc_compute_t)(uintptr_t)s->fn_agc_compute)(0x48u, &info);
#endif
    if (c->gpu_rc1 == 0) {
        __atomic_store_n(&c->pending_seq, seq, __ATOMIC_RELEASE);
        return seq;
    }
    return 0u;
}
#if FG_ONLY60
/* The same steps in a loop, with the check in it once: what is read next lies 0, then 8, then 0x78 bytes behind. */
static FG_LEAF const uint32_t *get_param_td(const void *params, uint64_t k) {
    uint64_t p = (uint64_t)(uintptr_t)((const uint64_t *)params + k);
    uint32_t off = 0x780800u;
    do {
        p = *(const uint64_t *)(uintptr_t)(p + (off & 0xffu));
        if (!VALID_VA(p)) return 0;
        off >>= 8;
    } while (off);
    return (const uint32_t *)(uintptr_t)p;
}
#else
static FG_NOINLINE const uint32_t *get_param_td(const void *params, int k) {
    uint64_t pk = ((const uint64_t *)params)[k];
    if (!valid_va(pk)) return 0;
    uint64_t sub = *(const uint64_t *)(uintptr_t)(pk + 8u);
    if (!valid_va(sub)) return 0;
    uint64_t tptr = *(const uint64_t *)(uintptr_t)(sub + 0x78u);
    if (!valid_va(tptr)) return 0;
    return (const uint32_t *)(uintptr_t)tptr;
}
#endif
/* The 60 Hz build takes the mode last: the arguments of the hook stay in their registers. */
#if FG_ONLY60
#define FG_MODE_1ST
#define FG_MODE_4TH , uint32_t mode
#define FG_RUN_UPSCALER(mode, out, ctx, params) run_upscaler_frame(out, ctx, params, mode)
#else
#define FG_MODE_1ST uint32_t mode,
#define FG_MODE_4TH
#define FG_RUN_UPSCALER(mode, out, ctx, params) run_upscaler_frame(mode, out, ctx, params)
#endif
#if FG_ELASTIC
/* A private copy of the motion vectors and depth, recorded right behind the upscaler (fg_copy.h). Before the upscaler:
 * the command buffer this thread records into and its write cursor, or 0. */
#if FG_ONLY60
static inline struct fg_agc_cb *copy_begin(const struct fg_rt_syms *s, struct fg_pace_ctl *sched) {
#else
static FG_NOINLINE struct fg_agc_cb *copy_begin(void) {
    const struct fg_rt_syms *s = fg_syms();
    struct fg_pace_ctl *sched = fg_sched(fg_ctx(s));
#endif
    if (!sched)
        return 0;
    struct fg_copy *cp = fg_copy_of(sched);
    cp->cur = 0u;                       /* of a frame that was never queued: it must not go to this one */
    if (((const volatile uint8_t *)&fg_ctrl(s)->pp_flags)[3] < 0x20u)               /* stage 0 */
        return 0;
#if FG_ONLY60
    /* A piece of another shader from the daemon (fg_shkit.h): never of one that was already used. */
    volatile struct fg_sh_kit *sk = fg_sh_kit_of(s);
    if (__atomic_load_n(&sk->go, __ATOMIC_ACQUIRE)) {
        copydw((char *)cp - FG_COPY_OFF + sk->off, sk->piece, FG_SH_PIECE);
        __asm__ volatile("sfence" ::: "memory");
        __atomic_store_n(&sk->go, 0u, __ATOMIC_RELEASE);
    }
#endif
    const volatile struct fg_copy_kit *kit = fg_copy_kit_of(s);
    /* The upscaler, called right after this, reads the same two words on this thread to find the buffer it records into:
     * the thread pointer at fs:0 (not the base of fs: on the console fs:-0x28 was 0) and the context below it. Several
     * threads of the game take turns, each with a buffer of its own. All the same nothing is followed before the daemon
     * has looked at each kind of address a few times from outside, where a wrong one cannot fault: kit->open. */
    uint64_t va;
    uint32_t open = kit->open;
    __asm__("movq %%fs:0, %0" : "=r"(va));
    cp->self = va;
    if (!open)
        return 0;
    cp->cb = va = *(volatile uint64_t *)(uintptr_t)(va - FG_COPY_TLS_RCTX) + FG_COPY_RCTX_CB;
    if (open < 2u || !(va >> 32) || cp->end[FG_COPY_STOP])
        return 0;
    cp->up0 = ((struct fg_agc_cb *)(uintptr_t)va)->up;
    return (struct fg_agc_cb *)(uintptr_t)va;
}
#if FG_ONLY60
static inline void copy_end(const struct fg_rt_syms *s, struct fg_pace_ctl *sched, struct fg_agc_cb *cb) {
    fg_copy_record(fg_copy_kit_of(s), fg_copy_of(sched), cb);
}
#else
static FG_NOINLINE void copy_end(struct fg_agc_cb *cb) {
    const struct fg_rt_syms *s = fg_syms();
    fg_copy_record(fg_copy_kit_of(s), fg_copy_of(fg_sched(fg_ctx(s))), cb);
}
#endif
#endif
#if FG_TINT
/* fg_tint.h: right behind the copy of this very frame (cur: its token). That one was only made with whole packets, 256 words of room and
 * a sceAgcCbNop that did what we expect of it, so nothing of that is asked again: 226 words are left, and ours are 33. Not when the copy
 * went between the passes (Focus; up1 is then behind all of it): behind the third pass the game does not wait before it gives memory away,
 * and nobody has looked at whether the picture is still where it was. The string instructions are written out for their size only: each goes
 * on where the one before ended. */
static FG_NOINLINE void tint_record(const void *out, struct fg_agc_cb *cb) {
    FG_ENV(s, sched);
    struct fg_tint_kit *k;
    const uint32_t *td;
    uint32_t *w, *to;
    uint64_t n;
    uint32_t i, other;
    __asm__("leaq %c2(%1), %0" : "=b"(k) : "r"(s), "i"(FG_TINT_PAGE_OFF - sizeof(struct fg_rt_ctrl) - 0x30u));
    w = (uint32_t *)((uintptr_t)sched + (FG_TINT_RING_OFF + FG_TINT_TD - FG_SCHED_OFF));
    __asm__("" : "+r"(w));
    *(const void **)((uintptr_t)w + (FG_TINT_OUT_OFF - FG_TINT_TD)) = out;       /* for the daemon, which looks from outside first */
    /* on, a copy of this frame, and at up1 its first packet (SET_SH_REG, 0x76): when the upscaler's tail was moved, up1 is behind the copy
     * too, at the NOP of one word (0x10) that always stands there */
    __asm__ volatile("cmpl $0, (%[k])\n\tje 1f\n\tcmpl $0, %c[cur](%[w])\n\tje 1f\n\t"
                     "movq %c[up1](%[w]), %[n]\n\ttestb $0x60, 1(%[n])\n1:"
                     : "=@cce"(other), [n] "=&c"(n)
                     : [k] "b"(k), [w] "r"(w), [cur] "i"((int)(FG_COPY_OFF + __builtin_offsetof(struct fg_copy, cur)) - (int)(FG_TINT_RING_OFF + FG_TINT_TD)),
                       [up1] "i"((int)(FG_COPY_OFF + __builtin_offsetof(struct fg_copy, up1)) - (int)(FG_TINT_RING_OFF + FG_TINT_TD))
                     : "memory");
    if (other || !(td = get_param_td(out, 0u)))
        return;
    n = 8u;
    __asm__ volatile("movl %c[cnt](%[k]), %k[i]\n\tandl $7, %k[i]\n\tshll $9, %k[i]\n\taddq %q[i], %%rdi\n\t"
                     "rep movsl\n\t"                                                     /* the T#, */
                     "movq %c[nums](%[k]), %%rsi\n\tmovb $6, %%cl\n\trep movsl\n\t"      /* the game's six numbers, */
                     "leaq %c[set](%[k]), %%rsi\n\tmovb $6, %%cl\n\trep movsl\n\t"       /* and the user's; the key follows them: */
                     "leaq -75(%%rdi), %%rdi\n\tmovb $27, %%cl\n\trepe cmpsb"             /* is it the picture we know, wherever it lies? */
                     : "+D"(w), "+S"(td), "+c"(n), "=@ccne"(other), [i] "=&r"(i)
                     : [k] "b"(k), [nums] "i"(__builtin_offsetof(struct fg_tint_kit, nums)), [set] "i"(__builtin_offsetof(struct fg_tint_kit, set)),
                       [cnt] "i"(__builtin_offsetof(struct fg_tint_kit, n))
                     : "memory");
    if (other)
        return;
    w = ((fg_copy_nop_fn)(uintptr_t)k->fn_nop)(cb, FG_TINT_WORDS);
    to = w;
    n = FG_TINT_WORDS + 1u;             /* and a NOP: the library may have taken a word more; if not, the game's next packet goes there */
    __asm__ volatile("leaq %c[pm4](%[k]), %%rsi\n\trep movsl\n\t"
                     "shrl $8, %[i]\n\taddl %[i], %c[base](%[w])\n\taddl %[i], %c[pgm](%[w])\n\t"
                     "lock incl %c[cnt](%[k])"                               /* the slot is write-combining memory: "lock" sends it off */
                     : "+D"(to), "+c"(n), [i] "+r"(i)
                     : [k] "b"(k), [w] "a"(w), [pm4] "i"(__builtin_offsetof(struct fg_tint_kit, pm4)), [base] "i"(FG_TINT_AT_BASE * 4u), [pgm] "i"(FG_TINT_AT_PGM * 4u),
                       [cnt] "i"(__builtin_offsetof(struct fg_tint_kit, n))
                     : "rsi", "memory", "cc");
}
#endif
static FG_NOINLINE void *run_upscaler_frame(FG_MODE_1ST void *out, void *ctx, void *params FG_MODE_4TH) {
    FG_ENV(s, sched);
    struct fg_rt_ctx *c = fg_ctx(s);
    c->exec_count++;
    c->exec_mode = mode;
    if (sched && params) {
        const uint32_t *vtd = get_param_td(params, 5);
        const uint32_t *dtd = 0;
        uint32_t vh = 0u, vw = td_dim2d(vtd, &vh);
        if (vw == 0u) {
            vtd = 0;
        } else if (vw >= 640u && vh >= 360u) {
            int k;
#pragma clang loop unroll(disable)
            for (k = 0; k < 8; k++) {
                const uint32_t *cand = get_param_td(params, k);
                uint32_t dh = 0u, dw = td_dim2d(cand, &dh);
                if (dw == vw && dh == vh && cand[0] != vtd[0] && ((cand[1] >> 20) & 0x1ffu) == 0x16u) {
                    dtd = cand;
                    break;
                }
            }
        }
        volatile uint32_t *vd = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_VEL_TD_OFF));
        volatile uint32_t *seqp = &sched->td_seq;
        uint32_t seq0 = __atomic_load_n(seqp, __ATOMIC_RELAXED);
        __atomic_store_n(seqp, seq0 + 1u, __ATOMIC_RELEASE);
        __asm__ volatile("" ::: "memory");
        if (vtd) copydw(vd, vtd, 8u); else vd[0] = 0u;
        if (dtd) copydw(vd + 8, dtd, 8u); else vd[8] = 0u;
        __asm__ volatile("" ::: "memory");
        __atomic_store_n(seqp, seq0 + 2u, __ATOMIC_RELEASE);
    }
    if (is_reg(c))
        start_fg_pace_thread(s, c, sched);
    if (!FG_NO_FN(s->fn_proc_time_us)) {
        uint64_t now = ((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
        if (pace_active(s, c) && c->last_exec_us && !FG_NO_FN(s->fn_usleep) &&
            !(sched && fg_jit_paces(fg_jit_of(sched), (uint32_t)now))) {
#if FG_ONLY60
            {
                uint64_t next_us = 0ull;
                if (sched) {
#else
            uint32_t target_us = target_frame_us(c);
            if (target_us > 18000u) {
                uint64_t next_us = c->last_exec_us + (uint64_t)target_us;
                if (is_60hz_mode(c, target_us) && sched) {
#endif
                    next_us = c->last_exec_us + 33000ull;
                    volatile uint32_t *last_skips = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_LAST_SKIPS_OFF));
                    uint32_t cur_skips = __atomic_load_n(&c->fg_skip_cnt, __ATOMIC_RELAXED);
                    if (cur_skips > *last_skips) {
                        *last_skips = cur_skips;
                        next_us += 2000ull;
                    }
                }
                if (now < next_us && (next_us - now) <= 50000ull)
                    now = sleep_until(s, next_us, 0);
            }
        }
        if (c->last_exec_us) {
            uint64_t dt64 = now - c->last_exec_us;
            if (dt64 - 1ull < (uint64_t)(FG_SCHED_STALL_US - 1u)) {
                uint32_t dt = (uint32_t)dt64;
                uint32_t prev_avg = __atomic_load_n(&c->avg_dt_us, __ATOMIC_RELAXED);
                c->last_dt_us = dt;
                __atomic_store_n(&c->avg_dt_us, prev_avg ? ((prev_avg * 7u + dt) >> 3) : dt, __ATOMIC_RELAXED);
            }
        }
        c->last_exec_us = now;
    }
#if FG_ELASTIC
#if FG_ONLY60                   /* one function with this one: smaller, and s and sched are at hand */
#define FG_COPY_WITH(...) (s, sched, ##__VA_ARGS__)
#else
#define FG_COPY_WITH(...) (__VA_ARGS__)
#endif
    struct fg_agc_cb *cb = copy_begin FG_COPY_WITH();
    void *ret = ((fn_upscaler_exec_t)(uintptr_t)(mode == 6u ? s->fn_taa2u_exec : s->fn_pssr_exec))(out, ctx, params);
#if FG_TINT
    if (cb) {
        copy_end FG_COPY_WITH(cb);
        tint_record(out, cb);
    }
#else
    if (cb)
        copy_end FG_COPY_WITH(cb);
#endif
    return ret;
#else
    return ((fn_upscaler_exec_t)(uintptr_t)(mode == 6u ? s->fn_taa2u_exec : s->fn_pssr_exec))(out, ctx, params);
#endif
}
static inline void teardown_fg_bufs(const struct fg_rt_syms *s, struct fg_rt_ctx *c, int32_t handle) {
    uint32_t was_reg = __atomic_load_n(&c->reg_state, __ATOMIC_ACQUIRE);
    __atomic_fetch_and(&c->reg_state, ~(FG_BUFFER_REGISTERED | FG_BUFFER_SDR | FG_BUFFER_UNSUPPORTED), __ATOMIC_ACQ_REL);
#if FG_ONLY60
    struct fg_pace_ctl *sc = fg_sched(c);
#endif
    FG_DRAIN(s, c, sc);
    if (!s->fn_unreg_bufs || handle < 0)
        return;
#if !FG_ONLY60
    struct fg_pace_ctl *sc = fg_sched(c);
#endif
    fn_usleep_t uslp = (fn_usleep_t)(uintptr_t)s->fn_usleep;
    uint32_t tries = 0u;
    int flipped = 0;
    while (tries++ < 100u) {
        int32_t cb = -1, pend = poll_flip_st(s, handle, 0, &cb);
        if (!is_fg_buf(cb) && pend <= 0)
            break;
        if (is_fg_buf(cb) && pend == 0 && !flipped && !FG_NO_FN(s->fn_submit_flip)) {
            ((fn_submit_flip_t)(uintptr_t)s->fn_submit_flip)(
                handle, (int32_t)(c->last_real_buf & 1u), 1, sc->last_flip_arg);
            flipped = 1;
        }
        if (!FG_NO_FN(uslp)) uslp(1000u);
    }
    uint32_t n = (was_reg & FG_BUFFER_REGISTERED) ? 5u : 1u;
    while (n-- && ((fn_unreg_bufs_t)(uintptr_t)s->fn_unreg_bufs)(handle, FG_BUF_SET_IDX) != 0)
        if (!FG_NO_FN(uslp)) uslp(1000u);
}
static FG_NOINLINE void init_fg_dmem(const struct fg_rt_syms *s, struct fg_rt_ctx *c) {
    if (FG_NO_FN(s->fn_alloc_dmem) || FG_NO_FN(s->fn_map_dmem) || FG_NO_FN(s->fn_dmem_size))
        return;
    int64_t phys = 0;
    void *va = 0;
    uint64_t dmem_sz = ((fn_dmem_size_t)(uintptr_t)s->fn_dmem_size)();
    uint32_t buf_sz = 0x04000000u; /* PS5 VideoOut RegisterBuffers2 requires >= 2 buffers (64 MiB) */
#if FG_ELASTIC
    /* The daemon may have reserved more, for the copies of fg_copy.h. Without that much in one piece, or when it
     * cannot be mapped: as always. */
    volatile struct fg_copy_kit *kit = fg_copy_kit_of(s);
    int32_t arc, mrc;
    for (;; kit->extra = 0u) {
        buf_sz = 0x04000000u + kit->extra;
        mrc = 0;
        arc = ((fn_alloc_dmem_t)(uintptr_t)s->fn_alloc_dmem)(0, (int64_t)dmem_sz, buf_sz, 0x200000u, 3, &phys);
        if (arc == 0)
            mrc = ((fn_map_dmem_t)(uintptr_t)s->fn_map_dmem)(&va, buf_sz, 0x33, 0, phys, 0x200000u);
        if ((arc | mrc) == 0 || buf_sz == 0x04000000u)
            break;
    }
    if (arc == 0) {
        __atomic_fetch_or(&c->reg_state, 2u, __ATOMIC_RELAXED);
#else
    int32_t arc = ((fn_alloc_dmem_t)(uintptr_t)s->fn_alloc_dmem)(0, (int64_t)dmem_sz, buf_sz, 0x200000u, 3, &phys);
    int32_t mrc = 0;
    if (arc == 0) {
        __atomic_fetch_or(&c->reg_state, 2u, __ATOMIC_RELAXED);
        mrc = ((fn_map_dmem_t)(uintptr_t)s->fn_map_dmem)(&va, buf_sz, 0x33, 0, phys, 0x200000u);
#endif
    } else if (s->flags & FG_FLAG_LATE_REG) {
        /* Fallback when attached to an already-open Base PS5 process whose
         * Direct Memory is full: use host-verified all-zero 64 MiB GPU+CPU tail. */
        uint64_t fb_va = *(const uint64_t *)((const uint8_t *)s + sizeof(*s) + 80u);
        if (valid_va(fb_va)) {
            va = (void *)(uintptr_t)fb_va;
            arc = 0;
            mrc = 0;
            __atomic_fetch_or(&c->reg_state, 2u, __ATOMIC_RELAXED);
        }
    }
    c->fg_alloc_rc = arc;
    c->fg_map_rc = mrc;
    if (arc == 0 && mrc == 0 && va) {
        __atomic_fetch_or(&c->reg_state, 4u, __ATOMIC_RELAXED);
        c->fg_buf_phys = (uint64_t)phys;
        struct fg_pace_ctl *sc = (struct fg_pace_ctl *)(uintptr_t)((uint64_t)(uintptr_t)va + FG_SCRATCH_OFF + FG_SCHED_OFF);
        __asm__("" : "+r"(sc));
        zerodw(sc, (uint32_t)(sizeof(*sc) / sizeof(uint32_t)));
        *(volatile uint32_t *)&sc->prev_wait_us = FG_SCHED_WAIT_UNKNOWN;
        /* full build: and struct fg_copy with its slots, which follow */
        zerodw(fg_jit_of(sc), FG_ELASTIC ? (uint32_t)(FG_COPY_SLOT_OFF + FG_COPY_SLOTS * 256u - FG_JIT_OFF) / 4u
                                         : (uint32_t)(sizeof(struct fg_jit) / sizeof(uint32_t)));
        __atomic_store_n(&c->fg_buf_va, (uint64_t)(uintptr_t)va, __ATOMIC_RELEASE);
    }
}
#if FG_ONLY60
static FG_NOINLINE uint32_t swap_format(const void *attr) {
    return fg_swap_flags(attr);
}
#else
#define swap_format fg_swap_flags
#endif
static FG_NOINLINE void fg_register_buf2(const struct fg_rt_syms *s, struct fg_rt_ctx *c,
                                         int32_t handle, const void *attr,
                                         int32_t category, void *option, uint32_t registration) {
    uint64_t fg_b[8];
    int32_t nbuf = FG_ONLY60 ? 2 : 2 - ((c->reg_state & FG_BUFFER_SINGLE_BUF) != 0u);    /* nothing sets that bit */
    if ((s->flags & FG_FLAG_REUSE_BUF) && s->fn_unreg_bufs)
        ((fn_unreg_bufs_t)(uintptr_t)s->fn_unreg_bufs)(handle, FG_BUF_SET_IDX);
    zerodw(fg_b, 16u);
    fg_b[0] = c->fg_buf_va;
    fg_b[4] = c->fg_buf_va + FG_BUF3_OFF;
    c->fg_buf_rc = ((fn_reg_bufs2_t)(uintptr_t)s->fn_reg_bufs2)(
        handle, FG_BUF_SET_IDX, FG_BUF_IDX_A, fg_b, nbuf, attr, category, option);
    if (c->fg_buf_rc >= 0)
        __atomic_fetch_or(&c->reg_state, registration, __ATOMIC_RELEASE);
}

__attribute__((used, visibility("hidden")))
int32_t fg_hook_reg_bufs2(int32_t handle, int32_t set_idx, int32_t start_idx,
                          const void *bufs, int32_t num, const void *attr,
                          int32_t category, void *option) {
    const struct fg_rt_syms *s = fg_syms();
    struct fg_rt_ctx *c = fg_ctx(s);
    fn_reg_bufs2_t orig = (fn_reg_bufs2_t)(uintptr_t)s->fn_reg_bufs2;
    __atomic_fetch_or(&c->reg_state, 0x10u, __ATOMIC_RELAXED);
#if !FG_ONLY60
    /* Fallback 120 Hz negotiation (#82) */
    {
        volatile uint32_t *f120_st = (volatile uint32_t *)((char *)c - (FG_RT_CTX_RVA - FORCE120_STATUS_RVA));
        if (handle >= 0 && *f120_st == 0u) {
            const uint64_t *f120_sym = (const uint64_t *)((const char *)s - (FG_RT_SYMS_RVA - FORCE120_SYM_RVA));
            if (f120_sym[1] && f120_sym[2]) {
                int32_t ok = (((fn_vo_cfg_t)(uintptr_t)f120_sym[1])(handle, 15, 0, 0, 0) > 0 &&
                              ((fn_vo_cfg_t)(uintptr_t)f120_sym[2])(handle, 15, 0, 0, 0) >= 0);
                *f120_st = ok ? 1u : 2u;
            }
        }
    }
#endif
    if (c->fg_buf_va)
        teardown_fg_bufs(s, c, handle);
    int is_swap = ((set_idx | start_idx | (num ^ 2)) == 0 && bufs);
    uint32_t registration = FG_BUFFER_REGISTERED;
    uint32_t format = 0u;
    if (is_swap) {
        format = swap_format(attr);
        if (format == FG_BUFFER_UNSUPPORTED) {
            __atomic_fetch_or(&c->reg_state, FG_BUFFER_UNSUPPORTED, __ATOMIC_RELEASE);
#if FG_ONLY60
            is_swap = 0;                /* a buffer set that is not ours to touch, like any other */
#else
            return orig(handle, set_idx, start_idx, bufs, num, attr, category, option);
#endif
        }
    }
    if (is_swap) {
        __atomic_fetch_and(&c->reg_state, ~FG_BUFFER_UNSUPPORTED, __ATOMIC_RELAXED);
        registration |= format;
        const uint64_t *b = (const uint64_t *)bufs;
        uint64_t b0 = b[0], b1 = b[4];
        __atomic_store_n(&c->vo_handle, handle, __ATOMIC_RELAXED);
        __atomic_store_n(&c->swap_bufs[0], b0, __ATOMIC_RELEASE);
        __atomic_store_n(&c->swap_bufs[1], b1, __ATOMIC_RELEASE);
        uint32_t inf_w = s->out_w ? s->out_w : 3840u;
        if (b0 && b1) {
            uint32_t mb = (uint32_t)(((b1 > b0) ? (b1 - b0) : (b0 - b1)) >> 20);
            if ((mb - 4u) < 36u)
                inf_w = (mb < 12u) ? 1920u : ((mb < 24u) ? 2560u : 3840u);
        }
        __atomic_store_n(&c->swap_w, (uint16_t)inf_w, __ATOMIC_RELEASE);
        __atomic_store_n(&c->swap_h, (uint16_t)((inf_w * 9u) >> 4), __ATOMIC_RELEASE);
        __atomic_fetch_or(&c->reg_state, 1u, __ATOMIC_RELAXED);
        if (c->fg_buf_va) {
#if FG_ONLY60
            struct fg_pace_ctl *sched = fg_sched(c);
            volatile uint32_t *vd = (volatile uint32_t *)((uintptr_t)sched - (FG_SCHED_OFF - FG_VEL_TD_OFF));
#else
            volatile uint32_t *vd = (volatile uint32_t *)(uintptr_t)(c->fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF);
#endif
            vd[0] = 0u;
            vd[8] = 0u;
#if FG_ONLY60
            zerodw(fg_copy_of(sched)->slot_tok, 4u);
#endif
            __asm__ volatile("" ::: "memory");
            registration |= FG_BUFFER_REREGISTERED;
        } else {
            init_fg_dmem(s, c);
        }
    }
    int32_t rc = orig(handle, set_idx, start_idx, bufs, num, attr, category, option);
    if (is_swap && rc >= 0 && c->fg_buf_va)
        fg_register_buf2(s, c, handle, attr, category, option, registration);
    return rc;
}
__attribute__((used, visibility("hidden")))
int32_t fg_hook_submit_flip(int32_t handle, int32_t buf_idx, int32_t flip_mode, int64_t flip_arg) {
    const struct fg_rt_syms *s = fg_syms();
    fg_ctx(s)->flip_count++;
    return ((fn_submit_flip_t)(uintptr_t)s->fn_submit_flip)(handle, buf_idx, flip_mode, flip_arg);
}
__attribute__((used, visibility("hidden")))
int32_t fg_hook_set_flip_rate(int32_t handle, int32_t rate) {
    const struct fg_rt_syms *s = fg_syms();
    struct fg_rt_ctx *c = fg_ctx(s);
    __atomic_store_n(&c->game_flip_rate, rate, __ATOMIC_RELAXED);
#if FG_ONLY60
    /* Not pace_active: the target may change without another call of this. Rates for a 120 Hz output stay the game's. */
    if (rate == 1 && pace_ready(s, c))
        rate = 0;
    else
#else
    if (pace_active(s, c) && rate > 0) {
        rate = 0;
    } else if ((s->flags & FG_FLAG_XOM_RATE_FIX) &&
               *(const volatile uint32_t *)((const char *)c - (FG_RT_CTX_RVA - FORCE120_STATUS_RVA)) == 1u) {
        uint32_t g_us = *(const volatile uint32_t *)((const char *)c + (FG_TARGET_FT_US_RVA - FG_RT_CTX_RVA));
        rate = (g_us && g_us <= 27000u) ? (int32_t)((g_us > 10000u) + (g_us > 18500u)) : 1;
    } else
#endif
    if (rate > 2) {
        rate = 1; /* keep rate>2->1 clamp to prevent 120 Hz + 30 FPS SetFlipRate(3) boot crash */
    }
    return ((fn_set_flip_rate_t)(uintptr_t)s->fn_set_flip_rate)(handle, rate);
}
__attribute__((used, visibility("hidden")))
int32_t fg_hook_get_flip_status(int32_t handle, void *status_ptr) {
    const struct fg_rt_syms *s = fg_syms();
    struct fg_rt_ctx *c = fg_ctx(s);
    if ((s->flags & FG_FLAG_LATE_REG) && handle > 0 &&
        (__atomic_load_n(&c->reg_state, __ATOMIC_ACQUIRE) & 0x10u) == 0u &&
        (__atomic_fetch_or(&c->reg_state, 0x10u, __ATOMIC_ACQ_REL) & 0x10u) == 0u) {
        const uint8_t *attr = (const uint8_t *)s + sizeof(*s);
        uint32_t fmt = swap_format(attr);
        __atomic_store_n(&c->vo_handle, handle, __ATOMIC_RELAXED);
        if (fmt == FG_BUFFER_UNSUPPORTED) {
            __atomic_fetch_or(&c->reg_state, FG_BUFFER_UNSUPPORTED, __ATOMIC_RELEASE);
        } else {
            __atomic_fetch_or(&c->reg_state, 1u, __ATOMIC_RELAXED);
            init_fg_dmem(s, c);
            if (c->fg_buf_va)
                fg_register_buf2(s, c, handle, attr, 0, (void *)0, FG_BUFFER_REGISTERED | fmt);
        }
    }
    int32_t rc = ((fn_get_flip_st_t)(uintptr_t)s->fn_get_flip_st)(handle, status_ptr);
    if (rc == 0 && status_ptr) {
        struct fg_pace_ctl *sched = fg_sched(c);
        if (sched) {
            uint32_t spin = 0u;
            while (__atomic_exchange_n(&sched->busy, 1u, __ATOMIC_ACQUIRE) != 0u && ++spin < 256u)
                __asm__ volatile("pause" ::: "memory");
            if (spin < 256u) {
                const uint64_t *st = (const uint64_t *)status_ptr;
                if (handle != sched->last_vo_handle) {
                    sched->last_vo_handle = handle;
                    sched->last_flip_count = 0ull;
                }
                if (st[0] > sched->last_flip_count) {
                    int32_t cb = (int32_t)st[7];
                    sched->last_flip_count = st[0];
                    copydw(c->flip_st_raw, st, 16u);
                    if (is_fg_buf(cb)) {
                        c->saw_buf2++;
                    } else if ((uint32_t)cb <= 1u) {
#if !FG_ONLY60
                        uint32_t wait_us = fg_sched_wait_us(st[2], st[4], s->tsc_khz);
#endif
                        __atomic_store_n(&sched->last_flip_arg, (int64_t)st[3], __ATOMIC_RELAXED);
                        __atomic_store_n(&c->last_real_buf, (uint32_t)cb, __ATOMIC_RELEASE);
#if FG_ONLY60                               /* what is left of it: how long a frame took only matters at 120 Hz */
                        if (st[1] > sched->last_real_us) {
                            sched->last_real_us = st[1];
                            __atomic_fetch_add(&sched->real_flips, 1u, __ATOMIC_RELEASE);
                        }
#else
                        fg_sched_on_real_flip(sched, st[1], wait_us);
#endif
                    }
                }
                __atomic_store_n(&sched->busy, 0u, __ATOMIC_RELEASE);
            }
        }
        uint32_t *cb_out = (uint32_t *)status_ptr + 14;
        if (is_fg_buf((int32_t)*cb_out))
            *cb_out = __atomic_load_n(&c->last_real_buf, __ATOMIC_RELAXED) & 1u;
    }
    return rc;
}
/* Wait here, before the game samples the controller, for the time the frame would otherwise spend
 * queued after it. Only while the game reads the pad exactly once per presented 3D frame. Never
 * waits for anything but time: 60 ms at most, 180 ms for the one-off check. */
#if FG_ONLY60
#define FG_JIT_WAIT() jit_wait(); FG_ENV(s, sched)
static FG_NOINLINE void jit_wait(void) {
    FG_ENV(s, sched);
    struct fg_rt_ctx *c = fg_ctx(s);
#else
#define FG_JIT_WAIT() const struct fg_rt_syms *s = fg_syms(); jit_wait(s)
static FG_NOINLINE void jit_wait(const struct fg_rt_syms *s) {
    struct fg_rt_ctx *c = fg_ctx(s);
    struct fg_pace_ctl *sched = fg_sched(c);
#endif
    if (!sched || FG_NO_FN(s->fn_usleep) || FG_NO_FN(s->fn_proc_time_us))
        return;
#if FG_ONLY60
    struct fg_jit *j = fg_jit_at(fg_jit_of(sched), 0u);
#else
    struct fg_jit *j = fg_jit_of(sched);
#endif
    uint32_t t0 = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)(), now = t0;
    if (t0 - j->rel_us[j->ix % FG_JIT_RING] < FG_JIT_SAME_US)
        return;                 /* a second read for the same frame */
    uint32_t flips = __atomic_load_n(&sched->sf_calls, __ATOMIC_RELAXED), quiet = t0;
    const volatile struct fg_rt_ctrl *ctrl = fg_ctrl(s);
    fg_jit_lock(j, flips, __atomic_load_n(&c->exec_count, __ATOMIC_RELAXED));
    uint32_t on = j->lock && j->off_ok && j->fails < 3u && ((ctrl->pp_flags >> 24) & 1u) &&
                  ctrl->fg_mode != 0u && pace_active(s, c)
#if !FG_ONLY60
                  && is_60hz_mode(c, target_frame_us(c))
#endif
                  ;
    if (!on)
        fg_jit_restart(j);
    j->on = on;
#if FG_ONLY60
    uint32_t *extra = &j->top[0];           /* what the margin is made from: it comes back from there with every frame */
#else
    uint32_t *extra = &j->extra_us;
#endif
    if ((ctrl->pp_flags & (1u << 27)) && *extra > FG_JIT_EXTRA_LOW)
        *extra = FG_JIT_EXTRA_LOW;          /* reflex=2: rather a repeat than lag */
    /* Which pad read belongs to which frame? Hold this one until the frames already under way have
     * all been presented. The frames queued for the screen cover most of this single pause. */
    uint32_t since = now - j->drain_us, drain = on && !j->proved && since > j->drain_gap;
#if FG_ONLY60
    uint32_t most = on ? drain ? 180000u : 60000u : 0u;
    while (now - t0 < most &&
#else
    while (on && now - t0 < (drain ? 180000u : 60000u) &&
#endif
           __atomic_load_n(&sched->held_flush, __ATOMIC_ACQUIRE) == 0u) {
        uint32_t nap = 1000u;
        if (drain) {
            uint32_t f = __atomic_load_n(&sched->sf_calls, __ATOMIC_RELAXED);
            if (f != flips) {
                flips = f;
                quiet = now;
            }
            if (now - quiet > FG_JIT_DRY_US + (j->busy_us >> 1)) {
                fg_jit_prove(j, flips);
                break;
            }
        } else {
            uint32_t pending;
            int32_t w = fg_jit_wait_us(j, now, &pending, FG_ONLY60 ? FG_PP_PACE_MAX(&ctrl->pp_flags) : 0u);
            if (w < 150)
                break;
            if (pending)
                nap = 200u;
            else if (w < 1200)
                nap = (uint32_t)w - 50u;
        }
        ((fn_usleep_t)(uintptr_t)s->fn_usleep)(nap);
        now = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
    }
    if (drain) {
        j->drain_us = now;
        j->drain_gap = since > j->drain_gap * 4u ? FG_JIT_DRAIN_GAP : j->drain_gap * 2u;
        if (j->drain_gap > FG_JIT_DRAIN_MAX)
            j->drain_gap = FG_JIT_DRAIN_MAX;
        if (!j->proved && now - t0 >= 180000u)
            j->fails++;         /* frames kept coming without a pad read */
    }
    j->sleep_us = now - t0;
    j->rel_us[(j->ix + 1u) % FG_JIT_RING] = now;
    j->rel_ex[(j->ix + 1u) % FG_JIT_RING] = j->extra_us;
    __atomic_store_n(&j->ix, j->ix + 1u, __ATOMIC_RELEASE);
}
#if FG_ONLY60
__attribute__((used, visibility("hidden")))
int32_t fg_hook_pad_read_state(int32_t handle, void *data) {
    const int32_t count = 0, is_read = 0;
#else
static FG_NOINLINE int32_t pad_hook_common(int32_t handle, void *data, int32_t count, int is_read) {
#endif
    FG_JIT_WAIT();
    int32_t rc = ((fn_pad_read_t)(uintptr_t)s->fn_pad_read_state)(handle, data, count);
    if ((is_read ? (rc > 0) : (rc == 0)) && data) {
        const uint8_t *b = (const uint8_t *)data;
        struct fg_rt_ctx *c = fg_ctx(s);
        __atomic_store_n((uint32_t *)((char *)c - (FG_RT_CTX_RVA - VT_PAD_BTN_RVA)), *(const uint32_t *)data, __ATOMIC_RELAXED);
#if !FG_ONLY60
        struct fg_pace_ctl *sched = fg_sched(c);
#endif
        if (sched) {
            __atomic_store_n(&sched->pad_handle, handle, __ATOMIC_RELAXED);
            __atomic_store_n(&sched->pad_rx, (int32_t)b[6] - 128, __ATOMIC_RELAXED);
            __atomic_store_n(&sched->pad_ry, (int32_t)b[7] - 128, __ATOMIC_RELAXED);
            __atomic_fetch_add(&sched->pad_calls, 1u, __ATOMIC_RELAXED);
        }
    }
    return rc;
}
#if !FG_ONLY60
__attribute__((used, visibility("hidden")))
int32_t fg_hook_pad_read_state(int32_t handle, void *data) {
    return pad_hook_common(handle, data, 0, 0);
}
__attribute__((used, visibility("hidden")))
int32_t fg_hook_pad_read(int32_t handle, void *data, int32_t count) {
    return pad_hook_common(handle, data, count, 1);
}
#endif
__attribute__((used, visibility("hidden")))
void *fg_hook_taa2u_exec(void *out, void *ctx, void *params) {
    return FG_RUN_UPSCALER(6u, out, ctx, params);
}
__attribute__((used, visibility("hidden")))
void *fg_hook_pssr_exec(void *out, void *ctx, void *params) {
    return FG_RUN_UPSCALER(5u, out, ctx, params);
}
static inline void dcb_probe_eop(struct dcb_probe *p,
                                 struct fg_pace_ctl *sched, uint64_t a0, uint32_t reflex_on) {
    p->slot = 0;
    p->eop_val = 0u;
    if (!sched)
        return;
    __atomic_fetch_add(&sched->dcb_calls, 1u, __ATOMIC_RELAXED);
    uint32_t qh = __atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE);
    uint32_t qn = __atomic_load_n(&sched->held_tail, __ATOMIC_ACQUIRE) - qh;
    if (qn > 4u) qn = 0u;
    if ((!qn && !reflex_on) || !valid_va(a0))
        return;
    const volatile uint64_t *qw = (const volatile uint64_t *)(uintptr_t)a0;
    uint64_t cur_va = qw[0];
    uint32_t cur_dw = (uint32_t)qw[1];
    if (!valid_va(cur_va) || (cur_dw - 4u) > 0xffffcu)
        return;
    volatile struct fg_held_slot *first_unready = 0, *matched = 0;
    uint32_t hop;
#pragma clang loop unroll(disable)
    for (hop = 0u; hop < 8u; hop++) {
        const volatile uint32_t *dw = (const volatile uint32_t *)(uintptr_t)cur_va;
        if (!matched && qn) {
            uint64_t len = (uint64_t)cur_dw * 4ull;
            for (uint32_t i = 0u; i < qn; i++) {
                uint32_t idx = (qh + i) & 3u;
                volatile struct fg_held_slot *cand = &sched->held_q[idx];
                if (!__atomic_load_n(&cand->ready, __ATOMIC_ACQUIRE)) {
                    if (!first_unready) first_unready = cand;
                    uint64_t d = sched->held_dcb[idx];
                    if (d == a0 || (d - cur_va) <= len) {
                        matched = cand;
                        break;
                    }
                }
            }
        }
        uint32_t nl = 0u;
        while (cur_dw >= 4u && nl++ < 16u) {
            uint32_t last = dw[cur_dw - 1u];
            if (last != 0x80000000u && last != 0xffff1000u) break;
            cur_dw--;
        }
        if (cur_dw < 4u)
            break;
        const volatile uint32_t *t4 = dw + (cur_dw - 4u);
        if (t4[0] != 0xc0023f00u)
            break;
        uint64_t ib_va = *(const volatile uint64_t *)(const volatile void *)(t4 + 1) & ~3ull;
        uint32_t ib_dw = t4[3] & 0xfffffu;
        if (!valid_va(ib_va) || ib_dw < 4u)
            break;
        cur_va = ib_va;
        cur_dw = ib_dw;
    }
    if (cur_dw >= 8u && (first_unready || reflex_on)) {
        const volatile uint32_t *base = (const volatile uint32_t *)(uintptr_t)cur_va;
        const volatile uint32_t *rm = (matched || !qn) ? (base + (cur_dw - 8u)) : base;
        for (;;) {
            if (rm[0] == 0xc0064900u && (rm[1] & 0xf00u) == 0x500u &&
                (rm[2] & 0x00020000u) == 0u && (rm[2] - 0x20000000u) < 0x40000000u) {
                uint64_t va = *(const volatile uint64_t *)(const volatile void *)(rm + 3) & ~3ull;
                uint32_t val = rm[5];
                if (valid_va(va) && val) {
                    p->eop_va = va;
                    p->eop_val = val;
                    p->slot = matched ? matched : first_unready;
                    return;
                }
            }
            if (rm == base) break;
            rm = base;
        }
    }
}
__attribute__((used, visibility("hidden")))
int64_t fg_hook_submit_dcb(uint64_t a0, uint64_t a1, uint64_t a2,
                           uint64_t a3, uint64_t a4, uint64_t a5) {
#if FG_ONLY60                   /* on the stack at once, not in five registers that the code below needs */
    volatile uint64_t keep[5] = { a1, a2, a3, a4, a5 };
#endif
    FG_ENV(s, sched);
    if (sched) {
        uint32_t qh = __atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE);
        uint32_t qt = __atomic_load_n(&sched->held_tail, __ATOMIC_ACQUIRE);
        if ((qt - qh) - 1u < 4u) {
            /* Wait only for frames that were submitted. With two of them recorded ahead, waiting for the
             * newer one is waiting for this very submit: the picture froze until the time limit. */
            uint32_t sub_qt = qt;
            while (sub_qt != qh && !__atomic_load_n(&sched->held_q[(sub_qt - 1u) & 3u].ready, __ATOMIC_ACQUIRE))
                sub_qt--;
            struct fg_jit *j = fg_jit_of(sched);
            uint32_t t0 = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)(), t1;
            wait_fence(s, &sched->fg_done_head, sub_qt, 1500u);
            t1 = (uint32_t)((fn_proc_time_us_t)(uintptr_t)s->fn_proc_time_us)();
            qt = (qt - 1u) & 3u;
            j->slot_gate_us[qt] = t1 - t0;
            j->slot_sub_us[qt] = t1;
        }
    }
    uint32_t reflex_on = (__atomic_load_n(&fg_ctrl(s)->pp_flags, __ATOMIC_RELAXED) >> 24) & 1u;
    struct dcb_probe p;
    dcb_probe_eop(&p, sched, a0, reflex_on);
#if FG_ONLY60
    int64_t rc = ((fn_submit_dcb_t)(uintptr_t)s->fn_submit_dcb)(a0, keep[0], keep[1], keep[2], keep[3], keep[4]);
#else
    int64_t rc = ((fn_submit_dcb_t)(uintptr_t)s->fn_submit_dcb)(a0, a1, a2, a3, a4, a5);
#endif
    if (rc == 0 && p.eop_val != 0u) {
        if (p.slot) {
            p.slot->eop_va = p.eop_va;
            p.slot->eop_val = p.eop_val;
            __atomic_store_n(&p.slot->ready, 1u, __ATOMIC_RELEASE);
        }
        if (reflex_on &&
            (p.eop_va != sched->reflex_eop_va || p.eop_val != sched->reflex_eop_val)) {
            uint64_t pva = sched->reflex_eop_va;
            uint32_t pval = sched->reflex_eop_val;
            sched->reflex_prev_val = pval;
            sched->reflex_eop_va = p.eop_va;
            sched->reflex_eop_val = p.eop_val;
            wait_fence(s, (const volatile uint32_t *)(uintptr_t)pva, pval, 350u);
        }
    }
    return rc;
}
__attribute__((used, visibility("hidden")))
uint32_t *fg_hook_dcb_set_flip(void *dcb, uint32_t vo_handle, int32_t buf_idx,
                               uint32_t flip_mode, int64_t flip_arg) {
    FG_ENV(s, sched);
    struct fg_rt_ctx *c = fg_ctx(s);
#if FG_ONLY60
#define fn s->fn_dcb_set_flip   /* the installer of this build only puts the hook in place of this very function */
#else
    uint64_t fn = s->fn_dcb_set_flip;
    if (!fn && sched)
        fn = sched->fn_dcb_set_flip;
    if (!fn)
        return (uint32_t *)0;
#endif
    uint32_t pad_ix = 0u;
    if (sched)
        pad_ix = fg_jit_frame_ix(fg_jit_of(sched), __atomic_add_fetch(&sched->sf_calls, 1u, __ATOMIC_RELAXED));
    if (sched && (uint32_t)buf_idx <= 1u && pace_active(s, c)) {
        uint32_t ec = __atomic_load_n(&c->exec_count, __ATOMIC_RELAXED);
        uint32_t prev_ec = sched->last_sf_exec;
        sched->last_sf_exec = ec;
        if (ec != prev_ec && ec > 40u) {
            uint32_t fm = fg_ctrl(s)->fg_mode;
            uint32_t wp = 0u, max_wp = fm ? 500u : 90u;
            for (;;) {
                if (fm) {
                    uint32_t qt = __atomic_load_n(&sched->held_tail, __ATOMIC_RELAXED);
                    if ((qt - __atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE)) < 2u) {
                        uint32_t idx = qt & 3u;
                        struct fg_held_slot *slot = &sched->held_q[idx];
#if FG_ONLY60
                        __asm__("" : "+r"(slot));
#endif
                        uint64_t cmd_ptr = valid_va((uint64_t)(uintptr_t)dcb) ? *(const uint64_t *)dcb : 0ull;
                        slot->buf = (uint32_t)buf_idx;
                        slot->mode = flip_mode;
                        slot->arg = (uint64_t)flip_arg;
                        slot->eop_va = 0ull;
                        *(uint64_t *)(void *)&slot->eop_val = 0ull;
                        sched->held_dcb[idx] = cmd_ptr;
                        fg_jit_of(sched)->slot_ix[idx] = pad_ix;
#if FG_ELASTIC
                        /* a frame without a new copy (menu, map, a pass too many) gets 0: the game's buffers */
                        struct fg_copy *cp = fg_copy_of(sched);
                        cp->slot_tok[idx] = __atomic_exchange_n(&cp->cur, 0u, __ATOMIC_ACQ_REL);
#endif
                        copydw((void *)((uintptr_t)sched + (FG_SLOT_TD_OFF - FG_SCHED_OFF) + (uint64_t)idx * 64ull),
                               (const void *)((uintptr_t)sched - (FG_SCHED_OFF - FG_VEL_TD_OFF)), 16u);
                        __atomic_store_n(&sched->held_tail, qt + 1u, __ATOMIC_RELEASE);
                        return (uint32_t *)(uintptr_t)cmd_ptr;
                    }
                } else {
                    int32_t cb = -1, p = poll_flip_st(s, (int32_t)vo_handle, 0, &cb);
                    if (p <= 0 || (p == 1 && is_fg_buf(cb)))
                        break;
                }
                if (FG_NO_FN(s->fn_usleep) || wp++ >= max_wp)
                    break;
                ((fn_usleep_t)(uintptr_t)s->fn_usleep)(200u);
                if (fg_ctrl(s)->fg_mode != fm || !pace_active(s, c))
                    break;
            }
        }
    }
    if (sched && __atomic_load_n(&sched->held_head, __ATOMIC_ACQUIRE) !=
                 __atomic_load_n(&sched->held_tail, __ATOMIC_ACQUIRE))
        FG_DRAIN(s, c, sched);
#if FG_ELASTIC
    if (sched) {        /* menu, map, loading: this flip is not ours, and the last frame of the world must not come back */
        *(volatile uint64_t *)(void *)&fg_jit_of(sched)->fill_on = 0ull;    /* and .filled */
#if FG_ONLY60
        zerodw(fg_copy_of(sched)->slot_tok, 4u);    /* nor be taken for the frame before the next one */
        fg_copy_of(sched)->cur = 0u;                /* nor its copy for the first frame after a pause */
#endif
    }
#endif
    return ((fn_dcb_set_flip_t)(uintptr_t)fn)(
        dcb, vo_handle, buf_idx, flip_mode, flip_arg);
#undef fn
}
