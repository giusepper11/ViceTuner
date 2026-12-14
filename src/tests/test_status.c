/* Host-only integration test. Compile after generating the embedded UI headers. */
#include <assert.h>
#include "../vt/vt_web.c"

static void check_status(struct vt_state *st, const char *snapshot) {
    int fd[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, fd) == 0);
    const char req[] = "GET /api/status HTTP/1.1\r\nHost: localhost\r\n\r\n";
    assert(write(fd[0], req, sizeof(req)-1) == (ssize_t)sizeof(req)-1);
    handle_client(fd[1], st);
    close(fd[1]);
    char reply[4096];
    ssize_t n = recv(fd[0], reply, sizeof(reply)-1, MSG_WAITALL);
    close(fd[0]);
    assert(n > 0 && n < (ssize_t)sizeof(reply)-1);
    reply[n] = 0;
    assert(strstr(reply, "HTTP/1.1 200 OK") == reply);
    char *body = strstr(reply, "\r\n\r\n");
    assert(body);
    body += 4;
    assert(body[0] == '{' && reply[n-1] == '}');
    assert(strstr(body, snapshot));
    assert(strstr(body, "\"frame_count\":12345,"));
    assert(strstr(body, "\"fg_flips\":90,\"fg_skips\":3,"));
    assert(strstr(body, "\"config\":{\"fps\":"));
    puts(body);
}

int main(void) {
    struct vt_state st = {0};
    vt_config_defaults(&st.cfg);
    st.game_attached = 1;
    st.game_pid = 123;
    st.sample_ms = 4294967300ul;
    st.sample_seq = 22;
    st.attach_id = 2;
    st.telemetry_valid = st.fg_valid = 1;
    st.shm.frame_count = 12345;
    st.fg_flips = 90;
    st.fg_skips = 3;
    for (int i = 0; i < 2; ++i)
        check_status(&st, "\"sample_ms\":4294967300,\"sample_seq\":22,\"attach_id\":2,\"telemetry_valid\":1,\"fg_valid\":1,");
    st.fg_valid = 0;
    check_status(&st, "\"telemetry_valid\":1,\"fg_valid\":0,");
    st.telemetry_valid = 0;
    check_status(&st, "\"telemetry_valid\":0,\"fg_valid\":0,");
}
