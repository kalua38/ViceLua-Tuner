/* VGPRS: 12 */
/* fg_grab.s: the capture on demand (vt/fg_grab.h). Runs only in the few passes for which the daemon asks for it (fg_grab=1).
 *
 * The packet of the small pass then names this program and more rows of groups. Rows 0 to 68 go straight on to the small pass itself, which stands
 * exactly 768 bytes behind (fg_sh_lay; the packet declares the registers of the small pass, which are more): not one register but SCC is touched, so what it does is what it always does. The rows from 69 on copy a window
 * of 1920x768 pixels of the pictures N and N-1, as they are read by the pass that follows, into our own memory: each into the part that the set of
 * copies of its frame leaves free (fg_copy.h; free up to 2240x1260). In the order of lines, r | g << 10 | b << 20, all bits of a 10-bit picture.
 *   set + 0xb40000: lines 0 to 511      set + 0x15a0000: lines 512 to 767
 * Nothing at all before a fill, without the copy of N-1, or with bigger copies: the daemon looks at the same things from its side. */
.set ROWS, 69                               /* FG_SH_GRAB_FROM */
.set X0, 896                                /* FG_GRAB_X0, _Y0 */
.set Y0, 1152
.text
.globl fg_grab
.p2align 8
fg_grab:
    s_cmp_gt_u32 s5, ROWS - 1
    s_cbranch_scc1 .Lgrab
    s_branch .Lsmall_pass
.Lgrab:
    s_load_dword s6, s[0:1], 0xcc glc dlc
    s_load_dwordx8 s[8:15], s[0:1], 0x00 glc dlc        /* the picture N, */
    s_load_dwordx8 s[16:23], s[0:1], 0x20 glc dlc       /*   N-1, */
    s_load_dwordx2 s[24:25], s[0:1], 0x60 glc dlc       /* our vectors of N, */
    s_load_dwordx2 s[26:27], s[0:1], 0x100 glc dlc      /*   of N-1, */
    s_load_dwordx2 s[28:29], s[0:1], 0x80 glc dlc       /*   their size */
    s_waitcnt lgkmcnt(0)
    s_bitcmp1_b32 s6, 22
    s_cbranch_scc0 .Lend
    s_and_b32 s6, s6, 3
    s_cmp_eq_u32 s6, 2
    s_cbranch_scc1 .Lend
    s_add_u32 s28, s28, 255                 /* blocks of 256x128 that the vectors take: 90 at most */
    s_add_u32 s29, s29, 127
    s_lshr_b32 s28, s28, 8
    s_lshr_b32 s29, s29, 7
    s_mul_i32 s28, s28, s29
    s_cmp_gt_u32 s28, 90
    s_cbranch_scc1 .Lend

    s_sub_u32 s5, s5, ROWS                  /* the block of 8x8 pixels: 240 x 96 of them in 60 x 384 groups */
    s_and_b32 s7, s5, 3
    s_lshr_b32 s5, s5, 2
    s_mul_i32 s7, s7, 60
    s_add_u32 s4, s4, s7
    s_cmp_gt_u32 s4, 239
    s_cbranch_scc1 .Lend
    s_cmp_gt_u32 s5, 95
    s_cbranch_scc1 .Lend
    v_lshl_add_u32 v0, s4, 3, v0
    v_lshl_add_u32 v1, s5, 3, v1
    v_add_nc_u32 v2, X0, v0
    v_add_nc_u32 v3, Y0, v1
    image_load v[4:6], v[2:3], s[8:15] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[8:10], v[2:3], s[16:23] dmask:0x7 dim:SQ_RSRC_IMG_2D

    s_cmp_lt_u32 s5, 64
    s_mov_b32 s6, 0xb40000
    s_cselect_b32 s6, s6, 0x11e0000         /* 0x15a0000 less the 512 lines before */
    v_mul_u32_u24 v1, 7680, v1
    v_lshl_add_u32 v0, v0, 2, v1
    v_add_nc_u32 v0, s6, v0                 /* offset in the set, below 24 MiB */
    s_and_b32 s25, s25, 0xff
    s_and_b32 s27, s27, 0xff
    s_lshl_b64 s[24:25], s[24:25], 8
    s_lshl_b64 s[26:27], s[26:27], 8
    s_and_b32 s24, s24, 0xffff0000
    s_and_b32 s26, s26, 0xffff0000
    s_waitcnt vmcnt(0)

    v_mov_b32 v7, 0x447fc000                /* 1023 */
    v_mul_f32 v4, v4, v7
    v_mul_f32 v5, v5, v7
    v_mul_f32 v6, v6, v7
    v_mul_f32 v8, v8, v7
    v_mul_f32 v9, v9, v7
    v_mul_f32 v10, v10, v7
    v_add_f32 v4, 0.5, v4
    v_add_f32 v5, 0.5, v5
    v_add_f32 v6, 0.5, v6
    v_add_f32 v8, 0.5, v8
    v_add_f32 v9, 0.5, v9
    v_add_f32 v10, 0.5, v10
    v_cvt_u32_f32 v4, v4
    v_cvt_u32_f32 v5, v5
    v_cvt_u32_f32 v6, v6
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    v_cvt_u32_f32 v10, v10
    v_lshl_or_b32 v4, v5, 10, v4
    v_lshl_or_b32 v4, v6, 20, v4
    v_lshl_or_b32 v8, v9, 10, v8
    v_lshl_or_b32 v8, v10, 20, v8
    global_store_dword v0, v4, s[24:25]
    global_store_dword v0, v8, s[26:27]
.Lend:
    s_endpgm
    .fill (768 - (. - fg_grab)) / 4, 4, 0xbf9f0000      /* s_code_end: what is fetched ahead, and the length that fg_shkit_host.h counts on */
.Lsmall_pass:                               /* fg_inter_pre.s begins here */
