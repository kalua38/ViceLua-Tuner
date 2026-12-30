/* fg_ui.h -- the daemon's half of the masks of the game's interface: may the GPU read the game's own image, and until when?
 *
 * The small pass before every generated image (fg/fg_inter_pre.s) can turn the image in which the game draws its interface into a
 * mask in our memory. Then the big shaders know what is interface and guess nothing. The danger is the address: the GPU stops, and the game with it,
 * when it reads memory that the game has given back. Nobody inside the game looks after that address, so the pass gets it on loan:
 *
 *   - two words travel in the packets of the small pass (fg_shkit_host.h, FG_SH_PRE_UI): the address with a few bits, and a moment on the GPU's own
 *     clock. The code in the game copies them with the other packets and knows nothing about them, so it is the same as without all this.
 *   - the pass reads the image only before that moment. It is never more than FG_UI_LEASE (300 ms) after the last pass the daemon has seen the
 *     end of, and it is only moved on after a look that found everything in place: the game goes on recording frames; its images are still the same
 *     ones; its own draws still name the image; its memory can be read, from the first block to the last.
 *   - a daemon that hangs, is ended or is busy with something else, and a menu, in which no pass runs, end the loan by themselves. After a menu nothing
 *     goes by what was known before it: the image has to be named again by a draw of a new frame, twice.
 *   - inside the game the pass itself comes only behind frames whose vectors and depth were copied in the same place with the same descriptors, two
 *     in a row (fg_copy.h): never in a menu, nor after a change of the resolution.
 *   - the image is read for a fraction of a millisecond, at the beginning of the pass, right behind the frame that has just used it. The big shaders and
 *     the fills, which run on into the next frame, read only the mask.
 *
 * What is left: the game gives the image back while it draws, without a stop of 150 ms and without touching vectors, depth or output. ps5-fgng
 * and ViceFX live with the same, and with a longer one.
 *
 * Is it the right image, and still that of this frame? The pass compares it with the picture at 2048 points every time and says no by itself (the
 * numbers are at +0x170 of its table); then that image goes by the old rules. In the first minutes nobody uses the masks: only the numbers are read.
 *
 * The search for the image is Arctco's, the masks are the idea of Sword and VibePorter (ps5-mvfg), carried on in ps5-fgng (loader/uiscan.c, core/ui.c) and
 * ViceFX, all GPL-3.0-or-later. */
#ifndef FG_UI_H
#define FG_UI_H
#include "fg_layer.h"
#include "fg_shkit_host.h"

#define FG_UI_READ       0x2000000u     /* first word, with FG_SH_UI_ONE: the image may be read */
#define FG_UI_USE        0x4000000u     /*   the big shaders may use the masks */
#define FG_UI_LEASE      458u           /* 300 ms, in steps of 65536 / 100 MHz */
#define FG_UI_AGAIN      122u           /* 80 ms: moved on so often */
#define FG_UI_STEP_NS    655360u
#define FG_UI_STILL_US   150000u        /* no new frame for so long: a menu, a loading screen, the end */
#define FG_UI_FRESH_US   120000u        /* what a pass said is news for so long */
#define FG_UI_SPOTS      512u           /* of 64 KiB, one word in each */
#define FG_UI_ROOM       120u           /* blocks of a copy (fg_copy.h): the mask lies in the last 8 of 128 */
#define FG_UI_TELL       0x170u         /* in the table of a pass: what the small one says, four words */
#define FG_UI_LOOKS      300u           /* passes that have to agree before anything is used */
#define FG_UI_POINTS     300u           /*   and white or black points in them */
#define FG_UI_LOOKS_AGAIN 90u          /*   three seconds of them in the games after the one that proved it: the same programs, and the judge goes on as always */
#define FG_UI_JUDGE      900u           /* passes, half a minute of them, before it counts as another image: the game fades to black with the interface still in its
                                         * image (ps5-fgng saw that on five consoles), and then the right one looks as wrong for two or three seconds */
#define FG_UI_FORGIVE_US 120000000u     /* and a window with too many refused passes is forgotten after so long without another */
#define FG_UI_LOOK_MS     20000u        /* good play of the first step: 600 passes, each of them asked at 2048 points */
#define FG_UI_USE_MS      40000u        /*   and of the second: one good minute together */
#define FG_UI_WAIT_MS     60000u        /* on trial and not found for so long, */
#define FG_UI_FEW_MS     120000u        /*   or found, and nothing on the screen to compare: the turn goes on, the next game (or "Probar ahora") tries again */

struct fg_ui_io {
    const struct fg_layer_io *io;
    int (*wr)(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len);
};
struct fg_ui_now {                      /* from the bridge, every half second */
    uint64_t fg_buf, data_va, ctx_va;   /* our memory in the game, the data page, struct fg_rt_ctx */
    uint32_t may;                       /* 0 nothing, 1 look, 2 use */
    uint32_t ready;                     /* the packets with the two words are in the kit, an entry is open, the copies are in use */
    uint32_t room;                      /* blocks of 256x128 that the vectors take */
    uint32_t trial;                     /* somebody else is waiting for the turn */
};
enum fg_ui_state { FG_UI_OFF = 0, FG_UI_SEARCH, FG_UI_CLOCK, FG_UI_LOOKING, FG_UI_USING, FG_UI_STOPPED };
static const char *const fg_ui_state_name[] = { "off", "looking for the image", "found, checking its memory and the clock", "masks are made, nobody uses them",
                                                "in use", "STOPPED" };
enum fg_ui_why { FG_UI_W_NONE = 0, FG_UI_W_WRONG, FG_UI_W_CLOCK, FG_UI_W_MOVES, FG_UI_W_REFUSED, FG_UI_W_ABSENT, FG_UI_W_FEW, FG_UI_WHYS };
static const char *const fg_ui_why_name[FG_UI_WHYS] = { "", "the picture is not what the image says: another image", "the clock of the GPU does not go as expected",
                                                        "the game uses several images in turn", "the passes refuse it too often",
                                                        "not found in a minute", "too little interface on the screen to compare" };
enum fg_ui_drop { FG_UI_D_OFF = 0, FG_UI_D_MENU, FG_UI_D_REMADE, FG_UI_D_MOVED, FG_UI_D_GONE, FG_UI_D_UNREAD, FG_UI_DROPS };

struct fg_ui {                          /* one per game, all zero at the start */
    struct fg_layer walk;
    uint32_t state, why, said;
    uint32_t word, limit;               /* what stands in the packets; word 0 = nothing of ours */
    uint32_t sum, have_sum, rec_us, made, have_made;
    uint32_t seen[2], stamp, stamp_us;  /* the clock as each table has it; the newest, and when it was news */
    uint32_t stamp_old;                 /* it may have been there for a while when it was seen */
    uint32_t clk_at, clk_us, clk_ok, clk_bad;
    uint64_t base;                      /* the image that "whole" is about */
    uint32_t whole, spot;               /* blocks that could be read, up to all of them; the next one */
    uint32_t good, late, asked, right, bare, refused[3], fills, fills_good, old;
    uint32_t win, win_bad, backs, back_us;
    uint32_t cover_sum, cover_most;     /* points of 2048 that the image covers, of the passes that asked */
    uint32_t loans, drops[FG_UI_DROPS];
    uint32_t last_us, look_ms, use_ms, wait_ms, turn_us;
};

/* ---- the two words ---- */
/* Only where the packets with room for them are: in the others the same places hold something else. */
static inline int fg_ui_put(const struct fg_ui_io *u, uint32_t pid, uint64_t data_va, uint32_t at, uint32_t v) {
    uint32_t p, w[2], ok = 1u;
    for (p = 0u; p < 2u; p++) {
        uint64_t a = data_va + FG_SH_PAGE_OFF + offsetof(struct fg_sh_kit, pre) + p * FG_SH_PRE_WORDS * 4u + (FG_SH_PRE_UI - 4u) * 4u;
        ok &= u->io->rd(pid, a, (uint8_t *)w, 8u) == 0 && w[0] == FG_SH_PRE_UI_HEAD && w[1] == 0x240u &&
              u->wr(pid, a + (4u + at) * 4u, (const uint8_t *)&v, 4u) == 0;
    }
    return ok ? 0 : -1;
}
/* The loan ends now. The next pass that is sent does not read the image. */
static inline void fg_ui_end(struct fg_ui *m, const struct fg_ui_io *u, uint32_t pid, uint64_t data_va, enum fg_ui_drop why) {
    if (m->word & FG_UI_READ) {
        m->drops[why]++;
        if (data_va)
            fg_ui_put(u, pid, data_va, 0u, FG_SH_UI_ONE);       /* should that fail, the time runs out */
    }
    m->word = 0u;
}
/* Nothing of what is known about the image counts any more. */
static inline void fg_ui_forget(struct fg_ui *m) {
    fg_layer_pause(&m->walk);
    m->walk.same = m->walk.missed = m->walk.gone = m->walk.moved = 0u;  /* somewhere else after a menu is no fault */
    m->walk.state = FG_LAYER_SEARCH;
    m->whole = m->spot = 0u;
}
static inline void fg_ui_stop(struct fg_ui *m, enum fg_ui_why why) {
    m->state = FG_UI_STOPPED;
    m->why = why;
}

/* ---- what the passes say ---- */
static inline void fg_ui_hear(struct fg_ui *m, const struct fg_ui_io *u, uint32_t pid, uint64_t sc, uint32_t gap) {
    uint32_t p, i, r[4], bad;
    for (p = 0u; p < 2u; p++) {
        if (u->io->rd(pid, sc + FG_DESC0_OFF + ((uint64_t)p << FG_SH_DESC_SHIFT) + FG_UI_TELL, (uint8_t *)r, sizeof(r)) != 0 || r[3] == m->seen[p])
            continue;
        m->seen[p] = r[3];
        if (!m->stamp_us || (int32_t)(r[3] - m->stamp) > 0 || u->io->now_us() - m->stamp_us > 2000000u) {
            m->stamp = r[3];
            m->stamp_us = u->io->now_us() | 1u;
            m->stamp_old = gap > 100000u;
        }
        if (!(m->word & FG_UI_READ))
            continue;
        bad = r[0] >> 26 & 7u;
        if (r[0] >> 29 & 1u) {
            m->fills++;
            m->fills_good += r[0] >> 24 & 1u;
            continue;
        }
        if (!bad && !(r[0] >> 24 & 1u)) {
            m->late++;                                          /* the time was over, or it was sent before the loan */
            continue;
        }
        m->asked += r[0] >> 12 & 0xfffu;
        m->right += r[1] & 0xfffu;
        for (i = 0u; i < 3u; i++)
            m->refused[i] += bad >> i & 1u;
        m->good += !bad;
        m->old += r[0] >> 25 & 1u;
        m->bare += !(r[0] & 0xfffu);
        m->cover_sum += (r[0] & 0xfffu) >> 3;                   /* of 256: does not run over in a week */
        m->cover_most = (r[0] & 0xfffu) > m->cover_most ? r[0] & 0xfffu : m->cover_most;
        m->win++;
        m->win_bad += bad > 1u;                                 /* a film or a scope over half of the screen is no fault */
    }
}
/* 100 MHz? Then the moment means what it says. Asked every two seconds, always: after rest mode it may not be so. */
static inline void fg_ui_clock(struct fg_ui *m) {
    uint32_t us = m->stamp_us - m->clk_us;
    int64_t want, off;
    if (m->stamp_old)                   /* news, but of when? The daemon was somewhere else: from the beginning */
        m->clk_us = 0u;
    if (!m->stamp_us || m->stamp_old || (m->clk_us && us < 2000000u))
        return;
    if (m->clk_us && us < 20000000u) {
        want = (int64_t)us * 1000 / FG_UI_STEP_NS;
        off = (int64_t)(m->stamp - m->clk_at) - want;
        off = off < 0 ? -off : off;
        if (off * 16 <= want) {
            m->clk_ok++;
            m->clk_bad = 0u;
        } else {
            m->clk_ok = 0u;
            m->clk_bad++;
        }
    }
    m->clk_us = m->stamp_us;
    m->clk_at = m->stamp;
}
/* 0 not known yet, 1 the image and the picture agree, 2 they do not. */
static inline uint32_t fg_ui_agrees(const struct fg_ui *m) {
    if (m->asked >= FG_UI_POINTS && m->right * 4u < m->asked * 3u)      /* until it is sure nobody uses it, and every pass refuses it by itself */
        return m->good + m->refused[1] + m->refused[2] >= FG_UI_JUDGE ? 2u : 0u;
    return m->good >= FG_UI_LOOKS && m->asked >= FG_UI_POINTS && m->right * 20u >= m->asked * 19u && (m->refused[1] + m->refused[2]) * 20u <= m->good;
}

static inline uint32_t fg_ui_known(const struct fg_ui *m, const struct fg_ui_now *n) {
    return n->may >= 2u && !n->trial && m->good >= FG_UI_LOOKS_AGAIN && m->asked >= FG_UI_POINTS && m->right * 50u >= m->asked * 49u &&
           (m->refused[1] + m->refused[2]) * 20u <= m->good;
}

/* ---- one turn, every 12 to 50 ms ---- */
/* Returns the us it took. */
static inline uint32_t fg_ui_turn(struct fg_ui *m, const struct fg_ui_io *u, uint32_t pid, const struct fg_ui_now *n) {
    const struct fg_layer_io *io = u->io;
    const uint32_t t0 = io->now_us(), gap = t0 - m->last_us;
    uint32_t end[FG_COPY_ENDS], ctx[13], sum = 0u, made = 2166136261u, i, k, w, ok, took;
    uint64_t sc = n->fg_buf + FG_SCRATCH_OFF;
    m->last_us = t0;
    if (m->state == FG_UI_STOPPED || !n->may || !n->ready || !n->fg_buf || !n->data_va || n->room > FG_UI_ROOM) {
        fg_ui_end(m, u, pid, n->data_va, FG_UI_D_OFF);
        fg_ui_forget(m);
        m->have_sum = 0u;
        m->state = m->state == FG_UI_STOPPED ? m->state : FG_UI_OFF;
        return io->now_us() - t0;
    }
    m->state = m->state ? m->state : FG_UI_SEARCH;
    /* Does the game go on drawing the world, and into the same images? */
    if (io->rd(pid, sc + FG_COPY_OFF + offsetof(struct fg_copy, end), (uint8_t *)end, sizeof(end)) != 0 ||
        (n->ctx_va && io->rd(pid, n->ctx_va + offsetof(struct fg_rt_ctx, reg_state), (uint8_t *)ctx, sizeof(ctx)) != 0)) {
        fg_ui_end(m, u, pid, n->data_va, FG_UI_D_UNREAD);
        fg_ui_forget(m);
        return io->now_us() - t0;
    }
    for (i = 0u; i < FG_COPY_ENDS; i++)
        sum += end[i];
    if (!m->have_sum || sum != m->sum) {
        m->rec_us = t0;
        m->sum = sum;
        m->have_sum = 1u;
    } else if (t0 - m->rec_us > FG_UI_STILL_US) {
        if (m->walk.same)
            fg_ui_forget(m);
        fg_ui_end(m, u, pid, n->data_va, FG_UI_D_MENU);
    }
    if (n->ctx_va) {
        ctx[0] &= FG_BUFFER_REGISTERED | FG_BUFFER_SDR;
        for (i = 0u; i < 13u; i++)                              /* reg_state, and our and the game's buffers: 0x38 to 0x57 */
            made = i && i < 5u ? made : (made ^ ctx[i]) * 16777619u;
        if (m->have_made && made != m->made) {
            fg_ui_end(m, u, pid, n->data_va, FG_UI_D_REMADE);
            fg_ui_forget(m);
        }
        m->made = made;
        m->have_made = 1u;
    }
    fg_ui_hear(m, u, pid, sc, gap);
    /* A loan never lies further ahead than this, so the clock went back: it begins again at 0 after rest mode, if the GPU lost its power. The passes
     * refuse such a moment by themselves, and it would not be moved on until the clock is there again, hours later. */
    if ((m->word & FG_UI_READ) && (int32_t)(m->limit - m->stamp) > (int32_t)FG_UI_LEASE) {
        fg_ui_end(m, u, pid, n->data_va, FG_UI_D_GONE);
        m->clk_us = m->clk_ok = 0u;             /* and it has to show again that it goes as expected */
    }
    fg_ui_clock(m);
    fg_layer_walk(&m->walk, io, pid, n->fg_buf);
    if (m->walk.base != m->base || (m->base && (m->walk.gone || m->walk.missed >= 3u))) {
        fg_ui_end(m, u, pid, n->data_va, m->walk.base != m->base ? FG_UI_D_MOVED : FG_UI_D_GONE);
        m->whole = m->spot = 0u;
        m->base = m->walk.base;
    }
    if (m->walk.moved >= 4u)
        fg_ui_stop(m, FG_UI_W_MOVES);
    if (n->trial && m->wait_ms >= FG_UI_WAIT_MS)
        fg_ui_stop(m, FG_UI_W_ABSENT);
    if (n->trial && m->look_ms >= FG_UI_FEW_MS && !fg_ui_agrees(m))
        fg_ui_stop(m, FG_UI_W_FEW);
    if (m->clk_bad >= 3u)
        fg_ui_stop(m, FG_UI_W_CLOCK);
    if (fg_ui_agrees(m) == 2u)
        fg_ui_stop(m, FG_UI_W_WRONG);
    if (m->win >= 256u) {
        if (m->win_bad > 64u) {
            m->backs++;
            m->back_us = t0;
        } else if (m->backs && t0 - m->back_us > FG_UI_FORGIVE_US) {    /* a fade, a cut: an evening has more than three of them */
            m->backs--;
            m->back_us = t0 - 30000001u;                                /* in use meanwhile */
        }
        m->win = m->win_bad = 0u;
        if (m->backs >= 3u)
            fg_ui_stop(m, FG_UI_W_REFUSED);
    }
    if (m->state == FG_UI_STOPPED) {
        fg_ui_end(m, u, pid, n->data_va, FG_UI_D_OFF);
        return io->now_us() - t0;
    }
    ok = m->base && !(m->base >> 40) && m->walk.same >= 2u && !m->walk.gone && m->walk.missed < 3u && t0 - m->rec_us <= FG_UI_STILL_US;
    w = FG_SH_UI_ONE;
    if (ok && (m->whole < FG_UI_SPOTS || (int32_t)(m->stamp + FG_UI_LEASE - m->limit) >= (int32_t)FG_UI_AGAIN || !(m->word & FG_UI_READ))) {
        /* All of it once, then the corners and a few more each time. */
        for (i = 0u; i < (m->whole < FG_UI_SPOTS ? 12u : 6u); i++) {
            uint32_t v, s = m->whole < FG_UI_SPOTS || i > 2u ? m->spot++ % FG_UI_SPOTS : i ? FG_UI_SPOTS - i : 0u;
            uint64_t a = m->base + (s < 510u ? (uint64_t)s << 16 : s == 510u ? FG_LAYER_META - 4ull : FG_LAYER_META + FG_LAYER_META_LEN - 4ull);
            if (fg_layer_raw(&m->walk, a, &v, 4u) != 0 && fg_layer_raw(&m->walk, a ^ 256ull, &v, 4u) != 0) {   /* one word may look like no answer */
                fg_ui_end(m, u, pid, n->data_va, FG_UI_D_UNREAD);
                fg_ui_forget(m);
                ok = 0u;
                break;
            }
            m->whole += m->whole < FG_UI_SPOTS;
        }
    }
    ok = ok && m->whole >= FG_UI_SPOTS && m->clk_ok >= 2u && m->stamp_us && io->now_us() - m->stamp_us <= FG_UI_FRESH_US;
    if (ok) {
        w |= (uint32_t)(m->base >> 16) | FG_UI_READ;
        if (n->may >= 2u && (fg_ui_agrees(m) == 1u || fg_ui_known(m, n)) && (!m->backs || t0 - m->back_us > 30000000u))
            w |= FG_UI_USE;
    } else if (m->word & FG_UI_READ) {
        w = m->word;                    /* nothing against it, and nothing new: the time runs on */
    }
    if (w & FG_UI_READ) {
        k = m->stamp + FG_UI_LEASE;     /* the moment first, then the address */
        if (ok && (!(m->word & FG_UI_READ) || (int32_t)(k - m->limit) >= (int32_t)FG_UI_AGAIN)) {
            if (fg_ui_put(u, pid, n->data_va, 1u, k) == 0)
                m->limit = k;
            else
                m->word = w = 0u;       /* the packets are others now: from the beginning when they are back */
        }
        m->loans += w && !(m->word & FG_UI_READ);
    }
    if (w != m->word)
        m->word = fg_ui_put(u, pid, n->data_va, 0u, w) == 0 ? w : 0u;
    m->state = m->word & FG_UI_USE ? FG_UI_USING : m->word & FG_UI_READ ? FG_UI_LOOKING : m->base ? FG_UI_CLOCK : FG_UI_SEARCH;
    if (gap < 500000u && (ok || (!(m->word & FG_UI_READ) && t0 - m->rec_us < FG_UI_STILL_US))) {
        *(!ok ? &m->wait_ms : m->word & FG_UI_USE ? &m->use_ms : &m->look_ms) += gap / 1000u;
        m->wait_ms = ok ? 0u : m->wait_ms;
        m->last_us -= gap % 1000u;      /* nothing gets lost */
    }
    took = io->now_us() - t0;
    m->turn_us = took > m->turn_us ? took : m->turn_us;
    return took;
}

/* ---- for the log and the page ---- */
static inline int fg_ui_text(const struct fg_ui *m, char *buf, size_t cap) {
    return snprintf(buf, cap, "fg_ui: %s%s%s | image at 0x%llx, named %u times, moved %u | passes: %u good, refused %u covered %u colours %u lost, %u too late, %u without "
                    "interface, it covers %u %% of the screen, at most %u | %u of %u points agree | fills %u of %u with a mask | loans %u, ended: off %u menu %u remade %u moved %u gone %u unread %u | "
                    "clock ok %u bad %u | longest turn %u us", fg_ui_state_name[m->state], m->why ? ": " : "", fg_ui_why_name[m->why], (unsigned long long)m->base,
                    m->walk.same, m->walk.moved, m->good, m->refused[0], m->refused[1], m->refused[2], m->late, m->bare,
                    (uint32_t)((uint64_t)m->cover_sum * 100u / 256u / (m->good + m->refused[0] + m->refused[1] + m->refused[2] ? m->good + m->refused[0] + m->refused[1] + m->refused[2] : 1u)),
                    m->cover_most * 100u / 2048u, m->right, m->asked, m->fills_good, m->fills, m->loans, m->drops[0], m->drops[1], m->drops[2], m->drops[3], m->drops[4], m->drops[5], m->clk_ok, m->clk_bad, m->turn_us);
}
static inline int fg_ui_json(const struct fg_ui *m, uint32_t ok, uint32_t trial, uint32_t fell, char *buf, size_t cap) {
    return snprintf(buf, cap, "{\"state\":%u,\"what\":\"%s\",\"why\":%u,\"at\":\"0x%llx\",\"proven\":%u,\"trial\":%u,\"fell\":%u,\"good\":%u,\"refused\":[%u,%u,%u],"
                    "\"late\":%u,\"asked\":%u,\"right\":%u,\"fills\":[%u,%u],\"loans\":%u,\"ended\":[%u,%u,%u,%u,%u,%u],\"seconds\":[%u,%u]}", m->state,
                    fg_ui_state_name[m->state], m->why, (unsigned long long)m->base, ok, trial, fell, m->good, m->refused[0], m->refused[1], m->refused[2], m->late,
                    m->asked, m->right, m->fills_good, m->fills, m->loans, m->drops[0], m->drops[1], m->drops[2], m->drops[3], m->drops[4], m->drops[5],
                    m->look_ms / 1000u, m->use_ms / 1000u);
}
#endif
