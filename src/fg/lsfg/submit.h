/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_LSFG_SUBMIT_H
#define VT_LSFG_SUBMIT_H
#include "agc.h"

/* Serialized AGC queue with one dedicated GPU-visible completion marker.
 * Never overlap submissions. */
/* Supply cache publication and bounded
 * completion wait. An uncertain result requires a successful drain. */
struct vt_agc_queue {
    void *user;
    uint64_t marker_gpu;
    uint32_t ticket;
    int (*prepare)(void *, const struct vt_agc_memory *, size_t word_count);
    int (*wait_marker)(void *, uint32_t ticket);
};

enum vt_agc_submit_result {
    VT_AGC_SUBMIT_UNCERTAIN = -1,
    VT_AGC_SUBMIT_SKIPPED,
    VT_AGC_SUBMIT_COMPLETE
};

enum vt_agc_submit_result vt_agc_submit(struct vt_agc_queue *,
                                         const struct vt_agc_memory *, size_t words);
#endif
