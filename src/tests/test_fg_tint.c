/* The picture's own pass: the finished machine code of the 60 Hz runtime (tint_record in the blob), the daemon's half (vt/fg_tint_host.h) and a pretend
 * game between them. From src/, after make:
 * cc -arch x86_64 -Wall -Wextra -Werror -O1 -Icore -Ifg -Ivt -I. tests/test_fg_tint.c -o /tmp/t && /tmp/t */
#include <assert.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "fg_shkit.h"
#include "fg_sched.h"
#include "fg_runtime_blob.h"
#include "fg_tint_host.h"

#define PAGE 0x4000u
static uint8_t *code, *page, *buf, *game;       /* the runtime; its data page; our GPU memory; what is the game's */
static struct fg_rt_ctx ctx;
static struct fg_agc_cb cb;
static uint32_t words[4096], nops, longer, disk_no, fail_write;
static uint64_t t_ms;
typedef void (*rec_fn)(const void *out, struct fg_agc_cb *);
#define RT 0x7147u
static rec_fn rec;
#define SC     (buf + FG_SCRATCH_OFF)
#define KIT    ((struct fg_tint_kit *)(void *)(page + FG_TINT_PAGE_OFF))
#define SHK    ((struct fg_sh_kit *)(void *)(page + FG_SH_PAGE_OFF))
#define CP     ((struct fg_copy *)(void *)(SC + FG_COPY_OFF))
#define OBJ    ((uint64_t *)(void *)(game + 0x100))
#define TD     ((uint32_t *)(void *)(game + 0x800))
#define NUMS   ((float *)(void *)(game + 0x1000))       /* 701..706 */
static uint32_t *nop(void *c, uint32_t n) {
    struct fg_agc_cb *b = (struct fg_agc_cb *)c;
    uint32_t *at = b->up;
    nops++;
    b->up += n + longer;
    at[0] = 0xc0001000u | (n + longer - 2u) << 16;
    return at;
}
static int in(uint64_t va, uint64_t n, const void *p, uint64_t len) { return va >= (uint64_t)(uintptr_t)p && va - (uint64_t)(uintptr_t)p + n <= len; }
static int far_bad;
static int io_read(void *c, uint64_t va, void *o, uint32_t n) { (void)c; if (!in(va, n, page, PAGE) && !in(va, n, buf, FG_BUF3_OFF) && !in(va, n, game, PAGE)) { far_bad++; return -1; } memcpy(o, (void *)(uintptr_t)va, n); return 0; }
static int io_far(void *c, uint64_t va, void *o, uint32_t n) { if (!in(va, n, game, PAGE)) return -1; return io_read(c, va, o, n); }
static int io_there(void *c, uint64_t va, uint64_t n) { (void)c; return va >= 0x900000000ull && va + n <= 0x910000000ull; }
static int io_write(void *c, uint64_t va, const void *p, uint32_t n) { (void)c; assert(in(va, n, page, PAGE)); if (fail_write && fail_write--) return -1; memcpy((void *)(uintptr_t)va, p, n); return 0; }
static char last[256];
static void io_log(void *c, const char *l, const char *t) { (void)c; (void)l; snprintf(last, sizeof(last), "%s", t); }
static uint32_t twice, silent, both;                  /* the upscaler's tables: they name the picture twice; no answer */
static int io_names(void *c, const uint64_t *at, uint32_t n, struct ft_names *r) {
    (void)c;
    assert(n && n <= FT_PLACES);
    if (silent) return -1;
    for (uint32_t i = 0u; i < n; i++) if (at[i] == ft_at(TD) || both) { r->places++; r->times += 1u + twice; }
    snprintf(r->text, sizeof(r->text), " 2:%ux%u/71@%llx", ft_w(TD), ft_h(TD), (unsigned long long)ft_at(TD));
    return 0;
}
static const struct ft_io IO = { io_read, io_far, io_there, io_write, io_names, io_log, NULL };
static uint32_t vel[16];
static const uint64_t swap[2] = { 0xa00000000ull, 0xa02000000ull };
static const char *FILE_ = "tint_test.sav";
static struct ft t;

static void td_set(uint64_t at, uint32_t w, uint32_t h, uint32_t fmt) {
    memset(TD, 0, 32u);
    TD[0] = (uint32_t)(at >> 8); TD[1] = (uint32_t)(at >> 40) | fmt << 20 | (w - 1u) << 30; TD[2] = (w - 1u) >> 2 | (h - 1u) << 14; TD[3] = 0x91b00facu; TD[5] = 0x00700000u;
}
static void nums_set(float m, float a, float b, float c) { NUMS[0] = m; NUMS[1] = NUMS[2] = 0.5f; NUMS[3] = a; NUMS[4] = b; NUMS[5] = c; }
/* One frame of the game: what the runtime does around the upscaler, with the finished code for the new part. */
static uint32_t focus;
static uint32_t frame(void) {
    uint32_t *up = words + 100;
    if (SHK->go) { memcpy(SC + SHK->off, SHK->piece, sizeof(SHK->piece)); SHK->go = 0u; }
    memset(words, 0x5a, sizeof(words));
    cb.bottom = words; cb.top = cb.down = words + 4096; cb.up = up;
    CP->seq++; CP->cur = CP->seq * 16u + (CP->seq & 1u);
    nops = 0u;
    /* the copy of vectors and depth, as fg_copy_record leaves it: right behind the upscaler, or between its passes (Focus) */
    CP->up1 = focus ? up : up - 29;
    up[-29] = 0xc0027600u;
    if (focus) up[0] = FG_COPY_NOP1;
    rec(game + 0x80, &cb);
    assert(*FG_TINT_OUT(SC + FG_SCHED_OFF) == game + 0x80);
    if (focus) { assert(!nops); return 0u; }
    up[-29] = 0x5a5a5a5au;
    assert(nops <= 1u);
    if (!nops) for (uint32_t i = 0u; i < 4096u; i++) assert(words[i] == 0x5a5a5a5au);      /* not a word */
    return nops;
}
static struct ft_want W;
static uint32_t run(uint32_t ms, int ready, int playing, int may) {                          /* returns the frames with a pass */
    uint32_t n = 0u;
    for (uint32_t e = 0u; e < ms; e += 33u, t_ms += 33u) {
        if (playing) n += frame();
        ft_ask(&t, &W);
        ft_tick(&t, t_ms, ready, playing, may, vel, swap);
    }
    return n;
}
static void game_new(uint32_t pid) {
    memset(page + FG_SH_PAGE_OFF, 0, 0x3f00u - FG_SH_PAGE_OFF);
    memset(SC, 0, FG_BUF3_OFF - FG_SCRATCH_OFF);
    td_set(0x900010000ull, 2560u, 1440u, 71u);
    nums_set(0.7f, 0.1f, 1.1f, 0.3f);
    ((uint64_t *)(void *)(game + 0x80))[0] = (uint64_t)(uintptr_t)OBJ;
    OBJ[1] = (uint64_t)(uintptr_t)(game + 0x200);
    *(uint64_t *)(void *)(game + 0x278) = (uint64_t)(uintptr_t)TD;
    ft_attach(&t, &IO, pid, (uint64_t)(uintptr_t)game + 0x1000u - FT_RVA_NUMS, (uint64_t)(uintptr_t)page, (uint64_t)(uintptr_t)buf, RT, FILE_);
}
static int on_disk(void) { struct ft_save s; return ft_load(FILE_, &s) ? 1 + (int)s.settled : 0; }
static const struct ft_want NONE = { 0u, 1.0f, 1.0f, 0.0f, 0u }, BANDS = { 1u, 1.0f, 1.0f, 0.0f, 0u }, LOOK = { 1u, 1.2f, 1.0f, 0.0f, 1u };

int main(void) {
    static const uint8_t mark[] = { 0x48, 0x8d, 0x98, 0xc0, 0x3a, 0x00, 0x00 };     /* lea rbx, [rax + the kit] */
    static const uint64_t magic = FG_RT_BASE_MAGIC;
    uint32_t at = 0u, found = 0u, i, k;
    struct fg_rt_syms *s;
    code = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    page = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    buf = mmap(NULL, FG_BUF3_OFF, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    game = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(code != MAP_FAILED && page != MAP_FAILED && buf != MAP_FAILED && game != MAP_FAILED && sizeof(FG_RUNTIME_TINT_BLOB) <= PAGE);
    memcpy(code, FG_RUNTIME_TINT_BLOB, sizeof(FG_RUNTIME_TINT_BLOB));
    s = (struct fg_rt_syms *)(void *)(page + 0x40);
    for (i = 0u; i + 8u <= sizeof(FG_RUNTIME_TINT_BLOB); i++) {
        if (memcmp(code + i, &magic, 8u) == 0) { uint64_t v = (uint64_t)(uintptr_t)s; memcpy(code + i, &v, 8u); found++; }
        if (i >= 12u && memcmp(code + i, mark, sizeof(mark)) == 0) { at = i - 12u; found += 16u; }
    }
    assert(found == 17u);
    while (code[at] != 0x55u) at++;                                         /* push rbp; push rbx; push rax; mov r8, rdi; call fg_env */
    assert(mprotect(code, PAGE, PROT_READ | PROT_EXEC) == 0);
    rec = (rec_fn)(uintptr_t)(code + at);
    s->base = (uint64_t)(uintptr_t)&ctx;
    ctx.fg_buf_va = (uint64_t)(uintptr_t)buf;
    assert((uint8_t *)s == page + XOM_FG_SYMS_PAGE_OFF);
    ((struct fg_copy_kit *)(void *)((uint8_t *)s + sizeof(*s) + FG_COPY_KIT_OFF))->fn_nop = (uint64_t)(uintptr_t)nop;
    td_set(0xfbad2a0000ull, 2560u, 1440u, 0x1du); memcpy(vel, TD, 32u);
    td_set(0x105e680000ull, 2560u, 1440u, 0x16u); memcpy(vel + 8, TD, 32u);
    remove(FILE_);

    /* 1. Everything as the game is: a whole evening without one word in its stream, and not one write into our page. */
    game_new(7u); W = NONE;
    { uint8_t *was = malloc(PAGE); memcpy(was, page, PAGE); assert(run(120000u, 1, 1, 1) == 0u && t.state == FT_OFF && memcmp(was, page, PAGE) == 0 && !on_disk()); free(was); }

    /* 2. Asked for. Not before the shaders are there, nobody else is on trial and he plays. */
    W = BANDS;
    assert(run(5000u, 0, 1, 1) == 0u && run(5000u, 1, 1, 0) == 0u && run(5000u, 1, 0, 1) == 0u && t.state == FT_OFF && !on_disk());
    assert(run(8000u, 1, 1, 1) > 100u && t.state == FT_ON && on_disk() == 1 && ft_trial(&t));       /* in, with its mark */
    /* the words */
    for (longer = 0u; longer < 2u; longer++)
        for (i = 0u; i < 20u; i++) {
            const uint32_t slot = KIT->n & 7u, base = (uint32_t)(((uint64_t)(uintptr_t)SC + FG_TINT_RING_OFF + slot * 512u) >> 8);
            const uint8_t *b = SC + FG_TINT_RING_OFF + slot * 512u;
            const uint32_t *p = words + 100;
            float f[12];
            NUMS[3] = 0.1f + 0.01f * (float)i;
            assert(frame() == 1u && cb.up == p + 33u + longer && p[33] == FG_COPY_NOP1);
            assert(p[0] == 0xc0004600u && p[1] == 0x407u && p[2] == 0xc0065800u && p[4] == 2u && p[6] == base && p[7] == (uint32_t)((uint64_t)(uintptr_t)SC >> 40));
            assert(p[10] == 0xc0027600u && p[12] == base && p[13] == p[7] && p[16] == 0x402c0002u && p[27] == 320u && p[28] == 180u && p[31] == 0xc0004600u);
            assert(p[-1] == 0x5a5a5a5au && p[34] == 0x5a5a5a5au);
            for (k = 0u; k < 33u; k += ((p[k] >> 16) & 0x3fffu) + 2u) assert(p[k] >> 30 == 3u);
            assert(k == 33u && memcmp(b + FG_TINT_TD, TD, 32u) == 0 && memcmp(b + FG_TINT_GAME, NUMS, 24u) == 0);       /* of this very frame */
            memcpy(f, b + FG_TINT_GAME, 48u);
            assert(f[6] == 1.0f && f[7] == 0.0f && f[8] == 1.0f && f[9] == 1.0f && f[10] == 1.0f && f[11] == 1.0f);
            assert(memcmp(b, FG_TINT_CODE, FG_TINT_BEFORE + 4u) == 0 && memcmp(b + FG_TINT_BEFORE + 8u, FG_TINT_CODE + FG_TINT_BEFORE + 8u, sizeof(FG_TINT_CODE) - FG_TINT_BEFORE - 8u) == 0);
            { int32_t o; memcpy(&o, b + FG_TINT_BEFORE + 4u, 4u); o = (int32_t)((uint32_t)o << 11) >> 11;           /* the slot before: the numbers of the frame before */
              assert((int64_t)slot * 512 + 4 + o == (int64_t)((slot + 7u) & 7u) * 512 + (int64_t)FG_TINT_GAME); }
        }
    longer = 0u;
    /* no copy of this frame: no pass either */
    CP->seq++; CP->cur = 0u; cb.up = words + 100; nops = 0u; rec(game + 0x80, &cb); assert(!nops);
    focus = 1u; for (i = 0u; i < 5u; i++) assert(frame() == 0u); focus = 0u; assert(frame() == 1u);     /* Focus: a third pass, no pass of ours */

    /* 3. Another image than the known one, in any word but its address: that frame gets nothing. Another address: it goes along. */
    for (i = 0u; i < 224u; i++) {
        const uint32_t bit = i + 40u;                                      /* from the format on */
        TD[bit / 32u] ^= 1u << bit % 32u; if (bit < 256u) assert(frame() == 0u); TD[bit / 32u] ^= 1u << bit % 32u;
        if (bit == 255u) break;
    }
    td_set(0x902000000ull, 2560u, 1440u, 71u); assert(frame() == 1u);
    /* a way that ends nowhere */
    { uint64_t was = OBJ[1]; OBJ[1] = 0u; assert(frame() == 0u); OBJ[1] = 3u; assert(frame() == 0u); OBJ[1] = was; assert(frame() == 1u); }

    /* 4. His choice while it runs: the numbers change, nothing begins again. */
    W.light = 1.2f; W.color = 0.5f; W.warm = 1.0f;
    assert(run(500u, 1, 1, 1) >= 15u);
    { float f[6]; memcpy(f, KIT->set, 24u); assert(f[0] == 1.0f && f[1] == 1.2f && f[2] == 0.5f && fabsf(0.2126f * f[3] + 0.7152f * f[4] + 0.0722f * f[5] - 1.0f) < 1e-6f && f[3] > f[5]); }
    /* a minute, a menu in the middle: proven */
    assert(run(30000u, 1, 1, 1) > 900u); run(60000u, 1, 0, 1); assert(!t.settled && on_disk() == 1);          /* a menu says nothing */
    assert(run(32000u, 1, 1, 1) > 80u && t.settled == 1u && on_disk() == 2 && !ft_trial(&t));

    /* 5. The size changes: the frames get nothing, it looks again, and is back without another trial. */
    td_set(0x900010000ull, 3200u, 1800u, 71u);
    run(12000u, 1, 1, 1); assert(t.state == FT_ON && t.again == 1u && frame() == 1u && words[100 + 27] == 400u && words[100 + 28] == 225u);

    /* 6. Original: the next frame is the game's own. */
    W = NONE; run(200u, 1, 1, 1); assert(!KIT->on && t.state == FT_OFF); assert(run(5000u, 1, 1, 1) == 0u);

    /* 7. The next game of a console that has proven it: no wait for the turn, no new mark. */
    game_new(8u); W = BANDS; assert(t.known && run(8000u, 1, 1, 0) > 100u && on_disk() == 2);
    /* and a daemon that starts again meanwhile finds it at work; Original takes it out */
    ft_attach(&t, &IO, 8u, t.base, t.data, t.buf, RT, FILE_); assert(run(2000u, 1, 1, 1) >= 55u && t.state == FT_ON);
    ft_attach(&t, &IO, 8u, t.base, t.data, t.buf, RT, FILE_); W = NONE; run(300u, 1, 1, 1); assert(!KIT->on);

    /* 8. A game that ends within the minute: the next one is left alone until he chooses something else. */
    remove(FILE_); game_new(9u); W = BANDS; assert(run(10000u, 1, 1, 1) > 100u && on_disk() == 1);
    game_new(10u); assert(run(20000u, 1, 1, 1) == 0u && t.state == FT_HELD && !KIT->on);
    W = NONE; run(300u, 1, 1, 1); assert(!on_disk()); W = BANDS; assert(run(10000u, 1, 1, 1) > 100u);
    /* held, and at Original when the game began: what he chooses then counts at once */
    ft_attach(&t, &IO, 11u, t.base, t.data, t.buf, RT, FILE_); KIT->on = 0u;
    assert(t.state == FT_HELD); W = NONE; run(300u, 1, 1, 1); W = BANDS; assert(run(10000u, 1, 1, 1) > 100u);
    /* he closed it himself: not held, and tried again */
    ft_closed(&t); game_new(11u); W = BANDS; assert(t.state == FT_OFF && !t.known && run(10000u, 1, 1, 1) > 100u && ft_trial(&t));

    /* 9. What is not as expected never gets a pass, and leaves no mark. */
    for (k = 0u; k < 9u; k++) {
        remove(FILE_); game_new(20u + k); W = BANDS;
        if (k == 0u) td_set(0x900010000ull, 2560u, 1440u, 36u);                                   /* another format */
        if (k == 1u) TD[7] = 5u;                                                                  /* compression data */
        if (k == 2u) td_set(0xb00000000ull, 2560u, 1440u, 71u);                                   /* memory that is not there */
        if (k == 3u) td_set(0x900010000ull, 1280u, 720u, 71u);                                    /* smaller than the vectors */
        if (k == 4u) OBJ[1] = 0x12345678u;                                                        /* the way leads out of the game's memory */
        if (k == 5u) NUMS[1] = 0.0f;                                                              /* other numbers there */
        if (k == 6u) NUMS[3] = NAN;
        if (k == 7u) td_set(0x90fff0000ull, 2560u, 1440u, 71u);                                   /* only its beginning is there */
        if (k == 8u) fail_write = 1000000u;
        assert(run(60000u, 1, 1, 1) == 0u && !on_disk() && !KIT->on && t.state != FT_ON);
        fail_write = 0u;
    }
    /* 10. The disk says no: nothing goes in. */
    FILE_ = "/no/such/folder/x"; game_new(40u); W = BANDS; assert(run(20000u, 1, 1, 1) == 0u && t.state == FT_FAIL && t.why == FT_W_DISK);
    FILE_ = "tint_test.sav";
    /* 11. Only a look, whatever else is chosen: the game follows the way, and gets not one word; what was found is said; no mark stays. */
    remove(FILE_); assert(ft_begin(FILE_, 50u, t.base, RT) && on_disk() == 1); game_new(50u); assert(t.mark); W = LOOK;
    assert(run(5000u, 1, 1, 1) == 0u && t.state == FT_LOOK && KIT->on && !KIT->n && on_disk() == 1);
    NUMS[3] = 0.05f; NUMS[5] = 0.9f;
    assert(run(90000u, 1, 1, 1) == 0u && t.state == FT_SEEN && !KIT->on && !KIT->n && !on_disk() && strstr(last, "all as expected") && t.lo[3] == 0.05f && t.hi[5] == 0.9f && t.places == 1u);
    assert(run(20000u, 1, 1, 1) == 0u); W = BANDS; assert(run(10000u, 1, 1, 1) > 100u && t.state == FT_ON);
    /* off and on again much later: its minute begins anew */
    W = NONE; run(90000u, 1, 1, 1); W = BANDS; assert(run(10000u, 1, 1, 1) > 100u && t.state == FT_ON && !t.settled && on_disk() == 1);
    /* 12. The upscaler names the picture twice, or nobody can say: never a pass, and the look says so. */
    twice = 1u; remove(FILE_); game_new(51u); W = LOOK; assert(run(100000u, 1, 1, 1) == 0u && t.state == FT_SEEN && strstr(last, "NOT as expected"));
    W = BANDS; assert(run(100000u, 1, 1, 1) == 0u && t.state == FT_FAIL && t.why == FT_W_AGAIN && !KIT->on && !on_disk()); twice = 0u;
    silent = 1u; remove(FILE_); game_new(52u); W = BANDS; assert(run(200000u, 1, 1, 1) == 0u && t.state == FT_FAIL && t.why == FT_W_AGAIN && !KIT->on); silent = 0u;
    /* Focus in the middle, again and again: nothing for that time, back at once behind it, and never given up */
    remove(FILE_); game_new(55u); W = BANDS; assert(run(10000u, 1, 1, 1) > 100u);
    for (i = 0u; i < 12u; i++) { focus = silent = 1u; assert(run(8000u, 1, 1, 1) == 0u && t.state == FT_ON); focus = silent = 0u; assert(run(990u, 1, 1, 1) >= 29u); }
    remove(FILE_); game_new(56u); focus = silent = 1u; assert(run(20000u, 1, 1, 1) == 0u && t.state != FT_FAIL); focus = silent = 0u; assert(run(5000u, 1, 1, 1) > 50u);
    /* two pictures in turn: counted from where the second was first seen; fine as long as no recording names both */
    remove(FILE_); game_new(53u); W = BANDS;
    for (i = 0u; i < 400u; i++) { td_set(i / 3u & 1u ? 0x900010000ull : 0x902000000ull, 2560u, 1440u, 71u); run(33u, 1, 1, 1); }
    assert(t.state == FT_ON && t.places == 2u);
    /* and never when one recording names the one before too: that is what the next frame reads again */
    remove(FILE_); game_new(54u); W = BANDS; both = 1u;
    for (i = 0u; i < 1200u; i++) { td_set(i / 3u & 1u ? 0x900010000ull : 0x902000000ull, 2560u, 1440u, 71u); assert(run(33u, 1, 1, 1) == 0u); }
    assert(t.state == FT_FAIL && t.why == FT_W_AGAIN); both = 0u;
    /* 13. Which runtime does a game get? The mark is there before it goes in; a game that ended by itself is followed by the proven one, until he
     * chooses anew or closed it himself. */
    remove(FILE_);
    assert(ft_begin(FILE_, 60u, t.base, RT) && on_disk() == 1 && ft_begin(FILE_, 60u, t.base, RT) && !ft_begin(FILE_, 61u, t.base, RT) && !ft_begin(FILE_, 62u, t.base, RT));
    ft_forget(FILE_); assert(ft_begin(FILE_, 63u, t.base, RT));
    game_new(63u); W = NONE; run(500u, 1, 1, 1); assert(!on_disk() && !t.mark);                    /* Original after all: nothing to blame it for */
    assert(ft_begin(FILE_, 64u, t.base, RT)); game_new(64u); ft_closed(&t); assert(on_disk() == 3 && ft_begin(FILE_, 65u, t.base, RT));
    game_new(65u); W = BANDS; assert(run(75000u, 1, 1, 1) > 900u && on_disk() == 2 && ft_begin(FILE_, 66u, t.base, RT) && on_disk() == 2);
    assert(ft_begin(FILE_, 67u, t.base, RT + 1u) && on_disk() == 1);                               /* another runtime: a mark of its own */
    remove(FILE_);
    (void)disk_no;
    assert(!far_bad);
    puts("fg_tint fine");
    return 0;
}
