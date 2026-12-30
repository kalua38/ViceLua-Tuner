/* test_fg_queue.h -- fg_queue=: where the long passes wait, the driver's table, and the try with another queue
 * (vt/fg_queue.h), first alone and then through vt_bridge.c against a small game with a pretend GPU. */
#include "fg_qlook.h"
extern uint64_t vt_bridge_test_agc[3];

/* ---- the pretend GPU: the passes of a game that is ahead of it, in a queue ---- */
enum { FQ_LINE = 0, FQ_PIPE, FQ_CORES, FQ_THREAD, FQ_DEAF, FQ_REFUSES, FQ_SLOWER, FQ_BUSY, FQ_LOST, FQ_KINDS };  /* what is behind it */
static uint8_t  __attribute__((aligned(0x4000))) fq_lib[0x9000];                     /* the data of the driver's library, */
#define FQ_AT   0x3fc8u                             /*   and where its table is in it: across two pages */
static uint32_t fq_kind, fq_long, fq_rnd = 7u, fq_ran[256], fq_probes, fq_dead;
static uint64_t fq_off = 123456789ull;              /* the clock of the GPU against that of the processor, us */
static uint32_t fq_rate = 100u;                     /* its ticks in a us */
static uint32_t fq_r(uint32_t n) { fq_rnd = fq_rnd * 1103515245u + 12345u; return (fq_rnd >> 8) % n; }
static uint8_t *fq_entry(uint32_t q) { return fq_lib + FQ_AT + (q - 0x20u) * 0x90u; }
static void fq_sent(uint32_t q, uint32_t n) {
    uint64_t v = fg_q_u64(fq_entry(q) + 0x30) + n, w = (8u * v) & 0x3fffu;
    memcpy(fq_entry(q) + 0x30, &v, 8);
    memcpy(fq_entry(q) + 0x88, &w, 8);
}
static void fq_table(void) {
    uint32_t k;
    for (k = 0u; k < sizeof(fq_lib); k++) fq_lib[k] = (uint8_t)(k * 7u);
    for (k = 0u; k < 56u; k++) {
        uint8_t *e = fq_entry(0x20u + k);
        uint64_t id = 0x20u + k, self = (uint64_t)(uintptr_t)e, one = 1u, eight = 8u;
        uint32_t c = 0x38u, i = (uint32_t)id;
        memcpy(e, &id, 8); memcpy(e + 8, &c, 4); memcpy(e + 12, &i, 4); memcpy(e + 0x30, &one, 8); memcpy(e + 0x48, &self, 8); memcpy(e + 0x88, &eight, 8);
    }
}
static uint64_t fq_far;                                 /* the end of what was asked for */
static int fq_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    (void)pid;
    fq_far = a + n > fq_far ? a + n : fq_far;
    if (!fd_in(a, n, fq_lib, sizeof(fq_lib)))
        return -1;
    memcpy(o, (const void *)(uintptr_t)a, n);
    return 0;
}
/* One pass sent at now (us) to queue q. busy: the game is ahead there. Returns what the thread saw it take. */
static uint32_t fq_pass(struct fg_pass_time *p, uint32_t seq, uint32_t q, uint32_t now, uint32_t busy) {
    uint32_t before = 5u, held = 20u + fq_r(30u), run = 2300u + fq_r(150u), late = 20u + fq_r(100u);
    int line = q == 0x48u || fq_kind == FQ_PIPE;
    static uint32_t was;
    if (now < was && now - was < 0x80000000u)           /* the processor's 32 bits went round, those of the GPU do not */
        fq_off += 1ull << 32;
    was = now;
    if (busy && fq_r(100u) < 25u) {
        uint32_t more = fq_r(2u) ? 8000u + fq_r(800u) : 22500u + fq_r(2000u);
        fq_long++;
        if (fq_kind == FQ_CORES)       run += more;
        else if (fq_kind == FQ_THREAD) late += more;
        else if (line)                 held += more;
        else                           fq_long--;
    }
    if (fq_kind == FQ_SLOWER && q != 0x48u) run += 4000u;
    p->gpu[0] = (fq_off + now + held) * fq_rate;
    p->gpu[1] = p->gpu[0] + (uint64_t)run * fq_rate;
    p->cpu = (struct fg_lane_cpu){ now - before, now, now + held + run + late, held > 6000u ? 60u : 3u, seq, q };
    return held + run + late;
}

static void test_fg_waits(void) {
    static struct fg_waits w;
    struct fg_pass_time p;
    struct fg_wait_part o;
    uint32_t k, i, now;
    char line[400];
    static const uint32_t want[4] = { FG_WAIT_HELD, FG_WAIT_HELD, FG_WAIT_SLOW, FG_WAIT_UNSEEN };
    for (k = 0u; k < 4u; k++) {                         /* also across the end of both 32-bit clocks */
        memset(&w, 0, sizeof(w));
        fq_kind = k; fq_long = 0u; now = 0xffffffffu - 60000000u;
        for (i = 1u; i <= 3000u; i++, now += 33000u + fq_r(3000u)) {
            uint32_t was = w.n[want[k]], n = fq_long, took = fq_pass(&p, i, 0x48u, now, 1u);
            if (i < 16u) { assert(!fg_wait_add(&w, &p, i, &o)); fq_long = 0u; continue; }
            assert(fg_wait_add(&w, &p, i, &o));
            assert(w.n[want[k]] - was == fq_long - n && (o.kind != FG_WAIT_FINE) == (fq_long != n));
            assert(o.held + o.run + o.unseen + 60u >= took && o.held + o.run + o.unseen <= took + 60u);
        }
        assert(fg_waits_long(&w) == fq_long && fq_long > 600u && w.n[want[k]] == fq_long && w.clock_ok == 1u && !w.odd);
        assert(fg_waits_text(&w, line, sizeof(line)) < 390 && strstr(line, "is as expected"));
    }
    /* an image that is still on screen, a pass that was given up, one without times, one of the pass before */
    fq_kind = FQ_LINE;
    fq_pass(&p, i, 0x48u, now, 0u);
    p.cpu.begin -= 9000u; k = w.n[FG_WAIT_BEFORE];
    assert(fg_wait_add(&w, &p, i, &o) && o.kind == FG_WAIT_BEFORE && w.n[FG_WAIT_BEFORE] == k + 1u);
    p.cpu.seen = 0u;
    assert(fg_wait_add(&w, &p, i, &o) && o.kind == FG_WAIT_GIVEN_UP && o.unseen == 0u);
    assert(!fg_wait_add(&w, &p, i + 1u, &o) && w.odd == 1u);
    memset(&p, 0, sizeof(p));
    assert(!fg_wait_add(&w, &p, 0u, &o) && w.odd == 2u);
    /* a clock that is not the one that was published is noticed, and then nothing is tried */
    memset(&w, 0, sizeof(w));
    fq_rate = 27u;
    for (i = 1u; i < 600u; i++, now += 33400u) { fq_pass(&p, i, 0x48u, now, 0u); fg_wait_add(&w, &p, i, &o); }
    assert(w.clock_ok == 2u);
    fq_rate = 100u;
}

static void test_fg_q_table(void) {
    static struct fg_q_look a, b;
    uint64_t lo = (uint64_t)(uintptr_t)fq_lib, hi = lo + sizeof(fq_lib);
    char line[512];
    uint32_t k;
    fq_table();
    /* the search goes by pages of 16 KiB from a rounded address, so the first and the last read may fail */
    assert(fg_q_find(fq_rd, 1u, lo, hi) == lo + FQ_AT || ((lo & 0x3fffu) && fg_q_find(fq_rd, 1u, lo, hi) == 0ull));
    assert(fq_far <= hi);                               /* and nothing past the data: what follows may be code */
    assert(fg_q_read(fq_rd, 1u, lo + FQ_AT, &a) && fg_q_idle(&a, 0x27u) && fg_q_idle(&a, 0x48u));
    for (k = 0u; k < 7u; k++) fq_sent(0x20u + 8u * k, 900u - 100u * k);         /* the game: one in each pipe, least in the last */
    fq_sent(0x48u, 300u);
    assert(fg_q_read(fq_rd, 1u, lo + FQ_AT, &b) && !fg_q_idle(&b, 0x48u) && fg_q_idle(&b, 0x47u));
    fq_sent(0x47u, 1u);
    assert(fg_q_read(fq_rd, 1u, lo + FQ_AT, &b) && !fg_q_idle(&b, 0x47u));
    assert(fg_q_text(&a, &b, 300u, 0x48u, 10012u, line, sizeof(line)) > 0 && strstr(line, "20:900 28:800") && strstr(line, "48:700") && strstr(line, "our passes: 300, in 48"));
    for (k = 0x21u; k <= 0x57u; k++) assert(FG_LANE_FREE(k) == (k < 0x48u && k % 8u != 0u));
    assert(!FG_LANE_FREE(0u) && !FG_LANE_FREE(0x1fu) && !FG_LANE_FREE(0x20u) && !FG_LANE_FREE(0xffffffffu));
    fq_entry(0x29u)[8] = 0u;                            /* one entry is not as it was published: nothing at all */
    fq_far = 0u;
    assert(!fg_q_find(fq_rd, 1u, lo, hi) && !fg_q_read(fq_rd, 1u, lo + FQ_AT, &b));
    assert(fq_far == hi);
}
/* What a read does that runs from good memory into what cannot be read is not known on the console: it may refuse, copy the good part
 * and say it is fine, or say so and copy nothing. The table is found with each of them, wherever it is. */
static uint64_t fq_good[2];
static uint32_t fq_way;
static int fq_edge_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    uint32_t in = a >= fq_good[0] && a < fq_good[1] ? (fq_good[1] - a < n ? (uint32_t)(fq_good[1] - a) : n) : 0u;
    (void)pid;
    if (in == n || (fq_way == 1u && in)) { memcpy(o, (const void *)(uintptr_t)a, in); return 0; }
    return fq_way ? 0 : -1;
}
static void fq_build(uint8_t *b, uint64_t va, uint32_t at, uint32_t e, uint32_t count, uint32_t first, uint32_t id, uint32_t self) {
    uint32_t k;
    for (k = 0u; k < count; k++) {
        uint64_t own = va + at + k * e;
        uint32_t i = first + k;
        if (id != FG_QL_NONE) memcpy(b + at + k * e + id, &i, 4);
        if (self != FG_QL_NONE) memcpy(b + at + k * e + self, &own, 8);
    }
}
static int fq_map(uint32_t pid, struct vt_map *m, int cap) {
    uint64_t lo = (uint64_t)(uintptr_t)fq_lib;
    (void)pid; (void)cap;
    m[0] = (struct vt_map){ lo - 0xc000u, lo, 4u, 0u };
    m[1] = (struct vt_map){ lo, lo + 0x4000u, 1u, 0u };
    m[2] = (struct vt_map){ lo + 0x4000u, lo + sizeof(fq_lib), 3u, 0u };
    m[3] = (struct vt_map){ lo + 0x10000000u, lo + 0x10004000u, 4u, 0u };
    return 4;
}
static void test_fg_qlook(void) {
    static uint8_t b[FG_QL_MOST], was[FG_QL_KEEP];
    static struct fg_q_look l;
    struct fg_ql_guess g[FG_QL_GUESS];
    struct fg_ql_lib lib;
    struct fg_ql_load o;
    struct vt_map m[20];
    const uint64_t va = 0x83ef78000ull;
    uint64_t lo = (uint64_t)(uintptr_t)fq_lib;
    char line[480];
    uint32_t k, i, at;
    fq_table();
    fq_good[0] = lo; fq_good[1] = (lo + FQ_AT + 56u * 0x90u + 0x3fffu) & ~0x3fffull;
    if (fq_good[1] > lo + sizeof(fq_lib)) fq_good[1] = lo + sizeof(fq_lib);
    for (fq_way = 0u; fq_way < 3u; fq_way++)
        assert(fg_q_find(fq_edge_rd, 1u, lo, fq_good[1]) == lo + FQ_AT && fg_q_read(fq_edge_rd, 1u, lo + FQ_AT, &l));
    /* the published table; others: longer entries, no number, no address of its own, numbers from 0, more of them */
    for (at = 0x40u; at < 0x9000u; at += 0x3f8u) {
        static const struct { uint32_t e, n, first, id, self; } t[7] = { { 0x90u, 56u, 0x20u, 0u, 0x48u }, { 0x98u, 56u, 0x20u, 0xcu, 0x50u }, { 0xc0u, 64u, 0u, 8u, 0u },
            { 0x90u, 56u, 0x20u, 4u, FG_QL_NONE }, { 0x100u, 40u, 0x20u, FG_QL_NONE, 0x60u }, { 0x88u, 57u, 0u, 0u, FG_QL_NONE }, { 0x400u, 16u, 1u, 0u, 0x18u } };
        for (i = 0u; i < 7u; i++) {
            memset(b, 0, 0x20000u);
            for (k = 0x18000u; k < 0x20000u; k++) b[k] = (uint8_t)(k * 7u);
            fq_build(b, va, at, t[i].e, t[i].n, t[i].first, t[i].id, t[i].self);
            assert(fg_ql_find(b, 0x20000u, va, g) == 1u);
            k = t[i].self == FG_QL_NONE && !t[i].first;         /* a number 0 cannot be told from nothing, unless the entry says where it is */
            assert(g[0].entry == t[i].e && g[0].self == t[i].self && g[0].n == t[i].n - k);
            assert(t[i].id == FG_QL_NONE ? g[0].id == FG_QL_NONE : g[0].first == t[i].first + k && g[0].at + g[0].id == va + at + k * t[i].e + t[i].id);
            assert(t[i].self == FG_QL_NONE || g[0].at == va + at);
            assert(fg_ql_guess_text(&g[0], va - 0x95f0u, line, sizeof(line)) < 300);
        }
    }
    /* one that began before what was read: its first whole entry, and never an address outside */
    memset(b, 0, 0x20000u);
    for (k = 0u; k < 40u; k++) { uint64_t own = va - 0x20u + k * 0x90u; memcpy(b + k * 0x90u + 0x28u, &own, 8); }
    assert(fg_ql_find(b, 0x20000u, va, g) == 1u && g[0].at == va + 0x70u && g[0].n == 39u && g[0].self == 0x48u);
    /* nothing there: noise, small numbers, lists that hold their own address */
    for (k = 0u; k < 0x20000u; k += 4u) { uint32_t v = fq_r(3u) ? 0u : fq_r(0x60u); memcpy(b + k, &v, 4); }
    for (k = 0u; k < 0x8000u; k += 0x10u + 8u * fq_r(9u)) { uint64_t v = va + k; memcpy(b + k, &v, 8); }
    assert(!fg_ql_find(b, 0x20000u, va, g));
    memset(b, 0, 0x20000u);
    for (k = 0u; k < 56u; k++) { uint64_t v = 0x880210000ull + k * 0x100u; memcpy(b + 0x4100u + k * 8u, &v, 8); }
    for (k = 0u; k < 80u; k++) { uint64_t v = 0x8096e4000ull + 0x10u * (k * 37u % 4000u); memcpy(b + 0x200u + k * 8u, &v, 8); }      /* its imports are a longer row */
    m[0] = (struct vt_map){ 0x8096e4000ull, 0x80972c000ull, 4u, 0u };
    m[1] = (struct vt_map){ 0x880208000ull, 0x881208000ull, 3u, 0u };
    { uint64_t apart; uint32_t to = 0u; assert(fg_ql_row(b, 0x20000u, m, 2, va - 0xc000u, va + 0x20000u, &to, &apart) == 56u && to == 0x4100u && apart == 0x100u); }
    { uint64_t apart; uint32_t to = 0u; assert(!fg_ql_row(b, 0x20000u, m, 1, va - 0xc000u, va + 0x20000u, &to, &apart)); }
    /* three longer lists of numbers in front of the real one: it is the first one all the same */
    memset(b, 0, 0x20000u);
    for (i = 0u; i < 3u; i++)
        fq_build(b, va, 0x100u + i * 0x1000u, 0x28u, 70u, 1u, 0u, FG_QL_NONE);
    fq_build(b, va, 0x8000u, 0x98u, 56u, 0x20u, 0u, 0x50u);
    assert(fg_ql_find(b, 0x20000u, va, g) == 3u && g[0].entry == 0x98u && g[0].at == va + 0x8000u && g[0].self == 0x50u && g[1].n == 70u && g[2].n == 70u);
    memset(b + 0x2000u, 0, 0x2000u);                           /* with one fewer in front, its number is known too */
    assert(fg_ql_find(b, 0x20000u, va, g) == 3u && g[0].entry == 0x98u && g[0].id == 0u && g[0].first == 0x20u && g[0].n == 56u);
    /* the map: what the library has, a gap, the next one's code */
    m[0] = (struct vt_map){ 0x83ef00000ull, 0x83ef04000ull, 4u, 0u };
    m[1] = (struct vt_map){ 0x83ef6c000ull, 0x83ef78000ull, 4u, 0u };
    m[2] = (struct vt_map){ 0x83ef78000ull, 0x83ef80000ull, 1u, 0u };
    m[3] = (struct vt_map){ 0x83ef80000ull, 0x83ef84000ull, 0u, 0u };
    m[4] = (struct vt_map){ 0x83ef84000ull, 0x83ef98000ull, 3u, 0u };
    m[5] = (struct vt_map){ 0x83efb0000ull, 0x83efb4000ull, 3u, 0u };       /* behind a gap: listed, not read */
    m[6] = (struct vt_map){ 0x83f470000ull, 0x83f478000ull, 4u, 0u };
    assert(fg_ql_lib(m, 7, 0x83ef6ea10ull, &lib) == 4u && lib.code.lo == m[1].lo && lib.next.lo == m[6].lo);
    assert(fg_ql_lib_text(&lib, 0x83ef6ea10ull, m[2].lo, m[4].hi, line, sizeof(line)) < 460);
    assert(strstr(line, "c000 long, SubmitAcb at +2a10; behind it: +c000 8000 r- +14000 4000 -- +18000 14000 rw +44000 4000 rw | searched +c000..+2c000 | then +504000 code"));
    assert(!fg_ql_lib(m, 7, 0x83ef05000ull, &lib) && !fg_ql_lib(m, -1, 0x83ef6ea10ull, &lib) && !fg_ql_lib(m, 2, 0x83ef6ea10ull, &lib));
    /* the pages: read, refused, untouched, cut */
    memset(&lib, 0, sizeof(lib));
    lib.n = 1u; lib.code.hi = lo; lib.seg[0] = (struct vt_map){ lo, lo + 0xc000u, 3u, 0u };
    fq_good[1] = lo + 0x6000u;
    for (fq_way = 0u; fq_way < 3u; fq_way++) {
        assert(fg_ql_load(fq_edge_rd, 1u, &lib, b, &o) == (fq_way ? 0xc000u : 0x4000u) && o.pages == 3u && o.at == lo);
        assert(o.refused == (fq_way ? 0u : 2u) && o.untouched == (fq_way ? fq_way : 0u) && o.cut == (fq_way == 1u) && !o.zero);
        assert(!memcmp(b, fq_lib, fq_way == 1u ? 0x6000u : 0x4000u) && !b[0x6000] && !b[0xbfff]);
    }
    /* what moved */
    memcpy(was, fq_lib + FQ_AT, 56u * 0x90u);
    fq_sent(0x20u, 900u); fq_sent(0x48u, 300u);
    g[0] = (struct fg_ql_guess){ lo + FQ_AT, 0x90u, 56u, 0x20u, 0u, 0x48u };
    assert(fg_ql_moved(was, fq_lib + FQ_AT, &g[0], 56u, 0x30u, line, sizeof(line)) && strstr(line, "+30 moved: 20:900 48:300"));
    assert(!fg_ql_moved(was, fq_lib + FQ_AT, &g[0], 56u, 0x28u, line, sizeof(line)));
    assert(fg_ql_words(fq_lib + FQ_AT, 0x90u, 0x20u, line, sizeof(line)) > 0 && strstr(line, "entry 20: +0 20 +8 2000000038"));
}
/* Our passes go to the other queue: the line is on the disk. */
static void fq_check_leaves(uint64_t a, const uint8_t *d, uint32_t n) {
    struct vt_config c;
    uint32_t to;
    if (a != FD_DATA + FG_LANE_PAGE_OFF + offsetof(struct fg_lane, queue) || n != 4u)
        return;
    memcpy(&to, d, 4u);
    assert(!to || (to == FG_BEST_QUEUE && vt_config_load(&c, fd_path) == 0 && c.fg_run && !c.fg_fell));
}
/* The small pass writes with an address of its own only where nothing else lives: never over the packet for the other queue. */
static void test_fg_sh_keep(void) {
    FILE *f = fopen("src/fg/fg_inter_pre.s", "r");
    const char *p;
    char line[256];
    uint32_t base = 0u, seen = 0u, off;
    if (!f)                                     /* not started from the top of the tree */
        return;
    while (fgets(line, sizeof(line), f)) {
        if ((p = strstr(line, "s_or_b32 s2, s0, 0x")))
            base = (uint32_t)strtoul(p + 17, NULL, 16);
        p = strstr(line, "s[2:3]");
        if (!base || !p || !(strstr(line, "s_load_dword") || strstr(line, "global_store_dword")))
            continue;
        p = strstr(p, "0x");
        assert(p && base == 1u << FG_SH_DESC_SHIFT);
        off = FG_DESC0_OFF + base + (uint32_t)strtoul(p, NULL, 16);
        assert(off >= FG_SH_KEEP_OFF && off < FG_SH_KEEP_OFF + 12u);
        seen++;
    }
    fclose(f);
    assert(!base || seen == 5u);
}
#include "test_fg_hints.h"
/* The way into the queue: ten words, three good seconds; what is refused, lost or used by somebody else is out for this game. */
static void test_fg_queue_try(void) {
    uint32_t kind, i;
    for (kind = 0u; kind < 6u; kind++) {
        struct fg_queue_try t;
        struct fg_qt_now n;
        enum fg_qt_do d = FG_QT_NOTHING;
        uint32_t sent = 0u;
        memset(&t, 0, sizeof(t)); memset(&n, 0, sizeof(n));
        n.want = n.able = n.play = n.idle = 1u; n.queue = FG_BEST_QUEUE; n.subs = 1u; n.probe_out = 5u;
        for (i = 0u; i < 100u && d != FG_QT_PROVED && t.phase != FG_QT_OVER; i++) {
            if (kind == 5u) n.play = i % 4u != 0u;                              /* menus in between */
            d = fg_qt_tick(&t, &n, 500u);
            assert(!t.on || t.probes == FG_QT_PROBES);
            if (d == FG_QT_SEND) { sent++; if (kind == 1u) n.lane.rc = -1; if (kind != 2u) { n.subs++; n.probe_out += 7u; } }
            if (t.on && kind == 3u) n.pending++;                                /* the first pass there does not come back */
            if (t.on && kind == 3u && i > 60u) n.pending = 99u;
            if (t.on && kind == 4u) n.idle = 0u;
            if (kind == 3u && t.on) n.pending = 7u;
        }
        assert(kind == 1u ? d == FG_QT_REFUSED : kind == 2u || kind == 3u ? d == FG_QT_DEAD : kind == 4u ? d == FG_QT_TAKEN : d == FG_QT_PROVED && t.on && t.settled && sent == FG_QT_PROBES);
        assert(t.on == (kind == 0u || kind == 5u));
        if (t.on) { n.want = 0u; assert(fg_qt_tick(&t, &n, 500u) == FG_QT_SWITCH && !t.on && t.phase == FG_QT_IDLE); }
    }
}

/* ---- through the bridge ---- */
#define FQ_LANE ((struct fg_lane *)(void *)(fd_page + FG_LANE_PAGE_OFF))
static void (*fq_after)(void), (*fq_after_with)(void); /* and after its times are written, in the test whose fq_each that is (test_fg_keep.h) */
static void (*fq_each)(void);                          /* what else the game does in a frame (test_fg_order.h) */
static uint32_t fq_blind;                               /* the offset is not confirmed */
static uint32_t fq_passes = 2u;                         /* 3: he is in Focus */
static void fq_frames(uint32_t frames) {                 /* 30 real frames a second, a look after each */
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    static uint32_t left, us = 9000000u, cur, road;
    uint32_t i, k;
    for (i = 0u; i < frames; i++) {
        struct fg_lane *l = FQ_LANE;
        struct fg_pass_time p;
        uint32_t seq = fd_ctx.pending_seq + 1u, took;
        uint8_t *tab = fd_mem + FG_DESC0_OFF + ((seq & 1u) << FG_SH_DESC_SHIFT);
        vt_bridge_test_ms += i % 3u ? 33u : 34u;
        us += i % 3u ? 33000u : 34000u;
        for (k = 0u; k < 7u; k++) fq_sent(0x20u + 8u * k, k == 5u ? 3u : 1u + k);
        if (l->probe) {
            assert(vt_bridge_config()->fg_best && vt_bridge_config()->fg_run);
            assert(FG_LANE_FREE(l->probe));
            l->rc = 0;
            if (fq_kind != FQ_DEAF) { uint64_t c = us * 100ull; memcpy(fd_mem + FG_LANE_PROBE_OUT, &c, 8); }
            fq_sent(l->probe, 1u);
            l->probe = 0u; l->probes++; fq_probes++;
        }
        if (fq_each) fq_each();
        if (!fq_dead) cur = FG_LANE_FREE(l->queue) ? l->queue : 0x48u;
        fd_frame(fq_passes);
        fd_st->shm.frame_count++;
        if (!fq_dead) {
            took = fq_pass(&p, seq, cur, us, ++road / 200u % 2u);
            assert(cur == 0x48u || cur == FG_BEST_QUEUE);
            fq_sent(cur, 1u);
            fq_ran[cur]++;
            fd_ctx.pending_seq = seq;
            if (l->clocks) {
                uint32_t half[2] = { 1u, 0u };
                memcpy(tab + 0xccu, half, 4);
                memcpy(tab + FG_LANE_GPU, p.gpu, 16);
                memcpy(tab + FG_LANE_CPU, &p.cpu, sizeof(p.cpu));
            }
            if (fq_kind == FQ_LOST && cur != 0x48u) {
                fq_dead = 1u;                           /* and from here on the runtime sends nothing any more */
            } else {
                *(uint32_t *)(void *)(fd_mem + FG_FENCE_OFF) = seq;
                fd_ctx.gpu_done_seq = seq;
            }
            left += took > 14000u;
        }
        j->sleep_us = 2000u;
        k = j->ix + 1u;
        j->rel_us[k % FG_JIT_RING] = us;
        j->done_us[(k - 2u) % FG_JIT_RING] = us;
        j->lock = j->on = 1u;
        j->proved = !fq_blind;
        j->ix = k;
        j->done_ix = k - 2u;
        j->lag_us = 110000u;
        fd_ctx.flip_st_raw[0] -= left != 0u;            /* fd_frame counted two images */
        left -= left != 0u;
        if (fq_after && fq_each == fq_after_with) fq_after();
        vt_bridge_poll(0);
    }
}
static void fq_play(uint32_t seconds) { for (; seconds; seconds--) fq_frames(30u); }
static int fq_trace_has(const char *what) {
    char b[1280];
    int n = vt_bridge_trace_json(b, sizeof(b));
    assert(n > 0 && n < 1100 && b[n - 1] == '}');
    return strstr(b, what) != NULL;
}
static uint32_t fq_until(const char *what, uint32_t most) {      /* s until the log says that */
    uint32_t s;
    for (s = 0u; s < most && !strstr(fd_log, what); s++) fq_play(1u);
    if (s == most) fprintf(stderr, "\"%s\" did not come; the end of the log:\n%s\n", what, fd_log + (strlen(fd_log) > 1500u ? strlen(fd_log) - 1500u : 0u));
    return s < most ? s : 0u;
}
static void fq_open(void) {
    fd_game(FG_COPY_BYTES, 1);
    fq_table();
    memset(fq_ran, 0, sizeof(fq_ran));
    fq_probes = fq_dead = 0u;
    FQ_LANE->magic = FG_LANE_MAGIC;
    vt_bridge_test_agc[0] = (uint64_t)(uintptr_t)fq_lib;
    vt_bridge_test_agc[1] = vt_bridge_test_agc[0] + sizeof(fq_lib);
}

static int fq_json(int (*of)(char *, size_t), const char *what) {
    char b[768];
    int n = of(b, sizeof(b));
    assert(n > 0 && n < (int)sizeof(b));
    if (!strstr(b, what)) fprintf(stderr, "no %s in %s\n", what, b);
    return strstr(b, what) != NULL;
}
/* The daemon with a driver whose table is a little different: the look, once, the second one ten seconds later, and nothing else. */
static uint32_t fq_count(const char *what) {
    const char *p = fd_log;
    uint32_t n = 0u;
    for (; (p = strstr(p, what)) != NULL; p++) n++;
    return n;
}
