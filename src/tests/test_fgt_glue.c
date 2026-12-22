/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lsfg/title/glue.h"
#include "core/build_profile.h"
#include "fg/fg_runtime.h"
#include "vt/vt_bridge.h"
#include <assert.h>
#include <string.h>

static const uint64_t base = UINT64_C(0x100000000);
static const struct vt_build_profile profile = {.fg_rt_ctx_rva = 0xdba2f80};
static struct vt_fg_renderer_status published;
static unsigned publishes;

struct fake {
    struct fg_rt_ctx ctx;
    uint32_t pid;
    unsigned reads;
    int fail;
};

static int read_ctx(void *ud, uint32_t pid, uint64_t va, void *dst, size_t n)
{
    struct fake *f = ud;
    assert(pid == f->pid && va == base + profile.fg_rt_ctx_rva);
    assert(n == sizeof f->ctx);
    ++f->reads;
    if (f->fail) return -1;
    memcpy(dst, &f->ctx, n);
    return 0;
}

static void check_note(const char *s, size_t cap)
{
    assert(*s && memchr(s, 0, cap));
    for (; *s; ++s)
        assert(*s >= ' ' && *s <= '~' && *s != '"' && *s != '\\');
}

void vt_bridge_set_renderer_status(const struct vt_fg_renderer_status *s)
{
    assert(s);
    published = *s;
    ++publishes;
}

static void tick(const struct vt_fgt_io *io, uint32_t request, uint32_t state)
{
    struct fake *f = io->ud;
    unsigned before = publishes, reads = f->reads;
    vt_fgt_glue_tick(io, f->pid, base, &profile, request);
    assert(publishes == before + 1 && f->reads == reads + 1);
    assert(published.session_state == state);
    assert(!published.effective && !published.pairs && !published.direct);
    if (published.session) {
        assert(published.available == 1 && !published.fallback[0]);
    } else {
        assert(!published.available && state == VT_FG_SESSION_OFF);
        check_note(published.fallback, sizeof published.fallback);
    }
}

int main(void)
{
    struct fake f = {.pid = 42, .ctx = {
        .swap_bufs = {UINT64_C(0x200000000), UINT64_C(0x300000000)},
        .vo_handle = 7, .reg_state = 0x1f, .exec_mode = 6
    }};
    const struct vt_fgt_io io = {.ud = &f, .read_mem = read_ctx};
    struct vt_fgt_discovery d;
    assert(!vt_fgt_discover(&io, f.pid, base, &profile, &d));
    assert(d.session && d.vo_handle == 7 && d.reg_state == 0x1f && d.exec_mode == 6);
    assert(!memcmp(d.swap_bufs, f.ctx.swap_bufs, sizeof d.swap_bufs));
    assert(d.assumed == 1 && d.width == 3840 && d.height == 2160);
    check_note(d.note, sizeof d.note);
    uint64_t first = d.session;
    ++f.ctx.flip_count;
    tick(&io, 0, VT_FG_SESSION_OFF);
    assert(published.session == first);
    tick(&io, 1, VT_FG_SESSION_STARTING);
    assert(published.session == first);
    ++f.pid;
    tick(&io, 1, VT_FG_SESSION_STARTING);
    uint64_t second = published.session;
    assert(second != first);
    f.ctx.swap_bufs[1] += 65536;
    tick(&io, 1, VT_FG_SESSION_STARTING);
    uint64_t third = published.session;
    assert(third != second);

    f.ctx.reg_state = 0;
    assert(vt_fgt_discover(&io, f.pid, base, &profile, &d) == -1);
    assert(!d.session);
    check_note(d.note, sizeof d.note);
    tick(&io, 1, VT_FG_SESSION_OFF);
    assert(!published.session && !strcmp(published.fallback, d.note));
    f.ctx.reg_state = 1;
    tick(&io, 1, VT_FG_SESSION_STARTING);
    assert(published.session == third);
    f.fail = 1;
    tick(&io, 1, VT_FG_SESSION_OFF);
    assert(!published.session);
    f.fail = 0;
    f.ctx.swap_bufs[0] = 0;
    tick(&io, 1, VT_FG_SESSION_OFF);
    assert(!published.session);
    return 0;
}
