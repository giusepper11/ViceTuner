/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "fg/fg_runtime.h"
#include <stddef.h>
#include <stdint.h>

#define VT_PACK_PATH "/data/openframe/lsfg4.ngp"
#define VT_DRILL_CAP (64u << 20)
#define VT_DRILL_BYTES ((58392576u + 16383u) & ~16383u)
#define VT_PACK_BYTES 429580u

struct vt_drill_io {
    void *ud;
    uint32_t pid, tsc_khz, refresh_hz, res_pct;
    const char *path;
    int (*read_ctx)(void *, struct fg_rt_ctx *);
    int (*read_mem)(void *, uint32_t, uint64_t, void *, size_t);
    int (*pool_use)(void *, uint64_t *, uint64_t *);
    uint64_t (*now)(void *);
    void (*log)(void *, const char *, const char *);
    int (*report)(void *, const char *);
    int (*open)(void *, const char *);
    int (*read)(void *, void *, size_t);
    int (*close)(void *);
    int (*verify_pack)(const struct vt_drill_io *);
    int (*alloc)(void *, size_t, int64_t *);
    int (*map)(void *, int64_t, size_t, void **);
    int (*unmap)(void *, void *, size_t);
    int (*release)(void *, int64_t, size_t);
};

enum vt_drill_stage { IDLE, GATE, BASELINE, LATENCY, ALLOC1, UNWIND1, ALLOC2, UNWIND2, DONE, FAILED };
enum vt_drill_phase { UNSUBMITTED, COMPLETED, UNCERTAIN };
struct vt_latency {
    uint64_t total, misses;
    uint32_t n, min, max, pending;
};
struct vt_drill {
    enum vt_drill_stage stage;
    enum vt_drill_phase phase;
    int vt_fgt_drill_failed, owned, report_error;
    int alloc_deferred, ctx_errs;
    int64_t phys;
    void *mapping;
    uint64_t start, entered, show, stamp;
    struct vt_latency latency[3];
    uint32_t flips, frames, changed, pixel[16], done_seq, completions;
};

int vt_drill_verify_pack(const struct vt_drill_io *);
int vt_drill_step(struct vt_drill *, const struct vt_drill_io *);
int vt_drill_hash(const struct vt_drill_io *, size_t, const char *);
