/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "discovery.h"
#include "core/build_profile.h"
#include "fg/fg_runtime.h"
#include <stdio.h>

/* FNV-1a over initialized fields only. Zero denotes a detached session. */
static uint64_t session_id(uint32_t pid, const uint64_t swap[2])
{
    const uint64_t key[] = {pid, swap[0], swap[1]};
    const unsigned char *bytes = (const unsigned char *)key;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < sizeof key; ++i)
        hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash ? hash : 1;
}

int vt_fgt_discover(const struct vt_fgt_io *io, uint32_t pid, uint64_t base,
                    const struct vt_build_profile *prof, struct vt_fgt_discovery *out)
{
    struct fg_rt_ctx ctx;
    if (!out) return -1;
    *out = (struct vt_fgt_discovery){0};
    if (!io || !io->read_mem || !pid || !prof || !prof->fg_rt_ctx_rva ||
        base > UINT64_MAX - prof->fg_rt_ctx_rva - (sizeof ctx - 1)) {
        snprintf(out->note, sizeof out->note, "FG runtime unavailable");
        return -1;
    }
    if (io->read_mem(io->ud, pid, base + prof->fg_rt_ctx_rva, &ctx, sizeof ctx)) {
        snprintf(out->note, sizeof out->note, "FG runtime read failed");
        return -1;
    }
    out->vo_handle = ctx.vo_handle;
    out->reg_state = ctx.reg_state;
    out->exec_mode = ctx.exec_mode;
    out->swap_bufs[0] = ctx.swap_bufs[0];
    out->swap_bufs[1] = ctx.swap_bufs[1];
    if (!(ctx.reg_state & 1u) || !ctx.swap_bufs[0] || !ctx.swap_bufs[1]) {
        snprintf(out->note, sizeof out->note, "%s reg_state=0x%x",
                 (ctx.reg_state & 1u) ? "Missing swap buffer" : "Swap unseen", ctx.reg_state);
        return -1;
    }
    out->session = session_id(pid, ctx.swap_bufs);
    out->width = 3840;
    out->height = 2160;
    out->assumed = 1;
    snprintf(out->note, sizeof out->note, "swap %ux%u from fg_rt reg_state=0x%x",
             out->width, out->height, out->reg_state);
    return 0;
}
