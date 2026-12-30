/* vt_render.h -- the size the game draws at, on a protected copy (base PS5), from the game's start.
 *
 * The game's own upscaler (TAA2U) asks one function of its table, entry 10, for its two scales: what it draws at and what
 * its last effects run at, both 2/3 of 4K as shipped (2560x1440). That function is code nobody can change here, but the entry
 * is data. In its place goes one of ours, 18 bytes, that stores another share in both, before the game makes its first image:
 * so nothing has to be made again. Method and sizes: ps5-mvfg / FGNG (Sword, bsk193), HSgod, Lilpez; there they patch the
 * function itself. Both scales the same: with the render alone lower from the start, L3+R3 shows garbage (their finding).
 *
 * Nothing goes in unless ALL of this is read first: the entry holds the game's own function; the game's graphics heap does not
 * exist yet; its upscaler has no sizes yet; the place for our 18 bytes is empty, or holds them from an earlier game (that page
 * may outlive the game until the console restarts, see is_prev_fg_entry_table in fg_host.c). Read again right after: when the game was
 * faster, the entry goes back at once. Once images were made with it, it stays until the game closes.
 * A mark on the disk goes before it: a game that ends before a minute of play makes the next one start as shipped.
 *
 * With res_pct=0 it only looks and writes two lines in the log: is there time at the start, and where are the places a change
 * during the game would need. Everything it reads is ordinary data of the game. */
#ifndef VT_RENDER_H
#define VT_RENDER_H

#include <stdint.h>
#include <string.h>

#define VR_STUB_LEN   18u
#define VR_STUB_AT    0x9e0u       /* in the executable page: right below our runtime (0xa00); the system uses the first 337 B */
#define VR_HOLE_AT    0x9c0u       /* 64 bytes that must be empty */
#define VR_WAIT_MS    1500u        /* for the table to be filled and the page to be there */
#define VR_LOOK_MS    500u         /*   the same when it only looks */
#define VR_SHOWN_MS   10000u       /* play after which a game that the user closes is no fall */
#define VR_KEEP_MS    60000u       /* play after which the size is proven */
/* 01.003.001. The upscaler's object: 0xb3d2db0 in 01.002.001; the data around it moved by 0xa94c0 to 0xe5990 */
#define VR_FN         0x061f98e0u
#define VR_OBJ_LO     0x0b2ed000u
#define VR_OBJ_HI     0x0b330000u  /* it ended at 0x0b32a000, six pages too soon: on this copy it was never found (28-12-2026) */
#define VR_OBJ        0x0b32f990u  /* where it is: ps5-fgng by Sword, profile of PPSA01547 01.003.001 by James St-Pierre (GPL-3.0), found there in a dump. The Pro's (0x240 before),
                                    * the pointer to the one in use (0x0b32ed18) and its kind (0x0b32ed38) lie as far from it as below. Looked at first, and only believed
                                    * when both tables are there; else the search */
#define VR_OBJ_PSSR   0x240u       /* the Pro's upscaler lies this much before it, and the two globals: */
#define VR_OBJ_ACTIVE 0xc78u       /* pointer to the one in use */
#define VR_OBJ_KIND   0xc58u       /* 6 = TAA2U */
#define VR_SIZES      0x44u        /* four numbers: drawn at, last effects at */
#define VR_SCALES     0x90u        /* two floats */
/* 01.002.001 less 0xe3980, the distance of the three known places around them. The same places as in that profile (budget_use.most, live.reset_pending and
 * in_reset, renderer_up, lod_now), which has them from the code of a decrypted copy. Not seen at work on this one: only read, for the log */
#define VR_G_MOST     0x0e2d9a78u  /* most graphics memory the game counted */
#define VR_G_RESET    0x0e2da3c0u  /* two bytes: its images are to be made again; that is running */
#define VR_G_UP       0x0e2a080cu  /* its renderer is up */
#define VR_G_LODBIAS  0x0e2af0c8u

enum vr_state { VR_STOCK = 0, VR_IN, VR_PROVEN, VR_LATE, VR_NO_PLACE, VR_FAILED, VR_FELL, VR_OPEN, VR_WRONG };

struct vr_io {
    int           (*read)(uint32_t pid, uint64_t va, uint8_t *b, uint32_t n);
    int           (*write)(uint32_t pid, uint64_t va, const uint8_t *b, uint32_t n);
    uint64_t      (*page)(uint32_t pid);                                          /* the executable page, 0: not there */
    int           (*entry)(uint32_t pid, uint64_t va, uint64_t from, uint64_t to);  /* 1 = changed and read back */
    unsigned long (*ms)(void);
    void          (*nap)(unsigned us);
    int           (*mark)(uint32_t v);                                            /* on the disk; 0 = saved */
    void          (*log)(const char *level, const char *fmt, ...);
    int           (*ram)(uint32_t pid, uint64_t va, uint32_t n);                   /* the memory map says it is the game's plain data. NULL: nobody can tell */
};

struct vr {
    uint32_t state, nn, pid, looks, told, play_ms;
    uint64_t base, obj, entry_va, stub_va, heap_va;
    unsigned long last_ms;
    uint32_t w, h;                 /* what the game's upscaler says it draws at; 0 = not known */
};

/* res_pct to 64nn x 36nn: both sides always whole and even at half size. Only sizes others played with a clean picture on a
 * base PS5 (1260p, 1188p, 1116p) and 1080p; never 1296p, which broke the vectors there. Above 1440p the game's own graphics
 * heap (728 MB, a number in its code) is too small. */
static inline uint32_t vr_size(uint32_t pct) {
    return !pct || pct > 62u ? 0u : pct <= 50u ? 30u : pct <= 53u ? 31u : pct <= 56u ? 33u : 35u;
}
static inline uint32_t vr_share(uint32_t nn) {
    float f = (float)(((double)nn + 0.002) / 60.0);     /* and a hair, so that 3840 and 2160 times it come out whole */
    uint32_t u;
    memcpy(&u, &f, 4u);
    return u;
}
/* mov eax, share; mov [rdi + 0x90], eax; mov [rdi + 0x94], eax; ret */
static inline void vr_stub(uint8_t b[VR_STUB_LEN], uint32_t nn) {
    static const uint8_t tail[13] = { 0x89, 0x87, 0x90, 0, 0, 0, 0x89, 0x87, 0x94, 0, 0, 0, 0xc3 };
    uint32_t s = vr_share(nn);
    b[0] = 0xb8;
    memcpy(b + 1, &s, 4u);
    memcpy(b + 5, tail, sizeof(tail));
}

/* The size in 18 bytes of ours, 0: they are not ours. */
static inline uint32_t vr_stub_size(const uint8_t *p) {
    uint8_t b[VR_STUB_LEN];
    for (uint32_t nn = 30u; nn < 40u; nn++) {
        vr_stub(b, nn);
        if (memcmp(b, p, sizeof(b)) == 0) return nn;
    }
    return 0u;
}

/* The upscaler's object: its first word is its table, and the Pro's lies before it with its own. 1 = found, 0 = not there
 * (nothing can have asked the table through it), -1 = could not be read */
static inline int vr_find(const struct vr_io *io, struct vr *r, uint32_t taa_table, uint32_t pssr_table) {
    static uint8_t b[0x1000];
    uint64_t want = r->base + taa_table, pssr = r->base + pssr_table, v = 0u, two = 0u;
    if (io->read(r->pid, r->base + VR_OBJ, (uint8_t *)&v, 8u) == 0 && v == want && io->read(r->pid, r->base + VR_OBJ - VR_OBJ_PSSR, (uint8_t *)&two, 8u) == 0 && two == pssr) {
        r->obj = r->base + VR_OBJ;
        return 1;
    }
    for (uint32_t at = VR_OBJ_LO; at < VR_OBJ_HI; at += sizeof(b)) {
        if (io->read(r->pid, r->base + at, b, sizeof(b)) != 0) return -1;
        for (uint32_t i = 0u; i < sizeof(b); i += 8u) {
            memcpy(&v, b + i, 8u);
            if (v != want) continue;
            if (io->read(r->pid, r->base + at + i - VR_OBJ_PSSR, (uint8_t *)&v, 8u) == 0 && v == pssr) {
                r->obj = r->base + at + i;
                return 1;
            }
        }
    }
    return 0;
}

/* 1 = the game has not made its images yet. Anything that cannot be read counts as too late. */
static inline int vr_early(const struct vr_io *io, struct vr *r, uint32_t heap_rva, uint32_t taa_table, uint32_t pssr_table) {
    uint64_t heap = 1u;
    uint32_t s[4] = { 1u, 1u, 1u, 1u };
    int f;
    if (io->read(r->pid, r->base + heap_rva, (uint8_t *)&heap, 8u) != 0 || heap) return 0;
    f = r->obj ? 1 : vr_find(io, r, taa_table, pssr_table);
    if (f <= 0) return f == 0;
    return io->read(r->pid, r->obj + VR_SIZES, (uint8_t *)s, sizeof(s)) == 0 && !(s[0] | s[1] | s[2] | s[3]);
}

/* Once, right after the game was recognised. exec_rva: entry 13 of the table, the one frame generation hooks. */
static inline void vr_start(const struct vr_io *io, struct vr *r, uint32_t pid, uint64_t base, uint32_t fn, uint32_t exec_rva,
                            uint32_t pssr_exec_rva, uint32_t heap_rva, uint32_t pct, uint32_t mark, int open) {
    uint32_t taa = exec_rva - 13u * 8u, pssr = pssr_exec_rva - 13u * 8u, nn = vr_size(pct);
    uint8_t hole[64], b[VR_STUB_LEN], rb[VR_STUB_LEN];
    uint64_t own = base + fn, now = 0u, heap = 1u, page = 0u;
    unsigned long t0 = io->ms(), t;
    unsigned empty = 0u, was = 0u;
    memset(r, 0, sizeof(*r));
    r->pid = pid, r->base = base, r->entry_va = base + taa + 10u * 8u, r->heap_va = base + heap_rva;
    if (fn != VR_FN) return;                                    /* its places are only known for 01.003.001 */
    for (;;) {
        int ok = io->read(pid, r->entry_va, (uint8_t *)&now, 8u) == 0;
        ok &= io->read(pid, base + heap_rva, (uint8_t *)&heap, 8u) == 0;
        page = io->page(pid);
        empty = 0u;
        was = 0u;
        if (page && io->read(pid, page + VR_HOLE_AT, hole, sizeof(hole)) == 0) {
            was = vr_stub_size(hole + (VR_STUB_AT - VR_HOLE_AT));
            if (was) memset(hole + (VR_STUB_AT - VR_HOLE_AT), 0, VR_STUB_LEN);
            for (empty = 1u, t = 0u; t < sizeof(hole); t++) empty &= !hole[t];
        }
        t = io->ms() - t0;
        if (!ok || heap || (now && now != own) || (now == own && empty) || open || t >= (nn ? VR_WAIT_MS : VR_LOOK_MS)) break;
        io->nap(2000u);
    }
    io->log("INFO", "render: start +%lu ms: size entry %s, graphics heap %s, executable page %s", t,
            now == own ? "the game's" : was && now == page + VR_STUB_AT ? "ours" : now ? "another's" : "not filled", heap ? "made already" : "not made yet",
            !page ? "not there yet" : !empty ? "without room" : was && now == own ? "with room (18 bytes of an earlier game)" : "with room");
    if (was && now == page + VR_STUB_AT) {                      /* ViceTuner again in the same game: the size is the one that is in, */
        r->stub_va = now, r->nn = was, r->state = VR_IN;        /*   whatever was chosen since */
        return;
    }
    if (!nn) return;
    r->nn = nn;
    if (open) { r->state = VR_OPEN; return; }                   /* ViceTuner came later than the game */
    if (mark)      { r->state = VR_FELL; io->log("WARN", "render: the last game with this size closed early: as shipped"); return; }
    if (now != own) { r->state = VR_FAILED; io->log("WARN", "render: the size entry is not the game's own: nothing was touched"); return; }
    if (heap)      { r->state = VR_LATE; io->log("WARN", "render: too late for this game, nothing was touched"); return; }
    if (!empty)    { r->state = VR_NO_PLACE; return; }
    if (!vr_early(io, r, heap_rva, taa, pssr)) { r->state = VR_LATE; io->log("WARN", "render: too late for this game, nothing was touched"); return; }
    vr_stub(b, nn);
    r->stub_va = page + VR_STUB_AT;
    if (io->write(pid, r->stub_va, b, sizeof(b)) != 0 || io->read(pid, r->stub_va, rb, sizeof(rb)) != 0 || memcmp(b, rb, sizeof(b))) {
        r->state = VR_FAILED;
        io->log("WARN", "render: our 18 bytes did not land in the executable page: the game draws at its own size");
        return;
    }
    if (io->mark(1u) != 0) { r->state = VR_FAILED; io->log("WARN", "render: the mark could not be saved: the game draws at its own size"); return; }     /* no mark, no try */
    if (!io->entry(pid, r->entry_va, own, r->stub_va)) {
        r->state = VR_FAILED;
        (void)io->entry(pid, r->entry_va, r->stub_va, own);      /* a write that landed after all */
        (void)io->mark(0u);
        io->log("WARN", "render: the entry could not be changed: the game draws at its own size");
        return;
    }
    if (!vr_early(io, r, heap_rva, taa, pssr)) {                 /* the game came in between: as if nothing had been */
        int back = io->entry(pid, r->entry_va, r->stub_va, own);
        r->state = back ? VR_LATE : VR_FAILED;
        if (back) (void)io->mark(0u);
        io->log("WARN", "render: the game was faster, its own size entry is %s", back ? "back" : "NOT back");
        return;
    }
    r->state = VR_IN;
    io->log("OK", "render: the game will draw at %ux%u (+%lu ms)", nn * 64u, nn * 36u, io->ms() - t0);
}

static inline void vr_played(const struct vr_io *io, struct vr *r, uint32_t dt) {
    if (r->state != VR_IN) return;
    r->play_ms += dt < 3000u ? dt : 0u;
    if (r->play_ms < VR_KEEP_MS) return;
    r->state = VR_PROVEN;
    (void)io->mark(0u);
    io->log("OK", "render: %ux%u held for a minute of play%s: kept", r->nn * 64u, r->nn * 36u, r->h ? "" : " (the size itself was not seen)");
}

/* While the game runs. drawing: the world is on screen. */
static inline void vr_tick(const struct vr_io *io, struct vr *r, uint32_t exec_rva, uint32_t pssr_exec_rva, int drawing, unsigned long now) {
    uint32_t taa = exec_rva - 13u * 8u, s[4] = { 0 }, sc[2] = { 0 }, dt = r->last_ms ? (uint32_t)(now - r->last_ms) : 0u;
    if (!r->pid || !drawing) { r->last_ms = 0u; return; }
    if (r->last_ms && dt < 1000u) return;
    r->last_ms = now;
    if (!r->obj && r->looks < 5u) { r->looks++; (void)vr_find(io, r, taa, pssr_exec_rva - 13u * 8u); }
    if (!r->obj || io->read(r->pid, r->obj + VR_SIZES, (uint8_t *)s, sizeof(s)) != 0 ||
        io->read(r->pid, r->obj + VR_SCALES, (uint8_t *)sc, sizeof(sc)) != 0) {
        if (r->looks == 5u && !r->told) { r->told = 1u; io->log("WARN", "render: the upscaler's object was not found"); }
        if (r->looks == 5u && !r->obj) vr_played(io, r, dt);     /* the size is not known, but the game runs with it */
        return;
    }
    if (s[0] < 640u || s[0] > 3840u || s[0] * 9u != s[1] * 16u) { vr_played(io, r, dt); return; }
    r->w = s[0], r->h = s[1];
    if (!r->told) {
        uint64_t act = 0u, most = 0u, heap = 0u;
        uint32_t kind = 0u, bias = 0u;
        uint8_t re[2] = { 9u, 9u }, up = 9u;
        r->told = 1u;
        (void)io->read(r->pid, r->obj - VR_OBJ_ACTIVE, (uint8_t *)&act, 8u);
        (void)io->read(r->pid, r->heap_va, (uint8_t *)&heap, 8u);
        (void)io->read(r->pid, r->obj - VR_OBJ_KIND, (uint8_t *)&kind, 4u);
        /* these four were never read on a console before the object was found: only where the memory map has them, as vr_remake_look does */
        if (!io->ram || io->ram(r->pid, r->base + VR_G_MOST, 8u))    (void)io->read(r->pid, r->base + VR_G_MOST, (uint8_t *)&most, 8u);
        if (!io->ram || io->ram(r->pid, r->base + VR_G_RESET, 2u))   (void)io->read(r->pid, r->base + VR_G_RESET, re, 2u);
        if (!io->ram || io->ram(r->pid, r->base + VR_G_UP, 1u))      (void)io->read(r->pid, r->base + VR_G_UP, &up, 1u);
        if (!io->ram || io->ram(r->pid, r->base + VR_G_LODBIAS, 4u)) (void)io->read(r->pid, r->base + VR_G_LODBIAS, (uint8_t *)&bias, 4u);
        io->log("INFO", "render: upscaler at 0x%llx, in use %s, kind %u, draws %ux%u, effects %ux%u, shares %08x %08x, heap %llu pages (11648 expected)",
                (unsigned long long)(r->obj - r->base), act == r->obj ? "yes" : "NO", kind, s[0], s[1], s[2], s[3], sc[0], sc[1], (unsigned long long)heap);
        io->log("INFO", "render: for a change while playing, not proven: remake %u %u (0 0 expected), up %u (1), most memory %llu MB (about 1000 to 6236), bias %08x",
                re[0], re[1], up, (unsigned long long)(most >> 20), bias);
    }
    if (r->state != VR_IN) return;
    if (s[0] != r->nn * 64u || s[1] != r->nn * 36u) {            /* the images are not of this size: the game's own function again */
        r->state = VR_WRONG;
        if (io->entry(r->pid, r->entry_va, r->stub_va, r->base + VR_FN)) (void)io->mark(0u);
        io->log("WARN", "render: the game draws at %ux%u, not at %ux%u: its own size entry is back", s[0], s[1], r->nn * 64u, r->nn * 36u);
        return;
    }
    vr_played(io, r, dt);
}

/* The user closed the game from a menu: 1 = that is no fall. A crash when the world first appears looks just the same (the
 * loading screen counts as a menu), so only after some play with this size; if not, the next game starts as shipped. */
static inline int vr_closed(const struct vr *r) { return r->state == VR_IN && r->play_ms >= VR_SHOWN_MS; }
#endif
