/* test_fg_grab_game.h -- the pretend game for the capture on demand (vt/fg_grab.h), with its own clock: frames are recorded, copies and passes run, packets
 * are taken from the kit, sets are written again after two frames, and reading takes time. For test_fg_grab.c, and through the bridge for test_fg_grab_bridge.h. */
#define GG_BUF   0x880000000ull
#define GG_DATA  0x700000000ull
#define GG_CTX   0x600000000ull
#define GG_KIT   (GG_DATA + 0x2000ull - 0x400ull)
#define GG_SC    (GG_BUF + FG_SCRATCH_OFF)
#define GG_SMALL 0x9000u                   /* where the small pass is among the shaders */

static uint8_t *gg_mem, gg_page[0x4000], gg_ctx[256];        /* our 112 MiB, our page, struct fg_rt_ctx */
static uint32_t gg_t_us, gg_rate, gg_rnd, gg_frame, gg_dst, gg_vw, gg_vh, gg_writes, gg_reads_left, gg_menu, gg_looks, gg_fills, gg_lie;
static uint32_t gg_tok_of[8], gg_set_f[2], gg_ran, gg_shots, gg_seen_words;
static uint32_t gg_rec_at, gg_copy_at, gg_pass_at, gg_end_at, gg_fill_at, gg_stage, gg_lab_img[2];    /* the next event of the frame under way */
static uint32_t gg_pk[FG_SH_PRE_WORDS], gg_pass_f, gg_pass_fill, gg_pass_own;
#define GG_U32(p) (*(uint32_t *)(void *)(p))
#define GG_KITP   ((struct fg_copy_kit *)(void *)(gg_page + 0x1c00u))
#define GG_SHK    ((struct fg_sh_kit *)(void *)(gg_page + FG_SH_PAGE_OFF))
#define GG_CP     ((struct fg_copy *)(void *)(gg_mem + FG_SCRATCH_OFF + FG_COPY_OFF))
#define GG_C      ((struct fg_rt_ctx *)(void *)gg_ctx)
static uint32_t gg_any_pid;
static uint32_t gg_r32(void) { gg_rnd = gg_rnd * 1664525u + 1013904223u; return gg_rnd >> 8; }

static uint32_t gg_mark(uint32_t f, uint32_t gg_at) { return (f * 0x9e3779b1u) ^ (gg_at * 0x85ebca6bu) ^ 0x1234567u; }
/* one word of every 4 KiB says whose it is */
static void gg_stamp(uint64_t gg_at, uint32_t len, uint32_t f) { for (uint32_t i = 0u; i < len; i += 4096u) GG_U32(gg_mem + gg_at + i) = gg_mark(f, (uint32_t)(gg_at + i)); }
static void gg_td_at(uint32_t *t, uint64_t a, uint32_t hi) { t[0] = (uint32_t)(a >> 8); t[1] = hi | (uint32_t)(a >> 40); }

/* The table of a pass, and what it takes from the kit. */
static void gg_pass_begin(uint32_t f, uint32_t fill) {
    uint32_t seq = GG_C->pending_seq + 1u, *tab = (uint32_t *)(void *)(gg_mem + FG_SCRATCH_OFF + FG_DESC0_OFF + ((uint64_t)(seq & 1u) << FG_SH_DESC_SHIFT)), s;
    const uint32_t tok = gg_tok_of[f & 7u], before = gg_tok_of[(f - 1u) & 7u];
    gg_pass_f = f; gg_pass_fill = fill;
    s = tok & 1u;
    gg_pass_own = tok && GG_CP->label[s] == tok && before && before == ((tok - 16u) ^ 1u) && GG_CP->label[s ^ 1u] == before;
    if (fill && !gg_pass_own) return;
    memset(tab, 0, 0x180u);
    gg_dst ^= 1u;
    gg_td_at(tab, 0x900000000ull + (f & 1u) * 0x2000000ull, 0xc3200000u);
    gg_td_at(tab + 8, 0x900000000ull + (~f & 1u) * 0x2000000ull, 0xc3200000u);
    gg_td_at(tab + 16, GG_BUF + gg_dst * 0x2000000ull, 0xc3200000u);
    gg_td_at(tab + 24, gg_pass_own ? GG_BUF + FG_COPY_MAIN + (uint64_t)s * FG_COPY_SET : 0xa00000000ull, 0xc1d00000u);
    if (gg_pass_own) gg_td_at(tab + 64, GG_BUF + FG_COPY_MAIN + (uint64_t)(s ^ 1u) * FG_COPY_SET, 0xc1d00000u);
    tab[32] = gg_vw; tab[33] = gg_vh;
    tab[0xcc / 4] = (fill ? 2u : 1u) | (gg_pass_own ? 1u << 22 : 0u);
    tab[0xd8 / 4] = f;                                              /* for the test */
    memset(gg_pk, 0, sizeof(gg_pk));
    if (gg_pass_own) {
        memcpy(gg_pk, GG_SHK->pre[seq & 1u], FG_SH_PRE_LEN_UI * 4u);
        const uint32_t small = (uint32_t)((GG_SC + FG_SH_CODE_OFF + GG_SMALL) >> 8), grab = small - FG_SH_GRAB_LEN / 256u;
        assert((gg_pk[2] == small && gg_pk[41] == 69u) || (gg_pk[2] == grab && (gg_pk[41] == 69u || gg_pk[41] == 69u + FG_GRAB_ROWS)));
        assert(gg_pk[40] == 60u && gg_pk[0] == 0xc0027602u && gg_pk[FG_SH_PRE_UI] == FG_SH_UI_ONE);
        gg_seen_words |= gg_pk[41] != 69u ? 2u : gg_pk[2] == grab;
    }
    GG_C->pending_seq = seq;
}
static void gg_pass_end(void) {
    const uint32_t f = gg_pass_f, seq = GG_C->pending_seq;
    if (GG_C->gpu_done_seq == seq) return;                             /* a fill that was not sent */
    gg_stamp(gg_dst * 0x2000000ull, 0x1fe0000u, 0x80000000u | seq);
    gg_lab_img[gg_dst] = seq;
    if (gg_pass_own && gg_pk[41] > 69u && !gg_pass_fill) {                   /* fg_grab.s */
        uint32_t s = gg_tok_of[f & 7u] & 1u, p;
        assert(((gg_vw + 255u) >> 8) * ((gg_vh + 127u) >> 7) <= 90u);
        for (p = 0u; p < 2u; p++) {
            const uint64_t set = FG_COPY_MAIN + (uint64_t)(s ^ p) * FG_COPY_SET;
            gg_stamp(set + FG_GRAB_WIN_A, 0x3c0000u, 0x40000000u | (f - p));
            gg_stamp(set + FG_GRAB_WIN_B, 0x1e0000u, 0x40000000u | (f - p));
        }
        gg_shots++;
    }
    GG_C->gpu_done_seq = seq;
}
/* Everything that happens until t_us. A frame: recorded, its copy, its pass; sometimes a fill behind it. */
static void gg_run(void) {
    for (;;) {
        if (gg_stage == 0u && (int32_t)(gg_t_us - gg_rec_at) >= 0) {         /* the CPU of the game is two frames ahead of the GPU */
            uint32_t *td = (uint32_t *)(void *)(gg_mem + FG_SCRATCH_OFF + FG_VEL_TD_OFF), f;
            if (gg_menu) { gg_rec_at += 16000u; continue; }
            gg_frame++;
            f = gg_frame + 1u;
            if (memcmp(td, GG_KITP->key, 64u) == 0) {
                GG_CP->seq++;
                gg_tok_of[f & 7u] = GG_CP->seq * 16u + (4u | (GG_CP->seq & 1u));
                GG_CP->end[FG_COPY_DONE]++;
            } else {
                gg_tok_of[f & 7u] = 0u;
                GG_CP->end[FG_COPY_MARKED]++;
            }
            gg_copy_at = gg_rec_at + 9000u + gg_r32() % 6000u;
            gg_stage = 1u;
        } else if (gg_stage == 1u && (int32_t)(gg_t_us - gg_copy_at) >= 0) {
            const uint32_t tok = gg_tok_of[gg_frame & 7u], s = tok & 1u;
            if (tok) {
                const uint64_t set = FG_COPY_MAIN + (uint64_t)s * FG_COPY_SET;
                const uint32_t b = ((gg_vw + 255u) >> 8) * ((gg_vh + 127u) >> 7);
                gg_stamp(set, b * 0x20000u, gg_frame);
                gg_stamp(set + FG_COPY_DEPTH, b * 0x10000u, gg_frame);
                GG_CP->label[s] = tok;
                gg_set_f[s] = gg_frame;
            }
            gg_pass_at = gg_copy_at + 3000u + gg_r32() % 3000u;
            gg_stage = 2u;
        } else if (gg_stage == 2u && (int32_t)(gg_t_us - gg_pass_at) >= 0) {
            gg_pass_begin(gg_frame, 0u);
            gg_end_at = gg_pass_at + 1800u + gg_r32() % 1500u;
            gg_stage = 3u;
        } else if (gg_stage == 3u && (int32_t)(gg_t_us - gg_end_at) >= 0) {
            gg_pass_end();
            if (gg_tok_of[gg_frame & 7u]) {                               /* the masks, by the small pass */
                gg_stamp(FG_COPY_MAIN + (uint64_t)(gg_tok_of[gg_frame & 7u] & 1u) * FG_COPY_SET + FG_GRAB_MASK, 0x100000u, gg_frame);
                gg_stamp(FG_COPY_MAIN + (uint64_t)(gg_tok_of[gg_frame & 7u] & 1u) * FG_COPY_SET + FG_GRAB_HINTS, 0x80000u, gg_frame);
            }
            gg_fill_at = gg_end_at + 9000u;
            gg_stage = gg_fills && gg_r32() % 4u == 0u ? 4u : 6u;
        } else if (gg_stage == 4u && (int32_t)(gg_t_us - gg_fill_at) >= 0) {
            gg_pass_begin(gg_frame, 1u);
            gg_end_at = gg_fill_at + 2500u;
            gg_stage = 5u;
        } else if (gg_stage == 5u && (int32_t)(gg_t_us - gg_end_at) >= 0) {
            gg_pass_end();
            gg_stage = 6u;
        } else if (gg_stage == 6u) {
            gg_rec_at = gg_rec_at + 26000u + gg_r32() % 18000u;
            if ((int32_t)(gg_rec_at - gg_end_at) < 0) gg_rec_at = gg_end_at + 500u;
            gg_stage = 0u;
        } else {
            return;
        }
    }
}
static void gg_pass_time(uint32_t us) { gg_t_us += us; gg_run(); }

static uint8_t *gg_at(uint64_t a, uint32_t n) {
    if (a >= GG_BUF && a + n <= GG_BUF + 0x7000000ull) return gg_mem + (a - GG_BUF);
    if (a >= GG_DATA && a + n <= GG_DATA + sizeof(gg_page)) return gg_page + (a - GG_DATA);
    if (a >= GG_CTX && a + n <= GG_CTX + sizeof(gg_ctx)) return gg_ctx + (a - GG_CTX);
    assert(!"an address that nobody gave it");
    return NULL;
}
static int gg_rd(uint32_t pid, uint64_t a, uint8_t *o, uint32_t n) {
    assert((pid == 7u || gg_any_pid) && n <= 32768u);
    if (gg_reads_left && !--gg_reads_left) return -1;
    gg_pass_time(15u + (uint32_t)((uint64_t)n / 2u / gg_rate));           /* half of it, then the bytes, then the other half */
    if (!(gg_lie && n == 32768u)) memcpy(o, gg_at(a, n), n);
    gg_pass_time((uint32_t)((uint64_t)n / 2u / gg_rate));
    return 0;
}
static int gg_wr(uint32_t pid, uint64_t a, const uint8_t *d, uint32_t n) {
    const uint64_t pre = GG_DATA + FG_SH_PAGE_OFF + offsetof(struct fg_sh_kit, pre);
    assert((pid == 7u || gg_any_pid) && n == 4u && (a == GG_KIT + offsetof(struct fg_copy_kit, key) || a == pre + 8u || a == pre + 224u + 8u || a == pre + 164u || a == pre + 224u + 164u));
    gg_pass_time(25u);
    memcpy(gg_at(a, n), d, n);
    gg_writes++;
    gg_pass_time(10u);
    return 0;
}
static void gg_nap(uint32_t us) { gg_pass_time(us); }
static uint32_t gg_now_us(void) { return gg_t_us; }
static void gg_look(void) { gg_looks++; gg_pass_time(3000u); }
static const struct fg_grab_io GG_IO = { gg_rd, gg_wr, gg_nap, gg_now_us, gg_look };
static const struct fg_grab_at GG_TO = { GG_BUF, GG_DATA, GG_CTX, GG_KIT };

static struct fg_sh_host gg_sh;
static uint8_t gg_was_page[sizeof(gg_page)];
static void gg_start(uint32_t seed, uint32_t mbs, uint32_t w, uint32_t h) {
    uint32_t *td = (uint32_t *)(void *)(gg_mem + FG_SCRATCH_OFF + FG_VEL_TD_OFF);
    memset(gg_page, 0, sizeof(gg_page)); memset(gg_ctx, 0, sizeof(gg_ctx)); memset(gg_mem + FG_SCRATCH_OFF, 0, 0x20000u);
    memset(&gg_sh, 0, sizeof(gg_sh)); memset(gg_tok_of, 0, sizeof(gg_tok_of));
    gg_rnd = seed * 7919u + 1u; gg_rate = mbs; gg_vw = w; gg_vh = h; gg_frame = 100u; gg_t_us = seed * 977u; gg_rec_at = gg_t_us; gg_stage = 0u; gg_menu = gg_fills = gg_lie = 0u;
    gg_reads_left = gg_shots = gg_seen_words = gg_writes = gg_looks = gg_ran = 0u;
    gg_sh.grab = GG_SMALL - FG_SH_GRAB_LEN; gg_sh.off[FG_SH_SRC_PRE] = GG_SMALL;
    {   /* the packets as fg_shkit_host.h makes them */
        static const uint8_t one[4];
        const struct fg_sh_src s[FG_SH_SRCS] = { { one, 4u, 56u, 0u, 1u }, { one, 4u, 56u, 0u, 1u }, { one, 4u, 32u, 1u, 1u } };
        fg_sh_build(&gg_sh, s, GG_SC, FG_SH_WANT_UI, GG_SHK);
        assert(GG_SHK->pre[0][41] == FG_SH_GRAB_FROM && GG_SHK->pre[1][41] == FG_SH_GRAB_FROM);
    }
    td[0] = 0xa0000000u; td[1] = 0xc1d00000u; td[1] = (td[1] & ~0xc0000000u) | ((w - 1u) & 3u) << 30; td[2] = ((w - 1u) >> 2) | (h - 1u) << 14; td[8] = 5u;
    memcpy(GG_KITP->key, td, 64u);
    gg_pass_time(400000u);
    memcpy(gg_was_page, gg_page, sizeof(gg_page));
}
static void gg_same_as_before(void) { assert(memcmp(gg_page, gg_was_page, sizeof(gg_page)) == 0); }

/* The file against what the frames wrote. */
static void gg_check(const char *path, int want_all) {
    static struct fg_grab_head h;
    uint8_t head[FG_GRAB_HEAD];
    uint32_t i, k, crc, f;
    FILE *q = fopen(path, "rb");
    long end;
    assert(q && fread(head, 1u, sizeof(head), q) == sizeof(head));
    memcpy(&h, head, sizeof(h));
    assert(strcmp(h.magic, "VTGRAB1") == 0 && h.head == 4096u && h.parts == FG_GRAB_PARTS);
    crc = h.crc; ((struct fg_grab_head *)(void *)head)->crc = 0u;
    assert(crc == fg_grab_crc(0u, head, sizeof(head)));
    fseek(q, 0L, SEEK_END); end = ftell(q);
    assert(end == (long)h.size);
    f = h.table[0xd8 / 4];                                          /* the frame N, as the table says it */
    assert(h.tok[1] == ((h.tok[0] - 16u) ^ 1u) && (h.tok[0] & 1u) == h.set && (h.table[0xcc / 4] & 3u) == 1u);
    for (i = 0u; i < h.parts; i++) {
        const struct fg_grab_part *p = &h.part[i];
        uint8_t *b = (uint8_t *)malloc(p->len + 1u);
        const uint64_t base = p->what == FG_GRAB_IMAGE ? 0u : FG_COPY_MAIN + (uint64_t)(h.set ^ p->back) * FG_COPY_SET + p->at;
        const uint32_t who = p->what == FG_GRAB_LINES_A || p->what == FG_GRAB_LINES_B ? 0x40000000u | (f - p->back) : f - p->back;
        fseek(q, (long)p->file, SEEK_SET);
        assert(b && fread(b, 1u, p->len, q) == p->len && fg_grab_crc(0u, b, p->got) == p->crc && p->got <= p->len && (!want_all || p->got == p->len));
        for (k = 0u; k < p->got && p->what > FG_GRAB_IMAGE; k += 4096u) assert(GG_U32(b + k) == gg_mark(who, (uint32_t)(base + k)));
        for (k = 0u; k < FG_GRAB_TILES && p->what == FG_GRAB_IMAGE; k++) {
            const uint64_t o = (fg_grab_set(&h.table[16]) - GG_BUF) + ((uint64_t)((9u + k / 15u) * 30u + 7u + k % 15u) << 16);
            if (h.image_ok[k / 32u] >> (k % 32u) & 1u) assert(GG_U32(b + k * 65536u + 4096u) == gg_mark(0x80000000u | h.seq, (uint32_t)o + 4096u));
        }
        free(b);
    }
    assert(!want_all || h.whole);
    fclose(q);
}

