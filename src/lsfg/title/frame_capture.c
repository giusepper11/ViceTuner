/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "frame_capture.h"
#include "final_color.h"

void vt_cap_queue_meta(struct vt_cap_queue *q, const struct vt_cap_meta *meta)
{
    q->entries[(q->head + q->count) % VT_CAP_MAX] = *meta;
    if (q->count < VT_CAP_MAX) ++q->count;
    else {
        q->head = (q->head + 1) % VT_CAP_MAX;
        ++q->dropped;
    }
}

int vt_cap_pop_meta(struct vt_cap_queue *q, struct vt_cap_meta *meta)
{
    if (!q->count) return 0;
    *meta = q->entries[q->head];
    q->head = (q->head + 1) % VT_CAP_MAX;
    --q->count;
    return 1;
}

void vt_cap_copy_samples(void *user, const struct vt_video_pair *pair,
                         const struct ng_image *a, const struct ng_image *m,
                         const struct ng_image *b)
{
    struct vt_final_color *r = user;
    struct vt_cap_queue *q = r->capture;
    if (!q || !r->pending || pair->session != r->session ||
        pair->current != r->pending->sequence) return;
    struct vt_cap_meta meta = {.pair = *pair, .source_us = r->source_us,
                               .cut = r->pending->cut};
    if (q->read_pixel) {
        uint32_t x, y, z;
        if (q->read_pixel(q->user, a, &x) == 1 && q->read_pixel(q->user, m, &y) == 1 &&
            q->read_pixel(q->user, b, &z) == 1) {
            meta.rgba[0] = x;
            meta.rgba[1] = y;
            meta.rgba[2] = z;
            meta.sampled = 1;
        }
    }
    vt_cap_queue_meta(q, &meta);
}
