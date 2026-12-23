/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "graph.h"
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
    { 50, 434172, {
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

int vt_graph_open(struct vt_graph *r, unsigned flow, const void *pack, size_t bytes,
                  vt_pack_digest digest, unsigned slots)
{
    const struct profile *p = profile_for(flow);
    uint8_t hash[32];
    if (!r || r->graph.pack || !p || !pack || ((uintptr_t)pack & 15) ||
        bytes != p->bytes || !digest || slots < 1 || slots > 2 ||
        digest(pack, bytes, hash) != 1 || memcmp(hash, p->digest, sizeof hash))
        return 0;
    if (ng_graph_open(&r->graph, pack, bytes, 3840, 2160, slots, 2,
                      flow == 33 ? 16384 : 65536)) {
        memset(r, 0, sizeof *r);
        return 0;
    }
    return 1;
}

int vt_graph_place(struct vt_graph *r, uint8_t *cpu, uint64_t fixed, uint64_t work)
{
    if (!r || !r->graph.pack || r->pending || !cpu || ((uintptr_t)cpu & 3) ||
        !fixed || !work || ng_graph_place(&r->graph, cpu, fixed, work))
        return 0;
    r->cpu = cpu;
    r->gpu = fixed;
    return 1;
}

size_t vt_graph_record(struct vt_graph *r, const struct ng_image *older,
                       const struct ng_image *newer, const struct ng_image *outputs,
                       uint32_t *commands, size_t capacity)
{
    if (!r || !r->cpu || r->pending || !older || !newer || !outputs || !commands ||
        capacity > SIZE_MAX / sizeof *commands)
        return 0;
    struct ng_graph *g = &r->graph;
    unsigned bank = (g->state + g->pack->states - 1) % g->pack->states;
    unsigned adds = g->frames ? g->slots : 0;
    size_t words = ng_graph_list_words(g, g->list_of[NGP_REAL][bank], 1);
    words += adds * ng_graph_list_words(g, g->list_of[NGP_ADDED_LIST][bank], 1);
    if (words > capacity) return 0;

    const float phases[] = {1.f / (g->slots + 1), 2.f / (g->slots + 1)};
    /* REAL finishes with scratch before the first ADDED overwrites it. */
    struct ng_graph_io io = {newer, older, outputs, outputs, phases, g->slots};
    uint32_t count = ng_graph_frame(g, r->cpu, r->gpu, &io);
    if (!count) return 0;
    struct ng_words out = {commands, commands + capacity, 0};
    for (uint32_t i = 0; i < count; ++i)
        if (ng_graph_emit(g, r->gpu, i, &out, 1)) goto invalidate;
    if (out.overflow || (size_t)(out.at - commands) != words || ng_graph_adds(g) != adds)
        goto invalidate;
    r->pending = 1;
    return words;
invalidate:
    r->cpu = NULL;
    return 0;
}

int vt_graph_finish(struct vt_graph *r, int completed)
{
    if (!r || !r->pending) return 0;
    r->pending = 0;
    if (!completed) r->cpu = NULL;
    return 1;
}
