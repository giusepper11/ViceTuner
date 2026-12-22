/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef VT_DIRECT_PS5_H
#define VT_DIRECT_PS5_H
#include "video_ps5.h"
#include <ps5platform/kernel.h>

enum { CACHE_LINE = 64 };

static inline size_t round_up(size_t bytes, size_t alignment)
{
    if (bytes > SIZE_MAX - (alignment - 1)) return 0;
    return (bytes + alignment - 1) & ~(alignment - 1);
}

static inline int allocate(struct vt_direct *b, size_t bytes, size_t alignment, int type, void *hint)
{
    size_t rounded = round_up(bytes, alignment);
    int64_t limit = sceKernelGetDirectMemorySize();
    if (!bytes || !rounded || limit < 0 || (uint64_t)limit < rounded) return 0;
    int64_t physical;
    if (sceKernelAllocateDirectMemory(0, limit, rounded, alignment, type,
                                      &physical) != 0) return 0;

    void *address = hint;
    const int access = PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE |
                       PS5_KERNEL_PROT_GPU_READ | PS5_KERNEL_PROT_GPU_WRITE;
    if (sceKernelMapDirectMemory(&address, rounded, access, 0, physical, alignment) != 0) {
        sceKernelReleaseDirectMemory(physical, rounded);
        return 0;
    }
    *b = (struct vt_direct){address, physical, rounded};
    return 1;
}

static inline void free_direct(struct vt_direct *b)
{
    if (b->bytes) {
        sceKernelMunmap(b->address, b->bytes);
        sceKernelReleaseDirectMemory(b->physical, b->bytes);
        *b = (struct vt_direct){0};
    }
}

static inline void publish(const void *address, size_t bytes)
{
#ifdef VT_MOCK_VIDEO
    (void)address;
    (void)bytes;
#else
    uintptr_t first = (uintptr_t)address & ~(uintptr_t)(CACHE_LINE - 1);
    uintptr_t end = (uintptr_t)address + bytes;
    __asm__ volatile("mfence" ::: "memory");
    for (uintptr_t p = first; p < end; p += CACHE_LINE)
        __asm__ volatile("clflushopt (%0)" :: "r"(p) : "memory");
    __asm__ volatile("mfence" ::: "memory");
#endif
}

#endif
