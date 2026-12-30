/* test_fg_final.h -- the final version: everything that was proven is there from the start, without a trial and without a notice, with his own file, an empty one, one with
 * a trial that was never finished, and none. Then what a fall takes away, who hears of it and how it comes back; and consoles that get none of it. Included by
 * test_fg_daemon.h. */
extern int vt_bridge_best_json(char *buf, size_t cap);
extern int vt_bridge_test_colours;
static void test_fg_end_rules(void) {
    struct fg_guard g;
    struct vt_config c;
    uint32_t i;
    memset(&g, 0, sizeof(g));
    assert(fg_end_how(&g, 0u) == FG_END_CLOSED);        /* nothing of ours was in it */
    g.heap = 1u; assert(fg_end_how(&g, 0u) == FG_END_ODD);
    g.touched = 1u; assert(fg_end_how(&g, 0u) == FG_END_FELL);
    for (i = 1u; i <= 10u; i++) fg_end_see(&g, 500u, 0, 1000u + i * 30u);   /* a menu */
    assert(fg_end_how(&g, 1200u) == FG_END_CLOSED && fg_end_how(&g, 3500u) == FG_END_ODD);
    for (i = 0u; i < 8u; i++) fg_end_see(&g, 500u, 0, 1300u);               /* and then silence: the home screen, or it hangs */
    assert(fg_end_how(&g, 100u) == FG_END_ODD);
    fg_end_see(&g, 500u, 1, 1400u); assert(fg_end_how(&g, 100u) == FG_END_FELL);
    vt_config_defaults(&c);
    /* one bad end is only counted, whichever it was; a good one begins anew; the second in a row switches it off */
    c.fg_run = 7u; assert(!fg_guard_end(&c, FG_END_ODD, 0u) && c.fg_odd == 1u && !c.fg_fell && c.fg_copy == 4u && !c.fg_run);
    c.fg_run = 7u; fg_guard_end(&c, FG_END_CLOSED, 0u); assert(!c.fg_odd && !c.fg_run);
    c.fg_run = 7u; fg_guard_end(&c, FG_END_FELL, 0u); assert(c.fg_odd == 1u && !c.fg_fell && c.fg_image);
    c.fg_run = 7u; fg_guard_end(&c, FG_END_ODD, 0u); assert(c.fg_fell == 1u && !c.fg_copy && !c.fg_image && !c.fg_odd);
    fg_best_on(&c); assert(c.fg_copy == 4u && c.fg_image && !c.fg_fell);
    /* with something newer on trial it is that one's doing, and counts nothing; not with a mark that was there before the game */
    for (i = 0u; i < 4u; i++) {
        vt_config_defaults(&c);
        c.fg_odd = 1u; c.fg_run = 7u;
        if (i == 0u) c.view_mark = 2u;
        if (i == 1u) c.gfx_start_mark = 1u;
        if (i == 2u) c.render_mark = 1u;
        if (i == 3u) c.low_auto = 1u;
        assert(fg_guard_end(&c, FG_END_FELL, 0u) == (i == 0u ? FG_NEW_VIEW : i == 1u ? FG_NEW_START : i == 2u ? FG_NEW_RENDER : FG_NEW_GFX) && c.fg_odd == 1u && !c.fg_fell && c.fg_copy == 4u);
        c.fg_run = 7u; c.fg_old = fg_new_marks(&c);
        assert(!fg_guard_end(&c, FG_END_FELL, 0u) && c.fg_fell == 1u);
    }
}
/* What a file is read as, and what is written. */
static const char FF_HALF[] = "cfg_rev=4\nxom_seen=1\nhz_seen=60\nfg_climb=0\nfg_image=0\nfg_image_mark=02,0,00,01\nfg_copy_mark=2,3,02,3,01,04,bfa6a05a\nfg_copy_good=40\nfg_copy_stop=3\n"
    "fg_keep_mark=2,0,0,1,0,0,0,0,0\nfg_tune_mark=002,1,020,0\nfg_tune=0\nfg_queue_mark=1,1,0,00,0\nfg_queue=0\nfg_pass_mark=1,0\nfg_ui_mark=1,0,0,1\nfg_ui=0\nfps=30\nres_pct=0\nrefresh_hz=60\nfg=1\n"
    "fg_mode=1\nreflex=1\nfg_copy=3\nfg_shaders=8\nfg_measure=1\n";
static void ff_is_best(const struct vt_config *c) {
    assert(c->fg == 1u && c->fg_mode == 1u && c->fg_copy == 4u && c->fg_image == 1u && c->fg_shaders == 7u && c->fg_queue == 1u && c->fg_ui == 1u && c->fg_tune == 1u && c->reflex == 1u);
    assert(!c->fg_run && !c->fg_fell && !c->fg_odd && !c->fg_queue_dead && !c->fg_measure && !c->fg_follow && !c->fg_even && !c->ask_record);
}
static void test_fg_files(void) {
    static const char *const bad[] = { "x", "0,2,0,0,0", "1,1,3,0", "0,0,0,0,0,0", "99999999999,0,0,0,0", "-1,0,0,0,0" };
    const char *const file[] = { EV_HIS, "", FF_HALF, NULL };
    struct vt_config c, d;
    char t[4096];
    uint32_t i;
    size_t n;
    for (i = 0u; i < 4u; i++) {
        ev_file(file[i]);
        ff_is_best(&fd_st->cfg);
        assert(vt_config_load(&d, fd_path) == 0);
        ff_is_best(&d);
        n = fd_get(t, sizeof(t) - 1u); t[n] = 0;
        assert(strstr(t, "cfg_rev=6\n") && strstr(t, "fg_run_mark=0,0,0,0,0\n") && !strstr(t, "_mark=4") && !strstr(t, "fg_copy_mark") && !strstr(t, "fg_shaders"));
    }
    /* his own choices hold from this version on */
    fd_post("fg_image", "0"); fd_post("fg_ui", "0");
    fd_daemon();
    assert(!fd_st->cfg.fg_image && !fd_st->cfg.fg_ui && fd_st->cfg.fg_copy == 4u && fd_st->cfg.fg_queue && fd_st->cfg.fg_shaders == 8u && !fd_st->cfg.fg_fell);
    for (i = 0u; i < sizeof(bad) / sizeof(bad[0]); i++) {       /* a damaged line: as after a fall */
        int k = snprintf(t, sizeof(t), "cfg_rev=5\nfg_run_mark=%s\nfg=1\nfg_copy=4\n", bad[i]);
        fd_put(t, (size_t)k);
        assert(vt_config_load(&c, fd_path) == 0 && c.fg_fell == 1u && !c.fg_run);
        fd_daemon();
        assert(!fd_st->cfg.fg_best);
    }
    /* the page cannot write it */
    assert(vt_config_set_kv(&fd_st->cfg, "fg_run_mark", "0,0,0,0,0") == 0 && fd_st->cfg.fg_fell == 1u);
}

/* Every notice of the TV with its second, from the start of ViceTuner. */
static unsigned long ff_t0;
static uint32_t ff_n;
static void ff_tell(const char *what) {
    printf("    %6.1f s  %s: ", (double)(vt_bridge_test_ms - ff_t0) / 1000.0, what);
    for (const char *p = fd_said; *p; p++) putchar(*p == '\n' ? '/' : *p);
    putchar('\n');
}
static void ff_ready(void) {
    char b[200];
    vt_bridge_ready_text("http://192.168.1.2:6160", b, sizeof(b));     /* as main() does it */
    fd_notice("%s", b);
    ff_tell("TV");
}
static void ff_new(const char *name) { printf("  %s\n", name); ff_t0 = vt_bridge_test_ms; fd_said_n = 0u; ff_n = 0u; ff_ready(); }
static void ff_play(uint32_t s) {
    for (; s; s--) {
        fq_play(1u);
        if (fd_said_n != ff_n + 1u) { ff_tell("TV"); ff_n = fd_said_n - 1u; }
    }
}
static double ff_at(unsigned long from) { return (double)(vt_bridge_test_ms - from) / 1000.0; }
static void test_fg_final_evenings(void) {
    static const char *const name[] = { "(a) his file of delivery 7", "(b) an empty file", "(c) a trial that was never finished", "(d) no file at all" };
    const char *const file[] = { EV_HIS, "", FF_HALF, NULL };
    const struct vt_config *c;
    unsigned long opened;
    uint32_t i, s, game, heavy = 0u;
    char j[1536];
    ev_begin();
    vt_bridge_test_colours = 0;                         /* as it is sent */
    for (i = 0u; i < 4u; i++) {
        ev_file(file[i]);
        c = vt_bridge_config();
        ff_new(name[i]);
        for (game = 0u; game < 2u; game++) {
            uint32_t copies = 0u, queue = 0u, image = 0u, masks = 0u;
            ev_open();
            assert(fd_ran60 && c->fg_run == fd_pid);
            opened = vt_bridge_test_ms;
            for (s = 0u; s < 3000u && !ev_all(c); s++) {
                fq_frames(3u);
                if (!copies && g_fg_live_is(4u)) copies = (uint32_t)(vt_bridge_test_ms - opened);
                if (!queue && FQ_LANE->queue) queue = (uint32_t)(vt_bridge_test_ms - opened);
                if (!image && im_open() == 7u) image = (uint32_t)(vt_bridge_test_ms - opened);
                if (!masks && ub_words() == 54u) masks = (uint32_t)(vt_bridge_test_ms - opened);
            }
            assert(ev_all(c));
            printf("    game %u: the copies %.1f s after frame generation went in, the new image %.1f s, the masks %.1f s, the queue 2f %.1f s\n", game + 1u, copies / 1000.0, image / 1000.0, masks / 1000.0,
                   queue / 1000.0);
            assert(ff_at(opened) < 30.0);
            ev_heavy = 1u;
            for (s = 0u; s < 400u; s++) {
                ff_play(1u);
                heavy += fd_pace() != 50u;
                assert(ev_all(c) && c->fg_run == fd_pid);
                if (s == 200u) { fq_passes = 3u; } else if (s == 210u) { assert(fd_kit->tail); fq_passes = 2u; }      /* Focus, without a trial of its own */
            }
            ev_heavy = 0u; kb_on = 0u; fq_after = NULL; fq_after_with = NULL;
            assert(fd_said_n == 1u && fd_json("\"trial\":0") && fd_json("\"say\":\"Active.\""));
            assert(vt_bridge_trials_json(j, sizeof(j)) > 0 && strstr(j, "\"next\":[]") && vt_bridge_best_json(j, sizeof(j)) > 0 && strstr(j, "{\"on\":1,\"set\":31,\"here\":1,\"fell\":0,\"odd\":0,") && FQ_LANE->clocks == 1u && !c->fg_measure);
            assert(vt_bridge_rec_json(j, sizeof(j)) > 0 && strstr(j, "\"on\":0"));
            { uint32_t st = 0u; assert(vt_bridge_best_json(j, sizeof(j)) > 0 && sscanf(strstr(j, "\"steady_s\":"), "\"steady_s\":%u", &st) == 1 && st >= 350u); }     /* what the view waits for */
            ev_close();
            assert(!c->fg_run && !c->fg_fell && !c->fg_odd && fd_said_n == 1u);
        }
    }
    assert(heavy > 20u);                                /* the short line worked in the heavy places */
    ev_end();
    vt_bridge_test_colours = 1;
}

/* 28-12-2026, 23:14: the driver lay beside the forbidden zone, so its table of queues was not found in that game: said once on the TV and on the page, and gone with the next game */
static void test_fg_final_lane(void) {
    const struct vt_config *c;
    uint32_t game;
    char b[512];
    ev_begin();
    vt_bridge_test_colours = 0;
    ev_file(EV_HIS);
    c = vt_bridge_config();
    ff_new("the fast queue is not found in one game, and is there in the next one");
    for (game = 0u; game < 2u; game++) {
        const uint32_t was = fd_said_n;
        ev_open();
        if (!game) vt_bridge_test_agc[0] = vt_bridge_test_agc[1] = 0ull;
        ff_play(150u);
        assert(vt_bridge_best_json(b, sizeof(b)) > 0 && strstr(b, "{\"on\":1,") && c->fg_queue && !c->fg_fell);
        assert(fd_said_n == was + !game && !!strstr(b, "Fast GPU queue did not engage this session") == !game && !!strstr(b, "All enhancements active.") == !!game);
        if (!game) assert(!strcmp(fd_said, "ViceLua Tuner. Fast GPU queue did not engage this time.\nClose and reopen the game."));
        ev_close();
        assert(!c->fg_fell && !c->fg_odd && vt_bridge_best_json(b, sizeof(b)) > 0 && !strstr(b, "Fast GPU queue"));
    }
    ev_end();
    vt_bridge_test_colours = 1;
}

/* 29-12-2026, 18:04: the same again (SubmitAcb 0x800386a10, code 0x800384000..0x800390000). Now such a game asks the queue without the table: from the memory
 * map alone, not one read more, no word on the TV, and the ten words decide. A driver that lies elsewhere and shows no table is another matter and stays as it was. */
static uint64_t ff_lib_at;
static uint8_t  ff_far[0x4000];                         /* the data of a driver far from the zone: readable, and no table in it */
static uint32_t ff_gap;                                 /* between the driver's code and what the map lists behind it */
static uint32_t ff_touched;                             /* reads and writes that the daemon asked for inside the forbidden window: the door would refuse them, and none may be asked */
static int ff_rd_zone(uint64_t a, uint8_t *o, uint32_t n) { (void)o; ff_touched += a + n > 0x7ff000000ull && a < 0x801000000ull; return -1; }
static int ff_wr_zone(uint64_t a, const uint8_t *d, uint32_t n) { (void)d; ff_touched += a + n > 0x7ff000000ull && a < 0x801000000ull; return -1; }
static int ff_map_beside(uint32_t pid, struct vt_map *out, int cap) {
    (void)pid;
    assert(cap > 4);
    memset(out, 0, 4u * sizeof(*out));
    out[0].lo = 0x10000ull; out[0].hi = 0x20000ull; out[0].prot = 3u;
    out[1].lo = ff_lib_at; out[1].hi = ff_lib_at + 0xc000ull; out[1].prot = 5u;
    out[2].lo = out[1].hi + ff_gap; out[2].hi = out[2].lo + sizeof(ff_far); out[2].prot = 3u;
    out[3].lo = 0x7ffff0000000ull; out[3].hi = 0x7ffff8000000ull; out[3].prot = 0x33u;
    return 4;
}
static void test_fg_final_beside(void) {
    const struct vt_config *c;
    uint32_t game;
    char b[512];
    fd_map = ff_map_beside; fd_more_rd = ff_rd_zone; fd_more_wr = ff_wr_zone; ff_touched = 0u;
    ev_begin();
    vt_bridge_test_colours = 0;
    ev_file(EV_HIS);
    c = vt_bridge_config();
    ff_new("the driver beside the forbidden zone: the fast queue is asked without its table; a driver elsewhere without a table is not");
    for (game = 0u; game < 5u; game++) {                 /* beside, far, beside, beside with two megabytes between (not the driver's own piece), beside and the queue is deaf */
        const uint32_t was = fd_said_n;
        uint32_t ran;
        ev_open();
        ff_gap = game == 3u ? 0x200000u : 0u;
        fq_kind = game == 4u ? FQ_DEAF : FQ_LINE;
        vt_bridge_test_agc[0] = vt_bridge_test_agc[1] = 0ull;           /* nothing of the driver's data is given out */
        ff_lib_at = game == 1u ? (uint64_t)(uintptr_t)ff_far - 0xc000ull : 0x800384000ull;   /* game 3: the map then lists 0x800590000, also in the window, but that is not the driver's */
        vt_bridge_test_agc[2] = ff_lib_at + 0x2a10ull;
        fd_log_n = 0u; fd_log[0] = 0;
        ran = fq_ran[FG_BEST_QUEUE];
        ff_play(150u);
        assert(!ff_touched);
        if (game == 4u) {                               /* its ten words do not come back: said, given up for this game, and our passes stay where they were */
            assert(strstr(fd_log, "lies beside 0x800000000") && strstr(fd_log, "something sent to the other queue did not come back") && !strstr(fd_log, "fg_queue: in use"));
            assert(c->fg_queue_dead == 1u && !FQ_LANE->queue && fq_ran[FG_BEST_QUEUE] == ran && fq_trace_has("\"queue_state\":\"over for this session\""));
            fq_kind = FQ_LINE;
            ev_close();
            break;
        }
        assert(vt_bridge_best_json(b, sizeof(b)) > 0 && strstr(b, "{\"on\":1,") && c->fg_queue && !c->fg_fell && !c->fg_queue_dead);
        if (game != 1u && game != 3u) {
            assert(fd_said_n == was && strstr(b, "All enhancements active.") && !strstr(b, "Fast GPU queue"));
            assert(strstr(fd_log, "lies beside 0x800000000 (SubmitAcb 0x800386a10, code 0x800384000..0x800390000, then 0x800390000)") && fq_count("lies beside 0x800000000") == 1u);
            assert(strstr(fd_log, "fg_queue: in use | queue 2f, 10 of 10 words came back") && !strstr(fd_log, "fg_queue: look:") && fq_count("no table of queues found") == 1u);
            assert(FQ_LANE->queue == FG_BEST_QUEUE && fq_trace_has("\"queue\":47,\"queue_state\":\"in use\"") && fq_ran[FG_BEST_QUEUE] - ran > 3000u);
        } else {
            assert(fd_said_n == was + 1u && strstr(b, "Fast GPU queue did not engage this session") && !strcmp(fd_said, "ViceLua Tuner. Fast GPU queue did not engage this time.\nClose and reopen the game."));
            assert(!strstr(fd_log, "lies beside") && !strstr(fd_log, "fg_queue: in use") && strstr(fd_log, "fg_queue: look:") && !FQ_LANE->queue && fq_trace_has("\"queue_state\":\"not found\"") && fq_ran[FG_BEST_QUEUE] == ran);
        }
        ev_close();
        assert(!c->fg_fell && !c->fg_odd && vt_bridge_best_json(b, sizeof(b)) > 0 && !strstr(b, "Fast GPU queue"));
    }
    vt_bridge_test_agc[2] = 0ull;
    ev_end();
    fd_map = NULL; fd_more_rd = NULL; fd_more_wr = NULL; ff_gap = 0u;
    vt_bridge_test_colours = 1;
}

static int ff_alive_is;
static int ff_alive(uint32_t pid) { (void)pid; return ff_alive_is; }
/* The console goes off: nobody is told that the game is gone, only the file is left. k = 1: it did not, only ViceTuner is another one. */
static void ff_off(int alive) {
    char t[4096];
    size_t n = fd_get(t, sizeof(t) - 1u);
    t[n] = 0;
    assert(strstr(t, "fg_run_mark=") && !strstr(t, "fg_run_mark=0,"));
    ff_alive_is = alive; fd_alive = ff_alive;
    fd_st->game_attached = 0;
    fd_put(t, n); fd_daemon();
    fd_alive = NULL;
    ff_ready(); ff_n = fd_said_n - 1u;
}
static void test_fg_final_falls(void) {
    static const char *const how[] = { "the game ends by itself in the middle of play, twice in a row", "the console goes off with the game open, twice in a row", "two games close while they load" };
    const struct vt_config *c;
    struct vt_config d;
    uint32_t i, k, turn, was;
    char b[512];
    ev_begin();
    vt_bridge_test_colours = 0;
    for (k = 0u; k < 3u; k++) {
        ev_file(EV_HIS);
        c = vt_bridge_config();
        ff_new(how[k]);
        for (turn = 1u; turn <= 2u; turn++) {
            was = fd_said_n;
            if (k < 2u) { ev_open(); ff_play(60u); assert(ev_all(c) && fd_said_n == was); }
            if (k == 0u) { vt_bridge_detach(); vt_bridge_reload_config(); }
            if (k == 1u) { ff_off(0); c = vt_bridge_config(); }
            if (k == 2u) { fd_pid++; fd_attach(FG_COPY_BYTES); vt_bridge_test_ms += 5000u; vt_bridge_detach(); vt_bridge_reload_config(); }
            assert(fd_said_n == was + 1u);
            if (k != 1u) { ff_tell("TV"); ff_n = fd_said_n - 1u; }
            assert(strstr(fd_said, turn == 1u ? "Everything stays on." : "basic mode"));
            assert(vt_config_load(&d, fd_path) == 0 && !d.fg_run && d.fg_fell == turn - 1u && d.fg_odd == (turn == 1u) && d.fg_copy == (turn == 1u ? 4u : 0u));
            assert(vt_bridge_best_json(b, sizeof(b)) > 0 && strstr(b, turn == 1u ? "\"fell\":0,\"odd\":1," : "{\"on\":0,") && strstr(b, turn == 1u ? "Everything stays on." : "basic mode"));
        }
        /* the next game: the basic image, nothing of the rest, and no word more */
        assert(c->fg_fell && !c->fg_best && !c->fg_copy && !c->fg_image && !vt_bridge_wants_copies());
        i = fd_said_n;
        ev_open();
        for (turn = 0u; turn < 120u; turn++) { ff_play(1u); assert(!ev_acts() && fd_pace() == 50u && !c->fg_run); }
        assert(fd_said_n == i && fd_json("basic mode is active") && vt_bridge_best_json(b, sizeof(b)) > 0 && strstr(b, "{\"on\":0,"));
        /* he switches it on again: any of these brings all of it back. In this game there is no memory for the copies, in the next one there is */
        fd_post(k == 0u ? "fg_now" : k == 1u ? "fg_image" : "fg_copy", "1");
        assert(!c->fg_fell && c->fg_copy == 4u && c->fg_image && c->fg_queue && c->fg_ui && c->fg_tune && c->fg_best && c->fg_run == fd_pid);
        ev_close();
        ev_open(); ff_play(60u);
        assert(ev_all(c) && fd_said_n == i);
        ev_close();
        assert(!c->fg_fell && !c->fg_odd);
    }
    /* he switches the console off with the game open every evening: after a good long game, or one that he closed, the count begins anew */
    ev_file(EV_HIS); c = vt_bridge_config();
    ff_new("the console goes off with the game open, every evening after more than twenty minutes");
    for (turn = 0u; turn < 3u; turn++) { ev_open(); ff_play(1290u); assert(!c->fg_odd); ff_off(0); c = vt_bridge_config(); assert(!c->fg_fell && c->fg_odd == 1u && c->fg_copy == 4u); }
    ff_new("the same after short games, one of them closed in between");
    for (turn = 0u; turn < 2u; turn++) { ev_open(); ff_play(30u); ev_close(); assert(!c->fg_odd); ev_open(); ff_play(30u); ff_off(0); c = vt_bridge_config(); assert(!c->fg_fell && c->fg_odd == 1u); }
    ff_new("a new ViceLua Tuner takes over, the game goes on");
    ev_open(); ff_play(60u); ff_off(1); c = vt_bridge_config();
    assert(!c->fg_fell && c->fg_odd == 1u && c->fg_copy == 4u && c->fg_run && !strstr(fd_said, "session"));
    fd_st->cfg.fg_run = 0u;
    /* a newer thing is on trial: that one is told of, and the proven image stays without a count, however often */
    for (turn = 0u; turn < 3u; turn++) {
        ev_file(EV_HIS); c = vt_bridge_config();
        ff_new(turn == 0u ? "the console goes off while the view is new" : turn == 1u ? "the game ends while the settings at the start are new" : "the same with a mark that was there before");
        fd_st->cfg.view_pct = 110u; fd_st->cfg.gfx_start = 2u;
        if (turn == 2u) { fd_st->cfg.view_mark = 2u; assert(vt_config_save(&fd_st->cfg, fd_path) == 0); vt_bridge_reload_config(); }
        ev_open(); ff_play(30u);
        if (turn == 0u) fd_st->cfg.view_mark = 2u;
        if (turn == 1u) fd_st->cfg.gfx_start_mark = 1u;
        assert(vt_config_save(&fd_st->cfg, fd_path) == 0);
        if (turn == 0u) { ff_off(0); c = vt_bridge_config(); } else { vt_bridge_detach(); ff_tell("TV"); }
        assert(strstr(fd_said, turn == 0u ? "Field of view was turned off" : turn == 1u ? "Boot graphics tweaks were turned off" : "Everything stays on."));
        assert(!c->fg_fell && c->fg_copy == 4u && c->fg_odd == (turn == 2u) && (c->view_mark == 2u) == (turn != 1u));
    }
    /* the queue does not answer: said, out for this game, and the second time for good */
    ev_file(EV_HIS); c = vt_bridge_config();
    for (k = 1u; k <= 2u; k++) {
        ff_new("the other queue does not answer");
        fq_kind = FQ_LOST;
        ev_open();
        vt_bridge_test_nap = NULL;                      /* it would give every pass its answer */
        ff_play(40u);
        assert(fd_said_n == 2u && strstr(fd_said, "fast GPU queue stopped responding") && !FQ_LANE->queue && c->fg_queue_dead == k && c->fg_queue == (k == 1u));
        vt_bridge_test_nap = fd_sleep;
        ev_close();
    }
    fq_kind = FQ_LINE;
    fd_post("fg_queue", "1"); assert(!c->fg_queue_dead);
    ev_open(); ff_play(40u); assert(ev_all(c)); ev_close();
    /* the disk takes nothing: nothing of it is used, and it is said */
    ev_file(EV_HIS); c = vt_bridge_config();
    ff_new("the console cannot write");
    strcat(fd_path, "/x"); ev_deaf = 1u;
    ev_open(); ff_play(60u);
    assert(!ev_acts() && !c->fg_run && strstr(fd_said, "could not save") && fd_said_n == 2u);
    fd_path[strlen(fd_path) - 2u] = 0; ev_deaf = 0u;
    ev_close();
    ev_end();
    vt_bridge_test_colours = 1;
}
/* What he switches himself, live, and what goes with what. */
static void test_fg_final_user(void) {
    const struct vt_config *c;
    ev_begin();
    vt_bridge_test_colours = 0;
    ev_his(0u); c = vt_bridge_config();
    ev_open(); fq_play(60u); assert(ev_all(c));
    fd_post("fg_image", "0"); fq_play(3u); assert(!im_open() && FQ_LANE->queue == FG_BEST_QUEUE && g_fg_live_is(4u) && c->fg_shaders == 8u);
    fd_post("fg_image", "1"); fq_play(20u); assert(ev_all(c));
    fd_post("fg_ui", "0"); fq_play(3u); fd_post("fg_ui", "1"); fq_play(20u); assert(ev_all(c));
    {   char j[2048];                                   /* off, and with the game closed: its switch stays on the page (queue_can) */
        fd_post("fg_queue", "0"); fq_play(3u); assert(!FQ_LANE->queue);
        assert(vt_bridge_trace_json(j, sizeof(j)) > 0 && strstr(j, "\"queue_state\":\"off\",\"queue_can\":1,"));
        fd_post("fg_queue", "1"); fq_play(40u); assert(ev_all(c));
        ev_close(); assert(vt_bridge_trace_json(j, sizeof(j)) > 0 && strstr(j, "\"queue_can\":1,"));
        ev_open(); fq_play(60u); assert(ev_all(c));
    }
    fd_post("fg_copy", "0"); fq_play(2u); assert(!im_open() && !g_fg_live_is(4u) && FQ_LANE->queue == FG_BEST_QUEUE);
    fd_post("fg_image", "0"); fd_post("fg_image", "1"); assert(c->fg_copy == 4u); fq_play(40u); assert(ev_all(c));
    fd_post("fg_copy", "2"); assert(c->fg_copy == 4u);
    fd_post("fg", "0"); fq_play(3u); assert(!im_open()); fd_post("fg", "1"); fq_play(40u); assert(ev_all(c));
    ev_close(); assert(!c->fg_fell);
    ev_end();
    vt_bridge_test_colours = 1;
}
/* Another console, screen, copy or code: the basic image, and not one of the new things in the game. */
static void test_fg_final_others(void) {
    const struct vt_build_profile *was = vt_profile_get();
    const struct vt_config *c;
    uint32_t k, s;
    ev_begin();
    vt_bridge_test_colours = 0;
    for (k = 0u; k < 5u; k++) {
        ev_file(k == 0u ? "cfg_rev=5\nxom_seen=1\nhz_seen=120\nrefresh_hz=120\nfg=1\nfg_mode=1\n" : EV_HIS);
        c = vt_bridge_config();
        if (k == 1u) vt_bridge_set_sysinfo(1, 0x14000000u);
        if (k == 2u) xom_fg_test_build ^= 1u;
        if (k == 3u) xom_fg_test_part[1] ^= 1u;
        if (k == 4u) vt_profile_set(vt_profile_by_index(0));
        ev_open();
        for (s = 0u; s < 60u; s++) { fq_play(1u); if (getenv("FFV") && (ev_acts() || c->fg_run || c->fg_best)) printf("k %u acts %d run %u best %u\n", k, ev_acts(), c->fg_run, c->fg_best); assert(!ev_acts() && !c->fg_run && !c->fg_best); }
        assert(c->fg_copy == 4u && !c->fg_fell && fd_json("Only basic mode is supported"));
        vt_bridge_detach();
        assert(!c->fg_fell);
        xom_fg_test_build = FG_BEST_CODE ^ FG_ONLY60_ID; xom_fg_test_part[1] = FG_BEST_PRE;
        vt_bridge_set_sysinfo(0, 0x14000000u);
        vt_profile_set(was);
    }
    ev_end();
    vt_bridge_test_colours = 1;
}
/* The longest thing that is said after a fall is said whole: on the page (vt_web.c takes 384 bytes, and without it the page takes this program for an old one) and at the start. */
static void test_fg_final_longest(void) {
    static const char his[] = "cfg_rev=5\nxom_seen=1\nhz_seen=60\nrefresh_hz=60\nfg=1\nfg_mode=1\nres_pct=50\nrender_mark=1\ngfx_start=2\ngfx_start_mark=1\nfg_run_mark=77,0,0,0,%u\n";
    char t[512], b[384], r[320];
    uint32_t k;
    for (k = 0u; k < 2u; k++) {                         /* 0: the settings at the start are to blame; 1: the size of the picture, which he can choose on the page */
        fd_put(t, (size_t)snprintf(t, sizeof(t), his, k ? 2u : 0u));
        fd_daemon();
        assert(vt_bridge_best_json(b, sizeof(b)) < (int)sizeof(b) && strstr(b, k ? "reverted to Original. Everything else stays on.\"}" : "Everything else stays on.\"}"));
        vt_bridge_ready_text("http://192.168.100.100:61600", r, sizeof(r));
        assert(strstr(r, "Everything else stays on."));
        printf("  after a fall: %zu bytes for the page, %zu at the start\n", strlen(b), strlen(r));
    }
}
/* The game has just been started: until its memory for the copies is taken (a few ms, before it makes its heaps) nothing waits for the disk. The file is renamed into its
 * place by every save, so another number of the file is a save. And whether that memory is needed goes by the screen that is set now, not by the one of the game before. */
static uint64_t ff_file(void) { struct stat s; assert(stat(fd_path, &s) == 0); return (uint64_t)s.st_ino; }
static void test_fg_final_launch(void) {
    const struct vt_config *c;
    uint64_t was;
    uint32_t i;
    ev_begin();
    vt_bridge_test_colours = 0;
    ev_file(EV_HIS); c = vt_bridge_config();
    for (i = 0u; i < 3u; i++) {
        ev_open(); fq_play(20u); assert(ev_all(c));
        ev_close();                                     /* the reload is in there: it is what main() does when the next game appears */
        vt_bridge_poll(0);
        was = ff_file();
        vt_bridge_reload_config();
        assert(vt_bridge_wants_copies() && ff_file() == was && c->fg_copy == 4u);
    }
    /* the line of a game that never got as far as an end: counted, and written with the next save, which is the one of the smaller heap */
    vt_bridge_heap_cut(1, 4242u);
    assert(c->fg_run == 4242u);
    was = ff_file();
    vt_bridge_reload_config();
    assert(ff_file() == was && !c->fg_run && c->fg_odd == 1u && vt_bridge_wants_copies());
    vt_bridge_heap_cut(1, 4243u);
    { struct vt_config d; assert(ff_file() != was && vt_config_load(&d, fd_path) == 0 && d.fg_run == 4243u && d.fg_odd == 1u); }
    fd_st->cfg.fg_run = 0u;
    /* another screen, chosen while the game is closed */
    ev_file("cfg_rev=5\nxom_seen=1\nhz_seen=120\nrefresh_hz=120\nfg=1\nfg_mode=1\n"); c = vt_bridge_config();
    assert(!vt_bridge_wants_copies());
    fd_post("refresh_hz", "60"); assert(vt_bridge_wants_copies());
    fd_post("refresh_hz", "120"); assert(!vt_bridge_wants_copies());
    fd_post("refresh_hz", "60");
    ev_open(); fq_play(40u); assert(ev_all(c)); ev_close();
    ev_end();
    vt_bridge_test_colours = 1;
}
