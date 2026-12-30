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
    s_load_dwordx8 s[4:11],  s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0x20 glc dlc
    s_load_dwordx8 s[20:27], s[0:1], 0xe0 glc dlc /* T# depth first: T# out takes its place when depth is done */
    s_load_dwordx16 s[28:43], s[0:1], 0x60 glc dlc /* T# vel, s[36:39] = +0x80; s[40:43] is not used */
    s_load_dwordx4 s[52:55], s[0:1], 0x90 glc dlc
    s_load_dwordx8 s[56:63], s[0:1], 0xa0 glc dlc
    s_load_dwordx4 s[44:47], s[0:1], 0xc0 glc dlc

    /* Output pixel coordinates: v2 = px (0..max_x), v3 = py (0..max_y) */
    s_lshl_b32 s2, s2, 3
    s_lshl_b32 s3, s3, 3
    v_add_nc_u32 v2, s2, v0
    v_add_nc_u32 v3, s3, v1
    v_cvt_f32_u32 v4, v2
    v_cvt_f32_u32 v5, v3
    s_waitcnt lgkmcnt(0)
    s_mov_b32 s42, s45                  /* depth_ok; s44, s46 = ATW right-stick nudge (atw_dx, atw_dy) */
    s_mov_b32 s41, s47                  /* mode flags: never modified, the post pass reads them too */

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
    v_fma_f32 v6, 2.0, v8, v6
    v_fma_f32 v7, 2.0, v9, v7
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
    v_fma_f32 v20, v4, v24, v20         /* top.r */
    v_fma_f32 v21, v4, v25, v21         /* top.g */
    v_fma_f32 v22, v4, v26, v22         /* top.b */

    v_sub_f32 v12, v12, v27
    v_sub_f32 v13, v13, v28
    v_sub_f32 v14, v14, v29
    v_fma_f32 v27, v4, v12, v27         /* bot.r */
    v_fma_f32 v28, v4, v13, v28         /* bot.g */
    v_fma_f32 v29, v4, v14, v29         /* bot.b */

    v_sub_f32 v27, v27, v20
    v_sub_f32 v28, v28, v21
    v_sub_f32 v29, v29, v22
    v_fma_f32 v20, v5, v27, v20         /* out.r */
    v_fma_f32 v21, v5, v28, v21         /* out.g */
    v_fma_f32 v22, v5, v29, v22         /* out.b */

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
    v_fma_f32 v22, -2.0, v10, v22
    v_fma_f32 v23, -2.0, v11, v23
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
    v_fma_f32 v20, v4, v12, v20
    v_fma_f32 v21, v4, v13, v21
    v_fma_f32 v22, v4, v14, v22
    v_sub_f32 v9, v9, v6
    v_sub_f32 v10, v10, v7
    v_sub_f32 v11, v11, v8
    v_fma_f32 v6, v4, v9, v6
    v_fma_f32 v7, v4, v10, v7
    v_fma_f32 v8, v4, v11, v8
    v_sub_f32 v6, v6, v20
    v_sub_f32 v7, v7, v21
    v_sub_f32 v8, v8, v22
    v_fma_f32 v20, v5, v6, v20
    v_fma_f32 v21, v5, v7, v21
    v_fma_f32 v22, v5, v8, v22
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
    v_fma_f32 v27, 0.5, v28, 0xbca3d70a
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
    s_mov_b32 s43, 0x3e051eb8
    s_bitcmp1_b32 s41, 1
    s_cselect_b32 s43, 0x3de147ae, s43
    v_cndmask_b32_e64 v29, v29, s43, s[60:61]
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
    v_fma_f32 v27, -2.0, v29, 0x40400000
    v_mul_f32 v29, v29, v29
    v_mul_f32 v29, v29, v27
    s_cmp_lt_u32 s44, 1.0               /* t = 1/3 */
    s_cselect_b32 s43, 0, 1.0           /* nearer endpoint: prev at t = 1/3, else curr */
    v_sub_f32 v27, s43, v30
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
    /* Native PS5 Oberon (gfx1013) Post-Processing Pass (0.000 ms early-out when OFF):
     *   - RCAS / CAS Contrast Adaptive Sharpening (bits[15:8]: 0..100)
     *   - Depth-Based GPU Effects (bits[17:16]: 1 = Foreground-Only RCAS, 2 = Depth Bokeh DoF)
     *   - DoF Focus Plane (bits[31:24]: 0..100, reversed-Z R32_FLOAT) */
    s_bfe_u32 s45, s41, 0x80008           /* s45 = rcas_sharp (0..100) */
    s_bfe_u32 s43, s41, 0x20010            /* s43 = depth_fx (0=off, 1=fg_rcas, 2=dof) */
    s_or_b32   s40, s45, s43
    s_cbranch_scc0 .Lstore_final
    s_load_dwordx8 s[4:11],  s[0:1], 0x00 glc dlc /* T# curr: the loop swapped it with T# prev */
    s_load_dwordx8 s[12:19], s[0:1], 0xe0 glc dlc /* T# depth, used only if depth_ok */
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
    v_fma_f32 v4, 2.0, v17, v4          /* 4 l_e */
    v_add_f32 v5, v20, v22
    v_fma_f32 v5, 2.0, v21, v5          /* 4 l_l */
    v_add_f32 v6, v23, v25
    v_fma_f32 v6, 2.0, v24, v6          /* 4 l_r */
    v_add_f32 v7, v26, v28
    v_fma_f32 v7, 2.0, v27, v7          /* 4 l_u */
    v_add_f32 v8, v29, v31
    v_fma_f32 v8, 2.0, v30, v8          /* 4 l_d */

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
    v_fma_f32 v16, v13, v20, v16
    v_fma_f32 v17, v13, v21, v17
    v_fma_f32 v18, v13, v22, v18

.Lstore_final:
    s_waitcnt lgkmcnt(0)                /* T# out */
    image_store v[16:19], v[2:3], s[20:27] dmask:0xf dim:SQ_RSRC_IMG_2D glc slc
    s_endpgm
