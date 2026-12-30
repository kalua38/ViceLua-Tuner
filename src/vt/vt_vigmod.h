/* vt_vigmod.h -- find the picture effects that darken the edges, in the game's own list of effects ("timecycle modifiers"),
 * and switch them off once when a test value of dark_edges asks for it. "Quitar" on the page does not use this: that is
 * vt_viggrad.h. By itself it only reads. Nothing runs per frame. GPL-3.0.
 *
 * Measured on 01.003.001 (2026-12-27, three looks in 15 s, standing still):
 *  - postfx_vignette_intensity (746) is not what the weather gives. Eleven variables move on one straight line with
 *    it, towards 746=1, 749=0.25, 750=2.5, 759=-0.3, 760=1.5, 763=0.4, 764=0.4, 766=20, 767=100, 768=200, 769=0.2.
 *  - postfx_grad_{top,middle,bottom}_dynamic_mult (711..713) and postfx_grad_{left,center,right}_dynamic_mult
 *    (733..735) hold 3,1,3 all the time, and 0 in every weather. ViceTuner's sky_fix and VI-Patch's "No Dark Edges"
 *    set them to 0 by changing code, which a retail copy does not allow.
 * Known from ViceFX (trainer_rows.h, 01.002.001): the list is {u32 count; pointer} at 0xd42bcbc, rows of 0x240 bytes
 * that start with the effect's name hash; 0x374 bytes after the count the game keeps four floats, -1 -1 -1 1. The bytes
 * inside a row are not published, so nothing here depends on them: a list of pairs is recognised by its contents.
 *
 * What is written: only the variables marked `cut` of an effect that is certain (vm_sig.need), and only while every
 * number of that effect that was seen when it was found is still there. What is learned is kept even when nothing is
 * recognised: the rows and what they point to go to a file (tools/read_vignette.py reads it) and a sample to the log.
 *
 * This file knows nothing about the PS5: memory comes through struct vm_io, a little per call. */
#ifndef VT_VIGMOD_H
#define VT_VIGMOD_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* ---- 01.003.001. Places to look, never trusted: the contents decide. ---- */
#define VM_RVA_LIST_LO  0x0d342000u     /* 0xd42bcbc moved by 0xe45c0..0xe5990, the shifts of its known neighbours */
#define VM_RVA_LIST_HI  0x0d34c000u     /* (weather state and motion blur): 0xd34632c..0xd3476fc, and some margin */
#define VM_RVA_FRAME    0x0d6b4fe0u     /* the values the game draws with, floats */
#define VM_FRAME_GAME   0x1700u         /* so far behind it: the same ones on the side that works out the next frame. The game's own, also while vt_look.h
                                         * changes the first ones (all 1411 the same in both on the console, 2026-12-27, 04:00) */
#define VM_RVA_TABLE    0x0d6b2c18u     /* pointer to the weather table: where the slow search starts */
#define VM_RVA_RODATA   0x08ecc000u
#define VM_RVA_DATA     0x0a34c000u     /* first page of the program that can change */
#define VM_RVA_BSS_END  0x0e6e4000u
#define VM_RAIN         0xe947723du     /* name hash of the rain effect, always loaded */
#define VM_VARS         1411u
#define VM_FRAME_FIRST  704u
#define VM_FRAME_N      47u             /* 704..750 */

#define VM_ROWS_MAX     4096u
#define VM_CHUNK        0x8000u
#define VM_BUF          0x44000u        /* one piece of the slow search plus its overlap */
#define VM_OVERLAP      0x1000u
#define VM_WIN          (VM_RVA_LIST_HI - VM_RVA_LIST_LO)
#define VM_HITS_V       24u             /* certain matches kept: places of its own for each kind, */
#define VM_HITS_E       72u             /*   so that one cannot push the other out */
#define VM_HITS         (VM_HITS_V + VM_HITS_E)
#define VM_NEAR         6u              /* uncertain ones: only for the log */
#define VM_CELLS        33u             /* 11 variables x up to 3 columns */
#define VM_SPAN         4608u           /* all the numbers of one effect */
#define VM_PTRS         8u              /* pointers followed per row */
#define VM_BLOCK        0x6000u         /* and how much behind each, at most */
#define VM_TRIES        64u             /* places tried in one of those blocks; a real one has one per kind */
#define VM_ZONES        6u
#define VM_WATCH_MS     3000u
#define VM_SAMPLE_MS    2000u
#define VM_SETTLE_MS    60000u          /* the game went on for so long after a change: the change is not what ends it */
#define VM_CALL_US      3000u           /* one call works about this long at most */
#define VM_RATE         (8u << 20)      /* bytes per second, asked for by the user; */
#define VM_RATE_QUIET   (4u << 20)      /*   and when the search runs by itself */
#define VM_FILE_MAX     (2u << 20)      /* the file: rows and blocks up to here, the rest is for the log and the samples */
#define VM_FILE_ROWS    (3u << 19)

struct vm_io {
    int  (*read)(void *ctx, uint64_t va, void *out, uint32_t len);          /* 0 = all of it, or so it says */
    int  (*write)(void *ctx, uint64_t va, const void *in, uint32_t len);    /* 0 = all of it */
    int  (*region)(void *ctx, uint64_t va, uint64_t *lo, uint64_t *hi);     /* the mapping with va: its prot, -1 none, -2 no map */
    void (*fresh)(void *ctx);                                               /* the map may be old: read it again; may be NULL */
    void (*log)(void *ctx, const char *lvl, const char *text);
    uint64_t (*us)(void *ctx);                                              /* a clock, to stop a slow call; may be NULL */
    void *ctx;
};

struct vm_item { uint16_t var; uint8_t cut; float val; uint32_t hash; };
/* Of the edges only the bottom one is ever changed, and not by "Quitar": the sides hold the same 3 all the time and the
 * recordings show no dark sides, so the 3 is more likely the strength of the gradient 704..706 than a darkness of its own.
 * The gradient itself is in the weather table: vt_viggrad.h.
 * The first three must be there; `need` right values make it certain, less is only noted */
struct vm_sig  { const char *name; uint8_t n, need; struct vm_item it[11]; };
static const struct vm_sig VM_SIG[2] = {
    { "vignette", 11u, 10u, {
        { 746u, 1u, 1.0f, 0xc51c8494u }, { 749u, 0u, 0.25f, 0x1a88fb9au }, { 750u, 0u, 2.5f, 0x6c7b2cb4u },
        { 759u, 0u, -0.3f, 0x2d3eb28fu }, { 760u, 0u, 1.5f, 0x75fae3edu }, { 763u, 0u, 0.4f, 0xa8e867eau },
        { 764u, 0u, 0.4f, 0x85a633d7u }, { 766u, 0u, 20.0f, 0xdbfee940u }, { 767u, 0u, 100.0f, 0x851db6c4u },
        { 768u, 0u, 200.0f, 0xfe429de5u }, { 769u, 0u, 0.2f, 0x885ed245u } } },
    { "dark edges", 6u, 6u, {
        { 711u, 0u, 3.0f, 0x3040bd3du }, { 712u, 0u, 1.0f, 0x0d16c647u }, { 713u, 1u, 3.0f, 0x063436ceu },
        { 733u, 0u, 3.0f, 0x4981b5bbu }, { 734u, 0u, 1.0f, 0xe94763ccu }, { 735u, 0u, 3.0f, 0x3d8514ccu } } },
};
static const uint32_t VM_QUOTA[2] = { VM_HITS_V, VM_HITS_E };

/* one number of the effect and the variable it belongs to; offsets from the hit's two bases */
struct vm_cell { uint16_t id_off, off; uint8_t len, id_len, cut, pad; uint32_t id, orig; };
struct vm_hit {
    uint8_t  sig, score, ncell, vkind, stride, soa, listed, ours;   /* ours: our zeros are in it */
    uint32_t row, hash;                 /* listed: which effect of the list, and its name hash */
    uint64_t va, ptr;                   /* where the first variable is; listed: the start of its pairs */
    uint64_t ida, vala;                 /* bases of the cells: variables, values */
    uint32_t idn, valn;
    struct vm_cell c[VM_CELLS];
};
struct vm_near { uint8_t sig, score, stride, listed; uint32_t row, hash; uint64_t va; };

enum vm_state { VM_IDLE, VM_GLOBALS, VM_LIST, VM_SWEEP, VM_APPLY, VM_WATCH, VM_BACK, VM_LOOKED, VM_NONE, VM_WAIT, VM_HELD, VM_STOP };
enum { VM_WANT_NOTHING, VM_WANT_LOOK, VM_WANT_OFF };        /* OFF: the darkening off */
enum { VM_KIND_V = 1, VM_KIND_E = 2 };
enum { VM_WHY_NONE, VM_WHY_MANY, VM_WHY_DISK, VM_WHY_WRITE, VM_WHY_READ };

struct vm_save {                        /* to disk before the first write: the only way back for a new daemon */
    char     magic[8];
    uint32_t pid, nhit, settled, list_rva, rows, stride;
    uint64_t base, list;
    struct vm_hit hit[VM_HITS];
    uint32_t sum, pad2;
};

/* the file to learn from: records of this head and `len` bytes, one after the other */
struct vm_rec { uint32_t magic; uint16_t type, flag; uint32_t len, row; uint64_t va; };
#define VM_REC_MAGIC 0x31425456u        /* "VTB1" */
enum { VM_REC_HEAD = 1, VM_REC_GLOBALS, VM_REC_FRAME, VM_REC_ROW, VM_REC_BLOCK, VM_REC_TEXT, VM_REC_SAMPLE, VM_REC_ODD, VM_REC_KEYS };
struct vm_sample { uint32_t at_s, ms; float v[12]; };       /* since 1970; since the game was seen; the variables of VM_AT */

struct vm {
    struct vm_io io;
    uint64_t base;
    uint32_t pid;
    uint32_t game;                              /* 1: ours are in the first ones, so look at VM_FRAME_GAME */
    int      want, state, kinds, quiet;         /* quiet: the search nobody asked for */
    int      dirty, looked, held, why;          /* dirty: something of ours may be in the game */
    int      settled, had, nosweep, nomap;      /* had: kinds seen in this game */
    uint32_t nhit, nkind[2], drop[2], nnear[2], again, tries, wfails, looks, sweeps;
    struct vm_hit  hit[VM_HITS];
    struct vm_near near[2][VM_NEAR];
    struct vm_hit  lost[VM_HITS];               /* our zeros, where nothing can be read just now: put back as soon as it can */
    uint32_t nlost;
    uint64_t lost_ms;
    /* the list */
    uint32_t list_rva, rows, stride, row;
    uint64_t list;
    uint32_t rb_first, rb_n;                    /* rows in rowbuf */
    /* where the list may be: a window of globals, and the candidate under the lens */
    uint64_t win_va, wide;
    uint32_t win_n, gpos, win_ok, p_n, p_s, p_off, p_in, odd;
    uint64_t p_p;
    /* the slow search */
    uint64_t zlo[VM_ZONES], zhi[VM_ZONES], total, done, at, b_va;
    uint32_t nz, z, holes, b_len, b_pos, b_end, b_want, b_got, b_len_all, tried, cutoff;
    uint64_t next_ms, began_ms, last_ms, took_ms, apply_ms, attach_ms, slow_ms, slow_wait;
    uint32_t credit, budget;
    uint64_t call_t0;
    uint32_t reads, lies;                       /* lies: "fine", and not a byte came */
    uint64_t bytes, us_sum, us_max;
    float    before[12], now[12], hi746, lo706;
    int      now_ok;
    /* files */
    const char *file, *learn;
    FILE    *f;
    uint32_t f_bytes, f_list, kept_bytes;
    uint64_t f_va, f_to, sample_ms;
    struct vm_sample smp[30];
    uint32_t nsmp;
    uint8_t  span[2][VM_SPAN];
    uint8_t  win[VM_WIN];
    uint8_t  rowbuf[VM_CHUNK];
    uint8_t  buf[VM_BUF];
};

static void vm_say(struct vm *m, const char *lvl, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void vm_rec(struct vm *m, uint16_t type, uint16_t flag, uint32_t row, uint64_t va, const void *p, uint32_t len);
static void vm_say(struct vm *m, const char *lvl, const char *fmt, ...) {
    char t[400];
    __builtin_va_list ap;
    int n;
    __builtin_va_start(ap, fmt);
    n = vsnprintf(t, sizeof(t), fmt, ap);
    __builtin_va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof(t)) n = (int)sizeof(t) - 1;
    vm_rec(m, VM_REC_TEXT, 0u, 0u, 0u, t, (uint32_t)n);
    if (m->io.log) m->io.log(m->io.ctx, lvl, t);
}

/* ------------------------------------------------------------------ numbers */

static inline uint32_t vm_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4u); return v; }
static inline uint16_t vm_u16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2u); return v; }
static inline uint64_t vm_u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8u); return v; }

static float vm_half(uint16_t h) {
    uint32_t e = (h >> 10) & 31u, f = h & 0x3ffu, b;
    float v;
    if (e == 0u) v = (float)f * 5.9604644775390625e-8f;
    else { b = (e == 31u ? 0x7f800000u : (e + 112u) << 23) | (f << 13); memcpy(&v, &b, 4u); }
    return (h & 0x8000u) ? -v : v;
}
/* the three ways a value can be kept: a float, a half, and a half of half the value (as in the weather table) */
static int vm_val_is(const uint8_t *p, int kind, float want) {
    float v;
    if (kind == 0) memcpy(&v, p, 4u);
    else v = vm_half(vm_u16(p)) * (kind == 2 ? 2.0f : 1.0f);
    return fabsf(v - want) <= (kind ? 1.5e-3f : 1e-5f) * fabsf(want);
}
static int vm_ptr_ok(uint64_t p) { return !(p & 1u) && p >= 0x200000000ull && p < 0x800000000000ull; }
/* a name hash: neither small nor a round float */
static int vm_hashy(uint32_t h) { int b = __builtin_popcount(h); return (h >> 24) != 0u && b >= 6 && b <= 26; }

/* ------------------------------------------------------------------ memory */

static int vm_all_are(const uint8_t *p, uint32_t n, uint8_t v) {
    for (uint32_t i = 0u; i < n; i++) if (p[i] != v) return 0;
    return 1;
}
/* On this console a read can say "fine" and copy nothing. The buffer is marked first; an end that still has the mark is
 * read again over another mark. */
static int vm_read(struct vm *m, uint64_t va, void *out, uint32_t len) {
    uint8_t *o = (uint8_t *)out, c[16];
    uint32_t n = len < 16u ? len : 16u;
    if (!len) return -1;
    memset(o, 0x5a, len);
    m->reads++;
    m->bytes += len;
    if (m->io.read(m->io.ctx, va, o, len) != 0) return -1;
    for (uint32_t e = 0u; e < 2u; e++) {
        uint32_t at = e ? len - n : 0u;
        if (!vm_all_are(o + at, n, 0x5au)) continue;
        memset(c, 0xa5, sizeof(c));
        m->reads++;
        if (m->io.read(m->io.ctx, va + at, c, n) != 0 || !vm_all_are(c, n, 0x5au)) { m->lies++; return -1; }
    }
    return 0;
}
/* Memory that can be read and is not code: how much of it from va on; 0 none. *w: it can be written too. Every address
 * that comes out of the game goes through here before it is read. */
static int vm_region(struct vm *m, uint64_t va, uint64_t *lo, uint64_t *hi) {
    int prot;
    *lo = *hi = 0u;                             /* a negative answer fills in nothing */
    prot = m->io.region(m->io.ctx, va, lo, hi);
    if (prot == -2) m->nomap = 1;
    return prot < 0 || va < *lo || va >= *hi ? -1 : prot & 7;
}
static uint64_t vm_room(struct vm *m, uint64_t va, int *w) {
    uint64_t lo, hi;
    int prot = vm_region(m, va, &lo, &hi);
    if (w) *w = 0;
    if (prot < 0 || (prot & 5) != 1) return 0u;
    if (w) *w = (prot & 2) != 0;
    return hi - va;
}
static int vm_late(const struct vm *m) { return m->io.us && m->io.us(m->io.ctx) - m->call_t0 > VM_CALL_US; }

/* ------------------------------------------------------------------ recognising a list of {variable, value} */

/* Is the number `id` within 2 KiB of off? Cheap, and it saves nearly all of the work below. */
static int vm_has(const uint8_t *b, uint32_t len, uint32_t off, uint32_t id, int hashed) {
    uint32_t lo = off > 2048u ? off - 2048u : 0u, hi = off + 2048u < len ? off + 2048u : len;
    if (hashed) { for (lo += (off - lo) & 3u; lo + 4u <= hi; lo += 4u) if (vm_u32(b + lo) == id) return 1; }
    else        { for (; lo + 2u <= hi; lo += 2u) if (vm_u16(b + lo) == id) return 1; }
    return 0;
}

/* Position of every item of the signature on a grid of `s` bytes through `off` (where item 0 is). from: 0 = only after
 * item 0, which has the lowest number (the lists seen in other games are in order), so that the end of the list before
 * it cannot be taken for its own; -64 = on both sides. */
static uint32_t vm_grid(const uint8_t *b, uint32_t len, uint32_t off, uint32_t s, const struct vm_sig *g, int hashed, int from, int k[11]) {
    uint32_t n = 1u, w = hashed ? 4u : 2u;
    for (uint32_t j = 0u; j < g->n; j++) k[j] = 1000;
    k[0] = 0;
    for (int q = from; q <= 64; q++) {
        int64_t p = (int64_t)off + (int64_t)q * (int64_t)s;
        uint32_t id;
        if (q == 0 || p < 0 || p + w > (int64_t)len) continue;
        id = hashed ? vm_u32(b + p) : vm_u16(b + p);
        for (uint32_t j = 1u; j < g->n; j++)
            if (id == (hashed ? g->it[j].hash : g->it[j].var) && (k[j] == 1000 || (q < 0 ? -q : q) < (k[j] < 0 ? -k[j] : k[j]))) {
                n += k[j] == 1000;
                k[j] = q;
            }
    }
    return n;
}

/* A column of values: item j at origin + k[j] * step. How many are exactly right; 0 unless the first three are. */
static uint32_t vm_column(const uint8_t *b, uint32_t len, int64_t origin, uint32_t step, int kind, const struct vm_sig *g, const int k[11]) {
    uint32_t n = 0u, w = kind ? 2u : 4u;
    for (uint32_t j = 0u; j < g->n; j++) {
        int64_t p = origin + (int64_t)k[j] * (int64_t)step;
        int ok = k[j] != 1000 && p >= 0 && p + w <= (int64_t)len && vm_val_is(b + p, kind, g->it[j].val);
        if (j < 3u && !ok) return 0u;
        n += (uint32_t)ok;
    }
    return n;
}

/* The numbers of a column become cells, all those that are right: the ones to change and the ones that prove, later on,
 * that this is still the same effect. Offsets are from the start of each buffer until vm_bases(). */
struct vm_place { const uint8_t *ib, *vb; uint32_t ilen, vlen; uint64_t iva, vva; };
static void vm_add_cells(struct vm_hit *h, const struct vm_sig *g, const struct vm_place *q, int64_t origin, uint32_t step,
                         int kind, uint32_t off, uint32_t s, int hashed, const int k[11], int32_t io[VM_CELLS], int32_t vo[VM_CELLS]) {
    uint32_t w = kind ? 2u : 4u;
    for (uint32_t j = 0u; j < g->n; j++) {
        int64_t p = origin + (int64_t)k[j] * (int64_t)step, i = (int64_t)off + (int64_t)k[j] * (int64_t)s;
        struct vm_cell *c;
        if (h->ncell >= VM_CELLS || k[j] == 1000 || p < 0 || p + w > (int64_t)q->vlen || !vm_val_is(q->vb + p, kind, g->it[j].val)) continue;
        io[h->ncell] = (int32_t)i;
        vo[h->ncell] = (int32_t)p;
        c = &h->c[h->ncell++];
        memset(c, 0, sizeof(*c));
        c->len = (uint8_t)w;
        c->orig = kind ? vm_u16(q->vb + p) : vm_u32(q->vb + p);
        c->id_len = hashed ? 4u : 2u;
        c->id = hashed ? g->it[j].hash : g->it[j].var;
        c->cut = g->it[j].cut;
    }
}
static int vm_bases(struct vm_hit *h, const struct vm_place *q, const int32_t io[VM_CELLS], const int32_t vo[VM_CELLS]) {
    int32_t i0 = io[0], i1 = io[0], v0 = vo[0], v1 = vo[0];
    for (uint32_t c = 0u; c < h->ncell; c++) {
        if (io[c] < i0) i0 = io[c];
        if (io[c] + h->c[c].id_len > i1) i1 = io[c] + h->c[c].id_len;
        if (vo[c] < v0) v0 = vo[c];
        if (vo[c] + h->c[c].len > v1) v1 = vo[c] + h->c[c].len;
    }
    if (i1 - i0 > (int32_t)VM_SPAN || v1 - v0 > (int32_t)VM_SPAN) return 0;
    h->ida = q->iva + (uint32_t)i0; h->idn = (uint32_t)(i1 - i0);
    h->vala = q->vva + (uint32_t)v0; h->valn = (uint32_t)(v1 - v0);
    for (uint32_t c = 0u; c < h->ncell; c++) {
        h->c[c].id_off = (uint16_t)(io[c] - i0);
        h->c[c].off = (uint16_t)(vo[c] - v0);
    }
    return 1;
}

/* A list of nothing but variable numbers, each larger than the one before, through `off`: only the items inside it are
 * kept. Without this the variables of one list could be taken together with the values of the next one. */
static int vm_only_ids(const uint8_t *b, uint32_t len, uint32_t off, uint32_t s, const struct vm_sig *g, int whole, int k[11]) {
    int lo = 0, hi = 0;
    vm_grid(b, len, off, s, g, 0, -64, k);
#define VM_ID(q) (s == 4u ? vm_u32(b + (int64_t)off + (int64_t)(q) * 4) : vm_u16(b + (int64_t)off + (int64_t)(q) * 2))
    while (hi < 64 && off + (uint32_t)(hi + 2) * s <= len && VM_ID(hi + 1) > VM_ID(hi) && VM_ID(hi + 1) < VM_VARS) hi++;
    while (lo > -64 && (int64_t)off + (int64_t)(lo - 1) * (int64_t)s >= 0 && VM_ID(lo - 1) < VM_ID(lo)) lo--;
#undef VM_ID
    for (uint32_t j = 0u; j < g->n; j++)
        if (k[j] < lo || k[j] > hi) k[j] = 1000;
    /* reached through a pointer (whole): the list begins where the pointer says, or it is another effect's */
    return k[1] != 1000 && k[2] != 1000 && (!whole || (int64_t)off + (int64_t)lo * (int64_t)s == 0);
}

static uint32_t vm_common(const struct vm_sig *g, int k[11], uint32_t top) {
    uint32_t c = 0u;
    for (uint32_t j = 1u; j < g->n; j++) {
        uint32_t a = k[j] == 1000 ? 0u : (uint32_t)(k[j] < 0 ? -k[j] : k[j]);
        while (a) { uint32_t t = c % a; c = a; a = t; }
    }
    if (c < 2u || c > top) return 1u;
    for (uint32_t j = 1u; j < g->n; j++) if (k[j] != 1000) k[j] /= (int)c;
    return c;
}

/* Variables in one list, values in another: beside it (values within 2 KiB), or in the block of another pointer. The
 * values may come in twos or fours. */
static void vm_match_apart(const struct vm_place *q, uint32_t off, uint32_t s, uint32_t si, int whole, struct vm_hit *best) {
    static struct vm_hit h;
    const struct vm_sig *g = &VM_SIG[si];
    int same_block = q->ib == q->vb, k[11];
    int32_t io[VM_CELLS], vo[VM_CELLS];
    if (!vm_only_ids(q->ib, q->ilen, off, s, g, whole, k)) return;
    for (int kind = 0; kind < 3; kind++)
        for (uint32_t many = 1u; many <= 4u; many *= 2u) {
            uint32_t vw = kind ? 2u : 4u, top = 0u, where = 0u, last = 0u, same = 0u;
            uint32_t lo = same_block && off > 2048u ? off - 2048u : 0u, hi = same_block ? off + 2048u : 4096u;
            if (q->vlen < vw) continue;
            if (hi > q->vlen - vw) hi = q->vlen - vw;
            for (uint32_t p = lo + (uint32_t)((0u - (q->vva + lo)) & (vw - 1u)); p <= hi; p += vw) {
                uint32_t n;
                if (!vm_val_is(q->vb + p, kind, g->it[0].val) || (n = vm_column(q->vb, q->vlen, p, vw * many, kind, g, k)) == 0u) continue;
                if (n > top) { top = n; where = last = p; same = 1u; }
                else if (n == top) { same++; last = p; }
            }
            /* none, or two places as good as each other that are not one group: no guessing */
            if (!top || same > many || last - where >= vw * many || top <= best->score) continue;
            memset(&h, 0, sizeof(h));
            h.sig = (uint8_t)si; h.stride = (uint8_t)s; h.va = q->iva + off; h.vkind = (uint8_t)kind; h.soa = (uint8_t)many; h.score = (uint8_t)top;
            for (uint32_t p = where; p <= last; p += vw)
                if (vm_column(q->vb, q->vlen, p, vw * many, kind, g, k) == top) vm_add_cells(&h, g, q, p, vw * many, kind, off, s, 0, k, io, vo);
            if (vm_bases(&h, q, io, vo)) *best = h;
        }
}

/* Is item 0 of signature `si` at `off`, with the rest of its list around it? The best reading of it. */
static int vm_match(const uint8_t *b, uint32_t len, uint64_t va, uint32_t off, uint32_t si, int hashed, int whole, struct vm_hit *best) {
    static const uint8_t STRIDE[] = { 8, 12, 4, 6, 16, 10, 20, 24, 32, 28, 14, 2 };
    static struct vm_hit h;
    const struct vm_sig *g = &VM_SIG[si];
    const struct vm_place q = { b, b, len, len, va, va };
    int32_t io[VM_CELLS], vo[VM_CELLS];
    int k[11];
    best->score = best->ncell = 0u;
    for (uint32_t j = 1u; j < 3u; j++) if (!vm_has(b, len, off, hashed ? g->it[j].hash : g->it[j].var, hashed)) return 0;
    for (uint32_t t = 0u; t < 2u * sizeof(STRIDE) && best->score < g->n; t++) {
        uint32_t s = STRIDE[t % sizeof(STRIDE)], w = hashed ? 4u : 2u;
        if ((hashed && (s & 3u)) || vm_grid(b, len, off, s, g, hashed, t < sizeof(STRIDE) ? 0 : -64, k) < 3u || k[1] == 1000 || k[2] == 1000) continue;
        s *= vm_common(g, k, 32u / s);              /* pairs of 16 bytes are also on a grid of 8: take the widest one */
        /* the value beside the variable, before or after it */
        for (int kind = 0; kind < 3; kind++) {
            int vw = kind ? 2 : 4;
            memset(&h, 0, sizeof(h));
            h.sig = (uint8_t)si; h.stride = (uint8_t)s; h.va = va + off; h.vkind = (uint8_t)kind;
            for (int d = -(int)s + vw; d + vw <= (int)s; d += 2) {
                uint32_t n;
                if ((d < 0 ? d + vw > 0 : d < (int)w) || (kind == 0 && ((va + off + (uint64_t)(int64_t)d) & 3u))) continue;
                n = vm_column(b, len, (int64_t)off + d, s, kind, g, k);
                if (!n) continue;
                vm_add_cells(&h, g, &q, (int64_t)off + d, s, kind, off, s, hashed, k, io, vo);
                if (n > h.score) h.score = (uint8_t)n;
            }
            if (h.ncell && h.score > best->score && vm_bases(&h, &q, io, vo)) *best = h;
        }
        if ((s == 2u || s == 4u) && !hashed) vm_match_apart(&q, off, s, si, whole, best);
    }
    return best->ncell != 0u;
}

static int vm_sure(const struct vm_hit *h) { return h->score >= VM_SIG[h->sig].need; }

static void vm_note(struct vm *m, const struct vm_hit *h, uint32_t row, uint32_t hash, uint64_t ptr, int listed) {
    struct vm_hit *e = NULL;
    uint32_t s = h->sig;
    if (!vm_sure(h)) {
        for (uint32_t i = 0u; i < m->nnear[s] && i < VM_NEAR; i++) if (m->near[s][i].va == h->va) return;
        if (m->nnear[s] < VM_NEAR) {
            struct vm_near *n = &m->near[s][m->nnear[s]];
            n->sig = h->sig; n->score = h->score; n->stride = h->stride; n->listed = (uint8_t)listed;
            n->row = row; n->hash = hash; n->va = h->va;
        }
        m->nnear[s]++;
        return;
    }
    for (uint32_t i = 0u; i < m->nnear[s] && i < VM_NEAR; i++)          /* half of it had been seen at the end of a neighbour's piece */
        if (m->near[s][i].va == h->va && m->nnear[s] <= VM_NEAR) m->near[s][i--] = m->near[s][--m->nnear[s]];
    for (uint32_t i = 0u; i < m->nhit; i++)
        if (m->hit[i].sig == s && m->hit[i].vala == h->vala) e = &m->hit[i];
    if (e && (e->ours || !(listed && (!e->listed || ptr > e->ptr)))) return;    /* known, and this is not a nearer owner */
    if (!e) {
        if (m->nkind[s] >= VM_QUOTA[s] || m->nhit >= VM_HITS) { m->drop[s]++; return; }
        e = &m->hit[m->nhit++];
        m->nkind[s]++;
    }
    *e = *h;
    e->listed = (uint8_t)listed;
    e->row = row; e->hash = hash; e->ptr = ptr;
}

/* Every list of pairs in a piece of memory, from *pos on. Only those whose first variable is before `end` count (pieces
 * overlap). Stops when the time of this call is over, or after `tries` places; returns 1 when it is done. */
static int vm_scan(struct vm *m, const uint8_t *b, uint32_t len, uint32_t *pos, uint32_t end, uint64_t va, uint32_t row, uint32_t hash,
                   uint64_t ptr, int listed, int whole, uint32_t tries) {
    static struct vm_hit h;
    uint32_t o = *pos;
    for (; o + 4u <= len && o < end; o += 2u) {
        uint16_t v = vm_u16(b + o);
        for (uint32_t s = 0u; s < 2u; s++) {
            const struct vm_item *k = &VM_SIG[s].it[0];
            int hashed = v == (uint16_t)k->hash && !((va + o) & 3u) && vm_u32(b + o) == k->hash;
            if (v != k->var && !hashed) continue;
            if (vm_match(b, len, va, o, s, hashed, whole, &h)) vm_note(m, &h, row, hash, ptr, listed);
            if (tries && !--tries) { m->cutoff++; *pos = end; return 1; }
            if (!tries && vm_late(m)) { *pos = o + 2u; return 0; }
        }
    }
    *pos = o;
    return 1;
}

/* ------------------------------------------------------------------ files */

/* The file is written beside the old one and takes its place at the end, unless the old one has the list and this one
 * does not. */
static void vm_rec(struct vm *m, uint16_t type, uint16_t flag, uint32_t row, uint64_t va, const void *p, uint32_t len) {
    struct vm_rec r = { VM_REC_MAGIC, type, flag, len, row, va };
    uint32_t top = type == VM_REC_ROW || type == VM_REC_BLOCK || type == VM_REC_ODD ? VM_FILE_ROWS : VM_FILE_ROWS + 0x20000u;
    if (!m->f || m->f_bytes + sizeof(r) + len > top) return;
    if (fwrite(&r, 1, sizeof(r), m->f) == sizeof(r) && fwrite(p, 1, len, m->f) == len) m->f_bytes += (uint32_t)sizeof(r) + len;
    else { fclose(m->f); m->f = NULL; }         /* disk full: the search goes on without it */
}
static int vm_name(const struct vm *m, const char *more, char *out, size_t cap) {
    return m->learn && snprintf(out, cap, "%s%s", m->learn, more) < (int)cap;
}
static uint64_t vm_frame(const struct vm *m) { return m->base + VM_RVA_FRAME + (m->game ? VM_FRAME_GAME : 0u); }
static void vm_rec_frame(struct vm *m) {
    uint8_t f[VM_VARS * 4u];
    if (m->f && vm_read(m, vm_frame(m), f, sizeof(f)) == 0) vm_rec(m, VM_REC_FRAME, 0u, (uint32_t)(m->last_ms - m->attach_ms), vm_frame(m), f, sizeof(f));
}
static void vm_learn_open(struct vm *m) {
    char n[256];
    uint32_t h[4] = { m->pid, 0u, VM_SAMPLE_MS, 1u };
    if (m->f) { fclose(m->f); m->f = NULL; }
    m->f_bytes = m->f_list = 0u;
    m->f_va = m->f_to = 0u;
    if (!vm_name(m, ".tmp", n, sizeof(n)) || !(m->f = fopen(n, "wb"))) return;
    vm_rec(m, VM_REC_HEAD, 0u, 0u, m->base, h, sizeof(h));
    vm_rec_frame(m);
}
/* The samples of the file that is about to be replaced go on in the new one. */
static void vm_carry(struct vm *m, const char *to) {
    FILE *a = fopen(m->learn, "rb"), *b = a ? fopen(to, "ab") : NULL;
    struct vm_rec r;
    while (b && fread(&r, 1, sizeof(r), a) == sizeof(r) && r.magic == VM_REC_MAGIC) {
        if (r.type == VM_REC_SAMPLE && r.len <= sizeof(m->smp) && m->f_bytes + sizeof(r) + r.len <= VM_FILE_MAX) {
            uint8_t s[sizeof(m->smp)];
            if (fread(s, 1, r.len, a) != r.len || fwrite(&r, 1, sizeof(r), b) != sizeof(r) || fwrite(s, 1, r.len, b) != r.len) break;
            m->f_bytes += (uint32_t)sizeof(r) + r.len;
        } else if (fseek(a, (long)r.len, SEEK_CUR) != 0) break;
    }
    if (a) fclose(a);
    if (b) fclose(b);
}
static void vm_learn_close(struct vm *m) {
    char n[256];
    uint8_t h[sizeof(struct vm_rec)];
    FILE *f;
    int ok, old = 0;
    if (!m->f) { if (vm_name(m, ".tmp", n, sizeof(n))) remove(n); return; }     /* the disk was full: not even what was written stays */
    vm_rec_frame(m);
    ok = m->f != NULL;
    if (ok && m->f_list) {                      /* the head says that the list is in it */
        struct vm_rec r = { VM_REC_MAGIC, VM_REC_HEAD, 1u, 16u, 0u, m->base };
        ok = fflush(m->f) == 0 && fseek(m->f, 0, SEEK_SET) == 0 && fwrite(&r, 1, sizeof(r), m->f) == sizeof(r);
    }
    if (m->f && fclose(m->f) != 0) ok = 0;
    m->f = NULL;
    if (!vm_name(m, ".tmp", n, sizeof(n))) return;
    if (!m->f_list && (f = fopen(m->learn, "rb")) != NULL) {
        old = fread(h, 1, sizeof(h), f) == sizeof(h) && vm_u32(h) == VM_REC_MAGIC && h[4] == VM_REC_HEAD && h[6] == 1u;
        fclose(f);
    }
    if (ok && !old) vm_carry(m, n);
    if (!ok || old || rename(n, m->learn) != 0) remove(n);
    else m->kept_bytes = m->f_bytes;
}
static uint32_t vm_learn_size(struct vm *m) {   /* what the page can hand out */
    FILE *f;
    long n;
    if (m->kept_bytes || !m->learn) return m->kept_bytes;
    if (!(f = fopen(m->learn, "rb"))) return 0u;
    n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
    fclose(f);
    return m->kept_bytes = n > 0 ? (uint32_t)n : 0u;
}
static void vm_samples_out(struct vm *m) {
    struct vm_rec r = { VM_REC_MAGIC, VM_REC_SAMPLE, 0u, m->nsmp * (uint32_t)sizeof(m->smp[0]), m->pid, 0u };
    FILE *f;
    if (!m->nsmp || !m->learn) return;
    if (vm_learn_size(m) + sizeof(r) + r.len <= VM_FILE_MAX && (f = fopen(m->learn, "ab")) != NULL) {
        if (fwrite(&r, 1, sizeof(r), f) == sizeof(r) && fwrite(m->smp, 1, r.len, f) == r.len) m->kept_bytes += (uint32_t)sizeof(r) + r.len;
        fclose(f);
    }
    m->nsmp = 0u;
}

static uint32_t vm_sum(const struct vm_save *s) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(struct vm_save, sum); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static struct vm_save vm_sv, vm_sv2;
static int vm_store(struct vm *m) {
    struct vm_save *s = &vm_sv;
    char tmp[256];
    FILE *f;
    int ok;
    if (!m->file) return 1;
    memset(s, 0, sizeof(*s));
    memcpy(s->magic, "VTEDGE2", 8u);
    s->pid = m->pid; s->base = m->base; s->settled = (uint32_t)m->settled;
    s->list_rva = m->list_rva; s->list = m->list; s->rows = m->rows; s->stride = m->stride;
    memcpy(s->hit, m->hit, m->nhit * sizeof(s->hit[0]));
    s->nhit = m->nhit;
    for (uint32_t i = 0u; i < m->nlost && s->nhit < VM_HITS; i++) s->hit[s->nhit++] = m->lost[i];
    s->sum = vm_sum(s);
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", m->file) >= (int)sizeof(tmp) || !(f = fopen(tmp, "wb"))) return 0;
    ok = fwrite(s, 1, sizeof(*s), f) == sizeof(*s) && fflush(f) == 0;
    if (ok) (void)fsync(fileno(f));             /* also when the whole console goes down */
    ok = (fclose(f) == 0) && ok && rename(tmp, m->file) == 0;
    if (!ok) { remove(tmp); return 0; }
    if (!(f = fopen(m->file, "rb"))) return 0;
    ok = fread(&vm_sv2, 1, sizeof(vm_sv2), f) == sizeof(vm_sv2);
    fclose(f);
    return ok && memcmp(s, &vm_sv2, sizeof(*s)) == 0;
}
static void vm_forget(struct vm *m) { if (m->nlost) vm_store(m); else if (m->file) remove(m->file); }

/* ------------------------------------------------------------------ the state of an effect, and writing */

enum { VM_GONE = 0, VM_GAME = 1, VM_ZERO = 2, VM_MIXED = 3, VM_UNREAD = 4 };
/* All the numbers of the effect at once, right now: those we never touch have to be what they were. */
static int vm_look_hit(struct vm *m, const struct vm_hit *h) {
    const uint8_t *ib = m->span[0], *vb = m->span[1];
    uint64_t lo = h->ida < h->vala ? h->ida : h->vala, hi = h->ida + h->idn > h->vala + h->valn ? h->ida + h->idn : h->vala + h->valn;
    int r = 0;
    if (!h->ncell || h->ncell > VM_CELLS || !h->idn || !h->valn || h->idn > VM_SPAN || h->valn > VM_SPAN) return VM_GONE;
    if (hi - lo <= VM_SPAN) {
        if (vm_read(m, lo, m->span[0], (uint32_t)(hi - lo)) != 0) return VM_UNREAD;
        ib = m->span[0] + (h->ida - lo);
        vb = m->span[0] + (h->vala - lo);
    } else if (vm_read(m, h->ida, m->span[0], h->idn) != 0 || vm_read(m, h->vala, m->span[1], h->valn) != 0) {
        return VM_UNREAD;
    }
    for (uint32_t i = 0u; i < h->ncell; i++) {
        const struct vm_cell *c = &h->c[i];
        uint32_t id, v;
        if ((uint32_t)c->id_off + c->id_len > h->idn || (uint32_t)c->off + c->len > h->valn || (c->len != 2u && c->len != 4u)) return VM_GONE;
        id = c->id_len == 4u ? vm_u32(ib + c->id_off) : vm_u16(ib + c->id_off);
        v = c->len == 4u ? vm_u32(vb + c->off) : vm_u16(vb + c->off);
        if (id != c->id || (!c->cut && v != c->orig) || (c->cut && v != 0u && v != c->orig)) return VM_GONE;
        if (c->cut) r |= v == 0u ? VM_ZERO : VM_GAME;
    }
    return r;
}
/* 1 written, 0 nothing to do, -1 not possible. zero: our zeros in, or the game's own values back. */
static int vm_put(struct vm *m, struct vm_hit *h, int zero) {
    int want = zero ? VM_ZERO : VM_GAME, s = vm_look_hit(m, h), w, bad = 0;     /* right before the write: the game goes on running */
    if (s == want) { h->ours = (uint8_t)zero; return 0; }
    if (s != VM_GAME && s != VM_ZERO && s != VM_MIXED) return -1;
    if (vm_room(m, h->vala, &w) < h->valn || !w) return -1;
    if (zero) h->ours = 1u;
    for (uint32_t i = 0u; i < h->ncell; i++) {
        const struct vm_cell *c = &h->c[i];
        uint32_t v = zero ? 0u : c->orig;
        if (!c->cut || m->io.write(m->io.ctx, h->vala + c->off, &v, c->len) == 0) continue;
        if (zero) return -1;
        bad = 1;                                /* on the way back the others go back all the same */
    }
    if (bad || vm_look_hit(m, h) != want) return -1;
    h->ours = (uint8_t)zero;
    return 1;
}
/* zero: our zeros into the kinds that are wanted, and the game's values back into the others; if not, back into all */
static uint32_t vm_all(struct vm *m, int zero, uint32_t *wrote) {
    uint32_t bad = 0u;
    *wrote = 0u;
    if (m->io.fresh) m->io.fresh(m->io.ctx);
    for (uint32_t i = 0u; i < m->nhit; i++) {
        int r;
        int in = zero && (m->kinds >> m->hit[i].sig & 1);
        if (!in && !m->hit[i].ours) continue;
        r = vm_put(m, &m->hit[i], in);
        bad += r < 0;
        *wrote += r > 0;
    }
    return bad;
}

static void vm_lose(struct vm *m, const struct vm_hit *h) { if (m->nlost < VM_HITS) m->lost[m->nlost++] = *h; }
/* 1 = some of them hold the game's values again */
static int vm_try_lost(struct vm *m) {
    uint32_t was = m->nlost, back = 0u;
    for (uint32_t i = 0u; i < m->nlost;) {
        int s = vm_look_hit(m, &m->lost[i]);
        if (s == VM_UNREAD || ((s == VM_ZERO || s == VM_MIXED) && vm_put(m, &m->lost[i], 0) < 0)) { i++; continue; }
        back += s != VM_GONE;
        m->lost[i] = m->lost[--m->nlost];
    }
    if (was != m->nlost) { if (m->nhit && m->dirty) vm_store(m); else vm_forget(m); }
    return back != 0u;
}

/* What an earlier daemon wrote in this same game: a zeroed effect no longer looks like one, so this is the only way.
 * 1 = known again; 0 = nothing of this game; -1 = the last game ended right after a change. */
static int vm_load(struct vm *m) {
    struct vm_save *s = &vm_sv;
    FILE *f = m->file ? fopen(m->file, "rb") : NULL;
    int ok;
    m->nhit = m->nkind[0] = m->nkind[1] = 0u;
    if (!f) return 0;
    ok = fread(s, 1, sizeof(*s), f) == sizeof(*s);
    fclose(f);
    if (!ok || memcmp(s->magic, "VTEDGE2", 8u) != 0 || s->sum != vm_sum(s) || s->nhit > VM_HITS) { vm_forget(m); return 0; }
    for (uint32_t i = 0u; s->pid == m->pid && s->base == m->base && i < s->nhit; i++) {
        int r = s->hit[i].sig < 2u ? vm_look_hit(m, &s->hit[i]) : VM_GONE;
        if (r == VM_GONE) continue;             /* not readable at this instant is not gone */
        m->hit[m->nhit++] = s->hit[i];
        m->nkind[s->hit[i].sig]++;
    }
    if (m->nhit) {
        m->settled = (int)s->settled;
        m->list_rva = s->list_rva; m->list = s->list; m->rows = s->rows; m->stride = s->stride;
        if (m->stride < 0x20u || m->stride > 0x800u) m->list_rva = m->rows = 0u;
        return 1;
    }
    if ((s->pid != m->pid || s->base != m->base) && !s->settled) return -1;
    vm_forget(m);
    return 0;
}

/* ------------------------------------------------------------------ what the game draws with */

static const uint16_t VM_AT[12] = { 746, 749, 750, 711, 712, 713, 733, 734, 735, 704, 705, 706 };
static int vm_look_frame(struct vm *m, float out[12]) {
    float f[VM_FRAME_N];
    if (vm_read(m, vm_frame(m) + VM_FRAME_FIRST * 4u, f, sizeof(f)) != 0) return 0;
    if (m->game && (f[723u - VM_FRAME_FIRST] != 0.5f || f[724u - VM_FRAME_FIRST] != 0.5f || f[725u - VM_FRAME_FIRST] != 0.5f)) return 0;    /* the same in every weather: else it is not that */
    for (uint32_t i = 0u; i < 12u; i++) out[i] = fabsf(f[VM_AT[i] - VM_FRAME_FIRST]) < 1e6f ? f[VM_AT[i] - VM_FRAME_FIRST] : -1.0f;
    return 1;
}
static void vm_look_now(struct vm *m) {
    m->now_ok = vm_look_frame(m, m->now);
    if (!m->now_ok) return;
    if (m->now[0] > m->hi746) m->hi746 = m->now[0];
    if (m->now[11] < m->lo706) m->lo706 = m->now[11];
}

static const char *vm_state_name(const struct vm *m) {
    static const char *const N[] = { "off", "list", "list", "search", "apply", "applied", "restore", "found", "not_found", "waiting", "held", "stopped" };
    static const char *const W[] = { "stopped", "too_many", "disk", "write", "read" };
    if (m->state == VM_STOP) return W[m->why];
    if (m->state == VM_NONE && m->nkind[0] + m->nkind[1] == 0u && m->rows && !m->sweeps) return "unknown";      /* the list, but in no form we know */
    return N[m->state];
}
/* in: which of the three is at work in the picture at this moment: 1 the vignette, 2 the dark edges, 4 the gradient of
 * the sky darkens the bottom. now: 746 | 711 712 713 | 733 734 735 | 704 705 706. */
static int vm_json(const struct vm *m, const char *more, char *b, size_t cap) {
    uint32_t pct = m->total ? (uint32_t)(m->done * 100u / m->total) : 0u, ch[2] = { 0u, 0u };
    const float *n = m->now;
    int in = !m->now_ok ? 0 : (n[0] >= 0.05f ? 1 : 0) | (n[5] > 0.0f || n[3] > 0.0f ? 2 : 0) | (n[11] < 0.95f ? 4 : 0);
    for (uint32_t i = 0u; i < m->nhit; i++) ch[m->hit[i].sig] += m->hit[i].ours;
    for (uint32_t i = 0u; i < m->nlost; i++) ch[m->lost[i].sig]++;
    return snprintf(b, cap, "{\"state\":\"%s\",\"pct\":%u,\"effects\":%u,\"found\":[%u,%u],\"changed\":[%u,%u],\"near\":[%u,%u],\"more\":%u,\"again\":%u,"
                    "\"ok\":%d,\"in\":%d,\"now\":[%.3f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f],\"was\":[%.3f,%.2f],\"seen\":[%.3f,%.2f],"
                    "\"cost\":[%u,%llu,%llu,%llu],\"ms\":%llu,\"bytes\":%u%s}",
                    vm_state_name(m), pct > 100u ? 100u : pct, m->rows, m->nkind[0], m->nkind[1], ch[0], ch[1], m->nnear[0], m->nnear[1], m->drop[0] + m->drop[1], m->again,
                    m->now_ok, in, (double)n[0], (double)n[3], (double)n[4], (double)n[5], (double)n[6], (double)n[7], (double)n[8], (double)n[9], (double)n[10], (double)n[11],
                    (double)m->before[0], (double)m->before[5], (double)m->hi746, (double)m->lo706,
                    m->reads, (unsigned long long)(m->bytes >> 10), (unsigned long long)(m->us_sum / 1000u), (unsigned long long)(m->us_max / 100u),
                    (unsigned long long)m->took_ms, m->kept_bytes, more);
}

/* ------------------------------------------------------------------ steps */

static void vm_drop_hits(struct vm *m) {
    m->nhit = m->nkind[0] = m->nkind[1] = m->drop[0] = m->drop[1] = m->nnear[0] = m->nnear[1] = m->cutoff = 0u;
}
static void vm_restart(struct vm *m, uint64_t now) {
    vm_drop_hits(m);
    m->state = VM_GLOBALS;
    m->list = m->wide = m->total = m->done = 0u;
    m->list_rva = m->rows = m->stride = m->nz = m->z = m->holes = m->odd = m->b_len = 0u;
    m->win_va = m->base + VM_RVA_LIST_LO;
    m->win_n = VM_WIN;
    m->win_ok = m->gpos = 0u;
    m->p_p = 0u;
    m->next_ms = m->began_ms = now;
    m->nomap = 0;
    if (m->io.fresh) m->io.fresh(m->io.ctx);
    if (!m->nosweep) vm_learn_open(m);
}
/* The effects of the known list, from row `from` on. */
static void vm_read_list(struct vm *m, uint32_t from, uint64_t now) {
    m->state = VM_LIST;
    m->row = from;
    m->rb_n = 0u;
    m->total = m->rows;
    m->done = from;
    m->next_ms = m->began_ms = now;
}

static void vm_attach(struct vm *m, const struct vm_io *io, uint32_t pid, uint64_t base, const char *file, const char *learn, uint64_t now) {
    int r;
    if (m->f) fclose(m->f);
    memset(m, 0, offsetof(struct vm, span));
    m->io = *io;
    m->pid = pid;
    m->base = base;
    m->file = file;
    m->learn = learn;
    m->kinds = VM_KIND_V | VM_KIND_E;
    m->lo706 = 99.0f;
    m->attach_ms = m->last_ms = now;
    vm_learn_size(m);
    r = vm_load(m);
    if (r > 0) {                                /* whatever the setting is now: known, so that it can be put back */
        for (uint32_t i = 0u; i < m->nhit; i++) m->hit[i].ours = vm_look_hit(m, &m->hit[i]) != VM_GAME;
        m->dirty = 1;
        m->state = VM_BACK;
        m->next_ms = now;
        vm_say(m, "INFO", "effects changed earlier in this game are still known (%u)", m->nhit);
    }
    m->held = r < 0;
}
static void vm_detach(struct vm *m) {
    vm_learn_close(m);
    vm_samples_out(m);
    m->pid = 0u;
}

static void vm_done_search(struct vm *m, uint64_t now, int state) {
    m->took_ms = now - m->began_ms;
    vm_say(m, "INFO", "the search took %llu ms: %u reads, %llu KiB, %llu ms of our own time, %llu.%llu ms the longest turn, %u places unreadable, %u reads that copied nothing",
           (unsigned long long)m->took_ms, m->reads, (unsigned long long)(m->bytes >> 10), (unsigned long long)(m->us_sum / 1000u),
           (unsigned long long)(m->us_max / 1000u), (unsigned long long)(m->us_max / 100u % 10u), m->holes, m->lies);
    vm_learn_close(m);
    m->looked = 1;
    m->state = state;
    m->next_ms = now;
}

static int vm_have(const struct vm *m) { return (m->nkind[0] && (m->kinds & 1)) || (m->nkind[1] && (m->kinds & 2)); }

/* want: VM_WANT_*. Leaving OFF puts everything back. kinds: which of the two to switch off. */
static void vm_want(struct vm *m, int want, int kinds, uint64_t now) {
    if (!m->pid) return;
    if (m->held && want != VM_WANT_OFF) { m->held = 0; vm_forget(m); }          /* the user has it off: when he chooses it again, it is on purpose */
    if (m->want == want && m->kinds == kinds) return;
    m->want = want;
    m->kinds = kinds;
    m->tries = m->wfails = m->sweeps = 0u;
    m->nosweep = 0;
    m->slow_wait = 30000u;
    m->slow_ms = now;
    m->quiet = want == VM_WANT_LOOK;
    if (m->held) {
        m->state = VM_HELD;
        vm_say(m, "WARN", "the last game ended within a minute of the change: nothing is changed until the option is chosen again");
        return;
    }
    if (m->dirty) {                             /* OFF again: what is known goes on; anything else: back first */
        m->state = want == VM_WANT_OFF && vm_have(m) ? VM_APPLY : VM_BACK;
        m->next_ms = now;
    } else if (want == VM_WANT_OFF) {
        if (m->state == VM_LOOKED && vm_have(m)) { m->state = VM_APPLY; m->next_ms = now; }
        else if (m->state != VM_LIST && m->state != VM_GLOBALS) vm_restart(m, now);     /* a search under way goes on, for him now */
    } else if (want == VM_WANT_LOOK && !m->looked) {
        vm_restart(m, now);
    } else if (m->state != VM_LOOKED && m->state != VM_NONE) {
        vm_learn_close(m);
        m->state = VM_IDLE;
    }
}

/* ---- where is the list? ---- */

/* The distance between rows: every row starts with a hash of its own, and pointers sit at the same places in all. */
static uint32_t vm_row_size(const uint8_t *b, uint32_t len, uint32_t n) {
    uint32_t best = 0u, bs = 0u;
    for (uint32_t s = 0x20u; s <= 0x800u; s += 8u) {
        uint32_t rows = len / s, good = 0u, ptrs = 0u;
        if (rows > n) rows = n;
        if (rows > 24u) rows = 24u;
        if (rows < 4u) continue;
        for (uint32_t r = 0u; r < rows; r++) {
            const uint8_t *q = b + r * s;
            uint32_t h = vm_u32(q), uniq = (uint32_t)vm_hashy(h);
            for (uint32_t t = 0u; uniq && t < r; t++) uniq = vm_u32(b + t * s) != h;
            good += uniq;
            if (good * 10u < (r + 1u) * 9u && r >= 9u) break;
            for (uint32_t c = 8u; c + 8u <= s; c += 8u)
                if (vm_ptr_ok(vm_u64(q + c)) && r && vm_ptr_ok(vm_u64(b + c))) { ptrs++; break; }
        }
        /* a multiple of the real distance is as good; the smallest one wins */
        if (good * 10u >= rows * 9u && good * 2u + ptrs > best + best / 8u) { best = good * 2u + ptrs; bs = s; }
    }
    return bs;
}
static void vm_odd(struct vm *m, uint32_t o, const char *why) {     /* looked like the list and is not: for the file, a few for the log */
    if (m->odd++ >= 64u) return;
    vm_rec(m, VM_REC_ODD, (uint16_t)m->p_s, m->p_n, m->p_p, m->rowbuf, m->p_in < 2048u ? m->p_in : 2048u);
    if (m->odd <= 6u)
        vm_say(m, "INFO", "not the list: %u at RVA 0x%llx, pointer 0x%llx, rows of %u bytes? %s", m->p_n,
               (unsigned long long)(m->win_va + o - m->base), (unsigned long long)m->p_p, m->p_s, why);
}
static uint32_t vm_list_found(struct vm *m, uint32_t o, uint64_t now) {
    m->list_rva = (uint32_t)(m->win_va + o - m->base);
    m->list = m->p_p;
    m->rows = m->p_n;
    m->stride = m->p_s;
    m->p_p = 0u;
    m->f_list = 1u;
    vm_say(m, "OK", "the game's list of picture effects: %u effects of %u bytes at 0x%llx (count at RVA 0x%x)", m->rows, m->stride,
           (unsigned long long)m->list, m->list_rva);
    vm_read_list(m, 0u, now);
    return 4096u;
}
/* One candidate, or one more piece of it. The rain effect decides, however far down the list it is. */
static uint32_t vm_step_window(struct vm *m, uint64_t now) {
    if (!m->win_ok) {
        if (vm_room(m, m->win_va, NULL) < m->win_n || vm_read(m, m->win_va, m->win, m->win_n) != 0) {
            if (m->wide) { m->win_n = 0u; m->win_ok = 1u; return 4096u; }
            m->next_ms = now + 5000u;
            m->nomap = 0;
            if (m->io.fresh) m->io.fresh(m->io.ctx);
            if (++m->tries >= 6u) {
                m->why = VM_WHY_READ;
                vm_say(m, "WARN", "the game's data or its memory map cannot be read; nothing changed");
                vm_done_search(m, now, VM_STOP);
            }
            return 0u;
        }
        m->win_ok = 1u;
        m->tries = 0u;
        if (!m->wide) vm_rec(m, VM_REC_GLOBALS, 0u, 0u, m->win_va, m->win, m->win_n);
        return m->win_n;
    }
    if (!m->p_p) {                              /* the next {count, pointer} */
        for (; m->gpos + 12u <= m->win_n; m->gpos += 4u) {
            uint32_t n = vm_u32(m->win + m->gpos), len;
            uint64_t p = vm_u64(m->win + m->gpos + 4u), room;
            int w;
            if (((m->win_va + m->gpos + 4u) & 7u) || n < 8u || n > VM_ROWS_MAX || !vm_ptr_ok(p) || (p & 7u)) continue;
            room = vm_room(m, p, &w);
            if (room < 0x400u || room < (uint64_t)n * 0x20u || !w) continue;
            len = room < VM_CHUNK ? (uint32_t)room : VM_CHUNK;
            m->p_n = n; m->p_p = p; m->p_in = len; m->p_off = 0u; m->p_s = 0u;
            if (vm_read(m, p, m->rowbuf, 64u) != 0 || !vm_hashy(vm_u32(m->rowbuf)) || vm_read(m, p, m->rowbuf, len) != 0 ||
                (m->p_s = vm_row_size(m->rowbuf, len, n)) == 0u) { m->p_p = 0u; m->gpos += 4u; return 128u; }
            if (room < (uint64_t)n * m->p_s) { vm_odd(m, m->gpos, "too short"); m->p_p = 0u; m->gpos += 4u; }
            return len;
        }
        return 0xffffffffu;                     /* the window is done */
    }
    if (m->p_off) {                             /* further down the list */
        m->p_in = (uint32_t)((uint64_t)(m->p_n - m->p_off) * m->p_s);
        if (m->p_in > VM_CHUNK) m->p_in = VM_CHUNK;
        if (vm_read(m, m->p_p + (uint64_t)m->p_off * m->p_s, m->rowbuf, m->p_in) != 0) m->p_in = 0u;
    }
    for (uint32_t r = 0u; (r + 1u) * m->p_s <= m->p_in && m->p_off + r < m->p_n; r++)
        if (vm_u32(m->rowbuf + r * m->p_s) == VM_RAIN) return vm_list_found(m, m->gpos, now);
    if (m->p_in >= m->p_s) m->p_off += m->p_in / m->p_s;
    if (m->p_in < m->p_s || m->p_off >= m->p_n) {
        vm_odd(m, m->gpos, m->p_in < m->p_s ? "a part cannot be read" : "no rain effect in it");
        m->p_p = 0u;
        m->gpos += 4u;
    }
    return m->p_in ? m->p_in : 4096u;
}
/* Not where it was expected: the four floats that follow the count at 0x374, anywhere in the program's data. */
static uint32_t vm_step_wide(struct vm *m) {
    static const uint32_t FOUR[4] = { 0xbf800000u, 0xbf800000u, 0xbf800000u, 0x3f800000u };
    uint64_t lo, hi, end = m->base + VM_RVA_BSS_END;
    uint32_t n;
    int prot;
    if (!m->wide) {
        m->wide = m->base + VM_RVA_DATA;
        m->total = VM_RVA_BSS_END - VM_RVA_DATA;
        vm_say(m, "INFO", "the list of picture effects is not where it was expected (RVA 0x%x..0x%x, %u things looked like one); looking in the rest of the program's data",
               VM_RVA_LIST_LO, VM_RVA_LIST_HI, m->odd);
    }
    if (m->wide >= end) return 0xffffffffu;
    m->done = m->wide - (m->base + VM_RVA_DATA);
    prot = vm_region(m, m->wide, &lo, &hi);
    if (prot != 3) { m->wide = prot < 0 ? m->wide + 0x4000u : hi; return 4096u; }
    if (hi > end) hi = end;
    n = hi - m->wide < VM_CHUNK ? (uint32_t)(hi - m->wide) : VM_CHUNK;
    if (n < 16u) { m->wide = hi; return 4096u; }
    if (vm_read(m, m->wide, m->buf, n) != 0) { m->holes++; m->wide += n; return n; }
    for (uint32_t o = 0u; o + 16u <= n; o += 4u) {
        uint64_t x = m->wide + o;
        if (vm_u32(m->buf + o) != FOUR[0] || memcmp(m->buf + o, FOUR, 16u) != 0) continue;
        m->win_n = x - lo < 0x800u ? (uint32_t)(x - lo) & ~7u : 0x800u;
        m->win_va = x - m->win_n;
        m->win_ok = m->gpos = 0u;
        m->wide = x + 16u;
        return n;
    }
    m->wide += hi - m->wide == n ? n : n - 12u;
    return n;
}

/* ---- the list ---- */

/* One effect: the row itself, and what each of its pointers points to. */
static uint32_t vm_step_row(struct vm *m) {
    struct { uint32_t at, len; uint64_t p; } bl[VM_PTRS];
    uint32_t used = 0u, hash, nb = 0u, zero = 0u;
    uint64_t va = m->list + (uint64_t)m->row * m->stride;
    const uint8_t *r;
    if (!m->rb_n || m->row < m->rb_first || m->row >= m->rb_first + m->rb_n) {
        uint32_t n = VM_CHUNK / m->stride;
        uint64_t room = vm_room(m, va, NULL);
        if (n > m->rows - m->row) n = m->rows - m->row;
        if ((uint64_t)n * m->stride > room) n = (uint32_t)(room / m->stride);
        if (!n || vm_read(m, va, m->rowbuf, n * m->stride) != 0) { m->holes++; m->row++; m->rb_n = 0u; return 4096u; }
        m->rb_first = m->row;
        m->rb_n = n;
        used = n * m->stride;
        if (m->f && m->row == m->rb_first) vm_rec(m, VM_REC_ROW, (uint16_t)m->stride, m->row, va, m->rowbuf, n * m->stride);
    }
    r = m->rowbuf + (m->row - m->rb_first) * m->stride;
    hash = vm_u32(r);
    vm_scan(m, r, m->stride, &zero, m->stride, va, m->row, hash, va, 1, 0, VM_TRIES);
    for (uint32_t c = 8u; c + 8u <= m->stride && nb < VM_PTRS; c += 8u) {
        uint64_t p = vm_u64(r + c), room;
        uint32_t n = c + 16u <= m->stride ? vm_u16(r + c + 8u) : 0u, len, dup = 0u, pos = 0u;
        if (!vm_ptr_ok(p) || (room = vm_room(m, p, NULL)) < 16u) continue;
        for (uint32_t i = 0u; i < nb; i++) dup |= bl[i].p == p;
        if (dup) continue;
        len = n && n <= 1500u ? n * 16u + 64u : 2048u;
        if (len > VM_BLOCK) len = VM_BLOCK;
        if (len < 1024u) len = 1024u;
        if (len > room) len = (uint32_t)room;
        used += len;
        if (vm_read(m, p, m->buf + nb * VM_BLOCK, len) != 0) {      /* the end of it may be missing: its beginning, then */
            m->holes++;
            if (len <= 256u) continue;
            len = 256u;
            if (vm_read(m, p, m->buf + nb * VM_BLOCK, len) != 0) continue;
        }
        bl[nb].at = nb * VM_BLOCK; bl[nb].len = len; bl[nb].p = p;
        vm_scan(m, m->buf + bl[nb].at, len, &pos, len, p, m->row, hash, p, 1, 1, VM_TRIES);
        if (m->f) {                             /* blocks lie one behind the other: each byte only once */
            uint32_t keep = m->f_bytes < VM_FILE_ROWS * 2u / 3u ? 1024u : 192u, skip = p >= m->f_va && p < m->f_to ? (uint32_t)(m->f_to - p) : 0u;
            if (n && n <= 1500u && keep < n * 16u && n * 16u <= 2048u) keep = n * 16u;
            if (keep > len) keep = len;
            if (skip < keep) {
                vm_rec(m, VM_REC_BLOCK, (uint16_t)c, m->row, p + skip, m->buf + bl[nb].at + skip, keep - skip);
                if (!skip) m->f_va = p;
                m->f_to = p + keep;
            } else {
                vm_rec(m, VM_REC_BLOCK, (uint16_t)c, m->row, p, m->buf, 0u);    /* the pointer alone: the bytes are in the record before */
            }
        }
        nb++;
    }
    /* the variables behind one pointer, the values behind another */
    for (uint32_t i = 0u; nb > 1u && i < nb; i++)
        for (uint32_t s = 2u; s <= 4u; s += 2u)
            for (uint32_t si = 0u; si < 2u; si++)
                for (uint32_t o = 0u, prev = 0u; o + s <= bl[i].len && o < 256u * s; o += s) {
                    static struct vm_hit h;
                    uint32_t v = s == 4u ? vm_u32(m->buf + bl[i].at + o) : vm_u16(m->buf + bl[i].at + o);
                    if (v >= VM_VARS || (o && v <= prev)) break;
                    prev = v;
                    if (v != VM_SIG[si].it[0].var) continue;
                    h.score = h.ncell = 0u;
                    for (uint32_t j = 0u; j < nb; j++) {
                        struct vm_place q = { m->buf + bl[i].at, m->buf + bl[j].at, bl[i].len, bl[j].len, bl[i].p, bl[j].p };
                        if (j != i) vm_match_apart(&q, o, s, si, 1, &h);
                    }
                    if (h.ncell) vm_note(m, &h, m->row, hash, bl[i].p, 1);
                    break;
                }
    m->row++;
    return used + 256u;
}

/* ---- the slow search ---- */

static void vm_zone(struct vm *m, uint64_t lo, uint64_t hi) {
    if (m->nz >= VM_ZONES || lo >= hi) return;
    m->zlo[m->nz] = lo;
    m->zhi[m->nz++] = hi;
    m->total += hi - lo;
}
/* Where: 64 MiB to each side of the weather table, then the program's own data; and when it was asked for, the rest of
 * the table's heap. */
static void vm_plan(struct vm *m) {
    uint64_t t = 0u, lo, hi, a, b, side = 64ull << 20;
    m->total = m->done = 0u;
    m->nz = 0u;
    if (vm_read(m, m->base + VM_RVA_TABLE, &t, 8u) == 0 && vm_ptr_ok(t) && vm_region(m, t, &lo, &hi) == 3) {
        a = t - lo > side ? t - side : lo;
        b = hi - t > side ? t + side : hi;
        vm_zone(m, a, b);
        vm_zone(m, m->base + VM_RVA_RODATA, m->base + VM_RVA_BSS_END);
        if (!m->quiet) { vm_zone(m, b, hi); vm_zone(m, lo, a); }
    } else {
        vm_zone(m, m->base + VM_RVA_RODATA, m->base + VM_RVA_BSS_END);
    }
    m->z = 0u;
    m->at = m->zlo[0];
    m->b_len = 0u;
}
/* The piece in the buffer is searched, for as long as it takes; then the next one is read, 32 KiB at a time. */
static uint32_t vm_step_sweep(struct vm *m) {
    uint64_t lo, hi, left;
    uint32_t got = 4096u;
    int prot;
    if (!m->nz) vm_plan(m);
    if (m->b_len && m->b_got < m->b_len) {
        uint32_t n = m->b_len - m->b_got < VM_CHUNK ? m->b_len - m->b_got : VM_CHUNK;
        if (vm_read(m, m->b_va + m->b_got, m->buf + m->b_got, n) == 0) { m->b_got += n; return n; }
        /* a hole: what came before it counts, and it goes on 16 KiB after it */
        uint32_t back = (uint32_t)(m->at - m->b_va);
        uint64_t stop = (m->b_va + m->b_got + 0x4000u) & ~0x3fffull;
        m->holes++;
        if (stop <= m->at) stop = (m->at & ~0x3fffull) + 0x4000u;
        if (stop - m->at < m->b_want) m->b_want = (uint32_t)(stop - m->at);
        m->b_len = m->b_got;
        m->b_end = m->b_got > back ? m->b_got : back;
        if (m->b_got <= back) m->b_pos = m->b_end;
        return n;
    }
    if (m->b_len || m->b_want) {
        if (!vm_scan(m, m->buf, m->b_len, &m->b_pos, m->b_end, m->b_va, 0u, 0u, 0u, 0, 0, 0u)) return 256u;
        m->at += m->b_want;
        m->done += m->b_want;
        m->b_len = m->b_want = 0u;
    }
    while (m->z < m->nz && m->at >= m->zhi[m->z])
        if (++m->z < m->nz) m->at = m->zlo[m->z];
    if (m->z >= m->nz) return 0u;
    left = m->zhi[m->z] - m->at;
    prot = vm_region(m, m->at, &lo, &hi);
    if (prot < 0 || (prot & 5) != 1) {              /* not mapped, not readable or code: skip it */
        uint64_t skip = prot >= 0 ? hi - m->at : 0x4000u;
        if (skip > left) skip = left;
        m->at += skip;
        m->done += skip;
        return 512u;
    }
    {
        uint64_t piece = hi - m->at < left ? hi - m->at : left;
        uint32_t back = m->at - lo >= VM_OVERLAP ? VM_OVERLAP : (uint32_t)(m->at - lo);     /* a list may begin before its first variable */
        m->b_want = VM_BUF - 2u * VM_OVERLAP;
        if (piece < m->b_want) m->b_want = (uint32_t)piece;
        m->b_va = m->at - back;
        m->b_len = back + (hi - m->at > m->b_want + VM_OVERLAP ? m->b_want + VM_OVERLAP : (uint32_t)(hi - m->at));
        m->b_got = 0u;
        m->b_pos = back;
        m->b_end = back + m->b_want;
    }
    return got;
}

/* ---- what came out ---- */

static void vm_hex(struct vm *m, const char *what, uint32_t row, uint64_t va, uint32_t n) {
    uint8_t raw[96];
    char hex[2 * 96 + 24 + 1] = "";
    uint32_t w = 0u;
    if (n > sizeof(raw)) n = sizeof(raw);
    if (!vm_room(m, va, NULL) || vm_read(m, va, raw, n) != 0) return;
    for (uint32_t j = 0u; j < n; j++) w += (uint32_t)snprintf(hex + w, sizeof(hex) - w, "%s%02x", j && !(j & 3u) ? " " : "", raw[j]);
    vm_say(m, "INFO", "  %s %u at 0x%llx: %s", what, row, (unsigned long long)va, hex);
}
/* A row and what it points to, for the log: with these a layout can be read even when nothing was recognised. */
static void vm_sample_row(struct vm *m, uint32_t row) {
    uint8_t r[0x800];
    uint64_t va = m->list + (uint64_t)row * m->stride;
    uint32_t n = 0u;
    if (row >= m->rows || m->stride > sizeof(r) || vm_room(m, va, NULL) < m->stride || vm_read(m, va, r, m->stride) != 0) return;
    vm_hex(m, "effect", row, va, 96u);
    for (uint32_t c = 8u; c + 8u <= m->stride && n < 3u; c += 8u) {
        char what[64];
        if (!vm_ptr_ok(vm_u64(r + c)) || !vm_room(m, vm_u64(r + c), NULL)) continue;
        snprintf(what, sizeof(what), "  its pointer at +0x%x (then %04x %04x)", c, c + 12u <= m->stride ? vm_u16(r + c + 8u) : 0u, c + 12u <= m->stride ? vm_u16(r + c + 10u) : 0u);
        vm_hex(m, what, row, vm_u64(r + c), 64u);
        n++;
    }
}
static void vm_found(struct vm *m, uint64_t now) {
    uint32_t lines = 0u;
    m->had |= (m->nkind[0] ? 1 : 0) | (m->nkind[1] ? 2 : 0);
    for (uint32_t i = 0u; i < m->nhit; i++) {
        const struct vm_hit *h = &m->hit[i];
        if (lines++ >= 12u) continue;
        if (h->listed)
            vm_say(m, "OK", "%s: effect %u of the list, name 0x%08x, %u of %u values equal, %s of %u bytes at 0x%llx", VM_SIG[h->sig].name, h->row, h->hash,
                   h->score, VM_SIG[h->sig].n, h->soa ? "variables" : "pairs", h->stride, (unsigned long long)h->va);
        else
            vm_say(m, "OK", "%s: %u of %u values equal, %s of %u bytes at 0x%llx, not through the list", VM_SIG[h->sig].name, h->score, VM_SIG[h->sig].n,
                   h->soa ? "variables" : "pairs", h->stride, (unsigned long long)h->va);
        vm_hex(m, "bytes of", h->row, h->va, 48u);
    }
    if (lines > 12u) vm_say(m, "INFO", "and %u more", lines - 12u);
    for (uint32_t s = 0u; s < 2u; s++) {
        for (uint32_t i = 0u; i < m->nnear[s] && i < VM_NEAR; i++)
            vm_say(m, "INFO", "%s: only %u of %u values equal, so it is left alone: effect %u, name 0x%08x, at 0x%llx", VM_SIG[s].name, m->near[s][i].score,
                   VM_SIG[s].n, m->near[s][i].row, m->near[s][i].hash, (unsigned long long)m->near[s][i].va);
        if (m->nnear[s] > VM_NEAR) vm_say(m, "INFO", "%s: %u more like that", VM_SIG[s].name, m->nnear[s] - VM_NEAR);
        if (m->drop[s]) vm_say(m, "WARN", "%s: %u more certain ones were not kept (%u fit)", VM_SIG[s].name, m->drop[s], VM_QUOTA[s]);
        else if (!m->nkind[s]) vm_say(m, "INFO", "%s: not recognised in %s; that does not prove that it is not there", VM_SIG[s].name, m->rows && !m->sweeps ? "the list" : "the memory that was read");
    }
    if (m->cutoff) vm_say(m, "INFO", "%u blocks had too many places that begin like one of them; only the first %u of each were tried", m->cutoff, VM_TRIES);
    if (m->rows) {
        uint32_t rain = m->rows;
        for (uint32_t r = 0u; r < m->rows && rain == m->rows; r++) {     /* 4 bytes per row would be 900 reads: 32 KiB pieces */
            uint32_t n = VM_CHUNK / m->stride;
            if (n > m->rows - r) n = m->rows - r;
            if (vm_read(m, m->list + (uint64_t)r * m->stride, m->rowbuf, n * m->stride) != 0) break;
            for (uint32_t i = 0u; i < n; i++) if (vm_u32(m->rowbuf + i * m->stride) == VM_RAIN) { rain = r + i; break; }
            r += n - 1u;
        }
        m->rb_n = 0u;
        vm_sample_row(m, rain);
        vm_sample_row(m, m->rows / 3u);
        vm_sample_row(m, m->rows - 1u);
    }
    if (m->drop[0] + m->drop[1] && m->want == VM_WANT_OFF) {
        m->why = VM_WHY_MANY;
        vm_say(m, "WARN", "more effects than there is room for: nothing changed");
        vm_done_search(m, now, VM_STOP);
        return;
    }
    if (!vm_have(m)) {
        vm_say(m, "WARN", "nothing certain, so nothing changed");
        vm_done_search(m, now, VM_NONE);
        return;
    }
    vm_done_search(m, now, m->want == VM_WANT_OFF ? VM_APPLY : VM_LOOKED);
}

/* The game loaded its effects again. What still holds our zeros gets its values back first: a zeroed effect cannot be
 * recognised, and when the game only made the list longer it goes on using those same bytes. */
static void vm_again(struct vm *m, uint64_t now) {
    uint32_t w, keep = 0u;
    vm_all(m, 0, &w);
    m->again++;
    for (uint32_t i = 0u; i < m->nhit; i++) {   /* and what would not take them stays known, and in the file */
        int s = m->hit[i].ours ? vm_look_hit(m, &m->hit[i]) : VM_GONE;
        if (s == VM_UNREAD) vm_lose(m, &m->hit[i]);
        if (s == VM_ZERO || s == VM_MIXED) m->hit[keep++] = m->hit[i];
    }
    vm_drop_hits(m);
    for (uint32_t i = 0u; i < keep; i++) m->nkind[m->hit[i].sig]++;
    m->nhit = keep;
    m->dirty = keep != 0u;
    m->p_p = 0u;
    m->state = VM_WAIT;
    m->next_ms = now;
    m->slow_ms = now;
    m->slow_wait = 30000u;
}
/* The known place of the list: 1 it is there (m->p_* say what), 0 not now (loading). */
static int vm_known_list(struct vm *m) {
    uint8_t g[12];
    uint64_t room;
    int w;
    if (vm_read(m, m->base + m->list_rva, g, 12u) != 0) return 0;
    m->p_n = vm_u32(g);
    m->p_p = vm_u64(g + 4);
    m->p_s = m->stride;
    if (m->p_n < 8u || m->p_n > VM_ROWS_MAX || !vm_ptr_ok(m->p_p) || (m->p_p & 7u)) return 0;
    room = vm_room(m, m->p_p, &w);
    if (!room && m->io.fresh) { m->io.fresh(m->io.ctx); room = vm_room(m, m->p_p, &w); }
    return room >= (uint64_t)m->p_n * m->stride && w;
}

static void vm_step_watch(struct vm *m, uint64_t now) {
    uint8_t g[12];
    uint32_t wrote = 0u, back = 0u;
    int moved = 0;
    m->next_ms = now + VM_WATCH_MS;
    if (m->list_rva) {
        if (vm_read(m, m->base + m->list_rva, g, 12u) != 0) return;     /* closing, perhaps: nothing is written then */
        if (vm_u64(g + 4) != m->list || vm_u32(g) < m->rows) moved = 1;
        else if (vm_u32(g) > m->rows && vm_u32(g) <= VM_ROWS_MAX) {     /* longer, in the same place: only the new ones are read */
            uint32_t from = m->rows;
            m->rows = vm_u32(g);
            vm_say(m, "INFO", "the list has %u effects more", m->rows - from);
            vm_read_list(m, from, now);
            return;
        }
    }
    for (uint32_t i = 0u; i < m->nhit && i < 8u; i++) {                 /* all of them in turn, 8 at a time */
        uint32_t j = (m->looks * 8u + i) % m->nhit;
        int s = m->hit[j].ours ? vm_look_hit(m, &m->hit[j]) : VM_ZERO;
        moved |= s == VM_GONE || s == VM_UNREAD;
        back |= s == VM_GAME || s == VM_MIXED;
    }
    vm_look_now(m);
    if (moved) {
        vm_say(m, "INFO", "the game loaded its effects again; looking for them");
        vm_again(m, now);
    } else if (back) {
        if (vm_all(m, 1, &wrote) == 0u && wrote) {
            m->again++;
            vm_say(m, "INFO", "the game had put %u effects back; changed again (time %u)", wrote, m->again);
        }
    } else if (m->looks == 0u && m->now_ok) {
        vm_say(m, "INFO", "on screen now: vignette %.3f (was %.3f), edges top %.1f bottom %.1f left %.1f right %.1f (were %.1f %.1f %.1f %.1f)",
               (double)m->now[0], (double)m->before[0], (double)m->now[3], (double)m->now[5], (double)m->now[6], (double)m->now[8],
               (double)m->before[3], (double)m->before[5], (double)m->before[6], (double)m->before[8]);
    }
    m->looks++;
    if (m->state == VM_WATCH && m->list_rva && ((m->nkind[0] ? 1 : 0) | (m->nkind[1] ? 2 : 0)) != m->had && now - m->slow_ms > m->slow_wait) {
        m->slow_ms = now;                           /* the list was read while the game was still filling it? once more, ever more seldom */
        if (m->slow_wait < 480000u) m->slow_wait *= 2u;
        vm_read_list(m, 0u, now);
    }
    if (!m->settled && now - m->apply_ms > VM_SETTLE_MS) { m->settled = 1; vm_store(m); }
}

static void vm_work(struct vm *m, uint64_t now) {
    uint32_t wrote = 0u, bad, u;
    switch (m->state) {
    case VM_GLOBALS:
        while (m->credit > 0u && m->state == VM_GLOBALS && now >= m->next_ms && !vm_late(m)) {
            u = m->win_n && m->gpos + 12u <= m->win_n ? vm_step_window(m, now) : 0xffffffffu;
            if (u == 0xffffffffu) { m->win_n = 0u; u = m->nosweep ? u : vm_step_wide(m); }
            if (u == 0xffffffffu && m->nosweep) { vm_found(m, now); break; }
            if (u == 0xffffffffu) {
                vm_say(m, "INFO", "the list of picture effects was not found (%u things looked like one); looking for the effects themselves in the memory", m->odd);
                m->state = VM_SWEEP;
                m->sweeps++;
                break;
            }
            m->credit = u < m->credit ? m->credit - u : 0u;
        }
        return;
    case VM_LIST:
        while (m->credit > 0u && m->row < m->rows && !vm_late(m)) {
            u = vm_step_row(m);
            m->credit = u < m->credit ? m->credit - u : 0u;
        }
        m->done = m->row;
        if (m->row < m->rows) return;
        if (m->nkind[0] + m->nkind[1] || m->again || m->dirty || m->quiet) { vm_found(m, now); return; }
        /* in no form we know: the numbers may still lie together somewhere else */
        vm_say(m, "INFO", "none of the %u effects is recognised (%u places could not be read); looking in the memory", m->rows, m->holes);
        m->state = VM_SWEEP;
        m->nz = 0u;
        m->sweeps++;
        return;
    case VM_SWEEP:
        while (m->credit > 0u && !vm_late(m)) {
            u = vm_step_sweep(m);
            if (!u || (m->z > 0u && m->nkind[m->kinds & 1 ? 0 : 1])) { vm_found(m, now); return; }     /* the vignette: no need to look at everything */
            m->credit = u < m->credit ? m->credit - u : 0u;
        }
        return;
    case VM_APPLY:
        if (!m->dirty) vm_look_frame(m, m->before);
        for (uint32_t i = 0u; i < m->nhit; i++) {
            int s = vm_look_hit(m, &m->hit[i]);
            if (s == VM_GONE || s == VM_UNREAD) { vm_again(m, now); return; }       /* found a while ago, and loaded again since */
        }
        if (!vm_store(m)) {
            m->why = VM_WHY_DISK;
            m->state = VM_STOP;
            vm_say(m, "WARN", "the original values could not be saved; nothing changed");
            return;
        }
        m->dirty = 1;
        bad = vm_all(m, 1, &wrote);
        if (bad) {                                  /* all or nothing */
            uint32_t w2;
            if (vm_all(m, 0, &w2) == 0u) { m->dirty = 0; vm_forget(m); }
            if (++m->wfails >= 3u) {
                m->why = VM_WHY_WRITE;
                m->state = VM_STOP;
                if (m->dirty) {                     /* some did not take their own values back either: they are tried until they do */
                    for (uint32_t i = 0u; i < m->nhit; i++) if (m->hit[i].ours && vm_look_hit(m, &m->hit[i]) != VM_GONE) vm_lose(m, &m->hit[i]);
                    m->dirty = 0;
                    vm_drop_hits(m);
                    vm_forget(m);
                }
                vm_say(m, "WARN", "%u effects could not be changed; %s", bad, m->nlost ? "putting back what was" : "everything is as it was");
            } else m->next_ms = now + 5000u;
            return;
        }
        vm_store(m);                                /* now with what was really changed */
        if (wrote) vm_say(m, "OK", "switched off at the source, once: %u effects", wrote);
        m->state = VM_WATCH;
        m->next_ms = now + 1000u;
        m->apply_ms = now;
        m->looks = 0u;
        return;
    case VM_WATCH:
        vm_step_watch(m, now);
        return;
    case VM_WAIT:                                   /* loading: its 12 bytes every 3 s, for as long as it takes, and no search */
        m->next_ms = now + VM_WATCH_MS;
        if (!m->list_rva) {                         /* they were found without the list: search again, but not more than 3 times */
            if (now - m->slow_ms < 60000u) return;
            if (m->sweeps >= 3u) { m->state = VM_NONE; return; }
            m->nosweep = 0;
            vm_restart(m, now);
            return;
        }
        if (!vm_known_list(m)) return;
        m->list = m->p_p; m->rows = m->p_n; m->p_p = 0u;
        vm_read_list(m, 0u, now);
        return;
    case VM_NONE:                                   /* "Quitar" is on and there was nothing: the game may load it later */
        m->next_ms = now + (m->list_rva ? VM_WATCH_MS : 60000u);
        if (m->want != VM_WANT_OFF) return;
        if (!m->list_rva) {                         /* its place, that is a second or less; not the whole memory again */
            if (now - m->slow_ms < 300000u) return;
            m->slow_ms = now;
            m->nosweep = 1;
            vm_restart(m, now);
            return;
        }
        if (!vm_known_list(m)) return;
        if (m->list == m->p_p && m->rows == m->p_n && now - m->slow_ms < m->slow_wait) return;
        m->slow_wait = m->list == m->p_p && m->rows == m->p_n && m->slow_wait < 480000u ? m->slow_wait * 2u : 30000u;
        m->slow_ms = now;
        m->list = m->p_p; m->rows = m->p_n; m->p_p = 0u;
        m->again++;
        vm_drop_hits(m);
        vm_read_list(m, 0u, now);
        return;
    case VM_BACK:
        bad = vm_all(m, 0, &wrote);
        if (bad && ++m->wfails < 5u) { m->next_ms = now + 1000u; return; }
        if (bad) vm_say(m, "WARN", "%u effects are no longer where they were (the game loaded them again); the others were put back", bad);
        else vm_say(m, "OK", "the game's own values are back (%u effects)", wrote);
        for (uint32_t i = 0u; bad && i < m->nhit; i++) if (m->hit[i].ours && vm_look_hit(m, &m->hit[i]) != VM_GONE) vm_lose(m, &m->hit[i]);
        m->dirty = 0;
        m->wfails = 0u;
        vm_drop_hits(m);
        vm_forget(m);
        m->state = VM_IDLE;
        if (m->want == VM_WANT_OFF || (m->want == VM_WANT_LOOK && !m->looked)) vm_restart(m, now);     /* the other kind, which is not known yet */
        return;
    default:
        m->next_ms = now + 1000u;
        return;
    }
}

static void vm_sample(struct vm *m, uint64_t now, uint32_t at_s) {
    if (!m->pid || !at_s || now - m->sample_ms < VM_SAMPLE_MS) return;
    m->sample_ms = now;
    vm_look_now(m);
    if (m->now_ok) {
        struct vm_sample *s = &m->smp[m->nsmp++];
        s->at_s = at_s;
        s->ms = (uint32_t)(now - m->attach_ms);
        memcpy(s->v, m->now, sizeof(s->v));
        if (m->nsmp == sizeof(m->smp) / sizeof(m->smp[0])) vm_samples_out(m);
    }
}

/* Call it from the daemon's loop, any time; it does a bounded piece of work. samples: note the values on screen now and
 * then. Returns 1 while a search is going on. */
static int vm_tick(struct vm *m, uint64_t now, uint32_t at_s) {
    uint64_t dt = now - m->last_ms;
    uint32_t rate = (m->quiet ? VM_RATE_QUIET : VM_RATE) / 1000u;
    m->last_ms = now;
    if (!m->pid) return 0;
    m->call_t0 = m->io.us ? m->io.us(m->io.ctx) : 0u;
    vm_sample(m, now, at_s);
    m->credit += (uint32_t)(dt > 100u ? 100u : dt) * rate;      /* a late call does not read more at once */
    if (m->credit > rate * 100u) m->credit = rate * 100u;
    if (m->nlost && now >= m->lost_ms) {
        m->lost_ms = now + VM_WATCH_MS;
        if (vm_try_lost(m) && m->want == VM_WANT_OFF && m->list_rva && (m->state == VM_WATCH || m->state == VM_NONE)) vm_read_list(m, 0u, now);
    }
    if (now >= m->next_ms) vm_work(m, now);
    if (m->nomap && (m->state == VM_GLOBALS || m->state == VM_LIST || m->state == VM_SWEEP)) {     /* what was read without it says nothing */
        if (++m->tries >= 6u) {
            m->why = VM_WHY_READ;
            vm_say(m, "WARN", "the game's memory map cannot be read; nothing changed");
            vm_done_search(m, now, VM_STOP);
        } else {
            uint32_t t = m->tries;
            if (m->dirty || m->again) vm_read_list(m, 0u, now);
            else vm_restart(m, now);
            m->tries = t;
            m->next_ms = now + 5000u;
        }
    }
    m->nomap = 0;
    if (m->io.us) {
        uint64_t us = m->io.us(m->io.ctx) - m->call_t0;
        m->us_sum += us;
        if (us > m->us_max) m->us_max = us;
    }
    return m->state == VM_GLOBALS || m->state == VM_LIST || m->state == VM_SWEEP;
}

#endif /* VT_VIGMOD_H */
