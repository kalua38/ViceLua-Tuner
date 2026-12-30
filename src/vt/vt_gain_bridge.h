/* vt_gain_bridge.h -- what vt_gain.h measures, on its way to the TV, the page, the log and the recording. Included by vt_bridge.c. GPL-3.0. */
#ifndef VT_GAIN_BRIDGE_H
#define VT_GAIN_BRIDGE_H
#include "vt_gain.h"
#include "fg_rec.h"

static struct gn     g_gain;
static struct gn_row g_gain_row[GN_SETS][GN_LEVELS];
static uint32_t      g_gain_is[GN_SETS], g_gain_from[GN_SETS];     /* the levels that are in the game; and those before the last change */
static uint32_t      g_gain_changes = 0u;    /* a setting went into the game, or came out of it: for the comparison of fg_keep_bridge.h */
static uint32_t      g_gain_mask = 0u;       /* what changed then, as VT_LOW_* */
static uint32_t      g_gain_was = GN_NONE;   /* of g_gain.state: news when it is another one */
static const char *const GAIN_KEY[GN_SETS] = { "low_shadows", "low_reflections", "low_volumetric", "low_bvh" };
static int  rec_on(void);
static void rec_text(uint32_t type, const char *t, unsigned long now);

static void gain_reset(void) {
    memset(&g_gain, 0, sizeof(g_gain));
    memset(g_gain_row, 0, sizeof(g_gain_row));
    memset(g_gain_is, 0, sizeof(g_gain_is));
    g_gain_mask = 0u;
    g_gain_was = GN_NONE;
}
static uint32_t gain_index(void) { uint32_t i = 0u; while (i < GN_SETS && !(g_gain_mask >> i & 1u)) i++; return i; }
static int gain_alone(void) { return g_gain_mask && !(g_gain_mask & (g_gain_mask - 1u)); }

static void gain_news(unsigned long now) {
    const struct gn *v = &g_gain;
    const uint32_t i = gain_index();
    char b[420];
    if (v->state == g_gain_was) return;
    g_gain_was = v->state;
    if (v->state == GN_BUSY || v->state == GN_NONE || i >= GN_SETS) return;
    if (gain_alone()) gn_keep(g_gain_row[i], g_gain_from[i], g_gain_is[i], v->state, gn_ms_of(v), v->least, now);
    if (g_io.log_fn)
        g_io.log_fn("INFO", "gain: %s %u->%u%s: %s | %u s before, %u s after | GPU behind the commands %.1f -> %.1f ms, from the last end to the commands %.1f -> %.1f ms | its work %+.1f ms%s, sure to %.1f | commands %.1f -> %.1f, frame %.1f -> %.1f, lag %.0f -> %.0f ms",
                    GAIN_KEY[i], g_gain_from[i], g_gain_is[i], gain_alone() ? "" : " and others", GN_NAME[v->state], v->a.n, v->b.n, v->a.tail / 1000.0, v->b.tail / 1000.0, v->a.gap / 1000.0, v->b.gap / 1000.0, v->d / 1000.0, v->least ? " or more" : "",
                    v->err / 1000.0, v->a.sub / 1000.0, v->b.sub / 1000.0, v->a.per / 1000.0, v->b.per / 1000.0, v->a.lag / 1000.0, v->b.lag / 1000.0);
    if (!rec_on()) return;
    snprintf(b, sizeof(b), "{\"what\":\"gain\",\"key\":\"%s\",\"from\":%u,\"to\":%u,\"sets\":%u,\"how\":%u,\"said\":\"%s\",\"diff_us\":%d,\"err_us\":%d,\"least\":%u,\"gap\":[%d,%d],"
             "\"before\":[%u,%d,%d,%d,%d],\"after\":[%u,%d,%d,%d,%d]}", GAIN_KEY[i], g_gain_from[i], g_gain_is[i], g_gain_mask, v->state, GN_NAME[v->state], v->d, v->err, v->least, v->a.gap, v->b.gap,
             v->a.n, v->a.tail, v->a.sub, v->a.per, v->a.lag, v->b.n, v->b.tail, v->b.sub, v->b.per, v->b.lag);          /* seconds, GPU behind, commands, frame, lag: us */
    rec_text(FR_T_TEXT, b, now);
}
/* The game is being told to take them. diff: what is not in it yet; now: 0 = nothing goes in, it has them */
static void gain_applied(const struct vt_state *st, uint32_t diff, unsigned long now) {
    const struct vt_config *c = &st->cfg;
    const uint32_t to[GN_SETS] = { c->low_ask & VT_LOW_SHADOWS ? 0u : c->low_shadows, c->low_ask & VT_LOW_REFL ? 0u : c->low_reflections,
                                   c->low_ask & VT_LOW_VOL ? 0u : c->low_volumetric, c->low_ask & VT_LOW_BVH ? 0u : c->low_bvh };
    uint32_t i, mask = 0u;
    g_gain_changes += now && diff;
    for (i = 0u; i < GN_SETS; i++) mask |= to[i] != g_gain_is[i] && (diff >> i & 1u) ? 1u << i : 0u;
    if (now && mask) {
        g_gain_mask = mask;
        memcpy(g_gain_from, g_gain_is, sizeof(g_gain_from));
        (void)gn_change(&g_gain, now);
        g_gain_was = GN_BUSY;               /* also when there is nothing to compare: that is news */
    }
    memcpy(g_gain_is, to, sizeof(g_gain_is));
}
/* The game put its own back. */
static void gain_lost(void) {
    memset(g_gain_is, 0, sizeof(g_gain_is));
    g_gain_changes++;
    gn_forget(&g_gain);
    gn_end(&g_gain, GN_OTHER);
}
static int gain_stick(void) {               /* the right stick in the last half second, as fg_measure= saw it for each frame */
    const struct fg_trace *t = &g_fg_trace;
    for (uint32_t i = 0u; t->active && i < 15u && i < FG_TRACE_HOLD; i++) {
        const struct fg_trace_frame *f = &t->f[(t->ix - i) % FG_TRACE_HOLD];
        if (f->ix == t->ix - i && (f->know & 1u) && (f->stick[0] > GN_STICK || f->stick[0] < -GN_STICK || f->stick[1] > GN_STICK || f->stick[1] < -GN_STICK)) return 1;
    }
    return 0;
}
static void gain_sample(const struct fg_jit *j, unsigned long now) {
    const uint64_t k = g_fg_sum_key & ~0x37c0ull;           /* without the four settings and whether they wait */
    if (!g_st.cfg.fg || !g_st.cfg.fg_mode || !g_xom_drawing || !g_xom_last_execs || !g_fg_sum_in_ok) return;
    gn_feed(&g_gain, j, gain_stick(), g_fg_moving != 0u, g_fg_sum_in.lag_us, (uint32_t)k ^ (uint32_t)(k >> 32) * 2654435761u, now);
}
static void gain_tick(unsigned long now) {
    if (g_gain.state == GN_BUSY && (g_xom_gfx_refused || !g_xom_gfx_applied)) gn_end(&g_gain, GN_OTHER);
    gn_tick(&g_gain, now);
    gain_news(now);
}

/* ---- for vt_say.h. set: 0 shadows, 1 reflections, 2 clouds and fog, 3 ray tracing ---- */
static int gain_busy(uint32_t set) { return g_gain.state == GN_BUSY && set < GN_SETS && (g_gain_mask >> set & 1u); }
static int gain_text(uint32_t set, char *b, size_t cap) {   /* 0 = the last change was not about this one */
    const uint32_t ms = gn_ms_of(&g_gain);
    b[0] = '\0';
    if (set >= GN_SETS || !(g_gain_mask >> set & 1u)) return 0;
    if (!g_st.cfg.fg || !g_st.cfg.fg_mode) { snprintf(b, cap, "%s", vt_config_one_mode(&g_st.cfg) ? "Applied. Can only be measured while frame generation is active." : "Applied. Can only be measured in Motion 2x or Smooth 2x."); return 1; }
    switch (g_gain.state) {
    case GN_BUSY:  snprintf(b, cap, "Applied. Measuring GPU impact: stand still for a few seconds."); break;
    case GN_LESS:
    case GN_MORE:  snprintf(b, cap, "Applied. %s GPU finishes %s%u ms %s per frame.", gain_alone() ? "The" : "With other changes, the", g_gain.least ? "at least " : "", ms, g_gain.state == GN_LESS ? "faster" : "slower"); break;
    case GN_SAME:  snprintf(b, cap, "Applied. Changes less than 1 ms per frame here."); break;
    case GN_FREE:  snprintf(b, cap, "Applied. No performance change here: GPU had headroom to spare."); break;
    case GN_ROAD:  snprintf(b, cap, "Applied. Could not measure: the scene changed at the same time."); break;
    case GN_NOISY: snprintf(b, cap, "Applied. Could not measure: frame times vary too much here."); break;
    case GN_OTHER: snprintf(b, cap, "Applied. Could not measure: another setting changed at the same time."); break;
    default:       snprintf(b, cap, "Applied. To measure impact, stand still 5 seconds before and after changing it."); break;
    }
    return 1;
}
/* /api/status, "gain": for each level [level, how, ms, when, the level it was compared with]. how: enum gn_r, 5 and 6 = 1 and 2, that much at least. when: on the clock of "say" */
int vt_bridge_gain_json(char *buf, size_t cap) {
    size_t at = 0u;
    uint32_t i, k, n;
    int w = snprintf(buf, cap, "{\"busy\":%u", g_gain.state == GN_BUSY ? 1u : 0u);
    for (i = 0u; w > 0 && i < GN_SETS; i++) {
        at += (size_t)w; if (at >= cap) return -1;
        w = snprintf(buf + at, cap - at, ",\"%s\":[", GAIN_KEY[i]);
        for (k = n = 0u; w > 0 && k < GN_LEVELS; k++) if (g_gain_row[i][k].how) {
            const struct gn_row *r = &g_gain_row[i][k];
            at += (size_t)w; if (at >= cap) return -1;
            w = snprintf(buf + at, cap - at, "%s[%u,%u,%u,%lu,%u]", n++ ? "," : "", k, r->least ? r->how + 4u : r->how, r->ms, r->at / 1000ul, r->vs);
        }
        at += w > 0 ? (size_t)w : 0u; if (at + 1u >= cap) return -1;
        buf[at] = ']'; buf[at + 1u] = '\0'; w = 1;
    }
    at += (size_t)w; if (at + 2u > cap) return -1;
    buf[at] = '}'; buf[at + 1u] = '\0';
    return (int)at + 1;
}
#endif /* VT_GAIN_BRIDGE_H */
