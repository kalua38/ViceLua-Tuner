/* xom_inject.c -- Safe remote executable-page allocation & transactional
 * RELRO GOT/vtable hooking for PS5 FW 14.xx retail XOM. */
#include "xom_inject.h"
#include "xom_vma_guard.h"

#include <string.h>

void xom_tx_init(struct xom_tx *tx) {
    if (tx)
        memset(tx, 0, sizeof(*tx));
}

int xom_tx_add(struct xom_tx *tx, uint64_t slot_va, uint64_t orig_val, uint64_t hook_val) {
    if (!tx || tx->count >= XOM_TX_MAX_SLOTS)
        return -1;
    if (xom_range_is_forbidden(slot_va, 8u) || !orig_val || !hook_val)
        return -1;
    tx->slots[tx->count].slot_va  = slot_va;
    tx->slots[tx->count].orig_val = orig_val;
    tx->slots[tx->count].hook_val = hook_val;
    tx->slots[tx->count].applied  = 0;
    tx->count++;
    return 0;
}

int xom_tx_commit(struct xom_tx *tx, xom_qword_read_fn rfn, xom_qword_write_fn wfn, void *ctx) {
    uint32_t i;
    if (!tx || !rfn || !wfn || tx->count == 0u)
        return -1;

    /* Phase 1: pre-verify ALL slots still hold their exact expected orig_val
     * (or are already hooked to hook_val) before writing ANY slot. */
    for (i = 0u; i < tx->count; i++) {
        uint64_t cur = 0ull;
        if (xom_range_is_forbidden(tx->slots[i].slot_va, 8u))
            return -1;
        if (rfn(ctx, tx->slots[i].slot_va, &cur) != 0)
            return -1;
        if (cur != tx->slots[i].orig_val && cur != tx->slots[i].hook_val)
            return -1;
    }

    /* Phase 2: write & readback-verify each slot; rollback on any failure. */
    for (i = 0u; i < tx->count; i++) {
        uint64_t cur = 0ull, rb = 0ull;
        if (rfn(ctx, tx->slots[i].slot_va, &cur) != 0)
            goto fail;
        if (cur == tx->slots[i].hook_val) {
            tx->slots[i].applied = 1;
            continue;
        }
        if (wfn(ctx, tx->slots[i].slot_va, tx->slots[i].hook_val) != 0 ||
            rfn(ctx, tx->slots[i].slot_va, &rb) != 0 ||
            rb != tx->slots[i].hook_val) {
            /* Best-effort restore of current slot in case write partially landed */
            (void)wfn(ctx, tx->slots[i].slot_va, tx->slots[i].orig_val);
            goto fail;
        }
        tx->slots[i].applied = 1;
    }
    return 0;

fail:
    if (xom_tx_restore_all(tx, rfn, wfn, ctx) != 0)
        return -2;
    return -1;
}

int xom_tx_restore_all(struct xom_tx *tx, xom_qword_read_fn rfn, xom_qword_write_fn wfn, void *ctx) {
    int ok = 1;
    uint32_t i;
    if (!tx || !rfn || !wfn)
        return -1;
    for (i = tx->count; i > 0u; i--) {
        struct xom_got_backup *s = &tx->slots[i - 1u];
        uint64_t rb = 0ull;
        if (!s->applied)
            continue;
        if (wfn(ctx, s->slot_va, s->orig_val) != 0 ||
            rfn(ctx, s->slot_va, &rb) != 0 ||
            rb != s->orig_val) {
            ok = 0;
        } else {
            s->applied = 0;
        }
    }
    return ok ? 0 : -1;
}

void xom_build_minhook_thunk(uint8_t out[32], uint64_t data_va) {
    memset(out, 0x90, 32);
    /* movabs rax, data_va */
    out[0] = 0x48;
    out[1] = 0xb8;
    memcpy(out + 2, &data_va, 8);
    /* lock inc qword ptr [rax + 8] */
    out[10] = 0xf0;
    out[11] = 0x48;
    out[12] = 0xff;
    out[13] = 0x40;
    out[14] = 0x08;
    /* jmp qword ptr [rax] */
    out[15] = 0xff;
    out[16] = 0x20;
}

#ifndef HOST_TEST
#include <errno.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <machine/reg.h>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

#include "proc_io.h"
#include "ptwalk.h"

#define XOM_AUTHID_DBG 0x4800000000010003ULL

static long xom_sys_ptrace(int req, pid_t pid, void *addr, int data) {
    static const uint8_t all_caps[16] = {
        0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
        0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff
    };
    pid_t me = getpid();
    uint64_t orig_auth = kernel_get_ucred_authid(me);
    uint8_t orig_caps[16];
    if (!orig_auth || kernel_get_ucred_caps(me, orig_caps) != 0)
        return -1;
    if (kernel_set_ucred_authid(me, XOM_AUTHID_DBG) != 0 ||
        kernel_set_ucred_caps(me, all_caps) != 0) {
        (void)kernel_set_ucred_authid(me, orig_auth);
        (void)kernel_set_ucred_caps(me, orig_caps);
        return -1;
    }
    long rc = syscall(SYS_ptrace, req, (long)pid, (long)(uintptr_t)addr, (long)data);
    (void)kernel_set_ucred_authid(me, orig_auth);
    (void)kernel_set_ucred_caps(me, orig_caps);
    return rc;
}

static int xom_wait_stopped(pid_t pid, int timeout_ms) {
    int waited = 0;
    while (waited <= timeout_ms) {
        int st = 0;
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid)
            return WIFSTOPPED(st) ? 0 : -1;
        if (r < 0)
            return -1;
        usleep(5000);
        waited += 5;
    }
    return -1;
}

int xom_pt_attach(struct xom_remote_ctx *rc, pid_t pid) {
    intptr_t gp;
    uint32_t eb_h = 0;
    uint64_t eb_lo = 0, eb_hi = 0;
    if (!rc || pid <= 0)
        return -1;
    memset(rc, 0, sizeof(*rc));
    rc->pid = pid;

    gp = kernel_dynlib_resolve(pid, 0x1, "HoLVWNanBBc");
    if (!gp)
        gp = kernel_dynlib_resolve(pid, 0x2001, "HoLVWNanBBc");
    if (!gp)
        return -1;
    rc->syscall_va = (uint64_t)gp + 0xaULL;

    if (kernel_dynlib_handle(pid, "eboot.bin", &eb_h) == 0 && eb_h != 0) {
        intptr_t b = kernel_dynlib_mapbase_addr(pid, eb_h);
        if (b > 0) {
            eb_lo = (uint64_t)b;
            eb_hi = eb_lo + 0x09000000ULL; /* eboot.bin .text (~142 MiB) */
        }
    }

    /* CRITICAL (FreeBSD ERESTART safety): NEVER call PT_SETREGS/PT_STEP on a
     * thread stopped inside a libkernel syscall (doing so cancels td_errno=ERESTART
     * and returns the syscall number in RAX, corrupting SceSaveData/Scaleform/Phone!).
     * Instead, pick a thread actively executing userland code inside eboot.bin
     * (guaranteed non-syscall) and PT_SUSPEND all other threads during PT_STEP. */
    for (int attempt = 0; attempt < 25; attempt++) {
        lwpid_t lwps[256];
        int nlwp = 0;
        long got = -1;
        lwpid_t chosen = 0;
        uint64_t chosen_rip = 0;

        if (xom_sys_ptrace(PT_ATTACH, pid, 0, 0) != 0)
            return -1;
        if (xom_wait_stopped(pid, 3000) != 0) {
            (void)xom_sys_ptrace(PT_DETACH, pid, 0, 0);
            (void)kill(pid, SIGCONT);
            return -1;
        }

        nlwp = (int)xom_sys_ptrace(PT_GETNUMLWPS, pid, 0, 0);
        if (nlwp > 256) nlwp = 256;
        if (nlwp > 0)
            got = xom_sys_ptrace(PT_GETLWPLIST, pid, lwps, nlwp);
        int cnt = (got > 0) ? (int)got : ((got == 0) ? nlwp : 0);
        if (cnt > 256) cnt = 256;
        for (int i = 0; i < cnt; i++) {
            struct reg r;
            if (lwps[i] <= 0) continue;
            if (xom_sys_ptrace(PT_GETREGS, (pid_t)lwps[i], &r, 0) == 0) {
                uint64_t rip = (uint64_t)r.r_rip;
                if (eb_lo && rip >= eb_lo && rip < eb_hi) {
                    chosen = lwps[i];
                    chosen_rip = rip;
                    break;
                }
            }
        }

        if (chosen != 0) {
            rc->target_tid = chosen;
            rc->target_rip = chosen_rip;
            rc->susp_cnt   = 0;
            for (int i = 0; i < cnt; i++) {
                if (lwps[i] <= 0 || lwps[i] == chosen) continue;
                if (xom_sys_ptrace(PT_SUSPEND, (pid_t)lwps[i], 0, 0) == 0 && rc->susp_cnt < 256)
                    rc->susp_tids[rc->susp_cnt++] = lwps[i];
            }
            rc->attached = 1;
            return 0;
        }

        /* No thread in eboot.bin at this instant: detach cleanly (zero regs touched ->
         * FreeBSD preserves ERESTART for all syscall threads) and retry after 10 ms. */
        (void)xom_sys_ptrace(PT_DETACH, pid, 0, 0);
        usleep(10000);
    }
    return -1;
}

void xom_pt_detach(struct xom_remote_ctx *rc) {
    if (!rc || !rc->attached)
        return;
    for (int i = 0; i < rc->susp_cnt; i++)
        (void)xom_sys_ptrace(PT_RESUME, (pid_t)rc->susp_tids[i], 0, 0);
    rc->susp_cnt = 0;
    (void)xom_sys_ptrace(PT_DETACH, rc->pid, 0, 0);
    rc->attached = 0;
}

int xom_pt_syscall(struct xom_remote_ctx *rc, int sysno,
                   uint64_t a0, uint64_t a1, uint64_t a2,
                   uint64_t a3, uint64_t a4, uint64_t a5,
                   uint64_t *out_rax, uint64_t *out_rflags) {
    struct reg bak, cur, post;
    pid_t tid;
    if (!rc || !rc->attached || !rc->syscall_va)
        return -1;
    tid = rc->target_tid ? (pid_t)rc->target_tid : rc->pid;
    if (xom_sys_ptrace(PT_GETREGS, tid, &bak, 0) != 0)
        return -1;
    memcpy(&cur, &bak, sizeof(cur));
    cur.r_rip = (register_t)rc->syscall_va;
    cur.r_rax = (register_t)sysno;
    cur.r_rdi = (register_t)a0;
    cur.r_rsi = (register_t)a1;
    cur.r_rdx = (register_t)a2;
    cur.r_r10 = (register_t)a3;
    cur.r_r8  = (register_t)a4;
    cur.r_r9  = (register_t)a5;
    if (xom_sys_ptrace(PT_SETREGS, tid, &cur, 0) != 0)
        return -1;
    if (xom_sys_ptrace(PT_STEP, tid, (void *)1, 0) != 0 ||
        xom_wait_stopped(rc->pid, 2000) != 0) {
        (void)xom_sys_ptrace(PT_SETREGS, tid, &bak, 0);
        return -1;
    }
    if (xom_sys_ptrace(PT_GETREGS, tid, &post, 0) != 0) {
        (void)xom_sys_ptrace(PT_SETREGS, tid, &bak, 0);
        return -1;
    }
    if (xom_sys_ptrace(PT_SETREGS, tid, &bak, 0) != 0)
        return -1;
    if (out_rax)    *out_rax    = (uint64_t)post.r_rax;
    if (out_rflags) *out_rflags = (uint64_t)post.r_rflags;
    return 0;
}

int xom_pt_copyin(pid_t pid, uint64_t remote_va, const void *src, size_t len) {
    struct ptrace_io_desc iod;
    if (!src || len == 0 || xom_range_is_forbidden(remote_va, len))
        return -1;
    iod.piod_op   = PIOD_WRITE_D;
    iod.piod_offs = (void *)(uintptr_t)remote_va;
    iod.piod_addr = (void *)(uintptr_t)src;
    iod.piod_len  = len;
    return xom_sys_ptrace(PT_IO, pid, &iod, 0) == 0 ? 0 : -1;
}

int xom_pt_copyout(pid_t pid, uint64_t remote_va, void *dst, size_t len) {
    struct ptrace_io_desc iod;
    if (!dst || len == 0 || xom_range_is_forbidden(remote_va, len))
        return -1;
    iod.piod_op   = PIOD_READ_D;
    iod.piod_offs = (void *)(uintptr_t)remote_va;
    iod.piod_addr = dst;
    iod.piod_len  = len;
    return xom_sys_ptrace(PT_IO, pid, &iod, 0) == 0 ? 0 : -1;
}

static uint64_t xom_align_pg(size_t sz) {
    uint64_t u = (uint64_t)sz;
    if (u == 0ull)
        return XOM_PAGE_SIZE;
    return (u + XOM_PAGE_SIZE - 1ull) & ~(XOM_PAGE_SIZE - 1ull);
}

int xom_alloc_rw_pair(struct xom_remote_ctx *rc, size_t code_len, size_t data_len) {
    uint64_t test_pid = 0, rfl = 0;
    uint64_t cva = 0, dva = 0, csz, dsz;

    if (!rc || !rc->attached || code_len == 0u || code_len > XOM_PAGE_SIZE ||
        data_len > XOM_PAGE_SIZE)
        return -1;

    /* 1. Self-test single-step syscall with zero-side-effect SYS_getpid. */
    if (xom_pt_syscall(rc, SYS_getpid, 0,0,0,0,0,0, &test_pid, &rfl) != 0 ||
        (rfl & 1u) != 0u || test_pid != (uint64_t)rc->pid)
        return -1;

    csz = xom_align_pg(code_len);
    dsz = xom_align_pg(data_len ? data_len : XOM_PAGE_SIZE);

    /* 2. Allocate anonymous RW code page & data page inside game process. */
    if (xom_pt_syscall(rc, SYS_mmap, 0, csz, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, (uint64_t)-1, 0,
                       &cva, &rfl) != 0 ||
        (rfl & 1u) != 0u || xom_range_is_forbidden(cva, csz))
        return -1;

    if (xom_pt_syscall(rc, SYS_mmap, 0, dsz, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, (uint64_t)-1, 0,
                       &dva, &rfl) != 0 ||
        (rfl & 1u) != 0u || xom_range_is_forbidden(dva, dsz)) {
        (void)xom_pt_syscall(rc, SYS_munmap, cva, csz, 0,0,0,0, NULL, NULL);
        return -1;
    }

    rc->code_va = cva;
    rc->data_va = dva;
    rc->code_sz = csz;
    rc->data_sz = dsz;
    return 0;
}

int xom_seal_exec_pair(struct xom_remote_ctx *rc,
                       const void *code_buf, size_t code_len,
                       const void *data_buf, size_t data_len) {
    uint8_t rb[0x4000];
    int prot_now;

    if (!rc || !rc->attached || !rc->code_va || !rc->data_va ||
        !code_buf || code_len == 0u || code_len > rc->code_sz ||
        data_len > rc->data_sz)
        return -1;

    /* 1. Write & verify code page while RW. */
    if (xom_pt_copyin(rc->pid, rc->code_va, code_buf, code_len) != 0 ||
        xom_pt_copyout(rc->pid, rc->code_va, rb, code_len) != 0 ||
        memcmp(rb, code_buf, code_len) != 0)
        return -1;

    /* 2. Write & verify data page if initial content supplied. */
    if (data_buf && data_len > 0u) {
        if (xom_pt_copyin(rc->pid, rc->data_va, data_buf, data_len) != 0 ||
            xom_pt_copyout(rc->pid, rc->data_va, rb, data_len) != 0 ||
            memcmp(rb, data_buf, data_len) != 0)
            return -1;
    }

    /* 3. Flip code page ONCE to strict W^X PROT_READ | PROT_EXEC (exact Stage 2 / elfldr sequence). */
    if (kernel_mprotect(rc->pid, rc->code_va, rc->code_sz, PROT_READ | PROT_EXEC) != 0)
        return -1;
    prot_now = kernel_get_vmem_protection(rc->pid, rc->code_va, rc->code_sz);
    if (prot_now != (PROT_READ | PROT_EXEC))
        return -1;
    (void)xom_pt_syscall(rc, SYS_msync, rc->code_va, rc->code_sz, MS_SYNC, 0,0,0, NULL, NULL);
    return 0;
}

int xom_alloc_exec_pair(struct xom_remote_ctx *rc,
                        const void *code_buf, size_t code_len,
                        const void *data_buf, size_t data_len) {
    if (xom_alloc_rw_pair(rc, code_len, data_len) != 0)
        return -1;
    if (xom_seal_exec_pair(rc, code_buf, code_len, data_buf, data_len) != 0) {
        xom_free_exec_pair(rc);
        return -1;
    }
    return 0;
}

void xom_free_exec_pair(struct xom_remote_ctx *rc) {
    if (!rc || !rc->attached)
        return;
    if (rc->code_va && rc->code_sz) {
        (void)xom_pt_syscall(rc, SYS_munmap, rc->code_va, rc->code_sz, 0,0,0,0, NULL, NULL);
        rc->code_va = 0;
        rc->code_sz = 0;
    }
    if (rc->data_va && rc->data_sz) {
        (void)xom_pt_syscall(rc, SYS_munmap, rc->data_va, rc->data_sz, 0,0,0,0, NULL, NULL);
        rc->data_va = 0;
        rc->data_sz = 0;
    }
}

int xom_pt_continue_capture(struct xom_remote_ctx *rc, int timeout_ms,
                            struct xom_crash_info *out) {
    int waited = 0;
    if (!rc || !rc->attached || !out)
        return -1;
    memset(out, 0, sizeof(*out));
    if (xom_sys_ptrace(PT_CONTINUE, rc->pid, (void *)1, 0) != 0)
        return -1;
    while (waited < timeout_ms) {
        int st = 0;
        pid_t r = waitpid(rc->pid, &st, WNOHANG);
        if (r == rc->pid) {
            if (WIFSTOPPED(st)) {
                int sig = WSTOPSIG(st);
                if (sig == SIGSTOP || sig == SIGCONT || sig == SIGCHLD || sig == SIGWINCH) {
                    (void)xom_sys_ptrace(PT_CONTINUE, rc->pid, (void *)1, 0);
                    continue;
                }
                struct reg regs;
                struct ptrace_lwpinfo lwp;
                memset(&regs, 0, sizeof(regs));
                memset(&lwp, 0, sizeof(lwp));
                (void)xom_sys_ptrace(PT_LWPINFO, rc->pid, &lwp, (int)sizeof(lwp));
                (void)xom_sys_ptrace(PT_GETREGS, lwp.pl_lwpid ? (pid_t)lwp.pl_lwpid : rc->pid, &regs, 0);
                out->sig      = sig;
                out->rip      = (uint64_t)regs.r_rip;
                out->rsp      = (uint64_t)regs.r_rsp;
                out->rax      = (uint64_t)regs.r_rax;
                out->rdi      = (uint64_t)regs.r_rdi;
                out->rsi      = (uint64_t)regs.r_rsi;
                out->r14      = (uint64_t)regs.r_r14;
                out->r15      = (uint64_t)regs.r_r15;
                out->fault_va = (uint64_t)(uintptr_t)lwp.pl_siginfo.si_addr;
                out->si_code  = lwp.pl_siginfo.si_code;
                memcpy(out->tdname, lwp.pl_tdname, sizeof(out->tdname) - 1u);
                return 1;
            }
            return 0; /* exited */
        }
        if (r < 0)
            return -1;
        usleep(20000);
        waited += 20;
    }
    /* Timeout without crash -> stop & return 0 so caller can detach cleanly */
    (void)kill(rc->pid, SIGSTOP);
    (void)xom_wait_stopped(rc->pid, 1000);
    return 0;
}

int xom_relro_read_qword(void *ctx, uint64_t va, uint64_t *out_val) {
    struct xom_remote_ctx *rc = (struct xom_remote_ctx *)ctx;
    int prot;
    if (!rc || !out_val || xom_range_is_forbidden(va, 8u))
        return -1;
    prot = kernel_get_vmem_protection(rc->pid, va, 8u);
    if (prot < 0 || !xom_prot_safe_non_exec_data((uint32_t)prot))
        return -1;
    if (rc->attached && xom_pt_copyout(rc->pid, va, out_val, 8u) == 0)
        return 0;
    return mdbg_copyout(rc->pid, (intptr_t)va, out_val, 8u) == 0 ? 0 : -1;
}

int xom_relro_write_qword(void *ctx, uint64_t va, uint64_t val) {
    struct xom_remote_ctx *rc = (struct xom_remote_ctx *)ctx;
    int orig_prot;
    uint64_t pg_va, rb = 0ull;
    int written = 0;

    if (!rc || xom_range_is_forbidden(va, 8u))
        return -1;
    orig_prot = kernel_get_vmem_protection(rc->pid, va, 8u);
    /* HARD SAFETY GUARD: refuse any execute-only or executable VMA! */
    if (orig_prot < 0 || !xom_prot_safe_non_exec_data((uint32_t)orig_prot))
        return -1;

    pg_va = va & ~(XOM_PAGE_SIZE - 1ull);

    /* Preferred path (zero DMAP): temporary kernel_mprotect(RW) + PT_IO write. */
    if (rc->attached) {
        int need_restore = ((orig_prot & PROT_WRITE) == 0);
        if (!need_restore ||
            (kernel_mprotect(rc->pid, pg_va, XOM_PAGE_SIZE, orig_prot | PROT_WRITE) == 0 &&
             kernel_get_vmem_protection(rc->pid, va, 8u) == (orig_prot | PROT_WRITE))) {
            if (xom_pt_copyin(rc->pid, va, &val, 8u) == 0 &&
                xom_pt_copyout(rc->pid, va, &rb, 8u) == 0 &&
                rb == val) {
                written = 1;
            }
            if (need_restore)
                (void)kernel_mprotect(rc->pid, pg_va, XOM_PAGE_SIZE, orig_prot);
        }
    }

    /* Safe non-XOM fallback: DMAP page-table walk ONLY on verified non-exec data VMA. */
    if (!written) {
        const int wrc = ptwalk_write((uint32_t)rc->pid, va, &val, 8u), rrc = wrc == PTWALK_OK ? mdbg_copyout(rc->pid, (intptr_t)va, &rb, 8u) : -1;
        if (wrc == PTWALK_OK && rrc == 0 && rb == val)
            written = 1;
        else
            logmsg("WARN", "write of 0x%llx at 0x%llx (protection %d) not taken: %s (rc %d), read back %d 0x%llx", (unsigned long long)val, (unsigned long long)va, orig_prot,
                   wrc == PTWALK_OK ? "written, another page is read" : wrc == PTWALK_RESOLVE_FAILED ? "the page is not in the page table" : wrc == PTWALK_COPY_FAILED ? "the copy was refused" : "what was written is not there",
                   wrc, rrc, (unsigned long long)rb);
    }

    return written ? 0 : -1;
}
#endif /* !HOST_TEST */
