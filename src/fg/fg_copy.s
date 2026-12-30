/* fg_copy.s -- copies the motion vectors and the depth of one frame into memory of our own (gfx1013, wave64, 8x8).
 *
 * It runs inside the game's own command stream, right behind the game's upscaler, so it must leave no trace there:
 * it takes NO user data. The passes of one group of the game keep COMPUTE_USER_DATA_0/1 from the first of them, and a
 * foreign value there makes the next pass read its tables at a wrong address (GPU fault, seen by ViceFX). The four
 * image descriptors lie 0x80 bytes after the first instruction instead, and the shader finds them from its own address.
 *
 *   +0x80 game's motion vectors, +0xa0 game's depth, +0xc0 our motion vectors, +0xe0 our depth   (32 bytes each)
 * s0, s1 = group x, y (no user SGPRs in front of them); v0, v1 = position in the group. Texels outside an image are
 * dropped by the hardware, so sizes that are not a multiple of 8 are safe. */
.text
.globl fg_copy
.p2align 8
fg_copy:
    s_getpc_b64 s[2:3]                              /* = fg_copy + 4 */
    s_load_dwordx16 s[8:23], s[2:3], 0x7c
    s_load_dwordx16 s[24:39], s[2:3], 0xbc
    v_lshl_add_u32 v0, s0, 3, v0
    v_lshl_add_u32 v1, s1, 3, v1
    s_waitcnt lgkmcnt(0)
    image_load v[2:3], v[0:1], s[8:15] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_load v4, v[0:1], s[16:23] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_waitcnt vmcnt(0)
    image_store v[2:3], v[0:1], s[24:31] dmask:0x3 dim:SQ_RSRC_IMG_2D
    image_store v4, v[0:1], s[32:39] dmask:0x1 dim:SQ_RSRC_IMG_2D
    s_endpgm
