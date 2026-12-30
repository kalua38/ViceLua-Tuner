/* test_fg_evening.h -- the pretend game of whole evenings, second by second, with his console's own file: everything of this version in it, and the rules looked at
 * after every frame. Included by test_fg_daemon.h. */
extern const char *vt_bridge_test_look;
extern uint32_t vt_bridge_test_ui;
extern int vt_bridge_look_json(char *buf, size_t cap);
extern int vt_bridge_render_json(char *buf, size_t cap);
#include "vt_look.h"
#define EV_CODE (FD_DATA + 0x10a00ull)                  /* the runtime in its page; the code of the colours goes below it */
static float    ev_arr[LK_VARS];
static uint8_t  ev_code[LK_BELOW];
static uint64_t ev_ptr;
static uint32_t ev_ui_words, ev_stage_max;
static char     ev_look[160];
static int ev_rd(uint64_t a, uint8_t *o, uint32_t n) {
    const uint64_t arr = FD_BASE + LK_RVA_ARR;
    if (a >= arr && a + n <= arr + sizeof(ev_arr)) memcpy(o, (const uint8_t *)ev_arr + (a - arr), n);
    else if (a == FD_DATA + 0x18u && n == 24u) { const uint64_t m[3] = { 0x3147464d4f585456ull, EV_CODE, FD_DATA }; memcpy(o, m, 24u); }
    else if (a == FD_DATA + LK_PTR_OFF && n == 8u) memcpy(o, &ev_ptr, 8u);
    else if (a >= EV_CODE - LK_BELOW && a + n <= EV_CODE) memcpy(o, ev_code + (a - (EV_CODE - LK_BELOW)), n);
    else return -1;
    return 0;
}
static int ev_wr(uint64_t a, const uint8_t *d, uint32_t n) {
    if (a == FD_DATA + LK_PTR_OFF && n == 8u) {
        struct lk_save s;
        memcpy(&ev_ptr, d, 8u);
        assert(ev_ptr != EV_CODE - LK_BELOW || lk_load(ev_look, &s));     /* its own mark, on the disk before the way goes past us */
    } else if (a >= EV_CODE - LK_BELOW && a + n <= EV_CODE) memcpy(ev_code + (a - (EV_CODE - LK_BELOW)), d, n);
    else return -1;
    return 0;
}
/* After every frame: never two of them, what acts is proven or has its mark, and what has a mark has it on the disk. */
static uint32_t ev_turns;
/* After every frame: whatever acts of all that was proven has its line on the disk, and one line is all there is. */
static uint32_t ev_turns, ev_deaf;                      /* ev_deaf: it cannot be written */
static int ev_acts(void) {
    return FQ_LANE->queue || im_open() || ub_words() == 54u || fd_kit->tail || FG_COPY_STAGE(((const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->pp_flags);
}
static void ev_rules(void) {
    const struct vt_config *c = vt_bridge_config();
    struct vt_config d;
    ev_turns++;
    if (ev_acts() || fd_pace() != 50u) assert(c->fg_run == (uint32_t)fd_st->game_pid && !c->fg_fell);
    if (ev_turns % 64u == 0u) assert(ev_deaf || (vt_config_load(&d, fd_path) == 0 && d.fg_run == c->fg_run));
}
/* All of it at work. */
static int ev_all(const struct vt_config *c) {
    return c->fg_best && FQ_LANE->queue == FG_BEST_QUEUE && FG_COPY_STAGE(((const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->pp_flags) == 4u && im_open() == 7u && ub_words() == 54u;
}
static uint32_t ev_heavy;                               /* now and then the GPU is behind for a minute or two (test_fg_keep.h) */
static void ev_each(void) {                             /* one frame of the game */
    struct lk_page *p = (struct lk_page *)(void *)(fd_page + LK_PAGE_OFF);
    od_kit();
    if (ev_ptr == EV_CODE - LK_BELOW) p->calls++;
    ev_rules();
    if (ev_heavy) {
        static uint32_t at;
        fq_after = kb_after;
        fq_after_with = fq_each;
        kb_on = ++at / 3000u % 3u == 1u;
    }
}
/* His own file as delivery 7 left it on 28-12-2026 at 16:52 (logs/partida-entrega7/config.txt), but for the lines that say nothing here. */
static const char EV_HIS[] = "cfg_rev=4\nxom_seen=1\nhz_seen=60\ndark_edges=0\nedges_auto=0\nfg_climb=1\nfg_image=1\nfg_image_mark=02,0,00,07\nfg_copy_mark=4,0,00,0,23,00,bfa6a05a\n"
    "fg_copy_good=0\nfg_sh_good=0\nfg_sh_build=1849984885\nfg_copy_stop=0\nfg_sh_part=adb88391,0ab0ae65,adfc79b9\nfg_room_mark=2\nfg_keep_mark=1,0,60,0,25,-4836,-491850,685691,1381522\n"
    "fg_tune_mark=000,0,600,0\nfg_tune=1\nfg_fell_say=0\nfg_queue_mark=0,0,0,2f,1\nfg_queue=1\ntv_msgs=2\nrender_mark=0\nfg_pass_mark=0,1\nfg_ui_mark=0,2,0,0\nfg_ui=1\nfps=30\nres_pct=0\n"
    "refresh_hz=60\noutput_res=0\nmotion_blur=0\nfg=1\nfg_mode=0\nfg_enhanced_hud=0\nfg_sharpness=0\nfg_depth_fx=0\nfg_dof_focus=50\nreflex=1\nfg_early=0\nfg_copy=4\nfg_shaders=7\nfg_measure=1\n"
    "fg_record_grab=0\nfg_follow=0\nfg_even=0\natw=1\nlfc=0\nshortcuts=1\nweb_port=6160\nsky_fix=1\n";
static void ev_file(const char *text) {                 /* ViceTuner starts with this file; NULL: with none */
    if (fd_st && fd_st->game_attached) vt_bridge_detach();
    unlink(ev_look); unlink(fd_path);
    if (text) fd_put(text, strlen(text));
    fd_daemon();
}
static void ev_his(uint32_t other) { (void)other; ev_file(EV_HIS); }
static uint32_t ev_record;                              /* test_fg_record.h: with the recorder on in every game */
static void ev_open(void) {
    if (ev_record) fd_post("fg_record", "1");
    static const uint16_t one[] = { 692, 698, 707, 709, 714, 715, 716, 717, 718, 719, 720, 721, 722, 726, 727, 728, 729, 730, 731, 747, 748 };
    uint32_t i;
    memset(ev_arr, 0, sizeof(ev_arr));
    for (i = 0u; i < sizeof(one) / 2u; i++) ev_arr[one[i]] = 1.0f;
    ev_arr[702] = ev_arr[723] = ev_arr[724] = ev_arr[725] = 0.5f;
    memset(ev_code, 0, sizeof(ev_code));
    ev_ptr = FD_BASE + vt_profile_get()->taa2u_exec_rva;
    fd_pid++;
    od_open();
    ub_size(3840u, 2160u);
    fd_ctx.pending_seq = 5u;
    fq_passes = 2u;
}
static void ev_close(void) {
    fq_passes = 2u;
    vt_bridge_test_nap = NULL;
    fd_menu(4u);
    vt_bridge_test_nap = fd_sleep;
    vt_bridge_detach();
    vt_bridge_reload_config();
}
static void ev_begin(void) {
    const char *dir = getenv("TMPDIR");
    snprintf(ev_look, sizeof(ev_look), "%s/vt_look_%d.sav", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid());
    vt_bridge_test_look = ev_look;
    vt_bridge_test_ui = 1u;
    vt_bridge_test_us = fd_us;
    im_sources();
    vt_bridge_test_nap = fd_sleep;
    fd_more_rd = ev_rd; fd_more_wr = ev_wr;
    fq_each = ev_each;
    fq_kind = FQ_LINE;
    fd_real = 1; fp_kind = FP_GOOD;
}
static void ev_end(void) {
    if (fd_st->game_attached) vt_bridge_detach();
    unlink(ev_look);
    vt_bridge_test_look = NULL; vt_bridge_test_ui = 0u; vt_bridge_test_us = NULL; vt_bridge_test_nap = NULL;
    fd_more_rd = NULL; fd_more_wr = NULL; fq_each = NULL; fq_passes = 2u; fd_real = 0;
    fg_sh_test_src = NULL;
    fd_watch = 0;
    vt_bridge_test_agc[0] = vt_bridge_test_agc[1] = 0ull;
}
/* Whatever he does: the rules hold after every frame; one thing brings the game down, and only that one is ever blamed; and what was proven stays. */
static void (*ev_anew)(void);                           /* test_fg_record.h: another evening begins */
static void (*ev_phone)(void);                          /* test_fg_join.h: the page asks, every second of it */
