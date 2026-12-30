/* vt_view.h -- a wider view on a protected copy of 01.003.001 (view_pct=), through data only. GPL-3.0-or-later.
 *
 * The game makes the angle of its camera in one function: the update of the "gameplay camera director", entry 14 of that object's table. It makes the
 * angle anew at every call (+0x1d0, from +0x70, both in degrees), and everything takes it from there: what is visible, the picture, the depth, the motion
 * vectors, the upscaler. The function is code nobody can change here. But the first word of the object, which names its table, is ordinary memory that the
 * game itself writes. It gets the address of a copy of that table, in the place in .bss that ViceTuner keeps for itself, where entry 14 is a piece of ours:
 * it calls the game's function and then multiplies that one number. Nothing of the game runs in between, so there is no race with it, and the factor
 * never builds on itself. The game's own table is not touched.
 * Up to fov9r entry 14 of the game's own table was changed. On the user's console that failed (28-12-2026, "the entry could not be changed", in the running
 * game): the write into that read-only page, or what was read back after it. Which of them was not in the log; it is now (xom_relro_write_qword).
 * Here everything is written with proc_write_rw: only into pages that the game may write itself, as the settings of the game are.
 *
 * Whose finding: where the angle is made, the object and its fields: ps5-fgng by Sword (tools/gen_patches.py, camera_fov); the places in 01.003.001:
 * James St-Pierre (jamesst20, PR 279: "the camera director's update (0x4a5b210)", the word 0xad0fd40; his patch at the end of that function went in and
 * out live on a PS5 Pro). Both GPL-3.0-or-later. That the function is reached through entry 14 is known of 01.002.001 only: here it has to show itself.
 *
 * THE LOOK (view_look=1, or before anything is written). Its own turn, a mark on the disk first, one forced line in the log. Three steps, no search:
 *   1. one word of the game at a fixed place, 8 bytes;
 *   2. the object it names: only if the memory map says that all of it is ordinary memory of the game;
 *   3. its table: only inside the game's own tables, and its entry 14 has to be that very function.
 * Then four times a second, for ten seconds of play, the object's two angles and the upscaler's. Some 250 small reads in all, and it is over.
 * Anything else than expected: it ends, says what it saw and does not begin again in this game. The page at 0x800000000 is refused here and at the door
 * (proc_va_ok). view_pct=100 and view_look=0: nothing is read at all.
 *
 * Way back: the factor to 1, then the address of the game's own table in the object. The piece and the copy stay: a thread may be in them.
 * Should the game make the object anew, it has the game's table: a look every five seconds finds that, and ours goes in again. */
#ifndef VT_VIEW_H
#define VT_VIEW_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "xom_vma_guard.h"

#define VW_PROFILE_FN 0x061f98e0u      /* the size function of 01.003.001: the profile these places belong to */
#define VW_WORD       0x0ad0fd40u
#define VW_FN         0x04a5b210u
#define VW_ENTRY      0x70u
#define VW_TABLES_LO  0x09e28000u      /* the game's tables of functions, whole */
#define VW_TABLES_HI  0x0a34c000u
#define VW_FROM       0x70u            /* in the director: the active camera's angle */
#define VW_ANGLE      0x1d0u           /*   and the one it makes */
#define VW_OBJ_BYTES  0x1d4u
#define VW_UPS        0x0b32f990u      /* the upscaler's object; seen there on the user's console on 28-12-2026 */
#define VW_UPS_ENTRY  0x0a2a8638u      /* entry 13 of its table, which frame generation changes in every game */
#define VW_UPS_ANGLE  0xa0u            /* the last angle it was given, radians */
#define VW_TEXT_LO    0x00001000u     /* the game has a function at 0x2a10, in entries 7 and 16 of this table (log of 28-12-2026, 22:18) */
#define VW_TEXT_HI    0x08ec92ccu
#define VW_COPY       0x0dba3180u      /* our place in .bss: behind everything ViceTuner keeps there (build_profile.c) and 0x214 bytes before the first variable of the game
                                        * (0x0dba3d94); no code of the game names it. Its page is the one of the runtime's ctx, written in every game. Room for 316 entries,
                                        * not 92 as at 0x0dba2680: where a table ends can only be judged, and a call behind a copy that is too short closes the game */
#define VW_COPY_LEN   0xa00u
#define VW_COPY_TAB   0x20u            /* in it: magic, address of the game's table, the two words in front of the table, the table */
#define VW_COPY_N     ((VW_COPY_LEN - VW_COPY_TAB) / 8u)
#define VW_COPY_MAGIC 0x315954565756ull        /* "VWVTY1" */
#define VW_IMAGE_END  0x0e6e4000u
#define VW_AGAIN_MS   5000u
#define VW_AGAIN_MOST 20u
#define VW_AT         0x800u           /* our place in the executable page: the system uses 337 B, vt_look.h begins at 0x900 */
#define VW_LEN        0x80u
#define VW_MIN        80u
#define VW_MAX        140u
#define VW_PLAY_MS    20000u           /* of play before the first look */
#define VW_TURN_MS    250u
#define VW_LOOKS      40u
#define VW_LOOKS_MOST 160u
#define VW_CHECKS     20u
#define VW_KEEP_MS    60000u

_Static_assert(VW_COPY_TAB + VW_ENTRY + 8u < VW_COPY_LEN, "entry 14 in the copy");
enum vw_state { VW_OFF = 0, VW_WAIT, VW_LOOK, VW_PASSED, VW_IN, VW_SEEN, VW_NOT, VW_FELL };
enum vw_why { VW_W_NONE = 0, VW_W_MARK, VW_W_WORD, VW_W_OBJECT, VW_W_TABLE, VW_W_ENTRY, VW_W_ANGLES, VW_W_ROOM, VW_W_WRITE, VW_W_NO_EFFECT, VW_W_BACK };

struct vw_io {
    int      (*read)(uint32_t pid, uint64_t va, uint8_t *b, uint32_t n);
    int      (*write)(uint32_t pid, uint64_t va, const uint8_t *b, uint32_t n);     /* the way the runtime is written */
    int      (*rw)(uint32_t pid, uint64_t va, uint32_t n);      /* the memory map: ordinary data of the game */
    int      (*table)(uint32_t pid, uint64_t va, uint64_t *v);  /* 8 bytes of data that is not executable, after asking its protection; 0 = read */
    uint64_t (*page)(uint32_t pid);                             /* the executable page, 0: none */
    int      (*data)(uint32_t pid, uint64_t va, const uint8_t *b, uint32_t n);      /* only into pages that the game itself may write; 0 = written */
    void     (*see)(uint32_t pid, uint64_t va, const char *what);                   /* into the log: how the console has this page. Only reads. NULL: not */
    int      (*same)(uint32_t pid, uint64_t va, uint64_t v);    /* 1 = where a write would go there is `v` now. Asked before each write into the game's memory. NULL: not asked */
    int      (*mark)(uint32_t v);                               /* on the disk: 1 looks, 2 works in the game, 0 gone; 0 = saved */
    void     (*flush)(void);
    void     (*log)(const char *level, const char *fmt, ...);
};
struct vw {
    uint32_t state, why, pid, pct, marked, looked;              /* pct: what is in the game, 0 = nothing of ours; looked: the look of this game is over */
    uint32_t maybe;                                              /* ViceTuner came later than the game, and ours may be in it from before: looked for also when he wants the game's own */
    uint32_t good, bad, looks, hits, ups_n, ups_hit, moved;
    uint64_t base, table, stub_va, obj;                         /* table: the game's own; obj: the object as it was last seen */
    uint32_t has, puts;                                         /* has: that object has our table; puts: how often it was put in again */
    unsigned long last, again_ms, play_ms, in_ms;                          /* in_ms: play_ms when it went in */
    float from, angle, ups, share, was;                         /* share: the upscaler's angle, in degrees, for each degree of the director's */
};

/* Called in the place of the game's function, with its arguments.
 *   push rbx; mov rbx, rdi; push [rsp + 0x28], four times (arguments on the stack, if it has any: the stack stays aligned)
 *   call [fn]; add rsp, 0x20; mov rcx, [word]; cmp rbx, [rcx]; jne out             only the object the game's word names
 *   vmovss xmm2, [rbx + 0x1d0]; vucomiss xmm2, [one]; jb out; vmovss xmm3, [max]; vucomiss xmm3, xmm2; jb out      only from 1 to 130 degrees
 *   vmulss xmm2, xmm2, [k]; vminss xmm2, xmm3, xmm2; vmovss [rbx + 0x1d0], xmm2; out: pop rbx; ret
 * Loses only registers that every call may lose, and hands on what the function gave back. Behind it, in the same page (which can be read):
 * fn, word (addresses), k, one, max (floats) and a magic. test_view.c runs these bytes. */
static const uint8_t VW_CODE[0x60] = {
    0x53,0x48,0x89,0xfb,0xff,0x74,0x24,0x28,0xff,0x74,0x24,0x28,0xff,0x74,0x24,0x28,0xff,0x74,0x24,0x28,0xff,0x15,0x46,0x00,
    0x00,0x00,0x48,0x83,0xc4,0x20,0x48,0x8b,0x0d,0x43,0x00,0x00,0x00,0x48,0x3b,0x19,0x75,0x34,0xc5,0xfa,0x10,0x93,0xd0,0x01,
    0x00,0x00,0xc5,0xf8,0x2e,0x15,0x3a,0x00,0x00,0x00,0x72,0x22,0xc5,0xfa,0x10,0x1d,0x34,0x00,0x00,0x00,0xc5,0xf8,0x2e,0xda,
    0x72,0x14,0xc5,0xea,0x59,0x15,0x1e,0x00,0x00,0x00,0xc5,0xe2,0x5d,0xd2,0xc5,0xfa,0x11,0x93,0xd0,0x01,0x00,0x00,0x5b,0xc3
};
#define VW_D_FN    0x60u
#define VW_D_WORD  0x68u
#define VW_D_K     0x70u
#define VW_D_ONE   0x74u
#define VW_D_MAX   0x78u
#define VW_D_MAGIC 0x7cu
#define VW_MAGIC   0x31565756u      /* "VWV1" */
_Static_assert(VW_D_MAGIC + 4u == VW_LEN && VW_AT % 16u == 0u && VW_AT + VW_LEN <= 0x900u, "our place in the page");

static inline void vw_piece(uint8_t b[VW_LEN], uint64_t base, uint32_t pct) {
    const uint64_t fn = base + VW_FN, word = base + VW_WORD;
    const float k = (float)pct / 100.0f, one = 1.0f, max = 130.0f;
    const uint32_t magic = VW_MAGIC;
    memcpy(b, VW_CODE, sizeof(VW_CODE));
    memcpy(b + VW_D_FN, &fn, 8u);
    memcpy(b + VW_D_WORD, &word, 8u);
    memcpy(b + VW_D_K, &k, 4u);
    memcpy(b + VW_D_ONE, &one, 4u);
    memcpy(b + VW_D_MAX, &max, 4u);
    memcpy(b + VW_D_MAGIC, &magic, 4u);
}
/* 2 = ours, for this game; 1 = ours, from an earlier one (that page may outlive a game until the console starts again); 0 = no */
static inline int vw_ours(const uint8_t b[VW_LEN], uint64_t base) {
    uint8_t w[VW_LEN];
    vw_piece(w, base, 100u);
    if (memcmp(b, w, sizeof(VW_CODE)) != 0 || memcmp(b + VW_D_MAGIC, w + VW_D_MAGIC, 4u) != 0) return 0;
    return memcmp(b + VW_D_FN, w + VW_D_FN, 16u) == 0 ? 2 : 1;
}
static inline uint32_t vw_pct_of(const uint8_t b[VW_LEN]) {
    float k;
    memcpy(&k, b + VW_D_K, 4u);
    return k >= 0.5f && k <= 2.0f ? (uint32_t)(k * 100.0f + 0.5f) : 0u;
}
static inline int vw_deg(float d) { return d >= 1.0f && d <= 130.0f; }
static inline int vw_works(const struct vw *v) { return v->state == VW_IN || v->state == VW_SEEN; }
static inline int vw_trying(const struct vw *v) { return v->marked != 0u; }        /* nothing else that is new begins meanwhile */

static inline void vw_unmark(const struct vw_io *io, struct vw *v) {
    if (v->marked) (void)io->mark(0u);
    v->marked = 0u;
}
static inline void vw_not(const struct vw_io *io, struct vw *v, uint32_t why, const char *text) {
    if (v->pct && v->table && v->why != why) {      /* from vw_angles, with ours in: whoever called takes it out first, then the mark */
        v->why = why;
        io->log("WARN", "view: %s", text);
        return;
    }
    v->state = VW_NOT;
    v->why = why;
    v->looked = 1u;
    vw_unmark(io, v);
    io->log("WARN", "view: not in this game: %s. The game's view is its own", text);
    if (io->flush) io->flush();
}

/* Once, when the game is attached. mark: what the last game left on the disk. */
static inline void vw_start(const struct vw_io *io, struct vw *v, uint32_t pid, uint64_t base, uint32_t size_fn, uint32_t mark, int asked, int open) {
    memset(v, 0, sizeof(*v));
    if (size_fn != VW_PROFILE_FN) return;
    v->pid = pid;
    v->base = base;
    v->maybe = open && (mark || asked);
    if (!mark) return;
    v->state = VW_FELL;
    v->why = VW_W_MARK;
    if (asked) io->log("WARN", "view: the last game ended early while the view was %s: nothing in this one. Choose it again to try again", mark == 1u ? "being looked at" : "being changed");
}

/* 1 = our copy still is the game's table with ours as entry 14; 0 = it is not; -1 = could not be read. Nobody but us should ever write there, but only the game knows. */
static inline int vw_copy_ok(const struct vw_io *io, const struct vw *v) {
    static uint8_t t[VW_COPY_LEN], c[VW_COPY_LEN];
    const uint64_t magic = VW_COPY_MAGIC;
    if (io->read(v->pid, v->table - 16u, t + 16u, sizeof(t) - 16u) != 0 || io->read(v->pid, v->base + VW_COPY, c, sizeof(c)) != 0) return -1;
    memcpy(t, &magic, 8u);
    memcpy(t + 8u, &v->table, 8u);
    memcpy(t + VW_COPY_TAB + VW_ENTRY, &v->stub_va, 8u);
    return memcmp(t, c, sizeof(t)) == 0;
}
static inline uint64_t vw_copy(const struct vw *v) { return v->base + VW_COPY + VW_COPY_TAB; }
static inline int vw_table_ok(const struct vw *v, uint64_t t) { return !(t & 7u) && t >= v->base + VW_TABLES_LO + 0x10u && t + VW_COPY_LEN <= v->base + VW_TABLES_HI; }

/* The word, the object, and the address of its table. 1 = read; 0 = not now; -1 = the word, -2 = the object is not in ordinary memory of the game. Says nothing. */
static inline int vw_object(const struct vw_io *io, const struct vw *v, uint64_t *obj, uint64_t *tab) {
    const uint64_t word = v->base + VW_WORD;
    *obj = *tab = 0u;
    if (!io->rw(v->pid, word, 8u)) return -1;
    if (io->read(v->pid, word, (uint8_t *)obj, 8u) != 0 || !*obj) return 0;                                 /* the game sets it when it has made the object */
    if ((*obj & 7u) || xom_range_is_forbidden(*obj, VW_OBJ_BYTES) || !io->rw(v->pid, *obj, VW_OBJ_BYTES)) return -2;
    return io->read(v->pid, *obj, (uint8_t *)tab, 8u) == 0;
}

/* The three steps. 1 = v->from and v->angle are of this moment; 0 = not now (no object yet, or a read that failed); -1 = it is not what is known (said already) */
static inline int vw_angles(const struct vw_io *io, struct vw *v) {
    const uint64_t own = v->base + VW_FN;
    uint64_t obj = 0u, tab = 0u, fn = 0u, rec[2] = { 0u, 0u };
    float a[2] = { 0.0f, 0.0f }, r = 0.0f;
    int ok = vw_object(io, v, &obj, &tab);
    if (ok == -1) { vw_not(io, v, VW_W_WORD, "the word is not in ordinary memory of the game"); return -1; }
    if (ok == -2) {
        if (++v->bad < 8u) return 0;                                                                        /* it may have been made anew this very moment */
        vw_not(io, v, VW_W_OBJECT, "the word names nothing that the memory map knows as ordinary memory");
        return -1;
    }
    if (!ok) return 0;
    v->has = tab == vw_copy(v);
    if (v->has && !v->table) {                          /* ViceTuner again in the same game: our copy says which table it is of */
        const uint64_t page = io->page(v->pid);
        uint8_t b[VW_LEN];
        if (io->read(v->pid, v->base + VW_COPY, (uint8_t *)rec, 16u) != 0 || io->read(v->pid, tab + VW_ENTRY, (uint8_t *)&fn, 8u) != 0) return 0;
        if (rec[0] != VW_COPY_MAGIC || !vw_table_ok(v, rec[1]) || !page || fn != page + VW_AT || io->read(v->pid, fn, b, sizeof(b)) != 0 || vw_ours(b, v->base) != 2) {
            vw_not(io, v, VW_W_TABLE, "the object has a table in our place that is not known");
            return -1;
        }
        v->table = rec[1];
        v->stub_va = fn;
        v->pct = vw_pct_of(b);
        if (vw_copy_ok(io, v) == 0) { vw_not(io, v, VW_W_TABLE, "our copy of the table is not what it was"); return -1; }      /* it goes out: whoever called sees to that */
        io->log("INFO", "view: the camera's object is where it was expected: table at 0x%llx, and ours is in it", (unsigned long long)(v->table - v->base));
    } else if (!v->has && tab != v->table) {            /* the first time, and should the game ever use another one */
        if (!vw_table_ok(v, tab)) {
            if (++v->bad < 8u) return 0;
            vw_not(io, v, VW_W_TABLE, "the object's table is not among the game's");
            return -1;
        }
        if (io->table(v->pid, tab + VW_ENTRY, &fn) != 0) return 0;
        if (fn != own) {
            if (vw_works(v)) return 0;                  /* another object: ours is a copy of the first one's table */
            io->log("WARN", "view: table at 0x%llx, entry 14 is 0x%llx, not 0x%x", (unsigned long long)(tab - v->base), (unsigned long long)(fn - v->base), VW_FN);
            vw_not(io, v, VW_W_ENTRY, "the function of the camera is not where it was expected");
            return -1;
        }
        if (v->table) {                                 /* never seen: then the copy is of the wrong one */
            if (v->pct) { vw_not(io, v, VW_W_TABLE, "the object has another table than before"); return -1; }
        }
        v->table = tab;
        io->log("INFO", "view: the camera's object is where it was expected: table at 0x%llx, entry 14 is the game's function", (unsigned long long)(tab - v->base));
    }
    if (io->read(v->pid, obj + VW_FROM, (uint8_t *)&a[0], 4u) != 0 || io->read(v->pid, obj + VW_ANGLE, (uint8_t *)&a[1], 4u) != 0) return 0;
    v->obj = obj;
    v->bad = 0u;
    v->from = a[0];
    v->angle = a[1];
    v->ups = io->rw(v->pid, v->base + VW_UPS + VW_UPS_ANGLE, 4u) && io->read(v->pid, v->base + VW_UPS + VW_UPS_ANGLE, (uint8_t *)&r, 4u) == 0 && r > 0.01f && r < 3.1f ?
             r * (180.0f / 3.14159265f) : 0.0f;
    return 1;
}

/* The first word of the object, from one table to the other: the way to it is walked once more right before, and it is read back. 1 = it has `to` now;
 * 0 = it could not be written or read back; -1 = there is no object with `from` (then nothing was written) */
static inline int vw_turn(const struct vw_io *io, struct vw *v, uint64_t from, uint64_t to) {
    uint64_t obj = 0u, tab = 0u, now = 0u;
    int w;
    if (vw_object(io, v, &obj, &tab) != 1) return -1;
    if (tab == to) { v->has = to == vw_copy(v); return 1; }
    if (tab != from) return -1;
    if (io->same && !io->same(v->pid, obj, from)) {     /* the write of the entry failed once and nobody knows why: never a write into a page that is not the one that is read */
        io->log("WARN", "view: a write into the object would go into another page than the one that is read: not written");
        return 0;
    }
    w = io->data(v->pid, obj, (const uint8_t *)&to, 8u);
    if (io->read(v->pid, obj, (uint8_t *)&now, 8u) != 0 || now != to) {
        io->log("WARN", "view: the object's first word was not taken: write %d, it has 0x%llx, asked 0x%llx", w, (unsigned long long)now, (unsigned long long)to);
        return 0;
    }
    v->has = to == vw_copy(v);
    return 1;
}

static inline int vw_factor(const struct vw_io *io, struct vw *v, uint32_t pct) {
    const float k = (float)pct / 100.0f;
    float b = 0.0f;
    return io->write(v->pid, v->stub_va + VW_D_K, (const uint8_t *)&k, 4u) == 0 && io->read(v->pid, v->stub_va + VW_D_K, (uint8_t *)&b, 4u) == 0 && b == k;
}
static inline void vw_count(struct vw *v) { v->hits = v->looks = v->ups_n = v->ups_hit = 0u; v->in_ms = v->play_ms; }

/* Ours goes out: 1 = the object has the game's own table again, or there is no object any more. The factor is 1 first: then the view is the game's own whatever comes. */
static inline int vw_out(const struct vw_io *io, struct vw *v) {
    const int one = vw_factor(io, v, 100u), back = vw_turn(io, v, vw_copy(v), v->table);
    if (!back || (back < 0 && !one)) {
        io->log("WARN", "view: the game's own table could not be put back%s", one ? "; the factor is 1, so the view is its own" : ", NOR the factor");
        return 0;
    }
    v->pct = 0u;
    return 1;
}
/* Out, and why. The mark goes last. What could not be taken out is not called the game's own. */
static inline void vw_out_not(const struct vw_io *io, struct vw *v, uint32_t why, const char *text) {
    if (vw_out(io, v)) { vw_not(io, v, why, text); return; }
    v->state = VW_NOT;
    v->why = VW_W_BACK;
    v->looked = 1u;
    vw_unmark(io, v);
    if (io->flush) io->flush();
}
/* What can stand in a table of functions: a function of the game; one of a library (__cxa_pure_virtual, __cxa_deleted_virtual); 0. The C++ ABI (Itanium, 3.2.6 and 3.2.7)
 * allows a 0 for a pure or deleted function, and clang puts one where nobody calls the function (GlobalDCE, virtual function elimination). They are only copied, never called or followed. */
enum { VW_E_NO = 0, VW_E_GAME, VW_E_LIB, VW_E_ZERO };
static inline int vw_kind(uint64_t base, uint64_t q) {
    if (!q) return VW_E_ZERO;
    if (q >= base && q < base + VW_IMAGE_END) return q >= base + VW_TEXT_LO && q < base + VW_TEXT_HI ? VW_E_GAME : VW_E_NO;
    return q >= 0x10000u && q <= XOM_USER_VA_MAX ? VW_E_LIB : VW_E_NO;
}
/* Where does the table end? w: the two words in front of it, then VW_COPY_N words. All of them are copied, so the only danger is a table that goes on behind them:
 * for that it needs more than 316 functions, and two pairs of unused ones that look like heads. Two proofs
 * that it does not, both looked for behind entry 14:
 *   a word that cannot stand in a table (an address in the game's data, as the type of the next table; a small number or one below 0; text): the table is over there;
 *   the head of the next table in a game without types (this one's own head is 0 0 as well): 0, 0, a function of the game. Two unused functions side by side would look the
 *   same: so where there is a 0 among the entries, it takes two such heads.
 * Returns how many entries there are, 0 = not found. *bad: the entry up to 14 that cannot be one, VW_COPY_N = none; *how: 1 or 2, the proof */
static inline uint32_t vw_table_end(uint64_t base, const uint64_t *w, uint32_t *bad, uint32_t *how) {
    const uint64_t *e = w + 2;
    uint32_t i, first = 0u, heads = 0u, zero = 0u;
    *bad = VW_COPY_N;
    *how = 0u;
    for (i = 0u; i <= VW_ENTRY / 8u; i++) {
        const int k = vw_kind(base, e[i]);
        if (k == VW_E_NO || (i == VW_ENTRY / 8u && e[i] != base + VW_FN)) { *bad = i; return 0u; }
        zero |= k == VW_E_ZERO;
    }
    for (; i < VW_COPY_N; i++) {
        if (vw_kind(base, e[i]) == VW_E_NO) {
            if (first) i = first;
            else while (!e[i - 1u]) i--;                /* the 0 in front of a type, and what fills up; entry 14 is not 0 */
            *how = 1u;
            return i;
        }
        if (w[0] || w[1] || i + 2u >= VW_COPY_N || e[i] || e[i + 1u] || vw_kind(base, e[i + 2u]) != VW_E_GAME) {
            if (!first && !e[i]) zero = 1u;             /* one among them */
            continue;
        }
        if (!first) first = i;
        heads++;
        i += 2u;
    }
    if (!heads || (zero && heads < 2u)) return 0u;
    *how = 2u;
    return first;
}
/* The table into the log: offsets in the game, 'lib' and the address, 0; what cannot be an entry with an x. n: the entries, 0 = the end is not known, then all of it */
static inline void vw_table_say(const struct vw_io *io, const struct vw *v, const uint64_t *w, uint32_t n) {
    const uint32_t most = n && n + 4u < VW_COPY_N ? n + 4u : VW_COPY_N;      /* and what comes behind it */
    char t[400];
    uint32_t i, at = 0u, from = 0u;
    io->log("INFO", "view: in front of the table: 0x%llx 0x%llx", (unsigned long long)w[0], (unsigned long long)(vw_kind(v->base, w[1]) == VW_E_NO && w[1] >= v->base ? w[1] - v->base : w[1]));
    for (i = 0u; i < most; i++) {
        const uint64_t q = w[2u + i];
        const int k = vw_kind(v->base, q), in = q >= v->base && q < v->base + VW_IMAGE_END;
        at += (uint32_t)snprintf(t + at, sizeof(t) - at, "%s%s%s%llx", n && i == n ? " | behind it:" : "", k == VW_E_LIB ? " lib:" : " ", k == VW_E_NO ? "x" : "", (unsigned long long)(in ? q - v->base : q));
        if (at < sizeof(t) - 48u && i + 1u < most) continue;
        io->log("INFO", "view: table, from entry %u:%s", from, t);
        at = 0u;
        from = i + 1u;
    }
}
/* All that has to be true before the copy goes in, only read: our two places, the table and its end, and that writes would go into the pages that are read. t: the copy as it
 * would be, still without what is ours; c: what is in our place now. 1 = ready; 0 = no, and said. say: the table into the log */
static inline int vw_ready(const struct vw_io *io, struct vw *v, uint8_t t[VW_COPY_LEN], uint8_t c[VW_COPY_LEN], uint64_t *page, uint32_t *n, int say) {
    const uint64_t at = v->base + VW_COPY, magic = VW_COPY_MAGIC;
    uint64_t w[VW_COPY_N + 2u], fn = 0u, end = 0u, obj, tab, q;
    uint8_t b[VW_LEN];
    uint32_t i, any = 0u, bad, how;
    *page = io->page(v->pid);
    if (!*page || xom_range_is_forbidden(*page, 0x4000u) || io->read(v->pid, *page + VW_AT, b, sizeof(b)) != 0) { vw_not(io, v, VW_W_ROOM, "the executable page is not there"); return 0; }
    for (i = 0u; i < sizeof(b); i++) any |= b[i];
    if (any && !vw_ours(b, v->base)) { vw_not(io, v, VW_W_ROOM, "our place in the executable page is not empty"); return 0; }
    if (!io->rw(v->pid, at, VW_COPY_LEN) || io->read(v->pid, at, c, VW_COPY_LEN) != 0) { vw_not(io, v, VW_W_ROOM, "our place for the table is not there"); return 0; }
    for (i = 0u, any = 0u; i < VW_COPY_LEN; i++) any |= c[i];
    if (any && memcmp(c, &magic, 8u) != 0) { vw_not(io, v, VW_W_ROOM, "our place for the table is not empty"); return 0; }
    if (!vw_table_ok(v, v->table) || io->table(v->pid, v->table + VW_ENTRY, &fn) != 0 || fn != v->base + VW_FN || io->table(v->pid, v->table - 16u + VW_COPY_LEN - 24u, &end) != 0 ||
        io->read(v->pid, v->table - 16u, t + 16u, VW_COPY_LEN - 16u) != 0) { vw_not(io, v, VW_W_ENTRY, "the table could not be read, or somebody changed it"); return 0; }
    memcpy(w, t + 16u, sizeof(w));
    *n = vw_table_end(v->base, w, &bad, &how);
    if (say) vw_table_say(io, v, w, *n);
    if (!*n) {
        if (bad < VW_COPY_N) {
            io->log("WARN", "view: entry %u is 0x%llx: that cannot be a function", bad, (unsigned long long)w[2u + bad]);
            vw_not(io, v, VW_W_TABLE, "the table cannot be copied: it is not what it was taken for");
        } else vw_not(io, v, VW_W_TABLE, "the table cannot be copied: its end was not found in what would be copied");
        return 0;
    }
    if (vw_object(io, v, &obj, &tab) != 1 || tab != v->table) { vw_not(io, v, VW_W_OBJECT, "the object is not there any more"); return 0; }
    memcpy(&q, c, 8u);
    if (io->same && !io->same(v->pid, obj, tab)) { vw_not(io, v, VW_W_WRITE, "a write into the object would go into another page than the one that is read"); return 0; }
    if (io->same && !io->same(v->pid, at, q)) { vw_not(io, v, VW_W_WRITE, "a write into our place would go into another page than the one that is read"); return 0; }
    if (say) io->log("OK", "view: the table can be copied: %u entries, its end is known by %s", *n, how == 1u ? "a word that cannot be an entry" : "the head of the next one");
    return 1;
}
static inline void vw_in(const struct vw_io *io, struct vw *v, uint32_t pct) {
    static uint8_t t[VW_COPY_LEN], c[VW_COPY_LEN];
    const uint64_t at = v->base + VW_COPY, magic = VW_COPY_MAGIC;
    uint8_t b[VW_LEN], w[VW_LEN];
    uint32_t n;
    uint64_t page, fn = 0u, q;
    int r;
    if (io->mark(2u) != 0) { vw_not(io, v, VW_W_MARK, "the mark could not be saved"); return; }
    v->marked = 2u;
    if (v->stub_va && vw_object(io, v, &q, &fn) == 1 && fn == vw_copy(v)) {            /* it could not be reached when ours was to go out: it has it still */
        if (vw_copy_ok(io, v) != 1) { vw_out_not(io, v, VW_W_TABLE, "our copy of the table is not what it was"); return; }
        if (!vw_factor(io, v, pct)) { vw_not(io, v, VW_W_WRITE, "the factor did not land"); return; }
        v->pct = pct;
        v->state = VW_IN;
        vw_count(v);
        return;
    }
    if (!vw_ready(io, v, t, c, &page, &n, 0)) return;
    io->log("NOTE", "view: %u %% goes into the game now: a copy of the camera's table (%u entries) with ours as entry 14, and its address into the object", pct, n);
    if (io->flush) io->flush();
    /* nobody runs our piece or uses the copy as long as the object has the game's own table, which was just read */
    vw_piece(w, v->base, pct);
    v->stub_va = page + VW_AT;
    if (io->write(v->pid, v->stub_va, w, sizeof(w)) != 0 || io->read(v->pid, v->stub_va, b, sizeof(b)) != 0 || memcmp(b, w, sizeof(w)) != 0) {
        vw_not(io, v, VW_W_WRITE, "our piece did not land in the executable page");
        return;
    }
    memcpy(t, &magic, 8u);
    memcpy(t + 8u, &v->table, 8u);
    memcpy(t + VW_COPY_TAB + VW_ENTRY, &v->stub_va, 8u);
    r = io->data(v->pid, at, t, sizeof(t));
    if (io->read(v->pid, at, c, sizeof(c)) != 0 || memcmp(c, t, sizeof(t)) != 0) {
        io->log("WARN", "view: the copy of the table was not taken: write %d", r);
        vw_not(io, v, VW_W_WRITE, "our copy of the table did not land");
        return;
    }
    r = vw_turn(io, v, v->table, vw_copy(v));
    if (r != 1) {
        (void)vw_factor(io, v, 100u);
        (void)vw_turn(io, v, vw_copy(v), v->table);     /* one that landed after all */
        vw_not(io, v, VW_W_WRITE, "the object did not take the copy of its table");
        return;
    }
    v->pct = pct;
    v->state = VW_IN;
    v->puts = 0u;
    vw_count(v);
}
/* The game made the object anew: it has the game's own table again. The copy and the piece are as they were. */
static inline void vw_put_again(const struct vw_io *io, struct vw *v, int turn) {
    if (v->puts >= VW_AGAIN_MOST) { vw_out_not(io, v, VW_W_OBJECT, "the game makes its camera's object anew too often"); return; }
    if (!v->marked) {                                   /* a write like the first one: with its mark, for a minute of play, and in its turn */
        if (!turn) return;
        if (io->mark(2u) != 0) { v->puts++; return; }
        v->marked = 2u;
    }
    v->in_ms = v->play_ms;
    if (vw_turn(io, v, v->table, vw_copy(v)) == 1) io->log("INFO", "view: the game made its camera's object anew: ours is in it again (%u)", ++v->puts);
    else v->puts++;
}

/* pct: 100 = the game's own. look: only the look is wanted. turn: nothing else is on trial. playing: the world is drawn. */
static inline void vw_tick(const struct vw_io *io, struct vw *v, uint32_t pct, uint32_t look, int turn, int playing, unsigned long now) {
    const uint32_t wide = pct != 100u && pct >= VW_MIN && pct <= VW_MAX;
    unsigned long dt = v->last ? now - v->last : 0u;
    int r;
    look |= v->maybe;
    if (!v->pid || (!wide && !look && !v->state)) return;
    if (!playing) { v->last = 0u; return; }
    if (v->last && dt < VW_TURN_MS) return;
    v->last = now;
    if (v->play_ms < 1000000000ul) v->play_ms += dt < 1000u ? dt : 1000u;
    if (v->state == VW_SEEN && v->marked && v->play_ms - v->in_ms >= VW_KEEP_MS) {        /* of play: menus and the rest mode do not count */
        vw_unmark(io, v);
        io->log("OK", "view: %u %% held for a minute: kept", v->pct);
    }
    switch (v->state) {
    case VW_OFF:
        v->state = VW_WAIT;
        return;
    case VW_WAIT:
        if (!wide && !look) { v->state = VW_OFF; return; }
        if (!turn || v->play_ms < VW_PLAY_MS) return;
        if (io->mark(1u) != 0) { vw_not(io, v, VW_W_MARK, "the mark could not be saved"); return; }
        v->marked = 1u;
        io->log("NOTE", "view: looking for the angle of the camera: one word at 0x%x, the object it names, its table. For some ten seconds", VW_WORD);
        if (io->flush) io->flush();
        v->state = VW_LOOK;
        return;                                         /* the first read comes a turn later, with the line on the disk */
    case VW_LOOK:
        if (!wide && !look && !v->pct) {                /* he does not want it any more: nothing more is read */
            vw_unmark(io, v);
            v->state = VW_OFF;
            v->good = v->bad = v->looks = v->moved = v->ups_n = 0u;
            v->table = 0ull;
            v->share = v->was = 0.0f;
            return;
        }
        r = vw_angles(io, v);
        if (r < 0) { if (v->pct) vw_out_not(io, v, v->why, "what it was put into is not there any more"); return; }
        v->looks++;
        if (r > 0) {
            const uint32_t k = v->pct ? v->pct : 100u;
            const float want = fminf(130.0f, v->from * (float)k / 100.0f);
            if (vw_deg(v->from) && vw_deg(v->angle) && fabsf(v->angle - want) < 0.5f + want * 0.01f) {
                v->good++;
                if (v->was != 0.0f && fabsf(v->angle - v->was) > 0.25f) v->moved++;
                v->was = v->angle;
                if (v->ups != 0.0f) v->share += (v->ups / v->angle - v->share) / (float)++v->ups_n;
            }
        }
        if (v->good < VW_LOOKS) {
            if (v->looks < VW_LOOKS_MOST) return;
            io->log("WARN", "view: %u of %u looks were good; the last one: %.3f and %.3f degrees", v->good, v->looks, (double)v->from, (double)v->angle);
            (v->pct ? vw_out_not : vw_not)(io, v, VW_W_ANGLES, "what stands there does not behave as the angle of the camera");
            return;
        }
        v->looked = 1u;
        v->maybe = 0u;
        io->log("OK", "view: the angle of the camera is where it was expected: %.2f degrees now, it changed %u times in %u looks (%u good); the upscaler has %.3f of it (%u looks)",
                (double)v->angle, v->moved, v->looks, v->good, (double)v->share, v->ups_n);
        if (io->flush) io->flush();
        if (look) {                                     /* is our place for the copy empty? Only read: what is there now, long before it is needed */
            uint8_t c[VW_COPY_LEN];
            uint32_t i, n = 0u;
            if (!io->rw(v->pid, v->base + VW_COPY, sizeof(c)) || io->read(v->pid, v->base + VW_COPY, c, sizeof(c)) != 0) io->log("WARN", "view: our place for the table could not be read");
            else {
                for (i = 0u; i < sizeof(c); i++) n += c[i] != 0u;
                io->log("INFO", "view: our place for the table at 0x%x: %u of %u bytes are not 0%s", VW_COPY, n, VW_COPY_LEN, v->pct ? " (ours is in it)" : "");
            }
        }
        if (io->see && look) {                          /* why the entry itself could not be changed: its page beside one where that works */
            io->see(v->pid, v->table + VW_ENTRY, "the camera's entry");
            io->see(v->pid, v->base + VW_UPS_ENTRY, "the upscaler's entry");
            if (io->flush) io->flush();
        }
        if (!v->pct) {                                  /* passed means: it can go in. The same questions as then, asked now */
            static uint8_t t[VW_COPY_LEN], c[VW_COPY_LEN];
            uint64_t page;
            uint32_t n;
            if (!vw_ready(io, v, t, c, &page, &n, 1)) return;
            if (io->flush) io->flush();
        }
        vw_unmark(io, v);
        if (v->pct) { v->state = VW_IN; vw_count(v); return; }     /* it was in already */
        v->state = VW_PASSED;
        return;
    case VW_PASSED:
        if (wide && turn) vw_in(io, v, pct);
        return;
    case VW_IN: case VW_SEEN:
        if (!wide) {
            if (vw_out(io, v)) { v->state = VW_PASSED; io->log("OK", "view: the game's own again"); }
            else { v->state = VW_NOT; v->why = VW_W_BACK; }
            vw_unmark(io, v);
            return;
        }
        if (pct != v->pct) {                            /* the checks begin again, and so does the mark */
            if (!v->marked && io->mark(2u) == 0) v->marked = 2u;
            if (!v->marked || !vw_factor(io, v, pct)) {
                vw_out_not(io, v, VW_W_WRITE, "the new factor did not land");
                return;
            }
            v->pct = pct;
            v->state = VW_IN;
            vw_count(v);
            return;
        }
        if (v->state == VW_SEEN) {                      /* only: does the object still have ours? */
            uint64_t obj, tab;
            if (now - v->again_ms < VW_AGAIN_MS) return;
            v->again_ms = now;
            if (vw_object(io, v, &obj, &tab) != 1) return;
            if (vw_copy_ok(io, v) == 0) { vw_out_not(io, v, VW_W_TABLE, "our copy of the table is not what it was"); return; }
            if (tab == v->table) vw_put_again(io, v, turn);
            return;
        }
        r = vw_angles(io, v);
        if (r < 0) { vw_out_not(io, v, v->why, "what it was put into is not there any more"); return; }
        if (r > 0 && !v->has) { vw_put_again(io, v, turn); if (!vw_works(v)) return; r = 0; }
        v->looks++;
        if (r > 0 && vw_deg(v->from) && fabsf(v->angle - fminf(130.0f, v->from * (float)pct / 100.0f)) < 0.05f + v->from * 0.002f) v->hits++;
        if (r > 0 && v->share > 0.0f && v->ups != 0.0f) { v->ups_hit += fabsf(v->ups / v->angle / v->share - 1.0f) < 0.03f; }
        if (v->looks < VW_CHECKS) return;
        if (v->hits * 2u >= v->looks) {
            v->state = VW_SEEN;
            v->again_ms = now;
            io->log("OK", "view: %u %% is at work: %.2f degrees where the game has %.2f, in %u of %u looks; the upscaler goes along in %u", pct, (double)v->angle, (double)v->from,
                    v->hits, v->looks, v->ups_hit);
        } else if (v->looks >= 3u * VW_CHECKS) {
            io->log("WARN", "view: %u of %u looks only: %.2f degrees, the game has %.2f", v->hits, v->looks, (double)v->angle, (double)v->from);
            vw_out_not(io, v, VW_W_NO_EFFECT, "the camera does not take the factor");
        }
        return;
    default: return;                                    /* VW_NOT, VW_FELL */
    }
}
/* Chosen again on the page after a fall or a no: from the beginning. Not when ours could not be taken out. */
static inline void vw_again(struct vw *v) {
    if ((v->state != VW_NOT && v->state != VW_FELL) || v->why == VW_W_BACK || v->pct) return;
    v->state = VW_OFF;
    v->why = v->looked = v->good = v->bad = v->looks = v->moved = v->ups_n = 0u;
    v->table = 0ull;
    v->share = v->was = 0.0f;
}
#endif
