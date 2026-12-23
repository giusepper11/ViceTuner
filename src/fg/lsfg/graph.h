/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "gpu/ng_graph.h"
#include <stddef.h>

typedef int (*vt_pack_digest)(const void *, size_t, uint8_t out[32]);
size_t vt_agc_pack_bytes(uint32_t flow);

/* Zero initialize before first use. The pack stays immutable for the session.
 * The owner serializes graph use and keeps both allocations alive until idle. */
struct vt_graph {
    struct ng_graph graph;
    uint8_t *cpu;
    uint64_t gpu;
    unsigned pending;
};
int vt_graph_open(struct vt_graph *, unsigned flow, const void *pack, size_t bytes,
                  vt_pack_digest digest, unsigned slots);
/* The work storage must already be clear. */
int vt_graph_place(struct vt_graph *, uint8_t *cpu, uint64_t fixed, uint64_t work);
size_t vt_graph_record(struct vt_graph *, const struct ng_image *older,
                       const struct ng_image *newer, const struct ng_image *outputs,
                       uint32_t *commands, size_t capacity);
/* Complete only after a confirmed GPU fence, or abandon after a confirmed drain. */
int vt_graph_finish(struct vt_graph *, int completed);
