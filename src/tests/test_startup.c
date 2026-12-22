/* Host-only startup regression tests. Link with --wrap=socket and --wrap=bind. */
#include "ps5_sys.h"
#include "proc_io.h"
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fail_socket, fail_bind;
static const char *session = "vicetuner.log", *previous = "vicetuner.log.previous";

static void contains(const char *path, const char *needle) {
    char data[4096] = {0};
    FILE *f = fopen(path, "r");
    assert(f && fread(data, 1, sizeof(data) - 1, f) > 0);
    assert(fclose(f) == 0 && strstr(data, needle));
}

int __real_socket(int, int, int);
int __wrap_socket(int domain, int type, int protocol) {
    if (fail_socket) {
        contains("startup.log", "startup pid=");
        errno = EMFILE;
        return -1;
    }
    return __real_socket(domain, type, protocol);
}

int __real_bind(int, const struct sockaddr *, socklen_t);
int __wrap_bind(int fd, const struct sockaddr *addr, socklen_t len) {
    if (fail_bind) {
        errno = EACCES;
        return -1;
    }
    return __real_bind(fd, addr, len);
}

int main(void) {
    char dir[] = "/tmp/vt-startup-XXXXXX";
    assert(mkdtemp(dir) && chdir(dir) == 0);
    ps5_sys_init_clock();
    FILE *f = fopen(session, "w");
    assert(f && fputs("prior run", f) >= 0 && fclose(f) == 0);

    fail_socket = 1;
    assert(ps5_start_instance(".", 0) == INSTANCE_ERROR);
    ps5_sys_cleanup();
    fail_socket = 0;
    fail_bind = 1;
    assert(ps5_start_instance(".", 0) == INSTANCE_ERROR);
    ps5_sys_cleanup();
    fail_bind = 0;

    /* Reserve a real ephemeral loopback port as the incumbent. */
    int owner = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof(addr);
    assert(owner >= 0 && bind(owner, (struct sockaddr *)&addr, len) == 0);
    assert(getsockname(owner, (struct sockaddr *)&addr, &len) == 0);
    uint16_t port = ntohs(addr.sin_port);
    assert(ps5_start_instance(".", port) == INSTANCE_BUSY);
    ps5_sys_cleanup();
    contains(session, "prior run");
    assert(access(previous, F_OK) != 0);
    assert(close(owner) == 0);

    assert(ps5_start_instance(".", port) == INSTANCE_OK);
    contains(previous, "prior run");
    logmsg("INFO", "first owner");
    int probe = socket(AF_INET, SOCK_DGRAM, 0);
    assert(probe >= 0 && bind(probe, (struct sockaddr *)&addr, len) < 0 && errno == EADDRINUSE);
    close(probe);
    ps5_sys_cleanup();
    assert(ps5_start_instance(".", port) == INSTANCE_OK);
    ps5_sys_cleanup();
    contains(previous, "first owner");
    contains(session, "session started");
    contains("startup.log", "lock socket failed");
    contains("startup.log", "lock bind failed");
    contains("startup.log", "lock port in use");
    contains("startup.log", "lock acquired");
    assert(unlink(session) == 0 && unlink(previous) == 0 && unlink("startup.log") == 0);
    assert(chdir("/") == 0 && rmdir(dir) == 0);
    puts("Startup checks passed");
}
