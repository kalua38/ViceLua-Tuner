/* fg_host.h -- Host-side Frame Generation runtime installer & telemetry dumper. */
#ifndef FG_HOST_H
#define FG_HOST_H

#include <stddef.h>
#include <stdint.h>

/* Safety margin (bytes) kept between private PRX code and injected blob tail,
 * and Pass 2 eboot .text cave upper bound (strictly below VT_TC_CAVE_RVA and
 * VI-Patch caves at 0x08f6b3b1..0x08f6c000). */
#define FG_PRX_TAIL_GUARD  16u
#define FG_PASS2_END_RVA   0x08f6b3b0u

void fg_host_reset_session(void);
int  install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already,
                        uint32_t output_res);
void hook_fg_rt_upscalers(uint32_t pid, uint64_t base);
int  try_hook_pad_shortcut(uint32_t pid, uint64_t base);
void wait_and_dump_fg_runtime(uint32_t pid, uint64_t base, uint32_t weather_fix);

/* Shared with the LFC runtime (lfc/lfc_host.c, gtavi-unlockfps.c): a free 64-bit
 * PF_X cave (preferring a game-private app0 PRX .text tail, falling back to
 * eboot.bin's .text tail), its FG_RT_BASE_MAGIC relocation, and whether the
 * FrameGen runtime is already in the game. */
int      find_clean_exec_cave(uint32_t pid, uint64_t base,
                              const uint8_t *patched_blob, size_t blob_sz,
                              size_t magic_off, uint64_t *out_va);
int      patch_fg_blob_base(uint8_t *blob, size_t len, uint64_t eboot_base,
                            size_t *out_magic_off);
uint64_t fg_runtime_cave_va(uint32_t pid, uint64_t base);

/* Retail XOM FrameGen runtime installer (Stage 3):
 * Allocates fresh anonymous RX/RW pages via ptrace+mmap+kernel_mprotect and
 * hooks ONLY RELRO GOT & vtable slots (zero .text reads or writes). */
/* The runtime ends where the 16 KB non-XOM RX VMA ends. The compact build fits in subpages 1..3; the
 * full one (elastic frame generation) starts lower, in the unused end of subpage 0, and is only
 * installed when that part is clean padding. The Force120 stub takes the last 128 bytes of both; the 60 Hz build has none. */
#define XOM_FG_FULL_SZ        0x3600u
#define XOM_FG_COMPACT_SZ     0x3000u
#define XOM_FG_F120_ROOM      0x80u
#ifdef HOST_TEST
int xom_fg_pick_build(const uint8_t *page);
#endif
/* The third build, for a 60 Hz output only (FG_ONLY60): as large as the full one and in its place. 1 = take it the next
 * time a runtime is installed; refresh_hz=60 takes it anyway. It never asks for 120 Hz itself. */
void        xom_fg_set_only60(int on);
void        xom_fg_set_tint(int on);        /* the 60 Hz runtime with fg_tint.h */
uint32_t    xom_fg_tint_id(void);           /* a number for its code */
int         xom_fg_tint_in(void);           /* that one is in the game */
int         xom_fg_wants_only60(uint32_t refresh_hz);
uint64_t    xom_rx_page(uint32_t pid);
void        xom_page_see(uint32_t pid, uint64_t va, const char *what);
int         xom_page_is(uint32_t pid, uint64_t va, uint64_t v);
int         xom_read_entry(uint32_t pid, uint64_t va, uint64_t *out);
int         xom_swap_entry(uint32_t pid, uint64_t va, uint64_t from, uint64_t to);
/* Which runtime is in the game: "full", "compact", "60 Hz", "of another version", or "none". */
const char *xom_fg_build_name(void);
#define XOM_FG_CTRL_PAGE_OFF  0x0030u /* offset of fg_rt_ctrl inside 16 KB data_va */
#define XOM_FG_SYMS_PAGE_OFF  0x0040u /* offset of fg_rt_syms inside 16 KB data_va */

void     xom_build_force120_abs_stub(uint8_t out[114], uint64_t sym_va, uint64_t status_va);
int      xom_install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already,
                                uint32_t output_res, int is_pro, uint32_t refresh_hz,
                                uint64_t *out_data_va);
int      xom_hook_fg_upscalers(uint32_t pid, uint64_t base);
int      xom_fg_watchdog(uint32_t pid, uint64_t base, int *out_hz120);
int      xom_unhook_fg_runtime(uint32_t pid, uint64_t base);
uint64_t xom_fg_active_data_va(void);
/* Call with every reading of fg_rt_ctx (once a second or more often) while the runtime is in the game. Returns 1 once, when
 * the output turns out to be 120 Hz with the 60 Hz build loaded: it then has already told the runtime to pass every
 * frame through, written the log line and shown the notice. The caller only remembers it (hz_seen = 120). */
struct fg_rt_ctx;
int         xom_fg_check_hz(uint32_t pid, uint64_t base, const struct fg_rt_ctx *c);
#ifdef HOST_TEST
extern int  xom_fg_test_hz;
#endif
/* Where the library with the submit function fn may keep its data: readable, not code, right behind it. 0 = not found. */
int      xom_agc_data(uint32_t pid, uint64_t fn, uint64_t *lo, uint64_t *hi);
uint32_t xom_fg_build_id(void);          /* changes with the code that the steps of fg_copy= are about: the runtimes, the copy and the first shader */
void     xom_fg_shaders_id(uint32_t id[4]);     /* the other shaders (fg_shkit.h), which have a proof of their own: all of them, the interpolation, the small pass, the fill */
void     xom_fg_set_copy_room(int reserved); /* the early reserve includes FG_COPY_BYTES (fg_copy.h) */

#endif /* FG_HOST_H */
