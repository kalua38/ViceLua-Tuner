/* test_fg_keep.h -- the short line in front of the GPU (vt/fg_keep.h): the rule, with a small game that
 * answers to the byte. How well the rule does is not decided here but in the replay of the console's own times. */
#include "fg_keep.h"
struct kb_game { int32_t own, cost, gain; uint32_t light; };        /* us per frame, what the short line costs, lag per ms of line (us); every so many turns a light stretch */
static struct kb_game kb = { 36000, 40, 550, 0u };
static struct { uint32_t us, on, rep; int32_t early; uint32_t rnd; } kg;
/* One frame. byte: the limit it was given, 0 = the runtime's own. */
static void kb_frame(struct fg_jit *j, uint32_t byte) {
    const uint32_t k = j->ix + 1u, limit = byte ? byte * 256u : FG_JIT_PERIOD_US;
    int32_t t = kb.own, move;
    kg.rnd = kg.rnd * 1664525u + 1013904223u;
    t += (int32_t)(kg.rnd >> 16) % 1200 - 600 + (byte && kg.early < 16000 ? kb.cost : 0);
    kg.us += (uint32_t)t;
    /* the pad comes no later than the limit after the last one, and no more than 1.5 ms later than the game is */
    move = (int32_t)(limit < (uint32_t)t ? limit : (uint32_t)t) + 1200 - t;
    kg.early -= move < 1500 ? move : 1500;
    kg.early = kg.early < 0 ? 0 : kg.early > 33000 ? 33000 : kg.early;
    j->rel_us[k % FG_JIT_RING] = kg.us;
    j->done_us[(k - 2u) % FG_JIT_RING] = kg.us + (uint32_t)kg.early;
    j->ix = k;
    j->done_ix = k - 2u;
    j->lock = j->on = j->proved = 1u;
    j->mean_us = (uint32_t)kb.own;
    j->lag_us = (uint32_t)(105000 + kg.early * kb.gain / 1000);
}
static void kb_look(struct fg_keep *k, struct fg_jit *j, struct fg_keep_in *in, uint32_t looks) {      /* a look every three frames */
    uint32_t i, n;
    for (i = 0u; i < looks; i++) {
        for (n = 0u; n < 3u; n++) {
            kb_frame(j, k->byte);
            in->shown += 2u;
            in->shown_us += 2u * FG_JIT_VBLANK_US;
        }
        fg_keep_look(k, j, in, 100u);
        assert(k->byte <= (FG_KEEP_MOST_US + 128u) >> 8 && (!k->byte || k->byte >= FG_JIT_PERIOD_US >> 8));
    }
}
static void test_fg_keep(void) {
    struct fg_keep k;
    struct fg_jit j;
    struct fg_keep_in in = { 1u, 100u, 5000000u };
    uint32_t i, n, was, most = 0u, held = 0u;
    memset(&k, 0, sizeof(k)); memset(&j, 0, sizeof(j)); memset(&kg, 0, sizeof(kg));
    j.ix = 500u; kg.us = 70000000u;
    /* light, and the borders: nothing under 34.4, and once begun nothing under 34.0 */
    kb = (struct kb_game){ 33400, 0, 550, 0u };
    for (i = 0u; i < 300u; i++) { kb_look(&k, &j, &in, 1u); assert(!k.byte && !k.hold); }
    kb.own = 34390; kg.early = 30000;
    for (i = 0u; i < 100u; i++) { kb_look(&k, &j, &in, 1u); kg.early = 30000; assert(!k.byte); }
    kb.own = 34500;
    kb_look(&k, &j, &in, 5u);
    assert(k.byte && k.early > 0);
    kb.own = 34050; kg.early = 30000;
    kb_look(&k, &j, &in, 1u);
    assert(k.byte);
    kb.own = 33990;
    kb_look(&k, &j, &in, 1u);
    assert(!k.byte && !k.lim);                          /* at once */
    /* heavy: the line gets short and stays so, the byte climbs in small steps and never beyond the longest fg_follow= */
    kb.own = 37000; kg.early = 32000;
    for (i = 0u, was = 0u; i < 600u; i++) {
        kb_look(&k, &j, &in, 1u);
        assert(!k.byte || (int32_t)(k.byte - (was ? was : FG_JIT_PERIOD_US >> 8)) <= (int32_t)(FG_KEEP_UP_US >> 8) + 1);
        was = k.byte;
        held += k.byte != 0u;
        if (i > 60u) { most = (uint32_t)kg.early > most ? (uint32_t)kg.early : most; assert(kg.early > 1000); }      /* never all of it: the frame rate needs the rest */
    }
    assert(most < 25000u && held > 100u && held < 590u);
    kb.own = 60000; kg.early = 40000;                   /* far slower than any limit */
    for (i = 0u; i < 30u; i++) { kb_look(&k, &j, &in, 1u); kg.early = 40000; }
    assert(k.byte == (FG_KEEP_MOST_US + 128u) >> 8);
    /* a menu, a pause, the runtime loses the game, a clock that jumps, another queue: out at once; it comes back by itself */
    for (n = 0u; n < 5u; n++) {
        kb.own = 36500;
        for (i = 0u; i < 60u && !k.byte; i++) { kg.early = 30000; kb_look(&k, &j, &in, 1u); }
        assert(k.byte);
        kb_frame(&j, 0u);
        if (n == 0u) j.lock = 0u;
        if (n == 1u) j.on = 0u;
        if (n == 2u) j.proved = 0u;
        if (n == 4u) in.can = 0u;
        fg_keep_look(&k, &j, &in, n == 3u ? 2001u : 100u);
        assert(!k.byte && !k.lim && !k.hold);
        in.can = 1u;
    }
    /* more than three images in a minute that stood twice: out for a minute. Three are none of its business, and one long frame is one of them */
    for (n = 3u; n <= 4u; n++) {
        kb_look(&k, &j, &in, 700u);
        was = k.outs;
        for (i = 0u; i < n; i++) { in.shown_us += (i ? 1u : 9u) * FG_JIT_VBLANK_US; kb_look(&k, &j, &in, 10u); }
        assert(k.outs == was + (n == 4u) && (n == 4u) == (k.out_ms != 0u));
    }
    for (i = 0u; i < 500u; i++) { kg.early = 30000; kb_look(&k, &j, &in, 1u); assert(!k.byte); }
    kb_look(&k, &j, &in, 150u); kg.early = 30000; kb_look(&k, &j, &in, 3u);
    assert(!k.out_ms && k.byte);
    /* times that cross the end of the 32 bits */
    kg.us = 0xffff0000u;
    for (i = 0u; i < 40u; i++) { kb_look(&k, &j, &in, 1u); assert(k.early >= 0 && k.early < 40000); }

}

/* ---- the same small game behind the queue of test_fg_queue.h, through the bridge (test_fg_final.h) ---- */
static uint32_t kb_on, kb_acts;
static void kb_after(void) {                            /* after the frame of the queue's game: its times are this one's */
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    const uint32_t byte = fd_pace() == 50u ? 0u : fd_pace();
    if (!kb_on)
        return;
    kb = (struct kb_game){ 36000, 40, 550, 0u };
    if (byte && !vt_bridge_config()->fg_follow) {       /* only in our own queue, and within its limits */
        kb_acts++;
        assert(FQ_LANE->queue == FG_BEST_QUEUE && byte >= 130u && byte <= 162u);
    }
    j->ix -= 1u;                                        /* the same frame, with other times */
    kb_frame(j, byte);
}
