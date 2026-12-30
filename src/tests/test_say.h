/* test_say.h -- vt_say.h in the daemon's real loop, a quarter of a second at a time: he changes something, the pretend game takes it, refuses it, takes it back,
 * goes to a menu or closes, and what the TV, the page and the log say has to be what the game has. Included by test_fg_daemon.h. */
extern int vt_bridge_say_json(char *buf, size_t cap);
extern void vt_bridge_say_key(const char *key);
static char     sa_tv[64][256];                     /* what the TV showed, */
static unsigned long sa_ms[64];                     /*   and when */
static uint32_t sa_n, sa_take, sa_refuse, sa_hits = 1u, sa_shots, sa_no_gen, sa_btn;
static int sa_answer(const char *t) {
    uint32_t lines = 1u;
    const char *p;
    assert(strncmp(t, "ViceLua Tuner. ", 11u) == 0 || strncmp(t, "ViceLua Tuner: ", 11u) == 0);
    for (p = t; *p; p++) lines += *p == '\n';
    if (strlen(t) > 190u || lines > 4u) printf("  too long (%zu, %u lines): %s\n", strlen(t), lines, t);
    assert(strlen(t) <= 190u && lines <= 4u && !strstr(t, "..") && !strstr(t, "(null)"));
    vt_bridge_test_ms += sa_take;                   /* the console takes its time */
    if (sa_refuse) { sa_refuse--; return -1; }
    assert(sa_n < 64u);
    sa_ms[sa_n] = vt_bridge_test_ms;
    snprintf(sa_tv[sa_n++], sizeof(sa_tv[0]), "%s", t);
    if (getenv("SAYV")) printf("    [%7.2f] %s\n", vt_bridge_test_ms / 1000.0, t);
    return 0;
}
static int sa_rd(uint64_t a, uint8_t *o, uint32_t n) {
    if (a == FD_BASE + vt_profile_get()->vt_pad_btn_rva && n == 4u) { memcpy(o, &sa_btn, 4u); return 0; }
    return aj_rd(a, o, n) == 0 ? 0 : ev_rd(a, o, n);
}
static int sa_wr(uint64_t a, const uint8_t *d, uint32_t n) { return aj_wr(a, d, n) == 0 ? 0 : ev_wr(a, d, n); }
static uint32_t sa_h = 1440u;                        /* the lines the game draws */
static void sa_size(void) {
    uint32_t td[4] = { 1u, 0u, 0u, 0u }, w = sa_h * 16u / 9u - 1u;
    td[1] = w << 30; td[2] = w >> 2 | (sa_h - 1u) << 14;
    memcpy(fd_mem + FG_VEL_TD_OFF, td, sizeof(td));
}
static void sa_go(uint32_t quarters, int world) {
    struct lk_page *p = (struct lk_page *)(void *)(fd_page + LK_PAGE_OFF);
    const struct fg_rt_ctrl *c = (const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF);
    uint32_t i, f;
    for (i = 0u; i < quarters; i++) {
        vt_bridge_test_ms += 250u;
        ((struct fg_pace_ctl *)(void *)(fd_mem + FG_SCHED_OFF))->pad_calls += 8u;    /* it reads its pad, in a menu too */
        sa_size();
        for (f = 0u; world && f < (aj_us < 20000u ? 9u : 7u + (i & 1u)); f++) {
            fd_frame(2u);
            if (c->fg_paused || sa_no_gen) fd_ctx.fg_flip_cnt--;
            if (ev_ptr == EV_CODE - LK_BELOW) { p->calls++; if (p->pub <= 1u) p->hits += sa_hits; }
        }
        fd_clock_n += world ? aj_us < 20000u ? 9u : 7u + (i & 1u) : 15u;
        aj_frame();
        vt_bridge_poll(0);
        aj_frame();
    }
}
static void sa_play(uint32_t s) { sa_go(s * 4u, 1); }
static void sa_menu(uint32_t s) { sa_go(s * 4u, 0); }
static void sa_open(void) {
    static const uint16_t one[] = { 692, 698, 707, 709, 714, 715, 716, 717, 718, 719, 720, 721, 722, 726, 727, 728, 729, 730, 731, 747, 748 };
    uint32_t i;
    memset(ev_arr, 0, sizeof(ev_arr));
    for (i = 0u; i < sizeof(one) / 2u; i++) ev_arr[one[i]] = 1.0f;
    ev_arr[702] = ev_arr[723] = ev_arr[724] = ev_arr[725] = 0.5f;
    memset(ev_code, 0, sizeof(ev_code));
    ev_ptr = FD_BASE + vt_profile_get()->taa2u_exec_rva;
    aj_new();
    fd_ctx.swap_w = 3840u; fd_ctx.swap_h = 2160u;
}
/* The settings of his that this is about are at the game's own; everything of ours is proven or off. */
static void sa_start(void) {
    struct vt_config *c;
    if (fd_st && fd_st->game_attached) vt_bridge_detach();
    unlink(fd_path); unlink(ev_look);
    aj_deaf = aj_ignore = sa_take = sa_refuse = sa_no_gen = sa_btn = 0u; sa_hits = 1u; sa_h = 1440u;
    fd_daemon();
    c = &fd_st->cfg;
    c->fg = 1u; c->fg_mode = 3u; c->hz_seen = 60u; c->fps = 30u; c->fg_copy = 4u; c->fg_climb = c->fg_tune = c->fg_image = c->fg_ui = c->fg_queue = 0u;
    fd_proven(0u); fd_daemon(); fd_proven(4u);
    sa_open();
    sa_menu(5u); sa_play(40u);
    sa_n = 0u;
}
static void sa_set(const char *k, const char *v) { vt_bridge_say_key(k); fd_post(k, v); }     /* as the page does it */
static void sa_slide(const char *k, float v) {      /* POST /api/sliders */
    struct vt_sliders *s = &fd_st->sliders;
    vt_bridge_say_key(k);
    *(strcmp(k, "saturation") == 0 ? &s->saturation : &s->bloom) = v;
    fd_st->cfg.sliders_custom = 1u;
    fd_st->cfg.sl_saturation = s->saturation; fd_st->cfg.sl_bloom = s->bloom;
    vt_build_shm(&fd_st->shm, fd_st->cfg.preset, s, fd_st->auto_lod);
    fd_st->on_live_update(fd_st);
}
static int sa_page(const char *want) {
    static char j[8192];
    const int n = vt_bridge_say_json(j, sizeof(j));
    assert(n > 0 && n < 7800 && !strchr(j, '\n') && !strchr(j, '\\') && j[n - 1] == '}');
    if (!strstr(j, want) && getenv("SAYV")) printf("  want %s\n  page: %s\n", want, j);
    return strstr(j, want) != NULL;
}
static int sa_said(uint32_t i, const char *what) {
    if (i >= sa_n || !strstr(sa_tv[i], what)) { printf("  notice %u of %u is not \"%s\": %s\n", i, sa_n, what, i < sa_n ? sa_tv[i] : "(none)"); return 0; }
    return 1;
}
#define SA(cond) do { if (!(cond)) { char j_[8192]; vt_bridge_say_json(j_, sizeof(j_)); printf("test_say.h:%d: %s\n  the other lane: %s\n  page: %s\n", __LINE__, #cond, fd_said, strstr(j_, "\"last\"") ? strstr(j_, "\"last\"") : j_); for (uint32_t q_ = 0u; q_ < sa_n; q_++) printf("  %.2f %s\n", sa_ms[q_] / 1000.0, sa_tv[q_]); assert(0); } } while (0)

static void test_sa_taken(void) {                   /* each kind of proof, one at a time */
    uint32_t i;
    unsigned long t;
    sa_start();
    sa_play(20u); SA(sa_n == 0u);                   /* nothing touched, nothing said */
    t = vt_bridge_test_ms; sa_set("fg", "0"); SA(sa_n == 0u && sa_page("\"fg\":[1,0,\"\",1]"));       /* not before the proof */
    sa_play(6u); SA(sa_n == 1u && sa_said(0u, "ViceLua Tuner. Cuadros por segundo: 30, como el juego.\nComprobado. 30 reales por segundo, promedio de ") && sa_ms[0] - t <= 2600u && sa_page("\"fg\":[3,"));
    SA(strstr(fd_log, "OK say: fg=30, como el juego: measured") && strstr(fd_log, "paused 1 mode 1") && strstr(fd_log, " 0 generated + 30 drawn/s"));
    sa_n = 0u; sa_play(5u); sa_set("fg", "1"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "de 30 a 60.\nComprobado. 30 reales y 60 en pantalla, promedio de "));
    sa_n = 0u; sa_play(5u); sa_set("fg_mode", "1"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Modo: Suave x2.\nEl juego tiene ese modo y crea 30"));
    sa_n = 0u; sa_play(5u); sa_set("low_shadows", "2"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Sombras: muy bajas.\nPuesto. Para medirlo, quédate quieto 5 segundos antes y después de cambiarlo.") && !strstr(sa_tv[0], "Comprobado") && sa_page("\"low_shadows\":[4,"));
    sa_n = 0u; sa_play(5u); sa_set("low_reflections", "1"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "No cambia nada: tu consola ya lo trae así.") && !strstr(sa_tv[0], "Comprobado"));
    sa_n = 0u; sa_play(5u); sa_set("lod_scale", "70"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Distancia de dibujado: 70 %.\nEl juego la tiene en 70 %."));
    sa_n = 0u; sa_play(5u); sa_set("shortcuts", "0"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Atajos del mando: apagados.\nGuardado en la consola."));
    sa_n = 0u; sa_play(5u); sa_set("shortcuts", "0"); sa_play(6u); SA(sa_n == 1u);        /* the same again is a question too */
    sa_n = 0u; sa_play(5u); sa_set("fg_enhanced_hud", "1"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "No cambia nada en tu copia del juego."));
    /* the drawing size: now it is saved; in the next game it is measured, and that is said without being asked */
    sa_n = 0u; sa_play(5u); sa_set("res_pct", "58"); sa_play(6u);
    SA(sa_n == 1u && sa_said(0u, "Resolución interna: 1260p.\nCierra el juego y vuelve a abrirlo.") && sa_page("\"res_pct\":[6,"));
    vt_bridge_detach(); sa_menu(5u); SA(sa_n == 1u); sa_h = 1260u; sa_open(); sa_menu(10u); sa_play(20u);
    SA(sa_n == 2u && sa_said(1u, "Resolución interna: 1260p.\nComprobado. El juego ya dibuja a 2240x1260.") && sa_page("\"res_pct\":[3,"));
    /*   and when it is not what the game draws: that */
    sa_n = 0u; sa_set("res_pct", "50"); sa_play(6u); vt_bridge_detach(); sa_open(); sa_play(30u);
    for (i = 0u; i < sa_n && !strstr(sa_tv[i], "no la tomó"); i++) { } SA(i < sa_n && sa_said(i, "1080p.\nNo quedó puesto. El juego no la tomó y dibuja a 1260p."));
    vt_bridge_detach();
}
static void test_sa_not(void) {                     /* refused, and taken back */
    sa_start();
    sa_start(); aj_ignore = 1u; sa_set("low_shadows", "1"); sa_play(14u); aj_ignore = 0u;
    SA(sa_n >= 1u && sa_said(sa_n - 1u, "Sombras: bajas.\nNo quedó puesto. El juego no lo aceptó"));
    sa_start(); sa_no_gen = 1u; sa_set("fg_mode", "1"); sa_play(14u); sa_no_gen = 0u;
    SA(sa_n == 2u && sa_said(1u, "Modo: Suave x2.\nNo quedó puesto. Casi no se crean imágenes."));
    /* the game puts its own back five seconds later */
    sa_start(); sa_set("low_shadows", "1"); sa_play(5u); SA(sa_n == 1u && sa_said(0u, "Puesto. ")); gfx_own_values(); sa_play(3u);
    SA(sa_n == 2u && sa_said(1u, "Sombras: bajas.\nNo quedó puesto. El juego volvió a poner lo suyo.") && strstr(fd_log, "taken back by the game"));
    /* the colours: in, and the picture's numbers go through ours; and our piece is there and does nothing */
    sa_start(); sa_set("dark_edges", "1"); sa_play(60u);
    SA(sa_n >= 1u && sa_said(sa_n - 1u, "Franjas oscuras: quitar.\nComprobado. El juego lo recibe en cada cuadro. Si el cielo titila, vuelve a Original.") && sa_page("\"dark_edges\":[3,"));
    sa_n = 0u; sa_hits = 0u; sa_slide("saturation", 1.4f); sa_play(15u); sa_hits = 1u;
    SA(sa_n == 2u && sa_said(1u, "Saturación: 1,40.\nNo quedó puesto. El juego no usa los valores nuevos."));
    sa_n = 0u; sa_play(5u); sa_n = 0u; sa_slide("saturation", 1.2f); sa_play(5u); SA(sa_n == 1u && sa_said(0u, "Saturación: 1,20.\nComprobado. El juego lo recibe en cada cuadro. Mira los colores."));
    vt_bridge_detach();
}
static void test_sa_menu(void) {
    unsigned long at;
    uint32_t i;
    sa_start(); sa_menu(3u); sa_set("low_shadows", "1"); sa_menu(20u);
    SA(sa_n == 1u && sa_said(0u, "Guardado. Entra solo en cuanto vuelvas a jugar.") && sa_page("\"low_shadows\":[2,"));
    sa_play(6u); SA(sa_n == 2u && sa_said(1u, "Sombras: bajas.\nPuesto. ") && sa_ms[1] - sa_ms[0] < 25000u);
    /* the pad, in a menu: there is nothing to switch off */
    sa_menu(5u); sa_n = 0u; sa_btn = 0xc40u; sa_go(10u, 0); sa_btn = 0u; sa_menu(6u);
    SA(!fd_st->cfg.fg && sa_n == 1u && sa_said(0u, "30, como el juego.\nGuardado. Aquí no hay nada que apagar: el juego está en un menú."));
    sa_play(6u); SA(sa_n == 2u && sa_said(1u, "30 reales por segundo"));
    sa_n = 0u; sa_btn = 0xc40u; sa_go(1u, 1); sa_btn = 0u; sa_play(6u);       /* on again: a press is enough */
    SA(fd_st->cfg.fg && sa_n == 1u && sa_said(0u, "ViceLua Tuner. Cuadros por segundo: de 30 a 60.\nComprobado."));
    sa_n = 0u; sa_play(5u); sa_btn = 0xc80u; sa_go(1u, 1); sa_btn = 0u; sa_play(5u); SA(sa_n == 1u && sa_said(0u, "ViceLua Tuner. Ese atajo no hace nada.\nCon L1 + R1: derecha marca el momento; abajo, 2 segundos, apaga la generación de cuadros."));
    sa_btn = 0xc80u; sa_go(1u, 1); sa_btn = 0u; sa_play(5u); SA(sa_n == 1u);  /* not every time */
    sa_btn = 0xc10u; sa_go(1u, 1); sa_btn = 0u; sa_play(5u); SA(sa_n == 1u && fd_st->cfg.fg && fd_st->cfg.fg_mode == 1u);     /* up is one of them now */
    /* the game closes in between: never "comprobado", and the answer comes in the next one */
    sa_start(); sa_set("low_volumetric", "1"); sa_set("lod_scale", "70"); at = vt_bridge_test_ms; vt_bridge_detach(); sa_menu(10u);
    SA(vt_bridge_test_ms > at && sa_n == 1u && sa_said(0u, "2 cambios:\nNubes y niebla: ligeras, al abrir el juego.\nDistancia de dibujado: 70 %, al abrir el juego."));
    sa_open(); sa_menu(20u); sa_play(40u);
    for (i = 1u, at = 0u; i < sa_n; i++) at |= (strstr(sa_tv[i], "Distancia de dibujado: 70 %") && (strstr(sa_tv[i], "El juego la tiene") || strstr(sa_tv[i], "puesto") || strstr(sa_tv[i], "Todos puestos")) ? 1u : 0u) | (strstr(sa_tv[i], "Nubes y niebla: ligeras") && (strstr(sa_tv[i], "Puesto") || strstr(sa_tv[i], "puesto")) ? 2u : 0u);
    SA(at == 3u && sa_n <= 4u);
    /* chosen with the game closed */
    sa_n = 0u; vt_bridge_detach(); sa_set("low_bvh", "1"); sa_menu(5u); SA(sa_n == 1u && sa_said(0u, "Trazado de rayos: ligero.\nSe verá al abrir el juego."));
    sa_open(); sa_play(40u); SA(sa_said(sa_n - 1u, "Trazado de rayos: ligero.\nPuesto"));
    vt_bridge_detach();
}
/* L1 + R1 + down (test_un_modo.h has the times): what he reads */
static void test_sa_hold(void) {
    uint32_t i;
    sa_start();
    sa_btn = 0xc40u; sa_go(3u, 1); sa_btn = 0u; sa_play(6u);
    SA(fd_st->cfg.fg && sa_n == 1u && sa_said(0u, "ViceLua Tuner. La generación de cuadros sigue encendida.\nPara apagarla, mantén L1 + R1 + abajo 2 segundos."));
    for (i = 0u; i < 6u; i++) { sa_btn = 0xc40u; sa_go(3u, 1); sa_btn = 0u; sa_play(8u); }
    SA(sa_n == 1u);                                 /* once a minute */
    sa_play(20u); sa_btn = 0xc40u; sa_go(3u, 1); sa_btn = 0u; sa_play(6u); SA(sa_n == 2u && sa_said(1u, "sigue encendida."));
    sa_n = 0u; sa_btn = 0xc40u; sa_go(10u, 1); sa_btn = 0u; sa_play(6u);
    SA(!fd_st->cfg.fg && sa_n == 1u && sa_said(0u, "Cuadros por segundo: 30, como el juego.\nComprobado. 30 reales por segundo, promedio de "));
    vt_bridge_detach();
}
static void test_sa_many(void) {
    static const char *const K[] = { "low_shadows", "low_volumetric", "low_bvh", "lod_scale", "fg_mode", "shortcuts", "res_pct" }, *const V[] = { "2", "1", "1", "80", "1", "0", "58" };
    uint32_t i, n;
    char v[8];
    /* ten in a second: one answer, about the last */
    sa_start(); for (i = 0u; i < 10u; i++) { snprintf(v, sizeof(v), "%u", 100u - 5u * i); sa_set("lod_scale", v); vt_bridge_test_ms += 60u; sa_go(i & 1u, 1); }
    sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Distancia de dibujado: 55 %.\nEl juego la tiene"));
    /* a slider that moves for six seconds */
    sa_set("dark_edges", "1"); sa_play(115u); sa_n = 0u;
    for (i = 0u; i < 60u; i++) { sa_slide("saturation", 1.0f + 0.01f * (float)(i + 1u)); vt_bridge_test_ms += 100u; if (i % 3u == 0u) sa_go(1u, 1); }
    SA(sa_n == 0u); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Saturación: 1,60.\nComprobado."));
    /* a profile sets the others: one */
    sa_n = 0u; sa_play(5u); vt_bridge_say_key("preset"); fd_st->cfg.preset = 4u; vt_sliders_from_preset(&fd_st->sliders, 4u); fd_st->cfg.sliders_custom = 0u;
    vt_build_shm(&fd_st->shm, 4u, &fd_st->sliders, fd_st->auto_lod); fd_st->on_live_update(fd_st); sa_play(6u);
    SA(sa_n == 1u && sa_said(0u, "Perfil de color: Noche clara.\nComprobado."));
    /* seven at once, and the mode is the one that is there already */
    sa_start(); for (i = 0u; i < 7u; i++) { vt_bridge_say_key(K[i]); assert(vt_config_set_kv(&fd_st->cfg, K[i], V[i]) == 0); } fd_st->on_config_save(fd_st); sa_play(8u);
    SA(sa_n == 1u && sa_said(0u, "ViceLua Tuner. 6 cambios: 4 puestos, 1 guardado, 1 al abrir el juego."));
    /* one after the other, faster than anybody can read: never two within four seconds, and the last state is the one that stays */
    sa_n = 0u; for (i = 0u; i < 40u; i++) { sa_set("low_shadows", i & 1u ? "1" : "3"); sa_go(5u, 1); } sa_play(8u);
    for (n = 1u; n < sa_n; n++) SA(sa_ms[n] - sa_ms[n - 1u] >= 4000u);
    SA(sa_n >= 1u && sa_n < 14u && sa_said(sa_n - 1u, "Sombras: bajas.\nPuesto."));
    /* the last ten, the newest first */
    SA(sa_page("\"last\":[[") && sa_page(",4,\"Sombras: bajas. Puesto. Para medirlo, quédate quieto 5 segundos antes y después de cambiarlo.\"]"));
    vt_bridge_detach();
}
static void test_sa_slow(void) {                    /* the console's side */
    uint32_t i;
    sa_start(); sa_refuse = 1u; sa_set("lod_scale", "70"); sa_play(9u); SA(sa_n == 1u && sa_said(0u, "El juego la tiene en 70 %"));       /* not taken: once more */
    sa_refuse = 100u; sa_play(5u); sa_set("lod_scale", "80"); sa_play(30u); SA(sa_n == 1u && sa_refuse >= 97u); sa_refuse = 0u;
    sa_start(); sa_take = 180u;
    for (i = 0u; i < 5u; i++) { sa_set("lod_scale", i & 1u ? "80" : "70"); sa_play(8u); }
    SA(sa_n == 2u && strstr(fd_log, "no more of them in this run"));            /* twice, and then no more: nothing else may wait for them */
    SA(sa_page("\"lod_scale\":[4,"));                                         /* the page goes on */
    /* what he chose for the TV. The page and the log have all of it anyway */
    sa_start(); sa_set("tv_msgs", "1"); sa_play(6u); SA(sa_n == 1u && sa_said(0u, "Mensajes en la TV: solo lo importante."));
    sa_set("lod_scale", "90"); sa_play(8u); SA(sa_n == 1u && sa_page("\"lod_scale\":[4,"));
    aj_ignore = 1u; sa_set("low_shadows", "1"); sa_play(20u); aj_ignore = 0u; SA(sa_n == 2u && sa_said(1u, "No quedó puesto"));
    sa_btn = 0xc40u; sa_go(10u, 1); sa_btn = 0u; sa_play(6u); SA(sa_n == 3u && sa_said(2u, "30, como el juego."));
    sa_set("tv_msgs", "0"); sa_play(6u); SA(sa_n == 4u && sa_said(3u, "ninguno.\nGuardado. Solo avisará de caídas y peligros."));
    aj_ignore = 1u; sa_set("low_shadows", "2"); sa_play(20u); aj_ignore = 0u; SA(sa_n == 4u);
    {   /* and it survives */
        struct vt_config c;
        assert(vt_config_load(&c, fd_path) == 0 && c.tv_msgs == 0u && vt_config_set_kv(&c, "tv_msgs", "9") == 0 && c.tv_msgs == 2u);
        vt_config_defaults(&c); assert(c.tv_msgs == 2u);
    }
    vt_bridge_detach();
}
static uint32_t sa_rand(uint32_t *r) { *r = *r * 1103515245u + 12345u; return *r >> 16; }
/* What was proven stays so for an hour of play and menus, on the page as well, and nobody talks. */
static void test_sa_steady(void) {
    static const char *const P[] = { "\"low_shadows\":[4,", "\"lod_scale\":[4,", "\"fg\":[3,", "\"fg_mode\":[4,", "\"dark_edges\":[3,", "\"saturation\":[3," };
    uint32_t i, k;
    sa_start(); sa_set("low_shadows", "2"); sa_set("lod_scale", "70"); sa_set("fg", "0"); sa_set("fg", "1"); sa_set("fg_mode", "1"); sa_set("dark_edges", "1"); sa_slide("saturation", 1.3f);
    sa_play(130u); sa_n = 0u;
    for (i = 0u; i < 360u; i++) {
        if (i % 9u == 8u) sa_menu(7u); else sa_play(10u);
        vt_bridge_test_ms += i * 37u % 250u;
        for (k = 0u; k < sizeof(P) / sizeof(P[0]); k++) SA(sa_page(P[k]));
    }
    SA(sa_n == 0u);
    vt_bridge_detach();
}
/* Anything at any moment: what is called proven is what the game has at that moment, and the TV is never crowded. */
static void test_sa_random(void) {
    static const char *const K[] = { "shortcuts", "low_shadows", "low_volumetric", "low_bvh", "lod_scale", "fg", "fg_mode", "reflex", "dark_edges" };
    uint32_t i, k, r = getenv("SAR") ? (uint32_t)atoi(getenv("SAR")) : 12345u, proven = 0u;
    char v[8];
#define SA_R(n) (sa_rand(&r) % (n))
    sa_start();
    for (i = 0u; i < 400u; i++) {
        k = SA_R(12u);
        if (k < 9u) {
            const uint32_t x = k == 4u ? 60u + 10u * (SA_R(4u)) : k == 1u ? SA_R(5u) : k == 6u ? 1u + 2u * (SA_R(2u)) : k == 7u ? SA_R(3u) : SA_R(2u);
            snprintf(v, sizeof(v), "%u", x); sa_set(K[k], v);
        } else if (k == 9u) gfx_own_values();
        else if (k == 10u && i % 5u == 0u) { vt_bridge_detach(); sa_menu(3u); sa_open(); }
        sa_go(1u + SA_R(40u), SA_R(4u) != 0u);
        if (sa_n > 40u) sa_n = 0u;
        for (uint32_t q = 1u; q < sa_n; q++) assert(sa_ms[q] - sa_ms[q - 1u] >= 4000u);
        /* the page against the game itself, for what was changed last and has had its time */
        if (i % 7u) continue;
        sa_play(25u);
        if (sa_page("\"low_shadows\":[4,")) { assert(gfx_u32(0x0c64u) == (fd_st->cfg.low_shadows % 4u ? 1u : 2u)); proven++; }
        if (sa_page("\"lod_scale\":[4,")) { assert(fabsf(aj_lod - (fd_st->cfg.lod_scale ? (float)fd_st->cfg.lod_scale / 100.0f : 1.0f)) < 0.005f); proven++; }
        if (sa_page("\"dark_edges\":[3,") && fd_st->cfg.dark_edges) { assert(ev_ptr == EV_CODE - LK_BELOW); proven++; }
        if (sa_page("\"fg\":[3,")) { assert(((const struct fg_rt_ctrl *)(const void *)(fd_page + XOM_FG_CTRL_PAGE_OFF))->fg_paused == !fd_st->cfg.fg); proven++; }
    }
    if (getenv("SAYV")) printf("  %u times something was called proven\n", proven);
    assert(proven > 100u);
    vt_bridge_detach();
#undef SA_R
}
/* As it is released: the colours and the bands do not reach the picture of a protected copy, and nothing says that they do, in the game or before it. */
extern int vt_bridge_test_colours;
static void test_sa_closed(void) {
    vt_bridge_test_colours = 0;
    sa_start(); sa_set("dark_edges", "1"); sa_play(20u);
    SA(sa_n == 1u && sa_said(0u, "Franjas oscuras: quitar.\nNo quedó puesto. En tu copia del juego esto no llega a la imagen.") && sa_page("\"dark_edges\":[8,") && !strstr(sa_tv[0], "Comprobado"));
    sa_n = 0u; sa_set("dark_edges", "0"); sa_play(8u); SA(sa_n == 1u && !strstr(sa_tv[0], "Comprobado") && sa_said(0u, "El juego usa las suyas."));
    sa_n = 0u; sa_slide("saturation", 1.4f); sa_play(8u); SA(sa_n == 1u && sa_said(0u, "no llega a la imagen") && ev_ptr == FD_BASE + vt_profile_get()->taa2u_exec_rva);
    vt_bridge_detach(); fd_st->cfg.xom_seen = 1u; sa_n = 0u; sa_set("dark_edges", "1"); sa_menu(6u); SA(sa_page("\"dark_edges\":[8,"));
    vt_bridge_test_colours = 1;
}
/* From the check of 28-12: what belongs to no value of ours is not called ours, and a game that closed takes no proof back. */
static void test_sa_check(void) {
    uint32_t i;
    /* the bands are ours, the colour is the game's own again: "it is written in every frame" would be about the bands */
    sa_start(); sa_set("dark_edges", "1"); sa_play(110u); sa_slide("saturation", 1.3f); sa_play(8u);
    sa_n = 0u; sa_slide("saturation", 1.0f); sa_play(8u);
    SA(sa_n == 1u && sa_said(0u, "Saturación: 1,00.\nComprobado. Es el valor original") && !strstr(sa_tv[0], "cada cuadro"));
    sa_n = 0u; sa_play(5u); vt_bridge_say_key("preset"); fd_st->cfg.preset = 0u; vt_sliders_from_preset(&fd_st->sliders, 0u); fd_st->cfg.sliders_custom = 0u;
    vt_build_shm(&fd_st->shm, 0u, &fd_st->sliders, fd_st->auto_lod); fd_st->on_live_update(fd_st); sa_play(8u);
    SA(sa_n == 1u && sa_said(0u, "Perfil de color: original.\nComprobado. El juego dibuja con los suyos."));
    /* one press is one answer: what else changes its state because of it is for the page */
    sa_start(); sa_set("reflex", "2"); sa_play(30u); sa_set("fg_mode", "1"); sa_play(8u);
    sa_n = 0u; sa_btn = 0xc40u; sa_go(10u, 1); sa_btn = 0u; sa_play(12u);
    SA(sa_n == 1u && sa_said(0u, "Cuadros por segundo: 30, como el juego.\nComprobado.") && sa_page("\"fg_mode\":[7,") && sa_page("\"reflex\":[7,"));
    sa_n = 0u; sa_btn = 0xc40u; sa_go(1u, 1); sa_btn = 0u; sa_play(12u);
    SA(sa_n == 1u && sa_said(0u, "Cuadros por segundo: de 30 a 60.\nComprobado.") && sa_page("\"fg_mode\":[4,"));
    /* four with the same end are one sentence */
    vt_bridge_detach(); sa_n = 0u; sa_set("low_bvh", "1"); sa_set("low_shadows", "1"); sa_set("low_volumetric", "1"); sa_set("lod_scale", "70"); sa_menu(6u);
    SA(sa_n == 1u && sa_said(0u, "ViceLua Tuner. 4 cambios guardados.\nSe verán al abrir el juego."));
    /* proven, not said yet, and the game closes */
    sa_start(); sa_set("low_shadows", "1"); sa_play(3u); SA(sa_n == 1u);
    sa_set("low_volumetric", "1");
    for (i = 0u; i < 12u && !sa_page("\"low_volumetric\":[4,"); i++) sa_go(1u, 1);
    SA(i < 12u && sa_n == 1u); vt_bridge_detach(); sa_menu(8u);
    SA(sa_n == 2u && sa_said(1u, "Nubes y niebla: ligeras.\nSe verá al abrir el juego.") && !strstr(sa_tv[1], "antes de poder"));
}
/* What a graphics setting gives (vt_gain.h), in the whole loop: said once, on the page with its hour, in the recording, gone with the game. */
extern int vt_bridge_gain_json(char *buf, size_t cap);
static uint32_t sg_sub, sg_tail, sg_move, sg_light = 0u, sg_us = 4200000000u;
static int32_t  sg_stick;
static void sg_go(uint32_t quarters, int world) {
    struct fg_jit *j = (struct fg_jit *)(void *)(fd_mem + FG_JIT_OFF);
    struct fg_pace_ctl *p = (struct fg_pace_ctl *)(void *)(fd_mem + FG_SCHED_OFF);
    uint32_t i, f;
    for (i = 0u; i < quarters; i++) {
        const uint32_t v = sg_move ? 0x41200000u : 0u, tail = sg_light && g_vgame.gfx_mgr_mem[0x0d55u] == 0u ? sg_tail - sg_light : sg_tail;     /* without the traced shadows the GPU ends sooner */
        memcpy(fd_mem + FG_DESC0_OFF + 0xd0u, &v, 4u);
        for (f = 0u; world && f < 8u; f++) {
            const uint32_t ix = j->ix + 1u, s = sg_sub + (ix * 37u) % 200u, d = s + 2000u + tail + (ix * 91u) % 300u;
            sg_us += 33367u;
            j->rel_us[ix % 8u] = sg_us; j->done_us[ix % 8u] = sg_us + d; j->slot_ix[ix % 4u] = ix; j->slot_sub_us[ix % 4u] = sg_us + s;
            j->ix = j->done_ix = ix; j->lock = j->on = j->proved = 1u; j->pass_us = 2000u; j->mean_us = 33400u; j->lag_us = 90000u;
            p->pad_rx = sg_stick;
        }
        sa_go(1u, world);
    }
}
static int sg_page(const char *want) {
    char j[768];
    const int n = vt_bridge_gain_json(j, sizeof(j));
    assert(n > 0 && n < (int)sizeof(j) && strlen(j) == (size_t)n && j[n - 1] == '}');
    if (!strstr(j, want)) printf("  gain: %s\n  want: %s\n", j, want);
    return strstr(j, want) != NULL;
}
static void sg_start(void) {
    sa_start();
    sg_sub = 61000u; sg_tail = 5500u; sg_light = 4000u; sg_move = 0u; sg_stick = 0;
    sg_go(40u, 1);
    sa_n = 0u;
}
static void test_sa_gain(void) {
    unsigned long t;
    uint32_t i;
    sg_start(); SA(sg_page("{\"busy\":0,\"low_shadows\":[],\"low_reflections\":[],\"low_volumetric\":[],\"low_bvh\":[]}"));
    /* standing still: one notice, with the number, within seven seconds; the page keeps it beside its level */
    t = vt_bridge_test_ms; sa_set("low_shadows", "4"); sg_go(10u, 1); SA(sa_n == 0u && sg_page("\"busy\":1") && sa_page("\"low_shadows\":[1,0,\"Puesto. Midiendo lo que ayuda: quédate quieto unos segundos.\",1]"));
    sg_go(40u, 1); SA(sa_n == 1u && sa_said(0u, "ViceLua Tuner. Sombras: sin trazado de rayos.\nPuesto. La tarjeta gráfica termina 4 ms antes en cada cuadro.") && sa_ms[0] - t <= 7000u);
    SA(sg_page("\"low_shadows\":[[4,1,4,") && sa_page("\"low_shadows\":[4,") && strstr(fd_log, "INFO gain: low_shadows 0->4: sooner"));
    /* back: the same difference from the other side; the row is still about level 4, and no level 0 */
    sa_set("low_shadows", "0"); sg_go(50u, 1); SA(sa_n == 2u && sa_said(1u, "Sombras: originales.\nPuesto. La tarjeta gráfica termina 4 ms después en cada cuadro.") && sg_page("\"low_shadows\":[[4,1,4,") && !strstr(fd_log, "0->0"));
    /* a level that gives nothing here, and one after it without the original in between */
    sa_set("low_shadows", "1"); sg_go(50u, 1); SA(sa_n == 3u && sa_said(2u, "Sombras: bajas.\nPuesto. Aquí cambia menos de 1 ms en cada cuadro.") && sg_page("\"low_shadows\":[[1,3,0,"));
    sa_set("low_shadows", "3"); sg_go(50u, 1); SA(sa_n == 4u && sa_said(3u, "mínimas.\nPuesto. La tarjeta gráfica termina 4 ms antes") && sg_page("[3,1,4,"));
    { char j[768]; vt_bridge_gain_json(j, sizeof(j)); const char *q = strstr(j, "[3,1,4,"); SA(q && strncmp(strchr(q, ']') - 2, ",1]", 3) == 0); }      /* against level 1 */
    /* the GPU has time to spare: that is said, and it does not take the place of a number */
    sa_set("low_shadows", "0"); sg_go(50u, 1); sg_tail = 4100u; sg_light = 4000u; sg_tail = 500u; sg_light = 0u; sg_go(50u, 1); sa_n = 0u;
    sa_set("low_shadows", "4"); sg_go(50u, 1); SA(sa_n == 1u && sa_said(0u, "Puesto. Aquí no cambia el rendimiento: la tarjeta gráfica iba sobrada.") && sg_page("[4,1,4,"));
    /* done with the commands afterwards: it is that much or more */
    sg_start(); sg_light = 5400u; sa_set("low_shadows", "4"); sg_go(50u, 1); SA(sa_n == 1u && sa_said(0u, "Puesto. La tarjeta gráfica termina al menos 5 ms antes en cada cuadro.") && sg_page("\"low_shadows\":[[4,5,5,"));
    /* he moves while it measures: said at once, no number; the camera, and the thumb alone */
    sg_start(); sa_set("low_shadows", "4"); sg_go(8u, 1); sg_move = 1u; sg_go(24u, 1); sg_move = 0u; SA(sa_n == 1u && sa_said(0u, "Puesto. Para medirlo, quédate quieto 5 segundos antes y después de cambiarlo.") && sg_page("\"low_shadows\":[]"));
    sg_start(); fd_st->cfg.fg_measure = 1u; sg_go(20u, 1); sa_n = 0u; sa_set("low_shadows", "4"); sg_go(8u, 1); sg_stick = 90; sg_go(24u, 1); SA(sa_n == 1u && sa_said(0u, "quédate quieto 5 segundos antes") && sg_page("\"low_shadows\":[]"));
    sg_stick = 12; sg_go(40u, 1); sa_n = 0u; sa_set("low_shadows", "0"); sg_go(50u, 1); sg_stick = 0; SA(sa_n == 1u && sa_said(0u, "4 ms después")); fd_st->cfg.fg_measure = 0u;      /* a thumb that only rests there */
    /* the road falls away at the same moment */
    sg_start(); sg_light = 0u; sa_set("low_shadows", "4"); sg_sub = 57000u; sg_tail = 500u; sg_go(60u, 1); SA(sa_n == 1u && sa_said(0u, "Puesto. No se pudo medir: la calle cambió al mismo tiempo.") && sg_page("\"low_shadows\":[]"));
    /* something else at the same time */
    sg_start(); sa_set("low_shadows", "4"); sg_go(6u, 1); sa_set("lod_scale", "70"); sg_go(60u, 1); SA(sa_n == 1u && sa_page("No se pudo medir: otra cosa cambió al mismo tiempo.") && sg_page("\"low_shadows\":[]"));
    /* two at once: one answer for both, and no level gets the number */
    sg_start(); vt_bridge_say_key("low_shadows"); vt_bridge_say_key("low_volumetric"); fd_st->cfg.low_shadows = 3u; fd_st->cfg.low_volumetric = 1u; fd_st->on_config_save(fd_st); sg_go(60u, 1);
    SA(sa_n == 1u && sa_said(0u, "2 cambios:\nSombras: mínimas, puesto.\nNubes y niebla: ligeras, puesto.") && sa_page("Con los otros cambios, la tarjeta gráfica termina 4 ms antes") && sg_page("\"low_shadows\":[],\"low_reflections\":[],\"low_volumetric\":[]"));
    /* in the pause menu, as he does it: in after 1.5 s of the world, measured against the seconds before the menu */
    sg_start(); sg_go(12u, 0); sa_set("low_shadows", "4"); sg_go(40u, 0); sa_n = 0u; t = vt_bridge_test_ms; sg_go(12u, 1); SA(g_vgame.gfx_mgr_mem[0x0d55u] == 0u && aj_flags == 1u);
    sg_go(30u, 1); SA(sa_n == 1u && sa_said(0u, "termina 4 ms antes") && sa_ms[0] - t <= 9000u);
    /* back to a menu while it measures, for long */
    sg_start(); sa_set("low_shadows", "4"); sg_go(8u, 1); sg_go(120u, 0); SA(sa_n == 1u && sa_said(0u, "Para medirlo, quédate quieto"));
    /* the game closes while it measures, and what was measured is gone with it */
    sg_start(); sa_set("low_shadows", "4"); sg_go(50u, 1); SA(sg_page("[4,1,4,")); sa_set("low_shadows", "0"); sg_go(8u, 1); vt_bridge_detach(); sa_menu(5u);
    for (i = 0u; i < sa_n; i++) SA(!strstr(sa_tv[i], "después en cada cuadro"));
    SA(sg_page("{\"busy\":0,\"low_shadows\":[],")); sa_open(); sa_menu(10u); sg_go(80u, 1); SA(sg_page("\"low_shadows\":[],"));
    /* refused: no number about something that is not there */
    sg_start(); aj_ignore = 1u; sa_set("low_shadows", "4"); sg_go(80u, 1); aj_ignore = 0u; SA(sa_said(sa_n - 1u, "No quedó puesto.") && sg_page("\"low_shadows\":[]"));
    /* something of the game's own in the pending copy */
    sg_start(); g_vgame.gfx_mgr_mem[0x0c90u + GFX_P] ^= 3u; sa_set("low_shadows", "4"); sg_go(120u, 1);
    SA(aj_flags == 0u && sa_said(sa_n - 1u, "No quedó puesto. También cambiaría otros ajustes del juego. Cierra su menú de ajustes y prueba otra vez.")); g_vgame.gfx_mgr_mem[0x0c90u + GFX_P] ^= 3u;
    vt_bridge_detach();
    memset(fd_mem + FG_JIT_OFF, 0, sizeof(struct fg_jit));
}
static void test_say(void) {
    const char *dir = getenv("TMPDIR"), *only = getenv("SAY_ONLY");
    static void (*const T[])(void) = { test_sa_taken, test_sa_not, test_sa_menu, test_sa_hold, test_sa_many, test_sa_slow, test_sa_random, test_sa_steady, test_sa_check, test_sa_closed, test_sa_gain };
    uint32_t i;
    vt_profile_set(vt_profile_by_index(1));
    vt_bridge_test_config = fd_path;
    fd_wr_kit_only = 0;
    snprintf(ev_look, sizeof(ev_look), "%s/vt_look_%d.sav", dir && strlen(dir) < 90u ? dir : "/tmp", (int)getpid());
    vt_bridge_test_look = ev_look;
    fd_more_rd = sa_rd; fd_more_wr = sa_wr; fd_answer = sa_answer;
    for (i = 0u; i < sizeof(T) / sizeof(T[0]); i++) if (!only || only[0] - '0' == (int)i) T[i]();      /* the evening last: it brings its own game */
    fd_more_rd = NULL; fd_more_wr = NULL; fd_answer = NULL;
    vt_bridge_test_look = NULL;
    unlink(ev_look);
    fd_clock_n = 0u; (void)sa_shots;
    printf("every change is proven before it is said: taken, refused, taken back, closed in between, menus, ten at once, sliders, slow notices\n");
}
