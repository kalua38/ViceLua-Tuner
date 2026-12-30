/* fg_grab.h -- the capture on demand (fg_grab=1): the real inputs of ONE generated image, kept together in a file for the Mac.
 *
 * All that is known about the picture was measured with vectors worked out from videos. Here come the real ones: vectors and depth of the frames N and
 * N-1, the masks of the interface, the table with the numbers of the pass, a window of 1920x768 pixels of the pictures N and N-1, and our image.
 *
 * Everything but the pictures lies in our own two sets of copies (fg_copy.h), and a set is written again after two frames. So:
 *   1 the packets of the small pass name the program of fg/fg_grab.s, which goes on into the small pass itself; and a pass later they ask for more rows of
 *     groups, which copy the window of both pictures into what the two sets leave free. Two words in each of the two packets, one at a time.
 *   2 after two such passes the first word of the key of the copies goes to ~0 (fg_copy.h: "no copies"). What the game had already recorded still runs. The last pass
 *     with copies of its own is the image of the capture: its table is read at once, and as much of our image as fits before that buffer is written again.
 *   3 the packets are again what they were. Nobody writes into the sets now. They go to the file, a few ms at a time, however slow this memory is to read.
 *   4 the key is put back, and the copies go on.
 * What the user sees: for the seconds of 3 the generated images come from the first shader and the vectors of the game, as before the copies. No image comes late.
 *
 * Written into the game: those four words of the packets and the one word of the key, all of them in our own page, and all of them words that are changed
 * there anyway. The code in the game is the same. The GPU writes into our own sets only. Nothing at all happens until it is asked for.
 * It has a mark on the disk (vt_bridge.c); whatever goes wrong, everything is put back and it says why. A daemon that is ended in the middle leaves a key and
 * packets that the next one puts right by itself (fg_copy_step, fg_sh_tick). */
#ifndef FG_GRAB_H
#define FG_GRAB_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "fg_shkit_host.h"
#include "fg_copy_host.h"

#define FG_GRAB_X0      896u            /* the window; the same numbers are in fg_grab.s */
#define FG_GRAB_Y0      1152u
#define FG_GRAB_WIDE    1920u
#define FG_GRAB_HIGH    768u
#define FG_GRAB_ROWS    (FG_GRAB_WIDE / 8u * (FG_GRAB_HIGH / 8u) / 60u)
#define FG_GRAB_BLOCKS  90u             /* of 256x128 that the vectors may take: 2240x1260 */
#define FG_GRAB_WIN_A   0xb40000u       /* in a set: lines 0 to 511, */
#define FG_GRAB_WIN_B   0x15a0000u      /*   and 512 to 767 */
#define FG_GRAB_MASK    0xf00000u       /* the masks of the interface, */
#define FG_GRAB_HINTS   0x1780000u      /*   and how far its pieces moved (fg_inter_pre.s) */
#define FG_GRAB_TILE    65536u
#define FG_GRAB_TILES   90u             /* of 128x128 pixels in the window: 15 x 6 */
#define FG_GRAB_SHOT_US 700000u         /* steps 1 and 2 together, at most */
#define FG_GRAB_SEE_US  250000u         /* no new pass for so long: a menu */
#define FG_GRAB_OUT_US  60000u          /* our image is written again two passes later */
#define FG_GRAB_TURN_US 5000u           /* step 3 reads for so long, every 12 to 24 ms, */
#define FG_GRAB_HOLD_MS 15000u          /*   and ends after so long with what it has */
#define FG_GRAB_HEAD    4096u           /* bytes before the first part */
#define FG_GRAB_PARTS   14u

struct fg_grab_io {
    int  (*rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
    int  (*wr)(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len);
    void (*nap)(uint32_t us);
    uint32_t (*now_us)(void);
    void (*look)(void);                 /* what may not wait meanwhile (fg_ui.h) */
};
struct fg_grab_at { uint64_t fg_buf, data_va, ctx_va, kit_va; };    /* our memory, our page, struct fg_rt_ctx, struct fg_copy_kit */

enum fg_grab_what { FG_GRAB_SCRATCH = 1, FG_GRAB_IMAGE, FG_GRAB_VEL, FG_GRAB_DEPTH, FG_GRAB_UI, FG_GRAB_LINES_A, FG_GRAB_LINES_B, FG_GRAB_WAYS };
struct fg_grab_part {
    uint32_t what, back;                /* enum above; 0 = of N, 1 = of N-1 */
    uint32_t at, len, got, crc;         /* where in the set; how much of it there is; crc32 of that */
    uint64_t file;
};
struct fg_grab_head {                   /* tools/read_capture.py reads this */
    char     magic[8];                  /* "VTGRAB1" */
    uint32_t head, size, parts, whole;  /* bytes of this, of all; 1 = every part is whole */
    uint32_t vel_w, vel_h, blocks, out_w, out_h, x0, y0, w, h;
    uint32_t tok[2], seq, set;          /* tokens of N and N-1; the pass; the set of N */
    uint32_t image_ok[3], image_n;      /* tiles of our image that were read in time */
    uint32_t kbs, shot_us, hold_ms, passes;     /* KB/s that this memory is read with; the passes that copied */
    uint32_t crc;                       /* of these 4096 bytes with 0 here */
    uint32_t pad[8];
    uint32_t table[256];                /* of that pass, after it */
    struct fg_grab_part part[FG_GRAB_PARTS];
};
_Static_assert(sizeof(struct fg_grab_part) == 32u && offsetof(struct fg_grab_head, table) == 144u && sizeof(struct fg_grab_head) <= FG_GRAB_HEAD, "fg_grab_head");
_Static_assert(FG_GRAB_WIN_A == FG_GRAB_BLOCKS * 0x20000u && FG_GRAB_WIN_B == FG_COPY_DEPTH + FG_GRAB_BLOCKS * 0x10000u &&
               FG_GRAB_WIN_A + FG_GRAB_WIDE * 4u * 512u == FG_GRAB_MASK && FG_GRAB_WIN_B + FG_GRAB_WIDE * 4u * (FG_GRAB_HIGH - 512u) == FG_GRAB_HINTS &&
               FG_GRAB_HINTS + 0x80000u == FG_COPY_SET, "the window lies in what a set leaves free");

enum fg_grab_state { FG_GRAB_OFF = 0, FG_GRAB_HOLD, FG_GRAB_DONE, FG_GRAB_GAVE_UP };
enum fg_grab_why { FG_GRAB_W_NONE = 0, FG_GRAB_W_READ, FG_GRAB_W_PACKETS, FG_GRAB_W_SIZE, FG_GRAB_W_PLAY, FG_GRAB_W_PAIR, FG_GRAB_W_LOST, FG_GRAB_W_DISK, FG_GRAB_W_DROPPED, FG_GRAB_WHYS };
struct fg_grab {
    uint32_t state, why;
    uint32_t held;                      /* 1 = the key says "no copies" */
    uint32_t pid, key;                  /* what goes back there */
    uint32_t words;                     /* the packets are ours: 1 the address, 2 the rows too */
    uint32_t pgm;                       /* the small pass itself */
    struct fg_grab_at to;
    struct fg_grab_head h;
    uint8_t *image;                     /* the tiles, until they are in the file */
    FILE    *f;
    uint32_t at_part, from_us, rd_us, rd_kb;
    uint64_t sets[2];                   /* of N and of N-1 */
};

static inline uint32_t fg_grab_crc(uint32_t c, const uint8_t *p, uint32_t n) {     /* the one of zlib */
    static uint32_t t[256];
    uint32_t i, k;
    if (!t[1])
        for (i = 0u; i < 256u; i++) {
            uint32_t v = i;
            for (k = 0u; k < 8u; k++) v = v & 1u ? v >> 1 ^ 0xedb88320u : v >> 1;
            t[i] = v;
        }
    c = ~c;
    while (n--) c = t[(c ^ *p++) & 255u] ^ c >> 8;
    return ~c;
}

#define FG_GRAB_PRE(g, p, i) ((g)->to.data_va + FG_SH_PAGE_OFF + offsetof(struct fg_sh_kit, pre) + (p) * FG_SH_PRE_WORDS * 4u + (i) * 4u)
static inline int fg_grab_put(struct fg_grab *g, const struct fg_grab_io *io, uint32_t word, uint32_t v) {
    int a = io->wr(g->pid, FG_GRAB_PRE(g, 0u, word), (const uint8_t *)&v, 4u), b = io->wr(g->pid, FG_GRAB_PRE(g, 1u, word), (const uint8_t *)&v, 4u);
    return a || b ? -1 : 0;
}
/* The packets as they were. The code in the game copies them word by word, the address first, and may never get the address of the small pass with the
 * rows of the capture. This way round it cannot: when it finds the old address the old rows are there already. (On the way in it could: there two
 * passes begin between the two.) */
static inline void fg_grab_packets_back(struct fg_grab *g, const struct fg_grab_io *io) {
    if (g->words & 2u)
        fg_grab_put(g, io, 41u, FG_SH_GRAB_FROM);
    if (g->words)
        fg_grab_put(g, io, 2u, g->pgm);
    g->words = 0u;
}
static inline void fg_grab_key_back(struct fg_grab *g, const struct fg_grab_io *io) {
    uint32_t v = 0u;
    if (g->held && io->rd(g->pid, g->to.kit_va + offsetof(struct fg_copy_kit, key), (uint8_t *)&v, 4u) == 0 && v == ~0u)
        io->wr(g->pid, g->to.kit_va + offsetof(struct fg_copy_kit, key), (const uint8_t *)&g->key, 4u);
    g->held = 0u;
}
static inline void fg_grab_close(struct fg_grab *g) {
    if (g->f)
        fclose(g->f);
    free(g->image);
    g->f = NULL;
    g->image = NULL;
}
/* Whatever it was doing: all of it back. alive 0: the game is gone, and nothing of it is touched. */
static inline void fg_grab_drop(struct fg_grab *g, const struct fg_grab_io *io, enum fg_grab_why why, int alive) {
    if (alive) {
        fg_grab_key_back(g, io);
        fg_grab_packets_back(g, io);
    }
    g->held = g->words = 0u;
    fg_grab_close(g);
    g->state = FG_GRAB_GAVE_UP;
    g->why = why;
}
/* 32 KiB at a time, as the daemon reads everywhere. Some memory reads "fine" without a byte copied: that is no answer. */
static inline int fg_grab_read(const struct fg_grab_io *io, uint32_t pid, uint64_t at, uint8_t *to, uint32_t len) {
    uint32_t i, k, n, same;
    for (i = 0u; i < len; i += n) {
        n = len - i < 32768u ? len - i : 32768u;
        memset(to + i, 0xa7, 8u);
        memset(to + i + n - 8u, 0xa7, 8u);
        if (io->rd(pid, at + i, to + i, n) != 0)
            return -1;
        for (k = 0u, same = 0u; k < 8u; k++)
            same += to[i + k] == 0xa7u && to[i + n - 1u - k] == 0xa7u;
        if (same == 8u)
            return -1;
    }
    return 0;
}
static inline uint64_t fg_grab_set(const uint32_t *t) { return (((uint64_t)(t[1] & 0xffu) << 32 | t[0]) << 8) & ~0xffffull; }

/* The tiles of the window from our image, before that buffer is written again: two passes after its own. */
static inline void fg_grab_image(struct fg_grab *g, const struct fg_grab_io *io, uint32_t pid) {
    const uint64_t out = fg_grab_set(&g->h.table[16]);
    uint32_t i, now = 0u, t = io->now_us(), us;
    for (i = 0u; g->image && i < FG_GRAB_TILES; i++) {
        uint32_t x = FG_GRAB_X0 / 128u + i % 15u, y = FG_GRAB_Y0 / 128u + i / 15u;
        if (fg_grab_read(io, pid, out + ((uint64_t)(y * 30u + x) << 16), g->image + i * FG_GRAB_TILE, FG_GRAB_TILE) != 0 ||
            io->rd(pid, g->to.ctx_va + offsetof(struct fg_rt_ctx, pending_seq), (uint8_t *)&now, 4u) != 0 || now - g->h.seq >= 2u)
            break;
        g->h.image_ok[i / 32u] |= 1u << i % 32u;
        g->h.image_n++;
        if (io->now_us() - t > FG_GRAB_OUT_US) {
            i++;
            break;
        }
    }
    us = io->now_us() - t;
    if (i)
        g->h.kbs = (uint32_t)((uint64_t)i * 64u * 1000000u / (us ? us : 1u));
}

/* Steps 1 and 2, in one go: at most FG_GRAB_SHOT_US. Leaves the key at ~0 and FG_GRAB_HOLD, or everything as it was and FG_GRAB_GAVE_UP. f: the file,
 * already open for writing. */
static inline uint32_t fg_grab_shoot(struct fg_grab *g, const struct fg_grab_io *io, uint32_t pid, const struct fg_grab_at *to, const struct fg_sh_host *sh, FILE *f) {
    const uint64_t sc = to->fg_buf + FG_SCRATCH_OFF, code = sc + FG_SH_CODE_OFF, ctx = to->ctx_va;
    const uint32_t t0 = io->now_us(), none = ~0u;
    uint32_t w[2][FG_SH_PRE_WORDS], sent = 0u, done = 0u, was, p, i, last = t0, seen, look = t0, have = 0u, marked = 0u, begun, tab[256], td[16];
    struct fg_copy_kit k;
    struct fg_copy cp;
    memset(g, 0, sizeof(*g));
    g->pid = pid;
    g->to = *to;
    g->f = f;
#define FG_GRAB_FAIL(y) do { fg_grab_drop(g, io, FG_GRAB_W_##y, 1); return g->state; } while (0)
#define FG_GRAB_SEQ()  (io->rd(pid, ctx + offsetof(struct fg_rt_ctx, pending_seq), (uint8_t *)&sent, 4u) == 0 && \
                        io->rd(pid, ctx + offsetof(struct fg_rt_ctx, gpu_done_seq), (uint8_t *)&done, 4u) == 0)
    /* Everything has to be exactly what this was made for. */
    if (io->rd(pid, FG_GRAB_PRE(g, 0u, 0u), (uint8_t *)w, sizeof(w)) != 0 || io->rd(pid, to->kit_va, (uint8_t *)&k, sizeof(k)) != 0 ||
        io->rd(pid, sc + FG_COPY_OFF, (uint8_t *)&cp, sizeof(cp)) != 0 || io->rd(pid, sc + FG_VEL_TD_OFF, (uint8_t *)td, sizeof(td)) != 0 || !FG_GRAB_SEQ())
        FG_GRAB_FAIL(READ);
    g->pgm = (uint32_t)((code + sh->off[FG_SH_SRC_PRE]) >> 8);
    for (p = 0u; p < 2u; p++)
        if (!sh->grab || sh->off[FG_SH_SRC_PRE] != sh->grab + FG_SH_GRAB_LEN || w[p][0] != 0xc0027602u || w[p][1] != 0x20cu || w[p][2] != g->pgm ||
            w[p][3] != (uint32_t)((code + sh->off[FG_SH_SRC_PRE]) >> 40) || (code + sh->grab) >> 40 != (code + sh->off[FG_SH_SRC_PRE]) >> 40 ||
            w[p][FG_SH_PRE_UI - 4u] != FG_SH_PRE_UI_HEAD || w[p][39] != 0xc0031502u || w[p][40] != 60u || w[p][41] != FG_SH_GRAB_FROM)
            FG_GRAB_FAIL(PACKETS);
    if (k.key[0] == ~0u || memcmp(k.key, td, sizeof(td)) != 0)
        FG_GRAB_FAIL(PACKETS);
    g->key = k.key[0];
    g->h.vel_w = (((td[2] & 0xfffu) << 2) | (td[1] >> 30)) + 1u;
    g->h.vel_h = ((td[2] >> 14) & 0x3fffu) + 1u;
    g->h.blocks = ((g->h.vel_w + 255u) >> 8) * ((g->h.vel_h + 127u) >> 7);
    if (g->h.blocks > FG_GRAB_BLOCKS)
        FG_GRAB_FAIL(SIZE);
    if ((g->image = (uint8_t *)malloc((size_t)FG_GRAB_TILES * FG_GRAB_TILE)) != NULL)
        memset(g->image, 1, (size_t)FG_GRAB_TILES * FG_GRAB_TILE);      /* now, and not while it is in a hurry */

    /* i counts what has happened: 0 the address is there, wait for a pass that takes it; 1 the rows are there, wait for two passes that did them; 2 the key
     * says no: wait for the last pass with copies of its own. */
    g->words = 1u;
    if (fg_grab_put(g, io, 2u, (uint32_t)((code + sh->grab) >> 8)) != 0)
        FG_GRAB_FAIL(READ);
    was = seen = sent;
    begun = done;
    for (i = 0u; ; io->nap(300u)) {
        const uint32_t now = io->now_us();
        if (now - t0 > FG_GRAB_SHOT_US || now - last > FG_GRAB_SEE_US)
            FG_GRAB_FAIL(PLAY);
        if (now - look >= 24000u && done == sent) {     /* between two passes */
            look = now;
            io->look();
        }
        if (!FG_GRAB_SEQ())
            FG_GRAB_FAIL(READ);
        if (sent != seen) {
            seen = sent;
            last = now;
        }
        if (i == 0u && sent - was >= 2u) {
            g->words = 3u;
            if (fg_grab_put(g, io, 41u, FG_SH_GRAB_FROM + FG_GRAB_ROWS) != 0)
                FG_GRAB_FAIL(READ);
            was = sent;
            i = 1u;
        } else if (i == 1u && done - was >= 3u && done - was < 0x80000000u) {
            if (io->rd(pid, sc + FG_COPY_OFF, (uint8_t *)&cp, sizeof(cp)) != 0)
                FG_GRAB_FAIL(READ);
            marked = cp.end[FG_COPY_MARKED];
            g->held = 1u;
            if (io->wr(pid, to->kit_va + offsetof(struct fg_copy_kit, key), (const uint8_t *)&none, 4u) != 0)
                FG_GRAB_FAIL(READ);
            g->from_us = now;
            begun = done - 1u;                          /* the one that has just ended may be the last */
            i = 2u;
        }
        if (i < 2u || done == begun || done != sent)
            continue;
        begun = done;
        if (io->rd(pid, sc + FG_DESC0_OFF + ((uint64_t)(done & 1u) << FG_SH_DESC_SHIFT), (uint8_t *)tab, sizeof(tab)) != 0 ||
            io->rd(pid, sc + FG_COPY_OFF, (uint8_t *)&cp, sizeof(cp)) != 0)
            FG_GRAB_FAIL(READ);
        if (!(tab[0xccu / 4u] >> 22 & 1u) || !(tab[0xccu / 4u] & 3u)) {     /* the first one without */
            if (have)
                break;
            if (cp.end[FG_COPY_MARKED] != marked)
                FG_GRAB_FAIL(PAIR);
            continue;
        }
        if ((tab[0xccu / 4u] & 3u) == 2u)               /* a fill: the same frame once more */
            continue;
        have = 1u;
        memcpy(g->h.table, tab, sizeof(tab));
        g->h.seq = done;
        g->h.passes++;
        /* Is it the last one? The copy recorded last is done and is the one it read, and the game has recorded a frame without. */
        if (cp.end[FG_COPY_MARKED] != marked && FG_COPY_NUM(fg_copy_last(cp.label)) == (cp.seq & (~0u / FG_COPY_SLOTS)) &&
            fg_grab_set(&tab[24]) == to->fg_buf + FG_COPY_MAIN + (uint64_t)(fg_copy_last(cp.label) & 1u) * FG_COPY_SET) {
            fg_grab_image(g, io, pid);
            break;
        }
    }
    g->h.shot_us = io->now_us() - t0;
    fg_grab_packets_back(g, io);
    /* Do the two sets and that table belong together? */
    if (io->rd(pid, sc + FG_COPY_OFF, (uint8_t *)&cp, sizeof(cp)) != 0)
        FG_GRAB_FAIL(READ);
    g->h.tok[0] = fg_copy_last(cp.label);
    g->h.set = g->h.tok[0] & 1u;
    g->h.tok[1] = cp.label[g->h.set ^ 1u];
    for (p = 0u; p < 2u; p++)
        g->sets[p] = to->fg_buf + FG_COPY_MAIN + (uint64_t)(g->h.set ^ p) * FG_COPY_SET;
    if (g->h.tok[1] != ((g->h.tok[0] - 16u) ^ 1u) || fg_grab_set(&g->h.table[24]) != g->sets[0] || fg_grab_set(&g->h.table[64]) != g->sets[1])
        FG_GRAB_FAIL(PAIR);
#undef FG_GRAB_FAIL
#undef FG_GRAB_SEQ
    {
        static const uint8_t what[FG_GRAB_PARTS] = { FG_GRAB_SCRATCH, FG_GRAB_IMAGE, FG_GRAB_VEL, FG_GRAB_VEL, FG_GRAB_DEPTH, FG_GRAB_DEPTH, FG_GRAB_UI, FG_GRAB_UI,
                                                     FG_GRAB_LINES_A, FG_GRAB_LINES_A, FG_GRAB_LINES_B, FG_GRAB_LINES_B, FG_GRAB_WAYS, FG_GRAB_WAYS };
        uint64_t file = FG_GRAB_HEAD;
        for (i = 0u; i < FG_GRAB_PARTS; i++) {
            struct fg_grab_part *q = &g->h.part[i];
            q->what = what[i];
            q->back = i & 1u && i > 1u;
            q->at = what[i] == FG_GRAB_DEPTH ? FG_COPY_DEPTH : what[i] == FG_GRAB_UI ? FG_GRAB_MASK : what[i] == FG_GRAB_LINES_A ? FG_GRAB_WIN_A :
                    what[i] == FG_GRAB_LINES_B ? FG_GRAB_WIN_B : what[i] == FG_GRAB_WAYS ? FG_GRAB_HINTS : 0u;
            q->len = what[i] == FG_GRAB_SCRATCH ? FG_SH_CODE_OFF : what[i] == FG_GRAB_IMAGE ? (g->image ? FG_GRAB_TILES * FG_GRAB_TILE : 0u) :
                     what[i] == FG_GRAB_VEL ? g->h.blocks * 0x20000u : what[i] == FG_GRAB_DEPTH ? g->h.blocks * 0x10000u : what[i] == FG_GRAB_UI ? 0x100000u :
                     what[i] == FG_GRAB_LINES_A ? FG_GRAB_MASK - FG_GRAB_WIN_A : what[i] == FG_GRAB_LINES_B ? FG_GRAB_HINTS - FG_GRAB_WIN_B : 0x80000u;
            q->file = file;
            file += q->len;
        }
        memcpy(g->h.magic, "VTGRAB1", 8u);
        g->h.head = FG_GRAB_HEAD;
        g->h.size = (uint32_t)file;
        g->h.parts = FG_GRAB_PARTS;
        g->h.out_w = 3840u;
        g->h.out_h = 2160u;
        g->h.x0 = FG_GRAB_X0;
        g->h.y0 = FG_GRAB_Y0;
        g->h.w = FG_GRAB_WIDE;
        g->h.h = FG_GRAB_HIGH;
    }
    if (fseek(f, (long)FG_GRAB_HEAD, SEEK_SET) != 0) {
        fg_grab_drop(g, io, FG_GRAB_W_DISK, 1);
        return g->state;
    }
    return g->state = FG_GRAB_HOLD;
}

/* How much of it is in the file, per cent. */
static inline uint32_t fg_grab_part_done(const struct fg_grab *g) {
    uint64_t got = 0u;
    uint32_t i;
    for (i = 0u; i < g->h.parts; i++)
        got += g->h.part[i].got;
    return g->h.size ? (uint32_t)(got * 100u / g->h.size) : 0u;
}
/* Step 3, a turn of it, and step 4. */
static inline uint32_t fg_grab_turn(struct fg_grab *g, const struct fg_grab_io *io) {
    static uint8_t piece[FG_GRAB_TILE];
    static uint8_t head[FG_GRAB_HEAD];
    const uint32_t t0 = io->now_us(), late = t0 - g->from_us > FG_GRAB_HOLD_MS * 1000u;
    const uint64_t sc = g->to.fg_buf + FG_SCRATCH_OFF;
    uint32_t lab[2] = { 0u, 0u }, key = 0u, t = t0, i;
    if (g->state != FG_GRAB_HOLD)
        return g->state;
    /* Still the same two copies, and still no others? */
    if (io->rd(g->pid, sc + FG_COPY_OFF, (uint8_t *)lab, sizeof(lab)) != 0 || io->rd(g->pid, g->to.kit_va + offsetof(struct fg_copy_kit, key), (uint8_t *)&key, 4u) != 0)
        return fg_grab_drop(g, io, FG_GRAB_W_READ, 1), g->state;
    if (key != ~0u || lab[g->h.set] != g->h.tok[0] || lab[g->h.set ^ 1u] != g->h.tok[1])
        return fg_grab_drop(g, io, FG_GRAB_W_LOST, 1), g->state;
    while (!late && g->at_part < FG_GRAB_PARTS && t - t0 < FG_GRAB_TURN_US) {
        struct fg_grab_part *q = &g->h.part[g->at_part];
        const uint32_t n = q->len - q->got < FG_GRAB_TILE ? q->len - q->got : FG_GRAB_TILE;
        const uint8_t *from = piece;
        if (!n) {
            g->at_part++;
            continue;
        }
        if (q->what == FG_GRAB_IMAGE) {
            from = g->image + q->got;
        } else {
            const uint32_t a = io->now_us();
            if (fg_grab_read(io, g->pid, (q->what == FG_GRAB_SCRATCH ? sc : g->sets[q->back]) + q->at + q->got, piece, n) != 0)
                return fg_grab_drop(g, io, FG_GRAB_W_READ, 1), g->state;
            g->rd_us += io->now_us() - a;
            g->rd_kb += n / 1024u;
        }
        if (fwrite(from, 1u, n, g->f) != n)             /* one part behind the other */
            return fg_grab_drop(g, io, FG_GRAB_W_DISK, 1), g->state;
        q->crc = fg_grab_crc(q->crc, from, n);
        q->got += n;
        t = io->now_us();
    }
    if (!late && g->at_part < FG_GRAB_PARTS)
        return g->state;
    fg_grab_key_back(g, io);                            /* first of all: the copies go on */
    g->h.whole = 1u;
    for (i = 0u; i < FG_GRAB_PARTS; i++)
        g->h.whole &= g->h.part[i].got == g->h.part[i].len;
    if (g->rd_us)
        g->h.kbs = (uint32_t)((uint64_t)g->rd_kb * 1000000u / g->rd_us);
    g->h.hold_ms = (io->now_us() - g->from_us) / 1000u;
    memset(head, 0, sizeof(head));
    memcpy(head, &g->h, sizeof(g->h));
    g->h.crc = fg_grab_crc(0u, head, sizeof(head));
    memcpy(head, &g->h, sizeof(g->h));
    if (fseek(g->f, 0L, SEEK_SET) != 0 || fwrite(head, 1u, sizeof(head), g->f) != sizeof(head) || fflush(g->f) != 0 ||
        ftruncate(fileno(g->f), (off_t)g->h.size) != 0)         /* what is missing at the end: zeros, and the head says so */
        return fg_grab_drop(g, io, FG_GRAB_W_DISK, 1), g->state;
    fg_grab_close(g);
    return g->state = FG_GRAB_DONE;
}

/* ---- for the page and the log ---- */
static const char *const fg_grab_why_name[FG_GRAB_WHYS] = { "", "could not read memory", "the new image is not in the expected state", "internal resolution is above 1260p",
    "no frames are being generated: you must be in-game, not in a menu", "the frame was not complete", "copies resumed too early", "no space left on disk",
    "something changed while saving" };
static inline int fg_grab_text(const struct fg_grab *g, char *buf, size_t cap) {
    return snprintf(buf, cap, "fg_grab: %s%s%s | pass %u, tokens %08x and %08x, vectors %ux%u, %u passes copied the window, %u of %u tiles of our image | %u KB/s, first part %u ms, "
                    "without copies for %u ms | %u of %u bytes%s", g->state == FG_GRAB_DONE ? "done" : g->state == FG_GRAB_HOLD ? "being kept" : g->state == FG_GRAB_GAVE_UP ? "GAVE UP" : "off",
                    g->why ? ": " : "", fg_grab_why_name[g->why], g->h.seq, g->h.tok[0], g->h.tok[1], g->h.vel_w, g->h.vel_h, g->h.passes, g->h.image_n, FG_GRAB_TILES,
                    g->h.kbs, g->h.shot_us / 1000u, g->h.hold_ms, (uint32_t)((uint64_t)g->h.size * fg_grab_part_done(g) / 100u), g->h.size, g->h.whole ? "" : ", not whole");
}
#endif
