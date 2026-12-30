/* fg_stay_bridge.h -- the part of vt_bridge.c for fg_stay.h. Included there once, in front of sample_fg_jit, which calls it with the notes it has
 * read anyway: not one read of its own. One word is written, fg_jit.retry, by the writer and with the checks of fg_jit_hurry. */
static struct fg_stay g_fg_stay;
static void fg_stay_reset(void) { memset(&g_fg_stay, 0, sizeof(g_fg_stay)); }      /* another game */
static void fg_stay_poll(const struct fg_rt_ctx *c, const struct fg_jit *j) {
    struct fg_stay *s = &g_fg_stay;
    const uint64_t va = c->fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF + offsetof(struct fg_jit, retry);
    const uint32_t keep = FG_STAY_KEEP;
    vt_mem_write_fn wr = g_io.write_rw_mem ? g_io.write_rw_mem : g_io.write_mem;
    struct fg_stay_in in;
    uint32_t say;
    if (!g_st.cfg.lag_stay || !lag_may())       /* off: nothing at all, as in 1.1; and not before the mark of the three rules is on the disk */
        return;
    in.can = g_st.xom_mode && !g_fg_old && wr && g_st.cfg.reflex && g_st.cfg.fg && fg_pace_acts(&g_st) && !xom_range_is_forbidden(va, 4u);
    in.shown = (uint32_t)c->flip_st_raw[0];
    in.shown_us = (uint32_t)c->flip_st_raw[1];
    if (fg_stay_look(s, j, &in) == keep && j->retry != keep)
        fg_stay_wrote(s, j, wr((uint32_t)g_st.game_pid, va, (const uint8_t *)&keep, 4u) == 0);
    say = s->say;
    s->say = 0u;
    if (!g_io.log_fn)
        return;
    if (say & 1u)
        g_io.log_fn("INFO", "stay: the GPU sets the pace (%u.%u ms a frame) and the delay control stays, at ix %u", j->mean_us / 1000u, j->mean_us % 1000u / 100u, j->ix);
    if (say & 2u)
        g_io.log_fn("WARN", "stay: let go until the next game at ix %u: %s (%u.%02u ms a frame with it, %u.%02u without; late and repeated %u in %u frames, %u in %u)", j->ix,
                    s->why == 1u ? "frames took longer with it" : s->why == 2u ? "more late or repeated images with it" : s->why == 3u ? "the word does not stay" : "the write was refused",
                    s->with_us / 1000u, s->with_us % 1000u / 10u, s->without_us / 1000u, s->without_us % 1000u / 10u,
                    s->with.late + s->with.reps, s->with.frames, s->without.late + s->without.reps, s->without.frames);
}
/* /api/status, "lag", "stay". */
int fg_stay_json(char *b, size_t cap) {
    const struct fg_stay *s = &g_fg_stay;
    const uint32_t key = g_st.cfg.lag_stay;
    return snprintf(b, cap, "{\"key\":%u,\"state\":\"%s\",\"held_frames\":%u,\"writes\":%u,\"rests\":%u,\"good\":%u,\"judged\":%u,\"gone\":%u,\"why\":%u,\"with_us\":%u,\"without_us\":%u}",
                    key, !key ? "off" : s->gone ? "gone" : s->holds ? "holds" : s->good >= FG_STAY_GOOD ? "proven" : "trying", s->held, s->writes, s->rests, s->good, s->judged, s->gone, s->why,
                    s->with_us, s->without_us);
}
