/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "observe.h"
#include <time.h>

static struct vt_obs_event ring[VT_OBS_CAPACITY];
static uint64_t recorded;
static vt_obs_clock clock_source;

static uint64_t monotonic_us(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

const char *vt_obs_name(enum vt_obs_kind kind)
{
    static const char *const names[] = {"REG", "SHOW", "PRODUCE", "REUSE", "FLIP"};
    return (unsigned)kind < sizeof names / sizeof *names ? names[kind] : "UNKNOWN";
}

void vt_obs_set_clock(vt_obs_clock clock_fn)
{
    clock_source = clock_fn;
}

void vt_obs_reset(void)
{
    recorded = 0;
}

uint64_t vt_obs_dropped(void)
{
    return recorded > VT_OBS_CAPACITY ? recorded - VT_OBS_CAPACITY : 0;
}

void vt_obs_record(enum vt_obs_kind kind, uint32_t index, uint64_t tag,
                   int32_t handle, uint64_t va)
{
    vt_obs_record_event((struct vt_obs_event){
        .kind = kind, .raw_index = index, .raw_tag = tag, .vo_handle = handle, .va = va
    });
}

int vt_obs_has_reg(int32_t handle)
{
    for (uint64_t i = vt_obs_dropped(); i < recorded; ++i) {
        const struct vt_obs_event *e = &ring[i % VT_OBS_CAPACITY];
        if (e->kind == VT_OBS_REG && e->vo_handle == handle) return 1;
    }
    return 0;
}

void vt_obs_record_event(struct vt_obs_event event)
{
    event.seq = recorded + 1;
    event.ts_us = clock_source ? clock_source() : monotonic_us();
    ring[recorded % VT_OBS_CAPACITY] = event;
    ++recorded;
}

void vt_obs_dump(vt_obs_callback cb, void *ud)
{
    if (!cb) return;
    for (uint64_t i = vt_obs_dropped(); i < recorded; ++i) {
        const struct vt_obs_event *e = &ring[i % VT_OBS_CAPACITY];
        cb(ud, "seq=%llu ts_us=%llu kind=%s index=%u tag=%llu vo=%d va=0x%llx count_delta=%llu%s%s",
           (unsigned long long)e->seq, (unsigned long long)e->ts_us,
           vt_obs_name(e->kind), e->raw_index, (unsigned long long)e->raw_tag, e->vo_handle,
           (unsigned long long)e->va, (unsigned long long)e->count_delta,
           e->reason ? " reason=" : "", e->reason ? e->reason : "");
    }
}
