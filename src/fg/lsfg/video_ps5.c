/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _DEFAULT_SOURCE
#include "video_ps5.h"
#include "direct_ps5.h"
#include <ps5platform/videoout.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { WAIT_US = FG_SCHED_STALL_US, GRAPH_MEMORY = 12 };

static uint64_t now_us(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static int within(uint64_t start, uint64_t budget)
{
    uint64_t now = now_us();
    return start && now >= start && now - start < budget;
}

static void release_graph(void *user, struct vt_agc_memory *memory)
{
    struct vt_video *p = user;
    free_direct(&p->commands);
    free_direct(&p->work);
    free_direct(&p->fixed);
    *memory = (struct vt_agc_memory){0};
}

static int reserve_graph(void *user, size_t fixed, size_t work, uint32_t high,
                         struct vt_agc_memory *memory)
{
    struct vt_video *p = user;
    /* Match OpenFrame native_graph/hardware.c for graph and scanout storage. */
    void *hint = (void *)(uintptr_t)(((uint64_t)high << 32) + 0x10000000u);
    const size_t commands_bytes = VT_AGC_WORDS * sizeof(uint32_t);
    /* Account for the renderer's dedicated midpoint at the same 2 MiB
     * granularity as a native display slot, plus all direct allocations.
     * The two existing source surfaces are borrowed. */
    if (p->presenter.stream.stats.flow == 33) {
        const size_t mid = round_up(p->presenter.renderer.mid.image.bytes, 0x200000);
        if (!mid || mid > VT_FLOW33_GPU_BUDGET ||
            round_up(commands_bytes + CACHE_LINE, VT_AGC_ALIGN) +
            round_up(fixed, VT_AGC_ALIGN) + round_up(work, VT_AGC_ALIGN) >
            VT_FLOW33_GPU_BUDGET - mid) return 0;
    }
    if (!allocate(&p->commands, commands_bytes + CACHE_LINE, VT_AGC_ALIGN, GRAPH_MEMORY, NULL) ||
        !allocate(&p->fixed, fixed, VT_AGC_ALIGN, GRAPH_MEMORY, hint) ||
        !allocate(&p->work, work, VT_AGC_ALIGN, GRAPH_MEMORY, NULL)) {
        release_graph(p, memory);
        return 0;
    }
    p->queue.marker_gpu = (uintptr_t)p->commands.address + commands_bytes;
    uintptr_t fixed_gpu = (uintptr_t)p->fixed.address;
#ifdef VT_MOCK_VIDEO
    /* The Linux allocator and ASan own the CPU address space. The host
     * recorder uses a synthetic GPU address with the requested high word. */
    fixed_gpu = (uintptr_t)hint;
#endif
    *memory = (struct vt_agc_memory){
        p->fixed.address, fixed_gpu, (uintptr_t)p->work.address,
        p->fixed.bytes, p->work.bytes, p->commands.address, VT_AGC_WORDS,
        p->presenter.renderer.mid.image
    };
    return 1;
}

static int clear_work(void *user, const struct vt_agc_memory *memory)
{
    struct vt_video *p = user;
    memset(p->work.address, 0, memory->work_bytes);
    publish(p->work.address, memory->work_bytes);
    return 1;
}

static uint32_t *marker(const struct vt_video *p)
{
    return (uint32_t *)(uintptr_t)p->queue.marker_gpu;
}

static int prepare(void *user, const struct vt_agc_memory *memory, size_t words)
{
    struct vt_video *p = user;
    if (p->pending_ticket) return 0;
    *marker(p) = 0;
    publish(marker(p), CACHE_LINE);
    publish(memory->fixed_cpu, memory->fixed_bytes);
    publish(memory->commands, words * sizeof(*memory->commands));
    p->pending_ticket = p->queue.ticket;
    return 1;
}

static int wait_marker(void *user, uint32_t ticket)
{
    struct vt_video *p = user;
    uint64_t start = now_us();
    while (within(start, WAIT_US)) {
        publish(marker(p), CACHE_LINE);
        if (*(volatile uint32_t *)marker(p) == ticket) {
            p->pending_ticket = 0;
            p->completed_us = now_us();
            return 1;
        }
        usleep(200);
    }
    return 0;
}


static int in_time(void *user, const struct vt_agc_frame *frame)
{
    const struct vt_video *p = user;
    (void)frame;
    uint64_t now = now_us();
    return now && now < p->presenter.deadline_us;
}

static uint64_t flip(struct vt_video *p, int buffer)
{
    if (p->flip_tag >= INT64_MAX) return 0;
    uint64_t tag = ++p->flip_tag;
    if (sceVideoOutSubmitFlip(p->handle, buffer, PS5_VIDEO_OUT_FLIP_VSYNC, (int64_t)tag))
        return 0;
    uint64_t start = now_us();
    while (within(start, WAIT_US)) {
        uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
        if (sceVideoOutGetFlipStatus(p->handle, status)) return 0;
        if (status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] == tag) {
            p->flip_us = now_us();
            if (!p->flip_us) return 0;
            if (p->shown) p->shown(p->presenter.renderer.user, buffer, tag, p->flip_us);
            return tag;
        }
        usleep(200);
    }
    return 0;
}

static uint64_t present(void *user, const struct vt_agc_frame *frame,
                        const struct ng_image *midpoint)
{
    struct vt_video *p = user;
    const struct vt_surface *slot = frame->lease;
    const struct vt_agc_stream *s = &p->presenter.stream;
    uint64_t tag = flip(p, midpoint ? p->presenter.renderer.mid.index : slot->index);
    if (!tag) return 0;
    if (midpoint) {
        const struct vt_surface *a = s->previous.lease;
        p->pair = (struct vt_video_pair){
            .session = frame->session, .previous = s->previous.sequence,
            .current = frame->sequence, .ticket = p->queue.ticket,
            .completed_us = p->completed_us,
            .index = {a->index, p->presenter.renderer.mid.index, slot->index},
            .tag = {s->tag, tag, 0},
            .shown_us = {p->presenter.pace.last_real_us, p->flip_us, 0}
        };
    } else {
        if (p->pair.ticket) {
            p->pair.tag[2] = tag;
            p->pair.shown_us[2] = p->flip_us;
        }
        vt_present_confirm_real(&p->presenter, p->flip_us);
    }
    return tag;
}

static int drain(void *user, int replace_scanout)
{
    struct vt_video *p = user;
    if (p->pending_ticket && !wait_marker(p, p->pending_ticket)) return 0;
    uint64_t start = now_us();
    while (within(start, WAIT_US)) {
        int pending = sceVideoOutIsFlipPending(p->handle);
        if (pending < 0) return 0;
        if (!pending) return !replace_scanout || (!p->presenter.stream.pending &&
            !p->presenter.stream.held) || flip(p, -1) != 0;
        usleep(200);
    }
    return 0;
}

static void retire(void *user, const struct vt_agc_frame *frame)
{
    struct vt_video *p = user;
    const struct vt_renderer *r = &p->presenter.renderer;
    const struct vt_surface *slot = frame->lease;
    const struct vt_agc_stream *s = &p->presenter.stream;
    if (p->on_pair && s->pending && s->stats.state == VT_LSFG_ACTIVE &&
        p->pair.tag[2] && frame == &s->previous)
        p->on_pair(r->user, &p->pair, &frame->image, &s->memory.midpoint, &s->current.image);
    r->retire(r->user, slot->index, frame->sequence);
}

int vt_video_open(struct vt_video *p, int handle, const struct vt_renderer *r,
                  uint32_t flow, const void *pack, size_t bytes,
                  int (*sha256)(const void *, size_t, uint8_t [32]))
{
    if (!p || !r || handle < 0 || p->presenter.renderer.real ||
        sceVideoOutIsFlipPending(handle) != 0) return 0;
    uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
    if (sceVideoOutGetFlipStatus(handle, status)) return 0;
    p->handle = handle;
    uint64_t last = status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT];
    p->flip_tag = last < INT64_MAX ? last : 0;
    p->queue = (struct vt_agc_queue){.user=p, .prepare=prepare, .wait_marker=wait_marker};
    const struct vt_agc_owner owner = {
        .user = p, .sha256 = sha256, .reserve = reserve_graph, .release = release_graph,
        .clear_work = clear_work, .queue = &p->queue, .in_time = in_time,
        .present_and_wait = present, .drain = drain, .retire = retire
    };
    return vt_present_open(&p->presenter, r, &owner, flow, pack, bytes);
}

int vt_video_open_file(struct vt_video *p, int handle, const struct vt_renderer *r,
                       uint32_t flow, const char *path,
                       int (*sha256)(const void *, size_t, uint8_t [32]))
{
    if (!p || !r || handle < 0 || p->presenter.renderer.real) return 0;
    const size_t bytes = vt_agc_pack_bytes(flow);
    if (!bytes) return vt_video_open(p, handle, r, flow, NULL, 0, sha256);
    void *pack = NULL;
    FILE *file = fopen(path ? path : "/data/openframe/lsfg4.ngp", "rb");
    if (file) {
        if (!posix_memalign(&pack, 16, bytes) &&
            (fread(pack, 1, bytes, file) != bytes || fgetc(file) != EOF || ferror(file))) {
            free(pack);
            pack = NULL;
        }
        fclose(file);
    }
    int opened = vt_video_open(p, handle, r, flow, pack, pack ? bytes : 0, sha256);
    if (opened && p->presenter.stream.enabled) p->owned_pack = pack;
    else free(pack);
    return opened;
}

enum vt_agc_result vt_video_frame(struct vt_video *p, int index, uint64_t sequence,
                                  int cut, uint64_t deadline_us)
{
    if (!p) return VT_AGC_INVALID;
    p->pair = (struct vt_video_pair){0};
    enum vt_agc_result result = vt_present_frame(&p->presenter, index, sequence, cut,
                                                 now_us(), deadline_us);
    if (result != VT_AGC_X2) p->pair = (struct vt_video_pair){0};
    return result;
}

int vt_video_close(struct vt_video *p)
{
    if (!p || !vt_present_close(&p->presenter)) return 0;
    free(p->owned_pack);
    memset(p, 0, sizeof *p);
    return 1;
}
