/* The runtime with fg_tint.h against the proven one: the whole of run_upscaler_frame in the finished machine code of both, over the same random games, with
 * the new word at 0. Everything they leave must be the same, word for word: context, our memory, the data page, the game's command buffer, and which
 * functions of the system were called with what. The one difference allowed: the place where the new one notes the upscaler's first argument.
 * From src/, after make: cc -arch x86_64 -Wall -Wextra -Werror -O1 -Icore -Ifg -Ivt -I. tests/test_fg_tint_same.c -o /tmp/t && /tmp/t */
#include <assert.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <stdio.h>
#include <string.h>
#include "fg_copy.h"
#include "fg_shkit.h"
#include "fg_sched.h"
#include "fg_host.h"
#include "fg_runtime_blob.h"
#include "fg_tint.h"
#define PAGE 0x4000u
#define SCR  (FG_BUF3_OFF - FG_SCRATCH_OFF)
#define ENTRY 0x9ecu                                /* of both: checked by its first bytes */
static uint8_t *code[2], *page, *buf, *game;
static uint32_t *seg;
static struct { struct fg_rt_ctx c; struct fg_agc_cb cb; uint64_t log[64], n, now, ret; } g;
static uint64_t rnd = 88172645463325252ull;
static uint32_t R(uint32_t n) { rnd ^= rnd << 13; rnd ^= rnd >> 7; rnd ^= rnd << 17; return (uint32_t)(rnd >> 20) % n; }
static void lg(uint64_t a, uint64_t b) { assert(g.n < 60u); g.log[g.n++] = a; g.log[g.n++] = b; }
static uint32_t shape, nop_kind;
static uint64_t f_time(void) { return g.now += 7u; }
static int f_sleep(uint32_t us) { lg(1u, us); g.now += us; return 0; }
static uint32_t *f_nop(void *cb, uint32_t n) {
    struct fg_agc_cb *b = cb;
    uint32_t *at = b->up;
    lg(2u, n);
    if (nop_kind == 2u) return NULL;
    n += nop_kind == 1u;
    at[0] = 0xc0001000u | (n - 2u) << 16;
    b->up += n;
    return at;
}
static void *f_up(void *out, void *ctx, void *params) {         /* the upscaler: some packets, as many passes as shape says */
    uint32_t *p = g.cb.up;
    lg(3u, (uint64_t)(uintptr_t)out ^ (uint64_t)(uintptr_t)ctx << 1 ^ (uint64_t)(uintptr_t)params << 2);
    for (uint32_t k = 0u; k < (shape & 3u); k++) {
        if (k == 2u && !(shape & 4u)) { *p++ = 0xc0064900u; for (int i = 0; i < 7; i++) *p++ = 0x1000u + (uint32_t)i; }
        *p++ = 0xc0017600u; *p++ = 0x228u; *p++ = k;
        *p++ = 0xc0031500u; *p++ = 320u; *p++ = 180u; *p++ = 1u; *p++ = 0x41u;
    }
    if (shape & 8u) *p++ = 0x12345678u;                         /* no packet */
    g.cb.up = p;
    return (void *)(uintptr_t)0x1234567890ull;
}
static void td_set(uint32_t *t, uint64_t at, uint32_t w, uint32_t h, uint32_t f) {
    memset(t, 0, 32u); t[0] = (uint32_t)(at >> 8); t[1] = (uint32_t)(at >> 40) | f << 20 | (w - 1u) << 30; t[2] = (w - 1u) >> 2 | (h - 1u) << 14; t[3] = 0x91b00facu;
}
static uint8_t s_page[PAGE], s_scr[2][SCR]; static uint32_t s_seg[4096]; static __typeof__(g) s_g;

int main(void) {
    static const uint8_t *const blob[2] = { FG_RUNTIME_ONLY60_BLOB, FG_RUNTIME_TINT_BLOB };
    static const uint32_t len[2] = { sizeof(FG_RUNTIME_ONLY60_BLOB), sizeof(FG_RUNTIME_TINT_BLOB) };
    static const uint64_t magic = FG_RT_BASE_MAGIC;
    static const uint8_t fs[4] = { 0x64, 0x48, 0x8b, 0x04 }, fsm[4] = { 0xff, 0xff, 0xff, 0xc7 };
    uint32_t ends[8], done = 0u, copied = 0u, moved = 0u, i, k;
    uint64_t *tls;
    page = mmap(NULL, PAGE, 3, MAP_PRIVATE | MAP_ANON, -1, 0); buf = mmap(NULL, FG_BUF3_OFF, 3, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    game = mmap(NULL, 0x40000u, 3, MAP_PRIVATE | MAP_ANON, -1, 0); seg = mmap(NULL, sizeof(s_seg), 3, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(page != MAP_FAILED && buf != MAP_FAILED && game != MAP_FAILED && seg != MAP_FAILED);
    tls = (uint64_t *)(void *)(game + 0x100);
    struct fg_rt_syms *s = (struct fg_rt_syms *)(void *)(page + XOM_FG_SYMS_PAGE_OFF);
    for (k = 0u; k < 2u; k++) {                     /* a page of code and one with the thread pointer, which this machine does not keep at fs:0 */
        uint32_t base = 0u, at = 0u;
        code[k] = mmap(NULL, 2u * PAGE, 3, MAP_PRIVATE | MAP_ANON, -1, 0);
        assert(code[k] != MAP_FAILED);
        memcpy(code[k], blob[k], len[k]);
        for (i = 0u; i + 9u <= len[k]; i++) {
            if (memcmp(code[k] + i, &magic, 8u) == 0) { uint64_t v = (uint64_t)(uintptr_t)s; memcpy(code[k] + i, &v, 8u); base++; }
            uint32_t m = 1u; for (uint32_t j = 0u; j < 4u; j++) m &= (code[k][i + j] & fsm[j]) == (fs[j] & fsm[j]);
            if (m && code[k][i + 4u] == 0x25u && !*(uint32_t *)(void *)(code[k] + i + 5u)) {
                int32_t d = (int32_t)(PAGE - (i + 7u));
                code[k][i] = 0x48; code[k][i + 1u] = 0x8b; code[k][i + 2u] = 0x05 | (code[k][i + 3u] & 0x38u); memcpy(code[k] + i + 3u, &d, 4u);
                code[k][i + 7u] = code[k][i + 8u] = 0x90; at++;
            }
        }
        *(uint64_t *)(void *)(code[k] + PAGE) = (uint64_t)(uintptr_t)tls;
        assert(base == 1u && at == 1u && memcmp(code[k] + ENTRY, "\x55\x41\x57\x41\x56\x41\x55\x41\x54\x53", 10u) == 0);
        assert(mprotect(code[k], PAGE, PROT_READ | PROT_EXEC) == 0);
    }
    for (uint32_t round = 0u; round < 60000u; round++) {
        uint64_t *params = (uint64_t *)(void *)(game + 0x1000), *out = (uint64_t *)(void *)(game + 0x800);
        struct fg_copy_kit *kit = (struct fg_copy_kit *)(void *)((uint8_t *)s + sizeof(*s) + FG_COPY_KIT_OFF);
        struct fg_rt_ctrl *ctl = (struct fg_rt_ctrl *)(void *)((uint8_t *)s - sizeof(struct fg_rt_ctrl));
        struct fg_sh_kit *sk = (struct fg_sh_kit *)(void *)(page + FG_SH_PAGE_OFF);
        struct fg_copy *cp = (struct fg_copy *)(void *)(buf + FG_SCRATCH_OFF + FG_COPY_OFF);
        uint8_t *scr = buf + FG_SCRATCH_OFF;
        const uint32_t w = R(6) ? 2560u : 1920u, h = w * 9u / 16u;
        if (round % 200u == 0u) { memset(scr, 0, SCR); memset(&g, 0, sizeof(g)); memset(page, 0, PAGE); }
        memset(&g.log, 0, sizeof(g.log)); g.n = 0u;
        s->magic = FG_CTX_MAGIC; s->flags = 15u; s->base = (uint64_t)(uintptr_t)&g.c;
        s->fn_taa2u_exec = s->fn_pssr_exec = (uint64_t)(uintptr_t)f_up; s->fn_proc_time_us = (uint64_t)(uintptr_t)f_time; s->fn_usleep = (uint64_t)(uintptr_t)f_sleep;
        g.c.fg_buf_va = R(40) ? (uint64_t)(uintptr_t)buf : 0ull; g.c.pace_started = 1u; g.c.reg_state = R(5) ? 15u : 7u; g.c.fg_skip_cnt += R(9) == 0u;
        g.c.last_exec_us = R(20) ? g.c.last_exec_us : 0u; g.now += R(60000);
        g.c.vo_handle = 1; g.c.swap_w = 3840u; g.c.swap_h = 2160u; g.c.swap_bufs[0] = 0xa00000000ull; g.c.swap_bufs[1] = 0xa02000000ull;
        ((struct fg_jit *)(void *)(scr + FG_JIT_OFF))->on = R(3) == 0u;
        ctl->fg_mode = 1u; ctl->pp_flags = R(8) << 29 | R(2) << 24 | R(1u << 24);
        /* the upscaler's images */
        memset(game + 0x1000, 0, 0x3000u);
        for (i = 0u; i < 8u; i++) {
            uint64_t *a = (uint64_t *)(void *)(game + 0x2000 + i * 0x200u);
            params[i] = R(12) ? (uint64_t)(uintptr_t)a : R(2) ? 0u : 3u;
            a[1] = R(20) ? (uint64_t)(uintptr_t)(a + 2) : 0u;
            a[2 + 15] = (uint64_t)(uintptr_t)(a + 40);
            td_set((uint32_t *)(void *)(a + 40), 0x900000000ull + i * 0x2000000ull, w, h, i == 5u ? 0x1du : i == 2u ? 0x16u : 71u);
        }
        out[0] = params[R(8)];
        /* the kit of the copies */
        kit->fn_nop = (uint64_t)(uintptr_t)f_nop; kit->open = R(12) ? 2u : R(3); kit->tail = R(3) ? 0u : 16u; kit->gen = 1u + R(2); kit->slot = kit->gen * 4u; kit->passes = R(12) ? 2u : ~0u;
        td_set(kit->key, 0x900000000ull + 5u * 0x2000000ull, 2560u, 1440u, 0x1du); td_set(kit->key + 8, 0x900000000ull + 2u * 0x2000000ull, 2560u, 1440u, 0x16u);
        for (i = 0u; i < FG_COPY_WORDS; i++) { kit->pm4[0][i] = i ? R(1000000) : 0xc0027600u; kit->pm4[1][i] = i ? R(1000000) : 0xc0027600u; }
        for (i = 0u; i < 128u; i++) kit->image[0][i] = R(1000000);
        sk->go = R(30) == 0u; sk->off = FG_SH_CODE_OFF + R(4) * 4096u; sk->piece[R(1024)] = R(1u << 30);
        if (R(4)) cp->end[FG_COPY_STOP] = 0u;
        nop_kind = R(60) ? R(2) : 2u;
        shape = R(6) == 0u ? R(16) : R(3) ? 2u : 3u;
        g.cb.bottom = seg; g.cb.top = seg + 4096; g.cb.up = seg + 64u + R(3000); g.cb.held = 4u; g.cb.down = R(25) ? seg + 4096 : g.cb.up + R(400);
        for (i = 0u; i < 4096u; i++) seg[i] = 0x5a000000u + i;
        /* the thread */
        tls[0] = (uint64_t)(uintptr_t)tls;
        tls[-5] = (uint64_t)(uintptr_t)&g.cb - FG_COPY_RCTX_CB;
        memcpy(s_page, page, PAGE); memcpy(s_scr[0], scr, SCR); memcpy(s_seg, seg, sizeof(s_seg)); s_g = g;
        static uint8_t r_page[PAGE]; static uint32_t r_seg[4096]; static __typeof__(g) r_g;
        for (k = 0u; k < 2u; k++) {
            void *(*fn)(void *, void *, void *, uint64_t) = (void *(*)(void *, void *, void *, uint64_t))(uintptr_t)(code[k] + ENTRY);
            if (k) { memcpy(page, s_page, PAGE); memcpy(scr, s_scr[0], SCR); memcpy(seg, s_seg, sizeof(s_seg)); g = s_g; }
            g.ret = (uint64_t)(uintptr_t)fn(out, game + 0x700, R(1) || round % 37u ? params : NULL, round % 5u ? 6u : 5u);
            if (!k) { memcpy(r_page, page, PAGE); memcpy(s_scr[1], scr, SCR); memcpy(r_seg, seg, sizeof(r_seg)); r_g = g; }
        }
        for (i = 0u; i < 8u; i++) ends[i] = cp->end[i];
        if (cp->cur && g.c.fg_buf_va) { copied++; moved += cp->up1 > g.cb.up - 3; }
        memset(scr + FG_TINT_RING_OFF + FG_TINT_OUT_OFF, 0, 8u); memset(s_scr[1] + FG_TINT_RING_OFF + FG_TINT_OUT_OFF, 0, 8u);
        assert(memcmp(r_page, page, PAGE) == 0 && memcmp(s_scr[1], scr, SCR) == 0 && memcmp(r_seg, seg, sizeof(r_seg)) == 0 && memcmp(&r_g, &g, sizeof(g)) == 0);
        done++;
    }
    printf("the same in %u games, %u with a copy, %u of them between the passes\n", done, copied, moved);
    for (i = 0u; i < 8u; i++) printf(" %u", ends[i]);
    puts(" how the last recordings ended");
    assert(copied > done / 5u && moved > 500u);
    return 0;
}
