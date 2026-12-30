/* Host self-check for vt_vigkeys.h against a pretend game: cc -Wall -Wextra -Werror -Wno-unused-function -O1 -fsanitize=address,undefined -I../vt test_vigkeys.c && ./a.out && ./a.out night
 * The pretend game draws 704..706 from its keys, wherever they are, and says no to every write that is not a 706 of a key. */
#include <assert.h>
#include <stdlib.h>
#include <time.h>
#include "vt_vigmod.h"
#include "vt_vigkeys.h"

#define BASE   0x58a08000ull
#define H1     0x1000000000ull
#define H1N    (160ull << 20)
#define H2     0x104c900000ull
#define H2N    (48ull << 20)
#define TABLE  (H1 + (80ull << 20))
#define DLO    (BASE + VM_RVA_DATA)
#define DN     ((uint64_t)VM_RVA_BSS_END - VM_RVA_DATA)
#define PLACE  (H2 + (17ull << 20) + 0x1230u)
static const uint32_t NAME3[3] = { 0x0ca6e525u, 0x71dff9d7u, VK_NAME };
static uint8_t *A, *B, *D;
static uint64_t permit[64], live[3], hole;      /* live: where the game reads 706 of each key */
static uint64_t night2, copy;                   /* 706 of a second night key, hour 2 to 3; three values that follow the screen */
static int npermit, layer = 1, fail_w, no_file;
static uint32_t writes, reads;
static uint64_t rbytes, T;
static float hour;                              /* 0..2: from key to key */
static char said[1 << 16];
static const char *SAV = "./t_llaves.sav", *BIN = "./t_llaves.bin";
static struct vm M;
static struct vk K;

static uint8_t *at(uint64_t va, uint64_t n) {
    if (va >= H1 && va + n <= H1 + H1N) return A + (va - H1);
    if (va >= H2 && va + n <= H2 + H2N) return B + (va - H2);
    if (va >= DLO && va + n <= DLO + DN) return D + (va - DLO);
    return NULL;
}
static int rd(void *c, uint64_t va, void *o, uint32_t n) {
    (void)c; reads++; rbytes += n;
    assert(n <= VM_CHUNK && at(va, n) && "reads what is not mapped");
    if (hole && va < hole + 0x4000u && va + n > hole) return -1;
    memcpy(o, at(va, n), n);
    return 0;
}
static int wr(void *c, uint64_t va, const void *in, uint32_t n) {
    int ok = 0;
    (void)c;
    for (int i = 0; i < npermit; i++) ok |= permit[i] == va;
    assert(ok && n == 4u && "writes where it must not");
    assert((vm_u32(in) != VK_ONE || access(SAV, F_OK) == 0) && "nothing before the originals are on disk");
    writes++;
    if (fail_w) return -1;
    memcpy(at(va, n), in, n);
    return 0;
}
static int rg(void *c, uint64_t va, uint64_t *lo, uint64_t *hi) {
    (void)c;
    if (va >= H1 && va < H1 + H1N) { *lo = H1; *hi = H1 + H1N; return 3; }
    if (va >= H2 && va < H2 + H2N) { *lo = H2; *hi = H2 + H2N; return 3; }
    if (va >= DLO && va < DLO + DN) { *lo = DLO; *hi = DLO + DN; return 3; }
    return -1;
}
static void lg(void *c, const char *l, const char *t) { size_t n = strlen(said); (void)c; if (n + 500u < sizeof(said)) snprintf(said + n, sizeof(said) - n, "%s %s\n", l, t); }
static struct vm_io io = { rd, wr, rg, NULL, lg, NULL, NULL };
static int has(const char *t) { return strstr(said, t) != NULL; }
static uint32_t seed = 7u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void f32(uint64_t va, float v) { memcpy(at(va, 4u), &v, 4u); }
static void u32(uint64_t va, uint32_t v) { memcpy(at(va, 4u), &v, 4u); }
static float g32(uint64_t va) { float v; memcpy(&v, at(va, 4u), 4u); return v; }
static void screen(uint32_t var, float v) { f32(BASE + VM_RVA_FRAME + var * 4u, v); }
static void draw(void) {
    int j = hour >= 1.0f ? 1 : 0;
    float u = hour - (float)j;
    for (uint32_t i = 0u; i < 2u; i++) screen(704u + i, VK_KEY[j][i] * (1.0f - u) + VK_KEY[j + 1][i] * u);
    screen(706u, g32(live[j]) * (1.0f - u) + g32(live[j + 1]) * u);
    if (hour > 2.0f) {
        screen(704u, VK_KEY[2][0]); screen(705u, VK_KEY[2][1]);
        screen(706u, night2 ? g32(live[2]) * (3.0f - hour) + g32(night2) * (hour - 2.0f) : g32(live[2]));
    }
    if (copy) memcpy(at(copy, 5644u), at(BASE + VM_RVA_FRAME, 5644u), 5644u);
    screen(702u, 0.5f); screen(703u, 0.5f);
    for (uint32_t i = 0u; i < 6u; i++) screen((i < 3u ? 711u : 730u) + i, layer ? (i % 3u == 1u ? 1.0f : 3.0f) : 0.0f);
    if (!layer) { screen(704u, 1.5f); screen(705u, 0.9f); screen(706u, 0.5f); }
}
static void run(uint32_t ms) { for (uint64_t e = T + ms; T < e;) { T += 50u; draw(); vk_tick(&M, &K, T); } }

/* memory that looks like a game's: pointers, counters, and tables of everyday floats, where the nine numbers are common */
static void noise(uint8_t *p, uint64_t n) {
    static const float F[] = { 0.0f, 1.0f, 0.5f, 0.2f, 0.3f, 0.1f, 0.9f, 0.8f, 1.1f, 1.5f, 2.0f, 0.25f, 0.7f, 3.0f, 0.05f, 10.0f };
    for (uint64_t o = 0u; o < n; o += 4u) {
        uint32_t k = (uint32_t)(o >> 16) % 7u, v = k < 2u ? 0u : k == 2u ? (uint32_t)o : k < 5u ? (rnd() & 3u) ? vk_bits((float)(rnd() % 2000u) / 100.0f) : vk_bits(F[rnd() & 15u]) : rnd();
        memcpy(p + o, &v, 4u);
    }
}
static uint64_t cell706(uint64_t va, int j) { live[j] = va; if (j) permit[npermit++] = va; return va; }
/* ways to keep the keys: 0 every variable, one key behind the other; 1 the same with other hours in between; 2 {number, value} per key;
 * 3 {name, value}; 4 the hours of a variable together; 5 {name, value} in the order of the names; 6 {value, name}; 7 objects of 48 bytes, no names; 8 a record per variable, {name, ..., its hours}, anywhere */
#define FORMS 9
static void keys(uint64_t p, int form) {
    npermit = 0;
    for (int j = 0; j < 3; j++) {
        uint64_t q = p;
        if (form == 0 || form == 1) {
            q = p + (uint64_t)(j * (form ? 2 : 1) + (form && j == 2)) * 5648u;
            for (uint32_t i = 0u; i < 1411u; i++) f32(q + i * 4u, (float)(rnd() % 9u) / 4.0f);
            f32(q + 702u * 4u, 0.5f); f32(q + 703u * 4u, 0.5f);
            for (uint32_t i = 0u; i < 6u; i++) f32(q + ((i < 3u ? 711u : 730u) + i) * 4u, i % 3u == 1u ? 1.0f : 3.0f);
            for (uint32_t i = 0u; i < 3u; i++) f32(q + (704u + i) * 4u, VK_KEY[j][i]);
            cell706(q + 706u * 4u, j);
        } else if (form == 2 || form == 3 || form == 6) {
            q = p + (uint64_t)j * 0x31240u + (uint64_t)(j == 2) * 0x90u;
            for (uint32_t i = 0u; i < 3u; i++) { u32(q + i * 8u + (form == 6 ? 4u : 0u), form == 2 ? 704u + i : NAME3[i]); f32(q + i * 8u + (form == 6 ? 0u : 4u), VK_KEY[j][i]); }
            cell706(q + 16u + (form == 6 ? 0u : 4u), j);
        } else if (form == 5) {                 /* 0x0ca6e525 0x6f81e32e 0x71dff9d7: 706 is not beside 704 */
            q = p + (uint64_t)j * 0x8000u;
            u32(q, NAME3[0]); f32(q + 4u, VK_KEY[j][0]); u32(q + 400u, NAME3[2]); f32(q + 404u, VK_KEY[j][2]); u32(q + 408u, NAME3[1]); f32(q + 412u, VK_KEY[j][1]);
            cell706(q + 404u, j);
        } else if (form == 8) {
            static const uint32_t W[3] = { 0u, 0x5000u, 0x1230u };
            for (uint32_t i = 0u; i < 3u; i++) { u32(q + W[i], NAME3[i]); f32(q + W[i] + 32u + (uint64_t)j * 4u, VK_KEY[j][i]); }
            cell706(q + W[2] + 32u + (uint64_t)j * 4u, j);
        } else {
            uint32_t s = form == 4 ? 52u : 48u, d = form == 4 ? 4u : 0x2000u;
            for (uint32_t i = 0u; i < 3u; i++) f32(q + i * s + (uint64_t)j * d, VK_KEY[j][i]);
            cell706(q + 2u * s + (uint64_t)j * d, j);
        }
    }
}
static void again(void) {
    uint64_t t = TABLE;
    if (!A) { A = malloc(H1N); B = malloc(H2N); D = calloc(1, DN); noise(A, H1N); noise(B, H2N); assert(A && B && D); }
    memset(at(PLACE - 0x230u, 0x200000u), 0, 0x200000u);
    memcpy(at(BASE + VM_RVA_TABLE, 8u), &t, 8u);
    writes = 0u; said[0] = 0; layer = 1; hour = 1.4f; hole = night2 = copy = 0u; fail_w = 0;
}
static void fresh(void) { again(); remove(SAV); }
static void start(uint32_t pid, int want) {
    vm_attach(&M, &io, pid, BASE, NULL, BIN, T);
    vk_attach(&M, &K, no_file ? "./no/such/dir/x" : SAV, T);
    vk_want(&M, &K, want, T);
}
/* dusk and then night: each key is proven at its hour */
static void evening(uint32_t ms) { hour = 1.4f; run(ms); hour = 1.6f; run(20000u); }
static int same(void) { return g32(live[0]) == 1.5f && g32(live[1]) == 0.2f && g32(live[2]) == 0.3f; }
static int raised(void) { return g32(live[0]) == 1.5f && g32(live[1]) == 1.0f && g32(live[2]) == 1.0f; }

/* the night key once more, as far after the first one as that is from the dusk one */
static void again_night(int form) {
    uint64_t d = live[2] - live[1];
    uint32_t s = form == 0 ? 4u : form == 2 ? 8u : 48u;
    if (form == 0) memcpy(at(live[2] + d - 706u * 4u, 5648u), at(live[2] - 706u * 4u, 5648u), 5648u);
    else if (form == 8) f32(live[2] + d, 0.3f);
    else for (uint32_t i = 0u; i < 3u; i++) { f32(live[2] + d - (uint64_t)(2u - i) * s, VK_KEY[2][i]); if (form == 2) u32(live[2] + d - (uint64_t)(2u - i) * s - 4u, 704u + i); }
    night2 = live[2] + d;
    permit[npermit++] = night2;
}

static void nights(void) {
    /* the night is flat for twelve minutes: the key is there twice, and both are drawn from */
    for (int f = 0; f < 9; f += f == 0 ? 2 : f == 2 ? 5 : 1) {
        fresh(); keys(PLACE, f); again_night(f); start(400u + (uint32_t)f, VM_WANT_OFF);
        evening(60000u); assert(raised() && writes == 2u);      /* on the way there: only the first one can be proven */
        hour = 1.99f; run(5000u); for (hour = 2.0f; hour < 3.0f; hour += 0.01f) run(7000u);
        assert(raised() && g32(night2) == 1.0f && writes == 3u && g32(BASE + VM_RVA_FRAME + 706u * 4u) > 0.999f);
        vk_want(&M, &K, VM_WANT_NOTHING, T); run(1000u); assert(same() && g32(night2) == 0.3f && writes == 6u);
        /* and when he starts to play at night: both at once, the screen says 1 */
        fresh(); keys(PLACE, f); again_night(f); hour = 2.4f; start(410u + (uint32_t)f, VM_WANT_OFF); run(70000u);
        assert(g32(live[1]) == 0.2f && g32(live[2]) == 1.0f && g32(night2) == 1.0f && writes == 2u && K.ours == 2u);
        start(410u + (uint32_t)f, VM_WANT_OFF); assert(same() && g32(night2) == 0.3f);          /* a new daemon puts both back first */
    }
    /* one of the two nights is nowhere to be found: nothing half done at night, and the first one still gets its turn on the way there */
    fresh(); keys(PLACE, 0); night2 = PLACE + 0x100000u; f32(night2, 0.3f); hour = 2.4f; start(420u, VM_WANT_OFF); run(120000u);
    assert(same() && writes == 2u && K.state == VK_FOUND_IT && !K.dirty && access(SAV, F_OK) != 0 && has("not all of it"));
    evening(20000u); assert(raised());
    fresh(); keys(PLACE + 0x80000u, 0); { uint64_t l = live[2]; keys(PLACE, 0); permit[npermit++] = l; night2 = PLACE + 0x100000u; f32(night2, 0.3f); hour = 2.4f; start(423u, VM_WANT_OFF); run(60000u); assert(same() && writes == 4u && g32(l) == 0.3f); }
    /* the second night comes first in memory: it is not what the way there shows, and it gets its turn at night all the same */
    fresh(); keys(PLACE + 0x8000u, 0); night2 = PLACE + 706u * 4u; memcpy(at(PLACE, 5648u), at(live[2] - 706u * 4u, 5648u), 5648u); permit[npermit++] = night2; hour = 1.6f; start(424u, VM_WANT_OFF); run(70000u);
    assert(g32(live[2]) == 1.0f && g32(night2) == 0.3f && writes == 3u); hour = 2.5f; run(20000u); assert(g32(night2) == 1.0f && writes == 4u);
    /* the array the game draws with is no key, though at night it looks like one; a copy of it elsewhere does not stay */
    fresh(); npermit = 0; for (int j = 0; j < 3; j++) { live[j] = PLACE + (uint64_t)j * 0x2004u; f32(live[j], VK_KEY[j][2]); } hour = 2.0f;
    start(421u, VM_WANT_OFF); run(100000u); assert(!writes && !K.n && K.state == VK_NONE);
    fresh(); keys(PLACE, 0); again_night(0); { uint64_t l[3], n = night2; memcpy(l, live, sizeof(l)); keys(PLACE + 0x80000u, 0); for (int j = 1; j < 3; j++) permit[npermit++] = l[j]; memcpy(live, l, sizeof(l)); permit[npermit++] = n; }
    copy = PLACE + 0x140000u; permit[npermit++] = copy + 706u * 4u; hour = 2.5f; start(422u, VM_WANT_OFF); run(90000u);
    assert(g32(live[2]) == 1.0f && g32(night2) == 1.0f && K.state == VK_WATCH); hour = 1.4f; run(60000u); assert(raised());
    vk_want(&M, &K, VM_WANT_NOTHING, T); run(1000u); assert(same() && g32(night2) == 0.3f && g32(PLACE + 0x80000u + 2u * 5648u + 706u * 4u) == 0.3f && g32(PLACE + 0x80000u + 5648u + 706u * 4u) == 0.2f);
    /* keys far apart, at every place of a piece */
    for (uint32_t q = 0u; q < 32u; q += 4u) {
        fresh(); keys(H2 + (17ull << 20) + 0x10000u + q * 1024u, 7); start(430u + q, VM_WANT_LOOK); while (K.state != VK_NONE && K.state != VK_FOUND_IT) run(50u);
        assert(K.n == 2u); memset(at(H2 + (17ull << 20), 0x40000u), 0, 0x40000u);
    }
    /* somebody else has the turn from the beginning: it searches, asks as soon as its key is on the screen, and writes nothing before */
    fresh(); keys(PLACE, 0); start(469u, VM_WANT_OFF); K.wait = 1; run(130000u);
    assert(K.state == VK_FOUND_IT && !writes && K.n == 2u && K.ask_ms && T - K.ask_ms <= VM_WATCH_MS + 2000u); K.wait = 0; run(5000u); assert(writes == 1u && K.dirty);
    /* the second number has its own minute, and waits for its turn */
    fresh(); keys(PLACE, 0); start(470u, VM_WANT_OFF); run(130000u); assert(writes == 1u && K.settled);
    K.wait = 1; K.ask_ms = 0u; hour = 1.6f; run(20000u); assert(writes == 1u && K.ask_ms && T - K.ask_ms <= VM_WATCH_MS + 2000u); K.wait = 0; run(5000u); assert(raised() && !K.settled && T - K.apply_ms < 5000u);
    again(); keys(PLACE, 0); start(471u, VM_WANT_OFF); assert(K.held);
}

int main(int argc, char **argv) {
    (void)argv;
    remove(SAV); remove(BIN);
    if (argc > 1) { nights(); remove(SAV); remove(BIN); puts("vigkeys, the nights OK"); return 0; }
    for (int f = 0; f < FORMS; f++) {           /* found in every layout, proven, changed once, and back */
        fresh(); keys(PLACE, f);
        start(100u + (uint32_t)f, VM_WANT_OFF);
        run(5000u); assert(K.state == VK_WAIT && !writes);
        run(60000u); if (K.ours != 1u) { printf("form %d state %s\n%s", f, vk_state_name(&K), said); return 1; } assert(K.ours == 1u && g32(live[1]) == 1.0f && g32(live[2]) == 0.3f);      /* 60 % dusk: only that one can be proven now */
        hour = 1.6f; run(10000u);
        if (!raised()) { printf("form %d state %s\n%s", f, vk_state_name(&K), said); return 1; }
        assert(K.state == VK_WATCH && writes == 2u && access(SAV, F_OK) == 0);
        draw(); assert(g32(BASE + VM_RVA_FRAME + 706u * 4u) == 1.0f);
        hour = 1.9f; run(60000u); hour = 0.3f; run(60000u); layer = 0; run(20000u); layer = 1; run(1000u);
        assert(writes == 2u && K.settled && !has("dark with other keys"));
        vk_want(&M, &K, VM_WANT_NOTHING, T); run(4000u);
        assert(same() && writes == 4u && K.state == VK_OFF && access(SAV, F_OK) != 0);
    }
    /* only looking: not one write, and the place is in the log and in the file */
    fresh(); keys(PLACE, 0); remove(BIN); start(200u, VM_WANT_LOOK); run(200000u);
    assert(!writes && same() && K.state == VK_FOUND_IT && has("with its neighbours") && vm_learn_size(&M) > 2u * 4096u);
    vk_want(&M, &K, VM_WANT_OFF, T); evening(20000u); assert(raised() && writes == 2u);
    /* from looking to changing in the middle, and back: one search, not two; and none again when it found nothing */
    fresh(); keys(PLACE, 0); start(212u, VM_WANT_LOOK); run(20000u); assert(K.state == VK_SCAN); { uint64_t d = K.done; vk_want(&M, &K, VM_WANT_OFF, T); vk_want(&M, &K, VM_WANT_LOOK, T); vk_want(&M, &K, VM_WANT_OFF, T); run(100u); assert(K.done > d && K.scans == 1u); }
    evening(50000u); assert(raised() && K.scans == 1u);
    fresh(); npermit = 0; live[0] = live[1] = live[2] = PLACE; f32(PLACE, 0.25f); start(213u, VM_WANT_LOOK); run(60000u); assert(K.state == VK_NONE); vk_want(&M, &K, VM_WANT_OFF, T); run(60000u); assert(K.state == VK_NONE && K.scans == 1u && !writes);
    /* no band, or no layer: not even a search */
    fresh(); keys(PLACE, 0); hour = 0.0f; start(201u, VM_WANT_OFF); reads = 0u; run(60000u); printf("  %s %u reads in a minute without the band\n", vk_state_name(&K), reads); assert(K.state == VK_WAIT && reads < 130u);
    layer = 0; hour = 1.5f; run(60000u); assert(K.state == VK_WAIT && !writes);
    /* the same numbers with nothing that says that they belong together: nothing is changed */
    fresh(); npermit = 0; for (int j = 0; j < 3; j++) for (uint32_t i = 0u; i < 3u; i++) f32(PLACE + (uint64_t)j * 0x700u + (uint64_t)(j == 2) * 0x40u + i * 8u, VK_KEY[j][i]);
    live[0] = PLACE + 16u; live[1] = live[0] + 0x700u; live[2] = live[1] + 0x740u;
    start(202u, VM_WANT_OFF); run(100000u); assert(K.state == VK_NONE && !writes && has("nothing changed") && has("not certain"));
    /* across the pieces it is read in */
    for (uint32_t i = 0u; i < 24u; i++) {
        fresh(); keys((H2 + (17ull << 20) + 0x10000u - 32u * (uint64_t)(1u << (i / 2u)) + 4u * (i & 1u)) & ~3ull, i & 1u ? 7 : 0);
        start(300u + i, VM_WANT_OFF); evening(50000u); if (!raised()) printf("piece %u: %s\n", i, said); assert(raised());
        vk_want(&M, &K, VM_WANT_NOTHING, T); memset(at(H2 + (17ull << 20), 0x40000u), 0, 0x40000u);
    }
    /* the top and the middle are ours and the bottom is not what they say: no write */
    fresh(); keys(PLACE, 0); live[1] = PLACE + 0x100000u; f32(live[1], 0.35f); start(230u, VM_WANT_OFF); run(100000u); assert(!writes && K.state == VK_FOUND_IT);
    /* and the number in the place changed since it was found: not touched */
    fresh(); keys(PLACE, 0); start(231u, VM_WANT_LOOK); run(60000u); assert(K.n == 2u); f32(live[1], 0.25f); live[1] = PLACE + 0x100000u; f32(live[1], 0.2f);
    vk_want(&M, &K, VM_WANT_OFF, T); run(50000u); assert(!writes && K.state != VK_WATCH);
    /* the right one first and a copy after it: the copy is never touched */
    fresh(); { uint64_t l[3]; keys(PLACE + 0x100000u, 3); keys(PLACE, 3); memcpy(l, live, sizeof(l)); start(232u, VM_WANT_OFF); evening(60000u); run(60000u); assert(raised() && writes == 2u && l[1] == live[1]); }
    /* a 0.2 with the number 706 beside it and nothing else is not enough: that is a common pair of words */
    fresh(); npermit = 0; u32(PLACE, 706u); f32(PLACE + 4u, 0.2f); live[0] = PLACE + 0x2000u; f32(live[0], 1.5f); live[1] = PLACE + 4u; live[2] = PLACE + 0x3000u; f32(live[2], 0.3f);
    start(233u, VM_WANT_OFF); run(60000u); assert(!writes && K.state == VK_NONE);
    /* the numbers, wherever the keys are */
    fresh(); keys(PLACE, 2); start(234u, VM_WANT_LOOK); run(60000u); assert(K.n == 2u && has("with its numbers"));
    /* a copy the game does not draw from comes first: put back, and then the right one */
    fresh(); keys(PLACE, 3); { uint64_t l[3], p[2]; memcpy(l, live, sizeof(l)); memcpy(p, permit, sizeof(p)); keys(PLACE + 0x100000u, 3); permit[2] = p[0]; permit[3] = p[1]; npermit = 4;
      start(203u, VM_WANT_OFF); evening(120000u); assert(raised() && K.state == VK_WATCH && has("is not it"));
      assert(g32(l[1]) == 0.2f && g32(l[2]) == 0.3f && writes == 6u);
      vk_want(&M, &K, VM_WANT_NOTHING, T); run(1000u); assert(same()); }
    /* only the copy: everything as it was, and it stays so */
    fresh(); keys(PLACE, 2); { uint64_t p = PLACE + 0x180000u; for (int j = 0; j < 3; j++) { live[j] = p + (uint64_t)j * 4u; f32(live[j], VK_KEY[j][2]); } }
    start(204u, VM_WANT_OFF); evening(200000u); assert(K.state == VK_STOP && same() && !K.dirty && access(SAV, F_OK) != 0); { uint32_t w = writes; run(60000u); assert(w == writes); }
    /* the disk is full: no write. The write fails: said, and nothing more */
    fresh(); keys(PLACE, 0); no_file = 1; start(205u, VM_WANT_OFF); run(100000u); assert(!writes && K.state == VK_STOP && has("could not be saved")); no_file = 0;
    fresh(); keys(PLACE, 0); fail_w = 1; start(206u, VM_WANT_OFF); evening(100000u); assert(same() && K.state == VK_STOP && (hour = 1.6f, run(10000u), same()) && has("did not take"));
    /* a hole in the memory next to them does not hide them */
    fresh(); keys(PLACE, 0); hole = PLACE + 0x40000u; start(207u, VM_WANT_OFF); evening(100000u); assert(raised()); hole = 0u;
    /* a new daemon in the same game puts them back first and starts again; another game within the minute: hands off; later: not */
    fresh(); keys(PLACE, 0); start(208u, VM_WANT_OFF); evening(50000u); assert(raised() && !K.settled);
    start(208u, VM_WANT_OFF); assert(same()); evening(50000u); assert(raised() && !K.settled);
    again(); keys(PLACE, 0); start(209u, VM_WANT_LOOK); run(3000u); vk_want(&M, &K, VM_WANT_OFF, T); evening(60000u); assert(K.held && K.n == 2u && same() && !writes);
    vk_want(&M, &K, VM_WANT_NOTHING, T); vk_want(&M, &K, VM_WANT_OFF, T); evening(60000u); assert(raised()); run(80000u); assert(K.settled);
    again(); keys(PLACE, 0); start(210u, VM_WANT_OFF); assert(!K.held);
    /* paused in the middle of the trial: it is put back, and tried again later */
    evening(60000u); assert(raised()); vk_want(&M, &K, VM_WANT_NOTHING, T); vk_want(&M, &K, VM_WANT_LOOK, T); run(60000u); assert(K.state == VK_FOUND_IT && same());
    vk_want(&M, &K, VM_WANT_OFF, T); while (K.state != VK_PROVE) run(50u);
    layer = 0; run(40000u); assert(same() && K.state == VK_FOUND_IT); layer = 1; evening(40000u); assert(raised());
    /* the game loads its keys again, somewhere else */
    for (int j = 0; j < 3; j++) f32(live[j], VK_KEY[j][2]); { uint64_t o = PLACE; memset(at(o, 0x8000u), 0, 0x8000u); keys(PLACE + 0x100000u, 0); }
    evening(120000u); assert(raised() && K.state == VK_WATCH && has("once more"));
    /* another weather, with keys of its own: said once, nothing written */
    { uint32_t w = writes; live[1] = live[2] = PLACE; f32(PLACE, 0.4f); run(60000u); assert(w == writes && has("dark with other keys")); }
    /* what it costs */
    { struct timespec a, b; double s; uint64_t r0 = rbytes, t0; uint32_t q;
      fresh(); npermit = 0; live[0] = live[1] = live[2] = PLACE; f32(PLACE, 0.25f); start(211u, VM_WANT_OFF); while (K.state == VK_WAIT) run(50u);
      t0 = T; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &a); while (K.state == VK_SCAN) run(50u); clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &b);
      s = (double)(b.tv_sec - a.tv_sec) + 1e-9 * (double)(b.tv_nsec - a.tv_nsec); q = (uint32_t)((rbytes - r0) >> 20);
      assert(K.state == VK_NONE && !writes);
      printf("  %u MiB in %.0f s of the game's time, %.2f ms of ours per MiB, %u keys alone in the noise, none certain\n", q, (double)(T - t0) / 1000.0, s * 1000.0 / q, K.nrow); }
    remove(SAV); remove(BIN);
    puts("vigkeys OK");
    return 0;
}
