/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_FINAL_COLOR_H
#define VT_FINAL_COLOR_H
#include "present.h"

enum { VT_TITLE_COLOR_MAX = 8 };

/* A lease names a stable renderer slot. Sequence distinguishes successive
 * uses of the same storage. Only completed resolves may be accepted. */
struct vt_color_slot {
    struct vt_surface *lease;
    uint64_t session, sequence;
    int live, complete, cut, writable;
};

/* Keep at a fixed address. Configure before binding, reset only after drain.
 * real[] is contiguous because vt_present_frame indexes it directly. */
struct vt_cap_queue;
struct vt_final_color {
    void *producer;
    int (*wait_resolve)(void *, int, uint64_t, unsigned);
    struct vt_cap_queue *capture;
    uint64_t source_us;
    uint64_t session, last;
    unsigned count;
    int bound, seen;
    struct vt_surface real[VT_TITLE_COLOR_MAX];
    struct vt_color_slot slot[VT_TITLE_COLOR_MAX], *held, *pending;
};

void vt_final_color_reset(struct vt_final_color *, uint64_t session);
int vt_final_color_register(struct vt_final_color *, int index, const struct ng_image *);
int vt_final_color_unregister(struct vt_final_color *, int index);
int vt_final_color_bind(struct vt_final_color *, struct vt_surface mid, struct vt_renderer *);

/* Stage B without disturbing A. Replace after confirmed display, retire
 * only B on refusal. A duplicate or stale retirement has no effect. */
int vt_final_color_accept(struct vt_final_color *, int index, uint64_t sequence, int cut);
const struct vt_color_slot *vt_final_color_held(const struct vt_final_color *);
void vt_final_color_replace(struct vt_final_color *);
int vt_final_color_ready(void *, int, uint64_t, unsigned);
void vt_final_color_retire(void *, int, uint64_t);
/* Import a renderer-owned swapchain. Descriptors are copied, images borrowed. */
int vt_final_color_discover(struct vt_final_color *, const struct vt_surface *, unsigned,
                            struct vt_surface, struct vt_renderer *);
#endif
