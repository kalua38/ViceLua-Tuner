/* test_fg_grab.c -- the capture on demand (vt/fg_grab.h) against the pretend game of test_fg_grab_game.h.
 *   cc -Wall -Wextra -Werror -Os -fsanitize=address,undefined -fno-omit-frame-pointer -Isrc -Isrc/fg src/tests/test_fg_grab.c -o /tmp/g && /tmp/g */
#define _DARWIN_C_SOURCE 1
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FG_ONLY60 1
#include "vt/fg_grab.h"

const struct fg_sh_src *fg_sh_grab_source(void) { return NULL; }

#include "test_fg_grab_game.h"

int main(int argc, char **argv) {
    static const uint32_t speed[4] = { 20u, 90u, 350u, 3000u };     /* MB/s: nobody knows yet how fast this memory can be read from outside */
    char path[256];
    struct fg_grab g;
    uint32_t i, k, rounds = argc > 1 ? (uint32_t)atoi(argv[1]) : 24u, ok = 0u, tiles[4] = { 0u, 0u, 0u, 0u }, far = 0u, ms[4] = { 0u, 0u, 0u, 0u };
    snprintf(path, sizeof(path), "%s/vt_grab_test.bin", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    gg_mem = (uint8_t *)calloc(1u, 0x7000000u);
    assert(gg_mem);
    assert(fg_grab_crc(0u, (const uint8_t *)"123456789", 9u) == 0xcbf43926u);
    for (i = 0u; i < rounds; i++) {                                 /* any moment, any speed, with and without fills */
        FILE *f = fopen(path, "wb");
        gg_start(i + 1u, speed[i % 4u], i & 8u ? 1920u : 2240u, i & 8u ? 1080u : 1260u);
        gg_fills = i & 1u ? 0u : 1u;
        gg_pass_time(gg_r32() % 40000u);
        assert(f && fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, f) == FG_GRAB_HOLD);
        assert(!g.words && memcmp(GG_SHK, gg_was_page + FG_SH_PAGE_OFF, sizeof(*GG_SHK)) == 0 && GG_KITP->key[0] == ~0u && gg_seen_words == 3u && gg_shots >= 2u);
        far = g.h.shot_us > far ? g.h.shot_us : far;
        if (i % 3u == 0u) gg_menu = 1u;                                /* he goes to the menu meanwhile */
        for (k = 0u; k < 4000u && g.state == FG_GRAB_HOLD; k++) { fg_grab_turn(&g, &GG_IO); gg_pass_time(12000u); }
        assert(g.state == FG_GRAB_DONE && !g.held && !g.f && !g.image);
        gg_same_as_before();
        gg_check(path, 1);
        assert(gg_writes == 4u + 4u + 2u);
        tiles[i % 4u] += g.h.image_n; ms[i % 4u] += g.h.hold_ms;
        gg_menu = 0u; k = GG_CP->seq; gg_pass_time(300000u); assert(GG_CP->seq > k + 3u);      /* and the copies go on */
        ok++;
    }
    /* so slow that the time is over: what there is, with what is missing said */
    gg_start(3u, 2u, 2240u, 1260u);
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_HOLD);
    for (k = 0u; k < 4000u && g.state == FG_GRAB_HOLD; k++) { fg_grab_turn(&g, &GG_IO); gg_pass_time(12000u); }
    assert(g.state == FG_GRAB_DONE && !g.h.whole && g.h.hold_ms < FG_GRAB_HOLD_MS + 200u);
    gg_same_as_before(); gg_check(path, 0);
    /* a menu: nothing begins, and nothing stays */
    gg_start(4u, 350u, 2240u, 1260u); gg_menu = 1u; gg_pass_time(200000u);
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_PLAY); gg_same_as_before();
    /* a menu in the middle of it, at any moment */
    for (i = 0u; i < 60u; i++) {
        uint32_t s;
        gg_start(100u + i, 350u, 2240u, 1260u);
        gg_reads_left = 0u;
        /* the menu opens after so many looks of the shot: an own clock would do the same */
        { struct fg_grab_io io = GG_IO; (void)io; gg_rec_at += i % 2u ? 0u : 5000u; }
        gg_menu = i % 5u == 0u;
        s = fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb"));
        assert(s == (gg_menu ? FG_GRAB_GAVE_UP : FG_GRAB_HOLD));
        if (s == FG_GRAB_HOLD) fg_grab_drop(&g, &GG_IO, FG_GRAB_W_DROPPED, 1);        /* "Turn off" */
        gg_same_as_before();
    }
    /* too big, no program, other packets, a key that says no already: not one write */
    gg_start(5u, 350u, 2560u, 1440u); gg_writes = 0u;
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_SIZE && !gg_writes);
    gg_start(6u, 350u, 2240u, 1260u); gg_sh.grab = 0u;
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_PACKETS && !gg_writes);
    gg_start(7u, 350u, 2240u, 1260u); GG_SHK->pre[1][FG_SH_PRE_UI - 4u] = 0u; gg_stage = 9u;
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_PACKETS && !gg_writes);
    gg_start(8u, 350u, 2240u, 1260u); GG_KITP->key[0] = ~0u;
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_PACKETS && !gg_writes);
    /* one read that fails, anywhere: everything back */
    for (i = 1u; i < 1400u; i += i < 40u ? 1u : 23u) {
        gg_start(200u + i, 350u, 2240u, 1260u);
        gg_reads_left = i;
        if (fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_HOLD)
            for (k = 0u; k < 4000u && g.state == FG_GRAB_HOLD; k++) { fg_grab_turn(&g, &GG_IO); gg_pass_time(12000u); }
        assert(!g.f && !g.image && (g.state == FG_GRAB_DONE || g.why == FG_GRAB_W_READ));
        gg_same_as_before();
    }
    /* reads that say "fine" and copy nothing */
    gg_start(9u, 350u, 2240u, 1260u);
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_HOLD); gg_lie = 1u;
    for (k = 0u; k < 400u && g.state == FG_GRAB_HOLD; k++) { fg_grab_turn(&g, &GG_IO); gg_pass_time(12000u); }
    assert(g.state == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_READ); gg_same_as_before();
    /* somebody puts the key back before it is done; a disk that takes nothing */
    gg_start(10u, 90u, 2240u, 1260u);
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_HOLD);
    fg_grab_turn(&g, &GG_IO); GG_KITP->key[0] = g.key; gg_pass_time(200000u); fg_grab_turn(&g, &GG_IO);
    assert(g.state == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_LOST); gg_same_as_before();
    gg_start(11u, 350u, 2240u, 1260u);
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "rb")) == FG_GRAB_HOLD);
    for (k = 0u; k < 400u && g.state == FG_GRAB_HOLD; k++) { fg_grab_turn(&g, &GG_IO); gg_pass_time(12000u); }
    assert(g.state == FG_GRAB_GAVE_UP && g.why == FG_GRAB_W_DISK); gg_same_as_before();
    /* the game ends: nothing of it is touched any more */
    gg_start(12u, 90u, 2240u, 1260u);
    assert(fg_grab_shoot(&g, &GG_IO, 7u, &GG_TO, &gg_sh, fopen(path, "wb")) == FG_GRAB_HOLD); gg_writes = 0u;
    fg_grab_drop(&g, &GG_IO, FG_GRAB_W_DROPPED, 0); assert(!gg_writes && !g.f);
    remove(path);
    printf("captures %u, all whole and of one pair | first part at most %u ms | without copies, ms, at 20, 90, 350, 3000 MB/s: %u %u %u %u | tiles of our image of 90: %u %u %u %u\n", ok,
           far / 1000u, ms[0] / (rounds / 4u), ms[1] / (rounds / 4u), ms[2] / (rounds / 4u), ms[3] / (rounds / 4u), tiles[0] / (rounds / 4u), tiles[1] / (rounds / 4u), tiles[2] / (rounds / 4u), tiles[3] / (rounds / 4u));
    puts("test_fg_grab: all good");
    free(gg_mem);
    return 0;
}
