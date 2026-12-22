/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_FRAME_GENERATION_H
#define VT_FRAME_GENERATION_H
#include "final_color.h"
#include "video_ps5.h"
#include "vt/vt_config.h"

enum vt_fgt_owner {
    VT_FOW_IDLE, VT_FOW_GAME, VT_FOW_ADMIT, VT_FOW_LSFG, VT_FOW_DRAIN, VT_FOW_BLOCKED
};

enum vt_fgt_owner_event_kind {
    VT_FOE_REG_PAIR, VT_FOE_SHOW, VT_FOE_PRODUCE_DONE, VT_FOE_ENGINE_ON,
    VT_FOE_ENGINE_OFF, VT_FOE_DETACH, VT_FOE_STALL
};

/* REG_PAIR denotes a clean pair boundary. PRODUCE_DONE reports the
 * synchronous admission result. Missing or ambiguous results fail closed. */
enum vt_fgt_owner_result {
    VT_FOR_UNKNOWN, VT_FOR_OPEN_FAILED, VT_FOR_REFUSED, VT_FOR_DIRECT,
    VT_FOR_SEED, VT_FOR_X2, VT_FOR_BLOCKED
};

struct vt_fgt_owner_event {
    enum vt_fgt_owner_event_kind kind;
    /* SHOW must carry the pair's original result. A route mismatch,
     * foreign flip or stale token must be reported as VT_FOR_BLOCKED. */
    enum vt_fgt_owner_result result;
    /* Cumulative verified SHOW evidence for this pair, never raw poll counts.
     * idle certifies all leases and pending presentations have drained. */
    int m_confirmed, b_confirmed, idle;
};

struct vt_fgt_owner_decision {
    int keep_game, admit, present_real_once, withhold, drain, block, release;
    char reason[64];
};

/* Pure classification only. ADMIT reserves the route before transfer.
 * keep_game leaves responsibility with the title, never requests a retry.
 * release applies to the old pair (retain B as next A on confirmed X2). */
enum vt_fgt_owner vt_fgt_owner_step(enum vt_fgt_owner state,
                                    struct vt_fgt_owner_event event,
                                    uint32_t engine_req,
                                    struct vt_fgt_owner_decision *out);


typedef int (*vt_title_sha256)(const void *, size_t, uint8_t [32]);

/* Match the native callback ABI. Open and close return one on success. */
struct vt_title_backend {
    void *user;
    int (*open_file)(struct vt_video *, int, const struct vt_renderer *,
                     uint32_t, const char *, vt_title_sha256);
    enum vt_agc_result (*frame)(struct vt_video *, int, uint64_t, int, uint64_t);
    int (*close)(struct vt_video *);
};

#if !defined(VT_TITLE_HOST) && !defined(HOST_TEST)
void vt_title_backend_default(struct vt_title_backend *);
#endif

/* Required synchronous consumer. Copy the snapshot before returning. */
struct vt_title_status_sink {
    void *user;
    void (*publish)(void *, const struct vt_fg_renderer_status *);
};

enum vt_fgt_state { VT_FGT_OFF, VT_FGT_BUILTIN, VT_FGT_LSFG, VT_FGT_DIRECT, VT_FGT_DRAINING };

/* Initialize once at a stable address. One output owns one registry and
 * renderer. Set idle after prior title work finishes, including scanout.
 * Update preferences before tick. Disabling changes only enabled. */
struct vt_fgt_output {
    struct vt_video video;
    struct vt_renderer renderer;
    struct vt_fg_renderer_status status;
    enum vt_fgt_state state;
    int handle, idle, enabled, requested, saved_mode;
    int owned, pending_close, reset, failed;
    unsigned builtin_calls, lsfg_calls;
};

/* Built-in dispatch owns presentation and uses the title's own fences.
 * All callbacks run serially on the presentation thread. */
struct vt_fgt {
    struct vt_title_backend backend;
    struct vt_title_status_sink sink;
    vt_title_sha256 sha256;
    const char *pack_path; /* NULL selects the default console path. */
    void (*builtin)(void *, int mode, int index, uint64_t sequence, int cut);
};

/* Bind a new renderer only after reset has drained the old one. Tick once
 * per iteration, including idle iterations. Submit only a staged resolve. */
void vt_fgt_tick(struct vt_fgt *, struct vt_fgt_output *);
void vt_fgt_reset_output(struct vt_fgt *, struct vt_fgt_output *);
enum vt_agc_result vt_fgt_submit(struct vt_fgt *, struct vt_fgt_output *,
                                 int, uint64_t, int, uint64_t, uint64_t);
/* The title initializes AGC and supplies its own idle output. */
struct vt_title_output {
    void *user;
    int (*ensure_agc)(void *);
    int (*wait_resolve)(void *, int, uint64_t, unsigned);
    int handle, idle, hz, hdr;
    uint64_t session;
    const struct vt_surface *real;
    unsigned count;
    struct vt_surface mid;
};
int vt_title_video_acquire(struct vt_fgt_output *, struct vt_final_color *,
                           const struct vt_title_output *);
#endif
