/* vt_config.h -- ViceTuner persistent configuration & JSON serialization. */
#ifndef VT_CONFIG_H
#define VT_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#define VT_NAME         "ViceLua Tuner"     /* as the user sees it; the folder on the console keeps the name of the program it comes from */
#define VT_VERSION      "1.2.2"
#ifndef VT_LAG_DEFAULT
#define VT_LAG_DEFAULT  1u          /* lag_steady and lag_soft of a console that never chose: fg_steady.h, fg_keep.h */
#endif
#define VT_DATA_DIR     "/data/vicetuner"
#define VT_CONFIG_PATH  "/data/vicetuner/config.txt"
#define VT_LEGACY_PATH  "/data/gtavi-unlockfps/fps.txt"
#define VT_TRACE_PATH   "/data/vicetuner/trace.bin"
#define VT_LOG_PATH     "/data/vicetuner/vicetuner.log"
#define VT_DEFAULT_PORT 6160u
#define VT_VERSION_NAME VT_VERSION
#define VT_CONFIG_REV   6u      /* 2: reflex= chooses the controller lag (0 normal, 1 low, 2 lowest). 3: fg_queue= begins with 1. 4: dark_edges=1 goes back to 0 once.
                                 * 5: everything that was proven is on, whatever an older version had left on trial, and fg_measure= off */

#define VT_FG_SHADERS_DRAW 7u       /* fg_shaders=: the shaders */
#define VT_FG_SHADERS_DEF  8u       /* none: the image before the new one */

/* The graphics settings that a protected copy ignored up to 2.4.3b (vt_bridge.c, XOM_GFX_PENDING), as bits */
enum { VT_LOW_SHADOWS = 1u, VT_LOW_REFL = 2u, VT_LOW_VOL = 4u, VT_LOW_BVH = 8u, VT_LOW_RT_HALF = 16u, VT_LOW_ALL = 31u };

#define VT_VIEW_MIN 80u
#define VT_VIEW_MAX 140u
struct vt_config {
    /* Core UnlockFPS / FrameGen boot & live settings */
    uint32_t fps;             /* 30..120 (default 60) */
    uint32_t res_pct;         /* 0 = stock, 25..100 (default 50) */
    uint32_t render_mark;     /* vt_render.h: 1 = a game with this res_pct= was started and has not lasted a minute yet */
    uint32_t gfx_start;       /* vt_remake.h: 0 = nothing, 1 = only looks at the start, 2 = shadows and fog go in there and the game makes its images again */
    uint32_t view_pct;        /* vt_view.h: the angle of the camera in per cent of the game's, 80 to 140; 100 = its own */
    uint32_t view_look;       /*   1 = only look whether it can be changed, once in every game */
    /* The lag held lower and steadier, by the daemon alone, in words of the runtime's own notes (struct fg_jit). 0 = off: not one write, all as in 1.1.
     * 1 = on. 2 = on and off in turns, to measure on the console what it gives and what it costs (the result goes to the log and to /api/status). */
    uint32_t lag_steady;      /* fg_steady.h: no stretch of a frame that was in time while the game holds its 30, and the pad read back at once after one */
    uint32_t lag_soft;        /* fg_keep.h: the line in front of the GPU is regulated softly in heavy places instead of let go and taken up again */
    uint32_t lag_stay;        /* 0 / 1: the delay control does not step aside when the GPU sets the pace (about 25 frames a second) */
    uint32_t lag_mark;        /* pid of the game in which one of the three is new: a game that ends badly with it switches all three off */
    uint32_t lag_ok;          /* 1 = as they are set they came through ten minutes of good play once: they are not new any more, and no game gets a mark for them.
                               * Only the daemon and the file write it; another value for one of the three makes them new again */
    uint32_t view_mark;       /*   1 = being looked at, 2 = being changed, in a game that has not lasted since */
    uint32_t gfx_start_mark;  /*   1 = that was tried in a game that has not lasted a minute since */
    uint32_t refresh_hz;      /* 0 = auto, 60, or 120 */
    uint32_t output_res;      /* 0 = stock 4K, 1440, 1080 */
    uint32_t pro_highres;     /* 0/1 */
    uint32_t base_highres;    /* 0/1 */
    uint32_t pro_rt_half;     /* 0/1 */
    uint32_t pro_taa2u;       /* 0/1 */
#define VT_SHADOWS_NO_RT 4u
#define VT_SHADOWS_MOST  4u
    uint32_t low_shadows;     /* 0..3, each one more than the last; 4 = only without the ray traced ones, those of the sun as they are */
    uint32_t low_reflections; /* 0/1 */
    uint32_t low_volumetric;  /* 0/1 */
    uint32_t lod_scale;       /* 0 = stock, 25..150 */
    uint32_t low_bvh;         /* 0/1 */
    uint32_t low_ask;         /* VT_LOW_* saved by a version in which they did nothing: a protected copy keeps its own values
                               * until the user says on the page that he wants them (or changes them). 0 = nothing to ask */
    uint32_t low_auto;        /* protected copy, base PS5: what is saved low goes into the game by itself once the user plays. 0 = so it is,
                               * 1 = it did less than 20 s ago in a game that is still running, 2 = a game ended within those: only
                               * by hand, until the user presses "Aplicar ahora" or changes one. Never taken from the page */
    uint32_t skip_intro;      /* 0/1: skip Rockstar logo on launch */
    uint32_t close_fix;       /* 0/1 (default 0; opt-in for 01.000-01.002 only) */
    uint32_t weather_fix;     /* 0=off, 1=Dynamic Weather (All 181 Cycles, zero code cave) */
    uint32_t fg;              /* 0 = off, 1 = FrameGen (2, v2.0.0's VRR LFC, is read as lfc=1) */
    uint32_t fg_mode;         /* 0 = Low-Latency 2x, 1 = Smooth 2x, 2 = Smooth 3x, 3 = MOTION 2x */
    uint32_t fg_enhanced_hud; /* opt-in, MOTION only */
    uint32_t fg_sharpness;    /* 0..100: Native PS5 GPU RCAS sharpening on generated frames */
    uint32_t fg_depth_fx;     /* 0 = off, 1 = foreground-only RCAS, 2 = depth-aware Photo DoF */
    uint32_t fg_dof_focus;    /* 0..100: reversed-Z focal plane distance for Depth DoF (default 50) */
    uint32_t reflex;          /* 0 = the game\'s, 1 = just-in-time pad read (default). 2, the same with less in hand, is not offered: with one mode it becomes 1 */
    uint32_t fg_copy;         /* 0 or 4 (default 4): our own copies of the game's motion vectors and depth (fg/fg_copy.h). 1 to 3 were steps on the way: 4 */
    uint32_t fg_shaders;      /* goes by fg_image=: 7 = the new shaders, 8 = none (fg/fg_shkit.h) */
    /* What fg_guard.h needs, one line of the file, fg_run_mark=, never taken from the page */
    uint32_t fg_run;          /* the number of the game in which all of it is in use now, 0 = none */
    uint32_t fg_fell;         /* 1 = it is off, because two games in a row ended badly; 0 = it is not, or the user did it */
    uint32_t fg_odd;          /* games in a row that did not end by his hand */
    uint32_t fg_queue_dead;   /* games in which the other queue did not answer */
    uint32_t fg_old;          /* the marks of the things below that were there already when that game began, FG_NEW_*: they are not to blame for its end */
    uint32_t fg_best;         /* not in the file: this console, this copy and this code are the ones it was proven with, and it is not switched off */
    uint32_t ask_now, ask_measure;  /* not in the file: fg_now=1 (all of it on again) or fg_measure=1 has just come in */
    uint32_t ask_record;            /* and for fg_record=N: 1 = off, 2 = on (vt/fg_rec_bridge.h) */
    uint32_t fg_record_grab;  /* 0/1 (default 0): a mark in the recording also asks for a capture, which shows the older image for a moment */
    uint32_t ask_grab;              /* the same for fg_grab=N: a capture N - 1 seconds from now (vt/fg_grab.h) */
    uint32_t fps_mark;        /* not from the page: the number of the game in which more than 30 real frames are on trial, 0 = none */
    uint32_t fg_climb;        /* does nothing: the page of an older version sends it */
    uint32_t fg_image;        /* 0/1 (default 1): the new shaders for the generated images. They need the copies */
    uint32_t hz_seen;         /* output of the last session with frame generation: 60, 120, 0 = not known */
    uint32_t fg_early;        /* 0/1 (default 0). Only the 60 Hz runtime at fg_copy step 4 looks at it: 0 = a frame that is more than
                               * one vblank late gets a second fill, 1 = only the first (the name is of an older use) */
    uint32_t fg_measure;      /* 0/1 (default 0): write down the times of every frame (fg_trace.h) */
    uint32_t fg_follow;       /* 0..8 ms (default 0). 60 Hz runtime with reflex: how much longer than 33.4 ms the time between two pad
                               * reads may be while the game is that slow (fg_jit_wait_us) */
    uint32_t fg_even;         /* 0..6 ms (default 0). 60 Hz runtime: time kept in hand while the game is too slow for two vblanks a frame,
                               * so that a long pass does not repeat an image (fg_jit_stretch) */
    uint32_t fg_tune;         /* 0/1 (default 1): the short line in front of the GPU in heavy places (fg_keep.h) */
    uint32_t fg_queue;        /* 0/1 (default 1): our passes go to a queue of their own, 2f (fg_queue.h) */
    uint32_t fg_ui;           /* 0/1 (default 1): masks of the game's own interface for the generated images (fg_ui.h) */
    uint32_t fg_look_told;    /* the sum of the mark of the colours (vt_look.h) whose fall the TV has said: that mark stays until they are asked for again */
    uint32_t atw;             /* 0/1: DualSense Depth-Aware ATW on generated frames (default 1) */
    uint32_t lfc;             /* 0/1: VRR LFC by flip rate on 120 Hz VRR; steps aside for FrameGen */
    uint32_t shortcuts;       /* 0/1: DualSense L1+R1+D-Pad live shortcuts (default 1) */
    uint32_t tv_msgs;         /* 0..2 (default 2): notices on the TV. 2 = all, 1 = only what matters, 0 = only falls and dangers (vt_say.h) */

    /* ViceTuner Web UI & live tuner settings */
    uint32_t web_port;        /* 1024..65535 (default 6160) */
    uint32_t preset;          /* 0..15 (default 0 = Stock) */
    uint32_t auto_fps;        /* 0 = off, 40 or 60 = dynamic LOD target */
    uint32_t drs;             /* 0 = off, 30/40/60 = Dynamic Resolution target */

    /* Anti-Downgrade switches (saved so they survive a restart, #67) */
    uint32_t lod_lock;        /* 0/1 */
    uint32_t sky_fix;         /* 0/1: Sky & Side Darkening Fix */
    uint32_t quality_lock;    /* 0/1 */

    /* Persistent post-FX toggles (0/1) & custom ReShade slider overrides */
    uint32_t no_vignette;     /* 0/1 */
    uint32_t no_grain;        /* 0/1 */
    uint32_t no_ca;           /* 0/1: chromatic aberration */
    uint32_t no_lens_dist;    /* 0/1: lens distortion */
    uint32_t dark_edges;      /* 0 = the game's; 1 = the bands at the top and at the bottom, "Quitar"; for tests: 2 = the vignette of the effects, 3 = the bottom edge, 4 = 1 and 2, 5 = all */
    /* The picture's own pass (fg/fg_tint.h, vt/fg_tint_host.h), only in a protected copy. All as the game is: no pass at all. */
    uint32_t img_bands;       /* 0 = the game's; 1 = the edges at the top and at the bottom get back the light the game takes from them */
    uint32_t img_look;        /* 1 = only look for the picture, for the log: nothing is changed, whatever the four below and the one above say */
    uint32_t img_light;       /* 70..150 %, 100 = as it is */
    uint32_t img_color;       /* 0..150 %, 100 */
    uint32_t img_seen;        /* not from the page: the look (img_look=) has found all as expected on this console, for the code with this number; 0 = not yet */
    uint32_t img_warm;        /* 0..100, 50 = as it is; less is colder */
    uint32_t edges_auto;      /* who put dark_edges= there. 0 = the user. 1 = ViceTuner (up to cfg_rev=3): he had saved no_vignette=1, which does nothing on a
                               * protected copy, so the option that does is on, and the page says so until he answers. 2 = a file from
                               * before dark_edges=, and which kind of copy he has is not known yet */
    uint32_t xom_seen;        /* 1: the last game started had protected code (retail copy) */
    uint32_t fg_mode_was;     /* not saved: 1 + the mode that vt_config_one_mode() has just made a 1, 0 = none */
    uint32_t sliders_custom;  /* 0 = use preset defaults, 1 = restore sl_* values below */
    float    sl_saturation;
    float    sl_contrast;
    float    sl_exposure;
    float    sl_bloom;
    float    sl_neon_boost;
    float    sl_black_level;
    float    sl_hdr_white;
    float    sl_color_temp;
    float    sl_shadow_dist;
    float    sl_lod_mult;
};

/* Declarative Feature Compatibility Layer bitmask flags */
#define VT_COMPAT_FG_BASE_HIGHRES  (1u << 0) /* fg=1 + base_highres=1 on Base PS5 */
#define VT_COMPAT_DEPTH_FX_NO_SHARP (1u << 1) /* fg_depth_fx=1 (FG RCAS) with fg_sharpness=0 */
#define VT_COMPAT_DRS_EXCEEDS_FPS  (1u << 2) /* drs > fps (auto-clamped to <= fps) */
#define VT_COMPAT_DRS_NO_RES       (1u << 3) /* drs > 0 with res_pct == 0 */
#define VT_COMPAT_LFC_WITH_FG      (1u << 4) /* lfc=1 with fg=1 (LFC steps aside) */
#define VT_COMPAT_LOD_LOCK_WARN    (1u << 5) /* lod_lock=1 advisory (driving rubberbanding) */
#define VT_COMPAT_PRO_100_OOM      (1u << 6) /* pro_highres=1 + res_pct>90 (low main pool headroom) */

uint32_t vt_check_compat(const struct vt_config *cfg, int is_pro,
                         char *warn_buf, size_t warn_cap);

void vt_config_defaults(struct vt_config *cfg);
void vt_config_clamp(struct vt_config *cfg);
int  vt_config_load(struct vt_config *cfg, const char *path);
int  vt_config_save(const struct vt_config *cfg, const char *path);
int  vt_config_set_kv(struct vt_config *cfg, const char *key, const char *val);
int  vt_config_one_mode(const struct vt_config *cfg); /* 1 = only Smooth 2x (fg_mode=1): a protected copy on a 60 Hz screen */
int  vt_config_edges_wish(struct vt_config *cfg);     /* 1 = edges_auto= was decided just now (after the load, and when xom_seen= changes) */
int  vt_config_to_json(const struct vt_config *cfg, char *buf, size_t cap);

#endif /* VT_CONFIG_H */
