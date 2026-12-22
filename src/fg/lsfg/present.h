/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_LSFG_PRESENT_H
#define VT_LSFG_PRESENT_H
#include "submit.h"
#include "../fg_sched.h"

/* One serialized presentation loop inside the rendering title. Each slot
 * corresponds to an already registered VideoOut index in this process. */
struct vt_surface {
    int index;
    struct ng_image image;
};

struct vt_renderer {
    void *user;
    uint64_t session;
    const struct vt_surface *real;
    unsigned count;
    struct vt_surface mid;
    /* Confirm the final resolve and all producer writes within the timeout. */
    int (*ready)(void *, int index, uint64_t sequence, unsigned timeout_us);
    void (*retire)(void *, int index, uint64_t sequence);
};

struct vt_presenter {
    struct vt_agc_stream stream;
    struct fg_pace_ctl pace;
    struct vt_renderer renderer;
    uint64_t deadline_us, last_ready_us;
};

/* The table and backing images must survive through a successful close.
 * The owner supplies graph storage and displays the index in frame->lease
 * (a pointer to a vt_surface) or the separate midpoint index. */
int vt_present_open(struct vt_presenter *, const struct vt_renderer *,
                    const struct vt_agc_owner *, uint32_t flow, const void *pack, size_t bytes);
/* Pass a monotonic timestamp immediately before waiting for the producer.
 * A nonzero deadline may shorten the midpoint budget measured from the
 * previous confirmed real flip. Confirm reals in the same clock domain. */
enum vt_agc_result vt_present_frame(struct vt_presenter *, int index, uint64_t sequence,
                                    int cut, uint64_t now_us, uint64_t deadline_us);
void vt_present_confirm_real(struct vt_presenter *, uint64_t shown_us);
int vt_present_close(struct vt_presenter *);
#endif
