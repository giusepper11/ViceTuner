/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "final_color.h"

static struct vt_color_slot *find(struct vt_final_color *r, int index)
{
    for (unsigned i = 0; i < r->count; ++i)
        if (r->slot[i].live && r->real[i].index == index) return r->slot + i;
    return NULL;
}

void vt_final_color_reset(struct vt_final_color *r, uint64_t session)
{
    *r = (struct vt_final_color){.session = session};
}

int vt_final_color_register(struct vt_final_color *r, int index, const struct ng_image *image)
{
    if (!r->session || r->bound || r->seen || !image || index < 0 ||
        r->count == VT_TITLE_COLOR_MAX || find(r, index)) return 0;
    unsigned i = r->count++;
    r->real[i] = (struct vt_surface){index, *image};
    r->slot[i] = (struct vt_color_slot){
        .lease = r->real + i, .live = 1, .session = r->session, .writable = 1
    };
    return 1;
}

int vt_final_color_unregister(struct vt_final_color *r, int index)
{
    struct vt_color_slot *s = find(r, index);
    if (!s || r->bound || r->seen) return 0;
    unsigned i = (unsigned)(s - r->slot), end = --r->count;
    r->real[i] = r->real[end];
    r->slot[end] = (struct vt_color_slot){0};
    return 1;
}

int vt_final_color_bind(struct vt_final_color *r, struct vt_surface mid, struct vt_renderer *out)
{
    if (r->bound || !r->wait_resolve || r->count < 2 || mid.index < 0 || find(r, mid.index)) return 0;
    *out = (struct vt_renderer){
        .session = r->session, .user = r, .real = r->real, .count = r->count,
        .mid = mid, .ready = vt_final_color_ready, .retire = vt_final_color_retire
    };
    r->bound = 1;
    return 1;
}

int vt_final_color_accept(struct vt_final_color *r, int index, uint64_t seq, int cut)
{
    struct vt_color_slot *s = find(r, index);
    if (!s || !s->writable || r->pending || (r->seen && seq <= r->last)) return 0;
    /* The producer retains ownership on timeout. Never lease an unfinished image. */
    if (!r->bound || r->wait_resolve(r->producer, index, seq, FG_SCHED_STALL_US) != 1)
        return 0;
    r->seen = 1;
    r->last = s->sequence = seq;
    s->cut = !!cut;
    s->complete = 1;
    s->writable = 0;
    r->pending = s;
    return 1;
}

const struct vt_color_slot *vt_final_color_held(const struct vt_final_color *r)
{
    return r->held;
}

int vt_final_color_ready(void *user, int index, uint64_t seq, unsigned timeout_us)
{
    struct vt_color_slot *s = find(user, index);
    (void)timeout_us; /* Acceptance already waited for this exact sequence. */
    return s && s->complete && !s->writable && s->sequence == seq;
}

void vt_final_color_retire(void *user, int index, uint64_t seq)
{
    struct vt_final_color *r = user;
    struct vt_color_slot *s = find(r, index);
    if (!s || s->writable || s->sequence != seq) return;
    if (s == r->held) r->held = NULL;
    if (s == r->pending) r->pending = NULL;
    s->writable = 1;
    s->complete = 0;
}

void vt_final_color_replace(struct vt_final_color *r)
{
    if (!r->pending) return;
    if (r->held) vt_final_color_retire(r, r->held->lease->index, r->held->sequence);
    r->held = r->pending;
    r->pending = NULL;
}

int vt_final_color_discover(struct vt_final_color *r, const struct vt_surface *real,
                            unsigned count, struct vt_surface mid, struct vt_renderer *out)
{
    if (!real || !out || count < 2 || count > VT_TITLE_COLOR_MAX ||
        r->bound || r->count || r->seen) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (!vt_final_color_register(r, real[i].index, &real[i].image)) goto rollback;
    if (vt_final_color_bind(r, mid, out)) return 1;
rollback:
    while (r->count) vt_final_color_unregister(r, r->real[r->count - 1].index);
    return 0;
}
