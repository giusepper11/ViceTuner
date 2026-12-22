#include <string.h>
#include "vt_lsfg.h"
#include "bridge.h"
#include "lab34/owner.h"

#ifndef LAB_FLOW14
#error "Build with OpenFrame Flow profile support (-DLAB_FLOW14)"
#endif

/* ngp.c itself owns a single graph. Do not share it with another viewer. */
static struct {
    vt_lsfg_owner owner;
    ogm_adapter adapter;
    x2_owner pair;
    vt_lsfg_frame previous, current;
    uint64_t tag;
    int graph, held, packed, blocked, pending;
} stream;

int vt_lsfg_open(const vt_lsfg_owner *owner, int enabled)
{
    if (stream.owner.present_and_wait || !owner || !owner->present_and_wait ||
        !owner->drain || !owner->retire)
        return 0;
    stream.owner = *owner;
    if (!enabled || !owner->context || !owner->context->device || !owner->resolve ||
        !owner->begin || !owner->discard || !owner->in_time || !owner->submit_and_wait)
        return 1;

    VkDevice d = owner->context->device;
    stream.adapter = (ogm_adapter){
        d, (PFN_vkCmdCopyImageToBuffer)owner->resolve(d, "vkCmdCopyImageToBuffer"),
        (PFN_vkCmdPipelineBarrier)owner->resolve(d, "vkCmdPipelineBarrier")
    };
    if (stream.adapter.copy && stream.adapter.barrier) {
        if (ngp_open(owner->context, owner->resolve) == 0 && ngp_flow(33))
            stream.graph = 1;
        else
            ngp_close();
    }
    return 1;
}

static struct final_surface surface(const vt_lsfg_frame *frame)
{
    const ogm_image *i = &frame->color;
    return (struct final_surface){i->device, frame->packed, i->session, i->sequence,
        i->extent.width, i->extent.height, i->extent.width * 4, i->format, 1};
}

static int usable(const vt_lsfg_frame *f)
{
    const ogm_image *i = &f->color;
    struct final_surface s = surface(f);
    return stream.graph && i->extent.width == LAB_W && i->extent.height == LAB_H &&
        ngp_usable(&s, stream.adapter.device) &&
        i->image && i->extent.depth == 1 && i->samples == VK_SAMPLE_COUNT_1_BIT &&
        i->layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
        (i->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
}

static int present(const struct radv_resource *mid)
{
    vt_lsfg_owner *o = &stream.owner;
    uint64_t tag = o->present_and_wait(o->user, &stream.current, mid);
    if (tag <= stream.tag)
        return 0;
    stream.tag = tag;
    return 1;
}

/* Returns -1 if an uncertain submission/flip still owns resources. */
static int midpoint(void)
{
    vt_lsfg_owner *o = &stream.owner;
    const vt_lsfg_frame *a = &stream.previous, *b = &stream.current;
    struct final_surface older = surface(a), newer = surface(b);
    if (!usable(a) || !usable(b) || !ngp_adjacent(&older, &newer) ||
        a->color.image == b->color.image || a->packed->buffer == b->packed->buffer ||
        o->in_time(o->user, b) != 1)
        return 0;

    const struct radv_resource *mid = NULL;
    VkCommandBuffer cmd = o->begin(o->user, &mid);
    if (!cmd)
        return 0;
    if ((!stream.packed && !ogm_capture(&stream.adapter, cmd, &a->color, &older)) ||
        !ogm_capture(&stream.adapter, cmd, &b->color, &newer) ||
        !x2_record(&stream.pair, cmd, &older, &newer, stream.adapter.device, mid)) {
        o->discard(o->user, cmd);
        return 0;
    }
    if (o->submit_and_wait(o->user, cmd) != 1)
        return o->drain(o->user, 0) == 1 ? 0 : -1;
    if (!x2_completed(&stream.pair) || o->in_time(o->user, b) != 1)
        return 0;
    if (!present(mid))
        return o->drain(o->user, 0) == 1 ? 0 : -1;
    return x2_displayed(&stream.pair, newer.session, newer.sequence, MID, stream.tag);
}

vt_lsfg_result vt_lsfg_push(const vt_lsfg_frame *ready, int cut)
{
    vt_lsfg_owner *o = &stream.owner;
    if (!ready || !ready->lease || !o->present_and_wait || stream.blocked ||
        (stream.held && ready->lease == stream.previous.lease))
        return VT_LSFG_INVALID;
    stream.current = *ready;
    stream.pending = 1;
    int generated = stream.held && stream.graph && !cut ? midpoint() : 0;
    if (generated < 0 || !present(NULL)) {
        /* Never resubmit an uncertain real flip or free its inputs. */
        stream.blocked = 1;
        return VT_LSFG_BLOCKED;
    }
    if (generated && !x2_displayed(&stream.pair, ready->color.session,
                                    ready->color.sequence, REAL, stream.tag)) {
        stream.blocked = 1;
        return VT_LSFG_BLOCKED;
    }
    if (!generated && stream.graph) {
        ngp_reset();
        stream.pair = (x2_owner){.device = stream.adapter.device};
    }
    vt_lsfg_result result = generated ? VT_LSFG_X2 :
        (!stream.held && usable(ready) ? VT_LSFG_SEED : VT_LSFG_DIRECT);
    if (stream.held)
        o->retire(o->user, &stream.previous);
    stream.previous = stream.current;
    stream.pending = 0;
    stream.held = 1;
    stream.packed = generated;
    return result;
}

int vt_lsfg_close(void)
{
    vt_lsfg_owner *o = &stream.owner;
    if (!o->present_and_wait)
        return 1;
    if (o->drain(o->user, 1) != 1) {
        stream.blocked = 1;
        return 0;
    }
    if (stream.graph)
        ngp_close();
    if (stream.held)
        o->retire(o->user, &stream.previous);
    if (stream.pending)
        o->retire(o->user, &stream.current);
    /* Clear all leases, including the display tag namespace. */
    memset(&stream, 0, sizeof stream);
    return 1;
}
