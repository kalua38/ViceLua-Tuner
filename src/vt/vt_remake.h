/* vt_remake.h -- shadows, fog and clouds at the start of the game, before anything of ours reads one of its images (gfx_start=).
 *
 * The game builds what these settings decide only when it makes its images again (its "device reset"). So they go in through the game's own apply
 * and then that reset is asked for, one byte, while the loading screen is up and frame generation is NOT in the game yet: vt_bridge_xom_ready_for_fg
 * waits for hold. Nothing of ours then holds an address that the game gives back.
 *
 *   gfx_start=0  nothing, and nothing is read (default)
 *   gfx_start=1  only looks: when is there a settings manager, what is in it, when does the game make its images, does it make them again by itself?
 *   gfx_start=2  does it
 *
 * The order, the two copies that must be equal and the rule for the byte (renderer up, none asked for, none running) are those of ps5-fgng by Sword and
 * its contributors (loader/reset.c, loader/gametab.c, docs/GRAPHICS_TITLES.md), the places in 01.003.001 are jamesst20's (games/gta6/game_ppsa01547.c,
 * games/gta6/ppsa01547/graphics_titles.py), all GPL-3.0-or-later. */
#ifndef VT_REMAKE_H
#define VT_REMAKE_H
#include <stdint.h>
#include <string.h>

#define RM_C1         0x808u        /* in the settings manager: the applied copy, */
#define RM_C2         0xea8u        /*   the pending one */
#define RM_COPY       0x6a0u
#define RM_LOADED     0x800u        /* 2, and bit 3 of the word behind it: the saved settings are in */
#define RM_FLAGS      0x22f0u       /* +0 asked to apply, +3 waits for a reset */
#define RM_SHADOWS    0x0c64u
#define RM_LOOK_MS    50u
#define RM_LOOK_FOR   60000u        /* looks for so long after the start */
#define RM_LINES      24u
#define RM_WAIT_MS    6000u         /* from the moment frame generation could go in: longer it does not wait for a quiet moment */
#define RM_APPLY_MS   3000u
#define RM_RUN_MS     8000u         /* a reset took 0.6 to 1.3 s on a base PS5 (ps5-fgng, PR 157) */
#define RM_KEEP_MS    60000u        /* of the game after which the mark goes */

enum rm_state { RM_OFF = 0, RM_LOOK, RM_WAIT, RM_APPLY, RM_RUN, RM_DONE, RM_PROVEN, RM_NOT, RM_STUCK };

struct rm_io {
    int  (*read)(uint32_t pid, uint64_t va, uint8_t *b, uint32_t n);
    int  (*write)(uint32_t pid, uint64_t va, const uint8_t *b, uint32_t n);
    int  (*rw)(uint32_t pid, uint64_t va, uint32_t n);          /* the memory map: ordinary data, written and read */
    int  (*mark)(uint32_t v);                                   /* on the disk, before the first look; 0 = saved */
    int  (*apply)(void);                                        /* our values into the pending copy and the request; 1 = asked for */
    int  (*taken)(void);                                        /* 1 = the applied copy holds them */
    void (*flush)(void);                                        /* the log, to the disk */
    void (*log)(const char *level, const char *fmt, ...);
};
struct rm {
    uint32_t state, pid, mode, quiet, lines, seen_run, mapped;
    uint64_t base, mgr;
    unsigned long t0, last, since, could;
    uint32_t reset, up, heap;       /* where the bytes are, from the base */
    uint8_t was[32];
    int have_was;
};
struct rm_now {
    uint64_t mgr, heap;
    uint32_t loaded, bits, shad;
    uint8_t flags[4], re[2], up;
};

/* Frame generation stays out while this is 1. After a request that nobody saw end it stays out for the whole game: then nothing is known about the images. */
static inline int rm_hold(const struct rm *r) { return r->state == RM_WAIT || r->state == RM_APPLY || r->state == RM_RUN || r->state == RM_STUCK; }

static inline void rm_start(struct rm *r, const struct rm_io *io, uint32_t pid, uint64_t base, uint32_t reset, uint32_t up, uint32_t heap,
                            uint32_t mode, uint32_t mark, int wants, int fresh, unsigned long now) {
    memset(r, 0, sizeof(*r));
    r->pid = pid, r->base = base, r->reset = reset, r->up = up, r->heap = heap, r->t0 = r->since = now;
    r->mode = mode;
    if (!mode || !reset || !io->rw) return;
    r->state = RM_LOOK;
    if (mark) { r->state = RM_OFF; io->log("WARN", "gfx_start: the last game with this ended early: nothing in this one. Choose gfx_start again to try again"); return; }
    if (!fresh) { r->state = RM_OFF; io->log("INFO", "gfx_start: ViceLua Tuner came later than the game: at the next start"); return; }
    if (io->mark(1u) != 0) { r->state = RM_OFF; io->log("WARN", "gfx_start: the mark could not be saved: nothing in this game"); return; }
    io->log("NOTE", "gfx_start=%u: from here on it looks at the settings and the images of the game while it starts", mode);
    if (io->flush) io->flush();
    if (mode >= 2u && wants) r->state = RM_WAIT;
}

/* 1 = all of it read. mgr: from the bridge, which asks the memory map before each address of the game that it follows; 0 = not there yet. */
static inline int rm_read(const struct rm_io *io, struct rm *r, uint64_t mgr, struct rm_now *n) {
    memset(n, 0, sizeof(*n));
    if (!r->mapped) {
        if (!io->rw(r->pid, r->base + r->reset, 2u) || !io->rw(r->pid, r->base + r->up, 1u)) return 0;
        r->mapped = 1u;
    }
    n->mgr = mgr;
    if (io->read(r->pid, r->base + r->reset, n->re, 2u) != 0 || io->read(r->pid, r->base + r->up, &n->up, 1u) != 0 ||
        io->read(r->pid, r->base + r->heap, (uint8_t *)&n->heap, 8u) != 0) return 0;
    if (!mgr) return 1;
    if (mgr != r->mgr) {
        if (!io->rw(r->pid, mgr + RM_LOADED, RM_FLAGS + 4u - RM_LOADED)) return 0;
        r->mgr = mgr;
    }
    return io->read(r->pid, mgr + RM_LOADED, (uint8_t *)&n->loaded, 4u) == 0 && io->read(r->pid, mgr + RM_LOADED + 4u, (uint8_t *)&n->bits, 4u) == 0 &&
           io->read(r->pid, mgr + RM_FLAGS, n->flags, 4u) == 0 && io->read(r->pid, mgr + RM_SHADOWS, (uint8_t *)&n->shad, 4u) == 0;
}

static inline void rm_say(const struct rm_io *io, struct rm *r, const struct rm_now *n, unsigned long now) {
    uint8_t k[32] = { 0 };
    k[0] = n->mgr != 0ull, k[1] = n->heap != 0ull, k[2] = (uint8_t)n->loaded, k[3] = (uint8_t)n->bits, k[4] = n->flags[0], k[5] = n->flags[3];
    k[6] = n->re[0], k[7] = n->re[1], k[8] = n->up, k[9] = (uint8_t)n->shad;
    if (r->lines >= RM_LINES || (r->have_was && memcmp(k, r->was, sizeof(k)) == 0)) return;
    memcpy(r->was, k, sizeof(k));
    r->have_was = 1;
    r->lines++;
    io->log("INFO", "gfx_start: +%lu ms: graphics heap %s, settings %s (loaded %u/%x, asked %u, waits for a reset %u, shadows %u), renderer up %u, images again: asked %u, running %u",
            now - r->t0, n->heap ? "made" : "not made", n->mgr ? "found" : "not found", n->loaded, n->bits, n->flags[0], n->flags[3], n->shad, n->up, n->re[0], n->re[1]);
}

/* 1 = both copies equal but for the word and the text that the game itself leaves different. An older pending copy would put every other setting back. */
static inline int rm_same(const struct rm_io *io, const struct rm *r) {
    static uint8_t a[RM_COPY], b[RM_COPY];
    if (io->read(r->pid, r->mgr + RM_C1, a, RM_COPY) != 0 || io->read(r->pid, r->mgr + RM_C2, b, RM_COPY) != 0) return 0;
    for (uint32_t i = 0x10u; i < RM_COPY; i++)
        if (a[i] != b[i] && !(i >= 0x1cu && i < 0x20u) && !(i >= 0x620u && i < 0x630u)) return 0;
    return 1;
}
static inline int rm_idle(const struct rm_now *n) {
    return n->mgr && n->heap && n->loaded == 2u && (n->bits & 8u) && !n->flags[0] && !n->flags[3] && n->up == 1u && !n->re[0] && !n->re[1];
}

static inline void rm_not(const struct rm_io *io, struct rm *r, const char *why) {
    r->state = RM_NOT;
    io->log("WARN", "gfx_start: not in this game: %s. The images were not asked for again", why);
}

/* could: frame generation could go in now if it were not for this. */
static inline void rm_tick(const struct rm_io *io, struct rm *r, uint64_t mgr, int could, unsigned long now) {
    struct rm_now n;
    int ok;
    if (!r->state || r->state == RM_PROVEN) return;
    if (!rm_hold(r) && now - r->t0 >= RM_KEEP_MS && now - r->since >= RM_KEEP_MS) {
        r->state = RM_PROVEN;
        (void)io->mark(0u);
        return;
    }
    if ((r->last && now - r->last < RM_LOOK_MS) || (!rm_hold(r) && now - r->t0 > RM_LOOK_FOR)) return;
    r->last = now;
    ok = rm_read(io, r, mgr, &n);
    if (ok) rm_say(io, r, &n, now);
    switch (r->state) {
    case RM_WAIT:
        if (could && !r->could) r->could = now;
        if (r->could && now - r->could > RM_WAIT_MS) { rm_not(io, r, "no quiet moment"); return; }
        r->quiet = ok && could && rm_idle(&n) && rm_same(io, r) ? r->quiet + 1u : 0u;
        if (r->quiet < 2u) return;
        if (io->taken()) { rm_not(io, r, "the game has these values already"); return; }
        io->log("NOTE", "gfx_start: the settings go in now, before frame generation; then the game is asked to make its images again");
        if (io->flush) io->flush();
        r->since = now;
        if (!io->apply()) { rm_not(io, r, "the game's memory did not take the settings"); return; }
        r->state = RM_APPLY;
        r->quiet = 0u;
        return;
    case RM_APPLY:
        r->quiet = ok && rm_idle(&n) && io->taken() ? r->quiet + 1u : 0u;
        if (r->quiet >= 2u) {
            const uint8_t one = 1u;
            uint8_t re[2] = { 9u, 9u }, up = 0u;
            io->log("NOTE", "gfx_start: asking the game to make its images again: 1 at 0x%x", r->reset);
            if (io->flush) io->flush();
            /* asked once more, right before the only byte that is written */
            if (!io->rw(r->pid, r->base + r->reset, 2u) || io->read(r->pid, r->base + r->reset, re, 2u) != 0 || re[0] || re[1] ||
                io->read(r->pid, r->base + r->up, &up, 1u) != 0 || up != 1u) { r->quiet = 0u; return; }
            (void)io->write(r->pid, r->base + r->reset, &one, 1u);      /* one that says it failed may have landed: what follows tells */
            r->state = RM_RUN;
            r->since = now;
            r->quiet = 0u;
        } else if (now - r->since > RM_APPLY_MS) {
            rm_not(io, r, "the game did not take the settings");
        }
        return;
    case RM_RUN:
        r->seen_run |= ok && n.re[1] == 1u;
        r->quiet = ok && !n.re[0] && !n.re[1] && n.up == 1u ? r->quiet + 1u : 0u;
        if (r->quiet >= 4u) {                                           /* 0.2 s: and only then may frame generation go in */
            r->state = RM_DONE;
            io->log(r->seen_run && io->taken() ? "OK" : "WARN", "gfx_start: %s after %lu ms, the settings are %s",
                    r->seen_run ? "the game made its images again" : "the request is gone, but nobody saw the game at it", now - r->since,
                    io->taken() ? "still in" : "NOT in any more");
            r->since = now;
        } else if (now - r->since > RM_RUN_MS) {
            r->state = RM_STUCK;
            io->log("WARN", "gfx_start: the game has not finished after %u s: frame generation stays out of this game", RM_RUN_MS / 1000u);
            if (io->flush) io->flush();
        }
        return;
    default: return;
    }
}
#endif
