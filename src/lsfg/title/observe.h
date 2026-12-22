/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_FGT_OBSERVE_H
#define VT_FGT_OBSERVE_H
#include <stdint.h>

/* Scheduler scratch extension immediately following struct fg_pace_ctl.
 * Both samples are opaque, independent of the pace-submit address. */
struct fg_pace_captures {
    uint64_t cap_dcb_tls_va;
    uint64_t cap_pace_tls_va;
};

#define VT_OBS_CAPACITY 256u
enum vt_obs_kind { VT_OBS_REG, VT_OBS_SHOW, VT_OBS_PRODUCE, VT_OBS_REUSE, VT_OBS_FLIP };

struct vt_obs_event {
    uint64_t seq, ts_us;
    uint8_t kind;
    uint32_t raw_index;
    int32_t vo_handle;
    uint64_t va, raw_tag, count_delta;
    const char *reason; /* Static literal for reuse evidence, otherwise NULL. */
};

typedef uint64_t (*vt_obs_clock)(void);
typedef void (*vt_obs_callback)(void *, const char *, ...);

/* Single bridge thread. Dump is non-consuming. Reset preserves clock selection.
 * Status-only builds omit the recorder. */
#define VT_OBS_WEAK __attribute__((weak))
VT_OBS_WEAK const char *vt_obs_name(enum vt_obs_kind kind);
VT_OBS_WEAK void vt_obs_set_clock(vt_obs_clock clock_fn);
VT_OBS_WEAK void vt_obs_reset(void);
VT_OBS_WEAK uint64_t vt_obs_dropped(void);
VT_OBS_WEAK void vt_obs_record(enum vt_obs_kind kind, uint32_t raw_index,
                               uint64_t raw_tag, int32_t vo_handle, uint64_t va);
VT_OBS_WEAK void vt_obs_record_event(struct vt_obs_event event);
VT_OBS_WEAK int vt_obs_has_reg(int32_t handle);
VT_OBS_WEAK void vt_obs_dump(vt_obs_callback cb, void *ud);
#undef VT_OBS_WEAK
#endif
