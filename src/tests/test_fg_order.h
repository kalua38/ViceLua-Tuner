/* test_fg_order.h -- the pretend game with everything of this version in it: he drives, and the runtime takes what it is given. Included by test_fg_daemon.h. */
static uint32_t od_x = 5u;
static uint32_t od_r(uint32_t n) { od_x = od_x * 1664525u + 1013904223u; return (od_x >> 8) % n; }
static void od_kit(void) {                              /* he drives, and the runtime takes the pieces of the new shaders */
    memcpy(fd_mem + FG_DESC0_OFF + 0xd0u, &fd_move, 4u);
    if (od_r(23u) == 0u) ((struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF))->stretched++;      /* a frame that takes long: 79 a minute, */
    if (od_r(1000u) == 0u) ((struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF))->late++;         /* and a late one: two */
    if (IM_KIT->magic != FG_SH_MAGIC || !IM_KIT->go) return;
    memcpy(fd_mem + IM_KIT->off, IM_KIT->piece, sizeof(IM_KIT->piece));
    IM_KIT->go = 0u;
}
static void od_play(uint32_t seconds) {
    fq_play(seconds);
}
static void od_open(void) {
    fd_game(FG_COPY_BYTES, 1);
    fq_table();
    memset(fq_ran, 0, sizeof(fq_ran));
    fq_probes = fq_dead = 0u;
    if (fd_ran60) { FQ_LANE->magic = FG_LANE_MAGIC; IM_KIT->magic = FG_SH_MAGIC; }
    vt_bridge_test_agc[0] = (uint64_t)(uintptr_t)fq_lib;
    vt_bridge_test_agc[1] = vt_bridge_test_agc[0] + sizeof(fq_lib);
}
