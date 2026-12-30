/* fg_qlook.h -- the driver's table of queues was not where fg_queue.h looks for it. Why not? A look that says so in the log, and
 * nothing else: it only reads, in the data of libSceAgcDriver, and nothing is concluded from it by the program.
 *
 * Firmware 14.42, 27 December: "no table of queues found in the driver", three times. That line says the same when the library's
 * data was not found, when it could not be read, and when what is there looks different than on 13.00. This look tells them apart:
 *
 *   1. fg_ql_lib    which pieces of memory follow the driver's code, and what comes after them;
 *   2. fg_ql_load   how many of their pages could be read, came back untouched, or hold only zeros;
 *   3. fg_ql_find   anything that is built like such a table, whatever its size and first number: at least 16 entries in a row,
 *                   equally far apart, that count up by one (a queue's number) or hold their own address;
 *   4. fg_ql_words  the words of three entries, and ten seconds later fg_ql_moved: which words of which entries grew meanwhile.
 *                   The one that grows by our passes in 48, and stands still in the queues nobody uses, counts the submissions.
 *
 * At most 1 MiB is read, once (twice when nothing was found), and 16 KiB ten seconds later. */
#ifndef FG_QLOOK_H
#define FG_QLOOK_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fg_queue.h"
#include "vt_bridge.h"
#include "xom_vma_guard.h"

#define FG_QL_SEGS   12u
#define FG_QL_PAGE   0x4000u
#define FG_QL_MOST   0x100000u                  /* bytes of data to look at */
#define FG_QL_RUN    16u                        /* so many entries in a row are no accident */
#define FG_QL_STEP   0x400u                     /* the largest entry */
#define FG_QL_GUESS  3u
#define FG_QL_KEEP   0x4000u                    /* bytes of a table to compare ten seconds later */
#define FG_QL_NONE   0xffffffffu

struct fg_ql_lib { struct vt_map code, seg[FG_QL_SEGS], next; uint32_t n; };
struct fg_ql_load { uint64_t at; uint32_t len, pages, refused, untouched, cut, zero; };
/* at: the first entry; id, self: where in an entry its number and its own address are (FG_QL_NONE: not seen) */
struct fg_ql_guess { uint64_t at; uint32_t entry, n, first, id, self; };

/* What belongs to the library of this function. 0: nothing. Wider than xom_agc_data() on purpose: a gap that is too large for that
 * one is one of the answers. What lies behind such a gap is only listed, never read. */
static inline uint32_t fg_ql_lib(const struct vt_map *m, int n, uint64_t fn, struct fg_ql_lib *l) {
    int i;
    memset(l, 0, sizeof(*l));
    for (i = 0; i < n && !(fn >= m[i].lo && fn < m[i].hi); i++) { }
    if (i >= n)
        return 0u;
    l->code = m[i];
    for (i++; i < n; i++) {
        const uint64_t end = l->n ? l->seg[l->n - 1u].hi : l->code.hi;
        l->next = m[i];
        if (m[i].lo - end > 0x100000u || (m[i].prot & 4u) || l->n == FG_QL_SEGS || xom_range_is_forbidden(m[i].lo, m[i].hi - m[i].lo))
            break;
        l->seg[l->n++] = m[i];
        memset(&l->next, 0, sizeof(l->next));
    }
    return l->n;
}
static inline int fg_ql_lib_text(const struct fg_ql_lib *l, uint64_t fn, uint64_t lo, uint64_t hi, char *buf, size_t cap) {
    int n = snprintf(buf, cap, "fg_queue: look: the driver's code is at 0x%llx, %llx long, SubmitAcb at +%llx; behind it:", (unsigned long long)l->code.lo,
                     (unsigned long long)(l->code.hi - l->code.lo), (unsigned long long)(fn - l->code.lo));
    uint32_t k;
    for (k = 0u; k < l->n && n > 0 && (size_t)n + 40u < cap; k++)
        n += snprintf(buf + n, cap - (size_t)n, " +%llx %llx %c%c", (unsigned long long)(l->seg[k].lo - l->code.lo), (unsigned long long)(l->seg[k].hi - l->seg[k].lo),
                      l->seg[k].prot & 1u ? 'r' : '-', l->seg[k].prot & 2u ? 'w' : '-');
    if (n > 0 && (size_t)n < cap)
        n += lo ? snprintf(buf + n, cap - (size_t)n, " | searched +%llx..+%llx", (unsigned long long)(lo - l->code.lo), (unsigned long long)(hi - l->code.lo))
                : snprintf(buf + n, cap - (size_t)n, " | searched NOTHING: no data was found");
    if (n > 0 && (size_t)n < cap && l->next.hi)
        n += snprintf(buf + n, cap - (size_t)n, " | then +%llx %s", (unsigned long long)(l->next.lo - l->code.lo), l->next.prot & 4u ? "code" : "data");
    return n;
}

/* Its data, as it is now, in one piece: b has FG_QL_MOST bytes. What cannot be read stays zero. */
static inline uint32_t fg_ql_load(fg_q_rd rd, uint32_t pid, const struct fg_ql_lib *l, uint8_t *b, struct fg_ql_load *o) {
    uint32_t k, i, p;
    memset(o, 0, sizeof(*o));
    memset(b, 0, FG_QL_MOST);
    for (k = 0u; k < l->n; k++) {
        uint64_t a;
        if (l->seg[k].lo - (k ? l->seg[k - 1u].hi : l->code.hi) > 0x10000u)
            break;
        if (!(l->seg[k].prot & 1u))
            continue;
        if (!o->at)
            o->at = l->seg[k].lo;
        for (a = l->seg[k].lo; a < l->seg[k].hi && a - o->at < FG_QL_MOST; a += FG_QL_PAGE) {
            uint8_t *d = b + (a - o->at);
            uint32_t n = l->seg[k].hi - a < FG_QL_PAGE ? (uint32_t)(l->seg[k].hi - a) : FG_QL_PAGE;
            n = n < FG_QL_MOST - (uint32_t)(a - o->at) ? n : FG_QL_MOST - (uint32_t)(a - o->at);
            o->pages++;
            memset(d, 0x5a, n);                 /* a read may say it is fine and copy nothing, or not all of it */
            if (rd(pid, a, d, n) != 0) {
                o->refused++;
                memset(d, 0, n);
                continue;
            }
            for (i = n; i && d[i - 1u] == 0x5au; i--) { }
            if (!i) {
                o->untouched++;
            } else if (n - i >= 64u) {
                o->cut++;
            } else {
                i = n;
            }
            memset(d + i, 0, n - i);
            for (p = 0u; p < i && !d[p]; p++) { }
            o->zero += i && p == i;
            o->len = (uint32_t)(a - o->at) + n;
        }
    }
    return o->len;
}

/* How many entries from p on, e bytes apart: their numbers count up (self 0), or they hold an address that moves with them. */
static inline uint32_t fg_ql_run(const uint8_t *b, uint32_t len, uint64_t va, uint32_t p, uint32_t e, uint32_t self) {
    const uint32_t v = self ? 0u : fg_q_u32(b + p);
    const uint64_t d = self ? va + p - fg_q_u64(b + p) : 0ull;
    uint32_t n = 0u;
    for (; (uint64_t)p + n * e + 8u <= len && n < 256u; n++)
        if (self ? va + p + (uint64_t)n * e - fg_q_u64(b + p + n * e) != d : fg_q_u32(b + p + n * e) != v + n)
            break;
    return n;
}
/* One whose entries hold their own address says more than any list of numbers, however long that is. */
static inline uint32_t fg_ql_rank(const struct fg_ql_guess *g) { return g->n + (g->self != FG_QL_NONE ? 1000u : 0u); }
/* What looks like a table, those with their own address first, and then the longest. The published one is 56 entries of 0x90 from 20 on, id at 0, own address at +48. */
static inline uint32_t fg_ql_find(const uint8_t *b, uint32_t len, uint64_t va, struct fg_ql_guess *g) {
    uint32_t p, e, k, m, n, self, found = 0u;
    for (self = 0u; self < 2u; self++)
        for (p = 0u; p + 8u <= len; p += self ? 8u : 4u) {
            struct fg_ql_guess q;
            if (self ? fg_q_u64(b + p) < va || va + p - fg_q_u64(b + p) >= FG_QL_STEP : fg_q_u32(b + p) - 1u >= 0x60u)
                continue;
            for (e = 0x20u; e <= FG_QL_STEP && p + e + 8u <= len; e += 8u) {
                if ((n = fg_ql_run(b, len, va, p, e, self)) < FG_QL_RUN)
                    continue;
                q = (struct fg_ql_guess){ va + p, e, n, self ? FG_QL_NONE : fg_q_u32(b + p), self ? FG_QL_NONE : 0u, FG_QL_NONE };
                if (self) {
                    q.at = fg_q_u64(b + p);
                    q.self = (uint32_t)(va + p - q.at);
                }
                for (k = 0u; k < found; k++) {  /* another word or entry of one that is known already? */
                    const uint64_t s = q.at > g[k].at ? q.at - g[k].at : g[k].at - q.at;
                    if (g[k].entry != e || s >= (uint64_t)e * (g[k].n > q.n ? g[k].n : q.n))
                        continue;
                    if (self && g[k].self == FG_QL_NONE && q.at <= g[k].at && s / e <= g[k].first) {      /* its own address says where an entry begins, */
                        g[k].id = (uint32_t)(s % e);                                                    /*   and whether there is a number 0 */
                        g[k].first -= (uint32_t)(s / e);
                        g[k].n += (uint32_t)(s / e);
                        g[k].at = q.at;
                        g[k].self = q.self;
                        g[k].n = q.n < g[k].n ? q.n : g[k].n;
                        for (q = g[k]; k && fg_ql_rank(&g[k - 1u]) < fg_ql_rank(&q); k--)
                            g[k] = g[k - 1u];
                        g[k] = q;
                    }
                    break;
                }
                if (k < found)
                    break;
                for (k = 0u; k < found && fg_ql_rank(&g[k]) >= fg_ql_rank(&q); k++) { }
                if (k == FG_QL_GUESS)
                    break;
                found += found < FG_QL_GUESS;
                for (m = found - 1u; m > k; m--)
                    g[m] = g[m - 1u];
                g[k] = q;
                break;
            }
        }
    return found;
}
/* Is this an address in memory that can be read and written, and is no code? m: the game's memory map, in order. */
static inline int fg_ql_data(const struct vt_map *m, int n, uint64_t v) {
    int a = 0, b = n;
    while (a < b) {
        const int k = (a + b) / 2;
        if (v < m[k].lo)
            b = k;
        else if (v >= m[k].hi)
            a = k + 1;
        else
            return (m[k].prot & 7u) == 3u;
    }
    return 0;
}
/* No table: a row of addresses of something outside the library may be the way to it (one block for each queue). The longest row, or
 * 0; *apart: how far from each other they point, 0 when that differs. Only addresses of data: every library has a long row of
 * addresses of other libraries' functions. Nobody follows them. */
static inline uint32_t fg_ql_row(const uint8_t *b, uint32_t len, const struct vt_map *m, int maps, uint64_t lib_lo, uint64_t lib_hi, uint32_t *at, uint64_t *apart) {
    uint32_t p, n = 0u, best = 0u, k;
    for (p = 0u; p + 8u <= len; p += 8u) {
        const uint64_t v = fg_q_u64(b + p);
        n = v >= 0x200000000ull && v < 0x800000000000ull && !(v & 7u) && (v < lib_lo || v >= lib_hi) && fg_ql_data(m, maps, v) ? n + 1u : 0u;
        if (n > best) {
            best = n;
            *at = p + 8u - n * 8u;
        }
    }
    *apart = 0ull;
    if (best > 1u) {
        *apart = fg_q_u64(b + *at + 8u) - fg_q_u64(b + *at);
        for (k = 2u; k < best && *apart; k++)
            if (fg_q_u64(b + *at + k * 8u) - fg_q_u64(b + *at + k * 8u - 8u) != *apart)
                *apart = 0ull;
    }
    return best;
}
static inline int fg_ql_guess_text(const struct fg_ql_guess *g, uint64_t fn, char *buf, size_t cap) {
    char id[40] = "no number seen", self[40] = "no address of its own";
    if (g->id != FG_QL_NONE)
        snprintf(id, sizeof(id), "from number %x, at +%x", g->first, g->id);
    if (g->self != FG_QL_NONE)
        snprintf(self, sizeof(self), "its own address at +%x", g->self);
    return snprintf(buf, cap, "fg_queue: look: %u entries of 0x%x bytes at 0x%llx, SubmitAcb %c 0x%llx: %s; %s", g->n, g->entry, (unsigned long long)g->at,
                    g->at < fn ? '-' : '+', (unsigned long long)(g->at < fn ? fn - g->at : g->at - fn), id, self);
}
/* The words of an entry that are not zero. */
static inline int fg_ql_words(const uint8_t *e, uint32_t size, uint32_t name, char *buf, size_t cap) {
    int n = snprintf(buf, cap, "fg_queue: look: entry %x:", name);
    uint32_t o;
    for (o = 0u; o + 8u <= size && n > 0 && (size_t)n + 24u < cap; o += 8u)
        if (fg_q_u64(e + o))
            n += snprintf(buf + n, cap - (size_t)n, " +%x %llx", o, (unsigned long long)fg_q_u64(e + o));
    return n;
}
/* What moved in the word at o: in which entries, and by how much. 0: nothing. */
static inline int fg_ql_moved(const uint8_t *a, const uint8_t *b, const struct fg_ql_guess *g, uint32_t kept, uint32_t o, char *buf, size_t cap) {
    const uint32_t first = g->first == FG_QL_NONE ? 0u : g->first;
    uint32_t k, any = 0u;
    int n = snprintf(buf, cap, "fg_queue: look: +%x moved:", o);
    for (k = 0u; k < kept && n > 0 && (size_t)n + 32u < cap; k++) {
        const uint64_t was = fg_q_u64(a + k * g->entry + o), is = fg_q_u64(b + k * g->entry + o);
        if (was == is)
            continue;
        any++;
        n += snprintf(buf + n, cap - (size_t)n, " %x:%lld", first + k, (long long)(is - was));
    }
    return any ? n : 0;
}
#endif
