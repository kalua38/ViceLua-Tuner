/* test_fg_daemon.h -- the daemon's half of fg_copy=: its steps (fg_copy_host.h), the brake (fg_guard.h), the settings
 * file and the way through vt_bridge.c, against a small game made of the real game-side code and a pretend GPU. */
#include <stdlib.h>
#include <unistd.h>
#include "fg_follow.h"
#include "fg_copy_host.h"
#include "fg_guard.h"
#include "test_fg_trace.h"
#include "test_fg_lag.h"

extern unsigned long vt_bridge_test_ms;
extern uint32_t      vt_bridge_test_s;
extern const char   *vt_bridge_test_config;
extern uint32_t      xom_fg_test_build, xom_fg_test_shaders, xom_fg_test_part[3];
extern void        (*vt_bridge_test_nap)(uint32_t us);
extern uint32_t    (*vt_bridge_test_us)(void);

/* ---- the game ---- */
static uint8_t           *fd_mem;                   /* our scratch */
static struct fg_agc_cb   fd_cb;
static uint8_t            fd_rctx[0x600];           /* what lies in front of the command buffer object */
static uint32_t           fd_seg[8192];
static uint64_t           fd_tls[8], fd_ctx_va;     /* the render thread's own words; its thread pointer is &fd_tls[6] */
static uint64_t           fd_pool[3][8];            /* three more that take turns with it, each with its own buffer */
static struct fg_agc_cb   fd_pool_cb[3];
static uint32_t           fd_turn, fd_pool_n = 4u;
static uint32_t           fd_busy = 5u;             /* one frame in so many is still being recorded when somebody looks; the
                                                     * others left their object and their context empty, as on the console */
static uint64_t           fd_far[130];
static struct fg_copy_kit *fd_kit;
static struct fg_copy_kit fd_own_kit;
static struct fg_rt_ctx   fd_ctx;
static uint8_t            fd_page[0x4000];
static uint32_t           fd_btns, fd_locks, fd_lock_paused;
static const uint32_t     fd_td0[16] __attribute__((aligned(16))) = {
    0xfba20800u, 0xc1d00000u, 0x0167c27fu, 0x91b0022cu, 0u, 0x00700000u, 0x006b0000u, 0x00fba2f8u,
    0x105ef600u, 0xc1600000u, 0x0167c27fu, 0x91800204u, 0u, 0x00700000u, 0u, 0u
};
enum { FD_GOOD, FD_ZERO, FD_CONST, FD_NAN, FD_FOREIGN, FD_UNREADABLE };
static int      fd_gpu = 1, fd_find = 1, fd_content = FD_GOOD, fd_rd_fail, fd_wr_kit_only = 1, fd_ctrl_checks;
static uint32_t fd_shift;                           /* moves the picture on */
#define FD_CP    ((struct fg_copy *)(void *)(fd_mem + FG_COPY_OFF))
#define FD_BUF   ((uint64_t)(uintptr_t)fd_mem - FG_SCRATCH_OFF)
#define FD_CPVA  ((uint64_t)(uintptr_t)FD_CP)
#define FD_SETS  (FD_BUF + FG_COPY_MAIN)
#define FD_BASE  0x7000000000ull                    /* the game's program */
#define FD_DATA  0x7100000000ull                    /* the data page of the runtime */

static uint32_t *fd_nop(void *o, uint32_t n) {
    struct fg_agc_cb *b = (struct fg_agc_cb *)o;
    uint32_t *p = b->up;
    p[0] = 0xc0001000u | ((n - 2u) << 16);
    b->up = p + n;
    return p;
}
static uint16_t fd_half(float v) {
    uint32_t e = 15u;
    if (v <= 0.0f) return 0u;
    while (v < 1.0f && e > 1u) { v *= 2.0f; e--; }
    if (v < 1.0f) return (uint16_t)(v * 1024.0f);
    return (uint16_t)((e << 10) | (uint32_t)((v - 1.0f) * 1024.0f));
}
/* depth of an area of 256x128 texels, a little different from texel to texel */
static float fd_depth(uint32_t area, uint32_t i) {
    return 0.9f / (float)(1u + (area * 7u + fd_shift) % 97u) * (1.0f + (float)((i * 13u) % 32u) / 1000.0f);
}
/* reads of what the GPU wrote */
static int fd_texture(uint64_t a, uint8_t *o, uint32_t n) {
    uint64_t c = FD_SETS, off;
    uint32_t i;
    if (a >= c && a + n <= c + FG_COPY_BYTES) {
        off = (a - c) % FG_COPY_SET;
        if (fd_content == FD_UNREADABLE)
            return 0;                               /* "fine", but nothing was copied */
        for (i = 0u; i < n / 2u; i++) {
            uint16_t v;
            if (off < FG_COPY_DEPTH) {
                v = fd_half(0.001f * (float)(1u + (off / 2u + i + fd_shift) % 211u));
            } else {
                uint64_t t = off - FG_COPY_DEPTH + i * 2u;
                v = fd_half(fd_depth((uint32_t)(t >> 16) + (fd_content == FD_FOREIGN ? 7u : 0u), (uint32_t)t / 2u));
            }
            v = fd_content == FD_ZERO ? 0u : fd_content == FD_CONST ? 0x3800u : fd_content == FD_NAN ? (uint16_t)(0x7c01u + i % 9u) : v;
            memcpy(o + i * 2u, &v, 2u);
        }
        return 0;
    }
    if (a >= 0x105ef60000ull && a + n <= 0x105ef60000ull + 0x1000000ull) {   /* the game's depth: 20 blocks of 128x128 a row */
        off = a - 0x105ef60000ull;
        for (i = 0u; i < n / 4u; i++) {
            uint32_t blk = (uint32_t)((off + i * 4u) >> 16);
            float v = fd_depth(blk / 20u * 10u + blk % 20u / 2u, (uint32_t)(off / 4u) + i);
            memcpy(o + i * 4u, &v, 4u);
        }
        return 0;
    }
    return -1;
}
static int fd_in(uint64_t a, uint32_t n, const void *p, size_t sz) {
    return a >= (uint64_t)(uintptr_t)p && a + n <= (uint64_t)(uintptr_t)p + sz;
}
static uint64_t fd_bytes;
static uint32_t fd_reads;                           /* how much work the daemon makes of it */
static uint32_t fd_clock_n;                         /* not 0: the game's clock block is there, and this is its frame */
static uint32_t fd_clock_reads;
static int fd_clock(uint64_t a, uint8_t *o, uint32_t n) {
    static uint8_t page[0x1000];
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t at = FD_BASE + (prof->fwtimer_sys_rva & ~0xfffu);
    uint32_t b[7] = { 1000u + fd_clock_n * 36u, fd_clock_n, 1000u + fd_clock_n * 36u - 36u, 0u, 36u, 0u, 0u };
    float dt = 0.036f, inv = 1.0f / 0.036f;
    if (!fd_clock_n || a < at || a + n > at + sizeof(page))
        return -1;
    memcpy(&b[3], &dt, 4u);
    memcpy(&b[5], &inv, 4u);
    memcpy(page + (prof->fwtimer_sys_rva & 0xfffu), b, sizeof(b));
    memcpy(o, page + (a - at), n);
    fd_clock_reads++;
    return 0;
}
static uint32_t im_lies;
static uint8_t fq_lib[0x9000];
static int im_lie(uint8_t *o, uint32_t n);
static uint64_t fd_rd_nothing;                      /* a read here says "fine" and copies nothing */
static int      fd_rd_none;                         /* 1 = the same everywhere, 2 = in our own memory: a game that is closing, on the console for up to a second */
static int    (*fd_more_rd)(uint64_t a, uint8_t *o, uint32_t n);            /* more of the game: test_settings.h */
static int    (*fd_more_wr)(uint64_t a, const uint8_t *d, uint32_t n);
static int fd_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    const struct vt_build_profile *prof = vt_profile_get();
    (void)pid;
    fd_reads++;
    fd_bytes += n;
    if (fd_rd_fail)
        return -1;
    if (fd_more_rd && fd_more_rd(a, o, n) == 0)
        return 0;
    if (fd_rd_none == 1 || (fd_rd_none == 2 && fd_in(a, n, fd_mem, 0x10000u)) || (fd_rd_nothing && a == fd_rd_nothing))
        return 0;
    if (im_lies && a >= FD_BUF + FG_SCRATCH_OFF + FG_SCHED_OFF && a < FD_BUF + FG_SCRATCH_OFF + FG_JIT_OFF + sizeof(struct fg_jit) && im_lie(o, n))
        return 0;
    if (fd_in(a, n, fd_mem, 0x10000u) || fd_in(a, n, &fd_own_kit, sizeof(fd_own_kit)) || fd_in(a, n, fd_rctx, sizeof(fd_rctx)) ||
        fd_in(a, n, fd_tls, sizeof(fd_tls)) || fd_in(a, n, fd_pool, sizeof(fd_pool)) || fd_in(a, n, fd_pool_cb, sizeof(fd_pool_cb)) || fd_in(a, n, fd_far, sizeof(fd_far)) ||
        fd_in(a, n, fq_lib, sizeof(fq_lib)) || fd_in(a, n, &fd_cb, sizeof(fd_cb)) || fd_in(a, n, fd_seg, sizeof(fd_seg)) || fd_in(a, n, fd_td0, sizeof(fd_td0)))
        memcpy(o, (const void *)(uintptr_t)a, n);
    else if (a >= FD_DATA && a + n <= FD_DATA + sizeof(fd_page))
        memcpy(o, fd_page + (a - FD_DATA), n);
    else if (a == FD_BASE + prof->vt_pad_btn_rva && n == 4u)
        memcpy(o, &fd_btns, 4u);
    else if (a >= FD_BASE + prof->fg_rt_ctx_rva && a + n <= FD_BASE + prof->fg_rt_ctx_rva + sizeof(fd_ctx))
        memcpy(o, (const uint8_t *)&fd_ctx + (a - FD_BASE - prof->fg_rt_ctx_rva), n);
    else if (fd_clock(a, o, n) != 0)
        return fd_texture(a, o, n);
    return 0;
}
static uint32_t fd_calms, fd_calm_how;              /* fg_calm.h: the same for the threshold of the stretched frames */
static uint32_t fd_gaps, fd_gap_how;                /* fg_jit_hurry: how often, and 1 = refused, 2 = it says "fine" and nothing changes */
static void fd_check_marks(uint32_t stage);
static void im_check_open(uint64_t a, const uint8_t *d, uint32_t n);
static int  fd_watch;                               /* every write to the kit: is that step on the disk already? */
static void fq_check_leaves(uint64_t a, const uint8_t *d, uint32_t n);
static uint32_t fp_behind;                              /* the game was told that words may move, each time with the mark on the disk (test_fg_passes.h) */
static int fp_bridge;
static char fd_path[128];
static void fp_check_mark(uint64_t a, const uint8_t *d, uint32_t n) {
    struct vt_config c;
    uint32_t v;
    if (!fp_bridge || a != FD_DATA + (uint64_t)((const uint8_t *)&fd_kit->tail - (const uint8_t *)fd_page) || n != 4u)
        return;
    memcpy(&v, d, 4u);
    if (!v)
        return;
    assert(vt_config_load(&c, fd_path) == 0 && c.fg_run && c.fg_copy == 4u);
    fp_behind++;
}
static int fd_wr(uint32_t pid, uint64_t a, const uint8_t *d, uint32_t n) {
    (void)pid;
    fp_check_mark(a, d, n);
    if (fd_more_wr && fd_more_wr(a, d, n) == 0)
        return 0;
    if (a == (uint64_t)(uintptr_t)fd_mem + FG_JIT_OFF + offsetof(struct fg_jit, drain_gap) && n == 4u) {    /* the only word of the runtime's notes */
        uint32_t v;
        memcpy(&v, d, 4u);
        assert(v == FG_JIT_DRAIN_GAP);
        fd_gaps++;
        if (!fd_gap_how) memcpy((void *)(uintptr_t)a, d, 4u);
        return fd_gap_how == 1u ? -1 : 0;
    }
    if (fd_in(a, n, fd_kit, sizeof(*fd_kit))) {
        if (fd_watch)
            fd_check_marks(vt_bridge_config()->fg_copy);
        memcpy((void *)(uintptr_t)a, d, n);
        return 0;
    }
    assert(!fd_wr_kit_only);                         /* the steps write nothing but the kit */
    if (a >= FD_DATA && a + n <= FD_DATA + sizeof(fd_page)) {
        if (fd_watch)
            im_check_open(a, d, n);
        if (a == FD_DATA + XOM_FG_CTRL_PAGE_OFF && n == sizeof(struct fg_rt_ctrl))
            fd_check_marks(FG_COPY_STAGE(((const struct fg_rt_ctrl *)(const void *)d)->pp_flags));
        fq_check_leaves(a, d, n);
        memcpy(fd_page + (a - FD_DATA), d, n);
        return 0;
    }
    if (a == FD_BASE + vt_profile_get()->g_requested_framelock_rva && n == 1u) {
        fd_locks += *d == 0xffu;                     /* the game asks for its output rate again, and the hook answers by this: */
        fd_lock_paused = ((const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->fg_paused;
        return 0;
    }
    return -1;
}

static void fd_start(uint32_t extra) {
    memset(fd_mem, 0, 0x10000u);
    memset(fd_kit, 0, sizeof(*fd_kit));
    memcpy(fd_mem + FG_VEL_TD_OFF, fd_td0, sizeof(fd_td0));
    fd_kit->fn_nop = (uint64_t)(uintptr_t)fd_nop;
    fd_kit->passes = ~0u;
    fd_kit->key[0] = ~0u;
    fd_kit->extra = extra;
    fd_cb = (struct fg_agc_cb){ fd_seg, fd_seg + 8192, fd_seg, fd_seg + 8192, 1u, 2u, 0u, 0u };
    fd_tls[1] = (uint64_t)(uintptr_t)&fd_cb - FG_COPY_RCTX_CB;
    for (fd_turn = 0u; fd_turn < 3u; fd_turn++) {
        fd_pool_cb[fd_turn] = fd_cb;
        fd_pool[fd_turn][1] = (uint64_t)(uintptr_t)&fd_pool_cb[fd_turn] - FG_COPY_RCTX_CB;
    }
    fd_pool_n = 4u;
    fd_gpu = fd_find = 1;
    fd_content = FD_GOOD;
}
/* One frame: what copy_begin does, the upscaler, the real fg_copy_record, the GPU, and the pass. */
static int  fd_real;                                    /* the upscaler records the console's own words (test_fg_passes.h) */
static void fp_record(struct fg_agc_cb *cb, uint32_t passes);
static void fd_frame(uint32_t passes) {
    static const uint32_t one[22] = { 0xc0064900u, 0x528u, 0x20010000u, 0x55c00200u, 0x10u, 1u, 0u, 0u, 0xc0036300u, 1u, 2u,
                                      0x80000000u, 10u, 0xc0027600u, 0x242u, 7u, 8u, 0xc0031500u, 320u, 180u, 1u, 0x41u };
    struct fg_copy *cp = FD_CP;
    fd_ctx.exec_count++;
    fd_ctx.fg_flip_cnt++;
    fd_ctx.flip_st_raw[0] += 2u;                    /* one real, one generated image, each for one vblank */
    fd_ctx.flip_st_raw[1] += 2u * FG_JIT_VBLANK_US;
    ((struct fg_pace_ctl *)(void *)(fd_mem + FG_SCHED_OFF))->sf_calls++;
    fd_shift += 3u;
    cp->cur = 0u;
    uint32_t who = fd_turn++ % fd_pool_n;
    struct fg_agc_cb *cb;
    cp->self = (uint64_t)(uintptr_t)(who ? &fd_pool[who - 1u][6] : &fd_tls[6]);
    static uint64_t *idle_tls, idle_ctx;
    static struct fg_agc_cb *idle_cb, idle_was;
    if (idle_tls) {
        *idle_tls = idle_ctx;
        *idle_cb = idle_was;
        idle_tls = NULL;
    }
    if (!fd_kit->open)
        return;
    memcpy(&fd_ctx_va, (const uint8_t *)(uintptr_t)(cp->self - FG_COPY_TLS_RCTX), 8);
    cp->cb = fd_ctx_va + FG_COPY_RCTX_CB;
    cb = (struct fg_agc_cb *)(uintptr_t)cp->cb;
    if (fd_busy && (cp->cb >> 32) && (cb == &fd_cb || (cb >= fd_pool_cb && cb < fd_pool_cb + 3)) && (fd_turn * 2654435761u >> 16) % fd_busy) {
        idle_tls = (uint64_t *)(uintptr_t)(cp->self - FG_COPY_TLS_RCTX);
        idle_ctx = *idle_tls;
        idle_cb = cb;
        idle_was = *cb;
    }
    if (fd_kit->open < 2u || !(cp->cb >> 32) || cp->end[FG_COPY_STOP]) {
        if (idle_tls) {
            memset(cb, 0, sizeof(*cb));
            *idle_tls = 0ull;
        }
        return;
    }
    cb->up = fd_seg;
    cp->up0 = cb->up;
    if (fd_real)
        fp_record(cb, passes);
    for (; passes && !fd_real; passes--, cb->up += 22)
        memcpy(cb->up, one, sizeof(one));
    fg_copy_record(fd_kit, cp, cb);
    if (idle_tls) {
        memset(cb, 0, sizeof(*cb));
        *idle_tls = 0ull;
    }
    if (!cp->cur)
        return;
    if (fd_gpu)
        cp->label[cp->cur & 1u] = cp->cur;
    cp->stat[cp->label[cp->cur & 1u] == cp->cur && fd_find ? 0 : 2]++;
}
static struct fg_copy_host fd_h;
static struct fg_copy      fd_out;
static uint32_t fd_tick(uint32_t stage, uint32_t frames, uint32_t passes) {
    for (; frames; frames--)
        fd_frame(passes);
    return fg_copy_tick(&fd_h, fd_rd, fd_wr, 1u, stage, FD_BUF, (uint64_t)(uintptr_t)fd_kit, &fd_out);
}
static int fd_look(void) { return fg_copy_look(fd_rd, 1u, fd_kit, FD_CPVA, &fd_h.seen); }
static uint32_t fd_until(uint32_t stage, uint32_t want, uint32_t most) {
    uint32_t i;
    for (i = 1u; i <= most; i++)
        if (fd_tick(stage, 15u, 2u) == want)
            return i;
    return 0u;
}
static void fd_nap(uint32_t us) { (void)us; fd_frame(2u); fd_rctx[sizeof(fd_rctx) - 0x4ecu] = 1u; }
static uint32_t fd_naps;
static void fd_still(uint32_t us) { fd_naps += us; }     /* the game does nothing meanwhile */

static void test_fg_steps(void) {
    char line[512];
    uint32_t i, g;
    fd_kit = &fd_own_kit;
    /* from nothing to step 4, with a wrong address first */
    fd_start(FG_COPY_BYTES);
    memset(&fd_h, 0, sizeof(fd_h));
    assert(fd_tick(0u, 0u, 0u) == FG_COPY_S_OFF && fd_h.live == 0u && !fd_h.did);
    assert(fd_tick(1u, 0u, 0u) == FG_COPY_S_SEARCH && fd_h.did == 1u);
    FD_CP->self = 0x123456789000ull;                    /* a thread pointer that leads nowhere */
    assert(fd_tick(1u, 0u, 0u) == FG_COPY_S_SEARCH && !fd_kit->open && fd_h.cb_tries == 1u);
    FD_CP->self = 0ull;                                 /* nobody has recorded yet */
    assert(fd_tick(1u, 0u, 0u) == FG_COPY_S_SEARCH && !fd_kit->open && fd_h.cb_tries == 1u);
    {
        struct fg_copy_host x;                          /* a read that says "fine" and copied nothing is no answer */
        memset(&x, 0, sizeof(x));
        FD_CP->self = (uint64_t)(uintptr_t)&fd_tls[6];
        fd_rd_nothing = FD_CP->self - FG_COPY_TLS_RCTX;
        for (i = 0u; i < 39u; i++)
            assert(fg_copy_tick(&x, fd_rd, fd_wr, 1u, 1u, FD_BUF, (uint64_t)(uintptr_t)fd_kit, &fd_out) == FG_COPY_S_SEARCH);
        assert(fg_copy_tick(&x, fd_rd, fd_wr, 1u, 1u, FD_BUF, (uint64_t)(uintptr_t)fd_kit, &fd_out) == FG_COPY_S_NO_CB && !fd_kit->open);
        fd_rd_nothing = 0ull;
        memset(fd_far, 0, sizeof(fd_far));              /* and what the log says then: the context at another distance */
        fd_far[128 - 0x40 / 8] = (uint64_t)(uintptr_t)&fd_cb - FG_COPY_RCTX_CB;
        fd_far[128 - 0x28 / 8] = 0x1234567890ull;
        assert(fg_copy_hunt(fd_rd, 1u, (uint64_t)(uintptr_t)&fd_far[128], line, sizeof(line)) > 0);
        assert(strstr(line, "-0x28=0x1234567890 ") && strstr(line, "-0x40=0x") && strstr(line, "COMMAND BUFFER") && strlen(line) < 480u);
        for (i = 0u; i < 128u; i++) fd_far[i] = 0x7ffffffff000ull;
        assert(fg_copy_hunt(fd_rd, 1u, (uint64_t)(uintptr_t)&fd_far[128], line, sizeof(line)) > 0 && strlen(line) < 480u);
        assert(fg_copy_hunt(fd_rd, 1u, 0x123456789000ull, line, sizeof(line)) > 0 && strstr(line, "nothing readable"));
        assert(fg_copy_hunt(fd_rd, 1u, 0ull, line, sizeof(line)) > 0 && strstr(line, "no address"));
    }
    fd_busy = 0u;
    fd_tls[1] = 0ull;                                   /* one of the threads without a context */
    for (i = 0u; i < FG_COPY_GOOD; i++)
        assert(!fd_kit->open && fd_tick(1u, 1u, 2u) == FG_COPY_S_SEARCH && !FD_CP->cb);
    assert(fd_kit->open == 1u && fd_h.threads == 4u + 1u);  /* and the address of nowhere */
    fd_turn = 0u;
    assert(fd_tick(1u, 1u, 2u) == FG_COPY_S_SEARCH && FD_CP->cb == FG_COPY_RCTX_CB && fd_kit->open == 1u && !fd_h.cb_good);
    fd_tls[1] = (uint64_t)(uintptr_t)fd_td0 - FG_COPY_RCTX_CB;  /* readable, but not a command buffer */
    fd_turn = 0u;
    assert(fd_tick(1u, 1u, 2u) == FG_COPY_S_SEARCH && FD_CP->cb == (uint64_t)(uintptr_t)fd_td0 && fd_kit->open == 1u);
    fd_tls[1] = (uint64_t)(uintptr_t)&fd_cb - FG_COPY_RCTX_CB;
    for (i = 2u; i < FG_COPY_GOOD; i++)                 /* the one before could be read: that counts */
        assert(fd_tick(4u, 1u, 2u) == FG_COPY_S_SEARCH && fd_kit->open == 1u && !FD_CP->up0);
    assert(fd_tick(4u, 1u, 2u) == FG_COPY_S_PROVING && fd_kit->open == 2u && fd_h.live == 3u && !FD_CP->up0);
    fd_busy = 5u;
    for (i = 0u; i < 3u; i++)
        assert(fd_tick(4u, 15u, 2u) == FG_COPY_S_PROVING && fd_kit->passes == ~0u);
    assert(fd_until(1u, FG_COPY_S_LOOKING, 2u) && fd_kit->passes == ~0u && !FD_CP->nop && fd_h.fits == 1u);
    assert(fg_copy_shape(fd_rd, 1u, &fd_out) == 2u && fd_h.did == 1u);
    assert(fg_copy_dump(fd_rd, 1u, &fd_out, line, sizeof(line)) > 0 && strstr(line, "2 passes, whole packets:"));
    assert(fd_tick(2u, 15u, 2u) == FG_COPY_S_MARKING && fd_kit->passes == 2u && fd_h.did == 2u);
    assert(fd_tick(2u, 15u, 2u) == FG_COPY_S_MARKING && FD_CP->end[FG_COPY_MARKED] == 15u);
    /* step 3: built, looked at, and only then said to arrive */
    assert(fd_tick(3u, 15u, 2u) == FG_COPY_S_BUILDING && fd_h.did == 2u);
    assert(fd_until(3u, FG_COPY_S_CHECKING, 4u) && fd_h.did == 3u && fd_h.gen == 1u);
    assert(fd_until(3u, FG_COPY_S_COPYING, 3u) && fd_h.live == 3u);
    /* step 4: not before five good judgements and three good looks */
    for (i = 0u; i < 20u; i++)
        assert(fd_tick(4u, 15u, 2u) == FG_COPY_S_CHECKING && fd_h.live == 3u);
    for (i = 0u; i < 3u; i++) {
        assert(fd_look() == 1);
        assert(fd_tick(4u, 0u, 2u) == (i < 2u ? (uint32_t)FG_COPY_S_CHECKING : fd_h.state));
        fd_frame(2u);
    }
    assert(fd_until(4u, FG_COPY_S_USING, 3u) && fd_h.live == 4u && fd_h.did == 4u);
    assert(fd_h.seen.good == 3u && fd_h.seen.moved && fd_h.seen.alike >= 20u && fd_h.seen.alike_of == 24u);
    assert(fg_copy_text(&fd_h, &fd_out, line, sizeof(line)) < 500 && strstr(line, "stage 4, in use") && strstr(line, "content: 3 good"));
    /* 3 and back to 4, to compare: at once, nothing is built again */
    assert(fd_tick(3u, 15u, 2u) == FG_COPY_S_COPYING && fd_h.live == 3u);
    assert(fd_tick(4u, 15u, 2u) == FG_COPY_S_USING && fd_h.gen == 1u);
    /* a menu: nothing is said about the copies, and step 4 stays open */
    for (i = 0u; i < 3u; i++)
        fd_tick(4u, 0u, 0u);
    assert(fd_h.state == FG_COPY_S_IDLE && fd_h.live == 4u);
    assert(fd_until(4u, FG_COPY_S_USING, 1u));
    /* Focus: a third pass. No copies, no alarm */
    for (i = 0u; i < 5u; i++)
        fd_tick(4u, 15u, 3u);
    assert(fd_h.state == FG_COPY_S_OTHER && fd_h.live == 4u && !fd_h.ill);
    assert(fd_until(4u, FG_COPY_S_USING, 4u));
    /* the GPU stops making them: back to the game's buffers within seconds, and a longer wait before the next time */
    fd_gpu = 0;
    assert(fd_until(4u, FG_COPY_S_SILENT, 6u) && fd_h.live == 3u && fd_h.need == 10u);
    assert(fg_guard_trouble(fd_h.state));
    fd_gpu = 1;
    i = fd_until(4u, FG_COPY_S_USING, 60u);
    assert(i >= 16u && fd_h.live == 4u);
    /* made, but the passes do not find theirs */
    fd_find = 0;
    assert(fd_until(4u, FG_COPY_S_UNFOUND, 6u) && fd_h.live == 3u);
    fd_find = 1;
    assert(fd_until(4u, FG_COPY_S_USING, 80u));
    /* empty, constant, no numbers: the looks notice */
    for (g = FD_ZERO; g <= FD_NAN; g++) {
        fd_content = (int)g;
        for (i = 0u; i < 4u; i++)
            assert(fd_look() == 0);
        assert(fd_until(4u, FG_COPY_S_BLANK, 2u) && fd_h.live == 3u);
        fd_content = FD_GOOD;
        assert(fd_look() == 1);
        assert(fd_until(4u, FG_COPY_S_USING, 200u));
    }
    /* another picture than the game's depth: only told; one that cannot be read is no answer */
    fd_h.seen.alike = 0u;
    fd_content = FD_FOREIGN;
    fd_h.seen.alike_at = 0u;
    for (i = 0u; i < 3u; i++)
        assert(fd_look() == 1 && fd_h.seen.alike < 8u);
    assert(fd_h.seen.alike_of == 24u && fd_h.seen.alike_at == 0u);
    fd_content = FD_UNREADABLE;
    assert(fd_look() == -1 && fd_h.seen.mute == 1u);
    fd_content = FD_GOOD;
    /* never any copy: not a word of "in use", and step 4 does not open */
    fd_start(FG_COPY_BYTES);
    memset(&fd_h, 0, sizeof(fd_h));
    fd_gpu = 0;
    for (i = 0u; i < 140u; i++) {
        fd_tick(4u, 15u, 2u);
        assert(fd_h.live == 3u && fd_h.state != FG_COPY_S_USING && fd_h.state != FG_COPY_S_COPYING);
    }
    assert(fd_h.state == FG_COPY_S_SILENT);
    /* the game's threads empty their objects between two recordings, and are mostly seen like that */
    fd_start(FG_COPY_BYTES);
    memset(&fd_h, 0, sizeof(fd_h));
    fd_busy = 11u;
    assert(fd_until(1u, FG_COPY_S_LOOKING, 80u) && fd_h.cb_tries == 0u && fd_h.threads == 4u && fd_kit->open == 2u);
    fd_start(FG_COPY_BYTES);                            /* never seen with a block: nothing is read through it */
    memset(&fd_h, 0, sizeof(fd_h));
    fd_busy = ~0u;
    fd_turn = 1u;
    for (i = 0u; i < FG_COPY_WAIT - 1u + FG_COPY_GOOD; i++)
        assert(fd_tick(1u, 1u, 2u) == FG_COPY_S_SEARCH && fd_kit->open < 2u);
    for (i = 0u; i < 12u && fd_h.state != FG_COPY_S_NO_CB; i++)
        fd_tick(1u, 1u, 2u);
    assert(fd_h.state == FG_COPY_S_NO_CB && fd_h.cb_tries == 0u && !FD_CP->up0);
    fd_busy = 5u;
    /* always another number of passes */
    fd_start(FG_COPY_BYTES);
    memset(&fd_h, 0, sizeof(fd_h));
    for (i = 0u; i < 40u; i++)
        fd_tick(3u, 15u, 3u);
    assert(fd_h.state == FG_COPY_S_OTHER && FD_CP->seq == 0u);
    assert(fg_copy_shape(fd_rd, 1u, &fd_out) == 3u);

    /* on and off any number of times: one generation */
    fd_start(FG_COPY_BYTES);
    memset(&fd_h, 0, sizeof(fd_h));
    for (g = 0u; g < 60u; g++) {
        assert(fd_until(3u, FG_COPY_S_COPYING, 80u) && fd_h.gen == 1u);
        fd_tick(g % 3u, 15u, 2u);                        /* off, looking, marking */
        assert(fd_kit->key[0] == ~0u);
        if (g % 20u == 19u)
            memset(&fd_h, 0, sizeof(fd_h));             /* and with a daemon that was started again */
    }
    /* there and back between two resolutions: two. All four, a fifth has none, and the first still works */
    for (g = 0u; g < 60u; g++) {
        uint32_t *td = (uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF), which = g < 40u ? g & 1u : g < 58u ? (g - 40u) % 5u : 0u;
        td[0] = fd_td0[0] + which * 0x100u;
        if (which < FG_COPY_GENS) {
            assert(fd_until(3u, FG_COPY_S_COPYING, 80u) && fd_h.gen == which + 1u);
        } else {
            assert(fd_until(3u, FG_COPY_S_NO_SLOTS, 6u) && fd_h.live == 3u);
        }
    }
    for (g = 1u; g <= FG_COPY_GENS; g++) {              /* nothing behind a pair of slots */
        const uint32_t *slot = (const uint32_t *)(const void *)(fd_mem + FG_COPY_SLOT_OFF + (g - 1u) * FG_COPY_GEN_SLOTS * 256u);
        assert(slot[0] && slot[64]);
        for (i = 128u; i < FG_COPY_GEN_SLOTS * 64u; i++)
            assert(!slot[i]);
    }
    /* what cannot be copied */
    ((uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF))[2] ^= 1u;
    assert(fd_until(3u, FG_COPY_S_NO_FIT, 6u) && fd_h.fits == 2u);
    fd_start(0u);
    memset(&fd_h, 0, sizeof(fd_h));
    assert(fd_until(4u, FG_COPY_S_NO_MEM, 80u) && fd_h.did == 2u && fd_h.live == 3u && FD_CP->seq == 0u);
    /* a stop is for the session, whatever the config says */
    FD_CP->end[FG_COPY_STOP] = 1u;
    for (i = 0u; i < 5u; i++)
        assert(fd_tick(i, 1u, 2u) == FG_COPY_S_BAD_NOP && !fd_kit->open && fd_h.live == 0u);
    fd_start(FG_COPY_BYTES);
    memset(&fd_h, 0, sizeof(fd_h));
    FD_CP->stat[1] = 241u;
    assert(fd_tick(4u, 1u, 2u) == FG_COPY_S_BAD_ORDER && fd_tick(0u, 1u, 2u) == FG_COPY_S_BAD_ORDER);
    fd_start(0u);
    memset(&fd_h, 0, sizeof(fd_h));
    fd_kit->fn_nop = 0ull;                              /* the compact runtime */
    assert(fd_tick(2u, 1u, 2u) == FG_COPY_S_NONE && fd_tick(0u, 1u, 2u) == FG_COPY_S_OFF);
    fd_rd_fail = 1;
    assert(fd_tick(4u, 0u, 2u) == FG_COPY_S_OFF);
    fd_rd_fail = 0;
    /* the byte in the render context: before and right behind a recording */
    {
        struct fg_copy_flag f;
        memset(&f, 0, sizeof(f));
        fd_start(FG_COPY_BYTES);
        memset(&fd_h, 0, sizeof(fd_h));
        fd_until(1u, FG_COPY_S_LOOKING, 80u);
        fd_rctx[sizeof(fd_rctx) - 0x4ecu] = 0u;
        fg_copy_flag_look(&f, fd_rd, fd_nap, 1u, FD_CPVA, (uint64_t)(uintptr_t)(fd_rctx + sizeof(fd_rctx)));
        assert(f.looks == 1u && f.any[0] == 1u && f.behind[1] == 1u && !f.behind[0] && !f.miss);
        fd_naps = 0u;                                   /* no recording: 6 ms and not more, and it does not count at first */
        for (i = 1u; i < FG_COPY_FLAG_MISS; i++)
            assert(!fg_copy_flag_look(&f, fd_rd, fd_still, 1u, FD_CPVA, (uint64_t)(uintptr_t)(fd_rctx + sizeof(fd_rctx))) && f.looks == 1u && f.miss == i && fd_naps <= i * 6000u);
        assert(fg_copy_flag_look(&f, fd_rd, fd_still, 1u, FD_CPVA, (uint64_t)(uintptr_t)(fd_rctx + sizeof(fd_rctx))) && f.looks == 2u && !f.miss);
        assert(fg_copy_flag_text(&f, 1u, line, sizeof(line)) < 400);
    }
    fd_busy = 2u;                                       /* the rest is about minutes, not about seconds */
    /* every state has a name, and the longest line fits into the log */
    for (i = 0u; i < FG_COPY_S_COUNT; i++) {
        assert(fg_copy_state_name[i] && !strchr(fg_copy_state_name[i], '"'));
        fd_h.state = i;
        fd_h.gen = 4u;
        fd_h.threads = 8u;
        fd_h.room = fd_h.block = fd_h.held = ~0u;
        fd_h.seen = (struct fg_copy_seen){ 9999u, 999u, 9u, 9u, 9u, 0x3bffu, 1u, 99u, 24u, 24u, 0u, 0u };
        for (g = 0u; g < FG_COPY_ENDS; g++) fd_out.end[g] = 9999999u;     /* four days at 30 fps */
        fd_out.stat[0] = fd_out.stat[1] = fd_out.stat[2] = fd_out.seq = 9999999u;
        fd_out.label[0] = 9999999u * FG_COPY_SLOTS;
        fd_out.cb = 0x7fffffffffffull;
        assert(fg_copy_text(&fd_h, &fd_out, line, sizeof(line)) <= 511);
    }
}

/* The daemon sleeps for a moment while it looks: 30 frames a second go on, each with a pass of 2 ms behind it. */
static void fd_sleep(uint32_t us) {
    static uint32_t t;
    uint32_t was = t;
    volatile uint32_t *fence = (volatile uint32_t *)(void *)(fd_mem + FG_FENCE_OFF);
    t += us + ((us * 7u + t) * 2654435761u >> 26);       /* no sleep is exact: 0 to 63 us more, or the looks lock step */
    if (t / 33366u != was / 33366u) {
        fd_frame(2u);
        fd_ctx.pending_seq++;
    } else if (t % 33366u > 2000u && was % 33366u <= 2000u) {
        *fence = fd_ctx.pending_seq;
    }
}

/* ---- the settings file ---- */
static char fd_path[128];
static void fd_put(const char *text, size_t n) {
    FILE *f = fopen(fd_path, "wb");
    assert(f && fwrite(text, 1, n, f) == n && fclose(f) == 0);
}
static size_t fd_get(char *text, size_t cap) {
    FILE *f = fopen(fd_path, "rb");
    size_t n;
    assert(f);
    n = fread(text, 1, cap, f);
    fclose(f);
    return n;
}



/* ---- through the bridge, with a real file ---- */
static char fd_log[1 << 20];
static size_t fd_log_n;
static void fd_logmsg(const char *lvl, const char *fmt, ...) {
    char m[4096];
    va_list ap;
    va_start(ap, fmt);
    assert(vsnprintf(m, sizeof(m), fmt, ap) <= 511);    /* the console's log cuts there */
    va_end(ap);
    if (fd_log_n + 5000u > sizeof(fd_log)) fd_log_n = 0u;
    fd_log_n += (size_t)snprintf(fd_log + fd_log_n, sizeof(fd_log) - fd_log_n, "%s %s\n", lvl, m);
}
/* Called when the copies are about to reach the game: what acts there has its line on the disk. */
static void fd_check_marks(uint32_t stage) {
    struct vt_config d;
    if (!stage)
        return;
    assert((stage == 3u || stage == 4u) && vt_config_load(&d, fd_path) == 0 && d.fg_copy == 4u && d.fg_run && !d.fg_fell);
    fd_ctrl_checks++;
}
/* What the TV showed. */
static char          fd_said[400];
static uint32_t      fd_said_n;
static unsigned long fd_said_ms, fd_save_ms;            /* the last one, and the last one that asks to save the game */
static uint32_t     *fd_notice_to, fd_notice_us;        /* what one costs, and where that is added up (test_fg_join.h) */
static void fd_notice(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    assert(vsnprintf(fd_said, sizeof(fd_said), fmt, ap) < (int)sizeof(fd_said) && strncmp(fd_said, "ViceLua Tuner", 9) == 0);
    va_end(ap);
    fd_said_n++;
    if (fd_notice_to) *fd_notice_to += fd_notice_us;
    fd_said_ms = vt_bridge_test_ms;
    if (getenv("TVV")) printf("  [%lu.%lu s] %.*s\n", vt_bridge_test_ms / 1000u, vt_bridge_test_ms % 1000u / 100u, (int)strcspn(fd_said, "\n"), fd_said);
    if (strstr(fd_said, "save your game now"))
        fd_save_ms = vt_bridge_test_ms;
}
static struct vt_state *fd_st;
static int (*fd_answer)(const char *text) = NULL;       /* the answers to his changes (test_say.h) */
static void (*fd_cost)(uint32_t c[3]) = NULL;           /* what the notices cost so far (test_fg_record.h) */
static uint32_t fd_pid = 7u;                            /* the game's number; another one for every game in test_fg_evening.h */
static vt_map_fn fd_map;                                /* the game's memory map; most tests have none */
static float fd_move = 3.0f;                            /* motion at the pixel that is looked at, in pixels */
static const struct fs_sys *fd_sys;                     /* test_fg_record.h */
static int (*fd_alive)(uint32_t pid) = NULL;
static int g_fg_live_is(uint32_t step);
static void fd_daemon(void) {                           /* the daemon starts */
    struct vt_bridge_io io;
    struct vt_config c;
    char url[64];
    memset(&io, 0, sizeof(io));
    io.say_fn = fd_answer;
    io.tv_cost = fd_cost;
    io.read_mem = fd_rd;
    io.write_mem = fd_wr;
    io.log_fn = fd_logmsg;
    io.map_fn = fd_map;
    io.notify_fn = fd_notice;
    io.sys = fd_sys;
    io.game_alive = fd_alive;
    g_web_start_rc = 1;
    fd_log_n = 0u;
    fd_log[0] = 0;
    vt_bridge_init(&io, &c, url, sizeof(url));
    vt_bridge_poll(0);
    fd_st = g_captured_vt_state;
}
static void fd_attach(uint32_t extra) {                 /* the game starts */
    memset(&fd_ctx, 0, sizeof(fd_ctx));
    memset(fd_page, 0, sizeof(fd_page));
    fd_kit = (struct fg_copy_kit *)(void *)(fd_mem + 0x9000u);
    fd_start(extra);
    memcpy(fd_page + XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + FG_COPY_KIT_OFF, fd_kit, sizeof(*fd_kit));
    fd_kit = (struct fg_copy_kit *)(void *)(fd_page + XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + FG_COPY_KIT_OFF);
    fd_ctx.reg_state = FG_BUFFER_REGISTERED | 7u;
    fd_ctx.exec_mode = 6u;
    fd_ctx.fg_buf_va = FD_BUF;
    vt_bridge_heap_cut(extra != 0u && vt_bridge_wants_copies(), fd_pid);                    /* as gtavi-unlockfps.c does, before anything else */
    vt_bridge_attach_ex(fd_pid, FD_BASE, 1);
}
static int tn_keep_old;
static int fd_ran60;                                    /* the runtime that went in */
static void fd_inject(void) {                           /* and frame generation goes in, as main() does it */
    vt_bridge_fg_touched();
    fd_ran60 = vt_bridge_wants_only60();
    g_xom_tint_in = vt_bridge_wants_tint() && fd_ran60 && !tn_keep_old;
    g_xom_build_name = fd_ran60 ? "60 Hz" : "full";
    vt_bridge_set_xom_fg(FD_DATA);
    vt_bridge_set_compat(0, 0, "PPSA00000");
}
static void fd_game(uint32_t extra, int inject) {
    fd_attach(extra);
    if (inject)
        fd_inject();
}
static int g_fg_live_is(uint32_t step) { char w[24]; char j[1536]; snprintf(w, sizeof(w), "\"live\":%u,", step); assert(vt_bridge_copy_json(j, sizeof(j)) > 0); return strstr(j, w) != NULL; }
static uint32_t fd_play(uint32_t seconds, uint32_t passes) {
    uint32_t i, f;
    for (i = 0u; i < seconds * 2u; i++) {
        vt_bridge_test_ms += 500u;
        memcpy(fd_mem + FG_DESC0_OFF + 0xd0u, &fd_move, 4u);
        for (f = 0u; f < 15u; f++)
            fd_frame(passes);
        fd_st->shm.frame_count += 15u;
        vt_bridge_poll(0);
    }
    return fd_st->fg_copy_state;
}
static void fd_menu(uint32_t seconds) {                 /* the game goes on, but draws no picture of the world */
    uint32_t i;
    for (i = 0u; i < seconds * 2u; i++) {
        vt_bridge_test_ms += 500u;
        fd_st->shm.frame_count += 30u;                  /* menus run at 60 */
        vt_bridge_poll(0);
    }
}
static void fd_frozen(uint32_t seconds) {               /* no more frames of any kind */
    uint32_t i;
    for (i = 0u; i < seconds * 2u; i++) {
        vt_bridge_test_ms += 500u;
        vt_bridge_poll(0);
    }
}
static void fd_post(const char *k, const char *v) {     /* POST /api/config */
    assert(vt_config_set_kv(&fd_st->cfg, k, v) == 0);
    fd_st->on_config_save(fd_st);
}
static void fd_reopen(uint32_t extra) {
    vt_bridge_detach();
    vt_bridge_reload_config();
    fd_game(extra, 1);
}
static int fd_json(const char *what) {
    char j[1536];
    int n = vt_bridge_copy_json(j, sizeof(j));
    assert(n > 0 && n < 1400 && !strchr(j, '\n') && !strchr(j, '\\'));
    return strstr(j, what) != NULL;
}


static void fd_proven(uint32_t step) { (void)step; assert(vt_config_save(&fd_st->cfg, fd_path) == 0); }     /* on the disk as it is */
static void fd_new(void) {                              /* a console without settings; nothing of the best image */
    if (fd_st && fd_st->game_attached)
        vt_bridge_detach();
    unlink(fd_path);
    fd_daemon();
    fd_post("fg_image", "0"); fd_post("fg_copy", "0"); fd_post("fg_queue", "0"); fd_post("fg_ui", "0"); fd_post("fg_tune", "0");
    fd_post("fg_mode", "3");
}
/* fg_follow= is a byte of the control words: only for the runtime for 60 Hz, live, and not in Low-Latency, where that byte
 * is still the distance of the focus. */
static uint32_t fd_even(void) { return ((struct fg_rt_ctrl *)(void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->pp_flags >> FG_PP_EVEN_SHIFT & 0xffu; }
static uint32_t fd_pace(void) { return ((struct fg_rt_ctrl *)(void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->pp_flags >> FG_PP_PACE_SHIFT & 0xffu; }
static void test_fg_follow(void) {
    uint32_t hz, v;
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    for (hz = 60u; hz <= 120u; hz += 60u) {
        fd_new();
        fd_post("refresh_hz", hz == 60u ? "60" : "120");
        fd_game(FG_COPY_BYTES, 1);
        assert(!vt_bridge_config()->fg_follow && fd_pace() == 50u);
        fd_post("fg_follow", "4");
        assert(vt_bridge_config()->fg_follow == 4u && fd_pace() == (fd_ran60 ? 146u : 50u));
        fd_post("fg_mode", "0");            /* at 60 Hz there is one mode: nothing changes */
        assert(fd_pace() == (vt_config_one_mode(vt_bridge_config()) && fd_ran60 ? 146u : 50u));
        fd_post("fg_mode", "3");
        assert(fd_pace() == (fd_ran60 ? 146u : 50u));
        fd_post("fg_follow", "99");
        assert(vt_bridge_config()->fg_follow == 8u && fd_pace() == (fd_ran60 ? 162u : 50u));
        fd_post("fg_follow", "0");
        assert(fd_pace() == 50u);
        vt_bridge_detach();
    }
    /* what the page can send for the focus never reaches a period; every value of fg_follow does, and stays in the byte */
    for (v = 0u; v <= 100u; v++) assert(FG_PP_PACE_MAX(&(uint32_t){v << FG_PP_PACE_SHIFT}) < FG_JIT_PERIOD_US);
    for (v = 1u; v <= 8u; v++) assert(((FG_JIT_PERIOD_US + v * 1000u + 128u) >> 8) <= 255u);
    vt_bridge_test_nap = NULL;
}

/* fg_follow= must not set the pace of the game itself (fg_follow.h). Three games, by what a real frame takes in us: one that
 * needs own_us whatever we do, on a road that changes, and with locks one that gets slower as long as it is held back. */
static uint32_t fd_drive(uint32_t seconds, uint32_t own_us, int locks, uint32_t *held) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    static uint32_t us, now, rnd = 1u;
    uint32_t i, k, t, extra = 0u, from = j->done_ix, from_us = j->done_us[from % FG_JIT_RING], on = 0u;
    for (i = 0u; i < seconds * 2u; i++) {
        vt_bridge_test_ms += 500u;
        now += 500000u;
        if ((int32_t)(now - us) > 1000000)
            us = now;
        while ((int32_t)(now - us) > 0) {
            uint32_t top = fd_pace() << 8, wave = i / 6u % 5u;              /* +-1 ms for 3 s each, and +-1 per frame */
            rnd = rnd * 1103515245u + 12345u;
            t = own_us + wave * 500u - 1000u + (rnd >> 16) % 2000u - 1000u;
            extra = locks && top > FG_JIT_PERIOD_US ? (extra + 60u < top + 500u - own_us ? extra + 60u : top + 500u - own_us) : 0u;
            if (extra && t < own_us + extra)
                t = own_us + extra;
            us += t;
            k = j->done_ix + 1u;
            j->done_us[k % FG_JIT_RING] = us;
            j->rel_us[(k + 2u) % FG_JIT_RING] = us;
            j->done_ix = k;
            j->ix = k + 2u;
            j->lock = j->on = j->proved = 1u;
        }
        on += fd_pace() != 50u;
        vt_bridge_poll(0);
    }
    *held = on * 50u / seconds;                                             /* % of the time */
    return (j->done_us[j->done_ix % FG_JIT_RING] - from_us) / (j->done_ix - from);
}
static void test_fg_follow_brake(void) {
    static const char *const val[] = { "2", "4", "8" };
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    struct fg_follow f;
    uint32_t v, held, us, i;
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    for (v = 0u; v < 3u; v++) {
        fd_new();
        fd_post("refresh_hz", "60");
        fd_game(FG_COPY_BYTES, 1);
        if (!fd_ran60) {                                /* a build without that runtime */
            vt_bridge_detach();
            break;
        }
        fd_post("fg_follow", val[v]);
        fd_drive(2u, 34000u, 0, &held);
        /* it would stay at 35.9, 37.9 and 41.9 ms: out most of the time, and the log says why */
        us = fd_drive(600u, 34000u, 1, &held);
        assert(us < 34600u && held < 20u && strstr(fd_log, "it was slowing the game down, out for 120 s"));
        /* a game that is that slow by itself keeps it nearly all the time, whatever the road does */
        fd_reopen(FG_COPY_BYTES);
        fd_log_n = 0u, fd_log[0] = 0;
        fd_drive(600u, 36800u, 0, &held);
        assert(held >= 85u && held < 100u && strstr(fd_log, "it stays") && !strstr(fd_log, "slowing"));
        /* and one that is fast enough is left alone: not one try */
        fd_reopen(FG_COPY_BYTES);
        fd_log_n = 0u, fd_log[0] = 0;
        fd_drive(600u, 33700u, 0, &held);
        assert(held == 100u && !strstr(fd_log, "fg_follow="));
        /* a calm stretch that begins just when it was tried is not taken for the cause, and is forgotten then */
        fd_reopen(FG_COPY_BYTES);
        fd_log_n = 0u, fd_log[0] = 0;
        for (i = 0u; i < 60u && fd_pace() != 50u; i++) fd_drive(1u, 37500u, 0, &held);
        assert(i > 5u && i < 20u);
        fd_drive(120u, 33700u, 0, &held);
        assert(held >= 95u && !strstr(fd_log, "slowing"));
        memset(&f, 0, sizeof(f));
        for (i = 0u, f.sum_us = 1200; i < 40u; i++) {
            j->done_ix += 15u;
            j->done_us[j->done_ix % FG_JIT_RING] = j->done_us[(j->done_ix - 15u) % FG_JIT_RING] + 15u * 33700u;
            assert(!fg_follow_tick(&f, j, 500u));
        }
        assert(!f.sum_us && !f.tries);
        /* a menu in the middle of a try: it is back at once; so is it when the value changes while it is out */
        for (i = 0u; i < 60u && fd_pace() != 50u; i++) fd_drive(1u, 37500u, 0, &held);
        j->lock = 0u;
        fd_menu(1u);
        assert(fd_pace() != 50u);
        for (i = 0u; i < 200u && !strstr(fd_log, "slowing"); i++) fd_drive(1u, 34000u, 1, &held);
        assert(fd_pace() == 50u);
        fd_post("fg_follow", "3");
        fd_menu(1u);
        assert(fd_pace() == (FG_JIT_PERIOD_US + 3000u + 128u) >> 8);
        /* without the delay of the pad there is nothing to try */
        fd_post("reflex", "0");
        fd_log_n = 0u, fd_log[0] = 0;
        fd_drive(60u, 37500u, 0, &held);
        assert(held == 100u && !strstr(fd_log, "fg_follow="));
        fd_post("reflex", "1");
        vt_bridge_detach();
    }
    memset(j, 0, sizeof(*j));
    vt_bridge_test_nap = NULL;
}

#include "test_one_mode.h"

/* fg_even= by hand: a byte of the control words that every other build reads as depth_fx, so only the runtime for 60 Hz gets it. */
static void test_fg_even(void) {
    uint32_t hz, v;
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    for (hz = 60u; hz <= 120u; hz += 60u) {
        fd_new();
        fd_post("refresh_hz", hz == 60u ? "60" : "120");
        fd_post("fg_depth_fx", "2");
        fd_game(FG_COPY_BYTES, 1);
        assert(!vt_bridge_config()->fg_even && fd_even() == (fd_ran60 ? 0u : 2u));
        fd_post("fg_even", "6");
        assert(vt_bridge_config()->fg_even == 6u && fd_even() == (fd_ran60 ? 93u : 2u));
        fd_post("fg_mode", "0");
        assert(fd_even() == (vt_config_one_mode(vt_bridge_config()) && fd_ran60 ? 93u : 2u));
        fd_post("fg_mode", "1");
        assert(fd_even() == (fd_ran60 ? 93u : 2u));
        fd_post("fg_even", "4");
        assert(fd_even() == (fd_ran60 ? 62u : 2u) && fd_pace() == 50u);     /* the byte next to it is another one's */
        fd_post("fg_follow", "4");
        assert(fd_even() == (fd_ran60 ? 62u : 2u) && fd_pace() == (fd_ran60 ? 146u : 50u));
        fd_post("fg_follow", "0");
        fd_post("fg_even", "0");
        assert(fd_even() == (fd_ran60 ? 0u : 2u));
        vt_bridge_detach();
    }
    for (v = 0u; v <= 6u; v++) assert(FG_PP_EVEN_US(&(uint32_t){((v * 1000u) >> 6) << FG_PP_EVEN_SHIFT}) <= (int32_t)(v * 1000u) &&
                                      FG_PP_EVEN_US(&(uint32_t){((v * 1000u) >> 6) << FG_PP_EVEN_SHIFT}) + 64 > (int32_t)(v * 1000u));
    vt_bridge_test_nap = NULL;
}

/* fg_tune= through the bridge: a game that is slow, less late with the longer wait and with fewer repeated images with the time in hand,
 * or one that both make slower. What the control words say at every moment, and what must be on the disk by then. */
struct tn_game { int32_t own, wait_cost, hand_cost; uint32_t lag, lag_wait, lag_hand, rep, rep_wait, rep_hand; };
static const struct tn_game tn_help = { 36600, -40, 10, 125000u, 3000u, 1500u, 90u, 4u, 35u }, tn_mild = { 35000, 5, 10, 125000u, 3000u, 1500u, 50u, 4u, 20u }, tn_slow = { 36400, 700, 600, 125000u, 3000u, 1500u, 90u, 4u, 35u };
static uint32_t tn_held[10], tn_off_lag, tn_acts;      /* half seconds with each wait, and with the time in hand; with anything */
static uint32_t tn_blind;                             /* the offset is not confirmed */
static void fd_proven(uint32_t step);


#define FD_RND(n) ((x = x * 1664525u + 1013904223u) >> 8) % (n)
/* ---- fg_climb=: whole evenings with the steps going up by themselves ---- */
static uint32_t fd_since;                               /* seconds of play since the last menu */
static uint32_t fd_ups;                                 /* steps that came by themselves */
#define fd_to(step, most)  fd_to_(step, most, __LINE__)
#define fd_to_notice(most) fd_to_notice_(most, __LINE__)


/* While the game closes the console says for a while that every read went well, and copies nothing. Whatever the daemon reads
 * into must have been cleared before: what is on the stack then is painted here with garbage before each turn. */
static __attribute__((noinline)) void fd_paint(uint8_t with) {
    volatile uint8_t junk[49152];
    uint32_t i;
    for (i = 0u; i < sizeof(junk); i++) junk[i] = with;
}




/* fg_sum: images seen twice, jumps of the lag, copies. */
static void test_fg_sum_line(void) {
    struct fg_sum s;
    struct fg_sum_in in;
    char line[452];
    uint32_t i;
    fg_sum_reset(&s);
    memset(&in, 0, sizeof(in));
    in.vblank_us = 16683u; in.busy_us = 2400u; in.pass_us = 2000u; in.copy_step = 4u; in.iv_n = 6u;
    in.shown = 1000u; in.shown_us = 0xfffff000u;        /* the clock wraps on the way */
    fg_sum_add(&s, 500u, &in);
    for (i = 0u; i < 240u; i++) {                       /* two minutes, one image seen twice every second */
        in.frames += 15u; in.execs += 15u; in.gen += 15u;
        in.shown += i & 1u ? 29u : 30u;
        in.shown_us += 30u * 16683u;
        in.lag_us = i % 20u == 10u ? 100000u : 80000u;
        in.copy_hit += 15u; in.copy_miss += i % 60u == 0u;
        fg_sum_add(&s, 500u, &in);
    }
    assert(s.repeats == 120 && s.lag_jumps == 24u);
    assert(fg_sum_text(&s, "MOTION 2x", line, sizeof(line)));
    assert(strstr(line, "per min: repeats 60, fills 0") && strstr(line, "lag jumps 12") && strstr(line, "copies used 3600, missed 4"));
    for (i = 0u; i < 20u; i++) {                        /* a menu: no generated images, 30 flips a second. Not counted */
        in.frames += 15u; in.shown += 15u; in.shown_us += 30u * 16683u;
        fg_sum_add(&s, 500u, &in);
    }
    assert(s.repeats == 120);
    for (i = 0u; i < 40u; i++) {                        /* reads that say fine and bring nothing, or whatever lay there before */
        struct fg_sum_in no = in;
        if (i & 1u) no.frames = 1915000000u + i;
        else        memset(&no, 0, sizeof(no));
        fg_sum_add(&s, 500u, &no);
        in.frames += 30u; in.execs += 30u; in.gen += 30u; in.shown += 60u; in.shown_us += 60u * 16683u;
        fg_sum_add(&s, 500u, &in);
    }
    assert(s.repeats == 120 && s.frames <= 3900u + 40u * 30u);
    /* the longest line there can be, with what is added when the game closes */
    s.ms = 300000u; s.frames = 18000u; s.gen = 18000u; s.execs = 18000u; s.worst_x10 = 599u; s.fills = s.late = s.skips = s.lag_jumps = 49999u;
    s.vblanks = 18000u; s.repeats = 17999; s.lag_n = 600u; s.lag_sum_us = 600ull * 399999u; s.lag_max_us = 399999u;
    s.prev.busy_us = 199999u; s.prev.pass_us = 199999u; s.rest_polls = s.nomv_polls = s.polls = 600u; s.gpu = s.gpu_of = s.slow = s.slow_of = 1800u; s.iv_long = s.iv_n = 3600u;
    s.gate_sum_us = s.margin_sum_us = 600ull * 199999u; s.prev.copy_step = 3u; s.copy_hit = s.copy_miss = 99999u;
    assert(fg_sum_text(&s, "MOTION 2x+HUD reflex=2 gfx=3/1/1/1(not applied) lod=100 copy=3 sh=31 follow=8", line, sizeof(line)));
    assert(strstr(line, "missed 99999") && strlen(line) + sizeof(" | game closed, not measured for the last 9999 s") <= 511u);
}

/* fg_measure= through the bridge: off by default, live, and it only reads. */
static void fd_looks(uint32_t n) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    static uint32_t k;
    for (; n; n--) {
        vt_bridge_test_ms += 12u;
        if (++k % 3u == 0u) {                           /* a frame every 36 ms */
            uint32_t i = j->ix + 1u;
            fd_clock_n += fd_clock_n != 0u;
            j->sleep_us = 2000u;
            j->rel_us[i % FG_JIT_RING] = 5000000u + i * 36000u;
            j->done_us[(i - 2u) % FG_JIT_RING] = 5000000u + i * 36000u;
            j->lock = j->on = j->proved = 1u;
            j->ix = i;
            j->done_ix = i - 2u;
            j->lag_us = 90000u;
            fd_ctx.flip_st_raw[0] += 2u;
            fd_ctx.flip_st_raw[1] += 2u * FG_JIT_VBLANK_US;
        }
        vt_bridge_poll(0);
    }
}
/* A download the way send_trace() in vt_web.c does it: ten seconds, a look after every piece. */
static uint32_t fd_down_ms, fd_down_n;
static void fd_download(void) {
    uint32_t i;
    vt_bridge_trace_file();
    for (i = 0u; i < fd_down_n; i++) {
        unsigned long was = vt_bridge_trace_look();
        vt_bridge_test_ms += fd_down_ms;
        assert(vt_bridge_trace_look() - was >= fd_down_ms);
    }
}
static void test_fg_trace_bridge(void) {
    static uint8_t page[sizeof(fd_page)], mem[0x10000];
    struct vt_config d;
    struct tr_back r;
    uint32_t ok, tr;
    vt_bridge_test_trace = tr_path;
    unlink(tr_path);
    fd_new();
    assert(!vt_bridge_config()->fg_measure);
    fd_post("hz_seen", "60");
    fd_game(FG_COPY_BYTES, 1);
    fd_looks(300u);
    assert(!fd_trace_size() && fd_trace_has("\"on\":0,\"state\":0") && !strstr(fd_log, "fg_measure"));
    fd_post("fg_measure", "1");
    assert(!vt_bridge_config()->fg_copy && vt_config_load(&d, fd_path) == 0 && d.fg_measure == 1u);
    fd_looks(1u);
    memcpy(page, fd_page, sizeof(page));
    memcpy(mem, fd_mem, sizeof(mem));
    fd_looks(1000u);
    memset(mem + FG_JIT_OFF, 0, sizeof(struct fg_jit)); { static uint8_t m2[0x10000]; memcpy(m2, fd_mem, sizeof(m2)); memset(m2 + FG_JIT_OFF, 0, sizeof(struct fg_jit)); assert(memcmp(m2, mem, sizeof(m2)) == 0); }
    assert(memcmp(page, fd_page, sizeof(page)) == 0);   /* not one byte in the game is written for it */
    assert(fd_trace_has("\"on\":1,\"state\":2,\"what\":\"running\"") && fd_trace_has("\"lost\":0") && strstr(fd_log, "fg_measure: on"));
    ok = fd_trace_size();
    assert(ok > 2000u);
    vt_bridge_trace_file();                             /* a download: nothing is waiting any more */
    r = tr_read(0);
    assert(fd_trace_size() > ok && r.frames > 320u && r.no_wait == 0u && r.sets == 1u);
    fd_post("reflex", "0");
    fd_looks(60u);
    ok = fd_reads;                                      /* 10 s as the daemon really runs: four looks in every turn of 50 ms */
    for (tr = 0u; tr < 200u; tr++) { vt_bridge_test_ms += 50u; vt_bridge_poll(50); }
    ok = fd_reads - ok;
    assert(ok < 10u * 20u * (4u * 3u + 12u) && ok > 10u * 20u * 4u * 2u);
    /* a slow download is not rest mode: the page stays open. A gap of 6 s is, also in the middle of one */
    for (tr = 0u; tr < 3u; tr++) {
        static const uint32_t each[3][2] = { { 50u, 220u }, { 1000u, 11u }, { 6000u, 1u } };
        uint32_t stops = g_web_stops;
        fd_down_ms = each[tr][0]; fd_down_n = each[tr][1];
        g_web_client = fd_download;
        vt_bridge_poll(0);
        assert(!g_web_client);
        vt_bridge_test_ms += 50u;
        vt_bridge_poll(0);
        assert(g_web_stops == stops + (tr == 2u));
        vt_bridge_test_ms += 2600u;
        vt_bridge_poll(0);
        assert((strstr(fd_log, "rebound after sleep") != NULL) == (tr == 2u));
    }
    vt_bridge_trace_cut(1500000u, 2097152u, 10040u, 1);
    assert(strstr(fd_log, "cut after 10.0 s, 1464 of 2048 KiB sent: the connection is too slow"));
    vt_bridge_trace_cut(0u, 2097152u, 1040u, 0);
    assert(strstr(fd_log, "cut after 1.0 s, 0 of 2048 KiB sent: the browser closed it, or nothing got through"));
    assert(fd_trace_has("\"clock_from\":\"picture\"") && fd_trace_has("\"step_frames\":0,"));
    fd_clock_n = 900u;                                  /* the live FPS number finds the game's clock: from then on its steps are written too */
    fd_looks(400u);
    fd_clock_reads = 0u;
    r = tr_read(0);
    ok = r.steps;
    fd_looks(900u);                                     /* 300 frames */
    vt_bridge_trace_file();
    r = tr_read(0);
    assert(r.steps >= ok + 299u && r.steps < 460u && r.around == 6u && fd_clock_reads < 2u * 300u + 40u && !strstr(fd_log, "fwTimer 0x0 "));
    fd_clock_n = 0u;                                    /* and it cannot be read any more: the rest goes on */
    fd_post("fg_measure", "0");                         /* live, and what was held is on the disk */
    fd_looks(1u);
    r = tr_read(0);
    assert(fd_trace_has("\"on\":0,\"state\":0") && r.sets == 2u && r.frames >= 353u && strstr(fd_log, "fg_measure: the game moves by not known yet") &&
           strstr(fd_log, "fg_measure: the game's own step: not known yet | "));
    tr = fd_trace_size();
    fd_clock_n = 900u;
    fd_clock_reads = 0u;
    fd_looks(600u);
    assert(fd_trace_size() == tr && fd_clock_reads < 100u);  /* off, 200 frames: only the live FPS number still looks at it */
    fd_clock_n = 0u;
    fd_post("fg_measure", "1");                         /* on again, and the game closes in the middle */
    fd_looks(333u);
    fd_post("reflex", "1");
    fd_post("fg_follow", "2");                          /* what is at work goes into the free half byte of the settings */
    fd_looks(9u);
    vt_bridge_detach();
    r = tr_read(0);
    for (ok = 0u, tr = 0u; ok + 16u < sizeof(tr_file) && !tr; ok++)
        tr = tr_file[ok] == (FG_TRACE_C | 2u) && tr_file[ok + 1u] == 1u && tr_file[ok + 2u] == 1u && tr_file[ok + 3u] == 1u;
    assert(tr);
    assert(fd_trace_has("\"on\":1,\"state\":1") && r.frames >= 353u + 109u && r.pieces == 2u);
    vt_bridge_poll(0);
    vt_bridge_reload_config();
    assert(vt_bridge_config()->fg_measure == 1u);
    fd_attach(0u);                                      /* before frame generation goes in there is nothing to look at */
    fd_looks(50u);
    assert(fd_trace_has("\"state\":1"));
    fd_inject();
    fd_looks(50u);
    assert(fd_trace_has("\"state\":2"));
    vt_bridge_set_compat(1, 0, "x");                    /* 120 Hz: the numbers mean something else */
    fd_looks(5u);
    assert(fd_trace_has("\"state\":1"));
    vt_bridge_set_compat(0, 0, "x");
    g_xom_build_name = "of another version";
    vt_bridge_set_xom_fg(FD_DATA);
    fd_looks(5u);
    assert(fd_trace_has("\"state\":1"));
    vt_bridge_detach();
    unlink(tr_path);
    vt_bridge_test_trace = NULL;
}

/* The look for the layer of the interface (fg_layer.h) through the bridge: only while measuring and with fg_copy= at work, and
 * it only reads. The words of this pretend game end behind its upscaler, so it has to give up, say so once and be silent. */
static uint32_t fd_us(void) { return (uint32_t)(vt_bridge_test_ms * 1000u); }
static void fd_layer(uint32_t n) {
    for (; n; n--) {
        vt_bridge_test_ms += 12u;
        if (n % 3u == 0u)
            fd_frame(2u);
        vt_bridge_poll(0);
    }
}
static int fd_layer_has(const char *what) {
    char j[1024];
    int n = vt_bridge_layer_json(j, sizeof(j));
    assert(n > 0 && n < (int)sizeof(j));
    return strstr(j, what) != NULL;
}
static void test_fg_layer_bridge(void) {
    static struct fg_copy_kit kit;
    uint32_t i, n;
    const char *p;
    vt_bridge_test_trace = tr_path;
    vt_bridge_test_nap = fd_sleep;
    vt_bridge_test_us = fd_us;
    fd_new();
    fd_post("hz_seen", "60");
    fd_game(FG_COPY_BYTES, 1);
    fd_post("fg_measure", "1");
    fd_layer(900u);
    assert(fd_layer_has("\"state\":0") && !strstr(fd_log, "fg_layer"));    /* no step: nothing to begin from */
    fd_post("fg_measure", "0");
    fd_post("fg_copy", "1");
    fd_layer(900u);
    assert(fd_layer_has("\"state\":0") && fd_st->fg_copy_state >= FG_COPY_S_LOOKING);
    kit = *fd_kit;
    fd_post("fg_measure", "1");
    fd_layer(30u);
    assert(fd_layer_has("\"state\":1") && fd_layer_has("\"when\":0"));
    for (i = 0u; i < 60u && !fd_layer_has("\"state\":5"); i++)
        fd_layer(100u);
    assert(fd_layer_has("\"state\":5") && fd_layer_has("\"at\":\"0x0\"") && memcmp(&kit, fd_kit, sizeof(kit)) == 0);
    fd_layer(3000u);
    for (n = 0u, p = fd_log; (p = strstr(p, "fg_layer:")) != NULL; p++)
        n++;
    assert(n == 2u && strstr(fd_log, "not all words and tables of the game could be read") && !strstr(fd_log, "cleared when"));
    n = fd_reads; fd_layer(300u); n = fd_reads - n;
    fd_post("fg_measure", "0"); i = fd_reads; fd_layer(300u); i = fd_reads - i;
    assert(n > i && n - i < 300u * 4u);                 /* finished: only fg_measure's own reads are left */
    vt_bridge_detach();
    assert(fd_layer_has("\"state\":5"));                /* stays readable until the next game */
    fd_game(FG_COPY_BYTES, 1);
    assert(fd_layer_has("\"state\":0"));
    vt_bridge_detach();
    vt_bridge_test_us = NULL;
    vt_bridge_test_nap = NULL;
    unlink(tr_path);
    vt_bridge_test_trace = NULL;
}

#include "test_fg_passes.h"
#include "test_fg_layer.h"
#ifdef VT_HAS_SHKIT
#include "test_fg_ui.h"
#endif
#include "test_fg_queue.h"
#include "test_fg_keep.h"

static char fd_trace_path[128];
#include "test_fg_image.h"
#include "test_fg_order.h"
#include "test_settings.h"
#include "test_fg_hurry.h"
#include "test_fg_soft.h"
#ifdef VT_HAS_SHKIT
#include "test_fg_ui_bridge.h"
#include "test_fg_evening.h"
#include "test_fg_final.h"
#include "test_fg_steady.h"
#include "test_fg_steady_rev.h"
#include "test_fg_tint_bridge.h"
#include "test_say.h"
#include "test_vicelua.h"
#ifdef VT_HAS_SHKIT
#include "test_fg_grab_bridge.h"
#include "test_fg_record.h"
#ifdef VT_HAS_SHKIT
#include "test_fg_join.h"
#endif
#endif
#endif
static void test_fg_daemon(void) {
    void *raw = NULL;
    const struct vt_build_profile *was = vt_profile_get();
    assert(posix_memalign(&raw, 0x10000u, 0x10000u) == 0);
    fd_mem = (uint8_t *)raw;
    const char *dir = getenv("TMPDIR");
    snprintf(fd_path, sizeof(fd_path), "%s/vt_guard_%d.txt", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid());
    xom_fg_test_build = FG_BEST_CODE ^ FG_ONLY60_ID;    /* the code that was proven */
    xom_fg_test_part[0] = FG_BEST_INTER; xom_fg_test_part[1] = FG_BEST_PRE; xom_fg_test_part[2] = FG_BEST_FILL;
    const char *only = getenv("FD_ONLY");                /* names of tests: only those */
#define FD_RUN(t, ...) do { const char *q = only ? strstr(only, #t) : NULL; if (!only || (q && (!q[sizeof(#t) - 1u] || q[sizeof(#t) - 1u] == ','))) t(__VA_ARGS__); } while (0)
    FD_RUN(test_fg_steps, );
    FD_RUN(test_fg_passes, );
    if (getenv("FP_ONLY")) return;                      /* to look at that part alone */
    fd_kit = &fd_own_kit;
    fd_wr_kit_only = 0;
    vt_bridge_test_config = fd_path;
    vt_profile_set(vt_profile_by_index(1));
    fd_daemon();
    FD_RUN(test_fg_lag, );
    FD_RUN(test_fg_follow, );
    FD_RUN(test_fg_follow_brake, );
    FD_RUN(test_fg_even, );
    FD_RUN(test_fg_pad_hold, );
    FD_RUN(test_fg_one_mode, );
    FD_RUN(test_fg_sum_line, );
    snprintf(fd_trace_path, sizeof(fd_trace_path), "%s/vt_trace_%d.bin", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid());
    tr_path = fd_trace_path;
    tr_f = (struct tr_true *)calloc(TR_MAX, sizeof(*tr_f));
    assert(tr_f);
    FD_RUN(test_fg_trace_file, );
    FD_RUN(test_fg_world, );
    FD_RUN(test_fg_clock_kinds, );
    FD_RUN(test_fg_trace_bridge, );
    FD_RUN(test_fg_waits, );
    FD_RUN(test_fg_q_table, );
    FD_RUN(test_fg_qlook, );
    FD_RUN(test_fg_sh_keep, );
    FD_RUN(test_fg_hints, );
    FD_RUN(test_fg_queue_try, );
    vt_bridge_test_trace = tr_path;
    FD_RUN(test_fg_hurry, );
    FD_RUN(test_fg_keep, );
    FD_RUN(test_fg_soft, );
    FD_RUN(test_fg_stay, );
    FD_RUN(test_fg_stay_bridge, );
    vt_bridge_test_trace = NULL;
    FD_RUN(test_fg_layer_bridge, );
    FD_RUN(test_fg_layer, );
    FD_RUN(test_fg_rec_file, );
    FD_RUN(test_fg_rec_sys, );
#ifdef VT_HAS_SHKIT
    FD_RUN(test_fg_ui, );
    vt_bridge_test_trace = tr_path;
    FD_RUN(test_fg_end_rules, );
    FD_RUN(test_fg_files, );
    FD_RUN(test_fg_final_evenings, );
    FD_RUN(test_fg_final_lane, );
    FD_RUN(test_fg_final_beside, );
    FD_RUN(test_fg_final_falls, );
    FD_RUN(test_fg_final_launch, );
    FD_RUN(test_fg_final_longest, );
    FD_RUN(test_fg_final_user, );
    FD_RUN(test_fg_final_others, );
    FD_RUN(test_fg_steady, );
    FD_RUN(test_fg_steady_rev, );
    FD_RUN(test_fg_steady_default, );
    FD_RUN(test_fg_tint_bridge, );
    FD_RUN(test_fg_grab_bridge, );
    FD_RUN(test_fg_rec_bridge, );
    FD_RUN(test_fg_rec_price, );
    FD_RUN(test_fg_rec_threads, );
    FD_RUN(test_fg_rec_plain, );
    FD_RUN(test_fg_rec_hours, getenv("REC_HOURS") ? 1u : 0u);
    FD_RUN(test_fg_join_words, );
    FD_RUN(test_fg_join_normal, );
    vt_bridge_test_trace = NULL;
#endif
    if (fd_st && fd_st->game_attached)
        vt_bridge_detach();
    FD_RUN(test_settings, );
#ifdef VT_HAS_SHKIT
    FD_RUN(test_say, );
    FD_RUN(test_vicelua, );
#endif
    free(tr_f);
    unlink(fd_path);
    vt_bridge_test_config = NULL;
    vt_profile_set(was);
    free(raw);
}
