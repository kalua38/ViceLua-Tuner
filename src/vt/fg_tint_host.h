/* fg_tint_host.h -- the daemon's half of fg_tint.h: the bands and the colours in a pass of our own. GPL-3.0.
 *
 * It never runs by itself: only when somebody asks (img_bands=, img_light=, img_color=, img_warm=), and never before all of this in turn:
 *   0. the runtime that can do it is in the game. It is another one than the proven one, so it goes in only when a game opens with one of these options
 *      chosen, all the rest proven, and the mark on the disk (ft_begin): a game that ends by itself before the minute of 5 gives the next one the proven one;
 *   1. the new image is at work (fg_shkit.h ready: its way for pieces is free) and the copies are good (the same thread, the same place);
 *   2. the ring of eight slots is in our own GPU memory and was read back, word by word;
 *   3. from OUTSIDE, where a wrong address cannot fault, and only in memory that the game's own map has: the way from what the upscaler was called
 *      with to a descriptor, six good looks in a row, and that descriptor is what we expect: RGBA16F, 64 KiB blocks, no compression data, at least
 *      as large as the vectors, in mapped memory, and neither the vectors, the depth nor an image of the screen;
 *   4. the mark is on the disk. Only then the code in the game follows the same way itself, and at first it only writes down what it finds;
 *   5. twelve times what it wrote is what we saw from outside, the six numbers are the game's, and the upscaler's own tables name that picture once:
 *      as what it writes. A picture that it names twice, or the one of the frame before too, is read again by the next frame, and what we change in it would
 *      grow with every frame. Then the pass goes in.
 * img_look=1 does all of this but the last sentence: a minute of looking, what was found goes into the log, and not one word into the game's stream.
 * A game that ends within a minute of 4 leaves the mark, and the next one stays as the game is until he chooses something else. When the pass is not
 * recorded any more (another size, another image) it goes back to 4. Off is one word, and the next frame is the game's own. */
#ifndef FG_TINT_HOST_H
#define FG_TINT_HOST_H
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "fg_copy.h"
#include "fg_host.h"
#include "fg_tint.h"
#include "fg_tint_blob.h"               /* FG_TINT_CODE, FG_TINT_BEFORE: from fg/fg_tint.s */

#define FT_RVA_NUMS   (0x0d6b4fe0u + 701u * 4u)    /* 01.003.001: the numbers the picture is drawn with */
#define FT_LOOKS      6u
#define FT_AGREE      12u
#define FT_SETTLE_MS  60000u
#define FT_STALL_MS   3000u
#define FT_AGAIN      5u
#define FT_PLACES     4u
#define FT_MUTE       1200u     /* two minutes and more without an answer */
#define FT_LOOK_N     600u      /* looks of img_look=1 */
_Static_assert(sizeof(FG_TINT_CODE) <= FG_TINT_TD, "the shader reaches into what it reads");

struct ft_want { uint32_t bands; float light, color, warm; uint32_t look; };       /* 0 or 1; 1, 1, 0 = as the game is; look: only look, whatever else is chosen */
struct ft_names { uint32_t times, places; char text[1100]; };        /* how often the upscaler's tables name one of our pictures, and how many of them */
struct ft_io {
    int  (*read)(void *ctx, uint64_t va, void *out, uint32_t len);
    int  (*far_read)(void *ctx, uint64_t va, void *out, uint32_t len);      /* only where the game's map has readable memory */
    int  (*there)(void *ctx, uint64_t va, uint64_t len);                    /* the map has all of it */
    int  (*write)(void *ctx, uint64_t va, const void *in, uint32_t len);    /* our data page */
    int  (*names)(void *ctx, const uint64_t *at, uint32_t n, struct ft_names *r);     /* of one whole recording of the usual two passes; else -1 */
    void (*log)(void *ctx, const char *lvl, const char *text);
    void *ctx;
};
enum ft_state { FT_OFF, FT_RING, FT_CHAIN, FT_LOOK, FT_ON, FT_HELD, FT_FAIL, FT_SEEN };
enum ft_why { FT_W_NONE, FT_W_RING, FT_W_CHAIN, FT_W_IMAGE, FT_W_NUMS, FT_W_DISK, FT_W_AGREE, FT_W_STALL, FT_W_WRITE, FT_W_AGAIN };
static const char *const ft_state_name[] = { "off", "ring", "looking", "looking", "on", "held", "failed", "seen" };
struct ft_save { char magic[8]; uint32_t pid, place, settled, code, sum; };
struct ft {
    struct ft_io io;
    uint32_t pid, state, why, settled, known, code;     /* settled: in this game; known: this code has had its minute on this console */
    uint64_t base, data, buf;
    struct ft_want want;
    uint32_t good, bad, again, n, seq, td[8], sent, clean, asked;
    uint64_t next_ms, since_ms, on_ms, seen_ms, ran_ms;
    uint32_t mark;                                      /* ours is on the disk, not settled */
    uint32_t places, once, more, mute, looks, off, said;     /* pictures seen; recordings that name one of them once, and otherwise; none to be had */
    uint64_t good_ms, step_ms;                          /* of its minute: only while passes go in, not in a menu */
    uint64_t place[FT_PLACES];
    float lo[6], hi[6];
    float set[6];
    const char *file;
};

static void ft_say(struct ft *t, const char *lvl, const char *text) { if (t->io.log) t->io.log(t->io.ctx, lvl, text); }
static uint32_t ft_sum(const void *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    return h;
}
static int ft_wish(const struct ft_want *w) { return w->look || w->bands || w->light != 1.0f || w->color != 1.0f || w->warm != 0.0f; }
/* The user's six. warm -1..1: red up and blue down by up to 12 %, and green so that a grey keeps its light. Light 0 tells the shader that
 * nobody asked for colours: then it leaves every row alone that has no band. */
static void ft_set(const struct ft_want *w, float s[6]) {
    const float r = 1.0f + 0.12f * w->warm, b = 1.0f - 0.12f * w->warm;
    const int any = w->light != 1.0f || w->color != 1.0f || w->warm != 0.0f;
    s[0] = w->bands ? 1.0f : 0.0f;
    s[1] = any ? w->light : 0.0f;
    s[2] = w->color;
    s[3] = r;
    s[4] = any ? (1.0f - 0.2126f * r - 0.0722f * b) / 0.7152f : 1.0f;
    s[5] = b;
}
static uint32_t ft_w(const uint32_t *td) { return (((td[2] & 0xfffu) << 2) | (td[1] >> 30)) + 1u; }
static uint32_t ft_h(const uint32_t *td) { return ((td[2] >> 14) & 0x3fffu) + 1u; }
static uint64_t ft_at(const uint32_t *td) { return ((uint64_t)(td[1] & 0xffu) << 32 | td[0]) << 8; }

/* The whole ring as the game copies it: eight times the shader, and nothing behind it. */
static void ft_ring(uint32_t w[FG_SH_PIECE]) {
    memset(w, 0, FG_SH_PIECE * 4u);
    for (uint32_t i = 0u; i < FG_TINT_SLOTS; i++)
        memcpy(&w[i * FG_TINT_SLOT / 4u], FG_TINT_CODE, sizeof(FG_TINT_CODE));
    /* where the slot before is: 512 bytes back, for the first one seven slots on (the 21 bits of the offset of an s_load) */
    w[FG_TINT_BEFORE / 4u + 1u] = (w[FG_TINT_BEFORE / 4u + 1u] & ~0x1fffffu) | (((FG_TINT_SLOTS - 1u) * FG_TINT_SLOT + FG_TINT_GAME - 4u) & 0x1fffffu);
}
/* Is the shader in every slot? What stands behind it changes with every frame. */
static int ft_ring_ok(struct ft *t, uint64_t ring) {
    uint32_t mine[FG_SH_PIECE], is[FG_SH_PIECE];
    ft_ring(mine);
    if (t->io.read(t->io.ctx, ring, is, sizeof(is)) != 0) return 0;
    for (uint32_t i = 0u; i < FG_TINT_SLOTS; i++)
        if (memcmp(&mine[i * FG_TINT_SLOT / 4u], &is[i * FG_TINT_SLOT / 4u], sizeof(FG_TINT_CODE)) != 0) return 0;
    return 1;
}
/* Our packets, in the form the game uses on this queue. What stood before is over, the caches forget the slot and what the upscaler wrote, one
 * dispatch, and what comes behind it waits until it is over. */
static void ft_pm4(const uint32_t *td, uint64_t ring, uint32_t p[FG_TINT_WORDS + 1u]) {
    const uint32_t lo = (uint32_t)(ring >> 8), hi = (uint32_t)(ring >> 40);
    const uint32_t w[FG_TINT_WORDS + 1u] = {
        0xc0004600u, 0x407u,                                                            /* CS_PARTIAL_FLUSH */
        0xc0065800u, 0x80000000u, FG_TINT_SLOT >> 8, 0u, lo, hi, 0xau, 0x53a0u,         /* ACQUIRE_MEM: L0, L1, and of L2 only the slot */
        0xc0027600u, 0x20cu, lo, hi,                                                    /* COMPUTE_PGM */
        0xc0027600u, 0x212u, 0x402c0002u, 0x00000980u,                                  /* RSRC1: 12 VGPRs; RSRC2: no user SGPRs, group x y, v0 v1 */
        0xc0017600u, 0x228u, 0u,                                                        /* RSRC3 */
        0xc0037600u, 0x207u, 8u, 8u, 1u,                                                /* NUM_THREAD */
        0xc0031500u, (ft_w(td) + 7u) >> 3, (ft_h(td) + 7u) >> 3, 1u, 0x41u,             /* DISPATCH_DIRECT */
        0xc0004600u, 0x407u,
        FG_COPY_NOP1
    };
    memcpy(p, w, sizeof(w));
}
_Static_assert(FG_TINT_AT_BASE == 6u && FG_TINT_AT_PGM == 12u && FG_TINT_WORDS == 33u, "ft_pm4");

/* Is it the picture? vel: the game's vectors and depth, 16 words; swap: its two images for the screen. */
static int ft_image_ok(struct ft *t, const uint32_t *td, const uint32_t *vel, const uint64_t swap[2]) {
    const uint32_t w = ft_w(td), h = ft_h(td);
    const uint64_t at = ft_at(td), len = (uint64_t)((w + 127u) >> 7) * ((h + 63u) >> 6) << 16;      /* 64 KiB blocks of 128 x 64 of its texels */
    return (td[1] >> 20 & 0x1ffu) == 71u && td[3] == 0x91b00facu && !td[4] && !td[6] && !td[7] && !(at & 0xffffu) &&
           w >= ft_w(vel) && h >= ft_h(vel) && w <= 3840u && h <= 2160u && at != ft_at(vel) && at != ft_at(vel + 8) && at != swap[0] && at != swap[1] &&
           at >> 32 && !(at >> 40) && t->io.there(t->io.ctx, at, len);
}
/* The way of the runtime (get_param_td), from outside. */
static int ft_chain(struct ft *t, uint64_t out, uint32_t td[8]) {
    static const uint32_t step[3] = { 0u, 8u, 0x78u };
    uint64_t p = out;
    for (uint32_t i = 0u; i < 3u; i++) {
        uint64_t q = 0u;
        if (!p || (p & 3u) || p >> 47 || t->io.far_read(t->io.ctx, p + step[i], &q, 8u) != 0) return 0;
        p = q;
    }
    return p && !(p & 3u) && !(p >> 47) && t->io.far_read(t->io.ctx, p, td, 32u) == 0;
}
/* Six numbers of a gradient: the halves are 0.5 in every weather (all 25, and every sample of three evenings), the middle lies in the middle. */
static int ft_nums_ok(const float g[6]) {
    if (!(g[0] >= 0.2f && g[0] <= 0.9f) || fabsf(g[1] - 0.5f) > 0.001f || fabsf(g[2] - 0.5f) > 0.001f) return 0;
    for (int i = 3; i < 6; i++) if (!(g[i] >= 0.0f && g[i] <= 4.0f)) return 0;
    return 1;
}

static int ft_load(const char *file, struct ft_save *s) {
    FILE *f = file ? fopen(file, "rb") : NULL;
    int ok = f && fread(s, 1, sizeof(*s), f) == sizeof(*s);
    if (f) fclose(f);
    return ok && memcmp(s->magic, "VTTINT1", 8u) == 0 && s->sum == ft_sum(s, offsetof(struct ft_save, sum));
}
static int ft_store(struct ft *t) {
    struct ft_save s, r;
    char tmp[256];
    FILE *f;
    int ok;
    if (!t->file) return 1;
    memset(&s, 0, sizeof(s));
    memcpy(s.magic, "VTTINT1", 8u);
    s.pid = t->pid; s.place = (uint32_t)(t->base >> 14); s.settled = t->settled; s.code = t->code;
    s.sum = ft_sum(&s, offsetof(struct ft_save, sum));
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", t->file) >= (int)sizeof(tmp) || !(f = fopen(tmp, "wb"))) return 0;
    ok = fwrite(&s, 1, sizeof(s), f) == sizeof(s) && fflush(f) == 0;
    if (ok) (void)fsync(fileno(f));             /* it has to be there also when the whole console goes down */
    ok = (fclose(f) == 0) && ok && rename(tmp, t->file) == 0;
    if (!ok) remove(tmp);
    return ok && ft_load(t->file, &r) && memcmp(&r, &s, sizeof(s)) == 0;
}

/* Before the runtime with this goes into a game. 1 = it may, and if it is new to this console its mark is on the disk. 0 = the last game that had it ended
 * by itself before it was proven, or the disk says no: this one gets the proven runtime. rt: a number for that runtime's code. */
static uint32_t ft_code(uint32_t rt) { return ft_sum(FG_TINT_CODE, sizeof(FG_TINT_CODE)) ^ FG_TINT_WORDS ^ rt; }
static int ft_begin(const char *file, uint32_t pid, uint64_t base, uint32_t rt) {
    struct ft t;
    struct ft_save s;
    memset(&t, 0, sizeof(t));
    t.file = file; t.pid = pid; t.base = base; t.code = ft_code(rt);
    if (ft_load(file, &s)) {
        if (s.settled == 1u && s.code == t.code) return 1;
        if (!s.settled && !(s.pid == pid && s.place == (uint32_t)(base >> 14))) return 0;
    }
    return ft_store(&t);
}
/* He has chosen something else, or closed that game himself: a mark that is not settled says nothing any more. */
static void ft_forget(const char *file) { struct ft_save s; if (ft_load(file, &s) && !s.settled) remove(file); }

#define FT_KIT(t, f) ((t)->data + FG_TINT_PAGE_OFF + offsetof(struct fg_tint_kit, f))
static int ft_put(struct ft *t, uint64_t va, const void *p, uint32_t len) {
    uint8_t b[256];
    return len <= sizeof(b) && t->io.write(t->io.ctx, va, p, len) == 0 && t->io.read(t->io.ctx, va, b, len) == 0 && memcmp(b, p, len) == 0;
}
static int ft_out(struct ft *t) {               /* one word: the next frame is the game's own */
    const uint32_t zero = 0u;
    return ft_put(t, FT_KIT(t, on), &zero, 4u) || ft_put(t, FT_KIT(t, on), &zero, 4u);
}
static void ft_fail(struct ft *t, uint32_t why, const char *text) {
    char s[200];
    if (t->state >= FT_LOOK) (void)ft_out(t);
    t->state = FT_FAIL;
    t->why = why;
    if (t->file && !t->settled && !t->known) remove(t->file);      /* it did not end the game */
    t->mark = 0u;
    snprintf(s, sizeof(s), "image: %s; the picture stays as the game makes it", text);
    ft_say(t, "WARN", s);
}

static void ft_attach(struct ft *t, const struct ft_io *io, uint32_t pid, uint64_t base, uint64_t data, uint64_t buf, uint32_t rt, const char *file) {
    struct ft_save s;
    int same;
    memset(t, 0, sizeof(*t));
    t->io = *io; t->pid = pid; t->base = base; t->data = data; t->buf = buf; t->file = file;
    t->want = (struct ft_want){ 0u, 1.0f, 1.0f, 0.0f, 0u };
    t->code = ft_code(rt);
    if (!ft_load(file, &s)) return;
    same = s.pid == pid && s.place == (uint32_t)(base >> 14);
    t->known = s.settled == 1u && s.code == t->code;
    t->settled = same && t->known;
    t->mark = same && !s.settled;
    if (!same && !s.settled) t->state = FT_HELD;        /* the last game ended within a minute of it */
}
/* The user closed it himself: this is not what ended it. It has to show its minute again. */
static void ft_closed(struct ft *t) { if (t->pid && (t->on_ms || t->mark) && !t->settled && !t->known) { t->settled = 2u; (void)ft_store(t); } }
static int ft_trial(const struct ft *t) { return (t->state == FT_LOOK || t->state == FT_ON) && !t->settled && !t->known; }
/* It would like to begin with something that is new to this console. */
static int ft_asks(const struct ft *t) { return ft_wish(&t->want) && !t->known && !t->settled && t->state < FT_LOOK; }

static void ft_ask(struct ft *t, const struct ft_want *w) {
    if (!t->asked) { t->asked = 1u; t->want = *w; return; }     /* what was saved: not a new wish */
    if (memcmp(w, &t->want, sizeof(*w)) == 0) return;
    if (t->state == FT_HELD || t->state == FT_FAIL || t->state == FT_SEEN) {
        if (t->state == FT_HELD && t->file) remove(t->file);
        t->state = FT_OFF;
        t->why = FT_W_NONE;
        t->again = 0u;
    }
    t->want = *w;
}

/* A picture that the runtime or we saw at the end of the way. */
static void ft_saw(struct ft *t, uint64_t at) {
    for (uint32_t i = 0u; i < t->places; i++) if (t->place[i] == at) return;
    if (t->places < FT_PLACES) t->place[t->places++] = at;
    t->once = t->more = 0u;                         /* what was counted did not know this one */
}
static int ft_count(struct ft *t, struct ft_names *r) {
    memset(r, 0, sizeof(*r));
    if (!t->io.names || t->io.names(t->io.ctx, t->place, t->places, r) != 0) { t->mute++; return 0; }
    if (r->times == 1u) t->once++; else t->more++;
    if (t->said < 2u || (r->times != 1u && t->said < 4u)) {            /* the images themselves, for whoever reads the log */
        char s[420];
        const size_t all = strlen(r->text);
        t->said++;
        snprintf(s, sizeof(s), "image: the upscaler names %u of the %u pictures it was seen to make, %u times; pass:size/format@place of all it names:", r->places, t->places, r->times);
        ft_say(t, "INFO", s);
        for (size_t at = 0u; at < all; ) {              /* in lines that no log cuts */
            size_t n = all - at;
            if (n > 380u) for (n = 380u; n && r->text[at + n] != ' '; ) n--;
            if (!n) break;
            snprintf(s, sizeof(s), "image:  %.*s", (int)n, r->text + at);
            ft_say(t, "INFO", s);
            at += n;
        }
    }
    return 1;
}
static void ft_tell(struct ft *t, const char *lvl) {
    char s[400];
    int n = snprintf(s, sizeof(s), "image: %u looks, %u not as from outside | %ux%u in %u places, 0x%llx 0x%llx | named once in %u recordings, otherwise in %u, no answer %u", t->looks, t->off,
                     ft_w(t->td), ft_h(t->td), t->places, (unsigned long long)t->place[0], (unsigned long long)t->place[1], t->once, t->more, t->mute);
    if (n > 0 && n < (int)sizeof(s))
        snprintf(s + n, sizeof(s) - (size_t)n, " | middle at %.2f..%.2f, top %.3f..%.3f, middle %.3f..%.3f, bottom %.3f..%.3f", (double)t->lo[0], (double)t->hi[0], (double)t->lo[3], (double)t->hi[3],
                 (double)t->lo[4], (double)t->hi[4], (double)t->lo[5], (double)t->hi[5]);
    ft_say(t, lvl, s);
}

/* ready: the copies are in use and the new shaders open. playing: the world is drawn. may: nothing else that is new is on trial. About every 100 ms. */
static void ft_tick(struct ft *t, uint64_t now, int ready, int playing, int may, const uint32_t vel[16], const uint64_t swap[2]) {
    const uint64_t ring = t->buf + FG_SCRATCH_OFF + FG_TINT_RING_OFF, sk = t->data + FG_SH_PAGE_OFF;
    uint32_t cp_seq = 0u, k[2], td[8];
    uint64_t out = 0u;
    float s[6];
    if (!t->pid || !t->data || now < t->next_ms) return;
    t->next_ms = now + 100u;
    if (!ft_wish(&t->want)) {
        if (t->state == FT_OFF && !t->clean && t->io.read(t->io.ctx, FT_KIT(t, on), k, 4u) == 0 && (!k[0] || ft_out(t)))
            t->clean = 1u;                                          /* a daemon before this one may have left it in */
        if (t->state >= FT_RING && t->state <= FT_ON) {
            if (t->state >= FT_LOOK && !ft_out(t)) return;          /* again in the next step */
            if (!t->settled && !t->known && t->file) remove(t->file);
            t->mark = 0u;
            t->state = FT_OFF;
            ft_say(t, "INFO", "image: off, the picture is the game's own again");
        }
        if (t->mark && t->state == FT_OFF && t->clean) { remove(t->file); t->mark = 0u; }      /* nothing of it is at work */
        return;
    }
    if (t->state == FT_HELD || t->state == FT_FAIL || t->state == FT_SEEN || !t->buf) return;
    if (t->state < FT_LOOK && (!ready || !playing || (!may && !t->known && !t->settled))) { t->good = 0u; return; }
    if (t->io.read(t->io.ctx, t->buf + FG_SCRATCH_OFF + FG_COPY_OFF + offsetof(struct fg_copy, seq), &cp_seq, 4u) != 0) return;
    switch (t->state) {
    case FT_OFF:
        t->good = t->bad = t->sent = 0u;
        t->since_ms = now;
        if (t->io.read(t->io.ctx, FT_KIT(t, on), k, sizeof(k)) != 0) return;
        if (k[0] && !t->want.look && ft_ring_ok(t, ring)) { t->state = FT_ON; t->ran_ms = t->on_ms = now; t->n = k[1]; memset(t->set, 0xff, sizeof(t->set)); t->io.read(t->io.ctx, ring + FG_TINT_TD, t->td, 32u); return; }  /* a daemon before this one */
        if (k[0] && !ft_out(t)) return;
        t->state = FT_RING;
        t->places = t->once = t->more = t->mute = t->looks = t->off = t->said = 0u;
        memset(t->place, 0, sizeof(t->place));
        /* fall through */
    case FT_RING: {
        uint32_t go = 1u, piece[FG_SH_PIECE];
        const uint32_t off = FG_TINT_RING_OFF, one = 1u;
        if (ft_ring_ok(t, ring)) { ft_say(t, "NOTE", "image: looking from outside for the way to the picture, only where the map has memory"); t->state = FT_CHAIN; t->good = t->bad = 0u; return; }
        if (t->io.read(t->io.ctx, sk + offsetof(struct fg_sh_kit, go), &go, 4u) != 0 || go) return;
        if (++t->sent > FT_AGAIN) { ft_fail(t, FT_W_RING, "its shader did not arrive"); return; }
        ft_ring(piece);
        if (t->io.write(t->io.ctx, sk + offsetof(struct fg_sh_kit, piece), piece, sizeof(piece)) != 0 ||
            t->io.write(t->io.ctx, sk + offsetof(struct fg_sh_kit, off), &off, 4u) != 0)
            return;
        (void)t->io.write(t->io.ctx, sk + offsetof(struct fg_sh_kit, go), &one, 4u);
        t->next_ms = now + 200u;
        return;
    }
    case FT_CHAIN: {
        float g[6];
        struct fg_tint_kit kit;
        const uint64_t nums = t->base + FT_RVA_NUMS;
        const uint32_t on = 1u;
        if (t->io.read(t->io.ctx, ring + FG_TINT_OUT_OFF, &out, 8u) != 0 || !out) return;       /* no picture since the ring came */
        if (!ft_chain(t, out, td)) {
            t->good = 0u;
            if (++t->bad >= 60u) ft_fail(t, FT_W_CHAIN, "the way to the picture is not the known one");
            return;
        }
        if (!ft_image_ok(t, td, vel, swap)) {
            char s_[200];
            t->good = 0u;
            if (++t->bad < 60u) return;
            snprintf(s_, sizeof(s_), "image: %08x %08x %08x %08x %08x %08x %08x %08x", td[0], td[1], td[2], td[3], td[4], td[5], td[6], td[7]);
            ft_say(t, "INFO", s_);
            ft_fail(t, FT_W_IMAGE, "what is at its end is not the picture we expect");
            return;
        }
        if (t->good && memcmp(td + 2, t->td + 2, 24u) != 0) t->good = 0u;
        memcpy(t->td, td, sizeof(td));
        ft_saw(t, ft_at(td));
        if (++t->good < FT_LOOKS) return;
        if (t->io.far_read(t->io.ctx, nums, g, sizeof(g)) != 0 || !ft_nums_ok(g)) {
            if (++t->bad >= 60u) ft_fail(t, FT_W_NUMS, "the numbers of the bands are not where they should be");
            return;
        }
        memset(&kit, 0, sizeof(kit));
        kit.nums = (const uint32_t *)(uintptr_t)nums;
        if (t->io.read(t->io.ctx, t->data + XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + FG_COPY_KIT_OFF + offsetof(struct fg_copy_kit, fn_nop), &kit.fn_nop, 8u) != 0 || !kit.fn_nop) return;
        {
            char s_[240];
            snprintf(s_, sizeof(s_), "image: the way ends at %08x %08x %08x %08x %08x %08x %08x %08x, %ux%u; numbers %.3f %.3f %.3f %.3f %.3f %.3f; now the game follows it, nothing is changed yet", td[0], td[1], td[2], td[3], td[4],
                     td[5], td[6], td[7], ft_w(td), ft_h(td), (double)g[0], (double)g[1], (double)g[2], (double)g[3], (double)g[4], (double)g[5]);
            ft_say(t, "NOTE", s_);
        }
        ft_set(&t->want, s);
        memcpy(kit.set, s, sizeof(s));
        memcpy(t->set, s, sizeof(s));
        ft_pm4(td, ring, kit.pm4);
        if (!t->known && !t->settled && !ft_store(t)) { ft_fail(t, FT_W_DISK, "the mark could not be saved"); return; }
        if (!ft_put(t, t->data + FG_TINT_PAGE_OFF, &kit, sizeof(kit)) || !ft_put(t, FT_KIT(t, on), &on, 4u)) { (void)ft_out(t); if (++t->again > FT_AGAIN) ft_fail(t, FT_W_WRITE, "it could not be written"); return; }
        t->mark = !t->known && !t->settled;
        t->good_ms = 0u;
        t->state = FT_LOOK;
        t->good = t->bad = 0u;
        memcpy(t->lo, g, sizeof(g));
        memcpy(t->hi, g, sizeof(g));
        t->seq = cp_seq;
        if (!t->on_ms) t->on_ms = now;
        return;
    }
    case FT_LOOK: {
        struct { uint32_t td[8]; float g[6]; } w;
        struct ft_names names;
        if (cp_seq == t->seq) return;                                   /* a menu */
        t->seq = cp_seq;
        if (!ft_count(t, &names)) {             /* not the usual two passes (in Focus the runtime does nothing), or read in the middle: says nothing */
            if (t->mute >= FT_MUTE) { ft_tell(t, "INFO"); ft_fail(t, FT_W_AGAIN, "nobody can say what the upscaler reads"); }
            return;
        }
        if (t->io.read(t->io.ctx, ring + FG_TINT_TD, &w, sizeof(w)) != 0) return;
        if (!ft_image_ok(t, w.td, vel, swap) || memcmp(w.td + 2, t->td + 2, 24u) != 0 || !ft_nums_ok(w.g)) {
            t->good = 0u;
            t->off++;
            if (++t->bad >= 40u) { ft_tell(t, "INFO"); ft_fail(t, FT_W_AGREE, "the game sees something else than we do"); }
            return;
        }
        t->looks++;
        ft_saw(t, ft_at(w.td));
        for (uint32_t i = 0u; i < 6u; i++) { if (w.g[i] < t->lo[i]) t->lo[i] = w.g[i]; if (w.g[i] > t->hi[i]) t->hi[i] = w.g[i]; }
        if (t->want.look) {
            if (t->looks < FT_LOOK_N || !ft_out(t)) return;
            ft_tell(t, "OK");
            ft_say(t, "OK", t->once >= FT_AGREE && !t->more ? "image: looked, nothing was changed: all as expected" : "image: looked, nothing was changed: NOT as expected, the pass would not go in");
            if (!t->settled && !t->known && t->file) remove(t->file);
            t->mark = 0u;
            t->state = FT_SEEN;
            return;
        }
        if (++t->good < FT_AGREE) return;
        if (t->more >= FT_LOOKS || (t->more && t->looks >= FT_LOOK_N)) { ft_tell(t, "INFO"); ft_fail(t, FT_W_AGAIN, "it is not certain that the next frame does not read this picture again"); return; }
        if (t->once < FT_AGREE || t->more) return;
        {
            uint8_t key[28];
            memset(key, 0, sizeof(key));
            memcpy(key, (const uint8_t *)w.td + 5, 27u);
            if (!ft_put(t, FT_KIT(t, key), key, sizeof(key))) { if (++t->bad >= 40u) ft_fail(t, FT_W_WRITE, "it could not be written"); return; }
        }
        t->state = FT_ON;
        t->n = 0u;
        t->ran_ms = now;
        {
            char s_[160];
            snprintf(s_, sizeof(s_), "image: in, %ux%u at 0x%llx, bands %.2f %.2f %.2f, middle %.2f", ft_w(w.td), ft_h(w.td), (unsigned long long)ft_at(w.td), (double)w.g[3], (double)w.g[4], (double)w.g[5], (double)w.g[0]);
            ft_say(t, "OK", s_);
        }
        return;
    }
    case FT_ON:
        if (t->io.read(t->io.ctx, FT_KIT(t, on), k, sizeof(k)) != 0) return;
        if (k[1] != t->n) t->good_ms += now - t->step_ms < 250u ? now - t->step_ms : 250u;
        t->step_ms = now;
        if (k[1] != t->n || cp_seq == t->seq) t->ran_ms = now;          /* it runs, or nothing does */
        t->n = k[1];
        t->seq = cp_seq;
        if (t->good_ms >= FT_SETTLE_MS) t->again = 0u;
        if (now - t->ran_ms > FT_STALL_MS) {                            /* another size, or another image: look again from outside */
            struct ft_names names;
            memset(&names, 0, sizeof(names));
            if (!t->io.names || t->io.names(t->io.ctx, t->place, t->places, &names) != 0) { t->ran_ms = now; return; }     /* Focus: it comes back by itself */
            if (!ft_out(t)) return;
            t->good = t->bad = 0u;
            t->state = FT_CHAIN;
            if (++t->again > FT_AGAIN) ft_fail(t, FT_W_STALL, "the game goes on without it");
            return;
        }
        ft_set(&t->want, s);
        if (memcmp(s, t->set, sizeof(s)) != 0 && ft_put(t, FT_KIT(t, set), s, sizeof(s))) memcpy(t->set, s, sizeof(s));
        if (!t->settled && t->good_ms >= FT_SETTLE_MS) {
            t->settled = t->known = 1u;
            if (ft_store(t)) {
                t->mark = 0u;
                ft_say(t, "OK", "image: a minute without trouble, proven on this console");
            } else {
                t->settled = t->known = 0u;
                t->good_ms = 0u;
            }
        }
        return;
    default: return;
    }
}
static int ft_json(const struct ft *t, int waits, char *buf, size_t cap) {
    return snprintf(buf, cap, "{\"state\":\"%s\",\"why\":%u,\"wait\":%u,\"proven\":%u,\"passes\":%u}", ft_state_name[t->state], t->why, waits != 0, t->known != 0u, t->n);
}
#endif
