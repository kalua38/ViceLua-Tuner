/* vt_view.h against a pretend game, and its piece of code for real: cc -arch x86_64 -Isrc/vt -Isrc/core src/tests/test_view.c -lm && ./a.out */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "vt_view.h"
#define B    0x58a08000ull
#define PAGE 0x880004000ull
#define OBJ  0x1003aa8cc0ull
#define TAB  (B + 0x09f0d3e0ull)
#define CP   (B + VW_COPY)
static uint64_t word, objw[2], tabw[VW_COPY_LEN / 8u], copy[VW_COPY_LEN / 8u]; static int data_bad, copy_bad, sees, half;
#define entry (tabw[2 + 14])
#define IN_IT (objw[0] == CP + VW_COPY_TAB)
static struct vw v;
static uint64_t own_;
static uint64_t runs(void) { return IN_IT ? copy[4 + 14] : objw[0] == TAB ? tabw[2 + 14] : 0u; }
static float cur, out, ups; static uint8_t page[0x4000];
static int obj_rw, word_rw, marks[3], mark, mark_bad, reads, entry_bad, frozen, deaf, code_bad, page_no, flushed;
static unsigned long T; static char all[20000];
static uint32_t lines;
static void piece_runs(void) {          /* what the game does in every frame, with what is in the entry */
    out = cur;
    assert(tabw[2 + 14] == own_);        /* the game's own table is never touched */
    if (runs() == PAGE + VW_AT) { float k; memcpy(&k, page + VW_AT + VW_D_K, 4); assert(vw_ours(page + VW_AT, B) == 2); if (!deaf) out = fminf(130.0f, cur * k); }
    else assert(objw[0] != TAB || runs() == own_);
    ups = out * 0.98f * 3.14159265f / 180.0f;
}
static int rd(uint32_t p, uint64_t va, uint8_t *b, uint32_t n) {
    assert(p == 7u && !xom_range_is_forbidden(va, n) && flushed && (mark || v.looked || va >= PAGE));        /* nothing of the game is read before the mark is on the disk and the line in the log; once the look of this game is over, without a mark */
    reads++;
    memset(b, 0, n);
    if (va == B + VW_WORD && n == 8u) memcpy(b, &word, 8);
    else if (va == OBJ && n == 8u) { assert(obj_rw); memcpy(b, objw, 8); }
    else if (va >= CP && va + n <= CP + VW_COPY_LEN) memcpy(b, (uint8_t *)copy + (va - CP), n);
    else if (va >= TAB - 16u && va + n <= TAB - 16u + sizeof(tabw)) memcpy(b, (uint8_t *)tabw + (va - TAB + 16u), n);
    else if (va == OBJ + 0x70 && n == 4u) { assert(obj_rw); memcpy(b, &cur, 4); }
    else if (va == OBJ + 0x1d0 && n == 4u) { assert(obj_rw); memcpy(b, &out, 4); }
    else if (va == B + 0x0b32fa30u && n == 4u) memcpy(b, &ups, 4);
    else if (va >= PAGE + VW_AT && va + n <= PAGE + VW_AT + VW_LEN) memcpy(b, page + (va - PAGE), n);
    else { printf("read of 0x%llx\n", (unsigned long long)va); assert(0); }
    return 0;
}
static int wr(uint32_t p, uint64_t va, const uint8_t *b, uint32_t n) {
    assert(p == 7u && va >= PAGE + VW_AT && va + n <= PAGE + VW_AT + VW_LEN && (n == VW_LEN || (n == 4u && va == PAGE + VW_AT + VW_D_K)));
    assert(n != VW_LEN || (!IN_IT && mark == 2));     /* the whole piece only while nobody can be in it */
    if (code_bad) return -1;
    memcpy(page + (va - PAGE), b, n); return 0;
}
static int rw(uint32_t p, uint64_t va, uint32_t n) { (void)n; assert(p == 7u && (mark || v.looked)); return va == OBJ ? obj_rw : va == CP ? 1 : va == B + VW_WORD ? word_rw : va == B + 0x0b32fa30u; }
static int table(uint32_t p, uint64_t va, uint64_t *v) { assert(p == 7u && va >= TAB && va < TAB - 16u + sizeof(tabw) && mark); reads++; *v = tabw[(va - TAB + 16u) / 8u]; return 0; }
static uint64_t pg(uint32_t p) { (void)p; return page_no ? 0u : PAGE; }
static int dat(uint32_t p, uint64_t va, const uint8_t *b, uint32_t n) {
    uint64_t q; memcpy(&q, b, 8);
    assert(p == 7u && !xom_range_is_forbidden(va, n) && obj_rw);
    if (va == CP && n == VW_COPY_LEN) { assert(!IN_IT && mark == 2); if (copy_bad) return -1; memcpy(copy, b, n); return 0; }
    assert(va == OBJ && n == 8u && word == OBJ && (q == TAB || (q == CP + VW_COPY_TAB && copy[4 + 14] == PAGE + VW_AT && vw_ours(page + VW_AT, B) == 2 && copy[1] == TAB && !memcmp(copy + 2, tabw, 16 + 14 * 8) && !memcmp(copy + 4 + 15, tabw + 2 + 15, sizeof(copy) - 19 * 8))));
    if (data_bad) return -1;
    objw[0] = q; return half ? -1 : 0;          /* half: it landed, and says it did not */
}
static void see(uint32_t p, uint64_t va, const char *w) { assert(p == 7u && w && mark && (va == TAB + 0x70 || va == B + 0x0a2a8638u)); sees++; }
static int elsewhere; static int same(uint32_t p, uint64_t va, uint64_t q) { uint64_t is; assert(p == 7u && (va == OBJ || va == CP)); is = va == OBJ ? objw[0] : copy[0]; return !elsewhere && is == q; }
static int mk(uint32_t v) { if (mark_bad && v) return -1; mark = (int)v; marks[v]++; return 0; }
static void fl(void) { flushed = 1; }
static void lg(const char *l, const char *f, ...) { va_list a; size_t n = strlen(all); (void)l; va_start(a, f); lines++; if (n < sizeof(all) - 1100) { vsnprintf(all + n, 1000, f, a); assert(strlen(all + n) < 480); strcat(all, "\n"); } va_end(a); }
static const struct vw_io io = { rd, wr, rw, table, pg, dat, see, same, mk, fl, lg };
static void fresh(int left) { memset(&v, 0, sizeof(v)); word = OBJ; objw[0] = TAB; for (unsigned i = 0; i < VW_COPY_LEN / 8u; i++) tabw[i] = i < 2 || i > 40 ? (i % 3 ? 0 : 0x1122334455667788ull) : B + 0x1000000u + i * 64u; own_ = entry = B + VW_FN; memset(copy, 0, sizeof(copy)); elsewhere = data_bad = copy_bad = sees = half = 0; cur = 50.0f; obj_rw = word_rw = 1; mark = left; memset(marks, 0, sizeof(marks)); reads = 0; mark_bad = entry_bad = frozen = deaf = code_bad = page_no = flushed = 0;
    memset(page, 0, sizeof(page)); all[0] = 0; lines = 0; vw_start(&io, &v, 7u, B, VW_PROFILE_FN, (uint32_t)left, 1, 0); }
static void run(unsigned ms, uint32_t pct, uint32_t look, int turn, int play) {
    for (unsigned i = 0; i < ms; i += 50) { T += 50; if (!frozen) cur = 50.0f + 8.0f * sinf((float)T / 900.0f); piece_runs(); vw_tick(&io, &v, pct, look, turn, play, T); }
}
/* ---- the piece itself ---- */
#if defined(__x86_64__)
static int called; static uint8_t dir[0x200]; static uint64_t *named; static uint64_t real_word;
__attribute__((noinline)) static uint64_t game_fn(void *self, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    float a; assert(((uintptr_t)__builtin_frame_address(0) & 15u) == 0u);
    called++; memcpy(&a, (uint8_t *)self + 0x70, 4); memcpy((uint8_t *)self + 0x1d0, &a, 4);
    return b + 2 * c + 3 * d + 5 * e + 7 * f + 11 * g + 13 * h;
}
#endif
static void piece(void) {
#if defined(__x86_64__)
    static const float in[] = { 50.0f, 1.0f, 0.5f, 130.0f, 129.0f, 200.0f, -3.0f, 0.0f, NAN, INFINITY };
    uint8_t *x = mmap(NULL, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    uint64_t fn = (uint64_t)(uintptr_t)game_fn, wd = (uint64_t)(uintptr_t)&real_word;
    named = &real_word;
    for (uint32_t pct = 80u; pct <= 140u; pct += 10u) {
        assert(mprotect(x, 0x4000, PROT_READ | PROT_WRITE) == 0);
        vw_piece(x + VW_AT, B, pct); memcpy(x + VW_AT + VW_D_FN, &fn, 8); memcpy(x + VW_AT + VW_D_WORD, &wd, 8);
        assert(mprotect(x, 0x4000, PROT_READ | PROT_EXEC) == 0);         /* as on the console: the piece writes nothing in its page */
        for (int other = 0; other < 2; other++) for (unsigned i = 0; i < sizeof(in) / sizeof(in[0]); i++) for (int twice = 0; twice < 2; twice++) {
            float o, w = in[i]; uint64_t r;
            *named = other ? 1u : (uint64_t)(uintptr_t)dir;
            memcpy(dir + 0x70, &in[i], 4);
            r = ((uint64_t (*)(void *, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))(uintptr_t)(x + VW_AT))(dir, 1, 2, 3, 4, 5, 6, 7);
            assert(r == 1 + 4 + 9 + 20 + 35 + 66 + 91);
            memcpy(&o, dir + 0x1d0, 4);
            if (!other && w >= 1.0f && w <= 130.0f) w = fminf(130.0f, w * ((float)pct / 100.0f));
            assert(memcmp(&o, &w, 4) == 0 || fabsf(o - w) < 1e-4f);       /* also at the second call: it does not build on itself */
        }
    }
    assert(called == 7 * 2 * 10 * 2);
    puts("view: the piece ran");
#else
    puts("view: the piece was NOT run (not x86-64)");
#endif
}
int main(void) {
    piece();
    fresh(0); run(120000, 100, 0, 1, 1); assert(!reads && !lines && !marks[1] && !v.state);                      /* off: nothing at all */
    fresh(0); run(120000, 110, 1, 0, 1); assert(!reads && !marks[1] && v.state == VW_WAIT);                      /* not its turn */
    run(5000, 110, 1, 1, 0); assert(!reads);                                                                     /* a menu */
    fresh(0); run(19000, 100, 1, 1, 1); assert(!reads && !marks[1]);
    run(60000, 100, 1, 1, 1); assert(v.state == VW_PASSED && !IN_IT && marks[1] == 1 && !marks[2] && !mark && reads <= 250 && v.moved > 3 && strstr(all, "is where it was expected: "));
    printf("view: the look alone: %d reads, %u lines\n%s", reads, lines, all);
    { int r = reads; run(600000, 100, 1, 1, 1); assert(reads == r); }                                            /* once in a game */
    run(3000, 120, 0, 1, 1); assert(v.state == VW_IN && v.pct == 120 && mark == 2 && vw_trying(&v)); run(5000, 120, 0, 1, 1); assert(v.state == VW_SEEN && fabsf(out / cur - 1.2f) < 1e-3f);
    run(60000, 120, 0, 1, 1); assert(!mark && !vw_trying(&v)); { int r = reads; run(600000, 120, 0, 1, 1); assert(reads - r <= 4 * 121); }
    run(8000, 130, 0, 1, 1); assert(v.state == VW_SEEN && v.pct == 130 && fabsf(out / cur - 1.3f) < 1e-3f && mark == 2); run(60000, 130, 0, 1, 1); assert(!mark);
    run(1000, 100, 0, 1, 1); assert(v.state == VW_PASSED && !v.pct && !IN_IT); run(100, 100, 0, 1, 1); assert(out == cur);
    run(8000, 90, 0, 1, 1); assert(v.state == VW_SEEN && fabsf(out / cur - 0.9f) < 1e-3f);
    { struct vw w = v; (void)w; memset(&v, 0, sizeof(v)); flushed = 0; mark = 0; vw_start(&io, &v, 7u, B, VW_PROFILE_FN, 0u, 1, 1);         /* ViceTuner again, in the same game */
      run(50000, 110, 0, 1, 1); assert(v.state == VW_SEEN && v.pct == 110 && fabsf(out / cur - 1.1f) < 1e-3f && IN_IT); run(1000, 100, 0, 1, 1); assert(!IN_IT); }
    /* a no, whatever is not as it should be: and nothing written */
#define NO(set, w) do { fresh(0); set; run(100000, 120, 0, 1, 1); if (v.state != VW_NOT || v.why != (w)) { printf("%s: state %u why %u\n%s", #set, v.state, v.why, all); abort(); } \
        assert(!IN_IT); assert(!mark); { int r = reads; run(100000, 120, 0, 1, 1); assert(reads == r); } } while (0)
    {
      NO(word = 0x800000000ull, VW_W_OBJECT); NO(word = 0x7ffffff00ull, VW_W_OBJECT); NO(word = 0x3e4ccccd3f800000ull, VW_W_OBJECT); NO(word = OBJ + 4, VW_W_OBJECT); NO(obj_rw = 0, VW_W_OBJECT);
      NO(word_rw = 0, VW_W_WORD); NO(objw[0] = 0x800000000ull, VW_W_TABLE); NO(objw[0] = B + 0x1000, VW_W_TABLE); NO(objw[0] = TAB + 1, VW_W_TABLE);
      NO((page[VW_AT + 5] = 1), VW_W_ROOM); NO(page_no = 1, VW_W_ROOM); NO(data_bad = 1, VW_W_WRITE); NO(code_bad = 1, VW_W_WRITE); NO(deaf = 1, VW_W_NO_EFFECT); }
    fresh(0); mark_bad = 1; run(100000, 120, 0, 1, 1); assert(v.state == VW_NOT && !reads);
    fresh(0); word = 0; run(100000, 120, 0, 1, 1); assert(v.state == VW_NOT && v.why == VW_W_ANGLES && reads <= 170);              /* the object never comes */
    { fresh(0); vw_piece(page + VW_AT, B + 0x4000, 120); run(40000, 120, 0, 1, 1); assert(v.state == VW_SEEN); }                    /* an earlier game's piece in the page */
    fresh(1); run(100000, 120, 1, 1, 1); assert(!reads && v.state == VW_FELL && mark == 1);                                         /* after a fall: only when he chooses again */
    mark = 0; vw_again(&v); run(40000, 110, 0, 1, 1); assert(v.state == VW_SEEN);
    /* the object goes away and comes back with the piece in: nothing of it is followed */
    fresh(0); run(33000, 120, 0, 1, 1); word = 0x800000000ull; v.state = VW_IN; run(20000, 120, 0, 1, 1); assert(v.state == VW_NOT && !v.pct); word = OBJ; piece_runs(); assert(out == cur);
    fresh(0); vw_start(&io, &v, 7u, B, 0x1234u, 0u, 1, 0); run(100000, 120, 1, 1, 1); assert(!reads && !v.state);                      /* another version of the game */
    /* ours stayed in the game when ViceTuner ended, and he wants the game's own: also while it still waits, and after a fall */
#define LEFT(m) do { fresh(0); run(37000, 120, 0, 1, 1); assert(v.state == VW_SEEN); memset(&v, 0, sizeof(v)); flushed = 0; mark = (m); vw_start(&io, &v, 7u, B, VW_PROFILE_FN, (m), 1, 1); reads = 0; } while (0)
    LEFT(0u); run(3000, 120, 0, 1, 1); assert(v.state == VW_WAIT); run(40000, 100, 0, 1, 1); assert(!IN_IT && !v.pct && v.state == VW_PASSED && !mark);
    { int r = reads; run(100000, 100, 0, 1, 1); assert(reads == r); }
    LEFT(2u); run(60000, 120, 0, 1, 1); assert(!reads && v.state == VW_FELL && IN_IT); mark = 0; vw_again(&v); run(40000, 100, 0, 1, 1); assert(!IN_IT && !v.pct && !mark);
    LEFT(0u); frozen = 0; deaf = 1; run(80000, 120, 0, 1, 1); assert(v.state == VW_NOT && !IN_IT && !v.pct && !mark);      /* what was found does not behave: it goes out too */
    /* a table that does not end in our place, one that is too short, a function that is another one, a place that is not empty */
    NO({ for (unsigned i = 2; i < VW_COPY_LEN / 8u; i++) if (i != 16) tabw[i] = B + 0x2000000u; }, VW_W_TABLE); NO(tabw[2 + 5] = B + 0x0a100000u, VW_W_TABLE); NO(tabw[2 + 5] = 0x800, VW_W_TABLE); NO((own_ = entry = B + VW_FN + 16), VW_W_ENTRY); NO(copy[3] = 5, VW_W_ROOM);
    NO(copy_bad = 1, VW_W_WRITE); { fresh(0); half = 1; run(60000, 120, 0, 1, 1); assert(v.state == VW_SEEN && IN_IT); }       /* landed, though it says it did not: what is read back counts */
    /* the page of the entry is looked at only when the look was asked for */
    fresh(0); run(60000, 120, 0, 1, 1); assert(!sees); fresh(0); run(60000, 100, 1, 1, 1); assert(sees == 2 && !IN_IT && v.state == VW_PASSED);
    /* the game makes the object anew: ours goes in again, without a new trial, and not for ever */
    fresh(0); run(120000, 120, 0, 1, 1); assert(v.state == VW_SEEN && !mark); objw[0] = TAB; run(6000, 120, 0, 0, 1); assert(!IN_IT && !mark);      /* not its turn */
    run(6000, 120, 0, 1, 1); assert(IN_IT && v.puts == 1 && mark == 2); run(62000, 120, 0, 1, 1); assert(!mark);      /* with its mark, as the first time */
    word = 0; run(20000, 120, 0, 1, 1); assert(v.state == VW_SEEN); word = OBJ; objw[0] = TAB; run(6000, 120, 0, 1, 1); assert(IN_IT);
    for (int i = 0; i < 40; i++) { objw[0] = TAB; run(6000, 120, 0, 1, 1); } assert(v.puts == VW_AGAIN_MOST && !IN_IT && v.state == VW_NOT && !v.pct && !mark && strstr(all, "too often"));
    fresh(0); run(37000, 120, 0, 1, 1); word = 0x800000000ull; run(20000, 100, 0, 1, 1); assert(v.state == VW_PASSED && !v.pct); word = OBJ; run(100, 100, 0, 1, 1); assert(fabsf(out - cur) < 1e-3f);      /* no way to the object: the factor is 1 */
    run(8000, 120, 0, 1, 1); assert(v.state == VW_SEEN && fabsf(out / cur - 1.2f) < 1e-3f);
    /* somebody writes into our copy: the object has the game's table again at the next look, and before it is used by a new ViceTuner */
    fresh(0); run(120000, 120, 0, 1, 1); assert(IN_IT && !mark); copy[4 + 30] ^= 1u; run(6000, 120, 0, 1, 1); assert(!IN_IT && v.state == VW_NOT && v.why == VW_W_TABLE && !v.pct);
    LEFT(0u); copy[4 + 30] ^= 1u; run(40000, 120, 0, 1, 1); assert(!IN_IT && v.state == VW_NOT && !v.pct && !mark);
    /* a write that would go into another page is not made; */
    NO(elsewhere = 1, VW_W_WRITE); assert(copy[0] == 0);
    fresh(0); run(37000, 120, 0, 1, 1); elsewhere = 1; run(1000, 100, 0, 1, 1); assert(IN_IT && v.why == VW_W_BACK && out == cur);
    fresh(0); run(40000, 100, 1, 1, 1); assert(strstr(all, "0 of 2560 bytes are not 0"));
    /* menus are not play; and a look that nobody wants any more ends */
    fresh(0); run(37000, 120, 0, 1, 1); assert(v.state == VW_SEEN && mark == 2); run(300000, 120, 0, 1, 0); run(5000, 120, 0, 1, 1); assert(mark == 2); run(60000, 120, 0, 1, 1); assert(!mark);
    fresh(0); run(22000, 100, 1, 1, 1); assert(v.state == VW_LOOK && mark == 1); { int r = reads; run(60000, 100, 0, 1, 1); assert(reads == r && !mark && !v.state); }
    /* it cannot be taken out: said so, and not called the game's own */
    fresh(0); run(37000, 120, 0, 1, 1); data_bad = 1; run(1000, 100, 0, 1, 1); assert(v.state == VW_NOT && v.why == VW_W_BACK && out == cur && !strstr(all, "The game's view is its own"));
    fresh(0); run(37000, 120, 0, 1, 1); data_bad = 1; word_rw = 0; v.state = VW_IN; run(1000, 120, 0, 1, 1); run(100, 120, 0, 1, 1); assert(v.state == VW_NOT && !v.pct && out == cur);
    /* the table of 28-12-2026: 7 functions of the game, then something else, entry 14 is the camera's. The look alone says whether it can be copied, and then it goes in */
#define FULL(x) for (unsigned i_ = 2; i_ < VW_COPY_LEN / 8u; i_++) if (i_ != 16u) tabw[i_] = (x)
#define T0 fresh(0); tabw[0] = tabw[1] = 0; FULL(B + 0x2000000u + i_ * 16u)
#define HEAD(e) (tabw[2 + (e)] = tabw[3 + (e)] = 0)
#define GOES(n, how) do { char w_[60]; run(60000, 100, 1, 1, 1); snprintf(w_, sizeof(w_), "can be copied: %u entries", (unsigned)(n)); \
        if (v.state != VW_PASSED || !strstr(all, w_) || !strstr(all, how)) { puts(all); abort(); } run(9000, 110, 0, 1, 1); assert(v.state == VW_SEEN && IN_IT && !memcmp(copy + 4, tabw + 2, 14 * 8) && !memcmp(copy + 19, tabw + 17, sizeof(copy) - 19 * 8)); } while (0)
#define STAYS(what) do { run(60000, 100, 1, 1, 1); if (v.state != VW_NOT || v.why != VW_W_TABLE || !strstr(all, what)) { puts(all); abort(); } assert(!mark && !copy[0] && !page[VW_AT] && strstr(all, "from entry 0:")); \
        run(9000, 110, 0, 1, 1); assert(!IN_IT && !copy[0]); } while (0)
    T0; tabw[2 + 7] = 0x80a123450ull; HEAD(23); GOES(23, "head of the next"); assert(strstr(all, " lib:80a123450 ") && strstr(all, " | behind it: 0 0 "));
    puts(strstr(all, "view: in front"));
    T0; tabw[2 + 7] = 0; HEAD(23); STAYS("its end was not found");                                    /* a 0 among them: one head may be two unused ones */
    T0; tabw[2 + 7] = 0; HEAD(23); HEAD(40); GOES(23, "head of the next");
    T0; tabw[2 + 20] = 0; HEAD(23); STAYS("its end was not found");
    T0; tabw[2 + 22] = 0; HEAD(23); STAYS("its end was not found");
    T0; tabw[2 + 7] = 0; HEAD(23); tabw[2 + 60] = B + 0x0a100000u; GOES(23, "cannot be an entry");      /* it is over there at the latest */
    T0; tabw[1] = B + 0x0a100000u; tabw[2 + 7] = 0; tabw[2 + 23] = 0; tabw[2 + 24] = B + 0x0a100040u; GOES(23, "cannot be an entry");      /* a game with types */
    T0; tabw[1] = B + 0x0a100000u; HEAD(23); STAYS("its end was not found");                           /*   where 0 0 is no head */
    T0; tabw[2 + 25] = (uint64_t)-0x20; GOES(25, "cannot be an entry");                                 /* the second table of the same class */
    T0; tabw[2 + 91] = B + 0x0a100000u; GOES(91, "cannot be an entry"); T0; HEAD(VW_COPY_N - 2u); STAYS("its end was not found");
    T0; tabw[2 + 7] = 0x80a123450ull; STAYS("its end was not found"); assert(strstr(all, "from entry 0:"));
    T0; HEAD(30); GOES(30, "head of the next"); T0; HEAD(30); HEAD(200); tabw[2 + 150] = 0; GOES(30, "head of the next"); assert(copy[4 + 299] == tabw[2 + 299]);      /* a pair of unused ones taken for its end: the copy goes on all the same */
    T0; tabw[2 + 3] = 0x1122334455667788ull; HEAD(23); STAYS("entry 3 is 0x1122334455667788");
    fresh(0); copy[3] = 5; run(60000, 100, 1, 1, 1); assert(v.state == VW_NOT && v.why == VW_W_ROOM && !mark);      /* state 3 means ready: also our places */
    fresh(0); page[VW_AT + 5] = 1; run(60000, 100, 1, 1, 1); assert(v.state == VW_NOT && v.why == VW_W_ROOM);
    fresh(0); elsewhere = 1; run(60000, 100, 1, 1, 1); assert(v.state == VW_NOT && v.why == VW_W_WRITE);
    puts("view: ok"); return 0;
}
