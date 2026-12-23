/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "submit.h"
#include <string.h>

static int range(uint64_t base, uint64_t bytes, uint64_t alignment)
{
    return base && !(base % alignment) && bytes && bytes <= (1ull << 48) &&
           base <= (1ull << 48) - bytes;
}

static int separate(uint64_t a, uint64_t na, uint64_t b, uint64_t nb)
{
    return a < b ? b - a >= na : a - b >= nb;
}

static int image_ok(const struct vt_agc_memory *m, const struct ng_image *i)
{
    struct ng_image expected;
    return !ng_image_tiled(&expected, NG_FMT_RGBA8, VT_AGC_WIDTH, VT_AGC_HEIGHT) &&
           i->format == expected.format && i->layout == expected.layout &&
           i->width == expected.width && i->height == expected.height &&
           i->pitch == expected.pitch && i->bytes >= expected.bytes &&
           range(i->address, i->bytes, VT_AGC_ALIGN) &&
           separate(i->address, i->bytes, m->fixed_gpu, m->fixed_bytes) &&
           separate(i->address, i->bytes, m->work_gpu, m->work_bytes);
}

static int memory_ok(const struct vt_agc_stream *s)
{
    const struct vt_agc_memory *m = &s->memory;
    uint64_t marker = s->owner.queue->marker_gpu;
    const uint64_t commands = (uintptr_t)m->commands;
    const size_t bytes = VT_AGC_WORDS * sizeof(uint32_t);
    if (!range(commands, bytes, sizeof(uint32_t)) || !range(marker, 8, 8) ||
        !range(m->fixed_gpu, m->fixed_bytes, 256) ||
        !range(m->work_gpu, m->work_bytes, VT_AGC_ALIGN) ||
        !m->fixed_cpu || ((uintptr_t)m->fixed_cpu & 3u) || m->capacity < VT_AGC_WORDS ||
        m->fixed_bytes < s->recorder.graph.fixed_bytes ||
        m->work_bytes < s->recorder.graph.images_bytes ||
        !separate(commands, bytes, (uintptr_t)m->fixed_cpu, m->fixed_bytes) ||
        !ng_graph_reach(&s->recorder.graph, m->fixed_gpu)) return 0;
    struct span { uint64_t base, size; } spans[6] = {
        {commands, bytes}, {marker, 8}, {m->fixed_gpu, m->fixed_bytes}, {m->work_gpu, m->work_bytes}
    };
    unsigned count = 4;
    for (unsigned i = 0; i < s->recorder.graph.slots; i++) {
        const struct ng_image *out = m->outputs + i;
        if (!image_ok(m, out)) return 0;
        spans[count++] = (struct span){out->address, out->bytes};
    }
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = 0; j < i; j++)
            if (!separate(spans[i].base, spans[i].size, spans[j].base, spans[j].size)) return 0;
    return 1;
}

static int place_graph(struct vt_agc_stream *s)
{
    const struct vt_agc_memory *m = &s->memory;
    return !s->recorder.pending &&
           s->owner.clear_work(s->owner.user, m) == 1 &&
           vt_graph_place(&s->recorder, m->fixed_cpu, m->fixed_gpu, m->work_gpu);
}

static int open_stream(struct vt_agc_stream *s, uint32_t flow, unsigned multiplier,
                const struct vt_agc_owner *o, const void *pack, size_t bytes)
{
    if (!s || s->owner.present_and_wait ||
        !o || !o->present_and_wait || !o->drain || !o->retire)
        return 0;
    s->owner = *o;
    s->stats.flow = flow;
    s->stats.state = VT_LSFG_UNSUPPORTED;

    if ((multiplier != 2 && multiplier != 3) || !vt_agc_pack_bytes(flow) || !o->reserve || !o->release || !o->clear_work || !o->queue ||
        !o->queue->prepare || !o->queue->wait_marker || !o->in_time)
        return 1;

    s->stats.state = VT_LSFG_BAD_PACK;
    if (!vt_graph_open(&s->recorder, flow, pack, bytes, o->sha256, multiplier - 1))
        return 1;
    s->stats.state = VT_LSFG_NO_MEMORY;
    if (o->reserve(o->user, s->recorder.graph.fixed_bytes, s->recorder.graph.images_bytes,
                   s->recorder.graph.address32_hi, multiplier - 1, &s->memory) != 1)
        return 1;
    /* Keep the initial work-image clear and table setup out of the
     * interval between the first real flip and its midpoint. */
    if (!memory_ok(s) || !place_graph(s)) {
        o->release(o->user, &s->memory);
        return 1;
    }
    s->reserved = s->enabled = 1;
    s->stats.state = VT_LSFG_READY;
    return 1;
}

static void report(const struct vt_agc_stream *s)
{
    if (s->owner.status) *s->owner.status = s->stats;
}

int vt_agc_open(struct vt_agc_stream *s, uint32_t flow, unsigned multiplier,
                const struct vt_agc_owner *o, const void *pack, size_t bytes)
{
    if (!open_stream(s, flow, multiplier, o, pack, bytes)) return 0;
    report(s);
    return 1;
}

static int present(struct vt_agc_stream *s, const struct ng_image *mid)
{
    uint64_t tag = s->owner.present_and_wait(s->owner.user, &s->current, mid);
    if (tag <= s->tag) return 0;
    s->tag = tag;
    ++s->stats.flips;
    return 1;
}

/* A failed wait can leave commands in flight. Keep all leases until drained. */
static int settle(struct vt_agc_stream *s)
{
    return s->owner.drain(s->owner.user, 0) == 1 ? 0 : -1;
}

static int execute(struct vt_agc_stream *s, int seed)
{
    struct vt_agc_memory *m = &s->memory;
    struct vt_graph *r = &s->recorder;
    const struct ng_image *newer = &s->current.image;
    size_t words = vt_graph_record(r, seed ? newer : &s->previous.image, newer, m->outputs,
                                   m->commands, VT_AGC_WORDS - NG_DONE_WORDS);
    if (!words) return 0;
    enum vt_agc_submit_result result = vt_agc_submit(s->owner.queue, m, words);
    if (result == VT_AGC_SUBMIT_UNCERTAIN && settle(s) < 0) return -1;
    int complete = result == VT_AGC_SUBMIT_COMPLETE;
    vt_graph_finish(r, complete);
    return complete;
}

static int generate(struct vt_agc_stream *s, int *history_ready)
{
    const struct vt_agc_owner *o = &s->owner;
    if (o->in_time(o->user, &s->current, 0) != 1) {
        ++s->stats.late_before_gpu;
        return 0;
    }
    int done = execute(s, 0);
    if (done != 1) return done;
    *history_ready = 1;
    for (unsigned i = 0; i < s->recorder.graph.slots; ++i) {
        if (o->in_time(o->user, &s->current, i) != 1) {
            ++s->stats.late_after_gpu;
            return (int)i;
        }
        if (!present(s, &s->memory.outputs[i])) {
            *history_ready = 0;
            return settle(s) < 0 ? -1 : (int)i;
        }
        ++s->stats.added;
    }
    return (int)s->recorder.graph.slots;
}

enum vt_agc_result vt_agc_push(struct vt_agc_stream *s, const struct vt_agc_frame *f, int cut)
{
    if (!s || !f || !s->owner.present_and_wait || s->stats.state == VT_LSFG_DRAINING ||
        !f->lease || (s->held && f->lease == s->previous.lease))
        return VT_AGC_INVALID;
    s->current = *f;
    s->pending = 1;
    const struct vt_agc_frame *a = &s->previous;

    int usable = s->enabled && f->session && f->sdr_ready == 1 &&
        image_ok(&s->memory, &f->image) &&
        separate(f->image.address, f->image.bytes, s->owner.queue->marker_gpu, 8) &&
        separate(f->image.address, f->image.bytes, (uintptr_t)s->memory.commands,
                 VT_AGC_WORDS * sizeof(uint32_t)) &&
        (!s->held || separate(f->image.address, f->image.bytes, a->image.address, a->image.bytes));
    for (unsigned i = 0; usable && i < s->recorder.graph.slots; ++i) {
        const struct ng_image *out = s->memory.outputs + i;
        usable = separate(f->image.address, f->image.bytes, out->address, out->bytes);
    }
    int adjacent = usable && s->seeded && !cut && f->session == a->session &&
        a->sequence != UINT64_MAX && f->sequence == a->sequence + 1;
    /* Complete the initial real-only pass before starting A's display
     * interval. Otherwise the seed and the first pair share one vblank
     * budget, which can cause a permanent seed / missed deadline loop. */
    int seeded = 0;
    if (usable && !adjacent && (!s->held || place_graph(s))) {
        s->seeded = 0;
        seeded = execute(s, 1);
        if (seeded < 0) goto blocked;
    }
    int history_ready = 0;
    int generated = adjacent ? generate(s, &history_ready) : 0;
    if (generated < 0 || !present(s, NULL)) goto blocked;

    /* Only a confirmed replacement can release the previous real slot.
     * Do not retry GPU work in a frame that already missed its deadline. */
    enum vt_agc_result result = VT_AGC_DIRECT;
    s->seeded = seeded || history_ready;
    if (generated && (unsigned)generated == s->recorder.graph.slots) {
        ++s->stats.pairs;
        s->stats.state = VT_LSFG_ACTIVE;
        result = generated == 2 ? VT_AGC_X3 : VT_AGC_X2;
    } else if (generated) {
        ++s->stats.partial;
        s->stats.state = VT_LSFG_FALLBACK;
        result = VT_AGC_PARTIAL;
    } else if (seeded) {
        s->stats.state = VT_LSFG_SEEDED;
        if (!s->held) result = VT_AGC_SEED;
    } else if (s->enabled) {
        s->stats.state = usable ? VT_LSFG_FALLBACK : VT_LSFG_UNSUPPORTED;
    }
    if (result == VT_AGC_DIRECT) ++s->stats.direct;
    if (s->held) s->owner.retire(s->owner.user, a);
    s->previous = s->current;
    s->held = 1;
    s->pending = 0;
    report(s);
    return result;

blocked:
    s->stats.state = VT_LSFG_DRAINING;
    report(s);
    return VT_AGC_BLOCKED;
}

int vt_agc_close(struct vt_agc_stream *s)
{
    if (!s) return 0;
    struct vt_agc_owner *o = &s->owner;
    if (!o->present_and_wait) return 1;
    if (o->drain(o->user, 1) != 1) {
        s->stats.state = VT_LSFG_DRAINING;
        report(s);
        return 0;
    }
    if (s->held) o->retire(o->user, &s->previous);
    if (s->pending) o->retire(o->user, &s->current);
    if (s->reserved) o->release(o->user, &s->memory);
    if (o->status) *o->status = (struct vt_lsfg_stats){0};
    memset(s, 0, sizeof *s);
    return 1;
}
