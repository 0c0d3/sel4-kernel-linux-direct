/* fake_net.c -- host socket transport for tls_client.c (net_api shim). */
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include "net_api.h"

static int gfd = -1;
void host_net_set_fd(int fd) { gfd = fd; }

int net_send_all(net_conn_t *c, const uint8_t *buf, size_t len)
{
    (void)c;
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(gfd, buf + off, len - off, 0);
        if (n <= 0) return errno == EAGAIN ? -2 : -1;
        off += (size_t)n;
    }
    return 0;
}
int net_recv(net_conn_t *c, uint8_t *buf, size_t cap)
{
    (void)c;
    ssize_t n = recv(gfd, buf, cap, 0);
    if (n >= 0) return (int)n;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return -2;
    return -1;
}
int net_pump_once(net_conn_t *c) { (void)c; return 0; }
int net_close(net_conn_t *c) { (void)c; return 0; }
bool net_poll_readable(const net_conn_t *c) { (void)c; return false; }
const char *net_conn_error(const net_conn_t *c) { (void)c; return "host-socket"; }
