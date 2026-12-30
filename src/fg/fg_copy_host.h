/* fg_copy_host.h -- the daemon's half of fg_copy.h: checks the addresses, builds the descriptors, slots and packets, opens
 * one stage after the other and says in the log what happened. Reads and writes the game's memory only through the two
 * callbacks, so all of it runs in the tests. */
#ifndef FG_COPY_HOST_H
#define FG_COPY_HOST_H
#include <stdio.h>
#include <string.h>
#include "fg_copy.h"

typedef int (*fg_copy_rd)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
typedef int (*fg_copy_wr)(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len);

#define FG_COPY_PASSES   2u        /* the upscaler: one pass at the internal resolution, one at the output's */
#define FG_COPY_MAIN     0x04000000u /* our direct memory without the copies */
/* A generation is a pair of slots and an empty pair behind it: the instruction fetch of the GPU runs on past the end of
 * a shader, and must not find a slot there that is written later. */
#define FG_COPY_GEN_SLOTS 4u
#define FG_COPY_GENS     (FG_COPY_SLOTS / FG_COPY_GEN_SLOTS)
#define FG_COPY_HEAP3(stage) ((stage) ? 0x16b00000ull : 0x19b00000ull) /* what the game's third heap keeps of its 475 MiB:
                                    * 363 when the copies are wanted, else 411, as without them */

/* fg_copy.s, gfx1013, wave64 (the test assembles it again and compares) */
static const uint32_t FG_COPY_CODE[20] = {
    0xbe821f00u, 0xf4100201u, 0xfa00007cu, 0xf4100601u, 0xfa0000bcu, 0xd7460000u, 0x04010600u, 0xd7460001u, 0x04050601u,
    0xbf8cc07fu, 0xf0000308u, 0x00020200u, 0xf0000108u, 0x00040400u, 0xbf8c3f70u, 0xf0200308u, 0x00060200u, 0xf0200108u,
    0x00080400u, 0xbf810000u
};

/* Our packets, in the form the game itself uses on this queue: headers without the compute bit, initiator 0x41, and
 * the RELEASE_MEM it uses for its CPU-visible timestamps, here with a 32-bit value (no cache is flushed). */
static const uint32_t FG_COPY_PM4[FG_COPY_WORDS] = {
    0xc0027600u, 0x20cu, 0u, 0u,                    /* COMPUTE_PGM_LO/HI: [2..3] */
    0xc0027600u, 0x212u, 0x402c0001u, 0x00000980u,  /* RSRC1: 8 VGPRs; RSRC2: no user SGPRs, group x y, v0 v1 */
    0xc0017600u, 0x228u, 0u,                        /* RSRC3 */
    0xc0037600u, 0x207u, 8u, 8u, 1u,                /* NUM_THREAD */
    0xc0031500u, 0u, 0u, 1u, 0x41u,                 /* DISPATCH_DIRECT: [17..18] groups */
    0xc0064900u, 0x04000528u, 0x20010000u, 0u, 0u, 0u, 0u, 0u /* RELEASE_MEM: [24..25] label, [26] token */
};

/* Everything for the two sets, from the game's two descriptors (td). 0 = this resolution or format gets no copies.
 * cp_va: struct fg_copy in the game; mem: our FG_COPY_BYTES. */
static inline int fg_copy_build(struct fg_copy_kit *k, const uint32_t td[16], uint64_t cp_va, uint64_t mem, uint32_t gen) {
    uint32_t w = (((td[2] & 0xfffu) << 2) | (td[1] >> 30)) + 1u, h = ((td[2] >> 14) & 0x3fffu) + 1u, i, d;
    if (!gen || gen > FG_COPY_GENS || !mem || (mem & 0xffffu) || (cp_va & 0xffu) || !td[0] || !td[8] ||
        (td[3] >> 28) != 9u || (td[11] >> 28) != 9u ||                          /* both plain 2D images */
        ((td[1] >> 20) & 0x1ffu) != 0x1du || ((td[9] >> 20) & 0x1ffu) != 0x16u || /* RG16F, R32F */
        (td[3] & 0xff000u) || (td[11] & 0xff000u) ||                             /* mip 0 only */
        td[10] != td[2] || (td[9] >> 30) != (td[1] >> 30) ||                     /* the same size */
        w < 640u || h < 360u || ((w + 255u) >> 8) * ((h + 127u) >> 7) > FG_COPY_BLOCKS)
        return 0;
    k->gen = gen;
    k->slot = (gen - 1u) * FG_COPY_GEN_SLOTS;
    memcpy(k->key, td, sizeof(k->key));
    for (i = 0u; i < 2u; i++) {
        uint32_t *o = &k->image[i][FG_COPY_DESC_OFF / 4u];
        uint64_t sh = (cp_va + (FG_COPY_SLOT_OFF - FG_COPY_OFF) + (k->slot + i) * 256u) >> 8;
        memset(k->image[i], 0, sizeof(k->image[i]));
        memcpy(k->image[i], FG_COPY_CODE, sizeof(FG_COPY_CODE));
        memcpy(o, td, 64u);
        /* Ours: same size, 64 KiB blocks without metadata (swizzle 0x1b, what the generated frame uses). Vectors as they
         * are; depth as R16F: 11 significant bits, steps of 0.1 %, against comparisons of 6 % and 22 %. */
        for (d = 0u; d < 2u; d++) {
            uint32_t *t = o + 16 + d * 8u;
            uint64_t at = (mem + (uint64_t)i * FG_COPY_SET + d * FG_COPY_DEPTH) >> 8;
            t[0] = (uint32_t)at;
            t[1] = (uint32_t)(at >> 32) | (td[1] & 0xc0000000u) | (d ? 0x00d00000u : 0x01d00000u);
            t[2] = td[2];
            t[3] = d ? 0x91b00204u : 0x91b0022cu;
            t[5] = 0x00700000u;
        }
        memcpy(k->pm4[i], FG_COPY_PM4, sizeof(FG_COPY_PM4));
        k->pm4[i][2]  = (uint32_t)sh;
        k->pm4[i][3]  = (uint32_t)(sh >> 32);
        k->pm4[i][17] = (w + 7u) >> 3;
        k->pm4[i][18] = (h + 7u) >> 3;
        k->pm4[i][24] = (uint32_t)(cp_va + i * 4u);
        k->pm4[i][25] = (uint32_t)(cp_va >> 32);
        k->pm4[i][26] = k->slot + i;
    }
    return 1;
}

/* Is this the command buffer object we know? Read from outside, while the game may be writing it. */
static inline int fg_copy_cb_ok(const struct fg_agc_cb *b) {
    uint64_t lo = (uint64_t)(uintptr_t)b->bottom, hi = (uint64_t)(uintptr_t)b->top;
    uint64_t up = (uint64_t)(uintptr_t)b->up, down = (uint64_t)(uintptr_t)b->down;
    return (lo >> 20) && !(hi >> 47) && !((lo | hi | up | down) & 3u) && lo <= up && up <= down && down <= hi &&
           hi - lo >= 0x1000u && hi - lo <= 0x10000000u;
}

/* What a few looks into the finished copies found. */
struct fg_copy_seen {
    uint32_t good, bad, bad_row;    /* looks, and the bad ones in a row up to now */
    uint32_t mute;                  /* looks without an answer: replaced meanwhile, or not readable */
    uint32_t moved;                 /* looks with motion vectors that differ from each other */
    uint32_t near16, far16;         /* largest and smallest depth but 0 of the last look, as 16-bit floats */
    uint32_t empty;                 /* per cent without depth (sky) */
    uint32_t alike, alike_of;       /* best look: areas with the depth the game has there. Only told, never decided on */
    uint32_t alike_at, alike_now;   /* that look comes in three parts, one per good look: it is most of the reading */
};

/* ---- another number of passes than usual ----
 * With Focus (L3+R3) the upscaler records 143 words instead of 97 (console, 28 Dec 2026, and ViceFX, native/m3b3/fsr4/tests/
 * pm4_walk_test.cpp): the usual two passes, a barrier, and a third pass at half the size. Behind that one a copy is not safe: the
 * game goes on without a wait, and ViceFX found memory of the upscaler's inputs in other hands there. So the copy goes where it always
 * is, right behind the second pass, and the words behind it move up (fg_copy_record, kit->tail). ViceFX did that with these same
 * words on the console. Before it is allowed the daemon looks at such a recording: does the barrier wait for all that stands before
 * it, does the third pass load every register that our packets change, can its words be moved, and do the images of the first two
 * passes lie apart from vectors and depth? (Those of the third do, by the way: at 1260p four images of the full size, more than 400 MB away.
 * That does not help a copy behind it: what the game sends next is in another block, and no wait for that pass is seen before it.) The game-side code then only takes a recording with as many words behind the second pass. */
#define FG_COPY_REC_PASSES 6u
#define FG_COPY_REC_WORDS  512u
struct fg_copy_rec {                        /* one recording, read from outside, without our packets */
    uint32_t passes, words;
    uint32_t behind;                        /* first word behind the last of the usual passes */
    uint32_t ours;                          /* our packets were there, before the extra passes */
    uint32_t grid[FG_COPY_REC_PASSES][2];   /* groups of each pass */
    uint64_t table[FG_COPY_REC_PASSES];     /* where its descriptors are: user data 2 and 3 */
    uint32_t w[FG_COPY_REC_WORDS];
};
enum fg_copy_mid_is {                       /* what the look at a recording with more passes found */
    FG_COPY_X_NONE = 0,                     /* no answer: not readable, or the game went on meanwhile */
    FG_COPY_X_SHAPE,                        /* it does not begin like the usual one, or has packets we do not know */
    FG_COPY_X_BARRIER,                      /* nothing waits for the second pass, and so for our copy, before the third */
    FG_COPY_X_STATE,                        /* the third pass counts on registers that our packets change */
    FG_COPY_X_TABLES,                       /* the first two do not name vectors and depth: we do not know how to read this */
    FG_COPY_X_LENT,                         /* another image of theirs lies in the memory of the vectors or the depth */
    FG_COPY_X_FREE,                         /* all well: the copy may go between the second and the third */
    FG_COPY_XS
};
static const char *const fg_copy_mid_name[FG_COPY_XS] = {
    "no answer", "it does not begin like the usual two, or has unknown packets: no copies", "nothing waits for the second pass before the third: no copies",
    "the third pass does not load all registers itself: no copies", "vectors and depth not found in the tables of the first two: no copies",
    "the first two passes have an image IN THE MEMORY OF THE VECTORS OR THE DEPTH: no copies", "the copy can go right behind the second pass"
};
struct fg_copy_img { uint64_t lo, hi, mlo, mhi; uint32_t w, h, fmt; };    /* memory of an image and of its compression data */
struct fg_copy_more {
    uint32_t now, words, why;               /* the last recording, and enum fg_copy_mid_is about it */
    uint32_t grid[2][2];                    /* the usual one, once it was seen */
    uint32_t ends;                          /* recordings at the last look */
    uint32_t tail;                          /* words behind the second pass that may move, 0 = no copies in such recordings */
    uint32_t row, row_of;                   /* looks in a row that found it safe, with so many words */
    uint32_t made;                          /* the last recording like that had our packets in it */
    uint32_t near;                          /* counts down the looks since the last recording like that */
    uint32_t shut;                          /* 2 = not again in this game: memory in other hands, or bad copies */
    uint32_t hold;                          /* the bridge: not now, it has no mark on the disk and is not proven */
    uint32_t known;                         /* the bridge: it is proven with this code. Then it is allowed before the first look, */
    uint32_t doubt;                         /*   unless one of this game found something wrong */
    uint32_t said_now, said_words, said_why, news, turns;
    uint32_t imgs, regs;                    /* for the log: images by pass; registers of FG_COPY_REGS the third pass sets, by bits, */
    uint32_t reg_at[2], reg_n, reg_raw[24]; /*   and the list it loads them from */
    struct fg_copy_img own[2], img[16];     /* vectors and depth */
    uint8_t  img_of[16];
};
#define FG_COPY_X_LOOKS     2u              /* half a second apart, before the first copy there */
#define FG_COPY_X_SHUT      2u
#define FG_COPY_X_NEAR      16u             /* looks: trouble so soon behind such a recording is taken for its doing */
#define FG_COPY_TAIL        44u             /* 143 - 99, in all four recordings we have, at 1080p, 1260p and 1440p */
#define FG_COPY_TAIL_MIN    32u             /* a barrier, the registers and a pass are not much shorter than that */
#define FG_COPY_TAIL_MAX    256u

/* The daemon's memory of it, one per game session. */
struct fg_copy_host {
    uint64_t cb;                    /* object that passed the check, 0 = none */
    uint32_t cb_tries, cb_good;     /* looks at an address of the game: bad ones, good ones in a row */
    uint32_t cb_full, cb_wait;      /* command buffer objects seen with a block in them; looks that decided nothing */
    uint64_t thread[8];             /* threads seen recording, and how many */
    uint32_t threads;
    uint32_t room, block, held;     /* words: least room left in a buffer when we looked, its size, kept back by the library */
    uint32_t gen, building;         /* generation in use; copies are off until end[] has moved on from here */
    uint32_t proved, base_ok, base_odd;
    uint32_t state, said;           /* enum below; what the log said last */
    uint32_t td[16];
    uint32_t extra, fits;           /* memory the game got for the copies; 1 = this resolution can be copied, 2 = it cannot */
    uint32_t did;                   /* highest stage that has done something in the game */
    uint32_t live;                  /* the stage for ctrl.pp_flags: 4 only while the copies are known to be good */
    /* Do the recordings end as they should, does the GPU make the copies, do the passes find theirs? Judged about
     * once per second of play, over the counters since "from". */
    struct fg_copy from;
    uint32_t have, kind, sum, idle; /* kind: what is judged, 1 to 3 as the stages; idle: steps without a recording */
    uint32_t well, ill, why, other; /* judgements in a row: good, bad (and as what), another number of passes */
    uint32_t need;                  /* good ones before the copies are used: more after each time they had to be left */
    struct fg_copy_seen seen;
    uint32_t shape_ok, shape_other; /* recordings with the expected number of passes, and with another */
    uint32_t active;                /* copies are made for the descriptors of now: only then may words be moved */
    struct fg_copy_more more;
};
enum fg_copy_state {
    FG_COPY_S_OFF = 0, FG_COPY_S_SEARCH, FG_COPY_S_NO_CB, FG_COPY_S_PROVING, FG_COPY_S_LOOKING, FG_COPY_S_MARKING,
    FG_COPY_S_NO_MEM, FG_COPY_S_BUILDING, FG_COPY_S_NO_FIT, FG_COPY_S_COPYING, FG_COPY_S_USING,
    FG_COPY_S_CHECKING, FG_COPY_S_IDLE, FG_COPY_S_OTHER, FG_COPY_S_ODD, FG_COPY_S_SILENT, FG_COPY_S_UNFOUND, FG_COPY_S_BLANK,
    FG_COPY_S_NO_SLOTS, FG_COPY_S_NONE,
    FG_COPY_S_BAD_NOP, FG_COPY_S_BAD_ORDER,     /* from here on: stopped until the game is restarted */
    FG_COPY_S_COUNT
};
static const char *const fg_copy_state_name[FG_COPY_S_COUNT] = {
    "off", "waiting for the upscaler", "command buffer not recognised, stopped", "checking the recordings",
    "stage 1, looking only", "stage 2, NOP in place", "no memory reserved: close and reopen the game", "building",
    "this resolution gets no copies", "stage 3, copies arrive (not used)", "stage 4, in use",
    "copying, not used until the copies are known to be good", "nothing is being drawn in 3D",
    "another number of passes, no copies now", "the recordings look odd", "THE COPIES DO NOT ARRIVE",
    "THE PASSES DO NOT FIND THEIR COPY", "THE COPIES LOOK EMPTY OR WRONG", "too many different resolutions, no copies for this one",
    "not in this runtime", "STOPPED: sceAgcCbNop did something else", "STOPPED: copies and frames do not match"
};

/* Token of the last copy the GPU finished; the number of a copy in a token; how far b is behind a. */
static inline uint32_t fg_copy_last(const uint32_t label[2]) {
    return label[(int32_t)(label[1] - label[0]) > 0];
}
#define FG_COPY_NUM(tok)      ((tok) / FG_COPY_SLOTS)
#define FG_COPY_BEHIND(a, b)  (((a) - (b)) & (~0u / FG_COPY_SLOTS))

#define FG_COPY_KIT_AT(f) (kit_va + __builtin_offsetof(struct fg_copy_kit, f))

static inline int fg_copy_put32(fg_copy_wr wr, uint32_t pid, uint64_t at, uint32_t now, uint32_t v) {
    return now == v ? 0 : wr(pid, at, (const uint8_t *)&v, 4u);
}

/* The generation for these descriptors: the one whose slots were already made for them, else one that was never
 * written. 0 = none left. What is in the slots tells, so it also holds for a daemon that was started again. */
static inline uint32_t fg_copy_find_gen(fg_copy_rd rd, uint32_t pid, uint64_t cp_va, const uint32_t td[16]) {
    uint32_t g, unused = 0u, w[(FG_COPY_DESC_OFF + 64u) / 4u];
    for (g = 1u; g <= FG_COPY_GENS; g++) {
        memset(w, 0xff, sizeof(w));
        if (rd(pid, cp_va + (FG_COPY_SLOT_OFF - FG_COPY_OFF) + (g - 1u) * FG_COPY_GEN_SLOTS * 256u, (uint8_t *)w, sizeof(w)) != 0)
            return 0u;
        if (memcmp(w, FG_COPY_CODE, sizeof(FG_COPY_CODE)) == 0 && memcmp(&w[FG_COPY_DESC_OFF / 4u], td, 64u) == 0)
            return g;
        if (!unused && !w[0] && !w[FG_COPY_DESC_OFF / 4u])
            unused = g;
    }
    return unused;
}

static inline void fg_copy_judge_reset(struct fg_copy_host *m, uint32_t kind) {
    m->have = m->well = m->ill = m->other = 0u;
    m->kind = kind;
}

/* Judge the last second. Stage 4 is opened and closed here. Returns the state to report instead of "all well", or 0. */
static inline uint32_t fg_copy_judge(struct fg_copy_host *m, const struct fg_copy *c, uint32_t kind, uint32_t stage) {
    uint32_t i, sum = 0u, all = 0u, made, ran, found, none, d[FG_COPY_ENDS];
    for (i = 0u; i < FG_COPY_ENDS; i++)
        sum += c->end[i];
    m->idle = sum == m->sum ? m->idle + 1u : 0u;
    m->sum = sum;
    if (kind != m->kind)
        fg_copy_judge_reset(m, kind);
    if (!m->have || m->idle) {              /* a menu or a loading screen says nothing: begin again behind it */
        m->from = *c;
        m->have = 1u;
    }
    for (i = 0u; i < FG_COPY_ENDS; i++)
        all += d[i] = c->end[i] - m->from.end[i];
    if (all >= 24u) {
        made = d[kind == 1u ? FG_COPY_LOOKED : kind == 2u ? FG_COPY_MARKED : FG_COPY_DONE];
        ran = FG_COPY_BEHIND(FG_COPY_NUM(fg_copy_last(c->label)), FG_COPY_NUM(fg_copy_last(m->from.label)));
        found = c->stat[0] - m->from.stat[0] + (c->stat[1] - m->from.stat[1]);
        none = c->stat[2] - m->from.stat[2];
        i = 0u;
        if (kind > 1u && d[FG_COPY_LOOKED] * 2u > all)
            i = FG_COPY_S_OTHER;
        else if (made * 4u < (kind > 1u ? all - d[FG_COPY_LOOKED] : all) * 3u)     /* left out on purpose (Focus) is no failure */
            i = kind == 1u ? FG_COPY_S_ODD : FG_COPY_S_SILENT;
        else if (kind == 3u && (ran * 4u < made * 3u || ran > made + 8u ||
                                FG_COPY_BEHIND(c->seq, FG_COPY_NUM(fg_copy_last(c->label))) > 4u))
            i = FG_COPY_S_SILENT;
        else if (kind == 3u && none * 10u > found + none)
            i = FG_COPY_S_UNFOUND;
        m->from = *c;
        if (i == FG_COPY_S_OTHER) {
            m->other++;
            m->ill = 0u;
        } else if (i) {
            m->other = m->well = 0u;
            m->ill++;
            m->why = i;
        } else if (kind < 3u || found) {    /* without a single pass there is nothing to say */
            m->other = m->ill = 0u;
            m->well++;
        }
    }
    i = m->ill >= 2u ? m->why : kind == 3u && (m->seen.bad_row >= 4u || (m->seen.mute >= 40u && !m->seen.good)) ? FG_COPY_S_BLANK : 0u;
    if (kind == 3u && stage >= 4u) {
        if (m->live < 4u && !i && !m->idle && !m->other && m->well >= m->need && m->seen.good >= 3u && m->seen.moved && !m->seen.bad_row) {
            m->live = 4u;
        } else if (m->live == 4u && i) {
            m->live = 3u;                   /* back to the game's buffers; and wait longer the next time */
            m->need = m->need * 2u < 60u ? m->need * 2u : 60u;
        }
    }
    return m->idle >= 3u ? FG_COPY_S_IDLE : m->other >= 2u ? FG_COPY_S_OTHER : i;
}

/* Some memory reads "fine" without a byte copied: that must not look like an answer. */
static inline int fg_copy_get(fg_copy_rd rd, uint32_t pid, uint64_t at, void *to, uint32_t len) {
    const uint8_t *p = (const uint8_t *)to;
    uint32_t i;
    memset(to, 0xa7, len);
    if (rd(pid, at, (uint8_t *)to, len) != 0)
        return -1;
    for (i = 0u; i < len; i++)
        if (p[i] != 0xa7u)
            return 0;
    return -1;
}
/* The words of the last recording, without our packets if those are in it. Returns how many, 0 = no answer. */
static inline uint32_t fg_copy_words(fg_copy_rd rd, uint32_t pid, const struct fg_copy *c, uint32_t w[FG_COPY_REC_WORDS], uint32_t *ours) {
    uint64_t lo = (uint64_t)(uintptr_t)c->up0, hi = (uint64_t)(uintptr_t)c->up1;
    uint32_t i, n;
    *ours = 0u;
    if (!lo || hi <= lo || hi - lo > FG_COPY_REC_WORDS * 4u)
        return 0u;
    n = (uint32_t)((hi - lo) / 4u);
    if (rd(pid, lo, (uint8_t *)w, n * 4u) != 0)
        return 0u;
    for (i = 0u; i + FG_COPY_WORDS <= n; i++)       /* by their constants */
        if (w[i] == FG_COPY_PM4[0] && w[i + 1u] == FG_COPY_PM4[1] && memcmp(&w[i + 4u], &FG_COPY_PM4[4], 52u) == 0 &&
            memcmp(&w[i + 19u], &FG_COPY_PM4[19], 20u) == 0) {
            n -= FG_COPY_WORDS;
            memmove(&w[i], &w[i + FG_COPY_WORDS], (n - i) * 4u);
            memset(&w[n], 0, FG_COPY_WORDS * 4u);
            *ours = 1u;
            break;
        }
    return n;
}
/* The last recording. Returns its number of passes if it is whole packets, else 0. */
static inline uint32_t fg_copy_read(fg_copy_rd rd, uint32_t pid, const struct fg_copy *c, struct fg_copy_rec *r) {
    uint32_t i = 0u, n, ud[2] = { 0u, 0u };
    memset(r, 0, sizeof(*r));               /* some memory reads "fine" without a byte copied: not a packet */
    n = fg_copy_words(rd, pid, c, r->w, &r->ours);
    while (i < n) {
        uint32_t h = r->w[i], op = (h >> 8) & 0xffu, len = ((h >> 16) & 0x3fffu) + 2u, j, reg;
        if (h == FG_COPY_NOP1 || (h >> 30) == 2u) {
            i++;
            continue;
        }
        if ((h >> 30) != 3u || len > n - i)
            return 0u;
        for (j = 2u; op == 0x76u && j < len; j++)
            if ((reg = (r->w[i + 1u] & 0xffffu) + j - 2u) - 0x242u <= 1u)
                ud[reg - 0x242u] = r->w[i + j];
        i += len;
        if (op - 0x15u <= 1u) {
            if (r->passes < FG_COPY_REC_PASSES) {
                r->grid[r->passes][0] = op == 0x15u && len == 5u ? r->w[i - 4u] : 0u;
                r->grid[r->passes][1] = op == 0x15u && len == 5u ? r->w[i - 3u] : 0u;
                r->table[r->passes] = (uint64_t)(ud[1] & 0xffffu) << 32 | ud[0];
            }
            if (++r->passes == FG_COPY_PASSES)
                r->behind = i;
        }
    }
    r->words = n;
    return r->passes;
}
/* Number of passes of the last recording if it is whole packets, else 0. */
static inline uint32_t fg_copy_shape(fg_copy_rd rd, uint32_t pid, const struct fg_copy *c) {
    struct fg_copy_rec r;
    return fg_copy_read(rd, pid, c, &r);
}

/* Is this the descriptor of a 2D image (or of several), and where does it lie? Never too small: that would miss an overlap. */
static inline int fg_copy_img_of(const uint32_t t[8], struct fg_copy_img *o) {
    uint32_t type = t[3] >> 28, f = (t[1] >> 20) & 0x1ffu, bpp;
    uint64_t n;
    memset(o, 0, sizeof(*o));
    o->fmt = f;
    o->w = (((t[2] & 0xfffu) << 2) | (t[1] >> 30)) + 1u;
    o->h = ((t[2] >> 14) & 0x3fffu) + 1u;
    o->lo = ((uint64_t)(t[1] & 0xffu) << 32 | t[0]) << 8;
    if (type < 9u || type == 12u || !f || (f > 77u && f < 128u) || f > 190u || o->lo < 0x100000000ull || (o->lo >> 47) ||
        o->w > 8192u || o->h > 8192u)
        return 0;
    bpp = f <= 6u || f == 128u ? 1u : f <= 19u || f == 129u ? 2u : f <= 61u || (f >= 130u && f <= 132u) ? 4u : f <= 71u ? 8u : f <= 77u ? 16u : 4u;
    n = (uint64_t)((o->w + 255u) & ~255u) * ((o->h + 255u) & ~255u) * bpp;
    if (type != 9u)
        n *= (t[4] & 0x1fffu) + 1u;
    if ((t[3] >> 16) & 15u)                 /* smaller versions of it behind it */
        n += n / 2u;
    o->hi = o->lo + n;
    if (t[7]) {
        o->mlo = (uint64_t)t[7] << 16 | (uint64_t)(t[6] >> 24) << 8;
        o->mhi = o->mlo + n / (f == 0x16u ? 64u : 256u);
    }
    return 1;
}
static inline int fg_copy_cross(uint64_t alo, uint64_t ahi, uint64_t blo, uint64_t bhi) { return alo < bhi && blo < ahi; }
static inline int fg_copy_meet(const struct fg_copy_img *a, const struct fg_copy_img *b) {
    return fg_copy_cross(a->lo, a->hi, b->lo, b->hi) || fg_copy_cross(a->lo, a->hi, b->mlo, b->mhi) ||
           fg_copy_cross(a->mlo, a->mhi, b->lo, b->hi) || fg_copy_cross(a->mlo, a->mhi, b->mlo, b->mhi);
}

/* The registers of FG_COPY_PM4, relative to the first one of SET_SH_REG. The third RSRC is only told: ours is 0, and behind the usual
 * second pass the game's next ones have run with that all along. */
static const uint16_t FG_COPY_REGS[8] = { 0x20cu, 0x20du, 0x212u, 0x213u, 0x207u, 0x208u, 0x209u, 0x228u };
#define FG_COPY_REGS_NEED 0x7fu
static inline uint32_t fg_copy_reg_bit(uint32_t reg) {
    uint32_t i;
    for (i = 0u; i < 8u; i++)
        if (FG_COPY_REGS[i] == reg)
            return 1u << i;
    return 0u;
}
/* The words behind the second pass, up to the end. They begin with a RELEASE_MEM at the end of the pipe that writes a value, and before the
 * third pass a WAIT_REG_MEM waits for that very value: so it waits for all that stands before, our copy too. The third pass sets the
 * registers that our packets change: with SET_SH_REG, or from a list in memory of { register, value }. No packet that counts words or
 * leads elsewhere, because they move. */
static inline uint32_t fg_copy_tail(fg_copy_rd rd, uint32_t pid, const struct fg_copy_rec *r, struct fg_copy_more *x) {
    const uint32_t *const w = r->w, n = r->words, first = r->behind;
    uint32_t i, j, waits = 0u, passes = 0u;
    x->regs = x->reg_n = 0u;
    if (n - first < FG_COPY_TAIL_MIN || n - first > FG_COPY_TAIL_MAX)
        return FG_COPY_X_SHAPE;
    for (i = first; i < n; i += ((w[i] >> 16) & 0x3fffu) + 2u) {
        const uint32_t *const p = &w[i], op = (p[0] >> 8) & 0xffu;
        if ((p[0] >> 30) != 3u || p[0] == FG_COPY_NOP1 || (p[0] & 1u) ||     /* bit 0: only if a condition holds */
            (op != 0x15u && op != 0x3cu && op != 0x46u && op != 0x49u && op != 0x58u && op != 0x63u && op != 0x76u && op != 0x79u))
            return FG_COPY_X_SHAPE;
        if (op == 0x15u && !passes++ && (!waits || (x->regs & FG_COPY_REGS_NEED) != FG_COPY_REGS_NEED))
            return waits ? FG_COPY_X_STATE : FG_COPY_X_BARRIER;
        if (passes)
            continue;                       /* what follows was there before, and stands behind the same words as before */
        if (op == 0x3cu && p[0] == 0xc0053c00u && (p[1] & 0x37u) == 0x13u && p[2] == w[first + 3u] && p[3] == w[first + 4u] &&
            p[4] == w[first + 5u] && p[5] == ~0u && w[first] == FG_COPY_TAIL0 && ((w[first + 1u] >> 8) & 15u) == 5u && (w[first + 2u] >> 29) == 1u)
            waits = 1u;
        for (j = 2u; op == 0x76u && j < ((p[0] >> 16) & 0x3fffu) + 2u; j++)
            x->regs |= fg_copy_reg_bit((p[1] & 0xffffu) + j - 2u);
        if (op == 0x63u && p[0] == 0xc0036300u && (p[3] >> 31) && p[4] && p[4] <= 32u) {
            uint32_t list[64];
            if (fg_copy_get(rd, pid, (uint64_t)(p[2] & 0xffffu) << 32 | (p[1] & ~3u), list, p[4] * 8u) != 0)
                return FG_COPY_X_NONE;
            for (j = 0u; j < p[4]; j++)
                x->regs |= fg_copy_reg_bit(list[j * 2u] & 0xffffu);
            x->reg_at[0] = p[1];
            x->reg_at[1] = p[2];
            x->reg_n = p[4] * 2u < 24u ? p[4] * 2u : 24u;
            memcpy(x->reg_raw, list, x->reg_n * 4u);
        }
    }
    return i == n && passes ? FG_COPY_X_FREE : FG_COPY_X_SHAPE;
}

/* May the copy go between the second pass and the next? td: the game's two descriptors. The tables are put into the same block as the
 * words, from its other end downwards, so a table ends at the latest where that of the pass before begins. */
#define FG_COPY_TABLE1 0xe8u                 /* bytes of the first one: what lies behind it begins there, in all five recordings ViceFX has */
static inline uint32_t fg_copy_mid(fg_copy_rd rd, uint32_t pid, const struct fg_copy *c, const struct fg_copy_rec *r, const uint32_t td[16],
                                   struct fg_copy_more *x) {
    struct fg_copy_img *own = x->own, im;
    struct fg_copy_rec again;
    uint32_t w[256], p, i, n, named = 0u, lent = 0u, ans;
    x->imgs = 0u;
    if (!fg_copy_img_of(td, &own[0]) || !fg_copy_img_of(td + 8, &own[1]))
        return FG_COPY_X_NONE;
    /* The first pass has the size of the descriptors. The second has another one with a larger output: the usual one says which */
    if (r->passes <= FG_COPY_PASSES || r->passes > FG_COPY_REC_PASSES || r->grid[0][0] != (own[0].w + 7u) >> 3 || r->grid[0][1] != (own[0].h + 7u) >> 3 ||
        r->grid[1][0] < r->grid[0][0] || r->grid[1][1] < r->grid[0][1] ||
        (memcmp(r->grid[0], x->grid[0], 8u) == 0 && memcmp(r->grid[1], x->grid[1], 8u) != 0))
        return FG_COPY_X_SHAPE;
    ans = fg_copy_tail(rd, pid, r, x);
    for (p = 0u; p < r->passes; p++) {
        uint64_t at = r->table[p], up = p && r->table[p - 1u] > at ? r->table[p - 1u] - at : FG_COPY_TABLE1;
        if ((at & 3u) || at < 0x100000000ull)
            return FG_COPY_X_SHAPE;
        n = up < sizeof(w) ? (uint32_t)up / 4u : 256u;
        if (fg_copy_get(rd, pid, at, w, n * 4u) != 0) {
            if (p >= FG_COPY_PASSES)
                break;                      /* only for the log */
            return FG_COPY_X_NONE;
        }
        for (i = 0u; i < n; ) {
            if (i + 8u > n || !fg_copy_img_of(w + i, &im)) {
                i++;
                continue;
            }
            if (x->imgs < 16u) {
                x->img[x->imgs] = im;
                x->img_of[x->imgs++] = (uint8_t)(p + 1u);
            }
            if (p < FG_COPY_PASSES) {
                named |= (im.lo == own[0].lo) | (uint32_t)(im.lo == own[1].lo) << 1;
                lent |= im.lo != own[0].lo && im.lo != own[1].lo && (fg_copy_meet(&im, &own[0]) || fg_copy_meet(&im, &own[1]));
            }
            i += 8u;
        }
    }
    /* The words are still the same: then the tables, which lie in the same block, were those of this recording. */
    if (fg_copy_read(rd, pid, c, &again) != r->passes || again.words != r->words || memcmp(again.w, r->w, r->words * 4u) != 0)
        return FG_COPY_X_NONE;
    return ans != FG_COPY_X_FREE ? ans : named != 3u ? FG_COPY_X_TABLES : lent ? FG_COPY_X_LENT : ans;
}

/* May words be moved, and how many? One look per step, while copies are being made. The copies are used at once: they are made at the
 * place where the usual ones are, by the same packets, and the judge goes on as always. */
static inline void fg_copy_turn(struct fg_copy_host *m, fg_copy_rd rd, uint32_t pid, const struct fg_copy *c, const uint32_t td[16]) {
    struct fg_copy_more *x = &m->more;
    struct fg_copy_rec r;
    uint32_t i, ends = 0u, n, why = x->why, was = x->tail;
    for (i = 0u; i < FG_COPY_ENDS; i++)
        ends += c->end[i];
    if (x->hold)
        x->tail = x->row = 0u;
    else if (x->known && !x->doubt && !x->tail && x->shut < FG_COPY_X_SHUT)
        x->tail = FG_COPY_TAIL;
    if (ends != x->ends && (n = fg_copy_read(rd, pid, c, &r)) != 0u) {      /* not in a menu */
        x->ends = ends;
        x->now = n;
        x->words = r.words;
        if (n <= FG_COPY_PASSES) {
            if (n == FG_COPY_PASSES)
                memcpy(x->grid, r.grid, sizeof(x->grid));
            x->near -= x->near != 0u;
            why = 0u;
        } else {
            x->near = FG_COPY_X_NEAR;
            x->made = r.ours;
            why = fg_copy_mid(rd, pid, c, &r, td, x);
            if (why == FG_COPY_X_FREE) {
                x->row = x->row_of == r.words - r.behind ? x->row + 1u : 1u;
                x->row_of = r.words - r.behind;
                x->doubt = 0u;
                if (x->row >= FG_COPY_X_LOOKS && !x->hold && x->shut < FG_COPY_X_SHUT)
                    x->tail = x->row_of;
            } else if (why != FG_COPY_X_NONE) {
                x->shut += why == FG_COPY_X_LENT;
                x->doubt = 1u;
                x->row = x->tail = 0u;
            } else {
                why = x->why;               /* no answer says nothing: the words themselves are looked at in the game each time */
            }
        }
        x->why = why;
    }
    if (x->said_now != x->now || x->said_words != x->words || x->said_why != x->why) {
        if (x->said_now || x->now != FG_COPY_PASSES)
            x->news |= 1u;
        x->said_now = x->now;
        x->said_words = x->words;
        x->said_why = x->why;
    }
    if (x->tail != was) {
        x->turns++;
        x->news |= 2u;
    }
}
/* Behind the judge. Trouble during Focus, or right behind it: first the copies between the passes go, for this game. The others show
 * again that they are good, and only if the trouble goes on is it theirs. */
static inline uint32_t fg_copy_turned(struct fg_copy_host *m, uint32_t state) {
    struct fg_copy_more *x = &m->more;
    if (!x->tail || !x->near || (state != FG_COPY_S_SILENT && state != FG_COPY_S_UNFOUND && state != FG_COPY_S_BLANK))
        return state;
    x->shut = FG_COPY_X_SHUT;
    x->tail = 0u;
    x->turns++;
    x->news |= 2u;
    m->have = m->well = m->ill = 0u;
    memset(&m->seen, 0, sizeof(m->seen));
    return FG_COPY_S_OTHER;
}
/* What is new, for the log. line 0: how many passes, and what was found; 1: the images they name; 2: a table, word by word. */
static inline int fg_copy_more_text(const struct fg_copy_host *m, uint32_t line, char *buf, size_t cap) {
    const struct fg_copy_more *x = &m->more;
    uint32_t i;
    int n;
    if (line == 0u) {
        n = snprintf(buf, cap, "fg_copy: the upscaler records %u passes in %u words now%s%s", x->now, x->words, x->now != FG_COPY_PASSES ? ": " : "",
                     x->now != FG_COPY_PASSES ? fg_copy_mid_name[x->why] : "");
        if (n > 0 && (size_t)n < cap && x->tail)
            n += snprintf(buf + n, cap - (size_t)n, " | copies also with more passes, right behind the second one: %u words move", x->tail);
        else if (n > 0 && (size_t)n < cap)
            n += snprintf(buf + n, cap - (size_t)n, " | no copies with more passes%s", x->shut >= FG_COPY_X_SHUT ? ", not any more in this game" : x->hold ? ", not yet" : "");
        if (n > 0 && (size_t)n < cap)
            n += snprintf(buf + n, cap - (size_t)n, ", changed %u times", x->turns);
        return n;
    }
    if (line == 1u) {
        n = snprintf(buf, cap, "fg_copy: vectors 0x%llx, depth 0x%llx | named by pass:", (unsigned long long)x->own[0].lo, (unsigned long long)x->own[1].lo);
        for (i = 0u; i < x->imgs && n > 0 && (size_t)n < cap; i++)
            n += snprintf(buf + n, cap - (size_t)n, " %u:%ux%u/%u@%llx", x->img_of[i], x->img[i].w, x->img[i].h, x->img[i].fmt, (unsigned long long)x->img[i].lo);
        return n;
    }
    n = snprintf(buf, cap, "fg_copy: the third pass sets %02x of our registers, list at 0x%x%08x:", x->regs, x->reg_at[1] & 0xffffu, x->reg_at[0]);
    for (i = 0u; i < x->reg_n && n > 0 && (size_t)n < cap; i++)
        n += snprintf(buf + n, cap - (size_t)n, " %x", x->reg_raw[i]);
    return n;
}

/* It stopped: what lies below the render thread's pointer? A word that leads to a command buffer at +FG_COPY_RCTX_CB is the
 * context, whatever its distance. Only for the log, so that the next build knows. */
static inline int fg_copy_hunt(fg_copy_rd rd, uint32_t pid, uint64_t self, char *buf, size_t cap) {
    uint64_t w[128], own = 0ull;
    struct fg_agc_cb b;
    uint32_t i, set = 0u;
    int n;
    if (!self || (self & 7u) || self < 0x10000ull)
        return snprintf(buf, cap, "fg_copy: thread pointer 0x%llx is no address", (unsigned long long)self);
    if (fg_copy_get(rd, pid, self, &own, 8u) != 0)
        own = 1ull;
    if (fg_copy_get(rd, pid, self - sizeof(w), w, sizeof(w)) != 0)
        return snprintf(buf, cap, "fg_copy: thread 0x%llx, word there 0x%llx, nothing readable below it", (unsigned long long)self,
                        (unsigned long long)own);
    n = snprintf(buf, cap, "fg_copy: thread 0x%llx, word there 0x%llx, below:", (unsigned long long)self, (unsigned long long)own);
    for (i = 1u; i <= 128u && n > 0 && (size_t)n + 48u < cap; i++) {
        uint64_t v = w[128u - i];
        if (v < 0x10000ull || (v >> 47) || (v & 7u))
            continue;
        if (fg_copy_get(rd, pid, v + FG_COPY_RCTX_CB, &b, sizeof(b)) == 0 && fg_copy_cb_ok(&b))
            n += snprintf(buf + n, cap - (size_t)n, " -0x%x=0x%llx COMMAND BUFFER", i * 8u, (unsigned long long)v);
        else if (set++ < 6u)
            n += snprintf(buf + n, cap - (size_t)n, " -0x%x=0x%llx", i * 8u, (unsigned long long)v);
    }
    return n;
}

/* One step, but for the words that may move. */
static inline uint32_t fg_copy_step(struct fg_copy_host *m, fg_copy_rd rd, fg_copy_wr wr, uint32_t pid, uint32_t stage,
                                    uint64_t fg_buf_va, uint64_t kit_va, struct fg_copy *out) {
    uint64_t cp_va = fg_buf_va + FG_SCRATCH_OFF + FG_COPY_OFF, ctx;
    struct fg_copy_kit k, n;
    struct fg_agc_cb b;
    uint32_t td[16], ends, want, gen, used;
    memset(out, 0, sizeof(*out));
    if (m->need < 5u)
        m->need = 5u;
    used = m->live == 4u && stage >= 4u;
    m->live = stage < 3u ? stage : 3u;      /* 4 only by the way that ends in "in use" */
    if (stage && !m->did)
        m->did = 1u;                        /* the game-side code looks from the moment it is asked to */
    if (!fg_buf_va || !kit_va || rd(pid, cp_va, (uint8_t *)out, sizeof(*out)) != 0 ||
        rd(pid, kit_va, (uint8_t *)&k, sizeof(k)) != 0)
        return m->state = FG_COPY_S_OFF;
    if (!k.fn_nop)
        return m->state = stage ? FG_COPY_S_NONE : FG_COPY_S_OFF;
    m->extra = k.extra;
    if (out->stat[1] > out->stat[0] + 240u && m->state != FG_COPY_S_BAD_ORDER)
        m->state = FG_COPY_S_BAD_ORDER;     /* stays for the session */
    if (out->end[FG_COPY_STOP])
        m->state = FG_COPY_S_BAD_NOP;
    if (!stage || m->state >= FG_COPY_S_BAD_NOP || m->state == FG_COPY_S_NO_CB) {
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(open), k.open, 0u);
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, ~0u);
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(key), k.key[0], ~0u);
        m->proved = 0u;
        m->cb = 0ull;
        m->building = 0u;
        m->live = 0u;
        fg_copy_judge_reset(m, 0u);
        if (m->state < FG_COPY_S_BAD_NOP && m->state != FG_COPY_S_NO_CB)
            m->state = FG_COPY_S_OFF;
        return m->state;
    }
    ends = out->end[0] + out->end[1] + out->end[2] + out->end[4] + out->end[5];
    if (!out->self)
        return m->state = FG_COPY_S_SEARCH;
    for (gen = 0u; gen < m->threads && m->thread[gen] != out->self; gen++) {}
    if (gen == m->threads && gen < 8u)
        m->thread[m->threads++] = out->self;
    if (k.open < 2u) {                       /* may the game-side code follow the addresses of the thread that records? */
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, ~0u);
        if (k.open && !(out->cb >> 32))      /* nothing yet, or a thread without a context */
            return m->state = ++m->cb_wait >= FG_COPY_WAIT ? FG_COPY_S_NO_CB : FG_COPY_S_SEARCH;
        if (!k.open ? (out->self & 7u) || out->self < 0x10000ull ||
                          fg_copy_get(rd, pid, out->self - FG_COPY_TLS_RCTX, &ctx, 8u) != 0
                    : (out->cb & 7u) || fg_copy_get(rd, pid, out->cb, &b, sizeof(b)) != 0) {
            m->cb_good = 0u;
            return m->state = ++m->cb_tries >= 40u ? FG_COPY_S_NO_CB : FG_COPY_S_SEARCH;
        }
        /* Between two recordings a thread's object is empty (console, 27 Dec 2026: about 9 looks in 10), so that it can be
         * read is what every look must show; that it is a command buffer, a few of them. */
        m->cb_full += k.open && fg_copy_cb_ok(&b);
        if (++m->cb_good < FG_COPY_GOOD || (k.open && m->cb_full < FG_COPY_FULL))
            return m->state = ++m->cb_wait >= FG_COPY_WAIT ? FG_COPY_S_NO_CB : FG_COPY_S_SEARCH;
        m->cb_good = 0u;
        m->cb_wait = 0u;
        m->cb_full = 0u;
        m->proved = 0u;
        m->base_ok = out->end[FG_COPY_LOOKED];
        m->base_odd = out->end[FG_COPY_ODD];
        if (fg_copy_put32(wr, pid, FG_COPY_KIT_AT(open), k.open, k.open + 1u) != 0 || !k.open)
            return m->state = FG_COPY_S_SEARCH;
        return m->state = FG_COPY_S_PROVING;
    }
    if (out->cb && fg_copy_get(rd, pid, out->cb, &b, sizeof(b)) == 0 && fg_copy_cb_ok(&b)) {
        gen = (uint32_t)(b.down - b.up);
        m->room = !m->cb || gen < m->room ? gen : m->room;
        m->block = (uint32_t)(b.top - b.bottom);
        m->held = b.held;
        m->cb = out->cb;
    }
    if (!m->proved) {
        if (k.passes != ~0u) {               /* a daemon that was started again: check again */
            fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, ~0u);
            m->base_ok = out->end[FG_COPY_LOOKED];
            m->base_odd = out->end[FG_COPY_ODD];
        }
        if (out->end[FG_COPY_ODD] != m->base_odd) {
            m->base_odd = out->end[FG_COPY_ODD];
            m->base_ok = out->end[FG_COPY_LOOKED];
        }
        if (out->end[FG_COPY_LOOKED] - m->base_ok < FG_COPY_PROVE)
            return m->state = FG_COPY_S_PROVING;
        m->proved = 1u;
    }
    if (rd(pid, fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, (uint8_t *)td, sizeof(td)) != 0)
        return m->state;
    m->fits = fg_copy_build(&n, td, cp_va, fg_buf_va + FG_COPY_MAIN, 1u) ? 1u : 2u;
    if (stage < 2u) {
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(key), k.key[0], ~0u);
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, ~0u);
        want = fg_copy_judge(m, out, 1u, stage);
        return m->state = want ? want : FG_COPY_S_LOOKING;
    }
    if (m->did < 2u)
        m->did = 2u;                         /* before the write that opens it */
    if (stage < 3u) {
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(key), k.key[0], ~0u);
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, FG_COPY_PASSES);
        want = fg_copy_judge(m, out, 2u, stage);
        return m->state = want ? want : FG_COPY_S_MARKING;
    }
    if (k.extra != FG_COPY_BYTES) {
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, FG_COPY_PASSES);
        fg_copy_judge(m, out, 2u, 2u);      /* only for m->idle: is the world still drawn, or did the user go to the menu to close the game? */
        return m->state = FG_COPY_S_NO_MEM;
    }
    if (!m->building && k.key[0] != ~0u && memcmp(td, k.key, sizeof(td)) == 0) {
        m->gen = k.gen;
        if (m->did < 3u)
            m->did = 3u;
        if (used)
            m->live = 4u;
        m->active = 1u;
        fg_copy_turn(m, rd, pid, out, td);
        want = fg_copy_turned(m, fg_copy_judge(m, out, 3u, stage));
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, FG_COPY_PASSES);
        if (m->live == 4u)
            m->did = 4u;
        return m->state = want ? want : stage < 4u ? (m->well ? FG_COPY_S_COPYING : FG_COPY_S_CHECKING) :
                          m->live == 4u ? FG_COPY_S_USING : FG_COPY_S_CHECKING;
    }
    fg_copy_put32(wr, pid, FG_COPY_KIT_AT(passes), k.passes, FG_COPY_PASSES);
    fg_copy_judge_reset(m, 0u);
    if (memcmp(td, m->td, sizeof(td)) != 0) {        /* caught in the middle of a change: wait until it stands still */
        memcpy(m->td, td, sizeof(td));
        m->building = 0u;
        return m->state = FG_COPY_S_BUILDING;
    }
    /* Closed for a while, and what it was built for is back: nothing but the first word of the key has changed. */
    if (!m->building && k.key[0] == ~0u && k.gen && k.gen <= FG_COPY_GENS &&
        fg_copy_build(&n, td, cp_va, fg_buf_va + FG_COPY_MAIN, k.gen) && memcmp(&n.key[1], &k.key[1], 60u) == 0 &&
        n.slot == k.slot && memcmp(n.pm4, k.pm4, sizeof(n.pm4)) == 0 && memcmp(n.image, k.image, sizeof(n.image)) == 0) {
        m->gen = k.gen;
        m->did = m->did < 3u ? 3u : m->did;
        wr(pid, FG_COPY_KIT_AT(key), (const uint8_t *)td, 4u);
        return m->state = FG_COPY_S_BUILDING;
    }
    if (!m->building) {
        /* Copies off, and nothing is changed until a whole recording that has seen it is over. */
        if (fg_copy_put32(wr, pid, FG_COPY_KIT_AT(key), k.key[0], ~0u) != 0)
            return m->state = FG_COPY_S_BUILDING;
        m->building = ends + 1u;
        return m->state = FG_COPY_S_BUILDING;
    }
    if (ends + 1u - m->building < 2u)
        return m->state = FG_COPY_S_BUILDING;
    if (m->fits != 1u)
        return m->state = FG_COPY_S_NO_FIT;
    gen = fg_copy_find_gen(rd, pid, cp_va, td);
    if (!gen)
        return m->state = FG_COPY_S_NO_SLOTS;
    n = k;
    if (!fg_copy_build(&n, td, cp_va, fg_buf_va + FG_COPY_MAIN, gen))
        return m->state = FG_COPY_S_NO_FIT;
    m->building = 0u;
    if (gen != m->gen)
        memset(&m->seen, 0, sizeof(m->seen));
    m->gen = gen;
    m->did = m->did < 3u ? 3u : m->did;
    n.key[0] = ~0u;                          /* the first word of the key last */
    if (wr(pid, FG_COPY_KIT_AT(gen), (const uint8_t *)&n.gen, 8u) == 0 &&
        wr(pid, FG_COPY_KIT_AT(key), (const uint8_t *)n.key, (uint32_t)(sizeof(n) - __builtin_offsetof(struct fg_copy_kit, key))) == 0 &&
        rd(pid, kit_va, (uint8_t *)&k, sizeof(k)) == 0 && memcmp(&k, &n, sizeof(k)) == 0)
        wr(pid, FG_COPY_KIT_AT(key), (const uint8_t *)td, 4u);
    return m->state = FG_COPY_S_BUILDING;
}

/* One step, about twice a second. stage: 0..4 from the config; fg_buf_va: our direct memory. Returns the state.
 * *out gets the game's counters. Every write is one the game-side code can meet halfway without harm. */
static inline uint32_t fg_copy_tick(struct fg_copy_host *m, fg_copy_rd rd, fg_copy_wr wr, uint32_t pid, uint32_t stage,
                                    uint64_t fg_buf_va, uint64_t kit_va, struct fg_copy *out) {
    uint32_t s, now = 0u, want;
    m->active = 0u;
    s = fg_copy_step(m, rd, wr, pid, stage, fg_buf_va, kit_va, out);
    want = m->active && stage >= 3u ? m->more.tail : 0u;
    if (kit_va && rd(pid, FG_COPY_KIT_AT(tail), (uint8_t *)&now, 4u) == 0)
        fg_copy_put32(wr, pid, FG_COPY_KIT_AT(tail), now, want);
    return s;
}

/* ---- are the copies a picture of the scene? ---- */
static inline float fg_copy_half(uint32_t h) {
    uint32_t e = (h >> 10) & 31u, f = h & 1023u, i;
    float v = (float)f / 1024.0f + (e ? 1.0f : 0.0f);
    for (i = e ? e : 1u; i < 15u; i++) v *= 0.5f;
    for (; i > 15u; i--) v *= 2.0f;
    return h & 0x8000u ? -v : v;
}
static inline uint64_t fg_copy_base(const uint32_t *t) {
    return (((uint64_t)(t[1] & 0xffu) << 32 | t[0]) << 8) & ~0xffffull;
}
static inline float fg_copy_middle(float *v, uint32_t n) {
    uint32_t i, j;
    for (i = 1u; i < n; i++)
        for (j = i; j && v[j] < v[j - 1u]; j--) {
            float t = v[j];
            v[j] = v[j - 1u];
            v[j - 1u] = t;
        }
    return v[n / 2u];
}
/* The depth of an area of 256x128 texels in our copy (one 64 KiB block) and in the game's buffer (two of them, side by
 * side): inside a block the texels lie in another order, but the middle value of a few dozen is about the same. The game
 * may be drawing the next frame there already, so only the best look means something. */
static inline void fg_copy_alike(fg_copy_rd rd, uint32_t pid, const uint32_t *theirs, const uint32_t *ours, uint32_t w, uint32_t h,
                                 struct fg_copy_seen *s) {
    uint32_t nx = w / 256u, ny = h / 128u, i, j, q, same = 0u, part = s->alike_at;
    s->alike_at = 0u;                   /* one that cannot be read: from the beginning */
    for (i = part; i < 24u; i += 3u) {
        uint32_t b = i * nx * ny / 24u, x = b % nx, y = b / nx;
        uint64_t o = fg_copy_base(ours) + ((uint64_t)(y * ((w + 255u) / 256u) + x) << 16);
        uint64_t g = fg_copy_base(theirs) + ((uint64_t)(y * ((w + 127u) / 128u) + x * 2u) << 16);
        uint16_t a[16];
        float f[8], va[128], vb[64], ma, mb;
        for (j = 0u; j < 8u; j++) {
            uint32_t at = (j * 0x2000u + 0x940u) & 0xffe0u;
            if (fg_copy_get(rd, pid, o + at, a, sizeof(a)) != 0 ||
                fg_copy_get(rd, pid, g + ((uint64_t)(j & 1u) << 16) + at, f, sizeof(f)) != 0)
                return;
            for (q = 0u; q < 16u; q++) va[j * 16u + q] = fg_copy_half(a[q]);
            for (q = 0u; q < 8u; q++) vb[j * 8u + q] = f[q] >= 0.0f && f[q] <= 1.0f ? f[q] : 2.0f;
        }
        ma = fg_copy_middle(va, 128u);
        mb = fg_copy_middle(vb, 64u);
        same += (ma < 1e-4f && mb < 1e-4f) || (ma <= mb * 1.25f && mb <= ma * 1.25f);
    }
    s->alike_now = part ? s->alike_now + same : same;
    s->alike_at = (part + 1u) % 3u;
    if (part == 2u && s->alike_now >= s->alike) {
        s->alike = s->alike_now;
        s->alike_of = 24u;
    }
}

/* One look at the copy the GPU finished last: 1 = plausible, 0 = empty, constant or not numbers, -1 = no answer. */
static inline int fg_copy_look(fg_copy_rd rd, uint32_t pid, const struct fg_copy_kit *k, uint64_t cp_va, struct fg_copy_seen *s) {
    uint32_t lab[2], tok, i, j, q, set, w, h, n = 0u, zero = 0u, wrong = 0u, kinds[2] = { 0u, 0u }, lo = 0xffffu, hi = 0u, now[2];
    uint32_t val[2][16], x[16];
    const uint32_t *t;
    int ok;
    s->mute++;
    if (rd(pid, cp_va, (uint8_t *)lab, sizeof(lab)) != 0)
        return -1;
    tok = fg_copy_last(lab);
    set = tok & 1u;
    if (!tok || (tok & (FG_COPY_SLOTS - 1u)) - k->slot > 1u)
        return -1;
    t = &k->image[set][FG_COPY_DESC_OFF / 4u + 16u];
    w = (((t[2] & 0xfffu) << 2) | (t[1] >> 30)) + 1u;
    h = ((t[2] >> 14) & 0x3fffu) + 1u;
    for (i = 0u; i < 2u; i++) {             /* motion vectors: 32 bits, blocks of 128x128; depth: 16 bits, 256x128 */
        uint64_t bytes = ((uint64_t)((w + (i ? 255u : 127u)) / (i ? 256u : 128u)) * ((h + 127u) / 128u)) << 16;
        for (j = 0u; j < 48u; j++) {
            if (fg_copy_get(rd, pid, fg_copy_base(t + i * 8u) + ((bytes * (2u * j + 1u) / 96u) & ~63ull), x, sizeof(x)) != 0)
                return -1;
            for (q = 0u; q < 32u; q++) {
                uint32_t v = (x[q / 2u] >> (q & 1u ? 16 : 0)) & 0xffffu, u;
                if (i) {
                    n++;
                    zero += !v;
                    if (v > 0x3c00u) {
                        wrong++;            /* negative, above 1 or no number: not a depth */
                    } else if (v) {
                        lo = v < lo ? v : lo;
                        hi = v > hi ? v : hi;
                    }
                } else if ((v & 0x7c00u) == 0x7c00u) {
                    wrong += 4u;
                }
                if (!i)
                    v = x[q / 2u];
                for (u = 0u; u < kinds[i] && val[i][u] != v; u++) { }
                if (u == kinds[i] && u < 16u)
                    val[i][kinds[i]++] = v;
            }
        }
    }
    if (rd(pid, cp_va, (uint8_t *)now, sizeof(now)) != 0 || fg_copy_last(now) != tok)
        return -1;                          /* the next copy is finished: the one after it may be writing this set again */
    s->mute = 0u;
    s->near16 = hi;
    s->far16 = lo;
    s->empty = zero * 100u / n;
    s->moved += kinds[0] >= 8u;
    ok = wrong * 4u <= n && zero * 50u <= n * 49u && kinds[1] >= 8u;
    s->good += ok != 0;
    s->bad += !ok;
    s->bad_row = ok ? 0u : s->bad_row + 1u;
    if (ok && (s->alike < 22u || s->alike_at))  /* it is the picture of the game: known by now */
        fg_copy_alike(rd, pid, &k->image[set][FG_COPY_DESC_OFF / 4u + 8u], t + 8, w, h, s);
    return ok;
}

/* ---- the byte ViceFX sets in the render context when it adds words of its own at this place ---- */
#define FG_COPY_FLAG_BACK 0x4ecull          /* so far before the command buffer object */
struct fg_copy_flag {
    uint32_t looks;
    uint32_t any[3], behind[3];             /* 0, 1, something else: at any time, and right behind a recording */
    uint32_t odd;                           /* the last something else */
    uint32_t miss;                          /* in a row, without a recording */
};
/* At most 6 ms: a look counts when a recording ended meanwhile, or when that did not happen so often in a row. Returns 1 then. */
#define FG_COPY_FLAG_MISS 16u
static inline int fg_copy_flag_look(struct fg_copy_flag *f, fg_copy_rd rd, void (*nap)(uint32_t us), uint32_t pid, uint64_t cp_va, uint64_t cb) {
    uint32_t i, j, e[FG_COPY_ENDS], sum, was = 0u;
    uint8_t v;
    for (i = 0u; i < 20u; i++, nap(300u)) {
        v = 0xeeu;
        if (rd(pid, cp_va + __builtin_offsetof(struct fg_copy, end), (uint8_t *)e, sizeof(e)) != 0 ||
            rd(pid, cb - FG_COPY_FLAG_BACK, &v, 1u) != 0)
            break;
        for (sum = 0u, j = 0u; j < FG_COPY_ENDS; j++)
            sum += e[j];
        if (v > 1u)
            f->odd = v;
        if (i && sum != was) {
            f->behind[v > 1u ? 2 : v]++;
            f->looks++;
            f->miss = 0u;
            return 1;
        }
        f->any[v > 1u ? 2 : v]++;
        was = sum;
    }
    if (++f->miss < FG_COPY_FLAG_MISS)
        return 0;
    f->looks++;
    f->miss = 0u;
    return 1;
}
static inline int fg_copy_flag_text(const struct fg_copy_flag *f, uint32_t stage, char *buf, size_t cap) {
    return snprintf(buf, cap, "fg_copy: byte at cb - 0x4ec (ViceFX sets it to 1 there), stage %u, %u looks | right behind the upscaler: "
                    "0 x%u, 1 x%u, other x%u | at other moments: 0 x%u, 1 x%u, other x%u (last %02x)", stage, f->looks,
                    f->behind[0], f->behind[1], f->behind[2], f->any[0], f->any[1], f->any[2], f->odd);
}

/* One line: what the game-side code counted, and what the looks found. The log cuts lines at 511 bytes. */
static inline int fg_copy_text(const struct fg_copy_host *m, const struct fg_copy *c, char *buf, size_t cap) {
    const struct fg_copy_seen *s = &m->seen;
    int n = snprintf(buf, cap, "fg_copy: %s | recordings: ok %u, odd %u, no room %u, marked %u, copied %u | nop %08x | "
                     "gpu did %u of %u | passes: own copy %u, one newer %u, none %u | cb 0x%llx gen %u, %u threads, last 0x%llx, room %u of %u, held %u, looks %u/%u/%u",
                     fg_copy_state_name[m->state], c->end[FG_COPY_LOOKED], c->end[FG_COPY_ODD], c->end[FG_COPY_NO_ROOM],
                     c->end[FG_COPY_MARKED], c->end[FG_COPY_DONE], c->nop, FG_COPY_NUM(fg_copy_last(c->label)), c->seq,
                     c->stat[0], c->stat[1], c->stat[2], (unsigned long long)c->cb, m->gen, m->threads,
                     (unsigned long long)c->self, m->room, m->block, m->held,
                     m->cb_good, m->cb_full, m->cb_tries);
    if (n > 0 && (size_t)n < cap && s->good + s->bad)
        n += snprintf(buf + n, cap - (size_t)n, " | content: %u good, %u bad, depth %.5f to %.3f, %u%% empty, like the game's in %u of %u",
                      s->good, s->bad, (double)fg_copy_half(s->far16 > 0x3c00u ? 0u : s->far16), (double)fg_copy_half(s->near16),
                      s->empty, s->alike, s->alike_of);
    return n;
}

/* The last recording, packet by packet: "76:20c*2 15 49 ..." opcode, register of a SET_SH_REG and how many. The words
 * stay as they are until the GPU has run them, so read right after up0 changed they are complete. */
static inline int fg_copy_dump(fg_copy_rd rd, uint32_t pid, const struct fg_copy *c, char *buf, size_t cap) {
    struct fg_copy_rec r;
    uint32_t i = 0u, n, passes;
    size_t at = 0;
    if ((uint64_t)(uintptr_t)c->up1 <= (uint64_t)(uintptr_t)c->up0 || (uint64_t)(uintptr_t)c->up1 - (uint64_t)(uintptr_t)c->up0 > FG_COPY_SPAN * 4u)
        return -1;
    passes = fg_copy_read(rd, pid, c, &r);
    n = (uint32_t)(c->up1 - c->up0) - (r.ours ? FG_COPY_WORDS : 0u);
    if (!r.w[0])
        return -1;
    at = (size_t)snprintf(buf, cap, "fg_copy: upscaler recorded %u words at 0x%llx, %u passes, %s packets%s:", n, (unsigned long long)(uintptr_t)c->up0,
                          passes, passes ? "whole" : "NOT whole", r.ours ? ", and our copy behind the second pass" : "");
    while (i < n && i < FG_COPY_REC_WORDS - 4u && at < cap) {
        const uint32_t *w = r.w;
        uint32_t h = w[i], op = (h >> 8) & 0xffu, len = h == FG_COPY_NOP1 || (h >> 30) == 2u ? 1u : ((h >> 16) & 0x3fffu) + 2u;
        if ((h >> 30) < 2u) {
            at += (size_t)snprintf(buf + at, cap - at, " ?%08x", h);
            break;
        }
        if ((op == 0x76u || op == 0x9bu) && len > 2u)
            at += (size_t)snprintf(buf + at, cap - at, " %02x:%x*%u", op, w[i + 1u] & 0xffffu, len - 2u);
        else if (op == 0x15u && len == 5u)
            at += (size_t)snprintf(buf + at, cap - at, " 15:%ux%u/%x", w[i + 1u], w[i + 2u], w[i + 4u]);
        else
            at += (size_t)snprintf(buf + at, cap - at, " %02x", op);
        i += len;
    }
    return (int)at;
}
#endif
