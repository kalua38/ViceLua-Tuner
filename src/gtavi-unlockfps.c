/* gtavi-unlockfps.c -- runtime FPS unlocker, resolution scaler & performance
 * patcher for Grand Theft Auto VI (PPSA01547 / PPSA29660 / PPSA38500) on a
 * jailbroken PS5 / PS5 Pro.
 *
 * What this payload does:
 *   - loads settings from /data/vicetuner/config.txt (defaults: fps=60,
 *     res_pct=50 [1920x1080 internal on 4K], refresh_hz=auto),
 *   - watches eboot.bin processes strictly for supported GTAVI Title IDs
 *     without touching memory of any other app or system process,
 *   - resolves eboot.bin's ASLR base address and verifies 64 bytes of context
 *     around every patch site before writing anything,
 *   - unlocks the 30 FPS cap, lowers fwTimer's floor to 1/3000s (1.0x speed),
 *     and scales TAA2U (PS5) & PSSR (PS5 Pro) with multiple-of-4 rounding,
 *   - negotiates HDMI 120 Hz automatically via a fast direct-GOT
 *     sceVideoOutOpen hook with safe 60 Hz fallback (refresh_hz=auto/120),
 *   - supports optional boot-time tweaks via SIGSTOP/SIGCONT freeze
 *     (output_res, pro_highres, base_highres, pro_rt_half,
 *     pro_taa2u, low_shadows 1-4, low_reflections, low_volumetric, lod_scale,
 *     low_bvh) and background daemon mode,
 *   - uses DMAP page-table writes on FW >= 8.40 (or mdbg_copyin on older FW).
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#ifndef HOST_TEST
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#endif
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include "fg_runtime.h"
#include "build_profile.h"
#include "skip_intro.h"
#include "patch_data.h"
#include "proc_io.h"
#include "ps5_sys.h"
#include "force120_host.h"
#include "fg_host.h"
#include "heap_patch.h"
#include "vt_config.h"
#include "xom_vma_guard.h"

#ifndef HOST_TEST
#include <sys/mman.h>
#include <sys/syscall.h>
#include "lfc_host.h"
#include "vt_bridge.h"
#include "fg_copy_host.h"
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
extern int vt_bridge_pause120_active(void);
#else
static inline int vt_bridge_pause120_active(void) { return 0; }
#endif

#define TOOL_VERSION "1.2.2"

/* Process name shown by payload managers (PLDMGR lists names ending in .elf;
 * kernel keeps at most 19 chars). */
#define PROC_NAME "ViceTuner.elf"

#ifndef LOG_DIR
#define LOG_DIR "/data/vicetuner"
#endif
#define LOG_PATH  LOG_DIR "/vicetuner.log"
#define CONF_PATH LOG_DIR "/config.txt"

#define LOCK_PORT 47961 /* loopback UDP port held as a single-instance lock */

#define POLL_USEC       100000u /* 100 ms: gentle polling when no boot freeze is needed */
#define EARLY_POLL_USEC 50000u  /* 50 ms: catches sceVideoOutOpen / ApplySettings gently */
#define FAST_POLL_USEC  1000u   /* 1 ms: only for pro_highres / base_highres heap init */
#define IDLE_POLL_USEC  500000u /* 500 ms: daemon sleep while GTAVI is already patched */
#define WAIT_TIMEOUT_MS 600000ul /* 10 min one-shot wait timeout */
#define LIST_TRIES    5u
#define RESOLVE_TRIES 60u     /* 60 * 100 ms = 6 s for eboot mapping */
#define RESOLVE_USEC  100000u
#define WRITE_TRIES   3u
#define WRITE_USEC    100000u

enum {
    EXIT_OK = 0,
    EXIT_ALREADY_RUNNING = 1,
    EXIT_NO_GAME = 3,
    EXIT_NO_TARGET = 5,
    EXIT_WRITE_FAIL = 7,
    EXIT_NO_PROC_LIST = 8,
};

/* -------------------------------------------------------------- settings */

static struct vt_config g_cfg = {
    .fps = DEFAULT_FPS,
    .res_pct = DEFAULT_RES_PCT,
    .refresh_hz = DEFAULT_REFRESH_HZ,
    .output_res = DEFAULT_OUTPUT_RES,
    .pro_highres = DEFAULT_PRO_HIGHRES,
    .base_highres = DEFAULT_BASE_HIGHRES,
    .pro_rt_half = DEFAULT_PRO_RT_HALF,
    .pro_taa2u = DEFAULT_PRO_TAA2U,
    .low_shadows = DEFAULT_LOW_SHADOWS,
    .low_reflections = DEFAULT_LOW_REFLECTIONS,
    .low_volumetric = DEFAULT_LOW_VOLUMETRIC,
    .lod_scale = DEFAULT_LOD_SCALE,
    .low_bvh = DEFAULT_LOW_BVH,
    .close_fix = DEFAULT_CLOSE_FIX,
    .weather_fix = DEFAULT_WEATHER_FIX,
    .fg = DEFAULT_FG_PROBE,
};
static float g_scale;            /* final render scale (even width and height) */
static uint32_t g_res_w, g_res_h;  /* resulting internal resolution */
static uint32_t g_heap_pages;      /* 0 = leave the heap stock */

static const char *refresh_hz_str(uint32_t hz) {
    if (hz == REFRESH_HZ_AUTO) return "auto";
    if (hz == REFRESH_HZ_120)  return "120";
    return "60";
}

#ifdef HOST_TEST
static int parse_refresh_hz(const char *s, uint32_t *out) {
    int v;
    while (*s == ' ' || *s == '\t')
        s++;
    if ((s[0] == 'a' || s[0] == 'A') && (s[1] == 'u' || s[1] == 'U') &&
        (s[2] == 't' || s[2] == 'T') && (s[3] == 'o' || s[3] == 'O') &&
        (s[4] == '\0' || s[4] == '\n' || s[4] == '\r' ||
         s[4] == ' ' || s[4] == '\t' || s[4] == '#')) {
        *out = REFRESH_HZ_AUTO;
        return 0;
    }
    v = atoi(s);
    if (v == 60)  { *out = REFRESH_HZ_60;  return 0; }
    if (v == 120) { *out = REFRESH_HZ_120; return 0; }
    return -1;
}
#endif

/* ------------------------------------------------------------ the patch */

struct patch_site {
    const char *name;
    uint32_t rva;
    uint32_t len;
    const uint8_t *ctx;
    uint8_t patch[24];
};

static int ctx_matches_site(const uint8_t cur[64], const struct patch_site *s) {
    return !memcmp(cur, s->ctx, CTX_OFF) &&
           !memcmp(cur + CTX_OFF + s->len, s->ctx + CTX_OFF + s->len,
                   64u - CTX_OFF - s->len);
}

static int ctx_matches_site_fuzzy(const uint8_t cur[64], const struct patch_site *s) {
    unsigned i, matched = 0, total = 0;
    if (!s || !s->ctx || s->len == 0u || CTX_OFF + s->len > 64u)
        return 0;
    for (i = 0; i < 64u; i++) {
        if (i >= CTX_OFF && i < CTX_OFF + s->len)
            continue;
        total++;
        if (cur[i] == s->ctx[i])
            matched++;
    }
    if (total == 0u || matched * 100u < total * 55u)
        return 0;
    if (memcmp(cur + CTX_OFF, s->patch, s->len) == 0)
        return 1;
    if (s->len == 1u)
        return cur[CTX_OFF] == s->ctx[CTX_OFF];
    /* Non-RIP sites match full stock bytes; RIP-bearing sites match opcode prefix (>=2 B). */
    return cur[CTX_OFF] == s->ctx[CTX_OFF] && cur[CTX_OFF + 1u] == s->ctx[CTX_OFF + 1u];
}

/* Checked memory read: pre-fills out with a sentinel and double-reads with a
 * second sentinel if untouched. Detects FW 14.xx XOM (execute-only) segments
 * where mdbg_copyout() returns 0 without copying any bytes (-2 = XOM untouched). */
static int proc_read_checked(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len) {
    uint32_t i;
    int all_a = 1;
    if (!out || len == 0u)
        return -1;
    memset(out, 0x5a, len);
    if (proc_read(pid, addr, out, len)) {
        memset(out, 0, len);
        return -1;
    }
    for (i = 0; i < len; i++) {
        if (out[i] != 0x5au) {
            all_a = 0;
            break;
        }
    }
    if (all_a) {
        uint8_t check[64];
        uint32_t clen = (len <= (uint32_t)sizeof(check)) ? len : (uint32_t)sizeof(check);
        int all_b = 1;
        memset(check, 0xa5, clen);
        if (proc_read(pid, addr, check, clen)) {
            memset(out, 0, len);
            return -1;
        }
        for (i = 0; i < clen; i++) {
            if (check[i] != 0xa5u) {
                all_b = 0;
                break;
            }
        }
        if (all_b) {
            memset(out, 0, len);
            return -2;
        }
    }
    return 0;
}

static int verify_site_mode(uint32_t pid, uint64_t base, const struct patch_site *s, int exact_ctx) {
    uint8_t ctx[64];
    unsigned i;
    int all_zero = 1;
    int rc = proc_read_checked(pid, base + s->rva - CTX_OFF, ctx, 64);
    if (rc < 0)
        return rc;
    for (i = 0; i < 64u; i++) {
        if (ctx[i] != 0u) {
            all_zero = 0;
            break;
        }
    }
    if (all_zero)
        return -2;
    return (exact_ctx ? ctx_matches_site(ctx, s) : ctx_matches_site_fuzzy(ctx, s)) ? 1 : 0;
}

static int verify_site(uint32_t pid, uint64_t base, const struct patch_site *s) {
    return verify_site_mode(pid, base, s, vt_profile_get()->exact_ctx);
}

/* Pure helper: scan buf[0..buf_len-1] for a 64-byte masked patch_site signature.
 * Returns offset of the patch site itself (i.e. start + CTX_OFF), or -1 if absent. */
static int aob_find_in_buf(const uint8_t *buf, size_t buf_len, const struct patch_site *s) {
    size_t i;
    if (!buf || !s || !s->ctx || buf_len < 64u || s->len > 32u)
        return -1;
    for (i = 0; i + 64u <= buf_len; i++) {
        if (buf[i] == s->ctx[0] && buf[i + 1] == s->ctx[1] &&
            ctx_matches_site(buf + i, s))
            return (int)(i + CTX_OFF);
    }
    return -1;
}

/* Zero-cost fast-path AOB fallback: called ONLY when a known RVA mismatches
 * (e.g. a future game update shifted code by a few KB). Scans +/-256 KB around
 * s->rva in 16 KB overlapping chunks and relocates ONLY on a unique 64-byte match. */
static int aob_relocate_site(uint32_t pid, uint64_t base, struct patch_site *s) {
    uint8_t chunk[16384u + 64u];
    uint32_t min_rva, max_rva, pos;
    uint32_t found_rva = 0;
    unsigned matches = 0;
    uint32_t text_max = vt_profile_get()->text_max_rva;
    if (!s || !s->ctx || s->rva < VT_TEXT_MIN_RVA)
        return 0;
    min_rva = (s->rva > VT_AOB_WINDOW_BYTES + VT_TEXT_MIN_RVA)
                  ? (s->rva - VT_AOB_WINDOW_BYTES) : VT_TEXT_MIN_RVA;
    max_rva = (s->rva + VT_AOB_WINDOW_BYTES < text_max)
                  ? (s->rva + VT_AOB_WINDOW_BYTES) : text_max;
    for (pos = min_rva; pos + 64u <= max_rva; pos += 16384u) {
        uint32_t want = max_rva - pos;
        size_t off_start = 0;
        if (want > (uint32_t)sizeof(chunk))
            want = (uint32_t)sizeof(chunk);
        if (proc_read(pid, base + pos, chunk, want))
            continue;
        while (off_start + 64u <= want) {
            int rel = aob_find_in_buf(chunk + off_start, want - off_start, s);
            if (rel < 0)
                break;
            uint32_t rva = pos + (uint32_t)off_start + (uint32_t)rel;
            if (matches == 0 || rva != found_rva) {
                found_rva = rva;
                matches++;
                if (matches > 1u) {
                    logmsg("WARN", "aob_fallback: ambiguous signature for %s (>1 matches); refusing relocation",
                           s->name);
                    return 0;
                }
            }
            off_start += (size_t)rel - CTX_OFF + 1u;
        }
    }
    if (matches == 1u) {
        uint32_t old_rva = s->rva;
        s->rva = found_rva;
        logmsg("OK", "aob_fallback: relocated %s 0x%x -> 0x%x (delta %+d B)",
               s->name, old_rva, found_rva, (int32_t)(found_rva - old_rva));
        return 1;
    }
    return 0;
}

/* Returns: 1 = matches GTAVI (clean or already patched), 0 = mismatch,
 * -1 = memory not ready yet, -2 = execute-only XOM (mdbg read untouched or all-zero). */
static int verify_gtavi_process(uint32_t pid, struct patch_site sites[2],
                                uint64_t *out_base, int vma_xo) {
    uint64_t base = 0;
    unsigned tries;
    unsigned max_tries = vma_xo ? 8u : RESOLVE_TRIES;
    for (tries = 1; tries <= max_tries; tries++) {
        if (!eboot_base(pid, &base)) {
            size_t pi, nprof = vt_profile_count();
            int saw_unreadable = 0;
            for (pi = 0; pi < nprof; pi++) {
                const struct vt_build_profile *prof = vt_profile_by_index(pi);
                struct patch_site s0 = sites[0], s1 = sites[1];
                int r0, r1;
                s0.rva = prof->site1_rva;
                s1.rva = prof->site2_rva;
                r0 = verify_site_mode(pid, base, &s0, prof->exact_ctx);
                if (r0 == -2) {
                    *out_base = base;
                    return -2;
                }
                if (r0 == 0 && prof->exact_ctx && aob_relocate_site(pid, base, &s0))
                    r0 = 1;
                if (r0 < 0) {
                    saw_unreadable = 1;
                    continue;
                }
                if (r0 != 1)
                    continue;
                r1 = verify_site_mode(pid, base, &s1, prof->exact_ctx);
                if (r1 == -2) {
                    *out_base = base;
                    return -2;
                }
                if (r1 == 0 && prof->exact_ctx && aob_relocate_site(pid, base, &s1))
                    r1 = 1;
                if (r1 < 0) {
                    saw_unreadable = 1;
                    continue;
                }
                if (r1 == 1) {
                    vt_profile_set(prof);
                    sites[0].rva = s0.rva;
                    sites[1].rva = s1.rva;
                    *out_base = base;
                    return 1;
                }
            }
            if (!saw_unreadable)
                return 0;
        }
        usleep(RESOLVE_USEC);
    }
    return -1;
}

/* Read-only diagnostic helper called ONLY when XOM vtable fingerprinting fails:
 * logs eboot VMA layout, exact per-profile vtable probe values, a bounded r--
 * scan for the (PSSR::Execute, TAA2U::Execute) vtable pair (+0xa0 stride,
 * +0x4200 code delta), and a read-only peek of Profile 0 RW globals. */
static void xom_scan_relro_vtable_pair(uint32_t pid, uint64_t base,
                                       uint32_t center_rva, unsigned *hits_logged) {
    uint32_t lo = (center_rva > 0x20000u) ? ((center_rva - 0x20000u) & ~0xfffu) : 0u;
    uint32_t hi = (center_rva + 0x20000u) & ~0xfffu;
    uint64_t chunk[512 + 21]; /* 4 KB + 168 B overlap for +0xa0 pair lookup */
    uint32_t cur;

    for (cur = lo; cur < hi && *hits_logged < 4u; cur += 4096u) {
        uint32_t rd = (uint32_t)sizeof(chunk);
        uint32_t nq, i;
        if (!verify_ro_data_range(pid, base, cur, rd))
            continue;
        if (proc_read_checked(pid, base + cur, (uint8_t *)chunk, rd) != 0)
            continue;
        nq = 4096u / 8u;
        for (i = 0; i < nq && *hits_logged < 4u; i++) {
            uint64_t q_pssr = chunk[i];
            uint64_t q_taa  = chunk[i + (0xa0u / 8u)];
            if (q_pssr < base + 0x05000000ull || q_pssr >= base + 0x07800000ull)
                continue;
            if (q_taa < q_pssr || q_taa - q_pssr < 0x3000ull || q_taa - q_pssr > 0x6000ull)
                continue;
            {
                uint32_t pssr_vt = cur + i * 8u;
                uint32_t taa_vt  = pssr_vt + 0xa0u;
                uint64_t pssr_fn = q_pssr - base;
                uint64_t taa_fn  = q_taa - base;
                logmsg("INFO", "xom: diag pair pssr_vt=0x%x taa_vt=0x%x -> pssr_fn=0x%llx taa_fn=0x%llx (fn_gap=0x%llx, d_vt0=%+d, d_fn0=%+lld)",
                       pssr_vt, taa_vt,
                       (unsigned long long)pssr_fn, (unsigned long long)taa_fn,
                       (unsigned long long)(taa_fn - pssr_fn),
                       (int32_t)(pssr_vt - PSSR_EXEC_VTABLE_RVA),
                       (long long)((int64_t)pssr_fn - (int64_t)PSSR_EXEC_RVA));
                (*hits_logged)++;
            }
        }
    }
}

static void xom_log_vtable_diagnostics(uint32_t pid, uint64_t base) {
    size_t pi, nprof = vt_profile_count();
    unsigned hits = 0u;
    const struct vt_build_profile *p0 = vt_profile_by_index(0);

    log_eboot_vmas(pid, base);
    for (pi = 0; pi < nprof; pi++) {
        const struct vt_build_profile *prof = vt_profile_by_index(pi);
        uint64_t vt0 = 0ull, vt1 = 0ull;
        int r0 = proc_read_checked(pid, base + prof->taa2u_exec_vtable_rva,
                                   (uint8_t *)&vt0, sizeof(vt0));
        int r1 = proc_read_checked(pid, base + prof->pssr_exec_vtable_rva,
                                   (uint8_t *)&vt1, sizeof(vt1));
        logmsg("INFO", "xom: profile %s vtable probe rc=(%d,%d) got=(0x%llx,0x%llx) rel=(0x%llx,0x%llx) want=(0x%x,0x%x)",
               prof->name, r0, r1,
               (unsigned long long)vt0, (unsigned long long)vt1,
               (unsigned long long)(vt0 >= base ? vt0 - base : 0ull),
               (unsigned long long)(vt1 >= base ? vt1 - base : 0ull),
               prof->taa2u_exec_rva, prof->pssr_exec_rva);
    }
    xom_scan_relro_vtable_pair(pid, base, PSSR_EXEC_VTABLE_RVA, &hits);
    if (hits == 0u && nprof > 1u)
        xom_scan_relro_vtable_pair(pid, base, vt_profile_by_index(1)->pssr_exec_vtable_rva, &hits);
    if (hits == 0u)
        logmsg("INFO", "xom: diag pair scan found 0 candidates in +/-128KB RELRO windows");
    if (p0 &&
        verify_rw_scratch_page(pid, base, p0->g_target_frametime_us_rva, 4u) &&
        verify_rw_scratch_page(pid, base, p0->g_min_frame_sec_rva, 8u) &&
        verify_rw_scratch_page(pid, base, p0->g_lod_scale_rva, 4u) &&
        verify_rw_scratch_page(pid, base, p0->g_motion_blur_rva, 1u)) {
        uint32_t ft_us = 0u, min_u32 = 0u, lod_u32 = 0u;
        uint8_t mb = 0xffu;
        proc_read(pid, base + p0->g_target_frametime_us_rva, (uint8_t *)&ft_us, 4u);
        proc_read(pid, base + p0->g_min_frame_sec_rva, (uint8_t *)&min_u32, 4u);
        proc_read(pid, base + p0->g_lod_scale_rva, (uint8_t *)&lod_u32, 4u);
        proc_read(pid, base + p0->g_motion_blur_rva, &mb, 1u);
        logmsg("INFO", "xom: diag p0 rw peek: ft_us=%u min_sec=0x%08x lod=0x%08x mb=%u",
               ft_us, min_u32, lod_u32, (unsigned)mb);
    }
}

/* Safe XOM profile verification: identifies the GTA VI build purely from
 * relocated upscaler vtable pointers in .data.rel.ro (r--), never reading .text.
 * Returns: 1 = matched, 0 = mismatch (unmapped build), -1 = unreadable. */
static int verify_gtavi_xom_vtables(uint32_t pid, uint64_t base) {
    unsigned tries, any_nonzero_mismatches = 0u;
    size_t pi, nprof = vt_profile_count();
    for (tries = 1; tries <= RESOLVE_TRIES; tries++) {
        int any_nonzero = 0;
        for (pi = 0; pi < nprof; pi++) {
            const struct vt_build_profile *prof = vt_profile_by_index(pi);
            uint64_t vt0 = 0ull, vt1 = 0ull;
            int r0 = proc_read_checked(pid, base + prof->taa2u_exec_vtable_rva,
                                       (uint8_t *)&vt0, sizeof(vt0));
            int r1 = proc_read_checked(pid, base + prof->pssr_exec_vtable_rva,
                                       (uint8_t *)&vt1, sizeof(vt1));
            if (r0 != 0 || r1 != 0)
                continue;
            if (vt0 == base + prof->taa2u_exec_rva &&
                vt1 == base + prof->pssr_exec_rva) {
                vt_profile_set(prof);
                return 1;
            }
            /* Accept our own already-installed XOM-FG entry table after a daemon
             * hot-restart so the fresh daemon can hot-swap the runtime cleanly. */
            if ((vt0 & 7ull) == 0ull && (vt1 & 7ull) == 0ull &&
                vt0 >= FG_ENTRY_TAA2U_EXEC && vt1 >= FG_ENTRY_PSSR_EXEC &&
                (vt0 - FG_ENTRY_TAA2U_EXEC) == (vt1 - FG_ENTRY_PSSR_EXEC) &&
                (vt0 - FG_ENTRY_TAA2U_EXEC) != 0ull) {
                vt_profile_set(prof);
                return 1;
            }
            if (vt0 != 0ull || vt1 != 0ull)
                any_nonzero = 1;
        }
        if (any_nonzero && ++any_nonzero_mismatches >= 15u) {
            xom_log_vtable_diagnostics(pid, base);
            return 0;
        }
        usleep(RESOLVE_USEC);
    }
    xom_log_vtable_diagnostics(pid, base);
    return any_nonzero_mismatches ? 0 : -1;
}

static int apply_site(uint32_t pid, uint64_t base, const struct patch_site *s,
                      int *already_patched) {
    uint64_t addr = base + s->rva;
    uint8_t cur[24];
    unsigned t;
    for (t = 1; t <= WRITE_TRIES; t++) {
        if (proc_read(pid, addr, cur, s->len)) {
            logmsg("WARN", "%s try %u/%u: read failed", s->name, t, WRITE_TRIES);
        } else if (!memcmp(cur, s->patch, s->len)) {
            logmsg("OK", "%s already patched at 0x%llx", s->name,
                   (unsigned long long)addr);
            *already_patched = 1;
            return 0;
        } else if (proc_write(pid, addr, s->patch, s->len)) {
            logmsg("WARN", "%s try %u/%u: write rejected", s->name, t, WRITE_TRIES);
        } else if (proc_read(pid, addr, cur, s->len)) {
            logmsg("WARN", "%s try %u/%u: readback failed", s->name, t, WRITE_TRIES);
        } else if (!memcmp(cur, s->patch, s->len)) {
            logmsg("OK", "%s patched at 0x%llx (try %u)", s->name,
                   (unsigned long long)addr, t);
            return 0;
        } else {
            logmsg("WARN", "%s try %u/%u: readback mismatch", s->name, t, WRITE_TRIES);
        }
        usleep(WRITE_USEC);
    }
    return -1;
}

static int g_xom_mode;     /* below */
/* Update live RAM globals so both the FPS unlock and normal 1.0x game speed
 * (fwTimer min delta-time floor) take effect immediately, even mid-session. */
static void update_live_globals(uint32_t pid, uint64_t base) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint32_t cur_us = 0;
    uint32_t want_us = 1000000u / g_cfg.fps;
    uint8_t auto_lock = 0xffu;
    uint8_t buf[4];
    uint8_t floor_buf[4];

    /* Set fwTimer min/target frame floor to 1/3000s (0x39aec33e, native RAGE value) */
    {
        uint8_t orig_min[4];
        int have_orig = (proc_read(pid, base + prof->g_min_frame_sec_rva, orig_min, 4) == 0);
        put32le(floor_buf, 0x39aec33eu);
        if (!proc_write(pid, base + prof->g_min_frame_sec_rva, floor_buf, 4)) {
            if (!proc_write(pid, base + prof->g_target_frame_sec_rva, floor_buf, 4)) {
                logmsg("OK", "updated fwTimer min/target frame floor to 1/3000s (1.0x speed)");
            } else {
                if (have_orig)
                    proc_write(pid, base + prof->g_min_frame_sec_rva, orig_min, 4);
                logmsg("WARN", "could not update fwTimer target floor; rolled back min floor");
            }
        } else {
            logmsg("WARN", "could not update fwTimer floor globals");
        }
    }

    if (g_xom_mode) {           /* motion blur: always off on a protected copy (vt_bridge.c, XOM_BLUR) */
        uint8_t zero = 0;
        if (!proc_write(pid, base + prof->g_motion_blur_rva, &zero, 1))
            logmsg("OK", "disabled live MotionBlur global");
    }

    if (vt_bridge_pause120_active())
        return;

    if (proc_read(pid, base + prof->g_target_frametime_us_rva, buf, 4))
        return;
    cur_us = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
             ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
    if (cur_us == 0 || cur_us == want_us)
        return;

    {
        uint8_t orig_us[4];
        memcpy(orig_us, buf, 4);
        put32le(buf, want_us);
        if (!proc_write(pid, base + prof->g_target_frametime_us_rva, buf, 4)) {
            if (!proc_write(pid, base + prof->g_requested_framelock_rva, &auto_lock, 1)) {
                logmsg("OK", "updated live g_TargetFrameTimeUs: %u -> %u us", cur_us, want_us);
            } else {
                proc_write(pid, base + prof->g_target_frametime_us_rva, orig_us, 4);
                logmsg("WARN", "could not trigger framelock recalc; rolled back g_TargetFrameTimeUs");
            }
        } else {
            logmsg("WARN", "could not update live g_TargetFrameTimeUs (non-fatal)");
        }
    }
}

static void trigger_fliprate_recalc(uint32_t pid, uint64_t base) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint8_t auto_lock = 0xffu;
    if (!proc_write(pid, base + prof->g_requested_framelock_rva, &auto_lock, 1))
        logmsg("OK", "triggered SetFlipRate recalculation for 120 Hz");
}


#ifdef HOST_TEST
int install_force120hz(uint32_t pid, uint64_t base, int *frozen, int *already) {
    (void)pid; (void)base; (void)frozen; (void)already; (void)FORCE120_CAVE; return 0;
}
uint32_t wait_force120hz_result(uint32_t pid, uint64_t base) {
    (void)pid; (void)base; return 0;
}
void fg_host_reset_session(void) {}
int install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already, uint32_t output_res) {
    (void)pid; (void)base; (void)frozen; (void)already; (void)output_res; return 0;
}
void hook_fg_rt_upscalers(uint32_t pid, uint64_t base) { (void)pid; (void)base; }
int  try_hook_pad_shortcut(uint32_t pid, uint64_t base) { (void)pid; (void)base; return 0; }
void wait_and_dump_fg_runtime(uint32_t pid, uint64_t base, uint32_t weather_fix) {
    (void)pid; (void)base; (void)weather_fix;
}
uint64_t fg_runtime_cave_va(uint32_t pid, uint64_t base) {
    (void)pid; (void)base; return 0ull;
}
int xom_install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already,
                           uint32_t output_res, int is_pro, uint32_t refresh_hz,
                           uint64_t *out_data_va) {
    (void)pid; (void)base; (void)frozen; (void)already;
    (void)output_res; (void)is_pro; (void)refresh_hz;
    if (out_data_va) *out_data_va = 0ull;
    return 0;
}
int xom_hook_fg_upscalers(uint32_t pid, uint64_t base) { (void)pid; (void)base; return 0; }
int xom_fg_watchdog(uint32_t pid, uint64_t base, int *out_hz120) {
    (void)pid; (void)base; if (out_hz120) *out_hz120 = 0; return 0;
}
int xom_unhook_fg_runtime(uint32_t pid, uint64_t base) { (void)pid; (void)base; return 0; }
uint64_t xom_fg_active_data_va(void) { return 0ull; }
void heap_reset_op_state(void) {}
int verify_main_pool(uint32_t pid, uint64_t base, const char *tag) {
    (void)pid; (void)base; (void)tag; return 0;
}
int write_main_pool(uint32_t pid, uint64_t base, uint64_t pool_new, const char *tag) {
    (void)pid; (void)base; (void)pool_new; (void)tag; return 0;
}
int apply_highres_heap(uint32_t pid, uint64_t base, uint32_t heap_pages, uint32_t fg_enabled) {
    (void)pid; (void)base; (void)heap_pages; (void)fg_enabled; return 0;
}
int apply_base_highres_heap(uint32_t pid, uint64_t base, uint32_t base_highres,
                            uint32_t res_pct, uint32_t fg_enabled) {
    (void)pid; (void)base; (void)base_highres; (void)res_pct; (void)fg_enabled; return 0;
}
int apply_weather_classic_fix(uint32_t pid, uint64_t base, int enable, int *already) {
    (void)pid; (void)base; (void)enable; (void)already; return 0;
}
#endif

#define MAX_SKIPPED 64u

static int is_skipped_pid(const uint32_t *skipped, unsigned n, uint32_t pid) {
    unsigned i;
    for (i = 0; i < n; i++)
        if (skipped[i] == pid)
            return 1;
    return 0;
}

static void prune_skipped_pids(uint32_t *skipped, unsigned *n,
                               const struct eboot_proc *procs, unsigned proc_n) {
    unsigned i, j, keep = 0;
    for (i = 0; i < *n; i++) {
        int alive = 0;
        for (j = 0; j < proc_n; j++) {
            if (procs[j].pid == skipped[i]) {
                alive = 1;
                break;
            }
        }
        if (alive)
            skipped[keep++] = skipped[i];
    }
    *n = keep;
}

static void add_skipped_pid(uint32_t *skipped, unsigned *n, uint32_t pid) {
    if (is_skipped_pid(skipped, *n, pid))
        return;
    if (*n >= MAX_SKIPPED) {
        memmove(skipped, skipped + 1, (MAX_SKIPPED - 1u) * sizeof(uint32_t));
        *n = MAX_SKIPPED - 1u;
    }
    skipped[(*n)++] = pid;
}

static int is_wanted_title(const char *tid) {
    size_t i;
    for (i = 0; i < sizeof(WANT_TITLE_IDS) / sizeof(WANT_TITLE_IDS[0]); i++)
        if (!strcmp(tid, WANT_TITLE_IDS[i]))
            return 1;
    return 0;
}

#ifndef HOST_TEST
/* Is this the game, still running? A new ViceTuner asks it about the number that the one before wrote down (fg_guard.h). */
static int game_alive(uint32_t pid) {
    struct eboot_proc p[MAX_EBOOTS];
    unsigned n = 0, i;
    if (list_eboot_procs(p, &n))
        return 0;
    for (i = 0; i < n; i++)
        if (p[i].pid == pid && is_wanted_title(p[i].titleid))
            return 1;
    return 0;
}
#endif

static int finish(int code) {
    logmsg("INFO", "exit code %d", code);
    ps5_sys_cleanup();
    return code;
}

struct patch_bundle {
    struct patch_site fps[2];
    struct patch_site timestep;
    struct patch_site timestep2;
    struct patch_site taa2u;
    struct patch_site pssr;
    struct patch_site hz[9];
    struct patch_site out[3];
    struct patch_site pro_rt_half[4];
    struct patch_site close_fix;
    struct patch_site pro_taa2u;
    struct patch_site low_shadows;
    struct patch_site low_shadows2;
    struct patch_site rt_shadows[2];
    struct patch_site low_reflections;
    struct patch_site low_vol[2];
    struct patch_site lod_scale;
    struct patch_site low_bvh;
};

static int is_site_patched(uint32_t pid, uint64_t base, const struct patch_site *s) {
    uint8_t cur[24];
    if (proc_read(pid, base + s->rva, cur, s->len))
        return 0;
    return !memcmp(cur, s->patch, s->len);
}

/* Verify ALL sites in a group (which may have overlapping 64-byte contexts)
 * before writing ANY of them. Returns 1 if all sites were applied or already
 * patched, 0 on mismatch or write failure. */
static int apply_site_group(uint32_t pid, uint64_t base,
                            const struct patch_site *sites, unsigned n,
                            const char *group_name, int *all_already) {
    unsigned i, j;
    int all_alr = 1;
    int alr[12];
    uint8_t orig[12][24];

    if (n > 12u)
        return 0;

    for (i = 0; i < n; i++) {
        alr[i] = is_site_patched(pid, base, &sites[i]);
        if (!alr[i]) {
            all_alr = 0;
            /* Always validate every unpatched site independently (P-01). */
            if (verify_site(pid, base, &sites[i]) != 1) {
                logmsg("WARN", "%s context mismatch (%s)", group_name, sites[i].name);
                return 0;
            }
            if (proc_read(pid, base + sites[i].rva, orig[i], sites[i].len)) {
                logmsg("WARN", "%s pre-read failed (%s)", group_name, sites[i].name);
                return 0;
            }
        }
    }
    if (all_alr) {
        for (i = 0; i < n; i++)
            logmsg("OK", "%s already patched at 0x%llx", sites[i].name,
                   (unsigned long long)(base + sites[i].rva));
        *all_already = 1;
        return 1;
    }
    for (i = 0; i < n; i++) {
        int dummy = 0;
        if (alr[i])
            continue;
        if (apply_site(pid, base, &sites[i], &dummy)) {
            int rb_fail = 0;
            logmsg("WARN", "%s write failed (%s); rolling back group", group_name, sites[i].name);
            for (j = 0; j <= i; j++) {
                uint8_t rb_cur[24];
                if (alr[j])
                    continue;
                if (proc_write(pid, base + sites[j].rva, orig[j], sites[j].len) ||
                    proc_read(pid, base + sites[j].rva, rb_cur, sites[j].len) ||
                    memcmp(rb_cur, orig[j], sites[j].len) != 0) {
                    logmsg("ERROR", "%s rollback failed for %s at 0x%llx",
                           group_name, sites[j].name, (unsigned long long)(base + sites[j].rva));
                    rb_fail = 1;
                }
            }
            if (!rb_fail)
                logmsg("INFO", "%s rollback verified (%u site(s) restored)", group_name, i + 1u);
            return 0;
        }
    }
    *all_already = 0;
    return 1;
}

static void apply_optional_site(uint32_t pid, uint64_t base,
                                struct patch_site *s, int *already) {
    int vr = verify_site(pid, base, s);
    if (vr == 0 && aob_relocate_site(pid, base, s))
        vr = 1;
    if (vr == 1) {
        if (apply_site(pid, base, s, already))
            logmsg("WARN", "%s write failed", s->name);
    } else {
        logmsg("WARN", "%s context mismatch", s->name);
    }
}

static void format_opt_flags(char *buf, size_t sz, int hz_active, int fg_active) {
    size_t len = 0;
    buf[0] = '\0';
    if (hz_active < 0) {
        if (g_cfg.refresh_hz == REFRESH_HZ_AUTO)
            len += (size_t)snprintf(buf + len, sz - len, ", 120Hz Auto");
        else if (g_cfg.refresh_hz == REFRESH_HZ_120)
            len += (size_t)snprintf(buf + len, sz - len, ", 120Hz");
    } else if (hz_active == 1) {
        len += (size_t)snprintf(buf + len, sz - len, ", 120Hz");
    } else if (g_cfg.refresh_hz != REFRESH_HZ_60) {
        len += (size_t)snprintf(buf + len, sz - len, ", 60Hz");
    }
    if (g_cfg.output_res == 1440 || g_cfg.output_res == 1080)
        len += (size_t)snprintf(buf + len, sz - len, ", Out %up", g_cfg.output_res);
    if (g_cfg.pro_rt_half)
        len += (size_t)snprintf(buf + len, sz - len, ", Pro RT Half");
    if (g_cfg.pro_taa2u)
        len += (size_t)snprintf(buf + len, sz - len, ", TAA2U");
    if (g_cfg.low_shadows)
        len += (size_t)snprintf(buf + len, sz - len, ", LowShad%u", g_cfg.low_shadows);
    if (g_cfg.low_reflections)
        len += (size_t)snprintf(buf + len, sz - len, ", LowRefl");
    if (g_cfg.low_volumetric)
        len += (size_t)snprintf(buf + len, sz - len, ", LowVol");
    if (g_cfg.lod_scale)
        len += (size_t)snprintf(buf + len, sz - len, ", LOD %u%%", g_cfg.lod_scale);
    if (g_cfg.low_bvh)
        len += (size_t)snprintf(buf + len, sz - len, ", LowBVH");
    if (g_cfg.base_highres)
        len += (size_t)snprintf(buf + len, sz - len, ", BaseHR");
    if (fg_active)
        len += (size_t)snprintf(buf + len, sz - len, ", FrameGen");
    else if (g_cfg.lfc && hz_active == 1)
        len += (size_t)snprintf(buf + len, sz - len, ", VRR-LFC");
    if (g_cfg.close_fix && vt_profile_get()->close_fix_rva)
        len += (size_t)snprintf(buf + len, sz - len, ", CloseFix");
    if (g_cfg.weather_fix)
        len += (size_t)snprintf(buf + len, sz - len, ", WeatherFix");
}

/* Transient heap pages needed for a w x h internal resolution at 4K output, from two
 * measured peaks (883 MB @ 2572x1447, 1066 MB @ 2752x1548) plus a safety margin. */
static uint32_t heap_pages_for(uint32_t w, uint32_t h) {
    double mb = 340.8 * ((double)w * (double)h / 1e6) - 385.5 + HEAP_MARGIN_MB;
    if (mb <= 0.0)
        return 0u;
    uint32_t pages = (uint32_t)(mb * 16.0) + 1u; /* 16 pages of 64 KB per MB */
    return pages;
}

/* Pick the render scale: closest to res_pct with width and height divisible by 4 (so both
 * full-res and half-res buffers are always even, avoiding RGB speckles on RT reflection edges).
 * With pro_highres, also size the heap and step down until it fits in HEAP_PAGES_MAX. */
static void compute_resolution(void) {
    uint32_t ow = 3840u, oh = 2160u;
    int h0, d, k, step_down = 0;

    g_scale = 0.0f;
    g_res_w = g_res_h = 0;
    g_heap_pages = 0;
    if (g_cfg.res_pct == 0)
        return;
    if (g_cfg.output_res == 1440) { ow = 2560u; oh = 1440u; }
    if (g_cfg.output_res == 1080) { ow = 1920u; oh = 1080u; }

    h0 = (int)(oh * g_cfg.res_pct / 100u) & ~3;
    for (;;) {
        /* search 0,+4,-4,+8,-8.. around the target; only downward once stepping down */
        for (k = 0; k <= 40; k++) {
            int h;
            d = step_down ? -4 * k : (k ? (((k + 1) / 2) * 4 * ((k & 1) ? 1 : -1)) : 0);
            h = h0 + d;
            volatile float s, fw, fh;
            uint32_t w2, h2;
            if (h < 64)
                continue;
            s = ((float)h + 0.125f) / (float)oh;
            fw = (float)ow * s; /* same single-precision math as the game */
            fh = (float)oh * s;
            w2 = (uint32_t)fw;
            h2 = (uint32_t)fh;
            if ((w2 & 3u) || h2 != (uint32_t)h)
                continue;
            /* When output_res=1080 is used on a 4K display, GTA VI may still scale from
             * 3840x2160 internally — require mod-4 at 4K too to prevent RT fireflies. */
            if (g_cfg.output_res == 1080 &&
                (((uint32_t)(3840.0f * s) & 3u) || ((uint32_t)(2160.0f * s) & 3u)))
                continue;
            g_scale = s;
            g_res_w = w2;
            g_res_h = h2;
            break;
        }
        if (!g_scale) {
            uint32_t fb_h = (uint32_t)((oh * g_cfg.res_pct / 100u) & ~3u);
            if (fb_h < 64u) fb_h = 64u;
            logmsg("WARN", "no exact mod-4 resolution near res_pct=%u; using aligned fallback", g_cfg.res_pct);
            g_scale = ((float)fb_h + 0.125f) / (float)oh;
            g_res_w = ((uint32_t)((float)ow * g_scale)) & ~3u;
            g_res_h = fb_h;
            g_heap_pages = 0;
            return;
        }
        if (!g_cfg.pro_highres || g_cfg.output_res != 0)
            return;
        g_heap_pages = heap_pages_for(g_res_w, g_res_h);
        if (g_heap_pages <= HEAP_PAGES_STOCK) {
            g_heap_pages = 0; /* fits the stock heap */
            return;
        }
        if (g_heap_pages <= HEAP_PAGES_MAX)
            return;
        logmsg("INFO", "%ux%u needs %u heap pages (max 0x%x); stepping down",
               g_res_w, g_res_h, g_heap_pages, HEAP_PAGES_MAX);
        h0 = (int)g_res_h - 4;
        step_down = 1;
        g_scale = 0.0f;
    }
}

static void patch_taa2u_disp32(struct patch_site *s) {
    uint32_t disp = (uint32_t)(vt_profile_get()->vt_drs_scale_rva - (s->rva + 9u));
    put32le(s->patch + 5, disp);
}

static void patch_pssr_disp32(struct patch_site *s) {
    uint32_t disp = (uint32_t)(vt_profile_get()->vt_drs_scale_rva - (s->rva + 8u));
    put32le(s->patch + 4, disp);
}

static void build_patches(struct patch_bundle *b) {
    const struct vt_build_profile *prof = vt_profile_get();
    memset(b, 0, sizeof(*b));
    compute_resolution();

    /* FPS cap writers:
     *   Site 1 (6B): mov eax, <fps>; nop          -> b8 <imm32> 90
     *   Site 2 (7B): mov eax, <fps>; xchg ax, ax  -> b8 <imm32> 66 90 */
    b->fps[0].name = "fps_writer1";
    b->fps[0].rva = prof->site1_rva;
    b->fps[0].len = SITE1_LEN;
    b->fps[0].ctx = SITE1_CTX;
    b->fps[0].patch[0] = 0xb8;
    put32le(b->fps[0].patch + 1, g_cfg.fps);
    b->fps[0].patch[5] = 0x90;

    b->fps[1].name = "fps_writer2";
    b->fps[1].rva = prof->site2_rva;
    b->fps[1].len = SITE2_LEN;
    b->fps[1].ctx = SITE2_CTX;
    b->fps[1].patch[0] = 0xb8;
    put32le(b->fps[1].patch + 1, g_cfg.fps);
    b->fps[1].patch[5] = 0x66;
    b->fps[1].patch[6] = 0x90;

    /* fwTimer floor patches (prevents game speed-up above 30 FPS): */
    b->timestep.name = "fwtimer_floor";
    b->timestep.rva = prof->timestep_rva;
    b->timestep.len = TIMESTEP_LEN;
    b->timestep.ctx = TIMESTEP_CTX;
    b->timestep.patch[0] = 0xb8;
    put32le(b->timestep.patch + 1, 3000u);
    b->timestep.patch[5] = 0x90;

    b->timestep2.name = "fwtimer_floor2";
    b->timestep2.rva = prof->timestep2_rva;
    b->timestep2.len = TIMESTEP2_LEN;
    b->timestep2.ctx = TIMESTEP2_CTX;
    memset(b->timestep2.patch, 0x90, TIMESTEP2_LEN);

    /* TAA2U::Update() 18-byte replacement (PS5 Fat/Slim): */
    b->taa2u.name = "taa2u_scale";
    b->taa2u.rva = prof->taa2u_rva;
    b->taa2u.len = TAA2U_LEN;
    b->taa2u.ctx = TAA2U_CTX;
    if (g_cfg.res_pct > 0) {
        static const uint8_t taa_hdr[5]  = { 0xc4,0xe2,0x79,0x18,0x05 };
        static const uint8_t taa_tail[9] = { 0xc5,0xf8,0x13,0x87,0x90,0x00,0x00,0x00,0xc3 };
        memcpy(b->taa2u.patch, taa_hdr, sizeof(taa_hdr));
        patch_taa2u_disp32(&b->taa2u);
        memcpy(b->taa2u.patch + 9, taa_tail, sizeof(taa_tail));
    }

    /* PSSR::GetRenderDimensions() 11-byte override (PS5 Pro): */
    b->pssr.name = "pssr_scale";
    b->pssr.rva = prof->pssr_rva;
    b->pssr.len = PSSR_LEN;
    b->pssr.ctx = PSSR_CTX;
    if (g_cfg.res_pct > 0) {
        static const uint8_t pssr_hdr[4]  = { 0xc5,0xfa,0x10,0x05 };
        static const uint8_t pssr_tail[3] = { 0xeb,0x38,0x90 };
        memcpy(b->pssr.patch, pssr_hdr, sizeof(pssr_hdr));
        patch_pssr_disp32(&b->pssr);
        memcpy(b->pssr.patch + 8, pssr_tail, sizeof(pssr_tail));
    }

    /* 120 Hz flip-rate constants */
    b->hz[0].name = "hz1_div"; b->hz[0].rva = prof->hz1_a_rva; b->hz[0].len = 1; b->hz[0].ctx = HZ1_A_CTX; b->hz[0].patch[0] = 0x78;
    b->hz[1].name = "hz1_cmp"; b->hz[1].rva = prof->hz1_b_rva; b->hz[1].len = 1; b->hz[1].ctx = HZ1_B_CTX; b->hz[1].patch[0] = 0x79;
    b->hz[2].name = "hz2_div"; b->hz[2].rva = prof->hz2_a_rva; b->hz[2].len = 1; b->hz[2].ctx = HZ2_A_CTX; b->hz[2].patch[0] = 0x78;
    b->hz[3].name = "hz2_cmp"; b->hz[3].rva = prof->hz2_b_rva; b->hz[3].len = 1; b->hz[3].ctx = HZ2_B_CTX; b->hz[3].patch[0] = 0x79;
    b->hz[4].name = "hz3_div"; b->hz[4].rva = prof->hz3_a_rva; b->hz[4].len = 1; b->hz[4].ctx = HZ3_A_CTX; b->hz[4].patch[0] = 0x78;
    b->hz[5].name = "hz3_cmp"; b->hz[5].rva = prof->hz3_b_rva; b->hz[5].len = 1; b->hz[5].ctx = HZ3_B_CTX; b->hz[5].patch[0] = 0x79;
    b->hz[6].name = "hz1_max"; b->hz[6].rva = prof->hz1_c_rva; b->hz[6].len = 1; b->hz[6].ctx = HZ1_C_CTX; b->hz[6].patch[0] = 0x02;
    b->hz[7].name = "hz2_max"; b->hz[7].rva = prof->hz2_c_rva; b->hz[7].len = 1; b->hz[7].ctx = HZ2_C_CTX; b->hz[7].patch[0] = 0x02;
    b->hz[8].name = "hz3_max"; b->hz[8].rva = prof->hz3_c_rva; b->hz[8].len = 1; b->hz[8].ctx = HZ3_C_CTX; b->hz[8].patch[0] = 0x02;

    /* Swapchain output width/height overrides in CSettingsManager::ApplySettings: */
    if (g_cfg.output_res == 1440 || g_cfg.output_res == 1080) {
        uint32_t out_w = (g_cfg.output_res == 1440) ? 2560u : 1920u;
        uint32_t out_h = g_cfg.output_res;

        b->out[0].name = "out_width";
        b->out[0].rva = prof->out_w_rva;
        b->out[0].len = OUT_LEN;
        b->out[0].ctx = OUT_W_CTX;
        b->out[0].patch[0] = 0xb8; /* mov eax, out_w; nop */
        put32le(b->out[0].patch + 1, out_w);
        b->out[0].patch[5] = 0x90;

        b->out[1].name = "out_height1";
        b->out[1].rva = prof->out_h1_rva;
        b->out[1].len = OUT_LEN;
        b->out[1].ctx = OUT_H1_CTX;
        b->out[1].patch[0] = 0xb8; /* mov eax, out_h; nop */
        put32le(b->out[1].patch + 1, out_h);
        b->out[1].patch[5] = 0x90;

        b->out[2].name = "out_height2";
        b->out[2].rva = prof->out_h2_rva;
        b->out[2].len = OUT_LEN;
        b->out[2].ctx = OUT_H2_CTX;
        b->out[2].patch[0] = 0xb9; /* mov ecx, out_h; nop */
        put32le(b->out[2].patch + 1, out_h);
        b->out[2].patch[5] = 0x90;
    }

    /* PS5 Pro GlobalIlluminationQuality (0xc6c) -> Tier 0 across all 4 readers: */
    b->pro_rt_half[0].name = "pro_rt_half1";
    b->pro_rt_half[0].rva = prof->pro_rt_half_rva[0];
    b->pro_rt_half[0].len = PRO_RT_HALF_LEN;
    b->pro_rt_half[0].ctx = PRO_RT_HALF_CTX;
    b->pro_rt_half[0].patch[0] = 0x31; /* xor ecx, ecx; nop */
    b->pro_rt_half[0].patch[1] = 0xc9;
    b->pro_rt_half[0].patch[2] = 0x90;

    b->pro_rt_half[1].name = "pro_rt_half2";
    b->pro_rt_half[1].rva = prof->pro_rt_half_rva[1];
    b->pro_rt_half[1].len = PRO_RT_HALF2_LEN;
    b->pro_rt_half[1].ctx = PRO_RT_HALF2_CTX;
    b->pro_rt_half[1].patch[0] = 0x45; /* xor r15d, r15d; nop */
    b->pro_rt_half[1].patch[1] = 0x31;
    b->pro_rt_half[1].patch[2] = 0xff;
    b->pro_rt_half[1].patch[3] = 0x90;

    b->pro_rt_half[2].name = "pro_rt_half3";
    b->pro_rt_half[2].rva = prof->pro_rt_half_rva[2];
    b->pro_rt_half[2].len = PRO_RT_HALF3_LEN;
    b->pro_rt_half[2].ctx = PRO_RT_HALF3_CTX;
    b->pro_rt_half[2].patch[0] = 0x31; /* xor edi, edi; nop*4 */
    b->pro_rt_half[2].patch[1] = 0xff;
    memset(b->pro_rt_half[2].patch + 2, 0x90, 4);

    b->pro_rt_half[3].name = "pro_rt_half4";
    b->pro_rt_half[3].rva = prof->pro_rt_half_rva[3];
    b->pro_rt_half[3].len = PRO_RT_HALF4_LEN;
    b->pro_rt_half[3].ctx = PRO_RT_HALF4_CTX;
    b->pro_rt_half[3].patch[0] = 0x31; /* xor edi, edi; nop*4 */
    b->pro_rt_half[3].patch[1] = 0xff;
    memset(b->pro_rt_half[3].patch + 2, 0x90, 4);

    /* Close-game CE-108255-1 fix (opt-in for 01.000-01.002; 0 on 01.003+):
     * 0x65742c0 (7B): lea rbx, [rbp-0x1ac] -> xor ebx, ebx; jmp 0x6574710 */
    b->close_fix.name = "close_fix";
    b->close_fix.rva = prof->close_fix_rva;
    b->close_fix.len = CLOSE_FIX_LEN;
    b->close_fix.ctx = CLOSE_FIX_CTX;
    b->close_fix.patch[0] = 0x31;
    b->close_fix.patch[1] = 0xdb;
    b->close_fix.patch[2] = 0xe9;
    b->close_fix.patch[3] = 0x49;
    b->close_fix.patch[4] = 0x04;
    b->close_fix.patch[5] = 0x00;
    b->close_fix.patch[6] = 0x00;

    /* PS5 Pro PSSR -> TAA2U switch: */
    b->pro_taa2u.name = "pro_taa2u";
    b->pro_taa2u.rva = prof->pro_taa2u_rva;
    b->pro_taa2u.len = PRO_TAA2U_LEN;
    b->pro_taa2u.ctx = PRO_TAA2U_CTX;
    b->pro_taa2u.patch[0] = 0x90;
    b->pro_taa2u.patch[1] = 0x90;
    b->pro_taa2u.patch[2] = 0x90;

    /* Low Shadow Map tier: */
    b->low_shadows.name = "low_shadows";
    b->low_shadows.rva = prof->low_shadows_rva;
    b->low_shadows.len = LOW_SHADOWS_LEN;
    b->low_shadows.ctx = LOW_SHADOWS_CTX;
    b->low_shadows.patch[0] = 0xb8;
    put32le(b->low_shadows.patch + 1, 1u);
    b->low_shadows.patch[5] = 0x90;

    /* Fast Soft Shadows for low_shadows>=2: */
    b->low_shadows2.name = "low_shadows2";
    b->low_shadows2.rva = prof->low_shadows2_rva;
    b->low_shadows2.len = LOW_SHADOWS2_LEN;
    b->low_shadows2.ctx = LOW_SHADOWS2_CTX;
    b->low_shadows2.patch[0] = 0x31;
    b->low_shadows2.patch[1] = 0xc0;
    memset(b->low_shadows2.patch + 2, 0x90, 4);

    /* Disable RT Shadows for low_shadows>=3: */
    b->rt_shadows[0].name = "rt_dyn_shadows";
    b->rt_shadows[0].rva = prof->rt_dyn_shadows_rva;
    b->rt_shadows[0].len = RT_SHADOWS_LEN;
    b->rt_shadows[0].ctx = RT_DYN_SHADOWS_CTX;
    b->rt_shadows[0].patch[0] = 0xb1;
    b->rt_shadows[0].patch[1] = 0x00;
    memset(b->rt_shadows[0].patch + 2, 0x90, 4);

    b->rt_shadows[1].name = "rt_lod_shadows";
    b->rt_shadows[1].rva = prof->rt_lod_shadows_rva;
    b->rt_shadows[1].len = RT_SHADOWS_LEN;
    b->rt_shadows[1].ctx = RT_LOD_SHADOWS_CTX;
    b->rt_shadows[1].patch[0] = 0xb1;
    b->rt_shadows[1].patch[1] = 0x00;
    memset(b->rt_shadows[1].patch + 2, 0x90, 4);

    /* ReflectionQuality map 256 -> 128: */
    b->low_reflections.name = "low_reflections";
    b->low_reflections.rva = prof->low_reflections_rva;
    b->low_reflections.len = LOW_REFLECTIONS_LEN;
    b->low_reflections.ctx = LOW_REFLECTIONS_CTX;
    b->low_reflections.patch[0] = 0x39;
    b->low_reflections.patch[1] = 0xc0;
    memset(b->low_reflections.patch + 2, 0x90, 5);

    /* True Volumetrics -> Tier 0: */
    b->low_vol[0].name = "low_vol_raymarch";
    b->low_vol[0].rva = prof->low_vol1_rva;
    b->low_vol[0].len = LOW_VOL_LEN;
    b->low_vol[0].ctx = LOW_VOL1_CTX;
    b->low_vol[0].patch[0] = 0x31;
    b->low_vol[0].patch[1] = 0xc0;
    memset(b->low_vol[0].patch + 2, 0x90, 4);

    b->low_vol[1].name = "low_vol_lighting";
    b->low_vol[1].rva = prof->low_vol2_rva;
    b->low_vol[1].len = LOW_VOL_LEN;
    b->low_vol[1].ctx = LOW_VOL2_CTX;
    b->low_vol[1].patch[0] = 0x31;
    b->low_vol[1].patch[1] = 0xc0;
    memset(b->low_vol[1].patch + 2, 0x90, 4);

    /* LodScale 16-byte load+store: */
    b->lod_scale.name = "lod_scale";
    b->lod_scale.rva = prof->lod_scale_rva;
    b->lod_scale.len = LOD_SCALE_LEN;
    b->lod_scale.ctx = LOD_SCALE_CTX;
    if (g_cfg.lod_scale > 0) {
        static const uint8_t tail[11] = {
            0xc5,0xf9,0x6e,0xc0,             /* vmovd xmm0, eax           */
            0x89,0x05,0xb2,0x29,0x82,0x09,   /* mov [rip+disp32], eax     */
            0x90                             /* nop                       */
        };
        float lod_f = (float)g_cfg.lod_scale / 100.0f;
        b->lod_scale.patch[0] = 0xb8;
        put32le(b->lod_scale.patch + 1, float_bits(lod_f));
        memcpy(b->lod_scale.patch + 5, tail, sizeof(tail));
    }

    /* BvhQuality -> Tier 0: */
    b->low_bvh.name = "low_bvh";
    b->low_bvh.rva = prof->low_bvh_rva;
    b->low_bvh.len = LOW_BVH_LEN;
    b->low_bvh.ctx = LOW_BVH_CTX;
    b->low_bvh.patch[0] = 0x31;
    b->low_bvh.patch[1] = 0xc0;
    memset(b->low_bvh.patch + 2, 0x90, 4);

}

static uint32_t g_active_pid = 0;
static uint64_t g_active_base = 0;
static int      g_xom_mode = 0;
static int      g_xom_fg_active = 0;
static int      g_xom_fg_pending = 0;
static int      g_xom_fg_manual = 0;
static int      g_xom_hz120 = 0;
static char     g_active_titleid[16] = "";

uint32_t vt_bridge_fps_now(void);
static void sync_from_vt_config(const struct vt_config *c) {
    g_cfg = *c;
    if (g_xom_mode && !g_xom_fg_active) {
        g_cfg.fps = vt_bridge_fps_now();    /* a clean divisor of the screen (fix #135), and more than 30 only with its mark */
        g_cfg.fg = 0u;
    } else if (g_cfg.fg == 1u &&
               (g_cfg.refresh_hz == REFRESH_HZ_60 || (g_xom_fg_active && !g_xom_hz120)) &&
               g_cfg.fps > 30u) {
        logmsg("INFO", "fg=1 on 60 Hz output: clamping base fps %u -> 30 for 30->60 FrameGen",
               g_cfg.fps);
        g_cfg.fps = 30u;
    } else if (g_xom_mode && !g_cfg.fg) {
        g_cfg.fps = vt_bridge_fps_now();
    }
}

#ifndef HOST_TEST
static int g_lfc_ready = 0;      /* VRR LFC may go into the running game (see start_lfc) */

/* VRR LFC (lfc=1) holds the flip rate only in sessions where FrameGen runtime
 * is NOT installed (both share the libc.prx executable tail & VideoOut GOT slots,
 * so injecting LFC live when FG is paused would overwrite live FG code). */
static int lfc_wanted(uint32_t pid, uint64_t base) {
    return g_cfg.lfc && !fg_runtime_cave_va(pid, base);
}

/* Puts VRR LFC into the state the settings ask for: at the start of a session, and
 * whenever fg / lfc are switched in the Web UI while the game runs (the bridge has
 * already paused or resumed FrameGen). Returns 1 when it is on. */
static int apply_lfc(uint32_t pid, uint64_t base) {
    if (!g_lfc_ready)
        return 0;
    if (vt_bridge_pause120_active()) {
        if (!lfc_wanted(pid, base))
            lfc_runtime_stop(pid, base);
        return 0;
    }
    if (lfc_wanted(pid, base))
        return lfc_runtime_start(pid, base);
    lfc_runtime_stop(pid, base);
    return 0;
}

/* VRR LFC needs no boot-time patch: it can go in once the game runs in 120 Hz mode. */
static void start_lfc(uint32_t pid, uint64_t base, int hz_active, int already_open) {
    unsigned long until = elapsed_ms() + LFC_INSTALL_DELAY_S * 1000u;

    if (!hz_active) {
        if (lfc_wanted(pid, base))
            logmsg("WARN", "lfc ignored: it needs the 120 Hz output mode (refresh_hz=auto on a 120 Hz display)");
        return;
    }
    /* On a fresh boot, let other payloads write their .text caves first so the
     * cave scan sees them. */
    while (!already_open && elapsed_ms() < until && kill((pid_t)pid, 0) == 0) {
        vt_bridge_poll(50);
        usleep(EARLY_POLL_USEC);
    }
    if (kill((pid_t)pid, 0) != 0)
        return;
    g_lfc_ready = 1;
    if (apply_lfc(pid, base))
        wait_and_dump_lfc_runtime(pid, base);
}

static void on_vt_cfg_change(const struct vt_config *c, int live_only) {
    sync_from_vt_config(c);
    if (live_only && g_active_pid && g_active_base) {
        if (g_xom_mode) {
            if (g_xom_fg_active) {
                update_live_globals(g_active_pid, g_active_base);
                trigger_fliprate_recalc(g_active_pid, g_active_base);
                logmsg("INFO", "vt: applied live XOM-FG config (fg=%u, mode=%u, fps=%u, lod=%u%%)",
                       g_cfg.fg, g_cfg.fg_mode, g_cfg.fps,
                       g_cfg.lod_scale ? g_cfg.lod_scale : 100u);
            } else {
                const struct vt_build_profile *prof = vt_profile_get();
                if (c && c->fg && prof->has_fg_runtime) {
                    g_cfg.fg = 1;
                    if (!g_xom_fg_pending)
                        g_xom_fg_manual = 1;    /* already armed at boot: keep waiting for the logos */
                    g_xom_fg_pending = 1;
                    logmsg("INFO", "vt: XOM-FG requested live from Web UI; scheduling immediate injection");
                } else {
                    g_xom_fg_pending = 0;   /* switched off before the automatic injection */
                    g_xom_fg_manual = 0;
                    logmsg("INFO", "vt: applied live XOM data-only config (fps=%u, lod=%u%%)",
                           g_cfg.fps, g_cfg.lod_scale ? g_cfg.lod_scale : 100u);
                }
            }
            return;
        }
        int paused120 = vt_bridge_pause120_active();
        apply_lfc(g_active_pid, g_active_base);
        update_live_globals(g_active_pid, g_active_base);
        if (!paused120)
            trigger_fliprate_recalc(g_active_pid, g_active_base);
        apply_weather_classic_fix(g_active_pid, g_active_base, g_cfg.weather_fix ? 1 : 0, NULL);
        logmsg("INFO", "vt: applied live config (fps=%u, weather_fix=%u%s)",
               g_cfg.fps, g_cfg.weather_fix,
               paused120 ? ", pause120 active" : "");
    }
}

typedef int (*fn_cpu_temp_t)(int *temp);
typedef int (*fn_soc_temp_t)(int sensor, int *temp);
typedef int (*fn_is_trinity_t)(void);
typedef int (*fn_hw_model_t)(char *buf);

extern int sceRegMgrGetInt(uint32_t key, int *val);

static fn_cpu_temp_t   g_fn_cpu_temp      = NULL;
static fn_soc_temp_t   g_fn_soc_temp      = NULL;
static fn_is_trinity_t g_fn_has_trinity   = NULL;
static fn_is_trinity_t g_fn_is_trinity    = NULL;
static fn_hw_model_t   g_fn_hw_model      = NULL;
static int             g_sys_syms_init    = 0;

static void init_ps5_sys_syms(void) {
    if (g_sys_syms_init) return;
    pid_t me = getpid();
    uint32_t kh = 0;
    if (kernel_dynlib_handle(me, "libkernel_sys.sprx", &kh) != 0 &&
        kernel_dynlib_handle(me, "libkernel.sprx", &kh) != 0)
        return;
    g_fn_cpu_temp    = (fn_cpu_temp_t)(uintptr_t)kernel_dynlib_dlsym(me, kh, "sceKernelGetCpuTemperature");
    g_fn_soc_temp    = (fn_soc_temp_t)(uintptr_t)kernel_dynlib_dlsym(me, kh, "sceKernelGetSocSensorTemperature");
    g_fn_has_trinity = (fn_is_trinity_t)(uintptr_t)kernel_dynlib_dlsym(me, kh, "sceKernelHasTrinityMode");
    g_fn_is_trinity  = (fn_is_trinity_t)(uintptr_t)kernel_dynlib_dlsym(me, kh, "sceKernelIsTrinityMode");
    g_fn_hw_model    = (fn_hw_model_t)(uintptr_t)kernel_dynlib_dlsym(me, kh, "sceKernelGetHwModelName");
    g_sys_syms_init  = 1;
}

static void read_ps5_vrr(int *vrr_on, uint16_t *min_hz, uint16_t *max_hz) {
    static int s_last_on = -2;
    int vrr_reg = -1;
    int rc = sceRegMgrGetInt(0x0a290000u /* SCE_REGMGR_ENT_KEY_VIDEOOUT_VRR */, &vrr_reg);

    if (rc == 0 && (vrr_reg == 0 || vrr_reg == 1 || vrr_reg == 2)) {
        /* Verified on PS5 FW 13.60: 0x0a290000 == 1 (Off), 2 (Automatic / On). */
        int on = (vrr_reg == 2) ? 1 : 0;
        *vrr_on = on;
        *min_hz = on ? 48u : 0u;
        *max_hz = on ? 120u : 0u;
        if (on != s_last_on) {
            logmsg("INFO", "videoout: PS5 VRR %s (regmgr 0x0a290000=%d)",
                   on ? "ON" : "OFF", vrr_reg);
            s_last_on = on;
        }
        return;
    }

    if (s_last_on != -1) {
        logmsg("INFO", "videoout: regmgr VRR key unavailable (rc=0x%x val=%d)",
               (unsigned)rc, vrr_reg);
        s_last_on = -1;
    }
    *vrr_on = -1;
    *min_hz = 0;
    *max_hz = 0;
}

static void read_ps5_temps(int *cpu_c, int *soc_c) {
    int c = 0, s = 0;
    init_ps5_sys_syms();
    if (g_fn_cpu_temp && g_fn_cpu_temp(&c) == 0 && c > 0 && c < 130)
        *cpu_c = c;
    if (g_fn_soc_temp && g_fn_soc_temp(0, &s) == 0 && s > 0 && s < 130)
        *soc_c = s;
}

#ifndef HOST_TEST
/* ---- the two threads of fg_record= (vt/fg_rec_bridge.h) ---- */
static int (*g_fn_thread)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
static int (*g_fn_detach)(pthread_t);
struct rec_go { void *(*fn)(void *); void *arg; };
/* Named like the first thread: a new ViceTuner finds this one by the name of a thread (stop_old_instance), whichever the console shows. */
static void *rec_thread(void *a) {
    const struct rec_go go = *(struct rec_go *)a;
    free(a);
    syscall(SYS_thr_set_name, -1, PROC_NAME);
    return go.fn(go.arg);
}
static int rec_spawn(void *(*fn)(void *), void *arg) {
    pthread_t t;
    struct rec_go *go = g_fn_thread ? (struct rec_go *)malloc(sizeof(*go)) : NULL;
    if (!go)
        return -1;
    go->fn = fn; go->arg = arg;
    if (g_fn_thread(&t, NULL, rec_thread, go) != 0) {
        free(go);
        return -1;
    }
    if (g_fn_detach)
        g_fn_detach(t);
    return 0;
}
static uint64_t rec_now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000ull + (uint64_t)t.tv_nsec / 1000ull;
}
static void rec_nap(uint32_t us) { usleep(us); }
/* Only its two threads. What the console says about threads, cores and clocks was never asked on it, so it is not asked (28-12-2026). */
static const struct fs_sys *rec_sys(void) {
    static struct fs_sys s;
    const pid_t me = getpid();
    uint32_t kh = 0;
    s.now_us = rec_now_us; s.nap = rec_nap; s.spawn = rec_spawn; s.pid = (uint32_t)me;
    if (kernel_dynlib_handle(me, "libkernel_sys.sprx", &kh) != 0 && kernel_dynlib_handle(me, "libkernel.sprx", &kh) != 0)
        return &s;
#define REC_FN(to, name) to = (__typeof__(to))(uintptr_t)kernel_dynlib_dlsym(me, kh, name)
    REC_FN(g_fn_thread, "pthread_create");
    REC_FN(g_fn_detach, "pthread_detach");
#undef REC_FN
    return &s;
}
#endif

static int detect_ps5_pro(void) {
    char model[32];
    uint64_t physmem = 0;
    size_t sz = sizeof(physmem);
    int pro = 0;
    init_ps5_sys_syms();

    /* 1. Hardware model string (CFI-7xxx = PS5 Pro; CFI-1xxx/2xxx = Fat/Slim). */
    memset(model, 0, sizeof(model));
    if (g_fn_hw_model && g_fn_hw_model(model) == 0 && model[0]) {
        logmsg("INFO", "console model %s", model);
        if (strncmp(model, "CFI-7", 5) == 0)
            pro = 1;
    }
    /* 2. Hardware capability check (works even for non-Pro-manifest homebrew). */
    if (!pro && g_fn_has_trinity && g_fn_has_trinity() != 0)
        pro = 1;
    /* 3. Physical RAM check (Base PS5 = 16 GB, PS5 Pro = 18 GB = 16 GDDR6 + 2 DDR5). */
    if (!pro && sysctlbyname("hw.physmem", &physmem, &sz, NULL, 0) == 0 &&
        physmem > 17716740096ull)
        pro = 1;
    /* 4. Per-process Trinity mode fallback. */
    if (!pro && g_fn_is_trinity && g_fn_is_trinity() != 0)
        pro = 1;
    return pro;
}
#endif

static int patch_gtavi_session(uint32_t pid, const char *titleid, int already_open,
                               int *frozen, struct patch_bundle *b) {
    uint64_t base = 0;
    int fps_alr = 0, already_ts = 0, already_ts2 = 0;
    int taa2u_applied = 0, taa2u_alr = 0;
    int hz_alr = 0, force120_hooked = 0, force120_alr = 0, hz_active = 0;
    int out_alr = 0, rt_half_alr = 0, close_alr = 0;
    int weather_alr = 0, pro_taa2u_alr = 0, low_shad_alr = 0, low_shad2_alr = 0, rt_shad_alr = 0;
    int low_refl_alr = 0, low_vol_alr = 0, lod_alr = 0, low_bvh_alr = 0;
    int fg_probe_hooked = 0, fg_probe_alr = 0;
    unsigned long found_ms = elapsed_ms();
    char flags[160];
    uint32_t text_prot = 0u;
    int is_xom = 0, match = 0;

    g_xom_mode = 0;
    g_xom_fg_active = 0;
    g_xom_fg_pending = 0;
    g_xom_hz120 = 0;
    fg_host_reset_session();
    logmsg("OK", "found %s pid %u%s, verifying eboot...", titleid, pid,
           already_open ? " (already open)" : "");

    /* Resolve eboot base first so we can check .text VMA protection before reading .text.
     * On FW 14.xx retail copies without kstuff, .text is hardware execute-only (XOM, prot=0x4):
     * mdbg_copyout returns 0 without copying bytes, and DMAP access triggers SYSTEM_XO_VIOLATION. */
    {
        unsigned tries;
        for (tries = 1; tries <= RESOLVE_TRIES; tries++) {
            if (!eboot_base(pid, &base) && base != 0ull)
                break;
            usleep(RESOLVE_USEC);
        }
    }
    if (!base) {
        notify("could not read the game (%s), so nothing was changed.", titleid);
        return EXIT_NO_TARGET;
    }

#ifndef HOST_TEST
    /* Early Base PS5 DirectMemory reserve (< 5 ms after launch, BEFORE verify_eboot & rtld):
     * Verify exact 48-byte Base PS5 .rodata heap table signature at 0x09cc4630..0x09cc465f
     * (12800 / 1198 / 2718 / 475 MiB — no rtld relocation needed!) and shrink Heap #3
     * (0x09cc4658) from 475 MiB -> 411 MiB before RAGE allocates its heaps: 64 MiB for the generated frames. With
     * fg_copy= saved as anything but 0, to 363 MiB: 48 more for the copies of motion vectors and depth (fg_copy.h).
     * Its last 256 MiB were still all zero after 30 minutes of heavy play.
     * Zero .text writes, zero SIGSTOP, zero PT_ATTACH. */
    {
        static uint32_t seen_pid;   /* a second attempt at the same game finds the table changed already: keep what is known */
        if (pid != seen_pid) {
            xom_fg_set_copy_room(0);
            vt_bridge_heap_cut(0, 0u);
        }
        seen_pid = pid;
    }
    if (!already_open && (kernel_get_fw_version() & 0xffff0000u) >= 0x14000000u && !detect_ps5_pro()) {
        const uint32_t want_copies = (uint32_t)vt_bridge_wants_copies();
        uint64_t tbl[6] = {0}, hg = 1ull, h3_new = FG_COPY_HEAP3(want_copies);
        int trc = proc_read(pid, base + 0x09cc4630u, (uint8_t *)tbl, sizeof(tbl));
        int hrc = proc_read(pid, base + 0x0e2ee5a0u, (uint8_t *)&hg, 8u);
        if (trc == 0 && hrc == 0 && hg == 0ull &&
            tbl[0] == 0x0000000320000000ull &&
            tbl[1] == 0x000000004ae00000ull &&
            tbl[3] == 0x00000000a9e00000ull &&
            tbl[5] == 0x000000001db00000ull) {
            uint64_t rb = 0ull;
            if (proc_write(pid, base + 0x09cc4658u, (const uint8_t *)&h3_new, 8u) == 0 &&
                proc_read(pid, base + 0x09cc4658u, (uint8_t *)&rb, 8u) == 0 &&
                rb == h3_new) {
                logmsg("OK", "xom_fg: early reserved %u MiB clean DirectMemory (.rodata Heap #3: 475 -> %u MiB, +%lums)",
                       475u - (unsigned)(h3_new >> 20), (unsigned)(h3_new >> 20), elapsed_ms() - found_ms);
                xom_fg_set_copy_room(want_copies != 0u);
                if (want_copies)
                    vt_bridge_heap_cut(1, pid);  /* if the game closes while loading, this may be why */
            } else {
                logmsg("WARN", "xom_fg: early .rodata Heap #3 write failed (rb=0x%llx, +%lums)",
                       (unsigned long long)rb, elapsed_ms() - found_ms);
            }
        } else {
            logmsg("INFO", "xom_fg: early .rodata check skipped (trc=%d hrc=%d hg=0x%llx t0=0x%llx t5=0x%llx +%lums)",
                   trc, hrc, (unsigned long long)hg, (unsigned long long)tbl[0],
                   (unsigned long long)tbl[5], elapsed_ms() - found_ms);
        }
    }
#endif

    /* Even on decrypted FPKG/FSELF builds, GTA VI PH[0] carries ELF PF_X without PF_R,
     * so KERN_PROC_VMMAP can report prot=0x4 even when mdbg_copyout() can read plaintext
     * .text cleanly (#129/#132). Probe via safe read-only mdbg_copyout() first (NEVER DMAP),
     * and only fall back to XOM Data-Only mode if .text is actually unreadable. */
    {
        int vma_xo = check_eboot_text_xom(pid, base, &text_prot);
        match = verify_gtavi_process(pid, b->fps, &base, vma_xo);
        if (match == 1) {
            if (vma_xo)
                logmsg("OK", "xom: .text VMA prot=0x%x is readable via mdbg (FSELF/FPKG); using Full mode",
                       text_prot);
            is_xom = 0;
        } else if (match == -2 || vma_xo) {
            logmsg("WARN", "xom: .text unreadable via mdbg (vma_prot=0x%x, match=%d); switching to safe XOM Data-Only mode",
                   text_prot, match);
            is_xom = 1;
        }
    }

    if (is_xom) {
        /* Safe XOM Data-Only path (FW 14.xx retail without kstuff):
         * NEVER read/write .text or executable PRX caves (prevents CE-118528-5 / SYSTEM_XO_VIOLATION).
         * Resume process first so rtld completes .data.rel.ro vtable relocations. */
#ifndef HOST_TEST
        if (*frozen) {
            if (kill((pid_t)pid, SIGCONT))
                logmsg("WARN", "SIGCONT to pid %u failed", pid);
            *frozen = 0;
        }
#endif
        int xm = verify_gtavi_xom_vtables(pid, base);
        if (xm != 1) {
            notify("this game version (%s) is not supported and runs unchanged.\nSupported: 01.000 to 01.002 and 01.003.001.",
                   titleid);
            logmsg("WARN", "xom: .text prot=0x%x and vtable fingerprint did not match any supported profile (rc=%d)",
                   text_prot, xm);
            return EXIT_NO_TARGET;
        }
        const struct vt_build_profile *prof = vt_profile_get();
        logmsg("OK", "GTAVI verified via XOM vtables: %s pid %u base 0x%llx (profile: %s)",
               titleid, pid, (unsigned long long)base, prof->name);
#ifndef HOST_TEST
        if (!detect_ps5_pro())      /* before the game makes its first image; with res_pct=0 it only looks */
            vt_bridge_render_start(pid, base, already_open, xom_rx_page, xom_swap_entry, xom_read_entry, xom_page_see, xom_page_is);
#endif
        if (!verify_rw_scratch_page(pid, base, prof->g_target_frametime_us_rva, 4u) ||
            !verify_rw_scratch_page(pid, base, prof->g_requested_framelock_rva, 4u) ||
            !verify_rw_scratch_page(pid, base, prof->g_min_frame_sec_rva, 8u) ||
            !verify_rw_scratch_page(pid, base, prof->g_motion_blur_rva, 4u) ||
            (prof->g_lod_scale_rva && !verify_rw_scratch_page(pid, base, prof->g_lod_scale_rva, 4u))) {
            notify("could not access game memory, so nothing was changed.");
            logmsg("WARN", "xom: target rw- globals failed VMA check; aborting safely");
            return EXIT_NO_TARGET;
        }
        g_xom_mode = 1;
        g_xom_fg_active = 0;
        g_xom_hz120 = 0;
        snprintf(g_active_titleid, sizeof(g_active_titleid), "%s", titleid);
        /* Defer PT_ATTACH / XOM-FG injection until gameplay (never interrupt boot/loading/cutscenes).
         * If game was already open when ViceTuner launched, allow immediate live injection. */
        g_xom_fg_pending = (g_cfg.fg && prof->has_fg_runtime &&
                            verify_rw_scratch_page(pid, base, prof->fg_rt_ctx_rva, 0x1000u)) ? 1 : 0;
        g_xom_fg_manual  = (g_xom_fg_pending && already_open) ? 1 : 0;

#ifndef HOST_TEST
        /* Sanitize FPS to clean integer display divisor in XOM Data-Only (fix #135). */
        sync_from_vt_config(vt_bridge_config());
#endif
        update_live_globals(pid, base);
#ifndef HOST_TEST
        g_active_pid = pid;
        g_active_base = base;
        vt_bridge_attach_ex(pid, base, 1);
        {
            uint32_t fps_lo = 0u, fps_hi = 0u;
            uint32_t hint = prof->fwtimer_sys_hint_rva ? prof->fwtimer_sys_hint_rva : prof->fwtimer_sys_rva;
            if (hint >= 0x10000u) {
                uint32_t lo = (hint - 0x10000u) & ~0xfffu;
                uint32_t sz = 0x20000u; /* covers both fwTimer & CSettingsManager + fallback scan */
                if (verify_rw_scratch_page(pid, base, lo, sz)) {
                    fps_lo = lo;
                    fps_hi = lo + sz;
                }
            }
            if (fps_hi == 0u && prof->fwtimer_sys_rva != 0u) {
                uint32_t lo = prof->fwtimer_sys_rva;
                uint32_t hi = prof->fwtimer_sys_rva + 28u;
                if (prof->settings_mgr_ptr_rva != 0u) {
                    if (prof->settings_mgr_ptr_rva < lo)
                        lo = prof->settings_mgr_ptr_rva;
                    if (prof->settings_mgr_ptr_rva + 8u > hi)
                        hi = prof->settings_mgr_ptr_rva + 8u;
                }
                if (verify_rw_scratch_page(pid, base, lo, hi - lo)) {
                    fps_lo = lo;
                    fps_hi = hi;
                } else if (verify_rw_scratch_page(pid, base, prof->fwtimer_sys_rva, 28u)) {
                    fps_lo = prof->fwtimer_sys_rva;
                    fps_hi = prof->fwtimer_sys_rva + 28u;
                }
            }
            vt_bridge_set_xom_fps_scan(fps_lo, fps_hi);
        }
        vt_bridge_set_compat(0, 0, titleid);
        vt_bridge_set_drs_bounds(0u, 0u);
#endif
        logmsg("OK", "xom: attached cleanly (%s, fg_pending=%d, target %u FPS) in %lu ms",
               prof->name, g_xom_fg_pending, g_cfg.fps, elapsed_ms() - found_ms);
        ps5_log_flush();
        return EXIT_OK;
    }

    if (match == 0) {
        notify("%s eboot bytes do not match supported build. Nothing changed.",
               titleid);
        return EXIT_NO_TARGET;
    }
    if (match < 0 || !base) {
        notify("could not read the game (%s), so nothing was changed.", titleid);
        return EXIT_NO_TARGET;
    }
    {
        uint32_t fps_rva0 = b->fps[0].rva;
        uint32_t fps_rva1 = b->fps[1].rva;
        build_patches(b);
        b->fps[0].rva = fps_rva0;
        b->fps[1].rva = fps_rva1;
    }
    const struct vt_build_profile *prof = vt_profile_get();
    logmsg("OK", "GTAVI verified: %s pid %u base 0x%llx (profile: %s)", titleid, pid,
           (unsigned long long)base, prof->name);
    if (g_cfg.skip_intro) {
        if (already_open || !*frozen)
            logmsg("INFO", "skip_intro: launch the game after ViceLua Tuner to skip the logo");
        else if (apply_skip_intro(pid, base, prof->intro_logo_rva))
            logmsg("OK", "skip_intro: Rockstar logo patch active");
        else
            logmsg("WARN", "skip_intro: logo patch unavailable for %s", prof->name);
    }
    int rw_scratch_ok = verify_rw_scratch_page(pid, base, prof->vt_tc_shm_rva, 0x1000u);

    heap_reset_op_state();
    int fg_pool_reserved = 0;
    if (prof->has_heap_patch) {
        if (g_heap_pages) {
            if (apply_highres_heap(pid, base, g_heap_pages, g_cfg.fg)) {
                fg_pool_reserved = 1;
            } else {
                uint32_t fps_rva0 = b->fps[0].rva;
                uint32_t fps_rva1 = b->fps[1].rva;
                g_cfg.res_pct = 66u;
                g_cfg.pro_highres = 0u;
                build_patches(b);
                b->fps[0].rva = fps_rva0;
                b->fps[1].rva = fps_rva1;
                notify("high-res heap not applied; using %ux%u. Start GTAVI after this payload.",
                       g_res_w, g_res_h);
            }
        } else if (g_cfg.base_highres) {
            if (!apply_base_highres_heap(pid, base, g_cfg.base_highres, g_cfg.res_pct, g_cfg.fg))
                logmsg("WARN", "base_highres heap expansion not applied; continuing with stock heap");
        }
        if (g_cfg.fg && prof->has_fg_runtime && rw_scratch_ok && !fg_pool_reserved) {
            if (verify_main_pool(pid, base, "fg_rt")) {
                if (write_main_pool(pid, base, POOL_STOCK - 0x04000000ull, "fg_rt"))
                    logmsg("OK", "fg_rt: reserved 64 MB from main pool (%llu -> %llu MB)",
                           (unsigned long long)(POOL_STOCK >> 20),
                           (unsigned long long)((POOL_STOCK - 0x04000000ull) >> 20));
                else
                    logmsg("WARN", "fg_rt: failed to reserve 64 MB from main pool; continuing");
            }
        }
    } else if (g_heap_pages || g_cfg.base_highres) {
        logmsg("INFO", "heap_patch: not yet mapped for build %s; skipping", prof->name);
    }
    if (g_cfg.res_pct > 0)
        logmsg("INFO", "internal resolution %ux%u (scale %.5f)", g_res_w, g_res_h,
               (double)g_scale);

    /* Patch output resolution, upscaler, TAA2U/PSSR scale, and quality tweaks first
     * so they beat swapchain and render target allocation. */
    if (g_cfg.output_res == 1440 || g_cfg.output_res == 1080)
        apply_site_group(pid, base, b->out, 3, "output_res", &out_alr);

    if (g_cfg.pro_taa2u)
        apply_optional_site(pid, base, &b->pro_taa2u, &pro_taa2u_alr);

    if (g_cfg.res_pct > 0) {
        int pssr_alr = 0;
        /* Seed live DRS float BEFORE patching TAA2U/PSSR so it is never 0.0f */
        uint8_t sb[4];
        put32le(sb, float_bits(g_scale));
        if (proc_write(pid, base + prof->vt_drs_scale_rva, sb, 4) != 0) {
            logmsg("WARN", "DRS scale seed write failed; skipping TAA2U/PSSR scale patch");
        } else {
            int tvr = verify_site(pid, base, &b->taa2u);
            if (tvr == 0 && prof->exact_ctx && aob_relocate_site(pid, base, &b->taa2u)) {
                patch_taa2u_disp32(&b->taa2u);
                tvr = 1;
            }
            if (tvr == 1) {
                if (!apply_site(pid, base, &b->taa2u, &taa2u_alr))
                    taa2u_applied = 1;
                else
                    logmsg("WARN", "TAA2U scale write failed; continuing with FPS unlock");
            } else {
                logmsg("WARN", "TAA2U context mismatch; continuing with FPS unlock");
            }
            {
                int pvr = verify_site(pid, base, &b->pssr);
                if (pvr == 0 && prof->exact_ctx && aob_relocate_site(pid, base, &b->pssr)) {
                    patch_pssr_disp32(&b->pssr);
                    pvr = 1;
                }
                if (pvr == 1) {
                    if (apply_site(pid, base, &b->pssr, &pssr_alr))
                        logmsg("WARN", "%s write failed", b->pssr.name);
                } else {
                    logmsg("WARN", "%s context mismatch", b->pssr.name);
                }
            }
        }
    }

    if (g_cfg.pro_rt_half)
        apply_site_group(pid, base, b->pro_rt_half, 4, "pro_rt_half", &rt_half_alr);

    if (g_cfg.low_shadows >= 1 && g_cfg.low_shadows != VT_SHADOWS_NO_RT)
        apply_optional_site(pid, base, &b->low_shadows, &low_shad_alr);
    if (g_cfg.low_shadows >= 2 && g_cfg.low_shadows != VT_SHADOWS_NO_RT)
        apply_optional_site(pid, base, &b->low_shadows2, &low_shad2_alr);
    if (g_cfg.low_shadows >= 3)
        apply_site_group(pid, base, b->rt_shadows, 2, "rt_shadows", &rt_shad_alr);

    if (g_cfg.low_reflections)
        apply_optional_site(pid, base, &b->low_reflections, &low_refl_alr);
    if (g_cfg.low_volumetric)
        apply_site_group(pid, base, b->low_vol, 2, "low_volumetric", &low_vol_alr);
    if (g_cfg.lod_scale > 0) {
        if (!prof->exact_ctx) {
            uint8_t lod_cur[16];
            if (!proc_read(pid, base + b->lod_scale.rva, lod_cur, 16) &&
                lod_cur[8] == 0xc5u && lod_cur[9] == 0xfau &&
                lod_cur[10] == 0x11u && lod_cur[11] == 0x05u) {
                uint32_t orig_disp = (uint32_t)lod_cur[12] | ((uint32_t)lod_cur[13] << 8) |
                                     ((uint32_t)lod_cur[14] << 16) | ((uint32_t)lod_cur[15] << 24);
                put32le(b->lod_scale.patch + 11, orig_disp + 1u);
            }
        }
        apply_optional_site(pid, base, &b->lod_scale, &lod_alr);
    }
    if (g_cfg.low_bvh)
        apply_optional_site(pid, base, &b->low_bvh, &low_bvh_alr);

    if (!apply_site_group(pid, base, b->fps, 2, "fps_unlock", &fps_alr)) {
        notify("write failed. Restart GTAVI and check %s", LOG_PATH);
        return EXIT_WRITE_FAIL;
    }

    apply_optional_site(pid, base, &b->timestep, &already_ts);
    apply_optional_site(pid, base, &b->timestep2, &already_ts2);

    if (g_cfg.close_fix) {
        if (prof->close_fix_rva)
            apply_optional_site(pid, base, &b->close_fix, &close_alr);
        else
            logmsg("INFO", "close_fix: not needed on build %s (fixed natively in 01.003); skipping", prof->name);
    }
    if (g_cfg.weather_fix)
        apply_weather_classic_fix(pid, base, 1, &weather_alr);

    uint32_t cur_us = 0;
    {
        uint8_t tmp[4];
        if (!proc_read(pid, base + prof->g_target_frametime_us_rva, tmp, 4))
            cur_us = (uint32_t)tmp[0] | ((uint32_t)tmp[1] << 8) |
                     ((uint32_t)tmp[2] << 16) | ((uint32_t)tmp[3] << 24);
    }

    int hz_prev_active = 0;
    if (g_cfg.refresh_hz != REFRESH_HZ_60 && rw_scratch_ok) {
        uint8_t tmp[4];
        uint32_t prev_st = 0;
        if (!proc_read(pid, base + prof->force120_status_rva, tmp, 4))
            prev_st = (uint32_t)tmp[0] | ((uint32_t)tmp[1] << 8) |
                      ((uint32_t)tmp[2] << 16) | ((uint32_t)tmp[3] << 24);
        if (prev_st == 1u) {
            hz_active = 1;
            force120_alr = 1;
            hz_prev_active = 1;
        } else if (prev_st == 2u) {
            force120_alr = 1;
            logmsg("INFO", "force120hz: already negotiated 60 Hz fallback for this session");
        } else if (already_open && cur_us != 0) {
            logmsg("WARN", "force120hz: GTAVI already open; start GTAVI after this payload for 120 Hz");
        } else {
            force120_hooked = install_force120hz(pid, base, frozen, &force120_alr);
        }
    }

    if (g_cfg.fg) {
        if (!prof->has_fg_runtime) {
            logmsg("INFO", "fg_rt: not yet mapped for build %s; skipping", prof->name);
        } else if (!rw_scratch_ok) {
            logmsg("WARN", "fg_rt: scratch 0x%x not writable; skipping FrameGen", prof->fg_rt_ctx_rva);
        } else if (already_open && cur_us != 0 && !fg_runtime_cave_va(pid, base)) {
            logmsg("WARN", "fg_rt: GTAVI already open; start GTAVI after this payload for FrameGen");
        } else {
            fg_probe_hooked = install_fg_runtime(pid, base, frozen, &fg_probe_alr, g_cfg.output_res);
        }
    }

    if (hz_prev_active) {
        unsigned hz_n = (fg_probe_hooked || fg_probe_alr) ? 6u : 9u;
        if (!apply_site_group(pid, base, b->hz, hz_n, "refresh_hz_120", &hz_alr) && hz_n > 6u)
            apply_site_group(pid, base, b->hz, 6u, "refresh_hz_120", &hz_alr);
    }

    update_live_globals(pid, base);
#ifndef HOST_TEST
    g_active_pid = pid;
    g_active_base = base;
    if (rw_scratch_ok)
        vt_bridge_attach(pid, base);
    else
        logmsg("WARN", "vt: skipping Timecycle/RW hooks (scratch 0x%x not writable)", prof->vt_tc_shm_rva);
#endif
    logmsg("OK", "boot patches applied in %lu ms", elapsed_ms() - found_ms);
    ps5_log_flush();

#ifndef HOST_TEST
    if (*frozen) {
        if (kill((pid_t)pid, SIGCONT))
            logmsg("WARN", "SIGCONT to pid %u failed", pid);
        *frozen = 0;
    }
#endif

    if (rw_scratch_ok)
        hook_fg_rt_upscalers(pid, base);

    if (force120_hooked) {
        uint32_t st = wait_force120hz_result(pid, base);
        if (st == 1u) {
            unsigned hz_n = (fg_probe_hooked || fg_probe_alr) ? 6u : 9u;
            hz_active = 1;
            logmsg("OK", "force120hz: HDMI 120 Hz active; applying 120 Hz flip-rate dividers");
            if (apply_site_group(pid, base, b->hz, hz_n, "refresh_hz_120", &hz_alr))
                trigger_fliprate_recalc(pid, base);
        } else if (st == 2u) {
            logmsg("INFO", "force120hz: display does not support 120 Hz; staying at 60 Hz");
        } else {
            logmsg("WARN", "force120hz: timed out waiting for sceVideoOutOpen; staying at 60 Hz");
        }
    }

    format_opt_flags(flags, sizeof(flags), hz_active, fg_probe_hooked || fg_probe_alr);
#ifndef HOST_TEST
    vt_bridge_set_compat(hz_active,
        (g_cfg.fg && prof->has_fg_runtime && rw_scratch_ok && !(fg_probe_hooked || fg_probe_alr)) ? 1 : 0,
        titleid);
    vt_bridge_set_drs_bounds(g_cfg.res_pct, g_cfg.output_res);
#endif
    if (fps_alr && (!g_cfg.res_pct || taa2u_alr) &&
        (!hz_active || (hz_alr && force120_alr)) && (!g_cfg.output_res || out_alr) &&
        (!g_cfg.pro_rt_half || rt_half_alr) && (!g_cfg.close_fix || !prof->close_fix_rva || close_alr) &&
        (!g_cfg.weather_fix || weather_alr) && (!g_cfg.pro_taa2u || pro_taa2u_alr) && (!g_cfg.low_shadows || g_cfg.low_shadows == VT_SHADOWS_NO_RT || low_shad_alr) &&
        (g_cfg.low_shadows < 2 || g_cfg.low_shadows == VT_SHADOWS_NO_RT || low_shad2_alr) && (g_cfg.low_shadows < 3 || rt_shad_alr) &&
        (!g_cfg.low_reflections || low_refl_alr) && (!g_cfg.low_volumetric || low_vol_alr) &&
        (!g_cfg.lod_scale || lod_alr) && (!g_cfg.low_bvh || low_bvh_alr) &&
        (!g_cfg.fg || fg_probe_alr)) {
        logmsg("INFO", "already active (Res %u%%%s).", g_cfg.res_pct, flags);
    } else if (taa2u_applied) {
        logmsg("INFO", "applied: Res %u%%%s", g_cfg.res_pct, flags);
    } else {
        logmsg("INFO", "applied%s", flags);
    }

#ifndef HOST_TEST
    if (rw_scratch_ok)
        start_lfc(pid, base, hz_active, already_open);
#endif

    if (fg_probe_hooked)
        wait_and_dump_fg_runtime(pid, base, g_cfg.weather_fix);

    return EXIT_OK;
}

static int need_fast_poll(void) {
#ifndef HOST_TEST
    static int s_base_fw14 = -1;
    if (s_base_fw14 < 0)
        s_base_fw14 = (((kernel_get_fw_version() & 0xffff0000u) >= 0x14000000u) && !detect_ps5_pro()) ? 1 : 0;
    if (s_base_fw14)
        return 1; /* catch fresh launch before RAGE heap init for .rodata 64 MiB DirectMemory reserve */
#endif
    return g_heap_pages != 0 || g_cfg.base_highres != 0;
}

static int need_early_freeze(void) {
    return need_fast_poll() || g_cfg.skip_intro || g_cfg.refresh_hz != REFRESH_HZ_60 || g_cfg.output_res != 0 ||
           g_cfg.pro_rt_half != 0 || g_cfg.pro_taa2u != 0 || g_cfg.low_shadows != 0 ||
           g_cfg.low_reflections != 0 || g_cfg.low_volumetric != 0 || g_cfg.lod_scale != 0 ||
           g_cfg.low_bvh != 0 || g_cfg.fg != 0 || g_cfg.weather_fix != 0;
}

#ifndef HOST_TEST
/* Another ViceLua Tuner takes over (lock_instance: SIGTERM, a second later SIGKILL). As always: gone at once. Only while lag_steady= has its word in the
 * game's notes does it wait for the loop to take that back first (vt_bridge_poll, some 50 ms). */
static void on_term(int sig) {
    if (vt_bridge_lag_holds()) {
        vt_bridge_lag_term();
        return;
    }
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif
int main(void) {
    struct patch_bundle patches;
    struct eboot_proc procs[MAX_EBOOTS];
    uint32_t skipped[MAX_SKIPPED];
    unsigned skipped_n = 0, proc_n = 0, i;
    uint32_t patched_pid = 0, failed_pid = 0;
    unsigned poll = 0, fail_tries = 0;
    int first_session = 1, replaced = 0;

    ps5_sys_init_clock();
    signal(SIGPIPE, SIG_IGN);
#ifndef HOST_TEST
    signal(SIGTERM, on_term);
#endif
#ifndef HOST_TEST
    syscall(SYS_thr_set_name, -1, PROC_NAME);
#endif

    if (lock_instance(PROC_NAME, LOCK_PORT, &replaced)) {
        notify("already running. This copy is exiting.");
        return EXIT_ALREADY_RUNNING;
    }
    ps5_log_open(LOG_DIR, LOG_PATH);
    if (replaced)
        logmsg("INFO", "replaced previous daemon instance");
#ifndef HOST_TEST
    {
        struct vt_bridge_io vio = {
            .read_mem      = proc_read,
            .write_mem     = proc_write,
            .write_rw_mem  = proc_write_rw,
            .is_rw_va      = proc_is_rw_va,
            .log_flush     = ps5_log_flush,
            .log_fn        = logmsg,
            .on_cfg_change = on_vt_cfg_change,
            .read_temps    = read_ps5_temps,
            .read_vrr      = read_ps5_vrr,
            .notify_fn     = notify_raw,
            .say_fn        = notify_light,
            .tv_cost       = notify_cost,
            .hook_pad_fn   = try_hook_pad_shortcut,
            .map_fn        = (vt_map_fn)proc_map,
            .game_alive    = game_alive,
            .sys           = rec_sys()
        };
        struct vt_config vcfg;
        char vt_url[96] = "";
        vt_bridge_init(&vio, &vcfg, vt_url, sizeof(vt_url));
        vt_bridge_set_sysinfo(detect_ps5_pro(), kernel_get_fw_version());
        sync_from_vt_config(&vcfg);
        if (vt_url[0]) {
            char ready[320];
            vt_bridge_ready_text(vt_url, ready, sizeof(ready));
            notify_raw("%s", ready);
        }
    }
#endif
    logmsg("INFO", "ViceLua Tuner v%s started (fps=%u, res_pct=%u%%, hz=%s, out=%u, pro_hr=%u, pro_rt=%u, pro_taa=%u, shad=%u, refl=%u, vol=%u, lod=%u, bvh=%u, base_hr=%u, fg=%u, lfc=%u)",
           TOOL_VERSION, g_cfg.fps, g_cfg.res_pct, refresh_hz_str(g_cfg.refresh_hz), g_cfg.output_res,
           g_cfg.pro_highres, g_cfg.pro_rt_half, g_cfg.pro_taa2u, g_cfg.low_shadows, g_cfg.low_reflections,
           g_cfg.low_volumetric, g_cfg.lod_scale, g_cfg.low_bvh, g_cfg.base_highres, g_cfg.fg, g_cfg.lfc);
#ifndef HOST_TEST
    logmsg("INFO", "console firmware %x.%02x", kernel_get_fw_version() >> 24,
           (kernel_get_fw_version() >> 16) & 0xff);
#endif

    build_patches(&patches);

    for (poll = 0; ; poll++) {
        uint32_t pid = 0;
        char titleid[16] = "?";

        /* While an already-patched GTAVI session is alive, avoid enumerating all
         * processes via sysctl on every tick: a single kill(pid, 0) liveness check
         * is O(1) and keeps background CPU overhead near zero. */
        if (patched_pid) {
            if (kill((pid_t)patched_pid, 0) == 0) {
#ifndef HOST_TEST
                vt_bridge_poll(50);
                if (g_xom_mode && g_xom_fg_pending && !g_xom_fg_active && !vt_bridge_images_remade() &&
                    (g_xom_fg_manual || vt_bridge_xom_ready_for_fg())) {
                    uint64_t xom_data_va = 0ull;
                    int fake_frozen = 0, fake_alr = 0;
                    int is_pro_hw = detect_ps5_pro();
                    int was_manual = g_xom_fg_manual;
                    g_xom_fg_pending = 0;
                    g_xom_fg_manual = 0;
                    logmsg("INFO", "xom_fg: %s; injecting FrameGen runtime live...",
                           was_manual ? "live trigger active" : "game past boot logos (>=450 frames)");
                    ps5_log_flush();
                    vt_bridge_fg_touched();
#ifdef VT_HAS_SHKIT
                    xom_fg_set_tint(vt_bridge_wants_tint());
                    xom_fg_set_only60(vt_bridge_wants_only60());    /* the one the marks of fg_copy= are about */
#endif
                    /* output_res= cannot be applied to protected code: start from 4K, the live swapchain corrects it */
                    if (xom_install_fg_runtime(g_active_pid, g_active_base, &fake_frozen, &fake_alr,
                                               0u, is_pro_hw, g_cfg.refresh_hz,
                                               &xom_data_va)) {
                        xom_hook_fg_upscalers(g_active_pid, g_active_base);
                        g_xom_fg_active = 1;
                        vt_bridge_set_xom_fg(xom_data_va);
                        if (xom_fg_watchdog(g_active_pid, g_active_base, &g_xom_hz120)) {
                            sync_from_vt_config(vt_bridge_config());
                            vt_bridge_set_compat(g_xom_hz120, 0, g_active_titleid);
                            update_live_globals(g_active_pid, g_active_base);
                            trigger_fliprate_recalc(g_active_pid, g_active_base);
                            logmsg("OK", "xom_fg: ACTIVE live (base %u -> %u FPS, hz120=%d)",
                                   g_cfg.fps, g_cfg.fps * 2u, g_xom_hz120);
                            ps5_log_flush();
                            wait_and_dump_fg_runtime(g_active_pid, g_active_base, 0);
                        } else if (kill((pid_t)g_active_pid, 0) != 0) {
                            logmsg("WARN", "xom_fg: the game closed while Frame Generation was going in");
                        } else {
                            g_xom_fg_active = 0;
                            g_xom_hz120 = 0;
                            vt_bridge_set_xom_fg(0ull);
                            vt_bridge_set_compat(0, 0, g_active_titleid);
                            sync_from_vt_config(vt_bridge_config());
                            update_live_globals(g_active_pid, g_active_base);
                            notify("frame generation did not start. The game continues unchanged.");
                            logmsg("WARN", "xom_fg: reverted cleanly to safe XOM Data-Only (%u FPS)", g_cfg.fps);
                            ps5_log_flush();
                        }
                    } else {
                        if (kill((pid_t)g_active_pid, 0) == 0)
                            vt_bridge_set_xom_fg(0ull);     /* nothing of fg_copy= was tried */
                        logmsg("WARN", "xom_fg: live install failed; staying in safe Data-Only");
                        ps5_log_flush();
                    }
                }
#else
                usleep(IDLE_POLL_USEC);
#endif
                continue;
            }
            logmsg("INFO", "GTAVI pid %u exited, waiting for next launch", patched_pid);
            patched_pid = 0;
            g_active_pid = 0;
            g_active_base = 0;
            g_xom_mode = 0;
            g_xom_fg_active = 0;
            g_xom_fg_pending = 0;
            g_xom_fg_manual = 0;
            g_xom_hz120 = 0;
#ifndef HOST_TEST
            g_lfc_ready = 0;
            vt_bridge_detach();
#endif
            skipped_n = 0;
            poll = 0;
        }

        if (list_eboot_procs(procs, &proc_n)) {
            sleep(1);
            continue;
        }
        prune_skipped_pids(skipped, &skipped_n, procs, proc_n);

        for (i = 0; i < proc_n; i++) {
            if (is_skipped_pid(skipped, skipped_n, procs[i].pid))
                continue;
            if (!is_wanted_title(procs[i].titleid)) {
                logmsg("INFO", "skipping %s (pid %u)", procs[i].titleid,
                       procs[i].pid);
                add_skipped_pid(skipped, &skipped_n, procs[i].pid);
                continue;
            }
            pid = procs[i].pid;
            snprintf(titleid, sizeof(titleid), "%s", procs[i].titleid);
            break;
        }

        if (pid) {
            int freeze_req;
            int frozen = 0;
            /* Not on a second attempt at the same game: the brake (fg_guard.h) has counted this launch already, and would take
             * it for one more that closed early. */
            if (!first_session && failed_pid != pid) {
#ifndef HOST_TEST
                vt_bridge_reload_config();
                sync_from_vt_config(vt_bridge_config());
#endif
                logmsg("INFO", "reloaded settings for new launch (fps=%u, res_pct=%u%%, hz=%s, out=%u, pro_hr=%u, pro_rt=%u, pro_taa=%u, shad=%u, refl=%u, vol=%u, lod=%u, bvh=%u, base_hr=%u, fg=%u, lfc=%u)",
                       g_cfg.fps, g_cfg.res_pct, refresh_hz_str(g_cfg.refresh_hz), g_cfg.output_res,
                       g_cfg.pro_highres, g_cfg.pro_rt_half, g_cfg.pro_taa2u, g_cfg.low_shadows, g_cfg.low_reflections,
                       g_cfg.low_volumetric, g_cfg.lod_scale, g_cfg.low_bvh, g_cfg.base_highres, g_cfg.fg, g_cfg.lfc);
            }
            /* Always rebuild boot patches from latest g_cfg (covers Web UI edits before first launch) */
            build_patches(&patches);
            /* Freeze GTAVI before boot-time heap/settings init; always resumed below. */
            freeze_req = need_early_freeze();
#ifndef HOST_TEST
            /* On FW >= 14.00 (retail XOM), skip early SIGSTOP at t=0.001s so SceLncUtil /
             * libSceSystemService launch IPC completes cleanly without EINTR/CE-108255-1. */
            if ((kernel_get_fw_version() & 0xffff0000u) >= 0x14000000u) {
                freeze_req = 0;
            }
            /* On backported firmware (< 12.00, e.g. 10.01 with ShadowMount/kstuff),
             * let rtld / FSELF loader finish early process init (~400 ms) before
             * sending SIGSTOP + DMAP writes (still well before graphics/VideoOut init). */
            if (freeze_req && !(first_session && poll == 0) &&
                (kernel_get_fw_version() & 0xffff0000u) < 0x12000000u) {
                logmsg("INFO", "fw < 12.00: waiting 400 ms before early boot freeze");
                usleep(400000);
            }
            if (freeze_req && !kill((pid_t)pid, SIGSTOP))
                frozen = 1;
#endif
            if (freeze_req)
                logmsg(frozen ? "OK" : "WARN", "GTAVI pid %u %s", pid,
                       frozen ? "frozen for early boot patches" : "could not be frozen");
            int sess_rc = patch_gtavi_session(pid, titleid, first_session && poll == 0, &frozen, &patches);
#ifndef HOST_TEST
            if (frozen && kill((pid_t)pid, SIGCONT))
                logmsg("WARN", "SIGCONT to pid %u failed", pid);
#endif
            first_session = 0;
            if (sess_rc == EXIT_OK) {
                patched_pid = pid;
                failed_pid = 0;
                fail_tries = 0;
            } else {
                if (failed_pid != pid) {
                    failed_pid = pid;
                    fail_tries = 1;
                } else {
                    fail_tries++;
                }
                if (fail_tries >= 3u) {
                    logmsg("WARN", "GTAVI pid %u failed patching %u times; giving up until next launch",
                           pid, fail_tries);
                    patched_pid = pid;
                } else {
                    logmsg("WARN", "GTAVI pid %u patch attempt %u/3 failed (rc=%d); retrying",
                           pid, fail_tries, sess_rc);
                }
            }
            usleep(IDLE_POLL_USEC);
            continue;
        }

#ifndef HOST_TEST
        vt_bridge_poll(need_fast_poll() ? 1 : (need_early_freeze() ? 10 : 50));
#else
        usleep(need_fast_poll() ? FAST_POLL_USEC :
               (need_early_freeze() ? EARLY_POLL_USEC : POLL_USEC));
#endif
    }

    return finish(EXIT_OK);
}
