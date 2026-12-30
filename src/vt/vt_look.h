/* vt_look.h -- colour, exposure and glow in a protected copy of 01.003.001, without touching the game's code. GPL-3.0.
 *
 * ViceTuner has always changed these numbers in the array the picture is drawn with, just before the game reads them, from a
 * jump inside the game's code. A protected copy does not allow that jump. The array itself is ordinary data, and the game writes it
 * anew for every frame. So the same numbers are changed at another moment: our runtime already stands in front of the game's
 * upscaler and calls it through a pointer in our own data page (fg_rt_syms.fn_taa2u_exec). While something is asked for, that
 * pointer names a piece of 143 bytes of ours, which changes at most 16 floats and goes on to the upscaler.
 *
 * Known (bytes of the game that the open projects publish, 01.003.001): every load of the drawing side that is known, 21 of 21
 * in the function of the post effects and in the one of the distances, reads the FIRST array (0x0d6b4fe0). The other one, 0x1700
 * behind, is never written by us.
 * SWITCHED OFF (LOOK_RELEASED in vt_bridge.c): on the user's copy this does not change the picture, 28-12-2026. The colour profiles were in, 11 numbers
 * in every one of 252 calls, and he saw nothing of them. The game writes the array anew before 99.6 % of our calls (29519 hits of 2 x 14825): that says
 * that we write in every frame, and nothing about anybody reading it. So the upscaler is most likely too late: the effects have taken their numbers by then.
 * The published hook of ViceTuner stands at the entry of what fills the effects' constants (0x063ca188), and that is code of the game, which a protected
 * copy does not let us change. No pointer of ours is called at a moment that is known to lie between the game's write and that place.
 * What is left here takes the piece out of a game in which an older daemon put it.
 * NOT THE SAME IN EVERY FRAME EITHER (28-12-2026, dark_edges=1 on the console): in 100 of 478 looks at the second array 704 was our 1.0, not the
 * game's 0.23, in 12:42 in 31 of 60. So the game copies the first into the second, sometimes after our piece and sometimes before it, and
 * there is no fixed order between our moment and the game's. A frame whose effects are recorded on the wrong side of it is drawn with the
 * game's own number: with 704 that is a sky four times as dark, or as bright, as in the frame next to it. The user saw it flicker white at
 * the top. That is why the bands are the game's own unless he asks for them.
 * Whether the picture takes a number is not measured. Up to delivery 5 the exposure of the whole picture was moved up and down for that, for up
 * to a minute: it could be seen, and it gave no answer. Nothing is moved to measure any more: the eye has the last word.
 *
 * The way back is the pointer: the game's numbers are there again with the next frame.
 *
 * The dark bands at the top and at the bottom go the same way (dark_edges=1). While the world is drawn, a layer that goes by the hour sets
 * 704, 705 and 706 (the light at the top, in the middle, at the bottom; 1 = no change, and what the game itself has indoors): 0.3/0.8/1.5 by day,
 * 1.5/0.9/0.2 at dusk, 0.1/1.1/0.3 at night. Here 704 and 706 are at least 1: what is brighter stays, and what is 1 already stays too.
 * Not the middle: it is not at an edge, and the brightness of the whole picture would change with it. In 11039 looks at three evenings of play
 * it was never under 0.7, and never were all three low together: so the game does not use them to fade to black. */
#ifndef VT_LOOK_H
#define VT_LOOK_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "build_profile.h"
#include "vt_timecycle.h"

#define LK_RVA_ARR   0x0d6b4fe0u
#define LK_VARS      1411u
#define LK_PAGE_OFF  0x2400u            /* struct lk_page in the runtime's data page: free between the backup of the hooks and fg_sh_kit */
#define LK_PTR_OFF   0x0060u            /* fg_rt_syms.fn_taa2u_exec in it */
#define LK_BELOW     0x0100u            /* our place in the runtime's code page: this much below the runtime (0x900), */
#define LK_ROOM      0x00c0u            /* and so many bytes: from 0x9c0 on it belongs to the drawing size (vt_render.h, VR_HOLE_AT) */
#define LK_N         16u
#define LK_SETTLE_MS 60000u
#define LK_BIG       1e30f

struct lk_ent { uint32_t off; float mul, add, lo, hi; };        /* off: bytes into the array, 0 = not used */
struct lk_page {
    uint32_t magic, pub;                /* pub: the table in force, 0 or 1; anything else = none */
    uint64_t fn, arr, obj;              /* the game's upscaler; the array; what the upscaler is given as its exposure */
    uint32_t calls, hits, pad[2];
    uint32_t last[LK_N];                /* what we wrote: a number that is still that one was not written anew by the game */
    struct lk_ent tab[2][LK_N];
};
_Static_assert(offsetof(struct lk_page, fn) == 8 && offsetof(struct lk_page, arr) == 16 && offsetof(struct lk_page, obj) == 24 &&
               offsetof(struct lk_page, calls) == 32 && offsetof(struct lk_page, hits) == 36 && offsetof(struct lk_page, last) == 48 &&
               offsetof(struct lk_page, tab) == 112 && sizeof(struct lk_ent) == 20 && sizeof(struct lk_page) <= 0x400u, "the code below knows these places");
#define LK_MAGIC 0x314b4f4cu            /* "LOK1" */

/* Called in the place of the upscaler (out, ctx, params), with the runtime's own stack. Uses only registers that a call may lose.
 *   r11 = page; if (params) page->obj = params[6]; page->calls++;
 *   if (page->pub <= 1) for 16 entries: x = arr[off]; if (x is not what we wrote) x = min(max(x * mul + add, lo), hi), with 0x5a as its last
 *   byte (1 part in 65000, so that it cannot be a number of the game's); arr[off] = last = x; page->hits++
 *   goto page->fn */
static const uint8_t LK_CODE[] = {
    0x49,0xbb,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x48,0x85,0xd2,0x74,0x08,0x48,0x8b,0x42,0x30,0x49,
    0x89,0x43,0x18,0x41,0xff,0x43,0x20,0x41,0x8b,0x43,0x04,0x83,0xf8,0x01,0x77,0x67,0x69,0xc0,0x40,0x01,
    0x00,0x00,0x4d,0x8d,0x54,0x03,0x70,0x4d,0x8b,0x4b,0x10,0xb9,0x10,0x00,0x00,0x00,0x41,0x8b,0x02,0xff,
    0xc8,0x3d,0x0b,0x16,0x00,0x00,0x73,0x3f,0xff,0xc0,0x45,0x8b,0x04,0x01,0x45,0x3b,0x44,0x8b,0x2c,0x74,
    0x32,0xc4,0xc1,0x79,0x6e,0xc0,0xc4,0xc1,0x7a,0x59,0x42,0x04,0xc4,0xc1,0x7a,0x58,0x42,0x08,0xc4,0xc1,
    0x7a,0x5f,0x42,0x0c,0xc4,0xc1,0x7a,0x5d,0x42,0x10,0xc4,0xc1,0x79,0x7e,0xc0,0x41,0xb0,0x5a,0x45,0x89,
    0x04,0x01,0x45,0x89,0x44,0x8b,0x2c,0x41,0xff,0x43,0x24,0x49,0x83,0xc2,0x14,0xff,0xc9,0x75,0xad,0x41,
    0xff,0x63,0x08
};
#define LK_CODE_PAGE 2u                 /* where the address of the page goes */
_Static_assert(sizeof(LK_CODE) <= LK_ROOM - 16u && LK_ROOM <= LK_BELOW - 0x40u, "no room below the runtime");

/* Which numbers. Only those that the post effects read; lights, stars, distances and reflections are read before the upscaler. Contrast and
 * the white of HDR (the "filmic" numbers) are left out: the game has them switched off (841 and 850 are 0 on the screen and in every weather). */
static const uint16_t LK_VAR[] = { 653, 659, 684, 685, 686, 688, 689, 690, 746, 799, 801, 802, /* the bands: */ 704, 706 };
#define LK_BANDS 12u                    /* from here on: not colours, and asked for by themselves */
#define LK_NVAR (sizeof(LK_VAR) / sizeof(LK_VAR[0]))
_Static_assert(LK_NVAR <= LK_N, "LK_N");

struct lk_io {
    int  (*read)(void *ctx, uint64_t va, void *out, uint32_t len);
    int  (*write)(void *ctx, uint64_t va, const void *in, uint32_t len);        /* only pages the game itself may write */
    int  (*write_code)(void *ctx, uint64_t va, const void *in, uint32_t len);   /* the way the runtime was written */
    void (*log)(void *ctx, const char *lvl, const char *text);
    void *ctx;
};
enum lk_state { LK_OFF, LK_ON, LK_LEAVE, LK_HELD, LK_FAIL };
enum { LK_W_NONE, LK_W_ARRAY, LK_W_ROOM, LK_W_WRITE, LK_W_PTR, LK_W_CALLS };
struct lk_save { char magic[8]; uint32_t pid, settled, sig, unused, place, sum; };      /* pid and place: a console that starts again gives the same numbers to its programs */
struct lk {
    struct lk_io io;
    uint32_t pid;
    uint64_t base, data, code;
    int      state, why, settled, asked;
    uint32_t known;                                                 /* the sig that lasted its minute, in this game or an earlier one: not on trial again */
    uint64_t sig_ms;                                                /* settled: 1 = so it is, 2 = he closed the game before that, 3 = with other numbers in this game; these are in since then */
    struct lk_ent want[LK_N], have[LK_N];
    uint32_t nwant, pub, calls, sig, filed, tries, fails, lost;     /* filed: the sig that the mark on the disk has */
    uint64_t next_ms, on_ms, seen_ms, pub_ms;
    const char *file;
};

static void lk_say(struct lk *l, const char *lvl, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void lk_say(struct lk *l, const char *lvl, const char *fmt, ...) {
    char t[400];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vsnprintf(t, sizeof(t), fmt, ap);
    __builtin_va_end(ap);
    if (l->io.log) l->io.log(l->io.ctx, lvl, t);
}
/* A read on this console may say "fine" and copy nothing. */
static int lk_rd(struct lk *l, uint64_t va, void *out, uint32_t len) {
    uint8_t *o = (uint8_t *)out, m = 0xa5u;
    for (uint32_t k = 0u; k < 2u; k++, m = 0x3cu) {
        uint32_t same = 0u;
        memset(o, m, len);
        if (l->io.read(l->io.ctx, va, o, len) != 0) return -1;
        while (same < len && o[same] == m) same++;
        if (same < len) return 0;
    }
    return -1;
}
/* ---- the file: what is new to the console has its mark on the disk while it may be what ends the game ---- */
static uint32_t lk_sum(const void *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    return h;
}
static int lk_store(struct lk *l) {
    struct lk_save s, r;
    FILE *f;
    int ok;
    if (!l->file) { l->filed = l->sig; return 1; }
    memset(&s, 0, sizeof(s));
    memcpy(s.magic, "VTLOOK2", 8u);
    s.pid = l->pid; s.settled = (uint32_t)l->settled; s.sig = l->sig; s.place = (uint32_t)(l->base >> 14);
    s.sum = lk_sum(&s, offsetof(struct lk_save, sum));
    if (!(f = fopen(l->file, "wb"))) return 0;
    ok = fwrite(&s, 1, sizeof(s), f) == sizeof(s) && fflush(f) == 0;
    if (ok) (void)fsync(fileno(f));
    ok = fclose(f) == 0 && ok;
    if (!(f = fopen(l->file, "rb"))) return 0;
    ok = fread(&r, 1, sizeof(r), f) == sizeof(r) && memcmp(&s, &r, sizeof(s)) == 0 && ok;
    fclose(f);
    if (ok) l->filed = l->sig;
    else remove(l->file);
    return ok;
}
static int lk_load(const char *file, struct lk_save *s) {
    FILE *f = file ? fopen(file, "rb") : NULL;
    int ok = f && fread(s, 1, sizeof(*s), f) == sizeof(*s) && memcmp(s->magic, "VTLOOK2", 8u) == 0 && s->sum == lk_sum(s, offsetof(struct lk_save, sum));
    if (f) fclose(f);
    return ok;
}

/* ---- what is asked for ---- */
/* bands: nothing darkens the top and the bottom. Without them their places are all zero, as they always were: the mark on the disk knows a table by its sum. */
static uint32_t lk_table(const struct vt_shm *shm, int bands, struct lk_ent t[LK_N]) {
    uint32_t n = 0u;
    memset(t, 0, sizeof(struct lk_ent) * LK_N);
    for (uint32_t i = 0u; i < LK_BANDS; i++) t[i] = (struct lk_ent){ 0u, 1.0f, 0.0f, -LK_BIG, LK_BIG };
    for (uint32_t i = LK_BANDS; bands && i < LK_NVAR; i++, n++) t[i] = (struct lk_ent){ LK_VAR[i] * 4u, 1.0f, 0.0f, 1.0f, LK_BIG };
    for (uint32_t e = 0u; e < shm->count && e < VT_TC_MAX_ENTRIES; e++)
        for (uint32_t i = 0u; i < LK_BANDS; i++) {
            const float v = shm->entries[e].val;
            if (LK_VAR[i] != shm->entries[e].idx || !(fabsf(v) < 100.0f)) continue;
            n += t[i].off == 0u;
            t[i].off = LK_VAR[i] * 4u;
            if (shm->entries[e].mode == VT_MODE_SET) { t[i].mul = 0.0f; t[i].add = v; }
            else if (shm->entries[e].mode == VT_MODE_MUL) { t[i].mul *= v; t[i].add *= v; }
            else if (shm->entries[e].mode == VT_MODE_ADD) t[i].add += v;
        }
    return n;
}

static void lk_attach(struct lk *l, const struct lk_io *io, uint32_t pid, uint64_t base, uint64_t data, const char *file) {
    struct lk_save s;
    int same;
    memset(l, 0, sizeof(*l));
    l->io = *io; l->pid = pid; l->base = base; l->data = data; l->file = file;
    if (!lk_load(file, &s)) return;
    l->sig = s.sig;
    same = s.pid == pid && s.place == (uint32_t)(base >> 14);
    l->settled = same && s.settled;
    if (same) l->filed = s.sig;
    if (s.settled == 1u) l->known = s.sig;
    if (!same && !s.settled) l->state = LK_HELD;         /* the last game ended within a minute of it */
}
/* The user closed it himself: this is not what ended it. */
static void lk_closed(struct lk *l) { if (l->pid && l->on_ms && !l->settled) { l->settled = 2; lk_store(l); } }
/* On trial: it is in the game and has not been there for a minute. Everything else that is new waits. */
static int lk_trial(const struct lk *l, uint64_t now) { return (l->state == LK_ON || l->state == LK_LEAVE) && !l->settled && now - l->on_ms <= LK_SETTLE_MS + 5000u; }

static void lk_want(struct lk *l, const struct vt_shm *shm, int bands) {
    struct lk_ent t[LK_N];
    uint32_t n = lk_table(shm, bands, t), sig = lk_sum(t, sizeof(t));
    if (l->asked && memcmp(t, l->want, sizeof(t)) == 0) return;
    memcpy(l->want, t, sizeof(t));
    l->nwant = n;
    if (l->state == LK_HELD || l->state == LK_FAIL) {
        if (n && sig == l->sig) { l->asked = 1; return; }       /* the same as when it went wrong: not by itself */
        if (l->state == LK_HELD && l->file) remove(l->file);
        l->state = LK_OFF;                                      /* he chose something else, or Original: a new attempt */
        l->why = LK_W_NONE;
        l->fails = 0u;
    }
    l->sig = sig;
    if (n && l->known && sig == l->known) l->settled = 1;       /* the same numbers by the same way: this console has had them for a minute */
    else if (n && l->settled == 1) { l->settled = 3; l->sig_ms = 0u; }
    l->asked = 1;
}

/* ---- in and out ---- */
/* Is this the array? These numbers are the same in every weather and in the three whole readings of two evenings. */
static int lk_array(struct lk *l) {
    static const uint16_t ONE[] = { 692, 698, 707, 709, 714, 715, 716, 717, 718, 719, 720, 721, 722, 726, 727, 728, 729, 730, 731, 747, 748 };
    static const uint16_t HALF[] = { 702, 723, 724, 725 };
    float a[LK_VARS];
    uint32_t n = 0u;
    for (uint32_t at = 0u; at < sizeof(a); at += 512u) {
        uint32_t len = sizeof(a) - at < 512u ? (uint32_t)sizeof(a) - at : 512u;
        if (lk_rd(l, l->base + LK_RVA_ARR + at, (uint8_t *)a + at, len) != 0) return 0;
    }
    for (uint32_t i = 0u; i < sizeof(ONE) / 2u; i++) n += a[ONE[i]] == 1.0f;
    for (uint32_t i = 0u; i < sizeof(HALF) / 2u; i++) n += a[HALF[i]] == 0.5f;
    for (uint32_t i = 0u; i < LK_NVAR; i++) if (!(fabsf(a[LK_VAR[i]]) <= 64.0f)) return 0;
    return n >= 22u;                    /* of 25 */
}
static int lk_put(struct lk *l, uint64_t va, const void *p, uint32_t len, int code) {
    uint8_t b[sizeof(struct lk_page) > LK_BELOW ? sizeof(struct lk_page) : LK_BELOW];
    return (code ? l->io.write_code : l->io.write)(l->io.ctx, va, p, len) == 0 && lk_rd(l, va, b, len) == 0 && memcmp(b, p, len) == 0;
}
static int lk_fail(struct lk *l, int why, const char *text) {
    static const uint32_t none = 9u;
    uint64_t fn = l->base + vt_profile_get()->taa2u_exec_rva, cur = 0u;
    l->why = why;
    if (l->state == LK_ON) {            /* first nothing more is changed, then the way goes past us again */
        (void)l->io.write(l->io.ctx, l->data + LK_PAGE_OFF + 4u, &none, 4u);
        if (lk_rd(l, l->data + LK_PTR_OFF, &cur, 8u) == 0 && cur == l->code) (void)l->io.write(l->io.ctx, l->data + LK_PTR_OFF, &fn, 8u);
    }
    lk_say(l, "WARN", "colours: %s; the game keeps its own", text);
    l->state = LK_FAIL;
    if (l->file && !l->settled) remove(l->file);
    return 0;
}
static int lk_same(const uint8_t *a, uint64_t page) {
    uint8_t c[sizeof(LK_CODE)];
    memcpy(c, LK_CODE, sizeof(c));
    memcpy(c + LK_CODE_PAGE, &page, 8u);
    return memcmp(a, c, sizeof(c)) == 0;
}
static int lk_in(struct lk *l, uint64_t now) {
    struct { uint64_t magic, code, data; } meta;
    struct lk_page pg;
    uint8_t c[LK_ROOM];
    const uint64_t page = l->data + LK_PAGE_OFF, fn = l->base + vt_profile_get()->taa2u_exec_rva;
    uint64_t cur = 0u, q;
    uint32_t zero = 0u;
    if (lk_rd(l, l->data + 0x18u, &meta, sizeof(meta)) != 0 || meta.magic != 0x3147464d4f585456ull || meta.data != l->data ||
        (meta.code & 0x3fffu) < LK_BELOW + 0x400u) return lk_fail(l, LK_W_ROOM, "the runtime is not where it says");
    l->code = meta.code - LK_BELOW;
    if (lk_rd(l, l->data + LK_PTR_OFF, &cur, 8u) != 0 || (cur != fn && cur != l->code)) return lk_fail(l, LK_W_PTR, "the way to the upscaler is not the known one");
    if (!lk_array(l)) return lk_fail(l, LK_W_ARRAY, "the numbers of the picture are not where they should be");
    if (lk_rd(l, l->code, c, sizeof(c)) != 0) return lk_fail(l, LK_W_ROOM, "the place for our code cannot be read");
    for (uint32_t i = 0u; i < sizeof(c); i++) zero += c[i] == 0u;
    if (zero != sizeof(c) && !lk_same(c, page)) return lk_fail(l, LK_W_ROOM, "the place for our code is not free");
    if (cur == l->code && zero == sizeof(c)) return lk_fail(l, LK_W_ROOM, "our code is gone");
    if (cur == fn) {                    /* nobody reads the page yet */
        memset(&pg, 0, sizeof(pg));
        pg.magic = LK_MAGIC; pg.pub = 9u; pg.fn = fn; pg.arr = l->base + LK_RVA_ARR;
        memset(pg.last, 0xff, sizeof(pg.last));
        if (!lk_put(l, page, &pg, sizeof(pg), 0)) return lk_fail(l, LK_W_WRITE, "our page could not be written");
        if (zero == sizeof(c)) {
            memcpy(c, LK_CODE, sizeof(LK_CODE));
            memcpy(c + LK_CODE_PAGE, &page, 8u);
            if (!lk_put(l, l->code, c, sizeof(LK_CODE), 1)) return lk_fail(l, LK_W_WRITE, "our code could not be written");
        }
        if (!lk_store(l)) return lk_fail(l, LK_W_WRITE, "the mark could not be saved");
        q = l->code;
        if (l->io.write(l->io.ctx, l->data + LK_PTR_OFF, &q, 8u) != 0 || lk_rd(l, l->data + LK_PTR_OFF, &cur, 8u) != 0 || cur != q) {
            (void)l->io.write(l->io.ctx, l->data + LK_PTR_OFF, &fn, 8u);
            return lk_fail(l, LK_W_PTR, "the way to the upscaler could not be changed");
        }
    }                                   /* else: a daemon before this one put it in */
    l->pub = 9u;
    l->fails = 0u;
    memset(l->have, 0xee, sizeof(l->have));
    l->calls = 0u;
    l->state = LK_ON;
    l->on_ms = l->seen_ms = now;
    l->pub_ms = 0u;
    lk_say(l, "OK", "colours: in, 0x%llx, %u numbers", (unsigned long long)l->code, l->nwant);
    return 1;
}
static int lk_publish(struct lk *l, const struct lk_ent t[LK_N], uint64_t now) {
    const uint32_t to = l->pub == 0u ? 1u : 0u;
    const uint64_t page = l->data + LK_PAGE_OFF;
    if (memcmp(t, l->have, sizeof(l->have)) == 0) return 1;
    if (l->pub_ms && now - l->pub_ms < 100u) return 1;          /* a frame may still be reading the other one */
    if (!lk_put(l, page + offsetof(struct lk_page, tab) + to * sizeof(l->have), t, sizeof(l->have), 0) || !lk_put(l, page + 4u, &to, 4u, 0)) {
        if (++l->fails < 4u) { l->next_ms = now + 250u; return 0; }     /* this console refuses a write now and then */
        return lk_fail(l, LK_W_WRITE, "the new values could not be written");
    }
    l->fails = 0u;
    memcpy(l->have, t, sizeof(l->have));
    l->pub = to;
    l->pub_ms = now;
    return 1;
}

/* playing: the world is drawn. may: nothing else that is new is on trial. Call it about every 50 ms. */
static void lk_tick(struct lk *l, uint64_t now, int playing, int may) {
    if (!l->pid || !l->data || !l->asked || now < l->next_ms) return;
    switch (l->state) {
    case LK_OFF: {
        uint64_t cur = 0u;
        if (!l->nwant || !playing || (!may && !l->settled)) {            /* a daemon before this one may have left it in: that is not new to this game, and what it holds may not be asked for any more */
            if (l->tries || lk_rd(l, l->data + LK_PTR_OFF, &cur, 8u) != 0) return;
            if (cur == l->base + vt_profile_get()->taa2u_exec_rva) { l->tries = 1u; return; }
        }
        if (!lk_in(l, now) && l->state == LK_FAIL && l->why != LK_W_WRITE && ++l->fails < 3u) {      /* it may have been a bad moment */
            l->state = LK_OFF;
            l->next_ms = now + 5000u;
        }
        return;
    }
    case LK_ON: {
        uint32_t c = 0u;
        if (!l->nwant) {                /* Original */
            static const uint32_t none = 9u;
            if (l->io.write(l->io.ctx, l->data + LK_PAGE_OFF + 4u, &none, 4u) != 0) return;
            l->state = LK_LEAVE;
            l->next_ms = now + 200u;
            return;
        }
        if (!lk_publish(l, l->want, now)) return;
        /* another colour within the minute: the mark has to know it, or the next game would take it for a new choice. Not at every bit of a slider that moves */
        if (!l->settled && l->filed != l->sig && now - l->pub_ms >= 300u) (void)lk_store(l);
        if (lk_rd(l, l->data + LK_PAGE_OFF + offsetof(struct lk_page, calls), &c, 4u) != 0) return;
        if (c != l->calls || !playing) { l->calls = c; l->seen_ms = now; }
        else if (now - l->seen_ms > 10000u) {
            lk_fail(l, LK_W_CALLS, "the upscaler does not come by");
            if (++l->lost < 3u) { l->state = LK_OFF; l->next_ms = now + 5000u; }
            return;
        }
        if (!l->settled && now - l->on_ms > LK_SETTLE_MS) { l->settled = 1; l->known = l->sig; if (!lk_store(l)) l->settled = 0; }      /* no room on the disk: tried again */
        if (l->settled == 3 && !l->sig_ms) l->sig_ms = now;
        if (l->settled == 3 && now - l->sig_ms > LK_SETTLE_MS) { l->settled = 1; l->known = l->sig; (void)lk_store(l); }
        return;
    }
    case LK_LEAVE: {
        const uint64_t fn = l->base + vt_profile_get()->taa2u_exec_rva;
        if (!lk_put(l, l->data + LK_PTR_OFF, &fn, 8u, 0)) { l->next_ms = now + 1000u; return; }
        lk_say(l, "OK", "colours: the game's own again");
        l->state = LK_OFF;
        l->tries = 1u;
        l->on_ms = 0u;
        if (l->file && !l->settled) remove(l->file);
        return;
    }
    default: return;
    }
}
/* It would go in now, and somebody has to give it the turn. Not in the pause after a try that failed: the others need not wait for that. */
static int lk_asks(const struct lk *l, uint64_t now) { return l->pid && l->asked && l->nwant && l->state == LK_OFF && !l->settled && now >= l->next_ms; }
/* The bands are out of the picture's numbers at this moment. */
static int lk_bands(const struct lk *l) { return l->state == LK_ON && l->pub_ms && l->have[LK_BANDS].off != 0u; }
/* n: how many colours are asked for, without the bands. mark: a game that ends now leaves the next one without all this. */
static int lk_json(const struct lk *l, int wait, char *b, size_t cap) {
    static const char *const S[] = { "off", "on", "on", "held", "fail" };
    return snprintf(b, cap, "{\"state\":\"%s\",\"seen\":\"eye\",\"why\":%d,\"n\":%u%s%s%s}", S[l->state], l->why, l->nwant - (uint32_t)(l->want[LK_BANDS].off ? LK_NVAR - LK_BANDS : 0u),
                    wait ? ",\"wait\":1" : "", lk_bands(l) ? ",\"bands\":1" : "", (l->state == LK_ON || l->state == LK_LEAVE) && !l->settled ? ",\"mark\":1" : "");
}
#endif /* VT_LOOK_H */
