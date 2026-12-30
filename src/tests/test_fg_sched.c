/* Host self-check for fg_sched.h & fg_runtime.h ABI invariants:
 *   cc -Wall -Wextra -Werror -Os -fsanitize=address,undefined -fno-omit-frame-pointer \
 *      -Isrc/fg src/tests/test_fg_sched.c -o /tmp/test_fg_sched && /tmp/test_fg_sched */
#define _DARWIN_C_SOURCE 1
#include <assert.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FG_ONLY60 1         /* fg_sched.h with everything in it */
#include "fg_runtime.h"
#include "fg_sched.h"
#include "fg_probe.h"
#include "fg_copy_host.h"

#include "test_fg_shkit.h"

/* What only the 60 Hz build has at the end of struct fg_jit, as the daemon reads it for fg_measure= (struct fg_trace_jit
 * in vt/fg_trace.h, which says the same numbers) */
_Static_assert(offsetof(struct fg_jit, back) + 4u == 432u && offsetof(struct fg_jit, back_b) == 432u && offsetof(struct fg_jit, direct) == 436u &&
               offsetof(struct fg_jit, owed) == 444u && offsetof(struct fg_jit, fill_cost) == 448u && offsetof(struct fg_jit, lift_us) == 452u &&
               sizeof(struct fg_jit) == 456u, "fg_trace_jit");

/* ABI & scratchpad layout static invariants */
_Static_assert(sizeof(struct fg_rt_ctrl) == 16u, "fg_rt_ctrl must be 16 B");
_Static_assert(sizeof(struct fg_rt_syms) == 6704u, "fg_rt_syms must be 6704 B");
_Static_assert(offsetof(struct fg_rt_syms, shader_code) == 0x00a0u, "shader_code must be at +0x00a0");
_Static_assert(sizeof(((struct fg_rt_syms *)0)->shader_code) == 6144u, "shader_code must be 6144 B");
_Static_assert(offsetof(struct fg_rt_syms, pm4_init) == 0x18a0u, "pm4_init must be at +0x18a0");
_Static_assert(offsetof(struct fg_rt_syms, res_desc) == 0x1968u, "res_desc must be at +0x1968");
_Static_assert(offsetof(struct fg_rt_syms, fn_pad_read_state) == 0x1a10u, "fn_pad_read_state must be at +0x1a10");
_Static_assert(sizeof(struct fg_rt_ctx) == 256u, "fg_rt_ctx must be 256 B");
_Static_assert(sizeof(struct fg_held_slot) == 32u, "fg_held_slot must be 32 B");
_Static_assert(FG_SCHED_OFF + sizeof(struct fg_pace_ctl) <= FG_DESC0_OFF,
               "fg_pace_ctl must not overlap FG_DESC0_OFF");
_Static_assert(FG_DEP_TD_OFF + 32u <= FG_FENCE_OFF && FG_FENCE_OFF + 8u <= FG_SCHED_OFF,
               "FG_FENCE_OFF/FG_LAST_SKIPS_OFF must sit cleanly between FG_DEP_TD_OFF and FG_SCHED_OFF");
_Static_assert(FG_DESC1_OFF + 256u <= FG_SLOT_TD_OFF && FG_SLOT_TD_OFF + 256u <= FG_SHADER_OFF,
               "FG_SLOT_TD_OFF (4x64 B) must sit cleanly between FG_DESC1_OFF and FG_SHADER_OFF");
_Static_assert(FG_SHADER_OFF + sizeof(((struct fg_rt_syms *)0)->shader_code) <= FG_CB0_OFF,
               "shader_code must fit before FG_CB0_OFF");
_Static_assert(FG_RT_SYMS_RVA - FG_RT_CTRL_RVA == sizeof(struct fg_rt_ctrl),
               "fg_rt_ctrl must immediately precede fg_rt_syms");
_Static_assert(offsetof(struct fg_pace_ctl, pad_ry) == offsetof(struct fg_pace_ctl, pad_rx) + 4u,
               "pad_rx/pad_ry must be adjacent");
_Static_assert(offsetof(struct fg_pace_ctl, game_ry) == offsetof(struct fg_pace_ctl, game_rx) + 4u,
               "game_rx/game_ry must be adjacent");
_Static_assert(offsetof(struct fg_pace_ctl, atw_calib_y) == offsetof(struct fg_pace_ctl, atw_calib_n) + 4u,
               "atw_calib_n/atw_calib_y must be adjacent");
_Static_assert(offsetof(struct fg_pace_ctl, atw_sens_y_q8) == offsetof(struct fg_pace_ctl, atw_sens_x_q8) + 4u,
               "atw_sens_x_q8/atw_sens_y_q8 must be adjacent");
_Static_assert(offsetof(struct fg_pace_ctl, skip_gap)  == offsetof(struct fg_pace_ctl, skip_fence) + 4u &&
               offsetof(struct fg_pace_ctl, skip_late) == offsetof(struct fg_pace_ctl, skip_fence) + 8u &&
               offsetof(struct fg_pace_ctl, skip_pend) == offsetof(struct fg_pace_ctl, skip_fence) + 12u &&
               offsetof(struct fg_pace_ctl, skip_rc)   == offsetof(struct fg_pace_ctl, skip_fence) + 16u,
               "skip_fence..skip_rc must be contiguous");

/* Verify pp_flags -> shader dt[51] (d[19]) bit layout has zero field overlap. */
static uint32_t pack_shader_pp_word(uint32_t bidi_mode, uint32_t pp_flags) {
    return (bidi_mode & 3u)
         | ((bidi_mode & 4u) << 16)
         | ((pp_flags & 0xffu) << 8)
         | (((pp_flags >> 8) & 0x3u) << 16)
         | (((pp_flags >> 16) & 0xffu) << 24);
}

/* ---- just-in-time pad read (struct fg_jit) ---- */
struct jit_run { double lag; uint32_t late, slept, max_wait; };

/* Small closed loop: one frame of overlap between game and render thread, serial GPU, 60 Hz screen.
 * Checks the controller only; timing base t0 lets the same run cross the 32-bit wrap. */
static struct jit_run jit_loop(uint32_t t0, int enabled, int32_t cpu, int32_t gpu, int frames) {
    struct fg_jit j;
    struct jit_run r = { 0.0, 0u, 0u, 0u };
    int64_t rel = 0, sub_prev = 0, done[4] = { 0, 0, 0, 0 }, vb_real = 0, lag = 0;
    int n, counted = 0;
    memset(&j, 0, sizeof(j));
    for (n = 1; n <= frames; n++) {
        int64_t now = sub_prev > rel + 1000 ? sub_prev : rel + 1000; /* game thread is free again */
        uint32_t pending = 0u, qi = (uint32_t)n & 3u;
        int32_t w = 0;
        fg_jit_lock(&j, (uint32_t)n - 1u, (uint32_t)n - 1u);
        if (enabled && j.lock && j.off_ok && !j.proved)
            fg_jit_prove(&j, (uint32_t)n - 1u);
        if (enabled && j.lock)
            w = fg_jit_wait_us(&j, t0 + (uint32_t)now, &pending, 0u);
        assert(!pending);                      /* every older frame is already measured here */
        assert(w <= (int32_t)FG_JIT_PERIOD_US + 60000);
        if (w > 0) {
            now += w;
            r.slept++;
            if ((uint32_t)w > r.max_wait) r.max_wait = (uint32_t)w;
        }
        rel = now;
        j.rel_us[(j.ix + 1u) % FG_JIT_RING] = t0 + (uint32_t)rel;
        j.ix++;
        j.slot_ix[qi] = fg_jit_frame_ix(&j, (uint32_t)n);
        {
            int64_t ready = rel + cpu, go = ready > done[(n - 1) & 3] ? ready : done[(n - 1) & 3];
            int64_t fin = go + gpu, due, vb;
            j.slot_gate_us[qi] = (uint32_t)(go - ready);
            j.slot_sub_us[qi] = t0 + (uint32_t)go;
            sub_prev = go;
            done[n & 3] = fin;
            due = vb_real ? vb_real + FG_JIT_VBLANK_US : ((fin / FG_JIT_VBLANK_US) + 1) * FG_JIT_VBLANK_US;
            for (vb = due; vb < fin; vb += FG_JIT_VBLANK_US) { }
            fg_jit_measure(&j, qi, (int32_t)(due - fin), t0 + (uint32_t)fin, 0u);
            if (n > frames / 2) {
                lag += vb + FG_JIT_VBLANK_US - rel;
                r.late += vb != due;
                counted++;
            }
            vb_real = vb + FG_JIT_VBLANK_US;
        }
    }
    r.lag = (double)lag / counted / 1000.0;
    return r;
}

static void test_jit(void) {
    struct fg_jit j;
    uint32_t i, p;
    /* lock: needs one pad read per 3D frame, drops within 3 reads in a menu */
    memset(&j, 0, sizeof(j));
    for (i = 0; i < 40u; i++) fg_jit_lock(&j, i, i);
    assert(j.lock == 1u);
    for (i = 0; i < 3u; i++) fg_jit_lock(&j, 40u + i, 39u);
    assert(j.lock == 0u && j.proved == 0u && fg_jit_wait_us(&j, 5u, &p, 0u) == 0);
    memset(&j, 0, sizeof(j));                  /* two pad reads per frame never lock */
    for (i = 0; i < 200u; i++) { fg_jit_lock(&j, i / 2u, i / 2u); assert(!j.lock); }
    /* frame <-> pad association: the smallest offset wins */
    memset(&j, 0, sizeof(j));
    j.ix = 12u; assert(fg_jit_frame_ix(&j, 10u) == 12u);
    j.ix = 14u; assert(fg_jit_frame_ix(&j, 11u) == 13u);
    j.ix = 14u; assert(fg_jit_frame_ix(&j, 13u) == 14u && j.off == 1u);
    /* display limited: much less lag, not one late frame, bounded waits */
    {
        struct jit_run a = jit_loop(1000u, 0, 20000, 26000, 3000), b = jit_loop(1000u, 1, 20000, 26000, 3000);
        assert(b.late == 0u && b.slept > 1000u && b.lag < a.lag - 15.0 && b.lag < 75.0);
        /* the 32-bit time base may wrap mid-run */
        struct jit_run c = jit_loop(0xffff0000u, 1, 20000, 26000, 3000);
        assert(c.late == b.late && c.lag == b.lag && c.max_wait == b.max_wait);
    }
    /* a GPU that keeps waiting for commands: step aside */
    memset(&j, 0, sizeof(j));
    for (i = 0; i < 8u; i++) fg_jit_watch(&j, FG_JIT_VBLANK_US);
    assert(j.rest > 0u);
    j.proved = 1u;
    assert(fg_jit_wait_us(&j, 0u, &p, 0u) == 0);
    for (; i < 8u + FG_JIT_REST + 1u; i++) fg_jit_watch(&j, 0u);
    assert(j.rest == 0u && j.retry == 0u);     /* it helped: allowed to step aside again */
    for (i = 0; i < 8u; i++) fg_jit_watch(&j, FG_JIT_VBLANK_US);
    assert(j.rest > 0u);
    for (i = 0; i <= FG_JIT_REST && j.rest; i++) fg_jit_watch(&j, FG_JIT_VBLANK_US);
    assert(j.rest == 0u && j.retry == FG_JIT_RETRY); /* it did not: carry on, for long */
    /* state must fit between FG_JIT_OFF and the end of the scratch area */
    assert(sizeof(struct fg_jit) % 4u == 0u && FG_JIT_OFF >= FG_CB1_OFF + 0x1000u &&
           FG_SCRATCH_OFF + FG_JIT_OFF + sizeof(struct fg_jit) <= FG_BUF3_OFF);
}

/* One finished frame, us between it and the last one; slack as given. */
static void step_filled(struct fg_jit *j, uint32_t *t, uint32_t us, int32_t slack, uint32_t filled) {
    uint32_t ix = j->ix + 1u, qi = ix & 3u;
    *t += us;
    j->rel_us[ix % FG_JIT_RING] = *t - 60000u;
    j->rel_ex[ix % FG_JIT_RING] = j->extra_us;
    j->ix = ix;
    j->slot_ix[qi] = ix;
    j->slot_sub_us[qi] = *t - 6800u;
    j->slot_gate_us[qi] = 0u;
    fg_jit_measure(j, qi, slack, *t, filled);
}
static void step(struct fg_jit *j, uint32_t *t, uint32_t us, int32_t slack) { step_filled(j, t, us, slack, 0u); }

/* fg_probe.h against a made-up console: does it notice an overwrite, and give up in time? */
static uint32_t pb_now, pb_start=3000, len=2400, seq0=40, ow=0; static int fail; static uint32_t reads;
static uint32_t done(void){ return pb_now>=pb_start+len?seq0+1:seq0; }
static int rd(uint32_t pid,uint64_t a,uint8_t*o,uint32_t n){ (void)pid; reads++; pb_now+=40; if(fail<0&&a>0x10000) return 0; if(fail>0&&reads>=(uint32_t)fail) return -1; uint32_t v[4]={0};
  if(a==0x1000){ v[0]=pb_now>=pb_start?seq0+1:seq0; } else if(a==0x2000) v[0]=done(); else { v[0]=(uint32_t)(a>>8); if(ow&&pb_now>=ow) v[0]^=1u; }
  memcpy(o,v,n); return 0; }
static void nap(uint32_t us){ pb_now+=us; }
static struct fg_probe go(uint32_t o,uint32_t l,int f){ struct fg_probe p; memset(&p,0,sizeof p); pb_now=0;ow=o;len=l;fail=f;reads=0; uint32_t v[2]={0x0fba2080u,0},d[2]={0x105ef600u,0}; fg_probe_run(&p,rd,nap,1,0x1000,0x2000,v,d,2560*1440*4); return p; }
static void test_probe(void) {
    struct fg_probe p;
  uint32_t td[2]={0xfba20800u,0xc1d00000u}; assert(fg_probe_base(td)==0xfba2080000ull); uint32_t t2[2]={0x20800u,0x12u}; assert(fg_probe_base(t2)==0x120002080000ull);
  p=go(0,2400,0); assert(p.runs==1&&!p.during[0]&&!p.during[1]&&!p.after2[0]&&!p.after6[1]);
  p=go(4500,2400,0); assert(p.runs==1&&p.during[0]==1&&p.during[1]==1&&p.after6[1]==1);
  p=go(7500,2400,0); assert(p.runs==1&&p.during[0]==0&&p.after2[0]==1&&p.after6[0]==1);
  p=go(0,100,0); assert(p.runs==0&&p.tries==1);           /* pass too short to look inside */
  p=go(0,90000,0); assert(p.runs==0); assert(pb_now<60000);   /* never ends: gives up */
  pb_start=900000; p=go(0,2400,0); assert(p.runs==0&&pb_now<60000); pb_start=3000;
  for(int f=1;f<60;f++){ p=go(4500,2400,f); assert(p.tries==1); assert(p.runs<=1); if(!p.runs) assert(!p.during[0]&&!p.after2[0]); }
  p=go(4500,2400,-1); assert(p.tries==1&&p.runs==0&&!p.during[0]);   /* reads that copy nothing are no answer */
  char b[256]; p.runs=20;p.tries=24; assert(fg_probe_text(&p,b,sizeof b)>0&&strlen(b)<250); }
/* The margin against hitches: only as large and as long as it is of use. */
static void test_margin(void) {
    struct fg_jit j;
    uint32_t t = 5000000u, i, p, was;
    int32_t w;
    memset(&j, 0, sizeof(j));
    j.proved = 1u;
    for (i = 0; i < 20u; i++) step(&j, &t, 33367u, 9000);
    assert(j.extra_us == 0u && !j.gpu);
    step(&j, &t, 45000u, -8000);                            /* repeats an image: hidden next time */
    assert(j.extra_us == 9000u && j.late == 1u && j.slack_us == -8000);
    step(&j, &t, 70000u, -30000);                           /* no margin hides this one: it asks for nothing */
    assert(j.extra_us <= 9000u && j.extra_us > 8990u);
    /* Learnt from hidden hitches too: 7 ms closer to the vblank than planned, still on time, and the margin stays */
    for (i = 0; i < 4096u; i++) step(&j, &t, 33367u, i % 256u ? 14000 : (int32_t)j.extra_us - 7000);
    assert(j.extra_us > 7000u && j.extra_us <= 8000u && j.late == 2u);
    /* Without any it goes away, slowly: never more than 0.1 ms per frame */
    for (i = 0; i < 30000u; i++) {
        was = j.extra_us;
        step(&j, &t, 33367u, 14000);
        assert(j.extra_us <= was && was - j.extra_us <= FG_JIT_EXTRA_DOWN);
    }
    assert(j.extra_us == 0u);
    /* Late frames that are filled are cheap: one hitch raises nothing, the second one does, up to the smaller of both */
    memset(&j, 0, sizeof(j));
    j.proved = j.cheap = 1u;
    for (i = 0; i < 20u; i++) step(&j, &t, 33367u, 9000);
    step(&j, &t, 45000u, -9000);
    for (i = 0; i < 100u; i++) step(&j, &t, 33367u, 9000);
    assert(j.extra_us == 0u);
    step(&j, &t, 45000u, -5000);
    assert(j.extra_us == 6000u);
    for (i = 0; i < 1800u; i++) step(&j, &t, 33367u, 14000); /* a minute later most of it is gone */
    assert(j.extra_us < 1500u);
    /* Late frames never make it step aside while the display sets the pace: that is worse (seen on the console) */
    memset(&j, 0, sizeof(j));
    j.proved = 1u;
    for (i = 0; i < 3000u; i++) {
        step(&j, &t, i % 5u ? 33367u : 50050u, i % 5u ? 9000 : -9000);
        assert(!j.gpu && !j.rest);
    }
    /* Stepping aside ends when the GPU stops being the limit: nothing would count it down any more */
    j.gpu = 1u;
    j.rest = 500u;
    step(&j, &t, 33367u, 9000);
    assert(!j.gpu && !j.rest);
    /* One very long frame does not turn it into a GPU limited game */
    for (i = 0; i < 40u; i++) step(&j, &t, 33367u, 9000);
    was = j.busy_us;
    j.slot_sub_us[(j.ix + 1u) & 3u] = 0u;
    {
        uint32_t ix = j.ix + 1u, qi = ix & 3u;
        t += 400000u;
        j.rel_us[ix % FG_JIT_RING] = t - 395000u;
        j.ix = ix;
        j.slot_ix[qi] = ix;
        j.slot_sub_us[qi] = t - 390000u;
        j.slot_gate_us[qi] = 0u;
        fg_jit_measure(&j, qi, -9000, t, 0u);
        assert(!j.gpu && j.busy_us <= was + 750u);
    }
    /* More than a vblank to spare is only lag: the next pad read waits that much longer, no less, no more */
    j.w = 0u;
    j.slack_us = (int32_t)FG_JIT_VBLANK_US;
    j.rel_us[j.ix % FG_JIT_RING] = t - 5000u;
    j.done_us[(j.ix - 1u) % FG_JIT_RING] = t - 1000u;
    w = fg_jit_wait_us(&j, t, &p, 0u);
    assert(!p && w == -1000);
    j.slack_us += 6000;
    assert(fg_jit_wait_us(&j, t, &p, 0u) == 5000);
    /* fg_follow: a wait ends a period and SLIDE after the last pad read, or as much later as the game itself takes longer */
    {
        static const uint32_t at[][3] = {   /* the pace of the game, the most, and where the wait ends after the last pad read */
            { 33367u, 37376u, 33867u }, { 36400u, 0u, 33867u }, { 36400u, 25600u, 33867u }, { 36400u, 37376u, 36900u },
            { 45000u, 37376u, 37876u }, { 20000u, 37376u, 33867u } };
        uint32_t mean = j.mean_us, busy = j.busy_us;
        int32_t slack = j.slack_us;
        j.slack_us = 100000;                /* much to spare: only that limit counts */
        j.busy_us = 20000u;
        for (i = 0; i < 6u; i++) {
            j.mean_us = at[i][0];
            assert(fg_jit_wait_us(&j, t, &p, at[i][1]) == (int32_t)at[i][2] - 5000);
        }
        j.gpu = 1u;                         /* GPU limited: as always */
        j.gw = 0u;
        j.busy_us = 40000u;
        j.done_us[(j.ix - 1u) % FG_JIT_RING] = t + 100000u;
        assert(fg_jit_wait_us(&j, t, &p, 0u) == 38000 && fg_jit_wait_us(&j, t, &p, 37376u) == 38000);
        j.done_us[(j.ix - 1u) % FG_JIT_RING] = t - 1000u;
        j.gpu = 0u;
        j.mean_us = mean;
        j.busy_us = busy;
        j.slack_us = slack;
    }
    /* GPU limited: time these commands were held back here is not time the game kept the GPU waiting */
    {
        struct fg_jit g;
        unsigned held;
        for (held = 0u; held < 2u; held++) {
            memset(&g, 0, sizeof(g));
            g.gpu = 1u;
            g.busy_us = 40000u;
            for (i = 0, t = 5000000u; i < 30u; i++) {
                uint32_t ix = g.ix + 1u, qi = ix & 3u;
                g.done_us[(ix - 1u) % FG_JIT_RING] = t - 60000u;
                g.rel_us[ix % FG_JIT_RING] = t - 90000u;
                g.ix = ix;
                g.slot_ix[qi] = ix;
                g.slot_sub_us[qi] = t - 40000u;             /* 20 ms after the GPU was free */
                g.slot_gate_us[qi] = held ? 20000u : 0u;
                fg_jit_measure(&g, qi, 9000, t, 0u);
                t += 40000u;
            }
            assert(held ? (g.bad == 0u && !g.rest) : g.rest != 0u);
        }
    }
}

/* ---- fg_copy.h: private copies of the motion vectors and depth, recorded behind the game's upscaler ---- */
#define FC_BYTES 0x7000u
static uint8_t           *fc_mem;                       /* our scratch: it comes in 2 MiB steps, the builder wants 64 KiB */
static struct fg_copy_kit fc_kit;
static struct fg_agc_cb   fc_cb;
static uint32_t           fc_seg[8192];
static int                fc_nop_mode, fc_nop_calls;
static const uint32_t     fc_td[16] = {
    0xfba20800u, 0xc1d00000u, 0x0167c27fu, 0x91b0022cu, 0u, 0x00700000u, 0x006b0000u, 0x00fba2f8u, /* as captured */
    0x105ef600u, 0xc1600000u, 0x0167c27fu, 0x91800204u, 0u, 0x00700000u, 0u, 0u
};
#define FC_CP ((struct fg_copy *)(void *)(fc_mem + FG_COPY_OFF))

static uint32_t *fc_nop(void *o, uint32_t n) {
    struct fg_agc_cb *b = (struct fg_agc_cb *)o;
    uint32_t *p = b->up, take = n;
    fc_nop_calls++;
    p[0] = 0xc0001000u | ((n - 2u) << 16);
    switch (fc_nop_mode) {
    case 1: p[0] += 0x10000u; take++; break;             /* a word more, in the NOP */
    case 2: p[n] = FG_COPY_NOP1; take++; break;          /* a word more, on its own */
    case 3: return NULL;
    case 4: b->bottom = p = fc_seg + 4096; break;        /* a new block */
    case 5: take += 7u; break;                           /* another amount */
    case 6: p[0] = 0xc0004900u | ((n - 2u) << 16); break; /* not a NOP */
    default: break;
    }
    b->up = p + take;
    return p;
}
/* one upscaler call: a barrier, a table load, user data and a dispatch per pass */
static uint32_t *fc_record(uint32_t passes, uint32_t junk) {
    static const uint32_t one[22] = { 0xc0064900u, 0x528u, 0x20010000u, 0x55c00200u, 0x10u, 1u, 0u, 0u, 0xc0036300u, 1u, 2u,
                                      0x80000000u, 10u, 0xc0027600u, 0x242u, 7u, 8u, 0xc0031500u, 320u, 180u, 1u, 0x41u };
    uint32_t *at = fc_cb.up;
    FC_CP->cur = 0u;                                     /* copy_begin does both */
    FC_CP->up0 = at;
    for (; passes; passes--, fc_cb.up += 22)
        memcpy(fc_cb.up, one, sizeof(one));
    if (junk)
        *fc_cb.up++ = junk;
    fg_copy_record(&fc_kit, FC_CP, &fc_cb);
    return at;
}
static void fc_start(int mode) {
    memset(fc_mem, 0, FC_BYTES);
    memset(&fc_kit, 0, sizeof(fc_kit));
    memcpy(fc_mem + FG_VEL_TD_OFF, fc_td, sizeof(fc_td));
    fc_kit.fn_nop = (uint64_t)(uintptr_t)fc_nop;
    fc_kit.passes = FG_COPY_PASSES;
    fc_kit.key[0] = ~0u;
    fc_kit.extra = FG_COPY_BYTES;
    fc_cb = (struct fg_agc_cb){ fc_seg, fc_seg + 8192, fc_seg, fc_seg + 8192, 1u, 2u, 0u, 0u };
    fc_nop_mode = mode;
    fc_nop_calls = 0;
}

static void test_fg_copy(void) {
    void *raw = NULL;
    assert(posix_memalign(&raw, 0x10000u, 0x10000u) == 0);
    fc_mem = (uint8_t *)raw;
    struct fg_copy *cp = FC_CP;
    uint64_t cp_va = (uint64_t)(uintptr_t)cp, mem = 0x204000000ull;
    uint32_t *at, i;
    /* whole packets only: the count of passes, or nothing */
    fc_start(0);
    fc_kit.passes = ~0u;
    fc_record(2u, 0u);
    assert(cp->end[FG_COPY_LOOKED] == 1u && !fc_nop_calls && cp->up1 - cp->up0 == 44);
    fc_record(2u, FG_COPY_NOP1);
    fc_record(2u, 0x80000000u);
    assert(cp->end[FG_COPY_LOOKED] == 3u);
    fc_record(2u, 0x12345678u);                         /* not a packet */
    fc_record(1u, 0xc0051000u);                         /* a packet that ends behind the cursor */
    fc_record(0u, 0u);                                  /* recorded somewhere else */
    cp->up0 = fc_cb.up + 8;                             /* the cursor moved back */
    fg_copy_record(&fc_kit, cp, &fc_cb);
    fc_cb.bottom = fc_cb.up;                            /* and into a new block */
    cp->up0 = fc_cb.up - 44;
    fg_copy_record(&fc_kit, cp, &fc_cb);
    assert(cp->end[FG_COPY_ODD] == 5u && cp->end[FG_COPY_LOOKED] == 3u && !fc_nop_calls);
    /* an upscaler that records nothing, on an object that never had a block: not a word is read */
    {
        struct fg_agc_cb none = { 0, 0, 0, 0, 0u, 0u, 0u, 0u };
        fc_start(0);
        cp->up0 = 0;
        fg_copy_record(&fc_kit, cp, &none);
        assert(cp->end[FG_COPY_ODD] == 1u && !fc_nop_calls);
    }
    /* a third pass (Focus) and the end of the block: nothing is written */
    fc_start(0);
    fc_record(3u, 0u);
    fc_cb.up = fc_seg + 8192 - 44 - (FG_COPY_ROOM - 1);
    fc_record(2u, 0u);
    fc_cb.up = fc_seg + 8192 - 44 - (FG_COPY_ROOM + 99);    /* enough, but the library keeps 100 words back */
    fc_cb.held = 100u;
    fc_record(2u, 0u);
    fc_cb.held = 0u;
    fc_cb.up = fc_seg;
    fc_cb.down = fc_seg + 4;                            /* the wrong way round */
    fc_record(2u, 0u);
    assert(cp->end[FG_COPY_LOOKED] == 1u && cp->end[FG_COPY_NO_ROOM] == 3u && !fc_nop_calls);
    /* what sceAgcCbNop may do: exactly the words, or one more in two ways. Anything else stops it */
    for (int mode = 0; mode <= 6; mode++) {
        fc_start(mode);
        at = fc_record(2u, 0u);
        assert(fc_nop_calls == 1);
        assert(cp->end[mode < 3 ? FG_COPY_MARKED : FG_COPY_STOP] == 1u && cp->seq == 0u && cp->cur == 0u);
        if (mode >= 3)
            continue;
        assert(fg_copy_build(&fc_kit, fc_td, cp_va, mem, 1u));
        for (i = 1u; i <= 3u; i++) {
            const uint32_t set = i & 1u, tok = i << 4 | set;
            const uint64_t sl = (cp_va + 0x1000u + set * 256u) >> 8, lb = cp_va + set * 4u;
            const uint64_t v = (mem + set * 0x01800000ull) >> 8, d = v + 0x10000u;
            const uint32_t pm[29] = {
                0xc0027600u, 0x20cu, (uint32_t)sl, (uint32_t)(sl >> 32), 0xc0027600u, 0x212u, 0x402c0001u, 0x980u,
                0xc0017600u, 0x228u, 0u, 0xc0037600u, 0x207u, 8u, 8u, 1u, 0xc0031500u, 320u, 180u, 1u, 0x41u,
                0xc0064900u, 0x04000528u, 0x20010000u, (uint32_t)lb, (uint32_t)(lb >> 32), tok, 0u, 0u };
            const uint32_t ours[16] = {
                (uint32_t)v, 0xc1d00000u | (uint32_t)(v >> 32), 0x0167c27fu, 0x91b0022cu, 0u, 0x00700000u, 0u, 0u,
                (uint32_t)d, 0xc0d00000u | (uint32_t)(d >> 32), 0x0167c27fu, 0x91b00204u, 0u, 0x00700000u, 0u, 0u };
            const uint32_t *slot = (const uint32_t *)(const void *)((const uint8_t *)cp + 0x1000u + set * 256u);
            at = fc_record(2u, 0u);
            assert(memcmp(at + 44, pm, sizeof(pm)) == 0 && fc_cb.up == at + 44 + 29 + (mode != 0));
            assert(mode == 0 || at[44 + 29] == FG_COPY_NOP1);
            assert(cp->cur == tok && cp->end[FG_COPY_DONE] == i);
            assert(memcmp(slot, FG_COPY_CODE, 80u) == 0 && memcmp(slot + 32, fc_td, 64u) == 0 && memcmp(slot + 48, ours, 64u) == 0);
        }
        /* the passes: own copy; not run; replaced; stage 3 only counts; no copy at all */
        {
            const uint32_t *t3 = (const uint32_t *)(const void *)((const uint8_t *)cp + 0x1000u + 256u + 0x80u + 64u);
            assert(fg_copy_pick(cp, 0x31u, 4u, fc_td, 0u) == fc_td && cp->stat[2] == 1u);
            cp->label[1] = 0x31u;
            assert(fg_copy_pick(cp, 0x31u, 4u, fc_td, 0u) == t3 && cp->stat[0] == 1u);
            assert(fg_copy_pick(cp, 0x31u, 3u, fc_td, 0u) == fc_td && cp->stat[0] == 2u);
            cp->label[0] = 0x40u;
            assert(fg_copy_pick(cp, 0x31u, 4u, fc_td, 0u) == t3 && cp->stat[1] == 1u);
            assert(fg_copy_pick(cp, 0x20u, 4u, fc_td, 0u) == fc_td && cp->stat[2] == 2u);  /* never ran */
            cp->label[1] = 0x51u;
            assert(fg_copy_pick(cp, 0x31u, 4u, fc_td, 0u) == fc_td && cp->stat[2] == 3u);
            assert(fg_copy_pick(cp, 0u, 4u, fc_td, 0u) == fc_td && cp->stat[2] == 3u);
            assert(fg_copy_last(cp->label) == 0x51u);
            /* a fill: the next copy may well be done, that says nothing about the order */
            cp->label[0] = 0x60u;
            assert(fg_copy_pick(cp, 0x51u, 4u, fc_td, 1u) == t3 && cp->stat[3] == 1u && cp->stat[1] == 1u);
            assert(fg_copy_pick(cp, 0x31u, 4u, fc_td, 1u) == fc_td && cp->stat[2] == 4u);
            assert(fg_copy_pick(cp, 0u, 4u, fc_td, 1u) == fc_td);
        }
        /* other descriptors than it was built for */
        ((uint32_t *)(void *)(fc_mem + FG_VEL_TD_OFF))[2] ^= 1u;
        fc_record(2u, 0u);
        assert(cp->end[FG_COPY_MARKED] == 2u && cp->cur == 0u && cp->seq == 3u);
    }
    /* what gets no copies: 4K, other formats, sizes that differ, no memory, no slots left */
    {
        struct fg_copy_kit k;
        uint32_t t[16];
        memset(&k, 0, sizeof(k));
        memcpy(t, fc_td, sizeof(t));
        assert(fg_copy_build(&k, t, cp_va, mem, FG_COPY_GENS) && k.slot == FG_COPY_SLOTS - FG_COPY_GEN_SLOTS);
        assert(!fg_copy_build(&k, t, cp_va, mem, FG_COPY_GENS + 1u) && !fg_copy_build(&k, t, cp_va, 0ull, 1u));
        t[2] = t[10] = (2159u << 14) | 959u;
        assert(!fg_copy_build(&k, t, cp_va, mem, 1u));
        memcpy(t, fc_td, sizeof(t));
        t[10]--;
        assert(!fg_copy_build(&k, t, cp_va, mem, 1u));
        memcpy(t, fc_td, sizeof(t));
        t[9] = (t[9] & ~0x1ff00000u) | 0x00d00000u;
        assert(!fg_copy_build(&k, t, cp_va, mem, 1u));
    }
    free(raw);
}

/* Below copy stage 4: two generated images when the next frame will not make it in two vblanks. */
static void test_stretch(void) {
    struct fg_jit j;
    uint32_t i, k, was;
    memset(&j, 0, sizeof(j));
    j.pass_us = 2000u;
    j.mean_us = 33367u;
    for (i = k = 0u; i < 300u; i++) { k += fg_jit_stretch(&j, 9000, 1u, 0); j.owed = 0u; }
    assert(!k && !j.bias_us);                       /* 30 fps: never */
    j.mean_us = 45000u;
    assert(!fg_jit_stretch(&j, 9000, 0u, 0));          /* something is still queued */
    assert(fg_jit_stretch(&j, 9000, 1u, 0) && j.owed == 2u && j.stretched == 1u);
    /* the frame it is for moves everything on by one vblank */
    was = j.ok_us[3];
    j.ix = 4u; j.slot_ix[0] = 4u; j.slot_sub_us[0] = 900000u; j.rel_us[4] = 880000u;
    fg_jit_measure(&j, 0u, 9000, 920000u, 0u);
    assert(j.owed == 1u && j.ok_us[3] == was + FG_JIT_VBLANK_US && !j.late);
    /* its own limit goes with them only when the daemon says so (lift_us); a frame that is not stretched is never touched by that */
    for (k = 0u; k < 4u; k++) {
        struct fg_jit g = j;
        g.w = 0u;
        g.owed = k & 1u ? 2u : 0u;
        g.lift_us = k & 2u ? FG_JIT_VBLANK_US : 0u;
        g.ix = 4u;
        fg_jit_measure(&g, 0u, 9000, 920000u, 0u);
        if (!k)
            i = g.ok_us[0];
        assert(g.ok_us[0] == i + (k == 3u ? FG_JIT_VBLANK_US : 0u) && g.lag_us == j.lag_us);
    }
    /* the next one had far too much time after it: later the next time. Late without one: sooner, up to a limit */
    j.mean_us = 33367u;
    fg_jit_stretch(&j, 33000, 1u, 0);
    assert(!j.owed && j.bias_us == -((33000 - 2000 - FG_JIT_ENOUGH) >> 2));
    for (i = 0u; i < 50u; i++) { fg_jit_stretch(&j, -5000, 0u, 0); assert(!j.owed && j.bias_us <= FG_JIT_BIAS_MAX); }
    assert(j.bias_us == FG_JIT_BIAS_MAX);
    /* fg_even=: only while the game takes longer than 34.56 ms, and then this much sooner, no more */
    for (k = 0u; k < 2u; k++) {
        struct fg_jit g;
        int32_t s, first[2] = { 0, 0 };
        for (i = 0u; i < 2u; i++)
            for (s = 16000; s >= 2000; s -= 100) {
                memset(&g, 0, sizeof(g));
                g.pass_us = 2000u;
                g.mean_us = k ? 36000u : FG_EVEN_SLOW_US - 1u;
                if (fg_jit_stretch(&g, s, 1u, i ? 6000 : 0)) { first[i] = s; break; }
                assert(!g.owed && !g.stretched && !fg_jit_stretch(&g, s, 0u, 6000));
            }
        assert(first[0] && first[1] == first[0] + (k ? 6000 : 0));
        /* and what it learns aims at so much more after a stretch */
        for (i = 0u; i < 2u; i++) {
            memset(&g, 0, sizeof(g));
            g.pass_us = 2000u; g.mean_us = k ? 36000u : 34000u; g.owed = 1u;
            fg_jit_stretch(&g, 28000, 0u, i ? 6000 : 0);
            assert(g.bias_us == -((26000 - FG_JIT_ENOUGH - (i && k ? 6000 : 0)) >> 2) && !g.owed);
        }
    }
}

/* The daemon finds out from the flips that the output is 120 Hz: never at 60 Hz, soon at 120 Hz. */
static uint32_t hz_run(uint32_t vb_us, uint32_t odd, uint32_t secs) {
    struct fg_hz_watch h;
    uint32_t t = 4290000000u, n = 7u, seen = 0u, r = 1u, i, k;  /* the clock wraps on the way */
    memset(&h, 0, sizeof(h));
    for (i = 0u; i < secs; i++) {
        for (k = 0u; k < 37u; k++) {
            r = r * 1664525u + 1013904223u;
            t += vb_us * (2u + ((r >> 16) % 100u < odd ? 1u : 0u));
            n++;
        }
        seen += (uint32_t)fg_hz_seen_120(&h, n, t + (r >> 27));
        seen += (uint32_t)fg_hz_seen_120(&h, n, t);             /* nothing new */
    }
    return seen;
}
static void test_hz(void) {
    assert(!hz_run(16683u, 0u, 4000u) && !hz_run(16683u, 5u, 4000u) && !hz_run(16683u, 50u, 4000u));
    assert(hz_run(8342u, 2u, 200u) && hz_run(8342u, 50u, 30u));
}

/* A late frame whose vblank was filled with an image moved on from the last one. */
static void test_fill(void) {
    struct fg_jit j;
    uint32_t t = 5000000u, i, off, was;
    memset(&j, 0, sizeof(j));
    j.proved = j.cheap = 1u;
    for (i = 0; i < 80u; i++) step(&j, &t, 33367u, 9000);
    /* It counts as late, by the vblank it missed, and the limits move on by that vblank as without a fill */
    was = j.ok_us[(j.w / FG_JIT_BUCKET + 3u) % FG_JIT_RING];
    step_filled(&j, &t, 45000u, 7000, 1u);
    assert(j.late == 1u && j.slack_us == 7000 - (int32_t)FG_JIT_VBLANK_US && !j.shy);
    assert(j.ok_us[((j.w - 1u) / FG_JIT_BUCKET + 3u) % FG_JIT_RING] == was + FG_JIT_VBLANK_US);
    /* Fills that were needed never stop it */
    for (i = 0; i < 200u; i++) { step_filled(&j, &t, 45000u, 7000, 1u); assert(!j.shy); }
    /* A frame that was finished before its fill is on screen follows it at once, and nothing moves: not a limit, not the
     * lag. Now and then that is all there is to it */
    for (i = 0; i < 40u; i++) {
        int32_t early = 18000;              /* 1.3 ms before the vblank the fill took, one more to the next one */
        was = j.ok_us[0];
        if (i % 8u == 0u) {
            step_filled(&j, &t, 33367u, early, 1u + FG_FILL_DIRECT);
            j.direct = j.every_ix;          /* as pace_smooth_slot does */
            assert(j.slack_us == early - (int32_t)FG_JIT_VBLANK_US && j.lag_us == 60000u + (uint32_t)early);
        } else {
            step(&j, &t, 33367u, 9000);
        }
        assert(!j.shy);
    }
    /* A game that finishes in the last moment all the time would get fills only: they stop, for longer and longer */
    for (i = off = 0u; i < 3000u; i++) {
        uint32_t f = !j.shy;
        off += f;
        step_filled(&j, &t, 33367u, f ? 18000 : 1000, f ? 1u + FG_FILL_DIRECT : 0u);
        if (f) j.direct = j.every_ix;
    }
    assert(off < 25u && j.shy_len > 200u);  /* in the end one in 8 s */
    /* late, but shown right behind its fill: it counts as late, and nothing moves */
    j.shy = 0u;
    j.late = 0u;
    for (i = 0; i < 9u; i++) step(&j, &t, 33367u, 9000);
    was = j.ok_us[((j.w - 1u) / FG_JIT_BUCKET) % FG_JIT_RING];
    step_filled(&j, &t, 45000u, 2000, 1u + FG_FILL_DIRECT);
    assert(j.late == 1u && j.slack_us == 2000 - (int32_t)FG_JIT_VBLANK_US && j.lag_us == 62000u);
    assert(j.ok_us[((j.w - 1u) / FG_JIT_BUCKET) % FG_JIT_RING] == was);
    /* behind the second fill in a row: one vblank */
    step_filled(&j, &t, 60000u, 2000, 2u + FG_FILL_DIRECT);
    assert(j.ok_us[((j.w - 1u) / FG_JIT_BUCKET) % FG_JIT_RING] == was + FG_JIT_VBLANK_US && j.lag_us == 62000u);
    /* and a real hitch zone clears the pause between fills again */
    for (i = 0; i < 6u; i++) step_filled(&j, &t, 50050u, 5000, 1u);
    assert(!j.shy && !j.shy_len);
    /* The pass: phase 0 of the shader, none of the bits of the interpolated phases, whatever the settings */
    assert((fg_shader_flags(16u, 0xffffffffu & 0xff000000u, 0u) & 0x003c0003u) == 0u);
    assert((fg_shader_flags(24u, 0xffffffffu & 0xff000000u, 0u) & 0x003c0003u) == 0u);
    /* half_out_w/h as floats: taking 1 off the exponent halves them exactly at every resolution */
    {
        static const uint32_t rd[3][14] = FG_RES_DESC_TABLE;
        for (i = 0; i < 3u; i++) {
            assert(rd[i][8] - (1u << 23) == fg_q8_to_f32_bits((int32_t)(rd[i][10] << 6)));
            assert(rd[i][9] - (1u << 23) == fg_q8_to_f32_bits((int32_t)(rd[i][11] << 6)));
        }
    }
}

int main(void) {
    test_fg_copy();
    test_copy_prev();
    test_shkit();
    test_stretch();
    test_hz();
    test_fill();
    test_jit_defects();
    test_margin();
    test_probe();
    /* Re-registration changes layout, scene content never does. */
    uint8_t attr[80] = {0};
    assert(fg_swap_flags(NULL) == FG_BUFFER_UNSUPPORTED);
    assert(fg_swap_flags(attr) == FG_BUFFER_UNSUPPORTED);
    attr[0x23] = 0x22;
    attr[0x27] = 0x80;
    assert(fg_swap_flags(attr) == FG_BUFFER_SDR);
    attr[0x27] = 0x81;
    assert(fg_swap_flags(attr) == 0u);
    attr[0x27] = 0xc0;
    assert(fg_swap_flags(attr) == FG_BUFFER_UNSUPPORTED);
    attr[0x27] = 0x80;
    assert(fg_swap_flags(attr) == FG_BUFFER_SDR);
    struct fg_pace_ctl ctl;
    uint64_t t = 1000000ull;
    unsigned i;

    assert(fg_sched_median3(1u, 2u, 3u) == 2u && fg_sched_median3(3u, 1u, 2u) == 2u &&
           fg_sched_median3(2u, 3u, 1u) == 2u && fg_sched_median3(5u, 5u, 1u) == 5u);

    /* TSC wait conversion at 3.5 GHz (tsc_khz = 3500000): 70M ticks == 20000 us. */
    assert(fg_sched_wait_us(100000000ull + 70000000ull, 100000000ull, 3500000u) == 20000u);
    assert(fg_sched_wait_us(100ull, 200ull, 3500000u) == FG_SCHED_WAIT_UNKNOWN);
    assert(fg_sched_wait_us(100ull, 100ull, 0u) == FG_SCHED_WAIT_UNKNOWN);
    /* >= 1 second boundary returns FG_SCHED_WAIT_UNKNOWN. */
    assert(fg_sched_wait_us(3500000000ull, 0ull, 3500000u) == FG_SCHED_WAIT_UNKNOWN);
    assert(fg_sched_wait_us(3499999999ull, 0ull, 3500000u) == 999999u);

    /* Steady 40 FPS (25.0 ms): after 3 intervals (4 real flips), paced_frame_us == 25000. */
    fg_sched_reset(&ctl);
    for (i = 0; i < 6; i++) {
        t += 25000ull;
        fg_sched_on_real_flip(&ctl, t, 100u);
    }
    assert(ctl.real_flips == 6u && ctl.paced_frame_us == 25000u);
    assert(fg_sched_select_frame_us(25000u, ctl.paced_frame_us, 25000u, 0) == 25000u);

    /* P1-8 monotonicity / rollback guard: equal or backwards timestamp must NOT
     * increment real_flips, alter last_real_us, or disturb paced_frame_us. */
    {
        uint32_t flips_before = ctl.real_flips;
        uint64_t ts_before = ctl.last_real_us;
        uint32_t paced_before = ctl.paced_frame_us;
        assert(fg_sched_on_real_flip(&ctl, ts_before, 100u) == paced_before);
        assert(ctl.real_flips == flips_before && ctl.last_real_us == ts_before);
        assert(fg_sched_on_real_flip(&ctl, ts_before - 5000ull, 100u) == paced_before);
        assert(ctl.real_flips == flips_before && ctl.last_real_us == ts_before);
    }

    /* Single 80 ms hitch must NOT move the 3-frame median off 25.0 ms. */
    t += 80000ull;
    fg_sched_on_real_flip(&ctl, t, 100u);
    assert(ctl.paced_frame_us == 25000u);
    t += 25000ull;
    fg_sched_on_real_flip(&ctl, t, 100u);
    assert(ctl.paced_frame_us == 25000u);

    /* Sustained dip from 40 FPS to 34 FPS (29.4 ms): shifts smoothly in 2-3 frames
     * so buf[2] midpoint tracks 14.7 ms on 120 Hz VRR. */
    for (i = 0; i < 4; i++) {
        t += 29400ull;
        fg_sched_on_real_flip(&ctl, t, 50u);
    }
    assert(ctl.paced_frame_us == 29400u);
    assert(fg_sched_select_frame_us(25000u, ctl.paced_frame_us, 25000u, 0) == 29400u);
    /* 60 Hz TV mode must stay locked to base_frame_us (33367 us). */
    assert(fg_sched_select_frame_us(33367u, ctl.paced_frame_us, 29400u, 1) == 33367u);

    /* P1-6 120 Hz VRR selection: trust paced_frame_us directly even when faster
     * than base_frame_us (e.g. 50/60 FPS real on 120 Hz VRR), clamp to [MIN, MAX],
     * and fall back to avg_dt_us when paced_frame_us == 0. */
    assert(fg_sched_select_frame_us(33367u, 16667u, 33367u, 0) == 16667u);
    assert(fg_sched_select_frame_us(25000u, 20000u, 25000u, 0) == 20000u);
    assert(fg_sched_select_frame_us(25000u, 8000u, 25000u, 0) == FG_SCHED_MIN_FRAME_US);
    assert(fg_sched_select_frame_us(25000u, 60000u, 25000u, 0) == FG_SCHED_MAX_FRAME_US);
    assert(fg_sched_select_frame_us(25000u, 0u, 20000u, 0) == 20000u);
    assert(fg_sched_select_frame_us(25000u, 0u, 70000u, 0) == FG_SCHED_MAX_FRAME_US);
    assert(fg_sched_select_frame_us(25000u, 0u, 0u, 0) == 25000u);

    /* Wait-compensated render time: display alternates 33.0 / 21.0 ms due to a 6.0 ms
     * VBlank wait on every odd frame, while true render time is a steady 27.0 ms. */
    fg_sched_reset(&ctl);
    t = 5000000ull;
    fg_sched_on_real_flip(&ctl, t, 100u);
    for (i = 0; i < 10; i++) {
        uint32_t dt = (i & 1u) ? 21000u : 33000u;
        uint32_t w  = (i & 1u) ? 100u : 6100u;
        t += dt;
        fg_sched_on_real_flip(&ctl, t, w);
    }
    assert(ctl.paced_frame_us == 27000u);

    /* fg_sched_reset_pacing clears pacing history without touching real_flips. */
    {
        uint32_t flips_before = ctl.real_flips;
        fg_sched_reset_pacing(&ctl);
        assert(ctl.seen == 0u && ctl.paced_frame_us == 0u &&
               ctl.prev_wait_us == FG_SCHED_WAIT_UNKNOWN && ctl.real_flips == flips_before);
        fg_sched_reset_pacing((struct fg_pace_ctl *)0);
    }

    /* Stall (>= 250 ms) resets history cleanly and falls back to avg_dt_us until 3 new flips. */
    t += 400000ull;
    assert(fg_sched_on_real_flip(&ctl, t, 100u) == 0u);
    assert(ctl.paced_frame_us == 0u);
    assert(fg_sched_select_frame_us(25000u, ctl.paced_frame_us, 28000u, 0) == 28000u);
    for (i = 0; i < 3; i++) {
        t += 26000ull;
        fg_sched_on_real_flip(&ctl, t, 100u);
    }
    assert(ctl.paced_frame_us == 26000u);

    /* Clamping bounds: never below 12.5 ms or above 45.0 ms. */
    for (i = 0; i < 4; i++) {
        t += 8000ull;
        fg_sched_on_real_flip(&ctl, t, 100u);
    }
    assert(ctl.paced_frame_us == FG_SCHED_MIN_FRAME_US);
    for (i = 0; i < 4; i++) {
        t += 60000ull;
        fg_sched_on_real_flip(&ctl, t, 100u);
    }
    assert(ctl.paced_frame_us == FG_SCHED_MAX_FRAME_US);

    /* ATW auto-calibration & delta right-stick nudge (pure integer Q8, XOM-safe): */
    fg_sched_reset(&ctl);
    {
        uint32_t dx_bits = 0u, dy_bits = 0u;
        /* Q8 <-> IEEE-754 float32 round-trip + INT32_MIN / NaN / Inf edge cases (P2-3) */
        assert(fg_q8_to_f32_bits(0) == 0u);
        assert(fg_q8_to_f32_bits(256) == 0x3f800000u);       /* +1.0f */
        assert(fg_q8_to_f32_bits(-2560) == 0xc1200000u);     /* -10.0f */
        assert(fg_q8_to_f32_bits(INT32_MIN) == 0xcb000000u); /* -8388608.0f (no signed UB) */
        assert(fg_q8_to_f32_bits(1) == 0x3b800000u);         /* 1/256.0f */
        assert(fg_q8_to_f32_bits(-1) == 0xbb800000u);        /* -1/256.0f */
        assert(fg_f32_bits_to_q8(0xc1a00000u) == -20 * 256); /* -20.0f */
        assert(fg_f32_bits_to_q8(0x3b800000u) == 1);         /* +1/256.0f (exp=-8) */
        assert(fg_f32_bits_to_q8(0x3b000000u) == 0);         /* +1/512.0f (exp=-9 -> 0) */
        assert(fg_f32_bits_to_q8(0x45800000u) == 4096 * 256);/* +4096.0f (exp=12) */
        assert(fg_f32_bits_to_q8(0x46000000u) == 0);         /* +8192.0f (exp=13 -> 0) */
        assert(fg_f32_bits_to_q8(0xc61c4000u) == 0);         /* -10000 sentinel -> 0 */
        assert(fg_f32_bits_to_q8(0x00000000u) == 0);         /* +0.0f -> 0 */
        assert(fg_f32_bits_to_q8(0x00000001u) == 0);         /* subnormal -> 0 */
        assert(fg_f32_bits_to_q8(0x7f800000u) == 0);         /* +Inf -> 0 */
        assert(fg_f32_bits_to_q8(0x7fc00000u) == 0);         /* NaN -> 0 */

        /* Before 8 calibration samples, ATW nudge must be 0. */
        fg_atw_compute_nudge_bits(&ctl, 100, 0, &dx_bits, &dy_bits);
        assert(dx_bits == 0u && dy_bits == 0u);
        /* Feed 12 steady right-stick pans: rx=+64 (0.5 stick) -> mv_dx=-20 px => sens_x ~ -40 px. */
        for (i = 0; i < 12; i++)
            fg_atw_update_calib(&ctl, 64, 0, -20 * 256, 0);
        assert(ctl.atw_calib_n >= 8u && ctl.atw_sens_x_q8 == -40 * 256);
        ctl.game_rx = 0;
        ctl.game_ry = 0;
        /* Live right-stick jumps to +64 (delta +0.5): nudge = 64 * (-40*256) / 256 = -10.0 px. */
        fg_atw_compute_nudge_bits(&ctl, 64, 0, &dx_bits, &dy_bits);
        assert(dx_bits == 0xc1200000u && dy_bits == 0u);
        /* Within deadzone (|drx| <= 6): nudge stays 0. */
        fg_atw_compute_nudge_bits(&ctl, 4, -3, &dx_bits, &dy_bits);
        assert(dx_bits == 0u && dy_bits == 0u);
        /* Vertical-only calibration must work independently of X axis. */
        fg_sched_reset(&ctl);
        for (i = 0; i < 12; i++)
            fg_atw_update_calib(&ctl, 0, 64, 0, -16 * 256);
        assert(ctl.atw_calib_n == 0u && ctl.atw_calib_y >= 8u && ctl.atw_sens_y_q8 == -32 * 256);
        ctl.game_rx = 0;
        ctl.game_ry = 0;
        fg_atw_compute_nudge_bits(&ctl, 64, 64, &dx_bits, &dy_bits);
        assert(dx_bits == 0u && dy_bits == 0xc1000000u); /* -8.0 px */
        /* INT32_MIN mv_q8 must not cause signed overflow in fg_atw_update_calib. */
        fg_atw_update_calib(&ctl, 64, 64, INT32_MIN, INT32_MIN);
    }

    /* pp_flags <-> shader dt[51] bit-layout non-overlap verification:
     *   dt[51][1:0]   = bidi_mode[1:0]
     *   dt[51][15:8]  = pp_flags[7:0]   (RCAS sharp)
     *   dt[51][17:16] = pp_flags[9:8]   (depth_fx)
     *   dt[51][18]    = bidi_mode[2]    (real-frame RCAS passthrough = 4)
     *   dt[51][31:24] = pp_flags[23:16] (dof_focus)
     *   pp_flags[24]  = reflex (CPU-only, must NOT bleed into dt[51]) */
    {
        uint32_t pp = 0x01a5035au; /* reflex=1, dof=0xa5, depth_fx=3, sharp=0x5a */
        for (uint32_t phase = 0; phase <= 12; ++phase) {
            uint32_t legacy = pack_shader_pp_word(phase, pp);
            for (uint32_t flags = 0; flags < 4; ++flags) {
                for (uint32_t sdr = 0; sdr < 2; ++sdr) {
                    uint32_t actual = fg_shader_flags(phase, pp | (flags << 25), sdr);
                    uint32_t expected = legacy;
                    if ((phase & 3u) && !(phase & 4u) && (flags & 1)) /* every interpolated phase */
                        expected |= ((flags | (sdr ? 0u : 4u)) << 19);
                    assert(actual == expected);
                }
            }
        }
        uint32_t w0 = pack_shader_pp_word(0u, pp);
        uint32_t w3 = pack_shader_pp_word(3u, pp);
        uint32_t w4 = pack_shader_pp_word(4u, pp);
        assert((w0 & 0x3u) == 0u && ((w0 >> 8) & 0xffu) == 0x5au &&
               ((w0 >> 16) & 0x3u) == 3u && ((w0 >> 18) & 1u) == 0u &&
               ((w0 >> 24) & 0xffu) == 0xa5u && (w0 & 0x00fc0000u) == 0u);
        assert((w3 & 0x3u) == 3u && ((w3 >> 18) & 1u) == 0u &&
               ((w3 >> 16) & 0x3u) == 3u);
        assert((w4 & 0x3u) == 0u && ((w4 >> 18) & 1u) == 1u &&
               ((w4 >> 16) & 0x3u) == 3u && ((w4 >> 24) & 0xffu) == 0xa5u);
    }

    /* Verify host-populated pm4_init[50] & res_desc[3][14] tables (P2-1 + 4K/1440p/1080p). */
    {
        static const uint32_t pm4[50] = FG_PM4_INIT_TABLE;
        static const uint32_t rd[3][14] = FG_RES_DESC_TABLE;
        static const uint32_t widths[3] = { 3840u, 2560u, 1920u };
        assert(pm4[0] == 0xc0027602u && pm4[1] == 0x20cu);
        assert(pm4[25] == 0xc0027602u && pm4[26] == 0x240u);
        assert(pm4[29] == 0xc0065800u && pm4[31] == 0x4u && pm4[36] == 0x53a0u);
        assert(pm4[37] == 0xc0031502u && pm4[40] == 1u && pm4[41] == 5u);
        assert(pm4[42] == 0xc0064900u && pm4[43] == 0x0620e528u && pm4[44] == 0x23010000u);
        for (i = 0; i < 3; i++) {
            uint32_t w = widths[i], h = (w * 9u) >> 4;
            assert(rd[i][0] == 1u && rd[i][1] == w - 1u && rd[i][2] == h - 1u && rd[i][3] == 0u);
            assert(rd[i][4] == (w * 7u) / 38u && rd[i][5] == (h * 3u) >> 2);
            assert(rd[i][8] == fg_q8_to_f32_bits((int32_t)(w << 7)));
            assert(rd[i][9] == fg_q8_to_f32_bits((int32_t)(h << 7)));
            assert(rd[i][10] == w && rd[i][11] == h);
            assert(rd[i][12] == (w >> 1) - 24u && rd[i][13] == (h >> 1) - 24u);
        }
    }

    /* Smooth 2x/3x GPU-adaptive pacing (fg_sched_smooth_update):
     *   - zero upward ratchet when GPU keeps up (eop_waited == 0)
     *   - tracks genuine GPU overload smoothly, ignores pause spikes (>= 42 ms)
     *   - decays all the way back to exact base_us once GPU finishes early again */
    {
        uint32_t sm = 0u;
        for (i = 0; i < 10; i++)
            sm = fg_sched_smooth_update(sm, 25000u, 0, 29000u);
        assert(sm == 25000u);
        /* Genuine 29.0 ms GPU load climbs smoothly without exceeding 29000. */
        for (i = 0; i < 16; i++)
            sm = fg_sched_smooth_update(sm, 25000u, 1, 29000u);
        assert(sm >= 28900u && sm <= 29000u);
        /* Huge pause/hitch spike (>= 42 ms) or 0 dt must not disturb sm. */
        assert(fg_sched_smooth_update(sm, 25000u, 1, 120000u) == sm);
        assert(fg_sched_smooth_update(sm, 25000u, 1, 0u) == sm);
        /* Traffic clears (eop_waited == 0): must decay all the way to exact 25000 us. */
        for (i = 0; i < 40; i++)
            sm = fg_sched_smooth_update(sm, 25000u, 0, 29000u);
        assert(sm == 25000u);
        /* Live switch 40 -> 30 FPS snaps immediately to 33367; 30 -> 40 decays back to 25000. */
        sm = fg_sched_smooth_update(sm, 33367u, 0, 0u);
        assert(sm == 33367u);
        for (i = 0; i < 40; i++)
            sm = fg_sched_smooth_update(sm, 25000u, 0, 0u);
        assert(sm == 25000u);
        /* Ceiling clamp at 40000 us even for 41500 us GPU load. */
        for (i = 0; i < 40; i++)
            sm = fg_sched_smooth_update(sm, 25000u, 1, 41500u);
        assert(sm <= 40000u && sm >= 39990u);
    }

    /* Smooth fg_done_head DCB gate formula (sub_qt = qt - (held_q[(qt-1)&3].ready == 0)):
     *   - Frame 0 DCB #2 (qh=0, qt=1, slot0.ready=0): sub_qt==0 (never self-blocks)
     *   - Frame 1 DCB #1 (qh=0, qt=1, slot0.ready=1): sub_qt==1 (waits for FG(0) done)
     *   - Frame 1 DCB #2 (qh=0, qt=2, slot1.ready=0): sub_qt==1 (proceeds once FG(0) done)
     *   - Frame 2 DCB #1 (qh=0, qt=2, slot1.ready=1): sub_qt==2 (protects vel/depth(1) until FG(1) done!) */
    {
        fg_sched_reset(&ctl);
        ctl.held_head = 0u; ctl.held_tail = 1u; ctl.held_q[0].ready = 0u;
        assert(ctl.held_tail - (ctl.held_q[(ctl.held_tail - 1u) & 3u].ready == 0u) == 0u);
        ctl.held_q[0].ready = 1u;
        assert(ctl.held_tail - (ctl.held_q[(ctl.held_tail - 1u) & 3u].ready == 0u) == 1u);
        ctl.held_tail = 2u; ctl.held_q[1].ready = 0u;
        assert(ctl.held_tail - (ctl.held_q[(ctl.held_tail - 1u) & 3u].ready == 0u) == 1u);
        ctl.held_q[1].ready = 1u;
        assert(ctl.held_tail - (ctl.held_q[(ctl.held_tail - 1u) & 3u].ready == 0u) == 2u);
    }

    test_jit();
    puts("all FG pacing scheduler checks passed");
    return 0;
}
