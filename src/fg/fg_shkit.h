/* fg_shkit.h -- more than one shader for the generated frames (only the 60 Hz build of the runtime, FG_ONLY60).
 *
 * The shader in fg_rt_syms (fg_blend.s) does everything until one made for the job is there: one that interpolates
 * with the motion vectors and depth of both frames, and one for the image that fills the vblank a late frame misses.
 *
 * The daemon cannot write them into GPU memory itself: its writes go through another mapping of the same page, with
 * other caching, and one wrong instruction there hangs the GPU. It puts pieces of 4 KiB into the data page, the code in
 * the game copies them the way it copies the first shader, and the daemon reads everything back and compares. Only then
 * it opens the entry of a kind of pass, one word, last. Behind an entry that was ever open nothing changes any more.
 *
 * Who runs what: an entry is used only when it is open, the frame has a private copy of its own vectors and depth
 * (fg_copy.h, stage 4) and, for an interpolation, the frame before has one too. Otherwise the first shader runs as
 * always; without a copy there is no fill at all.
 *
 * What a pass finds in its table is described in fg_runtime.c (dispatch_fg_compute) and in fg_inter.s / fg_fill.s. */
#ifndef FG_SHKIT_H
#define FG_SHKIT_H
#include <stdint.h>
#include "fg_runtime.h"

#define FG_SH_PAGE_OFF    0x2800u       /* struct fg_sh_kit in the data page, behind the backup of the hooks (0x2000) */
#define FG_SH_MAGIC       0x34364b53u   /* the runtime in the game knows this kit */
#define FG_SH_OPEN        0x4e45504fu   /* an entry may be used */
#define FG_SH_PIECE       1024u         /* words copied at a time */
#define FG_SH_CODE_OFF    0xb000u       /* scratch: the shaders */
#define FG_SH_CODE_END    0x1f000u
#define FG_SH_PRE_WORDS   56u

/* Descriptor tables of this build: 0x140 bytes each. Table 0 stays where the daemon reads its diagnostics. */
#define FG_SH_DESC_SHIFT  13            /* table 1 is 0x2000 behind table 0, in the unused end of command buffer 0 */

enum fg_sh_kind {                       /* the two low bits of the flags word */
    FG_SH_LL = 0,                       /* Low-Latency: never another shader */
    FG_SH_HALF = 1,                     /* interpolation at t = 1/2 */
    FG_SH_FILL = 2,                     /* frame N moved on by "ahead" */
    FG_SH_TWO_THIRDS = 3,               /* interpolation after a fill, and both images of a stretched frame (t = 1/3, 2/3) */
    FG_SH_KINDS = 4
};

struct fg_sh_entry {
    uint32_t open;                      /* FG_SH_OPEN; written last, cleared first */
    uint32_t rsrc1;                     /* COMPUTE_PGM_RSRC1: how many VGPRs */
    uint64_t pgm;                       /* address >> 8 */
    uint32_t pre_dw;                    /* words of pre[] that go before the pass, 0 = no pre-pass */
    uint32_t ahead;                     /* float for the table at 0xdc; the second fill in a row goes 1/2 ahead instead */
    uint32_t real;                      /* first fill: 1 = compare with the real frame before while its copy is still there,
                                         * 0 = always with the last generated image. The second one always tries the real one */
    uint32_t pad;
};
struct fg_sh_kit {
    struct fg_sh_entry e[FG_SH_KINDS];
    uint32_t pre[2][FG_SH_PRE_WORDS];   /* packets of the pre-pass, one version per descriptor table: one group that
                                         * writes what it found about the whole frame into the table, at 0x94, 0xc0, 0xc8 */
    uint32_t magic;                     /* FG_SH_MAGIC, by the installer */
    uint32_t opened;                    /* 1 once any entry was open in this game session: the code is final */
    uint32_t off;                       /* where the piece goes, from the scratch base */
    uint32_t go;                        /* 1 = a piece is waiting (written last), 0 = copied */
    uint32_t piece[FG_SH_PIECE];
};
_Static_assert(sizeof(struct fg_sh_entry) == 32u, "fg_sh_entry");
_Static_assert(FG_SH_PAGE_OFF + sizeof(struct fg_sh_kit) <= 0x4000u, "fg_sh_kit leaves the data page");
_Static_assert(FG_CB0_OFF + (50u + FG_SH_PRE_WORDS) * 4u <= FG_DESC0_OFF + (1u << FG_SH_DESC_SHIFT) &&
               FG_DESC0_OFF + (1u << FG_SH_DESC_SHIFT) + 0x400u <= FG_CB1_OFF, "table 1 behind command buffer 0");
#endif
