/* Host self-check for compute_resolution(): cc -DHOST_TEST test_resolution.c && ./a.out */
#define main unlock_main
#include "gtavi-unlockfps.c"
uint32_t vt_bridge_fps_now(void) { return 30u; }
#undef main
#include "vt_config.h"
#include "vt_timecycle.h"
#include "vt_camera.h"
#include "vt_antidowngrade.h"
#include <assert.h>
#include <math.h>

static void run(uint32_t pct, uint32_t highres, uint32_t out) {
    g_cfg.res_pct = pct; g_cfg.pro_highres = highres; g_cfg.output_res = out;
    compute_resolution();
    printf("res_pct=%u highres=%u out=%u -> %ux%u scale %.6f heap %u pages\n",
           pct, highres, out, g_res_w, g_res_h, (double)g_scale, g_heap_pages);
}

/* The door of every read and write of the game (ps5_sys.c): the window around 0x800000000 is refused, also by a range that only touches it, and by
 * what two small numbers side by side look like when they are taken for an address. Everything the logs of the console name goes through. */
static void test_door(void) {
    static const uint64_t no[] = { 0x800000000ull, 0x800000008ull, 0x800003ff8ull, 0x7ff000000ull, 0x800ffffffull, 0ull, 0x1000ull, 0x8000000000000000ull };
    static const uint64_t yes[] = { 0x7ef0bca00ull, 0x80ba0e9a0ull, 0x802ae45c0ull, 0x819e3d630ull, 0x1055c20000ull, 0x5edd4000ull, 0x200a00000ull, 0xfbdcf90000ull };
    uint32_t i, was = proc_va_refused(), pair[2] = { 0u, 8u };
    uint64_t p;
    uint8_t b[8];
    for (i = 0; i < sizeof(no) / sizeof(no[0]); i++) assert(!proc_va_ok(no[i], 8u));
    for (i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) assert(proc_va_ok(yes[i], 8u));
    memcpy(&p, pair, 8u);
    assert(!proc_va_ok(p, 8u) && !proc_va_ok(0x7feffffffull, 2u) && proc_va_ok(0x7feffffffull, 1u) && proc_va_ok(0x801000000ull, 8u));
    assert(proc_read(1u, p, b, 8u) == -1 && proc_write(1u, p, b, 8u) == -1);
    assert(proc_va_refused() == was + 12u);
}

int main(void) {
    uint32_t pct;
    test_door();
    run(67, 1, 0);  /* mod-4 aligned: exact 2560x1440 */
    assert(g_res_w == 2560 && g_res_h == 1440 && g_heap_pages > HEAP_PAGES_STOCK && g_heap_pages <= 0x3900);
    run(70, 1, 0);  /* measured clean with 0x4000 pages: 2688x1512, no array move */
    assert(g_res_w == 2688 && g_res_h == 1512 && g_heap_pages <= HEAP_PAGES_ARRAY);
    run(80, 1, 0);  /* measured clean: 3072x1728 with 0x5c00 pages (array moved) */
    assert(g_res_w == 3072 && g_res_h == 1728 && g_heap_pages > HEAP_PAGES_ARRAY && g_heap_pages <= 0x5c00);
    run(90, 1, 0);  /* measured clean: 3456x1944 with 0x7880 pages */
    assert(g_res_w == 3456 && g_res_h == 1944 && g_heap_pages <= 0x7900);
    run(100, 1, 0); /* measured clean: native 3840x2160 with 0x9a40 pages */
    assert(g_res_w == 3840 && g_res_h == 2160 && g_heap_pages <= 0x9a40 && g_heap_pages <= HEAP_PAGES_MAX);
    run(60, 1, 0);  /* below stock: no heap change */
    assert(g_res_w == 2304 && g_res_h == 1296 && g_heap_pages == 0);
    run(67, 0, 0);  /* without pro_highres: mod-4 size, no heap */
    assert(g_res_w == 2560 && g_res_h == 1440 && g_heap_pages == 0);
    run(50, 0, 1440);
    assert(g_res_w == 1280 && g_res_h == 720);
    run(67, 0, 1440); /* Issue #25: 1728x972 (even half-res 864x486, no RGB edge speckles) */
    assert(g_res_w == 1728 && g_res_h == 972);
    run(67, 0, 1080);
    assert(g_res_w == 1280 && g_res_h == 720);
    run(0, 1, 0);
    assert(g_scale == 0.0f && g_heap_pages == 0);

    /* Exhaustive check: every res_pct 25..100 on 4K/1440p/1080p must be divisible by 4. */
    for (pct = MIN_RES_PCT; pct <= MAX_RES_PCT; pct++) {
        uint32_t outs[3] = { 0, 1440, 1080 };
        int i;
        for (i = 0; i < 3; i++) {
            g_cfg.res_pct = pct; g_cfg.pro_highres = 0; g_cfg.output_res = outs[i];
            compute_resolution();
            assert((g_res_w & 3u) == 0 && (g_res_h & 3u) == 0);
        }
    }
    {
        int32_t d = 0;
        uint32_t hz = 999u;
        uint8_t built[sizeof(FORCE120_CAVE)];
        assert(sizeof(FORCE120_CAVE) == 111u);
        assert(NEW_ARRAY_END_RVA <= FORCE120_STATUS_RVA);
        build_force120_cave(built, FORCE120_CAVE_RVA);
        assert(built[7] == 0x4c && built[8] == 0x8d && built[9] == 0x25);
        memcpy(&d, &built[10], 4);
        assert((uint32_t)(FORCE120_CAVE_RVA + 14u + (uint32_t)d) == FORCE120_SYM_RVA);
        memcpy(&d, &built[0x48], 4);
        assert((uint32_t)(FORCE120_CAVE_RVA + 0x50u + (uint32_t)d) == FORCE120_STATUS_RVA);
        memcpy(&d, &built[0x54], 4);
        assert((uint32_t)(FORCE120_CAVE_RVA + 0x59u + (uint32_t)d) == FORCE120_STATUS_RVA);
        memcpy(&d, &built[0x5d], 4);
        assert((uint32_t)(FORCE120_CAVE_RVA + 0x65u + (uint32_t)d) == FORCE120_STATUS_RVA);
        assert(0x18 + (int8_t)FORCE120_CAVE[0x17] == 0x65);
        assert(0x2f + (int8_t)FORCE120_CAVE[0x2e] == 0x52);
        assert(0x46 + (int8_t)FORCE120_CAVE[0x45] == 0x52);
        assert(0x52 + (int8_t)FORCE120_CAVE[0x51] == 0x65);
        assert(0x5b + (int8_t)FORCE120_CAVE[0x5a] == 0x65);
        assert(FORCE120_CAVE[110] == 0xc3);
        {
            uint8_t alt[sizeof(FORCE120_CAVE)];
            build_force120_cave(alt, 0x8f68000u);
            memcpy(&d, &alt[10], 4);
            assert((uint32_t)(0x8f68000u + 14u + (uint32_t)d) == FORCE120_SYM_RVA);
            memcpy(&d, &alt[0x48], 4);
            assert((uint32_t)(0x8f68000u + 0x50u + (uint32_t)d) == FORCE120_STATUS_RVA);
            memcpy(&d, &alt[0x54], 4);
            assert((uint32_t)(0x8f68000u + 0x59u + (uint32_t)d) == FORCE120_STATUS_RVA);
            memcpy(&d, &alt[0x5d], 4);
            assert((uint32_t)(0x8f68000u + 0x65u + (uint32_t)d) == FORCE120_STATUS_RVA);
        }
        assert(parse_refresh_hz("auto", &hz) == 0 && hz == REFRESH_HZ_AUTO);
        assert(parse_refresh_hz(" AUTO # comment\n", &hz) == 0 && hz == REFRESH_HZ_AUTO);
        assert(parse_refresh_hz("60", &hz) == 0 && hz == REFRESH_HZ_60);
        assert(parse_refresh_hz("120", &hz) == 0 && hz == REFRESH_HZ_120);
        assert(parse_refresh_hz("90", &hz) == -1);
        assert(sizeof(struct fg_rt_syms) == 6704u);
        assert(sizeof(struct fg_rt_ctx) == 256u);
        assert(NEW_ARRAY_END_RVA <= FG_RT_CTX_RVA);
        assert(FG_RT_CTX_RVA + sizeof(struct fg_rt_ctx) <= 0xdc87000u);
        /* Verify 120 Hz + 30 FPS SetFlipRate(3) clamp sites (hz1_max..hz3_max) */
        {
            struct patch_bundle pb;
            unsigned k;
            const uint32_t fps_vals[4] = { 30u, 40u, 60u, 120u };
            const uint32_t want_rate[4] = { 1u, 2u, 1u, 0u };
            build_patches(&pb);
            assert(memcmp(HZ1_A_CTX + 14, HZ1_C_CTX, 50) == 0);
            assert(memcmp(HZ2_A_CTX + 14, HZ2_C_CTX, 50) == 0);
            assert(memcmp(HZ3_A_CTX + 15, HZ3_C_CTX, 49) == 0);
            assert(HZ1_C_CTX[31] == 0xba && HZ1_C_CTX[32] == 0x04 && HZ1_C_CTX[38] == 0x04);
            assert(HZ2_C_CTX[31] == 0xba && HZ2_C_CTX[32] == 0x04 && HZ2_C_CTX[38] == 0x04);
            assert(HZ3_C_CTX[31] == 0xba && HZ3_C_CTX[32] == 0x04 && HZ3_C_CTX[38] == 0x04);
            for (k = 6u; k < 9u; k++)
                assert(pb.hz[k].len == 1u && pb.hz[k].patch[0] == 0x02u);
            for (k = 0u; k < 4u; k++) {
                uint32_t q = 120u / fps_vals[k];
                uint32_t edx = (q < 4u) ? q : pb.hz[6].patch[0];
                uint32_t ebx = (fps_vals[k] < 121u) ? edx : 1u;
                uint32_t rate = ebx - 1u;
                assert(rate <= 2u && rate == want_rate[k]);
            }
        }
    }

    /* ViceTuner unit tests: vt_config, vt_timecycle, vt_camera */
    {
        struct vt_config cfg, cfg2;
        char json[1024];
        const char *tmp_cfg = "/tmp/vt_test_config.txt";
        vt_config_defaults(&cfg);
        assert(cfg.skip_intro == 0);
        assert(vt_config_set_kv(&cfg, "skip_intro", "2") == 0 && cfg.skip_intro == 1);
        /* Out of the box: native image, 30 -> 60, low controller lag */
        assert(cfg.fps == 30u && cfg.res_pct == 0u && cfg.fg == 1u && cfg.fg_mode == 1u && cfg.reflex == 1u &&
               cfg.web_port == 6160u);
        assert(vt_config_set_kv(&cfg, "fps", "30") == 0 && cfg.fps == 30u);
        assert(vt_config_set_kv(&cfg, "fps", "999") == 0 && cfg.fps == 120u);
        assert(vt_config_set_kv(&cfg, "refresh_hz", "auto") == 0 && cfg.refresh_hz == 0u);
        assert(vt_config_set_kv(&cfg, "refresh_hz", "120") == 0 && cfg.refresh_hz == 120u);
        assert(vt_config_set_kv(&cfg, "drs", "75") == 0 && cfg.drs == 0u);
        assert(vt_config_set_kv(&cfg, "drs", "40") == 0 && cfg.drs == 40u);
        assert(vt_config_set_kv(&cfg, "preset", "15") == 0 && cfg.preset == 15u);
        assert(vt_config_set_kv(&cfg, "preset", "99") == 0 && cfg.preset == 0u);
        assert(vt_config_set_kv(&cfg, "fg", "2") == 0 && cfg.fg == 0u && cfg.lfc == 1u); /* v2.0.0's VRR LFC */
        assert(vt_config_set_kv(&cfg, "fg", "1") == 0 && cfg.fg == 1u);
        assert(vt_config_set_kv(&cfg, "lfc", "7") == 0 && cfg.lfc == 1u);
        assert(vt_config_set_kv(&cfg, "daemon", "1") == 0);
        assert(cfg.fg_mode == 1 && !cfg.fg_enhanced_hud);
        assert(vt_config_set_kv(&cfg, "fg_mode", "4") == 0 && cfg.fg_mode == 1);
        assert(vt_config_set_kv(&cfg, "fg_mode", "3") == 0);
        assert(vt_config_set_kv(&cfg, "fg_enhanced_hud", "1") == 0);
        assert(vt_config_set_kv(&cfg, "unknown_key", "1") == -1);
        assert(!cfg.fg_measure && vt_config_set_kv(&cfg, "fg_measure", "7") == 0 && cfg.fg_measure == 1u);
        assert(!cfg.fg_follow && vt_config_set_kv(&cfg, "fg_follow", "9") == 0 && cfg.fg_follow == 8u);
        assert(!cfg.fg_even && vt_config_set_kv(&cfg, "fg_even", "9") == 0 && cfg.fg_even == 6u);
        assert(cfg.fg_tune == 1u && vt_config_set_kv(&cfg, "fg_tune", "0") == 0 && !cfg.fg_tune);
        cfg.fg_run = 4321u, cfg.fg_odd = 1u, cfg.fg_queue_dead = 1u;
        assert(vt_config_set_kv(&cfg, "fg_run_mark", "0,0,0,0,0") == 0 && cfg.fg_run == 4321u);      /* never from the page */
        assert(vt_config_set_kv(&cfg, "fg_copy", "1") == 0 && cfg.fg_copy == 4u && vt_config_set_kv(&cfg, "fg_image", "0") == 0 && cfg.fg_shaders == 8u);
        assert(vt_config_set_kv(&cfg, "fg_copy_mark", "4,0,00,0,23,00,bfa6a05a") == 0 && vt_config_set_kv(&cfg, "fg_climb", "1") == 0);     /* an older page or file */
        assert(vt_config_set_kv(&cfg, "fg_now", "1") == 0 && cfg.ask_now == 1u && vt_config_set_kv(&cfg, "fg_measure", "1") == 0 && cfg.ask_measure == 1u);      /* they ask, and are not in the file */
        assert(vt_config_save(&cfg, tmp_cfg) == 0);
        vt_config_defaults(&cfg2);
        assert(vt_config_load(&cfg2, tmp_cfg) == 0);
        assert(cfg2.skip_intro == 1);
        assert(cfg2.fg_mode == 3 && cfg2.fg_enhanced_hud == 1);
        assert(cfg2.fg_follow == 8u && cfg2.fg_even == 6u && !cfg2.fg_tune);
        assert(cfg2.fg_run == 4321u && cfg2.fg_odd == 1u && cfg2.fg_queue_dead == 1u && !cfg2.fg_fell && cfg2.fg_copy == 4u && !cfg2.fg_image && !cfg2.ask_now && !cfg2.ask_measure && cfg2.fg_measure == 1u);
        assert(vt_config_save(&cfg, tmp_cfg) == 0 && vt_config_load(&cfg2, tmp_cfg) == 0);
        assert(cfg2.fps == cfg.fps && cfg2.refresh_hz == cfg.refresh_hz &&
               cfg2.drs == cfg.drs && cfg2.fg == cfg.fg && cfg2.lfc == cfg.lfc);
        /* the picture's own pass: as the game is unless somebody asked, and what makes no sense is that too */
        assert(!cfg.img_bands && !cfg.img_look && cfg.img_light == 100u && cfg.img_color == 100u && cfg.img_warm == 50u);
        cfg2.img_bands = cfg2.img_look = 1u, cfg2.img_light = 120u, cfg2.img_color = 0u, cfg2.img_warm = 80u;
        assert(vt_config_save(&cfg2, tmp_cfg) == 0 && vt_config_load(&cfg2, tmp_cfg) == 0 && cfg2.img_bands == 1u && cfg2.img_look == 1u && cfg2.img_light == 120u && !cfg2.img_color && cfg2.img_warm == 80u);
        cfg2.img_bands = cfg2.img_look = 7u, cfg2.img_light = 0u, cfg2.img_color = 151u, cfg2.img_warm = 101u;
        vt_config_clamp(&cfg2);
        assert(!cfg2.img_bands && !cfg2.img_look && cfg2.img_light == 100u && cfg2.img_color == 100u && cfg2.img_warm == 50u);
        remove(tmp_cfg);
        /* the page gets all settings through cfg_json[1152] in vt_web.c, and nothing there would notice that they were cut */
        memset(&cfg2, 0xff, sizeof(cfg2));
        vt_config_clamp(&cfg2);
        cfg2.pro_highres = cfg2.fg_mode = 1u;
        cfg2.output_res = 1440u, cfg2.refresh_hz = 120u, cfg2.web_port = 65535u, cfg2.fg_dof_focus = 100u, cfg2.drs = cfg2.auto_fps = 60u;
        assert(vt_config_to_json(&cfg2, json, sizeof(json)) < 1152);
        int jlen = vt_config_to_json(&cfg, json, sizeof(json));
        assert(strstr(json, "\"skip_intro\":1") != NULL);
        assert(jlen < 1152); /* vt_web status buffer */
        assert(jlen > 20 && jlen < (int)sizeof(json));
        assert(strstr(json, "\"fg_mode\":3,\"fg_enhanced_hud\":1") != NULL);
        assert(strstr(json, "\"drs\":40") != NULL);

        struct vt_sliders sl;
        struct vt_shm shm;
        uint32_t p;
        for (p = 0; p < VT_PRESET_COUNT; p++) {
            assert(vt_preset_name(p) != NULL && vt_preset_name(p)[0] != '\0');
            vt_sliders_from_preset(&sl, p);
            vt_build_shm(&shm, p, &sl, 1.0f);
            assert(shm.count <= VT_TC_MAX_ENTRIES);
        }
        sl.saturation = 99.0f;
        sl.exposure = -99.0f;
        vt_sliders_clamp(&sl);
        assert(sl.saturation <= 2.5f && sl.exposure >= -3.0f);

        struct vt_camera_cfg cam;
        struct vt_camera_shm cshm;
        vt_camera_defaults(&cam);
        assert(cam.fov_scale == 1.0f && cam.aspect_mode == 0u);
        cam.fov_scale = 5.0f;
        cam.aspect_mode = 99u;
        vt_camera_clamp(&cam);
        assert(cam.fov_scale <= 1.50f && cam.aspect_mode == 0u);
        cam.aspect_mode = 1u; /* 21:9 */
        vt_camera_build_shm(&cshm, &cam);
        assert(cshm.fov_scale <= 1.41f && cshm.aspect_scale > 1.30f && cshm.aspect_scale < 1.35f);

        /* Verify all 82 reversible Anti-Downgrade patch sites (01.002 + 01.003.001) */
        const struct vt_patch_site *groups[6] = {
            VT_SKY_FIX_SITES, VT_SKY_FIX_SITES_003,
            VT_LOD_LOCK_SITES, VT_LOD_LOCK_SITES_003,
            VT_QUALITY_LOCK_SITES, VT_QUALITY_LOCK_SITES_003
        };
        const size_t counts[6] = {
            VT_SKY_FIX_COUNT, VT_SKY_FIX_COUNT,
            VT_LOD_LOCK_COUNT, VT_LOD_LOCK_COUNT,
            VT_QUALITY_LOCK_COUNT, VT_QUALITY_LOCK_COUNT
        };
        int g;
        for (g = 0; g < 6; g++) {
            size_t idx;
            for (idx = 0; idx < counts[g]; idx++) {
                const struct vt_patch_site *s = &groups[g][idx];
                assert(s->rva > 0u && s->len >= 7u && s->len <= 10u);
                assert(memcmp(s->orig, s->patched, s->len) != 0);
            }
        }
        /* Verify live DRS multiple-of-32 width alignment guarantees even rh for all pct 45..100 */
        {
            const uint32_t outs[3][2] = { {3840u, 2160u}, {2560u, 1440u}, {1920u, 1080u} };
            int oi;
            for (oi = 0; oi < 3; oi++) {
                uint32_t ow = outs[oi][0], oh = outs[oi][1], pct;
                for (pct = 45u; pct <= 100u; pct++) {
                    uint32_t rw = ((ow * pct + 50u) / 100u + 16u) & ~31u;
                    if (rw < 640u) rw = 640u;
                    if (rw > ow) rw = ow;
                    float sc = ((float)rw + 0.45f) / (float)ow;
                    uint32_t rh = (uint32_t)((float)oh * sc);
                    assert((rw & 3u) == 0u);
                    assert((rh & 1u) == 0u);
                }
            }
        }
        /* Verify fast-path AOB signature matcher finds shifted sites (even when patch bytes differ) */
        {
            uint8_t buf[512];
            struct patch_site ps;
            memset(buf, 0x90, sizeof(buf));
            memset(&ps, 0, sizeof(ps));
            ps.name = "fps_test";
            ps.rva  = 0x4373e51u;
            ps.len  = 7u;
            ps.ctx  = SITE1_CTX;
            memcpy(buf + 137u, SITE1_CTX, 64u);
            /* Mutate patch bytes inside [CTX_OFF .. CTX_OFF+len) to simulate already-patched code */
            memset(buf + 137u + CTX_OFF, 0xCC, ps.len);
            assert(aob_find_in_buf(buf, sizeof(buf), &ps) == (int)(137u + CTX_OFF));
            /* Corrupt one byte outside the patch window -> must not match */
            buf[137u + 5u] ^= 0xffu;
            assert(aob_find_in_buf(buf, sizeof(buf), &ps) == -1);
        }
        /* Verify heap_pages_for() clamps negative MB cleanly (no uint32_t UB wrap) */
        {
            assert(heap_pages_for(960u, 540u) == 0u);
            assert(heap_pages_for(640u, 360u) == 0u);
            run(25u, 1u, 0u);
            assert(g_heap_pages == 0u);
        }
        /* Verify strict vt_config parsing, legacy priority & atomic save/load */
        {
            struct vt_config c;
            vt_config_defaults(&c);
            assert(vt_config_set_kv(&c, "fps", "abc") == -1);
            assert(vt_config_set_kv(&c, "fps", "60abc") == -1);
            assert(vt_config_set_kv(&c, "fps", "-10") == -1);
            assert(vt_config_set_kv(&c, "sl_color_temp", "nan") == -1);
            assert(vt_config_set_kv(&c, "sl_color_temp", "inf") == -1);
            assert(c.fps == 30u); /* untouched after invalid inputs */
            assert(vt_config_set_kv(&c, "fps", "40") == 0 && c.fps == 40u);
            assert(vt_config_set_kv(&c, "atw", "0") == 0 && c.atw == 0u);
            assert(vt_config_set_kv(&c, "no_lens_dist", "1") == 0 && c.no_lens_dist == 1u);
            assert(vt_config_set_kv(&c, "sl_color_temp", "-0.35") == 0 && c.sliders_custom == 1u);

            const char *p = "/tmp/vt_test_cfg.txt";
            assert(vt_config_save(&c, p) == 0);
            struct vt_config c2;
            assert(vt_config_load(&c2, p) == 0);
            assert(c2.fps == 40u && c2.atw == 0u && c2.no_lens_dist == 1u);
            assert(c2.sliders_custom == 1u && fabsf(c2.sl_color_temp - (-0.35f)) < 0.01f);
            unlink(p);

            /* fg_queue=0 written before revision 3 was no choice, unless the brake had left it; afterwards it is kept. reflex=0 of revision 2 stays */
            {
                static const char *const file[3] = { "cfg_rev=2\nfg=1\nreflex=0\nfg_queue_mark=0,0,0,00,1\nfg_queue=0\n", "cfg_rev=2\nfg=1\nfg_queue_mark=0,0,1,00,1\nfg_queue=0\n", "cfg_rev=3\nfg=1\nfg_queue=0\n" };
                uint32_t i;
                for (i = 0u; i < 3u; i++) {
                    FILE *rf = fopen(p, "w");
                    assert(rf);
                    fputs(file[i], rf);
                    fclose(rf);
                    assert(vt_config_load(&c2, p) == 0 && c2.fg_queue && (i || !c2.reflex));       /* up to revision 4 a 0 may have been the brake's: on, once */
                    assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && c2.fg_queue);
                }
                c2.fg_queue = 0u;
                assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && !c2.fg_queue);
                unlink(p);
            }
            /* reflex=0 written before revision 2 was never a choice; afterwards it is kept */
            {
                FILE *rf = fopen(p, "w");
                assert(rf);
                fputs("fps=30\nres_pct=0\nmotion_blur=1\nfg=1\nreflex=0\n", rf);
                fclose(rf);
                assert(vt_config_load(&c2, p) == 0 && c2.reflex == 1u);
                assert(c2.fps == 30u && c2.res_pct == 0u && c2.fg == 1u);
                c2.reflex = 0u;
                assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && c2.reflex == 0u);
                rf = fopen(p, "w");
                assert(rf);
                fputs("fps=60\nres_pct=50\nreflex=2\n", rf); /* no fg= line: written before it existed */
                fclose(rf);
                assert(vt_config_load(&c2, p) == 0 && c2.reflex == 2u && c2.fg == 0u && c2.fps == 60u);
                c2.reflex = 2u;
                assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && c2.reflex == 2u);
                unlink(p);
            }

            /* low_* saved up to 2.4.3b did nothing on a protected copy: a file without low_ask= asks about those that are on */
            {
                FILE *rf = fopen(p, "w");
                assert(rf);
                fputs("cfg_rev=2\nlow_shadows=1\nlow_reflections=1\nlow_volumetric=1\nlod_scale=80\nlow_bvh=0\nfg=1\n", rf);
                fclose(rf);
                assert(vt_config_load(&c2, p) == 0 && c2.low_ask == (VT_LOW_SHADOWS | VT_LOW_REFL | VT_LOW_VOL));
                assert(c2.low_shadows == 1u && c2.low_reflections == 1u && c2.low_volumetric == 1u && c2.lod_scale == 80u);
                /* not answered: asked again after a restart. The same value once more is no answer, nor is asking more */
                assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && c2.low_ask == 7u);
                assert(!vt_config_set_kv(&c2, "low_shadows", "1") && !vt_config_set_kv(&c2, "low_ask", "31") && c2.low_ask == 7u);
                assert(!vt_config_set_kv(&c2, "lod_scale", "0") && c2.low_ask == 7u);
                assert(vt_config_to_json(&c2, json, sizeof(json)) < 1152 && strstr(json, "\"low_ask\":7,") != NULL);
                assert(!vt_config_set_kv(&c2, "low_shadows", "2") && c2.low_ask == 6u);
                assert(!vt_config_set_kv(&c2, "low_ask", "31") && c2.low_ask == 6u);
                assert(!vt_config_set_kv(&c2, "low_volumetric", "0") && c2.low_ask == 2u);
                assert(!vt_config_set_kv(&c2, "low_ask", "0") && c2.low_reflections == 1u && c2.low_ask == 0u);
                assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && c2.low_ask == 0u && c2.low_reflections == 1u);
                assert(!vt_config_set_kv(&c2, "low_bvh", "1") && c2.low_ask == 0u);
                rf = fopen(p, "w");
                assert(rf);
                fputs("low_shadows=0\nlow_ask=x\nlow_bvh=1\n", rf);   /* damaged: asks, and only about what is on */
                fclose(rf);
                assert(vt_config_load(&c2, p) == 0 && c2.low_ask == VT_LOW_BVH);
                rf = fopen(p, "w");
                assert(rf);
                fputs("low_ask=0\nlow_shadows=1\n", rf);              /* written by hand: 0 is an answer */
                fclose(rf);
                assert(vt_config_load(&c2, p) == 0 && c2.low_ask == 0u && c2.low_shadows == 1u);
                assert(vt_config_load(&c2, "/nonexistent/x") != 0 && c2.low_ask == 0u);
                unlink(p);
            }

            /* no_vignette=1 does nothing on a protected copy: and dark_edges=1 goes in only when he chooses it: not by itself, and one from before revision 4 goes back once */
            {
                static const struct { const char *file; uint32_t dark, by; } F[] = {
                    { "xom_seen=1\nno_vignette=1\n", 0u, 0u }, { "cfg_rev=3\nxom_seen=1\ndark_edges=1\nedges_auto=0\n", 0u, 0u }, { "dark_edges=1\nedges_auto=0\nxom_seen=1\ncfg_rev=4\n", 1u, 0u }, { "cfg_rev=3\nxom_seen=1\ndark_edges=1\nedges_auto=1\n", 0u, 0u },
                    { "xom_seen=1\nno_vignette=0\n", 0u, 0u }, { "xom_seen=1\n", 0u, 0u },
                    { "no_vignette=1\n", 0u, 2u }, { "xom_seen=0\nno_vignette=0\n", 0u, 2u },
                    { "xom_seen=1\nno_vignette=1\ndark_edges=0\n", 0u, 0u }, { "xom_seen=1\nno_vignette=1\ndark_edges=4\n", 4u, 0u },
                    { "xom_seen=1\nno_vignette=1\ndark_edges=0\nedges_auto=x\n", 0u, 0u }, { "xom_seen=1\nno_vignette=1\ndark_edges=0\nedges_auto=9\n", 0u, 0u },
                    { "xom_seen=1\nno_vignette=1\ndark_edges=0\nedges_auto=2\n", 0u, 0u } };
                for (uint32_t i = 0u; i < sizeof(F) / sizeof(F[0]); i++) {
                    FILE *rf = fopen(p, "w");
                    assert(rf);
                    fputs(F[i].file, rf);
                    fclose(rf);
                    assert(vt_config_load(&c2, p) == 0 && c2.dark_edges == F[i].dark && c2.edges_auto == F[i].by);
                    assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && c2.dark_edges == F[i].dark && c2.edges_auto == F[i].by);
                    c2.xom_seen = 1u;                       /* the first protected game */
                    assert(vt_config_edges_wish(&c2) == (F[i].by == 2u) && !vt_config_edges_wish(&c2));
                    assert(c2.dark_edges == (F[i].dark) && c2.edges_auto < 2u);
                }
                c2.dark_edges = c2.edges_auto = 1u;
                assert(!vt_config_set_kv(&c2, "edges_auto", "2") && c2.edges_auto == 1u && !vt_config_set_kv(&c2, "edges_auto", "0") && !c2.edges_auto && c2.dark_edges == 1u);
                assert(!vt_config_set_kv(&c2, "edges_auto", "1") && !c2.edges_auto);
                c2.edges_auto = 1u;
                assert(vt_config_to_json(&c2, json, sizeof(json)) < 1152 && strstr(json, "\"dark_edges\":1,\"edges_auto\":1,\"view_pct\":") != NULL);
                assert(!vt_config_set_kv(&c2, "dark_edges", "0") && !c2.edges_auto);        /* Original: his choice, and it stays */
                assert(vt_config_save(&c2, p) == 0 && vt_config_load(&c2, p) == 0 && !c2.dark_edges && !c2.edges_auto && c2.no_vignette == 1u);
                assert(vt_config_load(&c2, "/nonexistent/x") != 0 && !c2.dark_edges && !c2.edges_auto);
                unlink(p);
            }

            /* Legacy fg=2 migrates to lfc=1, unless explicit lfc=0 is also present */
            FILE *lf = fopen(p, "w");
            assert(lf != NULL);
            fprintf(lf, "fg=2\n");
            fclose(lf);
            assert(vt_config_load(&c2, p) == 0 && c2.fg == 0u && c2.lfc == 1u);

            lf = fopen(p, "w");
            assert(lf != NULL);
            fprintf(lf, "fg=2\nlfc=0\n");
            fclose(lf);
            assert(vt_config_load(&c2, p) == 0 && c2.fg == 0u && c2.lfc == 0u);
            unlink(p);
        }
        /* Issue #130: skipped[] prunes exited PIDs and evicts oldest instead of log flooding */
        {
            uint32_t skipped[MAX_SKIPPED];
            unsigned skipped_n = 0;
            struct eboot_proc procs[2];
            uint32_t pid;
            for (pid = 100u; pid < 180u; pid++)
                add_skipped_pid(skipped, &skipped_n, pid);
            assert(skipped_n == MAX_SKIPPED);
            assert(!is_skipped_pid(skipped, skipped_n, 100u)); /* oldest evicted */
            assert(is_skipped_pid(skipped, skipped_n, 179u));  /* newest tracked */
            procs[0].pid = 150u;
            procs[1].pid = 179u;
            prune_skipped_pids(skipped, &skipped_n, procs, 2u);
            assert(skipped_n == 2u);
            assert(is_skipped_pid(skipped, skipped_n, 150u));
            assert(is_skipped_pid(skipped, skipped_n, 179u));
            assert(!is_skipped_pid(skipped, skipped_n, 178u));
        }
        /* Issue #131: fg=1 + refresh_hz=60 clamps FPS */
        {
            struct vt_config c;
            vt_config_defaults(&c);
            c.fps = 60u;
            c.fg = 1u;
            c.refresh_hz = REFRESH_HZ_60;
            g_xom_mode = 0;
            sync_from_vt_config(&c);
            assert(g_cfg.fps == 30u);
            g_xom_mode = 1;
            sync_from_vt_config(&c);
            assert(g_cfg.fps == 30u);       /* since 1.0 the bridge says it (fps_gate): more than 30 only without generation and with its mark */
            g_xom_mode = 0;
        }
    }
    puts("all resolution, 120Hz & ViceLua Tuner checks passed");
    return 0;
}
