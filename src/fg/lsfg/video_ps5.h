/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_LSFG_VIDEO_PS5_H
#define VT_LSFG_VIDEO_PS5_H
#include "present.h"

struct vt_direct {
    void *address;
    int64_t physical;
    size_t bytes;
};

/* A, M, B in display order. Available only for a confirmed X2 result. */
struct vt_video_pair {
    uint64_t session, previous, current;
    uint64_t tag[3], shown_us[3], completed_us;
    uint32_t ticket;
    int index[3];
};

struct vt_video {
    struct vt_presenter presenter;
    struct vt_agc_queue queue;
    struct vt_direct fixed, work, commands;
    uint32_t pending_ticket;
    uint64_t flip_tag, flip_us;
    int handle;
    void (*shown)(void *user, int index, uint64_t tag, uint64_t time_us);
    void *owned_pack;
    uint64_t completed_us;
    struct vt_video_pair pair;
    /* Optional synchronous inspection of the three still leased images.
     * Do not retain pointers or re-enter the presenter. */
    void (*on_pair)(void *user, const struct vt_video_pair *,
                    const struct ng_image *a, const struct ng_image *m,
                    const struct ng_image *b);
};

/* Borrow an initialized, idle 60 Hz SDR VideoOut and its registered
 * swapchain. The caller remains responsible for AGC init and VideoOut close.
 * The pack belongs to the renderer. Zero initialize before opening. */
int vt_video_open(struct vt_video *, int handle, const struct vt_renderer *,
                  uint32_t flow, const void *pack, size_t bytes,
                  int (*sha256)(const void *, size_t, uint8_t [32]));
/* Read the private pack once. NULL path uses the console
 * default. Unavailable or invalid pack leaves real presentation enabled. */
enum { VT_VIDEO_FLOW = 33 };
int vt_video_open_file(struct vt_video *, int handle, const struct vt_renderer *,
                       uint32_t flow, const char *path,
                       int (*sha256)(const void *, size_t, uint8_t [32]));
enum vt_agc_result vt_video_frame(struct vt_video *, int index, uint64_t sequence,
                                  int cut, uint64_t deadline_us);
int vt_video_close(struct vt_video *);
#endif
