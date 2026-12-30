/* fg_rec_bridge.h -- fg_record=1, "Registro completo": when it runs, what it is told, and what the page and the TV say. Part of vt_bridge.c, which includes it.
 *
 * Off, not one of these lines does anything, and no thread is there. On, the page says so on every tab and the TV at the start and at the end. It ends by itself when
 * the game closes, after three hours, or when the space it may have is used up; it is not saved, so it is never on after ViceTuner began anew. */
#include <stdarg.h>
#include <stdlib.h>
#include "fg_rec_game.h"
#include "fg_rec_sys.h"

#ifdef HOST_TEST
const char *vt_bridge_test_rec[3];
void vt_bridge_test_rec_disk(ssize_t (*w)(int, const void *, size_t, off_t), int (*s)(int), uint64_t (*f)(const char *)) { fr_pwrite = w ? w : pwrite; fr_fsync = s ? s : fsync; fr_free = f; }
#define REC_PATH(i, name) (vt_bridge_test_rec[i] ? vt_bridge_test_rec[i] : VT_DATA_DIR name)
#else
#define REC_PATH(i, name) (VT_DATA_DIR name)
#endif
#define REC_FILE(i)  ((i) ? REC_PATH(1, "/registro-2.bin") : REC_PATH(0, "/registro-1.bin"))
#define REC_SAV      REC_PATH(2, "/registro.sav")   /* the letters of fg_rec_sys.h */
#define REC_MOST_MS  10800000u
#define REC_WAIT_MS  3600000u                       /* for a game */
#define REC_APART_MS 3000u                          /* two marks */
enum { REC_BY_HIM = 0, REC_CLOSED, REC_HOURS, REC_FULL, REC_LOW, REC_DISK, REC_ALONE };
static const char *const REC_WHY[] = { "Stopped at your request.", "Stopped when the game closed.", "Stopped after 3 hours (maximum limit).", "Stopped after reaching its size limit.",
                                       "Stopped because console storage is running low.", "Interrupted: could not write to console storage.", "No game was launched within one hour." };
static struct {
    struct fr *f; struct fs *s; struct fg2 *g;
    struct fg_trace_more more;
    struct fs_sys sys;
    uint32_t want, begun, disk_on, sense_on, alone, marks, over, why, last_ms, last_bytes, file, hung;       /* alone: no threads, all of it is done between the looks */
    uint32_t sense_asked, tv_n, tv_us;     /* the second thread was asked for; the notices whose price is written down */
    unsigned long wait_ms, sec_ms, mark_ms;
    uint64_t self[4]; uint32_t selves;
    struct vt_config cfg;
    vt_log_fn log; vt_notify_fn tell; int (*say)(const char *);
} g_rec;
static uint32_t rec_us(void) {
#ifdef HOST_TEST
    if (!vt_bridge_test_us) return (uint32_t)now_ms() * 1000u;
#endif
    return fg_layer_us();
}
static int rec_on(void) { return g_rec.begun && g_rec.f->on; }

/* ---- the two threads ---- */
static void rec_hung(void) {                        /* it is in a call that does not come back: never again */
    const uint32_t k = fs_hung(g_rec.s, now_ms());
    if (!k || g_rec.s->at[k - 1u] == 'h') return;
    g_rec.s->at[k - 1u] = 'h';
    fs_store(g_rec.s);
}
static void *rec_disk(void *a) {
    (void)a;
    while (!FR_GET(g_rec.over) || FR_GET(g_rec.f->head) != FR_GET(g_rec.f->tail)) { fr_disk_turn(g_rec.f, now_ms()); rec_hung(); g_rec.sys.nap(50000u); }
    FR_PUT(g_rec.disk_on, 0u);
    return NULL;
}
static void *rec_sense(void *a) {
    (void)a;
    while (!FR_GET(g_rec.s->quit)) { fs_turn(g_rec.s, now_ms()); g_rec.sys.nap(50000u); }
    FR_PUT(g_rec.sense_on, 0u);
    return NULL;
}

/* ---- what goes into it ---- */
static void rec_text(uint32_t type, const char *t, unsigned long now) { fr_put(g_rec.f, type, t, (uint32_t)strlen(t), now, now); }
static void rec_log(const char *lvl, const char *fmt, ...) {     /* every line of the log on its way */
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    g_rec.log(lvl, "%s", b);
    if (rec_on()) {
        char line[1040];
        snprintf(line, sizeof(line), "%s: %s", lvl, b);
        rec_text(FR_T_NOTE, line, now_ms());
    }
}
/* What notices cost. us: the call of the console alone; all_us: with the line of the log, and for some with its way to the disk. The looks at the game wait for all of it. */
static void rec_tv_cost(uint32_t c[3]) { c[0] = c[1] = c[2] = 0u; if (g_io.tv_cost) g_io.tv_cost(c); }
static void rec_told(const char *t, uint32_t from, int rc) {     /* one that went through here */
    const uint32_t all = rec_us() - from;
    uint32_t c[3];
    char line[1040];
    rec_tv_cost(c);
    if (rec_on()) {
        snprintf(line, sizeof(line), "TV: %s", t);
        rec_text(FR_T_NOTE, line, now_ms());
        snprintf(line, sizeof(line), "{\"what\":\"tv\",\"n\":%u,\"us\":%u,\"all_us\":%u,\"rc\":%d}", c[0] - g_rec.tv_n, c[1] - g_rec.tv_us, all, rc);
        rec_text(FR_T_TEXT, line, now_ms());
    }
    g_rec.tv_n = c[0]; g_rec.tv_us = c[1];
}
static void rec_told_others(unsigned long now) {    /* and those that did not: the ones of gtavi-unlockfps.c */
    uint32_t c[3];
    char b[96];
    rec_tv_cost(c);
    if (c[0] == g_rec.tv_n) return;
    snprintf(b, sizeof(b), "{\"what\":\"tv\",\"n\":%u,\"us\":%u}", c[0] - g_rec.tv_n, c[1] - g_rec.tv_us);
    if (rec_on()) rec_text(FR_T_TEXT, b, now);
    g_rec.tv_n = c[0]; g_rec.tv_us = c[1];
}
static void rec_tell(const char *fmt, ...) {        /* and every notice on the TV */
    char b[1024];
    uint32_t from;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    rec_told_others(now_ms());
    from = rec_us();
    g_rec.tell("%s", b);
    rec_told(b, from, 0);
}
static int rec_say(const char *t) {                 /* the answers of vt_say.h */
    uint32_t from;
    int rc;
    rec_told_others(now_ms());
    from = rec_us();
    rc = g_rec.say(t);
    rec_told(t, from, rc);
    return rc;
}
static void rec_init(void) {                        /* g_io is new */
#ifdef HOST_TEST                                    /* and in the tests so is ViceTuner: the one before went down with the console */
    g_rec.want = g_rec.begun = 0u;
    if (g_rec.f) { g_rec.f->on = 0u; g_rec.f->head = g_rec.f->tail; if (g_rec.f->fd >= 0) close(g_rec.f->fd); g_rec.f->fd = -1; }
    free(g_rec.f); free(g_rec.s); free(g_rec.g);
    memset(&g_rec, 0, sizeof(g_rec));
    g_fg_trace.more = NULL;
#endif
    g_rec.log = g_io.log_fn;
    g_rec.tell = g_io.notify_fn;
    if (g_io.log_fn) g_io.log_fn = rec_log;
    g_rec.say = g_io.say_fn;
    if (g_io.notify_fn) g_io.notify_fn = rec_tell;
    if (g_io.say_fn) g_io.say_fn = rec_say;
}
static void rec_tee(const struct fg_trace *t, uint32_t from, uint32_t to, unsigned long now) {
    const struct fg_trace_state_at *a = &t->more->at;
    struct fr_trace_at h = { t->seq, from, t->session, t->build, (int32_t)(t->begin_ms - g_rec.f->begin_ms), a->ix, a->us, a->flips, a->flip_us, (uint32_t)(now - t->begin_ms), { 0 } };
    memcpy(h.set, a->set, sizeof(h.set));
    fr_trace(g_rec.f, &h, t->buf + from, to - from, now);
}
static void rec_settings(unsigned long now) {       /* all of them at the start, and again when one is another */
    char b[1200];
    int n;
    if (memcmp(&g_rec.cfg, &g_st.cfg, sizeof(g_rec.cfg)) == 0) return;
    g_rec.cfg = g_st.cfg;
    n = vt_config_to_json(&g_st.cfg, b, sizeof(b));
    if (n > 0 && n < (int)sizeof(b)) fr_put(g_rec.f, FR_T_SET, b, (uint32_t)n, now, now);
}

/* ---- on and off ---- */
static void rec_sense_go(void) {                    /* the thread for the calls of the system, once in a recording */
    if (g_rec.alone || g_rec.sense_asked) return;
    g_rec.sense_asked = 1u;
    FR_PUT(g_rec.sense_on, 1u);
    if (g_rec.sys.spawn(rec_sense, NULL) != 0) g_rec.sense_on = 0u;
}
static void rec_begin(unsigned long now) {
    char b[512];
    if (!g_rec.f) {                                 /* 1.6 MB, and only for somebody who wants a recording */
        g_rec.f = (struct fr *)calloc(1, sizeof(*g_rec.f));
        g_rec.s = (struct fs *)calloc(1, sizeof(*g_rec.s));
        g_rec.g = (struct fg2 *)calloc(1, sizeof(*g_rec.g));
        if (!g_rec.f || !g_rec.s || !g_rec.g) {
            free(g_rec.f); free(g_rec.s); free(g_rec.g);
            g_rec.f = NULL; g_rec.s = NULL; g_rec.g = NULL;
            g_rec.want = 0u; g_rec.why = REC_DISK;
            return;
        }
        g_rec.f->path[0] = REC_FILE(0); g_rec.f->path[1] = REC_FILE(1);
        g_rec.f->fd = -1;
        if (g_io.sys) g_rec.sys = *g_io.sys;
        g_rec.alone = !g_rec.sys.spawn;
    }
    if (FR_GET(g_rec.disk_on) || (FR_GET(g_rec.sense_on) && !fs_hung(g_rec.s, now))) return;      /* the last one is still on its way to the disk */
    if (!fr_begin(g_rec.f, (uint32_t)time(NULL), now)) return;
    memset(g_rec.g, 0, sizeof(*g_rec.g));
    g_rec.g->rd = g_io.read_mem;
    memset(&g_rec.more, 0, sizeof(g_rec.more));
    g_rec.more.tee = rec_tee;
    memset(&g_rec.cfg, 0xff, sizeof(g_rec.cfg));
    memset(g_rec.self, 0, sizeof(g_rec.self));
    g_rec.selves = g_rec.marks = g_rec.over = g_rec.hung = g_rec.sense_asked = 0u;
    g_rec.mark_ms = 0ul;
    g_rec.sec_ms = now;
    if (!g_rec.alone) {
        FR_PUT(g_rec.disk_on, 1u);
        if (g_rec.sys.spawn(rec_disk, NULL) != 0) { g_rec.disk_on = 0u; g_rec.alone = 1u; g_rec.sys.usage = NULL; g_rec.sys.name = NULL; g_rec.sys.cores = NULL; g_rec.sys.state = NULL;
                                                    g_rec.sys.soc = NULL; g_rec.sys.core = NULL; g_rec.sys.power = NULL; g_rec.sys.cpu_temp = NULL; }     /* those only in a thread */
    }
    if (g_rec.sense_on) {                           /* the other one never came back out of a call: without it */
        g_rec.hung = 1u;
    } else if (g_rec.sys.now_us) {
        fs_begin(g_rec.s, &g_rec.sys, REC_SAV);
        g_rec.s->game = (uint32_t)g_st.game_pid;
        for (uint32_t k = 0u; k < FS_N; k++) if (g_rec.s->at[k] == 'y') { rec_sense_go(); break; }     /* else it has nothing to do before the new ones may be tried */
    }
    g_rec.begun = 1u;
    snprintf(b, sizeof(b), "{\"what\":\"begin\",\"version\":\"%s\",\"build\":%u,\"runtime\":\"%s\",\"fw\":\"%x.%02x\",\"pro\":%d,\"pid\":%d,\"our_pid\":%u,\"title\":\"%s\",\"hz120\":%d,\"protected\":%d,\"measure\":%u}",
             VT_VERSION, xom_fg_build_id(), g_fg_runtime, g_st.fw_ver >> 24, g_st.fw_ver >> 16 & 0xffu, g_st.is_pro, g_st.game_pid, g_rec.sys.pid, g_st.title_id, g_st.hz120_active, g_st.xom_mode, g_st.cfg.fg_measure);
    rec_text(FR_T_TEXT, b, now);
    rec_settings(now);
    {
        uint32_t c[3];
        rec_tv_cost(c);
        snprintf(b, sizeof(b), "{\"what\":\"tv_before\",\"n\":%u,\"us\":%u,\"worst_us\":%u}", c[0], c[1], c[2]);     /* since ViceTuner began */
        rec_text(FR_T_TEXT, b, now);
        g_rec.tv_n = c[0]; g_rec.tv_us = c[1];
    }
    say_all_to_rec();
    say_rec(TV_ALL, "ViceLua Tuner. Session log: recording.\nStops automatically when the game closes.");
    if (g_io.log_fn) g_io.log_fn("INFO", "fg_record: on");
}
static void rec_end(uint32_t why, unsigned long now) {
    char b[160];
    g_rec.want = 0u;
    if (rec_on() || why == REC_ALONE) g_rec.why = why;      /* a game that closes without a recording ends none: the page would say so, over why the last one did */
    if (!rec_on()) return;
    if (g_fg_trace.active) fg_trace_save(&g_fg_trace, now);
    fg_trace_tee(&g_fg_trace, now);
    g_fg_trace.more = NULL;
    fg2_flush(g_rec.g, g_rec.f, now);
    if (g_io.log_fn) g_io.log_fn("INFO", "fg_record: off (%s) after %lu s, %u KiB, %u marks", REC_WHY[why], (now - g_rec.f->begin_ms) / 1000u, FR_GET(g_rec.f->bytes) / 1024u, g_rec.marks);
    snprintf(b, sizeof(b), "{\"what\":\"end\",\"why\":%u,\"marks\":%u,\"lost\":%u}", why, g_rec.marks, g_rec.f->lost);
    rec_text(FR_T_TEXT, b, now);
    fr_end(g_rec.f, now);
    g_rec.last_ms = (uint32_t)(now - g_rec.f->begin_ms);
    g_rec.begun = 0u;
    FR_PUT(g_rec.s->quit, 1u);
    FR_PUT(g_rec.over, 1u);
    if (g_rec.alone) fr_disk_turn(g_rec.f, now);
    if (why == REC_DISK) snprintf(b, sizeof(b), "ViceLua Tuner. Recording interrupted.\nCould not write to console storage.");       /* how much of it is there nobody knows */
    else if (g_rec.last_ms < 60000u) snprintf(b, sizeof(b), "ViceLua Tuner. Recording saved: under a minute.\n%s", REC_WHY[why]);
    else snprintf(b, sizeof(b), "ViceLua Tuner. Recording saved: %u min.\n%s", (g_rec.last_ms + 30000u) / 60000u, REC_WHY[why]);
    say_rec(why == REC_BY_HIM || why == REC_CLOSED ? TV_ALL : TV_MATTERS, b);
}
/* fg_record=N came in. */
static void rec_ask(uint32_t v, unsigned long now) {
    if (!v) { rec_end(REC_BY_HIM, now); return; }
    if (g_rec.want) return;
    g_rec.want = 1u;
    g_rec.wait_ms = now;
}
/* "Marcar este momento" on the page, or L1 + R1 + right. 0 = nothing is being recorded. */
int vt_bridge_mark(int pad) {
    const unsigned long now = now_ms();
    char b[256];
    if (!rec_on()) return 0;
    if (g_rec.mark_ms && now - g_rec.mark_ms < REC_APART_MS) return 1;
    g_rec.mark_ms = now ? now : 1u;
    g_rec.marks++;
    snprintf(b, sizeof(b), "{\"n\":%u,\"pad\":%d,\"ix\":%u,\"fps\":%.1f,\"world\":%d,\"height\":%u,\"copies\":%u,\"trial\":%u,\"lag_us\":%u}", g_rec.marks, pad, g_fg_trace.ix, (double)g_st.live_fps,
             he_plays(), g_draw_h, g_fg_copy.live, 0u, g_st.fg_lag_us);
    rec_text(FR_T_MARK, b, now);
    fg2_details(g_rec.g, g_rec.f, now);
    fr_seal(g_rec.f, now);
    if (g_st.cfg.fg_record_grab && !fg_grab_active()) fg_grab_ask(1u, now);     /* a request in the middle of one would begin it anew */
    snprintf(b, sizeof(b), "ViceLua Tuner. Recording: moment %u marked.", g_rec.marks);
    say_rec(pad ? TV_MATTERS : TV_ALL, b);
    return 1;
}

/* ---- in between ---- */
/* A look at the game has just been good. */
static void rec_look(unsigned long now) {
    const uint32_t from = rec_us();
    const uint32_t gap = g_rec.g->look_ms ? (uint32_t)(now - g_rec.g->look_ms) : 0u;
    uint32_t us;
    g_rec.g->pid = (uint32_t)g_st.game_pid;
    fg2_look(g_rec.g, g_rec.f, &g_fg_trace, &g_rec.more, g_st.game_base, g_st.game_base + vt_profile_get()->vt_pad_btn_rva, now);
    us = rec_us() - from;
    g_rec.g->looks++;
    g_rec.g->us += us;
    g_rec.g->worst_us = us > g_rec.g->worst_us ? us : g_rec.g->worst_us;
    g_rec.g->gap_ms = gap > g_rec.g->gap_ms ? gap : g_rec.g->gap_ms;
}
static void rec_recorders(void) {                   /* the threads that record the upscaler: from the pointer our own notes in the game have (fg_copy.h) to their number */
    const uint64_t self = g_fg_copy_now.self;
    uint64_t p = 0ull;
    uint32_t k, tid = 0u;
    if (!g_fg_layer_buf || !(self >> 32) || (self & 7u) || g_rec.selves >= 4u) return;
    for (k = 0u; k < g_rec.selves; k++) if (g_rec.self[k] == self) return;
    g_rec.self[g_rec.selves] = self;
    if (fg2_read(g_rec.g, self + 0x10u, &p, 8u) && (p >> 32) && !(p & 7u) && far_ram(NULL, p, 4u) && fg2_read(g_rec.g, p, &tid, 4u)) FR_PUT(g_rec.s->rec[g_rec.selves], tid);
    g_rec.selves++;
}
static void rec_second(unsigned long now) {
    struct fg2_second s;
    memset(&s, 0, sizeof(s));
    s.fps_x100 = (uint16_t)(g_st.live_fps > 0.0f && g_st.live_fps < 600.0f ? g_st.live_fps * 100.0f : 0.0f);
    s.height = (uint16_t)g_draw_h;
    s.world = (uint8_t)he_plays();
    s.copies = (uint8_t)g_fg_copy.live; s.copies_state = (uint8_t)g_st.fg_copy_state;
#ifdef VT_HAS_SHKIT
    s.shaders = (uint8_t)g_fg_sh.open; s.masks = (uint8_t)g_fg_ui.state;
#endif
    s.queue = (uint8_t)(g_fg_qt.on ? g_fg_qt.queue : FG_LANE_ALWAYS);
    s.pace = (uint8_t)(fg_pace_now(&g_st) | fg_keep_said());
    s.focus = (uint8_t)(g_st.fg_copy_state == FG_COPY_S_OTHER);
    s.how = (uint8_t)((g_fg_trace.active ? 1u : 0u) | (g_st.xom_mode ? 2u : 0u) | (g_st.xom_fg_active ? 4u : 0u));
    g_rec.g->pid = (uint32_t)g_st.game_pid;
    if (g_rec.sys.now_us && g_rec.sys.usage) rec_recorders();       /* only the look at the threads wants their numbers */
    fg2_a_second(g_rec.g, g_rec.f, &g_fg_trace, &g_rec.more, g_st.game_base, g_fg_q_table, vt_profile_get()->taa2u_rva == VR_FN && g_st.xom_mode, &s, now);
    rec_settings(now);
    rec_told_others(now);
    if (g_rec.sys.now_us && !g_rec.hung) {
        FR_PUT(g_rec.s->game, (uint32_t)g_st.game_pid);
        FR_PUT(g_rec.s->heat[0], (uint32_t)(g_st.cpu_temp_c > 0 ? g_st.cpu_temp_c : 0));
        FR_PUT(g_rec.s->heat[1], (uint32_t)(g_st.soc_temp_c > 0 ? g_st.soc_temp_c : 0));
    }
}
static void rec_poll(void) {
    const unsigned long now = now_ms();
    uint32_t from, us, h, k;
    if (!g_rec.want && !g_rec.begun) {
        if (g_rec.alone && g_rec.f && g_rec.f->head != g_rec.f->tail) fr_disk_turn(g_rec.f, now);
        return;
    }
    if (!rec_on()) {
        if (g_st.game_attached && g_io.read_mem) rec_begin(now);
        else if (now - g_rec.wait_ms >= REC_WAIT_MS) rec_end(REC_ALONE, now);
        return;
    }
    from = rec_us();
    for (h = g_rec.s->head, k = 0u; h != FR_GET(g_rec.s->tail) && k < 8u; k++) {
        const struct fs_out *o = &g_rec.s->out[h % FS_OUTS];
        fr_put(g_rec.f, o->type, o->b, o->len, o->at, now);
        FR_PUT(g_rec.s->head, ++h);
    }
    if (now - g_rec.sec_ms >= 1000u) {
        g_rec.sec_ms = now - g_rec.sec_ms < 2000u ? g_rec.sec_ms + 1000u : now;
        rec_second(now);
    }
    if (g_rec.s) FR_PUT(g_rec.s->may_try, 0u);      /* a call that this console has never answered is not made (fg_rec_sys.h) */
    fr_tick(g_rec.f, now);
    us = rec_us() - from;
    g_rec.g->us += us;
    g_rec.g->worst_us = us > g_rec.g->worst_us ? us : g_rec.g->worst_us;
    if (g_rec.alone) {
        if (g_rec.sys.now_us) fs_turn(g_rec.s, now);
        fr_disk_turn(g_rec.f, now);
    }
    if (fr_over(g_rec.f)) { k = FR_GET(g_rec.f->state); rec_end(k == FR_D_FULL ? REC_FULL : k == FR_D_LOW ? REC_LOW : REC_DISK, now); }
    else if (now - g_rec.f->begin_ms >= REC_MOST_MS) rec_end(REC_HOURS, now);
}

/* ---- the page ---- */
static void rec_size(char *b, size_t cap, uint32_t ms, uint32_t bytes) {
    snprintf(b, cap, "%u %s, %u.%u MB", ms < 60000u ? ms / 1000u : ms / 60000u, ms < 60000u ? "s" : "min", bytes / 1000000u, bytes % 1000000u / 100000u);
}
int vt_bridge_rec_json(char *buf, size_t cap) {
    const unsigned long now = now_ms();
    char say[256] = "", size[48];
    const uint32_t bytes = g_rec.f ? FR_GET(g_rec.f->bytes) : 0u, ms = rec_on() ? (uint32_t)(now - g_rec.f->begin_ms) : g_rec.last_ms;
    rec_size(size, sizeof(size), ms, bytes);
    if (rec_on()) snprintf(say, sizeof(say), "Recording: %s. Stops automatically when the game closes or after 3 hours.", size);
    else if (g_rec.want) snprintf(say, sizeof(say), g_st.game_attached ? "Console storage is still finishing the previous recording." : "Starts recording when you launch the game.");
    else if (g_rec.why == REC_ALONE) snprintf(say, sizeof(say), "%s", REC_WHY[REC_ALONE]);
    else if (g_rec.last_ms || g_rec.why) snprintf(say, sizeof(say), "%s%s%s%s", g_rec.last_ms ? "Last recording: " : "", g_rec.last_ms ? size : "", g_rec.last_ms ? ". " : "", REC_WHY[g_rec.why]);
    return snprintf(buf, cap, "{\"on\":%u,\"s\":%u,\"bytes\":%u,\"marks\":%u,\"grab\":%u,\"lost\":%u,\"new\":%u,\"say\":\"%s\"}", rec_on() ? 2u : g_rec.want ? 1u : 0u, ms / 1000u, bytes, g_rec.marks, g_st.cfg.fg_record_grab,
                    g_rec.f ? g_rec.f->lost : 0u, 0u, say);
}
/* The recordings that are there. The one being written cannot be fetched: a read of it could make a look wait for the disk. */
static int rec_busy(uint32_t k) { return (rec_on() || FR_GET(g_rec.disk_on)) && g_rec.f && FR_GET(g_rec.f->file) == k; }
int vt_bridge_rec_files(char *buf, size_t cap) {
    uint32_t k, bytes, from;
    int n = snprintf(buf, cap, "{\"on\":%u,\"part\":%u,\"files\":[", rec_on() ? 1u : 0u, VT_GRAB_PIECE), any = 0;
    for (k = 0u; k < 2u && n > 0 && (size_t)n < cap; k++) {
        if (rec_busy(k)) { n += snprintf(buf + n, cap - (size_t)n, "%s{\"n\":%u,\"from\":%u,\"bytes\":%u,\"open\":1}", any++ ? "," : "", k + 1u, g_rec.f->session, FR_GET(g_rec.f->bytes)); continue; }
        if ((from = fr_look_at(REC_FILE(k), &bytes))) n += snprintf(buf + n, cap - (size_t)n, "%s{\"n\":%u,\"from\":%u,\"bytes\":%u,\"open\":0}", any++ ? "," : "", k + 1u, from, bytes);
    }
    if (n > 0 && (size_t)n < cap) n += snprintf(buf + n, cap - (size_t)n, "]}");
    return n;
}
const char *vt_bridge_rec_file(uint32_t n) { return n - 1u < 2u && !rec_busy(n - 1u) ? REC_FILE(n - 1u) : "/dev/null/none"; }
