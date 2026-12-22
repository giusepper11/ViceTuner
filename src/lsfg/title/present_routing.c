/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "present_routing.h"

void vt_route_present(struct vt_route *rt, struct vt_fgt *fg, struct vt_final_color *r,
                      struct vt_fgt_output *o, int index, uint64_t seq, int cut,
                      uint64_t now_us, uint64_t deadline_us)
{
    if (rt->output == o && rt->session == o->renderer.session && seq <= rt->sequence)
        return;
    *rt = (struct vt_route){o, o->renderer.session, seq, 1};
    if (o->state == VT_FGT_DRAINING || o->renderer.user != r ||
        r->session != rt->session || !vt_final_color_accept(r, index, seq, cut)) return;
    vt_fgt_submit(fg, o, index, seq, cut, now_us, deadline_us);
    /* Even a refused frame cannot bypass the current VideoOut owner. */
    rt->suppress = o->owned || o->builtin_calls;
}

int vt_route_suppressed(const struct vt_route *rt, const struct vt_fgt_output *o, uint64_t seq)
{
    return o->owned || o->state == VT_FGT_DRAINING ||
           (rt->output == o && rt->session == o->renderer.session &&
            (seq < rt->sequence || (seq == rt->sequence && rt->suppress)));
}
