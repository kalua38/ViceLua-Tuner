/* test_fg_steady_rev.h -- the review of 29-12-2026 of lag_steady: what a write that lands late may take away, and what stays behind in the game.
 * In the evenings of test_fg_steady.h (sb_*). */
static uint32_t sr_learn, sr_top_rd;
static int sr_rd(uint64_t a, uint8_t *o, uint32_t n) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    (void)sb_rd(a, o, n);               /* its checks; the notes themselves are not its business */
    if (a == sb_notes() + offsetof(struct fg_jit, top) && n == 8u) sr_top_rd++;
    if (sr_learn && a == sb_notes() && n == sizeof(struct fg_jit) + sizeof(struct fg_jit60) && j->top[0] + FG_STEADY_TOP_SLOP < 3000u) {
        memcpy(o, (const void *)(uintptr_t)a, n);       /* the daemon has read its notes, */
        j->top[1] = j->top[0];                          /*   and right after that the runtime learns a hitch: fg_jit_margin */
        j->top[0] = 9000u;
        sr_learn = 0u;
        return 0;
    }
    return -1;                          /* read as always */
}
static void test_fg_steady_rev(void) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    struct fg_jit60 *t = (struct fg_jit60 *)(void *)(fd_mem + FG_JIT_OFF + FG_JIT60_OFF);
    uint32_t w;
    ev_begin();
    sb_open("1", 1); fq_play(20u); assert(t->lift_us == FG_STEADY_LIFT_US && j->top[0] >= 3000u);
#ifndef SR_NO_LEARN
    /* 1. The margin the runtime has just learnt is not written over with the floor: the word is read once more right before it is written,
     *    and only the one that is still low gets the floor. */
    fd_more_rd = sr_rd; sr_top_rd = 0u; w = sb_wr[2];
    j->top[0] = j->top[1] = 1000u; sr_learn = 1u; fq_play(1u);
    if (getenv("SBV")) printf("rev: top %u %u, reads of top %u, writes of top[0] %u\n", j->top[0], j->top[1], sr_top_rd, sb_wr[2] - w);
    assert(!sr_learn && j->top[0] == 9000u && j->top[1] >= 3000u && j->top[1] <= 4000u && sb_wr[2] == w && sr_top_rd);
    sr_top_rd = 0u; fq_play(5u); assert(!sr_top_rd);                  /* nothing to write: not one read more */
    fd_more_rd = sb_rd;
#endif
    /* 2. The delay control off, then the key off, then the delay control on again: lift_us does not stay alone in the game ("lift alone" gave 60 to 110 %
     *    more stretches than 1.1 in the replay). */
    fd_post("reflex", "0"); fq_play(2u); fd_post("lag_steady", "0"); fq_play(2u); fd_post("reflex", "1"); fq_play(4u);
    if (getenv("SBV")) printf("rev: lift %u after reflex 0, key 0, reflex 1\n", t->lift_us);
    assert(!t->lift_us);
    w = sb_writes(); fq_play(5u); assert(sb_writes() == w);
#ifndef SR_NO_BYE
    /* 3. Another daemon takes over (SIGTERM from its lock_instance) while lift_us is in the game: taken back before this one leaves, whatever comes after it */
    fd_post("lag_steady", "1"); fq_play(8u); assert(t->lift_us == FG_STEADY_LIFT_US && vt_bridge_lag_holds());
    fd_log_n = 0u; fd_log[0] = 0;
    vt_bridge_lag_term(); vt_bridge_poll(0);
    assert(!t->lift_us && !vt_bridge_lag_holds() && strstr(fd_log, "steady: the daemon is leaving: lift_us is 0 again"));
    w = sb_writes(); vt_bridge_lag_term(); vt_bridge_poll(0); assert(sb_writes() == w && !t->lift_us);     /* asked twice: nothing more */
    /* with the key off nothing is held, and nothing is written when it leaves */
    fd_post("lag_steady", "0"); fq_play(2u); assert(!t->lift_us && !vt_bridge_lag_holds());
    w = sb_writes(); vt_bridge_lag_term(); vt_bridge_poll(0); assert(sb_writes() == w);
#endif
    ev_close();
    ev_end();
}
