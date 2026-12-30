/* fg_copy.h -- a private copy of the motion vectors and depth of every frame.
 *
 * The game keeps ONE buffer of each and starts to overwrite them before the interpolation pass has read them.
 * They are certainly intact only while the game's own upscaler reads them, so the copy is made there: right behind
 * the commands the upscaler recorded, on the same command buffer, by one tiny compute dispatch of ours.
 *
 * What is known about that place (ViceFX, native/m3b3, inserts whole compute chains there in this game):
 *  - the upscaler records into the command buffer of its thread's context: [[fs:0] - 0x28] + 0x12610 (in 01.003.001
 *    at least four threads take turns, each with its own: seen on the console, 27 Dec 2026), a
 *    { bottom, top, up, down, ... } struct. "up" is the write cursor, NOT the first word;
 *  - words are copied INTO the buffer. An INDIRECT_BUFFER to memory of the title faults the GPU;
 *  - the next pass of the game may keep COMPUTE_USER_DATA_0/1, so no user data is written at all (fg_copy.s);
 *  - every pass of the game loads PGM, RSRC1/2/3 and NUM_THREAD itself: only those are written here;
 *  - ViceFX also sets a byte of that context, at 0x12124, "state changed outside", which the game sets around the commands of
 *    PSSR. We do not: in the three recordings of this game's command buffer 16 of 18 passes set the registers above
 *    themselves, and the other two load ten registers from memory (packet 0x63), as many as the rest set, so very
 *    probably the same ones. The place of that byte is not confirmed for this version. The daemon logs what is in it;
 *  - with "Focus" (L3+R3) the upscaler records the usual two passes, a barrier and a third pass (143 words, not 97), and
 *    behind that one the game does not wait before it gives the memory of the inputs away. There the copy goes where it is
 *    in the usual mode: right behind the second pass. The game's words behind it move up by ours, so the barrier waits for
 *    the copy too. ViceFX does the same in this game ("focus-mid", fsr4_f4_pm4.h; no crash, clean picture). 60 Hz build
 *    only, and only behind a look of the daemon at such a recording (fg_copy_mid): kit->tail. Any other number of passes
 *    gets no copy.
 *
 * Built in stages (config key fg_copy, ctrl.pp_flags bits 29-31), each harmless if the one before was wrong:
 *   1 look: find the buffer and check that it holds whole packets. Nothing is written.
 *   2 mark: reserve the words with the game's own sceAgcCbNop and leave them as a NOP.
 *   3 copy: fill them in. The interpolation still reads the game's buffers.
 *   4 use:  the pass of frame N reads the copy of frame N, if it is there; otherwise the game's buffers.
 * Any surprise ends at FG_COPY_STOP, and from then on nothing of this runs until the game is restarted.
 *
 * Who does what: the daemon checks every address from outside the game, where a wrong one cannot fault, and builds
 * the descriptors, the shader slots and the packets into the data page (struct fg_copy_kit). The code in the game
 * only looks at what was recorded, reserves the words and copies the finished packets. */
#ifndef FG_COPY_H
#define FG_COPY_H
#include <stdint.h>
#include "fg_runtime.h"

#define FG_COPY_STAGE(pp)   ((uint32_t)(pp) >> 29)
#define FG_COPY_OFF         0x5000ull  /* scratch: struct fg_copy */
#define FG_COPY_SLOT_OFF    0x6000ull  /* scratch: FG_COPY_SLOTS x 256 B, shader + the descriptors it reads */
#define FG_COPY_SLOTS       16u        /* used in pairs: even = set 0, odd = set 1 */
#define FG_COPY_DESC_OFF    0x80u
#define FG_COPY_BYTES       0x03000000u /* extra direct memory: two sets of 24 MiB */
#define FG_COPY_SET         0x01800000u
#define FG_COPY_DEPTH       0x01000000u /* depth in a set, behind at most 16 MiB of motion vectors */
#define FG_COPY_BLOCKS      128u        /* 256x128 texels each: 1440p needs 10 x 12 = 120; 4K, 15 x 17, does not fit */
#define FG_COPY_WORDS       29u         /* our packets */
#define FG_COPY_PROVE       60u         /* recordings in a row that must look right before anything is written */
#define FG_COPY_GOOD        6u          /* good looks in a row, half a second apart, before an address is followed */
#define FG_COPY_FULL        2u          /* of the looks at the command buffer objects, those that found a block in one */
#define FG_COPY_WAIT        1200u       /* looks without an answer (10 minutes, a long pause menu included) before it gives up */
#define FG_COPY_SPAN        4096u       /* most words one upscaler call may record (seen: 97 to 143) */
#define FG_COPY_ROOM        256         /* words that must be left in the block, besides those the object holds back */
#define FG_COPY_NOP_HDR     (0xc0001000u | ((FG_COPY_WORDS - 2u) << 16))
#define FG_COPY_NOP1        0xffff1000u /* a NOP of one word */
#define FG_COPY_TLS_RCTX    0x28u       /* a thread that records keeps its context's address this far below its thread pointer */
#define FG_COPY_RCTX_CB     0x12610u    /* command buffer inside that context */
#define FG_COPY_KIT_OFF     88u         /* struct fg_copy_kit, behind fg_rt_syms + late_attr + late_buf_va */

/* How far each recording got. The one that ends at FG_COPY_STOP is the last: the game-side code stops for good. */
enum fg_copy_end {
    FG_COPY_ODD = 0,        /* the buffer moved on to a new block, or not whole packets */
    FG_COPY_LOOKED,         /* fine; only looking (stage 1), or another number of passes than usual and not kit->tail */
    FG_COPY_NO_ROOM,        /* too close to the end of the block */
    FG_COPY_STOP,           /* sceAgcCbNop did not do what we expect of it */
    FG_COPY_MARKED,         /* NOP in place, no copy: stage 2, or built for other descriptors (resolution change) */
    FG_COPY_DONE,           /* copy recorded */
    FG_COPY_ENDS = 8
};

/* The command buffer object of libSceAgc. */
struct fg_agc_cb {
    uint32_t *bottom, *top, *up, *down;
    uint64_t  callback, user;
    uint32_t  held, pad;            /* words kept back */
};

/* In the data page, written by the daemon only (fg_copy_host.h). */
struct fg_copy_kit {
    uint64_t fn_nop;                /* sceAgcCbNop */
    uint32_t open;                  /* 0 = only publish the thread pointer, 1 = follow it and publish the command buffer
                                     * object, 2 = look into that too. Raised by the daemon after looks from outside */
    uint32_t tail;                  /* so many words behind the usual passes may move up behind our packets: 0 = none. Raised by
                                     * the daemon after a look at a recording like that; may change at any time */
    uint32_t gen;                   /* counts what was built. It and all below it change only while key[0] is ~0 (no
                                     * copies) and a whole recording has passed since */
    uint32_t slot;                  /* first of the two slots of this generation */
    uint32_t passes;                /* dispatches of a plain upscaler call; ~0 = only look: stage 1, and until
                                     * FG_COPY_PROVE recordings in a row were fine */
    uint32_t extra;                 /* direct memory to ask for on top of the usual 64 MiB: FG_COPY_BYTES if the early
                                     * reserve includes them, else 0. The game sets it to 0 if it did not get them */
    uint32_t key[16];               /* the game's two descriptors this generation was built for */
    uint32_t pm4[2][FG_COPY_WORDS];
    uint32_t image[2][64];          /* contents of the two slots */
};
_Static_assert(sizeof(struct fg_copy_kit) == 840u, "fg_copy_kit size");

/* State, in our scratch memory. The first line belongs to the GPU. */
struct fg_copy {
    uint32_t label[2];              /* per set: token of the copy the GPU finished in it last */
    uint32_t gpu_line[14];
    uint32_t end[FG_COPY_ENDS];     /* recordings by enum fg_copy_end */
    uint32_t *up0, *up1;            /* cursor before and after the last recording; with our packets inside it: behind all of it */
    uint32_t cur;                   /* token of the frame being recorded; taken by its SetFlip */
    uint32_t nop;                   /* last header sceAgcCbNop wrote */
    uint32_t seq;                   /* copies recorded */
    uint32_t gen;                   /* generation whose slots are in place */
    uint64_t cb;                    /* where the last recording should have gone, for the daemon to check */
    uint32_t stat[4];               /* passes that found their copy: [0] the newest one, [1] the next was done too; [2] not there;
                                     * [3] fills, which run so late that the next copy may well be done: not in [0] or [1] */
    uint32_t slot_tok[4];           /* held_q[i]: token of the frame */
    uint64_t self;                  /* thread pointer of the last recording, for the daemon to check */
};
_Static_assert(__builtin_offsetof(struct fg_copy, end) == 0x40u, "GPU line");
_Static_assert(FG_COPY_OFF + sizeof(struct fg_copy) <= FG_COPY_SLOT_OFF, "fg_copy overlaps the slots");

typedef uint32_t *(*fg_copy_nop_fn)(void *cb, uint32_t dwords);

static inline void fg_copy_dw(volatile void *d, const volatile void *s, uint32_t n) {
#ifdef __x86_64__
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(n) :: "memory");
#else
    for (uint32_t i = 0u; i < n; i++) ((volatile uint32_t *)d)[i] = ((const volatile uint32_t *)s)[i];
#endif
}
static inline int fg_copy_differ(const volatile void *a, const volatile void *b, uint32_t n) {
#ifdef __x86_64__
    int d;
    __asm__ volatile("repe cmpsl" : "+D"(a), "+S"(b), "+c"(n), "=@ccne"(d) :: "memory");
    return d;
#else
    for (uint32_t i = 0u; i < n; i++)
        if (((const volatile uint32_t *)a)[i] != ((const volatile uint32_t *)b)[i]) return 1;
    return 0;
#endif
}

/* Does this build put copies between the passes of the upscaler too? (the tests: both) */
#ifndef FG_COPY_MID
#if defined(FG_ONLY60) && FG_ONLY60
#define FG_COPY_MID 1
#else
#define FG_COPY_MID 0
#endif
#endif
#define FG_COPY_TAIL0 0xc0064900u   /* what such a tail begins with: RELEASE_MEM, the first half of the barrier */

/* Right after the upscaler recorded [cp->up0, cb->up). cp->cur was cleared before it (copy_begin), also when nothing is
 * recorded here: a token must never wait for a later frame. */
static inline void fg_copy_record(const volatile struct fg_copy_kit *kit, struct fg_copy *cp, struct fg_agc_cb *cb) {
    uint32_t *up = cb->up, *up0 = cp->up0, *p, end = FG_COPY_ODD, passes = 0u, i = 0u, n, extra;
    uint32_t tail = FG_COPY_MID ? kit->tail : 0u, before = 0u;      /* passes before the last "tail" words */
    cp->up1 = up;
    n = (uint32_t)(up - up0);
    if (up0 < cb->bottom || n - 1u >= FG_COPY_SPAN) /* a cursor that moved back is a huge n; nothing recorded: 0 - 1 */
        goto out;
    do {                                            /* whole packets, ending exactly at the cursor */
        uint32_t h = up0[i++];
        if (h == FG_COPY_NOP1 || (h >> 30) == 2u)
            continue;
        if ((h >> 30) != 3u)
            goto out;
        passes += ((h >> 8) & 0xffu) - 0x15u <= 1u; /* DISPATCH_DIRECT, _INDIRECT */
        i += ((h >> 16) & 0x3fffu) + 1u;
        if (FG_COPY_MID && i + tail == n)
            before = passes;
    } while (i < n);
    if (i != n)
        goto out;
    end++;                                          /* FG_COPY_LOOKED */
    p = up;
    if (passes != kit->passes) {
        if (!FG_COPY_MID)
            goto out;
        p -= tail;                                  /* without a tail "before" is "passes" */
        if (before != kit->passes || *p != FG_COPY_TAIL0)
            goto out;
    }
    end++;                                          /* FG_COPY_NO_ROOM: the library must never ask for a new block. */
    if (cb->down - up < (int64_t)cb->held + FG_COPY_ROOM)   /* Signed: also when the two are the wrong way round */
        goto out;
    end++;                                          /* FG_COPY_STOP */
    /* It must be one NOP right behind the upscaler, with the cursor right behind the NOP; the library may take a word
     * more than asked for. If not, what it wrote stays there: a NOP does nothing. */
    if (((fg_copy_nop_fn)(uintptr_t)kit->fn_nop)(cb, FG_COPY_WORDS) != up)
        goto out;
    extra = (uint32_t)(cb->up - up) - FG_COPY_WORDS;
    cp->nop = i = up[0];
    i -= FG_COPY_NOP_HDR;                           /* 0, or 0x10000 for the word more */
    if (extra > 1u || ((i << 16) | (i >> 16)) > extra)
        goto out;
    end++;                                          /* FG_COPY_MARKED */
    if (fg_copy_differ((const void *)((uintptr_t)cp - (FG_COPY_OFF - FG_VEL_TD_OFF)), kit->key, 16u))
        goto out;
    end++;                                          /* FG_COPY_DONE */
    /* A slot is written once and never changed: no cache of the GPU can hold an old version of it. */
    if (cp->gen != kit->gen) {
        cp->gen = kit->gen;
        fg_copy_dw((char *)cp + (FG_COPY_SLOT_OFF - FG_COPY_OFF) + kit->slot * 256u, kit->image, 128u);
    }
    /* What stands behind the usual passes moves up by our packets, last word first, into the words we reserved. Nothing in
     * it goes by its own place (the daemon looked), and nobody reads it before this thread goes on. */
    for (volatile uint32_t *w = up; FG_COPY_MID && w != p; )
        w--, w[FG_COPY_WORDS] = *w;
    if (FG_COPY_MID && p != up)
        cp->up1 = up + FG_COPY_WORDS;               /* for the daemon: whole packets up to there, and from there on */
    n = cp->seq + 1u;
    cp->seq = n;
    fg_copy_dw(p, kit->pm4[n & 1u], FG_COPY_WORDS);
    up[FG_COPY_WORDS] = FG_COPY_NOP1;               /* the word more; without one the game's next packet goes there */
    cp->cur = p[26] += n * 16u;                     /* the packets come with the number of their slot */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);        /* write-combining memory */
out:
    cp->end[end]++;
}

/* Descriptors of the copy with that token: vectors, and depth 32 bytes behind. */
static inline const volatile uint32_t *fg_copy_desc(const struct fg_copy *cp, uint32_t tok) {
    return (const volatile uint32_t *)((uintptr_t)cp + (FG_COPY_SLOT_OFF - FG_COPY_OFF) + FG_COPY_DESC_OFF + 64u +
                                       (tok & (FG_COPY_SLOTS - 1u)) * 256u);
}

/* The pass of a queued frame is about to start: the descriptors it reads, td = the game's. Its set must hold exactly
 * the copy of that frame: one that was recorded but never ran, or that was already replaced, is not used. The next
 * frame writes the other set, the one after it this one again. (The pass starts right after its frame. Finding the next
 * copy done more often than not means frames and copies are matched wrongly: the daemon watches stat[].) A fill has no
 * other choice: when it gets td back, it must not run. */
static inline const volatile uint32_t *fg_copy_pick(struct fg_copy *cp, uint32_t tok, uint32_t stage,
                                                    const volatile uint32_t *td, uint32_t fill) {
    uint32_t set = tok & 1u, found;
    if (!tok)                                       /* no copy was made: stages 0 to 2, menu, map */
        return td;
    found = __atomic_load_n(&cp->label[set], __ATOMIC_ACQUIRE) != tok ? 2u :
            fill ? 3u : (int32_t)(cp->label[set ^ 1u] - tok) > 0;
    cp->stat[found]++;
    if (found == 2u || stage < 4u)
        return td;
    return fg_copy_desc(cp, tok);
}

/* Does the other set still hold the copy of exactly the frame before? prev: token of the queue slot before; every flip
 * that does not go through the queue (menu, map, loading) clears those. The low bits of a token are its slot, so frames
 * of another resolution never match. */
static inline int fg_copy_prev(const struct fg_copy *cp, uint32_t tok, uint32_t prev) {
    return prev && prev == ((tok - 16u) ^ 1u) && __atomic_load_n(&cp->label[prev & 1u], __ATOMIC_ACQUIRE) == prev;
}
#endif
