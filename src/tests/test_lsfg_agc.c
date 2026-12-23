/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Real private pack and native graph recording. Synthetic GPU addresses,
 * fence and display events. No submission of these words to any device. */
#include "submit.h"
#include "web.h"
#include <ps5platform/agc.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef VT_PRIVATE_PACK
extern char *SHA256Data(const uint8_t *, size_t, char *);
static int digest(const void *data, size_t size, uint8_t out[32])
{
    char hex[65];
    if (!SHA256Data(data, size, hex)) return 0;
    for (unsigned i = 0; i < 32; ++i)
        if (sscanf(hex + 2*i, "%2hhx", &out[i]) != 1) return 0;
    return 1;
}

#else
static int digest(const void *data, size_t size, uint8_t out[32])
{
    (void)data;
    (void)size;
    (void)out;
    return 0;
}
#endif

static struct vt_agc_stream s;
static uint8_t pack[VT_AGC_PACK_MAX] __attribute__((aligned(16)));
static uint32_t flow, multiplier = 2;
static size_t bytes;
static struct vt_agc_frame f[3];
static unsigned clears, submits, retires, releases, drains, tag, waits;
static char trace[64];
static enum { OK, OOM, OVERLAP, CLEAR_FAIL, LATE, LATE_GPU, PREPARE_FAIL, TIMEOUT, LOST_MID, LOST_REAL, LATE_SECOND, LOST_SECOND, ALIAS_OUTPUTS } fault;
static int busy;

static int reserve(void *u, size_t fixed, size_t work, uint32_t high, unsigned slots, struct vt_agc_memory *m)
{
    assert(u == &s);
    if (fault == OOM) return 0;
    m->fixed_cpu = calloc(1, fixed);
    m->fixed_gpu = ((uint64_t)high<<32) + 0x100000;
    m->fixed_bytes = fixed;
    m->work_gpu = 0x1000000000ull;
    m->work_bytes = work;
    m->capacity = VT_AGC_WORDS;
    m->commands = calloc(m->capacity, sizeof(uint32_t));
    assert(slots == multiplier - 1);
    m->outputs[1] = m->outputs[0] = f[0].image;
    m->outputs[1].address = fault == ALIAS_OUTPUTS ? 0x2400000000ull : 0x2600000000ull;
    m->outputs[0].address = fault == OVERLAP ? m->work_gpu : 0x2400000000ull;
    assert(m->fixed_cpu && m->commands);
    return 1;
}
static void release(void *u, struct vt_agc_memory *m)
{
    assert(u == &s && !busy);
    free(m->fixed_cpu);
    free(m->commands);
    releases++;
}
static int clear(void *u, const struct vt_agc_memory *m)
{
    assert(u == &s && m->work_bytes && !busy);
    clears++;
    return fault != CLEAR_FAIL;
}
static struct vt_lsfg_stats snapshot;
static int prepared;
static int prepare(void *u, const struct vt_agc_memory *m, size_t words)
{
    assert(u == &s && !prepared && words > NG_DONE_WORDS && words <= m->capacity && clears);
    assert(ng_graph_adds(&s.recorder.graph) == (s.seeded ? multiplier - 1 : 0));
    if (fault == PREPARE_FAIL) return 0;
    prepared = 1;
    return 1;
}
static int wait_marker(void *u, uint32_t ticket)
{
    assert(u == &s && ticket && !prepared);
    return fault != TIMEOUT;
}
static struct vt_agc_queue queue = {&s, 0x2500000000ull, 0, prepare, wait_marker};

/* Simulated platform exports. No actual GPU submission on the host. */
int32_t sceAgcDriverSubmitDcb(struct ps5_agc_submit_description *d)
{
    assert(prepared && !d->flag && d->words == s.memory.commands);
    const uint32_t *end = s.memory.commands + d->word_count - NG_DONE_WORDS;
    assert(end[3] == (uint32_t)queue.marker_gpu && end[4] == queue.marker_gpu >> 32);
    assert(end[5] == queue.ticket);
    submits++;
    return 0;
}
int32_t sceAgcSuspendPoint(void)
{
    assert(prepared);
    prepared = 0;
    return 0;
}
static int in_time(void *u, const struct vt_agc_frame *b, unsigned slot)
{
    assert(u == &s && b->sdr_ready);
    assert(slot < multiplier - 1);
    waits++;
    if (slot && fault == LATE_SECOND) return 0;
    return fault != LATE && !(fault == LATE_GPU && waits == 2);
}
static uint64_t display(void *u, const struct vt_agc_frame *b, const struct ng_image *mid)
{
    assert(u == &s && tag < sizeof trace - 1);
    if (mid) {
        assert(submits >= 2 && waits >= 2);
        assert(mid == s.memory.outputs || (multiplier == 3 && mid == s.memory.outputs+1));
        if (fault == LOST_SECOND && mid == s.memory.outputs+1) return tag;
        if (fault == LOST_MID) return tag;
    } else if (fault == LOST_REAL) return 0;
    trace[tag++] = mid ? (mid == s.memory.outputs ? 'M' : 'N') : (char)('A' + b->sequence);
    return tag;
}
static int drain(void *u, int ending)
{
    assert(u == &s && (ending == 0 || ending == 1));
    drains++;
    return !busy;
}
static void retire(void *u, const struct vt_agc_frame *frame)
{
    assert(u == &s && frame->lease && !busy);
    retires++;
}
static const struct vt_agc_owner owner = {
    &s, digest, reserve, release, clear, &queue, in_time, display, drain, retire, &snapshot
};
static void start(int failure)
{
    fault = failure;
    clears = submits = retires = releases = drains = tag = waits = 0;
    memset(trace, 0, sizeof trace);
    assert(vt_agc_open(&s, flow, multiplier, &owner, pack, bytes));
    assert(!vt_agc_open(&s, flow, multiplier, &owner, pack, bytes));
}
static void seed(void)
{
    start(OK);
    assert(s.stats.state == VT_LSFG_READY);
    assert(vt_agc_push(&s, f, 0) == VT_AGC_SEED);
    assert(submits == 1 && clears == 1 && tag == 1 && !retires);
}

static void check_work_layout(void)
{
    const struct ng_graph *g = &s.recorder.graph;
    const uint32_t align = flow == 33 ? VT_FLOW33_LINEAR_ALIGN : VT_AGC_ALIGN;
    uint64_t end = s.memory.work_gpu;
    unsigned count = 0;
    assert(g->image_align == align && g->images_gpu == end);
    for (unsigned i = 0; i < g->pack->image_count; ++i) {
        if (g->images[i].role != NGP_WORK) continue;
        struct ng_image image;
        assert(!ng_graph_image(g, i, &image));
        assert(image.layout == NG_LINEAR && image.bytes && !(image.address % align));
        assert(image.address >= end);
        end = image.address + image.bytes;
        assert(end > image.address && end <= s.memory.work_gpu + s.memory.work_bytes);
        ++count;
    }
    assert(count && count == g->work_images);
    if (flow == 33) assert(count == 227 && g->images_bytes == 23871488);
}

int main(int argc, char **argv)
{
    #ifdef VT_PRIVATE_PACK
    assert(argc == 3);
    flow = (uint32_t)strtoul(argv[1], NULL, 10);
    bytes = vt_agc_pack_bytes(flow);
    assert(bytes && bytes <= sizeof pack);
    FILE *in = fopen(argv[2],"rb");
    assert(in && fread(pack,1,bytes,in) == bytes && fgetc(in) == EOF && !ferror(in));
    fclose(in);
    #else
    (void)argc;
    (void)argv;
    flow = 33;
    bytes = vt_agc_pack_bytes(flow);
    #endif
    for (unsigned i=0; i<3; ++i) {
        assert(!ng_image_tiled(&f[i].image,NG_FMT_RGBA8,3840,2160));
        f[i].image.address = 0x2000000000ull + ((uint64_t)i<<32);
        f[i].session = 1;
        f[i].sequence = i;
        f[i].sdr_ready = 1;
        f[i].lease = &f[i];
    }
    static struct vt_state web;
    web.cfg.lsfg_flow = flow;
    web.cfg.lsfg_multiplier = multiplier;
    assert(!vt_renderer_open(&web, &s, &owner, pack, bytes));
    web.cfg.fg_engine = 1;
    assert(vt_renderer_open(&web, &s, &owner, pack, bytes));
    assert(web.renderer == &s && web.renderer_session == 1);
    assert(!vt_renderer_open(&web, &s, &owner, pack, bytes));
    web.cfg.fg_engine = 0;
    #ifdef VT_PRIVATE_PACK
    assert(vt_agc_push(&s,f,0) == VT_AGC_SEED);
    #else
    assert(vt_agc_push(&s,f,0) == VT_AGC_DIRECT);
    #endif
    busy = 1;
    assert(!vt_renderer_close(&web, &s) && web.renderer == &s);
    busy = 0;
    assert(vt_renderer_close(&web, &s) && !web.renderer);
    assert(!vt_agc_pack_bytes(32));
    assert(!vt_agc_open(&s, flow, multiplier, NULL, pack, bytes));
    assert(vt_agc_open(&s, 32, multiplier, &owner, pack, bytes));
    assert(snapshot.state == VT_LSFG_UNSUPPORTED && vt_agc_close(&s));
    assert(vt_agc_open(&s, flow, multiplier, &owner, pack, bytes - 1));
    assert(snapshot.state == VT_LSFG_BAD_PACK && vt_agc_close(&s));
    assert(vt_agc_open(&s, flow == 33 ? 25 : 33, multiplier, &owner, pack, bytes));
    assert(snapshot.state == VT_LSFG_BAD_PACK && vt_agc_close(&s));
    pack[80] ^= 1;
    start(OK);
    assert(s.stats.state == VT_LSFG_BAD_PACK && vt_agc_push(&s,f,0) == VT_AGC_DIRECT);
    assert(!submits && vt_agc_close(&s));
    pack[80] ^= 1;
#ifndef VT_PRIVATE_PACK
    /* Exercise the full direct path on a clean checkout without a shader pack. */
    multiplier = 3;
    start(OK);
    assert(snapshot.state == VT_LSFG_BAD_PACK);
    assert(vt_agc_push(&s,f,0) == VT_AGC_DIRECT);
    assert(vt_agc_push(&s,f+1,0) == VT_AGC_DIRECT);
    assert(snapshot.direct == 2 && snapshot.flips == 2 && !snapshot.added && !snapshot.pairs);
    assert(!submits && !releases && retires == 1 && !strcmp(trace, "AB"));
    busy = 1;
    assert(!vt_agc_close(&s) && snapshot.state == VT_LSFG_DRAINING);
    busy = 0;
    assert(vt_agc_close(&s) && retires == 2);
    puts("LSFG direct fallback checks passed");
    return 0;
#endif
    for (int i=OOM; i<=CLEAR_FAIL; ++i) {
        start(i);
        assert(s.stats.state == VT_LSFG_NO_MEMORY);
        assert(vt_agc_push(&s,f,0) == VT_AGC_DIRECT && vt_agc_close(&s));
        assert(!submits && releases == (i != OOM));
    }
    start(OK);
    assert(clears == 1 && !submits && !tag);
    check_work_layout();
    struct vt_agc_frame invalid = f[0];
    invalid.lease = NULL;
    assert(vt_agc_push(&s, &invalid, 0) == VT_AGC_INVALID);
    assert(!s.held && !s.pending && !tag && !submits && !retires);
    assert(vt_agc_push(&s, f, 0) == VT_AGC_SEED);
    invalid = f[1];
    invalid.lease = f[0].lease;
    assert(vt_agc_push(&s, &invalid, 0) == VT_AGC_INVALID);
    assert(s.held && s.seeded && !s.pending && s.current.sequence == f[0].sequence);
    assert(!waits && !drains && !retires && tag == 1 && submits == 1 && clears == 1);
    assert(vt_agc_push(&s, f+1, 0) == VT_AGC_X2 && retires == 1);
    assert(!strcmp(trace,"AMB") && vt_agc_close(&s) && retires == 2);

    seed();
    assert(snapshot.flow == flow && s.recorder.cpu && !s.recorder.pending);
    printf("Flow %u fixed=%zu work=%zu output=%llu bytes\n",flow, s.memory.fixed_bytes,
           s.memory.work_bytes,(unsigned long long)s.memory.outputs[0].bytes);
    assert(vt_agc_push(&s,f+1,0) == VT_AGC_X2 && retires == 1);
    assert(vt_agc_push(&s,f+2,0) == VT_AGC_X2 && retires == 2);
    assert(snapshot.state == VT_LSFG_ACTIVE && snapshot.pairs == 2 && snapshot.flips == 5);
    assert(!strcmp(trace,"AMBMC") && s.stats.pairs == 2 && submits == 3);
    assert(vt_agc_push(&s,f,1) == VT_AGC_DIRECT && clears == 2);
    assert(vt_agc_push(&s,f+1,0) == VT_AGC_X2 && !strcmp(trace,"AMBMCAMB"));
    assert(vt_agc_close(&s) && releases == 1 && retires == 5);

    assert(snapshot.state == VT_LSFG_NO_OWNER && !snapshot.pairs);
    for (int i=LATE; i<=LOST_MID; ++i) {
        seed();
        fault = i;
        assert(vt_agc_push(&s,f+1,0) == VT_AGC_DIRECT);
        assert(!strcmp(trace,"AB") && !s.stats.pairs && s.stats.direct == 1);
        assert(snapshot.late_before_gpu == (unsigned)(i == LATE));
        assert(snapshot.late_after_gpu == (unsigned)(i == LATE_GPU));
        assert(submits == (i == LATE || i == PREPARE_FAIL ? 1u : 2u));
        assert(drains == (i == TIMEOUT || i == LOST_MID));
        fault = OK;
        if (i == LATE_GPU) {
            assert(vt_agc_push(&s,f+2,0) == VT_AGC_X2 && clears == 1);
            assert(!strcmp(trace,"ABMC") && s.stats.pairs == 1);
        } else {
            assert(vt_agc_push(&s,f+2,0) == VT_AGC_DIRECT && clears == 2);
        }
        assert(vt_agc_close(&s));
    }
    for (int i=0; i<8; ++i) {
        seed();
        struct vt_agc_frame b = f[1];
        switch (i) {
        case 0: b.sequence++; break;
        case 1: b.session++; break;
        case 2: b.sdr_ready = 0; break;
        case 3: b.image.width = 1920; break;
        case 4: b.image.address = s.memory.outputs[0].address; break;
        case 5: b.image.address = s.memory.work_gpu; break;
        case 6: b.image.address = queue.marker_gpu; break;
        case 7: b.image.address = f[0].image.address; break;
        }
        assert(vt_agc_push(&s,&b,0) == VT_AGC_DIRECT && !s.stats.pairs);
        assert(submits == (i<2 ? 2u : 1u) && vt_agc_close(&s));
    }
    for (int i=TIMEOUT; i<=LOST_REAL; ++i) {
        seed();
        fault = i;
        busy = 1;
        assert(vt_agc_push(&s,f+1,0) == VT_AGC_BLOCKED && !s.stats.pairs);
        assert(s.recorder.pending == (unsigned)(i == TIMEOUT));
        assert(vt_agc_push(&s,f+2,0) == VT_AGC_INVALID);
        assert(!vt_agc_close(&s) && !retires && !releases);
        busy = 0;
        assert(vt_agc_close(&s) && retires == 2 && releases == 1);
    }
    multiplier = 3;
    start(ALIAS_OUTPUTS);
    assert(snapshot.state == VT_LSFG_NO_MEMORY && releases == 1 && vt_agc_close(&s));
    seed();
    assert(vt_agc_push(&s,f+1,0) == VT_AGC_X3);
    assert(vt_agc_push(&s,f+2,0) == VT_AGC_X3);
    assert(!strcmp(trace,"AMNBMNC") && submits == 3 && snapshot.flips == 7);
    assert(snapshot.added == 4 && snapshot.pairs == 2 && vt_agc_close(&s));
    for (int i = LATE_SECOND; i <= LOST_SECOND; ++i) {
        seed();
        fault = i;
        assert(vt_agc_push(&s,f+1,0) == VT_AGC_PARTIAL);
        assert(!strcmp(trace,"AMB") && snapshot.partial == 1 && !snapshot.pairs);
        assert(snapshot.added == 1 && drains == (unsigned)(i == LOST_SECOND));
        fault = OK;
        assert(vt_agc_push(&s,f+2,0) == (i == LATE_SECOND ? VT_AGC_X3 : VT_AGC_DIRECT));
        assert(vt_agc_close(&s));
    }
    seed();
    fault = LOST_SECOND;
    busy = 1;
    assert(vt_agc_push(&s,f+1,0) == VT_AGC_BLOCKED);
    assert(!vt_agc_close(&s) && !retires && !releases);
    busy = 0;
    assert(vt_agc_close(&s) && retires == 2 && releases == 1);
    puts("AGC X2/X3 recording passed with simulated GPU completion and display");
}
