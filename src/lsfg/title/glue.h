/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_FGT_GLUE_H
#define VT_FGT_GLUE_H

#include "discovery.h"

/* The latest live log callback and its user data must remain valid through detach. */
void vt_fgt_glue_tick(const struct vt_fgt_io *io, uint32_t pid, uint64_t base,
                      const struct vt_build_profile *prof, uint32_t engine_req);
void vt_fgt_glue_detach(void);

#endif
