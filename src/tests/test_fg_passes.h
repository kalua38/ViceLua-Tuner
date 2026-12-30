/* test_fg_passes.h -- Focus: the upscaler records a third pass, and the copy goes right behind the second one, before the game's barrier
 * (fg_copy_record with kit->tail, fg_copy_mid in fg_copy_host.h). The words are the console's own, as ViceFX (GPL-3.0) wrote them down in
 * native/m3b3/fsr4/tests/pm4_walk_test.cpp: the usual recording at 1440p, and the one with a third pass. At 1260p they are the same with
 * the numbers of our own console (log of 28 Dec 2026, 01:28:47), and so are the images of the passes there. What the tables hold at
 * 1440p, the values in the lists of registers and where the compression data of the vectors lies at 1260p are made up. */
static const uint32_t FP_TWO[97] = {
    0xc0055000u, 0xe0302000u, 0x4c1bdb10u, 0x00000010u, 0x76b12600u, 0x00000010u, 0x400000d0u, 0xc0064900u,
    0x00000528u, 0x20010000u, 0x55c00220u, 0x00000010u, 0x0001dafau, 0x00000000u, 0x00000000u, 0xc0027904u,
    0x00000342u, 0xc8010010u, 0x55c00220u, 0xc0053c00u, 0x00000013u, 0x55c00220u, 0x00000010u, 0x0001dafau,
    0xffffffffu, 0x00000019u, 0xc0017904u, 0x00000342u, 0xc8000000u, 0xc0065800u, 0x80000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000019u, 0x000203a0u, 0xc0036300u, 0x085e40d0u, 0x00000010u,
    0x80000000u, 0x0000000au, 0xc0027600u, 0x00000242u, 0x4c1bda28u, 0x00000010u, 0xc0031500u, 0x00000140u,
    0x000000b4u, 0x00000001u, 0x00000041u, 0xc0004600u, 0x0000002eu, 0xc0064900u, 0x0000052du, 0x20010000u,
    0x55c00220u, 0x00000010u, 0x0001dafbu, 0x00000000u, 0x00000000u, 0xc0027904u, 0x00000342u, 0xc8010010u,
    0x55c00220u, 0xc0053c00u, 0x00000013u, 0x55c00220u, 0x00000010u, 0x0001dafbu, 0xffffffffu, 0x00000019u,
    0xc0017904u, 0x00000342u, 0xc8000000u, 0xc0065800u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000019u, 0x00020380u, 0xc0036300u, 0x085e3690u, 0x00000010u, 0x80000000u, 0x0000000au,
    0xc0027600u, 0x00000242u, 0x4c1bd788u, 0x00000010u, 0xc0031500u, 0x00000140u, 0x000000b4u, 0x00000001u,
    0x00008041u
};
static const uint32_t FP_THREE[143] = {
    0xc0055000u, 0xe0302000u, 0x4b1fdab0u, 0x00000010u, 0x76b12600u, 0x00000010u, 0x400000d0u, 0xc0064900u,
    0x00000528u, 0x20010000u, 0x55c002a0u, 0x00000010u, 0x004a629eu, 0x00000000u, 0x00000000u, 0xc0027904u,
    0x00000342u, 0xc8010010u, 0x55c002a0u, 0xc0053c00u, 0x00000013u, 0x55c002a0u, 0x00000010u, 0x004a629eu,
    0xffffffffu, 0x00000019u, 0xc0017904u, 0x00000342u, 0xc8000000u, 0xc0065800u, 0x80000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000019u, 0x000203a0u, 0xc0036300u, 0x085e40d0u, 0x00000010u,
    0x80000000u, 0x0000000au, 0xc0027600u, 0x00000242u, 0x4b1fd9c8u, 0x00000010u, 0xc0031500u, 0x00000140u,
    0x000000b4u, 0x00000001u, 0x00000041u, 0xc0004600u, 0x0000002eu, 0xc0004600u, 0x0000002cu, 0xc0064900u,
    0x00000514u, 0x20010000u, 0x55c002a0u, 0x00000010u, 0x004a629fu, 0x00000000u, 0x00000000u, 0xc0027904u,
    0x00000342u, 0xc8010010u, 0x55c002a0u, 0xc0053c00u, 0x00000013u, 0x55c002a0u, 0x00000010u, 0x004a629fu,
    0xffffffffu, 0x00000019u, 0xc0017904u, 0x00000342u, 0xc8000000u, 0xc0065800u, 0x80000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000019u, 0x000203a0u, 0xc0036300u, 0x085e3690u, 0x00000010u,
    0x80000000u, 0x0000000au, 0xc0027600u, 0x00000242u, 0x4b1fd728u, 0x00000010u, 0xc0031500u, 0x00000140u,
    0x000000b4u, 0x00000001u, 0x00008041u, 0xc0064900u, 0x00000528u, 0x20010000u, 0x55c002a0u, 0x00000010u,
    0x004a62a0u, 0x00000000u, 0x00000000u, 0xc0027904u, 0x00000342u, 0xc8010010u, 0x55c002a0u, 0xc0053c00u,
    0x00000013u, 0x55c002a0u, 0x00000010u, 0x004a62a0u, 0xffffffffu, 0x00000019u, 0xc0017904u, 0x00000342u,
    0xc8000000u, 0xc0065800u, 0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000019u,
    0x00020380u, 0xc0036300u, 0x085e3920u, 0x00000010u, 0x80000000u, 0x0000000au, 0xc0027600u, 0x00000242u,
    0x4b1fd6a0u, 0x00000010u, 0xc0031500u, 0x000000a0u, 0x0000005au, 0x00000001u, 0x00000041u
};
enum { FP_GOOD, FP_NO_WAIT, FP_OTHER_LABEL, FP_OTHER_VALUE, FP_EARLY_EVENT, FP_NO_THREADS, FP_NO_LIST, FP_CALL, FP_SHORT, FP_NO_VECTORS, FP_LENT, FP_OTHER_FIRST, FP_NO_TABLE, FP_KINDS };
static const uint32_t FP_WHY[FP_KINDS] = {
    FG_COPY_X_FREE, FG_COPY_X_BARRIER, FG_COPY_X_BARRIER, FG_COPY_X_BARRIER, FG_COPY_X_BARRIER, FG_COPY_X_STATE, FG_COPY_X_NONE, FG_COPY_X_SHAPE, FG_COPY_X_SHAPE, FG_COPY_X_TABLES,
    FG_COPY_X_LENT, FG_COPY_X_SHAPE, FG_COPY_X_NONE
};
/* 2240x1260, as the console said it: descriptors of vectors and depth, the images that the first two passes name, the table of the third */
static const uint32_t FP_TD1260[16] = {
    0xfbad2a00u, 0xc1d00000u, 0x013ac22fu, 0x91b0022cu, 0u, 0x00700000u, 0x006b0000u, 0x00fbaddeu, 0x105e6800u, 0xc1600000u, 0x013ac22fu, 0x91800204u, 0u, 0x00700000u, 0u, 0u
};
static const struct { uint32_t p, w, h, f; uint64_t at; } FP_IMG[12] = {
    { 0, 2240, 1260, 22, 0x105e680000ull }, { 0, 2240, 1260, 1, 0xfbc0a20000ull }, { 0, 2240, 1260, 29, 0xfbad2a0000ull }, { 0, 1120, 630, 1, 0xfbc08c0000ull },
    { 0, 2240, 1260, 1, 0x1079151800ull }, { 0, 2240, 1260, 56, 0xfbc1830000ull }, { 0, 2240, 1260, 1, 0x1079404c00ull }, { 1, 2240, 1260, 5, 0xfb6d870000ull },
    { 1, 2240, 1260, 11, 0x1079c20000ull }, { 1, 2240, 1260, 1, 0x10796b8000ull }, { 1, 2240, 1260, 22, 0x105e680000ull }, { 1, 2240, 1260, 56, 0xfbc1830000ull }
};
static const uint32_t FP_TABLE3[34] = {
    0xfb6e1300u, 0xc3800000u, 0x13ac22fu, 0x91b00facu, 0u, 0x700000u, 0u, 0u, 0xfb6db900u, 0xc0e00000u, 0x13ac22fu, 0x91b0022cu, 0u, 0x700000u, 0u, 0u,
    0x1079c200u, 0xc0b00000u, 0x13ac22fu, 0x91b00204u, 0u, 0x700000u, 0u, 0u, 0x107a1c00u, 0xc0500000u, 0x13ac22fu, 0x91b00204u, 0u, 0x700000u, 0u, 0u, 0x75d3fc00u, 0x10u
};
static uint32_t fp_one;                                 /* only the second pass names the picture */
static uint32_t fp_kind, fp_turn, fp_torn, fp_reads, fp_small;
static uint32_t *fp_last;                               /* the game's words of the last recording, */
static uint32_t fp_n, fp_was[160];                      /*   how many, and as the game wrote them */
#define FP_LISTS (fd_seg + 5000)                        /* registers of the three shaders: { register, value } x 10 */
static void fp_img(uint32_t *t, uint64_t base, uint32_t w, uint32_t h, uint32_t fmt, uint64_t meta) {
    memset(t, 0, 32u);
    t[0] = (uint32_t)(base >> 8);
    t[1] = (uint32_t)(base >> 40) | fmt << 20 | (w - 1u) << 30;
    t[2] = (w - 1u) >> 2 | (h - 1u) << 14;
    t[3] = 0x91b00facu;
    t[5] = 0x00700000u;
    t[7] = (uint32_t)(meta >> 16);
}
/* One upscaler call: its words at the cursor, its tables below the end of the block, each time in another place. */
static void fp_record(struct fg_agc_cb *cb, uint32_t passes) {
    static const uint32_t len[3] = { 0xe8u / 4u, 0x2a0u / 4u, 0x88u / 4u }, reg[10] = { 0x20cu, 0x20du, 0x212u, 0x213u, 0x215u, 0x207u, 0x208u, 0x209u, 0x228u, 0x22au };
    const uint32_t *td = (const uint32_t *)(const void *)(fd_mem + FG_VEL_TD_OFF);
    uint32_t *top = fd_seg + 8192u - (fp_turn++ % 4u) * 512u, i, p = 0u, q = 0u, *w = cb->up, *t[3];
    fp_n = passes == 3u ? 143u : 97u;
    fp_last = w;
    memcpy(w, passes == 3u ? FP_THREE : FP_TWO, fp_n * 4u);
    for (i = 0u; i < 3u; i++) {
        top -= len[i];
        t[i] = top;
        memset(top, 0, len[i] * 4u);
        top[0] = 0x4b1fdab0u;                           /* its constants */
        top[1] = 0x10u;
        for (p = 0u; p < 10u; p++) {
            FP_LISTS[i * 20u + p * 2u] = reg[p] - (fp_kind == FP_NO_THREADS && p == 6u);
            FP_LISTS[i * 20u + p * 2u + 1u] = 0x1000u * (i + 1u) + p;
        }
    }
    if (fp_small) {
        uint32_t at[2] = { 2u, 2u };
        for (i = 0u; i < 12u; i++, at[p] += 8u)
            p = FP_IMG[i].p, fp_img(t[p] + at[p], FP_IMG[i].at, FP_IMG[i].w, FP_IMG[i].h, FP_IMG[i].f, 0u);
        memcpy(t[2], FP_TABLE3, sizeof(FP_TABLE3));
        if (fp_kind == FP_NO_VECTORS)
            memset(t[0] + 18, 0, 32u);
        if (fp_kind == FP_LENT)
            fp_img(t[1] + 2, 0xfbad2a0000ull + 0xb30000u, 2240u, 1260u, 5u, 0u);
    } else {
        for (i = 0u; i < 2u; i++) {
            fp_img(t[i] + 2, fp_one && !i ? 0xfbb9000000ull : 0xfbb0000000ull, 2560u, 1440u, 71u, 0u);
            if (fp_kind != FP_NO_VECTORS) {
                memcpy(t[i] + 10, td, 32u);
                memcpy(t[i] + 18, td + 8, 32u);
            }
            fp_img(t[i] + 26, fp_kind == FP_LENT && i ? 0x105ef60000ull - 0x700000u : 0xfbb8000000ull, 2560u, 1440u, 36u, 0u);
        }
        fp_img(t[2] + 2, 0xfba2080000ull + 0xe00000u, 2560u, 1440u, 36u, 0u);   /* the third pass has that memory already: it waits for our copy */
    }
    for (i = 0u, p = 0u; i + 3u < fp_n; i++) {
        if (w[i] == 0xc0027600u && w[i + 1u] == 0x242u) {
            uint64_t at = fp_kind == FP_NO_TABLE && p == 1u ? 0x1012345678ull & ~3ull : (uint64_t)(uintptr_t)t[p];
            w[i + 2u] = (uint32_t)at;
            w[i + 3u] = (uint32_t)(at >> 32);
            p++;
        }
        if (w[i] == 0xc0036300u) {
            uint64_t at = fp_kind == FP_NO_LIST && q == 2u ? 0x10085e3920ull : (uint64_t)(uintptr_t)(FP_LISTS + q * 20u);
            w[i + 1u] = (uint32_t)at;
            w[i + 2u] = (uint32_t)(at >> 32);
            q++;
        }
        if (fp_small && w[i] == 0xc0031500u) {
            w[i + 1u] = w[i + 1u] == 160u ? 140u : 280u;
            w[i + 2u] = w[i + 2u] == 90u ? 79u : 158u;
        }
    }
    assert(p == passes && q == passes);
    if (passes == 3u) {
        if (fp_kind == FP_NO_WAIT)
            w[99 + 13] = 0x00000010u;                   /* it goes on whatever is there */
        if (fp_kind == FP_OTHER_LABEL)
            w[99 + 14] += 0x40u;
        if (fp_kind == FP_OTHER_VALUE)
            w[99 + 16]--;
        if (fp_kind == FP_EARLY_EVENT)
            w[99 + 1] = 0x00000128u;
        if (fp_kind == FP_CALL)
            w[99 + 19] = 0xc0013f00u;
        if (fp_kind == FP_OTHER_FIRST)
            w[47] = 0xf0u;
        if (fp_kind == FP_SHORT) {                      /* less behind the second pass: our words could not be told from it */
            memmove(w + 99 + 19, w + 99 + 30, 14u * 4u);
            memmove(w + 99 + 8, w + 99 + 12, 21u * 4u);
            fp_n -= 15u;
        }
    }
    memcpy(fp_was, w, fp_n * 4u);
    memset(w + fp_n, 0x5a, 64u * 4u);
    cb->up = w + fp_n;
}
static int fp_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {    /* the game goes on in the middle of a look */
    int r = fd_rd(pid, a, o, n);
    if (fp_torn && fd_in(a, n, fd_seg, sizeof(fd_seg)) && ++fp_reads % fp_torn == 0u)
        fp_last[11] += 0x40u;
    return r;
}
/* What the front end of the GPU makes of the words: for each pass the registers it starts with, and what was waited for before it. The user
 * data too: the third pass counts on COMPUTE_USER_DATA_0/1 from before the recording. ViceFX's first try at this place set them, and the game
 * closed at the first frame of Focus (fsr4_f4_pm4.h, 6.7). */
struct fp_pass { uint32_t reg[0x80], at, waited; };
static uint32_t fp_run(const uint32_t *w, uint32_t n, struct fp_pass *o) {
    uint32_t i = 0u, k = 0u, j, reg[0x80], done = 0u, waited = 0u, val = 0u, len;
    uint64_t lab = 0ull;
    for (j = 0u; j < 0x80u; j++) reg[j] = 0xabc00000u + j;
    for (; i < n; i += len) {
        uint32_t h = w[i], op = (h >> 8) & 0xffu;
        len = h == FG_COPY_NOP1 ? 1u : ((h >> 16) & 0x3fffu) + 2u;
        assert((h >> 30) == 3u && i + len <= n);
        if (op == 0x76u)
            for (j = 2u; j < len; j++) { assert((w[i + 1u] + j - 2u) - 0x200u < 0x80u); reg[w[i + 1u] + j - 2u - 0x200u] = w[i + j]; }
        if (op == 0x63u) {
            const uint32_t *l = w[i + 1u] == 0x085e3920u ? FP_LISTS + 40 : (const uint32_t *)(uintptr_t)((uint64_t)w[i + 2u] << 32 | w[i + 1u]);
            for (j = 0u; j < w[i + 4u]; j++) reg[l[j * 2u] - 0x200u] = l[j * 2u + 1u];
        }
        if (op == 0x49u && ((w[i + 1u] >> 8) & 15u) == 5u && (w[i + 1u] & 0x3fu) == 0x28u) { done = k; lab = (uint64_t)w[i + 4u] << 32 | w[i + 3u]; val = w[i + 5u]; }
        if (op == 0x3cu && lab == ((uint64_t)w[i + 3u] << 32 | w[i + 2u]) && val == w[i + 4u] && (w[i + 1u] & 7u) == 3u) waited = done;
        if (op == 0x15u) { memcpy(o[k].reg, reg, sizeof(reg)); o[k].at = i; o[k].waited = waited; k++; assert(k < 8u); }
    }
    return k;
}
/* The last frame, word by word: the game's words are all there in their order, our packets stand right behind the second pass, and the
 * third one starts as it would without them, after a wait for them. copy: is there one? */
static uint32_t fp_moved;
static void fp_check(uint32_t copy) {
    const uint32_t *w = fp_last, at = fp_n >= 100u ? 99u : 97u;
    uint32_t i, k;
    struct fp_pass a[8], b[8];
    if (!copy) {
        assert(memcmp(w, fp_was, fp_n * 4u) == 0);
        return;
    }
    assert(memcmp(w, fp_was, at * 4u) == 0 && memcmp(w + at + FG_COPY_WORDS, fp_was + at, (fp_n - at) * 4u) == 0 && w[fp_n + FG_COPY_WORDS] == FG_COPY_NOP1);
    for (i = 0u; i < FG_COPY_WORDS; i++)
        assert(w[at + i] == (i == 26u ? FD_CP->cur : fd_kit->pm4[FD_CP->cur & 1u][i]));
    k = fp_run(fp_was, fp_n, a);
    assert(fp_run(w, fp_n + FG_COPY_WORDS, b) == k + 1u);
    assert(b[2].at == at + 16u && b[2].reg[0x0c] == fd_kit->pm4[FD_CP->cur & 1u][2] && b[2].reg[0x07] == 8u);
    for (i = 0u; i < k; i++)
        assert(memcmp(a[i].reg, b[i + (i > 1u)].reg, sizeof(a[i].reg)) == 0 || (i == 2u && fp_kind == FP_NO_THREADS));    /* that kind: until the next look */
    if (k == 3u)
        assert(b[3].waited == a[2].waited + (a[2].waited == 2u) && (fp_kind || a[2].waited == 2u));
    fp_moved += k == 3u;
}
static uint32_t fp_open_now(void) { return fd_kit->tail == FG_COPY_TAIL && fd_kit->key[0] != ~0u && fd_kit->passes == 2u; }
static uint32_t fp_tick_of(uint32_t stage, uint32_t passes, uint32_t frames) {
    uint32_t i;
    for (i = 0u; i < frames; i++) {
        const uint32_t may = passes == 2u ? fd_kit->key[0] != ~0u && fd_kit->passes == 2u && fd_kit->open == 2u : fd_mid && fp_open_now() && fp_n >= 100u && fp_kind != FP_SHORT;
        fd_frame(passes);
        if (fd_kit->open == 2u && memcmp(fd_mem + FG_VEL_TD_OFF, fd_kit->key, 64u) == 0)
            assert((FD_CP->cur != 0u) == (may != 0u) || passes == 3u);
        if (fd_kit->open == 2u)
            fp_check(FD_CP->cur);
    }
    i = fg_copy_tick(&fd_h, fp_rd, fd_wr, 1u, stage, FD_BUF, (uint64_t)(uintptr_t)fd_kit, &fd_out);
    assert(!fd_kit->tail || (stage >= 3u && fd_h.active && fd_kit->tail == fd_h.more.tail && fd_h.more.shut < 2u && !fd_h.more.hold));
    assert(fd_kit->passes == 2u || fd_kit->passes == ~0u);
    return i;
}
static uint32_t fp_tick(uint32_t stage, uint32_t passes) { return fp_tick_of(stage, passes, 15u); }
static uint32_t fp_until(uint32_t passes, uint32_t want, uint32_t most, int looks) {
    uint32_t i;
    for (i = 1u; i <= most; i++) {
        if (fp_tick(4u, passes) == want)
            return i;
        if (looks && i % 4u == 0u && fd_kit->key[0] != ~0u)     /* every two seconds, as fg_copy_looks does */
            fd_look();
    }
    return 0u;
}
static void fp_fresh(uint32_t kind) {
    fd_start(FG_COPY_BYTES);
    if (fp_small)
        memcpy(fd_mem + FG_VEL_TD_OFF, FP_TD1260, sizeof(FP_TD1260));
    memset(&fd_h, 0, sizeof(fd_h));
    fp_kind = kind;
    fp_torn = 0u;
    assert(fp_until(2u, FG_COPY_S_USING, 120u, 1) && fd_kit->passes == 2u && fd_h.live == 4u && !fd_h.more.news && fd_h.more.words == 97u && !fd_kit->tail);
}
static uint32_t fp_rnd(uint32_t n) {
    static uint32_t s = 7u;
    s = s * 1664525u + 1013904223u;
    return (s >> 8) % n;
}
static uint32_t *fp_nop_more(void *o, uint32_t n) { return fd_nop(o, n + 1u); }                  /* the library takes a word more */
static uint32_t *fp_nop_far(void *o, uint32_t n) { uint32_t *p = fd_nop(o, n + 2u); return p + 2; }  /* it does something else */
/* The game-side code alone, on both recordings. */
static void fp_words(void) {
    struct fg_agc_cb cb;
    struct fg_copy *cp = FD_CP;
    uint32_t i, k, n, seq, moved = fp_moved;
    uint32_t *td = (uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF);
    fp_fresh(FP_GOOD);
    for (i = 0u; i < 2000u; i++) {
        const uint32_t passes = 2u + (i & 1u), tail = i % 5u == 4u ? 40u + fp_rnd(9u) : 44u, how = i % 7u == 6u ? 1u + fp_rnd(7u) : 0u;
        cb = (struct fg_agc_cb){ fd_seg, fd_seg + 8192, fd_seg + fp_rnd(900u), fd_seg + 8192, 1u, 2u, fp_rnd(5u), 0u };
        fd_mid = how != 1u;                             /* the full build: never */
        fd_kit->tail = how == 2u ? 0u : tail;
        fd_kit->passes = how == 3u ? ~0u : 2u;          /* only looking */
        fd_kit->fn_nop = (uint64_t)(uintptr_t)(how == 4u ? fp_nop_far : i % 3u ? fd_nop : fp_nop_more);
        td[7] ^= how == 5u;                             /* another resolution */
        cp->up0 = cb.up;
        cp->cur = 0u;
        fp_record(&cb, passes);
        cp->up1 = cb.up;
        if (how == 7u && passes == 3u)
            fp_last[99] = fp_was[99] = 0xc0061000u;     /* as many words, but no barrier in front */
        if (how == 6u)
            cb.down = cb.up + 200;                      /* no room */
        for (k = n = 0u; k < 6u; k++) n += cp->end[k];
        seq = cp->seq;
        fg_copy_record(fd_kit, cp, &cb);
        for (k = 0u; k < 6u; k++) n -= cp->end[k];
        assert(n == ~0u);
        n = how ? how == 1u || how == 2u || how == 7u ? passes == 2u : 0u : passes == 2u || tail == 44u;
        assert((cp->cur != 0u) == (n != 0u) && cp->seq == seq + n && cp->up1 == fp_last + fp_n + (n && passes == 3u ? FG_COPY_WORDS : 0u));
        fp_check(n);
        if (n)
            assert(cb.up == fp_last + fp_n + FG_COPY_WORDS + (i % 3u == 0u) && fp_last[fp_n + 30u] == 0x5a5a5a5au);
        fd_mid = 1u;
        td[7] ^= how == 5u;
    }
    printf("passes: %u recordings with our packets before the third pass, word by word\n", fp_moved - moved);
    assert(fp_moved - moved > 500u);
}
/* In Focus and out of it every second, menus in between: from the second look on there is not one frame without its copy. */
static void fp_every_second(void) {
    uint32_t i, none, seq, frames = 0u;
    char line[512];
    fp_fresh(FP_GOOD);
    assert(fp_tick(4u, 3u) == FG_COPY_S_USING && !fd_kit->tail && fd_h.more.why == FG_COPY_X_FREE && fd_h.more.row == 1u && fd_h.more.regs == 0xffu);
    assert(fp_tick(4u, 3u) == FG_COPY_S_USING && fd_kit->tail == 44u && fd_h.live == 4u && fd_h.more.news);
    for (i = 0u; i < 3u; i++)
        assert(fg_copy_more_text(&fd_h, i, line, sizeof(line)) < 500);
    seq = FD_CP->seq;
    none = FD_CP->stat[2];
    for (i = 0u; i < 1200u; i++) {
        if (i % 30u < 8u && i % 60u >= 30u) {
            fd_tick(4u, 0u, 0u);                        /* a menu */
            assert(fd_kit->tail == 44u);
            continue;
        }
        assert(fp_tick(4u, 2u + (i / 2u) % 2u) == FG_COPY_S_USING && fd_h.live == 4u && fd_kit->tail == 44u && !fd_h.more.shut);
        frames += 15u;
        if (i % 4u == 3u)
            fd_look();
    }
    assert(FD_CP->seq == seq + frames && FD_CP->stat[2] == none && !fd_h.seen.bad);
    /* minutes of it */
    for (i = 0u; i < 240u; i++)
        assert(fp_tick(4u, 3u) == FG_COPY_S_USING && FD_CP->cur && fd_h.live == 4u);
    fp_tick(4u, 3u);
    assert(fg_copy_dump(fp_rd, 1u, &fd_out, line, sizeof(line)) > 0 && strstr(line, "recorded 143 words at 0x") && strstr(line, "3 passes, whole packets, and our copy behind the second pass:"));
    if (fp_small)                                       /* to the letter what the console said */
        assert(strstr(line, ": 50 49 79 3c 79 58 63 76:242*2 15:280x158/41 46 46 49 79 3c 79 58 63 76:242*2 15:280x158/8041 49 79 3c 79 58 63 76:242*2 15:140x79/41"));
    assert(fg_copy_more_text(&fd_h, 1u, line, sizeof(line)) > 0);
    if (fp_small)
        assert(strstr(line, "fg_copy: vectors 0xfbad2a0000, depth 0x105e680000 | named by pass: 1:2240x1260/22@105e680000 1:2240x1260/1@fbc0a20000 1:2240x1260/29@fbad2a0000 "
                            "1:1120x630/1@fbc08c0000 1:2240x1260/1@1079151800 1:2240x1260/56@fbc1830000 1:2240x1260/1@1079404c00 2:2240x1260/5@fb6d870000 "
                            "2:2240x1260/11@1079c20000 2:2240x1260/1@10796b8000 2:2240x1260/22@105e680000 2:2240x1260/56@fbc1830000 3:2240x1260/56@fb6e130000 "
                            "3:2240x1260/14@fb6db90000 3:2240x1260/11@1079c20000 3:2240x1260/5@107a1c0000"));
}
static void test_fg_passes(void) {
    uint32_t i, k, was;
    uint32_t *const td = (uint32_t *)(void *)(fd_mem + FG_VEL_TD_OFF);
    fd_kit = &fd_own_kit;
    fd_real = 1;
    fd_busy = 0u;
    for (fp_small = 0u; fp_small < 2u; fp_small++) {
        fp_words();
        fp_every_second();
        /* everything that says no: as before, no copies there, and the usual ones are not touched by it */
        for (k = 1u; k < FP_KINDS; k++) {
            fp_fresh(k);
            for (i = 0u; i < 30u; i++) {
                fp_tick(4u, 3u);
                if (fd_kit->tail || FD_CP->cur || fd_h.live != 4u) printf("kind %u small %u step %u: tail %u cur %x live %u why %u state %u\n", k, fp_small, i, fd_kit->tail, FD_CP->cur, fd_h.live, fd_h.more.why, fd_h.state);
                assert(!fd_kit->tail && !FD_CP->cur && fd_h.live == 4u);
            }
            if (fd_h.more.why != FP_WHY[k]) printf("kind %u: %u, not %u\n", k, fd_h.more.why, FP_WHY[k]);
            assert(fd_h.more.why == FP_WHY[k] && fd_h.state == FG_COPY_S_OTHER && !fd_h.ill && (fd_h.more.shut >= 2u) == (k == FP_LENT));
            assert(fp_until(2u, FG_COPY_S_USING, 4u, 0) && fd_h.live == 4u);
            /* the same when it was open: away from there at the first look, and back after two good ones, unless memory changes hands */
            fp_fresh(FP_GOOD);
            fp_tick(4u, 3u); fp_tick(4u, 3u);
            assert(fd_kit->tail == 44u);
            fp_kind = k;
            fp_tick(4u, 3u);
            assert((fd_kit->tail == 0u) == (FP_WHY[k] != FG_COPY_X_NONE) && fd_h.live == 4u);
            if (k == FP_LENT) fp_tick(4u, 3u);
            fp_kind = FP_GOOD;
            for (i = 0u; i < 3u; i++) fp_tick(4u, 3u);
            if ((fd_kit->tail == 44u) != (k != FP_LENT) || fd_h.live != 4u) printf("kind %u small %u: tail %u live %u why %u shut %u state %u seen %u/%u\n", k, fp_small, fd_kit->tail, fd_h.live, fd_h.more.why, fd_h.more.shut, fd_h.state, fd_h.seen.good, fd_h.seen.bad);
            assert((fd_kit->tail == 44u) == (k != FP_LENT) && fd_h.live == 4u);
        }
        /* it changes while it is read: no answer, and nothing begins by that */
        for (k = 1u; k < 5u; k++) {
            fp_fresh(FP_GOOD);
            fp_torn = k;
            for (i = 0u; i < 8u; i++) { fp_reads = 0u; fp_tick(4u, 3u); assert(!fd_kit->tail && fd_h.live == 4u); }
        }
        fp_torn = 0u;
        /* the copies there do not arrive, are not found or are empty: no more of them in this game, and the usual ones are in use again soon */
        for (k = 0u; k < 3u; k++) {
            fp_fresh(FP_GOOD);
            fp_tick(4u, 3u); fp_tick(4u, 3u);
            for (i = 0u; i < 60u && !fd_h.more.shut; i++) {
                fd_gpu = k != 0u;
                fd_find = k != 1u;
                fd_content = k == 2u ? FD_ZERO : FD_GOOD;
                assert(!fg_guard_trouble(fp_tick(4u, 3u)));
                if (i % 4u == 3u) fd_look();
            }
            fd_gpu = fd_find = 1;
            fd_content = FD_GOOD;
            assert(fd_h.more.shut == 2u && !fd_kit->tail && fd_h.live == 3u && i < 20u);
            for (i = 0u; i < 20u; i++) { fp_tick(4u, 3u); assert(!fd_kit->tail); }
            assert(fp_until(2u, FG_COPY_S_USING, 60u, 1));
            fd_h.more.known = 1u;
            for (i = 0u; i < 20u; i++) { fp_tick(4u, 3u); assert(!fd_kit->tail); }
        }
        /* and trouble long after the last such recording is not theirs */
        fp_fresh(FP_GOOD);
        fp_tick(4u, 3u); fp_tick(4u, 3u);
        for (i = 0u; i < 20u; i++) fp_tick(4u, 2u);
        fd_gpu = 0;
        assert(fp_until(2u, FG_COPY_S_SILENT, 6u, 0) && !fd_h.more.shut);
        /* proven in an evening before: from the first recording on, without a look; a look that finds something wrong still ends it */
        fp_fresh(FP_GOOD);
        fd_h.more.known = 1u;
        fp_tick(4u, 2u);
        assert(fd_kit->tail == 44u);
        fd_frame(3u);
        assert(FD_CP->cur);
        fp_check(1u);
        fp_kind = FP_NO_WAIT;
        for (i = 0u; i < 6u; i++) { fp_tick(4u, 3u - i % 2u); assert(!fd_kit->tail); }
        fp_kind = FP_GOOD;
        fp_tick(4u, 3u); fp_tick(4u, 3u);
        assert(fd_kit->tail == 44u);
        /* the bridge takes it back; and a step less */
        fd_h.more.known = 0u;
        fd_h.more.hold = 1u;
        fp_tick(4u, 3u);
        assert(!fd_kit->tail && fd_h.live == 4u);
        fd_h.more.hold = 0u;
        fp_tick(4u, 3u); fp_tick(4u, 3u);
        assert(fd_kit->tail == 44u);
        fp_tick(2u, 3u);
        assert(!fd_kit->tail && fd_kit->key[0] == ~0u);
        fp_tick(2u, 3u);
        assert(!FD_CP->cur);
        assert(fp_until(2u, FG_COPY_S_USING, 60u, 1));
        /* another resolution in the middle of Focus: the copies pause for the change, words are not moved meanwhile, and it goes on in Focus */
        fp_fresh(FP_GOOD);
        fp_tick(4u, 3u); fp_tick(4u, 3u);
        was = FD_CP->end[FG_COPY_DONE];
        if (fp_small) td[0] += 0x100u, fp_kind = FP_NO_VECTORS;     /* its tables have others now */
        else td[0] += 0x100u;
        fd_frame(3u);
        assert(!FD_CP->cur && FD_CP->end[FG_COPY_DONE] == was);
        fp_tick(4u, 3u);
        assert(!fd_kit->tail);
        for (i = 0u; i < 60u && !(fd_h.gen == 2u && fd_h.live == 4u); i++) { fp_tick(4u, 3u); if (i % 4u == 3u && fd_kit->key[0] != ~0u) fd_look(); }
        assert((i < 60u) == !fp_small && (fp_small || FD_CP->cur));
        /* a daemon that was started again in the middle of it: closed at once, and open again when it has looked */
        fp_fresh(FP_GOOD);
        fp_tick(4u, 3u); fp_tick(4u, 3u);
        memset(&fd_h, 0, sizeof(fd_h));
        fp_tick(4u, 3u);
        assert(fd_kit->passes == ~0u && !fd_kit->tail);
        assert(fp_until(2u, FG_COPY_S_USING, 120u, 1));
        fp_tick(4u, 3u); fp_tick(4u, 3u);
        assert(fd_kit->tail == 44u);
        /* the full build: the same daemon, and never a copy there */
        fd_mid = 0u;
        fp_fresh(FP_GOOD);
        for (i = 0u; i < 20u; i++) { fp_tick(4u, 3u); assert(!FD_CP->cur && fd_h.live == 4u); }
        assert(fd_h.state == FG_COPY_S_OTHER && fp_until(2u, FG_COPY_S_USING, 4u, 0));
        fd_mid = 1u;
        /* any order of all this: fp_tick_of checks what must never be */
        for (k = 0u; k < 25u; k++) {
            fp_fresh(FP_GOOD);
            for (i = 0u; i < 300u; i++) {
                uint32_t now = 2u + (fp_rnd(9u) > 4u), run = 1u + fp_rnd(8u);
                if (!fp_rnd(12u)) fp_kind = fp_rnd(3u) ? FP_GOOD : fp_rnd(FP_KINDS);
                if (!fp_rnd(15u)) fd_content = fp_rnd(3u) ? FD_GOOD : (int)fp_rnd(4u);
                if (!fp_rnd(15u)) fd_gpu = fp_rnd(3u) != 0u;
                if (!fp_rnd(30u)) fd_h.more.hold = fp_rnd(2u);
                if (!fp_rnd(30u)) fd_h.more.known = fp_rnd(2u);
                for (; run; run--, i++) {
                    fp_tick_of(fp_rnd(40u) ? 4u : fp_rnd(5u), now, fp_rnd(16u));
                    if (!fp_rnd(4u) && fd_kit->key[0] != ~0u) fd_look();
                }
            }
            fd_content = FD_GOOD;                       /* and it always finds back to the usual */
            fd_gpu = fd_find = 1;
            fp_kind = FP_GOOD;
            assert(fp_until(2u, FG_COPY_S_USING, 300u, 1));
        }
    }
    printf("passes: %u recordings with a copy before the third pass in all\n", fp_moved);
    fp_small = 0u;
    fd_real = 0;
    fd_busy = 2u;
}

/* The same through vt_bridge.c: what the log and the status say. */
static uint32_t fp_count(const char *what) {
    uint32_t n = 0u;
    const char *p = fd_log;
    while ((p = strstr(p, what)) != NULL)
        n++, p++;
    return n;
}
/* Words that may move have a mark of their own on the disk (fg_pass_before in vt_bridge.c); fd_wr looks at the disk at every such write */
static void fp_open(void) {
    fd_game(FG_COPY_BYTES, 1);
    assert(fd_play(90u, 2u) == FG_COPY_S_USING && fd_kit->passes == 2u);
}
