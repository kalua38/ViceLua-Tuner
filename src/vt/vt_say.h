/* vt_say.h -- what became of every change: proven by reading it back, then said, on the TV, on the page and in the log. GPL-3.0.
 *
 * The user (28-12-2026): "if I touch things I never know what I am doing, it only changes on the page; I would like something that truly
 * confirms, not only shows, that a change was applied."
 *
 * A change is followed from the moment it comes in (page or pad). Every 250 ms its probe reads the game, and only reads. What it can come to:
 *   SY_MEASURED  the effect itself was measured after the change: generated images counted, the size the game draws at, our piece in front of the
 *                upscaler writing the numbers of the picture in every frame (what the screen makes of them only an eye can tell), the queue in use, what the runtime says it measured of the pad's lag.
 *   SY_HELD      the game holds the value, in every look of 1.5 s. Whether an eye can see it is not claimed.
 *   SY_SAVED     a setting of ViceTuner itself: it is in force here and on the disk.
 *   SY_LATER     it counts when the game is opened (again).
 *   SY_NOTHING   nothing uses it now: another mode, or this console has that value anyway.
 *   SY_NO        it is not in the game, with the reason.
 * And on the way there: SY_WAIT (a moment; without a sentence: it could not be read or counted right now, which says nothing against it), SY_PLAY (the world has to be on the screen, or somebody else has the turn: no limit of time).
 * For ten seconds after the result the same probe looks on. If the game takes the value back, that is said as well.
 *
 * The TV. Nothing is queued: what is sent is put together at the moment of sending, from what is true then, so the newest state wins. One notice
 * every four seconds at most and not right behind one of a danger; what was changed together comes in one. A result later than 2.5 s is announced by
 * one "Aplicando". How long the console shows a notice, and what it does with many, is not known: hence the four seconds.
 * The call is made right after the masks of the interface got their loan of 300 ms again. In the logs of 27 and 28 December the call and the write of
 * its line to the disk took 3 to 13 ms together. These lines are not forced to the disk, and a call that takes long twice ends all notices but the
 * ones of a danger for this run.
 *
 * Included by vt_bridge.c, behind everything it looks at. */
#ifndef VT_SAY_H
#define VT_SAY_H

enum sy_v { SY_NONE = 0, SY_WAIT, SY_PLAY, SY_MEASURED, SY_HELD, SY_SAVED, SY_LATER, SY_NOTHING, SY_NO };
enum sy_id { SY_FG = 0, SY_MODE, SY_LAG, SY_SHAD, SY_REFL, SY_VOL, SY_BVH, SY_LOD, SY_BANDS, SY_PRESET, SY_SAT, SY_EXP, SY_TEMP, SY_BLOOM, SY_VIG, SY_RES, SY_FPS,
             SY_HUD, SY_SHARP, SY_DEPTH, SY_FOCUS, SY_ATW, SY_AUTO, SY_STEPS, SY_CLIMB, SY_IMAGE, SY_TUNE, SY_QUEUE, SY_MEASURE, SY_KEYS, SY_TV, SY_N };
static const struct { const char *key, *name; } SY_IT[SY_N] = {
    { "fg", "Frame rate" }, { "fg_mode", "Mode" }, { "reflex", "Input lag" },
    { "low_shadows", "Shadows" }, { "low_reflections", "Reflections" }, { "low_volumetric", "Clouds & fog" }, { "low_bvh", "Ray tracing" },
    { "lod_scale", "Draw distance" }, { "dark_edges", "Dark bands" }, { "preset", "Color profile" }, { "saturation", "Saturation" },
    { "exposure", "Exposure" }, { "color_temp", "Color temperature" }, { "bloom", "Bloom" }, { "no_vignette", "Vignette" },
    { "res_pct", "Internal resolution" }, { "fps", "Real FPS cap" }, { "fg_enhanced_hud", "Extra HUD protection" }, { "fg_sharpness", "Sharpness" },
    { "fg_depth_fx", "Depth effect" }, { "fg_dof_focus", "Focus distance" }, { "atw", "Camera turn prediction" }, { "auto_fps", "Dynamic draw distance" },
    { "fg_copy", "Ghosting reduction" }, { "fg_climb", "Auto step-up" }, { "fg_image", "Enhanced image" }, { "fg_tune", "Heavy-scene pacing" },
    { "fg_queue", "Fast GPU queue" }, { "fg_measure", "Frame pacing monitor" }, { "shortcuts", "Controller shortcuts" }, { "tv_msgs", "TV notifications" } };

#define SY_COLOURS (1u << SY_SAT | 1u << SY_EXP | 1u << SY_TEMP | 1u << SY_BLOOM | 1u << SY_VIG)
#define SY_EVERY_MS   250u
#define SY_REST_MS    600u          /* a slider that moves: from the last change on */
#define SY_HOLD_MS    1500u         /* the value has to be there in every look for so long */
#define SY_SOON_MS    2500u         /* later than this: first "Aplicando" */
#define SY_WATCH_MS   10000u        /* and after the result the game may still take it back */
#define SY_APART_MS   4000u
#define SY_BEHIND_MS  3000u         /* after a notice of a danger */
#define SY_SLOW_MS    100u
#define SY_LAST       10u
#define SY_TEXT       200u

struct sy_item {
    uint32_t val, got, last;        /* the value; what it came to (enum sy_v, 0 = not yet); what the probe said last */
    uint32_t tell, owe, unsaid, soon, hand, game, back;     /* he waits for the answer; and for the real one when the game is opened; not on the TV yet; "Aplicando" was
                                     * said; from the pad; the game it was changed in; it was taken back: said already */
    uint32_t wait_ms;
    unsigned long since, same, at, bad;     /* the change; the probe says the same since; the result; not true any more since */
    char why[120];                  /* what was read, for him */
};
static struct {
    struct sy_item it[SY_N];
    uint32_t init, game, touched, slow, mute, bad, seq, n_last;
    unsigned long next, sent, tick;
    /* generated images, over windows of a second of play that begin with a sample */
    unsigned long w_at, w_from, w_seen;
    uint32_t w_flips, w_execs, w_gen, w_real, w_ok;
    uint32_t l_calls, l_hits, l_go;         /* the colours: has our piece worked between two looks? */
    unsigned long l_at, l_from, l_stop;
    char note[SY_TEXT];             /* one sentence that belongs to no setting: a shortcut without a use */
    uint32_t note_lvl;
    char rec[SY_TEXT];              /* and one of the recorder (fg_rec_bridge.h): begun, over, a moment marked */
    uint32_t rec_lvl;
    unsigned long rec_at;
    unsigned long note_at, pad_none;
    struct { unsigned long at; uint32_t kind; char text[SY_TEXT]; } last[SY_LAST];
} g_say;
static char sy_raw[200];            /* the last probe's numbers, for the log */

/* ---- what the TV may show: tv_msgs= 2 all, 1 only what matters, 0 nothing but falls and dangers ---- */
static int tv_may(uint32_t lvl) { return lvl == TV_DANGER || g_st.cfg.tv_msgs >= lvl; }
int vt_bridge_tv_may(uint32_t lvl) { return tv_may(lvl); }
static void tv_out(uint32_t lvl, const char *t) {
    if (tv_may(lvl) && g_io.notify_fn) g_io.notify_fn("%s", t);
}

/* ---- the settings as they are ---- */
static uint32_t sy_f(float f) { uint32_t u; f += 0.0f; memcpy(&u, &f, 4u); return u; }
static uint32_t sy_val(uint32_t id) {
    const struct vt_config *c = &g_st.cfg;
    const struct vt_sliders *s = &g_st.sliders;
    switch (id) {
    case SY_FG: return c->fg ? 1u : c->fps > 60u ? 3u : c->fps > 30u ? 2u : 0u;               case SY_MODE: return c->fg_mode;        case SY_LAG: return c->reflex;
    case SY_SHAD: return c->low_shadows;    case SY_REFL: return c->low_reflections; case SY_VOL: return c->low_volumetric; case SY_BVH: return c->low_bvh;
    case SY_LOD: return c->lod_scale;       case SY_BANDS: return c->dark_edges;    case SY_PRESET: return c->preset;       case SY_SAT: return sy_f(s->saturation);
    case SY_EXP: return sy_f(s->exposure);  case SY_TEMP: return sy_f(s->color_temp); case SY_BLOOM: return sy_f(s->bloom); case SY_VIG: return s->no_vignette;
    case SY_RES: return c->res_pct;         case SY_FPS: return 0u;         /* fps= goes with fg=: one choice */             case SY_HUD: return c->fg_enhanced_hud; case SY_SHARP: return c->fg_sharpness;
    case SY_DEPTH: return c->fg_depth_fx;   case SY_FOCUS: return c->fg_dof_focus;  case SY_ATW: return c->atw;             case SY_AUTO: return c->auto_fps;
    case SY_STEPS: return c->fg_copy;       case SY_CLIMB: return c->fg_climb;      case SY_IMAGE: return c->fg_image != 0u; case SY_TUNE: return c->fg_tune;
    case SY_QUEUE: return c->fg_queue;      case SY_MEASURE: return c->fg_measure;  case SY_KEYS: return c->shortcuts;      default: return c->tv_msgs;
    }
}
static const char *const SY_FRAMES[] = { "30, stock", "30 to 60", "up to 60", "unlocked" };
static const char *sy_word(uint32_t id, char *b, size_t cap) {
    static const char *const mode[] = { "Low-Latency 2x", "Smooth 2x", "Smooth 3x", "Motion 2x" }, *const lag[] = { "normal", "low", "minimum" },
        *const shad[] = { "original", "low", "very low", "minimum", "no ray tracing" }, *const depth[] = { "off", "foreground sharpness", "depth blur" }, *const tv[] = { "none", "important only", "all" },
        *const look[VT_PRESET_COUNT] = { "original", "Neon", "Crisp", "Cinema", "Clear Night", "Sunset", "OLED Black", "Natural", "Urban Gray", "B&W Noir", "Cyber Cyan",
                                         "VHS Retro", "Tropical", "Teal & Orange", "Sepia", "Emerald" };
    const uint32_t v = sy_val(id);
    const struct vt_sliders *s = &g_st.sliders;
    float f = 0.0f;
    switch (id) {
    case SY_MODE:   return mode[v & 3u];
    case SY_LAG:    return lag[v < 3u ? v : 2u];
    case SY_SHAD:   return shad[v <= VT_SHADOWS_MOST ? v : 0u];
    case SY_REFL:   return v ? "light" : "original";
    case SY_VOL:    return v ? "light" : "original";
    case SY_BVH:    return v ? "light" : "original";
    case SY_BANDS:  return v ? "remove" : "original";
    case SY_VIG:    return v ? "remove" : "original";
    case SY_PRESET: return look[v < VT_PRESET_COUNT ? v : 0u];
    case SY_DEPTH:  return depth[v < 3u ? v : 0u];
    case SY_TV:     return tv[v < 3u ? v : 2u];
    case SY_TUNE: case SY_STEPS: case SY_CLIMB:
        return v ? "on" : "off";
    case SY_KEYS:   return v ? "on" : "off";
    case SY_FG:     return SY_FRAMES[v & 3u];
    case SY_HUD: case SY_IMAGE: case SY_QUEUE: case SY_ATW: case SY_MEASURE: return v ? "on" : "off";
    case SY_LOD: case SY_SHARP:
        if (!v) return id == SY_LOD ? "original" : "off";
        snprintf(b, cap, "%u%%", v);
        return b;
    case SY_RES:
        if (!vr_size(v)) return "original";
        snprintf(b, cap, "%up", vr_size(v) * 36u);
        return b;
    case SY_SAT: f = s->saturation; break;
    case SY_EXP: f = s->exposure; break;
    case SY_TEMP: f = s->color_temp; break;
    case SY_BLOOM: f = s->bloom; break;
    case SY_AUTO: if (!v) return "off"; /* fall through */
    default: snprintf(b, cap, "%u", v); return b;
    }
    snprintf(b, cap, "%.2f", (double)f);
    return b;
}

/* ---- the probes. They only read ---- */
#define SY_IS(v, ...) do { snprintf(why, cap, __VA_ARGS__); return v; } while (0)
#define SY_RAW(...)   snprintf(sy_raw, sizeof(sy_raw), __VA_ARGS__)
#define SY_LOADING    "Applies once the game finishes loading."
#define SY_NO_PLACE   "ViceLua Tuner could not locate that setting in this session."        /* he plays already, so "when it has loaded" would not be true */
static int sy_ctrl(struct fg_rt_ctrl *c) {              /* what the runtime in the game goes by, read back */
    memset(c, 0xa5, sizeof(*c));
    if (!g_st.xom_fg_active || !g_st.xom_fg_data_va || g_io.read_mem((uint32_t)g_st.game_pid, g_st.xom_fg_data_va + XOM_FG_CTRL_PAGE_OFF, (uint8_t *)c, sizeof(*c)) != 0 ||
        c->fg_paused > 1u || c->fg_mode > 3u) return 0;
    SY_RAW("paused %u mode %u atw_off %u flags %08x, %u generated + %u drawn/s, jit %u, lag %u us", c->fg_paused, c->fg_mode, c->atw_disabled, c->pp_flags, g_say.w_gen, g_say.w_real,
           g_st.fg_jit, g_st.fg_lag_us);
    return 1;
}
/* The means over up to ten seconds of play. The first second after a menu, a change or the start of a game does not count: the images have only
 * begun. Nor does the last one before a menu, which is half a menu: the newest second waits (hold) until the next one is play as well. ("Crea 21 imágenes por segundo" was
 * such a second, said once and never again.) */
#define RT_N 10u
static struct { uint32_t n, at, skip, hold[3], d[RT_N], gen[RT_N], real[RT_N]; unsigned long from; uint64_t frames; } g_rate;
static void rate_again(void) { memset(&g_rate, 0, sizeof(g_rate)); g_rate.skip = 1u; }
static void rate_add(uint32_t d, uint32_t gen, uint32_t real) {
    if (g_rate.skip) { g_rate.skip = 0u; return; }
    if (g_rate.hold[0]) {
        g_rate.d[g_rate.at] = g_rate.hold[0]; g_rate.gen[g_rate.at] = g_rate.hold[1]; g_rate.real[g_rate.at] = g_rate.hold[2];
        g_rate.at = (g_rate.at + 1u) % RT_N;
        if (g_rate.n < RT_N) g_rate.n++;
    }
    g_rate.hold[0] = d; g_rate.hold[1] = gen; g_rate.hold[2] = real;
}
/* 0 = nothing measured yet, else the seconds; per second, in tenths */
static uint32_t rate_now(uint32_t *real, uint32_t *gen) {
    uint64_t d = 0u, g = 0u, r = 0u;
    for (uint32_t i = 0u; i < g_rate.n; i++) { d += g_rate.d[i]; g += g_rate.gen[i]; r += g_rate.real[i]; }
    *real = d ? (uint32_t)((r * 10000u + d / 2u) / d) : 0u;
    *gen = d ? (uint32_t)((g * 10000u + d / 2u) / d) : 0u;
    return d ? (uint32_t)((d + 500u) / 1000u) : 0u;
}
/* A game that was opened without generation: nothing of ours is in it, only its own counter of frames, menus included. */
static void rate_plain(unsigned long now) {
    const uint64_t f = g_st.shm.frame_count;
    if (!g_st.game_attached || g_st.xom_fg_active || !g_xom_fwtimer_rva) { g_rate.from = 0ul; return; }
    if (g_rate.from && now - g_rate.from < 1000u) return;
    if (g_rate.from && now - g_rate.from < 3000u && f > g_rate.frames && f - g_rate.frames < 400u) rate_add((uint32_t)(now - g_rate.from), 0u, (uint32_t)(f - g_rate.frames));
    g_rate.from = now;
    g_rate.frames = f;
}
static void sy_count(void) {                            /* the samples of vt_bridge_poll, every half second */
    const unsigned long at = g_last_xom_fg_ms;
    const uint32_t f = g_st.fg_flips, e = g_xom_last_execs;
    unsigned long d;
    if (at == g_say.w_seen) return;
    g_say.w_seen = at;
    d = at - g_say.w_at;
    if (!he_plays() || !g_say.w_at || f < g_say.w_flips || e < g_say.w_execs || d > 3000u) {
        g_say.w_ok = 0u;
        g_say.w_at = he_plays() ? at : 0ul;
        g_rate.skip = 1u;
        g_rate.hold[0] = 0u;
    } else if (d >= 1000u) {
        g_say.w_gen  = (uint32_t)(((uint64_t)(f - g_say.w_flips) * 1000u + d / 2u) / d);
        g_say.w_real = (uint32_t)(((uint64_t)(e - g_say.w_execs) * 1000u + d / 2u) / d);
        g_say.w_from = g_say.w_at;
        rate_add((uint32_t)d, f - g_say.w_flips, e - g_say.w_execs);
        g_say.w_ok = 1u;
        g_say.w_at = at;
    } else return;
    g_say.w_flips = f;
    g_say.w_execs = e;
}
static int sy_counted(const struct sy_item *t) { return g_say.w_ok && g_say.w_real >= 5u && g_say.w_from >= t->since; }     /* a whole second that began after it */

/* "30 real and 60 on screen, 10 s avg." */
static void sy_rate(uint32_t v, char *b, size_t cap) {
    uint32_t real, gen, s = rate_now(&real, &gen);
    if (!s) { s = 1u; real = g_say.w_ok ? g_say.w_real * 10u : (uint32_t)(g_st.live_fps * 10.0f); gen = g_say.w_ok ? g_say.w_gen * 10u : 0u; }
    if (v == 1u) snprintf(b, cap, "%u real and %u on screen (%u s avg).", (real + 5u) / 10u, (real + gen + 5u) / 10u, s);
    else         snprintf(b, cap, "%u real FPS (%u s avg).%s", (real + 5u) / 10u, s, v == 3u && !g_st.hz120_active ? " This display tops out at 60 Hz." : "");
}
static void sy_fg_text(const struct sy_item *t, char *b, size_t cap) {
    char r[90];
    sy_rate(t->val, r, sizeof(r));
    if (g_st.xom_fg_active && !he_plays()) snprintf(b, cap, "%s In-game: %s", t->val == 1u ? "No generated frames in menus." : "Currently in a menu.", r);
    else snprintf(b, cap, "%s%s", r, t->hand && !t->val ? " Press L1 + R1 + Down to re-enable." : "");
}
static int sy_fg(const struct sy_item *t, char *why, size_t cap) {
    const uint32_t us = 1000000u / xom_want_fps(&g_st), on = t->val == 1u;
    uint32_t has = 0u;
    struct fg_rt_ctrl c;
    if (t->val > 1u) {
        if (g_fps_try.held) SY_IS(SY_NO, "Could not save to console: game remains at 30 FPS.");
        if (!g_fps_try.in) SY_IS(SY_PLAY, SY_LOADING);
        if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + vt_profile_get()->g_target_frametime_us_rva, (uint8_t *)&has, 4u) != 0 || has != us) SY_IS(SY_WAIT, "The game did not accept the change.");
    }
    if (!g_st.xom_fg_active) {
        SY_RAW("not in the game");
        if (!on) {
            if (!g_rate.n) SY_IS(SY_PLAY, SY_LOADING);
            sy_fg_text(t, why, cap);
            return SY_MEASURED;
        }
        SY_IS(SY_PLAY, SY_LOADING);
    }
    if (!sy_ctrl(&c)) SY_IS(SY_WAIT, "%s", "");
    if (c.fg_paused != !on) SY_IS(SY_WAIT, "The game does not hold that value.");
    if (!he_plays()) SY_IS(SY_PLAY, t->hand && !on ? "Nothing to pause here: the game is in a menu." : "Verified once you return to gameplay.");
    if (g_st.fg_reg_state & 128u) SY_IS(SY_NO, "Display format is not supported.");
    if (!sy_counted(t)) SY_IS(SY_WAIT, "%s", "");
    if (on ? g_say.w_gen >= 10u : !g_say.w_gen) { sy_fg_text(t, why, cap); return SY_MEASURED; }
    SY_IS(SY_WAIT, on ? "Almost no frames are being generated." : "Frames are still being generated.");
}
/* Something the runtime reads in its control page. mask: the bits of pp_flags it lies in */
static int sy_runtime(uint32_t id, const struct sy_item *t, char *why, size_t cap) {
    const struct vt_config *v = &g_st.cfg;
    const uint32_t want = vt_pack_fg_pp_flags(v);
    struct fg_rt_ctrl c;
    uint32_t mask = 0u;
    if ((id == SY_HUD || id == SY_ATW) && vt_config_one_mode(v)) SY_IS(SY_NOTHING, "Has no effect on your game copy.");
    if (id == SY_HUD && v->fg_mode != 3u) SY_IS(SY_NOTHING, "Only active in Motion 2x.");
    if (id == SY_ATW && v->fg_mode) SY_IS(SY_NOTHING, "Only active in Low-Latency 2x.");
    if ((id == SY_SHARP || id == SY_DEPTH || id == SY_FOCUS) && !g_st.hz120_active && v->fg_mode) SY_IS(SY_NOTHING, "Inactive on a 60 Hz display.");
    if (!v->fg) SY_IS(SY_NOTHING, "Active when frame generation is enabled.");
    if (!g_st.xom_fg_active) SY_IS(SY_PLAY, SY_LOADING);
    if (!sy_ctrl(&c)) SY_IS(SY_WAIT, "%s", "");
    mask = id == SY_LAG ? 9u << 24 : id == SY_HUD ? 4u << 24 : id == SY_SHARP ? 0xffu : id == SY_DEPTH ? 0xff00u : id == SY_FOCUS ? 0xff0000u : 0u;
    if (c.fg_paused || c.fg_mode != v->fg_mode || ((c.pp_flags ^ want) & mask) || (id == SY_ATW && c.atw_disabled != !v->atw)) SY_IS(SY_WAIT, "The game does not hold that value.");
    if (id == SY_MODE || id == SY_LAG) {
        if (!he_plays()) SY_IS(SY_PLAY, "Verified once you return to gameplay.");
        if (!sy_counted(t)) SY_IS(SY_WAIT, "%s", "");
    }
    if (id == SY_MODE) {
        if (g_say.w_gen < 10u) SY_IS(SY_WAIT, "Almost no frames are being generated.");
        SY_IS(SY_HELD, "Mode active, generating %u FPS.", g_say.w_gen);
    }
    if (id == SY_LAG && v->reflex && v->fg_mode) {
        if (g_st.fg_jit == 4u) SY_IS(SY_NO, "Unavailable in this session: input runs stock.");
        if (g_st.fg_jit == 3u) SY_IS(SY_HELD, "Active, temporarily backing off here to avoid stutter.");
        if (g_st.fg_jit != 2u) SY_IS(t->wait_ms > 20000u ? SY_HELD : SY_WAIT, "Active; latency not measured yet.");
        if (g_st.fg_lag_us) SY_IS(SY_MEASURED, "Current controller-to-display latency: %u ms.", (g_st.fg_lag_us + 500u) / 1000u);
    }
    if (id == SY_LAG && g_st.fg_lag_us) SY_IS(SY_HELD, "Active. Current controller-to-display latency: %u ms.", (g_st.fg_lag_us + 500u) / 1000u);
    SY_IS(SY_HELD, "Applied in-game.%s", id == SY_HUD && v->fg_enhanced_hud ? " Most noticeable around the minimap border." : "");
}
static int sy_gfx(uint32_t id, const struct sy_item *t, char *why, size_t cap) {
    const uint32_t bit = id == SY_SHAD ? XOM_GFX_SHADOWS : id == SY_REFL ? XOM_GFX_REFL : id == SY_VOL ? XOM_GFX_VOL : XOM_GFX_BVH, ask = g_st.cfg.low_ask;
    struct xom_gfx_stock now, want;
    uint32_t wh[2], own;
    if (t->val && (ask & bit)) SY_IS(SY_NOTHING, "Not active yet: confirm at the top of the page.");
    if (!g_xom_gfx_mgr_va && he_plays()) SY_IS(SY_WAIT, SY_NO_PLACE);
    if (!g_xom_gfx_mgr_va || !g_xom_gfx_now_ok) SY_IS(SY_PLAY, SY_LOADING);
    if (!xom_gfx_there((uint32_t)g_st.game_pid, g_st.game_base, &now, wh)) SY_IS(SY_WAIT, "%s", "");
    xom_gfx_want(&g_st, ask, &want);
    own = !(xom_gfx_diff(&want, &g_xom_gfx_stock) & bit);
    SY_RAW("shad %u soft %u rt %u/%u refl %u vol %u/%u bvh %u, state %d wait %d", now.shad, now.soft, now.rt_shad, now.rt_lod_shad, now.refl, now.vol_l, now.vol_r, now.bvh,
           g_xom_gfx_refused, g_st.gfx_wait);
    if (!(xom_gfx_diff(&want, &now) & bit) && !g_xom_gfx_verify && !g_xom_gfx_dirty) {
        if (t->val && own) SY_IS(SY_NOTHING, "No change: your console already uses this level.");
        if (t->tell && gain_text(id - SY_SHAD, why, cap)) return SY_HELD;       /* and what it gives (vt_gain.h) */
        SY_IS(SY_HELD, t->val ? "Applied: the game holds this value." : "Restored to stock value.");
    }
    if (g_xom_gfx_refused && g_xom_gfx_stale) SY_IS(SY_NO, "Would also overwrite other game settings. Close the in-game settings menu and try again.");
    if (g_xom_gfx_refused) SY_IS(SY_NO, "The game rejected it and kept its stock value.");
    if (!g_st.gfx_wait) SY_IS(SY_WAIT, "The game rejected it and kept its stock value.");
    if (g_st.cfg.low_auto == 2u) SY_IS(SY_NO, "The last session crashed after applying it. Click Apply now on the page.");
    if (g_xom_auto_n >= XOM_AUTO_MOST) SY_IS(SY_NO, "The game keeps reverting it. Click Apply now on the page.");
    if (!g_st.xom_fg_active && !g_st.cfg.fg) SY_IS(SY_PLAY, "Once in-game, click Apply now on the page.");
    SY_IS(SY_PLAY, g_xom_auto_hand && g_xom_auto_calm && !he_plays() ? "Applies automatically once you return to gameplay." : "Applies automatically after a few seconds in-game.");
}
static int sy_lod(const struct sy_item *t, char *why, size_t cap) {
    const float want = t->val || g_st.auto_lod < 0.999f ? xom_effective_lod(&g_st) : 1.0f;
    float f = 0.0f;
    if (!vt_profile_get()->g_lod_scale_rva || g_io.read_mem((uint32_t)g_st.game_pid, g_st.game_base + vt_profile_get()->g_lod_scale_rva, (uint8_t *)&f, 4u) != 0 ||
        !(f >= 0.1f && f <= 4.0f)) SY_IS(SY_WAIT, "%s", "");
    SY_RAW("the game has %.3f, asked %.3f", (double)f, (double)want);
    if (f - want < 0.005f && want - f < 0.005f) {
        if (t->val) SY_IS(SY_HELD, "Active at %u%%. Most noticeable on distant objects.", (uint32_t)(f * 100.0f + 0.5f));
        SY_IS(SY_HELD, "Using game stock.");
    }
    SY_IS(SY_WAIT, "The game did not accept it: still at %u%%.", (uint32_t)(f * 100.0f + 0.5f));
}
/* Every turn: the counters of our piece move, so the numbers of the picture go through ours in every frame. */
static void sy_through(unsigned long now) {
    struct lk_page p;
    const unsigned long gap = now - g_say.l_at;
    if (!look_can() || g_look.pid != (uint32_t)g_st.game_pid || g_look.state != LK_ON || !he_plays()) { g_say.l_go = 0u; g_say.l_stop = 0ul; return; }
    memset(&p, 0, sizeof(p));
    if (lk_rd(&g_look, g_look.data + LK_PAGE_OFF, &p, offsetof(struct lk_page, tab)) != 0) return;
    g_say.l_go = gap <= 1000u && p.pub == g_look.pub && p.pub <= 1u && p.calls != g_say.l_calls && p.hits != g_say.l_hits ? g_say.l_go + 1u : 0u;
    if (!g_say.l_go) g_say.l_from = now;
    g_say.l_stop = g_say.l_go ? 0ul : g_say.l_stop ? g_say.l_stop : now;
    g_say.l_calls = p.calls;
    g_say.l_hits = p.hits;
    g_say.l_at = now;
}
/* Does this setting ask for anything of ours? At its neutral value it does not, whatever else goes through our piece (the bands, a profile). */
static int sy_asks(uint32_t id) {
    const struct vt_sliders *s = &g_st.sliders;
    uint32_t i, n = 0u;
    switch (id) {
    case SY_SAT: return fabsf(s->saturation - 1.0f) > 0.01f;    /* as vt_build_shm */
    case SY_BLOOM: return fabsf(s->bloom - 1.0f) > 0.01f;
    case SY_EXP: return fabsf(s->exposure) > 0.01f;
    case SY_TEMP: return fabsf(s->color_temp) > 0.01f;
    case SY_VIG: return s->no_vignette != 0u;
    case SY_BANDS: return g_st.cfg.dark_edges != 0u;
    default: for (i = 0u; i < LK_BANDS; i++) n += g_look.want[i].off != 0u; return n != 0u;
    }
}
static int sy_look(uint32_t id, const struct sy_item *t, char *why, size_t cap) {
    const int bands = id == SY_BANDS, ours = sy_asks(id);
    uint32_t i, off = 0u;
    if (bands && t->val > 1u) SY_IS(SY_SAVED, "Test value: check its status in Graphics.");
    if (!look_can()) {
        if (g_st.is_pro || vt_profile_get()->vt_tc_var_count != LK_VARS) SY_IS(SY_NO, "Not supported on this console.");
        if (!g_st.cfg.fg) SY_IS(SY_PLAY, "Requires frame generation enabled in-game.");
        SY_IS(SY_PLAY, SY_LOADING);
    }
    if (g_look.pid != (uint32_t)g_st.game_pid || !g_look.asked) SY_IS(SY_WAIT, "%s", "");
    SY_RAW("state %d why %d, %u asked, calls %u hits %u", g_look.state, g_look.why, g_look.nwant, g_say.l_calls, g_say.l_hits);
    if (!g_look.nwant) {
        if (g_look.state == LK_ON || g_look.state == LK_LEAVE) SY_IS(SY_WAIT, "%s", "");
        if (bands && g_edges.pid == (uint32_t)g_st.game_pid && (g_grad.changed || g_edges.dirty || g_keys.dirty)) SY_IS(SY_WAIT, "Not all game values have been restored yet.");      /* the other way, in the weathers and the memory */
        SY_IS(SY_HELD, bands ? "Using stock bands." : "Using stock colors.");
    }
    if (g_look.state == LK_HELD) SY_IS(SY_NO, "The last session ended right after enabling this, so it was skipped. Pick another value to retry.");
    if (g_look.state == LK_FAIL) SY_IS(SY_NO, bands ? "Failed in this session. ViceLua Tuner will try another method." : "Failed in this session: keeping stock colors.");
    if (g_look.state != LK_ON) SY_IS(SY_PLAY, "Applies automatically in-game.");
    for (i = 0u; i < LK_N; i++)
        off += memcmp(&g_look.have[i], &g_look.want[i], sizeof(g_look.have[i])) != 0;
    if (off || !g_look.pub_ms) SY_IS(SY_WAIT, "%s", "");
    if (!he_plays()) SY_IS(SY_PLAY, "Verified once you return to gameplay.");
    if (g_say.l_go < 2u || g_say.l_from < t->since) {
        if (g_say.l_go >= 2u) g_say.l_go = 0u, g_say.l_from = g_say.tick;          /* from the beginning, for this one */
        SY_IS(SY_WAIT, "%s", !g_say.l_stop || g_say.tick - g_say.l_stop < 1000u ? "" : "The game is not reading the new values.");
    }
    if (!ours) SY_IS(SY_MEASURED, bands ? "Using stock bands." : id == SY_PRESET ? "Using stock colors." : "At stock value: no active change.");
    SY_IS(SY_MEASURED, "Applied every frame. %s", bands ? "If the sky flickers, revert to Original." : id == SY_VIG ? "Check the corners while running or aiming." :
          id == SY_EXP || id == SY_BLOOM ? "Check the lighting." : "Check the colors.");
}
static int sy_res(const struct sy_item *t, char *why, size_t cap) {
    const uint32_t want = vr_size(t->val) ? vr_size(t->val) * 36u : 1440u, h = g_vr.pid == (uint32_t)g_st.game_pid && g_vr.h ? g_vr.h : g_draw_h;
    SY_RAW("draws %u lines (upscaler %u, vectors %u), asked %u, state %u", h, g_vr.h, g_draw_h, want, g_vr.state);
    if (h == want) SY_IS(SY_MEASURED, "Game is rendering at %ux%u.", h * 16u / 9u, h);
    if (t->game == g_say.game) SY_IS(SY_LATER, "Close and reopen the game.");      /* chosen while this game was running */
    if (!h) SY_IS(SY_PLAY, "Verified once in-game.");
    if (g_vr.state == VR_FELL) SY_IS(SY_NO, "The last session with this resolution crashed early, so it was skipped. Game is rendering at %up.", h);
    if (g_vr.state == VR_LATE || g_vr.state == VR_NO_PLACE || g_vr.state == VR_OPEN) SY_IS(SY_NO, "The game started before this could apply and renders at %up. Close and reopen it.", h);
    SY_IS(SY_NO, "The game did not take it and renders at %up.", h);
}
static int sy_steps(const struct sy_item *t, char *why, size_t cap) {
    struct fg_rt_ctrl c;
    if (!g_st.cfg.fg || !(g_st.cfg.fg_mode & 1u)) SY_IS(SY_NOTHING, vt_config_one_mode(&g_st.cfg) ? "Only active while frame generation is enabled." : "Only active in Smooth 2x or Motion 2x.");
    if (!g_st.xom_fg_active) { if (t->val) SY_IS(SY_PLAY, SY_LOADING); SY_IS(SY_HELD, "Running stock."); }
    if (!sy_ctrl(&c)) SY_IS(SY_WAIT, "%s", "");
    SY_RAW("asked %u, at work %u, told %u, state %s", t->val, g_fg_copy.live, FG_COPY_STAGE(c.pp_flags), fg_copy_state_name[g_fg_copy.state]);
    if (!t->val && !g_fg_copy.live && !FG_COPY_STAGE(c.pp_flags)) SY_IS(SY_MEASURED, "Running stock.");
    if (!t->val) SY_IS(SY_WAIT, "%s", "");
    if (!fg_best_here()) SY_IS(SY_NO, "Only basic mode is supported on this console or display.");
    if (g_fg_guard.stopped) SY_IS(SY_NO, "Paused automatically; running in basic mode.");
    if (g_fg_copy.state == FG_COPY_S_NO_MEM) SY_IS(SY_LATER, "Applies after closing and reopening the game.");
    if (g_fg_copy.live == t->val) SY_IS(SY_MEASURED, "Active.");
    SY_IS(SY_PLAY, "Starts automatically in-game.");
}
static int sy_image(const struct sy_item *t, char *why, size_t cap) {
#ifdef VT_HAS_SHKIT
    const uint32_t open = g_fg_sh.open & VT_FG_SHADERS_DRAW;
    SY_RAW("open %u of %u, state %d", g_fg_sh.open, g_st.cfg.fg_shaders, (int)g_fg_sh.state);
    if (!t->val) { if (open) SY_IS(SY_WAIT, "Still active."); SY_IS(SY_MEASURED, "No longer used on generated frames."); }
    if (!fg_best_here()) SY_IS(SY_NO, "Only basic mode is supported on this console or display.");
    if (g_fg_copy.state == FG_COPY_S_NO_MEM) SY_IS(SY_LATER, "Applies after closing and reopening the game.");
    if (open) SY_IS(SY_MEASURED, "Active on generated frames.");
    SY_IS(SY_PLAY, "Starts automatically in-game.");
#else
    (void)t;
    SY_IS(SY_SAVED, "Saved on console.");
#endif
}
static int sy_queue(const struct sy_item *t, char *why, size_t cap) {
    struct fg_lane l;
    memset(&l, 0, sizeof(l));
    if (!g_st.xom_fg_active) { if (t->val) SY_IS(SY_PLAY, SY_LOADING); SY_IS(SY_SAVED, "Saved on console."); }
    if (g_io.read_mem((uint32_t)g_st.game_pid, g_st.xom_fg_data_va + FG_LANE_PAGE_OFF, (uint8_t *)&l, sizeof(l)) != 0 || l.magic != FG_LANE_MAGIC) SY_IS(SY_WAIT, "%s", "");
    SY_RAW("in use %02x, phase %d", l.queue ? l.queue : 0x48u, (int)g_fg_qt.phase);
    if (!t->val) { if (l.queue) SY_IS(SY_WAIT, "Still active."); SY_IS(SY_MEASURED, "Back on the default GPU queue."); }
    if (l.queue == FG_BEST_QUEUE) SY_IS(SY_MEASURED, "Frames are running on the fast queue.");
    if (!fg_best_here()) SY_IS(SY_NO, "Only basic mode is supported on this console or display.");
    if (g_st.cfg.fg_queue_dead && g_fg_qt.phase == FG_QT_OVER) SY_IS(SY_NO, "Failed once: resting this session and retrying next launch.");
    if (g_fg_qt.phase == FG_QT_OVER) SY_IS(SY_NO, "Disabled for this session: using default queue. Re-enables on next launch.");     /* somebody else was seen in it */
    SY_IS(SY_PLAY, "Starts automatically in-game.");
}
static int sy_probe(uint32_t id, const struct sy_item *t, char *why, size_t cap) {
    why[0] = '\0';
    sy_raw[0] = '\0';
    switch (id) {               /* these are ours */
    case SY_CLIMB: case SY_TUNE: case SY_MEASURE: case SY_KEYS: case SY_TV: case SY_AUTO: case SY_FPS:
        if (g_cfg_save_dirty) SY_IS(SY_WAIT, "Could not save on console: storage may be full.");
        SY_IS(SY_SAVED, id == SY_TV && !t->val ? "Saved. Only crashes and warnings will be shown." : "Saved on console.");
    default: break;
    }
    if (!look_open() && g_st.cfg.xom_seen && (id == SY_BANDS || id == SY_PRESET || (SY_COLOURS & 1u << id))) {      /* no promise, and no "Comprobado" on the ground of counters */
        if (id == SY_PRESET ? t->val != 0u : sy_asks(id)) SY_IS(SY_NO, "This does not reach the image on your copy of the game.");
        SY_IS(SY_SAVED, id == SY_BANDS ? "Using stock bands." : "Using stock colors.");
    }
    if (!g_st.game_attached) SY_IS(SY_LATER, t->tell && !t->got && t->game && t->game == g_say.game ? "The game closed before it could be verified. Takes effect on launch." : "Takes effect when you launch the game.");
    if (!g_st.xom_mode || !g_io.read_mem) SY_IS(SY_SAVED, "Saved. Not verified on this copy of the game.");
    switch (id) {
    case SY_FG: return sy_fg(t, why, cap);
    case SY_SHAD: case SY_REFL: case SY_VOL: case SY_BVH: return sy_gfx(id, t, why, cap);
    case SY_LOD: return sy_lod(t, why, cap);
    case SY_BANDS: case SY_PRESET: case SY_SAT: case SY_EXP: case SY_TEMP: case SY_BLOOM: case SY_VIG: return sy_look(id, t, why, cap);
    case SY_RES: return sy_res(t, why, cap);
    case SY_STEPS: return sy_steps(t, why, cap);
    case SY_IMAGE: return sy_image(t, why, cap);
    case SY_QUEUE: return sy_queue(t, why, cap);
    default: return sy_runtime(id, t, why, cap);
    }
}

/* ---- from a change to its result ---- */
static void sy_begin(uint32_t id, uint32_t tell, uint32_t hand, unsigned long now) {
    struct sy_item *t = &g_say.it[id];
    t->val = sy_val(id);
    t->got = t->last = t->unsaid = t->soon = t->wait_ms = t->back = 0u;
    t->tell = tell;
    t->hand = hand;
    if (tell) t->owe = 0u, t->game = g_st.game_attached ? g_say.game : 0u;
    t->since = t->same = now;
    t->bad = t->at = 0ul;
    t->why[0] = '\0';
    if (id == SY_FG) rate_again();
    if (tell && (id == SY_FG || id == SY_MODE || id == SY_LAG)) g_say.w_at = g_say.w_ok = 0u;     /* the second that is counted begins now */
}
/* A key that came in: the same value again is a question too. */
void vt_bridge_say_key(const char *key) {
    uint32_t i;
    if (strcmp(key, "fps") == 0) key = "fg";
    if (strcmp(key, "fg") == 0) g_fps_fell = 0u;
    for (i = 0u; i < SY_N; i++)
        if (strcmp(key, SY_IT[i].key) == 0 || (strncmp(key, "sl_", 3u) == 0 && strcmp(key + 3, SY_IT[i].key) == 0)) g_say.touched |= 1u << i;
}
/* Everything the user can have changed has just been taken over. only: the pad, and which one; -2: "Aplicar ahora", the graphics that he has saved */
static void say_user(int only) {
    const unsigned long now = now_ms();
    uint32_t i, new_ = 0u, t = g_say.touched;
    g_say.touched = 0u;
    if (!g_say.init) return;
    for (i = 0u; i < SY_N; i++) new_ |= g_say.it[i].val != sy_val(i) ? 1u << i : 0u;
    if (only >= 0) t = 1u << only;
    if (only == -2) for (i = SY_SHAD; i <= SY_BVH; i++) t |= sy_val(i) ? 1u << i : 0u;
    else if (new_ | (t & (t - 1u))) t = 0u;                      /* of many keys only those that say something new */
    if ((new_ | t) & 1u << SY_PRESET) {                     /* a profile sets the others: one answer */
        for (i = 0u; i < SY_N; i++) if (new_ & SY_COLOURS & 1u << i) sy_begin(i, 0u, 0u, now);
        new_ &= ~SY_COLOURS;
    }
    for (i = 0u; i < SY_N; i++) if ((new_ | t) & 1u << i) sy_begin(i, 1u, only >= 0, now);
}
/* Never WARN: that forces the line to the disk, once for each of them, and the masks wait. */
static void sy_log(uint32_t id, const char *lvl, const char *what) {
    static const char *const V[] = { "?", "waits", "waits for play", "measured", "held by the game", "saved", "at the next start", "nothing uses it", "NOT in force" };
    char w[48];
    if (g_io.log_fn) g_io.log_fn(lvl, "say: %s=%s: %s%s, %lu ms after the change | %s", SY_IT[id].key, sy_word(id, w, sizeof(w)), what, V[g_say.it[id].got],
                                 g_say.it[id].at - g_say.it[id].since, sy_raw[0] ? sy_raw : "-");
}
static void sy_remember(uint32_t kind, unsigned long at, const char *text) {
    if (g_say.n_last == SY_LAST) memmove(&g_say.last[0], &g_say.last[1], sizeof(g_say.last[0]) * --g_say.n_last);
    g_say.last[g_say.n_last].at = at;
    g_say.last[g_say.n_last].kind = kind;
    snprintf(g_say.last[g_say.n_last++].text, SY_TEXT, "%s", text);
    g_say.seq++;
}
/* The recording gets every result, his changes and those nobody waits for: what it was set to, what it came to and how sure that is. */
static void sy_to_rec(uint32_t id) {
    static const char *const V[] = { "", "", "", "measured", "held", "saved", "later", "unused", "no" };
    const struct sy_item *t = &g_say.it[id];
    char w[48], b[512];
    if (!rec_on() || t->got < SY_MEASURED) return;
    snprintf(b, sizeof(b), "{\"key\":\"%s\",\"value\":\"%s\",\"proof\":\"%s\",\"his\":%u,\"pad\":%u,\"back\":%u,\"ms\":%lu,\"why\":\"%s\"}", SY_IT[id].key, sy_word(id, w, sizeof(w)), V[t->got],
             (t->tell || t->owe) != 0u, t->hand, t->back, t->at - t->since, t->why);
    rec_text(FR_T_CHANGE, b, now_ms());
}
static void say_all_to_rec(void) { for (uint32_t i = 0u; g_say.init && i < SY_N; i++) sy_to_rec(i); }     /* a recording begins: how things stand */
static void sy_done(uint32_t id, int v, const char *why, unsigned long now) {
    struct sy_item *t = &g_say.it[id];
    const uint32_t first = !t->got || t->got != (uint32_t)v;
    char line[SY_TEXT], w[48];
    t->got = (uint32_t)v;
    t->at = now;
    t->bad = 0ul;
    snprintf(t->why, sizeof(t->why), "%s", why);
    if (first) sy_to_rec(id);
    if (!first || !(t->tell || (t->owe && v != SY_LATER))) return;
    if (v == SY_LATER) t->owe = 1u;                         /* and the real answer when it is there */
    else t->owe = 0u;
    t->unsaid = 1u;
    sy_log(id, v == SY_MEASURED || v == SY_HELD ? "OK" : "INFO", "");
    snprintf(line, sizeof(line), "%s: %s. %s", SY_IT[id].name, sy_word(id, w, sizeof(w)), t->why);
    sy_remember((uint32_t)v, now, line);
}
static uint32_t sy_limit(uint32_t id) { return id == SY_LAG ? 60000u : id == SY_TV || id == SY_KEYS || id == SY_CLIMB || id == SY_TUNE || id == SY_MEASURE || id == SY_AUTO ? 20000u : 8000u; }
static void sy_follow(uint32_t id, unsigned long now, uint32_t dt) {
    struct sy_item *t = &g_say.it[id];
    char why[sizeof(t->why)];
    int v;
    if (t->val != sy_val(id)) sy_begin(id, 0u, 0u, now);    /* not by his hand: whoever did it says so */
    if (now - t->since < SY_REST_MS) return;
    if (t->got && !(t->tell && now - t->at < SY_WATCH_MS) && now / 2000u == (now - dt) / 2000u) return;       /* later only every two seconds, for the page */
    v = sy_probe(id, t, why, sizeof(why));
    if (v != (int)t->last) t->same = now, t->last = (uint32_t)v;
    if (!t->got) {
        const unsigned long hold = v == SY_HELD ? id == SY_MODE || id == SY_LAG ? 500u : SY_HOLD_MS : v == SY_NO ? 500u : 0u;
        t->wait_ms += v == SY_WAIT ? dt : 0u;
        if (v == SY_WAIT && t->wait_ms >= sy_limit(id)) {
            if (!t->tell && !t->owe) { snprintf(t->why, sizeof(t->why), "%s", why); return; }       /* nobody waits for it: it goes on looking */
            sy_done(id, SY_NO, why[0] ? why : "Could not verify: the game is not responding to reads.", now);
            return;
        }
        snprintf(t->why, sizeof(t->why), "%s", why);
        if (v == SY_HELD && gain_busy(id - SY_SHAD)) return;                    /* one answer, with what it gives in it: 12 s as a rule, 25 at most, or until he moves */
        if (v > SY_PLAY && now - t->same >= hold) sy_done(id, v, why, now);
        return;
    }
    if (id == SY_FG && t->got == SY_MEASURED && (v == SY_MEASURED || (v == SY_PLAY && g_st.xom_fg_active && !he_plays()))) sy_fg_text(t, t->why, sizeof(t->why));      /* always of now */
    if (v == (int)t->got || (v > SY_PLAY && v != SY_NO && t->got != SY_LATER)) {        /* it is as it was said, or as good */
        if (t->got == SY_NO && v != SY_NO) sy_done(id, v, why, now);        /* it came after all */
        else if (v != (int)t->got) {                        /* because of another change: that one has its own answer. The page follows, the TV has nothing to say */
            t->got = (uint32_t)v;
            t->at = now;
            snprintf(t->why, sizeof(t->why), "%s", why);
            sy_to_rec(id);
        }
        t->bad = 0ul;
        return;
    }
    if (v == SY_WAIT && !why[0]) { t->bad = 0ul; return; }  /* not known at this moment */
    if (!t->bad) t->bad = now;
    if (now - t->bad < 1000u) return;                       /* in between two states, or one bad read */
    if (v == SY_PLAY && !he_plays() && t->got != SY_NO && t->got != SY_LATER) return;       /* a menu */
    if ((t->got == SY_MEASURED || t->got == SY_HELD) && t->tell && now - t->at < SY_WATCH_MS + 1000u && g_st.game_attached && !t->back) {
        char line[SY_TEXT], w[48];
        t->back = t->unsaid = 1u;
        t->got = SY_NO;
        t->at = now;
        snprintf(t->why, sizeof(t->why), "The game reverted to its own value.%s", v == SY_PLAY ? " Reapplies once in-game." : "");
        sy_log(id, "INFO", "taken back by the game, ");
        sy_to_rec(id);
        snprintf(line, sizeof(line), "%s: %s. %s", SY_IT[id].name, sy_word(id, w, sizeof(w)), t->why);
        sy_remember(SY_NO, now, line);
        return;
    }
    if (t->got == SY_NO && v != SY_MEASURED && v != SY_HELD) { if (v > SY_PLAY) t->got = (uint32_t)v, t->at = now; if (why[0] && !t->back) snprintf(t->why, sizeof(t->why), "%s", why); return; }
    {   /* later, or it came after all: the page follows, from the beginning */
        const uint32_t tell = t->got == SY_NO && now - t->at < 60000u ? t->tell : 0u, back = t->back, owe = t->owe, game = t->game;
        const unsigned long since = t->since;
        sy_begin(id, tell, t->hand, now);
        t->since = since;
        t->back = back; t->owe = owe; t->game = game;
    }
}

/* ---- on the TV ---- */
static const char *sy_short(uint32_t v) {
    return v == SY_MEASURED || v == SY_HELD ? "applied" : v == SY_SAVED ? "saved" : v == SY_LATER ? "on next launch" : v == SY_NOTHING ? "no effect now" : v == SY_NO ? "not applied" :
           v == SY_PLAY ? "in-game" : "applying";
}
static size_t sy_add(char *b, size_t at, size_t cap, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static size_t sy_add(char *b, size_t at, size_t cap, const char *fmt, ...) {
    __builtin_va_list ap;
    int n;
    __builtin_va_start(ap, fmt);
    n = at < cap ? vsnprintf(b + at, cap - at, fmt, ap) : 0;
    __builtin_va_end(ap);
    return n > 0 && at + (size_t)n < cap ? at + (size_t)n : at;
}
/* All that has news, in one text of at most four lines. set: those; how far each of them is, is asked now */
static void sy_text(uint32_t set, char *b, size_t cap) {
    const uint32_t n = (uint32_t)__builtin_popcount(set);
    uint32_t i, of[SY_NO + 1u] = { 0u };
    size_t at;
    char w[48];
    const char *comma = "";
    b[0] = '\0';
    if (n == 1u) {
        const struct sy_item *t;
        for (i = 0u; !(set >> i & 1u); i++) { }
        t = &g_say.it[i];
        if (!t->got && t->last != SY_PLAY)
            snprintf(b, cap, "ViceLua Tuner. %s: %s.\nApplying. Will notify when ready.", SY_IT[i].name, sy_word(i, w, sizeof(w)));
        else
            snprintf(b, cap, "ViceLua Tuner. %s: %s.\n%s%s", SY_IT[i].name, sy_word(i, w, sizeof(w)), t->got == SY_MEASURED ? "Verified. " : t->got == SY_NO ? "Not applied. " :
                     !t->got ? "Saved. " : "", t->why);
        return;
    }
    if (n <= 3u) {
        at = sy_add(b, 0u, cap, "ViceLua Tuner. %u changes:", n);
        for (i = 0u; i < SY_N; i++) if (set >> i & 1u) at = sy_add(b, at, cap, "\n%s: %s, %s.", SY_IT[i].name, sy_word(i, w, sizeof(w)), sy_short(g_say.it[i].got ? g_say.it[i].got : g_say.it[i].last == SY_PLAY ? SY_PLAY : SY_WAIT));
        return;
    }
    for (i = 0u; i < SY_N; i++) if (set >> i & 1u) { const uint32_t v = g_say.it[i].got ? g_say.it[i].got : g_say.it[i].last == SY_PLAY ? SY_PLAY : SY_WAIT; of[v == SY_HELD ? SY_MEASURED : v]++; }
    for (i = SY_WAIT; i < SY_NO; i++) if (of[i] == n) {     /* all of them the same */
        snprintf(b, cap, i == SY_MEASURED ? "ViceLua Tuner. %u changes.\nAll applied." : i == SY_SAVED ? "ViceLua Tuner. %u changes saved." : i == SY_LATER ? "ViceLua Tuner. %u changes saved.\nTakes effect on next launch." :
                         i == SY_NOTHING ? "ViceLua Tuner. %u changes saved.\nNo effect right now." : i == SY_PLAY ? "ViceLua Tuner. %u changes saved.\nApplies automatically in-game." :
                         "ViceLua Tuner. %u changes.\nApplying. Will notify when ready.", n);
        return;
    }
    at = sy_add(b, 0u, cap, "ViceLua Tuner. %u changes: ", n);
    for (i = SY_WAIT; i <= SY_NO; i++) if (of[i]) { at = sy_add(b, at, cap, "%s%u %s", comma, of[i], i == SY_MEASURED ? "applied" : i == SY_SAVED ? "saved" :
                                                             i == SY_NO ? "not applied" : i == SY_NOTHING ? "no effect now" : sy_short(i)); comma = ", "; }
    at = sy_add(b, at, cap, ".");
    comma = "\nNot applied: ";
    for (i = 0u, set = of[SY_NO] ? set : 0u; i < SY_N; i++) if ((set >> i & 1u) && g_say.it[i].got == SY_NO) {
        if (at + strlen(SY_IT[i].name) + 12u > 150u) { at = sy_add(b, at, cap, " and more"); break; }
        at = sy_add(b, at, cap, "%s%s", comma, SY_IT[i].name); comma = ", ";
    }
    if (of[SY_NO]) sy_add(b, at, cap, ".");
}
static int sy_send(const char *t, unsigned long now) {      /* 0 = the console took it */
    unsigned long took;
    int rc;
    g_say.sent = now ? now : 1u;
    if (!g_io.say_fn || g_say.mute) return 0;
    g_say_ms = g_say.sent;
    rc = g_io.say_fn(t);
    took = now_ms() - now;
    if (took > SY_SLOW_MS) {
        g_say.mute = ++g_say.slow >= 2u;
        if (g_io.log_fn) g_io.log_fn("WARN", "say: the console took %lu ms for a notice%s", took, g_say.mute ? ": no more of them in this run, only dangers" : "");
    }
    return rc;
}
/* A sentence of its own. The newest one counts; a danger that comes first makes it old. */
static void say_note(uint32_t lvl, const char *t) {
    snprintf(g_say.note, sizeof(g_say.note), "%s", t);
    g_say.note_lvl = lvl;
    g_say.note_at = now_ms();
}
static void say_rec(uint32_t lvl, const char *t) {
    snprintf(g_say.rec, sizeof(g_say.rec), "%s", t);
    g_say.rec_lvl = lvl;
    g_say.rec_at = now_ms();
}
static void sy_tv(unsigned long now) {
    uint32_t i, news = 0u, late = 0u, busy = 0u, matters = 0u, set, rc;
    char b[256];
    for (i = 0u; i < SY_N; i++) {
        struct sy_item *t = &g_say.it[i];
        if (!t->tell && !t->unsaid) continue;
        if (!t->got && t->last == SY_HELD && gain_busy(i - SY_SHAD)) continue;
        if (t->unsaid) news |= 1u << i;
        else if (!t->got && now - t->since < (t->last > SY_PLAY ? 2u * SY_SOON_MS : SY_SOON_MS)) busy = 1u;       /* or it is there and only has to stay */
        else if (!t->got && !t->soon) late |= 1u << i;
        matters |= (t->unsaid || !t->got) && (t->hand || t->got == SY_NO || i == SY_TV) ? 1u << i : 0u;
    }
    if (g_say.note[0] && (g_told_ms >= g_say.note_at || now - g_say.note_at > 20000u)) g_say.note[0] = '\0';
    if (g_say.rec[0] && now - g_say.rec_at > 30000u) g_say.rec[0] = '\0';
    set = news | late;
    if (busy || (!set && !g_say.note[0] && !g_say.rec[0]) || (g_say.sent && now - g_say.sent < SY_APART_MS) || (g_told_ms && now - g_told_ms < SY_BEHIND_MS)) return;
    if (!set && g_say.rec[0]) {                             /* first: it may be the answer to a press */
        if (tv_may(g_say.rec_lvl)) (void)sy_send(g_say.rec, now);
        g_say.rec[0] = '\0';
        return;
    }
    if (!set) {
        if (g_say.note_lvl == TV_ALL && now - g_say.note_at < 2000u) return;        /* what follows it may be on its way */
        if (tv_may(g_say.note_lvl)) (void)sy_send(g_say.note, now);
        g_say.note[0] = '\0';
        return;
    }
    for (i = 0u; i < SY_N; i++) if (set >> i & 1u) { if (g_say.it[i].got) g_say.it[i].unsaid = 0u; else g_say.it[i].soon = 1u; }
    if (g_st.cfg.tv_msgs < TV_ALL) set &= g_st.cfg.tv_msgs ? matters : 1u << SY_TV;
    if (!set) return;
    sy_text(set, b, sizeof(b));
    rc = sy_send(b, now) != 0;
    if (!rc) g_say.bad = 0u;
    else if (g_say.bad < 2u) {                              /* it was not taken: once more, with what is true then */
        g_say.bad++;
        for (i = 0u; i < SY_N; i++) if ((set >> i & 1u) && g_say.it[i].got) g_say.it[i].unsaid = 1u;
    }
}
/* Once per turn of vt_bridge_poll, right behind the look that gave the masks their loan again. */
static void say_poll(unsigned long now) {
    uint32_t i, dt;
    if (!g_say.init) {
        g_say.init = 1u;
        for (i = 0u; i < SY_N; i++) sy_begin(i, 0u, 0u, now);
    }
    sy_count();
    rate_plain(now);
    if (now < g_say.next) return;
    dt = g_say.tick && now - g_say.tick < 2000u ? (uint32_t)(now - g_say.tick) : 0u;
    g_say.next = now + SY_EVERY_MS;
    g_say.tick = now;
    sy_through(now);
    for (i = 0u; i < SY_N; i++) sy_follow(i, now, dt);
    sy_tv(now);
}
/* A game begins or ends: what was read in the other one says nothing any more. Who waits for an answer goes on waiting. */
static void say_game(int opened) {
    const unsigned long now = now_ms();
    uint32_t i;
    if (opened) g_say.game++;
    g_say.w_ok = g_say.l_go = 0u;
    g_say.w_at = 0ul;
    if (!g_say.init) return;
    for (i = 0u; i < SY_N; i++) {
        struct sy_item *t = &g_say.it[i];
        const uint32_t tell = t->tell && !t->got, owe = t->owe || (t->tell && !t->got), game = t->game, unsaid = t->unsaid, got = t->got;
        if (t->val != sy_val(i)) { sy_begin(i, 0u, 0u, now); continue; }
        if (unsaid && !opened && got != SY_LATER) continue;     /* it was true, and he has not read it yet */
        sy_begin(i, opened ? 0u : tell, 0u, now);
        t->owe = owe;
        t->tell |= opened && owe;
        t->soon = opened;                                   /* it was said that it comes now: only the result */
        t->game = game;
    }
}

/* /api/status, "say": every setting with what it came to, and the last ten. Times in seconds of one clock, "now" on it too. */
int vt_bridge_say_json(char *buf, size_t cap) {
    const char *comma = "";
    size_t at;
    uint32_t i;
    at = sy_add(buf, 0u, cap, "{\"now\":%lu,\"seq\":%u,\"tv\":%u,\"set\":{", now_ms() / 1000ul, g_say.seq, g_st.cfg.tv_msgs);
    for (i = 0u; g_say.init && i < SY_N; i++) {
        const struct sy_item *t = &g_say.it[i];
        at = sy_add(buf, at, cap, "%s\"%s\":[%u,%lu,\"%s\",%u]", comma, SY_IT[i].key, t->got ? t->got : t->last == SY_PLAY ? SY_PLAY : SY_WAIT, t->got ? t->at / 1000ul : 0ul, t->why, t->tell || t->owe);
        comma = ",";
    }
    at = sy_add(buf, at, cap, "},\"last\":[");
    for (i = g_say.n_last, comma = ""; i-- > 0u; comma = ",") at = sy_add(buf, at, cap, "%s[%lu,%u,\"%s\"]", comma, g_say.last[i].at / 1000ul, g_say.last[i].kind, g_say.last[i].text);
    at = sy_add(buf, at, cap, "]}");
    return at > 2u && buf[at - 1u] == '}' && buf[at - 2u] == ']' ? (int)at : -1;
}
/* /api/status, "rate": the frames of the last seconds of play. free: 1 = this output shows more than 60. */
int vt_bridge_rate_json(char *buf, size_t cap) {
    uint32_t real, gen, s = rate_now(&real, &gen);
    if (!g_st.game_attached) s = real = gen = 0u;
    return snprintf(buf, cap, "{\"real\":%u.%u,\"shown\":%u.%u,\"s\":%u,\"menu\":%d,\"hz\":%u,\"free\":%d,\"fell\":%u,\"say\":\"%s\"}", real / 10u, real % 10u, (real + gen) / 10u, (real + gen) % 10u, s,
                    g_st.game_attached && g_st.xom_fg_active && !he_plays(), g_st.hz120_active ? 120u : 60u, g_st.hz120_active != 0, g_fps_fell, g_fps_fell ? FPS_FELL_SAY : "");
}
#endif /* VT_SAY_H */
