/* test_fg_join.h -- all of it at the same time, as on his evenings: the recorder, the answers on the TV, the page that a phone asks every second (the real server of
 * vt_web.c over a real connection) and the quick steps at the beginning of a game, with a look every 11 ms and everything at its price on the console. What only the
 * whole can break: the time between two looks at the masks (their loan is 300 ms), and the size of
 * what the page gets. Included by test_fg_daemon.h, behind test_fg_record.h. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#define vt_web_start jw_start
#define vt_web_poll  jw_poll
#define vt_web_stop  jw_stop
#define vt_web_get_local_ip jw_ip
#include "vt_web.c"
#undef vt_web_start
#undef vt_web_poll
#undef vt_web_stop
#undef vt_web_get_local_ip
extern uint32_t vt_bridge_test_ui_gap;                  /* us: the longest between two looks at the masks */

static int      jn_srv = -1, jn_port;
static uint32_t jn_page, jn_gets, jn_most, jn_frames, jn_said;
static ino_t    jn_ino;                                 /* the settings were written: 10 ms */
/* One request and its whole answer. b: the body. */
static size_t jn_ask(const char *req, char *b, size_t cap) {
    struct sockaddr_in a;
    static char all[70000];
    size_t n = 0u;
    ssize_t r;
    char *p;
    const int f = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)jn_port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(f >= 0 && connect(f, (struct sockaddr *)&a, sizeof(a)) == 0 && send(f, req, strlen(req), 0) == (ssize_t)strlen(req));
    assert(jw_poll(jn_srv, fd_st, 200) == 0);
    while (n < sizeof(all) - 1u && (r = recv(f, all + n, sizeof(all) - 1u - n, 0)) > 0) n += (size_t)r;
    close(f);
    all[n] = 0;
    p = strstr(all, "\r\n\r\n");
    assert(p && strncmp(all, "HTTP/1.1 200 OK", 15u) == 0);
    n -= (size_t)(p + 4 - all);
    assert(n < cap);
    memcpy(b, p + 4, n + 1u);
    return n;
}
static void jn_phone(void) {                            /* what the page asks every second: whole, and every part of it there */
    static char j[70000];
    const size_t n = jn_ask("GET /api/status HTTP/1.1\r\nHost: x\r\n\r\n", j, sizeof(j));
    int deep = 0, str = 0;
    size_t i;
    for (i = 0u; i < n; i++) {
        if (j[i] == '"' && (!i || j[i - 1u] != '\\')) str = !str;
        else if (!str) deep += j[i] == '{' || j[i] == '[' ? 1 : j[i] == '}' || j[i] == ']' ? -1 : 0;
        assert(deep > 0 || i == n - 1u);
    }
    assert(!deep && !str && strstr(j, "{\"say\":{") && strstr(j, "\"rec\":{") && strstr(j, "\"trials\":{") && strstr(j, "\"ui\":") && strstr(j, "\"copy\":{") && !strstr(j, "\"measure\":null") && !strstr(j, "\"rec\":null"));
    jn_most = n > jn_most ? (uint32_t)n : jn_most;
    jn_gets++;
    if (getenv("JN_DUMP")) { char p[300]; FILE *o; snprintf(p, sizeof(p), "%s/%u.json", getenv("JN_DUMP"), jn_gets); if ((o = fopen(p, "w"))) { fwrite(j, 1, n, o); fclose(o); } }       /* to look at the page with */
}
static uint32_t jn_clock(void) { return (uint32_t)vt_bridge_test_ms * 1000u + rc_cost; }
static int jn_wr(uint64_t a, const uint8_t *d, uint32_t n) { rc_cost += 13u + n / 1024u; return ev_wr(a, d, n); }
static void jn_turn(void) {
    struct stat st;
    vt_bridge_poll(0);
    if (stat(fd_path, &st) == 0 && st.st_ino != jn_ino) { jn_ino = st.st_ino; rc_cost += 10000u; }
}
static void jn_each(void) {                             /* a frame of the game: two looks here and one of fq_frames */
    vt_bridge_test_ms -= 22u;
    jn_turn(); vt_bridge_test_ms += 11u;
    if (jn_page && jn_frames % 30u == 7u) { jn_phone(); rc_cost += 3000u; }      /* and the page's answer takes its time */
    jn_turn(); vt_bridge_test_ms += 11u;
    jn_frames++;
    ev_each();
}
static void jn_begin(uint32_t notice_us) {
    rc_begin();
    fd_more_wr = jn_wr;
    rc_cost = 0u; rc_cost_on = 1u; jn_ino = 0; jn_frames = jn_gets = jn_most = 0u; fd_notice_us = notice_us + 10000u; fd_notice_to = &rc_cost;       /* at the worst that his log shows: a notice 13 ms, and its line on the disk 10 */
    jn_said = fd_said_n;
    vt_bridge_test_us = jn_clock;
    fq_each = jn_each;
    if (jn_srv < 0) { for (jn_port = 36300; (jn_srv = jw_start((uint16_t)jn_port)) < 0; jn_port++) assert(jn_port < 36400); }
}
static void jn_end(void) { rc_cost_on = 0u; jn_page = 0u; rc_end(); }

/* What he reads: how many trials there are, before the first; nothing on trial while he is asked to save; and why a recording ended, also after a game without one. */
static ssize_t jn_no_disk(int f, const void *b, size_t n, off_t o) { (void)f; (void)b; (void)n; (void)o; return -1; }
static void test_fg_join_words(void) {
    uint32_t s;
    jn_begin(13000u);
    ev_his(3u);
    fd_post("fg_record", "1");
    ev_open();
    for (s = 1u; s < 28u; s++) {
        fq_play(1u);
    }
    assert(strstr(rc_said, "Registro completo: grabando"));
    fd_post("fg_record", "0"); fq_play(10u);
    assert(strstr(rc_said, "Registro guardado: menos de un minuto.") && rc_json("lo pediste"));
    ev_close(); vt_bridge_test_ms += 1000u; vt_bridge_poll(0);
    assert(rc_json("lo pediste") && !rc_json("al cerrar el juego"));
    rc_quiet();
    vt_bridge_test_rec_disk(jn_no_disk, NULL, NULL);
    fd_post("fg_record", "1"); ev_open(); fq_play(40u);
    assert(strstr(rc_said, "El registro se cortó.") && !strstr(rc_said, "guardado") && rc_json("no se pudo escribir"));
    ev_close(); vt_bridge_test_ms += 1000u; vt_bridge_poll(0);
    assert(rc_json("no se pudo escribir"));
    vt_bridge_test_rec_disk(NULL, NULL, NULL);
    jn_end();
}
/* Everything proven, and then the same with a console that needs 100 ms for each notice, while he changes something every five seconds and marks moments. */
static void test_fg_join_normal(void) {
    const struct vt_config *c;
    uint32_t k, s, f, reads[2], n, most = 0u;
    jn_begin(13000u);
    ev_his(3u);
    c = vt_bridge_config();
    fq_each = jn_each;
    for (k = 0u; k < 4u; k++) {                         /* alone; with the page; with page and recorder; those, a slow console and his hands on everything */
        uint32_t in[4] = { 0u };
        unsigned long t0;
        fd_busy = 10u;                                  /* the thread's object is empty in nine looks of ten, as on the console */
        jn_page = k > 0u;
        fd_notice_us = k == 3u ? 110000u : 23000u;
        if (k >= 2u) fd_post("fg_record", "1");
        rc_new = 0u; rc_saves = 0u; rc_saves_at = fd_said_n;
        ev_open();
        t0 = vt_bridge_test_ms;
        n = fd_reads; most = 0u;
        for (f = 0u; f < 60u * 30u; f++) {
            if (f == 60u) vt_bridge_test_ui_gap = 0u;
            if (f % 30u == 0u) { most = fd_reads - n > most ? fd_reads - n : most; n = fd_reads; }
            if (k == 3u && f % 150u == 75u) { fd_post("shortcuts", f % 300u == 75u ? "0" : "1"); if (f % 300u != 75u) vt_bridge_mark(0); }
            fq_frames(1u);
            rc_count_saves();
            if (!in[0] && FQ_LANE->queue == 0x2fu) in[0] = (uint32_t)(vt_bridge_test_ms - t0);
            if (!in[1] && fd_json("\"live\":4")) in[1] = (uint32_t)(vt_bridge_test_ms - t0);
            if (!in[2] && im_open() == 7u) in[2] = (uint32_t)(vt_bridge_test_ms - t0);
            if (!in[3] && ub_words() == 54u && im_open()) in[3] = (uint32_t)(vt_bridge_test_ms - t0);
        }
        n = fd_reads; fq_play(30u); reads[0] = (fd_reads - n) / 30u;
        for (s = 0u; s < 200u && k < 2u && !fq_trace_has("Descansa"); s++) fq_play(1u);
        n = fd_reads; fq_play(30u); reads[1] = (fd_reads - n) / 30u;
        printf("  a normal evening%s: queue %.1f s, copies %.1f, whole image %.1f, packets of the masks %.1f; reads a second %u at most at the beginning, %u after a minute, %u later; longest between two looks at the masks %u ms\n",
               k == 0u ? ", alone" : k == 1u ? " with the page" : k == 2u ? " with page and recorder" : " with a slow console and changes all the time", in[0] / 1000.0, in[1] / 1000.0, in[2] / 1000.0, in[3] / 1000.0, most, reads[0], reads[1], vt_bridge_test_ui_gap / 1000u);
        assert(in[0] && in[1] && in[2] && in[3] && in[1] <= 14000u && in[2] <= in[1] + 1000u);
        assert(!rc_saves && !rc_new && ev_all(c) && vt_bridge_test_ui_gap < (k == 3u ? 250000u : 100000u));
        ev_close();
        if (k >= 2u) fq_each = ev_each, vt_bridge_test_ms += 1000u, vt_bridge_poll(0), fq_each = jn_each;
    }
    fd_busy = 0u;
    jn_end();
}
/* The recording has the state of the short line once a second where the GPU is behind, and every pair (fg_keep.h). */
