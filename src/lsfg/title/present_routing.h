/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_PRESENT_ROUTING_H
#define VT_PRESENT_ROUTING_H
#include "frame_generation.h"

/* One zeroed guard per output. Query immediately after routing, before
 * the ordinary flip. Older sequences are never eligible for replay. */
struct vt_route {
    const struct vt_fgt_output *output;
    uint64_t session, sequence;
    int suppress;
};

void vt_route_present(struct vt_route *, struct vt_fgt *, struct vt_final_color *,
                      struct vt_fgt_output *, int, uint64_t, int, uint64_t, uint64_t);
int vt_route_suppressed(const struct vt_route *, const struct vt_fgt_output *, uint64_t);
#endif
