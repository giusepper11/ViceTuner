/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "agc.h"
#include "../../vt/vt_web.h"

/* Call at session boundaries, serialized with vt_web_poll and vt_agc_push.
 * Return zero to leave presentation with the built-in path. A successful
 * open may use direct presentation when a pack or allocation is unavailable. */
static inline int vt_renderer_open(struct vt_state *web, struct vt_agc_stream *stream,
                                   const struct vt_agc_owner *owner, const void *pack, size_t bytes)
{
    if (!web || web->renderer || web->cfg.fg_engine != 1 ||
        !vt_agc_open(stream, web->cfg.lsfg_flow, web->cfg.lsfg_multiplier, owner, pack, bytes))
        return 0;
    if (!++web->renderer_session) ++web->renderer_session;
    web->renderer = stream;
    return 1;
}

static inline int vt_renderer_close(struct vt_state *web, struct vt_agc_stream *stream)
{
    if (!web || !stream || web->renderer != stream || !vt_agc_close(stream)) return 0;
    web->renderer = NULL;
    return 1;
}
