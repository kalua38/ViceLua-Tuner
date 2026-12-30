/* The hints of fg_inter_pre.s (how far the pieces of the interface moved) lie in the copies' own memory: behind the mask and behind the depth, where nothing
 * else is as long as a copy has no more blocks than the masks allow (FG_UI_ROOM). Both shaders have to look in the same place. */
#define HINT_MASK   0xf00000u           /* in a set of copies: the mask, */
#define HINT_BLOCKS 0x880000u           /*   behind it a dword per block of 8x8, */
#define HINT_WHO    0x8fe900u           /*   who cleared them, */
#define HINT_WHOLE  0x8fe910u           /*   what goes as one piece: the reticle, 8 bytes, */
#define HINT_MAP    0x8fe940u           /*   the inside of the map, six times 16 bytes, */
#define HINT_FAR    0x8fe9a0u           /*   what comes from far away, a half word per 64x64, */
#define HINT_TILES  0xfd400u            /*   and a half word per 64x32 */
static uint32_t hint_in(const char *file, const char *what) {
    FILE *f = fopen(file, "r");
    char line[512];
    uint32_t n = 0u;
    while (f && fgets(line, sizeof(line), f))
        n += strstr(line, what) && line[0] == ' ' && line[1] != '*' ? 1u : 0u;
    if (f)
        fclose(f);
    return n;
}
static void test_fg_hints(void) {
    static const char pre[] = "src/fg/fg_inter_pre.s", big[] = "src/fg/fg_inter.s";
    if (!hint_in(big, "s_cbranch_scc1 .Li_over"))   /* not started from the top of the tree, or a version without them */
        return;
    assert(hint_in(pre, "0x880000") >= 2u && hint_in(big, "0x880000") >= 2u);
    assert(hint_in(pre, "0xfd400") == 2u && hint_in(big, "0xfd400") == 1u);
    assert(hint_in(pre, "0x8fe900") == 3u && hint_in(big, "0x8fe900") == 0u);
    if (hint_in(big, "s_cbranch_scc1 .Lg_map")) {   /* the reticle and the map: the same places, and the same plane of the map in both */
        assert(hint_in(pre, "0x8fe910") == 1u && hint_in(big, "0x8fe910") == 2u && hint_in(big, "0x8fe940") == 1u && hint_in(big, "0x8fe980") == 1u);
        assert(hint_in(pre, "0x8fe940") == 1u && hint_in(pre, "0x8fe980") == 1u);   /* the way that the pass before found, where the big one reads this one's */
        assert(hint_in(pre, "0x3a766a55") == 1u && hint_in(big, "0x3a766a55") == 1u);   /* A */
        assert(hint_in(pre, "0x3f028f5c") == 1u && hint_in(big, "0x3f028f5c") == 1u);   /* C */
        assert(HINT_WHO + 4u <= HINT_WHOLE && HINT_WHOLE + 2u * 24u == HINT_MAP && HINT_MASK + HINT_MAP + 6u * 16u <= FG_COPY_SET);
    }
    if (hint_in(big, "s_cbranch_scc1 .Lz_look")) {   /* what comes from far away: behind the map, 60 x 34 of them */
        assert(hint_in(pre, "0x8fe9a0") == 1u && hint_in(big, "0x8fe9a0") == 1u);
        assert(HINT_MAP + 6u * 16u == HINT_FAR && HINT_MASK + HINT_FAR + 34u * 120u <= FG_COPY_SET);
    }
    assert(HINT_MASK + HINT_BLOCKS == FG_COPY_DEPTH + FG_UI_ROOM * 0x10000u);   /* behind the last block of the depth */
    assert(HINT_BLOCKS + 480u * 270u * 4u == HINT_WHO && HINT_MASK + HINT_WHO + 4u <= FG_COPY_SET);
    assert(HINT_TILES >= 480u * 540u * 4u + 4u && HINT_MASK + HINT_TILES + 34u * 240u <= FG_COPY_DEPTH);
}
