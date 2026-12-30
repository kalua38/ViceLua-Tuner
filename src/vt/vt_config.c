/* vt_config.c -- ViceTuner persistent configuration loader/saver & JSON. */
#include "vt_config.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void vt_config_defaults(struct vt_config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    /* Best result without touching graphics or resolution: native image, 30 real frames shown as 60 */
    cfg->fps             = 30u;
    cfg->res_pct         = 0u;
    cfg->render_mark     = 0u;
    cfg->gfx_start       = cfg->gfx_start_mark = 0u;
    cfg->view_pct        = 100u;
    cfg->view_look       = cfg->view_mark = 0u;
    cfg->lag_steady      = cfg->lag_soft = VT_LAG_DEFAULT;       /* 1.2.1: on unless he says otherwise. Until then only a console that had them saved used them */
    cfg->lag_stay        = cfg->lag_mark = 0u;
    cfg->lag_ok          = VT_LAG_DEFAULT ? 1u : 0u;            /* and not on trial: they came through it on the console they were made on. Another value is new again */
    cfg->refresh_hz      = 0u; /* auto */
    cfg->output_res      = 0u;
    cfg->pro_highres     = 0u;
    cfg->base_highres    = 0u;
    cfg->pro_rt_half     = 0u;
    cfg->pro_taa2u       = 0u;
    cfg->low_shadows     = 0u;
    cfg->low_reflections = 0u;
    cfg->low_volumetric  = 0u;
    cfg->lod_scale       = 0u;
    cfg->low_bvh         = 0u;
    cfg->skip_intro      = 0u;
    cfg->close_fix       = 0u;
    cfg->weather_fix     = 0u;
    cfg->fg              = 1u;
    cfg->fg_mode         = 1u; /* default: Smooth bidirectional N-1 <-> N */
    cfg->fg_enhanced_hud = 0u;
    cfg->fg_sharpness    = 0u; /* default: OFF */
    cfg->fg_depth_fx     = 0u; /* default: OFF */
    cfg->fg_dof_focus    = 50u;
    cfg->reflex          = 1u; /* low controller lag */
    cfg->fg_copy         = 4u;
    cfg->fg_climb        = 1u;
    cfg->fg_shaders      = VT_FG_SHADERS_DRAW;
    cfg->fg_image = cfg->fg_ui = cfg->fg_queue = cfg->fg_tune = 1u;     /* only where fg_best is 1 */
    cfg->img_light = cfg->img_color = 100u;
    cfg->img_warm        = 50u;
    cfg->fg_early        = 0u; /* helps or hurts depending on how the game submits its commands */
    cfg->atw             = 1u;
    cfg->lfc             = 0u;
    cfg->shortcuts       = 1u;
    cfg->tv_msgs         = 2u;
    cfg->web_port        = VT_DEFAULT_PORT;
    cfg->preset          = 0u;
    cfg->auto_fps        = 0u;
    cfg->drs             = 0u;
    cfg->lod_lock        = 0u;
    cfg->sky_fix         = 0u;
    cfg->quality_lock    = 0u;
    cfg->no_vignette     = 0u;
    cfg->no_grain        = 0u;
    cfg->no_ca           = 0u;
    cfg->no_lens_dist    = 0u;
    cfg->sliders_custom  = 0u;
    cfg->sl_saturation   = 1.00f;
    cfg->sl_contrast     = 1.00f;
    cfg->sl_exposure     = 0.00f;
    cfg->sl_bloom        = 1.00f;
    cfg->sl_neon_boost   = 1.00f;
    cfg->sl_black_level  = 1.00f;
    cfg->sl_hdr_white    = 1.00f;
    cfg->sl_color_temp   = 0.00f;
    cfg->sl_shadow_dist  = 1.00f;
    cfg->sl_lod_mult     = 1.00f;
}

static uint32_t low_saved(const struct vt_config *c) {
    return (c->low_shadows ? VT_LOW_SHADOWS : 0u) | (c->low_reflections ? VT_LOW_REFL : 0u) | (c->low_volumetric ? VT_LOW_VOL : 0u) |
           (c->low_bvh ? VT_LOW_BVH : 0u) | (c->pro_rt_half ? VT_LOW_RT_HALF : 0u);
}

/* Up to revision 3 a saved no_vignette=1 switched dark_edges=1 on by itself. It can make the sky flicker (vt_look.h), so only the user does that now. */
int vt_config_edges_wish(struct vt_config *cfg) {
    if (cfg->edges_auto != 2u || !cfg->xom_seen)
        return 0;
    cfg->edges_auto = 0u;
    return 1;
}

/* A new value is a choice, the same one again is not. */
static void set_low(struct vt_config *c, uint32_t *field, uint32_t v, uint32_t bit) {
    if (*field != v) {
        c->low_ask &= ~bit;
        if (c->low_auto == 2u)
            c->low_auto = 0u;       /* also with the game closed: they go in by themselves again */
    }
    *field = v;
}

/* The user, 28-12-2026: "I want only one, the best one". Smooth and MOTION run the same new shaders and Low-Latency cannot use them, so a protected
 * copy at 60 Hz has one mode. Not known yet counts as 60 Hz; other copies and 120 Hz keep the four. */
int vt_config_one_mode(const struct vt_config *cfg) {
    return cfg->xom_seen && (cfg->refresh_hz == 60u || (cfg->hz_seen ? cfg->hz_seen : cfg->refresh_hz) != 120u);
}

void vt_config_clamp(struct vt_config *cfg) {
    if (cfg->fps == 0u) cfg->fps = 120u;        /* "Libre": whatever the screen can show */
    if (cfg->fps < 30u) cfg->fps = 30u;
    if (cfg->fps > 120u) cfg->fps = 120u;

    if (cfg->res_pct != 0u) {
        if (cfg->res_pct < 25u) cfg->res_pct = 25u;
        if (cfg->res_pct > 100u) cfg->res_pct = 100u;
    }

    if (cfg->refresh_hz != 0u)
        cfg->refresh_hz = (cfg->refresh_hz >= 100u) ? 120u : 60u;

    if (cfg->output_res != 0u && cfg->output_res != 1080u && cfg->output_res != 1440u)
        cfg->output_res = 0u;

    cfg->pro_highres     = cfg->pro_highres ? 1u : 0u;
    cfg->base_highres    = cfg->base_highres ? 1u : 0u;
    cfg->pro_rt_half     = cfg->pro_rt_half ? 1u : 0u;
    cfg->pro_taa2u       = cfg->pro_taa2u ? 1u : 0u;
    if (cfg->low_shadows > VT_SHADOWS_MOST) cfg->low_shadows = VT_SHADOWS_MOST;
    cfg->low_reflections = cfg->low_reflections ? 1u : 0u;
    cfg->low_volumetric  = cfg->low_volumetric ? 1u : 0u;

    if (cfg->lod_scale != 0u) {
        if (cfg->lod_scale < 25u) cfg->lod_scale = 25u;
        if (cfg->lod_scale > 150u) cfg->lod_scale = 150u;
    }

    cfg->low_bvh     = cfg->low_bvh ? 1u : 0u;
    cfg->low_ask    &= low_saved(cfg);
    cfg->skip_intro  = cfg->skip_intro ? 1u : 0u;
    cfg->close_fix   = cfg->close_fix ? 1u : 0u; /* opt-in for 01.000-01.002; skipped on 01.003+ */
    cfg->weather_fix = cfg->weather_fix ? 1u : 0u; /* 0 = OFF, 1 = Dynamic Weather (All 181 Cycles) */
    if (cfg->fg > 1u) { /* fg=2 was VRR LFC in v2.0.0: that is lfc=1 now */
        cfg->fg  = 0u;
        cfg->lfc = 1u;
    }
    if (cfg->fg_mode != 1u && vt_config_one_mode(cfg)) {
        cfg->fg_mode_was = 1u + (cfg->fg_mode < 4u ? cfg->fg_mode : 3u);
        cfg->fg_mode = 1u;
    }
    if (cfg->fg_mode > 3u) cfg->fg_mode = 1u;
    cfg->fg_enhanced_hud = !!cfg->fg_enhanced_hud;
    if (cfg->fg_sharpness > 100u) cfg->fg_sharpness = 100u;
    if (cfg->fg_depth_fx > 2u)    cfg->fg_depth_fx = 0u;
    if (cfg->fg_dof_focus > 100u) cfg->fg_dof_focus = 100u;
    if (cfg->reflex > 2u) cfg->reflex = 2u;
    if (cfg->reflex == 2u && vt_config_one_mode(cfg)) cfg->reflex = 1u;
    cfg->fg_early = cfg->fg_early ? 1u : 0u;
    cfg->fg_measure = cfg->fg_measure ? 1u : 0u;
    if (cfg->fg_follow > 8u) cfg->fg_follow = 8u;
    if (cfg->fg_even > 6u) cfg->fg_even = 6u;
    cfg->fg_tune = cfg->fg_tune ? 1u : 0u;
    cfg->fg_queue = cfg->fg_queue ? 1u : 0u;
    cfg->fg_ui = cfg->fg_ui ? 1u : 0u;
    cfg->fg_copy = cfg->fg_copy ? 4u : 0u;
    cfg->fg_climb = cfg->fg_climb ? 1u : 0u;
    cfg->fg_image = cfg->fg_image ? 1u : 0u;
    cfg->fg_shaders = cfg->fg_image ? VT_FG_SHADERS_DRAW : VT_FG_SHADERS_DEF;
    if (cfg->hz_seen != 60u && cfg->hz_seen != 120u) cfg->hz_seen = 0u;
    cfg->atw = cfg->atw ? 1u : 0u;
    cfg->lfc = cfg->lfc ? 1u : 0u;
    cfg->shortcuts = cfg->shortcuts ? 1u : 0u;
    if (cfg->tv_msgs > 2u) cfg->tv_msgs = 2u;
    if (cfg->gfx_start > 2u) cfg->gfx_start = 0u;
    if (cfg->view_pct < VT_VIEW_MIN || cfg->view_pct > VT_VIEW_MAX) cfg->view_pct = 100u;      /* also 0 */
    cfg->view_look = cfg->view_look == 1u;
    if (cfg->lag_steady > 2u) cfg->lag_steady = 0u;
    if (cfg->lag_soft > 2u) cfg->lag_soft = 0u;
    cfg->lag_stay = cfg->lag_stay == 1u;
    cfg->lag_ok = cfg->lag_ok == 1u && (cfg->lag_steady || cfg->lag_soft || cfg->lag_stay) && !cfg->lag_mark;

    if (cfg->web_port < 1024u || cfg->web_port > 65535u)
        cfg->web_port = VT_DEFAULT_PORT;

    if (cfg->preset >= 16u) cfg->preset = 0u;
    if (cfg->auto_fps != 0u && cfg->auto_fps != 40u && cfg->auto_fps != 60u)
        cfg->auto_fps = 0u;
    if (cfg->drs != 0u && cfg->drs != 30u && cfg->drs != 40u && cfg->drs != 60u)
        cfg->drs = 0u;
    cfg->lod_lock     = cfg->lod_lock ? 1u : 0u;
    cfg->sky_fix      = cfg->sky_fix ? 1u : 0u;
    cfg->quality_lock = cfg->quality_lock ? 1u : 0u;
    cfg->no_vignette    = cfg->no_vignette ? 1u : 0u;
    if (cfg->dark_edges > 5u) cfg->dark_edges = 0u;
    if (cfg->edges_auto > 2u) cfg->edges_auto = 0u;
    cfg->img_bands = cfg->img_bands == 1u;
    cfg->img_look = cfg->img_look == 1u;
    if (cfg->img_light < 70u || cfg->img_light > 150u) cfg->img_light = 100u;
    if (cfg->img_color > 150u) cfg->img_color = 100u;
    if (cfg->img_warm > 100u) cfg->img_warm = 50u;
    cfg->no_grain       = cfg->no_grain ? 1u : 0u;
    cfg->no_ca          = cfg->no_ca ? 1u : 0u;
    cfg->no_lens_dist   = cfg->no_lens_dist ? 1u : 0u;
    cfg->sliders_custom = cfg->sliders_custom ? 1u : 0u;
}

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static int parse_u32_strict(const char *val, uint32_t *out) {
    char *end = NULL;
    unsigned long v;
    if (!val || !*val || val[0] == '-') return 0;
    errno = 0;
    v = strtoul(val, &end, 10);
    if (errno != 0 || end == val || *end != '\0' || v > (unsigned long)UINT32_MAX)
        return 0;
    *out = (uint32_t)v;
    return 1;
}

static int parse_f32_strict(const char *val, float *out) {
    char *end = NULL;
    float v;
    uint32_t bits = 0u;
    if (!val || !*val) return 0;
    errno = 0;
    v = strtof(val, &end);
    memcpy(&bits, &v, sizeof(bits));
    if (errno != 0 || end == val || *end != '\0' || (bits & 0x7f800000u) == 0x7f800000u)
        return 0;
    *out = v;
    return 1;
}

int vt_config_set_kv(struct vt_config *cfg, const char *key, const char *val) {
    uint32_t v = 0u;
    float fv = 0.0f;
    if (!cfg || !key || !val || !*val) return -1;

    if (strcmp(key, "refresh_hz") == 0) {
        if (val[0] == 'a' || val[0] == 'A') {
            cfg->refresh_hz = 0u;
            vt_config_clamp(cfg);
            return 0;
        }
        if (!parse_u32_strict(val, &v)) return -1;
        cfg->refresh_hz = v;
        vt_config_clamp(cfg);
        return 0;
    }
    {   /* a legacy no-op key, what is only read from the file, and the marks of the trials of older versions */
        static const char *const none[] = { "daemon", "cfg_rev", "motion_blur", "fps_mark", "lag_mark", "lag_ok", "fg_run_mark", "img_seen", "fg_shaders", "render_mark", "view_mark", "gfx_start_mark", "fg_copy_mark", "fg_copy_good", "fg_copy_stop", "fg_sh_good", "fg_sh_build", "fg_sh_part",
                                            "fg_image_mark", "fg_tune_mark", "fg_room_mark", "fg_keep_mark", "fg_queue_mark", "fg_pass_mark", "fg_ui_mark", "fg_fell_say", "fg_look_told" };
        size_t i;
        for (i = 0u; i < sizeof(none) / sizeof(none[0]); i++)
            if (strcmp(key, none[i]) == 0) return 0;
    }

    if (strcmp(key, "fg_now") == 0) {   /* all of it on again: this itself is not saved */
        if (!parse_u32_strict(val, &v)) return -1;
        cfg->ask_now = v == 1u;
        return 0;
    }
    if (strcmp(key, "fg_record") == 0) {        /* nor of this: a recording is never on without him */
        if (!parse_u32_strict(val, &v)) return -1;
        cfg->ask_record = 1u + (v != 0u);
        return 0;
    }
    if (strcmp(key, "fg_grab") == 0) {  /* nor of this */
        if (!parse_u32_strict(val, &v)) return -1;
        cfg->ask_grab = v < 60u ? v : 60u;
        return 0;
    }
    if (strncmp(key, "sl_", 3) == 0) {
        if (!parse_f32_strict(val, &fv)) return -1;
        if      (strcmp(key, "sl_saturation") == 0)  cfg->sl_saturation  = fv;
        else if (strcmp(key, "sl_contrast") == 0)    cfg->sl_contrast    = fv;
        else if (strcmp(key, "sl_exposure") == 0)    cfg->sl_exposure    = fv;
        else if (strcmp(key, "sl_bloom") == 0)       cfg->sl_bloom       = fv;
        else if (strcmp(key, "sl_neon_boost") == 0)  cfg->sl_neon_boost  = fv;
        else if (strcmp(key, "sl_black_level") == 0) cfg->sl_black_level = fv;
        else if (strcmp(key, "sl_hdr_white") == 0)   cfg->sl_hdr_white   = fv;
        else if (strcmp(key, "sl_color_temp") == 0)  cfg->sl_color_temp  = fv;
        else if (strcmp(key, "sl_shadow_dist") == 0) cfg->sl_shadow_dist = fv;
        else if (strcmp(key, "sl_lod_mult") == 0)    cfg->sl_lod_mult    = fv;
        else return -1;
        cfg->sliders_custom = 1u;
        vt_config_clamp(cfg);
        return 0;
    }

    if (!parse_u32_strict(val, &v)) return -1;

    if      (strcmp(key, "fps") == 0)             cfg->fps = v;
    else if (strcmp(key, "res_pct") == 0)         { cfg->render_mark = v == cfg->res_pct ? cfg->render_mark : 0u; cfg->res_pct = v; }
    else if (strcmp(key, "output_res") == 0)      cfg->output_res = v;
    else if (strcmp(key, "pro_highres") == 0)     cfg->pro_highres = v;
    else if (strcmp(key, "base_highres") == 0)    cfg->base_highres = v;
    else if (strcmp(key, "pro_rt_half") == 0)     set_low(cfg, &cfg->pro_rt_half, v, VT_LOW_RT_HALF);
    else if (strcmp(key, "pro_taa2u") == 0)       cfg->pro_taa2u = v;
    else if (strcmp(key, "low_shadows") == 0)     set_low(cfg, &cfg->low_shadows, v, VT_LOW_SHADOWS);
    else if (strcmp(key, "low_reflections") == 0) set_low(cfg, &cfg->low_reflections, v, VT_LOW_REFL);
    else if (strcmp(key, "low_volumetric") == 0)  set_low(cfg, &cfg->low_volumetric, v, VT_LOW_VOL);
    else if (strcmp(key, "lod_scale") == 0)       cfg->lod_scale = v;
    else if (strcmp(key, "low_bvh") == 0)         set_low(cfg, &cfg->low_bvh, v, VT_LOW_BVH);
    else if (strcmp(key, "skip_intro") == 0)      cfg->skip_intro = v;
    else if (strcmp(key, "close_fix") == 0)       cfg->close_fix = v;
    else if (strcmp(key, "weather_fix") == 0)     cfg->weather_fix = v;
    else if (strcmp(key, "fg") == 0 || strcmp(key, "fg_probe") == 0) cfg->fg = v;
    else if (strcmp(key, "fg_mode") == 0)         cfg->fg_mode = v;
    else if (strcmp(key, "fg_enhanced_hud") == 0)  cfg->fg_enhanced_hud = v;
    else if (strcmp(key, "fg_sharpness") == 0)    cfg->fg_sharpness = v;
    else if (strcmp(key, "fg_depth_fx") == 0)     cfg->fg_depth_fx = v;
    else if (strcmp(key, "fg_dof_focus") == 0)    cfg->fg_dof_focus = v;
    else if (strcmp(key, "reflex") == 0)          cfg->reflex = v;
    else if (strcmp(key, "fg_early") == 0)        cfg->fg_early = v;
    else if (strcmp(key, "fg_record_grab") == 0)  cfg->fg_record_grab = v != 0u;
    else if (strcmp(key, "fg_measure") == 0)      cfg->fg_measure = v, cfg->ask_measure = v == 1u;
    else if (strcmp(key, "fg_follow") == 0)       cfg->fg_follow = v;
    else if (strcmp(key, "fg_even") == 0)         cfg->fg_even = v;
    else if (strcmp(key, "fg_tune") == 0)         cfg->fg_tune = v;
    else if (strcmp(key, "fg_queue") == 0)        cfg->fg_queue = v;
    else if (strcmp(key, "fg_ui") == 0)           cfg->fg_ui = v;
    else if (strcmp(key, "fg_copy") == 0)         cfg->fg_copy = v;
    else if (strcmp(key, "fg_climb") == 0)        cfg->fg_climb = v;
    else if (strcmp(key, "fg_image") == 0)        cfg->fg_image = v;
    else if (strcmp(key, "hz_seen") == 0)         cfg->hz_seen = v;
    else if (strcmp(key, "atw") == 0)             cfg->atw = v;
    else if (strcmp(key, "lfc") == 0)             cfg->lfc = v;
    else if (strcmp(key, "shortcuts") == 0)       cfg->shortcuts = v;
    else if (strcmp(key, "tv_msgs") == 0)         cfg->tv_msgs = v;
    else if (strcmp(key, "gfx_start") == 0)       { cfg->gfx_start_mark = v == cfg->gfx_start ? cfg->gfx_start_mark : 0u; cfg->gfx_start = v; }     /* another choice: a new try. Not the whole list saved again */
    else if (strcmp(key, "view_pct") == 0)        { cfg->view_mark = v == cfg->view_pct ? cfg->view_mark : 0u; cfg->view_pct = v; }
    else if (strcmp(key, "view_look") == 0)       { cfg->view_mark = v == cfg->view_look ? cfg->view_mark : 0u; cfg->view_look = v; }
    else if (strcmp(key, "lag_steady") == 0)      { cfg->lag_ok = v == cfg->lag_steady ? cfg->lag_ok : 0u; cfg->lag_steady = v; }      /* another value: new again */
    else if (strcmp(key, "lag_soft") == 0)        { cfg->lag_ok = v == cfg->lag_soft ? cfg->lag_ok : 0u; cfg->lag_soft = v; }
    else if (strcmp(key, "lag_stay") == 0)        { cfg->lag_ok = v == cfg->lag_stay ? cfg->lag_ok : 0u; cfg->lag_stay = v; }
    else if (strcmp(key, "web_port") == 0)        cfg->web_port = v;
    else if (strcmp(key, "preset") == 0)          cfg->preset = v;
    else if (strcmp(key, "auto_fps") == 0)        cfg->auto_fps = v;
    else if (strcmp(key, "drs") == 0)             cfg->drs = v;
    else if (strcmp(key, "lod_lock") == 0)        cfg->lod_lock = v;
    else if (strcmp(key, "sky_fix") == 0)         cfg->sky_fix = v;
    else if (strcmp(key, "quality_lock") == 0)    cfg->quality_lock = v;
    else if (strcmp(key, "no_vignette") == 0)     cfg->no_vignette = v;
    else if (strcmp(key, "dark_edges") == 0)      { cfg->dark_edges = v; cfg->edges_auto = 0u; }
    else if (strcmp(key, "edges_auto") == 0)      cfg->edges_auto = v ? cfg->edges_auto : 0u;     /* the same: answered, not asked for */
    else if (strcmp(key, "img_bands") == 0)       cfg->img_bands = v;
    else if (strcmp(key, "img_look") == 0)        cfg->img_look = v;
    else if (strcmp(key, "img_light") == 0)       cfg->img_light = v;
    else if (strcmp(key, "img_color") == 0)       cfg->img_color = v;
    else if (strcmp(key, "img_warm") == 0)        cfg->img_warm = v;
    else if (strcmp(key, "no_grain") == 0)        cfg->no_grain = v;
    else if (strcmp(key, "no_ca") == 0)           cfg->no_ca = v;
    else if (strcmp(key, "no_lens_dist") == 0)    cfg->no_lens_dist = v;
    else if (strcmp(key, "low_ask") == 0)         cfg->low_ask &= v;    /* it can be answered, not asked for */
    else if (strcmp(key, "xom_seen") == 0)        cfg->xom_seen = v ? 1u : 0u;
    else if (strcmp(key, "sliders_custom") == 0)  cfg->sliders_custom = v ? 1u : 0u;
    else return -1;

    vt_config_clamp(cfg);
    return 0;
}

/* "game,off,ends that were not his,times the queue did not answer,marks from before". Damaged: as after two falls. */
static void parse_run(const char *val, struct vt_config *cfg) {
    unsigned v[5];
    int end = 0;
    if (strlen(val) > 20u || strspn(val, "0123456789,") != strlen(val) || sscanf(val, "%10u,%1u,%1u,%1u,%2u%n", &v[0], &v[1], &v[2], &v[3], &v[4], &end) != 5 || val[end] != '\0' || v[1] > 1u) {
        v[0] = v[2] = v[3] = v[4] = 0u;
        v[1] = 1u;
    }
    cfg->fg_run        = v[0];
    cfg->fg_fell       = v[1];
    cfg->fg_odd        = v[2];
    cfg->fg_queue_dead = v[3];
    cfg->fg_old        = v[4];
}

int vt_config_load(struct vt_config *cfg, const char *path) {
    vt_config_defaults(cfg);
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    int saw_any = 0, saw_edges = 0;
    char line[256];
    int saw_lfc = 0, saw_fg = 0;
    uint32_t explicit_lfc = 0u, rev = 0u, ask = VT_LOW_ALL, eauto = 0u, lauto = 0u, render_mark = 0u, start_mark = 0u, view_mark = 0u;     /* no low_ask=: a file from before */
    while (fgets(line, sizeof(line), f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = trim_ws(line);
        char *v = trim_ws(eq + 1);
        if (*k && *v) {
            if (strcmp(k, "lfc") == 0) {
                uint32_t lv = 0u;
                if (parse_u32_strict(v, &lv)) {
                    saw_lfc = 1;
                    explicit_lfc = lv ? 1u : 0u;
                }
            }
            if (strcmp(k, "fg") == 0 || strcmp(k, "fg_probe") == 0)
                saw_fg = 1;
            saw_any = 1;
            if (strcmp(k, "dark_edges") == 0)
                saw_edges = 1;
            if (strcmp(k, "edges_auto") == 0)
                (void)parse_u32_strict(v, &eauto);
            if (strcmp(k, "fg_look_told") == 0)
                (void)parse_u32_strict(v, &cfg->fg_look_told);
            if (strcmp(k, "cfg_rev") == 0)
                (void)parse_u32_strict(v, &rev);
            if (strcmp(k, "low_ask") == 0)
                (void)parse_u32_strict(v, &ask);
            if (strcmp(k, "low_auto") == 0 && (!parse_u32_strict(v, &lauto) || lauto > 2u))
                lauto = 2u;
            if (strcmp(k, "img_seen") == 0)
                (void)parse_u32_strict(v, &cfg->img_seen);
            if (strcmp(k, "fps_mark") == 0 && !parse_u32_strict(v, &cfg->fps_mark))
                cfg->fps_mark = 1u;                     /* damaged counts as a fall */
            if (strcmp(k, "lag_mark") == 0 && !parse_u32_strict(v, &cfg->lag_mark))
                cfg->lag_mark = 1u;                     /* damaged counts as a fall */
            if (strcmp(k, "lag_ok") == 0 && !parse_u32_strict(v, &cfg->lag_ok))
                cfg->lag_ok = 0u;                       /* damaged: new again, with a mark */
            if (strcmp(k, "fg_run_mark") == 0)
                parse_run(v, cfg);
            if (strcmp(k, "render_mark") == 0)
                render_mark = v[0] == '1' && !v[1];
            if (strcmp(k, "view_mark") == 0)
                view_mark = v[0] == '0' && !v[1] ? 0u : v[0] == '1' && !v[1] ? 1u : 2u;     /* damaged counts as a fall */
            if (strcmp(k, "gfx_start_mark") == 0)
                start_mark = !(v[0] == '0' && !v[1]);           /* damaged counts as a fall */
            vt_config_set_kv(cfg, k, v);
        }
    }
    fclose(f);
    /* Before revision 2 reflex= had no effect in the Smooth modes on 60 Hz, so an old 0 was not a choice
     * about lag. Later ones are kept. */
    if (rev < 2u && cfg->reflex == 0u)
        cfg->reflex = 1u;
    cfg->low_ask = ask;             /* the clamp below leaves those that are saved low */
    cfg->render_mark = render_mark; /* whatever the order of the lines */
    cfg->gfx_start_mark = start_mark;
    cfg->view_mark = view_mark;
    cfg->low_auto = lauto;
    cfg->ask_now = cfg->ask_measure = cfg->ask_grab = 0u;       /* a file asks for nothing */
    if (!saw_fg && saw_any)
        cfg->fg = 0u;               /* files older than frame generation: do not switch it on */
    if (saw_lfc)
        cfg->lfc = explicit_lfc; /* explicit lfc= takes priority over legacy fg=2 */
    cfg->edges_auto = saw_edges ? eauto : 2u;
    /* Before revision 4 "Quitar" was said to work; it made the sky flicker white. Back to the game's own once; chosen again, it stays. */
    if (rev < 4u && cfg->dark_edges == 1u)
        cfg->dark_edges = cfg->edges_auto = 0u;
    /* Up to revision 4 each of these was a trial of its own, and a 0 could be the brake's as well as his. All of it is proven now: on, once. And
     * the measuring was for the trials. */
    if (rev < 5u) {
        cfg->fg_copy = 4u;
        cfg->fg_image = cfg->fg_ui = cfg->fg_queue = cfg->fg_tune = 1u;
        cfg->fg_follow = cfg->fg_even = cfg->fg_early = cfg->fg_measure = 0u;
        cfg->fg_run = cfg->fg_fell = cfg->fg_odd = cfg->fg_queue_dead = cfg->fg_old = 0u;
    }
    /* Up to revision 5 the page had a switch for each part of the best image. Now they are simply on: once, and only the brake may have left one off. What does
     * nothing on a protected copy has no row any more, so a value of before goes as well. */
    if (rev < 6u) {
        if (!cfg->fg_fell) {
            cfg->fg_copy = 4u;
            cfg->fg_image = cfg->fg_ui = cfg->fg_tune = 1u;
            if (cfg->fg_queue_dead < 2u) cfg->fg_queue = 1u;
        }
        if (cfg->xom_seen) {
            cfg->low_reflections = cfg->low_volumetric = cfg->low_bvh = 0u;
            if (cfg->reflex == 2u) cfg->reflex = 1u;
        }
    }
    vt_config_clamp(cfg);
    (void)vt_config_edges_wish(cfg);
    return 0;
}

int vt_config_save(const struct vt_config *cfg, const char *path) {
    char tmp_path[256];
    if (!cfg || !path) return -1;
    mkdir(VT_DATA_DIR, 0777);
    if (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path) >= (int)sizeof(tmp_path))
        return -1;
    FILE *f = fopen(tmp_path, "w");
    if (!f) return -1;

    const char *hz_s = (cfg->refresh_hz == 0u) ? "auto" :
                       (cfg->refresh_hz == 120u ? "120" : "60");
    fprintf(f, "cfg_rev=%u\nxom_seen=%u\nhz_seen=%u\n", VT_CONFIG_REV, cfg->xom_seen, cfg->hz_seen);
    /* Before fg_copy= and the others: a file that was cut short never has them without this. */
    fprintf(f, "fg_run_mark=%u,%u,%u,%u,%u\n", cfg->fg_run, cfg->fg_fell, cfg->fg_odd < 9u ? cfg->fg_odd : 9u, cfg->fg_queue_dead < 9u ? cfg->fg_queue_dead : 9u, cfg->fg_old);
    fprintf(f, "fg_image=%u\nfg_tune=%u\nfg_queue=%u\nfg_ui=%u\n", cfg->fg_image, cfg->fg_tune, cfg->fg_queue, cfg->fg_ui);
    fprintf(f, "dark_edges=%u\nedges_auto=%u\nfg_climb=%u\n", cfg->dark_edges, cfg->edges_auto, cfg->fg_climb);
    if (cfg->fg_look_told)
        fprintf(f, "fg_look_told=%u\n", cfg->fg_look_told);
    fprintf(f, "tv_msgs=%u\n", cfg->tv_msgs);
    if (cfg->img_seen)
        fprintf(f, "img_seen=%u\n", cfg->img_seen);
    fprintf(f, "img_bands=%u\nimg_look=%u\nimg_light=%u\nimg_color=%u\nimg_warm=%u\n", cfg->img_bands, cfg->img_look, cfg->img_light, cfg->img_color, cfg->img_warm);
    if (cfg->gfx_start || cfg->gfx_start_mark)
        fprintf(f, "gfx_start=%u\ngfx_start_mark=%u\n", cfg->gfx_start, !!cfg->gfx_start_mark);
    if (cfg->view_pct != 100u || cfg->view_look || cfg->view_mark)
        fprintf(f, "view_pct=%u\nview_look=%u\nview_mark=%u\n", cfg->view_pct, cfg->view_look, cfg->view_mark);
    /* always, since 1.2.1: they are on by default, so "off" has to stand in the file, or a fall or his own choice would be undone by the next start.
     * A file without them is one of 1.1 or of 1.2 with all three off: it gets the defaults */
    fprintf(f, "lag_steady=%u\nlag_soft=%u\nlag_stay=%u\nlag_mark=%u\n%s", cfg->lag_steady, cfg->lag_soft, cfg->lag_stay, cfg->lag_mark, cfg->lag_ok == 1u && !cfg->lag_mark ? "lag_ok=1\n" : "");
    if (cfg->fps_mark)
        fprintf(f, "fps_mark=%u\n", cfg->fps_mark);
    fprintf(f, "render_mark=%u\n", !!cfg->render_mark);
    fprintf(f,
        "fps=%u\n"
        "res_pct=%u\n"
        "refresh_hz=%s\n"
        "output_res=%u\n"
        "skip_intro=%u\n"
        "motion_blur=0\n"        /* nobody reads it here; the version before this one takes a file without it for "on" */
        "pro_highres=%u\n"
        "pro_rt_half=%u\n"
        "pro_taa2u=%u\n"
        "low_shadows=%u\n"
        "low_reflections=%u\n"
        "low_volumetric=%u\n"
        "lod_scale=%u\n"
        "low_bvh=%u\n"
        "low_ask=%u\nlow_auto=%u\n"
        "base_highres=%u\n"
        "close_fix=%u\n"
        "weather_fix=%u\n"
        "fg=%u\n"
        "fg_mode=%u\n"
        "fg_enhanced_hud=%u\n"
        "fg_sharpness=%u\n"
        "fg_depth_fx=%u\n"
        "fg_dof_focus=%u\n"
        "reflex=%u\n"
        "fg_early=%u\n"
        "fg_copy=%u\n"
        "fg_measure=%u\n"
        "fg_record_grab=%u\n"
        "fg_follow=%u\n"
        "fg_even=%u\n"
        "atw=%u\n"
        "lfc=%u\n"
        "shortcuts=%u\n"
        "web_port=%u\n"
        "preset=%u\n"
        "auto_fps=%u\n"
        "drs=%u\n"
        "lod_lock=%u\n"
        "sky_fix=%u\n"
        "quality_lock=%u\n"
        "no_vignette=%u\n"
        "no_grain=%u\n"
        "no_ca=%u\n"
        "no_lens_dist=%u\n",
        cfg->fps, cfg->res_pct, hz_s, cfg->output_res,
        cfg->skip_intro, cfg->pro_highres, cfg->pro_rt_half, cfg->pro_taa2u,
        cfg->low_shadows, cfg->low_reflections, cfg->low_volumetric,
        cfg->lod_scale, cfg->low_bvh, cfg->low_ask, cfg->low_auto, cfg->base_highres,
        cfg->close_fix, cfg->weather_fix, cfg->fg, cfg->fg_mode, cfg->fg_enhanced_hud,
        cfg->fg_sharpness, cfg->fg_depth_fx, cfg->fg_dof_focus, cfg->reflex, cfg->fg_early, cfg->fg_copy, cfg->fg_measure, cfg->fg_record_grab, cfg->fg_follow, cfg->fg_even, cfg->atw, cfg->lfc, cfg->shortcuts,
        cfg->web_port, cfg->preset, cfg->auto_fps, cfg->drs,
        cfg->lod_lock, cfg->sky_fix, cfg->quality_lock,
        cfg->no_vignette, cfg->no_grain, cfg->no_ca, cfg->no_lens_dist);
    if (cfg->sliders_custom) {
        fprintf(f,
            "sl_saturation=%.2f\n"
            "sl_contrast=%.2f\n"
            "sl_exposure=%.2f\n"
            "sl_bloom=%.2f\n"
            "sl_neon_boost=%.2f\n"
            "sl_black_level=%.2f\n"
            "sl_hdr_white=%.2f\n"
            "sl_color_temp=%.2f\n"
            "sl_shadow_dist=%.2f\n"
            "sl_lod_mult=%.2f\n",
            (double)cfg->sl_saturation, (double)cfg->sl_contrast, (double)cfg->sl_exposure,
            (double)cfg->sl_bloom, (double)cfg->sl_neon_boost, (double)cfg->sl_black_level,
            (double)cfg->sl_hdr_white, (double)cfg->sl_color_temp, (double)cfg->sl_shadow_dist,
            (double)cfg->sl_lod_mult);
    }

    int err = ferror(f) || fflush(f) != 0;
    if (!err)
        fsync(fileno(f));
    if (fclose(f) != 0)
        err = 1;
    if (err || rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

int vt_config_to_json(const struct vt_config *cfg, char *buf, size_t cap) {
    return snprintf(buf, cap,
        "{\"fps\":%u,\"res_pct\":%u,\"refresh_hz\":%u,\"output_res\":%u,"
        "\"pro_highres\":%u,\"base_highres\":%u,\"pro_rt_half\":%u,\"pro_taa2u\":%u,"
        "\"low_shadows\":%u,\"low_reflections\":%u,\"low_volumetric\":%u,"
        "\"lod_scale\":%u,\"low_bvh\":%u,\"low_ask\":%u,\"skip_intro\":%u,\"close_fix\":%u,"
        "\"weather_fix\":%u,\"fg\":%u,\"fg_mode\":%u,\"fg_enhanced_hud\":%u,\"fg_sharpness\":%u,\"fg_depth_fx\":%u,\"fg_dof_focus\":%u,\"reflex\":%u,\"fg_early\":%u,\"fg_copy\":%u,\"fg_climb\":%u,\"fg_image\":%u,\"fg_shaders\":%u,\"fg_measure\":%u,\"fg_follow\":%u,\"fg_even\":%u,\"fg_tune\":%u,\"fg_queue\":%u,\"fg_ui\":%u,\"atw\":%u,\"lfc\":%u,\"shortcuts\":%u,"
        "\"web_port\":%u,\"preset\":%u,\"auto_fps\":%u,\"drs\":%u,"
        "\"lod_lock\":%u,\"sky_fix\":%u,\"quality_lock\":%u,"
        "\"no_vignette\":%u,\"no_grain\":%u,\"no_ca\":%u,\"no_lens_dist\":%u,\"tv_msgs\":%u,\"img_bands\":%u,\"img_look\":%u,\"img_light\":%u,\"img_color\":%u,\"img_warm\":%u,\"dark_edges\":%u,\"edges_auto\":%u,\"view_pct\":%u}",
        cfg->fps, cfg->res_pct, cfg->refresh_hz, cfg->output_res,
        cfg->pro_highres, cfg->base_highres, cfg->pro_rt_half, cfg->pro_taa2u,
        cfg->low_shadows, cfg->low_reflections, cfg->low_volumetric,
        cfg->lod_scale, cfg->low_bvh, cfg->low_ask, cfg->skip_intro, cfg->close_fix,
        cfg->weather_fix, cfg->fg, cfg->fg_mode, cfg->fg_enhanced_hud,
        cfg->fg_sharpness, cfg->fg_depth_fx, cfg->fg_dof_focus, cfg->reflex, cfg->fg_early, cfg->fg_copy, !!cfg->fg_climb, !!cfg->fg_image, cfg->fg_shaders, cfg->fg_measure, cfg->fg_follow, cfg->fg_even, cfg->fg_tune, cfg->fg_queue, cfg->fg_ui, cfg->atw, cfg->lfc, cfg->shortcuts,
        cfg->web_port, cfg->preset, cfg->auto_fps, cfg->drs,
        cfg->lod_lock, cfg->sky_fix, cfg->quality_lock,
        cfg->no_vignette, cfg->no_grain, cfg->no_ca, cfg->no_lens_dist, cfg->tv_msgs, cfg->img_bands, cfg->img_look, cfg->img_light, cfg->img_color, cfg->img_warm, cfg->dark_edges, cfg->edges_auto, cfg->view_pct);
}

uint32_t vt_check_compat(const struct vt_config *cfg, int is_pro,
                         char *warn_buf, size_t warn_cap) {
    uint32_t flags = 0u;
    size_t pos = 0u;
    if (!cfg)
        return 0u;
    if (warn_buf && warn_cap > 0u)
        warn_buf[0] = '\0';

#define APPEND_WARN(msg) do { \
    if (warn_buf && pos + 2u < warn_cap) { \
        int _n = snprintf(warn_buf + pos, warn_cap - pos, "%s%s", pos ? "; " : "", (msg)); \
        if (_n > 0) pos += ((size_t)_n < warn_cap - pos) ? (size_t)_n : (warn_cap - pos - 1u); \
    } \
} while (0)

    if (!is_pro && cfg->fg && cfg->base_highres) {
        flags |= VT_COMPAT_FG_BASE_HIGHRES;
        APPEND_WARN("base_highres=1 skipped while fg=1 on Base PS5");
    }
    if (cfg->fg && cfg->fg_depth_fx == 1u && cfg->fg_sharpness == 0u) {
        flags |= VT_COMPAT_DEPTH_FX_NO_SHARP;
        APPEND_WARN("fg_depth_fx=1 (FG RCAS) requires fg_sharpness > 0");
    }
    if (cfg->drs > 0u && cfg->fps > 0u && cfg->drs > cfg->fps) {
        flags |= VT_COMPAT_DRS_EXCEEDS_FPS;
        APPEND_WARN("drs target clamped to <= fps");
    }
    if (cfg->drs > 0u && cfg->res_pct == 0u) {
        flags |= VT_COMPAT_DRS_NO_RES;
        APPEND_WARN("drs requires res_pct > 0");
    }
    if (cfg->lfc && cfg->fg) {
        flags |= VT_COMPAT_LFC_WITH_FG;
        APPEND_WARN("lfc steps aside while fg=1");
    }
    if (cfg->lod_lock) {
        flags |= VT_COMPAT_LOD_LOCK_WARN;
        APPEND_WARN("lod_lock=1 may cause driving rubberbanding");
    }
    if (cfg->pro_highres && cfg->res_pct > 90u && cfg->output_res == 0u) {
        flags |= VT_COMPAT_PRO_100_OOM;
        APPEND_WARN("res_pct>90 with pro_highres leaves minimal main pool (OOM risk; <=90% recommended)");
    }
#undef APPEND_WARN
    return flags;
}
