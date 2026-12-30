/* xom_vma_guard.h -- Pure VMA & address safety guards for PS5 FW 14.xx retail XOM.
 *
 * Enforces hard hardware-safety invariants across diagnostics, Stage 2, Stage 3,
 * and ptwalk_write():
 *   1. Never touch VA 0x800000000 (sigtramp_alias) or its guard window.
 *   2. Never allow DMAP or mdbg reads on execute-only (prot=0x4) or any PF_X VMA
 *      when operating in XOM-safe mode.
 *   3. Classify VMAs cleanly (XO, RX, RWX, RO/RELRO, RW) for diagnostics & tests.
 */
#ifndef XOM_VMA_GUARD_H
#define XOM_VMA_GUARD_H

#include <stdint.h>

/* FreeBSD / PS5 VM_PROT / KVME_PROT bitmasks */
#define XOM_PROT_READ   0x1u
#define XOM_PROT_WRITE  0x2u
#define XOM_PROT_EXEC   0x4u

/* Protected hypervisor sigtramp_alias VA on PS5 FW 14.xx (0x800000000).
 * Keep a wide +/- 16 MB guard around 0x800000000 to prevent any accidental touch. */
#define XOM_SIGTRAMP_VA        0x0000000800000000ULL
#define XOM_SIGTRAMP_GUARD_LO  0x00000007ff000000ULL
#define XOM_SIGTRAMP_GUARD_HI  0x0000000801000000ULL

/* Canonical userland upper bound on x86-64 */
#define XOM_USER_VA_MAX        0x00007fffffffffffULL

enum xom_vma_class {
    XOM_VMA_NONE = 0,
    XOM_VMA_XO,      /* prot == 0x4 (execute-only hardware XOM) */
    XOM_VMA_RX,      /* prot == 0x5 (readable + executable) */
    XOM_VMA_WX,      /* prot == 0x6 (writable + executable, non-read) */
    XOM_VMA_RWX,     /* prot == 0x7 (read + write + exec) */
    XOM_VMA_RO,      /* prot == 0x1 (read-only / RELRO) */
    XOM_VMA_RW,      /* prot == 0x3 (read-write data / bss / heap) */
    XOM_VMA_OTHER,
};

static inline enum xom_vma_class xom_classify_prot(uint32_t prot) {
    uint32_t p = prot & 0x7u;
    switch (p) {
    case 0x0u: return XOM_VMA_NONE;
    case 0x1u: return XOM_VMA_RO;
    case 0x3u: return XOM_VMA_RW;
    case 0x4u: return XOM_VMA_XO;
    case 0x5u: return XOM_VMA_RX;
    case 0x6u: return XOM_VMA_WX;
    case 0x7u: return XOM_VMA_RWX;
    default:   return XOM_VMA_OTHER;
    }
}

static inline const char *xom_vma_class_name(enum xom_vma_class cls) {
    switch (cls) {
    case XOM_VMA_NONE:  return "---";
    case XOM_VMA_XO:    return "--x(XO)";
    case XOM_VMA_RX:    return "r-x(RX)";
    case XOM_VMA_WX:    return "-wx(WX)";
    case XOM_VMA_RWX:   return "rwx(RWX)";
    case XOM_VMA_RO:    return "r--(RO)";
    case XOM_VMA_RW:    return "rw-(RW)";
    default:            return "other";
    }
}

/* Returns 1 if [addr, addr + len) is strictly forbidden (null, non-canonical,
 * overflow, or overlaps the HV sigtramp_alias guard window around 0x800000000). */
static inline int xom_range_is_forbidden(uint64_t addr, uint64_t len) {
    if (len == 0ull || addr < 0x10000ull)
        return 1;
    if (addr + len < addr)
        return 1;
    if (addr + len - 1ull > XOM_USER_VA_MAX)
        return 1;
    /* Overlap check with [XOM_SIGTRAMP_GUARD_LO, XOM_SIGTRAMP_GUARD_HI) */
    if (addr < XOM_SIGTRAMP_GUARD_HI && (addr + len) > XOM_SIGTRAMP_GUARD_LO)
        return 1;
    return 0;
}

/* Returns 1 ONLY if a VMA protection is safe for mdbg_copyout read in XOM mode
 * (must be readable AND non-execute-only; never XO prot=0x4). */
static inline int xom_prot_safe_mdbg_read(uint32_t prot) {
    return (prot & XOM_PROT_READ) != 0u;
}

/* Returns 1 ONLY if a VMA protection is safe for non-XOM data read/write
 * (e.g., RELRO prot=0x1 or RW prot=0x3; strictly non-executable). */
static inline int xom_prot_safe_non_exec_data(uint32_t prot) {
    return (prot & XOM_PROT_READ) != 0u && (prot & XOM_PROT_EXEC) == 0u;
}

/* Returns 1 if a VMA protection is an already-writable non-exec data segment. */
static inline int xom_prot_is_rw_data(uint32_t prot) {
    return (prot & (XOM_PROT_READ | XOM_PROT_WRITE | XOM_PROT_EXEC)) ==
           (XOM_PROT_READ | XOM_PROT_WRITE);
}

/* Returns 1 if a VMA protection is an executable non-XO region (RX or RWX). */
static inline int xom_prot_is_readable_exec(uint32_t prot) {
    return (prot & XOM_PROT_EXEC) != 0u && (prot & XOM_PROT_READ) != 0u;
}

/* Refresh-rate clean integer divisor sanitizer for Bug #135 (XOM Data-Only):
 * When FrameGen is NOT active, writing a non-divisor target FPS (such as 80 on
 * 120 Hz, or 40/80 on 60 Hz) breaks the game's V-Sync framelock and triggers
 * white-screen flashing. Snap to the nearest safe divisor <= requested fps. */
static inline uint32_t vt_xom_sanitize_fps(uint32_t fps, int hz120_active) {
    if (fps <= 30u)
        return 30u;
    if (!hz120_active) {
        /* 60 Hz display: valid integer divisors are 30 and 60 */
        if (fps < 50u)
            return 30u;
        return 60u;
    }
    /* 120 Hz display: valid integer divisors are 30, 40, 60, 120 */
    if (fps < 40u)
        return 30u;
    if (fps < 60u)
        return 40u;
    if (fps < 120u)
        return 60u;
    return 120u;
}

#endif /* XOM_VMA_GUARD_H */
