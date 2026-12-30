/* fg_layer.h -- where is the layer the game draws its whole interface into, and when does it empty it for the next frame?
 * Only the daemon, only reading, a few ms at a time, and after enough looks never again. The first question is asked once more, and then all
 * the time, by fg_ui.h, which uses the answer (fg_layer_walk).
 *
 * The game draws minimap, counters and (perhaps) subtitles into one 3840x2160 RGBA8 image of its own and lays it over the
 * frame last. With that image the generated frames would know what is interface instead of guessing it. Two things have to
 * be known first, and only the console can tell them:
 *
 * 1. WHERE. Behind the upscaler one of the draws names a table of descriptors, and the descriptor of the layer in it is
 *    unlike any other. fg_copy.h writes down where the words of the upscaler end (cp->up1). From there the pieces of
 *    command buffer are followed along their chains, whichever thread recorded them. The command buffer object is not
 *    looked at: several threads take turns, and it is empty between two recordings (console, 27 Dec 2026). A frame is read
 *    once the upscaler of the next one has been recorded, then all of it is linked, and only for a frame more, because the
 *    memory comes round again. The last draws are looked at first; what did not fit goes on in a later frame.
 * 2. WHEN. A clear writes only the compression data of an image, one byte for 256 of it. A few places of it that hold
 *    something are read twice, 1 ms apart, at every moment of the frame, and sorted by the time since our pass began.
 *    Too early is certain when it is seen. Not too early is never certain from here: see fg_layer_verdict.
 *
 * The way to find it is not ours: the search in the draws is by Arctco and the masks by Sword and VibePorter (ps5-mvfg),
 * carried on in ps5-fgng (loader/uiscan.c) and ViceFX (native/m3b3/dcbprobe.inc), all GPL-3.0-or-later. */
#ifndef FG_LAYER_H
#define FG_LAYER_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fg_copy.h"
#include "fg_trace.h"

#define FG_LAYER_META      0x1fe0000u           /* bytes of the image; its compression data follows, */
#define FG_LAYER_META_LEN  0x1fe00u             /*   one byte per 256 */
#define FG_LAYER_SLICE_US  2500u                /* a turn reads the game's words for no longer than this, */
#define FG_LAYER_SLICE_RD  28u                  /*   nor more often */
#define FG_LAYER_PIECES    512u                 /* of command buffer, per look */
#define FG_LAYER_BLOCK     0x4000u              /* words of a piece whose length nobody told: the first */
#define FG_LAYER_WORDS     0x80000u
#define FG_LAYER_NAMES     4096u                /* tables the draws name: the last ones of the frame are kept */
#define FG_LAYER_LISTS     256u
#define FG_LAYER_TARGETS   48u
#define FG_LAYER_WIN       512u                 /* words read at a time */
#define FG_LAYER_WINS      8u
#define FG_LAYER_LOOKS     240u                 /* per game */
#define FG_LAYER_ROUNDS    3u                   /* so often everything is tried before it counts as not there */
#define FG_LAYER_LINES     (FG_LAYER_META_LEN / 64u)
#define FG_LAYER_SURVEYS   8u                   /* whole looks at the compression data to choose the places */
#define FG_LAYER_SPOTS     4u                   /* of 256 bytes */
#define FG_LAYER_GROUPS    64u                  /* of 16 bytes in them */
#define FG_LAYER_LOOK_US   1000u                /* a look at them that takes longer says nothing about a moment */
#define FG_LAYER_BINS      16u                  /* since our pass began: 0 to 8 ms by 1, 8 to 40 ms by 4 */
#define FG_LAYER_PARTS     4u                   /* the looks for the clear come in so many parts, */
#define FG_LAYER_REST_US   45000000u            /*   this far apart: a calm street is not a busy one */
#define FG_LAYER_TRIES     12000u               /* turns with such looks at most */
#define FG_LAYER_NEAR_MS   12u                  /* a change so soon after our pass began is too close to build on */
#define FG_LAYER_RING      64u

struct fg_layer_io {
    int  (*rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
    void (*nap)(uint32_t us);
    uint32_t (*now_us)(void);
};

enum fg_layer_state { FG_LAYER_OFF = 0, FG_LAYER_SEARCH, FG_LAYER_TIMING, FG_LAYER_DONE, FG_LAYER_NOT_FOUND, FG_LAYER_NO_WAY };
static const char *const fg_layer_state_name[] = {
    "off", "looking for the layer of the interface", "layer found, looking for the moment it is cleared", "finished",
    "NOT FOUND, finished", "no answer: not all words and tables of the game could be read, finished"
};
enum fg_layer_why { FG_LAYER_W_CHAIN = 0, FG_LAYER_W_AGAIN, FG_LAYER_W_ODD, FG_LAYER_W_UNREAD, FG_LAYER_W_LIMIT, FG_LAYER_W_OLD, FG_LAYER_WHYS };
static const char *const fg_layer_why_name[FG_LAYER_WHYS] = {
    "end of the chain", "back at a piece already seen", "not a packet", "not readable", "limit reached", "the frame got too old"
};
/* The answer about the moment. Only FG_LAYER_T_EARLY is certain. There is none that says "safe". */
enum fg_layer_when {
    FG_LAYER_T_NONE = 0, FG_LAYER_T_EARLY, FG_LAYER_T_SOMETIMES, FG_LAYER_T_CLOSE, FG_LAYER_T_NOT_SEEN,
    FG_LAYER_T_BLIND, FG_LAYER_T_SLOW, FG_LAYER_T_BARE, FG_LAYER_T_FROZEN, FG_LAYER_T_WHOSE, FG_LAYER_T_MOVES, FG_LAYER_T_FEW, FG_LAYER_T_SHAPE
};
static const char *const fg_layer_when_name[] = {
    "not known yet",
    "TOO EARLY: already empty, half empty or changing while our pass runs",
    "SOMETIMES TOO EARLY: empty or changing while our pass runs in a few looks",
    "TOO CLOSE: not while our pass runs, but less than 12 ms after it began",
    "not seen to change in the first 12 ms of our pass (no proof: the caches of the GPU cannot be seen from here)",
    "no answer: its memory cannot be read from here",
    "no answer: reading it takes too long to name a moment",
    "no answer: there was nothing in it when we looked",
    "no answer: never seen to change at any moment, so an early change would not be seen either",
    "no answer: it does not change early, but no draw was seen to fill it before it is used: it may be that of another frame",
    "no answer: the game uses several layers in turn",
    "no answer: too few looks",
    "no answer: we do not know what it looks like after a clear, so an early one would not be seen either"
};

struct fg_layer_bin { uint16_t n, low, chg; };  /* looks, of them empty or half empty, of them changed within 1 ms */
struct fg_layer_pair {                          /* two looks, 1 ms apart */
    uint32_t t, tb;                             /* daemon's clock */
    int32_t  since, next;                       /* since the pass before began; until the one after it did, 0 = not known yet */
    uint8_t  held[2], chg, known;               /* groups of 16 bytes with something in them; the two were not the same */
};

struct fg_layer {                               /* one per game, all zero at the start */
    const struct fg_layer_io *io;
    uint32_t pid, state, said, said_moved;
    uint32_t t0, slice_rd, later;               /* this turn */
    uint32_t slice_us, reads;                   /* longest turn; reads in all */
    /* the walk through one frame */
    uint32_t phase;                             /* 0 none, 1 follows the chain, 2 reads the tables, 3 who draws into it? */
    uint32_t sum, have_sum, quiet, noted, note_sum;
    uint64_t note_up;
    uint32_t begin_us, end_us, begin_rd;
    uint64_t at, end, piece[FG_LAYER_PIECES];
    uint32_t np, words, nc, nl, nt, i, ns, why, skip;
    uint32_t val[0x2c], set[2];                 /* user data registers of the pixel shader, 0x0c .. 0x2b */
    uint64_t name[FG_LAYER_NAMES], seen[2u * FG_LAYER_NAMES], list[FG_LAYER_LISTS], sub[32];
    uint16_t name_piece[FG_LAYER_NAMES], list_piece[FG_LAYER_LISTS];
    struct { uint32_t base, first; } t[FG_LAYER_TARGETS];
    struct { uint64_t at; uint32_t n, w[FG_LAYER_WIN]; } win[FG_LAYER_WINS];
    uint32_t win_next;
    /* what the looks found */
    uint32_t looks, back, rounds, gaps, broken, cut;            /* back: tables from the end of the frame that were tried */
    uint32_t gone, keep, tired;                                 /* fg_layer_walk: whole looks in a row in which no draw named it; this one never ends;
                                                                 *   everything was tried, now and then is enough */
    uint32_t dead, hole;                                        /* in this round, which can take several looks: tables that could not be */
    uint32_t last_np, last_words, last_nc, last_dead, last_skip, last_why, last_us, last_rd;    /*   read; was anything passed over? */
    uint64_t base;
    uint32_t desc[8], same, moved, missed, closing, hit_piece, hit_np;
    uint32_t fill, drawn, filled, unfilled;     /* a piece that draws into it before it is used, in this look and the last one seen; looks */
                                                /*   in which there was one, and in which there was none */
    /* the clocks */
    uint32_t off, off_new, off_n, off_ok, newest;               /* daemon's clock minus the game's */
    uint32_t done_ix, start[8], starts, every_ix, pass_us, mean_us;
    /* which places hold something */
    uint32_t sv_at, sv_round, sv_bare, sv_used, crowded, picked, spot[FG_LAYER_SPOTS];
    uint8_t  used[FG_LAYER_LINES];
    /* when does it change */
    struct fg_layer_pair ring[FG_LAYER_RING];
    uint32_t again, part, rest, held_at, nr, tries, ok, slow, blind, blind_row, bare, loose, look_us;
    struct fg_layer_bin after[FG_LAYER_BINS], before[4];        /* before: the last 8 ms before the next pass, by 2 */
};

/* ---- reading ---- */
/* Some memory reads "fine" without a byte copied: that is no answer. */
static inline int fg_layer_raw(struct fg_layer *m, uint64_t at, void *to, uint32_t len) {
    const uint8_t *p = (const uint8_t *)to;
    uint32_t i, a = 1u, b = 1u;
    m->reads++;
    memset(to, 0xa7, len);
    if (m->io->rd(m->pid, at, (uint8_t *)to, len) != 0)
        return -1;
    for (i = 0u; i < len && i < 8u; i++) {
        a &= p[i] == 0xa7u;
        b &= p[len - 1u - i] == 0xa7u;
    }
    return a || b ? -1 : 0;
}
/* For the walk: 1 = the turn is over, the same again in the next one. */
static inline int fg_layer_get(struct fg_layer *m, uint64_t at, void *to, uint32_t len) {
    if (m->slice_rd >= FG_LAYER_SLICE_RD || m->io->now_us() - m->t0 >= FG_LAYER_SLICE_US)
        return m->later = 1u, 1;
    m->slice_rd++;
    return (at & 3u) || at < 0x100000u || at >> 47 || (at < 0x801000000ull && at + len > 0x7ff000000ull) ? -1 :    /* there: xom_vma_guard.h */
           fg_layer_raw(m, at, to, len);
}
/* n words at address at, all in one window. 0: later (m->later), or not readable. */
static inline const uint32_t *fg_layer_words(struct fg_layer *m, uint64_t at, uint32_t n) {
    static const uint32_t try_n[3] = { FG_LAYER_WIN, 64u, 0u };
    uint32_t i, k;
    for (i = 0u; i < FG_LAYER_WINS; i++)
        if (at >= m->win[i].at && at + n * 4ull <= m->win[i].at + m->win[i].n * 4ull)
            return &m->win[i].w[(at - m->win[i].at) / 4u];
    for (k = 0u; k < 3u; k++) {                 /* the memory can end before a page that is not there */
        uint32_t len = try_n[k] ? try_n[k] : n, j = m->win_next % FG_LAYER_WINS;
        int r;
        if (len < n)
            continue;
        m->win[j].n = 0u;
        r = fg_layer_get(m, at, m->win[j].w, len * 4u);
        if (r > 0)
            return 0;
        if (r == 0) {
            m->win[j].at = at;
            m->win[j].n = len;
            m->win_next++;
            return m->win[j].w;
        }
    }
    return 0;
}

/* The descriptor of the layer: words 0 and 1 hold the address, word 7 that of the compression data. */
static inline uint64_t fg_layer_is(const uint32_t w[8]) {
    uint64_t base = ((uint64_t)(w[1] & 0xffu) << 32 | w[0]) << 8;
    if ((w[1] & 0xffffff00u) != 0xc3800000u || w[2] != 0x021bc3bfu || w[3] != 0x91b00facu || w[4] || w[5] != 0x00700000u ||
        w[6] != 0x006b0000u)
        return 0u;
    if (base < 0x1000000000ull || base >> 47 || (base & 0xffffu) || w[7] != (uint32_t)((base + FG_LAYER_META) >> 16))
        return 0u;
    return base;
}

/* ---- where ---- */
/* A table of descriptors, or (count) a list of so many registers in memory. Each once. */
static inline void fg_layer_name(struct fg_layer *m, uint64_t p, uint32_t count) {
    uint32_t h, i;
    if ((p & 3u) || (count ? p < 0x100000u : p < 0x1000000000ull || p >= 0x1100000000ull))
        return;                                 /* the game's tables are all there */
    h = (uint32_t)((p >> 2) * 0x9e3779b97f4a7c15ull >> 51) % (2u * FG_LAYER_NAMES);
    for (i = 0u; i < 32u; i++, h = (h + 1u) % (2u * FG_LAYER_NAMES)) {
        if (m->seen[h] == p)
            return;
        if (!m->seen[h]) {
            m->seen[h] = p;
            break;
        }
    }
    m->skip += m->nc >= FG_LAYER_NAMES;         /* the oldest one is lost */
    m->name[m->nc % FG_LAYER_NAMES] = p | (uint64_t)count << 48;
    m->name_piece[m->nc % FG_LAYER_NAMES] = (uint16_t)m->np;
    m->nc++;
}
static inline void fg_layer_color(struct fg_layer *m, uint32_t v, uint32_t piece) {   /* CB_COLORn_BASE, without its high byte */
    uint32_t i;
    for (i = 0u; i < m->nt && m->t[i].base != v; i++) { }
    if (i == FG_LAYER_TARGETS)
        memmove(&m->t[0], &m->t[1], (--i) * sizeof(m->t[0])), m->nt--;
    if (i == m->nt) {
        m->t[i].base = v;
        m->t[i].first = piece;
        m->nt++;
    }
}
static inline int fg_layer_is_color(uint32_t r) { return r >= 0x318u && r < 0x390u && (r - 0x318u) % 15u == 0u; }

/* Follows the chain. 0: goes on in the next turn; 1: it ended, m->why says how. Nothing is taken in before all words of a
 * packet are there, so a packet can be begun again. */
static inline int fg_layer_follow(struct fg_layer *m) {
    for (;;) {
        const uint32_t *w;
        uint32_t h, op, n, len, j, lo = 0x2cu, hi = 0u;
        if (m->at >= m->end)
            return m->why = FG_LAYER_W_CHAIN, 1;
        if (!(w = fg_layer_words(m, m->at, 1u)))
            return m->later ? 0 : (m->why = FG_LAYER_W_UNREAD, 1);
        h = w[0];
        if (h >> 30 == 2u || h == FG_COPY_NOP1) {
            m->at += 4u;
            m->words++;
            continue;
        }
        n = ((h >> 16) & 0x3fffu) + 2u;
        if (h >> 30 != 3u || m->at + n * 4ull > m->end)
            return m->why = FG_LAYER_W_ODD, 1;
        if (m->words + n > FG_LAYER_WORDS)
            return m->why = FG_LAYER_W_LIMIT, 1;
        op = (h >> 8) & 0xffu;
        len = n < 200u ? n : 200u;
        if (((op == 0x76u || op == 0x69u) && n >= 3u) || ((op == 0x63u || op == 0x9fu) && n >= 5u) || ((op == 0x3fu || op == 0x33u) && n >= 4u)) {
            if (!(w = fg_layer_words(m, m->at, len)))
                return m->later ? 0 : (m->why = FG_LAYER_W_UNREAD, 1);
        }
        if (op == 0x76u && n >= 3u) {                                   /* SET_SH_REG */
            for (j = 2u; j < len; j++) {
                uint32_t r = (w[1] & 0xffffu) + j - 2u;
                if (r < 0xcu || r >= 0x2cu)
                    continue;
                m->val[r] = w[j];
                m->set[r >> 5] |= 1u << (r & 31u);
                lo = lo < r ? lo : r;
                hi = r;
            }
            for (j = lo > 0xcu ? lo - 1u : 0xcu; hi && j <= hi && j < 0x2bu; j++)
                if ((m->set[j >> 5] >> (j & 31u) & 1u) && (m->set[(j + 1u) >> 5] >> ((j + 1u) & 31u) & 1u))
                    fg_layer_name(m, (uint64_t)(m->val[j + 1u] & 0xffffu) << 32 | m->val[j], 0u);
        } else if (op == 0x69u && n >= 3u) {                            /* SET_CONTEXT_REG */
            for (j = 2u; j < len; j++)
                if (fg_layer_is_color((w[1] & 0xffffu) + j - 2u))
                    fg_layer_color(m, w[j], m->np);
        } else if ((op == 0x63u || op == 0x9fu) && n >= 5u) {           /* registers of the shaders, of the context, from a list */
            uint64_t from = (uint64_t)(w[2] & 0xffffu) << 32 | (w[1] & ~3u);
            uint32_t count = (w[4] & 0xffffu) < 64u ? (w[4] & 0xffffu) : 64u;
            m->skip += op == 0x63u && (w[4] & 0xffffu) > count;
            if (count && op == 0x63u) {
                fg_layer_name(m, from, count);
            } else if (count) {                                         /* the last ones are kept */
                m->list[m->nl % FG_LAYER_LISTS] = from | (uint64_t)count << 48;
                m->list_piece[m->nl++ % FG_LAYER_LISTS] = (uint16_t)m->np;
            }
        } else if ((op == 0x3fu || op == 0x33u) && n >= 4u && (w[3] >> 20 & 1u)) {    /* INDIRECT_BUFFER that does not come back */
            uint64_t next = (uint64_t)(w[2] & 0xffffu) << 32 | (w[1] & ~3u);
            uint32_t size = w[3] & 0xfffffu;
            m->words += n;
            if (!next || !size)
                return m->why = FG_LAYER_W_CHAIN, 1;
            for (j = 0u; j < m->np; j++)
                if (m->piece[j] == next)
                    return m->why = FG_LAYER_W_AGAIN, 1;
            if (m->np == FG_LAYER_PIECES)
                return m->why = FG_LAYER_W_LIMIT, 1;
            m->piece[m->np++] = next;
            m->at = next;
            m->end = next + size * 4ull;
            continue;
        } else if ((op == 0x3fu || op == 0x33u) && n >= 4u) {           /* one that does: nobody has seen the game use it */
            m->skip++;
        }
        m->at += n * 4ull;
        m->words += n;
    }
}

/* 0: later; 1: not in it; 2: here it is. */
static inline int fg_layer_table(struct fg_layer *m, uint64_t p) {
    uint32_t b[64], i;
    int r = fg_layer_get(m, p, b, sizeof(b));
    if (r > 0)
        return 0;
    m->dead += r < 0;
    for (i = 0u; r == 0 && i + 8u <= 64u; i += 4u)
        if (fg_layer_is(b + i)) {
            memcpy(m->desc, b + i, sizeof(m->desc));
            return 2;
        }
    return 1;
}
/* The tables from the end of the frame backwards. 0: later; 1: all of them tried; 2: here it is. */
static inline int fg_layer_tables(struct fg_layer *m) {
    for (;;) {
        uint32_t w[128], j, k, count;
        uint64_t p;
        int r;
        if (m->ns) {
            if ((r = fg_layer_table(m, m->sub[m->ns - 1u])) == 0)
                return 0;
            m->ns--;
            if (r == 2)
                return 2;
            continue;
        }
        if (!m->i || m->nc - m->i >= FG_LAYER_NAMES)
            return 1;
        p = m->name[(m->i - 1u) % FG_LAYER_NAMES];
        count = (uint32_t)(p >> 48);
        p &= 0xffffffffffffull;
        if (!count) {
            if ((r = fg_layer_table(m, p)) == 0)
                return 0;
            m->i--;
            if (r == 2)
                return 2;
            continue;
        }
        if ((r = fg_layer_get(m, p, w, count * 8u)) > 0)
            return 0;
        m->i--;
        m->dead += r < 0;
        for (j = 0u; r == 0 && j < count; j++)
            for (k = 0u; k < count && m->ns < 32u; k++) {
                uint32_t a = w[j * 2u] & 0xffffu;
                uint64_t q = (uint64_t)(w[k * 2u + 1u] & 0xffffu) << 32 | w[j * 2u + 1u];
                if (a >= 0xcu && a < 0x2bu && (w[k * 2u] & 0xffffu) == a + 1u && !(q & 3u) && q >= 0x1000000000ull && q < 0x1100000000ull)
                    m->sub[m->ns++] = q;
            }
    }
}
/* Does something draw into the layer before the draw that uses it? Only behind it would be for the next frame, or the walk went
 * on past the end of this one. The lists of context registers, from there backwards. 0: later. */
static inline int fg_layer_drawn(struct fg_layer *m) {
    uint32_t w[128], j, k, count;
    int r;
    for (; !m->fill && m->i && m->nl - m->i < FG_LAYER_LISTS; m->i--) {
        k = (m->i - 1u) % FG_LAYER_LISTS;
        if (m->list_piece[k] > m->hit_piece)
            continue;
        count = (uint32_t)(m->list[k] >> 48);
        if ((r = fg_layer_get(m, m->list[k] & 0xffffffffffffull, w, count * 8u)) > 0)
            return 0;
        for (j = 0u; r == 0 && j < count; j++)
            if (fg_layer_is_color(w[j * 2u] & 0xffffu) && w[j * 2u + 1u] == m->desc[0])
                m->fill = m->list_piece[k];
    }
    return 1;
}

static inline void fg_layer_time_reset(struct fg_layer *m) {
    m->sv_at = m->sv_round = m->sv_bare = m->sv_used = m->crowded = m->picked = 0u;
    memset(m->used, 0, sizeof(m->used));
    m->closing = m->nr = m->part = m->tries = m->ok = m->slow = m->blind = m->blind_row = m->bare = m->loose = 0u;
    memset(m->after, 0, sizeof(m->after));
    memset(m->before, 0, sizeof(m->before));
}

/* The look at this frame is over. how: 0 the frame got too old, 1 everything was tried, 2 found. */
static inline void fg_layer_look_over(struct fg_layer *m, int how) {
    uint32_t tried = m->phase >= 2u ? m->nc - m->i : 0u;
    m->looks++;
    m->end_us = m->io->now_us();
    m->last_us = m->end_us - m->begin_us;
    m->last_rd = m->reads - m->begin_rd;
    m->last_np = m->np;
    m->last_words = m->words;
    m->last_nc = m->nc;
    m->last_dead = m->dead;
    m->last_skip = m->skip;
    m->hole |= m->skip != 0u || m->dead != 0u;
    m->last_why = m->phase >= 2u ? m->why : FG_LAYER_W_OLD;
    if (how == 2) {
        uint64_t base = fg_layer_is(m->desc);
        m->missed = m->gone = m->tired = 0u;
        if (base == m->base) {
            m->same++;
        } else {
            m->moved += m->base != 0u;
            m->base = base;
            m->same = 1u;
            m->drawn = m->filled = m->unfilled = 0u;
            fg_layer_time_reset(m);
        }
        m->filled += m->fill != 0u;
        m->unfilled += !m->fill && !m->i;       /* all lists were looked through */
        m->drawn = m->fill ? m->fill : m->drawn;
        m->dead = m->hole = 0u;
        if (m->moved >= 4u || m->closing)       /* closing: the looks for the clear were at the right place to the end */
            m->state = FG_LAYER_DONE;
        else if (m->same >= 2u)
            m->state = FG_LAYER_TIMING;
    } else {
        m->gone += how == 1 && m->why <= FG_LAYER_W_AGAIN && !m->hole;
        if (m->phase < 2u) {                    /* not even the chain: older words are taken from now on */
            m->cut++;
        } else if (how == 1) {                  /* everything, or only what lies before the place where it broke off? Or all but */
            if (!m->base && m->why > FG_LAYER_W_AGAIN)          /* something that could not be read or was passed over: it may be in there */
                m->broken++;
            else if (!m->base)
                *(m->hole ? &m->gaps : &m->rounds) += 1u;
            m->back = m->dead = m->hole = 0u;
        } else {                                /* go on there, a little sooner: frames are not all alike */
            m->back = tried >= m->back + 16u ? tried - 8u : tried;
        }
        if (m->base && ++m->missed >= 12u) {    /* no draw names it any more: from the beginning */
            m->base = 0u;
            fg_layer_time_reset(m);
            m->back = m->rounds = m->gaps = m->dead = m->hole = m->same = m->missed = 0u;
            m->state = FG_LAYER_SEARCH;
        }
        if (m->state == FG_LAYER_SEARCH && m->rounds >= FG_LAYER_ROUNDS)
            m->state = FG_LAYER_NOT_FOUND;
        else if (m->state == FG_LAYER_SEARCH && (m->cut >= 40u || m->broken >= 40u || m->gaps >= 2u * FG_LAYER_ROUNDS || m->looks >= FG_LAYER_LOOKS))
            m->state = FG_LAYER_NO_WAY;
    }
    m->phase = 0u;
    m->noted = 0u;
}

/* One turn of the search. 0 = nothing was to be done. */
static inline int fg_layer_find(struct fg_layer *m, uint64_t cp_va) {
    struct fg_copy c;
    uint32_t i, sum, fresh, pause = m->state != FG_LAYER_TIMING ? 250000u : m->same < 8u || m->missed || m->closing ? 500000u : 5000000u;
    if (m->keep)
        pause = m->tired ? 5000000u : m->same >= 2u && !m->missed ? 1000000u : 250000u;
    int r;
    if (!m->phase && m->looks && (m->io->now_us() - m->end_us < pause || (m->state == FG_LAYER_TIMING && m->looks >= FG_LAYER_LOOKS))) {
        m->have_sum = m->noted = 0u;
        if (m->closing && m->looks >= FG_LAYER_LOOKS)
            m->state = FG_LAYER_NO_WAY;
        return 0;
    }
    if (!m->phase && m->quiet > 200u && m->quiet++ % 16u)      /* a menu: now and then is enough */
        return 0;
    if (fg_layer_get(m, cp_va, &c, sizeof(c)) != 0)
        return 1;
    for (sum = 0u, i = 0u; i < FG_COPY_ENDS; i++)
        sum += c.end[i];                        /* recordings; the note is written before they are counted */
    fresh = m->have_sum && sum != m->sum;
    m->quiet = fresh ? 0u : m->quiet + 1u;
    m->sum = sum;
    m->have_sum = 1u;
    if (!m->phase) {
        struct fg_copy d;
        if (!fresh)
            return 0;
        if (m->noted && sum - m->note_sum == 1u) {              /* the frame noted is complete now */
            m->at = m->piece[0] = m->note_up;
            m->end = m->at + FG_LAYER_BLOCK * 4ull;
            m->np = 1u;
            m->words = m->nc = m->nl = m->nt = m->ns = m->skip = m->set[0] = m->set[1] = m->win_next = 0u;
            memset(m->seen, 0, sizeof(m->seen));
            for (i = 0u; i < FG_LAYER_WINS; i++)
                m->win[i].n = 0u;
            m->begin_us = m->t0;
            m->begin_rd = m->reads;
            m->phase = 1u;
        } else {                                /* the same twice: not caught in the middle */
            m->noted = c.up1 && fg_layer_get(m, cp_va, &d, sizeof(d)) == 0 && d.up1 == c.up1 && memcmp(d.end, c.end, sizeof(d.end)) == 0;
            m->note_sum = sum;
            m->note_up = (uint64_t)(uintptr_t)c.up1;
            return 1;
        }
    }
    /* The chain has to be read within a frame, the tables within two: longer only when that was never enough. */
    if (sum - m->note_sum >= 2u + (m->phase > 1u) + (m->cut >= 5u) + (m->cut >= 15u)) {
        fg_layer_look_over(m, m->phase == 3u ? 2 : 0);
        return 1;
    }
    if (m->phase == 1u) {
        if (!fg_layer_follow(m))
            return 1;
        m->phase = 2u;
        m->i = m->nc > m->back ? m->nc - m->back : (m->back = 0u, m->nc);
    }
    if (m->phase == 2u) {
        uint32_t was = m->back;
        if ((r = fg_layer_tables(m)) == 0)
            return 1;
        if (r == 1) {                           /* begun in the middle: that is not everything */
            fg_layer_look_over(m, was && m->base ? 0 : 1);
            if (m->base)
                m->back = 0u;
            return 1;
        }
        i = m->nc - m->i;                       /* so far from the end: the next looks begin near it */
        m->back = i > 24u ? i - 24u : 0u;
        m->hit_piece = m->name_piece[m->i % FG_LAYER_NAMES];
        m->hit_np = m->np;
        m->fill = 0u;
        for (i = 0u; i < m->nt; i++)
            if (m->t[i].base == m->desc[0] && m->t[i].first <= m->hit_piece)
                m->fill = m->t[i].first;
        m->phase = 3u;
        m->i = m->nl;
    }
    if (fg_layer_drawn(m))
        fg_layer_look_over(m, 2);
    return 1;
}

/* ---- when ---- */
/* The two clocks: every time the game writes down is over when it is read, so the smallest distance ever seen is the
 * difference between them, a read more. And the moments our passes began: the end is written, the length is known. */
static inline int fg_layer_clock(struct fg_layer *m, uint64_t fg_buf_va, uint32_t only60) {
    struct fg_trace_jit x;
    const struct fg_jit *j = &x.j;
    uint32_t now, newest, i, n, pass;
    if (fg_layer_raw(m, fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, &x, sizeof(x)) != 0)
        return 0;
    now = m->io->now_us();
    newest = j->rel_us[j->ix % FG_JIT_RING];
    if ((int32_t)(j->done_us[j->done_ix % FG_JIT_RING] - newest) > 0)
        newest = j->done_us[j->done_ix % FG_JIT_RING];
    for (i = 0u; i < 4u; i++)
        if ((int32_t)(j->slot_sub_us[i] - newest) > 0 && j->slot_sub_us[i] - newest < 1000000u)
            newest = j->slot_sub_us[i];
    if (newest != m->newest && (!m->off_n++ || (int32_t)(now - newest - m->off_new) < 0))
        m->off_new = now - newest;              /* a menu, in which nothing is written down, says nothing */
    m->newest = newest;
    if (m->off_n == 48u) {
        int32_t d = (int32_t)(m->off_new - m->off);
        m->off_n = 0u;
        if (!m->off_ok || d < 0 || d > 20000) { /* larger: one of the clocks stood still (rest mode) */
            if (m->off_ok >= 2u && (d < -400 || d > 0))
                fg_layer_time_reset(m);         /* the moments so far were not what they seemed */
            m->off = m->off_new;
        }
        m->off_ok++;
    }
    m->mean_us = j->mean_us > 15000u && j->mean_us < 60000u ? j->mean_us : 33367u;
    n = j->done_ix - m->done_ix;
    /* pass_us is 7/8 of what it was and 1/8 of the last pass */
    pass = j->every_ix - m->every_ix == 1u && n == 1u ? 8u * j->pass_us - 7u * m->pass_us : j->pass_us;
    pass = pass > 300u && pass < 12000u ? pass : j->pass_us;
    m->pass_us = j->pass_us;
    m->every_ix = j->every_ix;
    m->done_ix = j->done_ix;
    for (n = n > FG_JIT_RING - 1u ? 1u : n; n; n--) {
        uint32_t s = j->done_us[(j->done_ix + 1u - n) % FG_JIT_RING] - (only60 && n == 1u && x.direct == j->every_ix ? 0u : pass);
        if (m->starts && (int32_t)(s - m->start[(m->starts - 1u) % 8u]) < 5000)
            continue;
        m->start[m->starts++ % 8u] = s;
        for (i = 0u; i < FG_LAYER_RING; i++) {  /* the pairs that waited for it */
            struct fg_layer_pair *p = &m->ring[i];
            int32_t to = (int32_t)(s - (p->t - m->off));
            if (p->known != 1u)
                continue;
            if (to > 0) {
                p->next = to;
                p->known = 2u;
            } else {
                p->since = -to;
            }
        }
    }
    return 1;
}

/* Which places hold something at some time: bytes that are not all alike. What a clear leaves is one byte repeated, but which
 * one is not known, and places nobody drew into may get another when the layer is finished. An interface covers a small part of
 * the screen: when more than half of the places hold something, that is a film or a map, or a clear leaves no single byte. */
static inline void fg_layer_survey(struct fg_layer *m) {
    uint8_t b[4096];
    uint32_t i, j, n, best = 0u, ties = 0u;
    int r;
    while (m->sv_at < FG_LAYER_META_LEN) {
        n = FG_LAYER_META_LEN - m->sv_at < sizeof(b) ? FG_LAYER_META_LEN - m->sv_at : (uint32_t)sizeof(b);
        if ((r = fg_layer_get(m, m->base + FG_LAYER_META + m->sv_at, b, n)) > 0)
            return;
        if (r < 0) {
            m->blind++;
            m->blind_row++;
            return;
        }
        m->blind_row = 0u;
        for (i = 0u; i < n; i += 64u) {
            uint32_t any = 0u;
            for (j = i; j < i + 64u; j++) {
                any |= b[j] ^ b[i];
            }
            m->used[(m->sv_at + i) / 64u] += any != 0u;
            m->sv_used += any != 0u;
        }
        m->sv_at += n;
    }
    m->crowded = (m->sv_round && m->crowded) || m->sv_used * 2u > FG_LAYER_LINES;
    m->sv_at = m->sv_used = 0u;
    if (++m->sv_round < FG_LAYER_SURVEYS)
        return;
#define FG_LAYER_SCORE(i) (m->used[(i) * 4u] + m->used[(i) * 4u + 1u] + m->used[(i) * 4u + 2u] + m->used[(i) * 4u + 3u])
    for (i = 0u; i < FG_LAYER_LINES / 4u; i++)
        best = FG_LAYER_SCORE(i) > best ? FG_LAYER_SCORE(i) : best;
    for (i = 0u; i < FG_LAYER_LINES / 4u; i++)
        ties += best >= 4u && FG_LAYER_SCORE(i) * 4u >= best * 3u;
    if (ties < FG_LAYER_SPOTS || m->crowded) {  /* nothing in it, a film perhaps: again after a while, a few times */
        m->sv_round = 0u;
        m->sv_bare++;
        m->rest = m->io->now_us();
        memset(m->used, 0, sizeof(m->used));
        return;
    }
    for (i = 0u, j = 0u, n = 0u; i < FG_LAYER_LINES / 4u && n < FG_LAYER_SPOTS; i++)
        if (FG_LAYER_SCORE(i) * 4u >= best * 3u && j++ == ties * (2u * n + 1u) / (2u * FG_LAYER_SPOTS))
            m->spot[n++] = i * 256u;            /* spread over all that are as good */
#undef FG_LAYER_SCORE
    m->picked = 1u;
    m->sv_bare = 0u;
}

/* One look at the places: groups of 16 bytes that hold something, or -1. */
static inline int fg_layer_glance(struct fg_layer *m, uint32_t *at, uint32_t *hash) {
    uint8_t b[256];
    uint32_t i, j, k, held = 0u, t = m->io->now_us(), took;
    *at = t;
    *hash = 2166136261u;
    for (i = 0u; i < FG_LAYER_SPOTS; i++) {
        if (fg_layer_raw(m, m->base + FG_LAYER_META + m->spot[i], b, sizeof(b)) != 0) {
            m->blind++;
            m->blind_row++;
            return -1;
        }
        for (j = 0u; j < sizeof(b); j += 16u) {
            uint32_t any = 0u;
            for (k = j; k < j + 16u; k++) {
                any |= b[k] ^ b[j];
                *hash = (*hash ^ b[k]) * 16777619u;
            }
            held += any != 0u;
        }
    }
    m->blind_row = 0u;
    took = m->io->now_us() - t;
    m->look_us = took > m->look_us ? took : m->look_us;
    if (took > FG_LAYER_LOOK_US)
        return m->slow++, -1;
    m->ok++;
    return (int)held;
}

static inline uint32_t fg_layer_bin_of(int32_t us) { return us < 8000 ? (uint32_t)us / 1000u : 8u + ((uint32_t)us - 8000u) / 4000u; }
static inline uint32_t fg_layer_own(const struct fg_layer *m) {    /* bins in which our pass runs, with 1 ms more */
    uint32_t n = (m->pass_us + 1999u) / 1000u;
    return n < 3u ? 3u : n < 8u ? n : 8u;
}
static inline void fg_layer_add(struct fg_layer_bin *b, uint32_t low, uint32_t chg) {
    if (b->n < 60000u) {
        b->n++;
        b->low = (uint16_t)(b->low + low);
        b->chg = (uint16_t)(b->chg + chg);
    }
}
/* A pair counts only between others that saw the interface there: without one on the screen, empty is no news. */
static inline void fg_layer_judge(struct fg_layer *m, uint32_t at) {
    const struct fg_layer_pair *p = &m->ring[at % FG_LAYER_RING];
    uint32_t i, top[2] = { 0u, 0u }, low[2];
    int32_t tb = p->since + (int32_t)(p->tb - p->t), left = p->next - (int32_t)(p->tb - p->t);
    if (p->known != 2u || p->since < 0 || p->since + p->next > 60000) {
        m->loose++;
        return;
    }
    for (i = m->nr - FG_LAYER_RING; i != m->nr; i++) {
        const struct fg_layer_pair *q = &m->ring[i % FG_LAYER_RING];
        uint32_t h = q->held[0] > q->held[1] ? q->held[0] : q->held[1], *t = &top[i > at];
        if (i != at && (i > at ? q->t - p->t : p->t - q->t) < 1500000u && h > *t)
            *t = h;
    }
    i = top[0] < top[1] ? top[0] : top[1];
    if (i < 4u) {
        m->bare++;
        return;
    }
    low[0] = p->held[0] * 4u < i * 3u;
    low[1] = p->held[1] * 4u < i * 3u;
    if (p->since < 40000)
        fg_layer_add(&m->after[fg_layer_bin_of(p->since)], low[0], p->chg && left > 0);
    if (left > 0 && tb < 40000)
        fg_layer_add(&m->after[fg_layer_bin_of(tb)], low[1], p->chg);
    else if (left <= 0)
        fg_layer_add(&m->after[fg_layer_bin_of(-left)], low[1], 0u);    /* the next pass began between the two */
    if (left > 0 && left < 8000)
        fg_layer_add(&m->before[left / 2000], low[1], p->chg);
}

/* Enough of these ms for this part? */
static inline uint32_t fg_layer_enough(const struct fg_layer *m, uint32_t bin) {
    return m->after[bin].n >= (m->part + 1u) * (bin < fg_layer_own(m) ? 25u : 10u);
}
static inline void fg_layer_time(struct fg_layer *m) {
    struct fg_layer_pair *p = &m->ring[m->nr % FG_LAYER_RING];
    uint32_t ha = 0u, hb = 0u, tb = 0u, i, best = ~0u, wait = 0u, last;
    int32_t us;
    int a, b;
    if (m->blind_row >= 40u || m->sv_bare >= 6u || (m->slow >= 200u && m->slow > m->ok * 4u)) {
        m->state = FG_LAYER_DONE;
        return;
    }
    if (m->blind_row && m->blind_row % 8u == 0u) {
        m->blind_row++;                         /* not there any more? First let a draw name it again */
        m->missed = 1u;
        return;
    }
    if (m->off_ok < 2u || !m->starts)
        return;
    us = (int32_t)(m->io->now_us() - m->off - m->start[(m->starts - 1u) % 8u]);
    if (us < 0 || us > 60000)                   /* a menu, a loading screen */
        return;
    if (m->bare >= 400u && m->bare > m->ok / 4u && m->again < 4u) {
        m->again++;                             /* the places were chosen while something else was on the screen */
        fg_layer_time_reset(m);
    }
    if ((m->part || m->sv_bare) && m->io->now_us() - m->rest < FG_LAYER_REST_US)
        return;
    m->tries++;
    if (!m->picked) {
        fg_layer_survey(m);
        return;
    }
    for (last = 0u; last < FG_LAYER_BINS && 8000u + last * 4000u < m->mean_us; last++) { }
    last = last + 7u < FG_LAYER_BINS ? last + 7u : FG_LAYER_BINS;       /* bins that a frame of usual length fills */
    for (i = 0u; i < last && fg_layer_enough(m, i); i++) { }
    if (i == last || m->tries >= FG_LAYER_TRIES) {
        m->rest = m->io->now_us();
        m->closing = ++m->part >= FG_LAYER_PARTS || m->tries >= FG_LAYER_TRIES;
        return;
    }
    us = us > (int32_t)m->mean_us ? us - (int32_t)m->mean_us : us;
    for (i = 0u; i <= 1500u; i += 500u) {       /* of the moments that come next, the one we know least about */
        uint32_t k = us + (int32_t)i < 40000 ? fg_layer_bin_of(us + (int32_t)i) : 0u;
        if (us + (int32_t)i < 40000 && !fg_layer_enough(m, k) && m->after[k].n < best) {
            best = m->after[k].n;
            wait = i;
        }
    }
    if (best == ~0u && m->io->now_us() - m->held_at < 300000u)
        return;                                 /* else: is there still an interface on the screen? */
    if (wait)
        m->io->nap(wait);
    memset(p, 0, sizeof(*p));
    a = fg_layer_glance(m, &p->t, &ha);
    if (a < 0)
        return;
    m->io->nap(1000u);
    b = fg_layer_glance(m, &tb, &hb);
    if (b < 0)
        return;
    p->tb = tb;
    p->held[0] = (uint8_t)a;
    p->held[1] = (uint8_t)b;
    p->chg = ha != hb;
    p->since = -1;
    for (i = m->starts > 8u ? m->starts - 8u : 0u; i < m->starts; i++)
        if ((int32_t)(p->t - m->off - m->start[i % 8u]) >= 0)
            p->since = (int32_t)(p->t - m->off - m->start[i % 8u]);
    p->known = 1u;
    m->held_at = a >= 4 || b >= 4 ? p->t : m->held_at;
    m->nr++;
    if (m->nr >= FG_LAYER_RING)
        fg_layer_judge(m, m->nr - FG_LAYER_RING / 2u);
}

/* What can be said. Too early counts as soon as it is seen. The other answer comes at the end only and needs all of this: enough looks at every ms in
 * which our pass runs, not one of them odd, and hardly one in the ms behind it; the change, and the layer empty, seen at other moments, or we could be blind
 * to it; and the frame's own draws seen to fill the layer before it is used, or a whole interface could be the one of the next frame already. And even
 * then it says "not seen". first: ms after the start at which a change is first seen in 1 of 10 looks, ~0 = never. */
static inline uint32_t fg_layer_filled(const struct fg_layer *m) { return m->filled > m->unfilled; }
static inline uint32_t fg_layer_verdict(const struct fg_layer *m, uint32_t *first, struct fg_layer_bin *own) {
    uint32_t i, w = fg_layer_own(m), thin = 0u, all = 0u, moves = 0u, empty = 0u, near = 0u, odd;
    *first = ~0u;
    memset(own, 0, sizeof(*own));
    for (i = 0u; i < FG_LAYER_BINS; i++) {
        const struct fg_layer_bin *b = &m->after[i];
        all += b->n;
        if (*first == ~0u && b->n >= 10u && (b->low + b->chg) * 10u >= b->n)
            *first = i < 8u ? i : 8u + (i - 8u) * 4u;
        if (i < w) {
            own->n = (uint16_t)(own->n + b->n);
            own->low = (uint16_t)(own->low + b->low);
            own->chg = (uint16_t)(own->chg + b->chg);
            thin += b->n < 40u;
        } else {
            moves += b->low + b->chg;
            empty += b->low;
            near += i < 8u + (FG_LAYER_NEAR_MS - 8u) / 4u ? b->low + b->chg : 0u;
            thin += i < 8u + (FG_LAYER_NEAR_MS - 8u) / 4u && b->n < 20u;
        }
    }
    odd = (uint32_t)own->low + own->chg;
    if (m->moved >= 4u)
        return FG_LAYER_T_MOVES;
    if (odd >= 3u && odd * 20u >= own->n)
        return FG_LAYER_T_EARLY;
    if (odd)
        return FG_LAYER_T_SOMETIMES;
    if (near >= 3u)
        return FG_LAYER_T_CLOSE;
    if (m->state < FG_LAYER_DONE)
        return FG_LAYER_T_NONE;
    if (m->blind_row >= 40u || m->blind > m->ok)
        return FG_LAYER_T_BLIND;
    if (m->slow > m->ok)
        return FG_LAYER_T_SLOW;
    if (m->crowded)
        return FG_LAYER_T_SHAPE;
    if (m->sv_bare || m->bare > all)
        return FG_LAYER_T_BARE;
    if (thin || !m->base)
        return FG_LAYER_T_FEW;
    if (moves < 10u)
        return FG_LAYER_T_FROZEN;
    if (empty < 3u)
        return FG_LAYER_T_SHAPE;
    return fg_layer_filled(m) ? FG_LAYER_T_NOT_SEEN : FG_LAYER_T_WHOSE;
}

/* ---- one turn, after every look of fg_measure= (12 ms) ---- */
/* Returns the time it took in us. fg_buf_va: our direct memory in the game, with the notes of fg_copy= in it. */
static inline uint32_t fg_layer_turn(struct fg_layer *m, const struct fg_layer_io *io, uint32_t pid, uint64_t fg_buf_va, uint32_t only60) {
    uint32_t took;
    if (m->state >= FG_LAYER_DONE || !fg_buf_va)
        return 0u;
    m->state = m->state ? m->state : FG_LAYER_SEARCH;
    m->io = io;
    m->pid = pid;
    m->t0 = io->now_us();
    m->slice_rd = m->later = 0u;
    if (!fg_layer_find(m, fg_buf_va + FG_SCRATCH_OFF + FG_COPY_OFF) && m->state == FG_LAYER_TIMING && !m->missed && !m->closing &&
        !((m->part || m->sv_bare) && m->t0 - m->rest < FG_LAYER_REST_US - 3000000u) && fg_layer_clock(m, fg_buf_va, only60))
        fg_layer_time(m);
    took = io->now_us() - m->t0;
    m->slice_us = took > m->slice_us ? took : m->slice_us;
    return took;
}
/* For fg_ui.h: only where, once a second as long as the game runs, and from the beginning when it was lost. */
static inline void fg_layer_walk(struct fg_layer *m, const struct fg_layer_io *io, uint32_t pid, uint64_t fg_buf_va) {
    if (!m->state || m->state >= FG_LAYER_DONE) {
        m->tired = m->state >= FG_LAYER_DONE;
        m->state = FG_LAYER_SEARCH;
        m->rounds = m->gaps = m->broken = m->cut = 0u;
    }
    m->looks = m->looks >= FG_LAYER_LOOKS / 2u ? 1u : m->looks;
    m->keep = 1u;
    m->io = io;
    m->pid = pid;
    m->t0 = io->now_us();
    m->slice_rd = m->later = 0u;
    fg_layer_find(m, fg_buf_va + FG_SCRATCH_OFF + FG_COPY_OFF);
}
/* fg_measure= or fg_copy= was switched off, or the game was gone for a while: a walk that was begun is worth nothing. */
static inline void fg_layer_pause(struct fg_layer *m) {
    m->phase = m->noted = m->have_sum = 0u;
}

/* ---- the log: at most 511 bytes a line ---- */
static inline int fg_layer_text(const struct fg_layer *m, char *buf, size_t cap) {
    int n = snprintf(buf, cap, "fg_layer: %s", fg_layer_state_name[m->state]);
    if (n > 0 && (size_t)n < cap && m->base)
        n += snprintf(buf + n, cap - (size_t)n, " | at 0x%llx, named by a draw in piece %u of %u behind the upscaler, %s", (unsigned long long)m->base,
                      m->hit_piece, m->hit_np, fg_layer_filled(m) ? "filled by draws before that" : "NOT seen to be filled by a draw before that");
    if (n > 0 && (size_t)n < cap && m->base)
        n += snprintf(buf + n, cap - (size_t)n, " (in %u of %u looks, piece %u)", m->filled, m->filled + m->unfilled, m->drawn);
    if (n > 0 && (size_t)n < cap)
        n += snprintf(buf + n, cap - (size_t)n, " | same place in %u looks, moved %u times | %u looks, all tried %u times, with gaps %u, broken off %u, too slow %u "
                      "| last: %u pieces, %u words, %u tables, %u unreadable, %u passed over, ended: %s, %u reads in %u ms, longest turn %u.%u ms",
                      m->same, m->moved, m->looks, m->rounds, m->gaps, m->broken, m->cut, m->last_np, m->last_words, m->last_nc, m->last_dead, m->last_skip,
                      fg_layer_why_name[m->last_why], m->last_rd, m->last_us / 1000u,
                      m->slice_us / 1000u, m->slice_us / 100u % 10u);
    return n;
}
static inline int fg_layer_when_text(const struct fg_layer *m, char *buf, size_t cap) {
    struct fg_layer_bin own;
    uint32_t first, v = fg_layer_verdict(m, &first, &own);
    int n = snprintf(buf, cap, "fg_layer, cleared when? %s | while our pass runs (%u ms from its start): %u looks, empty in %u, changing in %u | ",
                     fg_layer_when_name[v], fg_layer_own(m), own.n, own.low, own.chg);
    if (n > 0 && (size_t)n < cap)
        n += first == ~0u ? snprintf(buf + n, cap - (size_t)n, "no change seen at any moment")
                          : snprintf(buf + n, cap - (size_t)n, "first change seen %u ms after its start", first);
    if (n > 0 && (size_t)n < cap)
        n += snprintf(buf + n, cap - (size_t)n, " | looks %u, too slow %u, unreadable %u, no interface %u, no pass near %u, longest %u us", m->ok, m->slow,
                      m->blind, m->bare, m->loose, m->look_us);
    return n;
}
/* The numbers behind it: from which ms, empty+changing/looks. */
static inline int fg_layer_bins_text(const struct fg_layer *m, char *buf, size_t cap) {
    uint32_t i;
    int n = snprintf(buf, cap, "fg_layer, ms after our pass began: empty+changing/looks:");
    for (i = 0u; i < FG_LAYER_BINS && n > 0 && (size_t)n < cap; i++)
        n += snprintf(buf + n, cap - (size_t)n, " %u:%u+%u/%u", i < 8u ? i : 8u + (i - 8u) * 4u, m->after[i].low, m->after[i].chg, m->after[i].n);
    for (i = 4u; i-- && n > 0 && (size_t)n < cap; )
        n += snprintf(buf + n, cap - (size_t)n, "%s -%u:%u+%u/%u", i == 3u ? " | before the next one:" : "", (i + 1u) * 2u, m->before[i].low,
                      m->before[i].chg, m->before[i].n);
    return n;
}
/* For /api/status. */
static inline int fg_layer_json(const struct fg_layer *m, char *buf, size_t cap) {
    struct fg_layer_bin own;
    uint32_t first, v = fg_layer_verdict(m, &first, &own);
    return snprintf(buf, cap, "{\"state\":%u,\"what\":\"%s\",\"at\":\"0x%llx\",\"same\":%u,\"moved\":%u,\"filled\":%u,\"looks\":%u,\"tried\":%u,"
                    "\"pieces\":%u,\"tables\":%u,\"when\":%u,\"when_text\":\"%s\",\"first_ms\":%d,\"in_pass\":[%u,%u,%u],"
                    "\"slow\":%u,\"unreadable\":%u,\"turn_us\":%u}", m->state, fg_layer_state_name[m->state], (unsigned long long)m->base,
                    m->same, m->moved, fg_layer_filled(m), m->looks, m->rounds, m->last_np, m->last_nc, v, fg_layer_when_name[v],
                    first == ~0u ? -1 : (int)first, own.n, own.low, own.chg, m->slow, m->blind, m->slice_us);
}
#endif
