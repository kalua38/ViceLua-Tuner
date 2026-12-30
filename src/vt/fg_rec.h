/* fg_rec.h -- fg_record=1, "Registro completo": the file. One evening in blocks that can be read alone, and nobody in the game ever waits for it.
 *
 * The thread that looks at the game only fills blocks in memory. Another one writes them, a few KB at a time, and makes the disk keep them every 4 s: a disk that is
 * slow or full never holds up a look. Without a second thread (or in the tests) fr_disk_turn is called from the looks.
 *
 * The file is a row of blocks: struct fr_head, then len bytes. The checksum covers both, so what a power cut leaves half written is passed over, and what comes
 * behind a damaged block is found by its magic. A block of kind FR_RECORDS holds records: type, version, length with these 8 bytes, ms since the recording began,
 * then what fg_rec_game.h and fg_rec_sys.h say. One of kind FR_TRACE holds struct fr_trace_at and then bytes of a piece of today's trace (fg_trace.h) exactly
 * as that one has them. tools/lee_registro.py reads it.
 *
 * Two files take turns, registro-1.bin and registro-2.bin. A new recording goes over the older one, or over one that never got anywhere. */
#ifndef FG_REC_H
#define FG_REC_H
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

#define FR_MAGIC     0x31424756u                /* "VGB1" */
#define FR_ROOM      8160u                      /* of a block, without its head */
#define FR_SLOTS     32u                        /* blocks that can wait for the disk: more than a minute */
#define FR_BLOCK_MS  2000u                      /* a block is closed after so long, full or not */
#define FR_SYNC_MS   4000u                      /* and is safe from a power cut after so long at most */
#define FR_FILE_MOST (70u << 20)                /* two of them and a capture (fg_grab=) stay under 200 MB */
#define FR_LEAVE     (2ull << 30)               /* of the disk, never used */
#define FR_SHORT     (128u << 10)               /* a recording of less than half a minute: the first to go */
#define FR_TRIES     20u                        /* a second apart, before the disk is given up */

enum { FR_RECORDS = 1, FR_TRACE = 2 };
enum { FR_T_TEXT = 1, FR_T_NOTE, FR_T_SET, FR_T_MARK, FR_T_SECOND, FR_T_FRAMES, FR_T_IMAGE, FR_T_PLACE, FR_T_QUEUES, FR_T_MAP, FR_T_DETAIL, FR_T_CPU, FR_T_NAME, FR_T_STATE, FR_T_CLOCKS, FR_T_SOURCE, FR_T_CHANGE };
struct fr_head { uint32_t magic, len, crc, seq, session, at_ms; uint16_t kind, ver; uint32_t lost; };     /* session: s since 1970; lost: blocks that found no room, so far */
struct fr_rec  { uint8_t type, ver; uint16_t len; uint32_t at_ms; };
struct fr_trace_at { uint32_t seq, off, session, build; int32_t begin; uint32_t ix, us, flips, flip_us, ms; uint8_t set[16]; };   /* where the reader of a trace stands at these bytes */
_Static_assert(sizeof(struct fr_head) == 32u && sizeof(struct fr_rec) == 8u && sizeof(struct fr_trace_at) == 56u, "the file");

enum { FR_OPEN = 1, FR_DATA, FR_CLOSE };
enum { FR_D_IDLE = 0, FR_D_WRITING, FR_D_NO_FILE, FR_D_ERRORS, FR_D_FULL, FR_D_LOW };       /* the last four: over for this recording */
struct fr_slot { uint32_t op, len; uint8_t b[sizeof(struct fr_head) + FR_ROOM]; };
struct fr {
    /* the side that looks */
    uint32_t on, session, seq, lost, pos;
    unsigned long begin_ms, cur_ms;
    uint8_t  cur[FR_ROOM];
    /* between the two: head belongs to the disk, tail to the other */
    uint32_t head, tail;
    struct fr_slot q[FR_SLOTS];
    /* the side of the disk; the other one only reads state and bytes */
    uint32_t state, bytes, file, errors, tries, worst_us, dirty;
    int      fd;
    unsigned long sync_ms, try_ms, free_ms;
    const char *path[2];
};
#define FR_GET(x)    __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define FR_PUT(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static ssize_t (*fr_pwrite)(int, const void *, size_t, off_t) = pwrite;                      /* the tests fill and stop the disk here */
static int     (*fr_fsync)(int) = fsync;
static uint64_t (*fr_free)(const char *path) = NULL;

static inline uint32_t fr_crc(uint32_t c, const void *p, uint32_t n) {
    static uint32_t t[256];
    const uint8_t *b = (const uint8_t *)p;
    uint32_t i, k, v;
    if (!FR_GET(t[255])) {                      /* any thread may do it: the values are the same; the last one says that all are there */
        for (i = 0u; i < 256u; i++) {
            for (v = i, k = 0u; k < 8u; k++) v = v >> 1 ^ (v & 1u ? 0xedb88320u : 0u);
            FR_PUT(t[i], v);
        }
    }
    for (c = ~c; n; n--) c = t[(c ^ *b++) & 255u] ^ c >> 8;
    return ~c;
}

/* ---- the side that looks ---- */
static inline struct fr_slot *fr_slot(struct fr *r) { return r->tail - FR_GET(r->head) < FR_SLOTS ? &r->q[r->tail % FR_SLOTS] : NULL; }
static inline void fr_block(struct fr *r, uint32_t kind, const void *a, uint32_t an, const void *b, uint32_t bn, unsigned long now) {
    struct fr_slot *s = fr_slot(r);
    struct fr_head h = { FR_MAGIC, an + bn, 0u, 0u, r->session, (uint32_t)(now - r->begin_ms), (uint16_t)kind, 1u, r->lost };
    if (!s || r->tail - FR_GET(r->head) >= FR_SLOTS - 1u) {     /* the last place is for the end */
        r->lost++;
        return;
    }
    h.seq = ++r->seq;
    memcpy(s->b + sizeof(h), a, an);
    if (bn) memcpy(s->b + sizeof(h) + an, b, bn);
    h.crc = fr_crc(fr_crc(0u, &h, sizeof(h)), s->b + sizeof(h), an + bn);
    memcpy(s->b, &h, sizeof(h));
    s->op = FR_DATA;
    s->len = (uint32_t)sizeof(h) + an + bn;
    FR_PUT(r->tail, r->tail + 1u);
}
static inline void fr_seal(struct fr *r, unsigned long now) {
    if (r->pos) fr_block(r, FR_RECORDS, r->cur, r->pos, NULL, 0u, now);
    r->pos = 0u;
}
/* One record. at: when it was so, the same clock as now. */
static inline void fr_put(struct fr *r, uint32_t type, const void *p, uint32_t n, unsigned long at, unsigned long now) {
    struct fr_rec h = { (uint8_t)type, 1u, (uint16_t)(sizeof(h) + n), at > r->begin_ms ? (uint32_t)(at - r->begin_ms) : 0u };
    if (!r->on || n > FR_ROOM - sizeof(h)) return;
    if (r->pos + sizeof(h) + n > FR_ROOM) fr_seal(r, now);
    if (!r->pos) r->cur_ms = now;
    memcpy(r->cur + r->pos, &h, sizeof(h));
    memcpy(r->cur + r->pos + sizeof(h), p, n);
    r->pos += (uint32_t)sizeof(h) + n;
}
static inline void fr_trace(struct fr *r, const struct fr_trace_at *at, const uint8_t *p, uint32_t n, unsigned long now) {
    struct fr_trace_at a = *at;
    while (r->on && n) {                        /* never cut: a piece of the trace gives at most 4 KB or five seconds at a time; the loop is for a disk that was full */
        const uint32_t k = n < FR_ROOM - sizeof(a) ? n : FR_ROOM - (uint32_t)sizeof(a);
        fr_block(r, FR_TRACE, &a, sizeof(a), p, k, now);
        a.off += k; p += k; n -= k;
        a.set[0] = 0u;                          /* what is behind a cut cannot be read alone */
    }
}
static inline void fr_tick(struct fr *r, unsigned long now) { if (r->on && r->pos && now - r->cur_ms >= FR_BLOCK_MS) fr_seal(r, now); }
static inline int fr_begin(struct fr *r, uint32_t wall, unsigned long now) {
    struct fr_slot *s;
    if (FR_GET(r->head) != r->tail || !(s = fr_slot(r))) return 0;      /* the last one is not on the disk yet */
    r->session = wall; r->begin_ms = now;
    r->seq = r->lost = r->pos = 0u;
    s->op = FR_OPEN; s->len = 0u;
    FR_PUT(r->state, FR_D_IDLE); FR_PUT(r->bytes, 0u);
    FR_PUT(r->tail, r->tail + 1u);
    r->on = 1u;
    return 1;
}
static inline void fr_end(struct fr *r, unsigned long now) {
    struct fr_slot *s;
    if (!r->on) return;
    fr_seal(r, now);
    r->on = 0u;
    if ((s = fr_slot(r))) { s->op = FR_CLOSE; s->len = 0u; FR_PUT(r->tail, r->tail + 1u); }
}
static inline int fr_over(const struct fr *r) { return FR_GET(r->state) >= FR_D_NO_FILE; }

/* ---- the side of the disk ---- */
static inline uint64_t fr_disk_free(const char *path) {
    char dir[160];
    struct statvfs v;
    char *e;
    if (fr_free) return fr_free(path);
    if (strlen(path) >= sizeof(dir)) return ~0ull;
    memcpy(dir, path, strlen(path) + 1u);
    if ((e = strrchr(dir, '/'))) *e = 0;
    return statvfs(dir, &v) == 0 ? (uint64_t)v.f_bavail * v.f_frsize : ~0ull;       /* not known: a full disk says so itself */
}
/* When the recording in this file began and how long the file is; 0 = there is none. */
static inline uint32_t fr_look_at(const char *path, uint32_t *bytes) {
    struct fr_head h;
    struct stat st;
    int fd = open(path, O_RDONLY);
    uint32_t s = 0u;
    *bytes = 0u;
    if (fd < 0) return 0u;
    if (fstat(fd, &st) == 0 && pread(fd, &h, sizeof(h), 0) == (ssize_t)sizeof(h) && h.magic == FR_MAGIC) { s = h.session; *bytes = (uint32_t)st.st_size; }
    close(fd);
    return s;
}
static inline uint32_t fr_open(struct fr *r) {
    uint32_t n[2], s[2], k;
    for (k = 0u; k < 2u; k++) s[k] = fr_look_at(r->path[k], &n[k]);
    k = !s[0] ? 0u : !s[1] ? 1u : (n[0] < FR_SHORT) != (n[1] < FR_SHORT) ? n[1] < FR_SHORT : s[1] < s[0];
    unlink(r->path[k]);
    if (fr_disk_free(r->path[k]) < FR_LEAVE + (16ull << 20)) {      /* the other one goes too before the disk gets tight */
        unlink(r->path[!k]);
        if (fr_disk_free(r->path[k]) < FR_LEAVE + (16ull << 20)) return FR_D_LOW;
    }
    r->fd = open(r->path[k], O_RDWR | O_CREAT | O_TRUNC, 0666);
    FR_PUT(r->file, k);
    return r->fd >= 0 ? FR_D_WRITING : FR_D_NO_FILE;
}
static inline void fr_give_up(struct fr *r, uint32_t why) {
    if (r->fd >= 0) { fr_fsync(r->fd); close(r->fd); }
    r->fd = -1;
    FR_PUT(r->state, why);
}
static inline void fr_disk_turn(struct fr *r, unsigned long now) {
    uint32_t h = r->head;
    while (h != FR_GET(r->tail)) {
        struct fr_slot *s = &r->q[h % FR_SLOTS];
        if (s->op == FR_OPEN) {
            r->fd = -1;
            r->errors = r->tries = r->dirty = 0u;
            r->sync_ms = r->free_ms = now;
            FR_PUT(r->state, fr_open(r));
        } else if (s->op == FR_DATA && r->state == FR_D_WRITING) {
            if (r->tries && now - r->try_ms < 1000u) return;
            if (r->bytes + s->len > FR_FILE_MOST) {
                fr_give_up(r, FR_D_FULL);
            } else if (fr_pwrite(r->fd, s->b, s->len, (off_t)r->bytes) != (ssize_t)s->len) {      /* the same again in a second, over what is there of it */
                r->errors++;
                r->try_ms = now;
                if (++r->tries < FR_TRIES) return;
                fr_give_up(r, FR_D_ERRORS);
            } else {
                r->tries = 0u;
                r->dirty = 1u;
                FR_PUT(r->bytes, r->bytes + s->len);
            }
        } else if (s->op == FR_CLOSE && r->state == FR_D_WRITING) {
            fr_give_up(r, FR_D_IDLE);
        }
        FR_PUT(r->head, ++h);
    }
    if (r->state != FR_D_WRITING) return;
    if (r->dirty && now - r->sync_ms >= FR_SYNC_MS) { fr_fsync(r->fd); r->dirty = 0u; r->sync_ms = now; }
    if (now - r->free_ms >= 10000u) {
        r->free_ms = now;
        if (fr_disk_free(r->path[r->file]) < FR_LEAVE) {
            unlink(r->path[!r->file]);
            if (fr_disk_free(r->path[r->file]) < FR_LEAVE) fr_give_up(r, FR_D_LOW);
        }
    }
}
#endif
