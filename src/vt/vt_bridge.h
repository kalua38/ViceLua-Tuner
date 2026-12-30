/* vt_bridge.h -- Integrates ViceTuner Web UI, Timecycle ReShade, Camera FOV/21:9,
 * Anti-Downgrade, Live Weather & Media Tile with the core UnlockFPS/FrameGen engine. */
#ifndef VT_BRIDGE_H
#define VT_BRIDGE_H

#include "vt_config.h"
#include "vt_web.h"

#include <stddef.h>
#include <stdint.h>

/* The shaders of fg_shkit.h and the 60 Hz build of the runtime come together; without them nothing changes. */
#if defined(__has_include)
#if __has_include("fg_shkit_host.h")
#define VT_HAS_SHKIT 1
#endif
#endif

typedef int  (*vt_mem_read_fn)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
typedef int  (*vt_mem_write_fn)(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len);
typedef int  (*vt_is_rw_va_fn)(uint32_t pid, uint64_t va, uint32_t len);
typedef void (*vt_log_fn)(const char *lvl, const char *fmt, ...);
typedef void (*vt_cfg_apply_fn)(const struct vt_config *cfg, int live_only);
typedef void (*vt_temp_read_fn)(int *cpu_c, int *soc_c);
typedef void (*vt_vrr_read_fn)(int *vrr_on, uint16_t *min_hz, uint16_t *max_hz);
typedef void (*vt_notify_fn)(const char *fmt, ...);
typedef int  (*vt_hook_pad_fn)(uint32_t pid, uint64_t base);
struct vt_map { uint64_t lo, hi; uint32_t prot, pad; };
typedef int  (*vt_map_fn)(uint32_t pid, struct vt_map *out, int cap);    /* the game's memory map, in order; how many, -1 none */

/* The calls of the system for fg_record= (fg_rec_sys.h). */
struct fs_sys {                                 /* any of them may be NULL: not there */
    int (*usage)(void *list, int32_t *n);
    int (*name)(uint32_t tid, char *name);
    int (*cores)(uint32_t tid, uint64_t mask[2]);
    int (*state)(uint32_t pid, uint8_t *buf, size_t *len);      /* kinfo_proc, one for each thread of that process */
    int (*soc)(uint32_t *mhz);
    int (*core)(int *mhz);
    int (*power)(void *b);
    int (*cpu_temp)(int *c);
    int (*soc_temp)(int which, int *c);
    uint32_t (*tid)(void);
    uint64_t (*now_us)(void);
    int (*spawn)(void *(*fn)(void *), void *arg);
    void (*nap)(uint32_t us);
    uint32_t pid;                               /* ours */
};

struct vt_bridge_io {
    vt_mem_read_fn  read_mem;
    vt_mem_write_fn write_mem;
    vt_mem_write_fn write_rw_mem;   /* only into pages the game itself may write; NULL: write_mem */
    vt_is_rw_va_fn  is_rw_va;       /* ordinary memory of the game, not code nor a device; NULL: not asked */
    void          (*log_flush)(void); /* the log to the disk now; NULL: none */
    vt_log_fn       log_fn;
    int           (*say_fn)(const char *text);  /* the answer to a change, on the TV (vt_say.h); 0 = the console took it. NULL: only page and log */
    void          (*tv_cost)(uint32_t c[3]);    /* all notices since the start: how many calls, us in all, the longest. NULL: not known */
    vt_cfg_apply_fn on_cfg_change;
    vt_temp_read_fn read_temps;
    vt_vrr_read_fn  read_vrr;
    vt_notify_fn    notify_fn;
    vt_hook_pad_fn  hook_pad_fn;
    vt_map_fn       map_fn;
    int           (*game_alive)(uint32_t pid);  /* is this number the game, still running? NULL: no */
    const struct fs_sys *sys;       /* NULL: a recording without what the console says about itself */
};

enum vt_hook_rc {
    VT_HOOK_OK            =  0,
    VT_HOOK_ALREADY       =  1,
    VT_HOOK_MISMATCH      = -1,
    VT_HOOK_CAVE_BUSY     = -2,
    VT_HOOK_WRITE_FAIL    = -3,
    VT_HOOK_ROLLBACK_FAIL = -4
};

enum vt_hook_rc vt_install_cave_hook(vt_mem_read_fn read_mem, vt_mem_write_fn write_mem,
                                     uint32_t pid,
                                     uint64_t cave_addr, const uint8_t *cave_bytes, uint32_t cave_len,
                                     uint64_t site_addr, const uint8_t *orig_bytes,
                                     const uint8_t *patch_bytes, uint32_t site_len);

enum vt_hook_rc vt_restore_hook_site(vt_mem_read_fn read_mem, vt_mem_write_fn write_mem,
                                     uint32_t pid, uint64_t site_addr,
                                     const uint8_t *orig_bytes, const uint8_t *patch_bytes,
                                     uint32_t site_len);

/* Runtime Diagnostics Mode: formats JSON report (hook states, compat flags, dry-run check). */
int vt_bridge_diagnostics_json(char *buf, size_t cap, int dry_run);

/* Each graphics setting as the game has it now, read back. */
int vt_bridge_gfx_json(char *buf, size_t cap);

int  vt_bridge_init(const struct vt_bridge_io *io, struct vt_config *out_cfg,
                    char *out_url, size_t url_cap);
void vt_bridge_set_sysinfo(int is_pro, uint32_t fw_ver);
int vt_bridge_tv_may(uint32_t lvl);     /* tv_msgs=: may the TV show it? 0 a danger, 1 what matters, 2 the rest */
/* What the TV says when ViceTuner has started. */
void vt_bridge_ready_text(const char *url, char *b, size_t cap);
void vt_bridge_set_compat(int hz120_active, int fg_cave_conflict, const char *title_id);
void vt_bridge_set_drs_bounds(uint32_t boot_res_pct, uint32_t output_res);
void vt_bridge_attach(uint32_t pid, uint64_t base);
void vt_bridge_attach_ex(uint32_t pid, uint64_t base, int xom_mode);
void vt_bridge_set_xom_fg(uint64_t data_va); /* 0: it did not go in, or was taken out, and the game goes on */
void vt_bridge_set_xom_fps_scan(uint32_t lo_rva, uint32_t hi_rva);
int  vt_bridge_xom_active(void);
int  vt_bridge_xom_fg_active(void);
uint32_t vt_pack_fg_pp_flags(const struct vt_config *cfg);
int  vt_bridge_xom_ready_for_fg(void);
uint32_t vt_bridge_fps_now(void);       /* the real frames that the game may be told now: 30 until more is chosen and has its mark */
int  vt_bridge_rate_json(char *buf, size_t cap);
int  vt_bridge_wants_tint(void);        /* and with the picture's own pass in it (fg_tint_host.h); asked once, right before it goes in */
int  vt_bridge_wants_only60(void);      /* the runtime that only does 30 -> 60 is the one for this game, or the next */
void vt_bridge_heap_cut(int cut, uint32_t pid);       /* before attaching: the game starts with a smaller heap for the copies, or not */
int  vt_bridge_wants_copies(void);      /* does the game that starts now need it? */
void vt_bridge_fg_touched(void);        /* frame generation is about to be put into the game */
int  vt_bridge_copy_json(char *buf, size_t cap);
/* 1 = the game makes its images again (vt_remake.h): no way into the game for frame generation, not by hand either. */
int  vt_bridge_images_remade(void);
/* The size the game draws at (vt_render.h), before attaching. page, entry: xom_rx_page and xom_swap_entry of fg_host.c; table, see: xom_read_entry, xom_page_see and xom_page_is, for the view (vt_view.h). */
void vt_bridge_render_start(uint32_t pid, uint64_t base, int open, uint64_t (*page)(uint32_t),
                            int (*entry)(uint32_t, uint64_t, uint64_t, uint64_t),
                            int (*table)(uint32_t, uint64_t, uint64_t *), void (*see)(uint32_t, uint64_t, const char *), int (*same)(uint32_t, uint64_t, uint64_t));
int  vt_bridge_render_json(char *buf, size_t cap);
int  fg_soft_json(char *b, size_t cap);             /* lag_soft= and lag_stay=: their parts of "lag" in /api/status */
int  fg_stay_json(char *b, size_t cap);
int  vt_bridge_lag_holds(void);                     /* lag_steady= has lift_us in the game: SIGTERM waits for vt_bridge_poll to take it back */
void vt_bridge_lag_term(void);                      /*   the only thing the signal handler does then */
int  vt_bridge_lag_bye(void);                       /*   1 = taken back, 0 = nothing was held, -1 = it could not be written */
int  vt_bridge_keep_json(char *buf, size_t cap);     /* the short line in front of the GPU (fg_keep.h) */
int  vt_bridge_tune_json(char *buf, size_t cap);     /* fg_tune=: the values at work */
int  vt_bridge_lag_json(char *buf, size_t cap);      /* pad read to screen, with Frame Generation on and off (fg_lag.h) */
int  vt_bridge_image_json(char *buf, size_t cap);
int  vt_bridge_session_json(char *buf, size_t cap);
int  vt_bridge_trace_json(char *buf, size_t cap);
int  vt_bridge_trials_json(char *buf, size_t cap);    /* "trials" in /api/status: always empty */
int  vt_bridge_best_json(char *buf, size_t cap);      /* is all that was proven on, and if not, why? "best" in /api/status (fg_guard.h) */
int  vt_bridge_ui_json(char *buf, size_t cap);        /* the masks made of it (fg_ui.h), "ui" in /api/status, null in a build without them */
int  vt_bridge_layer_json(char *buf, size_t cap);     /* the layer of the game's interface, "layer" in /api/status */
int  vt_bridge_mark(int pad);           /* fg_record=: this moment, for later. 0: nothing is being recorded */
int  vt_bridge_rec_json(char *buf, size_t cap);       /* "rec" in /api/status */
int  vt_bridge_rec_files(char *buf, size_t cap);      /* GET /api/registro */
const char *vt_bridge_rec_file(uint32_t n);
const char *vt_bridge_trace_file(void); /* fg_measure=: everything so far is in it */
unsigned long vt_bridge_trace_look(void);   /* in between, when something else takes long; returns the time in ms */
void vt_bridge_trace_cut(unsigned long sent, unsigned long size, unsigned long ms, int slow);   /* a download that did not get through */
void vt_bridge_detach(void);
void vt_bridge_poll(int timeout_ms);
void vt_bridge_shutdown(void);
void vt_bridge_reload_config(void);
const struct vt_config *vt_bridge_config(void);

#endif /* VT_BRIDGE_H */
