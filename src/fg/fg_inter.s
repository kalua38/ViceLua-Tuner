/* RELEASED: 1 */
/* VGPRS: 32. Two shaders in one: the one before (fg_blend.s, frames without copies of N-1) and .Lnew */
/* Native PS5 Oberon (gfx1013) Compute Shader: Forward MCFG (N+0.5) + Disocclusion & HUD Guard.
 * Warps ONLY the latest real frame (curr) forward by +0.5*MV so there is zero double-image
 * ghosting and strictly monotonic forward motion (N -> N+0.5 -> N+1).
 * Resolution-independent (supports 3840x2160, 2560x1440, 1920x1080 swapchains).
 *
 * Dispatch: Wave64, 8x8 threads/group, (out_w/8)x(out_h/8) groups.
 *   s[0:1] = desc_table_va:
 *     +0x00: T# curr (out_w x out_h R10G10B10A2_UNORM)
 *     +0x20: T# prev (out_w x out_h R10G10B10A2_UNORM)
 *     +0x40: T# out  (out_w x out_h R10G10B10A2_UNORM, buf[2])
 *     +0x60: T# vel  (vel_w x vel_h RG16F)
 *     +0x80: u32 vel_w, vel_h, vel_ok, max_x (out_w - 1)
 *     +0x90: u32 max_y (out_h - 1), hud_top_y, hud_mm_x, hud_mm_y
 *     +0xa0: f32 inv_out_w, inv_out_h, half_out_w, half_out_h
 *     +0xb0: u32 hud_br_x, hud_br_y, ret_x0, ret_y0
 *     +0xcc: flags. Bit 22: the copies of frame N-1 below are valid. Without it (or in Low-Latency, or over the
 *            real frame) everything runs exactly as before and nothing past 0xff is read. With it, see .Lnew:
 *     +0x94: f32 RHO = |motion N-2 -> N-1| / |motion N-1 -> N| of the whole frame, written by fg_rho.s;
 *            0 = unknown. Never a made-up 1.0: with uneven frame times that is worse than 0. 4.0 = the copies of N-1
 *            are not those of the frame before: everything as before. Sign bit = the light stands still on the screen
 *            over the road that runs out below
 *     +0xc0, +0xc8: f32 motion of the sky (vector texels, N to N-1) where a block sees nothing, from fg_rho.s; 0 = none
 *     +0xdc: f32 t, the moment to show, 0.05 to 0.95 (0 = N-1, 1 = N). 0 = by bits 0-1 of the flags as always. Bits 0-1 = 2
 *            (a fill) never take it. Also without bit 22
 *     What fg_rho.s puts over numbers of the CPU, which writes them again before every pass (only .Lnew reads it so):
 *     +0x98, +0x9c: what is drawn at the bottom left, y0 << 16 | x0, h - 1 << 16 | w - 1; without fg_rho.s hud_mm_x, hud_mm_y
 *            After a cut: the whole screen, which shows N as it is
 *     +0xb8, +0xbc: the reticle, written the same way; 0x70007000 twice = none
 *     +0xc8, lowest bit: there is a box of subtitles. Then +0xa8, +0xac = its place in N, +0xb0, +0xb4 = in N-1, written the
 *            same way; bit 31 of the first = seen only in the other picture
 *     +0x60, +0xe0: T# of the copies of vectors and depth of frame N
 *     +0xc4: depth_ok in bit 0. Bit 1, from the small pass: there are masks of the game's own interface, one bit per pixel (fg_inter_pre.s).
 *            Then +0x160 = address of that of N, +0x168 = of N-1, and .Lnew guesses nothing about letters, icons, map and reticle:
 *            Bit 4: there are hints too, how far the pieces of the interface moved since N-1 (fg_inter_pre.s). Then a piece that moved is not
 *            shown where N has it but on its way: .Li_at_p takes it away there, .Li_over draws it, pixel by pixel from N, over the finished world
 *            what the mask of N covers at p is N's pixel, and a sample whose four texels touch the interface of their own frame is none
 *     +0x88: bits 2, 3, from the small pass: the light of the whole frame, for .Ln_vote. Bit 6: the sampler was seen to do right, for .Lm_tap
 *            Bit 5: +0x140 = eight numbers of the frame, see .Ln_frame
 *     +0x100: T# velN1 (RG16F), +0x120: T# depthN1 (R16F): the copies of frame N-1, same size and format
 *   s2     = workgroup_id_x
 *   s3     = workgroup_id_y
 *   v0     = local_id_x (0..7)
 *   v1     = local_id_y (0..7)

 *
 * Texture reads go through the L0/L1 caches (no glc/dlc): the ACQUIRE_MEM packet sent before every dispatch
 * (GCR_CNTL 0x53a0) invalidates them, and none of the inputs is written while it runs. Descriptor and
 * constant loads (s_load) keep glc dlc: they are few, and must never see a stale table. */
.text
.globl fg_blend_main
.p2align 8
fg_blend_main:
    /* The table in as few reads as possible, 64 bytes each: they all go past the caches, one time per block */
    s_load_dwordx16 s[4:19],  s[0:1], 0x00 glc dlc /* T# curr, T# prev */
    s_load_dwordx8 s[28:35],  s[0:1], 0x60 glc dlc /* T# vel */
    s_load_dwordx16 s[48:63], s[0:1], 0x80 glc dlc /* s[52:55] = +0x90, s[56:63] = +0xa0 */
    s_load_dwordx16 s[64:79], s[0:1], 0xc0 glc dlc
    s_load_dwordx16 s[88:103], s[0:1], 0x140 glc dlc /* only for .Lnew: s[96:99] = +0x160, the masks */
    s_waitcnt lgkmcnt(0)
    s_mov_b64 s[36:37], s[48:49]        /* +0x80 */
    s_mov_b64 s[38:39], s[50:51]
    s_mov_b64 s[44:45], s[64:65]        /* +0xc0 */
    s_mov_b64 s[46:47], s[66:67]
    s_mov_b32 s64, s71                  /* +0xdc: free phase t, see .Lbidi_path and .Lnew. 0 = by the flags */
    s_mov_b64 s[20:21], s[72:73]        /* +0xe0: T# depth first: T# out takes its place when depth is done */
    s_mov_b64 s[22:23], s[74:75]
    s_mov_b64 s[24:25], s[76:77]
    s_mov_b64 s[26:27], s[78:79]
    /* THE ORDER. The GPU hands out the groups row by row, 480 blocks to a row, and by the time the next row asks for the same vectors and depth (the 64
     * probes of .Lnew reach 64 texels) they are no longer in the caches. So the groups take the blocks of a 3840x2160 picture in upright strips
     * of 16 instead: every block once, the same work in each, 128 pixels wide. Other sizes row by row, as they come */
    s_cmpk_eq_u32 s39, 0xeff
    s_cbranch_scc0 .Lin_rows
    s_cmpk_eq_u32 s52, 0x86f
    s_cbranch_scc0 .Lin_rows
.Lin_strips:
    s_mul_i32 s3, s3, 480
    s_add_u32 s3, s3, s2                /* number of the group, 0..129599 */
    s_mul_hi_u32 s2, s3, 0xf2b9e      /* / 4320, blocks of a strip: which strip */
    s_mul_i32 s40, s2, 4320
    s_sub_u32 s3, s3, s40               /* number in the strip */
    s_and_b32 s40, s3, 15
    s_lshl_b32 s2, s2, 4
    s_add_u32 s2, s2, s40
    s_lshr_b32 s3, s3, 4
.Lin_rows:
    /* Output pixel coordinates: v2 = px (0..max_x), v3 = py (0..max_y) */
    s_lshl_b32 s2, s2, 3
    s_lshl_b32 s3, s3, 3
    v_add_nc_u32 v2, s2, v0
    v_add_nc_u32 v3, s3, v1
    v_cvt_f32_u32 v4, v2
    v_cvt_f32_u32 v5, v3
    s_mov_b32 s42, s45                  /* depth_ok; s44, s46 = ATW right-stick nudge (atw_dx, atw_dy) */
    s_mov_b32 s41, s47                  /* mode flags: never modified, the post pass reads them too */
    s_bitcmp1_b32 s41, 22               /* copies of the vectors and depth of the previous frame: see .Lnew */
    s_cbranch_scc1 .Lnew
.Lold:

    /* One wait for everything that depends only on the pixel: curr(p), prev(p), the depth cross and the
     * six far depth probes of the coverage test. */
    image_load v[16:19], v[2:3], s[4:11]  dmask:0xf dim:SQ_RSRC_IMG_2D
    s_bitcmp1_b32 s41, 18               /* bit 18 = RCAS/DoF-only pass on real frame (Smooth 2x) */
    s_cbranch_scc1 .Lonly_curr
    s_cmp_eq_u32 s38, 0                 /* velocity T# not yet captured: clean curr(p) */
    s_cbranch_scc1 .Lonly_curr
    image_load v[20:22], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D

    /* Map output (px, py) -> Velocity (vx, vy) = (px * vel_w / out_w, py * vel_h / out_h) */
    v_cvt_f32_u32 v6, s36
    v_cvt_f32_u32 v7, s37
    v_mul_f32 v24, s56, v6              /* vel_w / out_w (reused for q) */
    v_mul_f32 v25, s57, v7              /* vel_h / out_h (reused for q) */
    v_mul_f32 v10, v4, v24
    v_mul_f32 v11, v5, v25
    v_cvt_u32_f32 v10, v10
    v_cvt_u32_f32 v11, v11
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lno_depth

    /* Depth-aware 5-tap foreground MV dilation (+/-1 texel, reversed-Z). Outside the image a load reads 0,
     * which never wins, so the coordinates need no clamp. */
    image_load v15, v[10:11], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* exact center depth(p) */
    v_add_nc_u32 v0, -1, v10
    v_mov_b32 v1, v11
    image_load v12, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* left */
    v_add_nc_u32 v0, 1, v10
    image_load v13, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* right */
    v_mov_b32 v0, v10
    v_add_nc_u32 v1, -1, v11
    image_load v14, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* up */
    v_add_nc_u32 v1, 1, v11
    image_load v26, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* down */
    s_and_b32 s40, s41, 0x380003        /* Low-Latency has no coverage test */
    s_cbranch_scc0 .Lcross
    v_add_nc_u32 v1, 16, v11
    image_load v27, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* (0, 16) */
    v_add_nc_u32 v1, -16, v11
    image_load v28, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* (0, -16) */
    v_add_nc_u32 v0, 8, v10
    v_mov_b32 v1, v11
    image_load v29, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* (8, 0) */
    v_add_nc_u32 v0, -8, v10
    image_load v23, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* (-8, 0) */
    v_add_nc_u32 v0, 24, v10
    image_load v30, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* (24, 0) */
    v_subrev_nc_u32 v0, 24, v10
    image_load v31, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* (-24, 0) */
.Lcross:
    s_waitcnt vmcnt(0)
    /* (v0, v1) = offset of the nearest of the cross, first one wins a tie */
    v_cmp_gt_f32 vcc, v12, v15
    v_cndmask_b32_e64 v0, 0, -1, vcc
    v_max_f32 v12, v12, v15
    v_cmp_ge_f32 vcc, v12, v13
    v_cndmask_b32 v0, 1, v0, vcc
    v_max_f32 v12, v12, v13
    v_cmp_ge_f32 vcc, v12, v14
    v_cndmask_b32 v0, 0, v0, vcc
    v_cndmask_b32_e64 v1, -1, 0, vcc
    v_max_f32 v12, v12, v14
    v_cmp_ge_f32 vcc, v12, v26
    v_cndmask_b32 v0, 0, v0, vcc
    v_cndmask_b32 v1, 1, v1, vcc
    v_add_nc_u32 v0, v0, v10
    v_add_nc_u32 v1, v1, v11
    image_load v[8:9], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_cmp_eq_u32 s40, 0
    s_cbranch_scc1 .Lvel_wait
    /* While the vector arrives: v29 = nearest of the six probes, (v0, v1) = its texel. Same order as they
     * are tried: (8,0) (-8,0) (0,16) (0,-16) (24,0) (-24,0), first one wins a tie. */
    v_cmp_ge_f32 vcc, v29, v23
    v_cndmask_b32_e64 v0, -8, 8, vcc
    v_max_f32 v29, v29, v23
    v_cmp_ge_f32 vcc, v29, v27
    v_cndmask_b32 v0, 0, v0, vcc
    v_cndmask_b32_e64 v1, 16, 0, vcc
    v_max_f32 v29, v29, v27
    v_cmp_ge_f32 vcc, v29, v28
    v_cndmask_b32 v0, 0, v0, vcc
    v_cndmask_b32 v1, -16, v1, vcc
    v_max_f32 v29, v29, v28
    v_cmp_ge_f32 vcc, v29, v30
    v_cndmask_b32 v0, 24, v0, vcc
    v_cndmask_b32 v1, 0, v1, vcc
    v_max_f32 v29, v29, v30
    v_cmp_ge_f32 vcc, v29, v31
    v_cndmask_b32 v0, 0xffffffe8, v0, vcc
    v_cndmask_b32 v1, 0, v1, vcc
    v_max_f32 v29, v29, v31
    v_add_nc_u32 v0, v0, v10
    v_add_nc_u32 v1, v1, v11
.Lvel_wait:
    /* Static pixel / HUD check: v30 = diff_p = |curr.r-prev.r| + |curr.g-prev.g| + |curr.b-prev.b| */
    v_sub_f32 v26, v20, v16
    v_sub_f32 v27, v21, v17
    v_sub_f32 v28, v22, v18
    v_add_f32_e64 v30, |v26|, |v27|
    v_add_f32_e64 v30, v30, |v28|
    /* Convert internal-res pixel MV (RG16F) to half-frame output pixel offset:
     * dx = mvx * (half_out_w / vel_w), dy = mvy * (half_out_h / vel_h) */
    v_rcp_f32 v6, v6
    v_rcp_f32 v7, v7
    v_mul_f32 v6, s58, v6
    v_mul_f32 v7, s59, v7
    s_waitcnt vmcnt(0)

    /* Enhanced MOTION: compare screen-space RGB strokes across frames.
     * Sample two pixels away along each axis inside the same 8x8 tile.
     * XOR keeps both taps in bounds for every supported resolution.
     * A stable edge marks only this pixel static, never its whole box. */
    s_bitcmp1_b32 s41, 20
    s_cbranch_scc0 .Lstroke_done
    s_mov_b32 s54, 0                   /* replace minimap box with stroke test */
    s_lshr_b32 s40, s52, 2
    v_cmp_gt_u32 vcc, s40, v3
    s_sub_u32 s43, s55, s40
    s_lshr_b32 s43, s43, 2
    s_sub_u32 s43, s55, s43           /* start near 62.5% for expanded map */
    v_cmp_lt_u32_e64 s[48:49], s43, v3
    s_or_b64 vcc, vcc, s[48:49]
    s_cbranch_vccz .Lstroke_done
    v_xor_b32 v10, 2, v2
    v_mov_b32 v11, v3
    s_mov_b32 s40, 2
.Lstroke_axis:
    image_load v[12:14], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[26:28], v[10:11], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v12, v16, v12
    v_sub_f32 v13, v17, v13
    v_sub_f32 v14, v18, v14
    v_sub_f32 v26, v20, v26
    v_sub_f32 v27, v21, v27
    v_sub_f32 v28, v22, v28
    v_max3_f32 v23, |v12|, |v13|, |v14|
    v_max3_f32 v31, |v26|, |v27|, |v28|
    v_min_f32 v23, v23, v31
    v_sub_f32 v12, v12, v26
    v_sub_f32 v13, v13, v27
    v_sub_f32 v14, v14, v28
    v_max3_f32 v12, |v12|, |v13|, |v14|
    v_cmp_lt_f32 vcc, 0x3d3851ec, v23   /* contrast > 0.045 */
    v_mul_f32 v23, 0x3eb33333, v23
    v_cmp_gt_f32_e64 s[48:49], v23, v12 /* edge change < 35% */
    s_and_b64 vcc, vcc, s[48:49]
    v_cndmask_b32 v30, v30, 0, vcc
    v_mov_b32 v10, v2
    v_xor_b32 v11, 2, v3
    s_lshr_b32 s40, s40, 1              /* twice: 2 -> 1 -> 0 */
    s_cbranch_scc1 .Lstroke_axis
.Lstroke_done:
    /* Diag: record raw (mvx, mvy) at (1600, 1000) to desc_va+0xd0 */
    v_cmp_eq_u32_e64 s[58:59], 1600, v2
    v_cmp_eq_u32 vcc, 1000, v3
    s_and_b64 s[58:59], s[58:59], vcc   /* reused by the second probe */
    s_and_saveexec_b64 s[48:49], s[58:59]
    s_cbranch_execz .Lskip_dbg1
    v_mov_b32 v12, 0
    global_store_dwordx2 v12, v[8:9], s[0:1] offset:0xd0
    s_waitcnt_vscnt null, 0             /* retire store before restoring EXEC (gfx1013 VMEM->SALU hazard) */
.Lskip_dbg1:
    s_mov_b64 exec, s[48:49]

    v_mul_f32 v8, v8, v6
    v_mul_f32 v9, v9, v7

    /* Reject RAGE -10000 sentinels & single-component NaN (> 1200 px); full-stick 4K pans exceed 400 px half-frame */
    s_mov_b32 s40, 0x44960000           /* 1200.0 px max valid pan displacement */
    v_mov_b32 v14, 0
    v_cmp_nge_f32_e64 vcc, s40, |v8|    /* true if |dx| > 1200.0 or NaN */
    v_cmp_nge_f32_e64 s[48:49], s40, |v9| /* true if |dy| > 1200.0 or NaN */
    s_or_b64 vcc, vcc, s[48:49]         /* reject if either axis > 1200.0 or NaN */
    v_cndmask_b32 v8, v8, v14, vcc
    v_cndmask_b32 v9, v9, v14, vcc

    /* ATW @ 120 Hz: add delta right-stick nudge (s44, s46) ONLY on background pixels
     * (depth_ok != 0 && reversed-Z depth(p) < 0.022 -> locks character/hair/foreground at all camera distances). */
    s_cmp_eq_u32 s42, 0
    s_mov_b32 s40, 0x3cb43958           /* 0.022: reversed-Z background cutoff (z > ~6.8 m) and HUD strips */
    s_cbranch_scc1 .Lno_atw
    v_cmp_gt_f32_e64 s[48:49], s40, v15 /* true if depth(p) < 0.022 (background) */
    s_andn2_b64 vcc, s[48:49], vcc      /* skip sentinel lanes */
    v_add_f32 v10, s44, v8
    v_add_f32 v11, s46, v9
    v_cndmask_b32 v8, v8, v10, vcc
    v_cndmask_b32 v9, v9, v11, vcc
.Lno_atw:

    /* Lock static HUD/UI pixels (0.006 globally so slow camera pans & dark asphalt stay 100%
     * smooth (#96), and 0.022 in the top 12.5% prompt strip + bright bottom 12.5% subtitle text)
     * plus minimap corner & center reticle. Repurpose dead hud_top_y (s53) for bot_y = max_y - top_y. */
    s_mov_b32 s45, 0x3bc49ba6           /* 0.006 global static threshold; in Smooth a flag: not 0 */
    v_mov_b32 v10, v8                   /* raw motion, for the coverage test in Smooth */
    v_mov_b32 v11, v9
    s_lshr_b32 s43, s52, 3              /* top_y = max_y >> 3 (top 12.5% prompt/wanted strip) */
    s_sub_u32  s53, s52, s43            /* bot_y = max_y - top_y (bottom 12.5% subtitle strip) */
    v_cmp_lt_u32_e64 s[60:61], s53, v3  /* py > bot_y */
    v_cmp_lt_f32 vcc, 0.5, v17          /* curr(p).g > 0.5 (bright text/UI; never dark asphalt) */
    s_and_b64 s[60:61], s[60:61], vcc
    v_cmp_gt_u32 vcc, s43, v3           /* py < top_y (top 12.5%) */
    s_or_b64 s[60:61], s[60:61], vcc
    v_cmp_gt_f32 vcc, s40, v30          /* diff_p < 0.022 */
    s_and_b64 s[60:61], s[60:61], vcc
    v_cmp_gt_u32_e64 s[46:47], s54, v2  /* px < hud_mm_x */
    v_cmp_lt_u32 vcc, s55, v3           /* py > hud_mm_y */
    s_and_b64 vcc, vcc, s[46:47]
    s_or_b64 s[60:61], s[60:61], vcc
    v_subrev_nc_u32 v12, s62, v2
    v_subrev_nc_u32 v13, s63, v3
    v_max_u32 v12, v12, v13
    v_cmp_gt_u32 vcc, 48, v12
    s_or_b64 s[60:61], s[60:61], vcc    /* HUD zones only */
    v_cmp_gt_f32 vcc, s45, v30
    s_or_b64 vcc, vcc, s[60:61]
    v_cndmask_b32 v8, v8, v14, vcc
    v_cndmask_b32 v9, v9, v14, vcc

    /* Mode selector at desc_va+0xcc: bits[1:0] = 0 (Low-Latency), 1 (Smooth 2x t=0.5),
     * 2 (Smooth 3x t=0.333), 3 (Smooth 3x t=0.667); bits[15:8]=RCAS, [17:16]=depth_fx, [31:24]=dof_focus. */
    /* Preserve MOTION, Enhanced HUD and PQ bits only for the midpoint pass. */
    s_and_b32 s2, s41, 0x380003
    s_cbranch_scc1 .Lbidi_path
    v_mov_b32 v0, v2                    /* source for RCAS/DoF (updated if warped) */
    v_mov_b32 v1, v3

    /* Forward-extrapolated sub-pixel coord qf = clamp(p + d, 0, [max_x, max_y]),
     * split into integer base (x0, y0) in (v10, v11) and bilinear frac (fx, fy) in (v4, v5) */
    v_add_f32 v10, v4, v8
    v_add_f32 v11, v5, v9
    v_max_f32 v10, 0.0, v10
    v_max_f32 v11, 0.0, v11
    v_cvt_f32_u32 v12, s39
    v_cvt_f32_u32 v13, s52
    v_min_f32 v10, v12, v10
    v_min_f32 v11, v13, v11
    v_floor_f32 v12, v10
    v_floor_f32 v13, v11
    v_sub_f32 v4, v10, v12              /* fx in [0, 1) */
    v_sub_f32 v5, v11, v13              /* fy in [0, 1) */
    v_cvt_u32_f32 v10, v12              /* x0 */
    v_cvt_u32_f32 v11, v13              /* y0 */

    /* Map q -> Velocity texel coord (v12, v13) and fetch vel(q), curr(q), prev(q) */
    v_mul_f32 v12, v12, v24             /* v12, v13 = float(x0, y0) already */
    v_mul_f32 v13, v13, v25
    v_cvt_u32_f32 v12, v12
    v_cvt_u32_f32 v13, v13

    image_load v[28:29], v[12:13], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D /* vel(q) */
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lno_depth_q
    image_load v31, v[12:13], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* depth(q) */
.Lno_depth_q:
    image_load v[20:23], v[10:11], s[4:11]  dmask:0xf dim:SQ_RSRC_IMG_2D /* curr(q) */
    image_load v[12:14], v[10:11], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(q) */
    s_waitcnt vmcnt(0)

    /* Guard A: Velocity consistency |d_q - d_p| <= max(1.5, 0.09 * |d_p|); -10000 sentinels at q rejected */
    v_mul_f32 v28, v28, v6
    v_mul_f32 v29, v29, v7
    v_sub_f32 v28, v28, v8
    v_sub_f32 v29, v29, v9
    v_add_f32_e64 v28, |v28|, |v29|

    /* Guard B: Destination static HUD check |curr(q) - prev(q)| >= 0.008 (blocks HUD smear into sky) */
    v_sub_f32 v24, v20, v12
    v_sub_f32 v25, v21, v13
    v_sub_f32 v26, v22, v14
    v_add_f32_e64 v27, |v24|, |v25|
    v_add_f32_e64 v27, v27, |v26|

    v_add_f32_e64 v26, |v8|, |v9|
    v_mul_f32 v24, 0x3e0f5c29, v26
    v_max_f32 v24, 2.0, v24
    v_cmp_ge_f32_e64 s[46:47], v24, v28 /* max(2.0, 0.14*|d_p|) >= |d_q - d_p| */
    v_cmp_lt_u32_e64 s[48:49], s53, v11 /* qy > bot_y (bottom 12.5%) */
    v_cmp_lt_f32 vcc, 0.5, v21          /* curr(q).g > 0.5 (bright text/UI) */
    s_and_b64 s[48:49], s[48:49], vcc
    v_cmp_gt_u32 vcc, s43, v11          /* qy < top_y */
    s_or_b64 vcc, vcc, s[48:49]
    v_mov_b32 v24, s40
    v_cndmask_b32 v24, 0x3bc49ba6, v24, vcc /* 0.006 global Guard B */
    v_cmp_le_f32 vcc, v24, v27          /* thresh <= diff_q */
    s_and_b64 vcc, vcc, s[46:47]
    v_mov_b32 v14, 0                    /* diag reason: 0=ok, -1=GuardA/B, -2=Depth, -3=HUD, -4=Temp */
    v_cndmask_b32 v14, -1.0, v14, vcc

    /* Depth Disocclusion Guard (reversed-Z): reject warp across character/hair/pole silhouettes
     *   max(d_p, d_q) <= 1.35 * min(d_p, d_q) + 0.0005 */
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out, asynchronously */
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lno_depth_guard
    v_max_f32 v24, v15, v31
    v_min_f32 v25, v15, v31
    v_mul_f32 v25, 0x3f9c28f6, v25
    v_add_f32 v25, 0x399d4952, v25
    v_cmp_ge_f32_e64 s[46:47], v25, v24
    v_mul_f32 v29, 0x3d75c28f, v26
    v_max_f32 v29, 1.0, v29
    v_cmp_ge_f32_e64 s[48:49], v29, v28 /* motion equal within max(1.0, 0.06*|d|): rigid pan */
    s_or_b64 s[46:47], s[46:47], s[48:49]
    s_mov_b64 s[50:51], vcc
    s_and_b64 vcc, vcc, s[46:47]
    s_andn2_b64 s[46:47], s[50:51], vcc
    v_cndmask_b32_e64 v14, v14, -2.0, s[46:47]
.Lno_depth_guard:

    /* FSR 3 Camera-Pan Relaxation with 6 px deadzone (v31 now free after depth guard):
     *   v31 = min(0.12, 0.004 * max(0, |d_p| - 6.0))
     * Zero relaxation on character/hair (|d_p| <= 6 px), clean relaxation on fast camera pans. */
    v_subrev_f32 v31, 0x40c00000, v26   /* 6.0 px deadzone */
    v_max_f32 v31, 0.0, v31
    v_mul_f32 v31, 0x3b83126f, v31
    v_min_f32 v31, 0x3da3d70a, v31

    /* Guard C: Reject q falling inside minimap or center reticle */
    s_mov_b64 s[50:51], vcc
    v_cmp_gt_u32_e64 s[46:47], s54, v10 /* qx < hud_mm_x */
    v_cmp_lt_u32 vcc, s55, v11          /* qy > hud_mm_y */
    s_and_b64 s[46:47], s[46:47], vcc
    v_subrev_nc_u32 v26, s62, v10
    v_subrev_nc_u32 v27, s63, v11
    v_max_u32 v26, v26, v27
    v_cmp_gt_u32 vcc, 48, v26
    s_or_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[46:47], s[46:47], s[50:51]
    s_andn2_b64 vcc, s[50:51], s[46:47]
    v_cndmask_b32_e64 v14, v14, 0xc0400000, s[46:47] /* -3.0f (Guard C HUD) */

    /* Temporal motion validation (PR #56):
     * Pixels rejected above already use curr(p); skip their temporal fetch. */
    s_and_saveexec_b64 s[50:51], vcc
    s_cbranch_execz .Lrestore_exec

    /* d is a half-frame sampling displacement. Check whether curr(p) falls inside the
     * 2x2 bilinear neighborhood [min_prev, max_prev] around prev(p + 2d) (TAA/FSR 3
     * neighborhood clamp). Eliminates false rejections on sharp edges/trees/buildings
     * caused by sub-pixel rounding + TAA jitter during camera pans, while keeping
     * true disocclusions/ghosting 100% rejected. */
    v_cvt_f32_u32 v6, v2
    v_cvt_f32_u32 v7, v3
    v_fmac_f32_e32 v6, 2.0, v8
    v_fmac_f32_e32 v7, 2.0, v9
    v_floor_f32 v6, v6
    v_floor_f32 v7, v7
    v_cvt_i32_f32 v6, v6
    v_cvt_i32_f32 v7, v7
    v_cmp_ge_u32_e64 s[48:49], s39, v6  /* a lane outside the screen is rejected whatever it reads */
    v_cmp_ge_u32 vcc, s52, v7
    s_and_b64 s[48:49], s[48:49], vcc
    image_load v[24:26], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* p00 */
    v_mov_b32 v15, v6
    v_add_nc_u32 v6, 1, v6
    v_min_u32 v6, s39, v6               /* x1 = min(x0 + 1, max_x) */
    image_load v[27:29], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* p10 */
    v_add_nc_u32 v7, 1, v7
    v_min_u32 v7, s52, v7               /* y1 */
    image_load v[12:14], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* p11 */
    v_mov_b32 v6, v15
    image_load v[7:9], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* p01 */
    s_waitcnt vmcnt(0)
    v_min_f32 v6,  v24, v27             /* min_r */
    v_max_f32 v24, v24, v27             /* max_r */
    v_min_f32 v27, v25, v28             /* min_g */
    v_max_f32 v25, v25, v28             /* max_g */
    v_min_f32 v28, v26, v29             /* min_b */
    v_max_f32 v26, v26, v29             /* max_b */
    v_min3_f32 v6,  v6,  v7, v12
    v_min3_f32 v27, v27, v8, v13
    v_min3_f32 v28, v28, v9, v14
    v_max3_f32 v24, v24, v7, v12
    v_max3_f32 v25, v25, v8, v13
    v_max3_f32 v26, v26, v9, v14

    /* Distance of curr(p) outside [min_prev, max_prev] per channel */
    v_max_f32 v6,  v6,  v16
    v_min_f32 v24, v24, v6              /* clamped_r */
    v_max_f32 v27, v27, v17
    v_min_f32 v25, v25, v27             /* clamped_g */
    v_max_f32 v28, v28, v18
    v_min_f32 v26, v26, v28             /* clamped_b */

    v_sub_f32 v24, v24, v16
    v_sub_f32 v25, v25, v17
    v_sub_f32 v26, v26, v18
    v_add_f32_e64 v24, |v24|, |v25|
    v_add_f32_e64 v24, v24, |v26|
    v_mul_f32 v25, 0x3f400000, v30
    v_add_f32 v25, 0x3d8f5c29, v25
    v_add_f32 v25, v31, v25             /* + pan_relax (up to +0.08 on fast pans) */
    v_min_f32 v25, 0x3e3851ec, v25
    v_cmp_ge_f32 vcc, v25, v24
    s_and_b64 vcc, vcc, s[48:49]
    v_cndmask_b32_e64 v14, -4.0, 0, vcc /* -4.0f (Temporal Validation) */

.Lrestore_exec:
    s_and_b64 vcc, vcc, exec
    s_mov_b64 exec, s[50:51]
    v_cndmask_b32 v31, v14, 1.0, vcc

    /* Diag: record (diff_p, conf) at (1600, 1000) to desc_va+0xd8 */
    s_and_saveexec_b64 s[48:49], s[58:59]
    s_cbranch_execz .Lskip_dbg2
    v_mov_b32 v12, 0
    global_store_dwordx2 v12, v[30:31], s[0:1] offset:0xd8
    s_waitcnt_vscnt null, 0             /* retire store before restoring EXEC (gfx1013 VMEM->SALU hazard) */
.Lskip_dbg2:
    s_mov_b64 exec, s[48:49]

    /* Skip 3 extra bilinear taps when no lane in this Wave64 passed guards */
    s_cbranch_vccz .Lstore

    /* Sub-pixel 4-tap bilinear interpolation of curr(qf) using (x0,y0) in (v10,v11),
     * (fx,fy) in (v4,v5), and c00 already loaded in v[20:23] */
    v_cndmask_b32 v0,  v0,  v10, vcc    /* track warped source (x0, y0) for RCAS/DoF */
    v_cndmask_b32 v1,  v1,  v11, vcc
    v_add_nc_u32 v10, 1, v10            /* past the right/bottom edge the weight is 0: no clamp */
    image_load v[24:26], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* c10 */
    v_add_nc_u32 v11, 1, v11
    image_load v[12:14], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* c11 */
    v_add_nc_u32 v10, -1, v10
    image_load v[27:29], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* c01 */
    s_waitcnt vmcnt(0)

    v_sub_f32 v24, v24, v20
    v_sub_f32 v25, v25, v21
    v_sub_f32 v26, v26, v22
    v_fmac_f32_e32 v20, v4, v24         /* top.r */
    v_fmac_f32_e32 v21, v4, v25         /* top.g */
    v_fmac_f32_e32 v22, v4, v26         /* top.b */

    v_sub_f32 v12, v12, v27
    v_sub_f32 v13, v13, v28
    v_sub_f32 v14, v14, v29
    v_fmac_f32_e32 v27, v4, v12         /* bot.r */
    v_fmac_f32_e32 v28, v4, v13         /* bot.g */
    v_fmac_f32_e32 v29, v4, v14         /* bot.b */

    v_sub_f32 v27, v27, v20
    v_sub_f32 v28, v28, v21
    v_sub_f32 v29, v29, v22
    v_fmac_f32_e32 v20, v5, v27         /* out.r */
    v_fmac_f32_e32 v21, v5, v28         /* out.g */
    v_fmac_f32_e32 v22, v5, v29         /* out.b */

    /* Crisp binary select: 100% warped or 100% curr(p) (zero double-image ghosting) */
    v_cndmask_b32 v16, v16, v20, vcc
    v_cndmask_b32 v17, v17, v21, vcc
    v_cndmask_b32 v18, v18, v22, vcc
    v_cndmask_b32 v19, v19, v23, vcc
    s_branch .Lstore

    /* Smooth / MOTION: bidirectional N-1 <-> N interpolation at t = 0.5, 0.333 or 0.667.
     *   q_curr = p - scale_c * d,  q_prev = p + scale_p * d   (d = half-frame MV)
     * SGPRs reused below: s38 = scale_c, s44 = scale_p, s[58:59] = covered-by-foreground, s[60:61] = HUD zone,
     * s45 = 0 once the data fetched at q_curr cannot stand for x; s[28:35] = lane masks after the last vector. */
.Lbidi_path:
    s_and_b32 s43, s41, 3               /* phase, without the MOTION and HUD bits */
    s_cmp_eq_u32 s43, 2
    s_cselect_b32 s38, 0x3faaaaab, 1.0  /* 4/3 : 1 */
    s_cselect_b32 s44, 0x3f2aaaab, 1.0  /* 2/3 : 1 */
    s_cmp_eq_u32 s43, 3
    s_cselect_b32 s38, 0x3f2aaaab, s38
    s_cselect_b32 s44, 0x3faaaaab, s44
    s_cmp_lt_u32 s44, 1.0               /* t = 1/3 */
    s_cselect_b32 s65, 0, 1.0           /* nearer endpoint: prev at t = 1/3, else curr */
    s_bitcmp1_b32 s41, 1
    s_mov_b32 s66, 0x3e051eb8
    s_cselect_b32 s66, 0x3de147ae, s66  /* colour tolerance of the background: 0.11, 0.13 */
    s_cmp_eq_u32 s43, 2
    s_cselect_b32 s64, 0, s64
    s_cmp_eq_u32 s64, 0
    s_cbranch_scc1 .Lt_flags
    v_add_f32 v12, s64, s64             /* free phase: 2 t, 2 (1 - t); the other two go through the same values */
    v_readfirstlane_b32 s44, v12
    v_sub_f32 v12, 2.0, v12
    v_readfirstlane_b32 s38, v12
    v_mov_b32 v13, 0xc0155555
    v_fma_f32 v12, 0x40d55555, s64, v13 clamp
    v_readfirstlane_b32 s65, v12
    v_add_f32 v12, -0.5, s64
    v_mov_b32 v13, 0x3e051eb8
    v_fma_f32 v12, 0xbdf5c28f, |v12|, v13
    v_readfirstlane_b32 s66, v12
.Lt_flags:
    s_bitcmp1_b32 s41, 20               /* Enhanced HUD: every static pixel stays locked */
    s_cselect_b64 s[60:61], vcc, s[60:61]
    /* One wait for everything that depends only on p's own motion c = (v10, v11):
     *   v[26:28] = prev(p + 2c)                    for the translucent HUD test
     *   v[22:23], v14 = vector and depth at q = p - scale_c * c, texel (v12, v13)
     *   v31 = depth at p + scale_p * c, texel (v20, v21) */
    s_mov_b64 s[48:49], 0
    v_or_b32 v12, v8, v9                /* locked pixels have d = 0 and do not count */
    v_cmp_ne_u32 vcc, 0, v12
    s_mov_b64 s[2:3], vcc
    s_cbranch_vccz .Lhud_no_tap
    v_fma_f32 v12, 2.0, v10, v4         /* raw motion: locked lanes ask too, the text test needs them */
    v_fma_f32 v13, 2.0, v11, v5
    v_cvt_rpi_i32_f32 v12, v12          /* nearest texel */
    v_cvt_rpi_i32_f32 v13, v13
    image_load v[26:28], v[12:13], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p + 2d) */
.Lhud_no_tap:
    v_fma_f32 v12, -s38, v10, v4
    v_fma_f32 v13, -s38, v11, v5
    v_mul_f32 v12, v12, v24
    v_mul_f32 v13, v13, v25
    v_cvt_u32_f32 v12, v12
    v_cvt_u32_f32 v13, v13
    image_load v[22:23], v[12:13], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lcov_no_tap
    image_load v14, v[12:13], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_fma_f32 v20, s44, v10, v4
    v_fma_f32 v21, s44, v11, v5
    v_mul_f32 v20, v20, v24
    v_mul_f32 v21, v21, v25
    v_cvt_u32_f32 v20, v20
    v_cvt_u32_f32 v21, v21
    image_load v31, v[20:21], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
.Lcov_no_tap:
    s_waitcnt vmcnt(0)

    /* Translucent HUD over a moving world: p never looks unchanged, but standing still explains it far
     * better than moving. A world pixel matches prev(p + 2d) or curr(p - 2d), a HUD pixel neither of
     * them. At least 6 lanes of the block must agree, so stray texture is not locked. */
    s_cbranch_vccz .Lhud_done
    s_mov_b32 s40, 0                    /* pass */
    s_mov_b64 s[50:51], vcc
.Lhud_test:
    v_sub_f32 v26, v26, v16
    v_sub_f32 v27, v27, v17
    v_sub_f32 v28, v28, v18
    v_max3_f32 v26, |v26|, |v27|, |v28|
    s_cmp_lg_u32 s40, 0
    s_cbranch_scc1 .Ltext_no
    /* TEXT: subtitles, prompts, mission text. Letter interiors are equal in both frames and stay locked, but
     * soft edges, thin strokes and shadows let the world show through and used to be warped away with it on
     * every generated frame. Take one lane that is bright, did not change, and that its vector does not
     * explain (prev(p + 2c) is darker). It is a letter when nothing else in the 8x8 block that is, or was,
     * about as bright changed either, and there are darker lanes too: a moving white edge always leaves
     * lanes that went from dark to bright or back. The whole block then shows curr(p). */
    v_cmp_gt_f32_e64 s[46:47], 0x3e22f983, v30 /* still: diff_p < 0.159 (1/(2 pi) is a free constant) */
    v_cmp_lt_f32_e64 s[58:59], 0.5, v17
    s_and_b64 s[58:59], s[58:59], s[46:47]
    v_cmp_gt_f32 vcc, 0xbe22f983, v27   /* prev(p + 2c).g is more than 0.159 darker */
    s_and_b64 vcc, vcc, s[58:59]
    s_cbranch_scc0 .Ltext_no
    s_and_saveexec_b64 s[58:59], vcc
    v_readfirstlane_b32 s43, v17        /* how bright that lane is */
    s_mov_b64 exec, s[58:59]
    s_sub_u32 s43, s43, 0x333333        /* on the float bits: 0.55 -> 0.43, 0.62 -> 0.46, 0.93 -> 0.73 */
    v_fmamk_f32 v27, v30, 0x3eaaaaab, v17 /* curr.g + diff_p / 3: at least the brighter of both frames */
    v_cmp_lt_f32 vcc, s43, v27
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 56                /* all bright: sky or a white wall */
    s_cbranch_scc1 .Ltext_no
    s_andn2_b64 vcc, vcc, s[46:47]      /* bright lanes that changed */
    s_cbranch_scc0 .Lonly_curr          /* none: text */
.Ltext_no:
    v_add_f32 v27, v30, v30
    v_max_f32 v27, 0x3df5c28f, v27      /* max(0.12, 2 * |curr(p) - prev(p)|): both must miss by more */
    v_cmp_gt_f32 vcc, v26, v27
    s_and_b64 s[50:51], vcc, s[50:51]
    s_bcnt1_i32_b64 s43, s[50:51]
    s_cmp_lt_u32 s43, 6
    s_cbranch_scc1 .Lhud_done
    s_cmp_lg_u32 s40, 0
    s_cbranch_scc1 .Lhud_lock
    s_mov_b32 s40, 1
    v_fma_f32 v26, 2.0, v8, v4
    v_fma_f32 v27, 2.0, v9, v5
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    v_sub_nc_u32 v26, v26, v2
    v_sub_nc_u32 v27, v27, v3
    v_sub_nc_u32 v26, v2, v26
    v_sub_nc_u32 v27, v3, v27
    image_load v[26:28], v[26:27], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* curr(p - 2d) */
    s_waitcnt vmcnt(0)
    s_branch .Lhud_test
.Lhud_lock:
    s_mov_b64 s[48:49], s[50:51]        /* applied after the coverage test: a passing object wins */
.Lhud_done:
    s_mov_b32 s40, 0x3f9c28f6           /* 1.22 */
    s_mov_b32 s43, 0x399d4952           /* 0.0003 */
    s_mov_b64 s[58:59], 0
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lcov_no_depth

    /* Foreground coverage: will a nearer surface sit on p at time t?
     * A candidate motion c is accepted only if the surface found at p - scale_c * c really moves
     * by c and is nearer than p. First p's own motion (thin poles over flat sky), then that of the
     * nearest surface among 6 depth probes around p (trailing edge of cars and people) and what p's
     * motion lands on in frames N and N-1 (fast objects). Without this the silhouette stays at frame N
     * while the inside moves, which flickers at the base frame rate. */
    s_mov_b64 vcc, s[2:3]
.Lcov_eval:                             /* c = v[10:11], found there: v[22:23], v14. vcc = c is d, or nearly */
    /* 1.22 nearer than p, or 1.06 when c is clearly another motion and not a slope of p's own surface:
     * the lower half of a car is barely nearer than the road next to it. */
    v_mov_b32 v27, s40
    v_cndmask_b32 v27, 0x3f87ae14, v27, vcc
    v_mul_f32 v27, v27, v15
    v_add_f32 v27, s43, v27
    v_fma_f32 v26, v22, v6, -v10
    v_fma_f32 v28, v23, v7, -v11
    v_add_f32_e64 v26, |v26|, |v28|     /* |vel(q) - c| */
    v_add_f32_e64 v28, |v10|, |v11|     /* |c| */
    v_mul_f32 v28, 0x3e3851ec, v28
    v_max_f32 v28, 1.0, v28             /* max(1.0, 0.18 * |c|): the edge of a turning car or limb */
    v_cmp_ge_f32 vcc, v28, v26
    s_andn2_b64 s[46:47], vcc, s[60:61]
    v_cmp_gt_f32 vcc, v14, v27
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v8, v8, v10, vcc
    v_cndmask_b32 v9, v9, v11, vcc
    v_cndmask_b32 v15, v15, v14, vcc
    s_or_b64 s[58:59], s[58:59], vcc
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Lcov_second
    s_or_b64 vcc, vcc, s[2:3]           /* a locked pixel lands on itself */
    v_cndmask_b32 v31, 0, v31, vcc
    /* v28 = depth of the nearest surface so far. The one at q counts as barely nearer: on a turning car a
     * surface next to p, if any, knows the motion of the edge better. The texels are chosen only if needed. */
    v_cmp_gt_f32_e64 s[2:3], v14, v15
    v_mul_f32 v28, 0x3f8a3d71, v15
    v_med3_f32 v28, v15, v14, v28
    v_cmp_gt_f32_e64 s[46:47], v31, v28
    v_max_f32 v28, v28, v31
    v_cmp_gt_f32_e64 s[50:51], v29, v28
    v_max_f32 v28, v28, v29
    v_mul_f32 v26, s40, v15
    v_add_f32 v26, s43, v26
    v_cmp_gt_f32 vcc, v28, v26
    s_cmp_lg_u64 vcc, 0
    s_cselect_b32 s42, 1, -1            /* depth_ok = -1: nothing nearer around this 8x8 block */
    v_mul_f32 v26, 0x3f87ae14, v15
    v_cmp_gt_f32 vcc, v28, v26
    s_cbranch_vccz .Lcov_done
    s_mov_b32 s45, 0
    v_mul_f32 v26, v4, v24
    v_mul_f32 v27, v5, v25
    v_cvt_u32_f32 v26, v26
    v_cvt_u32_f32 v27, v27
    s_mov_b64 vcc, s[2:3]
    v_cndmask_b32 v26, v26, v12, vcc
    v_cndmask_b32 v27, v27, v13, vcc
    s_mov_b64 vcc, s[46:47]
    v_cndmask_b32 v26, v26, v20, vcc
    v_cndmask_b32 v27, v27, v21, vcc
    s_mov_b64 vcc, s[50:51]
    v_cndmask_b32 v26, v26, v0, vcc
    v_cndmask_b32 v27, v27, v1, vcc
    image_load v[10:11], v[26:27], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v0, v12                   /* keep what p's own motion found */
    v_mov_b32 v1, v13
    v_mov_b32 v20, v22
    v_mov_b32 v21, v23
    v_mov_b32 v31, v14
    s_waitcnt vmcnt(0)
    v_mul_f32 v10, v10, v6
    v_mul_f32 v11, v11, v7
    v_fma_f32 v12, -s38, v10, v4
    v_fma_f32 v13, -s38, v11, v5
    v_mul_f32 v12, v12, v24
    v_mul_f32 v13, v13, v25
    v_cvt_u32_f32 v12, v12
    v_cvt_u32_f32 v13, v13
    image_load v[22:23], v[12:13], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v14, v[12:13], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_sub_f32 v26, v10, v8
    v_sub_f32 v27, v11, v9
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v27, |v8|, |v9|
    v_mul_f32 v27, 0.5, v27
    v_cmp_le_f32 vcc, v26, v27          /* |c - d| <= |d| / 2 */
    s_waitcnt vmcnt(0)
    s_branch .Lcov_eval
.Lcov_second:                           /* v[22:23], v14 and (v12, v13) follow the motion that was accepted */
    v_cndmask_b32 v22, v20, v22, vcc
    v_cndmask_b32 v23, v21, v23, vcc
    v_cndmask_b32 v14, v31, v14, vcc
    v_cndmask_b32 v12, v0, v12, vcc
    v_cndmask_b32 v13, v1, v13, vcc
.Lcov_done:                             /* v[10:11] = motion of the nearest surface around, p's own if there is none */
    s_andn2_b64 vcc, s[48:49], s[58:59]
    s_or_b64 s[60:61], s[60:61], vcc
    v_cndmask_b32 v8, v8, 0, vcc
    v_cndmask_b32 v9, v9, 0, vcc

    v_add_f32_e64 v31, |v8|, |v9|       /* |d|, kept for the blend tolerance */
    v_cmp_le_f32 vcc, 0x3e800000, v31
    s_cbranch_vccz .Lbidi_static        /* static / HUD wave -> keep crisp curr(p) */
    s_mov_b64 s[50:51], vcc             /* moving lanes */

    /* Static-on-screen shadow candidates (diff_p < 0.04, 0.06 with Enhanced HUD) */
    s_mov_b32 s46, 0x3d23d70a
    s_bitcmp1_b32 s41, 20
    s_cselect_b32 s46, 0x3d75c28f, s46
    v_cmp_gt_f32_e64 s[2:3], s46, v30

    /* v[22:23] and v14 already hold vector and depth at q_curr, except past the right/bottom edge, where
     * the border texel decides, and without a depth buffer. */
    v_cmp_le_u32 vcc, s36, v12
    v_cmp_le_u32_e64 s[46:47], s37, v13
    s_or_b64 vcc, vcc, s[46:47]
    s_and_b64 vcc, vcc, s[50:51]
    s_cbranch_vccnz .Lq_fetch
.Lq_ready:
    v_mul_f32 v28, v22, v6              /* d_bg = motion found at q_curr */
    v_mul_f32 v29, v23, v7
    v_cmp_gt_f32 vcc, 0xc5000000, v28   /* a farther texel without vectors (sky): as if it moved like p */
    v_cndmask_b32 v26, v15, v14, vcc
    v_cmp_lt_f32 vcc, v26, v15
    v_cndmask_b32 v28, v28, v8, vcc
    v_cndmask_b32 v29, v29, v9, vcc
    v_sub_f32 v20, v8, v28
    v_sub_f32 v21, v9, v29
    v_add_f32_e64 v26, |v20|, |v21|     /* |d - d_bg| */
    v_mul_f32 v27, 0x3d75c28f, v31
    v_max_f32 v27, 1.0, v27
    v_cmp_ge_f32_e64 s[46:47], v27, v26 /* tight: q_curr moves by d within max(1, 0.06*|d|) */
    /* Depth layers (reversed-Z, 1.22 ratio). A depth step is only a disocclusion when the motion
     * differs too: q_curr moving exactly by d lands on p whatever its depth. */
    v_fma_f32 v27, s40, v14, s43        /* 1.22, 0.0003 */
    v_cmp_gt_f32_e64 s[48:49], v15, v27
    s_andn2_b64 s[48:49], s[48:49], s[46:47] /* q_curr farther than p */
    v_fma_f32 v12, s40, v15, s43
    v_cmp_gt_f32 vcc, v14, v12
    s_andn2_b64 vcc, vcc, s[46:47]      /* q_curr nearer than p */
    s_or_b64 vcc, vcc, s[48:49]
    v_mul_f32 v27, 0x3e3851ec, v31
    v_max_f32 v27, 0x40400000, v27      /* loose: max(3, 0.18*|d|) */
    v_mul_f32 v30, 0.5, v31
    v_max_f32 v30, v27, v30             /* beyond this it is another motion, not a slope of one surface */
    v_cmp_ge_f32_e64 s[60:61], v30, v26
    s_andn2_b64 s[60:61], s[60:61], vcc /* same: q_curr shows p's own surface */
    v_cmp_ge_f32 vcc, v27, v26
    s_and_b64 s[46:47], s[60:61], vcc   /* curr_ok */
    /* One texel x tells whether prev can be used:
     *  - same: where the nearest surface around now has the point that was at q_prev in N-1. If that
     *    surface is there, prev(q_prev) shows it and not p's: a car that has just moved away.
     *  - else p's own object, from p towards its inside and as far as the relative motion, 36 px or |d|:
     *    same layer there = wide enough for its other side to be redrawn by the coverage test.
     * With nothing nearer around, x of a "same" lane is q_curr itself (scale_p - 2 = -scale_c): if all the
     * moving lanes are like that, its vector and depth are already here. */
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Lx_fetch
    s_andn2_b64 vcc, s[50:51], s[60:61]
    s_cbranch_vccz .Lx_ready
.Lx_fetch:
    v_fma_f32 v22, s44, v8, v4          /* q_prev */
    v_fma_f32 v23, s44, v9, v5
    v_fmac_f32_e32 v22, -2.0, v10
    v_fmac_f32_e32 v23, -2.0, v11
    v_rcp_f32 v27, v26
    v_max_f32 v14, 0x42100000, v31
    v_mul_f32 v14, v14, v27
    v_min_f32 v14, 1.0, v14
    v_mul_f32 v14, s44, v14
    v_mul_f32 v27, v8, v20              /* sign of d . (d - d_bg): negative = the background overtakes the */
    v_fmac_f32 v27, v9, v21             /* object, its inside is on the other side */
    v_and_b32 v27, 0x80000000, v27
    v_xor_b32 v14, v14, v27
    v_fma_f32 v20, v14, v20, v4
    v_fma_f32 v21, v14, v21, v5
    v_cndmask_b32_e64 v20, v20, v22, s[60:61]
    v_cndmask_b32_e64 v21, v21, v23, s[60:61]
    v_mul_f32 v20, v20, v24
    v_mul_f32 v21, v21, v25
    v_cvt_u32_f32 v20, v20
    v_cvt_u32_f32 v21, v21
    v_mov_b32 v14, v15
    image_load v[22:23], v[20:21], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D /* vel(x) */
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lbidi_no_dep2
    image_load v14, v[20:21], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D /* depth(x) */
.Lbidi_no_dep2:
    s_waitcnt vmcnt(0)
.Lx_ready:
    v_fma_f32 v22, v22, v6, -v8
    v_fma_f32 v23, v23, v7, -v9
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out: depth is done. It arrives long before the store */
    v_add_f32_e64 v22, |v22|, |v23|     /* |vel(x) - d| */
    v_fma_f32 v20, s40, v14, s43
    v_cmp_le_f32_e64 s[32:33], v15, v20 /* x is not behind p */
    v_cmp_ge_f32_e64 s[30:31], v30, v22 /* and moves like p */
    v_cmp_le_f32 vcc, v14, v12
    s_and_b64 s[30:31], s[30:31], vcc
    s_and_b64 s[30:31], s[30:31], s[32:33] /* x is on p's layer */
    v_cmp_gt_f32 vcc, v22, v30
    s_and_b64 vcc, vcc, s[60:61]
    s_and_b64 s[28:29], vcc, s[32:33]   /* prev(q_prev) shows another surface, not behind p */

    /* Leading edge: p shows the object at frame N but at time t it has not arrived yet, so p shows the
     * background, seen in frame N-1, or in frame N itself when it is the background that overtakes the
     * object (camera orbiting a car). Only for wide objects: silhouettes never shrink. */
    s_and_b64 s[32:33], s[48:49], s[30:31] /* lead, kept for Guard B */
    s_andn2_b64 s[34:35], s[48:49], s[32:33] /* thin object: keep curr(p) */
    v_cmp_gt_i32 vcc, 0, v27
    s_and_b64 s[48:49], s[32:33], vcc   /* lead, background from curr */
    /* Fixed point of q = p - scale_c * vel(q): lanes on one layer resample curr with the motion found at
     * q_curr, one step. Roads and zooms (motion that grows with position) land where they should. prev
     * keeps vel(p): under perspective the first half of the path is the shorter one. */
    v_mul_f32 v21, 0x3e22f983, v31     /* 1/(2 pi) is a free constant: a small share of |d|: a slow person on a slow background is not a slope */
    v_cmp_ge_f32 vcc, v21, v26
    s_and_b64 vcc, vcc, s[46:47]
    s_or_b64 vcc, vcc, s[48:49]
    v_cndmask_b32 v12, v8, v28, vcc
    v_cndmask_b32 v13, v9, v29, vcc
    v_fma_f32 v12, -s38, v12, v4        /* (v12, v13) = q_curr */
    v_fma_f32 v13, -s38, v13, v5
    s_mov_b64 vcc, s[32:33]
    v_cndmask_b32 v24, v8, v28, vcc
    v_cndmask_b32 v25, v9, v29, vcc
    v_fma_f32 v24, s44, v24, v4         /* (v24, v25) = q_prev */
    v_fma_f32 v25, s44, v25, v5
    s_or_b64 s[30:31], s[30:31], s[60:61]
    s_or_b64 s[30:31], s[30:31], s[58:59]
    s_or_b64 s[34:35], s[34:35], s[28:29]
    s_or_b64 s[34:35], s[34:35], s[48:49]
    s_andn2_b64 s[30:31], s[30:31], s[34:35]
    s_and_b64 s[30:31], s[30:31], s[50:51]
    s_or_b64 s[46:47], s[46:47], s[48:49]
    s_and_b64 s[46:47], s[46:47], s[50:51]
    s_or_b64 s[48:49], s[46:47], s[30:31]
    s_cbranch_scc0 .Lbidi_out

    /* Bilinear fetch + destination guards, once for curr(q_curr) and once for prev(q_prev).
     *   s[4:11] = sampled frame, s[12:19] = the other one, s[46:47] = lane mask, v[12:13] = q
     * All five texels of a pass share one wait. The right/bottom neighbours need no clamp: past the edge
     * their weight is 0 and the load reads 0. */
    s_mov_b32 s38, 0
    s_mov_b64 s[34:35], exec            /* lanes where only Guard B can say no */
    s_lshr_b32 s43, s52, 3              /* top_y */
    s_mov_b32 s40, 0x3cb43958           /* 0.022 HUD strips */
    v_cmp_gt_f32_e64 s[60:61], s40, v15 /* depth(p) < 0.022: background, for the tolerance */
.Lbi_loop:
    v_cvt_f32_u32 v8, s39
    v_cvt_f32_u32 v9, s52
    v_med3_f32 v8, v12, 0, v8
    v_med3_f32 v9, v13, 0, v9
    v_cmp_eq_f32 vcc, v8, v12           /* reject lanes that leave the screen */
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_eq_f32 vcc, v9, v13
    s_and_b64 s[46:47], s[46:47], vcc
    v_floor_f32 v6, v8
    v_floor_f32 v7, v9
    v_sub_f32 v4, v8, v6                /* fx */
    v_sub_f32 v5, v9, v7                /* fy */
    v_cvt_u32_f32 v6, v6                /* x0 */
    v_cvt_u32_f32 v7, v7                /* y0 */
    s_cmp_lg_u32 s38, 0
    s_cbranch_scc1 .Lbi_src
    v_mov_b32 v0, v6                    /* warped source for RCAS/DoF */
    v_mov_b32 v1, v7
.Lbi_src:
    image_load v[20:22], v[6:7], s[4:11]  dmask:0x7 dim:SQ_RSRC_IMG_2D /* c00 */
    image_load v[27:29], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* same texel, other frame */
    /* Guard C: minimap corner and centre reticle */
    v_cmp_gt_u32_e64 s[48:49], s54, v6
    v_cmp_lt_u32 vcc, s55, v7
    s_and_b64 vcc, vcc, s[48:49]
    s_andn2_b64 s[46:47], s[46:47], vcc
    v_subrev_nc_u32 v8, s62, v6
    v_subrev_nc_u32 v9, s63, v7
    v_max_u32 v8, v8, v9
    v_cmp_le_u32 vcc, 48, v8
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_lt_u32_e64 s[48:49], s53, v7  /* HUD strips, for Guard B */
    v_cmp_gt_u32_e64 s[58:59], s43, v7
    v_mov_b32 v8, v6
    v_add_nc_u32 v6, 1, v6
    image_load v[12:14], v[6:7], s[4:11]  dmask:0x7 dim:SQ_RSRC_IMG_2D /* c10 */
    v_add_nc_u32 v7, 1, v7
    image_load v[9:11], v[6:7], s[4:11]   dmask:0x7 dim:SQ_RSRC_IMG_2D /* c11 */
    v_mov_b32 v6, v8
    image_load v[6:8], v[6:7], s[4:11]    dmask:0x7 dim:SQ_RSRC_IMG_2D /* c01 */
    v_mov_b32 v15, s40
    s_load_dwordx8 s[4:11],  s[0:1], 0x20 glc dlc /* T# prev and T# curr change places for the second pass, */
    s_load_dwordx8 s[12:19], s[0:1], 0x00 glc dlc /* under the same wait as the texels */
    s_waitcnt vmcnt(0) lgkmcnt(0)
    /* Guard B: texel unchanged between frames = HUD, never smear it */
    s_and_b64 s[34:35], s[34:35], s[46:47]
    v_sub_f32 v27, v27, v20
    v_sub_f32 v28, v28, v21
    v_sub_f32 v29, v29, v22
    v_add_f32_e64 v30, |v27|, |v28|
    v_add_f32_e64 v30, v30, |v29|       /* change of this texel standing still, also for the overlay test */
    v_cmp_lt_f32 vcc, 0.5, v21
    s_and_b64 vcc, vcc, s[48:49]
    s_or_b64 vcc, vcc, s[58:59]
    v_cndmask_b32 v15, 0x3bc49ba6, v15, vcc /* 0.022 in the strips, 0.006 elsewhere */
    v_cmp_le_f32 vcc, v15, v30
    s_or_b64 vcc, vcc, s[32:33]         /* the edge of a moving object is not HUD: a dark flat road looks unchanged too */
    s_and_b64 s[46:47], s[46:47], vcc

    v_sub_f32 v12, v12, v20
    v_sub_f32 v13, v13, v21
    v_sub_f32 v14, v14, v22
    v_fmac_f32_e32 v20, v4, v12
    v_fmac_f32_e32 v21, v4, v13
    v_fmac_f32_e32 v22, v4, v14
    v_sub_f32 v9, v9, v6
    v_sub_f32 v10, v10, v7
    v_sub_f32 v11, v11, v8
    v_fmac_f32_e32 v6, v4, v9
    v_fmac_f32_e32 v7, v4, v10
    v_fmac_f32_e32 v8, v4, v11
    v_sub_f32 v6, v6, v20
    v_sub_f32 v7, v7, v21
    v_sub_f32 v8, v8, v22
    v_fmac_f32_e32 v20, v5, v6
    v_fmac_f32_e32 v21, v5, v7
    v_fmac_f32_e32 v22, v5, v8
    s_cmp_lg_u32 s38, 0
    s_cbranch_scc1 .Lbi_done
    s_mov_b32 s38, 1
    v_mov_b32 v12, v24
    v_mov_b32 v13, v25
    v_mov_b32 v24, v20                  /* v[24:26] = curr_bi */
    v_mov_b32 v25, v21
    v_mov_b32 v26, v22
    v_mov_b32 v23, v30
    s_mov_b64 s[28:29], s[46:47]
    s_mov_b64 s[46:47], s[30:31]
    s_branch .Lbi_loop
.Lbi_done:                              /* v[20:22] = prev_bi, s[28:29] = curr_ok, s[46:47] = prev_ok */
    v_sub_f32 v12, v24, v20
    v_sub_f32 v13, v25, v21
    v_sub_f32 v14, v26, v22
    v_add_f32_e64 v28, |v12|, |v13|
    v_add_f32_e64 v28, v28, |v14|       /* |curr_bi - prev_bi| */
    /* Soft edges and shadows of on-screen text let the moving world show through, so Guard B does not
     * see them as unchanged and they were dragged along: a second, displaced copy of every subtitle.
     * When standing still explains both samples at least twice as well as moving does, they belong to the
     * screen and not to the world: keep curr(p). Both or neither: next to a spark or a raindrop the one
     * that barely changed is the clean one. Not next to a nearer object, where one is wrong for good reason. */
    v_fmaak_f32 v27, 0.5, v28, 0xbca3d70a
    v_max_f32 v10, v23, v30
    v_cmp_lt_f32 vcc, v10, v27
    s_andn2_b64 vcc, vcc, s[32:33]      /* not at a leading edge: it uses one sample on purpose */
    s_and_b64 s[32:33], s[28:29], s[46:47] /* both were good: a change of light takes them back */
    s_cmp_eq_u32 s42, -1
    s_cbranch_scc0 .Lq_skip
    s_andn2_b64 s[28:29], s[28:29], vcc
    s_andn2_b64 s[46:47], s[46:47], vcc
.Lq_skip:
    /* Flat sky or wall also looks "unchanged" to Guard B, which left a second copy of every pole or
     * roof edge at its frame N position. It is background, not HUD, when both samples and the
     * previous colour of p all agree. prev(p) is read only if some lane can still be rescued. */
    v_cmp_gt_f32 vcc, 0x3d4ccccd, v28   /* 0.05 */
    s_and_b64 vcc, vcc, s[34:35]
    s_and_b64 s[48:49], s[28:29], s[46:47]
    s_andn2_b64 s[48:49], vcc, s[48:49]
    s_cbranch_scc0 .Lno_rescue
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    s_waitcnt vmcnt(0)
    v_sub_f32 v4, v4, v24
    v_sub_f32 v5, v5, v25
    v_sub_f32 v6, v6, v26
    v_add_f32_e64 v4, |v4|, |v5|
    v_add_f32_e64 v4, v4, |v6|
    v_cmp_gt_f32 vcc, 0x3d4ccccd, v4
    s_and_b64 vcc, vcc, s[48:49]
    s_or_b64 s[28:29], s[28:29], vcc
    s_or_b64 s[46:47], s[46:47], vcc
.Lno_rescue:
    s_andn2_b64 s[30:31], s[46:47], s[28:29] /* only the previous frame is valid */

    /* Weight of curr_bi. Default: v30 = t = scale_p / 2, the plain temporal blend. With nothing nearer around
     * (s42 = -1) samples differ because the light does (shadow under a car, reflection, headlights): the even
     * blend is exact to first order and has no steps. A difference above 0.3 is another object instead (a fast
     * car, a spark), and with a nearer object around any mismatch can be a silhouette: only those lanes, vcc,
     * take the soft weight, and most blocks have none. */
    v_mul_f32_e64 v30, 0.5, s44
    v_mov_b32 v29, v30
    s_cmp_eq_u32 s42, -1
    s_cselect_b32 s38, 0x3e99999a, 0    /* 0.3 */
    v_cmp_le_f32 vcc, s38, v28
    s_and_b64 vcc, vcc, s[50:51]
    s_cbranch_vccz .Lw_keep
    /* Colour tolerance: foreground 0.09 calm .. 0.045 fast; background 0.13 (2x), 0.11 (3x) */
    v_mul_f32 v29, 0x3ba3d70a, v31
    v_sub_f32 v29, 0x3dd70a3d, v29
    v_max_f32 v29, 0x3d3851ec, v29
    v_min_f32 v29, 0x3db851ec, v29
    v_cndmask_b32_e64 v29, v29, s66, s[60:61]
    s_bitcmp1_b32 s41, 21
    s_cselect_b32 s40, 0x3f4ccccd, 1.0
    v_mul_f32 v29, s40, v29
    /* Soft weight: x = smoothstep(0.7*tol, 1.45*tol, L1). Matching colours get the plain temporal
     * blend, disagreeing ones fade to the nearer frame. No hard switch, so noise and TAA jitter
     * cannot flip a pixel between two looks on consecutive frames. */
    v_rcp_f32 v29, v29
    v_mul_f32 v29, v29, v28
    s_mov_b32 s40, 0x3faaaaab
    v_fma_f32 v29, s40, v29, 0xbf6eeeef clamp
    v_fmaak_f32 v27, -2.0, v29, 0x40400000
    v_mul_f32 v29, v29, v29
    v_mul_f32 v29, v29, v27
    v_sub_f32 v27, s65, v30             /* to the nearer endpoint: prev at t = 1/3, else curr */
    v_fma_f32 v29, v27, v29, v30
    v_cndmask_b32 v29, v30, v29, vcc
.Lw_keep:

    /* Static-on-screen shadow over a moving road: keep curr(p) instead of shifting the shadow */
    s_and_b64 s[48:49], s[2:3], s[50:51]
    s_cbranch_scc0 .Lshadow_done
    s_mov_b32 s40, 0x3e23d70a           /* 0.16 */
    s_bitcmp1_b32 s41, 20
    s_cselect_b32 s40, 0x3ddd2f1b, s40  /* 0.108 */
    v_cmp_lt_f32 vcc, s40, v28
    s_and_b64 s[48:49], vcc, s[46:47]
    v_sub_f32 v8, v24, v16
    v_sub_f32 v9, v25, v17
    v_sub_f32 v10, v26, v18
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_cmp_lt_f32 vcc, s40, v8
    s_andn2_b64 vcc, vcc, s[46:47]
    s_or_b64 s[48:49], s[48:49], vcc
    s_and_b64 s[48:49], s[48:49], s[2:3]
    /* Same rule for the previous-frame fill: opaque HUD panels stay untouched */
    v_sub_f32 v8, v20, v16
    v_sub_f32 v9, v21, v17
    v_sub_f32 v10, v22, v18
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_cmp_lt_f32 vcc, s40, v8
    s_and_b64 vcc, vcc, s[2:3]
    s_andn2_b64 s[30:31], s[30:31], vcc
.Lshadow_done:
    /* Lanes the warp cannot explain: moving and not matching between both frames. Fewer than 24 -> done. */
    s_and_b64 s[58:59], s[28:29], s[46:47]
    v_cmp_gt_f32 vcc, 0x3dcccccd, v28   /* 0.10 */
    s_and_b64 vcc, vcc, s[58:59]
    s_andn2_b64 vcc, s[50:51], vcc
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_lt_u32 s43, 24
    s_cbranch_scc1 .Lvote_done
.Lvote_in:                              /* here s[4:11] = T# prev, s[12:19] = T# curr */
    s_waitcnt lgkmcnt(0)
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    s_load_dwordx8 s[20:27], s[0:1], 0x60 glc dlc /* T# vel for the probes; T# out comes back below */
    v_add_f32 v8, v12, v13              /* sign from red + green: red/blue police light does not cancel */
    s_mov_b32 s38, 1                    /* vote 1: this block, vote 0: 64 probes over the whole frame */
    s_waitcnt vmcnt(0)
    v_sub_f32 v4, v16, v4               /* v7 = (curr(p) - prev(p)) . (curr_bi - prev_bi) */
    v_sub_f32 v5, v17, v5
    v_sub_f32 v6, v18, v6
    v_mul_f32 v7, v4, v12
    v_fmac_f32 v7, v5, v13
    v_fmac_f32 v7, v6, v14
    /* Vote over the lanes in s[58:59]: v7 = squared change, v8 = its sign (green).
     *   s54 > s43 : more than half of them changed;  s53 <= s45 : 7 of 8 in the same direction */
.Lvote:
    s_bcnt1_i32_b64 s43, s[58:59]
    v_cmp_lt_f32 vcc, 0x3be56042, v7    /* 0.007: about 0.14 as sum of |RGB| */
    s_and_b64 vcc, vcc, s[58:59]
    s_bcnt1_i32_b64 s45, vcc
    v_cmp_lt_f32_e64 s[2:3], 0, v8
    s_and_b64 s[2:3], s[2:3], vcc
    s_bcnt1_i32_b64 s53, s[2:3]
    s_sub_u32 s54, s45, s53
    s_min_u32 s53, s53, s54
    s_lshl_b32 s53, s53, 3
    s_lshl_b32 s54, s45, 1
    s_sub_u32 s38, s38, 1               /* borrow on the second pass */
    s_cbranch_scc1 .Lvote_frame
    /* Block: light or shadow changing in place (needs no nearer surface around: s42 = -1) */
    s_cmp_gt_u32 s54, s43
    s_cselect_b32 s55, s42, 0
    s_cmp_le_u32 s53, s45
    s_cselect_b32 s55, s55, 0           /* -1 = blend */
    /* Frame probe: lane (x, y) looks at the centre of cell (x, y) of an 8x8 grid over the screen and
     * compares curr with prev along the game vector. Same 64 texels for every wave, so no counter in
     * memory and no CPU help; only waves with something wrong pay for it. */
    v_and_b32 v4, 7, v2
    v_and_b32 v5, 7, v3
    v_cvt_f32_u32 v4, v4
    v_cvt_f32_u32 v5, v5
    v_add_f32 v4, 0.5, v4
    v_add_f32 v5, 0.5, v5
    v_mul_f32 v4, 0x3e000000, v4        /* 0..1 */
    v_mul_f32 v5, 0x3e000000, v5
    v_cvt_f32_u32 v10, s36
    v_cvt_f32_u32 v11, s37
    v_mul_f32 v4, v4, v10               /* velocity texel */
    v_mul_f32 v5, v5, v11
    v_cvt_u32_f32 v8, v4
    v_cvt_u32_f32 v9, v5
    s_waitcnt lgkmcnt(0)
    image_load v[8:9], v[8:9], s[20:27] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v10, s56, v10
    v_mul_f32 v11, s57, v11
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out again */
    v_rcp_f32 v10, v10                  /* out_w / vel_w */
    v_rcp_f32 v11, v11
    s_waitcnt vmcnt(0)
    v_add_f32 v8, v4, v8                /* + 2d */
    v_add_f32 v9, v5, v9
    v_mul_f32 v4, v4, v10
    v_mul_f32 v5, v5, v11
    v_mul_f32 v8, v8, v10
    v_mul_f32 v9, v9, v11
    v_cvt_u32_f32 v4, v4
    v_cvt_u32_f32 v5, v5
    v_cvt_i32_f32 v10, v8
    v_cvt_i32_f32 v11, v9
    image_load v[4:6], v[4:5], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[7:9], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[58:59], s39, v10 /* a probe that leaves the screen (or -10000) says nothing */
    v_cmp_ge_u32 vcc, s52, v11
    s_and_b64 s[58:59], s[58:59], vcc
    s_waitcnt vmcnt(0)
    v_sub_f32 v4, v4, v7
    v_sub_f32 v5, v5, v8
    v_sub_f32 v6, v6, v9
    v_add_f32 v8, v4, v5
    v_mul_f32 v7, v4, v4
    v_fmac_f32 v7, v5, v5
    v_fmac_f32 v7, v6, v6
    s_branch .Lvote
.Lvote_frame:
    s_cmp_lt_u32 s43, 16                /* too few usable vectors (menu, loading, fade): no verdict, no blend */
    s_cbranch_scc1 .Lvote_done
    s_cmp_gt_u32 s54, s43
    s_cbranch_scc0 .Lvote_local         /* the frame as a whole matches: ordinary motion */
    s_cmp_le_u32 s53, s45
    s_cselect_b32 s55, -1, 0            /* same sign everywhere: flash or exposure change. Mixed: no blend */
    s_cbranch_scc1 .Lvote_local
    s_sub_u32 s54, s43, s45             /* a cut changes more than 3/4 of the probes; wind in leaves or */
    s_lshl_b32 s54, s54, 2              /* grass, which the vectors do not carry, reaches 45 of 64 */
    s_cmp_lt_u32 s54, s43
    s_cbranch_scc0 .Lvote_local
    s_mov_b64 s[28:29], 0               /* camera cut or garbage vectors: the block shows curr(p) */
    s_mov_b64 s[30:31], 0
.Lvote_local:
    s_cmp_eq_u32 s55, -1
    s_cbranch_scc0 .Lvote_done
    v_cmp_gt_f32 vcc, 1.0, v28          /* light change: plain blend at t, not the nearer frame. A bigger */
    v_cndmask_b32 v29, v29, v30, vcc    /* step (day to night, menu) is a cut that got brighter or darker */
    s_or_b64 s[28:29], s[28:29], s[32:33]
    s_or_b64 s[46:47], s[46:47], s[32:33]
.Lvote_done:
    s_andn2_b64 vcc, s[28:29], s[48:49] /* curr_ok */
    s_and_b64 s[46:47], s[46:47], vcc   /* both */
    v_cndmask_b32 v0, v2, v0, vcc
    v_cndmask_b32 v1, v3, v1, vcc
    v_cndmask_b32 v16, v16, v24, vcc
    v_cndmask_b32 v17, v17, v25, vcc
    v_cndmask_b32 v18, v18, v26, vcc
    v_fma_f32 v12, v29, v12, v20        /* prev_bi + w * (curr_bi - prev_bi) */
    v_fma_f32 v13, v29, v13, v21
    v_fma_f32 v14, v29, v14, v22
    s_mov_b64 vcc, s[30:31]
    v_cndmask_b32 v16, v16, v20, vcc
    v_cndmask_b32 v17, v17, v21, vcc
    v_cndmask_b32 v18, v18, v22, vcc
    s_mov_b64 vcc, s[46:47]
    v_cndmask_b32 v16, v16, v12, vcc
    v_cndmask_b32 v17, v17, v13, vcc
    v_cndmask_b32 v18, v18, v14, vcc
    v_cmp_gt_f32 vcc, 0x3e800000, v29
    s_and_b64 s[48:49], vcc, s[46:47]
    s_or_b64 s[48:49], s[48:49], s[30:31] /* no RCAS where the previous frame dominates */
    s_branch .Lstore_post

.Lbidi_static:                          /* nothing moves: curr(p), unless the light changed in 24 lanes or more */
    s_andn2_b64 s[46:47], exec, s[60:61] /* HUD zones never blend */
    v_cmp_le_f32 vcc, 0x3dcccccd, v30   /* diff_p, computed at the start */
    s_and_b64 vcc, vcc, s[46:47]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_lt_u32 s43, 24
    s_cbranch_scc1 .Lonly_curr
    image_load v[20:22], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v0, v2
    v_mov_b32 v1, v3
    v_mov_b32 v28, v30
    v_mov_b32 v29, 1.0
    v_mul_f32_e64 v30, 0.5, s44
    s_load_dwordx8 s[4:11],  s[0:1], 0x20 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0x00 glc dlc
    s_mov_b64 s[58:59], s[46:47]
    s_mov_b64 s[28:29], s[46:47]
    s_mov_b64 s[30:31], 0
    s_mov_b64 s[32:33], 0               /* s[48:49] is already inside s[60:61] here */
    s_waitcnt vmcnt(0)
    v_sub_f32 v12, v16, v20
    v_sub_f32 v13, v17, v21
    v_sub_f32 v14, v18, v22
    s_branch .Lvote_in

.Lno_depth:                             /* no depth buffer: vector of the centre, everything on one layer */
    v_mov_b32 v15, 0
    image_load v[8:9], v[10:11], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    s_branch .Lvel_wait
.Lcov_no_depth:
    v_mov_b32 v14, v15                  /* all three on one layer */
    s_branch .Lcov_done
.Lq_fetch:                              /* past the right/bottom edge: judge by the border texel */
    s_mov_b32 s45, 0
    s_sub_u32 s46, s36, 1
    s_sub_u32 s47, s37, 1
    v_min_u32 v12, s46, v12
    v_min_u32 v13, s47, v13
    image_load v[22:23], v[12:13], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lq_no_dep
    image_load v14, v[12:13], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
.Lq_no_dep:
    s_waitcnt vmcnt(0)
    s_branch .Lq_ready

.Lonly_curr:
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out */
    s_waitcnt vmcnt(0)
.Lbidi_out:
    v_mov_b32 v0, v2                    /* source for RCAS/DoF: p itself */
    v_mov_b32 v1, v3
.Lstore:
    s_mov_b64 s[48:49], 0               /* default: no RCAS lane suppression */
.Lstore_post:
    s_cmp_gt_u32 s62, 0x80000000        /* only with masks, and where a piece of the interface is on its way */
    s_cbranch_scc1 .Li_over
.Li_over_back:
    /* Native PS5 Oberon (gfx1013) Post-Processing Pass (0.000 ms early-out when OFF):
     *   - RCAS / CAS Contrast Adaptive Sharpening (bits[15:8]: 0..100)
     *   - Depth-Based GPU Effects (bits[17:16]: 1 = Foreground-Only RCAS, 2 = Depth Bokeh DoF)
     *   - DoF Focus Plane (bits[31:24]: 0..100, reversed-Z R32_FLOAT) */
    s_bfe_u32 s45, s41, 0x80008           /* s45 = rcas_sharp (0..100) */
    s_bfe_u32 s43, s41, 0x20010            /* s43 = depth_fx (0=off, 1=fg_rcas, 2=dof) */
    s_or_b32   s40, s45, s43
    s_cbranch_scc0 .Lstore_final
    s_waitcnt lgkmcnt(0)                /* the loads of the swapped ones first, see .Li_over */
    s_load_dwordx8 s[4:11],  s[0:1], 0x00 glc dlc /* T# curr: the loop swapped it with T# prev */
    s_load_dwordx8 s[12:19], s[0:1], 0xe0 glc dlc /* T# depth, used only if depth_ok */
    s_load_dword s56, s[0:1], 0xa0 glc dlc /* .Lnew used it */
    s_mov_b32 s40, 0x3e800000           /* 0.25f */
    s_waitcnt lgkmcnt(0)
    /* Fetch exact center reversed-Z depth(p) into v15 only if depth_fx != 0 && depth_ok != 0 */
    v_mov_b32 v15, 1.0
    v_cvt_f32_u32 v4, v2                /* px */
    v_cvt_f32_u32 v5, v3                /* py */
    v_cvt_f32_u32 v6, s36               /* vel_w */
    v_cvt_f32_u32 v7, s37               /* vel_h */
    v_mul_f32 v8, s56, v6               /* vel_w / out_w */
    v_mul_f32 v9, s57, v7               /* vel_h / out_h */
    v_mul_f32 v10, v4, v8
    v_mul_f32 v11, v5, v9
    v_cvt_u32_f32 v10, v10              /* vx */
    v_cvt_u32_f32 v11, v11              /* vy */
    s_cmp_eq_u32 s43, 0
    s_cbranch_scc1 .Lpp_rcas
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lpp_rcas
    image_load v15, v[10:11], s[12:19] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)

.Lpp_rcas:
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Lpp_dof

    /* sharp_w = rcas_sharp * 0.0020f (max 0.20 => 1 + 4*w >= 0.20 > 0, zero ringing) */
    v_cvt_f32_u32 v14, s45
    v_mul_f32 v14, 0x3b03126f, v14
    v_cndmask_b32_e64 v14, v14, 0, s[48:49] /* suppress RCAS on Smooth 3x t=1/3 prev_bi mismatch */

    /* Motion-Aware Clarity (v2.4.0): attenuate RCAS on fast-moving pixels using exact
     * warp displacement disp = |sx - px| + |sy - py| (full clarity <= 4 px, tapers to 0.20 >= 20 px)
     * so fast-moving foliage/fences never shimmer while stable details stay razor sharp.
     * On real-frame pass (bit 18 = 1), compute matching half-frame |dx|+|dy| from T# vel so
     * real & generated frames share identical RCAS sharpness during pans (no 30/40 Hz pulsing). */
    s_bitcmp1_b32 s41, 18
    s_cbranch_scc0 .Lpp_rcas_disp_warp
    s_cmp_eq_u32 s38, 0
    s_cbranch_scc1 .Lpp_rcas_disp_warp
    image_load v[8:9], v[10:11], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_rcp_f32 v6, v6
    v_rcp_f32 v7, v7
    v_mul_f32 v6, s58, v6               /* half_out_w / vel_w */
    v_mul_f32 v7, s59, v7               /* half_out_h / vel_h */
    s_waitcnt vmcnt(0)
    v_mul_f32 v8, v8, v6                /* dx */
    v_mul_f32 v9, v9, v7                /* dy */
    s_mov_b32 s2, 0x44960000            /* 1200.0 px sentinel cutoff */
    v_cmp_nge_f32_e64 vcc, s2, |v8|    /* true if |dx| > 1200.0 or NaN */
    v_cmp_nge_f32_e64 s[46:47], s2, |v9| /* true if |dy| > 1200.0 or NaN */
    s_or_b64 vcc, vcc, s[46:47]
    v_add_f32_e64 v12, |v8|, |v9|       /* disp = |dx| + |dy| */
    v_cndmask_b32_e64 v12, v12, 0, vcc  /* sentinels/NaN -> disp = 0.0 */
    s_branch .Lpp_rcas_disp_ready
.Lpp_rcas_disp_warp:
    v_sub_nc_u32 v12, v0, v2
    v_sub_nc_u32 v13, v2, v0
    v_min_u32 v12, v12, v13             /* |sx - px| */
    v_sub_nc_u32 v4, v1, v3
    v_sub_nc_u32 v5, v3, v1
    v_min_u32 v4, v4, v5                /* |sy - py| */
    v_add_nc_u32 v12, v12, v4           /* disp = |sx - px| + |sy - py| */
    v_cvt_f32_u32 v12, v12
.Lpp_rcas_disp_ready:
    v_sub_f32 v12, 0x41c00000, v12             /* 24.0 - disp */
    v_mul_f32 v12, 0x3d4ccccd, v12
    v_max_f32 v12, 0x3e4ccccd, v12
    v_min_f32 v12, 1.0, v12
    v_mul_f32 v14, v14, v12

    /* Depth Mode 1 (Foreground-Only RCAS): ramp mask 0..1 across reversed-Z 0.004..0.0165 */
    s_cmp_eq_u32 s43, 1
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
    v_min_u32 v4, s39, v4               /* x_r = min(sx + 1, max_x) */
    image_load v[23:25], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* right */
    v_mov_b32 v4, v0
    v_add_nc_u32 v5, -1, v1
    v_max_i32 v5, 0, v5                 /* y_u = max(sy - 1, 0) */
    image_load v[26:28], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* up    */
    v_add_nc_u32 v5, 1, v1
    v_min_u32 v5, s52, v5               /* y_d = min(sy + 1, max_y) */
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
    v_mul_f32 v9, s40, v9               /* mn */
    v_max_f32 v10, v5, v6
    v_max_f32 v11, v7, v8
    v_max_f32 v10, v10, v11
    v_max_f32 v10, v10, v4
    v_mul_f32 v10, s40, v10             /* mx */

    /* RIS-style dual-taper contrast gate (v2.4.0): suppress flat/grain noise (c < 0.025)
     * and taper extreme silhouette edges (c > 0.25..0.65) to eliminate bright halos. */
    v_sub_f32 v12, v10, v9              /* c = mx - mn */
    v_subrev_f32 v13, 0x3ccccccd, v12          /* c - 0.025 */
    v_mul_f32_e64 v13, 0x41a00000, v13 clamp             /* gate_lo */
    v_mul_f32 v14, v14, v13
    v_sub_f32 v13, 0x3f266666, v12             /* 0.65 - c */
    v_mul_f32 v13, 0x40200000, v13
    v_max_f32 v13, s40, v13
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
    s_cmp_eq_u32 s43, 2
    s_cbranch_scc0 .Lstore_final
    s_cmp_eq_u32 s42, 0
    s_cbranch_scc1 .Lstore_final

    /* focus_z = 0.004 + 0.0006 * dof_focus (0..100 -> 0.004..0.064) */
    s_lshr_b32 s2, s41, 24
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
    v_min_u32 v5, s52, v5               /* y_d = min(sy + r, max_y) */
    image_load v[26:28], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, v0, v14
    v_min_u32 v4, s39, v4               /* x_r = min(sx + r, max_x) */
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
    v_mul_f32 v20, s40, v20
    v_mul_f32 v21, s40, v21
    v_mul_f32 v22, s40, v22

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

/* ====================================================================================================
 * METHOD WITH THE PREVIOUS FRAME'S VECTORS AND DEPTH (bit 22 of the flags, Smooth and MOTION)
 *
 * Nothing about occlusion is guessed here. For every output pixel p at time t (0 = frame N-1, 1 = N):
 *   1. which surface of N passes over p at t: follow a motion back to N and see that what is found there
 *      really moves like that. Candidates: p's own vector and that of the nearest surface among 64 texels
 *      around the block whose own vector lands on the block at t. The nearest one that holds wins;
 *   2. depth and vector of N-1 where that point was: seen there -> both frames; not seen -> only N. Its
 *      previous vector also bends the path (points do not move in straight lines when the camera turns);
 *   3. nothing in N: the same search among the surfaces of N-1 -> only N-1; then sky without vectors.
 *   4. a place that shows the edge of something nearer moves two texels away from it, or the other frame is used (.Ln_rim);
 *      a place with letters of the screen on it is not used where one frame has to do (.Ln_letter).
 *   5. what hardly moved in N-1 never lends its colour to a surface that runs (.Ln_stands): else a second piece of the car of
 *      the player appears on the road behind it, at 45 m/s and more, when a frame takes longer than the one before.
 *      Nor what stands in N to a surface nothing was verified for (.Ln_unverified): the same, looking back, from 38 m/s.
 * Vectors are kept as the game writes them: vector texels, full frame, from N to N-1. a = 1 - t. Any t from 0.05 to 0.95:
 * every constant that depends on it is worked out from s85.
 *
 *   s36,37 vel size   s38 Ka  s42 Kb: a vector v holds for a motion m if |v - m| <= max(Ka, Kb |m|)
 *   s43 flags - 1, temp       s53 RHO        s[64:71] T# vectors N-1   s[72:79] T# depth N-1
 *   s80 -5000    s81 1.06     s82,83 out / vel size    s84 -a   s85 t   s86,87 weights of the curved path
 *   s88 1 / RHO  s89 0.0002   s[90:91] V(N-1) at p exists     s[92:93] HUD zone    s[94:95] locked
 *   s[96:97] found            s[98:99] lanes that look again  s[60:61] moving      s[58:59] seen in N-1
 *   s[50:51] not verified in both frames       s[48:49] only N-1 has it
 *   v[4:5] p in vector texels  v[8:9] vector of N at p  v[10:11] vector found  v12 its depth  v15 depth(p)
 *   v[13:14] motion to look with  v[24:25] way from N-1 to t  v[28:29] vector of N-1 at p  v30 diff_p */
.Lnew:
    s_bitcmp1_b32 s46, 0                /* the box of the subtitles, from fg_rho.s: y0 << 16 | x0, h - 1 << 16 | w - 1 */
    s_cselect_b64 s[100:101], s[58:59], 0 /* in N */
    s_cselect_b64 s[102:103], s[60:61], 0 /* in N-1 */
    s_mov_b64 s[80:81], s[98:99]        /* address of the mask of N-1 */
    s_mov_b32 s98, s44
    s_mov_b32 s44, 0                    /* 0xc0 and 0xc8 hold the motion of the sky here, not a nudge for .Lold */
    s_mov_b32 s46, 0
    s_cmp_eq_u32 s53, 4.0               /* the copies of N-1 are not those of the frame before */
    s_cbranch_scc1 .Lold
    s_and_b32 s43, s41, 0x40003
    s_sub_u32 s43, s43, 1
    s_cmp_gt_u32 s43, 2                 /* Low-Latency, or the pass over the real frame */
    s_cbranch_scc1 .Lold
    s_and_b32 s40, s38, s42             /* vectors and depth of N */
    s_cbranch_scc0 .Lold
    s_and_b32 s41, s41, 0xff97ffce      /* bits 21, 22 of the flags: what the small pass says of the light of the whole frame, for .Ln_vote. Bit 19: the numbers of .Ln_frame are in s[88:95] */
    s_and_b32 s40, s38, 12
    s_lshl_b32 s40, s40, 19
    s_or_b32 s41, s41, s40
    s_and_b32 s40, s38, 32
    s_lshl_b32 s40, s40, 14
    s_or_b32 s41, s41, s40
    /* t: what the table says at 0xdc, or by the flags when that is 0 (or with bits 2, which means a fill) */
    s_cmp_eq_u32 s43, 2
    s_cselect_b32 s85, 0x3f2aaaab, 0.5
    s_cmp_eq_u32 s43, 1
    s_cselect_b32 s85, 0x3eaaaaab, s85
    s_cselect_b32 s64, 0, s64
    s_cmp_eq_u32 s64, 0
    s_cselect_b32 s85, s85, s64
    /* Where the probes look: from 24 texels on one side to 39 on the other, and up to 40 further to where the picture comes from.
     * The sky has no vectors: only the probes tell a block of it that a lamp post passes, 30 to 70 texels in half a frame.
     * In a turn: by the motion of the sky, half a frame of it. Hardly any: by the half of the screen, and further when the road
     * runs out below (driving, the sign of s53). s99 = where they begin, a multiple of 8: a cache line holds 8 vectors */
    v_fma_f32 v6, -s85, |s98|, |s98|
    v_cvt_u32_f32 v6, v6
    v_readfirstlane_b32 s43, v6
    s_bitcmp1_b32 s53, 31
    s_cselect_b32 s40, 16, 1
    s_cmp_gt_u32 s43, s40
    s_cbranch_scc1 .Ln_side
    s_lshl_b32 s98, s2, 4
    s_sub_u32 s98, s39, s98             /* its sign, as that of the sky: from the right */
    s_lshl_b32 s43, s40, 1
.Ln_side:
    s_max_u32 s43, s43, 8
    s_min_u32 s43, s43, 48
    s_and_b32 s43, s43, -8
    s_sub_u32 s40, 0xffffffe8, s43
    s_sub_u32 s43, s43, 32
    s_bitcmp1_b32 s98, 31
    s_cselect_b32 s99, s43, s40
    s_load_dwordx16 s[64:79], s[0:1], 0x100 glc dlc
    s_lshr_b32 s40, s38, 6              /* +0x88 bit 7: a cut, and no masks this time */
    s_andn2_b32 s40, s45, s40
    s_bitcmp1_b32 s40, 1                /* the masks: s[100:101] of N, s[102:103] of N-1, s[104:105] of the frame at hand, s62 bit 31 = there are */
    s_cbranch_scc0 .Lm_no
    s_mov_b64 s[54:55], s[100:101]      /* the box of the subtitles in N: see .Lm_at_p. No fixed places, and no search for strokes */
    s_mov_b64 s[100:101], s[96:97]
    s_mov_b64 s[102:103], s[80:81]
    s_mov_b32 s62, 0x80000000
    s_and_b32 s63, s45, 16              /* hints? See .Lm_at_p; from .Li_at_p on s62 and s63 say what arrives in this block */
    s_andn2_b32 s41, s41, 0x100000
    s_bfe_u32 s40, s38, 0x10006
    s_or_b32 s41, s41, s40              /* bit 0 of the flags: with the sampler, see .Lm_tap */
.Lm_no:
    v_cvt_f32_u32 v6, s36
    v_cvt_f32_u32 v7, s37
    v_mul_f32 v6, s56, v6               /* vector texels per output pixel */
    v_mul_f32 v7, s57, v7
    v_fmaak_f32 v10, 0.5, v6, 0x3b03126f  /* + 0.002: no pixel centre falls on the border of two texels */
    v_fmaak_f32 v11, 0.5, v7, 0x3b03126f
    v_fma_f32 v4, v4, v6, v10
    v_fma_f32 v5, v5, v7, v11
    v_cvt_u32_f32 v10, v4
    v_cvt_u32_f32 v11, v5
    /* One of 64 texels around the block. A cache line holds 8x4 vectors, so they go in 16 groups of 4, each inside
     * one line: 16 texels apart, every other row 8 to the side */
    v_readfirstlane_b32 s40, v10
    v_readfirstlane_b32 s45, v11
    s_and_b32 s40, s40, 0xfffffff8
    s_and_b32 s45, s45, 0xfffffffc
    /* In a group, of lanes x & 3: 2 to the right, 0 2 1 3 down. Group: column (x >> 2) + 2 (y & 1), row y >> 1. Every column 4 further down: no row of texels
     * repeats, a wire is not missed; nor a column. To the right: 16 column + 8 (row & 1) + 2 (x & 3) + (row >> 1) */
    s_add_u32 s40, s40, s99
    s_sub_u32 s45, s45, 28
    v_and_b32 v12, 4, v0
    v_add_nc_u32 v12, v12, v0
    v_lshl_add_u32 v26, v12, 1, s40
    v_mul_u32_u24 v13, 36, v1
    v_and_b32 v13, 0x28, v13
    v_lshrrev_b32 v14, 2, v1
    v_add3_u32 v26, v26, v13, v14
    v_lshlrev_b32 v12, 2, v0            /* down: 16 row + 4 column + 0 2 1 3 = 8 y + this */
    v_bfe_u32 v12, 0x75643120, v12, 3
    v_lshl_add_u32 v27, v1, 3, v12
    v_add_nc_u32 v27, s45, v27
    image_load v[16:19], v[2:3], s[4:11]  dmask:0xf dim:SQ_RSRC_IMG_2D
    image_load v[20:22], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v15, v[10:11], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[8:9], v[10:11], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v23, v[26:27], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[13:14], v[26:27], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    /* While they arrive: what depends on the frame only, from the small pass, and the fixed HUD zones */
    s_bitcmp1_b32 s41, 19
    s_cbranch_scc0 .Ln_frame
    s_mov_b32 s84, s89
    s_mov_b32 s89, 0x3951b717
    s_mov_b64 s[82:83], s[90:91]
    s_mov_b32 s38, s92
    s_mov_b32 s42, s93
    s_mov_b64 s[86:87], s[94:95]
.Ln_frame_back:
    /* What is drawn at the bottom left now, from fg_rho.s: y0 << 16 | x0, h - 1 << 16 | w - 1. Without it there are two
     * numbers of the CPU, x < s54 and y > s55, and none of it with Enhanced HUD */
    s_cmpk_gt_u32 s54, 0xffff
    s_cbranch_scc1 .Ln_corner
    s_bitcmp1_b32 s41, 20
    s_cselect_b32 s54, 0, s54
    s_lshl_b32 s43, s55, 16
    s_add_u32 s55, s54, 0x3fffffff
    s_cmp_eq_u32 s54, 0
    s_cselect_b32 s54, 0x70007000, s43
.Ln_corner:
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_at_p
    s_mov_b32 s56, 0                    /* from here on: the hint of .Lz_look */
    v_lshl_add_u32 v6, v3, 16, v2
    v_pk_sub_u16 v7, v6, s54
    v_pk_sub_u16 v7, v7, s55 clamp
    v_cmp_eq_u32_e64 s[92:93], 0, v7
    v_pk_sub_u16 v7, v6, s62            /* the reticle, if one is drawn, written the same way: see fg_inter_pre.s */
    v_pk_sub_u16 v7, v7, s63 clamp
    v_cmp_eq_u32 vcc, 0, v7
    s_or_b64 s[92:93], s[92:93], vcc
    v_pk_sub_u16 v6, v6, s100           /* s[104:105] = p lies inside the box of the subtitles */
    v_pk_sub_u16 v6, v6, s101 clamp
    v_cmp_eq_u32_e64 s[104:105], 0, v6
.Lm_at_p_back:
    s_waitcnt vmcnt(0) lgkmcnt(0)
    s_cmpk_eq_u32 s2, 1600
    s_cbranch_scc1 .Ln_probe
.Ln_probe_back:
    v_sub_f32 v24, v20, v16
    v_sub_f32 v25, v21, v17
    v_sub_f32 v6, v22, v18
    v_add_f32_e64 v30, |v24|, |v25|
    v_add_f32_e64 v30, v30, |v6|        /* diff_p */
    v_cmp_gt_f32_e64 s[94:95], 0x3bc49ba6, v30 /* 0.006: unchanged pixel. One or two in a block are so by chance */
    s_bcnt1_i32_b64 s43, s[94:95]
    s_bitcmp1_b32 s62, 31
    s_cselect_b32 s43, 0, s43           /* the masks know what stands on the screen: no lock */
    s_cmp_gt_u32 s43, 4
    s_cselect_b64 s[94:95], s[94:95], 0
    v_add_f32_e64 v31, |v8|, |v9|
    v_cmp_gt_f32 vcc, 0x459c4000, v31   /* a vector: below 5000, neither -10000 nor NaN */
    v_cndmask_b32 v8, 0, v8, vcc
    v_cndmask_b32 v9, 0, v9, vcc
    v_cndmask_b32 v31, 0, v31, vcc
    s_mov_b64 s[60:61], vcc
    v_cmp_gt_f32 vcc, 0x42400000, v31   /* over a road that runs, one in three is so by chance */
    s_cmp_gt_u32 s43, 15
    s_cselect_b64 vcc, exec, vcc
    s_and_b64 s[94:95], s[94:95], vcc
    /* A wheel turns: from here to two texels on the vector is quite another. s44 = depth of one, or 0 */
    v_sub_f32_dpp v24, v13, v13 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_sub_f32_dpp v25, v14, v14 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_e64 v29, |v24|, |v25|
    v_cmp_lt_f32 vcc, 0x3fcccccd, v29
    s_mov_b32 s44, 0
    s_cbranch_vccz .Ln_no_wheel         /* not in any lane, as nearly everywhere */
    /* What turns, and nothing else, has x changing downwards against y changing to the right: their product is -sin^2 of the turn, also in a wheel seen
     * at an angle. The road and what passes close by have only one of the two. The four lanes of a quad stand at (0, 0) (2, 2) (4, 1) (6, 3): in the first
     * and the last, with D = (2, 2) and E = (4, 1), x downwards = (2 D - E) / 3, y to the right = (2 E - D) / 6 */
    v_sub_f32_dpp v6, v13, v13 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_sub_f32_dpp v7, v14, v14 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_cmp_le_f32 vcc, 0x3c449ba6, v23       /* far away nobody sees it: .Lt_turns would say no at its end */
    s_cbranch_vccz .Lt_turns_not
    v_fma_f32 v24, 2.0, v24, -v6
    v_fma_f32 v25, 2.0, v7, -v25
    v_mul_f32 v24, v24, v25
    v_cmp_gt_f32 vcc, 0xc087621d, v24       /* - 18 sin^2 of 29 degrees: up to there each half finds its own place, and blocks on both sides of the limit break a wheel */
    s_cbranch_vccnz .Lt_turns
.Lt_turns_not:                          /* the older question, for vectors that are torn: any other one two texels aside and four, at the same depth */
    v_cmp_lt_f32 vcc, 2.0, v29
    s_cbranch_vccz .Ln_no_wheel
    v_sub_f32_dpp v28, v23, v23 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_e64 v25, |v13|, |v14|
    v_mul_f32 v25, 0x3c75c28f, v25
    v_max_f32 v25, 2.0, v25
    v_cmp_lt_f32_e64 s[46:47], v25, v29
    v_cmp_gt_f32 vcc, 0x43c80000, v29   /* 400: neither is a missing vector */
    s_and_b64 s[46:47], s[46:47], vcc
    v_mul_f32 v25, 0x3d4ccccd, v23
    v_cmp_lt_f32_e64 vcc, |v28|, v25
    s_and_b64 s[46:47], vcc, s[46:47]
    v_add_f32_e64 v24, |v6|, |v7|
    v_cmp_lt_f32 vcc, 2.0, v24
    s_and_b64 vcc, vcc, s[46:47]
    s_bcnt1_i32_b64 s43, vcc
    s_ff1_i32_b64 s45, vcc
    s_cmp_lt_u32 s43, 8
    s_cbranch_scc1 .Ln_no_wheel
    v_readlane_b32 s43, v23, s45
    s_cmp_lt_u32 s43, 0x3ba3d70a        /* 0.005, some 30 m: farther away it is no wheel. Behind a pole or a sign that passes the vectors differ like that too */
    s_cbranch_scc1 .Ln_no_wheel
    s_mov_b32 s44, s43
    s_or_b32 s41, s41, 32               /* bit 5: by this question too */
.Ln_no_wheel:
    /* s40 = depth of the nearest of the 64 texels whose surface is over the block at t */
    v_cvt_f32_i32 v24, v26
    v_cvt_f32_i32 v25, v27
    v_fma_f32 v24, -s84, v13, v24
    v_fma_f32 v25, -s84, v14, v25
    v_sub_f32 v24, v24, v4
    v_sub_f32 v25, v25, v5
    v_mul_f32 v25, 0x3f2aaaab, v25      /* within 8 texels across, 12 down: two rows of groups, so that a pole is seen */
    v_max_f32_e64 v24, |v24|, |v25|
    v_cmp_ge_f32 vcc, 0x41000000, v24
    v_cndmask_b32 v24, 0, v23, vcc
    v_max_f32_dpp v25, v24, v24 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v25, v25, v25 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v25, v25, v25 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v25, v25, v25 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v25, 0
    v_readlane_b32 s43, v25, 16
    v_readlane_b32 s45, v25, 32
    v_readlane_b32 s46, v25, 48
    s_max_u32 s40, s40, s43
    s_max_u32 s45, s45, s46
    s_max_u32 s40, s40, s45
    s_bitcmp1_b32 s41, 20
    s_cbranch_scc1 .Ln_stroke
.Ln_stroke_back:
    /* Lanes it is clearly nearer than. Nothing to do at all if no lane has that, motion, or an unknown vector */
    v_mul_f32 v25, 0x3f87ae14, v15
    v_cmp_gt_f32_e64 s[48:49], s40, v25
    s_andn2_b64 s[48:49], s[48:49], s[92:93]
    v_cmp_le_f32 vcc, 0x3e99999a, v31   /* about half an output pixel */
    s_andn2_b64 vcc, vcc, s[94:95]
    s_or_b64 s[2:3], s[60:61], s[48:49]
    s_cbranch_scc0 .Lc_open             /* no lane has a vector and nothing nearer was found: open sky */
.Lc_not_open:
    s_orn2_b64 s[50:51], vcc, s[60:61]
    s_andn2_b64 s[60:61], vcc, s[92:93]
    s_andn2_b64 s[50:51], s[50:51], s[92:93]
    s_or_b64 s[50:51], s[50:51], s[48:49]
    s_cbranch_scc0 .Lz_static
.Lz_not_static:

    /* First look at N, with both motions, and prev(p + v) for the overlay tests */
    v_fma_f32 v6, s84, v8, v4
    v_fma_f32 v7, s84, v9, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v[10:11], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v12, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_cmp_lg_u64 s[104:105], 0          /* with masks, or in the box of the subtitles, nobody asks for prev(p + v): see .Ln_wait */
    s_cbranch_scc1 .Ln_no_overlay
    v_cvt_f32_u32 v28, v2
    v_cvt_f32_u32 v29, v3
    v_fmac_f32_e32 v28, s82, v8
    v_fmac_f32_e32 v29, s83, v9
    v_cvt_rpi_i32_f32 v28, v28
    v_cvt_rpi_i32_f32 v29, v29
    image_load v[20:22], v[28:29], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
.Ln_no_overlay:
    v_cvt_u32_f32 v26, v4
    v_cvt_u32_f32 v27, v5
    image_load v[28:29], v[26:27], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D /* what was at p in N-1, for .Ln_looked */
    s_cmp_lg_u64 s[48:49], 0
    s_cbranch_scc0 .Ln_wait
    v_cmp_eq_u32 vcc, s40, v24
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s46, v13, s43        /* its vector */
    v_readlane_b32 s47, v14, s43
    v_fma_f32 v6, s84, s46, v4
    v_fma_f32 v7, s84, s47, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[48:49]
    image_load v[13:14], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v23, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
.Ln_wait:
    s_waitcnt vmcnt(0)

    s_cmp_lg_u64 s[104:105], 0          /* the box of the subtitles has its own rules, see .Ln_box */
    s_cbranch_scc1 .Ln_overlay_back
    /* Something drawn on the screen? Lanes that did not change though the world there moves, and not all of one colour: three
     * that differ from the first of them. The lowest bit of s89 says so: see .Ln_fixed */
    v_cmp_gt_f32_e64 s[90:91], 0x3cb43958, v30 /* 0.022 */
    v_cmp_lt_f32 vcc, 1.0, v31
    s_and_b64 vcc, vcc, s[90:91]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 3
    s_cbranch_scc0 .Ln_plain
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s43, v17, s43
    v_subrev_f32 v24, s43, v17
    v_cmp_lt_f32_e64 s[90:91], 0x3df5c28f, |v24| /* 0.12 */
    s_and_b64 vcc, vcc, s[90:91]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 2
    s_cselect_b32 s89, 0x3951b716, s89
.Ln_plain:
    /* TEXT, same rule as above: letters are bright, did not change and are not explained by the motion */
    v_sub_f32 v20, v20, v16
    v_sub_f32 v21, v21, v17
    v_sub_f32 v22, v22, v18
    v_max3_f32 v26, |v20|, |v21|, |v22|
    v_cmp_gt_f32_e64 s[90:91], 0x3e22f983, v30
    v_cmp_lt_f32 vcc, 0.5, v17
    s_and_b64 s[90:91], s[90:91], vcc
    v_cmp_gt_f32 vcc, 0xbe22f983, v21
    s_and_b64 vcc, vcc, s[90:91]
    s_cbranch_scc1 .Ln_text
.Ln_text_no:
    /* Translucent HUD: standing still explains 6 lanes or more far better than moving */
    v_mul_f32 v24, 0x40c00000, v30      /* 0.12, but 0.05 for a lane that is exactly the same: letters over a bright wall */
    v_add_f32 v24, 0x3d4ccccd, v24
    v_min_f32 v24, 0x3df5c28f, v24
    v_add_f32 v27, v30, v30
    v_max_f32 v24, v24, v27
    v_cmp_gt_f32 vcc, v26, v24
    v_cmp_lt_f32_e64 s[90:91], 0xc2400000, v9 /* not over a road that runs out below: .Ln_shadow, with less grain */
    s_mov_b64 s[2:3], vcc
    v_cmp_gt_f32 vcc, 0x3bc49ba6, v30   /*   unless they are the very same: a camera that looks up or down, and letters */
    s_or_b64 s[90:91], s[90:91], vcc
    s_and_b64 s[90:91], s[2:3], s[90:91]  /* also those that are exactly the same: a star that a tree in front of the sky passes over */
    s_bcnt1_i32_b64 s43, s[90:91]
    s_cmp_gt_u32 s43, 5
    s_cbranch_scc1 .Ln_overlay
.Ln_overlay_back:

    /* Does the surface found with p's own vector move like that? */
    v_sub_f32 v24, v10, v8
    v_sub_f32 v25, v11, v9
    v_add_f32_e64 v24, |v24|, |v25|
    v_mul_f32 v25, s42, v31
    v_max_f32 v25, s38, v25
    v_cmp_ge_f32_e64 s[96:97], v25, v24
    v_cndmask_b32_e64 v12, -1.0, v12, s[96:97]
    v_cmp_lt_f32 vcc, 0xc59c4000, v10   /* above -5000: found a vector, worth a second look with it */
    s_andn2_b64 vcc, vcc, s[96:97]
    s_andn2_b64 s[98:99], vcc, s[92:93]
    s_cmp_lg_u64 s[48:49], 0
    s_cbranch_scc1 .Ln_far
.Ln_far_back:
    s_cmp_lg_u64 s[98:99], 0
    s_cbranch_scc1 .Ln_again
.Ln_looked:
    /* Something else was at p in N-1 (a car or a leg that goes by): it may be over p at t. The third and fourth look at N,
     * with its motion, for those lanes and those without a surface */
    v_cmp_lt_f32_e64 s[90:91], 0xc59c4000, v28
    v_mul_f32 v28, s88, v28
    v_mul_f32 v29, s88, v29
    v_sub_f32 v24, v28, v8
    v_sub_f32 v25, v29, v9
    v_add_f32_e64 v24, |v24|, |v25|
    v_mul_f32 v25, 0.5, v31
    v_max_f32 v25, 2.0, v25
    v_cmp_lt_f32 vcc, v25, v24
    s_orn2_b64 vcc, vcc, s[96:97]
    s_andn2_b64 vcc, vcc, s[92:93]
    s_and_b64 s[98:99], vcc, s[90:91]
    s_cbranch_scc1 .Ln_own_prev
.Ln_visible:
    s_cmp_gt_i32 s56, 0
    s_cbranch_scc1 .Lz_look
    /* Was that point seen in N-1? Its depth or its vector says so. s[48:49], s[50:51]: see above */
    v_fma_f32 v6, s85, v10, v4
    v_fma_f32 v7, s85, v11, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[96:97]
    image_load v[20:21], v[6:7], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v22, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_cmp_gt_u32_e64 s[46:47], s36, v6
    v_cmp_gt_u32 vcc, s37, v7
    s_and_b64 s[46:47], s[46:47], vcc
    v_add_f32_e64 v31, |v10|, |v11|
    v_mul_f32 v25, 0x3eb33333, v31
    v_max_f32 v25, 2.0, v25
    v_fma_f32 v26, 0x3f87ae14, v12, s89
    s_waitcnt vmcnt(0)
    v_cmp_le_f32_e64 s[58:59], v22, v26
    v_fma_f32 v26, 0x3fa00000, v22, s89 /* 1.25: coming fast, it was farther away */
    v_cmp_le_f32 vcc, v12, v26
    s_and_b64 s[58:59], s[58:59], vcc   /* same depth: nothing nearer was in front */
    v_mul_f32 v20, s88, v20
    v_mul_f32 v21, s88, v21
    v_sub_f32 v24, v20, v10
    v_sub_f32 v26, v21, v11
    v_add_f32_e64 v24, |v24|, |v26|
    v_cmp_ge_f32 vcc, v25, v24          /* same motion */
    s_or_b64 s[58:59], s[58:59], vcc
    s_and_b64 s[58:59], s[58:59], s[46:47]
    s_and_b64 s[58:59], s[58:59], s[96:97]
    s_mov_b64 s[80:81], 0
    /* .Ln_still and .Ln_below only where fg_rho.s says that the light stands still for the whole frame. .Ln_shadow sees to the rest */
    s_mov_b64 s[2:3], exec
    s_bitcmp1_b32 s53, 31
    s_cbranch_scc1 .Ln_still
.Ln_still_back:
    /* Way from its place in N-1 to that at t: from the vectors of both frames, straight without the old one */
    v_max_f32 v25, 0x42000000, v31      /* 32 texels: a turn can cancel the motion, and then all of it is new */
    v_cmp_ge_f32 vcc, v25, v24
    s_and_b64 vcc, vcc, s[58:59]
    v_cndmask_b32 v20, v10, v20, vcc
    v_cndmask_b32 v21, v11, v21, vcc
    v_mul_f32 v24, s86, v10
    v_mul_f32 v25, s86, v11
    v_fmac_f32_e32 v24, s87, v20
    v_fmac_f32_e32 v25, s87, v21
    s_andn2_b64 vcc, s[58:59], vcc
    s_lshl_b32 s43, s53, 1              /* RHO unknown: every one by perspective */
    s_cselect_b64 vcc, vcc, s[58:59]
    s_cbranch_vccnz .Ln_perspective
.Ln_curved:
    s_andn2_b64 s[50:51], s[96:97], s[58:59]
    s_cbranch_scc1 .Ln_hidden
.Ln_hidden_back:
    s_mov_b64 s[48:49], 0
    s_nor_b64 s[98:99], s[96:97], s[92:93]
    s_cbranch_scc1 .Ln_search
.Ln_ready:
    s_lshr_b32 s43, s56, 31             /* a hint of the second kind, or lanes that found nothing? */
    s_or_b32 s43, s43, s44
    s_cbranch_scc1 .Lz_which
    s_bitcmp1_b32 s53, 31
    s_cbranch_scc1 .Ln_below
    v_readfirstlane_b32 s43, v3
    s_cmpk_gt_u32 s43, 0x76f            /* the lowest eighth of the picture */
    s_cbranch_scc1 .Lo_car
.Ln_below_back:
    /* Lanes that move by more than 16 texels and take a picture from N-1 */
    s_or_b64 s[46:47], s[58:59], s[48:49]
    s_and_b64 s[46:47], s[46:47], s[96:97]
    v_cmp_lt_f32 vcc, 0x41800000, v31
    s_and_b64 s[46:47], s[46:47], vcc
    s_cbranch_scc1 .Ln_stands
.Ln_stands_back:

    /* Registers of the last part: v[12:13] = place in N, v[24:25] = place in N-1 (output pixels)
     *   s[46:47], s[30:31] = the sample of N, N-1 is valid     s[50:51] = lanes with a picture of their own
     *   s[32:33] = not verified in both frames                 s[60:61] = background, for the tolerance
     *   s[2:3] = lanes that run fast and show the same surface in N at p: see .Ln_shadow */
    s_mov_b32 s43, 0x3f87ae14           /* 1.06 */
    v_fmaak_f32 v20, s43, v15, 0x399d4952 /* 1.06 * depth(p) + 0.0003 */
    v_cmp_le_f32 vcc, v12, v20
    v_fmaak_f32 v20, s43, v12, 0x399d4952
    v_cmp_le_f32_e64 s[98:99], v15, v20
    s_and_b64 s[98:99], s[98:99], vcc   /* what is over p at t is what is there in N */
    s_and_b64 vcc, vcc, s[94:95]        /* an unchanged pixel stays, unless something nearer covers it */
    s_or_b64 vcc, vcc, s[92:93]
    s_andn2_b64 s[96:97], s[96:97], vcc
    v_cmp_le_f32 vcc, 0x3e99999a, v31
    s_or_b64 vcc, vcc, s[50:51]
    s_and_b64 vcc, vcc, s[96:97]
    s_cbranch_scc0 .Ln_static
    /* THE EDGE OF SOMETHING NEARER. The picture has more pixels than the vectors: a pixel can show the edge of a car while
     * its texel says road, and the curved path ends up to two texels from where the surface was seen. It would go with the
     * road, and leave a line of the colour of the car beside it. .Ln_rim sees to that. First, cheaply: is there anything
     * nearer at all? One texel per lane, spread so that the 64 cover the block and two texels around it, in N and in N-1, and
     * depths that differ inside the block. v[26:27], v[28:29] = place in N and in N-1, in texels from p */
    v_sub_f32 v20, v8, v10              /* a shadow lies on what runs: p shows it in N too, at about its pace. A hand that passes over */
    v_sub_f32 v21, v9, v11              /* the ground is none */
    v_add_f32_e64 v20, |v20|, |v21|
    v_mul_f32 v21, 0.5, v31
    v_cmp_ge_f32 vcc, v21, v20
    v_cmp_lt_f32_e64 s[2:3], 0x42400000, v31
    s_and_b64 s[2:3], s[2:3], vcc
    v_mul_f32_e64 v20, |v10|, 0.25
    v_cmp_ge_f32_e64 vcc, -v11, v20     /* and runs in or out below. In a turn everything goes sideways at one pace, and who stands before an even wall is no shadow */
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_gt_f32 vcc, 0x3d4ccccd, v30   /* none in this block: those that look almost the same standing still, by the older rule (.Ln_light) */
    s_cselect_b64 s[2:3], s[2:3], vcc
    s_cselect_b32 s43, 0, 0x800000      /* bit 23 of the flags says which of the two: the runtime leaves it 0, and only this block sees it */
    s_or_b32 s41, s41, s43
    v_mov_b32 v15, 0x38d1b717           /* 0.0001 */
    v_fmac_f32_e32 v15, 0x3f83d70a, v12 /* 1.03: nearer than this counts */
    v_sub_f32 v26, v24, v10
    v_sub_f32 v27, v25, v11
    v_mov_b32 v28, v24
    v_mov_b32 v29, v25
    v_and_b32 v0, 7, v2
    v_and_b32 v1, 7, v3
    v_cvt_f32_u32 v0, v0
    v_cvt_f32_u32 v1, v1
    v_mov_b32 v7, 0x3f400000            /* 0.75 (x - 3.5) */
    v_fmaak_f32 v0, v0, v7, 0xc0280000
    v_fmaak_f32 v1, v1, v7, 0xc0280000
    v_add_f32 v0, v0, v4
    v_add_f32 v1, v1, v5
    v_add_f32 v6, v0, v28
    v_add_f32 v7, v1, v29
    v_add_f32 v0, v0, v26
    v_add_f32 v1, v1, v27
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    v_cvt_flr_i32_f32 v0, v0
    v_cvt_flr_i32_f32 v1, v1
    image_load v21, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v20, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_ff1_i32_b64 s43, s[96:97]
    v_readlane_b32 s43, v12, s43
    v_subrev_f32 v6, s43, v12
    v_mul_f32 v7, 0x3d75c28f, v12
    v_cmp_gt_f32_e64 s[46:47], |v6|, v7
    s_waitcnt vmcnt(0)
    v_mul_f32 v21, 0x3f733333, v21      /* 0.95: a frame ago the depth was another */
    v_max_f32 v20, v20, v21
    v_cmp_gt_f32 vcc, v20, v15
    s_or_b64 vcc, vcc, s[46:47]
    s_and_b64 vcc, vcc, s[96:97]
    s_cbranch_scc1 .Ln_rim
.Ln_rim_back:
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out: vectors and depth are done */
    s_mov_b64 s[32:33], s[50:51]
    s_mov_b64 s[50:51], s[96:97]
    s_andn2_b64 s[46:47], s[50:51], s[48:49]
    s_or_b64 s[30:31], s[58:59], s[48:49]
    s_and_b64 s[30:31], s[30:31], s[50:51]
    v_cvt_f32_u32 v6, v2
    v_cvt_f32_u32 v7, v3
    v_fma_f32 v12, s82, v26, v6
    v_fma_f32 v13, s83, v27, v7
    v_fma_f32 v24, s82, v28, v6
    v_fma_f32 v25, s83, v29, v7
.Lh_go:
    s_bitcmp1_b32 s41, 0                /* masks, and the sampler does right */
    s_cbranch_scc0 .Lm_no_tap
    s_cmp_eq_u64 s[54:55], 0            /* .Lm_box looks at the four texels one by one */
    s_cbranch_scc1 .Lm_tap
.Lm_no_tap:
    s_and_b32 s43, s41, 0x3ff00         /* s53 is needed below: its lowest byte goes to the top of the flags, which is free without sharpening and depth effect. See .Lv_loop */
    s_cbranch_scc1 .Lv_none
    s_lshl_b32 s43, s53, 24
    s_and_b32 s41, s41, 0xffffff
    s_or_b32 s41, s41, s43
.Lv_none:
    s_mov_b32 s38, 0                    /* pass */
    s_mov_b64 s[34:35], exec            /* lanes where only Guard B can say no */
    s_lshr_b32 s43, s52, 3              /* top_y */
    s_sub_u32 s53, s52, s43             /* bot_y */
    s_sub_u32 s42, s53, s43
    s_mov_b32 s40, 0x3cb43958           /* 0.022 */
    /* s86 = 0.15 where the interface has its lines: the top ninth, five ninths down in the sixth at the right */
    v_readfirstlane_b32 s86, v2
    s_mul_i32 s86, s86, 6
    s_mul_i32 s87, s39, 5
    s_cmp_gt_u32 s86, s87
    s_cselect_b32 s87, 5, 1
    s_mul_i32 s87, s87, s52
    v_readfirstlane_b32 s86, v3
    s_mul_i32 s86, s86, 9
    s_cmp_lt_u32 s86, s87
    s_cselect_b32 s86, 0x3e19999a, 0
    s_cselect_b64 s[60:61], 0, s[32:33] /* there Guard B holds for every lane, also for those with one frame */

    /* From here on the same steps as in the other path: bilinear samples and guards, once per frame */
.Ln_loop:
    v_cvt_f32_u32 v8, s39
    v_cvt_f32_u32 v9, s52
    v_med3_f32 v8, v12, 0, v8
    v_med3_f32 v9, v13, 0, v9
    v_cmp_eq_f32 vcc, v8, v12           /* reject lanes that leave the screen */
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_eq_f32 vcc, v9, v13
    s_and_b64 s[46:47], s[46:47], vcc
    v_cvt_u32_f32 v6, v8                /* x0 */
    v_cvt_u32_f32 v7, v9                /* y0 */
    s_cmp_lg_u32 s38, 0
    s_cbranch_scc1 .Ln_src
    v_mov_b32 v0, v6                    /* warped source for RCAS/DoF */
    v_mov_b32 v1, v7
.Ln_src:
    v_fract_f32 v4, v8                  /* fx */
    v_fract_f32 v5, v9                  /* fy */
    image_load v[20:22], v[6:7], s[4:11]  dmask:0x7 dim:SQ_RSRC_IMG_2D /* c00 */
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_src              /* the masks know what is drawn on the screen */
    image_load v[27:29], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* same texel, other frame: for Guard B */
    /* Guard C: what is drawn at the bottom left, and the reticle */
    v_lshl_add_u32 v15, v7, 16, v6      /* both in one, also for .Ln_letter and .Ln_box */
    v_pk_sub_u16 v8, v15, s54
    v_pk_sub_u16 v8, v8, s55 clamp
    v_cmp_ne_u32 vcc, 0, v8
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_lt_u32_e64 s[90:91], s42, v7  /* the bottom quarter */
    v_pk_sub_u16 v8, v15, s62
    v_pk_sub_u16 v8, v8, s63 clamp
    v_cmp_ne_u32 vcc, 0, v8
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_lt_u32_e64 s[48:49], s53, v7  /* HUD strips, for Guard B */
    v_cmp_gt_u32_e64 s[58:59], s43, v7
.Lm_src_back:
    v_mov_b32 v8, v6
    v_add_nc_u32 v6, 1, v6
    image_load v[12:14], v[6:7], s[4:11]  dmask:0x7 dim:SQ_RSRC_IMG_2D /* c10 */
    v_add_nc_u32 v7, 1, v7
    image_load v[9:11], v[6:7], s[4:11]   dmask:0x7 dim:SQ_RSRC_IMG_2D /* c11 */
    v_mov_b32 v6, v8
    image_load v[6:8], v[6:7], s[4:11]    dmask:0x7 dim:SQ_RSRC_IMG_2D /* c01 */
    v_mov_b32 v15, v15                  /* a VALU between the load and the new T#: gfx1013 hazard */
    s_load_dwordx8 s[4:11],  s[0:1], 0x20 glc dlc /* T# prev and T# curr change places for the second pass */
    s_load_dwordx8 s[12:19], s[0:1], 0x00 glc dlc
    s_waitcnt vmcnt(0) lgkmcnt(0)
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_sample
    /* Guard B: texel unchanged between frames = HUD, never smear it. Where the picture comes from one frame
     * only, or is not verified, just the bottom quarter (subtitles) and bright texels at the top count as such. */
    s_and_b64 s[34:35], s[34:35], s[46:47]
    v_sub_f32 v27, v27, v20
    v_sub_f32 v28, v28, v21
    v_sub_f32 v29, v29, v22
    v_add_f32_e64 v30, |v27|, |v28|
    v_add_f32_e64 v30, v30, |v29|       /* change of this texel standing still, also for the overlay test */
    v_cmp_lt_f32_e64 s[92:93], 0.5, v21
    s_and_b64 vcc, s[92:93], s[48:49]
    s_or_b64 vcc, vcc, s[58:59]
    v_mov_b32 v27, s40
    v_cndmask_b32 v27, 0x3bc49ba6, v27, vcc /* 0.022 in the strips, 0.006 elsewhere */
    v_cmp_gt_f32 vcc, v27, v30
    s_bcnt1_i32_b64 s92, vcc            /* three in the block: by chance */
    s_cmp_gt_u32 s92, 3
    s_cselect_b64 vcc, vcc, 0
    s_cselect_b32 s87, s86, 0           /* a line there? Then all lanes ask .Ln_letter */
    v_cmp_gt_f32_e64 s[92:93], 0x42400000, v31
    s_and_b64 vcc, vcc, s[92:93]
    s_orn2_b64 vcc, s[60:61], vcc
    s_and_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[80:81], s[32:33], s[46:47]
    s_cbranch_scc0 .Ln_lerp
    v_cmp_gt_f32 vcc, 0x3dcccccd, v30
    s_and_b64 s[80:81], s[80:81], vcc   /* hardly changed: flat road, or a letter and its shadow? See .Ln_letter */
    /* Bright ones only: a dark road that runs in from below is the same in both pictures along thin lines, and became a chequer.
     * The box of the subtitles has its own rules */
    v_cmp_gt_f32 vcc, s40, v30
    s_or_b64 s[58:59], s[58:59], s[90:91]
    v_cmp_lt_f32_e64 s[92:93], 0.5, v21
    s_and_b64 s[90:91], s[92:93], s[58:59]
    s_and_b64 vcc, vcc, s[90:91]
    v_cmp_gt_f32_e64 s[92:93], 0x42400000, v31
    s_and_b64 vcc, vcc, s[92:93]
    s_and_b64 vcc, vcc, s[80:81]
    s_andn2_b64 s[46:47], s[46:47], vcc
    s_andn2_b64 s[80:81], s[80:81], vcc
.Ln_lerp:
    v_max3_f32 v27, v21, v13, v10       /* the brightest of the four, for .Ln_box */
    v_max_f32 v27, v27, v7
    v_sub_f32 v12, v12, v20
    v_sub_f32 v13, v13, v21
    v_sub_f32 v14, v14, v22
    v_fmac_f32_e32 v20, v4, v12
    v_fmac_f32_e32 v21, v4, v13
    v_fmac_f32_e32 v22, v4, v14
    v_sub_f32 v9, v9, v6
    v_sub_f32 v10, v10, v7
    v_sub_f32 v11, v11, v8
    v_fmac_f32_e32 v6, v4, v9
    v_fmac_f32_e32 v7, v4, v10
    v_fmac_f32_e32 v8, v4, v11
    v_sub_f32 v6, v6, v20
    v_sub_f32 v7, v7, v21
    v_sub_f32 v8, v8, v22
    v_fmac_f32_e32 v20, v5, v6
    v_fmac_f32_e32 v21, v5, v7
    v_fmac_f32_e32 v22, v5, v8
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_box
    s_cmp_lg_u32 s87, 0
    s_cselect_b64 s[80:81], s[46:47], s[80:81]
    s_or_b32 s92, s101, s103
    s_cbranch_scc1 .Ln_box
.Ln_box_back:
    s_cmp_lg_u64 s[80:81], 0
    s_cbranch_scc1 .Ln_letter
.Ln_letter_back:
    v_readfirstlane_b32 s90, v3         /* the row: s3 is half of a mask here */
    s_cmpk_lt_u32 s90, 1200
    s_cbranch_scc0 .Lv_loop
.Lv_loop_back:
    s_cmp_lg_u32 s38, 0
    s_cbranch_scc1 .Ln_sampled
    s_mov_b32 s38, 1
    s_bitcmp1_b32 s62, 31
    s_cselect_b64 s[104:105], s[102:103], s[104:105]
    v_mov_b32 v12, v24
    v_mov_b32 v13, v25
    v_mov_b32 v24, v20                  /* v[24:26] = curr_bi */
    v_mov_b32 v25, v21
    v_mov_b32 v26, v22
    v_mov_b32 v23, v30
    s_mov_b64 s[28:29], s[46:47]
    s_mov_b64 s[46:47], s[30:31]
    s_branch .Ln_loop
.Ln_sampled:                            /* v[20:22] = prev_bi, s[28:29] = curr_ok, s[46:47] = prev_ok */
    v_sub_f32 v12, v24, v20
    v_sub_f32 v13, v25, v21
    v_sub_f32 v14, v26, v22
    v_add_f32_e64 v28, |v12|, |v13|
    v_add_f32_e64 v28, v28, |v14|       /* |curr_bi - prev_bi| */
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_both
    /* Soft edges and shadows of text on the screen: see the other path. A few lanes along the edge of a passing
     * object also look like that: there it takes half of the block */
    v_fmaak_f32 v27, 0.5, v28, 0xbca3d70a
    v_max_f32 v10, v23, v30
    v_cmp_lt_f32 vcc, v10, v27
    s_andn2_b64 vcc, vcc, s[32:33]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 31
    s_cselect_b64 s[98:99], exec, s[98:99]
    s_and_b64 vcc, vcc, s[98:99]
    s_andn2_b64 s[28:29], s[28:29], vcc
    s_andn2_b64 s[46:47], s[46:47], vcc
.Lm_soft:
    /* Flat sky or wall also looks unchanged to Guard B: background when both samples and prev(p) agree */
    v_cmp_gt_f32 vcc, 0x3d4ccccd, v28   /* 0.05 */
    s_and_b64 vcc, vcc, s[34:35]
    s_and_b64 s[48:49], s[28:29], s[46:47]
    s_andn2_b64 s[48:49], vcc, s[48:49]
    s_cbranch_scc1 .Ln_rescue
.Ln_rescued:
    s_andn2_b64 s[30:31], s[46:47], s[28:29] /* only the previous frame is valid */
    /* Weight of curr_bi: t. Both samples show the same point, so what differs is the light. Above 0.3 it is
     * another object after all: fade to the nearer frame */
    v_mov_b32 v29, s85
    v_cmp_le_f32 vcc, 0x3e800000, v28
    s_and_b64 vcc, vcc, s[50:51]
    s_cbranch_scc1 .Ln_soft
.Ln_weighted:
    /* Shadow or light that stands still on the screen over a road that runs: curr(p) */
    s_and_b64 s[2:3], s[2:3], s[50:51]
    s_mov_b64 s[48:49], 0
    s_cbranch_scc1 .Ln_shadow
.Ln_shadowed:
    /* Lanes the warp cannot explain: moving and not matching between both frames. Fewer than 24: done */
    s_and_b64 s[58:59], s[28:29], s[46:47]
    v_cmp_gt_f32 vcc, 0x3dcccccd, v28   /* 0.10 */
    s_and_b64 vcc, vcc, s[58:59]
    s_andn2_b64 vcc, s[50:51], vcc
    s_bcnt1_i32_b64 s43, vcc
    s_mov_b32 s80, 48
    s_cmp_gt_u32 s43, 23
    s_cbranch_scc1 .Ln_vote
.Ln_voted:
    s_cmp_lt_u32 s85, 0.5
    s_cbranch_scc1 .Ln_early
.Ln_early_back:
    s_andn2_b64 vcc, s[28:29], s[48:49] /* curr_ok */
    s_and_b64 s[46:47], s[46:47], vcc   /* both */
    v_cndmask_b32 v0, v2, v0, vcc
    v_cndmask_b32 v1, v3, v1, vcc
    v_cndmask_b32_e64 v30, 1.0, v29, s[46:47] /* the share of N: w with both, all or nothing with one. v[12:14] = curr_bi - prev_bi, whoever changes one of them */
    v_cndmask_b32 v30, 0, v30, vcc
    v_fma_f32 v12, v30, v12, v20
    v_fma_f32 v13, v30, v13, v21
    v_fma_f32 v14, v30, v14, v22
    s_or_b64 vcc, vcc, s[30:31]
    v_cndmask_b32 v16, v16, v12, vcc
    v_cndmask_b32 v17, v17, v13, vcc
    v_cndmask_b32 v18, v18, v14, vcc
    v_cmp_gt_f32 vcc, 0x3e800000, v29
    s_and_b64 s[48:49], vcc, s[46:47]
    s_or_b64 s[48:49], s[48:49], s[30:31] /* no RCAS where the previous frame dominates */
    s_bitcmp1_b32 s89, 0
    s_cbranch_scc1 .Lstore_post
    /* Letters, icons, bars: what the block shows may not leave the range of the two real pictures at p. A pixel that is the same in both
     * stays exactly that, and the soft edge of a letter cannot jump out: nothing there can come and go 30 times a second */
.Ln_fixed:
    s_waitcnt lgkmcnt(0)
    image_load v[4:6], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D /* curr(p) */
    image_load v[7:9], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    v_mov_b32 v13, 0x3c23d70a                /* 0.01 */
    s_waitcnt vmcnt(0)
    v_min_f32 v10, v4, v7
    v_max_f32 v11, v4, v7
    v_sub_f32 v10, v10, v13
    v_add_f32 v11, v11, v13
    v_med3_f32 v16, v16, v10, v11
    v_min_f32 v10, v5, v8
    v_max_f32 v11, v5, v8
    v_sub_f32 v10, v10, v13
    v_add_f32 v11, v11, v13
    v_med3_f32 v17, v17, v10, v11
    v_min_f32 v10, v6, v9
    v_max_f32 v11, v6, v9
    v_sub_f32 v10, v10, v13
    v_add_f32 v11, v11, v13
    v_med3_f32 v18, v18, v10, v11
    s_branch .Lstore_post

    /* ---------------- what only some blocks need ---------------- */

.Lm_at_p:                               /* with masks. What N's covers at p belongs to the screen. Only the road under the box of the subtitles goes on moving: s[54:55] = lanes
                                         * under it by the mask and by its place, with no letter near. The place alone may be wrong, and then they stay as well */
    s_bitset0_b32 s54, 31
    s_lshr_b32 s43, s3, 6
    s_mul_i32 s43, s43, 240
    s_lshr_b32 s46, s2, 6
    s_lshl2_add_u32 s43, s46, s43
    s_lshr_b32 s46, s43, 1              /* does something come here from far away? A half word for every 64x64 pixels, see .Lz_look */
    s_and_b32 s46, s46, -4
    s_add_u32 s46, s46, 0x8fe9a0
    s_load_dword s56, s[100:101], s46 glc dlc
    s_mov_b32 s47, 0
    s_cmp_eq_u32 s63, 0
    s_cbranch_scc1 .Li_none
    s_add_u32 s43, s43, 0xfd400         /* the hint of the tile: fg_inter_pre.s */
    s_load_dword s47, s[100:101], s43 glc dlc
    s_sub_u32 s46, s2, 0x6c8            /* what goes as one piece: the reticle, up to 184 pixels from the middle of the screen, */
    s_cmpk_lt_u32 s46, 0x170
    s_cbranch_scc1 .Lg_middle
    s_cmpk_lt_u32 s2, 0x29c              /*   and the inside of the map */
    s_cbranch_scc1 .Lg_corner
.Li_none:
    v_lshrrev_b32 v6, 2, v3
    v_lshrrev_b32 v7, 3, v2
    v_mad_u32_u24 v6, v6, 0x1e0, v7
    v_lshlrev_b32 v6, 2, v6
    global_load_dword v6, v6, s[100:101]
    s_mov_b64 s[104:105], s[100:101]
    v_and_b32 v7, 7, v2
    v_lshl_add_u32 v7, v3, 3, v7
    s_waitcnt vmcnt(0) lgkmcnt(0)
    s_cmp_lg_u32 s56, 0
    s_cbranch_scc1 .Lz_half
.Lz_half_back:
    v_bfe_u32 v6, v6, v7, 1
    s_and_b32 s46, s3, 32
    s_lshr_b32 s46, s46, 1
    s_lshr_b32 s47, s47, s46
    s_and_b32 s47, s47, 0xffff
    s_cbranch_scc1 .Li_at_p
.Li_at_p_back:
    s_cmp_eq_u32 s54, 0x70007000        /* there is none, see above .Ln_corner */
    s_cbranch_scc1 .Lm_no_box
    v_lshl_add_u32 v24, v3, 16, v2
    v_pk_sub_u16 v24, v24, s54
    v_pk_sub_u16 v24, v24, s55 clamp
    v_max_f32_dpp v25, v17, v17 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v25, v25, v25 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_cmp_ne_u32_e64 s[92:93], 0, v6
    v_cmp_eq_u32_e64 s[54:55], 0, v24
    v_cmp_gt_f32 vcc, 0x3ef0a3d7, v25   /* 0.47, as in .Ln_box */
    s_and_b64 s[54:55], s[54:55], s[92:93]
    s_and_b64 s[54:55], s[54:55], vcc
    s_cbranch_scc0 .Lm_at_p_back
    v_mov_b32 v7, v3                    /* the soft edge of a letter: another block or quad may have the letter. Two pixels to every side */
    v_add_nc_u32 v6, 2, v2
    image_load v24, v[6:7], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, -2, v2
    image_load v25, v[6:7], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, v2
    v_add_nc_u32 v7, 2, v3
    image_load v28, v[6:7], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v7, -2, v3
    image_load v29, v[6:7], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_max3_f32 v24, v24, v25, v28
    v_max_f32 v24, v24, v29
    v_cmp_gt_f32 vcc, 0x3ef0a3d7, v24
    s_and_b64 s[54:55], s[54:55], vcc
    s_andn2_b64 s[92:93], s[92:93], s[54:55]
    s_branch .Lm_at_p_back
.Lm_tap:                                /* the samples of N and N-1 with one bilinear read each, and the words of both masks, all at once. Then as behind .Ln_loop: s[28:29], s[46:47] =
                                         * the sample is valid and touches no interface of its own frame, s[86:87] = thrown out in N, s[34:35] = neither was */
    v_cvt_f32_u32 v8, s39
    v_cvt_f32_u32 v9, s52
    v_med3_f32 v10, v24, 0, v8
    v_med3_f32 v11, v25, 0, v9
    v_med3_f32 v8, v12, 0, v8
    v_med3_f32 v9, v13, 0, v9
    v_cmp_eq_f32 vcc, v8, v12           /* reject lanes that leave the screen */
    s_and_b64 s[28:29], s[46:47], vcc
    v_cmp_eq_f32 vcc, v9, v13
    s_and_b64 s[28:29], s[28:29], vcc
    v_cmp_eq_f32_e64 s[58:59], v10, v24
    v_cmp_eq_f32 vcc, v11, v25
    s_and_b64 s[58:59], s[58:59], vcc   /* the place in N-1 is on the screen, whatever .Ln_visible thinks of it: for .Ln_shadow */
    s_and_b64 s[46:47], s[30:31], s[58:59]
    v_cvt_u32_f32 v0, v8                /* warped source for RCAS/DoF */
    v_cvt_u32_f32 v1, v9
    v_cvt_u32_f32 v4, v10
    v_cvt_u32_f32 v5, v11
    v_add_f32 v8, 0.5, v8
    v_add_f32 v9, 0.5, v9
    v_add_f32 v10, 0.5, v10
    v_add_f32 v11, 0.5, v11
    s_mov_b64 s[72:73], 0x8012          /* the sampler, in the place of the depth of N-1, which nobody needs any more with masks: texels as coordinates, to the edge */
    s_mov_b64 s[74:75], 0x500000        /* and not beyond; bilinear */
    image_sample_lz v[24:26], v[8:9], s[4:11], s[72:75] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_sample_lz v[20:22], v[10:11], s[12:19], s[72:75] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_lshrrev_b32 v6, 2, v1
    v_lshrrev_b32 v7, 3, v0
    v_mad_u32_u24 v6, v6, 0x1e0, v7
    v_lshlrev_b32 v6, 2, v6
    global_load_dword v6, v6, s[100:101]
    v_lshrrev_b32 v7, 2, v5
    v_lshrrev_b32 v12, 3, v4
    v_mad_u32_u24 v7, v7, 0x1e0, v12
    v_lshlrev_b32 v7, 2, v7
    global_load_dword v7, v7, s[102:103]
    v_and_b32 v12, 7, v0
    v_lshl_add_u32 v12, v1, 3, v12
    v_and_b32 v13, 7, v4
    v_lshl_add_u32 v13, v5, 3, v13
    s_mov_b64 s[90:91], s[4:5]          /* T# prev and T# curr change places, as after the loop. Only the address: the daemon writes the other six words alike for both */
    s_mov_b64 s[4:5], s[12:13]
    s_mov_b64 s[12:13], s[90:91]
    s_waitcnt vmcnt(0)
    v_bfe_u32 v6, v6, v12, 1
    v_cmp_eq_u32 vcc, 0, v6
    s_andn2_b64 s[86:87], s[28:29], vcc
    s_and_b64 s[28:29], s[28:29], vcc
    v_bfe_u32 v7, v7, v13, 1
    v_cmp_eq_u32 vcc, 0, v7
    s_andn2_b64 s[80:81], s[46:47], vcc /* thrown out in N-1 */
    s_and_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[58:59], s[58:59], vcc
    s_and_b64 s[34:35], s[28:29], s[46:47]
    s_mov_b32 s38, 0
    s_or_b64 vcc, s[80:81], s[86:87]
    s_cbranch_scc1 .La_fill
/* THE LIGHT THAT STANDS STILL ON THE SCREEN, .Lr_darker of the small pass: every sample gets the light of the row where it is shown. Only in the lower part; */
.Lv_tap:                                /* only where something runs: with both samples what is too dark in one is too light in the other. From 48 texels on */
    v_readfirstlane_b32 s90, v3         /* the row: s3 is half of a mask here */
    s_cmpk_lt_u32 s90, 1200             /* always, because .Ln_shadow looks at the difference, and from 20 on where a lane has one sample */
    s_cbranch_scc1 .Ln_sampled
    s_and_b32 s90, s53, 0xff
    s_cbranch_scc0 .Ln_sampled
    v_cmp_lt_f32 vcc, 0x42400000, v31
    v_cmp_lt_f32_e64 s[90:91], 0x41a00000, v31
    s_andn2_b64 s[90:91], s[90:91], s[34:35]
    s_or_b64 vcc, vcc, s[90:91]
    s_cbranch_scc0 .Ln_sampled
    v_cvt_f32_ubyte0 v4, s53
    v_cvt_f32_u32 v5, v3
    v_mul_f32 v5, v5, v4
    s_mov_b32 s90, 0x36000000           /* 2^-19 */
    s_mov_b32 s91, 0x41000000           /* 8: black stays black, the numbers of the picture are not light */
    s_mov_b32 s43, 0x46c80000           /* 25600 */
    v_fma_f32 v9, v9, v4, -v5          /* rows between the sample and p */
    v_mul_f32_e64 v8, s91, v25 clamp
    v_mul_f32 v9, v9, v8
    v_med3_f32 v9, v9, s43, -s43      /* at most 50 of 1023, whatever was measured */
    v_fmac_f32_e32 v24, s90, v9
    v_fmac_f32_e32 v25, s90, v9
    v_fmac_f32_e32 v26, s90, v9
    v_fma_f32 v11, v11, v4, -v5          /* rows between the sample and p */
    v_mul_f32_e64 v8, s91, v21 clamp
    v_mul_f32 v11, v11, v8
    v_med3_f32 v11, v11, s43, -s43      /* at most 50 of 1023, whatever was measured */
    v_fmac_f32_e32 v20, s90, v11
    v_fmac_f32_e32 v21, s90, v11
    v_fmac_f32_e32 v22, s90, v11
    s_branch .Ln_sampled
.Lv_loop:                               /* the same without the sampler, one picture at a time: v15 has the row */
    s_lshr_b32 s90, s41, 24
    s_cbranch_scc0 .Lv_loop_back
    s_and_b32 s90, s41, 0x3ff00
    s_cbranch_scc1 .Lv_loop_back
    v_lshrrev_b32 v9, 16, v15
    v_cvt_f32_u32 v9, v9
    v_cvt_f32_ubyte3 v4, s41
    v_cvt_f32_u32 v5, v3
    v_mul_f32 v5, v5, v4
    s_mov_b32 s90, 0x36000000           /* 2^-19 */
    s_mov_b32 s91, 0x41000000           /* 8: black stays black, the numbers of the picture are not light */
    s_mov_b32 s92, 0x46c80000           /* 25600 */
    v_fma_f32 v9, v9, v4, -v5          /* rows between the sample and p */
    v_mul_f32_e64 v8, s91, v21 clamp
    v_mul_f32 v9, v9, v8
    v_med3_f32 v9, v9, s92, -s92      /* at most 50 of 1023, whatever was measured */
    v_fmac_f32_e32 v20, s90, v9
    v_fmac_f32_e32 v21, s90, v9
    v_fmac_f32_e32 v22, s90, v9
    s_branch .Lv_loop_back
.Lm_no_box:
    v_cmp_ne_u32_e64 s[92:93], 0, v6
    s_mov_b64 s[54:55], 0
    s_cmp_eq_u64 s[92:93], -1
    s_cbranch_scc0 .Lm_at_p_back
    s_cmpk_eq_u32 s2, 1600              /* .Ln_probe is asked in this column: with a menu over all of the screen the daemon must read the vector of now, not an old one */
    s_cbranch_scc1 .Lm_at_p_back
    s_branch .Lonly_curr                /* nothing but interface: N as it is, or .Lg_map */
.Lg_middle:                             /* did the reticle grow, shrink or go aside, and does this block touch it (N's or that of N-1)? fg_inter_pre.s */
    s_add_u32 s46, s3, 0xfffffc80
    s_cmpk_gt_u32 s46, 0x16f
    s_cbranch_scc1 .Li_none
    s_mov_b32 s46, 0x8fe910
    s_load_dwordx2 s[44:45], s[100:101], s46 glc dlc
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Li_none
    s_cmp_eq_u32 s45, s44               /* it stands still */
    s_cbranch_scc1 .Li_none
    s_and_b32 s43, s44, 0xff            /* as far to the right as to the left, within 12 pixels: a prompt that comes by is not */
    s_bfe_u32 s46, s44, 0x80008
    s_sub_u32 s90, s43, s46
    s_add_u32 s90, s90, 12
    s_cmp_gt_u32 s90, 24
    s_cbranch_scc1 .Li_none
    s_max_u32 s90, s43, s46
    s_cmpk_gt_u32 s90, 0xb8              /* it goes on beyond the 192 that were looked at */
    s_cbranch_scc1 .Li_none
    s_add_u32 s90, s43, s46             /* and about as far down: the wide part of a text below or above is not */
    s_bfe_u32 s91, s44, 0x80010
    s_lshl_b32 s91, s91, 1
    s_sub_u32 s90, s91, s90
    s_add_u32 s90, s90, 64
    s_cmpk_gt_u32 s90, 128
    s_cbranch_scc1 .Li_none
    s_add_u32 s43, s43, s46             /* and not more than a third larger or smaller: a point that becomes a ring is another thing */
    s_and_b32 s46, s45, 0xff
    s_bfe_u32 s90, s45, 0x80008
    s_add_u32 s46, s46, s90
    s_lshl_b32 s90, s43, 2
    s_mul_i32 s91, s46, 3
    s_cmp_lt_u32 s90, s91
    s_cbranch_scc1 .Li_none
    s_lshl_b32 s90, s46, 2
    s_mul_i32 s91, s43, 3
    s_cmp_lt_u32 s90, s91
    s_cbranch_scc1 .Li_none
    s_bfe_u32 s43, s44, 524288
    s_bfe_u32 s46, s45, 524288
    s_max_u32 s43, s43, s46
    s_bfe_u32 s46, s44, 524296
    s_bfe_u32 s90, s45, 524296
    s_max_u32 s46, s46, s90
    s_add_u32 s43, s43, s46
    s_add_u32 s43, s43, 12
    s_add_u32 s46, s46, s2
    s_add_u32 s46, s46, 0xfffff88a
    s_cmp_ge_u32 s46, s43
    s_cbranch_scc1 .Li_none
    s_bfe_u32 s43, s44, 524304
    s_bfe_u32 s46, s45, 524304
    s_max_u32 s43, s43, s46
    s_bfe_u32 s46, s44, 524312
    s_bfe_u32 s90, s45, 524312
    s_max_u32 s46, s46, s90
    s_add_u32 s43, s43, s46
    s_add_u32 s43, s43, 12
    s_add_u32 s46, s46, s3
    s_add_u32 s46, s46, 0xfffffbd2
    s_cmp_ge_u32 s46, s43
    s_cbranch_scc1 .Li_none
    s_bitset1_b32 s62, 17
    s_mov_b32 s47, -1                   /* to .Li_at_p: all of the interface leaves, and .Lg_ring draws it */
    s_branch .Li_none
.Lg_corner:
    s_sub_u32 s46, s3, 0x6e8
    s_cmpk_gt_u32 s46, 0x14f
    s_cbranch_scc1 .Li_none
    s_bitset1_b32 s62, 18
    s_branch .Li_none
.Li_at_p:                               /* Something moves around here. s47 = the way that the tile asks to try, x and y, a signed byte each; s63 = the hint of the block; v6 = interface of N at p.
                                         * Uses v10 to v12, v28 to v31, s43 to s47, s[90:95] */
    s_mul_i32 s46, s3, 240              /* 480 dwords a row, s2 and s3 are pixels */
    s_lshr_b32 s43, s2, 1
    s_add_u32 s46, s46, s43
    s_add_u32 s46, s46, 0x880000
    s_load_dword s63, s[100:101], s46 glc dlc
    s_cmpk_eq_u32 s47, 0x8080           /* a crown of leaves, no interface */
    s_cbranch_scc1 .Lh_leaves
.Lh_leaves_not:
    s_sext_i32_i8 s43, s47
    s_bfe_i32 s45, s47, 0x80008
    v_add_nc_u32 v28, s43, v2           /* the place of p's texel in N-1, if it went that way */
    v_add_nc_u32 v29, s45, v3
    v_lshrrev_b32 v12, 2, v3
    v_lshrrev_b32 v10, 3, v2
    v_mad_u32_u24 v12, v12, 0x1e0, v10
    v_lshlrev_b32 v12, 2, v12
    global_load_dword v12, v12, s[102:103]
    image_load v[28:30], v[28:29], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_sub_f32 v11, v16, v20             /* the cost of standing still */
    v_sub_f32 v31, v17, v21
    v_add_f32_e64 v11, |v11|, |v31|
    v_sub_f32 v31, v18, v22
    v_add_f32_e64 v11, v11, |v31|
    v_cmp_ne_u32_e64 s[92:93], 0, v6
    s_waitcnt vmcnt(0) lgkmcnt(0)
    v_lshrrev_b32 v12, v7, v12
    v_and_b32 v12, 1, v12
    v_cmp_ne_u32_e64 s[90:91], 0, v12
    s_and_b32 s43, s62, 0x60000
    s_bitcmp1_b32 s62, 17
    s_cselect_b32 s63, 0x10000, s63
    s_pack_ll_b32_b16 s62, s63, 0x8001  /* for .Li_over: there are masks, there is something, and what arrives */
    s_or_b32 s62, s62, s43
    s_lshr_b32 s43, s63, 16
    s_mov_b32 s63, s47                  /*   and the way to try */
    s_mov_b64 s[46:47], s[92:93]        /* a sure tile: all its interface leaves */
    s_cmp_lg_u32 s43, 0
    s_cbranch_scc1 .Li_leaves
    /* Pixel by pixel, what the way explains better than standing still does. Of two that explain nothing it stays: the map by itself changes inside.
     * But where N-1 had no interface it goes, a digit that changed */
    v_sub_f32 v28, v16, v28
    v_sub_f32 v29, v17, v29
    v_sub_f32 v30, v18, v30
    v_add_f32_e64 v28, |v28|, |v29|
    v_add_f32_e64 v28, v28, |v30|
    v_min_f32 v11, 0.5, v11
    v_cndmask_b32_e64 v11, 4.0, v11, s[90:91]
    v_min_f32 v28, 0.5, v28
    v_cmp_ge_f32_e64 s[46:47], v28, v11
    v_cmp_gt_f32 vcc, 0x3d23d70a, v11
    s_or_b64 s[46:47], s[46:47], vcc
    s_andn2_b64 s[46:47], s[92:93], s[46:47]
    /* Inside of one colour both explain it. Then it goes with the block, if that holds more that goes than that surely stands */
    s_and_b64 s[44:45], s[92:93], vcc
    v_cmp_lt_f32 vcc, 0x3e19999a, v28   /* 0.15 */
    s_and_b64 vcc, vcc, s[44:45]
    s_andn2_b64 s[44:45], s[44:45], vcc
    s_bcnt1_i32_b64 s43, vcc
    s_lshl_b32 s43, s43, 1
    s_bcnt1_i32_b64 s94, s[46:47]
    s_cmp_gt_u32 s94, s43
    s_cselect_b64 s[44:45], s[44:45], 0
    s_or_b64 s[46:47], s[46:47], s[44:45]
.Li_leaves:
    /* It leaves. The world is what counts at p, and all that is asked of N's pixel here: that of N-1, if nothing of the interface was there either, else that
     * of a neighbour. Where the world moves, it comes from its own places in both pictures, as everywhere */
    s_mov_b64 vcc, s[46:47]
    v_cndmask_b32_e64 v6, v6, 0, vcc
    v_cndmask_b32 v16, v16, v20, vcc
    v_cndmask_b32 v17, v17, v21, vcc
    v_cndmask_b32 v18, v18, v22, vcc
    s_andn2_b64 s[92:93], s[92:93], s[46:47]
    s_and_b64 s[46:47], s[46:47], s[90:91] /* covered in both */
    s_or_b64 vcc, s[46:47], s[92:93]
    s_andn2_b64 vcc, exec, vcc
    s_ff1_i32_b64 s43, vcc
    s_cbranch_vccz .Li_at_p_back
    s_andn2_b64 vcc, exec, s[46:47]
    v_readlane_b32 s45, v16, s43
    v_cndmask_b32 v16, s45, v16, vcc
    v_readlane_b32 s45, v17, s43
    v_cndmask_b32 v17, s45, v17, vcc
    v_readlane_b32 s45, v18, s43
    v_cndmask_b32 v18, s45, v18, vcc
    s_branch .Li_at_p_back
.Li_over:                               /* what arrives */
    s_waitcnt lgkmcnt(0)                /* .Lnew may have asked for the same registers with N and N-1 changed about (.Lm_static_back), and scalar loads may come back in any order */
    s_load_dwordx8 s[4:11], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0x20 glc dlc
    s_bitcmp1_b32 s62, 17
    s_cbranch_scc1 .Lg_ring
    s_bitcmp1_b32 s62, 18
    s_cbranch_scc1 .Lg_map
.Lg_map_back:
    s_mov_b64 s[46:47], 0
    s_waitcnt vmcnt(0) lgkmcnt(0)
    s_and_b32 s62, s62, 0xffff
    s_cbranch_scc0 .Li_perhaps
    /* The pixel of N where it comes from, if that is interface and its tile goes the same way (within 6 pixels: the parts of a label may differ by one or two) */
    s_and_b32 s43, s62, 0xff
    s_sub_u32 s43, 128, s43
    v_add_nc_u32 v4, s43, v2
    s_lshr_b32 s43, s62, 8
    s_sub_u32 s43, 128, s43
    v_add_nc_u32 v5, s43, v3
    v_med3_i32 v4, v4, 0, s39
    v_med3_i32 v5, v5, 0, s52
    v_lshrrev_b32 v8, 2, v5
    v_lshrrev_b32 v10, 3, v4
    v_mad_u32_u24 v8, v8, 0x1e0, v10
    v_lshlrev_b32 v8, 2, v8
    global_load_dword v8, v8, s[100:101]
    v_lshrrev_b32 v9, 3, v5
    v_mad_u32_u24 v9, v9, 0x1e0, v10
    v_lshlrev_b32 v9, 2, v9
    v_add_nc_u32 v9, 0x880000, v9
    global_load_dword v9, v9, s[100:101]
    image_load v[12:14], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_and_b32 v10, 7, v4
    v_lshl_add_u32 v10, v5, 3, v10
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v8, v10, v8
    v_and_b32 v8, 1, v8
    v_cmp_ne_u32_e64 s[46:47], 0, v8
    v_lshrrev_b32 v9, 16, v9
    v_sad_u8 v9, v9, s62, 0
    v_cmp_gt_u32 vcc, 7, v9
    s_and_b64 vcc, s[46:47], vcc
    s_mov_b64 s[46:47], vcc
    v_cndmask_b32 v16, v16, v12, vcc
    v_cndmask_b32 v17, v17, v13, vcc
    v_cndmask_b32 v18, v18, v14, vcc
    v_cndmask_b32 v0, v0, v4, vcc
    v_cndmask_b32 v1, v1, v5, vcc
    s_andn2_b64 s[48:49], s[48:49], vcc
.Li_perhaps:                            /* A tile near that could not tell. The interface of N where the way to try comes from (v[4:5]) arrives, unless it stands still.
                                         * Inside of one colour both look right: see .Li_at_p. A sure tile knows better */
    s_sext_i32_i8 s43, s63
    s_bfe_i32 s63, s63, 0x80008
    v_cvt_f32_i32 v4, s43
    v_cvt_f32_i32 v5, s63
    v_mul_f32_e64 v4, -s84, v4
    v_mul_f32_e64 v5, -s84, v5
    v_cvt_rpi_i32_f32 v4, v4
    v_cvt_rpi_i32_f32 v5, v5
    v_sub_nc_u32 v4, v2, v4
    v_sub_nc_u32 v5, v3, v5
    v_med3_i32 v4, v4, 0, s39
    v_med3_i32 v5, v5, 0, s52
    v_lshrrev_b32 v10, 2, v5
    v_lshrrev_b32 v11, 3, v4
    v_mad_u32_u24 v10, v10, 0x1e0, v11
    v_lshlrev_b32 v10, 2, v10
    v_lshrrev_b32 v12, 3, v5
    v_mad_u32_u24 v12, v12, 0x1e0, v11
    v_lshlrev_b32 v12, 2, v12
    v_add_nc_u32 v12, 0x880000, v12
    global_load_dword v12, v12, s[100:101]
    global_load_dword v11, v10, s[102:103]
    global_load_dword v10, v10, s[100:101]
    v_lshrrev_b32 v8, 2, v3
    v_lshrrev_b32 v9, 3, v2
    v_mad_u32_u24 v8, v8, 0x1e0, v9
    v_lshlrev_b32 v8, 2, v8
    global_load_dword v8, v8, s[100:101]
    v_and_b32 v14, 7, v2
    v_lshl_add_u32 v14, v3, 3, v14
    v_and_b32 v15, 7, v4
    v_lshl_add_u32 v15, v5, 3, v15
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v10, v15, v10
    v_and_b32 v10, 1, v10
    v_cmp_ne_u32_e64 s[60:61], 0, v10
    v_lshrrev_b32 v11, v15, v11
    v_and_b32 v11, 1, v11
    v_cmp_ne_u32_e64 s[90:91], 0, v11
    v_lshrrev_b32 v8, v14, v8
    v_and_b32 v8, 1, v8
    v_cmp_ne_u32_e64 s[58:59], 0, v8
    v_cmp_gt_u32 vcc, 0x10000, v12
    s_and_b64 s[60:61], s[60:61], vcc
    s_cbranch_scc0 .Li_over_back        /* nothing there */
    v_add_nc_u32 v6, s43, v4
    v_add_nc_u32 v7, s63, v5
    image_load v[12:14], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[20:22], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[23:25], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[26:28], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[29:31], v[4:5], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v29, v26, v29
    v_sub_f32 v30, v27, v30
    v_sub_f32 v31, v28, v31
    v_add_f32_e64 v29, |v29|, |v30|
    v_add_f32_e64 v29, v29, |v31|
    v_sub_f32 v12, v26, v12
    v_sub_f32 v13, v27, v13
    v_sub_f32 v14, v28, v14
    v_add_f32_e64 v12, |v12|, |v13|
    v_add_f32_e64 v12, v12, |v14|
    v_min_f32 v29, 0.5, v29
    v_cndmask_b32_e64 v29, 4.0, v29, s[90:91]
    v_min_f32 v12, 0.5, v12
    v_cmp_ge_f32_e64 s[90:91], v12, v29
    v_cmp_gt_f32 vcc, 0x3d23d70a, v29
    s_or_b64 s[90:91], s[90:91], vcc
    s_andn2_b64 s[54:55], s[60:61], s[90:91] /* goes */
    v_cmp_gt_f32_e64 s[28:29], 0x3e19999a, v12 /* 0.15: it may have gone */
    s_and_b64 s[90:91], s[90:91], s[60:61]
    s_andn2_b64 vcc, s[90:91], s[28:29] /* surely stands */
    s_and_b64 s[28:29], s[28:29], s[90:91]
    s_bcnt1_i32_b64 s43, vcc
    s_lshl_b32 s43, s43, 1
    s_bcnt1_i32_b64 s62, s[54:55]
    s_cmp_gt_u32 s62, s43
    s_cselect_b64 s[28:29], s[28:29], 0
    s_or_b64 s[54:55], s[54:55], s[28:29]
    v_sub_f32 v23, v20, v23
    v_sub_f32 v24, v21, v24
    v_sub_f32 v25, v22, v25
    v_add_f32_e64 v23, |v23|, |v24|
    v_add_f32_e64 v23, v23, |v25|
    v_cmp_gt_f32 vcc, 0.25, v23         /* p left with its tile, though it changed little, and what would follow it stays: the map beside an icon. It stays after all */
    s_and_b64 vcc, vcc, s[58:59]
    s_and_b64 vcc, vcc, s[60:61]
    s_andn2_b64 vcc, vcc, s[54:55]
    v_cndmask_b32 v26, v26, v20, vcc
    v_cndmask_b32 v27, v27, v21, vcc
    v_cndmask_b32 v28, v28, v22, vcc
    v_cndmask_b32 v4, v4, v2, vcc
    v_cndmask_b32 v5, v5, v3, vcc
    s_or_b64 vcc, vcc, s[54:55]
    s_andn2_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v16, v16, v26, vcc
    v_cndmask_b32 v17, v17, v27, vcc
    v_cndmask_b32 v18, v18, v28, vcc
    v_cndmask_b32 v0, v0, v4, vcc
    v_cndmask_b32 v1, v1, v5, vcc
    s_andn2_b64 s[48:49], s[48:49], vcc
    s_branch .Li_over_back

.Lg_ring:                               /* The reticle, as large and where it is at t. How far it reaches to the right, left and down (it may have no upper bar) gives its middle and
                                         * its half width, in N and in N-1. Every pixel is the one of N on the same ray, as much nearer or farther as the half width differs: a ring stays as
                                         * thick as it is, a bar as long. What lies within 10 pixels of the middle, a point, goes with the middle */
    s_mov_b32 s43, 0x8fe910
    s_load_dwordx2 s[46:47], s[100:101], s43 glc dlc
    v_cvt_f32_u32 v14, v2
    v_cvt_f32_u32 v15, v3
    s_waitcnt vmcnt(0) lgkmcnt(0)
    v_mov_b32 v4, s46
    v_mov_b32 v5, s47
    v_cvt_f32_ubyte0 v6, v4
    v_cvt_f32_ubyte0 v10, v5
    v_cvt_f32_ubyte1 v7, v4
    v_cvt_f32_ubyte1 v11, v5
    v_cvt_f32_ubyte2 v8, v4
    v_cvt_f32_ubyte2 v12, v5
    v_add_f32 v9, v6, v7                /* half as wide */
    v_add_f32 v13, v10, v11
    v_mul_f32 v9, 0.5, v9
    v_mul_f32 v13, 0.5, v13
    v_sub_f32 v7, v9, v7                /* the middle */
    v_sub_f32 v8, v8, v9
    v_sub_f32 v11, v13, v11
    v_sub_f32 v12, v12, v13
    v_sub_f32 v11, v11, v7
    v_sub_f32 v12, v12, v8
    v_sub_f32 v13, v13, v9
    v_fma_f32 v11, -s84, v11, v7        /* and at t */
    v_fma_f32 v12, -s84, v12, v8
    v_mul_f32_e64 v13, -s84, v13        /* so much wider than in N */
    v_add_f32 v14, 0xc4eff000, v14      /* - 1919.5 */
    v_add_f32 v15, 0xc486f000, v15      /* - 1079.5 */
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_mul_f32 v10, v14, v14
    v_fmac_f32_e32 v10, v15, v15
    v_sqrt_f32 v10, v10
    v_add_f32 v9, v9, v13
    v_add_f32 v9, 3.0, v9
    v_cmp_lt_f32_e64 s[46:47], v10, v9  /* inside of it */
    v_max_f32 v10, 1.0, v10
    v_rcp_f32 v6, v10
    v_fma_f32 v10, 0x3dcccccd, v10, -1.0 clamp
    v_mul_f32 v10, v10, v13
    v_fma_f32 v10, -v10, v6, 1.0
    v_fma_f32 v14, v14, v10, v7
    v_fma_f32 v15, v15, v10, v8
    v_add_f32 v14, 0x44f00000, v14      /* 1920 */
    v_add_f32 v15, 0x44870000, v15      /* 1080 */
    v_add_f32 v14, -0.5, v14
    v_floor_f32 v20, v14
    v_sub_f32 v14, v14, v20
    v_fma_f32 v14, 2.0, v14, -0.5 clamp /* half as blurred as between two texels */
    v_cvt_u32_f32 v20, v20
    v_add_f32 v15, -0.5, v15
    v_floor_f32 v21, v15
    v_sub_f32 v15, v15, v21
    v_fma_f32 v15, 2.0, v15, -0.5 clamp /* half as blurred as between two texels */
    v_cvt_u32_f32 v21, v21
    image_load v[24:26], v[20:21], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, 1, v20
    v_add_nc_u32 v5, 0, v21
    image_load v[27:29], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, 0, v20
    v_add_nc_u32 v5, 1, v21
    image_load v[8:10], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, 1, v20
    v_add_nc_u32 v5, 1, v21
    image_load v[11:13], v[4:5], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_lshrrev_b32 v6, 2, v21
    v_lshrrev_b32 v7, 3, v20
    v_mad_u32_u24 v6, v6, 0x1e0, v7
    v_lshlrev_b32 v6, 2, v6
    global_load_dword v6, v6, s[100:101]
    v_and_b32 v7, 7, v20
    v_lshl_add_u32 v7, v21, 3, v7
    s_waitcnt vmcnt(0)
    v_sub_f32 v27, v27, v24
    v_fmac_f32_e32 v24, v14, v27
    v_sub_f32 v28, v28, v25
    v_fmac_f32_e32 v25, v14, v28
    v_sub_f32 v29, v29, v26
    v_fmac_f32_e32 v26, v14, v29
    v_sub_f32 v11, v11, v8
    v_fmac_f32_e32 v8, v14, v11
    v_sub_f32 v12, v12, v9
    v_fmac_f32_e32 v9, v14, v12
    v_sub_f32 v13, v13, v10
    v_fmac_f32_e32 v10, v14, v13
    v_sub_f32 v8, v8, v24
    v_fmac_f32_e32 v24, v15, v8
    v_sub_f32 v9, v9, v25
    v_fmac_f32_e32 v25, v15, v9
    v_sub_f32 v10, v10, v26
    v_fmac_f32_e32 v26, v15, v10
    v_lshrrev_b32 v6, v7, v6
    v_and_b32 v6, 1, v6
    v_cmp_ne_u32 vcc, 0, v6
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v16, v16, v24, vcc
    v_cndmask_b32 v17, v17, v25, vcc
    v_cndmask_b32 v18, v18, v26, vcc
    v_cndmask_b32 v0, v0, v20, vcc
    v_cndmask_b32 v1, v1, v21, vcc
    s_andn2_b64 s[48:49], s[48:49], vcc
    s_branch .Li_over_back
.Lg_map:                                /* THE INSIDE OF THE MAP. Its ground turned and slid by what the small pass found, N to N-1; here by 1 - t of it, all of it from N.
                                         * What stands on the glass stays: the way a pixel goes shrinks to nothing around the arrow and the words in the corner, and ends at the frame */
    s_mov_b32 s43, 0x8fe940
    s_load_dwordx16 s[64:79], s[100:101], s43 glc dlc
    s_mov_b32 s43, 0x8fe980
    s_load_dwordx8 s[28:35], s[100:101], s43 glc dlc
    s_waitcnt vmcnt(0) lgkmcnt(0)
    s_cmp_lt_u32 s68, s64
    s_cselect_b64 s[64:65], s[68:69], s[64:65]
    s_cselect_b64 s[66:67], s[70:71], s[66:67]
    s_cmp_lt_u32 s72, s64
    s_cselect_b64 s[64:65], s[72:73], s[64:65]
    s_cselect_b64 s[66:67], s[74:75], s[66:67]
    s_cmp_lt_u32 s76, s64
    s_cselect_b64 s[64:65], s[76:77], s[64:65]
    s_cselect_b64 s[66:67], s[78:79], s[66:67]
    s_cmp_lt_u32 s28, s64
    s_cselect_b64 s[64:65], s[28:29], s[64:65]
    s_cselect_b64 s[66:67], s[30:31], s[66:67]
    s_cmp_lt_u32 s32, s64
    s_cselect_b64 s[64:65], s[32:33], s[64:65]
    s_cselect_b64 s[66:67], s[34:35], s[66:67]
    s_cmpk_eq_u32 s64, 0xffff            /* not sure, or no map */
    s_cbranch_scc1 .Lg_map_done
    s_mov_b32 s58, 0x3a766a55           /* A and C of fg_inter_pre.s */
    s_mov_b32 s59, 0x3f028f5c
    v_cvt_f32_u32 v4, v2                /* from the player */
    v_cvt_f32_u32 v5, v3
    v_add_f32 v4, 0xc3b6c000, v4
    v_add_f32 v5, 0xc4fd9000, v5
    v_fma_f32 v12, s58, v5, s59
    v_rcp_f32 v12, v12
    v_mul_f32_e64 v9, -v5, v12
    v_fma_f32 v12, s58, v9, 1.0
    v_mul_f32 v8, v4, v12
    v_mul_f32_e64 v20, s84, s65         /* back by 1 - t */
    v_fma_f32 v8, s84, s66, v8
    v_fma_f32 v9, s84, s67, v9
    v_mul_f32 v21, -0.5, v20
    v_fma_f32 v21, v21, v20, 1.0
    v_mul_f32 v12, v21, v8
    v_fma_f32 v12, -v20, v9, v12
    v_mul_f32 v13, v21, v9
    v_fmac_f32_e32 v13, v20, v8
    v_fma_f32 v10, s58, v13, 1.0
    v_rcp_f32 v10, v10
    v_mul_f32_e64 v11, -s59, v13
    v_mul_f32 v11, v11, v10
    v_mul_f32 v10, v12, v10
    v_sub_f32 v10, v10, v4              /* so far, and never more than 30 */
    v_sub_f32 v11, v11, v5
    v_max_f32 v10, 0xc1f00000, v10
    v_max_f32 v11, 0xc1f00000, v11
    v_min_f32 v10, 0x41f00000, v10
    v_min_f32 v11, 0x41f00000, v11
    v_mul_f32 v14, v4, v4               /* the arrow */
    v_fmac_f32_e32 v14, v5, v5
    v_sqrt_f32 v14, v14
    v_add_f32 v14, 0xc1a00000, v14
    v_mul_f32 v14, 0x3d2aaaab, v14
    v_add_f32 v6, 0x432f8000, v4      /* the words */
    v_add_f32 v7, 0x434c8000, v5
    v_max_f32 v6, 0, v6
    v_max_f32 v7, 0, v7
    v_mul_f32 v6, v6, v6
    v_fmac_f32_e32 v6, v7, v7
    v_sqrt_f32 v6, v6
    v_mul_f32 v6, 0x3d000000, v6
    v_min_f32 v14, v14, v6
    v_add_f32_e64 v6, |v4|, 0xc3870000  /* the rim, with its round corners: 0 up to 32 pixels from it, 28 where its line begins */
    v_add_f32 v7, 0x42ba0000, v5
    v_add_f32_e64 v7, |v7|, 0xc3080000
    v_max_f32 v6, 0, v6
    v_max_f32 v7, 0, v7
    v_mul_f32 v6, v6, v6
    v_fmac_f32_e32 v6, v7, v7
    v_sqrt_f32 v6, v6
    v_cmp_eq_f32_e64 s[46:47], 0, v6
    v_sub_f32 v7, 0x41e00000, v6        /* the whole way up to the line of the frame, 4 pixels */
    v_min_f32 v14, v14, v7
    v_max_f32 v14, 0, v14
    v_min_f32 v14, 1.0, v14
    v_fmac_f32_e32 v4, v14, v10          /* where it comes from */
    v_fmac_f32_e32 v5, v14, v11
    v_add_f32 v6, 0x42ba0000, v5          /* and is that far from the rim too? Else it may be one of its icons */
    v_cmp_ge_f32_e64 vcc, 0x43870000, |v4|
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_ge_f32_e64 vcc, 0x43080000, |v6|
    s_and_b64 s[46:47], s[46:47], vcc
    v_add_f32 v14, 0x43b70000, v4
    v_add_f32 v15, 0x44fda000, v5
    v_add_f32 v14, -0.5, v14
    v_floor_f32 v10, v14
    v_sub_f32 v14, v14, v10
    v_fma_f32 v14, 2.0, v14, -0.5 clamp /* half as blurred as between two texels */
    v_cvt_u32_f32 v10, v10
    v_add_f32 v15, -0.5, v15
    v_floor_f32 v11, v15
    v_sub_f32 v15, v15, v11
    v_fma_f32 v15, 2.0, v15, -0.5 clamp /* half as blurred as between two texels */
    v_cvt_u32_f32 v11, v11
    image_load v[24:26], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v12, 1, v10
    v_add_nc_u32 v13, 0, v11
    image_load v[27:29], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v12, 0, v10
    v_add_nc_u32 v13, 1, v11
    image_load v[20:22], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v12, 1, v10
    v_add_nc_u32 v13, 1, v11
    image_load v[7:9], v[12:13], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v27, v27, v24
    v_fmac_f32_e32 v24, v14, v27
    v_sub_f32 v28, v28, v25
    v_fmac_f32_e32 v25, v14, v28
    v_sub_f32 v29, v29, v26
    v_fmac_f32_e32 v26, v14, v29
    v_sub_f32 v7, v7, v20
    v_fmac_f32_e32 v20, v14, v7
    v_sub_f32 v8, v8, v21
    v_fmac_f32_e32 v21, v14, v8
    v_sub_f32 v9, v9, v22
    v_fmac_f32_e32 v22, v14, v9
    v_sub_f32 v20, v20, v24
    v_fmac_f32_e32 v24, v15, v20
    v_sub_f32 v21, v21, v25
    v_fmac_f32_e32 v25, v15, v21
    v_sub_f32 v22, v22, v26
    v_fmac_f32_e32 v26, v15, v22
    s_cmp_eq_u64 s[46:47], -1
    s_cbranch_scc1 .Lg_map_take
    /* Near the rim icons slide along it, each its own way: .Li_at_p and the lines below know them. They stand half outside of the frame, and there the mask of N shows
     * them: as far beyond it as the pixel is inside, but no more than 10 (other interface may be near). Where one is, and where the way comes from under one or from
     * beyond the frame, nothing changes here */
    s_mov_b64 s[60:61], -1
    v_cvt_f32_u32 v6, v2
    v_cvt_f32_u32 v7, v3
    v_add_f32 v6, 0xc3b6c000, v6
    v_add_f32 v7, 0xc4fd9000, v7
    v_add_f32 v11, 0x42ba0000, v7
    v_add_f32_e64 v8, |v6|, 0xc3870000
    v_add_f32_e64 v9, |v11|, 0xc3080000
    v_max_f32 v8, 0, v8
    v_max_f32 v9, 0, v9
    v_mul_f32 v10, v8, v8
    v_fmac_f32_e32 v10, v9, v9
    v_sqrt_f32 v10, v10
    v_cmp_gt_f32 vcc, 0x41e00000, v10
    s_and_b64 s[60:61], s[60:61], vcc
    v_cmp_gt_f32_e64 s[58:59], 1.0, v10
    v_max_f32 v10, 1.0, v10
    v_rcp_f32 v20, v10
    v_sub_f32 v10, 0x42800000, v10
    v_min_f32 v10, 0x42280000, v10
    v_fma_f32 v10, v10, v20, -1.0
    v_mul_f32 v8, v8, v10
    v_mul_f32 v9, v9, v10
    v_bfi_b32 v8, 0x7fffffff, v8, v6
    v_bfi_b32 v9, 0x7fffffff, v9, v11
    v_add_f32 v8, v8, v6
    v_add_f32 v9, v9, v7
    v_add_f32 v8, 0x43b70000, v8
    v_add_f32 v9, 0x44fda000, v9
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    v_lshrrev_b32 v8, 3, v8
    v_lshrrev_b32 v9, 2, v9
    v_mad_u32_u24 v20, v9, 0x1e0, v8
    v_lshlrev_b32 v20, 2, v20
    global_load_dword v20, v20, s[100:101]
    v_add_f32 v15, 0x42ba0000, v5
    v_add_f32_e64 v12, |v4|, 0xc3870000
    v_add_f32_e64 v13, |v15|, 0xc3080000
    v_max_f32 v12, 0, v12
    v_max_f32 v13, 0, v13
    v_mul_f32 v14, v12, v12
    v_fmac_f32_e32 v14, v13, v13
    v_sqrt_f32 v14, v14
    v_cmp_gt_f32 vcc, 0x41e00000, v14
    s_and_b64 s[60:61], s[60:61], vcc
    v_cmp_gt_f32_e64 s[90:91], 1.0, v14
    v_max_f32 v14, 1.0, v14
    v_rcp_f32 v21, v14
    v_sub_f32 v14, 0x42800000, v14
    v_min_f32 v14, 0x42280000, v14
    v_fma_f32 v14, v14, v21, -1.0
    v_mul_f32 v12, v12, v14
    v_mul_f32 v13, v13, v14
    v_bfi_b32 v12, 0x7fffffff, v12, v4
    v_bfi_b32 v13, 0x7fffffff, v13, v15
    v_add_f32 v12, v12, v4
    v_add_f32 v13, v13, v5
    v_add_f32 v12, 0x43b70000, v12
    v_add_f32 v13, 0x44fda000, v13
    v_cvt_u32_f32 v12, v12
    v_cvt_u32_f32 v13, v13
    v_lshrrev_b32 v12, 3, v12
    v_lshrrev_b32 v13, 2, v13
    v_mad_u32_u24 v21, v13, 0x1e0, v12
    v_lshlrev_b32 v21, 2, v21
    global_load_dword v21, v21, s[100:101]
    s_waitcnt vmcnt(0)
    v_cndmask_b32_e64 v20, v20, 0, s[58:59] /* not that near the frame */
    v_cndmask_b32_e64 v21, v21, 0, s[90:91]
    v_or_b32 v20, v20, v21
    v_cmp_eq_u32 vcc, 0, v20
    s_and_b64 s[60:61], s[60:61], vcc
    s_or_b64 vcc, s[46:47], s[60:61]
    v_cndmask_b32 v16, v16, v24, vcc
    v_cndmask_b32 v17, v17, v25, vcc
    v_cndmask_b32 v18, v18, v26, vcc
.Lg_map_done:
    s_bitcmp1_b32 s62, 16
    s_cbranch_scc1 .Lg_map_back
    s_branch .Li_over_back
.Lg_map_take:
    v_mov_b32 v16, v24
    v_mov_b32 v17, v25
    v_mov_b32 v18, v26
    s_branch .Li_over_back
.Lm_src:                                /* the word with the bit of the four texels that begin at v[6:7] */
    v_lshrrev_b32 v30, 2, v7
    v_lshrrev_b32 v8, 3, v6
    v_mad_u32_u24 v30, v30, 0x1e0, v8
    v_lshlrev_b32 v30, 2, v30
    global_load_dword v30, v30, s[104:105]
    v_lshl_add_u32 v15, v7, 16, v6
    s_branch .Lm_src_back
.Lm_sample:                             /* does the sample touch the interface of its own frame? Nothing else is asked */
    v_lshrrev_b32 v28, 13, v15
    v_and_b32 v29, 7, v15
    v_or_b32 v28, v28, v29
    v_bfe_u32 v30, v30, v28, 1
    v_cmp_eq_u32 vcc, 0, v30
    s_or_b64 vcc, vcc, s[54:55]         /* those of the box: see .Lm_box */
    s_andn2_b64 s[80:81], s[46:47], vcc
    s_and_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[34:35], s[34:35], s[46:47]
    s_andn2_b64 s[34:35], s[34:35], s[54:55]
    s_cmp_eq_u32 s38, 0
    s_cselect_b64 s[86:87], s[80:81], s[86:87] /* thrown out in N */
    s_branch .Ln_lerp
.Lm_box:                                /* under the box: a sample that lies under it too is good as it is, unless it touches a letter; one from the open gets the colour of the box
                                         * over it, as in .Ln_box */
    s_cmp_eq_u64 s[54:55], 0
    s_cbranch_scc1 .Ln_letter_back
    v_cmp_ne_u32_e64 s[90:91], 0, v30
    s_and_b64 s[90:91], s[90:91], s[54:55]
    v_sub_f32 v8, v27, v21
    v_cmp_gt_f32_e64 s[92:93], 0x3ef0a3d7, v27
    v_cmp_gt_f32 vcc, 0x3d4ccccd, v8
    s_and_b64 vcc, vcc, s[92:93]
    s_andn2_b64 vcc, s[90:91], vcc
    s_andn2_b64 s[46:47], s[46:47], vcc
    s_andn2_b64 vcc, s[54:55], s[90:91]
    v_mov_b32 v8, 0xbdda5b96
    v_fmaak_f32 v8, v8, v20, 0x3f74523f
    v_fmaak_f32 v8, v8, v20, 0xbe2f6944
    v_fmaak_f32 v8, v8, v20, 0x3e79b3d0
    v_cndmask_b32 v20, v20, v8, vcc
    v_mov_b32 v8, 0xbe37e910
    v_fmaak_f32 v8, v8, v21, 0x3f845faf
    v_fmaak_f32 v8, v8, v21, 0xbe33a14d
    v_fmaak_f32 v8, v8, v21, 0x3e6e0c9e
    v_cndmask_b32 v21, v21, v8, vcc
    v_mov_b32 v8, 0x3cfa0514
    v_fmaak_f32 v8, v8, v22, 0x3f4c4a62
    v_fmaak_f32 v8, v8, v22, 0xbe22f2fa
    v_fmaak_f32 v8, v8, v22, 0x3e87f38c
    v_cndmask_b32 v22, v22, v8, vcc
    s_branch .Ln_letter_back
.Lm_both:                               /* with masks. Without the sampler what is missing behind the interface is still to do: .La_fill, and then here again */
    s_cmp_eq_u32 s38, 0
    s_cbranch_scc1 .La_done
    v_and_b32 v4, 0xffff, v15
    v_lshrrev_b32 v5, 16, v15
    s_or_b64 vcc, s[80:81], s[86:87]
    s_cbranch_scc1 .La_fill
.La_done:
    s_or_b32 s86, s86, s87              /* does the sample of N touch the interface anywhere in the block? For .Ln_light */
    s_branch .Lm_soft
/* THE INTERFACE LIES OVER A SAMPLE. With the other picture alone the counters appear a second time, as patches, wherever the light of the two differs (the haze near
 * a door), and where neither is left p itself would be another thing. So the sample is made up: that of the other picture, and the difference that both have
 * at the nearest place above or below, up to 64 pixels away, where neither is covered: as far from both, so it is one place of the world. From then on such a
 * pixel is like all others. When only one picture shows the surface at all: its own nearest free pixel */
.La_fill:                               /* s[86:87], s[80:81] = the interface is over the sample of N, of N-1; v[0:1], v[4:5] = their texels */
    s_or_b64 s[90:91], s[28:29], s[86:87] /* the surface is on the screen in N, */
    s_or_b64 s[92:93], s[46:47], s[80:81] /*   in N-1 */
    s_or_b64 s[98:99], s[80:81], s[86:87]
    v_subrev_nc_u32 v6, 64, v2          /* not inside the frame of the map, x 64 .. 667, y 1768 .. 2103: an icon of its rim that leaves its place has the map behind it, not the world */
    v_subrev_nc_u32 v7, 0x6e8, v3
    v_cmp_gt_u32 vcc, 0x25c, v6
    v_cndmask_b32 v7, -1, v7, vcc
    v_cmp_le_u32 vcc, 0x150, v7
    s_and_b64 s[98:99], s[98:99], vcc
    v_mov_b32 v27, 0                    /* how far down */
    s_mov_b32 s44, 8
.La_row:                                /* 8, -8, 16, -16 .. -64 */
    v_add_nc_u32 v7, s44, v1
    v_add_nc_u32 v8, s44, v5
    v_min_u32 v12, s52, v7
    v_min_u32 v13, s52, v8
    v_lshrrev_b32 v12, 2, v12
    v_lshrrev_b32 v13, 2, v13
    v_lshrrev_b32 v6, 3, v0
    v_lshrrev_b32 v10, 3, v4
    v_mad_u32_u24 v12, v12, 0x1e0, v6
    v_mad_u32_u24 v13, v13, 0x1e0, v10
    v_lshlrev_b32 v12, 2, v12
    v_lshlrev_b32 v13, 2, v13
    global_load_dword v12, v12, s[100:101]
    global_load_dword v13, v13, s[102:103]
    v_and_b32 v6, 7, v0
    v_lshl_add_u32 v6, v7, 3, v6
    v_and_b32 v10, 7, v4
    v_lshl_add_u32 v10, v8, 3, v10
    v_cmp_ge_u32_e64 s[104:105], s52, v7
    s_waitcnt vmcnt(0)
    v_bfe_u32 v12, v12, v6, 1
    v_bfe_u32 v13, v13, v10, 1
    v_cmp_eq_u32 vcc, 0, v12
    s_and_b64 s[104:105], s[104:105], vcc
    s_orn2_b64 s[104:105], s[104:105], s[90:91]
    s_and_b64 s[104:105], s[104:105], s[98:99]
    v_cmp_eq_u32 vcc, 0, v13
    s_orn2_b64 vcc, vcc, s[92:93]
    s_and_b64 s[104:105], s[104:105], vcc
    v_cmp_ge_u32 vcc, s52, v8
    s_orn2_b64 vcc, vcc, s[92:93]
    s_and_b64 vcc, s[104:105], vcc
    v_mov_b32 v6, s44
    v_cndmask_b32 v27, v27, v6, vcc
    s_andn2_b64 s[98:99], s[98:99], vcc
    s_cbranch_scc0 .La_found
    s_sub_u32 s44, 0, s44
    s_bitcmp1_b32 s44, 31
    s_cbranch_scc1 .La_row
    s_add_u32 s44, s44, 8
    s_cmpk_lt_u32 s44, 72
    s_cbranch_scc1 .La_row
.La_found:
    v_mov_b32 v6, v0
    v_add_nc_u32 v7, v27, v1
    image_load v[12:14], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, v4
    v_add_nc_u32 v7, v27, v5
    image_load v[6:8], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v10, v12, v16             /* N alone, and much like p: then p itself, its grain is real and does not repeat */
    v_sub_f32 v28, v13, v17
    v_sub_f32 v29, v14, v18
    v_add_f32_e64 v10, |v10|, |v28|
    v_add_f32_e64 v10, v10, |v29|
    v_cmp_gt_f32 vcc, 0x3dcccccd, v10   /* 0.1 */
    s_andn2_b64 s[104:105], vcc, s[92:93]
    v_cmp_ne_u32 vcc, 0, v27            /* found */
    s_and_b64 s[80:81], s[80:81], vcc
    s_and_b64 s[98:99], s[86:87], vcc
    s_andn2_b64 s[98:99], s[98:99], s[104:105]
    v_sub_f32 v10, v20, v6
    v_cndmask_b32_e64 v10, 0, v10, s[46:47]
    v_add_f32 v10, v10, v12
    v_cndmask_b32_e64 v24, v24, v10, s[98:99]
    v_sub_f32 v10, v24, v12
    v_cndmask_b32_e64 v10, 0, v10, s[28:29]
    v_add_f32 v10, v10, v6
    v_cndmask_b32_e64 v20, v20, v10, s[80:81]
    v_sub_f32 v10, v21, v7
    v_cndmask_b32_e64 v10, 0, v10, s[46:47]
    v_add_f32 v10, v10, v13
    v_cndmask_b32_e64 v25, v25, v10, s[98:99]
    v_sub_f32 v10, v25, v13
    v_cndmask_b32_e64 v10, 0, v10, s[28:29]
    v_add_f32 v10, v10, v7
    v_cndmask_b32_e64 v21, v21, v10, s[80:81]
    v_sub_f32 v10, v22, v8
    v_cndmask_b32_e64 v10, 0, v10, s[46:47]
    v_add_f32 v10, v10, v14
    v_cndmask_b32_e64 v26, v26, v10, s[98:99]
    v_sub_f32 v10, v26, v14
    v_cndmask_b32_e64 v10, 0, v10, s[28:29]
    v_add_f32 v10, v10, v8
    v_cndmask_b32_e64 v22, v22, v10, s[80:81]
    s_or_b64 s[28:29], s[28:29], s[98:99]
    s_or_b64 s[46:47], s[46:47], s[80:81]
    s_cmp_eq_u32 s38, 0
    s_mov_b32 s38, 0
    s_cbranch_scc1 .Lv_tap
    s_branch .Ln_sampled
.Lh_leaves:                             /* A CROWN OF LEAVES AGAINST THE SKY: the whole block from N, as it is, from the place that the small pass gives (.Lh_crown there). One sample a pixel and nothing else.
                                         * A piece of interface that arrives here (the low half): the ordinary way */
    s_mov_b32 s47, 0
    s_waitcnt lgkmcnt(0)
    s_lshl_b32 s43, s63, 16
    s_cbranch_scc1 .Lh_leaves_not
    s_ashr_i32 s45, s63, 25
    s_bfe_i32 s46, s63, 0x90010
    s_cmp_eq_u32 s63, 0
    s_mov_b32 s63, 16                   /* as it was */
    s_cbranch_scc1 .Li_at_p_back        /* no crown in this block */
    s_mov_b64 s[54:55], 0               /* nothing of the box of the subtitles: that is interface */
    v_lshl_add_u32 v12, s46, 1, v2
    v_lshl_add_u32 v13, s45, 1, v3
    v_cvt_f32_i32 v12, v12
    v_cvt_f32_i32 v13, v13
    v_mov_b32 v24, v12                  /* N-1 is not asked (s[30:31]), but it is read: somewhere near */
    v_mov_b32 v25, v13
    v_mov_b32 v31, 64.0                 /* it runs: for .Lv_tap */
    s_mov_b64 s[46:47], -1
    s_mov_b64 s[30:31], 0
    s_mov_b64 s[50:51], 0               /* no vote, no doubts */
    s_mov_b64 s[2:3], 0
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc
    s_branch .Lh_go
.Lm_static:                             /* no light that changed: interface that came or went */
    v_lshrrev_b32 v6, 2, v3
    v_lshrrev_b32 v7, 3, v2
    v_mad_u32_u24 v6, v6, 0x1e0, v7
    v_lshlrev_b32 v6, 2, v6
    global_load_dword v6, v6, s[102:103]
    v_and_b32 v7, 7, v2
    v_lshl_add_u32 v7, v3, 3, v7
    s_waitcnt vmcnt(0)
    v_lshrrev_b32 v6, v7, v6
    v_and_b32 v6, 1, v6
    v_cmp_ne_u32 vcc, 0, v6
    s_or_b64 s[60:61], s[60:61], vcc
    s_or_b64 s[60:61], s[60:61], s[54:55]
    s_branch .Lm_static_back
.Lm_early:                              /* interface in one of the two: N as it is */
    v_lshrrev_b32 v10, 2, v3
    v_lshrrev_b32 v11, 3, v2
    v_mad_u32_u24 v10, v10, 0x1e0, v11
    v_lshlrev_b32 v10, 2, v10
    global_load_dword v10, v10, s[100:101]
    v_lshrrev_b32 v8, 2, v3
    v_lshrrev_b32 v9, 3, v2
    v_mad_u32_u24 v8, v8, 0x1e0, v9
    v_lshlrev_b32 v8, 2, v8
    global_load_dword v8, v8, s[102:103]
    v_and_b32 v9, 7, v2
    v_lshl_add_u32 v9, v3, 3, v9
    s_waitcnt vmcnt(0)
    v_or_b32 v8, v8, v10
    v_lshrrev_b32 v8, v9, v8
    v_and_b32 v8, 1, v8
    v_cmp_ne_u32 vcc, 0, v8
    v_cndmask_b32_e64 v27, v27, 0, vcc
    s_branch .Lm_early_back

.Ln_frame:                              /* the small pass did not say: as it does, .Lr_voted. s88 = 1 / RHO, s84 = -a, s82, s83, s38, s42, s86, s87 */
    v_rcp_f32 v6, v6
    v_rcp_f32 v7, v7
    v_readfirstlane_b32 s82, v6
    v_readfirstlane_b32 s83, v7
    s_and_b32 s40, s53, 0x7fffffff      /* the sign is a flag, see .Ln_still */
    s_cselect_b32 s40, s40, 1.0
    v_rcp_f32 v6, s40
    v_readfirstlane_b32 s88, v6
    s_mov_b32 s89, 0x3951b717
    v_sub_f32 v6, 1.0, s85              /* a = 1 - t */
    v_readfirstlane_b32 s84, v6
    v_rcp_f32 v7, v6
    v_mul_f32 v6, 0x3f2aaaab, v7        /* one output pixel (2/3 texel) / a */
    v_readfirstlane_b32 s38, v6
    v_mul_f32 v6, 0x3db851ec, v7        /* 0.09 / a. Below 1: from there on anything that stands still would do */
    v_min_f32 v6, 0x3f666666, v6
    v_readfirstlane_b32 s42, v6
    s_xor_b32 s84, s84, 0x80000000
    v_mul_f32 v6, s85, s85
    v_add_f32 v7, s85, v6
    v_mul_f32 v7, 0.5, v7               /* (t + t^2) / 2 */
    v_readfirstlane_b32 s86, v7
    v_sub_f32 v7, s85, v6
    v_mul_f32 v7, 0.5, v7               /* (t - t^2) / 2 */
    v_readfirstlane_b32 s87, v7
    s_branch .Ln_frame_back
.Ln_probe:                              /* raw vector at (1600, 1000) to desc_va+0xd0, for the log */
    s_cmpk_eq_u32 s3, 1000
    s_cbranch_scc0 .Ln_probe_back
    v_mov_b32 v6, 0
    s_mov_b64 exec, 1
    global_store_dwordx2 v6, v[8:9], s[0:1] offset:0xd0
    s_waitcnt_vscnt null, 0             /* retire the store before EXEC changes (gfx1013 VMEM->SALU hazard) */
    s_mov_b64 exec, -1
    s_branch .Ln_probe_back
.Ln_stroke:                             /* Enhanced HUD: strokes and strips, same rules as in the other path */
    s_lshr_b32 s43, s52, 2
    v_cmp_gt_u32 vcc, s43, v3
    s_lshr_b32 s45, s52, 3
    s_mul_i32 s45, s45, 5               /* 62.5 % */
    v_cmp_lt_u32_e64 s[46:47], s45, v3
    s_or_b64 vcc, vcc, s[46:47]
    s_cbranch_vccz .Ln_stroke_end
    v_xor_b32 v0, 2, v2
    v_mov_b32 v1, v3
    s_mov_b32 s43, 2
.Ln_stroke_axis:
    image_load v[10:12], v[0:1], s[4:11]  dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[25:27], v[0:1], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v10, v16, v10
    v_sub_f32 v11, v17, v11
    v_sub_f32 v12, v18, v12
    v_sub_f32 v25, v20, v25
    v_sub_f32 v26, v21, v26
    v_sub_f32 v27, v22, v27
    v_max3_f32 v6, |v10|, |v11|, |v12|
    v_max3_f32 v7, |v25|, |v26|, |v27|
    v_min_f32 v6, v6, v7
    v_sub_f32 v10, v10, v25
    v_sub_f32 v11, v11, v26
    v_sub_f32 v12, v12, v27
    v_max3_f32 v10, |v10|, |v11|, |v12|
    v_cmp_lt_f32 vcc, 0x3d3851ec, v6    /* contrast > 0.045 */
    v_mul_f32 v6, 0x3eb33333, v6
    v_cmp_gt_f32_e64 s[46:47], v6, v10  /* edge change < 35% */
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v30, v30, 0, vcc
    v_mov_b32 v0, v2
    v_xor_b32 v1, 2, v3
    s_lshr_b32 s43, s43, 1              /* twice: 2 -> 1 -> 0 */
    s_cbranch_scc1 .Ln_stroke_axis
.Ln_stroke_end:
    v_cmp_gt_f32_e64 s[94:95], 0x3bc49ba6, v30
    s_lshr_b32 s43, s52, 3              /* top_y */
    s_sub_u32 s45, s52, s43             /* bot_y */
    v_cmp_lt_u32_e64 s[46:47], s45, v3
    v_cmp_lt_f32 vcc, 0.5, v17
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_gt_u32 vcc, s43, v3
    s_or_b64 s[46:47], s[46:47], vcc
    v_cmp_gt_f32 vcc, 0x3cb43958, v30
    s_and_b64 s[46:47], s[46:47], vcc
    s_or_b64 s[92:93], s[92:93], s[46:47]
    s_or_b64 s[92:93], s[92:93], s[94:95] /* here every still pixel stays locked */
    s_branch .Ln_stroke_back

.Ln_text:                               /* vcc = bright lanes that did not change and are darker at prev(p + v) */
    s_and_saveexec_b64 s[90:91], vcc
    v_readfirstlane_b32 s43, v17        /* how bright the first one is */
    s_mov_b64 exec, s[90:91]
    s_sub_u32 s43, s43, 0x333333        /* on the float bits: 0.55 -> 0.43, 0.62 -> 0.46, 0.93 -> 0.73 */
    v_fmamk_f32 v27, v30, 0x3eaaaaab, v17
    v_cmp_lt_f32 vcc, s43, v27
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 56                /* all bright: sky or a white wall */
    s_cbranch_scc1 .Ln_text_no
    v_cmp_gt_f32_e64 s[90:91], 0x3e22f983, v30
    s_andn2_b64 vcc, vcc, s[90:91]      /* bright lanes that changed */
    s_cbranch_scc1 .Ln_text_no
    s_branch .Lonly_curr                /* none: text */

.Ln_overlay:                            /* s[90:91] = lanes that prev(p + v) does not explain: and curr(p - v)? */
    v_cvt_f32_u32 v26, v2
    v_cvt_f32_u32 v27, v3
    v_fma_f32 v26, -s82, v8, v26
    v_fma_f32 v27, -s83, v9, v27
    v_cvt_rpi_i32_f32 v26, v26
    v_cvt_rpi_i32_f32 v27, v27
    image_load v[20:22], v[26:27], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v20, v20, v16
    v_sub_f32 v21, v21, v17
    v_sub_f32 v22, v22, v18
    v_max3_f32 v26, |v20|, |v21|, |v22|
    v_cmp_gt_f32 vcc, v26, v24
    s_and_b64 vcc, vcc, s[90:91]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 5
    s_cbranch_scc0 .Ln_overlay_back
    s_bitset0_b32 s89, 0                /* .Ln_fixed */
    s_or_b64 s[92:93], s[92:93], vcc    /* proven: locked whatever passes over them, and what did not change there too */
    s_or_b64 s[92:93], s[92:93], s[94:95]
    s_branch .Ln_overlay_back

.Ln_far:                                /* the surface that lands on the block: v[13:14], v23 = what is at p - a m */
    v_subrev_f32 v24, s46, v13
    v_subrev_f32 v25, s47, v14
    v_add_f32_e64 v24, |v24|, |v25|
    v_add_f32_e64 v25, |s46|, |s47|
    v_mul_f32 v25, s42, v25
    v_max_f32 v25, s38, v25
    v_cmp_ge_f32 vcc, v25, v24
    s_andn2_b64 s[50:51], s[48:49], vcc
    s_and_b64 s[46:47], s[48:49], vcc
    v_cmp_lt_f32 vcc, 0xc59c4000, v13
    s_and_b64 s[50:51], s[50:51], vcc
    s_andn2_b64 s[50:51], s[50:51], s[98:99] /* one second look per lane: that of p's own motion first */
    v_cmp_gt_f32 vcc, v23, v12
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32_e64 v24, v13, v10, s[98:99]
    v_cndmask_b32_e64 v25, v14, v11, s[98:99]
    v_cndmask_b32 v10, v10, v13, vcc
    v_cndmask_b32 v11, v11, v14, vcc
    v_cndmask_b32 v12, v12, v23, vcc
    v_mov_b32 v13, v24
    v_mov_b32 v14, v25
    s_or_b64 s[96:97], s[96:97], vcc
    s_or_b64 s[98:99], s[98:99], s[50:51]
    s_cbranch_scc0 .Ln_looked
    s_branch .Ln_again_far
.Ln_again:
    v_mov_b32 v13, v10
    v_mov_b32 v14, v11
.Ln_again_far:
    s_mov_b32 s45, 0
/* Look at N with the motion v[13:14], lanes s[98:99]. s45 = 0: second look; 1: with the vector N-1 had at p; 2: with
 * what that one found. The nearest surface that holds stays. */
.Ln_look:
    v_fma_f32 v6, s84, v13, v4
    v_fma_f32 v7, s84, v14, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[98:99]
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v22, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_add_f32_e64 v26, |v13|, |v14|
    v_mul_f32 v25, s42, v26
    v_max_f32 v25, s38, v25
    s_waitcnt vmcnt(0)
    v_mov_b32 v7, v26
    v_sub_f32 v24, v20, v13
    v_sub_f32 v26, v21, v14
    v_add_f32_e64 v24, |v24|, |v26|
    v_cmp_ge_f32 vcc, v25, v24
    s_andn2_b64 s[48:49], s[98:99], vcc
    s_and_b64 s[50:51], s[98:99], vcc
    v_mul_f32 v26, 0x3f87ae14, v12      /* a road that comes fast is nearer in N than it is at t: 6 % at least */
    v_cmp_lt_f32 vcc, 0x42000000, v7
    v_cndmask_b32 v26, v12, v26, vcc
    v_cmp_gt_f32 vcc, v22, v26
    s_and_b64 vcc, vcc, s[50:51]
    v_cndmask_b32 v10, v10, v20, vcc
    v_cndmask_b32 v11, v11, v21, vcc
    v_cndmask_b32 v12, v12, v22, vcc
    s_or_b64 s[96:97], s[96:97], vcc
    s_cmp_eq_u32 s45, 1
    s_cbranch_scc0 .Ln_look_end
    v_cmp_lt_f32 vcc, 0xc59c4000, v20
    s_and_b64 s[98:99], s[48:49], vcc
    s_cbranch_scc0 .Ln_visible
    v_mov_b32 v13, v20
    v_mov_b32 v14, v21
    s_mov_b32 s45, 2
    s_branch .Ln_look
.Ln_look_end:
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Ln_looked
    s_branch .Ln_visible
/* SOMETHING NEAR COMES FROM FARTHER AWAY THAN THE PROBES LOOK (a bar before a window, a pole, a signal, a door). The small pass found it, with its motion: s56, x and y in steps of 4
 * texels. What N shows there says it exactly, and with that one more look at N, like all the others: the nearest surface that holds stays */
.Lz_which:
    s_cmp_lt_i32 s56, 0
    s_cbranch_scc1 .Lz_prev
    s_branch .Ln_unverified
.Lz_half:                               /* two tiles in a dword; below 0: the second kind */
    s_lshr_b32 s43, s2, 2
    s_and_b32 s43, s43, 16
    s_lshr_b32 s56, s56, s43
    s_bfe_i32 s56, s56, 0x100000
    s_branch .Lz_half_back
.Lz_static:                             /* nothing moves, but something comes? */
    s_cmp_eq_u32 s56, 0
    s_cbranch_scc1 .Ln_static
    s_branch .Lz_not_static
.Lz_look:
    s_sext_i32_i8 s43, s56
    s_bfe_i32 s45, s56, 0x70008
    s_lshl_b32 s43, s43, 2
    s_lshl_b32 s45, s45, 2
    s_mov_b32 s56, 0
    v_cvt_f32_i32 v13, s43
    v_cvt_f32_i32 v14, s45
    v_fma_f32 v6, s84, v13, v4
    v_fma_f32 v7, s84, v14, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_f32_e64 v25, |v13|, |v14|
    v_mul_f32 v25, 0x3e800000, v25      /* 0.25 */
    s_waitcnt vmcnt(0)
    v_sub_f32 v24, v20, v13
    v_sub_f32 v26, v21, v14
    v_add_f32_e64 v24, |v24|, |v26|
    v_cmp_ge_f32 vcc, v25, v24
    v_cndmask_b32 v13, v13, v20, vcc
    v_cndmask_b32 v14, v14, v21, vcc
    s_andn2_b64 s[98:99], vcc, s[92:93]
    s_cbranch_scc0 .Ln_visible
    s_mov_b32 s45, 2
    s_branch .Ln_look
.Ln_own_prev:
    v_mov_b32 v13, v28
    v_mov_b32 v14, v29
    s_mov_b32 s45, 1
    s_branch .Ln_look

.Lt_turns:                              /* vcc = lanes that turn, v24 = the product */
    s_mov_b64 s[46:47], vcc
    s_and_b32 s46, s46, 0x99999999
    s_and_b32 s47, s47, 0x99999999
    s_bcnt1_i32_b64 s43, s[46:47]
    s_cmp_lt_u32 s43, 3                 /* fewer than what is asked below: torn vectors, nearly always */
    s_cbranch_scc1 .Lt_turns_not
    v_cmp_lt_f32_e32 vcc, 0xc7000000, v24 /* neither is a missing vector */
    s_and_b64 s[46:47], s[46:47], vcc
    v_sub_f32_dpp v28, v23, v23 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_mul_f32 v24, 0x3d4ccccd, v23
    v_cmp_lt_f32_e64 vcc, |v28|, v24    /* the same depth */
    s_and_b64 s[46:47], vcc, s[46:47]
    v_cmp_lt_f32_e64 s[98:99], 0x3fcccccd, v29 /* and they are most of those whose vectors differ: where vectors are torn, a few turn by chance */
    s_and_b64 s[98:99], vcc, s[98:99]
    s_and_b32 s98, s98, 0x99999999
    s_and_b32 s99, s99, 0x99999999
    s_bcnt1_i32_b64 s98, s[98:99]
    s_bcnt1_i32_b64 s43, s[46:47]
    s_ff1_i32_b64 s45, s[46:47]
    s_mul_i32 s98, s98, 6
    s_lshl_b32 s99, s43, 3
    s_cmp_lt_u32 s99, s98
    s_cselect_b32 s43, 0, s43
    s_cmp_lt_u32 s43, 3
    s_cbranch_scc1 .Lt_turns_not
    v_readlane_b32 s98, v23, s45
    s_cmp_lt_u32 s98, 0x3c449ba6           /* far away nobody sees it: then s44 stays 0 */
    s_cbranch_scc1 .Lt_turns_not
    s_mov_b32 s44, s98
    s_or_b32 s41, s41, 16               /* bit 4 of the flags: a wheel turns around here. s44 is lost on the way (.Ln_sky) */
    s_branch .Lt_turns_not

.Lt_plane:                              /* a wheel turns there: the motion of the car itself, v[13:14], for every lane */
    v_cmp_lt_f32 vcc, 0, v21
    s_ff1_i32_b64 s45, vcc              /* the topmost probe, not the nearest: under a wheel the road is nearer than the car */
    v_readlane_b32 s46, v22, s45
    v_readlane_b32 s47, v23, s45
    /* Its vector is not the same everywhere: a car that comes close grows. So a plane through the vectors of all the probes that lie on the body:
     * those that move about like the nearest. s38, s42 = the middle of their places, s46, s47 = of their vectors */
    v_add_f32_e64 v0, |s46|, |s47|
    v_mul_f32 v0, 0.25, v0
    v_max_f32 v0, 4.0, v0
    v_subrev_f32 v13, s46, v22
    v_subrev_f32 v14, s47, v23
    v_add_f32_e64 v1, |v13|, |v14|
    v_cmp_ge_f32 vcc, v0, v1
    v_cmp_lt_f32_e64 s[90:91], 0, v21
    s_and_b64 s[90:91], s[90:91], vcc
    v_readfirstlane_b32 s38, v4
    v_readfirstlane_b32 s42, v5
    v_cvt_f32_i32 v28, v28
    v_cvt_f32_i32 v29, v29
    v_subrev_f32 v28, s38, v28
    v_subrev_f32 v29, s42, v29
    v_add_f32 v28, -2.0, v28            /* the two texels of the second read */
    v_mul_f32 v28, 0x3c800000, v28      /* / 64 */
    v_mul_f32 v29, 0x3c800000, v29
    v_cndmask_b32_e64 v28, 0, v28, s[90:91]
    v_cndmask_b32_e64 v29, 0, v29, s[90:91]
    v_cndmask_b32_e64 v13, 0, v13, s[90:91]
    v_cndmask_b32_e64 v14, 0, v14, s[90:91]
    v_mov_b32 v7, v28
    s_mov_b32 s44, 11
    s_branch .Lt_sum
.Lt_sum_11:
    v_mov_b32 v0, v7
    v_mov_b32 v7, v29
    s_mov_b32 s44, 10
    s_branch .Lt_sum
.Lt_sum_10:
    v_mov_b32 v1, v7
    v_mov_b32 v7, v13
    s_mov_b32 s44, 9
    s_branch .Lt_sum
.Lt_sum_9:
    v_mov_b32 v6, v7
    v_mov_b32 v7, v14
    s_mov_b32 s44, 8
    s_branch .Lt_sum
.Lt_sum_8:
    v_mov_b32 v20, v7
    s_bcnt1_i32_b64 s43, s[90:91]
    v_cvt_f32_u32 v7, s43
    v_rcp_f32 v7, v7
    v_mul_f32 v0, v0, v7
    v_mul_f32 v1, v1, v7
    v_mul_f32 v6, v6, v7
    v_mul_f32 v20, v20, v7
    v_sub_f32 v28, v28, v0
    v_sub_f32 v29, v29, v1
    v_sub_f32 v13, v13, v6
    v_sub_f32 v14, v14, v20
    v_cndmask_b32_e64 v28, 0, v28, s[90:91]
    v_cndmask_b32_e64 v29, 0, v29, s[90:91]
    v_cndmask_b32_e64 v13, 0, v13, s[90:91]
    v_cndmask_b32_e64 v14, 0, v14, s[90:91]
    v_fma_f32 v0, 0x42800000, v0, s38
    v_fma_f32 v1, 0x42800000, v1, s42
    v_add_f32 v6, s46, v6
    v_add_f32 v20, s47, v20
    v_readfirstlane_b32 s38, v0
    v_readfirstlane_b32 s42, v1
    v_readfirstlane_b32 s46, v6
    v_readfirstlane_b32 s47, v20
    v_mul_f32 v7, v28, v28
    s_mov_b32 s44, 7
    s_branch .Lt_sum
.Lt_sum_7:
    v_mov_b32 v0, v7
    v_mul_f32 v7, v28, v29
    s_mov_b32 s44, 6
    s_branch .Lt_sum
.Lt_sum_6:
    v_mov_b32 v1, v7
    v_mul_f32 v7, v29, v29
    s_mov_b32 s44, 5
    s_branch .Lt_sum
.Lt_sum_5:
    v_mov_b32 v6, v7
    v_mul_f32 v7, v28, v13
    s_mov_b32 s44, 4
    s_branch .Lt_sum
.Lt_sum_4:
    v_mov_b32 v20, v7
    v_mul_f32 v7, v29, v13
    s_mov_b32 s44, 3
    s_branch .Lt_sum
.Lt_sum_3:
    v_mov_b32 v21, v7
    v_mul_f32 v7, v28, v14
    s_mov_b32 s44, 2
    s_branch .Lt_sum
.Lt_sum_2:
    v_mov_b32 v22, v7
    v_mul_f32 v7, v29, v14
    s_mov_b32 s44, 1
    s_branch .Lt_sum
.Lt_sum_1:
    v_mov_b32 v23, v7
    v_add_f32 v0, 0.5, v0               /* few probes, or all in a row: no slope */
    v_add_f32 v6, 0.5, v6
    v_mul_f32 v7, v1, v1
    v_fma_f32 v7, v0, v6, -v7
    v_rcp_f32 v7, v7
    v_mul_f32 v7, 0x3c800000, v7
    v_mul_f32 v26, v20, v6              /* slopes: v26, v27 of x, v28, v29 of y, along x and y */
    v_fma_f32 v26, -v21, v1, v26
    v_mul_f32 v27, v21, v0
    v_fma_f32 v27, -v20, v1, v27
    v_mul_f32 v20, v22, v6
    v_fma_f32 v20, -v23, v1, v20
    v_mul_f32 v21, v23, v0
    v_fma_f32 v21, -v22, v1, v21
    v_mul_f32 v26, v26, v7
    v_mul_f32 v27, v27, v7
    v_mul_f32 v20, v20, v7
    v_mul_f32 v21, v21, v7
    v_mul_f32 v0, v26, v28              /* do they lie on it? A car is one piece, and its vectors are exact. Torn ones are no car: no wheel then */
    v_mul_f32 v1, v20, v28
    v_fmac_f32_e32 v0, v27, v29
    v_fmac_f32_e32 v1, v21, v29
    v_fmamk_f32 v0, v0, 0xc2800000, v13
    v_fmamk_f32 v1, v1, 0xc2800000, v14
    v_add_f32_e64 v0, |v0|, |v1|
    v_mov_b32 v7, v0
    s_mov_b32 s44, 0
    s_branch .Lt_sum
.Lt_sum_0:
    v_mov_b32 v1, v7
    s_bcnt1_i32_b64 s43, s[90:91]
    v_cvt_f32_u32 v0, s43
    v_add_f32_e64 v6, |s46|, |s47|
    v_fma_f32 v6, 0x3ca3d70a, v6, 0.5 /* half a texel and 2 % of its motion */
    v_mul_f32 v0, v6, v0
    v_cmp_nge_f32_e32 vcc, v0, v1       /* the same in all lanes; also when it is no number */
    s_cmp_lt_u32 s43, 6           /* nor on two or three probes */
    s_cselect_b64 vcc, -1, vcc
    s_cbranch_vccnz .Lt_torn
    v_mov_b32 v28, v20
    v_mov_b32 v29, v21
    v_mov_b32 v13, 0
    v_mov_b32 v14, 0
    s_mov_b32 s43, 4                    /* where it is at p - a v: four times round is enough, 0.2 of a step each time */
.Lt_body:
    v_fma_f32 v0, s84, v13, v4
    v_fma_f32 v1, s84, v14, v5
    v_subrev_f32 v0, s38, v0
    v_subrev_f32 v1, s42, v1
    v_fma_f32 v13, v26, v0, s46
    v_fma_f32 v14, v28, v0, s47
    v_fmac_f32_e32 v13, v27, v1
    v_fmac_f32_e32 v14, v29, v1
    s_sub_u32 s43, s43, 1
    s_cmp_lg_u32 s43, 0
    s_cbranch_scc1 .Lt_body
    v_mov_b32 v26, v8
    v_mov_b32 v27, v9
    v_mul_f32 v7, 0x3df5c28f, s40
    /* A wheel turns on the spot: in N-1 too there was, where the car had it, something as near. An arm that swings about as fast has gone
     * from there, what is behind was to be seen, and the forearm would stand twice: half way and where N has it. s[90:91] = as a wheel does */
    v_fma_f32 v0, s85, v13, v4
    v_fma_f32 v1, s85, v14, v5
    v_cvt_flr_i32_f32 v0, v0
    v_cvt_flr_i32_f32 v1, v1
    image_load v22, v[0:1], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_subrev_f32 v22, s40, v22
    v_cmp_le_f32_e64 s[90:91], |v22|, v7
    s_branch .Lt_plane_back
.Lt_sum:                                /* v7 = the sum of v7 over the block; back to .Lt_sum_<s44>. It ends with s44 = 0, as it was */
    v_add_f32_dpp v7, v7, v7 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v7, v7, v7 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v7, v7, v7 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v7, v7, v7 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v7, 0
    v_readlane_b32 s45, v7, 16
    v_add_f32_e64 v23, s43, s45
    v_readlane_b32 s43, v7, 32
    v_readlane_b32 s45, v7, 48
    v_add_f32_e64 v7, s43, s45
    v_add_f32 v7, v23, v7
    s_cmp_lt_u32 s44, 6
    s_cbranch_scc1 .Lt_sum_low
    s_cmp_eq_u32 s44, 11
    s_cbranch_scc1 .Lt_sum_11
    s_cmp_eq_u32 s44, 10
    s_cbranch_scc1 .Lt_sum_10
    s_cmp_eq_u32 s44, 9
    s_cbranch_scc1 .Lt_sum_9
    s_cmp_eq_u32 s44, 8
    s_cbranch_scc1 .Lt_sum_8
    s_cmp_eq_u32 s44, 7
    s_cbranch_scc1 .Lt_sum_7
    s_branch .Lt_sum_6
.Lt_sum_low:
    s_cmp_eq_u32 s44, 5
    s_cbranch_scc1 .Lt_sum_5
    s_cmp_eq_u32 s44, 4
    s_cbranch_scc1 .Lt_sum_4
    s_cmp_eq_u32 s44, 3
    s_cbranch_scc1 .Lt_sum_3
    s_cmp_eq_u32 s44, 2
    s_cbranch_scc1 .Lt_sum_2
    s_cmp_eq_u32 s44, 1
    s_cbranch_scc1 .Lt_sum_1
    s_branch .Lt_sum_0
.Lt_no_body:
    s_bitcmp1_b32 s41, 4
    s_cbranch_scc0 .Ln_no_body
.Lt_torn:
    s_bitcmp1_b32 s41, 5                /* as if nobody had seen a wheel */
    s_cselect_b32 s44, s40, 0
    s_andn2_b32 s41, s41, 48
    s_branch .Ln_unverified

.Lt_steep:
    v_cmp_gt_f32_e64 vcc, |v10|, |v11|  /*   and more to the side than down: hardly any road */
    s_and_b64 s[2:3], vcc, s[2:3]
    s_cbranch_scc0 .Lt_steep_back
    v_sub_f32 v26, v10, v8              /* s[2:3] = lanes whose vector is not that of p */
    v_sub_f32 v27, v11, v9
    v_add_f32_e64 v26, |v26|, |v27|
    v_mul_f32 v26, v26, v26
    v_mul_f32 v26, 0.5, v26
    v_cmp_lt_f32 vcc, v31, v26
    s_and_b64 s[2:3], vcc, s[2:3]
    s_cbranch_scc0 .Lt_steep_back
    s_mov_b32 s43, 2
.Lt_steep_look:
    v_sub_f32 v6, v24, v10
    v_sub_f32 v7, v25, v11
    v_add_f32 v6, v6, v4
    v_add_f32 v7, v7, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[2:3]
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v22, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_fma_f32 v23, 0x3e19999a, v31, 4.0 /* 0.15 of the motion + 4 texels */
    v_mul_f32 v28, 3.0, v12
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v20, v10
    v_sub_f32 v27, v21, v11
    v_add_f32_e64 v29, |v26|, |v27|
    v_cmp_ge_f32 vcc, v23, v29          /* the same motion */
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_ge_f32 vcc, v28, v22          /* and the same depth */
    s_and_b64 s[2:3], s[2:3], vcc
    v_mul_f32 v28, 3.0, v22
    v_cmp_ge_f32 vcc, v28, v12
    s_and_b64 vcc, vcc, s[2:3]
    v_cndmask_b32 v26, 0, v26, vcc
    v_cndmask_b32 v27, 0, v27, vcc
    v_add_f32 v10, v10, v26
    v_add_f32 v11, v11, v27
    v_fmac_f32_e32 v24, s86, v26
    v_fmac_f32_e32 v25, s86, v27
    v_cndmask_b32 v12, v12, v22, vcc
    v_cmp_lt_f32_e64 s[2:3], 1.5, v29   /* off by more than that: a second time, and no more */
    s_and_b64 s[2:3], s[2:3], vcc
    s_cselect_b32 s43, s43, 0
    s_lshr_b32 s43, s43, 1              /* 2, 1, 0 */
    s_cbranch_scc1 .Lt_steep_look
    s_branch .Lt_steep_back

/* The light stands still on the screen over the road that runs out below (fg_rho.s: a car seen from behind). What only
 * N-1 has would bring the shadow of the car and its lights along, and so would what the car hid there: curr(p). */
.Ln_still:                              /* s[80:81] = in N-1 something stood there that does not move with it */
    v_add_f32_e64 v26, |v20|, |v21|
    v_mul_f32 v26, 4.0, v26
    v_cmp_ge_f32 vcc, v31, v26
    s_and_b64 vcc, vcc, s[46:47]
    s_and_b64 s[80:81], vcc, s[96:97]
    s_and_b64 s[80:81], s[80:81], s[2:3]
    v_sub_f32 v26, v8, v10              /* and p itself shows the road in N, not the car */
    v_sub_f32 v27, v9, v11
    v_add_f32_e64 v26, |v26|, |v27|
    v_cvt_flr_i32_f32 v0, v4
    v_mov_b32 v1, v7
    image_load v[0:1], v[0:1], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v27, 0.5, v31
    v_cmp_ge_f32 vcc, v27, v26
    s_and_b64 s[80:81], s[80:81], vcc
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v0, |v0|, |v1|        /* and it stands straight above p too: under the car, not beside it */
    v_mul_f32 v0, 4.0, v0
    v_cmp_ge_f32 vcc, v31, v0
    s_and_b64 s[80:81], s[80:81], vcc
    s_branch .Ln_still_back
/* The road that has run out below in N, and the small pass did not say that the light stands still: under a car that stands on the screen it does all the
 * same. N-1 has only its shadow there: a black strip at the lower edge. One look per lane at the vectors of N-1, 224 texels to each side and up to 224 above p */
.Lo_car:
    v_sub_f32 v20, v25, v11
    v_add_f32 v20, v20, v5
    v_cvt_rpi_i32_f32 v20, v20
    v_cmp_le_u32 vcc, s37, v20
    s_mov_b64 s[2:3], vcc
    v_cmp_lt_f32 vcc, 0x42400000, v31
    s_and_b64 vcc, vcc, s[2:3]
    s_cbranch_scc0 .Ln_below_back
    v_and_b32 v0, 7, v2
    v_and_b32 v1, 7, v3
    v_lshlrev_b32 v0, 6, v0
    v_lshlrev_b32 v1, 5, v1
    v_cvt_f32_u32 v0, v0
    v_cvt_f32_u32 v1, v1
    v_add_f32 v0, v0, v4
    v_add_f32 v0, 0xc3600000, v0
    v_sub_f32 v1, v5, v1
    v_cvt_flr_i32_f32 v0, v0
    v_cvt_flr_i32_f32 v1, v1
    v_cmp_gt_u32_e64 s[2:3], s36, v0    /* outside of the screen a load reads 0 */
    image_load v[0:1], v[0:1], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v0, |v0|, |v1|
    v_mul_f32 v0, 4.0, v0
    v_cmp_gt_f32 vcc, v31, v0
    s_and_b64 vcc, vcc, s[2:3]
    s_cbranch_scc0 .Ln_below_back
.Ln_below:
    v_sub_f32 v20, v25, v11             /* the very place that .Ln_search found for it: a guess left a strip of N-1 between the two */
    v_add_f32 v20, v20, v5
    v_cvt_rpi_i32_f32 v20, v20          /* .Lm_tap says no from two thirds of the last row on */
    v_cmp_le_u32 vcc, s37, v20          /* its place in N is above or below the screen, whoever found it */
    s_and_b64 vcc, vcc, s[96:97]
    s_or_b64 vcc, vcc, s[80:81]
    s_bcnt1_i32_b64 s43, vcc
    v_cmp_lt_f32_e64 s[2:3], 0x3e4ccccd, v30
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_gt_f32_e64 s[46:47], 0x42c00000, v31
    s_and_b64 s[2:3], s[2:3], s[46:47]
    s_bcnt1_i32_b64 s45, s[2:3]
    s_lshl_b32 s45, s45, 1
    s_cmp_gt_u32 s45, s43               /* most of the block changed: a mark on the road went by. Not where the car stood in N-1 */
    s_cselect_b64 vcc, s[80:81], vcc
    s_andn2_b64 s[58:59], s[58:59], vcc
    s_andn2_b64 s[48:49], s[48:49], vcc
    s_andn2_b64 s[50:51], s[50:51], vcc
    s_andn2_b64 s[96:97], s[96:97], vcc
    /* curr(p) becomes a place in N like any other, so that .Ln_rim keeps it off the edge of the car. A block without anything
     * else and without a car right above any of its texels goes to .Ln_static instead */
    s_cbranch_scc1 .Ln_below_place
    v_cvt_flr_i32_f32 v0, v4
    v_add_f32 v1, -1.0, v5
    v_cvt_flr_i32_f32 v1, v1
    image_load v20, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v21, 0x3f87ae14, v15
    s_mov_b64 s[2:3], vcc
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v20, v21
    s_or_b64 s[94:95], s[94:95], s[2:3] /* .Ln_static: what changed there is the road that ran, not the light. No blend of two roads */
    s_and_b64 vcc, vcc, s[2:3]
    s_cselect_b64 vcc, s[2:3], 0
.Ln_below_place:
    v_cndmask_b32 v24, v24, v10, vcc
    v_cndmask_b32 v25, v25, v11, vcc
    v_cndmask_b32 v12, v12, v15, vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_or_b64 s[96:97], s[96:97], vcc
    s_cselect_b64 s[2:3], s[60:61], 0   /* and so do, in such a block, the lanes for which nothing was found */
    s_andn2_b64 vcc, s[2:3], s[96:97]
    v_cndmask_b32 v10, v10, v8, vcc
    v_cndmask_b32 v11, v11, v9, vcc
    v_cndmask_b32 v24, v24, v8, vcc
    v_cndmask_b32 v25, v25, v9, vcc
    v_cndmask_b32 v12, v12, v15, vcc
    v_add_f32_e64 v20, |v8|, |v9|
    v_cndmask_b32 v31, v31, v20, vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_or_b64 s[96:97], s[96:97], vcc
    /* p shows the car in N and showed the road that runs in N-1: the road that comes free under the car. The light stands
     * still, so it is what was at p in N-1, not a piece of road from elsewhere. v20 = |v8| + |v9| */
    v_mul_f32 v20, 4.0, v20
    v_cmp_ge_f32_e64 s[2:3], v31, v20
    v_cmp_lt_f32 vcc, 0x42000000, v31
    s_and_b64 s[2:3], s[2:3], vcc
    s_and_b64 s[2:3], s[2:3], s[96:97]
    s_cbranch_scc0 .Ln_below_back       /* no lane: nothing to read */
    v_cvt_flr_i32_f32 v26, v4
    v_cvt_flr_i32_f32 v27, v5
    image_load v21, v[26:27], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[28:29], v[26:27], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D /* again: the sky and the wheels use v[28:29] */
    s_waitcnt vmcnt(0)
    v_cmp_ge_f32 vcc, v15, v21          /* N shows something nearer there than N-1 did: the car, not the sky behind a building */
    s_and_b64 s[2:3], s[2:3], vcc
    v_fma_f32 v26, s88, v28, -v10
    v_fma_f32 v27, s88, v29, -v11
    v_add_f32_e64 v26, |v26|, |v27|
    v_mul_f32 v27, 0.5, v31
    v_cmp_ge_f32 vcc, v27, v26
    s_and_b64 vcc, vcc, s[2:3]
    v_cndmask_b32_e64 v24, v24, 0, vcc
    v_cndmask_b32_e64 v25, v25, 0, vcc
    s_andn2_b64 s[58:59], s[58:59], vcc
    s_or_b64 s[48:49], s[48:49], vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_branch .Ln_below_back

/* WHAT STANDS ON THE SCREEN NEVER LENDS ITS COLOUR TO WHAT RUNS. s[46:47] = lanes that move and would take a picture from
 * N-1. If that place (v[24:25]) hardly moved in N-1, it shows the car of the player, seen from behind, over the road that
 * came out from under it. The depth does not tell them apart: the road was as far away then as the car. If the car were
 * over p at t, it would have been found as the nearest surface. So N alone; or curr(p), when only N-1 had it or when the
 * road runs out below: under the car its shadow and its lights stand still. This does not depend on fg_rho.s.
 * Not when all of N-1 stood still (a camera that starts to turn): then p did not move either, and N moves at that place. */
.Ln_stands:
    /* What passes close by grows on the screen: its vectors change so much along the way that the one found is still off by some pixels, and
     * windows, doors and letters came out twice. Then the vector once more, at the place in N that came out: see .Lt_steep */
    v_cmp_lt_f32 vcc, 0x3d2c0831, v12      /* nearer than that only, */
    s_and_b64 s[2:3], vcc, s[46:47]
    s_cbranch_scc1 .Lt_steep
.Lt_steep_back:
    v_add_f32 v6, v4, v24
    v_add_f32 v7, v5, v25
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[46:47]
    image_load v[20:21], v[6:7], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_cvt_flr_i32_f32 v26, v4
    v_cvt_flr_i32_f32 v27, v5
    /* Half of the motion, at the pace of N, where both frames have the surface: at a depth so alike it moved by 2/3 of it at
     * least. A quarter where only N-1 has it: v31 is a guess there, and what comes past close by was far slower before */
    v_cndmask_b32_e64 v1, 2.0, 4.0, s[48:49]
    v_mul_f32 v28, s88, v1
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v29, |v20|, |v21|
    v_mul_f32 v29, v29, v28
    v_cmp_ge_f32 vcc, v31, v29
    s_and_b64 s[46:47], s[46:47], vcc
    s_cbranch_scc0 .Ln_stands_back
    v_mov_b32 v0, v26
    v_mov_b32 v1, v7
    s_mov_b64 exec, s[46:47]
    image_load v[0:1], v[0:1], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v[13:14], v[26:27], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v[22:23], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v29, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_sub_f32 v26, v8, v10              /* p shows the road in N, as in .Ln_still */
    v_sub_f32 v27, v9, v11
    v_add_f32_e64 v26, |v26|, |v27|
    v_mul_f32 v27, 0.5, v31
    v_cmp_ge_f32_e64 s[2:3], v27, v26
    v_cmp_gt_f32 vcc, 0xc2400000, v11   /* and it runs out below */
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_ge_f32_e64 vcc, -v11, |v10|
    s_and_b64 s[2:3], s[2:3], vcc
    s_waitcnt vmcnt(0)
    v_sub_f32 v29, v29, v15             /* or p is part of it: a tyre, which spins its own way */
    v_mul_f32 v27, 0x3e19999a, v15
    v_cmp_le_f32_e64 vcc, |v29|, v27
    s_or_b64 s[2:3], s[2:3], vcc
    v_add_f32_e64 v0, |v0|, |v1|        /* and straight above p it stands too: under the car, not beside it */
    v_mul_f32 v0, v0, v28
    v_cmp_ge_f32 vcc, v31, v0
    s_and_b64 s[2:3], s[2:3], vcc
    s_or_b64 s[2:3], s[2:3], s[48:49]
    v_add_f32_e64 v13, |v13|, |v14|
    v_mul_f32 v13, v13, v28
    v_cmp_lt_f32_e64 s[98:99], v31, v13
    v_fma_f32 v20, s88, v20, -v22       /* what stands goes on as it did: the same motion there in N. An arm that begins to swing was slow a frame ago too, */
    v_fma_f32 v21, s88, v21, -v23       /* but it is gone from there */
    v_add_f32_e64 v20, |v20|, |v21|
    v_mul_f32 v20, 4.0, v20
    v_add_f32_e64 v22, |v22|, |v23|
    v_mul_f32 v22, v1, v22
    v_max_f32 v22, v22, v20
    v_cmp_ge_f32 vcc, v31, v22
    s_or_b64 vcc, vcc, s[98:99]
    s_and_b64 vcc, vcc, s[46:47]
    s_and_b64 s[2:3], s[2:3], vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_andn2_b64 s[58:59], s[58:59], vcc
    s_andn2_b64 s[48:49], s[48:49], vcc
    v_cndmask_b32_e64 v24, v24, v10, s[2:3] /* curr(p), as in .Ln_below */
    v_cndmask_b32_e64 v25, v25, v11, s[2:3]
    v_cndmask_b32_e64 v12, v12, v15, s[2:3]
    s_branch .Ln_stands_back

.Ln_perspective:                        /* vcc = lanes seen in N-1 without a comparable vector: depth gives the pace */
    v_add_f32 v20, 0x358637bd, v22      /* + 1e-6: two zeros give t */
    v_mul_f32 v20, s85, v20
    v_add_f32 v21, 0x358637bd, v12
    v_fma_f32 v21, -s84, v21, v20
    v_rcp_f32 v21, v21
    v_mul_f32 v20, v20, v21
    v_mul_f32 v21, v20, v10
    v_mul_f32 v20, v20, v11
    v_cndmask_b32 v24, v24, v21, vcc
    v_cndmask_b32 v25, v25, v20, vcc
    s_branch .Ln_curved

.Ln_hidden:                             /* s[50:51] = lanes that N-1 did not see: no old vector of their own */
    /* The motion changes along the way as the field of N does: ahead of the point, where it is going, by so much; so
     * where it came from, by the opposite */
    v_add_f32_e64 v26, -1.0, s84
    v_fma_f32 v6, v26, v10, v4
    v_fma_f32 v7, v26, v11, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[50:51]
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_mul_f32 v27, 0.5, v31
    v_max_f32 v27, 2.0, v27
    s_waitcnt vmcnt(0)
    v_sub_f32 v20, v20, v10
    v_sub_f32 v21, v21, v11
    v_add_f32_e64 v26, |v20|, |v21|
    v_cmp_ge_f32 vcc, v27, v26
    s_and_b64 vcc, vcc, s[50:51]
    v_fma_f32 v20, -s87, v20, v24
    v_fma_f32 v21, -s87, v21, v25
    v_cndmask_b32 v24, v24, v20, vcc
    v_cndmask_b32 v25, v25, v21, vcc
    s_branch .Ln_hidden_back

/* What goes by and has left the screen in N: the small pass says how far it went, s56 below 0. It is asked for in N-1 by every lane, also by those that found
 * what is behind it. How it goes on from there: as in fg_inter_pre.s, by how much its vectors change across 12 texels */
.Lz_prev:
    s_sext_i32_i8 s43, s56
    s_bfe_i32 s45, s56, 0x70008
    s_lshl_b32 s43, s43, 2
    s_lshl_b32 s45, s45, 2
    s_mov_b32 s56, 0
    v_cvt_f32_i32 v13, s43
    v_cvt_f32_i32 v14, s45
    v_fma_f32 v6, s85, v13, v4
    v_fma_f32 v7, s85, v14, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v[20:21], v[6:7], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v23, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, 12, v6
    image_load v0, v[6:7], s[64:71] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v1, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, -24, v6
    image_load v26, v[6:7], s[64:71] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v27, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v1, v1, v23
    v_sub_f32 v27, v27, v23
    v_mul_f32 v22, 0x3d4ccccd, v23
    v_sub_f32 v0, v0, v20
    v_sub_f32 v26, v20, v26
    v_cmp_ge_f32_e64 vcc, v22, |v27|
    v_cndmask_b32 v26, 0, v26, vcc
    v_cmp_ge_f32_e64 vcc, v22, |v1|
    v_cndmask_b32 v0, v26, v0, vcc
    v_mul_f32 v0, 0x3daaaaab, v0        /* 1 / 12 */
    v_mul_f32_e64 v1, s85, s88
    v_fma_f32 v1, v1, v0, v0
    v_fmac_f32_e32 v0, s88, v0
    v_add_f32 v0, 1.0, v0
    v_add_f32 v1, 1.0, v1
    v_max_f32 v0, 0.5, v0
    v_max_f32 v1, 0.5, v1
    v_rcp_f32 v0, v0
    v_rcp_f32 v1, v1
    v_mul_f32 v1, s85, v1
    v_mul_f32 v20, s88, v20
    v_mul_f32 v21, s88, v21
    v_sub_f32 v26, v20, v13
    v_sub_f32 v27, v21, v14
    v_add_f32_e64 v26, |v26|, |v27|
    v_add_f32_e64 v27, |v13|, |v14|
    v_mul_f32 v27, 0.5, v27
    v_cmp_ge_f32_e64 s[2:3], v27, v26   /* it is that thing, */
    v_mul_f32 v26, 0x3f87ae14, v12
    v_cmp_gt_f32 vcc, v23, v26          /*   nearer than what was found, */
    s_and_b64 s[2:3], s[2:3], vcc
    v_mul_f32 v13, v20, v0              /* its next vector, */
    v_mul_f32 v14, v21, v0
    v_mul_f32 v26, v20, v1              /* its way to t, */
    v_mul_f32 v27, v21, v1
    v_add_f32 v6, v4, v26               /*   and N does not show something farther where it would be */
    v_add_f32 v7, v5, v27
    v_sub_f32 v6, v6, v13
    v_sub_f32 v7, v7, v14
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v22, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_cmp_le_u32_e64 s[46:47], s36, v6
    v_cmp_le_u32 vcc, s37, v7
    s_or_b64 s[46:47], s[46:47], vcc
    s_waitcnt vmcnt(0)
    v_mul_f32 v22, 0x3f87ae14, v22
    v_cmp_ge_f32 vcc, v22, v23
    s_or_b64 vcc, vcc, s[46:47]
    s_and_b64 vcc, vcc, s[2:3]
    s_andn2_b64 vcc, vcc, s[92:93]
    v_cndmask_b32 v10, v10, v13, vcc
    v_cndmask_b32 v11, v11, v14, vcc
    v_cndmask_b32 v12, v12, v23, vcc
    v_cndmask_b32 v24, v24, v26, vcc
    v_cndmask_b32 v25, v25, v27, vcc
    v_add_f32_e64 v31, |v10|, |v11|
    s_or_b64 s[96:97], s[96:97], vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_or_b64 s[48:49], s[48:49], vcc
    s_andn2_b64 s[58:59], s[58:59], vcc
    s_branch .Ln_ready
/* Surfaces of N-1 that are hidden in N. Same looks, forwards: first with the vector N-1 had at p, then with that
 * of N. s[2:3] = found, v[0:1] its vector, v23 its depth, s[46:47] = lanes that look. */
.Ln_search:
    v_rcp_f32 v14, s85                  /* one output pixel / t, 0.09 / t */
    v_mul_f32 v13, 0x3f2aaaab, v14
    v_readfirstlane_b32 s38, v13
    v_mul_f32 v13, 0x3db851ec, v14
    v_min_f32 v13, 0x3f666666, v13
    v_readfirstlane_b32 s42, v13
    s_mov_b64 s[2:3], 0
    s_mov_b32 s45, 0
    v_mov_b32 v13, v28
    v_mov_b32 v14, v29
    s_and_b64 s[46:47], s[98:99], s[90:91]
    s_cbranch_scc0 .Ln_s_own
.Ln_s_look:
    v_fma_f32 v6, s85, v13, v4
    v_fma_f32 v7, s85, v14, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[46:47]
    image_load v[20:21], v[6:7], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v22, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_add_f32_e64 v26, |v13|, |v14|
    v_mul_f32 v26, s42, v26
    v_max_f32 v26, s38, v26
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32_e64 s[90:91], 0xc59c4000, v20
    v_mul_f32 v20, s88, v20
    v_mul_f32 v21, s88, v21
    v_sub_f32 v27, v20, v13
    v_sub_f32 v6, v21, v14
    v_add_f32_e64 v27, |v27|, |v6|
    v_cmp_ge_f32 vcc, v26, v27
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v0, v0, v20, vcc
    v_cndmask_b32 v1, v1, v21, vcc
    v_cndmask_b32 v23, v23, v22, vcc
    s_or_b64 s[2:3], s[2:3], vcc
    s_andn2_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[46:47], s[46:47], s[90:91]
    s_cselect_b32 s43, 1, 0             /* some lane found another vector */
    v_mov_b32 v13, v20
    v_mov_b32 v14, v21
    s_xor_b32 s45, s45, 1               /* 0 1: with the vector of N-1; 2 3: with that of N */
    s_and_b32 s43, s43, s45
    s_cbranch_scc1 .Ln_s_look
    s_cmp_gt_u32 s45, 1
    s_cbranch_scc1 .Ln_s_found
.Ln_s_own:
    s_mov_b32 s45, 2
    v_add_f32_e64 v26, |v8|, |v9|
    v_cmp_lt_f32 vcc, 0, v26
    v_mov_b32 v13, v8
    v_mov_b32 v14, v9
    s_andn2_b64 s[46:47], s[98:99], s[2:3]
    s_and_b64 s[46:47], s[46:47], vcc
    s_cbranch_scc1 .Ln_s_look
.Ln_s_found:
    s_cmp_lg_u64 s[2:3], 0
    s_cbranch_scc0 .Ln_sky
    /* Its next vector: as much more as the last one grew, if it is the same surface */
    s_and_b32 s43, s53, 0x7fffffff
    s_cselect_b32 s43, s43, 1.0
    v_add_f32_e64 v26, s85, s43
    v_fma_f32 v6, v26, v0, v4
    v_fma_f32 v7, v26, v1, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[2:3]
    image_load v[20:21], v[6:7], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v22, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_add_f32_e64 v27, |v0|, |v1|
    v_mul_f32 v27, 0.5, v27
    v_max_f32 v27, 2.0, v27
    s_mov_b32 s43, 0x3fc00000           /* 1.5 */
    v_fma_f32 v6, s43, v23, s89
    s_waitcnt vmcnt(0)
    v_fma_f32 v13, s88, v20, -v0
    v_fma_f32 v14, s88, v21, -v1
    v_add_f32_e64 v26, |v13|, |v14|
    v_cmp_ge_f32_e64 s[46:47], v27, v26
    v_cmp_le_f32 vcc, v22, v6
    s_and_b64 s[46:47], s[46:47], vcc
    v_fma_f32 v6, s43, v22, s89
    v_cmp_le_f32 vcc, v23, v6
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v13, 0, v13, vcc
    v_cndmask_b32 v14, 0, v14, vcc
    v_sub_f32 v13, v0, v13
    v_sub_f32 v14, v1, v14
    v_sub_f32 v26, v8, v28              /* the camera speeds up or turns harder: what the vector at p itself grew */
    v_sub_f32 v27, v9, v29
    v_add_f32_e64 v6, |v26|, |v27|
    v_add_f32_e64 v7, |v8|, |v9|
    v_mul_f32 v7, 0x3e4ccccd, v7        /* 0.2: more than that is another surface */
    v_max_f32 v7, 1.0, v7
    v_cmp_ge_f32 vcc, v7, v6
    v_cndmask_b32 v26, 0, v26, vcc
    v_cndmask_b32 v27, 0, v27, vcc
    v_add_f32 v13, v13, v26
    v_add_f32 v14, v14, v27
    /* Better, where N shows the same surface at p (the road that runs out of the screen): N says itself how its vectors
     * grow along the way, from the place as far back as this one lies ahead */
    v_fma_f32 v6, -s84, v8, v4
    v_fma_f32 v7, -s84, v9, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[2:3]
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_add_f32_e64 v22, |v8|, |v9|
    v_mul_f32 v22, 0x3eb33333, v22
    v_max_f32 v22, 2.0, v22
    v_sub_f32 v26, v13, v8
    v_sub_f32 v27, v14, v9
    v_add_f32_e64 v26, |v26|, |v27|
    v_cmp_ge_f32_e64 s[46:47], v22, v26
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v8, v20
    v_sub_f32 v27, v9, v21
    v_add_f32_e64 v6, |v26|, |v27|
    v_cmp_ge_f32 vcc, v22, v6
    s_and_b64 vcc, vcc, s[46:47]
    v_add_f32 v26, v26, v8
    v_add_f32 v27, v27, v9
    v_cndmask_b32 v13, v13, v26, vcc
    v_cndmask_b32 v14, v14, v27, vcc
    v_mul_f32 v20, s86, v13
    v_mul_f32 v21, s86, v14
    v_fmac_f32_e32 v20, s87, v0
    v_fmac_f32_e32 v21, s87, v1
    /* If N shows something farther all around its place there, it is not hidden: wrong guess */
    v_add_f32 v6, v4, v20
    v_add_f32 v7, v5, v21
    v_sub_f32 v6, v6, v13
    v_sub_f32 v7, v7, v14
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    v_cmp_gt_u32_e64 s[46:47], s36, v6
    v_cmp_gt_u32 vcc, s37, v7
    s_and_b64 s[46:47], s[46:47], vcc
    s_mov_b64 exec, s[2:3]
    image_load v22, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, -2, v6
    image_load v26, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, 4, v6
    image_load v27, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, -2, v6
    v_add_nc_u32 v7, -2, v7
    image_load v0, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v7, 4, v7
    image_load v1, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    s_waitcnt vmcnt(0)
    v_max3_f32 v22, v22, v26, v27
    v_max3_f32 v22, v22, v0, v1
    v_fma_f32 v22, 0x3f87ae14, v22, s89
    v_cmp_gt_f32 vcc, v23, v22
    s_and_b64 vcc, vcc, s[46:47]
    s_andn2_b64 vcc, s[2:3], vcc
    v_cndmask_b32 v10, v10, v13, vcc
    v_cndmask_b32 v11, v11, v14, vcc
    v_cndmask_b32 v12, v12, v23, vcc
    v_cndmask_b32 v24, v24, v20, vcc
    v_cndmask_b32 v25, v25, v21, vcc
    v_add_f32_e64 v31, |v10|, |v11|
    s_or_b64 s[96:97], s[96:97], vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_or_b64 s[48:49], s[48:49], vcc
    s_nor_b64 s[98:99], s[96:97], s[92:93]
    s_cbranch_scc0 .Ln_ready

/* SKY: the game writes no vectors there (-10000). It turns with the camera, so the farthest surface around the block
 * that has a vector moves almost like it. With none around, the farthest of the whole frame (fg_rho.s), so that no block
 * stays behind while its neighbours move.
 * Where to look: 64 texels in a row and 64 in a column, through the place in N that the motion of the frame gives. A power line, a
 * branch or a cable, one or two texels wide, is hit by one of 64 scattered texels in one block of four: the others showed the sky, and
 * the line came and went 30 times a second. It cannot get past a row and a column. */
.Ln_sky:
    s_load_dwordx4 s[44:47], s[0:1], 0xc0 glc dlc
    v_and_b32 v0, 7, v2
    v_and_b32 v1, 7, v3
    v_lshl_add_u32 v0, v1, 3, v0        /* 0 to 63 */
    s_waitcnt lgkmcnt(0)
    s_andn2_b32 s47, s46, 1             /* the motion for the whole frame, s[46:47]; the lowest bit is a flag */
    s_mov_b32 s46, s44
    v_fma_f32 v6, s84, s46, v4
    v_fma_f32 v7, s84, s47, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    v_readfirstlane_b32 s40, v6
    v_readfirstlane_b32 s45, v7
    s_add_u32 s40, s40, 3               /* the middle of the block */
    s_add_u32 s45, s45, 3
    v_add_nc_u32 v28, -32, v0           /* every texel up to 16 to each side, beyond it one of three up to 64: a lamp post runs faster than a line */
    v_med3_i32 v1, v28, -16, 16
    v_sub_nc_u32 v1, v28, v1
    v_lshl_add_u32 v28, v1, 1, v28
    v_add_nc_u32 v28, s40, v28
    v_mov_b32 v29, s45
    v_mov_b32 v26, s40
    v_add3_u32 v27, s45, v0, -32
    image_load v22, v[28:29], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_mov_b32 s44, 0
    v_mov_b32 v23, 0
    v_cmp_eq_f32 vcc, 0, v15            /* does N show the sky here at all? If not, no lines: the row alone, for what is far away */
    s_and_b64 vcc, vcc, s[98:99]
    s_cselect_b32 s45, 1, 0             /* 1 = lines, 2 = one was found, s38 and s40 = its motion */
    s_cbranch_scc0 .Lc_row
    image_load v23, v[26:27], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
.Lc_row:
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32_e64 s[2:3], 0, v22
    v_cmp_lt_f32_e64 s[90:91], 0, v23
    s_or_b64 vcc, s[2:3], s[90:91]
    s_cbranch_scc0 .Lc_nothing
    s_mov_b64 exec, s[2:3]
    image_load v[20:21], v[28:29], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, s[90:91]
    image_load v[13:14], v[26:27], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2
    s_mov_b64 exec, -1
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32 vcc, 0xc59c4000, v20
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_lt_f32 vcc, 0xc59c4000, v13
    s_and_b64 s[90:91], s[90:91], vcc
    v_cndmask_b32_e64 v22, 4.0, v22, s[2:3]
    v_cndmask_b32_e64 v23, 4.0, v23, s[90:91]
    /* The farthest, for the sky */
    v_cmp_lt_f32 vcc, v23, v22
    v_cndmask_b32 v26, v20, v13, vcc
    v_cndmask_b32 v27, v21, v14, vcc
    v_min_f32 v0, v22, v23
    v_min_f32_dpp v1, v0, v0 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v1, v1, v1 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v1, v1, v1 row_half_mirror row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v1, v1, v1 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v1, 0
    v_readlane_b32 s43, v1, 16
    s_min_u32 s40, s40, s43
    v_readlane_b32 s43, v1, 32
    s_min_u32 s40, s40, s43
    v_readlane_b32 s43, v1, 48
    s_min_u32 s40, s40, s43
    s_lshl_b32 s43, s46, 1              /* a lamp post, a car or a wall close by does not move like the sky: when that hardly turns (and */
    s_sub_u32 s43, s43, 1               /* there is a motion of it for the frame), only what is far away tells */
    s_cmp_lt_u32 s43, 0x84800000
    s_cselect_b32 s43, 0x3b83126f, 4.0
    s_cmp_lt_u32 s40, s43
    s_cbranch_scc0 .Lc_lines
    v_cmp_eq_u32 vcc, s40, v0
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s38, v26, s43
    v_readlane_b32 s42, v27, s43
    s_or_b32 s43, s46, s47              /* nor a power line 50 m away, from a fast car: not farther from the motion of the frame than 4 texels and that again */
    s_cbranch_scc0 .Lc_farthest
    v_mov_b32 v6, s46
    v_mov_b32 v7, s47
    v_subrev_f32 v0, s38, v6
    v_subrev_f32 v1, s42, v7
    v_add_f32_e64 v0, |v0|, |v1|
    v_add_f32_e64 v1, |v6|, |v7|
    v_add_f32 v1, 4.0, v1
    v_cmp_gt_f32 vcc, v1, v0
    s_cbranch_vccz .Lc_lines
.Lc_farthest:
    s_mov_b32 s46, s38
    s_mov_b32 s47, s42
.Lc_lines:
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Ln_sky_frame
    /* A LINE. Four motions to try, those of the first hit on each side: right, left, below, above. 16 lanes each, over the whole block: which one brings something here? */
    s_mov_b32 s42, 0
    s_mov_b32 s43, s3
    s_ff1_i32_b64 s40, s[42:43]
    s_cmp_lg_u32 s43, 0
    v_readlane_b32 s38, v20, s40
    v_readlane_b32 s40, v21, s40
    s_cselect_b32 s38, s38, 0xc61c4000  /* none: -10000, and that is off the screen */
    v_mov_b32 v0, s38
    v_mov_b32 v1, s40
    v_and_b32 v6, 7, v3
    s_mov_b32 s3, 0
    s_flbit_i32_b64 s40, s[2:3]
    s_sub_u32 s40, 63, s40
    s_cmp_lg_u32 s2, 0
    v_readlane_b32 s38, v20, s40
    v_readlane_b32 s40, v21, s40
    s_cselect_b32 s38, s38, 0xc61c4000
    v_cmp_lt_u32 vcc, 1, v6
    v_cndmask_b32_e64 v0, v0, s38, vcc
    v_cndmask_b32_e64 v1, v1, s40, vcc
    s_mov_b32 s43, s91
    s_ff1_i32_b64 s40, s[42:43]
    s_cmp_lg_u32 s43, 0
    v_readlane_b32 s38, v13, s40
    v_readlane_b32 s40, v14, s40
    s_cselect_b32 s38, s38, 0xc61c4000
    v_cmp_lt_u32 vcc, 3, v6
    v_cndmask_b32_e64 v0, v0, s38, vcc
    v_cndmask_b32_e64 v1, v1, s40, vcc
    s_mov_b32 s91, 0
    s_flbit_i32_b64 s40, s[90:91]
    s_sub_u32 s40, 63, s40
    s_cmp_lg_u32 s90, 0
    v_readlane_b32 s38, v13, s40
    v_readlane_b32 s40, v14, s40
    s_cselect_b32 s38, s38, 0xc61c4000
    v_cmp_lt_u32 vcc, 5, v6
    v_cndmask_b32_e64 v0, v0, s38, vcc
    v_cndmask_b32_e64 v1, v1, s40, vcc
    /* lane (x, y) looks at pixel (x, 3 x + 4 y & 7) of the block */
    v_and_b32 v7, 7, v2
    v_mad_u32_u24 v13, v7, 3, 0
    v_lshl_add_u32 v13, v6, 2, v13
    v_and_b32 v13, 7, v13
    v_sub_nc_u32 v13, v13, v6
    v_cvt_f32_i32 v13, v13
    v_rcp_f32 v14, s83
    v_fma_f32 v7, v13, v14, v5
    v_fma_f32 v6, s84, v0, v4
    v_fmac_f32_e32 v7, s84, v1
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v22, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_f32_e64 v26, |v0|, |v1|
    v_mul_f32 v26, 0x3e800000, v26
    v_add_f32 v26, 2.0, v26
    s_waitcnt vmcnt(0)
    v_sub_f32 v20, v20, v0              /* only if it moves like that: a post beside the leaves has a motion of its own */
    v_sub_f32 v21, v21, v1
    v_add_f32_e64 v20, |v20|, |v21|
    v_cmp_gt_f32 vcc, v26, v20
    v_cndmask_b32 v22, 0, v22, vcc
    v_max_f32_dpp v23, v22, v22 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v23, v23, v23 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v23, v23, v23 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v23, v23, v23 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v23, 0
    v_readlane_b32 s43, v23, 16
    s_max_u32 s40, s40, s43
    v_readlane_b32 s43, v23, 32
    s_max_u32 s40, s40, s43
    v_readlane_b32 s43, v23, 48
    s_max_u32 s40, s40, s43
    s_cmp_eq_u32 s40, 0
    s_cbranch_scc1 .Ln_sky_frame        /* none of them */
    v_cmp_eq_u32 vcc, s40, v22
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s38, v0, s43
    v_readlane_b32 s42, v1, s43
    s_mov_b32 s45, 2
    /* It comes whole, with a texel of what is around it, from N alone: the picture shows a line wider than the depth does, and both frames would show it twice, side by side.
     * Its place at the time to show: the vector of the texel that is found there, so that neighbouring blocks agree */
    s_mov_b32 s43, 0x3f933333
    v_fma_f32 v0, s84, s38, v4
    v_fma_f32 v1, s84, s42, v5
    v_cvt_flr_i32_f32 v6, v0
    v_cvt_flr_i32_f32 v7, v1
    v_add_f32 v13, s43, v0
    v_subrev_f32 v14, s43, v0
    v_add_f32 v26, s43, v1
    v_subrev_f32 v27, s43, v1
    v_cvt_flr_i32_f32 v13, v13
    v_cvt_flr_i32_f32 v28, v14
    v_cvt_flr_i32_f32 v26, v26
    v_cvt_flr_i32_f32 v1, v27
    v_mov_b32 v14, v7                   /* to the right v[13:14], left v[28:29], below v[26:27] swapped into v[22:23], above v[0:1] */
    v_mov_b32 v29, v7
    v_mov_b32 v22, v6
    v_mov_b32 v23, v26
    v_mov_b32 v0, v6
    image_load v20, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v21, v[13:14], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v26, v[28:29], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v27, v[22:23], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    image_load v22, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_cmp_lt_f32_e64 s[2:3], 0, v20     /* the middle first, else the nearest of the four */
    v_cmp_gt_f32 vcc, v21, v26
    v_cndmask_b32 v28, v28, v13, vcc
    v_max_f32 v26, v21, v26
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v27, v22
    v_cndmask_b32 v1, v1, v23, vcc
    v_max_f32 v22, v27, v22
    v_cmp_gt_f32 vcc, v26, v22
    v_cndmask_b32 v0, v0, v28, vcc
    v_cndmask_b32 v1, v1, v29, vcc
    v_max_f32 v22, v26, v22
    v_cndmask_b32_e64 v0, v0, v6, s[2:3]
    v_cndmask_b32_e64 v1, v1, v7, s[2:3]
    v_cndmask_b32_e64 v22, v22, v20, s[2:3]
    s_mov_b32 s40, s42
    v_cmp_lt_f32 vcc, 0, v22
    s_and_b64 s[90:91], vcc, s[98:99]
    s_cbranch_scc0 .Ln_sky_frame
    s_mov_b64 exec, s[90:91]
    image_load v[20:21], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    s_waitcnt vmcnt(0)
    v_subrev_f32 v26, s38, v20
    v_subrev_f32 v27, s40, v21
    v_add_f32_e64 v26, |v26|, |v27|
    v_mov_b32 v6, s38
    v_mov_b32 v7, s40
    v_add_f32_e64 v27, |v6|, |v7|
    v_mul_f32 v27, 0x3e800000, v27
    v_add_f32 v27, 2.0, v27
    v_cmp_gt_f32 vcc, v27, v26          /* something else may lie beside it */
    s_and_b64 vcc, vcc, s[90:91]
    v_cndmask_b32 v10, v10, v20, vcc
    v_cndmask_b32 v11, v11, v21, vcc
    v_cndmask_b32 v12, v12, v22, vcc
    v_mul_f32 v26, s85, v20
    v_mul_f32 v27, s85, v21
    v_cndmask_b32 v24, v24, v26, vcc
    v_cndmask_b32 v25, v25, v27, vcc
    s_or_b64 s[96:97], s[96:97], vcc
    s_or_b64 s[50:51], s[50:51], vcc
    s_andn2_b64 s[98:99], s[98:99], vcc
.Ln_sky_frame:
    s_mov_b32 s42, 1                    /* a piece of a motion was in it: .Li_over_back takes 0 for "no depth" */
    s_or_b32 s43, s46, s47
    s_cbranch_scc0 .Lc_no_sky
    v_fma_f32 v6, s84, s46, v4
    v_fma_f32 v7, s84, s47, v5
    v_fma_f32 v13, s85, s46, v4
    v_fma_f32 v14, s85, s47, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    v_cvt_flr_i32_f32 v13, v13
    v_cvt_flr_i32_f32 v14, v14
    s_mov_b64 exec, s[98:99]
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v[22:23], v[13:14], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_mov_b32 v26, s46
    v_mov_b32 v27, s47
    s_waitcnt vmcnt(0)
    v_cmp_ge_f32_e64 s[46:47], 0xc59c4000, v20 /* sky there in N */
    v_cmp_ge_f32_e64 s[90:91], 0xc59c4000, v22 /* and in N-1 */
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Lc_clean
    s_and_b64 vcc, s[46:47], s[90:91]
    s_andn2_b64 vcc, s[98:99], vcc
    s_cbranch_scc1 .Lc_edge             /* a line runs through one of the two places: its soft edge is no sky either */
    s_branch .Lc_clean
.Lc_edge_back:
    /* A line in both. N alone, with the motion of the line that comes over this block: beside it there is sky. Without one, the sky a little higher */
    v_mov_b32 v6, v26
    v_add_f32 v7, 0x40c00000, v27
    s_cmp_eq_u32 s45, 2
    s_cbranch_scc0 .Lc_higher
    v_mov_b32 v6, s38
    v_mov_b32 v7, s40
.Lc_higher:
    s_nor_b64 vcc, s[46:47], s[90:91]
    v_cndmask_b32 v26, v26, v6, vcc
    v_cndmask_b32 v27, v27, v7, vcc
    s_or_b64 s[46:47], s[46:47], vcc
.Lc_clean:
    s_and_b64 s[46:47], s[46:47], s[98:99]
    s_and_b64 s[90:91], s[90:91], s[98:99]
    s_or_b64 vcc, s[46:47], s[90:91]
    v_cndmask_b32 v10, v10, v26, vcc
    v_cndmask_b32 v11, v11, v27, vcc
    v_cndmask_b32 v12, v12, 0, vcc
    v_mul_f32 v26, s85, v26
    v_mul_f32 v27, s85, v27
    v_cndmask_b32 v24, v24, v26, vcc
    v_cndmask_b32 v25, v25, v27, vcc
    v_add_f32_e64 v31, |v10|, |v11|
    s_or_b64 s[96:97], s[96:97], vcc
    s_xor_b64 s[2:3], s[46:47], s[90:91]
    s_or_b64 s[50:51], s[50:51], s[2:3]
    s_and_b64 s[2:3], s[46:47], s[90:91]
    s_or_b64 s[58:59], s[58:59], s[2:3]
    s_andn2_b64 s[2:3], s[90:91], s[46:47]
    s_or_b64 s[48:49], s[48:49], s[2:3]
    s_branch .Ln_unverified
.Lc_no_sky:
    v_add_f32_e64 v31, |v10|, |v11|     /* no motion for the sky at all: a line may have been found all the same */
    s_branch .Ln_unverified

/* Nothing near on any side. If nothing else moves in the block either, it is all sky: one motion, no edges, and to the samples at once */
.Lc_nothing:
    s_or_b64 s[2:3], s[96:97], s[60:61]
    s_cbranch_scc1 .Ln_sky_frame
    s_or_b32 s43, s46, s47
    s_cbranch_scc0 .Ln_static
    v_fma_f32 v13, s85, s46, v4
    v_fma_f32 v14, s85, s47, v5
    v_cvt_flr_i32_f32 v13, v13
    v_cvt_flr_i32_f32 v14, v14
    image_load v[20:21], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v[22:23], v[13:14], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v10, s46
    v_mov_b32 v11, s47
    v_mul_f32 v28, s85, v10
    v_mul_f32 v29, s85, v11
    v_mul_f32 v26, s84, v10
    v_mul_f32 v27, s84, v11
    v_add_f32_e64 v31, |v10|, |v11|
    s_waitcnt vmcnt(0)
    v_cmp_ge_f32_e64 s[46:47], 0xc59c4000, v20
    v_cmp_ge_f32_e64 s[90:91], 0xc59c4000, v22
    s_and_b64 s[46:47], s[46:47], s[98:99]
    s_and_b64 s[90:91], s[90:91], s[98:99]
    s_or_b64 s[96:97], s[46:47], s[90:91]
    s_andn2_b64 s[96:97], s[96:97], s[94:95] /* an unchanged pixel stays, without masks */
    s_xor_b64 s[50:51], s[46:47], s[90:91]
    s_and_b64 s[58:59], s[46:47], s[90:91]
    s_andn2_b64 s[48:49], s[90:91], s[46:47]
    v_cmp_le_f32 vcc, 0x3e99999a, v31
    s_or_b64 vcc, vcc, s[50:51]
    s_and_b64 vcc, vcc, s[96:97]
    s_cbranch_scc0 .Ln_static
    s_mov_b64 s[2:3], 0
    s_branch .Ln_rim_back

/* No lane of the block has a vector, and nothing nearer comes over it. With nothing there in N-1 either, straight to .Ln_sky: without a motion there is nothing
 * to ask about what is drawn on the screen */
.Lc_open:
    s_cmp_eq_u32 s56, 0                 /* but something comes: .Lz_look, .Lz_prev */
    s_cbranch_scc0 .Lc_not_open
    s_nor_b64 s[2:3], s[92:93], vcc
    s_cbranch_scc0 .Lc_open_no
    v_cvt_u32_f32 v26, v4
    v_cvt_u32_f32 v27, v5
    image_load v[28:29], v[26:27], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32 vcc, 0xc59c4000, v28
    s_cbranch_vccnz .Lc_open_no0
    v_mov_b32 v10, 0xc61c4000
    v_mov_b32 v11, 0xc61c4000
    v_mov_b32 v12, -1.0
    s_mov_b64 s[96:97], 0
    s_mov_b64 s[98:99], s[2:3]
    s_mov_b64 s[50:51], 0
    s_mov_b64 s[48:49], 0
    s_mov_b64 s[58:59], 0
    s_mov_b64 s[60:61], 0
    s_mov_b64 s[80:81], 0
    s_branch .Ln_sky
.Lc_open_no0:
    s_mov_b64 vcc, 0
.Lc_open_no:
    s_branch .Lc_not_open

/* v[6:7], v[13:14] = places in N and N-1: sky only where there is nothing else a texel to each side either */
.Lc_edge:
    v_add_nc_u32 v0, 1, v6
    v_add_nc_u32 v1, 1, v7
    v_add_nc_u32 v20, -1, v6
    v_add_nc_u32 v21, -1, v7
    v_mov_b32 v22, v20
    v_mov_b32 v23, v1
    v_mov_b32 v6, v0
    v_mov_b32 v7, v21
    image_load v28, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v29, v[20:21], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v0, v[22:23], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v1, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_max_f32 v28, v28, v29
    v_max3_f32 v28, v28, v0, v1
    v_cmp_ge_f32 vcc, 0, v28
    s_and_b64 s[46:47], s[46:47], vcc
    v_add_nc_u32 v0, 1, v13
    v_add_nc_u32 v1, 1, v14
    v_add_nc_u32 v20, -1, v13
    v_add_nc_u32 v21, -1, v14
    v_mov_b32 v22, v20
    v_mov_b32 v23, v1
    v_mov_b32 v13, v0
    v_mov_b32 v14, v21
    image_load v28, v[0:1], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v29, v[20:21], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v0, v[22:23], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v1, v[13:14], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_max_f32 v28, v28, v29
    v_max3_f32 v28, v28, v0, v1
    v_cmp_ge_f32 vcc, 0, v28
    s_and_b64 s[90:91], s[90:91], vcc
    s_branch .Lc_edge_back

/* Nothing verified. A wheel: every texel moves its own way. It goes with the body of the car: the vector of what is
 * around at the same depth and does not spin (same vector two texels to the right). s[98:99] = lanes without a
 * surface, s[90:91] = those that move, s40 = depth of what is there, v20 = depth at p - a m */
.Ln_unverified:
    s_mov_b32 s43, s44
    s_mov_b32 s44, 0
    s_andn2_b64 s[90:91], s[60:61], s[96:97]
    s_cselect_b32 s45, 1, s43
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Ln_ready
    v_fma_f32 v6, s84, v8, v4
    v_fma_f32 v7, s84, v9, v5
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    s_mov_b64 exec, s[90:91]
    image_load v20, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[13:14], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    v_and_b32 v0, 7, v2                 /* 64 texels, 96 to each side: a wheel is large */
    v_and_b32 v1, 7, v3
    v_cvt_u32_f32 v6, v4
    v_cvt_u32_f32 v7, v5
    v_mad_u32_u24 v28, v0, 24, v6
    v_mad_u32_u24 v29, v1, 24, v7
    v_and_b32 v0, 1, v0
    v_and_b32 v1, 1, v1
    v_mad_u32_u24 v28, v1, 12, v28
    v_mad_u32_u24 v29, v0, 12, v29
    v_add_nc_u32 v28, 0xffffffa6, v28
    v_add_nc_u32 v29, 0xffffff50, v29
    image_load v21, v[28:29], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_nor_b64 s[98:99], s[96:97], s[92:93]
    s_andn2_b64 s[98:99], s[98:99], s[94:95]
    s_waitcnt vmcnt(0)
    v_max_f32 v0, v15, v20
    v_cndmask_b32_e64 v0, 0, v0, s[90:91]
    v_max_f32_dpp v0, v0, v0 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v0, v0, v0 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v0, v0, v0 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v0, v0, v0 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v0, 0
    v_readlane_b32 s45, v0, 16
    v_readlane_b32 s46, v0, 32
    v_readlane_b32 s47, v0, 48
    s_max_u32 s40, s40, s45
    s_max_u32 s46, s46, s47
    s_max_u32 s40, s40, s46
    s_cmp_eq_u32 s43, 0
    s_cselect_b32 s40, s40, s43
    v_mul_f32 v7, 0x3df5c28f, s40       /* same depth: within 12 % */
    v_subrev_f32 v1, s40, v21
    v_cmp_le_f32_e64 s[46:47], |v1|, v7
    s_mov_b32 s45, 0
    s_cmp_lg_u64 s[46:47], 0            /* none: no body. Their vectors only where the depth is right: in a crowded place these reads are a third of all */
    s_cbranch_scc0 .Ln_no_probe
    s_mov_b64 exec, s[46:47]
    image_load v[22:23], v[28:29], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v28, 2, v28
    image_load v[26:27], v[28:29], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v26, v22
    v_sub_f32 v27, v27, v23
    v_add_f32_e64 v26, |v26|, |v27|
    v_cmp_gt_f32 vcc, 0x3f4ccccd, v26   /* 0.8 texel */
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_lt_f32 vcc, 0xc59c4000, v22
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v21, 0, v21, vcc
    v_max_f32_dpp v0, v21, v21 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v0, v0, v0 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v0, v0, v0 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v0, v0, v0 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s45, v0, 0
    v_readlane_b32 s46, v0, 16
    v_readlane_b32 s47, v0, 32
    s_max_u32 s45, s45, s46
    v_readlane_b32 s46, v0, 48
    s_max_u32 s47, s47, s46
    s_max_u32 s45, s45, s47
.Ln_no_probe:
    /* The others: p's own motion in a straight line, unless something nearer that came from elsewhere is there. Not
     * without a common pace: it may be a buffer with something else in it (menus), and curr(p) is always right */
    v_fma_f32 v26, 0x3f87ae14, v15, s89
    v_cmp_le_f32_e64 s[2:3], v20, v26
    s_and_b64 s[2:3], s[2:3], s[90:91]
    /* nor where N shows something that stands on the screen: the car of the player seen from the front, over the road that
     * runs in under it. As far away as the road at p, so the depth does not say it. See .Ln_stands */
    v_add_f32_e64 v0, |v13|, |v14|
    v_mul_f32 v0, 4.0, v0
    v_max_f32 v0, 0x41800000, v0
    v_add_f32_e64 v1, |v8|, |v9|
    v_cmp_ge_f32 vcc, v0, v1
    s_and_b64 s[2:3], s[2:3], vcc
    s_lshl_b32 s43, s53, 1
    s_cselect_b64 s[2:3], s[2:3], 0
    v_mov_b32 v26, v8
    v_mov_b32 v27, v9
    s_mov_b64 s[90:91], 0
    s_cmp_eq_u32 s45, 0
    s_cbranch_scc1 .Lt_no_body
    v_cmp_eq_u32 vcc, s45, v21
    s_ff1_i32_b64 s45, vcc
    v_readlane_b32 s46, v22, s45
    v_readlane_b32 s47, v23, s45
    v_mov_b32 v13, s46
    v_mov_b32 v14, s47
    s_bitcmp1_b32 s41, 4
    s_cbranch_scc1 .Lt_plane
.Lt_plane_back:
    v_fma_f32 v0, s84, v13, v4
    v_fma_f32 v1, s84, v14, v5
    v_cvt_flr_i32_f32 v0, v0
    v_cvt_flr_i32_f32 v1, v1
    image_load v22, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[20:21], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v0, 2, v0
    image_load v[28:29], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_nor_b64 s[46:47], s[92:93], s[94:95]
    v_add_nc_u32 v0, 0xfffffffc, v0
    image_load v[0:1], v[0:1], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mov_b32 v6, v22                   /* its depth */
    v_subrev_f32 v22, s40, v22
    v_cmp_le_f32_e64 vcc, |v22|, v7
    s_and_b64 s[98:99], vcc, s[98:99]
    s_and_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[46:47], s[46:47], s[90:91]
    v_add_f32_e64 v22, |v20|, |v21|     /* and the same here, when what is around is the road */
    v_mul_f32 v22, 4.0, v22
    v_max_f32 v22, 0x41800000, v22
    v_add_f32_e64 v7, |v13|, |v14|
    v_cmp_ge_f32 vcc, v22, v7
    s_and_b64 s[98:99], s[98:99], vcc
    s_and_b64 s[46:47], s[46:47], vcc
    /* What spins there comes along whatever else was found at p: the wheel is in front of the road */
    v_cmp_lt_f32 vcc, 0xc59c4000, v20
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_lt_f32 vcc, 0xc59c4000, v28
    s_and_b64 s[46:47], s[46:47], vcc
    v_sub_f32 v0, v20, v0               /* to both sides: at the edge of something the vector changes on one */
    v_sub_f32 v1, v21, v1
    v_add_f32_e64 v0, |v0|, |v1|
    v_cmp_lt_f32 vcc, 1.0, v0
    s_and_b64 s[46:47], s[46:47], vcc
    v_cmp_gt_f32 vcc, 0x43c80000, v0
    s_and_b64 s[46:47], s[46:47], vcc
    v_sub_f32 v20, v20, v28
    v_sub_f32 v21, v21, v29
    v_add_f32_e64 v20, |v20|, |v21|
    v_cmp_lt_f32 vcc, 1.0, v20
    s_and_b64 vcc, vcc, s[46:47]
    s_bitcmp1_b32 s41, 4
    s_cselect_b64 s[90:91], vcc, 0      /* a wheel: whole, as N has it, at its place half way. What N-1 shows there is turned by as much as from spoke to spoke */
    s_or_b64 vcc, vcc, s[98:99]
    v_cndmask_b32 v26, v26, v13, vcc
    v_cndmask_b32 v27, v27, v14, vcc
    s_or_b64 s[2:3], s[2:3], vcc
.Ln_no_body:
    s_mov_b64 vcc, s[2:3]
    v_mul_f32 v13, s85, v26
    v_mul_f32 v14, s85, v27
    v_cndmask_b32 v10, v10, v26, vcc
    v_cndmask_b32 v11, v11, v27, vcc
    v_cndmask_b32 v12, v12, v15, vcc
    v_cndmask_b32 v24, v24, v13, vcc
    v_cndmask_b32 v25, v25, v14, vcc
    v_add_f32_e64 v31, |v10|, |v11|
    s_or_b64 s[96:97], s[96:97], vcc
    s_or_b64 s[58:59], s[58:59], vcc
    s_cmp_lg_u64 s[90:91], 0
    s_cbranch_scc0 .Lt_no_wheel
    v_cndmask_b32_e64 v12, v12, v6, s[90:91]
    s_andn2_b64 s[58:59], s[58:59], s[90:91]
    v_cndmask_b32_e64 v8, v8, 0, s[90:91] /* and no shadow that stands on the screen: see s[2:3] before .Ln_rim */
    v_cndmask_b32_e64 v9, v9, 0, s[90:91]
.Lt_no_wheel:
    s_or_b64 s[50:51], s[50:51], vcc
    s_andn2_b64 s[48:49], s[48:49], vcc
    s_branch .Ln_ready

/* Once for the place in N, once for that in N-1: v[26:27], s[20:27], s[28:35]. If its texel shows something nearer with
 * another motion, the other frame alone is better when it is clean there. If not, or if only a texel beside it is like
 * that, the place moves two texels away from it. s[80:81], s[90:91] = N, N-1 shows the nearer thing
 * The picture shows hair, an ear or a sleeve one to three texels wider than the depth does. With the wall that seam stayed behind as a thin line,
 * half a motion away from the head. So also a place with something nearer WITHIN REACH gives way to the other frame, when that one is clean
 * all around: s[60:61], s[86:87] */
.Ln_rim:
    s_mov_b32 s44, 1.0
    s_mov_b32 s45, 0
    s_mov_b32 s43, 0x3f83d70a           /* 1.03 */
    s_mov_b32 s46, 0x3da3d70a
    s_mov_b32 s40, 0x38d1b717           /* 0.0001 */
.Ln_rim_side:
    v_add_f32 v0, v4, v26
    v_add_f32 v1, v5, v27
    v_cvt_flr_i32_f32 v6, v0
    v_cvt_flr_i32_f32 v7, v1
    image_load v30, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_f32 v6, 0xc0300000, v0        /* the four corners 2.75 texels away */
    v_add_f32 v7, 0xc0300000, v1
    v_add_f32 v8, 0x40300000, v0
    v_add_f32 v9, 0x40300000, v1
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    v_cvt_flr_i32_f32 v8, v8
    v_cvt_flr_i32_f32 v9, v9
    v_mov_b32 v13, v8
    v_mov_b32 v14, v7
    v_mov_b32 v0, v6
    v_mov_b32 v1, v9
    image_load v20, v[6:7], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v21, v[13:14], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v22, v[0:1], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v23, v[8:9], s[20:27] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_cmp_gt_f32 vcc, v21, v20          /* the nearest of the four, and its vector */
    v_cndmask_b32 v6, v6, v8, vcc
    v_max_f32 v13, v20, v21
    v_cmp_gt_f32 vcc, v23, v22
    v_cndmask_b32 v0, v0, v8, vcc
    v_max_f32 v14, v22, v23
    v_cmp_gt_f32 vcc, v14, v13
    v_cndmask_b32 v6, v6, v0, vcc
    v_cndmask_b32 v7, v7, v1, vcc
    v_max3_f32 v8, v13, v14, v30
    image_load v[13:14], v[6:7], s[28:35] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_fma_f32 v15, s43, v12, s40
    v_cmp_gt_f32_e64 s[90:91], v30, v15
    v_cndmask_b32_e64 v15, v30, v12, s[90:91]
    v_fma_f32 v15, 0x3f83d70a, v15, s40
    v_cmp_gt_f32_e64 s[86:87], v8, v15 /* a corner, or the place itself (then s[90:91] as well) */
    v_mov_b32 v9, 2.0
    v_cmp_gt_f32 vcc, v20, v15          /* away from those that are nearer */
    v_cndmask_b32 v20, 0, v9, vcc
    v_cmp_gt_f32 vcc, v21, v15
    v_cndmask_b32 v21, 0, v9, vcc
    v_cmp_gt_f32 vcc, v22, v15
    v_cndmask_b32 v22, 0, v9, vcc
    v_cmp_gt_f32 vcc, v23, v15
    v_cndmask_b32 v23, 0, v9, vcc
    v_sub_f32 v20, v20, v23
    v_sub_f32 v21, v22, v21
    v_add_f32 v22, v20, v21
    v_sub_f32 v23, v20, v21
    v_med3_f32 v22, v22, -2.0, 2.0
    v_med3_f32 v23, v23, -2.0, 2.0
    v_mul_f32 v9, s46, v31              /* another motion: by more than 3 texels and 8 %; 25 % against N-1 */
    v_max_f32 v9, 0x40400000, v9
    s_waitcnt vmcnt(0)
    v_fma_f32 v13, s44, v13, -v10
    v_fma_f32 v14, s44, v14, -v11
    v_add_f32_e64 v13, |v13|, |v14|
    v_cmp_gt_f32 vcc, v13, v9
    s_and_b64 s[90:91], s[90:91], vcc
    s_and_b64 s[86:87], s[86:87], vcc
    v_cndmask_b32 v22, 0, v22, vcc
    v_cndmask_b32 v23, 0, v23, vcc
    v_add_f32 v0, v22, v26
    v_add_f32 v1, v23, v27
    v_mov_b32 v26, v28                  /* change places */
    v_mov_b32 v27, v29
    v_mov_b32 v28, v0
    v_mov_b32 v29, v1
    s_xor_b32 s45, s45, 1
    s_cbranch_scc0 .Ln_rim_end
    s_mov_b32 s44, s88
    s_mov_b32 s43, 0x3f8a3d71           /* 1.08 */
    s_mov_b32 s46, 0x3e800000
    s_mov_b64 s[80:81], s[90:91]
    s_mov_b64 s[60:61], s[86:87]
    s_mov_b64 s[20:21], s[72:73]
    s_mov_b64 s[22:23], s[74:75]
    s_mov_b64 s[24:25], s[76:77]
    s_mov_b64 s[26:27], s[78:79]
    s_mov_b64 s[28:29], s[64:65]
    s_mov_b64 s[30:31], s[66:67]
    s_mov_b64 s[32:33], s[68:69]
    s_mov_b64 s[34:35], s[70:71]
    s_branch .Ln_rim_side
.Ln_rim_end:
    s_andn2_b64 s[46:47], s[58:59], s[48:49] /* lanes with both frames where just one is clean */
    s_and_b64 vcc, s[60:61], s[86:87]   /* within reach in both: its soft edge is where p is, too. The places stay */
    s_and_b64 vcc, vcc, s[46:47]
    s_andn2_b64 vcc, vcc, s[80:81]
    s_andn2_b64 vcc, vcc, s[90:91]
    v_sub_f32 v20, v24, v10
    v_sub_f32 v21, v25, v11
    v_cndmask_b32 v26, v26, v20, vcc
    v_cndmask_b32 v27, v27, v21, vcc
    v_cndmask_b32 v28, v28, v24, vcc
    v_cndmask_b32 v29, v29, v25, vcc
    s_andn2_b64 s[28:29], s[80:81], s[90:91] /* first the one that shows the nearer thing itself, then the one that has it within reach */
    s_andn2_b64 s[90:91], s[90:91], s[80:81]
    s_andn2_b64 s[80:81], s[60:61], s[86:87]
    s_andn2_b64 s[86:87], s[86:87], s[60:61]
    s_or_b64 s[80:81], s[80:81], s[28:29]
    s_or_b64 s[90:91], s[90:91], s[86:87]
    s_and_b64 s[80:81], s[80:81], s[46:47]
    s_and_b64 s[90:91], s[90:91], s[46:47]
    s_or_b64 vcc, s[80:81], s[90:91]
    s_or_b64 s[50:51], s[50:51], vcc
    s_or_b64 s[48:49], s[48:49], s[80:81] /* only N-1 */
    s_andn2_b64 s[58:59], s[58:59], s[90:91] /* only N */
    s_branch .Ln_rim_back

.Ln_static:                             /* nothing moves: curr(p), unless the light changed in 24 lanes or more */
    s_or_b64 s[60:61], s[92:93], s[94:95]
    v_cmp_le_f32 vcc, 0x3dcccccd, v30
    s_andn2_b64 vcc, vcc, s[60:61]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_lt_u32 s43, 24
    s_cbranch_scc1 .Lonly_curr
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_static
.Lm_static_back:
    /* What changed because something moved away from there is not light: N-1 has another depth */
    v_cvt_u32_f32 v6, v4
    v_cvt_u32_f32 v7, v5
    image_load v23, v[6:7], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[20:22], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_fma_f32 v24, 0x3f87ae14, v15, s89
    s_waitcnt vmcnt(0)
    v_fma_f32 v25, 0x3f87ae14, v23, s89
    v_cmp_le_f32_e64 s[46:47], v23, v24
    v_cmp_le_f32 vcc, v15, v25
    s_and_b64 s[46:47], s[46:47], vcc
    s_andn2_b64 s[46:47], s[46:47], s[60:61]
    v_cmp_le_f32 vcc, 0x3dcccccd, v30
    s_and_b64 vcc, vcc, s[46:47]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_lt_u32 s43, 24
    s_cbranch_scc1 .Lonly_curr
    v_mov_b32 v0, v2
    v_mov_b32 v1, v3
    v_mov_b32 v28, v30
    v_mov_b32 v29, 1.0
    v_sub_f32 v12, v16, v20
    v_sub_f32 v13, v17, v21
    v_sub_f32 v14, v18, v22
    s_load_dwordx8 s[4:11],  s[0:1], 0x20 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0x00 glc dlc
    s_mov_b64 s[58:59], s[46:47]
    s_mov_b64 s[28:29], s[46:47]
    s_mov_b64 s[30:31], 0
    s_mov_b64 s[48:49], 0
    s_mov_b32 s80, 0
    s_load_dwordx8 s[20:27], s[0:1], 0x40 glc dlc /* T# out */
    s_branch .Ln_vote

/* THE BOX OF THE SUBTITLES lies over the picture: three quarters of a flat colour. Outside of it no sample may come from
 * inside. Inside it is the road that moves, not the box: a sample from inside is good as it is, one from outside gets the
 * colour of the box over it, one that touches a letter is none; and where N has a letter, it stays. Two pixels along the
 * edge belong to neither. v15 = y0 << 16 | x0 of the four pixels, v27 = their brightest, v[20:22] = the sample */
.Ln_box:
    s_and_b64 s[58:59], s[30:31], s[32:33]
    s_andn2_b64 s[58:59], s[50:51], s[58:59]
    s_cmp_eq_u32 s38, 0
    s_cselect_b64 s[90:91], s[100:101], s[102:103]
    s_cselect_b64 s[58:59], s[58:59], s[30:31] /* lanes with a place in this frame */
    s_lshr_b32 s44, s90, 31             /* seen in the other picture only: take nothing from there */
    s_bitset0_b32 s90, 31
    s_add_u32 s92, s90, 0xfffcfffd
    s_add_u32 s93, s91, 0x00050005
    v_pk_sub_u16 v9, v15, s92
    v_pk_sub_u16 v9, v9, s93 clamp
    s_add_u32 s92, s90, 0x00020002
    s_add_u32 s93, s91, 0xfffafffb
    v_cmp_eq_u32_e64 s[90:91], 0, v9    /* touches the box or its edge */
    s_or_b64 vcc, s[90:91], s[104:105]
    s_cbranch_scc0 .Ln_box_back
    v_pk_sub_u16 v8, v15, s92
    v_pk_sub_u16 v8, v8, s93 clamp
    v_cmp_eq_u32 vcc, 0, v8             /* well inside */
    s_cmp_eq_u32 s44, 0
    s_cselect_b64 vcc, vcc, 0
    s_andn2_b64 s[46:47], s[46:47], s[90:91]
    v_mov_b32 v9, 0x3ef0a3d7               /* 0.47: brighter than any road under the box: a letter */
    v_cmp_gt_f32_e64 s[92:93], v9, v27
    s_and_b64 vcc, vcc, s[92:93]
    v_sub_f32 v8, v27, v21              /* nor its soft edge: the road under the box has no such steps */
    v_cmp_gt_f32_e64 s[92:93], 0x3d4ccccd, v8
    s_and_b64 s[92:93], s[92:93], vcc
    s_orn2_b64 s[92:93], s[92:93], s[90:91]
    s_and_b64 s[58:59], s[58:59], s[92:93]
    v_lshrrev_b32 v8, 16, v15
    v_cmp_gt_u32 vcc, s52, v8           /* not below the screen */
    s_and_b64 s[58:59], s[58:59], vcc
    v_max_f32_dpp v8, v17, v17 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v8, v8, v8 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_cmp_gt_f32 vcc, v9, v8
    s_and_b64 s[58:59], s[58:59], vcc
    s_and_b64 s[58:59], s[58:59], s[104:105]
    s_andn2_b64 s[46:47], s[46:47], s[104:105]
    s_or_b64 s[46:47], s[46:47], s[58:59]
    s_andn2_b64 s[80:81], s[80:81], s[104:105]
    s_andn2_b64 s[34:35], s[34:35], s[104:105] /* .Ln_rescue would take a new letter for a mistake */
    s_andn2_b64 vcc, s[104:105], s[90:91]
    v_mov_b32 v8, 0xbdda5b96
    v_fmaak_f32 v8, v8, v20, 0x3f74523f
    v_fmaak_f32 v8, v8, v20, 0xbe2f6944
    v_fmaak_f32 v8, v8, v20, 0x3e79b3d0
    v_cndmask_b32 v20, v20, v8, vcc
    v_mov_b32 v8, 0xbe37e910
    v_fmaak_f32 v8, v8, v21, 0x3f845faf
    v_fmaak_f32 v8, v8, v21, 0xbe33a14d
    v_fmaak_f32 v8, v8, v21, 0x3e6e0c9e
    v_cndmask_b32 v21, v21, v8, vcc
    v_mov_b32 v8, 0x3cfa0514
    v_fmaak_f32 v8, v8, v22, 0x3f4c4a62
    v_fmaak_f32 v8, v8, v22, 0xbe22f2fa
    v_fmaak_f32 v8, v8, v22, 0x3e87f38c
    v_cndmask_b32 v22, v22, v8, vcc
    s_branch .Ln_box_back

/* Letters and other things drawn on the screen must not be brought along by the road under them. Where both frames were
 * compared Guard B sees to it. Here the picture comes from one frame only, and "it did not change" is not enough: a flat
 * road does not either. The proof: 7 pixels aside there is another colour, it did not change there either, and the surface
 * there moves like this one, farther than that. s[80:81] = lanes to test, v15 = y0 << 16 | x0, v[20:22] = the sample */
.Ln_letter:
    s_cmp_eq_u32 s87, 0
    s_cselect_b32 s87, 0x3ecccccd, s87
    s_cmp_lg_u32 s38, 0
    s_cbranch_scc1 .Ln_letter_prev
    s_load_dwordx8 s[72:79], s[0:1], 0x60 glc dlc
    s_branch .Ln_letter_go
.Ln_letter_prev:
    s_mov_b64 s[72:73], s[64:65]
    s_mov_b64 s[74:75], s[66:67]
    s_mov_b64 s[76:77], s[68:69]
    s_mov_b64 s[78:79], s[70:71]
.Ln_letter_go:
    s_waitcnt lgkmcnt(0)
    v_and_b32 v13, 0xffff, v15
    v_lshrrev_b32 v14, 16, v15
    v_rcp_f32 v4, s82
    v_rcp_f32 v5, s83
    s_mov_b64 s[90:91], 0
    s_mov_b32 s44, 7
    s_mov_b32 s45, 3
    s_mov_b32 s92, 4
.Ln_letter_tap:
    v_add_nc_u32 v6, s44, v13
    v_add_nc_u32 v7, s45, v14
    image_load v[8:10], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[27:29], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cvt_f32_u32 v11, v6
    v_cvt_f32_u32 v12, v7
    v_fma_f32 v11, v11, v4, 0.5
    v_fma_f32 v12, v12, v5, 0.5
    v_cvt_u32_f32 v6, v11
    v_cvt_u32_f32 v7, v12
    image_load v[11:12], v[6:7], s[72:79] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_sub_u32 s93, 0, s45               /* the next one: a quarter turn */
    s_mov_b32 s45, s44
    s_mov_b32 s44, s93
    s_waitcnt vmcnt(0)
    v_sub_f32 v27, v27, v8
    v_sub_f32 v28, v28, v9
    v_sub_f32 v29, v29, v10
    v_add_f32_e64 v27, |v27|, |v28|
    v_add_f32_e64 v27, v27, |v29|
    v_sub_f32 v8, v8, v20
    v_sub_f32 v9, v9, v21
    v_sub_f32 v10, v10, v22
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v11, |v11|, |v12|
    v_sub_f32 v11, v11, v31
    v_mul_f32 v12, 0x3eb33333, v31
    v_cmp_gt_f32_e64 s[58:59], s40, v27 /* 0.022 */
    v_cmp_lt_f32 vcc, s87, v8           /* 0.4, or 0.15 */
    s_and_b64 s[58:59], s[58:59], vcc
    v_cmp_le_f32_e64 vcc, |v11|, v12
    s_and_b64 vcc, vcc, s[58:59]
    s_or_b64 s[90:91], s[90:91], vcc
    s_sub_u32 s92, s92, 1
    s_cmp_lg_u32 s92, 0
    s_cbranch_scc1 .Ln_letter_tap
    v_cmp_lt_f32 vcc, 0x40c00000, v31   /* 6 texels */
    s_and_b64 s[90:91], vcc, s[90:91]
    s_and_b64 vcc, s[80:81], s[90:91]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 3                 /* and then their soft edges too, which do change */
    s_cselect_b64 vcc, s[90:91], vcc
    s_cmp_eq_u32 s87, s86
    s_cselect_b64 s[58:59], exec, s[32:33]
    s_and_b64 vcc, vcc, s[58:59]
    s_andn2_b64 s[46:47], s[46:47], vcc
    s_lshr_b32 s43, s52, 3              /* top_y again */
    s_branch .Ln_letter_back

/* Before the middle, what stays as it is on the screen comes from N-1 more and more: all of it at 0.35 */
.Ln_early:
    /* not where something nearer stood in N-1 that has gone since (the edge of a car over the road): had it been over p at t,
     * it would have been found */
    s_load_dwordx8 s[64:71], s[0:1], 0xe0 glc dlc
    s_load_dwordx8 s[72:79], s[0:1], 0x120 glc dlc
    v_rcp_f32 v10, s82
    v_rcp_f32 v11, s83
    v_cvt_f32_u32 v8, v2
    v_cvt_f32_u32 v9, v3
    v_fmaak_f32 v10, v8, v10, 0x3eab851f
    v_fmaak_f32 v11, v9, v11, 0x3eab851f
    v_cvt_u32_f32 v10, v10
    v_cvt_u32_f32 v11, v11
    s_waitcnt lgkmcnt(0)
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    image_load v8, v[10:11], s[64:71] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v9, v[10:11], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v27, 0x40555555
    v_fma_f32 v27, 0xc0d55555, s85, v27 clamp /* 1 - the share of N in .Ln_soft */
    s_waitcnt vmcnt(0)
    v_fma_f32 v8, 0x3f87ae14, v8, s89
    v_cmp_gt_f32 vcc, v9, v8
    v_cndmask_b32_e64 v27, v27, 0, vcc
    s_bitcmp1_b32 s62, 31
    s_cbranch_scc1 .Lm_early
.Lm_early_back:
    v_sub_f32 v4, v4, v16
    v_sub_f32 v5, v5, v17
    v_sub_f32 v6, v6, v18
    v_fmac_f32_e32 v16, v27, v4
    v_fmac_f32_e32 v17, v27, v5
    v_fmac_f32_e32 v18, v27, v6
    s_branch .Ln_early_back

.Ln_rescue:
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    s_waitcnt vmcnt(0)
    v_sub_f32 v4, v4, v24
    v_sub_f32 v5, v5, v25
    v_sub_f32 v6, v6, v26
    v_add_f32_e64 v4, |v4|, |v5|
    v_add_f32_e64 v4, v4, |v6|
    v_cmp_gt_f32 vcc, 0x3d4ccccd, v4
    s_and_b64 vcc, vcc, s[48:49]
    s_or_b64 s[28:29], s[28:29], vcc
    s_or_b64 s[46:47], s[46:47], vcc
    s_branch .Ln_rescued

.Ln_soft:                               /* vcc = lanes that differ by more than 0.25: from there on less and less of the
                                         * farther frame, none at 0.5. No step: under a car the shadow stands and the road
                                         * runs, half of the lanes would jump */
    v_mov_b32 v27, 0xc0155555
    v_fma_f32 v27, 0x40d55555, s85, v27 clamp /* nearer end: curr from t = 1/2 on, prev up to 0.35 */
    v_subrev_f32 v27, s85, v27
    v_mov_b32 v29, 0xbf800000
    v_fma_f32 v29, 0x40800000, v28, v29 clamp
    v_fma_f32 v29, v27, v29, s85
    v_cndmask_b32 v29, s85, v29, vcc
    s_branch .Ln_weighted

/* SHADOW AND LIGHT THAT STAND STILL ON THE SCREEN over a road that runs (the shadow of the bike of the player): the vectors give
 * them the motion of the road. Where standing still explains p (N against N-1, means of 4 x 2 pixels) far better than what the road
 * brings: curr(p). Only near something that stands on the screen, and only if half of the lanes concerned agree */
.Ln_shadow:                             /* s[2:3] = lanes of a surface that runs and that p shows in N too */
    s_bitcmp1_b32 s41, 23
    s_cbranch_scc1 .Ln_light
    v_cmp_lt_f32 vcc, 0x3dcccccd, v28     /* what the road brings from both is alike, and what is there too: most blocks */
    v_sub_f32 v8, v24, v16
    v_cmp_lt_f32_e64 s[80:81], 0x3dcccccd, |v8|
    s_or_b64 vcc, vcc, s[80:81]
    s_and_b64 vcc, vcc, s[2:3]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_lt_u32 s43, 4
    s_cbranch_scc1 .Ln_shadowed
    v_add_f32 v8, v24, v25
    v_add_f32 v8, v8, v26
    v_add_f32 v9, v20, v21
    v_add_f32 v9, v9, v22
    v_add_f32 v10, v16, v17
    v_add_f32 v10, v10, v18
    v_sub_f32 v8, v8, v10               /* N - curr(p) */
    v_sub_f32 v9, v9, v10               /* N-1 - curr(p). Where only one of them is valid, that one for both */
    /* THE SHADOW OF THE CAR AS A WHOLE, on road and wall: only where the small pass says that the light stands still in the whole picture (the sign of RHO: a car
     * seen from behind; without the sampler s53 is something else and says no). No block decides here and nothing is all or none: where both real pictures are alike
     * at p while the road brings two different lights, p keeps the light it has in both: from the frame whose place has that light, or p itself where there is none.
     * Where the road brings twice the same there is nothing to choose, so the zone has no border. N-1 is asked wherever it can be read, also where .Ln_visible
     * does not believe it (from 97 texels on it believes nothing): then it only bears witness and does not lend its colour, it may be the car */
    s_or_b64 s[90:91], s[58:59], s[46:47] /* N-1 can be read there, or has been made up */
    s_mov_b64 s[58:59], 0               /* lanes that are done here */
    s_bitcmp1_b32 s53, 31
    s_cbranch_scc0 .Ls_no
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    v_cndmask_b32_e64 v11, 0, v8, s[28:29] /* what cannot be read counts as p itself */
    v_cndmask_b32_e64 v15, 0, v9, s[90:91]
    v_sub_f32 v27, v11, v15
    s_waitcnt vmcnt(0)
    v_add_f32 v4, v4, v5
    v_add_f32 v4, v4, v6
    v_sub_f32 v4, v4, v10               /* how far p is apart, standing still */
    v_add_f32_dpp v11, v11, v11 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v15, v15, v15 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v4, v4 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v11, v11, v11 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v15, v15, v15 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v4, v4 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v5, v11 row_half_mirror row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v6, v15 row_half_mirror row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v7, v4 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v11, v5, v11 row_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v15, v6, v15 row_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v7, v4 row_mirror row_mask:0xf bank_mask:0xf
    v_mul_f32 v5, 0.5, v4
    v_sub_f32 v6, v11, v5               /* N and N-1 against p, the mean of both pictures */
    v_sub_f32 v7, v15, v5
    v_sub_f32 v23, v11, v15             /* how far what the road brings is apart */
    v_add_f32_e64 v11, |v6|, |v7|
    v_sub_f32_e64 v11, v11, |v23|       /* 0 = p lies between the two. Else a mark of the road that goes by has a say */
    v_mul_f32_e64 v27, 2.0, |v27|       /* or this lane alone: the edge of a shadow in the corner of its 4 x 2 */
    v_max3_f32 v23, |v23|, v27, 0.15915494 /* never 0: 0 times 1 / 0 is no number */
    v_rcp_f32 v15, v23
    v_fma_f32 v27, 0x3fc00000, |v4|, 0.5
    v_add_f32 v27, v27, v11
    s_and_b64 vcc, s[28:29], s[90:91]   /* with one of them only, the grain of a wall or of grass is no shadow either */
    v_cndmask_b32_e64 v11, 1.0, 0, vcc
    v_add_f32 v27, v27, v11
    v_fma_f32 v27, -v27, v15, 2.0 clamp /* v27 = how sure: all of it when the road is twice as wrong */
    v_cndmask_b32_e64 v27, 0, v27, s[2:3]
    v_cmp_lt_f32 vcc, 0, v27
    s_cbranch_vccz .Ls_no
    v_cmp_lt_f32_e64 vcc, |v6|, |v7|
    v_min_f32_e64 v6, |v6|, |v7|
    v_mul_f32 v23, v6, v15
    v_fma_f32 v23, -4.0, v23, 2.0 clamp /* v23 = how much the nearer of them has the light of p. In the soft edge neither has it: p */
    s_andn2_b64 s[90:91], s[46:47], vcc
    s_and_b64 vcc, vcc, s[28:29]
    v_cndmask_b32 v4, v16, v24, vcc
    v_cndmask_b32 v5, v17, v25, vcc
    v_cndmask_b32 v6, v18, v26, vcc
    s_mov_b64 vcc, s[90:91]
    v_cndmask_b32 v4, v4, v20, vcc
    v_cndmask_b32 v5, v5, v21, vcc
    v_cndmask_b32 v6, v6, v22, vcc
    v_sub_f32 v4, v4, v16
    v_fma_f32 v4, v23, v4, v16
    v_sub_f32 v5, v5, v17
    v_fma_f32 v5, v23, v5, v17
    v_sub_f32 v6, v6, v18
    v_fma_f32 v6, v23, v6, v18
    v_sub_f32 v7, v4, v24
    v_fmac_f32 v24, v27, v7
    v_sub_f32 v7, v5, v25
    v_fmac_f32 v25, v27, v7
    v_sub_f32 v7, v6, v26
    v_fmac_f32 v26, v27, v7
    v_sub_f32 v7, v4, v20
    v_fmac_f32 v20, v27, v7
    v_sub_f32 v7, v5, v21
    v_fmac_f32 v21, v27, v7
    v_sub_f32 v7, v6, v22
    v_fmac_f32 v22, v27, v7
    v_sub_f32 v12, v24, v20
    v_sub_f32 v13, v25, v21
    v_sub_f32 v14, v26, v22
    v_add_f32_e64 v28, |v12|, |v13|
    v_add_f32_e64 v28, v28, |v14|
    v_cmp_lt_f32_e64 s[58:59], 0.5, v27 /* they still have their vote in the older rule, which sees to the others */
.Ls_no:
    v_cndmask_b32_e64 v11, 0, v9, s[46:47]
    v_cndmask_b32_e64 v8, v11, v8, s[28:29]
    v_cndmask_b32_e64 v9, v8, v9, s[46:47]
    /* means of 4 x 2 pixels: the grain of the road says nothing */
    v_add_f32_dpp v8, v8, v8 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v9, v9, v9 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v8, v8, v8 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v9, v9, v9 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v4, v8 row_half_mirror row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v5, v9 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v8, v4, v8 row_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v9, v5, v9 row_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_e64 v11, |v8|, |v9|
    v_cmp_lt_f32 vcc, 0x3ecccccd, v11
    s_and_b64 s[94:95], vcc, s[2:3]     /* lanes where it matters */
    s_bcnt1_i32_b64 s44, s[94:95]
    s_cmp_lt_u32 s44, 1
    s_cbranch_scc1 .Ln_shadowed
    s_andn2_b64 vcc, s[94:95], s[58:59]
    s_cbranch_scc0 .Ln_shadowed         /* .Ls_* has done them all */
    /* Does standing still explain them? If not, and the two frames are not plainly apart (a car of the traffic), it is the grain of the road */
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    v_sub_nc_u32 v15, v2, v0
    v_sub_nc_u32 v27, v0, v2
    v_max_i32 v15, v15, v27
    v_cmp_le_f32 vcc, 0x42c20000, v31   /* 97 texels, so fast that .Ln_visible leaves only N: the shadow of the car reaches farther to the side than one in two, */
    s_and_b64 vcc, vcc, s[28:29]        /* and ended in a hard edge there. Up to 45 degrees for those lanes; with N-1 alone it is paint that is over (a stop line) */
    s_andn2_b64 vcc, vcc, s[46:47]
    v_cndmask_b32_e64 v7, 1, 0, vcc
    v_lshlrev_b32 v15, v7, v15
    v_sub_nc_u32 v27, v1, v3
    v_cmp_ge_i32_e64 s[32:33], v27, v15
    s_and_b64 s[32:33], s[32:33], s[2:3]
    v_mul_f32 v7, 0x3bc49ba6, v31
    v_min_f32 v7, 0x3f266666, v7
    v_mul_f32 v11, v11, v7
    v_add_f32 v11, 0xbdf5c28f, v11
    v_sub_f32 v7, v8, v9
    v_cmp_lt_f32_e64 s[90:91], 0x4019999a, |v7|
    s_waitcnt vmcnt(0)
    v_sub_f32 v15, v4, v16
    v_sub_f32 v27, v5, v17
    v_add_f32_e64 v15, |v15|, |v27|
    v_sub_f32 v27, v6, v18
    v_add_f32_e64 v15, v15, |v27|
    v_cmp_gt_f32_e64 s[98:99], 0x3d4ccccd, v15 /* those that look almost the same standing still: for .Ln_light, if this comes to nothing */
    v_add_f32 v4, v4, v5
    v_add_f32 v4, v4, v6
    v_sub_f32 v4, v4, v10
    v_add_f32_dpp v4, v4, v4 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v4, v4 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v5, v4 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v5, v4 row_mirror row_mask:0xf bank_mask:0xf
    v_cmp_lt_f32_e64 vcc, |v4|, v11
    s_or_b64 vcc, vcc, s[90:91]
    s_and_b64 vcc, vcc, s[94:95]
    s_bcnt1_i32_b64 s45, vcc
    s_lshl_b32 s45, s45, 1
    s_bcnt1_i32_b64 s43, s[90:91]
    s_lshl_b32 s43, s43, 2
    s_max_u32 s45, s45, s43
    s_cmp_le_u32 s45, s44
    s_cbranch_scc1 .Ln_shadow_light
    s_load_dwordx8 s[72:79], s[0:1], 0x120 glc dlc /* depth of N-1 again, in case the samples needed the room */
    s_mov_b32 s45, 0xbe4ccccd           /* -0.2 */
    s_movk_i32 s80, 84
.Ln_near:
    /* What is around: one look per lane at the vectors of N-1, 294 pixels to each side, 112 texels up, or 1.4 times the motion.
     * For .Ln_light 42 pixels, and 112 texels */
    s_mul_i32 s81, s80, 7
    s_lshr_b32 s81, s81, 1
    v_and_b32 v4, 7, v2
    v_and_b32 v5, 7, v3
    v_mad_u32_u24 v4, v4, s80, v2
    v_subrev_nc_u32 v4, s81, v4
    v_cvt_f32_i32 v4, v4
    v_cvt_f32_u32 v15, v5
    v_cvt_f32_u32 v5, v3
    v_rcp_f32 v6, s82
    v_mul_f32 v4, v4, v6
    v_mul_f32 v5, v5, v6
    v_mul_f32 v7, s45, v31
    v_min_f32 v7, 0xc1800000, v7
    v_fmac_f32_e32 v5, v15, v7
    v_cvt_flr_i32_f32 v4, v4
    v_cvt_flr_i32_f32 v5, v5
    v_cmp_gt_u32_e64 s[90:91], s36, v4  /* outside of the screen a load reads 0 */
    v_cmp_gt_u32_e64 s[92:93], s37, v5
    s_and_b64 s[90:91], s[90:91], s[92:93]
    s_bitcmp1_b32 s41, 23
    s_cbranch_scc1 .Ln_near_vectors
    v_cvt_f32_u32 v10, v2
    v_cvt_f32_u32 v11, v3
    v_mul_f32 v10, v10, v6
    v_mul_f32 v11, v11, v6
    v_cvt_u32_f32 v10, v10
    v_cvt_u32_f32 v11, v11
    s_waitcnt lgkmcnt(0)
    image_load v27, v[10:11], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D /* depth at p */
    image_load v6, v[4:5], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
.Ln_near_vectors:
    image_load v[4:5], v[4:5], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v7, |v4|, |v5|
    v_mul_f32 v15, 4.0, v7
    v_cmp_lt_f32 vcc, v15, v31
    s_and_b64 vcc, vcc, s[90:91]
    s_bcnt1_i32_b64 s43, vcc            /* those that stand on the screen */
    s_bitcmp1_b32 s41, 23
    s_cbranch_scc1 .Ln_light_look
    /* Only on the ground, whose depth grows down the block. The back of a car, a sign or a wall stands upright, its depth is the same within
     * 0.1 % (as numbers of the bits): what differs there is paint and light, not a shadow. Less than four rows of lanes do not say */
    s_ff1_i32_b64 s45, s[2:3]
    s_flbit_i32_b64 s80, s[2:3]
    s_xor_b32 s80, s80, 63
    s_sub_u32 s81, s80, s45
    v_readlane_b32 s45, v27, s45
    v_readlane_b32 s80, v27, s80
    s_sub_u32 s45, s80, s45
    s_add_u32 s45, s45, 0x1f40
    s_cmpk_lt_u32 s45, 0x3e80
    s_cselect_b32 s45, s81, 0
    s_cmp_gt_u32 s45, 31
    s_cbranch_scc1 .Ln_shadow_light
    s_mov_b32 s54, 0                    /* the way of what throws the shadow, N to N-1, vector texels: none, the car of the player */
    s_mov_b32 s55, 0
    s_cmp_gt_u32 s43, 2
    s_cbranch_scc1 .Ln_shadow_way
    /* Nothing stands there: a car of the traffic? What is nearer than the road at p and goes another way, or is about as far and goes quite another */
    v_mul_f32_e64 v15, -s84, s82
    v_rcp_f32 v15, v15
    v_sub_nc_u32 v10, v2, v0            /* the way of the road, from the place in N */
    v_sub_nc_u32 v11, v3, v1
    v_cvt_f32_i32 v10, v10
    v_cvt_f32_i32 v11, v11
    v_mul_f32 v10, v10, v15
    v_mul_f32 v11, v11, v15
    v_mul_f32 v4, s88, v4
    v_mul_f32 v5, s88, v5
    v_sub_f32 v10, v4, v10
    v_sub_f32 v11, v5, v11
    v_add_f32_e64 v10, |v10|, |v11|
    v_cmp_gt_f32 vcc, 0x459c4000, v7    /* a vector */
    s_and_b64 s[90:91], s[90:91], vcc
    v_mul_f32 v11, 0x3f87ae14, v27
    v_cmp_lt_f32_e64 s[92:93], v11, v6
    v_mul_f32 v15, 0x3da3d70a, v31      /* 0.08 */
    v_max_f32 v15, 0x41000000, v15
    v_cmp_lt_f32 vcc, v15, v10
    s_and_b64 s[92:93], s[92:93], vcc
    v_mul_f32 v11, 0x3f4ccccd, v27
    v_cmp_lt_f32_e64 s[80:81], v11, v6
    v_mul_f32 v15, 0x3ecccccd, v31      /* 0.4 */
    v_cmp_lt_f32 vcc, v15, v10
    s_and_b64 vcc, vcc, s[80:81]
    s_or_b64 vcc, vcc, s[92:93]
    s_and_b64 s[90:91], s[90:91], vcc
    s_bcnt1_i32_b64 s43, s[90:91]
    s_cmp_lt_u32 s43, 3
    s_cbranch_scc1 .Ln_shadow_light
    v_and_b32 v10, 7, v2                /* the probe closest to the block */
    v_and_b32 v11, 7, v3
    v_lshl_add_u32 v10, v10, 1, 0xfffffff9
    v_cvt_f32_i32 v10, v10
    v_cvt_f32_u32 v11, v11
    v_add_f32_e64 v10, |v10|, v11
    v_cndmask_b32_e64 v10, 0x42c80000, v10, s[90:91]
    v_min_f32_dpp v11, v10, v10 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v11, v11, v11 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v11, v11, v11 row_half_mirror row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v11, v11, v11 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v11, 0
    v_readlane_b32 s45, v11, 16
    v_readlane_b32 s54, v11, 32
    v_readlane_b32 s55, v11, 48
    s_min_u32 s43, s43, s45
    s_min_u32 s54, s54, s55
    s_min_u32 s43, s43, s54
    v_cmp_eq_u32 vcc, s43, v10
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s54, v4, s43
    v_readlane_b32 s55, v5, s43
.Ln_shadow_way:
    /* The same shadow in both frames: N at p - a way, N-1 at p + t way */
    v_mul_f32_e64 v4, s82, s54
    v_mul_f32_e64 v5, s83, s55
    v_cvt_f32_u32 v6, v2
    v_cvt_f32_u32 v7, v3
    v_fma_f32 v10, s84, v4, v6
    v_fma_f32 v11, s84, v5, v7
    v_fmac_f32_e32 v6, s85, v4
    v_fmac_f32_e32 v7, s85, v5
    v_cvt_rpi_i32_f32 v10, v10
    v_cvt_rpi_i32_f32 v11, v11
    v_cvt_rpi_i32_f32 v6, v6
    v_cvt_rpi_i32_f32 v7, v7
    v_max_u32 v4, v6, v10
    v_max_u32 v5, v7, v11
    v_cmp_ge_u32_e64 s[92:93], s39, v4
    v_cmp_ge_u32 vcc, s52, v5
    s_and_b64 s[92:93], s[92:93], vcc
    s_and_b64 s[92:93], s[92:93], s[2:3]
    image_load v[4:6], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[12:14], v[10:11], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32 v10, v12, v13
    v_add_f32 v10, v10, v14             /* N there: all is measured from it */
    v_add_f32 v4, v4, v5
    v_add_f32 v4, v4, v6
    v_sub_f32 v4, v4, v10
    v_add_f32 v5, v16, v17
    v_add_f32 v5, v5, v18
    v_sub_f32 v5, v5, v10
    v_add_f32_dpp v4, v4, v4 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v5, v5, v5 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v4, v4 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v5, v5, v5 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v23, v4 row_half_mirror row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v27, v5 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v4, v23, v4 row_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v5, v27, v5 row_mirror row_mask:0xf bank_mask:0xf
    v_add_f32 v8, v8, v5
    v_add_f32 v9, v9, v5
    v_max_f32_e64 v11, |v8|, |v9|
    v_mul_f32 v5, 0x3bc49ba6, v31       /* the slower, the surer */
    v_min_f32 v5, 0x3f266666, v5
    v_mul_f32 v6, v11, v5
    v_sub_f32_e64 v6, v6, |v4|
    v_add_f32 v6, 0xbdf5c28f, v6
    v_mul_f32_e64 v7, v6, 0x40700000 clamp /* share of it */
    /* Where the road runs mostly down, as seen from behind the car: sure. Elsewhere, and for a car of the traffic, standing
     * still has to explain p as well, and to explain more places than the road does */
    s_or_b32 s43, s54, s55
    s_cselect_b64 s[32:33], 0, s[32:33]
    v_sub_f32 v5, v8, v9
    v_cmp_lt_f32_e64 vcc, 0x4019999a, |v5| /* two different things: neither goes with the road */
    v_mul_f32_e64 v5, 0.5, |v5|
    v_cmp_lt_f32_e64 s[90:91], |v4|, v5
    s_or_b64 s[90:91], s[90:91], s[32:33]
    s_and_b64 vcc, vcc, s[90:91]
    v_cndmask_b32_e64 v7, v7, 1.0, vcc
    /* Not sure: not where most of what differs is coloured, in p or in what the road brings: paint, a hand, or a street lamp at
     * night. The road in the sun and its shadows are nearly grey */
    v_mul_f32 v5, 0x3f4ccccd, v24
    v_cmp_lt_f32_e64 s[80:81], v26, v5
    s_and_b64 s[80:81], s[80:81], s[28:29]
    v_mul_f32 v5, 0x3f4ccccd, v20
    v_cmp_lt_f32 vcc, v22, v5
    s_and_b64 vcc, vcc, s[46:47]
    s_or_b64 s[80:81], s[80:81], vcc
    v_mul_f32 v5, 0x3f4ccccd, v16
    v_cmp_lt_f32 vcc, v18, v5
    s_or_b64 vcc, vcc, s[80:81]
    s_and_b64 vcc, vcc, s[94:95]
    s_bcnt1_i32_b64 s43, vcc
    s_lshl_b32 s43, s43, 1
    s_cmp_gt_u32 s43, s44
    s_cselect_b64 vcc, s[32:33], exec
    s_and_b64 s[92:93], s[92:93], vcc
    /* Not sure: only a plain shadow, in which the road is at most 0.62 as bright as in the light. Paint and asphalt differ less */
    v_mov_b32 v6, v10
    v_add_f32_dpp v6, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v6, v6, v6 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_mov_b32_dpp v23, v6 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v6, v23, v6 row_mirror row_mask:0xf bank_mask:0xf
    v_max3_f32 v5, v8, v9, 0
    v_add_f32 v5, v6, v5
    v_min3_f32 v15, v8, v9, 0
    v_add_f32 v15, v6, v15
    v_mov_b32 v27, v5
    v_mul_f32 v5, 0x3f333333, v5
    v_cmp_lt_f32 vcc, v15, v5
    s_and_b64 vcc, vcc, s[92:93]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_lt_u32 s43, 4
    s_cselect_b64 vcc, s[32:33], exec
    s_and_b64 s[92:93], s[92:93], vcc
    v_max_f32 v5, v8, v9                /* bright over a darker road: one mark was there and another is, no shadow */
    v_mul_f32 v6, 0xbe99999a, v11       /* -0.3 */
    v_cmp_gt_f32 vcc, v5, v6
    s_and_b64 s[90:91], s[28:29], s[46:47]
    s_orn2_b64 vcc, vcc, s[90:91]       /* with one frame only that says nothing */
    s_or_b32 s43, s54, s55
    s_cselect_b64 vcc, exec, vcc         /* nor beside a car of the traffic */
    v_sub_f32 v5, v8, v9                /* what both frames agree on, and there is something else: a mark or a hand that passes over */
    v_mul_f32 v6, 0x3e99999a, v11
    v_cmp_lt_f32_e64 s[80:81], |v5|, v6
    s_and_b64 s[80:81], s[80:81], s[90:91]
    s_andn2_b64 vcc, vcc, s[80:81]
    s_or_b64 vcc, vcc, s[32:33]
    v_cndmask_b32_e32 v7, 0, v7, vcc
    v_cndmask_b32_e64 v7, 0, v7, s[92:93]
    v_cmp_lt_f32 vcc, 0, v7
    s_and_b64 s[80:81], s[94:95], vcc
    s_bcnt1_i32_b64 s45, s[80:81]
    s_lshl_b32 s45, s45, 1
    s_cmp_le_u32 s45, s44               /* most of them agree, or it is the pattern of the ground */
    s_cbranch_scc1 .Ln_shadow_no
    v_sub_f32 v5, v8, v9
    v_add_f32_e64 v5, |v5|, 0x3ecccccd
    v_cmp_gt_f32_e64 vcc, |v4|, v5      /* places that the road explains better */
    s_and_b64 vcc, vcc, s[92:93]
    s_andn2_b64 vcc, vcc, s[32:33]
    s_bcnt1_i32_b64 s43, vcc
    s_mul_i32 s43, s43, 2
    s_cmp_ge_u32 s43, s45
    s_cbranch_scc1 .Ln_shadow_no
    /* The road goes on running under a shadow that does not: the frame whose place has the light of p, if one has it. Else p as N has it */
    v_mul_f32_e64 v5, 0.25, |v9|
    v_cmp_le_f32_e64 vcc, |v8|, v5
    v_sub_f32 v5, v8, v9
    v_cmp_lt_f32_e64 s[80:81], 0x40400000, |v5|
    s_or_b32 s43, s54, s55
    s_cselect_b64 s[80:81], 0, s[80:81] /* a car of the traffic: its shadow as N has it, or its edge is one of 4 x 2 pixels */
    s_and_b64 vcc, vcc, s[80:81]
    v_cndmask_b32 v12, v12, v24, vcc
    v_cndmask_b32 v13, v13, v25, vcc
    v_cndmask_b32 v14, v14, v26, vcc
    v_mul_f32_e64 v5, 0.25, |v8|
    v_cmp_le_f32_e64 s[90:91], |v9|, v5
    s_and_b64 s[90:91], s[90:91], s[80:81]
    v_cndmask_b32_e64 v12, v12, v20, s[90:91]
    v_cndmask_b32_e64 v13, v13, v21, s[90:91]
    v_cndmask_b32_e64 v14, v14, v22, s[90:91]
    s_or_b64 s[90:91], s[90:91], vcc
    v_cndmask_b32_e64 v7, v7, 0, s[58:59] /* not those of .Ls_* */
    v_cmp_le_f32 vcc, 1.0, v7           /* all of it, and curr(p): also for what comes after (sharpening, t below 1/2) */
    s_andn2_b64 s[48:49], vcc, s[90:91]
    s_or_b32 s43, s54, s55
    s_cselect_b64 s[48:49], 0, s[48:49]
    s_andn2_b64 s[30:31], s[30:31], s[48:49]
    v_sub_f32 v4, v12, v24
    v_sub_f32 v5, v13, v25
    v_sub_f32 v6, v14, v26
    v_fmac_f32 v24, v7, v4
    v_fmac_f32 v25, v7, v5
    v_fmac_f32 v26, v7, v6
    v_sub_f32 v4, v12, v20
    v_sub_f32 v5, v13, v21
    v_sub_f32 v6, v14, v22
    v_fmac_f32 v20, v7, v4
    v_fmac_f32 v21, v7, v5
    v_fmac_f32 v22, v7, v6
    v_sub_f32 v12, v24, v20
    v_sub_f32 v13, v25, v21
    v_sub_f32 v14, v26, v22
    v_add_f32_e64 v28, |v12|, |v13|
    v_add_f32_e64 v28, v28, |v14|
    s_branch .Ln_shadowed
.Ln_shadow_no:
    v_sub_f32 v12, v24, v20
    v_sub_f32 v13, v25, v21
    v_sub_f32 v14, v26, v22
.Ln_shadow_light:                       /* no shadow: where the road does not run mostly down, the older rule still has its say */
    s_cmp_lg_u64 s[32:33], 0
    s_cbranch_scc1 .Ln_shadowed
    s_mov_b64 s[2:3], s[98:99]
    s_or_b32 s41, s41, 0x800000
    s_branch .Ln_light
.Ln_light_look:
    s_cmp_lt_u32 s43, 3
    s_cbranch_scc1 .Ln_light_no
    s_branch .Ln_light_near

.Ln_light:                              /* s[2:3] = lanes that look almost the same standing still, slow or in a turn: if 16 agree, curr(p). Only close
                                         * to something that stands on the screen: flat paint that passes by (letters on a van, a number plate, a
                                         * road sign, a stop line) looks the same standing still too, and was eaten away */
    s_mov_b32 s40, 0x3ddd2f1b           /* 0.108 */
    v_cmp_lt_f32 vcc, s40, v28
    s_and_b64 s[48:49], vcc, s[46:47]
    v_sub_f32 v8, v24, v16
    v_sub_f32 v9, v25, v17
    v_sub_f32 v10, v26, v18
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_cmp_lt_f32 vcc, s40, v8
    s_andn2_b64 vcc, vcc, s[46:47]
    s_or_b64 s[48:49], s[48:49], vcc
    s_and_b64 s[48:49], s[48:49], s[2:3]
    s_bcnt1_i32_b64 s43, s[48:49]
    s_cmp_gt_u32 s43, 15
    s_cbranch_scc0 .Ln_light_no
    s_cmp_lg_u32 s86, 0                 /* nor where the interface has its lines */
    s_cbranch_scc1 .Ln_light_near
    s_mov_b32 s45, 0
    s_mov_b32 s80, 12
    s_branch .Ln_near
.Ln_light_near:
    s_andn2_b64 s[30:31], s[30:31], s[48:49] /* the same for what only N-1 has */
    s_branch .Ln_shadowed
.Ln_light_no:
    s_mov_b64 s[48:49], 0
    s_branch .Ln_shadowed

/* Votes of the block and of the whole frame, as in the other path. s80: how many lanes must have both samples. That of the frame is the same for every
 * block and comes from the small pass (.Lr_vote), in the flags: 0 = none, 1 = ordinary motion, 2 = the light changed everywhere, 3 = a cut */
.Ln_vote:                               /* here s[4:11] = T# prev, s[12:19] = T# curr */
    s_bfe_u32 s38, s41, 0x20015
    s_cmp_eq_u32 s38, 1
    s_cbranch_scc0 .Ln_vote_frame
    s_bcnt1_i32_b64 s43, s[58:59]
    s_cmp_gt_u32 s43, s80
    s_cbranch_scc0 .Ln_voted
    s_waitcnt lgkmcnt(0)
    image_load v[4:6], v[2:3], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D /* prev(p) */
    v_add_f32 v8, v12, v13              /* sign from red + green: red/blue police light does not cancel */
    s_waitcnt vmcnt(0)
    v_sub_f32 v4, v16, v4               /* v7 = (curr(p) - prev(p)) . (curr_bi - prev_bi) */
    v_sub_f32 v5, v17, v5
    v_sub_f32 v6, v18, v6
    v_mul_f32 v7, v4, v12
    v_fmac_f32 v7, v5, v13
    v_fmac_f32 v7, v6, v14
    v_cmp_lt_f32 vcc, 0x3be56042, v7    /* 0.007 */
    s_and_b64 vcc, vcc, s[58:59]
    s_bcnt1_i32_b64 s45, vcc
    v_cmp_lt_f32_e64 s[2:3], 0, v8
    s_and_b64 s[2:3], s[2:3], vcc
    s_bcnt1_i32_b64 s53, s[2:3]
    s_sub_u32 s54, s45, s53
    s_min_u32 s53, s53, s54
    s_lshl_b32 s53, s53, 3
    s_lshl_b32 s54, s45, 1
    s_cmp_gt_u32 s54, s43
    s_cbranch_scc0 .Ln_voted
    s_cmp_le_u32 s53, s45
    s_cbranch_scc0 .Ln_voted
.Ln_vote_blend:
    v_cmp_gt_f32 vcc, 1.0, v28          /* light change: plain blend at t */
    v_cndmask_b32_e64 v29, v29, s85, vcc
    s_branch .Ln_voted
.Ln_vote_frame:
    s_cmp_eq_u32 s38, 2
    s_cbranch_scc1 .Ln_vote_blend
    s_cmp_eq_u32 s38, 3
    s_cbranch_scc0 .Ln_voted
    s_mov_b64 s[28:29], 0               /* camera cut or garbage vectors: the block shows curr(p) */
    s_mov_b64 s[30:31], 0
    s_branch .Ln_voted
