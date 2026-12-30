/* fg_guard.h -- everything that was proven works from the start; this is what switches it off when a game ends by itself.
 *
 * The runtime for 60 Hz and the three shaders of this version were proven on the console on 28-12-2026, one after the other: the copies of motion vectors and depth
 * (the four steps of fg_copy=, also between the passes of the upscaler: Focus), the new image, the masks of the game's interface, the queue 2f and the short line of
 * fg_keep.h. That proof is about this very code, so its numbers are written down here (FG_BEST_*), tests/test_ids.c compares them with what was built, and any
 * other code, any other kind of copy, a PS5 Pro or a 120 Hz screen gets none of it: there the generated images are the older ones.
 *
 * A hang of the GPU gives no warning and often takes the console with it. So before any of it goes into a game one line is on the disk, fg_run_mark=: "in use, in the
 * game with this number". It goes when the user closes the game. Still there when ViceTuner starts and that game is gone, or a game that ended out of the middle of play,
 * while loading, or in a menu and then silence (he may have closed it from the home screen): that end was not his. Once, it is only said: consoles are switched off with
 * the game open, and games fall by themselves. The second one in a row switches all of it off, the TV and the page say so, and it stays off until the user switches it
 * on again (fg_copy=, fg_image= or fg_now=1). A game that he closes, or twenty good minutes in one, begin the count anew.
 *
 * What is newer than all this has a mark of its own (the size of the picture, the settings at the start, the view, the saved graphics). A game that ends badly with one
 * of those that was not there when it began is that one's doing: its own rule switches it off, and what is proven stays and counts nothing.
 *
 * No access to the game and none to the disk: all of it runs in the tests. */
#ifndef FG_GUARD_H
#define FG_GUARD_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vt_config.h"
#include "fg_copy_host.h"

#define FG_BEST_CODE   0xbfa6a05au      /* the runtime for 60 Hz, the copy, the first shader (xom_fg_build_id() ^ FG_ONLY60_ID) */
#define FG_BEST_INTER  0xf0bfc7e7u
#define FG_BEST_PRE    0xbb16e7c8u
#define FG_BEST_FILL   0xadfc79b9u
#define FG_ONLY60_ID   0x3c3c3c3cu
#define FG_BEST_QUEUE  0x2fu            /* the queue of the GPU for our passes, instead of 48 */
#define FG_BEST_COPY   0x061f98e0u      /* the place of a function of the game in his copy, 01.003.001 (vt_render.h, VR_FN) */

#define FG_END_MENU_MS     1500u        /* so long in a menu before the end: the user closed the game. All 27 closes in the recordings had 3 to 6 s of it, */
#define FG_END_STILL_MS    3000u        /*   and their last frame 0.1 to 1.6 s before the end */
#define FG_ODD_MOST        2u
#define FG_CALM_MS         1200000u    /* of good play: the bad end of the game before was not the first of two */
#define FG_QUEUE_DEAD_MOST 2u           /* so often it did not answer: not any more by itself */

/* The things with a mark of their own, in fg_old= */
#define FG_NEW_RENDER 1u
#define FG_NEW_START  2u
#define FG_NEW_VIEW   4u
#define FG_NEW_GFX    8u
#define FG_NEW_TINT   16u               /* the picture's own pass: its mark is a file of its own with the number of its game (fg_tint_host.h) */
#define FG_NEW_FPS    32u               /* more than 30 real frames (fps_gate) */
#define FG_NEW_LAG    64u               /* a new rule of the lag (lag_mark: fg_steady.h, and the two beside it) */
/* Why something is said now: how the last game ended. */
enum { FG_WHY_NO = 0, FG_WHY_GAME, FG_WHY_CONSOLE, FG_WHY_ODD };
enum fg_end { FG_END_CLOSED = 0, FG_END_ODD, FG_END_FELL };

struct fg_guard {                       /* one per game session */
    uint32_t touched;                   /* frame generation was put into this game */
    uint32_t heap;                      /* the game got a smaller heap for the copies */
    uint32_t stopped;                   /* the copies stopped themselves: nothing more of them in this game, the next one tries again */
    uint32_t held;                      /* the mark could not be written: nothing of it in this game */
    uint32_t play_ms, moving_ms;        /* good play with the copies in use */
    uint32_t menu_ms;                   /* the game has been drawing, but not the world, for so long */
    uint32_t still_ms;                  /* no frame of any kind for so long */
    uint64_t frames;                    /* its counter of frames, menus included */
};

static inline uint32_t fg_best_code(uint32_t code, const uint32_t id[4]) {
    return code == FG_BEST_CODE && id[1] == FG_BEST_INTER && id[2] == FG_BEST_PRE && id[3] == FG_BEST_FILL;
}
/* What may act in the game: 4 = the copies in use, 0 = nothing of it. */
static inline uint32_t fg_guard_step(const struct vt_config *c) { return c->fg_best ? c->fg_copy : 0u; }
static inline uint32_t fg_guard_shaders(const struct vt_config *c) { return fg_guard_step(c) == 4u ? c->fg_shaders : 0u; }

static inline void fg_best_on(struct vt_config *c) {
    c->fg_copy = 4u;
    c->fg_image = c->fg_ui = c->fg_queue = c->fg_tune = 1u;
    c->fg_fell = c->fg_odd = c->fg_queue_dead = 0u;
}
static inline uint32_t fg_new_marks(const struct vt_config *c) {
    return (c->render_mark ? FG_NEW_RENDER : 0u) | (c->gfx_start_mark ? FG_NEW_START : 0u) | (c->view_mark ? FG_NEW_VIEW : 0u) | (c->low_auto == 1u ? FG_NEW_GFX : 0u);
}

/* world: the game drew the world since the last look; frames: its counter of all frames. */
static inline void fg_end_see(struct fg_guard *g, uint32_t ms, int world, uint64_t frames) {
    if (world)
        g->menu_ms = 0u;
    else if (frames != g->frames && g->frames)
        g->menu_ms += ms < 1000u ? ms : 1000u;
    g->still_ms = frames != g->frames ? 0u : g->still_ms + ms;
    g->frames = frames;
}
/* The game is gone; gap: since the last look at it. Was it closed from a menu? */
static inline uint32_t fg_end_closed(const struct fg_guard *g, uint32_t gap) {
    return g->menu_ms >= FG_END_MENU_MS && gap <= FG_END_STILL_MS && g->still_ms + gap <= FG_END_STILL_MS;
}
static inline enum fg_end fg_end_how(const struct fg_guard *g, uint32_t gap) {
    if (!g->touched)
        return g->heap ? FG_END_ODD : FG_END_CLOSED;    /* it closed while it was loading, and all there was of it was a smaller heap */
    if (g->menu_ms < FG_END_MENU_MS)
        return FG_END_FELL;
    return fg_end_closed(g, gap) ? FG_END_CLOSED : FG_END_ODD;
}
/* The game is over, and the line is still there. more: FG_NEW_* that is not in the settings. Returns who of the newer things is to blame, 0 = none:
 * then this end counts. */
static inline uint32_t fg_guard_end(struct vt_config *c, enum fg_end how, uint32_t more) {
    const uint32_t mine = how == FG_END_CLOSED ? 0u : (fg_new_marks(c) & ~c->fg_old) | more;
    c->fg_run = c->fg_old = 0u;
    if (how == FG_END_CLOSED)
        c->fg_odd = 0u;
    else if (!mine && ++c->fg_odd >= FG_ODD_MOST) {
        c->fg_copy = c->fg_image = c->fg_odd = 0u;
        c->fg_fell = 1u;
    }
    return mine;
}

/* Is the copy doing its work right now, and is something wrong? Menus and loading screens are neither. */
static inline int fg_guard_good(uint32_t state) { return state == FG_COPY_S_USING; }
static inline int fg_guard_trouble(uint32_t state) {
    return state == FG_COPY_S_ODD || state == FG_COPY_S_SILENT || state == FG_COPY_S_UNFOUND || state == FG_COPY_S_BLANK ||
           state == FG_COPY_S_NO_CB || state >= FG_COPY_S_BAD_NOP;
}
/* ms more were played in this state. 1 = the copies stopped for the rest of this game: what the game does is not what they need. Other trouble passes by itself
 * (fg_copy_judge). */
static inline uint32_t fg_guard_play(struct fg_guard *g, uint32_t step, uint32_t ms, const struct fg_copy_host *m, uint32_t moving) {
    if (fg_guard_trouble(m->state)) {
        if (!step || g->stopped || (m->state != FG_COPY_S_NO_CB && m->state < FG_COPY_S_BAD_NOP))
            return 0u;
        g->stopped = 1u;
        return 1u;
    }
    if (step && fg_guard_good(m->state) && !m->idle) {
        g->play_ms += ms;
        g->moving_ms += moving ? ms : 0u;
    }
    return 0u;
}

/* ---- the words, in English ---- */
#define FPS_FELL_SAY "The last session above 30 real FPS did not end cleanly, so it reverted to 30 to 60."
#define LAG_FELL_SAY "The new input lag tuning was turned off after testing. Everything else stays on."
#define FG_FELL_SAY  "Two sessions in a row did not end cleanly, so basic mode is active."
static inline const char *fg_end_text(uint32_t why) {
    return why == FG_WHY_GAME ? "The last session crashed." : why == FG_WHY_CONSOLE ? "The last session crashed, or the console was turned off with the game open." :
           why == FG_WHY_ODD ? "The last session did not close cleanly." : "";
}
/* mine: one of FG_NEW_* */
static inline const char *fg_new_text(uint32_t mine) {
    return mine & FG_NEW_FPS ? "Frame rate reverted to 30 to 60. Everything else stays on." : mine & FG_NEW_LAG ? LAG_FELL_SAY : mine & FG_NEW_TINT ? "Dark bands and color adjustments were turned off after testing. Everything else stays on." : mine & FG_NEW_VIEW ? "Field of view was turned off after testing. Everything else stays on." : mine & FG_NEW_START ? "Boot graphics tweaks were turned off after testing. Everything else stays on." :
           mine & FG_NEW_GFX ? "Saved graphics no longer apply automatically. Everything else stays on." : "Internal resolution reverted to Original. Everything else stays on.";
}
enum { FG_AT_RUNNING = 0, FG_AT_CLOSED, FG_AT_LOADING, FG_AT_OFF, FG_AT_OLD };
/* One sentence for the page about the copies. where: FG_AT_*. */
static inline void fg_copy_say(const struct vt_config *c, const struct fg_guard *g, const struct fg_copy_host *m, int where, uint32_t can, char *say, size_t cap) {
    const char *t;
    if (c->fg_fell) {
        snprintf(say, cap, "%s You can re-enable enhanced image quality.", FG_FELL_SAY);
        return;
    }
    if (where == FG_AT_OLD)          t = "The game is still running the previous version of ViceLua Tuner: close and reopen it.";
    else if (!c->fg_copy)            t = "Off: the game is using basic mode.";
    else if (where == FG_AT_CLOSED)  t = "On. Starts automatically as soon as you open the game.";
    else if (where == FG_AT_OFF)     t = "Standby: only active while frame generation is enabled.";
    else if (where == FG_AT_LOADING) t = "Starts automatically once the game finishes loading.";
    else if (g->held)                t = "Could not save to the console, so this session is running in basic mode.";
    else if (!can)                   t = "Only basic mode is supported on this console or display.";
    else if (g->stopped)             t = "Paused automatically in this session and fell back to basic mode; will retry next launch.";
    else switch (m->state) {
    case FG_COPY_S_USING:   t = "Active."; break;
    case FG_COPY_S_IDLE:    t = "The game is in a menu, map, or loading screen; resumes automatically in-game."; break;
    case FG_COPY_S_NO_MEM:  t = "Out of memory: close and reopen the game. Running in basic mode meanwhile."; break;
    case FG_COPY_S_NO_FIT:  t = "Not supported at this resolution; running in basic mode."; break;
    case FG_COPY_S_NO_SLOTS: t = "Resolution changed too many times: close and reopen the game."; break;
    case FG_COPY_S_NONE:    t = "Unavailable in this session: close and reopen the game."; break;
    case FG_COPY_S_OTHER:   t = "The game is currently rendering in another mode; resumes automatically afterwards."; break;
    default:                t = fg_guard_trouble(m->state) ? "Paused: game data is momentarily unavailable. Resumes automatically." : "Starting up; takes a few seconds."; break;
    }
    snprintf(say, cap, "%s", t);
}
#endif
