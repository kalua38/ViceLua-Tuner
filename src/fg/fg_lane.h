/* fg_lane.h -- where a pass of frame generation waits, and another place for it to wait (only the 60 Hz build of the
 * runtime, FG_ONLY60). Shared between the runtime in the game and the daemon; the daemon's side is vt/fg_queue.h.
 *
 * Every pass goes to one compute queue of the GPU, 0x48. Most take 2.4 ms, but one in ten is held for 10 or 25 ms while the
 * game already draws its next frame, and nearly all late frames are such passes. Two things live here, both off (all zero)
 * unless the daemon asks for them, and then not one word that goes to the GPU is different from before:
 *
 * clocks: the GPU writes its own clock when it takes a pass up and when it is done with it, and the runtime the times at
 *     which it sent the pass and saw its end. Held before the first = it waits in a line; between the two = it runs slowly
 *     or finds no free core; after the second = our thread was not running.
 * queue: the passes go to another queue, one that the game does not use. Never below 0x21 (0x1f and less crash the driver)
 *     and never one of those the game may use (0x20, 0x28, ... 0x50). It changes only while none of our passes is at work.
 *     probe tries a queue first: eight words that write a clock and nothing else. Darkatek7/ps5-fsr-framegen (run 108, base
 *     PS5, firmware 13.00) did this with queue 0x27, eleven times out of eleven. */
#ifndef FG_LANE_H
#define FG_LANE_H
#include <stdint.h>
#include "fg_shkit.h"

#define FG_LANE_PAGE_OFF  0x3f00u               /* struct fg_lane in the data page, behind struct fg_sh_kit */
#define FG_LANE_MAGIC     0x314e4c51u           /* the runtime in the game knows it */
#define FG_LANE_ALWAYS    0x48u
#define FG_LANE_FREE(q)   ((uint32_t)(q) - 0x21u < 0x27u && ((q) & 7u))

struct fg_lane {
    uint32_t magic;             /* by the installer */
    uint32_t clocks;            /* 1 = write them */
    uint32_t queue;             /* 0 = FG_LANE_ALWAYS, and so is everything that is not FG_LANE_FREE */
    uint32_t probe;             /* a queue to send the eight words to, once; the runtime puts 0 back */
    uint32_t probes;            /* how many were sent */
    int32_t  rc;                /* what the driver said to the last one */
};
_Static_assert(FG_SH_PAGE_OFF + sizeof(struct fg_sh_kit) <= FG_LANE_PAGE_OFF && FG_LANE_PAGE_OFF + sizeof(struct fg_lane) <= 0x4000u, "fg_lane in the data page");

/* Behind the descriptor table of a pass, so they last until the pass after the next one. What the GPU writes and what the
 * processor writes are in different lines. */
#define FG_LANE_GPU       0x180u                /* two uint64_t, 100 MHz: taken up, done */
#define FG_LANE_CPU       0x1c0u                /* struct fg_lane_cpu */
struct fg_lane_cpu {
    uint32_t begin, sent, seen;                 /* us: before the wait for a free image, sent to the queue, end seen (0 = given up) */
    uint32_t label;                             /* how many steps the GPU was into the game's next frame at the end */
    uint32_t seq, queue;
};
#define FG_LANE_CUR_OFF   0x06f0u               /* scratch: the queue at work */
#define FG_LANE_PROBE_CB  0x2700u               /* scratch: the eight words, behind table 1 and its times, */
#define FG_LANE_PROBE_OUT 0x2780u               /*   and the clock they write */
_Static_assert(FG_DESC0_OFF + FG_LANE_CPU + sizeof(struct fg_lane_cpu) <= FG_LANE_CUR_OFF && FG_LANE_CUR_OFF + 4u <= FG_SLOT_TD_OFF &&
               FG_DESC0_OFF + (1u << FG_SH_DESC_SHIFT) + FG_LANE_CPU + sizeof(struct fg_lane_cpu) <= FG_LANE_PROBE_CB &&
               FG_LANE_PROBE_OUT + 8u <= FG_CB1_OFF, "fg_lane scratch");
/* Three words that the small pass keeps for the next one (.Lr_ret_keep in fg_inter_pre.s, which has the number in it): behind the clock of
 * the eight words. Those are a packet, and a GPU that finds something else there stops. The test test_fg_sh_keep reads the shader. */
#define FG_SH_KEEP_OFF    0x2800u
_Static_assert(FG_LANE_PROBE_OUT + 8u <= FG_SH_KEEP_OFF && FG_SH_KEEP_OFF + 12u <= FG_CB1_OFF, "what the small pass keeps");
_Static_assert(FG_CB0_OFF + (50u + FG_SH_PRE_WORDS + 16u) * 4u <= FG_DESC0_OFF + (1u << FG_SH_DESC_SHIFT), "command buffer 0 with clocks");

/* RELEASE_MEM: once all that came before in this queue is done, the 64-bit GPU clock goes to memory, past the caches, and no
 * cache is touched. BOTTOM_OF_PIPE_TS (0x28), index 5, DATA_SEL 3: the words of run 108. */
#define FG_LANE_CLOCK_0   0xc0064900u
#define FG_LANE_CLOCK_1   0x00000528u
#define FG_LANE_CLOCK_2   0x60000000u
#endif
