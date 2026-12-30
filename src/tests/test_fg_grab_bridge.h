/* (Included by test_fg_daemon.h.) fg_grab= through the bridge: when it may begin, what its mark says and when, that nobody else gets a turn meanwhile, what is left
 * when the game ends or something changes in the middle, and the one line of the page. The capture itself runs in its own pretend game (test_fg_grab_game.h). */
#include "vt/fg_grab.h"
#include "test_fg_grab_game.h"
extern const char *vt_bridge_test_grab[3];
extern const struct fg_grab_io *vt_bridge_test_grab_io;
extern const struct fg_grab_at *vt_bridge_test_grab_at;
extern const struct fg_sh_host *vt_bridge_test_grab_sh;
extern const struct fg_sh_src *fg_sh_test_grab;
extern int vt_bridge_grab_json(char *buf, size_t cap);
static char gb_path[3][200];
static int gb_json(const char *what) { char j[384]; const int n = vt_bridge_grab_json(j, sizeof(j)); assert(n > 0 && n < (int)sizeof(j)); return strstr(j, what) != NULL; }
static char gb_mark(void) { FILE *f = fopen(gb_path[0], "rb"); int c = f ? fgetc(f) : '-'; if (f) fclose(f); return (char)c; }
static int gb_there(int i) { return access(gb_path[i], F_OK) == 0; }
static int gb_wr(uint32_t pid, uint64_t a, const uint8_t *d, uint32_t n) {
    assert(gb_mark() == 't');                           /* its mark is on the disk before the first word */
    return gg_wr(pid, a, d, n);
}
static int gb_dead;                                    /* the game is going down: nothing of it can be read any more */
static int gb_rd(uint32_t pid, uint64_t a, uint8_t *d, uint32_t n) { return gb_dead ? -1 : gg_rd(pid, a, d, n); }
static const struct fg_grab_io gb_io = { gb_rd, gb_wr, gg_nap, gg_now_us, gg_look };
static int gb_nothing(const struct vt_config *c) { return !c->fg_fell && c->fg_run != 0u; }

static void test_fg_grab_bridge(void) {
    static uint8_t code[FG_SH_GRAB_LEN];
    const struct fg_sh_src grab = { code, sizeof(code), 12u, 0u, 1u };
    const char *dir = getenv("TMPDIR");
    const struct vt_config *c;
    struct vt_config was, is;
    uint32_t i, s, said, pid = fd_pid;
    for (i = 0u; i < 3u; i++) {
        snprintf(gb_path[i], sizeof(gb_path[i]), "%s/vt_grab_%d.%u", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid(), i);
        vt_bridge_test_grab[i] = gb_path[i];
        remove(gb_path[i]);
    }
    gg_mem = (uint8_t *)calloc(1u, 0x7000000u);
    assert(gg_mem);
    ev_begin();
    fg_sh_test_grab = &grab;
    ev_his(0u);
    c = vt_bridge_config();
    fd_post("fg_grab", "1"); vt_bridge_poll(0);
    assert(gb_json("\"state\":0") || gb_json("launch the game"));      /* no game */
    ev_open();
    fq_play(2u);
    fd_post("fg_grab", "1"); vt_bridge_poll(0);
    assert(gb_json("\"state\":4") && gb_json("not active yet") && gb_mark() != 't' && !gb_there(1));      /* not everything is in yet */
    for (s = 0u; s < 700u && !ev_all(c); s++) fq_play(1u);
    fq_play(5u);
    assert(ev_all(c) && gb_nothing(c));
    fd_post("fg_grab", "1"); vt_bridge_poll(0);
    assert(gb_json("above 1260p") && !gb_there(1));
    {   /* his size */
        uint32_t *td = (uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF);
        for (i = 0u; i < 16u; i += 8u) { td[i + 1u] = (td[i + 1u] & 0x3fffffffu) | (2239u & 3u) << 30; td[i + 2u] = 2239u >> 2 | 1259u << 14; }
    }
    fq_play(30u);
    assert(fd_json("\"live\":4") && im_open() == 7u && g_xom_build_name);
    /* the pretend game of the capture has the number of the other one */
    fd_pid = 7u; ev_close(); ev_open();
    fd_pid = 7u;
    {
        uint32_t *td = (uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF);
        for (i = 0u; i < 16u; i += 8u) { td[i + 1u] = (td[i + 1u] & 0x3fffffffu) | (2239u & 3u) << 30; td[i + 2u] = 2239u >> 2 | 1259u << 14; }
    }
    fq_play(60u);
    assert(ev_all(c) && gb_nothing(c) && fd_json("\"live\":4") && ub_words() == 54u);
    gg_start(1u, 90u, 2240u, 1260u);
    vt_bridge_test_grab_io = &gb_io; vt_bridge_test_grab_at = &GG_TO; vt_bridge_test_grab_sh = &gg_sh;
    gg_any_pid = 1u;
    /* the first one on this console: the TV asks him to save, and only then */
    said = fd_said_n; was = *c;
    fd_post("fg_grab", "3");
    assert(gb_json("\"state\":1") && gb_mark() != 't');
    for (s = 0u; s < 60u && gb_mark() != 't' && !gb_json("\"state\":3"); s++) { fq_play(1u); assert(gb_nothing(c)); }
    assert(s >= 28u && s <= 36u && fd_said_n > said && strstr(fd_said, "save your game now"));
    for (s = 0u; s < 30u && !gb_json("\"state\":3"); s++) { fq_play(1u); assert(gb_nothing(c) && fd_json("\"live\":4")); }
    assert(s < 30u && gb_mark() == 'o' && gb_there(2) && !gb_there(1) && gb_json("Frame capture: ready") && strstr(fd_log, "fg_grab: done"));
    gg_check(gb_path[2], 1); gg_same_as_before();
    is = *c;
    assert(is.fg_run == was.fg_run && is.fg_copy == 4u && !is.fg_fell && !is.ask_grab);
    fq_play(20u);
    assert(fd_json("\"live\":4") && im_open() == 7u && gb_nothing(c));
    /* the second one: at once, and no notice */
    said = fd_said_n; remove(gb_path[2]);
    fd_post("fg_grab", "1");
    for (s = 0u; s < 30u && !gb_json("\"state\":3"); s++) fq_play(1u);
    assert(s < 12u && fd_said_n == said && gb_there(2) && gb_mark() == 'o');
    gg_check(gb_path[2], 1); gg_same_as_before();
    /* with the recorder: a mark brings a capture, and another mark in the middle of it does not begin it anew */
    {
        extern const char *vt_bridge_test_rec[3];
        extern int vt_bridge_mark(int pad);
        static char rec[3][160];
        for (i = 0u; i < 3u; i++) { snprintf(rec[i], sizeof(rec[i]), "%s.r%u", gb_path[0], i); vt_bridge_test_rec[i] = rec[i]; }
        fd_post("fg_record", "1"); fd_post("fg_record_grab", "1"); fq_play(1u);
        gg_writes = 0u;
        assert(vt_bridge_mark(0));
        for (s = 0u; s < 300u && !gb_json("\"state\":2"); s++) vt_bridge_poll(0);
        assert(gb_json("\"state\":2") && gb_mark() == 't');
        s = gg_writes;
        vt_bridge_test_ms += 3100u;
        assert(vt_bridge_mark(0) && gb_json("\"state\":2") && gb_mark() == 't' && gg_writes == s);
        fd_post("fg_record", "0"); fd_post("fg_record_grab", "0");
        assert(gb_mark() == 'o' && !gb_there(1));
        gg_same_as_before();
        fq_play(3u);
        for (i = 0u; i < 3u; i++) { remove(rec[i]); vt_bridge_test_rec[i] = NULL; }
    }
    /* other settings in the middle: everything goes back, and the file of before stays */
    fd_post("fg_grab", "1");
    for (s = 0u; s < 300u && !gb_json("\"state\":2"); s++) vt_bridge_poll(0);
    assert(gb_json("\"state\":2") && gb_mark() == 't' && gb_there(1));
    fd_post("fg_follow", "2");
    assert(gb_json("\"state\":4") && gb_json("something changed") && gb_mark() == 'o' && !gb_there(1) && gb_there(2));
    gg_same_as_before();
    fd_post("fg_follow", "0"); fq_play(3u);
    /* the same when the request that brings them asks for a capture as well */
    fd_post("fg_grab", "1");
    for (s = 0u; s < 300u && !gb_json("\"state\":2"); s++) vt_bridge_poll(0);
    assert(gb_json("\"state\":2"));
    assert(vt_config_set_kv(&fd_st->cfg, "fg_follow", "2") == 0);
    fd_post("fg_grab", "5");
    assert(gb_json("\"state\":1") && gb_mark() == 'o' && !gb_there(1));
    gg_same_as_before();
    fd_post("fg_follow", "0"); fq_play(3u);
    /* the game goes down in the middle, and its memory is the first to go: the mark waits until it is known whether the game lives. It does: gone again */
    for (i = 0u; i < 2u; i++) {
        fd_post("fg_grab", "1");
        for (s = 0u; s < 300u && !gb_json("\"state\":2"); s++) vt_bridge_poll(0);
        assert(gb_json("\"state\":2"));
        gb_dead = 1; vt_bridge_poll(0); vt_bridge_poll(50);
        assert(gb_json("\"state\":4") && gb_mark() == 't');
        gb_dead = 0;
        if (i) break;
        gg_start(1u, 90u, 2240u, 1260u);
        fq_play(3u); assert(gb_mark() == 't');
        fq_play(6u); assert(gb_mark() == 'o');
    }
    vt_bridge_detach(); vt_bridge_reload_config();      /* it did not */
    assert(gb_mark() == 't');
    assert(!fd_st->cfg.fg_fell && fd_st->cfg.fg_odd == 1u);       /* and that is counted for all the rest as well */
    gg_start(1u, 90u, 2240u, 1260u);
    ev_open(); fd_pid = 7u;
    {
        uint32_t *td = (uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF);
        for (i = 0u; i < 16u; i += 8u) { td[i + 1u] = (td[i + 1u] & 0x3fffffffu) | (2239u & 3u) << 30; td[i + 2u] = 2239u >> 2 | 1259u << 14; }
    }
    fq_play(60u);
    fd_post("fg_grab", "1"); vt_bridge_poll(0);
    assert(gb_json("during the previous capture") && gb_mark() == 'n');
    /* the game ends in the middle: the mark stays, nothing of it is touched any more, and the next request says so once */
    fd_post("fg_grab", "1");
    for (s = 0u; s < 2000u && !gb_json("\"state\":2"); s++) { fq_frames(1u); }
    assert(gb_json("\"state\":2"));
    gg_writes = 0u;
    vt_bridge_detach(); vt_bridge_reload_config();
    assert(!gg_writes && gb_mark() == 't' && !gb_there(1) && gb_there(2));
    ev_open(); fd_pid = 7u; fq_play(60u);
    fd_post("fg_grab", "1"); vt_bridge_poll(0);
    assert(gb_json("\"state\":4") && gb_json("during the previous capture") && gb_mark() == 'n');
    /* never asked for: not one read or write of it, and the page has no line */
    ev_close();
    fd_pid = pid;
    vt_bridge_test_grab_io = NULL; vt_bridge_test_grab_at = NULL; vt_bridge_test_grab_sh = NULL;
    fg_sh_test_grab = NULL;
    ev_end();
    for (i = 0u; i < 3u; i++) { remove(gb_path[i]); vt_bridge_test_grab[i] = NULL; }
    free(gg_mem); gg_mem = NULL;
}
