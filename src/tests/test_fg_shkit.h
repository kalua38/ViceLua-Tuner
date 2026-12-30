/* test_fg_shkit.h -- the daemon's half of fg_shkit.h against a fake game. Included by test_fg_sched.c. */
#include "fg_shkit_host.h"

const struct fg_sh_src *fg_sh_grab_source(void) { extern const struct fg_sh_src *sk_grab; return sk_grab; }
const struct fg_sh_src *sk_grab = NULL;     /* the program of the capture (vt/fg_grab.h) */

static uint8_t sk_page[0x4000] __attribute__((aligned(16)));
static uint8_t *sk_gpu;                      /* our scratch memory */
static uint32_t sk_ui, sk_nopre, sk_bad, sk_dead, sk_writes, sk_early;
#define SK ((struct fg_sh_kit *)(void *)(sk_page + FG_SH_PAGE_OFF))
#define SK_DATA ((uint64_t)(uintptr_t)sk_page)
#define SK_BUF ((uint64_t)(uintptr_t)sk_gpu - FG_SCRATCH_OFF)

static int sk_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    (void)pid;
    if (sk_dead)
        return -1;
    /* never look at a place of the shaders the game has not written yet, unless they were in use */
    if (a >= (uint64_t)(uintptr_t)sk_gpu && a < (uint64_t)(uintptr_t)sk_gpu + 0x20000u && !SK->opened &&
        *(const uint32_t *)(uintptr_t)a == 0xeeeeeeeeu)
        sk_early++;
    memcpy(o, (const void *)(uintptr_t)a, n);
    return 0;
}
static int sk_wr(uint32_t pid, uint64_t a, const uint8_t *d, uint32_t n) {
    (void)pid;
    if (sk_dead)
        return -1;
    assert(a >= (uint64_t)(uintptr_t)SK && a + n <= (uint64_t)(uintptr_t)(SK + 1));    /* nothing but the kit */
    assert(!SK->go || a + n <= (uint64_t)(uintptr_t)&SK->magic || a >= (uint64_t)(uintptr_t)(SK + 1)); /* not under a waiting piece */
    memcpy((void *)(uintptr_t)a, d, n);
    sk_writes++;
    return 0;
}
/* What copy_begin does once per frame. */
static void sk_frame(void) {
    if (SK->go) {
        assert(SK->off >= FG_SH_CODE_OFF && SK->off + FG_SH_PIECE * 4u <= FG_SH_CODE_END && !(SK->off & 0xfffu));
        assert(!SK->opened);                                    /* never a change under an entry that was open */
        memcpy(sk_gpu + SK->off, SK->piece, FG_SH_PIECE * 4u);
        if (sk_bad) {
            sk_gpu[SK->off + 77u] ^= 1u;
            sk_bad--;
        }
        SK->go = 0u;
    }
}
static void sk_start(void) {
    memset(sk_page, 0, sizeof(sk_page));
    memset(sk_gpu, 0xee, 0x20000u);
    SK->magic = FG_SH_MAGIC;
    sk_bad = sk_dead = sk_writes = sk_early = 0u;
}
static uint32_t sk_open(void) {
    uint32_t i, m = 0u;
    for (i = 0u; i < FG_SH_KINDS; i++) {
        assert(SK->e[i].open == 0u || SK->e[i].open == FG_SH_OPEN);
        m |= (uint32_t)(SK->e[i].open != 0u) << i;
    }
    return m;
}
/* An open entry means that its shader is in GPU memory, whole, with something harmless behind it. */
static void sk_check(const struct fg_sh_src *src) {
    uint32_t i, k, m = sk_open();
    for (i = 1u; i < FG_SH_KINDS; i++) {
        const struct fg_sh_src *s = &src[i == FG_SH_FILL ? FG_SH_SRC_FILL : FG_SH_SRC_INTER];
        const uint8_t *at = (const uint8_t *)(uintptr_t)(SK->e[i].pgm << 8);
        if (!(m >> i & 1u))
            continue;
        assert(SK->opened && s->len && memcmp(at, s->code, s->len) == 0);
        for (k = 0u; k < 256u; k += 4u)
            assert(*(const uint32_t *)(const void *)(at + s->len + k) == 0xbf9f0000u);
        assert(SK->e[i].rsrc1 == (0xc02c01c0u | ((s->vgprs + 3u) / 4u - 1u)));
        assert(SK->e[i].ahead == (i == FG_SH_FILL ? 0x3eaaaaabu : 0u) && SK->e[i].real <= (uint32_t)(i == FG_SH_FILL));
        assert(SK->e[i].pre_dw == ((i != FG_SH_FILL || s->pre) && src[FG_SH_SRC_PRE].len && !sk_nopre ? (sk_ui ? 54u : 52u) : 0u));
    }
}
static uint32_t sk_run(struct fg_sh_host *h, const struct fg_sh_src *src, uint32_t want, uint32_t n) {
    uint32_t st = 0u;
    while (n--) {
        st = fg_sh_tick(h, src, sk_rd, sk_wr, 1u, want, SK_BUF, SK_DATA);
        sk_check(src);
        sk_frame();
        sk_check(src);
    }
    return st;
}

static void test_shkit(void) {
    static uint8_t a[9004], b[300], c[7000], c2[7000];
    struct fg_sh_src src[FG_SH_SRCS] = { { a, sizeof(a), 48u, 0u, 0u }, { b, sizeof(b), 32u, 0u, 0u }, { c, sizeof(c), 33u, 0u, 0u } }, none[FG_SH_SRCS];
    struct fg_sh_host h;
    char line[400];
    uint32_t i, k;
    void *raw = malloc(0x20000u + 0x20000u + 256u);
    assert(raw);
    sk_gpu = (uint8_t *)(((uintptr_t)raw + 0x1ffffu) & ~(uintptr_t)0x1ffffu);
    for (i = 0u; i < sizeof(a); i++) a[i] = (uint8_t)(i * 7u + 1u);
    for (i = 0u; i < sizeof(b); i++) b[i] = (uint8_t)(i * 5u + 2u);
    for (i = 0u; i < sizeof(c); i++) c[i] = (uint8_t)(i * 3u + 3u), c2[i] = c[i];
    c2[4000] ^= 1u;
    memset(none, 0, sizeof(none));

    /* a runtime that does not know the kit, no shaders, nothing wanted: not one write */
    sk_start();
    memset(&h, 0, sizeof(h));
    SK->magic = 0u;
    assert(sk_run(&h, src, 7u, 5u) == FG_SH_S_NO_KIT);
    SK->magic = FG_SH_MAGIC;
    assert(sk_run(&h, none, 7u, 5u) == FG_SH_S_NONE && sk_run(&h, src, 0u, 5u) == FG_SH_S_OFF && !sk_writes);
    assert(fg_sh_tick(&h, src, sk_rd, sk_wr, 1u, 7u, 0ull, SK_DATA) == FG_SH_S_OFF && !sk_writes);

    /* the normal way: 9004 + 300 + 7000 bytes with their padding are 5 pieces */
    assert(sk_run(&h, src, 1u, 1u) == FG_SH_S_LOADING && !sk_open());
    for (i = 0u; i < 20u && h.state != FG_SH_S_READY; i++) sk_run(&h, src, 1u, 1u);
    assert(h.state == FG_SH_S_READY && i < 9u && h.size == 5u * 4096u && sk_open() == 1u << FG_SH_HALF && !sk_early);
    assert(fg_sh_text(&h, line, sizeof(line)) > 0 && strstr(line, "ready") && strstr(line, "in use: interpolation"));
    k = sk_writes;
    assert(sk_run(&h, src, 1u, 20u) == FG_SH_S_READY && sk_writes == k);      /* and then nothing more to do */
    /* the packets of the pre-pass: whole, for the right table, and nothing of the first shader's in them */
    for (i = 0u; i < 2u; i++) {
        const uint32_t *w = SK->pre[i];
        uint64_t t = (uint64_t)(uintptr_t)sk_gpu + 0x500u + i * 0x2000u, p = ((uint64_t)w[3] << 32 | w[2]) << 8;
        uint32_t n = 0u, disp = 0u;
        while (n < 52u) {
            uint32_t op = (w[n] >> 8) & 0xffu;                  /* the compute bit where fg_rt_syms.pm4_init has it */
            assert((w[n] >> 30) == 3u && (w[n] & 0xffu) == (op == 0x76u || op == 0x15u ? 2u : 0u));
            disp += ((w[n] >> 8) & 0xffu) == 0x15u;
            n += ((w[n] >> 16) & 0x3fffu) + 2u;
        }
        assert(n == 52u && disp == 1u && memcmp((const void *)(uintptr_t)p, b, sizeof(b)) == 0);
        assert(w[27] == (uint32_t)t && w[28] == (uint32_t)(t >> 32) && w[33] == (uint32_t)(t >> 8) && w[34] == (uint32_t)(t >> 40) && w[6] == 0xc02c01c7u);
        assert(w[42] == 0xc0004600u && w[43] == 0x407u && w[51] == 0x9000u && !w[52]);
        assert(memcmp(w + 44, w + 29, 7u * 4u) == 0);
    }
    /* with the two words for the interface: the same packets, two words more, 60 x 69 groups; and the two may change while everything is open */
    {
        uint32_t was[2][52];
        for (i = 0u; i < 2u; i++) memcpy(was[i], SK->pre[i], sizeof(was[i]));
        assert(!h.ui);
        sk_run(&h, src, 33u, 1u);
        assert(!sk_open() && !h.ui);                    /* closed first, changed a step later */
        sk_ui = 1u;
        assert(sk_run(&h, src, 33u, 3u) == FG_SH_S_READY && sk_open() == 1u << FG_SH_HALF && h.ui);
        for (i = 0u; i < 2u; i++) {
            const uint32_t *w = SK->pre[i];
            uint32_t n = 0u, o = 0u;
            while (n < 54u) n += ((w[n] >> 16) & 0x3fffu) + 2u;
            assert(n == 54u && !w[54] && !w[55] && w[FG_SH_PRE_UI - 4u] == FG_SH_PRE_UI_HEAD && w[FG_SH_PRE_UI - 3u] == 0x240u);
            assert(w[FG_SH_PRE_UI] == FG_SH_UI_ONE && !w[FG_SH_PRE_UI + 1u] && w[39] == 0xc0031502u && w[40] == 60u && w[41] == 69u && w[42] == 1u && w[43] == 5u);
            for (n = 0u; n < 54u; n++) {
                if (n == FG_SH_PRE_UI || n == FG_SH_PRE_UI + 1u) continue;
                if (n != 7u && n != 25u && n != 40u && n != 41u) assert(w[n] == was[i][o]);
                o++;
            }
            assert(o == 52u && was[i][7] == 0x984u && w[7] == 0x988u && was[i][25] == 0xc0027602u);
        }
        SK->pre[0][FG_SH_PRE_UI] = 0x700fbdcu; SK->pre[1][FG_SH_PRE_UI] = 0x3000000u; SK->pre[1][FG_SH_PRE_UI + 1u] = 77u;
        k = sk_writes;
        assert(sk_run(&h, src, 33u, 9u) == FG_SH_S_READY && sk_writes == k && SK->pre[1][FG_SH_PRE_UI + 1u] == 77u && h.ui);
        SK->pre[0][30] = 5u; SK->pre[0][31] ^= 1u;      /* any other word: closed, and all of it as it should be, with no address in it */
        sk_run(&h, src, 33u, 3u);
        assert(h.ui && sk_open() && SK->pre[0][FG_SH_PRE_UI] == FG_SH_UI_ONE && !SK->pre[1][FG_SH_PRE_UI + 1u]);
        sk_run(&h, src, 1u, 1u);
        sk_ui = 0u;
        assert(sk_run(&h, src, 1u, 3u) == FG_SH_S_READY && !h.ui);
        for (i = 0u; i < 2u; i++) assert(memcmp(was[i], SK->pre[i], sizeof(was[i])) == 0 && !SK->pre[i][52] && !SK->pre[i][53]);
    }
    /* what the pre-pass answered, from table 0: only of an interpolation with the copies of N-1 */
    {
        static const uint32_t t[8][2] = { { 0x3f800000u, 0x400001u }, { 0xbf8ccccdu, 0x400003u }, { 0u, 0x780001u }, { 0x80000000u, 0x400001u },
                                          { 0x40800000u, 0x400001u }, { 0x7fc00000u, 0x400001u }, { 0x3f800000u, 0x400002u }, { 0x3f800000u, 1u } };
        uint32_t *d = (uint32_t *)(void *)(sk_gpu + 0x500u);
        memset(h.pace, 0, sizeof(h.pace));
        for (i = 0u; i < 8u; i++) {
            d[37] = t[i][0], d[51] = t[i][1];
            sk_run(&h, src, 1u, 1u);
        }
        assert(h.pace[0] == 2u && h.pace[1] == 2u && h.pace[2] == 2u && h.last == 0x7fc00000u);
        d[51] = 0u;
    }
    /* on and off, each by itself, live */
    assert(sk_run(&h, src, 3u, 1u) == FG_SH_S_READY && sk_open() == 6u);
    assert(sk_run(&h, src, 7u, 1u) == FG_SH_S_READY && sk_open() == 14u);
    assert(sk_run(&h, src, 2u, 1u) == FG_SH_S_READY && sk_open() == 4u);
    assert(sk_run(&h, src, 0u, 1u) == FG_SH_S_OFF && sk_open() == 0u);
    assert(sk_run(&h, src, 7u, 1u) == FG_SH_S_READY && sk_open() == 14u);
    /* what a fill compares with is changed only while it is closed, and a step later */
    assert(SK->e[2].real == 1u);
    assert(sk_run(&h, src, 15u, 1u) == FG_SH_S_LOADING && sk_open() == 0u && SK->e[2].real == 1u);
    assert(sk_run(&h, src, 15u, 1u) == FG_SH_S_LOADING && sk_open() == 0u && SK->e[2].real == 0u);
    assert(sk_run(&h, src, 15u, 1u) == FG_SH_S_READY && sk_open() == 14u && SK->e[2].real == 0u);
    fg_sh_tick(&h, src, sk_rd, sk_wr, 1u, 7u + 16u, SK_BUF, SK_DATA);                   /* and the pre-pass likewise */
    assert(sk_open() == 0u && SK->e[1].pre_dw == 52u);
    sk_nopre = 1u;
    assert(sk_run(&h, src, 7u + 16u, 2u) == FG_SH_S_READY && sk_open() == 14u && SK->e[1].pre_dw == 0u && SK->e[2].real == 1u);
    fg_sh_tick(&h, src, sk_rd, sk_wr, 1u, 7u, SK_BUF, SK_DATA);
    sk_nopre = 0u;
    for (i = 0u; i < 3u; i++) sk_run(&h, src, 7u, 1u);
    assert(h.state == FG_SH_S_READY && sk_open() == 14u && SK->e[2].real == 1u);
    /* the daemon starts again: everything is there and stays open */
    memset(&h, 0, sizeof(h));
    k = sk_writes;
    assert(sk_run(&h, src, 7u, 2u) == FG_SH_S_READY && sk_open() == 14u && sk_writes == k);
    /* another version of the daemon with another fill: closes everything, changes nothing, says so */
    src[2].code = c2;
    memset(&h, 0, sizeof(h));
    for (i = 0u; i < 3u; i++) {
        fg_sh_tick(&h, src, sk_rd, sk_wr, 1u, 7u, SK_BUF, SK_DATA);
        assert(!SK->go);
    }
    assert(h.state == FG_SH_S_FOREIGN && !sk_open() && memcmp((const void *)(uintptr_t)(SK->e[2].pgm << 8), c, sizeof(c)) == 0);
    src[2].code = c;

    /* a daemon that dies half way, at every step, and the next one, even of another version */
    for (k = 1u; k < 9u; k++) {
        sk_start();
        memset(&h, 0, sizeof(h));
        sk_run(&h, src, 7u, k);
        if (SK->opened)
            break;
        assert(!sk_open());
        src[2].code = c2;
        memset(&h, 0, sizeof(h));
        for (i = 0u; i < 20u && h.state != FG_SH_S_READY; i++) sk_run(&h, src, 7u, 1u);
        assert(h.state == FG_SH_S_READY && sk_open() == 14u);
        src[2].code = c;
    }
    assert(k > 4u);
    /* the game does not take the piece (menu, copies off): it waits, writes nothing over it, and goes on later */
    sk_start();
    memset(&h, 0, sizeof(h));
    for (i = 0u; i < 9u; i++) assert(fg_sh_tick(&h, src, sk_rd, sk_wr, 1u, 7u, SK_BUF, SK_DATA) == FG_SH_S_LOADING);
    assert(sk_writes == 3u && !sk_open());
    assert(sk_run(&h, src, 0u, 1u) == FG_SH_S_OFF && !sk_open());
    for (i = 0u; i < 20u && h.state != FG_SH_S_READY; i++) sk_run(&h, src, 7u, 1u);
    assert(h.state == FG_SH_S_READY);
    /* a piece that arrives damaged is sent again; one that always does ends it */
    sk_start();
    memset(&h, 0, sizeof(h));
    sk_bad = 3u;
    for (i = 0u; i < 20u && h.state != FG_SH_S_READY; i++) sk_run(&h, src, 7u, 1u);
    assert(h.state == FG_SH_S_READY && i > 8u);
    sk_start();
    memset(&h, 0, sizeof(h));
    sk_bad = 1000u;
    assert(sk_run(&h, src, 7u, 30u) == FG_SH_S_BAD && !sk_open() && !SK->opened);
    /* the game is gone */
    sk_dead = 1u;
    assert(sk_run(&h, src, 7u, 2u) == FG_SH_S_OFF);
    /* what must not go out at all */
    sk_start();
    for (i = 0u; i < 5u; i++) {
        struct fg_sh_src s[FG_SH_SRCS];
        memcpy(s, src, sizeof(s));
        if (i == 0u) s[0].len = 9002u;
        if (i == 1u) s[0].len = FG_SH_LONGEST + 4u;
        if (i == 2u) s[0].vgprs = 65u;
        if (i == 3u) s[1].vgprs = 65u;
        if (i == 4u) s[2].vgprs = 0u;
        memset(&h, 0, sizeof(h));
        assert(sk_run(&h, s, 7u, 5u) == FG_SH_S_NONE && !sk_writes);
    }
    /* the longest ones: two of that length and a fill go in, whole and in their own places; three do not fit and nothing goes out */
    {
        static uint8_t l[FG_SH_LONGEST];
        struct fg_sh_src s[FG_SH_SRCS] = { { l, sizeof(l), 56u, 0u, 0u }, { l, sizeof(l) - 256u, 32u, 0u, 0u }, { c, sizeof(c), 32u, 0u, 0u } };
        for (i = 0u; i < sizeof(l); i++) l[i] = (uint8_t)(i * 11u + (i >> 8));
        sk_start();
        memset(&h, 0, sizeof(h));
        for (i = 0u; i < 60u && h.state != FG_SH_S_READY; i++) sk_run(&h, s, 7u, 1u);
        assert(h.state == FG_SH_S_READY && sk_open() == 14u && h.size <= FG_SH_CODE_END - FG_SH_CODE_OFF && i <= h.size / 4096u + 4u);
        for (k = 0u; k < 2u; k++)
            assert(memcmp((const void *)(uintptr_t)((((uint64_t)SK->pre[k][3] << 32) | SK->pre[k][2]) << 8), l, sizeof(l) - 256u) == 0);
        assert(*(const uint32_t *)(const void *)(sk_gpu + FG_SH_CODE_OFF + h.size) == 0xeeeeeeeeu);     /* nothing behind them */
        /* the capture goes in right before the small pass, whole; and when there is no room for it the others go in without it */
        for (k = 0u; k < 2u; k++) {
            static uint8_t g[FG_SH_GRAB_LEN];
            const struct fg_sh_src one = { g, k ? 764u : sizeof(g), 16u, 0u, 1u };
            for (i = 0u; i < sizeof(g); i++) g[i] = (uint8_t)(i * 13u + 5u);
            sk_grab = &one;
            sk_start();
            memset(&h, 0, sizeof(h));
            for (i = 0u; i < 60u && h.state != FG_SH_S_READY; i++) sk_run(&h, s, 7u, 1u);
            assert(h.state == FG_SH_S_READY && sk_open() == 14u && (h.grab != 0u) == !k && h.off[0] == 0u);
            assert(k || (h.off[1] == h.grab + FG_SH_GRAB_LEN && !(h.grab & 255u) && memcmp(sk_gpu + FG_SH_CODE_OFF + h.grab, g, sizeof(g)) == 0));
            assert(memcmp(sk_gpu + FG_SH_CODE_OFF + h.off[1], l, sizeof(l) - 256u) == 0);
        }
        {
            static uint8_t big[20000];
            const struct fg_sh_src one = { l, FG_SH_GRAB_LEN, 16u, 0u, 1u };
            struct fg_sh_src t[FG_SH_SRCS] = { { l, sizeof(l), 56u, 0u, 0u }, { l, sizeof(l), 32u, 0u, 0u }, { big, sizeof(big), 32u, 0u, 0u } };
            sk_grab = &one;
            memset(&h, 0, sizeof(h));
            assert(fg_sh_lay(&h, t) && !h.grab && h.have == 7u);
        }
        sk_grab = NULL;
        s[2].code = l, s[2].len = sizeof(l);
        sk_start();
        memset(&h, 0, sizeof(h));
        assert(sk_run(&h, s, 7u, 5u) == FG_SH_S_NONE && !sk_writes);
    }
    /* a fill that wants the small pass before it, with and without it, and in a version that has none */
    src[2].pre = 1u;
    for (k = 0u; k < 2u; k++) {
        sk_nopre = k;
        sk_start();
        memset(&h, 0, sizeof(h));
        for (i = 0u; i < 20u && h.state != FG_SH_S_READY; i++) sk_run(&h, src, k ? 23u : 7u, 1u);
        assert(h.state == FG_SH_S_READY && sk_open() == 14u && SK->e[2].pre_dw == (k ? 0u : 52u) && SK->e[1].pre_dw == SK->e[2].pre_dw);
    }
    sk_nopre = 0u;
    sk_start();
    /* only one of them in this version */
    memset(&h, 0, sizeof(h));
    memset(&src[0], 0, sizeof(src[0]));
    memset(&src[1], 0, sizeof(src[1]));
    for (i = 0u; i < 20u && h.state != FG_SH_S_READY; i++) sk_run(&h, src, 7u, 1u);
    assert(h.state == FG_SH_S_READY && sk_open() == 4u && !SK->e[1].pgm && !SK->e[3].pgm);
    free(raw);
}

/* Which copies belong together. */
static void test_copy_prev(void) {
    static struct fg_copy c;
    uint32_t slot, n, i;
    memset(&c, 0, sizeof(c));
    assert(!fg_copy_prev(&c, 0x11u, 0u));                           /* the very first copy has nothing before it */
    for (slot = 0u; slot < 16u; slot += 2u)
        for (n = 2u; n < 6u; n++) {
            uint32_t tok = n * 16u + slot + (n & 1u), prev = (n - 1u) * 16u + slot + ((n - 1u) & 1u);
            c.label[prev & 1u] = prev;
            c.label[tok & 1u] = tok;
            assert(fg_copy_prev(&c, tok, prev));
            for (i = 0u; i < 256u; i++)                             /* and nothing else does */
                assert(fg_copy_prev(&c, tok, i) == (i == prev));
            c.label[prev & 1u] = tok + 16u;                         /* the frame after is already there */
            assert(!fg_copy_prev(&c, tok, prev));
        }
}

/* Defects found by reviewers. */
static void test_jit_defects(void) {
    struct fg_jit j;
    uint32_t i, t;
    /* the time a slot was submitted may be of another frame, even hours old: it must not become the GPU's time */
    for (i = 0u; i < 80u; i++) {
        uint32_t age = i * 60000000u + 50000u;
        memset(&j, 0, sizeof(j));
        j.busy_us = 24000u;
        t = 4000000000u;
        j.slot_sub_us[0] = t - age;
        fg_jit_measure(&j, 0u, 1000, t, 0u);
        assert(j.busy_us == 24750u && !j.gpu);
        j.slot_sub_us[0] = t + 5000u;                               /* and from the future */
        fg_jit_measure(&j, 0u, 1000, t, 0u);
        assert(j.busy_us <= 25500u && !j.gpu);
    }
    /* a frame without a copy of its own now and then does not bring the whole margin back; half a minute without does */
    memset(&j, 0, sizeof(j));
    j.top[0] = 9000u;
    j.top[1] = 1000u;
    j.cheap = 1u << 31;
    fg_jit_margin(&j, -20000);
    assert(j.extra_us < 1100u);
    j.cheap >>= 5;
    fg_jit_margin(&j, -20000);
    assert(j.extra_us < 1100u);
    j.cheap = 0u;
    fg_jit_margin(&j, -20000);
    assert(j.extra_us > 8000u);
    /* very slow frames are left alone; a single one, or a pause, changes nothing */
    memset(&j, 0, sizeof(j));
    j.ready_us = t = 5000000u;
    for (i = 0u; i < 60u; i++) fg_jit_measure(&j, 0u, 1000, t += 40000u, 0u);
    assert(j.mean_us > 39000u && j.mean_us < FG_FILL_SLOW_US);
    fg_jit_measure(&j, 0u, 1000, t += 99000u, 0u);
    assert(j.mean_us < FG_FILL_SLOW_US);
    fg_jit_measure(&j, 0u, 1000, t += 9000000u, 0u);
    assert(j.mean_us < FG_FILL_SLOW_US);
    for (i = 0u; i < 30u; i++) fg_jit_measure(&j, 0u, 1000, t += 62000u, 0u);
    assert(j.mean_us >= FG_FILL_SLOW_US);
    for (i = 0u; i < 6u; i++) fg_jit_measure(&j, 0u, 1000, t += 34000u, 0u);
    assert(j.mean_us < FG_FILL_SLOW_US && !j.shy);
    /* the real frame came back after a fill: as late as it really is, and not a sign that the fill was wrong */
    j.shy_len = 40u;
    j.rel_us[0] = t;
    j.slot_sub_us[0] = t + 20000u;
    fg_jit_measure(&j, 0u, 5000, t + 90000u, FG_FILL_BACK);
    assert(j.slack_us == 5000 - 4 * (int32_t)FG_JIT_VBLANK_US && j.shy <= 1u && j.shy_len == 10u);
}
