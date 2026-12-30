/* vt_viggrad.h -- the dark band at the bottom of the screen, taken out of the weather table once. GPL-3.0.
 *
 * What was measured in the recordings of 2026-12-27: a straight ramp over the lower 45 % of the picture, the same from
 * left to right, 12 % of the light at the bottom, outdoors at dusk, gone with the pause menu. That is a gradient and not
 * a round vignette. The game keeps one for every weather and hour: postfx_grad_{top,middle,bottom}_col_mult, 704..706,
 * where 1 changes nothing. The bottom one is under 1 in 210 of the 650 cells that were loaded on 01.003.001.
 * What is written: those cells of variable 706, up to 1. Nothing above 1, nothing of the top (the sky) or the middle. In 65
 * of the 210 the middle (705) is itself under 1, 0.4 at the lowest: there the bottom ends up lighter than the middle.
 *
 * The originals are in the file before anything is written and stay there until every cell is back: what cannot be read or
 * written at some moment is tried again, never given up.
 *
 * The table: a pointer at VM_RVA_TABLE, 64 places of 74112 bytes, the number 64 right before them. A place: 32 bytes that
 * begin with {pointer, count, room}, 26 samples (2 regions x 13 hours) of 1424 half floats that hold half the value, the
 * name hash. A place is only touched when the numbers around 706 are the ones every weather has, in all 26 samples.
 *
 * Works through struct vm of vt_vigmod.h: its checked reads, its clock, its log. */
#ifndef VT_VIGGRAD_H
#define VT_VIGGRAD_H
#include "vt_vigmod.h"

#define VG_SLOTS    64u
#define VG_SAMPLES  26u
#define VG_HEAD     32u
#define VG_STRIDE   2848u
#define VG_HASH     (VG_HEAD + VG_SAMPLES * VG_STRIDE)
#define VG_SLOT     (VG_HASH + 32u)
#define VG_LEN      ((uint64_t)VG_SLOTS * VG_SLOT)
#define VG_VAR      706u
#define VG_FROM     692u
#define VG_N        57u                 /* 692..748 */
#define VG_ONE      0x3800u             /* 0.5 = half of 1 */
#define VG_KNOWN    40u                 /* numbers around it that are the same in every cell, and how many must be */
#define VG_NEED     36u
#define VG_CELLS    (VG_SLOTS * VG_SAMPLES)

enum vg_state { VG_OFF, VG_PASS, VG_WRITE, VG_WATCH, VG_BACK, VG_LOOKED, VG_NONE, VG_STOP };
struct vg_cell { uint8_t slot, k; uint16_t orig; uint32_t hash; };
struct vg_save {
    char     magic[8];
    uint32_t pid, n, settled, told;     /* told: that the last game ended like that, the TV has said (vg_told) */
    uint64_t base, table;
    struct vg_cell c[VG_CELLS];
    uint32_t sum, pad2;
};
struct vg {
    int      state, want, held, settled, looked, dirty, odd_said;
    int      untold;                    /* held, and nobody has said so on the TV */
    int      shown;                     /* the values on the screen are in the log: 1 = those from before the change, 2 = after it too */
    int      failed, disk;              /* failed: the game did not take it, hands off until the option changes. disk: the originals could not be saved */
    uint32_t slot, n, i, fails, loaded, odd, fresh, turn, back_fails, changed, lost, unread;
    uint64_t table, next_ms, pass_ms, wait_ms, apply_ms;
    uint32_t hash[VG_SLOTS];            /* what was in each place at the last pass */
    struct vg_cell c[VG_CELLS];         /* the cells under 1, with what the game had */
    uint8_t  ours[VG_CELLS];
    const char *file;
};

static uint32_t vg_sum(const struct vg_save *s) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(struct vg_save, sum); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static struct vg_save vg_sv, vg_sv2;
static int vg_to_disk(const char *file, struct vg_save *s);
static int vg_store(struct vm *m, struct vg *g) {
    struct vg_save *s = &vg_sv;
    if (!g->file) return 1;
    memset(s, 0, sizeof(*s));
    memcpy(s->magic, "VTGRAD1", 8u);
    s->pid = m->pid; s->base = m->base; s->table = g->table; s->n = g->n; s->settled = (uint32_t)g->settled;
    memcpy(s->c, g->c, g->n * sizeof(g->c[0]));
    return vg_to_disk(g->file, s);
}
static int vg_to_disk(const char *file, struct vg_save *s) {
    char tmp[256];
    FILE *f;
    int ok;
    s->sum = vg_sum(s);
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", file) >= (int)sizeof(tmp) || !(f = fopen(tmp, "wb"))) return 0;
    ok = fwrite(s, 1, sizeof(*s), f) == sizeof(*s) && fflush(f) == 0;
    if (ok) (void)fsync(fileno(f));         /* the brake has to be there also when the whole console goes down */
    ok = (fclose(f) == 0) && ok && rename(tmp, file) == 0;
    if (!ok) { remove(tmp); return 0; }
    if (!(f = fopen(file, "rb"))) return 0;
    ok = fread(&vg_sv2, 1, sizeof(vg_sv2), f) == sizeof(vg_sv2);
    fclose(f);
    return ok && memcmp(s, &vg_sv2, sizeof(*s)) == 0;
}

static uint64_t vg_cell_va(const struct vg *g, const struct vg_cell *c) {
    return g->table + (uint64_t)c->slot * VG_SLOT + VG_HEAD + (uint64_t)c->k * VG_STRIDE + VG_VAR * 2u;
}
static uint64_t vg_pointer(struct vm *m) {
    uint64_t q = 0u;
    return vm_read(m, m->base + VM_RVA_TABLE, &q, 8u) == 0 && vm_ptr_ok(q) && !(q & 7u) ? q : 0u;
}
/* Every weather has these numbers next to 704..706 (all 650 cells that were read on the console): value / 2 as a half. */
static int vg_known(const uint8_t *w) {
    static const uint16_t ONE[] = { 692, 698, 707, 709, 714, 715, 716, 717, 718, 719, 720, 721, 722, 726, 727, 728, 729, 730, 731, 742, 747, 748 };
    static const uint16_t HALF[] = { 702, 723, 724, 725 };
    static const uint16_t NIL[] = { 710, 711, 712, 713, 732, 733, 734, 735, 736, 737, 738, 739, 740, 741 };
    uint32_t n = 0u;
#define VG_AT(v) vm_u16(w + ((v) - VG_FROM) * 2u)
    for (uint32_t i = 0u; i < sizeof(ONE) / 2u; i++) n += VG_AT(ONE[i]) == 0x3800u;
    for (uint32_t i = 0u; i < sizeof(HALF) / 2u; i++) n += VG_AT(HALF[i]) == 0x3400u;
    for (uint32_t i = 0u; i < sizeof(NIL) / 2u; i++) n += VG_AT(NIL[i]) == 0u;
    _Static_assert(sizeof(ONE) / 2u + sizeof(HALF) / 2u + sizeof(NIL) / 2u == VG_KNOWN, "VG_KNOWN");
    /* and the gradient itself between 0 and 4 */
    return n >= VG_NEED && VG_AT(704u) <= 0x4000u && VG_AT(705u) <= 0x4000u && VG_AT(706u) <= 0x4000u;
#undef VG_AT
}
static uint32_t vg_name(struct vm *m, uint64_t table, uint32_t slot) {      /* 0: nothing there, or not readable */
    uint8_t h[16];
    return vm_read(m, table + (uint64_t)slot * VG_SLOT + VG_HASH, h, sizeof(h)) == 0 && vm_hashy(vm_u32(h)) ? vm_u32(h) : 0u;
}
/* 1 = a weather, and its 26 numbers; 0 = an empty place; -1 = something this version does not know */
static int vg_look(struct vm *m, const struct vg *g, uint32_t slot, uint32_t *hash, uint16_t v[VG_SAMPLES]) {
    uint8_t w[VG_N * 2u];
    uint64_t va = g->table + (uint64_t)slot * VG_SLOT;
    *hash = 0u;
    if (vm_read(m, va, w, 16u) != 0) return -1;
    if (!vm_ptr_ok(vm_u64(w)) || !vm_u16(w + 8) || vm_u16(w + 8) > vm_u16(w + 10)) return 0;
    if (vm_read(m, va + VG_HASH, w, 16u) != 0) return -1;
    if (!vm_hashy(vm_u32(w))) return 0;
    *hash = vm_u32(w);
    for (uint32_t k = 0u; k < VG_SAMPLES; k++) {
        if (vm_read(m, va + VG_HEAD + (uint64_t)k * VG_STRIDE + VG_FROM * 2u, w, sizeof(w)) != 0 || !vg_known(w)) return -1;
        v[k] = vm_u16(w + (VG_VAR - VG_FROM) * 2u);
    }
    return 1;
}

static void vg_drop(struct vg *g, uint32_t i) {
    g->n--;
    g->changed -= g->ours[i];
    if (i != g->n) { g->c[i] = g->c[g->n]; g->ours[i] = g->ours[g->n]; }
}
static void vg_mark(struct vg *g, uint32_t i, int ours) { g->changed += (uint32_t)ours - g->ours[i]; g->ours[i] = (uint8_t)ours; }

/* One place: the list of cells under 1 is brought up to date. Nothing is written here. */
static void vg_take(struct vm *m, struct vg *g, uint32_t slot) {
    uint16_t v[VG_SAMPLES];
    uint32_t hash, seen = 0u;
    int r = vg_look(m, g, slot, &hash, v);
    g->loaded += r > 0;
    g->odd += r < 0;
    g->hash[slot] = hash;
    for (uint32_t i = 0u; i < g->n;) {
        struct vg_cell *c = &g->c[i];
        if (c->slot != slot || (r < 0 && (!hash || c->hash == hash))) { i++; continue; }       /* not readable just now: still known */
        if (r <= 0 || c->hash != hash || v[c->k] > VG_ONE || (seen >> c->k & 1u)) { vg_drop(g, i); continue; }
        seen |= 1u << c->k;
        vg_mark(g, i, v[c->k] == VG_ONE);
        if (v[c->k] < VG_ONE) c->orig = v[c->k];
        i++;
    }
    for (uint32_t k = 0u; r > 0 && k < VG_SAMPLES && g->n < VG_CELLS; k++) {
        if ((seen >> k & 1u) || v[k] >= VG_ONE) continue;
        g->ours[g->n] = 0u;
        g->c[g->n++] = (struct vg_cell){ (uint8_t)slot, (uint8_t)k, v[k], hash };
    }
}
/* 1 = it holds `to` now, 0 = it did not take it, -1 = something else is there, -2 = cannot be read just now */
static int vg_put(struct vm *m, struct vg *g, uint32_t i, int back) {
    const struct vg_cell *c = &g->c[i];
    uint8_t w[8];
    uint16_t from = back ? VG_ONE : c->orig, to = back ? c->orig : VG_ONE, v;
    uint64_t va = vg_cell_va(g, c);
    if (vm_read(m, g->table + (uint64_t)c->slot * VG_SLOT + VG_HASH, w, 4u) != 0) return -2;     /* right before the write */
    if (vm_u32(w) != c->hash) return -1;
    if (vm_read(m, va - 4u, w, sizeof(w)) != 0) return -2;
    v = vm_u16(w + 4);
    if (v == to) return 1;
    if (v != from) return -1;
    if (m->io.write(m->io.ctx, va, &to, 2u) == 0 && vm_read(m, va - 4u, w, sizeof(w)) == 0 && vm_u16(w + 4) == to) return 1;
    return 0;
}

static int vg_table_ok(struct vm *m, uint64_t q) {
    uint8_t h[8];
    int w;
    return q && vm_room(m, q - 8u, &w) >= VG_LEN + 8u && w && vm_read(m, q - 8u, h, 8u) == 0 && vm_u64(h) == VG_SLOTS;
}
static void vg_pass(struct vg *g, uint64_t now) { g->state = VG_PASS; g->slot = g->loaded = g->odd = 0u; g->next_ms = g->pass_ms = now; }

static void vg_back(struct vm *m, struct vg *g, uint64_t now) {
    g->state = VG_BACK;
    g->i = g->back_fails = g->lost = g->fresh = 0u;
    g->next_ms = now;
    if (m->io.fresh) m->io.fresh(m->io.ctx);
}

static int vg_from_disk(const char *file, struct vg_save *s) {
    FILE *f = file ? fopen(file, "rb") : NULL;
    int ok;
    if (!f) return 0;
    ok = fread(s, 1, sizeof(*s), f) == sizeof(*s);
    fclose(f);
    ok = ok && memcmp(s->magic, "VTGRAD1", 8u) == 0 && s->sum == vg_sum(s) && s->n <= VG_CELLS;
    for (uint32_t i = 0u; ok && i < s->n; i++) ok = s->c[i].slot < VG_SLOTS && s->c[i].k < VG_SAMPLES && s->c[i].orig < VG_ONE;
    return ok;
}
static void vg_attach(struct vm *m, struct vg *g, const char *file, uint64_t now) {
    struct vg_save *s = &vg_sv;
    int ok;
    memset(g, 0, sizeof(*g));
    g->file = file;
    g->wait_ms = 10000u;
    ok = vg_from_disk(file, s);
    if (ok && s->pid == m->pid && s->base == m->base) {     /* changed earlier in this same game. Whether the table can be read at this instant does not matter: VG_BACK waits for it */
        g->table = s->table;
        g->n = s->n;
        g->settled = (int)s->settled;
        memcpy(g->c, s->c, s->n * sizeof(s->c[0]));
        memset(g->ours, 1, s->n);           /* so it is taken to be, until it is read */
        g->changed = s->n;
        g->dirty = 1;
        vg_back(m, g, now);
        return;
    }
    g->held = ok && !s->settled;
    g->untold = g->held && !s->told;
    if (!g->held && file) remove(file);
}
static int vg_untold(const struct vg *g) { return g->held && g->untold; }
/* It is on the TV: the games after this one are left alone as well, and say nothing. */
static void vg_told(struct vg *g) {
    g->untold = 0;
    if (g->held && vg_from_disk(g->file, &vg_sv) && !vg_sv.settled) { vg_sv.told = 1u; vg_to_disk(g->file, &vg_sv); }
}
/* With the game closed, for the page: the last one ended within the minute. */
static int vg_next_held(const char *file) {
    struct { char magic[8]; uint32_t pid, n, settled, told; } h;
    FILE *f = fopen(file, "rb");
    int ok = f && fread(&h, 1, sizeof(h), f) == sizeof(h) && memcmp(h.magic, "VTGRAD1", 8u) == 0 && !h.settled;
    if (f) fclose(f);
    return ok;
}
/* The game ends, and the user closed it: then the change is not what ended it. */
static void vg_closed(struct vm *m, struct vg *g) {
    if (m->pid && !g->held && g->dirty && !g->settled) { g->settled = 1; vg_store(m, g); }
}
static void vg_want(struct vm *m, struct vg *g, int want, uint64_t now) {
    if (!m->pid) return;
    if (want != VM_WANT_OFF && g->held) { g->held = 0; if (g->file) remove(g->file); }      /* the user has it off: when he chooses it again, it is on purpose */
    if (g->want == want) return;
    g->want = want;
    g->fails = g->back_fails = 0u;
    g->failed = g->disk = 0;
    if (want == VM_WANT_OFF) {
        if (!g->held) vg_pass(g, now);
        else vm_say(m, "WARN", "the last game ended within a minute of the change: the gradient is left alone until the option is set to Original and chosen again");
    }
    else if (g->dirty) vg_back(m, g, now);
    else if (want == VM_WANT_LOOK && !g->looked) vg_pass(g, now);
    else if (g->state != VG_LOOKED && g->state != VG_NONE) g->state = VG_OFF;
}

/* Whether 706 is the band can only be told from what the game drew with while nothing was changed: to the log, before and after. */
static void vg_show(struct vm *m, const char *when) {
    vm_look_now(m);
    if (m->now_ok) vm_say(m, "INFO", "on screen %s the change: gradient top %.2f, middle %.2f, bottom %.2f (704..706), vignette %.2f (746)", when,
                          (double)m->now[9], (double)m->now[10], (double)m->now[11], (double)m->now[0]);
}

static void vg_end_pass(struct vm *m, struct vg *g, uint64_t now) {
    g->looked = 1;
    if (g->loaded && !(g->odd * 10u > g->loaded)) {
        if (g->want != VM_WANT_OFF) {
            vm_say(m, "OK", "the gradient of the weathers: table at 0x%llx, %u weathers, the bottom is darker than it should be in %u of %u cells", (unsigned long long)g->table,
                   g->loaded, g->n, g->loaded * VG_SAMPLES);
            g->state = VG_LOOKED;
            return;
        }
        if (g->n > g->changed) {                /* the originals to disk, then the writes */
            if (!vg_store(m, g)) {
                if (!g->disk) vm_say(m, "WARN", "the original gradient%s could not be saved; %s", g->changed ? " of a new weather" : "", g->changed ? "that weather is not changed until it can" : "it was not changed");
                g->disk = 1;
                g->state = g->changed ? VG_WATCH : VG_STOP;     /* what was changed before stays: its originals are in the file from then. The watch tries again */
                g->next_ms = now + VM_WATCH_MS;
                return;
            }
            g->disk = 0;
            if (!g->shown) { vg_show(m, "before"); g->shown = 1; }
            g->dirty = 1;
            g->i = g->fresh = g->unread = 0u;
            g->state = VG_WRITE;
            if (m->io.fresh) m->io.fresh(m->io.ctx);
            return;
        }
        g->state = VG_WATCH;
        g->next_ms = now + VM_WATCH_MS;
        if (!g->apply_ms) g->apply_ms = now;
        return;
    }
    if (g->dirty) { g->state = VG_PASS; g->slot = 0u; g->next_ms = now + 5000u; return; }
    if (g->fails++ == 2u)
        vm_say(m, "WARN", "the weather table does not look as expected (%u weathers, %u unknown): its gradient is left alone; looking again once a minute", g->loaded, g->odd);
    g->state = g->fails >= 3u ? VG_NONE : VG_PASS;
    g->slot = 0u;
    g->next_ms = now + (g->fails >= 3u ? 60000u : 5000u);
}
static void vg_step_watch(struct vm *m, struct vg *g, uint64_t now) {
    uint32_t s = g->turn++ % VG_SLOTS;
    uint64_t q = vg_pointer(m);
    g->next_ms = now + VM_WATCH_MS;
    if (!q) return;
    if (g->shown == 1 && now - g->apply_ms >= 5000u) { vg_show(m, "after"); g->shown = 2; }
    vm_look_now(m);
    if (q != g->table) {
        if (!vg_table_ok(m, q)) return;
        vm_say(m, "INFO", "the game moved its weather table; reading it again");
        vg_pass(g, now);
    } else if (vg_name(m, g->table, s) != g->hash[s]) {
        vg_pass(g, now);                        /* another weather was loaded there */
    } else if ((g->n > g->changed || (m->now_ok && m->now[11] < 0.97f)) && now - g->pass_ms >= g->wait_ms) {
        if (g->wait_ms > 10000u && !g->odd_said && g->n == g->changed) {
            g->odd_said = 1;
            vm_say(m, "INFO", "the bottom of the picture is at %.2f although no loaded weather asks for it: an effect on top of the weather does", (double)m->now[11]);
        }
        if (g->wait_ms < 320000u) g->wait_ms *= 2u;
        vg_pass(g, now);
    }
    if (!g->settled && now - g->apply_ms > VM_SETTLE_MS) { g->settled = 1; if (g->dirty && !vg_store(m, g)) g->settled = 0; }     /* no room: tried again, or the next game would be left alone for nothing */
}
/* A few places or writes per call. Returns 1 while it is reading or writing the table. */
static int vg_tick(struct vm *m, struct vg *g, uint64_t now) {
    if (!m->pid || g->held || now < g->next_ms || g->state == VG_OFF || g->state == VG_LOOKED || g->state == VG_STOP) return 0;
    m->call_t0 = m->io.us ? m->io.us(m->io.ctx) : 0u;
    switch (g->state) {
    case VG_NONE:
        if (g->want != VM_WANT_OFF) return 0;
        g->state = VG_PASS;
        /* fall through */
    case VG_PASS:
        if (g->slot == 0u) {
            uint64_t q = vg_pointer(m);
            g->loaded = g->odd = 0u;
            if (!vg_table_ok(m, q)) { vg_end_pass(m, g, now); return 0; }     /* loading, perhaps: what was changed stays known */
            if (q != g->table) { g->n = g->changed = 0u; g->dirty = 0; }        /* the old one is not the game's any more */
            g->table = q;
        }
        for (uint32_t k = 0u; k < 4u && g->slot < VG_SLOTS && (k == 0u || !vm_late(m)); k++) vg_take(m, g, g->slot++);
        if (g->slot >= VG_SLOTS) vg_end_pass(m, g, now);
        return 1;
    case VG_WRITE: {
        int w, r = 1;
        if (vg_pointer(m) != g->table || vm_room(m, g->table, &w) < VG_LEN || !w) { vg_pass(g, now); return 0; }
        for (uint32_t k = 0u; k < 16u && g->i < g->n && r > 0 && (k == 0u || !vm_late(m)); g->i++) {
            if (g->ours[g->i]) continue;
            k++;
            r = vg_put(m, g, g->i, 0);
            if (r > 0) { vg_mark(g, g->i, 1); g->fresh++; }
            if (r == -2) { g->unread++; r = 1; }                                /* not readable just now: the watch tries again */
        }
        if (r <= 0) {                           /* read it all again, and after three times put everything back */
            if (++g->back_fails < 3u) { vg_pass(g, now); g->next_ms = now + 3000u; return 0; }
            vm_say(m, "WARN", "the gradient could not be changed (%s); putting it back", r ? "the game changes it too" : "a write failed");
            g->failed = 1;
            vg_back(m, g, now);
            return 0;
        }
        if (g->i < g->n) return 1;
        if (g->fresh) vm_say(m, "OK", "the bottom gradient (706) of %u weathers changed at the source, once: %u cells raised to 1", g->loaded, g->fresh);
        g->back_fails = 0u;
        if (!g->unread) g->wait_ms = 10000u;
        g->state = VG_WATCH;
        g->next_ms = now + 1000u;
        if (!g->apply_ms) g->apply_ms = now;
        return 1;
    }
    case VG_WATCH:
        vg_step_watch(m, g, now);
        return 0;
    default: {                                  /* VG_BACK */
        int w, there;
        uint64_t q = vg_pointer(m);
        if (q != g->table && !vg_table_ok(m, q)) { g->next_ms = now + 3000u; return 0; }        /* loading: it will come back, or another one will */
        there = q == g->table;
        if (there && (vm_room(m, g->table, &w) < VG_LEN || !w)) { g->next_ms = now + 3000u; if (m->io.fresh) m->io.fresh(m->io.ctx); return 0; }     /* no map just now */
        for (uint32_t k = 0u; there && k < 16u && g->i < g->n && (k == 0u || !vm_late(m)); k++, g->i++) {
            int r = vg_put(m, g, g->i, 1);
            if (r > 0) { vg_mark(g, g->i, 0); g->fresh++; }
            g->lost += r == -1;
            if (r == 1 || r == -1) { vg_drop(g, g->i); g->i--; }       /* done with it; the others are tried again */
        }
        if (there && g->i < g->n) return 1;
        if (there && g->n) {
            if (g->back_fails++ == 5u) vm_say(m, "WARN", "%u cells of the gradient cannot be put back yet; trying again and again", g->n);
            g->i = 0u;
            g->next_ms = now + (g->back_fails < 20u ? 3000u : 30000u);
            return 0;
        }
        vm_say(m, "OK", "the game's own gradient is back (%u cells%s)", g->fresh, g->lost || !there ? "; some places have another weather now" : "");
        g->n = g->changed = g->i = 0u;
        g->dirty = 0;
        g->apply_ms = 0u;
        g->shown = 0;
        if (g->file) remove(g->file);
        g->back_fails = 0u;
        g->state = g->failed ? VG_STOP : VG_OFF;
        return 0;
    }
    }
}
static const char *vg_state_name(const struct vg *g) {
    static const char *const N[] = { "off", "read", "write", "applied", "restore", "found", "unknown", "write_failed" };
    return g->held ? "held" : g->state == VG_STOP && g->disk ? "disk" : N[g->state];
}
static int vg_json(const struct vg *g, char *b, size_t cap) {
    return snprintf(b, cap, ",\"grad\":{\"state\":\"%s\",\"weathers\":%u,\"found\":%u,\"changed\":%u%s}", vg_state_name(g), g->loaded, g->n, g->changed,
                    g->dirty && !g->settled && !g->held ? ",\"mark\":1" : "");
}
#endif /* VT_VIGGRAD_H */
