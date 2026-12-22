/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Run as a standalone test title with its own direct memory and VideoOut. */
#include "direct_ps5.h"
#include <libavutil/mem.h>
#include <libavutil/sha.h>
#include <ps5platform/agc.h>
#include <ps5platform/kernel.h>
#include <ps5platform/videoout.h>

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { A, B, MIDPOINT, BUFFER_COUNT };
enum { PAIRS = 30, VIDEO_SET = 0, SCANOUT_ALIGN = 0x200000, VIDEO_MEMORY = 3 };

struct flip_record {
    unsigned buffer;
    uint64_t tag, confirmed_us;
};

struct presenter {
    struct vt_direct images;
    struct vt_surface real[2], midpoint;
    struct vt_video output;
    struct flip_record flips[2 * PAIRS + 2];
    struct vt_video_pair pairs[PAIRS];
    unsigned center, samples;
    unsigned confirmed;
    int video;
    int registered;
};

static int digest(const void *data, size_t size, uint8_t out[32])
{
    struct AVSHA *sha = av_sha_alloc();
    if (!sha) return 0;
    int ok = av_sha_init(sha, 256) == 0;
    if (ok) {
        av_sha_update(sha, data, size);
        av_sha_final(sha, out);
    }
    av_free(sha);
    return ok;
}

static int ready(void *user, int index, uint64_t sequence, unsigned timeout_us)
{
    (void)user;
    (void)sequence;
    (void)timeout_us;
    /* This test writes both immutable inputs before the first presentation. */
    return index == A || index == B;
}

static void retire(void *user, int index, uint64_t sequence)
{
    (void)user;
    (void)index;
    (void)sequence;
}

static void shown(void *user, int index, uint64_t tag, uint64_t time_us)
{
    struct presenter *p = user;
    if (p->confirmed < sizeof p->flips / sizeof p->flips[0])
        p->flips[p->confirmed++] = (struct flip_record){
            index < 0 ? BUFFER_COUNT : (unsigned)index, tag, time_us
        };
}

static int setup(struct presenter *p)
{
    struct ng_image layout;
    if (ng_image_tiled(&layout, NG_FMT_RGBA8, VT_AGC_WIDTH, VT_AGC_HEIGHT)) return 0;
    size_t stride = round_up(layout.bytes, SCANOUT_ALIGN);
    if (!allocate(&p->images, BUFFER_COUNT * stride, SCANOUT_ALIGN, VIDEO_MEMORY, NULL))
        return 0;

    struct ps5_video_out_buffer buffers[BUFFER_COUNT] = {0};
    memset(p->images.address, 0, p->images.bytes);
    for (unsigned i = 0; i < BUFFER_COUNT; ++i)
        buffers[i].data = (uint8_t *)p->images.address + i * stride;
    for (unsigned i = A; i <= B; ++i) {
        uint32_t *pixels = buffers[i].data;
        p->real[i] = (struct vt_surface){(int)i, layout};
        p->real[i].image.address = (uintptr_t)pixels;
        unsigned left = VT_AGC_WIDTH / 2 - 128 + i * 48;
        unsigned top = VT_AGC_HEIGHT / 2 - 96;
        for (unsigned y = 0; y < VT_AGC_HEIGHT; ++y) {
            for (unsigned x = 0; x < VT_AGC_WIDTH; ++x) {
                int square = x >= left && x < left + 192 && y >= top && y < top + 192;
                uint32_t color = square ? 0xffffffffu : 0xff303030u;
                pixels[ng_tiled_offset(VT_AGC_WIDTH, x, y) / sizeof(*pixels)] = color;
            }
        }
    }
    publish(p->images.address, p->images.bytes);
    p->midpoint = (struct vt_surface){MIDPOINT, layout};
    p->midpoint.image.address = (uintptr_t)buffers[MIDPOINT].data;

    p->video = sceVideoOutOpen(PS5_VIDEO_OUT_USER_SYSTEM, 0, 0, NULL);
    if (p->video < 0 || sceVideoOutSetFlipRate(p->video, 0)) return 0;
    uint64_t attributes[PS5_VIDEO_OUT_ATTRIBUTE_BYTES / sizeof(uint64_t)] = {0};
    sceVideoOutSetBufferAttribute2(attributes, PS5_VIDEO_OUT_PIXEL_FORMAT_B8G8R8A8_SDR,
        PS5_VIDEO_OUT_TILING_64KB_R_X, VT_AGC_WIDTH, VT_AGC_HEIGHT, 0, 0, 0);
    p->registered = sceVideoOutRegisterBuffers2(p->video, VIDEO_SET, 0,
        buffers, BUFFER_COUNT, attributes, 0, NULL) == 0;
    return p->registered;
}

static int check_midpoint(struct presenter *p)
{
    unsigned first = VT_AGC_WIDTH, last = 0, samples = 0;
    const unsigned start = VT_AGC_WIDTH / 2 - 144;
    const unsigned end = VT_AGC_WIDTH / 2 + 128;
    const uint8_t *image = (const uint8_t *)(uintptr_t)p->midpoint.image.address;
    for (unsigned x = start; x < end; x += 4) {
        const uint8_t *pixel = image + ng_tiled_offset(VT_AGC_WIDTH, x, VT_AGC_HEIGHT / 2);
        publish(pixel, 1);
        uint32_t value = *(const volatile uint32_t *)(const void *)pixel;
        if ((value & 255u) < 192u) continue;
        if (!samples) first = x;
        last = x;
        ++samples;
    }
    unsigned center = (first + last) / 2;
    p->center = center;
    p->samples = samples;
    printf("midpoint_center_x=%u bright_samples=%u\n", center, samples);
    return samples >= 24 && center > VT_AGC_WIDTH / 2 - 28 && center < VT_AGC_WIDTH / 2 + 12;
}

static int exercise(struct presenter *p, uint32_t flow, const char *path)
{
    const struct vt_renderer renderer = {
        .user = p, .session = 1, .real = p->real, .count = 2, .mid = p->midpoint,
        .ready = ready, .retire = retire
    };
    if (!vt_video_open_file(&p->output, p->video, &renderer, flow, path, digest) ||
        p->output.presenter.stream.stats.state != VT_LSFG_READY) return 0;
    p->output.shown = shown;
    printf("pack=verified resolution=3840x2160 flow=%u mode=X2\n", flow);
    if (vt_video_frame(&p->output, A, 0, 0, 0) != VT_AGC_SEED) return 0;

    uint64_t run_start = 0;
    for (unsigned i = 1; i <= PAIRS; ++i) {
        if (vt_video_frame(&p->output, (int)(i % 2), i, 0, 0) != VT_AGC_X2) return 0;
        const struct vt_video_pair *pair = &p->output.pair;
        if (!pair->ticket || pair->current != i || pair->previous != i-1 ||
            pair->completed_us < pair->shown_us[0] || pair->completed_us > pair->shown_us[1] ||
            pair->tag[0] >= pair->tag[1] || pair->tag[1] >= pair->tag[2]) return 0;
        p->pairs[i-1] = *pair;
        if (i == 1) run_start = p->output.flip_us;
    }
    uint64_t duration = p->output.flip_us - run_start;
    printf("steady_us=%" PRIu64 " confirmed_flips=%u real_frames=%u generated=%u\n",
           duration, 2 * (PAIRS - 1), PAIRS - 1, p->output.presenter.stream.stats.pairs);
    for (unsigned i = 3; i < p->confirmed; ++i) {
        uint64_t interval = p->flips[i].confirmed_us - p->flips[i - 1].confirmed_us;
        if (interval < 12000u || interval > 22000u) return 0;
    }
    return p->output.presenter.stream.stats.pairs == PAIRS && p->output.presenter.stream.stats.flips == 2 * PAIRS + 1 &&
           duration >= 2u * (PAIRS - 1) * 15500u && duration <= 2u * (PAIRS - 1) * 17800u &&
           check_midpoint(p);
}

static int run(uint32_t flow, const char *path)
{
    size_t bytes = vt_agc_pack_bytes(flow);
    if (!bytes) {
        fputs("usage: lsfg-agc-ps5.elf [25|33|50 <local lsfg4.ngp>]\n", stderr);
        return 1;
    }
    static struct presenter p = {.video = -1};
    int passed = sceAgcInit(PS5_AGC_INIT_VERSION) == 0 && setup(&p) && exercise(&p, flow, path);
    struct vt_lsfg_stats stats = p.output.presenter.stream.stats;
    int drained = vt_video_close(&p.output);
    for (unsigned i = 0; i < p.confirmed; ++i) {
        const struct flip_record *event = &p.flips[i];
        printf("flip %c tag=%" PRIu64 " confirmed_us=%" PRIu64 "\n",
               "ABM-"[event->buffer], event->tag, event->confirmed_us);
    }
    if (!drained) fputs("AGC or VideoOut did not drain\n", stderr);
    int video_closed = drained;
    if (drained && p.video >= 0) {
        if (p.registered) sceVideoOutUnregisterBuffers(p.video, VIDEO_SET);
        video_closed = sceVideoOutClose(p.video) == 0;
    }
    if (video_closed) {
        free_direct(&p.images);
    }
    if (!passed)
        fprintf(stderr, "qualification failed: state=%u late_before=%u late_after=%u\n",
                (unsigned)stats.state, stats.late_before_gpu, stats.late_after_gpu);
    FILE *log = fopen("/data/openframe/vicetuner-probe.txt", "w");
    if (log) {
        fprintf(log, "input=synthetic flow=%u result=%s state=%u drained=%d closed=%d "
                "pairs=%u flips=%u late_before=%u late_after=%u center=%u samples=%u\n",
                flow, passed && video_closed ? "pass" : "fail", (unsigned)stats.state,
                drained, video_closed, stats.pairs, stats.flips, stats.late_before_gpu,
                stats.late_after_gpu, p.center, p.samples);
        for (unsigned i = 0; i < PAIRS && p.pairs[i].ticket; ++i) {
            const struct vt_video_pair *q = p.pairs + i;
            fprintf(log, "pair=%u ticket=%u tags=%" PRIu64 ",%" PRIu64 ",%" PRIu64
                    " a_us=%" PRIu64 " gpu_done_us=%" PRIu64 " m_us=%" PRIu64 " b_us=%" PRIu64 "\n",
                    i+1, q->ticket, q->tag[0], q->tag[1], q->tag[2], q->shown_us[0],
                    q->completed_us, q->shown_us[1], q->shown_us[2]);
        }
        fclose(log);
    }
    return passed && video_closed ? 0 : 1;
}

extern int sceSystemServiceLoadExec(const char *, const char *const []);

int main(int argc, char **argv)
{
    uint32_t flow = VT_VIDEO_FLOW;
    const char *path = NULL;
    if (argc > 1) {
        flow = 0;
        if (argc == 3) {
            path = argv[2];
            if (!strcmp(argv[1], "25")) flow = 25;
            if (!strcmp(argv[1], "33")) flow = 33;
            if (!strcmp(argv[1], "50")) flow = 50;
        }
    }
    printf("OpenFrame native graph %s\n", run(flow, path) ? "FAIL" : "PASS");
    fflush(NULL);
    /* Match the standalone OpenFrame title's system exit path. */
    sceSystemServiceLoadExec("exit", NULL);
    for (;;) usleep(250000);
}
