/* fg_shkit_host.h -- the daemon's half of fg_shkit.h: hands the shaders to the game piece by piece, reads them back,
 * and opens and closes the entries. Touches the game only through the two callbacks, so all of it runs in the tests.
 *
 * It writes only into the kit in the data page. Into the GPU memory writes the game alone. */
#ifndef FG_SHKIT_HOST_H
#define FG_SHKIT_HOST_H
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "fg_shkit.h"

typedef int (*fg_sh_rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
typedef int (*fg_sh_wr)(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len);

enum { FG_SH_SRC_INTER = 0, FG_SH_SRC_PRE, FG_SH_SRC_FILL, FG_SH_SRCS };
struct fg_sh_src {
    const uint8_t *code;
    uint32_t len, vgprs;                /* len 0 = not in this version */
    uint32_t pre;                       /* only the fill: 1 = it wants the small pass before it as well (a line PREPASS: 1 in fg_fill.s) */
    uint32_t released;                  /* 1 = finished: a line RELEASED: 1 in its .s file, which the Makefile reads */
};
const struct fg_sh_src *fg_sh_sources(void);    /* fg_host.c: FG_SH_SRCS of them */
/* May they be switched on without anybody asking (fg_image=)? Only when each of the three says so. */
static inline uint32_t fg_sh_released(void) {
    const struct fg_sh_src *s = fg_sh_sources();
    uint32_t i, ok = s != NULL;
    for (i = 0u; ok && i < FG_SH_SRCS; i++)
        ok = s[i].len && s[i].released;
    return ok;
}

/* fg_shaders= in the config: which jobs may go to their own shader. */
#define FG_SH_WANT_HALF   1u
#define FG_SH_WANT_FILL   2u
#define FG_SH_WANT_THIRD  4u            /* the interpolation after a fill, t = 2/3, and both images of a stretched frame */
#define FG_SH_WANT_OURS   8u            /* a first fill compares with the last generated image, never with the real frame before */
#define FG_SH_WANT_NOPRE  16u           /* the interpolation without its pre-pass (the scale of the old vectors is unknown) */
#define FG_SH_WANT_UI     32u           /* not a setting: the small pass makes masks of the game's interface too (vt/fg_ui.h) */
#define FG_SH_WANT_HOW    (FG_SH_WANT_OURS | FG_SH_WANT_NOPRE | FG_SH_WANT_UI)

#define FG_SH_AHEAD       0x3eaaaaabu   /* 1/3: a fill shows N + 1/3, the frame after it is N + 2/3 */
#define FG_SH_PRE_LEN     52u
/* With FG_SH_WANT_UI two words more go to the small pass as user data, and it runs in 60 x 69 groups instead of one. The words are the only
 * thing in the kit that changes while the entries are open, one at a time: the code in the game copies them with the others before every
 * pass and knows nothing about them. The first one is never 0: with 0 every group would do the work of the one (fg_inter_pre.s). */
#define FG_SH_PRE_LEN_UI  54u
#define FG_SH_PRE_UI      29u           /* where the two words are; the packet begins 4 before */
#define FG_SH_PRE_UI_HEAD 0xc0047602u
#define FG_SH_UI_ONE      0x1000000u
/* Bytes of one shader. The limit is ours: branches reach 128 KB, and all of them together must fit between FG_SH_CODE_OFF and _END (80 KB,
 * looked at by fg_sh_lay and by the build). It stays below the 32 KB instruction cache that the two compute units of a pair share: a
 * longer one would throw its own beginning out in every group of a pass. */
#define FG_SH_LONGEST     28672u
_Static_assert(FG_SH_PRE_LEN_UI <= FG_SH_PRE_WORDS, "the packets of the small pass");
#define FG_SH_TRIES       5u            /* copies of one piece that may come back wrong */

/* The capture on demand (fg_grab.s, vt/fg_grab.h): a program of its own right before the small pass, that nobody runs until the daemon puts its
 * address into the packets of the small pass. It goes on into the small pass by itself. len 0 = not in this version. */
const struct fg_sh_src *fg_sh_grab_source(void);        /* fg_host.c */
#define FG_SH_GRAB_LEN    768u          /* the last 256 bytes and more of it are s_code_end */
#define FG_SH_GRAB_FROM   69u           /* its rows of groups: those of the masks come first */

enum fg_sh_state {
    FG_SH_S_OFF = 0, FG_SH_S_NO_KIT, FG_SH_S_NONE, FG_SH_S_LOADING, FG_SH_S_READY, FG_SH_S_FOREIGN, FG_SH_S_BAD
};
static const char *const fg_sh_state_name[] = {
    "off", "this runtime runs only the first shader", "this version has no other shaders", "handing them over", "ready",
    "STOPPED: the game holds those of another version, close and reopen it", "STOPPED: they did not arrive intact"
};

/* The daemon's memory of it, one per game session (all zero at the start). */
struct fg_sh_host {
    uint32_t state, said;               /* enum above; what the log said last */
    uint32_t have, open;                /* FG_SH_WANT_*: in this version; in use now */
    uint32_t size, at, sent, tries;     /* bytes of all of them; of those checked; the piece at "at" was handed over */
    uint32_t off[FG_SH_SRCS];
    uint32_t grab;                      /* where the program of the capture is, 0 = not there */
    /* What the pre-pass of the interpolation left in table 0 (every second pass), looked at once per step: it found the pace
     * of the vectors; it did not, or its write never arrived; it says the copies of N-1 are not of the frame before. */
    uint32_t pace[3], last;             /* last: the pace as it stands there, a float */
    uint32_t ahead;                     /* nothing is wanted yet, but it will be: hand them over all the same, and nothing else */
    uint32_t ui;                        /* the packets with the two words for the interface are in the kit now */
};

/* Where each one goes. 0 = nothing usable. */
static inline uint32_t fg_sh_lay(struct fg_sh_host *m, const struct fg_sh_src *src) {
    uint32_t i, pos = 0u, ok = 0u, all = 0u;
    const struct fg_sh_src *g = fg_sh_grab_source();
    for (i = 0u; i < FG_SH_SRCS; i++)
        all += src[i].len ? src[i].len + 512u : 0u;
    m->grab = 0u;
    for (i = 0u; i < FG_SH_SRCS; i++) {
        uint32_t most = 64u;
        if (!src[i].len)
            continue;
        if ((src[i].len & 3u) || src[i].len > FG_SH_LONGEST || !src[i].vgprs || src[i].vgprs > most) {
            m->have = 0u;
            return 0u;
        }
        ok |= 1u << i;
        /* Before the small pass, or not at all: it may never be what the others have no room for. */
        if (i == FG_SH_SRC_PRE && pos && g && g->len == FG_SH_GRAB_LEN && all + FG_SH_GRAB_LEN + FG_SH_PIECE * 4u <= FG_SH_CODE_END - FG_SH_CODE_OFF) {
            m->grab = pos;
            pos += FG_SH_GRAB_LEN;
        }
        m->off[i] = pos;
        pos = (pos + src[i].len + 256u + 255u) & ~255u;     /* the GPU fetches ahead: something harmless behind it */
    }
    m->size = (pos + FG_SH_PIECE * 4u - 1u) & ~(FG_SH_PIECE * 4u - 1u);
    m->have = (ok & (1u << FG_SH_SRC_INTER) ? FG_SH_WANT_HALF | FG_SH_WANT_THIRD : 0u) |
              (ok & (1u << FG_SH_SRC_FILL) ? FG_SH_WANT_FILL : 0u);
    if (m->size > FG_SH_CODE_END - FG_SH_CODE_OFF)
        m->have = 0u;
    return m->have;
}

/* One piece of the picture in GPU memory: the shaders, s_code_end everywhere else. */
static inline void fg_sh_piece(const struct fg_sh_host *m, const struct fg_sh_src *src, uint32_t at, uint32_t *w) {
    uint32_t i, k;
    for (i = 0u; i < FG_SH_PIECE; i++)
        w[i] = 0xbf9f0000u;
    for (k = 0u; k < FG_SH_SRCS; k++)
        for (i = 0u; i < src[k].len; i += 4u)
            if (m->off[k] + i - at < FG_SH_PIECE * 4u)
                memcpy(&w[(m->off[k] + i - at) / 4u], src[k].code + i, 4u);
    for (i = 0u; m->grab && i < FG_SH_GRAB_LEN; i += 4u)
        if (m->grab + i - at < FG_SH_PIECE * 4u)
            memcpy(&w[(m->grab + i - at) / 4u], fg_sh_grab_source()->code + i, 4u);
}

/* Entries (all closed) and the packets of the pre-pass, as they must be. sc: scratch base. */
static inline void fg_sh_build(const struct fg_sh_host *m, const struct fg_sh_src *src, uint64_t sc, uint32_t how,
                               struct fg_sh_kit *k) {
    uint32_t i, p;
    memset(k->e, 0, sizeof(k->e));
    memset(k->pre, 0, sizeof(k->pre));
    for (i = FG_SH_HALF; i < FG_SH_KINDS; i++) {
        uint32_t s = i == FG_SH_FILL ? FG_SH_SRC_FILL : FG_SH_SRC_INTER;
        if (!src[s].len)
            continue;
        k->e[i].rsrc1  = 0xc02c01c0u | ((src[s].vgprs + 3u) / 4u - 1u);     /* like the first shader, other VGPRs */
        k->e[i].pgm    = (sc + FG_SH_CODE_OFF + m->off[s]) >> 8;
        k->e[i].ahead  = i == FG_SH_FILL ? FG_SH_AHEAD : 0u;
        k->e[i].real   = i == FG_SH_FILL && !(how & FG_SH_WANT_OURS);
        k->e[i].pre_dw = (i != FG_SH_FILL || src[s].pre) && src[FG_SH_SRC_PRE].len && !(how & FG_SH_WANT_NOPRE) ? (how & FG_SH_WANT_UI ? FG_SH_PRE_LEN_UI : FG_SH_PRE_LEN) : 0u;
    }
    if (!src[FG_SH_SRC_PRE].len)
        return;
    for (p = 0u; p < 2u; p++) {
        uint64_t pgm = (sc + FG_SH_CODE_OFF + m->off[FG_SH_SRC_PRE]) >> 8;
        uint64_t desc = sc + FG_DESC0_OFF + ((uint64_t)p << FG_SH_DESC_SHIFT);
        const uint32_t w[FG_SH_PRE_LEN] = {
            0xc0027602u, 0x20cu, (uint32_t)pgm, (uint32_t)(pgm >> 32),                  /* COMPUTE_PGM_LO/HI */
            0xc0027602u, 0x212u, 0xc02c01c0u | ((src[FG_SH_SRC_PRE].vgprs + 3u) / 4u - 1u), 0x984u, /* RSRC1/2 */
            0xc0017602u, 0x228u, 0u,                                                     /* RSRC3 */
            0xc0037602u, 0x207u, 8u, 8u, 1u,                                             /* NUM_THREAD */
            0xc0037602u, 0x215u, 0u, 0xffffffffu, 0xffffffffu,                           /* limits, SE0/1 */
            0xc0027602u, 0x219u, 0xffffffffu, 0xffffffffu,                               /* SE2/3 */
            0xc0027602u, 0x240u, (uint32_t)desc, (uint32_t)(desc >> 32),                 /* USER_DATA: the table */
            0xc0065800u, 0u, 4u, 0u, (uint32_t)(desc >> 8), (uint32_t)(desc >> 40), 0xau, 0x53a0u, /* ACQUIRE_MEM */
            0xc0031502u, 1u, 1u, 1u, 5u,                                                 /* one group */
            0xc0004600u, 0x407u,                                                         /* CS_PARTIAL_FLUSH */
            /* The pass itself begins by dropping the table from the caches: what the pre-pass wrote there has to be in
             * memory before (GL2_WB, the same 1 KiB). Should that not work, the pass finds the 0 of the CPU. */
            0xc0065800u, 0u, 4u, 0u, (uint32_t)(desc >> 8), (uint32_t)(desc >> 40), 0xau, 0x9000u
        };
        if (!(how & FG_SH_WANT_UI)) {
            memcpy(k->pre[p], w, sizeof(w));
            continue;
        }
        memcpy(k->pre[p], w, FG_SH_PRE_UI * 4u);
        memcpy(&k->pre[p][FG_SH_PRE_UI + 2u], &w[FG_SH_PRE_UI], sizeof(w) - FG_SH_PRE_UI * 4u);
        k->pre[p][7] = 0x988u;                          /* four user SGPRs */
        k->pre[p][FG_SH_PRE_UI - 4u] = FG_SH_PRE_UI_HEAD;
        k->pre[p][FG_SH_PRE_UI] = FG_SH_UI_ONE;
        k->pre[p][40] = 60u;                            /* 60 x 68 groups of 8x8 words of 8x4 pixels, and a row for the one that does the rest */
        k->pre[p][41] = 69u;
    }
}

/* The table is written by the CPU (0) and then by the GPU (the answer) before the pass that the flags belong to. */
static inline void fg_sh_look(struct fg_sh_host *m, fg_sh_rd rd, uint32_t pid, uint64_t sc) {
    uint32_t w[15], v;                  /* 0x94..0xcf */
    if (rd(pid, sc + FG_DESC0_OFF + 0x94u, (uint8_t *)w, sizeof(w)) != 0 || !(w[14] >> 22 & 1u) || !(w[14] & 1u))
        return;                         /* a fill, or a pass of the first shader */
    v = w[0] & 0x7fffffffu;             /* the sign says something else */
    m->pace[v == 0u ? 1u : v >= 0x40800000u ? 2u : 0u]++;
    m->last = w[0];
}

#define FG_SH_AT(f) (kit_va + offsetof(struct fg_sh_kit, f))
#define FG_SH_HEAD  ((uint32_t)offsetof(struct fg_sh_kit, piece))

/* One step, about twice a second. want: FG_SH_WANT_*; fg_buf_va: our direct memory; data_va: the data page. */
static inline uint32_t fg_sh_tick(struct fg_sh_host *m, const struct fg_sh_src *src, fg_sh_rd rd, fg_sh_wr wr, uint32_t pid,
                                  uint32_t want, uint64_t fg_buf_va, uint64_t data_va) {
    static struct fg_sh_kit k, good;
    static uint32_t mine[FG_SH_PIECE], theirs[FG_SH_PIECE];
    const uint32_t one = 1u, zero = 0u, open = FG_SH_OPEN;
    uint64_t kit_va = data_va + FG_SH_PAGE_OFF, sc = fg_buf_va + FG_SCRATCH_OFF;
    uint32_t i, is_open = 0u, how = want & FG_SH_WANT_HOW;
    m->open = m->ui = 0u;
    if (!fg_buf_va || !data_va || rd(pid, kit_va, (uint8_t *)&k, FG_SH_HEAD) != 0)
        return m->state = FG_SH_S_OFF;
    if (k.magic != FG_SH_MAGIC)
        return m->state = FG_SH_S_NO_KIT;
    if (!m->size && !fg_sh_lay(m, src))
        return m->state = FG_SH_S_NONE;
    if (!m->have)
        return m->state = FG_SH_S_NONE;
    if (m->state >= FG_SH_S_FOREIGN)
        want = 0u;
    want &= m->have;
    for (i = 1u; i < FG_SH_KINDS; i++) {
        uint32_t bit = i == FG_SH_FILL ? FG_SH_WANT_FILL : i == FG_SH_HALF ? FG_SH_WANT_HALF : FG_SH_WANT_THIRD;
        if (k.e[i].open && !(want & bit)) {
            wr(pid, FG_SH_AT(e) + i * sizeof(k.e[0]), (const uint8_t *)&zero, 4u);
            k.e[i].open = 0u;
        }
        is_open |= k.e[i].open ? bit : 0u;
    }
    m->open = is_open;
    if (m->state >= FG_SH_S_FOREIGN)
        return m->state;
    if (!want && !(m->ahead && m->at < m->size))
        return m->state = FG_SH_S_OFF;
    /* Hand them over. Nothing is read from a place before the game wrote there: the daemon's own mapping has other
     * caching. After a restart of the daemon the pieces are there already and are only compared. */
    while (m->at < m->size) {
        if (k.go)
            return m->state = FG_SH_S_LOADING;
        fg_sh_piece(m, src, m->at, mine);
        if (m->sent || k.opened) {
            if (rd(pid, sc + FG_SH_CODE_OFF + m->at, (uint8_t *)theirs, sizeof(theirs)) != 0)
                return m->state = FG_SH_S_LOADING;
            m->sent = 0u;
            if (memcmp(mine, theirs, sizeof(mine)) == 0) {
                m->at += sizeof(mine);
                m->tries = 0u;
                continue;
            }
            if (k.opened)
                return m->state = FG_SH_S_FOREIGN;      /* it may be running: hands off */
            if (++m->tries >= FG_SH_TRIES)
                return m->state = FG_SH_S_BAD;
        }
        k.off = FG_SH_CODE_OFF + m->at;
        if (wr(pid, FG_SH_AT(piece), (const uint8_t *)mine, sizeof(mine)) != 0 ||
            wr(pid, FG_SH_AT(off), (const uint8_t *)&k.off, 4u) != 0 ||
            wr(pid, FG_SH_AT(go), (const uint8_t *)&one, 4u) != 0)
            return m->state = FG_SH_S_LOADING;
        m->sent = 1u;
        return m->state = FG_SH_S_LOADING;
    }
    if (!want)
        return m->state = FG_SH_S_OFF;
    /* The entries. Whatever stands there is changed only while all are closed, and a tick after they were. */
    good = k;
    fg_sh_build(m, src, sc, how, &good);
    for (i = 0u; i < FG_SH_KINDS; i++)
        good.e[i].open = k.e[i].open;
    for (i = 0u; i < 2u && (how & FG_SH_WANT_UI); i++)  /* the two words are fg_ui.h's */
        memcpy(&k.pre[i][FG_SH_PRE_UI], &good.pre[i][FG_SH_PRE_UI], 8u);
    m->ui = how & FG_SH_WANT_UI ? 1u : 0u;
    if (memcmp(&k, &good, offsetof(struct fg_sh_kit, magic)) != 0) {
        m->ui = 0u;
        if (is_open) {
            for (i = 0u; i < FG_SH_KINDS; i++)
                wr(pid, FG_SH_AT(e) + i * sizeof(k.e[0]), (const uint8_t *)&zero, 4u);
            m->open = 0u;
            return m->state = FG_SH_S_LOADING;
        }
        wr(pid, kit_va, (const uint8_t *)&good, (uint32_t)offsetof(struct fg_sh_kit, magic));
        return m->state = FG_SH_S_LOADING;              /* read back in the next step */
    }
    if (is_open & (FG_SH_WANT_HALF | FG_SH_WANT_THIRD) && k.e[FG_SH_HALF].pre_dw)
        fg_sh_look(m, rd, pid, sc);
    if (!k.opened && (wr(pid, FG_SH_AT(opened), (const uint8_t *)&one, 4u) != 0))
        return m->state = FG_SH_S_LOADING;
    for (i = 1u; i < FG_SH_KINDS; i++) {
        uint32_t bit = i == FG_SH_FILL ? FG_SH_WANT_FILL : i == FG_SH_HALF ? FG_SH_WANT_HALF : FG_SH_WANT_THIRD;
        if ((want & bit) && !k.e[i].open && wr(pid, FG_SH_AT(e) + i * sizeof(k.e[0]), (const uint8_t *)&open, 4u) == 0)
            m->open |= bit;
    }
    return m->state = FG_SH_S_READY;
}

/* One line for the log. */
static inline int fg_sh_text(const struct fg_sh_host *m, char *buf, size_t cap) {
    return snprintf(buf, cap, "fg_shaders: %s | in this version: %s%s%s | %u of %u KiB checked | in use: %s%s%s",
                    fg_sh_state_name[m->state], m->have & FG_SH_WANT_HALF ? "interpolation " : "",
                    m->have & FG_SH_WANT_FILL ? "fill" : "", m->have ? "" : "none", m->at / 1024u, m->size / 1024u,
                    m->open & FG_SH_WANT_HALF ? "interpolation " : "", m->open & FG_SH_WANT_FILL ? "fill " : "",
                    m->open & FG_SH_WANT_THIRD ? "after a fill" : m->open ? "" : "none");
}
#endif
