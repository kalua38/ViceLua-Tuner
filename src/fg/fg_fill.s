/* RELEASED: 1 */
/* VGPRS: 32
 * PREPASS: 1   (fg_inter_pre.s runs before a fill too: it finds the subtitle box, the minimap and the reticle)
 *
 * Native PS5 Oberon (gfx1013) compute shader: cover image for a late frame ("fill").
 *
 * The real frame N is on screen and N+1 will miss its vblank. Instead of showing N twice this draws the picture as it
 * would be S frames after N (S = "ahead": 1/3, or 1/2 for a second fill in a row), only from N and one older image that
 * lies "back" frames before N: the real N-1 (1), a generated one (1/2, 1/3, 2/3, 3/4), or the first fill (-1/3).
 *
 * For every output pixel p it looks for the surface that will be there: source q = p + d, where d is S times the
 * vector stored at q (a fixed point), taking the nearest surface when two of them land on p. Where nothing
 * lands a hole opens behind an object: it is filled with what the older image showed there, checked with the depth and
 * the vectors of N-1, or else with the background next to the object. What belongs to the screen (subtitles, HUD,
 * minimap, reticle) stays still, also a line that has just appeared, and the letters at the top right when the game has begun to
 * draw N+1 over the older image and its interface is not there yet. A cut shows the real frame N; a flash or a fade
 * keeps moving, all of it.
 *
 * Dispatch: Wave64, 8x8 threads/group, (out_w/8) x (out_h/8) groups, no scratch, no LDS. SGPRs up to s105.
 *   s[0:1] = desc_table_va (INTERFAZ.md):
 *     +0x00: T# curr (N)          +0x20: T# older image      +0x40: T# out
 *     +0x60: T# vectors of N      +0xe0: T# depth of N       (RG16F, R16F reversed-Z: the private copies)
 *     +0x80: u32 vel_w, vel_h, vel_ok, max_x     +0x90: u32 max_y, -, hud_mm_x, hud_mm_y
 *     +0xa0: f32 inv_out_w, inv_out_h, half_out_w, half_out_h     +0xb0: u32 -, -, ret_x0, ret_y0
 *     +0xb0, +0xb4: with bit 31 set by the pre-pass (fg_inter_pre.s) the subtitle box in curr and in the older image: bits 26:24 lines
 *            (0 = none), 23:12 last column, 11:0 first column; else the size of the output, and no box
 *     +0x98, +0x9c and ret_x0, ret_y0 (what never moves) are also corrected there: only where a map or a reticle is drawn
 *     +0xc0: u32 -, depth_ok, -, flags. Bit 1 of depth_ok, from the small pass: there are masks of the game's own interface, one bit per
 *            pixel (fg_inter_pre.s), at +0x160 the address of that of N, at +0x168 of the older image. Then nothing is guessed about box,
 *            letters, stars, map and reticle: what the mask of N covers at p stays, and so does p when what would land on it is interface
 *     +0xd0: f32 x 2, written here: raw vector at output pixel (1600, 1000), for the log
 *     +0xd8: f32 back             +0xdc: f32 ahead           (0: taken as 1 and 1/3)
 *     +0x100: T# vectors of N-1   +0x120: T# depth of N-1    (always loaded, read only if bit 22 is set)
 *   flags: bits[15:8] RCAS, [17:16] depth_fx, [31:24] dof_focus as in fg_blend.s;  bit 22: the copies of N-1 are
 *          valid;  the rest is ignored.
 *   s2, s3 = workgroup id x, y;  v0, v1 = local id x, y
 *
 * SGPRs: s[4:11] curr, s[12:19] older, s[20:27] depth N (T# out at the end), s[28:35] vectors N, s[36:43] vectors
 * N-1, s[44:51] depth N-1, s[52:71] constants, s72.. scale factors, s[86:99] lane masks and scratch, s77 = back/S, s100 = 1/S,
 * s101 = 1 + 1/S, s60, s61 = subtitle box in curr and older, s78, s103 = flags, s104 = (1 + S)/2, s105 = back.
 * The reads go through the caches (no glc/dlc) like in fg_blend.s: same ACQUIRE_MEM before the dispatch. */
.text
.globl fg_fill_main
.p2align 8
fg_fill_main:
    s_load_dwordx16 s[4:19],  s[0:1], 0x00 glc dlc /* T# curr, older */
    s_load_dwordx8 s[20:27],  s[0:1], 0xe0 glc dlc /* T# depth N */
    s_load_dwordx8 s[28:35],  s[0:1], 0x60 glc dlc /* T# vectors N */
    s_load_dwordx16 s[36:51], s[0:1], 0x100 glc dlc /* T# vectors, depth N-1 */
    s_load_dwordx16 s[52:67], s[0:1], 0x80 glc dlc /* vel_w, vel_h, vel_ok, max_x | max_y, -, mm_x, mm_y | 1/w, 1/h, w/2, h/2 | -, -, ret_x0, ret_y0 */
    s_load_dwordx8 s[68:75],  s[0:1], 0xc0 glc dlc /* -, depth_ok, -, flags | -, -, back, ahead */
    s_waitcnt lgkmcnt(0)
    /* The order: upright strips of 16 blocks, as in fg_inter.s */
    s_cmpk_eq_u32 s55, 0xeff
    s_cbranch_scc0 .Lin_rows
    s_cmpk_eq_u32 s56, 0x86f
    s_cbranch_scc0 .Lin_rows
.Lin_strips:
    s_mul_i32 s3, s3, 480
    s_add_u32 s3, s3, s2                /* number of the group, 0..129599 */
    s_mul_hi_u32 s2, s3, 0xf2b9e        /* / 4320, blocks of a strip: which strip */
    s_mul_i32 s85, s2, 4320
    s_sub_u32 s3, s3, s85               /* number in the strip */
    s_and_b32 s85, s3, 15
    s_lshl_b32 s2, s2, 4
    s_add_u32 s2, s2, s85
    s_lshr_b32 s3, s3, 4
.Lin_rows:
    s_lshl_b32 s2, s2, 3
    s_lshl_b32 s3, s3, 3
    v_add_nc_u32 v2, s2, v0
    v_add_nc_u32 v3, s3, v1
    v_cvt_f32_u32 v4, v2                /* p, in v[4:5] all along */
    v_cvt_f32_u32 v5, v3
    s_mov_b64 s[94:95], 0
    s_bfe_u32 s57, s71, 0x10016         /* bit 22 */
    s_sub_u32 s85, s75, 1
    s_cmp_lt_u32 s85, 0x3f800000        /* 0 < ahead <= 1 */
    s_cselect_b32 s76, s75, 0x3eaaaaab /* S */
    s_cmp_eq_u32 s74, 0
    s_cselect_b32 s105, 1.0, s74        /* back */
    s_mov_b32 s78, 0                    /* 1 = a busy block: the cheap search */
    s_mov_b64 s[88:89], 0               /* HOLE */
    s_mov_b64 s[90:91], 0               /* K3: hole filled from N-1 */
    s_and_b32 s85, s54, s69             /* both are 0 or 1. No vectors or no depth: the real frame */
    s_cbranch_scc0 .Lplain
    s_sub_u32 s83, s52, 1
    s_sub_u32 s84, s53, 1
    /* s72, s73 = texels per output pixel;  s79, s80 = half of it;  s81, s82 = the inverse;  s74, s75 = S times it */
    v_cvt_f32_u32 v20, s52
    v_cvt_f32_u32 v21, s53
    v_mul_f32 v22, s60, v20
    v_mul_f32 v23, s61, v21
    v_rcp_f32 v30, s76
    v_rcp_f32 v24, v22
    v_rcp_f32 v25, v23
    v_mul_f32 v26, s76, v24
    v_mul_f32 v27, s76, v25
    v_mul_f32 v31, s105, v30
    v_mul_f32 v28, 0.5, v22
    v_mul_f32 v29, 0.5, v23
    v_readfirstlane_b32 s100, v30       /* 1 / S: from the source to its place in N-1, in steps d */
    v_readfirstlane_b32 s77, v31        /* back / S: the same for the older image */
    v_add_f32 v30, 1.0, v30
    v_readfirstlane_b32 s101, v30       /* 1 + 1 / S, from p */
    v_fma_f32 v30, 0.5, s76, 0.5
    v_readfirstlane_b32 s104, v30       /* (1 + S) / 2 */
    v_readfirstlane_b32 s72, v22
    v_readfirstlane_b32 s73, v23
    v_readfirstlane_b32 s81, v24
    v_readfirstlane_b32 s82, v25
    v_readfirstlane_b32 s74, v26
    v_readfirstlane_b32 s75, v27
    v_readfirstlane_b32 s79, v28
    v_readfirstlane_b32 s80, v29

    /* ---- own vector ---------------------------------------------------------------------------- */
    v_fma_f32 v24, v4, s72, s79
    v_fma_f32 v25, v5, s73, s80
    v_cvt_u32_f32 v24, v24
    v_cvt_u32_f32 v25, v25
    image_load v[6:7], v[24:25], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_mov_b32 s60, s64                  /* subtitle box in N and in the older image, from the pre-pass; else out_w, out_h: no box */
    s_mov_b32 s61, s65
    s_bitcmp1_b32 s69, 1
    s_cselect_b32 s60, 0, s60           /* the masks know the box */
    s_cselect_b32 s61, 0, s61
    s_mov_b64 s[64:65], 0               /* ws: motion given to the sky, which has no vectors */
    v_cvt_f32_u32 v20, s2
    v_cvt_f32_u32 v21, s3
    v_add_f32 v20, 4.0, v20             /* centre of the block + 0.5 */
    v_add_f32 v21, 4.0, v21
    s_waitcnt vmcnt(0)
    s_cmpk_eq_u32 s2, 1600
    s_cbranch_scc1 .Lprobe
.Lprobe_done:
    v_add_f32_e64 v22, |v6|, |v7|
    v_mul_f32 v6, s74, v6
    v_mul_f32 v7, s75, v7
    v_cmp_nge_f32_e64 s[86:87], 0x457a0000, v22 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    s_cmp_lg_u64 s[86:87], 0
    s_cbranch_scc1 .Lsky
.Lsky_done:

    /* ---- what lands on this block? ---------------------------------------------------------------
     * ec = motion of the centre pixel. The 64 lanes look at 64 texels around the place where the block comes
     * from: 16 groups of 4, each inside one 8x4 cache line, 32x32 texels in all; with a fast background half of
     * them look around the block itself, where the player's car or character is. A texel lands here when its
     * position minus its motion is within 12 px of the centre. If all of those and all the lanes agree with ec
     * there is no edge: one more step of the fixed point (the vector found at p + e0) is enough. */
    s_mov_b64 exec, 0x8000000           /* lane 27 = pixel (3, 3) */
    v_readfirstlane_b32 s85, v6
    v_readfirstlane_b32 s96, v7
    s_mov_b64 exec, -1
    v_add_f32 v22, s85, v20
    v_add_f32 v23, s96, v21
    v_mul_f32 v22, s72, v22
    v_mul_f32 v23, s73, v23
    v_cvt_u32_f32 v22, v22
    v_cvt_u32_f32 v23, v23
    v_min_u32 v22, s83, v22
    v_min_u32 v23, s84, v23
    v_add_nc_u32 v22, 4, v22
    v_add_nc_u32 v23, 2, v23
    v_and_b32 v22, -8, v22
    v_and_b32 v23, -4, v23
    v_add_f32_e64 v30, |s85|, |s96|
    v_cmp_lt_f32 vcc, 0x41400000, v30
    s_cbranch_vccnz .Lwindow2
.Lwindow2_done:
    v_and_b32 v26, 1, v1
    v_bfe_u32 v27, v1, 1, 1
    v_lshl_add_u32 v27, v26, 1, v27
    v_lshl_add_u32 v27, v0, 2, v27     /* 4 a + 2 (b & 1) + (b >> 1 & 1) */
    v_and_b32 v28, 1, v0
    v_bfe_u32 v29, v0, 1, 1
    v_lshl_add_u32 v28, v29, 2, v28
    v_lshl_add_u32 v28, v26, 1, v28
    v_and_b32 v29, 6, v1
    v_lshl_add_u32 v28, v29, 2, v28     /* 4 (b & 6) + 2 (b & 1) + (a & 1) + 4 (a >> 1 & 1) */
    v_add3_u32 v22, v22, v27, -16
    v_add3_u32 v23, v23, v28, -16
    image_load v[24:25], v[22:23], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D /* probe */
    v_add_f32 v0, v4, v6
    v_add_f32 v1, v5, v7
    v_fma_f32 v0, v0, s72, s79
    v_fma_f32 v1, v1, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    v_min_u32 v0, s83, v0
    v_min_u32 v1, s84, v1
    image_load v[8:9], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D /* vector at p + e0 */
    v_cvt_f32_u32 v26, v22
    v_cvt_f32_u32 v27, v23
    v_add_f32 v26, 0.5, v26
    v_add_f32 v27, 0.5, v27
    v_mul_f32 v28, 0x3e23d70a, v30      /* 0.16 */
    v_max_f32 v28, 0x3fa00000, v28      /* tolerance: max(1.25, 0.16 |ec|) */
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v29, |v24|, |v25|
    v_mul_f32 v24, s74, v24
    v_mul_f32 v25, s75, v25
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v29 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_fma_f32 v26, v26, s81, -v24
    v_fma_f32 v27, v27, s82, -v25
    v_sub_f32 v26, v26, v20
    v_sub_f32 v27, v27, v21
    v_max_f32_e64 v26, |v26|, |v27|
    v_cmp_ge_f32_e64 s[98:99], 0x41400000, v26
    s_andn2_b64 s[98:99], s[98:99], vcc /* lands here */
    v_subrev_f32 v26, s85, v24
    v_subrev_f32 v27, s96, v25
    v_add_f32_e64 v26, |v26|, |v27|
    v_cmp_gt_f32 vcc, v26, v28
    s_and_b64 s[98:99], vcc, s[98:99]   /* and moves otherwise: kept for the edge path */
    v_add_f32_e64 v29, |v8|, |v9|
    v_mul_f32 v8, s74, v8
    v_mul_f32 v9, s75, v9
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v29 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_cndmask_b32_e64 v8, v8, s64, vcc
    v_cndmask_b32_e64 v9, v9, s65, vcc
    s_and_b64 s[94:95], vcc, s[86:87]    /* sky that comes from sky */
    v_subrev_f32 v26, s85, v8
    v_subrev_f32 v27, s96, v9
    v_add_f32_e64 v26, |v26|, |v27|
    v_cmp_gt_f32 vcc, v26, v28
    s_or_b64 s[92:93], s[98:99], vcc
    s_cbranch_scc1 .Ledge
    v_mov_b32 v10, v8
    v_mov_b32 v11, v9
    s_mov_b64 s[64:65], s[94:95]
.Lmotion_done:                          /* v[8:9] = offset to the source, v[10:11] = motion of what is there */

    /* ---- trend: how did that point move one frame earlier? ------------------------------------- */
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Ltrend_done
    v_fma_f32 v20, v8, s101, v4
    v_fma_f32 v21, v9, s101, v5
    v_fma_f32 v22, v20, s72, s79
    v_fma_f32 v23, v21, s73, s80
    v_cvt_u32_f32 v22, v22
    v_cvt_u32_f32 v23, v23
    v_min_u32 v22, s83, v22
    v_min_u32 v23, s84, v23
    image_load v[24:25], v[22:23], s[36:43] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_f32_e64 v26, |v8|, |v9|
    v_fma_f32 v27, 0x3dcccccd, v26, 0.5 /* 0.1 |d| + 0.5 */
    v_fma_f32 v26, 0x3e99999a, v26, 0.5 /* 0.3 |d| + 0.5 */
    s_waitcnt vmcnt(0)
    v_fma_f32 v24, -s74, v24, v8        /* change of the motion */
    v_fma_f32 v25, -s75, v25, v9
    v_add_f32_e64 v28, |v24|, |v25|
    v_cmp_ge_f32 vcc, v26, v28          /* a jump is not a trend */
    s_andn2_b64 s[92:93], vcc, s[88:89]
    v_cmp_gt_f32 vcc, v28, v27
    s_and_b64 vcc, vcc, s[92:93]
    s_cbranch_vccnz .Ltrend_check
.Ltrend_add:
    v_fma_f32 v26, v24, s104, v8
    v_fma_f32 v27, v25, s104, v9
    v_cndmask_b32_e64 v8, v8, v26, s[92:93]
    v_cndmask_b32_e64 v9, v9, v27, s[92:93]
.Ltrend_done:
    v_or_b32 v20, v8, v9
    v_cmp_ne_u32 vcc, 0, v20
    s_or_b64 vcc, vcc, s[90:91]
    s_cbranch_vccz .Lplain              /* nothing moves here */

    /* ---- screen borders: what is outside was never drawn. Within 2 |d| of the border the picture stretches
     * instead: the motion fades to 0 at the very border. ------------------------------------------ */
    v_cvt_f32_u32 v30, s55
    v_cvt_f32_u32 v31, s56
    v_fma_f32 v20, 2.0, v8, v4
    v_fma_f32 v21, 2.0, v9, v5
    v_med3_f32 v22, v20, 0, v30
    v_med3_f32 v23, v21, 0, v31
    v_cmp_neq_f32_e64 s[98:99], v22, v20
    v_cmp_neq_f32 vcc, v23, v21
    s_or_b64 vcc, vcc, s[98:99]
    s_cbranch_vccnz .Lborder
.Lborder_done:
    s_mov_b64 s[96:97], 0
    s_mov_b64 s[62:63], 0
    s_or_b32 s85, s60, s61
    s_and_b32 s85, s85, 0x7000000
    s_cbranch_scc1 .Lbox
.Lbox_done:

    /* ---- colours: curr(p), prev(p) and curr at the source --------------------------------------- */
    v_add_f32 v20, v4, v8
    v_add_f32 v21, v5, v9
    image_load v[16:19], v[2:3], s[4:11] dmask:0xf dim:SQ_RSRC_IMG_2D
    v_floor_f32 v22, v20
    v_floor_f32 v23, v21
    v_sub_f32 v8, v20, v22              /* fx, fy */
    v_sub_f32 v9, v21, v23
    v_cvt_u32_f32 v12, v22              /* x0, y0 */
    v_cvt_u32_f32 v13, v23
    image_load v[20:22], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[23:25], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* past the right / bottom edge the weight is 0 and the load reads 0 */
    v_add_nc_u32 v12, 1, v12
    image_load v[26:28], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v13, 1, v13
    image_load v[29:31], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v12, -1, v12
    image_load v[0:2], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v13, -1, v13
    s_waitcnt vmcnt(0)
    v_sub_f32 v20, v20, v16
    v_sub_f32 v21, v21, v17
    v_sub_f32 v22, v22, v18
    v_add_f32_e64 v15, |v20|, |v21|
    v_add_f32_e64 v15, v15, |v22|
    v_sub_f32 v26, v26, v23
    v_sub_f32 v27, v27, v24
    v_sub_f32 v28, v28, v25
    v_sub_f32 v29, v29, v0
    v_sub_f32 v30, v30, v1
    v_sub_f32 v31, v31, v2
    v_fma_f32 v20, v8, v26, v23
    v_fma_f32 v21, v8, v27, v24
    v_fma_f32 v22, v8, v28, v25
    v_fmac_f32_e32 v0, v8, v29
    v_fmac_f32_e32 v1, v8, v30
    v_fmac_f32_e32 v2, v8, v31
    v_sub_f32 v0, v0, v20
    v_sub_f32 v1, v1, v21
    v_sub_f32 v2, v2, v22
    v_fmac_f32_e32 v20, v9, v0
    v_fmac_f32_e32 v21, v9, v1
    v_fmac_f32_e32 v22, v9, v2
    s_cmp_lg_u64 s[62:63], 0
    s_cbranch_scc1 .Lbox_off
.Lbox_off_done:
    s_bitcmp1_b32 s69, 1
    s_cbranch_scc1 .Lm_here
.Lm_here_back:
    v_sub_f32 v26, v20, v16
    v_sub_f32 v27, v21, v17
    v_sub_f32 v28, v22, v18
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v26, v26, |v28|
    s_mov_b64 s[94:95], 0               /* LOCK */
    v_cmp_lt_f32 vcc, 0x3d75c28f, v26   /* would change by more than 0.06 */
    s_andn2_b64 s[92:93], vcc, s[90:91]
    s_cbranch_scc0 .Llock_done

    /* ---- does it belong to the screen? -----------------------------------------------------------
     * Subtitles, HUD and prompts do not move with the vectors of the world behind them. For a lane that is
     * about to change: LK = p did not change since N-1 and moving does not explain it (or the texel that is
     * about to land on p was not p's colour in N-1 either); RJ = the source did not change and differs from p. */
    v_fma_f32 v26, v6, s77, v4
    v_fma_f32 v27, v7, s77, v5
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    image_load v[26:28], v[26:27], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* the older image where p came from */
    image_load v[29:31], v[12:13], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* and at the source */
    v_sub_f32 v0, v23, v16
    v_sub_f32 v1, v24, v17
    v_sub_f32 v2, v25, v18
    v_add_f32_e64 v3, |v0|, |v1|
    v_add_f32_e64 v3, v3, |v2|
    s_mov_b64 s[102:103], 0             /* s102: 1 = a flash or a fade;  s103: 1 = the 64 points were asked */
    s_andn2_b64 s[64:65], s[86:87], s[64:65]
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v26, v16
    v_sub_f32 v14, v27, v17
    v_sub_f32 v28, v28, v18
    v_add_f32_e64 v0, |v26|, |v14|
    v_add_f32_e64 v0, v0, |v28|
    v_sub_f32 v26, v29, v16
    v_sub_f32 v28, v30, v17
    v_sub_f32 v1, v31, v18
    v_add_f32_e64 v1, |v1|, |v26|
    v_add_f32_e64 v1, v1, |v28|
    v_sub_f32 v29, v29, v23
    v_sub_f32 v30, v30, v24
    v_sub_f32 v31, v31, v25
    v_add_f32_e64 v2, |v29|, |v30|
    v_add_f32_e64 v2, v2, |v31|
    /* v0 = |old(p + m) - curr(p)|, v1 = |old(q) - curr(p)|, v2 = |old(q) - curr(q)|, v3 = |curr(q) - curr(p)|, v15 = dp, v14 = green of the first */
    s_or_b64 s[98:99], s[96:97], s[62:63]
    s_cbranch_scc1 .Lbox_ev
.Lbox_ev_done:
    v_sub_f32 v26, 0x3ea66666, v17      /* 0.325 +- 0.175 */
    v_sub_f32 v27, v26, v14
    v_cmp_gt_f32_e64 s[98:99], 0x3e333333, |v26|
    v_cmp_lt_f32_e64 vcc, 0x3e333333, |v27|
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_lt_f32 vcc, 0x3e99999a, v0    /* 0.3 */
    s_and_b64 s[98:99], s[98:99], vcc
    s_bitcmp1_b32 s69, 1
    s_cselect_b64 s[98:99], 0, s[98:99] /* a letter over its old place: the masks have said so */
    s_and_b64 s[98:99], s[98:99], s[92:93]
    s_cbranch_scc1 .Lcovered
.Lcovered_done:
    v_add_f32_e64 v26, |v6|, |v7|
    v_cmp_lt_f32 vcc, 0x3dcccccd, v26   /* p's own surface moves */
    s_and_b64 s[98:99], vcc, s[92:93]
    s_andn2_b64 s[98:99], s[98:99], s[64:65] /* not where something arrives over the sky */
    s_andn2_b64 s[62:63], s[98:99], s[86:87] /* the same, only with a vector of its own */
    v_min_f32 v26, v0, v15
    v_cmp_lt_f32 vcc, 0x3da3d70a, v26   /* 0.08: neither moving nor standing still explains it */
    s_cbranch_vccnz .Lcut
.Lcut_done:
    s_bitcmp1_b32 s69, 1                /* what belongs to the screen is known, the rest moves: none of the guesses below */
    s_cbranch_scc1 .Llock_done
    v_fma_f32 v26, -2.0, v15, v0
    v_cmp_lt_f32 vcc, 0x3d23d70a, v26
    s_and_b64 s[64:65], vcc, s[62:63]   /* standing still explains it much better: 2 dp + 0.04 */
    s_bcnt1_i32_b64 s85, s[64:65]
    s_cmp_gt_u32 s85, 23
    s_cbranch_scc1 .Lstill
.Lstill_done:
    v_mul_f32 v8, 0x40400000, v15
    v_max_f32 v8, 0x3db851ec, v8        /* max(0.09, 3 dp) */
    v_mul_f32 v9, 0x3ecccccd, v3        /* 0.4 |curr(q) - curr(p)| */
    v_cmp_gt_f32 vcc, 0x3d23d70a, v15   /* dp < 0.04 */
    s_and_b64 s[98:99], vcc, s[98:99]
    v_cmp_gt_f32 vcc, v0, v8
    s_and_b64 s[96:97], vcc, s[98:99]   /* LK */
    s_andn2_b64 s[98:99], s[98:99], s[96:97]
    s_andn2_b64 s[98:99], s[98:99], s[88:89]
    v_cmp_gt_f32 vcc, v1, v8
    s_and_b64 s[98:99], vcc, s[98:99]
    s_bcnt1_i32_b64 s85, s[98:99]
    s_cmp_gt_u32 s85, 23
    s_cbranch_scc1 .Lweak               /* the weaker evidence: 24 lanes and a shape that has not moved */
.Lweak_done:
    v_add_f32_e64 v26, |v10|, |v11|
    v_cmp_lt_f32 vcc, 0x3dcccccd, v26
    s_and_b64 s[92:93], vcc, s[92:93]
    v_cmp_gt_f32 vcc, 0x3d3851ec, v2    /* 0.045 */
    s_and_b64 s[92:93], vcc, s[92:93]
    v_cmp_lt_f32 vcc, v2, v9
    s_and_b64 s[92:93], vcc, s[92:93]
    s_andn2_b64 s[92:93], s[92:93], s[88:89] /* RJ */
    s_mul_i32 s54, s56, 184
    s_lshr_b32 s54, s54, 8
    s_cmp_gt_u32 s3, s54
    s_cselect_b32 s103, 1, 0            /* 1 = where the subtitles are: bottom 28 % */
    v_cvt_u32_f32 v26, v4
    v_readfirstlane_b32 s2, v26         /* first column of the block */
    s_mul_i32 s54, s55, 212
    s_lshr_b32 s54, s54, 8
    s_cmp_gt_u32 s2, s54
    s_cselect_b32 s68, 1, 0
    s_mul_i32 s54, s56, 80
    s_lshr_b32 s54, s54, 8
    s_cmp_gt_u32 s54, s3
    s_cselect_b32 s68, s68, 0           /* 1 = where the stars, the money and the news are: x > 0.83 w, y < 0.31 h */
    s_or_b64 s[98:99], s[96:97], s[92:93]
    s_cbranch_scc1 .Lconfirm
.Lconfirm_done:
    s_cmp_eq_u32 s105, 1.0
    s_cselect_b32 s2, s68, 0            /* the real frame before, over which the game may already have drawn N+1, still without its interface: */
    s_or_b32 s2, s103, s2               /* letters that nothing explains, at the top right too */
    s_cmp_gt_u32 s2, s102
    s_cbranch_scc1 .Lnew
.Llock_done:
    s_cmp_lg_u64 s[90:91], 0
    s_cbranch_scc1 .Lfill_prev
.Lfill_done:
    s_bitcmp1_b32 s69, 1
    s_cselect_b32 s68, 0, s68
    s_cmp_lg_u32 s68, 0
    s_cbranch_scc1 .Lstars
.Lstars_done:

    /* ---- fixed zones: minimap corner and centre reticle never move, nor are they dragged out ----- */
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out: depth is done */
    v_cvt_u32_f32 v2, v4
    v_cvt_u32_f32 v3, v5
    s_bitcmp1_b32 s69, 1
    s_cbranch_scc1 .Lm_zone
    v_cmp_gt_u32 vcc, s58, v2
    v_cmp_lt_u32_e64 s[98:99], s59, v3
    s_and_b64 s[98:99], s[98:99], vcc
    s_or_b64 s[94:95], s[94:95], s[98:99]
    v_cmp_gt_u32 vcc, s58, v12
    v_cmp_lt_u32_e64 s[98:99], s59, v13
    s_and_b64 s[98:99], s[98:99], vcc
    s_or_b64 s[94:95], s[94:95], s[98:99]
    v_subrev_nc_u32 v0, s66, v2
    v_subrev_nc_u32 v1, s67, v3
    v_max_u32 v0, v0, v1
    v_subrev_nc_u32 v1, s66, v12
    v_subrev_nc_u32 v8, s67, v13
    v_max_u32 v1, v1, v8
    v_min_u32 v0, v0, v1
    v_cmp_gt_u32 vcc, 48, v0
.Lm_zone_back:
    s_or_b64 vcc, vcc, s[94:95]
    v_cndmask_b32 v16, v20, v16, vcc
    v_cndmask_b32 v17, v21, v17, vcc
    v_cndmask_b32 v18, v22, v18, vcc
    v_cndmask_b32 v0, v12, v2, vcc      /* where the colour comes from, for RCAS/DoF */
    v_cndmask_b32 v1, v13, v3, vcc
    s_branch .Lpost

.Lplain:                                /* the real frame as it is */
    s_mov_b32 s100, 0                   /* it did not move (for RCAS) */
    image_load v[16:19], v[2:3], s[4:11] dmask:0xf dim:SQ_RSRC_IMG_2D
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc
    v_mov_b32 v0, v2
    v_mov_b32 v1, v3
    s_waitcnt vmcnt(0)
    s_branch .Lpost

    /* ==== rare paths ================================================================================ */
.Lm_here:                               /* s[58:59] = the interface of N covers p: that is what stays. Where it covers what would land on p, the world under it is in the
                                         * older image; and if it has its own over that place, the nearest free pixel of N above or below will do */
    s_load_dwordx4 s[92:95], s[0:1], 0x160 glc dlc
    v_cvt_u32_f32 v2, v4
    v_cvt_u32_f32 v3, v5
    s_waitcnt lgkmcnt(0)
    v_lshrrev_b32 v0, 2, v3
    v_lshrrev_b32 v8, 3, v2
    v_mad_u32_u24 v0, v0, 0x1e0, v8
    v_lshlrev_b32 v0, 2, v0
    global_load_dword v0, v0, s[92:93]
    v_lshrrev_b32 v1, 2, v13
    v_lshrrev_b32 v9, 3, v12
    v_mad_u32_u24 v1, v1, 0x1e0, v9
    v_lshlrev_b32 v1, 2, v1
    global_load_dword v1, v1, s[92:93]
    v_and_b32 v8, 7, v2
    v_lshl_add_u32 v8, v3, 3, v8
    v_and_b32 v9, 7, v12
    v_lshl_add_u32 v9, v13, 3, v9
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v0, v8, v0
    v_and_b32 v0, 1, v0
    v_lshrrev_b32 v1, v9, v1
    v_and_b32 v1, 1, v1
    v_cmp_ne_u32_e64 s[58:59], 0, v0
    v_cmp_ne_u32 vcc, 0, v1
    v_cndmask_b32_e64 v20, v20, v16, s[58:59]
    v_cndmask_b32_e64 v21, v21, v17, s[58:59]
    v_cndmask_b32_e64 v22, v22, v18, s[58:59]
    s_andn2_b64 s[90:91], s[90:91], s[58:59]
    s_andn2_b64 vcc, vcc, s[58:59]
    s_andn2_b64 s[98:99], vcc, s[90:91]
    s_cbranch_scc0 .Lm_here_back
    s_mov_b64 s[62:63], s[98:99]
    v_mov_b32 v26, v12
    v_mov_b32 v27, v13
    s_mov_b64 s[94:95], 0               /* lanes with a free pixel, at v[26:27] */
    s_mov_b32 s85, 8
.Lm_aside:
    v_add_nc_u32 v1, s85, v13
    v_subrev_nc_u32 v3, s85, v13
    v_min_u32 v0, s56, v1
    v_lshrrev_b32 v0, 2, v0
    v_lshrrev_b32 v8, 3, v12
    v_mad_u32_u24 v0, v0, 0x1e0, v8
    v_lshlrev_b32 v0, 2, v0
    global_load_dword v0, v0, s[92:93]
    v_min_u32 v2, s56, v3
    v_lshrrev_b32 v2, 2, v2
    v_lshrrev_b32 v9, 3, v12
    v_mad_u32_u24 v2, v2, 0x1e0, v9
    v_lshlrev_b32 v2, 2, v2
    global_load_dword v2, v2, s[92:93]
    v_and_b32 v8, 7, v12
    v_lshl_add_u32 v8, v1, 3, v8
    v_and_b32 v9, 7, v12
    v_lshl_add_u32 v9, v3, 3, v9
    v_cmp_ge_u32_e64 s[102:103], s56, v1
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v0, v8, v0
    v_and_b32 v0, 1, v0
    v_lshrrev_b32 v2, v9, v2
    v_and_b32 v2, 1, v2
    v_cmp_eq_u32 vcc, 0, v0
    s_and_b64 vcc, vcc, s[102:103]
    s_and_b64 vcc, vcc, s[98:99]
    v_cndmask_b32 v27, v27, v1, vcc
    s_or_b64 s[94:95], s[94:95], vcc
    s_andn2_b64 s[98:99], s[98:99], vcc
    v_cmp_ge_u32_e64 s[102:103], s56, v3
    v_cmp_eq_u32 vcc, 0, v2
    s_and_b64 vcc, vcc, s[102:103]
    s_and_b64 vcc, vcc, s[98:99]
    v_cndmask_b32 v27, v27, v3, vcc
    s_or_b64 s[94:95], s[94:95], vcc
    s_andn2_b64 s[98:99], s[98:99], vcc
    s_cbranch_scc0 .Lm_aside_end
    s_add_u32 s85, s85, 8
    s_cmpk_lt_u32 s85, 65
    s_cbranch_scc1 .Lm_aside
.Lm_aside_end:
    image_load v[28:30], v[26:27], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_load_dwordx2 s[92:93], s[0:1], 0x168 glc dlc
    v_add_f32 v0, v4, v10               /* its place in the older image, as in .Lfill_prev */
    v_add_f32 v1, v5, v11
    v_fmac_f32_e32 v0, s77, v10
    v_fmac_f32_e32 v1, s77, v11
    v_cvt_flr_i32_f32 v0, v0
    v_cvt_flr_i32_f32 v1, v1
    v_cmp_ge_u32_e64 s[102:103], s55, v0
    v_cmp_ge_u32 vcc, s56, v1
    s_and_b64 s[102:103], s[102:103], vcc
    s_waitcnt vmcnt(0) lgkmcnt(0)
    v_min_u32 v2, s56, v1
    v_lshrrev_b32 v2, 2, v2
    v_min_u32 v3, s55, v0
    v_lshrrev_b32 v3, 3, v3
    v_mad_u32_u24 v2, v2, 0x1e0, v3
    v_lshlrev_b32 v2, 2, v2
    global_load_dword v2, v2, s[92:93]
    v_and_b32 v3, 7, v0
    v_lshl_add_u32 v3, v1, 3, v3
    v_sub_f32 v26, v28, v16
    v_sub_f32 v27, v29, v17
    v_sub_f32 v31, v30, v18
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v26, v26, |v31|
    v_cmp_lt_f32 vcc, 0x3dcccccd, v26   /* 0.1 */
    s_and_b64 s[94:95], s[94:95], vcc
    s_andn2_b64 s[98:99], s[62:63], s[94:95] /* nothing free, or much like p: p as it is, its grain is real and does not repeat */
    v_cndmask_b32_e64 v20, v20, v28, s[94:95]
    v_cndmask_b32_e64 v21, v21, v29, s[94:95]
    v_cndmask_b32_e64 v22, v22, v30, s[94:95]
    v_cndmask_b32_e64 v20, v20, v16, s[98:99]
    v_cndmask_b32_e64 v21, v21, v17, s[98:99]
    v_cndmask_b32_e64 v22, v22, v18, s[98:99]
    image_load v[26:28], v[0:1], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v2, v3, v2
    v_and_b32 v2, 1, v2
    v_cmp_eq_u32 vcc, 0, v2
    s_and_b64 s[102:103], s[102:103], vcc
    s_and_b64 s[102:103], s[102:103], s[62:63]
    s_mov_b64 s[62:63], 0
    v_sub_f32 v0, v26, v20              /* that pixel, or p, says whether something else stood over it then (a car over the road) */
    v_sub_f32 v1, v27, v21
    v_sub_f32 v2, v28, v22
    v_add_f32_e64 v0, |v0|, |v1|
    v_add_f32_e64 v0, v0, |v2|
    v_sub_f32 v1, v26, v16
    v_sub_f32 v2, v27, v17
    v_sub_f32 v3, v28, v18
    v_add_f32_e64 v1, |v1|, |v2|
    v_add_f32_e64 v1, v1, |v3|
    v_min_f32 v0, v0, v1
    v_cmp_gt_f32 vcc, 0x3d23d70a, v0    /* 0.04 */
    s_and_b64 vcc, vcc, s[102:103]
    v_cndmask_b32 v20, v20, v26, vcc
    v_cndmask_b32 v21, v21, v27, vcc
    v_cndmask_b32 v22, v22, v28, vcc
    s_branch .Lm_here_back
.Lm_zone:
    s_mov_b64 vcc, s[58:59]
    s_branch .Lm_zone_back
.Lm_older:                              /* nor does the interface of the older image fill a hole: there p stays */
    s_load_dwordx2 s[66:67], s[0:1], 0x168 glc dlc
    v_cvt_u32_f32 v6, v0
    v_cvt_u32_f32 v7, v1
    s_waitcnt lgkmcnt(0)
    v_min_u32 v14, s56, v7
    v_lshrrev_b32 v14, 2, v14
    v_min_u32 v15, s55, v6
    v_lshrrev_b32 v15, 3, v15
    v_mad_u32_u24 v14, v14, 0x1e0, v15
    v_lshlrev_b32 v14, 2, v14
    global_load_dword v14, v14, s[66:67]
    v_and_b32 v15, 7, v6
    v_lshl_add_u32 v15, v7, 3, v15
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v14, v15, v14
    v_and_b32 v14, 1, v14
    v_cmp_ne_u32 vcc, 0, v14
    s_and_b64 vcc, vcc, s[90:91]
    s_or_b64 s[94:95], s[94:95], vcc
    s_branch .Lm_older_back

.Lstars:                                /* Top right. Neighbouring stars look alike, so a turn that moves the picture by about the distance between two
                                         * of them "explains" a star that stands still. Small, white and the same in both images: it
                                         * stays (p), and it is not dragged to p either (the source, v[12:13]) */
    v_cvt_u32_f32 v2, v4
    v_cvt_u32_f32 v3, v5
    v_readfirstlane_b32 s2, v2
    v_readfirstlane_b32 s85, v3
    s_mul_i32 s54, s55, 212
    s_lshr_b32 s54, s54, 8
    s_cmp_gt_u32 s2, s54
    s_cbranch_scc0 .Lstars_done         /* s68 may hold something else after a fade (.Lcut): ask again */
    s_mul_i32 s54, s56, 80
    s_lshr_b32 s54, s54, 8
    s_cmp_gt_u32 s54, s85
    s_cbranch_scc0 .Lstars_done
    s_mul_i32 s54, s56, 6
    s_lshr_b32 s54, s54, 8              /* 50 rows of 2160 */
    image_load v[23:25], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v8, v2
    v_add_nc_u32 v9, s54, v3
    v_min_u32 v9, s56, v9
    image_load v26, v[8:9], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v10, v2
    v_subrev_nc_u32 v11, s54, v3
    v_max_i32 v11, 0, v11
    image_load v27, v[10:11], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v23, v23, v16
    v_sub_f32 v24, v24, v17
    v_sub_f32 v25, v25, v18
    v_max3_f32 v23, |v23|, |v24|, |v25|
    v_max3_f32 v24, v16, v17, v18
    v_min3_f32 v25, v16, v17, v18
    v_sub_f32 v24, v24, v25
    v_max_f32 v26, v26, v27
    v_sub_f32 v26, v17, v26
    v_cmp_gt_f32_e64 s[98:99], 0x3ca3d70a, v23 /* 0.02: it did not change */
    v_cmp_lt_f32 vcc, 0.5, v17
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_gt_f32 vcc, 0x3e19999a, v24   /* 0.15: white or grey */
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_lt_f32 vcc, 0x3dcccccd, v26   /* 0.1: darker above it and below it */
    s_and_b64 s[96:97], s[98:99], vcc
    image_load v[23:25], v[12:13], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v8, v12
    v_add_nc_u32 v9, s54, v13
    v_min_u32 v9, s56, v9
    image_load v26, v[8:9], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v10, v12
    v_subrev_nc_u32 v11, s54, v13
    v_max_i32 v11, 0, v11
    image_load v27, v[10:11], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    image_load v[28:30], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v23, v23, v28
    v_sub_f32 v24, v24, v29
    v_sub_f32 v25, v25, v30
    v_max3_f32 v23, |v23|, |v24|, |v25|
    v_max3_f32 v24, v28, v29, v30
    v_min3_f32 v25, v28, v29, v30
    v_sub_f32 v24, v24, v25
    v_max_f32 v26, v26, v27
    v_sub_f32 v26, v29, v26
    v_cmp_gt_f32_e64 s[98:99], 0x3ca3d70a, v23 /* 0.02: it did not change */
    v_cmp_lt_f32 vcc, 0.5, v29
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_gt_f32 vcc, 0x3e19999a, v24   /* 0.15: white or grey */
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_lt_f32 vcc, 0x3dcccccd, v26   /* 0.1: darker above it and below it */
    s_and_b64 s[98:99], s[98:99], vcc
    s_or_b64 s[96:97], s[96:97], s[98:99]
    s_or_b64 s[94:95], s[94:95], s[96:97]
    s_branch .Lstars_done

.Lwindow2:                              /* groups with an odd (a >> 1) + (b >> 1): around the block, twice as far apart */
    v_mul_f32 v26, s72, v20
    v_mul_f32 v27, s73, v21
    v_cvt_u32_f32 v26, v26
    v_cvt_u32_f32 v27, v27
    v_add_nc_u32 v26, 4, v26
    v_add_nc_u32 v27, 2, v27
    v_and_b32 v26, -8, v26
    v_and_b32 v27, -4, v27
    v_and_b32 v28, 6, v0
    v_and_b32 v29, 6, v1
    v_lshl_add_u32 v26, v28, 2, v26
    v_lshl_add_u32 v27, v29, 2, v27
    v_add_nc_u32 v26, -12, v26
    v_add_nc_u32 v27, -12, v27
    v_xor_b32 v28, v0, v1
    v_and_b32 v28, 2, v28
    v_cmp_ne_u32 vcc, 0, v28
    v_cndmask_b32 v22, v22, v26, vcc
    v_cndmask_b32 v23, v23, v27, vcc
    s_branch .Lwindow2_done

.Lsky:                                  /* lanes without a vector take the motion of the farthest thing found below: 16 groups of 4 texels
                                         * from here to the bottom of the screen, 256 texels wide */
    v_mul_f32 v22, s72, v20
    v_mul_f32 v23, s73, v21
    v_cvt_u32_f32 v22, v22
    v_cvt_u32_f32 v23, v23
    v_bfe_u32 v26, v0, 1, 2            /* a >> 1 */
    v_bfe_u32 v27, v1, 1, 2            /* b >> 1 */
    v_and_b32 v28, 1, v0
    v_and_b32 v29, 1, v1
    v_lshl_add_u32 v28, v29, 1, v28     /* w = (a & 1) + 2 (b & 1) */
    v_lshl_add_u32 v27, v27, 2, v26     /* Q */
    v_and_b32 v22, -8, v22
    v_lshl_add_u32 v22, v26, 6, v22
    v_lshl_add_u32 v22, v28, 1, v22
    v_and_b32 v26, 1, v28
    v_add3_u32 v22, v22, v26, -96
    v_lshl_add_u32 v27, v27, 2, v27     /* 5 Q */
    v_and_b32 v27, 15, v27
    v_sub_nc_u32 v26, s53, v23
    v_mul_u32_u24 v26, v26, v27
    v_lshrrev_b32 v26, 4, v26
    v_add_nc_u32 v23, v23, v26
    v_and_b32 v23, -4, v23
    v_add_nc_u32 v23, v23, v28
    image_load v[24:25], v[22:23], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v26, v[22:23], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v29, |v24|, |v25|
    v_mul_f32 v24, s74, v24
    v_mul_f32 v25, s75, v25
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v29 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_cmp_lt_f32_e64 s[98:99], 0, v26
    s_andn2_b64 s[98:99], s[98:99], vcc
    s_cbranch_scc0 .Lsky_none
    s_mov_b64 exec, s[98:99]
.Lsky_min:
    v_readfirstlane_b32 s99, v26
    v_cmp_gt_f32 vcc, s99, v26
    s_cbranch_vccz .Lsky_min_end
    s_mov_b64 exec, vcc
    s_branch .Lsky_min
.Lsky_min_end:
    v_readfirstlane_b32 s64, v24
    v_readfirstlane_b32 s65, v25
    s_mov_b64 exec, -1
.Lsky_none:
    v_cndmask_b32_e64 v6, v6, s64, s[86:87]
    v_cndmask_b32_e64 v7, v7, s65, s[86:87]
    s_branch .Lsky_done

.Ledge:                                 /* an edge between two motions, or sky */
    /* v[22:23] = probe texel, v[24:25] = its motion, s[98:99] = it lands here and is not ec. */
    image_load v10, v[22:23], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* depth of the probe */
    v_add_nc_u32 v22, 2, v22
    image_load v[12:13], v[22:23], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D /* and the vector next to it */
    v_fma_f32 v0, v4, s72, s79
    v_fma_f32 v1, v5, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    image_load v26, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* depth at p */
    v_mul_f32_e64 v31, 0x3fc00000, s76  /* 1.5 S px between 2 texels */
    s_mov_b32 s54, 0                    /* 1 = something spins here */
    s_mov_b32 s68, 0                    /* cb = motion of the body that carries it */
    s_mov_b32 s70, 0
    s_mov_b32 s97, 0                    /* 1 = there is a candidate motion F in s85, s96 */
    s_waitcnt vmcnt(0)
    v_fma_f32 v12, s74, v12, -v24
    v_fma_f32 v13, s75, v13, -v25
    v_add_f32_e64 v12, |v12|, |v13|
    v_cmp_ge_f32 vcc, v31, v12
    s_bcnt1_i32_b64 s62, vcc            /* probes that move like the texel next to them */
    v_mul_f32_e64 v13, 0x41800000, s76  /* 16 S px: more than what turns can differ between 2 texels, also seen from the side */
    v_cmp_ge_f32_e64 s[92:93], v13, v12
    /* F = motion of the nearest probe that lands here */
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_lt_f32 vcc, 0, v10
    s_and_b64 s[98:99], s[98:99], vcc
    s_cbranch_scc0 .Lno_f
    s_mov_b32 s97, 1
    s_mov_b64 exec, s[98:99]
.Lnear_max:
    v_readfirstlane_b32 s99, v10
    v_cmp_lt_f32 vcc, s99, v10
    s_cbranch_vccz .Lnear_max_end
    s_mov_b64 exec, vcc
    s_branch .Lnear_max
.Lnear_max_end:
    v_readfirstlane_b32 s85, v24
    v_readfirstlane_b32 s96, v25
    s_mov_b64 exec, -1
.Lno_f:
    s_bcnt1_i32_b64 s63, s[92:93]
    s_sub_u32 s63, s63, s62
    s_cmp_gt_u32 s63, 7
    s_cbranch_scc1 .Lspin_look          /* 8 probes or more where the motion changes a little from texel to texel: a wheel? */
.Lspin_done:
    s_cmp_lg_u32 s54, 0
    s_cselect_b32 s62, 64, s62
    s_cmp_lt_u32 s62, 59                /* 6 probes or more next to another motion: leaves, wires, a crowd. There nearly every block comes here: a cheaper search */
    s_cselect_b32 s78, 1, 0
    s_cbranch_scc1 .Lown_busy
    v_add_nc_u32 v0, -1, v0
    image_load v27, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    image_load v28, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -1, v0
    v_add_nc_u32 v1, -1, v1
    image_load v29, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, 2, v1
    image_load v30, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, -1, v1
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v27, v26
    v_max_f32 v26, v26, v27
    v_cndmask_b32_e64 v27, 0, -1, vcc
    v_cmp_gt_f32 vcc, v28, v26
    v_max_f32 v26, v26, v28
    v_cndmask_b32_e64 v27, v27, 1, vcc
    v_cmp_gt_f32 vcc, v29, v26
    v_max_f32 v26, v26, v29
    v_cndmask_b32_e64 v27, v27, 0, vcc
    v_cndmask_b32_e64 v28, 0, -1, vcc
    v_cmp_gt_f32 vcc, v30, v26
    v_max_f32 v26, v26, v30
    v_cndmask_b32_e64 v27, v27, 0, vcc
    v_cndmask_b32_e64 v28, v28, 1, vcc
    v_add_nc_u32 v0, v0, v27
    v_add_nc_u32 v1, v1, v28
    image_load v[12:13], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D /* p's own surface, one texel wider: soft silhouettes belong to the object */
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v18, |v12|, |v13|
    v_mul_f32 v12, s74, v12
    v_mul_f32 v13, s75, v13
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v18 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_cndmask_b32_e64 v12, v12, s64, vcc
    v_cndmask_b32_e64 v13, v13, s65, vcc
.Lown_spin:
    s_cmp_lg_u32 s54, 0
    s_cbranch_scc1 .Lown_wheel
.Lown_ok:
    /* Search. A starts from p's own motion and takes what it finds as its next try, three times at most (two in a busy block);
     * F, the motion of the nearest thing arriving, is tried once. A try c is right when the surface at p + c moves by c. The
     * nearest right one wins. State:
     *   v[8:9] best, v14 its depth (-1 = none);  v[12:13] = A's try;  s[92:93] = A is done
     *   v15 = farthest depth met, v[16:17] = the try that met it, v[10:11] = its motion;  v20 = nearest depth met */
    v_mov_b32 v20, v26
    v_mov_b32 v10, 0
    v_mov_b32 v11, 0
    v_mov_b32 v16, v12
    v_mov_b32 v17, v13
    v_mov_b32 v14, -1.0
    v_mov_b32 v15, 2.0
    s_mov_b64 s[92:93], 0
    s_sub_u32 s2, 2, s78                /* rounds after the first */
    v_add_f32 v0, v4, v12
    v_add_f32 v1, v5, v13
    v_fma_f32 v0, v0, s72, s79
    v_fma_f32 v1, v1, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    v_min_u32 v0, s83, v0
    v_min_u32 v1, s84, v1
    image_load v21, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -1, v0
    image_load v22, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    image_load v23, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -1, v0
    v_add_nc_u32 v1, -1, v1
    image_load v24, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, 2, v1
    image_load v25, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, -1, v1
    s_cmp_eq_u32 s97, 0
    s_cbranch_scc1 .Lsearch_a
    v_add_f32 v2, s85, v4
    v_add_f32 v3, s96, v5
    v_fma_f32 v2, v2, s72, s79
    v_fma_f32 v3, v3, s73, s80
    v_cvt_u32_f32 v2, v2
    v_cvt_u32_f32 v3, v3
    v_min_u32 v2, s83, v2
    v_min_u32 v3, s84, v3
    image_load v26, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_cmp_lg_u32 s78, 0
    s_cbranch_scc1 .Lsearch_f1
    v_add_nc_u32 v2, -1, v2
    image_load v27, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, 2, v2
    image_load v28, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    v_add_nc_u32 v3, -1, v3
    image_load v29, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v3, 2, v3
    image_load v30, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v3, -1, v3
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v27, v26
    v_max_f32 v26, v26, v27
    v_cndmask_b32_e64 v27, 0, -1, vcc
    v_cmp_gt_f32 vcc, v28, v26
    v_max_f32 v26, v26, v28
    v_cndmask_b32_e64 v27, v27, 1, vcc
    v_cmp_gt_f32 vcc, v29, v26
    v_max_f32 v26, v26, v29
    v_cndmask_b32_e64 v27, v27, 0, vcc
    v_cndmask_b32_e64 v28, 0, -1, vcc
    v_cmp_gt_f32 vcc, v30, v26
    v_max_f32 v26, v26, v30
    v_cndmask_b32_e64 v27, v27, 0, vcc
    v_cndmask_b32_e64 v28, v28, 1, vcc
    v_add_nc_u32 v2, v2, v27
    v_add_nc_u32 v3, v3, v28
.Lsearch_f2:
    image_load v[27:28], v[2:3], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
.Lsearch_a:
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v22, v21
    v_max_f32 v21, v21, v22
    v_cndmask_b32_e64 v22, 0, -1, vcc
    v_cmp_gt_f32 vcc, v23, v21
    v_max_f32 v21, v21, v23
    v_cndmask_b32_e64 v22, v22, 1, vcc
    v_cmp_gt_f32 vcc, v24, v21
    v_max_f32 v21, v21, v24
    v_cndmask_b32_e64 v22, v22, 0, vcc
    v_cndmask_b32_e64 v23, 0, -1, vcc
    v_cmp_gt_f32 vcc, v25, v21
    v_max_f32 v21, v21, v25
    v_cndmask_b32_e64 v22, v22, 0, vcc
    v_cndmask_b32_e64 v23, v23, 1, vcc
    v_add_nc_u32 v0, v0, v22
    v_add_nc_u32 v1, v1, v23
    image_load v[22:23], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v31, |v22|, |v23|
    v_mul_f32 v22, s74, v22
    v_mul_f32 v23, s75, v23
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v31 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_cndmask_b32_e64 v22, v22, s64, vcc
    v_cndmask_b32_e64 v23, v23, s65, vcc
    s_cmp_lg_u32 s54, 0
    s_cbranch_scc1 .Lsearch_wheel
.Lsearch_ns:
    v_max_f32 v20, v20, v21
    v_cmp_lt_f32 vcc, v21, v15
    v_cndmask_b32 v15, v15, v21, vcc
    v_cndmask_b32 v16, v16, v12, vcc
    v_cndmask_b32 v17, v17, v13, vcc
    v_cndmask_b32 v10, v10, v22, vcc
    v_cndmask_b32 v11, v11, v23, vcc
    v_sub_f32 v0, v22, v12
    v_sub_f32 v1, v23, v13
    v_add_f32_e64 v0, |v0|, |v1|
    v_add_f32_e64 v1, |v12|, |v13|
    v_mul_f32 v1, 0x3e000000, v1
    v_max_f32 v1, 1.0, v1               /* max(1, |c| / 8) */
    v_cmp_le_f32 vcc, v0, v1
    s_andn2_b64 s[98:99], vcc, s[92:93]
    s_or_b64 s[92:93], s[92:93], vcc
    v_mul_f32 v0, 0x3f83d70a, v21       /* 1.03 */
    v_cmp_gt_f32 vcc, v14, v0           /* what F found is nearer: keep it */
    s_andn2_b64 vcc, s[98:99], vcc
    v_cndmask_b32 v8, v8, v22, vcc
    v_cndmask_b32 v9, v9, v23, vcc
    v_cndmask_b32 v14, v14, v21, vcc
    v_mov_b32 v12, v22
    v_mov_b32 v13, v23
    s_cmp_eq_u32 s97, 0
    s_cbranch_scc1 .Lsearch_next
    /* F: depth v26, motion v[27:28] */
    v_add_f32_e64 v31, |v27|, |v28|
    v_mul_f32 v27, s74, v27
    v_mul_f32 v28, s75, v28
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v31 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_cndmask_b32_e64 v27, v27, s64, vcc
    v_cndmask_b32_e64 v28, v28, s65, vcc
    s_cmp_lg_u32 s54, 0
    s_cbranch_scc1 .Lsearch_wheel_f
.Lsearch_nsf:
    v_subrev_f32 v0, s85, v27
    v_subrev_f32 v1, s96, v28
    v_add_f32_e64 v0, |v0|, |v1|
    v_add_f32_e64 v1, |s85|, |s96|
    v_mul_f32 v1, 0x3e000000, v1
    v_max_f32 v1, 1.0, v1
    v_cmp_le_f32_e64 s[98:99], v0, v1
    v_mul_f32 v0, 0x3f83d70a, v14
    v_cmp_gt_f32 vcc, v26, v0
    s_and_b64 vcc, vcc, s[98:99]
    v_cndmask_b32 v8, v8, v27, vcc
    v_cndmask_b32 v9, v9, v28, vcc
    v_cndmask_b32 v14, v14, v26, vcc
.Lsearch_next:
    s_andn2_b64 s[98:99], exec, s[92:93]
    s_cbranch_scc0 .Lsearch_end         /* every lane has its answer */
.Lsearch:
    v_add_f32 v0, v4, v12
    v_add_f32 v1, v5, v13
    v_fma_f32 v0, v0, s72, s79
    v_fma_f32 v1, v1, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    v_min_u32 v0, s83, v0
    v_min_u32 v1, s84, v1
    image_load v21, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_cmp_lg_u32 s78, 0
    s_cbranch_scc1 .Lsearch_one
    v_add_nc_u32 v0, -1, v0
    image_load v22, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    image_load v23, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -1, v0
    v_add_nc_u32 v1, -1, v1
    image_load v24, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, 2, v1
    image_load v25, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, -1, v1
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v22, v21
    v_max_f32 v21, v21, v22
    v_cndmask_b32_e64 v22, 0, -1, vcc
    v_cmp_gt_f32 vcc, v23, v21
    v_max_f32 v21, v21, v23
    v_cndmask_b32_e64 v22, v22, 1, vcc
    v_cmp_gt_f32 vcc, v24, v21
    v_max_f32 v21, v21, v24
    v_cndmask_b32_e64 v22, v22, 0, vcc
    v_cndmask_b32_e64 v23, 0, -1, vcc
    v_cmp_gt_f32 vcc, v25, v21
    v_max_f32 v21, v21, v25
    v_cndmask_b32_e64 v22, v22, 0, vcc
    v_cndmask_b32_e64 v23, v23, 1, vcc
    v_add_nc_u32 v0, v0, v22
    v_add_nc_u32 v1, v1, v23
.Lsearch_two:
    image_load v[22:23], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v31, |v22|, |v23|
    v_mul_f32 v22, s74, v22
    v_mul_f32 v23, s75, v23
    v_cmp_nge_f32_e32 vcc, 0x457a0000, v31 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_cndmask_b32_e64 v22, v22, s64, vcc
    v_cndmask_b32_e64 v23, v23, s65, vcc
    s_cmp_lg_u32 s54, 0
    s_cbranch_scc1 .Lsearch_wheel2
.Lsearch_ns2:
    v_max_f32 v20, v20, v21
    v_cmp_lt_f32 vcc, v21, v15
    v_cndmask_b32 v15, v15, v21, vcc
    v_cndmask_b32 v16, v16, v12, vcc
    v_cndmask_b32 v17, v17, v13, vcc
    v_cndmask_b32 v10, v10, v22, vcc
    v_cndmask_b32 v11, v11, v23, vcc
    v_sub_f32 v0, v22, v12
    v_sub_f32 v1, v23, v13
    v_add_f32_e64 v0, |v0|, |v1|
    v_add_f32_e64 v1, |v12|, |v13|
    v_mul_f32 v1, 0x3e000000, v1
    v_max_f32 v1, 1.0, v1               /* max(1, |c| / 8) */
    v_cmp_le_f32 vcc, v0, v1
    s_andn2_b64 s[98:99], vcc, s[92:93]
    s_or_b64 s[92:93], s[92:93], vcc
    v_mul_f32 v0, 0x3f83d70a, v21       /* 1.03 */
    v_cmp_gt_f32 vcc, v14, v0           /* what F found is nearer: keep it */
    s_andn2_b64 vcc, s[98:99], vcc
    v_cndmask_b32 v8, v8, v22, vcc
    v_cndmask_b32 v9, v9, v23, vcc
    v_cndmask_b32 v14, v14, v21, vcc
    v_mov_b32 v12, v22
    v_mov_b32 v13, v23
    s_andn2_b64 s[98:99], exec, s[92:93]
    s_cbranch_scc0 .Lsearch_end
    s_sub_u32 s2, s2, 1
    s_cmp_lg_u32 s2, 0
    s_cbranch_scc1 .Lsearch
.Lsearch_end:
    /* Nothing lands on p. One layer only: the last try is good enough. Two: a hole, v[16:17] is the place next to the object
     * where the background shows, v[10:11] its motion. */
    v_cmp_gt_f32_e64 s[98:99], 0, v14
    v_mul_f32 v0, 0x3f83d70a, v15
    v_cmp_gt_f32 vcc, v20, v0
    s_and_b64 s[88:89], s[98:99], vcc   /* HOLE */
    v_cndmask_b32_e64 v8, v8, v12, s[98:99]
    v_cndmask_b32_e64 v9, v9, v13, s[98:99]
    v_cndmask_b32_e64 v8, v8, v16, s[88:89]
    v_cndmask_b32_e64 v9, v9, v17, s[88:89]
    v_cndmask_b32_e64 v10, v8, v10, s[88:89]
    v_cndmask_b32_e64 v11, v9, v11, s[88:89]
    v_cmp_eq_f32 vcc, 0, v14
    s_and_b64 s[64:65], s[86:87], vcc   /* sky that comes from sky */
    s_cmp_lg_u64 s[88:89], 0
    s_cbranch_scc0 .Ledge_out
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lhole_own
    s_bitcmp1_b32 s77, 31               /* the older image is the first fill: it had to guess here too */
    s_cbranch_scc1 .Lhole_own
    /* Hole: was that piece of background visible in N-1? It was at p + m (1 + 1/S), if the depth and the vector found there
     * agree and it is not something of the screen (equal in both frames). Its colour is read from the older image, at
     * p + m (1 + back/S). */
    v_add_f32 v12, v4, v10
    v_add_f32 v13, v5, v11
    v_fmac_f32_e32 v12, s77, v10
    v_fmac_f32_e32 v13, s77, v11
    v_fma_f32 v0, v10, s101, v4
    v_fma_f32 v1, v11, s101, v5
    v_fma_f32 v0, v0, s72, s79
    v_fma_f32 v1, v1, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    v_min_u32 v0, s83, v0
    v_min_u32 v1, s84, v1
    image_load v21, v[0:1], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[26:27], v[0:1], s[36:43] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v22, 0                    /* its rim too: one texel around */
    s_cmp_lg_u32 s78, 0
    s_cbranch_scc1 .Lhole_one
    v_add_nc_u32 v0, -1, v0
    image_load v22, v[0:1], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    image_load v23, v[0:1], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -1, v0
    v_add_nc_u32 v1, -1, v1
    image_load v24, v[0:1], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, 2, v1
    image_load v25, v[0:1], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v1, -1, v1
    s_waitcnt vmcnt(0)
    v_max3_f32 v22, v22, v23, v24
    v_max_f32 v22, v22, v25
.Lhole_one:
    v_cvt_rpi_i32_f32 v2, v12
    v_cvt_rpi_i32_f32 v3, v13
    image_load v[28:30], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[17:19], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[98:99], s55, v2
    v_cmp_ge_u32 vcc, s56, v3
    s_and_b64 s[90:91], s[98:99], vcc
    s_and_b64 s[90:91], s[90:91], s[88:89]
    v_mul_f32 v0, 0x3f8ccccd, v15       /* 1.1 */
    v_add_f32_e64 v1, |v10|, |v11|
    v_mul_f32 v1, 0x3e4ccccd, v1
    v_max_f32 v1, 0x40400000, v1        /* max(3, 0.2 |m|) */
    s_waitcnt vmcnt(0)
    v_max_f32 v21, v21, v22
    v_cmp_le_f32 vcc, v21, v0
    s_and_b64 s[90:91], s[90:91], vcc
    v_mul_f32 v21, 0x3fc00000, v21
    v_cmp_ge_f32 vcc, v21, v15
    s_and_b64 s[90:91], s[90:91], vcc
    v_fma_f32 v26, s74, v26, -v10
    v_fma_f32 v27, s75, v27, -v11
    v_add_f32_e64 v26, |v26|, |v27|
    v_cmp_le_f32 vcc, v26, v1
    s_and_b64 s[90:91], s[90:91], vcc
    v_sub_f32 v28, v28, v17
    v_sub_f32 v29, v29, v18
    v_sub_f32 v30, v30, v19
    v_add_f32_e64 v28, |v28|, |v29|
    v_add_f32_e64 v28, v28, |v30|
    v_cmp_le_f32 vcc, 0x3d3851ec, v28   /* 0.045 */
    s_and_b64 s[90:91], s[90:91], vcc
.Lhole_own:
    /* Still a hole, and what p itself shows in N is no nearer than 1.08 times the farthest thing met: where a wheel or a shoe
     * touches the road both have the same depth, and "the farthest is the background" would paint the wheel on the road.
     * There the pixel keeps what it has. */
    v_fma_f32 v0, v4, s72, s79
    v_fma_f32 v1, v5, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    image_load v21, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_andn2_b64 s[98:99], s[88:89], s[90:91]
    v_mul_f32 v0, 0x3f8a3d71, v15       /* 1.08 */
    s_waitcnt vmcnt(0)
    v_cmp_le_f32 vcc, v21, v0
    s_and_b64 s[98:99], s[98:99], vcc
    v_cmp_lt_f32 vcc, 0, v21
    s_and_b64 vcc, vcc, s[98:99]
    v_cndmask_b32_e64 v8, v8, 0, vcc
    v_cndmask_b32_e64 v9, v9, 0, vcc
.Ledge_out:
    s_cmp_lg_u32 s54, 0
    s_cbranch_scc1 .Lwheel_mask
.Lwheel_masked:
    v_cvt_u32_f32 v2, v4
    v_cvt_u32_f32 v3, v5
    s_branch .Lmotion_done

.Lprobe:                                /* raw vector at (1600, 1000), for the log */
    s_cmpk_eq_u32 s3, 1000
    s_cbranch_scc0 .Lprobe_done
    s_mov_b64 exec, 1                   /* lane 0: v0 = 0 there, and v0, v1 stay as they are */
    global_store_dwordx2 v0, v[6:7], s[0:1] offset:0xd0
    s_waitcnt_vscnt null, 0             /* retire the store before EXEC changes (gfx1013 VMEM->SALU hazard) */
    s_mov_b64 exec, -1
    s_branch .Lprobe_done

.Lsearch_f1:
    v_add_nc_u32 v2, -1, v2
    image_load v27, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, 2, v2
    image_load v28, v[2:3], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v27, v26
    v_max_f32 v26, v26, v27
    v_cndmask_b32_e64 v27, -1, -2, vcc
    v_cmp_gt_f32 vcc, v28, v26
    v_max_f32 v26, v26, v28
    v_cndmask_b32_e64 v27, v27, 0, vcc
    v_add_nc_u32 v2, v2, v27
    s_branch .Lsearch_f2
.Lsearch_one:
    v_add_nc_u32 v0, -1, v0
    image_load v22, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    image_load v23, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v22, v21
    v_max_f32 v21, v21, v22
    v_cndmask_b32_e64 v22, -1, -2, vcc
    v_cmp_gt_f32 vcc, v23, v21
    v_max_f32 v21, v21, v23
    v_cndmask_b32_e64 v22, v22, 0, vcc
    v_add_nc_u32 v0, v0, v22
    s_branch .Lsearch_two
.Lown_busy:                             /* p's own vector is good enough */
    v_mov_b32 v12, v6
    v_mov_b32 v13, v7
    s_branch .Lown_spin
.Lown_wheel:
    v_add_nc_u32 v0, 2, v0
    image_load v[14:15], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -4, v0
    image_load v[16:17], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fma_f32 v14, s74, v14, -v12
    v_fma_f32 v15, s75, v15, -v13
    v_fma_f32 v16, s74, v16, -v12
    v_fma_f32 v17, s75, v17, -v13
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v16, |v16|, |v17|
    v_min_f32 v14, v14, v16
    v_mul_f32_e64 v15, 0x3fc00000, s76
    v_cmp_gt_f32_e64 s[98:99], v14, v15
    v_cndmask_b32_e64 v12, v12, s68, s[98:99]
    v_cndmask_b32_e64 v13, v13, s70, s[98:99]
    s_branch .Lown_ok
.Lsearch_wheel:
    v_add_nc_u32 v0, 2, v0
    image_load v[24:25], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -4, v0
    image_load v[0:1], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fma_f32 v24, s74, v24, -v22
    v_fma_f32 v25, s75, v25, -v23
    v_fma_f32 v0, s74, v0, -v22
    v_fma_f32 v1, s75, v1, -v23
    v_add_f32_e64 v24, |v24|, |v25|
    v_add_f32_e64 v0, |v0|, |v1|
    v_min_f32 v24, v24, v0
    v_mul_f32_e64 v25, 0x3fc00000, s76
    v_cmp_gt_f32_e64 s[98:99], v24, v25
    v_cndmask_b32_e64 v22, v22, s68, s[98:99]
    v_cndmask_b32_e64 v23, v23, s70, s[98:99]
    s_branch .Lsearch_ns
.Lsearch_wheel2:
    v_add_nc_u32 v0, 2, v0
    image_load v[24:25], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -4, v0
    image_load v[0:1], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fma_f32 v24, s74, v24, -v22
    v_fma_f32 v25, s75, v25, -v23
    v_fma_f32 v0, s74, v0, -v22
    v_fma_f32 v1, s75, v1, -v23
    v_add_f32_e64 v24, |v24|, |v25|
    v_add_f32_e64 v0, |v0|, |v1|
    v_min_f32 v24, v24, v0
    v_mul_f32_e64 v25, 0x3fc00000, s76
    v_cmp_gt_f32_e64 s[98:99], v24, v25
    v_cndmask_b32_e64 v22, v22, s68, s[98:99]
    v_cndmask_b32_e64 v23, v23, s70, s[98:99]
    s_branch .Lsearch_ns2
.Lsearch_wheel_f:
    v_add_nc_u32 v2, 2, v2
    image_load v[29:30], v[2:3], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -4, v2
    image_load v[2:3], v[2:3], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fma_f32 v29, s74, v29, -v27
    v_fma_f32 v30, s75, v30, -v28
    v_fma_f32 v2, s74, v2, -v27
    v_fma_f32 v3, s75, v3, -v28
    v_add_f32_e64 v29, |v29|, |v30|
    v_add_f32_e64 v2, |v2|, |v3|
    v_min_f32 v29, v29, v2
    v_mul_f32_e64 v30, 0x3fc00000, s76
    v_cmp_gt_f32_e64 s[98:99], v29, v30
    v_cndmask_b32_e64 v27, v27, s68, s[98:99]
    v_cndmask_b32_e64 v28, v28, s70, s[98:99]
    s_branch .Lsearch_nsf
.Lwheel_mask:                           /* lanes that follow the body: what spins says nothing about standing still, and has no trend */
    v_cmp_eq_f32 vcc, s68, v8
    v_cmp_eq_f32_e64 s[98:99], s70, v9
    s_and_b64 s[98:99], s[98:99], vcc
    s_or_b64 s[88:89], s[88:89], s[98:99]
    s_branch .Lwheel_masked

.Lspin_look:                            /* does the motion change evenly across 4 texels, at p or at p + e0? */
    v_add_f32 v2, v4, v6
    v_add_f32 v3, v5, v7
    v_fma_f32 v2, v2, s72, s79
    v_fma_f32 v3, v3, s73, s80
    v_cvt_u32_f32 v2, v2
    v_cvt_u32_f32 v3, v3
    v_min_u32 v2, s83, v2
    v_min_u32 v3, s84, v3
    v_add_nc_u32 v0, 2, v0
    image_load v[14:15], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, -4, v0
    image_load v[16:17], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    v_add_nc_u32 v2, 2, v2
    image_load v[18:19], v[2:3], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -4, v2
    image_load v[20:21], v[2:3], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, 2, v2
    s_waitcnt vmcnt(0)
    v_sub_f32 v14, v14, v16            /* g = V(+2) - V(-2) */
    v_sub_f32 v15, v15, v17
    v_fma_f32 v16, 2.0, v16, v14      /* V(+2) + V(-2) */
    v_fma_f32 v17, 2.0, v17, v15
    v_mul_f32 v14, s74, v14
    v_mul_f32 v15, s75, v15
    v_mul_f32 v16, s74, v16
    v_mul_f32 v17, s75, v17
    v_fmac_f32_e32 v16, -2.0, v6
    v_fmac_f32_e32 v17, -2.0, v7
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v16, |v16|, |v17|
    v_mul_f32 v15, 0.5, v14
    v_mul_f32_e64 v17, 3.0, s76
    v_cmp_gt_f32 vcc, v14, v17
    v_cmp_lt_f32_e64 s[92:93], v16, v15
    s_and_b64 s[92:93], s[92:93], vcc
    v_sub_f32 v18, v18, v20            /* g = V(+2) - V(-2) */
    v_sub_f32 v19, v19, v21
    v_fma_f32 v20, 2.0, v20, v18      /* V(+2) + V(-2) */
    v_fma_f32 v21, 2.0, v21, v19
    v_mul_f32 v18, s74, v18
    v_mul_f32 v19, s75, v19
    v_mul_f32 v20, s74, v20
    v_mul_f32 v21, s75, v21
    v_fmac_f32_e32 v20, -2.0, v8
    v_fmac_f32_e32 v21, -2.0, v9
    v_add_f32_e64 v18, |v18|, |v19|
    v_add_f32_e64 v20, |v20|, |v21|
    v_mul_f32 v19, 0.5, v18
    v_mul_f32_e64 v21, 3.0, s76
    v_cmp_gt_f32 vcc, v18, v21
    v_cmp_lt_f32_e64 s[94:95], v20, v19
    s_and_b64 s[94:95], s[94:95], vcc
    s_or_b64 s[98:99], s[92:93], s[94:95]
    s_cbranch_scc0 .Lspin_done

                                        /* a wheel: its vectors say where each spoke comes from, useless to extrapolate. It takes the
                                         * motion of the nearest rigid thing above it at about the same depth: the body of the car */
    s_mov_b32 s54, 1
    s_cmp_lg_u64 s[92:93], 0
    s_cbranch_scc0 .Lspin_q
    s_mov_b64 exec, s[92:93]
    v_readfirstlane_b32 s68, v0
    v_readfirstlane_b32 s70, v1
    s_branch .Lspin_at
.Lspin_q:
    s_mov_b64 exec, s[94:95]
    v_readfirstlane_b32 s68, v2
    v_readfirstlane_b32 s70, v3
.Lspin_at:
    s_mov_b64 exec, -1
    v_mov_b32 v10, s68
    v_mov_b32 v11, s70
    image_load v12, v[10:11], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_and_b32 s68, s68, 0xffffffe0
    s_and_b32 s70, s70, 0xffffffe0
    v_cvt_u32_f32 v14, v4
    v_cvt_u32_f32 v15, v5
    v_and_b32 v14, 7, v14
    v_and_b32 v15, 7, v15
    v_and_b32 v16, 1, v15
    v_mul_u32_u24 v14, 28, v14
    v_mul_u32_u24 v16, 14, v16
    v_mul_u32_u24 v15, 24, v15
    v_add3_u32 v14, v14, v16, s68
    v_add_nc_u32 v10, 0xffffffae, v14   /* x = (x0 & ~31) + 28 a + 14 (b & 1) - 82 */
    v_sub_nc_u32 v11, s70, v15
    v_add_nc_u32 v11, 28, v11           /* y = (y0 & ~31) + 28 - 24 b */
    s_mov_b32 s68, 0
    s_mov_b32 s70, 0
    image_load v13, v[10:11], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[14:15], v[10:11], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v10, 2, v10
    image_load v[16:17], v[10:11], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v18, |v14|, |v15|
    v_mul_f32 v14, s74, v14
    v_mul_f32 v15, s75, v15
    v_cmp_nge_f32_e64 s[98:99], 0x457a0000, v18 /* !(|vx| + |vy| <= 4000): -10000 of the sky, or NaN */
    v_fma_f32 v16, s74, v16, -v14
    v_fma_f32 v17, s75, v17, -v15
    v_add_f32_e64 v16, |v16|, |v17|
    v_mul_f32 v17, 0x3e99999a, v31
    v_cmp_le_f32 vcc, v16, v17
    s_andn2_b64 s[98:99], vcc, s[98:99]
    v_sub_f32 v16, v13, v12
    v_mul_f32 v17, 0x3df5c28f, v12      /* 0.12 */
    v_cmp_lt_f32_e64 vcc, |v16|, v17
    s_and_b64 s[98:99], s[98:99], vcc
    s_cbranch_scc0 .Lspin_done
    s_mov_b64 exec, s[98:99]
.Lbody_max:
    v_readfirstlane_b32 s99, v13
    v_cmp_lt_f32 vcc, s99, v13
    s_cbranch_vccz .Lbody_max_end
    s_mov_b64 exec, vcc
    s_branch .Lbody_max
.Lbody_max_end:
    v_readfirstlane_b32 s68, v14
    v_readfirstlane_b32 s70, v15
    s_mov_b64 exec, -1
    s_branch .Lspin_done

.Ltrend_check:                          /* a clear change of motion: only if the point was visible in N-1, not hidden by something nearer */
    image_load v20, v[22:23], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_f32 v0, v4, v8
    v_add_f32 v1, v5, v9
    v_fma_f32 v0, v0, s72, s79
    v_fma_f32 v1, v1, s73, s80
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    v_min_u32 v0, s83, v0
    v_min_u32 v1, s84, v1
    image_load v21, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mul_f32 v21, 0x3f8ccccd, v21
    v_cmp_gt_f32 vcc, v20, v21
    s_andn2_b64 s[92:93], s[92:93], vcc
    s_branch .Ltrend_add

.Lborder:                               /* d *= min(1, distance to the border it points to / (2 |d|)) */
    v_add_f32_e64 v20, |v8|, |v8|
    v_add_f32_e64 v21, |v9|, |v9|
    v_max_f32 v20, 0x3a83126f, v20
    v_max_f32 v21, 0x3a83126f, v21
    v_rcp_f32 v20, v20
    v_rcp_f32 v21, v21
    v_sub_f32 v22, v30, v4
    v_sub_f32 v23, v31, v5
    v_cmp_gt_f32 vcc, 0, v8
    v_cndmask_b32 v22, v22, v4, vcc
    v_cmp_gt_f32 vcc, 0, v9
    v_cndmask_b32 v23, v23, v5, vcc
    v_mul_f32 v20, v20, v22
    v_mul_f32 v21, v21, v23
    v_min3_f32 v20, 1.0, v20, v21
    v_mul_f32 v8, v8, v20
    v_mul_f32 v9, v9, v20
    s_branch .Lborder_done

.Lweak:                                 /* s[98:99]: still, and what is about to land was not p's colour in N-1. It is also so between two equal lane
                                         * lines. The lanes with that colour must be the same ones in N and N-1 (3 may differ), and not the whole block */
    v_sub_f32 v26, v10, v6
    v_sub_f32 v28, v11, v7
    v_add_f32_e64 v26, |v26|, |v28|
    v_cmp_ge_f32 vcc, 1.0, v26          /* p and the source on one surface */
    s_and_b64 s[98:99], vcc, s[98:99]
    s_bcnt1_i32_b64 s85, s[98:99]
    s_cmp_lt_u32 s85, 24
    s_cbranch_scc1 .Lweak_done
    s_mov_b64 exec, s[98:99]
    v_readfirstlane_b32 s85, v16
    v_readfirstlane_b32 s54, v17
    v_readfirstlane_b32 s2, v18
    s_mov_b64 exec, -1
    v_cvt_u32_f32 v30, v4
    v_cvt_u32_f32 v31, v5
    image_load v[28:30], v[30:31], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_subrev_f32 v26, s85, v16
    v_subrev_f32 v27, s54, v17          /* not v14: .Lconfirm needs it */
    v_subrev_f32 v31, s2, v18
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v26, v26, |v31|
    v_cmp_gt_f32_e64 s[86:87], 0x3df5c28f, v26 /* 0.12 */
    s_waitcnt vmcnt(0)
    v_subrev_f32 v28, s85, v28
    v_subrev_f32 v29, s54, v29
    v_subrev_f32 v30, s2, v30
    v_add_f32_e64 v28, |v28|, |v29|
    v_add_f32_e64 v28, v28, |v30|
    v_cmp_gt_f32 vcc, 0x3df5c28f, v28
    s_bcnt1_i32_b64 s85, s[86:87]
    s_cmp_gt_u32 s85, 56
    s_cbranch_scc1 .Lweak_done
    s_xor_b64 vcc, vcc, s[86:87]
    s_bcnt1_i32_b64 s85, vcc
    s_cmp_gt_u32 s85, 3
    s_cbranch_scc1 .Lweak_done
    s_or_b64 s[96:97], s[96:97], s[98:99]
    s_branch .Lweak_done

.Lcut:                                  /* Something here is explained by nothing. A cut, a flash? 64 points in 16 places over the whole screen
                                         * decide, the same ones in every block. Half of them changed: if N-1 has the same surfaces moving in the same way in
                                         * the same places it is only the light (or the game has begun to draw over the older image): everything keeps moving
                                         * and the older image is not believed. If not it is a cut, where the vectors mean nothing: the block shows the real
                                         * frame */
    s_mov_b32 s103, 1
    s_bcnt1_i32_b64 s85, vcc
    s_cmp_lt_u32 s85, 48                /* the light changed here: no old colours in the holes */
    s_cselect_b64 s[90:91], s[90:91], 0
    v_cvt_u32_f32 v8, v4
    v_cvt_u32_f32 v9, v5
    v_and_b32 v8, 7, v8
    v_and_b32 v9, 7, v9
    v_bfe_u32 v26, v8, 1, 2
    v_bfe_u32 v27, v9, 1, 2
    v_lshl_add_u32 v26, v26, 1, 1
    v_lshl_add_u32 v27, v27, 1, 1
    v_mul_u32_u24 v26, s52, v26
    v_mul_u32_u24 v27, s53, v27
    v_lshrrev_b32 v26, 3, v26
    v_lshrrev_b32 v27, 3, v27
    v_and_b32 v26, -8, v26
    v_and_b32 v27, -4, v27
    v_and_b32 v8, 1, v8
    v_and_b32 v9, 1, v9
    v_lshl_add_u32 v8, v8, 2, v26
    v_lshl_add_u32 v9, v9, 1, v27
    image_load v[26:27], v[8:9], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_cvt_f32_u32 v8, v8
    v_cvt_f32_u32 v9, v9
    s_waitcnt vmcnt(0)
    v_fma_f32 v26, s105, v26, v8
    v_fma_f32 v27, s105, v27, v9
    v_mul_f32 v26, s81, v26
    v_mul_f32 v27, s82, v27
    v_mul_f32 v8, s81, v8
    v_mul_f32 v9, s82, v9
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    v_cvt_rpi_i32_f32 v8, v8
    v_cvt_rpi_i32_f32 v9, v9
    v_cmp_ge_u32_e64 s[96:97], s55, v26 /* leaves the screen, or no vector: says nothing */
    v_cmp_ge_u32 vcc, s56, v27
    s_and_b64 s[96:97], s[96:97], vcc
    image_load v[29:31], v[26:27], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[26:28], v[8:9], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v26, v29
    v_sub_f32 v27, v27, v30
    v_sub_f32 v28, v28, v31
    v_add_f32 v29, v26, v27             /* brighter or darker */
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v26, v26, |v28|
    v_cmp_lt_f32 vcc, 0x3e0f5c29, v26
    s_and_b64 vcc, vcc, s[96:97]
    s_bcnt1_i32_b64 s85, vcc
    s_bcnt1_i32_b64 s54, s[96:97]
    s_cmp_lt_u32 s54, 16
    s_cbranch_scc1 .Lcut_done
    s_lshl_b32 s68, s85, 1
    s_cmp_lt_u32 s68, s54               /* half of them changed? In ordinary scenes it is less than a third */
    s_cbranch_scc1 .Lcut_done
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lcut_sign
    v_cvt_u32_f32 v8, v4
    v_cvt_u32_f32 v9, v5
    v_and_b32 v8, 7, v8
    v_and_b32 v9, 7, v9
    v_bfe_u32 v26, v8, 1, 2
    v_bfe_u32 v27, v9, 1, 2
    v_lshl_add_u32 v26, v26, 1, 1
    v_lshl_add_u32 v27, v27, 1, 1
    v_mul_u32_u24 v26, s52, v26
    v_mul_u32_u24 v27, s53, v27
    v_lshrrev_b32 v26, 3, v26
    v_lshrrev_b32 v27, 3, v27
    v_and_b32 v26, -8, v26
    v_and_b32 v27, -4, v27
    v_and_b32 v8, 1, v8
    v_and_b32 v9, 1, v9
    v_lshl_add_u32 v8, v8, 2, v26
    v_lshl_add_u32 v9, v9, 1, v27
    image_load v[26:27], v[8:9], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v28, v[8:9], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_cvt_f32_u32 v30, v8
    v_cvt_f32_u32 v31, v9
    s_waitcnt vmcnt(0)
    v_add_f32 v30, v26, v30
    v_add_f32 v31, v27, v31
    v_cvt_rpi_i32_f32 v8, v30
    v_cvt_rpi_i32_f32 v9, v31
    image_load v29, v[8:9], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[30:31], v[8:9], s[36:43] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, 0x3dcccccd, v28       /* the same depth within a tenth */
    v_add_f32_e64 v9, |v26|, |v27|
    v_mul_f32 v9, 0x3eb33333, v9
    v_max_f32 v9, 2.0, v9               /* and the same motion within max(2 texels, 0.35 |v|) */
    s_waitcnt vmcnt(0)
    v_sub_f32 v29, v29, v28
    v_cmp_le_f32_e64 vcc, |v29|, v8
    s_and_b64 s[96:97], s[96:97], vcc
    v_sub_f32 v30, v30, v26
    v_sub_f32 v31, v31, v27
    v_add_f32_e64 v30, |v30|, |v31|
    v_cmp_le_f32 vcc, v30, v9
    s_and_b64 vcc, vcc, s[96:97]
    s_bcnt1_i32_b64 s85, vcc
    s_lshl_b32 s85, s85, 1
    s_cmp_lt_u32 s85, s54
    s_cbranch_scc1 .Lcut_yes
.Lcut_light:
    s_mov_b32 s102, 1
    s_mov_b64 s[90:91], 0               /* no old colours in the holes */
    s_branch .Lstill_done
.Lcut_sign:                             /* no copies of N-1: it is the light if 7 of 8 changed in the same direction, all brighter or all darker */
    v_cndmask_b32_e32 v29, 0, v29, vcc
    v_cmp_lt_f32 vcc, 0, v29
    s_bcnt1_i32_b64 s68, vcc
    s_sub_u32 s2, s85, s68
    s_min_u32 s2, s2, s68
    s_lshl_b32 s2, s2, 3
    s_cmp_le_u32 s2, s85
    s_cbranch_scc1 .Lcut_light
.Lcut_yes:
    s_mov_b64 s[90:91], 0
    s_mov_b64 s[94:95], exec
    s_branch .Llock_done

.Lstill:                                /* s[64:65] = 24 lanes or more that did not change although they should have moved: a shadow or a light that goes
                                         * with the camera, a dark panel. If that holds for the block as a whole and it is not something that was
                                         * hidden in N-1, all of it stays */
    s_cmp_eq_u32 s103, 0
    s_cbranch_scc1 .Lcut                /* first of all: is it a cut? A generated image shows N itself after one */
    v_sub_f32 v26, v15, v0
    v_cmp_lt_f32 vcc, 0x3d23d70a, v26   /* lanes where moving is better */
    s_and_b64 vcc, vcc, s[62:63]
    s_bcnt1_i32_b64 s54, vcc
    s_mul_i32 s54, s54, 3
    s_cmp_gt_u32 s54, s85
    s_cbranch_scc1 .Lstill_done
    s_mov_b64 s[96:97], s[64:65]
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lstill_nz
    v_fma_f32 v28, v6, s100, v4
    v_fma_f32 v29, v7, s100, v5
    v_cvt_rpi_i32_f32 v30, v28
    v_cvt_rpi_i32_f32 v31, v29
    v_cmp_ge_u32 vcc, s55, v30          /* s[98:99] is still needed at .Lstill_done: not here */
    s_and_b64 s[96:97], s[96:97], vcc
    v_cmp_ge_u32 vcc, s56, v31
    s_and_b64 s[96:97], s[96:97], vcc
    v_fma_f32 v28, v28, s72, s79
    v_fma_f32 v29, v29, s73, s80
    v_cvt_u32_f32 v28, v28
    v_cvt_u32_f32 v29, v29
    v_min_u32 v28, s83, v28
    v_min_u32 v29, s84, v29
    v_fma_f32 v30, v4, s72, s79
    v_fma_f32 v31, v5, s73, s80
    v_cvt_u32_f32 v30, v30
    v_cvt_u32_f32 v31, v31
    v_min_u32 v30, s83, v30
    v_min_u32 v31, s84, v31
    image_load v28, v[28:29], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v30, v[30:31], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mul_f32 v30, 0x3f8ccccd, v30      /* 1.1 */
    v_cmp_le_f32 vcc, v28, v30
    s_and_b64 s[96:97], s[96:97], vcc
    s_bcnt1_i32_b64 s85, s[96:97]
    s_cmp_lt_u32 s85, 24
    s_cbranch_scc1 .Lstill_done
.Lstill_nz:
    v_sub_f32 v26, v10, v6
    v_sub_f32 v28, v11, v7
    v_add_f32_e64 v26, |v26|, |v28|
    v_add_f32_e64 v28, |v6|, |v7|
    v_mul_f32 v28, 0x3e800000, v28
    v_max_f32 v28, 1.0, v28             /* max(1, |e0| / 4) */
    v_cmp_gt_f32 vcc, v26, v28
    s_or_b64 s[96:97], vcc, s[88:89]
    s_or_b64 s[96:97], s[96:97], s[86:87]
    s_orn2_b64 s[94:95], s[94:95], s[96:97]
    s_branch .Lstill_done

.Lnew:                                  /* A line of subtitles that was not there in the older image. Its letters are white next to black, and neither moving
                                         * nor standing still explains them. First the letters at p, then the ones about to be dragged to p */
    v_min_f32 v26, v0, v15
    v_cmp_lt_f32_e64 s[96:97], 0x3e99999a, v26 /* 0.3 */
    v_cmp_lt_f32 vcc, 0.5, v17
    s_and_b64 s[96:97], s[96:97], vcc
    s_andn2_b64 s[96:97], s[96:97], s[88:89] /* the rim of a wheel looks just like it */
    v_cmp_lt_f32_e64 s[92:93], 0x3e99999a, v2
    v_cmp_lt_f32 vcc, 0.5, v24
    s_and_b64 s[92:93], s[92:93], vcc
    s_andn2_b64 s[92:93], s[92:93], s[88:89]
    s_cmp_lg_u64 s[96:97], 0
    s_cbranch_scc0 .Lnew_q
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lnew_p1
    v_fma_f32 v28, v6, s100, v4
    v_fma_f32 v29, v7, s100, v5
    v_cvt_rpi_i32_f32 v30, v28
    v_cvt_rpi_i32_f32 v31, v29
    v_cmp_ge_u32_e64 s[98:99], s55, v30
    v_cmp_ge_u32 vcc, s56, v31
    s_and_b64 s[96:97], s[96:97], s[98:99]
    s_and_b64 s[96:97], s[96:97], vcc
    v_fma_f32 v28, v28, s72, s79
    v_fma_f32 v29, v29, s73, s80
    v_cvt_u32_f32 v28, v28
    v_cvt_u32_f32 v29, v29
    v_min_u32 v28, s83, v28
    v_min_u32 v29, s84, v29
    v_fma_f32 v30, v4, s72, s79
    v_fma_f32 v31, v5, s73, s80
    v_cvt_u32_f32 v30, v30
    v_cvt_u32_f32 v31, v31
    v_min_u32 v30, s83, v30
    v_min_u32 v31, s84, v31
    image_load v28, v[28:29], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v30, v[30:31], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mul_f32 v30, 0x3f8ccccd, v30      /* 1.1 */
    v_cmp_le_f32 vcc, v28, v30
    s_and_b64 s[96:97], s[96:97], vcc
.Lnew_p1:
    v_max3_f32 v26, v16, v17, v18
    v_min3_f32 v28, v16, v17, v18
    v_sub_f32 v26, v26, v28
    v_cmp_gt_f32 vcc, 0x3e19999a, v26   /* 0.15: white or grey */
    s_and_b64 s[96:97], s[96:97], vcc
    v_cmp_lt_f32 vcc, 0.5, v17
    s_and_b64 s[96:97], s[96:97], vcc
    s_bcnt1_i32_b64 s85, vcc
    s_bcnt1_i32_b64 s54, s[96:97]
    v_cmp_gt_f32 vcc, 0x3eae147b, v17   /* 0.34: something dark next to them */
    s_mul_i32 s85, s85, 3
    s_lshl_b32 s2, s54, 2
    s_cbranch_vccz .Lnew_q
    s_cmp_lt_u32 s54, 2
    s_cbranch_scc1 .Lnew_q
    s_cmp_ge_u32 s2, s85                /* 3 of 4 of the white lanes */
    s_cbranch_scc1 .Lnew_yes
.Lnew_q:
    s_cmp_lg_u64 s[92:93], 0
    s_cbranch_scc0 .Llock_done
    v_cvt_f32_u32 v8, v12
    v_cvt_f32_u32 v9, v13
    v_fma_f32 v26, v10, s77, v8
    v_fma_f32 v27, v11, s77, v9
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    image_load v[26:28], v[26:27], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v26, v23
    v_sub_f32 v27, v27, v24
    v_sub_f32 v28, v28, v25
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v26, v26, |v28|
    v_cmp_lt_f32 vcc, 0x3e99999a, v26
    s_and_b64 s[92:93], s[92:93], vcc
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lnew_q1
    v_fma_f32 v28, v10, s100, v8
    v_fma_f32 v29, v11, s100, v9
    v_cvt_rpi_i32_f32 v30, v28
    v_cvt_rpi_i32_f32 v31, v29
    v_cmp_ge_u32_e64 s[98:99], s55, v30
    v_cmp_ge_u32 vcc, s56, v31
    s_and_b64 s[92:93], s[92:93], s[98:99]
    s_and_b64 s[92:93], s[92:93], vcc
    v_fma_f32 v28, v28, s72, s79
    v_fma_f32 v29, v29, s73, s80
    v_cvt_u32_f32 v28, v28
    v_cvt_u32_f32 v29, v29
    v_min_u32 v28, s83, v28
    v_min_u32 v29, s84, v29
    v_fma_f32 v30, v8, s72, s79
    v_fma_f32 v31, v9, s73, s80
    v_cvt_u32_f32 v30, v30
    v_cvt_u32_f32 v31, v31
    v_min_u32 v30, s83, v30
    v_min_u32 v31, s84, v31
    image_load v28, v[28:29], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v30, v[30:31], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mul_f32 v30, 0x3f8ccccd, v30      /* 1.1 */
    v_cmp_le_f32 vcc, v28, v30
    s_and_b64 s[92:93], s[92:93], vcc
.Lnew_q1:
    v_max3_f32 v26, v23, v24, v25
    v_min3_f32 v28, v23, v24, v25
    v_sub_f32 v26, v26, v28
    v_cmp_gt_f32 vcc, 0x3e19999a, v26   /* 0.15: white or grey */
    s_and_b64 s[92:93], s[92:93], vcc
    v_cmp_lt_f32 vcc, 0.5, v24
    s_and_b64 s[92:93], s[92:93], vcc
    s_bcnt1_i32_b64 s85, vcc
    s_bcnt1_i32_b64 s54, s[92:93]
    v_cmp_gt_f32 vcc, 0x3eae147b, v24   /* 0.34: something dark next to them */
    s_mul_i32 s85, s85, 3
    s_lshl_b32 s2, s54, 2
    s_cbranch_vccz .Llock_done
    s_cmp_lt_u32 s54, 2
    s_cbranch_scc1 .Llock_done
    s_cmp_ge_u32 s2, s85
    s_cbranch_scc0 .Llock_done
.Lnew_yes:
    s_mov_b64 s[94:95], exec
    s_branch .Llock_done

.Lconfirm:                              /* LK = s[96:97], RJ = s[92:93]. The point was visible in N-1? Does moving explain the source? */
    v_cmp_lt_f32 vcc, 0.5, v17
    s_and_b64 s[86:87], vcc, s[96:97]
    v_cmp_gt_f32 vcc, 0xbe22f983, v14
    s_and_b64 s[86:87], vcc, s[86:87]   /* TEXT candidates: bright, still, and old(p + m) is 1/(2 pi) = 0.159 darker (a free constant) */
    s_andn2_b64 s[96:97], s[96:97], s[88:89] /* a wheel, a hole: standing still proves nothing */
    s_cmp_eq_u32 s105, 1.0
    s_cselect_b32 s70, 4, 16           /* a generated image has pieces of N in it: standing still proves less there */
    s_bcnt1_i32_b64 s85, s[98:99]
    s_cmp_lt_u32 s85, s70               /* fewer than 4 lanes: chance, unless it is a letter */
    s_cbranch_scc1 .Ltext
    s_cmp_lg_u32 s102, 0
    s_cbranch_scc1 .Ltext               /* a flash: only sure text stays */
    v_cvt_f32_u32 v8, v12
    v_cvt_f32_u32 v9, v13
    v_fma_f32 v26, v10, s77, v8         /* where the source was in the older image */
    v_fma_f32 v27, v11, s77, v9
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    s_mov_b64 s[62:63], 0
    s_bfe_u32 s2, s61, 0x30018
    s_cbranch_scc1 .Lbox_cf
.Lbox_cf_done:
    s_mov_b64 s[98:99], 0               /* undecided: hidden or off the screen in N-1 */
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lconfirm_nz
    v_fma_f32 v28, v10, s100, v8        /* where the source was in N-1 */
    v_fma_f32 v29, v11, s100, v9
    v_fma_f32 v30, v6, s100, v4         /* where p was */
    v_fma_f32 v31, v7, s100, v5
    v_cndmask_b32_e64 v28, v28, v30, s[96:97]
    v_cndmask_b32_e64 v29, v29, v31, s[96:97]
    v_cndmask_b32_e64 v8, v8, v4, s[96:97]
    v_cndmask_b32_e64 v9, v9, v5, s[96:97]
    v_cvt_rpi_i32_f32 v30, v28
    v_cvt_rpi_i32_f32 v31, v29
    v_cmp_lt_u32_e64 s[98:99], s55, v30
    v_cmp_lt_u32 vcc, s56, v31
    s_or_b64 s[98:99], s[98:99], vcc
    v_fma_f32 v28, v28, s72, s79
    v_fma_f32 v29, v29, s73, s80
    v_cvt_u32_f32 v28, v28
    v_cvt_u32_f32 v29, v29
    v_min_u32 v28, s83, v28
    v_min_u32 v29, s84, v29
    v_fma_f32 v8, v8, s72, s79
    v_fma_f32 v9, v9, s73, s80
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    v_min_u32 v8, s83, v8
    v_min_u32 v9, s84, v9
    image_load v30, v[28:29], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v31, v[8:9], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
.Lconfirm_nz:
    image_load v[26:28], v[26:27], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lconfirm_nz2
    v_mul_f32 v31, 0x3f8ccccd, v31
    v_cmp_gt_f32 vcc, v30, v31
    s_or_b64 s[98:99], s[98:99], vcc
.Lconfirm_nz2:
    v_sub_f32 v26, v26, v23
    v_sub_f32 v27, v27, v24
    v_sub_f32 v28, v28, v25
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v26, v26, |v28|
    v_cndmask_b32_e64 v26, v26, 1.0, s[62:63]
    /* Hidden or off the screen in N-1, but exactly the same in both images: it stands still. First p, */
    v_cmp_gt_f32 vcc, 0x3b83126f, v15   /* 0.004 */
    s_and_b64 vcc, vcc, s[96:97]
    s_andn2_b64 s[98:99], s[98:99], vcc
    /* then the source: a digit that lies near the edge is not dragged beside itself */
    v_cmp_gt_f32 vcc, 0x3b83126f, v2   /* 0.004 */
    s_and_b64 vcc, vcc, s[92:93]
    s_andn2_b64 s[98:99], s[98:99], vcc
    v_mul_f32 v27, 0x40400000, v2
    v_max_f32 v27, 0x3db851ec, v27
    v_cmp_gt_f32 vcc, v26, v27
    s_and_b64 s[92:93], s[92:93], vcc
    s_or_b64 vcc, s[92:93], s[96:97]
    s_and_b64 s[98:99], s[98:99], vcc
    s_andn2_b64 s[92:93], s[92:93], s[98:99]
    s_andn2_b64 s[96:97], s[96:97], s[98:99]
    s_cmp_lg_u64 s[86:87], 0
    s_cbranch_scc1 .Lconfirm_text
    /* No bright letter here: what is about to cover p, or to leave it, is not kept back because p looked the same by chance. */
    v_sub_f32 v26, v10, v6
    v_sub_f32 v28, v11, v7
    v_add_f32_e64 v26, |v26|, |v28|
    v_add_f32_e64 v28, |v6|, |v7|
    v_mul_f32 v28, 0x3e800000, v28
    v_max_f32 v28, 1.0, v28             /* max(1, |e0| / 4) */
    v_cmp_gt_f32 vcc, v26, v28
    s_or_b64 vcc, vcc, s[88:89]
    s_andn2_b64 s[96:97], s[96:97], vcc
    s_andn2_b64 s[98:99], s[98:99], vcc
    s_or_b32 s2, s103, s78
    s_cbranch_scc1 .Lconfirm_text
    /* Above the subtitles, and not in a busy block: the edge of a picket or a wire half a pixel off is not something that stands still. Moving explains a
     * lane if its green lies between those of the four pixels around the place it came from. */
    v_cvt_f32_u32 v8, v12
    v_cvt_f32_u32 v9, v13
    v_cndmask_b32_e64 v26, v8, v4, s[96:97]
    v_cndmask_b32_e64 v27, v9, v5, s[96:97]
    v_cndmask_b32_e64 v28, v10, v6, s[96:97]
    v_cndmask_b32_e64 v29, v11, v7, s[96:97]
    v_cndmask_b32_e64 v8, v24, v17, s[96:97]
    v_add_f32_e64 v9, |v28|, |v29|
    v_mul_f32_e64 v30, 8.0, s76         /* 8 px per frame or more */
    v_cmp_ge_f32_e64 s[62:63], v9, v30
    v_fmac_f32_e32 v26, s77, v28
    v_fmac_f32_e32 v27, s77, v29
    v_cvt_u32_f32 v26, v26
    v_cvt_u32_f32 v27, v27
    image_load v28, v[26:27], s[12:19] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v26, 1, v26
    image_load v29, v[26:27], s[12:19] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v27, 1, v27
    image_load v30, v[26:27], s[12:19] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v26, -1, v26
    image_load v31, v[26:27], s[12:19] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_min3_f32 v9, v28, v29, v30
    v_min_f32 v9, v9, v31
    v_max3_f32 v28, v28, v29, v30
    v_max_f32 v28, v28, v31
    v_subrev_f32 v9, 0x3cf5c28f, v9     /* 0.03 */
    v_add_f32 v28, 0x3cf5c28f, v28
    v_cmp_le_f32 vcc, v9, v8
    s_and_b64 s[62:63], s[62:63], vcc
    v_cmp_ge_f32 vcc, v28, v8
    s_and_b64 vcc, vcc, s[62:63]
    s_or_b64 s[62:63], s[92:93], s[96:97]
    s_or_b64 s[62:63], s[62:63], s[98:99]
    s_andn2_b64 s[62:63], s[62:63], vcc
    s_bcnt1_i32_b64 s85, s[62:63]
    s_cmp_gt_u32 s85, 2                 /* more than 2 lanes it does not explain: the others say the same, a letter or an icon */
    s_cbranch_scc1 .Lconfirm_text
    s_andn2_b64 s[92:93], s[92:93], vcc
    s_andn2_b64 s[96:97], s[96:97], vcc
    s_andn2_b64 s[98:99], s[98:99], vcc
.Lconfirm_text:
    s_or_b64 s[92:93], s[92:93], s[96:97]
    /* Undecided lanes count where the subtitles are. */
    s_cmp_eq_u32 s103, 0
    s_cbranch_scc1 .Lconfirm_sure
    s_or_b64 s[92:93], s[92:93], s[98:99]
.Lconfirm_sure:
    s_bcnt1_i32_b64 s85, s[92:93]
    s_cmp_lt_u32 s85, s70               /* fewer than 4 lanes: chance */
    s_cbranch_scc1 .Ltext
    /* What does not move is equal in both frames. If more lanes are only nearly equal, it is chance on a smooth texture. */
    v_cmp_le_f32 vcc, 0x3d23d70a, v15
    s_and_b64 s[64:65], s[64:65], vcc
    v_cmp_gt_f32 vcc, 0x3df5c28f, v15
    s_and_b64 s[64:65], s[64:65], vcc
    s_bcnt1_i32_b64 s54, s[64:65]
    s_cmp_lt_u32 s85, s54
    s_cbranch_scc1 .Ltext
    s_or_b64 s[94:95], s[94:95], s[92:93]
    s_bcnt1_i32_b64 s85, s[96:97]
    s_cmp_lt_u32 s85, 8
    s_cbranch_scc1 .Ltext
    /* 8 sure ones: the soft edges of the letters too */
    v_max_f32 v26, v0, v1
    v_cndmask_b32_e64 v26, v26, v0, s[88:89]
    v_mul_f32 v27, 0x3fc00000, v15
    v_max_f32 v27, 0x3d75c28f, v27      /* max(0.06, 1.5 dp) */
    v_cmp_gt_f32_e64 s[98:99], v26, v27
    v_cmp_gt_f32 vcc, 0x3da3d70a, v15   /* dp < 0.08 */
    s_and_b64 s[98:99], s[98:99], vcc
    v_add_f32_e64 v26, |v6|, |v7|
    v_cmp_lt_f32 vcc, 0x3dcccccd, v26
    s_and_b64 s[98:99], s[98:99], vcc
    s_or_b64 s[94:95], s[94:95], s[98:99]

.Ltext:                                 /* TEXT rule of fg_blend.s: one lane is bright, did not change and moving does not explain it. If nothing
                                         * about as bright changed in the block and there are darker lanes, it is a letter: the whole block stays */
    s_cmp_lg_u64 s[86:87], 0
    s_cbranch_scc0 .Lconfirm_done
    s_mov_b64 exec, s[86:87]
    v_readfirstlane_b32 s85, v17
    s_mov_b64 exec, -1
    s_sub_u32 s85, s85, 0x333333        /* on the float bits */
    v_fmamk_f32 v26, v15, 0x3eaaaaab, v17
    v_cmp_lt_f32 vcc, s85, v26
    s_bcnt1_i32_b64 s85, vcc
    s_cmp_gt_u32 s85, 56
    s_cbranch_scc1 .Lconfirm_done
    v_cmp_le_f32_e64 s[98:99], 0x3e22f983, v15
    s_and_b64 s[98:99], s[98:99], vcc
    s_cselect_b64 s[94:95], s[94:95], exec
    s_branch .Lconfirm_done

.Lfill_prev:                            /* holes that the older image can fill: bilinear, at p + m (1 + back/S) */
    v_add_f32 v0, v4, v10
    v_add_f32 v1, v5, v11
    v_fmac_f32_e32 v0, s77, v10
    v_fmac_f32_e32 v1, s77, v11
    s_bitcmp1_b32 s69, 1
    s_cbranch_scc1 .Lm_older
.Lm_older_back:
    s_cmp_lg_u32 s78, 0
    s_cbranch_scc1 .Lfill_near
    v_floor_f32 v2, v0
    v_floor_f32 v3, v1
    v_sub_f32 v8, v0, v2
    v_sub_f32 v9, v1, v3
    v_cvt_u32_f32 v6, v2
    v_cvt_u32_f32 v7, v3
    image_load v[23:25], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, 1, v6
    image_load v[26:28], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v7, 1, v7
    image_load v[29:31], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, -1, v6
    image_load v[0:2], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v26, v23
    v_sub_f32 v27, v27, v24
    v_sub_f32 v28, v28, v25
    v_sub_f32 v29, v29, v0
    v_sub_f32 v30, v30, v1
    v_sub_f32 v31, v31, v2
    v_fmac_f32_e32 v23, v8, v26
    v_fmac_f32_e32 v24, v8, v27
    v_fmac_f32_e32 v25, v8, v28
    v_fmac_f32_e32 v0, v8, v29
    v_fmac_f32_e32 v1, v8, v30
    v_fmac_f32_e32 v2, v8, v31
    v_sub_f32 v0, v0, v23
    v_sub_f32 v1, v1, v24
    v_sub_f32 v2, v2, v25
    v_fmac_f32_e32 v23, v9, v0
    v_fmac_f32_e32 v24, v9, v1
    v_fmac_f32_e32 v25, v9, v2
    v_cndmask_b32_e64 v20, v20, v23, s[90:91]
    v_cndmask_b32_e64 v21, v21, v24, s[90:91]
    v_cndmask_b32_e64 v22, v22, v25, s[90:91]
    s_branch .Lfill_done
.Lfill_near:                            /* a busy block: the nearest texel will do */
    v_cvt_rpi_i32_f32 v0, v0
    v_cvt_rpi_i32_f32 v1, v1
    image_load v[23:25], v[0:1], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_cndmask_b32_e64 v20, v20, v23, s[90:91]
    v_cndmask_b32_e64 v21, v21, v24, s[90:91]
    v_cndmask_b32_e64 v22, v22, v25, s[90:91]
    s_branch .Lfill_done

    /* ==== The subtitle box (words of the pre-pass, see fg_inter_pre.s: s60 = box in N, s61 = box in the older image)
     * It is see-through and belongs to the screen: its pixels show N, unmoved. A source under it (s[62:63]) is looked at
     * again in .Lbox_off, where the box is taken off. s[92:93]: the older image shows that source in the open.
     * s[96:97]: p's own old place was under the box of the older image, so that colour proves nothing. */
.Lbox:
    s_bfe_u32 s102, s60, 0x30018        /* lines, N */
    s_bfe_u32 s103, s61, 0x30018        /* lines, older image */
    s_and_b32 s92, s60, 0xfff           /* first column */
    s_bfe_u32 s93, s60, 0xc000c
    s_sub_u32 s93, s93, s92             /* width - 1 */
    s_mul_i32 s94, s102, 96
    s_sub_u32 s94, 1982, s94            /* first row, 1886 for one line */
    s_cmp_eq_u32 s102, 0
    s_cselect_b32 s94, 0xffff, s94
    s_sub_u32 s95, 1985, s94            /* height - 1 */
    s_and_b32 s96, s61, 0xfff
    s_bfe_u32 s97, s61, 0xc000c
    s_sub_u32 s97, s97, s96
    s_mul_i32 s98, s103, 96
    s_sub_u32 s98, 1982, s98
    s_cmp_eq_u32 s103, 0
    s_cselect_b32 s98, 0xffff, s98
    s_sub_u32 s99, 1985, s98
    v_add_f32 v12, v4, v8               /* source */
    v_add_f32 v13, v5, v9
    v_cvt_u32_f32 v14, v12
    v_cvt_u32_f32 v15, v13
    v_add_f32 v16, v4, v10              /* its place in the older image */
    v_add_f32 v17, v5, v11
    v_fmac_f32_e32 v16, s77, v10
    v_fmac_f32_e32 v17, s77, v11
    v_cvt_rpi_i32_f32 v18, v16
    v_cvt_rpi_i32_f32 v19, v17
    v_fma_f32 v20, v6, s77, v4          /* where p was, by its own vector */
    v_fma_f32 v21, v7, s77, v5
    v_cvt_rpi_i32_f32 v20, v20
    v_cvt_rpi_i32_f32 v21, v21
    v_subrev_nc_u32 v22, s92, v2        /* p in the box of N? */
    v_subrev_nc_u32 v23, s94, v3
    v_cmp_ge_u32_e64 s[102:103], s93, v22
    v_cmp_ge_u32 vcc, s95, v23
    s_and_b64 s[102:103], s[102:103], vcc
    v_subrev_nc_u32 v22, s92, v14       /* source in the box of N? */
    v_subrev_nc_u32 v24, s94, v15
    v_cmp_ge_u32_e64 s[62:63], s93, v22
    v_cmp_ge_u32 vcc, s95, v24
    s_sub_u32 s2, s95, 3
    s_and_b64 s[62:63], s[62:63], vcc
    v_subrev_nc_u32 v22, s96, v18       /* old place in the old box? */
    v_subrev_nc_u32 v23, s98, v19
    v_cmp_ge_u32_e64 s[94:95], s97, v22
    v_cmp_ge_u32 vcc, s99, v23
    s_and_b64 s[94:95], s[94:95], vcc
    v_subrev_nc_u32 v22, s96, v20
    v_subrev_nc_u32 v23, s98, v21
    v_cmp_ge_u32_e64 s[96:97], s97, v22
    v_cmp_ge_u32 vcc, s99, v23
    s_and_b64 s[96:97], s[96:97], vcc
    s_andn2_b64 s[90:91], s[90:91], s[94:95] /* no hole is filled from under a box */
    s_andn2_b64 s[90:91], s[90:91], s[102:103]
    s_andn2_b64 s[62:63], s[62:63], s[90:91]
    s_andn2_b64 s[62:63], s[62:63], s[102:103]
    v_cndmask_b32_e64 v8, v8, 0, s[102:103]
    v_cndmask_b32_e64 v9, v9, 0, s[102:103]
    s_cmp_lg_u64 s[62:63], 0
    s_cbranch_scc0 .Lbox_done
    v_cmp_ge_u32_e64 s[92:93], s55, v18
    v_cmp_ge_u32 vcc, s56, v19
    s_and_b64 s[92:93], s[92:93], vcc
    s_andn2_b64 s[92:93], s[92:93], s[94:95]
    v_fma_f32 v12, v12, s72, s79
    v_fma_f32 v13, v13, s73, s80
    v_fma_f32 v16, v16, s72, s79
    v_fma_f32 v17, v17, s73, s80
    v_cvt_u32_f32 v12, v12
    v_cvt_u32_f32 v13, v13
    v_cvt_u32_f32 v16, v16
    v_cvt_u32_f32 v17, v17
    image_load v14, v[12:13], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v15, v[16:17], s[44:51] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mul_f32 v12, 0x3f8ccccd, v14      /* not nearer by 10 %, not farther by a half */
    v_mul_f32 v13, 0x3fc00000, v15
    v_cmp_ge_f32 vcc, v12, v15
    s_and_b64 s[92:93], s[92:93], vcc
    v_cmp_ge_f32 vcc, v13, v14
    s_and_b64 s[92:93], s[92:93], vcc
    v_mov_b32 v12, s2                   /* s[94:95]: not in the outer 4 rows, where the box may or may not be */
    v_cmp_lt_u32_e64 s[94:95], 3, v24
    v_cmp_gt_u32 vcc, v12, v24
    s_and_b64 s[94:95], s[94:95], vcc
    s_branch .Lbox_done

.Lbox_off:                              /* v[20:22] = source under the box, v[16:18] = N at p. Light = (light - 0.75 box) / 0.25, as a
                                         * function of the PQ value (error 0.002). If that looks like the road at p it is right; if not
                                         * there was a letter, or a mark on the road: the older image, when it agrees with one of
                                         * the two; if nothing agrees, p does not move. */
    v_add_f32 v26, 0xbe750ba6, v20      /* - PQ(0.75 x 5.9 nits) .. */
    v_add_f32 v27, 0xbe697c8c, v21
    v_add_f32 v28, 0xbe859957, v22
    v_max_f32 v26, 0, v26
    v_max_f32 v27, 0, v27
    v_max_f32 v28, 0, v28
    v_sqrt_f32 v29, v26
    v_sqrt_f32 v30, v27
    v_sqrt_f32 v31, v28
    v_mul_f32 v26, 0x3f64cc2c, v26
    v_mul_f32 v27, 0x3f666264, v27
    v_mul_f32 v28, 0x3f61cd33, v28
    v_fmac_f32_e32 v26, 0xbefd5c5a, v29
    v_fmac_f32_e32 v27, 0xbef1af08, v30
    v_fmac_f32_e32 v28, 0xbf09dc05, v31
    v_sqrt_f32 v29, v29
    v_sqrt_f32 v30, v30
    v_sqrt_f32 v31, v31
    v_fmac_f32_e32 v26, 0x3f83d973, v29
    v_fmac_f32_e32 v27, 0x3f7e6c60, v30
    v_fmac_f32_e32 v28, 0x3f8c9c99, v31
    v_add_f32 v26, 0xbd9e5ffc, v26
    v_add_f32 v27, 0xbd9caee4, v27
    v_add_f32 v28, 0xbda0baac, v28
    v_cndmask_b32_e64 v26, v20, v26, s[94:95]
    v_cndmask_b32_e64 v27, v21, v27, s[94:95]
    v_cndmask_b32_e64 v28, v22, v28, s[94:95]
    v_add_f32 v0, v4, v10
    v_add_f32 v1, v5, v11
    v_fmac_f32_e32 v0, s77, v10
    v_fmac_f32_e32 v1, s77, v11
    v_cvt_rpi_i32_f32 v0, v0
    v_cvt_rpi_i32_f32 v1, v1
    image_load v[29:31], v[0:1], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_sub_f32 v0, v26, v16
    v_sub_f32 v1, v27, v17
    v_add_f32_e64 v0, |v0|, |v1|
    v_sub_f32 v1, v28, v18
    v_add_f32_e64 v0, v0, |v1|          /* free of the box - p */
    v_cmp_gt_f32_e64 s[98:99], 0x3dcccccd, v0 /* 0.1 */
    s_waitcnt vmcnt(0)
    v_sub_f32 v0, v29, v16
    v_sub_f32 v1, v30, v17
    v_add_f32_e64 v0, |v0|, |v1|
    v_sub_f32 v1, v31, v18
    v_add_f32_e64 v0, v0, |v1|          /* older - p */
    v_sub_f32 v1, v29, v26
    v_sub_f32 v2, v30, v27
    v_add_f32_e64 v1, |v1|, |v2|
    v_sub_f32 v2, v31, v28
    v_add_f32_e64 v1, v1, |v2|          /* older - free of the box */
    v_min_f32 v0, v0, v1
    v_cmp_gt_f32 vcc, 0x3dcccccd, v0
    s_and_b64 vcc, vcc, s[92:93]
    v_cndmask_b32 v29, v16, v29, vcc
    v_cndmask_b32 v30, v17, v30, vcc
    v_cndmask_b32 v31, v18, v31, vcc
    v_cndmask_b32_e64 v26, v29, v26, s[98:99]
    v_cndmask_b32_e64 v27, v30, v27, s[98:99]
    v_cndmask_b32_e64 v28, v31, v28, s[98:99]
    v_cndmask_b32_e64 v20, v20, v26, s[62:63]
    v_cndmask_b32_e64 v21, v21, v27, s[62:63]
    v_cndmask_b32_e64 v22, v22, v28, s[62:63]
    v_cndmask_b32_e64 v23, v23, v16, s[62:63] /* what stands at the source proves nothing either */
    v_cndmask_b32_e64 v24, v24, v17, s[62:63]
    v_cndmask_b32_e64 v25, v25, v18, s[62:63]
    s_branch .Lbox_off_done

.Lbox_ev:                               /* s[96:97]: moving explains p, unless p is bright and its old colour is not
                                         * simply p under the box: 0.86 g - 0.048 (green, PQ, 0.45 .. 0.75) */
    v_add_f32 v26, v14, v17
    v_fmac_f32_e32 v26, 0xbf5c1ac9, v17
    v_add_f32 v26, 0x3d42e55d, v26
    v_cmp_lt_f32_e64 s[98:99], 0x3d4ccccd, |v26| /* 0.05 */
    v_cmp_lt_f32 vcc, 0x3ee66666, v17   /* 0.45 */
    s_and_b64 s[98:99], s[98:99], vcc
    v_mov_b32 v27, 0x3e99999a           /* 0.3: not explained at all, also when a letter of the subtitle happened to be there */
    v_cndmask_b32_e64 v26, 0, v27, s[98:99]
    v_cndmask_b32_e64 v0, v0, v26, s[96:97]
    v_mul_f32 v26, -1.0, v26
    v_cndmask_b32_e64 v14, v14, v26, s[96:97]
    v_cndmask_b32_e64 v1, v1, 0, s[62:63]
    s_branch .Lbox_ev_done

.Lbox_cf:                               /* v26, v27: a place in the older image. s[62:63]: under its box, so it explains nothing */
    s_mul_i32 s85, s2, 96
    s_sub_u32 s85, 1982, s85
    v_subrev_nc_u32 v9, s85, v27
    s_sub_u32 s85, 1985, s85
    v_cmp_ge_u32_e64 s[62:63], s85, v9
    s_and_b32 s85, s61, 0xfff
    v_subrev_nc_u32 v9, s85, v26
    s_bfe_u32 s2, s61, 0xc000c
    s_sub_u32 s85, s2, s85
    v_cmp_ge_u32 vcc, s85, v9
    s_and_b64 s[62:63], s[62:63], vcc
    v_cvt_f32_u32 v9, v13
    s_branch .Lbox_cf_done

.Lcovered:                              /* s[98:99]: p neither bright nor dark, and very different from its old place, which is one of the two. If that place
                                         * looks the same in N, a letter or an icon stood on it and stands there still: it says nothing about p */
    s_cmp_lt_u32 s105, 1.0              /* a generated image is made of pieces of N: the same there means nothing */
    s_cbranch_scc1 .Lcovered_done
    v_cmp_lt_f32 vcc, 0.5, v17          /* a letter in this very block: its soft edges look like that too */
    s_cbranch_vccnz .Lcovered_done
    v_fma_f32 v26, v6, s77, v4
    v_fma_f32 v27, v7, s77, v5
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    image_load v28, v[26:27], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_f32 v29, v14, v17
    s_waitcnt vmcnt(0)
    v_sub_f32 v28, v28, v29
    v_cmp_gt_f32_e64 vcc, 0x3b449ba6, |v28| /* 0.003: exactly */
    s_and_b64 s[98:99], vcc, s[98:99]
    s_cmp_eq_u32 s105, 1.0
    s_cselect_b32 s85, 0, 0x3c449ba6    /* 0.012; against a first fill: what that one kept as in N stays here too */
    v_cmp_le_f32 vcc, s85, v15
    s_and_b64 vcc, vcc, s[98:99]
    v_cndmask_b32 v0, v0, 0, vcc
    s_branch .Lcovered_done

.Lpost:
    /* Native PS5 Oberon (gfx1013) Post-Processing Pass (0.000 ms early-out when OFF):
     *   - RCAS / CAS Contrast Adaptive Sharpening (bits[15:8]: 0..100)
     *   - Depth-Based GPU Effects (bits[17:16]: 1 = Foreground-Only RCAS, 2 = Depth Bokeh DoF)
     *   - DoF Focus Plane (bits[31:24]: 0..100, reversed-Z R32_FLOAT) */
    s_bfe_u32 s97, s71, 0x80008           /* s97 = rcas_sharp (0..100) */
    s_bfe_u32 s85, s71, 0x20010            /* s85 = depth_fx (0=off, 1=fg_rcas, 2=dof) */
    s_or_b32   s96, s97, s85
    s_cbranch_scc0 .Lstore_final
    s_load_dwordx8 s[12:19], s[0:1], 0xe0 glc dlc /* T# depth, used only if depth_ok */
    s_load_dwordx2 s[60:61], s[0:1], 0xa0 glc dlc
    s_mov_b32 s96, 0x3e800000           /* 0.25f */
    s_waitcnt lgkmcnt(0)
    /* Fetch exact center reversed-Z depth(p) into v15 only if depth_fx != 0 && depth_ok != 0 */
    v_mov_b32 v15, 1.0
    v_cvt_f32_u32 v4, v2                /* px */
    v_cvt_f32_u32 v5, v3                /* py */
    v_cvt_f32_u32 v6, s52               /* vel_w */
    v_cvt_f32_u32 v7, s53               /* vel_h */
    v_mul_f32 v8, s60, v6               /* vel_w / out_w */
    v_mul_f32 v9, s61, v7               /* vel_h / out_h */
    v_mul_f32 v10, v4, v8
    v_mul_f32 v11, v5, v9
    v_cvt_u32_f32 v10, v10              /* vx */
    v_cvt_u32_f32 v11, v11              /* vy */
    s_cmp_eq_u32 s85, 0
    s_cbranch_scc1 .Lpp_rcas
    s_cmp_eq_u32 s69, 0
    s_cbranch_scc1 .Lpp_rcas
    image_load v15, v[10:11], s[12:19] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)

.Lpp_rcas:
    s_cmp_eq_u32 s97, 0
    s_cbranch_scc1 .Lpp_dof

    /* sharp_w = rcas_sharp * 0.0020f (max 0.20 => 1 + 4*w >= 0.20 > 0, zero ringing) */
    v_cvt_f32_u32 v14, s97
    v_mul_f32 v14, 0x3b03126f, v14
    v_cndmask_b32_e64 v14, v14, 0, s[90:91] /* no RCAS where the colour comes from N-1 */

    /* Clarity follows the motion like in fg_blend.s, where the displacement is half a frame: brought to the same scale so that
     * this image is as sharp as its neighbours. */
    v_sub_nc_u32 v12, v0, v2
    v_sub_nc_u32 v13, v2, v0
    v_min_u32 v12, v12, v13             /* |sx - px| */
    v_sub_nc_u32 v4, v1, v3
    v_sub_nc_u32 v5, v3, v1
    v_min_u32 v4, v4, v5                /* |sy - py| */
    v_add_nc_u32 v12, v12, v4           /* disp = |sx - px| + |sy - py| */
    v_cvt_f32_u32 v12, v12
    v_mul_f32 v12, 0.5, v12
    v_mul_f32 v12, s100, v12
    v_sub_f32 v12, 0x41c00000, v12             /* 24.0 - disp */
    v_mul_f32 v12, 0x3d4ccccd, v12
    v_max_f32 v12, 0x3e4ccccd, v12
    v_min_f32 v12, 1.0, v12
    v_mul_f32 v14, v14, v12

    /* Depth Mode 1 (Foreground-Only RCAS): ramp mask 0..1 across reversed-Z 0.004..0.0165 */
    s_cmp_eq_u32 s85, 1
    s_cbranch_scc0 .Lpp_rcas_sample
    v_subrev_f32 v13, 0x3b83126f, v15          /* depth - 0.004 */
    v_mul_f32_e64 v13, 0x42a00000, v13 clamp
    v_mul_f32 v14, v14, v13

.Lpp_rcas_sample:
    /* 4 cardinal neighbor taps around warped source (v0, v1) from T# curr (zero motion artifacts!) */
    v_add_nc_u32 v4, -1, v0
    v_max_i32 v4, 0, v4                 /* x_l = max(sx - 1, 0) */
    v_mov_b32 v5, v1
    image_load v[20:22], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* left  */
    v_add_nc_u32 v4, 1, v0
    v_min_u32 v4, s55, v4               /* x_r = min(sx + 1, max_x) */
    image_load v[23:25], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* right */
    v_mov_b32 v4, v0
    v_add_nc_u32 v5, -1, v1
    v_max_i32 v5, 0, v5                 /* y_u = max(sy - 1, 0) */
    image_load v[26:28], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* up    */
    v_add_nc_u32 v5, 1, v1
    v_min_u32 v5, s56, v5               /* y_d = min(sy + 1, max_y) */
    image_load v[29:31], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* down  */
    s_waitcnt vmcnt(0)

    /* AMD FidelityFX RCAS fast luma L = 0.5*g + 0.25*(r+b) */
    v_add_f32 v4, v16, v18              /* all five times 4: scaling by a power of two is exact */
    v_fmac_f32_e32 v4, 2.0, v17          /* 4 l_e */
    v_add_f32 v5, v20, v22
    v_fmac_f32_e32 v5, 2.0, v21          /* 4 l_l */
    v_add_f32 v6, v23, v25
    v_fmac_f32_e32 v6, 2.0, v24          /* 4 l_r */
    v_add_f32 v7, v26, v28
    v_fmac_f32_e32 v7, 2.0, v27          /* 4 l_u */
    v_add_f32 v8, v29, v31
    v_fmac_f32_e32 v8, 2.0, v30          /* 4 l_d */

    /* Contrast-adaptive min/max luma & sqrt(amp) weight */
    v_min_f32 v9, v5, v6
    v_min_f32 v10, v7, v8
    v_min_f32 v9, v9, v10
    v_min_f32 v9, v9, v4
    v_mul_f32 v9, s96, v9               /* mn */
    v_max_f32 v10, v5, v6
    v_max_f32 v11, v7, v8
    v_max_f32 v10, v10, v11
    v_max_f32 v10, v10, v4
    v_mul_f32 v10, s96, v10             /* mx */

    /* RIS-style dual-taper contrast gate (v2.4.0): suppress flat/grain noise (c < 0.025)
     * and taper extreme silhouette edges (c > 0.25..0.65) to eliminate bright halos. */
    v_sub_f32 v12, v10, v9              /* c = mx - mn */
    v_subrev_f32 v13, 0x3ccccccd, v12          /* c - 0.025 */
    v_mul_f32_e64 v13, 0x41a00000, v13 clamp             /* gate_lo */
    v_mul_f32 v14, v14, v13
    v_sub_f32 v13, 0x3f266666, v12             /* 0.65 - c */
    v_mul_f32 v13, 0x40200000, v13
    v_max_f32 v13, s96, v13
    v_min_f32 v13, 1.0, v13             /* gate_hi */
    v_mul_f32 v14, v14, v13

    v_sub_f32 v11, 1.0, v10             /* 1.0 - mx */
    v_min_f32 v11, v9, v11              /* min(mn, 1 - mx) */
    v_max_f32 v10, 0x3b83126f, v10
    v_rcp_f32 v10, v10
    v_mul_f32_e64 v11, v11, v10 clamp
    v_sqrt_f32 v11, v11                 /* sqrt(amp) */
    v_mul_f32 v14, v14, v11
                                        /* w = -v14 = -sharp_w * sqrt(amp) in [-0.20, 0.0] */

    /* Sum 4 neighbors into v[20:22] and normalize (e + w*sum) / (1 + 4*w) */
    v_add_f32 v20, v20, v23
    v_add_f32 v21, v21, v24
    v_add_f32 v22, v22, v25
    v_add_f32 v26, v26, v29
    v_add_f32 v27, v27, v30
    v_add_f32 v28, v28, v31
    v_add_f32 v20, v20, v26
    v_add_f32 v21, v21, v27
    v_add_f32 v22, v22, v28

    v_fma_f32 v12, -4.0, v14, 1.0       /* 1.0 + 4.0 * w */
    v_rcp_f32 v12, v12                  /* inv_norm */
    v_fma_f32 v16, -v14, v20, v16
    v_fma_f32 v17, -v14, v21, v17
    v_fma_f32 v18, -v14, v22, v18
    v_mul_f32_e64 v16, v16, v12 clamp
    v_mul_f32_e64 v17, v17, v12 clamp
    v_mul_f32_e64 v18, v18, v12 clamp

.Lpp_dof:
    /* Depth Mode 2: Cinematic Photo-Mode Background Bokeh / DoF (reversed-Z) */
    s_cmp_eq_u32 s85, 2
    s_cbranch_scc0 .Lstore_final
    s_cmp_eq_u32 s69, 0
    s_cbranch_scc1 .Lstore_final

    /* focus_z = 0.004 + 0.0006 * dof_focus (0..100 -> 0.004..0.064) */
    s_lshr_b32 s2, s71, 24
    v_cvt_f32_u32 v14, s2
    v_mul_f32 v14, 0x3a1d4952, v14
    v_add_f32 v14, 0x3b83126f, v14             /* v14 = focus_z */

    /* coc = clamp((focus_z - depth) / focus_z, 0.0, 1.0) */
    v_sub_f32 v13, v14, v15
    v_rcp_f32 v14, v14
    v_mul_f32_e64 v13, v13, v14 clamp

    /* Skip bokeh texture fetches if entire Wave64 is in focus (coc <= 0.02) */
    v_cmp_lt_f32 vcc, 0x3ca3d70a, v13
    s_cbranch_vccz .Lstore_final

    /* Bokeh radius r = u32(1.0 + 4.0 * coc) in [1..5] px; 4 diagonal taps around warped (v0, v1) */
    v_fma_f32 v12, 4.0, v13, 1.0
    v_cvt_u32_f32 v14, v12
    v_sub_nc_u32 v4, v0, v14
    v_max_i32 v4, 0, v4                 /* x_l = max(sx - r, 0) */
    v_sub_nc_u32 v5, v1, v14
    v_max_i32 v5, 0, v5                 /* y_u = max(sy - r, 0) */
    v_mov_b32 v6, v5
    image_load v[20:22], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v5, v1, v14
    v_min_u32 v5, s56, v5               /* y_d = min(sy + r, max_y) */
    image_load v[26:28], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, v0, v14
    v_min_u32 v4, s55, v4               /* x_r = min(sx + r, max_x) */
    image_load v[29:31], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v5, v6
    image_load v[23:25], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)

    v_add_f32 v20, v20, v23
    v_add_f32 v21, v21, v24
    v_add_f32 v22, v22, v25
    v_add_f32 v26, v26, v29
    v_add_f32 v27, v27, v30
    v_add_f32 v28, v28, v31
    v_add_f32 v20, v20, v26
    v_add_f32 v21, v21, v27
    v_add_f32 v22, v22, v28
    v_mul_f32 v20, s96, v20
    v_mul_f32 v21, s96, v21
    v_mul_f32 v22, s96, v22

    /* Blend out = lerp(out, avg4, coc * 0.85f) */
    v_mul_f32 v13, 0x3f59999a, v13
    v_sub_f32 v20, v20, v16
    v_sub_f32 v21, v21, v17
    v_sub_f32 v22, v22, v18
    v_fmac_f32_e32 v16, v13, v20
    v_fmac_f32_e32 v17, v13, v21
    v_fmac_f32_e32 v18, v13, v22

.Lstore_final:
    s_waitcnt lgkmcnt(0)                /* T# out */
    image_store v[16:19], v[2:3], s[20:27] dmask:0xf dim:SQ_RSRC_IMG_2D glc slc
    s_endpgm
