/* test_fg_steady.h -- the pad read that is not left a refresh too early (vt/fg_steady.h and fg_steady_bridge.h): the rule and its guard with a game of
 * numbers, the four words it may write, the turns of the measuring, the mark and the blame. How well it does is decided in the replay of the console's frames. */
#include "fg_steady.h"
extern int vt_bridge_lag_json(char *buf, size_t cap);
struct sg_game { struct fg_steady s; struct fg_jit j; struct fg_jit60 t; struct fg_steady_in in; uint32_t looks, writes; };
static void sg_new(struct sg_game *g) {
    memset(g, 0, sizeof(*g));
    g->j.lock = g->j.on = g->j.proved = 1u; g->j.mean_us = 33400u; g->j.lag_us = 85000u; g->t.bias_us = 4300; g->in.can = 1u; g->in.shown = 100u; g->in.shown_us = 5000000u;
}
/* looks of 100 ms, three frames each; the writes are done as the bridge does them, and checked */
static void sg_look_(struct sg_game *g, uint32_t n, uint32_t act) {
    uint32_t i, k, v; int32_t b;
    for (i = 0u; i < n; i++) {
        g->j.ix += 3u; g->j.done_ix += 3u; g->in.shown += 6u; g->in.shown_us += 6u * FG_JIT_VBLANK_US;
        for (k = 0u; k < 2u; k++) g->j.top[k] -= g->j.top[k] < 12u ? g->j.top[k] : 12u;       /* the runtime forgets */
        fg_steady_look(&g->s, &g->j, &g->in, 100u, act, &FG_STEADY_PAR);
        g->looks++;
        assert(g->s.lift == 0u || g->s.lift == FG_STEADY_LIFT_US);
        assert(g->s.floor <= FG_STEADY_TOP_MOST && (!g->s.cap_on || (g->s.cap >= FG_STEADY_CAP_LOW && g->s.cap <= FG_STEADY_CAP_HIGH)));
        assert(g->s.level < FG_STEADY_LEVELS && (!g->s.off || (!g->s.cap_on && !g->s.lift && !g->s.floor)));
        if (fg_steady_w_lift(&g->s, &g->t, &v)) { assert(v == 0u || v == FG_STEADY_LIFT_US); g->t.lift_us = v; g->writes++; }
        if (fg_steady_w_bias(&g->s, &g->t, &b)) { assert(b >= FG_STEADY_CAP_LOW && b <= FG_STEADY_CAP_HIGH); g->t.bias_us = b; g->writes++; }
        for (k = 0u; k < 2u; k++) if (fg_steady_w_top(&g->s, &g->j, k, &v)) { assert(v && v <= FG_STEADY_TOP_MOST && v > g->j.top[k]); g->j.top[k] = v; g->writes++; }
    }
}
static void sg_look(struct sg_game *g, uint32_t n) { sg_look_(g, n, 1u); }
static void test_fg_steady_rule(void) {
    static struct sg_game g;
    struct fg_steady_par wild;
    uint32_t i, w, v; int32_t b;
    /* at 30: after a second it holds: the limit of bias_us, one refresh of lift, the floor of the margin; and it writes only what differs */
    sg_new(&g);
    sg_look(&g, 9u); assert(!g.s.in && !g.writes && g.t.bias_us == 4300 && !g.t.lift_us);
    sg_look(&g, 1u); assert(g.s.in && g.s.level == 0u && g.t.bias_us == 3500 && g.t.lift_us == FG_STEADY_LIFT_US && g.j.top[0] == 4000u && g.j.top[1] == 4000u && g.writes == 4u);
    sg_look(&g, 5u); assert(g.writes == 4u);                          /* nothing differs: not one write */
    g.t.bias_us = 2100; sg_look(&g, 1u); assert(g.t.bias_us == 2100);    /* only ever lowered */
    g.t.bias_us = 3900; sg_look(&g, 1u); assert(g.t.bias_us == 3500);    /* the runtime let it climb */
    w = g.writes; sg_look(&g, 100u); assert(g.writes - w >= 6u && g.writes - w <= 2u * 100u * 12u / FG_STEADY_TOP_SLOP + 4u && g.j.top[1] > 4000u - FG_STEADY_TOP_SLOP - 12u);
    /* a lost write: the runtime's own value stands, which is today's, and the next look writes again */
    g.t.bias_us = 4100; g.t.lift_us = 0u; g.j.top[0] = 700u;
    assert(fg_steady_w_bias(&g.s, &g.t, &b) && fg_steady_w_lift(&g.s, &g.t, &v) && fg_steady_w_top(&g.s, &g.j, 0u, &v));     /* asked for, and "lost" */
    sg_look(&g, 1u); assert(g.t.bias_us == 3500 && g.t.lift_us == FG_STEADY_LIFT_US && g.j.top[0] == 4000u);
    /* heavy: at once nothing of it, lift_us 0 again, and bias_us handed back where the runtime keeps it by itself, for half a second */
    g.j.mean_us = 34400u; w = g.writes;
    sg_look(&g, 1u); assert(!g.s.in && !g.s.cap_on && !g.s.floor && g.t.lift_us == 0u && g.t.bias_us == 4000 && g.writes == w + 2u);
    g.t.bias_us = 5200; sg_look(&g, 6u); assert(g.t.bias_us == 5200);     /* higher is the runtime's business */
    g.t.bias_us = 2500; sg_look(&g, 50u); assert(g.t.bias_us == 2500 && g.writes == w + 2u);   /* after it: free */
    g.j.mean_us = 34100u; sg_look(&g, 50u); assert(!g.s.in);            /* once out, not under 34.0 */
    g.j.mean_us = 33900u; sg_look(&g, 9u); assert(!g.s.in); sg_look(&g, 1u); assert(g.s.in && g.t.lift_us);
    g.j.gpu = 1u; sg_look(&g, 1u); assert(!g.s.in && !g.t.lift_us); g.j.gpu = 0u;
    /* a menu, a pause, another mode: the same */
    sg_look(&g, 20u); assert(g.s.in);
    g.j.proved = 0u; sg_look(&g, 1u); assert(!g.s.in && !g.t.lift_us); g.j.proved = 1u; sg_look(&g, 20u);
    g.in.can = 0u; sg_look(&g, 1u); assert(!g.s.in && !g.t.lift_us && !g.s.floor); g.in.can = 1u;
    assert(!g.s.bads && !g.s.ups && !g.s.downs && !g.s.off);
    /* the guard. Tighter: one step after three minutes of play at 30 without one late image, and not sooner */
    sg_new(&g); sg_look(&g, 10u);
    sg_look(&g, 1798u); assert(g.s.level == 0u); sg_look(&g, 3u); assert(g.s.level == 1u && g.s.ups == 1u && g.s.cap == 3000 && g.s.floor == 4000u);
    sg_look(&g, 1790u); assert(g.s.level == 1u); sg_look(&g, 20u); assert(g.s.level == 2u && g.s.floor == 3000u);
    sg_look(&g, 1820u); assert(g.s.level == 3u && g.s.cap == 2500);
    sg_look(&g, 6000u); assert(g.s.level == 3u && g.s.ups == 3u);
    /* eleven late images within three minutes: nothing moves, only the three minutes of calm begin again */
    for (i = 0u; i < 11u; i++) { g.j.late++; sg_look(&g, 100u); assert(!g.s.act); }
    assert(g.s.level == 3u && g.s.bads == 11u && !g.s.downs);
    /* the twelfth within three minutes: ONE step looser, at once; and twelve more for the next one */
    g.j.late++; sg_look(&g, 1u); assert(g.s.level == 2u && g.s.downs == 1u && g.s.act == FG_STEADY_ACT_LOOSER && g.s.lift && g.s.cap_on);
    for (i = 0u; i < 11u; i++) { g.j.late++; sg_look(&g, 30u); } assert(g.s.level == 2u && g.s.downs == 1u);
    g.j.late++; sg_look(&g, 30u); assert(g.s.level == 1u && g.s.downs == 2u);
    /* the worst three minutes of the recordings without the rule (6 in 180 s), for an hour: nothing */
    sg_look(&g, 1000u); for (i = 0u; i < 120u; i++) { g.j.late++; sg_look(&g, 300u); } assert(g.s.level == 1u && g.s.downs == 2u && !g.s.off);
    /* and in bursts, five within ten seconds every two and a half minutes (ten in some three minutes): still nothing */
    for (i = 0u; i < 10u; i++) { uint32_t k; sg_look(&g, 1450u); for (k = 0u; k < 5u; k++) { g.j.late++; sg_look(&g, 20u); } } assert(g.s.level == 1u && g.s.downs == 2u);
    /* an image that stood twice counts like a late one; both in one frame count once */
    sg_look(&g, 1700u); w = g.s.bads; g.in.shown -= 1u; sg_look(&g, 1u); assert(g.s.bads == w + 1u);
    g.in.shown -= 1u; g.j.late++; sg_look(&g, 1u); assert(g.s.bads == w + 2u);
    /* heavy places, menus and the three seconds after them count nothing */
    sg_look(&g, 700u); w = g.s.bads;
    g.j.mean_us = 36000u; for (i = 0u; i < 30u; i++) { g.j.late++; sg_look(&g, 10u); } assert(g.s.bads == w && g.s.level == 1u);
    g.j.mean_us = 33400u; sg_look(&g, 10u); for (i = 0u; i < 15u; i++) { g.j.late++; sg_look(&g, 2u); } assert(g.s.bads == w && g.s.in && g.s.level == 1u);
    sg_look(&g, 10u); g.j.late++; sg_look(&g, 1u); assert(g.s.bads == w + 1u);
    /* down to the mildest, and twelve in three minutes there: off for the rest of the game, whatever comes */
    sg_look(&g, 1700u); for (i = 0u; i < 12u; i++) { g.j.late++; sg_look(&g, 30u); } assert(g.s.level == 0u && !g.s.off && g.s.floor == 4000u && g.s.cap == 3500);
    sg_look(&g, 300u); for (i = 0u; i < 11u; i++) { g.j.late++; sg_look(&g, 30u); } assert(!g.s.off);
    g.j.late++; sg_look(&g, 1u); assert(g.s.off && g.s.act == FG_STEADY_ACT_OFF && !g.t.lift_us && !g.s.cap_on && !g.s.floor);
    sg_look(&g, 1u); assert(g.s.off && !g.s.act && g.t.bias_us == 4000);
    w = g.writes; i = g.s.downs + g.s.ups;
    sg_look(&g, 20000u); g.j.mean_us = 36000u; sg_look(&g, 50u); g.j.mean_us = 33400u; sg_look(&g, 20000u);
    assert(g.s.off && g.writes == w && g.s.downs + g.s.ups == i && !g.t.lift_us);
    /* a long game that goes up and down: so many steps and no more */
    sg_new(&g); sg_look(&g, 10u);
    for (i = 0u; i < 40u; i++) { sg_look(&g, 1850u); if (g.s.level > 1u) { uint32_t k; for (k = 0u; k < 12u; k++) { g.j.late++; sg_look(&g, 30u); } } }
    assert(g.s.ups == FG_STEADY_PAR.ups_most && g.s.downs <= g.s.ups + 1u && !g.s.off);
    /* measuring (lag_steady=2): the table without the count and without steps: whatever comes, the rule itself moves nothing. The pairs judge */
    wild = FG_STEADY_PAR; wild.bad = wild.ups_most = 0u;
    sg_new(&g); for (i = 0u; i < 4000u; i++) { g.j.ix += 3u; g.j.late += i > 2000u && i % 5u == 0u; g.in.shown += 6u; g.in.shown_us += 6u * FG_JIT_VBLANK_US; fg_steady_look(&g.s, &g.j, &g.in, 100u, 1u, &wild); assert(!g.s.act); }
    assert(g.s.in && g.s.lift && g.s.level == 0u && !g.s.off && !g.s.ups && g.s.bads > 300u);
    /* a table gone wild writes nothing out of bounds (sg_look_ checks every write) */
    wild = FG_STEADY_PAR; wild.cap[1] = -90000; wild.cap[2] = 90000; wild.floor[1] = 500000u; wild.give_us = 1 << 30; wild.start = 9u;
    sg_new(&g); for (i = 0u; i < 30u; i++) { g.j.ix += 3u; fg_steady_look(&g.s, &g.j, &g.in, 100u, 1u, &wild); }
    assert(g.s.level == 0u && g.s.cap == 3500); g.s.level = 1u; fg_steady_look(&g.s, &g.j, &g.in, 100u, 1u, &wild);
    assert(g.s.cap == FG_STEADY_CAP_LOW && g.s.floor == FG_STEADY_TOP_MOST); g.s.level = 2u; fg_steady_look(&g.s, &g.j, &g.in, 100u, 1u, &wild); assert(g.s.cap == FG_STEADY_CAP_HIGH);
    g.j.gpu = 1u; fg_steady_look(&g.s, &g.j, &g.in, 100u, 1u, &wild); g.t.bias_us = 0; assert(fg_steady_w_bias(&g.s, &g.t, &b) && b == FG_STEADY_CAP_HIGH);
}
/* lag_steady=2: a minute with it, a minute without, heavy places and menus outside the clock */
static void test_fg_steady_turns(void) {
    static struct sg_game g;
    static struct fg_steady_cmp c;
    uint32_t i, turns = 0u, on_looks = 0u;
    sg_new(&g); memset(&c, 0, sizeof(c));
    for (i = 0u; i < 6100u; i++) {
        if (i == 900u) g.j.mean_us = 36000u;                           /* 30 s of a heavy place in the middle of a turn */
        if (i == 1200u) g.j.mean_us = 33400u;
        g.j.lag_us = c.on ? 85000u : 99000u; g.j.stretched += !c.on && i % 20u == 0u;
        sg_look_(&g, 1u, c.on);
        on_looks += c.on && g.s.in;
        assert(!c.on ? !g.s.lift && !g.s.cap_on : !g.s.in || g.s.lift);
        if (fg_steady_turn(&c, &g.s, &g.j, 100u)) { turns++; assert(c.turn == turns && c.on == (turns & 1u)); }
    }
    assert(turns == 9u && fg_steady_pairs(&c) == 4u && c.side[0].turns == 5u);
    if (getenv("SBV")) printf("turns %u ms %u %u n %u %u fills %u frames %u\n", turns, c.side[1].ms, c.side[0].ms, c.side[1].n, c.side[0].n, c.side[0].fills, c.side[0].frames);
    assert(c.side[0].ms == 5u * 54000u && c.side[1].ms > 4u * 53000u && c.side[1].ms < 5u * 54000u);   /* the fifth turn with it is still running; a heavy place took a second of one */                 /* the first 6 s of each turn left out */
    assert(c.side[1].lag_sum / c.side[1].n == 85000u && fg_steady_median(&c.side[1]) == 85000u && fg_steady_median(&c.side[0]) == 99000u);
    assert(!c.side[1].fills && c.side[0].fills > 100u && c.side[0].frames == 3u * c.side[0].n && !c.side[0].jumps && !c.side[0].late);
    (void)on_looks;
    /* the guard of the measuring: clearly worse with it = 2 a minute more AND more than half as many again, and not before three pairs */
    memset(&c, 0, sizeof(c));
    c.side[0].turns = c.side[1].turns = 2u; c.side[0].ms = c.side[1].ms = 108000u; c.side[1].bad = 40u; c.side[0].bad = 1u;
    assert(!fg_steady_worse(&c) && fg_steady_rate(&c.side[1]) == 2222u);                    /* two pairs: not yet, whatever they show */
    c.side[0].turns = c.side[1].turns = 3u; c.side[0].ms = c.side[1].ms = 162000u;
    c.side[1].bad = 4u; c.side[0].bad = 4u; assert(!fg_steady_worse(&c));                   /* today's level on both sides (1.5 a minute) */
    c.side[1].bad = 9u; c.side[0].bad = 4u; assert(!fg_steady_worse(&c));                   /* 1.85 a minute more: chance does that */
    c.side[1].bad = 10u; c.side[0].bad = 4u; assert(fg_steady_worse(&c));                   /* 2.2 a minute more and 2.5 times as many */
    c.side[1].bad = 6u; c.side[0].bad = 0u; assert(fg_steady_worse(&c));                    /* 2.2 against none */
    c.side[1].bad = 5u; c.side[0].bad = 0u; assert(!fg_steady_worse(&c));
    c.side[1].bad = 24u; c.side[0].bad = 17u; assert(!fg_steady_worse(&c));                 /* a rough session: 2.6 a minute more, but not half as many again */
    c.side[1].bad = 27u; c.side[0].bad = 17u; assert(fg_steady_worse(&c));
    c.side[0].turns = 4u; assert(fg_steady_worse(&c)); c.side[1].turns = 2u; assert(!fg_steady_worse(&c));
}
/* ---- the bridge: the evenings of test_fg_evening.h, 30 real frames a second with the copies in use ---- */
static uint32_t sb_wr[4], sb_tail_rd;
static uint64_t sb_notes(void) { return (uint64_t)(uintptr_t)fd_mem + FG_JIT_OFF; }
static int sb_rd(uint64_t a, uint8_t *o, uint32_t n) {
    if (a == sb_notes() && n == sizeof(struct fg_jit) + sizeof(struct fg_jit60)) sb_tail_rd++;         /* the look of its own: the notes and the words behind them */
    else assert(a + n <= sb_notes() + sizeof(struct fg_jit) || a >= sb_notes() + FG_JIT60_OFF + sizeof(struct fg_jit60));     /* nobody else reads them */
    return ev_rd(a, o, n);
}
static int sb_proven;      /* this game was let in without a mark: its rules came through their ten minutes in an earlier one */
static int sb_wrote(uint64_t a, const uint8_t *d, uint32_t n) {
    uint32_t v;
    if (a < sb_notes() || a >= sb_notes() + FG_JIT60_OFF + sizeof(struct fg_jit60) || a == sb_notes() + offsetof(struct fg_jit, drain_gap))
        return ev_wr(a, d, n);
    assert(n == 4u);
    memcpy(&v, d, 4u);
    if (a == sb_notes() + FG_JIT60_OFF + offsetof(struct fg_jit60, lift_us)) { assert(v == 0u || v == FG_STEADY_LIFT_US); sb_wr[0]++; }
    else if (a == sb_notes() + FG_JIT60_OFF + offsetof(struct fg_jit60, bias_us)) { assert((int32_t)v >= FG_STEADY_CAP_LOW && (int32_t)v <= FG_STEADY_CAP_HIGH); sb_wr[1]++; }
    else if (a == sb_notes() + offsetof(struct fg_jit, top)) { assert(v && v <= FG_STEADY_TOP_MOST); sb_wr[2]++; }
    else if (a == sb_notes() + offsetof(struct fg_jit, top) + 4u) { assert(v && v <= FG_STEADY_TOP_MOST); sb_wr[3]++; }
    else assert(!"a word of the notes that is not of this rule");
    assert(vt_bridge_config()->lag_mark || !v || sb_proven || vt_bridge_config()->lag_ok || strstr(fd_log, "the mark leaves the disk"));     /* never before the mark is on the disk; after ten good minutes it is gone */
    memcpy((void *)(uintptr_t)a, d, 4u);
    return 0;
}
static int sb_has(const char *what) { char b[3584]; int n = vt_bridge_lag_json(b, sizeof(b)); assert(n > 0 && n < 3000 && b[n - 1] == '}' && !strchr(b, '\n') && strstr(b, "\"known\":") == b + 1 && strstr(b, "}},\"soft\":{\"key\":") && strstr(b, "},\"stay\":{\"key\":") && strstr(b, "},\"mark\":")); if (getenv("SBV")) printf("%s | %s\n", what, strstr(b, "\"steady\"")); return strstr(b, what) != NULL; }
static int sb_file(const char *what) { char b[8192]; FILE *f = fopen(fd_path, "rb"); size_t n = f ? fread(b, 1u, sizeof(b) - 1u, f) : 0u; if (f) fclose(f); b[n] = 0; return strstr(b, what) != NULL; }
static uint32_t sb_writes(void) { return sb_wr[0] + sb_wr[1] + sb_wr[2] + sb_wr[3]; }
static void sb_open(const char *steady, int first) {
    struct fg_jit60 *t = (struct fg_jit60 *)(void *)(fd_mem + FG_JIT_OFF + FG_JIT60_OFF);
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    uint32_t s;
    if (first) {                    /* since 1.2.1 they are on and proven by default: these evenings begin where 1.2 began, with all of them off and nothing proven */
        ev_his(0u);
        if (first == 1) {
            fd_post("lag_steady", "0"); fd_post("lag_soft", "0");
            assert(!vt_bridge_config()->lag_steady && !vt_bridge_config()->lag_soft && !vt_bridge_config()->lag_ok);
        }
    }
    fd_more_rd = sb_rd; fd_more_wr = sb_wrote;
    if (steady) fd_post("lag_steady", steady);
    memset(sb_wr, 0, sizeof(sb_wr)); sb_tail_rd = 0u;
    ev_open();
    fq_play(1u);
    memset(t, 0, sizeof(*t)); t->bias_us = 4300; j->top[0] = j->top[1] = 0u; j->gpu = 0u; j->mean_us = 33400u; j->fails = 0u;      /* the notes of a new game */
    memset(sb_wr, 0, sizeof(sb_wr)); sb_tail_rd = 0u;
    for (s = 0u; s < 700u && !ev_all(vt_bridge_config()); s++) fq_play(1u);
    assert(ev_all(vt_bridge_config()) && g_fg_live_is(4u));
    sb_proven = strstr(fd_log, "proven before: no mark") != NULL;
    fd_log_n = 0u; fd_log[0] = 0;
}
static void test_fg_steady_bridge(void) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    struct fg_jit60 *t = (struct fg_jit60 *)(void *)(fd_mem + FG_JIT_OFF + FG_JIT60_OFF);
    struct vt_config d;
    const struct vt_config *c;
    uint32_t pid, w;
    ev_begin();
    /* lag_steady=0: not one write, not one read of the words behind the notes, no mark, and the file has none of the lines */
    sb_open(NULL, 1); c = vt_bridge_config(); fq_play(60u);
    if (getenv("SBV")) printf("off: writes %u tail %u bias %d lift %u top %u mark %u set %u\n", sb_writes(), sb_tail_rd, t->bias_us, t->lift_us, j->top[0], c->lag_mark, c->lag_steady);
    assert(!sb_writes() && !sb_tail_rd && t->bias_us == 4300 && !t->lift_us && !j->top[0] && !c->lag_mark);
    assert(sb_has("\"steady\":{\"set\":0,\"in\":0,\"acting\":0,") && sb_has("\"writes\":[0,0,0,0]") && sb_has("\"mark\":0,\"fell\":0}") && !strstr(fd_log, "steady:") && !strstr(fd_log, "lag:"));
    vt_bridge_poll(0); assert(sb_file("lag_steady=0\nlag_soft=0\nlag_stay=0\nlag_mark=0\n") && !sb_file("lag_ok="));       /* since 1.2.1 "off" stands in the file */
    ev_close();
    /* one of the other two rules alone: the same mark, on the disk, and nothing of this rule; switched off by hand: the mark goes */
    fd_post("lag_stay", "1"); sb_open(NULL, 0); fq_play(10u);
    assert(c->lag_mark == fd_pid && sb_file("lag_mark=") && sb_file("lag_stay=1\n") && !sb_writes() && !sb_tail_rd && sb_has("\"stay\":{\"key\":1,"));
    fd_post("lag_stay", "0"); fq_play(2u); assert(!c->lag_mark);
    ev_close();
    /* lag_steady=1 at 30 in Smooth with the copies: the mark first, then the four words and nothing else; no turns */
    sb_open("1", 0); pid = fd_pid;
    fq_play(60u);
    if (getenv("SBV")) printf("lock %u proved %u on %u gpu %u mean %u fails %u follow %u mode %u reflex %u best %u live4 %d blind %u\n", j->lock, j->proved, j->on, j->gpu, j->mean_us, j->fails, c->fg_follow, c->fg_mode, c->reflex, c->fg_best, g_fg_live_is(4u), fq_blind);
    if (getenv("SBV")) printf("writes %u %u %u %u, tail reads %u, bias %d lift %u top %u %u mark %u pid %u\n", sb_wr[0], sb_wr[1], sb_wr[2], sb_wr[3], sb_tail_rd, t->bias_us, t->lift_us, j->top[0], j->top[1], c->lag_mark, pid);
    assert(sb_has("\"steady\":{\"set\":1,\"in\":1,\"acting\":1,") && sb_has("\"off\":0,") && sb_has("\"turn\":0,\"on\":0,\"pairs\":0,"));     /* the level: the queue's game lets an image stand twice now and then */
    assert(sb_wr[0] == 1u && sb_wr[1] == 1u && sb_wr[2] == 1u && sb_wr[3] == 1u && sb_tail_rd > 400u && sb_tail_rd < 700u && (t->bias_us == 3000 || t->bias_us == 3500) && t->lift_us == FG_STEADY_LIFT_US && j->top[0] == 4000u && j->top[1] == 4000u);
    assert(c->lag_mark == pid && vt_config_load(&d, fd_path) == 0 && d.lag_mark == pid && d.lag_steady == 1u);
    /* the page cannot touch the mark */
    fd_post("lag_mark", "0"); assert(c->lag_mark == pid);
    /* the runtime lets bias_us climb and forgets the margin: written again, and a refresh of lift stays */
    t->bias_us = 4400; j->top[1] = 2000u; fq_play(2u); assert((t->bias_us == 3000 || t->bias_us == 3500) && j->top[1] == 4000u && sb_wr[0] == 1u);
    /* a heavy place: all let go, bias_us handed back */
    j->mean_us = 36000u; fq_play(2u); assert(!t->lift_us && t->bias_us == 4000 && sb_has("\"in\":0,\"acting\":0,"));
    w = sb_writes(); j->top[0] = j->top[1] = 0u; t->bias_us = 6000; fq_play(20u); assert(sb_writes() == w && !j->top[0] && t->bias_us == 6000);
    j->mean_us = 33400u; fq_play(3u); assert(t->lift_us == FG_STEADY_LIFT_US && (t->bias_us == 3000 || t->bias_us == 3500) && j->top[0] == 4000u);
    /* lag_steady=1: a late image now and then moves nothing; twelve within three minutes at the mildest level: one line of the guard, OFF for the game, counted on the page */
    fq_play(31u); j->late++; fq_play(20u); j->late++; fq_play(20u); j->late++; fq_play(20u);
    assert(!strstr(fd_log, "steady: guard: ") && sb_has("\"off\":0,") && t->lift_us == FG_STEADY_LIFT_US);
    for (w = 0u; w < 3u && !sb_has("\"off\":1,"); w++) { uint32_t k; for (k = 0u; k < 12u; k++) { j->late++; fq_play(3u); } }
    assert(strstr(fd_log, "steady: guard: OFF for the rest of this game after ") && sb_has("\"off\":1,") && sb_has("\"offs\":1,") && !t->lift_us && t->bias_us == 4000);
    w = sb_writes(); fq_play(120u); assert(sb_writes() == w && !t->lift_us);
    ev_close();                                                           /* closed from a menu: no fall, the key stays, the mark goes */
    assert(c->lag_steady == 1u && !c->lag_mark && !c->fg_fell);
    /* switched off in the middle of a game: one last write, lift_us 0, then silence */
    sb_open(NULL, 0); fq_play(30u); assert(t->lift_us == FG_STEADY_LIFT_US && sb_has("\"off\":0,") && sb_has("\"offs\":0,"));      /* another game: the guard begins anew */
    fd_post("lag_steady", "0"); fq_play(2u); w = sb_writes(); assert(!t->lift_us && strstr(fd_log, "lift_us is 0 again"));
    sb_tail_rd = 0u; fq_play(30u); assert(sb_writes() == w && !sb_tail_rd);
    fd_post("lag_steady", "1"); fq_play(5u); assert(t->lift_us == FG_STEADY_LIFT_US);
    /* the game ends by itself with the mark on the disk: all three off, said so, and the proven image is not blamed */
    fd_post("lag_soft", "1"); fd_post("lag_stay", "1"); assert(c->lag_mark);
    fd_said[0] = 0; vt_bridge_detach();
    if (getenv("SBV")) printf("said: %s\n", fd_said);
    assert(!c->lag_steady && !c->lag_soft && !c->lag_stay && !c->lag_mark && !c->fg_fell && !c->fg_odd && c->fg_copy == 4u && c->fg_best);
    assert(strstr(fd_said, "ajustes nuevos de respuesta del mando") && strstr(fd_log, "lag_steady, lag_soft and lag_stay are 0 again") && sb_has("\"mark\":0,\"fell\":1}"));
    vt_bridge_poll(0); assert(vt_config_load(&d, fd_path) == 0 && !d.lag_steady && !d.lag_soft && !d.lag_mark && !d.lag_ok && sb_file("lag_steady=0\nlag_soft=0\nlag_stay=0\nlag_mark=0\n") && !sb_file("lag_ok="));
    vt_bridge_reload_config();
    /* the console went off with the mark on the disk: the next start of the daemon switches them off */
    sb_open("2", 0); fq_play(20u); assert(c->lag_mark && sb_file("lag_steady=2\n") && sb_file("lag_mark="));
    fd_st->game_attached = 0; fd_daemon(); c = vt_bridge_config();
    assert(!c->lag_steady && !c->lag_mark && !c->fg_fell);
    /* lag_steady=2: turns of a minute of play, each with its line and the pad index. Late images in the turns WITH it and not in the others: the count of
     * mode 1 says nothing (36 in three minutes), the pairs do after the third: off for the game with the figures. Then ten minutes of play and the mark leaves the disk */
    sb_open("2", 0);
    for (w = 0u; w < 150u && !sb_has("\"off\":1,"); w++) {
        if (sb_has(",\"on\":1,\"pairs\"")) j->late++;
        fq_play(5u);
        assert(!strstr(fd_log, "steady: guard: OFF for the rest of this game after ") && !strstr(fd_log, "step looser") && !strstr(fd_log, "step tighter"));
        assert(sb_has("\"off\":1,") || !sb_has("\"pairs\":3,") || strstr(fd_log, "by the pairs"));
    }
    if (getenv("SBV")) printf("%s\n", strstr(fd_log, "steady: guard") ? strstr(fd_log, "steady: guard") : "no guard line");
    assert(strstr(fd_log, "steady: turn 1 on at ix ") && strstr(fd_log, "steady: turn 2 off at ix ") && strstr(fd_log, "steady: turn 6 off at ix ") && !strstr(fd_log, "steady: turn 7 "));
    assert(strstr(fd_log, "steady: guard: OFF for the rest of this game by the pairs: ") && strstr(fd_log, " in 3 pairs") && sb_has("\"off\":1,") && sb_has("\"offs\":1,") && sb_has("\"pairs\":3,") && !t->lift_us);
    w = sb_writes(); fq_play(330u); assert(sb_writes() == w && !strstr(fd_log, "steady: turn 7 "));
    assert(!c->lag_mark && strstr(fd_log, "the mark leaves the disk") && vt_config_load(&d, fd_path) == 0 && !d.lag_mark && d.lag_steady == 2u);
    /* 29-12, "the final version, without trials": ten good minutes make them proven as they are set, and the file says so */
    assert(c->lag_ok == 1u && d.lag_ok == 1u && sb_file("lag_mark=0\nlag_ok=1\n"));
    ev_close();
    assert(c->lag_ok == 1u && c->lag_steady == 2u);
    fd_post("lag_ok", "0"); assert(c->lag_ok == 1u);                      /* the page cannot touch it */
    fd_post("lag_steady", "2"); assert(c->lag_ok == 1u);                  /* the same value again: nothing is new */
    fd_post("lag_steady", "1"); assert(!c->lag_ok);                       /* another value: new again, so the next game has its mark and its ten minutes */
    sb_open(NULL, 0); pid = fd_pid; fq_play(30u);
    assert(!sb_proven && c->lag_mark == pid && !c->lag_ok && !sb_file("lag_ok=") && t->lift_us == FG_STEADY_LIFT_US);
    /* another value after nine and a half of its ten minutes: the minutes begin anew, so what ran for a minute is not called proven (review of 29-12) */
    fq_play(540u); assert(c->lag_mark == pid && !c->lag_ok);
    fd_post("lag_steady", "2"); fq_play(1u); fd_post("lag_steady", "1"); fq_play(120u);
    assert(c->lag_mark == pid && !c->lag_ok && !sb_file("lag_ok="));
    fq_play(600u);
    assert(!c->lag_mark && c->lag_ok == 1u && sb_file("lag_steady=1\n") && sb_file("lag_mark=0\nlag_ok=1\n"));
    ev_close();
    /* proven: the next game has no mark at any time, the rule acts from its first looks, and the daemon says once why there is no mark */
    sb_open(NULL, 0); pid = fd_pid;
    for (w = 0u; w < 40u; w++) { fq_play(1u); assert(!c->lag_mark && !sb_file("lag_mark=1") && !sb_file("lag_mark=2") && !sb_file("lag_mark=3") && !sb_file("lag_mark=4") && !sb_file("lag_mark=5") && !sb_file("lag_mark=6") && !sb_file("lag_mark=7") && !sb_file("lag_mark=8") && !sb_file("lag_mark=9")); }
    if (getenv("SBV")) { char q[3584]; (void)vt_bridge_lag_json(q, sizeof(q)); printf("proven game: log %d lift %u wr %u %u %u %u\n%.260s\n...%s\n", strstr(fd_log, "proven before: no mark") != NULL, t->lift_us, sb_wr[0], sb_wr[1], sb_wr[2], sb_wr[3], q, strstr(q, "\"mark\"") ? strstr(q, "\"mark\"") : "?"); }
    assert(sb_proven && t->lift_us == FG_STEADY_LIFT_US && sb_wr[0] == 1u);
    assert(sb_has("\"steady\":{\"set\":1,\"in\":1,\"acting\":1,"));
    assert(sb_has("\"mark\":0,"));
    ev_close();
    /* the third rule switched on in a proven game: all of them are new again; this game was let in without a mark, the next one has it and its own ten minutes.
     * (Not lag_soft: steady and soft together are what 1.2.1 ships, and that pair is never on trial.) */
    sb_open(NULL, 0); assert(sb_proven); fd_post("lag_stay", "1"); assert(!c->lag_ok); fq_play(5u); assert(!c->lag_mark);
    ev_close();
    sb_open(NULL, 0); pid = fd_pid; fq_play(10u); assert(!sb_proven && c->lag_mark == pid && !c->lag_ok);
    fd_post("lag_stay", "0"); fq_play(620u); assert(!c->lag_mark && c->lag_ok == 1u && c->lag_steady == 1u && !c->lag_soft && !c->lag_stay);
    /* and the pair of 1.2.1 itself: switched on by hand, it is proven as soon as the settings are read again, because that is how they are shipped */
    fd_post("lag_soft", "1"); assert(!c->lag_ok); vt_bridge_poll(0); vt_bridge_reload_config(); c = vt_bridge_config(); assert(c->lag_steady == 1u && c->lag_soft == 1u && c->lag_ok == 1u && !c->lag_mark);
    /* the daemon is started anew in the middle of a game (a new version sent): still proven, still on, and the game after it too */
    fd_st->game_attached = 0; fd_daemon(); c = vt_bridge_config(); assert(c->lag_steady == 1u && c->lag_ok == 1u && !c->lag_mark);
    sb_open(NULL, 0); fq_play(30u); assert(sb_proven && !c->lag_mark && c->lag_ok == 1u && t->lift_us == FG_STEADY_LIFT_US);
    /* that game ends by itself (a crash, the console switched off): nothing of the lag is taken away and nothing is said about it; the file keeps them */
    fd_said[0] = 0; vt_bridge_detach();
    if (getenv("SBV")) printf("said after the proven game ended by itself: %s\n", fd_said);
    assert(c->lag_steady == 1u && c->lag_ok == 1u && !c->lag_mark && !strstr(fd_said, "respuesta del mando") && !strstr(fd_said, "input lag") && !strstr(fd_log, "are 0 again"));
    vt_bridge_poll(0); assert(vt_config_load(&d, fd_path) == 0 && d.lag_steady == 1u && d.lag_ok == 1u && !d.lag_mark && sb_file("lag_mark=0\nlag_ok=1\n"));
    /* all off by hand: no leftover in the file */
    fd_post("lag_steady", "0"); fd_post("lag_soft", "0"); assert(!c->lag_ok && !c->lag_mark); vt_bridge_poll(0); assert(sb_file("lag_steady=0\nlag_soft=0\nlag_stay=0\nlag_mark=0\n") && !sb_file("lag_ok="));
    ev_end();
}
/* old file, new file */
static void test_fg_steady_file(void) {
    struct vt_config c, d;
    char p[160], b[8192];
    FILE *f; size_t n;
    snprintf(p, sizeof(p), "%s.steady", fd_path);
    /* 1.2.1: lag_steady and lag_soft are on in a console that never chose, and not on trial; lag_stay stays off */
    vt_config_defaults(&c); assert(c.lag_steady == 1u && c.lag_soft == 1u && !c.lag_stay && !c.lag_mark && c.lag_ok == 1u);
    assert(vt_config_save(&c, p) == 0); f = fopen(p, "rb"); n = fread(b, 1u, sizeof(b) - 1u, f); fclose(f); b[n] = 0;
    assert(strstr(b, "lag_steady=1\nlag_soft=1\nlag_stay=0\nlag_mark=0\nlag_ok=1\n"));
    assert(vt_config_load(&d, p) == 0 && d.lag_steady == 1u && d.lag_soft == 1u && !d.lag_stay && !d.lag_mark && d.lag_ok == 1u);
    /* the file of 1.1, and that of 1.2 with all of them off, have none of the lines: the defaults */
    f = fopen(p, "wb"); fputs("fg=1\nfps=30\n", f); fclose(f);
    assert(vt_config_load(&d, p) == 0 && d.lag_steady == 1u && d.lag_soft == 1u && !d.lag_stay && !d.lag_mark && d.lag_ok == 1u);
    /* the file of 1.2 with them on, whether they had come through their ten minutes or not: on, and not on trial */
    f = fopen(p, "wb"); fputs("lag_steady=1\nlag_soft=1\nlag_stay=0\nlag_mark=0\n", f); fclose(f); assert(vt_config_load(&d, p) == 0 && d.lag_steady == 1u && d.lag_soft == 1u && d.lag_ok == 1u);
    /* off is off, and stands in the file: a fall or his own choice is not undone by the next start */
    vt_config_defaults(&c); c.lag_steady = c.lag_soft = 0u; c.lag_ok = 0u;
    assert(vt_config_save(&c, p) == 0); f = fopen(p, "rb"); n = fread(b, 1u, sizeof(b) - 1u, f); fclose(f); b[n] = 0;
    assert(strstr(b, "lag_steady=0\nlag_soft=0\nlag_stay=0\nlag_mark=0\n") && !strstr(b, "lag_ok="));
    assert(vt_config_load(&d, p) == 0 && !d.lag_steady && !d.lag_soft && !d.lag_stay && !d.lag_mark && !d.lag_ok);
    c.lag_soft = 1u; assert(vt_config_save(&c, p) == 0 && vt_config_load(&d, p) == 0 && !d.lag_steady && d.lag_soft == 1u && !d.lag_ok);   /* one of them only, never proven so: new */
    /* a mark, and the turns */
    vt_config_defaults(&c); c.lag_soft = 0u; c.lag_steady = 2u; c.lag_mark = 4711u;
    assert(vt_config_save(&c, p) == 0 && vt_config_load(&d, p) == 0 && d.lag_steady == 2u && d.lag_mark == 4711u && !d.lag_soft && !d.lag_stay && !d.lag_ok);
    assert(vt_config_set_kv(&d, "lag_mark", "0") == 0 && d.lag_mark == 4711u);        /* only the file and the daemon */
    c.lag_steady = 0u; c.lag_mark = 0u; c.lag_stay = 1u; assert(vt_config_save(&c, p) == 0 && vt_config_load(&d, p) == 0 && d.lag_stay == 1u && !d.lag_steady);
    /* lag_ok: only 1, only with a rule on, never beside a mark, never from the page; another value for one of them makes them new */
    vt_config_defaults(&c); assert(c.lag_ok == 1u);
    assert(vt_config_save(&c, p) == 0 && vt_config_load(&d, p) == 0 && d.lag_ok == 1u && d.lag_steady == 1u && d.lag_soft == 1u && !d.lag_mark);
    assert(vt_config_set_kv(&d, "lag_ok", "0") == 0 && d.lag_ok == 1u && vt_config_set_kv(&d, "lag_soft", "1") == 0 && d.lag_ok == 1u && vt_config_set_kv(&d, "lag_soft", "2") == 0 && !d.lag_ok);
    vt_config_defaults(&d); assert(vt_config_set_kv(&d, "lag_stay", "1") == 0 && d.lag_stay == 1u && !d.lag_ok);       /* the third one is new, and with it all three */
    c.lag_mark = 4711u; assert(vt_config_save(&c, p) == 0 && vt_config_load(&d, p) == 0 && d.lag_mark == 4711u && !d.lag_ok);
    c.lag_mark = 0u; c.lag_steady = c.lag_soft = 0u; assert(vt_config_save(&c, p) == 0 && vt_config_load(&d, p) == 0 && !d.lag_ok && !d.lag_steady && !d.lag_soft);
    f = fopen(p, "wb"); fputs("lag_steady=1\nlag_mark=0\nlag_ok=7\n", f); fclose(f); assert(vt_config_load(&d, p) == 0 && !d.lag_ok);
    f = fopen(p, "wb"); fputs("lag_steady=1\nlag_mark=0\nlag_ok=x\n", f); fclose(f); assert(vt_config_load(&d, p) == 0 && !d.lag_ok);
    c.lag_steady = 0u; c.lag_mark = 0u; c.lag_ok = 0u; c.lag_stay = 1u; assert(vt_config_save(&c, p) == 0);
    f = fopen(p, "ab"); fputs("lag_mark=zz\nlag_steady=7\n", f); fclose(f); assert(vt_config_load(&d, p) == 0 && d.lag_mark == 1u && d.lag_steady == 0u);    /* damaged counts as a fall */
    unlink(p);
}
static void test_fg_steady(void) { test_fg_steady_rule(); test_fg_steady_turns(); test_fg_steady_file(); test_fg_steady_bridge(); }

/* 1.2.1: a console that never chose (the settings file of 1.1, without one of the lines). Both rules are on, nothing is on trial, nothing is marked, lag_steady acts
 * in the first game, and a game that ends by itself takes nothing of them away and says nothing about them. */
static void test_fg_steady_default(void) {
    struct fg_jit60 *t = (struct fg_jit60 *)(void *)(fd_mem + FG_JIT_OFF + FG_JIT60_OFF);
    const struct vt_config *c;
    struct vt_config d;
    uint32_t w;
    ev_begin();
    sb_open(NULL, 2); c = vt_bridge_config();
    assert(c->lag_steady == 1u && c->lag_soft == 1u && !c->lag_stay && c->lag_ok == 1u && !c->lag_mark && sb_proven);
    for (w = 0u; w < 60u; w++) { fq_play(1u); assert(!c->lag_mark); }
    assert(t->lift_us == FG_STEADY_LIFT_US && sb_wr[0] == 1u && sb_has("\"steady\":{\"set\":1,\"in\":1,\"acting\":1,") && sb_has("\"mark\":0,\"fell\":0}") && sb_has("\"soft\":{\"key\":1,"));
    vt_bridge_poll(0); assert(vt_config_load(&d, fd_path) == 0 && d.lag_steady == 1u && d.lag_soft == 1u && d.lag_ok == 1u && !d.lag_mark);
    fd_said[0] = 0; vt_bridge_detach();
    assert(c->lag_steady == 1u && c->lag_soft == 1u && c->lag_ok == 1u && !c->lag_mark && !strstr(fd_said, "respuesta del mando") && !strstr(fd_log, "are 0 again"));
    ev_end();
}
