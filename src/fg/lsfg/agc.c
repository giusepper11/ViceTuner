/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "submit.h"
#include <string.h>

/* Exact NGP1 variants from the local LSFG 4 kit's packs.sha256. */
struct profile {
    uint32_t flow;
    size_t bytes;
    uint8_t digest[32];
};
static const struct profile profiles[] = {
    { 25, 429580, {
        0xfc,0x3b,0xd9,0x49,0x1d,0xc2,0x21,0x51,0xfa,0xb0,0xc4,0xb1,0x19,0x05,0x67,0xc4,
        0x45,0xbd,0x34,0x66,0x69,0xed,0xc6,0xae,0x3c,0x35,0x5e,0x52,0xae,0xe9,0xf7,0x0a,
    } },
    { 33, 429580, {
        0x22,0x08,0xc5,0x28,0xf2,0xa3,0xac,0x5a,0xb8,0xf5,0x7b,0xf0,0xb6,0xd6,0x09,0xa6,
        0x45,0xf1,0x2d,0xdc,0xd3,0xd4,0x58,0x56,0x0a,0x2a,0x09,0x8e,0xa6,0x94,0x60,0x3d,
    } },
    { 50, VT_AGC_PACK_MAX, {
        0x7c,0x1c,0xb4,0x6e,0xcb,0xb1,0x2c,0x69,0x51,0x4c,0xc6,0x3f,0x60,0x4b,0xc8,0x5f,
        0x57,0x87,0x4d,0xc9,0xd0,0x4c,0xfa,0x45,0x33,0x65,0x56,0xfa,0x05,0xdf,0x9a,0x80,
    } },
};

static const struct profile *profile_for(uint32_t flow)
{
    for (size_t i = 0; i < sizeof profiles / sizeof profiles[0]; ++i)
        if (profiles[i].flow == flow) return profiles + i;
    return NULL;
}

size_t vt_agc_pack_bytes(uint32_t flow)
{
    const struct profile *p = profile_for(flow);
    return p ? p->bytes : 0;
}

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
    return range(commands, bytes, sizeof(uint32_t)) &&
           separate(commands, bytes, marker, 8) &&
           separate(commands, bytes, m->fixed_gpu, m->fixed_bytes) &&
           separate(commands, bytes, (uintptr_t)m->fixed_cpu, m->fixed_bytes) &&
           separate(commands, bytes, m->work_gpu, m->work_bytes) &&
           separate(commands, bytes, m->midpoint.address, m->midpoint.bytes) &&
           range(marker, 8, 8) &&
           separate(marker, 8, m->fixed_gpu, m->fixed_bytes) &&
           separate(marker, 8, m->work_gpu, m->work_bytes) &&
           separate(marker, 8, m->midpoint.address, m->midpoint.bytes) &&
           m->fixed_cpu && !((uintptr_t)m->fixed_cpu & 3u) && m->capacity >= VT_AGC_WORDS &&
           m->fixed_bytes >= s->recorder.graph.fixed_bytes && m->work_bytes >= s->recorder.graph.images_bytes &&
           range(m->fixed_gpu, m->fixed_bytes, 256) &&
           range(m->work_gpu, m->work_bytes, VT_AGC_ALIGN) &&
           separate(m->fixed_gpu, m->fixed_bytes, m->work_gpu, m->work_bytes) &&
           ng_graph_reach(&s->recorder.graph, m->fixed_gpu) && image_ok(m, &m->midpoint);
}

static int place_graph(struct vt_agc_stream *s)
{
    const struct vt_agc_memory *m = &s->memory;
    return native_reset(&s->recorder) &&
           s->owner.clear_work(s->owner.user, m) == 1 &&
           native_place(&s->recorder, m->fixed_cpu, m->fixed_gpu, m->work_gpu);
}

static int open_stream(struct vt_agc_stream *s, uint32_t flow,
                const struct vt_agc_owner *o, const void *pack, size_t bytes)
{
    if (!s || s->owner.present_and_wait ||
        !o || !o->present_and_wait || !o->drain || !o->retire)
        return 0;
    s->owner = *o;
    s->stats.flow = flow;
    s->stats.state = VT_LSFG_UNSUPPORTED;
    const struct profile *profile = profile_for(flow);
    if (!profile || !o->reserve || !o->release || !o->clear_work || !o->queue ||
        !o->queue->prepare || !o->queue->wait_marker || !o->in_time)
        return 1;
    uint8_t hash[32];
    s->stats.state = VT_LSFG_BAD_PACK;
    if (!pack || ((uintptr_t)pack & 15u) || bytes != profile->bytes || !o->sha256 ||
        o->sha256(pack, bytes, hash) != 1 || memcmp(hash, profile->digest, sizeof hash) ||
        !native_open(&s->recorder, pack, bytes, VT_AGC_WIDTH, VT_AGC_HEIGHT,
                     flow == 33 ? VT_FLOW33_LINEAR_ALIGN : VT_AGC_ALIGN))
        return 1;
    s->stats.state = VT_LSFG_NO_MEMORY;
    if (o->reserve(o->user, s->recorder.graph.fixed_bytes, s->recorder.graph.images_bytes,
                   s->recorder.graph.address32_hi, &s->memory) != 1)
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

int vt_agc_open(struct vt_agc_stream *s, uint32_t flow,
                const struct vt_agc_owner *o, const void *pack, size_t bytes)
{
    if (!open_stream(s, flow, o, pack, bytes)) return 0;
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
    struct native_recorder *r = &s->recorder;
    const struct vt_agc_frame *f = &s->current;
    size_t words;
    int generated;
    /* The real list finishes with scratch before the added list writes to it. */
    if (!native_record(r, f->session, f->sequence,
                       seed ? &f->image : &s->previous.image, &f->image,
                       &m->midpoint, &m->midpoint, m->commands,
                       VT_AGC_WORDS - NG_DONE_WORDS, &words, &generated))
        return 0;
    if (generated != !seed) {
        native_abandon(r);
        return 0;
    }
    enum vt_agc_submit_result result = vt_agc_submit(s->owner.queue, m, words);
    if (result == VT_AGC_SUBMIT_COMPLETE) return native_complete(r);
    if (result == VT_AGC_SUBMIT_UNCERTAIN && settle(s) < 0) return -1;
    native_abandon(r);
    return 0;
}

static int generate(struct vt_agc_stream *s, int *history_ready)
{
    const struct vt_agc_owner *o = &s->owner;
    if (o->in_time(o->user, &s->current) != 1) {
        ++s->stats.late_before_gpu;
        return 0;
    }
    int done = execute(s, 0);
    if (done != 1) return done;
    if (o->in_time(o->user, &s->current) != 1) {
        ++s->stats.late_after_gpu;
        /* The graph finished updating history. Only the flip was skipped. */
        *history_ready = 1;
        return 0;
    }
    return present(s, &s->memory.midpoint) ? 1 : settle(s);
}

enum vt_agc_result vt_agc_push(struct vt_agc_stream *s, const struct vt_agc_frame *f, int cut)
{
    if (!s || !f || !s->owner.present_and_wait || s->stats.state == VT_LSFG_DRAINING ||
        !f->lease || (s->held && f->lease == s->previous.lease))
        return VT_AGC_INVALID;
    s->current = *f;
    s->pending = 1;
    const struct vt_agc_frame *a = &s->previous;
    const struct ng_image *mid = &s->memory.midpoint;
    int usable = s->enabled && f->session && f->sdr_ready == 1 &&
        image_ok(&s->memory, &f->image) &&
        separate(f->image.address, f->image.bytes, s->owner.queue->marker_gpu, 8) &&
        separate(f->image.address, f->image.bytes, mid->address, mid->bytes) &&
        separate(f->image.address, f->image.bytes, (uintptr_t)s->memory.commands,
                 VT_AGC_WORDS * sizeof(uint32_t)) &&
        (!s->held || separate(f->image.address, f->image.bytes, a->image.address, a->image.bytes));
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
    s->seeded = seeded || generated || history_ready;
    if (generated) {
        ++s->stats.pairs;
        s->stats.state = VT_LSFG_ACTIVE;
        result = VT_AGC_X2;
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
