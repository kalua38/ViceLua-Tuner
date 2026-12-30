/* fg_keep_bridge.h -- the part of vt_bridge.c that looks at the game for fg_keep.h and gives it the limit. Included there once.
 *
 * It reads the two pieces that fg_trace.h and sample_fg_jit read as well (the runtime's own context and its notes), at the same places and with the same
 * checks, and writes one byte of the control words, as fg_follow= does. */
static struct fg_keep g_fg_keep;
static uint32_t       g_fg_keep_near = 0u;      /* the game is slow: every 100 ms */
static uint32_t       g_fg_keep_sent = 0u;      /* the byte as the game got it last */
static unsigned long  g_fg_keep_at = 0, g_fg_keep_told = 0;

/* Only in the queue of our own: in 48 a pass is held now and then (some 100 repeated images per minute), and there it was never measured. */
static int fg_keep_can(const struct vt_state *st) {
    const struct vt_config *c = &st->cfg;
    return st->game_attached && st->xom_fg_active && fg_pace_acts(st) && c->fg_best && c->fg && c->reflex && c->fg_tune && !c->fg_follow && g_fg_qt.on && g_fg_qt.phase == FG_QT_IN;
}
/* The byte that should be at work now, 0 = none. */
static uint32_t fg_keep_now(const struct vt_state *st) { return fg_keep_can(st) ? g_fg_keep.byte : 0u; }
/* For the trace and the recording, in the place of the ms of fg_follow=: 8 while the limit is moved, whatever it is just then. */
static uint32_t fg_keep_said(void) { return g_fg_keep_sent ? 8u : 0u; }

static void fg_keep_reset(void) {               /* another game */
    memset(&g_fg_keep, 0, sizeof(g_fg_keep));
    g_fg_keep_near = g_fg_keep_sent = 0u;
    g_fg_keep_at = g_fg_keep_told = 0;
}
static void fg_keep_row(uint32_t mean, unsigned long now) {
    const struct fg_keep *k = &g_fg_keep;
    char b[256];
    if (!rec_on())
        return;
    snprintf(b, sizeof(b), "{\"what\":\"keep\",\"state\":1,\"with\":1,\"byte\":%u,\"wants\":%u,\"hold\":%u,\"early_us\":%d,\"mean_us\":%u,\"outs\":%u}",
             g_fg_keep_sent, k->byte, k->hold, k->early, mean, k->outs);
    rec_text(FR_T_TEXT, b, now);
}

/* lag_soft=: one line for every turn, every brake and every pair. Nothing is read or written for it. */
static uint32_t fg_soft_ms(const struct fg_soft_arm *a, int line) { return a->lag_n ? (uint32_t)((line ? a->line : a->lag) / a->lag_n) : 0u; }
static uint32_t fg_soft_fps(const struct fg_soft_arm *a) { return a->ms ? (uint32_t)((uint64_t)a->frames * 1000000u / a->ms) : 0u; }      /* in thousandths */
static void fg_soft_say(const struct fg_jit *j) {
    struct fg_soft *s = &g_fg_keep.s;
    const struct fg_soft_arm *a = s->sum;
    const uint32_t say = s->say;
    s->say = 0u;
    if (!g_io.log_fn)
        return;
    if (say & 2u)
        g_io.log_fn(s->gone ? "WARN" : "INFO", "soft: %s at ix %u, line %d us: %s (%u of %u)", s->why == 1u ? "the line was short" : "late frames", j->ix,
                    g_fg_keep.early, s->gone ? "the rule of 1.1 until the next game" : "the rule of 1.1 for 60 s of heavy play",
                    s->backs, FG_SOFT_BACKS + 1u);
    if (say & 4u)
        g_io.log_fn("INFO", "soft: %u pairs. soft: lag %u.%u ms, line %u.%u ms, %u.%03u real frames a second, %u late, %u repeated; rule of 1.1: lag %u.%u ms, line %u.%u ms, %u.%03u, %u late, %u repeated",
                    s->pairs, fg_soft_ms(&a[1], 0) / 1000u, fg_soft_ms(&a[1], 0) % 1000u / 100u, fg_soft_ms(&a[1], 1) / 1000u, fg_soft_ms(&a[1], 1) % 1000u / 100u, fg_soft_fps(&a[1]) / 1000u, fg_soft_fps(&a[1]) % 1000u, a[1].late, a[1].reps,
                    fg_soft_ms(&a[0], 0) / 1000u, fg_soft_ms(&a[0], 0) % 1000u / 100u, fg_soft_ms(&a[0], 1) / 1000u, fg_soft_ms(&a[0], 1) % 1000u / 100u, fg_soft_fps(&a[0]) / 1000u, fg_soft_fps(&a[0]) % 1000u, a[0].late, a[0].reps);
    if (say & 1u) {
        g_io.log_fn("INFO", "soft: turn %u %s at ix %u", s->turn, fg_soft_turn(s->turn) ? "on" : "off", j->ix);
        if (g_io.log_flush)
            g_io.log_flush();                   /* so that the trace can be cut there afterwards */
    }
}
/* /api/status, "lag", "soft". */
int fg_soft_json(char *b, size_t cap) {
    const struct fg_keep *k = &g_fg_keep;
    const struct fg_soft *s = &k->s;
    const struct fg_soft_arm *a = s->sum;
    const uint32_t key = g_st.cfg.lag_soft;
    return snprintf(b, cap, "{\"key\":%u,\"state\":\"%s\",\"aim_us\":%d,\"backs\":%u,\"backs_most\":%u,\"back_ms\":%u,\"why\":%u,\"gone\":%u,\"turn\":%u,\"pairs\":%u,"
                    "\"on\":{\"lag_us\":%u,\"line_us\":%u,\"fps_milli\":%u,\"late\":%u,\"reps\":%u,\"ms\":%u},\"off\":{\"lag_us\":%u,\"line_us\":%u,\"fps_milli\":%u,\"late\":%u,\"reps\":%u,\"ms\":%u},"
                    "\"lag_diff_us\":%d}", key, !key ? "off" : s->gone ? "gone" : s->back_ms ? "back" : fg_soft_acts(k) ? "on" : "turn_off", FG_SOFT_AIM_US, s->backs, FG_SOFT_BACKS + 1u,
                    s->back_ms, s->why, s->gone, s->turn, s->pairs, fg_soft_ms(&a[1], 0), fg_soft_ms(&a[1], 1), fg_soft_fps(&a[1]), a[1].late, a[1].reps, a[1].ms,
                    fg_soft_ms(&a[0], 0), fg_soft_ms(&a[0], 1), fg_soft_fps(&a[0]), a[0].late, a[0].reps, a[0].ms, s->pairs ? (int)(s->d / (int64_t)s->pairs) : 0);
}

/* From the loop of the page, which comes round every 12 to 50 ms. */
static void fg_keep_poll(unsigned long now) {
    struct fg_keep *k = &g_fg_keep;
    struct fg_rt_ctx x;
    struct fg_jit j;
    struct fg_keep_in in;
    const uint64_t at = g_st.game_base + vt_profile_get()->fg_rt_ctx_rva;
    uint32_t ms = g_fg_keep_at && now > g_fg_keep_at ? (uint32_t)(now - g_fg_keep_at) : 0u;
    if (!fg_keep_can(&g_st) || !g_io.read_mem) {
        if (g_fg_keep_sent)
            push_fg_ctrl_to_game(&g_st);
        k->hold = k->lim = k->byte = k->seen = g_fg_keep_near = 0u;
        g_fg_keep_at = 0;
        return;
    }
    if (g_fg_keep_at && now < g_fg_keep_at)     /* the clock was set back */
        g_fg_keep_at = now;
    if (g_fg_keep_at && ms < (g_fg_keep_near ? FG_KEEP_LOOK_MS : 5u * FG_KEEP_LOOK_MS))
        return;
    g_fg_keep_at = now ? now : 1u;
    memset(&x, 0, sizeof(x));                   /* a game that is closing reads "fine" for a while without a byte copied */
    memset(&j, 0, sizeof(j));
    memset(&in, 0, sizeof(in));
    if (!xom_range_is_forbidden(at, sizeof(x)) && g_io.read_mem((uint32_t)g_st.game_pid, at, (uint8_t *)&x, sizeof(x)) == 0 && x.fg_buf_va &&
        (x.reg_state & FG_BUFFER_REGISTERED) && !xom_range_is_forbidden(x.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, sizeof(j)) &&
        g_io.read_mem((uint32_t)g_st.game_pid, x.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, (uint8_t *)&j, sizeof(j)) == 0)
        in.can = 1u;
    in.shown = (uint32_t)x.flip_st_raw[0];
    in.shown_us = (uint32_t)x.flip_st_raw[1];
    g_fg_keep_near = in.can && j.lock && j.mean_us >= FG_KEEP_NEAR_US;
    k->soft = lag_may() ? g_st.cfg.lag_soft : 0u;       /* not before the mark of the three rules is on the disk (fg_steady_bridge.h) */
    fg_keep_look(k, &j, &in, ms ? ms : 1u);
    if (k->s.say)
        fg_soft_say(&j);
    if (fg_keep_now(&g_st) != g_fg_keep_sent)
        push_fg_ctrl_to_game(&g_st);
    if (g_fg_keep_near && (now < g_fg_keep_told || now - g_fg_keep_told >= 1000u)) {
        g_fg_keep_told = now;
        fg_keep_row(j.mean_us, now);
    }
}

/* /api/status, "keep": for the line under "Retraso del mando". */
int vt_bridge_keep_json(char *buf, size_t cap) {
    const struct vt_config *c = &g_st.cfg;
    char say[120] = "";
    if (c->fg_best && c->fg_tune && c->reflex && c->fg && c->fg_queue && !c->fg_follow && fg_pace_acts(&g_st))
        snprintf(say, sizeof(say), "In heavy areas input responds %d ms earlier: verified and active.", (-FG_KEEP_LAG_US + 500) / 1000);
    return snprintf(buf, cap, "{\"state\":%u,\"trial\":0,\"good_s\":60,\"fell\":0,\"byte\":%u,\"early_us\":%d,\"pairs\":%u,\"cost_us\":%d,\"lag_us\":%d,\"outs\":%u,\"say\":\"%s\"}", say[0] ? 1u : 0u,
                    g_fg_keep_sent, g_fg_keep.early, FG_KEEP_PAIRS, FG_KEEP_COST_US, FG_KEEP_LAG_US, g_fg_keep.outs, say);
}
