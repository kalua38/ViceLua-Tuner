/* Host self-check for "Vineta de abajo" in the daemon's real loop (vt_bridge_poll) over the pretend game of test_vigmod.c, when
 * things go wrong: reads that fail for a moment, no memory map, writes the game refuses, a full disk, a new daemon, a game
 * that ends. After "Original" every number has to be the game's own. From src/:
 * cc -Wall -Wextra -Werror -Wno-unused-function -O1 -fsanitize=address,undefined -DHOST_TEST -I. -Icore -Ifg -Ilfc -Ivt tests/test_vigloop.c core/build_profile.c
 *    vt/vt_config.c vt/vt_timecycle.c vt/vt_camera.c vt/vt_antidowngrade.c vt/vt_web.c && ./a.out [rounds [seed]]
 * Writes its files in the current directory. */
#include <stdarg.h>
#include <signal.h>
#include <sys/resource.h>
#include "vt_config.h"
#undef VT_DATA_DIR
#define VT_DATA_DIR "."
#include "../vt/vt_bridge.c"
#define main tv_main
#include "test_vigmod.c"
#undef main

#define LKD (HEAP + (168ull << 20))                 /* the runtime's data page, and where its code begins */
#define LKC (HEAP + (169ull << 20) + 0xa00ull)
static int dead, right_pid = 77, wr_lie, crowd;     /* crowd: the game has more pieces of memory than there is room for */
static uint32_t hw, deaf_n = 1u, deaf_at;           /* hw: writes to the game's own memory */
static uint64_t deaf;                               /* deaf_n bytes that take nothing more after write number deaf_at */
static struct rlimit lim;
static int lk_ctrl;                                 /* a step of fg_copy is asked for: its orders go into the same page */
static int b_map(uint32_t p, struct vt_map *o, int cap) {
    (void)p;
    if (dead || no_map_after == 0) return -1;
    if (crowd) { for (int i = 0; i < cap; i++) o[i] = (struct vt_map){ 0x10000ull + (uint64_t)i * 0x1000u, 0x11000ull + (uint64_t)i * 0x1000u, 3, 0 }; return cap; }
    o[0] = (struct vt_map){ DATA_LO, BASE + VM_RVA_DATA, 1, 0 };
    o[1] = (struct vt_map){ BASE + VM_RVA_DATA, DATA_LO + DATA_N, 3, 0 };
    o[2] = (struct vt_map){ HEAP, HEAP + HEAPN, (uint32_t)prot_heap, 0 };
    return 3;
}
static int b_rd(uint32_t p, uint64_t va, uint8_t *o, uint32_t n) { return dead || (int)p != right_pid ? -1 : rd(0, va, o, n); }
static int b_wr(uint32_t p, uint64_t va, const uint8_t *o, uint32_t n) {
    if (dead || (int)p != right_pid) return -1;
    if (va >= LKD && va < LKC) {                     /* the colours: our page, the way to the upscaler, and our place below the runtime, nothing else */
        assert(lk_ctrl || (va >= LKD + LK_PAGE_OFF && va + n <= LKD + LK_PAGE_OFF + 0x400u) || (va == LKD + LK_PTR_OFF && n == 8u) || (va == LKC - LK_BELOW && n == sizeof(LK_CODE)));
        memcpy(at(va, n), o, n);
        return 0;
    }
    if (va >= HEAP) { hw++; return wr_lie ? 0 : deaf && va >= deaf && va < deaf + deaf_n && hw > deaf_at ? -1 : wr(0, va, o, n); }
    if (at(va, n)) memcpy(at(va, n), o, n);
    return 0;
}
static void b_log(const char *l, const char *f, ...) { char b[700]; va_list a; va_start(a, f); vsnprintf(b, sizeof(b), f, a); va_end(a); lg(0, l, b); }
const struct fg_sh_src *fg_sh_sources(void) { return 0; }
const struct fg_sh_src *fg_sh_grab_source(void) { return NULL; }
int vt_mediatile_setup(uint16_t w, void (*l)(const char *, const char *, ...)) { (void)w; (void)l; return 0; }
uint32_t xom_fg_build_id(void) { return 0; }
void xom_fg_shaders_id(uint32_t id[4]) { id[0] = id[1] = id[2] = id[3] = 1u; }
int xom_fg_tint_in(void) { return 0; }
uint32_t xom_fg_tint_id(void) { return 0u; }
const char *xom_fg_build_name(void) { return "60 Hz"; }
int xom_fg_check_hz(uint32_t p, uint64_t b, const struct fg_rt_ctx *c) { (void)p; (void)b; (void)c; return 0; }

static void loops(int n) { while (n--) { g_st.shm.frame_count = 1000; vt_bridge_test_ms += 50; vt_bridge_poll(0); } }
static void segs(int s) { loops(s * 20); }
static void op(uint32_t v) { g_st.cfg.dark_edges = v; }
static void clean(void) {
    static const char *const F[] = { "./bordes.sav", "./degradado.sav", "./vineta.bin", "./vineta.bin.tmp", "./bordes.sav.tmp", "./degradado.sav.tmp", "./llaves.sav", "./llaves.sav.tmp" };
    for (uint32_t i = 0u; i < 8u; i++) remove(F[i]);
    remove("./colores.sav");
    { FILE *f = fopen("./colores.v1", "wb"); if (f) fclose(f); }      /* the colours were set to Original once, long ago (l_look tries that) */
}
static int file(const char *n) { return access(n, F_OK) == 0; }
static void game(int pid) {                         /* a game that runs: its effects, its weathers */
    game_at(1, ROW, 900u, LIST_AT, 333, 40, 5u);
    weathers(WX, 25u);
    strict = dead = wr_lie = 0; hw = deaf_at = 0u; deaf = 0u; deaf_n = 1u; right_pid = pid;
    g_st.game_attached = 1; g_st.xom_mode = 1; g_st.game_pid = pid; g_st.game_base = BASE; g_edges_open = 1;       /* and he is playing */
}
static void new_vt(void) {                          /* a new daemon in the same game: only the files are left */
    if (g_edges.f) fclose(g_edges.f);
    memset(&g_edges, 0, sizeof(g_edges)); memset(&g_grad, 0, sizeof(g_grad)); memset(&g_keys, 0, sizeof(g_keys)); g_edges_maps = 0;
}
static void fresh(uint32_t v) {                     /* everything new, and the option on for 20 s */
    clean(); new_vt(); game(77); op(0); g_st.cfg.fg_measure = 0; loops(3); op(v);
    if (v) segs(20);
}
static void ours(int *g, int *v) {                  /* numbers that are not the game's: of the weathers, of the effects */
    *g = *v = 0;
    for (int i = 0; i < npermit; i++) if (memcmp(at(permit[i].va, 4u), &permit[i].was, (size_t)permit[i].len)) { if (permit[i].va >= WX) ++*g; else ++*v; }
}
static int is(int g, int v) { int a, b; ours(&a, &b); if (a != g || b != v) printf("  %d cells and %d effect values are ours (%s, %s)\n", a, b, vg_state_name(&g_grad), vm_state_name(&g_edges)); return a == g && b == v; }
static uint64_t eff(int n) { for (int i = 0; i < npermit; i++) if (permit[i].va >= blk[0] && permit[i].va < blk[0] + 600u && !n--) return permit[i].va; assert(0); return 0u; }     /* the n-th number of the vignette effect */
static int times(const char *t) { int n = 0; for (char *p = said; (p = strstr(p, t)) != NULL; p++) n++; return n; }
static void disk(long n) { struct rlimit c = lim; if (n) c.rlim_cur = (rlim_t)n; fflush(stdout); setrlimit(RLIMIT_FSIZE, &c); }
static void table(uint64_t t) { memcpy(at(BASE + VM_RVA_TABLE, 8u), &t, 8u); }

static void l_only(void) {                          /* "Quitar" is the gradient and nothing else, and it searches nothing */
    static const int N[6][2] = { { 0, 0 }, { 500, 0 }, { 0, 6 }, { 0, 2 }, { 500, 6 }, { 500, 8 } };
    for (uint32_t v = 0u; v < 6u; v++) {
        fresh(0u); add(100u, 1, VM_SIG[0].it, 11, 1); add(101u, 1, VM_SIG[0].it, 11, 1);
        op(v); segs(30); assert(is(N[v][0], N[v][1]));
        if (v < 2u) assert(!g_edges.list_rva && !g_edges.sweeps && !file("bordes.sav") && !file("vineta.bin") && g_edges.bytes < 4u << 20);
        op(0); segs(5); assert(is(0, 0) && !file("bordes.sav") && !file("degradado.sav"));
    }
    /* measuring as well: the search for the effects runs by itself, a minute later, and only reads */
    fresh(1); g_st.cfg.fg_measure = 1; segs(100);
    { char j[768]; int n = vt_bridge_edges_json(j, sizeof(j));
      assert(is(500, 0) && hw == 500u && g_edges.state == VM_LOOKED && g_edges.nkind[0] == 1u && file("vineta.bin") && n > 0 && n < 700);
      assert(strstr(j, "\"state\":\"found\"") && strstr(j, "\"changed\":[0,0]") && strstr(j, "\"state\":\"applied\",\"weathers\":25,\"found\":500,\"changed\":500")); }
    op(0); segs(5); assert(is(0, 0));
    { struct vt_config c = g_st.cfg, q; c.dark_edges = 1u; assert(vt_config_save(&c, "./c.txt") == 0); vt_config_defaults(&q); assert(q.dark_edges == 0u); vt_config_load(&q, "./c.txt"); remove("./c.txt"); assert(q.dark_edges == 1u); }
}
static void l_unread(void) {                        /* what does not read for a moment is not forgotten */
    fresh(1); assert(is(500, 0));
    new_vt(); op(0); liar = BASE + VM_RVA_TABLE; liar_n = 8u; loops(1); liar = 0u; segs(10); assert(is(0, 0));              /* the pointer, with a new daemon */
    fresh(1); new_vt(); op(0); table(0u); segs(30); assert(file("degradado.sav")); table(WX); segs(10); assert(is(0, 0));   /* a loading screen */
    fresh(1); new_vt(); table(0u); segs(30); table(WX); segs(10); assert(is(500, 0) && g_grad.changed == 500u); op(0); segs(5); assert(is(0, 0));
    fresh(1); no_map_after = 0; op(0); segs(60); no_map_after = -1; segs(10); assert(is(0, 0));                             /* no map */
    fresh(1); liar = WX + 3u * VG_SLOT; liar_n = VG_SLOT; op(0); segs(8); assert(is(20, 0) && file("degradado.sav"));       /* one weather */
    { char j[160]; vg_json(&g_grad, j, sizeof(j)); assert(strstr(j, "\"restore\"") && strstr(j, "\"changed\":20")); }
    liar = 0u; segs(10); assert(is(0, 0) && !file("degradado.sav") && times("own gradient is back (500 cells)") == 1);
    fresh(1); liar = WX + 3u * VG_SLOT; liar_n = VG_SLOT; op(0); segs(200); new_vt(); segs(5); liar = 0u; segs(10); assert(is(0, 0));
    /* and while it is being changed: the others are, that one when it can be read, and nothing is given up */
    fresh(0); op(1); while (g_grad.state != VG_WRITE) loops(1);
    liar = WX + 3u * VG_SLOT; liar_n = VG_SLOT; segs(100); assert(is(480, 0) && !strcmp(vg_state_name(&g_grad), "applied"));
    liar = 0u; segs(330); assert(is(500, 0)); op(0); segs(5); assert(is(0, 0));
    /* the effects: a new daemon, the watch, "Original" */
    fresh(2); assert(is(0, 2)); new_vt(); op(0); liar = blk[0]; liar_n = 600u; loops(1); liar = 0u; segs(20); assert(is(0, 0));
    fresh(2); new_vt(); op(0); liar = blk[0]; liar_n = 600u; segs(60); assert(is(0, 2) && file("bordes.sav") && strstr(vt_bridge_edges_json(said, sizeof(said)) > 0 ? said : "", "\"changed\":[1,0]")); liar = 0u; segs(10); assert(is(0, 0) && !file("bordes.sav"));
    fresh(2); liar = blk[0]; liar_n = 600u; segs(4); liar = 0u; segs(60); assert(is(0, 2)); op(0); segs(10); assert(is(0, 0));
    fresh(2); hole = blk[0] & ~0x3fffull; segs(4); hole = 0u; segs(60); assert(is(0, 2)); op(0); segs(10); assert(is(0, 0));
    fresh(2); liar = blk[0]; liar_n = 600u; op(0); segs(30); liar = 0u; segs(10); assert(is(0, 0));
    fresh(2); no_map_after = 0; op(0); segs(30); no_map_after = -1; segs(10); assert(is(0, 0));
    /* two new daemons, the second right after the first */
    fresh(4); new_vt(); loops(2); new_vt(); segs(20); assert(is(500, 2)); new_vt(); loops(1); new_vt(); op(0); segs(20); assert(is(0, 0));
}
static void l_refused(void) {                       /* a write the game does not take: all back, said once, and hands off */
    uint32_t w;
    fresh(0); stuck = permit[306].va; op(1); segs(30);
    assert(is(0, 0) && !strcmp(vg_state_name(&g_grad), "write_failed") && times("gradient could not be changed") == 1 && !file("degradado.sav"));
    w = hw; segs(600); assert(hw == w && times("gradient could not be changed") == 1);
    stuck = 0u; segs(60); assert(is(0, 0)); op(0); loops(3); op(1); segs(10); assert(is(500, 0)); op(0); segs(5); assert(is(0, 0));
    fresh(0); wr_lie = 1; op(1); segs(60); w = hw; segs(600);                                                              /* says fine, writes nothing */
    assert(hw == w && !strcmp(vg_state_name(&g_grad), "write_failed") && times("gradient could not be changed") == 1); wr_lie = 0; op(0); segs(5); assert(is(0, 0));
    /* one cell does not go back: the others do, and that one as soon as it takes it */
    fresh(1); deaf = permit[306].va; op(0); segs(60); assert(is(1, 0) && file("degradado.sav") && times("cannot be put back yet") == 1);
    w = hw; segs(600); assert(hw - w <= 21u); deaf = 0u; segs(31); assert(is(0, 0) && !file("degradado.sav"));
    /* an effect: the second number is refused, and then the first one does not go back */
    fresh(0); deaf = eff(1); op(2); segs(60); assert(is(0, 0) && !strcmp(vm_state_name(&g_edges), "write"));
    fresh(2); deaf = eff(0); op(0); segs(60); assert(is(0, 1) && file("bordes.sav")); deaf = 0u; segs(10); assert(is(0, 0) && !file("bordes.sav"));
    fresh(0); deaf = blk[0]; deaf_n = 600u; deaf_at = 1u; op(2); segs(60);                                                 /* the first number is taken, and then none, not even back */
    assert(is(0, 1) && !strcmp(vm_state_name(&g_edges), "write") && file("bordes.sav") && g_edges.nlost == 1u);
    new_vt(); op(0); segs(30); assert(is(0, 1) && file("bordes.sav")); deaf = 0u; segs(10); assert(is(0, 0) && !file("bordes.sav"));
}
static void l_crowd(void) {                         /* what is past the end of the map is not touched, and the log says why */
    fresh(0); crowd = 1; op(1); segs(100); assert(hw == 0u && !strcmp(vg_state_name(&g_grad), "unknown") && times("pieces of memory") == 1);
    crowd = 0; segs(100); assert(is(500, 0)); op(0); segs(5); assert(is(0, 0));
}
static void l_disk(void) {                          /* nothing is changed that could not be saved */
    char j[768];
    fresh(0); disk(1000); op(1); segs(40);
    assert(is(0, 0) && hw == 0u && !strcmp(vg_state_name(&g_grad), "disk") && !file("degradado.sav") && !file("degradado.sav.tmp"));
    disk(0); op(0); loops(3); op(1); segs(5); assert(is(500, 0));
    disk(1000); weather(WX, 30u, 0x6b1234f3u); segs(400);                                                                  /* one more weather, and no room */
    vt_bridge_edges_json(j, sizeof(j));
    assert(is(500, 0) && strstr(j, "\"state\":\"applied\",\"weathers\":26,\"found\":520,\"changed\":500") && times("could not be saved") == 2);
    disk(0); segs(330); assert(is(520, 0)); op(0); segs(5); assert(is(0, 0));                                              /* room again: that one too */
    fresh(0); op(1); segs(5); assert(is(500, 0)); disk(1000); segs(80); assert(!g_grad.settled && !edges_new(now_ms())); disk(0); segs(5); assert(g_grad.settled);     /* full just when the minute is over */
    dead = 1; g_st.game_attached = 0; vt_bridge_detach(); game(78); segs(20); assert(is(500, 0)); op(0); segs(5); assert(is(0, 0));                                        /* so the next game is not left alone */
    fresh(0); disk(20000); op(2); segs(40); disk(0); assert(is(0, 0) && !file("vineta.bin.tmp") && !file("bordes.sav.tmp")); op(0); segs(5);
}
static void l_ends(void) {                          /* the game ends at any moment; and the brake after a quick end */
    for (int k = 1; k < 60; k += 3) {
        fresh(0); op(k % 2 ? 1 : 4); loops(k); dead = 1; loops(5); g_st.game_attached = 0; vt_bridge_detach(); loops(20);
        game(78); segs(30); op(0); segs(10); assert(is(0, 0));
    }
    fresh(4); dead = 1; g_st.game_attached = 0; vt_bridge_detach(); game(78); segs(60);
    assert(hw == 0u && !strcmp(vg_state_name(&g_grad), "held") && !strcmp(vm_state_name(&g_edges), "held"));                /* still on: hands off */
    op(0); loops(2); op(4); segs(20); assert(is(500, 2));                                                                  /* Original, Quitar */
    dead = 1; g_st.game_attached = 0; vt_bridge_detach(); op(0); game(79); segs(5); op(4); segs(20); assert(is(500, 2));    /* Original while it was closed: once is enough */
    op(0); segs(5); assert(is(0, 0));
}
static void l_closed(void) {                        /* the user closes the game from its menu within the minute: the next one gets the change too */
    fresh(1); assert(is(500, 0) && !g_grad.settled && times("on screen before the change") == 1 && times("on screen after the change") == 1);
    dead = 1; g_fg_guard.menu_ms = 4000u; g_fg_guard.still_ms = 0u; g_fg_end_ms = now_ms(); vt_bridge_detach(); g_st.game_attached = 0;
    game(78); segs(30); assert(is(500, 0) && !strcmp(vg_state_name(&g_grad), "applied")); op(0); segs(5); assert(is(0, 0) && !file("degradado.sav"));
    fresh(1); dead = 1; g_fg_guard.menu_ms = 0u; g_fg_end_ms = now_ms(); vt_bridge_detach(); g_st.game_attached = 0;     /* and not when it was playing */
    game(78); segs(30); assert(is(0, 0) && !strcmp(vg_state_name(&g_grad), "held")); op(0); segs(5);
}
static int tv_n; static char tv[300];
static void b_tv(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(tv, sizeof(tv), f, a); va_end(a); tv_n++; }
static void ends(void) { dead = 1; g_st.game_attached = 0; vt_bridge_detach(); }
static void l_told(void) {                          /* after a quick end: the page knows it with the game closed, and the TV says it once */
    char j[768];
    g_io.notify_fn = b_tv; tv_n = 0;
    fresh(1); vt_bridge_edges_json(j, sizeof(j)); assert(is(500, 0) && strstr(j, "\"changed\":500,\"mark\":1}")); segs(70); vt_bridge_edges_json(j, sizeof(j)); assert(!strstr(j, "mark"));
    ends(); vt_bridge_edges_json(j, sizeof(j)); assert(!strstr(j, "held")); game(78); g_fell_ms = 0u; segs(30); assert(is(500, 0) && !tv_n);          /* a good minute: nothing to say */
    ends(); vt_bridge_edges_json(j, sizeof(j)); assert(strstr(j, "\"state\":\"next_held\""));
    new_vt(); game(79); g_fell_ms = 0u; segs(18); assert(!tv_n); segs(5); assert(hw == 0u && tv_n == 1 && strstr(tv, "Las franjas oscuras se dejan como estaban")); segs(300); assert(tv_n == 1);
    ends(); vt_bridge_edges_json(j, sizeof(j)); assert(strstr(j, "next_held")); new_vt(); game(80); g_fell_ms = 0u; segs(100); assert(hw == 0u && tv_n == 1);
    op(0); segs(3); op(1); segs(20); assert(is(500, 0) && tv_n == 1); ends(); op(0); game(81); g_fell_ms = 0u; segs(60); assert(hw == 0u && tv_n == 1 && !file("degradado.sav"));       /* he has it on Original now */
    g_io.notify_fn = NULL;
}
static void starts(uint32_t execs, int drawing) { new_vt(); g_st.xom_fg_active = execs || !drawing; g_edges_open = g_edges_told = 0; g_edges_since = 0; g_xom_last_execs = execs; g_xom_drawing = drawing; }
static void l_loading(void) {                       /* nothing before the user plays: neither a write nor a read of the weathers */
    uint32_t n;
    fresh(0); starts(0u, 1); op(1);
    segs(59); assert(hw == 0u && !g_edges.pid && edges_new(now_ms())); segs(6); assert(is(500, 0));                        /* nobody tells what is drawn: a minute */
    op(0); segs(5); assert(is(0, 0));
    fresh(0); starts(0u, 1); op(1); segs(50); g_xom_last_execs = 9u; g_st.xom_fg_active = 1; segs(14); assert(hw == 0u); g_xom_drawing = 0; segs(9); assert(hw == 0u);       /* the runtime goes in during the loading: counted from there */
    fresh(0); starts(9u, 0); op(1);
    segs(300); assert(hw == 0u && !g_edges.pid);                                                                           /* a loading screen, however long */
    for (int i = 0; i < 5; i++) { g_xom_drawing = 1; segs(14); g_xom_drawing = 0; loops(1); }                              /* the world comes and goes */
    assert(hw == 0u && !g_edges.pid);
    g_xom_drawing = 1; segs(14); assert(hw == 0u); segs(5); assert(is(500, 0));
    g_xom_drawing = 0; segs(20); assert(is(500, 0)); op(0); segs(5); assert(is(0, 0));                                     /* open once: Original works in the pause menu too */
    /* while the copies are being put into the game it waits; step 2 at work, which lasts minutes, is not that: a change or
     * "Original" in the middle of it is there at once */
    {
        static const uint32_t S[4] = { FG_COPY_S_SEARCH, FG_COPY_S_PROVING, FG_COPY_S_BUILDING, FG_COPY_S_MARKING };
        for (uint32_t i = 0u; i < 4u; i++) {
            fresh(0); g_xom_drawing = 1;
            g_fg_copy.state = S[i]; op(1); segs(5); assert(is(i == 3u ? 500 : 0, 0));
            g_fg_copy.state = 0u; segs(5); assert(is(500, 0));
            g_fg_copy.state = S[i]; op(0); segs(5); assert(is(i == 3u ? 0 : 500, 0));
            g_fg_copy.state = 0u; segs(5); assert(is(0, 0));
        }
    }
    /* the next step of fg_copy waits for the minute after the change, not longer, and not when there is none */
    fresh(0); g_xom_drawing = 1; assert(!edges_new(now_ms())); op(1); loops(1); assert(edges_new(now_ms()));
    for (n = 0u; edges_new(now_ms()) && n < 400u; n++) segs(1);
    assert(n >= 60u && n <= 75u && g_grad.settled); segs(30); assert(!edges_new(now_ms()));
    fresh(0); table(0u); op(1); for (n = 0u; edges_new(now_ms()) && n < 400u; n++) segs(1);
    assert(n <= 62u && hw == 0u); table(WX); segs(70); assert(is(500, 0)); op(0); segs(5);                                 /* no table for long: the steps go on without it */
    fresh(1); dead = 1; g_st.game_attached = 0; vt_bridge_detach(); assert(!g_edges_open);
    game(78); segs(2); assert(!strcmp(vg_state_name(&g_grad), "held") && !edges_new(now_ms())); op(0); segs(5);
}
static void l_saves(void) {                         /* another saved game is loaded: not a write while the weathers are filled again, and then all of them */
    static uint8_t keep[25][VG_SLOT];
    uint32_t h;
    fresh(1); segs(70); assert(is(500, 0)); g_st.xom_fg_active = 1; g_xom_last_execs = 9u; g_xom_drawing = 0; h = hw; refill(); g_grad.turn = 5u;
    for (uint32_t s = 0u; s < 25u; s++) { memcpy(keep[s], at(WX + (uint64_t)s * VG_SLOT, VG_SLOT), VG_SLOT); memset(at(WX + (uint64_t)s * VG_SLOT, VG_SLOT), 0, VG_SLOT); }
    segs(4);
    for (uint32_t s = 0u; s < 25u; s++) { memcpy(at(WX + (uint64_t)s * VG_SLOT, VG_SLOT), keep[s], VG_SLOT); loops(9); }
    assert(hw == h && g_grad.state == VG_WRITE);
    op(0); segs(5); assert(is(0, 0) && hw == h); op(1); segs(5); assert(hw == h);      /* he changes his mind in the loading screen */
    g_xom_drawing = 1; segs(20); assert(is(500, 0));
    g_xom_drawing = 0; op(0); segs(5); assert(is(0, 0));                                                                    /* and Original in the pause menu, at once */
    /* frame generation went in, saw nothing drawn, and was taken out again: a minute, not for ever */
    fresh(0); starts(0u, 0); g_st.xom_fg_active = 0; op(1); segs(66); assert(is(500, 0)); op(0); segs(5); assert(is(0, 0));
    g_xom_drawing = 1; g_st.xom_fg_active = 0;
}
/* the layer over the weathers: dusk (0.8 of it) and night, with their names, far from the table; what the screen shows is made of them */
#define KEYS (TABLE - (30ull << 20))
static const uint32_t KEY_NAME[3] = { 0x0ca6e525u, 0x71dff9d7u, VK_NAME };
static void sky_segs(int n, float dusk) {
    for (n *= 20; n--; ) {
        float a = vm_u32(at(KEYS + 20u, 4u)) == VK_ONE ? 1.0f : 0.2f, b = vm_u32(at(KEYS + 0x9014u, 4u)) == VK_ONE ? 1.0f : 0.3f;
        live(704u, 1.5f * dusk + 0.1f * (1.0f - dusk)); live(705u, 0.9f * dusk + 1.1f * (1.0f - dusk)); live(706u, a * dusk + b * (1.0f - dusk));
        loops(1);
    }
}
static void l_keys(void) {
    char j[896];
    fresh(0);
    for (uint32_t k = 1u; k < 3u; k++)
        for (uint32_t i = 0u; i < 3u; i++) { uint8_t *p = at(KEYS + (k - 1u) * 0x9000u + i * 8u, 8u); memcpy(p, &KEY_NAME[i], 4u); memcpy(p + 4, &VK_KEY[k][i], 4u); }
    allow(KEYS + 20u, 4); allow(KEYS + 0x9014u, 4);
    op(1); sky_segs(40, 0.8f); assert(is(500, 0));      /* the minute of the weathers: the search goes on, and not a write more */
    sky_segs(60, 0.8f); assert(is(500, 1) && g_keys.state == VK_WATCH && file("llaves.sav"));
    vt_bridge_edges_json(j, sizeof(j)); assert(strstr(j, "\"keys\":{\"state\":\"applied\"") && strstr(j, "\"changed\":1}"));
    sky_segs(60, 0.8f); sky_segs(30, 0.1f); assert(is(500, 2));             /* the night: its key is found and changed too */
    sky_segs(70, 0.1f); assert(is(500, 2) && g_keys.settled && vt_bridge_edges_json(j, sizeof(j)) < 880);
    new_vt(); g_edges_open = 1; sky_segs(130, 0.1f); assert(is(500, 1)); sky_segs(20, 0.8f); assert(is(500, 2));            /* a new daemon: back, and again */
    op(0); sky_segs(6, 0.1f); assert(is(0, 0) && !file("llaves.sav") && !file("degradado.sav"));
}
static void l_wish(void) {                          /* no_vignette=1 from before, and dark_edges=1 from before revision 4: the game's own bands, until he chooses "Quitar" */
    static const char OLD[] = "cfg_rev=2\nxom_seen=1\nhz_seen=60\nfg=1\nfg_mode=3\nno_vignette=1\n";
    struct vt_config keep = g_st.cfg;
    FILE *f;
    fresh(0); f = fopen("./w.cfg", "w"); assert(f && fputs(OLD, f) >= 0); fclose(f);
    vt_bridge_test_config = "./w.cfg"; vt_bridge_reload_config();
    assert(!g_st.cfg.dark_edges && !g_st.cfg.edges_auto);
    f = fopen("./w.cfg", "w"); assert(f && fputs("cfg_rev=3\nxom_seen=1\nhz_seen=60\nfg=1\nfg_mode=3\nno_vignette=1\ndark_edges=1\nedges_auto=0\n", f) >= 0); fclose(f);
    vt_bridge_reload_config(); assert(!g_st.cfg.dark_edges); vt_bridge_attach_ex(77u, BASE, 1); assert(!g_edges_open); segs(70); assert(hw == 0u);
    assert(!vt_config_set_kv(&g_st.cfg, "dark_edges", "1") && vt_config_save(&g_st.cfg, "./w.cfg") == 0); vt_bridge_reload_config(); assert(g_st.cfg.dark_edges == 1u);     /* chosen again: it stays */
    vt_bridge_detach(); game(177); vt_bridge_attach_ex(177u, BASE, 1);
    segs(59); assert(hw == 0u); segs(6); assert(is(500, 0) && file("degradado.sav"));
    /* the game ends within the minute: the next one is left alone, and Original and Quitar bring it back */
    dead = 1; vt_bridge_detach(); game(78); vt_bridge_reload_config(); segs(60);
    assert(g_st.cfg.dark_edges == 1u && hw == 0u && !strcmp(vg_state_name(&g_grad), "held") && times("the last game ended within a minute") == 1);
    assert(!vt_config_set_kv(&g_st.cfg, "dark_edges", "0") && !g_st.cfg.edges_auto); g_st.on_config_save = on_config_save_cb; g_st.on_config_save(&g_st);
    segs(5); assert(is(0, 0) && !file("degradado.sav"));
    /* he has said Original: never again by itself, whatever is started again */
    vt_bridge_reload_config(); assert(g_st.cfg.no_vignette == 1u && g_st.cfg.dark_edges == 0u && g_st.cfg.edges_auto == 0u);
    vt_bridge_detach(); game(79); vt_bridge_attach_ex(79u, BASE, 1); segs(120); assert(hw == 0u && !g_st.cfg.dark_edges);
    { static char t[4096]; size_t n; struct vt_config q; f = fopen("./w.cfg", "rb"); assert(f); n = fread(t, 1, sizeof(t), f); fclose(f);        /* and his answer is before the old wish in the file */
      for (size_t k = 0u; k <= n; k++) { f = fopen("./w2.cfg", "wb"); assert(f && fwrite(t, 1, k, f) == k); fclose(f); vt_config_load(&q, "./w2.cfg"); assert(!q.dark_edges); } remove("./w2.cfg"); }
    /* a copy that was not known to be protected: decided when the first game says so, and written down */
    f = fopen("./w.cfg", "w"); assert(f && fputs("fg=1\nno_vignette=1\n", f) >= 0); fclose(f);
    vt_bridge_detach(); vt_bridge_reload_config(); assert(!g_st.cfg.dark_edges && g_st.cfg.edges_auto == 2u);
    game(80); vt_bridge_attach_ex(80u, BASE, 1); { struct vt_config q; assert(!vt_config_load(&q, "./w.cfg") && !q.dark_edges && !q.edges_auto && q.xom_seen == 1u); }
    segs(70); assert(is(0, 0) && hw == 0u);
    vt_bridge_detach(); vt_bridge_test_config = NULL; remove("./w.cfg"); g_st.cfg = keep;
}
/* The colours in the real loop, with frame generation in the game: the pointer in the runtime's page and the turn of the others. What
 * the changed numbers do is in test_look.c. */
static uint64_t lk_fn(void) { uint64_t f; memcpy(&f, at(LKD + LK_PTR_OFF, 8u), 8u); return f; }
static struct lk_page *lk_pg(void) { return (struct lk_page *)(void *)at(LKD + LK_PAGE_OFF, sizeof(struct lk_page)); }
static void lk_play(int s, int draws) {
    struct fg_rt_ctx *c = (struct fg_rt_ctx *)(void *)at(BASE + vt_profile_get()->fg_rt_ctx_rva, sizeof(*c));
    for (int i = 0; i < s * 20; i++) { if (draws) { c->exec_count += 2u; if (lk_fn() == LKC - LK_BELOW) lk_pg()->calls += 2u; } loops(1); }
}
static void lk_game(int pid) {
    const uint64_t m[3] = { 0x3147464d4f585456ull, LKC, LKD }, fn = BASE + vt_profile_get()->taa2u_exec_rva;
    float *a;
    game(pid); g_edges_open = g_edges_told = 0; g_xom_drawing = 1; g_edges_since = 0; g_xom_last_execs = 0u;
    ((struct fg_rt_ctx *)(void *)at(BASE + vt_profile_get()->fg_rt_ctx_rva, sizeof(struct fg_rt_ctx)))->reg_state = 8u;
    memset(at(LKD, 0x4000u), 0x77, 0x4000u); memset(at(LKC & ~0x3fffull, 0x4000u), 0, 0x4000u);
    memcpy(at(LKD + 0x18u, 24u), m, 24u); memcpy(at(LKD + LK_PTR_OFF, 8u), &fn, 8u);
    a = (float *)(void *)at(BASE + LK_RVA_ARR, LK_VARS * 4u);
    for (uint32_t i = 0u; i < LK_VARS; i++) a[i] = i == 702u || (i >= 723u && i <= 725u) ? 0.5f : 1.0f;
    g_look.pid = 0u; g_st.xom_fg_data_va = LKD; g_st.xom_fg_active = 1;
}
static void lk_ask(float sat) { struct vt_state *st = &g_st; vt_sliders_defaults(&st->sliders); st->sliders.saturation = sat; vt_build_shm(&st->shm, 0u, &st->sliders, 1.0f); st->shm.frame_count = 1000u; }
static void l_look(void) {
    const uint64_t fn = BASE + vt_profile_get()->taa2u_exec_rva;
    const struct vt_config keep = g_st.cfg;
    char j[160];
    fresh(0); lk_ask(1.0f); lk_game(90); lk_play(60, 1); assert(lk_fn() == fn && lk_pg()->magic == 0x77777777u && !file("colores.sav"));      /* Original: not a byte */
    lk_ask(1.4f); assert(g_look.state == LK_OFF); lk_play(25, 1); assert(lk_fn() == LKC - LK_BELOW && lk_pg()->pub <= 1u && file("colores.sav"));
    { const struct lk_ent *t = &lk_pg()->tab[lk_pg()->pub][1]; assert(t->off == 659u * 4u && t->mul == 1.4f && t->add == 0.0f); }
    lk_play(70, 1); assert(g_look.settled);
    assert(vt_bridge_look_json(j, sizeof(j)) > 0 && strstr(j, "\"state\":\"on\"") && strstr(j, "\"seen\":\"eye\""));
    lk_ask(1.0f); lk_play(2, 1); assert(lk_fn() == fn);
    lk_game(91); lk_ask(1.4f); lk_play(30, 0); assert(lk_fn() == fn); lk_play(12, 1); assert(lk_fn() == fn); lk_play(8, 1); assert(lk_fn() != fn);       /* loading, and fifteen seconds of play */
    memset(&g_look, 0, sizeof(g_look)); lk_play(1, 1); lk_ask(1.0f); lk_play(2, 1); assert(lk_fn() == fn);                  /* a new daemon takes out what the old one put in */
    lk_game(92); g_st.is_pro = 1; lk_ask(1.4f); lk_play(40, 1); g_st.is_pro = 0; assert(lk_fn() == fn);
    lk_game(93); g_st.xom_fg_active = 0; lk_play(80, 1); assert(lk_fn() == fn); assert(vt_bridge_look_json(j, sizeof(j)) == 4);
    /* what an older version saved and never did anything does not begin by itself; what he chooses afterwards stays */
    remove("./colores.v1"); g_st.cfg.xom_seen = 0u; g_st.cfg.preset = 1u; g_st.cfg.sliders_custom = 1u; look_once(); assert(g_st.cfg.preset == 1u && !file("colores.v1"));
    g_st.cfg.xom_seen = 1u; look_once(); assert(!g_st.cfg.preset && !g_st.cfg.sliders_custom && !g_st.shm.count && file("colores.v1") && g_cfg_save_dirty);
    g_st.cfg.preset = 2u; look_once(); assert(g_st.cfg.preset == 2u); remove("./colores.v1"); on_live_update_cb(&g_st); look_once(); assert(g_st.cfg.preset == 2u);
    g_cfg_save_dirty = 0; g_st.cfg = keep; g_st.xom_fg_active = 0; g_st.xom_fg_data_va = 0u; g_edges_open = 1; lk_ask(1.0f); g_xom_drawing = 1; g_look.pid = 0u;
}
/* "Quitar" with frame generation in the game: the bands go through the colours; no search, not a write into the weathers. The game's own numbers are
 * read where ours never are. What the numbers do on the way is in test_look.c. */
static uint64_t lk_img(int k) { static const uint64_t O[3] = { 0x3000u, 0x3200u, 0x3300u }; return (LKC & ~0x3fffull) + O[k]; }
static void band_hour(float top, float mid, float low) {
    const uint32_t V[] = { 704, 705, 706, 711, 712, 713, 723, 724, 725, 702, 703, 733, 734, 735 }; const float F[] = { top, mid, low, 3.0f, 1.0f, 3.0f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 3.0f, 1.0f, 3.0f };
    for (uint32_t i = 0u; i < 14u; i++) { memcpy(at(BASE + VM_RVA_FRAME + VM_FRAME_GAME + V[i] * 4u, 4u), &F[i], 4u); live(V[i], V[i] == 704u || V[i] == 706u ? fmaxf(1.0f, F[i]) : F[i]); }
}
static void band_exposure(int takes) {              /* the pixel with the exposure: it follows ours, or goes its own way */
    static uint32_t t_; uint32_t w[8] = { 0 }; uint64_t a = lk_img(1), d = lk_img(2), px = (LKC & ~0x3fffull) + 0x3800u, o = lk_img(0); const struct lk_page *g = lk_pg(); float e[4];
    memcpy(at(o + 0x28u, 8u), &a, 8u); memcpy(at(a + 0x18u, 8u), &d, 8u); w[0] = (uint32_t)(px >> 8); w[1] = (uint32_t)(px >> 40) | 77u << 20; memcpy(at(d, 32u), w, 32u); memcpy(&lk_pg()->obj, &o, 8u);
    e[2] = -6.0f + 0.002f * sinf((float)t_++ / 90.0f) + (takes && g->pub <= 1u ? g->tab[g->pub][9].add : 0.0f); e[1] = e[2]; e[0] = exp2f(e[1]); e[3] = 0.0f; memcpy(at(px, 16u), e, 16u);
}
static void band_play(int s, int exposure) { for (int i = 0; i < s * 20; i++) { struct fg_rt_ctx *c = (struct fg_rt_ctx *)(void *)at(BASE + vt_profile_get()->fg_rt_ctx_rva, sizeof(*c)); c->exec_count += 2u;
    if (lk_fn() == LKC - LK_BELOW) { lk_pg()->calls += 2u; if (exposure) band_exposure(exposure > 0); } loops(1); } }
static int band_in(void) { const struct lk_page *g = lk_pg(); const struct lk_ent *t; if (lk_fn() != LKC - LK_BELOW || g->pub > 1u) return 0; t = &g->tab[g->pub][LK_BANDS];
    return t[0].off == 704u * 4u && t[1].off == 706u * 4u && t[0].mul == 1.0f && t[1].mul == 1.0f && !t[0].add && !t[1].add && t[0].lo == 1.0f && t[1].lo == 1.0f && t[0].hi == LK_BIG && t[1].hi == LK_BIG; }
static void l_bands(void) {
    const uint64_t fn = BASE + vt_profile_get()->taa2u_exec_rva; const struct vt_config keep = g_st.cfg; char j[896], k[160]; uint32_t n;
#define HURRY() (vt_bridge_edges_json(j, sizeof(j)), vt_bridge_look_json(k, sizeof(k)))
    /* in after a quarter of a minute of play, with its mark; and then nothing of the search and of the table for ever, at any hour */
    fresh(0); lk_ask(1.0f); lk_game(94); band_hour(0.1f, 1.1f, 0.3f); op(1); band_play(14, 1); assert(lk_fn() == fn && edges_new(now_ms())); band_play(20, 1);
    assert(band_in() && file("colores.sav")); HURRY();
    assert(strstr(k, "\"seen\":\"eye\"") && strstr(k, "\"n\":0,\"bands\":1,\"mark\":1}") && strstr(j, "0.10,1.10,0.30]"));      /* what the game asks for, not ours */
    band_play(80, 1); HURRY(); assert(g_look.settled && band_in() && !strstr(k, "mark"));
    n = g_edges.reads; for (int h = 0; h < 8; h++) { band_hour(h & 1 ? 1.5f : 0.1f, h & 1 ? 0.9f : 1.1f, h & 1 ? 0.2f : 0.3f); band_play(120, 1); assert(band_in()); }
    assert(g_edges.reads - n < 100u && is(0, 0) && !g_keys.scans && !g_keys.done && g_keys.state == VK_OFF && !g_grad.dirty && !file("degradado.sav") && !file("llaves.sav") && !file("vineta.bin"));
    /* a colour and the bands do not get into each other's way; Original in the pause menu, too */
    lk_ask(1.4f); band_play(1, 1); assert(band_in()); op(0); band_play(1, 1); assert(!band_in() && lk_fn() != fn && lk_pg()->tab[lk_pg()->pub][1].mul == 1.4f); lk_ask(1.0f); band_play(1, 1); assert(lk_fn() == fn);
    op(1); band_play(2, 1); assert(band_in()); g_xom_drawing = 0; op(0); segs(2); assert(lk_fn() == fn); g_xom_drawing = 1;
    /* the game falls within the minute: the page says so with the game closed, and the next one is left alone, by the search as well */
    lk_game(195); op(1); band_play(20, 1); assert(band_in() && g_look.settled); ends(); vt_bridge_edges_json(j, sizeof(j)); assert(!strstr(j, "held"));      /* it has had its minute in the game before: in at once, and no longer to blame */
    remove("./colores.sav"); lk_game(95); op(1); band_play(40, 1); assert(band_in() && !g_look.settled); ends(); vt_bridge_edges_json(j, sizeof(j)); assert(strstr(j, "\"state\":\"next_held\""));
    lk_game(96); band_hour(0.1f, 1.1f, 0.3f); band_play(100, 1); HURRY(); assert(lk_fn() == fn && strstr(k, "\"held\"") && is(0, 0) && !g_keys.scans && g_grad.state == VG_OFF); op(0); band_play(1, 1); op(1); band_play(2, 1); assert(band_in());
    /* he closes it from its menu within the minute: that is not a fall */
    g_fg_guard.menu_ms = 4000u; g_fg_guard.still_ms = 0u; g_fg_end_ms = now_ms(); dead = 1; vt_bridge_detach(); g_st.game_attached = 0; vt_bridge_edges_json(j, sizeof(j)); assert(!strstr(j, "held")); lk_game(97); band_play(40, 1); assert(band_in()); op(0); band_play(1, 1); remove("./colores.sav");
    /* switched off, as it is released: nothing goes in and nothing is searched for instead; and what an older daemon left in goes out, at once and for good */
    vt_bridge_test_colours = 0; fresh(0); lk_ask(1.4f); lk_game(198); band_hour(0.23f, 0.8f, 1.4f); op(1); n = hw; band_play(120, 1);
    assert(lk_fn() == fn && hw == n && !file("colores.sav") && is(0, 0) && !g_keys.scans && lk_pg()->magic == 0x77777777u);
    vt_bridge_test_colours = 1; band_play(5, 1); assert(band_in()); vt_bridge_test_colours = 0; memset(&g_look, 0, sizeof(g_look)); band_play(2, 1); assert(lk_fn() == fn); band_play(60, 1); assert(lk_fn() == fn && !lk_trial(&g_look, now_ms()));
    vt_bridge_test_colours = 1; op(0); lk_ask(1.0f); band_play(2, 1); remove("./colores.sav");
    /* it cannot go in (the place is taken): the weathers and the search, as before; and when he has frame generation off */
    fresh(0); lk_game(99); band_hour(0.1f, 1.1f, 0.3f); *at(LKC - 0x50u, 1u) = 1u; op(1); band_play(60, 1); assert(g_look.state == LK_FAIL && lk_fn() == fn); band_play(20, 1); assert(is(500, 0)); op(0); band_play(5, 1); assert(is(0, 0));
    fresh(0); lk_game(100); op(1); g_st.xom_fg_active = 0; band_play(90, 0); assert(is(500, 0) && lk_fn() == fn);
    g_st.xom_fg_active = 1; band_play(40, 1); assert(is(0, 0) && band_in() && !file("degradado.sav")); op(0); band_play(2, 1); assert(lk_fn() == fn); remove("./colores.sav");     /* and on again: what was changed goes back, and the bands go in */
    g_st.cfg = keep; g_cfg_save_dirty = 0; remove("./colores.sav");
    g_st.xom_fg_active = 0; g_st.xom_fg_data_va = 0u; g_edges_open = 1; g_xom_drawing = 1; g_look.pid = 0u; g_edges.game = 0u; lk_ctrl = 0;
}
static void l_original(void) {                      /* "Original" all the time: nothing is written, whatever happens */
    for (uint32_t r = 0u; r < 12u; r++) {
        fresh(0); seed = 1u + r * 7919u; g_st.cfg.fg_measure = 1;
        for (int e = 0; e < 20; e++) {
            switch (rnd() % 7u) {
            case 0: new_vt(); break;
            case 1: g_st.cfg.fg_measure ^= 1u; break;
            case 2: header(0u, 0u); loops(200); header(900u, LIST); break;
            case 3: table(0u); loops(100); table(WX); break;
            case 4: liar = blk[0]; liar_n = 600u; loops(100); liar = 0u; break;
            case 5: no_map_after = 0; loops(100); no_map_after = -1; break;
            default: hole = LIST & ~0x3fffull; loops(100); hole = 0u; break;
            }
            loops(200 + (int)(rnd() % 1000u));
        }
        assert(hw == 0u && !file("bordes.sav") && !file("degradado.sav"));
    }
}
/* Random events, troubles included; then a healthy game, "Original" and 40 s. */
static void l_random(uint32_t rounds, uint32_t s0) {
    static const uint8_t V[] = { 0, 1, 1, 0, 4, 2, 3, 5 };
    uint32_t bad = 0u;
    for (uint32_t r = 0u; r < rounds; r++) {
        int g, v, n;
        fresh(0); seed = (s0 + r * 7919u) | 1u;
        for (int e = 0; e < 25; e++) {
            uint32_t w = 1u + rnd() % (rnd() % 3u ? 8u : 200u), s = rnd() % 25u;
            switch (rnd() % 14u) {
            case 0: case 1: case 2: case 3: op(V[rnd() % 8u]); break;
            case 4: g_st.cfg.fg_measure ^= 1u; break;
            case 5: n = npermit; weather(WX, s, 0x6b000000u | (rnd() & 0xffffffu) | 0x15u); npermit = n; break;
            case 6: table(0u); loops((int)w); if (rnd() & 1u) { new_vt(); loops(2); } if (rnd() & 1u) op(rnd() & 1u); loops((int)w); table(WX); break;
            case 7: header(0u, 0u); loops((int)w); if (rnd() & 1u) op(rnd() & 1u); loops((int)w);
                for (int i = 0; i < npermit; i++) if (permit[i].va < WX) memcpy(at(permit[i].va, 4u), &permit[i].was, (size_t)permit[i].len);
                header(900u, LIST); break;
            case 8: new_vt(); break;
            case 9: if (rnd() & 1u) { liar = blk[rnd() & 1u]; liar_n = 600u; } else { liar = WX + s * VG_SLOT; liar_n = VG_SLOT; }
                loops((int)w); if (rnd() & 1u) { new_vt(); loops(2); } if (rnd() & 1u) op(0); loops((int)w); liar = 0u; break;
            case 10: no_map_after = 0; loops((int)w); no_map_after = -1; break;
            case 11: disk(rnd() & 1u ? 1000 : 30000); n = npermit; weather(WX, s, 0x6b000000u | (rnd() & 0xffffffu) | 0x15u); npermit = n; loops((int)w * 2); disk(0); break;
            case 12: deaf = permit[rnd() % (uint32_t)npermit].va; loops((int)w); if (rnd() & 1u) op(rnd() & 1u); loops((int)w); deaf = 0u; break;
            default: g_fg_copy.state = rnd() & 1u ? FG_COPY_S_SEARCH : 0; break;
            }
            loops((int)w);
        }
        g_fg_copy.state = 0; op(0); segs(40);
        ours(&g, &v);
        if (g || v) { bad++; printf("  seed %u: %d cells and %d effect values are still ours\n", s0 + r * 7919u, g, v); }
    }
    printf("  %u games of 25 events, %u with something left after Original\n", rounds, bad);
    assert(!bad);
}
/* far_ram: the word of the memory map before an address of the game is followed */
static struct vt_map far_m[5] = { { 0x7fe000000ull, 0x802000000ull, 3u, 0u }, { 0x880000000ull, 0x880010000ull, 4u, 0u }, { 0x880010000ull, 0x880020000ull, 5u, 0u },
                                  { 0x880020000ull, 0x880030000ull, 0u, 0u }, { 0x900000000ull, 0x900010000ull, 3u, 0u } };
static int far_map(uint32_t p, struct vt_map *o, int cap) { (void)p; assert(cap >= 5); memcpy(o, far_m, sizeof(far_m)); return 5; }
static uint32_t far_n;
static int far_rd_(uint32_t p, uint64_t va, uint8_t *o, uint32_t n) { (void)p; far_n++; assert(va >= 0x900000000ull && va + n <= 0x900010000ull); memset(o, 1, n); return 0; }
static void l_far(void) {
    const struct vt_bridge_io was = g_io;
    uint8_t b[16];
    g_edges_maps = 0; g_io.map_fn = far_map; g_io.read_mem = far_rd_;
    assert(far_ram(NULL, 0x900000000ull, 16u) && far_ram(NULL, 0x90000fff0ull, 16u) && !far_ram(NULL, 0x90000fff8ull, 16u));                /* all of it in one piece */
    assert(!far_ram(NULL, 0x800000000ull, 8u) && !far_ram(NULL, 0x800000008ull, 8u) && !far_ram(NULL, 0x7ff000000ull, 8u));                 /* also when the map says it is fine */
    assert(!far_ram(NULL, 0x880000000ull, 8u) && !far_ram(NULL, 0x880010000ull, 8u) && !far_ram(NULL, 0x880020000ull, 8u));                 /* code, and what the processor may not read */
    assert(!far_ram(NULL, 0x300000000ull, 8u) && !far_ram(NULL, 0ull, 8u) && !far_ram(NULL, ~0ull, 8u) && !far_ram(NULL, 0x900000000ull, 0u));  /* nothing there */
    assert(far_read(1u, 0x900000000ull, b, 16u) == 0 && far_n == 1u && far_read(1u, 0x800000000ull, b, 16u) == -1 && far_read(1u, 0x880000000ull, b, 16u) == -1 && far_n == 1u);
    g_edges_maps = 0; g_io.map_fn = NULL; assert(!far_ram(NULL, 0x900000000ull, 16u));                                                    /* nobody can tell: not read */
    g_edges_maps = 0; g_io = was;
}
int main(int argc, char **argv) {
    static const struct { const char *name; void (*f)(void); } C[] = { { "only where the memory map allows it", l_far }, { "Quitar is the gradient and nothing else", l_only }, { "what does not read for a moment", l_unread },
        { "writes that are refused", l_refused }, { "more memory pieces than room", l_crowd }, { "a full disk", l_disk }, { "the game ends", l_ends }, { "the user closes it", l_closed }, { "a quick end is told once", l_told }, { "the colours", l_look }, { "the bands go through the colours", l_bands }, { "nothing while the game loads", l_loading }, { "another saved game", l_saves }, { "the layer over the weathers", l_keys }, { "asked for with no_vignette=1", l_wish }, { "Original writes nothing", l_original } };
    struct vt_bridge_io b = { 0 };
    H = calloc(1, HEAPN); D = calloc(1, DATA_N);
    assert(H && D && getrlimit(RLIMIT_FSIZE, &lim) == 0);
    signal(SIGXFSZ, SIG_IGN);
    b.read_mem = b_rd; b.write_mem = b_wr; b.log_fn = b_log; b.map_fn = b_map; g_io = b;
    vt_config_defaults(&g_st.cfg);
    vt_profile_set(vt_profile_by_index(1));
    assert(vt_profile_get()->vt_tc_var_count == VM_VARS && g_st.cfg.dark_edges == 0u);
    for (uint32_t i = 0u; argc < 2 && i < sizeof(C) / sizeof(C[0]); i++) { clock_t t = clock(); fflush(stdout); C[i].f(); printf("ok %s (%.1f s)\n", C[i].name, (double)(clock() - t) / CLOCKS_PER_SEC); }
    l_random(argc > 1 ? (uint32_t)atoi(argv[1]) : 40u, argc > 2 ? (uint32_t)atoi(argv[2]) : 1u);
    clean(); free(H); free(D);
    puts("the dark band in the real loop: all good");
    return 0;
}
