/* Exercise the embedded config/status handlers with a local socket pair. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "vt_web.h"
static char path_cfg[96];
#undef VT_CONFIG_PATH
#define VT_CONFIG_PATH path_cfg
#include "vt_web.c"

int vt_bridge_diagnostics_json(char *buf, size_t cap, int dry_run)
{
    (void)dry_run;
    return snprintf(buf, cap, "{}");
}

static struct vt_state web;
static struct vt_agc_stream stream;
static const char *request(const char *body)
{
    int fd[2];
    static char buf[8192];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, fd) == 0);
    int n = snprintf(buf, sizeof buf, "%s HTTP/1.1\r\nContent-Length: %zu\r\n\r\n%s",
                     *body ? "POST /api/config" : "GET /api/status", strlen(body), body);
    assert(write(fd[0], buf, n) == n);
    shutdown(fd[0], SHUT_WR);
    handle_client(fd[1], &web);
    close(fd[1]);
    size_t size = 0;
    while ((n = read(fd[0], buf + size, sizeof buf - size - 1)) > 0) size += n;
    close(fd[0]);
    buf[size] = 0;
    assert(n == 0 && strstr(buf, "200 OK") && buf[size-1] == '}');
    return buf;
}

int main(void)
{
    snprintf(path_cfg, sizeof path_cfg, "/tmp/vt-web-%ld.cfg", (long)getpid());
    vt_config_defaults(&web.cfg);
    assert(strstr(request("fg_engine=1&lsfg_flow=25&lsfg_multiplier=3"), "\"ok\":true"));
    unlink(path_cfg);
    const char *json = request("");
    assert(strstr(json, "\"fg_engine\":1,\"lsfg_flow\":25,\"lsfg_multiplier\":3"));
    assert(strstr(json, "\"lsfg\":{\"session\":0,\"state\":0"));
    web.renderer_session = 7;
    web.renderer = &stream;
    stream.recorder.graph.slots = 1;
    stream.stats.state = VT_LSFG_ACTIVE;
    stream.stats.flow = 50;
    stream.stats.pairs = stream.stats.added = 42;
    json = request("");
    assert(strstr(json, "\"session\":7,\"state\":6,\"flow\":50,\"multiplier\":2,\"pairs\":42,\"added\":42"));
    web.renderer = NULL;
    assert(strstr(request(""), "\"lsfg\":{\"session\":0,\"state\":0"));
    puts("LSFG web status and config passed");
}
