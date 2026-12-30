/* xom_inject.h -- Safe remote executable-page allocation & transactional
 * RELRO GOT/vtable hooking for PS5 FW 14.xx retail XOM.
 *
 * Allocates fresh anonymous pages inside the target game process via
 * ptrace + single-step SYS_mmap + kernel_mprotect(PROT_READ|PROT_EXEC),
 * leaving eboot.bin .text and all prot=0x4 XOM segments 100% untouched.
 */
#ifndef XOM_INJECT_H
#define XOM_INJECT_H

#include <stddef.h>
#include <stdint.h>

#define XOM_TX_MAX_SLOTS 16u
#define XOM_PAGE_SIZE    0x4000ULL /* PS5 userland page size (16 KB) */

/* Magic header stored inside our allocated RW data page (data_va + 0x20) so
 * re-attaching or clean unhook can rediscover code_va and saved GOT/vtable slots. */
#define XOM_DATA_MAGIC   0x3147464d4f585456ULL /* "VTXOMFG1" */

struct xom_got_backup {
    uint64_t slot_va;
    uint64_t orig_val;
    uint64_t hook_val;
    int      applied;
};

struct xom_tx {
    struct xom_got_backup slots[XOM_TX_MAX_SLOTS];
    uint32_t count;
};

/* Callback ABI for host-testable transactional GOT/vtable commit & rollback. */
typedef int (*xom_qword_read_fn)(void *ctx, uint64_t va, uint64_t *out_val);
typedef int (*xom_qword_write_fn)(void *ctx, uint64_t va, uint64_t val);

void xom_tx_init(struct xom_tx *tx);
int  xom_tx_add(struct xom_tx *tx, uint64_t slot_va, uint64_t orig_val, uint64_t hook_val);

/* Applies every slot in `tx` in order, verifying each slot equals orig_val
 * before writing and equals hook_val on readback. If any slot fails, rolls back
 * all previously applied slots in reverse order. Returns 0 on full commit,
 * -1 on cleanly rolled-back failure, -2 if rollback itself had a mismatch. */
int  xom_tx_commit(struct xom_tx *tx, xom_qword_read_fn rfn, xom_qword_write_fn wfn, void *ctx);

/* Restores every applied slot in `tx` back to orig_val in reverse order.
 * Returns 0 if every slot was verified restored, -1 if any restore failed. */
int  xom_tx_restore_all(struct xom_tx *tx, xom_qword_read_fn rfn, xom_qword_write_fn wfn, void *ctx);

/* Builds the 32-byte PIC pass-through counter thunk for Stage 2 minimal hook:
 *   movabs rax, data_va; lock inc qword ptr [rax+8]; jmp qword ptr [rax] */
void xom_build_minhook_thunk(uint8_t out[32], uint64_t data_va);

#ifndef HOST_TEST
#include <sys/types.h>

struct xom_remote_ctx {
    pid_t    pid;
    int      attached;
    lwpid_t  target_tid;
    lwpid_t  susp_tids[256];
    int      susp_cnt;
    uint64_t target_rip;
    uint64_t syscall_va;
    uint64_t code_va;
    uint64_t data_va;
    uint64_t code_sz;
    uint64_t data_sz;
};

/* Scoped-auth ptrace session attach / detach (restores ucred after every call). */
int  xom_pt_attach(struct xom_remote_ctx *rc, pid_t pid);
void xom_pt_detach(struct xom_remote_ctx *rc);

/* Single-step syscall execution (never touches target stack or __cerror). */
int  xom_pt_syscall(struct xom_remote_ctx *rc, int sysno,
                    uint64_t a0, uint64_t a1, uint64_t a2,
                    uint64_t a3, uint64_t a4, uint64_t a5,
                    uint64_t *out_rax, uint64_t *out_rflags);

int  xom_pt_copyin(pid_t pid, uint64_t remote_va, const void *src, size_t len);
int  xom_pt_copyout(pid_t pid, uint64_t remote_va, void *dst, size_t len);

/* Allocates 16 KB RW code page + 16 KB RW data page inside attached target
 * (without sealing code_va yet, so caller can relocate with data_va and seal ONCE). */
int  xom_alloc_rw_pair(struct xom_remote_ctx *rc, size_t code_len, size_t data_len);

/* Writes & verifies code_buf/data_buf while RW, then flips code_va RW -> RX ONCE + msync. */
int  xom_seal_exec_pair(struct xom_remote_ctx *rc,
                        const void *code_buf, size_t code_len,
                        const void *data_buf, size_t data_len);

/* Convenience wrapper: allocates RW pair and immediately seals code_va -> RX once. */
int  xom_alloc_exec_pair(struct xom_remote_ctx *rc,
                         const void *code_buf, size_t code_len,
                         const void *data_buf, size_t data_len);

/* Unmaps code_va / data_va (caller must have already restored hooks & drained). */
void xom_free_exec_pair(struct xom_remote_ctx *rc);

struct xom_crash_info {
    int      sig;
    uint64_t rip;
    uint64_t rsp;
    uint64_t rax;
    uint64_t rdi;
    uint64_t rsi;
    uint64_t r14;
    uint64_t r15;
    uint64_t fault_va;
    int      si_code;
    char     tdname[24];
};

/* Continues an attached process and polls up to timeout_ms for a fatal signal.
 * Returns 1 if a fatal signal was captured in *out, 0 on timeout/exit, -1 on error. */
int  xom_pt_continue_capture(struct xom_remote_ctx *rc, int timeout_ms,
                             struct xom_crash_info *out);

/* Safe non-XOM RELRO 8-byte write (refuses any PF_X / sigtramp_alias address).
 * Uses kernel_mprotect(RW) + PT_IO + readback + kernel_mprotect(orig_prot),
 * with VMA-verified non-XOM ptwalk_write fallback only if PT_IO fails. */
int  xom_relro_read_qword(void *ctx, uint64_t va, uint64_t *out_val);
int  xom_relro_write_qword(void *ctx, uint64_t va, uint64_t val);
#endif /* !HOST_TEST */

#endif /* XOM_INJECT_H */
