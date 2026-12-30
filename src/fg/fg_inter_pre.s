/* RELEASED: 1 */
/* VGPRS: 56. Two small passes in one file, joined by junta_pre.py: which one runs, the flags of the pass behind it say. And a third
 * thing in every one of them when the daemon asks for it (vt/fg_ui.h): THE LAYER OF THE GAME'S INTERFACE.
 *
 * The game draws all of its interface into one 3840x2160 RGBA8 image of its own and lays it over the frame last. Here, and only here, that
 * image is read; what the big shaders get is a mask in our own memory, one bit per pixel. This pass is over in a fraction of a
 * millisecond, right behind the frame, long before the game touches the image again; the big ones and the fills run on into the next frame.
 *   s2 = 0: nothing of it, and s2, s3 are the one group, 0 and 0, as always. Else user data, written by the daemon at any moment, a word at a time:
 *   s2: bits 0-23 the address of the image >> 16   bit 24 always 1   bit 25 the image may be read   bit 26 the big shaders may use the masks
 *   s3: until when it may be read, s_memrealtime >> 16 (0.66 ms). The daemon goes on writing a later moment, a third of a second ahead, as long
 *       as it finds the image in place. When it does not come round to it, or the game stands in a menu, the time runs out by itself:
 *       an address nobody has looked after lately never gets to the GPU's texture units.
 *   s4, s5: the group. 60 x 69 of them: (0, 0) does what this pass always did; (1, 0) looks at 2048 points of the layer (.Lu_look) and says
 *       whether the masks are good, at the same time, so each has a word of its own for its flags: +0x88 and +0xc4; rows 1 to 68 make the mask (.Lu_mask), 8x4 pixels per lane, not before a fill
 * The mask: a 32-bit word for 8x4 pixels, 480 words a row; bit (x & 7) + 8 (y & 3) is set when one of the texels (x..x+1, y..y+1) is more than 16/255
 * opaque, so that one word tells whether a bilinear read at (x, y) touches the interface. It lies in the last MiB of the 16 that a copy of the
 * vectors may take: free up to 2560x1440. At + 0xfd200 the token of the frame it belongs to: without the right one there is no mask.
 * THE HINTS: how far the pieces of the interface moved since N-1 (a prompt that hangs in the street, a pin, an icon on the rim of the map), so that
 * the big shader can show them where they are at its moment and not where N has them. Every group of the mask looks for its own 64x32 pixels in the mask
 * of N-1 (.Lu_moved). One dword per block of 8x8, 480 a row, at the mask + 0x880000 (behind the copy of the depth, free up to 2560x1440 too), all 0
 * or two halves, each x + 128 | y + 128 << 8, the way from N to the moment to show, whole pixels:
 *   high: the interface that N has in this block goes that way      low: interface that went that way arrives in this block
 * And one half word per tile of 64x32 at the mask + 0xfd400, two rows of them in one row of 60 dwords: x and y, a signed byte each, the whole way from N to N-1
 * of a piece in this tile or in one near. 0 = no hint in the whole tile. Where a tile could not tell by itself, half map and half icon, the big shader
 * tries that way pixel by pixel, by the colours.
 * The half word 0x8080 is no way: a crown of leaves, in a tile without interface. Then the high half of the word of a block is where its pixels of N come from, see .Lh_crown.
 * The pass before clears both and says so at the mask + 0x8fe900, with its own token: without that word there are no hints. It says 0 when more than 40 of the
 * 2048 points changed: then nobody looks, one frame later.
 * Into the table, all of it behind what the CPU writes, except the flag in a word that the CPU writes again before every pass:
 *   +0x88 bits 2, 3 (bit 0 is the CPU's, which writes the word again before every pass): what 64 probes over the whole frame say of its light (.Lr_vote; no fill): 0 = nothing, or too few vectors; 1 = ordinary
 *           motion: every block judges by itself; 2 = a flash or a change of exposure: plain blend; 3 = a cut: N as it is
 *   +0x88 bit 6: the sampler of the GPU (one bilinear read) gives what four loads and a blend by hand give, at 64 places of N, four of them at least
 *           with something to see. Without it the big pass goes on by hand
 *   +0x88 bit 5: at +0x140 the eight numbers of fg_inter.s that are the same for every block, see .Ln_frame there
 *   +0x88 bit 7: a cut: no masks for this pass, whatever +0xc4 says
 *   +0xc4 bit 4: there are hints, bit 1: there are masks for this pass. Then +0x160: address of the mask of N, +0x168: of the older image at 0x20
 *   +0x170: points covered | points opaque and white or black << 12 | bits 24-29: good, mask of N-1 there, refused because: covered,
 *           colours, lost, bit 29 = a fill     +0x174: of those the picture agrees | points in the mask of N-1 << 12
 *   +0x178: of those gone from the layer though the picture did not change     +0x17c: s_memrealtime >> 16. For the daemon.
 * The masks of the game's own layer are the idea of Sword and VibePorter (ps5-mvfg), the way to the layer that of Arctco; carried on in
 * ps5-fgng (shaders/motion/uimask.comp) and ViceFX, all GPL-3.0-or-later. */
/* Native PS5 Oberon (gfx1013) compute shader: what fg_blend2.s has to know about the frame as a whole. Once per frame,
 * ONE group of 8x8 (Wave64), right before the main pass.
 * VGPRS: 32
 *
 * Same descriptor table as fg_blend2.s: 0x00 frame N, 0x20 frame N-1, 0x60 vectors N, 0xe0 depth N, 0x100 vectors N-1,
 * 0x120 depth N-1, 0x80 size of the vectors, 0xb0 size of the output. Writes into it:
 *   +0x94: RHO = |motion N-2 -> N-1| / |motion N-1 -> N|, between 0.5 and 2: how much longer or shorter the previous
 *          frame was as a whole (a frame that took 50 ms, a turn that speeds up). 0 = unknown: too few places could be
 *          compared, or no common pace; fg_blend2.s then takes the pace from the depth. 1 when there is enough to compare
 *          and nearly nothing moves. 4 = the copies of N-1 are not those of the frame before N (empty, old, of another
 *          scene): fg_blend2.s does the whole frame the old way.
 *          Sign bit set = light and shadow stand still on the screen over the road that runs out below (a car seen from
 *          behind): fg_blend2.s keeps curr(p) there instead of bringing the shadow along from N-1.
 *          The CPU may put here at 0xc0, BEFORE the pass, what this pass wrote at 0x94 for the last real frame: then the
 *          answer about the light does not change to and fro between two frames. 0 = not known, as before.
 *   +0xc0, +0xc8: vector of the farthest place seen that has one, for sky with nothing around. 0, 0 = none.
 *          The lowest bit of 0xc8 is a flag: the box of the subtitles was found (3840x2160 and HDR only). Then
 *   +0xa8, +0xac: its place in N, +0xb0, +0xb4: in N-1, each y0 << 16 | x0 and h - 1 << 16 | w - 1. Bit 31 of the first: it was
 *          seen in the other picture only.
 *   +0x98, +0x9c: What the interface has at the bottom left just now, written the same way; 0x70007000 = nothing. At other
 *          sizes the numbers of the CPU stay.
 *          When 0x94 is 4: x below the first, y above the second, as the CPU writes them; 0 and anything = nothing.
 *   +0xb8, +0xbc: the reticle in the middle, written the same way; 0x70007000 twice = none, as nearly always.
 *   A cut (one picture black, or nothing in common): 0x94 = 0 and the box at 0x98 covers the whole screen: N as it is.
 *   Nothing of the subtitles when 0x94 is 4. The CPU writes all of these places again before every pass.
 *
 *   v0,v1 lane 0..7   v30,v31 size of the vectors   v[20:21] sums of the pace   v22 depth, v[23:24] vector of the farthest
 *   v25,v26 sums of the road   s59 round   s60 moving, s61 comparable, s62 looked for in N-1, s63 found there, s89 with a
 *   vector in N   s92, s93 colour the same in both pictures, compared   s88 what this pass wrote at 0x94 for the last frame, or 0: the CPU may put it at 0xc0 */
/* Native PS5 Oberon (gfx1013) compute shader: what fg_blend2.s has to know about the frame as a whole. Once per frame,
 * ONE group of 8x8 (Wave64), right before the main pass.
 * VGPRS: 32
 *
 * Same descriptor table as fg_blend2.s: 0x00 frame N, 0x20 frame N-1, 0x60 vectors N, 0xe0 depth N, 0x100 vectors N-1,
 * 0x120 depth N-1, 0x80 size of the vectors, 0xb0 size of the output. Writes three f32 into it:
 *   +0x94: RHO = |motion N-2 -> N-1| / |motion N-1 -> N|, between 0.5 and 2: how much longer or shorter the previous
 *          frame was as a whole (a frame that took 50 ms, a turn that speeds up). 0 = unknown: too few places could be
 *          compared, or no common pace; fg_blend2.s then takes the pace from the depth. 1 when there is enough to compare
 *          and nearly nothing moves. 4 = the copies of N-1 are not those of the frame before N (empty, old, of another
 *          scene): fg_blend2.s does the whole frame the old way.
 *          Sign bit set = light and shadow stand still on the screen over the road that runs out below (a car seen from
 *          behind): fg_blend2.s keeps curr(p) there instead of bringing the shadow along from N-1.
 *          The CPU may put here at 0xc0, BEFORE the pass, what this pass wrote at 0x94 for the last real frame: then the
 *          answer about the light does not change to and fro between two frames. 0 = not known, as before.
 *   +0xc0, +0xc8: vector of the farthest place seen that has one, for sky with nothing around. 0, 0 = none.
 *
 *   v0,v1 lane 0..7   v30,v31 size of the vectors   v[20:21] sums of the pace   v22 depth, v[23:24] vector of the farthest
 *   v25,v26 sums of the road   s59 round   s60 moving, s61 comparable, s62 looked for in N-1, s63 found there, s89 with a
 *   vector in N   s92, s93 colour the same in both pictures, compared   s88 what this pass wrote at 0x94 for the last frame, or 0: the CPU may put it at 0xc0 */
.text
.globl fg_pre_main
.p2align 8
fg_pre_main:
    s_mov_b64 s[100:101], 0
    s_cmp_eq_u32 s2, 0
    s_cbranch_scc1 .Lu_alone
    s_mov_b64 s[100:101], s[2:3]
    s_lshl_b32 s14, s4, 3
    s_lshl_b32 s15, s5, 3
    s_and_b32 s4, s100, 0xffffff        /* T# of the layer, as the game's own draw has it (fg_layer.h compares all of it) */
    s_add_u32 s11, s4, 0x1fe            /* its compression data */
    s_lshl_b32 s4, s4, 8
    s_mov_b32 s5, 0xc3800000
    s_mov_b32 s6, 0x021bc3bf
    s_mov_b32 s7, 0x91b00fac
    s_mov_b32 s8, 0
    s_mov_b32 s9, 0x00700000
    s_mov_b32 s10, 0x006b0000
    s_cmp_lg_u32 s15, 0
    s_cbranch_scc1 .Lu_mask
    s_cmp_eq_u32 s14, 8
    s_cbranch_scc1 .Lu_look
    s_cmp_lg_u32 s14, 0
    s_cbranch_scc1 .Lu_mask             /* (2, 0) to (8, 0): .Lg_extra */
.Lu_alone:
    s_load_dword s99, s[0:1], 0xcc glc dlc
    s_waitcnt lgkmcnt(0)
    s_mov_b32 s104, 0                   /* the verdict of .Lr_vote, in its place */
    s_mov_b32 s102, 0                   /* 128 = a cut */
    s_and_b32 s99, s99, 3
    s_cmp_eq_u32 s99, 2                 /* a fill */
    s_cbranch_scc1 .Lfill_pre

    s_load_dwordx8 s[4:11],  s[0:1], 0x60 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0xe0 glc dlc
    s_load_dwordx16 s[20:35], s[0:1], 0x100 glc dlc
    s_load_dwordx2 s[36:37], s[0:1], 0x80 glc dlc
    s_load_dwordx2 s[56:57], s[0:1], 0xb0 glc dlc
    s_load_dwordx8 s[72:79], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[80:87], s[0:1], 0x20 glc dlc
    s_load_dword s88, s[0:1], 0xc0 glc dlc
    v_cvt_f32_u32 v0, v0
    v_cvt_f32_u32 v1, v1
    v_mov_b32 v20, 0
    v_mov_b32 v21, 0
    v_mov_b32 v22, 4.0
    v_mov_b32 v23, 0
    v_mov_b32 v24, 0
    s_mov_b32 s59, 0
    s_mov_b32 s60, 0
    s_mov_b32 s61, 0
    s_mov_b32 s62, 0
    s_mov_b32 s63, 0
    s_mov_b32 s89, 0
    s_mov_b32 s38, 0x3f87ae14           /* 1.06 and 0.0002: same depth within 6 % */
    s_mov_b32 s39, 0x3951b717
    s_mov_b32 s43, 0x459c4000           /* 5000: beyond it (-10000, NaN) there is no vector */
    s_waitcnt lgkmcnt(0)
    v_cvt_f32_u32 v30, s36
    v_cvt_f32_u32 v31, s37
    v_rcp_f32 v27, v30
    v_rcp_f32 v28, v31
    v_cvt_f32_u32 v25, s56
    v_cvt_f32_u32 v26, s57
    v_mul_f32 v27, v27, v25             /* output pixels per vector texel */
    v_mul_f32 v28, v28, v26
    v_readfirstlane_b32 s90, v27
    v_readfirstlane_b32 s91, v28
    s_mov_b32 s92, 0
    s_mov_b32 s93, 0

    /* Four rounds of 64 probes, each at another place of the cells of an 8x8 grid over the whole screen */
.Lr_round:
    s_lshl_b32 s44, s59, 2
    s_lshr_b32 s45, 0x1032, s44         /* quarters of a cell: 2 3 0 1 to the right, 2 0 1 3 down */
    s_lshr_b32 s46, 0x3102, s44
    s_and_b32 s45, s45, 3
    s_and_b32 s46, s46, 3
    v_cvt_f32_u32 v2, s45
    v_cvt_f32_u32 v3, s46
    v_fmamk_f32 v2, v2, 0x3e800000, v0
    v_fmamk_f32 v3, v3, 0x3e800000, v1
    v_mul_f32 v2, v2, v30
    v_mul_f32 v3, v3, v31
    v_mul_f32 v2, 0x3e000000, v2
    v_mul_f32 v3, 0x3e000000, v3
    v_cvt_u32_f32 v4, v2
    v_cvt_u32_f32 v5, v3
    image_load v[6:7], v[4:5], s[4:11]    dmask:0x3 dim:SQ_RSRC_IMG_2D /* vector and depth of N */
    image_load v8, v[4:5], s[12:19]       dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[9:10], v[4:5], s[20:27]  dmask:0x3 dim:SQ_RSRC_IMG_2D /* of N-1, same texel */
    image_load v11, v[4:5], s[28:35]      dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    /* Pace. A probe counts if both vectors exist, it moves 2 texels or more and the depth is the same: then it is the
     * same place of the scene, not something that passed by.
     * v20 = sum of V(N) . V(N-1) / |V(N)|,  v21 = sum of V(N) . V(N) / |V(N)| */
    v_add_f32_e64 v12, |v6|, |v7|
    v_add_f32_e64 v13, |v9|, |v10|
    v_cmp_gt_f32_e64 s[2:3], s43, v12   /* N has a vector there */
    s_bcnt1_i32_b64 s44, s[2:3]
    s_add_u32 s89, s89, s44
    v_cmp_gt_f32_e64 s[66:67], s43, v13
    s_and_b64 s[66:67], s[66:67], s[2:3]
    v_fma_f32 v14, s38, v8, s39
    v_cmp_le_f32 vcc, v11, v14
    s_and_b64 s[66:67], s[66:67], vcc
    v_fma_f32 v14, s38, v11, s39
    v_cmp_le_f32 vcc, v8, v14
    s_and_b64 s[66:67], s[66:67], vcc
    s_bcnt1_i32_b64 s44, s[66:67]
    s_add_u32 s61, s61, s44
    v_cmp_le_f32 vcc, 2.0, v12
    s_and_b64 vcc, vcc, s[66:67]
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s60, s60, s44
    v_rcp_f32 v13, v12
    v_mul_f32 v14, v6, v9
    v_fmac_f32 v14, v7, v10
    v_mul_f32 v15, v6, v6
    v_fmac_f32 v15, v7, v7
    v_mul_f32 v14, v14, v13
    v_mul_f32 v15, v15, v13
    v_cndmask_b32 v14, 0, v14, vcc
    v_cndmask_b32 v15, 0, v15, vcc
    v_add_f32 v20, v20, v14
    v_add_f32 v21, v21, v15
    /* The farthest place with a vector so far */
    v_cmp_lt_f32_e64 s[68:69], 0, v8
    s_and_b64 s[68:69], s[68:69], s[2:3]
    v_cmp_lt_f32 vcc, v8, v22
    s_and_b64 vcc, vcc, s[68:69]
    v_cndmask_b32 v22, v22, v8, vcc
    v_cndmask_b32 v23, v23, v6, vcc
    v_cndmask_b32 v24, v24, v7, vcc
    /* Are these the copies of the frame before? What N shows has to be in N-1 where its vector says: same depth within
     * 25 % and a vector. Where N has none (sky), N-1 has none */
    v_cndmask_b32_e64 v6, 0, v6, s[2:3]
    v_cndmask_b32_e64 v7, 0, v7, s[2:3]
    v_add_f32 v6, v2, v6
    v_add_f32 v7, v3, v7
    v_mul_f32 v16, s90, v2              /* and the colour of both pictures, to tell a wrong copy from a cut */
    v_mul_f32 v17, s91, v3
    v_mul_f32 v25, s90, v6
    v_mul_f32 v26, s91, v7
    v_cvt_flr_i32_f32 v16, v16
    v_cvt_flr_i32_f32 v17, v17
    v_cvt_flr_i32_f32 v25, v25
    v_cvt_flr_i32_f32 v26, v26
    image_load v[16:18], v[16:17], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[25:27], v[25:26], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v[9:10], v[6:7], s[20:27]  dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v11, v[6:7], s[28:35]      dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_cmp_gt_u32_e64 s[70:71], s36, v6
    v_cmp_gt_u32 vcc, s37, v7
    s_and_b64 s[70:71], s[70:71], vcc   /* still on the screen */
    s_orn2_b64 s[66:67], s[68:69], s[2:3]
    s_and_b64 s[66:67], s[66:67], s[70:71]
    s_bcnt1_i32_b64 s44, s[66:67]
    s_add_u32 s62, s62, s44
    s_mov_b32 s46, 0x3fa00000           /* 1.25 */
    v_fma_f32 v14, s46, v8, s39
    s_waitcnt vmcnt(0)
    v_sub_f32 v16, v16, v25
    v_sub_f32 v17, v17, v26
    v_sub_f32 v18, v18, v27
    v_add_f32_e64 v16, |v16|, |v17|
    v_add_f32_e64 v16, v16, |v18|
    s_and_b64 s[64:65], s[70:71], s[2:3]
    s_bcnt1_i32_b64 s44, s[64:65]
    s_add_u32 s93, s93, s44
    v_cmp_gt_f32 vcc, 0x3e19999a, v16   /* 0.15 */
    s_and_b64 vcc, vcc, s[64:65]
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s92, s92, s44
    v_add_f32_e64 v13, |v9|, |v10|
    v_cmp_gt_f32_e64 s[64:65], s43, v13
    v_cmp_le_f32 vcc, v11, v14
    s_and_b64 s[68:69], s[68:69], vcc
    v_fma_f32 v14, s46, v11, s39
    v_cmp_le_f32 vcc, v8, v14
    s_and_b64 s[68:69], s[68:69], vcc
    s_and_b64 s[68:69], s[68:69], s[64:65]
    v_cmp_ge_f32 vcc, 0xc59c4000, v9    /* the mark of the game, -10000: not just any rubbish */
    s_andn2_b64 s[64:65], vcc, s[2:3]
    s_or_b64 s[68:69], s[68:69], s[64:65]
    s_and_b64 s[68:69], s[68:69], s[70:71]
    s_bcnt1_i32_b64 s44, s[68:69]
    s_add_u32 s63, s63, s44
    s_add_u32 s59, s59, 1
    s_cmp_lt_u32 s59, 4
    s_cbranch_scc1 .Lr_round

    /* The road at the bottom of the screen, where the place of a point in N is already below it: does the picture of N-1
     * brought along with the vector look like what stands there in N and N-1, or do these two look more like each other?
     * Eight rounds of 64 probes in the lowest quarter, right of the minimap: with 128 the answer changed from frame to
     * frame, because a few lane marks decided it. v25 = sum of |N - N-1|, v26 = sum of
     * |moved - N| + |moved - N-1| */
    v_mov_b32 v25, 0
    v_mov_b32 v26, 0
    v_mov_b32 v27, s90
    v_mov_b32 v28, s91
    s_mov_b32 s59, 0
    s_mov_b32 s64, 0
    /* And the same place in N-1 the whole way back, which is the same bit of road: when it looks clearly more like N than what stands at
     * the place itself, the road just runs, whatever the first question says: a joint of the road that comes
     * by half way looked like light that stands still, and the strip at the bottom froze and ran in turn. But not when nearly all of
     * those places were brighter before, or nearly all darker: that is what light does that stands still (s66, s67).
     * v19 = sum of |N - N-1| - 1.3 |whole way - N|, s65 = probes */
    v_mov_b32 v19, 0
    s_mov_b32 s65, 0
    s_mov_b32 s66, 0
    s_mov_b32 s67, 0
.Lr_road:
    s_and_b32 s44, s59, 3
    s_lshl_b32 s44, s44, 3
    s_lshr_b32 s45, s59, 2
    v_cvt_f32_u32 v2, s44
    v_add_f32 v3, v1, v2
    v_add_f32 v3, 0.5, v3
    v_mul_f32 v3, 0x3d000000, v3        /* 0..1 down: 32 rows */
    v_cvt_f32_u32 v2, s45
    v_fma_f32 v2, 0.5, v2, v0
    v_add_f32 v2, 0x3e800000, v2
    v_mul_f32 v2, 0x3e000000, v2        /* 0..1 to the right: 16 columns, a little slanted */
    v_add_f32 v4, -0.5, v3
    v_fmac_f32_e32 v2, 0x3de66666, v4
    v_add_f32 v4, -0.5, v2
    v_fmac_f32_e32 v3, 0x3c800000, v4
    v_mul_f32 v2, 0x3f266666, v2
    v_add_f32 v2, 0x3e4ccccd, v2        /* 0.2 .. 0.85 */
    v_mul_f32 v3, 0.25, v3
    v_add_f32 v3, 0x3f400000, v3        /* 0.75 .. 1 */
    v_mul_f32 v2, v2, v30
    v_mul_f32 v3, v3, v31
    v_cvt_u32_f32 v4, v2
    v_cvt_u32_f32 v5, v3
    image_load v[6:7], v[4:5], s[4:11]    dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v27
    v_mul_f32 v9, v3, v28
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v[10:12], v[8:9], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D /* N */
    image_load v[13:15], v[8:9], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D /* N-1 */
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v16, |v6|, |v7|
    v_cmp_gt_f32_e64 s[2:3], s43, v16
    v_fmamk_f32 v16, v7, 0xbf400000, v3   /* half the way to N and half as much again */
    v_cmp_ge_f32 vcc, v16, v31
    s_and_b64 s[2:3], s[2:3], vcc
    s_mov_b64 s[68:69], s[2:3]
    v_fma_f32 v8, 0.5, v6, v2           /* its place in N-1 */
    v_fma_f32 v9, 0.5, v7, v3
    v_mul_f32 v8, v8, v27
    v_mul_f32 v9, v9, v28
    v_cvt_flr_i32_f32 v8, v8
    v_cvt_flr_i32_f32 v9, v9
    image_load v[16:18], v[8:9], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cmp_gt_u32 vcc, s56, v8
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_gt_u32 vcc, s57, v9
    s_and_b64 vcc, vcc, s[2:3]
    v_add_f32 v8, v2, v6                /* the whole way, for below */
    v_add_f32 v9, v3, v7
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s64, s64, s44
    v_sub_f32 v2, v10, v13
    v_sub_f32 v3, v11, v14
    v_sub_f32 v4, v12, v15
    v_add_f32_e64 v2, |v2|, |v3|
    v_add_f32_e64 v2, v2, |v4|
    v_mov_b32 v29, v2
    v_cmp_lt_f32_e64 s[2:3], 0x3b83126f, v2 /* 0.004. Exactly the same: drawn on the screen, it says nothing about light */
    s_and_b64 vcc, vcc, s[2:3]
    v_cndmask_b32 v2, 0, v2, vcc
    v_add_f32 v25, v25, v2
    s_waitcnt vmcnt(0)
    v_sub_f32 v2, v16, v10
    v_sub_f32 v3, v17, v11
    v_sub_f32 v4, v18, v12
    v_add_f32_e64 v2, |v2|, |v3|
    v_add_f32_e64 v2, v2, |v4|
    v_sub_f32 v3, v16, v13
    v_sub_f32 v4, v17, v14
    v_sub_f32 v5, v18, v15
    v_add_f32_e64 v3, |v3|, |v4|
    v_add_f32_e64 v3, v3, |v5|
    v_add_f32 v2, v2, v3
    v_cndmask_b32 v2, 0, v2, vcc
    v_add_f32 v26, v26, v2
    s_and_b64 s[68:69], s[68:69], s[2:3]
    v_mul_f32 v13, v8, v27
    v_mul_f32 v14, v9, v28
    v_cvt_flr_i32_f32 v13, v13
    v_cvt_flr_i32_f32 v14, v14
    v_cvt_flr_i32_f32 v16, v8
    v_cvt_flr_i32_f32 v17, v9
    v_cmp_gt_u32 vcc, s56, v13
    s_and_b64 s[68:69], s[68:69], vcc
    v_cmp_gt_u32 vcc, s57, v14
    s_and_b64 s[68:69], s[68:69], vcc
    image_load v[13:15], v[13:14], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:17], v[16:17], s[20:27] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_f32_e64 v18, |v6|, |v7|
    v_mul_f32 v18, 0x3e4ccccd, v18      /* 0.2 */
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v16, |v16|, |v17|     /* what stood there ran too: road, not the car */
    v_cmp_ge_f32 vcc, v16, v18
    s_and_b64 s[68:69], s[68:69], vcc
    v_cmp_gt_f32 vcc, s43, v16
    s_and_b64 vcc, vcc, s[68:69]
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s65, s65, s44
    v_sub_f32 v13, v13, v10
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_add_f32 v16, v13, v14
    v_add_f32 v16, v16, v15
    v_cmp_lt_f32_e64 s[2:3], 0x3c23d70a, v16 /* 0.01 brighter before */
    s_and_b64 s[2:3], s[2:3], vcc
    s_bcnt1_i32_b64 s44, s[2:3]
    s_add_u32 s66, s66, s44
    v_cmp_gt_f32_e64 s[2:3], 0xbc23d70a, v16 /* darker */
    s_and_b64 s[2:3], s[2:3], vcc
    s_bcnt1_i32_b64 s44, s[2:3]
    s_add_u32 s67, s67, s44
    v_add_f32_e64 v13, |v13|, |v14|
    v_add_f32_e64 v13, v13, |v15|
    v_min_f32 v13, 0x3e19999a, v13      /* 0.15: no single mark decides */
    v_min_f32 v29, 0x3e19999a, v29
    v_fmamk_f32 v13, v13, 0xbfa66666, v29
    v_cndmask_b32 v13, 0, v13, vcc
    v_add_f32 v19, v19, v13
    s_add_u32 s59, s59, 1
    s_cmp_lt_u32 s59, 8
    s_cbranch_scc1 .Lr_road

    /* Sums of the 64 lanes, in lane 0; and the farthest of them */
    v_add_f32_dpp v20, v20, v20 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v20, 16
    v_readlane_b32 s41, v20, 32
    v_readlane_b32 s42, v20, 48
    v_add_f32 v20, s40, v20
    v_add_f32 v20, s41, v20
    v_add_f32 v20, s42, v20
    v_add_f32_dpp v21, v21, v21 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v21, 16
    v_readlane_b32 s41, v21, 32
    v_readlane_b32 s42, v21, 48
    v_add_f32 v21, s40, v21
    v_add_f32 v21, s41, v21
    v_add_f32 v21, s42, v21
    v_add_f32_dpp v25, v25, v25 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v25, 16
    v_readlane_b32 s41, v25, 32
    v_readlane_b32 s42, v25, 48
    v_add_f32 v25, s40, v25
    v_add_f32 v25, s41, v25
    v_add_f32 v25, s42, v25
    v_add_f32_dpp v26, v26, v26 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v26, v26, v26 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v26, v26, v26 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v26, v26, v26 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v26, 16
    v_readlane_b32 s41, v26, 32
    v_readlane_b32 s42, v26, 48
    v_add_f32 v26, s40, v26
    v_add_f32 v26, s41, v26
    v_add_f32 v26, s42, v26
    v_add_f32_dpp v19, v19, v19 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v19, 16
    v_readlane_b32 s41, v19, 32
    v_readlane_b32 s42, v19, 48
    v_add_f32 v19, s40, v19
    v_add_f32 v19, s41, v19
    v_add_f32 v19, s42, v19
    v_mov_b32 v2, v22
    v_min_f32_dpp v2, v2, v2 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v2, v2, v2 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v2, v2, v2 row_half_mirror row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v2, v2, v2 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v2, 16
    v_readlane_b32 s41, v2, 32
    v_readlane_b32 s42, v2, 48
    v_min_f32 v2, s40, v2
    v_min_f32 v2, s41, v2
    v_min_f32 v2, s42, v2
    v_readfirstlane_b32 s44, v2
    v_cmp_eq_u32 vcc, s44, v22
    s_ff1_i32_b64 s45, vcc
    v_readlane_b32 s40, v23, s45
    v_readlane_b32 s41, v24, s45
    v_mov_b32 v4, s40                   /* 0, 0 without any */
    v_mov_b32 v5, s41
    /* RHO */
    v_rcp_f32 v13, v21
    v_mul_f32 v12, v20, v13
    /* A copy with the depth or the vectors missing: the picture goes on from N-1 to N, and N has vectors in 64 probes or more, but fewer than 16 can be compared,
     * or those of N-1 are all exactly 0 where N moves. s[70:71] = the whole frame the old way */
    v_cmp_eq_f32 vcc, 0, v20
    s_cmp_gt_u32 s60, 15
    s_cselect_b64 s[70:71], vcc, 0
    s_cmp_lt_u32 s61, 16
    s_cselect_b64 s[70:71], exec, s[70:71]
    s_cmp_gt_u32 s89, 63
    s_cselect_b64 s[70:71], s[70:71], 0
    s_lshl_b32 s92, s92, 1
    s_cmp_gt_u32 s92, s93               /* only if the picture itself goes on: after a cut N-1 is another scene, but its own */
    s_cselect_b64 s[70:71], s[70:71], 0
    v_cmp_lt_f32 vcc, 0.5, v12          /* beyond that it is another motion, not a longer one (steps, a hit): 0 */
    v_cndmask_b32 v12, 0, v12, vcc
    v_cmp_gt_f32 vcc, 2.0, v12
    v_cndmask_b32 v12, 0, v12, vcc
    s_cmp_lt_u32 s60, 16                /* too few that move: 1 if as many could be compared, else 0 */
    s_cselect_b64 s[2:3], exec, 0
    s_cmp_lt_u32 s61, 16
    s_cselect_b32 s44, 0, 1.0
    v_mov_b32 v3, s44
    v_cndmask_b32_e64 v12, v12, v3, s[2:3]
    /* Light that stands still: |N - N-1| below 0.80 of the other (0.93 took a motorway by day for one), in 64 probes or more. Near that value the answer of the
     * last frame stays (s88) */
    s_mov_b32 s44, 0x40200000           /* 2 / 0.80, if the answer for the last frame is not known */
    s_cmp_gt_u32 s88, 0
    s_cselect_b32 s44, 0x402ce4b4, s44  /* 2 / 0.74: it was no */
    s_cmp_gt_u32 s88, 0x80000000
    s_cselect_b32 s44, 0x401172b8, s44  /* 2 / 0.88: it was yes */
    v_mul_f32 v25, s44, v25
    v_cmp_lt_f32 vcc, v25, v26
    v_or_b32 v3, 0x80000000, v12
    v_cndmask_b32 v3, v12, v3, vcc
    s_cmp_gt_u32 s65, 31
    s_cselect_b64 s[2:3], exec, 0
    v_cmp_lt_f32 vcc, 0, v19
    s_and_b64 s[2:3], s[2:3], vcc
    s_max_u32 s44, s66, s67
    s_min_u32 s45, s66, s67
    s_mul_i32 s45, s45, 5
    s_cmp_lt_u32 s44, s45               /* neither side has five times the other */
    s_cselect_b64 s[2:3], s[2:3], 0     /* it runs with the road */
    s_cmp_gt_u32 s64, 63
    s_cselect_b64 vcc, exec, 0
    s_andn2_b64 vcc, vcc, s[2:3]
    v_cndmask_b32 v12, v12, v3, vcc
    /* Fewer than a third found in N-1: not its copies. Without a common pace, fewer than three quarters */
    s_lshl_b32 s44, s63, 1
    s_add_u32 s44, s44, s63
    v_readfirstlane_b32 s45, v12
    s_lshl_b32 s46, s63, 2
    s_lshl_b32 s47, s62, 1
    s_add_u32 s47, s47, s62             /* 4 found < 3 looked for */
    s_lshl_b32 s45, s45, 1
    s_cselect_b32 s46, s44, s46
    s_cselect_b32 s47, s62, s47
    s_cmp_gt_u32 s92, s93
    s_cselect_b32 s46, s46, s44
    s_cselect_b32 s47, s47, s62
    /* But the tokens know it, struct fg_copy: when both sets hold what the game copied one right behind the other, nothing of this is a wrong copy. It is a door, a bin or
     * a leaf that passes close and fills the screen, and the old way (no masks, no depth of N-1) is worst just there */
    s_and_b32 s2, s0, 0xffff0000
    s_add_u32 s44, s2, 0x2020000        /* where the copies of set 0 begin */
    s_or_b32 s2, s2, 0x5000
    s_mov_b32 s3, s1
    s_load_dwordx2 s[40:41], s[2:3], 0x0 glc dlc
    s_lshl_b32 s45, s4, 8               /* N's */
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s45, s44
    s_cselect_b32 s44, s40, s41
    s_cselect_b32 s45, s41, s40
    s_add_u32 s44, s44, 0xfffffff0
    s_xor_b32 s44, s44, 1               /* fg_copy_prev */
    s_cmp_eq_u32 s44, s45
    s_cselect_b32 s47, 0, s47
    s_cselect_b32 s44, s63, 0
    s_cmp_gt_u32 s44, 63                /* and a depth or vectors that are missing are found nowhere */
    s_cselect_b64 s[70:71], 0, s[70:71]
    s_cmp_lt_u32 s46, s47
    s_cselect_b64 vcc, exec, 0
    s_or_b64 vcc, vcc, s[70:71]
    v_cndmask_b32 v12, v12, 4.0, vcc
    v_and_b32 v5, 0xfffffffe, v5       /* the lowest bit is a flag, see below */

    /* ------------------------------------------------------------------------------------------------------------------
     * THE BOX OF THE SUBTITLES. Three quarters of (5.9, 5.0, 8.0) nits over the picture, hard edges, centred on x 1919, down to
     * row 1981, from row 1889 (one line), 1793 (two) or 1697 (three) on. The game draws it over the finished picture, so
     * nothing but the picture tells. It must never be seen where there is none: all four edges have to show it, each as the
     * step from a colour to exactly what the box makes of that colour. Only 3840x2160 and only HDR: the numbers are those.
     * Twice: s88 = 0 N, 1 N-1. Found: s[94:95], s[96:97] = y0 << 16 | x0, (h - 1) << 16 | (w - 1); else far off the screen.
     * v12, v4, v5 stay as they are. v0, v1 = 0..7. The answers of the pass before are in the way of nothing */
    s_cmpk_eq_u32 s56, 3840
    s_cbranch_scc0 .Lr_end
    s_cmpk_eq_u32 s57, 2160
    s_cbranch_scc0 .Lr_end
    s_mov_b64 s[70:71], s[90:91]        /* output pixels per vector texel, for later */
    s_mov_b32 s94, 0x70007000
    s_mov_b32 s95, 0x00100010
    s_mov_b64 s[96:97], s[94:95]
    s_load_dword s99, s[0:1], 0xcc glc dlc
    v_cvt_u32_f32 v0, v0
    v_cvt_u32_f32 v1, v1
    v_lshl_add_u32 v2, v1, 3, v0        /* lane 0..63 */
    s_mov_b64 s[4:5], s[72:73]
    s_mov_b64 s[6:7], s[74:75]
    s_mov_b64 s[8:9], s[76:77]
    s_mov_b64 s[10:11], s[78:79]
    s_mov_b32 s88, 0
    v_readfirstlane_b32 s98, v12
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s98, 4.0               /* the old way knows no box of subtitles */
    s_cbranch_scc1 .Lr_hud
    s_bitcmp1_b32 s99, 21
    s_cbranch_scc0 .Lr_hud
.Lr_box:
    /* The lower edge first: 64 columns, 40 pixels apart, row 1976 against row 1988 */
    v_mad_u32_u24 v6, v2, 40, 659
    v_mov_b32 v7, 1988
    v_mov_b32 v9, 1976
    v_mov_b32 v8, v6
    image_load v[13:15], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:18], v[8:9], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mov_b32 v19, 0xbfd28295
    v_fmaak_f32 v19, v19, v13, 0x401234ec
    v_fmaak_f32 v19, v19, v13, 0xbdfeb075
    v_fmaak_f32 v19, v19, v13, 0xbc86ad2e
    v_fmaak_f32 v19, v19, v13, 0x3e763348
    v_mov_b32 v20, 0xbfc950db
    v_fmaak_f32 v20, v20, v14, 0x4005c5ac
    v_fmaak_f32 v20, v20, v14, 0x3ca6defc
    v_fmaak_f32 v20, v20, v14, 0xbd022142
    v_fmaak_f32 v20, v20, v14, 0x3e6ad03e
    v_mov_b32 v21, 0xbfdfbc2c
    v_fmaak_f32 v21, v21, v15, 0x4026f1d4
    v_fmaak_f32 v21, v21, v15, 0xbec6c227
    v_fmaak_f32 v21, v21, v15, 0x3c8183f9
    v_fmaak_f32 v21, v21, v15, 0x3e85f1bf
    v_sub_f32 v22, v13, v19
    v_sub_f32 v23, v14, v20
    v_sub_f32 v24, v15, v21
    v_add_f32_e64 v22, |v22|, |v23|
    v_add_f32_e64 v22, v22, |v24|
    v_cmp_lt_f32_e64 s[64:65], 0x3d4ccccd, v22 /* the box would show here */
    v_mul_f32 v22, 0x3ee66666, v22
    v_add_f32 v22, 0x3ba3d70a, v22
    v_sub_f32 v19, v16, v19
    v_sub_f32 v23, v17, v20
    v_sub_f32 v24, v18, v21
    v_add_f32_e64 v19, |v19|, |v23|
    v_add_f32_e64 v19, v19, |v24|
    v_cmp_le_f32 vcc, v19, v22
    s_and_b64 vcc, vcc, s[64:65]
    s_mov_b64 s[66:67], vcc
    s_andn2_b64 s[68:69], s[64:65], vcc /* it would show and does not */
    /* How far to both sides? For k = 0 .. 31 columns: those that fit less those that do not. The greatest wins, and all
     * that are equal to it (columns where nothing would show) stay possible. Lanes 0 .. 31 */
    v_and_b32 v3, 31, v2
    v_xor_b32 v6, 31, v3                /* 31 - k */
    v_mov_b32 v7, s66
    v_mov_b32 v8, s67
    v_lshrrev_b32 v7, v6, v7
    v_lshlrev_b32 v8, v6, v8
    v_bcnt_u32_b32 v9, v7, 0
    v_bcnt_u32_b32 v9, v8, v9           /* fit */
    v_mov_b32 v7, s68
    v_mov_b32 v8, s69
    v_lshrrev_b32 v7, v6, v7
    v_lshlrev_b32 v8, v6, v8
    v_bcnt_u32_b32 v10, v7, 0
    v_bcnt_u32_b32 v10, v8, v10         /* do not */
    v_cvt_f32_u32 v11, v9
    v_cvt_f32_u32 v13, v10
    v_sub_f32 v11, v11, v13
    v_max_f32 v11, 0, v11
    v_max_f32_dpp v27, v11, v11 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v27, 0
    v_readlane_b32 s41, v27, 16
    v_readlane_b32 s42, v27, 32
    v_readlane_b32 s43, v27, 48
    s_max_u32 s40, s40, s41
    s_max_u32 s42, s42, s43
    s_max_u32 s40, s40, s42
    s_cmp_lt_u32 s40, 0x40a00000        /* 5.0 */
    s_cbranch_scc1 .Lr_box_no
    v_cmp_eq_u32 vcc, s40, v11
    s_mov_b64 s[42:43], vcc
    s_mov_b32 s43, 0
    s_ff1_i32_b64 s44, s[42:43]         /* first and last k */
    s_flbit_i32_b64 s45, s[42:43]
    s_sub_u32 s45, 63, s45
    v_readlane_b32 s46, v9, s44
    v_readlane_b32 s47, v10, s44
    s_lshl_b32 s47, s47, 1              /* inside at most one in three that does not fit: rough asphalt */
    s_cmp_gt_u32 s47, s46
    s_cbranch_scc1 .Lr_box_no
    s_mul_i32 s89, s44, 40              /* half the width, from s89 + 20 on */
    s_mul_i32 s99, s45, 40
    s_add_u32 s99, s99, 64              /* up to here */
    /* Rows: lanes in groups of 8 rows (4 above, 3 below the one expected) for the lower edge and the three upper ones. 24
     * columns. v24 = the step between two neighbours, v25 = how much nearer to
     * the colour with the box, v26 = how much the box changes */
    v_and_b32 v3, 7, v2
    v_lshrrev_b32 v6, 3, v2
    v_and_b32 v6, 3, v6                 /* 0: lower edge, 1 2 3: lines */
    v_mad_u32_u24 v7, v6, 96, 0
    v_sub_nc_u32 v7, 1985, v7
    v_cmp_eq_u32 vcc, 0, v6
    v_mov_b32 v8, 1982
    v_cndmask_b32 v7, v7, v8, vcc
    v_add3_u32 v3, v3, v7, 0xfffffffc   /* row where the other side of the edge begins */
    v_cndmask_b32_e64 v31, 0, 1.0, vcc
    v_mov_b32 v24, 0
    v_mov_b32 v25, 0
    v_mov_b32 v26, 0
    v_lshrrev_b32 v30, 5, v2            /* 0, 1 */
    s_mov_b32 s44, 0
.Lr_rows:
    s_lshl_b32 s60, s44, 1
    v_mov_b32 v6, s60
    v_add_nc_u32 v6, v6, v30
    v_lshl_add_u32 v6, v6, 1, 1         /* odd: 1 .. 47 of 48 */
    v_mov_b32 v27, s89
    v_mad_u32_u24 v6, v6, v27, 0        /* times half the width / 24 = of the width / 48 */
    v_cvt_f32_u32 v6, v6
    v_mul_f32 v6, 0x3d2aaaab, v6
    v_cvt_u32_f32 v6, v6
    s_sub_u32 s45, 1919, s89
    v_mov_b32 v27, s45
    v_add_nc_u32 v6, v6, v27
    v_mov_b32 v8, v6
    v_mov_b32 v10, v6
    v_cmp_lt_f32 vcc, 0, v31            /* lower edge: outside is below */
    v_add_nc_u32 v7, -7, v3
    v_add_nc_u32 v9, 6, v3
    v_mov_b32 v27, v7
    v_cndmask_b32 v7, v7, v9, vcc
    v_cndmask_b32 v9, v9, v27, vcc
    v_add_nc_u32 v11, -1, v3
    image_load v[13:15], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:18], v[8:9], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[19:21], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v11, v3
    image_load v[27:29], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v6, v19, v27
    v_sub_f32 v8, v20, v28
    v_sub_f32 v9, v21, v29
    v_add_f32_e64 v6, |v6|, |v8|
    v_add_f32_e64 v6, v6, |v9|
    v_sub_f32 v23, v16, v13
    v_sub_f32 v27, v17, v14
    v_sub_f32 v28, v18, v15
    v_add_f32_e64 v23, |v23|, |v27|
    v_add_f32_e64 v23, v23, |v28|
    v_mov_b32 v19, 0xbfd28295
    v_fmaak_f32 v19, v19, v13, 0x401234ec
    v_fmaak_f32 v19, v19, v13, 0xbdfeb075
    v_fmaak_f32 v19, v19, v13, 0xbc86ad2e
    v_fmaak_f32 v19, v19, v13, 0x3e763348
    v_mov_b32 v20, 0xbfc950db
    v_fmaak_f32 v20, v20, v14, 0x4005c5ac
    v_fmaak_f32 v20, v20, v14, 0x3ca6defc
    v_fmaak_f32 v20, v20, v14, 0xbd022142
    v_fmaak_f32 v20, v20, v14, 0x3e6ad03e
    v_mov_b32 v21, 0xbfdfbc2c
    v_fmaak_f32 v21, v21, v15, 0x4026f1d4
    v_fmaak_f32 v21, v21, v15, 0xbec6c227
    v_fmaak_f32 v21, v21, v15, 0x3c8183f9
    v_fmaak_f32 v21, v21, v15, 0x3e85f1bf
    v_sub_f32 v22, v13, v19
    v_sub_f32 v27, v14, v20
    v_sub_f32 v28, v15, v21
    v_add_f32_e64 v22, |v22|, |v27|
    v_add_f32_e64 v22, v22, |v28|
    v_sub_f32 v19, v16, v19
    v_sub_f32 v27, v17, v20
    v_sub_f32 v28, v18, v21
    v_add_f32_e64 v19, |v19|, |v27|
    v_add_f32_e64 v19, v19, |v28|
    v_sub_f32 v23, v23, v19
    v_mul_f32 v27, -1.0, v22
    v_cmp_gt_f32 vcc, 0x3df5c28f, v19   /* far from both: a letter */
    v_cndmask_b32 v23, v27, v23, vcc
    v_cmp_lt_f32 vcc, 0, v23
    v_cndmask_b32 v6, 0, v6, vcc         /* the step counts where it fits */
    v_add_f32 v24, v24, v6
    v_add_f32 v25, v25, v23
    v_add_f32 v26, v26, v22
    s_add_u32 s44, s44, 1
    s_cmp_lt_u32 s44, 12
    s_cbranch_scc1 .Lr_rows
    v_mul_f32 v27, 0x3ecccccd, v26                  /* half as good as perfect, and enough to see */
    v_cmp_ge_f32_e64 s[60:61], v25, v27
    v_cmp_le_f32 vcc, 0.5, v26
    s_and_b64 s[60:61], s[60:61], vcc
    v_cndmask_b32_e64 v24, 0, v24, s[60:61] /* the sharpest row of those that fit */
    v_max_f32_dpp v27, v24, v24 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_half_mirror row_mask:0xf bank_mask:0xf
    v_cmp_eq_u32_e64 s[62:63], v27, v24
    v_cmp_lt_f32 vcc, 0, v24
    s_and_b64 s[62:63], s[62:63], vcc
    s_and_b32 s60, s62, 0xff            /* lower edge */
    s_cbranch_scc0 .Lr_box_no
    s_mov_b32 s61, 0
    s_ff1_i32_b64 s44, s[60:61]
    v_readlane_b32 s44, v3, s44         /* first row below it */
    s_lshr_b32 s60, s62, 8              /* upper edge: one line, else two, else three */
    s_and_b32 s60, s60, 0xffffff
    s_cbranch_scc0 .Lr_box_no
    s_ff1_i32_b64 s43, s[60:61]
    s_add_u32 s43, s43, 8
    v_readlane_b32 s43, v3, s43
    s_sub_u32 s98, s44, s43             /* h */
    s_mov_b32 s44, s43                  /* y0 */
    /* Half the width: 64 in one go, from the narrowest possible to the widest. Eight rows, both sides at once. s47 = the
     * sharpest step so far, s46 = its half width */
    s_mov_b32 s46, 0
    s_mov_b32 s47, 0
    s_add_u32 s89, s89, 12
.Lr_wide:
    v_mov_b32 v3, s89
    v_add_nc_u32 v3, v3, v2
    v_mov_b32 v24, 0
    v_mov_b32 v25, 0
    v_mov_b32 v26, 0
    v_mov_b32 v30, 0
    s_mov_b32 s60, 0
.Lr_side:
    s_lshr_b32 s61, s60, 1
    s_mul_i32 s62, s61, s98             /* row y0 + 8 + k (h - 16) / 8 */
    s_lshl_b32 s61, s61, 4
    s_sub_u32 s62, s62, s61
    s_lshr_b32 s62, s62, 3
    s_add_u32 s62, s62, s44
    s_add_u32 s62, s62, 9
    v_mov_b32 v7, s62
    v_mov_b32 v9, s62
    v_mov_b32 v11, s62
    s_and_b32 s61, s60, 1
    s_cbranch_scc1 .Lr_side_right
    v_sub_nc_u32 v6, 1912, v3           /* left: 7 outside, 6 inside, and the two at the edge */
    v_sub_nc_u32 v8, 1925, v3
    v_sub_nc_u32 v10, 1918, v3
    s_branch .Lr_side_go
.Lr_side_right:
    v_add_nc_u32 v6, 1925, v3
    v_add_nc_u32 v8, 1912, v3
    v_add_nc_u32 v10, 1918, v3
.Lr_side_go:
    image_load v[13:15], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:18], v[8:9], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[19:21], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v10, 1, v10
    image_load v[27:29], v[10:11], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v6, v19, v27
    v_sub_f32 v8, v20, v28
    v_sub_f32 v9, v21, v29
    v_add_f32_e64 v6, |v6|, |v8|
    v_add_f32_e64 v6, v6, |v9|
    v_sub_f32 v23, v16, v13
    v_sub_f32 v27, v17, v14
    v_sub_f32 v28, v18, v15
    v_add_f32_e64 v23, |v23|, |v27|
    v_add_f32_e64 v23, v23, |v28|
    v_mov_b32 v19, 0xbfd28295
    v_fmaak_f32 v19, v19, v13, 0x401234ec
    v_fmaak_f32 v19, v19, v13, 0xbdfeb075
    v_fmaak_f32 v19, v19, v13, 0xbc86ad2e
    v_fmaak_f32 v19, v19, v13, 0x3e763348
    v_mov_b32 v20, 0xbfc950db
    v_fmaak_f32 v20, v20, v14, 0x4005c5ac
    v_fmaak_f32 v20, v20, v14, 0x3ca6defc
    v_fmaak_f32 v20, v20, v14, 0xbd022142
    v_fmaak_f32 v20, v20, v14, 0x3e6ad03e
    v_mov_b32 v21, 0xbfdfbc2c
    v_fmaak_f32 v21, v21, v15, 0x4026f1d4
    v_fmaak_f32 v21, v21, v15, 0xbec6c227
    v_fmaak_f32 v21, v21, v15, 0x3c8183f9
    v_fmaak_f32 v21, v21, v15, 0x3e85f1bf
    v_sub_f32 v22, v13, v19
    v_sub_f32 v27, v14, v20
    v_sub_f32 v28, v15, v21
    v_add_f32_e64 v22, |v22|, |v27|
    v_add_f32_e64 v22, v22, |v28|
    v_sub_f32 v19, v16, v19
    v_sub_f32 v27, v17, v20
    v_sub_f32 v28, v18, v21
    v_add_f32_e64 v19, |v19|, |v27|
    v_add_f32_e64 v19, v19, |v28|
    v_sub_f32 v23, v23, v19
    v_mul_f32 v27, -1.0, v22
    v_cmp_gt_f32 vcc, 0x3df5c28f, v19   /* far from both: a letter */
    v_cndmask_b32 v23, v27, v23, vcc
    v_cmp_lt_f32 vcc, 0, v23
    v_cndmask_b32 v6, 0, v6, vcc
    v_add_f32 v25, v25, v23
    v_add_f32 v26, v26, v22
    s_cmp_lg_u32 s61, 0
    s_cselect_b64 s[64:65], exec, 0
    v_cndmask_b32_e64 v8, v6, 0, s[64:65]
    v_cndmask_b32_e64 v9, 0, v6, s[64:65]
    v_add_f32 v24, v24, v8              /* left */
    v_add_f32 v30, v30, v9              /* right */
    s_add_u32 s60, s60, 1
    s_cmp_lt_u32 s60, 16
    s_cbranch_scc1 .Lr_side
    v_mul_f32 v27, 0.5, v26
    v_cmp_ge_f32_e64 s[60:61], v25, v27
    v_cmp_le_f32 vcc, 0.5, v26
    s_and_b64 s[60:61], s[60:61], vcc
    v_add_f32 v6, v24, v30
    v_cndmask_b32_e64 v6, 0, v6, s[60:61]
    v_max_f32_dpp v27, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v27, 0
    v_readlane_b32 s41, v27, 16
    v_readlane_b32 s42, v27, 32
    v_readlane_b32 s43, v27, 48
    s_max_u32 s40, s40, s41
    s_max_u32 s42, s42, s43
    s_max_u32 s40, s40, s42
    s_cmp_gt_u32 s40, s47
    s_cbranch_scc0 .Lr_wide_no
    s_mov_b32 s47, s40
    v_cmp_eq_u32 vcc, s40, v6
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s46, v3, s43
    v_mov_b32 v8, s40
    v_mul_f32 v8, 0x3ea8f5c3, v8        /* 0.33 */
    v_mov_b32 v9, s43
    v_sub_nc_u32 v10, v2, v9
    v_add_nc_u32 v10, 3, v10
    v_cmp_gt_u32_e64 s[60:61], 7, v10   /* up to 3 to both sides of it */
    v_cndmask_b32_e64 v6, 0, v24, s[60:61]
    v_max_f32_dpp v27, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v27, 0
    v_readlane_b32 s41, v27, 16
    v_readlane_b32 s42, v27, 32
    v_readlane_b32 s43, v27, 48
    s_max_u32 s40, s40, s41
    s_max_u32 s42, s42, s43
    s_max_u32 s40, s40, s42
    v_mov_b32 v7, s40
    v_cmp_le_f32 vcc, v8, v7            /* a third of both or more: that side knows better, by up to 3 */
    s_mov_b32 s90, s46
    s_cbranch_vccz .Lr_wide_24
    v_cmp_eq_u32 vcc, s40, v6
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s90, v3, s43
.Lr_wide_24:
    v_cndmask_b32_e64 v6, 0, v30, s[60:61]
    v_max_f32_dpp v27, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v27, v27, v27 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v27, 0
    v_readlane_b32 s41, v27, 16
    v_readlane_b32 s42, v27, 32
    v_readlane_b32 s43, v27, 48
    s_max_u32 s40, s40, s41
    s_max_u32 s42, s42, s43
    s_max_u32 s40, s40, s42
    v_mov_b32 v7, s40
    v_cmp_le_f32 vcc, v8, v7            /* a third of both or more: that side knows better, by up to 3 */
    s_mov_b32 s91, s46
    s_cbranch_vccz .Lr_wide_30
    v_cmp_eq_u32 vcc, s40, v6
    s_ff1_i32_b64 s43, vcc
    v_readlane_b32 s91, v3, s43
.Lr_wide_30:
.Lr_wide_no:
    s_add_u32 s89, s89, 64
    s_cmp_lt_u32 s89, s99
    s_cbranch_scc1 .Lr_wide
    s_cmp_eq_u32 s46, 0
    s_cbranch_scc1 .Lr_box_no
    s_sub_u32 s45, 1919, s90            /* from 1919 - s90 to 1918 + s91 */
    s_add_u32 s47, s90, s91
    s_sub_u32 s47, s47, 1               /* w - 1 */
    s_lshl_b32 s43, s44, 16
    s_or_b32 s96, s43, s45
    s_sub_u32 s44, s98, 1
    s_lshl_b32 s44, s44, 16
    s_or_b32 s97, s44, s47
.Lr_box_no:
    s_cmp_eq_u32 s88, 1
    s_cbranch_scc1 .Lr_box_end
    s_mov_b32 s88, 1
    s_mov_b64 s[92:93], s[96:97]        /* N */
    s_mov_b64 s[96:97], s[94:95]
    s_mov_b64 s[4:5], s[80:81]
    s_mov_b64 s[6:7], s[82:83]
    s_mov_b64 s[8:9], s[84:85]
    s_mov_b64 s[10:11], s[86:87]
    s_branch .Lr_box
.Lr_box_end:                            /* N in s[92:93], N-1 in s[96:97]; the lowest bit of 0xc8 says that there is one */
    /* SECOND LOOK, with the finder of the fill (m6/tapar3/box.s, with a proof behind it: PROOF) wherever the one above saw nothing: that one
     * averages, lets 256 points vote and also finds the box on rough asphalt, where the first misses one picture in six */
    s_cmp_eq_u32 s92, s94
    s_cselect_b32 s44, 1, 0
    s_cmp_eq_u32 s96, s94
    s_cselect_b32 s44, 1, s44
    s_cmp_eq_u32 s44, 0
    s_cbranch_scc1 .Lr_seg_no
    v_readfirstlane_b32 s36, v4
    v_readfirstlane_b32 s37, v5
    v_readfirstlane_b32 s38, v12
    /* ==== The subtitle box of the game, in the image at 0x00 and in the one at 0x20 ================================
     * One see-through rectangle for all lines: rows 1888 - 96 (n - 1) .. 1983 of 2160, centred on the screen, 75 % of
     * (5.9, 5.0, 8.0) nits in linear light. Just inside its upper and lower edge the picture must be that blend of what
     * is just outside: 128 distances from the middle, both sides, vote for it (5 points) or against (-2); where the
     * two colours would be alike they do not vote. The best sum from the middle outwards gives the width, for each
     * number of lines; a second look at 64 distances gives it to the pixel.
     * Writes +0xb0 (image at 0x00) and +0xb4 (image at 0x20), over the size of the output, which nobody needs any more:
     *   bit 31 = 1: looked   bits 26:24 number of lines, 0 = no box   bits 23:12 last column   bits 11:0 first column
     * v0, v1 = lane 0..7 as floats, s56, s57 = size of the output, s[72:79], s[80:87] = the two images.
     * Keeps v4, v5, v12 (in s36..s38). Uses v2..v43, s2..s39, s44..s55, vcc. */
    s_load_dword s39, s[0:1], 0xcc glc dlc
    s_mov_b32 s17, 0x80000000
    s_mov_b32 s18, 0x80000000
    s_mov_b32 s12, 0                    /* which image */
    s_waitcnt lgkmcnt(0)
    s_bfe_u32 s39, s39, 0x10015         /* only in HDR and at 3840x2160: elsewhere nobody has seen the box */
    s_cmpk_eq_u32 s57, 2160
    s_cselect_b32 s39, s39, 0
    s_cmp_eq_u32 s39, 0
    s_cbranch_scc1 .Lbx_end
    s_mov_b32 s103, 0
.Lbx_image:                             /* a fill comes here too, with s103 = 1 */
    s_mov_b32 s14, 0                    /* best sum, float */
    s_mov_b32 s15, 0                    /* its number of lines */
    s_mov_b32 s16, 0                    /* its distance */
    s_mov_b64 s[8:9], 0                 /* sums of the first 64 distances, per edge */
    s_mov_b64 s[10:11], 0
    v_mov_b32 v24, 0
    v_mov_b32 v25, 0
    v_mov_b32 v26, 0
    v_mov_b32 v27, 0
    s_mov_b32 s7, 0                     /* round: 0, 1 = distances 5, 18 ..; 2 = to the pixel */
.Lbx_round:
    v_mov_b32 v3, 5
    v_lshl_add_u32 v3, v2, 3, v3
    v_lshl_add_u32 v3, v2, 2, v3
    v_add_nc_u32 v3, v2, v3             /* 5 + 13 lane */
    s_mul_i32 s20, s7, 832
    v_add_nc_u32 v3, s20, v3
    s_mov_b32 s6, 0                     /* edge: 0 = lower, n = upper one of n lines */
    s_cmp_eq_u32 s7, 2
    s_cbranch_scc0 .Lbx_edge
    v_add_nc_u32 v3, s16, v2
    v_max_u32 v3, 22, v3
    v_add_nc_u32 v3, -20, v3
.Lbx_edge:
    s_mul_i32 s20, s6, 96
    s_sub_u32 s2, 1989, s20             /* 1893 - 96 (n - 1): inside, the next one a row further in */
    s_sub_u32 s3, 1979, s20             /* 1883 - 96 (n - 1): outside */
    s_mov_b32 s4, 1
    s_cmp_eq_u32 s6, 0
    s_cselect_b32 s2, 1978, s2
    s_cselect_b32 s3, 1990, s3
    s_cselect_b32 s4, -1, s4
    s_mov_b32 s5, 0                     /* side */
.Lbx_side:
    s_cmp_eq_u32 s5, 0                  /* both sides at once, the second one waits in v32..v43 */
    s_cbranch_scc0 .Lbx_second
    s_add_u32 s20, s2, s4
    s_sub_u32 s21, s3, s4
    v_add_nc_u32 v6, 1920, v3
    v_mov_b32 v7, s2
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v7, s3
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, 1, v6
    v_mov_b32 v7, s20
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v7, s21
    image_load v[17:19], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_sub_nc_u32 v6, 1919, v3
    v_mov_b32 v7, s2
    image_load v[32:34], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v7, s3
    image_load v[38:40], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v6, 1, v6
    v_mov_b32 v7, s20
    image_load v[35:37], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v7, s21
    image_load v[41:43], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    s_branch .Lbx_there
.Lbx_second:
    v_mov_b32 v8, v32
    v_mov_b32 v9, v33
    v_mov_b32 v10, v34
    v_mov_b32 v11, v35
    v_mov_b32 v12, v36
    v_mov_b32 v13, v37
    v_mov_b32 v14, v38
    v_mov_b32 v15, v39
    v_mov_b32 v16, v40
    v_mov_b32 v17, v41
    v_mov_b32 v18, v42
    v_mov_b32 v19, v43
.Lbx_there:
    v_add_f32 v8, v8, v11
    v_add_f32 v9, v9, v12
    v_add_f32 v10, v10, v13
    v_add_f32 v14, v14, v17
    v_add_f32 v15, v15, v18
    v_add_f32 v16, v16, v19
    v_mul_f32 v8, 0.5, v8
    v_mul_f32 v9, 0.5, v9
    v_mul_f32 v10, 0.5, v10
    v_mul_f32 v14, 0.5, v14
    v_mul_f32 v15, 0.5, v15
    v_mul_f32 v16, 0.5, v16
    v_mov_b32 v17, 0xbfe23de7           /* PQ of 0.25 light(outside) + 0.75 (5.9, 5.0, 8.0) nits, within 0.0013 */
    v_mov_b32 v18, 0xbfd60e7d
    v_mov_b32 v19, 0xbfedbc8d
    v_fmaak_f32 v17, v17, v14, 0x401dfca8
    v_fmaak_f32 v18, v18, v15, 0x400ea895
    v_fmaak_f32 v19, v19, v16, 0x403260fe
    v_fmaak_f32 v17, v17, v14, 0xbe5a9c1d
    v_fmaak_f32 v18, v18, v15, 0xbd249f1a
    v_fmaak_f32 v19, v19, v16, 0xbef87e96
    v_fmaak_f32 v17, v17, v14, 0xbad81703
    v_fmaak_f32 v18, v18, v15, 0xbcc18bd0
    v_fmaak_f32 v19, v19, v16, 0x3d10bec1
    v_fmaak_f32 v17, v17, v14, 0x3e75c150
    v_fmaak_f32 v18, v18, v15, 0x3e6acde8
    v_fmaak_f32 v19, v19, v16, 0x3e856a55
    v_sub_f32 v14, v14, v17             /* what the box would change */
    v_sub_f32 v15, v15, v18
    v_sub_f32 v16, v16, v19
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_sub_f32 v8, v8, v17               /* what the inside lacks */
    v_sub_f32 v9, v9, v18
    v_sub_f32 v10, v10, v19
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_cmp_lt_f32_e64 s[30:31], 0x3d4ccccd, v14 /* 0.05 */
    v_cmp_gt_f32_e64 s[28:29], 0x3d75c28f, v8 /* 0.06 */
    s_and_b64 s[28:29], s[28:29], s[30:31]
    v_mul_f32 v14, 0x3ee66666, v14      /* 0.45 */
    v_cmp_lt_f32 vcc, v8, v14
    s_and_b64 s[28:29], s[28:29], vcc   /* for */
    s_andn2_b64 s[30:31], s[30:31], s[28:29] /* against */
    v_mbcnt_lo_u32_b32 v8, s28, 0
    v_mbcnt_hi_u32_b32 v8, s29, v8
    v_mbcnt_lo_u32_b32 v9, s30, 0
    v_mbcnt_hi_u32_b32 v9, s31, v9
    v_cndmask_b32_e64 v10, 0, 1, s[28:29]
    v_cndmask_b32_e64 v11, 0, 1, s[30:31]
    v_add_nc_u32 v8, v8, v10            /* from the middle up to this lane */
    v_add_nc_u32 v9, v9, v11
    v_lshl_add_u32 v8, v9, 16, v8
    v_add_nc_u32 v24, v24, v8
    s_bcnt1_i32_b64 s20, s[28:29]
    s_bcnt1_i32_b64 s21, s[30:31]
    s_lshl_b32 s21, s21, 16
    s_add_u32 s8, s8, s20
    s_add_u32 s8, s8, s21
    s_add_u32 s5, s5, 1
    s_cmp_lt_u32 s5, 2
    s_cbranch_scc1 .Lbx_side
    s_cmp_eq_u32 s7, 2
    s_cbranch_scc1 .Lbx_fine
    v_mov_b32 v7, v24                   /* the next edge has the next sum */
    v_mov_b32 v24, v25
    v_mov_b32 v25, v26
    v_mov_b32 v26, v27
    v_mov_b32 v27, v7
    s_mov_b32 s20, s8
    s_mov_b32 s8, s9
    s_mov_b32 s9, s10
    s_mov_b32 s10, s11
    s_mov_b32 s11, s20
    s_add_u32 s6, s6, 1
    s_cmp_lt_u32 s6, 4
    s_cbranch_scc1 .Lbx_edge
    s_add_u32 s7, s7, 1
    s_cmp_eq_u32 s7, 1
    s_cbranch_scc0 .Lbx_judge
    v_mov_b32 v28, v24
    v_mov_b32 v29, v25
    v_mov_b32 v30, v26
    v_mov_b32 v31, v27
    v_mov_b32 v24, s8
    v_mov_b32 v25, s9
    v_mov_b32 v26, s10
    v_mov_b32 v27, s11
    s_branch .Lbx_round

.Lbx_judge:                             /* v24..27 = far half, v28..31 = near half: lower edge, upper ones */
    s_mov_b32 s6, 1
.Lbx_lines:
    v_add_nc_u32 v8, v28, v29
    v_add_nc_u32 v9, v24, v25
    v_and_b32 v7, 0xffff, v8
    v_cvt_f32_u32 v7, v7
    v_lshrrev_b32 v10, 16, v8
    v_cvt_f32_u32 v10, v10
    v_mul_f32 v10, -2.0, v10
    v_fmac_f32_e32 v10, 0x40a00000, v7
    v_and_b32 v7, 0xffff, v9
    v_cvt_f32_u32 v7, v7
    v_lshrrev_b32 v11, 16, v9
    v_cvt_f32_u32 v11, v11
    v_mul_f32 v11, -2.0, v11
    v_fmac_f32_e32 v11, 0x40a00000, v7
    v_max_f32 v13, v10, v11
    v_mov_b32 v6, v13
    v_max_f32_dpp v6, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s20, v6, 16
    v_readlane_b32 s21, v6, 32
    v_readlane_b32 s22, v6, 48
    v_max_f32 v6, s20, v6
    v_max_f32 v6, s21, v6
    v_max_f32 v6, s22, v6
    v_readfirstlane_b32 s23, v6
    v_cmp_eq_f32_e64 s[28:29], s23, v10
    v_cmp_eq_f32_e64 s[30:31], s23, v11
    s_ff1_i32_b64 s24, s[28:29]
    s_cmp_lg_u64 s[28:29], 0
    s_cbranch_scc0 .Lbx_far
    v_readlane_b32 s25, v28, s24
    v_readlane_b32 s26, v29, s24
    v_readlane_b32 s27, v3, s24         /* v3 = distances of the far half */
    s_sub_u32 s27, s27, 832
    s_branch .Lbx_got
.Lbx_far:
    s_ff1_i32_b64 s24, s[30:31]
    v_readlane_b32 s25, v24, s24
    v_readlane_b32 s26, v25, s24
    v_readlane_b32 s27, v3, s24
.Lbx_got:                               /* s25 = lower edge, s26 = upper edge: for | against << 16 */
    v_mov_b32 v7, s14
    v_cmp_gt_f32 vcc, s23, v7
    s_mov_b64 s[28:29], vcc
    v_cmp_le_f32 vcc, 0x42b40000, v13   /* 90 = 18 votes */
    s_cmp_lg_u64 vcc, 0
    s_cselect_b64 s[28:29], s[28:29], 0
    s_and_b32 s20, s25, 0xffff
    s_lshr_b32 s21, s25, 16
    s_and_b32 s22, s26, 0xffff
    s_lshr_b32 s24, s26, 16
    s_cmp_gt_u32 s20, 7
    s_cselect_b64 s[28:29], s[28:29], 0
    s_cmp_gt_u32 s22, 7
    s_cselect_b64 s[28:29], s[28:29], 0
    s_lshl_b32 s3, s20, 2               /* each edge: a fifth of its votes */
    s_cmp_ge_u32 s3, s21
    s_cselect_b64 s[28:29], s[28:29], 0
    s_lshl_b32 s3, s22, 2
    s_cmp_ge_u32 s3, s24
    s_cselect_b64 s[28:29], s[28:29], 0
    s_add_u32 s20, s20, s22             /* both: 2 of 5 */
    s_add_u32 s21, s21, s24
    s_mul_i32 s20, s20, 3
    s_lshl_b32 s21, s21, 1
    s_cmp_ge_u32 s20, s21
    s_cselect_b64 s[28:29], s[28:29], 0
    s_cmp_lg_u64 s[28:29], 0
    s_cselect_b32 s14, s23, s14
    s_cselect_b32 s15, s6, s15
    s_cselect_b32 s16, s27, s16
    v_mov_b32 v29, v30
    v_mov_b32 v30, v31
    v_mov_b32 v25, v26
    v_mov_b32 v26, v27
    s_add_u32 s6, s6, 1
    s_cmp_lt_u32 s6, 4
    s_cbranch_scc1 .Lbx_lines
    s_cmp_eq_u32 s15, 0
    s_cbranch_scc1 .Lbx_next
    s_mov_b32 s7, 2
    v_mov_b32 v24, 0
    s_branch .Lbx_round

.Lbx_fine:                              /* lower edge done: the upper one; both in the same sum */
    s_cmp_eq_u32 s6, 0
    s_mov_b32 s6, s15
    s_cbranch_scc1 .Lbx_edge
    v_and_b32 v7, 0xffff, v24
    v_cvt_f32_u32 v7, v7
    v_lshrrev_b32 v10, 16, v24
    v_cvt_f32_u32 v10, v10
    v_mul_f32 v10, -2.0, v10
    v_fmac_f32_e32 v10, 0x40a00000, v7
    v_mov_b32 v6, v10
    v_max_f32_dpp v6, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s20, v6, 16
    v_readlane_b32 s21, v6, 32
    v_readlane_b32 s22, v6, 48
    v_max_f32 v6, s20, v6
    v_max_f32 v6, s21, v6
    v_max_f32 v6, s22, v6
    v_readfirstlane_b32 s23, v6
    v_cmp_eq_f32_e64 s[28:29], s23, v10
    s_ff1_i32_b64 s24, s[28:29]
    v_readlane_b32 s27, v3, s24
    s_sub_u32 s20, 1917, s27            /* two columns more on each side */
    s_add_u32 s21, s27, 1922
    s_lshl_b32 s21, s21, 12
    s_lshl_b32 s22, s15, 24
    s_or_b32 s17, s17, s20
    s_or_b32 s17, s17, s21
    s_or_b32 s17, s17, s22
/* PROOF. The voting above saw five boxes that were not there in 4700 pictures of the recordings (a tiled road, the lid of a
 * boot). So: along the whole upper and the whole lower edge, 128 columns each, how much nearer is the inside to what the box makes of
 * the outside than to the outside itself, as a part of the difference between those two? A box gives 0.4 to 1 on both edges, the
 * five gave 0.1 at most. Letters do not count. s39 = both edges hold, v26 = their sum */
    s_and_b32 s34, s17, 0xfff
    s_add_u32 s34, s34, 10              /* first column + 8 */
    s_bfe_u32 s35, s17, 0xc000c
    s_sub_u32 s35, s35, s34
    s_sub_u32 s35, s35, 10              /* w - 17 */
    s_mov_b32 s39, 1
    s_mov_b32 s33, 0                    /* edge */
    v_mov_b32 v26, 0
.Lbx_proof:
    s_mul_i32 s2, s15, 96
    s_sub_u32 s2, 1985, s2              /* first row */
    s_cmp_eq_u32 s33, 0
    s_cselect_b32 s2, s2, 1980          /* or last */
    s_cselect_b32 s3, 2, -2             /* further in */
    s_cselect_b32 s4, 4, -4
    s_cselect_b32 s5, -5, 5             /* outside */
    s_add_u32 s4, s2, s4
    s_add_u32 s5, s2, s5
    v_mov_b32 v24, 0
    v_mov_b32 v25, 0
    s_mov_b32 s6, 0
.Lbx_proof_look:
    v_lshl_add_u32 v6, v2, 1, s6        /* 0 .. 127 */
    v_mov_b32 v7, s35
    v_mad_u32_u24 v6, v6, v7, 0
    v_lshrrev_b32 v6, 7, v6
    v_add_nc_u32 v6, s34, v6
    v_mov_b32 v7, s4
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_add_u32 s7, s4, s3
    v_mov_b32 v7, s7
    image_load v[13:15], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v7, s5
    image_load v[16:18], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_sub_u32 s7, s5, s3
    v_mov_b32 v7, s7
    image_load v[19:21], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32 v8, v8, v13
    v_add_f32 v9, v9, v14
    v_add_f32 v10, v10, v15
    v_add_f32 v16, v16, v19
    v_add_f32 v17, v17, v20
    v_add_f32 v18, v18, v21
    v_mul_f32 v8, 0.5, v8               /* inside */
    v_mul_f32 v9, 0.5, v9
    v_mul_f32 v10, 0.5, v10
    v_mul_f32 v16, 0.5, v16             /* outside */
    v_mul_f32 v17, 0.5, v17
    v_mul_f32 v18, 0.5, v18
    v_mov_b32 v19, 0xbfd28295
    v_fmaak_f32 v19, v19, v16, 0x401234ec
    v_fmaak_f32 v19, v19, v16, 0xbdfeb075
    v_fmaak_f32 v19, v19, v16, 0xbc86ad2e
    v_fmaak_f32 v19, v19, v16, 0x3e763348
    v_mov_b32 v20, 0xbfc950db
    v_fmaak_f32 v20, v20, v17, 0x4005c5ac
    v_fmaak_f32 v20, v20, v17, 0x3ca6defc
    v_fmaak_f32 v20, v20, v17, 0xbd022142
    v_fmaak_f32 v20, v20, v17, 0x3e6ad03e
    v_mov_b32 v21, 0xbfdfbc2c
    v_fmaak_f32 v21, v21, v18, 0x4026f1d4
    v_fmaak_f32 v21, v21, v18, 0xbec6c227
    v_fmaak_f32 v21, v21, v18, 0x3c8183f9
    v_fmaak_f32 v21, v21, v18, 0x3e85f1bf
    v_sub_f32 v13, v16, v19             /* what the box would change */
    v_sub_f32 v14, v17, v20
    v_sub_f32 v15, v18, v21
    v_add_f32_e64 v13, |v13|, |v14|
    v_add_f32_e64 v13, v13, |v15|
    v_sub_f32 v19, v8, v19              /* what the inside lacks of the box */
    v_sub_f32 v20, v9, v20
    v_sub_f32 v21, v10, v21
    v_add_f32_e64 v19, |v19|, |v20|
    v_add_f32_e64 v19, v19, |v21|
    v_sub_f32 v8, v8, v16               /* and of the outside */
    v_sub_f32 v9, v9, v17
    v_sub_f32 v10, v10, v18
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_sub_f32 v8, v8, v19
    v_cmp_gt_f32 vcc, 0x3e800000, v19   /* 0.25: further off it is a letter */
    v_cndmask_b32 v8, 0, v8, vcc
    v_cndmask_b32 v13, 0, v13, vcc
    v_add_f32 v24, v24, v8
    v_add_f32 v25, v25, v13
    s_add_u32 s6, s6, 1
    s_cmp_lt_u32 s6, 2
    s_cbranch_scc1 .Lbx_proof_look
    v_add_f32_dpp v24, v24, v24 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v24, v24, v24 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v24, v24, v24 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v24, v24, v24 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s20, v24, 16
    v_readlane_b32 s21, v24, 32
    v_readlane_b32 s22, v24, 48
    v_add_f32 v24, s20, v24
    v_add_f32 v24, s21, v24
    v_add_f32 v24, s22, v24
    v_add_f32_dpp v25, v25, v25 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s20, v25, 16
    v_readlane_b32 s21, v25, 32
    v_readlane_b32 s22, v25, 48
    v_add_f32 v25, s20, v25
    v_add_f32 v25, s21, v25
    v_add_f32 v25, s22, v25
    v_max_f32 v25, 1.0, v25             /* with nothing to see there is no proof */
    v_rcp_f32 v13, v25
    v_mul_f32 v24, v24, v13
    v_add_f32 v26, v26, v24
    v_cmp_le_f32_e64 s[22:23], 0x3e4ccccd, v24 /* each edge 0.2, both together 0.6 */
    s_and_b32 s39, s39, s22
    s_add_u32 s33, s33, 1
    s_cmp_lt_u32 s33, 2
    s_cbranch_scc1 .Lbx_proof
    v_cmp_le_f32_e64 s[22:23], 0x3f19999a, v26
    s_and_b32 s39, s39, s22
    s_cselect_b32 s17, s17, 0x80000000  /* else: looked, no box */
.Lbx_next:
    s_mov_b32 s20, s17                  /* swap the answers and the images, once more */
    s_mov_b32 s17, s18
    s_mov_b32 s18, s20
    s_mov_b64 s[72:73], s[80:81]
    s_mov_b64 s[74:75], s[82:83]
    s_mov_b64 s[76:77], s[84:85]
    s_mov_b64 s[78:79], s[86:87]
    s_add_u32 s12, s12, 1
    s_cmp_lt_u32 s12, 2
    s_cbranch_scc1 .Lbx_image
    s_cmp_eq_u32 s103, 1                /* a fill */
    s_cbranch_scc1 .LF_bx_end
.Lbx_end:
    v_mov_b32 v4, s36
    v_mov_b32 v5, s37
    v_mov_b32 v12, s38
    v_lshl_add_u32 v2, v1, 3, v0        /* lane 0..63 again */
    s_load_dwordx8 s[72:79], s[0:1], 0x00 glc dlc /* that look left the T# of N-1 there */
    s_load_dwordx8 s[80:87], s[0:1], 0x20 glc dlc
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s92, s94               /* s28, s29: N, N-1 come from this second look */
    s_cselect_b32 s28, 1, 0
    s_cmp_eq_u32 s96, s94
    s_cselect_b32 s29, 1, 0
    s_cmp_eq_u32 s92, s94                /* N: only where the first finder saw nothing */
    s_cselect_b32 s20, s17, 0
    s_bfe_u32 s21, s20, 0x30018         /* lines */
    s_cbranch_scc0 .Lr_seg_92
    s_mul_i32 s22, s21, 96
    s_sub_u32 s23, 1985, s22            /* first row: 1889, 1793, 1697 */
    s_lshl_b32 s23, s23, 16
    s_and_b32 s24, s20, 0xfff           /* both columns are given two pixels outside */
    s_add_u32 s24, s24, 2
    s_or_b32 s92, s23, s24
    s_bfe_u32 s25, s20, 0xc000c
    s_sub_u32 s25, s25, s24
    s_sub_u32 s25, s25, 2               /* w - 1 */
    s_sub_u32 s22, s22, 5               /* h - 1 */
    s_lshl_b32 s22, s22, 16
    s_or_b32 s93, s22, s25
.Lr_seg_92:
    s_cmp_eq_u32 s96, s94                /* N-1: only where the first finder saw nothing */
    s_cselect_b32 s20, s18, 0
    s_bfe_u32 s21, s20, 0x30018         /* lines */
    s_cbranch_scc0 .Lr_seg_96
    s_mul_i32 s22, s21, 96
    s_sub_u32 s23, 1985, s22            /* first row: 1889, 1793, 1697 */
    s_lshl_b32 s23, s23, 16
    s_and_b32 s24, s20, 0xfff           /* both columns are given two pixels outside */
    s_add_u32 s24, s24, 2
    s_or_b32 s96, s23, s24
    s_bfe_u32 s25, s20, 0xc000c
    s_sub_u32 s25, s25, s24
    s_sub_u32 s25, s25, 2               /* w - 1 */
    s_sub_u32 s22, s22, 5               /* h - 1 */
    s_lshl_b32 s22, s22, 16
    s_or_b32 s97, s22, s25
.Lr_seg_96:
    /* Its rows are right, its width not always: once it was 190 px too wide on each side, and that would lay the colour of the
     * box over the road there. The same rows in both pictures is nearly always the same line: the narrower one holds then */
    s_cmp_eq_u32 s92, s94
    s_cbranch_scc1 .Lr_seg_no
    s_cmp_eq_u32 s96, s94
    s_cbranch_scc1 .Lr_seg_no
    s_lshr_b32 s20, s92, 16
    s_lshr_b32 s21, s96, 16
    s_sub_u32 s20, s20, s21
    s_add_u32 s20, s20, 48              /* the same number of lines */
    s_cmpk_gt_u32 s20, 96
    s_cbranch_scc1 .Lr_seg_no
    s_and_b32 s21, s93, 0xffff
    s_and_b32 s22, s97, 0xffff
    s_xor_b32 s23, s28, s29             /* one of them comes from the first look, which measures to the pixel: when they are */
    s_sub_u32 s24, s21, s22             /* less than 128 apart it is the same line, and the other one takes its columns */
    s_add_u32 s24, s24, 128
    s_cmpk_lt_u32 s24, 257
    s_cselect_b32 s23, s23, 0
    s_cmp_eq_u32 s23, 0
    s_cbranch_scc1 .Lr_seg_narrow
    s_cmp_lg_u32 s28, 0
    s_cselect_b32 s92, s96, s92
    s_cselect_b32 s93, s97, s93
    s_cselect_b32 s96, s96, s92
    s_cselect_b32 s97, s97, s93
    s_branch .Lr_seg_no
.Lr_seg_narrow:
    s_cmp_gt_u32 s21, s22
    s_cselect_b32 s23, s28, 0
    s_cmp_lg_u32 s23, 0
    s_cselect_b32 s92, s96, s92
    s_cselect_b32 s93, s97, s93
    s_cmp_gt_u32 s22, s21
    s_cselect_b32 s23, s29, 0
    s_cmp_lg_u32 s23, 0
    s_cselect_b32 s96, s92, s96
    s_cselect_b32 s97, s93, s97
.Lr_seg_no:
    s_and_b32 s44, s92, s96
    s_cmp_eq_u32 s44, s94
    s_cbranch_scc1 .Lr_hud
    /* Only one of the two: a line that comes or goes, or one that was missed. fg_blend2.s must not take anything from there in
     * the other picture then: bit 31 says so */
    s_cmp_eq_u32 s92, s94
    s_cselect_b32 s92, s96, s92
    s_cselect_b32 s93, s97, s93
    s_cselect_b32 s44, 0x80000000, 0
    s_or_b32 s92, s92, s44
    s_cmp_eq_u32 s96, s94
    s_cselect_b32 s96, s92, s96
    s_cselect_b32 s97, s93, s97
    s_cselect_b32 s44, 0x80000000, 0
    s_or_b32 s96, s96, s44
    v_or_b32 v5, 1, v5
    v_and_b32 v12, 0x7fffffff, v12      /* the box and the letters looked like light that stands still. Without the sign
                                         * fg_blend2.s judges each place by itself */
    v_mov_b32 v13, 0
    v_mov_b32 v6, s92
    v_mov_b32 v7, s93
    v_mov_b32 v8, s96
    v_mov_b32 v9, s97
    s_mov_b64 exec, 1
    global_store_dword v13, v6, s[0:1] offset:0xa8
    global_store_dword v13, v7, s[0:1] offset:0xac
    global_store_dword v13, v8, s[0:1] offset:0xb0
    global_store_dword v13, v9, s[0:1] offset:0xb4
    s_waitcnt_vscnt null, 0
    s_mov_b64 exec, -1

/* ----------------------------------------------------------------------------------------------------------------------
 * WHAT IS DRAWN AT THE BOTTOM LEFT: the map, the turn sign, the name of the car (the small
 * circles are not worth a frozen strip). Their places are known, not
 * whether they are there. The vector tells: 64 probes along the border of each and 64 inside. A probe says "drawn" when
 * standing still explains it better than the vector does, "world" when it is the other way round. Six that say drawn are
 * enough if they are not less than a third of the others: the road is explained by its vector. When nothing moves nobody
 * says anything, and nothing has to be protected. Into the table at 0x98: y0 << 16 | 56 and h - 1 << 16 | 619, where
 * the CPU had put the corner of the old fixed box. s94 = first row so far, s95 = the row after the last one */
.Lr_hud:
    s_mov_b64 s[4:5], s[72:73]
    s_mov_b64 s[6:7], s[74:75]
    s_mov_b64 s[8:9], s[76:77]
    s_mov_b64 s[10:11], s[78:79]
    s_load_dwordx8 s[40:47], s[0:1], 0x60 glc dlc
    s_movk_i32 s94, 1620
    s_movk_i32 s95, 1620
    v_rcp_f32 v23, s70
    v_rcp_f32 v24, s71
    s_mov_b32 s88, 0
.Lr_z0:                                 /* the map */
    s_movk_i32 s60, 66
    s_movk_i32 s61, 600
    s_movk_i32 s62, 1770
    s_movk_i32 s63, 332
    s_movk_i32 s64, 1760
    s_movk_i32 s65, 2112
    s_branch .Lr_zone
.Lr_z1:                                 /* the turn sign */
    s_movk_i32 s60, 66
    s_movk_i32 s61, 600
    s_movk_i32 s62, 1632
    s_movk_i32 s63, 116
    s_movk_i32 s64, 1624
    s_movk_i32 s65, 1756
    s_branch .Lr_zone
.Lr_z2:                                 /* name of the car */
    s_movk_i32 s60, 66
    s_movk_i32 s61, 600
    s_movk_i32 s62, 1528
    s_movk_i32 s63, 94
    s_movk_i32 s64, 1520
    s_movk_i32 s65, 1756
    s_branch .Lr_zone
.Lr_zone:
    s_mov_b32 s66, 0                    /* drawn */
    s_mov_b32 s67, 0                    /* world */
    s_mov_b32 s68, 0
.Lr_zone_look:
    /* v6, v7 = 0 .. 1 in the piece. First along the border: 16 to a side; then a grid */
    v_and_b32 v6, 15, v2
    v_cvt_f32_u32 v6, v6
    v_add_f32 v6, 0.5, v6
    v_mul_f32 v6, 0x3d800000, v6        /* 1/16 */
    v_lshrrev_b32 v7, 4, v2             /* 0 top 1 bottom 2 left 3 right */
    v_and_b32 v8, 1, v7
    v_cvt_f32_u32 v8, v8
    v_cmp_gt_u32 vcc, 2, v7
    v_cndmask_b32 v7, v6, v8, vcc
    v_cndmask_b32 v6, v8, v6, vcc
    v_and_b32 v8, 7, v2
    v_lshrrev_b32 v9, 3, v2
    v_cvt_f32_u32 v8, v8
    v_cvt_f32_u32 v9, v9
    v_fmac_f32_e32 v8, 0x3d800000, v9    /* slanted */
    v_add_f32 v8, 0x3e800000, v8
    v_add_f32 v9, 0.5, v9
    v_mul_f32 v8, 0x3e000000, v8
    v_mul_f32 v9, 0x3e000000, v9
    s_cmp_eq_u32 s68, 0
    s_cselect_b64 vcc, exec, 0
    v_cndmask_b32 v6, v8, v6, vcc
    v_cndmask_b32 v7, v9, v7, vcc
    v_cvt_f32_u32 v8, s61
    v_cvt_f32_u32 v9, s63
    v_cvt_f32_u32 v10, s60
    v_cvt_f32_u32 v11, s62
    v_fma_f32 v6, v6, v8, v10
    v_fma_f32 v7, v7, v9, v11
    v_cvt_u32_f32 v8, v6
    v_cvt_u32_f32 v9, v7
    v_mul_f32 v10, v6, v23
    v_mul_f32 v11, v7, v24
    v_cvt_u32_f32 v10, v10
    v_cvt_u32_f32 v11, v11
    s_waitcnt lgkmcnt(0)
    image_load v[10:11], v[10:11], s[40:47] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v[13:15], v[8:9], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:18], v[8:9], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v19, |v10|, |v11|
    v_cmp_gt_f32_e64 s[2:3], 0x459c4000, v19 /* a vector */
    v_fma_f32 v10, s70, v10, v6
    v_fma_f32 v11, s71, v11, v7
    v_cvt_flr_i32_f32 v10, v10
    v_cvt_flr_i32_f32 v11, v11
    v_cmp_gt_u32 vcc, s56, v10
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_gt_u32 vcc, s57, v11
    s_and_b64 s[2:3], s[2:3], vcc       /* that stays on the screen */
    v_subrev_nc_u32 v22, s94, v11       /* and does not come out of what was found below (rows s94 .. s95): */
    s_sub_u32 s69, s95, s94             /* the map would vouch for a turn sign that is not there */
    v_cmp_le_u32 vcc, s69, v22
    v_cmp_lt_u32_e64 s[90:91], 675, v10
    s_or_b64 vcc, vcc, s[90:91]
    s_and_b64 s[2:3], s[2:3], vcc
    image_load v[19:21], v[10:11], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_sub_f32 v16, v16, v13
    v_sub_f32 v17, v17, v14
    v_sub_f32 v18, v18, v15
    v_add_f32_e64 v16, |v16|, |v17|
    v_add_f32_e64 v16, v16, |v18|       /* standing still */
    s_waitcnt vmcnt(0)
    v_sub_f32 v19, v19, v13
    v_sub_f32 v20, v20, v14
    v_sub_f32 v21, v21, v15
    v_add_f32_e64 v19, |v19|, |v20|
    v_add_f32_e64 v19, v19, |v21|       /* with its vector */
    v_sub_f32 v16, v16, v19
    v_cmp_gt_f32 vcc, 0xbd75c28f, v16   /* -0.06 */
    s_and_b64 vcc, vcc, s[2:3]
    s_bcnt1_i32_b64 s69, vcc
    s_add_u32 s66, s66, s69
    v_cmp_lt_f32 vcc, 0x3d75c28f, v16
    s_and_b64 vcc, vcc, s[2:3]
    s_bcnt1_i32_b64 s69, vcc
    s_add_u32 s67, s67, s69
    s_add_u32 s68, s68, 1
    s_cmp_lt_u32 s68, 2
    s_cbranch_scc1 .Lr_zone_look
    s_mul_i32 s69, s66, 3
    s_cmp_lt_u32 s66, 6
    s_cbranch_scc1 .Lr_zone_no
    s_cmp_lt_u32 s69, s67
    s_cbranch_scc1 .Lr_zone_no
    s_cmpk_gt_u32 s95, 1620
    s_cselect_b32 s94, s94, 9999
    s_min_u32 s94, s94, s64
    s_max_u32 s95, s95, s65
.Lr_zone_no:
    s_add_u32 s88, s88, 1
    s_cmp_eq_u32 s88, 1
    s_cbranch_scc1 .Lr_z1
    s_cmp_eq_u32 s88, 2
    s_cbranch_scc1 .Lr_z2
    s_sub_u32 s95, s95, s94             /* y0 << 16 | x0, h - 1 << 16 | w - 1; without anything far off the screen */
    s_cmp_eq_u32 s95, 0
    s_cselect_b64 s[60:61], exec, 0
    s_lshl_b32 s94, s94, 16
    s_add_u32 s94, s94, 56
    s_lshl_b32 s95, s95, 16
    s_add_u32 s95, s95, 0xffff026b      /* - 1, 620 - 1 */
    s_cmp_lg_u64 s[60:61], 0
    s_cselect_b32 s94, 0x70007000, s94
    s_cselect_b32 s95, 1, s95
    v_readfirstlane_b32 s98, v12
    s_cmp_eq_u32 s98, 4.0               /* the old way: x < the first, y > the second, and 0, 0 when nothing is drawn */
    s_cbranch_scc0 .Lr_hud_store
    s_lshr_b32 s95, s94, 16
    s_cmp_eq_u32 s94, 0x70007000
    s_cselect_b32 s94, 0, 676
.Lr_hud_store:
    v_mov_b32 v13, 0
    v_mov_b32 v6, s94
    v_mov_b32 v7, s95
    s_mov_b64 exec, 1
    global_store_dword v13, v6, s[0:1] offset:0x98
    global_store_dword v13, v7, s[0:1] offset:0x9c
    s_waitcnt_vscnt null, 0
    s_mov_b64 exec, -1
/* ----------------------------------------------------------------------------------------------------------------------
 * THE RETICLE AND THE CUT, for every size of the output. v4, v5, v12 = what goes to 0xc0, 0xc8 and 0x94: kept.
 * The reticle. The CPU has the corner of a square of 48x48 in the middle at 0xb8, 0xbc. It is there only if 8 of 576 points in it stand out from
 * what is 12 pixels to both sides, did not change, and the vector explains them worse than standing still. Written to 0xb8,
 * 0xbc: the box around those points, y0 << 16 | x0 and h - 1 << 16 | w - 1; 0x70007000 twice = nothing, which the old way
 * understands as well. When it is there and 0x94 is 4 the numbers of the CPU stay */
.Lr_end:
    s_mov_b32 s54, 0
.Lr_ret_ask:                            /* a fill comes here too, with s54 = 1, and goes back to .LF_mp_got */
    s_load_dwordx8 s[4:11], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0x20 glc dlc
    s_load_dwordx8 s[20:27], s[0:1], 0x60 glc dlc
    s_load_dwordx2 s[30:31], s[0:1], 0x80 glc dlc
    s_load_dwordx2 s[28:29], s[0:1], 0xb8 glc dlc
    v_mbcnt_lo_u32_b32 v2, -1, 0
    v_mbcnt_hi_u32_b32 v2, -1, v2       /* lane 0..63 */
    s_waitcnt lgkmcnt(0)
    v_cvt_f32_u32 v30, s56
    v_cvt_f32_u32 v31, s57
    v_cvt_f32_u32 v6, s30
    v_cvt_f32_u32 v7, s31
    v_rcp_f32 v8, v6
    v_rcp_f32 v9, v7
    v_mul_f32 v26, v30, v8              /* output pixels per vector texel */
    v_mul_f32 v27, v31, v9
    v_rcp_f32 v28, v26                  /* and back */
    v_rcp_f32 v29, v27
    s_mov_b32 s32, 0
    s_mov_b32 s33, 0                    /* points */
    s_mov_b32 s34, 0x70007000           /* the least x and y */
    s_mov_b32 s35, 0                    /* the greatest */
    s_mov_b32 s39, 0
    s_mov_b32 s45, 0                    /* points of a bright line, whether it stands still or not */
    s_mov_b32 s55, 0                    /*   that do, with the same opposite them on the other side of the middle */
.Lr_ret:
    v_add_nc_u32 v6, s32, v2            /* 0 .. 575 */
    v_mul_u32_u24 v7, 2731, v6          /* / 24 */
    v_lshrrev_b32 v7, 16, v7
    v_mul_u32_u24 v8, 24, v7
    v_sub_nc_u32 v6, v6, v8
    v_lshl_add_u32 v0, v6, 1, s28
    v_lshl_add_u32 v1, v7, 1, s29
    v_add_nc_u32 v6, 12, v0
    v_mov_b32 v7, v1
    v_add_nc_u32 v8, -12, v0
    v_mov_b32 v9, v1
    image_load v[13:15], v[0:1], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:18], v[0:1], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[19:21], v[6:7], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[22:24], v[8:9], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cvt_f32_u32 v6, v0
    v_cvt_f32_u32 v7, v1
    v_fma_f32 v8, v6, v28, 0.5
    v_fma_f32 v9, v7, v29, 0.5
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v[10:11], v[8:9], s[20:27] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v8, |v10|, |v11|
    v_cmp_gt_f32 vcc, 0x459c4000, v8    /* no vector: that of the sky */
    v_cndmask_b32 v10, v4, v10, vcc
    v_cndmask_b32 v11, v5, v11, vcc
    v_add_f32_e64 v8, |v10|, |v11|
    v_cmp_lt_f32_e64 s[2:3], 1.0, v8
    v_fmac_f32_e32 v6, v26, v10
    v_fmac_f32_e32 v7, v27, v11
    v_cvt_rpi_i32_f32 v6, v6
    v_cvt_rpi_i32_f32 v7, v7
    v_cmp_gt_u32 vcc, s56, v6
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_gt_u32 vcc, s57, v7
    s_and_b64 s[2:3], s[2:3], vcc
    v_max_f32 v6, v20, v23              /* green, 12 pixels to both sides */
    v_sub_f32 v6, v14, v6
    v_cmp_lt_f32 vcc, 0x3dcccccd, v6    /* 0.1 brighter than both */
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s45, s45, s40
    v_sub_nc_u32 v8, 3839, v0
    v_sub_nc_u32 v9, 2159, v1
    image_load v9, v[8:9], s[4:11] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_sub_f32 v6, v17, v14
    v_cmp_gt_f32_e64 s[46:47], 0x3cb43958, |v6| /* 0.022 */
    s_and_b64 s[46:47], s[46:47], vcc
    s_waitcnt vmcnt(0)
    v_sub_f32 v6, v9, v14
    v_cmp_gt_f32_e64 vcc, 0x3dcccccd, |v6|
    s_and_b64 vcc, vcc, s[46:47]
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s55, s55, s40
    v_sub_f32 v19, v19, v13
    v_sub_f32 v20, v20, v14
    v_sub_f32 v21, v21, v15
    v_add_f32_e64 v19, |v19|, |v20|
    v_add_f32_e64 v19, v19, |v21|
    v_sub_f32 v22, v22, v13
    v_sub_f32 v23, v23, v14
    v_sub_f32 v24, v24, v15
    v_add_f32_e64 v22, |v22|, |v23|
    v_add_f32_e64 v22, v22, |v24|
    v_min_f32 v19, v19, v22
    v_cmp_lt_f32 vcc, 0x3dcccccd, v19   /* 0.1 */
    s_and_b64 s[2:3], s[2:3], vcc
    v_sub_f32 v16, v16, v13
    v_sub_f32 v17, v17, v14
    v_sub_f32 v18, v18, v15
    v_add_f32_e64 v16, |v16|, |v17|
    v_add_f32_e64 v16, v16, |v18|
    v_cmp_gt_f32 vcc, 0x3cf5c28f, v16   /* 0.03 */
    s_and_b64 s[2:3], s[2:3], vcc
    s_cbranch_scc0 .Lr_ret_next
    v_cvt_f32_u32 v6, v0
    v_fmac_f32_e32 v6, v26, v10
    v_cvt_rpi_i32_f32 v6, v6
    image_load v[22:24], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v22, v22, v13
    v_sub_f32 v23, v23, v14
    v_sub_f32 v24, v24, v15
    v_add_f32_e64 v22, |v22|, |v23|
    v_add_f32_e64 v22, v22, |v24|
    v_sub_f32 v22, v22, v16
    v_cmp_lt_f32 vcc, 0x3d75c28f, v22   /* 0.06 */
    s_and_b64 s[2:3], s[2:3], vcc
    s_cbranch_scc0 .Lr_ret_next
    s_bcnt1_i32_b64 s40, s[2:3]
    s_add_u32 s33, s33, s40
.Lr_ret_box:                            /* its lanes one by one: they are few */
    s_ff1_i32_b64 s40, s[2:3]
    v_cmp_ne_u32_e64 s[46:47], s40, v2
    s_and_b64 s[2:3], s[2:3], s[46:47]
    v_readlane_b32 s41, v0, s40
    v_readlane_b32 s42, v1, s40
    s_and_b32 s43, s34, 0xffff
    s_min_u32 s43, s43, s41
    s_lshr_b32 s44, s34, 16
    s_min_u32 s44, s44, s42
    s_lshl_b32 s44, s44, 16
    s_or_b32 s34, s43, s44
    s_max_u32 s35, s35, s41
    s_max_u32 s39, s39, s42
    s_cmp_lg_u64 s[2:3], 0
    s_cbranch_scc1 .Lr_ret_box
.Lr_ret_next:
    s_add_u32 s32, s32, 64
    s_cmpk_lt_u32 s32, 576
    s_cbranch_scc1 .Lr_ret
    /* It is in the middle, to 5 pixels, and what is wider than 28 has 24 points or more: else they are stray ones */
    s_and_b32 s40, s34, 0xffff
    s_sub_u32 s41, s35, s40
    s_cmp_gt_u32 s41, 28
    s_cselect_b32 s42, 23, 7
    s_add_u32 s40, s40, s35
    s_lshl_b32 s41, s28, 1
    s_sub_u32 s40, s40, s41
    s_sub_u32 s40, s40, 36              /* 46 = right in the middle */
    s_lshr_b32 s43, s34, 16
    s_add_u32 s43, s43, s39
    s_lshl_b32 s41, s29, 1
    s_sub_u32 s43, s43, s41
    s_sub_u32 s43, s43, 36
    s_max_u32 s40, s40, s43
    s_cmp_gt_u32 s40, 20
    s_cselect_b32 s33, 0, s33
    /* Over somebody who stands on the screen as well nothing tells the two apart by the motion. But a reticle is the same on both sides
     * of the middle, and hardly anything else is: 12 points of a bright line that stand still and have their like, four in five of all */
    s_mul_i32 s40, s55, 5
    s_lshl_b32 s41, s45, 2
    s_cmp_lt_u32 s40, s41
    s_cselect_b32 s55, 0, s55
    s_cmp_gt_u32 s33, s42
    s_cselect_b32 s55, 0, s55
    s_cmp_gt_u32 s55, 11
    s_cbranch_scc0 .Lr_ret_same
    s_movk_i32 s33, 0x7ffe
    s_lshl_b32 s34, s29, 16
    s_or_b32 s34, s34, s28
    s_add_u32 s35, s28, 46
    s_add_u32 s39, s29, 46
.Lr_ret_same:
    /* A shot makes the reticle jump and grow, and then nothing in it stands still: for one picture it was found, for the next not, and it
     * was torn 30 times a second. So what was found stays for a while: 24 pictures as long as a bright line is there at all, 4 without
     * one. Three words at FG_SH_KEEP_OFF
     * (scratch + 0x2800, 0x300 behind table 1) keep it from pass to pass: the place, the size, 0x52e70000 + the age. Not at 0x200: there
     * the processor puts the packet for the other queue (FG_LANE_PROBE_CB), and the GPU must never read anything else in it */
    s_or_b32 s2, s0, 0x2000
    s_mov_b32 s3, s1
    s_load_dwordx2 s[40:41], s[2:3], 0x300 glc dlc
    s_load_dword s43, s[2:3], 0x308 glc dlc
    s_mov_b32 s44, 0x52e70000
    s_waitcnt lgkmcnt(0)
    s_cmp_gt_u32 s33, s42
    s_cbranch_scc1 .Lr_ret_sure
    s_sub_u32 s43, s43, s44             /* the age; what somebody else left there is a very big one */
    s_cmp_gt_u32 s45, 29
    s_cselect_b32 s45, 1, 6
    s_min_u32 s43, s43, 0xffff
    s_add_u32 s43, s43, s45
    s_cmp_gt_u32 s43, 24
    s_cbranch_scc1 .Lr_ret_known        /* too old: none */
    s_movk_i32 s33, 0x7fff
    s_cmp_eq_u32 s54, 1                 /* a fill only asks */
    s_cbranch_scc1 .LF_mp_got
    s_add_u32 s43, s43, s44
    s_sub_u32 s34, s40, 0x00140014      /* 20 more to every side: it is on its way */
    s_add_u32 s35, s41, 0x00280028
    s_branch .Lr_ret_keep
.Lr_ret_sure:
    s_cmp_eq_u32 s54, 1
    s_cbranch_scc1 .LF_mp_got
    s_lshl_b32 s43, s39, 16             /* as below */
    s_or_b32 s43, s43, s35
    s_sub_u32 s41, s43, s34
    s_add_u32 s41, s41, 0x00080008
    s_sub_u32 s40, s34, 0x00040004
    s_mov_b32 s43, s44
.Lr_ret_keep:
    v_mov_b32 v6, 0
    v_mov_b32 v7, s40
    v_mov_b32 v8, s41
    v_mov_b32 v9, s43
    s_mov_b64 exec, 1
    global_store_dword v6, v7, s[2:3] offset:0x300
    global_store_dword v6, v8, s[2:3] offset:0x304
    global_store_dword v6, v9, s[2:3] offset:0x308
    s_waitcnt_vscnt null, 0             /* gfx10: a write still on its way runs with the lanes switched on below */
    s_mov_b64 exec, -1
    s_cmpk_eq_u32 s33, 0x7fff
    s_cbranch_scc1 .Lr_ret_held
.Lr_ret_known:
    s_cmp_eq_u32 s54, 1
    s_cbranch_scc1 .LF_mp_got
    s_lshl_b32 s39, s39, 16
    s_or_b32 s35, s35, s39
    s_sub_u32 s35, s35, s34             /* the points are two apart, and its edge is soft: 4 more on each side */
    s_add_u32 s35, s35, 0x00080008
    s_sub_u32 s34, s34, 0x00040004
.Lr_ret_held:
    v_readfirstlane_b32 s36, v12
    s_cmp_eq_u32 s36, 4.0
    s_cselect_b32 s34, s28, s34
    s_cselect_b32 s35, s29, s35
    s_cmp_gt_u32 s33, s42
    s_cselect_b32 s34, s34, 0x70007000
    s_cselect_b32 s35, s35, 0x70007000

    /* The cut. 256 places over the whole picture: what N shows there against N-1, both where its vector says and at the same place.
     * Two fifths differ, and one of the two is black in nine of ten or they have nothing in common (a flash changes everything, but
     * bright stays brighter than dark): then nothing goes on from one to the other. In 51 pairs of a recording at most 11 of 256
     * differed and the correlation was 0.96 or more; 51 pairs of different scenes: 97 or more, 0.65 or less.
     * The whole frame stands still, by way of the box at 0x98, and shows N: no pieces, no ghosts.
     * And a tint of the whole picture that comes or goes at once (a hit, perhaps the Focus mode): a quarter of the places change their colour, not
     * just their light, and seven of eight to the same side. Between two such pictures the big shader picks N or N-1 pixel by pixel, which
     * looked like camouflage. Tried on a grid like this one over 13 short recordings (17775 pairs of pictures two apart, half of them
     * generated ones): it spoke at four moments, three tints and the return from the phone. The numbers were chosen on those same recordings.
     * v16 .. v20 = sums of a, b, aa, bb, ab (green)   s33 = differ, s37 = N black, s38 = N-1 black
     * s43 = another colour, s44, s45 = of those red over green, blue over green */
    v_mov_b32 v16, 0
    v_mov_b32 v17, 0
    v_mov_b32 v18, 0
    v_mov_b32 v19, 0
    v_mov_b32 v20, 0
    s_mov_b32 s32, 0
    s_mov_b32 s33, 0
    s_mov_b32 s37, 0
    s_mov_b32 s38, 0
    s_mov_b32 s43, 0
    s_mov_b32 s44, 0
    s_mov_b32 s45, 0
.Lr_cut:
    v_and_b32 v6, 7, v2
    v_lshrrev_b32 v7, 3, v2
    v_lshlrev_b32 v6, 1, v6
    v_lshlrev_b32 v7, 1, v7
    s_and_b32 s40, s32, 1
    s_lshr_b32 s41, s32, 1
    v_add_nc_u32 v6, s40, v6            /* 16 x 16 */
    v_add_nc_u32 v7, s41, v7
    v_cvt_f32_u32 v6, v6
    v_cvt_f32_u32 v7, v7
    v_mul_f32 v7, 0x3d800000, v7
    v_mul_f32 v6, 0x3d700000, v6
    v_fmac_f32_e32 v6, 0x3d4ccccd, v7    /* a little slanted */
    v_add_f32 v6, 0x3c23d70a, v6
    v_add_f32 v7, 0x3d000000, v7
    v_mul_f32 v6, v6, v30
    v_mul_f32 v7, v7, v31
    v_mul_f32 v8, v6, v28
    v_mul_f32 v9, v7, v29
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v[10:11], v[8:9], s[20:27] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_cvt_u32_f32 v0, v6
    v_cvt_u32_f32 v1, v7
    image_load v[13:15], v[0:1], s[4:11] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[21:23], v[0:1], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fmac_f32_e32 v6, v26, v10
    v_fmac_f32_e32 v7, v27, v11
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    v_cmp_gt_u32 vcc, s56, v6           /* outside, or no vector: the same place */
    v_cmp_gt_u32_e64 s[2:3], s57, v7
    s_and_b64 vcc, vcc, s[2:3]
    v_cndmask_b32 v6, v0, v6, vcc
    v_cndmask_b32 v7, v1, v7, vcc
    image_load v[8:10], v[6:7], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_max3_f32 v24, v13, v14, v15
    v_cmp_gt_f32 vcc, 0x3da3d70a, v24   /* 0.08: 0.04 nits. Black is 0.063 in the recordings */
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s37, s37, s40
    v_max3_f32 v24, v21, v22, v23
    v_cmp_gt_f32 vcc, 0x3da3d70a, v24
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s38, s38, s40
    v_sub_f32 v21, v21, v13
    v_sub_f32 v22, v22, v14
    v_sub_f32 v23, v23, v15
    v_sub_f32 v24, v21, v22
    v_sub_f32 v25, v23, v22
    v_add_f32_e64 v11, |v24|, |v25|
    v_cmp_lt_f32_e64 s[2:3], 0x3d23d70a, v11 /* 0.04 */
    s_bcnt1_i32_b64 s40, s[2:3]
    s_add_u32 s43, s43, s40
    v_cmp_lt_f32 vcc, 0, v24
    s_and_b64 vcc, vcc, s[2:3]
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s44, s44, s40
    v_cmp_lt_f32 vcc, 0, v25
    s_and_b64 vcc, vcc, s[2:3]
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s45, s45, s40
    v_add_f32_e64 v21, |v21|, |v22|
    v_add_f32_e64 v21, v21, |v23|
    s_waitcnt vmcnt(0)
    v_add_f32 v16, v16, v14
    v_add_f32 v17, v17, v9
    v_fmac_f32 v18, v14, v14
    v_fmac_f32 v19, v9, v9
    v_fmac_f32 v20, v14, v9
    v_sub_f32 v8, v8, v13
    v_sub_f32 v9, v9, v14
    v_sub_f32 v10, v10, v15
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_min_f32 v8, v8, v21
    v_cmp_lt_f32 vcc, 0x3e19999a, v8    /* 0.15 */
    s_bcnt1_i32_b64 s40, vcc
    s_add_u32 s33, s33, s40
    s_add_u32 s32, s32, 1
    s_cmp_lt_u32 s32, 4
    s_cbranch_scc1 .Lr_cut
    s_sub_u32 s40, s43, s44
    s_max_u32 s44, s44, s40
    s_sub_u32 s40, s43, s45
    s_max_u32 s45, s45, s40
    s_max_u32 s44, s44, s45             /* the greatest of the four sides */
    s_lshl_b32 s44, s44, 3
    s_mul_i32 s45, s43, 7
    s_cmp_ge_u32 s44, s45
    s_cselect_b32 s43, s43, 0
    s_cmp_gt_u32 s43, 64
    s_cbranch_scc1 .Lr_cut_yes
    s_cmpk_lt_u32 s33, 102               /* two fifths */
    s_cbranch_scc1 .Lr_cut_no
    s_max_u32 s40, s37, s38
    s_cmpk_gt_u32 s40, 229
    s_cbranch_scc1 .Lr_cut_yes
    v_add_f32_dpp v16, v16, v16 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v16, v16, v16 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v16, v16, v16 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v16, v16, v16 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v16, 16
    v_readlane_b32 s41, v16, 32
    v_readlane_b32 s42, v16, 48
    v_add_f32 v16, s40, v16
    v_add_f32 v16, s41, v16
    v_add_f32 v16, s42, v16
    v_add_f32_dpp v17, v17, v17 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v17, v17, v17 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v17, v17, v17 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v17, v17, v17 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v17, 16
    v_readlane_b32 s41, v17, 32
    v_readlane_b32 s42, v17, 48
    v_add_f32 v17, s40, v17
    v_add_f32 v17, s41, v17
    v_add_f32 v17, s42, v17
    v_add_f32_dpp v18, v18, v18 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v18, 16
    v_readlane_b32 s41, v18, 32
    v_readlane_b32 s42, v18, 48
    v_add_f32 v18, s40, v18
    v_add_f32 v18, s41, v18
    v_add_f32 v18, s42, v18
    v_add_f32_dpp v19, v19, v19 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v19, 16
    v_readlane_b32 s41, v19, 32
    v_readlane_b32 s42, v19, 48
    v_add_f32 v19, s40, v19
    v_add_f32 v19, s41, v19
    v_add_f32 v19, s42, v19
    v_add_f32_dpp v20, v20, v20 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v20, 16
    v_readlane_b32 s41, v20, 32
    v_readlane_b32 s42, v20, 48
    v_add_f32 v20, s40, v20
    v_add_f32 v20, s41, v20
    v_add_f32 v20, s42, v20
    v_mul_f32 v21, v16, v17             /* 256 ab - a b, and so on */
    v_mul_f32 v22, v16, v16
    v_mul_f32 v23, v17, v17
    v_fma_f32 v21, 0x43800000, v20, -v21
    v_fma_f32 v22, 0x43800000, v18, -v22
    v_fma_f32 v23, 0x43800000, v19, -v23
    v_max_f32 v21, 0, v21
    v_mul_f32 v21, v21, v21
    v_mul_f32 v22, v22, v23
    v_mul_f32 v22, 0.5, v22             /* the correlation is below 0.71 */
    v_cmp_lt_f32 vcc, v21, v22
    s_cbranch_vccz .Lr_cut_no
.Lr_cut_yes:
    s_movk_i32 s102, 128              /* no masks for this pass, whose places nobody would look at then; its own is made and kept */
    v_mov_b32 v12, 0
    v_and_b32 v5, 0xfffffffe, v5
    v_mov_b32 v6, 0xffff0000            /* y0 = -1, x0 = 0, 32768 x 32768: everything */
    v_mov_b32 v7, 0x7fff7fff
    v_mov_b32 v13, 0
    s_mov_b64 exec, 1
    global_store_dword v13, v6, s[0:1] offset:0x98
    global_store_dword v13, v7, s[0:1] offset:0x9c
    s_waitcnt_vscnt null, 0
    s_mov_b64 exec, -1
.Lr_cut_no:
    v_mov_b32 v6, s34
    v_mov_b32 v7, s35
    v_mov_b32 v13, 0
    s_mov_b64 exec, 1
    global_store_dword v13, v6, s[0:1] offset:0xb8
    global_store_dword v13, v7, s[0:1] offset:0xbc
.Lr_store:
    global_store_dword v13, v12, s[0:1] offset:0x94
    global_store_dword v13, v4, s[0:1] offset:0xc0
    global_store_dword v13, v5, s[0:1] offset:0xc8
    s_waitcnt_vscnt null, 0
/* THE LIGHT OF THE WHOLE FRAME, for .Ln_vote of fg_inter.s: 64 probes, the middle of every cell of an 8x8 grid, N against the place in N-1 that
 * the vector names. More than half brighter or darker, and nearly all the same way = the light changed. Up to 28 Dec 2026 every block that needed it
 * asked the same 64 places again: a third of them */
.Lr_vote:
    v_readfirstlane_b32 s105, v12       /* RHO, as it stands at 0x94 now */
    s_mov_b64 exec, -1
    s_load_dword s96, s[0:1], 0xcc glc dlc
    s_load_dword s97, s[0:1], 0xdc glc dlc
    s_load_dwordx8 s[4:11],  s[0:1], 0x60 glc dlc
    s_load_dwordx2 s[36:37], s[0:1], 0x80 glc dlc
    s_load_dwordx2 s[38:39], s[0:1], 0x8c glc dlc   /* max_x, max_y */
    s_load_dwordx2 s[56:57], s[0:1], 0xa0 glc dlc
    s_load_dword s99, s[0:1], 0x88 glc dlc
    s_load_dwordx8 s[72:79], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[80:87], s[0:1], 0x20 glc dlc
    v_mbcnt_lo_u32_b32 v0, -1, 0
    v_mbcnt_hi_u32_b32 v0, -1, v0
    v_lshrrev_b32 v1, 3, v0
    v_and_b32 v0, 7, v0
    v_cvt_f32_u32 v0, v0
    v_cvt_f32_u32 v1, v1
    v_add_f32 v0, 0.5, v0
    v_add_f32 v1, 0.5, v1
    v_mul_f32 v0, 0x3e000000, v0        /* 0..1 */
    v_mul_f32 v1, 0x3e000000, v1
    s_waitcnt lgkmcnt(0)
    v_cvt_f32_u32 v2, s36
    v_cvt_f32_u32 v3, s37
    v_mul_f32 v0, v0, v2                /* vector texel */
    v_mul_f32 v1, v1, v3
    v_mul_f32 v2, s56, v2               /* output pixels per texel, by the same steps as in the big pass */
    v_mul_f32 v3, s57, v3
    v_rcp_f32 v2, v2
    v_rcp_f32 v3, v3
    v_cvt_u32_f32 v6, v0
    v_cvt_u32_f32 v7, v1
    image_load v[6:7], v[6:7], s[4:11] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v0
    v_mul_f32 v9, v3, v1
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    s_waitcnt vmcnt(0)
    v_add_f32 v6, v0, v6
    v_add_f32 v7, v1, v7
    v_mul_f32 v6, v2, v6
    v_mul_f32 v7, v3, v7
    v_cvt_i32_f32 v6, v6
    v_cvt_i32_f32 v7, v7
    image_load v[14:16], v[8:9], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_mov_b64 s[40:41], 0x8012          /* a sampler: texels as coordinates, to the edge and not beyond; bilinear */
    s_mov_b64 s[42:43], 0x500000
    v_mbcnt_lo_u32_b32 v20, -1, 0       /* every lane another fraction, 1/128 to 127/128 */
    v_mbcnt_hi_u32_b32 v20, -1, v20
    v_mul_u32_u24 v21, 37, v20
    v_and_b32 v21, 63, v21
    v_cvt_f32_u32 v20, v20
    v_cvt_f32_u32 v21, v21
    v_add_f32 v20, 0.5, v20
    v_add_f32 v21, 0.5, v21
    v_mul_f32 v20, 0x3c800000, v20
    v_mul_f32 v21, 0x3c800000, v21
    v_cvt_f32_u32 v22, v8
    v_cvt_f32_u32 v23, v9
    v_add_f32 v22, v22, v20
    v_add_f32 v23, v23, v21
    v_add_f32 v22, 0.5, v22             /* the middle of a texel is at 1/2 */
    v_add_f32 v23, 0.5, v23
    image_sample_lz v24, v[22:23], s[72:79], s[40:43] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v10, 1, v8
    v_mov_b32 v11, v9
    image_load v25, v[10:11], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v11, 1, v9
    image_load v26, v[10:11], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v10, v8
    image_load v27, v[10:11], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    image_load v[17:19], v[6:7], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[58:59], s38, v6  /* a probe that leaves the screen (or -10000) says nothing */
    v_cmp_ge_u32 vcc, s39, v7
    s_and_b64 s[58:59], s[58:59], vcc
    s_waitcnt vmcnt(0)
    v_min_f32 v28, v15, v25
    v_max_f32 v29, v15, v25
    v_min3_f32 v28, v28, v26, v27
    v_max3_f32 v29, v29, v26, v27
    v_sub_f32 v29, v29, v28
    v_sub_f32 v25, v25, v15
    v_fma_f32 v25, v20, v25, v15
    v_sub_f32 v26, v26, v27
    v_fma_f32 v26, v20, v26, v27
    v_sub_f32 v26, v26, v25
    v_fma_f32 v26, v21, v26, v25
    v_sub_f32 v24, v24, v26
    v_mov_b32 v28, 0x3b03126f           /* 0.002, and 1/64 of what there is to see: the hardware counts in 1/256 of a texel */
    v_fmac_f32_e32 v28, 0x3c800000, v29
    v_cmp_nge_f32_e64 s[60:61], v28, |v24| /* a lane that is off by more, or not a number */
    v_cmp_lt_f32 vcc, 0x3c449ba6, v29   /* 0.012: there is something to see */
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 3
    s_cselect_b32 s98, 64, 0
    s_cmp_eq_u64 s[60:61], 0
    s_cselect_b32 s98, s98, 0
    v_sub_f32 v14, v14, v17
    v_sub_f32 v15, v15, v18
    v_sub_f32 v16, v16, v19
    v_add_f32 v8, v14, v15              /* sign from red + green: red/blue police light does not cancel */
    v_mul_f32 v7, v14, v14
    v_fmac_f32 v7, v15, v15
    v_fmac_f32 v7, v16, v16
    s_bcnt1_i32_b64 s43, s[58:59]
    v_cmp_lt_f32 vcc, 0x3be56042, v7    /* 0.007 */
    s_and_b64 vcc, vcc, s[58:59]
    s_bcnt1_i32_b64 s45, vcc
    v_cmp_lt_f32_e64 s[60:61], 0, v8
    s_and_b64 s[60:61], s[60:61], vcc
    s_bcnt1_i32_b64 s46, s[60:61]
    s_sub_u32 s44, s45, s46
    s_min_u32 s46, s46, s44
    s_lshl_b32 s46, s46, 3
    s_lshl_b32 s44, s45, 1
    s_cmp_lt_u32 s43, 16                /* too few usable vectors (menu, loading, fade): no verdict, no blend */
    s_cbranch_scc1 .Lr_voted
    s_mov_b32 s104, 4
    s_cmp_gt_u32 s44, s43               /* the frame as a whole matches: ordinary motion */
    s_cbranch_scc0 .Lr_voted
    s_mov_b32 s104, 8
    s_cmp_le_u32 s46, s45               /* same sign everywhere: flash or exposure change */
    s_cbranch_scc1 .Lr_voted
    s_sub_u32 s44, s43, s45             /* mixed: a cut changes more than 3/4 of the probes */
    s_lshl_b32 s44, s44, 2
    s_cmp_lt_u32 s44, s43
    s_cselect_b32 s104, 12, 0
.Lr_voted:
/* THE LIGHT THAT STANDS STILL ON THE SCREEN: the game darkens the picture towards its lower edge, about 0.4 of 1023 a row of 1080 in the evening. What runs
 * down the screen gets darker on the way, so a pixel that has only N is too dark and one that has only N-1 too light: at speed a slab with hard edges around
 * the car. Here: how much darker the same piece of ground gets per row. 256 probes in the lower part, N against the place in N-1 that the vector names; the
 * median of all that moved down by 24 rows or more, by halves, so that marks, shadows and other cars do not count. In the lowest byte of RHO, +0x94: steps of 2^-19 per output row;
 * for RHO itself that byte is 1 in 30000 */
    v_mbcnt_lo_u32_b32 v19, -1, 0
    v_mbcnt_hi_u32_b32 v19, -1, v19
    v_cvt_f32_u32 v14, s36
    v_cvt_f32_u32 v15, s37
    s_mov_b32 s45, 0
    v_lshrrev_b32 v5, 4, v19            /* row 0 to 3 */
    v_add_nc_u32 v5, 0, v5
    v_and_b32 v4, 15, v19
    v_mul_u32_u24 v6, 5, v5
    v_and_b32 v6, 15, v6                /* every row begins a bit further */
    v_lshl_add_u32 v4, v4, 4, v6
    v_cvt_f32_u32 v4, v4
    v_cvt_f32_u32 v5, v5
    v_add_f32 v4, 0.5, v4
    v_add_f32 v5, 0x41e1999a, v5        /* + 28.2: from 0.60 to 0.92 of the height */
    v_mul_f32 v4, 0x3b800000, v4        /* 1/256 */
    v_mul_f32 v5, 0x3cae147b, v5        /* 0.02125 */
    v_mul_f32 v4, v4, v14               /* vector texel */
    v_mul_f32 v5, v5, v15
    v_cvt_u32_f32 v6, v4
    v_cvt_u32_f32 v7, v5
    image_load v[6:7], v[6:7], s[4:11] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v4
    v_mul_f32 v9, v3, v5
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v10, v[8:9], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32 v6, v4, v6
    v_add_f32 v7, v5, v7
    v_mul_f32 v6, v2, v6
    v_mul_f32 v7, v3, v7
    v_cvt_i32_f32 v6, v6
    v_cvt_i32_f32 v7, v7
    image_load v11, v[6:7], s[80:87] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[58:59], s38, v6
    v_cmp_ge_u32 vcc, s39, v7
    s_and_b64 s[58:59], s[58:59], vcc
    v_sub_nc_u32 v25, v9, v7
    v_cvt_f32_i32 v25, v25           /* rows further down in N */
    s_waitcnt vmcnt(0)
    v_sub_f32 v24, v10, v11
    v_cmp_le_f32 vcc, 0x41c00000, v25               /* only what runs down: looking back from a car the road goes up, what comes then is another thing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cmp_lt_f32_e64 s[58:59], 0x3d75c28f, v10 /* 0.06: black says nothing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cndmask_b32_e32 v24, 1.0, v24, vcc
    v_cndmask_b32 v25, 0, v25, vcc
    s_bcnt1_i32_b64 s60, vcc
    s_add_u32 s45, s45, s60
    v_lshrrev_b32 v5, 4, v19            /* row 4 to 7 */
    v_add_nc_u32 v5, 4, v5
    v_and_b32 v4, 15, v19
    v_mul_u32_u24 v6, 5, v5
    v_and_b32 v6, 15, v6                /* every row begins a bit further */
    v_lshl_add_u32 v4, v4, 4, v6
    v_cvt_f32_u32 v4, v4
    v_cvt_f32_u32 v5, v5
    v_add_f32 v4, 0.5, v4
    v_add_f32 v5, 0x41e1999a, v5        /* + 28.2: from 0.60 to 0.92 of the height */
    v_mul_f32 v4, 0x3b800000, v4        /* 1/256 */
    v_mul_f32 v5, 0x3cae147b, v5        /* 0.02125 */
    v_mul_f32 v4, v4, v14               /* vector texel */
    v_mul_f32 v5, v5, v15
    v_cvt_u32_f32 v6, v4
    v_cvt_u32_f32 v7, v5
    image_load v[6:7], v[6:7], s[4:11] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v4
    v_mul_f32 v9, v3, v5
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v10, v[8:9], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32 v6, v4, v6
    v_add_f32 v7, v5, v7
    v_mul_f32 v6, v2, v6
    v_mul_f32 v7, v3, v7
    v_cvt_i32_f32 v6, v6
    v_cvt_i32_f32 v7, v7
    image_load v11, v[6:7], s[80:87] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[58:59], s38, v6
    v_cmp_ge_u32 vcc, s39, v7
    s_and_b64 s[58:59], s[58:59], vcc
    v_sub_nc_u32 v27, v9, v7
    v_cvt_f32_i32 v27, v27           /* rows further down in N */
    s_waitcnt vmcnt(0)
    v_sub_f32 v26, v10, v11
    v_cmp_le_f32 vcc, 0x41c00000, v27               /* only what runs down: looking back from a car the road goes up, what comes then is another thing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cmp_lt_f32_e64 s[58:59], 0x3d75c28f, v10 /* 0.06: black says nothing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cndmask_b32_e32 v26, 1.0, v26, vcc
    v_cndmask_b32 v27, 0, v27, vcc
    s_bcnt1_i32_b64 s60, vcc
    s_add_u32 s45, s45, s60
    v_lshrrev_b32 v5, 4, v19            /* row 8 to 11 */
    v_add_nc_u32 v5, 8, v5
    v_and_b32 v4, 15, v19
    v_mul_u32_u24 v6, 5, v5
    v_and_b32 v6, 15, v6                /* every row begins a bit further */
    v_lshl_add_u32 v4, v4, 4, v6
    v_cvt_f32_u32 v4, v4
    v_cvt_f32_u32 v5, v5
    v_add_f32 v4, 0.5, v4
    v_add_f32 v5, 0x41e1999a, v5        /* + 28.2: from 0.60 to 0.92 of the height */
    v_mul_f32 v4, 0x3b800000, v4        /* 1/256 */
    v_mul_f32 v5, 0x3cae147b, v5        /* 0.02125 */
    v_mul_f32 v4, v4, v14               /* vector texel */
    v_mul_f32 v5, v5, v15
    v_cvt_u32_f32 v6, v4
    v_cvt_u32_f32 v7, v5
    image_load v[6:7], v[6:7], s[4:11] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v4
    v_mul_f32 v9, v3, v5
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v10, v[8:9], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32 v6, v4, v6
    v_add_f32 v7, v5, v7
    v_mul_f32 v6, v2, v6
    v_mul_f32 v7, v3, v7
    v_cvt_i32_f32 v6, v6
    v_cvt_i32_f32 v7, v7
    image_load v11, v[6:7], s[80:87] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[58:59], s38, v6
    v_cmp_ge_u32 vcc, s39, v7
    s_and_b64 s[58:59], s[58:59], vcc
    v_sub_nc_u32 v29, v9, v7
    v_cvt_f32_i32 v29, v29           /* rows further down in N */
    s_waitcnt vmcnt(0)
    v_sub_f32 v28, v10, v11
    v_cmp_le_f32 vcc, 0x41c00000, v29               /* only what runs down: looking back from a car the road goes up, what comes then is another thing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cmp_lt_f32_e64 s[58:59], 0x3d75c28f, v10 /* 0.06: black says nothing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cndmask_b32_e32 v28, 1.0, v28, vcc
    v_cndmask_b32 v29, 0, v29, vcc
    s_bcnt1_i32_b64 s60, vcc
    s_add_u32 s45, s45, s60
    v_lshrrev_b32 v5, 4, v19            /* row 12 to 15 */
    v_add_nc_u32 v5, 12, v5
    v_and_b32 v4, 15, v19
    v_mul_u32_u24 v6, 5, v5
    v_and_b32 v6, 15, v6                /* every row begins a bit further */
    v_lshl_add_u32 v4, v4, 4, v6
    v_cvt_f32_u32 v4, v4
    v_cvt_f32_u32 v5, v5
    v_add_f32 v4, 0.5, v4
    v_add_f32 v5, 0x41e1999a, v5        /* + 28.2: from 0.60 to 0.92 of the height */
    v_mul_f32 v4, 0x3b800000, v4        /* 1/256 */
    v_mul_f32 v5, 0x3cae147b, v5        /* 0.02125 */
    v_mul_f32 v4, v4, v14               /* vector texel */
    v_mul_f32 v5, v5, v15
    v_cvt_u32_f32 v6, v4
    v_cvt_u32_f32 v7, v5
    image_load v[6:7], v[6:7], s[4:11] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v4
    v_mul_f32 v9, v3, v5
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v10, v[8:9], s[72:79] dmask:0x2 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32 v6, v4, v6
    v_add_f32 v7, v5, v7
    v_mul_f32 v6, v2, v6
    v_mul_f32 v7, v3, v7
    v_cvt_i32_f32 v6, v6
    v_cvt_i32_f32 v7, v7
    image_load v11, v[6:7], s[80:87] dmask:0x2 dim:SQ_RSRC_IMG_2D
    v_cmp_ge_u32_e64 s[58:59], s38, v6
    v_cmp_ge_u32 vcc, s39, v7
    s_and_b64 s[58:59], s[58:59], vcc
    v_sub_nc_u32 v31, v9, v7
    v_cvt_f32_i32 v31, v31           /* rows further down in N */
    s_waitcnt vmcnt(0)
    v_sub_f32 v30, v10, v11
    v_cmp_le_f32 vcc, 0x41c00000, v31               /* only what runs down: looking back from a car the road goes up, what comes then is another thing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cmp_lt_f32_e64 s[58:59], 0x3d75c28f, v10 /* 0.06: black says nothing */
    s_and_b64 vcc, vcc, s[58:59]
    v_cndmask_b32_e32 v30, 1.0, v30, vcc
    v_cndmask_b32 v31, 0, v31, vcc
    s_bcnt1_i32_b64 s60, vcc
    s_add_u32 s45, s45, s60
    s_mov_b32 s43, 0
    s_movk_i32 s44, 128
.Lr_darker:
    s_add_u32 s46, s43, s44
    v_cvt_f32_u32 v4, s46
    v_mul_f32 v4, 0x36000000, v4
    s_mov_b32 s60, 0
    v_fma_f32 v5, v4, v25, v24
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v27, v26
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v29, v28
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v31, v30
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    s_lshl_b32 s60, s60, 1
    s_cmp_gt_u32 s60, s45               /* more than half of them get darker faster than that */
    s_cselect_b32 s43, s46, s43
    s_lshr_b32 s44, s44, 1
    s_cbranch_scc1 .Lr_darker           /* eight rounds */
    s_cmp_gt_u32 s45, 39
    s_cselect_b32 s43, s43, 0
    s_cmpk_gt_u32 s43, 176               /* twice the evening is no such thing: smoke, a tunnel, vectors that are none */
    s_cselect_b32 s43, 0, s43
    s_lshr_b32 s46, s43, 1              /* and they have to agree: 5 of 8 above half of it, 5 of 8 below half as much again */
    v_cvt_f32_u32 v4, s46
    v_mul_f32 v4, 0x36000000, v4
    s_mov_b32 s60, 0
    v_fma_f32 v5, v4, v25, v24
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v27, v26
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v29, v28
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v31, v30
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    s_lshl_b32 s60, s60, 3
    s_mul_i32 s61, s45, 5
    s_cmp_gt_u32 s60, s61
    s_cselect_b32 s43, s43, 0
    s_lshr_b32 s46, s43, 1
    s_add_u32 s46, s46, s43
    v_cvt_f32_u32 v4, s46
    v_mul_f32 v4, 0x36000000, v4
    s_mov_b32 s60, 0
    v_fma_f32 v5, v4, v25, v24
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v27, v26
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v29, v28
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    v_fma_f32 v5, v4, v31, v30
    v_cmp_gt_f32 vcc, 0, v5
    s_bcnt1_i32_b64 s61, vcc
    s_add_u32 s60, s60, s61
    s_lshl_b32 s60, s60, 3
    s_mul_i32 s61, s45, 3
    s_cmp_lt_u32 s60, s61
    s_cselect_b32 s43, s43, 0
    s_and_b32 s60, s96, 0x3ff00         /* sharpening and depth effects read the neighbours in the picture: without this */
    s_cselect_b32 s43, 0, s43
    s_and_b32 s60, s105, 0xffffff00
    s_or_b32 s60, s60, s43
    s_and_b32 s61, s105, 0x7fffffff     /* unknown stays 0, */
    s_cselect_b32 s61, s60, s105
    s_cmp_eq_u32 s105, 4.0              /* and "not the frame before" stays 4 */
    s_cselect_b32 s61, s105, s61
    v_mov_b32 v18, s61
    s_or_b32 s104, s104, s98
    s_or_b32 s104, s104, 32
    /* .Ln_frame of fg_inter.s, step by step the same */
    s_and_b32 s96, s96, 0x40003
    s_sub_u32 s96, s96, 1
    s_cmp_eq_u32 s96, 2
    s_cselect_b32 s95, 0x3f2aaaab, 0.5
    s_cmp_eq_u32 s96, 1
    s_cselect_b32 s95, 0x3eaaaaab, s95
    s_cselect_b32 s97, 0, s97
    s_cmp_eq_u32 s97, 0
    s_cselect_b32 s95, s95, s97         /* t */
    s_and_b32 s96, s105, 0x7fffffff
    s_cselect_b32 s96, s96, 1.0
    v_rcp_f32 v10, s96                  /* 1 / RHO */
    v_sub_f32 v6, 1.0, s95
    v_xor_b32 v11, 0x80000000, v6       /* -a */
    v_rcp_f32 v7, v6
    v_mul_f32 v14, 0x3f2aaaab, v7       /* Ka */
    v_mul_f32 v15, 0x3db851ec, v7       /* Kb */
    v_min_f32 v15, 0x3f666666, v15
    v_mul_f32 v6, s95, s95
    v_add_f32 v16, s95, v6
    v_mul_f32 v16, 0.5, v16             /* (t + t^2) / 2 */
    v_sub_f32 v17, s95, v6
    v_mul_f32 v17, 0.5, v17             /* (t - t^2) / 2 */
    v_mov_b32 v0, 0
    s_mov_b64 exec, 1
    global_store_dword v0, v18, s[0:1] offset:0x94
    global_store_dword v0, v10, s[0:1] offset:0x140
    global_store_dword v0, v11, s[0:1] offset:0x144
    global_store_dword v0, v2, s[0:1] offset:0x148  /* output pixels per vector texel */
    global_store_dword v0, v3, s[0:1] offset:0x14c
    global_store_dword v0, v14, s[0:1] offset:0x150
    global_store_dword v0, v15, s[0:1] offset:0x154
    global_store_dword v0, v16, s[0:1] offset:0x158
    global_store_dword v0, v17, s[0:1] offset:0x15c
    s_waitcnt_vscnt null, 0
    s_mov_b64 exec, -1
    s_or_b32 s99, s99, s104
    s_or_b32 s99, s99, s102
    v_mov_b32 v0, 0
    v_mov_b32 v1, s99
    s_mov_b64 exec, 1
    global_store_dword v0, v1, s[0:1] offset:0x88
    s_waitcnt_vscnt null, 0
    s_endpgm

.Lfill_pre:
    s_load_dwordx8 s[4:11],  s[0:1], 0x60 glc dlc
    s_load_dwordx8 s[12:19], s[0:1], 0xe0 glc dlc
    s_load_dwordx16 s[20:35], s[0:1], 0x100 glc dlc
    s_load_dwordx2 s[36:37], s[0:1], 0x80 glc dlc
    s_load_dwordx2 s[56:57], s[0:1], 0xb0 glc dlc
    s_load_dwordx8 s[72:79], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[80:87], s[0:1], 0x20 glc dlc
    s_load_dword s88, s[0:1], 0xc0 glc dlc
    v_cvt_f32_u32 v0, v0
    v_cvt_f32_u32 v1, v1
    v_mov_b32 v20, 0
    v_mov_b32 v21, 0
    v_mov_b32 v22, 4.0
    v_mov_b32 v23, 0
    v_mov_b32 v24, 0
    s_mov_b32 s59, 0
    s_mov_b32 s60, 0
    s_mov_b32 s61, 0
    s_mov_b32 s62, 0
    s_mov_b32 s63, 0
    s_mov_b32 s89, 0
    s_mov_b32 s38, 0x3f87ae14           /* 1.06 and 0.0002: same depth within 6 % */
    s_mov_b32 s39, 0x3951b717
    s_mov_b32 s43, 0x459c4000           /* 5000: beyond it (-10000, NaN) there is no vector */
    s_waitcnt lgkmcnt(0)
    v_cvt_f32_u32 v30, s36
    v_cvt_f32_u32 v31, s37
    v_rcp_f32 v27, v30
    v_rcp_f32 v28, v31
    v_cvt_f32_u32 v25, s56
    v_cvt_f32_u32 v26, s57
    v_mul_f32 v27, v27, v25             /* output pixels per vector texel */
    v_mul_f32 v28, v28, v26
    v_readfirstlane_b32 s90, v27
    v_readfirstlane_b32 s91, v28
    s_mov_b32 s92, 0
    s_mov_b32 s93, 0

    /* Four rounds of 64 probes, each at another place of the cells of an 8x8 grid over the whole screen */
.LF_r_round:
    s_lshl_b32 s44, s59, 2
    s_lshr_b32 s45, 0x1032, s44         /* quarters of a cell: 2 3 0 1 to the right, 2 0 1 3 down */
    s_lshr_b32 s46, 0x3102, s44
    s_and_b32 s45, s45, 3
    s_and_b32 s46, s46, 3
    v_cvt_f32_u32 v2, s45
    v_cvt_f32_u32 v3, s46
    v_fmamk_f32 v2, v2, 0x3e800000, v0
    v_fmamk_f32 v3, v3, 0x3e800000, v1
    v_mul_f32 v2, v2, v30
    v_mul_f32 v3, v3, v31
    v_mul_f32 v2, 0x3e000000, v2
    v_mul_f32 v3, 0x3e000000, v3
    v_cvt_u32_f32 v4, v2
    v_cvt_u32_f32 v5, v3
    image_load v[6:7], v[4:5], s[4:11]    dmask:0x3 dim:SQ_RSRC_IMG_2D /* vector and depth of N */
    image_load v8, v[4:5], s[12:19]       dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[9:10], v[4:5], s[20:27]  dmask:0x3 dim:SQ_RSRC_IMG_2D /* of N-1, same texel */
    image_load v11, v[4:5], s[28:35]      dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    /* Pace. A probe counts if both vectors exist, it moves 2 texels or more and the depth is the same: then it is the
     * same place of the scene, not something that passed by.
     * v20 = sum of V(N) . V(N-1) / |V(N)|,  v21 = sum of V(N) . V(N) / |V(N)| */
    v_add_f32_e64 v12, |v6|, |v7|
    v_add_f32_e64 v13, |v9|, |v10|
    v_cmp_gt_f32_e64 s[2:3], s43, v12   /* N has a vector there */
    s_bcnt1_i32_b64 s44, s[2:3]
    s_add_u32 s89, s89, s44
    v_cmp_gt_f32_e64 s[66:67], s43, v13
    s_and_b64 s[66:67], s[66:67], s[2:3]
    v_fma_f32 v14, s38, v8, s39
    v_cmp_le_f32 vcc, v11, v14
    s_and_b64 s[66:67], s[66:67], vcc
    v_fma_f32 v14, s38, v11, s39
    v_cmp_le_f32 vcc, v8, v14
    s_and_b64 s[66:67], s[66:67], vcc
    s_bcnt1_i32_b64 s44, s[66:67]
    s_add_u32 s61, s61, s44
    v_cmp_le_f32 vcc, 2.0, v12
    s_and_b64 vcc, vcc, s[66:67]
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s60, s60, s44
    v_rcp_f32 v13, v12
    v_mul_f32 v14, v6, v9
    v_fmac_f32 v14, v7, v10
    v_mul_f32 v15, v6, v6
    v_fmac_f32 v15, v7, v7
    v_mul_f32 v14, v14, v13
    v_mul_f32 v15, v15, v13
    v_cndmask_b32 v14, 0, v14, vcc
    v_cndmask_b32 v15, 0, v15, vcc
    v_add_f32 v20, v20, v14
    v_add_f32 v21, v21, v15
    /* The farthest place with a vector so far */
    v_cmp_lt_f32_e64 s[68:69], 0, v8
    s_and_b64 s[68:69], s[68:69], s[2:3]
    v_cmp_lt_f32 vcc, v8, v22
    s_and_b64 vcc, vcc, s[68:69]
    v_cndmask_b32 v22, v22, v8, vcc
    v_cndmask_b32 v23, v23, v6, vcc
    v_cndmask_b32 v24, v24, v7, vcc
    /* Are these the copies of the frame before? What N shows has to be in N-1 where its vector says: same depth within
     * 25 % and a vector. Where N has none (sky), N-1 has none */
    v_cndmask_b32_e64 v6, 0, v6, s[2:3]
    v_cndmask_b32_e64 v7, 0, v7, s[2:3]
    v_add_f32 v6, v2, v6
    v_add_f32 v7, v3, v7
    v_mul_f32 v16, s90, v2              /* and the colour of both pictures, to tell a wrong copy from a cut */
    v_mul_f32 v17, s91, v3
    v_mul_f32 v25, s90, v6
    v_mul_f32 v26, s91, v7
    v_cvt_flr_i32_f32 v16, v16
    v_cvt_flr_i32_f32 v17, v17
    v_cvt_flr_i32_f32 v25, v25
    v_cvt_flr_i32_f32 v26, v26
    image_load v[16:18], v[16:17], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[25:27], v[25:26], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cvt_flr_i32_f32 v6, v6
    v_cvt_flr_i32_f32 v7, v7
    image_load v[9:10], v[6:7], s[20:27]  dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v11, v[6:7], s[28:35]      dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_cmp_gt_u32_e64 s[70:71], s36, v6
    v_cmp_gt_u32 vcc, s37, v7
    s_and_b64 s[70:71], s[70:71], vcc   /* still on the screen */
    s_orn2_b64 s[66:67], s[68:69], s[2:3]
    s_and_b64 s[66:67], s[66:67], s[70:71]
    s_bcnt1_i32_b64 s44, s[66:67]
    s_add_u32 s62, s62, s44
    s_mov_b32 s46, 0x3fa00000           /* 1.25 */
    v_fma_f32 v14, s46, v8, s39
    s_waitcnt vmcnt(0)
    v_sub_f32 v16, v16, v25
    v_sub_f32 v17, v17, v26
    v_sub_f32 v18, v18, v27
    v_add_f32_e64 v16, |v16|, |v17|
    v_add_f32_e64 v16, v16, |v18|
    s_and_b64 s[64:65], s[70:71], s[2:3]
    s_bcnt1_i32_b64 s44, s[64:65]
    s_add_u32 s93, s93, s44
    v_cmp_gt_f32 vcc, 0x3e19999a, v16   /* 0.15 */
    s_and_b64 vcc, vcc, s[64:65]
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s92, s92, s44
    v_add_f32_e64 v13, |v9|, |v10|
    v_cmp_gt_f32_e64 s[64:65], s43, v13
    v_cmp_le_f32 vcc, v11, v14
    s_and_b64 s[68:69], s[68:69], vcc
    v_fma_f32 v14, s46, v11, s39
    v_cmp_le_f32 vcc, v8, v14
    s_and_b64 s[68:69], s[68:69], vcc
    s_and_b64 s[68:69], s[68:69], s[64:65]
    v_cmp_ge_f32 vcc, 0xc59c4000, v9    /* the mark of the game, -10000: not just any rubbish */
    s_andn2_b64 s[64:65], vcc, s[2:3]
    s_or_b64 s[68:69], s[68:69], s[64:65]
    s_and_b64 s[68:69], s[68:69], s[70:71]
    s_bcnt1_i32_b64 s44, s[68:69]
    s_add_u32 s63, s63, s44
    s_add_u32 s59, s59, 1
    s_cmp_lt_u32 s59, 4
    s_cbranch_scc1 .LF_r_round

    /* The road at the bottom of the screen, where the place of a point in N is already below it: does the picture of N-1
     * brought along with the vector look like what stands there in N and N-1, or do these two look more like each other?
     * Eight rounds of 64 probes in the lowest quarter, right of the minimap: with 128 the answer changed from frame to
     * frame, because a few lane marks decided it. v25 = sum of |N - N-1|, v26 = sum of
     * |moved - N| + |moved - N-1| */
    v_mov_b32 v25, 0
    v_mov_b32 v26, 0
    v_mov_b32 v27, s90
    v_mov_b32 v28, s91
    s_mov_b32 s59, 0
    s_mov_b32 s64, 0
.LF_r_road:
    s_and_b32 s44, s59, 3
    s_lshl_b32 s44, s44, 3
    s_lshr_b32 s45, s59, 2
    v_cvt_f32_u32 v2, s44
    v_add_f32 v3, v1, v2
    v_add_f32 v3, 0.5, v3
    v_mul_f32 v3, 0x3d000000, v3        /* 0..1 down: 32 rows */
    v_cvt_f32_u32 v2, s45
    v_fma_f32 v2, 0.5, v2, v0
    v_add_f32 v2, 0x3e800000, v2
    v_mul_f32 v2, 0x3e000000, v2        /* 0..1 to the right: 16 columns, a little slanted */
    v_add_f32 v4, -0.5, v3
    v_fmac_f32_e32 v2, 0x3de66666, v4
    v_add_f32 v4, -0.5, v2
    v_fmac_f32_e32 v3, 0x3c800000, v4
    v_mul_f32 v2, 0x3f266666, v2
    v_add_f32 v2, 0x3e4ccccd, v2        /* 0.2 .. 0.85 */
    v_mul_f32 v3, 0.25, v3
    v_add_f32 v3, 0x3f400000, v3        /* 0.75 .. 1 */
    v_mul_f32 v2, v2, v30
    v_mul_f32 v3, v3, v31
    v_cvt_u32_f32 v4, v2
    v_cvt_u32_f32 v5, v3
    image_load v[6:7], v[4:5], s[4:11]    dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_mul_f32 v8, v2, v27
    v_mul_f32 v9, v3, v28
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v[10:12], v[8:9], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D /* N */
    image_load v[13:15], v[8:9], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D /* N-1 */
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v16, |v6|, |v7|
    v_cmp_gt_f32_e64 s[2:3], s43, v16
    v_fmamk_f32 v16, v7, 0xbf400000, v3   /* half the way to N and half as much again */
    v_cmp_ge_f32 vcc, v16, v31
    s_and_b64 s[2:3], s[2:3], vcc
    v_fma_f32 v8, 0.5, v6, v2           /* its place in N-1 */
    v_fma_f32 v9, 0.5, v7, v3
    v_mul_f32 v8, v8, v27
    v_mul_f32 v9, v9, v28
    v_cvt_flr_i32_f32 v8, v8
    v_cvt_flr_i32_f32 v9, v9
    image_load v[16:18], v[8:9], s[80:87] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_cmp_gt_u32 vcc, s56, v8
    s_and_b64 s[2:3], s[2:3], vcc
    v_cmp_gt_u32 vcc, s57, v9
    s_and_b64 vcc, vcc, s[2:3]
    s_bcnt1_i32_b64 s44, vcc
    s_add_u32 s64, s64, s44
    v_sub_f32 v2, v10, v13
    v_sub_f32 v3, v11, v14
    v_sub_f32 v4, v12, v15
    v_add_f32_e64 v2, |v2|, |v3|
    v_add_f32_e64 v2, v2, |v4|
    v_cndmask_b32 v2, 0, v2, vcc
    v_add_f32 v25, v25, v2
    s_waitcnt vmcnt(0)
    v_sub_f32 v2, v16, v10
    v_sub_f32 v3, v17, v11
    v_sub_f32 v4, v18, v12
    v_add_f32_e64 v2, |v2|, |v3|
    v_add_f32_e64 v2, v2, |v4|
    v_sub_f32 v3, v16, v13
    v_sub_f32 v4, v17, v14
    v_sub_f32 v5, v18, v15
    v_add_f32_e64 v3, |v3|, |v4|
    v_add_f32_e64 v3, v3, |v5|
    v_add_f32 v2, v2, v3
    v_cndmask_b32 v2, 0, v2, vcc
    v_add_f32 v26, v26, v2
    s_add_u32 s59, s59, 1
    s_cmp_lt_u32 s59, 8
    s_cbranch_scc1 .LF_r_road

    /* Sums of the 64 lanes, in lane 0; and the farthest of them */
    v_add_f32_dpp v20, v20, v20 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v20, 16
    v_readlane_b32 s41, v20, 32
    v_readlane_b32 s42, v20, 48
    v_add_f32 v20, s40, v20
    v_add_f32 v20, s41, v20
    v_add_f32 v20, s42, v20
    v_add_f32_dpp v21, v21, v21 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v21, 16
    v_readlane_b32 s41, v21, 32
    v_readlane_b32 s42, v21, 48
    v_add_f32 v21, s40, v21
    v_add_f32 v21, s41, v21
    v_add_f32 v21, s42, v21
    v_add_f32_dpp v25, v25, v25 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v25, v25, v25 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v25, 16
    v_readlane_b32 s41, v25, 32
    v_readlane_b32 s42, v25, 48
    v_add_f32 v25, s40, v25
    v_add_f32 v25, s41, v25
    v_add_f32 v25, s42, v25
    v_add_f32_dpp v26, v26, v26 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v26, v26, v26 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v26, v26, v26 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v26, v26, v26 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v26, 16
    v_readlane_b32 s41, v26, 32
    v_readlane_b32 s42, v26, 48
    v_add_f32 v26, s40, v26
    v_add_f32 v26, s41, v26
    v_add_f32 v26, s42, v26
    v_mov_b32 v2, v22
    v_min_f32_dpp v2, v2, v2 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v2, v2, v2 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v2, v2, v2 row_half_mirror row_mask:0xf bank_mask:0xf
    v_min_f32_dpp v2, v2, v2 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s40, v2, 16
    v_readlane_b32 s41, v2, 32
    v_readlane_b32 s42, v2, 48
    v_min_f32 v2, s40, v2
    v_min_f32 v2, s41, v2
    v_min_f32 v2, s42, v2
    v_readfirstlane_b32 s44, v2
    v_cmp_eq_u32 vcc, s44, v22
    s_ff1_i32_b64 s45, vcc
    v_readlane_b32 s40, v23, s45
    v_readlane_b32 s41, v24, s45
    v_mov_b32 v4, s40                   /* 0, 0 without any */
    v_mov_b32 v5, s41
    /* RHO */
    v_rcp_f32 v13, v21
    v_mul_f32 v12, v20, v13
    /* A copy with the depth or the vectors missing: the picture goes on from N-1 to N, and N has vectors in 64 probes or more, but fewer than 16 can be compared,
     * or those of N-1 are all exactly 0 where N moves. s[70:71] = the whole frame the old way */
    v_cmp_eq_f32 vcc, 0, v20
    s_cmp_gt_u32 s60, 15
    s_cselect_b64 s[70:71], vcc, 0
    s_cmp_lt_u32 s61, 16
    s_cselect_b64 s[70:71], exec, s[70:71]
    s_cmp_gt_u32 s89, 63
    s_cselect_b64 s[70:71], s[70:71], 0
    s_lshl_b32 s92, s92, 1
    s_cmp_gt_u32 s92, s93               /* only if the picture itself goes on: after a cut N-1 is another scene, but its own */
    s_cselect_b64 s[70:71], s[70:71], 0
    v_cmp_lt_f32 vcc, 0.5, v12          /* beyond that it is another motion, not a longer one (steps, a hit): 0 */
    v_cndmask_b32 v12, 0, v12, vcc
    v_cmp_gt_f32 vcc, 2.0, v12
    v_cndmask_b32 v12, 0, v12, vcc
    s_cmp_lt_u32 s60, 16                /* too few that move: 1 if as many could be compared, else 0 */
    s_cselect_b64 s[2:3], exec, 0
    s_cmp_lt_u32 s61, 16
    s_cselect_b32 s44, 0, 1.0
    v_mov_b32 v3, s44
    v_cndmask_b32_e64 v12, v12, v3, s[2:3]
    /* Light that stands still: |N - N-1| below 0.93 of the other, in 64 probes or more. Near that value the answer of the
     * last frame stays (s88) */
    s_mov_b32 s44, 0x4009a269           /* 2 / 0.93, if the answer for the last frame is not known */
    s_cmp_gt_u32 s88, 0
    s_cselect_b32 s44, 0x4014d653, s44  /* 2 / 0.86: it was no */
    s_cmp_gt_u32 s88, 0x80000000
    s_cselect_b32 s44, 0x3ff62762, s44  /* 2 / 1.04: it was yes */
    v_mul_f32 v25, s44, v25
    v_cmp_lt_f32 vcc, v25, v26
    v_or_b32 v3, 0x80000000, v12
    v_cndmask_b32 v3, v12, v3, vcc
    s_cmp_gt_u32 s64, 63
    s_cselect_b64 vcc, exec, 0
    v_cndmask_b32 v12, v12, v3, vcc
    /* Fewer than a third found in N-1: not its copies. Without a common pace, fewer than three quarters */
    s_lshl_b32 s44, s63, 1
    s_add_u32 s44, s44, s63
    v_readfirstlane_b32 s45, v12
    s_lshl_b32 s46, s63, 2
    s_lshl_b32 s47, s62, 1
    s_add_u32 s47, s47, s62             /* 4 found < 3 looked for */
    s_lshl_b32 s45, s45, 1
    s_cselect_b32 s46, s44, s46
    s_cselect_b32 s47, s62, s47
    s_cmp_gt_u32 s92, s93
    s_cselect_b32 s46, s46, s44
    s_cselect_b32 s47, s47, s62
    s_cmp_lt_u32 s46, s47
    s_cselect_b64 vcc, exec, 0
    s_or_b64 vcc, vcc, s[70:71]
    v_cndmask_b32 v12, v12, 4.0, vcc
    /* ==== Is the minimap drawn, and what stands on it? ==============================================================
     * Its frame lies at x 64..667, y 1768..2103 of 3840x2160, to the pixel, in both recordings. 64 places on each side: does
     * the colour jump right there, and more than twice as much as just outside? With a map 110 to 250 of the 256 say so,
     * without one 0 to 30. Above it, on the same two columns, stand the turn sign, the name of the place and of the car.
     * +0x98, +0x9c (x limit, y limit of what never moves, bottom left; the CPU writes 707, 1620 before every pass): 0 without a map,
     * else 692 and 24 rows above the map (its icons stick out) or 16 above the sign.
     * +0xb8, +0xbc (corner of the 48x48 square in the middle that never moves): far outside when nothing there is
     * both still and different from its surroundings, so no reticle. */
    v_readfirstlane_b32 s36, v4
    v_readfirstlane_b32 s37, v5
    v_readfirstlane_b32 s38, v12
    v_cvt_u32_f32 v2, v1
    v_cvt_u32_f32 v3, v0
    v_lshl_add_u32 v2, v2, 3, v3        /* lane 0..63 */
    s_load_dword s39, s[0:1], 0xcc glc dlc
    s_waitcnt lgkmcnt(0)
    s_cmpk_eq_u32 s57, 2160
    s_cbranch_scc0 .LF_mp_end
    s_bitcmp1_b32 s39, 20               /* Enhanced HUD: the interpolation reads the y limit in another way */
    s_cbranch_scc1 .LF_mp_end
    v_lshl_add_u32 v20, v2, 3, 112      /* x 112 .. 616 */
    v_lshl_add_u32 v21, v2, 4, v2
    v_lshrrev_b32 v21, 2, v21
    v_add_nc_u32 v21, 1800, v21         /* y 1800 .. 2067 */
    v_mov_b32 v6, v20
    v_mov_b32 v7, 1768
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, v20
    v_mov_b32 v7, 1766
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, v20
    v_mov_b32 v7, 1760
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v8, v8, v11
    v_sub_f32 v9, v9, v12
    v_sub_f32 v10, v10, v13
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_sub_f32 v16, v16, v13
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_mul_f32 v14, 2.0, v14
    v_cmp_lt_f32_e64 s[28:29], 0x3d4ccccd, v8 /* 0.05 */
    v_cmp_gt_f32 vcc, v8, v14
    s_and_b64 s[28:29], s[28:29], vcc
    v_mov_b32 v6, v20
    v_mov_b32 v7, 2103
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, v20
    v_mov_b32 v7, 2105
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, v20
    v_mov_b32 v7, 2111
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v8, v8, v11
    v_sub_f32 v9, v9, v12
    v_sub_f32 v10, v10, v13
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_sub_f32 v16, v16, v13
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_mul_f32 v14, 2.0, v14
    v_cmp_lt_f32_e64 s[30:31], 0x3d4ccccd, v8 /* 0.05 */
    v_cmp_gt_f32 vcc, v8, v14
    s_and_b64 s[30:31], s[30:31], vcc
    v_mov_b32 v6, 64
    v_mov_b32 v7, v21
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 62
    v_mov_b32 v7, v21
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 56
    v_mov_b32 v7, v21
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v8, v8, v11
    v_sub_f32 v9, v9, v12
    v_sub_f32 v10, v10, v13
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_sub_f32 v16, v16, v13
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_mul_f32 v14, 2.0, v14
    v_cmp_lt_f32_e64 s[32:33], 0x3d4ccccd, v8 /* 0.05 */
    v_cmp_gt_f32 vcc, v8, v14
    s_and_b64 s[32:33], s[32:33], vcc
    v_mov_b32 v6, 667
    v_mov_b32 v7, v21
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 669
    v_mov_b32 v7, v21
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 675
    v_mov_b32 v7, v21
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v8, v8, v11
    v_sub_f32 v9, v9, v12
    v_sub_f32 v10, v10, v13
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_sub_f32 v16, v16, v13
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_mul_f32 v14, 2.0, v14
    v_cmp_lt_f32_e64 s[34:35], 0x3d4ccccd, v8 /* 0.05 */
    v_cmp_gt_f32 vcc, v8, v14
    s_and_b64 s[34:35], s[34:35], vcc
    s_bcnt1_i32_b64 s20, s[28:29]
    s_bcnt1_i32_b64 s21, s[30:31]
    s_bcnt1_i32_b64 s22, s[32:33]
    s_bcnt1_i32_b64 s23, s[34:35]
    s_min_u32 s24, s20, 24              /* three sides must agree: no side counts for more than it should */
    s_min_u32 s25, s21, 24
    s_min_u32 s26, s22, 24
    s_min_u32 s27, s23, 24
    s_add_u32 s24, s24, s25
    s_add_u32 s26, s26, s27
    s_add_u32 s24, s24, s26
    s_add_u32 s20, s20, s21
    s_add_u32 s22, s22, s23
    s_add_u32 s20, s20, s22
    s_mov_b32 s2, 0
    s_mov_b32 s3, 0xffff
    s_cmpk_lt_u32 s20, 80
    s_cbranch_scc1 .LF_mp_none
    s_cmp_lt_u32 s24, 56
    s_cbranch_scc1 .LF_mp_none
    v_lshlrev_b32 v21, 2, v2            /* y 1757, 1753 .. 1505 */
    v_sub_nc_u32 v21, 1757, v21
    v_mov_b32 v6, 64
    v_mov_b32 v7, v21
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 62
    v_mov_b32 v7, v21
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 56
    v_mov_b32 v7, v21
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v8, v8, v11
    v_sub_f32 v9, v9, v12
    v_sub_f32 v10, v10, v13
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_sub_f32 v16, v16, v13
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_mul_f32 v14, 2.0, v14
    v_cmp_lt_f32_e64 s[28:29], 0x3d4ccccd, v8 /* 0.05 */
    v_cmp_gt_f32 vcc, v8, v14
    s_and_b64 s[28:29], s[28:29], vcc
    v_mov_b32 v6, 667
    v_mov_b32 v7, v21
    image_load v[8:10], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 669
    v_mov_b32 v7, v21
    image_load v[11:13], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v6, 675
    v_mov_b32 v7, v21
    image_load v[14:16], v[6:7], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v8, v8, v11
    v_sub_f32 v9, v9, v12
    v_sub_f32 v10, v10, v13
    v_sub_f32 v14, v14, v11
    v_sub_f32 v15, v15, v12
    v_sub_f32 v16, v16, v13
    v_add_f32_e64 v8, |v8|, |v9|
    v_add_f32_e64 v8, v8, |v10|
    v_add_f32_e64 v14, |v14|, |v15|
    v_add_f32_e64 v14, v14, |v16|
    v_mul_f32 v14, 2.0, v14
    v_cmp_lt_f32_e64 s[30:31], 0x3d4ccccd, v8 /* 0.05 */
    v_cmp_gt_f32 vcc, v8, v14
    s_and_b64 s[30:31], s[30:31], vcc
    s_and_b64 s[28:29], s[28:29], s[30:31]
    v_mbcnt_lo_u32_b32 v8, s28, 0       /* 3 for a row with both edges, 1 off for every row: the best sum from below */
    v_mbcnt_hi_u32_b32 v8, s29, v8
    v_cndmask_b32_e64 v9, 0, 1, s[28:29]
    v_add_nc_u32 v8, v8, v9
    v_lshl_add_u32 v8, v8, 1, v8
    v_add_nc_u32 v8, 64, v8
    v_sub_nc_u32 v8, v8, v2
    v_cvt_f32_u32 v8, v8
    v_mov_b32 v6, v8
    v_max_f32_dpp v6, v6, v6 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v6, v6, v6 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s20, v6, 16
    v_readlane_b32 s21, v6, 32
    v_readlane_b32 s22, v6, 48
    v_max_f32 v6, s20, v6
    v_max_f32 v6, s21, v6
    v_max_f32 v6, s22, v6
    v_readfirstlane_b32 s23, v6
    v_cmp_eq_f32_e64 s[30:31], s23, v8
    s_ff1_i32_b64 s24, s[30:31]
    v_readlane_b32 s25, v21, s24
    s_movk_i32 s2, 692
    s_movk_i32 s3, 1743
    v_mov_b32 v7, s23
    v_cmp_lt_f32 vcc, 0x42900000, v7    /* 72 - 63: 9 more than nothing */
    s_sub_u32 s25, s25, 16
    s_cmp_lg_u64 vcc, 0
    s_cselect_b32 s3, s25, s3
.LF_mp_none:
    v_mov_b32 v6, 0
    v_mov_b32 v7, s2
    v_mov_b32 v8, s3
    s_mov_b64 exec, 1
    global_store_dword v6, v7, s[0:1] offset:0x98
    global_store_dword v6, v8, s[0:1] offset:0x9c
    s_waitcnt_vscnt null, 0             /* gfx10: a write still on its way runs with the lanes switched on below */
    s_mov_b64 exec, -1
    /* the middle: is there a reticle? The same question as before the pass between two frames */
    s_mov_b32 s54, 1
    s_branch .Lr_ret_ask
.LF_mp_got:                             /* s36 .. s38 still keep v4, v5, v12 */
    v_and_b32 v0, 7, v2
    v_lshrrev_b32 v1, 3, v2
    v_cvt_f32_u32 v0, v0
    v_cvt_f32_u32 v1, v1
    v_mov_b32 v6, 0
    v_mov_b32 v9, 0x10000               /* nowhere */
    s_mov_b64 exec, 1
    s_cmp_gt_u32 s33, s42
    s_cbranch_scc1 .LF_mp_keep
    global_store_dword v6, v9, s[0:1] offset:0xb8
    global_store_dword v6, v9, s[0:1] offset:0xbc
.LF_mp_keep:
    s_waitcnt_vscnt null, 0             /* gfx10: a write still on its way runs with the lanes switched on below */
    s_mov_b64 exec, -1
.LF_mp_end:
    /* ==== The subtitle box of the game, in the image at 0x00 and in the one at 0x20 ================================
     * One see-through rectangle for all lines: rows 1888 - 96 (n - 1) .. 1983 of 2160, centred on the screen, 75 % of
     * (5.9, 5.0, 8.0) nits in linear light. Just inside its upper and lower edge the picture must be that blend of what
     * is just outside: 128 distances from the middle, both sides, vote for it (5 points) or against (-2); where the
     * two colours would be alike they do not vote. The best sum from the middle outwards gives the width, for each
     * number of lines; a second look at 64 distances gives it to the pixel.
     * Writes +0xb0 (image at 0x00) and +0xb4 (image at 0x20), over the size of the output, which nobody needs any more:
     *   bit 31 = 1: looked   bits 26:24 number of lines, 0 = no box   bits 23:12 last column   bits 11:0 first column
     * v0, v1 = lane 0..7 as floats, s56, s57 = size of the output, s[72:79], s[80:87] = the two images.
     * Keeps v4, v5, v12 (in s36..s38). Uses v2..v43, s2..s39, s44..s55, vcc. */
    s_load_dword s39, s[0:1], 0xcc glc dlc
    s_mov_b32 s17, 0x80000000
    s_mov_b32 s18, 0x80000000
    s_mov_b32 s12, 0                    /* which image */
    s_waitcnt lgkmcnt(0)
    s_bfe_u32 s39, s39, 0x10015         /* only in HDR and at 3840x2160: elsewhere nobody has seen the box */
    s_cmpk_eq_u32 s57, 2160
    s_cselect_b32 s39, s39, 0
    s_cmp_eq_u32 s39, 0
    s_cbranch_scc1 .LF_bx_end
    s_mov_b32 s103, 1                   /* the finder, .Lbx_image above; it comes back to .LF_bx_end */
    s_branch .Lbx_image
.LF_bx_end:
    v_mov_b32 v6, 0
    v_mov_b32 v7, s17
    v_mov_b32 v8, s18
    s_mov_b64 exec, 1
    global_store_dword v6, v7, s[0:1] offset:0xb0
    global_store_dword v6, v8, s[0:1] offset:0xb4
    s_waitcnt_vscnt null, 0             /* gfx10, as above */
    s_mov_b64 exec, -1
    v_mov_b32 v4, s36
    v_mov_b32 v5, s37
    v_mov_b32 v12, s38
    v_mov_b32 v13, 0
    s_mov_b64 exec, 1
.LF_r_store:
    global_store_dword v13, v12, s[0:1] offset:0x94
    global_store_dword v13, v4, s[0:1] offset:0xc0
    global_store_dword v13, v5, s[0:1] offset:0xc8
    s_waitcnt_vscnt null, 0
    s_endpgm

/* ---- the layer of the interface: is it good? Group (1, 0) -------------------------------- */
.Lu_look:
    s_mov_b64 exec, -1
    s_memrealtime s[102:103]
    s_load_dwordx2 s[60:61], s[0:1], 0x60 glc dlc   /* the copies of N's vectors, */
    s_load_dwordx2 s[62:63], s[0:1], 0x100 glc dlc  /* of those of N-1, */
    s_load_dword s64, s[0:1], 0xcc glc dlc
    s_load_dword s65, s[0:1], 0xc4 glc dlc
    s_load_dword s66, s[0:1], 0xd8 glc dlc
    s_and_b32 s68, s0, 0xffff0000       /* our scratch memory */
    s_add_u32 s69, s68, 0x2020000       /* where the copies of set 0 begin */
    s_or_b32 s70, s68, 0x5000           /* struct fg_copy: which copy is in which set */
    s_mov_b32 s71, s1
    s_load_dwordx2 s[72:73], s[70:71], 0x0 glc dlc
    s_mov_b32 s85, 0                    /* covered, asked for their colour, right, in the old mask, lost */
    s_mov_b32 s86, 0
    s_mov_b32 s87, 0
    s_mov_b32 s88, 0
    s_mov_b32 s89, 0
    s_mov_b32 s83, 0                    /* and changed since N-1 */
    s_mov_b32 s78, 0
    s_waitcnt lgkmcnt(0)
    s_lshr_b64 s[102:103], s[102:103], 16
    s_and_b32 s61, s61, 0xff
    s_and_b32 s63, s63, 0xff
    s_lshl_b64 s[60:61], s[60:61], 8
    s_lshl_b64 s[62:63], s[62:63], 8
    s_cmp_eq_u32 s60, s69
    s_cselect_b32 s74, s72, s73         /* token of N's copy */
    s_add_u32 s75, s74, 0xfffffff0
    s_xor_b32 s75, s75, 1               /* of the one before it: fg_copy_prev */
    s_add_u32 s60, s60, 0xf00000
    s_addc_u32 s61, s61, 0
    s_add_u32 s62, s62, 0xf00000
    s_addc_u32 s63, s63, 0
    s_load_dword s76, s[60:61], 0xfd200 glc dlc
    s_load_dword s77, s[62:63], 0xfd200 glc dlc
    s_mov_b32 s80, 0x8fe900
    s_load_dword s81, s[60:61], s80 glc dlc /* who cleared the hints of N */
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s77, s75
    s_cselect_b32 s84, 0x2000000, 0
    s_and_b32 s64, s64, 3
    s_cmp_eq_u32 s64, 2
    s_cbranch_scc1 .Lu_fill
    s_bitcmp1_b32 s100, 25
    s_cbranch_scc0 .Lu_tell
    s_sub_u32 s82, s101, s102
    s_sub_u32 s82, s82, 32              /* 20 ms more than the other groups ask for */
    s_cmpk_gt_u32 s82, 0x3df
    s_cbranch_scc1 .Lu_tell
    s_load_dwordx8 s[12:19], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[20:27], s[0:1], 0x20 glc dlc
    s_mov_b32 s90, 33
    v_mbcnt_lo_u32_b32 v0, -1, 0
    v_mbcnt_hi_u32_b32 v0, -1, v0
    v_mad_u32_u24 v2, v0, 60, 30        /* 64 columns, 60 apart; 32 rows, 67 apart */
    v_lshrrev_b32 v4, 3, v2
    v_and_b32 v5, 7, v2
    s_waitcnt lgkmcnt(0)
.Lu_row:
    v_mov_b32 v3, s90
    image_load v[8:11], v[2:3], s[4:11] dmask:0xf dim:SQ_RSRC_IMG_2D
    image_load v[12:14], v[2:3], s[12:19] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[16:18], v[2:3], s[20:27] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v22, 1, v2             /* the other three texels that the bit of the mask is about, for "gone" */
    v_mov_b32 v23, v3
    v_add_nc_u32 v25, 1, v3
    v_mov_b32 v24, v2
    v_mov_b32 v26, v22
    v_mov_b32 v27, v25
    image_load v28, v[22:23], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    image_load v29, v[24:25], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    image_load v30, v[26:27], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    s_lshr_b32 s91, s90, 2
    s_mul_i32 s91, s91, 480
    v_add_nc_u32 v6, s91, v4
    v_lshlrev_b32 v6, 2, v6
    global_load_dword v7, v6, s[62:63]
    s_and_b32 s91, s90, 3
    s_lshl_b32 s91, s91, 3
    v_add_nc_u32 v19, s91, v5
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32_e64 s[92:93], 0x3d808081, v11 /* 16/255 */
    s_bcnt1_i32_b64 s91, s[92:93]
    s_add_u32 s85, s85, s91
    /* Opaque and white, or opaque and black: then the picture is so too, whatever is behind it */
    v_max3_f32 v20, v8, v9, v10
    v_max3_f32 v21, v12, v13, v14
    v_cmp_lt_f32_e64 s[94:95], 0x3f7ae148, v11 /* 0.98 */
    v_cmp_lt_f32_e64 s[96:97], 0x3f59999a, v20 /* 0.85 */
    v_cmp_gt_f32_e64 s[98:99], 0x3dcccccd, v20 /* 0.1 */
    s_and_b64 s[96:97], s[96:97], s[94:95]
    s_and_b64 s[98:99], s[98:99], s[94:95]
    s_or_b64 s[94:95], s[96:97], s[98:99]
    s_bcnt1_i32_b64 s91, s[94:95]
    s_add_u32 s86, s86, s91
    v_cmp_lt_f32 vcc, 0x3ecccccd, v21   /* 0.4 */
    s_and_b64 s[96:97], s[96:97], vcc
    v_cmp_gt_f32 vcc, 0x3eb33333, v21   /* 0.35 */
    s_and_b64 s[98:99], s[98:99], vcc
    s_or_b64 s[94:95], s[96:97], s[98:99]
    s_bcnt1_i32_b64 s91, s[94:95]
    s_add_u32 s87, s87, s91
    /* In the mask of N-1, and gone, though the picture is the same there: half cleared, or it is that of the next frame already */
    v_lshrrev_b32 v7, v19, v7
    v_and_b32 v7, 1, v7
    v_cmp_ne_u32_e64 s[94:95], 0, v7
    s_cmp_lg_u32 s84, 0
    s_cselect_b64 s[94:95], s[94:95], 0
    s_bcnt1_i32_b64 s91, s[94:95]
    s_add_u32 s88, s88, s91
    v_sub_f32 v12, v12, v16
    v_sub_f32 v13, v13, v17
    v_sub_f32 v14, v14, v18
    v_add_f32_e64 v12, |v12|, |v13|
    v_add_f32_e64 v12, v12, |v14|
    v_cmp_gt_f32 vcc, 0x3c449ba6, v12   /* 0.012 */
    s_and_b64 vcc, vcc, s[94:95]
    v_max3_f32 v28, v28, v29, v30       /* the mask is a pixel wider to the left and above: the straight edge of the map on a line of this grid is not "gone" */
    v_max_f32 v28, v28, v11
    v_cmp_lt_f32_e64 s[92:93], 0x3d808081, v28
    s_andn2_b64 vcc, vcc, s[92:93]
    s_xor_b64 s[92:93], s[92:93], s[94:95]
    s_bcnt1_i32_b64 s91, s[92:93]
    s_add_u32 s83, s83, s91
    s_bcnt1_i32_b64 s91, vcc
    s_add_u32 s89, s89, s91
    s_add_u32 s90, s90, 67
    s_cmpk_lt_u32 s90, 0x870
    s_cbranch_scc1 .Lu_row
    s_cmpk_gt_u32 s85, 0x400             /* half of the screen: a film, a scope, a wheel of weapons. Not what the masks are for */
    s_cselect_b32 s78, 0x4000000, 0
    s_sub_u32 s91, s86, s87
    s_lshl_b32 s91, s91, 3
    s_cmp_gt_u32 s91, s86               /* more than one of 8 has the wrong colour. In 48251 passes of 28 Dec 2026 86 had a single wrong one, and those had holes */
    s_cselect_b32 s91, 0x8000000, 0
    s_or_b32 s78, s78, s91
    s_lshl_b32 s90, s89, 4
    s_cmp_gt_u32 s90, s88               /* more than one of 16 is lost: the stars and the money alone are as many */
    s_cselect_b32 s91, 0x10000000, 0
    s_cmp_gt_u32 s89, 4                 /* one or two may lie on the rim that the mask has and the layer has not */
    s_cselect_b32 s91, s91, 0
    s_or_b32 s78, s78, s91
    s_cmp_eq_u32 s78, 0
    s_cselect_b32 s76, s74, 0           /* good: from now on it is the mask of that copy */
    s_cbranch_scc0 .Lu_torn
    s_mov_b64 exec, 1
    v_mov_b32 v0, 0xfd200
    v_mov_b32 v1, s74
    global_store_dword v0, v1, s[60:61]
    s_cmp_lg_u32 s84, 0
    s_cselect_b32 s83, s83, 0
    s_cmp_gt_u32 s83, 40                /* a list that scrolls over the screen, a big window that comes in: too dear to follow. Not for the next frame */
    s_cselect_b32 s83, 0, s74
    v_mov_b32 v1, s83
    v_mov_b32 v0, 0x8fe900              /* and the other groups clear the hints of the next frame */
    global_store_dword v0, v1, s[62:63]
    s_waitcnt_vscnt null, 0
    s_mov_b64 exec, -1
    s_branch .Lu_made
.Lu_fill:                               /* the game may be drawing the next interface by now: only what was made with the frame */
    s_mov_b32 s78, 0x20000000
    s_cmp_eq_u32 s66, 1.0               /* else the older image is one of ours, with the interface of N in it */
    s_cselect_b32 s84, s84, 0
.Lu_made:
    s_cmp_eq_u32 s74, 0
    s_cbranch_scc1 .Lu_tell
    s_cmp_eq_u32 s76, s74
    s_cbranch_scc0 .Lu_tell
    s_or_b32 s78, s78, 0x1000000
    s_bitcmp1_b32 s100, 26
    s_cbranch_scc0 .Lu_tell
    s_cmp_lg_u32 s84, 0                 /* no mask of N-1: that of N, the interface hardly ever changes */
    s_cselect_b64 s[62:63], s[62:63], s[60:61]
    s_cselect_b32 s81, s81, 0
    s_or_b32 s65, s65, 2
    s_cmp_eq_u32 s81, s75               /* the pass of N-1 cleared them, and its mask is good */
    s_cselect_b32 s80, 16, 0
    s_or_b32 s65, s65, s80
.Lu_put:
    s_mov_b64 exec, 1
    v_mov_b32 v0, 0
    v_mov_b32 v1, s60
    v_mov_b32 v2, s61
    v_mov_b32 v3, s62
    v_mov_b32 v4, s63
    v_mov_b32 v5, s65
    global_store_dword v0, v1, s[0:1] offset:0x160
    global_store_dword v0, v2, s[0:1] offset:0x164
    global_store_dword v0, v3, s[0:1] offset:0x168
    global_store_dword v0, v4, s[0:1] offset:0x16c
    global_store_dword v0, v5, s[0:1] offset:0xc4
    s_waitcnt_vscnt null, 0
.Lu_tell:                               /* for the daemon */
    s_or_b32 s78, s78, s84
    s_lshl_b32 s86, s86, 12
    s_or_b32 s78, s78, s86
    s_or_b32 s78, s78, s85
    s_lshl_b32 s88, s88, 12
    s_or_b32 s88, s88, s87
    s_mov_b64 exec, 1
    v_mov_b32 v0, 0
    v_mov_b32 v1, s78
    v_mov_b32 v2, s88
    v_mov_b32 v3, s89
    v_mov_b32 v4, s102
    global_store_dword v0, v1, s[0:1] offset:0x170
    global_store_dword v0, v2, s[0:1] offset:0x174
    global_store_dword v0, v3, s[0:1] offset:0x178
    global_store_dword v0, v4, s[0:1] offset:0x17c
    s_waitcnt_vscnt null, 0
.Lu_end:
    s_endpgm
.Lu_torn:                               /* refused. When the colours are wrong or something is lost, the game was painting over its layer already as we read it. Then the mask of N-1 for both: the
                                         * interface hardly ever changes, and without one the counters appear a second time in a turn and the map gets holes. No hints */
    s_and_b32 s91, s78, 0x18000000
    s_cbranch_scc0 .Lu_tell
    s_cmp_eq_u32 s84, 0
    s_cbranch_scc1 .Lu_tell
    s_bitcmp1_b32 s100, 26
    s_cbranch_scc0 .Lu_tell
    s_mov_b64 s[60:61], s[62:63]
    s_or_b32 s65, s65, 2
    s_branch .Lu_put

/* ---- the mask: rows 1 to 68 of the groups --------------------------------------------------------------------- */
.Lu_mask:
    s_bitcmp1_b32 s100, 25
    s_cbranch_scc0 .Lu_end
    s_add_u32 s15, s15, -8
    s_memrealtime s[12:13]
    s_load_dword s18, s[0:1], 0xcc glc dlc
    s_load_dwordx2 s[16:17], s[0:1], 0x60 glc dlc
    s_load_dwordx2 s[24:25], s[0:1], 0x100 glc dlc
    s_waitcnt lgkmcnt(0)
    s_and_b32 s18, s18, 3
    s_cmp_eq_u32 s18, 2
    s_cbranch_scc1 .Lu_end
    s_lshr_b64 s[12:13], s[12:13], 16
    s_sub_u32 s12, s101, s12
    s_cmpk_gt_u32 s12, 0x3ff
    s_cbranch_scc1 .Lu_end
    s_and_b32 s17, s17, 0xff
    s_lshl_b64 s[16:17], s[16:17], 8
    s_add_u32 s16, s16, 0xf00000
    s_addc_u32 s17, s17, 0
    s_and_b32 s25, s25, 0xff
    s_lshl_b64 s[24:25], s[24:25], 8
    s_add_u32 s24, s24, 0xf00000        /* the mask of N-1 */
    s_addc_u32 s25, s25, 0
    s_cmp_lt_i32 s15, 0
    s_cbranch_scc1 .Lg_extra
    v_add_nc_u32 v0, s14, v0            /* word 0..479 */
    v_add_nc_u32 v1, s15, v1            /* row 0..543, and there are 540 */
    v_cmp_gt_u32 vcc, 0x21c, v1
    s_and_b64 exec, exec, vcc
    s_cbranch_execz .Lu_end
    v_lshlrev_b32 v2, 3, v0
    v_lshlrev_b32 v3, 2, v1
    v_add_nc_u32 v2, 8, v2
    s_mov_b32 s20, 0x3d808081           /* 16/255 */
    s_mov_b32 s21, 5
.Lu_line:                               /* five rows of nine texels, from right to left; v5 = the row above */
    image_load v8, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v9, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v10, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v11, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v12, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v13, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v14, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v15, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v16, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v3, 1, v3
    v_add_nc_u32 v2, 8, v2
    s_waitcnt vmcnt(0)
    v_sub_nc_u32 v8, s20, v8
    v_alignbit_b32 v6, v6, v8, 31
    v_sub_nc_u32 v9, s20, v9
    v_alignbit_b32 v6, v6, v9, 31
    v_sub_nc_u32 v10, s20, v10
    v_alignbit_b32 v6, v6, v10, 31
    v_sub_nc_u32 v11, s20, v11
    v_alignbit_b32 v6, v6, v11, 31
    v_sub_nc_u32 v12, s20, v12
    v_alignbit_b32 v6, v6, v12, 31
    v_sub_nc_u32 v13, s20, v13
    v_alignbit_b32 v6, v6, v13, 31
    v_sub_nc_u32 v14, s20, v14
    v_alignbit_b32 v6, v6, v14, 31
    v_sub_nc_u32 v15, s20, v15
    v_alignbit_b32 v6, v6, v15, 31
    v_sub_nc_u32 v16, s20, v16
    v_alignbit_b32 v6, v6, v16, 31
    v_lshrrev_b32 v7, 1, v6
    v_or_b32 v6, v6, v7
    v_or_b32 v5, v5, v6                 /* 8 bits of it: one of the four texels */
    v_alignbit_b32 v4, v5, v4, 8        /* in from above; the first row goes out again */
    v_mov_b32 v5, v6
    s_sub_u32 s21, s21, 1
    s_cmp_lg_u32 s21, 0
    s_cbranch_scc1 .Lu_line
    /* The inside of the map has no holes, x 80 .. 647, y 1776 .. 2095 of its frame at 64 .. 667, 1768 .. 2103: where three quarters of the words of a group are nearly full, all of them are. A layer that the game
     * has begun to clear showed the street through the map in black dots */
    s_sub_u32 s22, s15, 440
    s_cmpk_lt_u32 s22, 88
    s_cbranch_scc0 .Lu_no_map
    v_sub_nc_u32 v5, v0, 10
    v_cmp_gt_u32_e64 s[26:27], 71, v5
    v_subrev_nc_u32 v5, 444, v1
    v_cmp_gt_u32 vcc, 80, v5
    s_and_b64 s[26:27], s[26:27], vcc
    v_bcnt_u32_b32 v5, v4, 0
    v_cmp_le_u32 vcc, 24, v5
    s_and_b64 vcc, vcc, s[26:27]
    s_bcnt1_i32_b64 s22, vcc
    s_bcnt1_i32_b64 s23, s[26:27]
    s_lshl_b32 s22, s22, 2
    s_mul_i32 s23, s23, 3
    s_cmp_ge_u32 s22, s23
    s_cselect_b64 vcc, s[26:27], 0
    v_cndmask_b32_e64 v4, v4, -1, vcc
.Lu_no_map:
    v_mad_u32_u24 v5, v1, 0x1e0, v0
    v_lshlrev_b32 v5, 2, v5
    global_store_dword v5, v4, s[16:17]

/* ---- did the interface in these 64x32 pixels move since N-1? ---------------------------------------------------------- */
.Lu_moved:
    s_cmp_eq_u32 s24, s16               /* no copies of N-1 */
    s_cbranch_scc1 .Lu_done
    v_lshrrev_b32 v6, 1, v1
    v_mad_u32_u24 v6, v6, 0x1e0, v0
    v_lshlrev_b32 v6, 2, v6
    v_add_nc_u32 v6, 0x880000, v6       /* the hint of its block */
    v_mov_b32 v7, 0
    global_store_dword v6, v7, s[24:25] /* those of the next frame, which lie with the mask of N-1: none yet */
    s_lshr_b32 s59, s15, 4
    s_mul_i32 s59, s59, 240
    s_lshr_b32 s43, s14, 1
    s_add_u32 s59, s59, s43
    s_lshr_b32 s43, s15, 2
    s_and_b32 s43, s43, 2
    s_add_u32 s59, s59, s43
    s_add_u32 s59, s59, 0xfd400         /* the half word of the tile */
    v_mov_b32 v8, s59
    global_store_short v8, v7, s[24:25]
    global_load_dword v7, v5, s[24:25]
    s_cmpk_gt_u32 s15, 0x20f             /* the last rows reach over the edge of the screen: no interface there */
    s_cbranch_scc1 .Lu_done
    s_waitcnt vmcnt(0)
    v_cmp_ne_u32_e64 s[26:27], 0, v4
    s_cmp_eq_u64 s[26:27], 0
    s_cbranch_scc1 .Lh_crown            /* no interface here: is it a crown of leaves? */
    v_cmp_ne_u32 vcc, v4, v7
    s_cmp_eq_u64 vcc, 0
    s_cbranch_scc1 .Lu_done             /* it stands still, as nearly all of it does */
    s_mov_b32 s45, 0x8fe900
    s_load_dword s43, s[16:17], s45 glc dlc
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s43, 0                 /* too much of it moved a frame ago */
    s_cbranch_scc1 .Lu_done
    /* What it looks like: 256 bits of the mask of N, from 32 pixels left of the tile to 32 right of it, 16 above to 16 below; 8 apart across, 4 down, and
     * every row 5 further to the side, every four of a row 0 to 3 further down, so that every edge is known to a pixel or two. The mask of the neighbours is not ready: from the layer */
    s_load_dwordx8 s[64:71], s[0:1], 0x00 glc dlc
    s_load_dwordx8 s[72:79], s[0:1], 0x20 glc dlc
    s_load_dwordx8 s[80:87], s[0:1], 0x60 glc dlc
    s_load_dwordx2 s[88:89], s[0:1], 0x80 glc dlc
    s_load_dword s18, s[0:1], 0xcc glc dlc
    s_load_dword s19, s[0:1], 0xdc glc dlc
    v_and_b32 v21, 7, v0
    v_and_b32 v22, 7, v1
    v_lshl_add_u32 v21, v22, 3, v21     /* number of the lane */
    v_lshrrev_b32 v22, 4, v21
    v_and_b32 v21, 15, v21              /* one of 16 columns, of 4 rows */
    s_lshl_b32 s31, s14, 3
    s_sub_u32 s31, s31, 32
    s_lshl_b32 s29, s15, 2
    s_sub_u32 s29, s29, 16
    v_mov_b32 v30, 0
    s_mov_b32 s33, 0
    s_mov_b32 s49, 0
    s_mov_b32 s60, 0x0ff00ff0           /* the 8 columns of the tile itself */
    s_mov_b32 s61, s60
    s_mov_b32 s30, 0
    s_mov_b32 s95, 0
.Lu_look_at:
    v_lshl_add_u32 v23, s30, 2, v22
    v_lshl_add_u32 v24, v23, 2, v23
    v_and_b32 v24, 7, v24
    v_lshl_add_u32 v24, v21, 3, v24
    v_add_nc_u32 v2, s31, v24
    v_lshrrev_b32 v24, 2, v21
    v_mad_u32_u24 v24, v23, 3, v24
    v_and_b32 v24, 3, v24
    v_lshl_add_u32 v3, v23, 2, v24
    v_add_nc_u32 v3, s29, v3
    image_load v8, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, 1, v2
    image_load v9, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v3, 1, v3
    image_load v10, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, -1, v2
    image_load v11, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_sub_nc_u32 v12, 0xeff, v2         /* the same place on the other side of the middle of the screen */
    v_sub_nc_u32 v13, 0x870, v3
    image_load v12, v[12:13], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_max3_f32 v8, v8, v9, v10
    v_max_f32 v8, v8, v11
    v_cmp_lt_f32 vcc, s20, v8
    s_bcnt1_i32_b64 s43, vcc
    s_add_u32 s33, s33, s43
    v_cmp_lt_f32_e64 s[96:97], s20, v12
    s_xor_b64 s[96:97], s[96:97], vcc
    s_bcnt1_i32_b64 s43, s[96:97]
    s_add_u32 s95, s95, s43             /* places that are not the same there */
    s_and_b64 s[46:47], vcc, s[60:61]
    s_bcnt1_i32_b64 s43, s[46:47]
    s_lshl_b32 s49, s49, 8
    s_or_b32 s49, s49, s43
    v_cndmask_b32_e64 v8, 0, 1, vcc
    v_lshl_or_b32 v30, v8, s30, v30     /* bit 0 to 3: its rows 0-3, 4-7, 8-11, 12-15 */
    s_add_u32 s30, s30, 1
    s_cmp_lt_u32 s30, 4
    s_cbranch_scc1 .Lu_look_at
    /* What is the same on both sides of the middle is a reticle: a ring, a cross, brackets. When it opens or closes, every piece of it goes another
     * way, and moved one by one they would bend it: it stays whole, as N has it. Half of the places may differ, its edges do; words differ in nearly all */
    s_lshl_b32 s95, s95, 1
    s_sub_u32 s95, s95, s33
    s_sub_u32 s43, 0x100, s33
    s_min_u32 s33, s33, s43             /* a flat place says nothing */
    s_bfe_u32 s43, s49, 0x80010         /* and the same of the tile alone, for the third look */
    s_bfe_u32 s49, s49, 0x80008
    s_add_u32 s49, s49, s43
    s_sub_u32 s43, 64, s49
    s_min_u32 s49, s49, s43
    s_waitcnt lgkmcnt(0)
    s_cmp_le_i32 s95, 0
    s_cbranch_scc1 .Lu_done
    /* THREE LOOKS. 1: up to 64 pixels to the side, 32 up and down. 2: the same round the motion that the game gives to what is behind (a pin far away in a
     * turn), if that is large. 3: near, and the 64x32 alone: two icons that pass each other */
    s_mov_b64 s[34:35], -1              /* which of the 64 fours of bits count */
    s_mov_b64 s[36:37], 0               /* middle of the search, in words */
    s_mov_b32 s58, 1
    s_mov_b32 s44, -1                   /* the four before the first, and behind the last */
    s_mov_b32 s48, 64
.Lu_try:
    s_add_u32 s39, s14, s36
    s_sub_u32 s39, s39, 12              /* word of the first bit, 8 words to the left */
    s_sub_u32 s60, s36, 8
    s_lshl_b32 s60, s60, 3
    s_add_u32 s60, s60, 0x400
    v_mov_b32 v31, -1
    s_mov_b32 s38, 0
.Lu_batch:                              /* 64 lanes = 16 x 4 words of the mask of N-1 to begin at, and in every word 32 places at once: v40 to v47 count, bit by bit,
                                         * for each of them how many of the bits of N are not there */
    s_add_u32 s61, s37, s38
    s_sub_u32 s61, s61, 8
    s_add_u32 s40, s15, s61
    s_sub_u32 s40, s40, 4
    s_lshl_b32 s61, s61, 2
    s_add_u32 s61, s61, 0x400
    v_mov_b32 v40, 0
    v_mov_b32 v41, 0
    v_mov_b32 v42, 0
    v_mov_b32 v43, 0
    v_mov_b32 v44, 0
    v_mov_b32 v45, 0
    v_mov_b32 v46, 0
    v_mov_b32 v47, 0
    s_mov_b32 s41, s44
.Lu_four:
    s_lshr_b32 s43, s41, 2
    s_mul_i32 s43, s43, 3
    s_add_u32 s43, s43, s41
    s_and_b32 s43, s43, 3
    s_lshl_b32 s43, s43, 3              /* bits of the rows that they lie further down */
    v_alignbit_b32 v8, v24, v16, s43
    v_alignbit_b32 v9, v25, v17, s43
    v_alignbit_b32 v10, v26, v18, s43
    v_alignbit_b32 v11, v27, v19, s43
    v_alignbit_b32 v12, v28, v20, s43
    s_add_u32 s43, s41, 1               /* the words of the next four are fetched while these are counted */
    s_lshr_b32 s42, s43, 2
    s_and_b32 s43, s43, 3
    s_lshl_b32 s43, s43, 2
    s_add_u32 s43, s43, s39
    s_add_u32 s42, s42, s40
    v_add_nc_u32 v2, s43, v21
    v_add_nc_u32 v3, s42, v22
    v_med3_i32 v2, v2, 0, 0x1db         /* never outside of the mask */
    v_med3_i32 v3, v3, 0, 0x21b
    v_mad_u32_u24 v2, v3, 0x1e0, v2
    v_lshlrev_b32 v2, 2, v2
    global_load_dwordx4 v[16:19], v2, s[24:25]
    global_load_dword v20, v2, s[24:25] offset:16
    global_load_dwordx4 v[24:27], v2, s[24:25] offset:1920 /* the row below */
    global_load_dword v28, v2, s[24:25] offset:1936
    s_cmp_eq_u32 s41, s44
    s_cbranch_scc1 .Lu_four_next
    s_bitcmp1_b64 s[34:35], s41
    s_cbranch_scc0 .Lu_four_next
    s_lshr_b32 s43, s41, 2
    s_mul_i32 s45, s43, 5
    s_and_b32 s45, s45, 7               /* so far to the side */
    s_sub_u32 s46, 8, s45
    s_lshr_b32 s47, 0xff, s45
    s_mul_i32 s47, s47, 0x1010101
    s_lshr_b32 s43, s41, 4
    v_lshrrev_b32 v3, s43, v30
    v_and_b32 v3, 1, v3
    v_cmp_ne_u32_e64 s[50:51], 0, v3
    s_and_b32 s43, s41, 15
    s_lshl_b32 s43, s43, 2
    s_lshr_b64 s[50:51], s[50:51], s43
    s_bfe_i32 s52, s50, 0x10000
    v_lshrrev_b32 v8, s45, v8
    v_lshlrev_b32 v13, s46, v9
    v_bfi_b32 v8, s47, v8, v13
    v_xor_b32 v8, s52, v8
    s_bfe_i32 s52, s50, 0x10001
    v_lshrrev_b32 v9, s45, v9
    v_lshlrev_b32 v13, s46, v10
    v_bfi_b32 v9, s47, v9, v13
    v_xor_b32 v9, s52, v9
    s_bfe_i32 s52, s50, 0x10002
    v_lshrrev_b32 v10, s45, v10
    v_lshlrev_b32 v13, s46, v11
    v_bfi_b32 v10, s47, v10, v13
    v_xor_b32 v10, s52, v10
    s_bfe_i32 s52, s50, 0x10003
    v_lshrrev_b32 v11, s45, v11
    v_lshlrev_b32 v13, s46, v12
    v_bfi_b32 v11, s47, v11, v13
    v_xor_b32 v11, s52, v11
    v_xor_b32 v13, v8, v9
    v_bfi_b32 v12, v13, v40, v8
    v_xor_b32 v40, v13, v40
    v_xor_b32 v13, v10, v11
    v_bfi_b32 v14, v13, v40, v10
    v_xor_b32 v40, v13, v40
    v_xor_b32 v13, v12, v14
    v_bfi_b32 v15, v13, v41, v12
    v_xor_b32 v41, v13, v41
    v_and_b32 v13, v42, v15
    v_xor_b32 v42, v42, v15
    v_and_b32 v15, v43, v13
    v_xor_b32 v43, v43, v13
    v_and_b32 v13, v44, v15
    v_xor_b32 v44, v44, v15
    v_and_b32 v15, v45, v13
    v_xor_b32 v45, v45, v13
    v_and_b32 v13, v46, v15
    v_xor_b32 v46, v46, v15
    v_xor_b32 v47, v47, v13
.Lu_four_next:
    s_waitcnt vmcnt(0)
    s_add_u32 s41, s41, 1
    s_cmp_lt_i32 s41, s48
    s_cbranch_scc1 .Lu_four
    v_mov_b32 v8, -1                    /* the places with the fewest, and how few */
    v_mov_b32 v9, 0
    v_and_b32 v10, v8, v47
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v46
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v45
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v44
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v43
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v42
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v41
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_and_b32 v10, v8, v40
    v_xor_b32 v10, v10, v8
    v_cmp_eq_u32 vcc, 0, v10
    v_cndmask_b32 v8, v10, v8, vcc
    v_add_co_ci_u32_e32 v9, vcc, v9, v9, vcc
    v_ffbl_b32 v10, v8                  /* of several the first */
    v_lshrrev_b32 v11, 3, v10
    v_and_b32 v10, 7, v10
    v_lshl_add_u32 v10, v21, 3, v10
    v_add_nc_u32 v10, s60, v10          /* where it was in N-1, seen from N, + 1024 */
    v_lshl_add_u32 v11, v22, 2, v11
    v_add_nc_u32 v11, s61, v11
    s_movk_i32 s43, 0x400
    v_lshlrev_b32 v9, 16, v9
    v_sad_u32 v9, v10, s43, v9          /* of equals the nearest */
    v_sad_u32 v9, v11, s43, v9
    v_cmp_lt_u32 vcc, v9, v31
    v_cndmask_b32 v31, v31, v9, vcc
    v_cndmask_b32 v32, v32, v10, vcc
    v_cndmask_b32 v33, v33, v11, vcc
    s_add_u32 s38, s38, 4
    s_cmp_lt_u32 s38, 16
    s_cbranch_scc1 .Lu_batch
    s_mov_b32 s56, -1
    s_mov_b32 s43, 63
.Lu_least:
    v_readlane_b32 s42, v31, s43
    s_cmp_lt_u32 s42, s56
    s_cselect_b32 s56, s42, s56
    s_cselect_b32 s57, s43, s57
    s_sub_u32 s43, s43, 1
    s_cmp_lt_u32 s43, 64
    s_cbranch_scc1 .Lu_least
    v_readlane_b32 s54, v32, s57        /* the place, */
    v_readlane_b32 s55, v33, s57
    s_and_b32 s57, s56, 0xffff          /* how far, */
    s_lshr_b32 s56, s56, 16             /* bits that were not there */
    s_mul_i32 s43, s56, 12
    s_cmp_eq_u32 s57, 0
    s_cbranch_scc1 .Lu_stands
    s_sub_u32 s54, s54, 0x400
    s_sub_u32 s55, s55, 0x400
    s_cmp_eq_u32 s58, 3
    s_cbranch_scc1 .Lu_near
    s_cmp_gt_u32 s43, s33               /* one of 12 may have changed: a digit */
    s_cbranch_scc1 .Lu_next
    s_cmp_lt_u32 s33, 32                /* too little to look at */
    s_cbranch_scc1 .Lu_next
    s_branch .Lu_colour
.Lu_near:
    s_cmp_lg_u32 s56, 0
    s_cbranch_scc1 .Lu_done
    s_cmp_gt_u32 s57, 32
    s_cbranch_scc1 .Lu_done
    s_cmp_lt_u32 s49, 16
    s_cbranch_scc1 .Lu_done
.Lu_colour:                             /* The same thing, not only the same shape: in the middle of the words. Nearly all white letters with black rims have the same mask
                                         * a little further on, and so has the map; the colours tell whether something went, and that way */
    v_lshlrev_b32 v2, 3, v0
    v_add_nc_u32 v2, 3, v2
    v_lshlrev_b32 v3, 2, v1
    v_add_nc_u32 v3, 1, v3
    image_load v[8:10], v[2:3], s[64:71] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[14:16], v[2:3], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_and_b32 v7, 0x800, v4             /* bit 3 + 8 */
    v_cmp_ne_u32_e64 s[50:51], 0, v7
    s_waitcnt vmcnt(0)
    v_sub_f32 v14, v8, v14
    v_sub_f32 v15, v9, v15
    v_sub_f32 v16, v10, v16
    v_add_f32_e64 v14, |v14|, |v15|     /* cost of standing still */
    v_add_f32_e64 v14, v14, |v16|
    s_movk_i32 s60, -1000                /* the best of 3x3 places, a pixel around what the mask said, the middle first */
    s_mov_b32 s59, 0
.Lu_fine:
    s_lshl_b32 s43, s59, 1
    s_lshr_b32 s42, 0x9249, s43
    s_and_b32 s42, s42, 3
    s_add_u32 s46, s54, s42
    s_add_u32 s46, s46, -1
    s_lshr_b32 s42, 0xa95, s43
    s_and_b32 s42, s42, 3
    s_add_u32 s47, s55, s42
    s_add_u32 s47, s47, -1
    v_add_nc_u32 v16, s46, v2
    v_add_nc_u32 v17, s47, v3
    image_load v[11:13], v[16:17], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v11, v8, v11
    v_sub_f32 v12, v9, v12
    v_sub_f32 v13, v10, v13
    v_add_f32_e64 v11, |v11|, |v12|     /* and of going there */
    v_add_f32_e64 v11, v11, |v13|
    v_cmp_lt_f32 vcc, 0.25, v11
    s_and_b64 vcc, vcc, s[50:51]
    s_bcnt1_i32_b64 s42, vcc            /* something else */
    v_sub_f32 v11, v14, v11
    v_cmp_lt_f32 vcc, 0x3dcccccd, v11   /* 0.1 */
    s_and_b64 vcc, vcc, s[50:51]
    s_mov_b64 s[92:93], vcc
    s_bcnt1_i32_b64 s43, vcc            /* it went */
    v_cmp_gt_f32 vcc, 0xbdcccccd, v11
    s_and_b64 vcc, vcc, s[50:51]
    s_bcnt1_i32_b64 s45, vcc            /* it stands */
    s_sub_u32 s61, s43, s45
    s_sub_u32 s61, s61, s42
    s_cmp_gt_i32 s61, s60
    s_cselect_b32 s60, s61, s60
    s_cselect_b32 s36, s46, s36
    s_cselect_b32 s37, s47, s37
    s_cselect_b32 s38, s42, s38
    s_cselect_b32 s39, s43, s39
    s_cselect_b32 s40, s45, s40
    s_cselect_b64 s[90:91], s[92:93], s[90:91]
    s_add_u32 s59, s59, 1
    s_cmp_lt_u32 s59, 9
    s_cbranch_scc1 .Lu_fine
    s_mov_b64 s[54:55], s[36:37]
    s_bcnt1_i32_b64 s43, s[50:51]
    s_lshl_b32 s38, s38, 1
    s_cmp_gt_u32 s38, s43               /* half of them are something else */
    s_cbranch_scc1 .Lu_next
    s_lshl_b32 s40, s40, 2
    s_max_u32 s40, s40, 3
    s_cmp_gt_u32 s39, s40               /* more than 3 went, and four times as many as stand */
    s_cbranch_scc0 .Lu_next
    /* Found. The way from N to the moment of this picture, t: 1 - t of it, whole pixels */
    s_and_b32 s18, s18, 3
    s_cmp_eq_u32 s18, 3                 /* t as in fg_inter.s */
    s_cselect_b32 s43, 0x3f2aaaab, 0.5
    s_cmp_eq_u32 s19, 0
    s_cselect_b32 s19, s43, s19
    v_sub_f32 v8, 1.0, s19
    v_cvt_f32_i32 v9, s54
    v_cvt_f32_i32 v10, s55
    v_mul_f32 v9, v9, v8
    v_mul_f32 v10, v10, v8
    v_cvt_rpi_i32_f32 v9, v9
    v_cvt_rpi_i32_f32 v10, v10
    s_movk_i32 s42, -127
    s_movk_i32 s43, 127
    v_mov_b32 v11, s54
    v_mov_b32 v12, s55
    v_med3_i32 v11, v11, s42, s43
    v_med3_i32 v12, v12, s42, s43
    v_med3_i32 v9, v9, s42, s43         /* the same in every lane */
    v_med3_i32 v10, v10, s42, s43
    v_readfirstlane_b32 s54, v9
    v_readfirstlane_b32 s55, v10
    s_or_b32 s43, s54, s55
    s_cbranch_scc0 .Lu_done
    s_add_u32 s43, s55, 63
    s_cmpk_gt_u32 s43, 126               /* further than the tiles below reach */
    s_cbranch_scc1 .Lu_done
    v_and_b32 v7, 7, v0                 /* which tiles does the thing that went touch, or come near to, before or after? The others may have a way of their own */
    v_lshlrev_b32 v7, 3, v7
    v_add_nc_u32 v8, s54, v7
    v_max_i32 v2, v7, v8
    v_min_i32 v7, v7, v8
    v_cmp_lt_i32 vcc, 48, v2
    s_and_b64 vcc, vcc, s[90:91]
    s_cselect_b32 s46, 6, 2             /* right and this column */
    v_cmp_gt_i32 vcc, 8, v7
    s_and_b64 vcc, vcc, s[90:91]
    s_cselect_b32 s47, 1, 0             /* left */
    s_or_b32 s46, s46, s47
    v_and_b32 v7, 7, v1
    v_lshlrev_b32 v7, 2, v7
    v_add_nc_u32 v8, s55, v7
    v_max_i32 v2, v7, v8
    v_min_i32 v7, v7, v8
    v_cmp_lt_i32 vcc, 24, v2
    s_and_b64 vcc, vcc, s[90:91]
    s_cselect_b32 s47, 0x110, 16        /* below and this row */
    v_cmp_gt_i32 vcc, 4, v7
    s_and_b64 vcc, vcc, s[90:91]
    s_cselect_b32 s45, 1, 0             /* above */
    s_or_b32 s47, s47, s45
    s_mul_i32 s46, s46, s47
    s_add_u32 s42, s54, 64              /* 3x3 tiles around the middle of its way */
    s_ashr_i32 s42, s42, 7
    s_lshr_b32 s43, s14, 3
    s_add_u32 s42, s42, s43
    s_add_u32 s42, s42, -1
    s_add_u32 s43, s55, 32
    s_ashr_i32 s43, s43, 6
    s_or_b32 s45, s42, s43
    s_cselect_b32 s46, 0x777, s46       /* a long way: all of them */
    s_lshr_b32 s45, s15, 3
    s_add_u32 s43, s43, s45
    s_add_u32 s43, s43, -1
    v_and_b32 v11, 0xff, v11            /* for the tiles */
    v_lshl_or_b32 v12, v12, 8, v11
    v_and_b32 v2, 3, v21
    v_add_nc_u32 v2, s42, v2
    v_med3_i32 v2, v2, 0, 59
    v_lshrrev_b32 v3, 2, v21
    v_add_nc_u32 v3, s43, v3
    v_med3_i32 v3, v3, 0, 0x43
    v_and_b32 v7, 1, v3
    v_lshrrev_b32 v3, 1, v3
    v_mul_u32_u24 v3, 240, v3
    v_lshl_add_u32 v2, v2, 2, v3
    v_lshl_add_u32 v2, v7, 1, v2
    v_add_nc_u32 v2, 0xfd400, v2
    s_waitcnt_vscnt null, 0
    s_mov_b32 s47, 0
    s_mov_b64 exec, s[46:47]
    global_store_short v2, v12, s[16:17]
    s_waitcnt_vscnt null, 0
    v_mov_b32 v3, 0
    s_mov_b64 exec, s[26:27]
    v_add_nc_u32 v11, 128, v10
    v_lshlrev_b32 v11, 8, v11
    v_add3_u32 v11, v11, v9, 128
    global_store_short v6, v11, s[16:17] offset:2
    v_lshl_add_u32 v7, v0, 3, s54       /* where the 8x4 pixels arrive: up to four blocks */
    v_lshl_add_u32 v8, v1, 2, s55
    s_mov_b32 s43, 0
.Lu_corner:
    s_and_b32 s42, s43, 7
    v_add_nc_u32 v2, s42, v7
    s_lshr_b32 s42, s43, 3
    v_add_nc_u32 v3, s42, v8
    v_med3_i32 v2, v2, 0, 0xeff
    v_med3_i32 v3, v3, 0, 0x86f
    v_lshrrev_b32 v2, 3, v2
    v_lshrrev_b32 v3, 3, v3
    v_mad_u32_u24 v2, v3, 0x1e0, v2
    v_lshlrev_b32 v2, 2, v2
    v_add_nc_u32 v2, 0x880000, v2
    global_store_short v2, v11, s[16:17]
    s_xor_b32 s43, s43, 7               /* (0, 0), (7, 0), (0, 3), (7, 3) */
    s_and_b32 s42, s43, 7
    s_cbranch_scc1 .Lu_corner
    s_add_u32 s43, s43, 24
    s_cmp_lt_u32 s43, 48
    s_cbranch_scc1 .Lu_corner
.Lu_done:
    s_waitcnt vmcnt(0)
    s_waitcnt_vscnt null, 0
    s_and_b32 s43, s15, 0x80000008      /* every other row, and none of row 0 (.Lg_extra) */
    s_cbranch_scc1 .Lu_end

/* ---- what comes from far away: near things that go farther in half a picture than the 64 probes of .Lnew look ------------------------------------------
 * A bar before a window, a pole, a signal, a door: the block where they are at t asks around itself, and they are 80 to 200 texels away in N. So the wall
 * behind was shown and the bar was gone in every image of ours. Here every tile of 64x64 pixels looks as far as 192 texels to each side and 84 up and down for what arrives in it
 * at t, the nearest of it, and then tries it at 64 places of its own as the big shader will do: only if some of them see something nearer that way
 * than with their own vector, the tile gets a hint. One half word each, 60 a row, at the mask + 0x8fe9a0: x and y of the vector in steps of 4 texels, 8 bits and 7,
 * with sign. 0 = nothing, as nearly always. Bit 15: the second kind, only near the border of the screen. What has left it in N: a pole or a car that goes by
 * is still there at t, and only N-1 has it. Its next vector is not known, so from the last one, V, and from how much that changes across a texel, g: what goes
 * straight on through space at one pace is after x pictures, as long as the last one, V x / (1 + g (1 + x)) away. The hint is then its way from N-1 to t, over t */
.Lz_far:
    v_mov_b32 v2, v2                    /* a VALU between the reads and EXEC: gfx1013 hazard */
    s_mov_b64 exec, -1
    s_load_dwordx8 s[64:71], s[0:1], 0x60 glc dlc /* vectors and depth of N */
    s_load_dwordx8 s[72:79], s[0:1], 0xe0 glc dlc
    s_load_dwordx8 s[80:87], s[0:1], 0x60 glc dlc
    s_load_dwordx8 s[24:31], s[0:1], 0xe0 glc dlc
    s_load_dwordx2 s[88:89], s[0:1], 0x80 glc dlc
    s_load_dword s90, s[0:1], 0xdc glc dlc
    v_mbcnt_lo_u32_b32 v0, -1, 0
    v_mbcnt_hi_u32_b32 v0, -1, v0
    v_and_b32 v1, 7, v0                 /* column */
    v_lshrrev_b32 v0, 3, v0             /* row */
    s_waitcnt lgkmcnt(0)
    s_cmp_eq_u32 s90, 0
    s_cselect_b32 s90, 0.5, s90
    v_sub_f32_e64 v2, 1.0, s90
    v_readfirstlane_b32 s90, v2         /* a = 1 - t */
    v_cvt_f32_u32 v4, s88
    v_cvt_f32_u32 v5, s89
    v_mul_f32 v4, 0x3c888889, v4        /* a tile in texels: / 60 */
    v_mul_f32 v5, 0x3cf2b9d6, v5        /* 64 / 2160 */
    s_lshr_b32 s43, s14, 3
    s_lshr_b32 s44, s15, 4
    v_cvt_f32_u32 v6, s43
    v_cvt_f32_u32 v7, s44
    v_add_f32 v6, 0.5, v6
    v_add_f32 v7, 0.5, v7
    v_mul_f32 v6, v6, v4                /* its middle */
    v_mul_f32 v7, v7, v5
    v_mov_b32 v9, 0x41000000            /* 8 texels around it too */
    v_fma_f32 v8, 0.5, v4, v9
    v_fmac_f32_e32 v9, 0.5, v5
    v_lshl_add_u32 v10, v0, 2, v0       /* 24 apart, every row 7.5 further to the side, */
    v_and_b32 v10, 15, v10
    v_lshl_add_u32 v10, v1, 4, v10
    v_cvt_f32_u32 v10, v10
    v_mul_f32 v10, 0x3fc00000, v10
    v_add_f32 v10, v10, v6
    v_add_f32 v10, 0xc3400000, v10
    v_mul_u32_u24 v11, 24, v0           /*   rows 24 apart */
    v_cvt_f32_u32 v11, v11
    v_add_f32 v11, v11, v7
    v_add_f32 v11, 0xc2a80000, v11
    s_mov_b32 s91, s90                  /* from N to t */
    s_mov_b32 s52, 1.0
    s_mov_b32 s92, 0
    s_mov_b32 s93, 0x41800000           /* more than 16 texels: closer by, the big shader finds it. With 24 the elbow of an arm that swings came out in dashes */
    s_mov_b64 s[94:95], -1
    s_mov_b32 s60, 0                    /* the hint, */
    s_mov_b32 s63, 2                    /*   and how many places had something of it: three at least, and more than with the kind before */
.Lz_kind:
    v_mov_b32 v12, 0                    /* the nearest, */
    v_mov_b32 v13, 0                    /*   and its vector */
    v_mov_b32 v14, 0
    s_mov_b32 s45, 2
.Lz_round:
    v_cvt_flr_i32_f32 v16, v10
    v_cvt_flr_i32_f32 v17, v11
    image_load v[18:19], v[16:17], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v20, v[16:17], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_cmp_eq_u32 s92, 0
    s_cbranch_scc1 .Lz_as_it_is
    v_add_nc_u32 v16, 12, v16
    image_load v24, v[16:17], s[64:71] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v25, v[16:17], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v16, -24, v16
    image_load v22, v[16:17], s[64:71] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v23, v[16:17], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v25, v25, v20             /* the same thing 12 texels on, or 12 back? */
    v_sub_f32 v23, v23, v20
    v_mul_f32 v26, 0x3d4ccccd, v20
    v_sub_f32 v24, v24, v18
    v_sub_f32 v22, v18, v22
    v_cmp_ge_f32_e64 vcc, v26, |v23|
    v_cndmask_b32 v22, 0, v22, vcc
    v_cmp_ge_f32_e64 vcc, v26, |v25|
    v_cndmask_b32 v24, v22, v24, vcc
    v_mul_f32 v24, 0x3daaaaab, v24      /* 1 / 12 */
    v_fma_f32 v22, s52, v24, v24
    v_fma_f32 v23, s53, v24, v24
    v_add_f32 v22, 1.0, v22
    v_add_f32 v23, 1.0, v23
    v_max_f32 v22, 0.5, v22
    v_max_f32 v23, 0.5, v23
    v_rcp_f32 v22, v22
    v_rcp_f32 v23, v23
    v_mul_f32 v18, s52, v18
    v_mul_f32 v19, s52, v19
    v_fma_f32 v24, -v18, v22, v10       /* its place in N: off the screen */
    v_fma_f32 v25, -v19, v22, v11
    v_mul_f32 v18, v18, v23             /* its way to t */
    v_mul_f32 v19, v19, v23
    v_cvt_flr_i32_f32 v24, v24
    v_cvt_flr_i32_f32 v25, v25
    v_cmp_le_u32_e64 s[94:95], s88, v24
    v_cmp_le_u32 vcc, s89, v25
    s_or_b64 s[94:95], s[94:95], vcc
.Lz_as_it_is:
    s_waitcnt vmcnt(0)
    v_fma_f32 v21, s91, v18, v10        /* where it is at t, from the middle of the tile */
    v_fma_f32 v22, s91, v19, v11
    v_sub_f32 v21, v21, v6
    v_sub_f32 v22, v22, v7
    v_cmp_ge_f32_e64 s[46:47], v8, |v21|
    v_cmp_ge_f32_e64 vcc, v9, |v22|
    s_and_b64 s[46:47], s[46:47], vcc
    v_add_f32_e64 v22, |v19|, |v19|
    v_max_f32_e64 v22, |v18|, v22
    v_cmp_gt_f32 vcc, 0x43fa0000, v22   /* 500, and half of it up and down: a vector, and it fits */
    s_and_b64 s[46:47], s[46:47], vcc
    v_max_f32_e64 v23, |v18|, |v19|
    v_mul_f32 v23, s90, v23
    v_cmp_lt_f32 vcc, s93, v23
    s_and_b64 s[46:47], s[46:47], vcc
    s_and_b64 s[46:47], s[46:47], s[94:95]
    v_cmp_gt_f32 vcc, v20, v12
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v12, v12, v20, vcc
    v_cndmask_b32 v13, v13, v18, vcc
    v_cndmask_b32 v14, v14, v19, vcc
    v_add_f32 v10, 0x43400000, v10
    s_sub_u32 s45, s45, 1
    s_cmp_lg_u32 s45, 0
    s_cbranch_scc1 .Lz_round
    v_max_f32_dpp v15, v12, v12 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v15, v15, v15 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v15, v15, v15 row_half_mirror row_mask:0xf bank_mask:0xf
    v_max_f32_dpp v15, v15, v15 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s46, v15, 0
    v_readlane_b32 s47, v15, 16
    v_readlane_b32 s48, v15, 32
    v_readlane_b32 s49, v15, 48
    s_max_u32 s46, s46, s47
    s_max_u32 s48, s48, s49
    s_max_u32 s46, s46, s48
    s_cmp_eq_u32 s46, 0
    s_cbranch_scc1 .Lz_next
    v_cmp_eq_u32 vcc, s46, v12
    s_ff1_i32_b64 s47, vcc
    v_mul_f32 v13, 0x3e800000, v13
    v_mul_f32 v14, 0x3e800000, v14
    v_cvt_rpi_i32_f32 v13, v13
    v_cvt_rpi_i32_f32 v14, v14
    v_readlane_b32 s48, v13, s47
    v_readlane_b32 s49, v14, s47
    s_and_b32 s61, s48, 0xff
    s_and_b32 s62, s49, 0x7f
    s_lshl_b32 s62, s62, 8
    s_or_b32 s61, s61, s62
    s_lshl_b32 s48, s48, 2
    s_lshl_b32 s49, s49, 2
    v_cvt_f32_i32 v13, s48              /* as it will arrive there */
    v_cvt_f32_i32 v14, s49
    /* 64 places of the tile, first with their own vector, and with what that finds, as the big shader does */
    v_cvt_f32_u32 v33, v1
    v_cvt_f32_u32 v34, v0
    v_add_f32 v33, 0xc0600000, v33      /* - 3.5 */
    v_add_f32 v34, 0xc0600000, v34
    v_mul_f32 v33, v33, v4
    v_mul_f32 v34, v34, v5
    v_mov_b32 v15, 0x3e000000           /* 1 / 8 */
    v_fma_f32 v33, v33, v15, v6
    v_fma_f32 v34, v34, v15, v7
    v_cvt_flr_i32_f32 v16, v33
    v_cvt_flr_i32_f32 v17, v34
    image_load v[18:19], v[16:17], s[80:87] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_fma_f32 v23, -s91, v13, v33
    v_fma_f32 v24, -s91, v14, v34
    v_cvt_flr_i32_f32 v23, v23
    v_cvt_flr_i32_f32 v24, v24
    image_load v[25:26], v[23:24], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D /* what is there with the hint, in N or in N-1 */
    image_load v29, v[23:24], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fma_f32 v16, -s90, v18, v33
    v_fma_f32 v17, -s90, v19, v34
    v_cvt_flr_i32_f32 v16, v16
    v_cvt_flr_i32_f32 v17, v17
    image_load v[21:22], v[16:17], s[80:87] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v20, v[16:17], s[24:31] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_fma_f32 v16, -s90, v21, v33
    v_fma_f32 v17, -s90, v22, v34
    v_cvt_flr_i32_f32 v16, v16
    v_cvt_flr_i32_f32 v17, v17
    image_load v[35:36], v[16:17], s[80:87] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v37, v[16:17], s[24:31] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v16, 6, v16
    image_load v38, v[16:17], s[80:87] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v39, v[16:17], s[24:31] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_sub_f32 v16, v21, v18
    v_sub_f32 v17, v22, v19
    v_add_f32_e64 v16, |v16|, |v17|
    v_add_f32_e64 v17, |v18|, |v19|
    v_cmp_lt_f32_e64 s[48:49], 0x459c4000, v17 /* sky */
    v_mul_f32 v17, 0x3e3851ec, v17      /* 0.18 */
    v_max_f32 v17, 2.0, v17
    v_cmp_ge_f32 vcc, v17, v16
    s_or_b64 s[48:49], s[48:49], vcc
    v_cndmask_b32 v20, 0, v20, vcc
    s_waitcnt vmcnt(0)
    v_sub_f32 v38, v38, v35             /* what comes nearer is farther away at t than in N: across, its vectors say how much */
    v_mul_f32 v38, 0x3e2aaaab, v38
    v_max_f32 v38, 0xbf000000, v38
    v_min_f32 v38, 0, v38
    v_add_f32 v38, 1.0, v38
    v_rcp_f32 v38, v38                  /* Z of N-1 / Z of N */
    v_add_f32 v38, -1.0, v38
    v_fma_f32 v38, s90, v38, 1.0
    v_rcp_f32 v38, v38
    v_sub_f32 v39, v39, v37             /* if that is the same thing */
    v_mul_f32 v40, 0x3d4ccccd, v37
    v_cmp_ge_f32_e64 s[50:51], v40, |v39|
    v_add_f32_e64 v40, |v21|, |v22|
    v_cmp_lt_f32 vcc, 0x42000000, v40   /*   and runs: more than 32 texels */
    s_and_b64 vcc, vcc, s[50:51]
    v_cndmask_b32 v38, 1.0, v38, vcc
    v_sub_f32 v16, v35, v21
    v_sub_f32 v17, v36, v22
    v_add_f32_e64 v16, |v16|, |v17|
    v_add_f32_e64 v17, |v21|, |v22|
    v_mul_f32 v17, 0x3e3851ec, v17
    v_max_f32 v17, 2.0, v17
    v_cmp_ge_f32 vcc, v17, v16
    v_mul_f32 v37, v37, v38
    v_cndmask_b32 v20, v20, v37, vcc
    s_or_b64 s[48:49], s[48:49], vcc    /* these find something, v20 = how near it is */
    v_mul_f32 v20, 0x3f87ae14, v20      /* 1.06 */
    v_add_f32_e64 v15, |v13|, |v14|
    v_mul_f32 v15, 0x3e000000, v15      /* an eighth of the hint */
    v_fma_f32 v21, s52, v25, -v13
    v_fma_f32 v22, s52, v26, -v14
    v_add_f32_e64 v21, |v21|, |v22|
    s_cmp_lg_u32 s92, 0
    s_cbranch_scc1 .Lz_gone
    v_sub_f32 v21, v21, v15
    v_cmp_ge_f32_e64 s[46:47], v15, v21 /* 2/8 */
    v_fma_f32 v23, -s90, v25, v33       /* once more with its own vector: see .Lz_look in fg_inter.s */
    v_fma_f32 v24, -s90, v26, v34
    v_cvt_flr_i32_f32 v23, v23
    v_cvt_flr_i32_f32 v24, v24
    image_load v[27:28], v[23:24], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v29, v[23:24], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v23, 6, v23
    image_load v30, v[23:24], s[64:71] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v30, v30, v27             /* the same for what comes: a road is nearer in N than what stands there, and not at t */
    v_mul_f32 v30, 0x3e2aaaab, v30
    v_max_f32 v30, 0xbf000000, v30
    v_min_f32 v30, 0, v30
    v_add_f32 v30, 1.0, v30
    v_rcp_f32 v30, v30                  /* Z of N-1 / Z of N */
    v_add_f32 v30, -1.0, v30
    v_fma_f32 v30, s90, v30, 1.0
    v_rcp_f32 v30, v30
    v_mul_f32 v29, v29, v30
    v_sub_f32 v21, v27, v25
    v_sub_f32 v22, v28, v26
    v_add_f32_e64 v21, |v21|, |v22|
    v_cmp_ge_f32 vcc, v15, v21          /* 1/8 */
    s_and_b64 s[46:47], s[46:47], vcc
.Lz_count:
    v_cmp_gt_f32 vcc, v29, v20
    s_and_b64 vcc, vcc, s[46:47]
    s_and_b64 vcc, vcc, s[48:49]        /* what finds nothing with its own vector has other ways to look */
    s_bcnt1_i32_b64 s46, vcc
    s_cmp_gt_u32 s46, s63
    s_cselect_b32 s60, s61, s60
    s_cselect_b32 s63, s46, s63
.Lz_next:
    s_cmp_lg_u32 s92, 0
    s_cbranch_scc1 .Lz_put
    s_sub_u32 s46, s43, 5               /* N-1 is only asked near the border */
    s_sub_u32 s47, s44, 3
    s_cmp_lt_u32 s46, 50
    s_cselect_b32 s46, 1, 0
    s_cmp_lt_u32 s47, 28
    s_cselect_b32 s46, s46, 0
    s_cmp_eq_u32 s46, 1
    s_cbranch_scc1 .Lz_put
    s_load_dwordx16 s[64:79], s[0:1], 0x100 glc dlc /* vectors and depth of N-1 */
    v_add_f32 v10, 0xc3c00000, v10      /* back to the first column */
    v_add_f32_e64 v15, -1.0, s90
    v_readfirstlane_b32 s91, v15        /* - t */
    s_mov_b32 s92, 1.0
    s_mov_b32 s93, 0x41000000
    s_max_u32 s63, s63, 8               /* near the border a thing is half in N and half out of it, and N-1 has all of it */
    s_lshr_b32 s63, s63, 2
    /* Was the frame before this one as long? The same 64 places of the screen in N and in N-1: s52 = how much longer this one is */
    v_cvt_f32_u32 v16, v1
    v_cvt_f32_u32 v17, v0
    v_add_f32 v16, 0.5, v16
    v_add_f32 v17, 0.5, v17
    v_mul_f32 v16, 0x40f00000, v16      /* 60 / 8 tiles, 33.75 / 8 */
    v_mul_f32 v17, 0x40870000, v17
    v_mul_f32 v16, v16, v4
    v_mul_f32 v17, v17, v5
    v_cvt_flr_i32_f32 v16, v16
    v_cvt_flr_i32_f32 v17, v17
    s_waitcnt lgkmcnt(0)
    image_load v[18:19], v[16:17], s[80:87] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v20, v[16:17], s[24:31] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[21:22], v[16:17], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v23, v[16:17], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v18, |v18|, |v19|
    v_add_f32_e64 v21, |v21|, |v22|
    v_sub_f32 v23, v23, v20
    v_mul_f32 v20, 0x3d75c28f, v20      /* the same depth */
    v_cmp_ge_f32_e64 s[46:47], v20, |v23|
    v_max_f32 v22, v18, v21
    v_cmp_gt_f32 vcc, 0x43fa0000, v22
    s_and_b64 vcc, vcc, s[46:47]
    v_cndmask_b32 v18, 0, v18, vcc
    v_cndmask_b32 v21, 0, v21, vcc
    v_add_f32_dpp v18, v18, v18 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 row_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s46, v18, 16
    v_readlane_b32 s47, v18, 32
    v_readlane_b32 s48, v18, 48
    v_readlane_b32 s49, v21, 16
    v_readlane_b32 s50, v21, 32
    v_readlane_b32 s51, v21, 48
    v_add_f32 v18, s46, v18
    v_add_f32 v18, s47, v18
    v_add_f32 v18, s48, v18
    v_add_f32 v21, s49, v21
    v_add_f32 v21, s50, v21
    v_add_f32 v21, s51, v21
    v_cmp_lt_f32 vcc, 0x42800000, v21   /* 64: one texel each */
    v_rcp_f32 v21, v21
    v_mul_f32 v18, v18, v21
    v_max_f32 v18, 0.5, v18
    v_min_f32 v18, 2.0, v18
    v_cndmask_b32 v18, 1.0, v18, vcc
    v_readfirstlane_b32 s52, v18
    v_mul_f32_e64 v18, -s91, v18
    v_readfirstlane_b32 s53, v18        /* and to t */
    s_branch .Lz_kind
.Lz_gone:                               /* at a like pace in N-1, off the screen in N */
    s_or_b32 s61, s61, 0x8000
    v_mul_f32 v22, 4.0, v15
    v_cmp_ge_f32_e64 s[46:47], v22, v21
    v_fma_f32 v23, -s90, v13, v33
    v_fma_f32 v24, -s90, v14, v34
    v_cvt_flr_i32_f32 v23, v23
    v_cvt_flr_i32_f32 v24, v24
    v_cmp_le_u32_e64 s[50:51], s88, v23
    v_cmp_le_u32 vcc, s89, v24
    s_or_b64 vcc, vcc, s[50:51]
    s_and_b64 s[46:47], s[46:47], vcc
    s_branch .Lz_count
.Lz_put:
    s_mul_i32 s44, s44, 120
    s_lshl_b32 s43, s43, 1
    s_add_u32 s43, s43, s44
    s_add_u32 s43, s43, 0x8fe9a0
    v_mov_b32 v0, s43
    v_mov_b32 v1, s60
    s_mov_b64 exec, 1
    global_store_short v0, v1, s[16:17]
    s_waitcnt_vscnt null, 0
    s_endpgm
.Lu_stands:                             /* it stands, and only a digit changed; or nothing like it was seen at all */
    s_cmp_gt_u32 s43, s33
    s_cbranch_scc0 .Lu_done
.Lu_next:
    s_add_u32 s58, s58, 1
    s_cmp_eq_u32 s58, 2
    s_cbranch_scc0 .Lu_alone_near
    v_cvt_f32_u32 v2, s88
    v_cvt_f32_u32 v3, s89
    v_mul_f32 v2, 0x39888889, v2        /* vector texels per pixel: / 3840 */
    v_mul_f32 v3, 0x39f2b9d6, v3        /* / 2160 */
    s_add_u32 s42, s31, 64              /* the middle of the tile */
    s_add_u32 s43, s29, 32
    v_cvt_f32_u32 v8, s42
    v_cvt_f32_u32 v9, s43
    v_mul_f32 v8, v8, v2
    v_mul_f32 v9, v9, v3
    v_cvt_u32_f32 v8, v8
    v_cvt_u32_f32 v9, v9
    image_load v[10:11], v[8:9], s[80:87] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_rcp_f32 v2, v2
    v_rcp_f32 v3, v3
    v_mul_f32 v2, 0.125, v2
    v_mul_f32 v3, 0.25, v3
    s_waitcnt vmcnt(0)
    v_mul_f32 v10, v10, v2
    v_mul_f32 v11, v11, v3
    v_cvt_rpi_i32_f32 v10, v10          /* in words */
    v_cvt_rpi_i32_f32 v11, v11
    v_readfirstlane_b32 s36, v10
    v_readfirstlane_b32 s37, v11
    s_add_u32 s42, s36, 28              /* none, or more than 224 pixels */
    s_add_u32 s43, s37, 28
    s_max_u32 s42, s42, s43
    s_cmp_gt_u32 s42, 56
    s_cbranch_scc1 .Lu_next
    s_add_u32 s42, s36, 6               /* the first look saw as far */
    s_add_u32 s43, s37, 6
    s_max_u32 s42, s42, s43
    s_cmp_gt_u32 s42, 12
    s_cbranch_scc1 .Lu_try
    s_branch .Lu_next
.Lu_alone_near:
    s_cmp_eq_u32 s58, 3
    s_cbranch_scc0 .Lu_done
    s_mov_b32 s34, 0x66660000
    s_movk_i32 s35, 0x6666
    s_mov_b32 s44, 15
    s_mov_b32 s48, 48
    s_mov_b64 s[36:37], 0
    s_branch .Lu_try


/* ---- A CROWN OF LEAVES AGAINST THE SKY (also twigs, a wire fence) ---------------------------------------------------------------
 * In a block of 8x8 there are many small near things and holes of sky, each with its own depth and vector. The big shader finds for every pixel what lands
 * on it, and refuses one picture here and the other there: when the vectors of neighbours differ by more than a leaf is wide, dust is left. No true middle can
 * be had for each leaf there. So the whole patch goes on as it stands in N, by ONE motion: the mean of the near things around, smooth from block to block.
 * First 64 looks around the tile: are there near things that move, and far background? Then 128 places around each of four points of a
 * grid of 256x128 pixels, weighted sums that depend on the point alone, so that neighbouring tiles agree; between them every block goes by its place. It is a
 * crown where near and far change places both to the side and downwards (a cable, a pole, a roof do so one way only, or are few), where many neighbours among
 * the near ones go two ways (where they agree the ordinary way is exact).
 * What it says: the tile's half word 0x8080, which no way of the interface is (127 at most), and in the high half of the word of each block where
 * the pixels of N come from, x | y << 9 in steps of 2 pixels, signed, 0 = no crown here. Read by .Lh_leaves of fg_inter.s */
.Lh_crown:
    s_load_dwordx8 s[64:71], s[0:1], 0x60 glc dlc
    s_load_dwordx8 s[72:79], s[0:1], 0xe0 glc dlc
    s_load_dwordx4 s[80:83], s[0:1], 0x80 glc dlc
    s_load_dword s84, s[0:1], 0xc4 glc dlc
    s_load_dword s85, s[0:1], 0xdc glc dlc
    s_lshl_b32 s86, s14, 3              /* the tile in pixels */
    s_lshl_b32 s87, s15, 2
    v_and_b32 v28, 7, v0                /* lane */
    v_and_b32 v29, 7, v1
    v_lshlrev_b32 v2, 6, v28            /* 512x320 pixels around the tile, 64 and 40 apart */
    v_mul_u32_u24 v3, 40, v29
    v_and_b32 v8, 1, v29
    v_lshl_add_u32 v2, v8, 5, v2
    v_add_nc_u32 v2, s86, v2
    v_add_nc_u32 v3, s87, v3
    v_subrev_nc_u32 v2, 208, v2
    v_subrev_nc_u32 v3, 124, v3
    v_cvt_f32_i32 v2, v2
    v_cvt_f32_i32 v3, v3
    s_mov_b32 s88, 0x3ba3d70a           /* nearer than some 30 m */
    s_mov_b32 s89, 0x3a83126f           /* farther than 150 */
    s_mov_b32 s97, 0x459c4000           /* 5000: beyond it there is no vector */
    s_mov_b32 s98, 0x40c00000           /* 6 texels */
    s_waitcnt lgkmcnt(0)
    s_and_b32 s43, s82, s84             /* vectors and depth of N */
    s_bitcmp1_b32 s43, 0
    s_cbranch_scc0 .Lu_done
    v_cvt_f32_u32 v26, s80
    v_cvt_f32_u32 v27, s81
    v_mul_f32 v26, 0x39888889, v26      /* vector texels per pixel: / 3840 */
    v_mul_f32 v27, 0x39f2b9d6, v27      /* / 2160 */
    v_mul_f32 v2, v2, v26
    v_mul_f32 v3, v3, v27
    v_cvt_flr_i32_f32 v2, v2
    v_cvt_flr_i32_f32 v3, v3
    image_load v8, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[12:13], v[2:3], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v11, |v12|, |v13|
    v_cmp_lt_f32_e64 s[28:29], s98, v11
    v_cmp_lt_f32 vcc, s88, v8
    s_and_b64 vcc, vcc, s[28:29]
    s_bcnt1_i32_b64 s43, vcc
    v_cmp_gt_f32 vcc, s89, v8
    s_bcnt1_i32_b64 s44, vcc
    s_min_u32 s43, s43, s44
    s_cmp_lt_u32 s43, 3                 /* as nearly everywhere */
    s_cbranch_scc1 .Lu_done
    v_mul_u32_u24 v2, 12, v28           /* the first look of .Lh_look: what is neither near nor far in the tile itself says no before the eight rounds, not behind them */
    v_and_b32 v9, 1, v29
    v_lshl_add_u32 v2, v9, 2, v2
    v_lshlrev_b32 v3, 3, v29
    v_add_nc_u32 v2, s86, v2
    v_add_nc_u32 v3, s87, v3
    v_subrev_nc_u32 v2, 12, v2
    v_subrev_nc_u32 v3, 12, v3
    v_cvt_f32_i32 v2, v2
    v_cvt_f32_i32 v3, v3
    v_mul_f32 v2, v2, v26
    v_mul_f32 v3, v3, v27
    v_cvt_flr_i32_f32 v2, v2
    v_cvt_flr_i32_f32 v3, v3
    image_load v9, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32_e64 s[30:31], s88, v9
    v_cmp_lt_f32 vcc, s89, v9
    s_andn2_b64 vcc, vcc, s[30:31]
    s_bcnt1_i32_b64 s43, vcc
    s_cmp_gt_u32 s43, 10
    s_cbranch_scc1 .Lu_done
    /* Places around a point, in parts of the tent: v24, v25; v23 = weight. v39 to v46 = the sums for this lane's block */
    v_lshlrev_b32 v24, 1, v28
    v_lshlrev_b32 v25, 1, v29
    v_and_b32 v8, 1, v29
    v_and_b32 v9, 1, v28
    v_add_nc_u32 v24, v24, v8
    v_add_nc_u32 v25, v25, v9
    v_cvt_f32_i32 v24, v24
    v_cvt_f32_i32 v25, v25
    v_add_f32 v24, 0xc0f00000, v24      /* - 7.5 */
    v_add_f32 v25, 0xc0f00000, v25
    v_mul_f32 v24, 0x3e000000, v24      /* / 8 */
    v_mul_f32 v25, 0x3e000000, v25
    v_sub_f32_e64 v8, 1.0, |v24|
    v_sub_f32_e64 v9, 1.0, |v25|
    v_mul_f32 v23, v8, v9
    s_and_b32 s43, s14, 24              /* place of the block between the four points, 0 to 1 */
    v_add_nc_u32 v28, s43, v28
    s_lshr_b32 s43, s15, 1
    s_and_b32 s43, s43, 12
    v_lshrrev_b32 v29, 1, v29
    v_add_nc_u32 v29, s43, v29
    v_cvt_f32_u32 v28, v28
    v_cvt_f32_u32 v29, v29
    v_add_f32 v28, 0.5, v28
    v_add_f32 v29, 0.5, v29
    v_mul_f32 v28, 0x3d000000, v28      /* / 32 */
    v_mul_f32 v29, 0x3d800000, v29      /* / 16 */
    s_and_b32 s86, s86, 0xffffff00
    s_and_b32 s87, s87, 0xffffff80
    v_mov_b32 v39, 0
    v_mov_b32 v40, 0
    v_mov_b32 v41, 0
    v_mov_b32 v42, 0
    v_mov_b32 v43, 0
    v_mov_b32 v44, 0
    v_mov_b32 v45, 0
    v_mov_b32 v46, 0
    s_mov_b32 s92, 0
.Lh_round:
    s_and_b32 s93, s92, 1
    s_and_b32 s94, s92, 2
    s_lshl_b32 s95, s93, 8
    s_add_u32 s95, s95, s86
    s_lshl_b32 s96, s94, 6
    s_add_u32 s96, s96, s87
    v_cvt_f32_u32 v2, s95
    v_cvt_f32_u32 v3, s96
    v_fmac_f32_e32 v2, 0x43800000, v24      /* 256 pixels to every side */
    v_fmac_f32_e32 v3, 0x43000000, v25      /* 128 */
    v_mul_f32 v2, v2, v26
    v_mul_f32 v3, v3, v27
    v_cvt_flr_i32_f32 v2, v2
    v_cvt_flr_i32_f32 v3, v3
    v_cmp_gt_u32_e64 s[28:29], s80, v2  /* on the screen */
    v_cmp_gt_u32 vcc, s81, v3
    s_and_b64 s[28:29], s[28:29], vcc
    v_cndmask_b32_e64 v22, 0, v23, s[28:29]
    image_load v8, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[12:13], v[2:3], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, 3, v2
    v_mov_b32 v5, v3
    image_load v9, v[4:5], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_mov_b32 v4, v2
    v_add_nc_u32 v5, 3, v3
    image_load v10, v[4:5], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v4, 24, v2
    v_add_nc_u32 v5, 14, v3
    image_load v30, v[4:5], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[48:49], v[4:5], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    s_cmp_eq_u32 s93, 0                 /* how much of this point the block takes */
    s_cselect_b64 vcc, -1, 0
    v_sub_f32 v14, 1.0, v28
    v_cndmask_b32 v14, v28, v14, vcc
    s_cmp_eq_u32 s94, 0
    s_cselect_b64 vcc, -1, 0
    v_sub_f32 v7, 1.0, v29
    v_cndmask_b32 v7, v29, v7, vcc
    v_mul_f32 v7, v14, v7
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v11, |v12|, |v13|
    v_cmp_gt_f32 vcc, s97, v11
    v_cmp_lt_f32_e64 s[28:29], s88, v8
    s_and_b64 s[28:29], s[28:29], vcc
    v_cmp_lt_f32 vcc, s98, v11          /* near, and it moves: the player stands on the screen */
    s_and_b64 s[28:29], s[28:29], vcc
    v_add_f32_e64 v31, |v48|, |v49|     /* 24 texels to the right and 14 down: near too? Then does it go another way? By 4 texels, or 7 % */
    v_cmp_gt_f32 vcc, s97, v31
    v_cmp_lt_f32_e64 s[38:39], s88, v30
    s_and_b64 s[38:39], s[38:39], vcc
    v_cmp_lt_f32 vcc, s98, v31
    s_and_b64 s[38:39], s[38:39], vcc
    s_and_b64 s[38:39], s[38:39], s[28:29]
    v_cndmask_b32_e64 v21, 0, v22, s[38:39]
    v_sub_f32 v48, v48, v12
    v_sub_f32 v49, v49, v13
    v_add_f32_e64 v48, |v48|, |v49|
    v_mul_f32 v11, 0x3d8f5c29, v11
    v_max_f32 v11, 4.0, v11
    v_cmp_lt_f32 vcc, v11, v48
    s_and_b64 s[38:39], s[38:39], vcc
    v_cndmask_b32_e64 v15, 0, v22, s[38:39]
    v_cmp_gt_f32_e64 s[30:31], s89, v8  /* far */
    v_cmp_lt_f32_e64 s[34:35], s88, v9
    v_cmp_gt_f32_e64 s[36:37], s89, v9
    s_and_b64 s[34:35], s[34:35], s[30:31]
    s_and_b64 s[36:37], s[36:37], s[28:29]
    s_or_b64 s[34:35], s[34:35], s[36:37] /* another thing three texels to the right */
    v_cndmask_b32_e64 v17, 0, v22, s[34:35]
    v_cmp_lt_f32_e64 s[34:35], s88, v10
    v_cmp_gt_f32_e64 s[36:37], s89, v10
    s_and_b64 s[34:35], s[34:35], s[30:31]
    s_and_b64 s[36:37], s[36:37], s[28:29]
    s_or_b64 s[34:35], s[34:35], s[36:37] /* three texels down */
    v_cndmask_b32_e64 v18, 0, v22, s[34:35]
    v_cndmask_b32_e64 v16, 0, v22, s[28:29]
    v_cndmask_b32_e64 v12, 0, v12, s[28:29]
    v_cndmask_b32_e64 v13, 0, v13, s[28:29]
    v_mul_f32 v19, v16, v12
    v_mul_f32 v20, v16, v13
    v_add_f32_dpp v15, v15, v15 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v15, v15, v15 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v15, v15, v15 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v15, v15, v15 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v15, 0
    v_readlane_b32 s44, v15, 16
    v_readlane_b32 s45, v15, 32
    v_readlane_b32 s46, v15, 48
    v_add_f32_e64 v15, s43, s44
    v_add_f32 v15, s45, v15
    v_add_f32 v15, s46, v15
    v_fmac_f32_e32 v39, v7, v15
    v_add_f32_dpp v16, v16, v16 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v16, v16, v16 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v16, v16, v16 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v16, v16, v16 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v16, 0
    v_readlane_b32 s44, v16, 16
    v_readlane_b32 s45, v16, 32
    v_readlane_b32 s46, v16, 48
    v_add_f32_e64 v16, s43, s44
    v_add_f32 v16, s45, v16
    v_add_f32 v16, s46, v16
    v_fmac_f32_e32 v40, v7, v16
    v_add_f32_dpp v17, v17, v17 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v17, v17, v17 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v17, v17, v17 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v17, v17, v17 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v17, 0
    v_readlane_b32 s44, v17, 16
    v_readlane_b32 s45, v17, 32
    v_readlane_b32 s46, v17, 48
    v_add_f32_e64 v17, s43, s44
    v_add_f32 v17, s45, v17
    v_add_f32 v17, s46, v17
    v_fmac_f32_e32 v41, v7, v17
    v_add_f32_dpp v18, v18, v18 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v18, v18, v18 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v18, 0
    v_readlane_b32 s44, v18, 16
    v_readlane_b32 s45, v18, 32
    v_readlane_b32 s46, v18, 48
    v_add_f32_e64 v18, s43, s44
    v_add_f32 v18, s45, v18
    v_add_f32 v18, s46, v18
    v_fmac_f32_e32 v42, v7, v18
    v_add_f32_dpp v19, v19, v19 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v19, v19, v19 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v19, 0
    v_readlane_b32 s44, v19, 16
    v_readlane_b32 s45, v19, 32
    v_readlane_b32 s46, v19, 48
    v_add_f32_e64 v19, s43, s44
    v_add_f32 v19, s45, v19
    v_add_f32 v19, s46, v19
    v_fmac_f32_e32 v43, v7, v19
    v_add_f32_dpp v20, v20, v20 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v20, v20, v20 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v20, 0
    v_readlane_b32 s44, v20, 16
    v_readlane_b32 s45, v20, 32
    v_readlane_b32 s46, v20, 48
    v_add_f32_e64 v20, s43, s44
    v_add_f32 v20, s45, v20
    v_add_f32 v20, s46, v20
    v_fmac_f32_e32 v44, v7, v20
    v_add_f32_dpp v21, v21, v21 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v21, v21, v21 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v21, 0
    v_readlane_b32 s44, v21, 16
    v_readlane_b32 s45, v21, 32
    v_readlane_b32 s46, v21, 48
    v_add_f32_e64 v21, s43, s44
    v_add_f32 v21, s45, v21
    v_add_f32 v21, s46, v21
    v_fmac_f32_e32 v45, v7, v21
    v_add_f32_dpp v22, v22, v22 quad_perm:[1,0,3,2] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v22, v22, v22 quad_perm:[2,3,0,1] row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v22, v22, v22 row_half_mirror row_mask:0xf bank_mask:0xf
    v_add_f32_dpp v22, v22, v22 row_mirror row_mask:0xf bank_mask:0xf
    v_readlane_b32 s43, v22, 0
    v_readlane_b32 s44, v22, 16
    v_readlane_b32 s45, v22, 32
    v_readlane_b32 s46, v22, 48
    v_add_f32_e64 v22, s43, s44
    v_add_f32 v22, s45, v22
    v_add_f32 v22, s46, v22
    v_fmac_f32_e32 v46, v7, v22
    s_add_u32 s92, s92, 1
    s_cmp_eq_u32 s92, 4                 /* the second time other places: a quarter turn, (y, -x) */
    s_cbranch_scc0 .Lh_same
    v_min_f32 v9, v41, v42              /* the edge of a roof, a pole: not even near it, and no second time */
    v_mul_f32 v11, 0x3c23d70a, v46
    v_cmp_lt_f32_e64 s[28:29], v11, v9
    v_mul_f32 v11, 0x3e19999a, v45           /* nor leaves that all go one way */
    v_cmp_lt_f32 vcc, v11, v39
    s_and_b64 vcc, vcc, s[28:29]
    s_cbranch_scc0 .Lu_done
    v_mov_b32 v8, v24
    v_mov_b32 v24, v25
    v_mul_f32 v25, -1.0, v8
.Lh_same:
    s_cmp_lt_u32 s92, 8
    s_cbranch_scc1 .Lh_round
    v_rcp_f32 v8, v40
    v_mul_f32 v12, v43, v8              /* the motion */
    v_mul_f32 v13, v44, v8
    v_mul_f32 v15, 0x3ee66666, v45           /* pairs that go two ways, of those that are near both */
    v_mul_f32 v9, 0x3dcccccd, v46
    v_cmp_lt_f32_e64 s[28:29], v9, v40
    v_min_f32 v9, v41, v42
    v_mul_f32 v11, 0x3cf5c28f, v46
    v_cmp_lt_f32 vcc, v11, v9
    s_and_b64 s[28:29], s[28:29], vcc
    v_cmp_lt_f32 vcc, v15, v39
    s_and_b64 s[28:29], s[28:29], vcc
    s_cbranch_scc0 .Lu_done
    s_cmp_eq_u32 s18, 3                 /* t: as in .Lnew */
    s_cselect_b32 s43, 0x3f2aaaab, 0.5
    s_cmp_eq_u32 s85, 0
    s_cselect_b32 s85, s43, s85
    v_sub_f32 v8, s85, 1.0
    v_mov_b32 v36, v12
    v_mov_b32 v37, v13
    /* Two looks more, 64 places each: at the tile, and where its pixels would come from. Not where something near goes another way (the player before the
     * leaves), nor where something not so far stands (houses, a line of trees: they would be drawn beside their place) */
    v_readlane_b32 s93, v12, 28
    v_readlane_b32 s94, v13, 28
    v_mul_f32 v34, s93, v8
    v_mul_f32 v35, s94, v8
    v_mul_f32_e64 v10, s93, s93
    v_mul_f32_e64 v11, s94, s94
    v_add_f32 v10, v10, v11
    v_mul_f32 v38, 0x3f100000, v10
    v_max_f32 v38, 64.0, v38            /* 0.75 of the motion, or 8 texels: no leaf */
    v_and_b32 v2, 7, v0
    v_and_b32 v3, 7, v1
    v_mul_u32_u24 v2, 12, v2
    v_lshlrev_b32 v3, 3, v3
    v_and_b32 v4, 1, v1
    v_lshl_add_u32 v2, v4, 2, v2
    s_lshl_b32 s86, s14, 3
    s_lshl_b32 s87, s15, 2
    v_add_nc_u32 v2, s86, v2
    v_add_nc_u32 v3, s87, v3
    v_subrev_nc_u32 v2, 12, v2
    v_subrev_nc_u32 v3, 12, v3
    v_cvt_f32_i32 v2, v2
    v_cvt_f32_i32 v3, v3
    v_mul_f32 v24, v2, v26
    v_mul_f32 v25, v3, v27
    s_mov_b32 s92, 2
.Lh_look:
    v_cvt_flr_i32_f32 v2, v24
    v_cvt_flr_i32_f32 v3, v25
    image_load v9, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    image_load v[4:5], v[2:3], s[64:71] dmask:0x3 dim:SQ_RSRC_IMG_2D
    v_add_f32 v24, v24, v34
    v_add_f32 v25, v25, v35
    s_waitcnt vmcnt(0)
    v_add_f32_e64 v11, |v4|, |v5|
    v_cmp_gt_f32 vcc, s97, v11
    v_cmp_lt_f32_e64 s[30:31], s88, v9
    s_and_b64 s[34:35], s[30:31], vcc   /* near */
    v_cmp_lt_f32 vcc, s89, v9
    s_andn2_b64 s[36:37], vcc, s[30:31] /* between */
    v_subrev_f32 v4, s93, v4
    v_subrev_f32 v5, s94, v5
    v_mul_f32 v4, v4, v4
    v_fmac_f32_e32 v4, v5, v5
    v_cmp_gt_f32 vcc, v4, v38
    s_and_b64 vcc, vcc, s[34:35]
    s_bcnt1_i32_b64 s43, vcc
    s_bcnt1_i32_b64 s45, s[36:37]
    s_cmp_gt_u32 s45, 10
    s_cbranch_scc1 .Lu_done
    s_bcnt1_i32_b64 s44, s[34:35]
    s_max_u32 s44, s44, 24              /* one of four near ones, and at least seven */
    s_lshl_b32 s43, s43, 2
    s_cmp_gt_u32 s43, s44
    s_cbranch_scc1 .Lu_done
    s_sub_u32 s92, s92, 1
    s_cmp_lg_u32 s92, 0
    s_cbranch_scc1 .Lh_look
    /* A pole, a trunk, a post before the leaves is no leaf: it would go beside its place with them. What stands upright as one piece where the pixels of the block would
     * come from (five looks in a column, 192 texels, one lane 12 texels to the left, the other to the right): the ordinary way */
    v_lshl_add_u32 v2, v0, 3, 4
    v_lshrrev_b32 v3, 1, v1
    v_lshl_add_u32 v3, v3, 3, 4
    v_cvt_f32_u32 v2, v2
    v_cvt_f32_u32 v3, v3
    v_mul_f32 v2, v2, v26
    v_mul_f32 v3, v3, v27
    v_fmac_f32_e32 v2, v36, v8
    v_fmac_f32_e32 v3, v37, v8
    v_and_b32 v4, 1, v1
    v_cvt_f32_u32 v4, v4
    v_mul_f32 v4, 0x41c00000, v4
    v_add_f32 v2, v2, v4
    v_add_f32 v2, 0xc1400000, v2
    v_cvt_flr_i32_f32 v2, v2
    v_cvt_flr_i32_f32 v3, v3
    image_load v9, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v3, 48, v3
    image_load v10, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v3, 48, v3
    image_load v11, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_subrev_nc_u32 v3, 144, v3
    image_load v14, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    v_subrev_nc_u32 v3, 48, v3
    image_load v15, v[2:3], s[72:79] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_mul_f32 v12, 0x3d4ccccd, v9
    v_cmp_lt_f32_e64 s[30:31], s88, v9
    v_sub_f32 v10, v10, v9
    v_cmp_ge_f32_e64 vcc, v12, |v10|
    s_and_b64 s[30:31], s[30:31], vcc
    v_sub_f32 v11, v11, v9
    v_cmp_ge_f32_e64 vcc, v12, |v11|
    s_and_b64 s[30:31], s[30:31], vcc
    v_sub_f32 v14, v14, v9
    v_cmp_ge_f32_e64 vcc, v12, |v14|
    s_and_b64 s[30:31], s[30:31], vcc
    v_sub_f32 v15, v15, v9
    v_cmp_ge_f32_e64 vcc, v12, |v15|
    s_and_b64 s[30:31], s[30:31], vcc
    s_lshr_b64 s[34:35], s[30:31], 8    /* both lanes of the block */
    s_or_b64 s[30:31], s[30:31], s[34:35]
    s_and_b32 s30, s30, s31             /* and all four blocks one above the other in the tile say so: alone it is a leaf, and would be a hole in the crown */
    s_lshr_b32 s31, s30, 16
    s_and_b32 s30, s30, s31
    s_and_b32 s30, s30, 0xff
    s_mul_i32 s30, s30, 0x1010101
    s_mov_b32 s31, s30
    s_andn2_b64 s[28:29], s[28:29], s[30:31]
    v_mov_b32 v12, v36
    v_mov_b32 v13, v37
    v_mul_f32 v8, 0.5, v8               /* steps of two pixels */
    v_rcp_f32 v26, v26
    v_rcp_f32 v27, v27
    v_mul_f32 v12, v12, v26
    v_mul_f32 v13, v13, v27
    v_mul_f32 v12, v12, v8
    v_mul_f32 v13, v13, v8
    v_cvt_rpi_i32_f32 v12, v12
    v_cvt_rpi_i32_f32 v13, v13
    v_add_nc_u32 v8, 0x100, v12         /* too far for the word? */
    v_add_nc_u32 v9, 64, v13
    v_cmp_gt_u32 vcc, 0x200, v8
    s_and_b64 s[28:29], s[28:29], vcc
    v_cmp_gt_u32 vcc, 0x80, v9
    s_and_b64 s[28:29], s[28:29], vcc
    v_lshlrev_b32 v8, 3, v0             /* off the screen in N: only N-1 has it, the ordinary way */
    v_lshl_add_u32 v8, v12, 1, v8
    v_lshrrev_b32 v10, 1, v1
    v_lshlrev_b32 v9, 3, v10
    v_lshl_add_u32 v9, v13, 1, v9
    v_cmp_gt_u32 vcc, 0xef9, v8
    s_and_b64 s[28:29], s[28:29], vcc
    v_cmp_gt_u32 vcc, 0x869, v9
    s_and_b64 s[28:29], s[28:29], vcc
    v_cmp_eq_u32 vcc, 200, v0           /* the block of pixel (1600, 1000): .Ln_probe of fg_inter.s has to pass there, for the daemon */
    v_cmp_eq_u32_e64 s[30:31], 125, v10
    s_and_b64 vcc, vcc, s[30:31]
    s_andn2_b64 s[28:29], s[28:29], vcc
    v_and_b32 v8, 0x1ff, v12
    v_lshl_or_b32 v8, v13, 9, v8
    v_and_b32 v9, 1, v1                 /* one lane for a block */
    v_cmp_eq_u32 vcc, 0, v9
    s_and_b64 s[28:29], s[28:29], vcc
    s_cbranch_scc0 .Lu_done
    v_mov_b32 v7, s59
    v_mov_b32 v9, 0x8080
    s_waitcnt_vscnt null, 0
    s_mov_b64 exec, s[28:29]
    global_store_short v6, v8, s[16:17] offset:2
    global_store_short v7, v9, s[16:17]
    s_branch .Lu_done

/* ---- what goes as one piece: groups (2, 0), the reticle, and (3, 0) to (8, 0), the inside of the map --------------------------------------
 * They write behind the token of the hints, at the mask + 0x8fe900; bit 4 of +0xc4 speaks for them too:
 *   +0x10: how far the interface reaches from the middle of the screen, a byte each: right, left, down, up; +0x14: the same of N-1, if what is there is
 *          the same thing, larger, smaller or a little aside, else 0
 *   +0x20, six times: points of the map that are not explained, or 0xffff; turn, x and y of the ground from N to N-1, the player at 0, 0 */
.Lg_extra:
    s_cmp_gt_u32 s14, 64
    s_cbranch_scc1 .Lu_end
    s_load_dwordx16 s[64:79], s[0:1], 0x00 glc dlc /* T# N, T# N-1 */
    s_mov_b32 s45, 0x8fe910
    v_mov_b32 v55, s45
    v_lshl_add_u32 v20, v1, 3, v0       /* number of the lane */
    s_waitcnt lgkmcnt(0)
    s_cmp_gt_u32 s14, 16
    s_cbranch_scc1 .Lg_map
    /* How far it reaches: a band of 64 pixels to every side, 64 places away from the middle at once, three times */
    s_mov_b32 s30, 0
    s_mov_b32 s40, 0
.Lg_side:
    s_lshr_b32 s31, s30, 2
    s_lshl_b32 s31, s31, 6
    v_add_nc_u32 v22, s31, v20
    s_bfe_i32 s32, s30, 0x10000         /* bit 0: to the left, up */
    v_xor_b32 v22, s32, v22
    v_add_nc_u32 v2, 0x780, v22
    v_add_nc_u32 v3, 0x438, v22
    s_bitcmp1_b32 s30, 1                /* bit 1: up and down */
    s_cselect_b64 vcc, -1, 0
    s_cselect_b32 s34, 2, 0
    s_cselect_b32 s35, 0, 2
    v_cndmask_b32_e64 v2, v2, 0x760, vcc
    v_cndmask_b32_e32 v3, 0x418, v3, vcc
    s_mov_b64 s[36:37], 0
    s_mov_b32 s38, 7
.Lg_row:
    image_load v8, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, s34, v2
    v_add_nc_u32 v3, s35, v3
    image_load v9, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, s34, v2
    v_add_nc_u32 v3, s35, v3
    image_load v10, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, s34, v2
    v_add_nc_u32 v3, s35, v3
    image_load v11, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_add_nc_u32 v2, s34, v2
    v_add_nc_u32 v3, s35, v3
    s_waitcnt vmcnt(0)
    v_max3_f32 v8, v8, v9, v10
    v_max_f32 v8, v8, v11
    v_cmp_lt_f32 vcc, 0x3d808081, v8
    s_or_b64 s[36:37], s[36:37], vcc
    s_add_u32 s38, s38, -1
    s_cbranch_scc1 .Lg_row
    s_flbit_i32_b64 s39, s[36:37]       /* the farthest */
    s_sub_u32 s39, s31, s39
    s_add_u32 s39, s39, 64
    s_and_b32 s41, s40, 0xff
    s_cmp_lg_u64 s[36:37], 0
    s_cselect_b32 s41, s39, s41
    s_lshl_b32 s41, s41, 24
    s_lshr_b32 s40, s40, 8
    s_or_b32 s40, s40, s41
    s_add_u32 s30, s30, 1
    s_cmp_lt_u32 s30, 12
    s_cbranch_scc1 .Lg_side
    s_load_dword s42, s[24:25], s45 glc dlc
    v_mov_b32 v4, s40
    s_waitcnt lgkmcnt(0)
    /* The same thing? 1024 points of the box that it fills in N, and the same places of the box of N-1: what is covered here has to be covered there */
    v_mov_b32 v5, s42
    v_cvt_f32_ubyte0 v24, v4
    v_cvt_f32_ubyte1 v25, v4
    v_cvt_f32_ubyte2 v26, v4
    v_cvt_f32_ubyte3 v27, v4
    v_cvt_f32_ubyte0 v28, v5
    v_cvt_f32_ubyte1 v29, v5
    v_cvt_f32_ubyte2 v30, v5
    v_cvt_f32_ubyte3 v31, v5
    v_add_f32 v24, v24, v25             /* how wide */
    v_add_f32 v26, v26, v27
    v_add_f32 v28, v28, v29
    v_add_f32 v30, v30, v31
    v_sub_f32 v25, 1920.0, v25          /* where it begins */
    v_sub_f32 v27, 1080.0, v27
    v_sub_f32 v29, 1920.0, v29
    v_sub_f32 v31, 1080.0, v31
    v_cvt_f32_u32 v6, v20
    s_mov_b32 s46, 0
    s_mov_b32 s47, 0
    s_mov_b32 s48, 15
.Lg_point:
    v_mul_f32 v8, 0x3f413fa8, v6        /* 0.75488, 0.56984: evenly over the box */
    v_mul_f32 v9, 0x3f11e10e, v6
    v_add_f32 v6, 0x42800000, v6
    v_fract_f32 v8, v8
    v_fract_f32 v9, v9
    v_fma_f32 v2, v8, v24, v25
    v_fma_f32 v3, v9, v26, v27
    v_fma_f32 v10, v8, v28, v29
    v_fma_f32 v11, v9, v30, v31
    v_cvt_u32_f32 v2, v2
    v_cvt_u32_f32 v3, v3
    v_cvt_u32_f32 v10, v10
    v_cvt_u32_f32 v11, v11
    image_load v12, v[2:3], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_lshrrev_b32 v13, 2, v11
    v_lshrrev_b32 v14, 3, v10
    v_mad_u32_u24 v13, v13, 0x1e0, v14
    v_lshlrev_b32 v13, 2, v13
    global_load_dword v13, v13, s[24:25]
    v_and_b32 v14, 7, v10
    v_lshl_add_u32 v14, v11, 3, v14
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32 vcc, 0x3d808081, v12
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_lshrrev_b32 v13, v14, v13
    v_and_b32 v13, 1, v13
    v_cmp_ne_u32_e64 s[50:51], 0, v13
    s_and_b64 s[50:51], s[50:51], vcc
    s_bcnt1_i32_b64 s41, s[50:51]
    s_add_u32 s47, s47, s41
    s_add_u32 s48, s48, -1
    s_cbranch_scc1 .Lg_point
    s_mul_i32 s46, s46, 7
    s_lshl_b32 s47, s47, 3
    s_cmp_ge_u32 s47, s46               /* seven of eight */
    s_cselect_b32 s43, s42, 0
    v_mov_b32 v5, s43
    global_store_dwordx2 v55, v[4:5], s[16:17]
    s_branch .Lu_done

    /* THE MAP. The ground of the map is a plane that the game shows from above and behind, the player always in the same place (measured in the recordings, 4K):
     * from the player, x to the right and v down on the screen: Y ahead = -v / (C + A v), X = x (1 + A Y). From one frame to the next it turns and
     * slides. 128 pairs of points 6 apart, each the one with the most to see of 16. Five groups begin at a turn each, the sixth at the way that the pass
     * of N-1 found (its six results lie with its mask): 27 ways around the best, four times, half as far every time. The big shader takes the best of the six */
.Lg_map:
    v_mad_u32_u24 v21, v0, 64, 100      /* 8 x 8 cells, the second time 32 further to the right */
    v_mad_u32_u24 v22, v1, 22, 0x71e
    s_mov_b32 s50, 0x3a766a55           /* A */
    s_mov_b32 s51, 0x3f028f5c           /* C */
    s_mov_b32 s52, 0xbf028f5c
    s_mov_b32 s53, 0x43b6c000           /* the player */
    s_mov_b32 s54, 0x44fd9000
    s_mov_b64 s[56:57], -1
    s_mov_b32 s30, 1
.Lg_set:
    v_mov_b32 v42, v32
    v_mov_b32 v43, v33
    v_mov_b32 v44, v34
    v_mov_b32 v45, v35
    v_mov_b32 v46, v36
    v_mov_b32 v47, v37
    v_mov_b32 v48, v38
    v_mov_b32 v49, v39
    v_mov_b32 v50, v40
    v_mov_b32 v51, v41
    v_mov_b32 v23, -1.0
    s_mov_b32 s31, 15
.Lg_pick:
    s_mul_i32 s32, s31, 5
    s_and_b32 s32, s32, 15
    s_mul_i32 s33, s31, 11
    s_and_b32 s33, s33, 15
    s_and_b32 s34, s31, 1
    s_mul_i32 s34, s34, 6
    s_sub_u32 s35, 6, s34
    v_add_nc_u32 v2, s32, v21
    v_add_nc_u32 v3, s33, v22
    v_add_nc_u32 v4, s34, v2
    v_add_nc_u32 v5, s35, v3
    image_load v[8:10], v[2:3], s[64:71] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[12:14], v[4:5], s[64:71] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    v_sub_f32 v15, v8, v12
    v_sub_f32 v16, v9, v13
    v_sub_f32 v17, v10, v14
    v_add_f32_e64 v15, |v15|, |v16|
    v_add_f32_e64 v15, v15, |v17|
    v_min_f32 v15, 0x3df5c28f, v15          /* an icon counts no more than the edge of a road */
    v_cmp_gt_f32 vcc, v15, v23
    v_cndmask_b32 v23, v23, v15, vcc
    v_cndmask_b32 v24, v24, v2, vcc
    v_cndmask_b32 v25, v25, v3, vcc
    v_cndmask_b32 v32, v32, v8, vcc
    v_cndmask_b32 v33, v33, v9, vcc
    v_cndmask_b32 v34, v34, v10, vcc
    v_cndmask_b32 v36, v36, v12, vcc
    v_cndmask_b32 v37, v37, v13, vcc
    v_cndmask_b32 v38, v38, v14, vcc
    v_mov_b32 v7, s34
    v_cndmask_b32 v40, v40, v7, vcc
    v_mov_b32 v7, s35
    v_cndmask_b32 v41, v41, v7, vcc
    s_add_u32 s31, s31, -1
    s_cbranch_scc1 .Lg_pick
    image_load v28, v[24:25], s[4:11] dmask:0x8 dim:SQ_RSRC_IMG_2D
    v_cvt_f32_u32 v2, v24
    v_cvt_f32_u32 v3, v25
    v_subrev_f32 v2, s53, v2
    v_subrev_f32 v3, s54, v3
    v_fma_f32 v8, s50, v3, s51
    v_rcp_f32 v8, v8
    v_mul_f32_e64 v39, -v3, v8          /* Y */
    v_fma_f32 v8, s50, v39, 1.0
    v_mul_f32 v35, v2, v8               /* X */
    s_waitcnt vmcnt(0)
    v_cmp_lt_f32 vcc, 0.5, v28          /* and is there a map at all? */
    s_and_b64 s[56:57], s[56:57], vcc
    v_add_nc_u32 v21, 32, v21
    s_add_u32 s30, s30, -1
    s_cbranch_scc1 .Lg_set
    /* v2 to v4: turn, x, y to try; v52 to v54 the best of the round before, v26 to v28 the best so far; s58 = how many it leaves unexplained. The first one: it stands */
    v_mov_b32 v2, 0
    v_mov_b32 v3, 0
    v_mov_b32 v4, 0
    s_mov_b32 s58, 0
    s_mov_b32 s60, 0x3c449ba6           /* how far to both sides: turn, */
    s_mov_b32 s61, 4.0                  /*   ground */
    s_mov_b32 s59, 4                    /* rounds */
    s_mov_b32 s43, 4                    /* what it has to prove: see .Lg_found */
    s_mov_b32 s44, 6
.Lg_try:
    v_mul_f32 v5, -0.5, v2              /* the cosine */
    v_fma_f32 v5, v5, v2, 1.0
    v_fma_f32 v8, v5, v35, v3           /* turned and moved */
    v_fma_f32 v8, -v2, v39, v8
    v_fma_f32 v9, v2, v35, v4
    v_fmac_f32_e32 v9, v5, v39
    v_fma_f32 v10, s50, v9, 1.0
    v_rcp_f32 v10, v10
    v_mul_f32 v9, s52, v9
    v_fma_f32 v8, v8, v10, s53          /* back on the screen */
    v_fma_f32 v9, v9, v10, s54
    v_cvt_rpi_i32_f32 v8, v8
    v_cvt_rpi_i32_f32 v9, v9
    v_add_nc_u32 v10, v8, v40
    v_add_nc_u32 v11, v9, v41
    image_load v[12:14], v[8:9], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[15:17], v[10:11], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    v_fma_f32 v8, v5, v45, v3           /* turned and moved */
    v_fma_f32 v8, -v2, v49, v8
    v_fma_f32 v9, v2, v45, v4
    v_fmac_f32_e32 v9, v5, v49
    v_fma_f32 v10, s50, v9, 1.0
    v_rcp_f32 v10, v10
    v_mul_f32 v9, s52, v9
    v_fma_f32 v8, v8, v10, s53          /* back on the screen */
    v_fma_f32 v9, v9, v10, s54
    v_cvt_rpi_i32_f32 v8, v8
    v_cvt_rpi_i32_f32 v9, v9
    v_add_nc_u32 v10, v8, v50
    v_add_nc_u32 v11, v9, v51
    image_load v[18:20], v[8:9], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    image_load v[21:23], v[10:11], s[72:79] dmask:0x7 dim:SQ_RSRC_IMG_2D
    s_mov_b32 s46, 0
    s_waitcnt vmcnt(0)
    v_sub_f32 v12, v12, v32
    v_sub_f32 v13, v13, v33
    v_sub_f32 v14, v14, v34
    v_add_f32_e64 v12, |v12|, |v13|
    v_add_f32_e64 v12, v12, |v14|
    v_sub_f32 v15, v15, v36
    v_sub_f32 v16, v16, v37
    v_sub_f32 v17, v17, v38
    v_add_f32_e64 v15, |v15|, |v16|
    v_add_f32_e64 v15, v15, |v17|
    v_add_f32 v12, v12, v15
    v_cmp_lt_f32 vcc, 0x3ca3d70a, v12
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_cmp_lt_f32 vcc, 0x3d4ccccd, v12
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_cmp_lt_f32 vcc, 0x3dcccccd, v12
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_cmp_lt_f32 vcc, 0x3e4ccccd, v12
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_sub_f32 v18, v18, v42
    v_sub_f32 v19, v19, v43
    v_sub_f32 v20, v20, v44
    v_add_f32_e64 v18, |v18|, |v19|
    v_add_f32_e64 v18, v18, |v20|
    v_sub_f32 v21, v21, v46
    v_sub_f32 v22, v22, v47
    v_sub_f32 v23, v23, v48
    v_add_f32_e64 v21, |v21|, |v22|
    v_add_f32_e64 v21, v21, |v23|
    v_add_f32 v18, v18, v21
    v_cmp_lt_f32 vcc, 0x3ca3d70a, v18
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_cmp_lt_f32 vcc, 0x3d4ccccd, v18
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_cmp_lt_f32 vcc, 0x3dcccccd, v18
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    v_cmp_lt_f32 vcc, 0x3e4ccccd, v18
    s_bcnt1_i32_b64 s41, vcc
    s_add_u32 s46, s46, s41
    s_cmp_eq_u32 s59, 4
    s_cbranch_scc1 .Lg_stands
    s_cmp_lt_u32 s46, s58
    s_cselect_b32 s58, s46, s58
    s_cselect_b64 vcc, -1, 0
    v_cndmask_b32 v26, v26, v2, vcc
    v_cndmask_b32 v27, v27, v3, vcc
    v_cndmask_b32 v28, v28, v4, vcc
    s_add_u32 s36, s36, 1
    s_cmp_lt_i32 s36, 2
    s_cbranch_scc1 .Lg_next
    s_mov_b32 s36, -1
    s_add_u32 s37, s37, 1
    s_cmp_lt_i32 s37, 2
    s_cbranch_scc1 .Lg_next
    s_mov_b32 s37, -1
    s_add_u32 s38, s38, 1
    s_cmp_lt_i32 s38, 2
    s_cbranch_scc1 .Lg_next
    s_sub_u32 s60, s60, 0x800000        /* half as far */
    s_sub_u32 s61, s61, 0x800000
.Lg_round:
    v_mov_b32 v52, v26
    v_mov_b32 v53, v27
    v_mov_b32 v54, v28
    s_mov_b32 s36, -1
    s_mov_b32 s37, -1
    s_mov_b32 s38, -1
    s_add_u32 s59, s59, -1
    s_cbranch_scc0 .Lg_found
.Lg_next:
    v_cvt_f32_i32 v2, s36
    v_cvt_f32_i32 v3, s37
    v_cvt_f32_i32 v4, s38
    v_mul_f32 v2, s60, v2
    v_fma_f32 v3, v3, s61, v53
    v_fmac_f32_e32 v3, 0x43160000, v2   /* tried about a place 150 ahead of the player: turn and way to the side look alike there otherwise */
    v_add_f32 v2, v2, v52
    v_fma_f32 v4, v4, s61, v54
    s_branch .Lg_try
.Lg_stands:
    s_mov_b32 s62, s46
    s_mov_b32 s58, 0xffff
    s_cmp_lt_u32 s46, 8                /* nothing moves */
    s_cbranch_scc1 .Lg_found
    v_cvt_f32_u32 v26, s14              /* one of five: 1.4 degrees apart */
    v_mov_b32 v27, 0
    v_mov_b32 v28, 4.0
    v_add_f32 v26, 0xc2400000, v26      /* - 48 */
    v_mul_f32 v26, 0x3b482be9, v26
    s_cmp_lg_u32 s14, 24
    s_cbranch_scc1 .Lg_round
    /* The sixth goes on from what the pass of N-1 found: a car does not change its way from one picture to the next. Nothing found: straight ahead, fast */
    s_mov_b32 s45, 0x8fe940
    s_load_dwordx16 s[80:95], s[24:25], s45 glc dlc
    s_mov_b32 s45, 0x8fe980
    s_load_dwordx8 s[28:35], s[24:25], s45 glc dlc
    s_waitcnt lgkmcnt(0)
    s_cmp_lt_u32 s84, s80
    s_cselect_b64 s[80:81], s[84:85], s[80:81]
    s_cselect_b64 s[82:83], s[86:87], s[82:83]
    s_cmp_lt_u32 s88, s80
    s_cselect_b64 s[80:81], s[88:89], s[80:81]
    s_cselect_b64 s[82:83], s[90:91], s[82:83]
    s_cmp_lt_u32 s92, s80
    s_cselect_b64 s[80:81], s[92:93], s[80:81]
    s_cselect_b64 s[82:83], s[94:95], s[82:83]
    s_cmp_lt_u32 s28, s80
    s_cselect_b64 s[80:81], s[28:29], s[80:81]
    s_cselect_b64 s[82:83], s[30:31], s[82:83]
    s_cmp_lt_u32 s32, s80
    s_cselect_b64 s[80:81], s[32:33], s[80:81]
    s_cselect_b64 s[82:83], s[34:35], s[82:83]
    s_cmpk_lt_u32 s80, 0xffff
    s_cselect_b32 s81, s81, 0
    s_cselect_b32 s82, s82, 0
    s_cselect_b32 s83, s83, 0x41600000
    s_cselect_b32 s43, 5, 4             /* and what goes on has less to prove than what is new */
    s_cselect_b32 s44, 2, 6
    v_mov_b32 v26, s81                  /* whatever was there: no more than 7 degrees and 40 of the ground */
    v_mov_b32 v27, s82
    v_mov_b32 v28, s83
    v_max_f32 v26, 0xbdfa35dd, v26
    v_min_f32 v26, 0x3dfa35dd, v26
    v_max_f32 v27, 0xc2200000, v27
    v_min_f32 v27, 0x42200000, v27
    v_max_f32 v28, 0xc2200000, v28
    v_min_f32 v28, 0x42200000, v28
    s_mov_b32 s60, 0x3bc49ba6
    s_mov_b32 s61, 2.0
    s_branch .Lg_round
.Lg_found:
    s_cmp_eq_u64 s[56:57], -1
    s_cselect_b32 s62, s62, 0
    s_lshr_b32 s41, s62, s43            /* does it say more than standing still? */
    s_add_u32 s41, s41, s58
    s_add_u32 s41, s41, s44
    s_cmp_lt_u32 s41, s62
    s_cselect_b32 s63, s58, 0xffff
    s_lshr_b32 s41, s62, 3
    s_max_u32 s58, s58, s41
    s_sub_u32 s41, s58, s41
    s_cmp_lt_u32 s44, 6                 /* and among equals it goes first */
    s_cselect_b32 s41, s41, s63
    s_cmpk_eq_u32 s63, 0xffff
    s_cselect_b32 s58, s63, s41
    v_mov_b32 v25, s58
    s_lshl_b32 s41, s14, 1
    v_add_nc_u32 v55, s41, v55
    global_store_dwordx4 v55, v[25:28], s[16:17]
    s_branch .Lu_done
