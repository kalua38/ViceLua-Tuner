/* test_vicelua.h -- what version 1.0 brought: the choice of frames per second in a running game, its mark and its way back, numbers that stand still, and the settings of
 * before. The game is the one of test_say.h; it draws 36 real frames when it is allowed to. Included by test_fg_daemon.h. */
static uint32_t vl_disk(void) { struct vt_config c; assert(vt_config_load(&c, fd_path) == 0); return c.fps_mark; }
static int vl_paused(void) { return (int)((const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->fg_paused; }
static void vl_frames(const char *fg, const char *fps) {        /* both keys in one POST, as the page does it */
    vt_bridge_say_key("fg"); vt_bridge_say_key("fps");
    assert(vt_config_set_kv(&fd_st->cfg, "fg", fg) == 0 && vt_config_set_kv(&fd_st->cfg, "fps", fps) == 0);
    fd_st->on_config_save(fd_st);
}
static int vl_rate(const char *want) {
    char j[320];
    assert(vt_bridge_rate_json(j, sizeof(j)) < (int)sizeof(j));
    if (!strstr(j, want)) printf("  rate: %s\n", j);
    return strstr(j, want) != NULL;
}
static void test_vl_frames(void) {
    const struct vt_config *c;
    uint32_t i;
    sa_start(); c = &fd_st->cfg;
    fd_st->cfg.fg_run = 0u; fd_st->cfg.fg_odd = 0u;
    SA(aj_us == 33333u && !vl_paused() && sa_page("30 reales y 60 en pantalla, promedio de 10 s.") && vl_rate("{\"real\":30.") && vl_rate("\"s\":10,\"menu\":0,\"hz\":60,\"free\":0,\"fell\":0,\"say\":\"\"}"));
    vl_frames("0", "60");
    SA(aj_us == 16666u && vl_paused() && vl_disk() == (uint32_t)fd_st->game_pid);
    sa_play(6u); SA(sa_n == 1u && sa_said(0u, "ViceLua Tuner. Cuadros por segundo: hasta 60.\nComprobado. 36 reales por segundo, promedio de "));
    sa_play(12u); SA(sa_page("36 reales por segundo, promedio de 10 s.") && vl_rate("{\"real\":36.0,\"shown\":36.0,\"s\":10,"));
    sa_menu(5u); SA(sa_page("Estás en un menú. Jugando: 36 reales") && vl_rate("\"menu\":1"));
    sa_play(5u); sa_n = 0u; vl_frames("0", "30");
    SA(aj_us == 33333u && vl_paused()); sa_play(6u); SA(!vl_disk() && sa_n == 1u && sa_said(0u, "30, como el juego.\nComprobado. 30 reales por segundo"));
    sa_n = 0u; vl_frames("0", "0"); SA(c->fps == 120u); sa_play(6u);
    SA(aj_us == 16666u && sa_n == 1u && sa_said(0u, "libre.\nComprobado. 36 reales por segundo") && strstr(sa_tv[0], "Esta pantalla muestra 60 como máximo."));
    sa_n = 0u; vl_frames("1", "30");
    SA(aj_us == 33333u && !vl_paused()); sa_play(8u); SA(!vl_disk() && sa_n == 1u && sa_said(0u, "de 30 a 60.\nComprobado. 30 reales y 60 en pantalla"));
    /* a menu: what is said there is true there, and the numbers of play stay; and the first second after it, with fewer images, counts for nothing */
    sa_play(15u); sa_menu(20u); SA(sa_page("En un menú no se crean imágenes. Jugando: 30 reales y 60 en pantalla") && vl_rate("\"menu\":1"));
    sa_no_gen = 1u; sa_go(2u, 1); sa_no_gen = 0u;
    for (i = 0u; i < 20u; i++) { sa_play(1u); SA(vl_rate("{\"real\":30.") && (vl_rate("\"shown\":60.") || vl_rate("\"shown\":59."))); }
    /* the pad goes between "De 30 a 60" and what he had without generation */
    vl_frames("0", "60"); sa_play(6u);
    sa_btn = 0xc40u; sa_go(1u, 1); sa_btn = 0u; sa_play(6u); SA(c->fg && c->fps == 60u && aj_us == 33333u && !vl_paused());
    sa_btn = 0xc40u; sa_go(10u, 1); sa_btn = 0u; sa_play(6u); SA(!c->fg && c->fps == 60u && aj_us == 16666u && vl_disk());
    /* any order, any speed */
    for (i = 0u; i < 60u; i++) {
        static const char *const F[4][2] = { { "1", "30" }, { "0", "60" }, { "0", "30" }, { "0", "120" } };
        const uint32_t k = (i * 7u + i / 5u) % 4u;
        vl_frames(F[k][0], F[k][1]); SA(aj_us == (k & 1u ? 16666u : 33333u) && vl_paused() == (k != 0u));
        if (i % 3u) sa_go(1u + i % 9u, i % 4u != 1u);
        SA(aj_us == (k & 1u ? 16666u : 33333u));
    }
    /* after ten minutes of it the mark goes, the choice stays */
    vl_frames("0", "60"); sa_play(500u); SA(vl_disk()); sa_play(120u); SA(!vl_disk() && aj_us == 16666u);
    vt_bridge_detach(); SA(!c->fg && c->fps == 60u);
    /* a 120 Hz output: only there "Libre" is more */
    sa_start(); vt_bridge_set_compat(1, 0, "PPSA01547"); vl_frames("0", "120"); sa_play(3u); SA(aj_us == 8333u && vl_rate("\"hz\":120,\"free\":1")); vl_frames("0", "60"); SA(aj_us == 16666u);
    vt_bridge_detach();
}
/* It ends badly, it cannot be written, the game is opened with it. */
static void test_vl_falls(void) {
    struct vt_config d;
    uint32_t k;
    for (k = 0u; k < 3u; k++) {                     /* 0 the game ends by itself, 1 he closes it, 2 the console goes off */
        sa_start(); vl_frames("0", "60"); sa_play(20u); SA(vl_disk());
        if (k == 1u) sa_menu(5u);
        if (k < 2u) vt_bridge_detach();
        else { fd_st->game_attached = 0; fd_daemon(); }
        SA(fd_st->cfg.fg == (k != 1u) && fd_st->cfg.fps == (k == 1u ? 60u : 30u) && !fd_st->cfg.fps_mark && !fd_st->cfg.fg_fell);
        if (k == 0u) SA(strstr(fd_said, "de 30 cuadros reales") || strstr(fd_said, "volvieron a De 30 a 60"));
        SA(vl_rate(k == 1u ? "\"fell\":0" : "\"fell\":1,\"say\":\"La última partida con más de 30 cuadros reales"));
        if (k == 2u) { char b[256]; vt_bridge_ready_text("http://x", b, sizeof(b)); SA(strstr(b, "a De 30 a 60") != NULL); }
        vt_bridge_poll(0); assert(vt_config_load(&d, fd_path) == 0 && !d.fps_mark && d.fg == (k != 1u));
        if (k != 1u) { sa_open(); sa_play(20u); SA(aj_us == 33333u); vl_frames("0", "60"); SA(vl_rate("\"fell\":0") && aj_us == 16666u); }
        vt_bridge_detach();
    }
    /* opened with it: 30 until the game draws, and nothing of ours is in there. After a minute the end says nothing against it */
    sa_start(); vt_bridge_detach(); vl_frames("0", "60"); aj_us = 33333u; sa_open(); vt_bridge_set_xom_fg(0u);
    SA(vt_bridge_fps_now() == 30u); sa_play(30u); SA(aj_us == 16666u && vl_disk() && sa_page("\"fg\":[3,") && sa_page("36 reales por segundo") && vl_rate("{\"real\":36."));
    sa_play(60u); SA(!vl_disk()); vt_bridge_detach(); SA(!fd_st->cfg.fg && fd_st->cfg.fps == 60u && vl_rate("\"fell\":0"));
    sa_open(); vt_bridge_set_xom_fg(0u); SA(aj_us == 16666u || vt_bridge_fps_now() == 30u); sa_play(20u); fd_said_n = 0u; vt_bridge_detach(); SA(fd_st->cfg.fg && fd_st->cfg.fps == 30u && fd_said_n == 1u && strstr(fd_said, "volvió a De 30 a 60"));
    /* the disk takes nothing */
    sa_start(); vl_frames("0", "30"); sa_play(3u); fd_wr_kit_only = 0; strcat(fd_path, "/x"); vl_frames("0", "60"); sa_play(10u); SA(aj_us == 33333u && strstr(fd_said, "sigue en 30") && sa_page("\"fg\":[8,")); fd_path[strlen(fd_path) - 2u] = 0;
    vt_bridge_detach();
}
/* What a file of before becomes. */
static void test_vl_files(void) {
    static const char *const F[] = {
        "cfg_rev=5\nxom_seen=1\nfg_run_mark=0,0,0,0,0\nfg_image=0\nfg_tune=0\nfg_queue=0\nfg_ui=0\nfg_copy=0\nfg=1\nfps=30\nmotion_blur=0\nreflex=2\nlow_shadows=4\nlow_volumetric=1\nlow_bvh=1\nlow_reflections=1\nview_pct=140\nimg_bands=1\nimg_warm=60\n",
        "cfg_rev=5\nxom_seen=1\nfg_run_mark=0,1,0,0,0\nfg_image=0\nfg_tune=1\nfg_queue=1\nfg_ui=1\nfg_copy=0\nfg=1\nreflex=0\n",
        "cfg_rev=5\nxom_seen=1\nfg_run_mark=0,0,0,2,0\nfg_image=1\nfg_queue=0\nfg_copy=4\nfg=1\n",
        "cfg_rev=6\nxom_seen=1\nfg_run_mark=0,0,0,0,0\nfg_image=1\nfg_tune=0\nfg_queue=1\nfg_copy=4\nfg=0\nfps=60\nfps_mark=x\nlow_volumetric=1\n" };
    struct vt_config c;
    char j[1152];
    uint32_t i;
    for (i = 0u; i < 4u; i++) {
        fd_put(F[i], strlen(F[i])); assert(vt_config_load(&c, fd_path) == 0);
        if (i == 0u) assert(c.fg_copy == 4u && c.fg_image && c.fg_tune && c.fg_queue && c.fg_ui && c.reflex == 1u && c.low_shadows == 4u && !c.low_volumetric && !c.low_bvh && !c.low_reflections && c.view_pct == 140u && c.img_bands && c.img_warm == 60u);
        if (i == 1u) assert(c.fg_fell && !c.fg_copy && !c.fg_image && !c.reflex);                 /* the brake left them off: that stays */
        if (i == 2u) assert(!c.fg_queue && c.fg_copy == 4u);
        if (i == 3u) assert(!c.fg_tune && c.fps == 60u && !c.fg && c.fps_mark == 1u && c.low_volumetric);
        assert(vt_config_save(&c, fd_path) == 0 && fd_get(j, sizeof(j) - 1u) && strstr(j, "\nmotion_blur=0\n") && strstr(j, "cfg_rev=6"));
        assert(vt_config_to_json(&c, j, sizeof(j)) < (int)sizeof(j) && !strstr(j, "motion_blur"));
    }
    assert(vt_config_set_kv(&c, "motion_blur", "1") == 0 && vt_config_set_kv(&c, "fps_mark", "0") == 0 && c.fps_mark == 1u);
    unlink(fd_path);
}
static void test_vicelua(void) {
    const char *dir = getenv("TMPDIR");
    vt_profile_set(vt_profile_by_index(1));
    vt_bridge_test_config = fd_path;
    fd_wr_kit_only = 0;
    snprintf(ev_look, sizeof(ev_look), "%s/vt_look_%d.sav", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid());
    vt_bridge_test_look = ev_look;
    fd_more_rd = sa_rd; fd_more_wr = sa_wr; fd_answer = sa_answer;
    test_vl_files(); test_vl_frames(); test_vl_falls();
    fd_more_rd = NULL; fd_more_wr = NULL; fd_answer = NULL;
    vt_bridge_test_look = NULL;
    unlink(ev_look);
    printf("four choices of frames in a running game, their mark, their way back, and numbers that stand still\n");
}
