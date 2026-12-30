/* test_fg_record.h -- fg_record= (vt/fg_rec.h, fg_rec_sys.h, fg_rec_game.h, fg_rec_bridge.h): the file, a full disk, a power cut, calls of the system that fail or never come
 * back, the letters on the disk, an evening of six hours, and that nobody waits for it. Included by test_fg_daemon.h, behind test_fg_evening.h. */
#include <pthread.h>
#include "fg_rec_game.h"
#include "fg_rec_sys.h"
extern const char *vt_bridge_test_rec[3];
extern void vt_bridge_test_rec_disk(ssize_t (*w)(int, const void *, size_t, off_t), int (*s)(int), uint64_t (*f)(const char *));
extern int  vt_bridge_mark(int pad), vt_bridge_rec_json(char *b, size_t n), vt_bridge_rec_files(char *b, size_t n);
extern const char *vt_bridge_rec_file(uint32_t n);
static char rc_path[3][160];

/* ---- a console that says things about itself ---- */
#define RC_THREADS 900u
static uint64_t rc_us = 5000000ull;             /* its clock, us */
static uint32_t rc_calls[FS_N], rc_fail, rc_slow_us, rc_slow_k = FS_N, rc_die = FS_N, rc_new;           /* rc_fail: bits, these answer with an error */
static uint32_t rc_marks_checked;
static char rc_letter(uint32_t k) {
    char b[16] = "";
    int fd = open(rc_path[2], O_RDONLY), n = fd < 0 ? 0 : (int)read(fd, b, 15);
    if (fd >= 0) close(fd);
    return n > (int)(2u + k) ? b[2u + k] : '?';
}
static uint32_t rc_strict;                      /* through the bridge a call that is new never comes at all */
static int rc_in(uint32_t k) {                  /* before anything: the letter is on the disk */
    const char c = rc_letter(k);
    assert(c == 't' || c == 'y');
    assert(c != 't' || !rc_strict);
    rc_new += c == 't';
    rc_marks_checked++;
    rc_calls[k]++;
    if (k == rc_slow_k) rc_us += rc_slow_us;
    return rc_fail >> k & 1u ? -7 : 0;
}
/* thread 100+k: 0..15 idle, 16 fg_pace, 17 ours, 18.. 217 the game's, the rest the system's */
static uint32_t rc_game = 77u;
static uint32_t rc_owner(uint32_t k) { return k < 16u ? 10u : k == 17u ? 4242u : k < 218u ? rc_game : 50u + k / 40u; }
static uint32_t rc_load(uint32_t k) { return k == 13u ? 0u : k < 16u ? 4000u + k * 100u : k == 16u ? 210u : k == 17u ? 30u : k == 40u ? 9650u : k < 60u ? 900u - k : k < 218u ? k % 7u : k == 500u ? 333u : k % 3u; }        /* 1/10000 */
static int rc_usage(void *list, int32_t *n) {
    struct fs_row *r = (struct fs_row *)list;
    uint32_t k;
    if (rc_in(FS_USAGE)) return -7;
    assert(*n == (int32_t)FS_MAX);
    for (k = 0u; k < RC_THREADS; k++) {
        const uint64_t ns = rc_us * rc_load(k) / 10u;                          /* us * load/10000 * 1000 */
        r[k] = (struct fs_row){ rc_owner(k), 100u + k, (int64_t)(ns * 3u / 4u / 1000000000ull), (int64_t)(ns * 3u / 4u % 1000000000ull), (int64_t)(ns / 4u / 1000000000ull), (int64_t)(ns / 4u % 1000000000ull) };
    }
    if (rc_calls[FS_USAGE] % 5u == 0u) { struct fs_row x = r[30]; r[30] = r[700]; r[700] = x; }     /* not always the same order */
    *n = (int32_t)RC_THREADS;
    return 0;
}
static int rc_name(uint32_t tid, char *b) {
    const uint32_t k = tid - 100u;
    if (rc_in(FS_NAME)) return -7;
    if (k == 13u) strcpy(b, "SceIdleCpuRv"); else if (k < 16u) snprintf(b, 32u, "SceIdleCpu%u", k); else if (k == 16u) strcpy(b, "fg_pace"); else if (k == 40u) strcpy(b, "[GTA] Render"); else snprintf(b, 32u, "thread %u", k);
    return 0;
}
static int rc_cores(uint32_t tid, uint64_t m[2]) { if (rc_in(FS_CORES)) return -7; m[0] = tid == 116u ? 0x20u : 0x1fffu; return 0; }
static uint32_t rc_moved = 8u;
static int rc_state(uint32_t pid, uint8_t *b, size_t *len) {
    if (pid != 4242u) rc_game = pid;
    const uint32_t size = 1088u + rc_moved, shift = 600u + rc_moved;
    uint32_t k, n = 0u;
    if (rc_in(FS_STATE)) return -7;
    for (k = 0u; k < RC_THREADS; k++) {
        uint8_t *p = b + n * size;
        uint32_t v;
        if (rc_owner(k) != pid) continue;
        assert((n + 1u) * size <= *len);
        memset(p, 0, size);
        memcpy(p, &size, 4u); memcpy(p + 72, &pid, 4u); v = 100u + k; memcpy(p + shift, &v, 4u);
        p[388] = k == 40u ? 2 : 3; p[392] = k == 40u ? 4 : 255; p[393] = 4; p[shift + 5u] = 88u;
        memcpy(p + 411, "umtxn", 6u);
        v = (uint32_t)(rc_us / 1000u); memcpy(p + shift + 136u, &v, 4u); memcpy(p + shift + 144u, &v, 4u);
        n++;
    }
    *len = (size_t)n * size;
    return 0;
}
static int rc_soc(uint32_t *v) { if (rc_in(FS_SOC)) return -7; for (uint32_t k = 0u; k < 26u; k++) v[k] = 100u * k; v[20] = 2230u; return 0; }
static int rc_core(int *v) { if (rc_in(FS_CORE)) return -7; for (uint32_t k = 0u; k < 16u; k++) v[k] = 3500; return 0; }
static int rc_power(void *b) { if (rc_in(FS_POWER)) return -7; for (uint32_t k = 0u; k < 28u; k++) ((uint32_t *)b)[k] = 1000u * k; return 0; }
static int rc_cpu(int *c) { if (rc_in(FS_TEMP)) return -7; *c = 71; return 0; }
static int rc_soct(int w, int *c) { (void)w; *c = 66; return 0; }
static uint32_t rc_tid(void) { return 117u; }
static uint64_t rc_now(void) { return rc_us; }
static struct fs_sys rc_sys = { rc_usage, rc_name, rc_cores, rc_state, rc_soc, rc_core, rc_power, rc_cpu, rc_soct, rc_tid, rc_now, NULL, NULL, 4242u };

/* ---- reading it back ---- */
struct rc_seen { uint32_t blocks, bad, gaps, n[32], last_ms, most, bytes, off_late; uint8_t *trace; uint32_t trace_n, trace_seq; char end[200]; };
static uint8_t *rc_load_file(const char *path, uint32_t *n) {
    struct stat st;
    int fd = open(path, O_RDONLY);
    uint8_t *b;
    *n = 0u;
    if (fd < 0) return NULL;
    assert(fstat(fd, &st) == 0 && (b = (uint8_t *)malloc((size_t)st.st_size + 1u)) != NULL && read(fd, b, (size_t)st.st_size) == (ssize_t)st.st_size);
    close(fd);
    *n = (uint32_t)st.st_size;
    return b;
}
static void rc_read(const uint8_t *b, uint32_t n, struct rc_seen *o, void (*each)(const struct fr_rec *h, const uint8_t *p)) {
    uint32_t at = 0u, seq = 0u;
    memset(o, 0, sizeof(*o));
    o->bytes = n;
    o->trace = (uint8_t *)calloc(1, 64u << 20);
    while (at + sizeof(struct fr_head) <= n) {
        struct fr_head h, z;
        memcpy(&h, b + at, sizeof(h));
        z = h; z.crc = 0u;
        if (h.magic != FR_MAGIC || h.len > FR_ROOM || at + sizeof(h) + h.len > n || fr_crc(fr_crc(0u, &z, sizeof(z)), b + at + sizeof(h), h.len) != h.crc) { o->bad++; at++; continue; }
        o->blocks++;
        o->gaps += h.seq != seq + 1u;
        seq = h.seq;
        assert(h.at_ms >= o->last_ms);
        o->last_ms = h.at_ms;
        if (h.kind == FR_RECORDS) {
            uint32_t p = 0u;
            while (p < h.len) {
                struct fr_rec r;
                memcpy(&r, b + at + sizeof(h) + p, sizeof(r));
                assert(r.type && r.type < 32u && r.len >= sizeof(r) && p + r.len <= h.len);
                o->n[r.type]++;
                if (r.type == FR_T_TEXT) { memcpy(o->end, b + at + sizeof(h) + p + 8, r.len - 8u < 199u ? r.len - 8u : 199u); o->end[r.len - 8u < 199u ? r.len - 8u : 199u] = 0; }
                if (each) each(&r, b + at + sizeof(h) + p + sizeof(r));
                p += r.len;
            }
        } else {                                /* the pieces of the trace, put together again */
            struct fr_trace_at a;
            assert(h.kind == FR_TRACE);
            memcpy(&a, b + at + sizeof(h), sizeof(a));
            if (!o->trace_seq) o->trace_seq = a.seq;
            assert((a.seq - o->trace_seq + 1u) * FG_TRACE_CHUNK <= 64u << 20);
            memcpy(o->trace + (a.seq - o->trace_seq) * FG_TRACE_CHUNK + a.off, b + at + sizeof(h) + sizeof(a), h.len - sizeof(a));
            o->trace_n++;
        }
        at += (uint32_t)sizeof(h) + h.len;
    }
}
static void rc_file(uint32_t k, struct rc_seen *o, void (*each)(const struct fr_rec *h, const uint8_t *p)) {
    uint32_t n;
    uint8_t *b = rc_load_file(rc_path[k], &n);
    assert(b);
    rc_read(b, n, o, each);
    free(b);
}

/* ---- the file by itself ---- */
static uint32_t rc_room, rc_cut, rc_syncs, rc_writes; static uint64_t rc_free_is = ~0ull;
static ssize_t rc_write(int fd, const void *b, size_t n, off_t at) {
    rc_writes++;
    assert(n <= 8192u);
    if (rc_room && at + (off_t)n > (off_t)rc_room) { if (at < (off_t)rc_room) (void)!pwrite(fd, b, (size_t)((off_t)rc_room - at), at); return -1; }
    return pwrite(fd, b, n, at);
}
static int rc_sync(int fd) { (void)fd; rc_syncs++; return 0; }
static uint64_t rc_free(const char *p) { (void)p; return rc_free_is; }
static void rc_names(void) {
    const char *dir = getenv("REC_KEEP") ? getenv("REC_KEEP") : getenv("TMPDIR");
    static const char *const N[3] = { "registro-1.bin", "registro-2.bin", "registro.sav" };
    for (uint32_t k = 0u; k < 3u; k++) { snprintf(rc_path[k], sizeof(rc_path[k]), "%s/%d-%s", dir && strlen(dir) < 90u ? dir : "/tmp", getenv("REC_KEEP") ? 0 : (int)getpid(), N[k]); unlink(rc_path[k]); vt_bridge_test_rec[k] = rc_path[k]; }
}
static void test_fg_rec_file(void) {
    static struct fr r;
    struct rc_seen o;
    uint8_t x[600];
    uint32_t k, n, whole;
    unsigned long now = 1000u;
    rc_names();
    assert(fr_crc(0u, "123456789", 9u) == 0xcbf43926u);
    memset(&r, 0, sizeof(r));
    r.path[0] = rc_path[0]; r.path[1] = rc_path[1]; r.fd = -1;
    fr_pwrite = rc_write; fr_fsync = rc_sync;
    for (k = 0u; k < sizeof(x); k++) x[k] = (uint8_t)(k * 7u);
    /* an evening, and the disk only now and then */
    assert(fr_begin(&r, 100u, now));
    for (k = 0u; k < 3000u; k++) { now += 100u; fr_put(&r, FR_T_NOTE, x, k % 600u, now, now); fr_tick(&r, now); if (k % 7u == 0u) fr_disk_turn(&r, now); }
    fr_end(&r, now); fr_disk_turn(&r, now);
    assert(!r.lost && r.state == FR_D_IDLE && r.file == 0u && rc_syncs >= 60u);
    rc_file(0u, &o, NULL); free(o.trace);
    assert(o.n[FR_T_NOTE] == 3000u && !o.bad && !o.gaps);
    /* a power cut in any place: only the block it was in is gone */
    {
        uint32_t fn;
        uint8_t *b = rc_load_file(rc_path[0], &fn);
        whole = o.blocks;
        for (k = 1u; k < 40u; k++) { rc_read(b, fn - k * 977u, &o, NULL); free(o.trace); assert(o.bad < 8200u && !o.gaps && o.blocks < whole && o.blocks + k + 2u > whole); }
        b[fn / 2u] ^= 4u;                       /* and one that was damaged: the ones behind it are found again */
        rc_read(b, fn, &o, NULL); free(o.trace);
        assert(o.gaps == 1u && o.blocks == whole - 1u);
        free(b);
    }
    /* two are kept, the older one goes; a short one goes first */
    assert(fr_begin(&r, 200u, now)); fr_disk_turn(&r, now); assert(r.file == 1u);
    for (k = 0u; k < 600u; k++) { fr_put(&r, FR_T_NOTE, x, 599u, now, now); fr_disk_turn(&r, now); }
    fr_end(&r, now); fr_disk_turn(&r, now);
    assert(fr_begin(&r, 300u, now)); fr_put(&r, FR_T_NOTE, x, 9u, now, now); fr_end(&r, now); fr_disk_turn(&r, now); assert(r.file == 0u);
    assert(fr_begin(&r, 400u, now)); fr_disk_turn(&r, now); assert(r.file == 0u && fr_look_at(rc_path[1], &n) == 200u); fr_end(&r, now); fr_disk_turn(&r, now);
    /* the disk is full for ten seconds: nothing is lost. For good: it ends, and what is there can be read */
    assert(fr_begin(&r, 500u, now));
    for (k = 0u; k < 400u; k++) { now += 100u; rc_room = k >= 100u && k < 200u ? 9000u : 0u; fr_put(&r, FR_T_NOTE, x, 200u, now, now); fr_tick(&r, now); fr_disk_turn(&r, now); }
    assert(r.errors >= 9u && r.errors <= 11u && r.state == FR_D_WRITING && !r.lost);
    fr_end(&r, now); fr_disk_turn(&r, now);
    rc_file(r.file, &o, NULL); free(o.trace);
    assert(o.n[FR_T_NOTE] == 400u && !o.bad && !o.gaps);
    assert(fr_begin(&r, 600u, now));
    for (k = 0u; k < 1200u && !fr_over(&r); k++) { now += 100u; rc_room = 30000u; fr_put(&r, FR_T_NOTE, x, 200u, now, now); fr_tick(&r, now); fr_disk_turn(&r, now); }
    assert(r.state == FR_D_ERRORS && r.fd == -1 && k > 200u && k < 420u);
    fr_end(&r, now); fr_disk_turn(&r, now); assert(r.head == r.tail);
    rc_file(r.file, &o, NULL); free(o.trace); assert(o.blocks >= 2u && !o.gaps);
    rc_room = 0u;
    /* a disk that does nothing at all for minutes: the side that looks goes on, and counts what did not fit */
    assert(fr_begin(&r, 700u, now));
    for (k = 0u; k < 6000u; k++) { now += 100u; fr_put(&r, FR_T_NOTE, x, 300u, now, now); fr_tick(&r, now); }
    assert(r.lost > 200u && r.tail - r.head == FR_SLOTS - 1u);
    fr_disk_turn(&r, now); fr_end(&r, now); fr_disk_turn(&r, now);
    rc_file(r.file, &o, NULL); free(o.trace); assert(o.gaps == 0u || o.gaps == 1u);
    /* the last 2 GB are not ours */
    fr_free = rc_free; rc_free_is = 1ull << 30;
    assert(fr_begin(&r, 800u, now)); fr_disk_turn(&r, now); assert(r.state == FR_D_LOW && access(rc_path[0], F_OK) != 0 && access(rc_path[1], F_OK) != 0);
    fr_end(&r, now); fr_disk_turn(&r, now);
    rc_free_is = 9ull << 30;
    assert(fr_begin(&r, 900u, now)); fr_disk_turn(&r, now); assert(r.state == FR_D_WRITING);
    rc_free_is = 1ull << 30; now += 10001u; fr_disk_turn(&r, now); assert(r.state == FR_D_LOW);
    fr_end(&r, now); fr_disk_turn(&r, now);
    /* and never more than its share */
    rc_free_is = 900ull << 30;
    assert(fr_begin(&r, 1000u, now));
    for (k = 0u; k < 200000u && !fr_over(&r); k++) { fr_put(&r, FR_T_NOTE, x, 599u, now, now); fr_disk_turn(&r, now); }
    assert(r.state == FR_D_FULL && r.bytes <= FR_FILE_MOST && r.bytes > FR_FILE_MOST - 9000u);
    fr_end(&r, now); fr_disk_turn(&r, now);
    fr_free = NULL; fr_pwrite = pwrite; fr_fsync = fsync; rc_free_is = ~0ull;
    for (k = 0u; k < 3u; k++) { unlink(rc_path[k]); vt_bridge_test_rec[k] = NULL; }
}

/* ---- what the console says ---- */
static struct fs rc_fs;
static uint32_t rc_got[32], rc_named; static struct fs_cpu rc_cpu_last; static struct fs_who rc_who[64]; static uint8_t rc_state_last[300]; static uint32_t rc_state_n; static struct fs_clocks rc_clk;
static void rc_out(const struct fr_rec *h, const uint8_t *p) {
    const uint32_t n = h->len - 8u;
    rc_got[h->type]++;
    if (h->type == FR_T_CPU) { memset(&rc_cpu_last, 0, sizeof(rc_cpu_last)); memcpy(&rc_cpu_last, p, n); }
    if (h->type == FR_T_NAME) memcpy(&rc_who[rc_named++ % 64u], p, n);
    if (h->type == FR_T_STATE) memcpy(rc_state_last, p, rc_state_n = n);
    if (h->type == FR_T_CLOCKS) memcpy(&rc_clk, p, n);
}
static void rc_turns(uint32_t n, unsigned long *now) {
    for (; n; n--) {
        *now += 50u; rc_us += 50000u;
        fs_turn(&rc_fs, *now);
        while (rc_fs.head != rc_fs.tail) { const struct fs_out *o = &rc_fs.out[rc_fs.head++ % FS_OUTS]; struct fr_rec h = { (uint8_t)o->type, 1u, (uint16_t)(8u + o->len), 0u }; rc_out(&h, o->b); }
    }
}
static void rc_fresh(void) { memset(rc_calls, 0, sizeof(rc_calls)); memset(rc_got, 0, sizeof(rc_got)); rc_named = rc_new = 0u; fs_begin(&rc_fs, &rc_sys, rc_path[2]); rc_fs.game = 77u; rc_fs.rec[0] = 150u; }
static void test_fg_rec_sys(void) {
    unsigned long now = 1000u;
    uint32_t k, n;
    rc_names();
    rc_fresh();
    rc_turns(400u, &now);
    for (k = 0u; k < FS_N; k++) assert(!rc_calls[k]);            /* not one without leave */
    rc_fs.may_try = 1u;
    rc_turns(800u, &now);
    for (k = 0u; k < FS_N; k++) assert(rc_fs.at[k] == 'y' && rc_letter(k) == 'y');
    assert(rc_new == FS_N);
    n = rc_got[FR_T_CPU];
    rc_turns(200u, &now);                       /* ten seconds */
    assert(rc_got[FR_T_CPU] - n >= 9u && rc_got[FR_T_CPU] - n <= 10u);
    /* the numbers are right: the one that is full, ours, the cores */
    assert(rc_cpu_last.units == 1u && rc_cpu_last.pid_ok == 1u && rc_cpu_last.threads == RC_THREADS && rc_cpu_last.game == FS_TOP && rc_cpu_last.u[0].tid == 140u);
    assert(rc_cpu_last.u[0].all >= 9640u && rc_cpu_last.u[0].all <= 9660u && rc_cpu_last.u[0].sys >= 2400u && rc_cpu_last.u[0].sys <= 2420u);
    for (k = 1u; k < FS_TOP; k++) assert(rc_cpu_last.u[k].all <= rc_cpu_last.u[k - 1u].all && rc_owner(rc_cpu_last.u[k].tid - 100u) == 77u);
    for (k = 0u, n = 0u; k < rc_cpu_last.n; k++) n |= rc_cpu_last.u[k].tid == 116u ? 1u : rc_cpu_last.u[k].tid == 117u ? 2u : rc_cpu_last.u[k].tid == 150u ? 4u : rc_cpu_last.u[k].tid == 600u ? 8u : 0u;
    assert(n == 15u);                           /* fg_pace, our own, the one that records, and the busiest of the system */
    for (k = 0u; k < 16u; k++) assert(k == 13u ? rc_cpu_last.busy[k] == 10000u : rc_cpu_last.busy[k] >= 5990u - k * 100u && rc_cpu_last.busy[k] <= 6010u - k * 100u);
    for (k = 0u, n = 0u; k < rc_named && k < 64u; k++) n |= (rc_who[k].tid == 116u && !strcmp(rc_who[k].name, "fg_pace") && rc_who[k].what == FS_PACE && rc_who[k].cores == 0x20u && rc_who[k].cores_ok) ? 1u :
                                                            (rc_who[k].tid == 140u && !strcmp(rc_who[k].name, "[GTA] Render") && rc_who[k].pid == 77u && rc_who[k].cores == 0x1fffu) ? 2u : 0u;
    assert(n == 3u);
    {   struct fs_state t; uint32_t seen = 0u;
        assert(rc_fs.shift == 608u && rc_state_last[0] == 201u && rc_state_last[4] == FS_SEEN && rc_state_n == 8u + FS_SEEN * sizeof(t));
        for (k = 0u; k < FS_SEEN; k++) { memcpy(&t, rc_state_last + 8 + k * sizeof(t), sizeof(t)); assert(!memcmp(t.waits, "umtxn", 6u) && t.prio == 88u && t.gave == 500u && t.lost == 500u); seen |= t.tid == 116u ? 1u : t.tid == 140u ? (t.stat == 2u && t.on == 4u ? 2u : 0u) : 0u; }
        assert(seen == 3u);
    }
    assert(rc_clk.have == 15u && rc_clk.soc[20] == 2230u && rc_clk.core[3] == 3500u && rc_clk.mw[2] == 6000u && rc_clk.cpu_c == 71u && rc_clk.soc_c == 66u);
    /* the next game: all of it at once, and nothing is new */
    rc_fresh(); rc_turns(100u, &now); assert(!rc_new && rc_got[FR_T_CPU] >= 3u);
    /* the record is as our SDK has it */
    rc_moved = 0u; rc_fresh(); rc_turns(100u, &now); assert(rc_fs.shift == 600u && rc_got[FR_T_STATE]); rc_moved = 8u;
    /* a place of our number that nobody knows: that call is given up */
    rc_moved = 40u; rc_fresh(); rc_turns(200u, &now); assert(!rc_fs.shift && rc_fs.at[FS_STATE] == 'e' && !rc_got[FR_T_STATE] && rc_got[FR_T_CPU]); rc_moved = 8u;
    /* each of them fails: three times and no more, and the others go on. In the next recording it may again */
    for (k = 0u; k < FS_N; k++) {
        rc_fail = 1u << k; rc_fresh(); rc_fs.may_try = 1u; rc_turns(k == FS_NAME ? 800u : 1200u, &now);
        assert(rc_fs.at[k] == 'e' && rc_fs.err[k] == -7 && rc_calls[k] <= (k == FS_NAME ? 205u : 3u) && rc_letter(k) == 'y');
        assert(k == FS_USAGE || rc_got[FR_T_CPU] > 30u);
        assert(k == FS_USAGE || k == FS_SOC || rc_calls[FS_SOC] > 3u);
    }
    rc_fail = 0u;
    /* too slow: given up for this time */
    rc_slow_k = FS_USAGE; rc_slow_us = 3500u; rc_fresh(); rc_turns(200u, &now); assert(rc_fs.at[FS_USAGE] == 's' && rc_calls[FS_USAGE] == 3u && rc_calls[FS_SOC]);
    /* six seconds: never again */
    rc_slow_k = FS_STATE; rc_slow_us = 6000000u; rc_fresh(); rc_turns(200u, &now); assert(rc_calls[FS_STATE] == 1u && rc_letter(FS_STATE) == 'h');
    rc_slow_k = FS_N; rc_fresh(); rc_turns(200u, &now); assert(!rc_calls[FS_STATE] && rc_fs.at[FS_STATE] == 'h' && rc_got[FR_T_CPU]);
    /* the console went down in the middle of the first time: that one never again, all the others */
    for (k = 0u; k < FS_N; k++) {
        char b[] = "1 yyyyyyyy\n";
        FILE *f = fopen(rc_path[2], "w");
        b[2u + k] = 't'; fputs(b, f); fclose(f);
        rc_fresh(); rc_fs.may_try = 1u; rc_turns(300u, &now);
        assert(!rc_calls[k] && rc_fs.at[k] == 'f' && (k == FS_USAGE || rc_got[FR_T_CPU]));
        if (fs_store(&rc_fs)) assert(rc_letter(k) == 'f');
    }
    /* one that this firmware does not have */
    unlink(rc_path[2]);
    {   struct fs_sys none = rc_sys; none.power = NULL; none.name = NULL; none.cpu_temp = NULL; none.soc_temp = NULL;
        rc_fresh(); fs_begin(&rc_fs, &none, rc_path[2]); rc_fs.game = 77u; rc_fs.may_try = 1u; rc_fs.heat[0] = 64u; rc_fs.heat[1] = 59u; memset(&rc_clk, 0, sizeof(rc_clk)); rc_turns(800u, &now);
        assert(rc_fs.at[FS_POWER] == '-' && rc_fs.at[FS_TEMP] == '-' && rc_clk.cpu_c == 64u && rc_clk.soc_c == 59u && rc_clk.have == 11u && rc_fs.at[FS_NAME] == '-' && rc_got[FR_T_CPU] && rc_cpu_last.busy[0] == 65535u); }
    /* no place for the letters: nothing new is tried */
    unlink(rc_path[2]);
    rc_fresh(); rc_fs.path = "/nirgendwo/x"; rc_fs.may_try = 1u; rc_turns(300u, &now);
    for (k = 0u; k < FS_N; k++) assert(!rc_calls[k]);
    for (k = 0u; k < 3u; k++) { unlink(rc_path[k]); vt_bridge_test_rec[k] = NULL; }
}

/* ---- the whole of it, in his evening (test_fg_evening.h) ---- */
#ifdef VT_HAS_SHKIT
static uint64_t rc_base = 5000000ull;
static uint64_t rc_now_bridge(void) { rc_us = rc_base + (uint64_t)vt_bridge_test_ms * 1000ull; return rc_us; }
static int rc_all(void) { uint32_t k; for (k = 0u; k < FS_N && rc_letter(k) == 'y'; k++) { } return k == FS_N; }
static int rc_json(const char *what) { char j[512]; const int n = vt_bridge_rec_json(j, sizeof(j)); assert(n > 0 && n < 500); return strstr(j, what) != NULL; }
static struct { uint32_t n[32], notes, tv, sets, marks, details, worst_us, us, looks, reads, bytes, seconds, gap, frames, images, places, queues, back, changes, mine, notices, notice_us; float x; } rc_sum;
static void rc_each(const struct fr_rec *h, const uint8_t *p) {
    const uint32_t n = h->len - 8u;
    rc_sum.n[h->type]++;
    if (h->type == FR_T_NOTE) { rc_sum.notes++; rc_sum.tv += n > 3u && !memcmp(p, "TV:", 3u); }
    if (h->type == FR_T_SET) { char t[1300]; assert(n < sizeof(t)); memcpy(t, p, n); t[n] = 0; assert(t[0] == '{' && t[n - 1u] == '}' && strstr(t, "\"fg_measure\":")); }
    if (h->type == FR_T_CHANGE || h->type == FR_T_TEXT) {
        char t[700]; const char *q; uint32_t a, b;
        assert(n < sizeof(t)); memcpy(t, p, n); t[n] = 0; assert(t[0] == '{' && t[n - 1u] == '}');
        if (h->type == FR_T_CHANGE) { rc_sum.changes++; assert(strstr(t, "\"key\":\"") && strstr(t, "\"proof\":\"") && !strstr(t, "\"proof\":\"\"")); }
        rc_sum.mine += strstr(t, "\"key\":\"shortcuts\",\"value\":\"off\",\"proof\":\"saved\",\"his\":1,\"pad\":0") != NULL;
        if ((q = strstr(t, "\"what\":\"tv\",")) && sscanf(q, "\"what\":\"tv\",\"n\":%u,\"us\":%u", &a, &b) == 2) { rc_sum.notices += a; rc_sum.notice_us += b; }
    }
    if (h->type == FR_T_FRAMES) { assert(n % sizeof(struct fg2_frame) == 0u); rc_sum.frames += n / (uint32_t)sizeof(struct fg2_frame); }
    if (h->type == FR_T_IMAGE) { assert(n % sizeof(struct fg2_image) == 0u); rc_sum.images += n / (uint32_t)sizeof(struct fg2_image); }
    if (h->type == FR_T_PLACE) { struct fg2_place q; assert(n % sizeof(q) == 0u); memcpy(&q, p, sizeof(q)); rc_sum.x = q.at[0]; rc_sum.places += n / (uint32_t)sizeof(q); }
    if (h->type == FR_T_DETAIL) { assert(n % sizeof(struct fg2_detail) == 0u); rc_sum.details += n / (uint32_t)sizeof(struct fg2_detail); }
    if (h->type == FR_T_SECOND) {
        struct fg2_second s;
        assert(n == sizeof(s)); memcpy(&s, p, sizeof(s));
        rc_sum.seconds++; rc_sum.us += s.us; rc_sum.looks += s.looks; rc_sum.reads += s.reads; rc_sum.bytes += s.bytes;
        rc_sum.worst_us = s.worst_us > rc_sum.worst_us ? s.worst_us : rc_sum.worst_us; rc_sum.gap = s.gap_ms > rc_sum.gap ? s.gap_ms : rc_sum.gap;
    }
}
static float rc_view[16] = { 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, -1.f, 0.f, 0.f, 1234.5f, -77.f, 31.f, 1.f };
static uint32_t rc_hour[3] = { 21u, 4u, 0u };
static uint32_t rc_view_off = 0x40u, rc_pos_n;
#define RC_MASK 0x5550000000ull
static uint32_t rc_cost, rc_cost_on;                    /* what the reads took: 11 us each, as his log says of small ones, and 1 us for every KB (deduced) */
static int rc_rd(uint64_t a, uint8_t *o, uint32_t n) {
    if (rc_cost_on) rc_cost += 11u + n / 1024u;
    const uint64_t v = FD_BASE + FG2_FRAMES_RVA + FG2_ROWS;
    if (a >= v && a + n <= v + 0x200u) {
        uint8_t b[0x200]; memset(b, 0, sizeof(b)); memcpy(b + rc_view_off, rc_view, sizeof(rc_view));
        memcpy(o, b + (a - v), n); rc_pos_n++; return 0;
    }
    if (a == FD_BASE + FG2_FRAMES_RVA + rc_view_off + FG2_DEGREES && n == 4u) { const float d = 50.f; memcpy(o, &d, 4u); return 0; }
    if (a == FD_BASE + FG2_HOUR_RVA && n <= 0xbcu) { uint8_t b[0xc0]; memset(b, 0xee, sizeof(b)); rc_hour[2] = (uint32_t)(vt_bridge_test_ms / 1000u) % 60u; rc_hour[1] = (uint32_t)(vt_bridge_test_ms / 60000u) % 60u; memcpy(b + 0x14, rc_hour, 12u); memcpy(o, b, n); return 0; }
    if (a == RC_MASK + FG2_HINTS && n == 160u) { memset(o, 5, n); return 0; }
    if (a == FD_BASE + FG2_SKY_RVA) { memset(o, 3, n); return 0; }
    return ev_rd(a, o, n);
}
static char rc_said[4000]; static uint32_t rc_said_n;       /* what vt_say.h sent to the TV in this evening, one behind the other; fd_said has the other lane */
static uint32_t rc_cost_is[3];                          /* every notice costs: 2 ms, and the ninth 45 */
static void rc_costs(uint32_t c[3]) { memcpy(c, rc_cost_is, sizeof(rc_cost_is)); }
static void rc_costly(void) { const uint32_t us = rc_cost_is[0] == 8u ? 45000u : 2000u; rc_cost_is[0]++; rc_cost_is[1] += us; if (us > rc_cost_is[2]) rc_cost_is[2] = us; }
static int rc_answer(const char *t) {
    rc_costly();
    if (fd_notice_to) *fd_notice_to += fd_notice_us - 10000u;           /* its line is not forced to the disk */
    assert(strlen(t) <= 190u && !strncmp(t, "ViceLua Tuner. ", 11u));
    if (getenv("TVV")) printf("  [%lu.%lu s] answer: %.*s\n", vt_bridge_test_ms / 1000u, vt_bridge_test_ms % 1000u / 100u, (int)strcspn(t, "\n"), t);
    rc_said_n++;
    if (strlen(rc_said) + strlen(t) + 2u < sizeof(rc_said)) { strcat(rc_said, t); strcat(rc_said, "\n"); }
    return 0;
}
static void rc_quiet(void) { rc_said[0] = 0; rc_said_n = 0u; }
static uint32_t rc_saves, rc_saves_at;
static void rc_count_saves(void) { if (fd_said_n != rc_saves_at) { rc_saves_at = fd_said_n; rc_saves += strstr(fd_said, "save your game now") != NULL; } }
static void rc_begin(void) {
    rc_names();
    fd_answer = rc_answer; rc_quiet();
    fd_cost = rc_costs; memset(rc_cost_is, 0, sizeof(rc_cost_is));
    memset(&rc_sum, 0, sizeof(rc_sum));
    ev_begin();
    fd_more_rd = rc_rd;
    rc_sys.now_us = rc_now_bridge;
    fd_sys = &rc_sys;
    rc_strict = 1u;
    unlink(tr_path);
}
static void rc_end(void) {
    uint32_t k;
    ev_end();
    rc_strict = 0u;
    fd_answer = NULL; fd_cost = NULL; fd_notice_to = NULL;
    fd_sys = NULL; rc_sys.now_us = rc_now; rc_game = 77u; ev_record = 0u; fd_btns = 0u;
    fd_daemon();                                /* without it */
    for (k = 0u; k < 3u; k++) { if (!getenv("REC_KEEP")) unlink(rc_path[k]); vt_bridge_test_rec[k] = NULL; }
}
/* the pad for a second: held for a third of it */
static void rc_press(uint32_t b) { fd_btns = b; fq_frames(20u); fd_btns = 0u; fq_frames(40u); }
#define RC_MARK 0xc20u                                  /* L1 + R1 + right */
static void test_fg_rec_bridge(void) {
    struct rc_seen o;
    uint32_t off[2], on[2], s, k, n;
    uint8_t *t;
    rc_begin();
    ev_his(7u);
    assert(rc_json("\"on\":0") && rc_json("\"say\":\"\""));
    ev_open(); fq_play(20u); assert(rc_json("\"on\":0") && access(rc_path[0], F_OK) != 0 && access(rc_path[2], F_OK) != 0);         /* never by itself */
    ev_close();
    ev_his(7u);
    fd_post("fg_record", "1");
    assert(rc_json("\"on\":1") && rc_json("launch the game") && !vt_bridge_mark(0));
    ev_open();
    fq_play(10u);
    assert(rc_json("\"on\":2") && rc_json("Recording: ") && rc_json("\"new\":0") && strstr(rc_said, "Session log: recording"));
    fq_play(200u);
    fd_post("lod_scale", "90"); fq_play(8u); fd_post("lod_scale", "0"); fq_play(2u);
    fq_play(10u); rc_quiet();
    assert(vt_bridge_mark(0) && rc_json("\"marks\":1")); assert(vt_bridge_mark(0) && rc_json("\"marks\":1"));        /* twice at once is one */
    fq_play(5u); assert(rc_said_n == 1u && strstr(rc_said, "moment 1 marked"));
    /* L1 + R1 + right on the pad; R3 is his (it zooms, and with L3 it is Focus): it marks nothing, however often */
    rc_quiet(); rc_press(RC_MARK); fq_play(5u); assert(rc_json("\"marks\":2") && rc_said_n == 1u && strstr(rc_said, "moment 2 marked"));
    for (k = 0u; k < 6u; k++) rc_press(4u);
    rc_press(6u); rc_press(RC_MARK | 0x100u); rc_press(RC_MARK | 0x200u); rc_press(0x420u); rc_press(0x20u); fq_play(5u);     /* nor with L2 or R2 held, nor without both */
    assert(rc_json("\"marks\":2") && rc_said_n == 1u);
    fd_post("shortcuts", "0"); fq_play(5u); rc_quiet(); rc_press(RC_MARK); fq_play(5u); assert(rc_json("\"marks\":2") && !rc_said_n);      /* he does not want them */
    fd_post("shortcuts", "1"); fq_play(8u); rc_quiet();
    /* with everything proven, its own fast looks would rest now: the recording keeps them going, and costs so much more */
    fq_play(120u);
    rc_costly(); rc_costly(); rc_costly();                 /* three that did not go through the bridge: the ones of gtavi-unlockfps.c */
    fd_post("fg_measure", "0"); fd_post("fg_measure", "1"); fq_play(5u);
    k = fd_reads; fd_bytes = 0u; fq_play(60u); on[0] = (fd_reads - k) / 60u; on[1] = (uint32_t)(fd_bytes / 60u);
    s = 0u;
    fd_post("fg_record", "0");
    assert(rc_json("\"on\":0") && rc_json("at your request"));
    fq_play(8u); assert(strstr(rc_said, "Recording saved: ") && strstr(rc_said, "at your request")); rc_quiet();
    rc_press(RC_MARK); fq_play(5u); assert(rc_said_n == 1u && strstr(rc_said, "Recording is off, so nothing was marked.\nEnable Session Recording under System on the Web UI"));
    fq_play(2u);
    k = fd_reads; fd_bytes = 0u; fq_play(60u); off[0] = (fd_reads - k) / 60u; off[1] = (uint32_t)(fd_bytes / 60u);
    printf("  a recording, 30 looks a second here: %u reads and %u bytes a second with it, %u and %u without\n", on[0], on[1], off[0], off[1]);
    rc_file(0u, &o, rc_each);
    printf("  %u s, %u KiB (%u bytes/s): blocks %u, records", o.last_ms / 1000u, o.bytes / 1024u, o.bytes / (o.last_ms / 1000u), o.blocks);
    for (k = 1u; k <= FR_T_CHANGE; k++) printf(" %u", o.n[k]);
    printf("\n");
    assert(!o.bad && !o.gaps && strstr(o.end, "\"what\":\"end\""));
    printf("  %u results of settings, %u notices with their price (%u us)\n", rc_sum.changes, rc_sum.notices, rc_sum.notice_us);
    assert(rc_sum.changes >= 20u && rc_sum.mine == 1u && rc_sum.notices >= 4u);
    s = o.last_ms / 1000u;
    assert(rc_sum.seconds >= s - 2u && rc_sum.seconds <= s + 1u && rc_sum.frames >= s * 28u && rc_sum.images >= s * 20u && rc_sum.places >= s * 4u && rc_sum.x == 1234.5f);
    assert(!o.n[FR_T_CPU] && !o.n[FR_T_STATE] && !o.n[FR_T_CLOCKS] && !rc_calls[FS_USAGE] && o.n[FR_T_QUEUES] >= s / 2u && o.n[FR_T_SET] >= 3u && o.n[FR_T_MARK] == 2u && rc_sum.tv >= 3u && rc_sum.notes > 20u);
    /* the trace of the whole recording, byte by byte what the small file has of it */
    t = rc_load_file(tr_path, &n);
    assert(t);
    for (k = 0u, s = 0u; k + 32u <= n; k += FG_TRACE_CHUNK) {
        uint32_t h[8], e = n - k < FG_TRACE_CHUNK ? n - k : FG_TRACE_CHUNK, i, same = 1u;
        memcpy(h, t + k, 32u);
        if (h[0] != FG_TRACE_MAGIC || h[1] <= o.trace_seq || o.trace[(h[1] - o.trace_seq) * FG_TRACE_CHUNK] == 0u) continue;        /* the first piece was begun before */
        for (i = 0u; i < e && same; i++) same = o.trace[(h[1] - o.trace_seq) * FG_TRACE_CHUNK + i] == t[k + i];
        s += same;
        assert(same || o.trace[(h[1] + 1u - o.trace_seq) * FG_TRACE_CHUNK] == 0u);      /* the last one went on without us */
    }
    free(t); free(o.trace);
    printf("  %u pieces of the trace are byte for byte the same in both files\n", s);
    assert(s >= 8u);
    ev_close();
    /* the next game: it is off */
    ev_open(); fq_play(30u); assert(rc_json("\"on\":0")); ev_close();
    fd_post("fg_record", "1"); ev_open(); rc_new = 0u; fq_play(60u); assert(!rc_new && rc_json("\"on\":2"));
    ev_close(); assert(rc_json("\"on\":0") && rc_json("when the game closed"));
    rc_file(1u, &o, NULL); free(o.trace); assert(!o.bad && !o.gaps && strstr(o.end, "\"why\":1"));
    {   char j[384];
        assert(vt_bridge_rec_files(j, sizeof(j)) < 380 && strstr(j, "\"n\":1,") && strstr(j, "\"n\":2,") && !strstr(j, "\"open\":1") && !strcmp(vt_bridge_rec_file(2u), rc_path[1]) && strcmp(vt_bridge_rec_file(3u), rc_path[1])); }
    /* an hour without a game: it does not wait any longer */
    fd_post("fg_record", "1"); for (s = 0u; s < 3700u; s++) { vt_bridge_test_ms += 1000u; vt_bridge_poll(0); } assert(rc_json("\"on\":0") && rc_json("within one hour"));
    /* a file that says so does not switch it on */
    {   FILE *f = fopen(fd_path, "a"); fputs("fg_record=1\n", f); fclose(f); }
    vt_bridge_reload_config(); fd_post("lod_scale", "0"); assert(rc_json("\"on\":0"));
    rc_end();
}

/* ---- the price, with a look every 11 ms as on the console ---- */
static uint32_t rc_clock(void) { return (uint32_t)vt_bridge_test_ms * 1000u + rc_cost; }
static void rc_often(void) {
    uint32_t k;
    struct fg_pace_ctl *c = (struct fg_pace_ctl *)(void *)(fd_mem + FG_SCHED_OFF);
    const uint64_t mask = RC_MASK;
    for (k = 0u; k < 4u; k++) { c->held_q[k].eop_va = (uint64_t)(uintptr_t)fd_mem + FG_FENCE_OFF; c->held_q[k].eop_val = fd_ctx.exec_count; }
    for (k = 0u; k < 2u; k++) memcpy(fd_mem + FG_DESC0_OFF + (k << FG_SH_DESC_SHIFT) + 0x160u, &mask, 8u);
    vt_bridge_test_ms -= 22u;
    for (k = 0u; k < 2u; k++) { vt_bridge_poll(0); vt_bridge_test_ms += 11u; }
    ev_each();
}
static uint32_t rc_wall(void);
static void test_fg_rec_price(void) {
    struct rc_seen o;
    uint32_t how, s, reads[3], bytes[3], cost[3], k;
    for (how = 0u; how < 2u; how++) {           /* 0: the reads alone, by their price on the console; 1: our own work, by the clock of this computer */
        rc_begin();
        rc_cost = 0u; rc_cost_on = 1u;
        ev_his(7u);
        ev_open();
        for (s = 0u; s < 900u && !ev_all(vt_bridge_config()); s++) fq_play(1u);
        fq_play(5u);
        fq_each = rc_often;
        vt_bridge_test_us = how ? rc_wall : rc_clock;
        for (s = 0u; s < 900u && !fq_trace_has("Resting"); s++) fq_play(1u);
        k = fd_reads; fd_bytes = 0u; rc_cost = 0u; fq_play(100u); reads[2] = (fd_reads - k) / 100u; bytes[2] = (uint32_t)(fd_bytes / 100u); cost[2] = rc_cost / 100u;
        fd_post("fg_measure", "1");
        fq_play(20u); k = fd_reads; fd_bytes = 0u; rc_cost = 0u; fq_play(100u); reads[0] = (fd_reads - k) / 100u; bytes[0] = (uint32_t)(fd_bytes / 100u); cost[0] = rc_cost / 100u;
        fd_post("fg_record", "1"); fq_play(80u); fd_post("fg_measure", "1");
        k = fd_reads; fd_bytes = 0u; rc_cost = 0u; fq_play(100u); reads[1] = (fd_reads - k) / 100u; bytes[1] = (uint32_t)(fd_bytes / 100u); cost[1] = rc_cost / 100u;
        vt_bridge_mark(0); fq_play(5u);
        fq_each = ev_each;
        fd_post("fg_record", "0"); fq_play(1u);
        rc_file(0u, &o, rc_each); free(o.trace);
        if (!how) printf("  price: at rest %u reads, %u bytes and %u us a second; with fg_measure %u, %u, %u; with the recorder too %u, %u, %u\n", reads[2], bytes[2], cost[2], reads[0], bytes[0], cost[0], reads[1], bytes[1], cost[1]);
        printf("  price: %s: %u looks/s, %u us a second in the recorder, the longest single one %u us, longest gap between two looks %u ms\n", how ? "work, on this computer" : "reads, on the console (reckoned)", rc_sum.looks / rc_sum.seconds,
               rc_sum.us / rc_sum.seconds, rc_sum.worst_us, rc_sum.gap);
        assert(rc_sum.worst_us < 2000u && (how || cost[1] - cost[2] < 5000u) && (!how || rc_sum.n[FR_T_MAP] > 100u));
        rc_cost_on = 0u;
        ev_close();
        rc_end();
    }
}

/* ---- a real thread: the disk stops for seconds. Nobody who looks at the game waits ---- */
static volatile int rc_disk_stuck;
static ssize_t rc_slow_write(int fd, const void *b, size_t n, off_t at) { while (rc_disk_stuck) usleep(1000); return pwrite(fd, b, n, at); }
static int rc_spawn(void *(*f)(void *), void *a) { pthread_t t; if (pthread_create(&t, NULL, f, a)) return -1; return pthread_detach(t); }
static void rc_nap(uint32_t us) { usleep(us / 25u); }
static uint32_t rc_wall(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)((uint64_t)t.tv_sec * 1000000ull + (uint64_t)t.tv_nsec / 1000ull); }
static uint32_t rc_longest, rc_last;
static void rc_timed(void) { const uint32_t t = rc_wall(); if (rc_last && t - rc_last > rc_longest) rc_longest = t - rc_last; rc_last = t; ev_each(); }
static void test_fg_rec_threads(void) {
    struct rc_seen o;
    struct fs_sys was = rc_sys;
    uint32_t base, k;
    rc_begin();
    rc_strict = 0u;                             /* they come from another thread here */
    was.now_us = rc_now_bridge;
    rc_sys = was;
    rc_sys.spawn = rc_spawn; rc_sys.nap = rc_nap;
    ev_his(7u);
    ev_open();
    fq_each = rc_timed;
    fq_play(150u); rc_longest = rc_last = 0u; fq_play(60u); base = rc_longest;
    rc_disk_stuck = 1;
    vt_bridge_test_rec_disk(rc_slow_write, NULL, NULL);
    fd_post("fg_record", "1");
    rc_longest = rc_last = 0u;
    fq_play(40u);
    rc_disk_stuck = 0;                          /* 40 s of the game without a byte written */
    for (k = 0u; k < 20u; k++) { fq_play(1u); usleep(3000); rc_last = 0u; }
    printf("  a disk that stands still: the longest time between two looks %u us, before %u\n", rc_longest, base);
    assert(rc_longest < base + 20000u);
    assert(rc_json("\"on\":2") && rc_json("\"lost\":0"));
    fd_post("fg_record", "0");
    for (k = 0u; k < 1000u && vt_bridge_rec_file(1u) != rc_path[0]; k++) usleep(2000);
    assert(k < 1000u);
    rc_file(0u, &o, NULL); free(o.trace);
    assert(!o.bad && !o.gaps && o.n[FR_T_SECOND] > 50u && !o.n[FR_T_CPU] && strstr(o.end, "\"what\":\"end\""));
    vt_bridge_test_rec_disk(NULL, NULL, NULL);
    ev_close();
    was.now_us = rc_now; rc_sys = was;
    rc_end();
}
/* As this version goes to the console: threads and a clock, and not one of the calls about the console itself. It asks him
 * to save for nothing, "new" is 0 from the first second to the last, nobody waits for it, the one thread there is ends, and the next recording begins. */
static uint32_t rc_spawned;
static int rc_spawn_count(void *(*f)(void *), void *a) { rc_spawned++; return rc_spawn(f, a); }
static void test_fg_rec_plain(void) {
    struct rc_seen o;
    const struct fs_sys was = rc_sys;
    uint32_t k, s, turn;
    rc_begin();
    memset(&rc_sys, 0, sizeof(rc_sys));
    rc_sys.now_us = rc_now_bridge; rc_sys.nap = rc_nap; rc_sys.spawn = rc_spawn_count; rc_sys.pid = 4242u;
    for (turn = 0u; turn < 2u; turn++) {
        if (!turn) ev_his(7u);                  
        memset(rc_calls, 0, sizeof(rc_calls)); rc_spawned = rc_new = 0u;
        fd_post("fg_record", "1");
        ev_open(); fq_play(5u);
        assert(rc_json("\"on\":2") && rc_json("\"new\":0") && rc_spawned == 1u);
        rc_saves = 0u; rc_saves_at = fd_said_n;
        for (s = 0u; s < (turn ? 1000u : 900u); s++) { fq_play(1u); rc_count_saves(); assert(rc_json("\"new\":0") && strstr(fd_said, "the processor for the first time") == NULL); }
        assert(!rc_saves && rc_spawned == 1u && !rc_new && access(rc_path[2], F_OK) != 0);
        for (k = 0u; k < FS_N; k++) assert(!rc_calls[k]);
        ev_close();
        for (k = 0u; k < 1000u && !strcmp(vt_bridge_rec_file(turn + 1u), "/dev/null/none"); k++) usleep(2000);
        assert(k < 1000u && rc_json("\"on\":0"));
        rc_file(turn, &o, NULL); free(o.trace);
        assert(!o.bad && !o.gaps && o.n[FR_T_SECOND] > 500u && !o.n[FR_T_CPU] && !o.n[FR_T_STATE] && !o.n[FR_T_SOURCE] && strstr(o.end, "\"why\":1"));
    }
    printf("  as it is sent: nothing asked of the console in two games, one thread in each, no request to save of its own\n");
    rc_sys = was;
    rc_end();
}
/* Six hours: it stops after three, he switches it on again, and two files are there. */
static void test_fg_rec_hours(uint32_t whole) {
    struct rc_seen o;
    uint32_t s;
    const uint32_t hours = whole ? 21600u : 0u;
    rc_begin();
    ev_his(7u);
    fd_post("fg_record", "1");
    ev_open();
    fq_play(200u);
    for (s = 200u; s < hours; s += 10u) { fq_play(10u); if (s % 3600u == 0u) { vt_bridge_test_nap = NULL; fd_menu(120u); vt_bridge_test_nap = fd_sleep; vt_bridge_mark(0); } if (rc_json("after 3 hours (maximum limit).\"") && rc_json("\"on\":0")) fd_post("fg_record", "1"); }
    ev_close();
    for (s = 0u; s < 2u; s++) if (access(rc_path[s], F_OK) == 0) {
        rc_file(s, &o, NULL); free(o.trace);
        printf("  hours: file %u, %u min, %u.%u MB, %u bytes/s, %u blocks\n", s + 1u, o.last_ms / 60000u, o.bytes / 1000000u, o.bytes % 1000000u / 100000u, (uint32_t)((uint64_t)o.bytes * 1000u / (o.last_ms + 1u)), o.blocks);
        assert(!o.bad && !o.gaps && o.last_ms <= 10800000u + 2000u && o.bytes < FR_FILE_MOST);
    }
    rc_end();
}
#endif
