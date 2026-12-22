/* test_web_status.c -- Host ASan/UBSan check that GET /api/status serializes a
 * complete JSON response at maximum size (longest compat warn, full renderer
 * snapshot, wide counters). Runs the real embedded server handler from
 * vt_web.c over a socketpair, so buffer sizes are verified, not estimated. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "vt_web.c"

#include "vt_bridge.h"
#include "lsfg/title/glue.h"
#include "core/build_profile.h"
#include "fg/fg_runtime.h"

int vt_mediatile_setup(uint16_t port, vt_log_fn log_fn) {
    (void)port;
    (void)log_fn;
    return 0;
}

static int read_ctx(void *ud, uint32_t pid, uint64_t va, void *dst, size_t size) {
    assert(pid == 42 && va == 0x1100 && size == sizeof(struct fg_rt_ctx));
    if (!ud) return -1;
    memcpy(dst, ud, size);
    return 0;
}

/* Quote-aware bracket balance: catches truncation inside strings or objects. */
static int vt_json_balanced(const char *s) {
    int depth_obj = 0, depth_arr = 0, in_str = 0, esc = 0;
    for (; *s; s++) {
        if (in_str) {
            if (esc)             esc = 0;
            else if (*s == '\\') esc = 1;
            else if (*s == '"')  in_str = 0;
            continue;
        }
        if (*s == '"')        in_str = 1;
        else if (*s == '{')   depth_obj++;
        else if (*s == '}')   depth_obj--;
        else if (*s == '[')   depth_arr++;
        else if (*s == ']')   depth_arr--;
        if (depth_obj < 0 || depth_arr < 0) return 0;
    }
    return depth_obj == 0 && depth_arr == 0 && in_str == 0 && esc == 0;
}

static const char *get_status(struct vt_state *st, char *resp, size_t cap) {
    int sv[2];
    char req[64];
    ssize_t n;
    size_t body_len;
    const char *body, *cl;

    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    snprintf(req, sizeof(req), "GET /api/status HTTP/1.1\r\n\r\n");
    assert(write(sv[0], req, strlen(req)) == (ssize_t)strlen(req));
    handle_client(sv[1], st);

    close(sv[1]);
    n = recv(sv[0], resp, cap - 1u, MSG_WAITALL);
    assert(n > 0);
    resp[n] = '\0';
    close(sv[0]);

    cl = strstr(resp, "Content-Length: ");
    assert(cl != NULL);
    body = strstr(resp, "\r\n\r\n");
    assert(body != NULL);
    body += 4u;
    body_len = strlen(body);
    assert((size_t)strtoul(cl + 16, NULL, 10) == body_len); /* header matches body */
    assert(body[0] == '{' && body[body_len - 1u] == '}');
    assert(vt_json_balanced(body)); /* complete JSON, no truncation */
    return body;
}

int main(void) {
    struct vt_state st;
    char resp[12288];
    const char *body;

    memset(&st, 0, sizeof(st));
    vt_config_defaults(&st.cfg);
    vt_sliders_from_preset(&st.sliders, 0);
    vt_camera_defaults(&st.cam);
    st.game_attached = 1;
    st.game_pid      = 12345;
    st.live_fps      = 59.9f;
    st.is_pro        = 0;
    st.hz120_active  = 1;
    st.vrr_on        = 1;
    st.vrr_min_hz    = 48u;
    st.vrr_max_hz    = 120u;
    snprintf(st.title_id, sizeof(st.title_id), "PPSA38500");
    st.fw_ver = 0x07650000u;

    /* Every compat warning fires at once for the longest compat_warn string */
    st.cfg.fg           = 1u;
    st.cfg.fg_engine    = 1u;
    st.cfg.base_highres = 1u;
    st.cfg.fg_depth_fx  = 1u;
    st.cfg.fg_sharpness = 0u;
    st.cfg.drs          = 60u;
    st.cfg.fps          = 30u;
    st.cfg.res_pct      = 0u;
    st.cfg.lfc          = 1u;
    st.cfg.lod_lock     = 1u;
    st.cfg.pro_highres  = 1u;

    /* Renderer snapshot at maximum width */
    st.fg_status.session       = 0xffffffffffffffffull;
    st.fg_status.available     = 1u;
    st.fg_status.effective     = 1u;
    st.fg_status.session_state = VT_FG_SESSION_DIRECT;
    st.fg_status.pairs         = 0xffffffffu;
    st.fg_status.direct        = 0xffffffffu;
    memset(st.fg_status.fallback, 'x', sizeof(st.fg_status.fallback) - 1u);

    body = get_status(&st, resp, sizeof resp);
    assert(strstr(body, "\"fg_engine_active\":1") != NULL);
    assert(strstr(body, "\"fg_lsfg_available\":1") != NULL);
    assert(strstr(body, "\"fg_fallback\":\"xxxxxxxx") != NULL);
    assert(strstr(body, "\"fg_engine\":1") != NULL); /* config preference echoed */

    /* A disconnected game must never read as LSFG-capable */
    st.game_attached = 0;
    body = get_status(&st, resp, sizeof resp);
    assert(strstr(body, "\"fg_lsfg_available\":0") != NULL);

    /* Feed the real discovery publisher through the bridge and HTTP handler. */
    const struct vt_build_profile profile = {.fg_rt_ctx_rva = 0x100};
    struct fg_rt_ctx ctx = {.swap_bufs = {1, 2}};
    struct vt_fgt_io io = {.ud = &ctx, .read_mem = read_ctx};
    st.game_attached = 1;
    vt_fgt_glue_tick(&io, 42, 0x1000, &profile, 1);
    st.fg_status = *vt_bridge_renderer_status();
    body = get_status(&st, resp, sizeof resp);
    assert(strstr(body, "\"fg_fallback\":\"Swap unseen reg_state=0x0\""));
    assert(strstr(body, "\"fg_session\":0,"));
    assert(strstr(body, "\"fg_engine_active\":0,"));
    assert(strstr(body, "\"fg_lsfg_available\":0,"));

    ctx.reg_state = 1;
    vt_fgt_glue_tick(&io, 42, 0x1000, &profile, 1);
    st.fg_status = *vt_bridge_renderer_status();
    assert(st.fg_status.session && st.fg_status.available);
    assert(!st.fg_status.fallback[0]);

    io.ud = NULL;
    vt_fgt_glue_tick(&io, 42, 0x1000, &profile, 1);
    st.fg_status = *vt_bridge_renderer_status();
    assert(!st.fg_status.session && !st.fg_status.available);
    assert(st.fg_status.session_state == VT_FG_SESSION_OFF);
    body = get_status(&st, resp, sizeof resp);
    assert(strstr(body, "\"fg_fallback\":\"FG runtime read failed\""));
    vt_fgt_glue_detach();
    vt_bridge_detach();
    assert(!vt_bridge_renderer_status()->fallback[0]);

    puts("web status serialization checks passed");
    return 0;
}
