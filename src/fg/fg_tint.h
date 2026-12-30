/* fg_tint.h -- bands and colours of the picture, in a small pass of our own in the game's own stream (a build of the 60 Hz runtime of its own: FG_TINT).
 *
 * Changing the game's numbers for the bands (704..706 of its table) loses a race: it writes them anew before nearly every frame's effects, and
 * the one frame in which ours get through is four times as bright as its neighbours. So nothing of the game's numbers is changed here.
 * One dispatch, recorded right behind the game's upscaler as the copy of fg_copy.h is, goes over the finished 3D picture in place while it is
 * still light and not yet a picture for the screen: before the tone curve, the bands and the interface. It makes the edges brighter by what the
 * game is about to take away, with the game's own numbers OF THIS FRAME, read by the thread that records it.
 *  - The interface is drawn later: it is not touched, and no mask is needed.
 *  - What reaches the screen, real, generated and filled, is made from that one picture: they cannot differ.
 *  - ViceFX (native/m3b3/fsr4/f4_rcas.comp, "FILM-TAA", GPL-3.0) writes its film over the same image at the same place in this game.
 *
 * NOT KNOWN before the console has said it: that the upscaler's first argument leads to its output on 01.003.001 as it does for ViceFX, and that
 * it is RGBA16F, 64 KiB blocks, no compression data. So the daemon looks first (key of zeros: the descriptor is written down, no word is recorded).
 *
 * The runtime with this is another one than the proven one, and goes into the game only when it opens with one of these options chosen (or img_look=1).
 * Who asks for nothing has the proven one, byte for byte. In it, on = 0 is one read of a word; the game's stream is the same as without all this.
 * Not in Focus (L3+R3), where the upscaler records a third pass: behind that one ViceFX found the upscaler's images overwritten. */
#ifndef FG_TINT_H
#define FG_TINT_H
#include <stdint.h>
#include "fg_shkit.h"
#include "fg_lane.h"

#define FG_TINT_PAGE_OFF  0x3b00u       /* struct fg_tint_kit in the data page, between fg_sh_kit and fg_lane */
#define FG_TINT_RING_OFF  0x1f000u      /* scratch: one piece of fg_sh_kit, 8 slots */
#define FG_TINT_SLOTS     8u
#define FG_TINT_SLOT      512u          /* the shader, and behind it what it reads: */
#define FG_TINT_TD        0x1a0u        /*   T# of the picture, 8 words */
#define FG_TINT_GAME      0x1c0u        /*   701..706 of this frame: where the middle is, two halves, top, middle, bottom */
#define FG_TINT_SET       0x1d8u        /*   what the user wants (fg_tint_host.h), 6 words */
#define FG_TINT_WORDS     33u           /* our packets */
#define FG_TINT_AT_BASE   6u            /* slot >> 8 in them: what the caches forget, */
#define FG_TINT_AT_PGM    12u           /*   and the shader */
/* What the upscaler was called with, until it comes back: the unused end of the first slot. */
#define FG_TINT_OUT_OFF   0x1f8u
#define FG_TINT_OUT(sched) ((const void **)((uintptr_t)(sched) + (FG_TINT_RING_OFF + FG_TINT_OUT_OFF - FG_SCHED_OFF)))

struct fg_tint_kit {
    uint32_t on;                        /* 0 = nothing at all. The runtime puts 0 back when sceAgcCbNop does not do what we expect */
    uint32_t n;                         /* recorded; by the runtime */
    const uint32_t *nums;               /* the game's number 701 */
    uint64_t fn_nop;                    /* sceAgcCbNop, as in struct fg_copy_kit: nearer, and so shorter */
    uint32_t set[6];
    uint8_t  key[28];                   /* 27 bytes the T# must have, from its byte 5 on (all but the address), right behind set;
                                         * zeros: only write it down */
    uint32_t pm4[FG_TINT_WORDS + 1u];    /* for the first slot; the last word is a NOP of one word */
};
_Static_assert(FG_SH_PAGE_OFF + sizeof(struct fg_sh_kit) <= FG_TINT_PAGE_OFF && FG_TINT_PAGE_OFF + sizeof(struct fg_tint_kit) <= FG_LANE_PAGE_OFF, "fg_tint_kit in the data page");
_Static_assert(FG_TINT_RING_OFF >= FG_SH_CODE_END && FG_TINT_RING_OFF + FG_TINT_SLOTS * FG_TINT_SLOT <= FG_BUF3_OFF - FG_SCRATCH_OFF &&
               FG_TINT_SLOTS * FG_TINT_SLOT == FG_SH_PIECE * 4u, "the ring is one piece");
#endif
