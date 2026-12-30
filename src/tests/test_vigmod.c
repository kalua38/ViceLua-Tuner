/* Host self-check for vt_vigmod.h and vt_viggrad.h against a pretend game: cc -Wall -Wextra -Werror -O1 -fsanitize=address,undefined -I../vt test_vigmod.c && ./a.out
 * The pretend game says no to every write that is not one of the numbers that may change, and to every read of memory
 * that is not mapped. ./a.out N runs one case. */
#include <assert.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "vt_vigmod.h"
#include "vt_viggrad.h"

#define BASE    0x58a08000ull
#define HEAP    0x1000000000ull
#define HEAPN   (176ull << 20)
#define TABLE   (HEAP + (80ull << 20))
#define DATA_LO (BASE + VM_RVA_RODATA)
#define DATA_N  ((uint64_t)VM_RVA_BSS_END - VM_RVA_RODATA)
#define LIST_AT 0x0d346a4cu
#define ROW     0x240u
static uint8_t *H, *D;
static struct { uint64_t va; int len; uint32_t was; } permit[2400];
static int npermit, fail_at = -1, prot_heap = 3, no_map_after = -1, maps, strict = 1;
static uint32_t writes, reads, bad_reads, most;
static uint64_t hole, liar, liar_n, rbytes, stuck;               /* stuck: does not take a 1 */
static char said[1 << 17];
static const char *SAV = "./t_bordes.sav", *BIN = "./t_vineta.bin";

static uint8_t *at(uint64_t va, uint64_t n) {
    if (va >= HEAP && va + n <= HEAP + HEAPN) return H + (va - HEAP);
    if (va >= DATA_LO && va + n <= DATA_LO + DATA_N) return D + (va - DATA_LO);
    return NULL;
}
static int rd(void *c, uint64_t va, void *o, uint32_t n) {       /* as the console does: page by page until one is missing */
    uint8_t *q = o;
    (void)c;
    reads++; rbytes += n;
    if (n > most) most = n;
    if (!at(va, 1u)) { bad_reads++; assert(!strict && "reads what is not mapped"); return -1; }
    assert(n <= VM_WIN || n <= VM_CHUNK);
    if (liar && va < liar + liar_n && va + n > liar) return 0;                  /* "fine" */
    while (n) {
        uint32_t k = 4096u - (uint32_t)(va & 4095u);
        if (k > n) k = n;
        if (!at(va, k) || (hole && va < hole + 0x4000u && va + k > hole)) return -1;
        memcpy(q, at(va, k), k);
        q += k; va += k; n -= k;
    }
    return 0;
}
static int wr(void *c, uint64_t va, const void *in, uint32_t n) {
    int ok = 0;
    (void)c;
    for (int i = 0; i < npermit; i++) ok |= permit[i].va == va && permit[i].len == (int)n;
    assert(ok && "writes where it must not");
    if ((int)writes++ == fail_at || (va == stuck && vm_u16(in) == VG_ONE)) return -1;
    memcpy(at(va, n), in, n);
    return 0;
}
static int rg(void *c, uint64_t va, uint64_t *lo, uint64_t *hi) {
    (void)c;
    if (no_map_after >= 0 && maps++ >= no_map_after) return -2;
    if (va >= HEAP && va < HEAP + HEAPN) { *lo = HEAP; *hi = HEAP + HEAPN; return prot_heap; }
    if (va >= DATA_LO && va < BASE + VM_RVA_DATA) { *lo = DATA_LO; *hi = BASE + VM_RVA_DATA; return 1; }
    if (va >= BASE + VM_RVA_DATA && va < DATA_LO + DATA_N) { *lo = BASE + VM_RVA_DATA; *hi = DATA_LO + DATA_N; return 3; }
    return -1;
}
static void lg(void *c, const char *l, const char *t) {
    size_t n = strlen(said);
    (void)c;
    if (n + 500u < sizeof(said)) snprintf(said + n, sizeof(said) - n, "%s %s\n", l, t);
}
static uint64_t clk(void *c) { struct timespec t; (void)c; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);  /* our own time: a busy machine does not count */ return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u; }
static struct vm_io io = { rd, wr, rg, NULL, lg, NULL, NULL };

static uint32_t seed = 1u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint16_t half(float f) {
    uint32_t b; int e;
    memcpy(&b, &f, 4u);
    if (f == 0.0f) return 0u;
    e = (int)((b >> 23) & 255u) - 112;
    return (uint16_t)(((b >> 16) & 0x8000u) | (uint32_t)(e << 10) | ((b >> 13) & 0x3ffu));
}
static void allow(uint64_t va, int len) {
    uint32_t v = 0u;
    memcpy(&v, at(va, 4u), (size_t)len);
    permit[npermit].va = va; permit[npermit].was = v; permit[npermit++].len = len;
}
/* ways to keep a list: 0 {u32,f} 1 {u32,f,f} 2 {u16,h} 3 {u16,h/2} 4 {u16,x,f} 5 {hash,f} 6 u16s, floats 7 {u32,f,f,u32}
 * 8 u16s, h/2 9 {u16,h,h} 10 {hash,f,f} not in order 11 {f,u32} 12 {u32,u32,f} 13 {u8,u8,u16,f} 14 u32s, then {f,f} */
#define FORMS 15
static uint32_t put(uint64_t va, int fo, const struct vm_item *it, int n, int may) {
    uint8_t *p = at(va, 8192u);
    uint32_t s = 8u, after = ((uint32_t)n * (fo == 14 ? 4u : 2u) + 15u) & ~15u;
    for (int i = 0; i < n; i++) {
        float v = it[i].val;
        uint32_t id = it[i].var, z = 1u, i4 = (uint32_t)i, c0, c1 = 0u;
        uint16_t i16 = (uint16_t)id, h = half(fo == 3 || fo == 8 ? v / 2 : v);
        int len = 4;
        if (fo == 5 || fo == 10) id = it[i].hash ? it[i].hash : rnd();
        switch (fo) {
        case 0: case 5: memcpy(p + i4 * 8, &id, 4); memcpy(p + (c0 = i4 * 8 + 4), &v, 4); break;
        case 1: case 10: s = 12; memcpy(p + i4 * 12, &id, 4); memcpy(p + (c0 = i4 * 12 + 4), &v, 4); memcpy(p + (c1 = i4 * 12 + 8), &v, 4); break;
        case 2: case 3: s = 4; len = 2; memcpy(p + i4 * 4, &i16, 2); memcpy(p + (c0 = i4 * 4 + 2), &h, 2); break;
        case 4: memset(p + i4 * 8, 0, 8); memcpy(p + i4 * 8, &i16, 2); p[i4 * 8 + 2] = (uint8_t)(i & 1); memcpy(p + (c0 = i4 * 8 + 4), &v, 4); break;
        case 6: memcpy(p + i4 * 2, &i16, 2); memcpy(p + (c0 = after + i4 * 4), &v, 4); break;
        case 7: s = 16; memcpy(p + i4 * 16, &id, 4); memcpy(p + (c0 = i4 * 16 + 4), &v, 4); memcpy(p + (c1 = i4 * 16 + 8), &v, 4); memset(p + i4 * 16 + 12, 0, 4); break;
        case 8: len = 2; memcpy(p + i4 * 2, &i16, 2); memcpy(p + (c0 = after + i4 * 2), &h, 2); break;
        case 9: len = 2; memcpy(p + i4 * 6, &i16, 2); memcpy(p + (c0 = i4 * 6 + 2), &h, 2); memcpy(p + (c1 = i4 * 6 + 4), &h, 2); break;
        case 11: memcpy(p + (c0 = i4 * 8), &v, 4); memcpy(p + i4 * 8 + 4, &id, 4); break;
        case 12: s = 12; memcpy(p + i4 * 12, &id, 4); memcpy(p + i4 * 12 + 4, &z, 4); memcpy(p + (c0 = i4 * 12 + 8), &v, 4); break;
        case 13: p[i4 * 8] = 3; p[i4 * 8 + 1] = 0; memcpy(p + i4 * 8 + 2, &i16, 2); memcpy(p + (c0 = i4 * 8 + 4), &v, 4); break;
        default: s = 12; memcpy(p + i4 * 4, &id, 4); memcpy(p + (c0 = after + i4 * 8), &v, 4); memcpy(p + (c1 = after + i4 * 8 + 4), &v, 4); break;
        }
        if (may && it[i].cut) { allow(va + c0, len); if (c1) allow(va + c1, len); }
    }
    return (uint32_t)n * s + 48u;
}
static int by_var(const void *a, const void *b) { return ((const struct vm_item *)a)->var - ((const struct vm_item *)b)->var; }
static uint64_t LIST, blk[2], next_blk;
static uint32_t STRIDE_, COUNT_;
static void point(uint32_t r, uint64_t d, int n) {                /* row r gets the list at d */
    uint16_t c[2] = { (uint16_t)n, (uint16_t)n };
    memcpy(at(LIST + (uint64_t)r * STRIDE_ + (STRIDE_ < 0x100u ? 0x10u : 0x1c0u), 8u), &d, 8u);
    memcpy(at(LIST + (uint64_t)r * STRIDE_ + (STRIDE_ < 0x100u ? 0x18u : 0x1c8u), 4u), c, 4u);
}
/* 900 effects; rain is number 5, the vignette is row v (none: -9), the edges row e. Decoys: the same variables with other
 * values, two effects beside the real one with a vignette of their own, another {count, pointer} before the right one. */
static void game_at(int fo, uint32_t stride, uint32_t n, uint32_t rva, int v, int e, uint32_t sd) {
    static int noisy;
    struct vm_item s[12];
    uint32_t fake = 300u;
    uint64_t t = TABLE, pf = TABLE + 0x700000u, d = TABLE + 0x200000u;
    float fr[VM_FRAME_N] = { 0 };
    seed = sd; npermit = 0; writes = reads = most = bad_reads = 0u; rbytes = 0u; said[0] = 0; fail_at = -1; hole = liar = stuck = 0u; prot_heap = 3; no_map_after = -1; maps = 0; strict = 1;
    STRIDE_ = stride; COUNT_ = n;
    if (!noisy) for (uint64_t o = 0u; o < HEAPN; o += 65536u) {     /* looks like data: pointers, floats, indices, tables */
        uint32_t k = rnd() % 5u, *q = (uint32_t *)(void *)(H + o);
        if (k == 0u) for (uint32_t i = 0u; i < 4096u; i++) q[i] = i;
        if (k == 1u) for (uint32_t i = 0u; i < 2048u; i++) { q[2 * i] = rnd() & 0x0fffffffu; q[2 * i + 1] = 0x10u; }
        if (k == 2u) for (uint32_t i = 0u; i < 8192u; i++) ((uint16_t *)(void *)q)[i] = (uint16_t)i;
        if (k == 3u) for (uint32_t i = 0u; i < 16384u; i++) q[i] = rnd();
    }
    noisy = 1;
    memset(at(TABLE, 0x2000000u), 0, 0x2000000u);
    memset(D, 0, DATA_N);
    memcpy(at(BASE + VM_RVA_TABLE, 8u), &t, 8u);
    fr[42] = 0.263f; fr[45] = 0.07f; fr[46] = 1.8f; fr[0] = 0.68f; fr[1] = 0.83f; fr[2] = 1.08f;
    fr[7] = fr[9] = fr[29] = fr[31] = 3.0f; fr[8] = fr[30] = 1.0f;
    memcpy(at(BASE + VM_RVA_FRAME + VM_FRAME_FIRST * 4u, sizeof(fr)), fr, sizeof(fr));
    memcpy(s, VM_SIG[0].it, sizeof(VM_SIG[0].it)); for (int i = 0; i < 11; i++) s[i].val *= 0.5f; put(TABLE + 0x500000u, 1, s, 11, 0);
    memcpy(s, VM_SIG[0].it, sizeof(VM_SIG[0].it)); s[2].val = 3.0f; put(TABLE + 0x510000u, 0, s, 11, 0);
    s[0].var = 740u; s[2].val = 2.5f; put(TABLE + 0x520000u, 0, s, 11, 0);
    memcpy(at(BASE + VM_RVA_LIST_LO + 0x104u, 4u), &fake, 4u); memcpy(at(BASE + VM_RVA_LIST_LO + 0x108u, 8u), &pf, 8u);
    LIST = TABLE + 0x100000u;
    for (uint32_t r = 0u; r < n; r++) {
        uint8_t *f = at(LIST + (uint64_t)r * stride, stride);
        struct vm_item it[40];
        uint32_t h = r == 5u ? VM_RAIN : (rnd() | 0x01000000u) ^ 0x5a5au, var = 0u;
        int m = 0, few = 6 + (int)(rnd() % 14u);
        memset(f, 0, stride);
        memcpy(f, &h, 4u);
        for (uint32_t c = 16u; c + 4u <= stride; c += 4u) if (stride > 0x100u && (c < 0x1c0u || c >= 0x1d0u) && rnd() % 3u == 0u) { float x = (float)(rnd() % 7u); memcpy(f + c, &x, 4u); }
        memset(it, 0, sizeof(it));
        for (int i = 0; i < few; i++) { var += 1u + rnd() % 30u; it[m].var = (uint16_t)var; it[m++].val = (float)(rnd() % 50u) / 8.0f + 0.125f; }
        if ((int)r == v) for (int i = 0; i < 11; i++) it[m++] = VM_SIG[0].it[i];
        if ((int)r == v + 3 || (int)r == v - 1) for (int i = 0; i < 11; i++) { it[m] = VM_SIG[0].it[i]; it[m].val = it[m].val * 0.7f + 0.1f; it[m++].cut = 0; }
        if ((int)r == e) for (int i = 0; i < 6; i++) it[m++] = VM_SIG[1].it[i];
        qsort(it, (size_t)m, sizeof(it[0]), by_var);
        if (fo == 10 && m > 3) { struct vm_item x = it[m - 1]; it[m - 1] = it[0]; it[0] = x; }
        if ((int)r == v) blk[0] = d;
        if ((int)r == e) blk[1] = d;
        point(r, d, m);
        d += (put(d, fo, it, m, (int)r == v || (int)r == e) + 15u) & ~15ull;
    }
    next_blk = d + 0x10000u;
    if (rva) {
        static const float four[4] = { -1.0f, -1.0f, -1.0f, 1.0f };
        memcpy(at(BASE + rva, 4u), &n, 4u); memcpy(at(BASE + rva + 4u, 8u), &LIST, 8u);
        memcpy(at(BASE + rva + 0x374u, 16u), four, 16u);
    }
}
#define GAME game_at(1, ROW, 900u, LIST_AT, 333, 40, 5u)
static void add(uint32_t r, int fo, const struct vm_item *it, int n, int may) { put(next_blk, fo, it, n, may); point(r, next_blk, n); next_blk += 0x1000u; }

static struct vm M;
static uint64_t T = 1000u;
static uint32_t turn_most;
static void turns(uint32_t ms) { for (uint64_t end = T + ms; T < end;) { uint64_t b = rbytes; T += 50u; vm_tick(&M, T, 0u); if (rbytes - b > turn_most) turn_most = (uint32_t)(rbytes - b); } }
static uint32_t until(int state, uint32_t ms) {
    uint64_t t0 = T;
    while (M.state != state && T - t0 < ms) turns(50u);
    if (M.state != state) { printf("state %s, wanted %d\n%s", vm_state_name(&M), state, said); assert(0); }
    return (uint32_t)(T - t0);
}
static void begin(int want) { remove(SAV); remove(BIN); vm_attach(&M, &io, 77u, BASE, SAV, BIN, T); turns(100u); vm_want(&M, want, 3, T); }
static int zeros(void) { int n = 0; for (int i = 0; i < npermit; i++) { uint32_t v = 0u; memcpy(&v, at(permit[i].va, 4u), (size_t)permit[i].len); n += v == 0u; } return n; }
static int same(void) { int n = 0; for (int i = 0; i < npermit; i++) n += memcmp(at(permit[i].va, 4u), &permit[i].was, (size_t)permit[i].len) == 0; return n; }
static void refill(void) { for (int i = 0; i < npermit; i++) memcpy(at(permit[i].va, 4u), &permit[i].was, (size_t)permit[i].len); }
static void header(uint32_t n, uint64_t p) { memcpy(at(BASE + LIST_AT, 4u), &n, 4u); memcpy(at(BASE + LIST_AT + 4u, 8u), &p, 8u); }
static int has(const char *t) { return strstr(said, t) != NULL; }
static int in_file(const char *name, const void *what, size_t n) {
    static uint8_t b[VM_FILE_MAX + 16u];
    FILE *f = fopen(name, "rb");
    size_t len = f ? fread(b, 1, sizeof(b), f) : 0u;
    if (f) fclose(f);
    for (size_t i = 0; i + n <= len; i++) if (memcmp(b + i, what, n) == 0) return 1;
    return 0;
}

static void t_all_forms(void) {                 /* found through the list, changed once, watched, restored */
    static const uint32_t S[] = { ROW, 0x248u, 0x250u, 0x60u };
    for (int fo = 0; fo < FORMS; fo++) for (int p = 0; p < 4; p += 1 + (fo & 1) * 2) {
        uint32_t w;
        game_at(fo, S[p], 900u, LIST_AT + 16u * (uint32_t)fo, 333, 40, 100u + (uint32_t)(fo * 7 + p));
        begin(VM_WANT_LOOK);
        until(VM_LOOKED, 20000u);
        if (!(M.rows == 900u && M.stride == S[p] && M.nkind[0] == 1u && M.nkind[1] == 1u && writes == 0u)) { printf("form %d stride %x: %u %u\n%s", fo, S[p], M.nkind[0], M.nkind[1], said); assert(0); }
        for (uint32_t i = 0u; i < M.nhit; i++) assert(M.hit[i].listed && M.hit[i].row == (M.hit[i].sig ? 40u : 333u));
        assert(M.sweeps == 0u && M.took_ms < 5000u);
        vm_want(&M, VM_WANT_OFF, 3, T);
        until(VM_WATCH, 1000u);
        if (zeros() != npermit || (int)writes != npermit) { printf("form %d: %d of %d zero, %u writes\n%s", fo, zeros(), npermit, writes, said); assert(0); }
        w = writes;
        turns(100000u);
        assert(writes == w);                    /* 100 s: not one more */
        vm_want(&M, VM_WANT_NOTHING, 3, T);
        turns(200u);
        assert(M.state == VM_IDLE && same() == npermit && access(SAV, F_OK) != 0);
    }
}
static void t_not_mapped(void) {                /* 1: small numbers that look like a pointer; and the map goes away in the middle */
    uint32_t three[3] = { 100u, 16u, 5u };
    GAME;
    memcpy(at(BASE + VM_RVA_LIST_LO + 0x44u, 12u), three, 12u);
    begin(VM_WANT_LOOK);
    until(VM_LOOKED, 20000u);
    assert(bad_reads == 0u && most <= VM_WIN);
    for (int k = 0; k < 60; k += 7) {
        GAME;
        begin(VM_WANT_OFF);
        maps = 0;
        no_map_after = k;
        until(VM_STOP, 60000u);
        assert(M.why == VM_WHY_READ && has("memory map cannot be read") && writes == 0u && bad_reads == 0u);
    }
    GAME;                                       /* only for a while: it starts again, and finds it */
    begin(VM_WANT_LOOK);
    maps = 0; no_map_after = 30;
    turns(3000u);
    no_map_after = -1;
    until(VM_LOOKED, 20000u);
    assert(M.nkind[0] == 1u && M.nkind[1] == 1u);
}
static void t_many(void) {                      /* 2: one kind cannot push the other out, and nothing is dropped in silence */
    GAME;
    for (uint32_t r = 10u; r < 30u; r++) add(r, 1, VM_SIG[1].it, 6, 1);
    begin(VM_WANT_OFF);
    until(VM_WATCH, 20000u);
    assert(M.nkind[0] == 1u && M.nkind[1] == 21u && zeros() == npermit);
    GAME;
    for (uint32_t r = 100u; r < 200u; r++) add(r, 1, VM_SIG[1].it, 6, 1);
    begin(VM_WANT_OFF);
    until(VM_STOP, 20000u);
    assert(M.nkind[0] == 1u && M.drop[1] == 101u - VM_HITS_E && writes == 0u && has("more certain ones were not kept"));
    assert(!strcmp(vm_state_name(&M), "too_many"));
}
static void t_teaches(void) {                   /* 3: in a form nobody knows, the bytes are in the file and a sample in the log */
    uint8_t odd[88];
    for (uint32_t i = 0u; i < 11u; i++) { uint32_t id = ~(uint32_t)VM_SIG[0].it[i].var; memcpy(odd + i * 8u, &id, 4u); memcpy(odd + i * 8u + 4u, &VM_SIG[0].it[i].val, 4u); }
    game_at(1, ROW, 900u, LIST_AT, -9, -9, 5u);
    memcpy(at(next_blk, 88u), odd, 88u);
    point(612u, next_blk, 11);
    begin(VM_WANT_LOOK);
    until(VM_NONE, 60000u);
    assert(!strcmp(vm_state_name(&M), "unknown") && writes == 0u);
    assert(in_file(BIN, odd, 88u) && in_file(BIN, at(LIST + 612u * ROW, ROW), ROW) && in_file(BIN, at(BASE + VM_RVA_LIST_LO, VM_WIN), VM_WIN));
    assert(in_file(BIN, at(BASE + VM_RVA_FRAME, VM_VARS * 4u), VM_VARS * 4u));
    assert(has("effect 5 at 0x") && has("its pointer at +0x1c0") && has("does not prove") && !has("not found"));
    assert(M.kept_bytes > 500000u && M.kept_bytes <= VM_FILE_MAX);
    vm_learn_open(&M); vm_learn_close(&M);      /* a poorer one does not take its place */
    assert(in_file(BIN, odd, 88u));
    /* variables behind one pointer, values behind another; and an index instead of a pointer, which only the slow search finds */
    game_at(1, ROW, 900u, LIST_AT, -9, 40, 6u);
    { uint64_t a = next_blk, b = next_blk + 0x40000u; uint16_t c[2] = { 11u, 11u };
      for (uint32_t i = 0u; i < 11u; i++) { memcpy(at(a + i * 2u, 2u), &VM_SIG[0].it[i].var, 2u); memcpy(at(b + i * 4u, 4u), &VM_SIG[0].it[i].val, 4u); }
      allow(b, 4);
      memcpy(at(LIST + 333u * ROW + 0x1c0u, 8u), &a, 8u); memcpy(at(LIST + 333u * ROW + 0x1c8u, 8u), &b, 8u); memcpy(at(LIST + 333u * ROW + 0x1d0u, 4u), c, 4u); }
    begin(VM_WANT_OFF);
    until(VM_WATCH, 20000u);
    assert(M.nkind[0] == 1u && M.hit[0].listed && zeros() == npermit);
    vm_want(&M, VM_WANT_NOTHING, 3, T);
    turns(200u);
    assert(same() == npermit);
    game_at(1, ROW, 900u, LIST_AT, -9, -9, 7u);
    put(next_blk, 0, VM_SIG[0].it, 11, 1);
    begin(VM_WANT_OFF);
    until(VM_WATCH, 200000u);
    assert(M.nkind[0] == 1u && !M.hit[0].listed && zeros() == npermit && M.sweeps == 1u);
}
static void t_reload(void) {                    /* 4: longer in place, moved, gone for a while, another daemon: "Original" always restores */
    uint32_t n901 = 901u, r0;
    uint64_t L2;
    GAME;
    memcpy(at(LIST + 900u * ROW, ROW), at(LIST + 7u * ROW, ROW), ROW);
    begin(VM_WANT_OFF);
    until(VM_WATCH, 20000u);
    { uint32_t h = 0x7b1234f1u; memcpy(at(LIST + 900u * ROW, 4u), &h, 4u); }
    add(900u, 1, VM_SIG[0].it, 11, 1);
    r0 = reads;
    memcpy(at(BASE + LIST_AT, 4u), &n901, 4u);
    turns(8000u);
    assert(M.state == VM_WATCH && zeros() == npermit && M.nkind[0] == 2u && M.rows == 901u && M.sweeps == 0u && reads - r0 < 120u);
    vm_want(&M, VM_WANT_NOTHING, 3, T); turns(200u);
    assert(same() == npermit && access(SAV, F_OK) != 0);

    GAME;                                       /* the list moves, its blocks stay: the game goes on using our zeros */
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
    L2 = TABLE + 0x1100000u;
    memcpy(at(L2, 950u * ROW), at(LIST, 950u * ROW), 950u * ROW);
    memset(at(LIST, 900u * ROW), 0xee, 900u * ROW);
    header(900u, L2);
    turns(10000u);
    assert(M.state == VM_WATCH && M.list == L2 && zeros() == npermit && M.again == 1u);
    vm_want(&M, VM_WANT_NOTHING, 3, T); turns(200u);
    assert(same() == npermit);

    GAME;                                       /* gone for 6 s, and back with the game's values */
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
    header(0u, 0u); turns(6000u);
    assert(same() == npermit);                  /* what could be put back was */
    header(900u, LIST); turns(10000u);
    assert(zeros() == npermit);
    vm_want(&M, VM_WANT_NOTHING, 3, T); turns(200u);
    assert(same() == npermit);

    GAME;                                       /* another daemon, whatever its setting */
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
    vm_attach(&M, &io, 77u, BASE, SAV, BIN, T); vm_want(&M, VM_WANT_LOOK, 3, T); turns(200u);
    assert(same() == npermit);
    vm_want(&M, VM_WANT_OFF, 3, T); until(VM_WATCH, 20000u);
    vm_attach(&M, &io, 77u, BASE, SAV, BIN, T); turns(200u);
    assert(same() == npermit);
    vm_want(&M, VM_WANT_OFF, 3, T); until(VM_WATCH, 20000u);
    r0 = writes;
    vm_attach(&M, &io, 77u, BASE, SAV, BIN, T); vm_want(&M, VM_WANT_OFF, 3, T); until(VM_WATCH, 20000u);
    assert(writes == r0 && zeros() == npermit && M.list_rva == LIST_AT);
    header(0u, 0u); turns(20000u); refill(); header(900u, LIST); turns(8000u);
    assert(zeros() == npermit);                 /* and it still knows where the list is */
    refill(); turns(4000u);                     /* the values came back in the same place */
    assert(zeros() == npermit);
}
static void t_loading(void) {                   /* 5: loading for minutes: 12 bytes now and then, no search; then again */
    uint32_t r0;
    uint64_t b0;
    GAME;
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
    header(0u, 0u); turns(4000u);
    r0 = reads; b0 = rbytes;
    turns(300000u);
    assert(M.state == VM_WAIT && reads - r0 <= 101u && rbytes - b0 <= 4096u && M.sweeps == 0u);
    refill();
    header(900u, LIST);
    turns(6000u);
    assert(M.state == VM_WATCH && zeros() == npermit);
    /* the game fills the list little by little: read too early, the vignette is not in it yet */
    header(0u, 0u); turns(4000u); refill();
    { uint8_t was[600]; memcpy(was, at(blk[0], 600u), 600u); memset(at(blk[0], 600u), 0, 600u);
      header(900u, LIST); turns(8000u);
      assert(M.state == VM_WATCH && M.nkind[0] == 0u && M.nkind[1] == 1u);
      memcpy(at(blk[0], 600u), was, 600u); }
    turns(40000u);
    assert(M.state == VM_WATCH && zeros() == npermit);
    vm_want(&M, VM_WANT_NOTHING, 3, T); turns(200u);
    assert(same() == npermit);
    /* nothing there at first ("Quitar" stays on), and the game loads it later in the same place */
    game_at(1, ROW, 900u, LIST_AT, -9, -9, 7u);
    begin(VM_WANT_OFF); until(VM_NONE, 400000u);
    add(612u, 1, VM_SIG[0].it, 11, 1);
    turns(60000u);
    assert(M.state == VM_WATCH && zeros() == npermit && M.sweeps == 1u);
}
static void t_certain(void) {                   /* 6: 4 and 9 of 11 are left alone, 10 are enough; half the edges are not */
    for (int right = 3; right <= 11; right++) {
        struct vm_item it[11];
        GAME;
        memcpy(it, VM_SIG[0].it, sizeof(it));
        for (int i = right; i < 11; i++) it[i].val = it[i].val * 0.5f + 0.15f;
        add(200u, 1, it, 11, right >= 10);
        add(201u, 1, VM_SIG[1].it, 3, 0);
        add(202u, 1, VM_SIG[1].it + 3, 3, 0);
        begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
        assert(M.nkind[0] == (right >= 10 ? 2u : 1u) && M.nkind[1] == 1u && zeros() == npermit && (int)writes == npermit);
        assert(right >= 10 || has("so it is left alone: effect 200"));
        assert(has("dark edges: only 3 of 6"));
    }
}
static void t_turn(void) {                      /* 7: a call is short, whatever is in the memory */
    uint64_t worst = 0u, fake = TABLE + 0x700000u;
    uint32_t k = 0u;
    GAME;
    for (uint32_t i = 0u; i < 0x200000u; i += 4u) { uint32_t h = rnd() | 0x01000000u; memcpy(at(fake + i, 4u), &h, 4u); }
    for (uint32_t o = 0u; o + 16u <= VM_WIN; o += 16u) if (VM_RVA_LIST_LO + o != (LIST_AT & ~15u) && VM_RVA_LIST_LO + o != (LIST_AT & ~15u) + 16u) {
        uint32_t n = 100u + o % 64u; uint64_t p = fake + o * 64ull;
        memcpy(at(BASE + VM_RVA_LIST_LO + o + 4u, 4u), &n, 4u); memcpy(at(BASE + VM_RVA_LIST_LO + o + 8u, 8u), &p, 8u);
    }
    io.us = clk;
    begin(VM_WANT_LOOK);
    until(VM_LOOKED, 60000u);
    worst = M.us_max;
    /* the hostile pieces of the review: 272 KiB of nothing but the first variable, and of repeated lists */
    static const uint16_t P[4][6] = { { 746, 746, 746, 746, 746, 746 }, { 746, 749, 750, 746, 749, 750 }, { 711, 712, 713, 733, 734, 735 }, { 711, 711, 712, 712, 713, 713 } };
    game_at(1, ROW, 900u, 0u, -9, -9, 7u);
    for (uint32_t i = 0u; i < 4u * 0x44000u; i += 2u) memcpy(at(TABLE + 0x1000000u + i, 2u), &P[i / 0x44000u][(i / 2u) % 6u], 2u);
    begin(VM_WANT_LOOK);
    while (M.state == VM_GLOBALS) turns(50u);
    M.at = TABLE + 0x1000000u; M.nz = 1u; M.z = 0u; M.zlo[0] = M.at; M.zhi[0] = M.at + 4u * 0x44000u; M.total = M.zhi[0] - M.at; M.done = 0u; M.us_max = 0u;
    for (; M.state == VM_SWEEP && k < 20000u; k++) turns(50u);
    assert(M.state != VM_SWEEP);
    if (M.us_max > worst) worst = M.us_max;
    printf("  longest turn on this machine: %llu.%llu ms; hostile megabyte in %u turns; at most %u KiB read per turn\n", (unsigned long long)(worst / 1000u), (unsigned long long)(worst / 100u % 10u), k, turn_most >> 10);
    assert(worst < (getenv("SLOW") ? 60000u : 8000u) && turn_most < 1100u * 1024u);
    io.us = NULL;
    strcpy(said, "");
}
static void t_status(void) {                    /* 8: found and changed are two numbers; and which of the three is at work */
    char j[640];
    GAME;
    begin(VM_WANT_NOTHING);
    vm_want(&M, VM_WANT_OFF, VM_KIND_V, T); until(VM_WATCH, 20000u); turns(1100u);
    assert(vm_json(&M, "", j, sizeof(j)) < (int)sizeof(j) - 100);
    assert(strstr(j, "\"found\":[1,1],\"changed\":[1,0]") && strstr(j, "\"in\":3") && strstr(j, "\"now\":[0.263,3.00,1.00,3.00,3.00,1.00,3.00,0.68,0.83,1.08]"));
    assert(zeros() == 2);
    vm_want(&M, VM_WANT_OFF, VM_KIND_E, T); turns(300u);
    assert(zeros() == 2 && M.hit[0].ours + M.hit[1].ours == 1);
    vm_want(&M, VM_WANT_NOTHING, 3, T); turns(300u); assert(same() == npermit);
    /* the quiet search saw only the edges: "Quitar" does not call that done, it searches */
    game_at(1, ROW, 900u, LIST_AT, -9, 40, 5u);
    begin(VM_WANT_LOOK); until(VM_LOOKED, 20000u);
    vm_want(&M, VM_WANT_OFF, VM_KIND_V, T); until(VM_NONE, 20000u);
    assert(writes == 0u && M.sweeps == 0u && !strcmp(vm_state_name(&M), "not_found"));     /* the form is known, so it is not in the list */
    vm_want(&M, VM_WANT_OFF, VM_KIND_E, T); until(VM_WATCH, 20000u); assert(zeros() == npermit);
    vm_want(&M, VM_WANT_OFF, VM_KIND_V, T); until(VM_NONE, 20000u); assert(same() == npermit);
    puts(j);
    { float f = 0.4f, z = 0.0f; memcpy(at(BASE + VM_RVA_FRAME + 706u * 4u, 4u), &f, 4u); memcpy(at(BASE + VM_RVA_FRAME + 746u * 4u, 4u), &z, 4u); }
    vm_look_now(&M); vm_json(&M, "", j, sizeof(j));
    assert(strstr(j, "\"in\":6"));
}
static void t_rain(void) {                      /* 9: the rain effect far down the list; a list without it is refused, and the log says so */
    static const uint32_t R[] = { 0u, 56u, 57u, 70u, 640u, 899u };
    for (uint32_t i = 0u; i < 6u; i++) {
        uint32_t h = VM_RAIN, x = 0x7b1234f1u;
        GAME;
        memcpy(at(LIST + 5u * ROW, 4u), &x, 4u); memcpy(at(LIST + R[i] * ROW, 4u), &h, 4u);
        begin(VM_WANT_LOOK); until(VM_LOOKED, 20000u);
        assert(M.rows == 900u && M.sweeps == 0u && M.nkind[0] == 1u);
    }
    GAME;
    { uint32_t x = 0x7b1234f1u; memcpy(at(LIST + 5u * ROW, 4u), &x, 4u); }
    begin(VM_WANT_LOOK);
    while (M.state == VM_GLOBALS) turns(50u);
    assert(M.state == VM_SWEEP && has("no rain effect in it"));
    /* not where it was expected: the four floats that follow it give it away */
    game_at(1, ROW, 900u, 0x0c123454u, 333, 40, 5u);
    begin(VM_WANT_LOOK); until(VM_LOOKED, 60000u);
    assert(M.nnear[0] == 0u && M.nnear[1] == 0u);
    assert(M.rows == 900u && M.list_rva == 0x0c123454u && M.sweeps == 0u && M.nkind[0] == 1u);
}
static void t_liar(void) {                      /* a read that says "fine" and copies nothing */
    GAME;
    begin(VM_WANT_LOOK);
    liar = blk[0]; liar_n = 64u;
    until(VM_LOOKED, 20000u);
    assert(M.nkind[0] == 0u && M.nkind[1] == 1u && M.lies >= 1u);
    liar = 0u;
    GAME;
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
    liar = BASE + LIST_AT; liar_n = 12u; turns(30000u);         /* the header cannot be read: nothing is decided from it */
    assert(M.state == VM_WATCH && zeros() == npermit);
    liar = 0u;
}
static void t_write(void) {                     /* one failure: all back, and the second time it works; read-only: never */
    GAME;
    begin(VM_WANT_OFF); fail_at = 3;
    while (M.wfails == 0u) turns(50u);
    assert(same() == npermit);
    until(VM_WATCH, 30000u);
    assert(zeros() == npermit);
    GAME;
    begin(VM_WANT_LOOK); until(VM_LOOKED, 20000u); prot_heap = 1;
    vm_want(&M, VM_WANT_OFF, 3, T); turns(60000u);
    assert(writes == 0u && same() == npermit && !strcmp(vm_state_name(&M), "write"));
    prot_heap = 3;
    /* the memory is used for something else now: no write, not even to restore */
    GAME;
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u);
    memset(at(blk[0], 256u), 0x33, 256u);
    { uint32_t w = writes; vm_want(&M, VM_WANT_NOTHING, 3, T); turns(8000u); assert(M.state == VM_IDLE && (int)(writes - w) == npermit - 2 && has("no longer where they were")); }
}
static void t_quiet(void) {                     /* by itself: reads only, once per game, at half the speed, and not all of the memory */
    uint64_t b0;
    game_at(1, ROW, 900u, 0u, -9, -9, 7u);
    begin(VM_WANT_LOOK);
    b0 = rbytes;
    until(VM_NONE, 400000u);
    assert(writes == 0u && !strcmp(vm_state_name(&M), "not_found") && rbytes - b0 < 300ull << 20 && M.took_ms * (VM_RATE_QUIET / 1000u) >= (rbytes - b0) * 9u / 10u);
    printf("  by itself, without the list: %llu MiB in %llu s\n", (unsigned long long)((rbytes - b0) >> 20), (unsigned long long)(M.took_ms / 1000u));
    b0 = rbytes; turns(600000u);
    assert(rbytes == b0);
    vm_want(&M, VM_WANT_NOTHING, 3, T); vm_want(&M, VM_WANT_LOOK, 3, T); turns(1000u);
    assert(rbytes == b0);
    vm_detach(&M);
    assert(in_file(BIN, at(BASE + VM_RVA_LIST_LO, 4096u), 4096u));
    /* the samples: every 2 s, to the file once a minute, and a new search does not lose them */
    GAME;
    begin(VM_WANT_LOOK); until(VM_LOOKED, 20000u);
    for (uint32_t i = 0u; i < 1400u; i++) { T += 50u; vm_tick(&M, T, 1800000000u + i / 20u); }
    { uint32_t s = 1800000010u, had = M.kept_bytes; assert(in_file(BIN, &s, 4u)); vm_want(&M, VM_WANT_OFF, 3, T); vm_want(&M, VM_WANT_NOTHING, 3, T); M.looked = 0; vm_restart(&M, T); until(VM_LOOKED, 20000u); assert(in_file(BIN, &s, 4u) && M.kept_bytes > had - 65536u); }
}
static void t_held(void) {                      /* the game ends within a minute of the change: next time nothing is touched until the user asks again */
    GAME;
    begin(VM_WANT_OFF); until(VM_WATCH, 20000u); turns(5000u); vm_detach(&M);
    GAME;
    vm_attach(&M, &io, 78u, BASE, SAV, BIN, T); vm_want(&M, VM_WANT_OFF, 3, T); turns(60000u);
    assert(M.state == VM_HELD && writes == 0u);
    vm_want(&M, VM_WANT_NOTHING, 3, T); turns(200u); vm_want(&M, VM_WANT_OFF, 3, T); until(VM_WATCH, 20000u);
    assert(zeros() == npermit);
    turns(70000u); vm_detach(&M);               /* it lasted: the next game is changed as soon as it is there */
    GAME;
    vm_attach(&M, &io, 79u, BASE, SAV, BIN, T); vm_want(&M, VM_WANT_OFF, 3, T); until(VM_WATCH, 20000u);
    assert(zeros() == npermit);
}
static void t_sweep(void) {                     /* without the list: every form, with a hole in the memory and across the edges of the pieces */
    for (int fo = 0; fo < FORMS; fo++) {
        game_at(fo, ROW, 900u, 0u, 333, 40, 40u + (uint32_t)fo);
        begin(VM_WANT_LOOK); hole = TABLE - 0x300000u;
        until(VM_LOOKED, 400000u);
        if (!(M.nkind[0] == 1u && writes == 0u && M.holes)) { printf("form %d: %u %u\n%s", fo, M.nkind[0], M.nkind[1], said); assert(0); }
    }
    for (int d = -160; d < 160; d += 4) {
        uint64_t va = TABLE + 0x1000000u + (VM_BUF - 2u * VM_OVERLAP) + (uint64_t)(int64_t)d;
        game_at(1, ROW, 9u, 0u, -9, -9, 77u);
        put(va, 1, VM_SIG[0].it, 11, 0);
        begin(VM_WANT_LOOK);
        M.state = VM_SWEEP; M.nz = 1u; M.zlo[0] = M.at = TABLE + 0x1000000u; M.zhi[0] = M.at + 0x100000u;
        until(VM_LOOKED, 20000u);
        assert(M.nkind[0] == 1u && M.hit[0].vala == va + 4u);
    }
}
/* ---- the gradient of the weathers ---- */
#define WX (TABLE + 0x2800000u)
static struct vg G;
static const char *GSAV = "./t_degradado.sav";
static uint8_t *cell(uint64_t t, uint32_t slot, uint32_t k, uint32_t var) { return at(t + (uint64_t)slot * VG_SLOT + VG_HEAD + k * VG_STRIDE + var * 2u, 2u); }
static void w16(uint8_t *p, float v) { uint16_t h = half(v / 2.0f); memcpy(p, &h, 2u); }
static void weather(uint64_t t, uint32_t slot, uint32_t hash) {  /* 706 is 0.5 by day, and that may become 1; 1.5 at night, and that may not */
    static const uint16_t ONE[] = { 692, 698, 707, 709, 714, 715, 716, 717, 718, 719, 720, 721, 722, 726, 727, 728, 729, 730, 731, 742, 747, 748 };
    uint8_t *h = at(t + (uint64_t)slot * VG_SLOT, VG_SLOT);
    uint64_t p = HEAP + 0x1000u;
    uint16_t n[2] = { 74, 74 };
    memset(h, 0, VG_SLOT);
    memcpy(h, &p, 8u); memcpy(h + 8, n, 4u); memcpy(h + VG_HASH, &hash, 4u);
    for (uint32_t k = 0u; k < VG_SAMPLES; k++) {
        for (uint32_t i = 0u; i < 1411u; i++) w16(cell(t, slot, k, i), (float)(rnd() % 9u) / 4.0f);
        for (uint32_t i = 710u; i < 746u; i++) w16(cell(t, slot, k, i), 0.0f);
        for (uint32_t i = 0u; i < sizeof(ONE) / 2u; i++) w16(cell(t, slot, k, ONE[i]), 1.0f);
        w16(cell(t, slot, k, 702u), 0.5f); for (uint32_t i = 723u; i < 726u; i++) w16(cell(t, slot, k, i), 0.5f);
        w16(cell(t, slot, k, 704u), k % 13u > 2u ? 1.5f : 0.5f); w16(cell(t, slot, k, 705u), 0.8f);
        w16(cell(t, slot, k, 706u), k % 13u > 2u ? 0.5f : k == 0u ? 1.0f : 1.5f);
        if (k % 13u > 2u) allow(t + (uint64_t)slot * VG_SLOT + VG_HEAD + k * VG_STRIDE + 706u * 2u, 2);
    }
}
static void weathers(uint64_t t, uint32_t n) {
    uint64_t room = 64u;
    memset(at(t - 8u, VG_LEN + 8u), 0, VG_LEN + 8u);
    memcpy(at(t - 8u, 8u), &room, 8u);
    for (uint32_t c = 0u; c < n; c++) weather(t, c, 0xa5000000u | (rnd() & 0xffffffu) | 0x15u);
    memcpy(at(BASE + VM_RVA_TABLE, 8u), &t, 8u);
}
static void live(uint32_t var, float v) { memcpy(at(BASE + VM_RVA_FRAME + var * 4u, 4u), &v, 4u); }
static void gturns(uint32_t ms) { for (uint64_t end = T + ms; T < end;) { T += 50u; vg_tick(&M, &G, T); } }
static int ones(void) { int n = 0; for (int i = 0; i < npermit; i++) n += vm_u16(at(permit[i].va, 2u)) == VG_ONE; return n; }
static void sky(int want) { remove(GSAV); remove(SAV); vm_attach(&M, &io, 77u, BASE, SAV, NULL, T); vg_attach(&M, &G, GSAV, T); T += 100u; vg_want(&M, &G, want, T); }
static void t_gradient(void) {
    uint32_t w, r0;
    uint64_t b0;
    game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
    sky(VM_WANT_LOOK); gturns(3000u);
    assert(G.state == VG_LOOKED && G.loaded == 25u && G.n == 25u * 20u && writes == 0u && same() == npermit && has("in 500 of 650 cells"));
    vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u);
    assert(G.state == VG_WATCH && ones() == npermit && (int)writes == npermit && G.changed == 500u);
    { char j[160]; vg_json(&G, j, sizeof(j)); assert(!strcmp(j, ",\"grad\":{\"state\":\"applied\",\"weathers\":25,\"found\":500,\"changed\":500,\"mark\":1}")); }
    w = writes; r0 = reads; b0 = rbytes; gturns(600000u);
    { char j[160]; vg_json(&G, j, sizeof(j)); assert(!strstr(j, "mark")); }            /* a minute later it has gone well */
    printf("  watching: %.1f reads and %.0f bytes per second\n", (reads - r0) / 600.0, (double)(rbytes - b0) / 600.0);
    assert(writes == w);
    weather(WX, 7u, 0x6b1234f1u); live(706u, 0.6f);     /* another weather in a place: seen on the screen */
    gturns(16000u); live(706u, 1.0f);
    assert(ones() == npermit);
    weather(WX, 30u, 0x6b1234f3u);                      /* one more, not on the screen yet: in its turn */
    gturns(200000u);
    assert(ones() == npermit && G.loaded == 26u);
    vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u);
    assert(same() == npermit && G.state == VG_OFF && access(GSAV, F_OK) != 0);
    /* a place with numbers this version does not know is left alone, and so is everything when there are many */
    game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
    for (uint32_t v = 726u; v < 732u; v++) w16(cell(WX, 24u, 11u, v), 0.7f);
    sky(VM_WANT_OFF); gturns(4000u);
    assert(G.state == VG_WATCH && ones() == 24 * 20 && G.odd == 1u);
    for (uint32_t c = 10u; c < 25u; c++) for (uint32_t v = 726u; v < 732u; v++) w16(cell(WX, c, 11u, v), 0.7f);
    vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u); w = writes;
    assert(same() == npermit);
    vg_want(&M, &G, VM_WANT_OFF, T); gturns(100000u);
    assert(writes == w && !strcmp(vg_state_name(&G), "unknown") && has("does not look as expected"));
    /* not a table at all; memory that cannot be written; reads that copy nothing */
    for (int i = 0; i < 4; i++) {
        uint64_t bad = i == 0 ? HEAP + HEAPN - 0x10000u : i == 1 ? 0x500000010ull : TABLE + 0x700000u;
        game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
        if (i < 3) memcpy(at(BASE + VM_RVA_TABLE, 8u), &bad, 8u); else prot_heap = 1;
        sky(VM_WANT_OFF); gturns(100000u);
        assert(writes == 0u && G.state != VG_WATCH && bad_reads == 0u);
    }
    game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
    liar = WX + 3u * VG_SLOT + 5u * VG_STRIDE; liar_n = VG_STRIDE;
    sky(VM_WANT_OFF); gturns(4000u);
    assert(ones() == 24 * 20 && G.odd == 1u);
    /* the table moves: the new one is changed, the old one is not touched any more */
    game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
    sky(VM_WANT_OFF); gturns(4000u);
    npermit = 0; weathers(WX + 0x800000u, 20u); w = writes; gturns(8000u);
    assert(ones() == npermit && npermit == 400 && writes - w == 400u && G.table == WX + 0x800000u);
    /* one write fails: again. All fail: put back */
    game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
    fail_at = 77; sky(VM_WANT_OFF); gturns(20000u);
    assert(ones() == npermit && G.state == VG_WATCH);
    vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u); w = writes;
    stuck = permit[300].va; vg_want(&M, &G, VM_WANT_OFF, T); gturns(30000u);
    assert(same() == npermit && !strcmp(vg_state_name(&G), "write_failed") && writes > w);
    stuck = 0u; vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(1000u);
    /* the game changes a cell between our look and our write: its new value is the one that comes back */
    { uint8_t *p = cell(WX, 24u, 25u, 706u);
      vg_want(&M, &G, VM_WANT_OFF, T); while (G.state != VG_WRITE) gturns(50u);
      w16(p, 0.3f); gturns(10000u); assert(ones() == npermit);
      vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u);
      assert(vm_u16(p) == half(0.15f) && same() == npermit - 1); w16(p, 0.5f); }
    /* no table for a while (loading), and "Original" chosen just then; a place that cannot be read for a while */
    { uint64_t none = 0u, t = WX;
      vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u); assert(ones() == npermit);
      memcpy(at(BASE + VM_RVA_TABLE, 8u), &none, 8u); live(706u, 0.5f); gturns(200000u); live(706u, 1.0f);
      vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(60000u); assert(ones() == npermit);
      memcpy(at(BASE + VM_RVA_TABLE, 8u), &t, 8u); gturns(6000u); assert(same() == npermit);
      vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u); assert(ones() == npermit);
      liar = WX + 3u * VG_SLOT; liar_n = VG_SLOT; vg_pass(&G, T); gturns(4000u); liar = 0u; assert(G.n == 500u);
      memcpy(at(BASE + VM_RVA_TABLE, 8u), &none, 8u); vg_pass(&G, T); gturns(4000u); memcpy(at(BASE + VM_RVA_TABLE, 8u), &t, 8u); gturns(20000u);
      assert(G.state == VG_WATCH && G.changed == 500u);
      vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u); assert(same() == npermit); }
    /* 63 places instead of 64: some other table */
    { uint64_t room = 63u; memcpy(at(WX - 8u, 8u), &room, 8u); w = writes; vg_want(&M, &G, VM_WANT_OFF, T); gturns(100000u); assert(writes == w);
      room = 64u; memcpy(at(WX - 8u, 8u), &room, 8u); gturns(70000u); assert(ones() == npermit); vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u); }
    /* another daemon in the same game, off: it puts back; the game that ends within a minute: hands off next time */
    vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u); assert(ones() == npermit);
    vm_attach(&M, &io, 77u, BASE, SAV, NULL, T); vg_attach(&M, &G, GSAV, T); gturns(3000u);
    assert(same() == npermit);
    vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u); assert(ones() == npermit);
    vm_attach(&M, &io, 77u, BASE, SAV, NULL, T); vg_attach(&M, &G, GSAV, T); vg_want(&M, &G, VM_WANT_OFF, T); w = writes; gturns(4000u);
    assert(ones() == npermit && writes == w && G.state == VG_WATCH && G.changed == 500u);
    game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 25u);
    vm_attach(&M, &io, 78u, BASE, SAV, NULL, T); vg_attach(&M, &G, GSAV, T); vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u);
    assert(!strcmp(vg_state_name(&G), "held") && writes == 0u);
    /* that it was left alone is said once, on the TV; the games after it are left alone too, until he asks */
    assert(vg_next_held(GSAV) && vg_untold(&G)); vg_told(&G); assert(!vg_untold(&G) && vg_next_held(GSAV));
    vm_attach(&M, &io, 79u, BASE, SAV, NULL, T); vg_attach(&M, &G, GSAV, T); vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u);
    assert(!strcmp(vg_state_name(&G), "held") && writes == 0u && !vg_untold(&G) && vg_next_held(GSAV));
    vg_want(&M, &G, VM_WANT_NOTHING, T); vg_want(&M, &G, VM_WANT_OFF, T); gturns(4000u); assert(ones() == npermit);
    /* dark on the screen although the table asks for nothing: said once, and looked at ever more seldom */
    live(706u, 0.5f); r0 = reads; gturns(1200000u);
    assert(has("an effect on top of the weather does") && writes == (uint32_t)npermit && reads - r0 < 12000u);
    { char *a = strstr(said, "an effect on top"); assert(!strstr(a + 1, "an effect on top")); }
    if (getenv("REAL")) {                               /* the table that was read on the console */
        FILE *f = fopen(getenv("REAL"), "rb"); size_t n; uint32_t c;
        game_at(1, ROW, 9u, 0u, -9, -9, 5u); npermit = 0; weathers(WX, 0u);
        n = f ? fread(at(WX, VG_LEN), 1, VG_LEN, f) : 0u; if (f) fclose(f);
        for (c = 0u; c * VG_SLOT < n; c++) for (uint32_t k = 0u; k < VG_SAMPLES; k++) if (vm_u16(cell(WX, c, k, 706u)) < VG_ONE) allow((uint64_t)(cell(WX, c, k, 706u) - H) + HEAP, 2);
        sky(VM_WANT_OFF); gturns(4000u);
        printf("  the real table: %u weathers, %u unknown, %u cells changed of %d\n", G.loaded, G.odd, G.changed, npermit);
        assert(G.loaded == c && !G.odd && ones() == npermit);
        vg_want(&M, &G, VM_WANT_NOTHING, T); gturns(3000u); assert(same() == npermit);
    }
    remove(GSAV);
}
int main(int argc, char **argv) {
    static const struct { const char *name; void (*f)(void); } C[] = {
        { "every form and size, once, and back", t_all_forms }, { "1 not mapped, and no map", t_not_mapped }, { "2 many of one kind", t_many },
        { "3 a failure teaches", t_teaches }, { "4 the list grows, moves, goes", t_reload }, { "5 loading for minutes", t_loading },
        { "6 only what is certain", t_certain }, { "7 the length of a turn", t_turn }, { "8 found and changed", t_status }, { "9 where the rain is", t_rain },
        { "10 reads that copy nothing", t_liar }, { "11 writes that fail", t_write }, { "12 by itself", t_quiet }, { "13 after a quick end", t_held }, { "14 without the list", t_sweep }, { "15 the gradient of the weathers", t_gradient } };
    int one = argc > 1 ? atoi(argv[1]) : -1;
    H = calloc(1, HEAPN); D = calloc(1, DATA_N);
    assert(H && D);
    for (int i = 0; i < (int)(sizeof(C) / sizeof(C[0])); i++) if (one < 0 || one == i) { clock_t t = clock(); fflush(stdout); C[i].f(); printf("ok %s (%.1f s)\n", C[i].name, (double)(clock() - t) / CLOCKS_PER_SEC); }
    remove(SAV); remove(BIN); remove("./t_bordes.sav.tmp"); remove("./t_vineta.bin.tmp");
    free(H); free(D);
    puts("vt_vigmod.h, vt_viggrad.h: all good");
    return 0;
}
