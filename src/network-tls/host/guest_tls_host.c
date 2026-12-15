/*
 * guest_tls_host.c - host runner for TLS mode: same net_api + tls_client
 * code as the PD, over Unix-socket frames to peer.py, which bridges the
 * decrypted-stream transport to a REAL python HTTPS server (self-signed
 * cert for CN=localhost) on 127.0.0.1:<ephemeral>.
 * Args: unix_path tls_port ca_pem_file [verify|insecure]
 * Exit 0 iff handshake (with requested verification) succeeds and HTTP
 * status==200 with F5-TLS-MARKER in body.
 */
#include "../src/net/tcpip_min.h"
#include "../src/net/dns_min.h"
#include "../src/net/net_api.h"
#include "../src/tls/tls_client.h"

#include <arpa/inet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int g_fd = -1;
static int ux_tx(const uint8_t *f, size_t len, void *c)
{
    (void)c; uint32_t be = htonl((uint32_t)len);
    if (write(g_fd, &be, 4) != 4 || write(g_fd, f, len) != (ssize_t)len) return -1;
    fprintf(stderr, "[guest-tls] tx %zuB\n", len); return (int)len;
}
static int read_exact(int fd, uint8_t *b, size_t n, int tmo)
{
    size_t g = 0;
    while (g < n) {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        if (poll(&p, 1, tmo) <= 0) return (int)g;
        ssize_t k = read(fd, b + g, n - g); if (k <= 0) return (int)g; g += (size_t)k;
    }
    return (int)g;
}
static int ux_rx(uint8_t *f, size_t cap, void *c)
{
    (void)c; uint32_t be = 0;
    if (read_exact(g_fd, (uint8_t *)&be, 4, 400) < 4) return 0;
    uint32_t len = ntohl(be); if (len > cap) len = cap;
    int n = read_exact(g_fd, f, len, 2000);
    fprintf(stderr, "[guest-tls] rx %dB\n", n); return n > 0 ? n : 0;
}

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: %s unix tls_port ca.pem [verify|insecure]\n", argv[0]); return 2; }
    const char *unix_path = argv[1]; int tls_port = atoi(argv[2]);
    const char *ca_file = argv[3];
    int verify = !(argc > 4 && strcmp(argv[4], "insecure") == 0);

    static char ca_pem[8192]; size_t ca_len = 0;
    if (verify) {
        FILE *fp = fopen(ca_file, "rb");
        if (!fp) { perror("ca file"); return 2; }
        ca_len = fread(ca_pem, 1, sizeof(ca_pem) - 1, fp); fclose(fp); ca_pem[ca_len] = 0;
        printf("loaded CA/cert PEM %zuB verify=%d\n", ca_len, verify);
    }

    g_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a; memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX; strncpy(a.sun_path, unix_path, sizeof(a.sun_path) - 1);
    if (connect(g_fd, (struct sockaddr *)&a, sizeof(a)) != 0) { perror("connect"); return 2; }

    tcpip_stack_t st; tcpip_config_t cfg; memset(&cfg, 0, sizeof(cfg));
    cfg.ip = tcpip_parse_ipv4("10.0.2.15"); cfg.netmask = tcpip_parse_ipv4("255.255.255.0");
    cfg.gateway = tcpip_parse_ipv4("10.0.2.2"); cfg.dns = tcpip_parse_ipv4("10.0.2.3");
    cfg.mac[0]=0x52; cfg.mac[1]=0x54; cfg.mac[2]=0; cfg.mac[3]=0x12; cfg.mac[4]=0x34; cfg.mac[5]=0x15;
    tcpip_stack_init(&st, &cfg);

    net_conn_t nc; net_conn_init(&nc, &st, ux_tx, ux_rx, NULL); nc.idle_rounds = 200;
    uint32_t gw = cfg.gateway;
    int cr = net_connect_tcp(&nc, gw, (uint16_t)tls_port);
    printf("TCP connect 10.0.2.2:%d -> %d err=%s\n", tls_port, cr, net_conn_error(&nc)); fflush(stdout);
    if (cr != 0) { printf("RESULT FAIL tcp connect\n"); return 1; }

    char body[8192]; size_t blen = 0; char err[256];
    int status = tls_http_get(&nc, "localhost", verify ? ca_pem : NULL, verify ? ca_len : 0,
                              verify, "localhost", "/", body, sizeof(body), &blen, err, sizeof(err));
    printf("TLS-HTTP status=%d body_len=%zu err=%s\n", status, blen, err);
    printf("---BODY-BEGIN---\n%.*s\n---BODY-END---\n", (int)(blen < 800 ? blen : 800), body);
    fflush(stdout);
    int ok = (status == 200 && strstr(body, "F5-TLS-MARKER") != NULL);
    printf("RESULT %s tls_http status=%d\n", ok ? "OK" : "FAIL", status);
    return ok ? 0 : 1;
}
