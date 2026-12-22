/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "glue.h"
#include "observe.h"
#include "fg/fg_runtime.h"
#include <stdarg.h>
#include "vt/vt_bridge.h"
#include <stdio.h>

/* Only the bridge thread polls. A zero session means detached. */
static struct vt_fg_renderer_status status;

static struct vt_fgt_io logger;

struct sample {
    uint32_t flips, produces, index, last_buf_idx, reg_state;
    int32_t handle, buf_rc;
    uint64_t tag, shows;
};
static struct sample previous;

/* Tap discovery's single snapshot, before it discards the counters. */
struct reader {
    const struct vt_fgt_io *io;
    struct sample sample;
};

static int sample_read(void *ud, uint32_t pid, uint64_t va, void *dst, size_t n)
{
    struct reader *r = ud;
    int rc = r->io->read_mem(r->io->ud, pid, va, dst, n);
    if (!rc && n == sizeof(struct fg_rt_ctx)) {
        const struct fg_rt_ctx *c = dst;
        r->sample = (struct sample){
            .flips = c->flip_count, .produces = c->exec_count,
            .index = (uint32_t)c->flip_st_raw[7], .tag = c->flip_st_raw[3],
            .shows = c->flip_st_raw[0], .last_buf_idx = c->last_buf_idx,
            .reg_state = c->reg_state, .handle = c->vo_handle, .buf_rc = c->fg_buf_rc
        };
    }
    return rc;
}

static void observe(const struct vt_fgt_discovery *d, struct sample now)
{
    static unsigned tick_no;
    int sampled;
    int fresh = status.session != d->session || previous.handle != now.handle;
    const char *reason = NULL;
    if (!fresh) {
        uint32_t gained = now.reg_state & ~previous.reg_state;
        if (now.buf_rc >= 0 && now.buf_rc != previous.buf_rc)
            reason = "fg_buf_rc";
        else if (gained & (FG_BUFFER_REGISTERED | FG_BUFFER_REREGISTERED))
            reason = "reg_state";
        else if (now.last_buf_idx != previous.last_buf_idx)
            reason = "last_buf_idx";
    }
    if (fresh || now.reg_state != previous.reg_state || reason) {
        /* Classify both slots before either can change the ring history. */
        if (reason && !vt_obs_has_reg(now.handle)) reason = NULL;
        for (unsigned i = 0; i < 2; ++i)
            vt_obs_record_event((struct vt_obs_event){
                .kind = reason ? VT_OBS_REUSE : VT_OBS_REG, .reason = reason,
                .raw_index = i, .raw_tag = now.reg_state,
                .vo_handle = now.handle, .va = d->swap_bufs[i]
            });
    }
    /* Submission and upscaler activity are neither display nor fence proof.
     * Their indices are unknown. Only SHOW carries a display tag.
     * Throttled to every 8th tick (with a burst escape) so registration and
     * reuse evidence survives a full session in the bounded ring. */
    tick_no++;
    sampled = (tick_no % 8u) == 1u;
    if (!fresh && now.flips != previous.flips && sampled)
        vt_obs_record(VT_OBS_FLIP, UINT32_MAX, now.flips, d->vo_handle, 0);
    if (!fresh && now.produces > previous.produces &&
        (sampled || now.produces - previous.produces >= 4))
        vt_obs_record_event((struct vt_obs_event){
            .kind = VT_OBS_PRODUCE, .raw_index = UINT32_MAX, .raw_tag = now.produces,
            .vo_handle = d->vo_handle, .count_delta = now.produces - previous.produces
        });
    if (!fresh && now.shows > previous.shows &&
        (sampled || now.shows - previous.shows >= 4))
        vt_obs_record_event((struct vt_obs_event){
            .kind = VT_OBS_SHOW, .raw_index = now.index, .raw_tag = now.tag,
            .vo_handle = now.handle, .va = now.index < 2 ? d->swap_bufs[now.index] : 0,
            .count_delta = now.shows - previous.shows
        });
    previous = now;
}

static void log_event(void *ud, const char *fmt, ...)
{
    const struct vt_fgt_io *io = ud;
    char line[256] = "fgt-obs: ";
    const size_t prefix = sizeof "fgt-obs: " - 1;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + prefix, sizeof line - prefix, fmt, ap);
    va_end(ap);
    io->log(io->ud, "INFO", line);
}

void vt_fgt_glue_detach(void)
{
    if (status.session) {
        if (logger.log && vt_obs_dump) vt_obs_dump(log_event, &logger);
        if (vt_obs_reset) vt_obs_reset();
        logger = (struct vt_fgt_io){0};
    }
    status = (struct vt_fg_renderer_status){.session_state = VT_FG_SESSION_OFF};
}

void vt_fgt_glue_tick(const struct vt_fgt_io *io, uint32_t pid, uint64_t base,
                      const struct vt_build_profile *prof, uint32_t engine_req)
{
    struct vt_fgt_discovery d;
    struct reader reader = {.io = io};
    const struct vt_fgt_io tap = {.ud = &reader, .read_mem = sample_read};
    int recording = io && io->read_mem && vt_obs_record && vt_obs_record_event && vt_obs_has_reg;
    const struct vt_fgt_io *source = recording ? &tap : io;
    if (vt_fgt_discover(source, pid, base, prof, &d)) {
        vt_fgt_glue_detach();
        snprintf(status.fallback, sizeof status.fallback, "%.*s",
                 (int)sizeof status.fallback - 1, d.note);
    } else {
        logger = *io;
        if (recording) observe(&d, reader.sample);
        if (status.session != d.session) {
            status = (struct vt_fg_renderer_status){.session = d.session, .available = 1};
            if (io->log) io->log(io->ud, "INFO", d.note);
        }
        status.session_state = engine_req == 1 ? VT_FG_SESSION_STARTING : VT_FG_SESSION_OFF;
    }
    /* Use the adapter sink directly. A controller tick can open VideoOut. */
    vt_bridge_publish_renderer_status(NULL, &status);
}
