/* The view (vt_view.h) and the settings at the start (vt_remake.h) in the bridge and in the settings file: what turns them on, who goes first, what stays on the disk.
 * cc -DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/lfc -Isrc/vt src/tests/test_view_bridge.c src/core/build_profile.c src/core/xom_inject.c src/fg/fg_host.c src/vt/vt_config.c src/vt/vt_timecycle.c src/vt/vt_camera.c src/vt/vt_antidowngrade.c */
#undef NDEBUG
#include <assert.h>
#include "../vt/vt_bridge.c"
int  proc_read(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len) { (void)pid; (void)addr; (void)out; (void)len; return -1; }
int  proc_write(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len) { (void)pid; (void)addr; (void)data; (void)len; return -1; }
int  vt_web_get_local_ip(char *buf, size_t cap) { snprintf(buf, cap, "127.0.0.1"); return 0; }
int  vt_web_start(uint16_t port) { (void)port; return -1; }
int  vt_web_poll(int srv_fd, struct vt_state *st, int timeout_ms) { (void)srv_fd; (void)st; (void)timeout_ms; return 0; }
void vt_web_stop(int srv_fd) { (void)srv_fd; }
int  vt_mediatile_setup(uint16_t port, void (*log_fn)(const char *, const char *, ...)) { (void)port; (void)log_fn; return 0; }
#define BASE 0x58a08000ull
#define OBJ_  0x1003aa8cc0ull
#define TAB_ (BASE + 0x09f0d3e0ull)
#define PG   0x880004000ull
static uint64_t vptr_ = TAB_, tab_[VW_COPY_LEN / 8], cp_[VW_COPY_LEN / 8];
#define CP_ (BASE + VW_COPY)
#define IN_ (vptr_ == CP_ + VW_COPY_TAB && cp_[4 + 14] == PG + VW_AT)
 static uint8_t pg_[0x4000]; static int touched, nlog; static char last[4000];
static int trd(uint32_t p, uint64_t va, uint8_t *b, uint32_t n) {
    uint64_t q = 0; float cur = 50.0f, k = 1.0f; (void)p; touched++;
    assert(va != 0 && !xom_range_is_forbidden(va, n));
    memset(b, 0, n);
    if (IN_) memcpy(&k, pg_ + VW_AT + VW_D_K, 4);
    if (va == BASE + VW_WORD) q = OBJ_; else if (va == OBJ_) q = vptr_;
    else if (va >= CP_ && va + n <= CP_ + VW_COPY_LEN) { memcpy(b, (uint8_t *)cp_ + (va - CP_), n); return 0; }
    else if (va >= TAB_ - 16 && va + n <= TAB_ - 16 + sizeof(tab_)) { memcpy(b, (uint8_t *)tab_ + (va - TAB_ + 16), n); return 0; }
    else if (va == OBJ_ + 0x70) { memcpy(b, &cur, 4); return 0; }
    else if (va == OBJ_ + 0x1d0) { cur *= k; memcpy(b, &cur, 4); return 0; }
    else if (va >= PG && va + n <= PG + 0x4000) { memcpy(b, pg_ + (va - PG), n); return 0; }
    else return 0;
    memcpy(b, &q, n < 8 ? n : 8); return 0;
}
static int twr(uint32_t p, uint64_t va, const uint8_t *b, uint32_t n) { (void)p; assert(va >= PG && va + n <= PG + 0x4000); memcpy(pg_ + (va - PG), b, n); return 0; }
static int trw(uint32_t p, uint64_t va, uint32_t n) { (void)p; (void)n; return va < PG || va == OBJ_; }
static uint64_t tpg(uint32_t p) { (void)p; return PG; }
static int tdat(uint32_t p, uint64_t va, const uint8_t *b, uint32_t n) { (void)p; if (va == CP_) memcpy(cp_, b, n); else { assert(va == OBJ_ && n == 8); memcpy(&vptr_, b, 8); } return 0; }
static int ttab(uint32_t p, uint64_t va, uint64_t *v) { (void)p; assert(va >= TAB_ && va < TAB_ - 16 + sizeof(tab_)); *v = tab_[(va - TAB_ + 16) / 8]; return 0; }
static void tlog(const char *l, const char *f, ...) { va_list a; (void)l; va_start(a, f); vsnprintf(last, sizeof(last), f, a); va_end(a); nlog++; }
static unsigned long clk = 1000; static int steady = 1;
static void go(unsigned ms_) { for (unsigned i = 0; i < ms_; i += 50) { clk += 50; if (steady) g_fg_steady_ms += 50u; view_poll(clk); } }
static void begin(void) { vptr_ = TAB_; memset(cp_, 0, sizeof(cp_)); for (int i = 2; i < 40; i++) tab_[i] = BASE + 0x1000000u + 16u * (unsigned)i; tab_[16] = BASE + VW_FN; tab_[60] = 1u; memset(pg_, 0, sizeof(pg_)); touched = 0; view_begin(7u, BASE, 0, tpg, ttab, NULL, NULL); }
static void again(struct vt_config *c) { struct vt_config d; assert(vt_config_save(c, "vb.txt") == 0); vt_config_defaults(&d); assert(vt_config_load(&d, "vb.txt") == 0); *c = d; }
static int has(const char *w) { char b[16384]; FILE *f = fopen("vb.txt", "r"); size_t n; assert(f); n = fread(b, 1, sizeof(b) - 1, f); b[n] = 0; fclose(f); return strstr(b, w) != NULL; }
static void file(void) {
    struct vt_config c; FILE *f;
    vt_config_defaults(&c); assert(c.view_pct == 100u && !c.view_look && !c.view_mark && !c.gfx_start && !c.gfx_start_mark);
    again(&c); assert(!has("view_") && !has("gfx_start") && c.view_pct == 100u && !c.gfx_start);
    vt_config_set_kv(&c, "view_pct", "115"); vt_config_set_kv(&c, "gfx_start", "2"); assert(c.view_pct == 115u && c.gfx_start == 2u);
    c.view_mark = 2u; c.gfx_start_mark = 1u; again(&c); assert(c.view_pct == 115u && c.view_mark == 2u && c.gfx_start == 2u && c.gfx_start_mark == 1u);
    vt_config_set_kv(&c, "view_pct", "115"); vt_config_set_kv(&c, "gfx_start", "2"); vt_config_set_kv(&c, "view_mark", "0"); vt_config_set_kv(&c, "gfx_start_mark", "0");
    assert(c.view_mark == 2u && c.gfx_start_mark == 1u);             /* the whole list saved again is no new choice, and nobody takes the mark away from outside */
    vt_config_set_kv(&c, "view_pct", "110"); vt_config_set_kv(&c, "gfx_start", "0"); assert(!c.view_mark && !c.gfx_start_mark);
    vt_config_set_kv(&c, "view_pct", "79"); assert(c.view_pct == 100u); vt_config_set_kv(&c, "view_pct", "141"); assert(c.view_pct == 100u); vt_config_set_kv(&c, "view_pct", "0"); assert(c.view_pct == 100u);
    vt_config_set_kv(&c, "view_look", "7"); assert(!c.view_look); vt_config_set_kv(&c, "gfx_start", "9"); assert(!c.gfx_start);
    f = fopen("vb.txt", "w"); assert(f); fputs("cfg_rev=4\nview_mark=x\ngfx_start_mark=\n#\nview_pct=120\ngfx_start=2\ngfx_start_mark=7\n", f); fclose(f);
    vt_config_defaults(&c); vt_config_load(&c, "vb.txt"); assert(c.view_pct == 120u && c.view_mark == 2u && c.gfx_start_mark == 1u);
}
int main(void) {
    char j[256];
    vt_bridge_test_config = "vb.txt";
    file();
    for (size_t i = 0; i < vt_profile_count(); i++) if (vt_profile_by_index(i)->taa2u_rva == VR_FN) vt_profile_set(vt_profile_by_index(i));
    vt_config_defaults(&g_st.cfg);
    g_io.read_mem = trd; g_io.write_mem = twr; g_io.write_rw_mem = tdat; g_io.is_rw_va = trw; g_io.log_fn = tlog;
    g_st.game_attached = 1; g_st.xom_mode = 1; g_st.game_pid = 7; g_st.game_base = BASE; g_st.xom_fg_active = 1; g_xom_drawing = 1; g_xom_last_execs = 5u;
    begin(); go(100000); assert(!touched && !nlog);                                                                  /* as shipped: nothing */
    g_st.cfg.view_look = 1u; steady = 0; g_fg_steady_ms = 0u; go(60000); assert(!touched && g_vw.state == VW_WAIT);     /* frame generation is not in, or not for twenty seconds */
    g_fg_steady_ms = 19999u; go(1000); assert(!touched); g_fg_steady_ms = 20000u;
    g_st.cfg.low_auto = 1u; go(1000); assert(!touched); g_st.cfg.low_auto = 0u; g_gain.state = GN_BUSY; go(1000); assert(!touched); g_gain.state = GN_NONE;       /* the saved graphics, and what they give */
    g_xom_gfx_dirty = 1; go(1000); assert(!touched); g_xom_gfx_dirty = 0; g_xom_gfx_verify = 2u; go(1000); assert(!touched); g_xom_gfx_verify = 0u;
    g_st.cfg.render_mark = 1u; go(1000); assert(!touched); g_st.cfg.render_mark = 0u; steady = 1;
    g_rm.pid = 7u; g_rm.state = RM_RUN; assert(vt_bridge_images_remade()); g_rm.state = RM_STUCK; assert(vt_bridge_images_remade()); g_rm.state = RM_DONE; assert(!vt_bridge_images_remade());
    g_st.cfg.gfx_start_mark = 1u; g_rm.state = RM_LOOK; go(1000); assert(!touched); g_rm.state = RM_OFF; g_st.cfg.gfx_start_mark = 0u;
    /* the picture's own pass is new in this game: the view waits until that is over, and the other way round */
    g_tint_put = 1; go(5000); assert(!touched && tint_new() && tint_turn(clk));
    g_tint_put = 0; g_tint.pid = 7u; g_tint.want = (struct ft_want){ 1u, 1.0f, 1.0f, 0.0f, 0u }; g_tint.state = FT_LOOK; go(5000); assert(!touched && tint_busy());
    g_tint.state = FT_ON; go(5000); assert(!touched && tint_busy()); g_tint.state = FT_FAIL; assert(!tint_new()); g_tint.state = FT_ON; g_tint.known = 1u; assert(!tint_new() && !tint_busy());
    memset(&g_tint, 0, sizeof(g_tint));
    go(50); go(300); assert(vw_trying(&g_vw) && g_st.cfg.view_mark == 1u && !tint_turn(clk));
    go(20000); assert(tint_turn(clk)); g_rm.state = RM_LOOK; g_st.cfg.gfx_start_mark = 1u; assert(start_is_new() && !tint_turn(clk)); g_rm.state = RM_OFF; g_st.cfg.gfx_start_mark = 0u;
    assert(g_vw.state == VW_PASSED && !g_st.cfg.view_mark && vptr_ == TAB_);
    assert(vt_bridge_view_json(j, sizeof(j)) > 0 && !strcmp(j, "{\"state\":3,\"why\":0,\"want\":100,\"look\":1,\"in\":0,\"deg\":50.0,\"mark\":0}")); puts(j);
    vt_config_set_kv(&g_st.cfg, "view_pct", "115"); go(10000); assert(g_vw.state == VW_SEEN && g_st.cfg.view_mark == 2u && IN_);
    assert(vt_bridge_view_json(j, sizeof(j)) > 0 && strstr(j, "\"state\":5") && strstr(j, "\"in\":115,\"deg\":57.5,\"mark\":2")); puts(j);
    go(70000); assert(!g_st.cfg.view_mark);
    vt_config_set_kv(&g_st.cfg, "view_pct", "100"); go(1000); assert(vptr_ == TAB_ && g_vw.state == VW_PASSED);
    /* a game that fell: the next ones are left alone until another choice */
    vt_config_set_kv(&g_st.cfg, "view_pct", "120"); g_st.cfg.view_mark = 2u; begin(); go(100000); assert(!touched && g_vw.state == VW_FELL && g_st.cfg.view_mark == 2u);
    vt_config_set_kv(&g_st.cfg, "view_pct", "120"); go(100000); assert(!touched);
    vt_config_set_kv(&g_st.cfg, "view_pct", "110"); go(60000); assert(g_vw.state == VW_SEEN && g_vw.pct == 110u);
    assert(vt_bridge_start_json(j, sizeof(j)) > 0 && !strcmp(j, "{\"state\":0,\"want\":0,\"mark\":0}")); puts(j);
    puts("view in the bridge: ok"); return 0;
}
