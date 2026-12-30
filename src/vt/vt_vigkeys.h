/* vt_vigkeys.h -- where the dark band at the bottom really comes from: finds it in the game's memory, proves it on the
 * screen, changes it once. GPL-3.0.
 *
 * Measured on 01.003.001 on 2026-12-27 (vineta.bin of 21:28, the status of that game, the capture of 04:00):
 *  - While the world is drawn, 704..706 (gradient: top, middle, bottom) have nothing of the weather table: with every cell of
 *    706 raised to 1 the screen went on at 0.24. In the map, the pause menu and the loading screen the layer that hides the
 *    table is not there: 711..713 read 0 instead of 3,1,3, and 704..706 are the table's.
 *  - That layer goes in straight lines between three keys, full floats with round values, 12 numbers right to 1e-7:
 *    0.3/0.8/1.5, then 1.5/0.9/0.2 (dusk), then 0.1/1.1/0.3 (night). The weather table keeps halves: they would be off by
 *    1e-4. After the night comes 0.1/0.8/1.2, which has no band. With those four, and what pulls all three towards 1,1,1
 *    indoors, every one of 1702 samples of an evening is explained. So 1 is what the game itself uses for "no change".
 * With frame generation in the game this is not needed: vt_look.h changes 704 and 706 where the picture reads them. The search is for the
 * games in which that does not go in, or in which it was measured that the picture does not take it.
 * Not known: where those keys are. So this looks for the nine numbers, in any layout with one step between the variables.
 *
 * Certain is one of these, all of them exact:
 *  1 a key where 702, 703, 711..713 and 733..735 have, at the same step, what the layer has in them all day;
 *  2 a key with the numbers 704, 705, 706 beside its three values;
 *  3 the three keys one after the other, the same step inside each and the same distance between them;
 *  4 a 0.2 or a 0.3 with the name of 706 beside it;
 *  5 1.5, 0.2, 0.3 at the same step, with the name or the number of 706 in the 128 bytes before.
 * Even that is not enough. Each number goes up to 1 by itself, while its key is what the screen mostly shows, and the screen
 * has to answer with the value worked out before. If it does not, that number goes back at once.
 * The night is flat: 0.1/1.1/0.3 stayed for twelve minutes (21:31 to 21:43) and the way from dusk to night takes about
 * eight, so that key may well be there twice, and the game goes from one to the other. How much each has then cannot be
 * told, so there all of them go up together, and the screen has to say 1.
 *
 * Works through struct vm of vt_vigmod.h: its checked reads, its clock, its log. Only reads until it is certain. */
#ifndef VT_VIGKEYS_H
#define VT_VIGKEYS_H
#include "vt_vigmod.h"
#include <stdlib.h>

#define VK_KEYS   3u
#define VK_STEP   256u                  /* the largest step between two variables, bytes */
#define VK_NEAR   8192u                 /* the largest distance between two keys, for 3 */
#define VK_AHEAD  (VK_NEAR + 2u * VK_STEP)      /* a middle value is judged with this much after it, */
#define VK_BEHIND (2u * VK_NEAR + 2u * VK_STEP) /* and this much before it: the first key is two distances away from the third */
#define VK_BUF    (VM_CHUNK + VK_AHEAD + VK_BEHIND)
#define VK_LOOSE  16u
#define VK_CELLS  24u
#define VK_RATE   (8u << 20)
#define VK_SIDE   (64ull << 20)
#define VK_TOP    0x1200000000ull       /* the game's heaps end before this (map of 04:00: 0x1000000000..0x114fa00000) */
#define VK_ONE    0x3f800000u

static const float VK_KEY[VK_KEYS][3] = { { 0.3f, 0.8f, 1.5f }, { 1.5f, 0.9f, 0.2f }, { 0.1f, 1.1f, 0.3f } };
static const uint32_t VK_NAME = 0x6f81e32eu;     /* postfx_grad_bottom_col_mult, as it is in the game's own table of names for 706 */

struct vk_row { uint64_t va; int32_t step; uint32_t key; };             /* not certain, for the log: va = the middle value (705) */
/* 706 itself. how: see above; step: to the values before it (1, 2, 3) or to the name (4, 5). tried: 1 on the way between two
 * keys, and it was not it; 2 on the key itself, all of them together, and the screen did not say 1 */
struct vk_cell { uint64_t va; int32_t step; uint32_t key, orig; uint8_t how, tried, pad[2]; };
struct vk_save { char magic[8]; uint32_t pid, n, settled, pad; uint64_t base; struct vk_cell c[VK_CELLS]; uint32_t sum, pad2; };
enum vk_state { VK_OFF, VK_WAIT, VK_SCAN, VK_FOUND_IT, VK_PROVE, VK_WATCH, VK_BACK, VK_NONE, VK_STOP };
struct vk {
    int      state, want, dirty, settled, held, told, flat, wait;      /* flat: looks in a row on a key itself; wait: somebody else has the turn */
    uint32_t set;                       /* the ones on trial, a bit each */
    uint32_t b_len, b_pos, nrow, drop, n, ours, good, bad, zone, credit, turn, scans;
    struct vk_row  row[VK_LOOSE];       /* nrow counts all of them */
    struct vk_cell c[VK_CELLS];
    uint8_t  mine[VK_CELLS];
    uint64_t frame, b_va, at, end, table, done, next_ms, last_ms, began_ms, apply_ms, try_ms, seen_ms, ask_ms;    /* ask_ms: it would change one now, and waits */
    const char *file;
    uint8_t  buf[VK_BUF];
};

static uint32_t vk_bits(float f) { uint32_t v; memcpy(&v, &f, 4u); return v; }
static uint32_t vk_sum(const struct vk_save *s) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(struct vk_save, sum); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static struct vk_save vk_sv, vk_sv2;
static int vk_store(struct vm *m, struct vk *k) {
    struct vk_save *s = &vk_sv;
    char tmp[256];
    FILE *f;
    int ok;
    memset(s, 0, sizeof(*s));
    memcpy(s->magic, "VTKEYS1", 8u);
    s->pid = m->pid; s->base = m->base; s->n = k->n; s->settled = (uint32_t)k->settled;
    memcpy(s->c, k->c, k->n * sizeof(k->c[0]));
    s->sum = vk_sum(s);
    if (!k->file || snprintf(tmp, sizeof(tmp), "%s.tmp", k->file) >= (int)sizeof(tmp) || !(f = fopen(tmp, "wb"))) return 0;
    ok = fwrite(s, 1, sizeof(*s), f) == sizeof(*s) && fflush(f) == 0;
    if (ok) (void)fsync(fileno(f));
    ok = (fclose(f) == 0) && ok && rename(tmp, k->file) == 0;
    if (!ok) { remove(tmp); return 0; }
    if (!(f = fopen(k->file, "rb"))) return 0;
    ok = fread(&vk_sv2, 1, sizeof(vk_sv2), f) == sizeof(vk_sv2);
    fclose(f);
    return ok && memcmp(s, &vk_sv2, sizeof(*s)) == 0;
}

/* ---- the nine numbers ---- */

static int vk_is_name(uint32_t w) { return w == VK_NAME || w == 706u; }
/* the word at o, or one that is none of ours when it is outside the piece */
static uint32_t vk_at(const uint8_t *b, uint32_t len, int64_t o) { return o >= 0 && o + 4 <= (int64_t)len ? vm_u32(b + o) : 0xffffffffu; }
static int vk_key_at(const uint8_t *b, uint32_t len, int64_t o, int32_t s, uint32_t j) {
    return vk_at(b, len, o) == vk_bits(VK_KEY[j][1]) && vk_at(b, len, o - s) == vk_bits(VK_KEY[j][0]) && vk_at(b, len, o + s) == vk_bits(VK_KEY[j][2]);
}
static int vk_numbers(const uint8_t *b, uint32_t len, int64_t o, int32_t s) {
    for (int64_t f = -8; f <= 8; f += 4)
        if (f && vk_at(b, len, o - s + f) == 704u && vk_at(b, len, o + f) == 705u && vk_at(b, len, o + s + f) == 706u) return 1;
    return 0;
}
static int vk_neighbours(const uint8_t *b, uint32_t len, int64_t o, int32_t s) {
    static const struct { int16_t var; float v; } N[] = { { 702, 0.5f }, { 703, 0.5f }, { 711, 3.0f }, { 712, 1.0f }, { 713, 3.0f }, { 733, 3.0f }, { 734, 1.0f }, { 735, 3.0f } };
    for (uint32_t i = 0u; i < 8u; i++) if (vk_at(b, len, o + (int64_t)(N[i].var - 705) * s) != vk_bits(N[i].v)) return 0;
    return 1;
}
/* The values the game draws with, and the same for its next frame, not a key: at night they are 0.1/1.1/0.3 with all their neighbours right. */
static int vk_live(const struct vk *k, uint64_t va) { return k->frame && va >= k->frame && va < k->frame + VM_FRAME_GAME + VM_VARS * 4u; }
static void vk_cell(struct vk *k, uint64_t va, int32_t step, uint32_t key, int how) {
    if (vk_live(k, va)) return;
    for (uint32_t i = 0u; i < k->n; i++) if (k->c[i].va == va) return;
    if (k->n >= VK_CELLS) { k->drop++; return; }
    k->mine[k->n] = 0u;
    k->c[k->n++] = (struct vk_cell){ .va = va, .step = step, .key = key, .orig = vk_bits(VK_KEY[key][2]), .how = (uint8_t)how };
}
/* The log has room for a few: the ones with the smallest step are the likeliest. */
static void vk_loose(struct vk *k, uint64_t va, int32_t step, uint32_t key) {
    uint32_t at = k->nrow;
    if (k->nrow++ >= VK_LOOSE) {
        at = 0u;
        for (uint32_t i = 1u; i < VK_LOOSE; i++) if (abs(k->row[i].step) > abs(k->row[at].step)) at = i;
        if (abs(step) >= abs(k->row[at].step)) return;
    }
    k->row[at] = (struct vk_row){ va, step, key };
}
/* The middle values of a piece, from..to. The first key has 1.5 at the bottom: that stays, so it is only looked at for 3. */
static void vk_scan(struct vk *k, const uint8_t *b, uint32_t len, uint32_t from, uint32_t to, uint64_t va) {
    static const int NAME_AT[] = { -4, 4, -8, 8 };
    const uint32_t day = vk_bits(VK_KEY[0][2]), dusk = vk_bits(VK_KEY[1][2]), night = vk_bits(VK_KEY[2][2]);
    for (uint32_t o = from; o < to; o += 4u) {
        uint32_t v = vm_u32(b + o);
        if ((v >> 24) - 0x3eu > 1u) continue;                           /* 0.125 to 2: hardly anything goes past this */
        for (uint32_t j = 1u; j < 3u; j++) {
            for (int32_t s = -(int32_t)VK_STEP; v == vk_bits(VK_KEY[j][1]) && s <= (int32_t)VK_STEP; s += 4) {
                int how = 0;
                if (!s || !vk_key_at(b, len, o, s, j)) continue;
                if (vk_neighbours(b, len, o, s)) how = 1;
                else if (vk_numbers(b, len, o, s)) how = 2;
                else for (int32_t d = -(int32_t)VK_NEAR; !how && d <= (int32_t)VK_NEAR; d += 4) {   /* from this key to the next one */
                    if (!d || !vk_key_at(b, len, (int64_t)o + (j == 1u ? d : -d), s, 3u - j) || !vk_key_at(b, len, (int64_t)o - (j == 1u ? 1 : 2) * (int64_t)d, s, 0u)) continue;
                    how = 3;
                    vk_cell(k, va + (uint64_t)((int64_t)o + s), s, j, 3);
                    for (int32_t n = d; j == 2u && n <= (int32_t)VK_NEAR && n >= -(int32_t)VK_NEAR && vk_key_at(b, len, (int64_t)o + n, s, 2u); n += d)     /* the night again */
                        vk_cell(k, va + (uint64_t)((int64_t)o + n + s), s, 2u, 3);
                }
                if (how) vk_cell(k, va + (uint64_t)((int64_t)o + s), s, j, how);        /* once is enough */
                else if (!vk_live(k, va + o)) vk_loose(k, va + o, s, j);
            }
            for (uint32_t i = 0u; v == vk_bits(VK_KEY[j][2]) && i < 4u; i++)
                if (vk_at(b, len, (int64_t)o + NAME_AT[i]) == VK_NAME) vk_cell(k, va + o, NAME_AT[i], j, 4);
        }
        for (int32_t s = 4; v == dusk && s <= 64; s += 4) {
            if (vk_at(b, len, (int64_t)o - s) != day || vk_at(b, len, (int64_t)o + s) != night) continue;
            for (int32_t f = 4; f <= 128; f += 4)
                if (vk_is_name(vk_at(b, len, (int64_t)o - f))) {
                    vk_cell(k, va + o, -f, 1u, 5);
                    for (int32_t n = s; f + n <= (int32_t)VK_STEP && vk_at(b, len, (int64_t)o + n) == night; n += s) vk_cell(k, va + o + (uint32_t)n, -f - n, 2u, 5);     /* and the night again */
                    break;
                }
        }
    }
}
static int vk_word(struct vm *m, uint64_t va, int64_t off, uint32_t *w) { return vm_read(m, va + (uint64_t)off, w, 4u) == 0; }

/* ---- what is on the screen ---- */

/* Between which two keys the screen is, and how much of `key` is in it. 0: not between two of them just now. bottom: with
 * 706 as the game has it (or the weight is not known). */
static int vk_weight(const struct vm *m, uint32_t key, float *w) {
    float t = m->now[9], mid = m->now[10];
    if (!m->now_ok || m->now[3] != 3.0f) return 0;                      /* no layer: map, pause, loading */
    for (uint32_t j = 0u; j + 1u < VK_KEYS; j++) {
        const float *a = VK_KEY[j], *b = VK_KEY[j + 1u];
        float u = (t - a[0]) / (b[0] - a[0]);
        if (u < -0.001f || u > 1.001f || fabsf(a[1] + (b[1] - a[1]) * u - mid) > 0.002f) continue;
        *w = key == j ? 1.0f - u : key == j + 1u ? u : 0.0f;
        return 1;
    }
    return 0;
}
/* what 706 is with the originals plus what is changed */
static int vk_bottom(const struct vm *m, const struct vk *k, float *v) {
    float sum = 0.0f, w;
    for (uint32_t j = 0u; j < VK_KEYS; j++) {
        float b = VK_KEY[j][2];
        if (!vk_weight(m, j, &w)) return 0;
        for (uint32_t i = 0u; i < k->n; i++) if (k->c[i].key == j && k->mine[i]) b = 1.0f;
        sum += w * b;
    }
    *v = sum;
    return 1;
}

/* ---- one number ---- */

/* 1 = it holds `to`; 0 = it did not take it; -1 = the key is not there any more; -2 = cannot be read just now */
static int vk_put(struct vm *m, const struct vk_cell *c, int back) {
    uint32_t v[3], to = back ? c->orig : VK_ONE;
    int w;
    if (vm_room(m, c->va, &w) < 4u || !w) return -2;
    for (int i = c->how >= 4u ? 1 : 0; i < 3; i++)                          /* the whole key, or the name, right before the write */
        if (!vk_word(m, c->va, i == 2 ? 0 : c->how >= 4u ? c->step : (int64_t)(i - 2) * c->step, &v[i])) return -2;
    if (c->how >= 4u ? !vk_is_name(v[1]) : v[0] != vk_bits(VK_KEY[c->key][0]) || v[1] != vk_bits(VK_KEY[c->key][1])) return -1;
    if (v[2] != c->orig && v[2] != VK_ONE) return -1;
    if (v[2] == to) return 1;
    return m->io.write(m->io.ctx, c->va, &to, 4u) == 0 && vm_read(m, c->va, &v[2], 4u) == 0 && v[2] == to;
}

/* Puts back what is ours, or only some of them. Returns how many could not be just now. */
static uint32_t vk_undo(struct vm *m, struct vk *k, uint32_t set) {
    uint32_t left = 0u;
    for (uint32_t i = 0u; i < k->n; i++) if (k->mine[i] && (set >> i & 1u)) { int r = vk_put(m, &k->c[i], 1); if (r > 0 || r == -1) k->mine[i] = 0u; else left++; }
    return left;
}
static void vk_clean(struct vk *k) {
    k->dirty = 0;
    k->ours = k->set = 0u;
    k->apply_ms = 0u;
    if (k->file) remove(k->file);
}
static void vk_back(struct vm *m, struct vk *k, uint64_t now) {         /* all of it, as often as it takes */
    if (vk_undo(m, k, ~0u)) { k->state = VK_BACK; k->next_ms = now + 3000u; if (m->io.fresh) m->io.fresh(m->io.ctx); return; }
    if (k->dirty) vm_say(m, "OK", "the game's own keys of the gradient are back");
    vk_clean(k);
    for (uint32_t i = 0u; i < k->n; i++) k->c[i].tried = 0u;
    k->state = k->want == VM_WANT_NOTHING ? VK_OFF : k->scans && k->n ? VK_FOUND_IT : VK_WAIT;
    k->next_ms = k->seen_ms = now;
}
static void vk_attach(struct vm *m, struct vk *k, const char *file, uint64_t now) {
    struct vk_save *s = &vk_sv;
    FILE *f;
    int ok;
    memset(k, 0, sizeof(*k));
    k->file = file;
    k->last_ms = now;
    if (!file || !(f = fopen(file, "rb"))) return;
    ok = fread(s, 1, sizeof(*s), f) == sizeof(*s);
    fclose(f);
    ok = ok && !memcmp(s->magic, "VTKEYS1", 8u) && s->sum == vk_sum(s) && s->n <= VK_CELLS;
    for (uint32_t i = 0u; ok && i < s->n; i++) ok = s->c[i].key < VK_KEYS && vm_ptr_ok(s->c[i].va) && s->c[i].step >= -(int32_t)VK_STEP && s->c[i].step <= (int32_t)VK_STEP;
    if (ok && s->pid == m->pid && s->base == m->base) {                 /* the same game: first everything back */
        k->n = s->n;
        memcpy(k->c, s->c, s->n * sizeof(s->c[0]));
        memset(k->mine, 1, s->n);
        k->dirty = 1;
        vk_back(m, k, now);
        return;
    }
    k->held = ok && !s->settled;                                        /* the last game ended within the minute: only looking, until it is chosen again */
    if (!k->held) remove(file);
}
/* The game ends, and the user closed it: then the change is not what ended it. */
static void vk_closed(struct vm *m, struct vk *k) { if (m->pid && !k->held && k->dirty && !k->settled) { k->settled = 1; vk_store(m, k); } }
static void vk_want(struct vm *m, struct vk *k, int want, uint64_t now) {
    int before = k->want;
    if (!m->pid || before == want) return;
    if (want == VM_WANT_NOTHING && k->held) { k->held = 0; if (k->file) remove(k->file); }      /* the user has it off: when he chooses it again, it is on purpose */
    k->want = want;
    if (k->dirty && want != VM_WANT_OFF) { vk_back(m, k, now); return; }
    if (k->state == VK_BACK) return;
    if (want == VM_WANT_NOTHING) { k->state = VK_OFF; return; }
    if (before != VM_WANT_NOTHING && k->state != VK_OFF) return;        /* from looking to changing: the same search goes on, or is done */
    k->state = k->n && k->scans ? VK_FOUND_IT : VK_WAIT;
    k->next_ms = k->seen_ms = now;
}

/* ---- the search ---- */

/* Around the weather table, the program's data, the rest of that heap, and then every other heap. 0 = that was all. */
static int vk_zone(struct vm *m, struct vk *k) {
    uint64_t lo = 0u, hi = 0u, t = k->table;
    if (t && vm_region(m, t, &lo, &hi) != 3) t = 0u;
    switch (k->zone++) {
    case 0: k->at = t && t - lo > VK_SIDE ? t - VK_SIDE : lo; k->end = t ? (hi - t > VK_SIDE ? t + VK_SIDE : hi) : 0u; return 1;
    case 1: k->at = m->base + VM_RVA_DATA; k->end = m->base + VM_RVA_BSS_END; return 1;
    case 2: k->at = 0x1000000000ull; k->end = t && t - lo > VK_SIDE ? t - VK_SIDE : t ? lo : VK_TOP; return 1;
    case 3: k->at = t ? (hi - t > VK_SIDE ? t + VK_SIDE : hi) : 0u; k->end = t ? VK_TOP : 0u; return 1;
    }
    return 0;
}
/* The rest of what was read is searched, and the piece ends. */
static void vk_flush(struct vk *k) {
    if (k->b_len > k->b_pos) vk_scan(k, k->buf, k->b_len, k->b_pos, k->b_len, k->b_va);
    k->b_len = k->b_pos = 0u;
}
/* The next 32 KiB. What a key is judged with stays in the buffer: VK_BEHIND before it, VK_AHEAD after it. Returns the
 * bytes it cost, 0 when there is nothing left. */
static uint32_t vk_piece(struct vm *m, struct vk *k) {
    uint64_t lo, hi;
    uint32_t n;
    int prot;
    while (k->at >= k->end) { vk_flush(k); if (!vk_zone(m, k)) return 0u; }
    prot = vm_region(m, k->at, &lo, &hi);
    if (prot != 3) {                            /* nothing there, or the game cannot write it: not a place for us */
        vk_flush(k);
        k->at = prot < 0 ? (k->at + 0x100000u) & ~0xfffffull : hi;
        return 512u;
    }
    if (hi > k->end) hi = k->end;
    n = hi - k->at < VM_CHUNK ? (uint32_t)(hi - k->at) & ~3u : VM_CHUNK;
    if (!n) { k->at = hi; return 512u; }
    if (!k->b_len) k->b_va = k->at;
    if (k->b_len > VK_BEHIND + VK_AHEAD) {
        uint32_t cut = k->b_len - (VK_BEHIND + VK_AHEAD);
        memmove(k->buf, k->buf + cut, VK_BEHIND + VK_AHEAD);
        k->b_va += cut; k->b_len -= cut; k->b_pos -= cut;
    }
    k->at += n;
    if (vm_read(m, k->at - n, k->buf + k->b_len, n) != 0) { k->bad++; vk_flush(k); return n; }
    k->done += n;
    k->b_len += n;
    if (k->b_len > k->b_pos + VK_AHEAD) { vk_scan(k, k->buf, k->b_len, k->b_pos, k->b_len - VK_AHEAD, k->b_va); k->b_pos = k->b_len - VK_AHEAD; }
    return n;
}
/* What was found goes to the log and, with 4 KiB around each, to the file of vt_vigmod.h: the layout is read from there. */
static void vk_learn(struct vm *m, struct vk *k) {
    static const char *const HOW[] = { "", "with its neighbours", "with its numbers", "with the other two", "a value beside its name", "the hours after the name" };
    FILE *f = m->learn ? fopen(m->learn, "ab") : NULL;
    uint32_t loose = k->nrow < VK_LOOSE ? k->nrow : VK_LOOSE;
    for (uint32_t i = 0u; i < k->n + loose; i++) {
        const struct vk_cell *c = i < k->n ? &k->c[i] : NULL;
        const struct vk_row *r = c ? NULL : &k->row[i - k->n];
        uint64_t va = c ? c->va : r->va, lo, hi, a;
        static uint8_t around[4096];
        if (c) vm_say(m, "INFO", "keys: %.1f of 706 at 0x%llx, step %d, %s", (double)VK_KEY[c->key][2], (unsigned long long)va, c->step, HOW[c->how]);
        else vm_say(m, "INFO", "keys: not certain: %.1f/%.1f/%.1f at 0x%llx, step %d", (double)VK_KEY[r->key][0], (double)VK_KEY[r->key][1], (double)VK_KEY[r->key][2], (unsigned long long)va, r->step);
        if (!f || vm_region(m, va, &lo, &hi) < 0) continue;
        a = va - lo > 2048u ? va - 2048u : lo;
        if (hi - a >= sizeof(around) && vm_learn_size(m) + sizeof(around) + 64u <= VM_FILE_MAX && vm_read(m, a, around, sizeof(around)) == 0) {
            struct vm_rec h = { VM_REC_MAGIC, VM_REC_KEYS, c ? c->how : 0u, sizeof(around), i, a };
            if (fwrite(&h, 1, sizeof(h), f) == sizeof(h) && fwrite(around, 1, sizeof(around), f) == sizeof(around)) m->kept_bytes += (uint32_t)(sizeof(h) + sizeof(around));
        }
    }
    if (f) fclose(f);
}

static void vk_end_scan(struct vm *m, struct vk *k, uint64_t now) {
    vk_learn(m, k);
    vm_say(m, k->n ? "OK" : "INFO", "keys: %u MiB read in %u s, %u numbers of 706 certain%s; %u keys alone, not certain%s", (uint32_t)(k->done >> 20),
           (uint32_t)((now - k->began_ms) / 1000u), k->n, k->drop ? " (and more than fit)" : "", k->nrow, k->n && !k->drop ? "" : ": nothing changed");
    k->state = k->n && !k->drop ? VK_FOUND_IT : VK_NONE;
    k->next_ms = now;
}

/* Up to 1, once the originals are on disk: one number while the screen is on its way between two keys, and that key is most of
 * it; or, on a key itself, all that are left of that key. */
static void vk_step_try(struct vm *m, struct vk *k, uint64_t now) {
    uint32_t key = VK_KEYS, left = 0u, set = 0u, have = 0u;
    float top = 0.5f, w, v;
    int agree;
    k->next_ms = now + 1000u;
    vm_look_now(m);
    for (uint32_t i = 0u; i < k->n; i++) left += !k->mine[i] && !(k->c[i].tried & 1u);
    if (!left && !k->ours) { vm_say(m, "WARN", "keys: none of them is what the screen shows; nothing changed"); vk_clean(k); k->state = VK_STOP; return; }
    if (!vk_bottom(m, k, &v)) { k->flat = 0; return; }
    for (uint32_t j = 1u; j < VK_KEYS; j++) if (vk_weight(m, j, &w) && w > top) { top = w; key = j; }
    k->flat = top > 0.999f ? k->flat + 1 : 0;
    if (key == VK_KEYS) return;
    agree = fabsf(v - m->now[11]) <= 0.01f;                             /* the screen has to agree before, too */
    for (uint32_t i = 0u; i < k->n; i++) have += k->mine[i] && k->c[i].key == key;
    if (k->flat >= 3) {
        if (have ? agree || m->now[11] > v || m->now[11] < VK_KEY[key][2] - 0.01f : !agree) return;     /* all there is; or none of ours */
        for (uint32_t i = 0u; i < k->n; i++) if (!k->mine[i] && !(k->c[i].tried & 2u) && k->c[i].key == key) set |= 1u << i;       /* a second night never was it on the way there */
    } else {
        if (k->flat || !agree || have) return;                          /* on the key itself: three looks first */
        for (uint32_t i = 0u; !set && i < k->n; i++) if (!k->mine[i] && !(k->c[i].tried & 1u) && k->c[i].key == key) set = 1u << i;
    }
    if (!set) return;
    if (k->wait) { k->ask_ms = now; return; }                           /* the way there takes minutes: it asks for its turn (fg_order.h) */
    k->settled = 0;                                                     /* a new minute: if the game ends in it, the next one is left alone */
    if (!vk_store(m, k)) { vm_say(m, "WARN", "keys: the originals could not be saved; %s", k->ours ? "no more is changed" : "nothing changed"); k->state = k->ours ? VK_WATCH : VK_STOP; for (uint32_t i = 0u; i < k->n; i++) k->c[i].tried = 3u; return; }
    k->dirty = 1;
    k->apply_ms = k->try_ms = now;
    k->good = k->bad = 0u;
    k->state = VK_PROVE;
    k->next_ms = now + 250u;
    k->set = set;
    for (uint32_t i = 0u; i < k->n; i++) {
        if (!(set >> i & 1u)) continue;
        k->mine[i] = 1u;                                                /* before the write: what may be ours is put back */
        if (vk_put(m, &k->c[i], 0) == 1) continue;
        vm_say(m, "WARN", "keys: the write did not take");
        if (k->flat < 3 || vk_undo(m, k, 1u << i)) { k->bad = 8u; return; }
        k->c[i].tried = 3u;                                             /* on the key itself the others can do without it */
        k->set &= ~(1u << i);
    }
    if (!k->set) k->bad = 8u;
}
static void vk_step_prove(struct vm *m, struct vk *k, uint64_t now) {
    float v = 0.0f;
    int see;
    vm_look_now(m);
    see = vk_bottom(m, k, &v);
    k->next_ms = now + 250u;
    if (k->bad < 8u && see) { if (fabsf(v - m->now[11]) <= 0.01f) k->good++; else k->bad++; }
    if (k->good >= 4u) {
        for (uint32_t i = 0u; i < k->n; i++) {
            if (!(k->set >> i & 1u)) continue;
            k->ours++;
            vm_say(m, "OK", "the bottom gradient (706) changed where it comes from: %.1f is 1 now at 0x%llx, once; the screen answered as worked out, %.2f", (double)VK_KEY[k->c[i].key][2],
                   (unsigned long long)k->c[i].va, (double)m->now[11]);
        }
        k->bad = 0u;
        k->state = VK_WATCH;
    } else if (k->bad >= 8u || now - k->try_ms > 30000u) {              /* the second one: the map or another weather came in between, so another time */
        if (vk_undo(m, k, k->set)) { k->bad = 8u; k->next_ms = now + 3000u; if (m->io.fresh) m->io.fresh(m->io.ctx); return; }
        for (uint32_t i = 0u; k->bad >= 8u && i < k->n; i++) {
            if (!(k->set >> i & 1u)) continue;
            k->c[i].tried |= k->flat >= 3 ? 2u : 1u;                    /* on the key itself it only says that some are missing: each still gets its turn on the way there */
            vm_say(m, "WARN", "keys: 0x%llx is not %s, put back: the screen shows %.2f and it should be %.2f", (unsigned long long)k->c[i].va, k->flat >= 3 ? "all of it" : "it", (double)m->now[11], (double)v);
        }
        if (!k->ours) vk_clean(k);
        k->state = k->ours ? VK_WATCH : VK_FOUND_IT;
        k->next_ms = now + (k->bad >= 8u ? 1000u : 20000u);
        k->bad = 0u;
    }
}
/* Applied: one number per look, whether the screen goes on as worked out, and the ones that wait for their hour. */
static void vk_step_watch(struct vm *m, struct vk *k, uint64_t now) {
    uint32_t i = k->turn++ % k->n, v;
    float want;
    if (k->mine[i] && vm_room(m, k->c[i].va, NULL) >= 4u && vk_word(m, k->c[i].va, 0, &v) && v != VK_ONE) {
        k->mine[i] = 0u;                        /* the game loaded something else there: it is not ours any more */
        k->c[i].tried = 3u;
        if (!--k->ours && k->scans < 3u) {
            vm_say(m, "INFO", "keys: the game loaded its keys again; looking for them once more");
            vk_clean(k);
            k->state = VK_WAIT;
            k->seen_ms = now;
        }
        return;
    }
    vm_look_now(m);
    vk_step_try(m, k, now);                     /* another key's hour, or the night goes over to a second one: it says itself whether there is something to do */
    if (k->state != VK_WATCH) return;
    k->next_ms = now + VM_WATCH_MS;
    if (!m->now_ok || m->now[3] != 3.0f || (vk_bottom(m, k, &want) && fabsf(want - m->now[11]) <= 0.02f)) { k->bad = 0u; return; }
    if (m->now[11] >= 0.97f) { k->bad = 0u; return; }
    if (++k->bad == 7u && !k->told) {           /* 20 s: another weather, with keys of its own */
        k->told = 1;
        vm_say(m, "INFO", "keys: dark with other keys: top %.3f, middle %.3f, bottom %.3f", (double)m->now[9], (double)m->now[10], (double)m->now[11]);
    }
}
/* Call it from the daemon's loop. Returns 1 while it is searching. */
static int vk_tick(struct vm *m, struct vk *k, uint64_t now) {
    uint64_t dt = now - k->last_ms;
    k->last_ms = now;
    if (!m->pid || k->state == VK_OFF || k->state == VK_NONE || k->state == VK_STOP || now < k->next_ms) return 0;
    m->call_t0 = m->io.us ? m->io.us(m->io.ctx) : 0u;
    switch (k->state) {
    case VK_WAIT:                               /* the band is there, for ten seconds, and the weather table does not make it */
        vm_look_now(m);
        k->next_ms = now + 1000u;
        if (!m->now_ok || m->now[3] != 3.0f || m->now[11] >= 0.97f) { k->seen_ms = now; return 0; }
        if (now - k->seen_ms < 10000u) return 0;
        k->state = VK_SCAN;
        k->scans++;
        k->began_ms = now;
        k->zone = k->nrow = k->drop = k->bad = k->n = k->ours = k->b_len = k->b_pos = 0u;
        k->at = k->end = k->done = 0u;
        k->frame = m->base + VM_RVA_FRAME;
        if (vm_read(m, m->base + VM_RVA_TABLE, &k->table, 8u) != 0 || !vm_ptr_ok(k->table)) k->table = 0u;
        k->next_ms = now;
        return 1;
    case VK_SCAN:
        k->credit += (uint32_t)(dt > 100u ? 100u : dt) * (VK_RATE / 1000u);
        if (k->credit > VK_RATE / 10u) k->credit = VK_RATE / 10u;
        while (k->credit) {
            uint32_t u = vk_piece(m, k);
            if (!u) { vk_end_scan(m, k, now); return 0; }
            k->credit -= u < k->credit ? u : k->credit;
            if (vm_late(m)) break;
        }
        return 1;
    case VK_FOUND_IT: if (k->want == VM_WANT_OFF && !k->held) vk_step_try(m, k, now); else k->next_ms = now + 1000u; return 0;
    case VK_PROVE: vk_step_prove(m, k, now); return 0;
    case VK_BACK: vk_back(m, k, now); return 0;
    default:                                    /* VK_WATCH: only looks */
        k->next_ms = now + VM_WATCH_MS;
        vk_step_watch(m, k, now);
        if (!k->settled && now - k->apply_ms > VM_SETTLE_MS) { k->settled = 1; if (!vk_store(m, k)) k->settled = 0; }
        return 0;
    }
}
static const char *vk_state_name(const struct vk *k) {
    static const char *const N[] = { "off", "waiting", "search", "found", "trying", "applied", "restore", "unknown", "stopped" };
    return k->held ? "held" : N[k->state];
}
static int vk_json(const struct vk *k, char *b, size_t cap) {
    return snprintf(b, cap, ",\"keys\":{\"state\":\"%s\",\"mib\":%u,\"found\":%u,\"alone\":%u,\"changed\":%u}", vk_state_name(k), (uint32_t)(k->done >> 20), k->n, k->nrow, k->ours);
}
#endif /* VT_VIGKEYS_H */
