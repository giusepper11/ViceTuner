/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "frame_generation.h"
#include "frame_capture.h"
#include <string.h>

/* VT_TITLE_HOST or HOST_TEST selects the host build: no PS5 platform headers. */
#if !defined(VT_TITLE_HOST) && !defined(HOST_TEST)
#include "direct_ps5.h"
#include <ps5platform/videoout.h>

void vt_title_backend_default(struct vt_title_backend *b)
{
    *b = (struct vt_title_backend){
        .open_file = vt_video_open_file, .frame = vt_video_frame, .close = vt_video_close
    };
}
#endif

int vt_title_video_acquire(struct vt_fgt_output *o, struct vt_final_color *r,
                           const struct vt_title_output *t)
{
    if (!o || !r || !t || o->owned || o->reset || o->renderer.session ||
        !t->session || t->handle < 0 || !t->idle || t->hz != 60 || t->hdr ||
        !t->wait_resolve || !t->ensure_agc || t->ensure_agc(t->user) != 1) return 0;
    vt_final_color_reset(r, t->session);
    r->producer = t->user;
    r->wait_resolve = t->wait_resolve;
    if (!vt_final_color_discover(r, t->real, t->count, t->mid, &o->renderer)) return 0;
    o->handle = t->handle;
    o->idle = 1;
    return 1;
}

/* Reasons are fixed ASCII literals without JSON delimiters. */
static void transition(struct vt_fgt_output *o, enum vt_fgt_state state,
                       unsigned session_state, const char *reason)
{
    o->state = state;
    o->status.effective = o->owned;
    o->status.session_state = session_state;
    size_t n = strlen(reason);
    if (n >= sizeof o->status.fallback) n = sizeof o->status.fallback - 1;
    memcpy(o->status.fallback, reason, n);
    o->status.fallback[n] = 0;
}

static void draining(struct vt_fgt_output *o)
{
    o->pending_close = o->owned;
    transition(o, VT_FGT_DRAINING, VT_FG_SESSION_DRAINING, "Waiting for presenter");
}

static void release_slot(struct vt_final_color *r, const struct vt_color_slot *s)
{
    if (s) vt_final_color_retire(r, s->lease->index, s->sequence);
}

/* Native close retires accepted slots synchronously. A staged cut has
 * not reached the backend yet and must survive an immediate reopen. */
static int close_video(struct vt_fgt *fg, struct vt_fgt_output *o, int keep_cut)
{
    draining(o);
    if (!fg->backend.close(&o->video)) return 0;
    struct vt_final_color *r = o->renderer.user;
    release_slot(r, r->held);
    if (!keep_cut) release_slot(r, r->pending);
    o->owned = o->pending_close = 0;
    return 1;
}

static void open_video(struct vt_fgt *fg, struct vt_fgt_output *o)
{
    memset(&o->video, 0, sizeof o->video);
    if (!o->status.available ||
        fg->backend.open_file(&o->video, o->handle, &o->renderer, VT_VIDEO_FLOW,
                              fg->pack_path, fg->sha256) != 1) {
        o->failed = 1;
        o->status.available = 0;
        transition(o, VT_FGT_DIRECT, VT_FG_SESSION_DIRECT, "LSFG open failed");
        return;
    }
    o->owned = 1;
    o->video.on_pair = vt_cap_copy_samples;
    if (o->video.presenter.stream.stats.state == VT_LSFG_READY)
        transition(o, VT_FGT_LSFG, VT_FG_SESSION_STARTING, "");
    else {
        o->status.available = 0;
        transition(o, VT_FGT_DIRECT, VT_FG_SESSION_DIRECT, "Graph unavailable");
    }
}

void vt_fgt_reset_output(struct vt_fgt *fg, struct vt_fgt_output *o)
{
    (void)fg;
    o->reset = 1;
    draining(o);
}

static void select_engine(struct vt_fgt *fg, struct vt_fgt_output *o)
{
    int want = o->enabled && o->requested && o->renderer.session;
    if (o->owned) {
        if (want && !o->pending_close && !o->reset) return;
        if (!close_video(fg, o, 0)) return;
    }
    /* Wait only on a handoff. Ordinary title flips may remain in flight
     * while disabled or after a failed open. */
    int switching = want ? !o->failed :
        (o->enabled ? o->state != VT_FGT_BUILTIN : o->state == VT_FGT_BUILTIN);
    if (!o->idle && (o->reset || o->state == VT_FGT_DRAINING ||
                     (o->renderer.session && switching))) {
        draining(o);
        return;
    }
    if (o->reset) {
        o->renderer = (struct vt_renderer){0};
        o->reset = 0;
    }
    if (o->status.session != o->renderer.session) {
        o->status = (struct vt_fg_renderer_status){.session = o->renderer.session};
        o->failed = 0;
    }
    if (!o->renderer.session) {
        transition(o, VT_FGT_OFF, VT_FG_SESSION_OFF, "");
        return;
    }
    if (!want) o->failed = 0;
    if (o->failed) return;
    o->status.available = o->handle >= 0 && fg->sha256 && fg->backend.open_file &&
                          fg->backend.frame && fg->backend.close;
    if (want) open_video(fg, o);
    else transition(o, o->enabled ? VT_FGT_BUILTIN : VT_FGT_OFF, VT_FG_SESSION_OFF, "");
}

void vt_fgt_tick(struct vt_fgt *fg, struct vt_fgt_output *o)
{
    select_engine(fg, o);
    fg->sink.publish(fg->sink.user, &o->status);
}

enum vt_agc_result vt_fgt_submit(struct vt_fgt *fg, struct vt_fgt_output *o,
                                 int index, uint64_t seq, int cut,
                                 uint64_t now_us, uint64_t deadline_us)
{
    /* The native frame callback samples its own monotonic clock. */

    struct vt_final_color *r = o->renderer.user;
    if (o->state == VT_FGT_DRAINING) return VT_AGC_BLOCKED;
    if (!r || !r->pending || !vt_final_color_ready(r, index, seq, 0) ||
        r->pending->sequence != seq) return VT_AGC_INVALID;
    o->builtin_calls = o->lsfg_calls = 0;
    if (cut && o->owned) {
        if (!close_video(fg, o, 1)) return VT_AGC_BLOCKED;
        o->status.available = 1;
        open_video(fg, o);
    }
    if (!o->owned) {
        if (o->state == VT_FGT_BUILTIN && fg->builtin) {
            ++o->builtin_calls;
            fg->builtin(fg->backend.user, o->saved_mode, index, seq, cut);
        }
        release_slot(r, r->pending);
        return VT_AGC_INVALID;
    }
    const struct vt_lsfg_stats *stats = &o->video.presenter.stream.stats;
    uint32_t before = stats->late_before_gpu, after = stats->late_after_gpu;
    r->source_us = now_us;
    ++o->lsfg_calls;
    enum vt_agc_result result = fg->backend.frame(&o->video, index, seq, cut, deadline_us);
    switch (result) {
    case VT_AGC_INVALID:
        release_slot(r, r->pending);
        break;
    case VT_AGC_BLOCKED:
        draining(o);
        break;
    case VT_AGC_DIRECT:
        ++o->status.direct;
        transition(o, VT_FGT_DIRECT, VT_FG_SESSION_DIRECT,
                   !o->status.available ? "Graph unavailable" :
                   stats->late_before_gpu != before ? "Late before GPU" :
                   stats->late_after_gpu != after ? "Late after GPU" :
                   stats->state == VT_LSFG_UNSUPPORTED ? "Unsupported surface" :
                   stats->state == VT_LSFG_SEEDED ? "History reset" : "Midpoint skipped");
        vt_final_color_replace(r);
        break;
    case VT_AGC_SEED:
    case VT_AGC_X2: {
        /* Counters span the output session. A new history still needs its own pair. */
        int confirmed = result == VT_AGC_X2;
        if (confirmed) ++o->status.pairs;
        o->status.available = 1;
        transition(o, VT_FGT_LSFG, confirmed ? VT_FG_SESSION_ACTIVE : VT_FG_SESSION_STARTING, "");
        vt_final_color_replace(r);
        break;
    }
    }
    return result;
}

/* No presentation, counters or lease mutations here. Literal initializers
 * keep reasons bounded and clear all unrelated decision flags each step. */
enum vt_fgt_owner vt_fgt_owner_step(enum vt_fgt_owner state,
                                    struct vt_fgt_owner_event e,
                                    uint32_t engine_req,
                                    struct vt_fgt_owner_decision *out)
{
#define DECIDE(next, why, ...) do { \
    *out = (struct vt_fgt_owner_decision){.reason = why, __VA_ARGS__}; \
    return next; \
} while (0)
    if (!out) return VT_FOW_BLOCKED;
    if ((unsigned)state > VT_FOW_BLOCKED || (unsigned)e.kind > VT_FOE_STALL)
        DECIDE(VT_FOW_BLOCKED, "Unknown ownership event", .block = 1, .drain = 1);
    if (e.kind == VT_FOE_STALL)
        DECIDE(VT_FOW_BLOCKED, "Presenter stalled", .block = 1, .drain = 1);

    if (e.kind == VT_FOE_DETACH || e.kind == VT_FOE_ENGINE_OFF) {
        if (e.idle)
            DECIDE(VT_FOW_IDLE, "Title owns presentation", .keep_game = 1, .release = 1);
        if (state == VT_FOW_IDLE || state == VT_FOW_GAME)
            DECIDE(state, "Leave title leases intact", .keep_game = 1);
        if (state != VT_FOW_BLOCKED)
            DECIDE(VT_FOW_DRAIN, "Wait for outstanding leases", .drain = 1);
    }
    if (state == VT_FOW_BLOCKED)
        DECIDE(state, "Ownership unresolved", .block = 1, .drain = 1);
    if (state == VT_FOW_DRAIN)
        DECIDE(state, "Drain before handoff", .drain = 1);

    switch (e.kind) {
    case VT_FOE_REG_PAIR:
        if (state != VT_FOW_IDLE && state != VT_FOW_GAME) break;
        if (engine_req != 1)
            DECIDE(VT_FOW_GAME, "Game pair", .keep_game = 1);
        if (!e.idle)
            DECIDE(VT_FOW_GAME, "Wait for idle handle", .keep_game = 1);
        DECIDE(VT_FOW_ADMIT, "Admit at pair boundary", .admit = 1);
    case VT_FOE_ENGINE_ON:
        if (state == VT_FOW_GAME && engine_req == 1 && e.idle)
            DECIDE(VT_FOW_ADMIT, "Game handle idle", .admit = 1);
        if (state == VT_FOW_IDLE || state == VT_FOW_GAME)
            DECIDE(state, "Wait for next idle pair", .keep_game = 1);
        DECIDE(state, "Route already selected", .withhold = state == VT_FOW_LSFG);
    case VT_FOE_PRODUCE_DONE:
        if (state == VT_FOW_GAME)
            DECIDE(state, "Game producer", .keep_game = 1);
        if (state != VT_FOW_ADMIT) break;
        switch (e.result) {
        case VT_FOR_OPEN_FAILED:
        case VT_FOR_REFUSED:
            DECIDE(VT_FOW_GAME, "No transfer to adapter", .keep_game = 1);
        case VT_FOR_DIRECT:
        case VT_FOR_SEED:
            DECIDE(VT_FOW_LSFG, "Adapter presents B once",
                   .withhold = 1, .present_real_once = 1);
        case VT_FOR_X2:
            DECIDE(VT_FOW_LSFG, "Await M and B", .withhold = 1);
        default:
            DECIDE(VT_FOW_BLOCKED, "Transfer ambiguous", .block = 1, .drain = 1);
        }
    case VT_FOE_SHOW:
        if (state == VT_FOW_GAME)
            DECIDE(e.idle ? VT_FOW_IDLE : VT_FOW_GAME, "Game pair shown", .keep_game = 1);
        if (state != VT_FOW_LSFG) break;
        if (e.result == VT_FOR_X2 && e.m_confirmed && e.b_confirmed)
            DECIDE(VT_FOW_IDLE, "X2 confirmed, retain B", .release = 1);
        if (e.result == VT_FOR_X2 && e.m_confirmed)
            DECIDE(state, "M confirmed, await B", .withhold = 1);
        if ((e.result == VT_FOR_DIRECT || e.result == VT_FOR_SEED) && e.b_confirmed)
            DECIDE(VT_FOW_IDLE, "Real confirmed", .release = 1);
        break;
    default:
        break;
    }
    DECIDE(VT_FOW_BLOCKED, "Unexpected pair transition", .block = 1, .drain = 1);
#undef DECIDE
}
