/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "drill.h"
#include "fg/fg_sched.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint32_t ror(uint32_t x, unsigned n) { return x >> n | x << (32 - n); }

static void compress(uint32_t h[8], const uint8_t *p) {
    static const uint32_t k[] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    uint32_t w[64], v[8];
    memcpy(v, h, sizeof v);
    for (unsigned i = 0; i < 64; i++) {
        if (i < 16) {
            w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
            p += 4;
        } else {
            uint32_t x = w[i - 15], y = w[i - 2];
            w[i] = w[i - 16] + (ror(x, 7) ^ ror(x, 18) ^ (x >> 3)) + w[i - 7] +
                   (ror(y, 17) ^ ror(y, 19) ^ (y >> 10));
        }
        uint32_t a = v[0], b = v[1], c = v[2], e = v[4];
        uint32_t t =
            v[7] + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & v[5]) ^ (~e & v[6])) + k[i] + w[i];
        uint32_t u = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        memmove(v + 1, v, 7 * sizeof *v);
        v[4] += t;
        v[0] = t + u;
    }
    for (unsigned i = 0; i < 8; i++)
        h[i] += v[i];
}

int vt_drill_hash(const struct vt_drill_io *io, size_t expected, const char *digest) {
    uint32_t h[] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf[65536 + 128];
    size_t total = 0, n = 0;
    for (;;) {
        int r = io->read(io->ud, buf + n, 65536);
        if (r < 0)
            return -1;
        if (!r)
            break;
        if ((size_t)r > expected - total)
            return -2;
        total += r;
        n += r;
        size_t blocks = n / 64;
        for (size_t i = 0; i < blocks; i++)
            compress(h, buf + i * 64);
        n %= 64;
        memmove(buf, buf + blocks * 64, n);
    }
    if (total != expected)
        return -2;
    size_t end = n < 56 ? 64 : 128;
    memset(buf + n, 0, end - n);
    buf[n] = 0x80;
    for (unsigned i = 0; i < 8; i++)
        buf[end - 1 - i] = (uint64_t)total * 8 >> (8 * i);
    for (size_t i = 0; i < end; i += 64)
        compress(h, buf + i);
    char hex[65];
    for (unsigned i = 0; i < 8; i++)
        snprintf(hex + i * 8, 9, "%08x", h[i]);
    return strcmp(hex, digest) ? -3 : 0;
}

int vt_drill_verify_pack(const struct vt_drill_io *io) {
    if (io->open(io->ud, io->path) && io->open(io->ud, "lsfg4.ngp"))
        return -4;
    int rc = vt_drill_hash(io, VT_PACK_BYTES,
                           "2208c528f2a3ac5ab8f57bf0b6d609a645f12ddcd3d458560a2a098ea694603d");
    return io->close(io->ud) ? -5 : rc;
}

static const char *const names[] = {"PACK",    "GATE",   "BASELINE", "LATENCY", "ALLOC1",
                                    "UNWIND1", "ALLOC2", "UNWIND2",  "DONE",    "FAILED"};
static void record(struct vt_drill *d, const struct vt_drill_io *io, const char *fmt, ...) {
    char msg[384];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (io->report(io->ud, msg))
        d->report_error = 1;
    io->log(io->ud, d->vt_fgt_drill_failed ? "ERROR" : "INFO", msg);
}

static int verify(struct vt_drill *d) {
    volatile uint32_t *p = d->mapping;
    for (size_t i = 0; i < VT_DRILL_BYTES / 4; i += 1024)
        if (p[i] != (0xa55a1234u ^ i))
            return -1;
    return 0;
}

static int unwind(struct vt_drill *d, const struct vt_drill_io *io) {
    /* W3 has no submit path. An uncertain future submit pins both resources
       until completion or teardown, regardless of elapsed time. */
    if (d->phase == UNCERTAIN)
        return -1;
    int bad = d->phase == COMPLETED && (!d->mapping || verify(d));
    if (d->mapping) {
        int rc = io->unmap(io->ud, d->mapping, VT_DRILL_BYTES);
        record(d, io, "w3: unmap rc=%d", rc);
        if (rc)
            return rc;
        d->mapping = NULL;
    }
    if (d->owned) {
        int rc = io->release(io->ud, d->phys, VT_DRILL_BYTES);
        record(d, io, "w3: release rc=%d", rc);
        if (rc)
            return rc;
        d->owned = 0;
    }
    return bad ? -1 : 0;
}

static int fail(struct vt_drill *d, const struct vt_drill_io *io, const char *why, int drained) {
    d->vt_fgt_drill_failed = 1;
    if (!drained && unwind(d, io))
        record(d, io, "w3: cleanup incomplete phase=%d", d->phase);
    record(d, io, "w3: %s FAILED %s retained=%d", names[d->stage], why, d->owned);
    d->stage = FAILED;
    return -1;
}

static void sample(struct vt_drill *d, const struct vt_drill_io *io, const struct fg_rt_ctx *c,
                   unsigned window) {
    const uint64_t *s = c->flip_st_raw;
    if (c->flip_st_rc || s[0] <= d->show || !s[4] || s[1] <= d->stamp)
        return;
    /* As in fg_hook_get_flip_status, display TSC minus submit TSC is
     * time in the present queue. Count missing refresh periods after
     * accounting for displays between snapshots. */
    uint32_t us = fg_sched_wait_us(s[2], s[4], io->tsc_khz);
    if (us == FG_SCHED_WAIT_UNKNOWN)
        return;
    struct vt_latency *l = &d->latency[window];
    if (!l->n || us < l->min)
        l->min = us;
    if (us > l->max)
        l->max = us;
    l->total += us;
    l->n++;
    uint32_t pending = (uint32_t)s[6];
    if (pending > l->pending)
        l->pending = pending;
    if (d->show && io->refresh_hz) {
        uint64_t periods = ((s[1] - d->stamp) * io->refresh_hz + 500000) / 1000000;
        if (periods > s[0] - d->show)
            l->misses += periods - (s[0] - d->show);
    }
    d->show = s[0];
    d->stamp = s[1];
}

static int observe(struct vt_drill *d, const struct vt_drill_io *io, const struct fg_rt_ctx *c) {
    uint32_t px[16], td[16];
    uint64_t off = c->swap_w == 1920 ? 0x200000 : c->swap_w == 2560 ? 0x400000 : 0xa00000;
    if (!c->fg_buf_va || c->fg_buf_va > UINT64_MAX - 0x4000000 ||
        io->read_mem(io->ud, io->pid, c->fg_buf_va + off, px, sizeof px))
        return -1;
    if (!d->frames) {
        if (io->read_mem(io->ud, io->pid, c->fg_buf_va + FG_SCRATCH_OFF + FG_VEL_TD_OFF, td,
                         sizeof td) ||
            !td[0] || !td[8])
            return -1;
        record(d, io, "w3: T# vel=%08x depth=%08x", td[0], td[8]);
    } else {
        if (memcmp(px, d->pixel, sizeof px))
            d->changed++;
        if (c->gpu_done_seq != d->done_seq)
            d->completions++;
    }
    memcpy(d->pixel, px, sizeof px);
    d->done_seq = c->gpu_done_seq;
    d->flips = c->fg_flip_cnt;
    d->frames++;
    return 0;
}

static void gate(struct vt_drill *d, const struct vt_drill_io *io) {
    uint64_t used = 0, cap = 0;
    int rc = io->pool_use(io->ud, &used, &cap);
    if (cap > VT_DRILL_CAP)
        cap = VT_DRILL_CAP;
    int ok = !rc && used <= cap && VT_DRILL_BYTES <= cap - used;
    d->alloc_deferred = !ok;
    record(d, io, "w3: GATE %s used=%llu cap=%llu request=%u res_pct=%u rc=%d%s",
           ok ? "ok" : "refused",
           (unsigned long long)used, (unsigned long long)cap, VT_DRILL_BYTES, io->res_pct, rc,
           ok ? "" : " alloc=deferred");
}

/* One transition per call. A waiting stage never spins on the reader. */
int vt_drill_step(struct vt_drill *d, const struct vt_drill_io *io) {
    if (d->stage == FAILED)
        return -1;
    if (d->stage == DONE)
        return 1;
    if (d->phase == UNCERTAIN)
        return fail(d, io, "completion unknown", 0);
    uint64_t now = io->now(io->ud);
    struct fg_rt_ctx c;
    int rc;
    if (d->stage == IDLE) {
        d->start = d->entered = now;
    } else {
        if (now - d->entered > 60000000)
            return fail(d, io, "timeout", 0);
        /* Transient ctx-read errors happen during scene streaming; tolerate a
         * short burst before failing, and require reg_state to STAY valid. */
        if (io->read_ctx(io->ud, &c)) {
            if (++d->ctx_errs <= 8)
                return 0;
            return fail(d, io, "ctx", 0);
        }
        d->ctx_errs = 0;
        if (!(c.reg_state & 1))
            return fail(d, io, "ctx", 0);
        /* Passive windows bracket the baseline even when allocation is deferred. */
        if (d->stage == GATE || d->stage == BASELINE)
            sample(d, io, &c, d->latency[0].n < 8 ? 0 : 1);
        else if (d->stage == LATENCY)
            sample(d, io, &c, 2);
    }
    switch (d->stage) {
    case IDLE:
        rc = io->verify_pack(io);
        record(d, io, "w3: PACK expected_bytes=%u SHA-256 %s rc=%d", VT_PACK_BYTES, rc ? "failed" : "ok",
               rc);
        if (rc)
            return fail(d, io, "pack", 0);
        break;
    case GATE:
        gate(d, io);
        break;
    case BASELINE:
        if (c.gpu_rc1)
            return fail(d, io, "gpu_rc1", 0);
        if (!d->latency[1].n || c.fg_flip_cnt == d->flips)
            return 0;
        if (c.fg_flip_cnt < d->flips || observe(d, io, &c))
            return fail(d, io, "Oberon read", 0);
        if (d->report_error)
            return fail(d, io, "report", 0);
        if (d->frames < 600)
            return 0;
        record(d, io, "w3: Oberon frames=%u gpu_rc1=0 completions=%u mid_px_changes=%u", d->frames,
               d->completions, d->changed);
        if (!d->changed || !d->completions)
            return fail(d, io, "no motion/completion", 0);
        break;
    case LATENCY:
        if (d->latency[2].n < 8)
            return 0;
        for (unsigned i = 0; i < 3; i++) {
            static const char *const periods[] = {"before", "during", "after"};
            const struct vt_latency *l = d->latency + i;
            record(d, io,
                   "w3: LATENCY %s n=%u present_us min=%u avg=%llu max=%u worst_queue_us=%u "
                   "pending_max=%u refresh_hz=%u misses=%llu",
                   periods[i], l->n, l->min, (unsigned long long)(l->total / l->n), l->max, l->max,
                   l->pending, io->refresh_hz, (unsigned long long)l->misses);
        }
        break;
    case ALLOC1:
    case ALLOC2:
        gate(d, io);
        if (d->report_error)
            return fail(d, io, "report", 0);
        if (d->alloc_deferred)
            break;
        rc = io->alloc(io->ud, VT_DRILL_BYTES, &d->phys);
        record(d, io, "w3: alloc rc=%d", rc);
        if (rc)
            return fail(d, io, "alloc", 0);
        d->owned = 1;
        if (d->report_error)
            return fail(d, io, "report", 0);
        void *va = NULL;
        rc = io->map(io->ud, d->phys, VT_DRILL_BYTES, &va);
        record(d, io, "w3: map rc=%d", rc);
        if (rc || !va)
            return fail(d, io, "map", 0);
        d->mapping = va;
        if (d->report_error)
            return fail(d, io, "report", 0);
        for (size_t i = 0; i < VT_DRILL_BYTES / 4; i += 1024)
            ((volatile uint32_t *)va)[i] = 0xa55a1234u ^ i;
        if (verify(d))
            return fail(d, io, "touch", 0);
        break;
    case UNWIND1:
    case UNWIND2:
        if (unwind(d, io))
            return fail(d, io, "unwind", 1);
        break;
    default:
        return fail(d, io, "stage", 0);
    }
    if (d->report_error)
        return fail(d, io, "report", 0);
    now = io->now(io->ud);
    record(d, io, "w3: %s %s elapsed_us=%llu", names[d->stage],
           d->alloc_deferred && (d->stage == GATE || d->stage >= ALLOC1) ? "deferred" : "ok",
           (unsigned long long)(now - d->entered));
    if (d->report_error)
        return fail(d, io, "report", 0);
    d->entered = now;
    if (d->alloc_deferred && d->stage >= LATENCY)
        d->stage = DONE;
    else
        ++d->stage;
    if (d->stage == DONE) {
        record(d, io, "w3: DONE total_us=%llu alloc_deferred=%d%s",
               (unsigned long long)(now - d->start), d->alloc_deferred,
               d->alloc_deferred ? " alloc=deferred reason=budget" : "");
        if (d->report_error)
            return fail(d, io, "report", 0);
        return 1;
    }
    return 0;
}
