/* fg_tint.s -- the bands and the colours, in place, on the finished 3D picture before the tone curve (fg_tint.h). gfx1013, wave64, 8x8.
 *
 * Like fg_copy.s it runs in the game's own stream and takes NO user data: what it reads lies behind it in its slot of 512 bytes:
 *   +0x1a0 T# of the picture   +0x1c0 the game's 701..706 of this frame: middle, -, -, top, middle, bottom   +0x1d8 the user's six:
 *   how much of the bands goes (0..1), light (factor; 0 = no colours wanted), colour (0 grey, 1 as it is), and a factor each for red, green, blue
 * The slot before has the game's numbers of the frame before. The smaller gain of the two counts: should the effects of a frame have taken
 * other numbers than the ones we read, the edge is a little darker for one frame, and never lighter.
 *
 * The game multiplies row y by  top + (middle - top) y / m  above m and  middle + (bottom - middle)(y - m) / (1 - m)  below it (701 = m; the two
 * halves 702 and 703 are 0.5 everywhere, which is a straight line). Here: middle / that, never under 1 and never over 12. At m it is 1 on
 * both sides, so nothing has an edge; what is lighter than the middle stays.
 *
 * Rows where nothing changes are neither read nor written.
 * VGPRS: 12 */
.text
.globl fg_tint
.p2align 8

/* gain of row v2 (0..1) in \out for m, top, middle, bottom in s[\n], s[\n + 3 ...]; v8..v10 and vcc are free. Odd numbers need no care: m from
 * 1 on is "all above", under 0 "all below", and what comes out under 1, over 12 or as no number is taken care of behind it. */
.macro gain out, n
    v_subrev_f32 v9, s[\n], v2
    v_cmp_lt_f32 vcc, 0, v9                         /* below the middle */
    v_mov_b32 v8, s[\n]
    v_sub_f32 v10, 1.0, v8
    v_cndmask_b32 v8, v8, v10, vcc
    v_rcp_f32 v8, v8
    v_mul_f32 v8, |v9|, v8                          /* how far from the middle, 0..1 */
    v_mov_b32 v10, s[\n + 3]
    v_mov_b32 v9, s[\n + 5]
    v_cndmask_b32 v9, v10, v9, vcc                  /* the number at that edge */
    v_subrev_f32 v10, s[\n + 4], v9
    v_fma_f32 v10, v10, v8, s[\n + 4]               /* what the game multiplies with */
    v_rcp_f32 v10, v10
    v_mul_f32 \out, s[\n + 4], v10
.endm

fg_tint:
    s_getpc_b64 s[2:3]                              /* = slot + 4 */
    s_load_dwordx16 s[8:23], s[2:3], 0x19c glc dlc  /* T#; this frame's six, and the first two of the user */
    s_load_dwordx4 s[24:27], s[2:3], 0x1dc glc dlc
.globl fg_tint_before
fg_tint_before:                                     /* the daemon puts another way into the first slot: its slot before is the last one */
    s_load_dwordx8 s[28:35], s[2:3], -0x44 glc dlc
    v_lshl_add_u32 v0, s0, 3, v0
    v_lshl_add_u32 v1, s1, 3, v1
    v_cvt_f32_u32 v2, v1
    s_waitcnt lgkmcnt(0)
    s_bfe_u32 s4, s10, 0xe000e                      /* height - 1 */
    s_add_u32 s4, s4, 1
    v_cvt_f32_u32 v3, s4
    v_rcp_f32 v3, v3
    v_add_f32 v2, 0.5, v2
    v_mul_f32 v2, v2, v3
    gain v3, 16
    gain v11, 28
    v_min_f32 v3, v3, v11
    v_max_f32 v3, 1.0, v3
    v_min_f32 v3, 0x41400000, v3
    v_add_f32 v3, -1.0, v3
    v_mul_f32 v3, s22, v3                           /* 0 = nothing to give back in this row */
    s_cmp_lg_u32 s23, 0                             /* light 0: nobody asked for colours, the other four are 1 */
    s_cselect_b32 s23, s23, 1.0
    s_cbranch_scc1 .Lall
    v_cmpx_lt_f32 0x3a83126f, v3                    /* 0.001 */
    s_cbranch_execz .Lend
.Lall:
    image_load v[4:7], v[0:1], s[8:15] dmask:0xf dim:SQ_RSRC_IMG_2D glc dlc
    v_add_f32 v3, 1.0, v3
    v_mul_f32 v3, s23, v3
    s_waitcnt vmcnt(0)
    s_mov_b32 s5, 0x477fe000                        /* 65504 */
    v_mul_f32 v8, 0x3e59b3d0, v4                    /* light: 0.2126 0.7152 0.0722 */
    v_fmac_f32 v8, 0x3f371759, v5
    v_fmac_f32 v8, 0x3d93dd98, v6
    s_waitcnt_depctr 0xfffe                         /* gfx10.1: exec was read by the load */
    v_cmpx_gt_f32 s5, v8                            /* endless, or no number: the game's own texel stays (less itself it would be black) */
    v_sub_f32 v4, v4, v8
    v_sub_f32 v5, v5, v8
    v_sub_f32 v6, v6, v8
    v_fma_f32 v4, v4, s24, v8
    v_fma_f32 v5, v5, s24, v8
    v_fma_f32 v6, v6, s24, v8
    v_mul_f32 v4, s25, v4
    v_mul_f32 v5, s26, v5
    v_mul_f32 v6, s27, v6
    v_mul_f32 v4, v4, v3
    v_mul_f32 v5, v5, v3
    v_mul_f32 v6, v6, v3
    v_med3_f32 v4, v4, 0, s5
    v_med3_f32 v5, v5, 0, s5
    v_med3_f32 v6, v6, 0, s5
    image_store v[4:7], v[0:1], s[8:15] dmask:0xf dim:SQ_RSRC_IMG_2D glc
.Lend:
    s_endpgm
