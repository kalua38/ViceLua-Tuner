/* test_fg_soft.h -- lag_soft= (the soft rule in vt/fg_keep.h) and lag_stay= (vt/fg_stay.h), with the small game of test_fg_keep.h and the
 * runtime's own fg_jit_watch. How well they do is decided in the replay of the console's times and on the console, not here. */
#include "fg_stay.h"
/* The rule of version 1.1, word for word: what lag_soft=0 has to give. */
static void so_rule11(struct fg_keep *k, const struct fg_jit *j, uint32_t ms) {
    const uint32_t done = j->done_ix, ix = j->ix;
    uint32_t i, n = 0u;
    int32_t sum = 0, to, step = FG_KEEP_UP_US * (int32_t)(ms < 200u ? ms : 200u) / 100;
    if (j->mean_us < (k->lim ? FG_KEEP_LIGHT_US : FG_KEEP_SLOW_US) || k->out_ms || ix - done > 4u) {
        k->hold = k->lim = k->byte = 0u;
        k->early = 0;
        return;
    }
    for (i = 0u; i < 2u; i++) {
        const uint32_t m = (ix - done < 2u ? ix : done + 2u) - i;
        const int32_t d = (int32_t)(j->done_us[(m - 2u) % FG_JIT_RING] - j->rel_us[m % FG_JIT_RING]);
        if (d > -100000 && d < 100000) {
            sum += d;
            n++;
        }
    }
    if (n < 2u)
        return;
    k->early = sum / 2;
    k->hold = k->early > FG_KEEP_FAR_US ? 1u : k->early < FG_KEEP_SHORT_US ? 0u : k->hold;
    if (!k->hold) {
        k->lim = k->byte = 0u;
        return;
    }
    to = (int32_t)(j->mean_us + FG_KEEP_OVER_US < FG_KEEP_MOST_US ? j->mean_us + FG_KEEP_OVER_US : FG_KEEP_MOST_US);
    to -= (int32_t)(k->lim ? k->lim : FG_JIT_PERIOD_US);
    k->lim = (uint32_t)((int32_t)(k->lim ? k->lim : FG_JIT_PERIOD_US) + (to < step ? to : step));
    k->byte = (k->lim + 128u) >> 8;
}
static void so_look11(struct fg_keep *k, const struct fg_jit *j, const struct fg_keep_in *in, uint32_t ms) {
    if (!in->can || !j->lock || !j->proved || !j->on || ms > 2000u) {
        k->hold = k->lim = k->byte = k->seen = 0u;
        k->early = 0;
        return;
    }
    fg_keep_repeats(k, in, ms);
    so_rule11(k, j, ms);
}
static int so_same(const struct fg_keep *a, const struct fg_keep *b) {
    return a->hold == b->hold && a->lim == b->lim && a->byte == b->byte && a->early == b->early && a->seen == b->seen && a->flips == b->flips &&
           a->flips_us == b->flips_us && a->reps == b->reps && a->out_ms == b->out_ms && a->outs == b->outs;
}
/* kb_frame of test_fg_keep.h with the 0.5 ms of the runtime's code (FG_JIT_SLIDE_US) and of the replay in the place of its 1.2 */
static int32_t so_even;
static void so_frame(struct fg_jit *j, uint32_t byte) {
    const int32_t was = kg.early, t = kb.own;
    kb_frame(j, byte);
    if (so_even) {
        const uint32_t limit = byte ? byte * 256u : FG_JIT_PERIOD_US, k = j->ix;
        int32_t move = (int32_t)(limit < (uint32_t)t ? limit : (uint32_t)t) + so_even - t + (int32_t)(kg.rnd >> 16) % 600 - 300;
        kg.early = was - (move < 1500 ? move : 1500);
        kg.early = kg.early < 0 ? 0 : kg.early > 33000 ? 33000 : kg.early;
        j->done_us[(k - 2u) % FG_JIT_RING] = kg.us + (uint32_t)kg.early;
        j->lag_us = (uint32_t)(105000 + kg.early * kb.gain / 1000);
    }
}
/* looks of a game; with ref the rule of 1.1 gets the same and must say the same while "same" */
static uint32_t so_changes;
static void so_play(struct fg_keep *k, struct fg_keep *ref, struct fg_jit *j, struct fg_keep_in *in, uint32_t looks, int32_t pin, int same) {
    uint32_t i, n, was, acted;
    for (i = 0u; i < looks; i++) {
        for (n = 0u; n < 3u; n++) {
            if (pin) kg.early = pin;
            so_frame(j, k->byte);
            in->shown += 2u;
            in->shown_us += 2u * FG_JIT_VBLANK_US + (kg.rnd >> 9 & 4095u ? 0u : FG_JIT_VBLANK_US);     /* now and then an image twice */
        }
        was = k->byte;
        acted = fg_soft_acts(k);
        fg_keep_look(k, j, in, 100u);
        if (ref) so_look11(ref, j, in, 100u);
        if (ref && same) assert(so_same(k, ref));
        so_changes += !was != !k->byte;
        assert(k->byte <= (FG_KEEP_MOST_US + 128u) >> 8 && (!k->byte || k->byte >= FG_JIT_PERIOD_US >> 8));
        if (acted && fg_soft_acts(k) && k->heavy) {             /* never aimed under its floor: at the aim and below the line may only grow, under the floor all of the limit is back */
            if (k->early <= FG_SOFT_AIM_US) assert(!k->byte || k->byte * 256u <= j->mean_us - FG_SOFT_EVEN_US + 128u);
            if (k->early < FG_SOFT_FLOOR_US) assert(!k->byte && k->lim <= FG_JIT_PERIOD_US);
            assert((int32_t)(k->byte ? k->byte : FG_JIT_PERIOD_US >> 8) - (int32_t)(was ? was : FG_JIT_PERIOD_US >> 8) <= (int32_t)(FG_KEEP_UP_US >> 8) + 1);
        }
    }
}
static void test_fg_soft(void) {
    static const struct fg_soft none;
    struct fg_keep k, r;
    struct fg_jit j;
    struct fg_keep_in in = { 1u, 100u, 5000000u };
    uint32_t i, today, soft, lo = 0u, hi = 0u, n = 0u;
    /* off: the rule of 1.1 bit for bit through light, heavy, very heavy, repeated images and menus, and nothing of its own is touched */
    memset(&k, 0, sizeof(k)); memset(&r, 0, sizeof(r)); memset(&j, 0, sizeof(j)); memset(&kg, 0, sizeof(kg));
    j.ix = 500u; kg.us = 70000000u; so_changes = 0u;
    for (i = 0u; i < 40u; i++) {
        static const int32_t own[] = { 33400, 36000, 34450, 37500, 34100, 39000, 33900, 35200 };
        kb = (struct kb_game){ own[i % 8u], 40, 550, 0u };
        if (i % 8u == 1u) kg.early = 30000;
        so_play(&k, &r, &j, &in, 150u, 0, 1);
        if (i % 5u == 4u) { j.lock = 0u; fg_keep_look(&k, &j, &in, 100u); so_look11(&r, &j, &in, 100u); assert(so_same(&k, &r)); }
        assert(!k.soft && !k.heavy && !k.repn && !memcmp(&k.s, &none, sizeof(none)));
    }
    today = so_changes;
    assert(today > 0u);
    /* on: the same game. It regulates: the line stays near the aim, the limit is not let go and taken up again all the time */
    memset(&k, 0, sizeof(k)); memset(&j, 0, sizeof(j)); memset(&kg, 0, sizeof(kg));
    k.soft = 1u; j.ix = 500u; kg.us = 70000000u; so_changes = 0u; so_even = 500;
    kb = (struct kb_game){ 36000, 40, 550, 0u }; kg.early = 30000;
    so_play(&k, NULL, &j, &in, 100u, 0, 0);
    for (i = 0u; i < 1500u; i++) {
        so_play(&k, NULL, &j, &in, 1u, 0, 0);
        n++; lo += kg.early < FG_SOFT_LOW_US; hi += kg.early > 16000;
        assert(k.hold && k.lim);
    }
    soft = so_changes;
    assert(soft < 20u);
    if (getenv("HUV")) printf("soft: on/off changes %u (today's rule in its mixed game %u), line under 6 ms %u of %u, over 16 ms %u, brakes %u\n", soft, today, lo, n, hi, k.s.backs);
    assert(lo * 50u < n && hi * 20u < n && !k.s.backs && !k.s.gone && fg_soft_acts(&k));
    /* the first seconds and a menu do not count: the line at 3 ms for 2.9 s, a menu, again */
    for (i = 0u; i < 3u; i++) {
        j.lock = 0u; fg_keep_look(&k, &j, &in, 100u); j.lock = 1u;
        assert(!k.s.calm_ms && !k.byte);
        so_play(&k, NULL, &j, &in, 25u, 3000, 0);
        assert(!k.s.backs);
    }
    /* the line under 6 ms look after look once it has worked for 3 s: today's rule for a fixed minute of heavy play, bit for bit, no jump at the
     * passage, and back by itself; the fourth time for the game */
    for (i = 1u; i <= FG_SOFT_BACKS + 1u; i++) {
        kg.early = 30000;
        so_play(&k, NULL, &j, &in, 60u, 0, 0);
        assert(fg_soft_acts(&k) && k.s.backs == i - 1u);
        so_play(&k, NULL, &j, &in, FG_SOFT_LOWS - 1u, 3000, 0);
        assert(fg_soft_acts(&k));
        so_play(&k, NULL, &j, &in, 1u, 3000, 0);
        assert(!fg_soft_acts(&k) && k.s.backs == i && k.s.why == 1u && (k.s.say & 2u) && k.s.gone == (i > FG_SOFT_BACKS) && !k.byte);     /* under 8 ms today's rule lets go, as always */
        k.s.say = 0u;
        r = k;
        so_play(&k, &r, &j, &in, 598u, 0, 1);
        assert(!fg_soft_acts(&k) && k.s.backs == i);
        so_play(&k, NULL, &j, &in, 2u, 0, 0);
        assert(fg_soft_acts(&k) == (i <= FG_SOFT_BACKS));
    }
    r = k;
    so_play(&k, &r, &j, &in, 3000u, 0, 1);                 /* five minutes later: still out */
    assert(k.s.gone && k.s.backs == FG_SOFT_BACKS + 1u);
    /* late frames: more than six in a minute of its work, not six; and not those of a turn of today's rule */
    for (n = 0u; n < 2u; n++) {
        memset(&k, 0, sizeof(k)); k.soft = 1u; kg.early = 30000;
        so_play(&k, NULL, &j, &in, 100u, 0, 0);
        for (i = 0u; i < FG_SOFT_LATES + n; i++) { j.late++; so_play(&k, NULL, &j, &in, 5u, 0, 0); }
        assert(k.s.backs == n && (!n || k.s.why == 2u));
    }
    /* 2: turns of a minute of heavy play, soft, today, today, soft; light play does not count; a pair after every second turn */
    memset(&k, 0, sizeof(k)); k.soft = 2u; kg.early = 30000;
    for (i = 0u; i < 8u; i++) {
        const uint32_t on = i % 4u == 0u || i % 4u == 3u;
        assert(k.s.turn == i && fg_soft_acts(&k) == on && fg_soft_turn(i) == on);
        so_play(&k, NULL, &j, &in, 599u, 0, 0);
        assert(k.s.turn == i && !(k.s.say & 1u));
        kb.own = 33000; so_play(&k, NULL, &j, &in, 50u, 0, 0); kb.own = 36000;
        for (n = 0u; n < 20u && k.s.turn == i; n++) so_play(&k, NULL, &j, &in, 1u, 0, 0);
        assert(k.s.turn == i + 1u && (k.s.say & 1u) && k.s.pairs == (i + 1u) / 2u);
        k.s.say = 0u;
    }
    so_even = 0;
    assert(k.s.pairs == 4u && k.s.sum[0].ms > 200000u && k.s.sum[1].ms > 200000u && k.s.sum[1].frames > 5000u && k.s.sum[0].lag_n && k.s.sum[1].line / k.s.sum[1].lag_n < k.s.sum[0].line / k.s.sum[0].lag_n);
    if (getenv("HUV")) printf("soft=2: 4 pairs, line %u us with, %u without; lag %u, %u\n", (uint32_t)(k.s.sum[1].line / k.s.sum[1].lag_n), (uint32_t)(k.s.sum[0].line / k.s.sum[0].lag_n),
                              (uint32_t)(k.s.sum[1].lag / k.s.sum[1].lag_n), (uint32_t)(k.s.sum[0].lag / k.s.sum[0].lag_n));
}

/* ---- lag_stay= ---- */
/* frames of the runtime in its GPU branch: what fg_jit_measure does there with the watch, 6.6 ms lost per frame as in the recording. slow: us more per frame while not aside */
static uint32_t sy_rests, sy_writes;
static void sy_frames(struct fg_stay *s, struct fg_jit *j, struct fg_stay_in *in, uint32_t frames, uint32_t slow, uint32_t reps) {
    uint32_t i, v;
    for (i = 0u; i < frames; i++) {
        const uint32_t was = j->rest;
        j->ix++;
        if (j->gpu) fg_jit_watch(j, j->rest ? 200u : 6600u);
        sy_rests += j->rest && !was;
        j->mean_us = 39500u + (j->rest ? 0u : slow);
        in->shown += 2u;
        in->shown_us += (2u + (!j->rest && reps && i % reps == 0u)) * FG_JIT_VBLANK_US;
        if (i % 3u) continue;
        v = fg_stay_look(s, j, in);
        assert(v == 0u || (v == FG_STAY_KEEP && j->gpu && j->retry < FG_STAY_LOW && !s->gone));
        if (v) { j->retry = v; sy_writes++; fg_stay_wrote(s, j, 1); }
    }
}
/* through the bridge: the evening of test_fg_hurry.h's kind, the GPU branch on in the notes. Writes into fg_jit.retry, and the daemon's reads. */
static uint32_t sy_wr;
static int sy_more_wr(uint64_t a, const uint8_t *d, uint32_t n) {
    uint32_t v;
    assert(n < 4u || a + n <= (uint64_t)(uintptr_t)fd_mem + FG_JIT_OFF + offsetof(struct fg_jit, rest) || a >= (uint64_t)(uintptr_t)fd_mem + FG_JIT_OFF + offsetof(struct fg_jit, rest) + 8u ||
           a == (uint64_t)(uintptr_t)fd_mem + FG_JIT_OFF + offsetof(struct fg_jit, retry));        /* never rest, never rest_loss */
    if (a != (uint64_t)(uintptr_t)fd_mem + FG_JIT_OFF + offsetof(struct fg_jit, retry))
        return 1;
    memcpy(&v, d, 4u);
    assert(n == 4u && v == FG_STAY_KEEP && vt_bridge_config()->lag_stay == 1u);
    memcpy((void *)(uintptr_t)a, d, 4u);
    sy_wr++;
    return 0;
}
static uint32_t sy_bridge(const char *soft, const char *stay, uint32_t gpu) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    struct hu_sum h = { 0u, 0u, 0u, 0u, 0u };
    uint32_t r;
    fd_new();
    fd_post("refresh_hz", "60");
    fd_game(FG_COPY_BYTES, 1);
    fd_post("lag_soft", soft);
    fd_post("lag_stay", stay);
    assert(vt_bridge_config()->lag_soft == (uint32_t)atoi(soft) && vt_bridge_config()->lag_stay == (uint32_t)atoi(stay));
    hu_us = 60000000u; hu_fail = 0u; sy_wr = 0u;
    hu_play(100u, 0u, &h);
    fd_more_wr = sy_more_wr;
    r = fd_reads;
    j->gpu = gpu; j->retry = 0u;
    hu_play(600u, 1u, &h);
    j->retry = 10u;                                     /* run down */
    hu_play(100u, 1u, &h);
    fd_more_wr = NULL;
    if (getenv("HUV")) { char q[400]; fg_stay_json(q, sizeof(q)); printf("bridge soft=%s stay=%s gpu=%u: reads %u, writes %u, lock %u proved %u on %u, %s\n", soft, stay, gpu, fd_reads - r, sy_wr, j->lock, j->proved, j->on, q); }
    return fd_reads - r;
}
static void test_fg_stay_bridge(void) {
    char b[700];
    const uint32_t r0 = sy_bridge("0", "0", 1u);
    assert(!sy_wr && !strstr(fd_log, "stay:") && !strstr(fd_log, "soft:"));              /* both off: not one write. The reads: the same evening differs by two or three from run to run in this harness, so only "no more than that" is tested;
                                                                                          * that the new code has no read of its own is seen in it: no read_mem in fg_stay_bridge.h, none added to fg_keep_bridge.h */
    assert(sy_bridge("0", "1", 1u) <= r0 + 8u && sy_wr == 1u && strstr(fd_log, "stay: the GPU sets the pace"));     /*   and on it reads nothing of its own; one write, and while it proves itself no second one */
    assert(sy_bridge("1", "1", 1u) <= r0 + 8u && sy_wr == 1u);                                /* the soft rule goes by what fg_keep has read anyway */
    assert(fg_stay_json(b, sizeof(b)) > 0 && strstr(b, "\"key\":1,\"state\":\"holds\"") && strstr(b, "\"writes\":1,"));
    assert(fg_soft_json(b, sizeof(b)) > 0 && strstr(b, "\"key\":1,") && strstr(b, "\"backs\":0,"));
    assert(sy_bridge("2", "1", 0u) <= r0 + 8u && !sy_wr);                                     /* the display sets the pace: nothing */
    assert(sy_bridge("0", "0", 1u) <= r0 + 8u && !sy_wr);
    assert(fg_stay_json(b, sizeof(b)) > 0 && strstr(b, "\"key\":0,\"state\":\"off\""));
    assert(fg_soft_json(b, sizeof(b)) > 0 && strstr(b, "\"key\":0,\"state\":\"off\""));
}
static void test_fg_stay(void) {
    struct fg_stay s;
    struct fg_jit j;
    struct fg_stay_in in = { 1u, 0u, 0u };
    uint32_t i, w;
    /* without it: a rest after some 15 frames, and one after the other */
    memset(&s, 0, sizeof(s)); memset(&j, 0, sizeof(j));
    j.lock = j.on = j.proved = j.gpu = 1u; in.can = 0u; sy_rests = sy_writes = 0u;
    sy_frames(&s, &j, &in, 17u, 0u, 0u);
    assert(sy_rests == 1u && j.rest);
    sy_frames(&s, &j, &in, 4000u, 0u, 0u);
    assert(sy_rests >= 4u && !sy_writes && !s.writes && !s.holds);
    /* the display sets the pace: nothing, whatever the word says */
    memset(&j, 0, sizeof(j)); j.lock = j.on = j.proved = 1u; in.can = 1u; sy_rests = 0u;
    sy_frames(&s, &j, &in, 500u, 0u, 0u);
    assert(!sy_writes && !s.holds);
    /* the GPU branch: it holds for 256 frames and more, lets one rest happen, twice, and then no rest any more */
    j.gpu = 1u;
    sy_frames(&s, &j, &in, 250u, 0u, 0u);
    assert(s.holds && !sy_rests && sy_writes >= 1u && sy_writes <= 3u && (s.say & 1u));
    sy_frames(&s, &j, &in, 3200u, 0u, 0u);
    if (getenv("HUV")) printf("stay: rests %u good %u judged %u gone %u why %u writes %u with %u/%u without %u/%u tried %u\n", sy_rests, s.good, s.judged, s.gone, s.why, sy_writes, s.with_us, s.with.frames, s.without_us, s.without.frames, s.tried);
    assert(sy_rests == 2u && s.good >= 2u && s.judged == s.good && !s.gone);
    w = sy_writes;
    sy_frames(&s, &j, &in, 30000u, 0u, 0u);
    assert(sy_rests == 2u && s.holds && !s.gone && sy_writes - w <= 30000u / FG_STAY_LOW + 1u && s.held > 30000u);
    /* a rest that is running when it comes: left alone, it ends by itself */
    j.gpu = 0u; sy_frames(&s, &j, &in, 9u, 0u, 0u); j.gpu = 1u;
    j.retry = 0u; j.rest = 700u; j.bad = 100100u; j.bad_n = 16u; i = sy_rests;
    sy_frames(&s, &j, &in, 3u, 0u, 0u);
    assert(j.rest == 697u && !s.holds);
    sy_frames(&s, &j, &in, 900u, 0u, 0u);
    assert(!j.rest && s.holds && sy_rests == i);
    /* the pad wait leaves the branch, a menu: at once nothing, and nothing is written there */
    w = sy_writes; j.lock = 0u; j.retry = 0u;
    sy_frames(&s, &j, &in, 300u, 0u, 0u);
    assert(sy_writes == w && !s.holds);
    /* it does harm: frames 1 ms longer with it, or images that stand twice: let go for the game after the first comparison, not one write more */
    for (i = 0u; i < 2u; i++) {
        memset(&s, 0, sizeof(s)); memset(&j, 0, sizeof(j));
        j.lock = j.on = j.proved = j.gpu = 1u; sy_rests = sy_writes = 0u;
        sy_frames(&s, &j, &in, 1500u, i ? 0u : 1000u, i ? 7u : 0u);
        if (getenv("HUV")) printf("stay harm %u: gone %u why %u judged %u rests %u with %u (%u+%u in %u) without %u (%u+%u in %u)\n", i, s.gone, s.why, s.judged, sy_rests, s.with_us, s.with.late, s.with.reps, s.with.frames, s.without_us, s.without.late, s.without.reps, s.without.frames);
        assert(s.gone && s.why == 1u + i && s.judged == 1u && sy_rests >= 1u && (s.say & 2u) && !s.holds);
        w = sy_writes;
        sy_frames(&s, &j, &in, 6000u, 0u, 0u);
        assert(sy_writes == w && s.gone && sy_rests > 3u);
    }
    /* a word that does not stay, a write that is refused */
    memset(&s, 0, sizeof(s)); memset(&j, 0, sizeof(j));
    j.lock = j.on = j.proved = j.gpu = 1u; j.retry = 0u;
    for (i = 0u; i < 5u; i++) { j.ix += 3u; if (fg_stay_look(&s, &j, &in)) fg_stay_wrote(&s, &j, 1); }
    assert(s.gone && s.why == 3u && s.writes == 3u);
    memset(&s, 0, sizeof(s));
    j.ix += 3u; assert(fg_stay_look(&s, &j, &in) == FG_STAY_KEEP); fg_stay_wrote(&s, &j, 0);
    assert(s.gone && s.why == 4u && !fg_stay_look(&s, &j, &in));
}
