/* Host self-check for vt_look.h over a pretend game that works like the real one as far as it is known: every frame it writes the first array
 * anew from the second one, calls the runtime, which calls the upscaler through the pointer in our page, and reads the numbers of the
 * post effects after it (or, with early = 1, before it). The 143 bytes themselves run when this is built for x86-64. From src/:
 * cc -arch x86_64 -Wall -Wextra -Werror -O1 -DHOST_TEST -Icore -Ifg -Ivt tests/test_look.c core/build_profile.c vt/vt_timecycle.c -lm && ./a.out */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "vt_look.h"

#define ARENA 0x400000000ull
#define BASE  ARENA
#define DATA  (ARENA + 0x0e800000ull)
#define CODEP (DATA + 0x10000ull)
#define CODE  (CODEP + 0xa00ull)
#define HEAPV (DATA + 0x20000ull)
#define TOTAL 0x0e840000ull
#define FILEN "./colores.sav"
static float *first, *second, seen[LK_VARS];
static uint64_t clockms, frame, ups, wfail_at, writes, wcode;
static int early, dead, lie, far, noup, twice, land;      /* land: a write that is refused lands all the same */
static struct lk L;
static struct vt_shm S;
static char last_log[400];
static uint64_t params[8];

static void *upscaler(void *out, void *ctx, void *p) { assert(out == (void *)1 && ctx == (void *)2 && p == params); ups++; return (void *)3; }
static uint64_t *q(uint64_t va) { return (uint64_t *)(uintptr_t)va; }
#if !defined(__x86_64__)
static void mirror(struct lk_page *g, void *p) {    /* the same as the code, for a machine that cannot run it */
    if (p) g->obj = ((uint64_t *)p)[6];
    g->calls++;
    if (g->pub <= 1u) for (uint32_t i = 0; i < LK_N; i++) {
        struct lk_ent *e = &g->tab[g->pub][i]; uint32_t b; float x;
        if (e->off - 1u >= 5643u) continue;
        memcpy(&b, (char *)(uintptr_t)g->arr + e->off, 4); if (b == g->last[LK_N - 1u - i]) continue;
        memcpy(&x, &b, 4); x = x * e->mul + e->add; x = x > e->lo ? x : e->lo; x = x < e->hi ? x : e->hi; memcpy(&b, &x, 4); b = (b & ~255u) | 0x5au;
        memcpy((char *)(uintptr_t)g->arr + e->off, &b, 4); g->last[LK_N - 1u - i] = b; g->hits++;
    }
}
#endif
static void runtime(void) {                         /* what our runtime does: whatever the pointer names */
    uint64_t fn = *q(DATA + LK_PTR_OFF);
    if (fn == BASE + vt_profile_get()->taa2u_exec_rva) { upscaler((void *)1, (void *)2, params); return; }
    assert(fn == CODE - LK_BELOW);
#if defined(__x86_64__)
    assert(((void *(*)(void *, void *, void *))(uintptr_t)fn)((void *)1, (void *)2, params) == (void *)3);
#else
    mirror((struct lk_page *)(uintptr_t)(DATA + LK_PAGE_OFF), params); upscaler((void *)1, (void *)2, params);
#endif
}
static void step(void) {                            /* one frame, 33 ms */
    frame++; clockms += 33u;
    second[801] = -12.9f + 0.1f * sinf((float)frame / 700.0f);
    memcpy(first, second, LK_VARS * 4u);
    if (early) memcpy(seen, first, sizeof(seen));
    if (!noup) runtime();
    if (!noup && twice) { runtime(); runtime(); }    /* the upscaler again before the game has written its numbers anew */
    if (!early) memcpy(seen, first, sizeof(seen));
}
static int rd(void *c, uint64_t va, void *o, uint32_t n) {
    (void)c; if (dead) return -1; if (lie) return 0;
    assert(va >= ARENA && va + n <= ARENA + TOTAL); far += va >= HEAPV;
    memcpy(o, q(va), n); return 0;
}
static int wr(void *c, uint64_t va, const void *i, uint32_t n) {
    (void)c; writes++; if (dead || (writes == wfail_at && !land)) return -1;
    assert((va >= DATA + LK_PAGE_OFF && va + n <= DATA + LK_PAGE_OFF + 0x400u) || (va == DATA + LK_PTR_OFF && n == 8u));       /* and nowhere else, never into the game's numbers */
    memcpy(q(va), i, n); return writes == wfail_at ? -1 : 0;
}
static int wc(void *c, uint64_t va, const void *i, uint32_t n) {
    (void)c; wcode++; writes++; if (dead || writes == wfail_at) return -1;
    assert(va == CODE - LK_BELOW && n == sizeof(LK_CODE));
    assert(mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_WRITE) == 0);
    memcpy(q(va), i, n);
    assert(mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_EXEC) == 0);
    return 0;
}
static void lg(void *c, const char *l, const char *t) { (void)c; snprintf(last_log, sizeof(last_log), "%s %s", l, t); if (getenv("VER")) printf("  %6llu %s\n", (unsigned long long)clockms, last_log); }
static const struct lk_io IO = { rd, wr, wc, lg, 0 };
static uint32_t pid = 7;
static float swung;      /* the most the exposure differed from the game's: nothing may move it by itself */
static void daemon_new(void) { lk_attach(&L, &IO, pid, BASE, DATA, FILEN); }
static void game(void) {
    uint32_t t[8] = { 0 };
    uint64_t m[3] = { 0x3147464d4f585456ull, CODE, DATA }, va = HEAPV + 0x800;
    pid++; early = dead = lie = noup = 0; wfail_at = 0; writes = 0;
    mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_WRITE);
    memset(q(CODEP), 0, 0x4000); memset(q(CODEP), 0x90, 337); memset(q(CODE), 0x90, 0x3600 - 14);
    mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_EXEC);
    memset(q(DATA), 0x77, 0x4000); memcpy(q(DATA + 0x18), m, sizeof(m)); *q(DATA + LK_PTR_OFF) = BASE + vt_profile_get()->taa2u_exec_rva;
    for (uint32_t i = 0; i < LK_VARS; i++) second[i] = 1.0f;
    second[702] = second[723] = second[724] = second[725] = 0.5f;
    second[653] = 0.15f; second[746] = 0.26f; second[688] = second[689] = second[690] = second[799] = 0.0f; second[801] = -12.9f; second[802] = 6.0f;
    memset(q(HEAPV), 0, 0x1000);
    params[6] = HEAPV + 0x100; *q(HEAPV + 0x128) = HEAPV + 0x200; *q(HEAPV + 0x218) = HEAPV + 0x300;
    t[0] = (uint32_t)(va >> 8); t[1] = (uint32_t)(va >> 40) | 77u << 20; memcpy(q(HEAPV + 0x300), t, 32);
    memcpy(first, second, LK_VARS * 4u);
    daemon_new();
}
static void ask(float sat, float ex, float bloom, float temp) {
    struct vt_sliders s; vt_sliders_defaults(&s); s.saturation = sat; s.exposure = ex; s.bloom = bloom; s.color_temp = temp;
    vt_build_shm(&S, 0, &s, 1.0f);
}
static int playing = 1, may = 1, bands;      /* bands: dark_edges=1 */
static void run(uint32_t ms) { for (uint64_t e = clockms + ms; clockms < e;) { step(); swung = fmaxf(swung, fabsf(seen[799])); lk_want(&L, &S, bands); lk_tick(&L, clockms, playing, may); } }
static int near_(float a, float b) { return fabsf(a - b) <= 4e-5f * fmaxf(1.0f, fabsf(b)); }
static int has(void) { return access(FILEN, F_OK) == 0; }
static void stock(void) { step(); for (uint32_t i = 0; i < LK_VARS; i++) assert(memcmp(&seen[i], &second[i], 4) == 0); }

int main(void) {
    assert(mmap((void *)(uintptr_t)ARENA, TOTAL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0) == (void *)(uintptr_t)ARENA);
    for (size_t i = 0; i < vt_profile_count(); i++) if (vt_profile_by_index(i)->vt_tc_var_count == LK_VARS) vt_profile_set(vt_profile_by_index(i));
    assert(vt_profile_get()->vt_tc_update_rva == LK_RVA_ARR);
    first = (float *)(uintptr_t)(BASE + LK_RVA_ARR); second = (float *)(uintptr_t)(BASE + LK_RVA_ARR + 0x1700u);
#if defined(__x86_64__)
    {   /* the game's upscaler is reached with a jump from its own place */
        uint8_t j[12] = { 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0 }; uint64_t f = (uint64_t)(uintptr_t)upscaler, at = BASE + vt_profile_get()->taa2u_exec_rva;
        memcpy(j + 2, &f, 8); memcpy(q(at), j, 12); assert(mprotect((void *)(uintptr_t)(at & ~0xfffull), 0x2000, PROT_READ | PROT_EXEC) == 0);
    }
#endif
    remove(FILEN);
    /* 1. Original: nothing is written, ever */
    game(); ask(1, 0, 1, 0); run(20000); assert(writes == 0 && !has() && L.state == LK_OFF); stock();
    /* 2. colour, exposure and glow: in, proven, right, and the game's side of the array is never touched */
    game(); ask(1.4f, 0.5f, 2.0f, 0.5f); run(1000); assert(L.state == LK_ON && has() && near_(seen[659], 1.4f) && near_(seen[653], 0.3f) && near_(seen[684], 1.1f) && near_(seen[686], 0.9f));
    assert(near_(seen[799], 0.5f) && near_(seen[801], second[801] + 0.5f) && near_(seen[802], 6.5f) && second[659] == 1.0f && second[799] == 0.0f);
    assert(lk_trial(&L, clockms));
    for (int i = 0; i < 400; i++) { run(33); assert(near_(seen[799], 0.5f)); }      /* what he asked for, from the first frame on, and never moved to measure */
    for (int i = 0; i < 300; i++) { step(); assert(near_(seen[659], 1.4f) && near_(seen[653], 0.3f)); }       /* the same in every frame: nothing piles up */
    for (uint32_t i = 0; i < LK_VARS; i++) { int ours = 0; for (uint32_t k = 0; k < LK_NVAR; k++) ours |= LK_VAR[k] == i; if (!ours) assert(seen[i] == second[i]); }
    twice = 1; for (int i = 0; i < 50; i++) { step(); assert(near_(seen[659], 1.4f) && near_(seen[653], 0.3f) && near_(seen[801], second[801] + 0.5f)); } twice = 0;
    /* a number of the game that becomes exactly what ours was is still taken for the game's */
    second[653] = 0.3f; step(); assert(near_(seen[653], 0.6f)); second[653] = 0.15f;
    /* 3. another value at once; Original gives everything back, and the pointer */
    { uint32_t was = L.pub; ask(0, 0, 1, 0); run(300); assert(L.pub == !was); }     /* never the table that a frame may be reading */
    assert(near_(seen[659], 0.0f) && seen[653] == 0.15f && seen[684] == 1.0f && seen[799] == 0.0f);
    run(60000); assert(L.settled && has() && !lk_trial(&L, clockms));
    { char j[160]; assert(lk_json(&L, 1, j, sizeof(j)) < 100 && !strcmp(j, "{\"state\":\"on\",\"seen\":\"eye\",\"why\":0,\"n\":1,\"wait\":1}")); }
    ask(1, 0, 1, 0); run(700); assert(L.state == LK_OFF && *q(DATA + LK_PTR_OFF) == BASE + vt_profile_get()->taa2u_exec_rva); stock();
    ask(1.2f, 0, 1, 0); run(500); assert(L.state == LK_ON && near_(seen[659], 1.2f)); assert(wcode > 0);
    /* 4. a new daemon in the same game goes on, and can take it out */
    daemon_new(); run(500); assert(L.state == LK_ON && near_(seen[659], 1.2f));
    daemon_new(); ask(1, 0, 1, 0); run(1000); assert(L.state == LK_OFF); stock();
    /* 5. the next game: in, and the exposure stays the game's */
    ask(1.3f, 0, 1, 0); run(200); lk_closed(&L); game(); run(400); assert(L.state == LK_ON); for (int i = 0; i < 60; i++) { step(); assert(seen[799] == 0.0f); }
    /* 6. that game falls within the minute: the next one is left alone until he chooses again */
    game(); assert(L.state == LK_HELD); run(30000); assert(writes == 0); stock(); ask(1.35f, 0, 1, 0); run(300); assert(L.state == LK_ON && near_(seen[659], 1.35f));
    remove(FILEN);
    /* 7. a game that reads its numbers before the upscaler: nothing of it is on the screen, and Original takes it out */
    game(); early = 1; ask(1.4f, 0, 1, 0); run(40000); assert(L.state == LK_ON); stock(); ask(1, 0, 1, 0); run(1000); assert(L.state == LK_OFF); stock();
    remove(FILEN);
    /* 8. a mark of an earlier version, with "the picture does not take it" (2) in it: read, and that word means nothing any more */
    game(); ask(1.4f, 0, 1, 0); run(70000); assert(L.settled == 1); { struct lk_save s; FILE *f; assert(lk_load(FILEN, &s)); s.unused = 2u; s.sum = lk_sum(&s, offsetof(struct lk_save, sum)); f = fopen(FILEN, "wb"); assert(f && fwrite(&s, 1, sizeof(s), f) == sizeof(s)); fclose(f); }
    game(); run(500); assert(L.state == LK_ON && L.settled == 1 && near_(seen[659], 1.4f)); remove(FILEN);
    /* closed by the user, or given up, within the minute: the next game is not left alone for it */
    game(); ask(1.4f, 0, 1, 0); run(5000); lk_closed(&L); game(); assert(L.state == LK_OFF); run(500); assert(L.state == LK_ON); remove(FILEN);
    game(); ask(1.4f, 0, 1, 0); run(300); noup = 1; run(60000); assert(L.state == LK_FAIL && !has()); game(); assert(L.state == LK_OFF); remove(FILEN);
    /* 10. not while loading, not while something else is on trial, not into a place that is in use, not with another array */
    game(); playing = 0; run(5000); assert(writes == 0); playing = 1; may = 0; run(5000); assert(writes == 0); may = 1;
    mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_WRITE); *(uint8_t *)q(CODE - LK_BELOW + LK_ROOM - 1u) = 1; mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_EXEC);
    run(30000); assert(L.state == LK_FAIL && L.why == LK_W_ROOM && writes == 0); stock(); ask(1.5f, 0, 1, 0); run(300); assert(L.state == LK_OFF && L.fails == 1u); ask(1.4f, 0, 1, 0);      /* a new choice tries again */
    game(); for (int i = 700; i < 740; i++) second[i] = 9.0f; run(30000); assert(L.state == LK_FAIL && L.why == LK_W_ARRAY && writes == 0);
    game(); *q(DATA + LK_PTR_OFF) = CODE + 0x100; noup = 1; run(30000); assert(L.state == LK_FAIL && L.why == LK_W_PTR && writes == 0);
    game(); lie = 1; run(20000); assert(writes == 0);
    /* 11. every write that can fail, one after the other: the picture is the game's or what was asked, and Original always comes back */
    for (uint64_t k = 1; k < 28; k++) {
        remove(FILEN); game(); wfail_at = k % 14; land = k > 13; ask(1.4f, 0, 1, 0); run(25000); assert(near_(seen[659], 1.4f) || seen[659] == 1.0f);
        ask(1, 0, 1, 0); run(6000); stock(); assert(*q(DATA + LK_PTR_OFF) == BASE + vt_profile_get()->taa2u_exec_rva);
    }
    land = 0;
    /* 12. a full disk: no mark, no change */
    remove(FILEN); game(); L.file = "/nowhere/at/all"; ask(1.4f, 0, 1, 0); run(20000); assert(L.state == LK_FAIL); stock();
    /* 13. the menu, and the upscaler that stops coming */
    remove(FILEN); game(); ask(1.4f, 0, 1, 0); run(4000); playing = 0; run(8000); assert(L.state == LK_ON); playing = 1; run(14000); assert(L.state == LK_ON);
    noup = 1; run(12000); assert(L.state == LK_OFF && L.why == LK_W_CALLS); noup = 0; stock(); run(6000); assert(L.state == LK_ON); noup = 1; run(60000); assert(L.state == LK_FAIL); noup = 0; stock();
    /* 14. what is left out stays out: distances, stars, reflections, contrast */
    { struct lk_ent t[LK_N]; memset(&S, 0, sizeof(S)); S.count = 3; S.entries[0] = (struct vt_shm_entry){ 653, VT_MODE_ADD, 1.0f }; S.entries[1] = (struct vt_shm_entry){ 653, VT_MODE_MUL, 2.0f }; S.entries[2] = (struct vt_shm_entry){ 746, VT_MODE_SET, 0.0f };
      assert(lk_table(&S, 0, t) == 2 && t[0].mul == 2.0f && t[0].add == 2.0f && t[8].mul == 0.0f && t[8].add == 0.0f); }
    { struct lk_ent t[LK_N]; for (uint32_t p = 0; p < VT_PRESET_COUNT; p++) { struct vt_sliders s; vt_sliders_from_preset(&s, p); vt_build_shm(&S, p, &s, 0.7f); (void)lk_table(&S, 0, t);
        for (uint32_t i = 0; i < LK_N; i++) assert(!t[i].off || (t[i].off >= 653u * 4u && t[i].off <= 802u * 4u)); } }
    remove(FILEN);
    /* 15. the 18 bytes of the drawing size (vt_render.h: 0x9e0, and 0x9c0 .. 0x9ff its own) live next to ours, and stay as they are */
    game(); mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_WRITE); memset(q(CODEP + 0x9e0), 0xb8, 18); mprotect((void *)(uintptr_t)CODEP, 0x4000, PROT_READ | PROT_EXEC);
    ask(1.4f, 0, 1, 0); run(1000); assert(L.state == LK_ON && near_(seen[659], 1.4f)); for (uint32_t i = 0; i < 18; i++) assert(((uint8_t *)q(CODEP + 0x9e0))[i] == 0xb8);
    /* 16. the console itself falls, starts again and gives the game the same number: that one is left alone as well */
    game(); pid--; lk_attach(&L, &IO, pid, BASE + 0x4000u, DATA, FILEN); assert(L.state == LK_HELD);
    daemon_new(); assert(L.state == LK_OFF); remove(FILEN);      /* a new daemon in the very same game is not that */
    /* 18. what lasted its minute in an earlier game is not on trial again: in at once, also while something else is. Closed by the user before that it is; and other numbers are */
    game(); ask(1.4f, 0, 1, 0); run(70000); assert(L.settled == 1); game(); ask(1.4f, 0, 1, 0); may = 0; run(500);
    assert(L.state == LK_ON && L.settled == 1 && !lk_trial(&L, clockms) && !lk_asks(&L, clockms) && near_(seen[659], 1.4f)); may = 1;
    game(); ask(1.4f, 0, 1, 0); run(500); assert(L.settled == 1); game(); ask(1.4f, 0, 1, 0); run(500); assert(L.state == LK_ON && L.settled == 1);      /* a game that falls in its first minute is not blamed on it any more */
    game(); ask(1.5f, 0, 1, 0); may = 0; run(500); assert(L.state == LK_OFF && lk_asks(&L, clockms)); may = 1; run(500); assert(L.state == LK_ON && lk_trial(&L, clockms));
    lk_closed(&L); assert(L.settled == 2); game(); ask(1.5f, 0, 1, 0); run(500); assert(L.state == LK_ON && lk_trial(&L, clockms)); remove(FILEN);
    /* 19. the bands at the top and at the bottom: every key of the hours and every way between two of them */
    {
        static const float KEY[5][3] = { { 0.3f, 0.8f, 1.5f }, { 1.5f, 0.9f, 0.2f }, { 0.1f, 1.1f, 0.3f }, { 0.1f, 0.8f, 1.2f }, { 1.0f, 1.0f, 1.0f } };
        char j[160];
        #define HOUR(a, b, w) for (int v_ = 0; v_ < 3; v_++) second[704 + v_] = KEY[a][v_] * (1.0f - (w)) + KEY[b][v_] * (w)
        #define BANDS_OK() (seen[704] >= 1.0f && seen[706] >= 1.0f && near_(seen[704], fmaxf(1.0f, second[704])) && near_(seen[706], fmaxf(1.0f, second[706])) && seen[705] == second[705])
        game(); ask(1, 0, 1, 0); HOUR(1, 1, 0.0f); run(1000); assert(writes == 0 && seen[706] == 0.2f);       /* Original */
        bands = 1; may = 0; run(100); assert(lk_asks(&L, clockms) && writes == 0); may = 1; run(1000); assert(!lk_asks(&L, clockms) && L.state == LK_ON && has() && lk_trial(&L, clockms) && lk_bands(&L) && BANDS_OK() && near_(seen[704], 1.5f));
        lk_json(&L, 0, j, sizeof(j)); assert(!strcmp(j, "{\"state\":\"on\",\"seen\":\"eye\",\"why\":0,\"n\":0,\"bands\":1,\"mark\":1}"));
        for (int a = 0; a < 5; a++) for (int b = 0; b < 5; b++) for (int w = 0; w <= 20; w++) { HOUR(a, b, (float)w / 20.0f); step(); assert(BANDS_OK()); }
        for (uint32_t i = 0; i < LK_VARS; i++) if (i != 704u && i != 706u) assert(seen[i] == second[i]);        /* nothing else, and not the exposure either */
        twice = 1; HOUR(2, 2, 0.0f); for (int i = 0; i < 50; i++) { step(); assert(BANDS_OK()); } twice = 0;
        swung = 0; run(110000); assert(swung == 0.0f && BANDS_OK() && L.settled);
        lk_json(&L, 0, j, sizeof(j)); assert(!strcmp(j, "{\"state\":\"on\",\"seen\":\"eye\",\"why\":0,\"n\":0,\"bands\":1}"));
        /* a colour as well, and only the bands to Original: the colour stays; and the other way round */
        ask(1.4f, 0, 1, 0); run(300); assert(near_(seen[659], 1.4f) && BANDS_OK());
        bands = 0; run(300); assert(L.state == LK_ON && !lk_bands(&L) && near_(seen[659], 1.4f) && seen[704] == second[704] && seen[706] == second[706]);
        bands = 1; run(300); ask(1, 0, 1, 0); run(300); assert(L.state == LK_ON && BANDS_OK() && seen[659] == second[659]);
        /* Original: the next table or none, and the pointer. Also in the pause menu, and with a new daemon */
        bands = 0; { uint64_t c = clockms; while (seen[706] != second[706] || seen[704] != second[704]) run(33); assert(clockms - c <= 200u); }
        run(700); assert(L.state == LK_OFF && *q(DATA + LK_PTR_OFF) == BASE + vt_profile_get()->taa2u_exec_rva); stock();
        bands = 1; run(1000); assert(BANDS_OK()); playing = 0; bands = 0; run(1000); assert(L.state == LK_OFF); stock(); playing = 1;
        bands = 1; run(1000); daemon_new(); run(500); assert(BANDS_OK()); daemon_new(); bands = 0; run(1000); assert(L.state == LK_OFF); stock();
        /* the game falls within the minute: the next one is left alone until he chooses Original and Remove */
        remove(FILEN); game(); HOUR(2, 2, 0.0f); bands = 1; run(5000); assert(BANDS_OK());
        game(); HOUR(2, 2, 0.0f); assert(L.state == LK_HELD); run(20000); assert(writes == 0 && has()); stock(); bands = 0; run(300); assert(!has()); bands = 1; run(1000); assert(L.state == LK_ON && BANDS_OK());
        run(1000); lk_closed(&L); game(); HOUR(2, 2, 0.0f); run(1000); assert(L.state == LK_ON && BANDS_OK()); remove(FILEN);     /* closed by him: not that */
        /* a colour chosen within the minute of the bands: the mark on the disk is of what is in the game, or the next one would take it for something new and go in by itself */
        game(); HOUR(2, 2, 0.0f); ask(1, 0, 1, 0); run(3000); assert(L.state == LK_ON && BANDS_OK()); ask(1.3f, 0, 1, 0); run(1000); assert(near_(seen[659], 1.3f));
        { struct lk_save s; assert(lk_load(FILEN, &s) && s.sig == L.sig && !s.settled && s.pid == pid); }
        game(); HOUR(2, 2, 0.0f); assert(L.state == LK_HELD); run(20000); assert(L.state == LK_HELD && writes == 0 && has()); stock(); ask(1, 0, 1, 0); run(500); assert(L.state == LK_ON && BANDS_OK()); remove(FILEN);
        /* and with a new daemon in the same game, which finds it at work */
        game(); HOUR(2, 2, 0.0f); run(3000); daemon_new(); ask(1.3f, 0, 1, 0); run(1000); assert(near_(seen[659], 1.3f)); { struct lk_save s; assert(lk_load(FILEN, &s) && s.sig == L.sig); } ask(1, 0, 1, 0); remove(FILEN);
        /* a new daemon finds the bands and a colour at work, and he takes the bands out in the pause menu, or while something else is on trial: only the colour stays */
        for (int w = 0; w < 2; w++) { game(); HOUR(2, 2, 0.0f); bands = 1; ask(1.3f, 0, 1, 0); run(2000); assert(BANDS_OK()); daemon_new(); playing = w; may = !w; bands = 0; run(500);
            assert(seen[704] == second[704] && seen[706] == second[706] && near_(seen[659], 1.3f) && has()); playing = may = 1; bands = 1; ask(1, 0, 1, 0); remove(FILEN); }
        /* no preset and no slider reaches the two places, and without the bands the table is what it was in the version before: the mark knows it by its sum */
        { struct lk_ent t[LK_N]; memset(&S, 0, sizeof(S)); S.count = 1; S.entries[0] = (struct vt_shm_entry){ 706, VT_MODE_SET, 0.0f }; assert(lk_table(&S, 0, t) == 0 && !t[12].off && t[12].hi == 0.0f && !t[13].off && lk_table(&S, 1, t) == 2 && t[13].lo == 1.0f && t[13].mul == 1.0f); }
        bands = 0; ask(1, 0, 1, 0); remove(FILEN);
    }
    /* 20. nothing of the game's own words is followed: not one read outside our pages and the array, for a minute and more */
    game(); far = 0; ask(1.4f, 0, 1, 0); run(70000); assert(L.state == LK_ON && !far); remove(FILEN);
    /* 21. the race on the console (28-12-2026): in some frames the effects have read before our piece ran. Those have the game's number and the others ours, and
     * nothing here can mend that; once Original is chosen every frame is the game's, within 200 ms and without going back */
    game(); second[704] = 0.23f; second[706] = 1.4f; bands = 1; ask(1, 0, 1, 0); run(1000);
    { int lo = 0, hi = 0; for (int i = 0; i < 200; i++) { early = i % 3 == 0; run(33); lo += seen[704] == 0.23f; hi += seen[704] >= 1.0f; } assert(lo > 50 && hi > 100); }
    bands = 0; run(200); for (int i = 0; i < 300; i++) { early = i % 3 == 0; run(33); assert(seen[704] == 0.23f && seen[706] == 1.4f); }
    early = 0; assert(L.state == LK_OFF); remove(FILEN);
    puts("test_look: ok");
    return 0;
}
