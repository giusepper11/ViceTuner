/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_LSFG_AGC_H
#define VT_LSFG_AGC_H

#include "graph.h"

/* One serialized AGC session. The caller retains all allocations.
 * No handles or GPU addresses leave the process. */
enum { VT_AGC_WIDTH = 3840, VT_AGC_HEIGHT = 2160, VT_AGC_ALIGN = 65536,
       VT_AGC_WORDS = 65536, VT_AGC_PACK_MAX = 434172 };

/* Internal linear work images only. The tiled scanout and the underlying
 * work allocation still require VT_AGC_ALIGN. */
enum { VT_FLOW33_LINEAR_ALIGN = 16384 };

/* The native graph is 4K SDR, X2 or X3. Flow controls optical flow
 * resolution independently of the output size and multiplier. */
size_t vt_agc_pack_bytes(uint32_t flow); /* 25, 33, 50 or zero bytes for unsupported */
enum vt_lsfg_state {
    VT_LSFG_NO_OWNER, VT_LSFG_BAD_PACK, VT_LSFG_NO_MEMORY, VT_LSFG_UNSUPPORTED,
    VT_LSFG_READY, VT_LSFG_SEEDED, VT_LSFG_ACTIVE, VT_LSFG_FALLBACK, VT_LSFG_DRAINING
};

struct vt_lsfg_stats {
    enum vt_lsfg_state state;
    uint32_t flow, pairs, direct, flips, added, partial;
    uint32_t late_before_gpu, late_after_gpu;
};

/* Supply a distinct lease for each resolved
 * image. Verify layout and channel mapping before asserting sdr_ready. */
struct vt_agc_frame {
    struct ng_image image;
    uint64_t session, sequence;
    int sdr_ready; /* resolved 64KB_R_X SDR, producer fence passed */
    void *lease;
};

/* Budget disjoint allocations, including the marker
 * and both real images. Keep direct presentation available on failure. */
struct vt_agc_memory {
    uint8_t *fixed_cpu;
    uint64_t fixed_gpu, work_gpu;
    size_t fixed_bytes, work_bytes;
    uint32_t *commands;
    size_t capacity; /* in uint32_t words */
    struct ng_image outputs[2];
};

struct vt_agc_queue;

struct vt_agc_owner {
    void *user;
    /* Hash the exact immutable bytes kept alive until close. */
    int (*sha256)(const void *, size_t, uint8_t digest[32]);
    /* Reserve graph storage, one or two free tiled outputs and a command buffer.
     * On failure the caller cleans partial allocations. */
    int (*reserve)(void *, size_t fixed, size_t work, uint32_t high, unsigned slots,
                   struct vt_agc_memory *);
    void (*release)(void *, struct vt_agc_memory *);
    int (*clear_work)(void *, const struct vt_agc_memory *);
    /* Already initialized and serialized. */
    struct vt_agc_queue *queue;
    /* Derive the deadline for added slot (zero based) from a monotonic clock
     * and confirmed real flips. Check it before and after generation. */
    int (*in_time)(void *, const struct vt_agc_frame *, unsigned slot);
    /* Confirm each displayed image and retain its lease until
     * replacement. A successful queue submission is insufficient. */
    /* NULL added selects the real frame. Return increasing confirmed tags. */
    uint64_t (*present_and_wait)(void *, const struct vt_agc_frame *,
                                 const struct ng_image *added);
    int (*drain)(void *, int replace_last_scanout);
    void (*retire)(void *, const struct vt_agc_frame *);
    struct vt_lsfg_stats *status; /* optional serialized snapshot */
};

struct vt_agc_stream {
    struct vt_graph recorder;
    struct vt_agc_memory memory;
    struct vt_agc_owner owner;
    struct vt_lsfg_stats stats;
    struct vt_agc_frame previous, current;
    uint64_t tag;
    int reserved, enabled, held, seeded, pending;
};

enum vt_agc_result { VT_AGC_INVALID = -2, VT_AGC_BLOCKED = -1,
                     VT_AGC_DIRECT, VT_AGC_SEED, VT_AGC_X2, VT_AGC_X3, VT_AGC_PARTIAL };

/* Zero initialize before first use. Open returns 0 for invalid arguments or
 * an existing owner. A successful open may be real-only. Check stats.state
 * for READY before expecting generated frames. */
int vt_agc_open(struct vt_agc_stream *, uint32_t flow, unsigned multiplier,
                const struct vt_agc_owner *, const void *pack, size_t bytes);
/* Every push requires a non-null lease distinct from any still held, even
 * for direct presentation. INVALID leaves ownership unchanged. All other
 * results, including BLOCKED, retain the lease until the retire callback. */
enum vt_agc_result vt_agc_push(struct vt_agc_stream *, const struct vt_agc_frame *, int cut);
int vt_agc_close(struct vt_agc_stream *);
#endif
