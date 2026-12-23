/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "graph.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct vt_graph recorder;
static _Alignas(16) uint8_t pack[434172];
static uint32_t commands[65536];

static int bad_digest(const void *data, size_t bytes, uint8_t out[32])
{
    assert(data == pack && bytes);
    memset(out, 0, 32);
    return 1;
}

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

static void verify_pack(unsigned flow, unsigned slots)
{
    struct vt_graph *r = &recorder;
    struct ng_graph *g = &r->graph;
    memset(r, 0, sizeof *r);
    size_t bytes = vt_agc_pack_bytes(flow);
    assert(!vt_graph_open(r, flow == 33 ? 25 : 33, pack, bytes, digest, slots));
    assert(vt_graph_open(r, flow, pack, bytes, digest, slots));
    assert(!vt_graph_open(r, flow, pack, bytes, digest, slots));
    uint64_t fixed = ((uint64_t)g->address32_hi << 32) + 0x100000;
    uint64_t work = 0x1000000000ull;
    uint8_t *cpu = malloc(g->fixed_bytes);
    assert(cpu && !vt_graph_place(r, cpu, fixed, work + 1));
    assert(vt_graph_place(r, cpu, fixed, work));
    struct ng_image images[4];
    for (unsigned i = 0; i < 4; i++) {
        assert(!ng_image_tiled(images+i, NG_FMT_RGBA8, 3840, 2160));
        images[i].address = 0x2000000000ull + ((uint64_t)i << 32);
    }
    for (unsigned i = 0; i < 4; ++i) {
        struct ng_image *newer = images + (i & 1);
        struct ng_image *older = i ? images + 1 - (i & 1) : newer;
        assert(!vt_graph_record(r, older, newer, images+2, commands, 1));
        assert(g->frames == i);
        size_t words = vt_graph_record(r, older, newer, images+2, commands, 65536);
        assert(words && words <= 65536 && r->pending);
        assert(g->frame_real == (flow == 50 ? 332u : 300u));
        assert(g->frame_added == 1 && g->state == 1 - (i & 1));
        assert(ng_graph_adds(g) == (i ? slots : 0));
        for (unsigned j = 0; j < ng_graph_adds(g); ++j) {
            size_t at = g->ring_at + g->ring_step * g->place + j * g->block_step;
            float phase;
            memcpy(&phase, cpu + at + g->pack->phase_at, sizeof phase);
            assert(phase == (float)(j+1)/(slots+1));
        }
        assert(!vt_graph_record(r, older, newer, images+2, commands, 65536));
        assert(!vt_graph_place(r, cpu, fixed, work));
        assert(vt_graph_finish(r, i < 3));
        assert(!vt_graph_finish(r, 1));
    }
    assert(!r->cpu && vt_graph_place(r, cpu, fixed, work));
    assert(!g->frames && !ng_graph_adds(g));
    printf("Flow %u X%u fixed=%llu work=%llu\n", flow, slots+1,
           (unsigned long long)g->fixed_bytes, (unsigned long long)g->images_bytes);
    free(cpu);
}
#endif

int main(int argc, char **argv)
{
    assert(vt_agc_pack_bytes(25) == 429580 && vt_agc_pack_bytes(33) == 429580);
    assert(vt_agc_pack_bytes(50) == 434172 && !vt_agc_pack_bytes(0));
    assert(!vt_graph_open(&recorder, 50, pack, sizeof pack, bad_digest, 1));
    assert(!vt_graph_open(&recorder, 50, pack, sizeof pack, bad_digest, 3));
    assert(!vt_graph_finish(&recorder, 1));
    assert(!vt_graph_place(&recorder, pack, 1, 1));
    assert(ng_graph_check(pack, sizeof pack) == -1);
    struct ng_image image;
    assert(!ng_image_tiled(&image, NG_FMT_RGBA8, 3840, 2160));
    assert(image.bytes == 33423360);
#ifdef VT_PRIVATE_PACK
    assert(argc == 3);
    unsigned flow = (unsigned)strtoul(argv[1], NULL, 10);
    size_t bytes = vt_agc_pack_bytes(flow);
    FILE *f = fopen(argv[2],"rb");
    assert(bytes && f && fread(pack,1,bytes,f) == bytes && fgetc(f) == EOF && !ferror(f));
    fclose(f);
    verify_pack(flow, 1);
    verify_pack(flow, 2);
#else
    (void)argc; (void)argv; (void)commands;
#endif
    puts("LSFG graph checks passed");
}
