/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "submit.h"
#include <ps5platform/agc.h>

enum vt_agc_submit_result vt_agc_submit(struct vt_agc_queue *q,
                                         const struct vt_agc_memory *m, size_t words)
{
    if (!q || !q->prepare || !q->wait_marker || !q->marker_gpu ||
        (q->marker_gpu & 7) || q->marker_gpu >= (1ull << 48) ||
        !m || !m->commands || m->capacity < VT_AGC_WORDS ||
        !words || words > VT_AGC_WORDS - NG_DONE_WORDS)
        return VT_AGC_SUBMIT_SKIPPED;
    if (!++q->ticket) ++q->ticket;
    struct ng_words tail = {m->commands + words, m->commands + VT_AGC_WORDS, 0};
    ng_emit_done(&tail, q->marker_gpu, q->ticket);
    if (tail.overflow) return VT_AGC_SUBMIT_SKIPPED;
    struct ps5_agc_submit_description d = {
        .words = m->commands, .word_count = (uint32_t)(tail.at - m->commands)
    };
    /* Clear marker and publish CPU writes before the driver reads the DCB. */
    if (q->prepare(q->user, m, d.word_count) != 1)
        return VT_AGC_SUBMIT_SKIPPED;
    if (sceAgcDriverSubmitDcb(&d) || sceAgcSuspendPoint() ||
        q->wait_marker(q->user, q->ticket) != 1)
        return VT_AGC_SUBMIT_UNCERTAIN;
    return VT_AGC_SUBMIT_COMPLETE;
}
