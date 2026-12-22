/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "drill.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct fake {
    const char *text;
    size_t left, chunk;
    int close_count, reads, allocs, maps, unmaps, releases;
    int map_rc, unmap_rc, release_rc, ctx_rc, pack_rc;
    uint64_t used, tick;
    unsigned frame, gates, refuse_at;
    const char *report_fail;
    char report[4096];
};
static uint32_t pages[VT_DRILL_BYTES / 4];
static int open_pack(void *ud, const char *path) {
    (void)ud;
    return strcmp(path, "lsfg4.ngp");
}
static int read_pack(void *ud, void *dst, size_t n) {
    struct fake *f = ud;
    assert(n == 65536);
    f->reads++;
    if (f->chunk && n > f->chunk)
        n = f->chunk;
    if (n > f->left)
        n = f->left;
    f->left -= n;
    if (f->text) {
        memcpy(dst, f->text, n);
        f->text += n;
    } else
        memset(dst, 'a', n);
    return (int)n;
}
static int close_pack(void *ud) {
    ((struct fake *)ud)->close_count++;
    return 0;
}
static int pack(const struct vt_drill_io *io) { return ((struct fake *)io->ud)->pack_rc; }
static uint64_t now(void *ud) { return ++((struct fake *)ud)->tick; }
static void logger(void *ud, const char *level, const char *line) {
    (void)ud;
    assert(level && !strncmp(line, "w3: ", 4));
}
static int report(void *ud, const char *line) {
    struct fake *f = ud;
    assert(strlen(line) + strlen(f->report) + 2 < sizeof f->report);
    strcat(strcat(f->report, line), "\n");
    return f->report_fail && strstr(line, f->report_fail);
}
static int pool(void *ud, uint64_t *used, uint64_t *cap) {
    struct fake *f = ud;
    *used = ++f->gates == f->refuse_at ? VT_DRILL_CAP : f->used;
    *cap = VT_DRILL_CAP;
    return 0;
}
static int alloc_mem(void *ud, size_t n, int64_t *phys) {
    struct fake *f = ud;
    assert(n == sizeof pages && f->allocs == f->releases);
    f->allocs++;
    *phys = 0;
    return 0;
}
static int map_mem(void *ud, int64_t phys, size_t n, void **va) {
    struct fake *f = ud;
    assert(!phys && n == sizeof pages);
    f->maps++;
    *va = pages;
    return f->map_rc;
}
static int unmap_mem(void *ud, void *va, size_t n) {
    struct fake *f = ud;
    assert(va == pages && n == sizeof pages);
    for (size_t i = 0; i < n / 4; i += 1024)
        assert(pages[i] == (0xa55a1234u ^ i));
    f->unmaps++;
    return f->unmap_rc;
}
static int release_mem(void *ud, int64_t phys, size_t n) {
    struct fake *f = ud;
    assert(!phys && n == sizeof pages && (f->map_rc || f->unmaps == f->allocs));
    f->releases++;
    return f->release_rc;
}
static int read_ctx(void *ud, struct fg_rt_ctx *c) {
    struct fake *f = ud;
    unsigned i = ++f->frame;
    *c = (struct fg_rt_ctx){
        .reg_state = 1,
        .fg_flip_cnt = 601 + i,
        .flip_count = 601 + i,
        .gpu_done_seq = i,
        .fg_buf_va = 0x10000,
        .flip_st_raw = {i, (i + (i >= 4)) * 10000, 10000 + 1000 * (i % 2), 0, 9000, 0, 3ull, 1}};
    return f->ctx_rc;
}
static int read_mem(void *ud, uint32_t pid, uint64_t va, void *dst, size_t n) {
    assert(pid == 23 && n == 64);
    assert(va == 0x10000 + FG_SCRATCH_OFF + FG_VEL_TD_OFF || va == 0xa10000);
    memset(dst, 1 + ((struct fake *)ud)->frame % 255, n);
    return 0;
}
static void hashes(struct vt_drill_io *io) {
    struct fake *f = io->ud;
    assert(!vt_drill_hash(io, 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    *f = (struct fake){.text = "abc", .left = 3, .chunk = 1};
    assert(!vt_drill_hash(io, 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    *f = (struct fake){
        .text = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", .left = 56, .chunk = 11};
    assert(!vt_drill_hash(io, 56, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    *f = (struct fake){.left = 1000000};
    assert(
        !vt_drill_hash(io, f->left, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    assert(f->reads == 17);
    f->left = 3;
    assert(vt_drill_verify_pack(io) == -2);
    f->left = VT_PACK_BYTES + 1;
    assert(vt_drill_verify_pack(io) == -2);
    f->left = VT_PACK_BYTES;
    assert(vt_drill_verify_pack(io) == -3 && f->close_count == 3);
}
static struct vt_drill run(struct vt_drill_io *io, int result) {
    struct vt_drill d = {0};
    for (unsigned i = 0; i < 700; i++) {
        unsigned before = d.frames;
        int rc = vt_drill_step(&d, io);
        assert(d.frames <= before + 1);
        if (!rc)
            continue;
        assert(rc == result && d.vt_fgt_drill_failed == (result < 0));
        assert(d.stage == (result < 0 ? FAILED : DONE));
        struct vt_drill snapshot = d;
        assert(vt_drill_step(&d, io) == rc && !memcmp(&snapshot, &d, sizeof d));
        return d;
    }
    assert(0);
}
static int real_open(void *ud, const char *path) {
    FILE **fp = ud;
    *fp = fopen(path, "rb");
    return *fp ? 0 : -1;
}
static int real_read(void *ud, void *dst, size_t n) {
    FILE *fp = *(FILE **)ud;
    int got = (int)fread(dst, 1, n, fp);
    return ferror(fp) ? -1 : got;
}
static int real_close(void *ud) { return fclose(*(FILE **)ud); }

int main(int argc, char **argv) {
    if (argc == 2) {
        FILE *fp;
        const struct vt_drill_io file = {.ud = &fp, .path = argv[1], .open = real_open,
                                         .read = real_read, .close = real_close};
        assert(!vt_drill_verify_pack(&file));
        puts("Native pack verified");
    }
    struct fake f = {0};
    struct vt_drill_io io = {.ud = &f,
                             .pid = 23,
                             .tsc_khz = 1000,
                             .refresh_hz = 100,
                             .res_pct = 55,
                             .path = VT_PACK_PATH,
                             .read_ctx = read_ctx,
                             .read_mem = read_mem,
                             .pool_use = pool,
                             .now = now,
                             .log = logger,
                             .report = report,
                             .open = open_pack,
                             .read = read_pack,
                             .close = close_pack,
                             .verify_pack = pack,
                             .alloc = alloc_mem,
                             .map = map_mem,
                             .unmap = unmap_mem,
                             .release = release_mem};
    hashes(&io);
    f = (struct fake){.used = VT_DRILL_CAP - VT_DRILL_BYTES};
    struct vt_drill d = run(&io, 1);
    assert(!d.alloc_deferred && strstr(f.report, "alloc_deferred=0"));
    const char *lat = strstr(f.report, "LATENCY ok");
    assert(lat && strstr(lat, "ALLOC1"));
    assert(d.frames == 600 && d.changed == 599 && !d.owned && !d.mapping);
    assert(f.allocs == 2 && f.maps == 2 && f.unmaps == 2 && f.releases == 2);
    assert(d.latency[0].misses == 1 && d.latency[0].pending == 3);
    const char *sections[] = {"SHA-256 ok",
                              "GATE ok",
                              "ALLOC1",
                              "UNWIND1",
                              "ALLOC2",
                              "UNWIND2",
                              "BASELINE",
                              "LATENCY before",
                              "during",
                              "after",
                              "min=1000 avg=1500 max=2000 worst_queue_us=2000",
                              "DONE"};
    for (unsigned i = 0; i < sizeof sections / sizeof *sections; i++)
        assert(strstr(f.report, sections[i]));
    f = (struct fake){.pack_rc = -3};
    run(&io, -1);
    assert(!f.frame && !f.allocs);
    f = (struct fake){.used = VT_DRILL_CAP - VT_DRILL_BYTES + 1};
    d = run(&io, 1);
    assert(d.alloc_deferred && d.frames == 600 && d.changed == 599 && d.completions == 599);
    assert(f.gates == 1 && !f.allocs && !f.maps && !f.unmaps && !f.releases);
    assert(strstr(f.report, "GATE refused") && strstr(f.report, "rc=0 alloc=deferred"));
    assert(!strstr(f.report, "ALLOC") && !strstr(f.report, "UNWIND") && !strstr(f.report, "FAILED"));
    assert(strstr(f.report, "SHA-256 ok") && strstr(f.report, "T# vel="));
    assert(strstr(f.report, "Oberon frames=600") && strstr(f.report, "BASELINE ok"));
    assert(strstr(f.report, "LATENCY before n=8") && strstr(f.report, "LATENCY during n=600"));
    assert(strstr(f.report, "LATENCY after n=8") && strstr(f.report, "DONE"));
    assert(strstr(f.report, "alloc_deferred=1 alloc=deferred reason=budget"));
    for (unsigned gate = 2; gate <= 3; gate++) {
        f = (struct fake){.refuse_at = gate};
        d = run(&io, 1);
        assert(d.alloc_deferred && !d.owned && !d.mapping && f.gates == gate);
        assert(f.allocs == (int)gate - 2 && f.releases == f.allocs);
        assert(strstr(f.report, "alloc=deferred reason=budget"));
    }
    f = (struct fake){.used = VT_DRILL_CAP, .report_fail = "LATENCY during"};
    d = run(&io, -1);
    assert(d.alloc_deferred && d.report_error && !f.allocs);
    f = (struct fake){.ctx_rc = -1};
    run(&io, -1);
    assert(strstr(f.report, "FAILED ctx") && !f.allocs);
    /* Transient ctx-read burst: up to 8 consecutive failures are tolerated
     * and the drill resumes once reads recover. */
    f = (struct fake){0};
    d = (struct vt_drill){.stage = BASELINE, .flips = 602};
    d.latency[0].n = 8;
    f.ctx_rc = -1;
    for (int i = 0; i < 8; i++)
        assert(!vt_drill_step(&d, &io) && !d.frames);
    f.ctx_rc = 0;
    assert(!vt_drill_step(&d, &io) && d.frames == 1 && !d.ctx_errs);
    f.ctx_rc = -1;
    d = (struct vt_drill){.stage = BASELINE, .flips = 602};
    d.latency[0].n = 8;
    for (int i = 0; i < 8; i++)
        assert(!vt_drill_step(&d, &io));
    assert(vt_drill_step(&d, &io) < 0);
    assert(d.vt_fgt_drill_failed && strstr(f.report, "FAILED ctx"));
    f = (struct fake){.map_rc = -4};
    run(&io, -1);
    assert(!f.unmaps && f.releases == 1);
    f = (struct fake){.unmap_rc = -5};
    d = run(&io, -1);
    assert(f.allocs == 1 && f.unmaps == 1 && !f.releases && d.mapping && d.owned);
    f = (struct fake){.release_rc = -6};
    d = run(&io, -1);
    assert(f.allocs == 1 && f.releases == 1 && !d.mapping && d.owned);
    f = (struct fake){.ctx_rc = -1};
    d = (struct vt_drill){.stage = UNWIND1, .phase = UNCERTAIN, .mapping = pages, .owned = 1};
    assert(vt_drill_step(&d, &io) < 0 && d.owned && d.mapping && !f.unmaps && !f.releases);
    f = (struct fake){0};
    d = (struct vt_drill){.stage = BASELINE, .flips = 602};
    d.latency[0].n = 8;
    assert(!vt_drill_step(&d, &io) && !d.frames);
    assert(!vt_drill_step(&d, &io) && d.frames == 1);
    f = (struct fake){.allocs = 1};
    d = (struct vt_drill){.stage = UNWIND1, .phase = COMPLETED, .mapping = pages, .owned = 1};
    d.latency[1].n = 4;
    assert(!vt_drill_step(&d, &io) && !d.owned && !d.mapping && f.releases == 1);
    puts("test_drill passed");
}
