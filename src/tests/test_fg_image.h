/* test_fg_image.h -- the pieces of the new shaders in the pretend game. Included by test_fg_daemon.h. */
static uint32_t im_x = 99u;
static uint8_t  im_code[3][4000];
static struct fg_sh_src im_src[FG_SH_SRCS];
#define IM_KIT ((struct fg_sh_kit *)(void *)(fd_page + FG_SH_PAGE_OFF))
static uint32_t im_rnd(uint32_t n) { im_x = im_x * 1664525u + 1013904223u; return (im_x >> 8) % n; }
/* One look in so many at the counters says fine and brings nothing, zeros or something else. */
static int im_lie(uint8_t *o, uint32_t n) {
    uint32_t k = im_rnd(im_lies * 3u);
    if (k == 1u) memset(o, 0, n);
    if (k == 2u) memset(o, 0x72, n);
    return k < 3u;
}
static uint32_t im_open(void) {
    return (IM_KIT->e[FG_SH_HALF].open ? 1u : 0u) | (IM_KIT->e[FG_SH_FILL].open ? 2u : 0u) | (IM_KIT->e[FG_SH_TWO_THIRDS].open ? 4u : 0u);
}
/* Before an entry may act, the line is on the disk. */
static void im_check_open(uint64_t a, const uint8_t *d, uint32_t n) {
    uint32_t i, v = 0u, bit;
    struct vt_config c;
    if (n != 4u || a < FD_DATA + FG_SH_PAGE_OFF || a >= FD_DATA + FG_SH_PAGE_OFF + sizeof(IM_KIT->e))
        return;
    memcpy(&v, d, 4u);
    if (v != FG_SH_OPEN)
        return;
    i = (uint32_t)(a - FD_DATA - FG_SH_PAGE_OFF) / sizeof(IM_KIT->e[0]);
    bit = i == FG_SH_HALF ? 1u : i == FG_SH_FILL ? 2u : 4u;
    assert(vt_config_load(&c, fd_path) == 0 && c.fg_run && c.fg_copy == 4u && c.fg_image && !c.fg_fell);
    assert(vt_bridge_config()->fg_best && (vt_bridge_config()->fg_shaders & bit));
}
static void im_sources(void) {
    uint32_t i, k;
    for (k = 0u; k < 3u; k++) {
        for (i = 0u; i < sizeof(im_code[0]); i++) im_code[k][i] = (uint8_t)(i * 7u + k);
        im_src[k] = (struct fg_sh_src){ im_code[k], sizeof(im_code[k]), 32u, k == 2u, 1u };
    }
    fg_sh_test_src = im_src;
    vt_bridge_test_config = fd_path;
    vt_bridge_test_nap = fd_sleep;
    fd_wr_kit_only = 0;
    fd_watch = 1;
}
