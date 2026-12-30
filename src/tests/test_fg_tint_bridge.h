/* test_fg_tint_bridge.h -- the picture's own pass (img_bands= and the others) through the real loop, in a game where all the rest is proven: with everything at
 * Original not one write and not one frame of it; asked for, it has the turn alone, its mark is on the disk before the game follows anything, and it is gone the
 * moment he wants that. The machine code of the game's half runs in test_fg_tint.c; here a stand-in does the same. Included by test_fg_daemon.h. */
#include "fg_tint_host.h"
extern int vt_bridge_tint_json(char *buf, size_t cap);
extern const char *vt_bridge_test_tint;
static uint8_t  tn_ring[0x1000] __attribute__((aligned(256)));
static uint64_t tn_obj[4] __attribute__((aligned(16))), tn_sub[24] __attribute__((aligned(16))), tn_out[2] __attribute__((aligned(16)));
static uint32_t tn_td[8] __attribute__((aligned(16))), tn_writes, tn_followed, tn_passes;
static char     tn_file[160];
#define TN_KIT ((struct fg_tint_kit *)(void *)(fd_page + FG_TINT_PAGE_OFF))
static int tn_rd(uint64_t a, uint8_t *o, uint32_t n) {
    const uint64_t ring = FD_BUF + FG_SCRATCH_OFF + FG_TINT_RING_OFF;
    if (a >= ring && a + n <= ring + sizeof(tn_ring)) { memcpy(o, tn_ring + (a - ring), n); return 0; }
    if (fd_in(a, n, tn_obj, sizeof(tn_obj)) || fd_in(a, n, tn_sub, sizeof(tn_sub)) || fd_in(a, n, tn_out, sizeof(tn_out)) || fd_in(a, n, tn_td, sizeof(tn_td))) { memcpy(o, (const void *)(uintptr_t)a, n); return 0; }
    return ev_rd(a, o, n);
}
static int tn_wr(uint64_t a, const uint8_t *d, uint32_t n) {
    if (a >= FD_DATA + FG_TINT_PAGE_OFF && a < FD_DATA + FG_TINT_PAGE_OFF + sizeof(struct fg_tint_kit)) {
        struct ft_save s;
        tn_writes++;
        if (a == FD_DATA + FG_TINT_PAGE_OFF && n == 4u && *d) assert(ft_load(tn_file, &s));      /* the mark first */
    }
    return ev_wr(a, d, n);
}
static int tn_lo(const void *a, const void *b) { const uint64_t x = ((const struct vt_map *)a)->lo, y = ((const struct vt_map *)b)->lo; return x < y ? -1 : x > y; }
static int tn_map(uint32_t pid, struct vt_map *out, int cap) {
    const uint64_t s[6][2] = { { (uint64_t)(uintptr_t)tn_obj, sizeof(tn_obj) }, { (uint64_t)(uintptr_t)tn_sub, sizeof(tn_sub) }, { (uint64_t)(uintptr_t)tn_out, sizeof(tn_out) },
                               { (uint64_t)(uintptr_t)tn_td, sizeof(tn_td) }, { FD_BASE + LK_RVA_ARR, sizeof(ev_arr) }, { (uint64_t)(uintptr_t)fd_seg, sizeof(fd_seg) } };
    int i;
    (void)pid;
    assert(cap > 7);
    memset(out, 0, 7u * sizeof(*out));
    for (i = 0; i < 6; i++) { out[i].lo = s[i][0]; out[i].hi = s[i][0] + s[i][1]; out[i].prot = 3u; }
    out[6].lo = 0xfbb0000000ull; out[6].hi = 0xfbb8000000ull; out[6].prot = 0x33u;
    qsort(out, 7u, sizeof(*out), tn_lo);
    return 7;
}
static int tn_back = 0;         /* generation was off for a while: what is proven begins again with the first copies, before the rest is back */
static void tn_each(void) {
    struct fg_copy *cp = FD_CP;
    struct fg_tint_kit *k = TN_KIT;
    if (IM_KIT->go && IM_KIT->off == FG_TINT_RING_OFF) { memcpy(tn_ring, IM_KIT->piece, sizeof(tn_ring)); IM_KIT->go = 0u; }
    ev_each();
    *(uint64_t *)(void *)(tn_ring + FG_TINT_OUT_OFF) = (uint64_t)(uintptr_t)tn_out;
    assert(!k->on || g_xom_tint_in);
    if (k->on && cp->cur) {
        uint8_t *w = tn_ring + (k->n & 7u) * FG_TINT_SLOT + FG_TINT_TD;
        const struct vt_config *c = vt_bridge_config();
        assert((ev_all(c) || tn_back) && c->fg_run == (uint32_t)fd_st->game_pid && c->view_mark != 1u && !c->render_mark && !c->gfx_start_mark && c->low_auto != 1u);        /* all that was proven is in, with its line on the disk, and nothing else is new */
        tn_followed++;
        assert((uint64_t)(uintptr_t)k->nums == FD_BASE + LK_RVA_ARR + 701u * 4u);
        memcpy(w, tn_td, 32u); memcpy(w + 32, &ev_arr[701], 24u); memcpy(w + 56, k->set, 24u);
        if (memcmp(w + 5, k->key, 27u) == 0) { k->n++; tn_passes++; }
    }
}
static int tn_says(const char *what) { char j[160]; return vt_bridge_tint_json(j, sizeof(j)) > 0 && strstr(j, what) != NULL; }
static void tn_open(void) {
    memset(tn_ring, 0, sizeof(tn_ring));
    ev_open();
    fd_map = tn_map;
    ev_arr[701] = 0.7f; ev_arr[702] = ev_arr[703] = 0.5f; ev_arr[704] = 0.1f; ev_arr[705] = 1.1f; ev_arr[706] = 0.3f;
}
static const char EV_CIERRE[] = "cfg_rev=5\nxom_seen=1\nhz_seen=60\nfg_run_mark=0,0,0,0,0\nfg_image=1\nfg_tune=1\nfg_queue=1\nfg_ui=1\ndark_edges=0\nedges_auto=0\nfg_climb=1\ntv_msgs=2\nimg_seen=1\nimg_bands=1\nimg_look=0\n"
    "img_light=100\nimg_color=100\nimg_warm=50\nview_pct=140\nview_look=0\nview_mark=0\nrender_mark=0\nfps=30\nres_pct=0\nrefresh_hz=60\noutput_res=0\nmotion_blur=0\nlow_shadows=0\nlod_scale=0\nlow_ask=0\nlow_auto=0\n"
    "fg=1\nfg_mode=1\nfg_dof_focus=50\nreflex=1\nfg_copy=4\nfg_measure=0\natw=1\nlfc=0\nshortcuts=0\nweb_port=6160\nsky_fix=1\n";
static int tn_tv(const char *t) { fd_notice("%s", t); return 0; }      /* the answers to his changes come the same way as the rest */
static void test_fg_tint_bridge(void) {
    const char *dir = getenv("TMPDIR");
    extern int vt_bridge_test_colours;
    uint32_t s;
    snprintf(tn_file, sizeof(tn_file), "%s/vt_tint_%d.sav", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid());
    unlink(tn_file);
    vt_bridge_test_tint = tn_file;
    ev_begin();
    fd_more_rd = tn_rd; fd_more_wr = tn_wr; fq_each = tn_each; fd_map = tn_map;
    vt_bridge_test_colours = 0;
    tn_out[0] = (uint64_t)(uintptr_t)tn_obj; tn_obj[1] = (uint64_t)(uintptr_t)tn_sub; tn_sub[15] = (uint64_t)(uintptr_t)tn_td;
    fp_img(tn_td, 0xfbb0000000ull, 2560u, 1440u, 71u, 0u);
    ev_file(EV_HIS);
    vt_bridge_reload_config();
    tn_open();
    fq_play(150u);
    assert(im_open() == 7u && !tn_writes && !tn_followed && access(tn_file, F_OK) != 0 && tn_says("\"state\":\"off\""));                /* Original: nothing at all */
    /* chosen in a game with the proven runtime: nothing at all, and it says that it begins with the next one */
    fd_post("img_bands", "1"); fd_post("img_look", "1"); fq_play(60u);
    assert(!g_xom_tint_in && !tn_writes && !tn_followed && access(tn_file, F_OK) != 0 && tn_says("\"state\":\"reopen\""));
    ev_close();
    /* the next game has the other one, and nothing that was proven is asked again. First only a look: not one pass */
    tn_open(); { struct ft_save m; assert(g_xom_tint_in && ft_load(tn_file, &m) && !m.settled); }
    assert(vt_bridge_config()->fg_best && !vt_bridge_config()->fg_fell && !vt_bridge_config()->fg_odd);
    fq_play(150u);
    assert(tn_followed && !tn_passes && !vt_bridge_config()->img_seen && tn_says("\"seen\":0}") && tn_says("\"state\":\"seen\"") && !TN_KIT->on && access(tn_file, F_OK) != 0);
    /* its tables name the picture in both passes: not one pass without the look either */
    fd_post("img_look", "0"); fq_play(60u); assert(!tn_passes && !TN_KIT->on && tn_says("\"state\":\"failed\",\"why\":9"));
    /* with the picture named once the look says "all as expected", still without a pass, and that is kept in the file */
    fp_one = 1u; fd_post("img_look", "1");
    for (s = 0u; s < 200u && !tn_says("\"state\":\"seen\""); s++) fq_play(1u);
    { struct vt_config d; fq_play(2u); assert(s < 200u && !tn_passes && !TN_KIT->on && tn_says("\"seen\":1}") && vt_config_load(&d, fd_path) == 0 && d.img_seen && d.img_seen == vt_bridge_config()->img_seen); }
    assert(vt_config_set_kv(&fd_st->cfg, "img_seen", "0") == 0 && tn_says("\"seen\":1}"));        /* never from the page */
    fd_post("img_look", "0");
    fd_post("img_bands", "0"); fq_play(1u); fd_post("img_bands", "1");
    for (s = 0u; s < 200u && !tn_passes; s++) fq_play(1u);
    printf("  the bands: %u s from the wish to the first picture without them\n", s);
    assert(tn_passes && tn_says("\"state\":\"on\"") && tn_says("\"proven\":0") && TN_KIT->set[0] == 0x3f800000u && !TN_KIT->set[1]);
    fd_post("img_light", "120"); fq_play(1u);
    { float f; memcpy(&f, &TN_KIT->set[1], 4u); assert(f == 1.2f); }
    fq_play(70u);
    { struct ft_save m; assert(tn_says("\"proven\":1") && ft_load(tn_file, &m) && m.settled == 1u); }
    fd_post("img_light", "100"); fd_post("img_bands", "0"); fq_play(1u);
    s = tn_followed; fq_play(20u); assert(tn_followed == s && !TN_KIT->on && tn_says("\"state\":\"off\""));
    /* the next game: at once, without a trial */
    fd_post("img_bands", "1"); ev_close();
    tn_open(); s = tn_passes; fq_play(90u); assert(tn_passes > s + 900u && tn_says("\"proven\":1"));
    fd_post("img_bands", "0"); fq_play(1u);
    ev_close();
    /* Original: the proven runtime again, and all that was proven still is */
    tn_open(); fq_play(20u); assert(!g_xom_tint_in && vt_bridge_config()->fg_best && !vt_bridge_config()->fg_fell && !vt_bridge_config()->fg_odd && tn_says("\"state\":\"off\"")); ev_close();
    /* a game with it that ends by itself, before it is proven: the next one gets the proven one, until he chooses anew */
    unlink(tn_file); fd_post("img_bands", "1"); tn_open(); assert(g_xom_tint_in); fq_play(15u); vt_bridge_detach();
    assert(strstr(fd_said, "Se apagó el ajuste de franjas y color") && !vt_bridge_config()->fg_odd && !vt_bridge_config()->fg_fell && vt_bridge_config()->fg_copy == 4u && vt_bridge_config()->fg_image);
    vt_bridge_reload_config();
    tn_open(); fq_play(60u); assert(ev_all(vt_bridge_config()) && tn_says("\"state\":\"held\"")); assert(!g_xom_tint_in && access(tn_file, F_OK) == 0); fd_post("img_bands", "0"); fd_post("img_bands", "1"); assert(access(tn_file, F_OK) != 0); ev_close();
    tn_open(); assert(g_xom_tint_in); fd_post("img_bands", "0"); ev_close();
    /* once it is proven, a game that ends by itself is counted like any other: it is not to blame */
    unlink(tn_file); fd_post("img_bands", "1"); tn_open();
    for (s = 0u; s < 200u && !tn_says("\"proven\":1"); s++) fq_play(1u);
    assert(s < 200u); vt_bridge_detach(); assert(vt_bridge_config()->fg_odd == 1u && strstr(fd_said, "Todo sigue encendido.")); vt_bridge_reload_config();
    tn_open(); assert(g_xom_tint_in); fq_play(30u); ev_close(); assert(!vt_bridge_config()->fg_odd);
    /* something else is new in the same game: this one waits for the next */
    unlink(tn_file); fd_st->cfg.render_mark = 1u; assert(!vt_bridge_wants_tint() && access(tn_file, F_OK) != 0); fd_st->cfg.render_mark = 0u;
    fd_post("img_bands", "0"); fd_post("img_bands", "1");
    /* chosen, but the game had the proven one in it already (a daemon that starts again): no mark stays */
    fd_post("img_bands", "1"); tn_keep_old = 1; tn_open(); tn_keep_old = 0; assert(!g_xom_tint_in && access(tn_file, F_OK) != 0); fd_post("img_bands", "0"); ev_close();
    /* what he sees on the TV, second by second */
    unlink(tn_file); fd_answer = tn_tv; ev_file(EV_HIS); vt_bridge_reload_config();
    ff_new("the bands: chosen in a game with the proven program, then the next game, light, back to Original");
    tn_open(); ff_play(40u); fd_post("img_bands", "1"); ff_play(20u); assert(strstr(fd_said, "Se aplica al abrir el juego otra vez.")); ev_close();
    tn_open(); printf("    the next game opens\n"); ff_t0 = vt_bridge_test_ms; ff_n = fd_said_n - 1u; ff_play(12u); assert(!tn_says("\"state\":\"on\"")); ff_play(110u); assert(tn_says("\"proven\":1") && strstr(fd_said, "Puesto en la imagen del juego."));
    printf("    %6.1f s  light 120\n", ff_at(ff_t0)); fd_post("img_light", "120"); ff_play(8u); assert(strstr(fd_said, "Puesto en la imagen del juego."));
    printf("    %6.1f s  Original\n", ff_at(ff_t0)); fd_post("img_light", "100"); fd_post("img_bands", "0"); ff_play(8u); assert(strstr(fd_said, "otra vez la del juego")); ev_close();
    fd_post("img_bands", "1"); unlink(tn_file); tn_open(); ff_t0 = vt_bridge_test_ms; printf("    a game that ends by itself while it is new\n"); ff_n = fd_said_n - 1u; ff_play(35u); vt_bridge_detach(); ff_tell("TV"); vt_bridge_reload_config();
    /* his own evening: the settings of the console on 28-12-2026 at 22:30, version "cierre" (from its status), with the pass and the camera proven there. All of it goes in, nobody says
     * anything, the motion blur has no line any more, and it is the same in the next game and after ViceLua Tuner was sent again */
    unlink(tn_file); ev_file(EV_CIERRE); vt_bridge_reload_config();
    assert(vt_bridge_config()->view_pct == 140u && vt_bridge_config()->img_bands && vt_bridge_config()->reflex == 1u && !vt_bridge_config()->shortcuts);
    ff_new("his own evening with the settings of 28-12-2026, 22:30");
    for (s = 0u; s < 3u; s++) {
        uint32_t i;
        if (s == 2u) { fd_daemon(); vt_bridge_reload_config(); }
        fd_said_n = 0u; tn_open();
        for (i = 0u; i < 300u && !(ev_all(vt_bridge_config()) && tn_says("\"state\":\"on\"")); i++) fq_play(1u);
        printf("    game %u: all of it, and the bands, after %u s\n", s + 1u, i); assert(i < 60u);
        for (i = 0u; i < 300u; i++) { fq_play(1u); assert(ev_all(vt_bridge_config()) && tn_says("\"state\":\"on\"")); }
        assert(!fd_said_n && vt_bridge_fps_now() == 30u && !vt_bridge_config()->fps_mark);
        if (s == 1u) {                                  /* two minutes without generated images and back: the pass stops with the copies, and everything comes back by itself, without a reopening */
            uint32_t was, k;
            tn_back = 1;
            for (k = 0u; k < 3u; k++) {
                fd_post("fg", "0"); fq_play(3u); was = tn_passes; fq_play(120u);
                if (!k) { fd_post("img_light", "110"); fq_play(6u); assert(strstr(fd_said, "Solo actúa con «De 30 a 60».")); fd_post("img_light", "100"); fq_play(6u); }
                printf("    without generation: %u passes in 120 s, the page is told \"%s\"\n", tn_passes - was, tn_says("\"state\":\"on\"") ? "on" : "another");
                assert(tn_passes == was);
                fd_post("fg", "1");
                for (i = 0u; i < 60u && !(ev_all(vt_bridge_config()) && tn_passes > was); i++) fq_play(1u);
                printf("    back: all of it, and the bands, after %u s\n", i); assert(i < 40u);
                fq_play(20u); assert(ev_all(vt_bridge_config()) && tn_says("\"state\":\"on\"") && !vt_bridge_config()->fg_odd);
            }
            tn_back = 0;
            fd_said_n = 0u;
        }
        ev_close(); assert(!vt_bridge_config()->fg_odd && !vt_bridge_config()->fg_run && vt_bridge_config()->view_pct == 140u);
    }
    unlink(tn_file);
    fd_answer = NULL; fd_map = NULL; vt_bridge_test_tint = NULL; vt_bridge_test_colours = 1; fp_one = 0u;
    ev_end();
}
