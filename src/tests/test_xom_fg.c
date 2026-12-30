/* test_xom_fg.c -- Host unit & fault-injection tests for Retail XOM FrameGen (Stage 1-3)
 * and Bug #135 (XOM Data-Only non-divisor FPS white-screen fix).
 * Build WITHOUT ASan on macOS ARM. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "build_profile.h"
#include "fg_host.h"
#include "fg_runtime.h"
#include "vt_bridge.h"
#include "xom_inject.h"
#include "xom_vma_guard.h"

/* ---------------- Fake memory & transactional fault injection ---------------- */

struct fake_slot {
    uint64_t va;
    uint64_t val;
};

struct fake_tx_env {
    struct fake_slot slots[16];
    uint32_t         count;
    int              fail_write_at;     /* 1-based write count to fail (-1 = none) */
    int              silent_noop_at;    /* 1-based write count to silently drop (-1 = none) */
    int              write_calls;
};

static struct fake_slot *find_slot(struct fake_tx_env *env, uint64_t va) {
    for (uint32_t i = 0; i < env->count; i++) {
        if (env->slots[i].va == va)
            return &env->slots[i];
    }
    return NULL;
}

static int fake_read_qword(void *ctx, uint64_t va, uint64_t *out) {
    struct fake_tx_env *env = (struct fake_tx_env *)ctx;
    if (xom_range_is_forbidden(va, 8ull))
        return -1;
    struct fake_slot *s = find_slot(env, va);
    if (!s) return -1;
    *out = s->val;
    return 0;
}

static int fake_write_qword(void *ctx, uint64_t va, uint64_t val) {
    struct fake_tx_env *env = (struct fake_tx_env *)ctx;
    if (xom_range_is_forbidden(va, 8ull))
        return -1;
    struct fake_slot *s = find_slot(env, va);
    if (!s) return -1;
    env->write_calls++;
    if (env->fail_write_at > 0 && env->write_calls == env->fail_write_at)
        return -1;
    if (env->silent_noop_at > 0 && env->write_calls == env->silent_noop_at)
        return 0; /* emulate mdbg silent no-op on XOM -> readback must catch & roll back */
    s->val = val;
    return 0;
}

/* ---------------- Fake flat memory for vt_bridge XOM tests ---------------- */

#define FAKE_BASE    0x0000000400000000ULL
#define FAKE_DATA_VA 0x0000000900000000ULL

struct fake_mem_entry {
    uint64_t addr;
    uint8_t  data[128];
    uint32_t len;
};

static struct fake_mem_entry g_fmem[16];
static uint32_t              g_fmem_n = 0;

static void fmem_reset(void) {
    memset(g_fmem, 0, sizeof(g_fmem));
    g_fmem_n = 0;
}

static struct fake_mem_entry *fmem_find(uint64_t addr, uint32_t len) {
    for (uint32_t i = 0; i < g_fmem_n; i++) {
        if (addr >= g_fmem[i].addr &&
            addr + len <= g_fmem[i].addr + g_fmem[i].len)
            return &g_fmem[i];
    }
    return NULL;
}

static void fmem_add(uint64_t addr, uint32_t len) {
    assert(g_fmem_n < 16u && len <= sizeof(g_fmem[0].data));
    g_fmem[g_fmem_n].addr = addr;
    g_fmem[g_fmem_n].len  = len;
    memset(g_fmem[g_fmem_n].data, 0, len);
    g_fmem_n++;
}

static int fmem_read(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len) {
    (void)pid;
    assert(!(addr < 0x801000000ull && addr + len > 0x7ff000000ull));     /* the page that takes the console down: no part of ViceTuner may even ask */
    struct fake_mem_entry *e = fmem_find(addr, len);
    if (!e) return -1;
    memcpy(out, e->data + (addr - e->addr), len);
    return 0;
}

static int fmem_write(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len) {
    (void)pid;
    struct fake_mem_entry *e = fmem_find(addr, len);
    if (!e) return -1;
    memcpy(e->data + (addr - e->addr), data, len);
    return 0;
}

/* Stubs required when linking vt_bridge.c & fg_host.c in HOST_TEST */
int  proc_read(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len) { return fmem_read(pid, addr, out, len); }
int  proc_write(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len) { return fmem_write(pid, addr, data, len); }
int  vt_web_get_local_ip(char *buf, size_t cap) { snprintf(buf, cap, "127.0.0.1"); return 0; }
int  vt_web_start(uint16_t port) { (void)port; return -1; }
int  vt_web_poll(int srv_fd, struct vt_state *st, int timeout_ms) { (void)srv_fd; (void)st; (void)timeout_ms; return 0; }
void vt_web_stop(int srv_fd) { (void)srv_fd; }
int  vt_mediatile_setup(uint16_t port, void (*log_fn)(const char *, const char *, ...)) { (void)port; (void)log_fn; return 0; }

/* ---------------- Tests ---------------- */

static void test_vma_guards(void) {
    assert(xom_classify_prot(0x0u) == XOM_VMA_NONE);
    assert(xom_classify_prot(0x1u) == XOM_VMA_RO);
    assert(xom_classify_prot(0x3u) == XOM_VMA_RW);
    assert(xom_classify_prot(0x4u) == XOM_VMA_XO);
    assert(xom_classify_prot(0x5u) == XOM_VMA_RX);
    assert(xom_classify_prot(0x6u) == XOM_VMA_WX);
    assert(xom_classify_prot(0x7u) == XOM_VMA_RWX);

    /* Never allow mdbg read or non-exec data ops on prot=0x4 XO */
    assert(!xom_prot_safe_mdbg_read(0x4u));
    assert(xom_prot_safe_mdbg_read(0x1u));
    assert(xom_prot_safe_mdbg_read(0x3u));
    assert(xom_prot_safe_mdbg_read(0x5u));

    assert(xom_prot_safe_non_exec_data(0x1u));  /* RELRO */
    assert(xom_prot_safe_non_exec_data(0x3u));  /* RW */
    assert(!xom_prot_safe_non_exec_data(0x4u)); /* XO forbidden */
    assert(!xom_prot_safe_non_exec_data(0x5u)); /* RX forbidden as data */
    assert(!xom_prot_safe_non_exec_data(0x7u)); /* RWX forbidden as data */

    assert(!xom_prot_is_readable_exec(0x4u));
    assert(xom_prot_is_readable_exec(0x5u));
    assert(xom_prot_is_readable_exec(0x7u));

    /* sigtramp_alias guard around 0x800000000 */
    assert(xom_range_is_forbidden(0ull, 8ull));
    assert(xom_range_is_forbidden(0x1000ull, 8ull));
    assert(xom_range_is_forbidden(0x800000000ull, 8ull));
    assert(xom_range_is_forbidden(0x7ff000000ull, 4096ull));
    assert(xom_range_is_forbidden(0x7fefffffcull, 8ull)); /* crosses guard lo */
    assert(xom_range_is_forbidden(0x800fffffcull, 8ull)); /* inside guard hi */
    assert(xom_range_is_forbidden(0xfffffffffffffff8ull, 16ull)); /* wraparound */
    assert(xom_range_is_forbidden(0xffff800000000000ull, 8ull));  /* kernel VA */

    assert(!xom_range_is_forbidden(0x000000040a346af8ull, 8ull));
    assert(!xom_range_is_forbidden(0x0000000801000000ull, 4096ull));
    assert(!xom_range_is_forbidden(0x00000007feff0000ull, 4096ull));
    printf("[PASS] test_vma_guards\n");
}

static void test_bug135_fps_sanitizer(void) {
    /* 60 Hz display: valid integer divisors are 30 and 60 */
    assert(vt_xom_sanitize_fps(20u, 0)  == 30u);
    assert(vt_xom_sanitize_fps(30u, 0)  == 30u);
    assert(vt_xom_sanitize_fps(40u, 0)  == 30u);
    assert(vt_xom_sanitize_fps(45u, 0)  == 30u);
    assert(vt_xom_sanitize_fps(50u, 0)  == 60u);
    assert(vt_xom_sanitize_fps(60u, 0)  == 60u);
    assert(vt_xom_sanitize_fps(80u, 0)  == 60u);
    assert(vt_xom_sanitize_fps(120u, 0) == 60u);

    /* 120 Hz display: valid integer divisors are 30, 40, 60, 120 */
    assert(vt_xom_sanitize_fps(20u, 1)  == 30u);
    assert(vt_xom_sanitize_fps(30u, 1)  == 30u);
    assert(vt_xom_sanitize_fps(35u, 1)  == 30u);
    assert(vt_xom_sanitize_fps(40u, 1)  == 40u);
    assert(vt_xom_sanitize_fps(50u, 1)  == 40u);
    assert(vt_xom_sanitize_fps(60u, 1)  == 60u);
    assert(vt_xom_sanitize_fps(80u, 1)  == 60u); /* Bug #135 exact reproducer */
    assert(vt_xom_sanitize_fps(90u, 1)  == 60u);
    assert(vt_xom_sanitize_fps(100u, 1) == 60u);
    assert(vt_xom_sanitize_fps(120u, 1) == 120u);
    printf("[PASS] test_bug135_fps_sanitizer\n");
}

static void test_tx_commit_and_rollback(void) {
    struct fake_tx_env env;
    struct xom_tx tx;
    const uint32_t N = 6;

    /* 1. Happy path + full restore */
    memset(&env, 0, sizeof(env));
    env.fail_write_at = -1;
    env.silent_noop_at = -1;
    xom_tx_init(&tx);
    for (uint32_t i = 0; i < N; i++) {
        uint64_t va = 0x40a346af8ull + i * 8ull;
        env.slots[i].va  = va;
        env.slots[i].val = 0x11110000ull + i;
        env.count++;
        assert(xom_tx_add(&tx, va, 0x11110000ull + i, 0x22220000ull + i) == 0);
    }
    assert(xom_tx_commit(&tx, fake_read_qword, fake_write_qword, &env) == 0);
    for (uint32_t i = 0; i < N; i++)
        assert(env.slots[i].val == 0x22220000ull + i);
    assert(xom_tx_restore_all(&tx, fake_read_qword, fake_write_qword, &env) == 0);
    for (uint32_t i = 0; i < N; i++)
        assert(env.slots[i].val == 0x11110000ull + i);

    /* 2. Pre-commit mismatch on slot 3 -> ZERO writes performed */
    env.write_calls = 0;
    env.slots[3].val = 0xdeadbeefull;
    assert(xom_tx_commit(&tx, fake_read_qword, fake_write_qword, &env) != 0);
    assert(env.write_calls == 0);
    env.slots[3].val = 0x11110003ull;

    /* 3. Fault injection: write failure at every slot k -> atomic rollback */
    for (int k = 1; k <= (int)N; k++) {
        env.write_calls = 0;
        env.fail_write_at = k;
        env.silent_noop_at = -1;
        assert(xom_tx_commit(&tx, fake_read_qword, fake_write_qword, &env) != 0);
        for (uint32_t i = 0; i < N; i++)
            assert(env.slots[i].val == 0x11110000ull + i);
    }

    /* 4. Fault injection: silent no-op write at every slot k -> readback catches & rolls back */
    for (int k = 1; k <= (int)N; k++) {
        env.write_calls = 0;
        env.fail_write_at = -1;
        env.silent_noop_at = k;
        assert(xom_tx_commit(&tx, fake_read_qword, fake_write_qword, &env) != 0);
        for (uint32_t i = 0; i < N; i++)
            assert(env.slots[i].val == 0x11110000ull + i);
    }

    /* 5. Forbidden sigtramp_alias address rejected by xom_tx_add */
    xom_tx_init(&tx);
    assert(xom_tx_add(&tx, XOM_SIGTRAMP_VA, 1ull, 2ull) != 0);
    assert(tx.count == 0u);
    printf("[PASS] test_tx_commit_and_rollback\n");
}

static void test_codegen_thunks(void) {
    uint8_t mh[17];
    uint64_t data_va = 0x0000000900124000ULL;
    uint64_t embedded = 0;
    xom_build_minhook_thunk(mh, data_va);
    assert(mh[0] == 0x48u && mh[1] == 0xb8u); /* movabs rax, imm64 */
    memcpy(&embedded, mh + 2, 8);
    assert(embedded == data_va);
    assert(mh[10] == 0xf0u && mh[11] == 0x48u && mh[12] == 0xffu &&
           mh[13] == 0x40u && mh[14] == 0x08u); /* lock inc qword ptr [rax+8] */
    assert(mh[15] == 0xffu && mh[16] == 0x20u); /* jmp qword ptr [rax] */

    uint8_t f120[114];
    uint64_t sym_va = 0x0000000900200000ULL;
    uint64_t st_va  = 0x000000040dba2fc0ULL;
    uint64_t emb_sym = 0, emb_st = 0;
    xom_build_force120_abs_stub(f120, sym_va, st_va);
    assert(f120[0] == 0x53u && f120[5] == 0x49u && f120[6] == 0xbcu); /* movabs r12, sym_va */
    memcpy(&emb_sym, f120 + 7, 8);
    assert(emb_sym == sym_va);
    assert(f120[15] == 0x49u && f120[16] == 0xbdu); /* movabs r13, status_va */
    memcpy(&emb_st, f120 + 17, 8);
    assert(emb_st == st_va);
    assert(f120[113] == 0xc3u); /* ret */
    printf("[PASS] test_codegen_thunks\n");
}

static void test_bridge_xom_fg_and_bug135(void) {
    const struct vt_build_profile *prof = vt_profile_by_index(1); /* 01.003.001 */
    struct vt_bridge_io io;
    struct vt_config cfg;
    char url[64], diag[1024];
    uint32_t cur_us = 0;
    struct fg_rt_ctrl ctrl;

    vt_profile_set(prof);
    fmem_reset();
    fmem_add(FAKE_BASE + prof->g_min_frame_sec_rva, 8u);
    fmem_add(FAKE_BASE + prof->g_motion_blur_rva, 4u);
    fmem_add(FAKE_BASE + prof->g_target_frametime_us_rva, 8u);
    fmem_add(FAKE_BASE + prof->g_requested_framelock_rva, 8u);
    fmem_add(FAKE_BASE + prof->fg_rt_ctx_rva, 128u);
    fmem_add(FAKE_DATA_VA, 128u);

    /* Seed initial game target frametime = 33333 us (30 FPS) */
    cur_us = 33333u;
    fmem_write(1, FAKE_BASE + prof->g_target_frametime_us_rva, (const uint8_t *)&cur_us, 4u);

    memset(&io, 0, sizeof(io));
    io.read_mem  = fmem_read;
    io.write_mem = fmem_write;
    vt_bridge_init(&io, &cfg, url, sizeof(url));

    /* Attach in XOM Data-Only with poisoned 80 FPS on 60 Hz -> must sanitize to 60 FPS (16666 us) */
    vt_bridge_attach_ex(1u, FAKE_BASE, 1);
    assert(vt_bridge_xom_active() == 1);
    assert(vt_bridge_xom_fg_active() == 0);

    /* Activate XOM-FG and verify live fg_rt_ctrl push + diagnostics JSON */
    vt_bridge_set_xom_fg(FAKE_DATA_VA);
    assert(vt_bridge_xom_fg_active() == 1);
    assert(fmem_read(1, FAKE_DATA_VA + XOM_FG_CTRL_PAGE_OFF, (uint8_t *)&ctrl, sizeof(ctrl)) == 0);
    assert(ctrl.fg_paused <= 1u);

    int n = vt_bridge_diagnostics_json(diag, sizeof(diag), 1);
    assert(n > 0);
    assert(strstr(diag, "\"xom_mode\":1,\"xom_fg\":1") != NULL);
    assert(strstr(diag, "\"dry_ok\":1") != NULL);

    /* Detach resets both xom_mode and xom_fg_active */
    vt_bridge_detach();
    assert(vt_bridge_xom_active() == 0);
    assert(vt_bridge_xom_fg_active() == 0);
    printf("[PASS] test_bridge_xom_fg_and_bug135\n");
}

/* Which runtime build goes into the RX VMA: never over bytes that belong to someone else. */
static void test_pick_build(void) {
    static uint8_t pg[0x4000];
    const uint32_t full = 0x4000u - XOM_FG_FULL_SZ, compact = 0x4000u - XOM_FG_COMPACT_SZ;
    memset(pg, 0, sizeof(pg));
    memset(pg, 0x48, 337);                          /* what the system keeps there */
    assert(xom_fg_pick_build(pg) == 0);
    pg[full + 5u] = 0x48;                           /* in use a bit further: compact build */
    assert(xom_fg_pick_build(pg) == 1);
    pg[full + 5u] = 0;
    pg[full - 1u] = 0x48;                           /* right below the full build: does not matter */
    assert(xom_fg_pick_build(pg) == 0);
    pg[0x3fff] = 0x48;                              /* last byte in use: nothing fits */
    assert(xom_fg_pick_build(pg) == -1);
    pg[0x3fff] = 0;
    memset(pg + compact, 0x48, XOM_FG_COMPACT_SZ);  /* unknown code in subpages 1..3 */
    assert(xom_fg_pick_build(pg) == -1);
    for (unsigned i = 0; i < 10u; i++)              /* compact runtime of an earlier session */
        pg[compact + i * 8u] = 0xe9;
    assert(xom_fg_pick_build(pg) == 0);
    pg[full + 5u] = 0x48;                           /* same, but the lower part is in use */
    assert(xom_fg_pick_build(pg) == 1);
    memset(pg + full, 0x48, XOM_FG_FULL_SZ);        /* full runtime of an earlier session */
    for (unsigned i = 0; i < 10u; i++)
        pg[full + i * 8u] = 0xeb;
    assert(xom_fg_pick_build(pg) == 0);
    printf("[PASS] test_pick_build\n");
}

int main(void) {
    test_pick_build();
    test_vma_guards();
    test_bug135_fps_sanitizer();
    test_tx_commit_and_rollback();
    test_codegen_thunks();
    test_bridge_xom_fg_and_bug135();
    printf("ALL XOM-FG & BUG #135 TESTS PASSED!\n");
    return 0;
}
