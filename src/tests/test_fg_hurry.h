/* test_fg_hurry.h -- after every menu the limiter of the lag comes back within seconds (fg_jit_hurry), the number shown is a true one
 * or none, and fg_tune= gives its turn back while it cannot measure. With the rule of the runtime (jit_wait) and the evening of 27 December. */
/* when the world was drawn, one pad read per frame: from, to, in tenths of a second. From the trace of that evening */
static const uint16_t hu_night[][2] = { { 117, 194 }, { 217, 1607 }, { 1654, 1772 }, { 1794, 4038 }, { 4112, 4407 }, { 4434, 4533 }, { 4550, 4556 }, { 4573, 5457 },
    { 5493, 6162 }, { 6441, 7427 }, { 7503, 8449 }, { 8496, 10469 }, { 10475, 11439 }, { 11459, 11463 }, { 11605, 14060 }, { 14127, 16173 }, { 16210, 17192 } };
struct hu_sum { uint32_t play, off, checks, longest, close; };          /* ms; checks; the longest stretch without it; checks closer than 10 s */
static uint32_t hu_us, hu_fail;                                          /* hu_fail: so many checks find no quiet moment */
/* One pad read of the runtime: fg_runtime.c, jit_wait. */
static void hu_read(struct fg_jit *j, uint32_t lock, struct hu_sum *h) {
    static uint32_t stretch;
    hu_us += 33367u;
    j->lock = j->on = j->off_ok = lock;
    j->ix++; j->done_ix = j->ix - 2u;
    j->rel_us[j->ix % FG_JIT_RING] = hu_us;
    if (!lock) { j->proved = 0u; stretch = 0u; return; }
    h->play += 33u;
    if (!j->proved && j->fails < 3u) {
        uint32_t since = hu_us - j->drain_us;
        if (since > j->drain_gap) {
            h->checks++;
            h->close += h->checks > 1u && since < 10000000u;
            hu_us += hu_fail ? 180000u : 78000u;
            j->drain_us = hu_us;
            j->drain_gap = since > j->drain_gap * 4u ? FG_JIT_DRAIN_GAP : j->drain_gap * 2u;
            if (j->drain_gap > FG_JIT_DRAIN_MAX) j->drain_gap = FG_JIT_DRAIN_MAX;
            if (hu_fail) { hu_fail--; j->fails++; } else { j->proved = 1u; j->fails = 0u; }
        }
    }
    j->lag_us = j->proved ? 95000u : 100000u;                           /* without the offset it is 33 ms too low: 133 is true */
    if (j->proved) { stretch = 0u; return; }
    h->off += 33u;
    stretch += 33u;
    if (stretch > h->longest) h->longest = stretch;
}
static void hu_play(uint32_t tenths, uint32_t lock, struct hu_sum *h) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    static uint32_t due;
    uint32_t end = hu_us + tenths * 100000u, k = 0u;
    while ((int32_t)(end - hu_us) > 0) {
        uint32_t was = hu_us;
        hu_read(j, lock && ++k > 16u, h);                               /* 16 reads until it is sure of that */
        fd_ctx.exec_count += lock;
        fd_ctx.fg_flip_cnt++;
        fd_ctx.flip_st_raw[0] += 2u;
        fd_ctx.flip_st_raw[1] += 2u * FG_JIT_VBLANK_US;
        ((struct fg_pace_ctl *)(void *)(fd_mem + FG_SCHED_OFF))->sf_calls++;
        fd_st->shm.frame_count++;
        vt_bridge_test_ms += (hu_us - was) / 1000u;
        if ((due += (hu_us - was) / 1000u) < 50u) continue;
        due = 0u;
        vt_bridge_poll(0);
        if (vt_bridge_test_ms % 500u < 100u) assert(fd_st->fg_lag_us == 0u || (fd_st->fg_lag_us == 95000u && fd_st->fg_jit == (fd_st->cfg.reflex ? 2u : 0u)));
    }
}
static struct hu_sum hu_evening(int how) {                              /* how: 0 as it is, 1 refused, 2 it does not stay, 3 reflex=0: not wanted, not one write */
    struct hu_sum h = { 0u, 0u, 0u, 0u, 0u };
    uint32_t i, at = 0u;
    fd_new();
    fd_post("refresh_hz", "60");
    fd_game(FG_COPY_BYTES, 1);
    fd_log_n = 0u; fd_log[0] = 0;
    fd_gaps = 0u; fd_gap_how = (uint32_t)how % 3u; hu_us = 60000000u;
    if (how == 3) fd_post("reflex", "0");
    for (i = 0u; i < sizeof(hu_night) / sizeof(hu_night[0]); i++) {
        hu_play(hu_night[i][0] - 5u - at, 0u, &h);                      /* the trace has the lock, which comes half a second after the picture */
        hu_play(hu_night[i][1] - hu_night[i][0] + 5u, 1u, &h);
        at = hu_night[i][1];
    }
    return h;
}
static void test_fg_hurry(void) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    struct hu_sum h, w;
    uint32_t i, s;
    char b[640];
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    /* the evening of 27 December: as it was, and now */
    for (i = 1u; i <= 3u; i++) {
        w = hu_evening((int)i);
        if (getenv("HUV")) printf("evening, how %u: played %u s, without the limiter %u s, %u checks, longest %u ms, %u writes\n", i, w.play / 1000u, w.off / 1000u, w.checks, w.longest, fd_gaps);
        assert(w.off > 850000u && w.off < 900000u && w.checks == 11u && fd_gaps == (i == 1u ? 1u : i == 2u ? 3u : 0u));
        assert((strstr(fd_log, "cannot be set") != NULL) == (i < 3u));
    }
    vt_bridge_session_json(b, sizeof(b));
    h = hu_evening(0);
    if (getenv("HUV")) printf("evening, now: played %u s, without the limiter %u.%u s, %u checks, longest %u ms, %u closer than 10 s, %u writes\n", h.play / 1000u, h.off / 1000u, h.off % 1000u / 100u, h.checks, h.longest, h.close, fd_gaps);
    assert(h.play > 1580000u && h.off < 10000u && h.checks <= 17u && !h.close && h.longest < 10000u && fd_gaps < h.checks);
    assert(strstr(fd_log, "the next check comes within 10 s from now on") && !strstr(fd_log, "cannot be set"));
    vt_bridge_session_json(b, sizeof(b));
    assert(strstr(b, "\"lag_ms\":95,") && (strstr(b, "\"lag_unsure_pct\":0,") || strstr(b, "\"lag_unsure_pct\":1,")));
    /* a menu every 30 s for half an hour, and one every 8 s: one check for each return, never two within 10 s */
    for (i = 0u; i < 2u; i++) {
        memset(&h, 0, sizeof(h));
        for (s = 0u; s < (i ? 225u : 60u); s++) { hu_play(i ? 20u : 40u, 0u, &h); hu_play(i ? 60u : 260u, 1u, &h); }
        if (getenv("HUV")) printf("a menu every %u s, 30 min: without the limiter %u.%u s, %u checks, longest %u ms, %u closer than 10 s\n", i ? 8u : 30u, h.off / 1000u, h.off % 1000u / 100u, h.checks, h.longest, h.close);
        assert(!h.close && h.longest < 10000u && (i ? h.checks <= 180u : h.checks <= 60u && h.off < 5000u));
    }
    /* checks that fail: the runtime has its own patience then, and after three it stays out */
    memset(&h, 0, sizeof(h));
    hu_play(300u, 0u, &h);
    fd_gaps = 0u; hu_fail = 3u;
    hu_play(3000u, 1u, &h);
    assert(j->fails == 3u && h.checks == 3u && !fd_gaps && !hu_fail);
    /* values that the runtime never writes, and a game that is closing: nothing */
    memset(j, 0, sizeof(*j));
    for (i = 0u; i < 4u; i++) {
        static const uint32_t odd[] = { 5u, 25000000u, 1280000000u, 0xffffffffu };
        j->lock = j->on = 1u; j->drain_gap = odd[i];
        fd_menu(2u);
        assert(j->drain_gap == odd[i] && !fd_gaps);
    }
    j->drain_gap = 640000000u;
    fd_rd_none = 2;
    fd_menu(2u);
    fd_rd_none = 0;
    assert(!fd_gaps);
    vt_bridge_detach();
    vt_bridge_test_nap = NULL;
}
