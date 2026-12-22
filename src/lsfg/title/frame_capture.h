/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_FRAME_CAPTURE_H
#define VT_FRAME_CAPTURE_H
#include "video_ps5.h"

enum { VT_CAP_MAX = 16 };

/* Value copy of session, A/B sequences, GPU ticket and completion time,
 * and A/M/B display tags, indices and times. source_us precedes delivery. */
struct vt_cap_meta {
    struct vt_video_pair pair;
    uint64_t source_us;
    int cut, sampled;
    uint32_t rgba[3];
};

/* Serialized FIFO. Overflow evicts the oldest record without blocking. */
struct vt_cap_queue {
    /* Optional coherent readback of the same pixel in all three images. */
    void *user;
    int (*read_pixel)(void *, const struct ng_image *, uint32_t *);
    struct vt_cap_meta entries[VT_CAP_MAX];
    unsigned head, count;
    uint64_t dropped;
};

void vt_cap_queue_meta(struct vt_cap_queue *, const struct vt_cap_meta *);
int vt_cap_pop_meta(struct vt_cap_queue *, struct vt_cap_meta *);
void vt_cap_copy_samples(void *, const struct vt_video_pair *,
                         const struct ng_image *, const struct ng_image *, const struct ng_image *);
#endif
