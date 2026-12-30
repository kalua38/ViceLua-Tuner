/* test_one_mode.h -- one mode on his kind of copy, and L1 + R1 + down that only switches off when it is held. Included by test_fg_daemon.h; the evening of his
 * own file is test_one_mode_evening.h. */
#define UM_OFF 0xc40u                                   /* L1 + R1 + down */
static uint32_t um_pads = 1u;                           /* 0: the game does not read its pad, and what it read last stands there */
static void um_go(uint32_t ms, uint32_t every, uint32_t btns) {
    uint32_t t;
    if (um_pads) fd_btns = btns;
    for (t = 0u; t < ms; t += every) {
        vt_bridge_test_ms += every;
        ((struct fg_pace_ctl *)(void *)(fd_mem + FG_SCHED_OFF))->pad_calls += um_pads * ((every + 32u) / 33u);
        fd_frame(2u);
        vt_bridge_poll(0);
    }
}
static int um_paused(void) { return ((struct fg_rt_ctrl *)(void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->fg_paused != 0u; }
#define UM_ON  (vt_bridge_config()->fg == 1u && !um_paused())
#define UM_IS_OFF (vt_bridge_config()->fg == 0u && um_paused())
static void test_fg_pad_hold(void) {
    static const uint32_t OTHER[] = { 0x100u, 0x200u, 0x2u, 0x4u, 0x8u, 0x10u, 0x20u, 0x80u, 0x1000u, 0x2000u, 0x4000u, 0x8000u, 0x100000u, 0x80000000u };
    uint32_t i, was, every;
    unsigned long t;
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    fd_new();
    fd_game(FG_COPY_BYTES, 1);
    um_pads = 1u;
    um_go(3000u, 50u, 0u); assert(UM_ON);
    /* short, and let go a moment too early: nothing, however often */
    for (i = 0u; i < 40u; i++) { um_go(50u + 100u * (i % 19u), 50u, UM_OFF); um_go(100u, 50u, 0u); assert(UM_ON); }
    um_go(1950u, 50u, UM_OFF); um_go(500u, 50u, 0u); assert(UM_ON);
    /* held: off after two seconds and not before, whatever the distance of the looks; the output rate follows; and holding on, however long, changes nothing more */
    for (every = 10u; every <= 250u; every += 40u) {
        was = fd_locks;
        for (t = vt_bridge_test_ms; vt_bridge_config()->fg && vt_bridge_test_ms - t < 4000u;) um_go(every, every, UM_OFF);
        if (!UM_IS_OFF || vt_bridge_test_ms - t > 2000u + 3u * every) printf("looks every %u ms: off %d after %lu ms\n", every, UM_IS_OFF, vt_bridge_test_ms - t);
        assert(UM_IS_OFF && vt_bridge_test_ms - t >= 2000u && vt_bridge_test_ms - t <= 2000u + 3u * every && fd_locks > was && fd_lock_paused);
        assert(strstr(fd_log, "L1+R1+Down held -> FG OFF"));
        um_go(60000u, 50u, UM_OFF); assert(UM_IS_OFF);
        /*   L1 let go for a moment, another button, reads that fail or copy nothing: still the same press */
        um_go(700u, 50u, 0x840u); um_go(700u, 50u, UM_OFF); um_go(700u, 50u, UM_OFF | 0x100u); um_go(700u, 50u, UM_OFF); assert(UM_IS_OFF);
        fd_rd_fail = 1; um_go(200u, 50u, UM_OFF); fd_rd_fail = 0; um_go(700u, 50u, UM_OFF); assert(UM_IS_OFF);
        fd_rd_nothing = FD_BASE + vt_profile_get()->vt_pad_btn_rva; um_go(700u, 50u, UM_OFF); fd_rd_nothing = 0ull; um_go(700u, 50u, UM_OFF); assert(UM_IS_OFF);
        um_go(100u, 50u, 0u); assert(UM_IS_OFF);
        /* on: one press, and held on it does not switch off again */
        was = fd_locks;
        um_go(50u, 50u, UM_OFF); assert(UM_ON && fd_locks > was && !fd_lock_paused);
        um_go(20000u, 50u, UM_OFF); assert(UM_ON);
        um_go(100u, 50u, 0u);
    }
    /* another button with them: never, and the two seconds begin when it is let go */
    for (i = 0u; i < sizeof(OTHER) / 4u; i++) { um_go(5000u, 50u, UM_OFF | OTHER[i]); assert(UM_ON); um_go(1900u, 50u, UM_OFF); assert(UM_ON); um_go(100u, 50u, 0u); }
    um_go(1500u, 50u, UM_OFF); um_go(50u, 50u, UM_OFF | 0x4000u); um_go(1500u, 50u, UM_OFF); assert(UM_ON); um_go(100u, 50u, 0u);
    um_go(5000u, 50u, 0x440u); um_go(5000u, 50u, 0x840u); um_go(5000u, 50u, 0x40u); assert(UM_ON); um_go(100u, 50u, 0u);
    /* a read that fails now and then does not spoil it; a second without one begins again, and so does one that says "fine" and copies nothing */
    um_go(1000u, 50u, UM_OFF); fd_rd_fail = 1; um_go(150u, 50u, UM_OFF); fd_rd_fail = 0; um_go(800u, 50u, UM_OFF); assert(UM_ON); um_go(250u, 50u, UM_OFF); assert(UM_IS_OFF);
    um_go(700u, 50u, 0u); um_go(50u, 50u, UM_OFF); um_go(700u, 50u, 0u); assert(UM_ON);
    for (i = 0u; i < 2u; i++) {
        um_go(1500u, 50u, UM_OFF);
        if (i) fd_rd_nothing = FD_BASE + vt_profile_get()->vt_pad_btn_rva; else fd_rd_fail = 1;
        um_go(1000u, 50u, UM_OFF); fd_rd_fail = 0; fd_rd_nothing = 0ull;
        um_go(1500u, 50u, UM_OFF); assert(UM_ON); um_go(100u, 50u, 0u);
    }
    /* the daemon itself was away */
    um_go(1500u, 50u, UM_OFF); vt_bridge_test_ms += 3000u; um_go(1500u, 50u, UM_OFF); assert(UM_ON); um_go(100u, 50u, 0u);
    /* the game reads nothing (it loads): the three stand there, let go or not, and that is not him */
    um_go(300u, 50u, UM_OFF); um_pads = 0u; um_go(20000u, 50u, 0u); assert(UM_ON && fd_btns == UM_OFF);
    um_pads = 1u; um_go(100u, 50u, 0u); assert(UM_ON);
    um_go(1500u, 50u, UM_OFF); um_pads = 0u; um_go(5000u, 50u, 0u); um_pads = 1u; um_go(1900u, 50u, UM_OFF); assert(UM_ON); um_go(300u, 50u, UM_OFF); assert(UM_IS_OFF);
    um_go(700u, 50u, 0u); um_go(50u, 50u, UM_OFF); um_go(700u, 50u, 0u); assert(UM_ON);
    /* nothing of it with the shortcuts off */
    fd_post("shortcuts", "0"); um_go(5000u, 50u, UM_OFF); assert(UM_ON); fd_post("shortcuts", "1"); um_go(100u, 50u, 0u);
    /* up does nothing any more, off or on */
    um_go(5000u, 50u, 0xc10u); um_go(1000u, 50u, 0u); assert(UM_ON && vt_bridge_config()->fg_mode == 1u);
    um_go(2100u, 50u, UM_OFF); um_go(700u, 50u, 0u); um_go(1000u, 50u, 0xc10u); um_go(700u, 50u, 0u); assert(UM_IS_OFF);
    um_go(50u, 50u, UM_OFF); um_go(100u, 50u, 0u); assert(UM_ON);
    vt_bridge_detach();
    vt_bridge_test_nap = NULL;
}

/* What is saved, posted or found out later: on his kind of copy it is Smooth 2x, at once and on the disk; on the others the four stay. */
static void test_fg_one_mode(void) {
    static const struct { uint32_t xom, seen, ask, one; } K[] = { { 1u, 60u, 0u, 1u }, { 1u, 60u, 60u, 1u }, { 1u, 0u, 60u, 1u }, { 1u, 0u, 0u, 1u }, { 1u, 60u, 120u, 1u }, { 1u, 120u, 60u, 1u },
                                                                  { 1u, 120u, 0u, 0u }, { 1u, 120u, 120u, 0u }, { 1u, 0u, 120u, 0u }, { 0u, 60u, 60u, 0u }, { 0u, 0u, 0u, 0u }, { 0u, 120u, 120u, 0u } };
    const struct fg_rt_ctrl *ctrl = (const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF);
    struct vt_config c;
    char t[200], v[2] = "0";
    uint32_t i, m;
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    if (fd_st && fd_st->game_attached) vt_bridge_detach();
    for (i = 0u; i < sizeof(K) / sizeof(K[0]); i++) for (m = 0u; m < 5u; m++) {
        const uint32_t want = K[i].one || m > 3u ? 1u : m;
        int n = snprintf(t, sizeof(t), "cfg_rev=4\nxom_seen=%u\nhz_seen=%u\nrefresh_hz=%u\nfg=1\nfg_mode=%u\n", K[i].xom, K[i].seen, K[i].ask, m);
        fd_put(t, (size_t)n);
        fd_daemon();
        assert(fd_st->cfg.fg_mode == want && !fd_st->cfg.fg_mode_was && vt_config_one_mode(&fd_st->cfg) == (int)K[i].one);
        assert((strstr(fd_log, "is not offered on this kind of copy") != NULL) == (K[i].one && m != 1u));
        vt_bridge_test_ms += 1000u; vt_bridge_poll(0);                      /* and the file says it too, without a game */
        fd_get(t, sizeof(t)); t[sizeof(t) - 1u] = 0;
        assert(vt_config_load(&c, fd_path) == 0 && c.fg_mode == want && !c.fg_mode_was);
        v[0] = (char)('0' + m);
        fd_post("fg_mode", v);
        assert(fd_st->cfg.fg_mode == want);
        /* in the game: the same one is in force from the first moment, and no post changes it */
        if (K[i].xom && K[i].one) {
            fd_game(FG_COPY_BYTES, 1);
            assert(fd_st->cfg.hz_seen == 60u && ctrl->fg_mode == 1u && !(ctrl->pp_flags & 6u << 24));
            fd_post("fg_mode", v); fd_post("fg_enhanced_hud", "1");
            assert(ctrl->fg_mode == 1u && !(ctrl->pp_flags & 6u << 24) && fd_st->cfg.fg_mode == 1u);
            vt_bridge_detach();
        }
    }
    /* another kind of copy, or not known, until the game says what it is */
    fd_put("cfg_rev=4\nxom_seen=0\nhz_seen=0\nfg=1\nfg_mode=3\n", sizeof("cfg_rev=4\nxom_seen=0\nhz_seen=0\nfg=1\nfg_mode=3\n") - 1u);
    fd_daemon(); assert(fd_st->cfg.fg_mode == 3u);
    fd_game(FG_COPY_BYTES, 1); assert(fd_st->cfg.xom_seen && fd_st->cfg.fg_mode == 1u && ctrl->fg_mode == 1u && vt_config_load(&c, fd_path) == 0 && c.fg_mode == 1u && !c.fg_mode_was);
    vt_bridge_detach();
    fd_put("cfg_rev=4\nxom_seen=1\nhz_seen=120\nfg=1\nfg_mode=0\n", sizeof("cfg_rev=4\nxom_seen=1\nhz_seen=120\nfg=1\nfg_mode=0\n") - 1u);
    fd_daemon(); assert(fd_st->cfg.fg_mode == 0u);
    fd_game(FG_COPY_BYTES, 1); assert(fd_st->cfg.hz_seen == 60u && fd_st->cfg.fg_mode == 1u && ctrl->fg_mode == 1u);
    vt_bridge_detach();
    vt_bridge_test_nap = NULL;
}
