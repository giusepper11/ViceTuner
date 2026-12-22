/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "present_routing.h"
#include "frame_capture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Single serialized fixture. Reject calls on a second or draining video. */
static struct vt_fgt_output out;
static struct vt_final_color colors;
static struct vt_route route;
static struct vt_video *owner;
static struct vt_fg_renderer_status snapshots[64];
static unsigned ticks, calls, delays, builtins;
static int fail, unavailable;
static char log_calls[128];
static enum vt_agc_result scripted;

static void record(char c)
{
    assert(calls + 1 < sizeof log_calls);
    log_calls[calls++] = c;
}

static int digest(const void *p, size_t n, uint8_t hash[32])
{
    (void)p;
    (void)n;
    memset(hash, 0, 32);
    return 1;
}

static int open_file(struct vt_video *v, int handle, const struct vt_renderer *r,
                     uint32_t flow, const char *path, vt_title_sha256 sha)
{
    assert(!owner && !out.pending_close && !v->presenter.renderer.real);
    assert(out.idle && handle == 4 && r->session == colors.session);
    assert(flow == 33 && !path && sha == digest);
    record('O');
    if (fail) return 0;
    owner = v;
    v->presenter.renderer = *r;
    v->presenter.stream.stats.state = unavailable ? VT_LSFG_BAD_PACK : VT_LSFG_READY;
    return 1;
}

static enum vt_agc_result frame(struct vt_video *v, int index, uint64_t seq,
                                int cut, uint64_t deadline)
{
    assert(v == owner && !out.pending_close && !out.builtin_calls && out.lsfg_calls == 1);
    struct vt_renderer *r = &v->presenter.renderer;
    assert(r->ready(r->user, index, seq, 1) && deadline == 123);
    assert(colors.pending->cut == cut);
    const struct vt_color_slot *a = vt_final_color_held(&colors);
    if (scripted == VT_AGC_DIRECT) ++v->presenter.stream.stats.late_after_gpu;
    if (scripted == VT_AGC_SEED) assert(!a);
    if (scripted == VT_AGC_X2) assert(a && a->sequence + 1 == seq);
    if (a && scripted >= VT_AGC_DIRECT) r->retire(r->user, a->lease->index, a->sequence);
    record('F');
    return scripted;
}

static int close_video(struct vt_video *v)
{
    assert(owner == v && out.pending_close);
    record('C');
    if (delays) {
        --delays;
        return 0;
    }
    owner = NULL;
    return 1;
}

static void builtin(void *user, int mode, int index, uint64_t seq, int cut)
{
    assert(!owner && user == &colors && mode == 3 && !cut);
    assert(out.builtin_calls == 1 && !out.lsfg_calls);
    assert(vt_final_color_ready(user, index, seq, 0));
    ++builtins;
}

static void publish(void *user, const struct vt_fg_renderer_status *s)
{
    assert(user == snapshots && ticks < 64);
    assert(memchr(s->fallback, 0, sizeof s->fallback));
    assert(!strpbrk(s->fallback, "\"\\\n\r\t"));
    snapshots[ticks++] = *s;
}

static struct vt_fgt fg = {
    .backend = {&colors, open_file, frame, close_video},
    .sink = {snapshots, publish}, .sha256 = digest, .builtin = builtin
};

static int ready = 1;
static int wait_resolve(void *user, int index, uint64_t seq, unsigned timeout)
{
    (void)user;
    assert(index >= 0 && seq && timeout == FG_SCHED_STALL_US);
    return ready;
}

static int init(void *user) { return user == &colors; }

static void acquire(void)
{
    struct vt_surface real[2] = {{.index = 0}, {.index = 1}};
    struct vt_title_output t = {.user = &colors, .ensure_agc = init, .handle = 4,
        .wait_resolve = wait_resolve, .session = 8, .real = real, .count = 2,
        .mid.index = 2, .hz = 60};
    struct vt_fgt_output o = {0};
    assert(!vt_title_video_acquire(&o, &colors, &t));
    t.idle = 1;
    t.hdr = 1;
    assert(!vt_title_video_acquire(&o, &colors, &t));
    t.hdr = 0;
    real[1].index = 0;
    assert(!vt_title_video_acquire(&o, &colors, &t) && !colors.count);
    real[1].index = 1;
    assert(vt_title_video_acquire(&o, &colors, &t));
    assert(!vt_title_video_acquire(&o, &colors, &t));
    ready = 0;
    assert(!vt_final_color_accept(&colors, 0, 1, 0));
    assert(!colors.pending && !colors.seen && colors.slot[0].writable);
    ready = 1;
}

static void configure(uint64_t session)
{
    struct ng_image image = {0};
    vt_final_color_reset(&colors, session);
    colors.wait_resolve = wait_resolve;
    for (int i = 0; i < 3; ++i) assert(vt_final_color_register(&colors, i, &image));
    assert(!vt_final_color_register(&colors, 0, &image));
    assert(vt_final_color_unregister(&colors, 1));
    assert(vt_final_color_register(&colors, 1, &image));
    assert(vt_final_color_bind(&colors, (struct vt_surface){.index = 3}, &out.renderer));
    assert(!vt_final_color_unregister(&colors, 0));
}

static void tick(enum vt_fgt_state state, unsigned session_state, unsigned effective)
{
    unsigned n = ticks;
    vt_fgt_tick(&fg, &out);
    assert(ticks == n + 1 && out.state == state && out.saved_mode == 3);
    assert(snapshots[n].session_state == session_state && snapshots[n].effective == effective);
}

static void send_frame(uint64_t seq, int cut, enum vt_agc_result result, int suppressed)
{
    scripted = result;
    vt_route_present(&route, &fg, &colors, &out, seq % 2, seq, cut, 100, 123);
    assert(vt_route_suppressed(&route, &out, seq) == suppressed);
}

static void leases(void)
{
    configure(1);
    assert(!vt_final_color_accept(&colors, 7, 1, 0));
    assert(vt_final_color_accept(&colors, 0, 1, 0));
    vt_final_color_replace(&colors);
    const struct vt_color_slot *a = vt_final_color_held(&colors);
    assert(a && !a->writable && !vt_final_color_accept(&colors, 0, 2, 0));
    assert(vt_final_color_accept(&colors, 1, 2, 0));
    assert(a->lease != colors.pending->lease && !a->writable);
    vt_final_color_replace(&colors);
    assert(a->writable && colors.held->sequence == 2);
    vt_final_color_retire(&colors, 0, 1);
    assert(!vt_final_color_accept(&colors, 0, 1, 0));
    assert(vt_final_color_accept(&colors, 0, 3, 0));
    vt_final_color_retire(&colors, 0, 1);
    assert(!a->writable && !vt_final_color_ready(&colors, 0, 1, 0));
    vt_final_color_retire(&colors, 0, 3);
    vt_final_color_retire(&colors, 1, 2);
}

static void lifecycle(void)
{
    configure(2);
    out.handle = 4;
    out.saved_mode = 3;
    out.idle = 1;
    tick(VT_FGT_OFF, VT_FG_SESSION_OFF, 0);
    send_frame(1, 0, VT_AGC_INVALID, 0);
    out.enabled = 1;
    tick(VT_FGT_BUILTIN, VT_FG_SESSION_OFF, 0);
    send_frame(2, 0, VT_AGC_INVALID, 1);
    assert(builtins == 1);
    out.idle = 0;
    out.requested = 1;
    tick(VT_FGT_DRAINING, VT_FG_SESSION_DRAINING, 0);
    assert(!calls);
    out.idle = 1;
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    send_frame(3, 0, VT_AGC_SEED, 1);
    send_frame(4, 0, VT_AGC_X2, 1);
    send_frame(5, 0, VT_AGC_X2, 1);
    tick(VT_FGT_LSFG, VT_FG_SESSION_ACTIVE, 1);
    assert(out.status.pairs == 2 && builtins == 1);
    send_frame(6, 0, VT_AGC_DIRECT, 1);
    send_frame(6, 0, VT_AGC_DIRECT, 1);
    tick(VT_FGT_DIRECT, VT_FG_SESSION_DIRECT, 1);
    assert(!strcmp(out.status.fallback, "Late after GPU"));
    assert(out.status.direct == 1 && out.status.fallback[0] && !strcmp(log_calls, "OFFFF"));
    send_frame(7, 0, VT_AGC_INVALID, 1);
    assert(colors.held->sequence == 6 && !colors.pending);
    out.requested = 0;
    tick(VT_FGT_BUILTIN, VT_FG_SESSION_OFF, 0);
    assert(!colors.held && !out.status.fallback[0]);
    out.requested = fail = 1;
    tick(VT_FGT_DIRECT, VT_FG_SESSION_DIRECT, 0);
    assert(out.status.fallback[0] && !out.status.available);
    send_frame(8, 0, VT_AGC_INVALID, 0);
    fail = out.requested = 0;
    tick(VT_FGT_BUILTIN, VT_FG_SESSION_OFF, 0);
    out.requested = 1;
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    send_frame(9, 0, VT_AGC_SEED, 1);
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    assert(out.status.pairs == 2);
    unsigned start = calls;
    delays = 2;
    out.requested = 0;
    tick(VT_FGT_DRAINING, VT_FG_SESSION_DRAINING, 1);
    out.requested = 1;
    tick(VT_FGT_DRAINING, VT_FG_SESSION_DRAINING, 1);
    send_frame(10, 0, VT_AGC_X2, 1);
    assert(colors.held && !colors.pending);
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    assert(!strcmp(log_calls + start, "CCCO"));
    send_frame(11, 0, VT_AGC_SEED, 1);
    send_frame(12, 1, VT_AGC_SEED, 1);
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    assert(!strcmp(log_calls + start, "CCCOFCOF"));
    send_frame(13, 0, VT_AGC_BLOCKED, 1);
    delays = 1;
    tick(VT_FGT_DRAINING, VT_FG_SESSION_DRAINING, 1);
    assert(colors.held && colors.pending);
    out.enabled = 0;
    tick(VT_FGT_OFF, VT_FG_SESSION_OFF, 0);
    assert(!colors.held && !colors.pending && out.requested);
    out.enabled = 1;
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    send_frame(14, 0, VT_AGC_SEED, 1);
    vt_fgt_reset_output(&fg, &out);
    delays = 1;
    tick(VT_FGT_DRAINING, VT_FG_SESSION_DRAINING, 1);
    assert(out.status.pairs == 2 && out.status.direct == 1);
    tick(VT_FGT_OFF, VT_FG_SESSION_OFF, 0);
    assert(!out.status.session && !out.status.available && !out.status.pairs &&
           !out.status.direct && !out.status.fallback[0]);
    configure(3);
    tick(VT_FGT_LSFG, VT_FG_SESSION_STARTING, 1);
    assert(out.status.session == 3 && !out.status.pairs && !out.status.direct);
    send_frame(1, 0, VT_AGC_SEED, 1);
    out.enabled = 0;
    tick(VT_FGT_OFF, VT_FG_SESSION_OFF, 0);
    unavailable = out.enabled = 1;
    tick(VT_FGT_DIRECT, VT_FG_SESSION_DIRECT, 1);
    send_frame(2, 0, VT_AGC_DIRECT, 1);
    out.enabled = 0;
    tick(VT_FGT_OFF, VT_FG_SESSION_OFF, 0);
}

static int read_pixel(void *user, const struct ng_image *image, uint32_t *pixel)
{
    (void)user;
    *pixel = image->width;
    return image->width != 0;
}

static void capture(void)
{
    struct vt_cap_queue q = {0};
    struct vt_cap_meta m = {.pair = {.session = 5, .ticket = 6, .completed_us = 90,
        .tag = {10, 11, 12}, .shown_us = {80, 100, 110}}, .source_us = 55, .cut = 1};
    for (unsigned i = 0; i < VT_CAP_MAX + 2; ++i) {
        m.pair.previous = i;
        m.pair.current = i + 1;
        vt_cap_queue_meta(&q, &m);
    }
    assert(q.dropped == 2 && q.count == VT_CAP_MAX);
    for (unsigned i = 2; i < VT_CAP_MAX + 2; ++i) {
        assert(vt_cap_pop_meta(&q, &m));
        assert(m.pair.previous == i && m.pair.current == i + 1 && m.source_us == 55);
        assert(m.cut && m.pair.ticket == 6 && m.pair.completed_us == 90);
        assert(m.pair.shown_us[1] == 100 && m.pair.tag[2] == 12);
    }
    assert(!vt_cap_pop_meta(&q, &m));
    configure(5);
    assert(vt_final_color_accept(&colors, 1, 99, 0));
    colors.capture = &q;
    colors.source_us = 77;
    q.read_pixel = read_pixel;
    struct ng_image a = {.width = 1}, mid = {.width = 2}, b = {.width = 3};
    m.pair.current = 99;
    vt_cap_copy_samples(&colors, &m.pair, &a, &mid, &b);
    assert(vt_cap_pop_meta(&q, &m) && m.sampled && m.source_us == 77);
    assert(m.rgba[0] == 1 && m.rgba[1] == 2 && m.rgba[2] == 3);
    mid.width = 0;
    vt_cap_copy_samples(&colors, &m.pair, &a, &mid, &b);
    assert(vt_cap_pop_meta(&q, &m) && !m.sampled && !m.rgba[0]);
    colors.capture = NULL;
}

int main(void)
{
    acquire();
    leases();
    lifecycle();
    capture();
    puts("frame_generation: passed");
    return 0;
}
