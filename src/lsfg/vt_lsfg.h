#ifndef VT_LSFG_H
#define VT_LSFG_H

#include "ogm/ogm.h"

/* One serialized stream, exclusive use of OpenFrame's NGP.
 * Each finished image must carry a distinct non-null lease.
 * Keep the image and packed allocation alive
 * through retire, including while the image is the active scanout. */
typedef struct {
    ogm_image color;
    const struct radv_resource *packed;
    void *lease;
} vt_lsfg_frame;

typedef struct {
    void *user;
    struct radv_context *context;
    PFN_vkGetDeviceProcAddr resolve;
    /* Return a fresh recording and a free tiled 1080p output, or NULL.
     * submit_and_wait consumes the recording even on failure. */
    VkCommandBuffer (*begin)(void *, const struct radv_resource **mid);
    void (*discard)(void *, VkCommandBuffer);
    int (*submit_and_wait)(void *, VkCommandBuffer);
    int (*in_time)(void *, const vt_lsfg_frame *);
    /* mid == NULL selects the real frame. Return a strictly increasing
     * confirmation tag, or zero if the flip is uncertain. Never a submit ID. */
    uint64_t (*present_and_wait)(void *, const vt_lsfg_frame *,
                                 const struct radv_resource *mid);
    /* Settle pending submissions and flips. With ending=1 also replace
     * and retire the last scanout. All waits must be bounded. */
    int (*drain)(void *, int ending);
    void (*retire)(void *, const vt_lsfg_frame *);
} vt_lsfg_owner;

typedef enum {
    VT_LSFG_INVALID = -2, /* no lease accepted */
    VT_LSFG_BLOCKED = -1, /* accepted, retry close until drained */
    VT_LSFG_DIRECT, VT_LSFG_SEED, VT_LSFG_X2
} vt_lsfg_result;

/* Open succeeds in direct mode if the optional graph is unavailable. */
int vt_lsfg_open(const vt_lsfg_owner *owner, int enabled);
vt_lsfg_result vt_lsfg_push(const vt_lsfg_frame *ready, int cut);
int vt_lsfg_close(void);
#endif
