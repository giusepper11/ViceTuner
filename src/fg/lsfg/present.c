/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "present.h"
#include <string.h>

static int valid(const struct vt_surface *slot, const struct ng_image *layout)
{
    const struct ng_image *i = &slot->image;
    return slot->index >= 0 && i->address && !(i->address % VT_AGC_ALIGN) &&
           i->bytes >= layout->bytes && i->bytes <= (1ull << 48) &&
           i->address <= (1ull << 48) - i->bytes && i->width == layout->width &&
           i->height == layout->height && i->layout == layout->layout &&
           i->format == layout->format && i->pitch == layout->pitch;
}

static int distinct(const struct vt_surface *a, const struct vt_surface *b)
{
    return a->index != b->index &&
        (a->image.address + a->image.bytes <= b->image.address ||
         b->image.address + b->image.bytes <= a->image.address);
}

int vt_present_open(struct vt_presenter *p, const struct vt_renderer *r,
                    const struct vt_agc_owner *owner, uint32_t flow, const void *pack, size_t bytes)
{
    struct ng_image layout;
    if (!p || p->renderer.real || !r || !r->real || !r->session || !r->ready ||
        !r->retire || r->count < 2 || !owner ||
        ng_image_tiled(&layout, NG_FMT_RGBA8, VT_AGC_WIDTH, VT_AGC_HEIGHT) ||
        !valid(&r->mid, &layout)) return 0;
    for (unsigned i = 0; i < r->count; ++i) {
        if (!valid(r->real+i, &layout) || !distinct(r->real+i, &r->mid)) return 0;
        for (unsigned j = 0; j < i; ++j)
            if (!distinct(r->real+i, r->real+j)) return 0;
    }
    p->renderer = *r;
    if (!vt_agc_open(&p->stream, flow, owner, pack, bytes)) {
        p->renderer = (struct vt_renderer){0};
        return 0;
    }
    fg_sched_reset(&p->pace);
    /* A graph pointing at another allocation could display stale pixels. */
    if (p->stream.enabled && p->stream.memory.midpoint.address != r->mid.image.address) {
        p->stream.enabled = 0;
        p->stream.stats.state = VT_LSFG_UNSUPPORTED;
        if (owner->status) *owner->status = p->stream.stats;
    }
    return 1;
}

void vt_present_confirm_real(struct vt_presenter *p, uint64_t shown_us)
{
    if (p && p->renderer.real && shown_us)
        fg_sched_on_real_flip(&p->pace, shown_us, FG_SCHED_WAIT_UNKNOWN);
}

enum vt_agc_result vt_present_frame(struct vt_presenter *p, int index, uint64_t sequence,
                                    int cut, uint64_t now_us, uint64_t deadline_us)
{
    if (!p || !p->renderer.real || !now_us || p->stream.stats.state == VT_LSFG_DRAINING)
        return VT_AGC_INVALID;
    const struct vt_renderer *r = &p->renderer;
    const struct vt_surface *slot = NULL;
    for (unsigned i = 0; i < r->count; ++i)
        if (r->real[i].index == index) { slot = r->real+i; break; }
    if (!slot || (p->stream.held && (slot == p->stream.previous.lease ||
        sequence <= p->stream.previous.sequence))) return VT_AGC_INVALID;
    if (r->ready(r->user, index, sequence, FG_SCHED_STALL_US) != 1) return VT_AGC_INVALID;

    uint64_t last = p->pace.last_real_us;
    int reset = cut || (p->stream.held && (!last || now_us < last ||
                sequence != p->stream.previous.sequence + 1)) ||
                (p->last_ready_us && (now_us < p->last_ready_us ||
                now_us - p->last_ready_us >= FG_SCHED_STALL_US));
    if (reset) fg_sched_reset(&p->pace);
    p->last_ready_us = now_us;
    /* At 59.94 Hz the midpoint belongs to the next vblank after A.
     * Arrival of B and its producer fence must not start a new interval. */
    uint32_t period = fg_sched_select_frame_us(33366, p->pace.paced_frame_us, 0, 1);
    uint32_t budget = fg_sched_smooth_step_us(period, 0) - 1000;
    p->deadline_us = 0;
    if (!reset && last && last <= UINT64_MAX - budget) {
        p->deadline_us = last + budget;
        if (deadline_us && deadline_us < p->deadline_us) p->deadline_us = deadline_us;
    }
    struct vt_agc_frame frame = {
        .image = slot->image, .session = r->session, .sequence = sequence,
        .sdr_ready = 1, .lease = (void *)slot
    };
    return vt_agc_push(&p->stream, &frame, reset);
}

int vt_present_close(struct vt_presenter *p)
{
    if (!p || !vt_agc_close(&p->stream)) return 0;
    memset(p, 0, sizeof *p);
    return 1;
}
