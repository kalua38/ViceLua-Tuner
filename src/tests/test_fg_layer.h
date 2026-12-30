/* (Included by test_fg_daemon.h.) A pretend game for fg_layer.h. Four threads take turns recording, their command buffer objects cannot be read, the words of
 * a frame are complete some ms after its upscaler, the connecting pieces lie in a ring of 256 that comes round again. The
 * layer is cleared and drawn at chosen moments, reads take time, and the clock of the game is not the daemon's. */
#ifndef TEST_FG_LAYER_H
#define TEST_FG_LAYER_H
#include "fg_layer.h"

#define LA_BUF   0x200800000ull
#define LA_JIT   (LA_BUF + FG_SCRATCH_OFF + FG_JIT_OFF)
#define LA_CP    (LA_BUF + FG_SCRATCH_OFF + FG_COPY_OFF)
#define LA_WORDS 0x1066000000ull                    /* 4 threads x 16 pieces of 64 KiB */
#define LA_GLUE  0x1055c00000ull
#define LA_TABS  0x10a0000000ull
#define LA_OBJ   0x100619a710ull
#define LA_TABN  8192u
#define LA_PER   33367u

static uint32_t la_words[4u * 16u * 0x4000u], la_glue[256u * 32u], la_tabs[LA_TABN * 64u];
static struct fg_copy la_cp;
static struct fg_trace_jit la_jit;
static struct fg_layer la_m;
static uint64_t la_us, la_ahead = 7777777777ull;    /* time of the game in us; the daemon's clock is so far ahead */
static uint32_t la_rec, la_wrote, la_done, la_ngl, la_ntab, la_cur[4], la_reads, la_wild;
/* what this game is like */
static struct la_cfg {
    int32_t  clear;                                 /* the layer is cleared so long after the pass of the frame before begins, 0x7fffffff = never */
    int32_t  drawn;                                 /* and complete again so long before its own pass begins */
    uint32_t pieces, tables, cost, mbs;             /* of a frame, behind the upscaler; of a read: us, and MB/s */
    uint32_t list, filled, fill_list, layers, meta; /* user data in lists; does a draw fill it? 2 = in one frame of 8; from so many lists a piece; how many layers; 1 blind, 2 fails, 3 stands still */
    uint32_t have, odd, spoil, menu, bare, front, gone;   /* the layer is there; words that are no packet; which word of the descriptor is wrong;
                                                     * named so many pieces before the end; it is somewhere else now, 2 = and the old one lies there still */
    uint32_t deaf, code, call, more;                /* the tables: 1 blind, 2 fail, 3 only the one with the layer fails; what a clear leaves everywhere, when
                                                     * it is not what undrawn places get, 0x100 = no single byte, 0x101 = and only where the interface is; the draws with the layer lie in a piece
                                                     * that comes back; in a list so long */
    int32_t  heavy;                                 /* cleared so instead in the busy streets, every other minute; 0 = there too */
} la;
static uint32_t la_hash(uint32_t x) { x = (x ^ (x >> 15)) * 2654435761u; return x ^ (x >> 13); }
static uint64_t la_start(uint32_t n) { return 1000000ull + (uint64_t)n * LA_PER + la_hash(n) % 1500u; }    /* pass of frame n */
static uint32_t la_pass(uint32_t n) { return 1900u + la_hash(n * 7u) % 700u; }
static uint64_t la_layer(uint32_t n) { return 0xfbdcf90000ull + (uint64_t)(n % la.layers + la.gone * 9u) * 0x2000000ull; }

static uint32_t *la_at(uint64_t a) {
    if (a >= LA_WORDS && a < LA_WORDS + sizeof(la_words)) return &la_words[(a - LA_WORDS) / 4u];
    if (a >= LA_GLUE && a < LA_GLUE + sizeof(la_glue)) return &la_glue[(a - LA_GLUE) / 4u];
    if (a >= LA_TABS && a < LA_TABS + sizeof(la_tabs)) return &la_tabs[(a - LA_TABS) / 4u];
    return NULL;
}
static uint64_t la_pen;
static void la_e(uint32_t v) { *la_at(la_pen) = v; la_pen += 4u; }
static void la_chain(uint64_t to, uint32_t words) { la_e(0xc0023f00u); la_e((uint32_t)to); la_e((uint32_t)(to >> 32)); la_e(0x2f300000u | words); }
static uint64_t la_job(uint32_t th) {               /* where this thread goes on; a new piece when little is left */
    if (la_cur[th] % 0x4000u > 0x3400u) la_cur[th] = (la_cur[th] / 0x4000u + 1u) % 16u * 0x4000u;
    return LA_WORDS + ((uint64_t)th * 16u * 0x4000u + la_cur[th]) * 4u;
}
static void la_next(uint32_t from, uint32_t th, int end) {
    uint64_t g = LA_GLUE + (la_ngl++ % 256u) * 128u;
    la_chain(g, 14u);
    la_cur[from] = (uint32_t)((la_pen - LA_WORDS) / 4u) % (16u * 0x4000u);
    la_pen = g;
    la_e(0xc0064900u); for (int i = 0; i < 7; i++) la_e(7u);
    la_e(0xffff1000u); la_e(0x80000000u);
    la_chain(end ? 0u : la_job(th), end ? 0u : 0x4000u);
    la_pen = la_job(th);
}
static uint64_t la_table(uint64_t img) {
    uint64_t t = LA_TABS + (la_ntab++ % LA_TABN) * 256ull;
    uint32_t *w = la_at(t), i;
    if (!w[0]) for (i = 0u; i < 64u; i++) w[i] = la_hash(i + la_ntab * 64u) | 1u;
    if (img || w[63] == 0xeeu) {
        uint32_t d[8] = { (uint32_t)(img >> 8), 0xc3800000u | (uint32_t)(img >> 40), 0x021bc3bfu, 0x91b00facu, 0u, 0x00700000u, 0x006b0000u,
                          (uint32_t)((img + FG_LAYER_META) >> 16) };
        if (la.spoil) d[la.spoil] ^= la.spoil == 7u ? 1u : 0x100000u;
        w[63] = img ? 0xeeu : 1u;
        memcpy(w + 20, d, 32u);
        if (!img) w[21] = 5u;
    }
    return t;
}
static void la_user(uint64_t t, uint32_t reg) {
    if (la.list) {
        uint64_t l = LA_TABS + (la_ntab++ % LA_TABN) * 256ull;
        uint32_t *w = la_at(l);
        w[0] = reg + 1u; w[1] = (uint32_t)(t >> 32); w[2] = reg; w[3] = (uint32_t)t; w[21] = 5u;
        la_e(0xc0036300u); la_e((uint32_t)l); la_e((uint32_t)(l >> 32)); la_e(0x80000000u); la_e(la.more ? la.more : 2u);
    } else {
        la_e(0xc0027600u); la_e(reg); la_e((uint32_t)t); la_e((uint32_t)(t >> 32));
    }
}
static void la_target(uint64_t img, uint32_t in_list) {
    if (in_list) {
        uint64_t l = LA_TABS + (la_ntab++ % LA_TABN) * 256ull;
        uint32_t *w = la_at(l);
        w[0] = 0x318u; w[1] = (uint32_t)(img >> 8); w[21] = 5u;
        la_e(0xc0039f00u); la_e((uint32_t)l); la_e((uint32_t)(l >> 32)); la_e(0x80000000u); la_e(1u);
    } else {
        la_e(0xc0016900u); la_e(0x318u); la_e((uint32_t)(img >> 8));
    }
}
/* The words of frame n behind its upscaler. Until this runs, what lies there is of an old frame. */
static void la_write(uint32_t n) {
    uint32_t i, k, th = n % 4u, each = la.tables / la.pieces + 1u;
    la_pen = (uint64_t)(uintptr_t)la_cp.up1;
    la_e(0xc0001000u | 27u << 16); for (i = 0u; i < 28u; i++) la_e(0xdeadbeefu);       /* our own packets of fg_copy */
    for (i = 0u; i < la.pieces; i++) {
        uint32_t to = (th + 1u) % 4u;
        la_e(0xc0004600u); la_e(0x40fu); la_e(0xc0065800u); for (k = 0u; k < 7u; k++) la_e(0u);
        for (k = 0u; !k || k < la.fill_list; k++)
            la_target((la.filled == 1u || (la.filled && n % 8u == 0u)) && i > la.pieces / 2u && i + 3u < la.pieces ? la_layer(n) : 0xfba0000000ull + i * 0x2000000ull, la.fill_list);
        for (k = 0u; k < each; k++) { la_user(la_table(0u), 0xcu + 2u * (k % 9u)); la_e(0xc0012d00u); la_e(3u); la_e(2u); }
        if (la.odd && i == la.pieces / 2u) la_e(3u);
        if (i + 2u + la.front == la.pieces && la.have) {
            if (la.call) { la_e(0xc0023f00u); la_e(0x1000u); la_e(0x10u); la_e(0x00300040u & ~(1u << 20)); }
            else { la_user(la_table(la_layer(n)), 0x12u); la_e(0xc0012d00u); la_e(3u); la_e(2u); }
        }
        la_next(th, to, i + 1u == la.pieces);
        th = to;
    }
    la_e(0x40000000u);
}
/* What the clock says happened. The upscaler of a frame is recorded 15 ms before its pass, the rest 6 ms later. */
static void la_events(void) {
    if (la.menu) {
        while (la_start(la_rec) - 15000u <= la_us) la_rec++, la_wrote++;
        while (la_start(la_done) + la_pass(la_done) <= la_us) la_done++;
        return;
    }
    for (;;) {
        if (la_wrote < la_rec && la_start(la_wrote) - 9000u <= la_us) { la_write(la_wrote++); continue; }
        if (la_wrote == la_rec && la_start(la_rec) - 15000u <= la_us) {
            uint64_t p = la_job(la_rec % 4u);
            la_cp.self = 0x6ff868000ull + (la_rec % 4u) * 0x4000u;
            la_cp.cb = LA_OBJ + (la_rec % 4u) * 0x70000u;
            la_cp.up0 = (uint32_t *)(uintptr_t)(p - 97u * 4u);
            la_cp.up1 = (uint32_t *)(uintptr_t)p;
            la_cp.end[la_rec % 50u ? FG_COPY_LOOKED : FG_COPY_ODD]++;
            la_jit.j.ix = la_rec + 1u;
            la_jit.j.rel_us[(la_rec + 1u) % FG_JIT_RING] = (uint32_t)(la_start(la_rec) - 15000u);
            la_jit.j.slot_sub_us[la_rec % 4u] = (uint32_t)(la_start(la_rec) - 16000u);
            la_rec++;
            continue;
        }
        break;
    }
    while (la_start(la_done) + la_pass(la_done) <= la_us) {
        la_jit.j.done_us[la_done % FG_JIT_RING] = (uint32_t)(la_start(la_done) + la_pass(la_done));
        la_jit.j.pass_us = la_jit.j.pass_us ? (la_jit.j.pass_us * 7u + la_pass(la_done)) >> 3 : la_pass(la_done);
        la_jit.j.every_ix++;
        la_jit.j.mean_us = LA_PER;
        la_jit.j.done_ix = la_done++;
    }
}
static void la_nap(uint32_t us) { la_us += us + la_hash((uint32_t)la_us) % 60u; la_events(); }
static uint32_t la_now(void) { return (uint32_t)(la_us + la_ahead); }
/* The compression data now: what the last clear or draw left. */
static uint8_t la_meta(uint32_t off) {
    uint32_t n = (uint32_t)((la_us - 1000000ull) / LA_PER), k, frame = 0u, how = 0u, line = off / 64u;
    uint64_t last = 0u;
    if (la.meta == 3u) how = 2u, n = 5u;
    else for (k = n > 2u ? n - 2u : 1u; k < n + 4u; k++) {
        uint64_t c = la_start(k - 1u) + (int64_t)(la.heavy && la_us / 60000000u % 2u ? la.heavy : la.clear), d = la_start(k) - (int64_t)la.drawn;
        if (la.clear != 0x7fffffff && c <= la_us && c >= last) { last = c; how = 0u; frame = k; }
        if (d - 1200u <= la_us && d - 1200u >= last) { last = d - 1200u; how = 1u; frame = k; }
        if (d <= la_us && d >= last) { last = d; how = 2u; frame = k; }
    }
    uint32_t ui = (line >= 100u && line < 180u) || (line >= 1500u && line < 1700u);
    if (la.code && !la.bare && how < 2u && (how == 0u || line % 2u) && (ui || la.code != 0x101u)) return (uint8_t)(la.code >= 0x100u ? off * 0x40u : la.code);
    if (la.bare || !ui || !how || (how == 1u && line % 2u)) return 0u;
    return (uint8_t)(0x20u + la_hash(off + frame * 977u) % 90u);
}
static int la_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    uint32_t i;
    uint64_t was = la_us;
    assert(pid == 77u && n);
    la_reads++;
    la_nap(la.cost ? la.cost + (la.mbs ? n / la.mbs : 0u) : 1u);
    if (a >= LA_CP && a + n <= LA_CP + sizeof(la_cp)) { memcpy(o, (const uint8_t *)&la_cp + (a - LA_CP), n); return 0; }
    if (a >= LA_JIT && a + n <= LA_JIT + sizeof(la_jit)) { memcpy(o, (const uint8_t *)&la_jit + (a - LA_JIT), n); return 0; }
    if (la.deaf && a >= LA_TABS && a < LA_TABS + sizeof(la_tabs) && (la.deaf != 3u || la_at(a & ~255ull)[63] == 0xeeu)) return la.deaf == 1u ? 0 : -1;
    if (la_at(a) && la_at(a + n - 1u)) { memcpy(o, la_at(a), n); return 0; }
    if (la.gone == 2u && a >= 0xfbdcf90000ull + FG_LAYER_META && a + n <= 0xfbdcf90000ull + FG_LAYER_META + FG_LAYER_META_LEN) {
        for (i = 0u; i < n; i++) o[i] = (a + i) % 0x8000u < 0x4000u ? 0x33u : 0u;    /* left behind as it was, full */
        return 0;
    }
    for (i = 0u; i < la.layers; i++)
        if (a >= la_layer(i) + FG_LAYER_META && a + n <= la_layer(i) + FG_LAYER_META + FG_LAYER_META_LEN) {
            uint64_t now = la_us;
            if (la.meta == 2u) return -1;
            if (la.meta == 1u) return 0;            /* "fine", and nothing copied */
            la_us = was + (now - was) / 2u;         /* what was there half way through */
            for (i = 0u; i < n; i++) o[i] = la_meta((uint32_t)(a & 0xffffffu) + i - (uint32_t)((la_layer(0) + FG_LAYER_META) & 0xffffffu));
            la_us = now;
            return 0;
        }
    la_wild += a >= LA_OBJ && a < LA_OBJ + 0x200000ull;
    return -1;
}
static const struct fg_layer_io la_io = { la_rd, la_nap, la_now };
static uint32_t la_most;
/* The daemon: a turn every 12 ms and, about every 50, something else. */
static uint32_t la_go(double seconds, uint32_t until) {
    uint64_t end = la_us + (uint64_t)(seconds * 1e6);
    while (la_us < end && la_m.state < until) {
        uint32_t r = la_reads, took = fg_layer_turn(&la_m, &la_io, 77u, LA_BUF, 1u);
        assert(la_reads - r <= 40u);
        la_most = took > la_most ? took : la_most;
        la_nap(took < 10000u ? 12000u - took : 2000u);
        if (la_hash((uint32_t)la_us) % 4u == 0u) la_nap(la_hash((uint32_t)la_us + 1u) % 3000u);
    }
    return la_m.state;
}
static void la_new(void) {                          /* another game, as it should be */
    la = (struct la_cfg){ .clear = 24000, .drawn = 1500, .pieces = 24u, .tables = 40u, .cost = 110u, .mbs = 200u, .filled = 1u, .layers = 1u, .have = 1u };
    memset(&la_m, 0, sizeof(la_m));
    memset(la_tabs, 0, sizeof(la_tabs));
    la_nap(300000u);
}
static uint32_t la_when(uint32_t *first, struct fg_layer_bin *own) { return fg_layer_verdict(&la_m, first, own); }
static int la_loud;
static void la_say(const char *t) {
    char b[512], js[1024];
    int n = fg_layer_text(&la_m, b, sizeof(b));
    assert(n > 0 && n < 512); if (la_loud) printf("-- %s: %u reads, longest turn %u us\n%s\n", t, la_reads, la_most, b);
    n = fg_layer_when_text(&la_m, b, sizeof(b)); assert(n > 0 && n < 512); if (la_loud) printf("%s\n", b);
    n = fg_layer_bins_text(&la_m, b, sizeof(b)); assert(n > 0 && n < 512); if (la_loud) printf("%s\n", b);
    n = fg_layer_json(&la_m, js, sizeof(js)); assert(n > 0 && n < 1000 && !strchr(js, '\n')); if (la_loud > 1) printf("%s\n", js);
    la_most = la_reads = 0u;
}
static uint32_t la_timed(int32_t clear, int32_t drawn, uint32_t *first) {      /* from the first look to the end */
    struct fg_layer_bin own;
    la.clear = clear;
    la.drawn = drawn;
    assert(la_go(400.0, FG_LAYER_DONE) == FG_LAYER_DONE);
    return la_when(first, &own);
}

/* A pointer read from the game may lead anywhere. A copy from this one page takes the console down (xom_vma_guard.h): never asked for. */
static uint32_t la_asked;
static int la_any(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) { (void)pid; (void)a; memset(o, 1, n); la_asked++; return 0; }
static void test_fg_layer_page(void) {
    static const struct { uint64_t at; uint32_t len; int ok; } k[] = { { 0x800000000ull, 4u, 0 }, { 0x800000ffcull, 4u, 0 }, { 0x7ff000000ull, 64u, 0 }, { 0x7fffffffcull, 8u, 0 },
        { 0x801000000ull, 4u, 1 }, { 0x7fefffffcull, 4u, 1 }, { 0x7fefffffcull, 8u, 0 }, { 0x1000u, 4u, 0 }, { 0x105ef60002ull, 4u, 0 }, { 0x105ef60000ull, 4u, 1 } };
    struct fg_layer_io io = la_io;
    uint32_t i, w[16];
    memset(&la_m, 0, sizeof(la_m));
    io.rd = la_any;
    la_m.io = &io;
    la_m.t0 = io.now_us();
    for (i = 0u; i < sizeof(k) / sizeof(k[0]); i++) {
        la_asked = 0u;
        assert((fg_layer_get(&la_m, k[i].at, w, k[i].len) == 0) == k[i].ok && la_asked == (uint32_t)k[i].ok);
    }
}

static void test_fg_layer(void) {
    struct fg_layer_bin own;
    uint32_t i, first, v;
    la_loud = getenv("LAYER_LOUD") ? atoi(getenv("LAYER_LOUD")) : 0;
    test_fg_layer_page();
    /* found, only believed after two looks, whatever thread recorded; the objects of the threads are never looked at */
    la_new();
    assert(la_go(60.0, FG_LAYER_TIMING) == FG_LAYER_TIMING && la_m.base == la_layer(0) && la_m.same == 2u && fg_layer_filled(&la_m) && !la_wild);
    /* cleared late: not seen while our pass runs, and seen when it happens. Then nothing is read any more */
    i = (uint32_t)(la_us / 1000u);
    assert((v = la_timed(24000, 1500, &first)) == FG_LAYER_T_NOT_SEEN && first >= 12u && first <= 24u && la_us / 1000u - i > 130000u && la_m.moved == 0u);
    assert(la_m.off - (uint32_t)la_ahead < 600u);    /* the two clocks */
    la_say("cleared 24 ms after our pass began");
    assert(la_go(5.0, 99u) == FG_LAYER_DONE && la_reads == 0u);
    /* a big frame, 100 pieces and 400 tables: goes on where the last look ended */
    la_new(); la.pieces = 100u; la.tables = 400u;
    assert(la_go(90.0, FG_LAYER_TIMING) == FG_LAYER_TIMING && la_m.base == la_layer(0));
    la_say("a big frame");
    /* the same, and the draw is far from the end; with slow reads; and with a chain that takes longer than a frame to read */
    la_new(); la.pieces = 100u; la.tables = 600u; la.front = 85u; la.filled = 0u; assert(la_go(90.0, FG_LAYER_TIMING) == FG_LAYER_TIMING); la_say("far from the end");
    la_new(); la.pieces = 100u; la.tables = 400u; la.front = 40u; la.cost = 300u; assert(la_go(120.0, FG_LAYER_TIMING) == FG_LAYER_TIMING); la_say("0.3 ms a read");
    /* user data and targets from lists in memory */
    la_new(); la.list = la.fill_list = 1u;
    assert(la_go(90.0, FG_LAYER_TIMING) == FG_LAYER_TIMING && fg_layer_filled(&la_m));
    /* so many lists that only the last ones are kept */
    la_new(); la.pieces = 160u; la.fill_list = 4u; la.cost = 60u;
    assert(la_go(90.0, FG_LAYER_TIMING) == FG_LAYER_TIMING && fg_layer_filled(&la_m) && la_m.nl > 2u * FG_LAYER_LISTS); la_say("many lists");

    /* THE DANGEROUS CASES. Empty before our pass begins; cleared while it runs; right behind it; half drawn; never complete */
    la_new(); assert(la_timed(-2000, 12000, &first) == FG_LAYER_T_EARLY && first == 0u); la_say("cleared 2 ms before the pass");
    la_new(); assert(la_timed(1200, 12000, &first) == FG_LAYER_T_EARLY && first <= 1u); la_say("cleared at 1.2 ms");
    la_new(); assert(la_timed(1200, 1500, &first) == FG_LAYER_T_EARLY); la_say("cleared at 1.2 ms, complete for 2.7 ms only");
    la_new(); v = la_timed(3000, 6000, &first); assert(v == FG_LAYER_T_EARLY || v == FG_LAYER_T_SOMETIMES);
    la_new(); v = la_timed(24000, -500, &first); assert(v == FG_LAYER_T_EARLY || v == FG_LAYER_T_SOMETIMES); la_say("seen complete only after the pass began");
    la_new(); assert(la_timed(0x7fffffff, -900, &first) == FG_LAYER_T_EARLY); la_say("drawn over, never cleared, while the pass runs");
    la_new(); v = la_timed(8500, 1500, &first); la_say("cleared at 8.5 ms"); assert(v == FG_LAYER_T_CLOSE && first >= 6u && first <= 8u);
    la_new(); la.heavy = 1200; v = la_timed(24000, 1500, &first); la_say("early only in busy streets"); assert(v == FG_LAYER_T_EARLY || v == FG_LAYER_T_SOMETIMES);
    la_new(); la.mbs = 1u; la.cost = 60u; v = la_timed(1200, 12000, &first); assert(v != FG_LAYER_T_NOT_SEEN); la_say("cleared at 1.2 ms, 1 MB/s");

    /* a clear leaves another byte than the one undrawn places end up with: that is empty all the same */
    for (i = 0u; i < 24u; i++) {
        la_new(); la.code = i % 2u ? 0x20u : 0xffu; la_nap(la_hash(i * 77u) % 40000u);
        v = la_timed(i % 3u == 0u ? -300 : i % 3u == 1u ? -2000 : 1200, 12000, &first); assert(v == FG_LAYER_T_EARLY);
    }
    la_new(); la.code = 0x20u; assert(la_timed(24000, 1500, &first) == FG_LAYER_T_NOT_SEEN);
    /* and if it is no single byte either, empty looks like full: then there is no answer */
    for (i = 0u; i < 12u; i++) {
        la_new(); la.code = i < 9u ? 0x100u : 0x101u; la_nap(la_hash(i * 77u) % 40000u);
        v = la_timed(i % 3u == 0u ? -300 : i % 3u == 1u ? -2000 : 24000, i % 3u == 2u ? 1500 : 12000, &first); assert(v == FG_LAYER_T_SHAPE);
    }
    la_say("a clear that leaves no single byte");

    /* no answers: blind, not readable, too slow, stands still, nothing on the screen, not filled in this frame, several */
    la_new(); la.meta = 1u; assert(la_timed(1200, 12000, &first) == FG_LAYER_T_BLIND); la_say("reads that copy nothing");
    la_new(); la.meta = 2u; assert(la_timed(1200, 12000, &first) == FG_LAYER_T_BLIND);
    la_new(); la.cost = 400u; assert(la_timed(1200, 12000, &first) == FG_LAYER_T_SLOW); la_say("0.4 ms a read");
    la_new(); la.meta = 3u; assert(la_timed(1200, 12000, &first) == FG_LAYER_T_FROZEN); la_say("stands still");
    la_new(); la.bare = 1u; assert(la_timed(1200, 12000, &first) == FG_LAYER_T_BARE); la_say("no interface on the screen");
    la_new(); la.filled = 0u; assert(la_timed(24000, 1500, &first) == FG_LAYER_T_WHOSE); la_say("nothing seen to fill it");
    la_new(); la.pieces = 100u; la.tables = 400u; la.front = 85u; assert(la_timed(24000, 1500, &first) == FG_LAYER_T_WHOSE && !la_m.filled && la_m.unfilled);   /* only behind its use */
    la.list = la.fill_list = 1u; memset(&la_m, 0, sizeof(la_m)); assert(la_timed(24000, 1500, &first) == FG_LAYER_T_WHOSE && !la_m.filled && la_m.unfilled);
    /* nor does one look help another: where it was filled in one, where it was used in the other; and filled in a few frames only */
    for (i = 0u; i < 2u; i++) {
        la_new(); la.pieces = la.tables = 60u; la.front = 40u; la.fill_list = i; assert(la_go(60.0, FG_LAYER_TIMING) == FG_LAYER_TIMING);
        la.front = 4u; la.filled = 0u; assert(la_timed(24000, 1500, &first) == FG_LAYER_T_WHOSE && !la_m.filled);
        la_new(); la.fill_list = i; la.filled = 2u; assert(la_timed(24000, 1500, &first) == FG_LAYER_T_WHOSE && la_m.filled);
    }
    la_new(); la.layers = 3u; assert(la_timed(24000, 1500, &first) == FG_LAYER_T_MOVES); la_say("three layers in turn");

    /* not there: said once, after everything was tried three times, and then silent */
    la_new(); la.have = 0u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NOT_FOUND && la_m.rounds == FG_LAYER_ROUNDS && !la_m.base); la_say("no layer");
    la_reads = 0u; la_go(5.0, 99u); assert(!la_reads);
    for (i = 1u; i < 8u; i++) { la_new(); la.spoil = i; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NOT_FOUND); }
    la_new(); la.odd = 1u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NO_WAY && la_m.last_why == FG_LAYER_W_ODD && !la_m.rounds); la_say("not a packet half way");
    /* the tables cannot be read: that is not the same as not there */
    for (i = 0u; i < 4u; i++) { la_new(); la.deaf = 1u + i % 2u; la.list = i / 2u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NO_WAY && !la_m.rounds && la_m.last_dead); } la_say("tables that cannot be read");
    /* nor if it is only the one that matters, at the end of a frame that takes several looks */
    for (i = 0u; i < 2u; i++) { la_new(); la.deaf = 3u; la.pieces = i ? 100u : 24u; la.tables = i ? 600u : 40u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NO_WAY && !la_m.rounds && la_m.gaps && la_m.last_dead); }
    la_say("the one table that matters cannot be read");
    /* nor if something was passed over: words that are called and come back, lists that are too long, more tables than are kept */
    la_new(); la.call = 1u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NO_WAY && !la_m.rounds && la_m.last_skip == 1u); la_say("called, not chained");
    la_new(); la.have = 0u; la.list = 1u; la.more = 65u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NO_WAY && !la_m.rounds && la_m.last_skip);
    la_new(); la.tables = 4400u; la.have = 0u; la.cost = 30u; assert(la_go(200.0, FG_LAYER_DONE) == FG_LAYER_NO_WAY && !la_m.rounds && la_m.last_skip); la_say("more tables than are kept");
    /* a film without an interface for two minutes, then the game */
    la_new(); la.bare = 1u; assert(la_go(120.0, FG_LAYER_DONE) == FG_LAYER_TIMING && la_m.sv_bare >= 2u); la.bare = 0u;
    assert(la_timed(24000, 1500, &first) == FG_LAYER_T_NOT_SEEN);
    /* a menu from the start: nothing is looked at and nothing is held against it; then the game goes on */
    la_new(); la.menu = 1u; la_reads = 0u;
    assert(la_go(60.0, FG_LAYER_TIMING) == FG_LAYER_SEARCH && !la_m.looks && la_reads < 700u);
    la.menu = 0u; assert(la_go(60.0, FG_LAYER_TIMING) == FG_LAYER_TIMING);
    /* a menu in the middle of the measurement, an hour of rest mode, and switched off and on again */
    la_go(8.0, 99u); la.menu = 1u; la_go(30.0, 99u); la.menu = 0u; la_go(5.0, 99u); la_ahead += 3600000000ull; la_go(5.0, 99u); fg_layer_pause(&la_m);
    assert(la_timed(24000, 1500, &first) == FG_LAYER_T_NOT_SEEN && first >= 12u); la_say("after a menu and rest mode");
    la_new(); assert(la_go(60.0, FG_LAYER_TIMING) == FG_LAYER_TIMING); la_ahead += 1800000000ull; la.menu = 1u; la_go(3.0, 99u); la.menu = 0u;
    v = la_timed(1200, 12000, &first); assert(v == FG_LAYER_T_EARLY);
    /* the layer goes somewhere else, once: found again, timed again */
    la_new(); la_go(20.0, FG_LAYER_DONE); assert(la_m.state == FG_LAYER_TIMING && la_m.base == la_layer(0)); la.gone = 1u;
    assert(la_timed(24000, 1500, &first) == FG_LAYER_T_NOT_SEEN && la_m.moved == 1u && la_m.base == la_layer(0));
    /* the draws stop naming it for good: it is dropped, and that is not an answer about the clear */
    la_new(); la_go(20.0, FG_LAYER_DONE); la.have = 0u; la_go(300.0, FG_LAYER_DONE); assert(la_when(&first, &own) != FG_LAYER_T_NOT_SEEN && !la_m.base && la_m.state == FG_LAYER_NOT_FOUND);
    /* it goes somewhere else in the middle and the old one stays as it was, full: that must not count as standing still */
    la_new(); la_go(100.0, FG_LAYER_DONE); assert(la_m.part >= 1u); la.gone = 2u; assert(la_timed(1200, 12000, &first) == FG_LAYER_T_EARLY && la_m.moved == 1u);
    /* words that change at random anywhere: never another layer, always within bounds */
    la_new(); la.pieces = 60u; la.tables = 200u; tr_seed = 99u;
    for (i = 0u; i < 150u; i++) {
        uint32_t *w = i % 3u == 0u ? &la_glue[tr_rnd(256u * 32u)] : i % 3u == 1u ? &la_tabs[tr_rnd(LA_TABN * 64u)] : &la_words[tr_rnd(4u) * 16u * 0x4000u + tr_rnd(16u * 0x4000u)];
        *w = tr_rnd(1u << 24) * 2654435761u;
        for (v = 0u; v < 60u; v++) { uint64_t t = LA_WORDS + tr_rnd(sizeof(la_words) / 4u) * 4u; if (*la_at(t)) *la_at(t) ^= 1u << tr_rnd(32u); }
        la_go(1.0, 99u);
        if (la_m.state >= FG_LAYER_DONE) memset(&la_m, 0, sizeof(la_m));
        assert(!la_m.base || la_m.base == la_layer(0));
    }
    assert(!la_wild);
    /* a verdict before anything was seen says so */
    memset(&la_m, 0, sizeof(la_m)); assert(la_when(&first, &own) == FG_LAYER_T_NONE && first == ~0u); la_say("nothing yet");
    /* the longest lines there can be */
    for (i = 0u; i < 12u; i++) {
        memset(&la_m, 0, sizeof(la_m));
        la_m.base = 0xffffffff0000ull; la_m.hit_piece = la_m.hit_np = la_m.drawn = la_m.last_np = 512u; la_m.filled = la_m.unfilled = 120u; la_m.last_words = 524288u;
        la_m.last_nc = la_m.last_dead = la_m.last_skip = 99999u; la_m.gaps = la_m.broken = la_m.cut = 40u; la_m.last_rd = 99999u; la_m.last_us = 999999u; la_m.slice_us = 99999u; la_m.same = la_m.looks = 240u; la_m.state = i % 6u;
        la_m.last_why = i % FG_LAYER_WHYS; la_m.ok = 24000u; la_m.slow = la_m.blind = 12000u; la_m.bare = la_m.loose = 12000u; la_m.look_us = 99999u;
        for (v = 0u; v < FG_LAYER_BINS; v++) la_m.after[v] = (struct fg_layer_bin){ 9999u, 9999u, 9999u };
        for (v = 0u; v < 4u; v++) la_m.before[v] = (struct fg_layer_bin){ 9999u, 9999u, 9999u };
        la_say("the longest lines");
    }
    /* the memory around 0x800000000, which a read may never touch (core/xom_vma_guard.h): not asked for at all, wherever a word
     * of the game may point, also when the read only reaches into it */
    {
        static const uint64_t no[] = { 0x800000000ull, 0x7ff000000ull, 0x7ffffffc0ull, 0x7fefffffcull, 0x800000040ull, 0x800fffffcull };
        uint32_t w[16];
        la_new();
        la_m.io = &la_io;
        la_m.pid = 77u;
        la_m.t0 = la_now();
        for (i = 0u, v = la_reads; i < sizeof(no) / sizeof(no[0]); i++)
            assert(fg_layer_get(&la_m, no[i], w, sizeof(w)) == -1 && !la_m.later && la_reads == v);
        assert(fg_layer_get(&la_m, 0x801000000ull, w, sizeof(w)) == -1 && la_reads == v + 1u);      /* right behind it: asked, and not there */
        assert(fg_layer_get(&la_m, 0x7fefffff0ull, w, 16u) == -1 && la_reads == v + 2u);
    }
}
#endif
