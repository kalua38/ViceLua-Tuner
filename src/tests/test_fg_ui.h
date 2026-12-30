/* (Included by test_fg_daemon.h.) The loan of the game's own image (fg_ui.h), in the pretend game of test_fg_layer.h. What the GPU does is here: a pass per
 * frame, two frames in a row or none, one in ten held for up to 25 ms, each with the two words as they stood when it was sent. The one thing
 * that must never happen is that it reads an address the game has given back. */
#ifndef TEST_FG_UI_H
#define TEST_FG_UI_H
#include "fg_ui.h"
#define FU_DATA 0x300000000ull
#define FU_CTX  0x400000000ull
#define FU_KIT  (FU_DATA + FG_SH_PAGE_OFF)
#define FU_TELL (LA_BUF + FG_SCRATCH_OFF + FG_DESC0_OFF + FG_UI_TELL)
static struct fg_ui fu_m;
static struct fg_sh_kit fu_kit;
static struct fg_rt_ctx fu_ctx;
static uint32_t fu_tell[2][4], fu_next, fu_row, fu_n, fu_reads, fu_writes, fu_right, fu_lost, fu_few, fu_black;
static uint64_t fu_last, fu_moved;                  /* last read of the image; the old one was given back then */
static double fu_mhz, fu_back;                     /* fu_back: the clock of the GPU began again at 0 at this time (rest mode) */
static struct { uint64_t at; uint32_t n, a, b; } fu_q[8];
static uint32_t fu_clock(uint64_t us) { return (uint32_t)((uint64_t)(((double)us - fu_back) * fu_mhz) >> 16); }
static void fu_ran(uint32_t i) {
    const uint32_t clk = fu_clock(fu_q[i].at), left = fu_q[i].b - clk - 32u, t = fu_q[i].n & 1u;
    uint32_t r0 = 0u, r1 = 0u;
    assert(fu_q[i].a & FG_SH_UI_ONE);                       /* with 0 every one of 4140 groups would do the work of one */
    if (fu_q[i].a & FG_UI_READ) {
        if (left <= 0x3dfu) {
            uint64_t img = (uint64_t)(fu_q[i].a & 0xffffffu) << 16;
            if (!(img == la_layer(0) && fu_q[i].at >= fu_moved) && !(img == 0xfbdcf90000ull && fu_q[i].at < fu_moved)) {
                printf("read of 0x%llx at %llu, given back at %llu\n", (unsigned long long)img, (unsigned long long)fu_q[i].at, (unsigned long long)fu_moved);
                assert(0);
            }
            fu_reads++;
            fu_last = fu_q[i].at;
            r0 = 60u | (fu_few ? 0u : 8u) << 12 | (la_hash(fu_q[i].n) % 100u < fu_lost ? 0x10000000u : 0x1000000u);
            r1 = fu_few ? 0u : fu_right;
            if (fu_black) { r0 = 60u | 8u << 12 | 0x8000000u; r1 = 0u; }     /* a fade to black, the interface still in its image: the pass refuses it by itself */
        }
    } else {
        assert(!(fu_q[i].a & FG_UI_USE));
    }
    fu_tell[t][0] = r0; fu_tell[t][1] = r1; fu_tell[t][2] = 0u; fu_tell[t][3] = clk;
}
static void fu_sync(void) {
    uint32_t i;
    while (la_start(fu_next) <= la_us) {
        uint32_t n = fu_next++;
        fu_row = la.menu ? 0u : fu_row + 1u;
        if (fu_row < 2u) continue;                          /* fg_copy_prev */
        assert(fu_n < 8u);
        fu_q[fu_n].at = la_start(n) + (la_hash(n * 3u) % 10u ? 0u : la_hash(n * 5u) % 25000u);
        fu_q[fu_n].n = n;
        fu_q[fu_n].a = fu_kit.pre[n & 1u][FG_SH_PRE_UI - 4u] == FG_SH_PRE_UI_HEAD ? fu_kit.pre[n & 1u][FG_SH_PRE_UI] : FG_SH_UI_ONE;  /* else the packets of before */
        fu_q[fu_n++].b = fu_kit.pre[n & 1u][FG_SH_PRE_UI + 1u];
    }
    for (i = 0u; i < fu_n; )
        if (fu_q[i].at <= la_us) { fu_ran(i); memmove(&fu_q[i], &fu_q[i + 1u], (--fu_n - i) * sizeof(fu_q[0])); } else i++;
}
static void fu_nap(uint32_t us) { while (us > 5000u) { la_nap(5000u); fu_sync(); us -= 5000u; } la_nap(us); fu_sync(); }
static int fu_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    uint64_t img = la_layer(0);
    int rc = 0;
    fu_sync();
    if (a >= FU_KIT && a + n <= FU_KIT + sizeof(fu_kit)) memcpy(o, (const uint8_t *)&fu_kit + (a - FU_KIT), n);
    else if (a >= FU_CTX && a + n <= FU_CTX + sizeof(fu_ctx)) memcpy(o, (const uint8_t *)&fu_ctx + (a - FU_CTX), n);
    else if (a == FU_TELL || a == FU_TELL + 0x2000u) memcpy(o, fu_tell[a != FU_TELL], n);
    else if (a >= img && a + n <= img + 0x2010000u) memset(o, 5, n);
    else if (a >= 0xfb00000000ull && a < 0xff00000000ull) rc = -1;              /* given back */
    else return la_rd(pid, a, o, n);
    la_nap(la.cost); fu_sync();
    return rc;
}
static int fu_wr(uint32_t pid, uint64_t a, const uint8_t *d, uint32_t n) {
    uint32_t p, ok = 0u;
    assert(pid == 77u && n == 4u);
    fu_sync();
    for (p = 0u; p < 2u; p++) {
        uint64_t w = FU_KIT + offsetof(struct fg_sh_kit, pre) + (p * FG_SH_PRE_WORDS + FG_SH_PRE_UI) * 4ull;
        ok |= a == w || a == w + 4u;
    }
    assert(ok && fu_kit.pre[0][25] == FG_SH_PRE_UI_HEAD && fu_kit.pre[1][25] == FG_SH_PRE_UI_HEAD);     /* nothing else, and only where there is room for it */
    memcpy((uint8_t *)&fu_kit + (a - FU_KIT), d, 4u);
    fu_writes++;
    la_nap(la.cost); fu_sync();
    return 0;
}
static const struct fg_layer_io fu_io = { fu_rd, fu_nap, la_now };
static const struct fg_ui_io fu_u = { &fu_io, fu_wr };
static struct fg_ui_now fu_now = { LA_BUF, FU_DATA, FU_CTX, 1u, 1u, 120u, 0u };
static uint32_t fu_every, fu_most;
static uint32_t fu_go(double s, uint32_t until) {            /* a turn every so many us, until this state */
    uint64_t end = la_us + (uint64_t)(s * 1e6);
    while (la_us < end && fu_m.state != until) {
        uint32_t took = fg_ui_turn(&fu_m, &fu_u, 77u, &fu_now);
        fu_most = took > fu_most ? took : fu_most;
        fu_nap(took < fu_every ? fu_every - took : 2000u);
        if (la_hash((uint32_t)la_us) % 4u == 0u) fu_nap(la_hash((uint32_t)la_us + 1u) % 3000u);
    }
    return fu_m.state;
}
static void fu_kit_ui(uint32_t ui) {
    static const uint8_t code[8] = { 0 };
    struct fg_sh_src src[FG_SH_SRCS] = { { code, 8u, 32u, 0u, 1u }, { code, 8u, 56u, 0u, 1u }, { code, 8u, 32u, 1u, 1u } };
    struct fg_sh_host h;
    memset(&h, 0, sizeof(h));
    assert(fg_sh_lay(&h, src));
    fg_sh_build(&h, src, LA_BUF + FG_SCRATCH_OFF, ui ? FG_SH_WANT_UI : 0u, &fu_kit);
}
static void fu_new(void) {
    la_new();
    memset(&fu_m, 0, sizeof(fu_m)); memset(&fu_ctx, 0, sizeof(fu_ctx)); memset(fu_tell, 0, sizeof(fu_tell));
    fu_ctx.reg_state = FG_BUFFER_REGISTERED; fu_ctx.fg_buf_va = LA_BUF; fu_ctx.swap_bufs[0] = 0x900000000ull; fu_ctx.swap_bufs[1] = 0x902000000ull;
    fu_kit_ui(1u);
    for (fu_next = 0u; la_start(fu_next) <= la_us; fu_next++) { }
    fu_n = fu_row = fu_reads = fu_writes = fu_lost = 0u; fu_right = 8u; fu_mhz = 100.; fu_back = 0.; fu_moved = 0u; fu_every = 12000u; fu_now.may = fu_now.ready = 1u; fu_now.room = 120u;
}
static void fu_same(void) {                                  /* the game's images are at home again */
    la.gone = 0u; fu_moved = 0u;
}

static void test_fg_ui(void) {
    char b[720], js[704];
    uint32_t i, k, most = 0u, moved = 0u, cut = 0u;
    uint64_t t;

    /* the usual way, with a look every 12 and every 20 ms */
    for (k = 0u; k < 2u; k++) {
        fu_new(); fu_every = k ? 20000u : 12000u;
        t = la_us;
        assert(fu_go(60.0, FG_UI_LOOKING) == FG_UI_LOOKING && fu_m.loans == 1u && fu_m.base == la_layer(0) && fu_m.clk_ok >= 2u && fu_m.whole == FG_UI_SPOTS);
        assert(la_us - t < (k ? 30000000u : 9000000u) && !fu_reads);
        fu_now.may = 2u; fu_now.trial = 2u;                  /* the first time ever: all of them */
        assert(fu_go(60.0, FG_UI_USING) == FG_UI_USING && fg_ui_agrees(&fu_m) == 1u && fu_m.good >= FG_UI_LOOKS);
        fu_now.trial = 0u;
        for (i = 0u; i < 400u; i++) {                        /* on and on, and never for longer than the loan */
            fu_go(0.1, 99u);
            assert((fu_m.word & FG_UI_USE) && (int32_t)(fu_m.limit - fu_clock(la_us)) <= (int32_t)FG_UI_LEASE);
        }
        assert(fu_m.loans == 1u && fu_m.late < 12u && fu_m.use_ms > 30000u && fu_m.use_ms < 45000u && fu_most < 9000u);
        assert(fu_writes < 2u * 13u * 120u);
        if (la_loud) { fg_ui_text(&fu_m, b, sizeof(b)); printf("%s\n", b); }
    }
    assert(fg_ui_text(&fu_m, b, sizeof(b)) < 640 && fg_ui_json(&fu_m, 2u, 0u, 0u, js, sizeof(js)) < 600 && strstr(js, "\"state\":4"));

    /* the daemon is gone: the passes stop reading by themselves */
    t = la_us; fu_nap(3000000u);
    assert(fu_last - t <= 300000u + 1000u && fu_last > t);
    assert(fu_go(5.0, 99u) == FG_UI_USING && fu_m.loans == 1u);     /* and with it back they go on */

    /* Rest mode with the game open: the daemon was away for 13 s, and the GPU's clock may begin again at 0. Then every loan lay far ahead of it, the passes
     * refused them all, and none was made anew: no masks for as long as that clock needed to catch up. */
    fu_nap(6500000u); fu_back = (double)la_us; fu_nap(6500000u);
    k = fu_m.good; assert(fu_go(20.0, 99u) == FG_UI_USING); if (fu_m.good < k + 200u) printf("  after rest mode: only %u passes with a mask in 20 s, limit %u, clock %u\n", fu_m.good - k, fu_m.limit, fu_clock(la_us)); assert(fu_m.good >= k + 200u);

    /* the game makes its output anew: at once */
    fu_ctx.swap_bufs[0] ^= 0x4000000ull; fg_ui_turn(&fu_m, &fu_u, 77u, &fu_now);
    assert(fu_m.drops[FG_UI_D_REMADE] == 1u && fu_kit.pre[0][FG_SH_PRE_UI] == FG_SH_UI_ONE && fu_kit.pre[1][FG_SH_PRE_UI] == FG_SH_UI_ONE);
    assert(fu_go(8.0, FG_UI_USING) == FG_UI_USING);

    /* no draw names it any more (no interface on the screen): the loan ends, and comes back with it */
    la.have = 0u; fu_go(6.0, FG_UI_CLOCK); assert(fu_m.state == FG_UI_CLOCK && fu_m.drops[FG_UI_D_GONE] == 2u);      /* one of them was the clock */
    fu_go(5.0, 99u); assert(!(fu_m.word & FG_UI_READ));
    la.have = 1u; assert(fu_go(8.0, FG_UI_USING) == FG_UI_USING);

    /* not allowed any more, or the packets have no room for the words: not one write into them */
    fu_now.may = 0u; fg_ui_turn(&fu_m, &fu_u, 77u, &fu_now); assert(fu_m.state == FG_UI_OFF && fu_kit.pre[0][FG_SH_PRE_UI] == FG_SH_UI_ONE);
    fu_now.may = 2u; assert(fu_go(12.0, FG_UI_USING) == FG_UI_USING);
    for (i = 0u; i < 2u; i++) {                              /* the bridge has heard of it already; or not yet, for half a second */
        fu_kit_ui(0u); k = fu_writes; fu_now.ready = i;
        for (uint32_t j = 0u; j < 40u; j++) {
            fu_tell[j & 1u][3] = fu_clock(la_us);
            fg_ui_turn(&fu_m, &fu_u, 77u, &fu_now); la_nap(12000u);
            for (fu_next = 0u; la_start(fu_next) <= la_us; fu_next++) { }
            fu_n = 0u;
        }
        assert(fu_writes == k && !(fu_m.word & FG_UI_READ));
        fu_now.ready = 1u; fu_kit_ui(1u); assert(fu_go(12.0, FG_UI_USING) == FG_UI_USING);
    }
    fu_kit_ui(1u); assert(fu_go(12.0, FG_UI_USING) == FG_UI_USING);
    fu_now.room = 121u; fg_ui_turn(&fu_m, &fu_u, 77u, &fu_now); assert(fu_m.state == FG_UI_OFF);

    /* Menus of any length, in which the image may go somewhere else; the daemon stands still at any moment, for up to 4 s, also over a whole menu */
    fu_new(); fu_now.may = 2u; assert(fu_go(60.0, FG_UI_USING) == FG_UI_USING);
    for (i = 0u; i < 400u; i++) {
        uint32_t len = 60000u + la_hash(i * 11u) % (i % 3u ? 900000u : 5000000u), goes = la_hash(i * 13u) % 2u && len > 450000u, stall = la_hash(i * 17u) % 3u == 0u;
        fu_go(0.2 + la_hash(i * 19u) % 4000u / 1000.0, 99u);
        if (stall && la_hash(i) % 2u) fu_nap(la_hash(i * 23u) % 700000u);
        la.menu = 1u;
        t = la_us;
        if (goes) {                                         /* never in the first 100 ms: it waits for its own GPU */
            if (stall) fu_nap(100000u + la_hash(i * 29u) % (len - 100000u)); else fu_go((100000u + la_hash(i * 29u) % (len - 100000u)) / 1e6, 99u);
            if (la.gone) fu_same(); else la.gone = 1u;
            fu_moved = la.gone ? la_us : 0u;
            if (!la.gone) {                                 /* back home: what is read in between is at the new place, so the clock of this test begins again */
                assert(!fu_n || !(fu_q[0].a & FG_UI_READ) || fu_q[0].at > la_us);
            }
            moved++;
        }
        if (la_us < t + len) { if (stall) fu_nap((uint32_t)(t + len - la_us)); else fu_go((double)(t + len - la_us) / 1e6, 99u); }
        la.menu = 0u;
        cut += stall;
        t = la_us; k = fu_m.loans;
        if (i % 4u == 0u) { if (fu_go(12.0, 99u) != FG_UI_USING) { fg_ui_text(&fu_m, b, sizeof(b)); printf("%u: %s | gone %u missed %u same %u whole %u ago %u rec %u\n", i, b, fu_m.walk.gone, fu_m.walk.missed, fu_m.walk.same, fu_m.whole, la_now() - fu_m.stamp_us, la_now() - fu_m.rec_us); assert(0); } most = fu_m.loans - k > most ? fu_m.loans - k : most; }
    }
    assert(moved > 80u && cut > 80u && fu_reads > 20000u && fu_m.drops[FG_UI_D_MENU] > 100u && most <= 2u);

    /* proven in an earlier game: a third of the passes, not less; and with another image never */
    fu_new(); fu_now.may = 2u;
    assert(fu_go(60.0, FG_UI_USING) == FG_UI_USING && fu_m.good >= FG_UI_LOOKS_AGAIN && fu_m.good < FG_UI_LOOKS_AGAIN + 10u && fu_m.asked >= FG_UI_POINTS);
    fu_new(); fu_now.may = 2u; fu_right = 7u; assert(fu_go(25.0, FG_UI_USING) != FG_UI_USING && !(fu_m.word & FG_UI_USE));
    /* a clock that does not go at 100 MHz, or not at all: nothing is ever read */
    fu_new(); fu_mhz = 55.; assert(fu_go(30.0, FG_UI_STOPPED) == FG_UI_STOPPED && fu_m.why == FG_UI_W_CLOCK && !fu_reads);
    fu_new(); fu_mhz = 0.; assert(fu_go(30.0, FG_UI_LOOKING) == FG_UI_CLOCK && !fu_reads);
    /* another image than the one on the screen; one that is refused too often; one or the other now and then */
    fu_new(); fu_right = 3u; fu_now.may = 2u; assert(fu_go(90.0, FG_UI_STOPPED) == FG_UI_STOPPED && fu_m.why == FG_UI_W_WRONG && !(fu_kit.pre[0][FG_SH_PRE_UI] & FG_UI_READ));
    fu_new(); fu_lost = 45u; fu_now.may = 2u; assert(fu_go(200.0, FG_UI_STOPPED) == FG_UI_STOPPED && fu_m.why == FG_UI_W_REFUSED && !fu_m.use_ms);
    fu_new(); fu_lost = 2u; fu_now.may = 2u; assert(fu_go(90.0, FG_UI_USING) == FG_UI_USING && !fu_m.backs);
    /* The game fades to black with its interface still in the image: right after the loan began, and again and again for two hours. The passes refuse it, that is all */
    for (i = 1u; i < 8u; i++) {
        fu_new(); fu_now.may = 2u; assert(fu_go(60.0, FG_UI_LOOKING) == FG_UI_LOOKING);
        fu_go(i * 0.6, 99u); fu_black = 1u; fu_go(3.0, 99u); assert(!(fu_m.word & FG_UI_USE)); fu_black = 0u;
        assert(fu_go(120.0, FG_UI_USING) == FG_UI_USING && !fu_m.why);
    }
    for (i = 0u; i < 24u; i++) { fu_go(297.0, 99u); assert(fu_m.state == FG_UI_USING); fu_black = 1u; fu_go(3.0, 99u); fu_black = 0u; }
    assert(fu_m.backs <= 1u && fu_m.refused[1] > 1000u && fg_ui_text(&fu_m, b, sizeof(b)) < 680 && strstr(b, " | loans") && strstr(b, " | loans") - b < 440 && strstr(b, "it covers 2 % of the screen, at most 2"));
    fu_new(); fu_now.may = 2u; assert(fu_go(60.0, FG_UI_LOOKING) == FG_UI_LOOKING);        /* another image for good is found out all the same, and never used */
    fu_black = 1u; for (i = 0u; i < 600u && fu_m.state != FG_UI_STOPPED; i++) { fu_go(0.1, FG_UI_STOPPED); assert(!(fu_m.word & FG_UI_USE)); }
    assert(fu_m.state == FG_UI_STOPPED && (fu_m.why == FG_UI_W_WRONG || fu_m.why == FG_UI_W_REFUSED)); fu_black = 0u;
    /* the game uses four in turn, or it is in none of its tables */
    fu_new(); la.layers = 3u; assert(fu_go(90.0, FG_UI_STOPPED) == FG_UI_STOPPED && fu_m.why == FG_UI_W_MOVES);
    fu_new(); la.have = 0u; assert(fu_go(90.0, FG_UI_CLOCK) == FG_UI_SEARCH && !fu_reads && fu_m.walk.reads < 90000u);
    la.have = 1u; assert(fu_go(30.0, FG_UI_LOOKING) == FG_UI_LOOKING);
    /* while others wait for the turn it does not search for ever, nor when there is nothing on the screen to compare */
    fu_new(); la.have = 0u; fu_now.trial = 1u; t = la_us; assert(fu_go(400.0, FG_UI_STOPPED) == FG_UI_STOPPED && fu_m.why == FG_UI_W_ABSENT && la_us - t > 55000000u && la_us - t < 100000000u);
    fu_new(); fu_few = 1u; assert(fu_go(900.0, FG_UI_STOPPED) == FG_UI_STOPPED && fu_m.why == FG_UI_W_FEW && !fu_m.use_ms);
    fu_few = fu_now.trial = 0u;
    printf("  fg_ui: %u menus, %u of them moved the image, %u over a daemon that stood still: no read of memory given back; longest turn %u us\n", 400u, moved, cut, fu_most);
}
#endif
