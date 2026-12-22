/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_FGT_DISCOVERY_H
#define VT_FGT_DISCOVERY_H

#include <stddef.h>
#include <stdint.h>

struct vt_build_profile;

struct vt_fgt_io {
    void *ud;
    int (*read_mem)(void *ud, uint32_t pid, uint64_t va, void *dst, size_t n);
    void (*log)(void *ud, const char *lvl, const char *msg);
};

struct vt_fgt_discovery {
    uint64_t swap_bufs[2], session;
    int32_t vo_handle;
    uint32_t reg_state, exec_mode;
    uint32_t width, height, assumed;
    char note[96];
};

int vt_fgt_discover(const struct vt_fgt_io *io, uint32_t pid, uint64_t base,
                    const struct vt_build_profile *prof, struct vt_fgt_discovery *out);

#endif
