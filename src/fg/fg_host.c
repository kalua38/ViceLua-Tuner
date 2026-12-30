/* fg_host.c -- Host-side Frame Generation runtime installer & telemetry dumper. */
#include "fg_host.h"
#include "build_profile.h"
#include "fg_runtime.h"
#include "fg_copy_host.h"
#include "fg_sched.h"
#include "fg_lane.h"
#include "fg_shkit_host.h"
#include "patch_data.h"
#include "proc_io.h"
#include "ps5_sys.h"
#include "ptwalk.h"
#include "vt_bridge.h"
#include "xom_inject.h"
#include "xom_vma_guard.h"

#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef HOST_TEST
#define FG_HOST_TESTABLE static __attribute__((unused))
#else
#define FG_HOST_TESTABLE static
#endif

static uint64_t       g_fg_cave_va = 0ull;
static int            g_fg_pad_hooked = 0;
static uint64_t       g_xom_data_va = 0ull;
#ifndef HOST_TEST
static int            g_xom_adopted = 0; /* hooks belong to a runtime a previous daemon installed */
#endif
#ifndef HOST_TEST
static struct xom_tx  g_xom_fg_tx;
#endif

/* Layout of our 16 KB anonymous RW data page in Retail XOM-FG mode:
 * Exact deltas match offsets.h so FG_RUNTIME_BLOB needs zero separate build:
 *   syms - ctrl == 0x10 (sizeof(struct fg_rt_ctrl))
 *   syms - f120 == 0x40 (FG_RT_SYMS_RVA - FORCE120_SYM_RVA) */
struct xom_fg_meta {
    uint64_t magic;
    uint64_t code_va;
    uint64_t data_va;
};

struct xom_fg_data_page {
    struct force120_syms f120;      /* +0x0000 (24 B) */
    struct xom_fg_meta   meta;      /* +0x0018 (24 B) */
    struct fg_rt_ctrl    ctrl;      /* +0x0030 (16 B) */
    struct fg_rt_syms    syms;      /* +0x0040 (6704 B) */
    uint8_t              late_attr[80]; /* +0x1a70: exact SceVideoOutBufferAttribute2 */
    uint64_t             late_buf_va;   /* +0x1ac0: verified all-zero 64 MiB GPU+CPU fallback VA */
    struct fg_copy_kit   copy;          /* +0x1ac8: private copies of the motion vectors and depth (full build) */
};
_Static_assert(offsetof(struct xom_fg_data_page, f120) == 0x00u, "f120 offset");
_Static_assert(offsetof(struct xom_fg_data_page, ctrl) == XOM_FG_CTRL_PAGE_OFF, "ctrl offset");
_Static_assert(offsetof(struct xom_fg_data_page, syms) == XOM_FG_SYMS_PAGE_OFF, "syms offset");
_Static_assert(offsetof(struct xom_fg_data_page, late_attr) ==
               XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms), "late_attr immediately follows syms");
_Static_assert(offsetof(struct xom_fg_data_page, late_buf_va) ==
               XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + 80u, "late_buf_va follows late_attr");
_Static_assert(offsetof(struct xom_fg_data_page, copy) ==
               XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + FG_COPY_KIT_OFF, "copy kit where the runtime reads it");
#define XOM_TX_BACKUP_OFF 0x2000ull /* struct xom_tx copy inside data_va */
_Static_assert(sizeof(struct xom_fg_data_page) <= XOM_TX_BACKUP_OFF, "data page overlaps the tx backup");
_Static_assert(XOM_TX_BACKUP_OFF + sizeof(struct xom_tx) <= FG_SH_PAGE_OFF, "tx backup overlaps the shader kit");
_Static_assert(XOM_FG_SYMS_PAGE_OFF == sizeof(struct fg_rt_ctrl) + 0x30u, "shader kit where the runtime reads it");
_Static_assert(offsetof(struct xom_fg_data_page, syms) - offsetof(struct xom_fg_data_page, ctrl) ==
               sizeof(struct fg_rt_ctrl), "syms-ctrl delta");
_Static_assert(offsetof(struct xom_fg_data_page, syms) - offsetof(struct xom_fg_data_page, f120) ==
               (FG_RT_SYMS_RVA - FORCE120_SYM_RVA), "syms-f120 delta");
_Static_assert(sizeof(struct xom_fg_data_page) <= XOM_PAGE_SIZE, "xom_fg_data_page must fit 16 KB");

void xom_build_force120_abs_stub(uint8_t out[114], uint64_t sym_va, uint64_t status_va) {
    static const uint8_t tpl[114] = {
        0x53, 0x41, 0x54, 0x41, 0x55,
        0x49, 0xbc, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* movabs r12, sym_va */
        0x49, 0xbd, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* movabs r13, status_va */
        0x41, 0xff, 0x14, 0x24, 0x89, 0xc3, 0x85, 0xdb, 0x78, 0x47,
        0x89, 0xdf, 0xbe, 0x0f, 0x00, 0x00, 0x00, 0x31, 0xd2, 0x31, 0xc9, 0x45, 0x31, 0xc0,
        0x41, 0xff, 0x54, 0x24, 0x08, 0x85, 0xc0, 0x7e, 0x21,
        0x89, 0xdf, 0xbe, 0x0f, 0x00, 0x00, 0x00, 0x31, 0xd2, 0x31, 0xc9, 0x45, 0x31, 0xc0,
        0x41, 0xff, 0x54, 0x24, 0x10, 0x85, 0xc0, 0x78, 0x0a,
        0x41, 0xc7, 0x45, 0x00, 0x01, 0x00, 0x00, 0x00, 0xeb, 0x0f,
        0x41, 0x83, 0x7d, 0x00, 0x00, 0x75, 0x08,
        0x41, 0xc7, 0x45, 0x00, 0x02, 0x00, 0x00, 0x00,
        0x89, 0xd8, 0x41, 0x5d, 0x41, 0x5c, 0x5b, 0xc3
    };
    memcpy(out, tpl, sizeof(tpl));
    memcpy(out + 7,  &sym_va, 8);
    memcpy(out + 17, &status_va, 8);
}

static int g_xom_copy_room = 0;
void xom_fg_set_copy_room(int reserved) {
    g_xom_copy_room = reserved;
}

static int g_xom_only60 = 0;
static const char *g_xom_build_name = "none";
void xom_fg_set_only60(int on) {
    g_xom_only60 = on;
}
/* The same runtime with the picture's own pass (fg_tint.h) in it: only when asked for, and only where the 60 Hz one would go. */
static int g_xom_want_tint = 0, g_xom_tint_in = 0;
void xom_fg_set_tint(int on) {
    g_xom_want_tint = on;
}
int xom_fg_tint_in(void) {
    return g_xom_tint_in;
}
int xom_fg_wants_only60(uint32_t refresh_hz) {
    return g_xom_only60 || refresh_hz == REFRESH_HZ_60;
}
const char *xom_fg_build_name(void) {
    return g_xom_build_name;
}

uint64_t xom_fg_active_data_va(void) {
    return g_xom_data_va;
}

void fg_host_reset_session(void) {
    g_fg_cave_va = 0ull;
    g_fg_pad_hooked = 0;
    g_xom_data_va = 0ull;
    g_xom_build_name = "none";
    g_xom_tint_in = 0;
#ifndef HOST_TEST
    xom_tx_init(&g_xom_fg_tx);
#endif
}

int patch_fg_blob_base(uint8_t *blob, size_t len, uint64_t eboot_base,
                       size_t *out_magic_off) {
    uint64_t magic = FG_RT_BASE_MAGIC;
    uint8_t pat[8], rep[8];
    size_t i;
    int patched = 0;

    if (out_magic_off)
        *out_magic_off = (size_t)-1;
    memcpy(pat, &magic, 8u);
    memcpy(rep, &eboot_base, 8u);
    for (i = 0; i + 8u <= len; i++) {
        if (!memcmp(blob + i, pat, 8u)) {
            if (out_magic_off && *out_magic_off == (size_t)-1)
                *out_magic_off = i;
            memcpy(blob + i, rep, 8u);
            patched++;
            i += 7u;
        }
    }
    return patched;
}

static int is_clean_padding(const uint8_t *buf, size_t len) {
    size_t i;
    for (i = 0; i < len; i++) {
        uint8_t b = buf[i];
        if (b != 0x00 && b != 0x90 && b != 0xcc)
            return 0;
    }
    return 1;
}

/* Recognizes a previous build of FG_RUNTIME_BLOB in RX subpage[1..3] by its
 * 10-slot 8-byte-aligned fg_entry_table (jmp rel32 / jmp rel8 at +0x00..+0x48)
 * so upgrading ViceTuner without rebooting the PS5 hot-overwrites cleanly. */
static int is_prev_fg_entry_table(const uint8_t *buf, size_t len) {
    if (len < 0x50u)
        return 0;
    for (unsigned slot = 0; slot < 10u; slot++) {
        uint8_t op = buf[slot * 8u];
        if (op != 0xe9u && op != 0xebu)
            return 0;
    }
    return 1;
}

/* Which build fits in this RX VMA? Everything it would overwrite must be padding or a runtime of an
 * earlier session (either build). 0 = full, 1 = compact, -1 = neither. */
#ifdef HOST_TEST
int xom_fg_pick_build(const uint8_t *page) {
#else
static int xom_fg_pick_build(const uint8_t *page) {
#endif
    const uint8_t *full = page + XOM_PAGE_SIZE - XOM_FG_FULL_SZ;
    const uint8_t *compact = page + XOM_PAGE_SIZE - XOM_FG_COMPACT_SZ;
    int compact_ok = is_clean_padding(compact, XOM_FG_COMPACT_SZ) ||
                     is_prev_fg_entry_table(compact, XOM_FG_COMPACT_SZ);
    if (is_prev_fg_entry_table(full, XOM_FG_FULL_SZ) ||
        (compact_ok && is_clean_padding(full, XOM_FG_FULL_SZ - XOM_FG_COMPACT_SZ)))
        return 0;
    return compact_ok ? 1 : -1;
}

static int matches_our_blob(const uint8_t *cur, const uint8_t *patched_blob,
                            size_t len, size_t magic_off) {
    size_t i;
    for (i = 0; i < len; i++) {
        if (magic_off != (size_t)-1 && i >= magic_off && i < magic_off + 8u)
            continue;
        if (cur[i] != patched_blob[i])
            return 0;
    }
    return 1;
}

/* Locate a 16B-aligned placement inside a private PRX RX tail buffer, enforcing
 * at least FG_PRX_TAIL_GUARD (16 B) of untouched padding after the previous
 * PRX instruction so trailing 0x00 immediates can never be clipped. */
FG_HOST_TESTABLE int fg_find_prx_tail_offset(const uint8_t *scan_buf, size_t scan_sz,
                                   const uint8_t *patched_blob, size_t blob_sz,
                                   size_t magic_off, size_t *out_off,
                                   size_t *out_clean_tail, int *out_reused) {
    size_t k = scan_sz, clean_tail, cand_off;

    while (k > 0u) {
        uint8_t b = scan_buf[k - 1u];
        if (b != 0x00 && b != 0x90 && b != 0xcc)
            break;
        k--;
    }
    clean_tail = scan_sz - k;
    if (out_clean_tail)
        *out_clean_tail = clean_tail;

    if (blob_sz == 0u || blob_sz > scan_sz)
        return 0;

    cand_off = (scan_sz - blob_sz) & ~(size_t)0x0fu;
    if (clean_tail >= FG_PRX_TAIL_GUARD &&
        cand_off >= (scan_sz - clean_tail) + FG_PRX_TAIL_GUARD) {
        if (out_off)
            *out_off = cand_off;
        if (out_reused)
            *out_reused = 0;
        return 1;
    }
    if (patched_blob &&
        is_clean_padding(scan_buf + cand_off + blob_sz,
                         scan_sz - (cand_off + blob_sz)) &&
        matches_our_blob(scan_buf + cand_off, patched_blob, blob_sz, magic_off)) {
        if (out_off)
            *out_off = cand_off;
        if (out_reused)
            *out_reused = 1;
        return 1;
    }
    return 0;
}

/* Pass 2 fallback cave selector inside eboot.bin .text tail: strictly capped
 * below FG_PASS2_END_RVA (0x08f6b3b0 < VT_TC_CAVE_RVA) so it can never overlap
 * ViceTuner caves (0x08f6b400..0x08f6b62f) or VI-Patch caves (0x08f6b3b1+). */
static int fg_find_eboot_cave_rva(const uint8_t *tail, size_t tail_sz,
                                  const uint8_t *patched_blob, size_t blob_sz,
                                  size_t magic_off, uint32_t *out_rva) {
    _Static_assert(FG_PASS2_END_RVA < VT_TC_CAVE_RVA &&
                   FG_PASS2_END_RVA > FG_RT_CAVE_MIN_RVA,
                   "FG_PASS2_END_RVA must sit cleanly below VT_TC_CAVE_RVA");
    const struct vt_build_profile *prof = vt_profile_get();
    const size_t max_sz = (size_t)(prof->fg_pass2_end_rva - prof->fg_rt_cave_min_rva);
    size_t off;

    if (tail_sz > max_sz)
        tail_sz = max_sz;
    if (blob_sz == 0u || blob_sz > tail_sz)
        return 0;

    off = (tail_sz - blob_sz) & ~(size_t)0x3fu;
    for (;;) {
        if (is_clean_padding(tail + off, blob_sz) ||
            (patched_blob && matches_our_blob(tail + off, patched_blob, blob_sz, magic_off))) {
            if (out_rva)
                *out_rva = prof->fg_rt_cave_min_rva + (uint32_t)off;
            return 1;
        }
        if (off < 0x40u)
            break;
        off -= 0x40u;
    }
    return 0;
}

uint64_t fg_runtime_cave_va(uint32_t pid, uint64_t base) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t reg = 0, flip = 0;

    if (!prof->vo_reg_bufs2_got_rva || !prof->vo_submit_flip_got_rva)
        return 0;
    if (proc_read(pid, base + prof->vo_reg_bufs2_got_rva, (uint8_t *)&reg, 8) ||
        proc_read(pid, base + prof->vo_submit_flip_got_rva, (uint8_t *)&flip, 8))
        return 0;
    if (reg != 0ull && (reg & 7ull) == 0ull &&
        flip == reg - FG_ENTRY_REG_BUFS2 + FG_ENTRY_SUBMIT_FLIP)
        return reg - FG_ENTRY_REG_BUFS2;
    return 0;
}

/* Write a single 64-bit GOT/vtable slot with readback verification and automatic
 * rollback to orig_fn on write error, readback error, or readback mismatch. */
static int hook_got_slot(uint32_t pid, uint64_t slot_va,
                         uint64_t orig_fn, uint64_t hook_va) {
    uint64_t rb = 0;
    if (!proc_write(pid, slot_va, (const uint8_t *)&hook_va, 8) &&
        !proc_read(pid, slot_va, (uint8_t *)&rb, 8) && rb == hook_va)
        return 1;
    proc_write(pid, slot_va, (const uint8_t *)&orig_fn, 8);
    return 0;
}

/* Transactional commit of VideoOut GOT hooks: RegisterBuffers2, SubmitFlip, and
 * GetFlipStatus are mandatory (GetFlipStatus drives pacing and masks FG_BUF_IDX_A/B
 * 14..15 from GTA VI's 2-slot array). SetFlipRate is optional and rolled back on
 * mismatch; failure of any mandatory hook rolls back all previously hooked slots. */
FG_HOST_TESTABLE int fg_commit_vo_gots(uint32_t pid, uint64_t base, uint64_t cave_va,
                             const struct fg_rt_syms *syms) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t hook_reg  = cave_va + FG_ENTRY_REG_BUFS2;
    uint64_t hook_flip = cave_va + FG_ENTRY_SUBMIT_FLIP;
    uint64_t hook_fst  = cave_va + FG_ENTRY_GET_FLIP_STATUS;
    int sfr_hooked = 0;

    if (!hook_got_slot(pid, base + prof->vo_reg_bufs2_got_rva, syms->fn_reg_bufs2, hook_reg)) {
        logmsg("WARN", "fg_rt: RegisterBuffers2 GOT hook failed");
        return 0;
    }
    logmsg("OK", "fg_rt: hooked RegisterBuffers2 -> 0x%llx", (unsigned long long)hook_reg);

    if (!hook_got_slot(pid, base + prof->vo_submit_flip_got_rva, syms->fn_submit_flip, hook_flip)) {
        proc_write(pid, base + prof->vo_reg_bufs2_got_rva, (const uint8_t *)&syms->fn_reg_bufs2, 8);
        logmsg("WARN", "fg_rt: SubmitFlip GOT hook failed (rolled back RegisterBuffers2)");
        return 0;
    }
    logmsg("OK", "fg_rt: hooked SubmitFlip -> 0x%llx", (unsigned long long)hook_flip);

    if (syms->fn_set_flip_rate) {
        uint64_t cur_sfr = 0;
        uint64_t hook_sfr = cave_va + FG_ENTRY_SET_FLIP_RATE;
        if (!proc_read(pid, base + prof->vo_set_flip_rate_got_rva, (uint8_t *)&cur_sfr, 8) &&
            cur_sfr == syms->fn_set_flip_rate) {
            if (hook_got_slot(pid, base + prof->vo_set_flip_rate_got_rva,
                              syms->fn_set_flip_rate, hook_sfr)) {
                sfr_hooked = 1;
                logmsg("OK", "fg_rt: hooked SetFlipRate -> 0x%llx", (unsigned long long)hook_sfr);
            } else {
                logmsg("WARN", "fg_rt: SetFlipRate GOT hook failed (rolled back)");
            }
        }
    }

    if (!syms->fn_get_flip_st ||
        !hook_got_slot(pid, base + prof->vo_get_flip_status_got_rva, syms->fn_get_flip_st, hook_fst)) {
        if (sfr_hooked)
            proc_write(pid, base + prof->vo_set_flip_rate_got_rva,
                       (const uint8_t *)&syms->fn_set_flip_rate, 8);
        proc_write(pid, base + prof->vo_submit_flip_got_rva, (const uint8_t *)&syms->fn_submit_flip, 8);
        proc_write(pid, base + prof->vo_reg_bufs2_got_rva, (const uint8_t *)&syms->fn_reg_bufs2, 8);
        logmsg("WARN", "fg_rt: GetFlipStatus GOT hook failed (rolled back RegisterBuffers2/SubmitFlip%s)",
               sfr_hooked ? "/SetFlipRate" : "");
        return 0;
    }
    logmsg("OK", "fg_rt: hooked GetFlipStatus -> 0x%llx (tsc_khz=%u)",
           (unsigned long long)hook_fst, syms->tsc_khz);

    return 1;
}

/* Scan eboot GOT for an existing ATW pad hook first so we never double-hook or
 * overwrite live fn_pad_read_state with 3-arg scePadRead. Prefer scePadReadState
 * over scePadRead; roll back BOTH sym_va and slot on any write/readback failure. */
FG_HOST_TESTABLE int fg_hook_pad_got_slots(uint32_t pid, uint64_t base, uint64_t cave_va,
                                 uint64_t fn_rs, uint64_t fn_rd) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t hook_rs, hook_rd;
    uint64_t page[512];
    uint32_t rva;
    uint64_t rs_slot = 0, rd_slot = 0;
    uint32_t rs_rva = 0, rd_rva = 0;

    if (!cave_va)
        return 0;
    if (g_fg_pad_hooked)
        return 1;

    hook_rs = cave_va + FG_ENTRY_PAD_READ_STATE;
    hook_rd = cave_va + FG_ENTRY_PAD_READ;

    for (rva = prof->got_start_rva; rva < prof->got_end_rva; rva += sizeof(page)) {
        uint32_t chunk = (prof->got_end_rva - rva < sizeof(page))
                         ? (prof->got_end_rva - rva) : (uint32_t)sizeof(page);
        if (proc_read(pid, base + rva, (uint8_t *)page, chunk))
            continue;
        for (uint32_t i = 0; i < chunk / 8u; i++) {
            if (page[i] == hook_rs || page[i] == hook_rd) {
                g_fg_pad_hooked = 1;
                return 1;
            }
            if (!rs_slot && fn_rs && page[i] == fn_rs) {
                rs_rva = rva + i * 8u;
                rs_slot = base + rs_rva;
            }
            if (!rd_slot && fn_rd && page[i] == fn_rd) {
                rd_rva = rva + i * 8u;
                rd_slot = base + rd_rva;
            }
        }
    }

    {
        uint64_t slot      = rs_slot ? rs_slot : rd_slot;
        uint32_t slot_rva  = rs_slot ? rs_rva  : rd_rva;
        uint64_t target_fn = rs_slot ? fn_rs   : fn_rd;
        uint64_t hook_va   = rs_slot ? hook_rs : hook_rd;
        const char *name   = rs_slot ? "scePadReadState" : "scePadRead";
        uint64_t sym_va, prev_fn = 0, sym_rb = 0;

        if (!slot || !target_fn)
            return 0;

        sym_va = base + prof->fg_rt_syms_rva + offsetof(struct fg_rt_syms, fn_pad_read_state);
        if (proc_read(pid, sym_va, (uint8_t *)&prev_fn, 8))
            return 0;

        if (prev_fn != target_fn) {
            if (proc_write(pid, sym_va, (const uint8_t *)&target_fn, 8) ||
                proc_read(pid, sym_va, (uint8_t *)&sym_rb, 8) || sym_rb != target_fn) {
                proc_write(pid, sym_va, (const uint8_t *)&prev_fn, 8);
                return 0;
            }
        }

        if (hook_got_slot(pid, slot, target_fn, hook_va)) {
            g_fg_pad_hooked = 1;
            logmsg("OK", "fg_rt: hooked %s GOT 0x%x -> 0x%llx (ATW)",
                   name, slot_rva, (unsigned long long)hook_va);
            return 1;
        }

        /* hook_got_slot() already restored `slot`; restore `sym_va` too. */
        if (prev_fn != target_fn)
            proc_write(pid, sym_va, (const uint8_t *)&prev_fn, 8);
        return 0;
    }
}

FG_HOST_TESTABLE void build_pad_btn_stub(uint8_t out[48], uint64_t orig_va, uint64_t btn_va) {
    memset(out, 0x90, 48);
    out[0]  = 0x56;                                     /* push rsi (save ScePadData*, 16B align) */
    out[1]  = 0x48; out[2]  = 0xb8;                     /* movabs rax, orig_scePadReadState */
    memcpy(out + 3, &orig_va, 8);
    out[11] = 0xff; out[12] = 0xd0;                     /* call rax */
    out[13] = 0x5e;                                     /* pop rsi */
    out[14] = 0x85; out[15] = 0xc0;                     /* test eax, eax */
    out[16] = 0x75; out[17] = 0x13;                     /* jne +19 -> ret (0x25) */
    out[18] = 0x48; out[19] = 0x85; out[20] = 0xf6;     /* test rsi, rsi */
    out[21] = 0x74; out[22] = 0x0e;                     /* je  +14 -> ret (0x25) */
    out[23] = 0x8b; out[24] = 0x0e;                     /* mov ecx, dword ptr [rsi] */
    out[25] = 0x48; out[26] = 0xba;                     /* movabs rdx, btn_va */
    memcpy(out + 27, &btn_va, 8);
    out[35] = 0x89; out[36] = 0x0a;                     /* mov dword ptr [rdx], ecx */
    out[37] = 0xc3;                                     /* ret */
}

FG_HOST_TESTABLE void build_exec_cnt_stub(uint8_t out[32], uint64_t cnt_va, uint64_t orig_va) {
    memset(out, 0x90, 32);
    out[0] = 0x48; out[1] = 0xb8;                       /* movabs rax, cnt_va */
    memcpy(out + 2, &cnt_va, 8);
    out[10] = 0xf0; out[11] = 0xff; out[12] = 0x00;     /* lock inc dword ptr [rax] */
    out[13] = 0x48; out[14] = 0xb8;                     /* movabs rax, orig_va */
    memcpy(out + 15, &orig_va, 8);
    out[23] = 0xff; out[24] = 0xe0;                     /* jmp rax */
}

#ifdef FG_PM4_INIT_TABLE
/* Populate fg_rt_syms RELRO tables (pm4_init[50] + res_desc[3][14]) from the
 * shared fg_runtime.h initializers so fg_runtime.c emits compute CBs and
 * resolution descriptors with zero XOM .rodata and minimal .text footprint. */
FG_HOST_TESTABLE void fg_fill_syms_tables(struct fg_rt_syms *syms) {
    static const uint32_t pm4_tpl[50] = FG_PM4_INIT_TABLE;
    static const uint32_t res_tpl[3][14] = FG_RES_DESC_TABLE;
    _Static_assert(sizeof(pm4_tpl) == sizeof(syms->pm4_init),
                   "FG_PM4_INIT_TABLE size mismatch with fg_rt_syms.pm4_init");
    _Static_assert(sizeof(res_tpl) == sizeof(syms->res_desc),
                   "FG_RES_DESC_TABLE size mismatch with fg_rt_syms.res_desc");
    memcpy(syms->pm4_init, pm4_tpl, sizeof(syms->pm4_init));
    memcpy(syms->res_desc, res_tpl, sizeof(syms->res_desc));
}
#endif

/* Safe mdbg_copyout readability probe for prot=0x4 FPKG/FSELF private PRXs.
 * Returns 1 ONLY if proc_read() actually copies real non-zero code bytes from
 * the PRX .text segment (rejecting hardware-XOM PRXs where mdbg leaves the
 * sentinel untouched or returns all-zero bytes, preventing SYSTEM_XO_VIOLATION). */
FG_HOST_TESTABLE int prx_text_mdbg_readable(uint32_t pid, uint64_t start, uint64_t seg_sz) {
    uint8_t a[64], b[64];
    uint64_t probe = start + (seg_sz >= 0x2000ull ? 0x1000ull : 0ull);
    uint32_t len = (seg_sz >= 64ull) ? 64u : (uint32_t)seg_sz;
    uint32_t i;
    int all_a = 1, all_b = 1, all_zero = 1;

    if (len < 16u)
        return 0;
    memset(a, 0x5a, len);
    if (proc_read(pid, probe, a, len) != 0)
        return 0;
    for (i = 0; i < len; i++) {
        if (a[i] != 0x5au) all_a = 0;
        if (a[i] != 0x00u) all_zero = 0;
    }
    if (all_zero)
        return 0;
    if (all_a) {
        memset(b, 0xa5, len);
        if (proc_read(pid, probe, b, len) != 0)
            return 0;
        for (i = 0; i < len; i++) {
            if (b[i] != 0xa5u) {
                all_b = 0;
                break;
            }
        }
        if (all_b)
            return 0;
    }
    return 1;
}

#ifndef HOST_TEST
#include <sys/sysctl.h>
#include <sys/user.h>
#include <ps5/kernel.h>
#include <ps5/mdbg.h>
#include "fg_runtime_blob.h"
#include "fg_shader_blob.h"
#include "fg_shaderx_blob.h"
/* Longer ones would be refused by fg_sh_lay in the console, and the new image would never come in: better no build at all. */
_Static_assert(sizeof(FG_INTER_CODE) <= FG_SH_LONGEST && sizeof(FG_INTER_PRE_CODE) <= FG_SH_LONGEST && sizeof(FG_FILL_CODE) <= FG_SH_LONGEST &&
               sizeof(FG_INTER_CODE) + sizeof(FG_INTER_PRE_CODE) + sizeof(FG_FILL_CODE) + 3u * 512u + FG_SH_PIECE * 4u <= FG_SH_CODE_END - FG_SH_CODE_OFF,
               "the shaders do not fit");

const struct fg_sh_src *fg_sh_sources(void) {
    static const struct fg_sh_src src[FG_SH_SRCS] = {
        { FG_INTER_CODE,     FG_INTER_LEN,     FG_INTER_VGPRS,     0u,              FG_INTER_RELEASED },
        { FG_INTER_PRE_CODE, FG_INTER_PRE_LEN, FG_INTER_PRE_VGPRS, 0u,              FG_INTER_PRE_RELEASED },
        { FG_FILL_CODE,      FG_FILL_LEN,      FG_FILL_VGPRS,      FG_FILL_PREPASS, FG_FILL_RELEASED },
    };
    return src;
}
_Static_assert(sizeof(FG_GRAB_CODE) == FG_SH_GRAB_LEN, "fg_grab.s goes on into the small pass right behind it");
const struct fg_sh_src *fg_sh_grab_source(void) {
    static const struct fg_sh_src src = { FG_GRAB_CODE, FG_GRAB_LEN, FG_GRAB_VGPRS, 0u, 1u };
    return &src;
}

uint64_t sceKernelGetTscFrequency(void);

static int ends_with_prx_only(const char *path) {
    size_t n = strlen(path);
    if (n < 5u)
        return 0;
    /* Must end with ".prx" and NOT ".sprx" */
    if (memcmp(path + n - 4u, ".prx", 4u) != 0)
        return 0;
    if (n >= 5u && path[n - 5u] == 's')
        return 0;
    return 1;
}

static int find_private_prx_cave(uint32_t pid, uint64_t base,
                                 const uint8_t *patched_blob, size_t blob_sz,
                                 size_t magic_off, uint64_t *out_va) {
    static const char *const PRIVATE_PRXS[] = {
        "libc.prx",
        "libSceFios2.prx",
        "libSceAgc.prx",
        "libSceAgcCore.prx",
        "libSceAgcDriver.prx",
        "libSceAudio3d.prx",
        "libSceNpToolkit2.prx",
        "libSceJobManager.prx",
        "libSceFiber.prx",
        "libSceUlt.prx",
        "libSceRazorCpu.prx",
        "libScePosixForWebkit.prx",
    };
    enum { N_PRXS = sizeof(PRIVATE_PRXS) / sizeof(PRIVATE_PRXS[0]) };
    uint64_t prx_bases[N_PRXS];
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vm_sz = 0, i;
    uint8_t *vm_buf = NULL, *ptr;
    uint8_t scan_buf[0x4000];
    uint64_t best_va = 0;
    size_t best_tail = 0;
    int best_clean = 0;
    char best_label[64];

    memset(prx_bases, 0, sizeof(prx_bases));
    memset(best_label, 0, sizeof(best_label));

    for (i = 0; i < N_PRXS; i++) {
        uint32_t h = 0;
        if (kernel_dynlib_handle((pid_t)pid, PRIVATE_PRXS[i], &h) == 0 && h != 0) {
            intptr_t mb = kernel_dynlib_mapbase_addr((pid_t)pid, h);
            if (mb > 0)
                prx_bases[i] = (uint64_t)mb;
        }
    }

    if (sysctl(mib, 4, NULL, &vm_sz, NULL, 0) != 0 || vm_sz == 0)
        return 0;
    vm_sz += vm_sz / 4u + 4096u;
    vm_buf = (uint8_t *)malloc(vm_sz);
    if (!vm_buf)
        return 0;
    if (sysctl(mib, 4, vm_buf, &vm_sz, NULL, 0) != 0) {
        free(vm_buf);
        return 0;
    }

    for (ptr = vm_buf; ptr + offsetof(struct kinfo_vmentry, kve_path) <= vm_buf + vm_sz;) {
        struct kinfo_vmentry *kv = (struct kinfo_vmentry *)ptr;
        char pbuf[256];
        const char *label = NULL;
        size_t path_off = offsetof(struct kinfo_vmentry, kve_path);
        uint64_t start, end, seg_sz;
        size_t scan_sz, clean_tail = 0, cand_off = 0;
        int reused = 0;

        if (kv->kve_structsize <= 0 || ptr + (size_t)kv->kve_structsize > vm_buf + vm_sz)
            break;
        ptr += (size_t)kv->kve_structsize;

        /* Allow prot=0x4 (PF_X without PF_R) for FPKG/FSELF private PRXs on FW 14.xx,
         * gated below by a safe read-only mdbg_copyout probe before scanning or writing. */
        if (!(kv->kve_protection & KVME_PROT_EXEC) ||
            (kv->kve_protection & KVME_PROT_WRITE) ||
            kv->kve_end <= kv->kve_start)
            continue;
        start = kv->kve_start;
        end = kv->kve_end;
        seg_sz = end - start;

        /* Skip eboot.bin itself (reserved for Pass 2 fallback). */
        if (base >= start && base < end)
            continue;

        pbuf[0] = '\0';
        if ((size_t)kv->kve_structsize > path_off) {
            size_t avail = (size_t)kv->kve_structsize - path_off;
            if (avail >= sizeof(pbuf))
                avail = sizeof(pbuf) - 1u;
            memcpy(pbuf, kv->kve_path, avail);
            pbuf[avail] = '\0';
        }

        /* STRICT SAFETY: never touch shared system libraries (.sprx / /system). */
        if (strstr(pbuf, "/system/") || strstr(pbuf, "/system_ex/") ||
            strstr(pbuf, "/system_tmp/") || strstr(pbuf, ".sprx"))
            continue;

        for (i = 0; i < N_PRXS; i++) {
            if (prx_bases[i] && start == prx_bases[i]) {
                label = PRIVATE_PRXS[i];
                break;
            }
        }
        if (!label && strstr(pbuf, "/app0/") && ends_with_prx_only(pbuf)) {
            const char *slash = strrchr(pbuf, '/');
            label = slash ? (slash + 1) : pbuf;
        }
        if (!label)
            continue;

        if (!(kv->kve_protection & KVME_PROT_READ) &&
            !prx_text_mdbg_readable(pid, start, seg_sz)) {
            logmsg("INFO", "exec_cave: skipping %s (prot=0x%x unreadable XOM)",
                   label, (unsigned)kv->kve_protection);
            continue;
        }

        scan_sz = (seg_sz > sizeof(scan_buf)) ? sizeof(scan_buf) : (size_t)seg_sz;
        memset(scan_buf, 0x5a, scan_sz);
        if (proc_read(pid, end - scan_sz, scan_buf, (uint32_t)scan_sz))
            continue;
        {
            size_t k;
            int untouched = 1;
            for (k = 0; k < scan_sz; k++) {
                if (scan_buf[k] != 0x5au) {
                    untouched = 0;
                    break;
                }
            }
            if (untouched) {
                logmsg("INFO", "exec_cave: skipping %s (prot=0x%x tail untouched XOM)",
                       label, (unsigned)kv->kve_protection);
                continue;
            }
        }

        if (fg_find_prx_tail_offset(scan_buf, scan_sz, patched_blob, blob_sz,
                                    magic_off, &cand_off, &clean_tail, &reused)) {
            uint64_t cand_va = (end - scan_sz) + cand_off;
            logmsg("INFO", "exec_cave: %s rx=[0x%llx..0x%llx] prot=0x%x (%llu KB) tail=%u B",
                   label, (unsigned long long)start, (unsigned long long)end,
                   (unsigned)kv->kve_protection,
                   (unsigned long long)(seg_sz / 1024ull), (unsigned)clean_tail);
            if (!reused) {
                if (!best_clean || clean_tail > best_tail) {
                    best_va = cand_va;
                    best_tail = clean_tail;
                    best_clean = 1;
                    snprintf(best_label, sizeof(best_label), "%s", label);
                }
            } else if (!best_clean) {
                best_va = cand_va;
                best_tail = blob_sz;
                snprintf(best_label, sizeof(best_label), "%s (reused)", label);
            }
        } else {
            logmsg("INFO", "exec_cave: %s rx=[0x%llx..0x%llx] prot=0x%x (%llu KB) tail=%u B",
                   label, (unsigned long long)start, (unsigned long long)end,
                   (unsigned)kv->kve_protection,
                   (unsigned long long)(seg_sz / 1024ull), (unsigned)clean_tail);
        }
    }

    free(vm_buf);
    if (best_va) {
        logmsg("OK", "exec_cave: selected private PRX %s @ 0x%llx (%u B, tail=%u B)",
               best_label, (unsigned long long)best_va,
               (unsigned)blob_sz, (unsigned)best_tail);
        *out_va = best_va;
        return 1;
    }
    return 0;
}

int find_clean_exec_cave(uint32_t pid, uint64_t base,
                         const uint8_t *patched_blob, size_t blob_sz,
                         size_t magic_off, uint64_t *out_va) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint8_t tail[FG_PASS2_END_RVA - FG_RT_CAVE_MIN_RVA];
    size_t tail_sz = (size_t)(prof->fg_pass2_end_rva - prof->fg_rt_cave_min_rva);
    uint32_t rva = 0;

    /* Pass 1 (preferred): game-private app0 PRX .text tail. Keeps eboot.bin's
     * .text tail clear for VI-Patch / other mods and removes the eboot cap. */
    if (find_private_prx_cave(pid, base, patched_blob, blob_sz, magic_off, out_va))
        return 1;

    /* Pass 2 (fallback): eboot.bin .text tail strictly below tc_cave_rva. */
    if (tail_sz > sizeof(tail))
        tail_sz = sizeof(tail);
    if (blob_sz == 0u || blob_sz > tail_sz)
        return 0;
    if (proc_read(pid, base + prof->fg_rt_cave_min_rva, tail, (uint32_t)tail_sz))
        return 0;
    if (fg_find_eboot_cave_rva(tail, tail_sz, patched_blob, blob_sz, magic_off, &rva)) {
        logmsg("OK", "exec_cave: fallback to eboot .text cave 0x%x (%u B)",
               rva, (unsigned)blob_sz);
        *out_va = base + rva;
        return 1;
    }
    return 0;
}

/* Verify that AGC_COMPUTE_GOT_RVA and AGC_SUBMIT_DCB_GOT_RVA resolve to distinct
 * executable addresses inside libSceAgcDriver.{sprx,prx} before modifying any
 * RELRO/ctx/cave memory. */
static int verify_agc_driver_addrs(uint32_t pid, uint64_t fn_compute, uint64_t fn_dcb) {
    uint32_t agcd_h = 0;
    uint64_t mod_base = 0;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vm_sz = 0;
    uint8_t *vm_buf = NULL, *ptr;
    int comp_ok = 0, dcb_ok = 0, matched_any = 0;

    if (!fn_compute || !fn_dcb || fn_compute == fn_dcb)
        return 0;

    if ((kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.sprx", &agcd_h) != 0 || agcd_h == 0) &&
        (kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.prx", &agcd_h) != 0 || agcd_h == 0))
        return 0;

    {
        intptr_t mb = kernel_dynlib_mapbase_addr((pid_t)pid, agcd_h);
        if (mb > 0)
            mod_base = (uint64_t)mb;
    }

    if (sysctl(mib, 4, NULL, &vm_sz, NULL, 0) != 0 || vm_sz == 0)
        return 0;
    vm_sz += vm_sz / 4u + 4096u;
    vm_buf = (uint8_t *)malloc(vm_sz);
    if (!vm_buf)
        return 0;
    if (sysctl(mib, 4, vm_buf, &vm_sz, NULL, 0) != 0) {
        free(vm_buf);
        return 0;
    }

    for (ptr = vm_buf; ptr + offsetof(struct kinfo_vmentry, kve_path) <= vm_buf + vm_sz;) {
        struct kinfo_vmentry *kv = (struct kinfo_vmentry *)ptr;
        char pbuf[256];
        size_t path_off = offsetof(struct kinfo_vmentry, kve_path);
        int is_mod;

        if (kv->kve_structsize <= 0 || ptr + (size_t)kv->kve_structsize > vm_buf + vm_sz)
            break;
        ptr += (size_t)kv->kve_structsize;

        if (!(kv->kve_protection & KVME_PROT_EXEC) || kv->kve_end <= kv->kve_start)
            continue;

        pbuf[0] = '\0';
        if ((size_t)kv->kve_structsize > path_off) {
            size_t avail = (size_t)kv->kve_structsize - path_off;
            if (avail >= sizeof(pbuf))
                avail = sizeof(pbuf) - 1u;
            memcpy(pbuf, kv->kve_path, avail);
            pbuf[avail] = '\0';
        }

        is_mod = (mod_base != 0ull && kv->kve_start == mod_base) ||
                 (strstr(pbuf, "libSceAgcDriver") != NULL);
        if (!is_mod)
            continue;
        matched_any = 1;
        if (fn_compute >= kv->kve_start && fn_compute < kv->kve_end)
            comp_ok = 1;
        if (fn_dcb >= kv->kve_start && fn_dcb < kv->kve_end)
            dcb_ok = 1;
    }

    /* Fallback if libSceAgcDriver has a leading non-exec segment before .text and
     * an empty kve_path: match the nearest executable segment above mod_base. */
    if (!matched_any && mod_base != 0ull) {
        uint64_t best_start = 0, best_end = 0;
        for (ptr = vm_buf; ptr + offsetof(struct kinfo_vmentry, kve_path) <= vm_buf + vm_sz;) {
            struct kinfo_vmentry *kv = (struct kinfo_vmentry *)ptr;
            if (kv->kve_structsize <= 0 || ptr + (size_t)kv->kve_structsize > vm_buf + vm_sz)
                break;
            ptr += (size_t)kv->kve_structsize;
            if (!(kv->kve_protection & KVME_PROT_EXEC) || kv->kve_end <= kv->kve_start)
                continue;
            if (kv->kve_start >= mod_base && kv->kve_start - mod_base <= 0x100000ull) {
                if (best_start == 0ull || kv->kve_start < best_start) {
                    best_start = kv->kve_start;
                    best_end = kv->kve_end;
                }
            }
        }
        if (best_start != 0ull) {
            if (fn_compute >= best_start && fn_compute < best_end)
                comp_ok = 1;
            if (fn_dcb >= best_start && fn_dcb < best_end)
                dcb_ok = 1;
        }
    }

    free(vm_buf);
    return (comp_ok && dcb_ok) ? 1 : 0;
}

int install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already, uint32_t output_res) {
    const struct vt_build_profile *prof = vt_profile_get();
    struct fg_rt_syms syms;
    struct fg_rt_ctx zero_ctx;
    uint8_t cur_syms[sizeof(syms)];
    uint8_t blob[sizeof(FG_RUNTIME_BLOB)];
    uint8_t cur_blob[sizeof(FG_RUNTIME_BLOB)];
    uint32_t vo_h = 0, kern_h = 0;
    size_t magic_off = (size_t)-1;
    uint64_t cave_va = 0;
    uint64_t cur_reg = 0, cur_flip = 0, cur_fst = 0;
    unsigned tries;
    int unfreezed = 0, sym_st;
    uint32_t out_w = (output_res == 1440u) ? 2560u : ((output_res == 1080u) ? 1920u : 3840u);
    uint32_t out_h = (output_res == 1440u) ? 1440u : ((output_res == 1080u) ? 1080u : 2160u);

    g_fg_cave_va = 0ull;
    g_fg_pad_hooked = 0;
    memset(&syms, 0, sizeof(syms));
    syms.magic = FG_CTX_MAGIC;
    syms.flags = 15u; /* bit0: buf2, bit1: dma, bit2: pace, bit3: RDNA2 CS blend */
    /* Store exact fg_rt_ctx VA in syms.base (XOM-safe multi-build addressing). */
    syms.base = base + prof->fg_rt_ctx_rva;
    syms.fn_taa2u_exec = base + prof->taa2u_exec_rva;
    syms.fn_pssr_exec = base + prof->pssr_exec_rva;
    syms.out_w = out_w;
    syms.out_h = out_h;
    syms.inv_out_w_bits = float_bits(1.0f / (float)out_w);
    syms.inv_out_h_bits = float_bits(1.0f / (float)out_h);
    syms.half_out_w_bits = float_bits(0.5f * (float)out_w);
    syms.half_out_h_bits = float_bits(0.5f * (float)out_h);
    syms.tsc_khz = (uint32_t)(sceKernelGetTscFrequency() / 1000ull);

    for (tries = 0; tries < FORCE120_SYM_TRIES; tries++) {
        vo_h = 0;
        if (kernel_dynlib_handle((pid_t)pid, "libSceVideoOut.sprx", &vo_h) == 0 && vo_h != 0) {
            syms.fn_reg_bufs2 = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutRegisterBuffers2");
            syms.fn_submit_flip = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutSubmitFlip");
            syms.fn_get_flip_st = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutGetFlipStatus");
            syms.fn_set_flip_rate = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutSetFlipRate");
            syms.fn_unreg_bufs = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutUnregisterBuffers");
            if (syms.fn_reg_bufs2 && syms.fn_submit_flip && syms.fn_get_flip_st &&
                !proc_read(pid, base + prof->vo_reg_bufs2_got_rva, (uint8_t *)&cur_reg, 8) &&
                !proc_read(pid, base + prof->vo_submit_flip_got_rva, (uint8_t *)&cur_flip, 8) &&
                !proc_read(pid, base + prof->vo_get_flip_status_got_rva, (uint8_t *)&cur_fst, 8) &&
                cur_reg != 0 && cur_flip != 0 && cur_fst != 0) {
                /* Re-attach fast-path: if already hooked, break immediately. */
                if ((cur_reg & 7ull) == 0ull &&
                    cur_flip == cur_reg - FG_ENTRY_REG_BUFS2 + FG_ENTRY_SUBMIT_FLIP)
                    break;
                /* Wait for ld-elf to also load libSceAgcDriver and relocate both AGC GOTs
                 * before re-freezing via SIGSTOP (critical when refresh_hz=60). */
                uint32_t agcd_h = 0;
                uint64_t cur_agc_c = 0, cur_agc_d = 0;
                int has_agcd =
                    (kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.sprx", &agcd_h) == 0 && agcd_h != 0) ||
                    (kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.prx", &agcd_h) == 0 && agcd_h != 0);
                if (has_agcd &&
                    !proc_read(pid, base + prof->agc_compute_got_rva, (uint8_t *)&cur_agc_c, 8) &&
                    !proc_read(pid, base + prof->agc_submit_dcb_got_rva, (uint8_t *)&cur_agc_d, 8) &&
                    cur_agc_c != 0 && cur_agc_d != 0)
                    break;
            }
        }
        if (*frozen) {
            kill((pid_t)pid, SIGCONT);
            *frozen = 0;
            unfreezed = 1;
        }
        if (kill((pid_t)pid, 0) != 0)
            return 0;
        usleep(FORCE120_SYM_USEC);
    }

    if (!syms.fn_reg_bufs2 || !syms.fn_submit_flip || !syms.fn_get_flip_st) {
        logmsg("WARN", "fg_rt: libSceVideoOut symbols not ready");
        return 0;
    }
    if (unfreezed && kill((pid_t)pid, SIGSTOP) == 0)
        *frozen = 1;

    if (proc_read(pid, base + prof->vo_reg_bufs2_got_rva, (uint8_t *)&cur_reg, 8) ||
        proc_read(pid, base + prof->vo_submit_flip_got_rva, (uint8_t *)&cur_flip, 8) ||
        proc_read(pid, base + prof->vo_get_flip_status_got_rva, (uint8_t *)&cur_fst, 8)) {
        logmsg("WARN", "fg_rt: failed to read VideoOut GOT slots");
        return 0;
    }
    if (cur_reg != 0ull && (cur_reg & 7ull) == 0ull &&
        cur_flip == cur_reg - FG_ENTRY_REG_BUFS2 + FG_ENTRY_SUBMIT_FLIP) {
        g_fg_cave_va = cur_reg - FG_ENTRY_REG_BUFS2;
        logmsg("OK", "fg_rt: already hooked at 0x%llx",
               (unsigned long long)g_fg_cave_va);
        *already = 1;
        return 1;
    }

    /* Validate all mandatory VideoOut GOT slots BEFORE touching RELRO/ctx/cave. */
    if (cur_reg != syms.fn_reg_bufs2 ||
        cur_flip != syms.fn_submit_flip ||
        cur_fst != syms.fn_get_flip_st) {
        logmsg("WARN", "fg_rt: VideoOut GOT mismatch before install "
               "(reg=0x%llx exp=0x%llx, flip=0x%llx exp=0x%llx, fst=0x%llx exp=0x%llx)",
               (unsigned long long)cur_reg, (unsigned long long)syms.fn_reg_bufs2,
               (unsigned long long)cur_flip, (unsigned long long)syms.fn_submit_flip,
               (unsigned long long)cur_fst, (unsigned long long)syms.fn_get_flip_st);
        return 0;
    }

    if (kernel_dynlib_handle((pid_t)pid, "libkernel.sprx", &kern_h) == 0 && kern_h != 0) {
        syms.fn_alloc_dmem = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelAllocateDirectMemory");
        syms.fn_map_dmem = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelMapDirectMemory");
        syms.fn_dmem_size = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelGetDirectMemorySize");
        syms.fn_proc_time_us = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelGetProcessTime");
        syms.fn_pth_create = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "scePthreadCreate");
        syms.fn_usleep = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelUsleep");
        memcpy(syms.thr_name, "fg_pace", 8);
    }
    {
        uint32_t pad_h = 0;
        if (kernel_dynlib_handle((pid_t)pid, "libScePad.sprx", &pad_h) == 0 && pad_h != 0)
            syms.fn_pad_read_state = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, pad_h, "scePadReadState");
    }
    if (proc_read(pid, base + prof->agc_compute_got_rva, (uint8_t *)&syms.fn_agc_compute, 8) ||
        proc_read(pid, base + prof->agc_submit_dcb_got_rva, (uint8_t *)&syms.fn_submit_dcb, 8)) {
        logmsg("WARN", "fg_rt: failed to read AGC GOT slots");
        return 0;
    }
    if (!verify_agc_driver_addrs(pid, syms.fn_agc_compute, syms.fn_submit_dcb)) {
        logmsg("WARN", "fg_rt: AGC GOT slots (compute=0x%llx dcb=0x%llx) failed libSceAgcDriver check",
               (unsigned long long)syms.fn_agc_compute, (unsigned long long)syms.fn_submit_dcb);
        return 0;
    }
    {
        uint32_t agc_h = 0;
        if (kernel_dynlib_handle((pid_t)pid, "libSceAgc.sprx", &agc_h) == 0 && agc_h != 0) {
            syms.fn_dcb_set_flip = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, agc_h, "sceAgcDcbSetFlip");
            if (!syms.fn_dcb_set_flip)
                syms.fn_dcb_set_flip = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, agc_h, "sceAgcAcbSetFlip");
        }
    }
    {
#include "fg_shader_blob.h"
        _Static_assert(sizeof(FG_SHADER_BLOB) <= sizeof(syms.shader_code),
                       "FG_SHADER_BLOB exceeds fg_rt_syms.shader_code");
        syms.shader_size = (uint32_t)sizeof(FG_SHADER_BLOB);
        memcpy(syms.shader_code, FG_SHADER_BLOB, sizeof(FG_SHADER_BLOB));
        logmsg("OK", "fg_rt: loaded PS5 Oberon gfx1013 MCFG shader (%u B, %ux%u)",
               (unsigned)syms.shader_size, out_w, out_h);
    }
    fg_fill_syms_tables(&syms);
    logmsg("INFO", "fg_rt: syms alloc=0x%llx map=0x%llx dsz=0x%llx time=0x%llx agc=0x%llx blob=%u B",
           (unsigned long long)syms.fn_alloc_dmem, (unsigned long long)syms.fn_map_dmem,
           (unsigned long long)syms.fn_dmem_size, (unsigned long long)syms.fn_proc_time_us,
           (unsigned long long)syms.fn_agc_compute, (unsigned)sizeof(FG_RUNTIME_BLOB));

    if (proc_read(pid, base + prof->fg_rt_syms_rva, cur_syms, (uint32_t)sizeof(cur_syms))) {
        logmsg("WARN", "fg_rt: could not read RELRO padding at 0x%x", prof->fg_rt_syms_rva);
        return 0;
    }
    sym_st = region_clean_or_matches(cur_syms, (const uint8_t *)&syms, sizeof(syms));
    if (sym_st < 0) {
        logmsg("WARN", "fg_rt: RELRO padding at 0x%x is not clean", prof->fg_rt_syms_rva);
        return 0;
    }

    memcpy(blob, FG_RUNTIME_BLOB, sizeof(blob));
    if (patch_fg_blob_base(blob, sizeof(blob), base + prof->fg_rt_syms_rva, &magic_off) != 1) {
        logmsg("WARN", "fg_rt: failed to relocate blob (expected 1 magic) for syms VA 0x%llx",
               (unsigned long long)(base + prof->fg_rt_syms_rva));
        return 0;
    }

    if (!find_clean_exec_cave(pid, base, blob, sizeof(blob), magic_off, &cave_va)) {
        logmsg("WARN", "fg_rt: no clean PF_X cave found for %u B blob",
               (unsigned)sizeof(blob));
        return 0;
    }

    logmsg("OK", "fg_rt: using PF_X cave 0x%llx (%u B)",
           (unsigned long long)cave_va, (unsigned)sizeof(blob));

    if (sym_st == 0) {
        if (proc_write(pid, base + prof->fg_rt_syms_rva, (const uint8_t *)&syms, (uint32_t)sizeof(syms)) ||
            proc_read(pid, base + prof->fg_rt_syms_rva, cur_syms, (uint32_t)sizeof(cur_syms)) ||
            memcmp(cur_syms, &syms, sizeof(syms))) {
            logmsg("WARN", "fg_rt: RELRO syms write failed");
            return 0;
        }
    }
    memset(&zero_ctx, 0, sizeof(zero_ctx));
    if (proc_write(pid, base + prof->fg_rt_ctx_rva, (const uint8_t *)&zero_ctx, (uint32_t)sizeof(zero_ctx))) {
        logmsg("WARN", "fg_rt: ctx zero write failed at 0x%x", prof->fg_rt_ctx_rva);
        return 0;
    }

    /* Skip redundant proc_write onto live cave when it already matches our blob. */
    if (proc_read(pid, cave_va, cur_blob, (uint32_t)sizeof(cur_blob)) ||
        region_clean_or_matches(cur_blob, blob, sizeof(blob)) != 1) {
        if (proc_write(pid, cave_va, blob, (uint32_t)sizeof(blob)) ||
            proc_read(pid, cave_va, cur_blob, (uint32_t)sizeof(cur_blob)) ||
            memcmp(cur_blob, blob, sizeof(blob))) {
            logmsg("WARN", "fg_rt: blob write failed at 0x%llx", (unsigned long long)cave_va);
            return 0;
        }
    }

    if (!fg_commit_vo_gots(pid, base, cave_va, &syms))
        return 0;

    if (syms.fn_submit_dcb) {
        uint64_t cur_dcb = 0;
        uint64_t hook_dcb = cave_va + FG_ENTRY_SUBMIT_DCB;
        if (!proc_read(pid, base + prof->agc_submit_dcb_got_rva, (uint8_t *)&cur_dcb, 8) &&
            cur_dcb == syms.fn_submit_dcb) {
            if (hook_got_slot(pid, base + prof->agc_submit_dcb_got_rva, syms.fn_submit_dcb, hook_dcb))
                logmsg("OK", "fg_rt: hooked SubmitDcb -> 0x%llx (read-only probe)",
                       (unsigned long long)hook_dcb);
            else
                logmsg("WARN", "fg_rt: SubmitDcb GOT hook failed (rolled back)");
        }
    }

    if (syms.fn_dcb_set_flip) {
        uint64_t hook_sf = cave_va + FG_ENTRY_DCB_SET_FLIP;
        uint64_t page[512];
        uint32_t rva;
        int hooked = 0;
        for (rva = prof->got_start_rva; rva < prof->got_end_rva && !hooked; rva += sizeof(page)) {
            uint32_t chunk = (prof->got_end_rva - rva < sizeof(page))
                             ? (prof->got_end_rva - rva) : (uint32_t)sizeof(page);
            if (proc_read(pid, base + rva, (uint8_t *)page, chunk))
                continue;
            uint32_t i, n = chunk / 8u;
            for (i = 0; i < n; i++) {
                if (page[i] == hook_sf) {
                    hooked = 1;
                    break;
                }
                if (page[i] == syms.fn_dcb_set_flip) {
                    uint32_t slot = rva + i * 8u;
                    if (hook_got_slot(pid, base + slot, syms.fn_dcb_set_flip, hook_sf)) {
                        logmsg("OK", "fg_rt: hooked sceAgcDcbSetFlip GOT 0x%x -> 0x%llx",
                               slot, (unsigned long long)hook_sf);
                        hooked = 1;
                        break;
                    }
                    logmsg("WARN", "fg_rt: sceAgcDcbSetFlip GOT 0x%x hook failed (rolled back)", slot);
                }
            }
        }
        if (!hooked)
            logmsg("INFO", "fg_rt: sceAgcDcbSetFlip sym=0x%llx (not in eboot GOT)",
                   (unsigned long long)syms.fn_dcb_set_flip);
    }

    g_fg_cave_va = cave_va;
    if (syms.fn_pad_read_state)
        fg_hook_pad_got_slots(pid, base, cave_va, syms.fn_pad_read_state, 0ull);
    return 1;
}

static int try_hook_pad_atw(uint32_t pid, uint64_t base) {
    uint32_t pad_h = 0;
    uint64_t fn_rs = 0, fn_rd = 0;

    if (!g_fg_cave_va)
        return 0;
    if (g_fg_pad_hooked)
        return 1;
    if (kernel_dynlib_handle((pid_t)pid, "libScePad.sprx", &pad_h) == 0 && pad_h != 0) {
        fn_rs = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, pad_h, "scePadReadState");
        fn_rd = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, pad_h, "scePadRead");
    }
    return fg_hook_pad_got_slots(pid, base, g_fg_cave_va, fn_rs, fn_rd);
}

int try_hook_pad_shortcut(uint32_t pid, uint64_t base) {
    const struct vt_build_profile *prof = vt_profile_get();
    static uint32_t s_last_pid = 0;
    static unsigned s_tries = 0;
    uint32_t pad_h = 0;
    uint64_t fn_rs = 0;
    uint64_t page[512];
    uint32_t rva;
    uint8_t stub[48], cur_cave[48];
    int cave_st;

    if (pid != s_last_pid) {
        s_last_pid = pid;
        s_tries = 0;
    }
    if (g_fg_cave_va)
        return 1; /* FG runtime already hooks scePadReadState and writes VT_PAD_BTN_RVA */
    if (++s_tries > 10u) {
        if (s_tries == 11u)
            logmsg("INFO", "shortcuts: scePadReadState GOT slot not found after 10 tries, stopping scan");
        return 1;
    }
    if (kernel_dynlib_handle((pid_t)pid, "libScePad.sprx", &pad_h) != 0 || pad_h == 0)
        return 0;
    fn_rs = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, pad_h, "scePadReadState");
    if (!fn_rs)
        return 0;

    build_pad_btn_stub(stub, fn_rs, base + prof->vt_pad_btn_rva);
    if (proc_read(pid, base + prof->pad_cave_rva, cur_cave, sizeof(cur_cave)))
        return 0;
    cave_st = region_clean_or_matches(cur_cave, stub, sizeof(stub));
    if (cave_st < 0)
        return 0;
    if (cave_st == 0) {
        if (proc_write(pid, base + prof->pad_cave_rva, stub, sizeof(stub)) ||
            proc_read(pid, base + prof->pad_cave_rva, cur_cave, sizeof(cur_cave)) ||
            memcmp(cur_cave, stub, sizeof(stub)) != 0)
            return 0;
    }

    uint64_t hook_va = base + prof->pad_cave_rva;
    for (rva = prof->got_start_rva; rva < prof->got_end_rva; rva += sizeof(page)) {
        uint32_t chunk = (prof->got_end_rva - rva < sizeof(page))
                         ? (prof->got_end_rva - rva) : (uint32_t)sizeof(page);
        if (proc_read(pid, base + rva, (uint8_t *)page, chunk))
            continue;
        for (uint32_t i = 0; i < chunk / 8u; i++) {
            if (page[i] == hook_va)
                return 1;
            if (page[i] == fn_rs) {
                uint64_t slot = base + rva + (uint64_t)i * 8u;
                if (hook_got_slot(pid, slot, fn_rs, hook_va)) {
                    logmsg("OK", "shortcuts: hooked scePadReadState GOT 0x%x -> 0x%llx",
                           rva + i * 8u, (unsigned long long)hook_va);
                    return 1;
                }
            }
        }
    }
    return 0;
}

void hook_fg_rt_upscalers(uint32_t pid, uint64_t base) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t cave_va = g_fg_cave_va;
    uint64_t hook_taa = 0, hook_pssr = 0;
    uint64_t cur_taa = 0, cur_pssr = 0;
    unsigned t;

    if (cave_va) {
        hook_taa  = cave_va + FG_ENTRY_TAA2U_EXEC;
        hook_pssr = cave_va + FG_ENTRY_PSSR_EXEC;
    } else {
        /* FG is OFF: install a 64-byte pass-through counter stub so Pause/Map 120 FPS
         * can reliably detect 3D upscaler pause/resume in VRR LFC and native modes. */
        uint8_t stub[64], cur_cave[64];
        uint64_t cnt_va = base + prof->fg_rt_ctx_rva + offsetof(struct fg_rt_ctx, exec_count);
        int cave_st;
        build_exec_cnt_stub(stub,      cnt_va, base + prof->taa2u_exec_rva);
        build_exec_cnt_stub(stub + 32, cnt_va, base + prof->pssr_exec_rva);
        if (proc_read(pid, base + prof->pause120_cave_rva, cur_cave, sizeof(cur_cave)))
            return;
        cave_st = region_clean_or_matches(cur_cave, stub, sizeof(stub));
        if (cave_st < 0)
            return;
        if (cave_st == 0) {
            if (proc_write(pid, base + prof->pause120_cave_rva, stub, sizeof(stub)) ||
                proc_read(pid, base + prof->pause120_cave_rva, cur_cave, sizeof(cur_cave)) ||
                memcmp(cur_cave, stub, sizeof(stub)) != 0)
                return;
        }
        hook_taa  = base + prof->pause120_cave_rva;
        hook_pssr = base + prof->pause120_cave_rva + 32u;
    }

    for (t = 0; t < FG_RT_REL_TRIES; t++) {
        if (kill((pid_t)pid, 0) != 0)
            return;
        if (!proc_read(pid, base + prof->taa2u_exec_vtable_rva, (uint8_t *)&cur_taa, 8) &&
            !proc_read(pid, base + prof->pssr_exec_vtable_rva, (uint8_t *)&cur_pssr, 8) &&
            cur_taa != 0 && cur_pssr != 0)
            break;
        usleep(FG_RT_REL_USEC);
    }

    if (cur_taa == base + prof->taa2u_exec_rva &&
        hook_got_slot(pid, base + prof->taa2u_exec_vtable_rva, base + prof->taa2u_exec_rva, hook_taa))
        logmsg("OK", "%s: hooked TAA2U::Execute -> 0x%llx",
               cave_va ? "fg_rt" : "pause120", (unsigned long long)hook_taa);

    if (cur_pssr == base + prof->pssr_exec_rva &&
        hook_got_slot(pid, base + prof->pssr_exec_vtable_rva, base + prof->pssr_exec_rva, hook_pssr))
        logmsg("OK", "%s: hooked PSSR::Execute -> 0x%llx",
               cave_va ? "fg_rt" : "pause120", (unsigned long long)hook_pssr);

    if (cave_va)
        try_hook_pad_atw(pid, base);
}

static int try_hook_dcb_set_flip(uint32_t pid, uint64_t base, uint64_t fg_buf_va) {
    const struct vt_build_profile *prof = vt_profile_get();
    static const char *const names[] = {
        "sceAgcDcbSetFlip", "sceAgcAcbSetFlip", "sceAgcSetFlip"
    };
    uint32_t agc_h = 0;
    uint64_t fn = 0, hook_sf;
    uint64_t page[512];
    uint32_t rva;
    size_t ni;

    if (!g_fg_cave_va || !fg_buf_va)
        return 0;
    if (kernel_dynlib_handle((pid_t)pid, "libSceAgc.sprx", &agc_h) != 0 || !agc_h)
        return 0;
    for (ni = 0; ni < sizeof(names) / sizeof(names[0]); ni++) {
        fn = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, agc_h, names[ni]);
        if (fn)
            break;
    }
    if (!fn) {
        logmsg("INFO", "fg_rt: libSceAgc.sprx loaded (0x%x), no sceAgc*SetFlip sym", agc_h);
        return 1; /* stop retrying */
    }
    if (proc_write(pid, fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF +
                   offsetof(struct fg_pace_ctl, fn_dcb_set_flip),
                   (const uint8_t *)&fn, 8))
        return 0;

    hook_sf = g_fg_cave_va + FG_ENTRY_DCB_SET_FLIP;
    for (rva = prof->got_start_rva; rva < prof->got_end_rva; rva += sizeof(page)) {
        uint32_t chunk = (prof->got_end_rva - rva < sizeof(page))
                         ? (prof->got_end_rva - rva) : (uint32_t)sizeof(page);
        if (proc_read(pid, base + rva, (uint8_t *)page, chunk))
            continue;
        uint32_t i, n = chunk / 8u;
        for (i = 0; i < n; i++) {
            if (page[i] == hook_sf)
                return 1;
            if (page[i] == fn) {
                uint32_t slot = rva + i * 8u;
                if (hook_got_slot(pid, base + slot, fn, hook_sf)) {
                    logmsg("OK", "fg_rt: hooked %s GOT 0x%x -> 0x%llx (late)",
                           names[ni], slot, (unsigned long long)hook_sf);
                    return 1;
                }
                logmsg("WARN", "fg_rt: %s GOT 0x%x hook failed (rolled back)", names[ni], slot);
                return 0;
            }
        }
    }
    logmsg("INFO", "fg_rt: %s sym=0x%llx (not in eboot GOT)", names[ni], (unsigned long long)fn);
    return 1;
}

void wait_and_dump_fg_runtime(uint32_t pid, uint64_t base, uint32_t weather_fix) {
    const struct vt_build_profile *prof = vt_profile_get();
    struct fg_rt_ctx ctx;
    unsigned t, pad_tries = 0, sf_tries = 0;
    int exited = 0;
    int pad_hooked = g_fg_pad_hooked || (g_xom_data_va != 0ull);
    int sf_hooked  = (g_xom_data_va != 0ull);

    memset(&ctx, 0, sizeof(ctx));
    for (t = 0; t < FG_RT_WAIT_TRIES * 2u; t++) {
        if (kill((pid_t)pid, 0) != 0) {
            exited = 1;
            break;
        }
        if (!proc_read(pid, base + prof->fg_rt_ctx_rva, (uint8_t *)&ctx, (uint32_t)sizeof(ctx))) {
            /* 500 ms gate (25 * 20 ms) + 10-try cap on late GOT scans */
            if (!pad_hooked && ctx.exec_count >= 10u && (t % 25u) == 0u) {
                pad_hooked = try_hook_pad_atw(pid, base);
                if (!pad_hooked && ++pad_tries >= 10u) {
                    logmsg("INFO", "fg_rt: scePadReadState GOT not found after 10 tries, stopping scan");
                    pad_hooked = 1;
                }
            }
            if (!sf_hooked && ctx.exec_count >= 10u && ctx.fg_buf_va != 0ull && (t % 25u) == 0u) {
                sf_hooked = try_hook_dcb_set_flip(pid, base, ctx.fg_buf_va);
                if (!sf_hooked && ++sf_tries >= 10u) {
                    logmsg("INFO", "fg_rt: sceAgcDcbSetFlip GOT not found after 10 tries, stopping scan");
                    sf_hooked = 1;
                }
            }
            if (ctx.exec_count >= 920u)
                break;
        }
        /* Keep Web UI responsive during the 60s FG telemetry warmup */
        vt_bridge_poll((int)(FG_RT_WAIT_USEC / 1000u));
    }

    if (exited)
        logmsg("WARN", "fg_rt: game exited during wait (last snapshot below)");

    logmsg("OK", "fg_rt: cave=0x%llx flips=%u execs=%u mode=%u (%s) dt=%u us avg=%u us buf_mask=0x%x",
           (unsigned long long)g_fg_cave_va, ctx.flip_count, ctx.exec_count, ctx.exec_mode,
           ctx.exec_mode == 6u ? "TAA2U" : (ctx.exec_mode == 5u ? "PSSR" : "?"),
           ctx.last_dt_us, ctx.avg_dt_us, ctx.buf_idx_mask);
    logmsg("INFO", "fg_rt: vo_handle=%d swap[0]=0x%llx swap[1]=0x%llx reg_state=0x%x",
           ctx.vo_handle, (unsigned long long)ctx.swap_bufs[0],
           (unsigned long long)ctx.swap_bufs[1], ctx.reg_state);
    logmsg("OK", "fg_rt: buf[2..3] alloc_rc=0x%x map_rc=0x%x reg_rc=0x%x va=0x%llx phys=0x%llx",
           (unsigned)ctx.fg_alloc_rc, (unsigned)ctx.fg_map_rc, (unsigned)ctx.fg_buf_rc,
           (unsigned long long)ctx.fg_buf_va, (unsigned long long)ctx.fg_buf_phys);
    logmsg("INFO", "fg_rt: flip_st_rc=0x%x count=%llu proc_t=%llu flipArg=%lld curBuf=%d pending=%d",
           (unsigned)ctx.flip_st_rc,
           (unsigned long long)ctx.flip_st_raw[0],
           (unsigned long long)ctx.flip_st_raw[1],
           (long long)ctx.flip_st_raw[3],
           (int)(ctx.flip_st_raw[7] & 0xffffffffu),
           (int)(ctx.flip_st_raw[6] >> 32));
    logmsg("OK", "fg_rt: rate=%d flip_rc=0x%x saw_buf2=%u pace thr_rc=0x%x gpu_rc=0x%x fg_flips=%u skips=%u seq=%u/%u",
           ctx.game_flip_rate, (unsigned)ctx.test_flip_rc, ctx.saw_buf2,
           (unsigned)ctx.pace_thr_rc, (unsigned)ctx.gpu_rc1,
           ctx.fg_flip_cnt, ctx.fg_skip_cnt, ctx.gpu_done_seq, ctx.pending_seq);
    if (ctx.fg_buf_va) {
        struct fg_pace_ctl sched;
        memset(&sched, 0, sizeof(sched));
        if (!proc_read(pid, ctx.fg_buf_va + FG_SCRATCH_OFF + FG_SCHED_OFF,
                       (uint8_t *)&sched, (uint32_t)sizeof(sched))) {
            logmsg("OK", "fg_rt: hw_sched real_flips=%u paced_us=%u last_real_us=%llu skip_why=(fence=%u gap=%u late=%u pend=%u rc=%u)",
                   sched.real_flips, sched.paced_frame_us,
                   (unsigned long long)sched.last_real_us,
                   sched.skip_fence, sched.skip_gap, sched.skip_late,
                   sched.skip_pend, sched.skip_rc);
            logmsg("OK", "fg_rt: atw pad_calls=%u h=%d stick=(%d,%d) calib=%u sens=(%.1f,%.1f)",
                   sched.pad_calls, sched.pad_handle, sched.pad_rx, sched.pad_ry,
                   sched.atw_calib_n,
                   (double)sched.atw_sens_x_q8 / 256.0,
                   (double)sched.atw_sens_y_q8 / 256.0);
            struct fg_jit jit;
            memset(&jit, 0, sizeof(jit));
            if (!proc_read(pid, ctx.fg_buf_va + FG_SCRATCH_OFF + FG_JIT_OFF, (uint8_t *)&jit, (uint32_t)sizeof(jit)))
                logmsg("OK", "fg_rt: input lag=%u us (pad->screen%s) wait=%u slack=%d gpu=%u us on=%u lock=%u rest=%u late=%u fails=%u",
                       jit.proved ? jit.lag_us : 0u, jit.proved ? "" : ", not confirmed yet", jit.sleep_us, jit.slack_us,
                       jit.busy_us, jit.on, jit.lock, jit.rest, jit.late, jit.fails);
            if (sched.sf_calls) {
                struct fg_rt_ctrl ctrl;
                const char *mstr = "Low-Latency";
                memset(&ctrl, 0, sizeof(ctrl));
                uint64_t ctrl_va = g_xom_data_va ? (g_xom_data_va + XOM_FG_CTRL_PAGE_OFF)
                                                 : (base + prof->fg_rt_ctrl_rva);
                if (!proc_read(pid, ctrl_va, (uint8_t *)&ctrl, (uint32_t)sizeof(ctrl))) {
                    if (ctrl.fg_mode == 1u) mstr = "Smooth 2x";
                    else if (ctrl.fg_mode == 2u) mstr = "Smooth 3x";
                    else if (ctrl.fg_mode == 3u) mstr = "MOTION 2x";
                }
                uint32_t done_idx = (sched.held_head ? (sched.held_head - 1u) : 0u) & 3u;
                logmsg("INFO", "fg_rt: setflip calls=%u dcb=%u q=%u/%u eop=0x%llx:0x%x (%s)",
                       sched.sf_calls, sched.dcb_calls, sched.held_head, sched.held_tail,
                       (unsigned long long)sched.held_q[done_idx].eop_va,
                       sched.held_q[done_idx].eop_val, mstr);
            }
        }
        uint32_t vel_td[8];
        memset(vel_td, 0, sizeof(vel_td));
        if (!proc_read(pid, ctx.fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, (uint8_t *)vel_td, (uint32_t)sizeof(vel_td))) {
            uint32_t vw = vel_td[0] ? ((((vel_td[2] & 0xfffu) << 2) | ((vel_td[1] >> 30) & 3u)) + 1u) : 0u;
            uint32_t vh = vel_td[0] ? (((vel_td[2] >> 14) & 0x3fffu) + 1u) : 0u;
            logmsg("OK", "fg_rt: T# vel @+0x01fe0180 (%ux%u) swap=%ux%u (%s): %08x %08x %08x %08x %08x %08x %08x %08x",
                   vw, vh, (unsigned)(ctx.swap_w ? ctx.swap_w : 3840u), (unsigned)(ctx.swap_h ? ctx.swap_h : 2160u),
                   (ctx.reg_state & FG_BUFFER_UNSUPPORTED) ? "unsupported" :
                   !(ctx.reg_state & FG_BUFFER_REGISTERED) ? "pending" :
                   (ctx.reg_state & FG_BUFFER_SDR) ? "SDR" : "HDR",
                   vel_td[0], vel_td[1], vel_td[2], vel_td[3],
                   vel_td[4], vel_td[5], vel_td[6], vel_td[7]);
        }
        uint32_t dep_td[8];
        memset(dep_td, 0, sizeof(dep_td));
        if (!proc_read(pid, ctx.fg_buf_va + FG_SCRATCH_OFF + FG_DEP_TD_OFF, (uint8_t *)dep_td, (uint32_t)sizeof(dep_td)) &&
            dep_td[0] != 0u) {
            uint32_t dw = (((dep_td[2] & 0xfffu) << 2) | ((dep_td[1] >> 30) & 3u)) + 1u;
            uint32_t dh = ((dep_td[2] >> 14) & 0x3fffu) + 1u;
            logmsg("OK", "fg_rt: T# depth @+0x01fe01a0 (%ux%u): %08x %08x %08x %08x",
                   dw, dh, dep_td[0], dep_td[1], dep_td[2], dep_td[3]);
        }
        if (ctx.swap_bufs[0] && ctx.swap_bufs[1]) {
            uint64_t mid_off = (ctx.swap_w == 1920u) ? 0x00200000ull :
                               (ctx.swap_w == 2560u) ? 0x00400000ull : 0x00a00000ull;
            uint32_t s0[16], s1[16], b2[16];
            if (!proc_read(pid, ctx.swap_bufs[0] + mid_off, (uint8_t *)s0, sizeof(s0)) &&
                !proc_read(pid, ctx.swap_bufs[1] + mid_off, (uint8_t *)s1, sizeof(s1)) &&
                !proc_read(pid, ctx.fg_buf_va    + mid_off, (uint8_t *)b2, sizeof(b2))) {
                int nz = 0, eq0 = 0, eq1 = 0, s01 = 0, k;
                for (k = 0; k < 16; k++) {
                    if (b2[k] != 0u) nz++;
                    if (b2[k] == s0[k]) eq0++;
                    if (b2[k] == s1[k]) eq1++;
                    if (s0[k] == s1[k]) s01++;
                }
                logmsg("INFO", "fg_rt: mid_px nz=%d/16 eq0=%d eq1=%d s01=%d s0=%08x,%08x s1=%08x,%08x b2=%08x,%08x",
                       nz, eq0, eq1, s01, s0[0], s0[1], s1[0], s1[1], b2[0], b2[1]);
            }
        }
        {
            float dbg[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            if (!proc_read(pid, ctx.fg_buf_va + FG_SCRATCH_OFF + FG_DESC0_OFF + 0xd0ull,
                           (uint8_t *)dbg, sizeof(dbg))) {
                logmsg("INFO", "fg_rt: dbg_mid(1600,1000) raw_mv=(%.2f,%.2f) diff_p=%.3f conf=%.2f",
                       (double)dbg[0], (double)dbg[1], (double)dbg[2], (double)dbg[3]);
            }
        }
    }
    if (weather_fix && prof->fg_weather_state_rva) {
        int32_t w[28];
        memset(w, 0, sizeof(w));
        if (!proc_read(pid, base + prof->fg_weather_state_rva, (uint8_t *)w, (uint32_t)sizeof(w))) {
            float interp = 0.0f, t_interp = 0.0f, t_dur = 0.0f, t_el = 0.0f;
            memcpy(&interp, &w[2], 4);
            memcpy(&t_interp, &w[24], 4);
            memcpy(&t_dur, &w[25], 4);
            memcpy(&t_el, &w[26], 4);
            logmsg("INFO", "weather_fix: prev=%d next=%d interp=%.2f force=%d ovr=%d cyc=%d->%d t=%.2f (%.1f/%.1fs)",
                   w[0], w[1], (double)interp, w[3], w[5], w[22], w[23],
                   (double)t_interp, (double)t_el, (double)t_dur);
        }
    }
}

/* ============================================================================
 * Stage 3: Retail XOM FrameGen Installer, Upscaler Hooker, Watchdog & Unhook
 * ============================================================================ */
#include <sys/mman.h>
#include <sys/syscall.h>

static uint32_t xom_scan_got_in_relro(uint32_t pid, uint64_t base,
                                      uint32_t start_rva, uint32_t end_rva,
                                      uint64_t target_fn) {
    uint64_t page[512];
    uint32_t rva;
    if (!target_fn)
        return 0u;
    for (rva = start_rva; rva < end_rva; rva += (uint32_t)sizeof(page)) {
        uint32_t chunk = (end_rva - rva < (uint32_t)sizeof(page))
                         ? (end_rva - rva) : (uint32_t)sizeof(page);
        if (proc_read(pid, base + rva, (uint8_t *)page, chunk))
            continue;
        for (uint32_t i = 0u; i < chunk / 8u; i++) {
            if (page[i] == target_fn)
                return rva + i * 8u;
        }
    }
    return 0u;
}

/* Read live registered swapchain buffers (swap_bufs[0..1]) and the exact 80-byte
 * SceVideoOutBufferAttribute2 directly from libSceVideoOut.sprx's RW .data segment.
 * 100% read-only (prot=0x3 only), zero hardcoded firmware offsets, zero .text reads. */
static int xom_probe_live_swapchain(uint32_t pid, uint64_t *out_b0, uint64_t *out_b1,
                                    uint8_t out_attr[80], uint16_t *out_w, uint16_t *out_h) {
    uint32_t vo_h = 0;
    uint64_t vo_base = 0;
    int vmib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vsz = 0;
    uint8_t *vbuf = NULL;
    uint64_t b0 = 0, b1 = 0;
    uint16_t w = 0, h = 0;
    int have_bufs = 0, have_attr = 0;

    if (kernel_dynlib_handle((pid_t)pid, "libSceVideoOut.sprx", &vo_h) != 0 || !vo_h)
        return 0;
    vo_base = (uint64_t)kernel_dynlib_mapbase_addr((pid_t)pid, vo_h);
    if (!vo_base)
        return 0;

    if (sysctl(vmib, 4, NULL, &vsz, NULL, 0) != 0 || vsz == 0)
        return 0;
    vsz += vsz / 4u + 4096u;
    vbuf = (uint8_t *)malloc(vsz);
    if (!vbuf)
        return 0;
    if (sysctl(vmib, 4, vbuf, &vsz, NULL, 0) != 0) {
        free(vbuf);
        return 0;
    }

    for (uint8_t *p = vbuf; p + sizeof(struct kinfo_vmentry) <= vbuf + vsz; ) {
        struct kinfo_vmentry *kv = (struct kinfo_vmentry *)p;
        if (kv->kve_structsize <= 0) break;
        p += kv->kve_structsize;
        if (kv->kve_protection != 3u) continue; /* STRICTLY rw- only */
        if (kv->kve_start < vo_base || kv->kve_start >= vo_base + 0x200000ull) continue;
        size_t len = (size_t)(kv->kve_end - kv->kve_start);
        if (len == 0 || len > 0x40000u) continue;
        uint8_t *mem = (uint8_t *)malloc(len);
        if (!mem) continue;
        if (proc_read(pid, kv->kve_start, mem, (uint32_t)len) == 0) {
            for (size_t off = 0; off + 0x28u <= len && !have_bufs; off += 8u) {
                uint64_t q0 = 0, q1 = 0;
                memcpy(&q0, mem + off, 8);
                memcpy(&q1, mem + off + 0x20u, 8);
                if (q0 >= 0x100000000ull && q0 < 0x10000000000ull && (q0 & 0xffffull) == 0ull &&
                    q1 >= 0x100000000ull && q1 < 0x10000000000ull && (q1 & 0xffffull) == 0ull &&
                    q1 > q0) {
                    uint64_t diff = q1 - q0;
                    if (diff >= 0x00400000ull && diff <= 0x02400000ull) {
                        b0 = q0;
                        b1 = q1;
                        have_bufs = 1;
                    }
                }
            }
            for (size_t off = 0; off + 80u <= len && !have_attr; off += 4u) {
                uint32_t aw = 0, ah = 0, ap = 0;
                memcpy(&aw, mem + off + 0x0cu, 4);
                memcpy(&ah, mem + off + 0x10u, 4);
                memcpy(&ap, mem + off + 0x14u, 4);
                uint8_t fmt_hi = mem[off + 0x27u];
                if (((aw == 3840u && ah == 2160u) ||
                     (aw == 2560u && ah == 1440u) ||
                     (aw == 1920u && ah == 1080u)) &&
                    ap == aw && (fmt_hi == 0x80u || fmt_hi == 0x81u)) {
                    /* Match sceVideoOutSetBufferAttribute2 byte-for-byte:
                     * +0x0c=width, +0x10=height, +0x14=0 (reserved!), +0x20=pixelFormat64. */
                    memset(out_attr, 0, 80u);
                    memcpy(out_attr + 0x0cu, &aw, 4u);
                    memcpy(out_attr + 0x10u, &ah, 4u);
                    memcpy(out_attr + 0x20u, mem + off + 0x20u, 8u);
                    w = (uint16_t)aw;
                    h = (uint16_t)ah;
                    have_attr = 1;
                }
            }
        }
        free(mem);
        if (have_bufs && have_attr) break;
    }
    free(vbuf);

    if (have_bufs && have_attr) {
        *out_b0 = b0;
        *out_b1 = b1;
        *out_w  = w;
        *out_h  = h;
        return 1;
    }
    return 0;
}

/* Fallback for already-open Base PS5 sessions where all 12,438 MiB Direct Memory
 * is reserved by RAGE heaps: locate Base PS5 Heap #3 (475 MiB, type=4 GPU+CPU
 * Direct Memory, <1 MiB used) and verify ALL 68 MiB at its tail (4 MiB guard +
 * 64 MiB 2MB-aligned dual-buffer region) are 100.000% zero before allowing use. */
static int xom_probe_unused_heap3_64m(uint32_t pid, uint64_t *out_va) {
    int vmib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vsz = 0;
    uint8_t *vbuf = NULL;
    uint64_t cand_va = 0ull;

    if (out_va) *out_va = 0ull;
    if (sysctl(vmib, 4, NULL, &vsz, NULL, 0) != 0 || vsz == 0)
        return 0;
    vsz += vsz / 4u + 4096u;
    vbuf = (uint8_t *)malloc(vsz);
    if (!vbuf)
        return 0;
    if (sysctl(vmib, 4, vbuf, &vsz, NULL, 0) != 0) {
        free(vbuf);
        return 0;
    }
    for (uint8_t *p = vbuf; p + sizeof(struct kinfo_vmentry) <= vbuf + vsz; ) {
        struct kinfo_vmentry *kv = (struct kinfo_vmentry *)p;
        if (kv->kve_structsize <= 0) break;
        p += kv->kve_structsize;
        uint64_t sz = kv->kve_end - kv->kve_start;
        /* Match Base PS5 Heap #3 (475 MiB) or shrunk Heap #3 (411 or 363 MiB), type=4 Direct Memory */
        if (kv->kve_type == 4 && kv->kve_protection == 3u &&
            kv->kve_start >= 0x1000000000ull && kv->kve_start < 0x1200000000ull &&
            sz >= 0x16000000ull && sz <= 0x20000000ull) {
            cand_va = (kv->kve_end - 0x04000000ull) & ~0x1fffffull;
            if (cand_va >= kv->kve_start + 0x04000000ull &&
                cand_va + 0x04000000ull <= kv->kve_end)
                break;
            cand_va = 0ull;
        }
    }
    free(vbuf);
    if (!cand_va)
        return 0;

    /* Exhaustive byte-for-byte zero verification across 4 MiB guard + 64 MiB buffer */
    uint8_t *chunk = (uint8_t *)malloc(65536u);
    if (!chunk)
        return 0;
    uint64_t scan_lo = cand_va - 0x00400000ull;
    uint64_t scan_hi = cand_va + 0x04000000ull;
    int clean = 1;
    for (uint64_t addr = scan_lo; addr < scan_hi && clean; addr += 65536u) {
        if (proc_read(pid, addr, chunk, 65536u) != 0) {
            clean = 0;
            break;
        }
        for (size_t i = 0; i < 65536u; i += 8u) {
            uint64_t v;
            memcpy(&v, chunk + i, 8u);
            if (v != 0ull) {
                clean = 0;
                break;
            }
        }
    }
    free(chunk);
    if (!clean)
        return 0;
    if (out_va) *out_va = cand_va;
    return 1;
}


/* Locate the 16 KB RW data page of a previously installed runtime by its
 * meta header (XOM_DATA_MAGIC + code_va + self data_va). Checks both .bss
 * [new_array_rva..new_array_end_rva) and standalone 16 KB RW VMAs. */
static uint64_t xom_find_existing_data_page(uint32_t pid, uint64_t base, uint64_t code_va) {
    const struct vt_build_profile *prof = vt_profile_get();
    if (base && prof && prof->new_array_end_rva > prof->new_array_rva) {
        uint64_t lo = (base + prof->new_array_rva + XOM_PAGE_SIZE - 1ull) & ~(uint64_t)0x3fffu;
        uint64_t hi = (base + prof->new_array_end_rva) & ~(uint64_t)0x3fffu;
        for (uint64_t va = lo; va + XOM_PAGE_SIZE <= hi; va += XOM_PAGE_SIZE) {
            uint8_t hdr[0x30];
            if (proc_read(pid, va, hdr, sizeof(hdr)) != 0) continue;
            uint64_t magic = 0ull, cva = 0ull, dva = 0ull;
            memcpy(&magic, hdr + 0x18, 8);
            memcpy(&cva,   hdr + 0x20, 8);
            memcpy(&dva,   hdr + 0x28, 8);
            if (magic == XOM_DATA_MAGIC && cva == code_va && dva == va)
                return va;
        }
    }
    int vmib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vsz = 0;
    uint8_t *vbuf = NULL;
    uint64_t found = 0ull;
    if (sysctl(vmib, 4, NULL, &vsz, NULL, 0) != 0 || vsz == 0)
        return 0ull;
    vsz += vsz / 4u + 4096u;
    vbuf = (uint8_t *)malloc(vsz);
    if (!vbuf)
        return 0ull;
    if (sysctl(vmib, 4, vbuf, &vsz, NULL, 0) != 0) {
        free(vbuf);
        return 0ull;
    }
    for (uint8_t *p = vbuf; p + sizeof(struct kinfo_vmentry) <= vbuf + vsz; ) {
        struct kinfo_vmentry *kv = (struct kinfo_vmentry *)p;
        if (kv->kve_structsize <= 0) break;
        p += kv->kve_structsize;
        if (kv->kve_protection != 3u) continue; /* rw- only */
        size_t len = (size_t)(kv->kve_end - kv->kve_start);
        if (len < 0x40u || len > 0x4000u) continue;
        uint8_t hdr[0x30];
        if (proc_read(pid, kv->kve_start, hdr, sizeof(hdr)) != 0) continue;
        uint64_t magic = 0ull, cva = 0ull, dva = 0ull;
        memcpy(&magic, hdr + 0x18, 8);
        memcpy(&cva,   hdr + 0x20, 8);
        memcpy(&dva,   hdr + 0x28, 8);
        if (magic == XOM_DATA_MAGIC && cva == code_va && dva == (uint64_t)kv->kve_start) {
            found = (uint64_t)kv->kve_start;
            break;
        }
    }
    free(vbuf);
    return found;
}


/* Scan RW anon pages for any previous runtime data page whose host-verified
 * fallback 64 MiB buffer VA is still recorded (used after a hot-swap). */
static uint64_t xom_find_reusable_buf_va(uint32_t pid, uint64_t *out_data_va) {
    int vmib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vsz = 0;
    uint8_t *vbuf = NULL;
    uint64_t found_buf = 0ull, found_data = 0ull;
    if (out_data_va) *out_data_va = 0ull;
    if (sysctl(vmib, 4, NULL, &vsz, NULL, 0) != 0 || vsz == 0)
        return 0ull;
    vsz += vsz / 4u + 4096u;
    vbuf = (uint8_t *)malloc(vsz);
    if (!vbuf)
        return 0ull;
    if (sysctl(vmib, 4, vbuf, &vsz, NULL, 0) != 0) {
        free(vbuf);
        return 0ull;
    }
    for (uint8_t *p = vbuf; p + sizeof(struct kinfo_vmentry) <= vbuf + vsz; ) {
        struct kinfo_vmentry *kv = (struct kinfo_vmentry *)p;
        if (kv->kve_structsize <= 0) break;
        p += kv->kve_structsize;
        if (kv->kve_protection != 3u) continue;
        size_t len = (size_t)(kv->kve_end - kv->kve_start);
        if (len < sizeof(struct xom_fg_data_page) || len > 0x4000u) continue;
        uint8_t *mem = (uint8_t *)malloc(len);
        if (!mem) continue;
        if (proc_read(pid, kv->kve_start, mem, (uint32_t)len) == 0) {
            uint64_t magic = 0, cva = 0, dva = 0, lbva = 0;
            memcpy(&magic, mem + 0x18, 8);
            memcpy(&cva,   mem + 0x20, 8);
            memcpy(&dva,   mem + 0x28, 8);
            memcpy(&lbva,  mem + XOM_FG_SYMS_PAGE_OFF + sizeof(struct fg_rt_syms) + 80u, 8);
            if (magic == XOM_DATA_MAGIC && dva == (uint64_t)kv->kve_start &&
                lbva >= 0x100000ull && lbva < (1ull << 46) && (lbva & 0x1fffffull) == 0ull) {
                found_buf = lbva;
                found_data = (uint64_t)kv->kve_start;
                (void)cva;
            }
        }
        free(mem);
        if (found_buf) break;
    }
    free(vbuf);
    if (out_data_va) *out_data_va = found_data;
    return found_buf;
}

/* Once per game session: every saved setting would otherwise repeat the attempt and the pop-up. */
static void xom_notify_reopen(uint32_t pid) {
    static uint32_t told_pid = 0u;
    if (told_pid == pid)
        return;
    told_pid = pid;
    notify("close GTA VI and reopen it to use frame generation.");
}

struct xom_fg_build {
    const uint8_t *blob;
    uint32_t len;
    uint32_t sz;                   /* bytes it takes at the end of the RX VMA, Force120 stub included (the 60 Hz one has none) */
    const char *name;
};
static const struct xom_fg_build g_xom_builds[4] = {
    { FG_RUNTIME_FULL_BLOB,   (uint32_t)sizeof(FG_RUNTIME_FULL_BLOB),   XOM_FG_FULL_SZ,    "full" },
    { FG_RUNTIME_BLOB,        (uint32_t)sizeof(FG_RUNTIME_BLOB),        XOM_FG_COMPACT_SZ, "compact" },
    { FG_RUNTIME_ONLY60_BLOB, (uint32_t)sizeof(FG_RUNTIME_ONLY60_BLOB), XOM_FG_FULL_SZ,    "60 Hz" },
    { FG_RUNTIME_TINT_BLOB,   (uint32_t)sizeof(FG_RUNTIME_TINT_BLOB),   XOM_FG_FULL_SZ,    "60 Hz" },     /* fg_tint.h */
};
/* The 60 Hz build never asks for 120 Hz: it has no Force120 stub, and that room is its own. */
#define XOM_FG_IS_ONLY60(build) ((build) >= &g_xom_builds[2])
#define XOM_FG_IS_TINT(build)   ((build) == &g_xom_builds[3])
_Static_assert(sizeof(FG_RUNTIME_FULL_BLOB) + 16u <= XOM_FG_FULL_SZ - XOM_FG_F120_ROOM &&
               sizeof(FG_RUNTIME_ONLY60_BLOB) + 16u <= XOM_FG_FULL_SZ && sizeof(FG_RUNTIME_TINT_BLOB) + 16u <= XOM_FG_FULL_SZ &&
               sizeof(FG_RUNTIME_BLOB) + 16u <= XOM_FG_COMPACT_SZ - XOM_FG_F120_ROOM,
               "FG runtime + Force120 stub exceed their room in the RX VMA");

/* A backup read from the game is only trusted when every slot is a data slot of this eboot that
 * pointed into the runtime being adopted. */
static int xom_tx_backup_valid(const struct xom_tx *tx, uint64_t base, uint64_t code_va) {
    const struct vt_build_profile *prof = vt_profile_get();
    if (tx->count == 0u || tx->count > XOM_TX_MAX_SLOTS)
        return 0;
    for (uint32_t i = 0; i < tx->count; i++) {
        uint64_t va = tx->slots[i].slot_va;
        int known = (va >= base + prof->got_start_rva && va < base + prof->got_end_rva) ||
                    va == base + prof->taa2u_exec_vtable_rva || va == base + prof->pssr_exec_vtable_rva;
        if (!known || tx->slots[i].orig_val == 0ull ||
            tx->slots[i].hook_val < code_va || tx->slots[i].hook_val >= (code_va | (XOM_PAGE_SIZE - 1ull)))
            return 0;
    }
    return 1;
}

/* Does the running runtime (code and shader) match one of those in this ELF? Which one, or NULL. */
static const struct xom_fg_build *xom_same_build(uint32_t pid, uint64_t code_va, uint64_t data_va, uint8_t *mine) {
    const struct xom_fg_build *b = NULL;
    uint8_t *cur = (uint8_t *)malloc(XOM_PAGE_SIZE);
    uint32_t sz = (uint32_t)(XOM_PAGE_SIZE - (code_va & (XOM_PAGE_SIZE - 1ull)));
    int same = 0;
    if (!cur)
        return NULL;
    for (unsigned i = 0; i < sizeof(g_xom_builds) / sizeof(g_xom_builds[0]) && !same; i++) {
        size_t moff = (size_t)-1;
        b = &g_xom_builds[i];               /* two of them live at the same place */
        if (b->sz != sz)
            continue;
        memcpy(mine, b->blob, b->len);
        same = patch_fg_blob_base(mine, b->len, data_va + XOM_FG_SYMS_PAGE_OFF, &moff) == 1 &&
               proc_read(pid, code_va, cur, b->len) == 0 && memcmp(cur, mine, b->len) == 0;
    }
    if (!same) {
        free(cur);
        return NULL;
    }
    same = 0;
    sz = 0u;
    if (proc_read(pid, data_va + XOM_FG_SYMS_PAGE_OFF + offsetof(struct fg_rt_syms, shader_size),
                  (uint8_t *)&sz, sizeof(sz)) == 0 &&
        sz == (uint32_t)sizeof(FG_SHADER_BLOB) &&
        proc_read(pid, data_va + XOM_FG_SYMS_PAGE_OFF + offsetof(struct fg_rt_syms, shader_code), cur, sz) == 0)
        same = memcmp(cur, FG_SHADER_BLOB, sz) == 0;
    free(cur);
    return same ? b : NULL;
}

/* Which command submission functions does this game import? Only sceAgcDriverSubmitDcb is hooked; if the
 * bulk of a frame goes through another one, "last cmds" in fg_sum is not the GPU time of the frame. */
static void xom_log_submit_imports(uint32_t pid, uint64_t base) {
    static const char *const names[] = { "SubmitDcb", "SubmitMultiDcbs", "SubmitAcb", "SubmitMultiAcbs", "SubmitCommandBuffer",
                                         "SubmitMultiCommandBuffers", "SubmitMultiCommandBuffersDirect" };
    const struct vt_build_profile *prof = vt_profile_get();
    char line[256] = "", sym[64];
    uint32_t h = 0;
    size_t n = 0;
    if (kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.sprx", &h) != 0 || !h)
        return;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]) && n < sizeof(line); i++) {
        snprintf(sym, sizeof(sym), "sceAgcDriver%s", names[i]);
        uint64_t fn = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, h, sym);
        if (fn && xom_scan_got_in_relro(pid, base, prof->got_start_rva, prof->got_end_rva, fn))
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %s", names[i]);
    }
    logmsg("INFO", "xom_fg: submit imports besides hooks:%s", n ? line : " none found");
}

int xom_agc_data(uint32_t pid, uint64_t fn, uint64_t *lo, uint64_t *hi) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t sz = 0;
    uint8_t *buf, *p;
    uint64_t end = 0ull;                        /* of what belongs together so far */
    *lo = *hi = 0ull;
    if (!fn || sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || !sz)
        return 0;
    sz += sz / 4u + 4096u;
    if (!(buf = (uint8_t *)malloc(sz)))
        return 0;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) != 0)
        sz = 0;
    for (p = buf; p + offsetof(struct kinfo_vmentry, kve_path) <= buf + sz;) {
        const struct kinfo_vmentry *kv = (const struct kinfo_vmentry *)p;
        if (kv->kve_structsize <= 0 || p + (size_t)kv->kve_structsize > buf + sz)
            break;
        p += (size_t)kv->kve_structsize;
        if (!end) {
            if (fn >= kv->kve_start && fn < kv->kve_end)
                end = kv->kve_end;
            continue;
        }
        if (kv->kve_start > end + 0x10000u || (kv->kve_protection & KVME_PROT_EXEC) || kv->kve_start - fn > 0x400000u ||
            xom_range_is_forbidden(kv->kve_start, kv->kve_end - kv->kve_start))
            break;                              /* the next library, or nothing; or what must never be read */
        end = kv->kve_end;
        if (!(kv->kve_protection & KVME_PROT_READ))
            continue;
        if (!*lo)
            *lo = kv->kve_start;
        *hi = kv->kve_end;
    }
    free(buf);
    return *lo != 0ull;
}

/* Changes with the code: what was proven with other code is not proven (fg_guard.h). */
static uint32_t xom_hash(uint32_t h, const void *p, size_t n) {
    for (size_t i = 0; i < n; i++)
        h = (h ^ ((const uint8_t *)p)[i]) * 0x01000193u;
    return h;
}
uint32_t xom_fg_tint_id(void) { return xom_hash(0x811c9dc5u, FG_RUNTIME_TINT_BLOB, sizeof(FG_RUNTIME_TINT_BLOB)); }
/* All the steps of fg_copy= need: everything but the shaders of the new image, which have a number of their own.
 * Some 180 KB with those, and fg_guard.h asks at every turn: worked out once. */
uint32_t xom_fg_build_id(void) {
    static uint32_t h;
    if (h)
        return h;
    h = xom_hash(0x811c9dc5u, FG_COPY_CODE, sizeof(FG_COPY_CODE));
    h = xom_hash(h, FG_COPY_PM4, sizeof(FG_COPY_PM4));
    h = xom_hash(h, FG_SHADER_BLOB, sizeof(FG_SHADER_BLOB));
    for (size_t i = 0; i < 3u; i++)         /* not the one of fg_tint.h: it has a mark of its own (vt/fg_tint_host.h), and goes in only where all this is proven */
        h = xom_hash(h, g_xom_builds[i].blob, g_xom_builds[i].len);
    return h;
}
void xom_fg_shaders_id(uint32_t id[4]) {
    static uint32_t known[4];
    if (known[0]) {
        memcpy(id, known, sizeof(known));
        return;
    }
    id[0] = id[1] = id[2] = id[3] = 0x811c9dc5u;
#ifdef FG_SHKIT_HOST_H
    for (unsigned i = 0; i < FG_SH_SRCS; i++) {
        id[0] = xom_hash(id[0], fg_sh_sources()[i].code, fg_sh_sources()[i].len);
        id[1u + i] = xom_hash(id[1u + i], fg_sh_sources()[i].code, fg_sh_sources()[i].len);
    }
#endif
    memcpy(known, id, sizeof(known));
}

/* The one 16 KB page of the process that can be executed and read (not code of the game): our runtime goes to its end. 0: none. */
uint64_t xom_rx_page(uint32_t pid) {
    int vmib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, (int)pid };
    size_t vsz = 0;
    uint64_t rx_vma = 0ull;
    if (sysctl(vmib, 4, NULL, &vsz, NULL, 0) == 0 && vsz > 0) {
        vsz += vsz / 4u + 4096u;
        uint8_t *vbuf = (uint8_t *)malloc(vsz);
        if (vbuf && sysctl(vmib, 4, vbuf, &vsz, NULL, 0) == 0) {
            for (uint8_t *p = vbuf; p + sizeof(struct kinfo_vmentry) <= vbuf + vsz; ) {
                struct kinfo_vmentry *kv = (struct kinfo_vmentry *)p;
                if (kv->kve_structsize <= 0) break;
                p += kv->kve_structsize;
                if (kv->kve_protection == 5u && kv->kve_type == 5 &&
                    (kv->kve_end - kv->kve_start) == 0x4000ull &&
                    !xom_range_is_forbidden(kv->kve_start, 0x4000ull)) {
                    rx_vma = kv->kve_start;
                    break;
                }
            }
        }
        free(vbuf);
    }
    return rx_vma;
}

/* Such an entry, only read: its page has to be data that can be read and not executed. 0 = read. */
int xom_read_entry(uint32_t pid, uint64_t va, uint64_t *out) {
    struct xom_remote_ctx rc;
    memset(&rc, 0, sizeof(rc));
    rc.pid = (pid_t)pid;
    return xom_relro_read_qword(&rc, va, out);
}

/* How the console has the page of 8 bytes of the game's data that is not executable: into the log. Only reads, and only what every write of ours reads too. */
void xom_page_see(uint32_t pid, uint64_t va, const char *what) {
    struct ptwalk_page p;
    uint64_t v = 0ull;
    const int prot = kernel_get_vmem_protection((pid_t)pid, va, 8u), r = xom_read_entry(pid, va, &v);
    int rc;
    if (prot < 0 || !xom_prot_safe_non_exec_data((uint32_t)prot)) {
        logmsg("WARN", "page: %s at 0x%llx: protection %d, not looked at", what, (unsigned long long)va, prot);
        return;
    }
    rc = ptwalk_see(pid, va, &p);
    logmsg("INFO", "page: %s at 0x%llx: protection %d, read %d 0x%llx | walk %d: level %d, entries %llx %llx %llx %llx, physical 0x%llx has 0x%llx: %s", what, (unsigned long long)va, prot,
           r, (unsigned long long)v, rc, p.level, (unsigned long long)p.e[0], (unsigned long long)p.e[1], (unsigned long long)p.e[2], (unsigned long long)p.e[3], (unsigned long long)p.phys,
           (unsigned long long)p.val, rc != PTWALK_OK ? "not in the page table" : r == 0 && p.val == v ? "the same page" : "ANOTHER PAGE");
}

/* Is `v` where a write to va would go? 1 = yes. Only reads. */
int xom_page_is(uint32_t pid, uint64_t va, uint64_t v) {
    struct ptwalk_page p;
    return ptwalk_see(pid, va, &p) == PTWALK_OK && p.val == v;
}

/* One entry of a table of the game's data, from `from` to `to`: 1 = it held `from` and now holds `to`, read back. */
int xom_swap_entry(uint32_t pid, uint64_t va, uint64_t from, uint64_t to) {
    struct xom_remote_ctx rc;
    struct xom_tx tx;
    uint64_t now = 0ull;
    memset(&rc, 0, sizeof(rc));
    rc.pid = (pid_t)pid;
    xom_tx_init(&tx);
    return xom_relro_read_qword(&rc, va, &now) == 0 && now == from && xom_tx_add(&tx, va, from, to) == 0 &&
           xom_tx_commit(&tx, xom_relro_read_qword, xom_relro_write_qword, &rc) == 0;
}

int xom_install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already,
                           uint32_t output_res, int is_pro, uint32_t refresh_hz,
                           uint64_t *out_data_va) {
    const struct vt_build_profile *prof = vt_profile_get();
    struct xom_fg_data_page *dpage_ptr = (struct xom_fg_data_page *)calloc(1, sizeof(*dpage_ptr));
    uint8_t *code_page = (uint8_t *)malloc(XOM_PAGE_SIZE);
    struct xom_remote_ctx rc;
    struct fg_rt_ctx zero_ctx;
    uint8_t zero4[4] = { 0, 0, 0, 0 };
    uint32_t vo_h = 0, kern_h = 0, pad_h = 0, agc_h = 0;
    uint64_t cur_reg = 0, cur_flip = 0, cur_fst = 0, cur_sfr = 0, cur_open = 0;
    uint64_t cur_dcb = 0, cur_taa = 0, cur_pssr = 0;
    uint32_t sf_got_rva = 0, pad_got_rva = 0;
    unsigned tries;
    int unfreezed = 0;
    int ret = 0;
    uint32_t out_w = (output_res == 1440u) ? 2560u : ((output_res == 1080u) ? 1920u : 3840u);
    uint32_t out_h = (output_res == 1440u) ? 1440u : ((output_res == 1080u) ? 1080u : 2160u);

    if (out_data_va) *out_data_va = 0ull;
    if (!dpage_ptr || !code_page) {
        free(dpage_ptr);
        free(code_page);
        return 0;
    }
#define dpage (*dpage_ptr)
    g_fg_cave_va = 0ull;
    g_fg_pad_hooked = 0;
    g_xom_data_va = 0ull;
    g_xom_adopted = 0;
    xom_tx_init(&g_xom_fg_tx);
    dpage.syms.magic = FG_CTX_MAGIC;
    /* Full 64 MiB dual-buffer mode (PS5 VideoOut RegisterBuffers2 requires num >= 2). */
    dpage.syms.flags = 15u | FG_FLAG_XOM_RATE_FIX;
    dpage.syms.base = base + prof->fg_rt_ctx_rva;
    dpage.syms.fn_taa2u_exec = base + prof->taa2u_exec_rva;
    dpage.syms.fn_pssr_exec = base + prof->pssr_exec_rva;
    dpage.syms.out_w = out_w;
    dpage.syms.out_h = out_h;
    dpage.syms.inv_out_w_bits = float_bits(1.0f / (float)out_w);
    dpage.syms.inv_out_h_bits = float_bits(1.0f / (float)out_h);
    dpage.syms.half_out_w_bits = float_bits(0.5f * (float)out_w);
    dpage.syms.half_out_h_bits = float_bits(0.5f * (float)out_h);
    dpage.syms.tsc_khz = (uint32_t)(sceKernelGetTscFrequency() / 1000ull);

    /* Wait for ld-elf to load libSceVideoOut + libSceAgcDriver & relocate GOTs (zero .text reads). */
    for (tries = 0; tries < FORCE120_SYM_TRIES; tries++) {
        vo_h = 0;
        if (kernel_dynlib_handle((pid_t)pid, "libSceVideoOut.sprx", &vo_h) == 0 && vo_h != 0) {
            dpage.syms.fn_reg_bufs2   = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutRegisterBuffers2");
            dpage.syms.fn_submit_flip = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutSubmitFlip");
            dpage.syms.fn_get_flip_st = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutGetFlipStatus");
            dpage.syms.fn_set_flip_rate = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutSetFlipRate");
            dpage.syms.fn_unreg_bufs  = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutUnregisterBuffers");
            if (!xom_fg_wants_only60(refresh_hz)) {     /* the 60 Hz build must not find itself at 120 */
                dpage.f120.fn_open         = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutOpen");
                dpage.f120.fn_is_supported = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutIsOutputSupported");
                dpage.f120.fn_configure    = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, vo_h, "sceVideoOutConfigureOutput");
            }
            if (dpage.syms.fn_reg_bufs2 && dpage.syms.fn_submit_flip && dpage.syms.fn_get_flip_st &&
                !proc_read(pid, base + prof->vo_reg_bufs2_got_rva, (uint8_t *)&cur_reg, 8) &&
                !proc_read(pid, base + prof->vo_submit_flip_got_rva, (uint8_t *)&cur_flip, 8) &&
                !proc_read(pid, base + prof->vo_get_flip_status_got_rva, (uint8_t *)&cur_fst, 8) &&
                cur_reg != 0 && cur_flip != 0 && cur_fst != 0) {
                if ((cur_reg & 7ull) == 0ull &&
                    cur_flip == cur_reg - FG_ENTRY_REG_BUFS2 + FG_ENTRY_SUBMIT_FLIP)
                    break;
                uint32_t agcd_h = 0;
                uint64_t cur_agc_c = 0, cur_agc_d = 0;
                int has_agcd =
                    (kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.sprx", &agcd_h) == 0 && agcd_h != 0) ||
                    (kernel_dynlib_handle((pid_t)pid, "libSceAgcDriver.prx", &agcd_h) == 0 && agcd_h != 0);
                if (has_agcd &&
                    !proc_read(pid, base + prof->agc_compute_got_rva, (uint8_t *)&cur_agc_c, 8) &&
                    !proc_read(pid, base + prof->agc_submit_dcb_got_rva, (uint8_t *)&cur_agc_d, 8) &&
                    cur_agc_c != 0 && cur_agc_d != 0)
                    break;
            }
        }
        if (*frozen) {
            kill((pid_t)pid, SIGCONT);
            *frozen = 0;
            unfreezed = 1;
        }
        if (kill((pid_t)pid, 0) != 0)
            goto out;
        usleep(FORCE120_SYM_USEC);
    }

    if (!dpage.syms.fn_reg_bufs2 || !dpage.syms.fn_submit_flip || !dpage.syms.fn_get_flip_st) {
        logmsg("WARN", "xom_fg: libSceVideoOut symbols not ready");
        goto out;
    }
    if (unfreezed && kill((pid_t)pid, SIGSTOP) == 0)
        *frozen = 1;

    if (proc_read(pid, base + prof->vo_reg_bufs2_got_rva, (uint8_t *)&cur_reg, 8) ||
        proc_read(pid, base + prof->vo_submit_flip_got_rva, (uint8_t *)&cur_flip, 8) ||
        proc_read(pid, base + prof->vo_get_flip_status_got_rva, (uint8_t *)&cur_fst, 8)) {
        logmsg("WARN", "xom_fg: failed to read VideoOut GOT slots");
        goto out;
    }

    /* Re-attach: a runtime from this game session is still installed. Adopt it as is.
     * Its pacing thread keeps executing from the same RX page for as long as the game runs, so
     * writing another blob there would pull the code from under it, and clearing fg_rt_ctx would
     * start a second pacing thread that flips the same buffers (visible flicker). */
    if (cur_reg != 0ull && (cur_reg & 7ull) == 0ull &&
        cur_flip == cur_reg - FG_ENTRY_REG_BUFS2 + FG_ENTRY_SUBMIT_FLIP) {
        uint64_t old_code = cur_reg - FG_ENTRY_REG_BUFS2;
        uint64_t old_data = xom_find_existing_data_page(pid, base, old_code);
        if (!old_data) {
            logmsg("WARN", "xom_fg: runtime at 0x%llx found without its data page; left untouched",
                   (unsigned long long)old_code);
            xom_notify_reopen(pid);
            goto out;
        }
        if (proc_read(pid, old_data + XOM_TX_BACKUP_OFF, (uint8_t *)&g_xom_fg_tx, sizeof(g_xom_fg_tx)) != 0 ||
            !xom_tx_backup_valid(&g_xom_fg_tx, base, old_code))
            xom_tx_init(&g_xom_fg_tx);
        *already = 1;
        g_xom_adopted = 1;
        g_fg_cave_va = old_code;
        g_xom_data_va = old_data;
        if (out_data_va)
            *out_data_va = old_data;
        logmsg("OK", "xom_fg: adopted running runtime RX=0x%llx RW=0x%llx",
               (unsigned long long)old_code, (unsigned long long)old_data);
        const struct xom_fg_build *running = xom_same_build(pid, old_code, old_data, code_page);
        g_xom_build_name = running ? running->name : "of another version";
        g_xom_tint_in = running && XOM_FG_IS_TINT(running);
        if (!running) {
            logmsg("NOTE", "xom_fg: the game still runs the previous FrameGen build");
            notify("GTA VI is still running the previous version. Close and reopen it to load the new one.");
        }
        ret = 1;
        goto out;
    }
    {
        /* Hooks gone but a pacing thread from this session may still be alive, or a game vtable may
         * still point into the RX page: same hazard, so refuse unless both are known to be clear. */
        struct fg_rt_ctx live;
        uint64_t vt_taa = 0ull, vt_pssr = 0ull;
        if (proc_read(pid, base + prof->fg_rt_ctx_rva, (uint8_t *)&live, sizeof(live)) != 0 ||
            (live.pace_started == 1u && live.fg_buf_va != 0ull) ||
            proc_read(pid, base + prof->taa2u_exec_vtable_rva, (uint8_t *)&vt_taa, 8) != 0 ||
            proc_read(pid, base + prof->pssr_exec_vtable_rva, (uint8_t *)&vt_pssr, 8) != 0 ||
            vt_taa != base + prof->taa2u_exec_rva || vt_pssr != base + prof->pssr_exec_rva) {
            logmsg("WARN", "xom_fg: parts of a previous runtime are still active in this game session; not reinstalling");
            xom_notify_reopen(pid);
            goto out;
        }
    }

    if (cur_reg != dpage.syms.fn_reg_bufs2 ||
        cur_flip != dpage.syms.fn_submit_flip ||
        cur_fst != dpage.syms.fn_get_flip_st) {
        logmsg("WARN", "xom_fg: VideoOut GOT mismatch before install");
        goto out;
    }

    if (kernel_dynlib_handle((pid_t)pid, "libkernel.sprx", &kern_h) == 0 && kern_h != 0) {
        dpage.syms.fn_alloc_dmem   = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelAllocateDirectMemory");
        dpage.syms.fn_map_dmem     = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelMapDirectMemory");
        dpage.syms.fn_dmem_size    = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelGetDirectMemorySize");
        dpage.syms.fn_proc_time_us = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelGetProcessTime");
        dpage.syms.fn_pth_create   = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "scePthreadCreate");
        dpage.syms.fn_usleep       = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, kern_h, "sceKernelUsleep");
        memcpy(dpage.syms.thr_name, "fg_pace", 8);
    }
    /* None of the runtimes does anything without them, and the 60 Hz one calls them without asking (FG_NO_FN). */
    if (!dpage.syms.fn_alloc_dmem || !dpage.syms.fn_map_dmem || !dpage.syms.fn_pth_create ||
        !dpage.syms.fn_dmem_size || !dpage.syms.fn_proc_time_us || !dpage.syms.fn_usleep) {
        logmsg("WARN", "xom_fg: libkernel runtime symbols missing");
        goto out;
    }
    if (kernel_dynlib_handle((pid_t)pid, "libScePad.sprx", &pad_h) == 0 && pad_h != 0)
        dpage.syms.fn_pad_read_state = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, pad_h, "scePadReadState");

    if (proc_read(pid, base + prof->agc_compute_got_rva, (uint8_t *)&dpage.syms.fn_agc_compute, 8) ||
        proc_read(pid, base + prof->agc_submit_dcb_got_rva, (uint8_t *)&dpage.syms.fn_submit_dcb, 8) ||
        !verify_agc_driver_addrs(pid, dpage.syms.fn_agc_compute, dpage.syms.fn_submit_dcb)) {
        logmsg("WARN", "xom_fg: AGC driver GOT verification failed");
        goto out;
    }
    if (kernel_dynlib_handle((pid_t)pid, "libSceAgc.sprx", &agc_h) == 0 && agc_h != 0) {
        dpage.syms.fn_dcb_set_flip = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, agc_h, "sceAgcDcbSetFlip");
        if (!dpage.syms.fn_dcb_set_flip)
            dpage.syms.fn_dcb_set_flip = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, agc_h, "sceAgcAcbSetFlip");
        dpage.copy.fn_nop = (uint64_t)kernel_dynlib_dlsym((pid_t)pid, agc_h, "sceAgcCbNop");
    }
    /* Closed until vt_bridge has checked the game's command buffer and fg_copy= asks for it. */
    dpage.copy.passes = ~0u;
    dpage.copy.key[0] = ~0u;
    dpage.copy.extra  = g_xom_copy_room ? FG_COPY_BYTES : 0u;

    {
        const struct vt_config *cfg = vt_bridge_config();
        dpage.ctrl.fg_paused    = (cfg && cfg->fg) ? 0u : 1u;
        dpage.ctrl.atw_disabled = (cfg && !cfg->atw) ? 1u : 0u;
        dpage.ctrl.fg_mode      = (cfg && cfg->fg_mode <= 3u) ? cfg->fg_mode : 1u;
        dpage.ctrl.pp_flags     = cfg ? vt_pack_fg_pp_flags(cfg) : 0u;
    }

    dpage.syms.shader_size = (uint32_t)sizeof(FG_SHADER_BLOB);
    memcpy(dpage.syms.shader_code, FG_SHADER_BLOB, sizeof(FG_SHADER_BLOB));
    fg_fill_syms_tables(&dpage.syms);

    /* Probe live swapchain buffers & exact 80-byte SceVideoOutBufferAttribute2 from
     * libSceVideoOut.sprx RW .data so post-boot injection self-registers buf[2] cleanly. */
    uint64_t live_b0 = 0, live_b1 = 0;
    uint16_t live_w = 0, live_h = 0;
    int have_live_swap = xom_probe_live_swapchain(pid, &live_b0, &live_b1,
                                                  dpage.late_attr, &live_w, &live_h);
    if (have_live_swap) {
        dpage.syms.flags |= FG_FLAG_LATE_REG;
        dpage.syms.out_w = live_w;
        dpage.syms.out_h = live_h;
        dpage.syms.inv_out_w_bits = float_bits(1.0f / (float)live_w);
        dpage.syms.inv_out_h_bits = float_bits(1.0f / (float)live_h);
        dpage.syms.half_out_w_bits = float_bits(0.5f * (float)live_w);
        dpage.syms.half_out_h_bits = float_bits(0.5f * (float)live_h);
        logmsg("OK", "xom_fg: probed live swapchain from libSceVideoOut (%ux%u %s, b0=0x%llx, b1=0x%llx)",
               (unsigned)live_w, (unsigned)live_h,
               dpage.late_attr[0x27] == 0x80u ? "SDR" : "HDR",
               (unsigned long long)live_b0, (unsigned long long)live_b1);
        if (!is_pro && xom_probe_unused_heap3_64m(pid, &dpage.late_buf_va)) {
            logmsg("OK", "xom_fg: verified 64 MiB all-zero GPU+CPU fallback @ 0x%llx (Heap #3 tail)",
                   (unsigned long long)dpage.late_buf_va);
        }
    }
    if (dpage.late_buf_va == 0ull && (dpage.syms.flags & FG_FLAG_LATE_REG)) {
        uint64_t prev_data = 0ull;
        uint64_t prev_buf = xom_find_reusable_buf_va(pid, &prev_data);
        if (prev_buf) {
            dpage.late_buf_va = prev_buf;
            dpage.syms.flags |= FG_FLAG_REUSE_BUF;
            logmsg("OK", "xom_fg: hot-swap reusing previous 64 MiB FG buffer @ 0x%llx (from data 0x%llx)",
                   (unsigned long long)prev_buf, (unsigned long long)prev_data);
        }
    }

    /* Locate optional GOT slots before installing (100% ZERO-PT_ATTACH: scePadReadState
     * hook is completely thread-safe and enables DualSense ATW + live L1+R1 shortcuts). */
    if (dpage.syms.fn_dcb_set_flip)
        sf_got_rva = xom_scan_got_in_relro(pid, base, prof->got_start_rva, prof->got_end_rva,
                                           dpage.syms.fn_dcb_set_flip);
    if (dpage.syms.fn_pad_read_state)
        pad_got_rva = xom_scan_got_in_relro(pid, base, prof->got_start_rva, prof->got_end_rva,
                                            dpage.syms.fn_pad_read_state);

    /* Ensure process is not SIGSTOP-held (100% ZERO-PT_ATTACH / ZERO-SIGSTOP path!). */
    if (*frozen) {
        kill((pid_t)pid, SIGCONT);
        *frozen = 0;
    }

    /* Step 1+2 (100% ZERO PT_ATTACH, ZERO SIGSTOP, ZERO .text, ZERO PTE WRITES!):
     *   - code_va: the end of the existing 16 KB non-XOM prot=0x5 (PROT_READ|PROT_EXEC, NX=0,
     *     XO=0) VMA. Its first bytes are in use and stay untouched (xom_fg_pick_build).
     *   - data_va: an already-backed all-zero 16 KB RW page inside unused eboot .bss
     *     [new_array_rva..new_array_end_rva).
     * Never stops or sends EINTR to any of GTA VI's 60 threads! */
    const struct xom_fg_build *build;
    uint64_t stub_off;
    memset(&rc, 0, sizeof(rc));
    rc.pid = (pid_t)pid;
    rc.attached = 0;
    {
        /* 1a. Locate the non-XOM prot=0x5 (RX) 16 KB type=5 VMA and choose the build that fits */
        uint64_t rx_vma = xom_rx_page(pid);
        if (!rx_vma) {
            logmsg("WARN", "xom_fg: non-XOM prot=0x5 RX VMA not found on pid %u", pid);
            goto out;
        }
        if (proc_read(pid, rx_vma, code_page, XOM_PAGE_SIZE) != 0) {
            logmsg("WARN", "xom_fg: failed reading RX VMA @ 0x%llx", (unsigned long long)rx_vma);
            goto out;
        }
        /* How much of this page does the system use? Nothing below the runtime is ever written. If the log shows it empty
         * in every session, the runtime could start lower and be up to 1.5 KB larger. */
        uint32_t below = (uint32_t)(XOM_PAGE_SIZE - XOM_FG_FULL_SZ), used = below;
        while (used > 0u && (code_page[used - 1u] == 0u || (used > 0x9e0u && used <= 0x9f2u) || (used > 0x800u && used <= 0x880u)))    /* there: ours (vt_render.h, vt_view.h) */
            used--;
        logmsg("INFO", "xom_fg: RX VMA: the system uses the first %u B, then %u B are empty up to our place", used, below - used);
        int pick = xom_fg_pick_build(code_page);
        if (pick < 0) {
            logmsg("WARN", "xom_fg: RX VMA @ 0x%llx is not clean", (unsigned long long)rx_vma);
            goto out;
        }
        build = &g_xom_builds[pick == 0 && xom_fg_wants_only60(refresh_hz) ? (g_xom_want_tint ? 3 : 2) : pick];
        if (pick != 0)
            dpage.copy.fn_nop = 0ull;   /* the compact build has no copies */
        stub_off = build->sz - XOM_FG_F120_ROOM;
        rc.code_va = rx_vma + XOM_PAGE_SIZE - build->sz;
        rc.code_sz = build->sz;

        /* 1b. Locate an already-backed clean (or reusable) 16 KB RW .bss page for data_va */
        uint64_t scan_lo = (base + prof->new_array_rva + XOM_PAGE_SIZE - 1ull) & ~(uint64_t)0x3fffu;
        uint64_t scan_hi = (base + prof->new_array_end_rva) & ~(uint64_t)0x3fffu;
        uint8_t *chk = (uint8_t *)malloc(XOM_PAGE_SIZE);
        if (!chk)
            goto out;
        for (uint64_t va = scan_lo; va + XOM_PAGE_SIZE <= scan_hi; va += XOM_PAGE_SIZE) {
            if (kernel_get_vmem_protection((pid_t)pid, va, XOM_PAGE_SIZE) != (PROT_READ | PROT_WRITE))
                continue;
            if (proc_read(pid, va, chk, XOM_PAGE_SIZE) != 0)
                continue;
            uint64_t prev_magic = 0ull, prev_dva = 0ull;
            memcpy(&prev_magic, chk + 0x18, 8);
            memcpy(&prev_dva,   chk + 0x28, 8);
            int clean = (prev_magic == XOM_DATA_MAGIC && prev_dva == va);
            if (!clean) {
                clean = 1;
                for (size_t zi = 0; zi < XOM_PAGE_SIZE; zi += 8u) {
                    uint64_t v;
                    memcpy(&v, chk + zi, 8u);
                    if (v != 0ull) { clean = 0; break; }
                }
            }
            if (!clean)
                continue;
            int backed = 1;
            for (uint64_t off = 0; off < XOM_PAGE_SIZE; off += 0x1000ull) {
                if (ptwalk_write(pid, va + off, chk + off, 8u) != PTWALK_OK) {
                    backed = 0;
                    break;
                }
            }
            if (backed) {
                rc.data_va = va;
                rc.data_sz = XOM_PAGE_SIZE;
                break;
            }
        }
        if (!rc.data_va) {
            free(chk);
            logmsg("WARN", "xom_fg: no backed 16 KB zero .bss page in [0x%llx..0x%llx)",
                   (unsigned long long)scan_lo, (unsigned long long)scan_hi);
            goto out;
        }

        /* 2. Relocate PIC blob to data_va + XOM_FG_SYMS_PAGE_OFF, check again that nothing else uses
         *    that part of the RX VMA, and write data_va + code_va! */
        size_t moff = (size_t)-1;
        size_t code_sz = stub_off + 114u;
        dpage.meta.magic   = XOM_DATA_MAGIC;
        dpage.meta.code_va = rc.code_va;
        dpage.meta.data_va = rc.data_va;

        memset(code_page, 0xcc, XOM_PAGE_SIZE);
        memcpy(code_page, build->blob, build->len);
        if (patch_fg_blob_base(code_page, build->len,
                               rc.data_va + XOM_FG_SYMS_PAGE_OFF, &moff) != 1) {
            free(chk);
            logmsg("WARN", "xom_fg: blob relocation failed");
            goto out;
        }
        if (!XOM_FG_IS_ONLY60(build))
            xom_build_force120_abs_stub(code_page + stub_off,
                                        rc.data_va, base + prof->force120_status_rva);

        if (proc_read(pid, rx_vma, chk, XOM_PAGE_SIZE) != 0 || xom_fg_pick_build(chk) != pick) {
            free(chk);
            logmsg("WARN", "xom_fg: RX VMA @ 0x%llx changed during the install", (unsigned long long)rx_vma);
            goto out;
        }

        /* The kit for more shaders: empty, and marked only for the build that reads it. The page may be one of an
         * earlier runtime. */
        struct fg_sh_kit *sk = (struct fg_sh_kit *)calloc(1, sizeof(*sk));
        int ws = -1;
        if (sk) {
            sk->magic = XOM_FG_IS_ONLY60(build) ? FG_SH_MAGIC : 0u;
            ws = proc_write(pid, rc.data_va + FG_SH_PAGE_OFF, (const uint8_t *)sk, (uint32_t)sizeof(*sk));
            free(sk);
        }
        {   /* the same for where the passes wait (fg_lane.h) */
            struct fg_lane lane = { XOM_FG_IS_ONLY60(build) ? FG_LANE_MAGIC : 0u, 0u, 0u, 0u, 0u, 0 };
            if (ws == 0)
                ws = proc_write(pid, rc.data_va + FG_LANE_PAGE_OFF, (const uint8_t *)&lane, (uint32_t)sizeof(lane));
        }
        int wd = ws == 0 ? proc_write(pid, rc.data_va, (const uint8_t *)&dpage, (uint32_t)sizeof(dpage)) : -1;
        int rd = (wd == 0) ? proc_read(pid, rc.data_va, chk, (uint32_t)sizeof(dpage)) : -1;
        int md = (rd == 0) ? memcmp(chk, &dpage, sizeof(dpage)) : -1;
        int wc = (md == 0) ? proc_write(pid, rc.code_va, code_page, (uint32_t)code_sz) : -1;
        int rc_c = (wc == 0) ? proc_read(pid, rc.code_va, chk, (uint32_t)code_sz) : -1;
        int mc = (rc_c == 0) ? memcmp(chk, code_page, code_sz) : -1;
        free(chk);
        if (wd != 0 || rd != 0 || md != 0 || wc != 0 || rc_c != 0 || mc != 0) {
            logmsg("WARN", "xom_fg: failed writing RX/RW runtime (wd=%d rd=%d md=%d wc=%d rc=%d mc=%d)",
                   wd, rd, md, wc, rc_c, mc);
            goto out;
        }
        logmsg("OK", "xom_fg: wrote %s runtime RX=0x%llx (%u B, prot=0x5 NX=0) RW=0x%llx (%u B) [ZERO PT_ATTACH!]",
               build->name, (unsigned long long)rc.code_va, (unsigned)code_sz,
               (unsigned long long)rc.data_va, (unsigned)sizeof(dpage));
        ps5_log_flush();
    }

    /* Step 3: Initialize BSS ctx (seed live swapchain pointers if probed) + force120_status. */
    memset(&zero_ctx, 0, sizeof(zero_ctx));
    if (have_live_swap) {
        zero_ctx.swap_bufs[0] = live_b0;
        zero_ctx.swap_bufs[1] = live_b1;
        zero_ctx.swap_w       = live_w;
        zero_ctx.swap_h       = live_h;
        if (refresh_hz == REFRESH_HZ_60 || !is_pro)
            zero_ctx.game_flip_rate = 1;
    }
    (void)proc_write(pid, base + prof->fg_rt_ctx_rva, (const uint8_t *)&zero_ctx, (uint32_t)sizeof(zero_ctx));
    (void)proc_write(pid, base + prof->force120_status_rva, zero4, sizeof(zero4));

    /* Step 4: Transactionally hook RELRO GOT & vtable slots (zero .text touch). */
    xom_tx_init(&g_xom_fg_tx);
    xom_tx_add(&g_xom_fg_tx, base + prof->vo_reg_bufs2_got_rva,
               dpage.syms.fn_reg_bufs2, rc.code_va + FG_ENTRY_REG_BUFS2);
    xom_tx_add(&g_xom_fg_tx, base + prof->vo_submit_flip_got_rva,
               dpage.syms.fn_submit_flip, rc.code_va + FG_ENTRY_SUBMIT_FLIP);
    xom_tx_add(&g_xom_fg_tx, base + prof->vo_get_flip_status_got_rva,
               dpage.syms.fn_get_flip_st, rc.code_va + FG_ENTRY_GET_FLIP_STATUS);

    if (dpage.syms.fn_set_flip_rate &&
        xom_relro_read_qword(&rc, base + prof->vo_set_flip_rate_got_rva, &cur_sfr) == 0 &&
        cur_sfr == dpage.syms.fn_set_flip_rate) {
        xom_tx_add(&g_xom_fg_tx, base + prof->vo_set_flip_rate_got_rva,
                   dpage.syms.fn_set_flip_rate, rc.code_va + FG_ENTRY_SET_FLIP_RATE);
    }
    if (!XOM_FG_IS_ONLY60(build) &&     /* and none of these was looked up for it either */
        dpage.f120.fn_open && dpage.f120.fn_is_supported && dpage.f120.fn_configure &&
        xom_relro_read_qword(&rc, base + prof->force120_got_rva, &cur_open) == 0 &&
        cur_open == dpage.f120.fn_open) {
        xom_tx_add(&g_xom_fg_tx, base + prof->force120_got_rva,
                   dpage.f120.fn_open, rc.code_va + stub_off);
    }
    if (dpage.syms.fn_submit_dcb &&
        xom_relro_read_qword(&rc, base + prof->agc_submit_dcb_got_rva, &cur_dcb) == 0 &&
        cur_dcb == dpage.syms.fn_submit_dcb) {
        xom_tx_add(&g_xom_fg_tx, base + prof->agc_submit_dcb_got_rva,
                   dpage.syms.fn_submit_dcb, rc.code_va + FG_ENTRY_SUBMIT_DCB);
    }
    if (sf_got_rva && dpage.syms.fn_dcb_set_flip) {
        xom_tx_add(&g_xom_fg_tx, base + sf_got_rva,
                   dpage.syms.fn_dcb_set_flip, rc.code_va + FG_ENTRY_DCB_SET_FLIP);
    }
    if (pad_got_rva && dpage.syms.fn_pad_read_state) {
        xom_tx_add(&g_xom_fg_tx, base + pad_got_rva,
                   dpage.syms.fn_pad_read_state, rc.code_va + FG_ENTRY_PAD_READ_STATE);
    }
    /* Defer TAA2U/PSSR vtable hooks (page 0x0a2a8000) to xom_hook_fg_upscalers()
     * AFTER RegisterBuffers2 succeeds so boot only touches the verified GOT page 0x0a344000. */
    (void)cur_taa;
    (void)cur_pssr;

    if (xom_tx_commit(&g_xom_fg_tx, xom_relro_read_qword, xom_relro_write_qword, &rc) != 0) {
        logmsg("WARN", "xom_fg: transactional RELRO GOT/vtable commit failed (all slots rolled back)");
        xom_tx_init(&g_xom_fg_tx);
        goto out;
    }

    /* Persist backup table inside data_va + 0x2000 for diagnostics/recovery (zero PT_ATTACH). */
    (void)proc_write(pid, rc.data_va + XOM_TX_BACKUP_OFF, (const uint8_t *)&g_xom_fg_tx, (uint32_t)sizeof(g_xom_fg_tx));

    g_fg_cave_va = rc.code_va;
    g_xom_data_va = rc.data_va;
    g_xom_build_name = build->name;
    g_xom_tint_in = XOM_FG_IS_TINT(build);
    if (pad_got_rva)
        g_fg_pad_hooked = 1;
    if (out_data_va)
        *out_data_va = rc.data_va;

    logmsg("OK", "xom_fg: installed ZERO-PT_ATTACH RX=0x%llx(prot=0x%x) RW=0x%llx (%u RELRO hooks, pad=%s, 64MB dual buf, zero .text writes)",
           (unsigned long long)g_fg_cave_va,
           kernel_get_vmem_protection((pid_t)pid, g_fg_cave_va, rc.code_sz),
           (unsigned long long)g_xom_data_va,
           g_xom_fg_tx.count,
           g_fg_pad_hooked ? "ON" : "OFF");
    xom_log_submit_imports(pid, base);
    logmsg("INFO", "xom_fg: syms reg=0x%llx flip=0x%llx fst=0x%llx sfr=0x%llx dcb=0x%llx comp=0x%llx sf=0x%llx pad=0x%llx",
           (unsigned long long)dpage.syms.fn_reg_bufs2, (unsigned long long)dpage.syms.fn_submit_flip,
           (unsigned long long)dpage.syms.fn_get_flip_st, (unsigned long long)dpage.syms.fn_set_flip_rate,
           (unsigned long long)dpage.syms.fn_submit_dcb, (unsigned long long)dpage.syms.fn_agc_compute,
           (unsigned long long)dpage.syms.fn_dcb_set_flip, (unsigned long long)dpage.syms.fn_pad_read_state);
    ret = 1;
out:
#undef dpage
    free(dpage_ptr);
    free(code_page);
    return ret;
}

int xom_hook_fg_upscalers(uint32_t pid, uint64_t base) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint64_t cur_taa = 0, cur_pssr = 0;
    uint64_t hook_taa, hook_pssr;
    struct xom_remote_ctx rc;
    struct xom_tx utx;
    unsigned t;

    if (!g_fg_cave_va || !g_xom_data_va)
        return 0;
    hook_taa  = g_fg_cave_va + FG_ENTRY_TAA2U_EXEC;
    hook_pssr = g_fg_cave_va + FG_ENTRY_PSSR_EXEC;

    for (t = 0; t < FG_RT_REL_TRIES; t++) {
        if (kill((pid_t)pid, 0) != 0)
            return 0;
        if (!proc_read(pid, base + prof->taa2u_exec_vtable_rva, (uint8_t *)&cur_taa, 8) &&
            !proc_read(pid, base + prof->pssr_exec_vtable_rva, (uint8_t *)&cur_pssr, 8) &&
            cur_taa != 0 && cur_pssr != 0)
            break;
        usleep(FG_RT_REL_USEC);
    }

    if (cur_taa == hook_taa && cur_pssr == hook_pssr)
        return 1; /* already hooked at boot */

    xom_tx_init(&utx);
    if (cur_taa == base + prof->taa2u_exec_rva)
        xom_tx_add(&utx, base + prof->taa2u_exec_vtable_rva, base + prof->taa2u_exec_rva, hook_taa);
    if (cur_pssr == base + prof->pssr_exec_rva)
        xom_tx_add(&utx, base + prof->pssr_exec_vtable_rva, base + prof->pssr_exec_rva, hook_pssr);
    if (utx.count == 0u)
        return (cur_taa == hook_taa || cur_pssr == hook_pssr) ? 1 : 0;

    /* Zero-PT_ATTACH RELRO vtable commit */
    memset(&rc, 0, sizeof(rc));
    rc.pid = (pid_t)pid;
    rc.attached = 0;
    int crc = xom_tx_commit(&utx, xom_relro_read_qword, xom_relro_write_qword, &rc);
    if (crc == 0) {
        for (uint32_t i = 0; i < utx.count; i++) {
            if (g_xom_fg_tx.count < XOM_TX_MAX_SLOTS) {
                g_xom_fg_tx.slots[g_xom_fg_tx.count++] = utx.slots[i];
            }
        }
        if (g_xom_data_va) {
            (void)proc_write(pid, g_xom_data_va + XOM_TX_BACKUP_OFF,
                             (const uint8_t *)&g_xom_fg_tx, (uint32_t)sizeof(g_xom_fg_tx));
        }
        logmsg("OK", "xom_fg: hooked %u late upscaler vtable slot(s) (zero PT_ATTACH)", utx.count);
        return 1;
    }
    logmsg("WARN", "xom_fg: late upscaler vtable hook failed (rc=%d)", crc);
    return 0;
}

int xom_unhook_fg_runtime(uint32_t pid, uint64_t base) {
    struct xom_remote_ctx rc;
    int rrc = 0;

    /* 1. Pause FG live via our RW data page so fg_pace_thread drains held_q cleanly. */
    if (g_xom_data_va) {
        uint32_t paused = 1u;
        (void)proc_write(pid, g_xom_data_va + XOM_FG_CTRL_PAGE_OFF,
                         (const uint8_t *)&paused, sizeof(paused));
        usleep(100000); /* 100 ms drain */
    }
    if (g_xom_adopted) {
        /* Its pacing thread lives on: leave the hooks so it can be adopted again. */
        logmsg("WARN", "xom_fg: adopted runtime paused (hooks kept)");
        g_xom_adopted = 0;
        g_fg_cave_va = 0ull;
        g_xom_data_va = 0ull;
        xom_tx_init(&g_xom_fg_tx);
        return 1;
    }

    /* 2. Restore every hooked RELRO GOT & vtable slot back to original value (zero PT_ATTACH). */
    if (g_xom_fg_tx.count > 0u && kill((pid_t)pid, 0) == 0) {
        memset(&rc, 0, sizeof(rc));
        rc.pid = (pid_t)pid;
        rc.attached = 0;
        rrc = xom_tx_restore_all(&g_xom_fg_tx, xom_relro_read_qword, xom_relro_write_qword, &rc);
        logmsg(rrc == 0 ? "OK" : "ERROR",
               "xom_fg: unhooked %u RELRO slot(s) back to stock (rc=%d, zero PT_ATTACH)",
               g_xom_fg_tx.count, rrc);
    }

    (void)base;
    g_fg_cave_va = 0ull;
    g_xom_data_va = 0ull;
    g_fg_pad_hooked = 0;
    xom_tx_init(&g_xom_fg_tx);
    return rrc == 0 ? 1 : 0;
}

int xom_fg_check_hz(uint32_t pid, uint64_t base, const struct fg_rt_ctx *c) {
    static struct fg_hz_watch w;
    static uint32_t of, told;
    uint32_t one = 1u;
    if (of != pid) {
        of = pid;
        told = 0u;
        memset(&w, 0, sizeof(w));
    }
    if (told || !g_xom_data_va || strcmp(g_xom_build_name, "60 Hz") != 0 ||
        !fg_hz_seen_120(&w, (uint32_t)c->flip_st_raw[0], (uint32_t)c->flip_st_raw[1]))
        return 0;
    /* The runtime stands aside as soon as it reads a 1 there (is_60hz_mode in fg_runtime.c). */
    if (proc_write(pid, base + vt_profile_get()->force120_status_rva, (const uint8_t *)&one, sizeof(one)))
        return 0;
    told = 1u;
    logmsg("WARN", "xom_fg: the output is 120 Hz and the 60 Hz build is loaded: every frame passes through untouched. "
           "Close and reopen the game to use Frame Generation at 120 Hz");
    notify("display is at 120 Hz. Close GTA VI and reopen it to use frame generation.");
    return 1;
}

/* Live watchdog (up to 15 s real monotonic time): waits for automatic
 * GetFlipStatus self-registration of buf[2] (zero ApplySettings / Pause Menu touch);
 * automatically reverts to 100% stock Data-Only on any error or timeout. */
int xom_fg_watchdog(uint32_t pid, uint64_t base, int *out_hz120) {
    const struct vt_build_profile *prof = vt_profile_get();
    struct fg_rt_ctx ctx;
    uint32_t f120 = 0u;
    unsigned long start_ms = elapsed_ms();
    unsigned long next_log_ms = start_ms + 2000ul;

    if (out_hz120) *out_hz120 = 0;
    while (elapsed_ms() - start_ms < 15000ul) {
        if (kill((pid_t)pid, 0) != 0)
            return 0;
        memset(&ctx, 0, sizeof(ctx));
        if (!proc_read(pid, base + prof->fg_rt_ctx_rva, (uint8_t *)&ctx, sizeof(ctx))) {
            if (!proc_read(pid, base + prof->force120_status_rva, (uint8_t *)&f120, 4) &&
                out_hz120 && f120 == 1u)
                *out_hz120 = 1;

            if (ctx.reg_state & FG_BUFFER_UNSUPPORTED) {
                logmsg("WARN", "xom_fg watchdog: unsupported swapchain format (reg_state=0x%x); reverting",
                       ctx.reg_state);
                xom_unhook_fg_runtime(pid, base);
                return 0;
            }
            if ((ctx.reg_state & 0x10u) && ctx.fg_alloc_rc != 0) {
                logmsg("WARN", "xom_fg watchdog: DirectMemory alloc failed (rc=0x%x); reverting",
                       (unsigned)ctx.fg_alloc_rc);
                xom_unhook_fg_runtime(pid, base);
                return 0;
            }
            if ((ctx.reg_state & 0x10u) && ctx.fg_buf_rc < 0) {
                logmsg("WARN", "xom_fg watchdog: RegisterBuffers2(buf2) failed (rc=0x%x); reverting",
                       (unsigned)ctx.fg_buf_rc);
                xom_unhook_fg_runtime(pid, base);
                return 0;
            }
            if (ctx.reg_state & FG_BUFFER_REGISTERED) {
                logmsg("OK", "xom_fg watchdog: healthy registration (reg_state=0x%x, vo_h=%d, buf_va=0x%llx, phys=0x%llx [%s], %s, hz120=%u, %lums)",
                       ctx.reg_state, ctx.vo_handle, (unsigned long long)ctx.fg_buf_va,
                       (unsigned long long)ctx.fg_buf_phys,
                       ctx.fg_buf_phys ? "KERNEL DMEM" : "Heap3 fallback",
                       (ctx.reg_state & FG_BUFFER_SINGLE_BUF) ? "32MB single" : "64MB dual",
                       (unsigned)(f120 == 1u), elapsed_ms() - start_ms);
                return 1;
            }
            if (elapsed_ms() >= next_log_ms) {
                next_log_ms = elapsed_ms() + 2000ul;
                logmsg("INFO", "xom_fg watchdog t=%lums reg=0x%x flips=%u execs=%u mode=%u vo_h=%d rate=%d alloc=0x%x buf_rc=0x%x buf_va=0x%llx",
                       elapsed_ms() - start_ms, ctx.reg_state, ctx.flip_count, ctx.exec_count,
                       ctx.exec_mode, ctx.vo_handle, ctx.game_flip_rate, (unsigned)ctx.fg_alloc_rc,
                       (unsigned)ctx.fg_buf_rc, (unsigned long long)ctx.fg_buf_va);
            }
        }
        vt_bridge_poll(0);
        usleep(50000);
    }
    logmsg("WARN", "xom_fg watchdog: timed out (15s) reg_state=0x%x flips=%u execs=%u vo_h=%d rate=%d alloc=0x%x map=0x%x buf_rc=0x%x buf_va=0x%llx; reverting",
           ctx.reg_state, ctx.flip_count, ctx.exec_count, ctx.vo_handle, ctx.game_flip_rate,
           (unsigned)ctx.fg_alloc_rc, (unsigned)ctx.fg_map_rc, (unsigned)ctx.fg_buf_rc,
           (unsigned long long)ctx.fg_buf_va);
    xom_unhook_fg_runtime(pid, base);
    return 0;
}

#else
const struct fg_sh_src *fg_sh_test_src = NULL;      /* the tests bring their own */
const struct fg_sh_src *fg_sh_sources(void) {
    static const struct fg_sh_src none[FG_SH_SRCS];
    return fg_sh_test_src ? fg_sh_test_src : none;
}
const struct fg_sh_src *fg_sh_test_grab = NULL;
const struct fg_sh_src *fg_sh_grab_source(void) { return fg_sh_test_grab; }
int find_clean_exec_cave(uint32_t pid, uint64_t base,
                         const uint8_t *patched_blob, size_t blob_sz,
                         size_t magic_off, uint64_t *out_va) {
    const struct vt_build_profile *prof = vt_profile_get();
    uint8_t tail[FG_PASS2_END_RVA - FG_RT_CAVE_MIN_RVA];
    size_t tail_sz = (size_t)(prof->fg_pass2_end_rva - prof->fg_rt_cave_min_rva);
    uint32_t rva = 0;
    if (tail_sz > sizeof(tail))
        tail_sz = sizeof(tail);
    if (blob_sz == 0u || blob_sz > tail_sz)
        return 0;
    if (proc_read(pid, base + prof->fg_rt_cave_min_rva, tail, (uint32_t)tail_sz))
        return 0;
    if (fg_find_eboot_cave_rva(tail, tail_sz, patched_blob, blob_sz, magic_off, &rva)) {
        *out_va = base + rva;
        return 1;
    }
    return 0;
}
int install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already, uint32_t output_res) {
    (void)pid; (void)base; (void)frozen; (void)already; (void)output_res; return 0;
}
void hook_fg_rt_upscalers(uint32_t pid, uint64_t base) { (void)pid; (void)base; }
int  try_hook_pad_shortcut(uint32_t pid, uint64_t base) { (void)pid; (void)base; return 0; }
void wait_and_dump_fg_runtime(uint32_t pid, uint64_t base, uint32_t weather_fix) {
    (void)pid; (void)base; (void)weather_fix;
}
int xom_install_fg_runtime(uint32_t pid, uint64_t base, int *frozen, int *already,
                           uint32_t output_res, int is_pro, uint32_t refresh_hz,
                           uint64_t *out_data_va) {
    (void)pid; (void)base; (void)frozen; (void)already; (void)output_res;
    (void)is_pro; (void)refresh_hz;
    if (out_data_va) *out_data_va = 0ull;
    return 0;
}
int xom_hook_fg_upscalers(uint32_t pid, uint64_t base) { (void)pid; (void)base; return 0; }
int xom_fg_watchdog(uint32_t pid, uint64_t base, int *out_hz120) {
    (void)pid; (void)base; if (out_hz120) *out_hz120 = 0; return 0;
}
int xom_unhook_fg_runtime(uint32_t pid, uint64_t base) { (void)pid; (void)base; return 0; }
int xom_fg_test_hz = 0;                 /* 1 = the next look finds 120 Hz */
int xom_fg_check_hz(uint32_t pid, uint64_t base, const struct fg_rt_ctx *c) {
    int r = xom_fg_test_hz;
    (void)pid; (void)base; (void)c;
    xom_fg_test_hz = 0;
    return r;
}
uint32_t xom_fg_tint_id(void) { return 0x7147u; }
uint32_t xom_fg_test_build = 0x51ceb01du;

uint32_t xom_fg_build_id(void) { return xom_fg_test_build; }
uint32_t xom_fg_test_shaders = 0x5ade5u;
uint32_t xom_fg_test_part[3] = { 0u, 0u, 0u };  /* 0: goes with the number above */
void xom_fg_shaders_id(uint32_t id[4]) {
    id[0] = xom_fg_test_shaders;
    for (unsigned i = 0; i < 3u; i++)
        id[1u + i] = xom_fg_test_part[i] ? xom_fg_test_part[i] : xom_fg_test_shaders * 31u + i + 1u;
}
#endif
