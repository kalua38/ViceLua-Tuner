/* fg_steady_bridge.h -- the part of vt_bridge.c that gives fg_steady.h the runtime's notes and writes its four words. Included there once.
 *
 * With lag_steady on it reads the runtime's context and its notes every 100 ms, as fg_keep_poll does, with the 24 bytes behind the notes (struct fg_jit60:
 * bias_us and lift_us are words of the 60 Hz runtime only); with it off it reads nothing. It writes lift_us, bias_us, top[0] and top[1] of struct fg_jit and no
 * other word, with the writer and the checks of fg_jit_hurry, and only a value that differs from the one just read. A write that is lost (the runtime
 * reads, changes and writes bias_us and top[] itself with every frame) leaves the runtime's own value, which is today's: the next look writes again. */
static struct fg_steady     g_steady;
static struct fg_steady_cmp g_steady_cmp;
static struct { uint32_t writes[4], bad, lifted, acts[4], last_act, last_play_s, missed, missed_all; unsigned long at; } g_steady_io;
static struct { uint32_t in, held, ms, moved_frames, set; unsigned long at; } g_lag_try;     /* set: the three keys as the minutes were counted for */
static uint64_t     g_steady_buf;       /* where the runtime's buffer was at the last look: for the one write when the daemon is told to leave */
static volatile int g_lag_term;         /* SIGTERM came while lift_us was in the game (vt_bridge_lag_term) */
#define LAG_CALM_MS 600000u

static void fg_steady_reset(void) {     /* another game */
    memset(&g_steady, 0, sizeof(g_steady));
    memset(&g_steady_cmp, 0, sizeof(g_steady_cmp));
    memset(&g_steady_io, 0, sizeof(g_steady_io));
    memset(&g_lag_try, 0, sizeof(g_lag_try));
    g_steady_buf = 0ull;
}
/* Smooth 2x on the 60 Hz runtime with the copies in use and the delay control on, and nobody set the wait by hand. */
static int fg_steady_can(const struct vt_state *st) {
    const struct vt_config *c = &st->cfg;
    return st->game_attached && st->xom_fg_active && fg_pace_acts(st) && c->fg && c->fg_mode == 1u && c->reflex && c->fg_best && !c->fg_follow &&
           g_fg_copy.live == 4u && !st->hz120_active;
}
#define FG_STEADY_MISSES 5u      /* writes in a row that did not go in before the rule gives up for this game; looks are 100 ms apart */
/* One word of the four. 0 = written. */
static int fg_steady_put(uint64_t fg_buf_va, const struct fg_jit *j, size_t off, uint32_t v, uint32_t which) {
    const uint64_t va = fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF + off;
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    if (off != FG_JIT60_OFF + offsetof(struct fg_jit60, lift_us) && off != FG_JIT60_OFF + offsetof(struct fg_jit60, bias_us) && off != offsetof(struct fg_jit, top) &&
        off != offsetof(struct fg_jit, top) + 4u)
        return -1;
    const int back = off == FG_JIT60_OFF + offsetof(struct fg_jit60, lift_us) && !v;    /* lift_us back to 0: also with the delay control off, or it stays alone */
    if (!g_fg_only60 || !g_st.xom_fg_active || !g_st.xom_mode || g_fg_old || !wr || (!back && (!g_st.cfg.reflex || j->fails)) || g_steady_io.bad || xom_range_is_forbidden(va, 4u))
        return -1;
    if (wr((uint32_t)g_st.game_pid, va, (const uint8_t *)&v, 4u) != 0) {
        g_steady_io.missed_all++;
        if (++g_steady_io.missed < FG_STEADY_MISSES) {  /* the runtime writes top[] and bias_us itself: a write that does not read back the same once is a race (29-12, 16:17: rc 3) */
            if (g_io.log_fn) g_io.log_fn("INFO", "steady: one write did not go in (word %u, %u in a row, %u in all): asked again at the next look", which, g_steady_io.missed, g_steady_io.missed_all);
            return -1;
        }
        g_steady_io.bad = 1u;           /* refused is refused */
        if (g_io.log_fn) g_io.log_fn("WARN", "steady: the runtime's notes cannot be written, so nothing of it in this game");
        return -1;
    }
    g_steady_io.missed = 0u;
    g_steady_io.writes[which & 3u]++;
    return 0;
}
/* The mark of the three rules of the lag (lag_steady, lag_soft, lag_stay), as fps_gate has its own: on the disk before ten minutes of play have gone well. */
static void lag_back(void) {
    struct vt_config *c = &g_st.cfg;
    c->lag_steady = c->lag_soft = c->lag_stay = c->lag_mark = c->lag_ok = 0u;
    g_lag_fell = 1u;
    g_cfg_save_dirty = 1;
    g_cfg_save_due_ms = now_ms();
    if (g_io.log_fn) g_io.log_fn("WARN", "lag: the last game with a new rule of the lag did not end well: lag_steady, lag_soft and lag_stay are 0 again");
}
static void lag_gate(unsigned long now) {
    struct vt_config *c = &g_st.cfg;
    const uint32_t pid = g_st.game_pid ? (uint32_t)g_st.game_pid : 1u, dt = g_lag_try.at && now > g_lag_try.at && now - g_lag_try.at < 2000u ? (uint32_t)(now - g_lag_try.at) : 0u;
    if (!c->lag_steady && !c->lag_soft && !c->lag_stay) {
        if ((c->lag_mark && g_lag_try.in) || c->lag_ok) { c->lag_mark = c->lag_ok = 0u; g_cfg_save_dirty = 1; g_cfg_save_due_ms = now + 500u; }   /* he switched them off himself */
        g_lag_try.in = 0u;
        return;
    }
    g_lag_try.at = now;
    if (g_lag_try.in) {
        const uint32_t set = c->lag_steady | c->lag_soft << 8 | c->lag_stay << 16;
        if (set != g_lag_try.set) { g_lag_try.set = set; g_lag_try.ms = 0u; }      /* another value in the middle of its game: its ten minutes begin anew (review of 29-12) */
        if (g_fg_guard.play_ms != g_lag_try.moved_frames) g_lag_try.ms += dt;      /* good play with the copies in use */
        g_lag_try.moved_frames = g_fg_guard.play_ms;
        if (c->lag_mark && g_lag_try.ms >= LAG_CALM_MS) {
            c->lag_mark = 0u; c->lag_ok = 1u; g_cfg_save_dirty = 1; g_cfg_save_due_ms = now + 500u;     /* and they are not new any more: no mark in the games to come */
            if (g_io.log_fn) g_io.log_fn("NOTE", "lag: ten minutes of play with the new rules of the lag: the mark leaves the disk");
        }
        return;
    }
    if (g_lag_try.held) return;
    if (c->lag_ok && !c->lag_mark) {    /* as they are set they came through their ten minutes in an earlier game: nothing is on trial, so nothing is marked, and a
                                         * game that ends badly for a reason of its own does not take them away (29-12: "the final version, without trials") */
        g_lag_try.in = 1u;
        g_lag_try.set = c->lag_steady | c->lag_soft << 8 | c->lag_stay << 16;
        g_lag_try.ms = LAG_CALM_MS;
        g_lag_try.moved_frames = g_fg_guard.play_ms;
        if (g_io.log_fn) g_io.log_fn("NOTE", "lag: steady=%u soft=%u stay=%u in game %u, proven before: no mark", c->lag_steady, c->lag_soft, c->lag_stay, pid);
        return;
    }
    c->lag_mark = pid;
    if (fg_save("the mark of the lag") != 0) {
        c->lag_mark = 0u;
        g_lag_try.held = 1u;            /* nothing of them in this game: fg_steady_sample asks */
        return;
    }
    g_lag_try.in = 1u;
    g_lag_try.set = c->lag_steady | c->lag_soft << 8 | c->lag_stay << 16;
    g_lag_try.ms = 0u;
    g_lag_try.moved_frames = g_fg_guard.play_ms;
    if (g_io.log_fn) g_io.log_fn("NOTE", "lag: steady=%u soft=%u stay=%u are new in game %u; the mark is on the disk", c->lag_steady, c->lag_soft, c->lag_stay, pid);
}
/* May a rule of the lag act in this game? Not before its mark is on the disk. For the other two as well. */
static int lag_may(void) { return g_lag_try.in && !g_lag_try.held; }

static void fg_steady_result(const char *why) {
    const struct fg_steady_side *a = &g_steady_cmp.side[1], *b = &g_steady_cmp.side[0];
    if (!g_io.log_fn || !a->n || !b->n) return;
    g_io.log_fn("NOTE", "steady: %s %u pairs | with it: lag %u.%u ms (median %u), %u jumps, %u stretches, %u late, %u repeats, %u.%02u real frames a second in %u s | "
                "without: lag %u.%u ms (median %u), %u jumps, %u stretches, %u late, %u repeats, %u.%02u in %u s", why, fg_steady_pairs(&g_steady_cmp),
                (uint32_t)(a->lag_sum / a->n) / 1000u, (uint32_t)(a->lag_sum / a->n) % 1000u / 100u, fg_steady_median(a) / 1000u, a->jumps, a->fills, a->late, a->reps,
                a->ms ? (uint32_t)((uint64_t)a->frames * 1000u / a->ms) : 0u, a->ms ? (uint32_t)((uint64_t)a->frames * 100000u / a->ms % 100u) : 0u, a->ms / 1000u,
                (uint32_t)(b->lag_sum / b->n) / 1000u, (uint32_t)(b->lag_sum / b->n) % 1000u / 100u, fg_steady_median(b) / 1000u, b->jumps, b->fills, b->late, b->reps,
                b->ms ? (uint32_t)((uint64_t)b->frames * 1000u / b->ms) : 0u, b->ms ? (uint32_t)((uint64_t)b->frames * 100000u / b->ms % 100u) : 0u, b->ms / 1000u);
}
/* From sample_fg_jit, about twice a second: the mark of the three rules, and the one word that would stay when the key is switched off in the middle of a game.
 * Not one read. The rule itself looks in fg_steady_poll. */
static void fg_steady_sample(const struct fg_rt_ctx *c, const struct fg_jit *j) {
    const struct vt_config *cfg = &g_st.cfg;
    if (!g_fg_only60 || g_fg_old || !g_st.xom_mode || !g_io.read_mem)      /* another runtime: those words are not there */
        return;
    if (cfg->lag_steady || cfg->lag_soft || cfg->lag_stay || g_lag_try.in)
        lag_gate(now_ms());
    if (!cfg->lag_steady || !lag_may()) {
        if (g_steady_io.lifted && fg_steady_put(c->fg_buf_va, j, FG_JIT60_OFF + offsetof(struct fg_jit60, lift_us), 0u, 0u) == 0) {
            g_steady_io.lifted = 0u;
            if (g_io.log_fn) g_io.log_fn("NOTE", "steady: switched off, lift_us is 0 again (pad ix %u)", j->ix);
        } else if (g_steady_io.bad) {
            g_steady_io.lifted = 0u;    /* refused is refused: nothing of it can be written in this game */
        }                               /* else: asked again at the next sample, half a second later */
        g_steady_io.at = 0;
    }
}
/* From the loop of the page, which comes round every 12 to 50 ms: a look every 100 ms while the key is on, with reads of its own as fg_keep_poll has
 * them (the runtime's context, then its notes and the 24 bytes behind them in one piece). With the key off: nothing. */
static void fg_steady_poll(unsigned long now) {
    static const char *const acts[4] = { "", "one step looser", "one step tighter", "OFF for the rest of this game" };
    const struct vt_config *cfg = &g_st.cfg;
    struct fg_steady *s = &g_steady;
    struct fg_steady_par par = FG_STEADY_PAR;
    struct fg_steady_in in;
    struct fg_rt_ctx x;
    struct { struct fg_jit j; struct fg_jit60 t; } n;
    const struct fg_jit *j = &n.j;
    const uint64_t at = g_st.game_base + vt_profile_get()->fg_rt_ctx_rva;
    uint32_t ms, v, i, act;
    int32_t b;
    _Static_assert(offsetof(__typeof__(n), t) == FG_JIT60_OFF, "the notes and the words behind them in one read");
    if (!cfg->lag_steady || !lag_may() || !g_st.game_attached || !g_st.xom_fg_active || !g_fg_only60 || g_fg_old || !g_st.xom_mode || !g_io.read_mem)
        return;
    if (g_steady_io.at && now < g_steady_io.at)         /* the clock was set back */
        g_steady_io.at = now;
    ms = g_steady_io.at ? (uint32_t)(now - g_steady_io.at) : 0u;
    if (g_steady_io.at && ms < FG_STEADY_LOOK_MS)
        return;
    g_steady_io.at = now ? now : 1u;
    memset(&x, 0, sizeof(x));                           /* a game that is closing reads "fine" for a while without a byte copied */
    memset(&n, 0, sizeof(n));
    if (xom_range_is_forbidden(at, sizeof(x)) || g_io.read_mem((uint32_t)g_st.game_pid, at, (uint8_t *)&x, sizeof(x)) != 0 || !x.fg_buf_va ||
        !(x.reg_state & FG_BUFFER_REGISTERED) || xom_range_is_forbidden(x.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, sizeof(n)) ||
        g_io.read_mem((uint32_t)g_st.game_pid, x.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, (uint8_t *)&n, sizeof(n)) != 0)
        return;
    g_steady_buf = x.fg_buf_va;
    in.can = (uint32_t)fg_steady_can(&g_st);
    in.shown = (uint32_t)x.flip_st_raw[0];
    in.shown_us = (uint32_t)x.flip_st_raw[1];
    act = cfg->lag_steady == 1u || g_steady_cmp.on;
    if (cfg->lag_steady == 2u)                          /* measuring: one level, and the pairs judge (below) */
        par.bad = par.ups_most = 0u;
    fg_steady_look(s, j, &in, ms ? ms : 1u, act, &par);
    if (s->act) {                                       /* every action of the guard: one line, and counted */
        g_steady_io.acts[s->act & 3u]++;
        g_steady_io.last_act = s->act;
        g_steady_io.last_play_s = s->play_ms / 1000u;
        if (g_io.log_fn)
            g_io.log_fn("NOTE", "steady: guard: %s after %u s of play at 30 with it (level %u of 0..%u, %u late or repeated images so far, pad ix %u)",
                        acts[s->act & 3u], s->play_ms / 1000u, s->level, FG_STEADY_LEVELS - 1u, s->bads, j->ix);
    }
    if (cfg->lag_steady == 2u && fg_steady_turn(&g_steady_cmp, s, j, ms ? ms : 1u)) {
        if (g_io.log_fn) g_io.log_fn("NOTE", "steady: turn %u %s at ix %u", g_steady_cmp.turn, g_steady_cmp.on ? "on" : "off", j->ix);
        if (!g_steady_cmp.on && fg_steady_pairs(&g_steady_cmp) % 3u == 0u)
            fg_steady_result("after");
        if (g_io.log_flush)
            g_io.log_flush();                           /* so that the trace can be cut there afterwards */
        if (!g_steady_cmp.on && fg_steady_worse(&g_steady_cmp)) {      /* a pair is complete, and with the rule it is clearly worse */
            s->off = 1u;
            g_steady_io.acts[FG_STEADY_ACT_OFF]++;
            g_steady_io.last_act = FG_STEADY_ACT_OFF;
            g_steady_io.last_play_s = s->play_ms / 1000u;
            if (g_io.log_fn)
                g_io.log_fn("NOTE", "steady: guard: OFF for the rest of this game by the pairs: %u.%02u late or repeated images a minute with it, %u.%02u without, in %u pairs (pad ix %u)",
                            fg_steady_rate(&g_steady_cmp.side[1]) / 100u, fg_steady_rate(&g_steady_cmp.side[1]) % 100u, fg_steady_rate(&g_steady_cmp.side[0]) / 100u,
                            fg_steady_rate(&g_steady_cmp.side[0]) % 100u, fg_steady_pairs(&g_steady_cmp), j->ix);
            fg_steady_result("at the end,");
        }
        fg_steady_look(s, j, &in, 1u, g_steady_cmp.on, &par);     /* the new turn from this very look on */
    }
    if (fg_steady_w_lift(s, &n.t, &v) && fg_steady_put(x.fg_buf_va, j, FG_JIT60_OFF + offsetof(struct fg_jit60, lift_us), v, 0u) == 0)
        g_steady_io.lifted = v != 0u;
    if (fg_steady_w_bias(s, &n.t, &b))
        (void)fg_steady_put(x.fg_buf_va, j, FG_JIT60_OFF + offsetof(struct fg_jit60, bias_us), (uint32_t)b, 1u);
    if (fg_steady_w_top(s, j, 0u, &v) || fg_steady_w_top(s, j, 1u, &v)) {
        /* The runtime writes top[] itself with every frame, and the writes above took their time: what it has learnt since the look (a hitch: up to 13 ms) must
         * not be written over with the floor. So the two words once more, right before they are written, and only one that is still low gets the floor.
         * 8 bytes inside the notes, and only in a look that writes (about one a second). Not read: not written, the next look tries again. */
        const uint64_t tv = x.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF + offsetof(struct fg_jit, top);
        if (xom_range_is_forbidden(tv, sizeof(n.j.top)) || g_io.read_mem((uint32_t)g_st.game_pid, tv, (uint8_t *)n.j.top, sizeof(n.j.top)) != 0)
            return;
        for (i = 0u; i < 2u; i++)
            if (fg_steady_w_top(s, j, i, &v))
                (void)fg_steady_put(x.fg_buf_va, j, offsetof(struct fg_jit, top) + 4u * i, v, 2u + i);
    }
}

/* Another daemon takes over: its lock_instance sends SIGTERM and waits a second. lift_us alone in the game (no limit on bias_us, no floor) gave 60 to 110 % more
 * stretches than 1.1 in the replay, and 1.1 does not know the word. So this one takes it back before it leaves. vt_bridge_lag_holds and vt_bridge_lag_term are
 * all the signal handler does; the write is made by vt_bridge_poll. bias_us and top[] are the runtime's own again within frames, retry runs out in 12 s. */
int vt_bridge_lag_holds(void) { return g_steady_io.lifted != 0u; }
void vt_bridge_lag_term(void) { g_lag_term = 1; }
int vt_bridge_lag_bye(void) {
    const uint64_t va = g_steady_buf + FG_SCRATCH_OFF + FG_JIT_OFF + FG_JIT60_OFF + offsetof(struct fg_jit60, lift_us);
    const uint32_t zero = 0u;
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    if (!g_steady_io.lifted)
        return 0;
    if (!g_steady_buf || !g_st.game_attached || !g_st.xom_fg_active || !g_fg_only60 || g_fg_old || !g_st.xom_mode || !wr || g_steady_io.bad || xom_range_is_forbidden(va, 4u) ||
        wr((uint32_t)g_st.game_pid, va, (const uint8_t *)&zero, 4u) != 0) {
        if (g_io.log_fn) g_io.log_fn("WARN", "steady: the daemon is leaving and lift_us could not be taken back: close the game before the next play");
        return -1;
    }
    g_steady_io.lifted = 0u;
    g_steady_io.writes[0]++;
    if (g_io.log_fn) g_io.log_fn("NOTE", "steady: the daemon is leaving: lift_us is 0 again");
    return 1;
}

/* /api/status: the members that go into "lag". soft and stay are written by fg_keep_bridge.h and fg_stay_bridge.h. */
static int lag_rules_json(char *buf, size_t cap) {
    const struct vt_config *c = &g_st.cfg;
    const struct fg_steady *s = &g_steady;
    const struct fg_steady_side *a = &g_steady_cmp.side[1], *b = &g_steady_cmp.side[0];
    char soft[768], stay[384];
    int n = fg_soft_json(soft, sizeof(soft));
    if (n <= 0 || n >= (int)sizeof(soft)) snprintf(soft, sizeof(soft), "null");
    n = fg_stay_json(stay, sizeof(stay));
    if (n <= 0 || n >= (int)sizeof(stay)) snprintf(stay, sizeof(stay), "null");
    return snprintf(buf, cap, "\"steady\":{\"set\":%u,\"in\":%u,\"acting\":%u,\"level\":%u,\"off\":%u,\"play_s\":%u,\"bad\":%u,\"looser\":%u,\"tighter\":%u,\"offs\":%u,\"last\":[%u,%u],"
                    "\"writes\":[%u,%u,%u,%u],\"refused\":%u,\"turn\":%u,\"on\":%u,\"pairs\":%u,"
                    "\"with\":{\"s\":%u,\"lag_us\":%u,\"median_us\":%u,\"jumps\":%u,\"stretches\":%u,\"late\":%u,\"repeats\":%u,\"frames\":%u,\"bad_min_x100\":%u},"
                    "\"without\":{\"s\":%u,\"lag_us\":%u,\"median_us\":%u,\"jumps\":%u,\"stretches\":%u,\"late\":%u,\"repeats\":%u,\"frames\":%u,\"bad_min_x100\":%u}},\"soft\":%s,\"stay\":%s,\"mark\":%u,\"fell\":%u",
                    c->lag_steady, s->in, s->lift != 0u, s->level, s->off, s->play_ms / 1000u, s->bads, g_steady_io.acts[FG_STEADY_ACT_LOOSER], g_steady_io.acts[FG_STEADY_ACT_TIGHTER],
                    g_steady_io.acts[FG_STEADY_ACT_OFF], g_steady_io.last_act, g_steady_io.last_play_s,
                    g_steady_io.writes[0], g_steady_io.writes[1], g_steady_io.writes[2], g_steady_io.writes[3], g_steady_io.bad, g_steady_cmp.turn, g_steady_cmp.on, fg_steady_pairs(&g_steady_cmp),
                    a->ms / 1000u, a->n ? (uint32_t)(a->lag_sum / a->n) : 0u, fg_steady_median(a), a->jumps, a->fills, a->late, a->reps, a->frames, fg_steady_rate(a),
                    b->ms / 1000u, b->n ? (uint32_t)(b->lag_sum / b->n) : 0u, fg_steady_median(b), b->jumps, b->fills, b->late, b->reps, b->frames, fg_steady_rate(b), soft, stay, c->lag_mark, g_lag_fell);
}
