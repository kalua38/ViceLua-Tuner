/* fg_rec_sys.h -- fg_record=1: what the console says about itself. Which thread runs for how long and on which core, what it waits for, clocks, power and heat.
 *
 * All of these are calls of the system that ViceTuner never made before, so they live in a thread of their own: one that is slow or never comes back holds up nobody.
 * Each has its letter in a small file. It says "t" (on trial) from before the first call until it came back. A "t" that is found later means that the console or
 * ViceTuner ended in it: that call is never made again by this version. Three errors, or three times too slow, and it is left alone until the next recording.
 * Nothing is written anywhere but in that file. The calls are looked up by name (the caller): one that this firmware does not have is only missing.
 *
 * Entry of sceKernelGetCpuUsage, 40 bytes: process, thread, user s and part, system s and part. Whether the parts are us or ns, and whether the first word
 * is the process, is found out from the table itself. As etaHEN, ViceFX and ps5-exporter read it (GPL-3.0), seen up to firmware 13.60. */
#ifndef FG_REC_SYS_H
#define FG_REC_SYS_H
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include "fg_rec.h"
#include "vt_bridge.h"                        /* struct fs_sys */

#define FS_MAX      3072u                       /* threads of the whole console */
#define FS_TOP      16u                         /* of the game */
#define FS_OTHER    4u                          /* of everybody else */
#define FS_LIST     32u
#define FS_SEEN     12u                         /* whose state is looked at */
#define FS_NAMES    24u                         /* names asked for in one turn */
#define FS_LIMIT_US 3000u                       /* a call that takes longer, three times, is given up */
#define FS_HANG_MS  5000u
enum { FS_USAGE = 0, FS_NAME, FS_CORES, FS_STATE, FS_SOC, FS_CORE, FS_POWER, FS_TEMP, FS_N };
static const char *const fs_name[FS_N] = { "threads", "names", "cores", "states", "clocks", "core clocks", "power", "heat" };

struct fs_row { uint32_t pid, tid; int64_t us, uf, ss, sf; };
_Static_assert(sizeof(struct fs_row) == 40u, "entry of sceKernelGetCpuUsage");
struct fs_use { uint32_t tid; uint16_t all, sys; };             /* 1/10000 of a core */
struct fs_cpu { uint32_t wall_us; uint16_t threads, call_us; uint8_t n, units, pid_ok, game; uint16_t busy[16]; struct fs_use u[FS_LIST]; };      /* units 1: ns. busy 65535: not known. The first game are the game's */
struct fs_who { uint32_t tid, pid; uint8_t what, pad[3]; uint32_t cores, cores_ok; char name[32]; };       /* what: enum below */
struct fs_state { uint32_t tid; uint8_t stat, on, last, prio; char waits[6]; uint16_t gave, lost; } __attribute__((packed));      /* gave, lost: how often it left its core by itself and by force since the last time */
struct fs_clocks { uint16_t soc[32], core[16], cpu_c, soc_c; uint32_t mw[8]; uint32_t have; };
_Static_assert(sizeof(struct fs_state) == 18u && sizeof(struct fs_who) == 52u, "the file");
enum { FS_PLAIN = 1, FS_IDLE, FS_PACE, FS_OURS };

struct fs_out { unsigned long at; uint16_t type, len; uint8_t b[400]; };
#define FS_OUTS 32u
struct fs {
    const struct fs_sys *sys;
    const char *path;                           /* of the letters */
    /* told by the other side */
    uint32_t game, may_try, quit, rec[4], heat[2];      /* heat: processor and chip, as the page has them; 0 = not known */
    /* told to it */
    uint32_t head, tail, in, in_ms, lost;
    char     at[FS_N];                          /* ? never tried, t on trial, y works, - not there; e errors, s slow: this time; f ended in it, h hung: for good */
    int32_t  err[FS_N];
    struct fs_out out[FS_OUTS];
    /* its own */
    uint8_t  bad[FS_N], slow[FS_N], proven[FS_N];       /* proven: it has worked on this console, whatever comes of it today */
    uint32_t us[FS_N];                          /* the longest call */
    unsigned long new_ms, use_ms, state_ms, clk_ms, all_ms;
    uint64_t use_us;
    uint32_t n, was_n, nameless, ns, pid_ok, shift, turn;
    struct fs_row row[FS_MAX];
    struct { uint32_t tid; uint8_t what, core, told; uint64_t all, sys; } t[FS_MAX], was[FS_MAX];
    uint32_t seen[FS_SEEN], seen_n, csw[FS_SEEN][2], csw_of[FS_SEEN];
    uint8_t  buf[768u * 1200u];                 /* the states of the game's threads */
};

static inline uint32_t fs_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4u); return v; }
/* ---- the letters ---- */
static inline int fs_store(struct fs *s) {
    char b[FS_N + 4];
    uint32_t k;
    int fd = open(s->path, O_WRONLY | O_CREAT | O_TRUNC, 0666), ok;
    if (fd < 0) return 0;
    b[0] = '1'; b[1] = ' ';
    for (k = 0u; k < FS_N; k++) b[2u + k] = s->at[k] == 't' || s->at[k] == 'f' || s->at[k] == 'h' ? s->at[k] : s->proven[k] ? 'y' : '?';
    b[2u + FS_N] = '\n';
    ok = write(fd, b, FS_N + 3u) == (ssize_t)(FS_N + 3u) && fsync(fd) == 0;
    return close(fd) == 0 && ok;
}
static inline void fs_load(struct fs *s) {
    char b[FS_N + 4] = "";
    uint32_t k;
    int fd = open(s->path, O_RDONLY), n = fd < 0 ? 0 : (int)read(fd, b, sizeof(b) - 1u);
    const void *fn[FS_N] = { (const void *)(uintptr_t)s->sys->usage, (const void *)(uintptr_t)s->sys->name, (const void *)(uintptr_t)s->sys->cores, (const void *)(uintptr_t)s->sys->state,
                             (const void *)(uintptr_t)s->sys->soc, (const void *)(uintptr_t)s->sys->core, (const void *)(uintptr_t)s->sys->power, (const void *)(uintptr_t)s->sys->cpu_temp };
    if (fd >= 0) close(fd);
    for (k = 0u; k < FS_N; k++) {
        const char c = n >= (int)(2u + FS_N) && b[0] == '1' ? b[2u + k] : '?';
        s->proven[k] = c == 'y';
        s->at[k] = c == 't' || c == 'f' ? 'f' : c == 'h' ? 'h' : !fn[k] ? '-' : c == 'y' ? 'y' : '?';
    }
}
static inline void fs_say(struct fs *s, uint32_t type, const void *p, uint32_t n, unsigned long at) {
    struct fs_out *o = &s->out[s->tail % FS_OUTS];
    if (s->tail - FR_GET(s->head) >= FS_OUTS || n > sizeof(o->b)) { s->lost++; return; }
    o->at = at; o->type = (uint16_t)type; o->len = (uint16_t)n;
    memcpy(o->b, p, n);
    FR_PUT(s->tail, s->tail + 1u);
}
static inline void fs_letter(struct fs *s, uint32_t k, char c, unsigned long now) {
    struct { uint8_t k; char c; uint16_t us; int32_t err; } o = { (uint8_t)k, c, (uint16_t)(s->us[k] < 65535u ? s->us[k] : 65535u), s->err[k] };
    s->at[k] = c;
    if (k == FS_CORES && c == 'y') for (k = 0u; k < s->n; k++) s->t[k].told = 0u;       /* those that were named without their cores */
    fs_say(s, FR_T_SOURCE, &o, sizeof(o), now);
}
/* May this call be made now? A new one: only when the other side has given leave, one every two seconds, and with its letter on the disk first. */
static inline int fs_may(struct fs *s, uint32_t k, unsigned long now) {
    if (s->at[k] == 'y') return 1;
    if (s->at[k] != '?' || !FR_GET(s->may_try) || (s->new_ms && now - s->new_ms < 2000u)) return 0;
    s->new_ms = now ? now : 1u;
    s->at[k] = 't';
    if (!fs_store(s)) { s->at[k] = '?'; return 0; }
    return 1;
}
static inline uint64_t fs_go(struct fs *s, uint32_t k, unsigned long now) { FR_PUT(s->in_ms, (uint32_t)now); FR_PUT(s->in, k + 1u); return s->sys->now_us(); }
/* It came back. Returns 1 when its answer counts. */
static inline int fs_done(struct fs *s, uint32_t k, uint64_t from, int rc, unsigned long now) {
    const uint64_t took = s->sys->now_us() - from;
    const uint32_t us = took < 0xffffffffull ? (uint32_t)took : 0xffffffffu;
    const int first = s->at[k] == 't';
    FR_PUT(s->in, 0u);
    s->us[k] = us > s->us[k] ? us : s->us[k];
    if (us >= FS_HANG_MS * 1000u) {
        fs_letter(s, k, 'h', now);
        fs_store(s);
        return 0;
    }
    if (rc != 0) {
        s->err[k] = rc;
        if (++s->bad[k] >= 3u) fs_letter(s, k, 'e', now); else if (first) s->at[k] = '?';
        if (first) fs_store(s);
        return 0;
    }
    s->bad[k] = 0u;
    if (first) { s->proven[k] = 1u; fs_letter(s, k, 'y', now); fs_store(s); }
    if (us > FS_LIMIT_US && ++s->slow[k] >= 3u) fs_letter(s, k, 's', now);
    return 1;
}

/* ---- the threads ---- */
static inline uint32_t fs_find(const struct fs *s, uint32_t tid, uint32_t guess) {      /* in the table before; it keeps its order nearly always */
    uint32_t k;
    for (k = 0u; k < s->was_n; k++) {
        const uint32_t i = guess + k < s->was_n ? guess + k : guess + k - s->was_n;
        if (s->was[i].tid == tid) return i;
    }
    return ~0u;
}
static inline uint32_t fs_of(const struct fs *s, uint32_t tid) { uint32_t i; for (i = 0u; i < s->n && s->t[i].tid != tid; i++) { } return i; }
static inline uint16_t fs_part(uint64_t us, uint64_t wall) { const uint64_t v = wall ? us * 10000ull / wall : 0ull; return (uint16_t)(v < 10000ull ? v : 10000ull); }
static inline uint32_t fs_top(struct fs_use *u, uint32_t n, uint32_t most, struct fs_use x) {    /* most first */
    uint32_t j;
    if (n == most && u[n - 1u].all >= x.all) return n;
    for (j = n < most ? n : most - 1u; j && u[j - 1u].all < x.all; j--) u[j] = u[j - 1u];
    u[j] = x;
    return n < most ? n + 1u : n;
}
static inline void fs_names(struct fs *s, unsigned long now) {   /* who are they? A few in a turn; the letter of a thread is kept as long as it lives */
    uint32_t k, asked = 0u;
    char name[256];
    for (k = s->nameless; k < s->n && asked < FS_NAMES; k++) {
        uint64_t from;
        int rc;
        if (s->t[k].what) continue;
        if (!fs_may(s, FS_NAME, now)) break;
        memset(name, 0, sizeof(name));
        from = fs_go(s, FS_NAME, now);
        rc = s->sys->name(s->t[k].tid, name);
        asked++;
        if (rc != 0) {                          /* a thread that has just ended: no fault of the call, unless it always says so */
            s->t[k].what = FS_PLAIN;
            FR_PUT(s->in, 0u);
            if (s->at[FS_NAME] == 'y') { if (++s->bad[FS_NAME] < 200u) continue; s->bad[FS_NAME] = 2u; }
            fs_done(s, FS_NAME, from, rc, now);
            continue;
        }
        if (!fs_done(s, FS_NAME, from, 0, now)) break;
        name[sizeof(name) - 1u] = 0;
        s->t[k].what = FS_PLAIN;
        if (strncmp(name, "SceIdleCpu", 10) == 0) {
            const char *p = name + 10;
            uint32_t c = 0u;
            if (*p >= '0' && *p <= '9') { for (; *p >= '0' && *p <= '9'; p++) c = c * 10u + (uint32_t)(*p - '0'); } else c = 13u;     /* number 13 has letters */
            s->t[k].what = FS_IDLE;
            s->t[k].core = (uint8_t)(c < 16u ? c : 255u);
        } else if (strcmp(name, "fg_pace") == 0) {
            s->t[k].what = FS_PACE;
        }
        if (s->pid_ok && s->row[k].pid == s->sys->pid) s->t[k].what = FS_OURS;
    }
    s->nameless = k < s->n ? k : s->n;
}
static inline void fs_introduce(struct fs *s, uint32_t tid, unsigned long now) {         /* once for each that comes into a list, with the cores it may run on */
    const uint32_t i = fs_of(s, tid);
    struct fs_who w;
    char name[256];
    uint64_t mask[2] = { 0ull, 0ull }, from;
    if (i == s->n || s->t[i].told || !s->t[i].what) return;
    if (s->at[FS_CORES] == '?' && !fs_may(s, FS_CORES, now)) { if (FR_GET(s->may_try)) return; }
    memset(&w, 0, sizeof(w)); memset(name, 0, sizeof(name));
    w.tid = tid; w.pid = s->row[i].pid; w.what = s->t[i].what;
    if (s->at[FS_NAME] == 'y' && s->sys->name(tid, name) == 0) { name[31] = 0; memcpy(w.name, name, 32u); }
    if (s->at[FS_CORES] == 'y' || s->at[FS_CORES] == 't') {
        from = fs_go(s, FS_CORES, now);
        w.cores_ok = (uint32_t)fs_done(s, FS_CORES, from, s->sys->cores(tid, mask), now);
        w.cores = (uint32_t)mask[0];
    }
    s->t[i].told = 1u;
    fs_say(s, FR_T_NAME, &w, sizeof(w), now);
}
static inline void fs_usage(struct fs *s, unsigned long now) {
    int32_t n = (int32_t)FS_MAX;
    uint32_t i, k, g = 0u, o = 0u, at = 0u;
    struct fs_cpu c;
    struct fs_use other[FS_OTHER], fix[8];
    uint32_t fixed = 0u;
    uint64_t from, wall;
    int rc;
    if (!fs_may(s, FS_USAGE, now)) return;
    memset(s->row, 0, sizeof(s->row));
    from = fs_go(s, FS_USAGE, now);
    rc = s->sys->usage(s->row, &n);
    if (rc == 0 && (n <= 0 || n > (int32_t)FS_MAX)) rc = -1000;
    if (!fs_done(s, FS_USAGE, from, rc, now)) return;
    memcpy(s->was, s->t, sizeof(s->t[0]) * s->n);
    s->was_n = s->n;
    s->n = (uint32_t)n;
    wall = s->use_us ? from - s->use_us : 0ull;
    s->use_us = from;
    for (i = 0u; i < s->n && !s->ns; i++) s->ns = s->row[i].uf >= 1000000 || s->row[i].sf >= 1000000;
    if (!s->pid_ok && s->sys->tid) for (i = 0u; i < s->n; i++) if (s->row[i].tid == s->sys->tid()) s->pid_ok = s->row[i].pid == s->sys->pid;
    memset(&c, 0, sizeof(c));
    memset(c.busy, 255, sizeof(c.busy));
    memset(other, 0, sizeof(other));
    s->nameless = s->n;
    for (i = 0u; i < s->n; i++) {
        const struct fs_row *r = &s->row[i];
        struct fs_use x = { r->tid, 0u, 0u };
        s->t[i].tid = r->tid;
        s->t[i].sys = (uint64_t)r->ss * 1000000ull + (uint64_t)(s->ns ? r->sf / 1000 : r->sf);
        s->t[i].all = s->t[i].sys + (uint64_t)r->us * 1000000ull + (uint64_t)(s->ns ? r->uf / 1000 : r->uf);
        s->t[i].what = s->t[i].told = s->t[i].core = 0u;
        k = fs_find(s, r->tid, at);
        if (k != ~0u && s->t[i].all >= s->was[k].all && s->t[i].sys >= s->was[k].sys) {        /* else it is new, or its number went to another one */
            s->t[i].what = s->was[k].what; s->t[i].told = s->was[k].told; s->t[i].core = s->was[k].core;
            x.all = fs_part(s->t[i].all - s->was[k].all, wall);
            x.sys = fs_part(s->t[i].sys - s->was[k].sys, wall);
            at = k + 1u < s->was_n ? k + 1u : 0u;
        }
        if (!s->t[i].what && s->nameless == s->n) s->nameless = i;
        if (s->t[i].what == FS_IDLE) {
            if (s->t[i].core < 16u && k != ~0u) c.busy[s->t[i].core] = (uint16_t)(10000u - x.all);
        } else if (s->t[i].what == FS_PACE || s->t[i].what == FS_OURS || r->tid == FR_GET(s->rec[0]) || r->tid == FR_GET(s->rec[1]) || r->tid == FR_GET(s->rec[2]) || r->tid == FR_GET(s->rec[3])) {
            if (fixed < 8u) fix[fixed++] = x;
        } else if (s->pid_ok ? r->pid == FR_GET(s->game) : 1) {
            g = fs_top(c.u, g, FS_TOP, x);
        } else {
            o = fs_top(other, o, FS_OTHER, x);
        }
    }
    if (!wall || wall > 5000000ull) return;     /* the first table, or a pause */
    c.wall_us = (uint32_t)wall; c.threads = (uint16_t)n; c.call_us = (uint16_t)(s->us[FS_USAGE] < 65535u ? s->us[FS_USAGE] : 65535u);
    c.units = (uint8_t)s->ns; c.pid_ok = (uint8_t)s->pid_ok; c.game = (uint8_t)g;
    memcpy(c.u + g, fix, sizeof(fix[0]) * fixed);
    memcpy(c.u + g + fixed, other, sizeof(other[0]) * o);
    c.n = (uint8_t)(g + fixed + o);
    fs_say(s, FR_T_CPU, &c, (uint32_t)__builtin_offsetof(struct fs_cpu, u) + c.n * (uint32_t)sizeof(c.u[0]), now);
    /* whose state is worth a look: ours in the game, the ones that record the upscaler, and the busiest */
    for (s->seen_n = 0u, i = 0u; i < fixed && s->seen_n < 5u; i++) { k = fs_of(s, fix[i].tid); if (k < s->n && s->t[k].what != FS_OURS) s->seen[s->seen_n++] = fix[i].tid; }
    for (i = 0u; i < g && s->seen_n < FS_SEEN; i++) s->seen[s->seen_n++] = c.u[i].tid;
    for (i = 0u; i < c.n; i++) if (c.u[i].all >= 50u || i >= g) fs_introduce(s, c.u[i].tid, now);
}
/* What each waits for. The layout of the kernel's record is checked on ourselves first: up to its name nothing has moved, behind that perhaps 8 bytes. */
static inline void fs_states(struct fs *s, unsigned long now) {
    size_t len = sizeof(s->buf);
    struct { uint16_t threads, us; uint8_t n, pad[3]; struct fs_state t[FS_SEEN]; } __attribute__((packed)) o;
    const uint32_t me = !s->shift, pid = me ? s->sys->pid : FR_GET(s->game);
    uint32_t at, size, k, n = 0u;
    uint64_t from;
    int rc;
    if (!pid || !s->sys->tid || (!me && !s->seen_n) || !fs_may(s, FS_STATE, now)) return;
    from = fs_go(s, FS_STATE, now);
    rc = s->sys->state(pid, s->buf, &len);
    if (rc == 0 && (len < 1000u || len > sizeof(s->buf))) rc = -1000;
    if (rc == 0 && me) {
        const uint32_t tid = s->sys->tid();
        for (rc = -1001, at = 0u; at + 1000u <= len && (size = fs_u32(s->buf + at)) >= 1000u && size <= 4096u; at += size)
            for (k = 600u; k <= 616u; k += 8u) if (fs_u32(s->buf + at + k) == tid && fs_u32(s->buf + at + 72u) == pid) { s->shift = k; rc = 0; }
    }
    if (!fs_done(s, FS_STATE, from, rc, now) || me) return;
    memset(&o, 0, sizeof(o));
    for (at = 0u; at + 1000u <= len && (size = fs_u32(s->buf + at)) >= 1000u && size <= 4096u && at + size <= len; at += size) {
        const uint8_t *p = s->buf + at;
        const uint32_t tid = fs_u32(p + s->shift);
        n++;
        for (k = 0u; k < s->seen_n && s->seen[k] != tid; k++) { }
        if (k < s->seen_n && o.n < FS_SEEN) {
            struct fs_state *t = &o.t[o.n];
            const uint32_t gave = fs_u32(p + s->shift + 136u), lost = fs_u32(p + s->shift + 144u);
            uint32_t j;
            t->tid = tid; t->stat = p[388]; t->on = p[392]; t->last = p[393]; t->prio = p[s->shift + 5u];
            memcpy(t->waits, p + 411, 6u);
            for (j = 0u; j < FS_SEEN && s->csw_of[j] != tid; j++) { }
            if (j < FS_SEEN) { t->gave = (uint16_t)(gave - s->csw[j][0]); t->lost = (uint16_t)(lost - s->csw[j][1]); }
            else { j = s->turn++ % FS_SEEN; s->csw_of[j] = tid; t->gave = t->lost = 65535u; }
            s->csw[j][0] = gave; s->csw[j][1] = lost;
            o.n++;
        }
    }
    o.threads = (uint16_t)n; o.us = (uint16_t)(s->us[FS_STATE] < 65535u ? s->us[FS_STATE] : 65535u);
    fs_say(s, FR_T_STATE, &o, 8u + o.n * (uint32_t)sizeof(o.t[0]), now);
}
static inline void fs_clock(struct fs *s, unsigned long now) {   /* each into far more room than it is known to fill */
    struct fs_clocks c;
    uint32_t v[128], k;
    uint64_t from;
    int t = 0;
    memset(&c, 0, sizeof(c));
#define FS_ASK(w, call) (memset(v, 0, sizeof(v)), fs_may(s, w, now) && (from = fs_go(s, w, now), fs_done(s, w, from, (call), now)))
    if (FS_ASK(FS_SOC, s->sys->soc(v)))         { for (k = 0u; k < 32u; k++) c.soc[k] = (uint16_t)(v[k] < 65535u ? v[k] : 65535u); c.have |= 1u; }
    if (FS_ASK(FS_CORE, s->sys->core((int *)v))) { for (k = 0u; k < 16u; k++) c.core[k] = (uint16_t)(v[k] < 65535u ? v[k] : 65535u); c.have |= 2u; }
    if (FS_ASK(FS_POWER, s->sys->power(v)))     { for (k = 0u; k < 8u; k++) c.mw[k] = v[k * 3u]; c.have |= 4u; }       /* 112 bytes: eight rails of mW, mV, mA */
    if (FS_ASK(FS_TEMP, s->sys->cpu_temp(&t)) && t > 0 && t < 130) { c.cpu_c = (uint16_t)t; c.have |= 8u; }
    t = 0;
    if (s->at[FS_TEMP] == 'y' && s->sys->soc_temp && s->sys->soc_temp(0, &t) == 0 && t > 0 && t < 130) c.soc_c = (uint16_t)t;
#undef FS_ASK
    if (!s->sys->cpu_temp && FR_GET(s->heat[0])) { c.cpu_c = (uint16_t)FR_GET(s->heat[0]); c.soc_c = (uint16_t)FR_GET(s->heat[1]); c.have |= 8u; }
    if (c.have) fs_say(s, FR_T_CLOCKS, &c, sizeof(c), now);
}
static inline void fs_begin(struct fs *s, const struct fs_sys *sys, const char *path) {
    memset(s, 0, sizeof(*s));
    s->sys = sys; s->path = path;
    fs_load(s);
}
/* Is there one between from and to that this console has never seen? */
static inline int fs_fresh(const struct fs *s, uint32_t from, uint32_t to) {
    for (; from < to; from++) if (s->at[from] == '?') return 1;
    return 0;
}
/* What is due. now: ms of the same clock as the looks. */
static inline void fs_turn(struct fs *s, unsigned long now) {
    uint32_t i;
    if (now - s->use_ms >= 1000u || !s->use_ms) {
        s->use_ms = now ? now : 1u;
        if (now - s->all_ms >= 300000u) { s->all_ms = now; for (i = 0u; i < s->n; i++) s->t[i].told = 0u; }     /* the cores once more */
        fs_usage(s, now);
        return;                                 /* one thing in a turn */
    }
    if (s->nameless < s->n && (s->at[FS_NAME] == 'y' || s->at[FS_NAME] == '?')) fs_names(s, now);
    if (now - s->state_ms >= 500u) { s->state_ms = now; fs_states(s, now); return; }
    if (now - s->clk_ms >= 10000u || (now - s->clk_ms >= 2000u && FR_GET(s->may_try) && fs_fresh(s, FS_SOC, FS_N))) { s->clk_ms = now; fs_clock(s, now); }
}
/* The call it has been in for too long, plus one; 0 = none. For the other side. */
static inline uint32_t fs_hung(const struct fs *s, unsigned long now) { const uint32_t in = FR_GET(s->in); return in && (uint32_t)now - FR_GET(s->in_ms) >= FS_HANG_MS ? in : 0u; }
#endif
