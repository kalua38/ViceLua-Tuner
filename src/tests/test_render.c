/* vt_render.h against a pretend game: cc -Isrc/vt -Isrc/fg -Isrc/core src/tests/test_render.c && ./a.out */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "vt_render.h"
#include "fg_copy.h"
#include "fg_copy_host.h"
#include "fg_guard.h"

#define BASE 0x3d1a8000ull
#define EXEC 0x0a2a8638u
#define PEXEC 0x0a2a8598u
#define HEAP 0x0e2ee5a0u
static uint32_t OBJ = 0x0b300db0u;      /* somewhere in the range, and where it is on the user's copy (VR_OBJ) */
#define PAGE 0x7ef860000ull
#define ENTRY (EXEC - 24u)

static struct { uint64_t entry, heap, objv, pssrv; uint32_t s[4]; float sc[2]; uint8_t page[0x4000]; } G;
static unsigned long T;
static int kept, lost_obj, page_at, fill_at, heap_at, obj_at, images_at, mark, mark_fails, marks, swaps, code_writes, wrong_writes, read_fails, swap_dead, heap_on_swap;
static char last[4096];

static void step(void) {                    /* the game goes on by itself */
    if (!G.entry && T >= (unsigned long)fill_at) G.entry = BASE + VR_FN;
    if (T >= (unsigned long)obj_at && !lost_obj) { G.objv = BASE + EXEC - 104u; G.pssrv = BASE + PEXEC - 104u; }
    if (T >= (unsigned long)heap_at) G.heap = 0x2d80u;
    if (T >= (unsigned long)images_at && !G.s[0]) {       /* its size setup asks the entry */
        float f = 0.6666667f;
        if (G.entry == PAGE + VR_STUB_AT) {
            uint8_t *c = G.page + VR_STUB_AT;
            assert(c[0] == 0xb8 && c[5] == 0x89 && c[6] == 0x87 && c[11] == 0x89 && c[12] == 0x87 && c[17] == 0xc3);
            uint32_t o1, o2; memcpy(&o1, c + 7, 4); memcpy(&o2, c + 13, 4);
            assert(o1 == 0x90u && o2 == 0x94u);
            memcpy(&f, c + 1, 4u);
        }
        G.sc[0] = G.sc[1] = f;
        G.s[0] = G.s[2] = (uint32_t)(3840.0f * f); G.s[1] = G.s[3] = (uint32_t)(2160.0f * f);
    }
}
static int put(uint64_t va, uint8_t *b, uint32_t n, uint64_t at, const void *src, uint32_t len) {
    for (uint32_t i = 0; i < n; i++) if (va + i >= at && va + i < at + len) b[i] = ((const uint8_t *)src)[va + i - at];
    return 0;
}
static int rd(uint32_t pid, uint64_t va, uint8_t *b, uint32_t n) {
    uint64_t act = BASE + OBJ; uint32_t kind = 6u;
    assert(pid == 7u); step();
    if (read_fails) return -1;
    if (va >= PAGE && va + n <= PAGE + sizeof(G.page)) { memcpy(b, G.page + (va - PAGE), n); return 0; }
    assert(va >= BASE && va < BASE + 0x0e700000u);
    memset(b, 0, n);
    put(va, b, n, BASE + ENTRY, &G.entry, 8); put(va, b, n, BASE + HEAP, &G.heap, 8);
    put(va, b, n, BASE + OBJ, &G.objv, 8); put(va, b, n, BASE + OBJ - VR_OBJ_PSSR, &G.pssrv, 8);
    put(va, b, n, BASE + OBJ + VR_SIZES, G.s, 16); put(va, b, n, BASE + OBJ + VR_SCALES, G.sc, 8);
    if (G.objv) { put(va, b, n, BASE + OBJ - VR_OBJ_ACTIVE, &act, 8); put(va, b, n, BASE + OBJ - VR_OBJ_KIND, &kind, 4); }
    return 0;
}
static int wr(uint32_t pid, uint64_t va, const uint8_t *b, uint32_t n) {
    assert(pid == 7u);
    if (va != PAGE + VR_STUB_AT || n != VR_STUB_LEN) { wrong_writes++; return -1; }
    code_writes++; memcpy(G.page + (va - PAGE), b, n); return 0;
}
static uint64_t pg(uint32_t pid) { (void)pid; return T >= (unsigned long)page_at ? PAGE : 0u; }
static int sw(uint32_t pid, uint64_t va, uint64_t from, uint64_t to) {
    assert(pid == 7u && va == BASE + ENTRY);
    step();
    if (swap_dead || G.entry != from) return 0;
    if (to == PAGE + VR_STUB_AT) assert(mark == 1 && code_writes);      /* the mark and the code go first */
    G.entry = to; swaps++;
    if (heap_on_swap) { heap_on_swap = 0; heap_at = 0; images_at = 0; }
    return 1;
}
static unsigned long ms(void) { return T; }
static void nap(unsigned us) { T += us / 1000u; }
static int mk(uint32_t v) { if (mark_fails) return -1; mark = (int)v; marks++; return 0; }
static void lg(const char *l, const char *f, ...) {
    va_list a; size_t n = strlen(last); (void)l;
    va_start(a, f); vsnprintf(last + n, sizeof(last) - n, f, a); va_end(a); strcat(last, "\n");
}
static const struct vr_io IO = { rd, wr, pg, sw, ms, nap, mk, lg };
static struct vr R;
static void game(void) {
    uint8_t page[sizeof(G.page)];
    memcpy(page, G.page, sizeof(page));
    memset(&G, 0, sizeof(G)); memset(&R, 0, sizeof(R)); last[0] = 0; T = 1000u; lost_obj = 0;
    memset(G.page, 0x90, 337);
    if (kept) memcpy(G.page, page, sizeof(page));       /* the page outlives the game */
    page_at = fill_at = 0; obj_at = 1100; heap_at = 3000; images_at = 4000;
    mark = mark_fails = marks = swaps = code_writes = wrong_writes = read_fails = swap_dead = heap_on_swap = 0;
}
static void start(uint32_t pct, uint32_t m, int open) { mark = (int)m; vr_start(&IO, &R, 7u, BASE, VR_FN, EXEC, PEXEC, HEAP, pct, m, open); }
static void play(unsigned s) { for (T = T < 20000u ? 20000u : T; s--; T += 1000u) vr_tick(&IO, &R, EXEC, PEXEC, 1, T); }

static void all(void) {
    char at[40];
    static const uint32_t pct[4] = { 50, 52, 55, 58 }, H[4] = { 1080, 1116, 1188, 1260 };
    unsigned i;
    snprintf(at, sizeof(at), "upscaler at 0x%x", OBJ);
    for (i = 0; i <= 100; i++) {                            /* whole at 4K, even at half size, never above the game's own nor 1296p */
        uint32_t nn = vr_size(i), u = vr_share(nn); float f;
        memcpy(&f, &u, 4u);
        if (nn) assert((uint32_t)(3840.0f * f) == nn * 64u && (uint32_t)(2160.0f * f) == nn * 36u && nn < 40u && nn != 36u);
    }
    assert(vr_share(35) == 0x3f155785u && vr_share(31) == 0x3f044674u);     /* the bits ps5-mvfg uses */
    for (i = 0; i < 4; i++) {
        game(); start(pct[i], 0u, 0);
        assert(R.state == VR_IN && mark == 1 && G.entry == PAGE + VR_STUB_AT && swaps == 1 && code_writes == 1);
        play(3); assert(R.h == H[i] && R.state == VR_IN && mark == 1);
        play(70); assert(R.state == VR_PROVEN && mark == 0 && !wrong_writes && G.s[1] == H[i]);
    }
    puts(last);
    game(); start(0u, 0u, 0); play(100);                    /* only a look: nothing written, ever */
    assert(!R.state && !swaps && !code_writes && !marks && R.h == 1440u && strstr(last, "not made yet") && strstr(last, at));
    puts(last);
    game(); heap_at = 0; start(50u, 0u, 0); assert(R.state == VR_LATE && !swaps && !code_writes && !marks);
    game(); obj_at = images_at = 0; start(50u, 0u, 0); assert(R.state == VR_LATE && !swaps && !marks);     /* sizes there already */
    game(); heap_on_swap = 1; start(50u, 0u, 0);            /* the game was faster than the second look */
    assert(R.state == VR_LATE && G.entry == BASE + VR_FN && swaps == 2 && mark == 0);
    game(); page_at = 1400; fill_at = 1200; start(50u, 0u, 0); assert(R.state == VR_IN && T >= 1400u);     /* waits */
    game(); page_at = 9000; heap_at = 99999; start(50u, 0u, 0); assert(R.state == VR_NO_PLACE && !swaps && !marks && T <= 2600u);
    game(); G.page[0x9d0] = 1; heap_at = 99999; start(50u, 0u, 0); assert(R.state == VR_NO_PLACE && !code_writes && !swaps);
    game(); G.entry = 0x1234; start(50u, 0u, 0); assert(R.state == VR_FAILED && !code_writes && !swaps);
    game(); mark_fails = 1; start(50u, 0u, 0); assert(R.state == VR_FAILED && !swaps);
    game(); swap_dead = 1; start(50u, 0u, 0); assert(R.state == VR_FAILED && mark == 0 && G.entry == BASE + VR_FN);
    game(); read_fails = 1; start(50u, 0u, 0); assert(R.state && R.state != VR_IN && !swaps && !code_writes);
    game(); start(50u, 1u, 0); assert(R.state == VR_FELL && !swaps && mark == 1);          /* the last one closed early */
    game(); T = 9000; start(50u, 0u, 1); assert(R.state == VR_OPEN && !swaps && !code_writes); play(3); assert(R.h == 1440u && !marks);
    game(); start(50u, 0u, 0); play(20); start(50u, 1u, 1); assert(R.state == VR_IN); play(70); assert(R.state == VR_PROVEN && mark == 0);  /* ViceTuner again */
    game(); start(50u, 0u, 0); G.s[0] = 2560; G.s[1] = 1440; play(2);        /* images of another size: the game's own function again */
    assert(R.state == VR_WRONG && G.entry == BASE + VR_FN && mark == 0);
    /* the next games find the 18 bytes of the one before in the page, of the same size or another */
    for (i = 0; i < 4; i++) {
        game(); kept = 1; start(pct[i], 0u, 0); play(70);
        assert(R.state == VR_PROVEN && G.s[1] == H[i] && swaps == 1 && T >= 20000u);
        assert(!i || strstr(last, "18 bytes of an earlier game"));
    }
    game(); start(0u, 0u, 0); play(5); assert(!R.state && !swaps && !code_writes && G.s[1] == 1440u);
    game(); G.page[VR_STUB_AT + 6] ^= 1; heap_at = 99999; start(50u, 0u, 0); assert(R.state == VR_NO_PLACE && !code_writes);     /* not quite ours */
    kept = 0;
    /* only a look, and the page comes a little later: it waits for the answer, not for ever, and writes nothing */
    game(); page_at = 1200; start(0u, 0u, 0); assert(strstr(last, "with room") && T < 1300u && !swaps && !code_writes);
    game(); page_at = 9000; heap_at = 99999; start(0u, 0u, 0); assert(strstr(last, "not there yet") && T <= 1510u && !swaps);
    /* ViceTuner again in a game that draws at 1188p, after 1260p or Original was chosen for the next one: nothing is touched */
    for (i = 0; i < 2; i++) {
        game(); start(55u, 0u, 0); play(5); start(i ? 0u : 58u, 0u, 1); play(70);
        assert(R.state == VR_PROVEN && R.h == 1188u && G.entry == PAGE + VR_STUB_AT && swaps == 1);
    }
    /* a second attempt at the same game, its mark on the disk */
    game(); start(55u, 0u, 0); start(55u, (uint32_t)mark, 0); assert(R.state == VR_IN && mark == 1); play(70); assert(R.state == VR_PROVEN && !mark);
    /* the upscaler's object is not where it was expected: a minute of play is a minute of play */
    game(); lost_obj = 1; start(55u, 0u, 0); play(30); assert(R.state == VR_IN && mark == 1 && !R.h); play(50); assert(R.state == VR_PROVEN && !mark);
    {   /* a crash when the world first appears looks like a close from a menu: the mark stays, and the next game is as shipped */
        struct fg_guard k = { 0 };
        game(); start(55u, 0u, 0);
        for (i = 0; i < 40; i++) fg_end_see(&k, 500u, 0, 100u + i * 15u);
        assert(fg_end_closed(&k, 400u) && !vr_closed(&R) && mark == 1);
        play(4); assert(!vr_closed(&R)); play(12); assert(vr_closed(&R));     /* closed after some play: no fall */
        game(); start(55u, 1u, 0); assert(R.state == VR_FELL && !swaps && !vr_closed(&R));
    }

    game(); vr_start(&IO, &R, 7u, BASE, 0x62eadc0u, EXEC, PEXEC, HEAP, 50u, 0u, 0); assert(!R.state && !swaps && !last[0]);    /* another version */

    /* our copies of vectors and depth take each of these sizes, and in no more memory */
    for (i = 0; i < 4; i++) {
        static struct fg_copy_kit k;
        uint32_t w = H[i] * 16u / 9u, h = H[i], td[16] = { 0 };
        td[0] = 0x1000; td[1] = 0x01d00000u | ((w - 1u) << 30); td[2] = ((w - 1u) >> 2) | ((h - 1u) << 14); td[3] = 0x91b0022cu;
        td[8] = 0x9000; td[9] = 0x01600000u | ((w - 1u) << 30); td[10] = td[2]; td[11] = 0x91b00204u;
        assert(fg_copy_build(&k, td, 0x10000000ull, 0x1107600000ull, 1u) == 1 && k.pm4[0][17] == (w + 7u) / 8u && k.pm4[0][18] == (h + 7u) / 8u);
    }
}
int main(void) {
    all();
    OBJ = VR_OBJ; kept = 0; memset(&G, 0, sizeof(G)); all();
    puts("test_render: ok");
    return 0;
}
