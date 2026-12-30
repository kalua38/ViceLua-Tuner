/* vt_remake.h against a pretend game: cc -Isrc/vt src/tests/test_remake.c && ./a.out */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include "vt_remake.h"
#define B 0x3dc68000ull
#define M 0x1003aa8cc0ull
#define RE 0x0e2da3c0u
#define UP 0x0e2a080cu
#define HEAP 0x0e2ee5a0u
static uint8_t m[0x2300], re[2], up; static uint64_t heap;
static unsigned long T, wrote_at;
static int rw = 1, marks, mark, mark_bad, applies, apply_bad, taken, writes, never, slow, dead, flushed, never_applies;
static char all[20000];
static int rd(uint32_t p, uint64_t va, uint8_t *b, uint32_t n) {
    assert(p == 7u);
    if (dead) return -1;
    if (va >= M && va + n <= M + sizeof(m)) { memcpy(b, m + (va - M), n); return 0; }
    if (va == B + RE && n == 2u) memcpy(b, re, 2); else if (va == B + UP && n == 1u) *b = up;
    else if (va == B + HEAP && n == 8u) memcpy(b, &heap, 8); else assert(0);
    return 0;
}
static int wr(uint32_t p, uint64_t va, const uint8_t *b, uint32_t n) {
    assert(p == 7u && va == B + RE && n == 1u && *b == 1u && !re[0] && !re[1] && up == 1u && mark == 1 && flushed && taken);
    writes++; re[0] = 1u; wrote_at = T; return -1;                       /* landed, and says it did not */
}
static int map(uint32_t p, uint64_t va, uint32_t n) { (void)p; (void)va; (void)n; return rw; }
static int mk(uint32_t v) { marks++; if (mark_bad) return -1; mark = (int)v; return 0; }
static int ap(void) { applies++; assert(mark == 1); if (apply_bad) return 0; if (!never_applies) taken = 1; return 1; }
static int tk(void) { return taken; }
static void fl(void) { flushed++; }
static void lg(const char *l, const char *f, ...) { va_list a; size_t n = strlen(all); va_start(a, f); n += (size_t)snprintf(all + n, sizeof(all) - n, "%s ", l); vsnprintf(all + n, sizeof(all) - n, f, a); va_end(a); strcat(all, "\n"); }
static const struct rm_io io = { rd, wr, map, mk, ap, tk, fl, lg };
static struct rm r;
static void fresh(uint32_t mode, int wants, int is_fresh) {
    uint32_t two = 2u, eight = 8u;
    memset(m, 0, sizeof(m)); memcpy(m + RM_LOADED, &two, 4); memcpy(m + RM_LOADED + 4, &eight, 4);
    re[0] = re[1] = 0; up = 1; heap = 11648; T = 1000; all[0] = 0; rw = 1;
    marks = mark_bad = applies = apply_bad = taken = writes = never = slow = dead = flushed = never_applies = 0;
    rm_start(&r, &io, 7u, B, RE, UP, HEAP, mode, (uint32_t)mark, wants, is_fresh, T);
}
static void run(unsigned long ms, int could) {
    for (unsigned long e = T + ms; T < e; T += 50) {
        if (writes && !never && (re[0] || re[1])) {
            unsigned long d = T - wrote_at;
            re[1] = d >= 200 && d < 1200; if (d >= 1200) re[0] = 0;
        }
        rm_tick(&io, &r, M, could, T);
    }
}
int main(void) {
    mark = 0; fresh(0, 1, 1); run(5000, 1); assert(!r.state && !marks && !all[0] && !rm_hold(&r));          /* off: nothing at all */
    fresh(1, 1, 1); assert(mark == 1 && !rm_hold(&r)); run(70000, 1); assert(!writes && !applies && !mark && r.state == RM_PROVEN && strstr(all, "graphics heap made"));
    fresh(2, 1, 1); assert(rm_hold(&r)); run(3000, 0); assert(!applies && rm_hold(&r));                     /* waits for 180 frames */
    run(4000, 1); assert(writes == 1 && applies == 1 && r.state == RM_DONE && !rm_hold(&r) && mark == 1 && strstr(all, "made its images again"));
    run(70000, 1); assert(!mark && r.state == RM_PROVEN && writes == 1);
    fresh(2, 1, 1); m[RM_C2 + 0x100] = 1; run(10000, 1); assert(!writes && !applies && r.state == RM_NOT && !rm_hold(&r));     /* an old pending copy */
    run(70000, 1); mark = 0;
    fresh(2, 1, 1); m[RM_C2 + 0x1c] = 1; m[RM_C2 + 0x624] = 1; run(5000, 1); assert(writes == 1); mark = 0;  /* those two may differ */
    fresh(2, 1, 1); re[1] = 1; run(10000, 1); assert(!writes && !applies); mark = 0;                        /* the game is at it by itself */
    fresh(2, 1, 1); up = 0; run(10000, 1); assert(!writes && !applies); mark = 0;
    fresh(2, 1, 1); m[RM_FLAGS + 3] = 1; run(10000, 1); assert(!writes && !applies); mark = 0;
    fresh(2, 1, 1); rw = 0; run(10000, 1); assert(!writes && !applies && !rm_hold(&r)); mark = 0;
    fresh(2, 1, 1); dead = 1; run(10000, 1); assert(!writes && !rm_hold(&r)); mark = 0;
    fresh(2, 1, 1); apply_bad = 1; run(3000, 1); assert(!writes && r.state == RM_NOT); mark = 0;
    fresh(2, 1, 1); never_applies = 1; run(6000, 1); assert(applies == 1 && !writes && r.state == RM_NOT); mark = 0;
    fresh(2, 1, 1); never = 1; run(20000, 1); assert(writes == 1 && r.state == RM_STUCK && rm_hold(&r));     /* frame generation stays out, */
    run(90000, 1); assert(mark == 1);                                                                       /*   the mark stays, */
    fresh(2, 1, 1); assert(!r.state); run(5000, 1); assert(!writes && !applies && !rm_hold(&r));             /*   and the next game is left alone */
    mark = 0; mark_bad = 0; fresh(2, 1, 0); assert(!r.state && !mark);                                      /* came later than the game */
    fresh(2, 0, 1); assert(r.state == RM_LOOK && !rm_hold(&r));                                             /* nothing lowered: only looks */
    puts("remake: ok"); return 0;
}
