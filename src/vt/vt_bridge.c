/* vt_bridge.c -- ViceTuner live modules & HTTP Web UI bridge. */
#include "offsets.h"
#include "build_profile.h"
#include "vt_bridge.h"

#include "vt_antidowngrade.h"
#include "vt_camera.h"
#include "vt_mediatile.h"
#include "vt_timecycle.h"
#include "fg_runtime.h"
#include "fg_host.h"
#include "fg_sched.h"
#include <stddef.h>
#include <signal.h>
#include "fg_follow.h"
#include "fg_keep.h"
#include "fg_steady.h"
#include "fg_stay.h"
#include "fg_lag.h"
#include "fg_summary.h"
#include "fg_probe.h"
#include "fg_copy_host.h"
#include "fg_guard.h"
#include "fg_trace.h"
#include "fg_qlook.h"
#include "fg_layer.h"
#ifdef VT_HAS_SHKIT
#include "fg_ui.h"
#include "fg_tint_host.h"
#include "fg_grab.h"
#endif
#ifdef VT_HAS_SHKIT
#include "fg_shkit_host.h"
#endif
#ifndef HOST_TEST
#include <unistd.h>
#endif
#include "lfc_runtime.h"
#include "xom_vma_guard.h"
#include "vt_vigmod.h"
#include "vt_viggrad.h"
#include "vt_look.h"
#include "vt_vigkeys.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

static struct vt_bridge_io g_io;
static struct vt_state     g_st;
static int                 g_srv_fd = -1;
static unsigned long       g_last_poll_ms = 0;
static unsigned long       g_rebind_due_ms = 0;
static unsigned long       g_last_fps_ms = 0;
static unsigned long       g_last_temp_ms = 0;
static unsigned long       g_last_vrr_ms = 0;
static uint64_t            g_last_fc = 0;
static uint32_t            g_last_exec_cnt = 0;
static int                 g_low_streak = 0;
static int                 g_high_streak = 0;
static int                 g_drs_low_streak = 0;
static int                 g_drs_high_streak = 0;
static int                 g_drs_manual_lock = 0;
static int                 g_pause_120_active = 0;
static int                 g_minigame_30_active = 0;
static uint32_t            g_pad_combo_held = 0;
static struct pad_off {        /* L1 + R1 + down held (pad_off_tick): the press that counts since when, our last look at it, when the game was last seen reading the pad */
    unsigned long since, looked, moved, said;
    uint32_t calls, reads, used;    /* its count of reads then; it moved since; this press has done something already: nothing more before down is let go */
} g_pad_off;
static uint64_t            g_pad_buf = 0ull;    /* fg_buf_va of the runtime, looked at every half second; 0 = not there */
static int                 g_pad_shortcut_hooked = 0;
static unsigned long       g_last_shortcut_ms = 0;
static unsigned long       g_last_xom_ms = 0;
static unsigned long       g_last_xom_fg_ms = 0;
static struct fg_sum       g_fg_sum;             /* current stretch of play, for the log */
static const char         *g_fg_runtime = "none"; /* which one that was about */
static struct fg_sum       g_fg_sum_all;         /* the same since the settings changed last, for /api/status */
static uint64_t            g_fg_sum_key = 0u;
static char                g_fg_sum_what[104];
static unsigned long       g_fg_sum_ms = 0;
static struct fg_probe     g_fg_probe;           /* are the motion vectors overwritten while we read them? */
#ifndef HOST_TEST
static unsigned long       g_fg_probe_ms = 0;
#endif
static struct fg_copy_host g_fg_copy;            /* private copies of motion vectors and depth */
static struct fg_probe     g_fg_copy_probe;      /* does a copy stay as it is while a pass reads it? */
static struct fg_copy      g_fg_copy_now;        /* the game's counters at the last step */
static struct fg_guard     g_fg_guard;           /* the brake */
static unsigned long       g_fg_end_ms = 0;      /* the last look at whether the user is closing the game (fg_end_see) */
static uint32_t            g_fg_why = 0u, g_fg_mine = 0u;   /* how the last game ended, FG_WHY_*, and which of the newer things is to blame */
static uint32_t            g_fg_early_ms = 0u;   /* play in this game */
static uint32_t            g_fg_steady_ms = 0u;  /* play without a break with everything that was proven at work */
static uint32_t            g_fg_best_was = 0u;   /* the switches of what fg_guard.h switches off, as they were when the settings were saved last */
static struct fg_sum_in    g_fg_sum_in;          /* the last sample */
static uint32_t            g_fg_sum_in_ok = 0u;
static int                 g_fg_only60 = 0;      /* the runtime this game gets, or has: the one for a 60 Hz output */
static int                 g_fg_old = 0;         /* the game still runs the runtime of another version */
static uint32_t            g_fg_heap = 0u;       /* the game being launched got a smaller heap for the copies */
static unsigned long       g_fg_attach_ms = 0;
static struct fg_follow    g_fg_follow;          /* is fg_follow= setting the pace itself? Then it stays out for a while */
static uint32_t            g_fg_pace_sent = 0u;  /* fg_pace_now() as the game got it last */
static uint32_t            g_fg_follow_set = 0u; /* the value that was about, 0 = it cannot act */
static struct { uint32_t n, us, bad; } g_fg_hurry;       /* fg_jit_hurry: writes, the check the last one came after, and those that did not stay */
static uint32_t            g_fell_ms = 0u;       /* play in this game until a fall of the colours or the bands is said on the TV */
static unsigned long       g_told_ms = 0;        /* the last notice on the TV */
static char                g_tv_next[256];       /* one that waits until the one before it could be read */
static uint32_t            g_fg_quiet_ms = 0u;   /* play in this game with the measurement on */
static uint32_t            g_fg_more_ms = 0u;    /* play for which the user has asked for the measurement himself */
static uint32_t            g_draw_h = 0u;        /* the lines the game draws, from the vectors it makes for every frame */
static uint32_t            g_fg_step_acts = 0u;  /* the step of fg_copy= that may act, as the game was told last */
static unsigned long       g_fg_follow_ms = 0;
static struct fg_queue_try g_fg_qt;              /* fg_queue=: another queue of the GPU for our passes */
static uint64_t            g_fg_q_table = 0ull;  /* the driver's table of queues in this game */
static uint32_t            g_fg_q_blind = 0u;    /* 1 = in this game the driver lies beside 0x800000000, so its table is never read: the queue is asked with its ten words all the same */
static struct { struct fg_ql_guess g; uint32_t kept, seq, done; unsigned long ms; } g_fg_ql;    /* it was not found: what is there instead (fg_qlook.h) */
static uint8_t             g_fg_ql_was[FG_QL_KEEP];
static uint32_t            g_fg_q_good_ms = 0u;  /* passes came back all this time, in this game */
static uint32_t            g_fg_q_looked = 0u, g_fg_q_lines = 0u, g_fg_q_seq = 0u, g_fg_q_tick = 0u, g_fg_q_tick_seq = 0u, g_fg_q_extra = 0u;
static uint64_t            g_fg_q_subs = 0ull;
static struct fg_q_look    g_fg_q_a, g_fg_q_b;   /* two looks at it, ten seconds apart */
static uint32_t            g_fg_q_mine = 0u, g_fg_q_mine_new = 0u;   /* the queue our passes were in, in this game; looks until its count stands still */
static uint64_t            g_fg_q_mine_subs = 0ull;                  /* what the driver had counted there when we left it */
static unsigned long       g_fg_q_ms = 0, g_fg_q_said_ms = 0, g_fg_q_tick_ms = 0;
static uint32_t            g_fg_moving = 0u;     /* the picture moved at the last sample */
static unsigned long       g_fg_copy_ms = 0;     /* last line in the log, last step */
static unsigned long       g_fg_copy_tick_ms = 0;
static uint32_t            g_fg_copy_lines = 0u;
static uint32_t            g_fg_copy_dumps = 0u;
static uint32_t            g_fg_more_lines = 0u, g_fg_more_whole = 0u;  /* lines about another number of passes, in this game */
#ifdef VT_HAS_SHKIT
static struct fg_sh_host   g_fg_sh;              /* shaders of their own for some passes */
static uint32_t            g_fg_sh_open_said = 0u;
static unsigned long       g_fg_sh_ms = 0;
#endif
static struct fg_copy_flag g_fg_copy_flag;
static struct fg_trace     g_fg_trace;           /* fg_measure=: the times of every frame, and the clock of the game */
static unsigned long       g_fg_trace_ms = 0;    /* last look */
static struct fg_lag       g_fg_lag;             /* pad read to screen, also with Frame Generation off */
static uint32_t            g_fg_lag_said = 0u;
static struct fg_layer     g_fg_layer;           /* with fg_measure= and fg_copy=: where is the game's own interface? */
#ifdef VT_HAS_SHKIT
static struct fg_ui        g_fg_ui;              /* fg_ui=: masks of it for the generated images */
static struct fg_grab      g_fg_grab;            /* fg_grab=: the last capture, or the one under way */
static unsigned long       g_fg_grab_at_ms = 0;  /* when the next one is to begin */
static int                 g_fg_grab_was = 0;    /* what its mark said when it was asked for: 0 never done, 1 one that did not end, 2 done before */
static const char         *g_fg_grab_no = NULL;  /* why it did not begin */
static struct fg_ui_now    g_fg_ui_now;
static uint32_t            g_fg_ui_in = 0u;      /* the packets with the two words were asked for in this game */
#endif
static uint64_t            g_fg_layer_buf = 0;   /* our memory in the game while fg_copy= writes its notes there, else 0 */
static uint32_t            g_fg_copy_flag_step = 0u;
static uint32_t            g_xom_last_logged_us = 0;
static uint8_t             g_xom_last_logged_lock = 0xffu;
static int                 g_xom_lod_owned = 0;
static uint32_t            g_xom_last_logged_lod = 0u;
static uint32_t            g_xom_fwtimer_rva = 0u;
static uint32_t            g_xom_cand_rva = 0u;
static uint32_t            g_xom_cand_fc = 0u;
static uint32_t            g_xom_cand_ms = 0u;
static uint32_t            g_xom_last_fc = 0u;
static unsigned long       g_xom_scan_ms = 0;
static uint32_t            g_xom_scan_lo = 0u;
static uint32_t            g_xom_scan_hi = 0u;
static int                 g_xom_scan_bounds_set = 0;
struct xom_gfx_stock {
    uint32_t shad, fsr, gi, refl, bvh, soft, vol_l, vol_r, fps;
    uint8_t  rt_lod_shad, rt_shad, mb;
    float    lod;
};
struct xom_gfx_cfg_snap {
    uint32_t low_shadows, low_reflections, low_volumetric, low_bvh, pro_rt_half, res_pct, low_ask;
};
static uint32_t            g_xom_gfx_ptr_rva = 0u;
static uint64_t            g_xom_gfx_mgr_va = 0ull;
static struct xom_gfx_stock g_xom_gfx_stock;
static struct xom_gfx_stock g_xom_gfx_ours;       /* per setting, one bit for each value that we asked for and that was not its own */
static struct xom_gfx_cfg_snap g_xom_last_gfx_cfg;
static unsigned long       g_xom_gfx_scan_ms = 0;
static int                 g_xom_gfx_dirty = 0;
static int                 g_xom_gfx_owned = 0;
static int                 g_xom_res_live = 0;
static int                 g_xom_drawing = 1;     /* the game drew 3D frames between the last two samples */
static uint32_t            g_xom_last_execs = 0u;
static int                 g_xom_gfx_applied = 0; /* ApplySettings ran with our values in this game session */
static uint32_t            g_xom_gfx_pending = 0u; /* where the game's pending copy of the settings lies, 0 = not found */
static struct xom_gfx_stock g_xom_gfx_now;        /* the settings the game says it uses, as last read back */
static int                 g_xom_gfx_now_ok = 0;
static uint32_t            g_xom_gfx_verify = 0u; /* ticks since the game was asked to apply, 0 = nothing asked */
static uint32_t            g_xom_gfx_miss = 0u;   /* reads in a row that were not what was asked */
static uint32_t            g_xom_gfx_look = 0u;
static uint32_t            g_xom_gfx_tries = 0u;  /* writes that failed, or no pending copy, in a row */
static int                 g_xom_gfx_refused = 0; /* asked, and the game does not have them */
static int                 g_xom_gfx_touched = 0; /* something was applied in this game: what it has may be ours */
static uint32_t            g_xom_gfx_lost = 0u;   /* times the game put its own back, for the log */
static uint32_t            g_xom_gfx_gone = 0u;   /* looks in a row that did not find the manager where it was */
#define XOM_BLUR 0u       /* motion blur is always written off, without a row and without a word: he has played that way since 27-12-2026 */
static uint8_t             g_xom_blur_src = 0xffu; /* MotionBlur in the settings the game works with, as last read; 0xff = not known */
static int                 g_xom_blur_ours = 0;   /* it is off there because of us */
static uint32_t            g_xom_blur_n = 0u;     /* times it was written in this game, */
static uint32_t            g_xom_blur_bad = 0u;   /*   and in a row without success */
static unsigned long       g_xom_auto_since = 0;  /* the world is drawn without a break since then */
static unsigned long       g_xom_auto_look = 0;   /* the last look at that */
static unsigned long       g_xom_auto_ms = 0;     /* when the saved graphics went in by themselves */
static uint32_t            g_xom_auto_n = 0u;     /* how often in this game */
static int                 g_xom_auto_hand = 0;   /* chosen in this game while a menu was open, and he had played before */
static int                 g_xom_auto_played = 0; /* he has played for a while in this game */
static int                 g_xom_auto_calm = 0;   /*   and since then the world was away only for a menu, never for a load */
static unsigned long       g_xom_away_ms = 0;     /* the world is away: frames of the game are counted from here, */
static uint64_t            g_xom_away_fc = 0ull;  /*   and there were so many */
static uint32_t            g_xom_gfx_stale = 0u;  /* the pending copy is not the applied one: 1 + tries */
static unsigned long       g_xom_stale_ms = 0;
static unsigned long       g_xom_attach_ms = 0;
static uint32_t            g_refresh_hz_was = 0u;
static int                 g_cfg_save_dirty = 0;
static unsigned long       g_cfg_save_due_ms = 0;
static int                 g_sky_fix_owned = 0;
static int                 g_lod_lock_owned = 0;
static int                 g_quality_lock_owned = 0;

/* vt_say.h, further down: what the TV may show, and what became of every change. */
enum { TV_DANGER = 0, TV_MATTERS = 1, TV_ALL = 2 };
static void tv_out(uint32_t lvl, const char *t);
static void say_user(int only);
static void say_note(uint32_t lvl, const char *t);
static void say_game(int opened);
static uint32_t            g_tv_next_lvl = 0u;
static void say_rec(uint32_t lvl, const char *t);
static void say_all_to_rec(void);
static unsigned long       g_say_ms = 0;         /* the last answer to a change on the TV */

/* DualSense L1 (0x0400) + R1 (0x0800) + D-Pad / R3 (0x0004); require L2 (0x0100) & R2 (0x0200) released */
#define VT_PAD_L1_R1_MASK      0x00000c00u
#define VT_PAD_SHOULDER_MASK   0x00000f00u
#define VT_PAD_R3              0x00000004u
#define VT_PAD_DPAD_UP         0x00000010u
#define VT_PAD_DPAD_RIGHT      0x00000020u
#define VT_PAD_DPAD_DOWN       0x00000040u
#define VT_PAD_DPAD_LEFT       0x00000080u
#define VT_PAD_SHORTCUT_MASK   (0x000000f0u | VT_PAD_R3)
#define VT_PAD_EVERY           0x8010fffeu  /* every button, the touchpad, and the bit that says that the console has the pad now */
#define VT_PAD_NOT_READ        0xffffffffu

#ifdef HOST_TEST
unsigned long vt_bridge_test_ms = 0;        /* the tests move the clock */
uint32_t vt_bridge_test_s = 0u;             /* and only that of the wall */
#else
#define vt_bridge_test_ms 0ul
#define vt_bridge_test_s  0u
#endif
static unsigned long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long)((uint64_t)t.tv_sec * 1000ull + (uint64_t)t.tv_nsec / 1000000ull) + vt_bridge_test_ms;
}

/* ---- the dark edges, off at the source (vt_vigmod.h): a little per call, and only in protected copies of 01.003.001 ---- */
#define EDGES_FILE   VT_DATA_DIR "/bordes.sav"      /* the game's own values, while they are changed */
#define EDGES_GRAD   VT_DATA_DIR "/degradado.sav"
#define EDGES_KEYS   VT_DATA_DIR "/llaves.sav"
#ifdef HOST_TEST
const char *vt_bridge_test_look = NULL;         /* the tests have it somewhere else */
uint32_t vt_bridge_test_ui_gap = 0u;            /* us: the longest between two looks at the masks while they are at work (test_fg_join.h) */
uint32_t vt_bridge_test_ui = 0u;                /* 1: the masks find their image and agree with the picture (that is in test_fg_ui.h); here only who has the turn */
#define LOOK_FILE    (vt_bridge_test_look ? vt_bridge_test_look : VT_DATA_DIR "/colores.sav")
#else
#define LOOK_FILE    VT_DATA_DIR "/colores.sav"
#endif
#define EDGES_KEYS_ACT 1                             /* 0: the search for the keys of the gradient only looks and writes down what it finds */
#define EDGES_LEARN  VT_DATA_DIR "/vineta.bin"      /* what the search read, for GET /api/vineta */
#ifdef HOST_TEST
const char *vt_bridge_test_grab[3];                 /* the same three, somewhere else */
#define GRAB_PATH(i, name) (vt_bridge_test_grab[i] ? vt_bridge_test_grab[i] : VT_DATA_DIR name)
#else
#define GRAB_PATH(i, name) (VT_DATA_DIR name)
#endif
#define GRAB_SAV     GRAB_PATH(0, "/captura.sav")
#define GRAB_NEW     GRAB_PATH(1, "/captura.new")
#define GRAB_FILE    GRAB_PATH(2, "/captura.bin")       /* GET /api/grab/N */
#define EDGES_MAPS   8192                           /* how many the game has was never counted: more than this is said in the log */
#define EDGES_FRAMES 600u                           /* past the first loading screens */
#define EDGES_QUIET_MS 60000u                       /* the search nobody asked for waits a little longer */
#define EDGES_PLAY_MS  15000u                       /* the world has been drawn without a break for so long: not loading any more */
#define EDGES_BLIND_MS 60000u                       /* and without frame generation, where nobody tells what is drawn */
static struct vm     g_edges;                       /* the effects: 746, and 713 when asked for by number */
static struct vg     g_grad;                        /* the gradient of the weathers: 706 */
static struct vk     g_keys;                        /* and of the layer that hides it while the world is drawn */
static struct vt_map g_edges_map[EDGES_MAPS];
static int           g_edges_maps = 0, g_edges_full = 0;
static unsigned long g_edges_map_ms = 0, g_edges_ms = 0;
static unsigned long g_edges_go_ms = 0;             /* when the change was let in */
static int           g_edges_wait = 0;              /* it was asked for while the colours are new */
static int           g_edges_open = 0;              /* once per game: nothing of this before the user plays */
static unsigned long g_edges_since = 0;
static int           g_edges_told = 0;              /* the runtime in the game says what is drawn */
static struct lk     g_look;                        /* colour, exposure and glow, and the bands at the top and at the bottom (vt_look.h) */

static int edges_read(void *c, uint64_t va, void *out, uint32_t len) {
    (void)c;
    if (xom_range_is_forbidden(va, len)) return -1;
    return g_io.read_mem((uint32_t)g_st.game_pid, va, (uint8_t *)out, len);
}
static int edges_write(void *c, uint64_t va, const void *in, uint32_t len) {
    (void)c;
    if (xom_range_is_forbidden(va, len)) return -1;
    return (g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem)((uint32_t)g_st.game_pid, va, (const uint8_t *)in, len);     /* never into a page the game cannot write itself */
}
static void edges_fresh(void *c) { (void)c; g_edges_maps = 0; }
static int edges_region(void *c, uint64_t va, uint64_t *lo, uint64_t *hi) {
    int a = 0, b;
    (void)c;
    if (g_edges_maps <= 0 || now_ms() - g_edges_map_ms > 30000u) {
        g_edges_maps = g_io.map_fn((uint32_t)g_st.game_pid, g_edges_map, EDGES_MAPS);
        g_edges_map_ms = now_ms();
        if (g_edges_maps <= 0) return -2;
        if (g_edges_maps == EDGES_MAPS && !g_edges_full && g_io.log_fn) { g_edges_full = 1; g_io.log_fn("WARN", "edges: the game has more than %d pieces of memory; the rest is not seen", EDGES_MAPS); }
    }
    b = g_edges_maps;
    while (a < b) {
        int m = (a + b) / 2;
        if (va < g_edges_map[m].lo) b = m;
        else if (va >= g_edges_map[m].hi) a = m + 1;
        else { *lo = g_edges_map[m].lo; *hi = g_edges_map[m].hi; return (int)(g_edges_map[m].prot & 7u); }
    }
    return -1;
}
/* An address that was found in the game and that nobody has proven: only where its memory map has readable memory that is no code, all of it in one piece. */
static int far_ram(void *c, uint64_t va, uint32_t len) {
    uint64_t lo = 0u, hi = 0u;
    int prot;
    if (!g_io.map_fn || xom_range_is_forbidden(va, len)) return 0;
    prot = edges_region(c, va, &lo, &hi);
    return prot > 0 && (prot & 5) == 1 && va >= lo && va < hi && len <= hi - va;
}
static int far_read(uint32_t pid, uint64_t va, uint8_t *out, uint32_t len) { return far_ram(NULL, va, len) ? g_io.read_mem(pid, va, out, len) : -1; }
static void edges_log(void *c, const char *lvl, const char *t) { (void)c; if (g_io.log_fn) g_io.log_fn(lvl, "edges: %s", t); }
static uint64_t edges_us(void *c) {
    struct timespec t;
    (void)c;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000ull + (uint64_t)t.tv_nsec / 1000ull;
}
/* the copies of motion vectors are being put into the game: not at the same time. Step 2 at work is not that: it lasts minutes, and
 * step 3, which waits for the change (edges_new), must not begin together with it */
static int edges_in_the_way(void) {
    uint32_t s = g_fg_copy.state;
    return s == FG_COPY_S_SEARCH || s == FG_COPY_S_PROVING || s == FG_COPY_S_BUILDING;
}
/* dark_edges=, as VM_KIND_V, VM_KIND_E and 4 for the gradient. 1 is what the page calls "Quitar": the gradient and nothing
 * else. Which effect 746 belongs to is not known (aiming, damage and Focus may share it), so that one is only for tests. */
static int edges_kinds(uint32_t w) {
    static const uint8_t K[6] = { 0u, 4u, 1u, 2u, 5u, 7u };
    return w < 6u ? K[w] : 0;
}
static int edges_world(void) { return !g_st.xom_fg_active || g_xom_drawing; }     /* the world is drawn; without frame generation nobody tells */
/* The game counts frames in its loading screens too, so that alone does not say that it is over: the upscaler works only
 * while the world is drawn. */
static int edges_ready(unsigned long now) {
    if (g_edges_open) return 1;
    if (g_st.shm.frame_count <= EDGES_FRAMES || !edges_world()) { g_edges_since = 0; return 0; }
    if (!g_edges_since || (g_xom_last_execs && !g_edges_told)) g_edges_since = now;      /* what went by before anybody could tell does not count */
    g_edges_told = g_xom_last_execs != 0u;
    return g_edges_open = now - g_edges_since >= (g_edges_told ? EDGES_PLAY_MS : EDGES_BLIND_MS);
}
/* Do the colours and the bands reach the picture of a protected copy? Not on his (vt_look.h): nothing goes in, and nothing says that it did. */
#define LOOK_RELEASED 0
#ifdef HOST_TEST
int vt_bridge_test_colours = 1;         /* the tests of the way itself; what is released is tested with 0 */
#define look_open() (vt_bridge_test_colours)
#else
#define look_open() (LOOK_RELEASED)
#endif
static int look_can(void) {
    return g_st.game_attached && g_st.xom_mode && g_st.xom_fg_active && g_st.xom_fg_data_va && !g_st.is_pro && g_io.read_mem && g_io.write_mem &&
           vt_profile_get()->vt_tc_var_count == LK_VARS;
}
/* The two bands go away through the colours (vt_look.h), in the numbers of the picture itself. Then nothing is searched for (5 GB, eleven minutes, only
 * the bottom one, and not certain) and the weathers' table stays as it is: what it says is not on the screen while the world is drawn. Both are left
 * for a game in which that way does not go in, or in which it was measured that the picture does not take it. Held: the last game ended
 * within the minute of it, and then nothing else is tried by itself either. */
static int edges_by_look(void) {
    if (!(edges_kinds(g_st.cfg.dark_edges) & 4) || !look_can()) return 0;
    return !look_open() || g_look.pid != (uint32_t)g_st.game_pid || g_look.state != LK_FAIL;       /* closed: and nothing else instead of it */
}
/* The gradient is about to be changed, or was less than a minute ago. */
static int edges_new(unsigned long now) {
    if (!edges_kinds(g_st.cfg.dark_edges) || !g_io.map_fn || vt_profile_get()->vt_tc_var_count != VM_VARS) return 0;
    if (!g_edges_open || g_edges.pid != (uint32_t)g_st.game_pid) return 1;
    if (edges_by_look()) return 0;                      /* it goes in with the colours */
    if (g_grad.apply_ms) return !g_grad.settled && now - g_grad.apply_ms <= VM_SETTLE_MS + 5000u;
    return g_edges_wait || (!g_grad.held && (g_grad.state == VG_PASS || g_grad.state == VG_WRITE) && now - g_edges_go_ms < 60000u);
}
/* Returns 1 while a search is going on. */
static int edges_tick(unsigned long now) {
    static const struct vm_io io = { edges_read, edges_write, edges_region, edges_fresh, edges_log, edges_us, NULL };
    int kinds = edges_kinds(g_st.cfg.dark_edges), keys = kinds & 4, look, busy, turn;
    uint32_t at_s = g_st.cfg.fg_measure ? (uint32_t)time(NULL) : 0u;
    if (!g_io.map_fn || !g_io.write_mem || vt_profile_get()->vt_tc_var_count != VM_VARS)     /* numbers and places of 01.003.001 */
        return 0;
    if (g_edges.pid != (uint32_t)g_st.game_pid || g_edges.base != g_st.game_base) {
        g_edges_maps = 0;
        g_edges_ms = g_edges_go_ms = now;
        g_edges_wait = 0;
        vm_attach(&g_edges, &io, (uint32_t)g_st.game_pid, g_st.game_base, EDGES_FILE, EDGES_LEARN, now);
        vg_attach(&g_edges, &g_grad, EDGES_GRAD, now);
        vk_attach(&g_edges, &g_keys, EDGES_KEYS, now);
    }
    g_edges.game = g_look.pid == (uint32_t)g_st.game_pid && (g_look.state == LK_ON || g_look.state == LK_LEAVE);     /* the game's own numbers, not ours */
    if (edges_by_look()) kinds &= ~4, keys = 0;         /* what this had changed goes back */
    if ((g_edges.state != VM_WATCH || g_grad.state != VG_WATCH) && edges_in_the_way() && now - g_edges_ms < 180000u)
        return 0;
    if (kinds && !g_grad.settled && !g_grad.apply_ms && !g_grad.held && !g_grad.changed && lk_trial(&g_look, now)) {
        g_edges_wait = 1;                               /* the colours are new: until then as if nobody had asked */
        kinds = 0;
    } else if (g_edges_wait) {
        g_edges_wait = 0;
        g_edges_go_ms = now;
    }
    look = g_st.cfg.fg_measure && now - g_edges_ms >= EDGES_QUIET_MS ? VM_WANT_LOOK : VM_WANT_NOTHING;
    vm_want(&g_edges, kinds & 3 ? VM_WANT_OFF : look, kinds & 3 ? kinds & 3 : 3, now);
    vg_want(&g_edges, &g_grad, kinds & 4 ? VM_WANT_OFF : look, now);
    vm_sample(&g_edges, now, at_s);                     /* also while the table is read, so there is one from before the change */
    busy = g_grad.state == VG_WRITE && !edges_world() ? 0 :     /* another saved game is loading, and it may be filling the table: not into that */
           vg_tick(&g_edges, &g_grad, now);             /* the gradient first: its place is known, and it takes no search */
    busy = busy || vm_tick(&g_edges, now, at_s);
    if (busy || !edges_world())
        return busy;
    /* what the search changes waits for the minute of the weathers; looking does not */
    turn = !edges_new(now);
    g_keys.wait = !turn;                                /* also for the second number, an hour later: what is changed already stays */
    vk_want(&g_edges, &g_keys, !keys ? VM_WANT_NOTHING : EDGES_KEYS_ACT ? VM_WANT_OFF : VM_WANT_LOOK, now);
    return vk_tick(&g_edges, &g_keys, now);
}
int vt_bridge_edges_json(char *buf, size_t cap) {
    char grad[288];
    size_t n_;
    if (!g_st.game_attached || !g_edges.pid || g_edges.pid != (uint32_t)g_st.game_pid) {
        FILE *f = g_st.game_attached ? NULL : fopen(EDGES_LEARN, "rb");      /* with the game closed: is there something to hand out? */
        long n = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
        struct lk_save s;                                                    /*   and will the next game be left alone? */
        int next = !g_st.game_attached && (vg_next_held(EDGES_GRAD) || (look_open() && (edges_kinds(g_st.cfg.dark_edges) & 4) && lk_load(LOOK_FILE, &s) && !s.settled));
        if (f) fclose(f);
        return n > 0 || next ? snprintf(buf, cap, "{\"state\":\"%s\",\"bytes\":%ld}", next ? "next_held" : "closed", n) : snprintf(buf, cap, "null");
    }
    vm_look_now(&g_edges);                          /* what the game draws with at this moment */
    vg_json(&g_grad, grad, sizeof(grad));
    vk_json(&g_keys, grad + strlen(grad), sizeof(grad) - strlen(grad));
    n_ = strlen(grad);
    if (g_edges_wait)
        snprintf(grad + n_, sizeof(grad) - n_, ",\"wait\":1");
    return vm_json(&g_edges, grad, buf, cap);
}
/* ---- colour, exposure and glow in a protected copy, and the two bands (vt_look.h) ---- */
#define LOOK_ONCE  VT_DATA_DIR "/colores.v1"
static int look_code(void *c, uint64_t va, const void *in, uint32_t len) {      /* the way the runtime itself was written */
    (void)c;
    return xom_range_is_forbidden(va, len) ? -1 : g_io.write_mem((uint32_t)g_st.game_pid, va, (const uint8_t *)in, len);
}
/* What was saved up to now never did anything in a protected copy, and nobody saw it. It does not begin by itself: once, everything is
 * at Original, and from there on the user chooses. */
static void look_once(void) {
    FILE *f;
    if (!g_st.cfg.xom_seen || access(LOOK_ONCE, F_OK) == 0 || !(f = fopen(LOOK_ONCE, "wb"))) return;
    fclose(f);
    if (access(LOOK_ONCE, F_OK) != 0) return;
    g_st.cfg.preset = g_st.cfg.sliders_custom = 0u;
    g_st.cfg.no_vignette = g_st.cfg.no_grain = g_st.cfg.no_ca = g_st.cfg.no_lens_dist = 0u;
    vt_sliders_defaults(&g_st.sliders);
    vt_build_shm(&g_st.shm, 0u, &g_st.sliders, g_st.auto_lod);
    g_cfg_save_dirty = 1;
    g_cfg_save_due_ms = now_ms() + 350u;
}
static void look_tick(unsigned long now) {
    static const struct lk_io io = { edges_read, edges_write, look_code, edges_log, NULL };
    static const struct vt_shm nothing;                 /* asked for: the game's own. What a daemon before this one left in goes out */
    (void)lk_asks;                                      /* for a version in which this is on */
    if (!look_can()) return;
    if (g_look.pid != (uint32_t)g_st.game_pid || g_look.base != g_st.game_base || g_look.data != g_st.xom_fg_data_va)
        lk_attach(&g_look, &io, (uint32_t)g_st.game_pid, g_st.game_base, g_st.xom_fg_data_va, LOOK_FILE);
    lk_want(&g_look, look_open() ? &g_st.shm : &nothing, look_open() && (edges_kinds(g_st.cfg.dark_edges) & 4));
    lk_tick(&g_look, now, g_edges_open && g_xom_drawing, !(edges_in_the_way() && now - g_edges_ms < 180000u));     /* in: not while the copies are being put in */
}
/* ---- the picture's own pass (fg_tint_host.h): img_bands=, img_light=, img_color=, img_warm= ---- */
#ifdef HOST_TEST
const char *vt_bridge_test_tint = NULL;
#define TINT_FILE    (vt_bridge_test_tint ? vt_bridge_test_tint : VT_DATA_DIR "/imagen.sav")
#else
#define TINT_FILE    VT_DATA_DIR "/imagen.sav"
#endif
static struct ft     g_tint;
static int start_is_new(void);
static int tint_turn(unsigned long now);
static int tint_far(void *c, uint64_t va, void *out, uint32_t len) { return far_ram(c, va, len) ? edges_read(c, va, out, len) : -1; }
static int tint_there(void *c, uint64_t va, uint64_t len) {
    uint64_t lo = 0u, hi = 0u;
    while (len) {                       /* the map may have it in several pieces, one right behind the other */
        if (!g_io.map_fn || edges_region(c, va, &lo, &hi) < 0 || va < lo || va >= hi) return 0;
        if (hi - va >= len) return 1;
        len -= hi - va;
        va = hi;
    }
    return 0;
}
static int tint_write(void *c, uint64_t va, const void *in, uint32_t len) { (void)c; return g_io.write_mem((uint32_t)g_st.game_pid, va, (const uint8_t *)in, len); }
static void tint_log(void *c, const char *lvl, const char *t) { (void)c; if (g_io.log_fn) g_io.log_fn(lvl, "%s", t); }
static int tint_can(void) { return look_can() && g_io.map_fn && g_fg_only60 && xom_fg_tint_in(); }
static struct ft_want tint_want(const struct vt_config *c) {
    const struct ft_want w = { c->img_bands, (float)c->img_light / 100.0f, (float)c->img_color / 100.0f, ((float)c->img_warm - 50.0f) / 50.0f, c->img_look };
    return w;
}
/* What the upscaler's tables name, in the last recording: only the usual one of two passes, read where the map has memory, and still the same afterwards. */
static int tint_far_rd(uint32_t pid, uint64_t va, uint8_t *out, uint32_t len) { return far_read(pid, va, out, len); }
static int tint_names(void *c, const uint64_t *at, uint32_t n, struct ft_names *r) {
    static struct fg_copy_rec a, b;
    struct fg_copy cp;
    uint32_t w[256], len = 0u;
    (void)c;
    if (!g_tint.buf || g_io.read_mem((uint32_t)g_st.game_pid, g_tint.buf + FG_SCRATCH_OFF + FG_COPY_OFF, (uint8_t *)&cp, sizeof(cp)) != 0 ||
        fg_copy_read(tint_far_rd, (uint32_t)g_st.game_pid, &cp, &a) != FG_COPY_PASSES)
        return -1;
    for (uint32_t p = 0u; p < FG_COPY_PASSES; p++) {
        const uint64_t t = a.table[p], up = p && a.table[0] > t ? a.table[0] - t : FG_COPY_TABLE1;
        const uint32_t words = up < sizeof(w) ? (uint32_t)up / 4u : 256u;
        if ((t & 3u) || t < 0x100000000ull || fg_copy_get(tint_far_rd, (uint32_t)g_st.game_pid, t, w, words * 4u) != 0) return -1;
        for (uint32_t i = 0u; i + 8u <= words; ) {
            struct fg_copy_img im;
            if (!fg_copy_img_of(w + i, &im)) { i++; continue; }
            i += 8u;
            for (uint32_t j = 0u; j < n; j++) if (im.lo == at[j]) { r->times++; r->places |= 1u << j; }
            if (im.fmt == 71u || len < sizeof(r->text) - 200u) {           /* the ones like ours always find room */
                int k = snprintf(r->text + len, sizeof(r->text) - len, " %u:%ux%u/%u@%llx", p + 1u, im.w, im.h, im.fmt, (unsigned long long)im.lo);
                if (k > 0 && len + (uint32_t)k < sizeof(r->text)) len += (uint32_t)k; else r->text[len] = 0;
            }
        }
    }
    r->places = (uint32_t)__builtin_popcount(r->places);
    return fg_copy_read(tint_far_rd, (uint32_t)g_st.game_pid, &cp, &b) == a.passes && b.words == a.words && memcmp(a.w, b.w, a.words * 4u) == 0 ? 0 : -1;
}
/* The runtime of this game: with the pass only when he has asked for it, where all the rest is proven and at work, and with the mark on the disk. While it is new it does not go into a
 * game in which the settings at the start are new as well. */
static int g_tint_put = 0;                              /* 1 = it goes in and is new to this console, 2 = it goes in and was proven, */
static int g_tint_held = 0;                             /*   or it does not, because of the last game */
static int g_tint_tell = 0;                             /* 1 = he has changed one of them: the TV says what came of it; 2 = it said "when the game is opened": what comes of it there is owed */
static unsigned long g_tint_tell_ms = 0;
int vt_bridge_wants_tint(void) {
    const struct vt_config *c = &g_st.cfg;
    const struct ft_want w = tint_want(c);
    struct ft_save s;
    int known;
    g_tint_put = g_tint_held = 0;
    if (!ft_wish(&w) || !g_fg_only60 || !g_st.xom_mode || g_st.is_pro || !g_io.map_fn || !g_st.game_pid || vt_profile_get()->vt_tc_var_count != LK_VARS ||
        !c->fg_best || fg_guard_step(c) != 4u || !c->fg_image)
        return 0;
    known = ft_load(TINT_FILE, &s) && s.settled == 1u && s.code == ft_code(xom_fg_tint_id());
    if (!known && (start_is_new() || c->render_mark || c->low_auto == 1u)) {
        if (g_io.log_fn) g_io.log_fn("INFO", "image: something else is new in this game (the settings at the start, the size of the picture or the saved graphics): the picture's own pass waits for one without it");
        return 0;
    }
    g_tint_put = ft_begin(TINT_FILE, (uint32_t)g_st.game_pid, g_st.game_base, xom_fg_tint_id()) ? known ? 2 : 1 : 0;
    g_tint_held = !g_tint_put;
    if (g_io.log_fn)
        g_io.log_fn(g_tint_put ? "INFO" : "WARN", "%s", g_tint_put ? "image: this game gets the runtime with the picture's own pass" :
                    "image: the last game with the picture's own pass ended by itself before it was proven, or its mark could not be saved: this one gets the proven runtime. Choosing it again tries again");
    return g_tint_put != 0;
}
/* Is it new, and in this game? Then nothing else that is new begins. */
static int tint_new(void) {
    if (!g_tint.pid) return g_tint_put == 1;
    return !g_tint.known && !g_tint.settled && ft_wish(&g_tint.want) && g_tint.state != FT_SEEN && g_tint.state != FT_FAIL && g_tint.state != FT_HELD;
}
/* And at it right now. */
static int tint_busy(void) { return ft_trial(&g_tint) || (tint_new() && g_tint.state >= FT_RING); }
/* The game that ended, this one: was the mark on the disk its? */
static uint32_t tint_blame(uint32_t pid) {
    struct ft_save s;
    return pid && ft_load(TINT_FILE, &s) && !s.settled && s.pid == pid ? FG_NEW_TINT : 0u;
}
/* The settings were saved. In a game without that runtime nobody else would notice that he has decided anew. */
static struct ft_want g_tint_was;
static void tint_asked(int first) {
    const struct ft_want w = tint_want(&g_st.cfg);
    if (!first && memcmp(&w, &g_tint_was, sizeof(w)) != 0 && !(g_st.game_attached && (g_tint_put || xom_fg_tint_in()))) { ft_forget(TINT_FILE); g_tint_held = 0; }
    if (!first && memcmp(&w, &g_tint_was, offsetof(struct ft_want, look)) != 0) { g_tint_tell = 1; g_tint_tell_ms = now_ms(); }
    g_tint_was = w;
}
static int tint_shaders(void) {
#ifdef VT_HAS_SHKIT
    return g_fg_sh.state == FG_SH_S_READY && !g_fg_sh.sent;
#else
    return 0;
#endif
}
static void tint_tick(unsigned long now) {
    static const struct ft_io io = { edges_read, tint_far, tint_there, tint_write, tint_names, tint_log, NULL };
    const struct ft_want w = tint_want(&g_st.cfg);
    struct fg_rt_ctx rt;
    uint32_t vel[16];
    if (!tint_can() || now < g_tint.next_ms || (g_tint.clean && g_tint.state == FT_OFF && !g_tint.mark && !ft_wish(&w))) return;
    if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + vt_profile_get()->fg_rt_ctx_rva, (uint8_t *)&rt, sizeof(rt)) != 0 || !rt.fg_buf_va || !(rt.reg_state & FG_BUFFER_REGISTERED)) return;
    if (g_io.read_mem((uint32_t)g_st.game_pid, rt.fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, (uint8_t *)vel, sizeof(vel)) != 0) return;
    if (g_tint.pid != (uint32_t)g_st.game_pid || g_tint.base != g_st.game_base || g_tint.data != g_st.xom_fg_data_va || g_tint.buf != rt.fg_buf_va)
        ft_attach(&g_tint, &io, (uint32_t)g_st.game_pid, g_st.game_base, g_st.xom_fg_data_va, rt.fg_buf_va, xom_fg_tint_id(), TINT_FILE);
    ft_ask(&g_tint, &w);
    ft_tick(&g_tint, now, g_fg_copy.live == 4u && tint_shaders(), g_edges_open && g_xom_drawing, tint_turn(now), vel, rt.swap_bufs);
    if (g_tint.state == FT_SEEN && w.look) {            /* what the look came to is kept: the page offers the rest of it from then on */
        const uint32_t seen = g_tint.once >= FT_AGREE && !g_tint.more ? g_tint.code : 0u;
        if (g_st.cfg.img_seen != seen) {
            g_st.cfg.img_seen = seen;
            g_cfg_save_dirty = 1;
            g_cfg_save_due_ms = now + 500u;
        }
    }
}
/* What came of a change, once it is known: on the TV, as with every other setting. */
static void tint_say(unsigned long now) {
    const struct ft_want w = tint_want(&g_st.cfg);
    const char *t = NULL;
    if (!g_tint_tell || now - g_tint_tell_ms < 1500u) return;
    if (g_tint_tell == 2 && (!g_st.game_attached || !g_st.xom_fg_active || !tint_can())) return;
    if (!g_st.cfg.fg && ft_wish(&w))                    t = "Saved. Only active in 30 to 60 mode.";     /* it works on the copies that generation needs */
    else if (!g_st.game_attached)                       t = "Saved. Applies when you launch the game.";
    else if (!g_st.xom_fg_active)                       return;
    else if (!w.bands && w.light == 1.0f && w.color == 1.0f && w.warm == 0.0f) { if (!tint_can() || g_tint.state < FT_LOOK || g_tint.state > FT_ON || w.look) t = "Restored to stock image."; }
    else if (!tint_can())                               t = "Saved. Applies on next game launch.";
    else if (g_tint.state == FT_ON && !memcmp(&g_tint.want, &w, sizeof(w)) && now - g_tint_tell_ms >= 2500u) t = "Applied to game image.";
    else if (g_tint.state == FT_FAIL)                   t = "Could not apply in this session; keeping stock image.";
    if (!t) return;
    g_tint_tell = ft_wish(&w) && (!g_st.game_attached || !tint_can()) ? 2 : 0;
    {
        char b[160];
        snprintf(b, sizeof(b), "ViceLua Tuner. Bands & color.\n%s", t);
        say_note(TV_ALL, b);
    }
}
/* /api/status, "tint": null where it can never be. seen: the look has found all as expected on this console, with this code. state: "closed" with the game closed; "reopen": what he
 * chose begins with the next game; "held": the last game ended while it was new. */
int vt_bridge_tint_json(char *buf, size_t cap) {
    const struct ft_want w = tint_want(&g_st.cfg);
    const uint32_t seen = g_st.cfg.img_seen && g_st.cfg.img_seen == ft_code(xom_fg_tint_id());
    int n;
    if (g_st.is_pro || !(g_st.xom_mode || g_st.cfg.xom_seen) || (g_st.game_attached && (vt_profile_get()->vt_tc_var_count != LK_VARS || (g_st.xom_fg_active && !g_fg_only60))))
        return snprintf(buf, cap, "null");
    if (!g_st.game_attached || !g_st.xom_fg_active)
        return snprintf(buf, cap, "{\"state\":\"closed\",\"why\":0,\"wait\":0,\"proven\":0,\"passes\":0,\"seen\":%u}", seen);
    if (!tint_can())                                /* the proven runtime */
        return snprintf(buf, cap, "{\"state\":\"%s\",\"why\":0,\"wait\":0,\"proven\":0,\"passes\":0,\"seen\":%u}", !ft_wish(&w) ? "off" : g_tint_held ? "held" : "reopen", seen);
    n = ft_json(&g_tint, ft_asks(&g_tint) && !tint_turn(now_ms()), buf, cap);
    return n > 0 && (size_t)n < cap ? n - 1 + snprintf(buf + n - 1, cap - (size_t)n + 1u, ",\"seen\":%u}", seen) : n;
}
int vt_bridge_look_json(char *buf, size_t cap) {
    return look_can() ? lk_json(&g_look, 0, buf, cap) : snprintf(buf, cap, "null");
}
/* For GET /api/vineta: the samples that are waiting go to the file first. */
const char *vt_bridge_edges_file(void) {
    vm_samples_out(&g_edges);
    return EDGES_LEARN;
}

static void push_shm_to_game(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    if (!st->game_attached || st->xom_mode || !g_io.write_mem) return;
    g_io.write_mem((uint32_t)st->game_pid,
                   st->game_base + prof->vt_tc_shm_rva + 8u,
                   (const uint8_t *)&st->shm.enabled,
                   sizeof(st->shm) - 8u);
}

static void sync_camera_hooks(struct vt_state *st);

static void push_camera_to_game(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    if (!st->game_attached || st->xom_mode || !g_io.write_mem || !prof->has_camera_hooks) return;
    g_io.write_mem((uint32_t)st->game_pid,
                   st->game_base + prof->vt_cam_shm_rva,
                   (const uint8_t *)&st->cam_shm,
                   sizeof(st->cam_shm));
    sync_camera_hooks(st);
}

static void apply_patch_group(uint32_t pid, uint64_t base,
                              const struct vt_patch_site *sites, size_t n, int enable) {
    size_t i;
    if (!g_io.read_mem || !g_io.write_mem) return;
    for (i = 0; i < n; i++) {
        uint8_t cur[16];
        const uint8_t *want = enable ? sites[i].patched : sites[i].orig;
        const uint8_t *other = enable ? sites[i].orig : sites[i].patched;
        if (sites[i].len > sizeof(cur)) continue;
        if (g_io.read_mem(pid, base + sites[i].rva, cur, sites[i].len)) continue;
        if (memcmp(cur, want, sites[i].len) == 0) continue;
        if (memcmp(cur, other, sites[i].len) != 0) continue;
        g_io.write_mem(pid, base + sites[i].rva, want, sites[i].len);
    }
}

static void apply_antidowngrade_to_game(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    if (!st->game_attached || st->xom_mode || !g_io.write_mem) return;
    uint32_t pid = (uint32_t)st->game_pid;
    uint64_t base = st->game_base;
    /* Only restore stock bytes for groups ViceTuner itself enabled, so external
     * ps-patch-system / VI-Patch patches (e.g. "No Dark Edges", #97) stay intact. */
    if (prof->has_sky_fix) {
        const struct vt_patch_site *sky_sites =
            prof->exact_ctx ? VT_SKY_FIX_SITES : VT_SKY_FIX_SITES_003;
        if (st->sky_fix) {
            apply_patch_group(pid, base, sky_sites, VT_SKY_FIX_COUNT, 1);
            g_sky_fix_owned = 1;
        } else if (g_sky_fix_owned) {
            apply_patch_group(pid, base, sky_sites, VT_SKY_FIX_COUNT, 0);
            g_sky_fix_owned = 0;
        }
    }
    if (!prof->has_antidowngrade) return;
    {
        const struct vt_patch_site *lod_sites =
            prof->exact_ctx ? VT_LOD_LOCK_SITES : VT_LOD_LOCK_SITES_003;
        const struct vt_patch_site *qual_sites =
            prof->exact_ctx ? VT_QUALITY_LOCK_SITES : VT_QUALITY_LOCK_SITES_003;
        if (st->lod_lock) {
            apply_patch_group(pid, base, lod_sites, VT_LOD_LOCK_COUNT, 1);
            g_lod_lock_owned = 1;
        } else if (g_lod_lock_owned) {
            apply_patch_group(pid, base, lod_sites, VT_LOD_LOCK_COUNT, 0);
            g_lod_lock_owned = 0;
        }
        if (st->quality_lock) {
            apply_patch_group(pid, base, qual_sites, VT_QUALITY_LOCK_COUNT, 1);
            g_quality_lock_owned = 1;
        } else if (g_quality_lock_owned) {
            apply_patch_group(pid, base, qual_sites, VT_QUALITY_LOCK_COUNT, 0);
            g_quality_lock_owned = 0;
        }
    }
}

static int vt_mem_write_verify(vt_mem_read_fn read_mem, vt_mem_write_fn write_mem,
                               uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len) {
    uint8_t rb[256];
    if (!read_mem || !write_mem || len == 0u || len > sizeof(rb))
        return 0;
    if (write_mem(pid, addr, data, len) != 0 || read_mem(pid, addr, rb, len) != 0)
        return 0;
    return memcmp(rb, data, len) == 0;
}

enum vt_hook_rc vt_install_cave_hook(vt_mem_read_fn read_mem, vt_mem_write_fn write_mem,
                                     uint32_t pid,
                                     uint64_t cave_addr, const uint8_t *cave_bytes, uint32_t cave_len,
                                     uint64_t site_addr, const uint8_t *orig_bytes,
                                     const uint8_t *patch_bytes, uint32_t site_len) {
    uint8_t site_cur[32];
    uint8_t cave_orig[256];
    uint32_t i;
    int cave_matches = 0;

    if (!read_mem || !write_mem || site_len == 0u || site_len > sizeof(site_cur) ||
        cave_len == 0u || cave_len > sizeof(cave_orig))
        return VT_HOOK_WRITE_FAIL;

    if (read_mem(pid, site_addr, site_cur, site_len) != 0)
        return VT_HOOK_WRITE_FAIL;
    if (memcmp(site_cur, patch_bytes, site_len) == 0)
        return VT_HOOK_ALREADY;
    if (memcmp(site_cur, orig_bytes, site_len) != 0)
        return VT_HOOK_MISMATCH;

    if (read_mem(pid, cave_addr, cave_orig, cave_len) != 0)
        return VT_HOOK_WRITE_FAIL;
    if (memcmp(cave_orig, cave_bytes, cave_len) == 0) {
        cave_matches = 1;
    } else {
        for (i = 0u; i < cave_len; i++) {
            if (cave_orig[i] != 0x00 && cave_orig[i] != 0x90 && cave_orig[i] != 0xcc)
                return VT_HOOK_CAVE_BUSY;
        }
    }

    /* Step 1: Write cave bytes and verify byte-for-byte before touching the jump site. */
    if (!cave_matches && !vt_mem_write_verify(read_mem, write_mem, pid, cave_addr, cave_bytes, cave_len)) {
        if (!vt_mem_write_verify(read_mem, write_mem, pid, cave_addr, cave_orig, cave_len))
            return VT_HOOK_ROLLBACK_FAIL;
        return VT_HOOK_WRITE_FAIL;
    }

    /* Step 2: Patch jump site and verify; on failure, roll back both site and cave. */
    if (!vt_mem_write_verify(read_mem, write_mem, pid, site_addr, patch_bytes, site_len)) {
        int rb_ok = 1;
        if (!vt_mem_write_verify(read_mem, write_mem, pid, site_addr, orig_bytes, site_len))
            rb_ok = 0;
        if (!cave_matches && !vt_mem_write_verify(read_mem, write_mem, pid, cave_addr, cave_orig, cave_len))
            rb_ok = 0;
        return rb_ok ? VT_HOOK_WRITE_FAIL : VT_HOOK_ROLLBACK_FAIL;
    }
    return VT_HOOK_OK;
}

enum vt_hook_rc vt_restore_hook_site(vt_mem_read_fn read_mem, vt_mem_write_fn write_mem,
                                     uint32_t pid, uint64_t site_addr,
                                     const uint8_t *orig_bytes, const uint8_t *patch_bytes,
                                     uint32_t site_len) {
    uint8_t cur[32];
    if (!read_mem || !write_mem || site_len == 0u || site_len > sizeof(cur))
        return VT_HOOK_WRITE_FAIL;
    if (read_mem(pid, site_addr, cur, site_len) != 0)
        return VT_HOOK_WRITE_FAIL;
    if (memcmp(cur, orig_bytes, site_len) == 0)
        return VT_HOOK_ALREADY;
    if (memcmp(cur, patch_bytes, site_len) != 0)
        return VT_HOOK_MISMATCH;
    if (!vt_mem_write_verify(read_mem, write_mem, pid, site_addr, orig_bytes, site_len))
        return VT_HOOK_WRITE_FAIL;
    return VT_HOOK_OK;
}

static enum vt_hook_rc g_tc_hook_rc  = VT_HOOK_ALREADY;
static enum vt_hook_rc g_fov_hook_rc = VT_HOOK_ALREADY;
static enum vt_hook_rc g_asp_hook_rc = VT_HOOK_ALREADY;

static void install_timecycle_hook(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t pid = (uint32_t)st->game_pid;
    uint64_t base = st->game_base;
    uint8_t tc_orig[7], tc_patch[7], tc_cave[160];
    enum vt_hook_rc rc;
    if (!g_io.read_mem || !g_io.write_mem) return;
    vt_tc_build_hook(prof->vt_tc_hook_rva, prof->tc_cave_rva,
                     prof->vt_tc_shm_rva, prof->vt_tc_update_rva, prof->vt_tc_render_rva,
                     prof->vt_tc_var_count, prof->vt_tc_canary_rva,
                     tc_orig, tc_patch, tc_cave);
    if (g_io.write_mem(pid, base + prof->vt_tc_shm_rva, (const uint8_t *)&st->shm, sizeof(st->shm)) != 0) {
        g_tc_hook_rc = VT_HOOK_WRITE_FAIL;
        if (g_io.log_fn) g_io.log_fn("WARN", "vt: timecycle SHM write failed, skipping hook");
        return;
    }
    rc = vt_install_cave_hook(g_io.read_mem, g_io.write_mem, pid,
                              base + prof->tc_cave_rva, tc_cave, (uint32_t)sizeof(tc_cave),
                              base + prof->vt_tc_hook_rva, tc_orig, tc_patch, 7u);
    g_tc_hook_rc = rc;
    if (rc == VT_HOOK_OK) {
        if (g_io.log_fn) g_io.log_fn("OK", "vt: timecycle ReShade hook installed (0x%x)", prof->tc_cave_rva);
    } else if (rc == VT_HOOK_ALREADY) {
        push_shm_to_game(st);
    } else if (rc == VT_HOOK_MISMATCH) {
        if (g_io.log_fn) g_io.log_fn("WARN", "vt: timecycle hook bytes mismatch");
    } else if (rc == VT_HOOK_CAVE_BUSY) {
        if (g_io.log_fn) g_io.log_fn("WARN", "vt: timecycle cave 0x%x busy (another patch active), skipping", prof->tc_cave_rva);
    } else {
        if (g_io.log_fn) g_io.log_fn("WARN", "vt: timecycle hook install failed (rc=%d)", (int)rc);
    }
}

/* Lazy camera hooks (#95): leave eboot.bin 100% stock when FOV == 1.00x and Aspect == 16:9
 * so planar mirror reflections (and VI-Patch FOV/UW) are completely untouched at stock settings. */
static void sync_camera_hooks(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t pid = (uint32_t)st->game_pid;
    uint64_t base = st->game_base;
    int want_fov = (st->cam_shm.fov_scale != 0.0f);
    int want_asp = (st->cam_shm.aspect_scale != 0.0f);
    int fov_inst = 0, asp_inst = 0;
    uint8_t fov_orig[8], fov_patch[8], fov_cave[45];
    uint8_t asp_orig[8], asp_patch[8], asp_cave[28];
    if (!g_io.read_mem || !g_io.write_mem || !prof->has_camera_hooks) return;
    vt_camera_build_hooks(prof->vt_cam_fov_rva, prof->cam_fov_cave_rva,
                          prof->vt_cam_asp_rva, prof->cam_asp_cave_rva,
                          prof->vt_cam_shm_rva, prof->vt_cam_asp_stack_disp,
                          prof->vt_cam_fov_reg_modrm,
                          fov_orig, fov_patch, fov_cave,
                          asp_orig, asp_patch, asp_cave);
    if (want_fov) {
        enum vt_hook_rc rc = vt_install_cave_hook(
            g_io.read_mem, g_io.write_mem, pid,
            base + prof->cam_fov_cave_rva, fov_cave, (uint32_t)sizeof(fov_cave),
            base + prof->vt_cam_fov_rva, fov_orig, fov_patch, 8u);
        g_fov_hook_rc = rc;
        if (rc == VT_HOOK_OK) fov_inst = 1;
        else if (rc == VT_HOOK_CAVE_BUSY && g_io.log_fn)
            g_io.log_fn("WARN", "vt: camera FOV cave 0x%x busy, skipping", prof->cam_fov_cave_rva);
        else if (rc == VT_HOOK_MISMATCH && g_io.log_fn)
            g_io.log_fn("WARN", "vt: camera FOV site 0x%x bytes mismatch (another patch active), skipping", prof->vt_cam_fov_rva);
        else if (rc < VT_HOOK_CAVE_BUSY && g_io.log_fn)
            g_io.log_fn("WARN", "vt: camera FOV hook write/rollback error (rc=%d)", (int)rc);
    } else {
        enum vt_hook_rc rc = vt_restore_hook_site(
            g_io.read_mem, g_io.write_mem, pid,
            base + prof->vt_cam_fov_rva, fov_orig, fov_patch, 8u);
        if (rc == VT_HOOK_OK && g_io.log_fn)
            g_io.log_fn("INFO", "vt: camera FOV hook restored to stock");
        g_fov_hook_rc = VT_HOOK_ALREADY;
    }
    if (want_asp) {
        enum vt_hook_rc rc = vt_install_cave_hook(
            g_io.read_mem, g_io.write_mem, pid,
            base + prof->cam_asp_cave_rva, asp_cave, (uint32_t)sizeof(asp_cave),
            base + prof->vt_cam_asp_rva, asp_orig, asp_patch, 8u);
        g_asp_hook_rc = rc;
        if (rc == VT_HOOK_OK) asp_inst = 1;
        else if (rc == VT_HOOK_CAVE_BUSY && g_io.log_fn)
            g_io.log_fn("WARN", "vt: camera aspect cave 0x%x busy, skipping", prof->cam_asp_cave_rva);
        else if (rc == VT_HOOK_MISMATCH && g_io.log_fn)
            g_io.log_fn("WARN", "vt: camera aspect site 0x%x bytes mismatch (another patch active), skipping", prof->vt_cam_asp_rva);
        else if (rc < VT_HOOK_CAVE_BUSY && g_io.log_fn)
            g_io.log_fn("WARN", "vt: camera aspect hook write/rollback error (rc=%d)", (int)rc);
    } else {
        enum vt_hook_rc rc = vt_restore_hook_site(
            g_io.read_mem, g_io.write_mem, pid,
            base + prof->vt_cam_asp_rva, asp_orig, asp_patch, 8u);
        if (rc == VT_HOOK_OK && g_io.log_fn)
            g_io.log_fn("INFO", "vt: camera aspect hook restored to stock");
        g_asp_hook_rc = VT_HOOK_ALREADY;
    }
    if (g_io.log_fn && (fov_inst || asp_inst)) {
        g_io.log_fn("OK", "vt: camera hooks installed (%s%s%s)",
                    fov_inst ? "FOV" : "", (fov_inst && asp_inst) ? "/" : "", asp_inst ? "Aspect" : "");
    }
}

static float xom_effective_lod(const struct vt_state *st) {
    float base_lod = (st->cfg.lod_scale > 0u) ? ((float)st->cfg.lod_scale / 100.0f) : 1.0f;
    float eff = base_lod * st->auto_lod;
    if (eff < 0.50f) eff = 0.50f;
    if (eff > 1.00f) eff = 1.00f;
    return eff;
}

/* The limit of real frames this game gets now, for the live value and for the copy that ApplySettings takes. */
/* More than 30 real frames, chosen by the user (fg=0 with fps=60, or 120: "Libre"). in: it is in this game. */
static struct { uint32_t in, held, ms; unsigned long at, moved; uint64_t frames; } g_fps_try;
static uint32_t g_lag_fell = 0u;    /* the same for the new rules of the lag (fg_steady_bridge.h) */
static void lag_back(void);
static uint32_t g_fps_fell = 0u;    /* the last game with it ended badly: said until he chooses again */
static uint32_t xom_want_fps(const struct vt_state *st) {
    const uint32_t fps = st->cfg.fps ? st->cfg.fps : 60u;
    if (st->cfg.fg && !st->hz120_active)
        return 30u;                 /* 60 Hz screen: only 30 -> 60 is possible. What he had without generation stays in fps= for the shortcut */
    if (!st->cfg.fg && fps > 30u && !g_fps_try.in)
        return 30u;                 /* its mark first (fps_gate) */
    if (!st->cfg.fg || !st->xom_fg_active)
        return vt_xom_sanitize_fps(fps, st->hz120_active);
    return fps;
}

static void xom_apply_lod_now(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t pid, cur_lod_bits = 0u, want_lod_bits = 0u;
    float cur_lod = 0.0f, want_lod;
    int want_custom;

    if (!st->game_attached || !st->xom_mode || !g_io.read_mem || !g_io.write_mem)
        return;
    if (prof->g_lod_scale_rva == 0u)
        return;
    want_custom = (st->cfg.lod_scale > 0u || st->auto_lod < 0.999f);
    if (!want_custom && !g_xom_lod_owned)
        return;

    pid = (uint32_t)st->game_pid;
    if (g_io.read_mem(pid, st->game_base + prof->g_lod_scale_rva,
                      (uint8_t *)&cur_lod_bits, 4u) != 0)
        return;
    memcpy(&cur_lod, &cur_lod_bits, 4u);
    if (!(cur_lod >= 0.1f && cur_lod <= 4.0f))
        return;

    want_lod = want_custom ? xom_effective_lod(st) : 1.0f;
    memcpy(&want_lod_bits, &want_lod, 4u);
    if (cur_lod_bits != want_lod_bits) {
        if (g_io.write_mem(pid, st->game_base + prof->g_lod_scale_rva,
                           (const uint8_t *)&want_lod_bits, 4u) == 0) {
            g_xom_lod_owned = want_custom ? 1 : 0;
            if (g_io.log_fn && g_xom_last_logged_lod != want_lod_bits) {
                g_xom_last_logged_lod = want_lod_bits;
                g_io.log_fn("OK", "xom: applied data-only LOD scale %.2fx (base %u%%, auto %.2fx)",
                            (double)want_lod,
                            st->cfg.lod_scale ? st->cfg.lod_scale : 100u,
                            (double)st->auto_lod);
            }
        }
    } else if (!want_custom) {
        g_xom_lod_owned = 0;
    }
}

/* Safe XOM Data-Only keepalive (FW 14.xx retail without kstuff):
 * Touches ONLY verified rw- data globals (never .text or executable caves).
 * Re-applies FPS target, fwTimer 1.0x floor, Motion Blur (off), and LOD Scale when
 * the game resets them across loading screens or state transitions. */
static void xom_keepalive_tick(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t pid, want_fps, want_us, cur_us = 0u, cur_f = 0u;
    uint32_t floor_bits = 0x39aec33eu; /* 1/3000s (1.0x speed) */
    const uint8_t want_mb = XOM_BLUR;
    uint8_t cur_mb = 1u, applied = 0u, auto_lock = 0xffu;
    uint64_t base;

    if (!st->game_attached || !st->xom_mode || !g_io.read_mem || !g_io.write_mem)
        return;
    pid = (uint32_t)st->game_pid;
    base = st->game_base;

    if (g_io.read_mem(pid, base + prof->g_min_frame_sec_rva, (uint8_t *)&cur_f, 4u) == 0 &&
        cur_f != floor_bits) {
        g_io.write_mem(pid, base + prof->g_min_frame_sec_rva, (const uint8_t *)&floor_bits, 4u);
    }
    if (g_io.read_mem(pid, base + prof->g_target_frame_sec_rva, (uint8_t *)&cur_f, 4u) == 0 &&
        cur_f != floor_bits) {
        g_io.write_mem(pid, base + prof->g_target_frame_sec_rva, (const uint8_t *)&floor_bits, 4u);
    }

    if (g_io.read_mem(pid, base + prof->g_motion_blur_rva, &cur_mb, 1u) == 0 && cur_mb != want_mb)
        g_io.write_mem(pid, base + prof->g_motion_blur_rva, &want_mb, 1u);

    xom_apply_lod_now(st);

    want_fps = xom_want_fps(st);
    want_us = 1000000u / want_fps;
    if (g_io.read_mem(pid, base + prof->g_target_frametime_us_rva, (uint8_t *)&cur_us, 4u) == 0 &&
        cur_us != 0u && cur_us != want_us) {
        if (g_io.write_mem(pid, base + prof->g_target_frametime_us_rva,
                           (const uint8_t *)&want_us, 4u) == 0) {
            g_io.write_mem(pid, base + prof->g_requested_framelock_rva, &auto_lock, 1u);
            if (g_io.log_fn && g_xom_last_logged_us != want_us) {
                g_xom_last_logged_us = want_us;
                g_io.log_fn("OK", "xom: applied data-only FPS target %u (%u -> %u us)",
                            want_fps, cur_us, want_us);
            }
        }
    }

    if (g_io.read_mem(pid, base + prof->g_applied_framelock_rva, &applied, 1u) == 0) {
        st->xom_applied_lock = applied;
        if (g_io.log_fn && applied != g_xom_last_logged_lock && g_xom_last_logged_us != 0u) {
            g_xom_last_logged_lock = applied;
            g_io.log_fn("INFO", "xom: game g_applied_framelock=%u (target %u FPS)",
                        (unsigned)applied, want_fps);
        }
    }
}

#define XOM_SCAN_AFTER_MS 10000u

/* Read-only live FPS telemetry for XOM Data-Only mode:
 * Reads RAGE fwTimer's 28-byte system timer block in verified PH7 rw- .bss
 * (0x0e76ac80 on 01.000-01.002; auto-located via 7-field invariant on 01.003+).
 * Never touches .text or writes anything. */
struct vt_fw_sys_timer {
    uint32_t cur_time_ms;   /* +0x00: system time in ms */
    uint32_t frame_count;   /* +0x04: ++1 every frame (gameplay, menus, pause) */
    uint32_t prev_time_ms;  /* +0x08: previous frame's cur_time_ms */
    float    dt_sec;        /* +0x0c: frame dt in seconds */
    uint32_t dt_ms;         /* +0x10: trunc(dt_sec * 1000.0f) */
    float    inv_dt;        /* +0x14: 1.0f / dt_sec */
    float    frac_ms;       /* +0x18: fractional ms remainder [0.0f, 1.0f) */
};
_Static_assert(sizeof(struct vt_fw_sys_timer) == 28u, "vt_fw_sys_timer must be 28 bytes");

static int fw_sys_timer_plausible(const struct vt_fw_sys_timer *t) {
    float prod;
    uint32_t exp_ms, diff_ms;
    if (t->frame_count == 0u || t->cur_time_ms == 0u)
        return 0;
    if (!(t->dt_sec >= 0.002f && t->dt_sec <= 0.5f))
        return 0;
    if (!(t->inv_dt >= 2.0f && t->inv_dt <= 500.0f))
        return 0;
    prod = t->dt_sec * t->inv_dt;
    if (!(prod >= 0.999f && prod <= 1.001f))
        return 0;
    if (t->dt_ms > 505u)
        return 0;
    exp_ms = (uint32_t)(t->dt_sec * 1000.0f);
    if (t->dt_ms + 1u < exp_ms || t->dt_ms > exp_ms + 1u)
        return 0;
    diff_ms = t->cur_time_ms - t->prev_time_ms;
    if (diff_ms > 505u)
        return 0;
    if (diff_ms + 1u < t->dt_ms || diff_ms > t->dt_ms + 2u)
        return 0;
    if (!(t->frac_ms >= 0.0f && t->frac_ms < 1.001f))
        return 0;
    return 1;
}

static int xom_scan_fwtimer_range(uint32_t pid, uint64_t base,
                                  uint32_t lo, uint32_t hi,
                                  uint32_t *out_rva, struct vt_fw_sys_timer *out_t) {
    uint8_t buf[4096u + sizeof(struct vt_fw_sys_timer)];
    const uint32_t keep = (uint32_t)sizeof(struct vt_fw_sys_timer) - 4u;
    uint32_t cur = lo & ~3u, carry = 0u;
    if (hi <= cur || hi - cur < sizeof(struct vt_fw_sys_timer))
        return 0;
    while (cur < hi) {
        /* Never a read across two pages, one of which the game may not have yet (as in 2.4.4). */
        uint32_t end = (cur & ~0xfffu) + 0x1000u, rd = (end < hi ? end : hi) - cur;
        if (g_io.read_mem(pid, base + cur, buf + carry, rd) == 0) {
            uint32_t total = carry + rd, off;
            for (off = 0u; off + (uint32_t)sizeof(struct vt_fw_sys_timer) <= total; off += 4u) {
                struct vt_fw_sys_timer t;
                memcpy(&t, buf + off, sizeof(t));
                if (fw_sys_timer_plausible(&t)) {
                    *out_rva = cur - carry + off;
                    *out_t = t;
                    return 1;
                }
            }
            carry = total < keep ? total : keep;
            memmove(buf, buf + total - carry, carry);
        } else {
            carry = 0u;
        }
        cur += rd;
    }
    return 0;
}

static void xom_fps_tick(struct vt_state *st, unsigned long now) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t pid;
    uint64_t base;
    unsigned long dt;

    if (!st->game_attached || !st->xom_mode || !g_io.read_mem)
        return;
    if (now - g_last_fps_ms < 500u)
        return;
    dt = now - g_last_fps_ms;
    g_last_fps_ms = now;
    pid = (uint32_t)st->game_pid;
    base = st->game_base;

    /* 1. Already locked: single 4-byte atomic read of fwTimer::sm_uSystemFrameCount */
    if (g_xom_fwtimer_rva != 0u) {
        uint32_t fc = 0u;
        if (g_io.read_mem(pid, base + g_xom_fwtimer_rva + 4u, (uint8_t *)&fc, 4u) != 0)
            return;
        st->shm.frame_count = (uint64_t)fc;
        if (g_xom_last_fc != 0u && fc >= g_xom_last_fc && dt > 0u) {
            uint32_t dfc = fc - g_xom_last_fc;
            float fps = (float)dfc * 1000.0f / (float)dt;
            if (fps <= 240.0f)
                st->live_fps = fps;
            /* XOM Auto-FPS Dynamic LOD: only adjust while actively rendering (>= 10 FPS)
             * so PS5 Home/Media-Tile suspension never drags LOD down. */
            if ((st->cfg.auto_fps == 40u || st->cfg.auto_fps == 60u) && st->live_fps >= 10.0f) {
                uint32_t eff_tgt = st->cfg.auto_fps;
                if (st->cfg.fps > 0u && eff_tgt > st->cfg.fps)
                    eff_tgt = st->cfg.fps;
                float target = (float)eff_tgt;
                if (st->live_fps < target - 3.0f) {
                    g_high_streak = 0;
                    if (++g_low_streak >= 3 && st->auto_lod > 0.55f) {
                        st->auto_lod -= 0.05f;
                        if (st->auto_lod < 0.55f) st->auto_lod = 0.55f;
                        g_low_streak = 0;
                        xom_apply_lod_now(st);
                    }
                } else if (st->live_fps >= target - 0.5f) {
                    g_low_streak = 0;
                    if (++g_high_streak >= 8 && st->auto_lod < 1.00f) {
                        st->auto_lod += 0.05f;
                        if (st->auto_lod > 1.00f) st->auto_lod = 1.00f;
                        g_high_streak = 0;
                        xom_apply_lod_now(st);
                    }
                }
            } else if (st->cfg.auto_fps == 0u && st->auto_lod < 0.999f) {
                st->auto_lod = 1.00f;
                g_low_streak = 0;
                g_high_streak = 0;
                xom_apply_lod_now(st);
            }
        }
        g_xom_last_fc = fc;
        return;
    }

    /* 2. Verify pending candidate across two ticks to prove live frame_count progression */
    if (g_xom_cand_rva != 0u) {
        struct vt_fw_sys_timer t;
        if (g_io.read_mem(pid, base + g_xom_cand_rva, (uint8_t *)&t, sizeof(t)) == 0) {
            uint32_t dfc = t.frame_count - g_xom_cand_fc;
            uint32_t dms = t.cur_time_ms - g_xom_cand_ms;
            if (dfc >= 1u && dfc <= 300u && dms >= 50u && dms <= 5000u &&
                fw_sys_timer_plausible(&t)) {
                float fps = (dt > 0u) ? ((float)dfc * 1000.0f / (float)dt) : 0.0f;
                g_xom_fwtimer_rva = g_xom_cand_rva;
                g_xom_cand_rva = 0u;
                g_xom_last_fc = t.frame_count;
                st->shm.frame_count = (uint64_t)t.frame_count;
                if (fps > 0.0f && fps <= 240.0f)
                    st->live_fps = fps;
                if (g_io.log_fn)
                    g_io.log_fn("OK", "xom: live FPS counter locked @ fwTimer 0x%x (%.1f FPS)",
                                g_xom_fwtimer_rva, (double)st->live_fps);
                return;
            }
        }
        g_xom_cand_rva = 0u;
    }

    /* 3. Bounded read-only discovery (throttled to once per second until game renders) */
    if (g_xom_scan_ms != 0u && now - g_xom_scan_ms < 1000u)
        return;
    g_xom_scan_ms = now;

    if (prof->fwtimer_sys_rva != 0u) {
        struct vt_fw_sys_timer t;
        int in_bounds = (!g_xom_scan_bounds_set ||
                         (prof->fwtimer_sys_rva >= g_xom_scan_lo &&
                          prof->fwtimer_sys_rva + sizeof(t) <= g_xom_scan_hi));
        if (in_bounds &&
            g_io.read_mem(pid, base + prof->fwtimer_sys_rva, (uint8_t *)&t, sizeof(t)) == 0 &&
            fw_sys_timer_plausible(&t)) {
            g_xom_cand_rva = prof->fwtimer_sys_rva;
            g_xom_cand_fc  = t.frame_count;
            g_xom_cand_ms  = t.cur_time_ms;
            return;
        }
    }

    /* The address of this build is known and the game is only starting: nothing to search for yet, and no reading of
     * 128 KiB of memory it has not touched, again every second. */
    if (prof->fwtimer_sys_rva != 0u && now - g_xom_attach_ms < XOM_SCAN_AFTER_MS)
        return;

    if (prof->fwtimer_sys_hint_rva >= 0x10000u) {
        uint32_t lo, hi, tight_lo, tight_hi, hit_rva = 0u;
        struct vt_fw_sys_timer hit_t;
        if (g_xom_scan_bounds_set) {
            lo = g_xom_scan_lo;
            hi = g_xom_scan_hi;
        } else {
            lo = (prof->fwtimer_sys_hint_rva - 0x10000u) & ~0xfffu;
            hi = lo + 0x20000u;
        }
        if (hi <= lo || hi - lo < sizeof(struct vt_fw_sys_timer))
            return;
        tight_lo = (prof->fwtimer_sys_hint_rva > lo + 0x200u)
                       ? (prof->fwtimer_sys_hint_rva - 0x200u) : lo;
        tight_hi = (prof->fwtimer_sys_hint_rva + 0x200u < hi)
                       ? (prof->fwtimer_sys_hint_rva + 0x200u) : hi;
        if (xom_scan_fwtimer_range(pid, base, tight_lo, tight_hi, &hit_rva, &hit_t) ||
            xom_scan_fwtimer_range(pid, base, lo, hi, &hit_rva, &hit_t)) {
            g_xom_cand_rva = hit_rva;
            g_xom_cand_fc  = hit_t.frame_count;
            g_xom_cand_ms  = hit_t.cur_time_ms;
        }
    }
}

/* Safe XOM live CSettingsManager graphics tweaks (rw- heap struct + manager+0x22f0 trigger).
 * Verified identical field offsets across 01.000-01.002 and 01.003.001 via patch_data.h:
 *   +0x0c64 uint32 DirectionalShadowQuality (0..3)
 *   +0x0c68 uint32 FsrQuality (0..4; PS5 Pro PSSR scale: 4=50%, 3=59%, 2=67%, 1=77%)
 *   +0x0c6c uint32 GlobalIlluminationQuality (0..3, PS5 Pro Half-Res RT)
 *   +0x0c88 uint32 ReflectionQuality (0=128px, 1..3=256px)
 *   +0x0cbc uint32 BvhQuality (0..3)
 *   +0x0ce8 float  LodScale
 *   +0x0d30 uint8  MotionBlur
 *   +0x0d54 uint8  RtLODLightShadows (0..1)
 *   +0x0d55 uint8  RtDynamicShadows (0..1)
 *   +0x0d70 uint32 ShadowSoftShadows (0..3)
 *   +0x0da4 uint32 VolumetricsLightingQuality (0..3)
 *   +0x0da8 uint32 VolumetricsRaymarchQuality (0..3)
 *   +0x0e10 uint32 OutputWidth  (3840/2560/1920)
 *   +0x0e14 uint32 OutputHeight (2160/1440/1080)
 *   +0x0e1c uint32 TargetFPS    (30..120)
 *   +0x22f0 uint8  reapply flag (write 1 when +0x22f3 busy == 0) */
#define XOM_GFX_WIN_BASE     0x0c58u
#define XOM_GFX_WIN_SIZE     0x01c8u
#define XOM_GFX_OFF_SHAD     0x0c64u
#define XOM_GFX_OFF_FSR      0x0c68u
#define XOM_GFX_OFF_GI       0x0c6cu
#define XOM_GFX_OFF_REFL     0x0c88u
#define XOM_GFX_OFF_BVH      0x0cbcu
#define XOM_GFX_OFF_LOD      0x0ce8u
#define XOM_GFX_OFF_MB       0x0d30u
#define XOM_GFX_OFF_RT_LOD   0x0d54u
#define XOM_GFX_OFF_RT_SHAD  0x0d55u
#define XOM_GFX_OFF_SOFT     0x0d70u
#define XOM_GFX_OFF_VOL_L    0x0da4u
#define XOM_GFX_OFF_VOL_R    0x0da8u
#define XOM_GFX_OFF_OUT_W    0x0e10u
#define XOM_GFX_OFF_OUT_H    0x0e14u
#define XOM_GFX_OFF_FPS      0x0e1cu
#define XOM_GFX_OFF_REAPPLY  0x22f0u
#define XOM_GFX_OFF_BUSY     0x22f3u

/* ApplySettings(mgr, &mgr->m_PendingSettings, 0) copies the pending settings (+0xea8) over the applied ones (+0x808)
 * and then sets everything up. What is written to the applied copy is gone at that moment, without a word: up to
 * 2.4.3b it went there. The fields lie at the same place in both copies, this much apart. */
#define XOM_GFX_PENDING      0x06a0u

/* All 108 graphics settings of the game as it starts, once per game, as they lie in its applied copy: four lines of the log that
 * tools/lee_ajustes.py puts names to. Only reading. */
#define XOM_GFX_ALL      0x0c34u        /* Hdr .. */
#define XOM_GFX_ALL_LEN  0x01b4u        /* .. ManualMipBias */
static void xom_gfx_write_down(uint32_t pid, uint64_t mgr) {
    uint8_t b[XOM_GFX_ALL_LEN];
    char t[2u * 112u + 1u];
    if (!g_io.log_fn || g_io.read_mem(pid, mgr + XOM_GFX_ALL, b, sizeof(b)) != 0) return;
    for (uint32_t at = 0u; at < sizeof(b); at += 112u) {
        uint32_t n = sizeof(b) - at < 112u ? (uint32_t)sizeof(b) - at : 112u;
        for (uint32_t i = 0u; i < n; i++) snprintf(t + 2u * i, 3u, "%02x", b[at + i]);
        g_io.log_fn("INFO", "xom: all settings +0x%x %s", XOM_GFX_ALL + at, t);
    }
}

static int xom_ptr_safe(uint64_t p, uint64_t base, uint32_t text_max_rva) {
    if (p < 0x100000ull || p >= 0x0000800000000000ull || (p & 7ull) != 0ull)
        return 0;
    if (p >= base && p < base + (uint64_t)text_max_rva + 0x10000ull)
        return 0; /* never dereference into execute-only .text */
    return 1;
}

static uint32_t rd_u32_off(const uint8_t *win, uint32_t field_off) {
    uint32_t v = 0u;
    memcpy(&v, win + (field_off - XOM_GFX_WIN_BASE), 4u);
    return v;
}

/* One copy of the settings: `at` = mgr for the applied ones, mgr + g_xom_gfx_pending for the pending ones.
 * 0 unless every known field has a value that the game could have put there. */
static int xom_gfx_read(uint32_t pid, uint64_t at, struct xom_gfx_stock *v, uint32_t wh[2]) {
    uint8_t win[XOM_GFX_WIN_SIZE];
    memset(win, 0xa5, sizeof(win));
    if (g_io.read_mem(pid, at + XOM_GFX_WIN_BASE, win, (uint32_t)sizeof(win)) != 0)
        return 0;
    wh[0] = rd_u32_off(win, XOM_GFX_OFF_OUT_W);
    wh[1] = rd_u32_off(win, XOM_GFX_OFF_OUT_H);
    if (!((wh[0] == 3840u && wh[1] == 2160u) ||
          (wh[0] == 2560u && wh[1] == 1440u) ||
          (wh[0] == 1920u && wh[1] == 1080u)))
        return 0;
    v->fps   = rd_u32_off(win, XOM_GFX_OFF_FPS);
    memcpy(&v->lod, win + (XOM_GFX_OFF_LOD - XOM_GFX_WIN_BASE), 4u);
    v->shad  = rd_u32_off(win, XOM_GFX_OFF_SHAD);
    v->fsr   = rd_u32_off(win, XOM_GFX_OFF_FSR);
    v->gi    = rd_u32_off(win, XOM_GFX_OFF_GI);
    v->refl  = rd_u32_off(win, XOM_GFX_OFF_REFL);
    v->bvh   = rd_u32_off(win, XOM_GFX_OFF_BVH);
    v->soft  = rd_u32_off(win, XOM_GFX_OFF_SOFT);
    v->vol_l = rd_u32_off(win, XOM_GFX_OFF_VOL_L);
    v->vol_r = rd_u32_off(win, XOM_GFX_OFF_VOL_R);
    v->mb          = win[XOM_GFX_OFF_MB - XOM_GFX_WIN_BASE];
    v->rt_lod_shad = win[XOM_GFX_OFF_RT_LOD - XOM_GFX_WIN_BASE];
    v->rt_shad     = win[XOM_GFX_OFF_RT_SHAD - XOM_GFX_WIN_BASE];
    return v->fps >= 30u && v->fps <= 120u && v->lod >= 0.40f && v->lod <= 2.0f &&
           v->shad <= 3u && v->fsr <= 4u && v->gi <= 3u && v->refl <= 3u && v->bvh <= 3u && v->soft <= 3u &&
           v->vol_l <= 3u && v->vol_r <= 3u && v->mb <= 1u && v->rt_lod_shad <= 1u && v->rt_shad <= 1u;
}

/* Where the pending copy is: known, or close by if the game changed. 0 = nothing there looks like one, and then
 * nothing is written. */
static uint32_t xom_gfx_find_pending(uint32_t pid, uint64_t mgr, const uint32_t wh[2]) {
    struct xom_gfx_stock v;
    uint32_t d, w[2];
    if (xom_gfx_read(pid, mgr + XOM_GFX_PENDING, &v, w) && w[0] == wh[0] && w[1] == wh[1])
        return XOM_GFX_PENDING;
    for (d = 0x0600u; d <= 0x0800u; d += 8u)
        if (d != XOM_GFX_PENDING && xom_gfx_read(pid, mgr + d, &v, w) && w[0] == wh[0] && w[1] == wh[1])
            return d;
    return 0u;
}

/* A pointer found by searching can lead anywhere: that one is only followed into ordinary memory of the game. The one at
 * the known address always is; frame generation waits for it, so nothing new may stand in its way. */
static int xom_validate_gfx_mgr(uint32_t pid, uint64_t base, uint64_t p1, int searched,
                                uint64_t *out_mgr, struct xom_gfx_stock *out_stock) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t mgr = 0xa5a5a5a5a5a5a5a5ull;
    struct xom_gfx_stock v;
    uint32_t wh[2];
    uint8_t flags[4];

    if (!xom_ptr_safe(p1, base, prof->text_max_rva) || (searched && g_io.is_rw_va && !g_io.is_rw_va(pid, p1, 16u)))
        return 0;
    if (g_io.read_mem(pid, p1 + 8u, (uint8_t *)&mgr, 8u) != 0 ||
        !xom_ptr_safe(mgr, base, prof->text_max_rva))
        return 0;
    if (searched && g_io.is_rw_va && !g_io.is_rw_va(pid, mgr + XOM_GFX_WIN_BASE, XOM_GFX_OFF_BUSY + 1u - XOM_GFX_WIN_BASE))
        return 0;
    if (!xom_gfx_read(pid, mgr, &v, wh))
        return 0;

    memset(flags, 0xa5, sizeof(flags));
    if (g_io.read_mem(pid, mgr + XOM_GFX_OFF_REAPPLY, flags, sizeof(flags)) != 0)
        return 0;
    if (flags[0] > 1u || flags[3] > 1u)
        return 0;

    if (out_mgr) *out_mgr = mgr;
    if (out_stock) *out_stock = v;
    return 1;
}

static uint32_t xom_pro_fsr_tier(uint32_t res_pct, uint32_t stock_fsr) {
    if (res_pct == 0u) return stock_fsr;
    if (res_pct <= 54u) return 4u; /* 50% (1920x1080 -> PSSR 4K) */
    if (res_pct <= 62u) return 3u; /* 58.8% (2240x1260 -> PSSR 4K) */
    return 2u;                     /* 66.7% (2560x1440 -> PSSR 4K; safe stock Pro VRAM ceiling) */
}

static int xom_scan_gfx_mgr_range(uint32_t pid, uint64_t base, uint32_t lo, uint32_t hi,
                                  uint32_t *out_rva, uint64_t *out_mgr,
                                  struct xom_gfx_stock *out_stock) {
    uint64_t qbuf[128]; /* 1024 B chunks */
    uint32_t cur = lo & ~7u;
    if (hi <= cur || hi - cur < 8u)
        return 0;
    while (cur < hi && hi - cur >= 8u) {
        uint32_t end = (cur & ~0x3ffu) + 0x400u;    /* never across two pages */
        uint32_t rd = ((end < hi ? end : hi) - cur) & ~7u;
        if (rd < 8u)
            break;
        memset(qbuf, 0, rd);
        if (g_io.read_mem(pid, base + cur, (uint8_t *)qbuf, rd) == 0) {
            uint32_t i, n = rd / 8u;
            for (i = 0u; i < n; i++) {
                if (xom_validate_gfx_mgr(pid, base, qbuf[i], 1, out_mgr, out_stock)) {
                    *out_rva = cur + i * 8u;
                    return 1;
                }
            }
        }
        cur += rd;
    }
    return 0;
}

/* Saved, and not one of those the user still has to be asked about (low_ask). */
static uint32_t xom_gfx_low(const struct vt_config *c, uint32_t ask) {
    return ((c->low_shadows ? VT_LOW_SHADOWS : 0u) | (c->low_reflections ? VT_LOW_REFL : 0u) | (c->low_volumetric ? VT_LOW_VOL : 0u) |
            (c->low_bvh ? VT_LOW_BVH : 0u) | (g_st.is_pro && c->pro_rt_half ? VT_LOW_RT_HALF : 0u)) & ~ask;
}

static int xom_gfx_any_requested(const struct vt_state *st) {
    return xom_gfx_low(&st->cfg, st->cfg.low_ask) != 0u || (st->is_pro && st->cfg.res_pct != 0u);
}
/* Past the boot logos, manager found and, with FrameGen running, 3D frames being drawn: not a loading screen. */
static int xom_gfx_ready(const struct vt_state *st) {
    return st->shm.frame_count >= 450ull && g_xom_gfx_mgr_va != 0ull && (!st->xom_fg_active || g_xom_drawing);
}
/* Graphics settings saved but not in the game, or the original ones not back in it yet: they are not applied while
 * the game loads (#132), and the game may put its own back. */
static int xom_gfx_waiting(const struct vt_state *st) {
    return st->game_attached && st->xom_mode && !g_xom_gfx_applied && (xom_gfx_any_requested(st) || g_xom_gfx_owned);
}

/* What waits goes in by itself when he plays (xom_auto_tick). Not on a PS5 Pro: there the same list holds the resolution, and nobody has
 * tried it. And only with frame generation in the game, or on its way there: without it nobody tells what is drawn. The same for the
 * settings of the game: what is not found within two minutes keeps nobody else waiting. */
#define XOM_AUTO_GOOD_MS  20000u
#define XOM_AUTO_MOST     4u                        /* times in one game: no tug of war with it */
#define XOM_AUTO_SOON_MS  1500u                     /* changed by hand in a menu: so much of the world, looked at every half second */
#define XOM_AWAY_MS       2000u                     /* a menu shows 60 frames a second and never stops; the load of 28 December stood still for a second */
#define XOM_AWAY_FPS      40u                       /*   three times and showed 30 at the beginning */
#define XOM_STALE_MOST    20u                       /* looks, a second apart */
static int xom_auto_wants(const struct vt_state *st) {
    const int soon = now_ms() - g_xom_attach_ms < 120000u;
    return !st->is_pro && (st->xom_fg_active || (st->cfg.fg && soon)) && (g_xom_gfx_mgr_va != 0ull || soon) && st->cfg.low_auto != 2u &&
           !g_xom_gfx_refused && g_xom_auto_n < XOM_AUTO_MOST && xom_gfx_waiting(st);
}
static void gain_reset(void);
static void gain_lost(void);
static void xom_auto_reset(void) {
    gain_reset();
    g_xom_gfx_gone = g_xom_blur_n = g_xom_blur_bad = g_xom_auto_n = 0u;
    g_xom_blur_src = 0xffu;
    g_xom_blur_ours = g_xom_auto_hand = g_xom_auto_played = g_xom_auto_calm = 0;
    g_xom_away_ms = g_xom_stale_ms = 0;
    g_xom_gfx_stale = 0u;
    g_xom_auto_since = g_xom_auto_ms = g_xom_auto_look = 0;
}

/* Not now: a loading screen may come in between. The page shows it as waiting. */
static void xom_gfx_ask_again(void) {
    if (g_xom_gfx_dirty)
        g_xom_gfx_dirty = g_xom_gfx_applied = 0;
}

/* Is the manager still where it was found, with settings that are possible ones? Asked before anything is written there. */
static int xom_gfx_there(uint32_t pid, uint64_t base, struct xom_gfx_stock *live, uint32_t wh[2]) {
    const uint32_t text_max = vt_profile_get()->text_max_rva;
    uint64_t p1 = 0ull, mgr = 0ull;
    return g_xom_gfx_ptr_rva != 0u && g_io.read_mem(pid, base + g_xom_gfx_ptr_rva, (uint8_t *)&p1, 8u) == 0 &&
           xom_ptr_safe(p1, base, text_max) && g_io.read_mem(pid, p1 + 8u, (uint8_t *)&mgr, 8u) == 0 &&
           mgr != 0ull && mgr == g_xom_gfx_mgr_va && xom_gfx_read(pid, mgr, live, wh);
}

/* What the game should have now: its own values, except those the user lowered. `ask`: those that do not count yet. */
static void xom_gfx_want(const struct vt_state *st, uint32_t ask, struct xom_gfx_stock *w) {
    const struct vt_config *c = &st->cfg;
    const uint32_t low = xom_gfx_low(c, ask);
    *w = g_xom_gfx_stock;
    if (low & VT_LOW_SHADOWS) {
        if (c->low_shadows != VT_SHADOWS_NO_RT) w->shad = 1u;       /* 4: those of the sun stay as they are, only the traced ones go */
        if (c->low_shadows == 2u || c->low_shadows == 3u) w->soft = 0u;
        if (c->low_shadows >= 3u) w->rt_shad = w->rt_lod_shad = 0u;
    }
    if (low & VT_LOW_REFL)    w->refl = 0u;
    if (low & VT_LOW_VOL)     w->vol_l = w->vol_r = 0u;
    if (low & VT_LOW_BVH)     w->bvh = 0u;
    if (low & VT_LOW_RT_HALF) w->gi = 0u;
    if (st->is_pro && g_xom_res_live) w->fsr = xom_pro_fsr_tier(c->res_pct, g_xom_gfx_stock.fsr);
    /* These three also live in globals that the keepalive looks after; ApplySettings sets those from this copy. */
    w->fps = xom_want_fps(st);
    w->mb  = XOM_BLUR;
    if (c->lod_scale > 0u || st->auto_lod < 0.999f) w->lod = xom_effective_lod(st);
}

/* Its own values can change while ours are in force (the game's menu). What the game has now is its own, except what we
 * may have put there: that never becomes the original one. */
#define XOM_GFX_EACH(X) X(shad) X(soft) X(rt_shad) X(rt_lod_shad) X(refl) X(vol_l) X(vol_r) X(bvh) X(gi) X(fsr)
static void xom_gfx_learn(const struct xom_gfx_stock *now) {
#define X(f) if (!((g_xom_gfx_ours.f >> now->f) & 1u)) g_xom_gfx_stock.f = now->f;
    XOM_GFX_EACH(X)
#undef X
}
static void xom_gfx_asked(const struct xom_gfx_stock *w) {
#define X(f) if (w->f != g_xom_gfx_stock.f) g_xom_gfx_ours.f |= (uint8_t)(1u << w->f);
    XOM_GFX_EACH(X)
#undef X
}

enum { XOM_GFX_SHADOWS = VT_LOW_SHADOWS, XOM_GFX_REFL = VT_LOW_REFL, XOM_GFX_VOL = VT_LOW_VOL, XOM_GFX_BVH = VT_LOW_BVH,
       XOM_GFX_RT_HALF = VT_LOW_RT_HALF, XOM_GFX_RES = 32u };

/* Which of the graphics settings differ. */
static uint32_t xom_gfx_diff(const struct xom_gfx_stock *a, const struct xom_gfx_stock *b) {
    return (a->shad != b->shad || a->soft != b->soft || a->rt_shad != b->rt_shad || a->rt_lod_shad != b->rt_lod_shad ? XOM_GFX_SHADOWS : 0u) |
           (a->refl != b->refl ? XOM_GFX_REFL : 0u) |
           (a->vol_l != b->vol_l || a->vol_r != b->vol_r ? XOM_GFX_VOL : 0u) |
           (a->bvh != b->bvh ? XOM_GFX_BVH : 0u) |
           (a->gi != b->gi ? XOM_GFX_RT_HALF : 0u) |
           (a->fsr != b->fsr ? XOM_GFX_RES : 0u);
}

static const char *xom_gfx_text(const struct xom_gfx_stock *v, char *buf, size_t cap) {
    snprintf(buf, cap, "shad=%u soft=%u rt=%u/%u refl=%u vol=%u/%u bvh=%u gi=%u fsr=%u lod=%.2f mb=%u fps=%u",
             v->shad, v->soft, (unsigned)v->rt_shad, (unsigned)v->rt_lod_shad, v->refl, v->vol_l, v->vol_r,
             v->bvh, v->gi, v->fsr, (double)v->lod, (unsigned)v->mb, v->fps);
    return buf;
}

/* Reads back what the game says it uses, and tells the user when it is not what was asked. Never applies anything by
 * itself: a loading screen is no moment for that (#132), and only the user knows. */
static void xom_gfx_check(struct vt_state *st, uint32_t pid, uint64_t base) {
    struct xom_gfx_stock want, now;
    char a[160], b[160];
    uint32_t wh[2];
    int same;

    if (g_xom_gfx_verify) {
        uint8_t flags[4];
        g_xom_gfx_verify++;
        if (g_io.read_mem(pid, g_xom_gfx_mgr_va + XOM_GFX_OFF_REAPPLY, flags, sizeof(flags)) != 0)
            return;
        if (flags[0] != 0u || flags[3] != 0u) {     /* not taken yet, or at it */
            if (g_xom_gfx_verify == 41u && g_io.log_fn)
                g_io.log_fn("WARN", "xom: settings asked 10 s ago and the game has not taken them yet (flag %u, busy %u)",
                            (unsigned)flags[0], (unsigned)flags[3]);
            return;
        }
    } else if (++g_xom_gfx_look % 8u != 0u) {
        return;                                     /* every 2 s */
    }
    if (!xom_gfx_there(pid, base, &now, wh)) {
        if (++g_xom_gfx_gone >= 3u) {               /* somewhere else by now: what was read there says nothing any more */
            g_xom_gfx_gone = g_xom_gfx_ptr_rva = g_xom_gfx_verify = 0u;
            g_xom_gfx_mgr_va = 0ull;
            g_xom_gfx_now_ok = g_xom_gfx_applied = 0;
            g_xom_blur_src = 0xffu;
        }
        return;
    }
    g_xom_gfx_gone = 0u;
    g_xom_gfx_now = now;
    g_xom_gfx_now_ok = 1;
    if (!g_xom_gfx_touched) {
        const uint8_t mb = g_xom_blur_ours ? g_xom_gfx_stock.mb : now.mb;
        g_xom_gfx_stock = now;                      /* its own, also if it changed them after starting */
        g_xom_gfx_stock.mb = mb;
    } else if (!g_xom_gfx_verify) {
        const struct xom_gfx_stock was = g_xom_gfx_stock;
        xom_gfx_learn(&now);
        /* Neither the game's own value nor one of ours: he chose it in the game's menu. That stays until he says otherwise on the page. */
        if (xom_gfx_diff(&was, &g_xom_gfx_stock) & xom_gfx_low(&st->cfg, 0u))
            g_xom_auto_n = XOM_AUTO_MOST;
    }
    g_xom_gfx_owned = g_xom_gfx_touched && xom_gfx_diff(&now, &g_xom_gfx_stock) != 0u;
    xom_gfx_want(st, st->cfg.low_ask, &want);
    same = xom_gfx_diff(&want, &now) == 0u;
    if (same) {
        /* A resolution saved for a PS5 Pro is not part of `want` until the user asks for it in this game. */
        int all = !(st->is_pro && st->cfg.res_pct != 0u && !g_xom_res_live);
        if ((g_xom_gfx_verify || (!g_xom_gfx_applied && all && xom_gfx_any_requested(st) && g_xom_gfx_lost <= 8u)) && g_io.log_fn)
            g_io.log_fn("OK", "xom: settings in force, read back from the game: %s | its own: %s",
                        xom_gfx_text(&now, a, sizeof(a)), xom_gfx_text(&g_xom_gfx_stock, b, sizeof(b)));
        if (g_xom_gfx_verify || all)
            g_xom_gfx_applied = 1;
        g_xom_gfx_verify = g_xom_gfx_miss = 0u;
        g_xom_gfx_refused = 0;
        return;
    }
    if (!g_xom_gfx_applied)                         /* changed meanwhile, and known to be waiting */
        g_xom_gfx_verify = 0u;
    if (!g_xom_gfx_applied || g_xom_gfx_dirty || ++g_xom_gfx_miss < (g_xom_gfx_verify ? 8u : 2u))
        return;                                     /* it may be in the middle of it */
    if (g_io.log_fn && (g_xom_gfx_verify || ++g_xom_gfx_lost <= 8u))
        g_io.log_fn("WARN", "xom: settings NOT in force%s: the game has %s | asked: %s",
                    g_xom_gfx_verify ? " after applying them" : " any more, the game changed them",
                    xom_gfx_text(&now, a, sizeof(a)), xom_gfx_text(&want, b, sizeof(b)));
    g_xom_gfx_refused = g_xom_gfx_verify != 0u;
    gain_lost();
    g_xom_gfx_verify = g_xom_gfx_miss = 0u;
    g_xom_gfx_applied = 0;
}

/* 1 = the pending copy now holds `w`, read back. Nothing of it is active before the game is told to apply it. */
static int xom_gfx_write_pending(uint32_t pid, uint64_t mgr, const struct xom_gfx_stock *w, int is_pro) {
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    const uint64_t at = mgr + g_xom_gfx_pending;
    struct xom_gfx_stock v;
    uint32_t wh[2];
    int bad = 0;                    /* after the first write that fails, no other is tried */
    bad = bad || wr(pid, at + XOM_GFX_OFF_SHAD,    (const uint8_t *)&w->shad, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_SOFT,    (const uint8_t *)&w->soft, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_RT_LOD,  &w->rt_lod_shad, 1u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_RT_SHAD, &w->rt_shad, 1u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_REFL,    (const uint8_t *)&w->refl, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_VOL_L,   (const uint8_t *)&w->vol_l, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_VOL_R,   (const uint8_t *)&w->vol_r, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_BVH,     (const uint8_t *)&w->bvh, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_GI,      (const uint8_t *)&w->gi, 4u) != 0;
    if (is_pro)
        bad = bad || wr(pid, at + XOM_GFX_OFF_FSR, (const uint8_t *)&w->fsr, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_FPS,     (const uint8_t *)&w->fps, 4u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_MB,      &w->mb, 1u) != 0;
    bad = bad || wr(pid, at + XOM_GFX_OFF_LOD,     (const uint8_t *)&w->lod, 4u) != 0;
    return !bad && xom_gfx_read(pid, at, &v, wh) && !(xom_gfx_diff(&v, w) & ~(is_pro ? 0u : (uint32_t)XOM_GFX_RES)) &&
           v.fps == w->fps && v.mb == w->mb && v.lod == w->lod;
}

/* ApplySettings takes over the whole pending copy, not only what we write into it. An old one there would put other settings of the game back. So both
 * have to be alike in every byte that is not ours, but for a word and a text that the game itself leaves different (found by ps5-fgng, GPL-3.0). */
#define XOM_GFX_COPY   0x0808u                      /* the applied one begins here, */
#define XOM_GFX_ALIKE  0x0010u                      /*   and from here on they are compared */
static uint32_t xom_gfx_unlike(uint32_t pid, uint64_t mgr, char *say, size_t cap) {      /* bytes that differ, ~0 = could not be read */
    static const struct { uint16_t at, n; } OURS[] = {
        { XOM_GFX_OFF_SHAD, 4 }, { XOM_GFX_OFF_SOFT, 4 }, { XOM_GFX_OFF_RT_LOD, 1 }, { XOM_GFX_OFF_RT_SHAD, 1 }, { XOM_GFX_OFF_REFL, 4 }, { XOM_GFX_OFF_VOL_L, 4 }, { XOM_GFX_OFF_VOL_R, 4 },
        { XOM_GFX_OFF_BVH, 4 }, { XOM_GFX_OFF_GI, 4 }, { XOM_GFX_OFF_FPS, 4 }, { XOM_GFX_OFF_MB, 1 }, { XOM_GFX_OFF_LOD, 4 }, { XOM_GFX_COPY + 0x1cu, 4 }, { XOM_GFX_COPY + 0x620u, 16 } };
    static uint8_t a[XOM_GFX_PENDING], b[XOM_GFX_PENDING];
    const uint32_t len = g_xom_gfx_pending < XOM_GFX_PENDING ? g_xom_gfx_pending : XOM_GFX_PENDING;
    uint32_t i, k, bad = 0u, told = 0u;
    size_t at = 0u;
    if (cap) say[0] = '\0';
    if (g_io.is_rw_va && !g_io.is_rw_va(pid, mgr + XOM_GFX_COPY, g_xom_gfx_pending + len)) return ~0u;
    for (i = 0u; i < len; i += k) {         /* in pieces, as every other read here */
        k = len - i < 512u ? len - i : 512u;
        if (g_io.read_mem(pid, mgr + XOM_GFX_COPY + i, a + i, k) != 0 || g_io.read_mem(pid, mgr + XOM_GFX_COPY + g_xom_gfx_pending + i, b + i, k) != 0) return ~0u;
    }
    for (i = XOM_GFX_ALIKE; i < len; i++) {
        if (a[i] == b[i]) continue;
        for (k = 0u; k < sizeof(OURS) / sizeof(OURS[0]) && XOM_GFX_COPY + i - OURS[k].at >= OURS[k].n; k++) { }
        if (k < sizeof(OURS) / sizeof(OURS[0]) || (g_st.is_pro && XOM_GFX_COPY + i - XOM_GFX_OFF_FSR < 4u)) continue;
        bad++;
        if (told++ < 8u && at < cap) { int n = snprintf(say + at, cap - at, " +0x%x %02x/%02x", XOM_GFX_COPY + i, a[i], b[i]); at += n > 0 ? (size_t)n : 0u; }
    }
    return bad;
}
static int xom_gfx_old(uint32_t pid, uint64_t mgr, unsigned long now) {     /* 1 = not into this one. After XOM_STALE_MOST looks the user has to ask again */
    char t[160];
    const uint32_t n = xom_gfx_unlike(pid, mgr, t, sizeof(t));
    if (!n) { g_xom_gfx_stale = 0u; return 0; }
    if (!g_xom_gfx_stale++ && g_io.log_fn)
        g_io.log_fn("WARN", "xom: settings not applied: %s%s", n == ~0u ? "the two copies of the game could not be read" :
                    "the game has others pending that would go in too, applied/pending at", n == ~0u ? "" : t);
    g_xom_stale_ms = now;
    g_xom_gfx_refused = g_xom_gfx_stale > XOM_STALE_MOST;
    return 1;
}

/* The game copies the motion blur from its settings to the global of the keepalive in every frame, so a 0 that is written there lasts one frame. (27 December: on in 1757
 * of 1884 looks, and never again once it was off in the settings.) So it goes where the game takes it from, one byte in the applied copy, and in the pending one so that
 * the game does not bring its own back the next time it applies them. That is not an ApplySettings: it is right while the game loads as well, and it does not touch the
 * settings that wait for the user. */
static void xom_blur_tick(uint32_t pid, uint64_t base) {
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    const uint8_t want = XOM_BLUR;
    const uint64_t at = g_xom_gfx_mgr_va + XOM_GFX_OFF_MB;
    struct xom_gfx_stock live;
    uint8_t cur = 0xffu, next = 0xffu, flags[4] = { 1u, 1u, 1u, 1u };
    uint32_t wh[2];
    g_xom_blur_src = 0xffu;
    if (g_io.read_mem(pid, at, &cur, 1u) != 0 || cur > 1u)
        return;
    g_xom_blur_src = cur;
    if (g_xom_gfx_pending && (g_io.read_mem(pid, at + g_xom_gfx_pending, &next, 1u) != 0 || next > 1u))
        return;
    if (cur == want && (!g_xom_gfx_pending || next == want)) {
        g_xom_blur_ours = 1;
        g_xom_blur_bad = 0u;
        return;
    }
    if (g_xom_blur_bad >= 4u || g_xom_gfx_verify || g_io.read_mem(pid, g_xom_gfx_mgr_va + XOM_GFX_OFF_REAPPLY, flags, sizeof(flags)) != 0 ||
        flags[0] || flags[3] || !xom_gfx_there(pid, base, &live, wh))
        return;                                     /* being applied right now: afterwards */
    if ((g_xom_gfx_pending && wr(pid, at + g_xom_gfx_pending, &want, 1u) != 0) || wr(pid, at, &want, 1u) != 0 ||
        g_io.read_mem(pid, at, &cur, 1u) != 0 || cur != want) {
        if (++g_xom_blur_bad == 4u && g_io.log_fn)
            g_io.log_fn("WARN", "xom: motion blur stays as the game has it: its memory did not take the change");
        return;
    }
    g_xom_blur_src = cur;
    g_xom_blur_ours = 1;
    g_xom_blur_bad = 0u;
    if (++g_xom_blur_n <= 8u && g_io.log_fn)
        g_io.log_fn("OK", "xom: motion blur off in the settings that the game reads in every frame%s", g_xom_blur_n > 1u ? ", again" : "");
}

#include "vt_gain_bridge.h"

static void xom_gfx_tick(struct vt_state *st, unsigned long now) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t pid;
    uint64_t base;

    if (!st->game_attached || !st->xom_mode || !g_io.read_mem || !g_io.write_mem)
        return;
    /* CRITICAL boot guard: CSettingsManager is allocated ~0.8s into boot BEFORE
     * the renderer / swapchain / PSSR subsystems exist. Triggering ApplySettings
     * early dereferences NULL (+0x13 SIGSEGV) on startup. Wait until fwTimer is
     * locked and the game has rendered >= 180 real frames (~4-6 s) first so both
     * stock snapshotting and live ApplySettings happen after full engine init. */
    if (g_xom_fwtimer_rva == 0u || st->shm.frame_count < 180ull) {
        xom_gfx_ask_again();
        return;
    }
    pid = (uint32_t)st->game_pid;
    base = st->game_base;

    /* 1. Locate CSettingsManager* once (exact profile RVA first, bounded rw- fallback scan) */
    if (g_xom_gfx_ptr_rva == 0u) {
        uint32_t hit_rva = 0u;
        uint64_t hit_mgr = 0ull;
        struct xom_gfx_stock stock;
        if (g_xom_gfx_scan_ms != 0u && now - g_xom_gfx_scan_ms < 1000u)
            return;
        g_xom_gfx_scan_ms = now;
        if (prof->settings_mgr_ptr_rva != 0u) {
            uint64_t p1 = 0ull;
            int in_bounds = (!g_xom_scan_bounds_set ||
                             (prof->settings_mgr_ptr_rva >= g_xom_scan_lo &&
                              prof->settings_mgr_ptr_rva + 8u <= g_xom_scan_hi));
            if (in_bounds &&
                g_io.read_mem(pid, base + prof->settings_mgr_ptr_rva,
                              (uint8_t *)&p1, 8u) == 0 &&
                xom_validate_gfx_mgr(pid, base, p1, 0, &hit_mgr, &stock)) {
                hit_rva = prof->settings_mgr_ptr_rva;
            }
        }
        if (hit_rva == 0u && prof->settings_mgr_hint_rva >= 0x4000u) {
            uint32_t lo, hi, tight_lo, tight_hi;
            if (g_xom_scan_bounds_set) {
                lo = g_xom_scan_lo;
                hi = g_xom_scan_hi;
            } else {
                lo = (prof->settings_mgr_hint_rva - 0x4000u) & ~0xfffu;
                hi = lo + 0x8000u;
            }
            if (hi > lo && hi - lo >= 8u) {
                tight_lo = (prof->settings_mgr_hint_rva > lo + 0x200u)
                               ? (prof->settings_mgr_hint_rva - 0x200u) : lo;
                tight_hi = (prof->settings_mgr_hint_rva + 0x200u < hi)
                               ? (prof->settings_mgr_hint_rva + 0x200u) : hi;
                if (!xom_scan_gfx_mgr_range(pid, base, tight_lo, tight_hi, &hit_rva, &hit_mgr, &stock))
                    xom_scan_gfx_mgr_range(pid, base, lo, hi, &hit_rva, &hit_mgr, &stock);
            }
        }
        if (hit_rva != 0u) {
            char text[160];
            uint32_t wh[2];
            g_xom_gfx_ptr_rva = hit_rva;
            g_xom_gfx_mgr_va  = hit_mgr;
            /* Found again in the same game: what it has now may be ours, its own values are the ones of the first time. */
            if (g_xom_gfx_stock.fps == 0u) {
                g_xom_gfx_stock = stock;
                xom_gfx_write_down(pid, hit_mgr);
            }
            g_xom_gfx_pending = xom_gfx_read(pid, hit_mgr, &stock, wh) ? xom_gfx_find_pending(pid, hit_mgr, wh) : 0u;
            if (g_xom_gfx_pending && g_io.log_fn) {         /* how they are when he has changed nothing yet: only looked at */
                const uint32_t n = xom_gfx_unlike(pid, hit_mgr, text, sizeof(text));
                if (n) g_io.log_fn("INFO", "xom: the two copies of the settings %s%s", n == ~0u ? "could not be read" : "differ, applied/pending at", n == ~0u ? "" : text);
            }
            if (g_io.log_fn) {
                g_io.log_fn("OK", "xom: CSettingsManager locked @ 0x%x -> mgr 0x%llx (pending copy +0x%x, stock: %s)",
                            hit_rva, (unsigned long long)hit_mgr, g_xom_gfx_pending,
                            xom_gfx_text(&g_xom_gfx_stock, text, sizeof(text)));
                if (st->cfg.low_ask)
                    g_io.log_fn("INFO", "xom: low settings saved before they worked (low_ask=%u): the game keeps its own until the user chooses in the Web UI",
                                st->cfg.low_ask);
                if (!g_xom_gfx_dirty && xom_gfx_any_requested(st))
                    g_io.log_fn("INFO", "xom: skipping boot-time ApplySettings to avoid loading-screen crash (#132); toggle graphics/PSSR live in Web UI once in-game");
            }
        }
        if (g_xom_gfx_ptr_rva == 0u)
            return;
    }

    /* 2. Does the game have what was asked? */
    xom_gfx_check(st, pid, base);
    if (g_xom_gfx_ptr_rva == 0u)
        return;
    xom_blur_tick(pid, base);

    /* 3. Write the settings to the pending copy and have the game apply it (mgr + 0x22f0 = 1) */
    if (!g_xom_gfx_dirty || vt_bridge_images_remade())      /* never into the middle of that */
        return;
    {
        vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
        struct xom_gfx_stock want, live;
        const uint64_t cur_mgr = g_xom_gfx_mgr_va;
        uint8_t busy = 1u, one = 1u;
        uint32_t wh[2];
        char text[160];
        int same, flag;

        if (!xom_gfx_ready(st)) {       /* it was busy when asked and is loading by now */
            xom_gfx_ask_again();
            return;
        }
        /* Re-verify live pointer chain before writing to heap */
        if (!xom_gfx_there(pid, base, &live, wh)) {
            g_xom_gfx_ptr_rva = 0u;
            g_xom_gfx_mgr_va = 0ull;
            g_xom_gfx_verify = 0u;
            xom_gfx_ask_again();
            return;
        }
        if (g_xom_gfx_touched && !g_xom_gfx_verify)
            xom_gfx_learn(&live);
        xom_gfx_want(st, st->cfg.low_ask, &want);
        same = !g_xom_gfx_verify && xom_gfx_diff(&want, &live) == 0u;
        if (same && !g_xom_gfx_touched) {
            g_xom_gfx_dirty = 0;
            g_xom_gfx_applied = 1;          /* the game already has these values */
            return;
        }
        if (g_io.read_mem(pid, cur_mgr + XOM_GFX_OFF_BUSY, &busy, 1u) != 0 || busy != 0u)
            return; /* busy: retry on next 250 ms tick */

        if (g_xom_gfx_pending == 0u)
            g_xom_gfx_pending = xom_gfx_find_pending(pid, cur_mgr, wh);
        if (g_xom_gfx_pending != 0u) {
            if (xom_gfx_old(pid, cur_mgr, now)) {   /* nothing was written. xom_auto_tick looks again while he plays */
                g_xom_auto_hand = 1;
                g_xom_gfx_dirty = g_xom_gfx_applied = 0;
                return;
            }
        }
        if (g_xom_gfx_pending != 0u) {      /* before the first byte: from here on what the game has may be ours */
            g_xom_gfx_touched = 1;
            xom_gfx_asked(&want);
        }
        if (g_xom_gfx_pending == 0u || !xom_gfx_write_pending(pid, cur_mgr, &want, st->is_pro)) {
            if (g_xom_gfx_tries == 0u && g_io.log_fn)
                g_io.log_fn("WARN", "xom: settings not applied: %s", g_xom_gfx_pending == 0u ?
                            "the pending copy of the game is not where it should be, nothing was written" :
                            "the game's memory did not take them");
            if (++g_xom_gfx_tries >= 4u) {          /* a second, then the user has to ask again */
                g_xom_gfx_tries = 0u;
                g_xom_gfx_dirty = 0;
                g_xom_gfx_applied = 0;
                g_xom_gfx_refused = 1;
            }
            return;
        }
        g_xom_gfx_tries = 0u;
        g_xom_gfx_dirty = 0;
        g_xom_gfx_applied = 1;                      /* until read back otherwise */
        g_xom_gfx_refused = 0;
        g_xom_blur_ours |= !want.mb;
        gain_applied(st, xom_gfx_diff(&want, &live), same ? 0ul : now);
        if (same)       /* nothing to apply. A request that it never took must not wait in the pending copy, though */
            return;
        /* The game can take the flag before the write is checked, and then the write says that it failed. Reading back
         * the settings tells which it was. */
        flag = wr(pid, cur_mgr + XOM_GFX_OFF_REAPPLY, &one, 1u);
        g_xom_gfx_owned = 1;
        g_xom_gfx_verify = 1u;
        g_xom_gfx_miss = 0u;
        if (g_io.log_fn)
            g_io.log_fn(flag ? "WARN" : "OK", "xom: triggered live ApplySettings%s (%s)", flag ? ", not confirmed" : "",
                        xom_gfx_text(&want, text, sizeof(text)));
    }
}

/* For the page: each graphics setting as the game has it, not as it was saved.
 * -1 not known, 0 original, 1 in force, 2 saved and not in force, 3 the game's own value is that low already,
 * 4 still low although the original was asked, 5 saved, and the user has not said yet that he wants it (low_ask).
 * gpu_pct: how much of the session the GPU was what held the frames back, -1 = less than a minute measured.
 * auto: 1 = what waits goes in by itself once he plays, 2 = not any more, a game ended right after it, 0 = nothing waits or only by hand. */
int vt_bridge_gfx_json(char *buf, size_t cap) {
    const struct vt_build_profile *prof = vt_profile_get();
    const struct vt_config *c = &g_st.cfg;
    static const uint32_t bit[5] = { XOM_GFX_SHADOWS, XOM_GFX_REFL, XOM_GFX_VOL, XOM_GFX_BVH, XOM_GFX_RT_HALF };
    int on[5], code[5], lod = -1, gpu = -1, state = 0, i;
    if (!g_st.game_attached || !g_st.xom_mode)
        return snprintf(buf, cap, "null");
    on[0] = c->low_shadows > 0u; on[1] = c->low_reflections != 0u; on[2] = c->low_volumetric != 0u;
    on[3] = c->low_bvh != 0u;    on[4] = g_st.is_pro && c->pro_rt_half != 0u;
    if (g_xom_gfx_now_ok) {
        struct xom_gfx_stock want;
        uint32_t off, low, ask = c->low_ask;
        xom_gfx_want(&g_st, ask, &want);
        off = xom_gfx_diff(&want, &g_xom_gfx_now);
        xom_gfx_want(&g_st, 0u, &want);             /* what it would be if he said yes */
        low = xom_gfx_diff(&want, &g_xom_gfx_stock);
        for (i = 0; i < 5; i++)
            code[i] = on[i] && (ask & bit[i]) ? (low & bit[i] ? 5 : 3) :
                      off & bit[i] ? (on[i] ? 2 : 4) : !on[i] ? 0 : low & bit[i] ? 1 : 3;
    } else {
        for (i = 0; i < 5; i++)
            code[i] = -1;
    }
    if (g_io.read_mem) {
        float f = 0.0f, d;
        if (prof->g_lod_scale_rva && g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_lod_scale_rva, (uint8_t *)&f, 4u) == 0) {
            d = f - xom_effective_lod(&g_st);
            lod = (c->lod_scale == 0u && g_st.auto_lod > 0.999f) ? 0 : d > -0.005f && d < 0.005f ? 1 : 2;
        }
    }
    if (g_fg_sum_all.ms >= 60000u && g_fg_sum_all.polls)
        gpu = fg_sum_gpu_pct(&g_fg_sum_all);
    if (g_xom_gfx_refused && xom_gfx_waiting(&g_st)) state = 4;
    else if (xom_gfx_waiting(&g_st))                 state = 1;
    else if (g_xom_gfx_verify || g_xom_gfx_dirty)    state = 2;
    else if (g_xom_gfx_owned)                        state = 3;
    return snprintf(buf, cap, "{\"state\":%d,\"low_shadows\":%d,\"low_reflections\":%d,\"low_volumetric\":%d,\"low_bvh\":%d,"
                    "\"pro_rt_half\":%d,\"lod_scale\":%d,\"gpu_pct\":%d,\"auto\":%d}",
                    state, code[0], code[1], code[2], code[3], code[4], lod, gpu, xom_auto_wants(&g_st) ? 1 : c->low_auto == 2u ? 2 : 0);
}

int vt_bridge_diagnostics_json(char *buf, size_t cap, int dry_run) {
    const struct vt_build_profile *prof = vt_profile_get();
    char warn[256];
    uint32_t compat = vt_check_compat(&g_st.cfg, g_st.is_pro, warn, sizeof(warn));
    int dry_ok = g_st.game_attached ? 1 : -1;
    if (dry_run && g_st.game_attached && g_io.read_mem) {
        uint32_t pid = (uint32_t)g_st.game_pid;
        uint64_t base = g_st.game_base;
        if (g_st.xom_mode) {
            uint32_t tmp_us = 0u;
            if (g_io.read_mem(pid, base + prof->g_target_frametime_us_rva,
                              (uint8_t *)&tmp_us, 4u) != 0)
                dry_ok = 0;
        } else {
            uint8_t cur[8], tc_orig[7], tc_patch[7];
            vt_tc_build_hook(prof->vt_tc_hook_rva, prof->tc_cave_rva,
                             prof->vt_tc_shm_rva, prof->vt_tc_update_rva, prof->vt_tc_render_rva,
                             prof->vt_tc_var_count, prof->vt_tc_canary_rva,
                             tc_orig, tc_patch, NULL);
            if (g_io.read_mem(pid, base + prof->vt_tc_hook_rva, cur, 7) != 0 ||
                (memcmp(cur, tc_orig, 7) != 0 && memcmp(cur, tc_patch, 7) != 0))
                dry_ok = 0;
        }
    }
    uint32_t skip_why[5] = { 0u, 0u, 0u, 0u, 0u };
    uint32_t paced_us = 0u, q_head = 0u, q_tail = 0u;
    uint32_t f_execs = 0u, f_mode = 0u, f_last_dt = 0u, f_last_buf = 0u;
    uint32_t f_done_head = 0u, f_real_flips = 0u, f_smooth_us = 0u;
    uint32_t f_sf_calls = 0u, f_dcb_calls = 0u, f_last_sf_exec = 0u, f_pad_calls = 0u;
    uint32_t f_saw = 0u, f_pending = 0u, f_gpu_done = 0u, f_dcbs = 0u;
    int32_t  f_rate = 0, f_flip_rc = 0;
    uint64_t f_last_exec = 0ull;
    if (g_st.game_attached && (!g_st.xom_mode || g_st.xom_fg_active) && g_io.read_mem) {
        struct fg_rt_ctx fctx;
        if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->fg_rt_ctx_rva,
                          (uint8_t *)&fctx, sizeof(fctx)) == 0) {
            f_execs = fctx.exec_count; f_mode = fctx.exec_mode;
            f_last_dt = fctx.last_dt_us; f_last_buf = fctx.last_real_buf;
            f_saw = fctx.saw_buf2; f_pending = fctx.pending_seq;
            f_gpu_done = fctx.gpu_done_seq; f_rate = fctx.game_flip_rate;
            f_flip_rc = fctx.test_flip_rc; f_last_exec = fctx.last_exec_us;
            f_dcbs = fctx.flip_count;
        }
        if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->fg_rt_ctx_rva,
                          (uint8_t *)&fctx, sizeof(fctx)) == 0 &&
            fctx.fg_buf_va != 0ull) {
            struct fg_pace_ctl sched;
            if (g_io.read_mem((uint32_t)g_st.game_pid,
                              fctx.fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF,
                              (uint8_t *)&sched, sizeof(sched)) == 0) {
                skip_why[0] = sched.skip_fence;
                skip_why[1] = sched.skip_gap;
                skip_why[2] = sched.skip_late;
                skip_why[3] = sched.skip_pend;
                skip_why[4] = sched.skip_rc;
                paced_us    = sched.paced_frame_us;
                q_head      = sched.held_head;
                q_tail      = sched.held_tail;
                f_done_head = sched.fg_done_head;
                f_real_flips = sched.real_flips;
                f_smooth_us = sched.smooth_us;
                f_sf_calls  = sched.sf_calls;
                f_dcb_calls = sched.dcb_calls;
                f_last_sf_exec = sched.last_sf_exec;
                f_pad_calls = sched.pad_calls;
            }
        }
    }
    return snprintf(buf, cap,
        "{\"version\":\"%s\",\"attached\":%d,\"is_pro\":%d,\"xom_mode\":%d,\"xom_fg\":%d,\"xom_fps_rva\":%u,\"xom_gfx_rva\":%u,\"dry_run\":%d,\"dry_ok\":%d,"
        "\"hooks\":{\"timecycle\":%d,\"cam_fov\":%d,\"cam_aspect\":%d,"
        "\"sky_fix\":%d,\"lod_lock\":%d,\"quality_lock\":%d},"
        "\"fg\":{\"enabled\":%u,\"mode\":%u,\"reg_state\":%u,\"flips\":%u,\"skips\":%u,"
        "\"avg_us\":%u,\"paced_us\":%u,\"q\":[%u,%u],\"skip_why\":[%u,%u,%u,%u,%u],"
        "\"execs\":%u,\"xmode\":%u,\"last_dt\":%u,\"last_buf\":%u,\"qdone\":%u,"
        "\"rflips\":%u,\"smooth_us\":%u,\"sfc\":%u,\"dcbc\":%u,\"last_sf_exec\":%u,"
        "\"padc\":%u,\"saw\":%u,\"pend_seq\":%u,\"gd_seq\":%u,\"rate\":%d,"
        "\"flip_rc\":%d,\"last_exec\":%llu,\"fcount\":%u},"
        "\"lfc\":{\"enabled\":%u,\"rate\":%d,\"changes\":%u},"
        "\"drs\":{\"target\":%u,\"pct\":%u,\"max_pct\":%u},"
        "\"compat_flags\":%u,\"compat_warn\":\"%s\"}",
        VT_VERSION, g_st.game_attached, g_st.is_pro, g_st.xom_mode ? 1 : 0, g_st.xom_fg_active ? 1 : 0, g_xom_fwtimer_rva, g_xom_gfx_ptr_rva, dry_run ? 1 : 0, dry_ok,
        (int)g_tc_hook_rc, (int)g_fov_hook_rc, (int)g_asp_hook_rc,
        g_sky_fix_owned, g_lod_lock_owned, g_quality_lock_owned,
        g_st.cfg.fg, g_st.cfg.fg_mode, g_st.fg_reg_state, g_st.fg_flips, g_st.fg_skips,
        g_st.fg_avg_dt_us, paced_us, q_head, q_tail,
        skip_why[0], skip_why[1], skip_why[2], skip_why[3], skip_why[4],
        f_execs, f_mode, f_last_dt, f_last_buf, f_done_head,
        f_real_flips, f_smooth_us, f_sf_calls, f_dcb_calls, f_last_sf_exec,
        f_pad_calls, f_saw, f_pending, f_gpu_done, f_rate,
        f_flip_rc, (unsigned long long)f_last_exec, f_dcbs,
        g_st.cfg.lfc, g_st.lfc_rate, g_st.lfc_changes,
        g_st.cfg.drs, g_st.drs_pct, g_st.drs_max_pct,
        compat, warn);
}

static void on_live_update_cb(struct vt_state *st) {
    FILE *f = fopen(LOOK_ONCE, "ab");       /* he chose something himself: look_once() keeps its hands off */
    if (f) fclose(f);
    /* Push SHM immediately for 60 FPS live preview; debounce config fsync by 350 ms
     * so dragging sliders does not stall the bridge thread on storage flushes. */
    push_shm_to_game(st);
    g_cfg_save_dirty  = 1;
    g_cfg_save_due_ms = now_ms() + 350u;
    say_user(-1);
}

static void on_camera_update_cb(struct vt_state *st) {
    push_camera_to_game(st);
}

static void on_lod_lock_update_cb(struct vt_state *st) {
    /* keep the switches in the config file, or they are off again after a restart (#67) */
    st->cfg.lod_lock     = st->lod_lock;
    st->cfg.sky_fix      = st->sky_fix;
    st->cfg.quality_lock = st->quality_lock;
    vt_config_save(&st->cfg, VT_CONFIG_PATH);
    apply_antidowngrade_to_game(st);
}

int vt_bridge_pause120_active(void);
uint32_t vt_pack_fg_pp_flags(const struct vt_config *cfg);

int vt_bridge_pause120_active(void) {
    return g_pause_120_active;
}

static void push_fg_ctrl_to_game(struct vt_state *st);

int vt_bridge_xom_active(void) {
    return g_st.xom_mode ? 1 : 0;
}

int vt_bridge_xom_fg_active(void) {
    return g_st.xom_fg_active ? 1 : 0;
}

int vt_bridge_images_remade(void);      /* 1 = the game is being asked to make its images again: nothing of ours goes in */
int vt_bridge_xom_ready_for_fg(void) {
    /* ZERO-PT_ATTACH path never stops or interrupts any game thread, so once
     * fwTimer + CSettingsManager are locked and initial boot logos pass (>= 450 frames),
     * FrameGen can activate automatically on every fresh launch. */
    return (g_st.game_attached && g_st.xom_mode &&
            g_xom_fwtimer_rva != 0u && g_xom_gfx_mgr_va != 0ull &&
            g_st.shm.frame_count >= 450ull && !vt_bridge_images_remade()) ? 1 : 0;
}

/* One log line per stretch of play with the same settings: every 5 minutes, when something changes and
 * when the game closes. */
#define FG_SUM_EVERY_MS 300000u
static int fg_keep_can(const struct vt_state *st);
static void fg_sum_flush(const char *why) {
    char line[456];                 /* the log cuts at 511, and why is added */
    if (g_io.log_fn && fg_sum_text(&g_fg_sum, g_fg_sum_what, line, sizeof(line)))
        g_io.log_fn("INFO", "%s%s", line, why ? why : "");
    fg_sum_reset(&g_fg_sum);
}

static void fg_sum_sample(const struct fg_rt_ctx *c, const struct fg_jit *jit) {
    static const char *const names[4] = { "Low-Latency 2x", "Smooth 2x", "Smooth 3x", "MOTION 2x" };
    const struct vt_config *f = &g_st.cfg;
    struct fg_pace_ctl sched;
    struct fg_sum_in in;
    unsigned long now = now_ms();
    /* This is part of the key below, so a comparison also begins again when the game takes what was saved, or puts its own back. */
    const int idle = g_st.gfx_wait || (g_st.xom_mode && f->low_ask);    /* saved low, and not in the game */
    uint64_t key = (f->fg & 1u) | ((f->fg_mode & 3u) << 1) | ((f->reflex & 3u) << 3) | ((f->fg_enhanced_hud & 1u) << 5) |
                   ((f->low_shadows & 3u) << 6) | ((f->low_shadows >> 2 & 1u) << 13) | ((f->low_reflections & 1u) << 8) | ((f->low_volumetric & 1u) << 9) |
                   ((f->low_bvh & 1u) << 10) | ((uint32_t)(idle != 0) << 12) |
                   ((f->lod_scale & 0xffu) << 16) | ((g_fg_copy.live & 7u) << 24) | ((uint64_t)(f->fg_shaders & 31u) << 32) |
                   ((uint64_t)(f->fg_early & 1u) << 37) | ((uint64_t)(f->atw & 1u) << 38) | ((uint64_t)(f->fg_follow & 15u) << 39) |
                   ((uint64_t)(f->fg_even & 7u) << 43) | ((uint64_t)(f->fg_tune & 1u) << 46);
    g_fg_sum_in_ok = 0u;
    memset(&sched, 0, sizeof(sched));               /* a read may say that all is well and copy nothing */
    if (key != g_fg_sum_key || g_fg_sum.ms >= FG_SUM_EVERY_MS || !g_fg_sum.have) {
        fg_sum_flush(NULL);
        if (key != g_fg_sum_key)
            fg_sum_reset(&g_fg_sum_all);
        g_fg_sum_key = key;
        snprintf(g_fg_sum_what, sizeof(g_fg_sum_what), "%s%s reflex=%u gfx=%u/%u/%u/%u%s lod=%u",
                 f->fg ? names[f->fg_mode & 3u] : "FG off", f->fg_mode == 3u && f->fg_enhanced_hud ? "+HUD" : "",
                 f->reflex, f->low_shadows, f->low_reflections, f->low_volumetric, f->low_bvh,
                 idle ? "(not applied)" : "", f->lod_scale);
        if (g_fg_copy.live) {
            size_t at = strlen(g_fg_sum_what);
            snprintf(g_fg_sum_what + at, sizeof(g_fg_sum_what) - at, " copy=%u sh=%u", g_fg_copy.live, f->fg_shaders);
        }
        if (f->fg_early) {
            size_t at = strlen(g_fg_sum_what);
            snprintf(g_fg_sum_what + at, sizeof(g_fg_sum_what) - at, " early=1");
        }
        if (f->fg_follow) {
            size_t at = strlen(g_fg_sum_what);
            snprintf(g_fg_sum_what + at, sizeof(g_fg_sum_what) - at, " follow=%u", f->fg_follow);
        }
        if (f->fg_even) {
            size_t at = strlen(g_fg_sum_what);
            snprintf(g_fg_sum_what + at, sizeof(g_fg_sum_what) - at, " even=%u", f->fg_even);
        }
        if (fg_keep_can(&g_st)) {
            size_t at = strlen(g_fg_sum_what);
            snprintf(g_fg_sum_what + at, sizeof(g_fg_sum_what) - at, " tune");
        }
        if (!f->atw) {
            size_t at = strlen(g_fg_sum_what);
            snprintf(g_fg_sum_what + at, sizeof(g_fg_sum_what) - at, " atw=0");
        }
    }
    if (g_io.read_mem((uint32_t)g_st.game_pid, c->fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF,
                      (uint8_t *)&sched, sizeof(sched)) != 0 || (!sched.sf_calls && g_fg_sum.have && g_fg_sum.prev.frames))
        return;                     /* it counted before: the game is closing, and then reads say "fine" and copy nothing */
    fg_lag_learn(&g_fg_lag, jit, &sched);
    memset(&in, 0, sizeof(in));
    in.frames = sched.sf_calls;
    in.gen = c->fg_flip_cnt;
    in.skips = c->fg_skip_cnt;
    in.execs = c->exec_count;
    in.fills = jit->stretched;
    in.late = jit->late;
    in.shown = (uint32_t)c->flip_st_raw[0];
    in.shown_us = (uint32_t)c->flip_st_raw[1];
    in.vblank_us = g_st.hz120_active ? 8342u : FG_JIT_VBLANK_US;
    in.copy_step = g_fg_copy.live;
    in.copy_hit = g_fg_copy_now.stat[0] + g_fg_copy_now.stat[1] + g_fg_copy_now.stat[3];
    in.copy_miss = g_fg_copy_now.stat[2];
    if (f->fg && f->fg_mode != 0u) {        /* only measured by the interpolating modes: else it is the previous one's */
        uint32_t mv[2] = { 0u, 0u }, i;
        in.lag_us = (jit->lock && jit->proved) ? jit->lag_us : 0u;
        in.blind = f->reflex && jit->lock && !jit->proved && jit->fails < 3u;
        in.busy_us = jit->busy_us;
        in.pass_us = jit->pass_us;
        if (jit->lock && jit->mean_us < 100000u) {
            in.gpu = fg_sum_held(jit, &in.gpu_of);
            in.slow = jit->mean_us > FG_SUM_SLOW_US;
        }
        in.rest = jit->rest;
        if (g_io.read_mem((uint32_t)g_st.game_pid, c->fg_buf_va + FG_SCRATCH_OFF + FG_DESC0_OFF + 0xd0ull, (uint8_t *)mv, 8u) == 0)
            in.nomv = mv[0] == 0xc61c4000u; /* -10000.0f: the game writes no motion there (sky) */
        /* A quarter of a pixel or more (standing still it is a hundredth). As bits: no sign, and in that order. */
        for (g_fg_moving = 0u, i = 0u; i < 2u; i++)
            g_fg_moving |= (mv[i] & 0x7fffffffu) >= 0x3e800000u && (mv[i] & 0x7fffffffu) < 0x45800000u;
        for (i = 0u; i < 4u; i++)
            in.gate_us += jit->slot_gate_us[i] < 200000u ? jit->slot_gate_us[i] / 4u : 0u;
        in.margin_us = jit->extra_us;
        for (i = 0u; i < FG_JIT_EVERY; i++) {
            in.iv_n    += jit->every_us[i] != 0u;
            in.iv_long += jit->every_us[i] > 42000u;
        }
    } else {
        in.lag_us = fg_lag_of(&g_fg_lag, jit, c->flip_st_raw);
    }
    fg_sum_add(&g_fg_sum, g_fg_sum_ms ? (uint32_t)(now - g_fg_sum_ms) : 0u, &in);
    fg_sum_add(&g_fg_sum_all, g_fg_sum_ms ? (uint32_t)(now - g_fg_sum_ms) : 0u, &in);
    g_fg_sum_ms = now;
    g_fg_sum_in = in;
    g_fg_sum_in_ok = 1u;
}

#ifdef HOST_TEST
void (*vt_bridge_test_nap)(uint32_t us) = NULL;     /* the tests let time pass here; without it there are no looks */
#define FG_COPY_LOOKS (vt_bridge_test_nap != NULL)
static void fg_probe_sleep(uint32_t us) { vt_bridge_test_nap(us); }
#else
#define FG_COPY_LOOKS 1
static void fg_probe_sleep(uint32_t us) { usleep(us); }
#endif
static void fg_trace_poll(void);
/* The trace goes on while a look waits. */
static void fg_probe_nap(uint32_t us) {
    fg_probe_sleep(us);
    if (g_fg_trace.active && now_ms() - g_fg_trace_ms >= FG_TRACE_EVERY_MS)
        fg_trace_poll();
}
/* Is one of our passes at work right now? A look that needs one does not wait for it to begin, that can take a whole frame:
 * it comes back half a second later, and waits only after so many of those in a row. */
#define FG_PROBE_SKIPS 8u
static int fg_pass_on(uint32_t pid, uint64_t seq_va, uint64_t fence_va, uint32_t *skips, uint32_t most) {
    uint32_t seq = 0u, fence = 0u;
    int on = g_io.read_mem(pid, seq_va, (uint8_t *)&seq, 4u) == 0 && g_io.read_mem(pid, fence_va, (uint8_t *)&fence, 4u) == 0 &&
             seq > 1u && fence == seq - 1u;
    if (!on && ++*skips < most)
        return 0;
    *skips = 0u;
    return 1;
}
#ifndef HOST_TEST

/* A few looks per game session, 5 s apart, each a few ms while our pass works (45 at most) and read-only. */
static void fg_probe_tick(const struct fg_rt_ctx *c, unsigned long now) {
    uint32_t td[16], w, h, before = g_fg_probe.runs;
    static uint32_t skips;
    uint64_t seq_va, fence_va;
    char line[256];
    if (g_fg_probe.runs >= FG_PROBE_RUNS || g_fg_probe.tries >= FG_PROBE_RUNS * 3u || !g_xom_drawing ||
        !g_st.cfg.fg || !(g_st.cfg.fg_mode & 1u) || !(c->reg_state & FG_BUFFER_REGISTERED) || !c->fg_buf_va)
        return;
    if (now - g_fg_probe_ms < FG_PROBE_GAP_MS)
        return;
    seq_va = g_st.game_base + vt_profile_get()->fg_rt_ctx_rva + offsetof(struct fg_rt_ctx, pending_seq);
    fence_va = c->fg_buf_va + FG_SCRATCH_OFF + FG_FENCE_OFF;
    if (!fg_pass_on((uint32_t)g_st.game_pid, seq_va, fence_va, &skips, FG_PROBE_SKIPS))
        return;
    g_fg_probe_ms = now;
    if (g_io.read_mem((uint32_t)g_st.game_pid, c->fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, (uint8_t *)td, sizeof(td)) != 0 ||
        !td[0] || !td[8])
        return;
    w = (((td[2] & 0xfffu) << 2) | (td[1] >> 30)) + 1u;
    h = ((td[2] >> 14) & 0x3fffu) + 1u;
    fg_probe_run(&g_fg_probe, g_io.read_mem, fg_probe_nap, (uint32_t)g_st.game_pid, seq_va, fence_va, td, td + 8, w * h * 4u);
    if (g_io.log_fn && ((g_fg_probe.runs != before && (g_fg_probe.runs == 8u || g_fg_probe.runs == FG_PROBE_RUNS)) ||
                        g_fg_probe.tries == FG_PROBE_RUNS * 3u)) {
        fg_probe_text(&g_fg_probe, line, sizeof(line));
        g_io.log_fn("INFO", "%s", line);
    }
}
#endif

/* ---- fg_copy= and fg_shaders=: the brake (fg_guard.h), the steps (fg_copy_host.h) and what the page shows ---- */
#ifdef HOST_TEST
const char *vt_bridge_test_config = NULL;       /* the tests save somewhere else */
#define CONFIG_FILE (vt_bridge_test_config ? vt_bridge_test_config : VT_CONFIG_PATH)
#else
#define CONFIG_FILE VT_CONFIG_PATH
#endif

/* A notice on the TV that is not tied to a moment: not within ten seconds of another one, or nobody can read either. */
#define TV_APART_MS 10000u
static void tv_say_as(uint32_t lvl, const char *t, unsigned long now) {
    if (!g_io.notify_fn)
        return;
    if (g_tv_next[0] && g_tv_next_lvl == TV_DANGER && lvl != TV_DANGER)     /* a danger waits for its turn: nothing takes its place */
        return;
    if ((g_told_ms && now - g_told_ms < TV_APART_MS) || (lvl != TV_DANGER && g_say_ms && now - g_say_ms < 3000u)) {
        if (t != g_tv_next) {
            snprintf(g_tv_next, sizeof(g_tv_next), "%s", t);
            g_tv_next_lvl = lvl;
        }
        return;
    }
    g_told_ms = now;
    tv_out(lvl, t);
    g_tv_next[0] = 0;
}

/* The game draws its world: not a menu, a film or a loading screen. */
static int he_plays(void) { return g_st.game_attached && g_st.xom_fg_active && g_xom_drawing && g_xom_last_execs; }

/* ---- everything that was proven, or nothing of it (fg_guard.h) ---- */
/* Is this the console, the kind of copy and the code that it was proven with? The runtime for 60 Hz is the only one that has it. */
static uint32_t fg_best_here(void) {
    uint32_t id[4];
    if (g_st.is_pro || g_st.hz120_active || !g_fg_only60 || g_fg_old || g_fg_guard.held || (g_st.game_attached && (!g_st.xom_mode || vt_profile_get()->taa2u_rva != FG_BEST_COPY)))
        return 0u;
    xom_fg_shaders_id(id);
    return fg_best_code(xom_fg_build_id() ^ FG_ONLY60_ID, id);
}
static void fg_best_look(void) { g_st.cfg.fg_best = fg_best_here() && !g_st.cfg.fg_fell; }
static uint32_t g_fg_old_marks = 0u;            /* FG_NEW_*, as they were on the disk before this game */
static uint32_t fg_best_set(const struct vt_config *c) { return (c->fg_copy != 0u) | c->fg_image << 1 | c->fg_queue << 2 | c->fg_ui << 3 | c->fg_tune << 4; }
static int fg_save(const char *what) {          /* 0 = it is on the disk */
    const int rc = vt_config_save(&g_st.cfg, CONFIG_FILE);
    g_cfg_save_dirty = rc != 0;
    g_cfg_save_due_ms = now_ms() + 15000u;
    if (rc != 0 && g_io.log_fn)
        g_io.log_fn("WARN", "fg_best: could not write %s (%s)", CONFIG_FILE, what);
    return rc;
}
/* The line on the disk, before any of it is in the game. Without it nothing of it is used. */
static void fg_mark(void) {
    struct vt_config *c = &g_st.cfg;
    if (!g_st.game_attached || !c->fg_best || c->fg_run || !fg_best_set(c) || !(c->fg || g_fg_guard.touched))
        return;
    c->fg_run = g_st.game_pid ? (uint32_t)g_st.game_pid : 1u;
    c->fg_old = g_fg_old_marks;
    if (fg_save("the mark") == 0) {
        if (g_io.log_fn)                        /* NOTE reaches the disk at once */
            g_io.log_fn("NOTE", "fg_best: all that was proven is in use: copies %u, shaders %u, queue %u, masks %u, short line %u", c->fg_copy, c->fg_shaders, c->fg_queue, c->fg_ui, c->fg_tune);
        return;
    }
    c->fg_run = 0u;
    g_fg_guard.held = 1u;
    fg_best_look();
    tv_out(TV_DANGER, "ViceLua Tuner: could not save on console.\nRunning in basic mode for this session.");
}
/* More than 30 real frames (fg=0, fps=60 or 120), only where he has chosen it. The two numbers that make it are data that every game of his gets anyway (the time a frame may take,
 * and "work out the interval of the screen again"); 60 in there was taken by his game on 27-12-2026 for some seconds, but it was never played. So: the game opens with 30, and the
 * 60 goes in when it draws, with its mark on the disk. The mark leaves when he closes the game or chooses something else, and after ten minutes of it (one, when nothing of ours is in
 * the game to tell how it ends). A game that ends otherwise gives the next one "De 30 a 60". */
#define FPS_CALM_MS 600000u
static void fps_back(void) {
    struct vt_config *c = &g_st.cfg;
    c->fg = 1u;
    c->fps = 30u;
    c->fps_mark = 0u;
    g_fps_fell = 1u;
    g_cfg_save_dirty = 1;
    g_cfg_save_due_ms = now_ms();
    if (g_io.log_fn) g_io.log_fn("WARN", "fps: the last game with more than 30 real frames did not end well: 30 -> 60 again");
}
static void fps_gate(unsigned long now) {
    struct vt_config *c = &g_st.cfg;
    const uint32_t pid = g_st.game_pid ? (uint32_t)g_st.game_pid : 1u, dt = g_fps_try.at && now > g_fps_try.at && now - g_fps_try.at < 2000u ? (uint32_t)(now - g_fps_try.at) : 0u;
    if (!g_st.game_attached || !g_st.xom_mode) return;
    g_fps_try.at = now;
    if (c->fg || c->fps <= 30u) {
        g_fps_try.in = g_fps_try.held = 0u;             /* the keepalive, right behind this, gives the game its 30 before the mark leaves the disk */
        if (c->fps_mark) { c->fps_mark = 0u; g_cfg_save_dirty = 1; g_cfg_save_due_ms = now + 500u; }
        return;
    }
    if (g_fps_try.in) {
        if (g_st.shm.frame_count != g_fps_try.frames) g_fps_try.moved = now;    /* it is read twice a second */
        if (now - g_fps_try.moved < 1500u) g_fps_try.ms += dt;
        g_fps_try.frames = g_st.shm.frame_count;
        if (c->fps_mark && g_fps_try.ms >= (g_st.xom_fg_active ? FPS_CALM_MS : 60000u)) { c->fps_mark = 0u; g_cfg_save_dirty = 1; g_cfg_save_due_ms = now + 500u; }
        return;
    }
    if (g_fps_try.held || !g_xom_fwtimer_rva || g_st.shm.frame_count < 180u) return;
    c->fps_mark = pid;
    if (fg_save("the mark of the real frames") != 0) {
        c->fps_mark = 0u;
        g_fps_try.held = 1u;
        tv_out(TV_DANGER, "ViceLua Tuner: could not save on console.\nGame stays at 30 FPS.");
        return;
    }
    g_fps_try.in = 1u;
    g_fps_try.ms = 0u;
    g_fps_try.moved = now;
    g_fps_try.frames = g_st.shm.frame_count;
    if (g_io.log_fn) g_io.log_fn("NOTE", "fps: %u asked, %u goes in, without generated images; the mark is on the disk", c->fps, xom_want_fps(&g_st));
}
/* For main(): what the game may be told now. */
uint32_t vt_bridge_fps_now(void) { return g_st.game_attached && g_st.xom_mode ? xom_want_fps(&g_st) : 30u; }
/* A game ended, and not by his hand. */
static void fg_ended(enum fg_end how, uint32_t why) {
    struct vt_config *c = &g_st.cfg;
    const uint32_t ran = c->fg_run;
    g_fg_mine = fg_guard_end(c, how, tint_blame(ran) | (c->fps_mark ? FG_NEW_FPS : 0u) | (c->lag_mark ? FG_NEW_LAG : 0u));
    if (c->fps_mark && how != FG_END_CLOSED) fps_back();
    if (c->lag_mark && how != FG_END_CLOSED) lag_back();
    g_fg_why = how == FG_END_CLOSED ? FG_WHY_NO : why;
    if (how != FG_END_CLOSED && g_io.log_fn)
        g_io.log_fn("WARN", "fg_best: %s with all of it in use (game %u). %s", why == FG_WHY_GAME ? "the game ended by itself" : why == FG_WHY_CONSOLE ? "ViceLua Tuner or the console went off" : "the game ended without a clear close", ran,
                    g_fg_mine ? "Something newer was on trial: that one goes off, the rest stays" : c->fg_fell ? "BRAKE: the second one in a row. Off until the user switches it on again" : "The first one: everything stays on");
    vt_config_clamp(c);
}
/* What the TV and the page say about it; "" = nothing. */
static void fg_ended_text(char *b, size_t cap) {
    if (g_st.cfg.fg_fell) snprintf(b, cap, "%s", FG_FELL_SAY);
    else if (g_fps_fell && !g_fg_mine) snprintf(b, cap, "%s", FPS_FELL_SAY);
    else if (g_fg_why)    snprintf(b, cap, "%s %s", fg_end_text(g_fg_why), g_fg_mine ? fg_new_text(g_fg_mine) : "Todo sigue encendido.");
    else if (cap)         b[0] = '\0';
}

/* When the output is set to 60 Hz, or was not 120 Hz the last time. Should it be 120 after all, the runtime for 60 passes everything through
 * (xom_fg_check_hz), and the next game gets the other one. */
static int fg_settings_only60(void) {
#ifdef VT_HAS_SHKIT
    return g_st.cfg.refresh_hz == 60u || (g_st.cfg.refresh_hz == 0u && g_st.cfg.hz_seen != 120u);
#else
    return 0;
#endif
}

/* Decided once, when the game is attached, and followed by the injection. Until then the settings may still change it. */
int vt_bridge_wants_only60(void) {
    return g_st.game_attached && g_st.xom_mode ? g_fg_only60 : fg_settings_only60();
}

/* Right after the settings were read. A mark that is still there: that game ended without us, unless it is still running (a new ViceTuner took over). */
static void fg_guard_loaded(void) {
    struct vt_config *c = &g_st.cfg;
    c->ask_record = 0u;                         /* a file says nothing about a recording */
    g_fg_only60 = fg_settings_only60();
    memset(&g_fg_guard, 0, sizeof(g_fg_guard));
    if (c->fg_run && !(g_io.game_alive && g_io.game_alive(c->fg_run))) {
        fg_ended(FG_END_FELL, FG_WHY_CONSOLE);
        g_cfg_save_dirty = 1;                   /* at the start of a game that write waits: vt_bridge_reload_config */
        g_cfg_save_due_ms = now_ms();
    }
    if (c->fps_mark && !(g_io.game_alive && g_io.game_alive(c->fps_mark))) fps_back();
    if (c->lag_mark && !(g_io.game_alive && g_io.game_alive(c->lag_mark))) lag_back();
    g_fg_old_marks = c->fg_run ? c->fg_old : fg_new_marks(c) & ~FG_NEW_GFX;
    fg_best_look();
    g_fg_best_was = fg_best_set(c);
    tint_asked(1);
}

void vt_bridge_fg_touched(void) {
    g_fg_guard.touched = 1u;
}

/* The game that is starting got 48 MiB less for one of its heaps: it may close at any moment. */
void vt_bridge_heap_cut(int cut, uint32_t pid) {
    g_fg_heap = cut ? 1u : 0u;
    if (cut && !g_st.cfg.fg_run) {
        g_st.cfg.fg_run = pid ? pid : 1u;
        g_st.cfg.fg_old = g_fg_old_marks;
        if (fg_save("the mark") != 0)
            g_st.cfg.fg_run = 0u;               /* fg_mark tries once more, and without it nothing is used */
    }
}
/* Does the game that starts now need the memory for the copies? */
int vt_bridge_wants_copies(void) {
    if (!g_st.game_attached)
        g_fg_only60 = fg_settings_only60();     /* not what the game before had, nor the screen that was chosen then */
    return g_st.cfg.fg && g_st.cfg.fg_copy && !g_st.cfg.fg_fell && fg_best_here();
}

#include "vt_render.h"
static void rm_begin(uint32_t pid, uint64_t base, int open);
static void view_begin(uint32_t pid, uint64_t base, int open, uint64_t (*page)(uint32_t), int (*table)(uint32_t, uint64_t, uint64_t *), void (*see)(uint32_t, uint64_t, const char *), int (*same)(uint32_t, uint64_t, uint64_t));
_Static_assert(FG_BEST_COPY == VR_FN, "one copy of the game, two numbers for it");
_Static_assert(VR_STUB_AT + VR_STUB_LEN <= 0x4000u - XOM_FG_FULL_SZ, "a larger runtime would land on the size function while the game calls it");
static struct vr g_vr;
static struct vr_io g_vr_io;
static int vr_mark(uint32_t v) {
    g_st.cfg.render_mark = v;
    if (vt_config_save(&g_st.cfg, CONFIG_FILE) == 0) return 0;
    if (v) g_st.cfg.render_mark = 0u;
    else g_cfg_save_dirty = 1;      /* again in a while */
    return -1;
}
static void vr_nap(unsigned us) { usleep(us); }
void vt_bridge_render_start(uint32_t pid, uint64_t base, int open, uint64_t (*page)(uint32_t),
                            int (*entry)(uint32_t, uint64_t, uint64_t, uint64_t),
                            int (*table)(uint32_t, uint64_t, uint64_t *), void (*see)(uint32_t, uint64_t, const char *), int (*same)(uint32_t, uint64_t, uint64_t)) {
    const struct vt_build_profile *p = vt_profile_get();
    memset(&g_vr, 0, sizeof(g_vr));
    if (!g_io.read_mem || !g_io.write_mem || !g_io.log_fn) return;
    g_vr_io = (struct vr_io){ g_io.read_mem, g_io.write_mem, page, entry, now_ms, vr_nap, vr_mark, g_io.log_fn, g_io.is_rw_va };
    vr_start(&g_vr_io, &g_vr, pid, base, p->taa2u_rva, p->taa2u_exec_vtable_rva, p->pssr_exec_vtable_rva, p->heap_size_g_rva,
             g_st.cfg.res_pct, g_st.cfg.render_mark, open);
    rm_begin(pid, base, open);
    view_begin(pid, base, open, page, table, see, same);
}
/* Is the place really the one where the game asks for its images to be made again? Shadows and clouds are taken over only then. Three bytes of the game's own
 * data, at places that are written here (no address of the game is followed), only where the memory map says so; one line for each change, eight at most. */
static void vr_remake_look(void) {
    static uint32_t pid, was, said, there;
    uint8_t re[2] = { 9u, 9u }, up = 9u;
    uint32_t is;
    if (pid != g_vr.pid) { pid = g_vr.pid; was = ~0u; said = 0u; there = g_io.is_rw_va && g_io.is_rw_va(pid, g_vr.base + VR_G_RESET, 2u) && g_io.is_rw_va(pid, g_vr.base + VR_G_UP, 1u); }
    if (said >= 8u || !there ||
        g_io.read_mem(pid, g_vr.base + VR_G_RESET, re, 2u) != 0 || g_io.read_mem(pid, g_vr.base + VR_G_UP, &up, 1u) != 0) return;
    is = re[0] | (uint32_t)re[1] << 8 | (uint32_t)up << 16;
    if (is == was) return;
    was = is; said++;
    g_io.log_fn("INFO", "render: images made again: asked %u, running %u, renderer up %u (0 0 1 expected; only looked at)", re[0], re[1], up);
}
#include "vt_remake.h"
static struct rm g_rm;
static int rm_mark(uint32_t v) {
    g_st.cfg.gfx_start_mark = v;
    if (vt_config_save(&g_st.cfg, CONFIG_FILE) == 0) return 0;
    if (v) g_st.cfg.gfx_start_mark = 0u;
    else g_cfg_save_dirty = 1;
    return -1;
}
static int rm_taken(void) {
    struct xom_gfx_stock want, live;
    uint32_t wh[2];
    if (!xom_gfx_there((uint32_t)g_st.game_pid, g_st.game_base, &live, wh)) return 0;
    xom_gfx_want(&g_st, g_st.cfg.low_ask, &want);
    return xom_gfx_diff(&want, &live) == 0u;
}
/* The same steps as xom_gfx_tick, which does this only while he plays: the pending copy first, read back, then the request. */
static int rm_apply(void) {
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    const uint8_t one = 1u;
    struct xom_gfx_stock want;
    struct xom_gfx_stock live;
    uint32_t wh[2];
    if (g_xom_gfx_pending != XOM_GFX_PENDING || !xom_gfx_there((uint32_t)g_st.game_pid, g_st.game_base, &live, wh)) return 0;      /* the way to it once more, right before the first byte */
    xom_gfx_want(&g_st, g_st.cfg.low_ask, &want);
    g_xom_gfx_touched = g_xom_gfx_owned = 1;
    xom_gfx_asked(&want);
    if (!xom_gfx_write_pending((uint32_t)g_st.game_pid, g_xom_gfx_mgr_va, &want, 0)) return 0;
    (void)wr((uint32_t)g_st.game_pid, g_xom_gfx_mgr_va + XOM_GFX_OFF_REAPPLY, &one, 1u);        /* reading back tells whether it was taken */
    return 1;
}
static int rm_write(uint32_t pid, uint64_t va, const uint8_t *p, uint32_t n) { return (g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem)(pid, va, p, n); }
/* Before the bridge has it (180 frames) the same known place is asked, and here each address on the way goes past the memory map. */
static uint64_t rm_manager(void) {
    const uint32_t pid = (uint32_t)g_st.game_pid, at = vt_profile_get()->settings_mgr_ptr_rva;
    uint64_t p1 = 0ull, mgr = 0ull;
    struct xom_gfx_stock v;
    if (g_xom_gfx_mgr_va) return g_xom_gfx_mgr_va;
    if (!at || !g_io.is_rw_va(pid, g_st.game_base + at, 8u) || g_io.read_mem(pid, g_st.game_base + at, (uint8_t *)&p1, 8u) != 0 || !p1) return 0ull;
    return xom_validate_gfx_mgr(pid, g_st.game_base, p1, 1, &mgr, &v) ? mgr : 0ull;
}
static int rm_could(void) {
    return g_st.game_attached && g_st.xom_mode && g_xom_fwtimer_rva != 0u && g_xom_gfx_mgr_va != 0ull && g_st.shm.frame_count >= 450ull;       /* as frame generation and xom_gfx_ready: the game has never been asked to apply anything sooner */
}
int vt_bridge_images_remade(void) { return g_rm.pid == (uint32_t)g_st.game_pid && rm_hold(&g_rm); }
static void rm_poll(unsigned long now) {
    const struct rm_io io = { g_io.read_mem, rm_write, g_io.is_rw_va, rm_mark, rm_apply, rm_taken, g_io.log_flush, g_io.log_fn };
    if (!g_rm.state || g_rm.pid != (uint32_t)g_st.game_pid || !g_io.log_fn) return;
    if (g_st.xom_fg_active && g_rm.state == RM_WAIT) { g_rm.state = RM_LOOK; return; }     /* it is in already: never with it */
    rm_tick(&io, &g_rm, rm_manager(), rm_could(), now);
}
static void rm_begin(uint32_t pid, uint64_t base, int open) {
    const struct vt_build_profile *p = vt_profile_get();
    const struct rm_io io = { g_io.read_mem, rm_write, g_io.is_rw_va, rm_mark, rm_apply, rm_taken, g_io.log_flush, g_io.log_fn };
    rm_start(&g_rm, &io, pid, base, p->taa2u_rva == VR_FN ? VR_G_RESET : 0u, VR_G_UP, p->heap_size_g_rva, g_st.is_pro ? 0u : g_st.cfg.gfx_start,
             g_st.cfg.gfx_start_mark, (xom_gfx_low(&g_st.cfg, g_st.cfg.low_ask) & (VT_LOW_SHADOWS | VT_LOW_VOL)) != 0u, !open, now_ms());
}
#include "vt_view.h"
_Static_assert(VW_AT + VW_LEN <= 0x4000u - XOM_FG_FULL_SZ - LK_BELOW, "below the piece of vt_look.h");
_Static_assert(VW_COPY + VW_COPY_LEN <= 0x0dba3d94u - 0x200u, "well before the first variable of the game");
_Static_assert(VW_MIN == VT_VIEW_MIN && VW_MAX == VT_VIEW_MAX, "the settings and the piece");
static struct vw g_vw;
static struct vw_io g_vw_io;
static uint32_t g_vw_asked;             /* view_pct and view_look as they were last seen: another choice = a new try after a no */
static int vw_mark_(uint32_t v) {
    const uint32_t was = g_st.cfg.view_mark;
    g_st.cfg.view_mark = v;
    if (v && !was) g_st.cfg.fg_old &= ~FG_NEW_VIEW;
    if (vt_config_save(&g_st.cfg, CONFIG_FILE) == 0) return 0;
    if (v) g_st.cfg.view_mark = was;
    else g_cfg_save_dirty = 1;
    return -1;
}
static int view_trying(void) { return vw_trying(&g_vw); }
static void view_begin(uint32_t pid, uint64_t base, int open, uint64_t (*page)(uint32_t), int (*table)(uint32_t, uint64_t, uint64_t *), void (*see)(uint32_t, uint64_t, const char *), int (*same)(uint32_t, uint64_t, uint64_t)) {
    memset(&g_vw, 0, sizeof(g_vw));
    g_vw_asked = g_st.cfg.view_pct << 1 | g_st.cfg.view_look;
    if (!g_io.is_rw_va || !g_io.write_rw_mem || !page || !table) return;          /* without the memory map nothing of it */
    g_vw_io = (struct vw_io){ g_io.read_mem, g_io.write_mem, g_io.is_rw_va, table, page, g_io.write_rw_mem, see, same, vw_mark_, g_io.log_flush, g_io.log_fn };
    vw_start(&g_vw_io, &g_vw, pid, base, vt_profile_get()->taa2u_rva, g_st.cfg.view_mark, g_st.cfg.view_pct != 100u || g_st.cfg.view_look, open);
}
/* The turn of what is new, one at a time: twenty seconds of play without a break with everything that was proven at work, and nothing else that is new or in the middle of something: not the minute after a new size
 * of the picture or after the settings at the start, not the saved graphics, not what is measured of one, not a capture. While it is new none of those begins. */
#define VIEW_STEADY_MS 20000u
static int fg_grab_active(void);
static int new_turn(unsigned long now) {
    const struct vt_config *c = &g_st.cfg;
    return g_fg_steady_ms >= VIEW_STEADY_MS && !c->render_mark && (!c->gfx_start_mark || g_rm.state == RM_OFF) && c->low_auto != 1u && !g_xom_gfx_dirty && !g_xom_gfx_verify &&
           !g_xom_auto_hand && g_gain.state != GN_BUSY && !fg_grab_active() && !vt_bridge_images_remade() && !lk_trial(&g_look, now) && !edges_new(now);
}
static int tint_turn(unsigned long now) { return new_turn(now) && !view_trying(); }
static int start_is_new(void) { return g_st.cfg.gfx_start_mark && g_rm.state != RM_OFF; }
static void view_poll(unsigned long now) {
    const struct vt_config *c = &g_st.cfg;
    if (!g_vw.pid || g_vw.pid != (uint32_t)g_st.game_pid || !g_io.log_fn) return;
    if ((c->view_pct << 1 | c->view_look) != g_vw_asked) {
        g_vw_asked = c->view_pct << 1 | c->view_look;
        vw_again(&g_vw);
    }
    vw_tick(&g_vw_io, &g_vw, c->view_pct, c->view_look, new_turn(now) && !tint_new(), he_plays(), now);
}
/* /api/status, "view": null where it cannot be chosen. state, why: enum vw_state and vw_why; want, look: view_pct and view_look; in: the per cent in the game now, 0 = its own; deg: the angle last seen */
int vt_bridge_view_json(char *buf, size_t cap) {
    if (g_st.is_pro || !(g_st.xom_mode || g_st.cfg.xom_seen) || (g_st.game_attached && vt_profile_get()->taa2u_rva != VR_FN))
        return snprintf(buf, cap, "null");
    return snprintf(buf, cap, "{\"state\":%u,\"why\":%u,\"want\":%u,\"look\":%u,\"in\":%u,\"deg\":%.1f,\"mark\":%u}", g_st.game_attached ? g_vw.state : 0u, g_st.game_attached ? g_vw.why : 0u,
                    g_st.cfg.view_pct, g_st.cfg.view_look, g_st.game_attached ? g_vw.pct : 0u, g_st.game_attached && vw_deg(g_vw.angle) ? (double)g_vw.angle : 0.0, g_st.cfg.view_mark);
}
static void vr_poll(unsigned long now) {
    const struct vt_build_profile *p = vt_profile_get();
    const int playing = g_st.xom_fg_active && g_xom_drawing && g_xom_last_execs;
    if (g_vr.pid && g_vr.pid == (uint32_t)g_st.game_pid && p->taa2u_rva == VR_FN) {
        vr_tick(&g_vr_io, &g_vr, p->taa2u_exec_vtable_rva, p->pssr_exec_vtable_rva, playing, now);
        if (playing) vr_remake_look();
    }
}
/* The upscaler's object is not where it was looked for in this copy (28-12-2026), but the game's motion vectors are as large as the picture it draws,
 * and our passes have their description: 2240x1260 there. Only a size of the game's own shape counts. */
static void draw_look(const struct fg_rt_ctx *c) {
    uint32_t td[4] = { 0u, 0u, 0u, 0u }, w, h;
    if (g_io.read_mem((uint32_t)g_st.game_pid, c->fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, (uint8_t *)td, sizeof(td)) != 0 || !td[0])
        return;
    w = ((td[2] & 0xfffu) << 2 | td[1] >> 30) + 1u;
    h = (td[2] >> 14 & 0x3fffu) + 1u;
    if (w < 640u || w > 3840u || w * 9u != h * 16u || h == g_draw_h)
        return;
    g_draw_h = h;
    if (g_io.log_fn)
        g_io.log_fn("INFO", "render: the game's vectors are %ux%u, and so is the picture it draws", w, h);
}
/* /api/status, "render": null where it cannot be chosen. h: the lines the game draws now, 0 = not known. */
int vt_bridge_render_json(char *buf, size_t cap) {
    if (g_st.is_pro || !(g_st.xom_mode || g_st.cfg.xom_seen) || (g_st.game_attached && vt_profile_get()->taa2u_rva != VR_FN))
        return snprintf(buf, cap, "null");
    return snprintf(buf, cap, "{\"state\":%u,\"h\":%u,\"want\":%u,\"fell\":%u}", g_st.game_attached ? g_vr.state : 0u,
                    g_st.game_attached ? g_vr.h ? g_vr.h : g_draw_h : 0u, vr_size(g_st.cfg.res_pct) * 36u, !!g_st.cfg.render_mark);
}

/* /api/status, "start": shadows and clouds at the start of the game (gfx_start=, vt_remake.h). state: enum rm_state, of this game or the last one; mark: 1 = tried,
 * and that game has not lasted a minute (yet). null where it cannot be chosen. */
int vt_bridge_start_json(char *buf, size_t cap) {
    if (g_st.is_pro || !(g_st.xom_mode || g_st.cfg.xom_seen) || (g_st.game_attached && vt_profile_get()->taa2u_rva != VR_FN))
        return snprintf(buf, cap, "null");
    return snprintf(buf, cap, "{\"state\":%u,\"want\":%u,\"mark\":%u}", g_rm.state, g_st.cfg.gfx_start, !!g_st.cfg.gfx_start_mark);
}

static int fg_copy_where(void) {
    if (!g_st.game_attached)
        return FG_AT_CLOSED;
    if (g_fg_old)
        return FG_AT_OLD;
    if (!g_st.cfg.fg || !(g_st.cfg.fg_mode & 1u))
        return FG_AT_OFF;
    return g_st.xom_fg_active && (g_st.fg_reg_state & FG_BUFFER_REGISTERED) ? FG_AT_RUNNING : FG_AT_LOADING;
}

/* /api/status, "session": what frame generation did since the settings, the step or the game changed last. It stays there
 * when the game closes, until the next one. */
int vt_bridge_session_json(char *buf, size_t cap) {
    return fg_sum_json(&g_fg_sum_all, g_fg_sum_what, g_fg_runtime, buf, cap);
}

/* /api/status, "copy": the counters that matter and one sentence for the user. What belonged to the trials of older versions says 0. */
int vt_bridge_copy_json(char *buf, size_t cap) {
    const struct vt_config *c = &g_st.cfg;
    const struct fg_copy *n = &g_fg_copy_now;
    const struct fg_guard *g = &g_fg_guard;
    const int where = fg_copy_where();
    uint32_t sh_open = 0u, sh_state = 0u, pace[3] = { 0u, 0u, 0u };
    char say[320];
    fg_copy_say(c, g, &g_fg_copy, where, fg_best_here(), say, sizeof(say));
#ifdef VT_HAS_SHKIT
    sh_open = g_fg_sh.open;
    sh_state = g_fg_sh.state;
    memcpy(pace, g_fg_sh.pace, sizeof(pace));
#endif
    return snprintf(buf, cap,
        "{\"old\":%d,\"step\":%u,\"live\":%u,\"state\":%u,\"what\":\"%s\",\"running\":%d,\"next\":0,\"proven\":%u,\"trial\":0,\"trial_left_s\":0,\"fell\":%u,"
        "\"play_s\":%u,\"memory\":%d,\"looked\":%u,\"odd\":%u,\"no_room\":%u,\"marked\":%u,\"copied\":%u,\"gpu_behind\":%u,\"own\":%u,\"newer\":%u,"
        "\"none\":%u,\"passes\":%u,\"words\":%u,\"moves\":%u,\"extra\":%u,\"changed_while_read\":%u,\"checked\":%u,\"content_ok\":%u,\"content_bad\":%u,"
        "\"stopped\":%u,\"wait_s\":0,\"moving_s\":%u,\"menus\":0,\"missing_pct\":0.00,\"short\":%u,\"hz\":%u,"
        "\"shaders\":%u,\"shaders_open\":%u,\"shaders_state\":%u,\"shaders_proven\":%u,\"shaders_trial\":0,\"shaders_pace\":[%u,%u,%u],\"say\":\"%s\"}",
        g_st.game_attached && g_fg_old, c->fg_copy, g_fg_copy.live, g_fg_copy.state, fg_copy_state_name[g_fg_copy.state], where == FG_AT_RUNNING, c->fg_best ? 4u : 0u, c->fg_fell ? 6u : 0u,      /* 6: "several games did not end well", the number that older pages know */
        g->play_ms / 1000u, g_fg_copy.extra == FG_COPY_BYTES, n->end[FG_COPY_LOOKED], n->end[FG_COPY_ODD], n->end[FG_COPY_NO_ROOM],
        n->end[FG_COPY_MARKED], n->end[FG_COPY_DONE], n->seq ? FG_COPY_BEHIND(n->seq, FG_COPY_NUM(fg_copy_last(n->label))) : 0u,
        n->stat[0], n->stat[1], n->stat[2], g_fg_copy.more.now, g_fg_copy.more.words, g_fg_copy.more.tail, g_fg_copy.more.why,
        g_fg_copy_probe.during[0] + g_fg_copy_probe.during[1], g_fg_copy_probe.runs, g_fg_copy.seen.good, g_fg_copy.seen.bad, g->stopped,
        g->moving_ms / 1000u, c->fg_odd, c->hz_seen, c->fg_shaders, sh_open, sh_state, c->fg_best ? VT_FG_SHADERS_DRAW | 16u : 0u, pace[0], pace[1], pace[2], say);
}
/* /api/status, "best": is all that was proven on, may it be, and why is it off? For one switch on the page: fg_now=1 puts all of it on again. */
int vt_bridge_best_json(char *buf, size_t cap) {
    const struct vt_config *c = &g_st.cfg;
    const uint32_t set = fg_best_set(c), here = !g_st.game_attached || fg_best_here();
    char end[256];
    fg_ended_text(end, sizeof(end));
    if (g_st.game_attached && c->fg && c->fg_queue && c->fg_best && !g_fg_q_table && !g_fg_q_blind && g_fg_q_looked > 3u && fg_best_here())
        snprintf(end, sizeof(end), "Fast GPU queue did not engage this session and stutter may occur. Close and reopen the game.");
    return snprintf(buf, cap, "{\"on\":%u,\"set\":%u,\"here\":%u,\"fell\":%u,\"odd\":%u,\"reopen\":%d,\"steady_s\":%u,\"say\":\"%s\"}", set == 31u && !c->fg_fell, set, here, c->fg_fell, c->fg_odd,
                    g_st.game_attached && c->fg_best && c->fg_copy && g_fg_copy.state == FG_COPY_S_NO_MEM, g_fg_steady_ms / 1000u,
                    end[0] ? end : !here ? "Only basic mode is supported on this console or display." : set == 31u ? "All enhancements active." : "Some enhancements are off.");
}

#ifdef VT_HAS_SHKIT
/* Are exactly the shaders at work that fg_shaders= asks for? */
static uint32_t fg_image_open(void) { return g_fg_sh.have && g_fg_sh.open == (g_st.cfg.fg_shaders & g_fg_sh.have); }
#endif
/* /api/status, "image" */
int vt_bridge_image_json(char *buf, size_t cap) {
    const struct vt_config *c = &g_st.cfg;
    uint32_t open = 0u;
#ifdef VT_HAS_SHKIT
    open = fg_image_open();
#endif
    return snprintf(buf, cap, "{\"part\":%u,\"parts\":3,\"on\":%u,\"phase\":0,\"trial\":0,\"good\":%u,\"cost\":0,\"minutes\":0,\"news\":0,\"say\":\"%s\"}", c->fg_image ? 3u : 0u, c->fg_image,
                    c->fg_best && c->fg_image ? VT_FG_SHADERS_DRAW : 0u, c->fg_fell ? "Off as a precaution; you can re-enable it." : !c->fg_image ? "Using basic image mode." :
                    c->fg_best && open && g_fg_copy.live == 4u ? "Enhanced image is active." : "Starts automatically in-game.");
}

/* ---- what is proven comes back quickly ----
 * At the beginning of every game the copies are looked for and checked again, and the shaders of the new image handed over again. One step every
 * half second made that 18 to 24 s (28 Dec 2026) and 7 to 9 s more. Nothing is asked less often: the same looks, recordings and judgements in a row
 * are needed, only the time between two steps is 100 ms. Not after any trouble, and for a minute of play at most. */
#define FG_HURRY_MS   100u
#define FG_HURRY_MOST 60000u
static uint32_t      g_fg_hurry_ms = 0u;        /* so long in this game */
static unsigned long g_fg_hurry_at = 0;         /* the last step in between */
static uint64_t      g_fg_hurry_buf = 0ull;     /* our memory, as the last whole step saw it; 0 = that one had nothing to do */
static int fg_hurry_may(void) {
    const struct vt_config *c = &g_st.cfg;
    return g_fg_hurry_buf && g_fg_hurry_ms < FG_HURRY_MOST && g_xom_drawing && fg_guard_step(c) == 4u && !g_fg_guard.stopped &&
           g_fg_copy.need <= 5u && !g_fg_copy.ill && g_fg_copy.cb_tries < 20u && g_fg_copy.state != FG_COPY_S_OFF && g_fg_copy.state < FG_COPY_S_ODD &&
           g_fg_copy.state != FG_COPY_S_NO_CB && g_fg_copy.state != FG_COPY_S_NO_MEM && g_fg_copy.state != FG_COPY_S_NO_FIT;
}

#ifdef VT_HAS_SHKIT
/* fg_shaders= (fg/fg_shkit.h): hands the new shaders to the game and opens them, only while the copies are in use.
 * Returns 1 when all that were asked for, and that this version has, are at work (have has no bits for the options). */
static uint32_t fg_shaders_poll(const struct fg_rt_ctx *c, unsigned long now) {
    uint32_t want = g_fg_copy.live == 4u ? fg_guard_shaders(&g_st.cfg) : 0u;
    char line[400];
    want |= want && g_fg_ui_in ? FG_SH_WANT_UI : 0u;
    /* Proven programs lie ready before the copies are: written and read back, but nothing is opened and no packet touched. */
    g_fg_sh.ahead = !want && fg_hurry_may();
    fg_sh_tick(&g_fg_sh, fg_sh_sources(), g_io.read_mem, g_io.write_mem, (uint32_t)g_st.game_pid, want, c->fg_buf_va, g_st.xom_fg_data_va);
    if (g_io.log_fn && (g_st.cfg.fg_shaders & VT_FG_SHADERS_DRAW) && (g_fg_sh.state != g_fg_sh.said || g_fg_sh.open != g_fg_sh_open_said) &&
        (g_fg_sh.state != FG_SH_S_LOADING || now - g_fg_sh_ms >= 10000u)) {
        g_fg_sh.said = g_fg_sh.state;
        g_fg_sh_open_said = g_fg_sh.open;
        g_fg_sh_ms = now;
        fg_sh_text(&g_fg_sh, line, sizeof(line));
        g_io.log_fn(g_fg_sh.state >= FG_SH_S_FOREIGN ? "WARN" : "INFO", "%s | fg_shaders=%u", line, g_st.cfg.fg_shaders);
    }
    return g_fg_sh.open && g_fg_sh.open == (want & g_fg_sh.have);
}
#endif

#define FG_COPY_KIT_VA (g_st.xom_fg_data_va + XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + FG_COPY_KIT_OFF)

/* Looks from outside, each a few ms, at most 45 (when no pass was at work for a while): is a copy a picture of the scene, does it stay as it is while a pass
 * reads it, and what does the game keep in the byte that ViceFX sets? */
static void fg_copy_looks(const struct fg_rt_ctx *c, unsigned long now) {
    static unsigned long content_ms, probe_ms, flag_ms, flag_try_ms;    /* the clock never goes back, also not between games */
    static uint32_t skips;
    uint32_t pid = (uint32_t)g_st.game_pid, lab[2], l0, *t, w, h, i, seq = 0u, fence = 0u;
    uint64_t cp_va = c->fg_buf_va + FG_SCRATCH_OFF + FG_COPY_OFF, fence_va = c->fg_buf_va + FG_SCRATCH_OFF + FG_FENCE_OFF;
    uint64_t seq_va = g_st.game_base + vt_profile_get()->fg_rt_ctx_rva + offsetof(struct fg_rt_ctx, pending_seq);
    char line[500];
    struct fg_copy_kit k;
    struct fg_probe before = g_fg_copy_probe;
    const int quick = fg_hurry_may() && g_fg_copy.live != 4u;       /* proven already: the three looks it waits for come first, half a second apart */
    if (g_fg_copy.idle || !g_fg_copy.cb)
        return;
    if (g_fg_copy_flag_step != g_fg_copy.live) {
        g_fg_copy_flag_step = g_fg_copy.live;
        memset(&g_fg_copy_flag, 0, sizeof(g_fg_copy_flag));
    }
    if (!quick && g_fg_copy_flag.looks < 12u && now - flag_ms >= 3000u && now - flag_try_ms >= 900u) {    /* the other looks get every second turn */
        flag_try_ms = now;
        if (fg_copy_flag_look(&g_fg_copy_flag, g_io.read_mem, fg_probe_nap, pid, cp_va, g_fg_copy.cb))
            flag_ms = now;
        else
            return;
        if (g_fg_copy_flag.looks == 12u) {
            fg_copy_flag_text(&g_fg_copy_flag, g_fg_copy_flag_step, line, sizeof(line));
            g_io.log_fn("INFO", "%s", line);
        }
        return;
    }
    if (g_fg_copy.kind != 3u || g_io.read_mem(pid, FG_COPY_KIT_VA, (uint8_t *)&k, sizeof(k)) != 0 || k.key[0] == ~0u)
        return;                                     /* no copies are being made */
    if (now - content_ms >= (quick ? 500u : g_fg_copy.seen.good < 30u ? 2000u : 10000u)) {
        content_ms = now;
        fg_copy_look(g_io.read_mem, pid, &k, cp_va, &g_fg_copy.seen);
        return;
    }
    if (g_fg_copy_probe.runs >= FG_PROBE_RUNS || g_fg_copy_probe.tries >= FG_PROBE_RUNS * 8u ||
        now - probe_ms < 2000u || !fg_pass_on(pid, seq_va, fence_va, &skips, FG_PROBE_SKIPS))
        return;
    probe_ms = now;
    /* Which copy: asked while a pass is reading it. Before that the copy of the next frame may be the one to come. */
    for (i = 0u; i < 90u; i++) {
        if (g_io.read_mem(pid, seq_va, (uint8_t *)&seq, 4u) != 0 || g_io.read_mem(pid, fence_va, (uint8_t *)&fence, 4u) != 0)
            return;
        if (seq > 1u && fence == seq - 1u)
            break;
        fg_probe_nap(300u);
    }
    if (i == 90u || g_io.read_mem(pid, cp_va, (uint8_t *)lab, sizeof(lab)) != 0) {
        g_fg_copy_probe.tries++;
        return;
    }
    l0 = fg_copy_last(lab);
    t = &k.image[l0 & 1u][FG_COPY_DESC_OFF / 4u + 16u];
    w = (((t[2] & 0xfffu) << 2) | (t[1] >> 30)) + 1u;
    h = ((t[2] >> 14) & 0x3fffu) + 1u;
    fg_probe_run(&g_fg_copy_probe, g_io.read_mem, fg_probe_nap, pid, seq_va, fence_va, t, t + 8, w * h * 2u);
    /* Another copy finished meanwhile: that pass may have read the other set. Not an answer. */
    if (g_io.read_mem(pid, cp_va, (uint8_t *)lab, sizeof(lab)) != 0 || fg_copy_last(lab) != l0) {
        before.tries++;
        g_fg_copy_probe = before;
    } else if (g_fg_copy_probe.runs != before.runs && (g_fg_copy_probe.runs == 8u || g_fg_copy_probe.runs == FG_PROBE_RUNS)) {
        fg_probe_text(&g_fg_copy_probe, line, sizeof(line));
        g_io.log_fn("INFO", "fg_copy, the copies themselves: %s", line);
    }
}

/* One step every 500 ms. In the log: a line when something changes, every 30 s at first and every 5 minutes later. */
static void fg_copy_poll(const struct fg_rt_ctx *c, unsigned long now) {
    uint32_t stage = g_st.cfg.fg && g_st.cfg.fg_mode && c->exec_mode == 6u && (c->reg_state & FG_BUFFER_REGISTERED) && !g_fg_old &&
                     !g_fg_guard.stopped ? fg_guard_step(&g_st.cfg) : 0u, r;
    uint32_t live = g_fg_copy.live, pid = (uint32_t)g_st.game_pid, passes;
    uint32_t ms = g_fg_copy_tick_ms && now > g_fg_copy_tick_ms ? (uint32_t)(now - g_fg_copy_tick_ms) : 0u;
    struct fg_copy cp;
    char line[500];
    g_fg_copy_tick_ms = now;
    if (!g_io.write_mem)
        return;
    g_fg_hurry_buf = stage == 4u ? c->fg_buf_va : 0ull;
    if (stage || g_fg_copy.state != FG_COPY_S_OFF) {
        const uint32_t waited = g_fg_copy.cb_wait;
        /* copies between the passes of the upscaler too (Focus): proven as well */
        g_fg_copy.more.known = stage >= 4u;
        g_fg_copy.more.hold = stage < 4u;
        g_st.fg_copy_state = fg_copy_tick(&g_fg_copy, g_io.read_mem, g_io.write_mem, pid, stage, c->fg_buf_va, FG_COPY_KIT_VA, &cp);
        g_fg_copy_now = cp;
        if (!g_xom_drawing && g_st.fg_copy_state == FG_COPY_S_SEARCH)
            g_fg_copy.cb_wait = waited;                 /* a menu has nothing to find: a long pause is no reason to give up */
        if (stage && (passes = fg_copy_shape(g_io.read_mem, pid, &cp)) != 0u) {
            if (passes == FG_COPY_PASSES) g_fg_copy.shape_ok++;
            else                          g_fg_copy.shape_other++;
        }
        if ((g_fg_copy.live == 4u) != (live == 4u))
            push_fg_ctrl_to_game(&g_st);                /* the copies start or stop being used */
        /* Another number of passes, or copies in such recordings begin or end: what it looks like, for the first of them whole */
        if (g_fg_copy.more.news && g_io.log_fn && g_fg_more_lines < 40u) {
            const uint32_t whole = (g_fg_copy.more.news & 1u) && g_fg_copy.more.now != FG_COPY_PASSES && g_fg_more_whole < 4u;
            g_fg_more_lines++;
            for (r = 0u; r < (whole ? 3u : 1u); r++) {
                fg_copy_more_text(&g_fg_copy, r, line, sizeof(line));
                g_io.log_fn("INFO", "%s", line);
            }
            if (whole && fg_copy_dump(g_io.read_mem, pid, &cp, line, sizeof(line)) > 0)
                g_io.log_fn("INFO", "%s", line);
            g_fg_more_whole += whole;
        }
        g_fg_copy.more.news = 0u;
    }
#ifdef VT_HAS_SHKIT
    fg_shaders_poll(c, now);
#endif
    if (fg_guard_play(&g_fg_guard, stage, ms < 1000u ? ms : 1000u, &g_fg_copy, g_fg_moving)) {
        if (g_io.log_fn) {                              /* the counters as they are now: the next step wipes them */
            fg_copy_text(&g_fg_copy, &g_fg_copy_now, line, sizeof(line));
            g_io.log_fn("WARN", "fg_copy: stopped itself in this game: %s. The next game tries again | %s", fg_copy_state_name[g_fg_copy.state], line);
        }
        push_fg_ctrl_to_game(&g_st);
        tv_say_as(TV_DANGER, "ViceLua Tuner: enhanced image paused automatically in this session.\nRunning in basic mode; will retry next launch.", now);
        return;                                         /* from the next step on nothing of it is at work, until the game is opened again */
    }
    g_fg_layer_buf = g_fg_copy.live ? c->fg_buf_va : 0ull;
    if (!g_io.log_fn || (!stage && g_fg_copy.said == g_fg_copy.state))
        return;
    if (g_fg_copy.state != g_fg_copy.said) {            /* menus come and go: not a line for each */
        int calm = g_fg_copy.state < FG_COPY_S_ODD && (g_fg_copy.state == FG_COPY_S_IDLE || g_fg_copy.said == FG_COPY_S_IDLE);
        if (!calm || now - g_fg_copy_ms >= 20000u) {
            g_fg_copy.said = g_fg_copy.state;
            g_fg_copy_lines = 0u;
            g_fg_copy_ms = 0u;
        }
    }
    if (g_fg_copy_ms == 0u || now - g_fg_copy_ms >= (g_fg_copy_lines < 10u ? 30000u : 300000u)) {
        g_fg_copy_ms = now;
        g_fg_copy_lines++;
        fg_copy_text(&g_fg_copy, &g_fg_copy_now, line, sizeof(line));
        g_io.log_fn(fg_guard_trouble(g_fg_copy.state) ? "WARN" : "INFO", "%s", line);
        if (g_fg_copy.state == FG_COPY_S_NO_CB && g_fg_copy_lines == 1u &&
            fg_copy_hunt(far_read, pid, g_fg_copy_now.self, line, sizeof(line)) > 0)     /* 128 words of the game, each taken for an address */
            g_io.log_fn("WARN", "%s", line);
#ifdef VT_HAS_SHKIT
        if (g_fg_sh.pace[0] + g_fg_sh.pace[1] + g_fg_sh.pace[2])
            g_io.log_fn("INFO", "fg_shaders: the small pass knew the pace of the vectors in %u looks, not in %u, refused the copy of the "
                        "frame before in %u | last %08x", g_fg_sh.pace[0], g_fg_sh.pace[1], g_fg_sh.pace[2], g_fg_sh.last);
#endif
    }
    /* what the upscaler records, a few times: the shape everything here depends on */
    if (stage && g_fg_copy_now.up0 && g_fg_copy_dumps < 3u &&
        fg_copy_dump(g_io.read_mem, pid, &g_fg_copy_now, line, sizeof(line)) > 0) {
        g_fg_copy_dumps++;
        g_io.log_fn("INFO", "%s", line);
    }
    if (stage && FG_COPY_LOOKS)
        fg_copy_looks(c, now);
}

/* A step in between, see fg_hurry_may(): only the copies and the handing over. All the others keep their half second. */
static int fg_hurry_wants(void) {
#ifdef VT_HAS_SHKIT
    return fg_hurry_may() && (g_fg_copy.live != 4u || g_fg_sh.state == FG_SH_S_LOADING);
#else
    return fg_hurry_may() && g_fg_copy.live != 4u;
#endif
}
static int fg_hurry(unsigned long now) {
    struct fg_rt_ctx c;
    struct fg_copy cp;
    const uint32_t waited = g_fg_copy.cb_wait, tries = g_fg_copy.cb_tries, live = g_fg_copy.live;
    memset(&c, 0, sizeof(c));
    g_fg_hurry_ms += FG_HURRY_MS;
    if (!g_io.write_mem || g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + vt_profile_get()->fg_rt_ctx_rva, (uint8_t *)&c, sizeof(c)) != 0 ||
        !(c.reg_state & FG_BUFFER_REGISTERED) || c.exec_mode != 6u || c.fg_buf_va != g_fg_hurry_buf)
        return 0;
    if (live != 4u) {
        g_st.fg_copy_state = fg_copy_tick(&g_fg_copy, g_io.read_mem, g_io.write_mem, (uint32_t)g_st.game_pid, 4u, c.fg_buf_va, FG_COPY_KIT_VA, &cp);
        g_fg_copy_now = cp;
        /* When it gives up is counted in half seconds: these steps do not bring that nearer. */
        g_fg_copy.cb_wait = g_fg_copy.cb_wait > waited ? waited : g_fg_copy.cb_wait;
        g_fg_copy.cb_tries = g_fg_copy.cb_tries > tries ? tries : g_fg_copy.cb_tries;
        if (g_fg_copy.live == 4u) {
            push_fg_ctrl_to_game(&g_st);
            return 1;                           /* the whole step now: the shaders, and the packets of the masks before anything opens */
        }
        if (FG_COPY_LOOKS)
            fg_copy_looks(&c, now);
    }
#ifdef VT_HAS_SHKIT
    fg_shaders_poll(&c, now);
#endif
    return 0;
}

/* Is he closing the game? (fg_end_see) */
static void fg_end_poll(unsigned long now) {
    const uint32_t ms = g_fg_end_ms && now > g_fg_end_ms ? (uint32_t)(now - g_fg_end_ms) : 0u;
    g_fg_end_ms = now;
    fg_end_see(&g_fg_guard, ms, g_xom_drawing || (g_fg_copy.have && !g_fg_copy.idle), g_st.shm.frame_count);
}

/* ---- fg_measure= (fg_trace.h): only reads, and nothing in the game waits for it ---- */
#ifdef HOST_TEST
const char *vt_bridge_test_trace = NULL;
#define TRACE_FILE (vt_bridge_test_trace ? vt_bridge_test_trace : VT_TRACE_PATH)
#else
#define TRACE_FILE VT_TRACE_PATH
#endif

static uint32_t fg_trace_runtime(void) {        /* the ones whose numbers this version can read */
    return g_fg_old ? 0u : strcmp(g_fg_runtime, "60 Hz") == 0 ? 2u : strcmp(g_fg_runtime, "full") == 0 ? 1u : 0u;
}
static int fg_trace_can(void) {
    return g_st.game_attached && g_st.xom_mode && g_st.xom_fg_active && g_io.read_mem &&
           !g_st.hz120_active && fg_trace_runtime() != 0u;
}
static int fg_trace_wanted(void) { return g_st.cfg.fg_measure && fg_trace_can(); }
/* Its fast looks, some 220 reads a second, stop by themselves after two minutes of play. fg_measure=1 sent by hand asks for ten minutes more. Nothing of it is taken out of the game: the queue stays, and the
 * clock in the passes too. With Frame Generation off they go on: then they are the only way to know the lag. */
#define FG_REST_AFTER_MS 120000u
#define FG_REST_MORE_MS  600000u
static int fg_trace_tries(void) {
    return fg_trace_wanted() && (g_fg_quiet_ms < FG_REST_AFTER_MS || g_fg_more_ms || !g_st.cfg.fg || !g_st.cfg.fg_mode);
}
static int view_trying(void);                    /* the view is being looked at or is new (vt_view.h): nothing else that is new begins meanwhile */
static int rec_on(void);                         /* fg_rec_bridge.h: a recording keeps them going, whatever fg_measure= says */
static int fg_trace_fast(void) { return fg_trace_tries() || (rec_on() && fg_trace_can()); }
static void rec_look(unsigned long now);
static struct fg_trace_more *rec_more(void);
static void fg_trace_said(const char *level) {
    char line[900];
    if (g_fg_trace.w.seen && g_io.log_fn) {
        fg_trace_step_text(&g_fg_trace, line, sizeof(line));
        g_io.log_fn(level, "%s", line);
    }
    fg_trace_text(&g_fg_trace, line, sizeof(line));
    g_fg_trace.c.said = g_fg_trace.c.kind;
    g_fg_trace.w.said = g_fg_trace.w.kind;
    if (g_io.log_fn)
        g_io.log_fn(level, "%s", line);
}
static void fg_trace_stop(void) {
    if (!g_fg_trace.active)
        return;
    fg_trace_end(&g_fg_trace, now_ms());
    fg_trace_said(g_fg_trace.errors ? "WARN" : "INFO");
}
/* One look, about every 12 ms. */
static uint32_t fg_keep_said(void);
static int fg_pace_acts(const struct vt_state *st);
static uint32_t fg_pace_now(const struct vt_state *st);
static void fg_trace_poll(void) {
    const struct vt_config *f = &g_st.cfg;
    unsigned long now = now_ms();
    uint32_t open = 0u, errors = g_fg_trace.errors;
    g_fg_trace_ms = now;
    if (!fg_trace_fast()) {
        fg_trace_stop();
        return;
    }
    if (!g_fg_trace.active) {
        fg_trace_begin(&g_fg_trace, TRACE_FILE, xom_fg_build_id(), (uint32_t)time(NULL), now);
        if (g_io.log_fn)
            g_io.log_fn("INFO", "fg_measure: on, writes the times of every frame to %s (2 MiB at most, the oldest go first)", TRACE_FILE);
    }
    if (rec_on() && !g_fg_trace.more)
        fg_trace_tee_from(&g_fg_trace, rec_more());
#ifdef VT_HAS_SHKIT
    open = g_fg_sh.open;
#endif
    const struct fg_trace_set set = { {
        (uint8_t)f->fg, (uint8_t)f->fg_mode, (uint8_t)f->reflex, (uint8_t)g_fg_copy.live, (uint8_t)f->fg_shaders, (uint8_t)open,
        (uint8_t)(f->fg_early | (fg_pace_acts(&g_st) ? f->fg_even : 0u) << 1), (uint8_t)f->atw, (uint8_t)f->low_shadows, (uint8_t)f->low_reflections, (uint8_t)f->low_volumetric,
        (uint8_t)f->low_bvh, (uint8_t)f->lod_scale, (uint8_t)fg_trace_runtime(), (uint8_t)(g_st.hz120_active != 0) }, (uint8_t)(fg_pace_now(&g_st) | fg_keep_said()) };
    const struct fg_lag_what what = { (uint8_t)(!f->fg ? 0u : f->fg_mode ? 1u : 2u), (uint8_t)f->fg_mode, (uint8_t)g_fg_copy.live,
                                      (uint8_t)(!f->fg || !f->fg_mode ? 0u : fg_keep_can(&g_st) ? 16u : fg_pace_now(&g_st)) };
    g_fg_trace.lag = &g_fg_lag;
    g_fg_trace.what = what;
    /* found by the live FPS number; right behind the first float of floor_va is the game's smallest step */
    g_fg_trace.w.timer_va = g_xom_fwtimer_rva ? g_st.game_base + g_xom_fwtimer_rva : 0ull;
    g_fg_trace.w.floor_va = vt_profile_get()->g_min_frame_sec_rva ? g_st.game_base + vt_profile_get()->g_min_frame_sec_rva : 0ull;
    if (fg_trace_look(&g_fg_trace, g_io.read_mem, (uint32_t)g_st.game_pid, g_st.game_base + vt_profile_get()->fg_rt_ctx_rva,
                      fg_trace_runtime() == 2u ? FG_SH_DESC_SHIFT : 8u, &set, now) && rec_on())
        rec_look(now);
    if (fg_trace_news(&g_fg_trace))
        fg_trace_said("INFO");
    if (g_fg_lag_said != g_fg_lag.closed) {
        char line[320];
        g_fg_lag_said = g_fg_lag.closed;
        fg_lag_text(&g_fg_lag.old[0], line, sizeof(line));
        if (g_io.log_fn)
            g_io.log_fn("INFO", "%s", line);
    }
    if (g_fg_trace.errors && !errors && g_io.log_fn)
        g_io.log_fn("WARN", "fg_measure: could not write %s (disk full?); it tries again", TRACE_FILE);
}
/* ---- fg_queue= (fg_queue.h): where do the long passes wait, and does another queue help? ---- */
/* fn: SubmitAcb, as the runtime in the game calls it; lo, hi: the data behind its code */
#ifdef HOST_TEST
uint64_t vt_bridge_test_agc[3] = { 0ull, 0ull, 0ull };
static int fg_agc_data(uint64_t *fn, uint64_t *lo, uint64_t *hi) {
    *lo = vt_bridge_test_agc[0];
    *hi = vt_bridge_test_agc[1];
    *fn = vt_bridge_test_agc[2];
    return *lo != 0ull;
}
#else
static int fg_agc_data(uint64_t *fn, uint64_t *lo, uint64_t *hi) {
    *fn = *lo = *hi = 0ull;
    return g_io.read_mem((uint32_t)g_st.game_pid, g_st.xom_fg_data_va + XOM_FG_SYMS_PAGE_OFF + offsetof(struct fg_rt_syms, fn_agc_compute),
                         (uint8_t *)fn, 8u) == 0 && xom_agc_data((uint32_t)g_st.game_pid, *fn, lo, hi);
}
#endif
/* The table is not there. Which memory the driver has, how much of it could be read, and what in it is built like a table: up to
 * eight lines in the log, from one look of at most 1 MiB. Nothing is done with it. */
static void fg_queue_look(uint32_t pid, uint64_t fn, uint64_t lo, uint64_t hi, uint32_t seq, unsigned long now) {
    struct fg_ql_guess g[FG_QL_GUESS];
    struct fg_ql_load o;
    struct fg_ql_lib lib;
    static const uint32_t show[3] = { 0u, 7u, FG_LANE_ALWAYS - FG_Q_FIRST };     /* on 13.00: the game's, nobody's, ours */
    char line[480];
    uint8_t *b;
    uint32_t k, n, len;
    if (!g_io.log_fn || !g_io.map_fn)
        return;
    g_edges_maps = g_io.map_fn(pid, g_edges_map, EDGES_MAPS);
    g_edges_map_ms = now_ms();
    if (!fg_ql_lib(g_edges_map, g_edges_maps, fn, &lib)) {
        g_io.log_fn("INFO", "fg_queue: look: SubmitAcb 0x%llx, %d pieces of memory, %s (0x%llx..0x%llx, next 0x%llx)", (unsigned long long)fn, g_edges_maps,
                    !lib.code.hi ? "it is in none of them" : lib.next.hi && xom_range_is_forbidden(lib.next.lo, lib.next.hi - lib.next.lo) ?
                    "its data is too near to 0x800000000, where ViceLua Tuner never reads: not in this game" : "nothing behind its code", (unsigned long long)lib.code.lo, (unsigned long long)lib.code.hi, (unsigned long long)lib.next.lo);
        return;
    }
    fg_ql_lib_text(&lib, fn, lo, hi, line, sizeof(line));
    g_io.log_fn("INFO", "%s", line);
    if (!(b = (uint8_t *)malloc(FG_QL_MOST)))
        return;
    len = fg_ql_load(g_io.read_mem, pid, &lib, b, &o);
    n = fg_ql_find(b, len, o.at, g);
    g_io.log_fn("INFO", "fg_queue: look: %u KiB of data, %u pages: %u refused, %u came back untouched, %u only in part, %u hold only zeros | built like a table: %u%s", len / 1024u,
                o.pages, o.refused, o.untouched, o.cut, o.zero, n, n ? "" : ", so no 16 entries at equal steps of up to 0x400 bytes");
    if (!n) {
        uint64_t apart;
        uint32_t at = 0u;
        k = fg_ql_row(b, len, g_edges_map, g_edges_maps, lib.code.lo, o.at + len, &at, &apart);
        g_io.log_fn("INFO", "fg_queue: look: the longest row of addresses of other data: %u, at 0x%llx, the first one 0x%llx, 0x%llx apart (0: not evenly)", k,
                    (unsigned long long)(o.at + at), (unsigned long long)(k ? fg_q_u64(b + at) : 0ull), (unsigned long long)apart);
    }
    for (k = 0u; k < n; k++) {
        fg_ql_guess_text(&g[k], fn, line, sizeof(line));
        g_io.log_fn("INFO", "%s", line);
    }
    /* The words only of the one that can be it: enough entries for the queues, and one that says so itself before any other. */
    for (k = 0u; k + 1u < n && g[k].self == FG_QL_NONE; k++) { }
    if (n && g[k].self == FG_QL_NONE)
        k = 0u;
    if (n) {
        const struct fg_ql_guess *q = &g[k];
        const uint64_t at = q->at - o.at;
        g_fg_ql.done = 1u;
        g_fg_ql.g = *q;
        g_fg_ql.kept = q->n < FG_QL_KEEP / q->entry ? q->n : FG_QL_KEEP / q->entry;
        while (g_fg_ql.kept && at + (uint64_t)g_fg_ql.kept * q->entry > len)
            g_fg_ql.kept--;
        g_fg_ql.seq = seq;
        g_fg_ql.ms = now;
        memcpy(g_fg_ql_was, b + at, g_fg_ql.kept * q->entry);
        for (k = 0u; k < 3u; k++)
            if (show[k] < g_fg_ql.kept) {
                fg_ql_words(b + at + show[k] * q->entry, q->entry, (q->first == FG_QL_NONE ? 0u : q->first) + show[k], line, sizeof(line));
                g_io.log_fn("INFO", "%s", line);
            }
    }
    free(b);
}
/* Ten seconds later: which words grew. Ours are in 48, and the driver counts them there. */
static void fg_queue_look_again(uint32_t pid, uint32_t seq, unsigned long now) {
    static uint8_t b[FG_QL_KEEP];
    const struct fg_ql_guess *q = &g_fg_ql.g;
    const uint32_t kept = g_fg_ql.kept, len = kept * q->entry;
    uint32_t k, n, lines = 0u;
    char line[480];
    g_fg_ql.kept = 0u;
    memset(b, 0, sizeof(b));
    for (k = 0u; k < len; k += n) {
        n = FG_QL_PAGE - (uint32_t)((q->at + k) & (FG_QL_PAGE - 1u));
        n = n < len - k ? n : len - k;
        if (g_io.read_mem(pid, q->at + k, b + k, n) != 0) {
            if (g_io.log_fn)
                g_io.log_fn("INFO", "fg_queue: look: it could not be read again, so what moves in it is not known");
            return;
        }
    }
    if (!g_io.log_fn)
        return;
    g_io.log_fn("INFO", "fg_queue: look: %lu.%lu s later, with %u passes of ours in 48:", (now - g_fg_ql.ms) / 1000u, (now - g_fg_ql.ms) % 1000u / 100u, seq - g_fg_ql.seq);
    for (k = 0u; k + 8u <= q->entry && lines < 6u; k += 8u)
        if (fg_ql_moved(g_fg_ql_was, b, q, kept, k, line, sizeof(line))) {
            g_io.log_fn("INFO", "%s", line);
            lines++;
        }
    if (!lines)
        g_io.log_fn("INFO", "fg_queue: look: nothing in it moved, so it does not count what is sent");
}
/* The queue that was proven failed once: over for this game, and the next one asks it again. Only when that one fails too, without this much good play in
 * between, is it given up for good: without it there are about a hundred repeated images a minute, and nobody would know why. fg_queue_closes says so meanwhile. */
#define FG_QUEUE_WELL_MS 1200000u
static uint32_t g_fg_q_well_ms;
static void fg_queue_reset(void) {              /* another game */
    memset(&g_fg_qt, 0, sizeof(g_fg_qt));
    memset(&g_fg_q_a, 0, sizeof(g_fg_q_a));
    memset(&g_fg_q_b, 0, sizeof(g_fg_q_b));
    memset(&g_fg_ql, 0, sizeof(g_fg_ql));
    g_fg_q_table = g_fg_q_subs = g_fg_q_mine_subs = 0ull;
    g_fg_q_blind = 0u;
    g_fg_q_mine = g_fg_q_mine_new = 0u;
    g_fg_q_well_ms = 0u;
    g_fg_q_good_ms = g_fg_q_looked = g_fg_q_lines = g_fg_q_seq = g_fg_q_tick = g_fg_q_extra = 0u;
    g_fg_q_ms = g_fg_q_said_ms = g_fg_q_tick_ms = 0;
    g_fg_trace.clocks = 0u;
}
/* Is everything there that it needs? In Focus our passes ran in that queue without copies too, for minutes. */
static uint32_t fg_queue_able(void) {
    const struct vt_config *c = &g_st.cfg;
    return c->fg && (c->fg_mode & 1u) && c->fg_best && c->fg_queue_dead < FG_QUEUE_DEAD_MOST && (g_fg_q_table != 0ull || g_fg_q_blind);
}
static void fg_queue_say(const char *level, const char *what) {
    if (g_io.log_fn)
        g_io.log_fn(level, "fg_queue: %s | queue %02x, %u of %u words came back", what, g_fg_qt.queue, g_fg_qt.probes, FG_QT_PROBES);
}
/* 29-12-2026, three starts in some twenty: the system put libSceAgcDriver right behind 0x800000000 (code 0x800384000), where nothing of ViceLua Tuner ever reads, so
 * the table of its queues was not looked at, the other queue was not asked, and images came late until the game was opened again. The table only says who else
 * sends to a queue, and in every game on record nobody but us has sent to 2f; that the queue works is what the ten words say, and they need no table. So in such
 * a game the queue is asked all the same. From the memory map alone: nothing is read for it, and what the door refuses stays refused. 1 = that is the case. */
static uint32_t fg_queue_beside(uint32_t pid, uint64_t fn) {
    struct fg_ql_lib lib;
    if (!fn || !g_io.map_fn)
        return 0u;
    g_edges_maps = g_io.map_fn(pid, g_edges_map, EDGES_MAPS);
    g_edges_map_ms = now_ms();
    if (g_edges_maps <= 0 || fg_ql_lib(g_edges_map, g_edges_maps, fn, &lib) || !lib.code.hi)
        return 0u;
    /* the piece right behind its code (not one a megabyte further on, and not an entry that makes no sense), and that piece inside the window itself (review of 29-12) */
    if (lib.next.hi <= lib.next.lo || lib.next.lo < lib.code.hi || lib.next.lo - lib.code.hi > 0x100000ull || lib.next.lo >= XOM_SIGTRAMP_GUARD_HI || lib.next.hi <= XOM_SIGTRAMP_GUARD_LO)
        return 0u;
    if (g_io.log_fn)
        g_io.log_fn("NOTE", "fg_queue: in this game the driver lies beside 0x800000000 (SubmitAcb 0x%llx, code 0x%llx..0x%llx, then 0x%llx): its table is not read, and queue %02x is asked with its ten words all the same",
                    (unsigned long long)fn, (unsigned long long)lib.code.lo, (unsigned long long)lib.code.hi, (unsigned long long)lib.next.lo, FG_BEST_QUEUE);
    return 1u;
}
/* Nobody has used it, or nobody but us. */
static uint32_t fg_queue_quiet(const struct fg_q_look *l, uint32_t q) {
    return fg_q_idle(l, q) || (q == g_fg_q_mine && !g_fg_q_mine_new && l->subs[q - FG_Q_FIRST] == g_fg_q_mine_subs);
}
/* Every half second, after the copies and the shaders had their turn. */
static void fg_queue_poll(const struct fg_rt_ctx *c, unsigned long now) {
    const uint32_t pid = (uint32_t)g_st.game_pid;
    const uint64_t lane_va = g_st.xom_fg_data_va + FG_LANE_PAGE_OFF, sc = c->fg_buf_va + FG_SCRATCH_OFF;
    uint32_t measure = (uint32_t)fg_trace_wanted(), ms = g_fg_q_tick_ms && now > g_fg_q_tick_ms ? (uint32_t)(now - g_fg_q_tick_ms) : 0u, queue, clocks;
    struct vt_config *f = &g_st.cfg;
    struct fg_qt_now n;
    struct fg_q_look l;
    enum fg_qt_do d;
    char line[512];
    g_fg_q_tick_ms = now;
    memset(&n, 0, sizeof(n));
    g_fg_trace.clocks = 0u;
    if (!g_fg_only60 || g_fg_old || !g_io.write_mem || !c->fg_buf_va || !(c->reg_state & FG_BUFFER_REGISTERED) || !g_st.xom_fg_data_va ||
        g_io.read_mem(pid, lane_va, (uint8_t *)&n.lane, sizeof(n.lane)) != 0 || n.lane.magic != FG_LANE_MAGIC)
        return;
    /* The GPU's clock in every pass, also when nobody reads it: two words written by the GPU, and so the packets are those of all the evenings in which this was proven */
    if (g_xom_drawing && ms < 2000u && c->pending_seq != g_fg_q_tick_seq)
        g_fg_q_good_ms += ms;
    g_fg_q_tick_seq = c->pending_seq;
    clocks = f->fg_best && g_fg_q_good_ms >= 1000u;
    if (n.lane.clocks != clocks)
        g_io.write_mem(pid, lane_va + offsetof(struct fg_lane, clocks), (const uint8_t *)&clocks, 4u);
    else
        g_fg_trace.clocks = clocks;             /* since half a second ago at least: both tables have their times */

    /* who uses which queue */
    const uint32_t soon = f->fg_queue && f->fg_best ? 3u : 0u;  /* three more looks, at once: without that queue long passes repeat images */
    if (!g_fg_q_table && g_fg_q_looked < 3u + soon && (measure || f->fg_queue) && g_xom_drawing &&
        (g_fg_q_looked < soon ? g_fg_q_good_ms >= 2000u * (g_fg_q_looked + 1u) : now - g_fg_attach_ms >= 30000u * (g_fg_q_looked - soon + 1u))) {
        uint64_t fn, lo, hi;
        g_fg_q_looked++;
        if (fg_agc_data(&fn, &lo, &hi))
            g_fg_q_table = fg_q_find(g_io.read_mem, pid, lo, hi);
        if (g_io.log_fn && g_fg_q_table)
            g_io.log_fn("INFO", "fg_queue: the driver's table of queues is at 0x%llx, %lld bytes from SubmitAcb", (unsigned long long)g_fg_q_table, (long long)(g_fg_q_table - fn));
        else if (g_io.log_fn)
            g_io.log_fn("INFO", "fg_queue: no table of queues found in the driver");
        if (!g_fg_q_table && soon && fg_queue_beside(pid, fn)) {
            g_fg_q_blind = 1u;
            g_fg_q_looked = 3u + soon;          /* no more looks: they would be refused the same way */
        }
        /* It does not go in at this start (its memory lies beside the forbidden zone, or is built otherwise): images come late all the time until the game is opened again. Said once */
        if (!g_fg_q_table && !g_fg_q_blind && soon && g_fg_q_looked == soon + 1u && fg_best_here())
            tv_out(TV_MATTERS, "ViceLua Tuner. Fast GPU queue did not engage this time.\nClose and reopen the game.");
        if (!g_fg_q_table && !g_fg_q_blind && !g_fg_ql.done && g_fg_q_looked > soon && g_fg_q_looked != 2u + soon)      /* the first time, and once more a minute later if nothing was there */
            fg_queue_look(pid, fn, lo, hi, c->pending_seq, now);
    }
    if (g_fg_ql.kept && g_xom_drawing && now - g_fg_ql.ms >= 10000u)
        fg_queue_look_again(pid, c->pending_seq, now);
    if (g_fg_q_table && (measure || f->fg_queue) && (now - g_fg_q_ms >= 10000u || g_fg_qt.phase >= FG_QT_PROBE)) {
        uint32_t seq = c->pending_seq;
        if (!fg_q_read(g_io.read_mem, pid, g_fg_q_table, &l)) {
            g_fg_q_table = 0ull;                /* it is another thing now: nothing more of it in this game */
            g_fg_q_looked = 6u;
        } else {
            /* Our own count of passes from the same moment as the driver's. c was read when this turn began, and a turn that saves the settings waits
             * for the disk: on 28-12-2026, 12:40:38, the passes sent meanwhile were taken for somebody else's, and the queue was given up for that game. */
            uint32_t fresh = 0u;
            if (g_io.read_mem(pid, g_st.game_base + vt_profile_get()->fg_rt_ctx_rva + offsetof(struct fg_rt_ctx, pending_seq), (uint8_t *)&fresh, 4u) == 0 && fresh - seq < 600u)
                seq = fresh;
            if (g_fg_qt.phase >= FG_QT_PROBE && g_fg_qt.queue) {
                g_fg_q_mine = g_fg_qt.queue;
                g_fg_q_mine_new = 2u;           /* this look, and the first one after we left it */
            }
            if (g_fg_q_mine_new) {
                g_fg_q_mine_new--;
                g_fg_q_mine_subs = l.subs[g_fg_q_mine - FG_Q_FIRST];
            }
            if (now - g_fg_q_ms >= 10000u) {
                if (g_fg_q_ms && now - g_fg_q_ms < 30000u) {
                    uint32_t at = g_fg_qt.on ? g_fg_qt.queue : FG_LANE_ALWAYS;
                    g_fg_q_a = g_fg_q_b;
                    fg_trace_queues(&g_fg_trace, &g_fg_q_a, &l, at, seq - g_fg_q_seq, (uint32_t)(now - g_fg_q_ms), now);
                    if (g_io.log_fn && g_xom_drawing && (g_fg_q_lines < 3u || now - g_fg_q_said_ms >= 300000u)) {
                        g_fg_q_lines++;
                        g_fg_q_said_ms = now;
                        fg_q_text(&g_fg_q_a, &l, seq - g_fg_q_seq, at, (uint32_t)(now - g_fg_q_ms), line, sizeof(line));
                        g_io.log_fn("INFO", "%s", line);
                        fg_waits_text(&g_fg_trace.waits, line, sizeof(line));
                        if (measure && g_fg_trace.waits.passes)
                            g_io.log_fn("INFO", "%s", line);
                    }
                }
                g_fg_q_b = l;
                g_fg_q_ms = now;
                g_fg_q_seq = seq;
            }
            n.queue = g_fg_qt.phase > FG_QT_IDLE ? g_fg_qt.queue : 0u;
            if (n.queue) {
                n.subs = l.subs[n.queue - FG_Q_FIRST];
                if (g_fg_q_subs && n.subs - g_fg_q_subs > (uint64_t)(seq - g_fg_q_tick) + 3u)
                    g_fg_q_extra += 2u;         /* more than ours: somebody who really uses it does so in every frame, */
                else
                    g_fg_q_extra -= g_fg_q_extra != 0u;     /*   a wrong count is over with the next look */
                n.idle = g_fg_qt.phase <= FG_QT_NOTICE ? fg_queue_quiet(&l, n.queue) : g_fg_q_extra < 4u;
                g_fg_q_subs = n.subs;
            }
            g_fg_q_tick = seq;
        }
    }
    if (g_fg_q_blind && !g_fg_q_table) {        /* no table in this game: the queue of all the evenings, taken as quiet; the ten words say whether it works */
        n.queue = g_fg_qt.phase > FG_QT_IDLE ? g_fg_qt.queue : f->fg_best ? FG_BEST_QUEUE : 0u;
        n.idle = n.queue != 0u;
    } else if (g_fg_qt.phase == FG_QT_IDLE && g_fg_q_b.subs[0]) {     /* one look says that nobody has used it */
        n.queue = f->fg_best && fg_queue_quiet(&g_fg_q_b, FG_BEST_QUEUE) ? FG_BEST_QUEUE : 0u;
        n.idle = n.queue != 0u;
        g_fg_q_subs = 0ull;
        g_fg_q_extra = 0u;
    } else if (g_fg_qt.phase == FG_QT_NOTICE && !n.queue) {
        n.queue = g_fg_qt.queue;                /* between two looks */
        n.idle = fg_queue_quiet(&g_fg_q_b, n.queue);
    }

    /* ten words that have to come back, and then our passes go there */
    n.want = f->fg_queue;
    n.able = fg_queue_able();
    n.play = g_xom_drawing && !g_fg_copy.idle;
    n.pending = c->pending_seq;
    n.rc = c->gpu_rc1;
    if (g_io.read_mem(pid, sc + FG_FENCE_OFF, (uint8_t *)&n.fence, 4u) != 0 ||
        (g_fg_qt.phase == FG_QT_PROBE && g_io.read_mem(pid, sc + FG_LANE_PROBE_OUT, (uint8_t *)&n.probe_out, 8u) != 0))
        return;
    if (g_fg_q_blind && !g_fg_q_table)          /* the driver's count is not seen: a word that came back counts as the one more it would have counted */
        n.subs = g_fg_qt.probe_subs + (g_fg_qt.phase == FG_QT_PROBE && g_fg_qt.probe_at && !n.lane.probe && n.probe_out != g_fg_qt.probe_out ? 1u : 0u);
    d = fg_qt_tick(&g_fg_qt, &n, ms);
    if (d == FG_QT_SEND) {
        const uint32_t probe = g_fg_qt.queue;
        g_io.write_mem(pid, lane_va + offsetof(struct fg_lane, probe), (const uint8_t *)&probe, 4u);
    } else if (d == FG_QT_PROVED) {
        fg_queue_say("OK", "in use");
    } else if (d == FG_QT_DEAD || d == FG_QT_REFUSED) {
        f->fg_queue_dead++;
        fg_queue_say("WARN", d == FG_QT_DEAD ? "something sent to the other queue did not come back" : "the driver refused the other queue");
        if (f->fg_queue_dead >= FG_QUEUE_DEAD_MOST) {
            f->fg_queue = 0u;                   /* twice in a row: only when he switches it on again */
            g_fg_best_was = fg_best_set(f);
        }
        (void)fg_save("the queue");
        if (d == FG_QT_DEAD && n.pending != n.fence)
            tv_say_as(TV_DANGER, "ViceLua Tuner: fast GPU queue stopped responding.\nSave, close, and reopen the game: frame generation is paused until then.", now);
    } else if (d == FG_QT_TAKEN) {
        fg_queue_say("WARN", "somebody else sends to that queue too: back to 48 for this session");
    }
    queue = g_fg_qt.on ? g_fg_qt.queue : 0u;
    if (n.lane.queue != queue)
        g_io.write_mem(pid, lane_va + offsetof(struct fg_lane, queue), (const uint8_t *)&queue, 4u);
    if (f->fg_queue_dead && g_fg_qt.phase == FG_QT_IN && g_fg_qt.settled && n.play && ms < 2000u && (g_fg_q_well_ms += ms) >= FG_QUEUE_WELL_MS) {
        f->fg_queue_dead = 0u;
        (void)fg_save("the queue");
    }
}
#ifdef VT_HAS_SHKIT
/* ---- fg_ui= (fg_ui.h): masks of the game's own interface ---- */
static uint32_t fg_ui_able(void) {
    const struct vt_config *c = &g_st.cfg;
    return c->fg && c->fg_ui && c->fg_image && fg_guard_step(c) == 4u && g_fg_copy.live == 4u && g_fg_ui.state != FG_UI_STOPPED &&
           g_fg_ui_now.room && g_fg_ui_now.room <= FG_UI_ROOM;
}
static void fg_ui_say(const char *level, const char *what) {
    char line[720], *cut;
    if (!g_io.log_fn)
        return;
    fg_ui_text(&g_fg_ui, line, sizeof(line));
    cut = strstr(line, " | loans");             /* a line of the log holds 511 characters */
    if (cut)
        *cut = '\0';
    g_io.log_fn(level, "%s%s", what, line);
    if (cut)
        g_io.log_fn("INFO", "fg_ui, %s", cut + 3);
}
static int fg_ui_looks(void);
/* Every half second, after the copies, the shaders and the image had their turn. */
static void fg_ui_poll(const struct fg_rt_ctx *fc) {
    uint32_t may, td[4] = { 0u, 0u, 0u, 0u };
    if (g_io.read_mem((uint32_t)g_st.game_pid, fc->fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, (uint8_t *)td, sizeof(td)) != 0)
        td[2] = 0u;
    /* the masks lie behind copies of up to 2560x1440, and are made for 4K */
    g_fg_ui_now.room = td[2] && fc->swap_w == 3840u && fc->swap_h == 2160u ?
                       ((((td[2] & 0xfffu) << 2 | td[1] >> 30) >> 8) + 1u) * (((td[2] >> 14 & 0x3fffu) >> 7) + 1u) : 0u;
    may = fg_ui_able() && fg_ui_looks() ? 2u : 0u;       /* they are used only once they agree with the picture (fg_ui.h) */
    g_fg_ui_in |= may != 0u;                    /* and it stays: another change of the packets closes the new shaders for a second */
    g_fg_ui_now.may     = may;
    g_fg_ui_now.fg_buf  = fc->fg_buf_va;
    g_fg_ui_now.data_va = g_st.xom_fg_data_va;
    g_fg_ui_now.ctx_va  = g_st.game_base + vt_profile_get()->fg_rt_ctx_rva;
    g_fg_ui_now.ready   = g_fg_sh.ui && g_fg_sh.state == FG_SH_S_READY && (g_fg_sh.open & (FG_SH_WANT_HALF | FG_SH_WANT_THIRD));
    if (g_fg_ui.state == FG_UI_STOPPED && g_fg_ui.said != FG_UI_STOPPED) {
        fg_ui_say("WARN", "not in this game any more | ");
    } else if (g_fg_ui.state != g_fg_ui.said && (g_fg_ui.state >= FG_UI_LOOKING || (g_fg_ui.said >= FG_UI_LOOKING && !g_fg_ui.state))) {
        fg_ui_say("INFO", "");
    }
    g_fg_ui.said = g_fg_ui.state;
}
int vt_bridge_ui_json(char *buf, size_t cap) {
    return fg_ui_json(&g_fg_ui, g_st.cfg.fg_best ? 2u : 0u, 0u, 0u, buf, cap);
}
#else
int vt_bridge_ui_json(char *buf, size_t cap) { return snprintf(buf, cap, "null"); }
#endif
/* ---- where is the layer of the game's interface? (fg_layer.h) Only a look, a few ms at a time, while measuring ---- */
#ifdef HOST_TEST
uint32_t (*vt_bridge_test_us)(void) = NULL;
#define LAYER_LOOKS (vt_bridge_test_us != NULL && vt_bridge_test_nap != NULL)
static uint32_t fg_layer_us(void) { return vt_bridge_test_us(); }
#else
#define LAYER_LOOKS 1
static uint32_t fg_layer_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000000ull + (uint64_t)t.tv_nsec / 1000ull);
}
#endif
#ifdef VT_HAS_SHKIT
static int fg_ui_rd(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len) { return g_io.read_mem(pid, addr, out, len); }
#endif
static void fg_layer_say(void) {
    char line[512];
    g_fg_layer.said = g_fg_layer.state;
    g_fg_layer.said_moved = g_fg_layer.moved;
    if (!g_io.log_fn)
        return;
    fg_layer_text(&g_fg_layer, line, sizeof(line));
    g_io.log_fn("INFO", "%s", line);
    if (!g_fg_layer.ok && !g_fg_layer.blind && !g_fg_layer.slow)
        return;
    fg_layer_when_text(&g_fg_layer, line, sizeof(line));
    g_io.log_fn("INFO", "%s", line);
    fg_layer_bins_text(&g_fg_layer, line, sizeof(line));
    g_io.log_fn("INFO", "%s", line);
}
/* Returns the ms it took. */
static int fg_layer_poll(void) {
    const struct fg_layer_io io = { g_io.read_mem, fg_probe_nap, fg_layer_us };
    uint32_t us;
    if (!LAYER_LOOKS || !fg_trace_tries() || !g_fg_layer_buf) {       /* a recording alone does not look for the layer */
        fg_layer_pause(&g_fg_layer);
        return 0;
    }
    us = fg_layer_turn(&g_fg_layer, &io, (uint32_t)g_st.game_pid, g_fg_layer_buf, fg_trace_runtime() == 2u);
    if (g_fg_layer.said != g_fg_layer.state || (g_fg_layer.said_moved != g_fg_layer.moved && g_fg_layer.moved <= 4u))
        fg_layer_say();
    return (int)((us + 500u) / 1000u);
}
#ifdef VT_HAS_SHKIT
static int fg_ui_looks(void) { return LAYER_LOOKS; }
/* Between two looks for requests, 12 to 50 ms apart. Returns the ms it took. */
static int fg_ui_look(void) {
    static const struct fg_layer_io io = { fg_ui_rd, fg_probe_nap, fg_layer_us };
    const struct fg_ui_io u = { &io, g_io.write_mem };
    if (!g_fg_ui_in || !LAYER_LOOKS || !g_st.game_attached || !g_io.read_mem || !g_io.write_mem)
        return 0;
#ifdef HOST_TEST
    if (vt_bridge_test_ui) {
        const uint32_t now = fg_layer_us(), gap = now - g_fg_ui.last_us, able = g_fg_ui_now.may && g_fg_ui_now.ready && g_xom_drawing;
        g_fg_ui.last_us = now;
        if (able && g_fg_ui.state != FG_UI_OFF && gap > vt_bridge_test_ui_gap && gap < 1000000u) vt_bridge_test_ui_gap = gap;
        g_fg_ui.state = !able ? FG_UI_OFF : g_fg_ui_now.may >= 2u ? FG_UI_USING : FG_UI_LOOKING;
        g_fg_ui.good = g_fg_ui.asked = g_fg_ui.right = 1000u;
        if (able && gap < 500000u) *(g_fg_ui_now.may >= 2u ? &g_fg_ui.use_ms : &g_fg_ui.look_ms) += (gap + 500u) / 1000u;
        return 0;
    }
#endif
    return (int)((fg_ui_turn(&g_fg_ui, &u, (uint32_t)g_st.game_pid, &g_fg_ui_now) + 500u) / 1000u);
}
static int fg_ui_busy(void) { return g_fg_ui_in && g_fg_ui_now.may && g_fg_ui_now.ready; }

/* ---- the capture on demand (fg_grab.h): fg_grab=1 ---- */
/* Its mark: GRAB_SAV says "try" from before the first word is written until everything is back, and "ok" once it has worked on this console. */
static void fg_grab_look1(void) { fg_ui_look(); }
#ifdef HOST_TEST                                /* another pretend game for the capture itself */
const struct fg_grab_io *vt_bridge_test_grab_io;
const struct fg_grab_at *vt_bridge_test_grab_at;
const struct fg_sh_host *vt_bridge_test_grab_sh;
#endif
static const struct fg_grab_io *fg_grab_io(void) {
    static struct fg_grab_io io;
#ifdef HOST_TEST
    if (vt_bridge_test_grab_io) return vt_bridge_test_grab_io;
#endif
    io.rd = g_io.read_mem; io.wr = g_io.write_mem; io.nap = fg_probe_nap; io.now_us = fg_layer_us; io.look = fg_grab_look1;
    return &io;
}
static int fg_grab_mark(const char *s) {        /* NULL: what does it say? 0 nothing, 1 try, 2 ok */
    char b[8] = "";
    int fd = open(GRAB_SAV, s ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY, 0666), ok;
    if (fd < 0)
        return s ? -1 : 0;
    if (!s)
        ok = read(fd, b, sizeof(b) - 1u) > 0 ? b[0] == 't' ? 1 : b[0] == 'o' ? 2 : 0 : 0;
    else
        ok = write(fd, s, strlen(s)) == (ssize_t)strlen(s) && fsync(fd) == 0 ? 0 : -1;
    close(fd);
    return ok;
}
static int fg_grab_active(void) { return g_fg_grab.state == FG_GRAB_HOLD; }
static void fg_grab_say(const char *level) {
    char line[512];
    fg_grab_text(&g_fg_grab, line, sizeof(line));
    if (g_io.log_fn)
        g_io.log_fn(level, "%s", line);
}
/* A game that is going down looks like this for a moment: no more passes, or memory that cannot be read. Then the mark stays until the game has played on. */
static unsigned long g_fg_grab_doubt_ms;
static void fg_grab_lived(void) {
    g_fg_grab_doubt_ms = 0;
    fg_grab_mark(g_fg_grab_was == 2 ? "ok" : "none");
}
/* It is over, one way or the other: everything is back already. */
static void fg_grab_over(void) {
    if (g_fg_grab.state != FG_GRAB_DONE && (g_fg_grab.why == FG_GRAB_W_READ || g_fg_grab.why == FG_GRAB_W_PLAY || g_fg_grab.why == FG_GRAB_W_LOST))
        g_fg_grab_doubt_ms = now_ms();         /* never 0 with a game open */
    else
        fg_grab_mark(g_fg_grab.state == FG_GRAB_DONE || g_fg_grab_was == 2 ? "ok" : "none");
    if (g_fg_grab.state != FG_GRAB_DONE)
        remove(GRAB_NEW);
    else if (rename(GRAB_NEW, GRAB_FILE) != 0)
        g_fg_grab.state = FG_GRAB_GAVE_UP, g_fg_grab.why = FG_GRAB_W_DISK;
    fg_copy_judge_reset(&g_fg_copy, g_fg_copy.kind);        /* the recordings without a copy were on purpose */
    g_fg_copy_tick_ms = 0;
    fg_grab_say(g_fg_grab.state == FG_GRAB_DONE ? "OK" : "WARN");
}
/* Something is about to change what it counts on. gone: the game is over; then the mark stays, for the next request to see. */
static void fg_grab_stop(int gone) {
    g_fg_grab_at_ms = 0;
    if (gone)
        g_fg_grab_doubt_ms = 0;                 /* it did end: the mark stays */
    if (!fg_grab_active())
        return;
    fg_grab_drop(&g_fg_grab, fg_grab_io(), FG_GRAB_W_DROPPED, !gone);
    if (gone) {
        remove(GRAB_NEW);
        fg_grab_say("WARN");
    } else {
        fg_grab_over();
    }
}
/* Why not now? NULL: it may begin. */
static const char *fg_grab_cannot(void) {
    struct statvfs v;
    if (!g_st.game_attached || !g_st.xom_fg_active || !he_plays())
        return "launch the game and enter gameplay";
    if (g_fg_copy.live != 4u || g_fg_sh.state != FG_SH_S_READY || !(g_fg_sh.open & FG_SH_WANT_HALF) || !g_fg_sh.ui || g_fg_ui.state != FG_UI_USING)
        return "enhanced image and UI masks are not active yet";
    if (!g_fg_sh.grab)
        return "this build does not include the capture module";
    if (g_fg_ui_now.room > FG_GRAB_BLOCKS)
        return fg_grab_why_name[FG_GRAB_W_SIZE];
    if (view_trying() || tint_busy())
        return "another setting is currently being tested";
    if (statvfs(VT_DATA_DIR, &v) == 0 && (uint64_t)v.f_bavail * v.f_frsize < 300ull << 20)
        return fg_grab_why_name[FG_GRAB_W_DISK];
    return NULL;
}
/* fg_grab=N came in. */
static void fg_grab_ask(uint32_t n, unsigned long now) {
    g_fg_grab_no = NULL;
    if (g_fg_grab_doubt_ms && g_st.game_attached)
        fg_grab_lived();                        /* he plays and asks for another one */
    fg_grab_stop(0);                            /* the same request may have brought other settings */
    g_fg_grab_was = fg_grab_mark(NULL);
    if (g_fg_grab_was == 1) {
        g_fg_grab_no = "the game or ViceLua Tuner closed during the previous capture. Request it again to retry";
        fg_grab_mark("none");
        if (g_io.log_fn)
            g_io.log_fn("WARN", "fg_grab: the game or ViceLua Tuner ended in the middle of the last one; asked once more it begins again");
        return;
    }
    g_fg_grab_at_ms = now + (n - 1u) * 1000u;
    if (g_fg_grab_was != 2 && !fg_grab_cannot()) {      /* the first one on this console */
        g_fg_grab_at_ms = now + (n > 31u ? n - 1u : 30u) * 1000u;
        tv_say_as(TV_DANGER, "ViceLua Tuner: save your game now.\nFirst capture begins in 30 seconds and may briefly freeze the screen.", now);
    }
    g_fg_grab_at_ms = g_fg_grab_at_ms ? g_fg_grab_at_ms : 1u;
}
/* Every look at the game, 12 to 24 ms apart. */
static void fg_grab_poll(void) {
    const unsigned long now = now_ms();
    if (g_fg_grab_doubt_ms && now - g_fg_grab_doubt_ms >= 5000u && he_plays())
        fg_grab_lived();
    if (fg_grab_active()) {
        if (g_fg_guard.stopped || g_st.cfg.fg_copy != 4u || !g_st.cfg.fg)
            fg_grab_stop(0);
        else if (fg_grab_turn(&g_fg_grab, fg_grab_io()) != FG_GRAB_HOLD)
            fg_grab_over();
        return;
    }
    if (!g_fg_grab_at_ms || (long)(now - g_fg_grab_at_ms) < 0)
        return;
    g_fg_grab_no = fg_grab_cannot();
    g_fg_grab_at_ms = 0;
    if (!g_fg_grab_no) {
        struct fg_grab_at to = { g_fg_ui_now.fg_buf, g_st.xom_fg_data_va, g_fg_ui_now.ctx_va, FG_COPY_KIT_VA };
        const struct fg_sh_host *sh = &g_fg_sh;
#ifdef HOST_TEST
        to = vt_bridge_test_grab_at ? *vt_bridge_test_grab_at : to;
        sh = vt_bridge_test_grab_sh ? vt_bridge_test_grab_sh : sh;
#endif
        FILE *f = fg_grab_mark("try") == 0 ? fopen(GRAB_NEW, "wb") : NULL;
        if (g_io.log_fn)                        /* NOTE reaches the disk at once */
            g_io.log_fn("NOTE", "fg_grab: a capture begins");
        if (!f) {
            g_fg_grab_no = fg_grab_why_name[FG_GRAB_W_DISK];
        } else if (fg_grab_shoot(&g_fg_grab, fg_grab_io(), (uint32_t)g_st.game_pid, &to, sh, f) != FG_GRAB_HOLD) {
            fg_grab_over();
        }
    }
    if (g_fg_grab_no) {
        fg_grab_mark(g_fg_grab_was == 2 ? "ok" : "none");
        if (g_io.log_fn)
            g_io.log_fn("INFO", "fg_grab: not now: %s", g_fg_grab_no);
    }
}
static int fg_grab_busy(void) { return fg_grab_active() || g_fg_grab_at_ms; }
/* The one line of the page, and GET /api/grab. size: of the file that is there, also one of an earlier day. */
int vt_bridge_grab_json(char *buf, size_t cap) {
    char say[256] = "";
    struct stat s;
    const unsigned long now = now_ms();
    const uint32_t size = stat(GRAB_FILE, &s) == 0 ? (uint32_t)s.st_size : 0u, wait = g_fg_grab_at_ms && (long)(g_fg_grab_at_ms - now) > 0 ? (uint32_t)(g_fg_grab_at_ms - now + 999u) / 1000u : 0u;
    if (g_fg_grab_at_ms)
        snprintf(say, sizeof(say), "Captura de un cuadro: empieza en %u s.", wait ? wait : 1u);
    else if (fg_grab_active())
        snprintf(say, sizeof(say), "Captura de un cuadro: guardada al %u %%.", fg_grab_part_done(&g_fg_grab));
    else if (g_fg_grab_no || g_fg_grab.state == FG_GRAB_GAVE_UP)
        snprintf(say, sizeof(say), "Captura de un cuadro: no se hizo, %s.", g_fg_grab_no ? g_fg_grab_no : fg_grab_why_name[g_fg_grab.why]);
    else if (g_fg_grab.state == FG_GRAB_DONE)
        snprintf(say, sizeof(say), "Captura de un cuadro: lista, %u MB.", size / 1000000u);
    return snprintf(buf, cap, "{\"state\":%u,\"size\":%u,\"part\":%u,\"say\":\"%s\"}", g_fg_grab_at_ms ? 1u : fg_grab_active() ? 2u : g_fg_grab_no || g_fg_grab.state == FG_GRAB_GAVE_UP ? 4u :
                    g_fg_grab.state == FG_GRAB_DONE ? 3u : 0u, size, VT_GRAB_PIECE, say);
}
const char *vt_bridge_grab_file(void) { return GRAB_FILE; }
#else
static int fg_ui_look(void) { return 0; }
static int fg_ui_busy(void) { return 0; }
static void fg_grab_poll(void) { }
static int fg_grab_busy(void) { return 0; }
static int fg_grab_active(void) { return 0; }
static void fg_grab_stop(int gone) { (void)gone; }
static void fg_grab_ask(uint32_t n, unsigned long now) { (void)n; (void)now; }
int vt_bridge_grab_json(char *buf, size_t cap) { return snprintf(buf, cap, "null"); }
const char *vt_bridge_grab_file(void) { return "/dev/null"; }
#endif
#include "fg_rec_bridge.h"
static struct fg_trace_more *rec_more(void) { return &g_rec.more; }
int vt_bridge_layer_json(char *buf, size_t cap) {
    return fg_layer_json(&g_fg_layer, buf, cap);
}
static int lag_rules_json(char *buf, size_t cap);
int vt_bridge_lag_json(char *buf, size_t cap) {
    int n = fg_lag_json(&g_fg_lag, buf, cap), m;
    if (n < 2 || (size_t)n + 2u >= cap || buf[n - 1] != '}')
        return n;
    buf[n - 1] = ',';                           /* the rules of the lag: members of the same block */
    m = lag_rules_json(buf + n, cap - (size_t)n);
    if (m <= 0 || (size_t)(n + m) + 2u > cap) {
        buf[n - 1] = '}';
        buf[n] = '\0';
        return n;
    }
    buf[n + m] = '}';
    buf[n + m + 1] = '\0';
    return n + m + 1;
}
int vt_bridge_trace_json(char *buf, size_t cap) {
    const struct fg_waits *w = &g_fg_trace.waits;
    char say[320];
    int n = fg_trace_json(&g_fg_trace, g_st.cfg.fg_measure, buf, cap);
    if (n < 2 || (size_t)n >= cap)
        return n;
    fg_waits_say(w, g_st.cfg.fg_measure, say, sizeof(say));
    if (fg_trace_wanted() && !fg_trace_fast())
        snprintf(say, sizeof(say), "Resting after two minutes of play. Toggle off and back on to continue.");
    return n - 1 + snprintf(buf + n - 1, cap - (size_t)n + 1u, ",\"passes\":%u,\"long\":%u,\"held\":%u,\"slow\":%u,\"unseen\":%u,\"before\":%u,\"given_up\":%u,"
                            "\"queue\":%u,\"queue_state\":\"%s\",\"queue_can\":%d,\"turn\":%u,\"say\":\"%s\"}", w->passes, fg_waits_long(w), w->n[FG_WAIT_HELD], w->n[FG_WAIT_SLOW],
                            w->n[FG_WAIT_UNSEEN], w->n[FG_WAIT_BEFORE], w->n[FG_WAIT_GIVEN_UP], g_fg_qt.on ? g_fg_qt.queue : FG_LANE_ALWAYS,
                            !g_st.cfg.fg_queue && !g_st.cfg.fg_queue_dead ? "off" : g_st.game_attached && !g_fg_q_table && !g_fg_q_blind && g_fg_q_looked >= 3u ? "not found" :
                                fg_qt_state(&g_fg_qt, g_st.cfg.fg_queue_dead), (int)fg_best_here(), 0u, say);     /* queue_can: the page keeps its switch also while it is off */
}
/* For GET /api/trace: what is waiting goes to the file first; and a look between two pieces of a slow download. */
const char *vt_bridge_trace_file(void) {
    fg_trace_save(&g_fg_trace, now_ms());
    return TRACE_FILE;
}
static void fg_keep_poll(unsigned long now);
static void fg_steady_poll(unsigned long now);
unsigned long vt_bridge_trace_look(void) {
    unsigned long now = now_ms();
    if (now - g_fg_trace_ms >= FG_TRACE_EVERY_MS)
        fg_trace_poll();
    fg_keep_poll(now);
    fg_steady_poll(now);
    fg_ui_look();
    fg_grab_poll();
    rec_poll();
    if (now - g_last_poll_ms <= 5000u)          /* busy, not asleep: see vt_bridge_poll. A gap that long is still rest mode */
        g_last_poll_ms = now;
    return now;
}
void vt_bridge_trace_cut(unsigned long sent, unsigned long size, unsigned long ms, int slow) {
    if (g_io.log_fn)
        g_io.log_fn("WARN", "fg_measure: the download of the trace was cut after %lu.%lu s, %lu of %lu KiB sent: %s", ms / 1000u, ms % 1000u / 100u,
                    sent / 1024u, size / 1024u, slow ? "the connection is too slow (10 s at most). The file is still here: try again closer to the "
                    "router, or with a cable" : "the browser closed it, or nothing got through for 3 s. The file is still here");
}
/* The page, for timeout_ms. While measuring in turns of 12 ms with a look after each. */
static int web_poll(int timeout_ms) {
    static int took;                            /* ms the last look for the layer needed */
    const int fast = fg_trace_fast(), every = fast ? (int)FG_TRACE_EVERY_MS : 2 * (int)FG_TRACE_EVERY_MS;      /* the masks alone are looked after every 12 to 50 ms */
    int n = timeout_ms / every, rc = 0;
    if ((!fast && !fg_ui_busy() && !fg_grab_busy()) || n < 1) {
        rc = vt_web_poll(g_srv_fd, &g_st, timeout_ms);
        fg_trace_poll();
        fg_keep_poll(now_ms());
        fg_steady_poll(now_ms());
        fg_layer_poll();
        fg_ui_look();
        fg_grab_poll();
        rec_poll();
        return rc;
    }
    while (n-- > 0 && rc >= 0) {
        rc = vt_web_poll(g_srv_fd, &g_st, took < every - 2 ? every - took : 2);
        fg_trace_poll();
        fg_keep_poll(now_ms());
        fg_steady_poll(now_ms());
        took = fg_layer_poll() + fg_ui_look();  /* out of the next wait: the looks above keep their distance */
        fg_grab_poll();
        rec_poll();
    }
    return rc;
}

/* The runtime for 60 Hz takes the byte of dof_focus for fg_follow= and the one of depth_fx for fg_even=, except in Low-Latency. */
static int fg_pace_acts(const struct vt_state *st) {
    return st->xom_mode && st->cfg.fg_mode && g_fg_only60 && !g_fg_old;
}
/* The wait at work, ms: fg_follow= by hand, unless its brake has it out. */
static uint32_t fg_pace_now(const struct vt_state *st) {
    return fg_pace_acts(st) && g_fg_follow.state == FG_FOLLOW_ON ? st->cfg.fg_follow : 0u;
}

static int lag_may(void);                       /* fg_steady_bridge.h: the mark of the three rules of the lag is on the disk */
#include "fg_keep_bridge.h"
#include "fg_steady_bridge.h"

static void fg_pace_sample(const struct fg_jit *jit) {
    struct fg_follow *f = &g_fg_follow;
    struct vt_config *cfg = &g_st.cfg;
    unsigned long now = now_ms();
    uint32_t ms = g_fg_follow_ms && now > g_fg_follow_ms ? (uint32_t)(now - g_fg_follow_ms) : 0u, tries = f->tries;
    uint32_t set = fg_pace_acts(&g_st) && cfg->fg && cfg->reflex ? cfg->fg_follow : 0u;
    g_fg_follow_ms = now;
    if (set != g_fg_follow_set) {
        memset(f, 0, sizeof(*f));
        g_fg_follow_set = set;
    } else if (set) {
        fg_follow_tick(f, jit, ms);
        if (f->tries != tries && f->tries <= 40u && g_io.log_fn)
            g_io.log_fn("INFO", "fg_follow=%u: %u.%02u ms per real frame with the longer wait, %u.%02u without it: %s", set,
                        f->with_us / 1000u, f->with_us % 1000u / 10u, f->without_us / 1000u, f->without_us % 1000u / 10u,
                        f->state != FG_FOLLOW_OUT ? "it stays" : f->out_ms > FG_FOLLOW_OUT_MS ? "it was slowing the game down, out for 120 s"
                                                                                             : "it was slowing the game down, out for 60 s");
    }
    if (fg_pace_now(&g_st) != g_fg_pace_sent)
        push_fg_ctrl_to_game(&g_st);
}

/* /api/status, "tune". What belonged to the comparisons of older versions says 0. */
int vt_bridge_tune_json(char *buf, size_t cap) {
    const struct vt_config *c = &g_st.cfg;
    const char *t = !c->fg_tune ? "Using stock game pacing." : c->fg_follow ? "Wait margin set manually." : !c->fg_best ? "Only active with enhanced image enabled." :
                    "Active: controller responds earlier in heavy areas.";
    return snprintf(buf, cap, "{\"on\":%u,\"follow\":%u,\"even\":%u,\"kept\":0,\"trying\":0,\"pairs\":0,\"calm\":0,\"done\":0,\"outs\":%u,\"trial\":0,\"good_s\":0,"
                    "\"last\":[0,0,0],\"cost_us\":0,\"lag_us\":0,\"repeats_min\":0,\"room\":[0,0,0,0],\"say\":\"%s\"}", c->fg_tune, fg_pace_now(&g_st), fg_pace_acts(&g_st) ? c->fg_even : 0u, g_fg_follow.outs, t);
}

/* After every menu the runtime has to find out again which pad read belongs to which frame, and until then it does not hold the
 * lag down: 131 to 135 ms instead of 92 to 100. One check takes one pad read, 78 ms late, but the time until the next one doubles from
 * 10 s to 640 when there are several menus, and on 27 December that was 876 of 1092 s without it. So that time goes back to its first
 * value after every check, long before the next menu: then there is one check when the player comes back, and never two in 10 s.
 * Only this word of the runtime's own notes, only with a value in it that the runtime itself writes, and not while a check has failed:
 * three of those switch it off for the game, and then its own patience is right. */
static void fg_jit_hurry(uint64_t fg_buf_va, const struct fg_jit *j) {
    const uint64_t va = fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF + offsetof(struct fg_jit, drain_gap);
    const uint32_t gap = FG_JIT_DRAIN_GAP;
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    if (!g_st.xom_mode || g_fg_old || !wr || !g_st.cfg.reflex || j->fails || g_fg_hurry.bad >= 3u ||
        j->drain_gap <= gap || j->drain_gap > FG_JIT_DRAIN_MAX || j->drain_gap % gap || xom_range_is_forbidden(va, 4u))
        return;
    g_fg_hurry.bad = g_fg_hurry.n && g_fg_hurry.us == j->drain_us ? g_fg_hurry.bad + 1u : 0u;       /* no check since the last one: it did not stay */
    if (g_fg_hurry.bad < 3u && wr((uint32_t)g_st.game_pid, va, (const uint8_t *)&gap, 4u) != 0)
        g_fg_hurry.bad = 3u;                    /* refused is refused */
    if (g_io.log_fn && g_fg_hurry.bad >= 3u)
        g_io.log_fn("WARN", "reflex: the time between two checks cannot be set, so after several menus the lag may stay high for some minutes");
    else if (g_io.log_fn && !g_fg_hurry.n)
        g_io.log_fn("INFO", "reflex: after a menu the next check comes within 10 s from now on, not %u", j->drain_gap / 1000000u);
    g_fg_hurry.us = j->drain_us;
    g_fg_hurry.n++;
}

#include "fg_stay_bridge.h"

/* Input-lag numbers measured inside the game by fg_jit. With Frame Generation off by the flips alone (fg_lag.h). */
static void sample_fg_jit(const struct fg_rt_ctx *c) {
    uint64_t fg_buf_va = c->fg_buf_va;
    uint32_t reg_state = c->reg_state;
    struct fg_jit jit;
    memset(&jit, 0, sizeof(jit));               /* a game that is closing reads "fine" for a while without a byte copied */
    g_st.fg_lag_us = 0u;
    g_st.fg_jit = 0u;
    if (!fg_buf_va || !(reg_state & FG_BUFFER_REGISTERED) ||
        g_io.read_mem((uint32_t)g_st.game_pid, fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF,
                      (uint8_t *)&jit, sizeof(jit)) != 0)
        return;
    fg_jit_hurry(fg_buf_va, &jit);
    fg_steady_sample(c, &jit);
    fg_stay_poll(c, &jit);
    fg_sum_sample(c, &jit);
    fg_pace_sample(&jit);
    gain_sample(&jit, now_ms());
    if (!g_st.cfg.fg || g_st.cfg.fg_mode == 0u) {
        g_st.fg_lag_us = fg_lag_of(&g_fg_lag, &jit, c->flip_st_raw);
        return;
    }
    if (jit.lock && jit.proved && jit.lag_us < 400000u)
        g_st.fg_lag_us = jit.lag_us;
    if (g_st.cfg.reflex)
        g_st.fg_jit = (g_st.hz120_active || jit.fails >= 3u) ? 4u :
                      (!jit.on || !jit.proved) ? 1u : (jit.rest ? 3u : 2u);
}

static void fg_best_poll(void);
void vt_bridge_set_xom_fg(uint64_t data_va) {
    g_st.xom_fg_data_va = data_va;
    g_st.xom_fg_active  = (data_va != 0ull) ? 1 : 0;
    if (g_tint_put && !(g_st.xom_fg_active && xom_fg_tint_in())) {   /* it did not go in after all (another one was there, or none fits): nothing to blame it for */
        ft_forget(TINT_FILE);
        g_tint_put = 0;
    }
    g_st.fg_lag_us = 0u;
    g_st.fg_jit = 0u;
    if (!g_st.xom_fg_active) {
        if (!g_fg_copy.did)
            g_fg_guard.touched = 0u;    /* it did not go in, or was taken out again: whatever comes now is not its doing */
        return;
    }
    g_fg_guard.touched = 1u;
    /* Which one is it really? A daemon that was started again finds the one that is running. */
    {
        const char *name = xom_fg_build_name();
        int only60 = strcmp(name, "60 Hz") == 0;
        g_fg_old = strcmp(name, "of another version") == 0;
        g_fg_runtime = name;
        g_fg_only60 = only60;
        if (g_fg_old && g_io.log_fn)
            g_io.log_fn("WARN", "fg_best: the game runs the Frame Generation of another version: only the basic image until it is opened again");
        fg_best_poll();
        if (g_st.cfg.fg_run && !g_st.cfg.fg_best) {     /* only the smaller heap was in it, and it has loaded */
            g_st.cfg.fg_run = 0u;
            (void)fg_save("the mark");
        }
    }
    push_fg_ctrl_to_game(&g_st);
}

void vt_bridge_set_xom_fps_scan(uint32_t lo_rva, uint32_t hi_rva) {
    g_xom_scan_lo = lo_rva;
    g_xom_scan_hi = hi_rva;
    g_xom_scan_bounds_set = 1;
}

#ifdef HOST_TEST
void vt_bridge_test_rewind_fps_clock(unsigned long ms);
void vt_bridge_test_rewind_fps_clock(unsigned long ms) {
    if (g_last_fps_ms >= ms)
        g_last_fps_ms -= ms;
    else
        g_last_fps_ms = 0;
    if (g_last_shortcut_ms >= ms)
        g_last_shortcut_ms -= ms;
    else
        g_last_shortcut_ms = 0;
    if (g_last_xom_ms >= ms)
        g_last_xom_ms -= ms;
    else
        g_last_xom_ms = 0;
    if (g_xom_scan_ms >= ms)
        g_xom_scan_ms -= ms;
    else
        g_xom_scan_ms = 0;
    if (g_xom_gfx_scan_ms >= ms)
        g_xom_gfx_scan_ms -= ms;
    else
        g_xom_gfx_scan_ms = 0;
    g_xom_attach_ms -= ms;
}
#endif

uint32_t vt_pack_fg_pp_flags(const struct vt_config *cfg) {
    const uint32_t step = fg_guard_step(cfg);
    return (cfg->fg_sharpness & 0xffu)
         | ((cfg->fg_depth_fx & 0xffu) << 8)
         | ((cfg->fg_dof_focus & 0xffu) << 16)
         | (cfg->fg_mode == 3u ? (cfg->fg_enhanced_hud ? 6u : 2u) << 24 : 0u)
         | (cfg->reflex ? (1u << 24) : 0u)
         | (cfg->reflex >= 2u ? (1u << 27) : 0u)
         | (cfg->fg_early ? 0u : FG_PP_LATE_ARG)
         | ((step > 4u ? 0u : step == 4u ? 3u : step) << 29);
    /* That the copies may be used is never sent from here, only by push_fg_ctrl_to_game once they are known to be good. */
}

static int fg_ctrl_slot_valid(const struct fg_rt_ctrl *cur) {
    return cur->fg_paused <= 1u &&
           cur->atw_disabled <= 1u &&
           cur->fg_mode <= 3u &&
           FG_COPY_STAGE(cur->pp_flags) <= 4u;
}

/* The game asks for its 30 Hz output again, and the hook lets that through or not, by whether images are generated now. The
 * page does the same after every change (on_vt_cfg_change). Without it, switched off with the controller the game ran on
 * without its lock, and switched on again after the page had switched it off there were only 30 images per second. */
static void flip_rate_again(const struct vt_state *st) {
    const uint8_t auto_lock = 0xffu;
    if (g_io.write_mem && vt_profile_get()->g_requested_framelock_rva)
        g_io.write_mem((uint32_t)st->game_pid, st->game_base + vt_profile_get()->g_requested_framelock_rva, &auto_lock, 1u);
}

static void push_fg_ctrl_to_game(struct vt_state *st) {
    const struct vt_build_profile *prof = vt_profile_get();
    struct fg_rt_ctrl ctrl, cur;
    if (!st->game_attached || !g_io.write_mem || !prof->has_fg_runtime) return;

    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.fg_paused    = (st->cfg.fg && !g_pause_120_active) ? 0u : 1u;
    ctrl.atw_disabled = st->cfg.atw ? 0u : 1u;
    ctrl.fg_mode      = (st->cfg.fg_mode <= 3u) ? st->cfg.fg_mode : 1u;
    ctrl.pp_flags     = vt_pack_fg_pp_flags(&st->cfg);      /* of the copies only what is proven */
    if (g_fg_old || g_fg_guard.stopped)
        ctrl.pp_flags &= ~(7u << 29);
    else if (fg_guard_step(&st->cfg) == 4u && g_fg_copy.live == 4u)
        ctrl.pp_flags += 1u << 29;
    if (fg_pace_now(st))
        ctrl.pp_flags = (ctrl.pp_flags & ~(0xffu << FG_PP_PACE_SHIFT)) | ((FG_JIT_PERIOD_US + fg_pace_now(st) * 1000u + 128u) >> 8) << FG_PP_PACE_SHIFT;
    else if (fg_keep_now(st))
        ctrl.pp_flags = (ctrl.pp_flags & ~(0xffu << FG_PP_PACE_SHIFT)) | fg_keep_now(st) << FG_PP_PACE_SHIFT;
    g_fg_keep_sent = fg_keep_now(st);
    g_fg_pace_sent = fg_pace_now(st);
    if (fg_pace_acts(st))                           /* 0 as well: this build would take depth_fx for it */
        ctrl.pp_flags = (ctrl.pp_flags & ~(0xffu << FG_PP_EVEN_SHIFT)) | ((st->cfg.fg_even * 1000u) >> 6) << FG_PP_EVEN_SHIFT;

    if (st->xom_mode) {
        if (!st->xom_fg_active || st->xom_fg_data_va == 0ull)
            return;
        if (g_io.read_mem &&
            g_io.read_mem((uint32_t)st->game_pid,
                          st->xom_fg_data_va + XOM_FG_CTRL_PAGE_OFF,
                          (uint8_t *)&cur, sizeof(cur)) == 0 &&
            memcmp(&cur, &ctrl, sizeof(ctrl)) == 0)
            return;
        g_io.write_mem((uint32_t)st->game_pid,
                       st->xom_fg_data_va + XOM_FG_CTRL_PAGE_OFF,
                       (const uint8_t *)&ctrl, sizeof(ctrl));
        return;
    }

    /* Gate writes on FG active (cfg.fg, live reg_state, or already-installed
     * FG_RT_SYMS_RVA magic) AND clean/valid RELRO slot so shifted future builds
     * never have unrelated RELRO data overwritten at FG_RT_CTRL_RVA. */
    if (!st->cfg.fg && st->fg_reg_state == 0u) {
        uint32_t syms_magic = 0u;
        if (!g_io.read_mem ||
            g_io.read_mem((uint32_t)st->game_pid,
                          st->game_base + prof->fg_rt_syms_rva,
                          (uint8_t *)&syms_magic, sizeof(syms_magic)) != 0 ||
            syms_magic != FG_CTX_MAGIC)
            return;
    }
    if (g_io.read_mem) {
        if (g_io.read_mem((uint32_t)st->game_pid,
                          st->game_base + prof->fg_rt_ctrl_rva,
                          (uint8_t *)&cur, sizeof(cur)) != 0)
            return;
        if (!fg_ctrl_slot_valid(&cur)) {
            if (g_io.log_fn)
                g_io.log_fn("WARN", "vt: FG_RT_CTRL_RVA (0x%x) not clean RELRO; skipping ctrl write",
                            prof->fg_rt_ctrl_rva);
            return;
        }
    }
    if (g_io.read_mem && memcmp(&cur, &ctrl, sizeof(ctrl)) == 0)
        return;
    g_io.write_mem((uint32_t)st->game_pid,
                   st->game_base + prof->fg_rt_ctrl_rva,
                   (const uint8_t *)&ctrl, sizeof(ctrl));
}

/* Compute next live render scale % in 5% steps from 45% up to boot VRAM ceiling max_pct. */
static uint32_t next_live_res_pct(uint32_t cur_pct, uint32_t max_pct) {
    if (max_pct <= 45u)
        return max_pct;
    if (cur_pct >= max_pct)
        return 45u;
    uint32_t next = ((cur_pct / 5u) + 1u) * 5u;
    if (next < 45u) next = 45u;
    if (next > max_pct) next = max_pct;
    return next;
}

static uint32_t push_drs_scale_to_game(struct vt_state *st, uint32_t pct) {
    const struct vt_build_profile *prof = vt_profile_get();
    if (!st->game_attached || st->xom_mode || !g_io.write_mem || st->drs_max_pct == 0u) return 0u;
    if (pct > st->drs_max_pct) pct = st->drs_max_pct;
    if (pct < 45u) pct = 45u;
    uint32_t out_w = (st->drs_out_res == 1440u) ? 2560u : (st->drs_out_res == 1080u ? 1920u : 3840u);
    /* Round width to multiple of 64 so BOTH rw and rh = rw*9/16 are always mod-4
     * (prevents RT reflection white/colored firefly dots when DRS steps down). */
    uint32_t rw = ((out_w * pct + 50u) / 100u + 32u) & ~63u;
    if (rw < 640u) rw = 640u;
    if (rw > out_w) rw = out_w;
    float scale = ((float)rw + 0.125f) / (float)out_w;
    st->drs_pct = pct;
    g_io.write_mem((uint32_t)st->game_pid, st->game_base + prof->vt_drs_scale_rva,
                   (const uint8_t *)&scale, sizeof(scale));
    return rw;
}

#include "vt_say.h"

static void xom_gfx_go(struct vt_state *st) {
    g_xom_gfx_dirty = 1;
    g_xom_gfx_tries = 0u;
    xom_gfx_tick(st, now_ms());
    if (!g_xom_gfx_applied)
        g_xom_gfx_dirty = 0;                /* the game was busy: ask again, do not fire later */
    if (g_xom_gfx_tries || g_xom_gfx_stale)
        g_xom_gfx_refused = 1;
    st->gfx_wait = xom_gfx_waiting(st);
}

/* What he switched off leaves the game at once, not half a second later (fg_copy_poll). */
static void fg_out_first(void) {
    const uint32_t pid = (uint32_t)g_st.game_pid, step = fg_guard_step(&g_st.cfg) < g_fg_copy.live ? fg_guard_step(&g_st.cfg) : g_fg_copy.live;
    const uint64_t buf = g_fg_layer_buf;        /* 0 while no step is at work */
    struct fg_copy cp;
    if (!g_st.game_attached || !buf || !g_io.write_mem)
        return;
#ifdef VT_HAS_SHKIT
    if (g_fg_sh.open & ~(step == 4u ? fg_guard_shaders(&g_st.cfg) : 0u))
        fg_sh_tick(&g_fg_sh, fg_sh_sources(), g_io.read_mem, g_io.write_mem, pid, step == 4u ? fg_guard_shaders(&g_st.cfg) : 0u, buf, g_st.xom_fg_data_va);
#endif
    if (step < g_fg_copy.live)
        g_st.fg_copy_state = fg_copy_tick(&g_fg_copy, g_io.read_mem, g_io.write_mem, pid, step, buf, FG_COPY_KIT_VA, &cp);
}

/* He has decided about them himself: from now on they go in by themselves again. */
static void xom_auto_again(void) {
    if (g_st.cfg.low_auto != 2u)
        return;
    g_st.cfg.low_auto = 0u;
    g_cfg_save_dirty = 1;
    g_cfg_save_due_ms = now_ms() + 500u;
}

/* "Apply now": the user says the game is past the loading screens. */
static void on_gfx_apply_cb(struct vt_state *st) {
    /* Same readiness as the FrameGen injection, and nothing is queued for later: a request made during the
     * loading screens must not fire on its own in the middle of them. */
    if (!xom_gfx_waiting(st) || !xom_gfx_ready(st))
        return;
    if (st->is_pro && st->cfg.res_pct != 0u)
        g_xom_res_live = 1;
    xom_auto_again();
    xom_gfx_go(st);
    say_user(-2);
}

/* The saved graphics by themselves, once the user plays. A loading screen is no moment for an ApplySettings (#132), but which it is can be
 * told: the upscaler works only while the world is drawn, and 15 s of that without a break is how the vignette tells it too. With a mark on the disk for 20 s, so a game that ends then says what it was: from then on only by hand.
 * The three of 27 December, by hand, were in force 0.2 s later and cost no image.
 * The same when the game has put its own back. A change that was made in a menu, by a user who has played, goes in after 1.5 s of the world: he looked
 * at 19 and 28 s of nothing on 28 December. Not if that was a load, though: both games of 27 December drew the world for 7 and 8 s, stopped, and only
 * then went on. A load is told by the frames of the game: they stop or go at 30, in a menu they are 60 without a break. After one, the 15 s again. */
static void xom_auto_tick(struct vt_state *st, unsigned long now) {
    const int world = st->xom_fg_active && g_xom_drawing && g_xom_last_execs && st->shm.frame_count > EDGES_FRAMES;
    const int hand = g_xom_auto_hand;               /* as good as a press of the button: no mark */
    uint8_t flags[4] = { 1u, 1u, 1u, 1u };
    unsigned long drawn;
    if (!world || now - g_xom_auto_look > 2000u)
        g_xom_auto_since = 0;                       /* also when nobody looked for a while: the console slept */
    if (world && !g_xom_auto_since)
        g_xom_auto_since = now;
    g_xom_auto_look = now;
    if (!xom_gfx_waiting(st))
        g_xom_auto_hand = 0;                        /* changed and changed back: what comes later is not his doing */
    drawn = world ? now - g_xom_auto_since : 0ul;
    if (world) {
        g_xom_away_ms = 0;
    } else if (!g_xom_away_ms) {
        g_xom_away_ms = now;
        g_xom_away_fc = st->shm.frame_count;
    } else if (now - g_xom_away_ms >= XOM_AWAY_MS) {
        if (st->shm.frame_count - g_xom_away_fc < (now - g_xom_away_ms) * XOM_AWAY_FPS / 1000u)
            g_xom_auto_calm = 0;
        g_xom_away_ms = now;
        g_xom_away_fc = st->shm.frame_count;
    }
    if (drawn >= EDGES_PLAY_MS)
        g_xom_auto_played = g_xom_auto_calm = 1;
    if (st->cfg.low_auto == 1u && world && now - g_xom_auto_ms >= XOM_AUTO_GOOD_MS) {
        st->cfg.low_auto = 0u;                      /* that went well */
        g_cfg_save_dirty = 1;
        g_cfg_save_due_ms = now;
    }
    if (!xom_auto_wants(st) || view_trying() || tint_busy() || drawn < (hand && g_xom_auto_calm ? XOM_AUTO_SOON_MS : EDGES_PLAY_MS) || g_xom_gfx_mgr_va == 0ull ||
        (g_xom_gfx_stale && now - g_xom_stale_ms < 1000u) ||
        g_xom_gfx_dirty || (edges_in_the_way() && drawn < 180000ul) ||
        g_io.read_mem((uint32_t)st->game_pid, g_xom_gfx_mgr_va + XOM_GFX_OFF_REAPPLY, flags, sizeof(flags)) != 0 || flags[0] || flags[3])
        return;
    if (g_xom_gfx_pending && xom_gfx_old((uint32_t)st->game_pid, g_xom_gfx_mgr_va, now))
        return;                                     /* before the mark: nothing goes in */
    g_xom_auto_n++;
    g_xom_auto_hand = 0;
    if (!hand) {
        st->cfg.low_auto = 1u;
        if (vt_config_save(&st->cfg, CONFIG_FILE) != 0) {
            st->cfg.low_auto = 0u;                  /* no mark, no change: he can still press the button */
            g_xom_auto_n = XOM_AUTO_MOST;
            return;
        }
        g_xom_auto_ms = now;
    }
    if (g_io.log_fn)
        g_io.log_fn("INFO", "xom: the saved graphics go into the game by themselves, after %lu s of play without a break", drawn / 1000ul);
    xom_gfx_go(st);
}

/* Another mode came in where there is only one (vt_config_one_mode): the clamp has made it Smooth already, here it goes to the disk. */
static void mode_kept(void) {
    static const char *const n[4] = { "Low-Latency 2x", "Smooth 2x", "Smooth 3x", "MOTION 2x" };
    if (!g_st.cfg.fg_mode_was) return;
    if (g_io.log_fn) g_io.log_fn("INFO", "fg_mode: %s is not offered on this kind of copy, Smooth 2x it is", n[(g_st.cfg.fg_mode_was - 1u) & 3u]);
    g_st.cfg.fg_mode_was = 0u;
    g_cfg_save_dirty  = 1;
    g_cfg_save_due_ms = now_ms() + 500u;
}

static void on_config_save_cb(struct vt_state *st) {
    const uint32_t grab = st->cfg.ask_grab, record = st->cfg.ask_record;
    st->cfg.ask_grab = st->cfg.ask_record = 0u;
    if (record)
        rec_ask(record - 1u, now_ms());
    if (grab)
        fg_grab_ask(grab, now_ms());
    else
        fg_grab_stop(0);                    /* other settings: what it counts on may change */
    mode_kept();                            /* the page has saved what the clamp left */
    g_cfg_save_dirty = 0;
    g_minigame_30_active = 0;
    g_drs_manual_lock = 0;
    /* Keep live slider & anti-downgrade toggles in sync with saved/imported config */
    st->sliders.no_vignette  = st->cfg.no_vignette ? 1u : 0u;
    st->sliders.no_grain     = st->cfg.no_grain ? 1u : 0u;
    st->sliders.no_ca        = st->cfg.no_ca ? 1u : 0u;
    st->sliders.no_lens_dist = st->cfg.no_lens_dist ? 1u : 0u;
    st->lod_lock             = st->cfg.lod_lock ? 1u : 0u;
    st->sky_fix              = st->cfg.sky_fix ? 1u : 0u;
    st->quality_lock         = st->cfg.quality_lock ? 1u : 0u;
    vt_build_shm(&st->shm, st->cfg.preset, &st->sliders, st->auto_lod);
    if (st->cfg.refresh_hz != g_refresh_hz_was)
        st->cfg.hz_seen = 0u;               /* find out again */
    g_refresh_hz_was = st->cfg.refresh_hz;
    {
        struct vt_config *c = &st->cfg;
        const uint32_t set = fg_best_set(c), on = set & ~g_fg_best_was;
        if (c->ask_now || (c->fg_fell && on)) {     /* after a fall whatever he switches on brings all of it back: it was proven together */
            fg_best_on(c);
            if (g_io.log_fn)
                g_io.log_fn("INFO", "fg_best: all of it switched on again by the user");
        } else if (on & 2u && !c->fg_copy) {
            c->fg_copy = 4u;                        /* the new image needs the copies */
        }
        if (on & 4u)
            c->fg_queue_dead = 0u;
        if ((on & 4u || c->ask_now) && g_fg_qt.phase == FG_QT_OVER)
            memset(&g_fg_qt, 0, sizeof(g_fg_qt));
#ifdef VT_HAS_SHKIT
        if ((on & 8u || c->ask_now) && g_fg_ui.state == FG_UI_STOPPED)
            memset(&g_fg_ui, 0, sizeof(g_fg_ui));
#endif
        vt_config_clamp(c);
        if (g_io.log_fn && fg_best_set(c) != g_fg_best_was)
            g_io.log_fn("INFO", "fg_best: copies %u, image %u, queue %u, masks %u, short line %u by the user", c->fg_copy, c->fg_image, c->fg_queue, c->fg_ui, c->fg_tune);
        g_fg_best_was = fg_best_set(c);
        if (c->ask_measure) {                       /* by hand: ten minutes of it */
            g_fg_more_ms = FG_REST_MORE_MS;
            g_fg_quiet_ms = 0u;
        }
        c->ask_measure = c->ask_now = 0u;
    }
    if (st->game_attached && st->xom_mode && !g_fg_guard.touched && !g_fg_old)
        g_fg_only60 = fg_settings_only60();     /* nothing is in the game yet: it gets the one for the new settings */
    fg_best_look();
    tint_asked(0);
    fg_out_first();
    fg_mark();                                  /* what he switched on has its line on the disk before it acts */
    (void)fg_save("the settings");
    if (st->cfg.fg != 1u || st->cfg.fps != 30u) g_fps_fell = 0u;
    fps_gate(now_ms());
    if (st->xom_mode) {
        int gfx_changed =
            st->cfg.low_shadows     != g_xom_last_gfx_cfg.low_shadows ||
            st->cfg.low_reflections != g_xom_last_gfx_cfg.low_reflections ||
            st->cfg.low_volumetric  != g_xom_last_gfx_cfg.low_volumetric ||
            st->cfg.low_bvh         != g_xom_last_gfx_cfg.low_bvh ||
            st->cfg.low_ask         != g_xom_last_gfx_cfg.low_ask ||
            (st->is_pro && st->cfg.pro_rt_half != g_xom_last_gfx_cfg.pro_rt_half);
        int res_changed = (st->is_pro && st->cfg.res_pct != g_xom_last_gfx_cfg.res_pct);
        if (st->cfg.auto_fps == 0u && st->auto_lod < 0.999f) {
            st->auto_lod = 1.00f;
            g_low_streak = 0;
            g_high_streak = 0;
        }
        if (res_changed)
            g_xom_res_live = 1;
        if (gfx_changed || res_changed) {
            g_xom_last_gfx_cfg.low_shadows     = st->cfg.low_shadows;
            g_xom_last_gfx_cfg.low_reflections = st->cfg.low_reflections;
            g_xom_last_gfx_cfg.low_volumetric  = st->cfg.low_volumetric;
            g_xom_last_gfx_cfg.low_bvh         = st->cfg.low_bvh;
            g_xom_last_gfx_cfg.pro_rt_half     = st->cfg.pro_rt_half;
            g_xom_last_gfx_cfg.res_pct         = st->cfg.res_pct;
            g_xom_last_gfx_cfg.low_ask         = st->cfg.low_ask;
            xom_auto_again();
            g_xom_auto_n = g_xom_gfx_stale = 0u;
            if (xom_gfx_ready(st))
                g_xom_gfx_dirty = 1;
            else {
                g_xom_gfx_applied = g_xom_gfx_refused = 0;  /* loading or a menu: saved, shown as waiting, applied when he plays */
                g_xom_auto_hand = g_xom_auto_played;
            }
        }
        g_xom_blur_bad = 0u;
        if (st->xom_fg_active)
            push_fg_ctrl_to_game(st);
        xom_keepalive_tick(st);
        xom_gfx_tick(st, now_ms());
        st->gfx_wait = xom_gfx_waiting(st);
    } else {
        push_shm_to_game(st);
        apply_antidowngrade_to_game(st);
        push_fg_ctrl_to_game(st);
        if (st->cfg.drs == 0u && st->drs_max_pct > 0u && st->drs_pct != st->drs_max_pct) {
            g_drs_low_streak = 0;
            g_drs_high_streak = 0;
            push_drs_scale_to_game(st, st->drs_max_pct);
        }
    }
    if (g_io.log_fn && !g_cfg_save_dirty) g_io.log_fn("INFO", "vt: saved config to %s", CONFIG_FILE);
    if (g_io.on_cfg_change) g_io.on_cfg_change(&st->cfg, 1);
    say_user(-1);
}

int vt_bridge_init(const struct vt_bridge_io *io, struct vt_config *out_cfg,
                   char *out_url, size_t url_cap) {
    char ip[64];
    if (io) g_io = *io;
    if (io) rec_init();
    memset(&g_st, 0, sizeof(g_st));
    memset(&g_say, 0, sizeof(g_say));
    g_st.lfc_rate           = -1;
    g_st.vrr_on             = -1;
    g_st.auto_lod           = 1.00f;
    g_st.on_live_update     = on_live_update_cb;
    g_st.on_camera_update   = on_camera_update_cb;
    g_st.on_lod_lock_update = on_lod_lock_update_cb;
    g_st.on_config_save     = on_config_save_cb;
    g_st.on_gfx_apply       = on_gfx_apply_cb;

    if (vt_config_load(&g_st.cfg, CONFIG_FILE) != 0) {
        if (vt_config_load(&g_st.cfg, VT_LEGACY_PATH) == 0) {
            if (g_io.log_fn)
                g_io.log_fn("INFO", "vt: migrated legacy settings from %s", VT_LEGACY_PATH);
        }
        vt_config_save(&g_st.cfg, CONFIG_FILE);
    }
    mode_kept();
    g_fg_why = g_fg_mine = 0u;
    fg_guard_loaded();
    (void)fg_save("the settings");
    g_refresh_hz_was = g_st.cfg.refresh_hz;
    g_st.lod_lock     = g_st.cfg.lod_lock; /* the saved Anti-Downgrade switches (#67) */
    g_st.sky_fix      = g_st.cfg.sky_fix;
    g_st.quality_lock = g_st.cfg.quality_lock;
    vt_sliders_from_preset(&g_st.sliders, g_st.cfg.preset);
    if (g_st.cfg.sliders_custom) {
        g_st.sliders.saturation  = g_st.cfg.sl_saturation;
        g_st.sliders.contrast    = g_st.cfg.sl_contrast;
        g_st.sliders.exposure    = g_st.cfg.sl_exposure;
        g_st.sliders.bloom       = g_st.cfg.sl_bloom;
        g_st.sliders.neon_boost  = g_st.cfg.sl_neon_boost;
        g_st.sliders.black_level = g_st.cfg.sl_black_level;
        g_st.sliders.hdr_white   = g_st.cfg.sl_hdr_white;
        g_st.sliders.color_temp  = g_st.cfg.sl_color_temp;
        g_st.sliders.shadow_dist = g_st.cfg.sl_shadow_dist;
        g_st.sliders.lod_mult    = g_st.cfg.sl_lod_mult;
        vt_sliders_clamp(&g_st.sliders);
    }
    g_st.sliders.no_vignette  = g_st.cfg.no_vignette ? 1u : 0u;
    g_st.sliders.no_grain     = g_st.cfg.no_grain ? 1u : 0u;
    g_st.sliders.no_ca        = g_st.cfg.no_ca ? 1u : 0u;
    g_st.sliders.no_lens_dist = g_st.cfg.no_lens_dist ? 1u : 0u;
    vt_build_shm(&g_st.shm, g_st.cfg.preset, &g_st.sliders, g_st.auto_lod);
    look_once();
    vt_camera_defaults(&g_st.cam);
    vt_camera_build_shm(&g_st.cam_shm, &g_st.cam);

    g_srv_fd = vt_web_start((uint16_t)g_st.cfg.web_port);
    vt_web_get_local_ip(ip, sizeof(ip));
    if (g_srv_fd >= 0) {
        if (out_url && url_cap > 0)
            snprintf(out_url, url_cap, "http://%s:%u", ip, g_st.cfg.web_port);
        if (g_io.log_fn)
            g_io.log_fn("OK", "vt: Web UI listening on http://%s:%u", ip, g_st.cfg.web_port);
    } else {
        if (out_url && url_cap > 0)
            out_url[0] = '\0';
        if (g_io.log_fn)
            g_io.log_fn("WARN", "vt: failed to bind Web UI port %u", g_st.cfg.web_port);
    }

    vt_mediatile_setup((uint16_t)g_st.cfg.web_port, g_io.log_fn);
    g_last_fps_ms = now_ms();
    g_last_poll_ms = g_last_fps_ms;
    g_rebind_due_ms = 0;
    if (out_cfg) *out_cfg = g_st.cfg;
    return (g_srv_fd >= 0) ? 0 : -1;
}

/* The one notice when ViceTuner has started. After a fall it says so, before the game is opened: the memory for the copies is taken while the game starts. */
void vt_bridge_ready_text(const char *url, char *b, size_t cap) {
    char end[256];
    fg_ended_text(end, sizeof(end));
    if (g_st.cfg.fg_fell)
        snprintf(b, cap, "ViceLua Tuner ready (basic mode)\n%s\nRe-enable enhanced image at: %s", FG_FELL_SAY, url);
    else
        snprintf(b, cap, "ViceLua Tuner ready\n%s%s%s", url, end[0] ? "\n" : "", end);
}
void vt_bridge_set_sysinfo(int is_pro, uint32_t fw_ver) {
    g_st.is_pro = is_pro ? 1 : 0;
    g_st.fw_ver = fw_ver;
}

void vt_bridge_set_compat(int hz120_active, int fg_cave_conflict, const char *title_id) {
    g_st.hz120_active     = hz120_active ? 1 : 0;
    g_st.fg_cave_conflict = fg_cave_conflict ? 1 : 0;
    if (g_st.game_attached && g_st.xom_fg_active && g_st.cfg.hz_seen != (hz120_active ? 120u : 60u)) {
        g_st.cfg.hz_seen = hz120_active ? 120u : 60u;   /* which runtime fits the next session */
        vt_config_clamp(&g_st.cfg);         /* and how many modes there are */
        if (g_st.cfg.fg_mode_was)
            push_fg_ctrl_to_game(&g_st);
        mode_kept();
        g_cfg_save_dirty  = 1;
        g_cfg_save_due_ms = now_ms() + 500u;
    }
    if (title_id && title_id[0]) {
        snprintf(g_st.title_id, sizeof(g_st.title_id), "%s", title_id);
    }
}

void vt_bridge_set_drs_bounds(uint32_t boot_res_pct, uint32_t output_res) {
    g_st.drs_max_pct = boot_res_pct;
    g_st.drs_pct     = boot_res_pct;
    g_st.drs_out_res = output_res;
    g_drs_low_streak = 0;
    g_drs_high_streak = 0;
    g_drs_manual_lock = 0;
}

/* The colours and the bands (vt_look.h, vt_viggrad.h) say after a fall that they were left alone, once, twenty seconds into the next game. */
#define FELL_SAY_MS 20000u
static void fell_poll(uint32_t ms) {
    const struct vt_config *c = &g_st.cfg;
    struct lk_save look;
    char say[256];
    const char *what = NULL;
    if (g_tv_next[0])
        tv_say_as(g_tv_next_lvl, g_tv_next, now_ms());
    if (g_fell_ms == ~0u || !edges_world() || g_st.shm.frame_count <= EDGES_FRAMES)
        return;
    g_fell_ms += ms < 1000u ? ms : 1000u;
    if (g_fell_ms < FELL_SAY_MS || !g_edges_open || (g_told_ms && now_ms() - g_told_ms < 15000u))
        return;
    if (g_edges.pid == (uint32_t)g_st.game_pid && vg_untold(&g_grad) && (edges_kinds(c->dark_edges) & 4)) {
        vg_told(&g_grad);
        what = "Dark bands were reset to stock; you can remove them again on the page.";
    } else if (g_look.pid == (uint32_t)g_st.game_pid && g_look.state == LK_HELD && g_look.nwant && lk_load(LOOK_FILE, &look) && !look.settled && look.sum != c->fg_look_told) {
        g_st.cfg.fg_look_told = look.sum;       /* its mark is on the disk until he asks again: once for each */
        what = "Colors and dark bands were reset to stock; you can adjust them again on the page.";
    }
    g_fell_ms = ~0u;
    if (!g_cfg_save_dirty)                      /* that it was said is for the file as well */
        g_cfg_save_due_ms = now_ms() + 2000u;
    g_cfg_save_dirty = 1;
    if (!what || !g_io.notify_fn)
        return;
    snprintf(say, sizeof(say), "ViceLua Tuner: the last session crashed or the console powered off while open.\n%s", what);
    g_told_ms = now_ms();
    tv_out(TV_DANGER, say);
}

/* /api/status, "trials": there are none any more. */
int vt_bridge_trials_json(char *buf, size_t cap) {
    return snprintf(buf, cap, "{\"now\":\"\",\"left\":0,\"wait\":0,\"can\":0,\"min\":0,\"next\":[]}");
}

/* Is everything in and quiet? With the basic image: frame generation itself. */
static void fg_steady(uint32_t ms) {
    struct vt_config *c = &g_st.cfg;
    const uint32_t in = he_plays() && (!fg_guard_step(c) || g_fg_guard.stopped || g_fg_copy.live == 4u) && (g_fg_qt.phase == FG_QT_IDLE || g_fg_qt.phase == FG_QT_OVER || g_fg_qt.settled) &&
                        (!c->fg_queue || !c->fg_best || g_fg_qt.phase >= FG_QT_IN || g_fg_early_ms >= 60000u);
    if (he_plays()) g_fg_early_ms += ms;
    g_fg_steady_ms = in ? g_fg_steady_ms + (g_fg_steady_ms < 100000000u ? ms : 0u) : 0u;
    if (c->fg_run && c->fg_odd && fg_guard_step(c) && g_fg_guard.play_ms >= FG_CALM_MS) {
        c->fg_odd = 0u;                         /* a long good game in between */
        (void)fg_save("the count");
    }
}
/* Every turn: what may act, with its line on the disk first. */
static void fg_best_poll(void) {
    struct vt_config *c = &g_st.cfg;
    c->fg_old &= fg_new_marks(c);               /* one that has gone since: should it come again, it is this game's */
    fg_best_look();
    fg_mark();
    if (fg_guard_step(&g_st.cfg) != g_fg_step_acts) {
        g_fg_step_acts = fg_guard_step(&g_st.cfg);
        push_fg_ctrl_to_game(&g_st);
    }
}

void vt_bridge_attach_ex(uint32_t pid, uint64_t base, int xom_mode) {
    g_st.game_pid      = (int)pid;
    g_st.game_base     = base;
    g_st.game_attached = 1;
    g_st.xom_mode      = xom_mode ? 1 : 0;
    g_st.xom_fg_active = 0;
    g_st.xom_fg_data_va = 0ull;
    g_st.xom_applied_lock = 0u;
    g_last_fc          = 0;
    g_last_exec_cnt    = 0;
    g_low_streak       = 0;
    g_sky_fix_owned    = 0;
    g_lod_lock_owned   = 0;
    g_quality_lock_owned = 0;
    g_high_streak      = 0;
    g_minigame_30_active  = 0;
    g_drs_manual_lock     = 0;
    g_pause_120_active    = 0;
    g_pad_combo_held      = 0u;
    memset(&g_pad_off, 0, sizeof(g_pad_off));
    g_pad_buf             = 0ull;
    g_pad_shortcut_hooked = 0;
    g_last_shortcut_ms    = 0;
    g_last_xom_ms         = 0;
    g_last_xom_fg_ms      = 0;
    g_xom_last_logged_us  = 0u;
    g_xom_last_logged_lock = 0xffu;
    g_xom_lod_owned       = 0;
    g_xom_last_logged_lod = 0u;
    g_xom_fwtimer_rva     = 0u;
    g_xom_cand_rva        = 0u;
    g_xom_cand_fc         = 0u;
    g_xom_cand_ms         = 0u;
    g_xom_last_fc         = 0u;
    g_xom_scan_ms         = 0;
    g_xom_scan_lo         = 0u;
    g_xom_scan_hi         = 0u;
    g_xom_scan_bounds_set = 0;
    g_xom_gfx_ptr_rva     = 0u;
    g_xom_gfx_mgr_va      = 0ull;
    memset(&g_xom_gfx_stock, 0, sizeof(g_xom_gfx_stock));
    g_xom_gfx_pending     = 0u;
    g_xom_gfx_now_ok      = 0;
    g_xom_gfx_verify      = 0u;
    g_xom_gfx_miss        = 0u;
    g_xom_gfx_look        = 0u;
    g_xom_gfx_tries       = 0u;
    g_xom_gfx_refused     = 0;
    g_xom_gfx_touched     = 0;
    g_xom_gfx_lost        = 0u;
    xom_auto_reset();
    g_xom_attach_ms       = now_ms();
    g_xom_last_gfx_cfg.low_shadows     = g_st.cfg.low_shadows;
    g_xom_last_gfx_cfg.low_reflections = g_st.cfg.low_reflections;
    g_xom_last_gfx_cfg.low_volumetric  = g_st.cfg.low_volumetric;
    g_xom_last_gfx_cfg.low_bvh         = g_st.cfg.low_bvh;
    g_xom_last_gfx_cfg.pro_rt_half     = g_st.cfg.pro_rt_half;
    g_xom_last_gfx_cfg.res_pct         = g_st.cfg.res_pct;
    g_xom_last_gfx_cfg.low_ask         = g_st.cfg.low_ask;
    memset(&g_xom_gfx_ours, 0, sizeof(g_xom_gfx_ours));
    g_xom_gfx_scan_ms     = 0;
    g_xom_gfx_dirty       = 0;
    g_xom_gfx_owned       = 0;
    g_xom_res_live        = 0;
    g_xom_gfx_applied     = 0;
    g_xom_drawing         = 1;
    g_fg_hurry_ms         = 0u;
    g_fg_hurry_buf        = 0ull;
    g_xom_last_execs      = 0u;
    fg_sum_reset(&g_fg_sum);
    fg_sum_reset(&g_fg_sum_all);
    g_fg_runtime          = "none";
    g_fg_sum_key          = ~0ull;
    g_fg_sum_ms           = 0;
    memset(&g_fg_probe, 0, sizeof(g_fg_probe));
    memset(&g_fg_copy, 0, sizeof(g_fg_copy));
    memset(&g_fg_copy_probe, 0, sizeof(g_fg_copy_probe));
    memset(&g_fg_copy_now, 0, sizeof(g_fg_copy_now));
    memset(&g_fg_layer, 0, sizeof(g_fg_layer));
    g_fg_layer_buf        = 0ull;
#ifdef VT_HAS_SHKIT
    memset(&g_fg_sh, 0, sizeof(g_fg_sh));
    memset(&g_fg_ui, 0, sizeof(g_fg_ui));
    memset(&g_fg_ui_now, 0, sizeof(g_fg_ui_now));
    g_fg_ui_in            = 0u;
    g_fg_sh_open_said     = 0u;
#endif
    memset(&g_fg_guard, 0, sizeof(g_fg_guard));
    g_fg_guard.heap       = g_fg_heap;
    g_fg_end_ms           = 0;
    g_fg_heap             = 0u;
    g_fg_old              = 0;
    say_game(1);
    fg_queue_reset();
    memset(&g_fg_follow, 0, sizeof(g_fg_follow));
    fg_keep_reset();
    fg_steady_reset();
    fg_stay_reset();
    g_lag_fell = 0u;
    memset(&g_fg_hurry, 0, sizeof(g_fg_hurry));
    g_fell_ms             = g_fg_quiet_ms = g_draw_h = g_fg_step_acts = g_fg_steady_ms = g_fg_early_ms = 0u;
    g_fg_why              = g_fg_mine = 0u;     /* the next game is open: that is over */
    g_tv_next[0]          = 0;
    memset(&g_fg_lag, 0, sizeof(g_fg_lag));
    g_fg_lag_said         = 0u;
    g_fg_follow_set       = 0u;
    g_fg_follow_ms        = 0;
    g_fg_moving           = 0u;
    g_fg_attach_ms        = now_ms();
    g_edges_open          = g_edges_told = 0;
    g_edges_since         = 0;
    g_fg_copy_dumps       = 0u;
    g_fg_more_lines       = g_fg_more_whole = 0u;
    g_fg_copy_flag_step   = 0u;
    g_fg_copy_ms          = 0;
    g_fg_copy_tick_ms     = 0;
    g_st.fg_copy_state    = 0u;
    g_last_fps_ms      = now_ms();
    if (g_st.cfg.xom_seen != (uint32_t)g_st.xom_mode) {
        g_st.cfg.xom_seen = (uint32_t)g_st.xom_mode;
        vt_config_clamp(&g_st.cfg);
        mode_kept();
        g_cfg_save_dirty = 1;           /* written right below */
    }
    if (vt_config_edges_wish(&g_st.cfg))
        g_cfg_save_dirty = 1;
    look_once();                        /* behind the wish, which is read from no_vignette */
    if (g_st.cfg.low_auto == 1u) {      /* the mark is still there: that game, or ViceTuner, ended within those 20 s */
        g_st.cfg.low_auto = 2u;
        g_cfg_save_dirty = 1;
    }
    if (g_st.xom_mode && g_st.cfg.low_auto == 2u && g_io.log_fn)
        g_io.log_fn("NOTE", "xom: a game ended right after the saved graphics went in: this time only when the user asks for it");
    if (g_st.xom_mode && g_st.cfg.edges_auto == 1u && g_io.log_fn)
        g_io.log_fn("INFO", "edges: dark_edges=1 by itself: no_vignette=1 was saved, which does nothing on a protected copy");
    g_st.gfx_wait         = xom_gfx_waiting(&g_st);
    /* Flush any pending debounced slider/toggle save before rebuilding SHM for the detected profile */
    if (g_cfg_save_dirty) {
        g_cfg_save_dirty = 0;
        vt_config_save(&g_st.cfg, CONFIG_FILE);
    }
    if (g_st.xom_mode)                  /* the settings may have changed since they were read */
        g_fg_only60 = fg_settings_only60();
    fg_best_poll();                     /* frame generation goes in later: the line is on the disk by then */
    vt_build_shm(&g_st.shm, g_st.cfg.preset, &g_st.sliders, g_st.auto_lod);
    if (g_st.xom_mode) {
        g_tc_hook_rc  = VT_HOOK_ALREADY;
        g_fov_hook_rc = VT_HOOK_ALREADY;
        g_asp_hook_rc = VT_HOOK_ALREADY;
        xom_keepalive_tick(&g_st);
    } else {
        install_timecycle_hook(&g_st);
        push_camera_to_game(&g_st);
        push_fg_ctrl_to_game(&g_st);
        if (g_st.lod_lock || g_st.sky_fix || g_st.quality_lock)
            apply_antidowngrade_to_game(&g_st);
    }
    {
        char warn[256];
        if (vt_check_compat(&g_st.cfg, g_st.is_pro, warn, sizeof(warn)) != 0u && g_io.log_fn)
            g_io.log_fn("INFO", "vt: compat notice: %s", warn);
    }
}

void vt_bridge_attach(uint32_t pid, uint64_t base) {
    vt_bridge_attach_ex(pid, base, 0);
}

void vt_bridge_detach(void) {
    enum fg_end how;
    uint32_t gap, closed;                       /* closed: for the marks of the others, also in a game without frame generation */
    fg_grab_stop(1);
    fg_trace_stop();
    if (g_fg_sum.have) {
        char why[96];
        uint32_t gap = (uint32_t)(now_ms() - g_fg_sum_ms);
        if (gap < 3000u)
            snprintf(why, sizeof(why), " | game closed, last frame %.1f s before", (g_fg_sum.still_ms + gap) / 1000.0);
        else
            snprintf(why, sizeof(why), " | game closed, not measured for the last %.0f s", gap / 1000.0);
        fg_sum_flush(why);
    }
    gap = g_fg_end_ms ? (uint32_t)(now_ms() - g_fg_end_ms) : 0u;
    how = fg_end_how(&g_fg_guard, gap);
    closed = g_fg_end_ms && fg_end_closed(&g_fg_guard, gap);
    if (closed && g_st.cfg.render_mark && vr_closed(&g_vr)) (void)vr_mark(0u);        /* he closed it: no fall */
    if (closed) { if (g_tint.pid) ft_closed(&g_tint); else if (g_tint_put) ft_forget(TINT_FILE); }      /* before the line below asks whose mark it was */
    if (closed) g_st.cfg.fps_mark = g_st.cfg.lag_mark = 0u;
    if (closed && g_st.cfg.view_mark && vw_trying(&g_vw)) (void)vw_mark_(0u);
    if (closed && g_st.cfg.gfx_start_mark && g_rm.state != RM_OFF && !rm_hold(&g_rm)) (void)rm_mark(0u);      /* RM_OFF: the mark is of an earlier game, and only he takes that away */
    if (g_st.cfg.fg_run) {                          /* on the disk before anything that can wait */
        fg_ended(how, how == FG_END_FELL ? FG_WHY_GAME : FG_WHY_ODD);
        fg_best_look();
        g_fg_best_was = fg_best_set(&g_st.cfg);
        (void)fg_save("the end of the game");
        if (how != FG_END_CLOSED) {
            char say[320], end[256];
            fg_ended_text(end, sizeof(end));
            snprintf(say, sizeof(say), "ViceLua Tuner. %s%s", end, g_st.cfg.fg_fell ? "\nTo re-enable enhanced image, open the Web UI before launching the game." : "");
            tv_out(TV_DANGER, say);
            g_told_ms = now_ms();
        }
    }
    if (g_st.cfg.fps_mark) {                        /* nothing of ours was in that game, so there was no line above */
        fps_back();
        (void)fg_save("the end of the game");
        tv_out(TV_DANGER, "ViceLua Tuner. " FPS_FELL_SAY);
        g_told_ms = now_ms();
    }
    if (g_st.cfg.lag_mark) {                        /* the same for the rules of the lag */
        lag_back();
        (void)fg_save("the end of the game");
        tv_out(TV_DANGER, "ViceLua Tuner. " LAG_FELL_SAY);
        g_told_ms = now_ms();
    }
    memset(&g_fps_try, 0, sizeof(g_fps_try));
    if (g_st.cfg.low_auto == 1u) {                  /* behind the line above, which asks for this mark */
        g_st.cfg.low_auto = closed ? 0u : 2u;
        g_cfg_save_dirty = 1;
        g_cfg_save_due_ms = now_ms();
    }
#ifdef VT_HAS_SHKIT
    if (g_fg_ui.loans)
        fg_ui_say("INFO", "the game is over | ");
    g_fg_ui_in = 0u;
    memset(&g_fg_ui_now, 0, sizeof(g_fg_ui_now));
#endif
    if (g_fg_trace.waits.passes && g_io.log_fn) {   /* the answer of the evening, whole */
        char line[512];
        fg_waits_text(&g_fg_trace.waits, line, sizeof(line));
        g_io.log_fn("INFO", "%s", line);
    }
    if (g_edges.pid) {
        if (closed) { vg_closed(&g_edges, &g_grad); vk_closed(&g_edges, &g_keys); }
        vm_detach(&g_edges);
    }
    if (closed) lk_closed(&g_look);
    memset(&g_tint, 0, sizeof(g_tint));
    g_tint_put = g_tint_held = 0;
    g_look.pid = 0u;
    g_edges_open = g_edges_told = 0;
    g_edges_since = 0;
    if (g_fg_layer.looks && g_fg_layer.state < FG_LAYER_DONE)
        fg_layer_say();                         /* as far as it got; the page shows it until the next game */
    rec_end(REC_CLOSED, now_ms());
    g_fg_layer_buf = 0ull;
    memset(&g_fg_guard, 0, sizeof(g_fg_guard));
    memset(&g_fg_copy, 0, sizeof(g_fg_copy));
    memset(&g_fg_copy_now, 0, sizeof(g_fg_copy_now));
#ifdef VT_HAS_SHKIT
    memset(&g_fg_sh, 0, sizeof(g_fg_sh));
#endif
    g_fg_old           = 0;
    g_st.fg_copy_state = 0u;
    g_st.gfx_wait      = 0;
    g_st.game_attached = 0;
    say_game(0);
    g_st.game_pid      = 0;
    g_st.game_base     = 0;
    g_st.xom_mode      = 0;
    g_st.xom_fg_active = 0;
    g_st.xom_fg_data_va = 0ull;
    g_st.xom_applied_lock = 0u;
    g_st.live_fps      = 0.0f;
    g_st.auto_lod      = 1.00f;
    g_st.fg_flips      = 0u;
    g_st.fg_skips      = 0u;
    g_st.fg_avg_dt_us  = 0u;
    g_st.fg_rate       = 0u;
    g_st.fg_reg_state  = 0u;
    g_st.fg_lag_us     = 0u;
    g_st.fg_jit        = 0u;
    g_st.lfc_rate      = -1;
    g_st.lfc_changes   = 0u;
    g_st.hz120_active  = 0;
    g_st.fg_cave_conflict = 0;
    g_st.title_id[0]   = '\0';
    g_last_fc          = 0;
    g_last_exec_cnt    = 0;
    g_low_streak       = 0;
    g_sky_fix_owned    = 0;
    g_lod_lock_owned   = 0;
    g_quality_lock_owned = 0;
    g_high_streak      = 0;
    g_minigame_30_active  = 0;
    g_drs_manual_lock     = 0;
    g_pause_120_active    = 0;
    g_pad_combo_held      = 0u;
    memset(&g_pad_off, 0, sizeof(g_pad_off));
    g_pad_buf             = 0ull;
    g_pad_shortcut_hooked = 0;
    g_last_shortcut_ms    = 0;
    g_last_xom_ms         = 0;
    g_last_xom_fg_ms      = 0;
    g_xom_last_logged_us  = 0u;
    g_xom_last_logged_lock = 0xffu;
    g_xom_lod_owned       = 0;
    g_xom_last_logged_lod = 0u;
    g_xom_fwtimer_rva     = 0u;
    g_xom_cand_rva        = 0u;
    g_xom_cand_fc         = 0u;
    g_xom_cand_ms         = 0u;
    g_xom_last_fc         = 0u;
    g_xom_scan_ms         = 0;
    g_xom_scan_lo         = 0u;
    g_xom_scan_hi         = 0u;
    g_xom_scan_bounds_set = 0;
    g_xom_gfx_ptr_rva     = 0u;
    g_xom_gfx_mgr_va      = 0ull;
    memset(&g_xom_gfx_stock, 0, sizeof(g_xom_gfx_stock));
    g_xom_gfx_pending     = 0u;
    g_xom_gfx_now_ok      = 0;
    g_xom_gfx_verify      = 0u;
    g_xom_gfx_miss        = 0u;
    g_xom_gfx_look        = 0u;
    g_xom_gfx_tries       = 0u;
    g_xom_gfx_refused     = 0;
    g_xom_gfx_touched     = 0;
    g_xom_gfx_lost        = 0u;
    xom_auto_reset();
    g_xom_attach_ms       = now_ms();
    memset(&g_xom_last_gfx_cfg, 0, sizeof(g_xom_last_gfx_cfg));
    g_xom_gfx_scan_ms     = 0;
    g_xom_gfx_dirty       = 0;
    g_xom_gfx_owned       = 0;
    g_xom_res_live        = 0;
}

/* L1 + R1 + down switched generation off twice by accident (28-12-2026). So off is only: the three and no other button for two whole seconds. Off again
 * needs a new press after that, and so does on: whatever is done with a press, it is done once.
 * A look comes every 50 ms at most as a rule, later when something else took long. What the game last read stands there also while it reads nothing
 * (loading, a picture that hangs), so time only counts while its own reads go on, pad_calls of the runtime, and our looks too: a gap in either and
 * the two seconds begin again. A read that fails says nothing: it is such a gap when it lasts. */
#define PAD_OFF_HOLD_MS  2000u
#define PAD_OFF_GAP_MS   300u
static void pad_fg(uint32_t on, unsigned long now) {
    g_last_shortcut_ms = now;
    g_pad_off.used = 1u;
    g_pad_off.since = 0;
    g_st.cfg.fg = on;
    if (on) { fps_gate(now); xom_keepalive_tick(&g_st); }      /* the 30 first, then the images in between */
    push_fg_ctrl_to_game(&g_st);
    flip_rate_again(&g_st);
    g_cfg_save_dirty  = 1;
    g_cfg_save_due_ms = now + 500u;
    if (g_io.log_fn)
        g_io.log_fn("INFO", "shortcuts(xom): L1+R1+Down %s-> FG %s", on ? "" : "held ", on ? "ON" : "OFF");
    say_user(SY_FG);
}
/* btns: as just read. 1 = he has held it long enough */
static int pad_off_tick(uint32_t btns, unsigned long now) {
    struct pad_off *p = &g_pad_off;
    const uint32_t all = btns & VT_PAD_EVERY, want = VT_PAD_L1_R1_MASK | VT_PAD_DPAD_DOWN;
    uint32_t calls = 0u;
    uint64_t at = g_pad_buf + FG_SCRATCH_OFF + FG_SCHED_OFF + offsetof(struct fg_pace_ctl, pad_calls);
    if (!(all & VT_PAD_DPAD_DOWN))
        p->used = 0u;
    if (all != want || !g_st.cfg.fg || p->used) {
        /* let go, not another button on top; and the game was reading the pad: else it is not him */
        if (p->since && p->reads && !(all & ~want) && g_st.cfg.fg && !p->used && (!p->said || now - p->said >= 60000u)) {
            p->said = now;
            say_note(TV_MATTERS, "ViceLua Tuner. Frame generation is still ON.\nHold L1 + R1 + Down for 2 seconds to turn it off.");
        }
        p->since = 0;
        return 0;
    }
    if (!g_pad_buf || xom_range_is_forbidden(at, sizeof(calls)) ||
        g_io.read_mem((uint32_t)g_st.game_pid, at, (uint8_t *)&calls, sizeof(calls)) != 0 || !calls)
        return 0;                           /* no look: p->looked stays */
    if (!p->since || now - p->looked > PAD_OFF_GAP_MS || now - p->moved > PAD_OFF_GAP_MS) {
        p->since = p->moved = now;
        p->reads = 0u;
    } else if (calls != p->calls) {
        p->moved = now;
        if (!p->reads)
            p->since = now;                 /* from the first look that proves it */
        p->reads = 1u;
    }
    p->looked = now;
    p->calls = calls;
    return p->reads && p->moved == now && now - p->since >= PAD_OFF_HOLD_MS;
}

void vt_bridge_poll(int timeout_ms) {
    unsigned long pre_now = now_ms();
    if (g_lag_term) {                           /* told to leave with lift_us in the game (fg_steady_bridge.h): take it back, then go as SIGTERM always went */
        g_lag_term = 0;
        (void)vt_bridge_lag_bye();
        if (g_io.log_flush) g_io.log_flush();
#ifndef HOST_TEST
        signal(SIGTERM, SIG_DFL);
        raise(SIGTERM);
#else
        return;                                 /* in the tests: the daemon is gone here */
#endif
    }
    if (g_last_poll_ms != 0 && pre_now > g_last_poll_ms && (pre_now - g_last_poll_ms) > 5000u) {
        /* Woke from PS5 Rest Mode: kernel invalidates listening sockets across sleep */
        if (g_srv_fd >= 0) {
            vt_web_stop(g_srv_fd);
            g_srv_fd = -1;
        }
        g_rebind_due_ms = pre_now + 2500u;
    }
    g_last_poll_ms = pre_now;

    if (g_srv_fd < 0 && g_rebind_due_ms != 0 && pre_now >= g_rebind_due_ms) {
        g_srv_fd = vt_web_start((uint16_t)g_st.cfg.web_port);
        if (g_srv_fd >= 0) {
            char ip[64];
            g_rebind_due_ms = 0;
            vt_web_get_local_ip(ip, sizeof(ip));
            if (g_io.log_fn)
                g_io.log_fn("OK", "vt: Web UI rebound after sleep on http://%s:%u", ip, g_st.cfg.web_port);
        } else {
            g_rebind_due_ms = pre_now + 2000u;
        }
    }

    if (g_srv_fd >= 0 && web_poll(timeout_ms) < 0) {
        vt_web_stop(g_srv_fd);
        g_srv_fd = -1;
        g_rebind_due_ms = pre_now + 1000u;
    }
    unsigned long now = now_ms();
    say_poll(now);
    tint_say(now);
    if (g_srv_fd < 0 && now - g_fg_trace_ms >= FG_TRACE_EVERY_MS)       /* no page: nothing above waited */
        fg_trace_poll();
    if (g_srv_fd < 0 && fg_grab_active())
        fg_grab_poll();
    if (g_srv_fd < 0)
        rec_poll();
    if (g_cfg_save_dirty && now >= g_cfg_save_due_ms) {
        g_cfg_save_dirty = vt_config_save(&g_st.cfg, CONFIG_FILE) != 0;
        g_cfg_save_due_ms = now + 15000u;
    }
    if (g_io.read_temps && (g_last_temp_ms == 0 || now - g_last_temp_ms >= 1000u)) {
        g_last_temp_ms = now;
        g_io.read_temps(&g_st.cpu_temp_c, &g_st.soc_temp_c);
    }
    if (g_io.read_vrr && !g_st.game_attached &&
        (g_last_vrr_ms == 0 || now - g_last_vrr_ms >= 5000u)) {
        g_last_vrr_ms = now;
        g_io.read_vrr(&g_st.vrr_on, &g_st.vrr_min_hz, &g_st.vrr_max_hz);
    }
    if (!g_st.game_attached || !g_io.read_mem) return;
    if (g_st.xom_mode) {
        xom_fps_tick(&g_st, now);
        fps_gate(now);
        vr_poll(now);
        rm_poll(now);
        view_poll(now);
        {
            static unsigned long last;
            const uint32_t gone = last && now > last ? (uint32_t)(now - last) : 0u;
            last = now;
            fell_poll(gone);
            fg_steady(gone < 2000u ? gone : 0u);
            if (he_plays()) {
                g_fg_quiet_ms += g_fg_quiet_ms < FG_REST_AFTER_MS ? gone < 1000u ? gone : 1000u : 0u;
                g_fg_more_ms -= g_fg_more_ms < gone ? g_fg_more_ms : gone;
            }
        }
        if (!fg_grab_active())
            fg_best_poll();
        if (edges_ready(now) && edges_tick(now) && now_ms() - g_fg_trace_ms >= FG_TRACE_EVERY_MS)
            fg_trace_poll();                            /* the search took up to 3 ms: the trace does not wait for the next turn */
        look_tick(now);
        tint_tick(now);
        if (g_last_xom_ms == 0 || now - g_last_xom_ms >= 250u) {
            g_last_xom_ms = now;
            xom_keepalive_tick(&g_st);
            xom_gfx_tick(&g_st, now);
            xom_auto_tick(&g_st, now);
            gain_tick(now);
            g_st.gfx_wait = xom_gfx_waiting(&g_st);
        }
        if (g_st.xom_fg_active && g_last_xom_fg_ms != 0 && now - g_last_xom_fg_ms < 500u && now - g_fg_hurry_at >= FG_HURRY_MS &&
            now - g_last_xom_fg_ms >= FG_HURRY_MS && !fg_grab_active() && fg_hurry_wants()) {
            g_fg_hurry_at = now;
            if (fg_hurry(now))
                g_last_xom_fg_ms = 0;
        }
        if (g_st.xom_fg_active && (g_last_xom_fg_ms == 0 || now - g_last_xom_fg_ms >= 500u)) {
            const struct vt_build_profile *xprof = vt_profile_get();
            struct fg_rt_ctx fctx;
            memset(&fctx, 0, sizeof(fctx));             /* a game that is closing reads "fine" for a while without a byte copied */
            g_last_xom_fg_ms = now;
            const int fctx_read = g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + xprof->fg_rt_ctx_rva,
                                                (uint8_t *)&fctx, sizeof(fctx)) == 0;
            if (fctx_read)
                g_pad_buf = fctx.reg_state & FG_BUFFER_REGISTERED ? fctx.fg_buf_va : 0ull;
            if (fctx_read && fctx.reg_state != 0u) {
                g_st.fg_flips     = fctx.fg_flip_cnt;
                g_st.fg_skips     = fctx.fg_skip_cnt;
                g_st.fg_avg_dt_us = fctx.avg_dt_us;
                g_st.fg_rate      = (uint32_t)fctx.game_flip_rate;
                g_st.fg_reg_state = fctx.reg_state;
                g_xom_drawing    = fctx.exec_count != g_xom_last_execs;
                g_xom_last_execs = fctx.exec_count;
                /* 120 Hz after all, with the runtime for 60 Hz in the game: that one passes everything through now, and the
                 * next game gets the other one (hz_seen). */
                if (xom_fg_check_hz((uint32_t)g_st.game_pid, g_st.game_base, &fctx))
                    vt_bridge_set_compat(1, g_st.fg_cave_conflict, NULL);
                if (g_st.fg_reg_state & FG_BUFFER_REGISTERED)
                    draw_look(&fctx);
                sample_fg_jit(&fctx);
#ifndef HOST_TEST
                fg_probe_tick(&fctx, now);
#endif
                if (!fg_grab_active())          /* it would put the copies back at once */
                    fg_copy_poll(&fctx, now);
                fg_end_poll(now);
#ifdef VT_HAS_SHKIT
                fg_ui_poll(&fctx);
#endif
                fg_queue_poll(&fctx, now);
                if (fctx.exec_mode == 5u)
                    g_st.is_pro = 1;
                if (g_st.vrr_on < 0 && fctx.fg_buf_va != 0ull) {
                    struct fg_pace_ctl sched;
                    if (g_io.read_mem((uint32_t)g_st.game_pid,
                                      fctx.fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF,
                                      (uint8_t *)&sched, sizeof(sched)) == 0 &&
                        sched.vrr_probed && sched.vrr_on >= 0) {
                        g_st.vrr_on     = sched.vrr_on;
                        g_st.vrr_min_hz = sched.vrr_min_hz;
                        g_st.vrr_max_hz = sched.vrr_max_hz;
                    }
                }
            }
        }
        /* Live DualSense shortcuts in XOM-FG mode, L1 + R1 with:
         *   Down  : FrameGen on with a press, off only when held (pad_off_tick)
         *   Right : mark this moment in the recording (fg_record=)
         *   Up    : next FrameGen mode, only where there is more than one */
        if (g_st.xom_fg_active && g_io.read_mem && g_io.write_mem && g_st.cfg.shortcuts) {
            const struct vt_build_profile *xprof = vt_profile_get();
            uint32_t btns = VT_PAD_NOT_READ;            /* a game that is closing reads "fine" without a byte copied */
            if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + xprof->vt_pad_btn_rva,
                              (uint8_t *)&btns, sizeof(btns)) == 0 && btns != VT_PAD_NOT_READ) {
                uint32_t combo = ((btns & VT_PAD_SHOULDER_MASK) == VT_PAD_L1_R1_MASK)
                                 ? (btns & VT_PAD_SHORTCUT_MASK) : 0u;
                uint32_t edge = combo & ~g_pad_combo_held;
                const int one = vt_config_one_mode(&g_st.cfg);
                if (pad_off_tick(btns, now)) {
                    pad_fg(0u, now);
                } else if (edge != 0u && (now - g_last_shortcut_ms >= 600u)) {
                    if ((edge & VT_PAD_DPAD_UP) && !one) {
                        static const char *const mnames[4] = {
                            "Low-Latency 2x", "Smooth 2x", "Smooth 3x", "MOTION 2x"
                        };
                        const uint32_t next[] = { 1u, 3u, 0u, g_st.hz120_active ? 2u : 0u };
                        g_last_shortcut_ms = now;
                        g_st.cfg.fg      = 1u;
                        g_st.cfg.fg_mode = next[g_st.cfg.fg_mode & 3u];
                        push_fg_ctrl_to_game(&g_st);
                        flip_rate_again(&g_st);
                        g_cfg_save_dirty  = 1;
                        g_cfg_save_due_ms = now + 500u;
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "shortcuts(xom): L1+R1+Up -> FG mode %s",
                                        mnames[g_st.cfg.fg_mode]);
                        say_user(SY_MODE);
                    } else if ((edge & VT_PAD_DPAD_DOWN) && !g_st.cfg.fg && !g_pad_off.used) {
                        pad_fg(1u, now);
                    } else if (edge & VT_PAD_DPAD_RIGHT) {
                        g_last_shortcut_ms = now;
                        if (!vt_bridge_mark(1))
                            say_rec(TV_MATTERS, "ViceLua Tuner. Recording is off, so nothing was marked.\nEnable Session Recording under System on the Web UI.");
                    } else if (!(edge & VT_PAD_DPAD_DOWN) && (!g_say.pad_none || now - g_say.pad_none >= 60000u)) {      /* the others are for copies whose code can be changed */
                        g_say.pad_none = now;
                        say_note(TV_MATTERS, one ? "ViceLua Tuner. That shortcut does nothing.\nWith L1 + R1: Right marks a moment; hold Down for 2s to toggle frame generation."
                                                 : "ViceLua Tuner. That shortcut is unused on your copy.\nWith L1 + R1: Up cycles mode, Right marks a moment, hold Down 2s to toggle frame generation.");
                    }
                }
                g_pad_combo_held = combo;
            }
        } else {
            g_pad_combo_held = 0u;
            memset(&g_pad_off, 0, sizeof(g_pad_off));
        }
        return;
    }
    const struct vt_build_profile *prof = vt_profile_get();

    /* DualSense L1 + R1 + D-Pad / R3 in-game shortcuts (L2/R2 released):
     *   Down       : toggle 30 FPS Minigame Mode (when fps > 30)
     *   Left/Right : cycle the 16 ReShade presets live
     *   Up         : cycle FrameGen modes live
     *   R3         : cycle live render scale % (45%..boot res_pct, #101) */
    if (g_io.write_mem && g_st.cfg.shortcuts) {
        uint32_t btns = 0u;
        if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->vt_pad_btn_rva,
                          (uint8_t *)&btns, sizeof(btns)) == 0) {
            uint32_t combo = ((btns & VT_PAD_SHOULDER_MASK) == VT_PAD_L1_R1_MASK)
                             ? (btns & VT_PAD_SHORTCUT_MASK) : 0u;
            uint32_t edge = combo & ~g_pad_combo_held;
            if (edge != 0u) {
                if ((edge & VT_PAD_DPAD_DOWN) && g_st.cfg.fps > 30u &&
                    (now - g_last_shortcut_ms >= 800u)) {
                    uint8_t auto_lock = 0xffu;
                    g_last_shortcut_ms = now;
                    g_minigame_30_active = !g_minigame_30_active;
                    if (!g_pause_120_active) {
                        uint32_t tgt_fps = g_minigame_30_active ? 30u : g_st.cfg.fps;
                        uint32_t ft_us = 1000000u / tgt_fps;
                        g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_target_frametime_us_rva,
                                       (const uint8_t *)&ft_us, 4u);
                        g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_requested_framelock_rva,
                                       &auto_lock, 1u);
                    }
                    if (g_minigame_30_active) {
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "minigame30: L1+R1+Down -> 30 FPS");
                        if (g_io.notify_fn)
                            g_io.notify_fn("ViceLua Tuner: Minigame Mode (30 FPS)\nPress L1+R1+Down to restore");
                    } else {
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "minigame30: L1+R1+Down -> restored %u FPS", g_st.cfg.fps);
                        if (g_io.notify_fn)
                            g_io.notify_fn("ViceLua Tuner: Restored %u FPS", g_st.cfg.fps);
                    }
                } else if ((edge & (VT_PAD_DPAD_LEFT | VT_PAD_DPAD_RIGHT)) &&
                           (now - g_last_shortcut_ms >= 350u)) {
                    uint32_t next_p = (edge & VT_PAD_DPAD_RIGHT)
                        ? ((g_st.cfg.preset + 1u) % VT_PRESET_COUNT)
                        : ((g_st.cfg.preset + VT_PRESET_COUNT - 1u) % VT_PRESET_COUNT);
                    g_last_shortcut_ms = now;
                    g_st.cfg.preset = next_p;
                    vt_sliders_from_preset(&g_st.sliders, next_p);
                    g_st.cfg.sliders_custom = 0u;
                    g_st.cfg.no_vignette    = g_st.sliders.no_vignette ? 1u : 0u;
                    g_st.cfg.no_grain       = g_st.sliders.no_grain ? 1u : 0u;
                    g_st.cfg.no_ca          = g_st.sliders.no_ca ? 1u : 0u;
                    g_st.cfg.no_lens_dist   = g_st.sliders.no_lens_dist ? 1u : 0u;
                    vt_build_shm(&g_st.shm, g_st.cfg.preset, &g_st.sliders, g_st.auto_lod);
                    push_shm_to_game(&g_st);
                    g_cfg_save_dirty  = 1;
                    g_cfg_save_due_ms = now + 500u;
                    if (g_io.log_fn)
                        g_io.log_fn("INFO", "shortcuts: L1+R1+%s -> preset %u (%s)",
                                    (edge & VT_PAD_DPAD_RIGHT) ? "Right" : "Left",
                                    next_p, vt_preset_name(next_p));
                    if (g_io.notify_fn)
                        g_io.notify_fn("ViceLua Tuner: Preset %u/%u\n%s",
                                       next_p + 1u, VT_PRESET_COUNT, vt_preset_name(next_p));
                } else if ((edge & VT_PAD_DPAD_UP) && (now - g_last_shortcut_ms >= 800u)) {
                    g_last_shortcut_ms = now;
                    if (g_st.fg_reg_state != 0u && g_st.cfg.fg != 0u) {
                        static const char *const mnames[4] = { "Low-Latency 2x", "Smooth 2x", "Smooth 3x", "MOTION 2x" };
                        /* Keep 2 reserved for Smooth 3x on 120 Hz panels. */
                        const uint32_t next[] = {1u, 3u, 0u, g_st.hz120_active ? 2u : 0u};
                        g_st.cfg.fg_mode = next[g_st.cfg.fg_mode & 3u];
                        if (!g_pause_120_active)
                            push_fg_ctrl_to_game(&g_st);
                        g_cfg_save_dirty  = 1;
                        g_cfg_save_due_ms = now + 500u;
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "shortcuts: L1+R1+Up -> FG mode %s", mnames[g_st.cfg.fg_mode]);
                        if (g_io.notify_fn)
                            g_io.notify_fn("ViceLua Tuner: FrameGen -> %s", mnames[g_st.cfg.fg_mode]);
                    } else if (g_io.notify_fn) {
                        g_io.notify_fn("ViceLua Tuner: FrameGen is OFF\nEnable in Web UI before launch");
                    }
                } else if ((edge & VT_PAD_R3) && (now - g_last_shortcut_ms >= 350u)) {
                    g_last_shortcut_ms = now;
                    if (g_st.drs_max_pct == 0u) {
                        if (g_io.notify_fn)
                            g_io.notify_fn("ViceLua Tuner: Live Render Scale\nSet Render Scale > 0%% before launch");
                    } else if (g_st.drs_max_pct <= 45u) {
                        if (g_io.notify_fn)
                            g_io.notify_fn("ViceLua Tuner: Render Scale 45%%\nRaise boot Render Scale to cycle higher");
                    } else {
                        uint32_t cur_p = g_st.drs_pct ? g_st.drs_pct : g_st.drs_max_pct;
                        uint32_t next_p = next_live_res_pct(cur_p, g_st.drs_max_pct);
                        uint32_t rw = push_drs_scale_to_game(&g_st, next_p);
                        uint32_t rh = (rw * 9u) / 16u;
                        g_drs_manual_lock = 1;
                        g_drs_low_streak = 0;
                        g_drs_high_streak = 0;
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "shortcuts: L1+R1+R3 -> live render scale %u%% (%ux%u, max %u%%)",
                                        next_p, rw, rh, g_st.drs_max_pct);
                        if (g_io.notify_fn)
                            g_io.notify_fn("ViceLua Tuner: Render Scale %u%% (%ux%u)\nL1+R1+R3 to cycle (max %u%%)",
                                           next_p, rw, rh, g_st.drs_max_pct);
                    }
                }
            }
            g_pad_combo_held = combo;
        }
    } else {
        g_pad_combo_held = 0u;
    }

    if (now - g_last_fps_ms < 500u) return;
    unsigned long dt = now - g_last_fps_ms;
    g_last_fps_ms = now;

    uint64_t fc = 0;
    if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->vt_tc_shm_rva,
                      (uint8_t *)&fc, sizeof(fc)) != 0)
        return;

    g_st.shm.frame_count = fc;
    if (g_last_fc == 0 && fc > 0) {
        apply_antidowngrade_to_game(&g_st);
        push_shm_to_game(&g_st);
        push_camera_to_game(&g_st);
    }
    if (g_last_fc > 0 && fc >= g_last_fc && dt > 0) {
        uint64_t dfc = fc - g_last_fc;
        g_st.live_fps = (float)dfc * 1000.0f / (float)dt;
        /* Universal Auto 120 FPS in Pause/Map menu on 120 Hz displays (works in
         * FG, VRR LFC, and plain native modes — TAA2U/PSSR 3D upscaler stops in
         * Pause/Map while Timecycle keeps ticking, and resumes immediately in gameplay). */
        if (g_st.hz120_active &&
            (g_pause_120_active || (g_st.cfg.fps > 0u && g_st.cfg.fps < 120u)) &&
            g_io.write_mem) {
            uint32_t exec_now = 0u;
            if (g_io.read_mem((uint32_t)g_st.game_pid,
                              g_st.game_base + prof->fg_rt_ctx_rva + offsetof(struct fg_rt_ctx, exec_count),
                              (uint8_t *)&exec_now, sizeof(exec_now)) == 0) {
                if (g_last_exec_cnt > 0u && exec_now >= g_last_exec_cnt && exec_now > 60u) {
                    uint32_t exec_dt = exec_now - g_last_exec_cnt;
                    if (!g_pause_120_active && g_st.cfg.fps > 0u && g_st.cfg.fps < 120u &&
                        exec_dt <= 2u && g_st.live_fps >= 15.0f) {
                        uint32_t ft120 = 8333u;
                        uint8_t auto_lock = 0xffu;
                        g_pause_120_active = 1;
                        if (g_st.lfc_rate >= 0 || (g_st.cfg.lfc && !g_st.cfg.fg)) {
                            uint32_t lfc_off = 1u;
                            g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->lfc_rt_ctx_rva,
                                           (const uint8_t *)&lfc_off, sizeof(lfc_off));
                        }
                        g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_target_frametime_us_rva,
                                       (const uint8_t *)&ft120, 4u);
                        g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_requested_framelock_rva,
                                       &auto_lock, 1u);
                        if (g_st.fg_reg_state != 0u)
                            push_fg_ctrl_to_game(&g_st);
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "pause120: Pause/Map -> 120 FPS (exec_dt=%u)",
                                        (unsigned)exec_dt);
                    } else if (g_pause_120_active && exec_dt >= 5u) {
                        uint32_t restore_fps = g_minigame_30_active ? 30u : (g_st.cfg.fps ? g_st.cfg.fps : 60u);
                        uint32_t ft_user = 1000000u / restore_fps;
                        uint8_t auto_lock = 0xffu;
                        g_pause_120_active = 0;
                        if (g_st.fg_reg_state != 0u && g_io.read_mem) {
                            uint64_t fg_buf_va = 0ull;
                            uint64_t buf_va_addr = g_st.game_base + prof->fg_rt_ctx_rva + offsetof(struct fg_rt_ctx, fg_buf_va);
                            if (g_io.read_mem((uint32_t)g_st.game_pid, buf_va_addr,
                                            (uint8_t *)&fg_buf_va, sizeof(fg_buf_va)) == 0 && fg_buf_va != 0ull) {
                                uint32_t zero32 = 0u;
                                uint32_t unk_wait = FG_SCHED_WAIT_UNKNOWN;
                                uint64_t sched_va = fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF;
                                g_io.write_mem((uint32_t)g_st.game_pid, sched_va + offsetof(struct fg_pace_ctl, seen),
                                               (const uint8_t *)&zero32, sizeof(zero32));
                                g_io.write_mem((uint32_t)g_st.game_pid, sched_va + offsetof(struct fg_pace_ctl, prev_wait_us),
                                               (const uint8_t *)&unk_wait, sizeof(unk_wait));
                                g_io.write_mem((uint32_t)g_st.game_pid, sched_va + offsetof(struct fg_pace_ctl, paced_frame_us),
                                               (const uint8_t *)&zero32, sizeof(zero32));
                            }
                        }
                        g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_target_frametime_us_rva,
                                       (const uint8_t *)&ft_user, 4u);
                        g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->g_requested_framelock_rva,
                                       &auto_lock, 1u);
                        if (g_st.fg_reg_state != 0u)
                            push_fg_ctrl_to_game(&g_st);
                        if (g_st.lfc_rate >= 0 || (g_st.cfg.lfc && !g_st.cfg.fg)) {
                            uint32_t lfc_on = 0u;
                            g_io.write_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->lfc_rt_ctx_rva,
                                           (const uint8_t *)&lfc_on, sizeof(lfc_on));
                        }
                        if (g_io.log_fn)
                            g_io.log_fn("INFO", "pause120: Gameplay -> restored %u FPS (exec_dt=%u)",
                                        restore_fps, (unsigned)exec_dt);
                    }
                }
                g_last_exec_cnt = exec_now;
            }
        }
        /* Hook DualSense shortcuts when FG is OFF (works on both 60 Hz and 120 Hz, any FPS) */
        if (!g_pad_shortcut_hooked && g_st.fg_reg_state == 0u && fc >= 60u && g_io.hook_pad_fn)
            g_pad_shortcut_hooked = g_io.hook_pad_fn((uint32_t)g_st.game_pid, g_st.game_base);
        if (g_st.cfg.auto_fps == 40u || g_st.cfg.auto_fps == 60u) {
            float target = (float)g_st.cfg.auto_fps;
            if (g_st.live_fps < target - 3.0f) {
                g_high_streak = 0;
                if (++g_low_streak >= 3 && g_st.auto_lod > 0.55f) {
                    g_st.auto_lod -= 0.05f;
                    g_low_streak = 0;
                    vt_build_shm(&g_st.shm, g_st.cfg.preset, &g_st.sliders, g_st.auto_lod);
                    push_shm_to_game(&g_st);
                }
            } else if (g_st.live_fps >= target - 0.5f) {
                g_low_streak = 0;
                if (++g_high_streak >= 8 && g_st.auto_lod < 1.00f) {
                    g_st.auto_lod += 0.05f;
                    if (g_st.auto_lod > 1.00f) g_st.auto_lod = 1.00f;
                    g_high_streak = 0;
                    vt_build_shm(&g_st.shm, g_st.cfg.preset, &g_st.sliders, g_st.auto_lod);
                    push_shm_to_game(&g_st);
                }
            }
        }
        /* Dynamic Resolution Scaling (DRS): smoothly scales down within boot VRAM ceiling.
         * Clamp DRS target to <= cfg.fps (#95) so e.g. drs=60 with fps=40 never forces
         * permanent downscaling below boot res_pct (which shifts planar mirror viewports). */
        if (g_st.cfg.drs > 0u && !g_drs_manual_lock && g_st.drs_max_pct >= 47u) {
            uint32_t eff_drs = g_st.cfg.drs;
            if (g_st.cfg.fps > 0u && eff_drs > g_st.cfg.fps)
                eff_drs = g_st.cfg.fps;
            float target = (float)eff_drs;
            uint32_t floor_pct = (g_st.drs_max_pct > 60u) ? (g_st.drs_max_pct - 15u) : 45u;
            if (floor_pct < 45u) floor_pct = 45u;
            if (g_st.live_fps < target - 2.5f) {
                int sharp_drop = (g_st.live_fps < target - 5.0f);
                g_drs_high_streak = 0;
                if ((sharp_drop || ++g_drs_low_streak >= 2) && g_st.drs_pct > floor_pct) {
                    uint32_t step = sharp_drop ? 4u : 2u;
                    uint32_t next_pct = (g_st.drs_pct >= floor_pct + step) ? (g_st.drs_pct - step) : floor_pct;
                    g_drs_low_streak = 0;
                    push_drs_scale_to_game(&g_st, next_pct);
                }
            } else if (g_st.live_fps >= target - 0.5f) {
                g_drs_low_streak = 0;
                if (++g_drs_high_streak >= 6 && g_st.drs_pct < g_st.drs_max_pct) {
                    uint32_t next_pct = (g_st.drs_pct + 2u <= g_st.drs_max_pct) ? (g_st.drs_pct + 2u) : g_st.drs_max_pct;
                    g_drs_high_streak = 0;
                    push_drs_scale_to_game(&g_st, next_pct);
                }
            }
        }
    }
    g_last_fc = fc;

    /* Sample live FrameGen telemetry from FG_RT_CTX_RVA if active */
    {
        struct fg_rt_ctx fctx;
        if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->fg_rt_ctx_rva,
                          (uint8_t *)&fctx, sizeof(fctx)) == 0 &&
            fctx.reg_state != 0u) {
            g_st.fg_flips     = fctx.fg_flip_cnt;
            g_st.fg_skips     = fctx.fg_skip_cnt;
            g_st.fg_avg_dt_us = fctx.avg_dt_us;
            g_st.fg_rate      = (uint32_t)fctx.game_flip_rate;
            g_st.fg_reg_state = fctx.reg_state;
            sample_fg_jit(&fctx);
            if (fctx.exec_mode == 5u)
                g_st.is_pro = 1; /* PSSR active -> definitely PS5 Pro */
            if (g_st.vrr_on < 0 && fctx.fg_buf_va != 0ull) {
                struct fg_pace_ctl sched;
                if (g_io.read_mem((uint32_t)g_st.game_pid,
                                  fctx.fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF,
                                  (uint8_t *)&sched, sizeof(sched)) == 0 &&
                    sched.vrr_probed && sched.vrr_on >= 0) {
                    g_st.vrr_on     = sched.vrr_on;
                    g_st.vrr_min_hz = sched.vrr_min_hz;
                    g_st.vrr_max_hz = sched.vrr_max_hz;
                }
            }
        }
    }

    /* Sample live LFC telemetry from LFC_RT_CTX_RVA if active */
    {
        struct lfc_rt_ctx lctx;
        g_st.lfc_rate = -1;
        if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + prof->lfc_rt_ctx_rva,
                          (uint8_t *)&lctx, sizeof(lctx)) == 0 &&
            lctx.flips != 0u && !lctx.off) {
            g_st.lfc_rate    = lctx.held_rate >= 0 ? lctx.held_rate : lctx.game_flip_rate;
            g_st.lfc_changes = lctx.rate_changes;
        }
    }
}

void vt_bridge_shutdown(void) {
    vt_web_stop(g_srv_fd);
    g_srv_fd = -1;
}

void vt_bridge_reload_config(void) {
    /* Flush pending debounced Visuals toggle/slider save so launching the game never reverts it */
    if (g_cfg_save_dirty) {
        g_cfg_save_dirty = 0;
        vt_config_save(&g_st.cfg, CONFIG_FILE);
    }
    vt_config_load(&g_st.cfg, CONFIG_FILE);
    mode_kept();
    fg_guard_loaded();                  /* and no write to the disk from here on: the game is starting, and its memory for the copies has to be taken before it makes its heaps */
    g_refresh_hz_was = g_st.cfg.refresh_hz;
    g_st.lod_lock     = g_st.cfg.lod_lock;
    g_st.sky_fix      = g_st.cfg.sky_fix;
    g_st.quality_lock = g_st.cfg.quality_lock;
    vt_sliders_from_preset(&g_st.sliders, g_st.cfg.preset);
    if (g_st.cfg.sliders_custom) {
        g_st.sliders.saturation  = g_st.cfg.sl_saturation;
        g_st.sliders.contrast    = g_st.cfg.sl_contrast;
        g_st.sliders.exposure    = g_st.cfg.sl_exposure;
        g_st.sliders.bloom       = g_st.cfg.sl_bloom;
        g_st.sliders.neon_boost  = g_st.cfg.sl_neon_boost;
        g_st.sliders.black_level = g_st.cfg.sl_black_level;
        g_st.sliders.hdr_white   = g_st.cfg.sl_hdr_white;
        g_st.sliders.color_temp  = g_st.cfg.sl_color_temp;
        g_st.sliders.shadow_dist = g_st.cfg.sl_shadow_dist;
        g_st.sliders.lod_mult    = g_st.cfg.sl_lod_mult;
        vt_sliders_clamp(&g_st.sliders);
    }
    g_st.sliders.no_vignette  = g_st.cfg.no_vignette ? 1u : 0u;
    g_st.sliders.no_grain     = g_st.cfg.no_grain ? 1u : 0u;
    g_st.sliders.no_ca        = g_st.cfg.no_ca ? 1u : 0u;
    g_st.sliders.no_lens_dist = g_st.cfg.no_lens_dist ? 1u : 0u;
    vt_build_shm(&g_st.shm, g_st.cfg.preset, &g_st.sliders, g_st.auto_lod);
}

const struct vt_config *vt_bridge_config(void) {
    return &g_st.cfg;
}
