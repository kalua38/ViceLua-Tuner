/* fg_probe.h -- does the game overwrite its motion vectors or depth while a generated frame still reads
 * them? The game keeps one buffer of each, so work on the next frame that starts early would mix two
 * frames in the picture. Read-only, from outside the game, a few times per session and then never again. */
#ifndef FG_PROBE_H
#define FG_PROBE_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define FG_PROBE_RUNS    24u     /* per session */
#define FG_PROBE_GAP_MS  5000u
#define FG_PROBE_SPOTS   6u

typedef int (*fg_probe_read_fn)(uint32_t pid, uint64_t addr, uint8_t *out, uint32_t len);
typedef void (*fg_probe_sleep_fn)(uint32_t us);

struct fg_probe {
    uint32_t tries, runs;            /* attempts, and those that caught a pass at work */
    uint32_t during[2], after2[2], after6[2]; /* [0] motion vectors, [1] depth: changed until then */
};

/* Address of a 2D surface from the first two words of its descriptor. */
static inline uint64_t fg_probe_base(const uint32_t *td) {
    return ((uint64_t)td[0] | ((uint64_t)(td[1] & 0xffu) << 32)) << 8;
}

static inline int fg_probe_snap(fg_probe_read_fn rd, uint32_t pid, const uint64_t base[2], uint32_t bytes,
                                uint32_t out[2][FG_PROBE_SPOTS][4]) {
    for (uint32_t s = 0u; s < 2u; s++)
        for (uint32_t i = 0u; i < FG_PROBE_SPOTS; i++) {
            uint64_t at = base[s] + (((uint64_t)bytes * (i + 1u) / (FG_PROBE_SPOTS + 1u)) & ~(uint64_t)0xffu);
            /* some memory reads "fine" without a byte copied: that must not look like an answer */
            for (uint32_t k = 0u; k < 4u; k++)
                out[s][i][k] = 0xa5c33c5au ^ (i * 4u + k);
            if (rd(pid, at, (uint8_t *)out[s][i], 16u) != 0 ||
                (out[s][i][0] == (0xa5c33c5au ^ (i * 4u)) && out[s][i][3] == (0xa5c33c5au ^ (i * 4u + 3u))))
                return -1;
        }
    return 0;
}

static inline void fg_probe_count(uint32_t to[2], uint32_t a[2][FG_PROBE_SPOTS][4], uint32_t b[2][FG_PROBE_SPOTS][4]) {
    for (uint32_t s = 0u; s < 2u; s++)
        to[s] += memcmp(a[s], b[s], sizeof(a[s])) != 0;
}

/* One attempt, at most about 45 ms. seq_va: last pass submitted; fence_va: last pass finished. */
static inline void fg_probe_run(struct fg_probe *p, fg_probe_read_fn rd, fg_probe_sleep_fn nap, uint32_t pid,
                                uint64_t seq_va, uint64_t fence_va, const uint32_t vel_td[2], const uint32_t dep_td[2],
                                uint32_t bytes) {
    uint32_t a[2][FG_PROBE_SPOTS][4], b[2][FG_PROBE_SPOTS][4], seq = 0u, fence = 0u, i;
    uint64_t base[2] = { fg_probe_base(vel_td), fg_probe_base(dep_td) };
    struct fg_probe n = *p;
    p->tries++;
    n.tries = p->tries;
    if (!base[0] || !base[1] || bytes < 0x10000u)
        return;
    for (i = 0u; i < 90u; i++) {
        if (rd(pid, seq_va, (uint8_t *)&seq, 4u) != 0 || rd(pid, fence_va, (uint8_t *)&fence, 4u) != 0)
            return;
        if (seq > 1u && fence == seq - 1u)
            break;
        nap(300u);
    }
    if (i == 90u || fg_probe_snap(rd, pid, base, bytes, a) != 0 ||
        rd(pid, fence_va, (uint8_t *)&fence, 4u) != 0 || fence != seq - 1u)
        return;                      /* the pass ended before the first look was complete */
    for (i = 0u; i < 60u && fence != seq; i++) {
        nap(200u);
        if (rd(pid, fence_va, (uint8_t *)&fence, 4u) != 0)
            return;
        if ((int32_t)(fence - seq) > 0)
            return;
    }
    if (fence != seq || fg_probe_snap(rd, pid, base, bytes, b) != 0)
        return;
    fg_probe_count(n.during, a, b);
    nap(2000u);
    if (fg_probe_snap(rd, pid, base, bytes, b) != 0)
        return;
    fg_probe_count(n.after2, a, b);
    nap(4000u);
    if (fg_probe_snap(rd, pid, base, bytes, b) != 0)
        return;
    fg_probe_count(n.after6, a, b);
    n.runs++;
    *p = n;
}

static inline int fg_probe_text(const struct fg_probe *p, char *buf, size_t cap) {
    return snprintf(buf, cap, "fg_probe: %u passes seen in %u tries | overwritten while read: motion %u, depth %u | "
                    "2 ms later: %u, %u | 6 ms later: %u, %u", p->runs, p->tries, p->during[0], p->during[1],
                    p->after2[0], p->after2[1], p->after6[0], p->after6[1]);
}
#endif
