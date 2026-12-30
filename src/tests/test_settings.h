/* test_settings.h -- the settings of the page on a protected copy, in the daemon's real loop: motion blur stays off, and the graphics that
 * were saved go into the game by themselves once he plays, not before, and not again after a fall. The game is the one of
 * test_fg_daemon.h, which includes this, with the settings of the one in test_hardening.c. */
#define AJ_P1  0x200010000ull
#define AJ_MGR 0x200020000ull
static uint8_t  aj_mb = 1u;                         /* the global that the picture is drawn with */
static float    aj_lod = 1.0f;
static uint32_t aj_ignore, aj_flags, aj_deaf, aj_bytes, aj_marked, aj_busy_wr;      /* flags: how often the game was told to apply */
static uint32_t aj_us = 33333u, aj_sec = 0x39aec33eu;
static uint8_t  aj_lock;
static uint64_t aj_at = AJ_MGR;                     /* where the game keeps its settings; the memory is the same */
static int aj_rd(uint64_t a, uint8_t *o, uint32_t n) {
    const struct vt_build_profile *p = vt_profile_get();
    const uint64_t ptr = FD_BASE + p->settings_mgr_ptr_rva, p1 = AJ_P1, mgr = aj_at;
    if (a == ptr && n == 8u) memcpy(o, &p1, 8u);
    else if (a == AJ_P1 + 8u && n == 8u) memcpy(o, &mgr, 8u);
    else if (a >= aj_at && a + n <= aj_at + sizeof(g_vgame.gfx_mgr_mem)) memcpy(o, g_vgame.gfx_mgr_mem + (a - aj_at), n);
    else if (a == FD_BASE + p->g_motion_blur_rva && n == 1u) *o = aj_mb;
    else if (a == FD_BASE + p->g_lod_scale_rva && n == 4u) memcpy(o, &aj_lod, 4u);
    else if (a == FD_BASE + p->g_target_frametime_us_rva && n == 4u) memcpy(o, &aj_us, 4u);
    else if ((a == FD_BASE + p->g_min_frame_sec_rva || a == FD_BASE + p->g_target_frame_sec_rva) && n == 4u) memcpy(o, &aj_sec, 4u);
    else if (a == FD_BASE + p->g_applied_framelock_rva && n == 1u) *o = aj_lock;
    else return -1;
    return 0;
}
static int aj_wr(uint64_t a, const uint8_t *d, uint32_t n) {
    const struct vt_build_profile *p = vt_profile_get();
    if (a >= aj_at && a + n <= aj_at + sizeof(g_vgame.gfx_mgr_mem)) {
        const uint32_t off = (uint32_t)(a - aj_at);
        if (aj_deaf) return 0;                      /* says fine and takes nothing */
        assert(off != 0x22f0u || g_vgame.gfx_mgr_mem[0x22f3u] == 0u);
        aj_busy_wr += g_vgame.gfx_mgr_mem[0x22f0u] || g_vgame.gfx_mgr_mem[0x22f3u];
        if (off == 0x22f0u) {                       /* the mark is on the disk by then, or he asked for it himself */
            struct vt_config c;
            assert(vt_config_load(&c, fd_path) == 0);
            aj_flags++;
            aj_marked += c.low_auto == 1u;
        }
        assert(off == 0x22f0u || off == 0x0d30u || (off >= 0x0808u + GFX_P && off < 0x0ea8u + GFX_P));     /* of the applied copy only motion blur */
        aj_bytes += n;
        memcpy(g_vgame.gfx_mgr_mem + off, d, n);
    } else if (a == FD_BASE + p->g_motion_blur_rva && n == 1u) aj_mb = *d;
    else if (a == FD_BASE + p->g_lod_scale_rva && n == 4u) memcpy(&aj_lod, d, 4u);
    else if (a == FD_BASE + p->g_target_frametime_us_rva && n == 4u) {
        struct vt_config c;
        memcpy(&aj_us, d, 4u);
        assert(aj_us > 30000u || (vt_config_load(&c, fd_path) == 0 && c.fps_mark));         /* more than 30 real frames: with its mark */
    }
    else return -1;
    return 0;
}
/* What the game does in every frame: its setting of motion blur into the global, and an ApplySettings if one was asked for. */
static void aj_frame(void) {
    float lod;
    if (aj_ignore) {
        g_vgame.gfx_mgr_mem[0x22f0u] = 0u;
    } else if (g_vgame.gfx_mgr_mem[0x22f0u] == 1u) {
        vt_mock_gfx_apply();
        memcpy(&lod, g_vgame.gfx_mgr_mem + 0x0ce8u, 4u);
        aj_lod = lod;
    }
    aj_mb = g_vgame.gfx_mgr_mem[0x0d30u];
}
static uint32_t aj_on;                              /* half seconds in which the picture was drawn with motion blur */
static void aj_go(uint32_t halves, int world) {
    uint32_t i, f;
    for (i = 0u; i < halves; i++) {
        vt_bridge_test_ms += 500u;
        for (f = 0u; world && f < 15u; f++)
            fd_frame(2u);
        fd_clock_n += world ? 15u : 30u;
        aj_frame();
        vt_bridge_poll(0);
        aj_frame();
        aj_on += aj_mb;
    }
}
static void aj_play(uint32_t s) { aj_go(s * 2u, 1); }
static void aj_menu(uint32_t s) { aj_go(s * 2u, 0); }
/* A load as the one of 28 December: the game stands still for a second, shows some frames, stands still again. A menu never does. */
static void aj_load(uint32_t s) {
    uint32_t i;
    for (i = 0u; i < s; i++) { aj_go(2u, 0); if (i % 3u != 2u) fd_clock_n -= 60u; }
}
static int aj_says(const char *want) {
    char j[256];
    assert(vt_bridge_gfx_json(j, sizeof(j)) < (int)sizeof(j));
    if (!strstr(j, want)) printf("  gfx: %s\n", j);
    return strstr(j, want) != NULL;
}
static uint32_t aj_disk(void) { struct vt_config c; assert(vt_config_load(&c, fd_path) == 0); return c.low_auto; }
static int aj_ours(void) { return gfx_u32(0x0c64u) == 1u && gfx_u32(0x0d70u) == 0u && gfx_u32(0x0da4u) == 0u && gfx_u32(0x0cbcu) == 0u; }
static void aj_new(void) {                          /* the game is opened */
    gfx_own_values();
    aj_mb = 1u; aj_lod = 1.0f; aj_flags = aj_bytes = aj_marked = aj_busy_wr = aj_on = 0u;
    fd_clock_n = 30u;
    fd_game(FG_COPY_BYTES, 1);
    fd_ctx.pending_seq = 5u;
}
/* His settings of 27 December, 22:09, with the four steps proven. */
static void aj_start(uint32_t step, uint32_t ask) {
    struct vt_config *c;
    if (fd_st && fd_st->game_attached) vt_bridge_detach();
    unlink(fd_path);
    fd_daemon();
    c = &fd_st->cfg;
    c->fg = 1u; c->fg_mode = 3u; c->hz_seen = 60u; c->fps = 30u; c->lod_scale = 70u;
    c->low_shadows = 2u; c->low_reflections = c->low_volumetric = c->low_bvh = 1u; c->low_ask = ask;
    c->fg_copy = step ? 4u : 1u; c->fg_climb = 0u; c->fg_tune = c->fg_image = c->dark_edges = 0u;
    fd_proven(0u);
    fd_daemon();                                    /* now it knows which runtime these are about */
    fd_proven(step);
    aj_new();
}
/* Off in every frame, whatever the game or an old page says, and nobody is told. */
static void test_aj_blur(void) {
    static uint8_t before[sizeof(g_vgame.gfx_mgr_mem)];
    uint32_t i;
    aj_start(4u, 15u);                              /* the low ones wait for his answer: nobody touches them */
    memcpy(before, g_vgame.gfx_mgr_mem, sizeof(before));
    aj_menu(20u);                                   /* it loads: off already, by two bytes and without an ApplySettings */
    assert(!gfx_blur() && aj_bytes == 2u && !aj_flags);
    aj_on = 0u;
    for (i = 0u; i < 20u; i++) { aj_play(50u); aj_menu(10u); }
    assert(!aj_on && aj_bytes == 2u && !aj_flags && strstr(fd_log, "OK xom: motion blur off in the settings that the game reads in every frame\n"));
    before[0x0d30u] = before[0x0d30u + GFX_P] = 0u;
    assert(!memcmp(before, g_vgame.gfx_mgr_mem, sizeof(before)));
    assert(aj_says("\"state\":0,\"low_shadows\":5,") && aj_says("\"auto\":0}"));
    gfx_own_values();                               /* another saved game, or the game's own menu: off again at once */
    aj_go(2u, 0); aj_on = 0u; aj_play(60u);
    assert(!aj_on && !gfx_blur() && !aj_flags && strstr(fd_log, "in every frame, again\n"));
    g_vgame.gfx_mgr_mem[0x0d30u] = 1u; g_vgame.gfx_mgr_mem[0x22f3u] = 1u; i = aj_bytes;      /* the game is applying its settings: not into that, */
    aj_play(5u); assert(aj_bytes == i);                    /*   and the page does not say off for the one frame */
    vt_bridge_test_ms += 500u; vt_bridge_poll(0); assert(!aj_mb);
    g_vgame.gfx_mgr_mem[0x22f3u] = 0u; aj_play(1u); assert(!gfx_blur());
    fd_post("motion_blur", "1"); aj_play(20u); assert(!aj_mb && !gfx_blur() && !strstr(fd_log, "back on"));       /* an old page: nothing */
    fd_said_n = 0u;
    aj_deaf = 1u; g_vgame.gfx_mgr_mem[0x0d30u] = 1u; fd_post("motion_blur", "0"); aj_play(30u);      /* the game does not take it: said, and left */
    assert(strstr(fd_log, "WARN xom: motion blur stays as the game has it"));
    aj_deaf = 0u; aj_play(5u); assert(g_vgame.gfx_mgr_mem[0x0d30u] == 1u);
    fd_post("motion_blur", "0"); aj_play(2u); assert(!gfx_blur() && !fd_said_n && !aj_flags && !aj_busy_wr);
    vt_bridge_detach();
}
static void test_aj_auto(void) {
    uint32_t i, n;
    /* 1. Loading, however long, and a world that comes and goes: nothing. Then 15 s of play, one ApplySettings, and never another. */
    aj_start(4u, 0u);
    assert(fd_st->gfx_wait == 1 && aj_says("\"state\":1,"));
    aj_menu(90u);
    for (i = 0u; i < 6u; i++) { aj_play(13u); aj_menu(2u); }
    assert(!aj_flags && aj_says("\"state\":1,\"low_shadows\":2,\"low_reflections\":3,\"low_volumetric\":2,\"low_bvh\":2,") && aj_says("\"auto\":1}"));
    aj_play(14u); assert(!aj_flags);
    aj_play(4u); assert(aj_flags == 1u && aj_marked == 1u && aj_disk() == 1u && aj_ours() && fd_st->gfx_wait == 0);
    assert(aj_says("\"state\":3,\"low_shadows\":1,\"low_reflections\":3,\"low_volumetric\":1,\"low_bvh\":1,") && aj_says("\"auto\":0}"));
    assert(strstr(fd_log, "go into the game by themselves, after 15 s"));
    aj_play(25u); assert(aj_disk() == 0u);
    for (i = 0u; i < 10u; i++) { aj_play(40u); aj_menu(20u); }
    aj_play(10u); assert(aj_flags == 1u);
    /* 2. The game puts its own back: ours again, but no tug of war. */
    for (i = 0u, n = aj_flags; i < 9u; i++) { gfx_own_values(); aj_play(60u); }
    assert(aj_flags == 4u && n == 1u && !aj_ours() && fd_st->gfx_wait == 1 && aj_says("\"state\":1,") && aj_says("\"auto\":0}"));
    fd_st->on_gfx_apply(fd_st); aj_play(3u); assert(aj_flags == 5u && aj_ours());          /* the button works all the same */
    /* 3. Changed in the pause menu: in the game as soon as he plays on, and that is no trial. */
    aj_menu(5u); fd_post("low_shadows", "1"); aj_menu(30u); assert(aj_flags == 5u && fd_st->gfx_wait == 1 && aj_says("\"auto\":1}"));
    aj_play(1u); assert(aj_flags == 5u); aj_go(3u, 1); assert(aj_flags == 6u && gfx_u32(0x0d70u) == 2u && gfx_u32(0x0c64u) == 1u && aj_disk() == 0u);
    /*    The originals in a menu: the same way back. */
    aj_menu(5u); fd_post("low_shadows", "0"); fd_post("low_volumetric", "0"); fd_post("low_bvh", "0"); fd_post("low_reflections", "0");
    assert(fd_st->gfx_wait == 1); aj_play(3u); assert(aj_flags == 7u && gfx_u32(0x0c64u) == 2u && gfx_u32(0x0cbcu) == 2u && aj_says("\"state\":0,") && !gfx_blur());
    vt_bridge_detach();
    /* 4. The game ends within those 20 s: the next one keeps its own, the page can say why, and a press brings it back. */
    aj_start(4u, 0u); aj_menu(30u); aj_play(20u); assert(aj_flags == 1u && aj_disk() == 1u);
    vt_bridge_detach(); vt_bridge_poll(0); assert(aj_disk() == 2u);
    aj_new(); aj_menu(30u); aj_play(120u);
    assert(!aj_flags && fd_st->gfx_wait == 1 && aj_says("\"auto\":2}") && !gfx_blur() && strstr(fd_log, "NOTE xom: a game ended right after"));
    fd_st->on_gfx_apply(fd_st); aj_play(3u); assert(aj_flags == 1u && aj_ours() && aj_disk() == 0u);
    /*    The whole console goes off: the mark is what is left. */
    vt_bridge_detach(); aj_new(); aj_menu(30u); aj_play(20u); assert(aj_disk() == 1u);
    fd_daemon(); aj_new(); aj_menu(30u); aj_play(60u); assert(!aj_flags && aj_disk() == 2u && aj_says("\"auto\":2}"));
    fd_post("low_shadows", "1"); aj_play(3u); assert(aj_flags == 1u && aj_disk() == 0u);    /* another choice is a decision too */
    /*    Closed from the game's own menu, or the PS button after it: that is nobody's fault. */
    vt_bridge_detach(); aj_new(); aj_menu(30u); aj_play(17u); assert(aj_disk() == 1u); aj_menu(6u);
    vt_bridge_detach(); vt_bridge_poll(0); assert(aj_disk() == 0u);
    /* 5. The best image does not wait for it, nor it for that. */
    aj_start(4u, 0u); aj_menu(30u); aj_play(17u); assert(aj_flags == 1u && aj_disk() == 1u && fd_st->cfg.fg_run); aj_play(30u); assert(aj_disk() == 0u);
    /* 6. Not without a way to know that he plays, nor before his answer, nor on a Pro, nor when nothing can be written down. */
    aj_start(4u, 15u); aj_menu(30u); aj_play(120u); assert(!aj_flags && fd_st->gfx_wait == 0);
    aj_start(4u, 0u); fd_st->is_pro = 1; aj_menu(30u); aj_play(120u); assert(!aj_flags && fd_st->gfx_wait == 1 && aj_says("\"auto\":0}")); fd_st->is_pro = 0;
    aj_start(4u, 0u); aj_menu(30u); vt_bridge_test_config = "/no/such/folder/config.txt"; aj_play(120u); assert(!aj_flags && aj_says("\"auto\":0}")); vt_bridge_test_config = fd_path;
    aj_start(4u, 0u); fd_st->xom_fg_active = 0; fd_st->cfg.fg = 0u; aj_menu(30u); aj_play(120u); assert(!aj_flags && fd_st->gfx_wait == 1 && !gfx_blur()); fd_st->cfg.fg = 1u;
    /* 7. The game takes the request and changes nothing: said, and not tried again by itself. */
    aj_start(4u, 0u); aj_menu(30u); aj_ignore = 1u; aj_play(120u); aj_ignore = 0u;
    assert(aj_flags == 1u && !aj_ours() && fd_st->gfx_wait == 1 && aj_says("\"state\":4,") && aj_says("\"auto\":0}"));
    /* 8. His answer while the game loads: they are his from then on, and they go in like any others. */
    aj_start(4u, 15u); aj_menu(30u); fd_post("low_ask", "0"); aj_menu(5u); assert(!aj_flags && aj_says("\"auto\":1}"));
    aj_play(14u); assert(!aj_flags); aj_play(4u); assert(aj_flags == 1u && aj_marked == 1u && aj_ours());
    vt_bridge_detach();
}
static void test_aj_rest(void) {
    static const char BAD[] = "cfg_rev=2\nlow_auto=x\nlow_shadows=1\nlow_ask=0\n";
    struct vt_config c;
    FILE *f;
    /* The settings are somewhere else by now: what was read there says nothing any more, and they are found again. */
    aj_start(4u, 0u); aj_menu(30u); aj_play(40u); assert(aj_flags == 1u && aj_says("\"state\":3,"));
    aj_at = 0x200060000ull; gfx_own_values(); aj_go(40u, 0);
    assert(strstr(fd_log, "-> mgr 0x200060000") && !gfx_blur() && fd_st->gfx_wait == 1 && aj_says("\"state\":1,\"low_shadows\":2,"));
    aj_play(18u); assert(aj_flags == 2u && aj_ours());
    aj_at = 0ull; aj_go(40u, 0); assert(aj_says("\"low_shadows\":-1,"));      /* nowhere: nobody knows, and nobody says so */
    aj_at = AJ_MGR; aj_play(5u); assert(aj_says("\"state\":3,\"low_shadows\":1,"));
    vt_bridge_detach();
    /* A damaged mark is a mark, and the page cannot set it. */
    f = fopen(fd_path, "w"); assert(f && fputs(BAD, f) >= 0); fclose(f);
    assert(vt_config_load(&c, fd_path) == 0 && c.low_auto == 2u && c.low_shadows == 1u && !c.low_ask);
    assert(vt_config_set_kv(&c, "low_auto", "0") != 0 && c.low_auto == 2u);
    assert(vt_config_save(&c, fd_path) == 0 && vt_config_load(&c, fd_path) == 0 && c.low_auto == 2u);
}
/* What the reviewer found. */
static void test_aj_review(void) {
    uint32_t i, n;
    /* The list of settings is nowhere: nobody waits for that. */
    aj_start(4u, 0u); aj_at = 0ull; aj_menu(30u); aj_play(20u); assert(aj_says("\"auto\":1}"));
    aj_menu(5u); aj_play(100u); assert(!aj_flags && fd_st->gfx_wait == 1 && aj_says("\"auto\":0}"));
    aj_at = AJ_MGR;
    /* A change during a load like the ones of 27 December (nothing, 8 s of the world, nothing, and then the city): not into the 8 s. */
    aj_start(4u, 0u); aj_menu(30u); aj_play(60u); n = aj_flags; aj_menu(10u); fd_post("low_shadows", "1"); aj_load(18u);
    aj_play(8u); aj_menu(1u); aj_play(14u); assert(aj_flags == n); aj_play(3u); assert(aj_flags == n + 1u && gfx_u32(0x0d70u) == 2u);
    /* The load first and then the menu, two menus with little play between them, and a load that shows 30 frames a second. */
    aj_load(12u); aj_play(3u); aj_menu(4u); fd_post("low_shadows", "3"); aj_menu(4u); aj_play(12u); assert(aj_flags == n + 1u); aj_play(5u); assert(aj_flags == n + 2u);
    aj_menu(6u); fd_post("low_shadows", "1"); aj_play(1u); aj_menu(5u); assert(aj_flags == n + 2u); aj_play(3u); assert(aj_flags == n + 3u);
    aj_menu(2u); fd_post("low_shadows", "2"); for (i = 0u; i < 20u; i++) { aj_go(1u, 0); fd_clock_n -= 15u; } aj_play(13u); assert(aj_flags == n + 3u); aj_play(4u); assert(aj_flags == n + 4u);
    fd_post("low_shadows", "1"); aj_play(2u); n = aj_flags - 1u; aj_play(20u);
    /* Changed and changed back in a menu, and an hour later the game puts its own back: that is not by his hand, it has its mark. */
    aj_menu(5u); fd_post("low_shadows", "2"); fd_post("low_shadows", "1"); aj_menu(5u); aj_play(60u); assert(aj_flags == n + 1u);
    aj_marked = 0u; aj_menu(5u); gfx_own_values(); aj_menu(20u); aj_play(14u); assert(aj_flags == n + 1u); aj_play(4u); assert(aj_flags == n + 2u && aj_marked == 1u);
    /* The console slept in the middle of the 15 s. */
    aj_start(4u, 0u); aj_menu(30u); aj_play(3u); vt_bridge_test_ms += 3600000u; aj_play(14u); assert(!aj_flags); aj_play(4u); assert(aj_flags == 1u);
    /* He raises the shadows in the game's own menu: they stay, and the page has its button. A change on the page is a new word. */
    aj_play(30u); aj_menu(5u); gfx_put(0x0c64u, 3u); aj_menu(3u); aj_play(60u); assert(aj_flags == 1u && gfx_u32(0x0c64u) == 3u && fd_st->gfx_wait == 1 && aj_says("\"auto\":0}"));
    fd_post("low_shadows", "1"); aj_play(2u); assert(aj_flags == 2u && gfx_u32(0x0c64u) == 1u);
    fd_post("low_shadows", "0"); aj_play(2u); assert(gfx_u32(0x0c64u) == 3u);              /* and the original is what he chose there */
    /* A game fell, and he chooses something else before he opens the next one: that is a decision as well. */
    aj_start(4u, 0u); aj_menu(30u); aj_play(20u); assert(aj_disk() == 1u); vt_bridge_detach(); vt_bridge_poll(0); assert(aj_disk() == 2u);
    fd_post("low_shadows", "2"); assert(fd_st->cfg.low_auto == 2u); fd_post("low_shadows", "1"); assert(fd_st->cfg.low_auto == 0u);
    assert(vt_config_save(&fd_st->cfg, fd_path) == 0); aj_new(); aj_menu(30u); aj_play(20u); assert(aj_flags == 1u);
    vt_bridge_detach();
}
/* The five levels of the shadows: what each one is, in the game, on the disk, in the key of the summary and in the words. */
static void test_aj_levels(void) {
    static const uint32_t W[5][4] = { { 2u, 2u, 1u, 0u }, { 1u, 2u, 1u, 0u }, { 1u, 0u, 1u, 0u }, { 1u, 0u, 0u, 0u }, { 2u, 2u, 0u, 0u } };
    static const uint32_t ORDER[] = { 4u, 0u, 1u, 4u, 2u, 4u, 3u, 4u, 0u, 3u, 0u };
    uint32_t i;
    char v[4];
    struct vt_config c;
    aj_start(4u, 0u);
    fd_post("low_shadows", "0"); fd_post("low_volumetric", "0"); fd_post("low_bvh", "0"); fd_post("low_reflections", "0"); aj_menu(30u); aj_play(20u); assert(!aj_flags);
    for (i = 0u; i < sizeof(ORDER) / sizeof(ORDER[0]); i++) {
        const uint32_t k = ORDER[i];
        snprintf(v, sizeof(v), "%u", k); fd_post("low_shadows", v); aj_play(3u);
        assert(aj_flags == i + 1u && gfx_u32(0x0c64u) == W[k][0] && gfx_u32(0x0d70u) == W[k][1] && g_vgame.gfx_mgr_mem[0x0d55u] == W[k][2] && g_vgame.gfx_mgr_mem[0x0d54u] == W[k][3]);
        assert(aj_says(k ? "\"state\":3,\"low_shadows\":1," : "\"state\":0,\"low_shadows\":0,"));
        assert(vt_config_save(&fd_st->cfg, fd_path) == 0 && vt_config_load(&c, fd_path) == 0 && c.low_shadows == k);
    }
    fd_post("low_shadows", "9"); assert(fd_st->cfg.low_shadows == 4u);
    fd_post("low_shadows", "0"); aj_play(3u);
    vt_bridge_detach();
}
/* Something of the game's own waits in the pending copy: an ApplySettings would bring it along. Nothing is written until both are alike again. */
static void test_aj_stale(void) {
    uint32_t i;
    aj_start(4u, 0u); aj_menu(30u); aj_play(40u); assert(aj_flags == 1u);
    g_vgame.gfx_mgr_mem[0x0c90u + GFX_P] ^= 3u; i = aj_bytes;       /* another setting of his, in the game's own menu, not taken over yet */
    fd_post("low_shadows", "4"); aj_play(6u);
    assert(aj_flags == 1u && aj_bytes == i && gfx_u32(0x0c64u) == 1u && fd_st->gfx_wait == 1 && strstr(fd_log, "the game has others pending that would go in too, applied/pending at +0xc90"));
    g_vgame.gfx_mgr_mem[0x0c90u + GFX_P] ^= 3u; aj_play(3u); assert(aj_flags == 2u && gfx_u32(0x0c64u) == 2u && fd_st->gfx_wait == 0);      /* he left that menu: by itself */
    g_vgame.gfx_mgr_mem[0x0a00u + GFX_P] = 9u; fd_post("low_shadows", "0"); aj_play(60u); assert(aj_flags == 2u && aj_says("\"state\":4,"));      /* it stays like that: said */
    fd_st->on_gfx_apply(fd_st); aj_play(2u); assert(aj_flags == 2u && aj_says("\"state\":4,"));
    g_vgame.gfx_mgr_mem[0x0a00u + GFX_P] = 0u; fd_st->on_gfx_apply(fd_st); aj_play(2u); assert(aj_flags == 3u && gfx_u32(0x0c64u) == 2u);
    /* the word and the text that the game itself leaves different are no reason; the byte beside them is */
    g_vgame.gfx_mgr_mem[0x0824u + GFX_P] = 7u; g_vgame.gfx_mgr_mem[0x0e2fu + GFX_P] = 7u; g_vgame.gfx_mgr_mem[0x0810u + GFX_P] = 7u; fd_post("low_shadows", "1"); aj_play(2u); assert(aj_flags == 4u);
    g_vgame.gfx_mgr_mem[0x0e38u + GFX_P] = 7u; fd_post("low_shadows", "2"); aj_play(2u); assert(aj_flags == 4u);
    /* saved from before, by themselves: no mark for what never went in */
    vt_bridge_detach(); aj_new(); g_vgame.gfx_mgr_mem[0x0c90u + GFX_P] ^= 3u; aj_menu(30u); aj_play(30u); assert(!aj_flags && aj_disk() == 0u);
    g_vgame.gfx_mgr_mem[0x0c90u + GFX_P] ^= 3u; aj_play(5u); assert(aj_flags == 0u || (aj_flags == 1u && aj_marked == 1u));
    vt_bridge_detach();
}
static void test_settings(void) {
    vt_profile_set(vt_profile_by_index(1));
    vt_bridge_test_config = fd_path;
    fd_wr_kit_only = 0;
    fd_more_rd = aj_rd; fd_more_wr = aj_wr;
    test_aj_blur();
    test_aj_auto();
    test_aj_rest();
    test_aj_review();
    test_aj_levels();
    test_aj_stale();
    fd_more_rd = NULL; fd_more_wr = NULL;
    fd_clock_n = 0u;
    printf("the settings of a protected copy: motion blur stays off, the saved graphics go in by themselves\n");
}
