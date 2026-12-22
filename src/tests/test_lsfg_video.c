/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise the PS5 presenter with synthetic surfaces and platform stubs.
 * The graph records commands. No GPU or display executes them here. */
#define _GNU_SOURCE
#include "video_ps5.h"
#include "present_routing.h"
#include "frame_capture.h"
#include <ps5platform/agc.h>
#include <ps5platform/kernel.h>
#include <ps5platform/videoout.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct vt_video video;
static struct vt_video *device = &video;
static uint8_t pack[VT_AGC_PACK_MAX] __attribute__((aligned(16)));
static uint64_t last_tag = 87;
static int pending, refuse, flips[512], n, retired, submits, live;
static int64_t token;
static int fail_status, fail_real;
static unsigned observed;

/* Keep host allocation and sanitizer overhead out of deadline tests. */
static uint64_t time_us = 1000000;
static unsigned producer_us, gpu_us;
int clock_gettime(clockid_t id, struct timespec *t)
{
    assert(id == CLOCK_MONOTONIC);
    ++time_us;
    t->tv_sec = time_us / 1000000;
    t->tv_nsec = time_us % 1000000 * 1000;
    return 0;
}

int64_t sceKernelGetDirectMemorySize(void) { return 1ll << 30; }
int32_t sceKernelAllocateDirectMemory(int64_t lo, int64_t hi, size_t size,
                                      size_t alignment, int type, int64_t *physical)
{
    assert(!lo && hi >= (int64_t)size && !(size % alignment) && type == 12);
    *physical = ++token;
    ++live;
    return 0;
}
int32_t sceKernelMapDirectMemory(void **address, size_t size, int prot, int flags,
                                 int64_t physical, size_t alignment)
{
    assert(prot && !flags && physical && !(size % alignment));
    *address = aligned_alloc(alignment, size);
    assert(*address);
    return 0;
}
int32_t sceKernelMunmap(void *address, size_t size)
{
    assert(address && size);
    free(address);
    return 0;
}
int32_t sceKernelReleaseDirectMemory(int64_t id, size_t size)
{
    assert(id && size && live);
    --live;
    return 0;
}
int32_t sceAgcDriverSubmitDcb(struct ps5_agc_submit_description *d)
{
    assert(d->word_count > NG_DONE_WORDS && d->words == device->commands.address);
    const uint32_t *done = (const uint32_t *)d->words + d->word_count - NG_DONE_WORDS;
    assert(done[5] == device->queue.ticket);
    time_us += gpu_us;
    *(uint32_t *)(uintptr_t)device->queue.marker_gpu = done[5];
    submits++;
    return 0;
}
int32_t sceAgcSuspendPoint(void) { return 0; }

int sceVideoOutIsFlipPending(int32_t handle) { assert(handle == 7); return pending; }
int sceVideoOutGetFlipStatus(int32_t handle, uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS])
{
    assert(handle == 7);
    if (fail_status) return -1;
    status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = last_tag;
    return 0;
}
int sceVideoOutSubmitFlip(int32_t handle, int32_t index, uint32_t mode, int64_t tag)
{
    assert(handle == 7 && mode == PS5_VIDEO_OUT_FLIP_VSYNC && (uint64_t)tag == last_tag + 1);
    assert(n < (int)(sizeof flips / sizeof *flips));
    time_us += 16683 - time_us % 16683;
    flips[n++] = index;
    if (fail_real && index != 14) fail_status = 1;
    last_tag = tag;
    return 0;
}

extern char *SHA256Data(const uint8_t *, size_t, char *);
static int digest(const void *data, size_t size, uint8_t out[32])
{
    char hex[65];
    assert(SHA256Data(data, size, hex));
    for (unsigned i = 0; i < 32; ++i) assert(sscanf(hex + 2*i, "%2hhx", out+i) == 1);
    return 1;
}
static int ready(void *user, int index, uint64_t sequence, unsigned timeout)
{
    (void)sequence;
    assert(user == &video && index != 14 && timeout == FG_SCHED_STALL_US);
    time_us += producer_us;
    return !refuse;
}
static void retire(void *user, int index, uint64_t sequence)
{
    (void)sequence;
    assert(user == &video && n && index != flips[n-1]);
    retired++;
}

static void observe(void *user, const struct vt_video_pair *pair,
                    const struct ng_image *a, const struct ng_image *m,
                    const struct ng_image *b)
{
    const struct vt_agc_stream *s = &video.presenter.stream;
    assert(user == &video && s->pending && s->held && s->stats.state == VT_LSFG_ACTIVE);
    assert(pair->session == 23 && pair->previous + 1 == pair->current);
    assert(pair->ticket == video.queue.ticket && !video.pending_ticket);
    assert(pair->previous == s->previous.sequence && pair->current == s->current.sequence);
    assert(s->stats.pairs == ++observed);
    assert(a->address == s->previous.image.address && b->address == s->current.image.address);
    assert(m->address == video.presenter.renderer.mid.image.address);
    assert(pair->shown_us[0] < pair->completed_us && pair->completed_us < pair->shown_us[1]);
    assert(pair->shown_us[1] < pair->shown_us[2]);
    for (int i = 0; i < 3; ++i) {
        assert(pair->index[i] == flips[n-3+i]);
        assert(pair->tag[i] == last_tag - 2 + i);
    }
}

static int initialized(void *user) { return user == &video; }
static void snapshot(void *user, const struct vt_fg_renderer_status *status)
{
    *(struct vt_fg_renderer_status *)user = *status;
}

/* Run through the native graph recorder and presenter with only platform
 * calls simulated. A scripted X2 return would miss ownership regressions. */
static void title_pair(const struct vt_surface *slots, const char *path)
{
    static struct vt_fgt_output out;
    struct vt_fg_renderer_status status = {0};
    struct vt_fgt fg = {.backend = {.open_file = vt_video_open_file, .frame = vt_video_frame,
                                    .close = vt_video_close},
                        .sha256 = digest, .pack_path = path, .sink = {&status, snapshot}};
    struct vt_title_output t = {.user = &video, .ensure_agc = initialized, .wait_resolve = ready,
        .handle = 7, .idle = 1, .hz = 60, .session = 31, .real = slots, .count = 3, .mid = slots[3]};
    struct vt_final_color colors;
    struct vt_cap_queue q = {0};
    struct vt_route route = {0};
    device = &out.video;
    assert(vt_title_video_acquire(&out, &colors, &t));
    colors.capture = &q;
    out.enabled = out.requested = 1;
    vt_fgt_tick(&fg, &out);
    assert(status.available && status.session_state == VT_FG_SESSION_STARTING);
    int start = n;
    for (int i = 0; i < 3; ++i) {
        vt_route_present(&route, &fg, &colors, &out, slots[i].index, i+1, 0, time_us, 0);
        assert(vt_route_suppressed(&route, &out, i+1));
        vt_fgt_tick(&fg, &out);
        assert(status.pairs == (unsigned)i);
        assert(status.session_state == (i ? VT_FG_SESSION_ACTIVE : VT_FG_SESSION_STARTING));
    }
    const int expected[] = {9, 14, 6, 14, 11};
    assert(n == start + 5 && !memcmp(flips + start, expected, sizeof expected));
    struct vt_cap_meta meta;
    assert(vt_cap_pop_meta(&q, &meta) && meta.pair.current == 2 && !meta.sampled);
    assert(vt_cap_pop_meta(&q, &meta) && meta.pair.current == 3 && !q.count);
    vt_fgt_reset_output(&fg, &out);
    vt_fgt_tick(&fg, &out);
    assert(!live && !status.session && !colors.held && !colors.pending);
    device = &video;
    puts("Title route, native Flow 33 graph and simulated A-M-B-M-C presentation passed");
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    unsigned flow = (unsigned)strtoul(argv[1], NULL, 10);
    size_t bytes = vt_agc_pack_bytes(flow);
    FILE *file = fopen(argv[2],"rb");
    assert(file && bytes && fread(pack,1,bytes,file) == bytes && fgetc(file) == EOF);
    fclose(file);

    struct vt_surface slots[4] = {{.index=9},{.index=6},{.index=11},{.index=14}};
    for (int i = 0; i < 4; ++i) {
        assert(!ng_image_tiled(&slots[i].image, NG_FMT_RGBA8, 3840, 2160));
        slots[i].image.address = 0x2000000000ull + ((uint64_t)i << 32);
    }
    struct vt_renderer r = {&video, 23, slots, 3, slots[3], ready, retire};
    pending = 1;
    assert(!vt_video_open(&video, 7, &r, flow, pack, bytes, digest));
    pending = 0;
    r.mid.index = 9;
    assert(!vt_video_open(&video, 7, &r, flow, pack, bytes, digest));
    r.mid = slots[3];
    r.mid.image.address = slots[1].image.address + VT_AGC_ALIGN;
    assert(!vt_video_open(&video, 7, &r, flow, pack, bytes, digest));
    r.mid = slots[3];
    assert(vt_video_open(&video, 7, &r, flow, pack, bytes, digest) && live == 3);
    assert(video.presenter.stream.stats.state == VT_LSFG_READY);
    if (flow == 33) {
        size_t gpu_bytes = video.fixed.bytes + video.work.bytes + video.commands.bytes +
                           32u * 1024 * 1024;
        assert(gpu_bytes == 58392576 && gpu_bytes <= VT_FLOW33_GPU_BUDGET);
    }
    refuse = 1;
    assert(vt_video_frame(&video, 9, 31, 0, 0) == VT_AGC_INVALID);
    refuse = 0;
    assert(vt_video_frame(&video, 14, 31, 0, 0) == VT_AGC_INVALID);
    assert(!n && !submits);
    assert(vt_video_frame(&video, 9, 31, 0, 0) == VT_AGC_SEED);
    assert(vt_video_frame(&video, 9, 32, 0, 0) == VT_AGC_INVALID);
    assert(vt_video_frame(&video, 11, 31, 0, 0) == VT_AGC_INVALID);
    uint64_t first_us = video.flip_us;
    time_us += 3000;
    assert(vt_video_frame(&video, 11, 32, 0, UINT64_MAX) == VT_AGC_X2);
    assert(video.presenter.deadline_us == first_us + 15683);
    assert(flips[0] == 9 && flips[1] == 14 && flips[2] == 11 && retired == 1);
    assert(video.presenter.pace.real_flips == 2 && submits == 2);
    assert(vt_video_frame(&video, 6, 33, 0, 1) == VT_AGC_DIRECT);
    assert(video.presenter.deadline_us == 1);
    assert(video.presenter.stream.stats.late_before_gpu == 1 && flips[3] == 6);
    assert(vt_video_frame(&video, 9, 34, 1, 0) == VT_AGC_DIRECT);
    assert(video.presenter.pace.real_flips == 1);
    for (unsigned i = 35; i <= 114; ++i)
        assert(vt_video_frame(&video, slots[(i-34)%3].index, i, 0, UINT64_MAX) == VT_AGC_X2);
    assert(video.presenter.stream.stats.pairs == 81 && n == 165 && retired == 83);
    time_us += FG_SCHED_STALL_US;
    assert(vt_video_frame(&video, 9, 115, 0, UINT64_MAX) == VT_AGC_DIRECT);
    assert(video.presenter.pace.real_flips == 1);
    fail_status = 1;
    assert(vt_video_frame(&video, 11, 116, 1, 0) == VT_AGC_BLOCKED);
    assert(!vt_video_close(&video) && live == 3 && retired == 84);
    fail_status = 0;
    assert(vt_video_close(&video) && retired == 86 && !live && flips[n-1] == -1);

    /* A delayed call, a slow producer and late GPU work each miss M.
     * The real endpoint still flips, and the next eligible pair recovers. */
    assert(vt_video_open(&video, 7, &r, flow, pack, bytes, digest));
    assert(vt_video_frame(&video, 9, 1, 0, 0) == VT_AGC_SEED);
    int before = submits;
    time_us += 16000;
    assert(vt_video_frame(&video, 6, 2, 0, 0) == VT_AGC_DIRECT);
    assert(submits == before && flips[n-1] == 6);
    assert(vt_video_frame(&video, 9, 3, 0, 0) == VT_AGC_DIRECT);
    before = submits;
    time_us += 8000;
    producer_us = 8000;
    assert(vt_video_frame(&video, 6, 4, 0, UINT64_MAX) == VT_AGC_DIRECT);
    producer_us = 0;
    assert(submits == before && flips[n-1] == 6);
    assert(video.presenter.stream.stats.late_before_gpu == 2);
    assert(vt_video_frame(&video, 9, 5, 0, 0) == VT_AGC_DIRECT);
    gpu_us = 16000;
    assert(vt_video_frame(&video, 6, 6, 0, 0) == VT_AGC_DIRECT);
    gpu_us = 0;
    assert(video.presenter.stream.stats.late_after_gpu == 1);
    assert(!video.presenter.stream.stats.pairs && flips[n-1] == 6);
    assert(vt_video_frame(&video, 9, 7, 0, 0) == VT_AGC_X2);
    assert(vt_video_frame(&video, 6, 9, 0, 0) == VT_AGC_DIRECT);
    assert(video.presenter.pace.real_flips == 1 && video.presenter.stream.stats.pairs == 1);
    assert(vt_video_frame(&video, 9, 10, 0, 0) == VT_AGC_X2);
    assert(vt_video_close(&video) && !live);
    assert(vt_video_open(&video, 7, &r, flow, NULL, 0, digest));
    assert(vt_video_frame(&video, 6, 0, 0, 0) == VT_AGC_DIRECT);
    assert(!live && vt_video_close(&video));

    assert(vt_video_open_file(&video, 7, &r, VT_VIDEO_FLOW, "/dev/null", digest));
    assert(video.presenter.stream.stats.state == VT_LSFG_BAD_PACK && !video.owned_pack);
    assert(vt_video_frame(&video, 9, 0, 0, 0) == VT_AGC_DIRECT && vt_video_close(&video));
    assert(vt_video_open_file(&video, 7, &r, VT_VIDEO_FLOW, argv[2], digest));
    assert(!vt_video_open_file(&video, 7, &r, VT_VIDEO_FLOW, argv[2], digest));
    if (flow == 33) {
        assert(video.owned_pack && !memcmp(video.owned_pack, pack, bytes));
        video.on_pair = observe;
        gpu_us = 10000; /* Seed plus pair would exceed a single vblank. */
        assert(vt_video_frame(&video, 9, 7, 0, 0) == VT_AGC_SEED);
        assert(vt_video_frame(&video, 6, 8, 0, 0) == VT_AGC_X2);
        assert(observed == 1 && video.pair.current == 8);
        assert(vt_video_frame(&video, 9, 9, 0, 0) == VT_AGC_X2);
        assert(observed == 2 && video.pair.current == 9);
        gpu_us = 0;
        fail_real = 1;
        assert(vt_video_frame(&video, 6, 10, 0, 0) == VT_AGC_BLOCKED);
        assert(!video.pair.ticket && observed == 2 && video.presenter.stream.stats.pairs == 2);
        assert(!vt_video_close(&video) && video.owned_pack && live == 3);
        fail_real = fail_status = 0;
    } else {
        assert(!video.owned_pack && video.presenter.stream.stats.state == VT_LSFG_BAD_PACK);
        assert(vt_video_frame(&video, 9, 0, 0, 0) == VT_AGC_DIRECT && !video.pair.ticket);
    }
    assert(vt_video_close(&video) && !video.owned_pack && !live);
    if (flow == 33) {
        title_pair(slots, argv[2]);
        r.mid.image.bytes = 42u * 1024 * 1024;
        before = submits;
        assert(vt_video_open(&video, 7, &r, flow, pack, bytes, digest));
        assert(!live && video.presenter.stream.stats.state == VT_LSFG_NO_MEMORY);
        assert(vt_video_frame(&video, 6, 1, 0, 0) == VT_AGC_DIRECT);
        assert(vt_video_frame(&video, 9, 2, 0, 0) == VT_AGC_DIRECT);
        assert(submits == before && !video.presenter.stream.stats.pairs);
        assert(vt_video_close(&video));
    }
    puts("VideoOut adapter passed with simulated producer, AGC completion and flips");
}
