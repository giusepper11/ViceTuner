/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lsfg/title/frame_generation.h"
#include "lsfg/title/observe.h"
#include "lsfg/title/glue.h"
#include "core/build_profile.h"
#include "fg/fg_runtime.h"
#include "vt/vt_bridge.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint64_t time_us;

static uint64_t fake_clock(void)
{
    return ++time_us;
}

static void check_line(void *ud, const char *fmt, ...)
{
    unsigned i = (*(unsigned *)ud)++;
    char line[192], expected[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    snprintf(expected, sizeof expected,
             "seq=%u ts_us=%u kind=REUSE index=%u tag=%u vo=-1 va=0x%llx count_delta=0",
             i, i + 100, i, i + 1, 0x100000000ULL + i);
    assert(!strcmp(line, expected));
}

static void test_ring(void)
{
    assert(VT_OBS_CAPACITY == 256u);
    unsigned next = 10;
    time_us = 100;
    vt_obs_set_clock(fake_clock);
    vt_obs_dump(check_line, &next);
    assert(next == 10);
    for (unsigned i = 1; i <= VT_OBS_CAPACITY + 9; ++i) {
        vt_obs_record(VT_OBS_REUSE, i, i + 1, -1, UINT64_C(0x100000000) + i);
        assert(vt_obs_dropped() == (i > VT_OBS_CAPACITY ? i - VT_OBS_CAPACITY : 0));
    }
    vt_obs_dump(check_line, &next);
    assert(next == VT_OBS_CAPACITY + 10);
    vt_obs_reset();
    assert(!vt_obs_dropped());
}

void vt_bridge_set_renderer_status(const struct vt_fg_renderer_status *s)
{
    assert(s && !s->effective);
}

static int read_ctx(void *ud, uint32_t pid, uint64_t va, void *dst, size_t n)
{
    assert(pid == 1 && va == 2 && n == sizeof(struct fg_rt_ctx));
    memcpy(dst, ud, n);
    return 0;
}

static void check_sample(void *ud, const char *fmt, ...)
{
    unsigned i = (*(unsigned *)ud)++;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (i < 2 || i >= 10) {
        assert(strstr(line, "kind=REG ") && !strstr(line, "reason="));
    } else if (i == 4) {
        assert(strstr(line, "kind=SHOW index=1 tag=18446744073709551615 vo=7 va=0x20 count_delta=4294967297"));
    } else if (i == 9) {
        assert(strstr(line, "kind=PRODUCE index=4294967295 tag=17 vo=7 va=0x0 count_delta=12"));
    } else {
        assert(strstr(line, "kind=REUSE "));
        assert(strstr(line, i < 4 ? "reason=fg_buf_rc" :
                            i < 7 ? "reason=reg_state" : "reason=last_buf_idx"));
    }
}

static void test_samples(void)
{
    struct fg_rt_ctx ctx = {.swap_bufs = {16, 32}, .vo_handle = 7, .reg_state = 1,
                            .exec_count = 5, .fg_buf_rc = -1, .flip_st_raw = {5}};
    const struct vt_fgt_io io = {.ud = &ctx, .read_mem = read_ctx};
    const struct vt_build_profile profile = {.fg_rt_ctx_rva = 1};
    unsigned next = 0;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    assert(vt_obs_has_reg(7) && !vt_obs_has_reg(8));
    ctx.fg_buf_rc = 0;
    ctx.flip_st_raw[0] += UINT64_C(4294967297);
    ctx.flip_st_raw[3] = UINT64_MAX;
    ctx.flip_st_raw[7] = 1;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    ctx.reg_state |= FG_BUFFER_REREGISTERED;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    ++ctx.last_buf_idx;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    ctx.exec_count = 17;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    ctx.exec_count = 0;
    ctx.flip_st_raw[0] = 0;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    vt_obs_dump(check_sample, &next);
    assert(next == 10);
    for (unsigned i = 0; i < VT_OBS_CAPACITY; ++i)
        vt_obs_record(VT_OBS_REG, i, 0, 8, 0);
    assert(!vt_obs_has_reg(7));
    ++ctx.last_buf_idx;
    vt_fgt_glue_tick(&io, 1, 1, &profile, 0);
    vt_obs_dump(check_sample, &next);
    assert(next == 10 + VT_OBS_CAPACITY && vt_obs_has_reg(7));
    vt_fgt_glue_detach();
    assert(!vt_obs_has_reg(7));
}

static void test_owner(void)
{
    enum { GAME = 1, ADMIT = 2, REAL = 4, HOLD = 8, DRAIN = 16, BLOCK = 32, RELEASE = 64 };
    static const struct {
        enum vt_fgt_owner from;
        struct vt_fgt_owner_event event;
        unsigned request;
        enum vt_fgt_owner to;
        int flags;
    } cases[] = {
        {VT_FOW_IDLE, {.kind = VT_FOE_REG_PAIR}, 0, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_DETACH}, 0, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_ENGINE_OFF}, 0, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_SHOW}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_SHOW, .idle = 1}, 1, VT_FOW_IDLE, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_ENGINE_ON, .idle = 1}, 1, VT_FOW_ADMIT, ADMIT},
        {VT_FOW_GAME, {.kind = VT_FOE_ENGINE_ON, .idle = 1}, 0, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_REG_PAIR}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_REG_PAIR, .idle = 1}, 1, VT_FOW_ADMIT, ADMIT},
        {VT_FOW_GAME, {.kind = VT_FOE_ENGINE_ON}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_GAME, {.kind = VT_FOE_PRODUCE_DONE}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_IDLE, {.kind = VT_FOE_REG_PAIR}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_IDLE, {.kind = VT_FOE_REG_PAIR, .idle = 1}, 1, VT_FOW_ADMIT, ADMIT},
        {VT_FOW_ADMIT, {.kind = VT_FOE_PRODUCE_DONE, .result = VT_FOR_OPEN_FAILED}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_ADMIT, {.kind = VT_FOE_PRODUCE_DONE, .result = VT_FOR_REFUSED}, 1, VT_FOW_GAME, GAME},
        {VT_FOW_ADMIT, {.kind = VT_FOE_PRODUCE_DONE, .result = VT_FOR_DIRECT}, 1, VT_FOW_LSFG, REAL | HOLD},
        {VT_FOW_ADMIT, {.kind = VT_FOE_PRODUCE_DONE, .result = VT_FOR_SEED}, 1, VT_FOW_LSFG, REAL | HOLD},
        {VT_FOW_LSFG, {VT_FOE_SHOW, VT_FOR_SEED, 0, 1, 0}, 1, VT_FOW_IDLE, RELEASE},
        {VT_FOW_ADMIT, {.kind = VT_FOE_PRODUCE_DONE, .result = VT_FOR_X2}, 1, VT_FOW_LSFG, HOLD},
        {VT_FOW_LSFG, {VT_FOE_SHOW, VT_FOR_X2, 1, 0, 0}, 1, VT_FOW_LSFG, HOLD},
        {VT_FOW_LSFG, {VT_FOE_SHOW, VT_FOR_X2, 1, 1, 0}, 1, VT_FOW_IDLE, RELEASE},
        {VT_FOW_LSFG, {VT_FOE_SHOW, VT_FOR_X2, 0, 1, 0}, 1, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_ADMIT, {.kind = VT_FOE_PRODUCE_DONE, .result = VT_FOR_BLOCKED}, 1, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_LSFG, {VT_FOE_SHOW, VT_FOR_BLOCKED, 1, 0, 0}, 1, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_LSFG, {.kind = VT_FOE_STALL}, 1, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_BLOCKED, {.kind = VT_FOE_REG_PAIR}, 1, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_BLOCKED, {.kind = VT_FOE_DETACH}, 0, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_LSFG, {.kind = VT_FOE_DETACH}, 0, VT_FOW_DRAIN, DRAIN},
        {VT_FOW_DRAIN, {.kind = VT_FOE_ENGINE_ON}, 1, VT_FOW_DRAIN, DRAIN},
        {VT_FOW_DRAIN, {VT_FOE_ENGINE_OFF, .idle = 1}, 0, VT_FOW_IDLE, GAME | RELEASE},
        {VT_FOW_IDLE, {.kind = 99}, 0, VT_FOW_BLOCKED, BLOCK | DRAIN},
        {VT_FOW_LSFG, {.kind = VT_FOE_REG_PAIR}, 1, VT_FOW_BLOCKED, BLOCK | DRAIN}
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        struct vt_fgt_owner_decision d;
        assert(vt_fgt_owner_step(cases[i].from, cases[i].event, cases[i].request, &d)
               == cases[i].to);
        assert(d.reason[0] && memchr(d.reason, 0, sizeof d.reason));
        assert(cases[i].flags == (d.keep_game * GAME | d.admit * ADMIT |
               d.present_real_once * REAL | d.withhold * HOLD | d.drain * DRAIN |
               d.block * BLOCK | d.release * RELEASE));
    }
}

int main(void)
{
    test_ring();
    test_samples();
    test_owner();
    vt_obs_set_clock(NULL);
    puts("fgt_obs: passed");
    return 0;
}
