/*
 * guest_host.c - host-side runner for the (unmodified-in-spirit) tcpip_min
 * stack: same C code that runs in the Microkit PD, here driven over a Unix
 * socket to host/peer.py. Proves DNS + TCP + HTTP against REAL host servers
 * (peer bridges payloads to python http.server and the host resolver).
 * SPDX-License-Identifier: MIT
 */
#include "../src/net/tcpip_min.h"
#include "../src/net/dns_min.h"
#include "../src/net/http_get.h"

#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int g_fd = -1;
static int ux_tx(const uint8_t *frame, size_t len, void *ctx)
{
    (void)ctx;
    uint32_t be = htonl((uint32_t)len);
    if (write(g_fd, &be, 4) != 4) return -1;
    if (write(g_fd, frame, len) != (ssize_t)len) return -1;
    fprintf(stderr, "[guest-host] tx %zuB type=0x%02x%02x\n", len, frame[12], frame[13]);
    return (int)len;
}
static int read_exact(int fd, uint8_t *buf, size_t n, int timeout_ms)
{
    size_t got = 0;
    while (got < n) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        int r = poll(&pfd, 1, timeout_ms);
        if (r <= 0) return (int)got;
        ssize_t k = read(fd, buf + got, n - got);
        if (k <= 0) return (int)got;
        got += (size_t)k;
    }
    return (int)got;
}
static int ux_rx(uint8_t *frame, size_t cap, void *ctx)
{
    (void)ctx;
    uint32_t be = 0;
    int n = read_exact(g_fd, (uint8_t *)&be, 4, 400);
    if (n < 4) return 0;
    uint32_t len = ntohl(be);
    if (len > cap) len = cap;
    n = read_exact(g_fd, frame, len, 2000);
    if (n <= 0) return 0;
    fprintf(stderr, "[guest-host] rx %dB type=0x%02x%02x\n", n, frame[12], frame[13]);
    return n;
}

int main(int argc, char **argv)
{
    const char *unix_path = argc > 1 ? argv[1] : "/tmp/opencode/sel4-direct4/network/peer.sock";
    int http_port = argc > 2 ? atoi(argv[2]) : 0;
    const char *dns_name = argc > 3 ? argv[3] : "localhost";

    g_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un addr; memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX; strncpy(addr.sun_path, unix_path, sizeof(addr.sun_path) - 1);
    if (connect(g_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { perror("connect peer"); return 2; }

    tcpip_stack_t st; tcpip_config_t cfg; memset(&cfg, 0, sizeof(cfg));
    cfg.ip = tcpip_parse_ipv4("10.0.2.15");
    cfg.netmask = tcpip_parse_ipv4("255.255.255.0");
    cfg.gateway = tcpip_parse_ipv4("10.0.2.2");
    cfg.dns = tcpip_parse_ipv4("10.0.2.3");
    cfg.mac[0]=0x52; cfg.mac[1]=0x54; cfg.mac[2]=0x00; cfg.mac[3]=0x12; cfg.mac[4]=0x34; cfg.mac[5]=0x15;
    tcpip_stack_init(&st, &cfg);

    /* 1) DNS: resolve a real name via 10.0.2.3 (peer forwards to host resolver) */
    uint32_t resolved = 0; dns_a_result_t dr;
    int dns_ok = dns_resolve_a(&st, dns_name, cfg.dns, ux_tx, ux_rx, NULL, &resolved, 60, &dr);
    char ipbuf[32]; tcpip_format_ipv4(resolved, ipbuf, sizeof(ipbuf));
    printf("DNS %s -> %s ok=%d rcode=%u ttl=%u err=%s\n", dns_name, ipbuf, dns_ok,
           dr.rcode, dr.ttl, dr.error[0] ? dr.error : "-");
    fflush(stdout);
    if (!dns_ok) { printf("RESULT FAIL dns err=%s stackerr=%s\n", dr.error, tcpip_last_error(&st)); return 1; }

    /* 2) HTTP GET to gateway 10.0.2.2:<ephemeral http_port> (real python http.server on host) */
    char body[8192]; size_t body_len = 0;
    int status = tcpip_http_get(&st, cfg.gateway, (uint16_t)http_port, "localhost", "/",
                                ux_tx, ux_rx, NULL, body, sizeof(body), &body_len, 300);
    printf("HTTP status=%d body_len=%zu stackerr=%s\n", status, body_len, tcpip_last_error(&st));
    printf("---BODY-BEGIN---\n%.*s\n---BODY-END---\n", (int)(body_len < 1200 ? body_len : 1200), body);
    fflush(stdout);
    if (status != 200) { printf("RESULT FAIL http status=%d\n", status); return 1; }
    printf("RESULT OK dns=%s http=%d\n", ipbuf, status);
    return 0;
}
