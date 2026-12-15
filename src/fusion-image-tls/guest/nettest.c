/* nettest.c -- guest (BusyBox sh sobre seL4/F2) real-network test.
 *
 * Exercises the F5 socket bridge in the F2 dispatcher copy:
 *   1) UDP socket + sendto/recvfrom: hand-built DNS A query to 10.0.2.3
 *      (QEMU slirp) for "localhost" -- dispatcher emulates it with F5
 *      dns_resolve_a(). Proves DNS stage through guest syscalls.
 *   2) TCP socket + connect/sendmsg/recvmsg/poll/shutdown/close to
 *      <argv-ip>:<argv-port> (host python http.server via slirp 10.0.2.2):
 *      HTTP/1.0 GET /, verifies marker "W2-NET-MARKER".
 *   3) Second sequential connection: epoll + plain send/recv, same GET.
 * Prints NETTEST lines on stdout; exit 0 only if both HTTP passes and
 * the DNS answer parsed. Static glibc binary; syscalls are patched to
 * int 0xC8 by gen_ramfs.py at rootfs embed time (like busybox).
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static unsigned get16(const unsigned char *p) { return ((unsigned)p[0] << 8) | p[1]; }

/* returns 1 + fills ip_hostorder on success */
static int dns_localhost(uint32_t *ip_out)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { printf("NETTEST dns socket FAIL errno=%d\n", errno); return 0; }
    unsigned char q[128];
    memset(q, 0, sizeof(q));
    put16(q + 0, 0x1234); put16(q + 2, 0x0100); put16(q + 4, 1);
    int pos = 12;
    const char *name = "localhost";
    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        int ll = dot ? (int)(dot - p) : (int)strlen(p);
        q[pos++] = (unsigned char)ll;
        memcpy(q + pos, p, ll); pos += ll;
        if (!dot) break;
        p = dot + 1;
    }
    q[pos++] = 0;
    put16(q + pos, 1); pos += 2;       /* QTYPE A */
    put16(q + pos, 1); pos += 2;       /* QCLASS IN */
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    dst.sin_addr.s_addr = inet_addr("10.0.2.3");
    ssize_t sn = sendto(fd, q, (size_t)pos, 0, (struct sockaddr *)&dst, sizeof(dst));
    printf("NETTEST dns sendto=%zd errno=%d\n", sn, errno);
    if (sn < 0) { close(fd); return 0; }
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    int pr = poll(&pfd, 1, 3000);
    printf("NETTEST dns poll=%d revents=0x%x errno=%d\n", pr, pfd.revents, errno);
    unsigned char rbuf[512];
    struct sockaddr_in src; socklen_t sl = sizeof(src);
    ssize_t rn = recvfrom(fd, rbuf, sizeof(rbuf), 0, (struct sockaddr *)&src, &sl);
    printf("NETTEST dns recvfrom=%zd errno=%d src=%s:%u\n", rn, errno,
           inet_ntoa(src.sin_addr), ntohs(src.sin_port));
    close(fd);
    if (rn < 12) return 0;
    if (get16(rbuf) != 0x1234 || (get16(rbuf + 2) & 0x8000) == 0 || get16(rbuf + 6) < 1) {
        printf("NETTEST dns bad header id=0x%x flags=0x%x an=%u\n",
               get16(rbuf), get16(rbuf + 2), get16(rbuf + 6));
        return 0;
    }
    /* skip question */
    int off = 12;
    while (off < rn && rbuf[off]) off += 1 + rbuf[off];
    off += 5; /* nul + qtype/qclass */
    if (off + 10 > rn) return 0;
    unsigned type = get16(rbuf + off + 2), rdlen = get16(rbuf + off + 10);
    if (type != 1 || rdlen != 4 || off + 16 > rn) {
        printf("NETTEST dns bad answer type=%u rdlen=%u off=%d\n", type, rdlen, off);
        return 0;
    }
    memcpy(ip_out, rbuf + off + 12, 4); /* network order bytes */
    struct in_addr a; memcpy(&a, ip_out, 4);
    printf("NETTEST dns localhost -> %s OK\n", inet_ntoa(a));
    return 1;
}

static int http_once(const char *ip, int port, int use_epoll, int round)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { printf("NETTEST r%d socket FAIL errno=%d\n", round, errno); return 0; }
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons((unsigned short)port);
    dst.sin_addr.s_addr = inet_addr(ip);
    int cr = connect(fd, (struct sockaddr *)&dst, sizeof(dst));
    printf("NETTEST r%d connect %s:%d = %d errno=%d\n", round, ip, port, cr, errno);
    if (cr < 0) { close(fd); return 0; }
    struct sockaddr_in peer; socklen_t pl = sizeof(peer);
    int gp = getpeername(fd, (struct sockaddr *)&peer, &pl);
    printf("NETTEST r%d getpeername=%d %s:%u\n", round, gp,
           gp == 0 ? inet_ntoa(peer.sin_addr) : "?", gp == 0 ? ntohs(peer.sin_port) : 0);
    int efd = -1;
    if (use_epoll) {
        efd = epoll_create(16);
        struct epoll_event ev; memset(&ev, 0, sizeof(ev));
        ev.events = EPOLLIN | EPOLLOUT; ev.data.fd = fd;
        int ec = epoll_ctl(efd, EPOLL_CTL_ADD, fd, &ev);
        printf("NETTEST r%d epoll_create=%d ctl=%d errno=%d\n", round, efd, ec, errno);
    }
    static const char req1[] = "GET / HTTP/1.0\r\n";
    static const char req2[] = "Host: localhost\r\nConnection: close\r\n\r\n";
    ssize_t sn;
    if (round == 1) {
        struct iovec iov[2] = { { (void *)req1, sizeof(req1) - 1 }, { (void *)req2, sizeof(req2) - 1 } };
        struct msghdr msg; memset(&msg, 0, sizeof(msg));
        msg.msg_iov = iov; msg.msg_iovlen = 2;
        sn = sendmsg(fd, &msg, 0);
        printf("NETTEST r%d sendmsg=%zd errno=%d\n", round, sn, errno);
    } else {
        char req[128]; int rl = snprintf(req, sizeof(req), "%s%s", req1, req2);
        sn = send(fd, req, (size_t)rl, 0);
        printf("NETTEST r%d send=%zd errno=%d\n", round, sn, errno);
    }
    if (sn < 0) { close(fd); return 0; }
    shutdown(fd, SHUT_WR);
    printf("NETTEST r%d shutdown(WR) done errno=%d\n", round, errno);

    char body[8192];
    size_t total = 0;
    int saw_poll = 0, saw_epoll = 0;
    for (int iter = 0; iter < 64; iter++) {
        if (round == 1) {
            struct pollfd pfd = { .fd = fd, .events = POLLIN };
            int pr = poll(&pfd, 1, 2000);
            if (iter == 0) printf("NETTEST r%d poll=%d revents=0x%x errno=%d\n", round, pr, pfd.revents, errno);
            if (pr > 0) saw_poll = 1;
            if (pr < 0 && errno != EINTR) break;
        } else {
            struct epoll_event evs[4];
            int er = epoll_wait(efd, evs, 4, 100);
            if (iter == 0) printf("NETTEST r%d epoll_wait=%d errno=%d ev=0x%x\n", round, er, errno, er > 0 ? evs[0].events : 0);
            if (er > 0) saw_epoll = 1;
        }
        char chunk[4096];
        ssize_t rn;
        if (round == 1) {
            struct iovec iov = { chunk, sizeof(chunk) };
            struct msghdr msg; memset(&msg, 0, sizeof(msg));
            msg.msg_iov = &iov; msg.msg_iovlen = 1;
            rn = recvmsg(fd, &msg, 0);
        } else {
            rn = recv(fd, chunk, sizeof(chunk), 0);
        }
        if (iter == 0) printf("NETTEST r%d first_recv=%zd errno=%d\n", round, rn, errno);
        if (rn < 0) { if (errno == EINTR || errno == EAGAIN) continue; break; }
        if (rn == 0) break;
        if (total + (size_t)rn < sizeof(body)) {
            memcpy(body + total, chunk, (size_t)rn); total += (size_t)rn;
        }
    }
    body[total < sizeof(body) ? total : sizeof(body) - 1] = 0;
    int marker = strstr(body, "W2-NET-MARKER") != NULL;
    int status200 = strncmp(body, "HTTP/1.0 200", 12) == 0 || strncmp(body, "HTTP/1.1 200", 12) == 0;
    printf("NETTEST r%d done poll=%d epoll=%d bytes=%zu status200=%d marker=%d errno=%d\n",
           round, saw_poll, saw_epoll, total, status200, marker, errno);
    printf("NETTEST r%d body[:160]=%s\n", round, body);
    close(fd);
    return marker && status200;
}

int main(int argc, char **argv)
{
    const char *ip = argc > 1 ? argv[1] : "10.0.2.2";
    int port = argc > 2 ? atoi(argv[2]) : 18080;
    printf("NETTEST start ip=%s port=%d argc=%d\n", ip, port, argc);
    fflush(stdout);
    uint32_t dns_ip = 0;
    int dok = dns_localhost(&dns_ip);
    printf("NETTEST dns_ok=%d\n", dok);
    int h1 = http_once(ip, port, 0, 1);
    printf("NETTEST http1_ok=%d\n", h1);
    int h2 = http_once(ip, port, 1, 2);
    printf("NETTEST http2_ok=%d\n", h2);
    int pass = dok && h1 && h2;
    printf("NETTEST %s\n", pass ? "PASS" : "FAIL");
    fflush(stdout);
    return pass ? 0 : 1;
}
