/* (Included by test_fg_daemon.h.) The masks of the interface through the bridge. The loan itself is in test_fg_ui.h. */
static void ub_size(uint16_t w, uint16_t h) { fd_ctx.swap_w = w; fd_ctx.swap_h = h; }
static uint32_t ub_words(void) { return IM_KIT->e[FG_SH_HALF].pre_dw; }
static int ub_json(const char *what) { char j[720]; assert(vt_bridge_ui_json(j, sizeof(j)) < (int)sizeof(j)); return strstr(j, what) != NULL; }
