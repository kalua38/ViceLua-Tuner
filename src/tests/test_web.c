/* The page's server with real connections on this computer: what a phone that says nothing, says half of it, or stops reading does to everything else.
 * cc -DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/vt src/tests/test_web.c src/vt/vt_web.c src/vt/vt_config.c src/vt/vt_timecycle.c src/vt/vt_camera.c src/core/build_profile.c -lpthread */
#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "vt_web.h"

static unsigned long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static unsigned long g_last, g_most, g_looks;
unsigned long vt_bridge_trace_look(void) {
    unsigned long n = ms();
    if (g_last && n - g_last > g_most) g_most = n - g_last;
    g_last = n; g_looks++;
    return n;
}
void vt_bridge_trace_cut(unsigned long a, unsigned long b, unsigned long c, int d) { (void)a; (void)b; (void)c; (void)d; }
const char *vt_bridge_trace_file(void) { return "/dev/null"; }
const char *vt_bridge_edges_file(void) { return "/dev/null"; }
const char *vt_bridge_grab_file(void) { return "/dev/null"; }
#define J(n) int vt_bridge_##n##_json(char *b, size_t c); int vt_bridge_##n##_json(char *b, size_t c) { return snprintf(b, c, "null"); }
J(grab) J(copy) J(session) J(trace) J(edges) J(look) J(tint) J(rate) J(lag) J(tune) J(keep) J(gfx) J(gain) J(layer) J(render) J(image) J(ui) J(trials) J(rec) J(say) J(best) J(start) J(view)
int vt_bridge_rec_files(char *b, size_t c); int vt_bridge_rec_files(char *b, size_t c) { return snprintf(b, c, "{}"); }
void vt_bridge_say_key(const char *k); void vt_bridge_say_key(const char *k) { (void)k; }
int vt_bridge_mark(int pad); int vt_bridge_mark(int pad) { (void)pad; return 0; }
const char *vt_bridge_rec_file(uint32_t n); const char *vt_bridge_rec_file(uint32_t n) { (void)n; return "/dev/null/none"; }
int vt_bridge_diagnostics_json(char *b, size_t c, int d) { (void)d; return snprintf(b, c, "{}"); }

static int g_port, g_srv, g_saved;
static struct vt_state g_s;
static void saved(struct vt_state *s) { (void)s; g_saved++; }
static int dial(int rcvbuf) {
    struct sockaddr_in a;
    int f = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)g_port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (rcvbuf) setsockopt(f, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    assert(connect(f, (struct sockaddr *)&a, sizeof(a)) == 0);
    return f;
}
/* Serves until nobody has asked for anything for 60 ms. Returns the ms the longest single turn took; g_most: the longest time without a look at the game. */
static unsigned long serve(void) {
    unsigned long worst = 0, idle = ms();
    g_last = ms(); g_most = 0;
    while (ms() - idle < 60) {
        unsigned long t = ms(), d;
        assert(vt_web_poll(g_srv, &g_s, 12) == 0);
        d = ms() - t; 
        (void)vt_bridge_trace_look();
        if (d > worst) worst = d;
        if (d > 30) idle = ms();
    }
    return worst;
}
static char g_get[90000];
static size_t slurp(int f) { size_t n = 0; ssize_t r; while (n < sizeof(g_get) - 1 && (r = recv(f, g_get + n, sizeof(g_get) - 1 - n, 0)) > 0) n += (size_t)r; g_get[n] = 0; return n; }
struct slow { int f; const char *a, *b; unsigned nap; };
static void *slowly(void *p) { struct slow *s = p; send(s->f, s->a, strlen(s->a), 0); usleep(s->nap * 1000u); if (s->b) send(s->f, s->b, strlen(s->b), 0); else shutdown(s->f, SHUT_WR); return NULL; }
static int bad;
#define WANT(x) do { if (!(x)) { printf("  NOT: %s\n", #x); bad++; } } while (0)

int main(void) {
    unsigned long w;
    int a, b, c, i;
    pthread_t t;
    signal(SIGPIPE, SIG_IGN);
    for (g_port = 36160; (g_srv = vt_web_start((uint16_t)g_port)) < 0; g_port++) assert(g_port < 36260);
    vt_config_defaults(&g_s.cfg); vt_sliders_from_preset(&g_s.sliders, 0u);
    g_s.on_config_save = saved;

    a = dial(0); w = serve(); close(a);
    printf("one silent connection: a turn of %lu ms, %lu ms without a look\n", w, g_most);
    WANT(g_most <= 40);
    a = dial(0); b = dial(0); c = dial(0); send(c, "GET /api/look HTTP/1.1\r\n\r\n", 26, 0);
    { unsigned long from = ms(); w = serve(); printf("two silent ones and then a real request: served in %lu ms, %lu ms without a look\n", ms() - from - 60, g_most); WANT(ms() - from < 700); }
    WANT(g_most <= 40); slurp(c); WANT(strstr(g_get, "404 Not Found")); close(a); close(b); close(c);

    a = dial(0);        /* a request that never ends, a byte at a time */
    { struct slow s = { a, "POST /api/config HTTP/1.1\r\nContent-Length: 4000\r\n\r\nfps", NULL, 0 }; send(a, s.a, strlen(s.a), 0); }
    { unsigned long from = ms(); int k; pthread_t p; struct slow s = { a, "=", "3", 900 }; pthread_create(&p, NULL, slowly, &s); w = serve(); k = (int)(ms() - from); pthread_join(p, NULL);
      printf("half a request that drips: %d ms\n", k - 60); WANT(k < 2400); }
    WANT(g_saved == 0 && g_s.cfg.fps == 30u); close(a);

    a = dial(0);        /* cut in the middle of a number: lod_scale=80 */
    { struct slow s = { a, "POST /api/config HTTP/1.1\r\nContent-Length: 12\r\n\r\nlod_scale=8", NULL, 20 }; pthread_create(&t, NULL, slowly, &s); serve(); pthread_join(t, NULL); }
    printf("a cut request: lod_scale=%u, saved %d times\n", g_s.cfg.lod_scale, g_saved); WANT(g_s.cfg.lod_scale == 0u && g_saved == 0); close(a);
    g_s.cfg.lod_scale = 0u; g_saved = 0;
    a = dial(0);        /* the head in two pieces */
    { struct slow s = { a, "POST /api/config HTTP/1.1\r\nContent-Le", "ngth: 12\r\n\r\nlod_scale=80", 80 }; pthread_create(&t, NULL, slowly, &s); serve(); pthread_join(t, NULL); }
    printf("a head in two pieces: lod_scale=%u, saved %d times\n", g_s.cfg.lod_scale, g_saved); WANT(g_s.cfg.lod_scale == 80u && g_saved == 1); close(a);

    a = dial(2048); i = 2048; setsockopt(a, SOL_SOCKET, SO_RCVBUF, &i, sizeof(i));       /* asks for the page and reads nothing */
    { int k; int v = 4096; setsockopt(g_srv, SOL_SOCKET, SO_SNDBUF, &v, sizeof(v)); close(a); a = dial(2048); send(a, "GET / HTTP/1.1\r\n\r\n", 18, 0); w = serve(); k = (int)w;
      printf("a phone that stops reading: a turn of %d ms, %lu ms without a look\n", k, g_most); WANT(g_most <= 40 && k < 3500); }
    close(a);
    a = dial(0); send(a, "GET / HTTP/1.1\r\n\r\n", 18, 0);
    { struct slow s = { a, "", "", 1 }; (void)s; pthread_t p; static size_t got; got = 0; extern void *reader(void *); static int fd; fd = a; pthread_create(&p, NULL, reader, &fd); serve(); void *r; pthread_join(p, &r); got = (size_t)r;
      printf("the page, whole: %zu bytes, %lu ms without a look\n", got, g_most); WANT(got > 30000 && strstr(g_get, "200 OK") && g_most <= 40); }
    close(a);
    printf(bad ? "%d WRONG\n" : "test_web: all good\n", bad);
    return bad != 0;
}
void *reader(void *p) { return (void *)slurp(*(int *)p); }
