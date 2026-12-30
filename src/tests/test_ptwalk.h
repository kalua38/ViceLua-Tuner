/* test_ptwalk.h -- ptwalk.c on page tables made here: which pages does the careful way refuse? */
#include <sys/types.h>
static uint8_t     pt_ram[0x20000];                 /* "physical memory", and the kernel's view of it */
#define PT_DMAP    0xffff808000000000ull
#define PT_KERN    0x7000ull                        /* proc and vmspace of the game, in the same memory */
static const off_t KERNEL_OFFSET_PROC_P_VMSPACE = 0x200;
static int kernel_copyout(intptr_t k, void *u, size_t n) {
    uint64_t at = (uint64_t)k - PT_DMAP;
    if (at >= sizeof(pt_ram) || n > sizeof(pt_ram) - at) return -1;
    memcpy(u, pt_ram + at, n);
    return 0;
}
static int kernel_copyin(const void *u, intptr_t k, size_t n) {
    uint64_t at = (uint64_t)k - PT_DMAP;
    if (at >= sizeof(pt_ram) || n > sizeof(pt_ram) - at) return -1;
    memcpy(pt_ram + at, u, n);
    return 0;
}
static intptr_t kernel_get_proc(pid_t pid) { (void)pid; return (intptr_t)(PT_DMAP + PT_KERN); }
#include "ptwalk.c"

static void pt_set(uint64_t table, uint64_t idx, uint64_t e) { memcpy(pt_ram + table + idx * 8u, &e, 8u); }

static void test_ptwalk_only_writable(void) {
    const uint64_t va = 0x1003aa8000ull;            /* near the settings of the game in the logs */
    const uint64_t i0 = (va >> 39) & 511u, i1 = (va >> 30) & 511u, i2 = (va >> 21) & 511u, i3 = (va >> 12) & 511u;
    const uint64_t P = 1u, W = 2u, U = 4u, BIG = 0x80u;
    const uint32_t v = 0x11223344u, was = 0x55555555u;
    static const struct { uint64_t l0, l1, l2, l3; int ok; } t[] = {
        { 7u, 7u, 7u, 7u, 1 },                      /* what the game's data looks like */
        { 7u, 7u, 7u, 5u, 0 },                      /* read-only, or still shared: the game has not written it yet */
        { 7u, 7u, 7u, 3u, 0 },                      /* not the game's */
        { 7u, 7u, 5u, 7u, 0 }, { 7u, 5u, 7u, 7u, 0 }, { 5u, 7u, 7u, 7u, 0 },   /* refused further up */
    };
    uint64_t dm = PT_DMAP + 0x1000u, cr3 = 0x1000u, vm = PT_DMAP + PT_KERN + 0x800u;
    uint32_t got;
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        memset(pt_ram, 0, sizeof(pt_ram));
        memcpy(pt_ram + PT_KERN + 0x200u, &vm, 8u);
        memcpy(pt_ram + PT_KERN + 0x800u + 0x300u, &dm, 8u);
        memcpy(pt_ram + PT_KERN + 0x800u + 0x308u, &cr3, 8u);
        g_ptw_state = 1; g_ptw_dmap = PT_DMAP; g_ptw_pmap_off = 0x300u;
        pt_set(0x1000u, i0, 0x2000u | t[i].l0);
        pt_set(0x2000u, i1, 0x3000u | t[i].l1);
        pt_set(0x3000u, i2, 0x4000u | t[i].l2);
        pt_set(0x4000u, i3, 0x10000u | t[i].l3);
        memcpy(pt_ram + 0x10cc0u, &was, 4u);
        assert(ptwalk_write_rw_only(77u, va + 0xcc0u, &v, 4u) == (t[i].ok ? PTWALK_OK : PTWALK_NOT_WRITABLE));
        memcpy(&got, pt_ram + 0x10cc0u, 4u);
        assert(got == (t[i].ok ? v : was));
        assert(ptwalk_write(77u, va + 0xcc0u, &v, 4u) == PTWALK_OK);            /* the old way: as before */
        memcpy(&got, pt_ram + 0x10cc0u, 4u);
        assert(got == v);
    }
    pt_set(0x1000u, i0, 0x2000u | P | W | U);
    pt_set(0x3000u, i2, 0x0u | P | W | U | BIG);    /* one page of 2 MiB: the flags are one level up */
    got = 0u;
    assert(ptwalk_write_rw_only(77u, (va & ~0x1fffffull) + 0x11000u, &v, 4u) == PTWALK_OK);
    memcpy(&got, pt_ram + 0x11000u, 4u);
    assert(got == v);
    pt_set(0x3000u, i2, 0x0u | P | U | BIG);
    assert(ptwalk_write_rw_only(77u, (va & ~0x1fffffull) + 0x11000u, &was, 4u) == PTWALK_NOT_WRITABLE);
    pt_set(0x3000u, i2, 0u);
    assert(ptwalk_write_rw_only(77u, va, &v, 4u) == PTWALK_RESOLVE_FAILED);     /* nothing there */
}
